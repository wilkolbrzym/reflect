module;

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <new>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.lazy_scan;

import reflect.engine;
import reflect.engine.format;
import reflect.json.ondemand;
import reflect.json.scanner;
import reflect.simd;

// Experimental stage1-only lazy scan path.
//
// This module is opt-in and exported by reflect.json for experimental use; it
// does not change the public behavior of reflect.json.scanner,
// reflect.json.ondemand, or reflect.json.validate.
//
// Contract summary:
// - `lazy_document::scan` runs the SIMD stage-1 structural indexer only. It
//   validates quote/escape parity, control bytes outside strings, and
//   unterminated strings, and records structural/scalar/quote positions.
// - `cursor::next` walks those positions left to right, applying the same
//   grammar, depth, string escape/UTF-8, and scalar checks as the scanner's
//   fast stage 2 while emitting `event` records incrementally.
// - On the first item the incremental fast path declines, the cursor discards
//   its local state and runs the canonical `scanner::build` over the full
//   input. A canonical failure is returned verbatim (same offset, message,
//   code, line, and column). A canonical success (an input the fast path
//   declined but the legacy path accepts) is expanded into the same event
//   stream and replayed from the current position. This keeps accepted
//   results and error diagnostics identical to the eager scanner.
// - Traversal is lazy: unvisited input is not validated and cannot report an
//   error. Draining the cursor to `cursor_status::end` validates the complete
//   input with the same acceptance and diagnostics as `scanner::build`.
// - When options require eager semantics that the scanner fast path does not
//   cover (`allow_trailing`, `duplicates == reject`, or input larger than
//   `scanner::detail::kMaxFastInput`), `scan` performs canonical eager
//   validation up front and the cursor serves that canonical event stream.
// - The input must outlive every `lazy_document` and `cursor` built from it.

export namespace reflect::json::lazy {

// Streaming view of one token in traversal order.
//
// Scalar/string events carry the token lexeme in `begin..end`; container
// events emit `container_begin` (`container_end == false`, `end == 0`) before
// their children and `container_end` (`container_end == true`) after them.
// For a container, both events carry the container's opening offset in
// `begin`; the closing event carries the matching bracket end in `end` and the
// direct child count in `count`. `depth` is the value nesting depth
// (root value is 0). `is_key` is true only for object member key strings.
struct event {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t depth = 0;
  std::uint32_t count = 0;
  scanner::token_kind kind = scanner::token_kind::null_value;
  bool container_end = false;
  bool is_key = false;
};

enum class cursor_status : std::uint8_t {
  event,
  end,
  error,
};

class cursor;
class lazy_document;
class view;

namespace detail {

class spin_guard {
 public:
  explicit spin_guard(std::atomic_flag& target) noexcept : flag_(target) {
    while (flag_.test_and_set(std::memory_order_acquire)) {
    }
  }
  ~spin_guard() noexcept { flag_.clear(std::memory_order_release); }
  spin_guard(const spin_guard&) = delete;
  spin_guard& operator=(const spin_guard&) = delete;

 private:
  std::atomic_flag& flag_;
};

// Compact resume point for a container view. A snapshot stores only the
// cursor position immediately after a container opening event and, on the
// canonical fallback tape, the canonical event ordinal. Descendant traversal
// never needs ancestor frames, so snapshots stay small and copyable without
// duplicating a full cursor.
struct view_resume {
  static constexpr std::uint8_t canonical_flag = 0x01U;
  static constexpr std::uint8_t valid_flag = 0x02U;

  std::uint32_t emitted = 0;
  std::uint32_t i = 0;
  std::uint32_t close_cursor = 0;
  std::uint8_t flags = 0;

  bool valid() const noexcept { return (flags & valid_flag) != 0; }
  bool canonical() const noexcept { return (flags & canonical_flag) != 0; }
};

inline std::vector<event> expand_tape(
    const scanner::structural_index& index) {
  const std::vector<scanner::token>& tokens = index.tokens();
  std::vector<event> out;
  out.reserve(tokens.size());
  if (tokens.empty()) {
    return out;
  }
  if (!tokens[0].is_container()) {
    const scanner::token& root = tokens[0];
    out.push_back(event{root.begin, root.end, 0, 0, root.kind, false, false});
    return out;
  }

  struct frame {
    std::uint32_t token_index;
    std::uint32_t next;
    std::uint32_t end;
    std::uint32_t depth;
    bool object;
    bool expect_key;
  };
  std::vector<frame> stack;
  stack.reserve(32);

  const auto push_container = [&out, &tokens, &stack](std::uint32_t token_index,
                                                       std::uint32_t depth) {
    const scanner::token& item = tokens[token_index];
    out.push_back(event{item.begin, 0, depth, 0, item.kind, false, false});
    stack.push_back(frame{token_index, token_index + 1, item.subtree_end,
                          depth, item.kind == scanner::token_kind::object,
                          item.kind == scanner::token_kind::object});
  };

  push_container(0, 0);
  while (!stack.empty()) {
    frame& current = stack.back();
    if (current.next >= current.end) {
      const scanner::token& item = tokens[current.token_index];
      const std::uint32_t depth = current.depth;
      stack.pop_back();
      out.push_back(event{item.begin, item.end, depth, item.count, item.kind,
                          true, false});
      if (!stack.empty() && stack.back().object) {
        stack.back().expect_key = true;
      }
      continue;
    }
    const std::uint32_t token_index = current.next;
    const scanner::token& item = tokens[token_index];
    if (current.object && current.expect_key) {
      out.push_back(event{item.begin, item.end, current.depth + 1, 0,
                          item.kind, false, true});
      current.next = token_index + 1;
      current.expect_key = false;
      continue;
    }
    if (item.is_container()) {
      current.next = item.subtree_end;
      current.expect_key = false;
      push_container(token_index, current.depth + 1);
      continue;
    }
    out.push_back(event{item.begin, item.end, current.depth + 1, 0, item.kind,
                        false, false});
    current.next = token_index + 1;
    if (current.object) {
      current.expect_key = true;
    }
  }
  return out;
}

}  // namespace detail

class cursor {
 public:
  cursor() noexcept = default;
  explicit cursor(const lazy_document& document) noexcept;
  cursor(const cursor&) = default;
  cursor& operator=(const cursor&) = default;
  cursor(cursor&&) noexcept = default;
  cursor& operator=(cursor&&) noexcept = default;

  // Emit the next event, or report completion/error. After `error` every call
  // returns `error` and `error()` stays valid until the cursor is destroyed.
  cursor_status next(event& out);

  const engine::error& error() const noexcept { return error_; }
  bool has_error() const noexcept { return has_error_; }
  // Number of events emitted so far.
  std::size_t emitted() const noexcept { return emitted_; }
  // True once the cursor serves events from a canonical full-scan tape
  // (either because the document was created eagerly or because an
  // incremental check fell back). On an error after a local failure this is
  // false because no fallback events exist; see fell_back().
  bool canonical_tape() const noexcept {
    return tape_source_ != tape_source::none;
  }
  // True if an incremental fast-path check failed and the cursor invoked the
  // canonical full scanner, regardless of whether that scan succeeded.
  bool fell_back() const noexcept { return fell_back_; }

 private:
  friend class lazy_document;
  friend class view;

  enum class tape_source : std::uint8_t { none, document, local };

  struct frame {
    std::uint32_t begin = 0;
    std::uint32_t depth = 0;
    std::uint32_t parent_count = 0;
    std::uint32_t parent_state = 0;
    scanner::token_kind kind = scanner::token_kind::null_value;
  };

  static constexpr std::size_t kInlineFrames = 8;

  const std::vector<event>* tape_events() const noexcept;

  void push_frame(const frame& value) {
    if (frame_count_ < kInlineFrames) {
      inline_frames_[frame_count_] = value;
    } else {
      overflow_frames_.push_back(value);
    }
    ++frame_count_;
  }
  frame pop_frame() {
    --frame_count_;
    if (frame_count_ < kInlineFrames) {
      return inline_frames_[frame_count_];
    }
    const frame value = overflow_frames_.back();
    overflow_frames_.pop_back();
    return value;
  }
  bool enter_canonical_fallback();
  cursor_status emit(event& out);
  detail::view_resume capture_resume() const noexcept;
  static cursor resume(const lazy_document& document, const event& opener,
                       detail::view_resume state) noexcept;
  void adopt_container_scan(const cursor& child) noexcept;

