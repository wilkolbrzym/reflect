module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.lazy_scan;

import reflect.engine;
import reflect.engine.format;
import reflect.json.scanner;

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

namespace detail {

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

class lazy_document {
 public:
  lazy_document() = default;
  lazy_document(const lazy_document&) = delete;
  lazy_document& operator=(const lazy_document&) = delete;
  lazy_document(lazy_document&&) noexcept = default;
  lazy_document& operator=(lazy_document&&) noexcept = default;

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

  cursor walk() const noexcept;

 private:
  friend class cursor;

  enum class mode : std::uint8_t { lazy_stage1, canonical_tape };

  std::string_view input_;
  engine::format::parse_options options_;
  std::size_t max_depth_ = 0;
  bool validate_utf8_ = true;
  mode mode_ = mode::lazy_stage1;
  std::vector<std::uint32_t> events_;
  std::vector<std::uint32_t> closes_;
  std::vector<event> eager_events_;
};

class cursor {
 public:
  explicit cursor(const lazy_document& document) noexcept;
  cursor(const cursor&) = delete;
  cursor& operator=(const cursor&) = delete;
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
  enum class tape_source : std::uint8_t { none, document, local };

  struct frame {
    std::uint32_t begin = 0;
    std::uint32_t depth = 0;
    std::uint32_t parent_count = 0;
    std::uint32_t parent_state = 0;
    scanner::token_kind kind = scanner::token_kind::null_value;
  };

  static constexpr std::size_t kInlineFrames = 32;

  const std::vector<event>* tape_events() const noexcept {
    if (tape_source_ == tape_source::document) {
      return &doc_->eager_events_;
    }
    if (tape_source_ == tape_source::local) {
      return &local_fallback_;
    }
    return nullptr;
  }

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

}  // namespace reflect::json::lazy
