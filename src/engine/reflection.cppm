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

// Base class descriptor returned by the ADL hook `reflect_bases(const T&)`:
//   constexpr auto reflect_bases(const derived&) {
//     return std::tuple{reflect::engine::base<base_a>{},
//                       reflect::engine::base<base_b>{}};
//   }
// Only bases listed by the hook are traversed; list every public base in
// base-clause order. Portable ADL finds neither bases nor access control, so
// an omitted base would silently drop its fields. A listed base type is
// visited once per root object, depth first, which deduplicates virtual and
// non-virtual diamonds: the first public path wins and the other non-virtual
// subobject is not part of the serialized output.
template <class T>
struct base {
  using type = T;
};

template <class T>
using base_descriptor = base<T>;

namespace detail {

template <class T>
inline constexpr bool unsupported = false;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
constexpr auto reflect_bases(const T&) = delete;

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
concept has_bases = requires(const T& value) { reflect_bases(value); };

template <class T>
inline constexpr bool has_bases_v = has_bases<T>;

template <class T>
using bare_t = std::remove_cvref_t<T>;

template <class T>
struct base_descriptor_traits {};

template <class T>
struct base_descriptor_traits<base<T>> {
  using type = T;
};

template <class T>
concept base_descriptor_type = requires {
  typename base_descriptor_traits<std::remove_cvref_t<T>>::type;
};

template <class T>
using base_type_t =
    typename base_descriptor_traits<std::remove_cvref_t<T>>::type;

template <class T>
concept tuple_like_type = requires { typename std::tuple_size<T>::type; };

template <class T>
concept reflected_object = reflectable<T> || has_bases<T>;

template <class T, class Descriptor>
using field_member_t =
    std::remove_cvref_t<decltype(std::declval<T&>().*(
        std::declval<const Descriptor&>().member))>;

template <class T, class Tuple, std::size_t I>
constexpr std::uint64_t required_field_bit() {
  using descriptor_type = std::tuple_element_t<I, Tuple>;
  return is_optional_v<field_member_t<T, descriptor_type>>
             ? 0ULL
             : (std::uint64_t{1} << I);
}

template <class T, class Tuple, std::size_t... Index>
constexpr std::uint64_t required_field_mask(std::index_sequence<Index...>) {
  return (required_field_bit<T, Tuple, Index>() | ... | 0ULL);
}

template <class T>
struct member_pointer_value {};

template <class M, class C>
struct member_pointer_value<M C::*> {
  using type = M;
};

template <class T, class = void>
struct contains_string_view : std::false_type {};

template <>
struct contains_string_view<std::string_view, void> : std::true_type {};

template <class T>
struct contains_string_view<std::optional<T>, void>
    : contains_string_view<bare_t<T>> {};

template <class T, class Allocator>
struct contains_string_view<std::vector<T, Allocator>, void>
    : contains_string_view<bare_t<T>> {};

template <class Descriptor, class = void>
struct descriptor_contains_string_view : std::false_type {};

template <class Pointer>
struct descriptor_contains_string_view<
    field<Pointer>,
    std::void_t<typename member_pointer_value<Pointer>::type>>
    : contains_string_view<
          bare_t<typename member_pointer_value<Pointer>::type>> {};

template <class Tuple, std::size_t... Index>
constexpr bool tuple_contains_string_view(std::index_sequence<Index...>) {
  return (descriptor_contains_string_view<
              std::tuple_element_t<Index, Tuple>>::value ||
          ...);
}

template <class... Types>
struct base_type_list {};

template <class T, class... Seen>
constexpr bool object_contains_string_view();

template <class Descriptor, class SeenList>
struct base_descriptor_contains_string_view : std::false_type {};

template <class Descriptor, class... Seen>
struct base_descriptor_contains_string_view<Descriptor,
                                            base_type_list<Seen...>> {
  static constexpr bool value = [] {
    if constexpr (base_descriptor_type<Descriptor>) {
      using base_type = bare_t<base_type_t<Descriptor>>;
      return object_contains_string_view<base_type, Seen...>();
    } else {
      return false;
    }
  }();
};

template <class Bases, class SeenList, std::size_t... Index>
constexpr bool base_tuple_contains_string_view(
    std::index_sequence<Index...>) {
  return (base_descriptor_contains_string_view<
              std::tuple_element_t<Index, Bases>, SeenList>::value ||
          ...);
}

template <class T, class... Seen>
constexpr bool object_contains_string_view() {
  using bare = bare_t<T>;
  if constexpr ((std::is_same_v<bare, Seen> || ...)) {
    return false;
  } else {
    bool result = false;
    if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<descriptors_type>) {
        result = result ||
                 tuple_contains_string_view<descriptors_type>(
                     std::make_index_sequence<
                         std::tuple_size_v<descriptors_type>>{});
      }
    }
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<bases_type>) {
        result = result ||
                 base_tuple_contains_string_view<
                     bases_type, base_type_list<Seen..., bare>>(
                     std::make_index_sequence<
                         std::tuple_size_v<bases_type>>{});
      }
    }
    return result;
  }
}