  const lazy_document* doc_ = nullptr;
  const char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t max_depth_ = 0;
  bool validate_utf8_ = true;
  const std::uint32_t* events_ = nullptr;
  const std::uint32_t* closes_ = nullptr;
  std::uint32_t event_limit_ = 0;
  std::uint32_t close_limit_ = 0;
  std::uint32_t i_ = 0;
  std::uint32_t close_cursor_ = 0;
  std::uint32_t state_ = 0;
  std::uint32_t count_ = 0;
  std::size_t depth_ = 0;
  std::array<frame, kInlineFrames> inline_frames_{};
  std::vector<frame> overflow_frames_;
  std::size_t frame_count_ = 0;
  tape_source tape_source_ = tape_source::none;
  std::size_t fallback_index_ = 0;
  std::vector<event> local_fallback_;
  std::size_t emitted_ = 0;
  engine::error error_;
  bool has_error_ = false;
  bool fell_back_ = false;
};


namespace detail {

// Object member key span. Keys are always strings, so the full key event is
// unnecessary; tolerating the escaped flag keeps lookup and iteration able to
// decode escaped keys through the document cache.
struct key_span {
  static constexpr std::uint8_t escaped_flag = 0x01U;
  static constexpr std::uint8_t key_flag = 0x02U;

  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint8_t flags = 0;

  bool is_key() const noexcept { return (flags & key_flag) != 0; }
  bool escaped() const noexcept { return (flags & escaped_flag) != 0; }
};

struct child_entry {
  key_span key{};
  event value{};
  std::uint32_t after_index = 0xFFFFFFFFU;
};

struct child_cache_slot {
  static constexpr std::uint32_t no_begin = 0xFFFFFFFFU;

  std::uint32_t container_begin = no_begin;
  bool is_object = false;
  bool complete = false;
  bool failed = false;
  std::uint32_t close_count = 0;
  std::size_t validated = 0;
  cursor scan;
  engine::error error;
  std::vector<child_entry> entries;
  std::vector<view_resume> container_afters;

  void clear_for_reuse() noexcept {
    container_begin = no_begin;
    is_object = false;
    complete = false;
    failed = false;
    close_count = 0;
    validated = 0;
    error = engine::error{};
    entries.clear();
    container_afters.clear();
  }

  void reset() noexcept {
    clear_for_reuse();
    scan = cursor{};
  }
};

}  // namespace detail

class lazy_document {
 public:
  lazy_document() = default;
  lazy_document(const lazy_document&) = delete;
  lazy_document& operator=(const lazy_document&) = delete;
  lazy_document(lazy_document&& other) noexcept
      : input_(other.input_),
        options_(other.options_),
        max_depth_(other.max_depth_),
        validate_utf8_(other.validate_utf8_),
        mode_(other.mode_),
        events_(std::move(other.events_)),
        closes_(std::move(other.closes_)),
        eager_events_(std::move(other.eager_events_)),
        decoded_cache_(std::move(other.decoded_cache_)) {
    other.invalidate_view_cache();
  }
  lazy_document& operator=(lazy_document&& other) noexcept {
    if (this != &other) {
      invalidate_view_cache();
      input_ = other.input_;
      options_ = other.options_;
      max_depth_ = other.max_depth_;
      validate_utf8_ = other.validate_utf8_;
      mode_ = other.mode_;
      events_ = std::move(other.events_);
      closes_ = std::move(other.closes_);
      eager_events_ = std::move(other.eager_events_);
      decoded_cache_ = std::move(other.decoded_cache_);
      other.invalidate_view_cache();
    }
    return *this;
  }

  // Run only the SIMD stage-1 structural indexer when the scanner's fast-path
  // gates allow it. Otherwise (or if stage 1 rejects the input) validate and
  // expand the canonical tape up front so success and error behavior match
  // `scanner::build` exactly. The returned document borrows `input`.
  static engine::result<lazy_document> scan(
      std::string_view input,
      const engine::format::parse_options& options = {});

  std::string_view input() const noexcept { return input_; }
  std::size_t size() const noexcept { return input_.size(); }
  const engine::format::parse_options& options() const noexcept {
    return options_;
  }

  // True when the document holds only the stage-1 structural index and
  // validates incrementally during traversal.
  bool stage1_only() const noexcept { return mode_ == mode::lazy_stage1; }

  // Raw stage-1 diagnostics. Empty when the document uses the canonical tape.
  std::span<const std::uint32_t> stage1_events() const noexcept {
    return mode_ == mode::lazy_stage1
               ? std::span<const std::uint32_t>{events_}
               : std::span<const std::uint32_t>{};
  }
  std::span<const std::uint32_t> stage1_closes() const noexcept {
    return mode_ == mode::lazy_stage1
               ? std::span<const std::uint32_t>{closes_}
               : std::span<const std::uint32_t>{};
  }
  std::size_t stage1_event_count() const noexcept {
    return mode_ == mode::lazy_stage1 ? events_.size() : 0;
  }
  std::size_t stage1_close_count() const noexcept {
    return mode_ == mode::lazy_stage1 ? closes_.size() : 0;
  }

  // Drain the incremental cursor, validating the complete input. Returns the
  // canonical scanner error on failure and success otherwise.
  engine::result<void> validate() const;

  // On-demand root view. Root event validation errors match the canonical
  // scanner. The returned view borrows this document.
  engine::result<view> root() const noexcept;

  cursor walk() const noexcept;

 private:
  friend class cursor;
  friend class view;

  struct decoded_entry {
    std::uint32_t begin = 0;
    std::string text;
  };

  // Decode an escaped string event once, keeping returned views stable for
  // the lifetime of the document. Uses the same spin-lock pattern as the
  // on-demand document so concurrent const readers are safe.
  std::string_view decoded_string(const event& item) const noexcept;

  void invalidate_view_cache() const noexcept {
    detail::spin_guard guard{view_cache_lock_};
    reset_view_cache_unlocked();
  }

  void reset_view_cache_unlocked() const noexcept {
    for (detail::child_cache_slot& slot : view_cache_) {
      slot.reset();
    }
    view_cache_next_ = 0;
  }

  // Acquire the bounded per-document child index slot for one container.
  // Must be called with view_cache_lock_ held. `reserved` is skipped during
  // eviction so a caller can keep one parent slot alive while populating a
  // child container slot.
  detail::child_cache_slot* child_slot_for(
      const event& container, const detail::view_resume& after,
      const detail::child_cache_slot* reserved = nullptr) const {
    const std::uint32_t begin = container.begin;
    for (detail::child_cache_slot& candidate : view_cache_) {
      if (candidate.container_begin == begin) {
        return &candidate;
      }
    }
    for (std::size_t attempt = 0; attempt < kViewCacheSlots; ++attempt) {
      detail::child_cache_slot* slot =
          &view_cache_[view_cache_next_ % kViewCacheSlots];
      view_cache_next_ = (view_cache_next_ + 1U) % kViewCacheSlots;
      if (slot == reserved) {
        continue;
      }
      slot->clear_for_reuse();
      slot->container_begin = begin;
      slot->is_object = container.kind == scanner::token_kind::object;
      slot->scan = cursor::resume(*this, container, after);
      return slot;
    }
    return nullptr;
  }

  enum class mode : std::uint8_t { lazy_stage1, canonical_tape };

  static constexpr std::size_t kViewCacheSlots = 4;

