module;

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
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

// Optional ADL hook for enum string names. A type author may define:
//   auto reflect_enum(const MyEnum&) {
//     return std::tuple{engine::enum_entry<MyEnum>{MyEnum::a, "a"}, ...};
//   }
// Enums without this hook serialize and parse as their underlying integer.
// Enums with this hook serialize and parse as their listed string names only;
// unknown names and non-string inputs are rejected with type_mismatch errors.
template <class E>
struct enum_entry {
  E value;
  std::string_view name;
};

// Deterministic bound on reflected container nesting for to_document and
// from_document/from_value. This mirrors the format frontend hard depth limit
// (engine::format::hard_max_depth = 4096) so reflection accepts the same
// container depth as the parsers and builders; the format module imports this
// module, so the value is duplicated rather than imported back.
inline constexpr std::size_t reflection_max_depth = 4096;

namespace detail {

template <class T>
inline constexpr bool unsupported = false;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
constexpr auto reflect_bases(const T&) = delete;

template <class T>
using bare_t = std::remove_cvref_t<T>;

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
struct array_traits : std::false_type {};

template <class T, std::size_t N>
struct array_traits<std::array<T, N>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_array_v = array_traits<T>::value;

template <class T>
struct pair_traits : std::false_type {};

template <class A, class B>
struct pair_traits<std::pair<A, B>> : std::true_type {};

template <class T>
inline constexpr bool is_pair_v = pair_traits<T>::value;

template <class T>
struct tuple_traits : std::false_type {};

template <class... Ts>
struct tuple_traits<std::tuple<Ts...>> : std::true_type {};

template <class T>
inline constexpr bool is_tuple_v = tuple_traits<T>::value;

template <class T>
inline constexpr bool is_fixed_sequence_v =
    is_array_v<T> || is_pair_v<T> || is_tuple_v<T>;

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
inline constexpr bool is_map_v = map_traits<T>::value;

template <class T>
inline constexpr bool is_string_key_v =
    std::is_same_v<bare_t<T>, std::string> ||
    std::is_same_v<bare_t<T>, std::string_view>;

template <class E>
concept has_enum_table = std::is_enum_v<E> && requires(const E& value) {
  reflect_enum(value);
};

template <class E>
const auto& enum_table() {
  static const auto entries = reflect_enum(E{});
  return entries;
}

template <std::size_t... Index, class Function>
void for_each_index_impl(Function&& function, std::index_sequence<Index...>) {
  (function(std::integral_constant<std::size_t, Index>{}), ...);
}

template <std::size_t Count, class Function>
void for_each_index(Function&& function) {
  for_each_index_impl(std::forward<Function>(function),
                      std::make_index_sequence<Count>{});
}

template <class T>
concept reflectable = requires(const T& value) { reflect_fields(value); };

template <class T>
concept has_bases = requires(const T& value) { reflect_bases(value); };

template <class T>
inline constexpr bool has_bases_v = has_bases<T>;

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

template <class... Types>
struct base_type_list {};

template <class Type, class List>
struct base_type_list_contains : std::false_type {};

template <class Type, class... Rest>
struct base_type_list_contains<Type, base_type_list<Type, Rest...>>
    : std::true_type {};

template <class Type, class First, class... Rest>
struct base_type_list_contains<Type, base_type_list<First, Rest...>>
    : base_type_list_contains<Type, base_type_list<Rest...>> {};

template <class Type, class List>
struct base_type_list_prepend;

template <class Type, class... Types>
struct base_type_list_prepend<Type, base_type_list<Types...>> {
  using type = base_type_list<Type, Types...>;
};

template <class T, class Descriptor>
using field_member_t =
    std::remove_cvref_t<decltype(std::declval<T&>().*(
        std::declval<const Descriptor&>().member))>;

template <class T>
struct member_pointer_value {};

template <class M, class C>
struct member_pointer_value<M C::*> {
  using type = M;
};

template <class T, class SeenList = base_type_list<>>
consteval bool reflection_supported();

template <class Descriptor, class SeenList>
consteval bool base_descriptor_supported() {
  if constexpr (base_descriptor_type<Descriptor>) {
    using base_type = bare_t<base_type_t<Descriptor>>;
    if constexpr (!reflectable<base_type> && !has_bases<base_type>) {
      // A listed base without reflection hooks is hollow: it contributes no
      // fields and is valid in the traversal.
      return true;
    } else {
      return reflection_supported<base_type, SeenList>();
    }
  } else {
    return false;
  }
}

template <class Bases, class SeenList, std::size_t... Index>
consteval bool base_members_supported(std::index_sequence<Index...>) {
  return (base_descriptor_supported<
              std::tuple_element_t<Index, Bases>, SeenList>() &&
          ...);
}

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool descriptor_members_supported(std::index_sequence<Index...>) {
  return (reflection_supported<
              std::remove_cvref_t<typename member_pointer_value<decltype(
                  std::get<Index>(std::declval<const Tuple&>()).member)>::type>,
              SeenList>() && ...);
}

template <class T, class SeenList, std::size_t... Index>
consteval bool fixed_elements_supported(std::index_sequence<Index...>) {
  return (reflection_supported<
              std::remove_cvref_t<std::tuple_element_t<Index, T>>,
              SeenList>() && ...);
}

template <class T, class SeenList>
consteval bool reflection_supported() {
  using bare = bare_t<T>;
  if constexpr (base_type_list_contains<bare, SeenList>::value) {
    // A recursive member type (for example a vector of nodes) or a cycle in
    // reflect_bases; cyclic inheritance is diagnosed by the traversal.
    return true;
  } else if constexpr (std::is_same_v<bare, bool> ||
                       std::is_integral_v<bare> ||
                       std::is_floating_point_v<bare> ||
                       std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view> ||
                       std::is_enum_v<bare>) {
    return true;
  } else if constexpr (is_optional_v<bare>) {
    return reflection_supported<
        typename optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_vector_v<bare>) {
    return reflection_supported<
        typename vector_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_fixed_sequence_v<bare>) {
    return fixed_elements_supported<bare, SeenList>(
        std::make_index_sequence<std::tuple_size_v<bare>>{});
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      return false;
    } else {
      return reflection_supported<
          typename map_traits<bare>::mapped_type, SeenList>();
    }
  } else if constexpr (reflected_object<bare>) {
    using next_seen =
        typename base_type_list_prepend<bare, SeenList>::type;
    bool supported = true;
    if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      if constexpr (!tuple_like_type<descriptors_type>) {
        return false;
      } else {
        supported = supported &&
                    descriptor_members_supported<descriptors_type, next_seen>(
                        std::make_index_sequence<
                            std::tuple_size_v<descriptors_type>>{});
      }
    }
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (!tuple_like_type<bases_type>) {
        return false;
      } else {
        supported = supported &&
                    base_members_supported<bases_type, next_seen>(
                        std::make_index_sequence<
                            std::tuple_size_v<bases_type>>{});
      }
    }
    return supported;
  } else {
    return false;
  }
}

template <class T>
inline constexpr bool reflection_supported_v =
    reflection_supported<bare_t<T>>();

template <class T>
consteval std::string_view unsupported_type_message() {
  return __PRETTY_FUNCTION__;
}

template <class Parent, class Member>
consteval std::string_view unsupported_field_message() {
  return __PRETTY_FUNCTION__;
}

template <class T, class SeenList = base_type_list<>>
constexpr bool type_contains_string_view();

template <class Descriptor, class SeenList, class = void>
struct descriptor_contains_string_view : std::false_type {};

template <class Pointer, class SeenList>
struct descriptor_contains_string_view<
    field<Pointer>, SeenList,
    std::void_t<typename member_pointer_value<Pointer>::type>>
    : std::bool_constant<type_contains_string_view<
          bare_t<typename member_pointer_value<Pointer>::type>,
          SeenList>()> {};

template <class Tuple, class SeenList, std::size_t... Index>
constexpr bool tuple_contains_string_view(std::index_sequence<Index...>) {
  return (descriptor_contains_string_view<
              std::tuple_element_t<Index, Tuple>, SeenList>::value ||
          ...);
}

template <class Descriptor, class SeenList>
constexpr bool base_descriptor_contains_string_view() {
  if constexpr (base_descriptor_type<Descriptor>) {
    using base_type = bare_t<base_type_t<Descriptor>>;
    return type_contains_string_view<base_type, SeenList>();
  } else {
    return false;
  }
}

template <class Bases, class SeenList, std::size_t... Index>
constexpr bool base_tuple_contains_string_view(
    std::index_sequence<Index...>) {
  return (base_descriptor_contains_string_view<
              std::tuple_element_t<Index, Bases>, SeenList>() ||
          ...);
}

template <class T, class SeenList, std::size_t... Index>
constexpr bool fixed_contains_string_view(std::index_sequence<Index...>) {
  return (type_contains_string_view<
              bare_t<std::tuple_element_t<Index, T>>, SeenList>() ||
          ...);
}

template <class T, class SeenList>
constexpr bool type_contains_string_view() {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, std::string_view>) {
    return true;
  } else if constexpr (base_type_list_contains<bare, SeenList>::value) {
    // Recursive member type: its fields are already being inspected by the
    // outer occurrence, so this branch contributes no new string_view.
    return false;
  } else if constexpr (is_optional_v<bare>) {
    return type_contains_string_view<
        typename optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_vector_v<bare>) {
    return type_contains_string_view<
        typename vector_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_array_v<bare>) {
    return type_contains_string_view<
        typename array_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_fixed_sequence_v<bare>) {
    return fixed_contains_string_view<bare, SeenList>(
        std::make_index_sequence<std::tuple_size_v<bare>>{});
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    return type_contains_string_view<key_type, SeenList>() ||
           type_contains_string_view<
               typename map_traits<bare>::mapped_type, SeenList>();
  } else if constexpr (reflectable<bare> || has_bases<bare>) {
    using next_seen = typename base_type_list_prepend<bare, SeenList>::type;
    bool result = false;
    if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<descriptors_type>) {
        result = result ||
                 tuple_contains_string_view<descriptors_type, next_seen>(
                     std::make_index_sequence<
                         std::tuple_size_v<descriptors_type>>{});
      }
    }
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<bases_type>) {
        result = result ||
                 base_tuple_contains_string_view<bases_type, next_seen>(
                     std::make_index_sequence<
                         std::tuple_size_v<bases_type>>{});
      }
    }
    return result;
  } else {
    return false;
  }
}

