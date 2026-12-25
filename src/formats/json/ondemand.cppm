module;

#include <atomic>
#include <bit>
#include <charconv>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <expected>
#include <new>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.json.ondemand;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.scanner;
import reflect.simd;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.runtime;
#endif

export namespace reflect::json::ondemand {

class document;
class value;
class array_view;
class object_view;
class raw_json_string;
class object_lookup;

// Exact classification of a numeric token for the new typed integer APIs.
// Legacy kind()/is_int64()/is_double() keep their historical behavior, where
// integers outside int64 are reported as floating. number_type() instead
// reports the integer range so callers can discover uint64 values:
//   signed_integer   - integer lexeme in [-2^63, 2^63 - 1]
//   unsigned_integer - integer lexeme in [2^63, 2^64 - 1]
//   floating_point   - lexeme with fraction/exponent, or integer outside
//                      both 64-bit ranges (converted through double)
enum class number_type : std::uint8_t {
  signed_integer,
  unsigned_integer,
  floating_point,
};

namespace detail {
template <class T>
engine::result<T> read_ondemand(const value& input);
template <class T>
engine::result<T> read_token(const document* doc, std::uint32_t token_index);
struct value_access;
inline engine::result<value> resolve_pointer(const value& root,
                                             std::string_view pointer);
}

namespace detail {

// Local always-inline wrappers: scanner::token's helper methods live in an
// imported module and are not inlined by GCC without LTO, so hot tape loops
// inspect the token kind directly instead.
[[gnu::always_inline]] inline bool token_is_container(
    const scanner::token& item) noexcept {
  return item.kind == scanner::token_kind::array ||
         item.kind == scanner::token_kind::object;
}

[[gnu::always_inline]] inline bool token_is_string(
    const scanner::token& item) noexcept {
  return item.kind == scanner::token_kind::string ||
         item.kind == scanner::token_kind::string_escaped;
}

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
inline constexpr bool is_fast_scalar_v =
    std::is_same_v<T, bool> || std::is_integral_v<T> ||
    std::is_floating_point_v<T> || std::is_same_v<T, std::string> ||
    std::is_same_v<T, std::string_view>;

template <class T>
struct map_traits : std::false_type {};

template <class Key, class Mapped, class Compare, class Allocator>
struct map_traits<std::map<Key, Mapped, Compare, Allocator>> : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
};

template <class Key, class Mapped, class Hash, class Equal, class Allocator>
struct map_traits<std::unordered_map<Key, Mapped, Hash, Equal, Allocator>>
    : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
};

template <class T>
inline constexpr bool is_map_v = map_traits<T>::value;

template <class T>
inline constexpr bool is_string_key_v =
    std::is_same_v<bare_t<T>, std::string> ||
    std::is_same_v<bare_t<T>, std::string_view>;

template <class E>
concept has_enum_table = std::is_enum_v<E> && requires(const E& value_ref) {
  reflect_enum(value_ref);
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
concept reflectable = requires(const T& value_ref) { reflect_fields(value_ref); };

template <class T>
concept has_bases = requires(const T& value_ref) { reflect_bases(value_ref); };

template <class Pointer>
struct member_value {};

template <class M, class C>
struct member_value<M C::*> {
  using type = M;
};

// Typed support mirrors reflect.engine.reflection, including inherited and
// diamond base traversal, so both DOM and on-demand paths accept the same
// type set.
template <class T>
consteval bool reflection_supported() {
  return engine::detail::reflection_supported<T>();
}

template <class T>
consteval std::string_view unsupported_type_message() {
  return __PRETTY_FUNCTION__;
}

template <class Parent, class Member>
consteval std::string_view unsupported_field_message() {
  return __PRETTY_FUNCTION__;
}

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

[[nodiscard]] inline std::unexpected<engine::error> failure(
    std::size_t offset, engine::error_code code, std::string message,
    std::string path = {}) {
  return std::unexpected<engine::error>{
      engine::error{offset, std::move(message), code, 0, 0, std::move(path)}};
}

inline std::string escape_pointer_token(std::string_view token) {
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

inline bool decode_pointer_segment(std::string_view raw, std::string& out) {
  out.clear();
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '~') {
      out.push_back(raw[i]);
      continue;
    }
    if (i + 1 >= raw.size()) {
      return false;
    }
    const char code = raw[++i];
    if (code == '0') {
      out.push_back('~');
    } else if (code == '1') {
      out.push_back('/');
    } else {
      return false;
    }
  }
  return true;
}

inline bool pointer_escapes_valid(std::string_view pointer) noexcept {
  for (std::size_t i = 0; i < pointer.size(); ++i) {
    if (pointer[i] != '~') {
      continue;
    }
    if (i + 1 >= pointer.size() ||
        (pointer[i + 1] != '0' && pointer[i + 1] != '1')) {
      return false;
    }
    ++i;
  }
  return true;
}

inline bool parse_pointer_index(std::string_view segment,
                                std::size_t& out) noexcept {
  if (segment.empty() || (segment.size() > 1 && segment.front() == '0')) {
    return false;
  }
  std::size_t value = 0;
  for (const char c : segment) {
    if (c < '0' || c > '9') {
      return false;
    }
    const std::size_t digit = static_cast<std::size_t>(c - '0');
    if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
  }
  out = value;
  return true;
}

inline bool has_fraction_or_exponent(std::string_view lexeme) noexcept {
  for (const char c : lexeme) {
    if (c == '.' || c == 'e' || c == 'E') {
      return true;
    }
  }
  return false;
}

// Short decimal integer parse for validated number tokens. Handles the full
// signed 64-bit range with an inline digit loop so hot on-demand reads do not
// cross the module boundary for the SIMD digit core.
[[gnu::always_inline]] inline bool parse_i64_ascii_short(
    const char* data, std::size_t size, std::int64_t& out) noexcept {
  if (size == 0) {
    return false;
  }
  std::size_t index = 0;
  bool negative = false;
  if (data[0] == '-') {
    negative = true;
    index = 1;
    if (size == 1) {
      return false;
    }
  }
  const std::size_t digits = size - index;
  if (digits > 19) {
    return false;
  }
  if (digits <= 4) {
    std::uint32_t value = 0;
    for (std::size_t i = index; i < size; ++i) {
      const unsigned int digit = static_cast<unsigned int>(
          static_cast<unsigned char>(data[i] - '0'));
      if (digit > 9U) {
        return false;
      }
      value = value * 10U + digit;
    }
    out = negative ? -static_cast<std::int64_t>(value)
                   : static_cast<std::int64_t>(value);
    return true;
  }
  std::uint64_t value = 0;
  if (digits <= 18) {
    for (std::size_t i = index; i < size; ++i) {
      const unsigned char digit =
          static_cast<unsigned char>(data[i] - '0');
      if (digit > 9U) {
        return false;
      }
      value = value * 10U + digit;
    }
  } else {
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    const std::uint64_t limit = negative ? negative_limit : positive_limit;
    for (std::size_t i = index; i < size; ++i) {
      const unsigned char digit =
          static_cast<unsigned char>(data[i] - '0');
      if (digit > 9U) {
        return false;
      }
      if (value > (limit - digit) / 10U) {
        return false;
      }
      value = value * 10U + digit;
    }
  }
  if (negative) {
    if (value == static_cast<std::uint64_t>(
                     std::numeric_limits<std::int64_t>::max()) +
                     1ULL) {
      out = std::numeric_limits<std::int64_t>::min();
    } else {
      out = -static_cast<std::int64_t>(value);
    }
  } else {
    out = static_cast<std::int64_t>(value);
  }
  return true;
}

inline bool parse_u64_lexeme(std::string_view lexeme,
                             std::uint64_t& out) noexcept {
  if (lexeme.empty() || lexeme.size() > 20) {
    return false;
  }
  std::uint64_t value = 0;
  const bool check_overflow = lexeme.size() > 19;
  for (const char c : lexeme) {
    if (c < '0' || c > '9') {
      return false;
    }
    const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
    if (check_overflow &&
        value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
  }
  out = value;
  return true;
}

inline std::optional<number_type> classify_number_lexeme(
    std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return std::nullopt;
  }
  std::int64_t signed_value = 0;
  if (parse_i64_ascii_short(lexeme.data(), lexeme.size(), signed_value)) {
    return number_type::signed_integer;
  }
  if (has_fraction_or_exponent(lexeme)) {
    return number_type::floating_point;
  }
  if (lexeme.front() == '-') {
    return number_type::floating_point;
  }
  std::uint64_t unsigned_value = 0;
  if (parse_u64_lexeme(lexeme, unsigned_value)) {
    return number_type::unsigned_integer;
  }
  return number_type::floating_point;
}

// Short byte equality used for interning-free desktop field names. Avoids a
// libc memcmp call for the common 1..16 byte key case with exact or
// overlapping loads.
[[gnu::always_inline]] inline bool bytes_equal(const char* left,
                                               const char* right,
                                               std::size_t size) noexcept {
  if (size == 8) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    return a == b;
  }
  if (size <= 8) {
    if (size >= 4) {
      std::uint32_t a = 0;
      std::uint32_t b = 0;
      std::memcpy(&a, left, 4);
      std::memcpy(&b, right, 4);
      if (a != b) {
        return false;
      }
      if (size == 4) {
        return true;
      }
      std::memcpy(&a, left + size - 4, 4);
      std::memcpy(&b, right + size - 4, 4);
      return a == b;
    }
    if (size >= 2) {
      std::uint16_t a = 0;
      std::uint16_t b = 0;
      std::memcpy(&a, left, 2);
      std::memcpy(&b, right, 2);
      if (a != b) {
        return false;
      }
      if (size == 2) {
        return true;
      }
      return left[2] == right[2];
    }
    if (size == 1) {
      return left[0] == right[0];
    }
    return true;
  }
  if (size <= 16) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + size - 8, 8);
    std::memcpy(&b, right + size - 8, 8);
    return a == b;
  }
  return std::memcmp(left, right, size) == 0;
}

// Compile-time-sized key comparison for the common literal member lookup.
template <std::size_t Size>
[[gnu::always_inline]] inline bool bytes_equal_fixed(const char* left,
                                                     const char* right) noexcept {
  if constexpr (Size == 0) {
    return true;
  } else if constexpr (Size == 1) {
    return left[0] == right[0];
  } else if constexpr (Size == 2) {
    std::uint16_t a = 0;
    std::uint16_t b = 0;
    std::memcpy(&a, left, 2);
    std::memcpy(&b, right, 2);
    return a == b;
  } else if constexpr (Size == 3) {
    std::uint16_t a = 0;
    std::uint16_t b = 0;
    std::memcpy(&a, left, 2);
    std::memcpy(&b, right, 2);
    return a == b && left[2] == right[2];
  } else if constexpr (Size == 4) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, left, 4);
    std::memcpy(&b, right, 4);
    return a == b;
  } else if constexpr (Size == 8) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    return a == b;
  } else if constexpr (Size < 8) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, left, 4);
    std::memcpy(&b, right, 4);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + Size - 4, 4);
    std::memcpy(&b, right + Size - 4, 4);
    return a == b;
  } else if constexpr (Size <= 16) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + Size - 8, 8);
    std::memcpy(&b, right + Size - 8, 8);
    return a == b;
  } else {
    return std::memcmp(left, right, Size) == 0;
  }
}

// Loads a compile-time-sized key once so literal comparisons in object scans
// compare against register values instead of re-reading the key on every
// member. Sizes above 16 keep using bytes_equal_fixed/memcmp directly.
template <std::size_t Size>
struct fixed_key_words {
  std::uint64_t first = 0;
  std::uint64_t second = 0;
};

template <std::size_t Size>
[[gnu::always_inline]] inline fixed_key_words<Size> load_fixed_key(
    const char* data) noexcept {
  fixed_key_words<Size> out;
  if constexpr (Size == 1) {
    out.first = static_cast<unsigned char>(data[0]);
  } else if constexpr (Size == 2) {
    std::uint16_t value = 0;
    std::memcpy(&value, data, 2);
    out.first = value;
  } else if constexpr (Size == 3) {
    std::uint16_t value = 0;
    std::memcpy(&value, data, 2);
    out.first = static_cast<std::uint64_t>(value) |
                (static_cast<std::uint64_t>(
                     static_cast<unsigned char>(data[2]))
                 << 16U);
  } else if constexpr (Size == 4) {
    std::uint32_t value = 0;
    std::memcpy(&value, data, 4);
    out.first = value;
  } else if constexpr (Size == 8) {
    std::uint64_t value = 0;
    std::memcpy(&value, data, 8);
    out.first = value;
  } else if constexpr (Size > 4 && Size < 8) {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
    std::memcpy(&low, data, 4);
    std::memcpy(&high, data + Size - 4, 4);
    out.first = (static_cast<std::uint64_t>(high) << 32U) | low;
  } else if constexpr (Size > 8 && Size <= 16) {
    std::memcpy(&out.first, data, 8);
    std::memcpy(&out.second, data + Size - 8, 8);
  }
  return out;
}

// Deterministic key hash for the on-demand object lookup cache. Reads only
// the exact key bytes (never past the end) so caller-owned string_views and
// unpadded input slices are both safe. Equal byte strings always hash equal.
[[gnu::always_inline]] inline std::uint32_t hash_key_bytes(
    const char* data, std::size_t size) noexcept {
  constexpr std::uint64_t mix_constant = 0xbf58476d1ce4e5b9ULL;
  if (size <= 8) {
    std::uint64_t word = 0;
    if (size >= 4) {
      std::uint32_t low = 0;
      std::uint32_t high = 0;
      std::memcpy(&low, data, 4);
      std::memcpy(&high, data + size - 4, 4);
      word = (static_cast<std::uint64_t>(high) << 32) | low;
    } else {
      for (std::size_t index = 0; index < size; ++index) {
        word |= static_cast<std::uint64_t>(
                    static_cast<unsigned char>(data[index]))
                << (8U * index);
      }
    }
    word ^= (static_cast<std::uint64_t>(size) << 56) ^
            (static_cast<std::uint64_t>(size) << 40);
    word ^= word >> 23;
    word *= mix_constant;
    word ^= word >> 29;
    return static_cast<std::uint32_t>((word >> 32) ^ word);
  }
  std::uint64_t hash = 0x9e3779b97f4a7c15ULL ^
                       static_cast<std::uint64_t>(size);
  std::size_t offset = 0;
  while (offset + 8 <= size) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + offset, 8);
    hash ^= word;
    hash ^= hash >> 23;
    hash *= mix_constant;
    hash ^= hash >> 29;
    offset += 8;
  }
  if (offset < size) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + size - 8, 8);
    hash ^= word;
    hash ^= hash >> 23;
    hash *= mix_constant;
    hash ^= hash >> 29;
  }
  return static_cast<std::uint32_t>((hash >> 32) ^ hash);
}

// Cached per-type field lookup metadata. Built once per descriptor tuple on
// first typed extraction, then reused by both the direct reader and the tape
// reader. Structs with up to 64 fields get a direct first-character
// dispatch; collisions fall back to a linear scan with identical
// first-match semantics.
struct field_metadata {
  static constexpr std::uint8_t no_field = 0xFF;
  // Dispatch hint only. Descriptor names are intentionally not cached: a
  // reflect_fields hook may return descriptors whose string_views refer to
  // caller-owned runtime storage that changes between calls. We cache each
  // name's (length, first byte) shape and verify the live shape snapshot per
  // object; lookup_field also verifies the live candidate bytes and falls back
  // to a full linear scan whenever the live shape or candidate differs.
  std::array<std::int8_t, 256> unique_first{};
  std::array<std::uint64_t, 64> name_shapes{};
  std::size_t count = 0;
};

inline std::uint64_t field_name_shape(std::string_view name) noexcept {
  const std::uint64_t first =
      name.empty() ? 0ULL
                   : static_cast<std::uint64_t>(
                         static_cast<unsigned char>(name.front()));
  return (static_cast<std::uint64_t>(name.size()) << 8U) | first;
}