  std::string_view input_;
  engine::format::parse_options options_;
  std::size_t max_depth_ = 0;
  bool validate_utf8_ = true;
  mode mode_ = mode::lazy_stage1;
  std::vector<std::uint32_t> events_;
  std::vector<std::uint32_t> closes_;
  std::vector<event> eager_events_;
  mutable std::atomic_flag decode_lock_ = ATOMIC_FLAG_INIT;
  mutable std::deque<decoded_entry> decoded_cache_;
  mutable std::atomic_flag view_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::array<detail::child_cache_slot, kViewCacheSlots> view_cache_;
  mutable std::uint32_t view_cache_next_ = 0;
};

inline engine::result<lazy_document> lazy_document::scan(
    std::string_view input, const engine::format::parse_options& options) {
  lazy_document doc;
  doc.input_ = input;
  doc.options_ = options;
  doc.max_depth_ = engine::format::effective_max_depth(options);
  doc.validate_utf8_ = options.validate_utf8;
  const bool fast_eligible =
      input.size() <= scanner::detail::kMaxFastInput &&
      !options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject;
  if (fast_eligible) {
    doc.events_.resize(input.size() / 2 + 256);
    doc.closes_.resize(input.size() / 8 + 128);
    scanner::detail::stage1_indexer stage1{input.data(), input.size(),
                                           doc.events_, doc.closes_};
    if (stage1.run()) {
      doc.events_.resize(stage1.count());
      doc.closes_.resize(stage1.close_count());
      doc.mode_ = mode::lazy_stage1;
      return doc;
    }
    std::vector<std::uint32_t>().swap(doc.events_);
    std::vector<std::uint32_t>().swap(doc.closes_);
  }
  engine::result<scanner::structural_index> built =
      scanner::build(input, options);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  doc.eager_events_ = detail::expand_tape(*built);
  doc.mode_ = mode::canonical_tape;
  return doc;
}

inline cursor lazy_document::walk() const noexcept { return cursor{*this}; }

inline engine::result<void> lazy_document::validate() const {
  cursor walker{*this};
  event item;
  for (;;) {
    const cursor_status status = walker.next(item);
    if (status == cursor_status::end) {
      return engine::result<void>{};
    }
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
  }
}

inline const std::vector<event>* cursor::tape_events() const noexcept {
  if (tape_source_ == tape_source::document) {
    return &doc_->eager_events_;
  }
  if (tape_source_ == tape_source::local) {
    return &local_fallback_;
  }
  return nullptr;
}

inline cursor::cursor(const lazy_document& document) noexcept
    : doc_(&document),
      data_(document.input_.data()),
      size_(document.input_.size()),
      max_depth_(document.max_depth_),
      validate_utf8_(document.validate_utf8_),
      events_(document.events_.data()),
      closes_(document.closes_.data()),
      event_limit_(static_cast<std::uint32_t>(document.events_.size())),
      close_limit_(static_cast<std::uint32_t>(document.closes_.size())),
      state_(scanner::detail::kRootExpect) {
  if (document.mode_ == lazy_document::mode::canonical_tape) {
    tape_source_ = tape_source::document;
    fallback_index_ = 0;
  }
}

inline detail::view_resume cursor::capture_resume() const noexcept {
  detail::view_resume state;
  state.emitted = static_cast<std::uint32_t>(emitted_);
  state.flags = detail::view_resume::valid_flag;
  if (tape_source_ != tape_source::none) {
    state.flags |= detail::view_resume::canonical_flag;
  } else {
    state.i = i_;
    state.close_cursor = close_cursor_;
  }
  return state;
}

inline cursor cursor::resume(const lazy_document& document, const event& opener,
                             detail::view_resume state) noexcept {
  cursor out;
  out.doc_ = &document;
  out.data_ = document.input_.data();
  out.size_ = document.input_.size();
  out.max_depth_ = document.max_depth_;
  out.validate_utf8_ = document.validate_utf8_;
  out.events_ = document.events_.data();
  out.closes_ = document.closes_.data();
  out.event_limit_ = static_cast<std::uint32_t>(document.events_.size());
  out.close_limit_ = static_cast<std::uint32_t>(document.closes_.size());
  out.emitted_ = state.emitted;
  if (state.canonical()) {
    if (document.mode_ == lazy_document::mode::canonical_tape) {
      out.tape_source_ = tape_source::document;
      out.fallback_index_ = state.emitted;
    } else if (!out.enter_canonical_fallback()) {
      return out;
    }
    return out;
  }
  out.i_ = state.i;
  out.close_cursor_ = state.close_cursor;
  out.depth_ = static_cast<std::size_t>(opener.depth) + 1U;
  out.count_ = 0;
  out.state_ = opener.kind == scanner::token_kind::object
                   ? scanner::detail::kObjectFirst
                   : scanner::detail::kArrayFirst;
  frame opened;
  opened.begin = opener.begin;
  opened.depth = opener.depth;
  opened.parent_count = 0;
  opened.parent_state = scanner::detail::kRootDone;
  opened.kind = opener.kind;
  out.push_frame(opened);
  return out;
}

inline void cursor::adopt_container_scan(const cursor& child) noexcept {
  emitted_ = child.emitted_;
  if (child.tape_source_ == tape_source::none) {
    i_ = child.i_;
    close_cursor_ = child.close_cursor_;
    if (frame_count_ != 0) {
      const frame closed = pop_frame();
      depth_ = closed.depth;
      state_ = closed.parent_state;
      count_ = closed.parent_count;
    }
    return;
  }
  fell_back_ = fell_back_ || child.fell_back_;
  if (tape_source_ != tape_source::none) {
    fallback_index_ = child.fallback_index_;
    return;
  }
  if (child.tape_source_ == tape_source::document) {
    tape_source_ = tape_source::document;
    fallback_index_ = child.fallback_index_;
  } else {
    local_fallback_ = child.local_fallback_;
    tape_source_ = tape_source::local;
    fallback_index_ = child.fallback_index_;
  }
  frame_count_ = 0;
  overflow_frames_.clear();
}

inline bool cursor::enter_canonical_fallback() {
  fell_back_ = true;
  engine::result<scanner::structural_index> built =
      scanner::build(doc_->input_, doc_->options_);
  if (!built) {
    error_ = std::move(built.error());
    has_error_ = true;
    return false;
  }
  local_fallback_ = detail::expand_tape(*built);
  if (emitted_ > local_fallback_.size()) {
    error_ = engine::error{0, "lazy scan fallback mismatch",
                           engine::error_code::custom};
    has_error_ = true;
    return false;
  }
  tape_source_ = tape_source::local;
  fallback_index_ = emitted_;
  return true;
}

inline cursor_status cursor::emit(event& out) {
  if (const std::vector<event>* fallback_events = tape_events();
      fallback_events != nullptr) {
    if (fallback_index_ >= fallback_events->size()) {
      return cursor_status::end;
    }
    out = (*fallback_events)[fallback_index_];
    ++fallback_index_;
    ++emitted_;
    return cursor_status::event;
  }

  constexpr std::uint32_t kPositionMask = scanner::detail::kPositionMask;
  constexpr std::uint32_t kEscapedFlag = scanner::detail::kEscapedFlag;
  constexpr std::uint32_t kNonAsciiFlag = scanner::detail::kNonAsciiFlag;
  constexpr std::uint16_t kActionInvalid = scanner::detail::kActionInvalid;
  constexpr std::uint16_t kActionCount = scanner::detail::kActionCount;
  constexpr std::uint32_t kObjectFirst = scanner::detail::kObjectFirst;
  constexpr std::uint32_t kArrayFirst = scanner::detail::kArrayFirst;
  constexpr std::uint32_t kRootDone = scanner::detail::kRootDone;
  const std::uint32_t validation_mask =
      validate_utf8_ ? (kEscapedFlag | kNonAsciiFlag) : kEscapedFlag;

  while (i_ < event_limit_) {
    const std::uint32_t entry = events_[i_];
    const std::uint32_t pos = entry & kPositionMask;
    const char c = data_[pos];
    if (c == '"') {
      if (close_cursor_ >= close_limit_) {
        if (!enter_canonical_fallback()) {
          return cursor_status::error;
        }
        return emit(out);
      }
      const std::uint32_t close_pos = closes_[close_cursor_];
      ++i_;
      ++close_cursor_;
      const std::uint32_t action =
          scanner::detail::kStringAction.values[state_];
      if (action == kActionInvalid) {
        if (!enter_canonical_fallback()) {
          return cursor_status::error;
        }
        return emit(out);
      }
      state_ = action & 0xFFU;
      const bool is_key = (action & kActionCount) == 0;
      if (!is_key) {
        ++count_;
      }
      if ((entry & validation_mask) != 0) {
        const std::string_view body{
            data_ + pos + 1,
            static_cast<std::size_t>(close_pos - pos - 1)};
        if (!scanner::detail::validate_string_body_fast(body,
                                                        validate_utf8_)) {
          if (!enter_canonical_fallback()) {
            return cursor_status::error;
          }
          return emit(out);
        }
      }
      const scanner::token_kind kind =
          (entry & kEscapedFlag) != 0 ? scanner::token_kind::string_escaped
                                      : scanner::token_kind::string;
      out = event{pos, close_pos + 1, static_cast<std::uint32_t>(depth_), 0,
                  kind, false, is_key};
      ++emitted_;
      return cursor_status::event;
    }
    const std::uint16_t action =
        scanner::detail::kByteAction.values[state_]
                                           [static_cast<unsigned char>(c)];
    if (action < 0x10U) {
      state_ = action;
      ++i_;
      continue;
    }
    if (action == kActionInvalid) {
      if (!enter_canonical_fallback()) {
        return cursor_status::error;
      }
      return emit(out);
    }
    if (action < 0x300U) {
      const std::uint32_t next = action & 0x0FU;
      const bool object = action >= 0x200U;
      if (depth_ + 1 > max_depth_) {
        if (!enter_canonical_fallback()) {
          return cursor_status::error;
        }
        return emit(out);
      }
      ++count_;
      frame opened;
      opened.begin = pos;
      opened.depth = static_cast<std::uint32_t>(depth_);
      opened.parent_count = count_;
      opened.parent_state = next;
      opened.kind = object ? scanner::token_kind::object
                           : scanner::token_kind::array;
      push_frame(opened);
      const std::uint32_t value_depth = static_cast<std::uint32_t>(depth_);
      ++depth_;
      count_ = 0;
      state_ = object ? kObjectFirst : kArrayFirst;
      ++i_;
      out = event{pos, 0, value_depth, 0, opened.kind, false, false};
      ++emitted_;
      return cursor_status::event;
    }
    if (action < 0x400U) {
      if (depth_ == 0) {
        if (!enter_canonical_fallback()) {
          return cursor_status::error;
        }
        return emit(out);
      }
      const frame closed = pop_frame();
      const std::uint32_t children = count_;
      depth_ = closed.depth;
      state_ = closed.parent_state;
      count_ = closed.parent_count;
      ++i_;
      out = event{closed.begin, pos + 1, closed.depth, children, closed.kind,
                  true, false};
      ++emitted_;
      return cursor_status::event;
    }
    std::uint32_t end =
        i_ + 1 < event_limit_ ? (events_[i_ + 1] & kPositionMask)
                              : static_cast<std::uint32_t>(size_);
    while (end > pos && scanner::detail::is_json_whitespace(data_[end - 1])) {
      --end;
    }
    scanner::token_kind kind = scanner::token_kind::null_value;
    if (!scanner::detail::classify_scalar_fast(
            data_ + pos, static_cast<std::size_t>(end - pos), size_ - pos,
            kind)) {
      if (!enter_canonical_fallback()) {
        return cursor_status::error;
      }
      return emit(out);
    }
    state_ = action & 0x0FU;
    ++count_;
    ++i_;
    out = event{pos, end, static_cast<std::uint32_t>(depth_), 0, kind, false,
                false};
    ++emitted_;
    return cursor_status::event;
  }

  if (depth_ != 0 || state_ != kRootDone) {
    if (!enter_canonical_fallback()) {
      return cursor_status::error;
    }
    return emit(out);
  }
  return cursor_status::end;
}

inline cursor_status cursor::next(event& out) {
  if (has_error_) {
    return cursor_status::error;
  }
  return emit(out);
}

namespace detail {

[[nodiscard]] inline std::unexpected<engine::error> view_fail_on(
    const lazy_document* doc, std::size_t offset, engine::error_code code,
    std::string message, std::string path = {}) {
  engine::error out{offset, std::move(message), code, 0, 0, std::move(path)};
  engine::locate_error(doc == nullptr ? std::string_view{} : doc->input(),
                       out);
  return std::unexpected<engine::error>{std::move(out)};
}

[[nodiscard]] inline std::unexpected<engine::error> view_fail_on_source(
    std::string_view source, std::size_t offset, engine::error_code code,
    std::string message, std::string path = {}) {
  engine::error out{offset, std::move(message), code, 0, 0, std::move(path)};
  engine::locate_error(source, out);
  return std::unexpected<engine::error>{std::move(out)};
}

inline bool event_is_string(const event& item) noexcept {
  return item.kind == scanner::token_kind::string ||
         item.kind == scanner::token_kind::string_escaped;
}

inline bool event_is_container(const event& item) noexcept {
  return !item.container_end &&
         (item.kind == scanner::token_kind::array ||
          item.kind == scanner::token_kind::object);
}

}  // namespace detail

// Lightweight on-demand view over one validated-or-lazy value event. A view
// borrows its lazy_document; operations validate only the prefix they reach
// and propagate exact canonical scanner errors. Container views keep an
// independent cursor snapshot and share a bounded per-document child index so
// repeated lookups and iteration do not rescan earlier siblings.
class view {
 public:
  view() noexcept = default;