template <class T, class = void>
struct contains_string_view
    : std::bool_constant<type_contains_string_view<T>()> {};

// True when building a value of this type can append to the builder element
// store, either directly (vector/array/pair/tuple) or through a nested field.
// Used to choose direct element appends when child builds leave the element
// store untouched, preserving contiguous container ranges without staging.
template <class T, class SeenList = base_type_list<>>
constexpr bool type_may_append_elements();

template <class Descriptor, class SeenList, class = void>
struct descriptor_may_append_elements : std::false_type {};

template <class Pointer, class SeenList>
struct descriptor_may_append_elements<
    field<Pointer>, SeenList,
    std::void_t<typename member_pointer_value<Pointer>::type>>
    : std::bool_constant<type_may_append_elements<
          bare_t<typename member_pointer_value<Pointer>::type>,
          SeenList>()> {};

template <class Tuple, class SeenList, std::size_t... Index>
constexpr bool tuple_may_append_elements(std::index_sequence<Index...>) {
  return (descriptor_may_append_elements<
              std::tuple_element_t<Index, Tuple>, SeenList>::value ||
          ...);
}

template <class Descriptor, class SeenList>
constexpr bool base_descriptor_may_append_elements() {
  if constexpr (base_descriptor_type<Descriptor>) {
    using base_type = bare_t<base_type_t<Descriptor>>;
    return type_may_append_elements<base_type, SeenList>();
  } else {
    return false;
  }
}

template <class Bases, class SeenList, std::size_t... Index>
constexpr bool base_tuple_may_append_elements(std::index_sequence<Index...>) {
  return (base_descriptor_may_append_elements<
              std::tuple_element_t<Index, Bases>, SeenList>() ||
          ...);
}

template <class T, class SeenList>
constexpr bool type_may_append_elements() {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool> ||
                std::is_integral_v<bare> ||
                std::is_floating_point_v<bare> ||
                std::is_same_v<bare, std::string> ||
                std::is_same_v<bare, std::string_view> ||
                std::is_enum_v<bare>) {
    return false;
  } else if constexpr (base_type_list_contains<bare, SeenList>::value) {
    // A recursive type is treated conservatively: another path may reach a
    // container field, so callers must stage elements around this build.
    return true;
  } else if constexpr (is_optional_v<bare>) {
    return type_may_append_elements<
        typename optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_vector_v<bare> || is_fixed_sequence_v<bare>) {
    return true;
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      return false;
    } else {
      return type_may_append_elements<
          typename map_traits<bare>::mapped_type, SeenList>();
    }
  } else if constexpr (reflected_object<bare>) {
    using next_seen = typename base_type_list_prepend<bare, SeenList>::type;
    bool result = false;
    if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<descriptors_type>) {
        result = result ||
                 tuple_may_append_elements<descriptors_type, next_seen>(
                     std::make_index_sequence<
                         std::tuple_size_v<descriptors_type>>{});
      }
    }
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<bases_type>) {
        result = result ||
                 base_tuple_may_append_elements<bases_type, next_seen>(
                     std::make_index_sequence<
                         std::tuple_size_v<bases_type>>{});
      }
    }
    return result;
  } else {
    return false;
  }
}

template <class T>
inline constexpr bool build_may_append_elements_v =
    type_may_append_elements<bare_t<T>>();

template <class T, std::size_t... Index>
constexpr bool fixed_sequence_may_append_elements(
    std::index_sequence<Index...>) {
  return (build_may_append_elements_v<
              std::tuple_element_t<Index, T>> ||
          ...);
}

template <class T>
inline constexpr bool fixed_sequence_may_append_elements_v =
    fixed_sequence_may_append_elements<T>(
        std::make_index_sequence<std::tuple_size_v<T>>{});

template <class T>
struct reflection_type_tag {
  inline static constexpr char value = 0;
};

template <class T>
consteval std::string_view inheritance_type_key() noexcept {
  return __PRETTY_FUNCTION__;
}

template <class Seen>
constexpr bool reflection_type_seen(const Seen& seen, const void* tag) noexcept {
  for (const void* item : seen) {
    if (item == tag) {
      return true;
    }
  }
  return false;
}

template <class Seen>
constexpr bool reflection_type_seen(const Seen& seen,
                                    std::string_view tag) noexcept {
  for (const std::string_view item : seen) {
    if (item == tag) {
      return true;
    }
  }
  return false;
}

// Allocation-free visited set sized from the compile-time base traversal.
template <std::size_t Capacity>
struct fixed_type_tags {
  std::array<const void*, Capacity == 0 ? 1 : Capacity> values{};
  std::size_t size = 0;

  void push_back(const void* tag) {
    if (size >= Capacity) {
      throw std::length_error("reflection base traversal overflow");
    }
    values[size++] = tag;
  }

  const void* const* begin() const noexcept { return values.data(); }
  const void* const* end() const noexcept { return values.data() + size; }
};

struct inherited_layout_counts {
  std::size_t fields = 0;
  std::size_t base_visits = 0;
};

template <class T, class... Ancestors>
consteval void compute_inherited_layout_counts(
    inherited_layout_counts& counts,
    std::vector<std::string_view>& visited);

template <class Derived, class Descriptor, class... Ancestors>
consteval void compute_inherited_base_counts(
    inherited_layout_counts& counts, std::vector<std::string_view>& visited) {
  if constexpr (base_descriptor_type<Descriptor>) {
    using base_type = bare_t<base_type_t<Descriptor>>;
    const std::string_view tag = inheritance_type_key<base_type>();
    if (reflection_type_seen(visited, tag)) {
      return;
    }
    visited.push_back(tag);
    ++counts.base_visits;
    compute_inherited_layout_counts<base_type, Ancestors..., bare_t<Derived>>(
        counts, visited);
  } else {
    static_cast<void>(counts);
    static_cast<void>(visited);
  }
}

template <class Derived, class Bases, class... Ancestors, std::size_t... Index>
consteval void compute_inherited_bases_counts(
    inherited_layout_counts& counts, std::vector<std::string_view>& visited,
    std::index_sequence<Index...>) {
  (compute_inherited_base_counts<Derived,
                                 std::tuple_element_t<Index, Bases>,
                                 Ancestors...>(counts, visited),
   ...);
}

template <class T, class... Ancestors>
consteval void compute_inherited_layout_counts(
    inherited_layout_counts& counts, std::vector<std::string_view>& visited) {
  using bare = bare_t<T>;
  if constexpr ((std::is_same_v<bare, bare_t<Ancestors>> || ...)) {
    // Cyclic hierarchies are diagnosed by the traversal static_assert.
    return;
  } else {
    if constexpr (has_bases<bare>) {
      using bases_type = std::remove_cvref_t<
          decltype(reflect_bases(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<bases_type>) {
        compute_inherited_bases_counts<bare, bases_type, Ancestors...>(
            counts, visited,
            std::make_index_sequence<std::tuple_size_v<bases_type>>{});
      }
    }
    if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      if constexpr (tuple_like_type<descriptors_type>) {
        counts.fields += std::tuple_size_v<descriptors_type>;
      }
    }
  }
}

template <class T>
consteval inherited_layout_counts compute_inherited_layout_counts_for() {
  inherited_layout_counts counts;
  std::vector<std::string_view> visited;
  compute_inherited_layout_counts<bare_t<T>>(counts, visited);
  return counts;
}

template <class T>
inline constexpr inherited_layout_counts inherited_layout_counts_v =
    compute_inherited_layout_counts_for<bare_t<T>>();

template <class T, class... Ancestors>
constexpr void collect_inheritance_field_names(
    const T& object, std::vector<std::string_view>& names,
    std::vector<std::string_view>& visited);

template <class Tuple, std::size_t... Index>
constexpr void append_field_names(const Tuple& fields,
                                  std::vector<std::string_view>& names,
                                  std::index_sequence<Index...>) {
  (names.push_back(std::get<Index>(fields).name), ...);
}

template <class Derived, class... Ancestors, class Descriptor>
constexpr void collect_inheritance_base_name(
    const Derived& object, const Descriptor& descriptor,
    std::vector<std::string_view>& names,
    std::vector<std::string_view>& visited) {
  if constexpr (base_descriptor_type<Descriptor>) {
    using base_type = bare_t<base_type_t<Descriptor>>;
    const std::string_view tag = inheritance_type_key<base_type>();
    if (reflection_type_seen(visited, tag)) {
      return;
    }
    visited.push_back(tag);
    const base_type& base_ref = static_cast<const base_type&>(object);
    collect_inheritance_field_names<base_type, Ancestors...,
                                    bare_t<Derived>>(base_ref, names, visited);
  } else {
    static_cast<void>(object);
    static_cast<void>(descriptor);
    static_cast<void>(names);
    static_cast<void>(visited);
  }
}

template <class Derived, class... Ancestors, class Bases, std::size_t... Index>
constexpr void collect_inheritance_base_names(
    const Derived& object, const Bases& bases,
    std::vector<std::string_view>& names,
    std::vector<std::string_view>& visited,
    std::index_sequence<Index...>) {
  (collect_inheritance_base_name<Derived, Ancestors...>(
       object, std::get<Index>(bases), names, visited),
   ...);
}

template <class T, class... Ancestors>
constexpr void collect_inheritance_field_names(
    const T& object, std::vector<std::string_view>& names,
    std::vector<std::string_view>& visited) {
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
        collect_inheritance_base_names<bare, Ancestors...>(
            object, bases, names, visited,
            std::make_index_sequence<std::tuple_size_v<bases_type>>{});
      }
    }
    if constexpr (reflectable<bare>) {
      const auto& fields = reflect_fields(std::as_const(object));
      using fields_type = std::remove_cvref_t<decltype(fields)>;
      if constexpr (tuple_like_type<fields_type>) {
        append_field_names(
            fields, names,
            std::make_index_sequence<std::tuple_size_v<fields_type>>{});
      }
    }
  }
}