template <class Tuple, std::size_t... Index>
field_metadata build_field_metadata(const Tuple& descriptors,
                                    std::index_sequence<Index...>) {
  field_metadata meta;
  meta.unique_first.fill(-1);
  meta.count = sizeof...(Index);
  const std::array<std::string_view, sizeof...(Index)> names{
      std::get<Index>(descriptors).name...};
  for (std::size_t i = 0; i < meta.count; ++i) {
    meta.name_shapes[i] = field_name_shape(names[i]);
    if (names[i].empty()) {
      continue;
    }
    const unsigned char first =
        static_cast<unsigned char>(names[i].front());
    const std::int8_t slot = meta.unique_first[first];
    if (slot == -1) {
      meta.unique_first[first] = static_cast<std::int8_t>(i);
    } else if (slot >= 0) {
      meta.unique_first[first] = -2;
    }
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
  if (meta.count != Count) {
    return false;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    if (field_name_shape(names[i]) != meta.name_shapes[i]) {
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
      for (std::size_t i = 0; i < Count; ++i) {
        if (names[i].empty()) {
          return static_cast<std::uint8_t>(i);
        }
      }
      return field_metadata::no_field;
    }
    const std::int8_t hint =
        meta.unique_first[static_cast<unsigned char>(key.front())];
    if (names_match && hint != -2) {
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

template <class Function, std::size_t... Index>
bool dispatch_field_index(std::size_t index, Function&& function,
                          std::index_sequence<Index...>) {
  return ((index == Index
               ? (function(std::integral_constant<std::size_t, Index>{}),
                  true)
               : false) ||
          ...);
}

inline bool decimal_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

enum class out_of_range_magnitude : std::uint8_t {
  zero,
  overflow,
  underflow,
};

inline out_of_range_magnitude classify_out_of_range(
    std::string_view lexeme) noexcept {
  const std::size_t size = lexeme.size();
  std::size_t i = 0;
  if (i < size && lexeme[i] == '-') {
    ++i;
  }
  std::size_t integer_digits = 0;
  std::size_t first_significant = static_cast<std::size_t>(-1);
  std::size_t digit_position = 0;
  while (i < size && decimal_digit(lexeme[i])) {
    if (first_significant == static_cast<std::size_t>(-1) &&
        lexeme[i] != '0') {
      first_significant = digit_position;
    }
    ++digit_position;
    ++integer_digits;
    ++i;
  }
  if (i < size && lexeme[i] == '.') {
    ++i;
    while (i < size && decimal_digit(lexeme[i])) {
      if (first_significant == static_cast<std::size_t>(-1) &&
          lexeme[i] != '0') {
        first_significant = digit_position;
      }
      ++digit_position;
      ++i;
    }
  }
  if (first_significant == static_cast<std::size_t>(-1)) {
    return out_of_range_magnitude::zero;
  }
  std::int64_t exponent = 0;
  if (i < size && (lexeme[i] == 'e' || lexeme[i] == 'E')) {
    ++i;
    bool negative = false;
    if (i < size && (lexeme[i] == '+' || lexeme[i] == '-')) {
      negative = lexeme[i] == '-';
      ++i;
    }
    constexpr std::int64_t cap = 1000000000;
    while (i < size && decimal_digit(lexeme[i])) {
      if (exponent < cap) {
        exponent =
            exponent * 10 + static_cast<std::int64_t>(lexeme[i] - '0');
      }
      ++i;
    }
    if (negative) {
      exponent = -exponent;
    }
  }
  const std::int64_t order =
      static_cast<std::int64_t>(integer_digits) - 1 -
      static_cast<std::int64_t>(first_significant);
  return order + exponent >= 0 ? out_of_range_magnitude::overflow
                               : out_of_range_magnitude::underflow;
}

inline constexpr double decimal_powers_of_ten[] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,
    1e8,  1e9,  1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
    1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
inline constexpr std::uint64_t eisel_lemire_powers_of_five[] = {
    0xeef453d6923bd65aULL, 0x113faa2906a13b3fULL, 0x9558b4661b6565f8ULL, 0x4ac7ca59a424c507ULL,
    0xbaaee17fa23ebf76ULL, 0x5d79bcf00d2df649ULL, 0xe95a99df8ace6f53ULL, 0xf4d82c2c107973dcULL,
    0x91d8a02bb6c10594ULL, 0x79071b9b8a4be869ULL, 0xb64ec836a47146f9ULL, 0x9748e2826cdee284ULL,
    0xe3e27a444d8d98b7ULL, 0xfd1b1b2308169b25ULL, 0x8e6d8c6ab0787f72ULL, 0xfe30f0f5e50e20f7ULL,
    0xb208ef855c969f4fULL, 0xbdbd2d335e51a935ULL, 0xde8b2b66b3bc4723ULL, 0xad2c788035e61382ULL,
    0x8b16fb203055ac76ULL, 0x4c3bcb5021afcc31ULL, 0xaddcb9e83c6b1793ULL, 0xdf4abe242a1bbf3dULL,
    0xd953e8624b85dd78ULL, 0xd71d6dad34a2af0dULL, 0x87d4713d6f33aa6bULL, 0x8672648c40e5ad68ULL,
    0xa9c98d8ccb009506ULL, 0x680efdaf511f18c2ULL, 0xd43bf0effdc0ba48ULL, 0x0212bd1b2566def2ULL,
    0x84a57695fe98746dULL, 0x014bb630f7604b57ULL, 0xa5ced43b7e3e9188ULL, 0x419ea3bd35385e2dULL,
    0xcf42894a5dce35eaULL, 0x52064cac828675b9ULL, 0x818995ce7aa0e1b2ULL, 0x7343efebd1940993ULL,
    0xa1ebfb4219491a1fULL, 0x1014ebe6c5f90bf8ULL, 0xca66fa129f9b60a6ULL, 0xd41a26e077774ef6ULL,
    0xfd00b897478238d0ULL, 0x8920b098955522b4ULL, 0x9e20735e8cb16382ULL, 0x55b46e5f5d5535b0ULL,
    0xc5a890362fddbc62ULL, 0xeb2189f734aa831dULL, 0xf712b443bbd52b7bULL, 0xa5e9ec7501d523e4ULL,
    0x9a6bb0aa55653b2dULL, 0x47b233c92125366eULL, 0xc1069cd4eabe89f8ULL, 0x999ec0bb696e840aULL,
    0xf148440a256e2c76ULL, 0xc00670ea43ca250dULL, 0x96cd2a865764dbcaULL, 0x380406926a5e5728ULL,
    0xbc807527ed3e12bcULL, 0xc605083704f5ecf2ULL, 0xeba09271e88d976bULL, 0xf7864a44c633682eULL,
    0x93445b8731587ea3ULL, 0x7ab3ee6afbe0211dULL, 0xb8157268fdae9e4cULL, 0x5960ea05bad82964ULL,
    0xe61acf033d1a45dfULL, 0x6fb92487298e33bdULL, 0x8fd0c16206306babULL, 0xa5d3b6d479f8e056ULL,
    0xb3c4f1ba87bc8696ULL, 0x8f48a4899877186cULL, 0xe0b62e2929aba83cULL, 0x331acdabfe94de87ULL,
    0x8c71dcd9ba0b4925ULL, 0x9ff0c08b7f1d0b14ULL, 0xaf8e5410288e1b6fULL, 0x07ecf0ae5ee44dd9ULL,
    0xdb71e91432b1a24aULL, 0xc9e82cd9f69d6150ULL, 0x892731ac9faf056eULL, 0xbe311c083a225cd2ULL,
    0xab70fe17c79ac6caULL, 0x6dbd630a48aaf406ULL, 0xd64d3d9db981787dULL, 0x092cbbccdad5b108ULL,
    0x85f0468293f0eb4eULL, 0x25bbf56008c58ea5ULL, 0xa76c582338ed2621ULL, 0xaf2af2b80af6f24eULL,
    0xd1476e2c07286faaULL, 0x1af5af660db4aee1ULL, 0x82cca4db847945caULL, 0x50d98d9fc890ed4dULL,
    0xa37fce126597973cULL, 0xe50ff107bab528a0ULL, 0xcc5fc196fefd7d0cULL, 0x1e53ed49a96272c8ULL,
    0xff77b1fcbebcdc4fULL, 0x25e8e89c13bb0f7aULL, 0x9faacf3df73609b1ULL, 0x77b191618c54e9acULL,
    0xc795830d75038c1dULL, 0xd59df5b9ef6a2417ULL, 0xf97ae3d0d2446f25ULL, 0x4b0573286b44ad1dULL,
    0x9becce62836ac577ULL, 0x4ee367f9430aec32ULL, 0xc2e801fb244576d5ULL, 0x229c41f793cda73fULL,
    0xf3a20279ed56d48aULL, 0x6b43527578c1110fULL, 0x9845418c345644d6ULL, 0x830a13896b78aaa9ULL,
    0xbe5691ef416bd60cULL, 0x23cc986bc656d553ULL, 0xedec366b11c6cb8fULL, 0x2cbfbe86b7ec8aa8ULL,
    0x94b3a202eb1c3f39ULL, 0x7bf7d71432f3d6a9ULL, 0xb9e08a83a5e34f07ULL, 0xdaf5ccd93fb0cc53ULL,
    0xe858ad248f5c22c9ULL, 0xd1b3400f8f9cff68ULL, 0x91376c36d99995beULL, 0x23100809b9c21fa1ULL,
    0xb58547448ffffb2dULL, 0xabd40a0c2832a78aULL, 0xe2e69915b3fff9f9ULL, 0x16c90c8f323f516cULL,
    0x8dd01fad907ffc3bULL, 0xae3da7d97f6792e3ULL, 0xb1442798f49ffb4aULL, 0x99cd11cfdf41779cULL,
    0xdd95317f31c7fa1dULL, 0x40405643d711d583ULL, 0x8a7d3eef7f1cfc52ULL, 0x482835ea666b2572ULL,
    0xad1c8eab5ee43b66ULL, 0xda3243650005eecfULL, 0xd863b256369d4a40ULL, 0x90bed43e40076a82ULL,
    0x873e4f75e2224e68ULL, 0x5a7744a6e804a291ULL, 0xa90de3535aaae202ULL, 0x711515d0a205cb36ULL,
    0xd3515c2831559a83ULL, 0x0d5a5b44ca873e03ULL, 0x8412d9991ed58091ULL, 0xe858790afe9486c2ULL,
    0xa5178fff668ae0b6ULL, 0x626e974dbe39a872ULL, 0xce5d73ff402d98e3ULL, 0xfb0a3d212dc8128fULL,
    0x80fa687f881c7f8eULL, 0x7ce66634bc9d0b99ULL, 0xa139029f6a239f72ULL, 0x1c1fffc1ebc44e80ULL,
    0xc987434744ac874eULL, 0xa327ffb266b56220ULL, 0xfbe9141915d7a922ULL, 0x4bf1ff9f0062baa8ULL,
    0x9d71ac8fada6c9b5ULL, 0x6f773fc3603db4a9ULL, 0xc4ce17b399107c22ULL, 0xcb550fb4384d21d3ULL,
    0xf6019da07f549b2bULL, 0x7e2a53a146606a48ULL, 0x99c102844f94e0fbULL, 0x2eda7444cbfc426dULL,
    0xc0314325637a1939ULL, 0xfa911155fefb5308ULL, 0xf03d93eebc589f88ULL, 0x793555ab7eba27caULL,
    0x96267c7535b763b5ULL, 0x4bc1558b2f3458deULL, 0xbbb01b9283253ca2ULL, 0x9eb1aaedfb016f16ULL,
    0xea9c227723ee8bcbULL, 0x465e15a979c1cadcULL, 0x92a1958a7675175fULL, 0x0bfacd89ec191ec9ULL,
    0xb749faed14125d36ULL, 0xcef980ec671f667bULL, 0xe51c79a85916f484ULL, 0x82b7e12780e7401aULL,
    0x8f31cc0937ae58d2ULL, 0xd1b2ecb8b0908810ULL, 0xb2fe3f0b8599ef07ULL, 0x861fa7e6dcb4aa15ULL,
    0xdfbdcece67006ac9ULL, 0x67a791e093e1d49aULL, 0x8bd6a141006042bdULL, 0xe0c8bb2c5c6d24e0ULL,
    0xaecc49914078536dULL, 0x58fae9f773886e18ULL, 0xda7f5bf590966848ULL, 0xaf39a475506a899eULL,
    0x888f99797a5e012dULL, 0x6d8406c952429603ULL, 0xaab37fd7d8f58178ULL, 0xc8e5087ba6d33b83ULL,
    0xd5605fcdcf32e1d6ULL, 0xfb1e4a9a90880a64ULL, 0x855c3be0a17fcd26ULL, 0x5cf2eea09a55067fULL,
    0xa6b34ad8c9dfc06fULL, 0xf42faa48c0ea481eULL, 0xd0601d8efc57b08bULL, 0xf13b94daf124da26ULL,
    0x823c12795db6ce57ULL, 0x76c53d08d6b70858ULL, 0xa2cb1717b52481edULL, 0x54768c4b0c64ca6eULL,
    0xcb7ddcdda26da268ULL, 0xa9942f5dcf7dfd09ULL, 0xfe5d54150b090b02ULL, 0xd3f93b35435d7c4cULL,
    0x9efa548d26e5a6e1ULL, 0xc47bc5014a1a6dafULL, 0xc6b8e9b0709f109aULL, 0x359ab6419ca1091bULL,
    0xf867241c8cc6d4c0ULL, 0xc30163d203c94b62ULL, 0x9b407691d7fc44f8ULL, 0x79e0de63425dcf1dULL,
    0xc21094364dfb5636ULL, 0x985915fc12f542e4ULL, 0xf294b943e17a2bc4ULL, 0x3e6f5b7b17b2939dULL,
    0x979cf3ca6cec5b5aULL, 0xa705992ceecf9c42ULL, 0xbd8430bd08277231ULL, 0x50c6ff782a838353ULL,
    0xece53cec4a314ebdULL, 0xa4f8bf5635246428ULL, 0x940f4613ae5ed136ULL, 0x871b7795e136be99ULL,
    0xb913179899f68584ULL, 0x28e2557b59846e3fULL, 0xe757dd7ec07426e5ULL, 0x331aeada2fe589cfULL,
    0x9096ea6f3848984fULL, 0x3ff0d2c85def7621ULL, 0xb4bca50b065abe63ULL, 0x0fed077a756b53a9ULL,
    0xe1ebce4dc7f16dfbULL, 0xd3e8495912c62894ULL, 0x8d3360f09cf6e4bdULL, 0x64712dd7abbbd95cULL,
    0xb080392cc4349decULL, 0xbd8d794d96aacfb3ULL, 0xdca04777f541c567ULL, 0xecf0d7a0fc5583a0ULL,
    0x89e42caaf9491b60ULL, 0xf41686c49db57244ULL, 0xac5d37d5b79b6239ULL, 0x311c2875c522ced5ULL,
    0xd77485cb25823ac7ULL, 0x7d633293366b828bULL, 0x86a8d39ef77164bcULL, 0xae5dff9c02033197ULL,
    0xa8530886b54dbdebULL, 0xd9f57f830283fdfcULL, 0xd267caa862a12d66ULL, 0xd072df63c324fd7bULL,
    0x8380dea93da4bc60ULL, 0x4247cb9e59f71e6dULL, 0xa46116538d0deb78ULL, 0x52d9be85f074e608ULL,
    0xcd795be870516656ULL, 0x67902e276c921f8bULL, 0x806bd9714632dff6ULL, 0x00ba1cd8a3db53b6ULL,
    0xa086cfcd97bf97f3ULL, 0x80e8a40eccd228a4ULL, 0xc8a883c0fdaf7df0ULL, 0x6122cd128006b2cdULL,
    0xfad2a4b13d1b5d6cULL, 0x796b805720085f81ULL, 0x9cc3a6eec6311a63ULL, 0xcbe3303674053bb0ULL,
    0xc3f490aa77bd60fcULL, 0xbedbfc4411068a9cULL, 0xf4f1b4d515acb93bULL, 0xee92fb5515482d44ULL,
    0x991711052d8bf3c5ULL, 0x751bdd152d4d1c4aULL, 0xbf5cd54678eef0b6ULL, 0xd262d45a78a0635dULL,
    0xef340a98172aace4ULL, 0x86fb897116c87c34ULL, 0x9580869f0e7aac0eULL, 0xd45d35e6ae3d4da0ULL,
    0xbae0a846d2195712ULL, 0x8974836059cca109ULL, 0xe998d258869facd7ULL, 0x2bd1a438703fc94bULL,
    0x91ff83775423cc06ULL, 0x7b6306a34627ddcfULL, 0xb67f6455292cbf08ULL, 0x1a3bc84c17b1d542ULL,
    0xe41f3d6a7377eecaULL, 0x20caba5f1d9e4a93ULL, 0x8e938662882af53eULL, 0x547eb47b7282ee9cULL,
    0xb23867fb2a35b28dULL, 0xe99e619a4f23aa43ULL, 0xdec681f9f4c31f31ULL, 0x6405fa00e2ec94d4ULL,
    0x8b3c113c38f9f37eULL, 0xde83bc408dd3dd04ULL, 0xae0b158b4738705eULL, 0x9624ab50b148d445ULL,
    0xd98ddaee19068c76ULL, 0x3badd624dd9b0957ULL, 0x87f8a8d4cfa417c9ULL, 0xe54ca5d70a80e5d6ULL,
    0xa9f6d30a038d1dbcULL, 0x5e9fcf4ccd211f4cULL, 0xd47487cc8470652bULL, 0x7647c3200069671fULL,
    0x84c8d4dfd2c63f3bULL, 0x29ecd9f40041e073ULL, 0xa5fb0a17c777cf09ULL, 0xf468107100525890ULL,
    0xcf79cc9db955c2ccULL, 0x7182148d4066eeb4ULL, 0x81ac1fe293d599bfULL, 0xc6f14cd848405530ULL,
    0xa21727db38cb002fULL, 0xb8ada00e5a506a7cULL, 0xca9cf1d206fdc03bULL, 0xa6d90811f0e4851cULL,
    0xfd442e4688bd304aULL, 0x908f4a166d1da663ULL, 0x9e4a9cec15763e2eULL, 0x9a598e4e043287feULL,
    0xc5dd44271ad3cdbaULL, 0x40eff1e1853f29fdULL, 0xf7549530e188c128ULL, 0xd12bee59e68ef47cULL,
    0x9a94dd3e8cf578b9ULL, 0x82bb74f8301958ceULL, 0xc13a148e3032d6e7ULL, 0xe36a52363c1faf01ULL,
    0xf18899b1bc3f8ca1ULL, 0xdc44e6c3cb279ac1ULL, 0x96f5600f15a7b7e5ULL, 0x29ab103a5ef8c0b9ULL,
    0xbcb2b812db11a5deULL, 0x7415d448f6b6f0e7ULL, 0xebdf661791d60f56ULL, 0x111b495b3464ad21ULL,
    0x936b9fcebb25c995ULL, 0xcab10dd900beec34ULL, 0xb84687c269ef3bfbULL, 0x3d5d514f40eea742ULL,
    0xe65829b3046b0afaULL, 0x0cb4a5a3112a5112ULL, 0x8ff71a0fe2c2e6dcULL, 0x47f0e785eaba72abULL,
    0xb3f4e093db73a093ULL, 0x59ed216765690f56ULL, 0xe0f218b8d25088b8ULL, 0x306869c13ec3532cULL,
    0x8c974f7383725573ULL, 0x1e414218c73a13fbULL, 0xafbd2350644eeacfULL, 0xe5d1929ef90898faULL,
    0xdbac6c247d62a583ULL, 0xdf45f746b74abf39ULL, 0x894bc396ce5da772ULL, 0x6b8bba8c328eb783ULL,
    0xab9eb47c81f5114fULL, 0x066ea92f3f326564ULL, 0xd686619ba27255a2ULL, 0xc80a537b0efefebdULL,
    0x8613fd0145877585ULL, 0xbd06742ce95f5f36ULL, 0xa798fc4196e952e7ULL, 0x2c48113823b73704ULL,
    0xd17f3b51fca3a7a0ULL, 0xf75a15862ca504c5ULL, 0x82ef85133de648c4ULL, 0x9a984d73dbe722fbULL,
    0xa3ab66580d5fdaf5ULL, 0xc13e60d0d2e0ebbaULL, 0xcc963fee10b7d1b3ULL, 0x318df905079926a8ULL,
    0xffbbcfe994e5c61fULL, 0xfdf17746497f7052ULL, 0x9fd561f1fd0f9bd3ULL, 0xfeb6ea8bedefa633ULL,
    0xc7caba6e7c5382c8ULL, 0xfe64a52ee96b8fc0ULL, 0xf9bd690a1b68637bULL, 0x3dfdce7aa3c673b0ULL,
    0x9c1661a651213e2dULL, 0x06bea10ca65c084eULL, 0xc31bfa0fe5698db8ULL, 0x486e494fcff30a62ULL,
    0xf3e2f893dec3f126ULL, 0x5a89dba3c3efccfaULL, 0x986ddb5c6b3a76b7ULL, 0xf89629465a75e01cULL,
    0xbe89523386091465ULL, 0xf6bbb397f1135823ULL, 0xee2ba6c0678b597fULL, 0x746aa07ded582e2cULL,
    0x94db483840b717efULL, 0xa8c2a44eb4571cdcULL, 0xba121a4650e4ddebULL, 0x92f34d62616ce413ULL,
    0xe896a0d7e51e1566ULL, 0x77b020baf9c81d17ULL, 0x915e2486ef32cd60ULL, 0x0ace1474dc1d122eULL,
    0xb5b5ada8aaff80b8ULL, 0x0d819992132456baULL, 0xe3231912d5bf60e6ULL, 0x10e1fff697ed6c69ULL,
    0x8df5efabc5979c8fULL, 0xca8d3ffa1ef463c1ULL, 0xb1736b96b6fd83b3ULL, 0xbd308ff8a6b17cb2ULL,
    0xddd0467c64bce4a0ULL, 0xac7cb3f6d05ddbdeULL, 0x8aa22c0dbef60ee4ULL, 0x6bcdf07a423aa96bULL,
    0xad4ab7112eb3929dULL, 0x86c16c98d2c953c6ULL, 0xd89d64d57a607744ULL, 0xe871c7bf077ba8b7ULL,
    0x87625f056c7c4a8bULL, 0x11471cd764ad4972ULL, 0xa93af6c6c79b5d2dULL, 0xd598e40d3dd89bcfULL,
    0xd389b47879823479ULL, 0x4aff1d108d4ec2c3ULL, 0x843610cb4bf160cbULL, 0xcedf722a585139baULL,
    0xa54394fe1eedb8feULL, 0xc2974eb4ee658828ULL, 0xce947a3da6a9273eULL, 0x733d226229feea32ULL,
    0x811ccc668829b887ULL, 0x0806357d5a3f525fULL, 0xa163ff802a3426a8ULL, 0xca07c2dcb0cf26f7ULL,
    0xc9bcff6034c13052ULL, 0xfc89b393dd02f0b5ULL, 0xfc2c3f3841f17c67ULL, 0xbbac2078d443ace2ULL,
    0x9d9ba7832936edc0ULL, 0xd54b944b84aa4c0dULL, 0xc5029163f384a931ULL, 0x0a9e795e65d4df11ULL,
    0xf64335bcf065d37dULL, 0x4d4617b5ff4a16d5ULL, 0x99ea0196163fa42eULL, 0x504bced1bf8e4e45ULL,
    0xc06481fb9bcf8d39ULL, 0xe45ec2862f71e1d6ULL, 0xf07da27a82c37088ULL, 0x5d767327bb4e5a4cULL,
    0x964e858c91ba2655ULL, 0x3a6a07f8d510f86fULL, 0xbbe226efb628afeaULL, 0x890489f70a55368bULL,
    0xeadab0aba3b2dbe5ULL, 0x2b45ac74ccea842eULL, 0x92c8ae6b464fc96fULL, 0x3b0b8bc90012929dULL,
    0xb77ada0617e3bbcbULL, 0x09ce6ebb40173744ULL, 0xe55990879ddcaabdULL, 0xcc420a6a101d0515ULL,
    0x8f57fa54c2a9eab6ULL, 0x9fa946824a12232dULL, 0xb32df8e9f3546564ULL, 0x47939822dc96abf9ULL,
    0xdff9772470297ebdULL, 0x59787e2b93bc56f7ULL, 0x8bfbea76c619ef36ULL, 0x57eb4edb3c55b65aULL,
    0xaefae51477a06b03ULL, 0xede622920b6b23f1ULL, 0xdab99e59958885c4ULL, 0xe95fab368e45ecedULL,
    0x88b402f7fd75539bULL, 0x11dbcb0218ebb414ULL, 0xaae103b5fcd2a881ULL, 0xd652bdc29f26a119ULL,
    0xd59944a37c0752a2ULL, 0x4be76d3346f0495fULL, 0x857fcae62d8493a5ULL, 0x6f70a4400c562ddbULL,
    0xa6dfbd9fb8e5b88eULL, 0xcb4ccd500f6bb952ULL, 0xd097ad07a71f26b2ULL, 0x7e2000a41346a7a7ULL,
    0x825ecc24c873782fULL, 0x8ed400668c0c28c8ULL, 0xa2f67f2dfa90563bULL, 0x728900802f0f32faULL,
    0xcbb41ef979346bcaULL, 0x4f2b40a03ad2ffb9ULL, 0xfea126b7d78186bcULL, 0xe2f610c84987bfa8ULL,
    0x9f24b832e6b0f436ULL, 0x0dd9ca7d2df4d7c9ULL, 0xc6ede63fa05d3143ULL, 0x91503d1c79720dbbULL,
    0xf8a95fcf88747d94ULL, 0x75a44c6397ce912aULL, 0x9b69dbe1b548ce7cULL, 0xc986afbe3ee11abaULL,
    0xc24452da229b021bULL, 0xfbe85badce996168ULL, 0xf2d56790ab41c2a2ULL, 0xfae27299423fb9c3ULL,
    0x97c560ba6b0919a5ULL, 0xdccd879fc967d41aULL, 0xbdb6b8e905cb600fULL, 0x5400e987bbc1c920ULL,
    0xed246723473e3813ULL, 0x290123e9aab23b68ULL, 0x9436c0760c86e30bULL, 0xf9a0b6720aaf6521ULL,
    0xb94470938fa89bceULL, 0xf808e40e8d5b3e69ULL, 0xe7958cb87392c2c2ULL, 0xb60b1d1230b20e04ULL,
    0x90bd77f3483bb9b9ULL, 0xb1c6f22b5e6f48c2ULL, 0xb4ecd5f01a4aa828ULL, 0x1e38aeb6360b1af3ULL,
    0xe2280b6c20dd5232ULL, 0x25c6da63c38de1b0ULL, 0x8d590723948a535fULL, 0x579c487e5a38ad0eULL,
    0xb0af48ec79ace837ULL, 0x2d835a9df0c6d851ULL, 0xdcdb1b2798182244ULL, 0xf8e431456cf88e65ULL,
    0x8a08f0f8bf0f156bULL, 0x1b8e9ecb641b58ffULL, 0xac8b2d36eed2dac5ULL, 0xe272467e3d222f3fULL,
    0xd7adf884aa879177ULL, 0x5b0ed81dcc6abb0fULL, 0x86ccbb52ea94baeaULL, 0x98e947129fc2b4e9ULL,
    0xa87fea27a539e9a5ULL, 0x3f2398d747b36224ULL, 0xd29fe4b18e88640eULL, 0x8eec7f0d19a03aadULL,
    0x83a3eeeef9153e89ULL, 0x1953cf68300424acULL, 0xa48ceaaab75a8e2bULL, 0x5fa8c3423c052dd7ULL,
    0xcdb02555653131b6ULL, 0x3792f412cb06794dULL, 0x808e17555f3ebf11ULL, 0xe2bbd88bbee40bd0ULL,
    0xa0b19d2ab70e6ed6ULL, 0x5b6aceaeae9d0ec4ULL, 0xc8de047564d20a8bULL, 0xf245825a5a445275ULL,
    0xfb158592be068d2eULL, 0xeed6e2f0f0d56712ULL, 0x9ced737bb6c4183dULL, 0x55464dd69685606bULL,
    0xc428d05aa4751e4cULL, 0xaa97e14c3c26b886ULL, 0xf53304714d9265dfULL, 0xd53dd99f4b3066a8ULL,
    0x993fe2c6d07b7fabULL, 0xe546a8038efe4029ULL, 0xbf8fdb78849a5f96ULL, 0xde98520472bdd033ULL,
    0xef73d256a5c0f77cULL, 0x963e66858f6d4440ULL, 0x95a8637627989aadULL, 0xdde7001379a44aa8ULL,
    0xbb127c53b17ec159ULL, 0x5560c018580d5d52ULL, 0xe9d71b689dde71afULL, 0xaab8f01e6e10b4a6ULL,
    0x9226712162ab070dULL, 0xcab3961304ca70e8ULL, 0xb6b00d69bb55c8d1ULL, 0x3d607b97c5fd0d22ULL,
    0xe45c10c42a2b3b05ULL, 0x8cb89a7db77c506aULL, 0x8eb98a7a9a5b04e3ULL, 0x77f3608e92adb242ULL,
    0xb267ed1940f1c61cULL, 0x55f038b237591ed3ULL, 0xdf01e85f912e37a3ULL, 0x6b6c46dec52f6688ULL,
    0x8b61313bbabce2c6ULL, 0x2323ac4b3b3da015ULL, 0xae397d8aa96c1b77ULL, 0xabec975e0a0d081aULL,
    0xd9c7dced53c72255ULL, 0x96e7bd358c904a21ULL, 0x881cea14545c7575ULL, 0x7e50d64177da2e54ULL,
    0xaa242499697392d2ULL, 0xdde50bd1d5d0b9e9ULL, 0xd4ad2dbfc3d07787ULL, 0x955e4ec64b44e864ULL,
    0x84ec3c97da624ab4ULL, 0xbd5af13bef0b113eULL, 0xa6274bbdd0fadd61ULL, 0xecb1ad8aeacdd58eULL,
    0xcfb11ead453994baULL, 0x67de18eda5814af2ULL, 0x81ceb32c4b43fcf4ULL, 0x80eacf948770ced7ULL,
    0xa2425ff75e14fc31ULL, 0xa1258379a94d028dULL, 0xcad2f7f5359a3b3eULL, 0x096ee45813a04330ULL,
    0xfd87b5f28300ca0dULL, 0x8bca9d6e188853fcULL, 0x9e74d1b791e07e48ULL, 0x775ea264cf55347eULL,
    0xc612062576589ddaULL, 0x95364afe032a819eULL, 0xf79687aed3eec551ULL, 0x3a83ddbd83f52205ULL,
    0x9abe14cd44753b52ULL, 0xc4926a9672793543ULL, 0xc16d9a0095928a27ULL, 0x75b7053c0f178294ULL,
    0xf1c90080baf72cb1ULL, 0x5324c68b12dd6339ULL, 0x971da05074da7beeULL, 0xd3f6fc16ebca5e04ULL,
    0xbce5086492111aeaULL, 0x88f4bb1ca6bcf585ULL, 0xec1e4a7db69561a5ULL, 0x2b31e9e3d06c32e6ULL,
    0x9392ee8e921d5d07ULL, 0x3aff322e62439fd0ULL, 0xb877aa3236a4b449ULL, 0x09befeb9fad487c3ULL,
    0xe69594bec44de15bULL, 0x4c2ebe687989a9b4ULL, 0x901d7cf73ab0acd9ULL, 0x0f9d37014bf60a11ULL,
    0xb424dc35095cd80fULL, 0x538484c19ef38c95ULL, 0xe12e13424bb40e13ULL, 0x2865a5f206b06fbaULL,
    0x8cbccc096f5088cbULL, 0xf93f87b7442e45d4ULL, 0xafebff0bcb24aafeULL, 0xf78f69a51539d749ULL,
    0xdbe6fecebdedd5beULL, 0xb573440e5a884d1cULL, 0x89705f4136b4a597ULL, 0x31680a88f8953031ULL,
    0xabcc77118461cefcULL, 0xfdc20d2b36ba7c3eULL, 0xd6bf94d5e57a42bcULL, 0x3d32907604691b4dULL,
    0x8637bd05af6c69b5ULL, 0xa63f9a49c2c1b110ULL, 0xa7c5ac471b478423ULL, 0x0fcf80dc33721d54ULL,
    0xd1b71758e219652bULL, 0xd3c36113404ea4a9ULL, 0x83126e978d4fdf3bULL, 0x645a1cac083126eaULL,
    0xa3d70a3d70a3d70aULL, 0x3d70a3d70a3d70a4ULL, 0xccccccccccccccccULL, 0xcccccccccccccccdULL,
    0x8000000000000000ULL, 0x0000000000000000ULL, 0xa000000000000000ULL, 0x0000000000000000ULL,
    0xc800000000000000ULL, 0x0000000000000000ULL, 0xfa00000000000000ULL, 0x0000000000000000ULL,
    0x9c40000000000000ULL, 0x0000000000000000ULL, 0xc350000000000000ULL, 0x0000000000000000ULL,
    0xf424000000000000ULL, 0x0000000000000000ULL, 0x9896800000000000ULL, 0x0000000000000000ULL,
    0xbebc200000000000ULL, 0x0000000000000000ULL, 0xee6b280000000000ULL, 0x0000000000000000ULL,
    0x9502f90000000000ULL, 0x0000000000000000ULL, 0xba43b74000000000ULL, 0x0000000000000000ULL,
    0xe8d4a51000000000ULL, 0x0000000000000000ULL, 0x9184e72a00000000ULL, 0x0000000000000000ULL,
    0xb5e620f480000000ULL, 0x0000000000000000ULL, 0xe35fa931a0000000ULL, 0x0000000000000000ULL,
    0x8e1bc9bf04000000ULL, 0x0000000000000000ULL, 0xb1a2bc2ec5000000ULL, 0x0000000000000000ULL,
    0xde0b6b3a76400000ULL, 0x0000000000000000ULL, 0x8ac7230489e80000ULL, 0x0000000000000000ULL,
    0xad78ebc5ac620000ULL, 0x0000000000000000ULL, 0xd8d726b7177a8000ULL, 0x0000000000000000ULL,
    0x878678326eac9000ULL, 0x0000000000000000ULL, 0xa968163f0a57b400ULL, 0x0000000000000000ULL,
    0xd3c21bcecceda100ULL, 0x0000000000000000ULL, 0x84595161401484a0ULL, 0x0000000000000000ULL,
    0xa56fa5b99019a5c8ULL, 0x0000000000000000ULL, 0xcecb8f27f4200f3aULL, 0x0000000000000000ULL,
    0x813f3978f8940984ULL, 0x4000000000000000ULL, 0xa18f07d736b90be5ULL, 0x5000000000000000ULL,
    0xc9f2c9cd04674edeULL, 0xa400000000000000ULL, 0xfc6f7c4045812296ULL, 0x4d00000000000000ULL,
    0x9dc5ada82b70b59dULL, 0xf020000000000000ULL, 0xc5371912364ce305ULL, 0x6c28000000000000ULL,
    0xf684df56c3e01bc6ULL, 0xc732000000000000ULL, 0x9a130b963a6c115cULL, 0x3c7f400000000000ULL,
    0xc097ce7bc90715b3ULL, 0x4b9f100000000000ULL, 0xf0bdc21abb48db20ULL, 0x1e86d40000000000ULL,
    0x96769950b50d88f4ULL, 0x1314448000000000ULL, 0xbc143fa4e250eb31ULL, 0x17d955a000000000ULL,
    0xeb194f8e1ae525fdULL, 0x5dcfab0800000000ULL, 0x92efd1b8d0cf37beULL, 0x5aa1cae500000000ULL,
    0xb7abc627050305adULL, 0xf14a3d9e40000000ULL, 0xe596b7b0c643c719ULL, 0x6d9ccd05d0000000ULL,
    0x8f7e32ce7bea5c6fULL, 0xe4820023a2000000ULL, 0xb35dbf821ae4f38bULL, 0xdda2802c8a800000ULL,
    0xe0352f62a19e306eULL, 0xd50b2037ad200000ULL, 0x8c213d9da502de45ULL, 0x4526f422cc340000ULL,
    0xaf298d050e4395d6ULL, 0x9670b12b7f410000ULL, 0xdaf3f04651d47b4cULL, 0x3c0cdd765f114000ULL,
    0x88d8762bf324cd0fULL, 0xa5880a69fb6ac800ULL, 0xab0e93b6efee0053ULL, 0x8eea0d047a457a00ULL,
    0xd5d238a4abe98068ULL, 0x72a4904598d6d880ULL, 0x85a36366eb71f041ULL, 0x47a6da2b7f864750ULL,
    0xa70c3c40a64e6c51ULL, 0x999090b65f67d924ULL, 0xd0cf4b50cfe20765ULL, 0xfff4b4e3f741cf6dULL,
    0x82818f1281ed449fULL, 0xbff8f10e7a8921a4ULL, 0xa321f2d7226895c7ULL, 0xaff72d52192b6a0dULL,
    0xcbea6f8ceb02bb39ULL, 0x9bf4f8a69f764490ULL, 0xfee50b7025c36a08ULL, 0x02f236d04753d5b4ULL,
    0x9f4f2726179a2245ULL, 0x01d762422c946590ULL, 0xc722f0ef9d80aad6ULL, 0x424d3ad2b7b97ef5ULL,
    0xf8ebad2b84e0d58bULL, 0xd2e0898765a7deb2ULL, 0x9b934c3b330c8577ULL, 0x63cc55f49f88eb2fULL,
    0xc2781f49ffcfa6d5ULL, 0x3cbf6b71c76b25fbULL, 0xf316271c7fc3908aULL, 0x8bef464e3945ef7aULL,
    0x97edd871cfda3a56ULL, 0x97758bf0e3cbb5acULL, 0xbde94e8e43d0c8ecULL, 0x3d52eeed1cbea317ULL,
    0xed63a231d4c4fb27ULL, 0x4ca7aaa863ee4bddULL, 0x945e455f24fb1cf8ULL, 0x8fe8caa93e74ef6aULL,
    0xb975d6b6ee39e436ULL, 0xb3e2fd538e122b44ULL, 0xe7d34c64a9c85d44ULL, 0x60dbbca87196b616ULL,
    0x90e40fbeea1d3a4aULL, 0xbc8955e946fe31cdULL, 0xb51d13aea4a488ddULL, 0x6babab6398bdbe41ULL,
    0xe264589a4dcdab14ULL, 0xc696963c7eed2dd1ULL, 0x8d7eb76070a08aecULL, 0xfc1e1de5cf543ca2ULL,
    0xb0de65388cc8ada8ULL, 0x3b25a55f43294bcbULL, 0xdd15fe86affad912ULL, 0x49ef0eb713f39ebeULL,
    0x8a2dbf142dfcc7abULL, 0x6e3569326c784337ULL, 0xacb92ed9397bf996ULL, 0x49c2c37f07965404ULL,
    0xd7e77a8f87daf7fbULL, 0xdc33745ec97be906ULL, 0x86f0ac99b4e8dafdULL, 0x69a028bb3ded71a3ULL,
    0xa8acd7c0222311bcULL, 0xc40832ea0d68ce0cULL, 0xd2d80db02aabd62bULL, 0xf50a3fa490c30190ULL,
    0x83c7088e1aab65dbULL, 0x792667c6da79e0faULL, 0xa4b8cab1a1563f52ULL, 0x577001b891185938ULL,
    0xcde6fd5e09abcf26ULL, 0xed4c0226b55e6f86ULL, 0x80b05e5ac60b6178ULL, 0x544f8158315b05b4ULL,
    0xa0dc75f1778e39d6ULL, 0x696361ae3db1c721ULL, 0xc913936dd571c84cULL, 0x03bc3a19cd1e38e9ULL,
    0xfb5878494ace3a5fULL, 0x04ab48a04065c723ULL, 0x9d174b2dcec0e47bULL, 0x62eb0d64283f9c76ULL,
    0xc45d1df942711d9aULL, 0x3ba5d0bd324f8394ULL, 0xf5746577930d6500ULL, 0xca8f44ec7ee36479ULL,
    0x9968bf6abbe85f20ULL, 0x7e998b13cf4e1ecbULL, 0xbfc2ef456ae276e8ULL, 0x9e3fedd8c321a67eULL,
    0xefb3ab16c59b14a2ULL, 0xc5cfe94ef3ea101eULL, 0x95d04aee3b80ece5ULL, 0xbba1f1d158724a12ULL,
    0xbb445da9ca61281fULL, 0x2a8a6e45ae8edc97ULL, 0xea1575143cf97226ULL, 0xf52d09d71a3293bdULL,
    0x924d692ca61be758ULL, 0x593c2626705f9c56ULL, 0xb6e0c377cfa2e12eULL, 0x6f8b2fb00c77836cULL,
    0xe498f455c38b997aULL, 0x0b6dfb9c0f956447ULL, 0x8edf98b59a373fecULL, 0x4724bd4189bd5eacULL,
    0xb2977ee300c50fe7ULL, 0x58edec91ec2cb657ULL, 0xdf3d5e9bc0f653e1ULL, 0x2f2967b66737e3edULL,
    0x8b865b215899f46cULL, 0xbd79e0d20082ee74ULL, 0xae67f1e9aec07187ULL, 0xecd8590680a3aa11ULL,
    0xda01ee641a708de9ULL, 0xe80e6f4820cc9495ULL, 0x884134fe908658b2ULL, 0x3109058d147fdcddULL,
    0xaa51823e34a7eedeULL, 0xbd4b46f0599fd415ULL, 0xd4e5e2cdc1d1ea96ULL, 0x6c9e18ac7007c91aULL,
    0x850fadc09923329eULL, 0x03e2cf6bc604ddb0ULL, 0xa6539930bf6bff45ULL, 0x84db8346b786151cULL,
    0xcfe87f7cef46ff16ULL, 0xe612641865679a63ULL, 0x81f14fae158c5f6eULL, 0x4fcb7e8f3f60c07eULL,
    0xa26da3999aef7749ULL, 0xe3be5e330f38f09dULL, 0xcb090c8001ab551cULL, 0x5cadf5bfd3072cc5ULL,
    0xfdcb4fa002162a63ULL, 0x73d9732fc7c8f7f6ULL, 0x9e9f11c4014dda7eULL, 0x2867e7fddcdd9afaULL,
    0xc646d63501a1511dULL, 0xb281e1fd541501b8ULL, 0xf7d88bc24209a565ULL, 0x1f225a7ca91a4226ULL,
    0x9ae757596946075fULL, 0x3375788de9b06958ULL, 0xc1a12d2fc3978937ULL, 0x0052d6b1641c83aeULL,
    0xf209787bb47d6b84ULL, 0xc0678c5dbd23a49aULL, 0x9745eb4d50ce6332ULL, 0xf840b7ba963646e0ULL,
    0xbd176620a501fbffULL, 0xb650e5a93bc3d898ULL, 0xec5d3fa8ce427affULL, 0xa3e51f138ab4cebeULL,
    0x93ba47c980e98cdfULL, 0xc66f336c36b10137ULL, 0xb8a8d9bbe123f017ULL, 0xb80b0047445d4184ULL,
    0xe6d3102ad96cec1dULL, 0xa60dc059157491e5ULL, 0x9043ea1ac7e41392ULL, 0x87c89837ad68db2fULL,
    0xb454e4a179dd1877ULL, 0x29babe4598c311fbULL, 0xe16a1dc9d8545e94ULL, 0xf4296dd6fef3d67aULL,
    0x8ce2529e2734bb1dULL, 0x1899e4a65f58660cULL, 0xb01ae745b101e9e4ULL, 0x5ec05dcff72e7f8fULL,
    0xdc21a1171d42645dULL, 0x76707543f4fa1f73ULL, 0x899504ae72497ebaULL, 0x6a06494a791c53a8ULL,
    0xabfa45da0edbde69ULL, 0x0487db9d17636892ULL, 0xd6f8d7509292d603ULL, 0x45a9d2845d3c42b6ULL,
    0x865b86925b9bc5c2ULL, 0x0b8a2392ba45a9b2ULL, 0xa7f26836f282b732ULL, 0x8e6cac7768d7141eULL,
    0xd1ef0244af2364ffULL, 0x3207d795430cd926ULL, 0x8335616aed761f1fULL, 0x7f44e6bd49e807b8ULL,
    0xa402b9c5a8d3a6e7ULL, 0x5f16206c9c6209a6ULL, 0xcd036837130890a1ULL, 0x36dba887c37a8c0fULL,
    0x802221226be55a64ULL, 0xc2494954da2c9789ULL, 0xa02aa96b06deb0fdULL, 0xf2db9baa10b7bd6cULL,
    0xc83553c5c8965d3dULL, 0x6f92829494e5acc7ULL, 0xfa42a8b73abbf48cULL, 0xcb772339ba1f17f9ULL,
    0x9c69a97284b578d7ULL, 0xff2a760414536efbULL, 0xc38413cf25e2d70dULL, 0xfef5138519684abaULL,
    0xf46518c2ef5b8cd1ULL, 0x7eb258665fc25d69ULL, 0x98bf2f79d5993802ULL, 0xef2f773ffbd97a61ULL,
    0xbeeefb584aff8603ULL, 0xaafb550ffacfd8faULL, 0xeeaaba2e5dbf6784ULL, 0x95ba2a53f983cf38ULL,
    0x952ab45cfa97a0b2ULL, 0xdd945a747bf26183ULL, 0xba756174393d88dfULL, 0x94f971119aeef9e4ULL,
    0xe912b9d1478ceb17ULL, 0x7a37cd5601aab85dULL, 0x91abb422ccb812eeULL, 0xac62e055c10ab33aULL,
    0xb616a12b7fe617aaULL, 0x577b986b314d6009ULL, 0xe39c49765fdf9d94ULL, 0xed5a7e85fda0b80bULL,
    0x8e41ade9fbebc27dULL, 0x14588f13be847307ULL, 0xb1d219647ae6b31cULL, 0x596eb2d8ae258fc8ULL,
    0xde469fbd99a05fe3ULL, 0x6fca5f8ed9aef3bbULL, 0x8aec23d680043beeULL, 0x25de7bb9480d5854ULL,
    0xada72ccc20054ae9ULL, 0xaf561aa79a10ae6aULL, 0xd910f7ff28069da4ULL, 0x1b2ba1518094da04ULL,
    0x87aa9aff79042286ULL, 0x90fb44d2f05d0842ULL, 0xa99541bf57452b28ULL, 0x353a1607ac744a53ULL,
    0xd3fa922f2d1675f2ULL, 0x42889b8997915ce8ULL, 0x847c9b5d7c2e09b7ULL, 0x69956135febada11ULL,
    0xa59bc234db398c25ULL, 0x43fab9837e699095ULL, 0xcf02b2c21207ef2eULL, 0x94f967e45e03f4bbULL,
    0x8161afb94b44f57dULL, 0x1d1be0eebac278f5ULL, 0xa1ba1ba79e1632dcULL, 0x6462d92a69731732ULL,
    0xca28a291859bbf93ULL, 0x7d7b8f7503cfdcfeULL, 0xfcb2cb35e702af78ULL, 0x5cda735244c3d43eULL,
    0x9defbf01b061adabULL, 0x3a0888136afa64a7ULL, 0xc56baec21c7a1916ULL, 0x088aaa1845b8fdd0ULL,
    0xf6c69a72a3989f5bULL, 0x8aad549e57273d45ULL, 0x9a3c2087a63f6399ULL, 0x36ac54e2f678864bULL,
    0xc0cb28a98fcf3c7fULL, 0x84576a1bb416a7ddULL, 0xf0fdf2d3f3c30b9fULL, 0x656d44a2a11c51d5ULL,
    0x969eb7c47859e743ULL, 0x9f644ae5a4b1b325ULL, 0xbc4665b596706114ULL, 0x873d5d9f0dde1feeULL,
    0xeb57ff22fc0c7959ULL, 0xa90cb506d155a7eaULL, 0x9316ff75dd87cbd8ULL, 0x09a7f12442d588f2ULL,
    0xb7dcbf5354e9beceULL, 0x0c11ed6d538aeb2fULL, 0xe5d3ef282a242e81ULL, 0x8f1668c8a86da5faULL,
    0x8fa475791a569d10ULL, 0xf96e017d694487bcULL, 0xb38d92d760ec4455ULL, 0x37c981dcc395a9acULL,
    0xe070f78d3927556aULL, 0x85bbe253f47b1417ULL, 0x8c469ab843b89562ULL, 0x93956d7478ccec8eULL,
    0xaf58416654a6babbULL, 0x387ac8d1970027b2ULL, 0xdb2e51bfe9d0696aULL, 0x06997b05fcc0319eULL,
    0x88fcf317f22241e2ULL, 0x441fece3bdf81f03ULL, 0xab3c2fddeeaad25aULL, 0xd527e81cad7626c3ULL,
    0xd60b3bd56a5586f1ULL, 0x8a71e223d8d3b074ULL, 0x85c7056562757456ULL, 0xf6872d5667844e49ULL,
    0xa738c6bebb12d16cULL, 0xb428f8ac016561dbULL, 0xd106f86e69d785c7ULL, 0xe13336d701beba52ULL,
    0x82a45b450226b39cULL, 0xecc0024661173473ULL, 0xa34d721642b06084ULL, 0x27f002d7f95d0190ULL,
    0xcc20ce9bd35c78a5ULL, 0x31ec038df7b441f4ULL, 0xff290242c83396ceULL, 0x7e67047175a15271ULL,
    0x9f79a169bd203e41ULL, 0x0f0062c6e984d386ULL, 0xc75809c42c684dd1ULL, 0x52c07b78a3e60868ULL,
    0xf92e0c3537826145ULL, 0xa7709a56ccdf8a82ULL, 0x9bbcc7a142b17ccbULL, 0x88a66076400bb691ULL,
    0xc2abf989935ddbfeULL, 0x6acff893d00ea435ULL, 0xf356f7ebf83552feULL, 0x0583f6b8c4124d43ULL,
    0x98165af37b2153deULL, 0xc3727a337a8b704aULL, 0xbe1bf1b059e9a8d6ULL, 0x744f18c0592e4c5cULL,
    0xeda2ee1c7064130cULL, 0x1162def06f79df73ULL, 0x9485d4d1c63e8be7ULL, 0x8addcb5645ac2ba8ULL,
    0xb9a74a0637ce2ee1ULL, 0x6d953e2bd7173692ULL, 0xe8111c87c5c1ba99ULL, 0xc8fa8db6ccdd0437ULL,
    0x910ab1d4db9914a0ULL, 0x1d9c9892400a22a2ULL, 0xb54d5e4a127f59c8ULL, 0x2503beb6d00cab4bULL,
    0xe2a0b5dc971f303aULL, 0x2e44ae64840fd61dULL, 0x8da471a9de737e24ULL, 0x5ceaecfed289e5d2ULL,
    0xb10d8e1456105dadULL, 0x7425a83e872c5f47ULL, 0xdd50f1996b947518ULL, 0xd12f124e28f77719ULL,
    0x8a5296ffe33cc92fULL, 0x82bd6b70d99aaa6fULL, 0xace73cbfdc0bfb7bULL, 0x636cc64d1001550bULL,
    0xd8210befd30efa5aULL, 0x3c47f7e05401aa4eULL, 0x8714a775e3e95c78ULL, 0x65acfaec34810a71ULL,
    0xa8d9d1535ce3b396ULL, 0x7f1839a741a14d0dULL, 0xd31045a8341ca07cULL, 0x1ede48111209a050ULL,
    0x83ea2b892091e44dULL, 0x934aed0aab460432ULL, 0xa4e4b66b68b65d60ULL, 0xf81da84d5617853fULL,
    0xce1de40642e3f4b9ULL, 0x36251260ab9d668eULL, 0x80d2ae83e9ce78f3ULL, 0xc1d72b7c6b426019ULL,
    0xa1075a24e4421730ULL, 0xb24cf65b8612f81fULL, 0xc94930ae1d529cfcULL, 0xdee033f26797b627ULL,
    0xfb9b7cd9a4a7443cULL, 0x169840ef017da3b1ULL, 0x9d412e0806e88aa5ULL, 0x8e1f289560ee864eULL,
    0xc491798a08a2ad4eULL, 0xf1a6f2bab92a27e2ULL, 0xf5b5d7ec8acb58a2ULL, 0xae10af696774b1dbULL,
    0x9991a6f3d6bf1765ULL, 0xacca6da1e0a8ef29ULL, 0xbff610b0cc6edd3fULL, 0x17fd090a58d32af3ULL,
    0xeff394dcff8a948eULL, 0xddfc4b4cef07f5b0ULL, 0x95f83d0a1fb69cd9ULL, 0x4abdaf101564f98eULL,
    0xbb764c4ca7a4440fULL, 0x9d6d1ad41abe37f1ULL, 0xea53df5fd18d5513ULL, 0x84c86189216dc5edULL,
    0x92746b9be2f8552cULL, 0x32fd3cf5b4e49bb4ULL, 0xb7118682dbb66a77ULL, 0x3fbc8c33221dc2a1ULL,
    0xe4d5e82392a40515ULL, 0x0fabaf3feaa5334aULL, 0x8f05b1163ba6832dULL, 0x29cb4d87f2a7400eULL,
    0xb2c71d5bca9023f8ULL, 0x743e20e9ef511012ULL, 0xdf78e4b2bd342cf6ULL, 0x914da9246b255416ULL,
    0x8bab8eefb6409c1aULL, 0x1ad089b6c2f7548eULL, 0xae9672aba3d0c320ULL, 0xa184ac2473b529b1ULL,
    0xda3c0f568cc4f3e8ULL, 0xc9e5d72d90a2741eULL, 0x8865899617fb1871ULL, 0x7e2fa67c7a658892ULL,
    0xaa7eebfb9df9de8dULL, 0xddbb901b98feeab7ULL, 0xd51ea6fa85785631ULL, 0x552a74227f3ea565ULL,
    0x8533285c936b35deULL, 0xd53a88958f87275fULL, 0xa67ff273b8460356ULL, 0x8a892abaf368f137ULL,
    0xd01fef10a657842cULL, 0x2d2b7569b0432d85ULL, 0x8213f56a67f6b29bULL, 0x9c3b29620e29fc73ULL,
    0xa298f2c501f45f42ULL, 0x8349f3ba91b47b8fULL, 0xcb3f2f7642717713ULL, 0x241c70a936219a73ULL,
    0xfe0efb53d30dd4d7ULL, 0xed238cd383aa0110ULL, 0x9ec95d1463e8a506ULL, 0xf4363804324a40aaULL,
    0xc67bb4597ce2ce48ULL, 0xb143c6053edcd0d5ULL, 0xf81aa16fdc1b81daULL, 0xdd94b7868e94050aULL,
    0x9b10a4e5e9913128ULL, 0xca7cf2b4191c8326ULL, 0xc1d4ce1f63f57d72ULL, 0xfd1c2f611f63a3f0ULL,
    0xf24a01a73cf2dccfULL, 0xbc633b39673c8cecULL, 0x976e41088617ca01ULL, 0xd5be0503e085d813ULL,
    0xbd49d14aa79dbc82ULL, 0x4b2d8644d8a74e18ULL, 0xec9c459d51852ba2ULL, 0xddf8e7d60ed1219eULL,
    0x93e1ab8252f33b45ULL, 0xcabb90e5c942b503ULL, 0xb8da1662e7b00a17ULL, 0x3d6a751f3b936243ULL,
    0xe7109bfba19c0c9dULL, 0x0cc512670a783ad4ULL, 0x906a617d450187e2ULL, 0x27fb2b80668b24c5ULL,
    0xb484f9dc9641e9daULL, 0xb1f9f660802dedf6ULL, 0xe1a63853bbd26451ULL, 0x5e7873f8a0396973ULL,
    0x8d07e33455637eb2ULL, 0xdb0b487b6423e1e8ULL, 0xb049dc016abc5e5fULL, 0x91ce1a9a3d2cda62ULL,
    0xdc5c5301c56b75f7ULL, 0x7641a140cc7810fbULL, 0x89b9b3e11b6329baULL, 0xa9e904c87fcb0a9dULL,
    0xac2820d9623bf429ULL, 0x546345fa9fbdcd44ULL, 0xd732290fbacaf133ULL, 0xa97c177947ad4095ULL,
    0x867f59a9d4bed6c0ULL, 0x49ed8eabcccc485dULL, 0xa81f301449ee8c70ULL, 0x5c68f256bfff5a74ULL,
    0xd226fc195c6a2f8cULL, 0x73832eec6fff3111ULL, 0x83585d8fd9c25db7ULL, 0xc831fd53c5ff7eabULL,
    0xa42e74f3d032f525ULL, 0xba3e7ca8b77f5e55ULL, 0xcd3a1230c43fb26fULL, 0x28ce1bd2e55f35ebULL,
    0x80444b5e7aa7cf85ULL, 0x7980d163cf5b81b3ULL, 0xa0555e361951c366ULL, 0xd7e105bcc332621fULL,
    0xc86ab5c39fa63440ULL, 0x8dd9472bf3fefaa7ULL, 0xfa856334878fc150ULL, 0xb14f98f6f0feb951ULL,
    0x9c935e00d4b9d8d2ULL, 0x6ed1bf9a569f33d3ULL, 0xc3b8358109e84f07ULL, 0x0a862f80ec4700c8ULL,
    0xf4a642e14c6262c8ULL, 0xcd27bb612758c0faULL, 0x98e7e9cccfbd7dbdULL, 0x8038d51cb897789cULL,
    0xbf21e44003acdd2cULL, 0xe0470a63e6bd56c3ULL, 0xeeea5d5004981478ULL, 0x1858ccfce06cac74ULL,
    0x95527a5202df0ccbULL, 0x0f37801e0c43ebc8ULL, 0xbaa718e68396cffdULL, 0xd30560258f54e6baULL,
    0xe950df20247c83fdULL, 0x47c6b82ef32a2069ULL, 0x91d28b7416cdd27eULL, 0x4cdc331d57fa5441ULL,
    0xb6472e511c81471dULL, 0xe0133fe4adf8e952ULL, 0xe3d8f9e563a198e5ULL, 0x58180fddd97723a6ULL,
    0x8e679c2f5e44ff8fULL, 0x570f09eaa7ea7648ULL,
};

// Exact Eisel-Lemire conversion for up to 15 significant decimal digits whose
// decimal exponent lies outside the exact [-22, 22] scaling range above.
// Constants are normalized 128-bit approximations of 5^q for
// q in [-342, 308]; a failed conversion (overflow, underflow to zero, or the
// rare ambiguous rounding case) returns false so the caller can fall back to
// std::from_chars and preserve all range/underflow policies.
__extension__ using eisel_wide_uint = unsigned __int128;

inline bool eisel_lemire_to_double(std::uint64_t mantissa, int decimal_power,
                                   double& out) noexcept {
  if (mantissa == 0 || decimal_power < -342 || decimal_power > 308) {
    return false;
  }
  const int leading = std::countl_zero(mantissa);
  const std::uint64_t w = mantissa << leading;
  const std::size_t index =
      static_cast<std::size_t>(decimal_power + 342) * 2U;
  const std::uint64_t high_word = eisel_lemire_powers_of_five[index];
  const std::uint64_t low_word = eisel_lemire_powers_of_five[index + 1];
  const eisel_wide_uint first =
      static_cast<eisel_wide_uint>(w) * static_cast<eisel_wide_uint>(high_word);
  std::uint64_t product_high = static_cast<std::uint64_t>(first >> 64);
  std::uint64_t product_low = static_cast<std::uint64_t>(first);
  if ((product_high & 0x1FFULL) == 0x1FFULL) {
    const eisel_wide_uint second =
        static_cast<eisel_wide_uint>(w) * static_cast<eisel_wide_uint>(low_word);
    const std::uint64_t second_high = static_cast<std::uint64_t>(second >> 64);
    product_low += second_high;
    if (product_low < second_high) {
      ++product_high;
    }
  }
  const int upperbit = static_cast<int>(product_high >> 63);
  const int shift = upperbit + 64 - 52 - 3;
  std::uint64_t result_mantissa = product_high >> shift;
  std::int32_t result_power =
      static_cast<std::int32_t>(((152170 + 65536) * decimal_power >> 16) +
                                63 + upperbit - leading + 1023);
  if (result_power <= 0) {
    if (-result_power + 1 >= 64) {
      return false;
    }
    result_mantissa >>= -result_power + 1;
    result_mantissa += (result_mantissa & 1U);
    result_mantissa >>= 1;
    result_power = result_mantissa < (std::uint64_t{1} << 52) ? 0 : 1;
    if (result_mantissa == 0) {
      return false;
    }
  } else {
    if (product_low <= 1 && decimal_power >= -4 && decimal_power <= 23 &&
        (result_mantissa & 3U) == 1U &&
        (result_mantissa << shift) == product_high) {
      result_mantissa &= ~std::uint64_t{1};
    }
    result_mantissa += (result_mantissa & 1U);
    result_mantissa >>= 1;
    if (result_mantissa >= (std::uint64_t{2} << 52)) {
      result_mantissa = std::uint64_t{1} << 52;
      ++result_power;
    }
    result_mantissa &= ~(std::uint64_t{1} << 52);
    if (result_power >= 0x7FF) {
      return false;
    }
  }
  const std::uint64_t bits =
      (static_cast<std::uint64_t>(result_power) << 52) | result_mantissa;
  out = std::bit_cast<double>(bits);
  return true;
}

// Correctly rounded fast path for JSON decimals with at most 15 significant
// digits and a decimal exponent in [-22, 22]. Both the mantissa and the power
// of ten are exactly representable as doubles, so a single IEEE operation
// yields the same result as std::from_chars. Anything else returns false and
// lets the general fallback decide.
inline bool fast_decimal_to_double(std::string_view text,
                                   double& out) noexcept {
  const char* cursor = text.data();
  const char* const end = cursor + text.size();
  if (cursor == end) {
    return false;
  }
  bool negative = false;
  if (*cursor == '-') {
    negative = true;
    ++cursor;
  }
  if (cursor == end || *cursor < '0' || *cursor > '9') {
    return false;
  }
  // Fast path for short fixed-point values with one to six integer digits
  // and exactly two fraction digits, e.g. "0.00", "53.42", or "999.99".
  // The mantissa fits exactly in a double, so dividing by 100.0 rounds the
  // same way std::from_chars does.
  const std::size_t length = static_cast<std::size_t>(end - cursor);
  if (length >= 4 && length <= 9 && cursor[length - 3] == '.') {
    const unsigned int fraction_hi =
        static_cast<unsigned int>(static_cast<unsigned char>(
            cursor[length - 2] - '0'));
    const unsigned int fraction_lo =
        static_cast<unsigned int>(static_cast<unsigned char>(
            cursor[length - 1] - '0'));
    const std::size_t integer_digits = length - 3;
    if (fraction_hi <= 9U && fraction_lo <= 9U &&
        !(cursor[0] == '0' && integer_digits != 1)) {
      std::uint64_t whole = 0;
      bool valid = true;
      for (std::size_t i = 0; i < integer_digits; ++i) {
        const unsigned int digit = static_cast<unsigned int>(
            static_cast<unsigned char>(cursor[i] - '0'));
        if (digit > 9U) {
          valid = false;
          break;
        }
        whole = whole * 10U + digit;
      }
      if (valid) {
        const std::uint64_t mantissa =
            whole * 100U + fraction_hi * 10U + fraction_lo;
        const double value = static_cast<double>(mantissa) / 100.0;
        out = negative ? -value : value;
        return true;
      }
    }
  }
  std::uint64_t mantissa = 0;
  int significant = 0;
  int fraction_digits = 0;
  bool any_nonzero = false;
  if (*cursor == '0') {
    ++cursor;
    if (cursor != end && *cursor >= '0' && *cursor <= '9') {
      return false;
    }
  } else {
    do {
      if (significant >= 15) {
        return false;
      }
      mantissa = mantissa * 10U +
                 static_cast<std::uint64_t>(*cursor - '0');
      ++significant;
      any_nonzero = true;
      ++cursor;
    } while (cursor != end && *cursor >= '0' && *cursor <= '9');
  }
  if (cursor != end && *cursor == '.') {
    ++cursor;
    if (cursor == end || *cursor < '0' || *cursor > '9') {
      return false;
    }
    do {
      const unsigned digit = static_cast<unsigned>(*cursor - '0');
      if (fraction_digits >= 100000) {
        return false;
      }
      ++fraction_digits;
      if (digit != 0 || any_nonzero) {
        if (significant >= 15) {
          return false;
        }
        mantissa = mantissa * 10U + digit;
        ++significant;
        any_nonzero = true;
      }
      ++cursor;
    } while (cursor != end && *cursor >= '0' && *cursor <= '9');
  }
  int exponent = 0;
  if (cursor != end && (*cursor == 'e' || *cursor == 'E')) {
    ++cursor;
    bool exponent_negative = false;
    if (cursor != end && (*cursor == '+' || *cursor == '-')) {
      exponent_negative = *cursor == '-';
      ++cursor;
    }
    if (cursor == end || *cursor < '0' || *cursor > '9') {
      return false;
    }
    int magnitude = 0;
    while (cursor != end && *cursor >= '0' && *cursor <= '9') {
      if (magnitude > 100000) {
        return false;
      }
      magnitude = magnitude * 10 + static_cast<int>(*cursor - '0');
      ++cursor;
    }
    if (magnitude > 100022) {
      return false;
    }
    exponent = exponent_negative ? -magnitude : magnitude;
  }
  if (cursor != end) {
    return false;
  }
  if (!any_nonzero) {
    out = negative ? -0.0 : 0.0;
    return true;
  }
  const int power = exponent - fraction_digits;
  double value = 0.0;
  if (power >= -22 && power <= 22) {
    value = static_cast<double>(mantissa);
    if (power > 0) {
      value *= decimal_powers_of_ten[power];
    } else if (power < 0) {
      value /= decimal_powers_of_ten[-power];
    }
  } else if (!eisel_lemire_to_double(mantissa, power, value)) {
    return false;
  }
  out = negative ? -value : value;
  return true;
}

[[gnu::noinline]] inline double parse_double_lexeme_slow(
    std::string_view lexeme) noexcept {
  std::int64_t integer = 0;
  if (parse_i64_ascii_short(lexeme.data(), lexeme.size(), integer)) {
    if (integer == 0 && lexeme.front() == '-') {
      return -0.0;
    }
    return static_cast<double>(integer);
  }
  double parsed = 0.0;
  const char* const first = lexeme.data();
  const char* const last = first + lexeme.size();
  const std::from_chars_result result =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (result.ec == std::errc{} && result.ptr == last) {
    return parsed;
  }
  if (result.ec == std::errc::result_out_of_range) {
    const bool negative = lexeme.front() == '-';
    const out_of_range_magnitude magnitude =
        classify_out_of_range(lexeme);
    if (magnitude == out_of_range_magnitude::overflow) {
      return negative ? -std::numeric_limits<double>::infinity()
                      : std::numeric_limits<double>::infinity();
    }
    return negative ? -0.0 : 0.0;
  }
  return 0.0;
}

inline double parse_double_lexeme(std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return 0.0;
  }
  double fast = 0.0;
  if (fast_decimal_to_double(lexeme, fast)) {
    return fast;
  }
  return parse_double_lexeme_slow(lexeme);
}

// Strict UTF-8 validation for one non-ASCII sequence, matching the scanner's
// decoder (rejects overlong, surrogate, truncated, and out-of-range forms).
// Returns the sequence length in bytes or 0 when invalid.
[[gnu::always_inline]] inline std::size_t utf8_sequence_length(
    const char* bytes, const char* end) noexcept {
  const unsigned char lead = static_cast<unsigned char>(*bytes);
  if (lead < 0xC2U || lead > 0xF4U) {
    return 0;
  }
  std::size_t length = 2;
  unsigned low = 0x80U;
  unsigned high = 0xBFU;
  if (lead >= 0xE0U) {
    length = 3;
    if (lead == 0xE0U) {
      low = 0xA0U;
    } else if (lead == 0xEDU) {
      high = 0x9FU;
    } else if (lead > 0xEFU) {
      length = 4;
      if (lead == 0xF0U) {
        low = 0x90U;
      } else if (lead == 0xF4U) {
        high = 0x8FU;
      }
    }
  }
  if (static_cast<std::size_t>(end - bytes) < length) {
    return 0;
  }
  const unsigned char second = static_cast<unsigned char>(bytes[1]);
  if (second < low || second > high) {
    return 0;
  }
  for (std::size_t offset = 2; offset < length; ++offset) {
    const unsigned char continuation =
        static_cast<unsigned char>(bytes[offset]);
    if ((continuation & 0xC0U) != 0x80U) {
      return 0;
    }
  }
  return length;
}

inline std::uint64_t special_string_bytes(std::uint64_t word) noexcept {
  constexpr std::uint64_t high = 0x8080808080808080ULL;
  constexpr std::uint64_t ones = 0x0101010101010101ULL;
  const std::uint64_t quote = word ^ 0x2222222222222222ULL;
  const std::uint64_t backslash = word ^ 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t quote_hit = (quote - ones) & ~quote & high;
  const std::uint64_t slash_hit = (backslash - ones) & ~backslash & high;
  const std::uint64_t control_hit =
      (word - 0x2020202020202020ULL) & high;
  return (word & high) | control_hit | quote_hit | slash_hit;
}


// Single-pass typed reader over plain ASCII JSON. It accepts only inputs it
// can convert exactly and aborts on anything unusual; callers then rerun the
// full scanner/parser path so every diagnostic and policy stays unchanged.
class direct_reader {
 public:
  direct_reader(std::string_view input,
                const engine::format::parse_options& options) noexcept
      : data_{input.data()},
        size_{input.size()},
        max_depth_{engine::format::effective_max_depth(options)},
        validate_utf8_{options.validate_utf8} {}

  template <class T>
  bool read(T& out) {
    return parse_value(out) && pos_ == size_;
  }

 private:
  [[gnu::always_inline]] inline bool consume(char expected) noexcept {
    if (pos_ < size_ && data_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  [[gnu::always_inline]] inline bool enter() noexcept {
    if (depth_ >= max_depth_) {
      return false;
    }
    ++depth_;
    return true;
  }

  [[gnu::always_inline]] inline void leave() noexcept { --depth_; }

  [[gnu::always_inline]] inline bool read_bool(bool& out) noexcept {
    const char* const cursor = data_ + pos_;
    if (size_ - pos_ >= 4U && cursor[0] == 't' && cursor[1] == 'r' &&
        cursor[2] == 'u' && cursor[3] == 'e') {
      pos_ += 4;
      out = true;
      return true;
    }
    if (size_ - pos_ >= 5U && cursor[0] == 'f' && cursor[1] == 'a' &&
        cursor[2] == 'l' && cursor[3] == 's' && cursor[4] == 'e') {
      pos_ += 5;
      out = false;
      return true;
    }
    return false;
  }

  [[gnu::always_inline]] inline bool try_null() noexcept {
    const char* const cursor = data_ + pos_;
    if (size_ - pos_ >= 4U && cursor[0] == 'n' && cursor[1] == 'u' &&
        cursor[2] == 'l' && cursor[3] == 'l') {
      pos_ += 4;
      return true;
    }
    return false;
  }

  // Finds the closing quote of a plain (unescaped) JSON string starting at
  // `start`. Valid UTF-8 is accepted without decoding; escapes, control bytes,
  // and (when enabled) invalid UTF-8 return false so the canonical scanner
  // reports the exact diagnostic.
  //
  // Short runs use word-at-a-time SWAR. Once a run exceeds the bounded
  // 64-byte SWAR prefix and at least 64 bytes of input remain, scanning moves
  // to reflect::simd::scan_plain_run (runtime-dispatched AVX2/SSE2/SWAR) with
  // identical stop-byte semantics. Runs shorter than that keep using SWAR so
  // the SIMD kernel's scalar tail never replaces faster word scans. The
  // out-of-line continuation keeps the short-string hot path unchanged.
  [[gnu::always_inline]] inline bool find_string_end(const char* start,
                                                     const char*& end_out) noexcept {
    const char* const base = data_;
    const char* const end = base + size_;
    const char* cursor = start;
    const char* segment_start = start;
    while (static_cast<std::size_t>(end - cursor) >= 8U) {
      std::uint64_t word = 0;
      std::memcpy(&word, cursor, 8);
      const std::uint64_t hit = special_string_bytes(word);
      if (hit == 0) {
        cursor += 8;
        if (static_cast<std::size_t>(cursor - segment_start) >= 64U &&
            static_cast<std::size_t>(end - cursor) >= 64U) {
          return find_string_end_simd(cursor, end_out);
        }
        continue;
      }
      cursor += static_cast<std::size_t>(std::countr_zero(hit)) / 8U;
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (!validate_utf8_) {
        if (byte < 0x80U) {
          return false;
        }
        do {
          ++cursor;
        } while (cursor < end &&
                 static_cast<unsigned char>(*cursor) >= 0x80U);
        segment_start = cursor;
        continue;
      }
      if (byte < 0x80U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
      segment_start = cursor;
    }
    while (cursor < end) {
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (byte < 0x80U) {
        ++cursor;
        continue;
      }
      if (!validate_utf8_) {
        ++cursor;
        continue;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
    }
    return false;
  }

  // Out-of-line continuation for strings that passed the bounded SWAR prefix.
  // The first segment starts in SIMD mode because the caller already scanned
  // 64 plain bytes; segments introduced after a UTF-8 sequence use a fresh
  // 64-byte SWAR prefix before dispatching to SIMD again.
  [[gnu::noinline]] bool find_string_end_simd(const char* start,
                                              const char*& end_out) noexcept {
    const char* const base = data_;
    const char* const end = base + size_;
    const std::string_view full{base, size_};
    const char* cursor = start;
    bool simd_segment = true;
    for (;;) {
      if (cursor >= end) {
        return false;
      }
      const char* const segment_start = cursor;
      bool special_found = false;
      if (simd_segment) {
        cursor = base + reflect::simd::scan_plain_run(
                            full, static_cast<std::size_t>(cursor - base));
        special_found = cursor < end;
      } else {
        while (static_cast<std::size_t>(end - cursor) >= 8U &&
               (static_cast<std::size_t>(cursor - segment_start) < 64U ||
                static_cast<std::size_t>(end - cursor) < 64U)) {
          std::uint64_t word = 0;
          std::memcpy(&word, cursor, 8);
          const std::uint64_t hit = special_string_bytes(word);
          if (hit != 0) {
            cursor += static_cast<std::size_t>(std::countr_zero(hit)) / 8U;
            special_found = true;
            break;
          }
          cursor += 8;
        }
        if (!special_found) {
          if (static_cast<std::size_t>(end - cursor) >= 64U) {
            cursor = base + reflect::simd::scan_plain_run(
                                full, static_cast<std::size_t>(cursor - base));
            special_found = cursor < end;
          } else {
            while (cursor < end) {
              const unsigned char byte =
                  static_cast<unsigned char>(*cursor);
              if (byte < 0x20U || byte >= 0x80U || byte == '"' ||
                  byte == '\\') {
                break;
              }
              ++cursor;
            }
            special_found = cursor < end;
          }
        }
      }
      if (!special_found) {
        return false;
      }
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (!validate_utf8_) {
        if (byte < 0x80U) {
          return false;
        }
        do {
          ++cursor;
        } while (cursor < end &&
                 static_cast<unsigned char>(*cursor) >= 0x80U);
        simd_segment = false;
        continue;
      }
      if (byte < 0x80U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
      simd_segment = false;
    }
  }

  [[gnu::always_inline]] inline bool read_plain_string(std::string_view& out) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const char* const base = data_;
    const char* const start = base + pos_ + 1;
    const char* stop = nullptr;
    if (!find_string_end(start, stop)) {
      return false;
    }
    out = std::string_view{start, static_cast<std::size_t>(stop - start)};
    pos_ = static_cast<std::size_t>(stop - base) + 1;
    return true;
  }

  [[gnu::always_inline]] inline bool read_uint(std::uint64_t& out, bool& negative) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const char* const base = data_;
    const char* const end = base + size_;
    const char* cursor = base + pos_;
    negative = false;
    if (*cursor == '-') {
      negative = true;
      ++cursor;
      if (cursor >= end) {
        return false;
      }
    }
    if (*cursor < '0' || *cursor > '9') {
      return false;
    }
    std::uint64_t value = 0;
    if (*cursor == '0') {
      ++cursor;
      if (cursor < end && *cursor >= '0' && *cursor <= '9') {
        return false;
      }
    } else {
      // Up to 19 decimal digits always fit in uint64_t. Twenty-digit tokens
      // (including UINT64_MAX) abort to the canonical parser.
      unsigned digits = 0;
      do {
        if (digits == 19U) {
          return false;
        }
        value = value * 10U + static_cast<unsigned>(*cursor - '0');
        ++digits;
        ++cursor;
      } while (cursor < end && *cursor >= '0' && *cursor <= '9');
    }
    if (cursor < end) {
      const char next = *cursor;
      if (next == '.' || next == 'e' || next == 'E') {
        return false;
      }
    }
    out = value;
    pos_ = static_cast<std::size_t>(cursor - base);
    return true;
  }

  [[gnu::always_inline]] inline bool read_i64(std::int64_t& out) noexcept {
    std::uint64_t magnitude = 0;
    bool negative = false;
    if (!read_uint(magnitude, negative)) {
      return false;
    }
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    if (negative) {
      if (magnitude > negative_limit) {
        return false;
      }
      out = magnitude == negative_limit
                ? std::numeric_limits<std::int64_t>::min()
                : -static_cast<std::int64_t>(magnitude);
      return true;
    }
    if (magnitude > positive_limit) {
      return false;
    }
    out = static_cast<std::int64_t>(magnitude);
    return true;
  }

  [[gnu::always_inline]] inline bool read_double(double& out) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const char* const base = data_;
    const char* const end = base + size_;
    const char* cursor = base + pos_;
    bool negative = false;
    if (*cursor == '-') {
      negative = true;
      ++cursor;
      if (cursor >= end) {
        return false;
      }
    }
    if (*cursor < '0' || *cursor > '9') {
      return false;
    }
    std::uint64_t mantissa = 0;
    unsigned significant = 0;
    unsigned fraction_digits = 0;
    bool any_nonzero = false;
    if (*cursor == '0') {
      ++cursor;
      if (cursor < end && *cursor >= '0' && *cursor <= '9') {
        return false;
      }
    } else {
      do {
        if (significant >= 15U) {
          return false;
        }
        const unsigned digit = static_cast<unsigned>(*cursor - '0');
        mantissa = mantissa * 10U + digit;
        ++significant;
        any_nonzero = true;
        ++cursor;
      } while (cursor < end && *cursor >= '0' && *cursor <= '9');
    }
    if (cursor < end && *cursor == '.') {
      ++cursor;
      if (cursor >= end || *cursor < '0' || *cursor > '9') {
        return false;
      }
      do {
        const unsigned digit = static_cast<unsigned>(*cursor - '0');
        if (fraction_digits >= 100000) {
          return false;
        }
        ++fraction_digits;
        if (digit != 0 || any_nonzero) {
          if (significant >= 15U) {
            return false;
          }
          mantissa = mantissa * 10U + digit;
          ++significant;
          any_nonzero = true;
        }
        ++cursor;
      } while (cursor < end && *cursor >= '0' && *cursor <= '9');
    }
    int exponent = 0;
    if (cursor < end && (*cursor == 'e' || *cursor == 'E')) {
      ++cursor;
      bool exponent_negative = false;
      if (cursor < end && (*cursor == '+' || *cursor == '-')) {
        exponent_negative = *cursor == '-';
        ++cursor;
      }
      if (cursor >= end || *cursor < '0' || *cursor > '9') {
        return false;
      }
      int magnitude = 0;
      while (cursor < end && *cursor >= '0' && *cursor <= '9') {
        if (magnitude > 100000) {
          return false;
        }
        magnitude = magnitude * 10 + static_cast<int>(*cursor - '0');
        ++cursor;
      }
      if (magnitude > 100022) {
        return false;
      }
      exponent = exponent_negative ? -magnitude : magnitude;
    }
    if (cursor < end) {
      const char next = *cursor;
      if (next == '.' || next == 'e' || next == 'E' ||
          (next >= '0' && next <= '9')) {
        return false;
      }
    }
    if (!any_nonzero) {
      out = negative ? -0.0 : 0.0;
      pos_ = static_cast<std::size_t>(cursor - base);
      return true;
    }
    const int power = exponent - static_cast<int>(fraction_digits);
    double value = 0.0;
    if (power >= -22 && power <= 22) {
      value = static_cast<double>(mantissa);
      if (power > 0) {
        value *= decimal_powers_of_ten[power];
      } else if (power < 0) {
        value /= decimal_powers_of_ten[-power];
      }
    } else if (!eisel_lemire_to_double(mantissa, power, value)) {
      return false;
    }
    out = negative ? -value : value;
    pos_ = static_cast<std::size_t>(cursor - base);
    return true;
  }
  [[gnu::always_inline]] inline static bool same_bytes(std::string_view left,
                         std::string_view right) noexcept {
    return left.size() == right.size() &&
           (left.empty() ||
            bytes_equal(left.data(), right.data(), left.size()));
  }



  [[gnu::always_inline]] inline bool match_key(std::string_view expected) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const char* const base = data_;
    const char* const start = base + pos_ + 1;
    const char* stop = nullptr;
    if (!find_string_end(start, stop)) {
      return false;
    }
    const std::size_t length = static_cast<std::size_t>(stop - start);
    if (length != expected.size() ||
        (length != 0 && !bytes_equal(start, expected.data(), length))) {
      return false;
    }
    pos_ = static_cast<std::size_t>(stop - base) + 1;
    return true;
  }

  template <class T, class Tuple, std::size_t... Index>
  [[gnu::always_inline]] inline bool parse_struct(T& out, const Tuple& descriptors,
                    std::index_sequence<Index...>) {
    if (!consume('{')) {
      return false;
    }
    bool ok = true;
    bool first = true;
    auto parse_field = [&](auto constant) {
      constexpr std::size_t FieldIndex = decltype(constant)::value;
      if (!ok) {
        return;
      }
        if (!first) {
        if (pos_ >= size_ || data_[pos_] != ',') {
          ok = false;
          return;
        }
        ++pos_;
          }
      first = false;
      const auto& descriptor = std::get<FieldIndex>(descriptors);
      if (!match_key(descriptor.name)) {
        ok = false;
        return;
      }
      if (!consume(':')) {
        ok = false;
        return;
      }
      if (!parse_value(out.*(descriptor.member))) {
        ok = false;
        return;
      }
    };
    for_each_index<sizeof...(Index)>(parse_field);
    if (!ok) {
      return false;
    }
    if (pos_ >= size_ || data_[pos_] != '}') {
      return false;
    }
    ++pos_;
    return true;
  }

  template <class T, std::size_t... Index>
  [[gnu::always_inline]] inline bool parse_fixed(T& out, std::index_sequence<Index...>) {
    if (!consume('[')) {
      return false;
    }
    if constexpr (sizeof...(Index) == 0) {
        if (pos_ >= size_ || data_[pos_] != ']') {
        return false;
      }
      ++pos_;
      return true;
    } else {
      bool ok = true;
      bool first = true;
      auto parse_element = [&](auto constant) {
        constexpr std::size_t ElementIndex = decltype(constant)::value;
        if (!ok) {
          return;
        }
        if (!first) {
                if (pos_ >= size_ || data_[pos_] != ',') {
            ok = false;
            return;
          }
          ++pos_;
        }
        first = false;
        if (!parse_value(std::get<ElementIndex>(out))) {
          ok = false;
          return;
        }
      };
      for_each_index<sizeof...(Index)>(parse_element);
      if (!ok) {
        return false;
      }
        if (pos_ >= size_ || data_[pos_] != ']') {
        return false;
      }
      ++pos_;
      return true;
    }
  }

  template <class T>
  [[gnu::always_inline]] inline bool parse_vector(T& out) {
    using element_type = typename vector_traits<T>::value_type;
    out.clear();
    if (!consume('[')) {
      return false;
    }
    if (!enter()) {
      return false;
    }
    if (pos_ < size_ && data_[pos_] == ']') {
      ++pos_;
      leave();
      return true;
    }
    if (depth_ == 1) {
      std::size_t estimate = size_ / 32U + 8U;
      if (estimate > (1U << 20U)) {
        estimate = 1U << 20U;
      }
      out.reserve(estimate);
    }
    for (;;) {
      if constexpr (std::is_same_v<element_type, bool>) {
        bool element = false;
        if (!parse_value(element)) {
          return false;
        }
        out.push_back(element);
      } else {
        out.emplace_back();
        if (!parse_value(out.back())) {
          return false;
        }
      }
        if (pos_ >= size_) {
        return false;
      }
      const char separator = data_[pos_];
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        leave();
        return true;
      }
      return false;
    }
  }

  template <class T>
  [[gnu::always_inline]] inline bool parse_map(T& out) {
    using key_type = typename map_traits<T>::key_type;
    if constexpr (!is_string_key_v<key_type> ||
                  !std::is_same_v<bare_t<key_type>, std::string>) {
      return false;
    } else {
      out.clear();
      if (!consume('{')) {
        return false;
      }
      if (!enter()) {
        return false;
      }
        if (pos_ < size_ && data_[pos_] == '}') {
        ++pos_;
        leave();
        return true;
      }
      for (;;) {
            std::string_view key_text;
        if (!read_plain_string(key_text)) {
          return false;
        }
        if (!consume(':')) {
          return false;
        }
        std::string key{key_text};
        if (out.find(key) != out.end()) {
          return false;
        }
        const auto [entry, inserted] = out.try_emplace(std::move(key));
        static_cast<void>(inserted);
        if (!parse_value(entry->second)) {
          return false;
        }
            if (pos_ >= size_) {
          return false;
        }
        const char separator = data_[pos_];
        if (separator == ',') {
          ++pos_;
          continue;
        }
        if (separator == '}') {
          ++pos_;
          leave();
          return true;
        }
        return false;
      }
    }
  }

  template <class E>
  [[gnu::always_inline]] inline bool parse_enum(E& out) {
    if constexpr (has_enum_table<E>) {
      std::string_view text;
      if (!read_plain_string(text)) {
        return false;
      }
      const auto& entries = enum_table<E>();
      bool found = false;
      E value{};
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.name == text
                  ? (value = entry.value, found = true)
                  : false),
             ...);
          },
          entries);
      if (!found) {
        return false;
      }
      out = value;
      return true;
    } else {
      using underlying = std::underlying_type_t<E>;
      underlying raw{};
      if (!parse_value(raw)) {
        return false;
      }
      out = static_cast<E>(raw);
      return true;
    }
  }

  template <class T>
  [[gnu::always_inline]] inline bool parse_optional(T& out) {
    if (try_null()) {
      out = std::nullopt;
      return true;
    }
    out.emplace();
    return parse_value(*out);
  }

  template <class T>
  [[gnu::always_inline]] inline bool parse_value(T& out) {
    using bare = bare_t<T>;
    if constexpr (std::is_same_v<bare, bool>) {
      return read_bool(out);
    } else if constexpr (std::is_integral_v<bare>) {
      std::uint64_t magnitude = 0;
      bool negative = false;
      if (!read_uint(magnitude, negative)) {
        return false;
      }
      if constexpr (std::is_unsigned_v<bare>) {
        if (negative && magnitude != 0) {
          return false;
        }
        if (magnitude >
            static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
          return false;
        }
        out = static_cast<T>(magnitude);
        return true;
      } else {
        constexpr std::uint64_t positive_limit = static_cast<std::uint64_t>(
            std::numeric_limits<std::int64_t>::max());
        constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
        std::int64_t value = 0;
        if (negative) {
          if (magnitude > negative_limit) {
            return false;
          }
          value = magnitude == negative_limit
                      ? std::numeric_limits<std::int64_t>::min()
                      : -static_cast<std::int64_t>(magnitude);
        } else {
          if (magnitude > positive_limit) {
            return false;
          }
          value = static_cast<std::int64_t>(magnitude);
        }
        if (value < static_cast<std::int64_t>(
                        std::numeric_limits<bare>::min()) ||
            value > static_cast<std::int64_t>(
                        std::numeric_limits<bare>::max())) {
          return false;
        }
        out = static_cast<T>(value);
        return true;
      }
    } else if constexpr (std::is_floating_point_v<bare>) {
      double value = 0.0;
      if (!read_double(value) || !std::isfinite(value)) {
        return false;
      }
      const bare narrowed = static_cast<bare>(value);
      if (!std::isfinite(static_cast<double>(narrowed))) {
        return false;
      }
      out = narrowed;
      return true;
    } else if constexpr (std::is_same_v<bare, std::string>) {
      std::string_view text;
      if (!read_plain_string(text)) {
        return false;
      }
      out.assign(text.data(), text.size());
      return true;
    } else if constexpr (std::is_same_v<bare, std::string_view>) {
      return false;
    } else if constexpr (is_optional_v<bare>) {
      return parse_optional(out);
    } else if constexpr (is_vector_v<bare>) {
      return parse_vector(out);
    } else if constexpr (is_fixed_sequence_v<bare>) {
      if (!enter()) {
        return false;
      }
      const bool parsed = parse_fixed(
          out, std::make_index_sequence<std::tuple_size_v<bare>>{});
      if (!parsed) {
        return false;
      }
      leave();
      return true;
    } else if constexpr (is_map_v<bare>) {
      return parse_map(out);
    } else if constexpr (std::is_enum_v<bare>) {
      return parse_enum(out);
    } else if constexpr (has_bases<bare>) {
      // Inherited types always take the full scanner path so base fields are
      // never dropped by this plain-ASCII shortcut.
      return false;
    } else if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      constexpr std::size_t field_count =
          std::tuple_size_v<descriptors_type>;
      if constexpr (field_count <= 16) {
        if (!enter()) {
          return false;
        }
        const auto& descriptors = reflect_fields(out);
        if (!parse_struct(out, descriptors,
                          std::make_index_sequence<field_count>{})) {
          return false;
        }
        leave();
        return true;
      } else {
        return false;
      }
    } else {
      return false;
    }
  }

  const char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t pos_ = 0;
  std::size_t max_depth_ = 0;
  std::size_t depth_ = 0;
  bool validate_utf8_ = true;
};

