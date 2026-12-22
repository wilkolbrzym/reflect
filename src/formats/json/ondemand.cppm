module;

#include <bit>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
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
concept reflectable = requires(const T& value_ref) { reflect_fields(value_ref); };

template <class T>
using bare_t = std::remove_cvref_t<T>;

template <class Pointer>
struct member_value {};

template <class M, class C>
struct member_value<M C::*> {
  using type = M;
};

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
      if (magnitude < 1000) {
        magnitude = magnitude * 10 + static_cast<int>(*cursor - '0');
      }
      ++cursor;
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

inline double parse_double_lexeme(std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return 0.0;
  }
  std::int64_t integer = 0;
  if (reflect::simd::parse_i64_fast(lexeme.data(), lexeme.size(), integer)) {
    if (integer == 0 && lexeme.front() == '-') {
      return -0.0;
    }
    return static_cast<double>(integer);
  }
  double fast = 0.0;
  if (fast_decimal_to_double(lexeme, fast)) {
    return fast;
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
    return read_typed(out);
  }

  bool finish() noexcept {
    skip_whitespace();
    return pos_ == size_;
  }

 private:
  void skip_whitespace() noexcept {
    while (pos_ < size_) {
      const char c = data_[pos_];
      if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
        return;
      }
      ++pos_;
    }
  }

  bool expect(char expected) noexcept {
    skip_whitespace();
    if (pos_ < size_ && data_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool read_plain_string(std::string_view& out) noexcept {
    skip_whitespace();
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const std::size_t start = ++pos_;
    for (;;) {
      if (pos_ + 8 <= size_) {
        std::uint64_t word = 0;
        std::memcpy(&word, data_ + pos_, sizeof(word));
        const std::uint64_t mask = special_string_bytes(word);
        if (mask == 0) {
          pos_ += 8;
          continue;
        }
        const std::size_t offset =
            static_cast<std::size_t>(std::countr_zero(mask)) / 8U;
        pos_ += offset;
      }
      if (pos_ >= size_) {
        return false;
      }
      const unsigned char c = static_cast<unsigned char>(data_[pos_]);
      if (c == '"') {
        out = std::string_view{data_ + start, pos_ - start};
        ++pos_;
        return true;
      }
      if (c == '\\' || c < 0x20U || c >= 0x80U) {
        return false;
      }
      ++pos_;
    }
  }

  bool read_i64(std::int64_t& out) noexcept {
    skip_whitespace();
    bool negative = false;
    if (pos_ < size_ && data_[pos_] == '-') {
      negative = true;
      ++pos_;
    }
    if (pos_ >= size_) {
      return false;
    }
    const char first = data_[pos_];
    std::uint64_t magnitude = 0;
    int digits = 0;
    if (first == '0') {
      ++pos_;
      ++digits;
      if (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
        return false;
      }
    } else if (first >= '1' && first <= '9') {
      do {
        if (digits >= 19) {
          return false;
        }
        magnitude = magnitude * 10U +
                    static_cast<std::uint64_t>(data_[pos_] - '0');
        ++digits;
        ++pos_;
      } while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9');
    } else {
      return false;
    }
    if (pos_ < size_) {
      const char next = data_[pos_];
      if (next == '.' || next == 'e' || next == 'E' ||
          (next >= '0' && next <= '9')) {
        return false;
      }
    }
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    if (negative) {
      if (magnitude > negative_limit) {
        return false;
      }
      if (magnitude == negative_limit) {
        out = std::numeric_limits<std::int64_t>::min();
      } else {
        out = -static_cast<std::int64_t>(magnitude);
      }
      return true;
    }
    if (magnitude > positive_limit) {
      return false;
    }
    out = static_cast<std::int64_t>(magnitude);
    return true;
  }

  bool read_double(double& out) noexcept {
    skip_whitespace();
    bool negative = false;
    if (pos_ < size_ && data_[pos_] == '-') {
      negative = true;
      ++pos_;
    }
    if (pos_ >= size_ || data_[pos_] < '0' || data_[pos_] > '9') {
      return false;
    }
    std::uint64_t mantissa = 0;
    int significant = 0;
    int fraction_digits = 0;
    bool any_nonzero = false;
    if (data_[pos_] == '0') {
      ++pos_;
      if (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
        return false;
      }
    } else {
      do {
        if (significant >= 15) {
          return false;
        }
        mantissa = mantissa * 10U +
                   static_cast<std::uint64_t>(data_[pos_] - '0');
        ++significant;
        any_nonzero = true;
        ++pos_;
      } while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9');
    }
    if (pos_ < size_ && data_[pos_] == '.') {
      ++pos_;
      if (pos_ >= size_ || data_[pos_] < '0' || data_[pos_] > '9') {
        return false;
      }
      do {
        const unsigned digit = static_cast<unsigned>(data_[pos_] - '0');
        ++fraction_digits;
        if (fraction_digits > 1000) {
          return false;
        }
        if (digit != 0 || any_nonzero) {
          if (significant >= 15) {
            return false;
          }
          mantissa = mantissa * 10U + digit;
          ++significant;
          any_nonzero = true;
        }
        ++pos_;
      } while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9');
    }
    int exponent = 0;
    if (pos_ < size_ && (data_[pos_] == 'e' || data_[pos_] == 'E')) {
      ++pos_;
      bool exponent_negative = false;
      if (pos_ < size_ && (data_[pos_] == '+' || data_[pos_] == '-')) {
        exponent_negative = data_[pos_] == '-';
        ++pos_;
      }
      if (pos_ >= size_ || data_[pos_] < '0' || data_[pos_] > '9') {
        return false;
      }
      int magnitude = 0;
      while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
        if (magnitude < 1000) {
          magnitude =
              magnitude * 10 + static_cast<int>(data_[pos_] - '0');
        }
        ++pos_;
      }
      exponent = exponent_negative ? -magnitude : magnitude;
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

  template <class T, class Tuple, std::size_t... Index>
  bool read_object_members(T& out, std::uint64_t& seen,
                           const Tuple& descriptors,
                           std::index_sequence<Index...>) {
    skip_whitespace();
    if (pos_ < size_ && data_[pos_] == '}') {
      ++pos_;
      return true;
    }
    for (;;) {
      std::string_view key;
      if (!read_plain_string(key)) {
        return false;
      }
      if (!expect(':')) {
        return false;
      }
      bool matched = false;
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
        member_type& slot = out.*(descriptor.member);
        if (!read_typed(slot)) {
          broken = true;
          return true;
        }
        seen |= bit;
        return true;
      };
      matched = (try_field.template operator()<Index>() || ...);
      if (broken || !matched) {
        return false;
      }
      skip_whitespace();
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
        return true;
      }
      return false;
    }
  }

  template <class T>
  bool read_typed(T& out) {
    using bare = bare_t<T>;
    if constexpr (std::is_same_v<bare, bool>) {
      skip_whitespace();
      if (pos_ + 4 <= size_ &&
          std::memcmp(data_ + pos_, "true", 4) == 0) {
        pos_ += 4;
        out = true;
        return true;
      }
      if (pos_ + 5 <= size_ &&
          std::memcmp(data_ + pos_, "false", 5) == 0) {
        pos_ += 5;
        out = false;
        return true;
      }
      return false;
    } else if constexpr (std::is_integral_v<bare>) {
      std::int64_t raw = 0;
      if (!read_i64(raw)) {
        return false;
      }
      if constexpr (std::is_signed_v<bare>) {
        if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
            raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
          return false;
        }
      } else {
        if (raw < 0 ||
            static_cast<std::uint64_t>(raw) >
                static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
          return false;
        }
      }
      out = static_cast<T>(raw);
      return true;
    } else if constexpr (std::is_floating_point_v<bare>) {
      double raw = 0.0;
      if (!read_double(raw) || !std::isfinite(raw)) {
        return false;
      }
      const bare narrowed = static_cast<bare>(raw);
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
      skip_whitespace();
      if (pos_ + 4 <= size_ &&
          std::memcmp(data_ + pos_, "null", 4) == 0) {
        pos_ += 4;
        out = std::nullopt;
        return true;
      }
      out.emplace();
      return read_typed(*out);
    } else if constexpr (is_vector_v<bare>) {
      using element_type = typename vector_traits<bare>::value_type;
      skip_whitespace();
      if (pos_ >= size_ || data_[pos_] != '[') {
        return false;
      }
      ++pos_;
      if (depth_ >= max_depth_) {
        return false;
      }
      ++depth_;
      skip_whitespace();
      if (pos_ < size_ && data_[pos_] == ']') {
        ++pos_;
        --depth_;
        return true;
      }
      if (out.capacity() < 16) {
        out.reserve(16);
      }
      for (;;) {
        if constexpr (std::is_same_v<element_type, bool>) {
          bool element = false;
          if (!read_typed(element)) {
            return false;
          }
          out.push_back(element);
        } else {
          out.emplace_back();
          if (!read_typed(out.back())) {
            return false;
          }
        }
        skip_whitespace();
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
          --depth_;
          return true;
        }
        return false;
      }
    } else if constexpr (engine::has_reflect_bases_v<bare>) {
      // Inherited types always take the full scanner path so base fields are
      // never dropped by this plain-ASCII shortcut.
      return false;
    } else if constexpr (reflectable<bare>) {
      skip_whitespace();
      if (pos_ >= size_ || data_[pos_] != '{') {
        return false;
      }
      ++pos_;
      if (depth_ >= max_depth_) {
        return false;
      }
      ++depth_;
      bare result{};
      if constexpr (!engine::detail::field_names_inspectable<bare>) {
        if (engine::detail::duplicate_flat_field_name(result).has_value()) {
          return false;
        }
      }
      const auto& descriptors = reflect_fields(result);
      using descriptors_type =
          std::remove_cvref_t<decltype(descriptors)>;
      constexpr std::size_t count = std::tuple_size_v<descriptors_type>;
      if constexpr (count > 64) {
        return false;
      } else {
        std::uint64_t seen = 0;
        if (!read_object_members(result, seen, descriptors,
                                 std::make_index_sequence<count>{})) {
          return false;
        }
        constexpr std::uint64_t required =
            required_field_mask<bare, descriptors_type>(
                std::make_index_sequence<count>{});
        if ((seen & required) != required) {
          return false;
        }
        --depth_;
        out = std::move(result);
        return true;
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
                  const engine::format::parse_options& options, T& out) {
  direct_reader reader{input, options};
  if (!reader.read(out)) {
    return false;
  }
  return reader.finish();
}

}  // namespace detail