  bool valid() const noexcept { return doc_ != nullptr; }
  std::string_view source() const noexcept {
    return doc_ == nullptr ? std::string_view{} : doc_->input();
  }
  std::uint32_t offset() const noexcept {
    return valid() ? event_.begin : 0U;
  }
  const char* current_location() const noexcept {
    return doc_ == nullptr ? nullptr : doc_->input().data() + event_.begin;
  }
  std::size_t current_depth() const noexcept {
    return valid() ? static_cast<std::size_t>(event_.depth) : 0U;
  }
  scanner::token_kind kind() const noexcept { return event_.kind; }
  engine::kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;

  // Raw lexeme for scalars and strings. Container views do not retain a close
  // offset, so raw() is empty for arrays and objects.
  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept { return raw(); }
  std::string_view raw_string() const noexcept;
  std::string_view as_string() const noexcept;
  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;

  // Order-insensitive field lookup honoring the document duplicate policy
  // (first_wins returns the first match; last_wins scans the complete object
  // and returns the last). A missing key or non-object value yields nullopt;
  // malformed input reached during the scan yields the canonical scanner
  // error. Repeated lookups reuse the document child index.
  engine::result<std::optional<view>> find_field(
      std::string_view key) const noexcept;
  engine::result<std::optional<view>> find_field_unordered(
      std::string_view key) const noexcept {
    return find_field(key);
  }
  template <std::size_t N>
  engine::result<std::optional<view>> find_field(
      const char (&key)[N]) const noexcept {
    return find_field(std::string_view{key, N == 0 ? 0 : N - 1});
  }
  template <std::size_t N>
  engine::result<std::optional<view>> find_field_unordered(
      const char (&key)[N]) const noexcept {
    return find_field(key);
  }

  // Array element lookup by zero-based index. Out-of-range or non-array
  // values yield nullopt; malformed input reached before the target yields
  // the canonical scanner error. Repeated lookups reuse the child index.
  engine::result<std::optional<view>> at_index(
      std::size_t index) const noexcept;

  // Validate the complete container subtree and return its arity. Scalars
  // return 0. On malformed input returns the canonical scanner error.
  engine::result<std::size_t> count_elements() const noexcept;

  // Streaming iteration. Member keys are decoded through the document cache
  // (escaped keys are decoded once); unescaped keys and strings remain
  // zero-copy views into the caller input. Iteration stops at the first
  // malformed item and returns the canonical error. Non-container views yield
  // no members/elements and succeed.
  template <class F>
  engine::result<void> for_each_member(F&& fn) const noexcept;
  template <class F>
  engine::result<void> for_each_element(F&& fn) const noexcept;

 private:
  friend class lazy_document;

  enum class extend_status : std::uint8_t { child, end, error };

  static view make_child(const lazy_document& doc, const event& item,
                         const cursor& after) noexcept {
    view out;
    out.doc_ = &doc;
    out.event_ = item;
    if (detail::event_is_container(item)) {
      out.after_ = after.capture_resume();
    }
    return out;
  }