template <class T>
bool direct_parse(std::string_view input,
                  const engine::format::parse_options& options, T& out);

}  // namespace detail

using detail::token_is_container;
using detail::token_is_string;

// Convenience alias so callers may write `using reflect::json::ondemand::field`.
template <class T>
using field = reflect::engine::field<T>;

template <class T>
using base = reflect::engine::base<T>;

template <class T>
using base_descriptor = reflect::engine::base_descriptor<T>;

template <class E>
using enum_entry = reflect::engine::enum_entry<E>;

class document {
 public:
  document() = default;
  document(document&& other) noexcept
      : input_(other.input_),
        index_(std::move(other.index_)),
        decoded_cache_(std::move(other.decoded_cache_)),
        decoded_table_(std::move(other.decoded_table_)),
        duplicate_policy_(other.duplicate_policy_),
        validate_utf8_(other.validate_utf8_),
        lookup_cache_(std::move(other.lookup_cache_)),
        lookup_cache_next_(other.lookup_cache_next_),
        position_cache_(std::move(other.position_cache_)),
        position_cache_next_(other.position_cache_next_) {
    refresh_token_view();
    other.tokens_ = nullptr;
    other.token_count_ = 0;
  }
  document& operator=(document&& other) noexcept {
    if (this != &other) {
      input_ = other.input_;
      index_ = std::move(other.index_);
      decoded_cache_ = std::move(other.decoded_cache_);
      decoded_table_ = std::move(other.decoded_table_);
      duplicate_policy_ = other.duplicate_policy_;
      validate_utf8_ = other.validate_utf8_;
      lookup_cache_ = std::move(other.lookup_cache_);
      lookup_cache_next_ = other.lookup_cache_next_;
      position_cache_ = std::move(other.position_cache_);
      position_cache_next_ = other.position_cache_next_;
      refresh_token_view();
      other.tokens_ = nullptr;
      other.token_count_ = 0;
    }
    return *this;
  }
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  // Validate the full input and build a compact structural tape. No DOM
  // nodes or unescaped string copies are allocated.
  static engine::result<document> parse(
      std::string_view input,
      const engine::format::parse_options& options = {});

