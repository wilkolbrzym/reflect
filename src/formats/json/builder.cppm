module;

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.json.builder;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.serializer;

export namespace reflect::json {

namespace builder_detail {

template <class T>
inline constexpr bool unsupported = false;

template <class T>
using bare_t = std::remove_cvref_t<T>;

template <class T>
struct optional_traits : std::false_type {};

template <class T>
struct optional_traits<std::optional<T>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_optional_v = optional_traits<bare_t<T>>::value;

template <class T>
struct vector_traits : std::false_type {};

template <class T, class Allocator>
struct vector_traits<std::vector<T, Allocator>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_vector_v = vector_traits<bare_t<T>>::value;

template <class T>
struct array_traits : std::false_type {};

template <class T, std::size_t N>
struct array_traits<std::array<T, N>> : std::true_type {};

template <class T>
struct pair_traits : std::false_type {};

template <class A, class B>
struct pair_traits<std::pair<A, B>> : std::true_type {};

template <class T>
struct tuple_traits : std::false_type {};

template <class... Ts>
struct tuple_traits<std::tuple<Ts...>> : std::true_type {};

template <class T>
inline constexpr bool is_fixed_sequence_v =
    array_traits<bare_t<T>>::value || pair_traits<bare_t<T>>::value ||
    tuple_traits<bare_t<T>>::value;

template <class T>
struct map_traits : std::false_type {};

template <class Key, class Mapped, class Compare, class Allocator>
struct map_traits<std::map<Key, Mapped, Compare, Allocator>> : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
  static constexpr bool is_unordered = false;
};

template <class Key, class Mapped, class Hash, class Equal, class Allocator>
struct map_traits<std::unordered_map<Key, Mapped, Hash, Equal, Allocator>>
    : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
  static constexpr bool is_unordered = true;
};

template <class T>
inline constexpr bool is_map_v = map_traits<bare_t<T>>::value;

template <class T>
inline constexpr bool is_string_key_v =
    std::is_same_v<bare_t<T>, std::string> ||
    std::is_same_v<bare_t<T>, std::string_view>;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
concept reflectable = requires(const T& value) { reflect_fields(value); };

template <class E>
concept has_reflect_enum = std::is_enum_v<E> && requires(const E& value) {
  reflect_enum(value);
};

template <class E>
const auto& enum_table() {
  static const auto entries = reflect_enum(E{});
  return entries;
}

inline std::string_view map_key_view(const std::string& key) noexcept {
  return key;
}

inline std::string_view map_key_view(std::string_view key) noexcept {
  return key;
}


struct string_hash {
  using is_transparent = void;

  std::size_t operator()(std::string_view value) const noexcept {
    std::size_t hash = 1469598103934665603ULL;
    for (const char character : value) {
      hash ^= static_cast<std::size_t>(
          static_cast<unsigned char>(character));
      hash *= 1099511628211ULL;
    }
    return hash;
  }
};

struct string_equal {
  using is_transparent = void;

  bool operator()(std::string_view left,
                  std::string_view right) const noexcept {
    return left == right;
  }
};

// Preallocated stable errors keep allocation-failure latching independent of
// the string small-buffer capacity while the allocator is failing.
inline const engine::error stable_out_of_memory_error{
    0, "out of memory", engine::error_code::custom, 0, 0, {}};
inline const engine::error stable_storage_limit_error{
    0, "storage limit exceeded", engine::error_code::custom, 0, 0, {}};
inline const engine::error stable_type_mismatch_out_of_memory_error{
    0, "out of memory", engine::error_code::type_mismatch, 0, 0, {}};
inline const engine::error stable_trailing_data_out_of_memory_error{
    0, "out of memory", engine::error_code::trailing_data, 0, 0, {}};
inline const engine::error stable_syntax_out_of_memory_error{
    0, "out of memory", engine::error_code::syntax, 0, 0, {}};

}  // namespace builder_detail

// Options controlling deterministic construction of a JSON document.
//
// duplicate_keys:
//   reject     - duplicate object keys are a hard error (default)
//   first_wins - the first value for a key is kept, later values are discarded
//   last_wins  - the last value replaces the earlier value in place, preserving
//                the key's original insertion position
// max_depth counts open containers. A value of 1 permits a single top-level
// container with scalar children. The value is capped by
// engine::format::effective_max_depth for stack safety.
struct builder_options {
  engine::format::duplicate_keys duplicates =
      engine::format::duplicate_keys::reject;
  std::size_t max_depth = 512;
};