  static std::string_view key_text(const lazy_document& doc,
                                   const detail::key_span& key) noexcept;
  static bool slot_match(const lazy_document& doc,
                         const detail::child_entry& entry,
                         std::string_view key) noexcept;
  static bool slot_error_from_cursor(detail::child_cache_slot& slot);
  static bool slot_error_end(const lazy_document& doc,
                             detail::child_cache_slot& slot);
  static bool slot_skip_pending(const lazy_document& doc,
                                detail::child_cache_slot& slot);
  static extend_status slot_extend(const lazy_document& doc,
                                   detail::child_cache_slot& slot);
  static extend_status slot_append(const lazy_document& doc,
                                   detail::child_cache_slot& slot,
                                   const event& key, const event& value);
  static view slot_child(const lazy_document& doc,
                         const detail::child_cache_slot& slot,
                         const detail::child_entry& entry);
  cursor resume_cursor() const noexcept {
    return cursor::resume(*doc_, event_, after_);
  }

  bool has_cache_slot() const noexcept;
  bool populate_child_cache(const event& value_event, cursor& walker) const
      noexcept;

  engine::result<std::optional<view>> find_field_cached(
      std::string_view key) const;
  engine::result<std::optional<view>> find_field_uncached(
      std::string_view key) const noexcept;
  engine::result<std::optional<view>> at_index_cached(std::size_t index) const;
  engine::result<std::optional<view>> at_index_uncached(
      std::size_t index) const noexcept;
  engine::result<std::size_t> count_elements_cached() const;
  engine::result<std::size_t> count_elements_uncached() const noexcept;
  template <class F>
  engine::result<void> for_each_member_cached(F&& fn) const;
  template <class F>
  engine::result<void> for_each_member_streaming(std::size_t skip,
                                                 F&& fn) const noexcept;
  template <class F>
  engine::result<void> for_each_element_cached(F&& fn) const;
  template <class F>
  engine::result<void> for_each_element_streaming(std::size_t skip,
                                                  F&& fn) const noexcept;

  const lazy_document* doc_ = nullptr;
  event event_{};
  detail::view_resume after_{};
};

inline engine::result<view> lazy_document::root() const noexcept {
  cursor walker{*this};
  event item{};
  const cursor_status status = walker.next(item);
  if (status == cursor_status::error) {
    return std::unexpected<engine::error>{walker.error()};
  }
  if (status == cursor_status::end) {
    engine::result<scanner::structural_index> built =
        scanner::build(input_, options_);
    if (!built) {
      return std::unexpected<engine::error>{std::move(built.error())};
    }
    return detail::view_fail_on(this, 0, engine::error_code::unexpected_eof,
                                "unexpected end of input");
  }
  view out;
  out.doc_ = this;
  out.event_ = item;
  if (detail::event_is_container(item)) {
    out.after_ = walker.capture_resume();
  }
  return out;
}

inline std::string_view lazy_document::decoded_string(
    const event& item) const noexcept {
  if (item.kind == scanner::token_kind::string) {
    return std::string_view{input_.data() + item.begin + 1,
                            static_cast<std::size_t>(item.end - item.begin - 2)};
  }
  const detail::spin_guard locked{decode_lock_};
  for (const decoded_entry& entry : decoded_cache_) {
    if (entry.begin == item.begin) {
      return entry.text;
    }
  }
  const std::string_view body{
      input_.data() + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
  std::string text;
  try {
    text.reserve(body.size());
  } catch (...) {
    return {};
  }
  engine::error error;
  if (!scanner::decode_string(body, static_cast<std::size_t>(item.begin) + 1,
                              text, error, validate_utf8_)) {
    return {};
  }
  try {
    decoded_cache_.push_back(decoded_entry{item.begin, std::move(text)});
  } catch (...) {
    return {};
  }
  return decoded_cache_.back().text;
}

inline engine::kind view::type() const noexcept {
  if (!valid()) {
    return engine::kind::null_value;
  }
  switch (event_.kind) {
    case scanner::token_kind::null_value:
      return engine::kind::null_value;
    case scanner::token_kind::false_value:
    case scanner::token_kind::true_value:
      return engine::kind::boolean;
    case scanner::token_kind::number: {
      const std::string_view text =
          doc_->input().substr(event_.begin, event_.end - event_.begin);
      std::int64_t parsed = 0;
      if (reflect::json::ondemand::detail::parse_i64_ascii_short(
              text.data(), text.size(), parsed) ||
          reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
        return engine::kind::integer;
      }
      return engine::kind::floating;
    }
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return engine::kind::string;
    case scanner::token_kind::array:
      return engine::kind::array;
    case scanner::token_kind::object:
      return engine::kind::object;
  }
  return engine::kind::null_value;
}

inline bool view::is_null() const noexcept {
  return valid() && event_.kind == scanner::token_kind::null_value;
}
inline bool view::is_bool() const noexcept {
  return valid() &&
         (event_.kind == scanner::token_kind::true_value ||
          event_.kind == scanner::token_kind::false_value);
}
inline bool view::is_number() const noexcept {
  return valid() && event_.kind == scanner::token_kind::number;
}
inline bool view::is_string() const noexcept {
  return valid() && detail::event_is_string(event_);
}
inline bool view::is_array() const noexcept {
  return valid() && event_.kind == scanner::token_kind::array;
}
inline bool view::is_object() const noexcept {
  return valid() && event_.kind == scanner::token_kind::object;
}
inline bool view::is_scalar() const noexcept {
  return valid() && !detail::event_is_container(event_);
}
inline bool view::is_int64() const noexcept {
  return type() == engine::kind::integer;
}
inline bool view::is_double() const noexcept {
  return type() == engine::kind::floating;
}
inline std::optional<reflect::json::ondemand::number_type> view::number_type()
    const noexcept {
  if (!is_number()) {
    return std::nullopt;
  }
  return reflect::json::ondemand::detail::classify_number_lexeme(
      doc_->input().substr(event_.begin, event_.end - event_.begin));
}
inline bool view::is_number_type(
    reflect::json::ondemand::number_type expected) const noexcept {
  const std::optional<reflect::json::ondemand::number_type> actual =
      number_type();
  return actual.has_value() && *actual == expected;
}
inline bool view::is_integer() const noexcept {
  const std::optional<reflect::json::ondemand::number_type> actual =
      number_type();
  return actual.has_value() &&
         *actual != reflect::json::ondemand::number_type::floating_point;
}
inline bool view::is_negative() const noexcept {
  return is_number() && event_.begin < event_.end &&
         doc_->input()[event_.begin] == '-';
}

inline std::string_view view::raw() const noexcept {
  if (!valid() || detail::event_is_container(event_)) {
    return {};
  }
  return doc_->input().substr(event_.begin, event_.end - event_.begin);
}

inline std::string_view view::raw_string() const noexcept {
  if (!is_string()) {
    return {};
  }
  return doc_->input().substr(event_.begin + 1,
                              static_cast<std::size_t>(event_.end - event_.begin - 2));
}

inline std::string_view view::as_string() const noexcept {
  if (!is_string()) {
    return {};
  }
  return doc_->decoded_string(event_);
}

inline bool view::as_bool() const noexcept {
  return valid() && event_.kind == scanner::token_kind::true_value;
}

inline std::int64_t view::as_int64() const noexcept {
  if (!is_number()) {
    return 0;
  }
  const std::string_view text =
      doc_->input().substr(event_.begin, event_.end - event_.begin);
  std::int64_t parsed = 0;
  if (!reflect::json::ondemand::detail::parse_i64_ascii_short(
          text.data(), text.size(), parsed) &&
      !reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
    return 0;
  }
  return parsed;
}

inline double view::as_double() const noexcept {
  if (!is_number()) {
    return 0.0;
  }
  return reflect::json::ondemand::detail::parse_double_lexeme(
      doc_->input().substr(event_.begin, event_.end - event_.begin));
}

inline engine::result<std::string_view> view::get_string() const {
  if (!is_string()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected string");
  }
  return as_string();
}

inline engine::result<std::int64_t> view::get_int64() const {
  if (!is_number()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected integer");
  }
  const std::string_view text =
      doc_->input().substr(event_.begin, event_.end - event_.begin);
  std::int64_t parsed = 0;
  if (reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
    return parsed;
  }
  if (reflect::json::ondemand::detail::has_fraction_or_exponent(text)) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected integer");
  }
  return detail::view_fail_on(doc_, offset(),
                              engine::error_code::out_of_range,
                              "integer out of range");
}

namespace detail {
template <class Int>
inline engine::result<Int> view_narrow_signed(const view& input,
                                              engine::result<std::int64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw < static_cast<std::int64_t>(std::numeric_limits<Int>::min()) ||
      *raw > static_cast<std::int64_t>(std::numeric_limits<Int>::max())) {
    return view_fail_on_source(input.source(), input.offset(),
                               engine::error_code::out_of_range,
                               "integer out of range");
  }
  return static_cast<Int>(*raw);
}
template <class Int>
inline engine::result<Int> view_narrow_unsigned(
    const view& input, engine::result<std::uint64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw >
      static_cast<std::uint64_t>(std::numeric_limits<Int>::max())) {
    return view_fail_on_source(input.source(), input.offset(),
                               engine::error_code::out_of_range,
                               "integer out of range");
  }
  return static_cast<Int>(*raw);
}
}  // namespace detail