template <class T>
struct contains_string_view<
    T, std::enable_if_t<reflectable<T> || has_bases<T>>> {
  static constexpr bool value = object_contains_string_view<T>();
};

template <class T>
struct reflection_type_tag {
  inline static constexpr char value = 0;
};

constexpr bool reflection_type_seen(const std::vector<const void*>& seen,
                                    const void* tag) noexcept {
  for (const void* item : seen) {
    if (item == tag) {
      return true;
    }
  }
  return false;
}

template <class T, class... Ancestors>
constexpr void collect_field_names(const T& object,
                                   std::vector<std::string_view>& names,
                                   std::vector<const void*>& visited) {
  using bare = bare_t<T>;
  if constexpr ((std::is_same_v<bare, bare_t<Ancestors>> || ...)) {
    static_assert(
        unsupported<bare>,
        "reflect.engine.reflection: cyclic base class hierarchy in "
        "reflect_bases");
  } else {
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<bases_type>) {
        const bases_type& bases = reflect_bases(std::as_const(object));
        std::apply(
            [&](const auto&... descriptor) {
              auto visit = [&]<class Descriptor>(const Descriptor&) {
                if constexpr (base_descriptor_type<Descriptor>) {
                  using base_type = bare_t<base_type_t<Descriptor>>;
                  const void* tag = &reflection_type_tag<base_type>::value;
                  if (reflection_type_seen(visited, tag)) {
                    return;
                  }
                  visited.push_back(tag);
                  const base_type& base_ref =
                      static_cast<const base_type&>(object);
                  collect_field_names<base_type, Ancestors..., bare>(
                      base_ref, names, visited);
                }
              };
              (visit(descriptor), ...);
            },
            bases);
      }
    }
    if constexpr (reflectable<bare>) {
      const auto& fields = reflect_fields(std::as_const(object));
      using fields_type = std::remove_cvref_t<decltype(fields)>;
      if constexpr (tuple_like_type<fields_type>) {
        std::apply(
            [&names](const auto&... descriptor) {
              (names.push_back(descriptor.name), ...);
            },
            fields);
      }
    }
  }
}

template <class T>
constexpr bool field_names_are_unique() {
  const T object{};
  std::vector<std::string_view> names;
  std::vector<const void*> visited;
  collect_field_names<bare_t<T>>(object, names, visited);
  for (std::size_t i = 0; i < names.size(); ++i) {
    for (std::size_t j = i + 1; j < names.size(); ++j) {
      if (names[i] == names[j]) {
        return false;
      }
    }
  }
  return true;
}

template <class T>
concept field_names_inspectable = requires {
  typename std::integral_constant<bool, field_names_are_unique<T>()>;
};

template <class T>
inline constexpr bool field_names_unique_v = [] {
  if constexpr (field_names_inspectable<bare_t<T>>) {
    return field_names_are_unique<bare_t<T>>();
  } else {
    return true;
  }
}();

template <class T>
constexpr bool inheritance_names_unique() {
  return field_names_unique_v<bare_t<T>>;
}

template <class T, class... Ancestors, class Fn>
bool for_each_field_step(T& object, std::vector<const void*>& visited,
                         Fn& fn);

template <class T, class... Ancestors, class Bases, class Fn,
          std::size_t... Index>