template <class T>
constexpr bool field_names_are_unique() {
  const T object{};
  std::vector<std::string_view> names;
  std::vector<std::string_view> visited;
  collect_inheritance_field_names<bare_t<T>>(object, names, visited);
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
concept field_names_inspectable =
    std::is_default_constructible_v<T> &&
    requires {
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
inline constexpr bool field_names_need_runtime_check_v =
    !field_names_inspectable<bare_t<T>>;

template <class T>
constexpr bool inheritance_names_unique() {
  return field_names_unique_v<bare_t<T>>;
}

template <class T, class... Ancestors, class Visited, class Fn>
bool for_each_field_step(T& object, Visited& visited, Fn& fn);

template <class T, class... Ancestors, class Bases, class Visited, class Fn,
          std::size_t... Index>
bool for_each_base_fields(T& object, const Bases& bases, Visited& visited,
                          Fn& fn, std::index_sequence<Index...>) {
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
          !std::is_same_v<base_type, bare_t<T>> &&
              !(std::is_same_v<base_type, bare_t<Ancestors>> || ...),
          "reflect.engine.reflection: cyclic base class hierarchy in "
          "reflect_bases");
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

template <class T, class... Ancestors, class Visited, class Fn>
bool for_each_field_step(T& object, Visited& visited, Fn& fn) {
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
                ok = static_cast<bool>(fn(item.name, object.*(item.member)));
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
  fixed_type_tags<inherited_layout_counts_v<bare>.base_visits> visited;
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
  fixed_type_tags<inherited_layout_counts_v<bare>.base_visits> visited;
  return for_each_field_step<T>(object, visited, fn);
}

template <class T, class Fn>
void for_each_own_field(const T& input, Fn&& fn) {
  const auto& descriptors = reflect_fields(std::as_const(input));
  using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
  if constexpr (!tuple_like_type<descriptors_type>) {
    static_assert(
        unsupported<descriptors_type>,
        "reflect.engine.reflection: reflect_fields(const T&) must return "
        "std::tuple of reflect::engine::field descriptors");
  } else {
    std::apply(
        [&](const auto&... descriptor) {
          (fn(descriptor.name, input.*(descriptor.member)), ...);
        },
        descriptors);
  }
}

inline std::unexpected<error> failure(error_code code, std::string message,
                                      std::string path = {}) {
  return std::unexpected<error>{
      error{0, std::move(message), code, 0, 0, std::move(path)}};
}

inline std::unexpected<error> reflection_depth_failure() {
  return failure(error_code::max_depth, "maximum nesting depth exceeded");
}

inline void check_reflection_depth(std::size_t depth) {
  if (depth >= reflection_max_depth) {
    throw std::length_error("maximum nesting depth exceeded");
  }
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
build_stats measure_node(const T& input, std::size_t depth = 0);

inline std::string_view map_key_view(const std::string& key) noexcept {
  return key;
}

inline std::string_view map_key_view(std::string_view key) noexcept {
  return key;
}

template <class T>
build_stats measure_node(const T& input, std::size_t depth) {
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
      stats = measure_node(*input, depth);
    }
  } else if constexpr (is_vector_v<bare>) {
    check_reflection_depth(depth);
    using element_type = typename vector_traits<bare>::value_type;
    stats.nodes = 1;
    stats.elements = input.size();
    if constexpr (std::is_same_v<element_type, bool>) {
      stats.nodes += input.size();
    } else {
      for (const auto& item : input) {
        const build_stats child = measure_node(item, depth + 1);
        merge_stats(stats, child);
      }
    }
  } else if constexpr (is_fixed_sequence_v<bare>) {
    check_reflection_depth(depth);
    stats.nodes = 1;
    stats.elements = std::tuple_size_v<bare>;
    for_each_index<std::tuple_size_v<bare>>([&](auto constant) {
      constexpr std::size_t Index = decltype(constant)::value;
      merge_stats(stats, measure_node(std::get<Index>(input), depth + 1));
    });
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
    } else {
      check_reflection_depth(depth);
      stats.nodes = 1;
      stats.members = input.size();
      for (const auto& entry : input) {
        stats.text_bytes += map_key_view(entry.first).size();
        merge_stats(stats, measure_node(entry.second, depth + 1));
      }
    }
  } else if constexpr (std::is_enum_v<bare>) {
    stats.nodes = 1;
  } else if constexpr (reflected_object<bare>) {
    check_reflection_depth(depth);
    stats.nodes = 1;
    if constexpr (reflectable<bare> && !has_bases<bare>) {
      static_assert(
          inheritance_names_unique<bare>(),
          "reflect.engine.reflection: duplicate serialized field name across "
          "inherited and own reflected fields; every field name must be unique "
          "across the base hierarchy and the derived type");
      for_each_own_field(input, [&stats, depth](std::string_view name,
                                                const auto& item) {
        using member_type = bare_t<decltype(item)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare, member_type>());
        build_stats child = measure_node(item, depth + 1);
        child.text_bytes += name.size();
        child.members += 1;
        merge_stats(stats, child);
      });
    } else {
      for_each_field(input, [&stats, depth](std::string_view name,
                                            const auto& item) {
        using member_type = bare_t<decltype(item)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare, member_type>());
        build_stats child = measure_node(item, depth + 1);
        child.text_bytes += name.size();
        child.members += 1;
        merge_stats(stats, child);
      });
    }
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
  }
  return stats;
}

template <class T>
std::uint32_t build_node(builder& out, const T& input,
                         std::size_t depth = 0) {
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
    return build_node(out, *input, depth);
  } else if constexpr (is_vector_v<bare>) {
    check_reflection_depth(depth);
    using element_type = typename vector_traits<bare>::value_type;
    if constexpr (!build_may_append_elements_v<element_type>) {
      const std::size_t mark = out.element_mark();
      if constexpr (std::is_same_v<element_type, bool>) {
        for (const bool item : input) {
          out.push_element(out.make_bool(item));
        }
      } else {
        for (const auto& item : input) {
          out.push_element(build_node(out, item, depth + 1));
        }
      }
      return out.make_array_since(mark);
    }
    std::vector<std::uint32_t> elements;
    elements.reserve(input.size());
    if constexpr (std::is_same_v<element_type, bool>) {
      for (const bool item : input) {
        elements.push_back(out.make_bool(item));
      }
    } else {
      for (const auto& item : input) {
        elements.push_back(build_node(out, item, depth + 1));
      }
    }
    return out.make_array(std::move(elements));
  } else if constexpr (is_fixed_sequence_v<bare>) {
    check_reflection_depth(depth);
    if constexpr (!fixed_sequence_may_append_elements_v<bare>) {
      const std::size_t mark = out.element_mark();
      for_each_index<std::tuple_size_v<bare>>([&](auto constant) {
        constexpr std::size_t Index = decltype(constant)::value;
        out.push_element(build_node(out, std::get<Index>(input), depth + 1));
      });
      return out.make_array_since(mark);
    }
    std::vector<std::uint32_t> elements;
    elements.reserve(std::tuple_size_v<bare>);
    for_each_index<std::tuple_size_v<bare>>([&](auto constant) {
      constexpr std::size_t Index = decltype(constant)::value;
      elements.push_back(build_node(out, std::get<Index>(input), depth + 1));
    });
    return out.make_array(std::move(elements));
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return out.make_null();
    } else {
      check_reflection_depth(depth);
      std::vector<std::uint32_t> values;
      values.reserve(input.size());
      if constexpr (map_traits<bare>::is_unordered) {
        // Unordered map iteration order is implementation-defined; sort by
        // key bytes so serialization is deterministic across builds.
        std::vector<const typename bare::value_type*> ordered;
        ordered.reserve(input.size());
        for (const auto& entry : input) {
          ordered.push_back(&entry);
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto* left, const auto* right) {
                    return map_key_view(left->first) <
                           map_key_view(right->first);
                  });
        for (const auto* entry : ordered) {
          values.push_back(build_node(out, entry->second, depth + 1));
        }
        const std::size_t mark = out.member_mark();
        for (std::size_t index = 0; index < ordered.size(); ++index) {
          out.push_member(map_key_view(ordered[index]->first),
                          values[index]);
        }
        return out.make_object_since(mark);
      }
      for (const auto& entry : input) {
        values.push_back(build_node(out, entry.second, depth + 1));
      }
      const std::size_t mark = out.member_mark();
      std::size_t index = 0;
      for (const auto& entry : input) {
        out.push_member(map_key_view(entry.first), values[index++]);
      }
      return out.make_object_since(mark);
    }
  } else if constexpr (std::is_enum_v<bare>) {
    using underlying = std::underlying_type_t<bare>;
    if constexpr (has_enum_table<bare>) {
      const auto& entries = enum_table<bare>();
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
        throw std::invalid_argument(
            "enum value is not listed in reflect_enum");
      }
      return out.make_string(name);
    } else if constexpr (std::is_same_v<underlying, bool>) {
      return out.make_bool(static_cast<underlying>(input));
    } else {
      return build_node(out, static_cast<underlying>(input), depth);
    }
  } else if constexpr (reflected_object<bare>) {
    check_reflection_depth(depth);
    if constexpr (reflectable<bare> && !has_bases<bare>) {
      static_assert(
          inheritance_names_unique<bare>(),
          "reflect.engine.reflection: duplicate serialized field name across "
          "inherited and own reflected fields; every field name must be unique "
          "across the base hierarchy and the derived type");
      const auto& descriptors = reflect_fields(std::as_const(input));
      using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
      if constexpr (!tuple_like_type<descriptors_type>) {
        static_assert(
            unsupported<descriptors_type>,
            "reflect.engine.reflection: reflect_fields(const T&) must return "
            "std::tuple of reflect::engine::field descriptors");
      } else {
        constexpr std::size_t field_count =
            std::tuple_size_v<descriptors_type>;
        std::array<std::uint32_t, field_count> values{};
        for_each_index<field_count>([&](auto constant) {
          constexpr std::size_t Index = decltype(constant)::value;
          const auto& descriptor = std::get<Index>(descriptors);
          using descriptor_type =
              std::remove_cvref_t<decltype(descriptor)>;
          using member_type = field_member_t<bare, descriptor_type>;
          static_assert(reflection_supported_v<member_type>,
                        unsupported_field_message<bare, member_type>());
          values[Index] = build_node(out, input.*(descriptor.member),
                                     depth + 1);
        });
        const std::size_t mark = out.member_mark();
        for_each_index<field_count>([&](auto constant) {
          constexpr std::size_t Index = decltype(constant)::value;
          out.push_member(std::get<Index>(descriptors).name,
                          values[Index]);
        });
        return out.make_object_since(mark);
      }
    } else {
      std::vector<builder::object_entry> entries;
      for_each_field(input, [&out, &entries, depth](
                                std::string_view name, const auto& item) {
        using member_type = bare_t<decltype(item)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare, member_type>());
        entries.push_back(builder::object_entry{
            name, build_node(out, item, depth + 1)});
      });
      return out.make_object(std::move(entries));
    }
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
    return out.make_null();
  }
}