// Fluent JSON construction API.
//
// Values are emitted directly into engine document storage while an explicit
// frame stack tracks open containers; temporary entry, element, and key-byte
// buffers accumulate pending container contents until the container closes.
// Structural misuse (keys outside objects, closing the wrong container,
// duplicate keys, exceeding max_depth, non-finite numbers, values after the
// root value) latches the first error; all subsequent chained operations become
// no-ops. Inspect state with ok(), failed(), error(), complete(), empty(),
// depth(), and clear().
//
// The builder preserves insertion order exactly. build() and str() consume the
// completed value and reset the builder for reuse; clear() discards any
// partial or failed state. Errors from build() due to unfinished input do not
// latch, so the caller may finish the document and call build() again.
//
// The builder emits directly into engine::builder document storage and shares
// its 32-bit node, text, element, and member storage limits. Allocation and
// storage-limit failures in construction, container close, build(), and value
// conversion are caught and latched as sticky custom errors with
// allocation-free messages; a failed container close keeps its frame open
// before reporting the error. str() returns an error without consuming the
// staged value when compilation or serialization hits an allocation or
// storage-limit failure.
class builder {
 private:
  enum class pending_action : std::uint8_t {
    insert,
    replace,
    skip,
  };

  struct frame {
    static constexpr std::size_t no_key =
        std::numeric_limits<std::size_t>::max();
    // Small objects are common; scan their keys linearly and only allocate a
    // hash index once the frame grows past the threshold.
    static constexpr std::size_t linear_key_limit = 8;

    bool object = false;
    bool key_ready = false;
    bool hash_index = false;
    pending_action action = pending_action::insert;
    std::size_t existing = 0;
    std::size_t entry_mark = 0;
    std::size_t element_mark = 0;
    std::size_t key_mark = 0;
    std::size_t pending_key = 0;
    std::size_t pending_length = 0;
    using index_map =
        std::unordered_map<std::string, std::size_t,
                           builder_detail::string_hash,
                           builder_detail::string_equal>;
    index_map index;

    void reset_key() noexcept {
      key_ready = false;
      action = pending_action::insert;
      existing = 0;
      pending_key = 0;
      pending_length = 0;
    }
  };

  static engine::error make_error(engine::error_code code,
                                  std::string message) {
    return engine::error{0, std::move(message), code, 0, 0, {}};
  }

  void latch(engine::error_code code, std::string message) {
    if (!failed_) {
      error_ = make_error(code, std::move(message));
      stable_error_ = nullptr;
      failed_ = true;
    }
  }

  void latch(engine::error problem) {
    if (!failed_) {
      error_ = std::move(problem);
      stable_error_ = nullptr;
      failed_ = true;
    }
  }

  void latch_stable(const engine::error& problem) noexcept {
    if (!failed_) {
      stable_error_ = &problem;
      failed_ = true;
    }
  }

  void latch_out_of_memory() noexcept {
    latch_stable(builder_detail::stable_out_of_memory_error);
  }

  void latch_storage_limit() noexcept {
    latch_stable(builder_detail::stable_storage_limit_error);
  }

  void latch_text(engine::error_code code,
                  std::string_view message) noexcept {
    if (failed_) {
      return;
    }
    try {
      latch(code, std::string{message});
    } catch (...) {
      if (code == engine::error_code::syntax) {
        latch_stable(builder_detail::stable_syntax_out_of_memory_error);
      } else if (code == engine::error_code::trailing_data) {
        latch_stable(
            builder_detail::stable_trailing_data_out_of_memory_error);
      } else if (code == engine::error_code::type_mismatch) {
        latch_stable(
            builder_detail::stable_type_mismatch_out_of_memory_error);
      } else {
        latch_out_of_memory();
      }
    }
  }

  engine::builder& out() {
    if (!out_) {
      out_.emplace();
    }
    return *out_;
  }

  std::string_view key_view_at(std::size_t offset,
                               std::size_t length) const noexcept {
    if (length == 0) {
      return {};
    }
    return std::string_view{key_bytes_.data() + offset, length};
  }

  std::size_t append_key_bytes(std::string_view name) {
    const std::size_t offset = key_bytes_.size();
    if (!name.empty()) {
      key_bytes_.append(name.data(), name.size());
    }
    return offset;
  }

  bool skip_current_object_value() const noexcept {
    if (stack_.empty()) {
      return false;
    }
    const frame& top = stack_.back();
    return top.object && top.action == pending_action::skip;
  }

  void reset_current_key() noexcept {
    if (!stack_.empty()) {
      stack_.back().reset_key();
    }
  }

  void latch_conversion_exception(engine::error_code code,
                                  const std::exception& exception) noexcept {
    if (failed_) {
      return;
    }
    try {
      latch(code,
            std::string{"value conversion failed: "} + exception.what());
    } catch (const std::bad_alloc&) {
      if (code == engine::error_code::type_mismatch) {
        latch_stable(
            builder_detail::stable_type_mismatch_out_of_memory_error);
      } else {
        latch_out_of_memory();
      }
    }
  }