bool for_each_base_fields(T& object, const Bases& bases,
                          std::vector<const void*>& visited, Fn& fn,
                          std::index_sequence<Index...>) {
  static_cast<void>(bases);
  bool ok = true;
  [[maybe_unused]] auto visit_one = [&]<std::size_t I>() {
    if (!ok) {
      return;
    }
    using descriptor_type = std::tuple_element_t<I, Bases>;
    if constexpr (!base_descriptor_type<descriptor_type>) {
      static_assert(
          unsupported<descriptor_type>,
          "reflect.engine.reflection: reflect_bases(const T&) must return "
          "std::tuple of reflect::engine::base<Base> descriptors");
      ok = false;
    } else {
      using base_type = bare_t<base_type_t<descriptor_type>>;
      static_assert(
          std::is_base_of_v<base_type, bare_t<T>>,
          "reflect.engine.reflection: reflect_bases(const T&) listed a type "
          "that is not a base class of T");
      const void* tag = &reflection_type_tag<base_type>::value;
      if (reflection_type_seen(visited, tag)) {
        return;
      }
      visited.push_back(tag);
      if constexpr (std::is_const_v<T>) {
        const base_type& base_ref = static_cast<const base_type&>(object);
        ok = for_each_field_step<const base_type, Ancestors..., bare_t<T>>(
            base_ref, visited, fn);
      } else {
        base_type& base_ref = static_cast<base_type&>(object);
        ok = for_each_field_step<base_type, Ancestors..., bare_t<T>>(
            base_ref, visited, fn);
      }
    }
  };
  (visit_one.template operator()<Index>(), ...);
  return ok;
}

template <class T, class... Ancestors, class Fn>
bool for_each_field_step(T& object, std::vector<const void*>& visited,
                         Fn& fn) {
  using bare = bare_t<T>;
  if constexpr ((std::is_same_v<bare, bare_t<Ancestors>> || ...)) {
    static_assert(
        unsupported<bare>,
        "reflect.engine.reflection: cyclic base class hierarchy in "
        "reflect_bases");
    return false;
  } else {
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (!tuple_like_type<bases_type>) {
        static_assert(
            unsupported<bases_type>,
            "reflect.engine.reflection: reflect_bases(const T&) must return "
            "std::tuple of reflect::engine::base<Base> descriptors");
        return false;
      } else {
        const bases_type& bases = reflect_bases(std::as_const(object));
        if (!for_each_base_fields<T, Ancestors...>(
                object, bases, visited, fn,
                std::make_index_sequence<
                    std::tuple_size_v<bases_type>>{})) {
          return false;
        }
      }
    }
    if constexpr (reflectable<bare>) {
      const auto& descriptors = reflect_fields(std::as_const(object));
      using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
      if constexpr (!tuple_like_type<descriptors_type>) {
        static_assert(
            unsupported<descriptors_type>,
            "reflect.engine.reflection: reflect_fields(const T&) must return "
            "std::tuple of reflect::engine::field descriptors");
        return false;
      } else {
        bool ok = true;
        std::apply(
            [&](const auto&... descriptor) {
              auto visit_field = [&](const auto& item) {
                if (!ok) {
                  return false;
                }
                ok = static_cast<bool>(
                    fn(item.name, object.*(item.member)));
                return ok;
              };
              [[maybe_unused]] const bool all = (visit_field(descriptor) && ...);
            },
            descriptors);
        if (!ok) {
          return false;
        }
      }
    }
    return true;
  }
}

template <class T, class Fn>
void for_each_field(T& object, Fn&& fn) {
  using bare = bare_t<T>;
  static_assert(
      inheritance_names_unique<bare>(),
      "reflect.engine.reflection: duplicate serialized field name across "
      "inherited and own reflected fields; every field name must be unique "
      "across the base hierarchy and the derived type");
  std::vector<const void*> visited;
  auto callback = [&fn](std::string_view name, auto& member) -> bool {
    fn(name, member);
    return true;
  };
  (void)for_each_field_step<T>(object, visited, callback);
}

template <class T, class Fn>
bool for_each_field_while(T& object, Fn&& fn) {
  using bare = bare_t<T>;
  static_assert(
      inheritance_names_unique<bare>(),
      "reflect.engine.reflection: duplicate serialized field name across "
      "inherited and own reflected fields; every field name must be unique "
      "across the base hierarchy and the derived type");
  std::vector<const void*> visited;
  return for_each_field_step<T>(object, visited, fn);
}

template <class T>
std::optional<std::string_view> duplicate_flat_field_name(
    const T& object) {
  const auto& descriptors = reflect_fields(std::as_const(object));
  using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
  if constexpr (!tuple_like_type<descriptors_type>) {
    return std::nullopt;
  } else {
    std::vector<std::string_view> names;
    std::optional<std::string_view> duplicate;
    std::apply(
        [&](const auto&... descriptor) {
          auto add = [&](const auto& item) {
            if (duplicate.has_value()) {
              return;
            }
            for (const std::string_view existing : names) {
              if (existing == item.name) {
                duplicate = item.name;
                return;
              }
            }
            names.push_back(item.name);
          };
          (add(descriptor), ...);
        },
        descriptors);
    return duplicate;
  }
}