  // Internal: used by owning_document after moving its backing storage.
  void rebind_input(std::string_view input) noexcept { input_ = input; }

  std::string_view input() const noexcept { return input_; }
  std::size_t size() const noexcept { return input_.size(); }
  bool empty() const noexcept { return input_.empty(); }
  bool valid() const noexcept { return token_count_ != 0; }

  value root() const noexcept;
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  value at(std::string_view pointer) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;

  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept { return raw(); }
  std::string to_debug_string() const;
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept {
    const std::optional<reflect::json::ondemand::number_type> classification =
        number_type();
    return classification.has_value() && *classification == expected;
  }
  bool is_scalar() const noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  std::size_t count_elements() const noexcept;
  std::size_t current_depth() const noexcept;
  const char* current_location() const noexcept;
  // Root-container and raw-string handles. These mirror value/owning_document
  // and report the same errors as the corresponding root() call.
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;
  // Stateful lookup cursor over the root value; see object_lookup.
  object_lookup lookup() const noexcept;
  // Order-insensitive root-object lookups; aliases of root().find().
  std::optional<value> find_field(std::string_view key) const noexcept;
  std::optional<value> find_field_unordered(std::string_view key) const
      noexcept;
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field_unordered(const char (&key)[N]) const
      noexcept;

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

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    if constexpr (N == 1) {
      return get<T>(std::string_view{});
    } else {
      return get<T>(std::string_view{key, N - 1});
    }
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