inline engine::result<std::int32_t> view::get_int32() const {
  return detail::view_narrow_signed<std::int32_t>(*this, get_int64());
}
inline engine::result<std::int16_t> view::get_int16() const {
  return detail::view_narrow_signed<std::int16_t>(*this, get_int64());
}
inline engine::result<std::int8_t> view::get_int8() const {
  return detail::view_narrow_signed<std::int8_t>(*this, get_int64());
}

inline engine::result<std::uint64_t> view::get_uint64() const {
  if (!is_number()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected unsigned integer");
  }
  const std::string_view text =
      doc_->input().substr(event_.begin, event_.end - event_.begin);
  if (text.empty()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected unsigned integer");
  }
  if (text.front() == '-') {
    if (text.size() == 2 && text[1] == '0') {
      return std::uint64_t{0};
    }
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected unsigned integer");
  }
  std::uint64_t parsed = 0;
  if (reflect::json::ondemand::detail::parse_u64_lexeme(text, parsed)) {
    return parsed;
  }
  if (reflect::json::ondemand::detail::has_fraction_or_exponent(text)) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected unsigned integer");
  }
  return detail::view_fail_on(doc_, offset(),
                              engine::error_code::out_of_range,
                              "integer out of range");
}

inline engine::result<std::uint32_t> view::get_uint32() const {
  return detail::view_narrow_unsigned<std::uint32_t>(*this, get_uint64());
}
inline engine::result<std::uint16_t> view::get_uint16() const {
  return detail::view_narrow_unsigned<std::uint16_t>(*this, get_uint64());
}
inline engine::result<std::uint8_t> view::get_uint8() const {
  return detail::view_narrow_unsigned<std::uint8_t>(*this, get_uint64());
}

inline engine::result<double> view::get_double() const {
  if (!is_number()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected number");
  }
  const double parsed = as_double();
  if (!std::isfinite(parsed)) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::number_out_of_range,
                                "number out of range");
  }
  return parsed;
}

inline engine::result<bool> view::get_bool() const {
  if (!is_bool()) {
    return detail::view_fail_on(doc_, offset(),
                                engine::error_code::type_mismatch,
                                "expected boolean");
  }
  return event_.kind == scanner::token_kind::true_value;
}

namespace detail {

// Skip one complete value in `walker`, consuming its container events. The
// value event itself has already been consumed.
inline cursor_status skip_value(cursor& walker, const event& item) noexcept {
  if (!event_is_container(item)) {
    return cursor_status::event;
  }
  std::size_t depth = 1;
  while (depth != 0) {
    event inner{};
    const cursor_status status = walker.next(inner);
    if (status != cursor_status::event) {
      return status;
    }
    if (inner.container_end) {
      --depth;
    } else if (event_is_container(inner)) {
      ++depth;
    }
  }
  return cursor_status::event;
}

}  // namespace detail

inline std::string_view view::key_text(const lazy_document& doc,
                                       const detail::key_span& key) noexcept {
  if (!key.escaped()) {
    return std::string_view{doc.input().data() + key.begin + 1,
                            static_cast<std::size_t>(key.end - key.begin - 2)};
  }
  event item{};
  item.begin = key.begin;
  item.end = key.end;
  item.kind = scanner::token_kind::string_escaped;
  return doc.decoded_string(item);
}

inline bool view::slot_match(const lazy_document& doc,
                             const detail::child_entry& entry,
                             std::string_view key) noexcept {
  if (!entry.key.is_key()) {
    return false;
  }
  const std::string_view candidate = key_text(doc, entry.key);
  return candidate.size() == key.size() &&
         (key.empty() ||
          (candidate.front() == key.front() &&
           reflect::json::ondemand::detail::bytes_equal(
               candidate.data(), key.data(), key.size())));
}

inline bool view::slot_error_from_cursor(detail::child_cache_slot& slot) {
  engine::error err = slot.scan.error();
  slot.error = std::move(err);
  slot.failed = true;
  return false;
}

inline bool view::slot_error_end(const lazy_document& doc,
                                 detail::child_cache_slot& slot) {
  std::unexpected<engine::error> failure = detail::view_fail_on(
      &doc, slot.container_begin, engine::error_code::custom,
      "lazy view cursor ended before container close");
  slot.error = std::move(failure.error());
  slot.failed = true;
  return false;
}

inline bool view::slot_skip_pending(const lazy_document&,
                                    detail::child_cache_slot& slot) {
  if (slot.failed) {
    return false;
  }
  if (slot.validated >= slot.entries.size()) {
    return true;
  }
  const detail::child_entry& last = slot.entries.back();
  const cursor_status skipped = detail::skip_value(slot.scan, last.value);
  if (skipped == cursor_status::error) {
    return slot_error_from_cursor(slot);
  }
  slot.validated = slot.entries.size();
  return true;
}

inline view::extend_status view::slot_append(const lazy_document&,
                                             detail::child_cache_slot& slot,
                                             const event& key,
                                             const event& value) {
  detail::child_entry entry{};
  entry.key.begin = key.begin;
  entry.key.end = key.end;
  entry.key.flags = static_cast<std::uint8_t>(
      (key.is_key ? detail::key_span::key_flag : 0U) |
      (key.kind == scanner::token_kind::string_escaped
           ? detail::key_span::escaped_flag
           : 0U));
  entry.value = value;
  if (detail::event_is_container(value)) {
    slot.container_afters.push_back(slot.scan.capture_resume());
    entry.after_index =
        static_cast<std::uint32_t>(slot.container_afters.size() - 1U);
  }
  slot.entries.push_back(entry);
  if (!detail::event_is_container(value)) {
    slot.validated = slot.entries.size();
  }
  return extend_status::child;
}

inline view::extend_status view::slot_extend(
    const lazy_document& doc, detail::child_cache_slot& slot) {
  if (slot.complete) {
    return extend_status::end;
  }
  if (slot.failed) {
    return extend_status::error;
  }
  if (!slot_skip_pending(doc, slot)) {
    return extend_status::error;
  }
  if (slot.is_object) {
    event key_event{};
    cursor_status status = slot.scan.next(key_event);
    if (status == cursor_status::error) {
      slot_error_from_cursor(slot);
      return extend_status::error;
    }
    if (status == cursor_status::end) {
      slot_error_end(doc, slot);
      return extend_status::error;
    }
    if (key_event.container_end) {
      slot.complete = true;
      slot.close_count = key_event.count;
      return extend_status::end;
    }
    event value_event{};
    status = slot.scan.next(value_event);
    if (status == cursor_status::error) {
      slot_error_from_cursor(slot);
      return extend_status::error;
    }
    if (status == cursor_status::end) {
      slot_error_end(doc, slot);
      return extend_status::error;
    }
    return slot_append(doc, slot, key_event, value_event);
  }
  event value_event{};
  cursor_status status = slot.scan.next(value_event);
  if (status == cursor_status::error) {
    slot_error_from_cursor(slot);
    return extend_status::error;
  }
  if (status == cursor_status::end) {
    slot_error_end(doc, slot);
    return extend_status::error;
  }
  if (value_event.container_end) {
    slot.complete = true;
    slot.close_count = value_event.count;
    return extend_status::end;
  }
  event no_key{};
  return slot_append(doc, slot, no_key, value_event);
}