inline std::unexpected<error> failure(error_code code, std::string message,
                                      std::string path = {}) {
  return std::unexpected<error>{
      error{0, std::move(message), code, 0, 0, std::move(path)}};
}

inline std::string escape_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (const char c : token) {
    if (c == '~') {
      out += "~0";
    } else if (c == '/') {
      out += "~1";
    } else {
      out.push_back(c);
    }
  }
  return out;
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
  } else if constexpr (reflectable<bare> || has_bases<bare>) {
    stats.nodes = 1;
    for_each_field(input, [&stats](std::string_view name,
                                   const auto& item) {
      build_stats child = measure_node(item);
      child.text_bytes += name.size();
      child.members += 1;
      merge_stats(stats, child);
    });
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
  } else if constexpr (reflectable<bare> || has_bases<bare>) {
    std::vector<builder::object_entry> entries;
    for_each_field(input, [&out, &entries](std::string_view name,
                                           const auto& item) {
      entries.push_back(builder::object_entry{
          name, build_node(out, item)});
    });
    return out.make_object(std::move(entries));
  } else {
    static_assert(unsupported<bare>, "type is not supported by reflection");
    return out.make_null();
  }
}

template <class T>
result<T> read_node(const value& input);

template <class T, class Tuple, std::size_t... Index>
bool read_object_fields_once(const value& input, T& out,
                             const Tuple& descriptors,
                             std::index_sequence<Index...>) {
  const std::size_t count = input.size();
  std::uint64_t seen = 0;
  for (std::size_t member_index = 0; member_index < count; ++member_index) {
    const std::string_view key = input.key_at(member_index);
    const value member = input[member_index];
    bool broken = false;
    [[maybe_unused]] auto try_field = [&]<std::size_t FieldIndex>() -> bool {
      const auto& descriptor = std::get<FieldIndex>(descriptors);
      if (key.size() != descriptor.name.size() || key != descriptor.name) {
        return false;
      }
      const std::uint64_t bit = std::uint64_t{1} << FieldIndex;
      if ((seen & bit) != 0) {
        broken = true;
        return true;
      }
      using member_type =
          field_member_t<T, std::remove_cvref_t<decltype(descriptor)>>;
      result<member_type> parsed = read_node<member_type>(member);
      if (!parsed) {
        broken = true;
        return true;
      }
      seen |= bit;
      out.*(descriptor.member) = std::move(*parsed);
      return true;
    };
    static_cast<void>((try_field.template operator()<Index>() || ...));
    if (broken) {
      return false;
    }
  }
  using descriptors_type = std::remove_cvref_t<Tuple>;
  constexpr std::uint64_t required =
      required_field_mask<T, descriptors_type>(std::index_sequence<Index...>{});
  return (seen & required) == required;
}

template <class T>
result<T> read_object_fields_legacy(const value& input) {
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
              current.code = error_code::missing_field;
              current.message = "missing field '";
              current.message.append(item.name.data(), item.name.size());
              current.message += "'";
              current.path = "/" + escape_token(item.name);
              ok = false;
            }
            return;
          }
          result<member_type> parsed = read_node<member_type>(*found);
          if (!parsed) {
            error problem = std::move(parsed.error());
            std::string detail_message = std::move(problem.message);
            current = std::move(problem);
            current.message = "field '";
            current.message.append(item.name.data(), item.name.size());
            current.message += "': ";
            current.message += detail_message;
            current.path = "/" + escape_token(item.name) + current.path;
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
}

template <class T>
result<T> read_inherited_object(const value& input) {
  if (!input.is_object()) {
    return failure(error_code::type_mismatch, "expected object");
  }
  T out{};
  error current;
  std::vector<std::string_view> declared_names;
  const bool finished = for_each_field_while(
      out, [&](std::string_view name, auto& member) -> bool {
        for (const std::string_view existing : declared_names) {
          if (existing == name) {
            current = error{};
            current.offset = 0;
            current.code = error_code::duplicate_key;
            current.message = "duplicate reflected field name '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_token(name);
            return false;
          }
        }
        declared_names.push_back(name);
        using member_type = std::remove_cvref_t<decltype(member)>;
        const std::optional<value> found = input.find(name);
        if (!found.has_value()) {
          if constexpr (!is_optional_v<member_type>) {
            current = error{};
            current.offset = 0;
            current.code = error_code::missing_field;
            current.message = "missing field '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_token(name);
            return false;
          }
          return true;
        }
        result<member_type> parsed = read_node<member_type>(*found);
        if (!parsed) {
          error problem = std::move(parsed.error());
          std::string detail_message = std::move(problem.message);
          current = std::move(problem);
          current.message = "field '";
          current.message.append(name.data(), name.size());
          current.message += "': ";
          current.message += detail_message;
          current.path = "/" + escape_token(name) + current.path;
          return false;
        }
        member = std::move(*parsed);
        return true;
      });
  if (!finished) {
    return std::unexpected<error>{std::move(current)};
  }
  return out;
}

