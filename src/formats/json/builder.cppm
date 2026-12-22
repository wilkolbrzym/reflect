module;

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

export module reflect.json.builder;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.serializer;

export namespace reflect::json {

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

// Fluent, exception-free JSON construction API.
//
// Values are staged in an explicit frame stack and compiled to an
// engine::document only by build() or str(). Structural misuse (keys outside
// objects, closing the wrong container, duplicate keys, exceeding max_depth,
// non-finite numbers, values after the root value) latches the first error;
// all subsequent chained operations become no-ops. Inspect state with
// ok(), failed(), error(), complete(), empty(), depth(), and clear().
//
// The builder preserves insertion order exactly. build() and str() consume the
// completed value and reset the builder for reuse; clear() discards any
// partial or failed state. Errors from build() due to unfinished input do not
// latch, so the caller may finish the document and call build() again.
class builder {
 private:
  enum class pending_action : std::uint8_t {
    insert,
    replace,
    skip,
  };

  struct staged_node {
    engine::kind type = engine::kind::null_value;
    bool boolean = false;
    std::int64_t integer = 0;
    double floating = 0.0;
    std::string text;
    std::vector<staged_node> elements;
    std::vector<std::string> keys;
    std::vector<staged_node> members;
  };

  struct frame {
    bool object = false;
    bool key_ready = false;
    pending_action action = pending_action::insert;
    std::size_t existing = 0;
    std::string pending_key;
    std::vector<std::string> keys;
    std::vector<staged_node> items;

    void reset_key() noexcept {
      key_ready = false;
      action = pending_action::insert;
      existing = 0;
      pending_key.clear();
    }
  };

  static engine::error make_error(engine::error_code code,
                                  std::string message) {
    return engine::error{0, std::move(message), code, 0, 0, {}};
  }

  void latch(engine::error_code code, std::string message) {
    if (!failed_) {
      error_ = make_error(code, std::move(message));
      failed_ = true;
    }
  }

  void latch(engine::error problem) {
    if (!failed_) {
      error_ = std::move(problem);
      failed_ = true;
    }
  }

  bool ensure_value_slot() {
    if (failed_) {
      return false;
    }
    if (stack_.empty()) {
      if (root_.has_value()) {
        latch(engine::error_code::trailing_data,
              "a root value is already present; call clear() before "
              "building another");
        return false;
      }
      return true;
    }
    frame& top = stack_.back();
    if (top.object && !top.key_ready) {
      latch(engine::error_code::syntax,
            "object value requires key() before the value");
      return false;
    }
    return true;
  }

  void attach_ready(staged_node node) {
    if (stack_.empty()) {
      root_ = std::move(node);
      return;
    }
    frame& top = stack_.back();
    if (!top.object) {
      top.items.push_back(std::move(node));
      return;
    }
    if (top.action == pending_action::skip) {
      top.reset_key();
      return;
    }
    if (top.action == pending_action::replace) {
      top.items[top.existing] = std::move(node);
      top.reset_key();
      return;
    }
    top.keys.push_back(std::move(top.pending_key));
    top.pending_key.clear();
    top.items.push_back(std::move(node));
    top.reset_key();
  }

  builder& open_container(bool object);

  builder& close_container(bool object);

  bool convert_value(const engine::value& input, std::size_t depth,
                     staged_node& out, engine::error& problem) const;

  static std::uint32_t compile_node(engine::builder& out,
                                    const staged_node& node);

  builder_options options_{};
  std::vector<frame> stack_;
  std::optional<staged_node> root_;
  engine::error error_{};
  bool failed_ = false;

 public:
  explicit builder(builder_options options = {})
      : options_(std::move(options)) {}

  builder(const builder&) = delete;
  builder& operator=(const builder&) = delete;
  builder(builder&&) noexcept = default;
  builder& operator=(builder&&) noexcept = default;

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

  // Embed an existing document or value. The data is copied into the staged
  // tree, so the source may be destroyed immediately afterwards.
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
  const engine::error& error() const noexcept { return error_; }
  bool empty() const noexcept {
    return stack_.empty() && !root_.has_value();
  }
  bool complete() const noexcept {
    return !failed_ && stack_.empty() && root_.has_value();
  }
  std::size_t depth() const noexcept { return stack_.size(); }
  const builder_options& options() const noexcept { return options_; }
};

inline builder& builder::key(std::string_view name) {
  if (failed_) {
    return *this;
  }
  if (stack_.empty() || !stack_.back().object) {
    latch(engine::error_code::type_mismatch,
          "key() is only valid inside an object");
    return *this;
  }
  frame& top = stack_.back();
  if (top.key_ready) {
    latch(engine::error_code::syntax,
          "key() called before the previous key '" + top.pending_key +
              "' received a value");
    return *this;
  }
  std::size_t found = 0;
  bool duplicate = false;
  for (std::size_t index = 0; index < top.keys.size(); ++index) {
    if (top.keys[index] == name) {
      found = index;
      duplicate = true;
      break;
    }
  }
  if (duplicate) {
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
  }
  top.pending_key = std::string{name};
  top.key_ready = true;
  return *this;
}

inline builder& builder::open_container(bool object) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (stack_.size() >= std::min(options_.max_depth, engine::format::hard_max_depth)) {
    latch(engine::error_code::max_depth, "maximum nesting depth exceeded");
    return *this;
  }
  frame next;
  next.object = object;
  stack_.push_back(std::move(next));
  return *this;
}