  void latch_conversion_unknown() noexcept {
    if (failed_) {
      return;
    }
    try {
      latch(engine::error_code::custom,
            "value conversion failed with an unknown exception");
    } catch (const std::bad_alloc&) {
      latch_out_of_memory();
    }
  }

  bool ensure_value_slot() {
    if (failed_) {
      return false;
    }
    if (stack_.empty()) {
      if (root_.has_value()) {
        latch_text(engine::error_code::trailing_data,
                   "a root value is already present; call clear() before "
                   "building another");
        return false;
      }
      return true;
    }
    frame& top = stack_.back();
    if (top.object && !top.key_ready) {
      latch_text(engine::error_code::syntax,
                 "object value requires key() before the value");
      return false;
    }
    return true;
  }

  bool ensure_parent_value_slot() {
    if (failed_) {
      return false;
    }
    if (stack_.size() <= 1) {
      if (root_.has_value()) {
        latch(engine::error_code::trailing_data,
              "a root value is already present; call clear() before "
              "building another");
        return false;
      }
      return true;
    }
    frame& parent = stack_[stack_.size() - 2];
    if (parent.object && !parent.key_ready) {
      latch(engine::error_code::syntax,
            "object value requires key() before the value");
      return false;
    }
    return true;
  }

  std::size_t find_object_key(frame& top, std::string_view name) {
    if (top.hash_index) {
      const auto found = top.index.find(name);
      return found == top.index.end() ? frame::no_key : found->second;
    }
    const std::size_t count = entries_.size() - top.entry_mark;
    if (count >= frame::linear_key_limit) {
      frame::index_map built;
      built.reserve(count + 1);
      for (std::size_t index = top.entry_mark; index < entries_.size();
           ++index) {
        const engine::builder::range_entry& entry = entries_[index];
        built.emplace(
            std::string{key_view_at(entry.key_offset, entry.key_length)},
            index);
      }
      top.index.swap(built);
      top.hash_index = true;
      const auto found = top.index.find(name);
      return found == top.index.end() ? frame::no_key : found->second;
    }
    for (std::size_t index = top.entry_mark; index < entries_.size();
         ++index) {
      const engine::builder::range_entry& entry = entries_[index];
      if (key_view_at(entry.key_offset, entry.key_length) == name) {
        return index;
      }
    }
    return frame::no_key;
  }

  std::uint32_t finish_object(std::size_t entry_mark,
                              std::size_t key_mark) {
    const std::size_t count = entries_.size() - entry_mark;
    if (count == 0) {
      entries_.resize(entry_mark);
      key_bytes_.resize(key_mark);
      return out().make_object_from_ranges(nullptr, 0);
    }
    const std::string_view key_block{key_bytes_.data() + key_mark,
                                     key_bytes_.size() - key_mark};
    const std::uint32_t base = out().append_text(key_block);
    for (std::size_t index = entry_mark; index < entries_.size(); ++index) {
      engine::builder::range_entry& entry = entries_[index];
      entry.key_offset = static_cast<std::uint32_t>(
          base + (entry.key_offset - key_mark));
    }
    const std::uint32_t result = out().make_object_from_ranges(
        entries_.data() + entry_mark, count);
    entries_.resize(entry_mark);
    key_bytes_.resize(key_mark);
    return result;
  }

  std::uint32_t finish_array(std::size_t element_mark) {
    const std::size_t count = elements_.size() - element_mark;
    const std::uint32_t result = out().make_array_from(
        count == 0 ? nullptr : elements_.data() + element_mark, count);
    elements_.resize(element_mark);
    return result;
  }

  void attach_frame(frame& target, std::uint32_t node) {
    if (!target.object) {
      elements_.push_back(node);
      return;
    }
    if (target.action == pending_action::skip) {
      target.reset_key();
      return;
    }
    if (target.action == pending_action::replace) {
      entries_[target.existing].value_index = node;
      target.reset_key();
      return;
    }
    if (target.hash_index) {
      std::string key{
          key_view_at(target.pending_key, target.pending_length)};
      entries_.push_back(engine::builder::range_entry{
          static_cast<std::uint32_t>(target.pending_key),
          static_cast<std::uint32_t>(target.pending_length), node});
      try {
        target.index.emplace(std::move(key), entries_.size() - 1U);
      } catch (...) {
        entries_.pop_back();
        throw;
      }
      target.reset_key();
      return;
    }
    entries_.push_back(engine::builder::range_entry{
        static_cast<std::uint32_t>(target.pending_key),
        static_cast<std::uint32_t>(target.pending_length), node});
    target.reset_key();
  }

