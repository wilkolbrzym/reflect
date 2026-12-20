module;

#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

export module reflect.engine.reflection;

import reflect.engine;

export namespace reflect::engine {

template <class T>
struct field {
  std::string_view name;
  T member;
};

namespace detail {

template <class T>
inline constexpr bool unsupported = false;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
struct optional_traits : std::false_type {};

template <class T>
struct optional_traits<std::optional<T>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_optional_v = optional_traits<T>::value;

template <class T>
struct vector_traits : std::false_type {};

template <class T, class Allocator>
struct vector_traits<std::vector<T, Allocator>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_vector_v = vector_traits<T>::value;

template <class T>
concept reflectable = requires(const T& value) { reflect_fields(value); };

template <class T>
using bare_t = std::remove_cvref_t<T>;

inline std::unexpected<error> failure(std::string message) {
  return std::unexpected<error>{error{0, std::move(message)}};
}

struct build_stats {
  std::size_t nodes = 0;
  std::size_t text_bytes = 0;
  std::size_t elements = 0;
  std::size_t members = 0;
};

inline void merge_stats(build_stats& total, const build_stats& part) noexcept {
  total.nodes += part.nodes;
  total.text_bytes += part.text_bytes;
  total.elements += part.elements;
  total.members += part.members;
}

template <class T>
build_stats measure_node(const T& input);

template <class T, class Descriptor>
build_stats measure_field(const T& input, const Descriptor& descriptor) {
  build_stats stats = measure_node(input.*(descriptor.member));
  stats.text_bytes += descriptor.name.size();
  stats.members += 1;
  return stats;
}

template <class T>
build_stats measure_node(const T& input) {
  using bare = bare_t<T>;
  build_stats stats;
  if constexpr (std::is_same_v<bare, bool>) {
    stats.nodes = 1;
  } else if constexpr (std::is_integral_v<bare>) {
    stats.nodes = 1;
  } else if constexpr (std::is_floating_point_v<bare>) {
    stats.nodes = 1;
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    stats.nodes = 1;
    stats.text_bytes = std::string_view{input}.size();
  } else if constexpr (is_optional_v<bare>) {
    if (!input.has_value()) {
      stats.nodes = 1;
    } else {
      stats = measure_node(*input);
    }
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    stats.nodes = 1;
    stats.elements = input.size();
    if constexpr (std::is_same_v<element_type, bool>) {
      stats.nodes += input.size();
    } else {
      for (const auto& item : input) {
        const build_stats child = measure_node(item);
        merge_stats(stats, child);
      }
    }
  } else if constexpr (reflectable<bare>) {
    stats.nodes = 1;
    const auto& descriptors = reflect_fields(input);
    std::apply(
        [&input, &stats](const auto&... descriptor) {
          (merge_stats(stats, measure_field(input, descriptor)), ...);
        },
        descriptors);
  } else {
    static_assert(unsupported<bare>, "type is not supported by reflection");
  }
  return stats;
}

template <class T>
std::uint32_t build_node(builder& out, const T& input) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    return out.make_bool(input);
  } else if constexpr (std::is_integral_v<bare>) {
    if constexpr (std::is_signed_v<bare>) {
      return out.make_int64(static_cast<std::int64_t>(input));
    } else {
      if (input <=
          static_cast<bare>(std::numeric_limits<std::int64_t>::max())) {
        return out.make_int64(static_cast<std::int64_t>(input));
      }
      return out.make_double(static_cast<double>(input));
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    const double narrowed = static_cast<double>(input);
    if (!std::isfinite(narrowed)) {
      return out.make_null();
    }
    return out.make_double(narrowed);
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    return out.make_string(std::string_view{input});
  } else if constexpr (is_optional_v<bare>) {
    if (!input.has_value()) {
      return out.make_null();
    }
    return build_node(out, *input);
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    std::vector<std::uint32_t> elements;
    elements.reserve(input.size());
    if constexpr (std::is_same_v<element_type, bool>) {
      for (const bool item : input) {
        elements.push_back(out.make_bool(item));
      }
    } else {
      for (const auto& item : input) {
        elements.push_back(build_node(out, item));
      }
    }
    return out.make_array(std::move(elements));
  } else if constexpr (reflectable<bare>) {
    const auto& descriptors = reflect_fields(input);
    std::vector<builder::object_entry> entries;
    entries.reserve(
        std::tuple_size_v<std::remove_cvref_t<decltype(descriptors)>>);
    std::apply(
        [&out, &input, &entries](const auto&... descriptor) {
          (entries.push_back(builder::object_entry{
               descriptor.name,
               build_node(out, input.*(descriptor.member))}),
           ...);
        },
        descriptors);
    return out.make_object(std::move(entries));
  } else {
    static_assert(unsupported<bare>, "type is not supported by reflection");
    return out.make_null();
  }
}

template <class T>
result<T> read_node(const value& input) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (!input.is_bool()) {
      return failure("expected boolean");
    }
    return static_cast<T>(input.as_bool());
  } else if constexpr (std::is_integral_v<bare>) {
    if (!input.is_int64()) {
      return failure("expected integer");
    }
    const std::int64_t raw = input.as_int64();
    if constexpr (std::is_signed_v<bare>) {
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return failure("integer out of range");
      }
    } else {
      if (raw < 0 ||
          static_cast<std::uint64_t>(raw) >
              static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return failure("integer out of range");
      }
    }
    return static_cast<T>(raw);
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (!input.is_number()) {
      return failure("expected number");
    }
    const double raw = input.as_double();
    if (!std::isfinite(raw)) {
      return failure("number out of range");
    }
    return static_cast<T>(raw);
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (!input.is_string()) {
      return failure("expected string");
    }
    return T{input.as_string()};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (!input.is_string()) {
      return failure("expected string");
    }
    return T{input.as_string()};
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (input.is_null()) {
      return T{std::nullopt};
    }
    result<inner_type> inner = read_node<inner_type>(input);
    if (!inner) {
      return std::unexpected<error>{std::move(inner.error())};
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (!input.is_array()) {
      return failure("expected array");
    }
    T out{};
    out.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
      result<element_type> element = read_node<element_type>(input[index]);
      if (!element) {
        return std::unexpected<error>{std::move(element.error())};
      }
      out.push_back(std::move(*element));
    }
    return out;
  } else if constexpr (reflectable<bare>) {
    if (!input.is_object()) {
      return failure("expected object");
    }
    T out{};
    const auto& descriptors = reflect_fields(out);
    error current;
    bool ok = true;
    std::apply(
        [&](const auto&... descriptor) {
          auto convert_field = [&](const auto& item) {
            if (!ok) {
              return;
            }
            using member_type =
                std::remove_cvref_t<decltype(out.*(item.member))>;
            const std::optional<value> found = input.find(item.name);
            if (!found) {
              if constexpr (!is_optional_v<member_type>) {
                current.offset = 0;
                current.message = "missing field '";
                current.message.append(item.name.data(), item.name.size());
                current.message += "'";
                ok = false;
              }
              return;
            }
            result<member_type> parsed = read_node<member_type>(*found);
            if (!parsed) {
              current.offset = parsed.error().offset;
              current.message = "field '";
              current.message.append(item.name.data(), item.name.size());
              current.message += "': ";
              current.message += parsed.error().message;
              ok = false;
              return;
            }
            out.*(item.member) = std::move(*parsed);
          };
          (convert_field(descriptor), ...);
        },
        descriptors);
    if (!ok) {
      return std::unexpected<error>{std::move(current)};
    }
    return out;
  } else {
    static_assert(unsupported<bare>, "type is not supported by reflection");
    return failure("type is not supported by reflection");
  }
}

}  // namespace detail

template <class T>
document to_document(const T& input) {
  const detail::build_stats stats = detail::measure_node(input);
  builder out;
  out.reserve(stats.nodes + 1, stats.text_bytes, stats.elements, stats.members);
  const std::uint32_t root = detail::build_node(out, input);
  return out.finish(root);
}

template <class T>
result<T> from_document(const document& doc) {
  return detail::read_node<T>(doc.root());
}

}  // namespace reflect::engine