inline builder& builder::close_container(bool object) {
  if (failed_) {
    return *this;
  }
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
          "object key '" + top.pending_key + "' has no value");
    return *this;
  }
  frame finished = std::move(top);
  stack_.pop_back();
  staged_node node;
  if (object) {
    node.type = engine::kind::object;
    node.keys = std::move(finished.keys);
    node.members = std::move(finished.items);
  } else {
    node.type = engine::kind::array;
    node.elements = std::move(finished.items);
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::null() {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  staged_node node;
  node.type = engine::kind::null_value;
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::boolean(bool input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  staged_node node;
  node.type = engine::kind::boolean;
  node.boolean = input;
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::integer(std::int64_t input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  staged_node node;
  node.type = engine::kind::integer;
  node.integer = input;
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::number(double input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (!std::isfinite(input)) {
    latch(engine::error_code::number_out_of_range,
          "number() requires a finite double value");
    return *this;
  }
  staged_node node;
  node.type = engine::kind::floating;
  node.floating = input;
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::string(std::string_view input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  staged_node node;
  node.type = engine::kind::string;
  node.text = std::string{input};
  attach_ready(std::move(node));
  return *this;
}

inline builder& builder::value(const engine::value& input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  staged_node node;
  engine::error problem;
  if (!convert_value(input, stack_.size(), node, problem)) {
    latch(std::move(problem));
    return *this;
  }
  attach_ready(std::move(node));
  return *this;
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
    return string(std::string_view(static_cast<const char*>(input)));
  } else {
    const engine::document converted = engine::to_document(input);
    return value(converted.root());
  }
}

inline bool builder::convert_value(const engine::value& input,
                                   std::size_t depth, staged_node& out,
                                   engine::error& problem) const {
  const std::size_t limit =
      std::min(options_.max_depth, engine::format::hard_max_depth);
  switch (input.type()) {
    case engine::kind::null_value:
      out.type = engine::kind::null_value;
      return true;
    case engine::kind::boolean:
      out.type = engine::kind::boolean;
      out.boolean = input.as_bool();
      return true;
    case engine::kind::integer:
      out.type = engine::kind::integer;
      out.integer = input.as_int64();
      return true;
    case engine::kind::floating:
      if (!std::isfinite(input.as_double())) {
        problem = make_error(engine::error_code::number_out_of_range,
                             "value contains a non-finite number");
        return false;
      }
      out.type = engine::kind::floating;
      out.floating = input.as_double();
      return true;
    case engine::kind::string:
      out.type = engine::kind::string;
      out.text = std::string{input.as_string()};
      return true;
    case engine::kind::array: {
      if (depth >= limit) {
        problem = make_error(engine::error_code::max_depth,
                             "maximum nesting depth exceeded");
        return false;
      }
      out.type = engine::kind::array;
      out.elements.reserve(input.size());
      for (std::size_t index = 0; index < input.size(); ++index) {
        staged_node child;
        if (!convert_value(input[index], depth + 1, child, problem)) {
          return false;
        }
        out.elements.push_back(std::move(child));
      }
      return true;
    }
    case engine::kind::object: {
      if (depth >= limit) {
        problem = make_error(engine::error_code::max_depth,
                             "maximum nesting depth exceeded");
        return false;
      }
      out.type = engine::kind::object;
      out.keys.reserve(input.size());
      out.members.reserve(input.size());
      for (std::size_t index = 0; index < input.size(); ++index) {
        out.keys.emplace_back(input.key_at(index));
        staged_node child;
        if (!convert_value(input[index], depth + 1, child, problem)) {
          return false;
        }
        out.members.push_back(std::move(child));
      }
      return true;
    }
  }
  problem = make_error(engine::error_code::custom, "unsupported value kind");
  return false;
}

inline std::uint32_t builder::compile_node(engine::builder& out,
                                           const staged_node& node) {
  switch (node.type) {
    case engine::kind::null_value:
      return out.make_null();
    case engine::kind::boolean:
      return out.make_bool(node.boolean);
    case engine::kind::integer:
      return out.make_int64(node.integer);
    case engine::kind::floating:
      return out.make_double(node.floating);
    case engine::kind::string:
      return out.make_string(node.text);
    case engine::kind::array: {
      std::vector<std::uint32_t> elements;
      elements.reserve(node.elements.size());
      for (const staged_node& child : node.elements) {
        elements.push_back(compile_node(out, child));
      }
      return out.make_array(std::move(elements));
    }
    case engine::kind::object: {
      std::vector<engine::builder::object_entry> entries;
      entries.reserve(node.members.size());
      for (std::size_t index = 0; index < node.members.size(); ++index) {
        const std::uint32_t child = compile_node(out, node.members[index]);
        entries.push_back(
            engine::builder::object_entry{node.keys[index], child});
      }
      return out.make_object(std::move(entries));
    }
  }
  return out.make_null();
}

inline engine::result<engine::document> builder::build() {
  if (failed_) {
    return std::unexpected<engine::error>{error_};
  }
  if (!stack_.empty()) {
    const frame& top = stack_.back();
    if (top.object && top.key_ready) {
      return std::unexpected<engine::error>{make_error(
          engine::error_code::syntax,
          "cannot build: key '" + top.pending_key + "' has no value")};
    }
    return std::unexpected<engine::error>{make_error(
        engine::error_code::syntax,
        top.object ? "cannot build: unclosed object"
                   : "cannot build: unclosed array")};
  }
  if (!root_.has_value()) {
    return std::unexpected<engine::error>{make_error(
        engine::error_code::syntax,
        "cannot build: document has no root value")};
  }
  engine::builder out;
  const std::uint32_t root_index = compile_node(out, *root_);
  engine::document doc = out.finish(root_index);
  clear();
  return doc;
}

inline engine::result<std::string> builder::str(const write_options& options) {
  engine::result<engine::document> built = build();
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  return reflect::json::stringify(*built, options);
}

inline void builder::clear() noexcept {
  stack_.clear();
  root_.reset();
  error_ = engine::error{};
  failed_ = false;
}

}  // namespace reflect::json