  engine::format::duplicate_keys duplicate_policy() const noexcept {
    return duplicate_policy_;
  }

  const scanner::structural_index& index() const noexcept { return index_; }
  std::size_t token_count() const noexcept { return token_count_; }

 private:
  friend class value;
  friend class raw_json_string;
  friend class array_view;
  friend class object_view;
  friend class owning_document;
  friend struct detail::value_access;

  void refresh_token_view() noexcept {
    const std::vector<scanner::token>& tokens = index_.tokens();
    token_count_ = tokens.size();
    tokens_ = token_count_ == 0 ? nullptr : tokens.data();
  }

  const scanner::token* token_at(std::uint32_t token_index) const noexcept {
    if (token_index >= token_count_) {
      return nullptr;
    }
    return tokens_ + token_index;
  }

  std::string_view slice(const scanner::token& item) const noexcept {
    return std::string_view{input_.data() + item.begin,
                            static_cast<std::size_t>(item.end - item.begin)};
  }

  std::string_view decode_token(const scanner::token& item) const noexcept;
  std::string_view string_content(const scanner::token& item) const;

  static constexpr std::uint32_t no_cache_token = 0xFFFFFFFFU;
  static constexpr std::uint32_t cache_slots = 4U;
  // Exact arity cutoff: below this member count a direct tape scan is cheaper
  // than building a per-object lookup index.
  static constexpr std::uint32_t lookup_cache_min_members = 8U;
  // Low positional indices are reached in O(index) direct skips without
  // allocating a cache slot, which keeps one-shot indexing allocation-free.
  static constexpr std::uint32_t position_cache_min_index = 4U;
  static constexpr std::uint32_t position_cache_inline = 8U;

  struct lookup_cache_entry {
    std::uint32_t hash = 0;
    std::uint32_t key_token = 0;
  };
  struct lookup_cache_slot {
    std::uint32_t object_token = no_cache_token;
    std::vector<lookup_cache_entry> table;
  };
  struct position_cache_slot {
    std::uint32_t container_token = no_cache_token;
    std::array<std::uint32_t, position_cache_inline> inline_tokens{};
    std::uint32_t inline_size = 0;
    std::vector<std::uint32_t> overflow_tokens;

    void reset() noexcept {
      container_token = no_cache_token;
      inline_size = 0;
      overflow_tokens.clear();
    }
    std::size_t size() const noexcept {
      return overflow_tokens.empty()
                 ? static_cast<std::size_t>(inline_size)
                 : static_cast<std::size_t>(position_cache_inline) +
                       overflow_tokens.size();
    }
    std::uint32_t at(std::size_t index) const noexcept {
      return index < position_cache_inline
                 ? inline_tokens[index]
                 : overflow_tokens[index - position_cache_inline];
    }
    std::uint32_t back() const noexcept { return at(size() - 1U); }
    bool push(std::uint32_t token, std::size_t target_index) {
      if (overflow_tokens.empty() &&
          inline_size < position_cache_inline) {
        inline_tokens[inline_size] = token;
        ++inline_size;
        return true;
      }
      if (overflow_tokens.empty()) {
        overflow_tokens.reserve(target_index + 1U - position_cache_inline);
      }
      overflow_tokens.push_back(token);
      return true;
    }
  };
  // Per-cache spin locks guard the mutable lazy caches reached from const
  // accessors. Lock order is lookup_cache_lock_ -> decode_cache_lock_;
  // decode and positional paths never acquire a second lock, so cache
  // rebuilds that decode escaped keys cannot deadlock or recurse.
  struct cache_guard {
    explicit cache_guard(std::atomic_flag& target) noexcept : flag(target) {
      while (flag.test_and_set(std::memory_order_acquire)) {
      }
    }
    ~cache_guard() noexcept { flag.clear(std::memory_order_release); }
    cache_guard(const cache_guard&) = delete;
    cache_guard& operator=(const cache_guard&) = delete;
    std::atomic_flag& flag;
  };

  bool lookup_cache_matches(std::uint32_t key_token_index,
                            const char* key_data,
                            std::size_t key_size) const noexcept;
  bool lookup_cache_rebuild(lookup_cache_slot& slot,
                            const scanner::token& object,
                            std::uint32_t object_index) const noexcept;
  bool lookup_cached(const scanner::token& object, std::uint32_t object_index,
                     const char* key_data, std::size_t key_size,
                     value& out) const noexcept;
  bool lookup_cached_impl(const scanner::token& object,
                          std::uint32_t object_index, const char* key_data,
                          std::size_t key_size, value& out) const noexcept;
  bool locate_child_cached(const scanner::token& container,
                           std::uint32_t container_index,
                           std::size_t target_index, bool object_keys,
                           std::uint32_t& out_token) const noexcept;
  bool locate_child_cached_impl(const scanner::token& container,
                                std::uint32_t container_index,
                                std::size_t target_index, bool object_keys,
                                std::uint32_t& out_token) const noexcept;
  bool locate_child_direct(const scanner::token& container,
                           std::uint32_t container_index,
                           std::size_t target_index, bool object_keys,
                           std::uint32_t& out_token) const noexcept;

  std::string_view input_;
  scanner::structural_index index_;
  const scanner::token* tokens_ = nullptr;
  std::size_t token_count_ = 0;
  struct decoded_entry {
    std::uint32_t begin = 0;
    std::string text;
  };
  // Stable per-token decoded-string cache (references survive rehash).
  // Entries live in a deque so stored text addresses stay stable when the
  // cache grows; decoded_table_ is an open-addressing index into it. The
  // deque is created lazily so documents without escaped strings avoid its
  // startup allocations.
  mutable std::optional<std::deque<decoded_entry>> decoded_cache_;
  mutable std::vector<std::uint32_t> decoded_table_;
  engine::format::duplicate_keys duplicate_policy_ =
      engine::format::duplicate_keys::last_wins;
  bool validate_utf8_ = true;
  // Small deterministic caches used by lookups and positional access. They
  // only hold token indices and key hashes, so document moves and input
  // rebinding never invalidate them. Exact byte comparisons and the
  // duplicate policy remain authoritative on every probe. Cache mutation is
  // synchronized per cache so concurrent const readers may share a document;
  // the locks are initialized clear by the destination on moves, which
  // require exclusive access.
  mutable std::atomic_flag decode_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::atomic_flag lookup_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::atomic_flag position_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::array<lookup_cache_slot, cache_slots> lookup_cache_;
  mutable std::uint32_t lookup_cache_next_ = 0;
  mutable std::array<position_cache_slot, cache_slots> position_cache_;
  mutable std::uint32_t position_cache_next_ = 0;
};

// Raw string token handle with both raw (still escaped) and decoded views.
// Born from value::get_raw_json_string(). The handle borrows the live
// document exactly like value; decoded views remain valid until the document
// is destroyed or moved. Raw views point into the caller-owned input.
class raw_json_string {
 public:
  raw_json_string() noexcept = default;

  bool valid() const noexcept;
  bool is_escaped() const noexcept;
  bool empty() const noexcept;
  std::size_t size() const noexcept;

  // Bytes between the quotes without decoding; valid JSON escapes remain.
  std::string_view raw() const noexcept;
  // Decoded UTF-8 content. Escaped strings are decoded once and cached by
  // the owning document, so the returned view stays stable.
  std::string_view value() const noexcept;
  std::string_view unescape() const noexcept { return value(); }

  bool operator==(std::string_view other) const noexcept {
    return value() == other;
  }

 private:
  friend class value;
  friend class document;
  raw_json_string(const document* doc,
                  const scanner::token* token) noexcept
      : doc_(doc), token_(token) {}

  const document* doc_ = nullptr;
  const scanner::token* token_ = nullptr;
};

class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept
      : doc_(doc),
        token_(doc == nullptr ? nullptr : doc->token_at(token_index)) {}
  value(const document* doc, const scanner::token* token) noexcept
      : doc_(doc), token_(token) {}

  bool valid() const noexcept { return token() != nullptr; }
  bool failed() const noexcept { return !valid(); }
  std::size_t offset() const noexcept;
  std::string_view source() const noexcept;
  // Pointer to the first byte of this value in the input, or nullptr when
  // the value is invalid.
  const char* current_location() const noexcept;

  engine::kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  // True for null, boolean, number, and string values; false for arrays,
  // objects, and invalid handles.
  bool is_scalar() const noexcept;

  // Exact numeric range classification. Returns nullopt for non-numbers.
  // See number_type for the contract; legacy is_int64()/is_double() keep
  // their historical behavior where integers above INT64_MAX count as double.
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  // Nesting depth of this value relative to the document root (root is 0).
  // Computed from the compact tape in document order: complete subtrees that
  // do not contain this value are skipped through subtree_end, so the cost is
  // O(ancestors + siblings before this value), not a full subtree walk.
  std::size_t current_depth() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;
  array_view as_array() const noexcept;
  object_view as_object() const noexcept;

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
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;

  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept { return raw(); }
  std::string_view raw_string() const noexcept;
  std::string_view raw_json_token() const noexcept { return raw(); }
  // Diagnostic rendering: "<invalid>" for failed handles, JSON literal text
  // for scalars and strings, and "<array count=N>"/"<object count=N>" for
  // containers. Stable and allocation-light for logs and test failures.
  std::string to_debug_string() const;

  std::size_t size() const noexcept;
  // Alias of size(): container arity, 0 for scalars.
  std::size_t count_elements() const noexcept { return size(); }
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept {
    if constexpr (N == 1) {
      return (*this)[std::string_view{}];
    } else {
      return find_key_scan<N - 1>(key, N - 1);
    }
  }
  value operator[](std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I element_index) const noexcept {
    return (*this)[static_cast<std::size_t>(element_index)];
  }
  value at(std::string_view pointer) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept {
    return at(pointer);
  }
  std::string_view key_at(std::size_t member_index) const noexcept;
  // Stateless order-insensitive lookups. Both scan the whole object and honor
  // the document duplicate_keys policy: first_wins returns the first match,
  // last_wins returns the last, and reject is rejected at parse time.
  // find_field and find_field_unordered are interchangeable aliases for
  // find(); they exist for callers migrating from streaming interfaces.
  std::optional<value> find(std::string_view key) const noexcept;
  std::optional<value> find_field(std::string_view key) const noexcept {
    return find(key);
  }
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept {
    return find(key);
  }
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept {
    value found = (*this)[key];
    if (!found.valid()) {
      return std::nullopt;
    }
    return found;
  }
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept {
    return find_field(key);
  }
  // Stateful ordered/unordered key lookup cursor over this object value.
  // See object_lookup for progression, rewind, duplicate, and error rules.
  object_lookup lookup() const noexcept;
  // Values are immutable stateless handles; reset() is a documented no-op
  // provided for interface parity with streaming parsers.
  void reset() noexcept {}

  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    if constexpr (N == 1) {
      return get<T>(std::string_view{});
    } else {
      return get<T>(std::string_view{key, N - 1});
    }
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

 private:
  friend class document;
  friend class array_view;
  friend class object_view;
  friend class raw_json_string;
  friend struct member_view;
  friend struct detail::value_access;

  const scanner::token* token() const noexcept;
  template <std::size_t FixedSize>
  value find_key_scan(const char* key_data, std::size_t key_size) const
      noexcept;

  const document* doc_ = nullptr;
  const scanner::token* token_ = nullptr;
};

namespace detail {

// Raw access to the owning document and its structural tape. Used by the
// typed extraction loops to avoid repeated bounds checks and value wrapping.
struct value_access {
  static const document* doc_of(const value& input) noexcept {
    return input.doc_;
  }

  static std::uint32_t index_of(const value& input) noexcept {
    if (input.doc_ == nullptr || input.token_ == nullptr) {
      return 0;
    }
    const scanner::token* const base = input.doc_->tokens_;
    return static_cast<std::uint32_t>(input.token_ - base);
  }

  static std::uint32_t token_count(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.token_count_);
  }

  static const scanner::token* token_data(const document& doc) noexcept {
    return doc.tokens_;
  }

  static std::string_view input_of(const document& doc) noexcept {
    return doc.input_;
  }

  static const char* input_data(const document& doc) noexcept {
    return doc.input_.data();
  }

  static const scanner::token* token_data_of(const document& doc) noexcept {
    return doc.tokens_;
  }

  static std::uint32_t token_size_of(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.token_count_);
  }

  static std::string_view slice_of(const document& doc,
                                   const scanner::token& item) noexcept {
    return std::string_view{doc.input_.data() + item.begin,
                            static_cast<std::size_t>(item.end - item.begin)};
  }

  static std::string_view content_of(const document& doc,
                                     const scanner::token& item) {
    return doc.string_content(item);
  }

  static engine::format::duplicate_keys policy_of(const document& doc) noexcept {
    return doc.duplicate_policy_;
  }
};

[[nodiscard]] inline std::unexpected<engine::error> fail_on(
    const value& input, engine::error_code code, std::string message,
    std::string path = {}) {
  engine::error out{input.offset(), std::move(message), code, 0, 0,
                    std::move(path)};
  engine::locate_error(input.source(), out);
  return std::unexpected<engine::error>{std::move(out)};
}

template <class Int>
inline engine::result<Int> narrow_signed_integer(
    const value& input, engine::result<std::int64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw < static_cast<std::int64_t>(std::numeric_limits<Int>::min()) ||
      *raw > static_cast<std::int64_t>(std::numeric_limits<Int>::max())) {
    return fail_on(input, engine::error_code::out_of_range,
                   "integer out of range");
  }
  return static_cast<Int>(*raw);
}

template <class Int>
inline engine::result<Int> narrow_unsigned_integer(
    const value& input, engine::result<std::uint64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw >
      static_cast<std::uint64_t>(std::numeric_limits<Int>::max())) {
    return fail_on(input, engine::error_code::out_of_range,
                   "integer out of range");
  }
  return static_cast<Int>(*raw);
}

}  // namespace detail

struct member_view {
  std::string_view key;
  reflect::json::ondemand::value value;
};

class array_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    value operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return doc_ == other.doc_ && current_ == other.current_ &&
             end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class array_view;
    iterator(const document* doc, const scanner::token* current,
             const scanner::token* end) noexcept
        : doc_(doc), current_(current), end_(end) {}
    const document* doc_ = nullptr;
    const scanner::token* current_ = nullptr;
    const scanner::token* end_ = nullptr;
  };

  array_view() noexcept = default;
  iterator begin() const noexcept {
    return iterator(doc_, first_, end_);
  }
  iterator end() const noexcept { return iterator(doc_, end_, end_); }
  std::size_t size() const noexcept { return count_; }
  std::size_t count_elements() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }

 private:
  friend class value;
  array_view(const document* doc, const scanner::token* first,
             const scanner::token* end, std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  const scanner::token* first_ = nullptr;
  const scanner::token* end_ = nullptr;
  std::uint32_t count_ = 0;
};

class object_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    member_view operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return doc_ == other.doc_ && key_ == other.key_ && end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class object_view;
    iterator(const document* doc, const scanner::token* key,
             const scanner::token* end) noexcept
        : doc_(doc), key_(key), end_(end) {}
    const document* doc_ = nullptr;
    const scanner::token* key_ = nullptr;
    const scanner::token* end_ = nullptr;
  };

  object_view() noexcept = default;
  iterator begin() const noexcept {
    return iterator(doc_, first_, end_);
  }
  iterator end() const noexcept { return iterator(doc_, end_, end_); }
  std::size_t size() const noexcept { return count_; }
  std::size_t count_elements() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }

 private:
  friend class value;
  object_view(const document* doc, const scanner::token* first,
              const scanner::token* end, std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  const scanner::token* first_ = nullptr;
  const scanner::token* end_ = nullptr;
  std::uint32_t count_ = 0;
};

// Stateful lookup cursor over one validated on-demand object value.
//
// The cursor starts at the first member. find_field() scans forward only and
// never revisits consumed members; find_field_unordered() scans the remaining
// suffix first and rewinds only when the suffix has no match. Both compare
// decoded key bytes, return the first matching member in scan order, and
// advance the cursor past every examined member. Misses leave the cursor at
// the end; rewind()/reset() restore the first member. Copies have independent
// cursor state and share the immutable document.
class object_lookup {
 public:
  object_lookup() noexcept = default;
  explicit object_lookup(const value& object) noexcept;

