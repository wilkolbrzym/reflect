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
    static constexpr std::size_t no_key =
        std::numeric_limits<std::size_t>::max();
    // Small objects are common; scan their keys linearly and only allocate a
    // hash index once the frame grows past the threshold.
    static constexpr std::size_t linear_key_limit = 8;
    static constexpr std::size_t initial_container_reserve = 8;

    bool object = false;
    bool key_ready = false;
    bool hash_index = false;
    pending_action action = pending_action::insert;
    std::size_t existing = 0;
    std::string pending_key;
    std::vector<std::string> keys;
    std::unordered_map<std::string, std::size_t> index;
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

  void latch_conversion_exception(engine::error_code code,
                                  const std::exception& exception) noexcept {
    if (failed_) {
      return;
    }
    try {
      latch(code,
            std::string{"value conversion failed: "} + exception.what());
    } catch (const std::bad_alloc&) {
      latch(code, "out of memory");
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
      latch(engine::error_code::custom, "out of memory");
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

  static void reserve_first(frame& top) {
    if (top.keys.capacity() == 0) {
      top.keys.reserve(frame::initial_container_reserve);
    }
    if (top.items.capacity() == 0) {
      top.items.reserve(frame::initial_container_reserve);
    }
  }

  void attach_ready(staged_node node) {
    if (stack_.empty()) {
      root_ = std::move(node);
      return;
    }
    frame& top = stack_.back();
    if (!top.object) {
      if (top.items.capacity() == 0) {
        top.items.reserve(frame::initial_container_reserve);
      }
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
    reserve_first(top);
    top.keys.push_back(std::move(top.pending_key));
    top.items.push_back(std::move(node));
    top.reset_key();
  }

  staged_node* prepare_ready_slot() {
    if (stack_.empty()) {
      // Assign instead of optional::emplace(): Clang 23 with libstdc++ 16
      // rejects the emplace() overload set here because is_constructible_v
      // is evaluated as false for this recursive staged_node type.
      root_ = staged_node{};
      return &*root_;
    }
    frame& top = stack_.back();
    if (!top.object) {
      if (top.items.capacity() == 0) {
        top.items.reserve(frame::initial_container_reserve);
      }
      top.items.emplace_back();
      return &top.items.back();
    }
    if (top.action == pending_action::skip) {
      top.reset_key();
      return nullptr;
    }
    if (top.action == pending_action::replace) {
      const std::size_t existing = top.existing;
      top.reset_key();
      top.items[existing] = staged_node{};
      return &top.items[existing];
    }
    reserve_first(top);
    top.keys.push_back(std::move(top.pending_key));
    top.items.emplace_back();
    top.reset_key();
    return &top.items.back();
  }

  builder& open_container(bool object);

  builder& close_container(bool object);

  bool convert_value(const engine::value& input, std::size_t depth,
                     staged_node& out, engine::error& problem) const;

  template <class T>
  bool convert_reflected(const T& input, std::size_t depth, staged_node& out,
                         engine::error& problem) const;

  struct build_stats {
    std::size_t nodes = 0;
    std::size_t text = 0;
    std::size_t elements = 0;
    std::size_t members = 0;
  };

  static void collect_stats(const staged_node& node, build_stats& stats);

  static std::uint32_t compile_node(
      engine::builder& out, const staged_node& node,
      std::vector<std::uint32_t>& element_scratch,
      std::vector<engine::builder::object_entry>& member_scratch);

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
  std::string key_text;
  std::size_t found = frame::no_key;
  if (top.hash_index) {
    key_text.assign(name);
    const auto found_it = top.index.find(key_text);
    if (found_it != top.index.end()) {
      found = found_it->second;
    }
  } else {
    for (std::size_t index = 0; index < top.keys.size(); ++index) {
      if (std::string_view{top.keys[index]} == name) {
        found = index;
        break;
      }
    }
  }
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
    if (top.hash_index) {
      top.pending_key = std::move(key_text);
    } else {
      top.pending_key.assign(name);
    }
    top.key_ready = true;
    return *this;
  }
  if (!top.hash_index && top.keys.size() >= frame::linear_key_limit) {
    top.index.reserve(top.keys.size() + 1);
    for (std::size_t index = 0; index < top.keys.size(); ++index) {
      top.index.emplace(top.keys[index], index);
    }
    top.hash_index = true;
    if (key_text.empty()) {
      key_text.assign(name);
    }
  }
  if (top.hash_index) {
    top.pending_key = std::move(key_text);
    top.index.emplace(top.pending_key, top.keys.size());
  } else {
    top.pending_key.assign(name);
  }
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
  stack_.emplace_back();
  stack_.back().object = object;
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
  if (!ensure_value_slot()) {
    return *this;
  }
  if (staged_node* slot = prepare_ready_slot()) {
    if (object) {
      slot->type = engine::kind::object;
      slot->keys = std::move(finished.keys);
      slot->members = std::move(finished.items);
    } else {
      slot->type = engine::kind::array;
      slot->elements = std::move(finished.items);
    }
  }
  return *this;
}

inline builder& builder::null() {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (staged_node* slot = prepare_ready_slot()) {
    slot->type = engine::kind::null_value;
  }
  return *this;
}

inline builder& builder::boolean(bool input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (staged_node* slot = prepare_ready_slot()) {
    slot->type = engine::kind::boolean;
    slot->boolean = input;
  }
  return *this;
}

inline builder& builder::integer(std::int64_t input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (staged_node* slot = prepare_ready_slot()) {
    slot->type = engine::kind::integer;
    slot->integer = input;
  }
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
  if (staged_node* slot = prepare_ready_slot()) {
    slot->type = engine::kind::floating;
    slot->floating = input;
  }
  return *this;
}

inline builder& builder::string(std::string_view input) {
  if (failed_) {
    return *this;
  }
  if (!ensure_value_slot()) {
    return *this;
  }
  if (staged_node* slot = prepare_ready_slot()) {
    slot->type = engine::kind::string;
    slot->text.assign(input);
  }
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
inline bool builder::convert_reflected(const T& input, std::size_t depth,
                                       staged_node& out,
                                       engine::error& problem) const {
  using bare = std::remove_cvref_t<T>;
  const std::size_t limit =
      std::min(options_.max_depth, engine::format::hard_max_depth);
  if constexpr (std::is_same_v<bare, bool>) {
    out.type = engine::kind::boolean;
    out.boolean = input;
    return true;
  } else if constexpr (std::is_integral_v<bare>) {
    if constexpr (std::is_signed_v<bare>) {
      out.type = engine::kind::integer;
      out.integer = static_cast<std::int64_t>(input);
    } else {
      constexpr std::uint64_t signed_limit = static_cast<std::uint64_t>(
          std::numeric_limits<std::int64_t>::max());
      const std::uint64_t wide = static_cast<std::uint64_t>(input);
      if (wide > signed_limit) {
        out.type = engine::kind::floating;
        out.floating = static_cast<double>(wide);
      } else {
        out.type = engine::kind::integer;
        out.integer = static_cast<std::int64_t>(wide);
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
    out.type = engine::kind::floating;
    out.floating = value;
    return true;
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    out.type = engine::kind::string;
    out.text = std::string{std::string_view{input}};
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
      out.type = engine::kind::string;
      out.text.assign(name.data(), name.size());
      return true;
    } else {
      using underlying = std::underlying_type_t<bare>;
      return convert_reflected(static_cast<underlying>(input), depth, out,
                               problem);
    }
  } else if constexpr (builder_detail::is_optional_v<bare>) {
    if (!input.has_value()) {
      out.type = engine::kind::null_value;
      return true;
    }
    return convert_reflected(*input, depth, out, problem);
  } else if constexpr (builder_detail::is_vector_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    using element_type =
        typename builder_detail::vector_traits<bare>::value_type;
    out.type = engine::kind::array;
    out.elements.reserve(input.size());
    if constexpr (std::is_same_v<element_type, bool>) {
      for (const bool item : input) {
        staged_node child;
        child.type = engine::kind::boolean;
        child.boolean = item;
        out.elements.push_back(std::move(child));
      }
    } else {
      for (const auto& item : input) {
        staged_node child;
        if (!convert_reflected(item, depth + 1, child, problem)) {
          return false;
        }
        out.elements.push_back(std::move(child));
      }
    }
    return true;
  } else if constexpr (builder_detail::is_fixed_sequence_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    out.type = engine::kind::array;
    out.elements.reserve(std::tuple_size_v<bare>);
    bool ok = true;
    std::apply(
        [&](const auto&... element) {
          auto add_element = [&](const auto& item) {
            if (!ok) {
              return;
            }
            staged_node child;
            if (!convert_reflected(item, depth + 1, child, problem)) {
              ok = false;
              return;
            }
            out.elements.push_back(std::move(child));
          };
          (add_element(element), ...);
        },
        input);
    return ok;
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
      out.type = engine::kind::object;
      out.keys.reserve(input.size());
      out.members.reserve(input.size());
      bool ok = true;
      auto add_entry = [&](const auto& entry) {
        if (!ok) {
          return;
        }
        staged_node child;
        if (!convert_reflected(entry.second, depth + 1, child, problem)) {
          ok = false;
          return;
        }
        out.keys.emplace_back(builder_detail::map_key_view(entry.first));
        out.members.push_back(std::move(child));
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
      return ok;
    }
  } else if constexpr (builder_detail::reflectable<bare> ||
                       engine::has_reflect_bases_v<bare>) {
    if (depth >= limit) {
      problem = make_error(engine::error_code::max_depth,
                           "maximum nesting depth exceeded");
      return false;
    }
    out.type = engine::kind::object;
    bool ok = true;
    engine::detail::for_each_field(
        input, [&](std::string_view name, const auto& item) {
          if (!ok) {
            return;
          }
          for (const std::string& existing : out.keys) {
            if (std::string_view{existing} == name) {
              problem = make_error(
                  engine::error_code::duplicate_key,
                  "duplicate reflected field name '" + std::string{name} + "'");
              ok = false;
              return;
            }
          }
          staged_node child;
          if (!convert_reflected(item, depth + 1, child, problem)) {
            ok = false;
            return;
          }
          out.keys.emplace_back(name);
          out.members.push_back(std::move(child));
        });
    return ok;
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
    if (!ensure_value_slot()) {
      return *this;
    }
    staged_node node;
    engine::error problem;
    try {
      if (!convert_reflected(input, stack_.size(), node, problem)) {
        latch(std::move(problem));
        return *this;
      }
    } catch (const std::invalid_argument& exception) {
      latch_conversion_exception(engine::error_code::type_mismatch,
                                 exception);
      return *this;
    } catch (const std::exception& exception) {
      latch_conversion_exception(engine::error_code::custom, exception);
      return *this;
    } catch (...) {
      latch_conversion_unknown();
      return *this;
    }
    attach_ready(std::move(node));
    return *this;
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
      const bool reject =
          options_.duplicates == engine::format::duplicate_keys::reject;
      const bool use_index = input.size() > 8;
      std::unordered_map<std::string_view, std::size_t> index_by_key;
      if (use_index) {
        index_by_key.reserve(input.size());
      }
      for (std::size_t index = 0; index < input.size(); ++index) {
        const std::string_view key_view = input.key_at(index);
        std::size_t existing = out.keys.size();
        bool duplicate = false;
        if (use_index) {
          const auto found = index_by_key.find(key_view);
          if (found != index_by_key.end()) {
            duplicate = true;
            existing = found->second;
          }
        } else {
          for (std::size_t member = 0; member < out.keys.size(); ++member) {
            if (out.keys[member] == key_view) {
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
        staged_node child;
        if (!convert_value(input[index], depth + 1, child, problem)) {
          return false;
        }
        if (duplicate) {
          out.members[existing] = std::move(child);
          continue;
        }
        if (use_index) {
          index_by_key.emplace(key_view, out.keys.size());
        }
        out.keys.emplace_back(key_view);
        out.members.push_back(std::move(child));
      }
      return true;
    }
  }
  problem = make_error(engine::error_code::custom, "unsupported value kind");
  return false;
}

inline void builder::collect_stats(const staged_node& node, build_stats& stats) {
  ++stats.nodes;
  switch (node.type) {
    case engine::kind::string:
      stats.text += node.text.size();
      break;
    case engine::kind::array:
      stats.elements += node.elements.size();
      for (const staged_node& child : node.elements) {
        collect_stats(child, stats);
      }
      break;
    case engine::kind::object:
      stats.members += node.members.size();
      for (const std::string& key : node.keys) {
        stats.text += key.size();
      }
      for (const staged_node& child : node.members) {
        collect_stats(child, stats);
      }
      break;
    default:
      break;
  }
}

inline std::uint32_t builder::compile_node(
    engine::builder& out, const staged_node& node,
    std::vector<std::uint32_t>& element_scratch,
    std::vector<engine::builder::object_entry>& member_scratch) {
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
      const std::size_t mark = element_scratch.size();
      element_scratch.reserve(mark + node.elements.size());
      for (const staged_node& child : node.elements) {
        element_scratch.push_back(
            compile_node(out, child, element_scratch, member_scratch));
      }
      const std::size_t count = element_scratch.size() - mark;
      const std::uint32_t index = out.make_array_from(
          count == 0 ? nullptr : element_scratch.data() + mark, count);
      element_scratch.resize(mark);
      return index;
    }
    case engine::kind::object: {
      const std::size_t mark = member_scratch.size();
      member_scratch.reserve(mark + node.members.size());
      for (std::size_t index = 0; index < node.members.size(); ++index) {
        const std::uint32_t child = compile_node(
            out, node.members[index], element_scratch, member_scratch);
        member_scratch.push_back(
            engine::builder::object_entry{node.keys[index], child});
      }
      const std::size_t count = member_scratch.size() - mark;
      const std::uint32_t index = out.make_object_from(
          count == 0 ? nullptr : member_scratch.data() + mark, count);
      member_scratch.resize(mark);
      return index;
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
  build_stats stats;
  collect_stats(*root_, stats);
  out.reserve(stats.nodes + 1, stats.text, stats.elements, stats.members);
  std::vector<std::uint32_t> element_scratch;
  std::vector<engine::builder::object_entry> member_scratch;
  const std::uint32_t root_index =
      compile_node(out, *root_, element_scratch, member_scratch);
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