// Convenience alias so callers may write `using reflect::json::ondemand::field`.
template <class T>
using field = reflect::engine::field<T>;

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
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  value at(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;

  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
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
    return input_.substr(item.begin,
                         static_cast<std::size_t>(item.end - item.begin));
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

class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept
      : doc_(doc), index_(token_index) {}

  bool valid() const noexcept { return token() != nullptr; }
  bool failed() const noexcept { return !valid(); }
  std::size_t offset() const noexcept;
  std::string_view source() const noexcept;

  engine::kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<double> get_double() const;

  std::string_view raw() const noexcept;
  std::string_view raw_string() const noexcept;
  std::string_view raw_json_token() const noexcept { return raw(); }

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I element_index) const noexcept {
    return (*this)[static_cast<std::size_t>(element_index)];
  }
  value at(std::string_view pointer) const noexcept;
  std::string_view key_at(std::size_t member_index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;

  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

 private:
  friend class document;
  friend class array_view;
  friend class object_view;
  friend struct member_view;
  friend struct detail::value_access;

  const scanner::token* token() const noexcept;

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
  bool contains(std::string_view key) const noexcept {
    return document_.contains(key);
  }
  engine::kind type() const noexcept { return document_.type(); }
  std::string_view raw() const noexcept { return document_.raw(); }
  template <class T>
  engine::result<T> get() const {
    return document_.template get<T>();
  }
  template <class T>
  engine::result<T> get(std::string_view key) const {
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
  if (!reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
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
  return doc_->input_.substr(
      item->begin + 1, static_cast<std::size_t>(item->end - item->begin - 2));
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

inline value value::operator[](std::string_view key) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  const std::uint32_t end = item->subtree_end;
  const bool first_wins = doc_->duplicate_policy_ ==
                          engine::format::duplicate_keys::first_wins;
  value matched;
  while (current < end) {
    const scanner::token* key_token = doc_->token_at(current);
    const scanner::token* value_token = doc_->token_at(current + 1);
    if (key_token == nullptr || value_token == nullptr) {
      return {};
    }
    bool matches = false;
    if (key_token->kind == scanner::token_kind::string) {
      const std::string_view stored = doc_->input_.substr(
          key_token->begin + 1,
          static_cast<std::size_t>(key_token->end - key_token->begin - 2));
      matches = stored == key;
    } else {
      matches = doc_->string_content(*key_token) == key;
    }
    if (matches) {
      if (first_wins) {
        return value(doc_, current + 1);
      }
      matched = value(doc_, current + 1);
    }
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  return matched;
}

inline value value::operator[](std::size_t element_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array ||
      element_index >= item->count) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  for (std::size_t i = 0; i < element_index; ++i) {
    const scanner::token* child = doc_->token_at(current);
    if (child == nullptr) {
      return {};
    }
    current = child->is_container() ? child->subtree_end : current + 1;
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
                "JSON pointer must start with '/'");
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
      return fail(current, engine::error_code::invalid_pointer,
                  "invalid JSON pointer escape");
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
                    "invalid array index in JSON pointer");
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
    const scanner::token* item = doc_->token_at(index_);
    if (item != nullptr && item->is_container()) {
      index_ = item->subtree_end;
    } else {
      ++index_;
    }
  }
  return *this;
}