template <class T>
result<T> read_node(const value& input) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (!input.is_bool()) {
      return failure(error_code::type_mismatch, "expected boolean");
    }
    return static_cast<T>(input.as_bool());
  } else if constexpr (std::is_integral_v<bare>) {
    if (!input.is_int64()) {
      return failure(error_code::type_mismatch, "expected integer");
    }
    const std::int64_t raw = input.as_int64();
    if constexpr (std::is_signed_v<bare>) {
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return failure(error_code::out_of_range, "integer out of range");
      }
    } else {
      if (raw < 0 ||
          static_cast<std::uint64_t>(raw) >
              static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return failure(error_code::out_of_range, "integer out of range");
      }
    }
    return static_cast<T>(raw);
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (!input.is_number()) {
      return failure(error_code::type_mismatch, "expected number");
    }
    const double raw = input.as_double();
    if (!std::isfinite(raw)) {
      return failure(error_code::number_out_of_range, "number out of range");
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(narrowed)) {
      return failure(error_code::number_out_of_range, "number out of range");
    }
    return static_cast<T>(narrowed);
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (!input.is_string()) {
      return failure(error_code::type_mismatch, "expected string");
    }
    return T{input.as_string()};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (!input.is_string()) {
      return failure(error_code::type_mismatch, "expected string");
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
      return failure(error_code::type_mismatch, "expected array");
    }
    T out{};
    out.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
      result<element_type> element = read_node<element_type>(input[index]);
      if (!element) {
        error problem = std::move(element.error());
        problem.path = "/" + std::to_string(index) + problem.path;
        return std::unexpected<error>{std::move(problem)};
      }
      out.push_back(std::move(*element));
    }
    return out;
  } else if constexpr (has_bases<bare>) {
    return read_inherited_object<T>(input);
  } else if constexpr (reflectable<bare>) {
    if (!input.is_object()) {
      return failure(error_code::type_mismatch, "expected object");
    }
    T out{};
    static_assert(
        inheritance_names_unique<bare>(),
        "reflect.engine.reflection: duplicate serialized field name across "
        "inherited and own reflected fields; every field name must be unique "
        "across the base hierarchy and the derived type");
    if constexpr (!field_names_inspectable<bare>) {
      if (const auto duplicate = duplicate_flat_field_name(out);
          duplicate.has_value()) {
        return failure(error_code::duplicate_key,
                       "duplicate reflected field name '" +
                           std::string(*duplicate) + "'",
                       "/" + escape_token(*duplicate));
      }
    }
    const auto& descriptors = reflect_fields(out);
    using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
    constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
    if constexpr (field_count <= 64) {
      if (read_object_fields_once(input, out, descriptors,
                                  std::make_index_sequence<field_count>{})) {
        return out;
      }
    }
    return read_object_fields_legacy<T>(input);
  } else {
    static_assert(unsupported<bare>, "type is not supported by reflection");
    return failure(error_code::type_mismatch,
                   "type is not supported by reflection");
  }
}

}  // namespace detail

template <class T>
inline constexpr bool contains_string_view_v =
    detail::contains_string_view<detail::bare_t<T>>::value;

template <class T>
inline constexpr bool has_string_view_members_v = contains_string_view_v<T>;

template <class T>
inline constexpr bool has_reflect_bases_v =
    detail::has_bases<detail::bare_t<T>>;

template <class T>
inline constexpr bool field_names_unique_v =
    detail::field_names_unique_v<detail::bare_t<T>>;

template <class T>
inline constexpr bool has_duplicate_field_names_v =
    !field_names_unique_v<T>;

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

template <class T>
result<T> from_value(const value& input) {
  return detail::read_node<T>(input);
}

}  // namespace reflect::engine
