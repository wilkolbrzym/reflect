module;

#include <bit>
#include <charconv>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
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

export namespace reflect::json::ondemand {

class document;
class value;
class array_view;
class object_view;
class raw_json_string;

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

// Unsigned decimal parse used by number_type()/get_uint64(). Rejects signs,
// fractions, exponents, and magnitudes above UINT64_MAX.
// Short decimal integer fast path for validated number tokens. Falls back to
// the SIMD parser for 19-digit magnitudes so boundary behavior stays exact.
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
  if (digits > 18) {
    return false;
  }
  std::uint64_t value = 0;
  for (; index < size; ++index) {
    const unsigned digit = static_cast<unsigned char>(data[index] - '0');
    if (digit > 9U) {
      return false;
    }
    value = value * 10U + digit;
  }
  out = negative ? -static_cast<std::int64_t>(value)
                 : static_cast<std::int64_t>(value);
  return true;
}

inline bool parse_u64_lexeme(std::string_view lexeme,
                             std::uint64_t& out) noexcept {
  if (lexeme.empty() || lexeme.size() > 20) {
    return false;
  }
  std::uint64_t value = 0;
  for (const char c : lexeme) {
    if (c < '0' || c > '9') {
      return false;
    }
    const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
    if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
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
  if (has_fraction_or_exponent(lexeme)) {
    return number_type::floating_point;
  }
  std::int64_t signed_value = 0;
  if (reflect::simd::parse_i64_fast(lexeme.data(), lexeme.size(),
                                    signed_value)) {
    return number_type::signed_integer;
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
// libc memcmp call for the common 1..7 byte key case with overlapping loads.
inline bool bytes_equal(const char* left, const char* right,
                        std::size_t size) noexcept {
  if (size >= 8) {
    return std::memcmp(left, right, size) == 0;
  }
  if (size >= 4) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, left, 4);
    std::memcpy(&b, right, 4);
    if (a != b) {
      return false;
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
    std::memcpy(&a, left + size - 2, 2);
    std::memcpy(&b, right + size - 2, 2);
    return a == b;
  }
  return size == 0 || left[0] == right[0];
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
  if (power < -22 || power > 22) {
    return false;
  }
  double value = static_cast<double>(mantissa);
  if (power > 0) {
    value *= decimal_powers_of_ten[power];
  } else if (power < 0) {
    value /= decimal_powers_of_ten[-power];
  }
  out = negative ? -value : value;
  return true;
}

[[gnu::noinline]] inline double parse_double_lexeme_slow(
    std::string_view lexeme) noexcept {
  std::int64_t integer = 0;
  if (reflect::simd::parse_i64_fast(lexeme.data(), lexeme.size(), integer)) {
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
        max_depth_{engine::format::effective_max_depth(options)} {}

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

  [[gnu::always_inline]] inline bool read_plain_string(std::string_view& out) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const char* const base = data_;
    const char* const end = base + size_;
    const char* const start = base + pos_ + 1;
    const char* cursor = start;
    while (static_cast<std::size_t>(end - cursor) >= 8U) {
      std::uint64_t word = 0;
      std::memcpy(&word, cursor, 8);
      const std::uint64_t hit = special_string_bytes(word);
      if (hit != 0) {
        cursor += static_cast<std::size_t>(std::countr_zero(hit)) / 8U;
        if (*cursor != '"') {
          return false;
        }
        out = std::string_view{start,
                               static_cast<std::size_t>(cursor - start)};
        pos_ = static_cast<std::size_t>(cursor - base) + 1;
        return true;
      }
      cursor += 8;
    }
    while (cursor < end) {
      if (*cursor == '"') {
        out = std::string_view{start,
                               static_cast<std::size_t>(cursor - start)};
        pos_ = static_cast<std::size_t>(cursor - base) + 1;
        return true;
      }
      const unsigned char c = static_cast<unsigned char>(*cursor);
      if (c == '\\' || c < 0x20U || c >= 0x80U) {
        return false;
      }
      ++cursor;
    }
    return false;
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
    if (power < -22 || power > 22) {
      return false;
    }
    double value = static_cast<double>(mantissa);
    if (power > 0) {
      value *= decimal_powers_of_ten[power];
    } else if (power < 0) {
      value /= decimal_powers_of_ten[-power];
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
    const std::size_t length = expected.size();
    if (size_ - pos_ < length + 2U) {
      return false;
    }
    for (const char c : expected) {
      const unsigned char byte = static_cast<unsigned char>(c);
      if (byte < 0x20U || byte >= 0x80U || byte == '\\' || byte == '"') {
        return false;
      }
    }
    const char* const key = data_ + pos_ + 1;
    if (key[length] != '"') {
      return false;
    }
    if (length != 0 && !bytes_equal(key, expected.data(), length)) {
      return false;
    }
    pos_ += length + 2U;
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
};

template <class T>
bool direct_parse(std::string_view input,
                  const engine::format::parse_options& options, T& out);

}  // namespace detail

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
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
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
  bool valid() const noexcept { return !index_.empty(); }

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
  std::size_t token_count() const noexcept { return index_.size(); }

 private:
  friend class value;
  friend class raw_json_string;
  friend class array_view;
  friend class object_view;
  friend class owning_document;
  friend struct detail::value_access;

  const scanner::token* token_at(std::uint32_t token_index) const noexcept {
    if (token_index >= index_.size()) {
      return nullptr;
    }
    return &index_.at(token_index);
  }

  std::string_view slice(const scanner::token& item) const noexcept {
    return std::string_view{input_.data() + item.begin,
                            static_cast<std::size_t>(item.end - item.begin)};
  }

  std::string_view decode_token(const scanner::token& item) const;
  std::string_view string_content(const scanner::token& item) const;

  std::string_view input_;
  scanner::structural_index index_;
  // Stable per-token decoded-string cache (references survive rehash).
  mutable std::unordered_map<std::uint32_t, std::string> decoded_cache_;
  engine::format::duplicate_keys duplicate_policy_ =
      engine::format::duplicate_keys::last_wins;
  bool validate_utf8_ = true;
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
  raw_json_string(const document* doc, std::uint32_t index) noexcept
      : doc_(doc), index_(index) {}

  const document* doc_ = nullptr;
  std::uint32_t index_ = 0;
};

class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept
      : doc_(doc), index_(token_index) {}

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
  // Computed from the compact tape; O(tokens before this value).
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
  std::uint32_t index_ = 0;
};

namespace detail {

// Raw access to the owning document and its structural tape. Used by the
// typed extraction loops to avoid repeated bounds checks and value wrapping.
struct value_access {
  static const document* doc_of(const value& input) noexcept {
    return input.doc_;
  }

  static std::uint32_t index_of(const value& input) noexcept {
    return input.index_;
  }

  static std::uint32_t token_count(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.index_.size());
  }

  static const scanner::token* token_data(const document& doc) noexcept {
    return doc.index_.empty() ? nullptr : &doc.index_.at(0);
  }

  static std::string_view input_of(const document& doc) noexcept {
    return doc.input_;
  }

  static const char* input_data(const document& doc) noexcept {
    return doc.input_.data();
  }

  static const scanner::token* token_data_of(const document& doc) noexcept {
    return doc.index_.empty() ? nullptr : doc.index_.tokens().data();
  }

  static std::uint32_t token_size_of(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.index_.size());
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
      return doc_ == other.doc_ && index_ == other.index_ &&
             end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class array_view;
    iterator(const document* doc, std::uint32_t index,
             std::uint32_t end) noexcept
        : doc_(doc), index_(index), end_(end) {}
    const document* doc_ = nullptr;
    std::uint32_t index_ = 0;
    std::uint32_t end_ = 0;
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
  array_view(const document* doc, std::uint32_t first, std::uint32_t end,
             std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  std::uint32_t first_ = 0;
  std::uint32_t end_ = 0;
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
    iterator(const document* doc, std::uint32_t key,
             std::uint32_t end) noexcept
        : doc_(doc), key_(key), end_(end) {}
    const document* doc_ = nullptr;
    std::uint32_t key_ = 0;
    std::uint32_t end_ = 0;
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
  object_view(const document* doc, std::uint32_t first, std::uint32_t end,
              std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  std::uint32_t first_ = 0;
  std::uint32_t end_ = 0;
  std::uint32_t count_ = 0;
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
  if (doc_ == nullptr) {
    return false;
  }
  const scanner::token* item = doc_->token_at(index_);
  return item != nullptr && item->is_string();
}

inline bool raw_json_string::is_escaped() const noexcept {
  if (doc_ == nullptr) {
    return false;
  }
  const scanner::token* item = doc_->token_at(index_);
  return item != nullptr &&
         item->kind == scanner::token_kind::string_escaped;
}

inline std::string_view raw_json_string::raw() const noexcept {
  if (doc_ == nullptr) {
    return {};
  }
  const scanner::token* item = doc_->token_at(index_);
  if (item == nullptr || !item->is_string()) {
    return {};
  }
  return std::string_view{
      doc_->input_.data() + item->begin + 1,
      static_cast<std::size_t>(item->end - item->begin - 2)};
}

inline std::string_view raw_json_string::value() const noexcept {
  if (doc_ == nullptr) {
    return {};
  }
  const scanner::token* item = doc_->token_at(index_);
  if (item == nullptr || !item->is_string()) {
    return {};
  }
  return doc_->string_content(*item);
}

inline bool raw_json_string::empty() const noexcept {
  return value().empty();
}

inline std::size_t raw_json_string::size() const noexcept {
  return value().size();
}

// ---------------------------------------------------------------------------
// value definitions

inline const scanner::token* value::token() const noexcept {
  if (doc_ == nullptr) {
    return nullptr;
  }
  return doc_->token_at(index_);
}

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
      if (reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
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
  return item != nullptr && item->is_string();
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
  return item != nullptr && !item->is_container();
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
  const auto& tokens = doc_->index_.tokens();
  if (index_ >= tokens.size()) {
    return 0;
  }
  std::size_t depth = 0;
  std::uint32_t position = 0;
  while (position < index_) {
    const scanner::token& current = tokens[position];
    if (current.is_container()) {
      const std::uint32_t subtree_end = current.subtree_end;
      if (subtree_end > position + 1 &&
          subtree_end <= static_cast<std::uint32_t>(tokens.size())) {
        if (index_ < subtree_end) {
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
  if (!detail::parse_i64_ascii_short(text.data(), text.size(), parsed) &&
      !reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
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
  if (item == nullptr || !item->is_string()) {
    return {};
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
  if (reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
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
  if (text.empty() || text.front() == '-' ||
      detail::has_fraction_or_exponent(text)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  std::uint64_t parsed = 0;
  if (!detail::parse_u64_lexeme(text, parsed)) {
    return detail::fail_on(*this, engine::error_code::out_of_range,
                           "integer out of range");
  }
  return parsed;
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
  if (item == nullptr || !item->is_string()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected string");
  }
  return raw_json_string(doc_, index_);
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
  if (item == nullptr || !item->is_string()) {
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
  if (item == nullptr || !item->is_container()) {
    return 0;
  }
  return item->count;
}

inline bool value::empty() const noexcept { return size() == 0; }

template <std::size_t FixedSize>
inline value value::find_key_scan(const char* key_data,
                                  std::size_t key_size) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object ||
      doc_ == nullptr) {
    return {};
  }
  const scanner::structural_index& index = doc_->index_;
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(index.size());
  const std::uint32_t end = item->subtree_end;
  if (token_total == 0 || end > token_total) {
    return {};
  }
  const scanner::token* const tokens = index.tokens().data();
  const scanner::token* cursor = tokens + index_ + 1;
  const scanner::token* const limit = tokens + end;
  const bool first_wins = doc_->duplicate_policy_ ==
                          engine::format::duplicate_keys::first_wins;
  const char* const input_data = doc_->input_.data();
  value matched;
  while (cursor < limit) {
    if (cursor + 1 >= limit) {
      return {};
    }
    const scanner::token& key_token = *cursor;
    const scanner::token& value_token = cursor[1];
    bool matches = false;
    if (key_token.kind == scanner::token_kind::string) {
      const std::size_t length =
          static_cast<std::size_t>(key_token.end - key_token.begin - 2);
      const char* const stored = input_data + key_token.begin + 1;
      if constexpr (FixedSize != 0) {
        matches = length == FixedSize &&
                  detail::bytes_equal(stored, key_data, FixedSize);
      } else {
        matches = length == key_size &&
                  (key_size == 0 ||
                   (stored[0] == key_data[0] &&
                    detail::bytes_equal(stored, key_data, key_size)));
      }
    } else {
      const std::string_view decoded = doc_->string_content(key_token);
      if constexpr (FixedSize != 0) {
        matches = decoded.size() == FixedSize &&
                  detail::bytes_equal(decoded.data(), key_data, FixedSize);
      } else {
        matches = decoded.size() == key_size &&
                  (key_size == 0 ||
                   (decoded.front() == key_data[0] &&
                    detail::bytes_equal(decoded.data(), key_data, key_size)));
      }
    }
    if (matches) {
      const std::uint32_t value_index =
          static_cast<std::uint32_t>(cursor - tokens) + 1;
      if (first_wins) {
        return value(doc_, value_index);
      }
      matched = value(doc_, value_index);
    }
    cursor = value_token.is_container() ? tokens + value_token.subtree_end
                                        : cursor + 2;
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
  const scanner::token* const tokens = doc_->index_.tokens().data();
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc_->index_.size());
  const std::uint32_t end = item->subtree_end;
  if (tokens == nullptr || end > token_total) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  for (std::size_t i = 0; i < element_index; ++i) {
    if (current >= end) {
      return {};
    }
    const scanner::token* child = tokens + current;
    current = child->is_container() ? child->subtree_end : current + 1;
  }
  if (current >= end) {
    return {};
  }
  return value(doc_, current);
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
      member_index >= item->count) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  for (std::size_t i = 0; i < member_index; ++i) {
    const scanner::token* value_token = doc_->token_at(current + 1);
    if (value_token == nullptr) {
      return {};
    }
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  const scanner::token* key_token = doc_->token_at(current);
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
  return array_view(doc_, index_ + 1, item->subtree_end, item->count);
}

inline object_view value::members() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return object_view{};
  }
  return object_view(doc_, index_ + 1, item->subtree_end, item->count);
}

inline object_view value::items() const noexcept { return members(); }

inline value array_view::iterator::operator*() const noexcept {
  return value(doc_, index_);
}

inline array_view::iterator& array_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && index_ < end_) {
    const scanner::token& item = doc_->index_.at(index_);
    if (item.is_container()) {
      index_ = item.subtree_end;
    } else {
      ++index_;
    }
  }
  return *this;
}

inline member_view object_view::iterator::operator*() const noexcept {
  if (doc_ == nullptr) {
    return member_view{std::string_view{}, value{}};
  }
  const scanner::token& key_token = doc_->index_.at(key_);
  return member_view{doc_->string_content(key_token), value(doc_, key_ + 1)};
}

inline object_view::iterator& object_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && key_ < end_) {
    if (key_ + 1 >= doc_->index_.size()) {
      key_ = end_;
      return *this;
    }
    const scanner::token& value_token = doc_->index_.at(key_ + 1);
    if (value_token.is_container()) {
      key_ = value_token.subtree_end;
    } else {
      key_ += 2;
    }
  }
  return *this;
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
    const scanner::token& item) const {
  const auto cached = decoded_cache_.find(item.begin);
  if (cached != decoded_cache_.end()) {
    return cached->second;
  }
  const std::string_view body = input_.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
  std::string storage;
  storage.reserve(body.size());
  engine::error error;
  if (!scanner::decode_string(body, static_cast<std::size_t>(item.begin) + 1,
                              storage, error, validate_utf8_)) {
    return {};
  }
  const auto [inserted, added] =
      decoded_cache_.emplace(item.begin, std::move(storage));
  static_cast<void>(added);
  return inserted->second;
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
  doc.duplicate_policy_ = options.duplicates;
  doc.validate_utf8_ = options.validate_utf8;
  return doc;
}

inline value document::root() const noexcept {
  if (index_.empty()) {
    return {};
  }
  return value(this, 0);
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
engine::result<T> read_object_legacy(const document* doc,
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
      if (!parse_i64_ascii_short(text.data(), text.size(), raw) &&
          !reflect::simd::parse_i64_fast(text.data(), text.size(), raw)) {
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
  current = child->is_container() ? child->subtree_end : current + 1;
  return true;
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
      current = value_token->is_container() ? value_token->subtree_end
                                            : current + 2;
      continue;
    }
    engine::result<mapped_type> parsed =
        read_token_ctx<mapped_type>(ctx, current + 1);
    if (!parsed) {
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
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  return out;
}

template <class T, class Tuple, std::size_t... Index>
bool read_object_tokens(const read_context& ctx, std::uint32_t token_index,
                        const scanner::token& object_token, T& out,
                        const Tuple& descriptors, const field_metadata& meta,
                        std::index_sequence<Index...>) {
  const std::uint32_t end = object_token.subtree_end;
  if (end > ctx.token_count) {
    return false;
  }
  const scanner::token* const tokens = ctx.tokens;
  const bool first_wins = ctx.first_wins;
  constexpr std::size_t field_count = sizeof...(Index);
  if (object_token.count == field_count) {
    // Fast path: members appear exactly once in descriptor order. This is the
    // common case for generated and hand-written JSON records and compiles to
    // straight-line per-field code. Any mismatch falls through to the general
    // lookup path below, and ultimately to the legacy diagnostic path.
    std::uint32_t current = token_index + 1;
    bool in_order = true;
    for_each_index<field_count>([&](auto constant) {
      constexpr std::size_t FieldIndex = decltype(constant)::value;
      if (!in_order) {
        return;
      }
      if (current + 1 >= end) {
        in_order = false;
        return;
      }
      const scanner::token* key_token = tokens + current;
      const scanner::token* value_token = tokens + current + 1;
      if (!key_token->is_string()) {
        in_order = false;
        return;
      }
      const auto& descriptor = std::get<FieldIndex>(descriptors);
      const std::string_view expected_name = descriptor.name;
      bool key_matches = false;
      if (key_token->kind == scanner::token_kind::string) {
        const std::size_t key_length = static_cast<std::size_t>(
            key_token->end - key_token->begin - 2);
        key_matches =
            key_length == expected_name.size() &&
            (key_length == 0 ||
             bytes_equal(ctx.data + key_token->begin + 1,
                         expected_name.data(), key_length));
      } else {
        const std::string_view key = token_content(ctx, *key_token);
        key_matches =
            key.size() == expected_name.size() &&
            (key.size() == 0 ||
             bytes_equal(key.data(), expected_name.data(), key.size()));
      }
      if (!key_matches) {
        in_order = false;
        return;
      }
      using member_type =
          field_member_t<T, std::remove_cvref_t<decltype(descriptor)>>;
      member_type& slot = out.*(descriptor.member);
      if constexpr (is_fast_scalar_v<member_type>) {
        if (!read_scalar_token_fast(ctx, *value_token, slot)) {
          in_order = false;
          return;
        }
      } else {
        engine::result<member_type> parsed =
            read_token_ctx<member_type>(ctx, current + 1);
        if (!parsed) {
          in_order = false;
          return;
        }
        slot = std::move(*parsed);
      }
      const std::uint32_t next =
          value_token->is_container() ? value_token->subtree_end
                                      : current + 2;
      if (next > end) {
        in_order = false;
        return;
      }
      current = next;
    });
    if (in_order && current == end) {
      return true;
    }
  }
  const auto names = collect_field_names(descriptors);
  const bool names_match = field_names_match_metadata(meta, names);
  std::uint64_t seen = 0;
  std::uint32_t current = token_index + 1;
  while (current < end) {
    if (current + 1 >= end) {
      return false;
    }
    const scanner::token* key_token = tokens + current;
    const scanner::token* value_token = tokens + current + 1;
    if (key_token->kind != scanner::token_kind::string &&
        key_token->kind != scanner::token_kind::string_escaped) {
      return false;
    }
    const std::string_view key = token_content(ctx, *key_token);
    const std::uint8_t field_index =
        lookup_field(meta, names, names_match, key);
    if (field_index != field_metadata::no_field) {
      bool broken = false;
      const bool handled = dispatch_field_index(
          field_index,
          [&](auto constant) {
            constexpr std::size_t FieldIndex = decltype(constant)::value;
            const auto& descriptor = std::get<FieldIndex>(descriptors);
            const std::uint64_t bit = std::uint64_t{1} << FieldIndex;
            if ((seen & bit) != 0 && first_wins) {
              return;
            }
            using member_type =
                field_member_t<T, std::remove_cvref_t<decltype(descriptor)>>;
            member_type& slot = out.*(descriptor.member);
            if constexpr (is_fast_scalar_v<member_type>) {
              if (!read_scalar_token_fast(ctx, *value_token, slot)) {
                broken = true;
                return;
              }
            } else {
              engine::result<member_type> parsed =
                  read_token_ctx<member_type>(ctx, current + 1);
              if (!parsed) {
                broken = true;
                return;
              }
              slot = std::move(*parsed);
            }
            seen |= bit;
          },
          std::index_sequence<Index...>{});
      if (!handled || broken) {
        return false;
      }
    }
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  using descriptors_type = std::remove_cvref_t<Tuple>;
  constexpr std::uint64_t required =
      required_field_mask<T, descriptors_type>(std::index_sequence<Index...>{});
  return (seen & required) == required;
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
      if (!parse_i64_ascii_short(text.data(), text.size(), raw) &&
          !reflect::simd::parse_i64_fast(text.data(), text.size(), raw)) {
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
    if (token == nullptr || !token->is_string()) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{token_content(ctx, *token)};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token == nullptr || !token->is_string()) {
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
          current = child->is_container() ? child->subtree_end : current + 1;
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
          if (read_object_tokens(ctx, current, *child, slot, descriptors,
                                 *element_meta,
                                 std::make_index_sequence<element_fields>{})) {
            ++element_index;
            current = child->subtree_end;
            continue;
          }
          out.pop_back();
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
      current = child->is_container() ? child->subtree_end : current + 1;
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
      if (token == nullptr || !token->is_string()) {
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
      if (read_object_tokens(ctx, token_index, *token, out, descriptors, meta,
                             std::make_index_sequence<field_count>{})) {
        return out;
      }
    }
    return read_object_legacy<bare>(ctx.doc, token_index);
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
  read_context ctx;
  ctx.doc = &*doc;
  ctx.tokens = value_access::token_data_of(*doc);
  ctx.token_count = value_access::token_size_of(*doc);
  ctx.data = value_access::input_data(*doc);
  ctx.first_wins =
      value_access::policy_of(*doc) ==
      engine::format::duplicate_keys::first_wins;
  ctx.strict_underflow = true;
  engine::result<T> parsed = read_token_ctx<T>(ctx, 0);
  if (!parsed) {
    return false;
  }
  out = std::move(*parsed);
  return true;
}

template <class T>
engine::result<T> read_object_legacy(const document* doc,
                                     std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{doc, token_index};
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
          engine::result<member_type> parsed =
              read_ondemand<member_type>(*found);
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
        engine::result<member_type> parsed =
            read_ondemand<member_type>(*found);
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
  T direct{};
  if (detail::direct_parse(input, options, direct)) {
    return direct;
  }
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  return doc->root().template get<T>();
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