inline bool set_serialization_error(error& problem, error_code code,
                                    std::string_view message) {
  problem = error{0, std::string{message}, code, 0, 0, {}};
  return false;
}

inline void prefix_serialization_field_error(error& problem,
                                             std::string_view name) {
  std::string detail = std::move(problem.message);
  problem.message = "field '";
  problem.message.append(name.data(), name.size());
  problem.message += "': ";
  problem.message += detail;
  problem.path = "/" + escape_token(name) + problem.path;
}

template <class T>
bool validate_serializable_node(const T& input, std::size_t depth,
                                error& problem) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool> ||
                std::is_integral_v<bare> ||
                std::is_floating_point_v<bare> ||
                std::is_same_v<bare, std::string> ||
                std::is_same_v<bare, std::string_view>) {
    return true;
  } else if constexpr (is_optional_v<bare>) {
    if (!input.has_value()) {
      return true;
    }
    return validate_serializable_node(*input, depth, problem);
  } else if constexpr (is_vector_v<bare>) {
    if (depth >= reflection_max_depth) {
      return set_serialization_error(
          problem, error_code::max_depth, "maximum nesting depth exceeded");
    }
    using element_type = typename vector_traits<bare>::value_type;
    if constexpr (std::is_same_v<element_type, bool>) {
      return true;
    } else {
      std::size_t index = 0;
      for (const auto& item : input) {
        if (!validate_serializable_node(item, depth + 1, problem)) {
          problem.path = "/" + std::to_string(index) + problem.path;
          return false;
        }
        ++index;
      }
      return true;
    }
  } else if constexpr (is_fixed_sequence_v<bare>) {
    if (depth >= reflection_max_depth) {
      return set_serialization_error(
          problem, error_code::max_depth, "maximum nesting depth exceeded");
    }
    bool ok = true;
    for_each_index<std::tuple_size_v<bare>>([&](auto constant) {
      if (!ok) {
        return;
      }
      constexpr std::size_t Index = decltype(constant)::value;
      if (!validate_serializable_node(std::get<Index>(input), depth + 1,
                                      problem)) {
        problem.path = "/" + std::to_string(Index) + problem.path;
        ok = false;
      }
    });
    return ok;
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return true;
    } else {
      if (depth >= reflection_max_depth) {
        return set_serialization_error(
            problem, error_code::max_depth, "maximum nesting depth exceeded");
      }
      if constexpr (map_traits<bare>::is_unordered) {
        std::vector<const typename bare::value_type*> ordered;
        ordered.reserve(input.size());
        for (const auto& entry : input) {
          ordered.push_back(&entry);
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto* left, const auto* right) {
                    return map_key_view(left->first) <
                           map_key_view(right->first);
                  });
        for (const auto* entry : ordered) {
          if (!validate_serializable_node(entry->second, depth + 1,
                                          problem)) {
            prefix_serialization_field_error(problem,
                                             map_key_view(entry->first));
            return false;
          }
        }
      } else {
        for (const auto& entry : input) {
          if (!validate_serializable_node(entry.second, depth + 1, problem)) {
            prefix_serialization_field_error(problem,
                                             map_key_view(entry.first));
            return false;
          }
        }
      }
      return true;
    }
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (has_enum_table<bare>) {
      const auto& entries = enum_table<bare>();
      bool found = false;
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.value == input ? (found = true) : false),
             ...);
          },
          entries);
      if (!found) {
        return set_serialization_error(
            problem, error_code::type_mismatch,
            "enum value is not listed in reflect_enum");
      }
    }
    return true;
  } else if constexpr (reflected_object<bare>) {
    if (depth >= reflection_max_depth) {
      return set_serialization_error(
          problem, error_code::max_depth, "maximum nesting depth exceeded");
    }
    if constexpr (reflectable<bare> && !has_bases<bare>) {
      static_assert(
          inheritance_names_unique<bare>(),
          "reflect.engine.reflection: duplicate serialized field name across "
          "inherited and own reflected fields; every field name must be unique "
          "across the base hierarchy and the derived type");
      const auto& descriptors = reflect_fields(std::as_const(input));
      using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
      if constexpr (!tuple_like_type<descriptors_type>) {
        static_assert(
            unsupported<descriptors_type>,
            "reflect.engine.reflection: reflect_fields(const T&) must return "
            "std::tuple of reflect::engine::field descriptors");
        return true;
      } else {
        constexpr std::size_t field_count =
            std::tuple_size_v<descriptors_type>;
        bool ok = true;
        for_each_index<field_count>([&](auto constant) {
          if (!ok) {
            return;
          }
          constexpr std::size_t Index = decltype(constant)::value;
          const auto& descriptor = std::get<Index>(descriptors);
          using descriptor_type = std::remove_cvref_t<decltype(descriptor)>;
          using member_type = field_member_t<bare, descriptor_type>;
          static_assert(reflection_supported_v<member_type>,
                        unsupported_field_message<bare, member_type>());
          if (!validate_serializable_node(input.*(descriptor.member),
                                          depth + 1, problem)) {
            prefix_serialization_field_error(problem, descriptor.name);
            ok = false;
          }
        });
        return ok;
      }
    } else {
      bool ok = true;
      for_each_field(input, [&](std::string_view name, const auto& item) {
        if (!ok) {
          return;
        }
        using member_type = bare_t<decltype(item)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare, member_type>());
        if (!validate_serializable_node(item, depth + 1, problem)) {
          prefix_serialization_field_error(problem, name);
          ok = false;
        }
      });
      return ok;
    }
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
    return true;
  }
}

inline std::uint16_t load_le16(const char* bytes) noexcept {
  return static_cast<std::uint16_t>(
      static_cast<std::uint16_t>(
          static_cast<unsigned char>(bytes[0])) |
      static_cast<std::uint16_t>(
          static_cast<std::uint16_t>(
              static_cast<unsigned char>(bytes[1]))
          << 8U));
}

inline std::uint32_t load_le32(const char* bytes) noexcept {
  return static_cast<std::uint32_t>(
         static_cast<std::uint32_t>(
             static_cast<unsigned char>(bytes[0]))) |
         (static_cast<std::uint32_t>(
              static_cast<unsigned char>(bytes[1]))
          << 8U) |
         (static_cast<std::uint32_t>(
              static_cast<unsigned char>(bytes[2]))
          << 16U) |
         (static_cast<std::uint32_t>(
              static_cast<unsigned char>(bytes[3]))
          << 24U);
}

inline std::uint64_t load_le64(const char* bytes) noexcept {
  return static_cast<std::uint64_t>(load_le32(bytes)) |
         (static_cast<std::uint64_t>(load_le32(bytes + 4)) << 32U);
}

inline bool bytes_equal(const char* left, const char* right,
                        std::size_t size) noexcept {
  if (size >= 8) {
    std::size_t offset = 0;
    while (offset + 8 < size) {
      if (load_le64(left + offset) != load_le64(right + offset)) {
        return false;
      }
      offset += 8;
    }
    return load_le64(left + size - 8) ==
           load_le64(right + size - 8);
  }
  if (size >= 4) {
    if (load_le32(left) != load_le32(right)) {
      return false;
    }
    return size == 4 ||
           load_le32(left + size - 4) ==
               load_le32(right + size - 4);
  }
  if (size >= 2) {
    if (load_le16(left) != load_le16(right)) {
      return false;
    }
    return size == 2 ||
           load_le16(left + size - 2) ==
               load_le16(right + size - 2);
  }
  return size == 0 || left[0] == right[0];
}

// Cached per-type descriptor lookup metadata, built once per descriptor tuple.
// Mirrors the extraction path so repeated field matching avoids an O(members
// times fields) string comparison walk.
struct field_metadata {
  static constexpr std::uint8_t no_field = 0xFF;
  static constexpr std::size_t max_fields = 64;
  static constexpr std::size_t hash_table_size = 128;
  static constexpr std::size_t hash_table_mask = hash_table_size - 1;
  // Dispatch hint and collision snapshot. Shapes are always cached; when two
  // names share a first byte, the names are copied once and a deterministic
  // hash table resolves the collision without a linear walk. Lookups compare
  // the live name bytes per object, and reflect_fields hooks whose live names
  // differ from the cached snapshot fall back to the linear scan, preserving
  // exact results for caller-owned runtime storage that changes between calls.
  std::array<std::int8_t, 256> unique_first{};
  std::int8_t first_empty = -1;
  std::array<std::uint64_t, max_fields> name_shapes{};
  std::array<std::uint32_t, max_fields> name_offsets{};
  std::array<std::uint32_t, max_fields> name_lengths{};
  std::string names_bytes;
  std::array<std::uint8_t, hash_table_size> hash_slots{};
  std::size_t count = 0;
  bool has_collisions = false;
  bool usable = false;
};