inline view view::slot_child(const lazy_document& doc,
                             const detail::child_cache_slot& slot,
                             const detail::child_entry& entry) {
  view out;
  out.doc_ = &doc;
  out.event_ = entry.value;
  if (detail::event_is_container(entry.value) &&
      entry.after_index < slot.container_afters.size()) {
    out.after_ = slot.container_afters[entry.after_index];
  }
  return out;
}

inline bool view::has_cache_slot() const noexcept {
  if (doc_ == nullptr) {
    return false;
  }
  const detail::spin_guard guard{doc_->view_cache_lock_};
  for (const detail::child_cache_slot& slot : doc_->view_cache_) {
    if (slot.container_begin == event_.begin) {
      return true;
    }
  }
  return false;
}

inline bool view::populate_child_cache(const event& value_event,
                                       cursor& walker) const noexcept {
  if (doc_ == nullptr || !detail::event_is_container(value_event)) {
    return false;
  }
  try {
    const detail::spin_guard guard{doc_->view_cache_lock_};
    detail::child_cache_slot* slot = doc_->child_slot_for(
        value_event, walker.capture_resume());
    if (slot == nullptr) {
      return false;
    }
    while (!slot->complete) {
      if (slot->failed) {
        return false;
      }
      if (slot_extend(*doc_, *slot) == extend_status::error) {
        return false;
      }
    }
    walker.adopt_container_scan(slot->scan);
    return true;
  } catch (const std::bad_alloc&) {
    doc_->invalidate_view_cache();
    return false;
  }
}

inline engine::result<std::optional<view>> view::find_field(
    std::string_view key) const noexcept {
  try {
    return find_field_cached(key);
  } catch (const std::bad_alloc&) {
    if (doc_ != nullptr) {
      doc_->invalidate_view_cache();
    }
    return find_field_uncached(key);
  }
}

inline engine::result<std::optional<view>> view::find_field_cached(
    std::string_view key) const {
  if (!valid() || event_.kind != scanner::token_kind::object ||
      !after_.valid()) {
    return std::optional<view>{};
  }
  const detail::spin_guard guard{doc_->view_cache_lock_};
  detail::child_cache_slot* slot =
      doc_->child_slot_for(event_, after_);
  if (slot == nullptr) {
    return std::unexpected<engine::error>{
        detail::view_fail_on(doc_, offset(), engine::error_code::custom,
                             "lazy view missing cursor state")
            .error()};
  }
  const bool first_wins =
      doc_->options().duplicates == engine::format::duplicate_keys::first_wins;
  if (first_wins) {
    std::size_t index = 0;
    for (;;) {
      while (index < slot->entries.size()) {
        const detail::child_entry& entry = slot->entries[index];
        if (slot_match(*doc_, entry, key)) {
          return slot_child(*doc_, *slot, entry);
        }
        ++index;
      }
      if (slot->complete) {
        return std::optional<view>{};
      }
      if (slot->failed) {
        return std::unexpected<engine::error>{slot->error};
      }
      if (slot_extend(*doc_, *slot) == extend_status::error) {
        return std::unexpected<engine::error>{slot->error};
      }
    }
  }
  while (!slot->complete) {
    if (slot->failed) {
      return std::unexpected<engine::error>{slot->error};
    }
    if (slot_extend(*doc_, *slot) == extend_status::error) {
      return std::unexpected<engine::error>{slot->error};
    }
  }
  for (std::size_t index = slot->entries.size(); index > 0; --index) {
    const detail::child_entry& entry = slot->entries[index - 1];
    if (slot_match(*doc_, entry, key)) {
      return slot_child(*doc_, *slot, entry);
    }
  }
  return std::optional<view>{};
}

inline engine::result<std::optional<view>> view::find_field_uncached(
    std::string_view key) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::object ||
      !after_.valid()) {
    return std::optional<view>{};
  }
  cursor walker = resume_cursor();
  const bool first_wins =
      doc_->options().duplicates == engine::format::duplicate_keys::first_wins;
  std::optional<view> matched;
  for (;;) {
    event key_event{};
    cursor_status status = walker.next(key_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close");
    }
    if (key_event.container_end) {
      break;
    }
    event value_event{};
    status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close");
    }
    if (key_event.is_key) {
      const std::string_view candidate = doc_->decoded_string(key_event);
      if (candidate.size() != key.size() ||
          (!key.empty() &&
           !reflect::json::ondemand::detail::bytes_equal(
               candidate.data(), key.data(), key.size()))) {
        const cursor_status skipped = detail::skip_value(walker, value_event);
        if (skipped == cursor_status::error) {
          return std::unexpected<engine::error>{walker.error()};
        }
        continue;
      }
      view child = view::make_child(*doc_, value_event, walker);
      if (first_wins) {
        return std::optional<view>{child};
      }
      matched = child;
    }
    status = detail::skip_value(walker, value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
  }
  return matched;
}

inline engine::result<std::optional<view>> view::at_index(
    std::size_t index) const noexcept {
  try {
    return at_index_cached(index);
  } catch (const std::bad_alloc&) {
    if (doc_ != nullptr) {
      doc_->invalidate_view_cache();
    }
    return at_index_uncached(index);
  }
}

inline engine::result<std::optional<view>> view::at_index_cached(
    std::size_t index) const {
  if (!valid() || event_.kind != scanner::token_kind::array ||
      !after_.valid()) {
    return std::optional<view>{};
  }
  const detail::spin_guard guard{doc_->view_cache_lock_};
  detail::child_cache_slot* slot =
      doc_->child_slot_for(event_, after_);
  if (slot == nullptr) {
    return std::unexpected<engine::error>{
        detail::view_fail_on(doc_, offset(), engine::error_code::custom,
                             "lazy view missing cursor state")
            .error()};
  }
  if (index < slot->entries.size()) {
    return std::optional<view>{
        slot_child(*doc_, *slot, slot->entries[index])};
  }
  for (;;) {
    if (slot->failed) {
      return std::unexpected<engine::error>{slot->error};
    }
    if (slot->complete) {
      return std::optional<view>{};
    }
    if (slot_extend(*doc_, *slot) == extend_status::error) {
      return std::unexpected<engine::error>{slot->error};
    }
    if (index < slot->entries.size()) {
      return std::optional<view>{
          slot_child(*doc_, *slot, slot->entries[index])};
    }
  }
}

inline engine::result<std::optional<view>> view::at_index_uncached(
    std::size_t index) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::array ||
      !after_.valid()) {
    return std::optional<view>{};
  }
  cursor walker = resume_cursor();
  std::size_t current = 0;
  for (;;) {
    event value_event{};
    cursor_status status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close");
    }
    if (value_event.container_end) {
      return std::optional<view>{};
    }
    if (current == index) {
      return std::optional<view>{
          view::make_child(*doc_, value_event, walker)};
    }
    status = detail::skip_value(walker, value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    ++current;
  }
}

inline engine::result<std::size_t> view::count_elements() const noexcept {
  try {
    return count_elements_cached();
  } catch (const std::bad_alloc&) {
    if (doc_ != nullptr) {
      doc_->invalidate_view_cache();
    }
    return count_elements_uncached();
  }
}

inline engine::result<std::size_t> view::count_elements_cached() const {
  if (!valid() || !detail::event_is_container(event_)) {
    return std::size_t{0};
  }
  if (!after_.valid()) {
    return detail::view_fail_on(doc_, offset(), engine::error_code::custom,
                                "lazy view missing cursor state");
  }
  const detail::spin_guard guard{doc_->view_cache_lock_};
  detail::child_cache_slot* slot =
      doc_->child_slot_for(event_, after_);
  if (slot == nullptr) {
    return detail::view_fail_on(doc_, offset(), engine::error_code::custom,
                                "lazy view missing cursor state");
  }
  while (!slot->complete) {
    if (slot->failed) {
      return std::unexpected<engine::error>{slot->error};
    }
    if (slot_extend(*doc_, *slot) == extend_status::error) {
      return std::unexpected<engine::error>{slot->error};
    }
  }
  return static_cast<std::size_t>(slot->close_count);
}