  void attach_root_or_top(std::uint32_t node) {
    if (stack_.empty()) {
      root_ = node;
      return;
    }
    attach_frame(stack_.back(), node);
  }

  bool build_validation_error(engine::error& problem) const {
    if (!stack_.empty()) {
      const frame& top = stack_.back();
      if (top.object && top.key_ready) {
        problem = make_error(
            engine::error_code::syntax,
            "cannot build: key '" +
                std::string{key_view_at(top.pending_key, top.pending_length)} +
                "' has no value");
        return true;
      }
      problem = make_error(
          engine::error_code::syntax,
          top.object ? "cannot build: unclosed object"
                     : "cannot build: unclosed array");
      return true;
    }
    if (!root_.has_value()) {
      problem = make_error(engine::error_code::syntax,
                           "cannot build: document has no root value");
      return true;
    }
    return false;
  }

  builder& open_container(bool object);

  builder& close_container(bool object);

  bool convert_value(const engine::value& input, std::size_t depth,
                     std::uint32_t& out_index, engine::error& problem);

  template <class T>
  bool convert_reflected(const T& input, std::size_t depth,
                         std::uint32_t& out_index, engine::error& problem);

  builder_options options_{};
  std::vector<frame> stack_;
  std::vector<engine::builder::range_entry> entries_;
  std::vector<std::uint32_t> elements_;
  std::string key_bytes_;
  std::optional<std::uint32_t> root_;
  std::optional<engine::document> completed_;
  std::optional<engine::builder> out_;
  engine::error error_{};
  const engine::error* stable_error_ = nullptr;
  bool failed_ = false;

 public:
  explicit builder(builder_options options = {})
      : options_(std::move(options)) {}

  builder(const builder&) = delete;
  builder& operator=(const builder&) = delete;
  builder(builder&&) noexcept = default;
  builder& operator=(builder&&) noexcept;

  // Containers and object keys.
  builder& begin_object() { return open_container(true); }
  builder& begin_array() { return open_container(false); }
  builder& end_object() { return close_container(true); }
  builder& end_array() { return close_container(false); }
  builder& key(std::string_view name);

  // Scalar values as the next array element, object member value, or root.
  builder& null();
  builder& boolean(bool input);
  builder& integer(std::int64_t input);
  builder& number(double input);
  builder& string(std::string_view input);

  // Reflection-backed value insertion. Scalars, strings, null pointers,
  // optional, vector, and types with reflect_fields() are supported. Nested
  // containers must respect builder_options::max_depth.
  template <class T>
  builder& value(const T& input);

  // Embed an existing document or value. The data is copied into document
  // storage, so the source may be destroyed immediately afterwards.
  builder& value(const engine::value& input);
  builder& value(const engine::document& input) { return value(input.root()); }

  // Finalize the current value. A successful call consumes the value and
  // resets the builder; failed validation leaves the builder usable.
  engine::result<engine::document> build();

  // Convenience: build() followed by deterministic serialization. Consumes the
  // value on success. Failed sticky errors are returned unchanged.
  engine::result<std::string> str(const write_options& options = {});

  // Reset all state, including a latched error, while keeping options.
  void clear() noexcept;

  // State inspection.
  bool ok() const noexcept { return !failed_; }
  bool failed() const noexcept { return failed_; }
  const engine::error& error() const noexcept {
    return stable_error_ != nullptr ? *stable_error_ : error_;
  }
  bool empty() const noexcept {
    return stack_.empty() && !root_.has_value();
  }
  bool complete() const noexcept {
    return !failed_ && stack_.empty() && root_.has_value();
  }
  std::size_t depth() const noexcept { return stack_.size(); }
  const builder_options& options() const noexcept { return options_; }
};

inline builder& builder::operator=(builder&& other) noexcept {
  if (this != &other) {
    options_ = std::move(other.options_);
    stack_ = std::move(other.stack_);
    entries_ = std::move(other.entries_);
    elements_ = std::move(other.elements_);
    key_bytes_ = std::move(other.key_bytes_);
    root_ = other.root_;
    completed_ = std::move(other.completed_);
    out_ = std::move(other.out_);
    error_ = std::move(other.error_);
    stable_error_ = other.stable_error_;
    failed_ = other.failed_;
  }
  return *this;
}