inline std::uint64_t field_name_shape(std::string_view name) noexcept {
  const std::uint64_t first =
      name.empty() ? 0ULL
                   : static_cast<std::uint64_t>(
                         static_cast<unsigned char>(name.front()));
  return (static_cast<std::uint64_t>(name.size()) << 8U) | first;
}

inline std::uint64_t field_name_hash(std::string_view name) noexcept {
  std::uint64_t hash =
      14695981039346656037ULL ^ static_cast<std::uint64_t>(name.size());
  for (const char c : name) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  hash ^= hash >> 33U;
  hash *= 0xff51afd7ed558ccdULL;
  hash ^= hash >> 33U;
  return hash;
}

template <class Tuple, std::size_t... Index>
field_metadata build_field_metadata(const Tuple& descriptors,
                                    std::index_sequence<Index...>) {
  field_metadata meta;
  meta.unique_first.fill(-1);
  meta.hash_slots.fill(field_metadata::no_field);
  meta.count = sizeof...(Index);
  constexpr std::size_t count = sizeof...(Index);
  if constexpr (count <= field_metadata::max_fields) {
    const std::array<std::string_view, count> names{
        std::get<Index>(descriptors).name...};
    meta.usable = true;
    for (std::size_t i = 0; i < count; ++i) {
      const std::string_view name = names[i];
      meta.name_shapes[i] = field_name_shape(name);
      if (name.empty()) {
        if (meta.first_empty < 0) {
          meta.first_empty = static_cast<std::int8_t>(i);
        }
        continue;
      }
      const unsigned char first =
          static_cast<unsigned char>(name.front());
      const std::int8_t slot = meta.unique_first[first];
      if (slot == -1) {
        meta.unique_first[first] = static_cast<std::int8_t>(i);
      } else if (slot >= 0) {
        meta.unique_first[first] = -2;
        meta.has_collisions = true;
      }
    }
    if (meta.has_collisions) {
      std::size_t total_bytes = 0;
      for (const std::string_view name : names) {
        total_bytes += name.size();
      }
      meta.names_bytes.reserve(total_bytes);
      for (std::size_t i = 0; i < count; ++i) {
        const std::string_view name = names[i];
        meta.name_offsets[i] =
            static_cast<std::uint32_t>(meta.names_bytes.size());
        meta.name_lengths[i] = static_cast<std::uint32_t>(name.size());
        if (!name.empty()) {
          meta.names_bytes.append(name.data(), name.size());
        }
        std::size_t slot = static_cast<std::size_t>(
                               field_name_hash(name)) &
                           field_metadata::hash_table_mask;
        while (meta.hash_slots[slot] != field_metadata::no_field) {
          slot = (slot + 1U) & field_metadata::hash_table_mask;
        }
        meta.hash_slots[slot] = static_cast<std::uint8_t>(i);
      }
    }
  } else {
    meta.names_bytes.clear();
  }
  return meta;
}

template <class Tuple>
const field_metadata& metadata_for(const Tuple& descriptors) {
  static const field_metadata meta = build_field_metadata(
      descriptors, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
  return meta;
}

template <class Tuple, std::size_t... Index>
std::array<std::string_view, sizeof...(Index)> collect_field_names(
    const Tuple& descriptors, std::index_sequence<Index...>) {
  return std::array<std::string_view, sizeof...(Index)>{
      std::get<Index>(descriptors).name...};
}

template <class Tuple>
auto collect_field_names(const Tuple& descriptors) {
  return collect_field_names(
      descriptors, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
}

template <std::size_t Count>
inline bool field_names_match_metadata(
    const field_metadata& meta,
    const std::array<std::string_view, Count>& names) noexcept {
  if (!meta.usable || meta.count != Count) {
    return false;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    if (field_name_shape(names[i]) != meta.name_shapes[i]) {
      return false;
    }
  }
  if (!meta.has_collisions) {
    return true;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    const std::uint32_t length = meta.name_lengths[i];
    if (names[i].size() != length) {
      return false;
    }
    if (length != 0 &&
        !bytes_equal(names[i].data(),
                     meta.names_bytes.data() + meta.name_offsets[i], length)) {
      return false;
    }
  }
  return true;
}

template <std::size_t Count>
inline std::uint8_t lookup_field(
    const field_metadata& meta,
    const std::array<std::string_view, Count>& names, bool names_match,
    std::string_view key) noexcept {
  if constexpr (Count == 0) {
    static_cast<void>(meta);
    static_cast<void>(names);
    static_cast<void>(names_match);
    static_cast<void>(key);
    return field_metadata::no_field;
  } else {
    if (key.empty()) {
      if (names_match && meta.first_empty >= 0 &&
          static_cast<std::size_t>(meta.first_empty) < Count) {
        return static_cast<std::uint8_t>(meta.first_empty);
      }
      for (std::size_t i = 0; i < Count; ++i) {
        if (names[i].empty()) {
          return static_cast<std::uint8_t>(i);
        }
      }
      return field_metadata::no_field;
    }
    if (names_match) {
      const std::int8_t hint =
          meta.unique_first[static_cast<unsigned char>(key.front())];
      if (hint != -2) {
        if (hint < 0 || static_cast<std::size_t>(hint) >= Count) {
          return field_metadata::no_field;
        }
        const std::size_t index = static_cast<std::size_t>(hint);
        const std::string_view name = names[index];
        if (name.size() == key.size() && !name.empty() &&
            name.front() == key.front() &&
            bytes_equal(name.data(), key.data(), key.size())) {
          return static_cast<std::uint8_t>(index);
        }
        return field_metadata::no_field;
      }
      if (meta.has_collisions) {
        std::size_t slot = static_cast<std::size_t>(
                               field_name_hash(key)) &
                           field_metadata::hash_table_mask;
        for (;;) {
          const std::uint8_t index = meta.hash_slots[slot];
          if (index == field_metadata::no_field) {
            return field_metadata::no_field;
          }
          if (static_cast<std::size_t>(index) < Count) {
            const std::string_view name = names[index];
            if (name.size() == key.size() && !name.empty() &&
                name.front() == key.front() &&
                bytes_equal(name.data(), key.data(), key.size())) {
              return index;
            }
          }
          slot = (slot + 1U) & field_metadata::hash_table_mask;
        }
      }
    }
    for (std::size_t i = 0; i < Count; ++i) {
      const std::string_view name = names[i];
      if (name.size() == key.size() && !name.empty() &&
          name.front() == key.front() &&
          bytes_equal(name.data(), key.data(), key.size())) {
        return static_cast<std::uint8_t>(i);
      }
    }
    return field_metadata::no_field;
  }
}

template <class T>
result<T> read_node(const value& input, std::size_t depth = 0);

template <class T>
inline constexpr bool is_reflected_scalar_v = [] {
  using bare = bare_t<T>;
  return std::is_same_v<bare, bool> || std::is_integral_v<bare> ||
         std::is_floating_point_v<bare> ||
         std::is_same_v<bare, std::string> ||
         std::is_same_v<bare, std::string_view>;
}();

inline void set_reflection_error(error& problem, error_code code,
                                  std::string_view message) {
  problem = error{};
  problem.code = code;
  problem.message.assign(message.data(), message.size());
}

inline void wrap_reflected_field_error(error& problem,
                                       std::string_view name) {
  std::string detail = std::move(problem.message);
  problem.message = "field '";
  problem.message.append(name.data(), name.size());
  problem.message += "': ";
  problem.message += detail;
  problem.path = "/" + escape_token(name) + problem.path;
}

inline void set_reflection_field_error(
    error& problem, error_code code, std::string_view name) {
  problem = error{};
  problem.offset = 0;
  problem.code = code;
  problem.message = code == error_code::duplicate_key
                        ? "duplicate reflected field name '"
                        : "missing field '";
  problem.message.append(name.data(), name.size());
  problem.message += "'";
  problem.path = "/" + escape_token(name);
}

template <class T>
bool read_scalar_value(const value& input, T& out, error& problem) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (!input.is_bool()) {
      set_reflection_error(problem, error_code::type_mismatch,
                           "expected boolean");
      return false;
    }
    out = static_cast<bare>(input.as_bool());
    return true;
  } else if constexpr (std::is_integral_v<bare>) {
    if (!input.is_int64()) {
      set_reflection_error(problem, error_code::type_mismatch,
                           "expected integer");
      return false;
    }
    const std::int64_t raw = input.as_int64();
    if constexpr (std::is_signed_v<bare>) {
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        set_reflection_error(problem, error_code::out_of_range,
                             "integer out of range");
        return false;
      }
    } else {
      if (raw < 0 ||
          static_cast<std::uint64_t>(raw) >
              static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        set_reflection_error(problem, error_code::out_of_range,
                             "integer out of range");
        return false;
      }
    }
    out = static_cast<bare>(raw);
    return true;
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (!input.is_number()) {
      set_reflection_error(problem, error_code::type_mismatch,
                           "expected number");
      return false;
    }
    const double raw = input.as_double();
    if (!std::isfinite(raw)) {
      set_reflection_error(problem, error_code::number_out_of_range,
                           "number out of range");
      return false;
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(narrowed)) {
      set_reflection_error(problem, error_code::number_out_of_range,
                           "number out of range");
      return false;
    }
    out = narrowed;
    return true;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (!input.is_string()) {
      set_reflection_error(problem, error_code::type_mismatch,
                           "expected string");
      return false;
    }
    out.assign(input.as_string());
    return true;
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (!input.is_string()) {
      set_reflection_error(problem, error_code::type_mismatch,
                           "expected string");
      return false;
    }
    out = input.as_string();
    return true;
  } else {
    return false;
  }
}

// Deep reflection extraction uses a type-erased slot loop so nested
// containers do not keep the variadic field visitor frames on the stack.
inline constexpr std::size_t reflection_slot_threshold = 64;

inline constexpr std::size_t object_no_field = static_cast<std::size_t>(-1);

struct object_field_slot {  std::string_view name;
  void* destination = nullptr;
  bool optional = false;
  bool (*read)(const value&, void*, std::size_t, error&) = nullptr;
};