  bool valid() const noexcept { return object_valid_; }
  bool is_object() const noexcept { return object_valid_; }
  std::size_t size() const noexcept { return count_; }
  std::size_t count_elements() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }
  // Member index of the next unread member; equals size() at end.
  std::size_t position() const noexcept { return position_; }
  bool at_end() const noexcept { return position_ >= count_; }

  // Rewind to the first member.
  void rewind() noexcept {
    cursor_ = first_;
    position_ = 0;
  }
  void reset() noexcept { rewind(); }

  // Ordered lookup: scan from the current cursor to the end; a key located
  // before the cursor is reported missing. Advances past the match or to end.
  engine::result<value> find_field(std::string_view key) noexcept {
    return find_field_impl<0>(key.data(), key.size(), false);
  }
  // Unordered lookup: scan the remaining suffix, and rewind to scan the
  // consumed prefix only when the suffix has no match.
  engine::result<value> find_field_unordered(std::string_view key) noexcept {
    return find_field_impl<0>(key.data(), key.size(), true);
  }
  template <std::size_t N>
  engine::result<value> find_field(const char (&key)[N]) noexcept {
    if constexpr (N == 1) {
      return find_field_impl<0>(key, 0, false);
    } else {
      return find_field_impl<N - 1>(key, N - 1, false);
    }
  }
  template <std::size_t N>
  engine::result<value> find_field_unordered(const char (&key)[N]) noexcept {
    if constexpr (N == 1) {
      return find_field_impl<0>(key, 0, true);
    } else {
      return find_field_impl<N - 1>(key, N - 1, true);
    }
  }

 private:
  template <std::size_t FixedSize>
  bool key_matches(const scanner::token& key_token, const char* key_data,
                   std::size_t key_size) const noexcept;
  void advance() noexcept;
  template <std::size_t FixedSize>
  engine::result<value> find_field_impl(const char* key_data,
                                        std::size_t key_size,
                                        bool unordered) noexcept;

  const document* doc_ = nullptr;
  const scanner::token* object_ = nullptr;
  const scanner::token* base_ = nullptr;
  const scanner::token* first_ = nullptr;
  const scanner::token* cursor_ = nullptr;
  const scanner::token* end_ = nullptr;
  const char* input_data_ = nullptr;
  std::uint32_t count_ = 0;
  std::uint32_t position_ = 0;
  bool object_valid_ = false;
};

class owning_document {
 public:
  owning_document() = default;
  owning_document(const owning_document&) = delete;
  owning_document& operator=(const owning_document&) = delete;
  owning_document(owning_document&& other) noexcept
      : storage_(std::move(other.storage_)),
        document_(std::move(other.document_)) {
    document_.rebind_input(storage_);
  }
  owning_document& operator=(owning_document&& other) noexcept {
    if (this != &other) {
      storage_ = std::move(other.storage_);
      document_ = std::move(other.document_);
      document_.rebind_input(storage_);
    }
    return *this;
  }

  std::string_view input() const noexcept { return storage_; }
  std::size_t size() const noexcept { return storage_.size(); }
  bool empty() const noexcept { return storage_.empty(); }
  value root() const noexcept { return document_.root(); }
  value operator[](std::string_view key) const noexcept {
    return document_[key];
  }
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept {
    return document_[key];
  }
  value operator[](std::size_t index) const noexcept {
    return document_[index];
  }
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept {
    return document_[static_cast<std::size_t>(index)];
  }
  value at(std::string_view pointer) const noexcept {
    return document_.at(pointer);
  }
  value at_pointer(std::string_view pointer) const noexcept {
    return document_.at(pointer);
  }
  bool contains(std::string_view key) const noexcept {
    return document_.contains(key);
  }
  std::optional<value> find_field(std::string_view key) const noexcept {
    return document_.root().find_field(key);
  }
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept {
    return document_.root().find_field(key);
  }
  object_lookup lookup() const noexcept;
  engine::kind type() const noexcept { return document_.type(); }
  std::string_view raw() const noexcept { return document_.raw(); }
  std::string_view raw_json() const noexcept { return document_.raw(); }
  std::string to_debug_string() const {
    return document_.to_debug_string();
  }
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept {
    return document_.number_type();
  }
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return document_.number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept {
    return document_.is_number_type(expected);
  }
  bool is_scalar() const noexcept { return document_.is_scalar(); }
  bool is_integer() const noexcept { return document_.is_integer(); }
  bool is_negative() const noexcept { return document_.is_negative(); }
  std::size_t count_elements() const noexcept {
    return document_.count_elements();
  }
  std::size_t current_depth() const noexcept {
    return document_.current_depth();
  }
  const char* current_location() const noexcept {
    return document_.current_location();
  }
  engine::result<std::string_view> get_string() const {
    return document_.get_string();
  }
  engine::result<std::int64_t> get_int64() const {
    return document_.get_int64();
  }
  engine::result<std::int32_t> get_int32() const {
    return document_.get_int32();
  }
  engine::result<std::int16_t> get_int16() const {
    return document_.get_int16();
  }
  engine::result<std::int8_t> get_int8() const {
    return document_.get_int8();
  }
  engine::result<std::uint64_t> get_uint64() const {
    return document_.get_uint64();
  }
  engine::result<std::uint32_t> get_uint32() const {
    return document_.get_uint32();
  }
  engine::result<std::uint16_t> get_uint16() const {
    return document_.get_uint16();
  }
  engine::result<std::uint8_t> get_uint8() const {
    return document_.get_uint8();
  }
  engine::result<double> get_double() const { return document_.get_double(); }
  engine::result<bool> get_bool() const { return document_.get_bool(); }
  engine::result<raw_json_string> get_raw_json_string() const {
    return document_.root().get_raw_json_string();
  }
  engine::result<array_view> get_array() const noexcept {
    return document_.root().get_array();
  }
  engine::result<object_view> get_object() const noexcept {
    return document_.root().get_object();
  }
  template <class T>
  engine::result<T> get() const {
    return document_.template get<T>();
  }
  template <class T>
  engine::result<T> get(std::string_view key) const {
    return document_.template get<T>(key);
  }
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    return document_.template get<T>(key);
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const {
    return document_.template get_path<T>(pointer);
  }
  template <class T>
  engine::result<T> to() const {
    return document_.template get<T>();
  }
  const document& as_document() const noexcept { return document_; }
  document& as_document() noexcept { return document_; }

 private:
  friend engine::result<owning_document> parse_owning(std::string input);
  friend engine::result<owning_document> parse_owning(
      std::string input, const engine::format::parse_options& options);
  std::string storage_;
  document document_;
};

// ---------------------------------------------------------------------------
// raw_json_string definitions

inline bool raw_json_string::valid() const noexcept {
  return doc_ != nullptr && token_ != nullptr && token_is_string(*token_);
}

inline bool raw_json_string::is_escaped() const noexcept {
  return doc_ != nullptr && token_ != nullptr &&
         token_->kind == scanner::token_kind::string_escaped;
}

inline std::string_view raw_json_string::raw() const noexcept {
  if (doc_ == nullptr || token_ == nullptr || !token_is_string(*token_)) {
    return {};
  }
  return std::string_view{
      doc_->input_.data() + token_->begin + 1,
      static_cast<std::size_t>(token_->end - token_->begin - 2)};
}

inline std::string_view raw_json_string::value() const noexcept {
  if (doc_ == nullptr || token_ == nullptr || !token_is_string(*token_)) {
    return {};
  }
  return doc_->string_content(*token_);
}

inline bool raw_json_string::empty() const noexcept {
  return value().empty();
}

inline std::size_t raw_json_string::size() const noexcept {
  return value().size();
}

// ---------------------------------------------------------------------------
// value definitions

inline const scanner::token* value::token() const noexcept { return token_; }

inline std::size_t value::offset() const noexcept {
  const scanner::token* item = token();
  return item == nullptr ? 0 : static_cast<std::size_t>(item->begin);
}

inline std::string_view value::source() const noexcept {
  return doc_ == nullptr ? std::string_view{} : doc_->input_;
}

inline const char* value::current_location() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || doc_ == nullptr) {
    return nullptr;
  }
  return doc_->input_.data() + item->begin;
}

inline engine::kind value::type() const noexcept {
  // Failed lookups report null_value for historical compatibility while
  // is_null() stays false so invalid and explicit null remain distinguishable.
  const scanner::token* item = token();
  if (item == nullptr) {
    return engine::kind::null_value;
  }
  switch (item->kind) {
    case scanner::token_kind::null_value:
      return engine::kind::null_value;
    case scanner::token_kind::false_value:
    case scanner::token_kind::true_value:
      return engine::kind::boolean;
    case scanner::token_kind::number: {
      const std::string_view text = doc_->slice(*item);
      std::int64_t parsed = 0;
      if (!detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
        return engine::kind::floating;
      }
      return engine::kind::integer;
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

inline bool value::is_null() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::null_value;
}

inline bool value::is_bool() const noexcept {
  const scanner::token* item = token();
  return item != nullptr &&
         (item->kind == scanner::token_kind::true_value ||
          item->kind == scanner::token_kind::false_value);
}

inline bool value::is_int64() const noexcept {
  return type() == engine::kind::integer;
}

inline bool value::is_double() const noexcept {
  return type() == engine::kind::floating;
}

inline bool value::is_number() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::number;
}

inline bool value::is_string() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && token_is_string(*item);
}

inline bool value::is_array() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::array;
}

inline bool value::is_object() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::object;
}

inline bool value::is_scalar() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && !token_is_container(*item);
}

inline std::optional<reflect::json::ondemand::number_type>
value::number_type() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return std::nullopt;
  }
  return detail::classify_number_lexeme(doc_->slice(*item));
}

inline bool value::is_integer() const noexcept {
  const std::optional<reflect::json::ondemand::number_type> classification =
      number_type();
  return classification.has_value() &&
         *classification !=
             reflect::json::ondemand::number_type::floating_point;
}

inline bool value::is_negative() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number ||
      item->begin >= item->end || doc_ == nullptr) {
    return false;
  }
  return doc_->input_[item->begin] == '-';
}

inline bool value::is_number_type(
    reflect::json::ondemand::number_type expected) const noexcept {
  const std::optional<reflect::json::ondemand::number_type> classification =
      number_type();
  return classification.has_value() && *classification == expected;
}

inline std::size_t value::current_depth() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || doc_ == nullptr) {
    return 0;
  }
  const scanner::token* const base = doc_->tokens_;
  const std::size_t pointer_offset =
      static_cast<std::size_t>(item - base);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_ondemand_token_pointer_witness(
      doc_->token_count_, pointer_offset,
      reflect::sanitize::runtime::site_ondemand_token_pointer);
#endif
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(pointer_offset);
  if (self_index >= doc_->token_count_) {
    return 0;
  }
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc_->token_count_);
  const scanner::token* const tokens = base;
  std::size_t depth = 0;
  std::uint32_t position = 0;
  while (position < self_index) {
    const scanner::token& current = tokens[position];
    if (token_is_container(current)) {
      const std::uint32_t subtree_end = current.subtree_end;
      if (subtree_end > position + 1 && subtree_end <= token_total) {
        if (self_index < subtree_end) {
          ++depth;
          ++position;
          continue;
        }
        position = subtree_end;
        continue;
      }
    }
    ++position;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_ondemand_depth_walk_witness(
      doc_->token_count_, static_cast<std::size_t>(self_index), depth,
      reflect::sanitize::runtime::site_ondemand_depth_walk);
#endif
  return depth;
}

inline bool value::as_bool() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::true_value;
}

inline std::int64_t value::as_int64() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0;
  }
  const std::string_view text = doc_->slice(*item);
  std::int64_t parsed = 0;
  if (!detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
    return 0;
  }
  return parsed;
}

inline double value::as_double() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0.0;
  }
  return detail::parse_double_lexeme(doc_->slice(*item));
}

inline std::string_view value::as_string() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || doc_ == nullptr || !token_is_string(*item)) {
    return {};
  }
  if (item->kind == scanner::token_kind::string) {
    return std::string_view{
        doc_->input_.data() + item->begin + 1,
        static_cast<std::size_t>(item->end - item->begin - 2)};
  }
  return doc_->string_content(*item);
}

inline array_view value::as_array() const noexcept { return elements(); }

inline object_view value::as_object() const noexcept { return members(); }

inline engine::result<std::string_view> value::get_string() const {
  if (!is_string()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected string");
  }
  return as_string();
}

inline engine::result<std::int64_t> value::get_int64() const {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected integer");
  }
  const std::string_view text = doc_->slice(*item);
  std::int64_t parsed = 0;
  if (detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
    return parsed;
  }
  if (detail::has_fraction_or_exponent(text)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected integer");
  }
  return detail::fail_on(*this, engine::error_code::out_of_range,
                         "integer out of range");
}

inline engine::result<double> value::get_double() const {
  if (!is_number()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected number");
  }
  const double parsed = as_double();
  if (!std::isfinite(parsed)) {
    return detail::fail_on(*this, engine::error_code::number_out_of_range,
                           "number out of range");
  }
  return parsed;
}

inline engine::result<std::uint64_t> value::get_uint64() const {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  const std::string_view text = doc_->slice(*item);
  if (text.empty()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  if (text.front() == '-') {
    if (text.size() == 2 && text[1] == '0') {
      return std::uint64_t{0};
    }
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  std::uint64_t parsed = 0;
  if (detail::parse_u64_lexeme(text, parsed)) {
    return parsed;
  }
  if (detail::has_fraction_or_exponent(text)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  return detail::fail_on(*this, engine::error_code::out_of_range,
                         "integer out of range");
}

inline engine::result<std::int32_t> value::get_int32() const {
  return detail::narrow_signed_integer<std::int32_t>(*this, get_int64());
}

inline engine::result<std::int16_t> value::get_int16() const {
  return detail::narrow_signed_integer<std::int16_t>(*this, get_int64());
}

inline engine::result<std::int8_t> value::get_int8() const {
  return detail::narrow_signed_integer<std::int8_t>(*this, get_int64());
}

inline engine::result<std::uint32_t> value::get_uint32() const {
  return detail::narrow_unsigned_integer<std::uint32_t>(*this, get_uint64());
}

inline engine::result<std::uint16_t> value::get_uint16() const {
  return detail::narrow_unsigned_integer<std::uint16_t>(*this, get_uint64());
}

inline engine::result<std::uint8_t> value::get_uint8() const {
  return detail::narrow_unsigned_integer<std::uint8_t>(*this, get_uint64());
}

inline engine::result<bool> value::get_bool() const {
  const scanner::token* item = token();
  if (item == nullptr ||
      (item->kind != scanner::token_kind::true_value &&
       item->kind != scanner::token_kind::false_value)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected boolean");
  }
  return item->kind == scanner::token_kind::true_value;
}

inline engine::result<raw_json_string> value::get_raw_json_string() const {
  const scanner::token* item = token();
  if (item == nullptr || !token_is_string(*item)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected string");
  }
  return raw_json_string(doc_, token_);
}

inline engine::result<array_view> value::get_array() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected array");
  }
  return elements();
}

inline engine::result<object_view> value::get_object() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected object");
  }
  return members();
}

inline std::string_view value::raw() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr) {
    return {};
  }
  return doc_->slice(*item);
}

inline std::string_view value::raw_string() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || !token_is_string(*item)) {
    return {};
  }
  return std::string_view{
      doc_->input_.data() + item->begin + 1,
      static_cast<std::size_t>(item->end - item->begin - 2)};
}

inline std::string value::to_debug_string() const {
  const scanner::token* item = token();
  if (item == nullptr) {
    return "<invalid>";
  }
  switch (item->kind) {
    case scanner::token_kind::null_value:
      return "null";
    case scanner::token_kind::false_value:
      return "false";
    case scanner::token_kind::true_value:
      return "true";
    case scanner::token_kind::number:
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return std::string{raw()};
    case scanner::token_kind::array:
      return "<array count=" + std::to_string(item->count) + ">";
    case scanner::token_kind::object:
      return "<object count=" + std::to_string(item->count) + ">";
  }
  return "<invalid>";
}

inline std::size_t value::size() const noexcept {
  // Container arity only: arrays and objects return their element/member
  // count; scalars (including strings) return 0.
  const scanner::token* item = token();
  if (item == nullptr || !token_is_container(*item)) {
    return 0;
  }
  return item->count;
}

inline bool value::empty() const noexcept { return size() == 0; }

template <std::size_t FixedSize>
[[gnu::always_inline]] inline value value::find_key_scan(
    const char* key_data, std::size_t key_size) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object ||
      doc_ == nullptr) {
    return {};
  }
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc_->token_count_);
  const std::uint32_t end = item->subtree_end;
  if (token_total == 0 || end > token_total) {
    return {};
  }
  const scanner::token* const tokens = doc_->tokens_;
  if (tokens == nullptr || item < tokens) {
    return {};
  }
  const scanner::token* const stop = tokens + end;
  if (item + 1 > stop) {
    return {};
  }
  if (item->count >= document::lookup_cache_min_members) {
    value cached;
    if (doc_->lookup_cached(*item,
                            static_cast<std::uint32_t>(item - tokens),
                            key_data, key_size, cached)) {
      return cached;
    }
  }
  const scanner::token* cursor = item + 1;
  const bool first_wins = doc_->duplicate_policy_ ==
                          engine::format::duplicate_keys::first_wins;
  const char* const input_data = doc_->input_.data();
  const char key_first = key_size == 0 ? '\0' : key_data[0];
  detail::fixed_key_words<FixedSize> expected_words;
  if constexpr (FixedSize != 0 && FixedSize <= 16) {
    expected_words = detail::load_fixed_key<FixedSize>(key_data);
  }
  value matched;
  while (cursor + 1 < stop) {
    const scanner::token& key_token = cursor[0];
    const scanner::token& value_token = cursor[1];
    bool matches = false;
    if (key_token.kind == scanner::token_kind::string) {
      const std::size_t length =
          static_cast<std::size_t>(key_token.end - key_token.begin - 2);
      const char* const stored = input_data + key_token.begin + 1;
      if constexpr (FixedSize != 0) {
        if (length == FixedSize) {
          if constexpr (FixedSize <= 16) {
            const detail::fixed_key_words<FixedSize> candidate =
                detail::load_fixed_key<FixedSize>(stored);
            if constexpr (FixedSize <= 8) {
              matches = candidate.first == expected_words.first;
            } else {
              matches = candidate.first == expected_words.first &&
                        candidate.second == expected_words.second;
            }
          } else {
            matches = detail::bytes_equal_fixed<FixedSize>(stored, key_data);
          }
        }
      } else {
        matches =
            length == key_size &&
            (key_size == 0 ||
             (stored[0] == key_first &&
              detail::bytes_equal(stored, key_data, key_size)));
      }
    } else {
      const std::string_view decoded = doc_->string_content(key_token);
      if constexpr (FixedSize != 0) {
        if (decoded.size() == FixedSize) {
          if constexpr (FixedSize <= 16) {
            const detail::fixed_key_words<FixedSize> candidate =
                detail::load_fixed_key<FixedSize>(decoded.data());
            if constexpr (FixedSize <= 8) {
              matches = candidate.first == expected_words.first;
            } else {
              matches = candidate.first == expected_words.first &&
                        candidate.second == expected_words.second;
            }
          } else {
            matches = detail::bytes_equal_fixed<FixedSize>(decoded.data(),
                                                           key_data);
          }
        }
      } else {
        matches = decoded.size() == key_size &&
                  (key_size == 0 ||
                   (decoded.front() == key_first &&
                    detail::bytes_equal(decoded.data(), key_data, key_size)));
      }
    }
    if (matches) {
      if (first_wins) {
        return value(doc_, cursor + 1);
      }
      matched = value(doc_, cursor + 1);
    }
    if (value_token.subtree_end != 0) {
      const std::uint32_t next = value_token.subtree_end;
      if (next <= static_cast<std::uint32_t>(cursor - tokens) ||
          next > end) {
        return {};
      }
      cursor = tokens + next;
    } else {
      cursor += 2;
    }
  }
  return matched;
}

inline value value::operator[](std::string_view key) const noexcept {
  return find_key_scan<0>(key.data(), key.size());
}

inline value value::operator[](std::size_t element_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array ||
      element_index >= item->count || doc_ == nullptr) {
    return {};
  }
  const scanner::token* const tokens = doc_->tokens_;
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc_->token_count_);
  const std::uint32_t end = item->subtree_end;
  if (tokens == nullptr || item < tokens || end > token_total) {
    return {};
  }
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(item - tokens);
  std::uint32_t child_index = 0;
  if (!doc_->locate_child_cached(*item, self_index, element_index, false,
                                 child_index) &&
      !doc_->locate_child_direct(*item, self_index, element_index, false,
                                 child_index)) {
    return {};
  }
  return value(doc_, child_index);
}

inline bool value::contains(std::string_view key) const noexcept {
  return find(key).has_value();
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  value found = (*this)[key];
  if (!found.valid()) {
    return std::nullopt;
  }
  return found;
}

inline engine::result<value> detail::resolve_pointer(
    const value& root, std::string_view pointer) {
  const auto fail = [&](const value& at, engine::error_code code,
                        std::string message) {
    engine::error out{at.offset(), std::move(message), code, 0, 0,
                      std::string{pointer}};
    engine::locate_error(root.source(), out);
    return std::unexpected<engine::error>{std::move(out)};
  };
  if (!root.valid()) {
    return fail(root, engine::error_code::missing_key,
                "invalid root value");
  }
  if (pointer.empty()) {
    return root;
  }
  if (pointer.front() != '/') {
    return fail(root, engine::error_code::invalid_pointer,
                "pointer must start with '/'");
  }
  // Match the DOM pointer helpers: validate every '~' escape before walking
  // so an earlier missing segment or scalar cannot mask a malformed escape.
  if (!detail::pointer_escapes_valid(pointer)) {
    return fail(root, engine::error_code::invalid_pointer,
                "invalid pointer escape");
  }
  value current = root;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    const std::string_view raw_segment =
        pointer.substr(position, end - position);
    std::string decoded;
    if (!detail::decode_pointer_segment(raw_segment, decoded)) {
      return fail(root, engine::error_code::invalid_pointer,
                  "invalid pointer escape");
    }
    if (current.is_object()) {
      std::optional<value> found = current.find(decoded);
      if (!found.has_value()) {
        return fail(current, engine::error_code::missing_key,
                    "missing key '" + decoded + "'");
      }
      current = *found;
    } else if (current.is_array()) {
      std::size_t element_index = 0;
      if (!detail::parse_pointer_index(decoded, element_index)) {
        return fail(current, engine::error_code::invalid_pointer,
                    "invalid array index in pointer");
      }
      if (element_index >= current.size()) {
        return fail(current, engine::error_code::out_of_range,
                    "array index out of range");
      }
      current = current[element_index];
    } else {
      return fail(current, engine::error_code::type_mismatch,
                  "pointer step into scalar value");
    }
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return current;
}

inline value value::at(std::string_view pointer) const noexcept {
  engine::result<value> resolved = detail::resolve_pointer(*this, pointer);
  if (!resolved) {
    return {};
  }
  return *resolved;
}

inline std::string_view value::key_at(
    std::size_t member_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object ||
      member_index >= item->count || doc_ == nullptr) {
    return {};
  }
  const scanner::token* const base = doc_->tokens_;
  if (base == nullptr || item < base) {
    return {};
  }
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(item - base);
  std::uint32_t key_index = 0;
  if (!doc_->locate_child_cached(*item, self_index, member_index, true,
                                 key_index) &&
      !doc_->locate_child_direct(*item, self_index, member_index, true,
                                 key_index)) {
    return {};
  }
  const scanner::token* key_token = doc_->token_at(key_index);
  if (key_token == nullptr) {
    return {};
  }
  return doc_->string_content(*key_token);
}

inline array_view value::elements() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array) {
    return array_view{};
  }
  const scanner::token* const base = doc_->tokens_;
  return array_view(doc_, item + 1, base + item->subtree_end, item->count);
}

inline object_view value::members() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return object_view{};
  }
  const scanner::token* const base = doc_->tokens_;
  return object_view(doc_, item + 1, base + item->subtree_end, item->count);
}

inline object_view value::items() const noexcept { return members(); }

inline value array_view::iterator::operator*() const noexcept {
  if (doc_ == nullptr || current_ == nullptr) {
    return {};
  }
  return value(doc_, current_);
}

inline array_view::iterator& array_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && current_ != nullptr && current_ < end_) {
    if (current_->subtree_end != 0) {
      const scanner::token* const base = doc_->tokens_;
      const scanner::token* const next = base + current_->subtree_end;
      current_ = (next > current_ && next <= end_) ? next : end_;
    } else {
      ++current_;
    }
  }
  return *this;
}

inline member_view object_view::iterator::operator*() const noexcept {
  if (doc_ == nullptr || key_ == nullptr) {
    return member_view{std::string_view{}, value{}};
  }
  const scanner::token& key_token = *key_;
  return member_view{doc_->string_content(key_token),
                     value(doc_, key_ + 1)};
}

inline object_view::iterator& object_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && key_ != nullptr && key_ < end_) {
    if (key_ + 1 >= end_) {
      key_ = end_;
      return *this;
    }
    const scanner::token& value_token = key_[1];
    if (value_token.subtree_end != 0) {
      const scanner::token* const base = doc_->tokens_;
      const scanner::token* const next = base + value_token.subtree_end;
      key_ = (next > key_ && next <= end_) ? next : end_;
    } else {
      key_ += 2;
    }
  }
  return *this;
}


// ---------------------------------------------------------------------------
// object_lookup definitions

inline object_lookup::object_lookup(const value& object) noexcept {
  doc_ = detail::value_access::doc_of(object);
  if (doc_ == nullptr) {
    return;
  }
  const scanner::token* const base = detail::value_access::token_data(*doc_);
  const std::uint32_t total = detail::value_access::token_size_of(*doc_);
  if (base == nullptr || !object.valid()) {
    return;
  }
  const std::uint32_t index = detail::value_access::index_of(object);
  if (index >= total) {
    return;
  }
  object_ = base + index;
  if (object_->kind != scanner::token_kind::object) {
    return;
  }
  const std::uint32_t end_index = object_->subtree_end;
  if (end_index > total || index + 1U > end_index) {
    return;
  }
  base_ = base;
  input_data_ = detail::value_access::input_data(*doc_);
  first_ = base + index + 1U;
  end_ = base + end_index;
  cursor_ = first_;
  count_ = object_->count;
  position_ = 0;
  object_valid_ = true;
}