inline engine::result<std::size_t> view::count_elements_uncached() const
    noexcept {
  if (!valid() || !detail::event_is_container(event_)) {
    return std::size_t{0};
  }
  if (!after_.valid()) {
    return detail::view_fail_on(doc_, offset(), engine::error_code::custom,
                                "lazy view missing cursor state");
  }
  cursor walker = resume_cursor();
  std::size_t depth = 1;
  while (depth != 0) {
    event inner{};
    const cursor_status status = walker.next(inner);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close");
    }
    if (inner.container_end) {
      --depth;
      if (depth == 0) {
        return static_cast<std::size_t>(inner.count);
      }
    } else if (detail::event_is_container(inner)) {
      ++depth;
    }
  }
  return std::size_t{0};
}

template <class F>
engine::result<void> view::for_each_member(F&& fn) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::object) {
    return engine::result<void>{};
  }
  if (!after_.valid()) {
    return std::unexpected<engine::error>{detail::view_fail_on(
        doc_, offset(), engine::error_code::custom,
        "lazy view missing cursor state").error()};
  }
  if (has_cache_slot()) {
    try {
      return for_each_member_cached(fn);
    } catch (const std::bad_alloc&) {
      doc_->invalidate_view_cache();
      return for_each_member_streaming(0, fn);
    }
  }
  return for_each_member_streaming(0, fn);
}

template <class F>
engine::result<void> view::for_each_member_cached(F&& fn) const {
  std::size_t index = 0;
  for (;;) {
    detail::child_entry entry{};
    view child;
    try {
      {
        const detail::spin_guard guard{doc_->view_cache_lock_};
        detail::child_cache_slot* slot =
            doc_->child_slot_for(event_, after_);
        if (slot == nullptr) {
          return std::unexpected<engine::error>{detail::view_fail_on(
              doc_, offset(), engine::error_code::custom,
              "lazy view missing cursor state").error()};
        }
        for (;;) {
          if (index >= slot->entries.size()) {
            if (slot->complete) {
              return engine::result<void>{};
            }
            if (slot->failed) {
              return std::unexpected<engine::error>{slot->error};
            }
            if (slot_extend(*doc_, *slot) == extend_status::error) {
              return std::unexpected<engine::error>{slot->error};
            }
            continue;
          }
          if (index < slot->validated) {
            break;
          }
          if (slot->failed) {
            return std::unexpected<engine::error>{slot->error};
          }
          if (!slot_skip_pending(*doc_, *slot)) {
            return std::unexpected<engine::error>{slot->error};
          }
        }
        entry = slot->entries[index];
        child = slot_child(*doc_, *slot, entry);
      }
    } catch (const std::bad_alloc&) {
      doc_->invalidate_view_cache();
      return for_each_member_streaming(index, fn);
    }
    const std::string_view key_text = view::key_text(*doc_, entry.key);
    fn(key_text, child);
    ++index;
  }
}

template <class F>
engine::result<void> view::for_each_member_streaming(std::size_t skip,
                                                     F&& fn) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::object) {
    return engine::result<void>{};
  }
  if (!after_.valid()) {
    return std::unexpected<engine::error>{detail::view_fail_on(
        doc_, offset(), engine::error_code::custom,
        "lazy view missing cursor state").error()};
  }
  cursor walker = resume_cursor();
  for (std::size_t skipped = 0; skipped < skip; ++skipped) {
    event key_event{};
    cursor_status status = walker.next(key_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    if (key_event.container_end) {
      return engine::result<void>{};
    }
    event value_event{};
    status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    status = detail::skip_value(walker, value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
  }
  for (;;) {
    event key_event{};
    cursor_status status = walker.next(key_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    if (key_event.container_end) {
      return engine::result<void>{};
    }
    event value_event{};
    status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    const std::string_view key_text = doc_->decoded_string(key_event);
    view child = view::make_child(*doc_, value_event, walker);
    bool advanced = false;
    if (detail::event_is_container(value_event)) {
      advanced = populate_child_cache(value_event, walker);
    }
    if (!advanced) {
      status = detail::skip_value(walker, value_event);
      if (status == cursor_status::error) {
        return std::unexpected<engine::error>{walker.error()};
      }
    }
    fn(key_text, child);
  }
}

template <class F>
engine::result<void> view::for_each_element(F&& fn) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::array) {
    return engine::result<void>{};
  }
  if (!after_.valid()) {
    return std::unexpected<engine::error>{detail::view_fail_on(
        doc_, offset(), engine::error_code::custom,
        "lazy view missing cursor state").error()};
  }
  if (has_cache_slot()) {
    try {
      return for_each_element_cached(fn);
    } catch (const std::bad_alloc&) {
      doc_->invalidate_view_cache();
      return for_each_element_streaming(0, fn);
    }
  }
  return for_each_element_streaming(0, fn);
}

template <class F>
engine::result<void> view::for_each_element_cached(F&& fn) const {
  std::size_t index = 0;
  for (;;) {
    detail::child_entry entry{};
    view child;
    try {
      {
        const detail::spin_guard guard{doc_->view_cache_lock_};
        detail::child_cache_slot* slot =
            doc_->child_slot_for(event_, after_);
        if (slot == nullptr) {
          return std::unexpected<engine::error>{detail::view_fail_on(
              doc_, offset(), engine::error_code::custom,
              "lazy view missing cursor state").error()};
        }
        for (;;) {
          if (index >= slot->entries.size()) {
            if (slot->complete) {
              return engine::result<void>{};
            }
            if (slot->failed) {
              return std::unexpected<engine::error>{slot->error};
            }
            if (slot_extend(*doc_, *slot) == extend_status::error) {
              return std::unexpected<engine::error>{slot->error};
            }
            continue;
          }
          if (index < slot->validated) {
            break;
          }
          if (slot->failed) {
            return std::unexpected<engine::error>{slot->error};
          }
          if (!slot_skip_pending(*doc_, *slot)) {
            return std::unexpected<engine::error>{slot->error};
          }
        }
        entry = slot->entries[index];
        child = slot_child(*doc_, *slot, entry);
      }
    } catch (const std::bad_alloc&) {
      doc_->invalidate_view_cache();
      return for_each_element_streaming(index, fn);
    }
    fn(child);
    ++index;
  }
}

template <class F>
engine::result<void> view::for_each_element_streaming(std::size_t skip,
                                                      F&& fn) const noexcept {
  if (!valid() || event_.kind != scanner::token_kind::array) {
    return engine::result<void>{};
  }
  if (!after_.valid()) {
    return std::unexpected<engine::error>{detail::view_fail_on(
        doc_, offset(), engine::error_code::custom,
        "lazy view missing cursor state").error()};
  }
  cursor walker = resume_cursor();
  for (std::size_t skipped = 0; skipped < skip; ++skipped) {
    event value_event{};
    cursor_status status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    if (value_event.container_end) {
      return engine::result<void>{};
    }
    status = detail::skip_value(walker, value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
  }
  for (;;) {
    event value_event{};
    cursor_status status = walker.next(value_event);
    if (status == cursor_status::error) {
      return std::unexpected<engine::error>{walker.error()};
    }
    if (status == cursor_status::end) {
      return std::unexpected<engine::error>{detail::view_fail_on(
          doc_, offset(), engine::error_code::custom,
          "lazy view cursor ended before container close").error()};
    }
    if (value_event.container_end) {
      return engine::result<void>{};
    }
    view child = view::make_child(*doc_, value_event, walker);
    bool advanced = false;
    if (detail::event_is_container(value_event)) {
      advanced = populate_child_cache(value_event, walker);
    }
    if (!advanced) {
      status = detail::skip_value(walker, value_event);
      if (status == cursor_status::error) {
        return std::unexpected<engine::error>{walker.error()};
      }
    }
    fn(child);
  }
}

}  // namespace reflect::json::lazy