template <class Member>
bool read_object_field_member(const value& input, void* destination,
                              std::size_t depth, error& problem) {
  using member_type = std::remove_cvref_t<Member>;
  member_type& member = *static_cast<member_type*>(destination);
  if constexpr (is_reflected_scalar_v<member_type>) {
    return read_scalar_value(input, member, problem);
  } else {
    result<member_type> parsed = read_node<member_type>(input, depth + 1);
    if (!parsed) {
      problem = std::move(parsed.error());
      return false;
    }
    member = std::move(*parsed);
    return true;
  }
}

template <class T, class Tuple, std::size_t... Index>
void fill_object_field_slots(
    T& out, const Tuple& descriptors, object_field_slot* slots,
    std::index_sequence<Index...>) {
  auto fill = [&]<std::size_t I>() {
    const auto& descriptor = std::get<I>(descriptors);
    using descriptor_type = std::remove_cvref_t<decltype(descriptor)>;
    using member_type = field_member_t<T, descriptor_type>;
    object_field_slot& slot = slots[I];
    slot.name = descriptor.name;
    slot.destination =
        static_cast<void*>(std::addressof(out.*(descriptor.member)));
    slot.optional = is_optional_v<member_type>;
    slot.read = &read_object_field_member<member_type>;
  };
  (fill.template operator()<Index>(), ...);
}

inline std::size_t lookup_object_field_slim(
    const field_metadata& meta, const object_field_slot* slots,
    std::size_t field_count, bool names_match,
    std::string_view key) noexcept {
  if (field_count == 0) {
    return object_no_field;
  }
  if (key.empty()) {
    if (names_match && meta.first_empty >= 0 &&
        static_cast<std::size_t>(meta.first_empty) < field_count) {
      return static_cast<std::size_t>(meta.first_empty);
    }
    for (std::size_t index = 0; index < field_count; ++index) {
      if (slots[index].name.empty()) {
        return index;
      }
    }
    return object_no_field;
  }
  if (names_match) {
    const std::int8_t hint =
        meta.unique_first[static_cast<unsigned char>(key.front())];
    if (hint != -2) {
      if (hint < 0 || static_cast<std::size_t>(hint) >= field_count) {
        return object_no_field;
      }
      const std::size_t index = static_cast<std::size_t>(hint);
      const std::string_view name = slots[index].name;
      if (name.size() == key.size() && !name.empty() &&
          name.front() == key.front() &&
          bytes_equal(name.data(), key.data(), key.size())) {
        return index;
      }
      return object_no_field;
    }
    if (meta.has_collisions) {
      std::size_t slot = static_cast<std::size_t>(
                             field_name_hash(key)) &
                         field_metadata::hash_table_mask;
      for (;;) {
        const std::uint8_t index = meta.hash_slots[slot];
        if (index == field_metadata::no_field) {
          return object_no_field;
        }
        if (static_cast<std::size_t>(index) < field_count) {
          const std::string_view name = slots[index].name;
          if (name.size() == key.size() && !name.empty() &&
              name.front() == key.front() &&
              bytes_equal(name.data(), key.data(), key.size())) {
            return static_cast<std::size_t>(index);
          }
        }
        slot = (slot + 1U) & field_metadata::hash_table_mask;
      }
    }
  }
  for (std::size_t index = 0; index < field_count; ++index) {
    const std::string_view name = slots[index].name;
    if (name.size() == key.size() && !name.empty() &&
        name.front() == key.front() &&
        bytes_equal(name.data(), key.data(), key.size())) {
      return index;
    }
  }
  return object_no_field;
}

inline void map_object_fields_slim(
    const value& input, const object_field_slot* slots,
    std::size_t field_count, const field_metadata& meta,
    std::size_t* member_indices) noexcept {
  bool names_match = meta.usable && meta.count == field_count;
  if (names_match) {
    for (std::size_t index = 0; index < field_count; ++index) {
      if (field_name_shape(slots[index].name) != meta.name_shapes[index]) {
        names_match = false;
        break;
      }
    }
    if (names_match && meta.has_collisions) {
      for (std::size_t index = 0; index < field_count; ++index) {
        const std::uint32_t length = meta.name_lengths[index];
        if (slots[index].name.size() != length ||
            (length != 0 &&
             !bytes_equal(slots[index].name.data(),
                          meta.names_bytes.data() + meta.name_offsets[index],
                          length))) {
          names_match = false;
          break;
        }
      }
    }
  }
  const std::size_t count = input.size();
  const value_access::container view = value_access::object_children(input);
  for (std::size_t member_index = 0; member_index < count; ++member_index) {
    const std::string_view key = value_access::object_key(view, member_index);
    const std::size_t found = lookup_object_field_slim(
        meta, slots, field_count, names_match, key);
    if (found != object_no_field && member_indices[found] ==
                                           std::numeric_limits<std::size_t>::max()) {
      member_indices[found] = member_index;
    }
  }
}

template <std::size_t Count>
struct slim_object_state {
  std::array<object_field_slot, Count == 0 ? 1 : Count> slots{};
  std::array<std::size_t, Count> member_indices{};
};

template <class T, class Tuple, std::size_t... Index>
bool read_object_fields_slim(
    const value& input, T& out, const Tuple& descriptors,
    const field_metadata& meta, std::size_t depth, error& problem,
    std::index_sequence<Index...>) {
  constexpr std::size_t field_count = sizeof...(Index);
  constexpr std::size_t no_member = static_cast<std::size_t>(-1);
  std::unique_ptr<slim_object_state<field_count>> state =
      std::make_unique<slim_object_state<field_count>>();
  state->member_indices.fill(no_member);
  if constexpr (field_count > 0) {
    fill_object_field_slots<T>(out, descriptors, state->slots.data(),
                               std::index_sequence<Index...>{});
  }
  map_object_fields_slim(input, state->slots.data(), field_count, meta,
                         state->member_indices.data());
  const value_access::container view = value_access::object_children(input);
  for (std::size_t index = 0; index < field_count; ++index) {
    const object_field_slot& slot = state->slots[index];
    if constexpr (field_names_need_runtime_check_v<T>) {
      for (std::size_t previous = 0; previous < index; ++previous) {
        if (state->slots[previous].name == slot.name) {
          set_reflection_field_error(
              problem, error_code::duplicate_key, slot.name);
          return false;
        }
      }
    }
    const std::size_t member_index = state->member_indices[index];
    if (member_index == no_member) {
      if (!slot.optional) {
        problem = error{};
        problem.offset = 0;
        problem.code = error_code::missing_field;
        problem.message = "missing field '";
        problem.message.append(slot.name.data(), slot.name.size());
        problem.message += "'";
        problem.path = "/" + escape_token(slot.name);
        return false;
      }
      continue;
    }
    const value member = value_access::object_child(view, member_index);
    if (!slot.read(member, slot.destination, depth, problem)) {
      wrap_reflected_field_error(problem, slot.name);
      return false;
    }
  }
  return true;
}

template <class T, class Tuple, std::size_t... Index>
bool read_object_fields_in_order_into(
    const value& input, T& out, const Tuple& descriptors,
    const field_metadata& meta, std::size_t depth, error& problem,
    std::index_sequence<Index...>) {
  constexpr std::size_t field_count = sizeof...(Index);
  constexpr std::size_t no_member = static_cast<std::size_t>(-1);
  std::array<std::size_t, field_count> member_indices;
  member_indices.fill(no_member);
  const std::size_t count = input.size();
  const value_access::container view = value_access::object_children(input);
  const auto names = collect_field_names(descriptors);
  if (count > 0) {
    const bool names_match = field_names_match_metadata(meta, names);
    for (std::size_t member_index = 0; member_index < count; ++member_index) {
      const std::string_view key =
          value_access::object_key(view, member_index);
      const std::uint8_t field_index =
          lookup_field(meta, names, names_match, key);
      if (field_index == field_metadata::no_field) {
        continue;
      }
      const std::size_t index = static_cast<std::size_t>(field_index);
      if (index < field_count && member_indices[index] == no_member) {
        member_indices[index] = member_index;
      }
    }
  }
  bool ok = true;
  [[maybe_unused]] auto visit = [&]<std::size_t I>() {
    if (!ok) {
      return;
    }
    const auto& descriptor = std::get<I>(descriptors);
    using descriptor_type = std::remove_cvref_t<decltype(descriptor)>;
    using member_type = field_member_t<T, descriptor_type>;
    if constexpr (field_names_need_runtime_check_v<T> && I > 0) {
      for (std::size_t previous = 0; previous < I; ++previous) {
        if (names[previous] == descriptor.name) {
          set_reflection_field_error(
              problem, error_code::duplicate_key, descriptor.name);
          ok = false;
          return;
        }
      }
    }
    const std::size_t member_index = member_indices[I];
    if (member_index == no_member) {
      if constexpr (!is_optional_v<member_type>) {
        problem = error{};
        problem.offset = 0;
        problem.code = error_code::missing_field;
        problem.message = "missing field '";
        problem.message.append(descriptor.name.data(), descriptor.name.size());
        problem.message += "'";
        problem.path = "/" + escape_token(descriptor.name);
        ok = false;
      }
      return;
    }
    const value member =
        value_access::object_child(view, member_index);
    if constexpr (is_reflected_scalar_v<member_type>) {
      if (!read_scalar_value(member, out.*(descriptor.member), problem)) {
        wrap_reflected_field_error(problem, descriptor.name);
        ok = false;
      }
      return;
    }
    result<member_type> parsed = read_node<member_type>(member, depth + 1);
    if (!parsed) {
      problem = std::move(parsed.error());
      wrap_reflected_field_error(problem, descriptor.name);
      ok = false;
      return;
    }
    out.*(descriptor.member) = std::move(*parsed);
  };
  (visit.template operator()<Index>(), ...);
  return ok;
}

template <class T, class Tuple, std::size_t... Index>
result<T> read_object_fields_in_order(const value& input, T& out,
                                      const Tuple& descriptors,
                                      const field_metadata& meta,
                                      std::size_t depth,
                                      std::index_sequence<Index...> indices) {
  error problem;
  if (!read_object_fields_in_order_into<T>(
          input, out, descriptors, meta, depth, problem, indices)) {
    return std::unexpected<error>{std::move(problem)};
  }
  return out;
}