inline builder& builder::key(std::string_view name) {
  if (failed_) {
    return *this;
  }
  try {
    if (stack_.empty() || !stack_.back().object) {
      latch(engine::error_code::type_mismatch,
            "key() is only valid inside an object");
      return *this;
    }
    frame& top = stack_.back();
    if (top.key_ready) {
      latch(engine::error_code::syntax,
            "key() called before the previous key '" +
                std::string{key_view_at(top.pending_key, top.pending_length)} +
                "' received a value");
      return *this;
    }
    const std::size_t found = find_object_key(top, name);
    if (found != frame::no_key) {
      switch (options_.duplicates) {
        case engine::format::duplicate_keys::reject:
          latch(engine::error_code::duplicate_key,
                "duplicate object key '" + std::string{name} + "'");
          return *this;
        case engine::format::duplicate_keys::first_wins:
          top.action = pending_action::skip;
          top.existing = found;
          break;
        case engine::format::duplicate_keys::last_wins:
          top.action = pending_action::replace;
          top.existing = found;
          break;
      }
      top.pending_key = entries_[found].key_offset;
      top.pending_length = entries_[found].key_length;
      top.key_ready = true;
      return *this;
    }
    top.pending_key = append_key_bytes(name);
    top.pending_length = name.size();
    top.key_ready = true;
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::open_container(bool object) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (stack_.size() >=
        std::min(options_.max_depth, engine::format::hard_max_depth)) {
      latch(engine::error_code::max_depth, "maximum nesting depth exceeded");
      return *this;
    }
    stack_.emplace_back();
    frame& top = stack_.back();
    top.object = object;
    top.entry_mark = entries_.size();
    top.element_mark = elements_.size();
    top.key_mark = key_bytes_.size();
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::close_container(bool object) {
  if (failed_) {
    return *this;
  }
  try {
    if (stack_.empty()) {
      latch(engine::error_code::type_mismatch,
            object ? "end_object() without matching begin_object()"
                   : "end_array() without matching begin_array()");
      return *this;
    }
    frame& top = stack_.back();
    if (top.object != object) {
      latch(engine::error_code::type_mismatch,
            object ? "end_object() cannot close an array"
                   : "end_array() cannot close an object");
      return *this;
    }
    if (top.object && top.key_ready) {
      latch(engine::error_code::syntax,
            "object key '" +
                std::string{key_view_at(top.pending_key,
                                        top.pending_length)} +
                "' has no value");
      return *this;
    }
    if (!ensure_parent_value_slot()) {
      return *this;
    }
    const std::uint32_t node =
        object ? finish_object(top.entry_mark, top.key_mark)
               : finish_array(top.element_mark);
    if (stack_.size() == 1) {
      root_ = node;
    } else {
      attach_frame(stack_[stack_.size() - 2], node);
    }
    stack_.pop_back();
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::null() {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    attach_root_or_top(out().make_null());
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::boolean(bool input) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    attach_root_or_top(out().make_bool(input));
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::integer(std::int64_t input) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    attach_root_or_top(out().make_int64(input));
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::number(double input) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    if (!std::isfinite(input)) {
      latch(engine::error_code::number_out_of_range,
            "number() requires a finite double value");
      return *this;
    }
    attach_root_or_top(out().make_double(input));
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::string(std::string_view input) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    attach_root_or_top(out().make_string(input));
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  }
}

inline builder& builder::value(const engine::value& input) {
  if (failed_) {
    return *this;
  }
  try {
    if (!ensure_value_slot()) {
      return *this;
    }
    if (skip_current_object_value()) {
      reset_current_key();
      return *this;
    }
    std::uint32_t node = 0;
    engine::error problem;
    if (!convert_value(input, stack_.size(), node, problem)) {
      latch(std::move(problem));
      return *this;
    }
    attach_root_or_top(node);
    return *this;
  } catch (const std::invalid_argument& exception) {
    latch_conversion_exception(engine::error_code::type_mismatch,
                               exception);
    return *this;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return *this;
  } catch (const std::length_error&) {
    latch_storage_limit();
    return *this;
  } catch (const std::exception& exception) {
    latch_conversion_exception(engine::error_code::custom, exception);
    return *this;
  } catch (...) {
    latch_conversion_unknown();
    return *this;
  }
}

template <class T>
inline bool builder::convert_reflected(const T& input, std::size_t depth,
                                       std::uint32_t& out_index,
                                       engine::error& problem) {
  using bare = std::remove_cvref_t<T>;
  const std::size_t limit =
      std::min(options_.max_depth, engine::format::hard_max_depth);
  if constexpr (std::is_same_v<bare, bool>) {
    out_index = out().make_bool(input);
    return true;
  } else if constexpr (std::is_integral_v<bare>) {
    if constexpr (std::is_signed_v<bare>) {
      out_index = out().make_int64(static_cast<std::int64_t>(input));
    } else {
      constexpr std::uint64_t signed_limit = static_cast<std::uint64_t>(
          std::numeric_limits<std::int64_t>::max());
      const std::uint64_t wide = static_cast<std::uint64_t>(input);
      if (wide > signed_limit) {
        out_index = out().make_double(static_cast<double>(wide));
      } else {
        out_index = out().make_int64(static_cast<std::int64_t>(wide));
      }
    }
    return true;
  } else if constexpr (std::is_floating_point_v<bare>) {
    const double value = static_cast<double>(input);
    if (!std::isfinite(value)) {
      problem = make_error(engine::error_code::number_out_of_range,
                           "value contains a non-finite number");
      return false;
    }
    out_index = out().make_double(value);
    return true;
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    out_index = out().make_string(std::string_view{input});
    return true;
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (builder_detail::has_reflect_enum<bare>) {
      const auto& entries = builder_detail::enum_table<bare>();
      std::string_view name;
      bool found = false;
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.value == input
                  ? (name = entry.name, found = true)
                  : false),
             ...);
          },
          entries);
      if (!found) {
        problem = make_error(engine::error_code::type_mismatch,
                             "enum value is not listed in reflect_enum");
        return false;
      }
      out_index = out().make_string(name);
      return true;
    } else {
      using underlying = std::underlying_type_t<bare>;
      return convert_reflected(static_cast<underlying>(input), depth,
                               out_index, problem);
    }
  } else if constexpr (builder_detail::is_optional_v<bare>) {
    if (!input.has_value()) {
      out_index = out().make_null();
      return true;
    }
    return convert_reflected(*input, depth, out_index, problem);
  } else if constexpr (builder_detail::is_vector_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    using element_type =
        typename builder_detail::vector_traits<bare>::value_type;
    const std::size_t mark = elements_.size();
    elements_.reserve(mark + input.size());
    if constexpr (std::is_same_v<element_type, bool>) {
      for (const bool item : input) {
        elements_.push_back(out().make_bool(item));
      }
    } else {
      for (const auto& item : input) {
        std::uint32_t child = 0;
        if (!convert_reflected(item, depth + 1, child, problem)) {
          return false;
        }
        elements_.push_back(child);
      }
    }
    out_index = finish_array(mark);
    return true;
  } else if constexpr (builder_detail::is_fixed_sequence_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    const std::size_t mark = elements_.size();
    elements_.reserve(mark + std::tuple_size_v<bare>);
    bool ok = true;
    std::apply(
        [&](const auto&... element) {
          auto add_element = [&](const auto& item) {
            if (!ok) {
              return;
            }
            std::uint32_t child = 0;
            if (!convert_reflected(item, depth + 1, child, problem)) {
              ok = false;
              return;
            }
            elements_.push_back(child);
          };
          (add_element(element), ...);
        },
        input);
    if (!ok) {
      return false;
    }
    out_index = finish_array(mark);
    return true;
  } else if constexpr (builder_detail::is_map_v<bare>) {
    using traits = builder_detail::map_traits<bare>;
    using key_type = typename traits::key_type;
    if constexpr (!builder_detail::is_string_key_v<key_type>) {
      static_assert(builder_detail::unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return false;
    } else {
      if (depth >= limit) {
        problem = make_error(engine::error_code::max_depth,
                             "maximum nesting depth exceeded");
        return false;
      }
      const std::size_t entry_mark = entries_.size();
      const std::size_t key_mark = key_bytes_.size();
      entries_.reserve(entry_mark + input.size());
      bool ok = true;
      auto add_entry = [&](const auto& entry) {
        if (!ok) {
          return;
        }
        std::uint32_t child = 0;
        if (!convert_reflected(entry.second, depth + 1, child, problem)) {
          ok = false;
          return;
        }
        const std::string_view key =
            builder_detail::map_key_view(entry.first);
        const std::size_t offset = append_key_bytes(key);
        entries_.push_back(engine::builder::range_entry{
            static_cast<std::uint32_t>(offset),
            static_cast<std::uint32_t>(key.size()), child});
      };
      if constexpr (traits::is_unordered) {
        std::vector<const typename bare::value_type*> ordered;
        ordered.reserve(input.size());
        for (const auto& entry : input) {
          ordered.push_back(&entry);
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto* left, const auto* right) {
                    return builder_detail::map_key_view(left->first) <
                           builder_detail::map_key_view(right->first);
                  });
        for (const auto* entry : ordered) {
          add_entry(*entry);
        }
      } else {
        for (const auto& entry : input) {
          add_entry(entry);
        }
      }
      if (!ok) {
        return false;
      }
      out_index = finish_object(entry_mark, key_mark);
      return true;
    }
  } else if constexpr (builder_detail::reflectable<bare> ||
                       engine::has_reflect_bases_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    const std::size_t entry_mark = entries_.size();
    const std::size_t key_mark = key_bytes_.size();
    bool ok = true;
    engine::detail::for_each_field(
        input, [&](std::string_view name, const auto& item) {
          if (!ok) {
            return;
          }
          for (std::size_t index = entry_mark; index < entries_.size();
               ++index) {
            const engine::builder::range_entry& entry = entries_[index];
            if (key_view_at(entry.key_offset, entry.key_length) == name) {
              problem = make_error(
                  engine::error_code::duplicate_key,
                  "duplicate reflected field name '" + std::string{name} + "'");
              ok = false;
              return;
            }
          }
          std::uint32_t child = 0;
          if (!convert_reflected(item, depth + 1, child, problem)) {
            ok = false;
            return;
          }
          const std::size_t offset = append_key_bytes(name);
          entries_.push_back(engine::builder::range_entry{
              static_cast<std::uint32_t>(offset),
              static_cast<std::uint32_t>(name.size()), child});
        });
    if (!ok) {
      return false;
    }
    out_index = finish_object(entry_mark, key_mark);
    return true;
  } else {
    static_assert(builder_detail::unsupported<bare>,
                  "type is not supported by builder::value");
    return false;
  }
}