template <std::size_t FixedSize>
inline bool object_lookup::key_matches(const scanner::token& key_token,
                                       const char* key_data,
                                       std::size_t key_size) const noexcept {
  if (key_token.kind == scanner::token_kind::string) {
    if (key_token.end < key_token.begin + 2U) {
      return false;
    }
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2U);
    const char* const stored = input_data_ + key_token.begin + 1U;
    if constexpr (FixedSize != 0) {
      return length == FixedSize &&
             detail::bytes_equal_fixed<FixedSize>(stored, key_data);
    } else {
      if (length != key_size) {
        return false;
      }
      if (key_size == 0) {
        return true;
      }
      return stored[0] == key_data[0] &&
             detail::bytes_equal(stored, key_data, key_size);
    }
  }
  if (key_token.kind == scanner::token_kind::string_escaped) {
    const std::string_view decoded =
        detail::value_access::content_of(*doc_, key_token);
    if constexpr (FixedSize != 0) {
      return decoded.size() == FixedSize &&
             detail::bytes_equal_fixed<FixedSize>(decoded.data(), key_data);
    } else {
      if (decoded.size() != key_size) {
        return false;
      }
      if (key_size == 0) {
        return true;
      }
      return decoded.front() == key_data[0] &&
             detail::bytes_equal(decoded.data(), key_data, key_size);
    }
  }
  return false;
}

[[gnu::always_inline]] inline void object_lookup::advance() noexcept {
  if (cursor_ == nullptr || cursor_ >= end_ || cursor_ + 1 >= end_) {
    cursor_ = end_;
    position_ = count_;
    return;
  }
  const scanner::token& value_token = cursor_[1];
  const scanner::token* next = nullptr;
  if (detail::token_is_container(value_token)) {
    const std::uint32_t next_index = value_token.subtree_end;
    const std::uint32_t current_index =
        static_cast<std::uint32_t>(cursor_ - base_);
    const std::uint32_t end_index =
        static_cast<std::uint32_t>(end_ - base_);
    if (next_index <= current_index || next_index > end_index) {
      next = end_;
    } else {
      next = base_ + next_index;
    }
  } else {
    next = cursor_ + 2;
    if (next > end_) {
      next = end_;
    }
  }
  cursor_ = next;
  if (cursor_ >= end_) {
    cursor_ = end_;
    position_ = count_;
  } else if (position_ < count_) {
    ++position_;
  }
}

template <std::size_t FixedSize>
inline engine::result<value> object_lookup::find_field_impl(
    const char* key_data, std::size_t key_size, bool unordered) noexcept {
  if (!object_valid_) {
    return detail::fail_on(value(doc_, object_),
                           engine::error_code::type_mismatch,
                           "expected object");
  }
  const scanner::token* const resume = cursor_;
  while (cursor_ < end_) {
    if (cursor_ + 1 >= end_) {
      cursor_ = end_;
      position_ = count_;
      break;
    }
    const scanner::token* const matched = cursor_;
    if (key_matches<FixedSize>(matched[0], key_data, key_size)) {
      advance();
      return value(doc_, matched + 1);
    }
    advance();
  }
  if (unordered) {
    if (resume > first_) {
      cursor_ = first_;
      position_ = 0;
      while (cursor_ < resume && cursor_ + 1 < end_) {
        const scanner::token* const matched = cursor_;
        if (key_matches<FixedSize>(matched[0], key_data, key_size)) {
          advance();
          return value(doc_, matched + 1);
        }
        advance();
      }
    }
    cursor_ = end_;
    position_ = count_;
  }
  std::string message = "missing key '";
  if (key_size != 0 && key_data != nullptr) {
    message.append(key_data, key_size);
  }
  message.push_back('\'');
  return detail::fail_on(value(doc_, object_),
                         engine::error_code::missing_key,
                         std::move(message));
}

inline object_lookup value::lookup() const noexcept {
  return object_lookup(*this);
}

inline object_lookup document::lookup() const noexcept {
  return root().lookup();
}

inline object_lookup owning_document::lookup() const noexcept {
  return document_.root().lookup();
}

template <class T>
engine::result<T> value::get() const {
  return detail::read_ondemand<T>(*this);
}

template <class T>
engine::result<T> value::get(std::string_view key) const {
  if (!is_object()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected object",
                           "/" + detail::escape_pointer_token(key));
  }
  std::optional<value> found = find(key);
  if (!found.has_value()) {
    return detail::fail_on(*this, engine::error_code::missing_key,
                           "missing key '" + std::string{key} + "'",
                           "/" + detail::escape_pointer_token(key));
  }
  engine::result<T> parsed = detail::read_ondemand<T>(*found);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = "/" + detail::escape_pointer_token(key) + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> value::get_path(std::string_view pointer) const {
  engine::result<value> resolved = detail::resolve_pointer(*this, pointer);
  if (!resolved) {
    return std::unexpected<engine::error>{std::move(resolved.error())};
  }
  engine::result<T> parsed = detail::read_ondemand<T>(*resolved);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = std::string{pointer} + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> value::to() const {
  return detail::read_ondemand<T>(*this);
}

// ---------------------------------------------------------------------------
// document definitions

inline std::string_view document::decode_token(
    const scanner::token& item) const noexcept {
  const cache_guard guard{decode_cache_lock_};
  const std::size_t mask =
      decoded_table_.empty() ? 0 : decoded_table_.size() - 1;
  if (!decoded_table_.empty() && decoded_cache_) {
    const std::deque<decoded_entry>& cache = *decoded_cache_;
    std::size_t slot =
        (static_cast<std::uint64_t>(item.begin) * 0x9E3779B97F4A7C15ULL) >>
        32 & mask;
    for (;;) {
      const std::uint32_t entry = decoded_table_[slot];
      if (entry == 0) {
        break;
      }
      const decoded_entry& cached =
          cache[static_cast<std::size_t>(entry - 1)];
      if (cached.begin == item.begin) {
        return cached.text;
      }
      slot = (slot + 1) & mask;
    }
  }
  try {
    const std::string_view body = input_.substr(
        item.begin + 1,
        static_cast<std::size_t>(item.end - item.begin - 2));
    std::string storage;
    if (body.size() > 15U) {
      storage.reserve(body.size());
    }
    engine::error error;
    if (!scanner::decode_string(body,
                                static_cast<std::size_t>(item.begin) + 1,
                                storage, error, validate_utf8_)) {
      return {};
    }
    if (!decoded_cache_) {
      decoded_cache_.emplace();
    }
    std::deque<decoded_entry>& cache = *decoded_cache_;
    cache.push_back(decoded_entry{item.begin, std::move(storage)});
    const std::uint32_t new_entry =
        static_cast<std::uint32_t>(cache.size());
    if (decoded_table_.empty()) {
      decoded_table_.assign(16, 0);
    } else if (cache.size() * 2U > decoded_table_.size()) {
      std::vector<std::uint32_t> grown(decoded_table_.size() * 2U, 0);
      const std::size_t grown_mask = grown.size() - 1;
      for (std::uint32_t i = 1; i < new_entry; ++i) {
        std::size_t slot =
            (static_cast<std::uint64_t>(
                 cache[static_cast<std::size_t>(i - 1)].begin) *
             0x9E3779B97F4A7C15ULL) >>
            32 & grown_mask;
        while (grown[slot] != 0) {
          slot = (slot + 1) & grown_mask;
        }
        grown[slot] = i;
      }
      decoded_table_.swap(grown);
    }
    const std::size_t insert_mask = decoded_table_.size() - 1;
    std::size_t slot =
        (static_cast<std::uint64_t>(item.begin) * 0x9E3779B97F4A7C15ULL) >>
        32 & insert_mask;
    while (decoded_table_[slot] != 0) {
      slot = (slot + 1) & insert_mask;
    }
    decoded_table_[slot] = new_entry;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    if (validate_utf8_) {
      reflect::sanitize::runtime::check_utf8_witness(
          cache.back().text,
          reflect::sanitize::runtime::site_ondemand_decode_token);
    }
#endif
    return cache.back().text;
  } catch (const std::bad_alloc&) {
    return {};
  }
}

inline std::string_view document::string_content(
    const scanner::token& item) const {
  if (item.kind == scanner::token_kind::string_escaped) {
    return decode_token(item);
  }
  return std::string_view{
      input_.data() + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
}

inline bool document::lookup_cache_matches(std::uint32_t key_token_index,
                                           const char* key_data,
                                           std::size_t key_size) const noexcept {
  if (tokens_ == nullptr || key_token_index >= token_count_) {
    return false;
  }
  const scanner::token& key_token = tokens_[key_token_index];
  if (key_token.kind == scanner::token_kind::string) {
    if (key_token.end < key_token.begin + 2U) {
      return false;
    }
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2U);
    return length == key_size &&
           (key_size == 0 ||
            detail::bytes_equal(input_.data() + key_token.begin + 1U,
                                key_data, key_size));
  }
  const std::string_view stored = string_content(key_token);
  return stored.size() == key_size &&
         (key_size == 0 ||
          detail::bytes_equal(stored.data(), key_data, key_size));
}

inline bool document::lookup_cache_rebuild(
    lookup_cache_slot& slot, const scanner::token& object,
    std::uint32_t object_index) const noexcept {
  try {
    const std::uint32_t token_total =
        static_cast<std::uint32_t>(token_count_);
    const std::uint32_t end = object.subtree_end;
    if (tokens_ == nullptr || object_index >= token_total ||
        end > token_total || object_index + 1U > end) {
      return false;
    }
    const scanner::token* const stop = tokens_ + end;
    const scanner::token* cursor = tokens_ + object_index + 1U;
    if (cursor > stop) {
      return false;
    }
    std::size_t needed = static_cast<std::size_t>(object.count) * 2U;
    if (needed < 8U) {
      needed = 8U;
    }
    std::size_t table_size = 8U;
    while (table_size < needed) {
      table_size <<= 1U;
    }
    slot.table.assign(table_size, lookup_cache_entry{});
    const std::size_t mask = table_size - 1U;
    const bool first_wins =
        duplicate_policy_ == engine::format::duplicate_keys::first_wins;
    while (cursor < stop) {
      if (cursor + 1 >= stop) {
        return false;
      }
      const scanner::token& key_token = cursor[0];
      const scanner::token& value_token = cursor[1];
      std::string_view key_view;
      if (key_token.kind == scanner::token_kind::string) {
        if (key_token.end < key_token.begin + 2U) {
          return false;
        }
        key_view = std::string_view{
            input_.data() + key_token.begin + 1U,
            static_cast<std::size_t>(key_token.end - key_token.begin - 2U)};
      } else if (key_token.kind == scanner::token_kind::string_escaped) {
        key_view = string_content(key_token);
        if (key_view.empty() && key_token.end > key_token.begin + 2U) {
          return false;
        }
      } else {
        return false;
      }
      const std::uint32_t hash =
          detail::hash_key_bytes(key_view.data(), key_view.size());
      const std::uint32_t key_index =
          static_cast<std::uint32_t>(cursor - tokens_);
      std::size_t position = static_cast<std::size_t>(hash) & mask;
      bool duplicate = false;
      while (slot.table[position].key_token != 0) {
        const lookup_cache_entry& entry = slot.table[position];
        if (entry.hash == hash &&
            lookup_cache_matches(entry.key_token, key_view.data(),
                                 key_view.size())) {
          if (!first_wins) {
            slot.table[position].key_token = key_index;
          }
          duplicate = true;
          break;
        }
        position = (position + 1U) & mask;
      }
      if (!duplicate) {
        slot.table[position] = lookup_cache_entry{hash, key_index};
      }
      if (value_token.subtree_end != 0) {
        const std::uint32_t next = value_token.subtree_end;
        const std::uint32_t current =
            static_cast<std::uint32_t>(cursor - tokens_);
        if (next <= current || next > end) {
          return false;
        }
        cursor = tokens_ + next;
      } else {
        cursor += 2;
      }
    }
    return true;
  } catch (const std::bad_alloc&) {
    slot.table.clear();
    return false;
  }
}

[[gnu::always_inline]] inline bool document::lookup_cached(
    const scanner::token& object, std::uint32_t object_index,
    const char* key_data, std::size_t key_size, value& out) const noexcept {
  if (object.count < lookup_cache_min_members) {
    return false;
  }
  return lookup_cached_impl(object, object_index, key_data, key_size, out);
}

inline bool document::lookup_cached_impl(const scanner::token& object,
                                         std::uint32_t object_index,
                                         const char* key_data,
                                         std::size_t key_size,
                                         value& out) const noexcept {
  const cache_guard guard{lookup_cache_lock_};
  lookup_cache_slot* slot = nullptr;
  for (auto& candidate : lookup_cache_) {
    if (candidate.object_token == object_index) {
      slot = &candidate;
      break;
    }
  }
  if (slot == nullptr) {
    slot = &lookup_cache_[lookup_cache_next_ % cache_slots];
    lookup_cache_next_ = (lookup_cache_next_ + 1U) % cache_slots;
    slot->object_token = no_cache_token;
    if (!lookup_cache_rebuild(*slot, object, object_index)) {
      slot->table.clear();
      return false;
    }
    slot->object_token = object_index;
  }
  if (slot->table.empty()) {
    return false;
  }
  const std::size_t mask = slot->table.size() - 1U;
  const std::uint32_t hash =
      detail::hash_key_bytes(key_data, key_size);
  std::size_t position = static_cast<std::size_t>(hash) & mask;
  for (;;) {
    const lookup_cache_entry& entry = slot->table[position];
    if (entry.key_token == 0) {
      out = value{};
      return true;
    }
    if (entry.hash == hash &&
        lookup_cache_matches(entry.key_token, key_data, key_size)) {
      out = value(this, entry.key_token + 1U);
      return true;
    }
    position = (position + 1U) & mask;
  }
}

inline bool document::locate_child_direct(const scanner::token& container,
                                         std::uint32_t container_index,
                                         std::size_t target_index,
                                         bool object_keys,
                                         std::uint32_t& out_token) const
    noexcept {
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(token_count_);
  const std::uint32_t end = container.subtree_end;
  if (tokens_ == nullptr || container_index >= token_total ||
      end > token_total) {
    return false;
  }
  std::uint32_t current = container_index + 1U;
  for (std::size_t index = 0; index < target_index; ++index) {
    if (current >= end) {
      return false;
    }
    if (object_keys) {
      if (current + 1U >= end) {
        return false;
      }
      const scanner::token& value_token = tokens_[current + 1U];
      if (value_token.subtree_end != 0) {
        const std::uint32_t next = value_token.subtree_end;
        if (next <= current + 1U || next > end) {
          return false;
        }
        current = next;
      } else {
        current += 2U;
      }
    } else {
      const scanner::token& child = tokens_[current];
      if (child.subtree_end != 0) {
        const std::uint32_t next = child.subtree_end;
        if (next <= current || next > end) {
          return false;
        }
        current = next;
      } else {
        ++current;
      }
    }
  }
  if (current >= end) {
    return false;
  }
  out_token = current;
  return true;
}

[[gnu::always_inline]] inline bool document::locate_child_cached(
    const scanner::token& container, std::uint32_t container_index,
    std::size_t target_index, bool object_keys,
    std::uint32_t& out_token) const noexcept {
  if (target_index < position_cache_min_index) {
    return false;
  }
  return locate_child_cached_impl(container, container_index, target_index,
                                  object_keys, out_token);
}

inline bool document::locate_child_cached_impl(
    const scanner::token& container, std::uint32_t container_index,
    std::size_t target_index, bool object_keys,
    std::uint32_t& out_token) const noexcept {
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(token_count_);
  const std::uint32_t end = container.subtree_end;
  if (tokens_ == nullptr || container_index >= token_total ||
      end > token_total) {
    return false;
  }
  const cache_guard guard{position_cache_lock_};
  position_cache_slot* slot = nullptr;
  for (auto& candidate : position_cache_) {
    if (candidate.container_token == container_index) {
      slot = &candidate;
      break;
    }
  }
  if (slot == nullptr) {
    slot = &position_cache_[position_cache_next_ % cache_slots];
    position_cache_next_ = (position_cache_next_ + 1U) % cache_slots;
    slot->reset();
  }
  try {
    const std::size_t cached = slot->size();
    if (target_index < cached) {
      out_token = slot->at(target_index);
      slot->container_token = container_index;
      return true;
    }
    std::uint32_t current =
        cached == 0U ? container_index + 1U : slot->back();
    std::size_t produced = cached;
    while (produced <= target_index) {
      if (produced != 0) {
        if (current >= end) {
          slot->reset();
          return false;
        }
        const scanner::token& previous = tokens_[current];
        if (object_keys) {
          if (current + 1U >= end) {
            slot->reset();
            return false;
          }
          const scanner::token& value_token = tokens_[current + 1U];
          if (value_token.subtree_end != 0) {
            const std::uint32_t next = value_token.subtree_end;
            if (next <= current + 1U || next > end) {
              slot->reset();
              return false;
            }
            current = next;
          } else {
            current += 2U;
          }
        } else {
          if (previous.subtree_end != 0) {
            const std::uint32_t next = previous.subtree_end;
            if (next <= current || next > end) {
              slot->reset();
              return false;
            }
            current = next;
          } else {
            current += 1U;
          }
        }
      }
      if (current >= end) {
        slot->reset();
        return false;
      }
      slot->push(current, target_index);
      ++produced;
    }
    out_token = slot->at(target_index);
    slot->container_token = container_index;
    return true;
  } catch (const std::bad_alloc&) {
    slot->reset();
    return false;
  }
}

inline engine::result<document> document::parse(
    std::string_view input, const engine::format::parse_options& options) {
  engine::result<scanner::structural_index> built =
      scanner::build(input, options);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  document doc;
  doc.input_ = input;
  doc.index_ = std::move(*built);
  doc.refresh_token_view();
  doc.duplicate_policy_ = options.duplicates;
  doc.validate_utf8_ = options.validate_utf8;
  return doc;
}

inline value document::root() const noexcept {
  if (token_count_ == 0) {
    return {};
  }
  return value(this, std::uint32_t{0});
}

inline value document::operator[](std::string_view key) const noexcept {
  return root()[key];
}

template <std::size_t N>
inline value document::operator[](const char (&key)[N]) const noexcept {
  if constexpr (N == 1) {
    return root()[std::string_view{}];
  } else {
    return root()[key];
  }
}

inline value document::operator[](std::size_t index) const noexcept {
  return root()[index];
}

template <std::integral I>
  requires(!std::same_as<std::remove_cv_t<I>, bool> &&
           !std::same_as<std::remove_cv_t<I>, char>)
value document::operator[](I index) const noexcept {
  return (*this)[static_cast<std::size_t>(index)];
}

inline value document::at(std::string_view pointer) const noexcept {
  return root().at(pointer);
}

inline value document::at_pointer(std::string_view pointer) const noexcept {
  return root().at(pointer);
}

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}


inline engine::kind document::type() const noexcept { return root().type(); }

inline std::string_view document::raw() const noexcept { return root().raw(); }

inline std::optional<reflect::json::ondemand::number_type>
document::number_type() const noexcept {
  return root().number_type();
}

inline bool document::is_scalar() const noexcept {
  return root().is_scalar();
}

inline bool document::is_integer() const noexcept {
  return root().is_integer();
}

inline bool document::is_negative() const noexcept {
  return root().is_negative();
}

inline std::size_t document::count_elements() const noexcept {
  return root().size();
}

inline std::size_t document::current_depth() const noexcept {
  return root().current_depth();
}

inline std::string document::to_debug_string() const {
  return root().to_debug_string();
}

inline const char* document::current_location() const noexcept {
  return root().current_location();
}

inline engine::result<std::string_view> document::get_string() const {
  return root().get_string();
}

inline engine::result<std::int64_t> document::get_int64() const {
  return root().get_int64();
}

inline engine::result<std::int32_t> document::get_int32() const {
  return root().get_int32();
}

inline engine::result<std::int16_t> document::get_int16() const {
  return root().get_int16();
}

inline engine::result<std::int8_t> document::get_int8() const {
  return root().get_int8();
}

inline engine::result<std::uint64_t> document::get_uint64() const {
  return root().get_uint64();
}

inline engine::result<std::uint32_t> document::get_uint32() const {
  return root().get_uint32();
}

inline engine::result<std::uint16_t> document::get_uint16() const {
  return root().get_uint16();
}

inline engine::result<std::uint8_t> document::get_uint8() const {
  return root().get_uint8();
}

inline engine::result<double> document::get_double() const {
  return root().get_double();
}

inline engine::result<bool> document::get_bool() const {
  return root().get_bool();
}

inline engine::result<raw_json_string> document::get_raw_json_string() const {
  return root().get_raw_json_string();
}

inline engine::result<array_view> document::get_array() const noexcept {
  return root().get_array();
}

inline engine::result<object_view> document::get_object() const noexcept {
  return root().get_object();
}

inline std::optional<value> document::find_field(
    std::string_view key) const noexcept {
  return root().find_field(key);
}

inline std::optional<value> document::find_field_unordered(
    std::string_view key) const noexcept {
  return root().find_field_unordered(key);
}

template <std::size_t N>
inline std::optional<value> document::find_field(
    const char (&key)[N]) const noexcept {
  return root().find_field(key);
}

template <std::size_t N>
inline std::optional<value> document::find_field_unordered(
    const char (&key)[N]) const noexcept {
  return root().find_field_unordered(key);
}


template <class T>
engine::result<T> document::get() const {
  return root().template get<T>();
}

template <class T>
engine::result<T> document::get(std::string_view key) const {
  return root().template get<T>(key);
}

template <class T>
engine::result<T> document::get_path(std::string_view pointer) const {
  return root().template get_path<T>(pointer);
}

template <class T>
engine::result<T> document::to() const {
  return root().template get<T>();
}

inline engine::result<document> parse(std::string_view input) {
  return document::parse(input);
}

inline engine::result<document> parse(
    std::string_view input, const engine::format::parse_options& options) {
  return document::parse(input, options);
}

inline engine::result<owning_document> parse_owning(
    std::string input, const engine::format::parse_options& options) {
  engine::result<document> parsed =
      document::parse(std::string_view{input}, options);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  owning_document out;
  out.storage_ = std::move(input);
  out.document_ = std::move(*parsed);
  out.document_.rebind_input(out.storage_);
  return out;
}

inline engine::result<owning_document> parse_owning(std::string input) {
  return parse_owning(std::move(input), engine::format::parse_options{});
}

// ---------------------------------------------------------------------------
// Typed extraction

namespace detail {

template <class T>
engine::result<T> fail_token(const document* doc, const scanner::token* item,
                             engine::error_code code, std::string message,
                             std::string path = {}) {
  const std::size_t offset =
      item == nullptr ? 0 : static_cast<std::size_t>(item->begin);
  const std::string_view source =
      doc == nullptr ? std::string_view{} : value_access::input_of(*doc);
  engine::error out{offset, std::move(message), code, 0, 0, std::move(path)};
  engine::locate_error(source, out);
  return std::unexpected<engine::error>{std::move(out)};
}

struct read_context {
  const document* doc = nullptr;
  const scanner::token* tokens = nullptr;
  std::uint32_t token_count = 0;
  const char* data = nullptr;
  bool first_wins = false;
  // Set only by the success-only direct_parse path: floating tokens whose
  // nonzero lexeme underflows to zero are rejected so DOM callers fall back
  // to their canonical parser instead of silently changing underflow policy.
  bool strict_underflow = false;
};

inline read_context document_read_context(const document& doc,
                                          bool strict_underflow) noexcept {
  read_context ctx;
  ctx.doc = &doc;
  ctx.tokens = value_access::token_data_of(doc);
  ctx.token_count = value_access::token_size_of(doc);
  ctx.data = value_access::input_data(doc);
  ctx.first_wins =
      value_access::policy_of(doc) ==
      engine::format::duplicate_keys::first_wins;
  ctx.strict_underflow = strict_underflow;
  return ctx;
}

inline bool lexeme_has_nonzero_digit(std::string_view text) noexcept {
  for (const char c : text) {
    if (c >= '1' && c <= '9') {
      return true;
    }
  }
  return false;
}

template <class T>
engine::result<T> read_token_ctx(const read_context& ctx,
                                 std::uint32_t token_index);

template <class T>
engine::result<T> read_object_legacy(const read_context& ctx,
                                     std::uint32_t token_index);

template <class T>
engine::result<T> read_inherited_object(const read_context& ctx,
                                        std::uint32_t token_index);

inline std::string_view token_slice(const read_context& ctx,
                                    const scanner::token& item) noexcept {
  return std::string_view{ctx.data + item.begin,
                          static_cast<std::size_t>(item.end - item.begin)};
}

inline std::string_view token_content(const read_context& ctx,
                                      const scanner::token& item) {
  if (item.kind == scanner::token_kind::string_escaped) {
    return value_access::content_of(*ctx.doc, item);
  }
  return std::string_view{
      ctx.data + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
}

// Success-only scalar decode used on the typed hot path. Any failure or edge
// case falls back to read_token_ctx so diagnostics and policies stay exact.
template <class T>
inline bool read_scalar_token_fast(const read_context& ctx,
                                   const scanner::token& token, T& out) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (token.kind == scanner::token_kind::true_value) {
      out = true;
      return true;
    }
    if (token.kind == scanner::token_kind::false_value) {
      out = false;
      return true;
    }
    return false;
  } else if constexpr (std::is_integral_v<bare>) {
    if (token.kind != scanner::token_kind::number) {
      return false;
    }
    const std::string_view text = token_slice(ctx, token);
    if constexpr (std::is_unsigned_v<bare>) {
      if (!text.empty() && text.front() == '-') {
        if (text.size() == 2 && text[1] == '0') {
          out = static_cast<T>(0);
          return true;
        }
        return false;
      }
      std::uint64_t raw = 0;
      if (!parse_u64_lexeme(text, raw)) {
        return false;
      }
      if (raw >
          static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return false;
      }
      out = static_cast<T>(raw);
      return true;
    } else {
      std::int64_t raw = 0;
      if (!parse_i64_ascii_short(text.data(), text.size(), raw)) {
        return false;
      }
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return false;
      }
      out = static_cast<T>(raw);
      return true;
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (token.kind != scanner::token_kind::number) {
      return false;
    }
    const std::string_view text = token_slice(ctx, token);
    const double raw = parse_double_lexeme(text);
    if (!std::isfinite(raw)) {
      return false;
    }
    if (raw == 0.0 && lexeme_has_nonzero_digit(text)) {
      // A nonzero token that underflowed to zero must fall back so the
      // caller's canonical path can report or document the underflow policy
      // exactly as before.
      return false;
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return false;
    }
    out = narrowed;
    return true;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (token.kind == scanner::token_kind::string) {
      out.assign(ctx.data + token.begin + 1,
                 static_cast<std::size_t>(token.end - token.begin - 2));
      return true;
    }
    if (token.kind != scanner::token_kind::string_escaped) {
      return false;
    }
    const std::string_view content =
        value_access::content_of(*ctx.doc, token);
    out.assign(content.data(), content.size());
    return true;
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token.kind == scanner::token_kind::string) {
      out = std::string_view{
          ctx.data + token.begin + 1,
          static_cast<std::size_t>(token.end - token.begin - 2)};
      return true;
    }
    if (token.kind != scanner::token_kind::string_escaped) {
      return false;
    }
    out = value_access::content_of(*ctx.doc, token);
    return true;
  } else {
    static_assert(unsupported<bare>, "not a scalar token type");
    return false;
  }
}