template <class T>
consteval bool direct_readable_object_impl() {
  using bare = bare_t<T>;
  if constexpr (!reflectable<bare> || has_bases<bare>) {
    return false;
  } else {
    using descriptors_type = std::remove_cvref_t<
        decltype(reflect_fields(std::declval<const bare&>()))>;
    if constexpr (!tuple_like_type<descriptors_type>) {
      return false;
    } else {
      return std::tuple_size_v<descriptors_type> <= 64;
    }
  }
}

template <class T>
inline constexpr bool direct_readable_object_v =
    direct_readable_object_impl<bare_t<T>>();

template <class T>
bool read_direct_object_into(const value& input, T& out, std::size_t depth,
                             error& problem) {
  if (!input.is_object()) {
    set_reflection_error(problem, error_code::type_mismatch,
                         "expected object");
    return false;
  }
  if (depth >= reflection_max_depth) {
    set_reflection_error(problem, error_code::max_depth,
                         "maximum nesting depth exceeded");
    return false;
  }
  static_assert(
      inheritance_names_unique<bare_t<T>>(),
      "reflect.engine.reflection: duplicate serialized field name across "
      "inherited and own reflected fields; every field name must be unique "
      "across the base hierarchy and the derived type");
  const auto& descriptors = reflect_fields(out);
  using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
  constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
  const field_metadata& meta = metadata_for(descriptors);
  if (depth >= reflection_slot_threshold) {
    return read_object_fields_slim<T>(
        input, out, descriptors, meta, depth, problem,
        std::make_index_sequence<field_count>{});
  }
  return read_object_fields_in_order_into<T>(
      input, out, descriptors, meta, depth, problem,
      std::make_index_sequence<field_count>{});
}