template <class T>
builder& builder::value(const T& input) {
  if (failed_) {
    return *this;
  }
  using bare = std::remove_cvref_t<T>;
  if constexpr (std::is_null_pointer_v<bare>) {
    return null();
  } else if constexpr (std::is_same_v<bare, bool>) {
    return boolean(input);
  } else if constexpr (std::is_integral_v<bare>) {
    if constexpr (std::is_signed_v<bare>) {
      return integer(static_cast<std::int64_t>(input));
    } else {
      constexpr std::uint64_t limit = static_cast<std::uint64_t>(
          std::numeric_limits<std::int64_t>::max());
      const std::uint64_t wide = static_cast<std::uint64_t>(input);
      if (wide > limit) {
        return number(static_cast<double>(wide));
      }
      return integer(static_cast<std::int64_t>(wide));
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    return number(static_cast<double>(input));
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    return string(std::string_view(input));
  } else if constexpr (std::is_pointer_v<bare> &&
                       std::is_same_v<
                           std::remove_cv_t<std::remove_pointer_t<bare>>,
                           char>) {
    if (input == nullptr) {
      return null();
    }
    return string(std::string_view(input));
  } else if constexpr (std::is_array_v<bare> &&
                       std::is_same_v<
                           std::remove_cv_t<std::remove_extent_t<bare>>,
                           char>) {
    constexpr std::size_t size = std::extent_v<bare>;
    std::string_view view{input, size};
    if (size > 0 && input[size - 1] == '\0') {
      view.remove_suffix(1);
    }
    return string(view);
  } else {
    try {
      if (!ensure_value_slot()) {
        return *this;
      }
      if (skip_current_object_value()) {
        reset_current_key();
        return *this;
      }
    } catch (const std::bad_alloc&) {
      latch_out_of_memory();
      return *this;
    } catch (const std::length_error&) {
      latch_storage_limit();
      return *this;
    }
    std::uint32_t node = 0;
    engine::error problem;
    try {
      if (!convert_reflected(input, stack_.size(), node, problem)) {
        latch(std::move(problem));
        return *this;
      }
      attach_root_or_top(node);
    } catch (const std::invalid_argument& exception) {
      latch_conversion_exception(engine::error_code::type_mismatch,
                                 exception);
      return *this;
    } catch (const std::bad_alloc&) {
      latch_out_of_memory();
      return *this;
    } catch (const std::length_error&) {
      latch_storage_limit();
      return *this;
    } catch (const std::exception& exception) {
      latch_conversion_exception(engine::error_code::custom, exception);
      return *this;
    } catch (...) {
      latch_conversion_unknown();
      return *this;
    }
    return *this;
  }
}

inline bool builder::convert_value(const engine::value& input,
                                   std::size_t depth,
                                   std::uint32_t& out_index,
                                   engine::error& problem) {
  const std::size_t limit =
      std::min(options_.max_depth, engine::format::hard_max_depth);
  switch (input.type()) {
    case engine::kind::null_value:
      out_index = out().make_null();
      return true;
    case engine::kind::boolean:
      out_index = out().make_bool(input.as_bool());
      return true;
    case engine::kind::integer:
      out_index = out().make_int64(input.as_int64());
      return true;
    case engine::kind::floating:
      if (!std::isfinite(input.as_double())) {
        problem = make_error(engine::error_code::number_out_of_range,
                             "value contains a non-finite number");
        return false;
      }
      out_index = out().make_double(input.as_double());
      return true;
    case engine::kind::string:
      out_index = out().make_string(input.as_string());
      return true;
    case engine::kind::array: {
      if (depth >= limit) {
        problem = make_error(engine::error_code::max_depth,
                             "maximum nesting depth exceeded");
        return false;
      }
      const std::size_t mark = elements_.size();
      elements_.reserve(mark + input.size());
      for (std::size_t index = 0; index < input.size(); ++index) {
        std::uint32_t child = 0;
        if (!convert_value(input[index], depth + 1, child, problem)) {
          return false;
        }
        elements_.push_back(child);
      }
      out_index = finish_array(mark);
      return true;
    }
    case engine::kind::object: {
      if (depth >= limit) {
        problem = make_error(engine::error_code::max_depth,
                             "maximum nesting depth exceeded");
        return false;
      }
      const std::size_t entry_mark = entries_.size();
      const std::size_t key_mark = key_bytes_.size();
      entries_.reserve(entry_mark + input.size());
      const bool reject =
          options_.duplicates == engine::format::duplicate_keys::reject;
      const bool use_index = input.size() > 8;
      std::unordered_map<std::string_view, std::size_t,
                         builder_detail::string_hash,
                         builder_detail::string_equal>
          index_by_key;
      if (use_index) {
        index_by_key.reserve(input.size());
      }
      for (std::size_t index = 0; index < input.size(); ++index) {
        const std::string_view key_view = input.key_at(index);
        std::size_t existing = frame::no_key;
        bool duplicate = false;
        if (use_index) {
          const auto found = index_by_key.find(key_view);
          if (found != index_by_key.end()) {
            duplicate = true;
            existing = found->second;
          }
        } else {
          for (std::size_t member = entry_mark; member < entries_.size();
               ++member) {
            const engine::builder::range_entry& entry = entries_[member];
            if (key_view_at(entry.key_offset, entry.key_length) == key_view) {
              duplicate = true;
              existing = member;
              break;
            }
          }
        }
        if (duplicate && reject) {
          problem = make_error(
              engine::error_code::duplicate_key,
              "duplicate object key '" + std::string{key_view} + "'");
          return false;
        }
        if (duplicate && options_.duplicates ==
                           engine::format::duplicate_keys::first_wins) {
          continue;
        }
        std::uint32_t child = 0;
        if (!convert_value(input[index], depth + 1, child, problem)) {
          return false;
        }
        if (duplicate) {
          entries_[existing].value_index = child;
          continue;
        }
        const std::size_t offset = append_key_bytes(key_view);
        if (use_index) {
          index_by_key.emplace(key_view, entries_.size());
        }
        entries_.push_back(engine::builder::range_entry{
            static_cast<std::uint32_t>(offset),
            static_cast<std::uint32_t>(key_view.size()), child});
      }
      out_index = finish_object(entry_mark, key_mark);
      return true;
    }
  }
  problem = make_error(engine::error_code::custom, "unsupported value kind");
  return false;
}

inline engine::result<engine::document> builder::build() {
  if (failed_) {
    return std::unexpected<engine::error>{error()};
  }
  try {
    if (completed_) {
      engine::document doc = std::move(*completed_);
      clear();
      return doc;
    }
    engine::error problem;
    if (build_validation_error(problem)) {
      return std::unexpected<engine::error>{std::move(problem)};
    }
    engine::document doc = out().finish(*root_);
    clear();
    return doc;
  } catch (const std::bad_alloc&) {
    latch_out_of_memory();
    return std::unexpected<engine::error>{error()};
  } catch (const std::length_error&) {
    latch_storage_limit();
    return std::unexpected<engine::error>{error()};
  }
}

inline engine::result<std::string> builder::str(const write_options& options) {
  if (failed_) {
    return std::unexpected<engine::error>{error()};
  }
  try {
    if (!completed_) {
      engine::error problem;
      if (build_validation_error(problem)) {
        return std::unexpected<engine::error>{std::move(problem)};
      }
      completed_.emplace(out().finish(*root_));
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected<engine::error>{
        builder_detail::stable_out_of_memory_error};
  } catch (const std::length_error&) {
    return std::unexpected<engine::error>{
        builder_detail::stable_storage_limit_error};
  }
  try {
    std::string text = reflect::json::stringify(*completed_, options);
    clear();
    return text;
  } catch (const std::bad_alloc&) {
    return std::unexpected<engine::error>{
        builder_detail::stable_out_of_memory_error};
  } catch (const std::length_error&) {
    return std::unexpected<engine::error>{
        builder_detail::stable_storage_limit_error};
  }
}

inline void builder::clear() noexcept {
  stack_.clear();
  entries_.clear();
  elements_.clear();
  key_bytes_.clear();
  root_.reset();
  completed_.reset();
  out_.reset();
  error_ = engine::error{};
  stable_error_ = nullptr;
  failed_ = false;
}

}  // namespace reflect::json