template <class T, std::size_t I>
bool read_fixed_element_tokens(const read_context& ctx,
                               std::uint32_t& current, std::uint32_t end,
                               T& out, engine::error& problem) {
  using element_type = std::tuple_element_t<I, T>;
  if (current >= end) {
    return false;
  }
  engine::result<element_type> parsed =
      read_token_ctx<element_type>(ctx, current);
  if (!parsed) {
    problem = std::move(parsed.error());
    problem.path = "/" + std::to_string(I) + problem.path;
    return false;
  }
  std::get<I>(out) = std::move(*parsed);
  const scanner::token* child = ctx.tokens + current;
  current = child->subtree_end != 0 ? child->subtree_end : current + 1;
  return true;
}

inline bool map_key_matches(const read_context& ctx,
                            const scanner::token& key_token,
                            std::string_view key) {
  if (!key_token.is_string()) {
    return false;
  }
  if (key_token.kind == scanner::token_kind::string) {
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2);
    const char* const stored = ctx.data + key_token.begin + 1;
    return length == key.size() &&
           (length == 0 ||
            (stored[0] == key.front() &&
             bytes_equal(stored, key.data(), length)));
  }
  const std::string_view decoded = token_content(ctx, key_token);
  return decoded.size() == key.size() &&
         (key.size() == 0 ||
          (decoded.front() == key.front() &&
           bytes_equal(decoded.data(), key.data(), key.size())));
}

inline bool has_later_map_key(const read_context& ctx, std::uint32_t start,
                              std::uint32_t end, std::string_view key) {
  const scanner::token* const tokens = ctx.tokens;
  std::uint32_t current = start;
  while (current < end) {
    if (current + 1 >= end) {
      return false;
    }
    const scanner::token* key_token = tokens + current;
    const scanner::token* value_token = tokens + current + 1;
    if (map_key_matches(ctx, *key_token, key)) {
      return true;
    }
    current = value_token->subtree_end != 0 ? value_token->subtree_end
                                            : current + 2;
  }
  return false;
}

template <class T>
engine::result<T> read_map_tokens(const read_context& ctx,
                                  std::uint32_t token_index,
                                  const scanner::token& token) {
  using key_type = typename map_traits<T>::key_type;
  using mapped_type = typename map_traits<T>::mapped_type;
  const std::uint32_t end = token.subtree_end;
  if (end > ctx.token_count) {
    return fail_token<T>(ctx.doc, &token, engine::error_code::syntax,
                         "invalid object bounds");
  }
  T out{};
  const scanner::token* const tokens = ctx.tokens;
  std::uint32_t current = token_index + 1;
  while (current < end) {
    if (current + 1 >= end) {
      return fail_token<T>(ctx.doc, &token, engine::error_code::syntax,
                           "invalid object bounds");
    }
    const scanner::token* key_token = tokens + current;
    const scanner::token* value_token = tokens + current + 1;
    if (key_token->kind != scanner::token_kind::string &&
        key_token->kind != scanner::token_kind::string_escaped) {
      return fail_token<T>(ctx.doc, key_token,
                           engine::error_code::type_mismatch,
                           "expected object key");
    }
    const std::string_view key_text = token_content(ctx, *key_token);
    key_type key{key_text};
    if (ctx.first_wins && out.find(key) != out.end()) {
      current = value_token->subtree_end != 0 ? value_token->subtree_end
                                              : current + 2;
      continue;
    }
    engine::result<mapped_type> parsed =
        read_token_ctx<mapped_type>(ctx, current + 1);
    if (!parsed) {
      const std::uint32_t next =
          value_token->subtree_end != 0 ? value_token->subtree_end
                                        : current + 2;
      if (!ctx.first_wins &&
          has_later_map_key(ctx, next, end, key_text)) {
        current = next;
        continue;
      }
      engine::error problem = std::move(parsed.error());
      std::string message = "field '";
      message.append(key_text.data(), key_text.size());
      message += "': ";
      message += problem.message;
      problem.message = std::move(message);
      problem.path = "/" + escape_pointer_token(key_text) + problem.path;
      return std::unexpected<engine::error>{std::move(problem)};
    }
    out.insert_or_assign(std::move(key), std::move(*parsed));
    current = value_token->subtree_end != 0 ? value_token->subtree_end
                                            : current + 2;
  }
  return out;
}

inline constexpr std::uint32_t no_object_member =
    std::numeric_limits<std::uint32_t>::max();

// Reads a reflected object from the token tape in descriptor order. The key
// scan selects one value token per descriptor according to the document
// duplicate policy and the descriptor metadata; the descriptor loop then
// parses each selected value once. On failure the first descriptor-order
// error is returned with the same code, message, path, offset, and line/column
// as the legacy reader. Optional fields omitted from the input remain default
// initialized, and duplicate keys follow last-wins or first-wins exactly.
template <class T, class Tuple>
bool read_object_fields(const read_context& ctx, std::uint32_t token_index,
                        const scanner::token& object_token, T& out,
                        const Tuple& descriptors, const field_metadata& meta,
                        engine::error& problem) {
  using bare = std::remove_cvref_t<T>;
  using descriptors_type = std::remove_cvref_t<Tuple>;
  constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
  const auto names = collect_field_names(descriptors);
  const bool names_match = field_names_match_metadata(meta, names);
  std::array<std::uint32_t, field_count> selected{};
  selected.fill(no_object_member);
  const std::uint32_t end = object_token.subtree_end;
  if (ctx.tokens != nullptr && end <= ctx.token_count && end > token_index) {
    const scanner::token* const tokens = ctx.tokens;
    std::uint32_t current = token_index + 1;
    while (current < end) {
      if (current + 1 >= end) {
        break;
      }
      const scanner::token& key_token = tokens[current];
      const scanner::token& value_token = tokens[current + 1];
      if (token_is_string(key_token)) {
        const std::string_view key = token_content(ctx, key_token);
        const std::uint8_t field_index =
            lookup_field(meta, names, names_match, key);
        if (field_index != field_metadata::no_field &&
            (!ctx.first_wins ||
             selected[field_index] == no_object_member)) {
          selected[field_index] = current + 1;
        }
      }
      const std::uint32_t next =
          value_token.subtree_end != 0 ? value_token.subtree_end
                                       : current + 2;
      if (next <= current || next > end) {
        break;
      }
      current = next;
    }
  }
  bool ok = true;
  for_each_index<field_count>([&](auto constant) {
    if (!ok) {
      return;
    }
    constexpr std::size_t FieldIndex = decltype(constant)::value;
    const auto& descriptor = std::get<FieldIndex>(descriptors);
    using member_type =
        field_member_t<bare, std::remove_cvref_t<decltype(descriptor)>>;
    const std::string_view name = descriptor.name;
    std::uint32_t value_index = selected[FieldIndex];
    if constexpr (!is_optional_v<member_type>) {
      if (value_index == no_object_member) {
        // Runtime reflect_fields hooks may expose duplicate live field names.
        // The legacy lookup resolves every descriptor by name, so a required
        // duplicate consumes the occurrence selected for the earlier
        // descriptor with the same name. Optional duplicates keep the
        // first-match behavior of typed extraction.
        for (std::size_t earlier = 0; earlier < FieldIndex; ++earlier) {
          if (selected[earlier] != no_object_member &&
              names[earlier] == name) {
            value_index = selected[earlier];
            break;
          }
        }
      }
    }
    if (value_index == no_object_member) {
      if constexpr (!is_optional_v<member_type>) {
        problem = engine::error{};
        problem.offset = ctx.doc == nullptr
                             ? 0
                             : static_cast<std::size_t>(object_token.begin);
        problem.code = engine::error_code::missing_field;
        problem.message = "missing field '";
        problem.message.append(name.data(), name.size());
        problem.message += "'";
        problem.path = "/" + escape_pointer_token(name);
        const std::string_view source =
            ctx.doc == nullptr ? std::string_view{}
                               : value_access::input_of(*ctx.doc);
        engine::locate_error(source, problem);
        ok = false;
      }
      return;
    }
    const auto fail_field = [&](engine::error inner) {
      std::string detail = std::move(inner.message);
      inner.message = "field '";
      inner.message.append(name.data(), name.size());
      inner.message += "': ";
      inner.message += detail;
      inner.path = "/" + escape_pointer_token(name) + inner.path;
      problem = std::move(inner);
      ok = false;
    };
    const scanner::token& value_token = ctx.tokens[value_index];
    if constexpr (is_fast_scalar_v<member_type>) {
      member_type& slot = out.*(descriptor.member);
      if (read_scalar_token_fast(ctx, value_token, slot)) {
        return;
      }
      engine::result<member_type> parsed =
          read_token_ctx<member_type>(ctx, value_index);
      if (!parsed) {
        fail_field(std::move(parsed.error()));
        return;
      }
      slot = std::move(*parsed);
      return;
    }
    engine::result<member_type> parsed =
        read_token_ctx<member_type>(ctx, value_index);
    if (!parsed) {
      fail_field(std::move(parsed.error()));
      return;
    }
    out.*(descriptor.member) = std::move(*parsed);
  });
  return ok;
}

template <class T>
engine::result<T> read_token_ctx(const read_context& ctx,
                                 std::uint32_t token_index) {
  using bare = bare_t<T>;
  const scanner::token* token = nullptr;
  if (ctx.tokens != nullptr && token_index < ctx.token_count) {
    token = ctx.tokens + token_index;
  }
  if constexpr (std::is_same_v<bare, bool>) {
    if (token == nullptr ||
        (token->kind != scanner::token_kind::true_value &&
         token->kind != scanner::token_kind::false_value)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected boolean");
    }
    return static_cast<T>(token->kind == scanner::token_kind::true_value);
  } else if constexpr (std::is_integral_v<bare> &&
                       !std::is_same_v<bare, bool>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected integer");
    }
    const std::string_view text = token_slice(ctx, *token);
    if constexpr (std::is_unsigned_v<bare>) {
      if (!text.empty() && text.front() == '-') {
        if (text.size() == 2 && text[1] == '0') {
          return static_cast<T>(0);
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      std::uint64_t raw = 0;
      if (!parse_u64_lexeme(text, raw)) {
        if (has_fraction_or_exponent(text)) {
          return fail_token<T>(ctx.doc, token,
                               engine::error_code::type_mismatch,
                               "expected integer");
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      if (raw >
          static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      return static_cast<T>(raw);
    } else {
      std::int64_t raw = 0;
      if (!parse_i64_ascii_short(text.data(), text.size(), raw)) {
        if (has_fraction_or_exponent(text)) {
          return fail_token<T>(ctx.doc, token,
                               engine::error_code::type_mismatch,
                               "expected integer");
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(ctx.doc, token,
                             engine::error_code::out_of_range,
                             "integer out of range");
      }
      return static_cast<T>(raw);
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected number");
    }
    const std::string_view text = token_slice(ctx, *token);
    const double raw = parse_double_lexeme(text);
    if (ctx.strict_underflow && raw == 0.0 &&
        lexeme_has_nonzero_digit(text)) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    if (!std::isfinite(raw)) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    return narrowed;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (token == nullptr || !token_is_string(*token)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{token_content(ctx, *token)};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token == nullptr || !token_is_string(*token)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{token_content(ctx, *token)};
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (token == nullptr) {
      return fail_token<T>(ctx.doc, token, engine::error_code::missing_key,
                           "missing value");
    }
    if (token->kind == scanner::token_kind::null_value) {
      return T{std::nullopt};
    }
    engine::result<inner_type> inner =
        read_token_ctx<inner_type>(ctx, token_index);
    if (!inner) {
      return std::unexpected<engine::error>{std::move(inner.error())};
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (token == nullptr || token->kind != scanner::token_kind::array) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected array");
    }
    T out{};
    out.reserve(token->count);
    const std::uint32_t end = token->subtree_end;
    if (end > ctx.token_count) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    const scanner::token* const tokens = ctx.tokens;
    std::uint32_t current = token_index + 1;
    std::size_t element_index = 0;
    const field_metadata* element_meta = nullptr;
    while (current < end) {
      const scanner::token* child = tokens + current;
      if constexpr (is_fast_scalar_v<element_type>) {
        element_type slot{};
        if (read_scalar_token_fast(ctx, *child, slot)) {
          out.push_back(std::move(slot));
          ++element_index;
          current = child->subtree_end != 0 ? child->subtree_end : current + 1;
          continue;
        }
      }
      if constexpr (reflectable<element_type> && !has_bases<element_type>) {
        using descriptors_type = std::remove_cvref_t<decltype(
            reflect_fields(std::declval<const element_type&>()))>;
        constexpr std::size_t element_fields =
            std::tuple_size_v<descriptors_type>;
        if (child->kind == scanner::token_kind::object &&
            element_fields <= 64) {
          out.emplace_back();
          element_type& slot = out.back();
          const auto& descriptors = reflect_fields(slot);
          if (element_meta == nullptr) {
            element_meta = &metadata_for(descriptors);
          }
          engine::error problem;
          if (read_object_fields(ctx, current, *child, slot, descriptors,
                                 *element_meta, problem)) {
            ++element_index;
            current = child->subtree_end;
            continue;
          }
          out.pop_back();
          problem.path = "/" + std::to_string(element_index) + problem.path;
          return std::unexpected<engine::error>{std::move(problem)};
        }
      }
      engine::result<element_type> parsed =
          read_token_ctx<element_type>(ctx, current);
      if (!parsed) {
        engine::error problem = std::move(parsed.error());
        problem.path = "/" + std::to_string(element_index) + problem.path;
        return std::unexpected<engine::error>{std::move(problem)};
      }
      out.push_back(std::move(*parsed));
      ++element_index;
      current = child->subtree_end != 0 ? child->subtree_end : current + 1;
    }
    return out;
  } else if constexpr (is_fixed_sequence_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::array) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected array");
    }
    constexpr std::size_t expected = std::tuple_size_v<bare>;
    if (token->count != expected) {
      return fail_token<T>(
          ctx.doc, token, engine::error_code::type_mismatch,
          "array size mismatch: expected " + std::to_string(expected));
    }
    const std::uint32_t end = token->subtree_end;
    if (end > ctx.token_count) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    T out{};
    std::uint32_t current = token_index + 1;
    bool ok = true;
    engine::error problem;
    for_each_index<expected>([&](auto constant) {
      constexpr std::size_t Index = decltype(constant)::value;
      if (!ok) {
        return;
      }
      ok = read_fixed_element_tokens<bare, Index>(ctx, current, end, out,
                                                  problem);
    });
    if (!ok) {
      if (problem.message.empty()) {
        return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                             "invalid array bounds");
      }
      return std::unexpected<engine::error>{std::move(problem)};
    }
    if (current != end) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    return out;
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "map key type is not supported by reflection");
    } else {
      if (token == nullptr || token->kind != scanner::token_kind::object) {
        return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                             "expected object");
      }
      return read_map_tokens<bare>(ctx, token_index, *token);
    }
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (has_enum_table<bare>) {
      if (token == nullptr || !token_is_string(*token)) {
        return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                             "expected enum name");
      }
      const std::string_view text = token_content(ctx, *token);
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
        return fail_token<T>(
            ctx.doc, token, engine::error_code::type_mismatch,
            "unknown enum value '" + std::string{text} + "'");
      }
      return result_value;
    } else {
      using underlying = std::underlying_type_t<bare>;
      engine::result<underlying> parsed =
          read_token_ctx<underlying>(ctx, token_index);
      if (!parsed) {
        return std::unexpected<engine::error>{std::move(parsed.error())};
      }
      return static_cast<bare>(*parsed);
    }
  } else if constexpr (has_bases<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    return read_inherited_object<bare>(ctx, token_index);
  } else if constexpr (reflectable<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    bare out{};
    static_assert(
        engine::detail::inheritance_names_unique<bare>(),
        "reflect.engine.reflection: duplicate serialized field name across "
        "inherited and own reflected fields; every field name must be unique "
        "across the base hierarchy and the derived type");
    const auto& descriptors = reflect_fields(out);
    using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
    constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
    if constexpr (field_count <= 64) {
      const field_metadata& meta = metadata_for(descriptors);
      engine::error problem;
      if (read_object_fields(ctx, token_index, *token, out, descriptors, meta,
                             problem)) {
        return out;
      }
      return std::unexpected<engine::error>{std::move(problem)};
    }
    return read_object_legacy<bare>(ctx, token_index);
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
    return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                         "type is not supported by reflection");
  }
}

template <class T>
engine::result<T> read_token(const document* doc, std::uint32_t token_index) {
  read_context ctx;
  if (doc != nullptr) {
    ctx.doc = doc;
    ctx.tokens = value_access::token_data_of(*doc);
    ctx.token_count = value_access::token_size_of(*doc);
    ctx.data = value_access::input_data(*doc);
    ctx.first_wins =
        value_access::policy_of(*doc) ==
        engine::format::duplicate_keys::first_wins;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    if (ctx.token_count != 0U) {
      reflect::sanitize::runtime::check_ondemand_token_index_witness(
          ctx.token_count, token_index,
          reflect::sanitize::runtime::site_ondemand_token_index);
    }
#endif
  }
  return read_token_ctx<T>(ctx, token_index);
}

template <class T>
engine::result<T> read_ondemand(const value& input) {
  return read_token<T>(value_access::doc_of(input),
                       value_access::index_of(input));
}

// Success-only direct typed parse. The structural scanner validates syntax,
// options, and duplicate policies once, then the typed extractor runs over
// the compact tape. Any failure returns false so callers can run their full
// parser/DOM path and reproduce canonical diagnostics and offsets.
template <class T>
bool direct_parse(std::string_view input,
                  const engine::format::parse_options& options, T& out) {
  direct_reader reader{input, options};
  T candidate{};
  if (reader.read(candidate)) {
    out = std::move(candidate);
    return true;
  }
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return false;
  }
  const read_context ctx = document_read_context(*doc, true);
  engine::result<T> parsed = read_token_ctx<T>(ctx, 0);
  if (!parsed) {
    return false;
  }
  out = std::move(*parsed);
  return true;
}

// Typed on-demand parse with at most one scanner pass and one tape extraction
// after the direct reader declines the input. Repeated extraction on failure
// would multiply diagnostics work and slow deep malformed inputs.
template <class T>
engine::result<T> parse_ondemand_typed(
    std::string_view input, const engine::format::parse_options& options) {
  direct_reader reader{input, options};
  T candidate{};
  if (reader.read(candidate)) {
    return candidate;
  }
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  return read_token<T>(&*doc, 0);
}

template <class T>
engine::result<T> read_object_legacy(const read_context& ctx,
                                     std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{ctx.doc, token_index};
  bare out{};
  const auto& descriptors = reflect_fields(out);
  engine::error current;
  bool ok = true;
  std::apply(
      [&](const auto&... descriptor) {
        auto convert_field = [&](const auto& item) {
          if (!ok) {
            return;
          }
          using member_type =
              std::remove_cvref_t<decltype(out.*(item.member))>;
          static_assert(reflection_supported<member_type>(),
                        unsupported_field_message<T, member_type>());
          std::optional<value> found = input.find(item.name);
          if (!found.has_value()) {
            if constexpr (!is_optional_v<member_type>) {
              current = engine::error{};
              current.offset = input.offset();
              current.code = engine::error_code::missing_field;
              current.message = "missing field '";
              current.message.append(item.name.data(), item.name.size());
              current.message += "'";
              current.path = "/" + escape_pointer_token(item.name);
              engine::locate_error(input.source(), current);
              ok = false;
            }
            return;
          }
          engine::result<member_type> parsed = read_token_ctx<member_type>(
              ctx, value_access::index_of(*found));
          if (!parsed) {
            engine::error problem = std::move(parsed.error());
            std::string detail_message = std::move(problem.message);
            current = std::move(problem);
            current.message = "field '";
            current.message.append(item.name.data(), item.name.size());
            current.message += "': ";
            current.message += detail_message;
            current.path =
                "/" + escape_pointer_token(item.name) + current.path;
            ok = false;
            return;
          }
          out.*(item.member) = std::move(*parsed);
        };
        (convert_field(descriptor), ...);
      },
      descriptors);
  if (!ok) {
    return std::unexpected<engine::error>{std::move(current)};
  }
  return out;
}

template <class T>
engine::result<T> read_inherited_object(const read_context& ctx,
                                        std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{ctx.doc, token_index};
  bare out{};
  engine::error current;
  std::vector<std::string_view> declared_names;
  const bool finished = engine::detail::for_each_field_while(
      out, [&](std::string_view name, auto& member) -> bool {
        for (const std::string_view existing : declared_names) {
          if (existing == name) {
            current = engine::error{};
            current.offset = input.offset();
            current.code = engine::error_code::duplicate_key;
            current.message = "duplicate reflected field name '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_pointer_token(name);
            engine::locate_error(input.source(), current);
            return false;
          }
        }
        declared_names.push_back(name);
        using member_type = std::remove_cvref_t<decltype(member)>;
        static_assert(reflection_supported<member_type>(),
                      unsupported_field_message<bare, member_type>());
        std::optional<value> found = input.find(name);
        if (!found.has_value()) {
          if constexpr (!is_optional_v<member_type>) {
            current = engine::error{};
            current.offset = input.offset();
            current.code = engine::error_code::missing_field;
            current.message = "missing field '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_pointer_token(name);
            engine::locate_error(input.source(), current);
            return false;
          }
          return true;
        }
        engine::result<member_type> parsed = read_token_ctx<member_type>(
            ctx, value_access::index_of(*found));
        if (!parsed) {
          engine::error problem = std::move(parsed.error());
          std::string detail_message = std::move(problem.message);
          current = std::move(problem);
          current.message = "field '";
          current.message.append(name.data(), name.size());
          current.message += "': ";
          current.message += detail_message;
          current.path =
              "/" + escape_pointer_token(name) + current.path;
          return false;
        }
        member = std::move(*parsed);
        return true;
      });
  if (!finished) {
    return std::unexpected<engine::error>{std::move(current)};
  }
  return out;
}

}  // namespace detail

template <class T>
engine::result<T> parse(std::string_view input,
                        const engine::format::parse_options& options) {
  static_assert(
      !engine::contains_string_view_v<T>,
      "reflect::json::ondemand::parse<T> cannot return string_view members: "
      "escaped strings are decoded into a temporary document; use "
      "from_document/get on a live document or store strings as std::string");
  return detail::parse_ondemand_typed<T>(input, options);
}

// Compatibility specialization for the historical top-level string_view use
// case: unescaped strings are zero-copy views into the caller-owned input.
// Escaped strings would require a temporary decode buffer and are rejected.
template <>
inline engine::result<std::string_view> parse<std::string_view>(
    std::string_view input, const engine::format::parse_options& options) {
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  const value root_value = doc->root();
  if (!root_value.is_string()) {
    return detail::fail_on(root_value, engine::error_code::type_mismatch,
                           "expected string");
  }
  const std::string_view raw = root_value.raw_string();
  if (raw.find('\\') != std::string_view::npos) {
    return detail::fail_on(root_value, engine::error_code::type_mismatch,
                           "escaped string cannot be returned as string_view");
  }
  return raw;
}

template <class T>
engine::result<T> parse(std::string_view input) {
  return parse<T>(input, engine::format::parse_options{});
}

}  // namespace reflect::json::ondemand