template <class T>
result<T> read_object_fields_legacy(const value& input, std::size_t depth) {
  T out{};
  const auto& descriptors = reflect_fields(out);
  error current;
  bool ok = true;
  [[maybe_unused]] std::vector<std::string_view> seen_names;
  std::apply(
      [&](const auto&... descriptor) {
        auto convert_field = [&](const auto& item) {
          if (!ok) {
            return;
          }
          using member_type =
              std::remove_cvref_t<decltype(out.*(item.member))>;
          static_assert(reflection_supported_v<member_type>,
                        unsupported_field_message<T, member_type>());
          if constexpr (field_names_need_runtime_check_v<T>) {
            for (const std::string_view existing : seen_names) {
              if (existing == item.name) {
                set_reflection_field_error(
                    current, error_code::duplicate_key, item.name);
                ok = false;
                return;
              }
            }
            seen_names.push_back(item.name);
          }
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
          result<member_type> parsed = read_node<member_type>(*found, depth + 1);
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

using inherited_member_reader =
    bool (*)(const value&, void*, std::size_t, error&);

struct inherited_field_slot {
  std::string_view name;
  void* destination = nullptr;
  inherited_member_reader reader = nullptr;
  bool optional = false;
};

template <class Member>
bool read_inherited_member(const value& input, void* destination,
                           std::size_t depth, error& problem) {
  using member_type = std::remove_cvref_t<Member>;
  member_type& member = *static_cast<member_type*>(destination);
  if constexpr (is_reflected_scalar_v<member_type>) {
    return read_scalar_value(input, member, problem);
  } else {
    result<member_type> parsed = read_node<member_type>(input, depth + 1);
    if (!parsed) {
      problem = std::move(parsed.error());
      return false;
    }
    member = std::move(*parsed);
    return true;
  }
}

template <std::size_t Count>
struct inherited_field_metadata {
  static constexpr std::size_t hash_table_size = [] {
    std::size_t capacity = 1;
    while (capacity < Count * 2U) {
      capacity <<= 1U;
    }
    return capacity;
  }();
  static constexpr std::uint32_t no_field = 0xFFFFFFFFU;
  std::array<std::int32_t, 256> unique_first{};
  std::int32_t first_empty = -1;
  std::array<std::uint64_t, Count> name_shapes{};
  std::array<std::uint32_t, Count> name_offsets{};
  std::array<std::uint32_t, Count> name_lengths{};
  std::string names_bytes;
  std::array<std::uint32_t, hash_table_size> hash_slots{};
  bool has_collisions = false;
  bool usable = false;
};

template <std::size_t Count>
inherited_field_metadata<Count> build_inherited_field_metadata(
    const std::array<inherited_field_slot, Count>& slots) {
  inherited_field_metadata<Count> meta;
  meta.unique_first.fill(-1);
  meta.hash_slots.fill(inherited_field_metadata<Count>::no_field);
  meta.usable = Count < inherited_field_metadata<Count>::no_field;
  if constexpr (Count < inherited_field_metadata<Count>::no_field) {
    for (std::size_t i = 0; i < Count; ++i) {
      const std::string_view name = slots[i].name;
      meta.name_shapes[i] = field_name_shape(name);
      if (name.empty()) {
        if (meta.first_empty < 0) {
          meta.first_empty = static_cast<std::int32_t>(i);
        }
        continue;
      }
      const unsigned char first = static_cast<unsigned char>(name.front());
      const std::int32_t slot = meta.unique_first[first];
      if (slot == -1) {
        meta.unique_first[first] = static_cast<std::int32_t>(i);
      } else if (slot >= 0) {
        meta.unique_first[first] = -2;
        meta.has_collisions = true;
      }
    }
    if (meta.has_collisions) {
      const std::size_t mask =
          inherited_field_metadata<Count>::hash_table_size - 1U;
      std::size_t total_bytes = 0;
      for (const inherited_field_slot& item : slots) {
        total_bytes += item.name.size();
      }
      meta.names_bytes.reserve(total_bytes);
      for (std::size_t i = 0; i < Count; ++i) {
        const std::string_view name = slots[i].name;
        meta.name_offsets[i] =
            static_cast<std::uint32_t>(meta.names_bytes.size());
        meta.name_lengths[i] = static_cast<std::uint32_t>(name.size());
        if (!name.empty()) {
          meta.names_bytes.append(name.data(), name.size());
        }
        std::size_t slot =
            static_cast<std::size_t>(field_name_hash(name)) & mask;
        while (meta.hash_slots[slot] !=
               inherited_field_metadata<Count>::no_field) {
          slot = (slot + 1U) & mask;
        }
        meta.hash_slots[slot] = static_cast<std::uint32_t>(i);
      }
    }
  }
  return meta;
}

template <class T, std::size_t Count>
const inherited_field_metadata<Count>& inherited_metadata_for(
    const std::array<inherited_field_slot, Count>& slots) {
  static const inherited_field_metadata<Count> meta =
      build_inherited_field_metadata<Count>(slots);
  return meta;
}

template <std::size_t Count>
inline bool inherited_names_match_metadata(
    const inherited_field_metadata<Count>& meta,
    const std::array<inherited_field_slot, Count>& slots) noexcept {
  if (!meta.usable) {
    return false;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    if (field_name_shape(slots[i].name) != meta.name_shapes[i]) {
      return false;
    }
  }
  if (!meta.has_collisions) {
    return true;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    const std::uint32_t length = meta.name_lengths[i];
    if (slots[i].name.size() != length) {
      return false;
    }
    if (length != 0 &&
        !bytes_equal(slots[i].name.data(),
                     meta.names_bytes.data() + meta.name_offsets[i], length)) {
      return false;
    }
  }
  return true;
}

inline constexpr std::size_t inherited_no_field =
    static_cast<std::size_t>(-1);

template <std::size_t Count>
inline std::size_t lookup_inherited_field(
    const inherited_field_metadata<Count>& meta,
    const std::array<inherited_field_slot, Count>& slots, bool names_match,
    std::string_view key) noexcept {
  if constexpr (Count == 0) {
    static_cast<void>(meta);
    static_cast<void>(slots);
    static_cast<void>(names_match);
    static_cast<void>(key);
    return inherited_no_field;
  } else {
    if (key.empty()) {
      if (names_match && meta.first_empty >= 0 &&
          static_cast<std::size_t>(meta.first_empty) < Count) {
        return static_cast<std::size_t>(meta.first_empty);
      }
      for (std::size_t i = 0; i < Count; ++i) {
        if (slots[i].name.empty()) {
          return i;
        }
      }
      return inherited_no_field;
    }
    if (names_match) {
      const std::int32_t hint =
          meta.unique_first[static_cast<unsigned char>(key.front())];
      if (hint != -2) {
        if (hint < 0 || static_cast<std::size_t>(hint) >= Count) {
          return inherited_no_field;
        }
        const std::size_t index = static_cast<std::size_t>(hint);
        const std::string_view name = slots[index].name;
        if (name.size() == key.size() && !name.empty() &&
            name.front() == key.front() &&
            bytes_equal(name.data(), key.data(), key.size())) {
          return index;
        }
        return inherited_no_field;
      }
      if (meta.has_collisions) {
        const std::size_t mask =
            inherited_field_metadata<Count>::hash_table_size - 1U;
        std::size_t slot =
            static_cast<std::size_t>(field_name_hash(key)) & mask;
        for (;;) {
          const std::uint32_t index = meta.hash_slots[slot];
          if (index == inherited_field_metadata<Count>::no_field) {
            return inherited_no_field;
          }
          if (static_cast<std::size_t>(index) < Count) {
            const std::string_view name = slots[index].name;
            if (name.size() == key.size() && !name.empty() &&
                name.front() == key.front() &&
                bytes_equal(name.data(), key.data(), key.size())) {
              return static_cast<std::size_t>(index);
            }
          }
          slot = (slot + 1U) & mask;
        }
      }
    }
    for (std::size_t i = 0; i < Count; ++i) {
      const std::string_view name = slots[i].name;
      if (name.size() == key.size() && !name.empty() &&
          name.front() == key.front() &&
          bytes_equal(name.data(), key.data(), key.size())) {
        return i;
      }
    }
    return inherited_no_field;
  }
}

template <class T, std::size_t Count>
struct inherited_object_state {
  T out{};
  std::array<inherited_field_slot, Count> slots{};
  std::array<std::size_t, Count> member_indices{};
  value_access::container view{};
  error problem;
  std::size_t index = 0;
};

template <class T, std::size_t Count>
void collect_inherited_slots(
    T& out, std::array<inherited_field_slot, Count>& slots) {
  std::size_t slot_count = 0;
  (void)for_each_field_while(
      out, [&](std::string_view name, auto& member) -> bool {
        using member_type = std::remove_cvref_t<decltype(member)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare_t<T>, member_type>());
        inherited_field_slot& slot = slots[slot_count];
        ++slot_count;
        slot.name = name;
        slot.destination = static_cast<void*>(std::addressof(member));
        slot.reader = &read_inherited_member<member_type>;
        slot.optional = is_optional_v<member_type>;
        return true;
      });
}

template <class T, std::size_t Count>
void map_inherited_members(
    const value& input,
    const std::array<inherited_field_slot, Count>& slots,
    std::array<std::size_t, Count>& member_indices,
    value_access::container& view) {
  member_indices.fill(inherited_no_field);
  if constexpr (Count > 0) {
    const std::size_t member_count = input.size();
    if (member_count > 0) {
      const inherited_field_metadata<Count>& meta =
          inherited_metadata_for<bare_t<T>, Count>(slots);
      const bool names_match = inherited_names_match_metadata(meta, slots);
      view = value_access::object_children(input);
      for (std::size_t member_index = 0; member_index < member_count;
           ++member_index) {
        const std::string_view key =
            value_access::object_key(view, member_index);
        const std::size_t found =
            lookup_inherited_field(meta, slots, names_match, key);
        if (found != inherited_no_field &&
            member_indices[found] == inherited_no_field) {
          member_indices[found] = member_index;
        }
      }
    }
  }
}

inline bool has_earlier_inherited_name(
    const inherited_field_slot* slots, std::size_t index) noexcept {
  for (std::size_t previous = 0; previous < index; ++previous) {
    if (slots[previous].name == slots[index].name) {
      return true;
    }
  }
  return false;
}

template <class T>
result<T> read_inherited_object(const value& input, std::size_t depth) {
  if (!input.is_object()) {
    return failure(error_code::type_mismatch, "expected object");
  }
  if (depth >= reflection_max_depth) {
    return reflection_depth_failure();
  }
  using bare = bare_t<T>;
  constexpr std::size_t field_count = inherited_layout_counts_v<bare>.fields;
  std::unique_ptr<inherited_object_state<T, field_count>> state =
      std::make_unique<inherited_object_state<T, field_count>>();
  collect_inherited_slots<T>(state->out, state->slots);
  map_inherited_members<T>(
      input, state->slots, state->member_indices, state->view);
  for (; state->index < field_count; ++state->index) {
    const inherited_field_slot& slot = state->slots[state->index];
    if constexpr (field_names_need_runtime_check_v<bare>) {
      if (has_earlier_inherited_name(state->slots.data(), state->index)) {
        set_reflection_field_error(
            state->problem, error_code::duplicate_key, slot.name);
        return std::unexpected<error>{std::move(state->problem)};
      }
    }
    const std::size_t member_index = state->member_indices[state->index];
    if (member_index == inherited_no_field) {
      if (!slot.optional) {
        set_reflection_field_error(
            state->problem, error_code::missing_field, slot.name);
        return std::unexpected<error>{std::move(state->problem)};
      }
      continue;
    }
    const value member = value_access::object_child(state->view, member_index);
    if (!slot.reader(member, slot.destination, depth, state->problem)) {
      wrap_reflected_field_error(state->problem, slot.name);
      return std::unexpected<error>{std::move(state->problem)};
    }
  }
  return std::move(state->out);
}

template <class T>
result<T> read_node(const value& input, std::size_t depth) {
  using bare = bare_t<T>;
  if constexpr (is_reflected_scalar_v<bare>) {
    T out{};
    error problem;
    if (!read_scalar_value(input, out, problem)) {
      return std::unexpected<error>{std::move(problem)};
    }
    return out;
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (input.is_null()) {
      return T{std::nullopt};
    }
    result<inner_type> inner = read_node<inner_type>(input, depth);
    if (!inner) {
      return std::unexpected<error>{std::move(inner.error())};
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (!input.is_array()) {
      return failure(error_code::type_mismatch, "expected array");
    }
    if (depth >= reflection_max_depth) {
      return reflection_depth_failure();
    }
    T out{};
    const std::size_t count = input.size();
    out.reserve(count);
    if constexpr (direct_readable_object_v<element_type> &&
                  std::is_default_constructible_v<element_type>) {
      for (std::size_t index = 0; index < count; ++index) {
        out.emplace_back();
        error problem;
        if (!read_direct_object_into<element_type>(
                input[index], out.back(), depth + 1, problem)) {
          problem.path = "/" + std::to_string(index) + problem.path;
          return std::unexpected<error>{std::move(problem)};
        }
      }
      return out;
    }
    for (std::size_t index = 0; index < count; ++index) {
      result<element_type> element =
          read_node<element_type>(input[index], depth + 1);
      if (!element) {
        error problem = std::move(element.error());
        problem.path = "/" + std::to_string(index) + problem.path;
        return std::unexpected<error>{std::move(problem)};
      }
      out.push_back(std::move(*element));
    }
    return out;
  } else if constexpr (is_fixed_sequence_v<bare>) {
    if (!input.is_array()) {
      return failure(error_code::type_mismatch, "expected array");
    }
    if (depth >= reflection_max_depth) {
      return reflection_depth_failure();
    }
    constexpr std::size_t expected_size = std::tuple_size_v<bare>;
    if (input.size() != expected_size) {
      return failure(error_code::type_mismatch,
                     "array size mismatch: expected " +
                         std::to_string(expected_size));
    }
    T out{};
    bool ok = true;
    error problem;
    for_each_index<expected_size>([&](auto constant) {
      constexpr std::size_t Index = decltype(constant)::value;
      if (!ok) {
        return;
      }
      using element_type = std::tuple_element_t<Index, bare>;
      result<element_type> parsed =
          read_node<element_type>(input[Index], depth + 1);
      if (!parsed) {
        problem = std::move(parsed.error());
        problem.path = "/" + std::to_string(Index) + problem.path;
        ok = false;
        return;
      }
      std::get<Index>(out) = std::move(*parsed);
    });
    if (!ok) {
      return std::unexpected<error>{std::move(problem)};
    }
    return out;
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    using mapped_type = typename map_traits<bare>::mapped_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return failure(error_code::type_mismatch,
                     "map key type is not supported by reflection");
    } else {
      if (!input.is_object()) {
        return failure(error_code::type_mismatch, "expected object");
      }
      if (depth >= reflection_max_depth) {
        return reflection_depth_failure();
      }
      T out{};
      const std::size_t count = input.size();
      const value_access::container view =
          value_access::object_children(input);
      for (std::size_t index = 0; index < count; ++index) {
        const std::string_view key_text =
            value_access::object_key(view, index);
        const value member = value_access::object_child(view, index);
        result<mapped_type> parsed =
            read_node<mapped_type>(member, depth + 1);
        if (!parsed) {
          error problem = std::move(parsed.error());
          std::string message = "field '";
          message.append(key_text.data(), key_text.size());
          message += "': ";
          message += problem.message;
          problem.message = std::move(message);
          problem.path =
              "/" + escape_token(key_text) + problem.path;
          return std::unexpected<error>{std::move(problem)};
        }
        out.insert_or_assign(key_type{key_text}, std::move(*parsed));
      }
      return out;
    }
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (has_enum_table<bare>) {
      if (!input.is_string()) {
        return failure(error_code::type_mismatch, "expected enum name");
      }
      const std::string_view text = input.as_string();
      const auto& entries = enum_table<bare>();
      bool found = false;
      bare result_value{};
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.name == text
                  ? (result_value = entry.value, found = true)
                  : false),
             ...);
          },
          entries);
      if (!found) {
        return failure(error_code::type_mismatch,
                       "unknown enum value '" + std::string{text} + "'");
      }
      return result_value;
    } else {
      using underlying = std::underlying_type_t<bare>;
      result<underlying> parsed = read_node<underlying>(input, depth);
      if (!parsed) {
        return std::unexpected<error>{std::move(parsed.error())};
      }
      return static_cast<bare>(*parsed);
    }
  } else if constexpr (has_bases<bare>) {
    return read_inherited_object<T>(input, depth);
  } else if constexpr (reflectable<bare>) {
    if (!input.is_object()) {
      return failure(error_code::type_mismatch, "expected object");
    }
    if (depth >= reflection_max_depth) {
      return reflection_depth_failure();
    }
    T out{};
    static_assert(
        inheritance_names_unique<bare>(),
        "reflect.engine.reflection: duplicate serialized field name across "
        "inherited and own reflected fields; every field name must be unique "
        "across the base hierarchy and the derived type");
    const auto& descriptors = reflect_fields(out);
    using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
    constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
    if constexpr (field_count <= 64) {
      const field_metadata& meta = metadata_for(descriptors);
      if (depth >= reflection_slot_threshold) {
        error problem;
        if (!read_object_fields_slim<T>(
                input, out, descriptors, meta, depth, problem,
                std::make_index_sequence<field_count>{})) {
          return std::unexpected<error>{std::move(problem)};
        }
        return out;
      }
      return read_object_fields_in_order<T>(
          input, out, descriptors, meta, depth,
          std::make_index_sequence<field_count>{});
    }
    return read_object_fields_legacy<T>(input, depth);
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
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

// Fallible counterpart to to_document. Returns the same document on success
// and reports unlisted reflect_enum values and container nesting beyond
// reflection_max_depth as error values (type_mismatch / max_depth) with the
// same field/index path prefixes used by from_document/from_value. Allocation
// failures can still propagate as std::bad_alloc.
template <class T>
result<document> try_to_document(const T& input) {
  error problem;
  if (!detail::validate_serializable_node(input, 0, problem)) {
    return std::unexpected<error>{std::move(problem)};
  }
  return to_document(input);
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