inline member_view object_view::iterator::operator*() const noexcept {
  const scanner::token* key_token = doc_->token_at(key_);
  const std::string_view key =
      key_token == nullptr ? std::string_view{} : doc_->string_content(*key_token);
  return member_view{key, value(doc_, key_ + 1)};
}

inline object_view::iterator& object_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && key_ < end_) {
    const scanner::token* value_token = doc_->token_at(key_ + 1);
    if (value_token == nullptr) {
      key_ = end_;
    } else if (value_token->is_container()) {
      key_ = value_token->subtree_end;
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
  return input_.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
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

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}

inline engine::kind document::type() const noexcept { return root().type(); }

inline std::string_view document::raw() const noexcept { return root().raw(); }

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

template <class T, class Tuple, std::size_t... Index>
bool read_object_tokens(const document& doc, const scanner::token* tokens,
                        std::uint32_t token_index,
                        const scanner::token& object_token, T& out,
                        const Tuple& descriptors,
                        std::index_sequence<Index...>) {
  const std::uint32_t count = value_access::token_count(doc);
  const std::uint32_t end = object_token.subtree_end;
  if (end > count) {
    return false;
  }
  const bool first_wins =
      value_access::policy_of(doc) ==
      engine::format::duplicate_keys::first_wins;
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
    const std::string_view key = value_access::content_of(doc, *key_token);
    bool broken = false;
    [[maybe_unused]] auto try_field = [&]<std::size_t FieldIndex>() -> bool {
      const auto& descriptor = std::get<FieldIndex>(descriptors);
      if (key.size() != descriptor.name.size() || key != descriptor.name) {
        return false;
      }
      const std::uint64_t bit = std::uint64_t{1} << FieldIndex;
      if ((seen & bit) != 0 && first_wins) {
        return true;
      }
      using member_type =
          field_member_t<T, std::remove_cvref_t<decltype(descriptor)>>;
      engine::result<member_type> parsed =
          read_token<member_type>(&doc, current + 1);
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
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  using descriptors_type = std::remove_cvref_t<Tuple>;
  constexpr std::uint64_t required =
      required_field_mask<T, descriptors_type>(std::index_sequence<Index...>{});
  return (seen & required) == required;
}

template <class T>
engine::result<T> read_object_legacy(const document* doc,
                                     std::uint32_t token_index);

template <class T>
engine::result<T> read_inherited_object(const document* doc,
                                        std::uint32_t token_index);

template <class T>
engine::result<T> read_token(const document* doc, std::uint32_t token_index) {
  using bare = bare_t<T>;
  const scanner::token* tokens = nullptr;
  const scanner::token* token = nullptr;
  std::uint32_t count = 0;
  if (doc != nullptr) {
    tokens = value_access::token_data(*doc);
    count = value_access::token_count(*doc);
    if (tokens != nullptr && token_index < count) {
      token = tokens + token_index;
    }
  }
  if constexpr (std::is_same_v<bare, bool>) {
    if (token == nullptr ||
        (token->kind != scanner::token_kind::true_value &&
         token->kind != scanner::token_kind::false_value)) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected boolean");
    }
    return static_cast<T>(token->kind == scanner::token_kind::true_value);
  } else if constexpr (std::is_integral_v<bare> &&
                       !std::is_same_v<bare, bool>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected integer");
    }
    const std::string_view text = value_access::slice_of(*doc, *token);
    std::int64_t raw = 0;
    if (!reflect::simd::parse_i64_fast(text.data(), text.size(), raw)) {
      if (has_fraction_or_exponent(text)) {
        return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                             "expected integer");
      }
      return fail_token<T>(doc, token, engine::error_code::out_of_range,
                           "integer out of range");
    }
    if constexpr (std::is_signed_v<bare>) {
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
    } else {
      if (raw < 0 ||
          static_cast<std::uint64_t>(raw) >
              static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
    }
    return static_cast<T>(raw);
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected number");
    }
    const double raw =
        parse_double_lexeme(value_access::slice_of(*doc, *token));
    if (!std::isfinite(raw)) {
      return fail_token<T>(doc, token, engine::error_code::number_out_of_range,
                           "number out of range");
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return fail_token<T>(doc, token, engine::error_code::number_out_of_range,
                           "number out of range");
    }
    return narrowed;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (token == nullptr || !token->is_string()) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{value_access::content_of(*doc, *token)};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token == nullptr || !token->is_string()) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{value_access::content_of(*doc, *token)};
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (token == nullptr) {
      return fail_token<T>(doc, token, engine::error_code::missing_key,
                           "missing value");
    }
    if (token->kind == scanner::token_kind::null_value) {
      return T{std::nullopt};
    }
    engine::result<inner_type> inner = read_token<inner_type>(doc, token_index);
    if (!inner) {
      return std::unexpected<engine::error>{std::move(inner.error())};
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (token == nullptr || token->kind != scanner::token_kind::array) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected array");
    }
    T out{};
    out.reserve(token->count);
    const std::uint32_t end = token->subtree_end;
    if (end > count) {
      return fail_token<T>(doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    std::uint32_t current = token_index + 1;
    std::size_t element_index = 0;
    while (current < end) {
      engine::result<element_type> parsed =
          read_token<element_type>(doc, current);
      if (!parsed) {
        engine::error problem = std::move(parsed.error());
        problem.path = "/" + std::to_string(element_index) + problem.path;
        return std::unexpected<engine::error>{std::move(problem)};
      }
      out.push_back(std::move(*parsed));
      ++element_index;
      const scanner::token* child = tokens + current;
      current = child->is_container() ? child->subtree_end : current + 1;
    }
    return out;
  } else if constexpr (engine::has_reflect_bases_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    return read_inherited_object<bare>(doc, token_index);
  } else if constexpr (reflectable<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    bare out{};
    static_assert(
        engine::detail::inheritance_names_unique<bare>(),
        "reflect.engine.reflection: duplicate serialized field name across "
        "inherited and own reflected fields; every field name must be unique "
        "across the base hierarchy and the derived type");
    if constexpr (!engine::detail::field_names_inspectable<bare>) {
      if (const auto duplicate =
              engine::detail::duplicate_flat_field_name(out);
          duplicate.has_value()) {
        return fail_token<T>(doc, token, engine::error_code::duplicate_key,
                             "duplicate reflected field name '" +
                                 std::string(*duplicate) + "'",
                             "/" + escape_pointer_token(*duplicate));
      }
    }
    const auto& descriptors = reflect_fields(out);
    using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
    constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
    if constexpr (field_count <= 64) {
      if (read_object_tokens(*doc, tokens, token_index, *token, out,
                             descriptors,
                             std::make_index_sequence<field_count>{})) {
        return out;
      }
    }
    return read_object_legacy<bare>(doc, token_index);
  } else {
    static_assert(unsupported<bare>,
                  "type is not supported by on-demand reflection");
    return fail_token<T>(doc, token, engine::error_code::type_mismatch,
                         "type is not supported by reflection");
  }
}

template <class T>
engine::result<T> read_ondemand(const value& input) {
  return read_token<T>(value_access::doc_of(input),
                       value_access::index_of(input));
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
engine::result<T> read_inherited_object(const document* doc,
                                        std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{doc, token_index};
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
