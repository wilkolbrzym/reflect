module;

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 16
// GCC 16 in C++26 mode zero-initializes automatic storage by default
// (P2795R5). Buffers below are fully written before they are read, so opt out
// of the eager zero-fill on the release compiler.
#define REFLECT_CLEAN_INDETERMINATE [[indeterminate]]
#else
#define REFLECT_CLEAN_INDETERMINATE
#endif

export module reflect.json.clean;

import reflect.engine;
import reflect.engine.format;
import reflect.json.parser;
import reflect.json.scanner;
import reflect.json.serializer;
import reflect.simd;

export namespace reflect::json::clean {

struct pretty_options {
  std::size_t indent = 2;
  bool sort_keys = false;
  bool trailing_newline = false;
};

struct canonical_options {
  engine::format::duplicate_keys duplicates =
      engine::format::duplicate_keys::last_wins;
  bool ascii_only = false;
};

struct prune_options {
  bool remove_nulls = true;
  bool remove_empty_arrays = true;
  bool remove_empty_objects = true;
};

enum class conflict_policy : std::uint8_t {
  prefer_left,
  prefer_right,
  reject,
};

struct merge_options {
  conflict_policy policy = conflict_policy::prefer_right;
  bool concat_arrays = false;
};

struct digest {
  std::uint64_t value = 0;
  std::string hex() const;
  bool operator==(const digest&) const = default;
};

engine::result<std::string> minify(std::string_view input);
engine::result<std::string> pretty(std::string_view input,
                                   const pretty_options& options = {});
engine::result<std::string> canonical(std::string_view input,
                                      const canonical_options& options = {});
engine::result<std::string> prune(std::string_view input,
                                  const prune_options& options = {});
engine::result<std::string> merge(std::string_view left,
                                  std::string_view right,
                                  const merge_options& options = {});
engine::result<digest> fingerprint(std::string_view input);
engine::result<std::string> shape(std::string_view input);

namespace detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

[[nodiscard]] inline std::unexpected<engine::error> failure(
    std::string_view input, std::size_t offset, engine::error_code code,
    std::string message, std::string path = {}) {
  engine::error out{offset, std::move(message), code, 0, 0, std::move(path)};
  engine::locate_error(input, out);
  return std::unexpected<engine::error>{std::move(out)};
}

struct byte_less {
  using is_transparent = void;

  static int compare(std::string_view left, std::string_view right) noexcept {
    const std::size_t common =
        left.size() < right.size() ? left.size() : right.size();
    if (common != 0) {
      const int result = std::memcmp(left.data(), right.data(), common);
      if (result != 0) {
        return result < 0 ? -1 : 1;
      }
    }
    if (left.size() == right.size()) {
      return 0;
    }
    return left.size() < right.size() ? -1 : 1;
  }

  bool operator()(std::string_view left, std::string_view right) const noexcept {
    return compare(left, right) < 0;
  }
};

inline void append_unicode_escape(std::string& out, std::uint32_t unit) {
  out += "\\u";
  out.push_back(hex_digits[static_cast<std::size_t>((unit >> 12U) & 0x0FU)]);
  out.push_back(hex_digits[static_cast<std::size_t>((unit >> 8U) & 0x0FU)]);
  out.push_back(hex_digits[static_cast<std::size_t>((unit >> 4U) & 0x0FU)]);
  out.push_back(hex_digits[static_cast<std::size_t>(unit & 0x0FU)]);
}

inline std::uint32_t decode_utf8(std::string_view text, std::size_t pos,
                                 std::size_t& length) noexcept {
  const auto byte_at = [&text](std::size_t index) {
    return static_cast<unsigned char>(text[index]);
  };
  const unsigned char b0 = byte_at(pos);
  if (b0 < 0x80U) {
    length = 1;
    return b0;
  }
  if (b0 >= 0xC2U && b0 <= 0xDFU && pos + 1 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    if ((b1 & 0xC0U) != 0x80U) {
      return 0;
    }
    length = 2;
    return (static_cast<std::uint32_t>(b0 & 0x1FU) << 6) |
           static_cast<std::uint32_t>(b1 & 0x3FU);
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU && pos + 2 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    const unsigned char b2 = byte_at(pos + 2);
    if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U) {
      return 0;
    }
    if (b0 == 0xE0U && b1 < 0xA0U) {
      return 0;
    }
    if (b0 == 0xEDU && b1 >= 0xA0U) {
      return 0;
    }
    length = 3;
    return (static_cast<std::uint32_t>(b0 & 0x0FU) << 12) |
           (static_cast<std::uint32_t>(b1 & 0x3FU) << 6) |
           static_cast<std::uint32_t>(b2 & 0x3FU);
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U && pos + 3 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    const unsigned char b2 = byte_at(pos + 2);
    const unsigned char b3 = byte_at(pos + 3);
    if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U ||
        (b3 & 0xC0U) != 0x80U) {
      return 0;
    }
    if (b0 == 0xF0U && b1 < 0x90U) {
      return 0;
    }
    if (b0 == 0xF4U && b1 >= 0x90U) {
      return 0;
    }
    length = 4;
    return (static_cast<std::uint32_t>(b0 & 0x07U) << 18) |
           (static_cast<std::uint32_t>(b1 & 0x3FU) << 12) |
           (static_cast<std::uint32_t>(b2 & 0x3FU) << 6) |
           static_cast<std::uint32_t>(b3 & 0x3FU);
  }
  return 0;
}

inline bool canonical_plain_byte(unsigned char byte,
                                 bool ascii_only) noexcept {
  if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
    return false;
  }
  return !ascii_only || byte < 0x80U;
}

inline void append_canonical_string(std::string& out, std::string_view text,
                                    bool ascii_only) {
  out.push_back('"');
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t start = pos;
    while (pos < text.size() &&
           canonical_plain_byte(static_cast<unsigned char>(text[pos]),
                                ascii_only)) {
      ++pos;
    }
    if (pos != start) {
      out.append(text.data() + start, pos - start);
    }
    if (pos == text.size()) {
      break;
    }
    const unsigned char byte = static_cast<unsigned char>(text[pos]);
    if (byte < 0x80U) {
      switch (byte) {
        case 0x22U:
          out += "\\\"";
          break;
        case 0x5CU:
          out += "\\\\";
          break;
        case 0x08U:
          out += "\\b";
          break;
        case 0x0CU:
          out += "\\f";
          break;
        case 0x0AU:
          out += "\\n";
          break;
        case 0x0DU:
          out += "\\r";
          break;
        case 0x09U:
          out += "\\t";
          break;
        default:
          append_unicode_escape(out, byte);
          break;
      }
      ++pos;
      continue;
    }
    std::size_t length = 0;
    const std::uint32_t codepoint = decode_utf8(text, pos, length);
    if (codepoint == 0) {
      append_unicode_escape(out, byte);
      ++pos;
      continue;
    }
    if (codepoint <= 0xFFFFU) {
      append_unicode_escape(out, codepoint);
    } else {
      const std::uint32_t adjusted = codepoint - 0x10000U;
      append_unicode_escape(out, 0xD800U + (adjusted >> 10U));
      append_unicode_escape(out, 0xDC00U + (adjusted & 0x3FFU));
    }
    pos += length;
  }
  out.push_back('"');
}

// Appends a byte range without relying on inlining heuristics for
// std::string::append. The write goes through resize_and_overwrite so the
// output buffer is grown once and the existing prefix is not touched.
[[gnu::always_inline, gnu::flatten]] inline void append_canonical_raw(
    std::string& out, std::string_view text) {
  if (text.empty()) {
    return;
  }
  const std::size_t size = out.size();
  const std::size_t total = size + text.size();
  out.resize_and_overwrite(total, [&](char* buffer,
                                      std::size_t) noexcept {
    std::memcpy(buffer + size, text.data(), text.size());
    return total;
  });
}

inline bool has_fraction_or_exponent(std::string_view lexeme) noexcept {
  return lexeme.find_first_of(".eE") != std::string_view::npos;
}

inline bool decimal_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

enum class out_of_range_magnitude : std::uint8_t {
  zero,
  overflow,
  underflow,
};

// Classifies a valid JSON number lexeme after std::from_chars reported
// result_out_of_range. Uses the decimal position of the first significant
// digit plus the explicit exponent; no floating point rounding is involved.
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

// Deterministic number normalization: exact int64 output when possible,
// otherwise shortest round-trip double with -0 normalized to 0.
inline bool normalize_number(std::string_view lexeme, std::string& out) {
  if (!has_fraction_or_exponent(lexeme)) {
    const std::size_t size = lexeme.size();
    std::size_t start = 0;
    const bool negative = size != 0 && lexeme[0] == '-';
    if (negative) {
      start = 1;
    }
    if (start < size) {
      bool digits_ok = true;
      for (std::size_t i = start; i < size; ++i) {
        if (!decimal_digit(lexeme[i])) {
          digits_ok = false;
          break;
        }
      }
      if (digits_ok) {
        const std::size_t digits = size - start;
        bool fits = digits <= 18;
        if (!fits && digits == 19) {
          static constexpr char max_positive[] = "9223372036854775807";
          static constexpr char max_negative[] = "9223372036854775808";
          const char* const limit = negative ? max_negative : max_positive;
          fits = std::memcmp(lexeme.data() + start, limit, 19) <= 0;
        }
        if (fits) {
          if (digits == 1 && lexeme[start] == '0') {
            out.push_back('0');
          } else {
            out.append(lexeme.data(), lexeme.size());
          }
          return true;
        }
      }
    }
  }
  if (!has_fraction_or_exponent(lexeme)) {
    std::int64_t integer = 0;
    const char* const first = lexeme.data();
    const char* const last = first + lexeme.size();
    const auto [ptr, ec] = std::from_chars(first, last, integer);
    if (ec == std::errc{} && ptr == last) {
      REFLECT_CLEAN_INDETERMINATE char buffer[32];
      const auto result =
          std::to_chars(buffer, buffer + sizeof(buffer), integer);
      if (result.ec == std::errc{}) {
        out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
        return true;
      }
    }
  }
  double parsed = 0.0;
  const char* const first = lexeme.data();
  const char* const last = first + lexeme.size();
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (ec == std::errc{} && ptr == last) {
    if (parsed == 0.0) {
      parsed = 0.0;
    }
    REFLECT_CLEAN_INDETERMINATE char buffer[64];
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer), parsed);
    if (result.ec == std::errc{}) {
      out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
      return true;
    }
    return false;
  }
  if (ec == std::errc::result_out_of_range) {
    const out_of_range_magnitude magnitude =
        classify_out_of_range(lexeme);
    if (magnitude != out_of_range_magnitude::overflow) {
      out.push_back('0');
      return true;
    }
  }
  return false;
}

// Range prerequisite for canonical number normalization. For a lexeme accepted
// by scanner token_kind::number, normalize_number rejects only values that
// overflow double (underflow is normalized to zero). The decimal order of the
// first significant digit decides all non-boundary inputs without parsing or
// formatting the value; values whose order is 308 and malformed lexemes defer
// to the exact normalization path.
inline bool number_in_range(std::string_view lexeme, std::string& scratch) {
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
    const std::size_t fraction_begin = i;
    while (i < size && decimal_digit(lexeme[i])) {
      if (first_significant == static_cast<std::size_t>(-1) &&
          lexeme[i] != '0') {
        first_significant = digit_position;
      }
      ++digit_position;
      ++i;
    }
    if (i == fraction_begin) {
      scratch.clear();
      return normalize_number(lexeme, scratch);
    }
  }
  std::uint64_t exponent_magnitude = 0;
  bool exponent_negative = false;
  bool exponent_overflow = false;
  if (i < size && (lexeme[i] == 'e' || lexeme[i] == 'E')) {
    ++i;
    if (i < size && (lexeme[i] == '+' || lexeme[i] == '-')) {
      exponent_negative = lexeme[i] == '-';
      ++i;
    }
    const std::size_t exponent_begin = i;
    constexpr std::uint64_t max_magnitude =
        static_cast<std::uint64_t>(-1);
    while (i < size && decimal_digit(lexeme[i])) {
      const std::uint64_t digit =
          static_cast<std::uint64_t>(lexeme[i] - '0');
      if (!exponent_overflow) {
        if (exponent_magnitude >
            (max_magnitude - digit) / std::uint64_t{10}) {
          exponent_overflow = true;
        } else {
          exponent_magnitude = exponent_magnitude * 10U + digit;
        }
      }
      ++i;
    }
    if (i == exponent_begin) {
      scratch.clear();
      return normalize_number(lexeme, scratch);
    }
  }
  // Malformed lexemes defer to normalize_number so both helpers accept and
  // reject exactly the same strings.
  if (i != size || integer_digits == 0U) {
    scratch.clear();
    return normalize_number(lexeme, scratch);
  }
  if (first_significant == static_cast<std::size_t>(-1)) {
    return true;
  }
  const std::int64_t base_order =
      static_cast<std::int64_t>(integer_digits) - 1 -
      static_cast<std::int64_t>(first_significant);
  if (exponent_negative) {
    // order = base_order - magnitude; overflow needs base_order >= 308.
    if (base_order < 308) {
      return true;
    }
    const std::uint64_t margin =
        static_cast<std::uint64_t>(base_order - 308);
    if (exponent_overflow || exponent_magnitude > margin) {
      return true;
    }
    if (exponent_magnitude < margin) {
      return false;
    }
    scratch.clear();
    return normalize_number(lexeme, scratch);
  }
  // order = base_order + magnitude; staying in range needs base_order <= 308.
  if (base_order > 308) {
    return false;
  }
  const std::uint64_t margin = static_cast<std::uint64_t>(308 - base_order);
  if (exponent_overflow || exponent_magnitude > margin) {
    return false;
  }
  if (exponent_magnitude < margin) {
    return true;
  }
  scratch.clear();
  return normalize_number(lexeme, scratch);
}

inline bool validate_numbers(std::string_view input,
                             const scanner::structural_index& index,
                             engine::error& error) {
  std::string scratch;
  for (const scanner::token& item : index.tokens()) {
    if (item.kind != scanner::token_kind::number) {
      continue;
    }
    const std::string_view lexeme = input.substr(
        item.begin, static_cast<std::size_t>(item.end - item.begin));
    if (!number_in_range(lexeme, scratch)) {
      error = engine::error{item.begin, "number out of range",
                            engine::error_code::number_out_of_range};
      engine::locate_error(input, error);
      return false;
    }
  }
  return true;
}

inline bool decode_token_string(std::string_view input,
                                const scanner::token& item, std::string& out,
                                engine::error& error) {
  const std::string_view body = input.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
  out.clear();
  return scanner::decode_string(body, static_cast<std::size_t>(item.begin) + 1,
                                out, error);
}

// Member descriptor and reusable scratch storage shared by the canonical and
// sorted pretty writers. Descriptors refer to the input token and to decoded
// escaped keys in a flat byte buffer, so collecting and sorting members does
// not allocate per object or per escaped key.
struct sorted_member {
  std::uint32_t key_begin = 0;
  std::uint32_t key_end = 0;
  std::uint32_t value_index = 0;
  std::uint32_t decoded_offset = 0;
  std::uint32_t decoded_length = 0;
  std::uint32_t original = 0;
  bool escaped = false;
};

class member_scratch {
 public:
  std::size_t size() const noexcept { return members_.size(); }
  std::size_t decoded_size() const noexcept { return decoded_.size(); }

  sorted_member* data() noexcept { return members_.data(); }

  void resize(std::size_t count) { members_.resize(count); }

  sorted_member& at(std::size_t index) noexcept {
    return members_[index];
  }

  void truncate(std::size_t base) noexcept { members_.resize(base); }

  void truncate_decoded(std::size_t base) noexcept {
    decoded_.resize(base);
  }

  bool decode_key(std::string_view body, std::size_t content_offset,
                  sorted_member& entry, engine::error& error) {
    const std::size_t start = decoded_.size();
    entry.escaped = true;
    entry.decoded_offset = static_cast<std::uint32_t>(start);
    entry.decoded_length = 0;
    if (!scanner::decode_string(body, content_offset, decoded_, error)) {
      return false;
    }
    entry.decoded_length = static_cast<std::uint32_t>(decoded_.size() - start);
    return true;
  }

  std::string_view decoded_view(const sorted_member& entry) const noexcept {
    if (entry.decoded_length == 0) {
      return {};
    }
    return std::string_view{
        decoded_.data() + static_cast<std::size_t>(entry.decoded_offset),
        static_cast<std::size_t>(entry.decoded_length)};
  }

 private:
  std::vector<sorted_member> members_;
  std::string decoded_;
};

class canonical_writer {
 public:
  canonical_writer(std::string_view input,
                   const scanner::structural_index& index,
                   const canonical_options& options)
      : input_(input), index_(index), options_(options) {}

  engine::result<std::string> run() {
    out_.reserve(input_.size());
    engine::error error;
    if (!emit(0, error)) {
      return std::unexpected<engine::error>{std::move(error)};
    }
    return std::move(out_);
  }

 private:
  bool fail(std::size_t offset, engine::error_code code, const char* message,
            engine::error& error) const {
    error = engine::error{offset, message, code};
    engine::locate_error(input_, error);
    return false;
  }

  bool emit_string(const scanner::token& item, std::string& out,
                   engine::error& error) {
    if (item.kind == scanner::token_kind::string) {
      const std::size_t length =
          static_cast<std::size_t>(item.end - item.begin);
      if (!options_.ascii_only) {
        append_canonical_raw(
            out, std::string_view{input_.data() + item.begin, length});
        return true;
      }
      append_canonical_string(
          out,
          std::string_view{input_.data() + item.begin + 1, length - 2U}, true);
      return true;
    }
    if (!decode_token_string(input_, item, scratch_, error)) {
      return false;
    }
    append_canonical_string(out, scratch_, options_.ascii_only);
    return true;
  }

  bool emit_number(const scanner::token& item, std::string& out,
                   engine::error& error) {
    const std::string_view lexeme = input_.substr(
        item.begin, static_cast<std::size_t>(item.end - item.begin));
    if (!normalize_number(lexeme, out)) {
      return fail(item.begin, engine::error_code::number_out_of_range,
                  "number out of range", error);
    }
    return true;
  }

  std::string_view key_of(const sorted_member& entry) const noexcept {
    if (entry.escaped) {
      return members_.decoded_view(entry);
    }
    const std::size_t begin =
        static_cast<std::size_t>(entry.key_begin) + 1U;
    const std::size_t length =
        static_cast<std::size_t>(entry.key_end - entry.key_begin) - 2U;
    return std::string_view{input_.data() + begin, length};
  }

  bool emit(std::size_t token_index, engine::error& error) {
    const scanner::token& item = index_.at(token_index);
    switch (item.kind) {
      case scanner::token_kind::null_value:
        out_ += "null";
        return true;
      case scanner::token_kind::true_value:
        out_ += "true";
        return true;
      case scanner::token_kind::false_value:
        out_ += "false";
        return true;
      case scanner::token_kind::number:
        return emit_number(item, out_, error);
      case scanner::token_kind::string:
      case scanner::token_kind::string_escaped:
        return emit_string(item, out_, error);
      case scanner::token_kind::array: {
        out_.push_back('[');
        std::size_t cursor = token_index + 1;
        for (std::uint32_t i = 0; i < item.count; ++i) {
          if (i != 0U) {
            out_.push_back(',');
          }
          if (!emit(cursor, error)) {
            return false;
          }
          const scanner::token& child = index_.at(cursor);
          cursor = child.is_container() ? child.subtree_end : cursor + 1;
        }
        out_.push_back(']');
        return true;
      }
      case scanner::token_kind::object: {
        const std::size_t count = item.count;
        if (count == 0) {
          out_ += "{}";
          return true;
        }
        const std::size_t base = members_.size();
        const std::size_t decoded_base = members_.decoded_size();
        members_.resize(base + count);
        std::size_t cursor = token_index + 1;
        for (std::uint32_t i = 0; i < item.count; ++i) {
          const scanner::token& key_token = index_.at(cursor);
          const std::size_t value_index = cursor + 1;
          sorted_member& entry = members_.at(base + i);
          entry.key_begin = key_token.begin;
          entry.key_end = key_token.end;
          entry.value_index = static_cast<std::uint32_t>(value_index);
          entry.original = i;
          if (key_token.kind == scanner::token_kind::string_escaped) {
            const std::string_view body = input_.substr(
                key_token.begin + 1,
                static_cast<std::size_t>(
                    key_token.end - key_token.begin - 2));
            if (!members_.decode_key(
                    body, static_cast<std::size_t>(key_token.begin) + 1U,
                    entry, error)) {
              return false;
            }
          }
          const scanner::token& value_token = index_.at(value_index);
          cursor = value_token.is_container() ? value_token.subtree_end
                                              : value_index + 1;
        }
        const auto compare_members = [this](
                                         const sorted_member& left,
                                         const sorted_member& right) {
          const int order =
              byte_less::compare(key_of(left), key_of(right));
          if (order != 0) {
            return order < 0;
          }
          return left.original < right.original;
        };
        std::sort(members_.data() + base, members_.data() + base + count,
                  compare_members);
        out_.push_back('{');
        bool first = true;
        std::size_t position = 0;
        while (position < count) {
          std::size_t group_end = position + 1;
          while (group_end < count &&
                 byte_less::compare(key_of(members_.at(base + position)),
                                    key_of(members_.at(base + group_end))) ==
                     0) {
            ++group_end;
          }
          const sorted_member selected =
              options_.duplicates ==
                      engine::format::duplicate_keys::first_wins
                  ? members_.at(base + position)
                  : members_.at(base + group_end - 1);
          if (!first) {
            out_.push_back(',');
          }
          first = false;
          if (!selected.escaped && !options_.ascii_only) {
            append_canonical_raw(
                out_,
                std::string_view{
                    input_.data() + selected.key_begin,
                    static_cast<std::size_t>(selected.key_end -
                                             selected.key_begin)});
          } else {
            append_canonical_string(out_, key_of(selected),
                                    options_.ascii_only);
          }
          out_.push_back(':');
          if (!emit(selected.value_index, error)) {
            return false;
          }
          position = group_end;
        }
        out_.push_back('}');
        members_.truncate(base);
        members_.truncate_decoded(decoded_base);
        return true;
      }
    }
    return fail(item.begin, engine::error_code::syntax, "invalid token",
                error);
  }

  std::string_view input_;
  const scanner::structural_index& index_;
  canonical_options options_;
  member_scratch members_;
  std::string out_;
  std::string scratch_;
};

inline bool values_equal(const engine::value& left,
                         const engine::value& right) {
  if (left.type() != right.type()) {
    return false;
  }
  switch (left.type()) {
    case engine::kind::null_value:
      return true;
    case engine::kind::boolean:
      return left.as_bool() == right.as_bool();
    case engine::kind::integer:
      return left.as_int64() == right.as_int64();
    case engine::kind::floating:
      return left.as_double() == right.as_double();
    case engine::kind::string:
      return left.as_string() == right.as_string();
    case engine::kind::array: {
      if (left.size() != right.size()) {
        return false;
      }
      for (std::size_t i = 0; i < left.size(); ++i) {
        if (!values_equal(left[i], right[i])) {
          return false;
        }
      }
      return true;
    }
    case engine::kind::object: {
      if (left.size() != right.size()) {
        return false;
      }
      for (std::size_t i = 0; i < left.size(); ++i) {
        const std::string_view key = left.key_at(i);
        const engine::value other = right[key];
        if (other.type() == engine::kind::null_value &&
            !right.contains(key)) {
          return false;
        }
        if (!values_equal(left[i], other)) {
          return false;
        }
      }
      return true;
    }
  }
  return false;
}

inline constexpr std::size_t kCompactWriteDepth = 256U;

// Copies a short run into the internal buffer without reading past the end of
// the source. Longer runs use std::memcpy directly.
inline void compact_copy_bytes(char* destination, const char* source,
                               std::size_t length) noexcept {
  if (length >= 8U) {
    if (length <= 16U) {
      std::memcpy(destination, source, 8U);
      if (length != 8U) {
        std::memcpy(destination + length - 8U, source + length - 8U, 8U);
      }
      return;
    }
    std::memcpy(destination, source, length);
    return;
  }
  switch (length) {
    case 0:
      return;
    case 1:
      destination[0] = source[0];
      return;
    case 2:
      std::memcpy(destination, source, 2U);
      return;
    case 3:
      std::memcpy(destination, source, 2U);
      destination[2] = source[2];
      return;
    case 4:
      std::memcpy(destination, source, 4U);
      return;
    case 5:
      std::memcpy(destination, source, 4U);
      destination[4] = source[4];
      return;
    case 6:
      std::memcpy(destination, source, 4U);
      std::memcpy(destination + 4U, source + 4U, 2U);
      return;
    default:
      std::memcpy(destination, source, 4U);
      std::memcpy(destination + 3U, source + 3U, 4U);
      return;
  }
}

// Small stack buffer mirroring the compact serializer's output path.
class compact_buffer {
 public:
  static constexpr std::size_t kCapacity = 16384U;

  explicit compact_buffer(std::string& target) noexcept
      : target_(target), cursor_(storage_), limit_(storage_ + kCapacity) {}

  compact_buffer(const compact_buffer&) = delete;
  compact_buffer& operator=(const compact_buffer&) = delete;

  inline void put(char value) {
    if (cursor_ == limit_) {
      flush();
    }
    *cursor_ = value;
    ++cursor_;
  }

  inline void write(const char* data, std::size_t length) {
    if (length == 0U) {
      return;
    }
    const std::size_t available =
        static_cast<std::size_t>(limit_ - cursor_);
    if (length <= available) {
      compact_copy_bytes(cursor_, data, length);
      cursor_ += length;
      return;
    }
    flush();
    if (length >= kCapacity) {
      target_.append(data, length);
      return;
    }
    compact_copy_bytes(cursor_, data, length);
    cursor_ += length;
  }

  inline void write(std::string_view text) { write(text.data(), text.size()); }

  inline void put_spaces(std::size_t count) {
    while (count != 0U) {
      const std::size_t available =
          static_cast<std::size_t>(limit_ - cursor_);
      if (available == 0U) {
        flush();
        continue;
      }
      const std::size_t chunk = count < available ? count : available;
      if (chunk < 16U) {
        for (std::size_t i = 0; i < chunk; ++i) {
          cursor_[i] = ' ';
        }
      } else {
        std::memset(cursor_, ' ', chunk);
      }
      cursor_ += chunk;
      count -= chunk;
    }
  }

  inline char* reserve_head(std::size_t minimum) {
    if (static_cast<std::size_t>(limit_ - cursor_) < minimum) {
      flush();
    }
    return cursor_;
  }

  inline void commit(char* position) noexcept { cursor_ = position; }

  inline char* limit() const noexcept { return limit_; }

  struct checkpoint {
    std::size_t target_size = 0;
    std::size_t buffer_size = 0;
  };

  checkpoint mark() const noexcept {
    return checkpoint{target_.size(),
                      static_cast<std::size_t>(cursor_ - storage_)};
  }

  void rollback(checkpoint saved) {
    if (target_.size() == saved.target_size) {
      cursor_ = storage_ + saved.buffer_size;
      return;
    }
    target_.resize(saved.target_size + saved.buffer_size);
    cursor_ = storage_;
  }

  void flush() {
    if (cursor_ != storage_) {
      target_.append(storage_,
                     static_cast<std::size_t>(cursor_ - storage_));
      cursor_ = storage_;
    }
  }

 private:
  std::string& target_;
  char storage_[kCapacity];
  char* cursor_;
  char* limit_;
};

inline constexpr char compact_digit_pairs[] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

template <class Word>
inline Word compact_escape_mask_word(Word word) noexcept {
  constexpr Word high_bits = static_cast<Word>(0x8080808080808080ULL);
  constexpr Word low_bits = static_cast<Word>(0x0101010101010101ULL);
  constexpr Word space_bytes = static_cast<Word>(0x2020202020202020ULL);
  constexpr Word quote_bytes = static_cast<Word>(0x2222222222222222ULL);
  constexpr Word backslash_bytes = static_cast<Word>(0x5C5C5C5C5C5C5C5CULL);

  const Word control = (word - space_bytes) & ~word & high_bits;
  const Word quoted = word ^ quote_bytes;
  const Word quote = (quoted - low_bits) & ~quoted & high_bits;
  const Word slashed = word ^ backslash_bytes;
  const Word backslash = (slashed - low_bits) & ~slashed & high_bits;
  return static_cast<Word>(control | quote | backslash);
}

inline bool compact_short_has_escape(const char* data,
                                     std::size_t size) noexcept {
  if (size >= 4U) {
    std::uint32_t head = 0;
    std::uint32_t tail = 0;
    std::memcpy(&head, data, 4U);
    std::memcpy(&tail, data + size - 4U, 4U);
    const std::uint64_t word =
        (static_cast<std::uint64_t>(tail) << 32U) | head;
    return compact_escape_mask_word(word) != 0U;
  }
  if (size >= 2U) {
    std::uint16_t head = 0;
    std::uint16_t tail = 0;
    std::memcpy(&head, data, 2U);
    std::memcpy(&tail, data + size - 2U, 2U);
    const std::uint32_t word =
        (static_cast<std::uint32_t>(tail) << 16U) | head;
    return compact_escape_mask_word(word) != 0U;
  }
  if (size == 1U) {
    const unsigned char byte = static_cast<unsigned char>(data[0]);
    return byte < 0x20U || byte == 0x22U || byte == 0x5CU;
  }
  return false;
}

inline void append_compact_escape(compact_buffer& out, unsigned char byte) {
  switch (byte) {
    case 0x22U:
      out.write("\\\"", 2U);
      break;
    case 0x5CU:
      out.write("\\\\", 2U);
      break;
    case 0x08U:
      out.write("\\b", 2U);
      break;
    case 0x0CU:
      out.write("\\f", 2U);
      break;
    case 0x0AU:
      out.write("\\n", 2U);
      break;
    case 0x0DU:
      out.write("\\r", 2U);
      break;
    case 0x09U:
      out.write("\\t", 2U);
      break;
    default: {
      char* const start = out.reserve_head(6U);
      start[0] = '\\';
      start[1] = 'u';
      start[2] = '0';
      start[3] = '0';
      start[4] = hex_digits[static_cast<std::size_t>((byte >> 4U) & 0x0FU)];
      start[5] = hex_digits[static_cast<std::size_t>(byte & 0x0FU)];
      out.commit(start + 6U);
      break;
    }
  }
}

inline void append_compact_string(compact_buffer& out, std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size <= 8U && !compact_short_has_escape(data, size)) {
    char* const start = out.reserve_head(size + 2U);
    start[0] = '"';
    compact_copy_bytes(start + 1U, data, size);
    start[size + 1U] = '"';
    out.commit(start + size + 2U);
    return;
  }
  out.put('"');
  std::size_t pos = 0;
  std::size_t run = 0;
  while (pos < size) {
    if (size - pos >= 8U) {
      std::uint64_t word = 0;
      std::memcpy(&word, data + pos, sizeof(word));
      if (compact_escape_mask_word(word) == 0U) {
        pos += 8U;
        continue;
      }
    }
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
      if (pos > run) {
        out.write(data + run, pos - run);
      }
      append_compact_escape(out, byte);
      ++pos;
      run = pos;
      continue;
    }
    ++pos;
  }
  if (run < size) {
    out.write(data + run, size - run);
  }
  out.put('"');
}

inline void append_compact_int64(compact_buffer& out, std::int64_t value) {
  REFLECT_CLEAN_INDETERMINATE char buffer[24];
  const auto [ptr, ec] =
      std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (ec == std::errc{}) {
    out.write(buffer, static_cast<std::size_t>(ptr - buffer));
  } else {
    out.write("null", 4U);
  }
}

inline char* write_decimal_uint32(char* buffer, std::uint32_t value) noexcept {
  if (value >= 10000U) {
    const std::uint32_t high = value / 10000U;
    value %= 10000U;
    if (high >= 10U) {
      buffer[0] = static_cast<char>('0' + high / 10U);
      buffer[1] = static_cast<char>('0' + high % 10U);
      buffer += 2;
    } else {
      *buffer++ = static_cast<char>('0' + high);
    }
    const std::uint32_t first = (value / 100U) * 2U;
    const std::uint32_t second = (value % 100U) * 2U;
    buffer[0] = compact_digit_pairs[first];
    buffer[1] = compact_digit_pairs[first + 1U];
    buffer[2] = compact_digit_pairs[second];
    buffer[3] = compact_digit_pairs[second + 1U];
    return buffer + 4;
  }
  if (value >= 100U) {
    const std::uint32_t high = value / 100U;
    const std::uint32_t low = (value % 100U) * 2U;
    if (high >= 10U) {
      const std::uint32_t pair = high * 2U;
      buffer[0] = compact_digit_pairs[pair];
      buffer[1] = compact_digit_pairs[pair + 1U];
      buffer += 2;
    } else {
      *buffer++ = static_cast<char>('0' + high);
    }
    buffer[0] = compact_digit_pairs[low];
    buffer[1] = compact_digit_pairs[low + 1U];
    return buffer + 2;
  }
  if (value >= 10U) {
    const std::uint32_t pair = value * 2U;
    buffer[0] = compact_digit_pairs[pair];
    buffer[1] = compact_digit_pairs[pair + 1U];
    return buffer + 2;
  }
  *buffer++ = static_cast<char>('0' + value);
  return buffer;
}

// Matches the compact serializer's small decimal path so merge output bytes
// stay identical to stringify() of the previously rebuilt document.
inline bool append_compact_double_small(compact_buffer& out,
                                        double number) {
  if (!std::isfinite(number)) {
    return false;
  }
  const bool negative = std::signbit(number);
  const double magnitude = negative ? -number : number;
  if (!(magnitude < 100000.0)) {
    return false;
  }
  const double truncated =
      static_cast<double>(static_cast<std::int64_t>(magnitude));
  if (truncated == magnitude) {
    REFLECT_CLEAN_INDETERMINATE char buffer[16];
    char* cursor = buffer;
    if (negative) {
      *cursor++ = '-';
    }
    cursor =
        write_decimal_uint32(cursor, static_cast<std::uint32_t>(magnitude));
    out.write(buffer, static_cast<std::size_t>(cursor - buffer));
    return true;
  }
  const std::int64_t hundredths =
      static_cast<std::int64_t>(magnitude * 100.0 + 0.5);
  if (static_cast<double>(hundredths) / 100.0 != magnitude) {
    return false;
  }
  REFLECT_CLEAN_INDETERMINATE char buffer[16];
  char* cursor = buffer;
  if (negative) {
    *cursor++ = '-';
  }
  cursor = write_decimal_uint32(
      cursor, static_cast<std::uint32_t>(hundredths / 100));
  const std::uint32_t fraction =
      static_cast<std::uint32_t>(hundredths % 100);
  if (fraction != 0U) {
    *cursor++ = '.';
    if (fraction % 10U == 0U) {
      *cursor++ = static_cast<char>('0' + fraction / 10U);
    } else {
      const std::uint32_t pair = fraction * 2U;
      *cursor++ = compact_digit_pairs[pair];
      *cursor++ = compact_digit_pairs[pair + 1U];
    }
  }
  out.write(buffer, static_cast<std::size_t>(cursor - buffer));
  return true;
}

inline void append_compact_double(compact_buffer& out, double number) {
  if (append_compact_double_small(out, number)) {
    return;
  }
  if (!std::isfinite(number)) {
    out.write("null", 4U);
    return;
  }
  char* const start = out.reserve_head(64U);
  const auto [ptr, ec] =
      std::to_chars(start, out.limit(), number);
  if (ec == std::errc{}) {
    out.commit(ptr);
  } else {
    out.write("null", 4U);
  }
}

inline void append_compact_value(compact_buffer& out,
                                 const engine::value& input,
                                 std::size_t depth) {
  switch (input.type()) {
    case engine::kind::null_value:
      out.write("null", 4U);
      return;
    case engine::kind::boolean:
      if (input.as_bool()) {
        out.write("true", 4U);
      } else {
        out.write("false", 5U);
      }
      return;
    case engine::kind::integer:
      append_compact_int64(out, input.as_int64());
      return;
    case engine::kind::floating:
      append_compact_double(out, input.as_double());
      return;
    case engine::kind::string:
      append_compact_string(out, input.as_string());
      return;
    case engine::kind::array: {
      if (depth >= kCompactWriteDepth) {
        out.write(reflect::json::stringify(input));
        return;
      }
      out.put('[');
      for (std::size_t i = 0; i < input.size(); ++i) {
        if (i != 0U) {
          out.put(',');
        }
        append_compact_value(out, input[i], depth + 1);
      }
      out.put(']');
      return;
    }
    case engine::kind::object: {
      if (depth >= kCompactWriteDepth) {
        out.write(reflect::json::stringify(input));
        return;
      }
      out.put('{');
      for (std::size_t i = 0; i < input.size(); ++i) {
        if (i != 0U) {
          out.put(',');
        }
        append_compact_string(out, input.key_at(i));
        out.put(':');
        append_compact_value(out, input[i], depth + 1);
      }
      out.put('}');
      return;
    }
  }
  out.write("null", 4U);
}

class prune_writer {
 public:
  prune_writer(const prune_options& options, compact_buffer& out)
      : options_(options), out_(out) {}

  bool emit(const engine::value& input) {
    switch (input.type()) {
      case engine::kind::null_value:
        if (options_.remove_nulls) {
          return false;
        }
        out_.write("null", 4U);
        return true;
      case engine::kind::boolean:
        if (input.as_bool()) {
          out_.write("true", 4U);
        } else {
          out_.write("false", 5U);
        }
        return true;
      case engine::kind::integer:
        append_compact_int64(out_, input.as_int64());
        return true;
      case engine::kind::floating:
        append_compact_double(out_, input.as_double());
        return true;
      case engine::kind::string:
        append_compact_string(out_, input.as_string());
        return true;
      case engine::kind::array: {
        const compact_buffer::checkpoint saved = out_.mark();
        out_.put('[');
        bool first = true;
        for (std::size_t i = 0; i < input.size(); ++i) {
          const compact_buffer::checkpoint member = out_.mark();
          if (!first) {
            out_.put(',');
          }
          if (!emit(input[i])) {
            out_.rollback(member);
            continue;
          }
          first = false;
        }
        if (first && options_.remove_empty_arrays) {
          out_.rollback(saved);
          return false;
        }
        out_.put(']');
        return true;
      }
      case engine::kind::object: {
        const compact_buffer::checkpoint saved = out_.mark();
        out_.put('{');
        bool first = true;
        for (std::size_t i = 0; i < input.size(); ++i) {
          const compact_buffer::checkpoint member = out_.mark();
          if (!first) {
            out_.put(',');
          }
          append_compact_string(out_, input.key_at(i));
          out_.put(':');
          if (!emit(input[i])) {
            out_.rollback(member);
            continue;
          }
          first = false;
        }
        if (first && options_.remove_empty_objects) {
          out_.rollback(saved);
          return false;
        }
        out_.put('}');
        return true;
      }
    }
    return false;
  }

 private:
  prune_options options_;
  compact_buffer& out_;
};

class pretty_writer {
 public:
  pretty_writer(std::string_view input,
                const scanner::structural_index& index,
                const pretty_options& options)
      : input_(input), index_(index), options_(options), out_(target_) {}

  std::string run() {
    target_.reserve(input_.size() * 2U + 64U);
    emit(0, 0);
    if (options_.trailing_newline) {
      out_.put('\n');
    }
    out_.flush();
    return std::move(target_);
  }

 private:
  void newline_indent(std::size_t depth) {
    out_.put('\n');
    out_.put_spaces(depth * options_.indent);
  }

  void append_raw(const scanner::token& item) {
    out_.write(input_.data() + item.begin,
               static_cast<std::size_t>(item.end - item.begin));
  }

  std::string_view key_of(const sorted_member& entry) const noexcept {
    if (entry.escaped) {
      return members_.decoded_view(entry);
    }
    const std::size_t begin =
        static_cast<std::size_t>(entry.key_begin) + 1U;
    const std::size_t length =
        static_cast<std::size_t>(entry.key_end - entry.key_begin) - 2U;
    return std::string_view{input_.data() + begin, length};
  }

  void emit(std::size_t token_index, std::size_t depth) {
    const scanner::token& item = index_.at(token_index);
    switch (item.kind) {
      case scanner::token_kind::null_value:
      case scanner::token_kind::true_value:
      case scanner::token_kind::false_value:
      case scanner::token_kind::number:
      case scanner::token_kind::string:
      case scanner::token_kind::string_escaped:
        append_raw(item);
        return;
      case scanner::token_kind::array: {
        if (item.count == 0) {
          out_.write("[]", 2U);
          return;
        }
        out_.put('[');
        std::size_t cursor = token_index + 1;
        for (std::uint32_t i = 0; i < item.count; ++i) {
          if (i != 0U) {
            out_.put(',');
          }
          newline_indent(depth + 1);
          const scanner::token& child = index_.at(cursor);
          if (child.is_container()) {
            emit(cursor, depth + 1);
            cursor = child.subtree_end;
          } else {
            append_raw(child);
            cursor += 1;
          }
        }
        newline_indent(depth);
        out_.put(']');
        return;
      }
      case scanner::token_kind::object: {
        if (item.count == 0) {
          out_.write("{}", 2U);
          return;
        }
        out_.put('{');
        if (!options_.sort_keys) {
          std::size_t cursor = token_index + 1;
          for (std::uint32_t i = 0; i < item.count; ++i) {
            if (i != 0U) {
              out_.put(',');
            }
            newline_indent(depth + 1);
            const std::size_t value_index = cursor + 1;
            append_raw(index_.at(cursor));
            out_.write(": ", 2U);
            const scanner::token& value_token = index_.at(value_index);
            if (value_token.is_container()) {
              emit(value_index, depth + 1);
              cursor = value_token.subtree_end;
            } else {
              append_raw(value_token);
              cursor = value_index + 1;
            }
          }
          newline_indent(depth);
          out_.put('}');
          return;
        }
        const std::size_t count = item.count;
        const std::size_t base = members_.size();
        const std::size_t decoded_base = members_.decoded_size();
        members_.resize(base + count);
        std::size_t cursor = token_index + 1;
        for (std::uint32_t i = 0; i < item.count; ++i) {
          const scanner::token& key_token = index_.at(cursor);
          const std::size_t value_index = cursor + 1;
          sorted_member& entry = members_.at(base + i);
          entry.key_begin = key_token.begin;
          entry.key_end = key_token.end;
          entry.value_index = static_cast<std::uint32_t>(value_index);
          entry.original = i;
          if (key_token.kind == scanner::token_kind::string_escaped) {
            engine::error ignored;
            const std::string_view body = input_.substr(
                key_token.begin + 1,
                static_cast<std::size_t>(
                    key_token.end - key_token.begin - 2));
            static_cast<void>(members_.decode_key(
                body, static_cast<std::size_t>(key_token.begin) + 1U,
                entry, ignored));
          }
          const scanner::token& value_token = index_.at(value_index);
          cursor = value_token.is_container() ? value_token.subtree_end
                                              : value_index + 1;
        }
        const auto compare_members = [this](
                                         const sorted_member& left,
                                         const sorted_member& right) {
          const int order =
              byte_less::compare(key_of(left), key_of(right));
          if (order != 0) {
            return order < 0;
          }
          return left.original < right.original;
        };
        std::sort(members_.data() + base, members_.data() + base + count,
                  compare_members);
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0U) {
            out_.put(',');
          }
          newline_indent(depth + 1);
          const sorted_member entry = members_.at(base + i);
          out_.write(input_.data() + entry.key_begin,
                     static_cast<std::size_t>(entry.key_end -
                                              entry.key_begin));
          out_.write(": ", 2U);
          emit(entry.value_index, depth + 1);
        }
        newline_indent(depth);
        out_.put('}');
        members_.truncate(base);
        members_.truncate_decoded(decoded_base);
        return;
      }
    }
  }

  std::string_view input_;
  const scanner::structural_index& index_;
  pretty_options options_;
  member_scratch members_;
  std::string target_;
  compact_buffer out_;
};

class merge_writer {
 public:
  merge_writer(const merge_options& options, compact_buffer& out)
      : options_(options), out_(out) {}

  bool merge(const engine::value& left, const engine::value& right,
             const std::string& path, engine::error& error,
             std::size_t depth = 0) {
    if (left.is_object() && right.is_object()) {
      out_.put('{');
      bool first = true;
      for (std::size_t i = 0; i < left.size(); ++i) {
        const std::string_view key = left.key_at(i);
        const std::optional<engine::value> right_child = right.find(key);
        if (!first) {
          out_.put(',');
        }
        first = false;
        append_compact_string(out_, key);
        out_.put(':');
        if (right_child.has_value()) {
          const std::string child_path = path + "/" + escape_token(key);
          if (!merge(left[i], *right_child, child_path, error, depth + 1)) {
            return false;
          }
        } else {
          append_compact_value(out_, left[i], depth + 1);
        }
      }
      for (std::size_t i = 0; i < right.size(); ++i) {
        const std::string_view key = right.key_at(i);
        if (!left.contains(key)) {
          if (!first) {
            out_.put(',');
          }
          first = false;
          append_compact_string(out_, key);
          out_.put(':');
          append_compact_value(out_, right[i], depth + 1);
        }
      }
      out_.put('}');
      return true;
    }
    if (left.is_array() && right.is_array() && options_.concat_arrays) {
      const std::string left_text = reflect::json::stringify(left);
      const std::string right_text = reflect::json::stringify(right);
      out_.put('[');
      if (left_text.size() > 2U) {
        out_.write(left_text.data() + 1U, left_text.size() - 2U);
      }
      if (right_text.size() > 2U) {
        if (left_text.size() > 2U) {
          out_.put(',');
        }
        out_.write(right_text.data() + 1U, right_text.size() - 2U);
      }
      out_.put(']');
      return true;
    }
    if (values_equal(left, right)) {
      append_compact_value(out_, left, depth);
      return true;
    }
    switch (options_.policy) {
      case conflict_policy::prefer_left:
        append_compact_value(out_, left, depth);
        return true;
      case conflict_policy::prefer_right:
        append_compact_value(out_, right, depth);
        return true;
      case conflict_policy::reject:
        break;
    }
    error = engine::error{0, "merge conflict", engine::error_code::conflict, 0,
                          0, path};
    return false;
  }

 private:
  static std::string escape_token(std::string_view token) {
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

  merge_options options_;
  compact_buffer& out_;
};

enum class shape_kind : std::uint8_t {
  null_value,
  boolean,
  integer,
  number,
  string,
  array,
  object,
  mixed,
};

inline constexpr std::uint32_t kNoShapeNode = 0xFFFFFFFFU;
inline constexpr std::size_t kNoShapeField = static_cast<std::size_t>(-1);

// Field keys are views into the parsed document text, which outlives shape
// inference and output. Fields are kept sorted by unsigned UTF-8 bytes so
// output ordering and required-key ordering need no separate containers.
struct shape_field {
  std::string_view key;
  std::uint32_t value_node = kNoShapeNode;
  bool required = false;
  bool seen = false;
};

struct shape_node {
  shape_kind kind = shape_kind::null_value;
  std::uint32_t item_node = kNoShapeNode;
  std::size_t required_count = 0;
  std::vector<shape_field> fields;
};

inline shape_kind shape_kind_of(const engine::value& input) noexcept {
  switch (input.type()) {
    case engine::kind::null_value:
      return shape_kind::null_value;
    case engine::kind::boolean:
      return shape_kind::boolean;
    case engine::kind::integer:
      return shape_kind::integer;
    case engine::kind::floating:
      return shape_kind::number;
    case engine::kind::string:
      return shape_kind::string;
    case engine::kind::array:
      return shape_kind::array;
    case engine::kind::object:
      return shape_kind::object;
  }
  return shape_kind::mixed;
}

inline bool shape_field_less(const shape_field& left,
                             const shape_field& right) noexcept {
  return byte_less::compare(left.key, right.key) < 0;
}

// Builds the merged shape tree in a flat node arena. Array items are a single
// child node index and object fields are stored as a sorted flat vector with a
// required flag per field, avoiding per-field map/set nodes and per-merged-
// object scratch allocations.
class shape_builder {
 public:
  std::uint32_t infer(const engine::value& input) {
    const shape_kind kind = shape_kind_of(input);
    const std::uint32_t node_index = add_node(kind);
    switch (input.type()) {
      case engine::kind::null_value:
      case engine::kind::boolean:
      case engine::kind::integer:
      case engine::kind::floating:
      case engine::kind::string:
        return node_index;
      case engine::kind::array: {
        const std::size_t count = input.size();
        if (count != 0) {
          const std::uint32_t item = infer(input[0]);
          nodes_[node_index].item_node = item;
          for (std::size_t i = 1; i < count; ++i) {
            merge_into(item, input[i]);
          }
        }
        return node_index;
      }
      case engine::kind::object: {
        const std::size_t count = input.size();
        std::vector<shape_field> fields;
        fields.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
          const std::string_view key = input.key_at(i);
          const std::uint32_t value_node = infer(input[i]);
          fields.push_back(shape_field{key, value_node, true, false});
        }
        if (fields.size() > 1) {
          std::sort(fields.begin(), fields.end(), shape_field_less);
        }
        nodes_[node_index].fields = std::move(fields);
        nodes_[node_index].required_count = count;
        return node_index;
      }
    }
    nodes_[node_index].kind = shape_kind::mixed;
    return node_index;
  }

  void merge_into(std::uint32_t target_index, const engine::value& input) {
    const shape_kind current = nodes_[target_index].kind;
    if (current == shape_kind::mixed) {
      return;
    }
    const shape_kind incoming = shape_kind_of(input);
    if (current != incoming) {
      const bool widen =
          (current == shape_kind::integer &&
           incoming == shape_kind::number) ||
          (current == shape_kind::number &&
           incoming == shape_kind::integer);
      shape_node& target = nodes_[target_index];
      target.kind = widen ? shape_kind::number : shape_kind::mixed;
      target.item_node = kNoShapeNode;
      target.fields.clear();
      target.required_count = 0;
      return;
    }
    if (current == shape_kind::array) {
      const std::size_t count = input.size();
      if (count == 0) {
        return;
      }
      std::uint32_t item = nodes_[target_index].item_node;
      if (item == kNoShapeNode) {
        item = infer(input[0]);
        nodes_[target_index].item_node = item;
        for (std::size_t i = 1; i < count; ++i) {
          merge_into(item, input[i]);
        }
        return;
      }
      for (std::size_t i = 0; i < count; ++i) {
        merge_into(item, input[i]);
      }
      return;
    }
    if (current == shape_kind::object) {
      merge_object(target_index, input);
    }
  }

  const std::vector<shape_node>& nodes() const noexcept { return nodes_; }

 private:
  std::uint32_t add_node(shape_kind kind) {
    const std::uint32_t index = static_cast<std::uint32_t>(nodes_.size());
    nodes_.emplace_back();
    nodes_.back().kind = kind;
    return index;
  }

  std::size_t find_field(std::uint32_t node_index,
                         std::string_view key) const noexcept {
    const std::vector<shape_field>& fields = nodes_[node_index].fields;
    const std::size_t count = fields.size();
    if (count <= 16U) {
      for (std::size_t i = 0; i < count; ++i) {
        if (fields[i].key == key) {
          return i;
        }
      }
      return kNoShapeField;
    }
    std::size_t low = 0;
    std::size_t high = count;
    while (low < high) {
      const std::size_t middle = low + (high - low) / 2U;
      const int order = byte_less::compare(fields[middle].key, key);
      if (order == 0) {
        return middle;
      }
      if (order < 0) {
        low = middle + 1;
      } else {
        high = middle;
      }
    }
    return kNoShapeField;
  }

  void merge_object(std::uint32_t node_index, const engine::value& input) {
    const std::size_t count = input.size();
    const bool track_required = nodes_[node_index].required_count != 0;
    if (track_required) {
      for (shape_field& field : nodes_[node_index].fields) {
        if (field.required) {
          field.seen = false;
        }
      }
    }
    std::vector<shape_field> pending;
    for (std::size_t i = 0; i < count; ++i) {
      const std::string_view key = input.key_at(i);
      const std::size_t position = find_field(node_index, key);
      if (position != kNoShapeField) {
        const std::uint32_t value_node =
            nodes_[node_index].fields[position].value_node;
        merge_into(value_node, input[i]);
        if (track_required) {
          shape_field& field = nodes_[node_index].fields[position];
          if (field.required) {
            field.seen = true;
          }
        }
      } else {
        const std::uint32_t value_node = infer(input[i]);
        pending.push_back(shape_field{key, value_node, false, false});
      }
    }
    if (track_required) {
      std::size_t remaining = nodes_[node_index].required_count;
      for (shape_field& field : nodes_[node_index].fields) {
        if (field.required && !field.seen) {
          field.required = false;
          --remaining;
        }
      }
      nodes_[node_index].required_count = remaining;
    }
    if (pending.empty()) {
      return;
    }
    if (pending.size() > 1U) {
      std::sort(pending.begin(), pending.end(), shape_field_less);
    }
    const std::vector<shape_field>& existing = nodes_[node_index].fields;
    std::vector<shape_field> merged;
    merged.reserve(existing.size() + pending.size());
    std::size_t left = 0;
    std::size_t right = 0;
    while (left < existing.size() && right < pending.size()) {
      if (byte_less::compare(existing[left].key, pending[right].key) < 0) {
        merged.push_back(existing[left]);
        ++left;
      } else {
        merged.push_back(pending[right]);
        ++right;
      }
    }
    while (left < existing.size()) {
      merged.push_back(existing[left]);
      ++left;
    }
    while (right < pending.size()) {
      merged.push_back(pending[right]);
      ++right;
    }
    nodes_[node_index].fields = std::move(merged);
  }

  std::vector<shape_node> nodes_;
};

inline void append_shape(std::string& out,
                         const std::vector<shape_node>& nodes,
                         std::uint32_t node_index) {
  const shape_node& node = nodes[node_index];
  out += "{\"type\":\"";
  switch (node.kind) {
    case shape_kind::null_value:
      out += "null";
      break;
    case shape_kind::boolean:
      out += "boolean";
      break;
    case shape_kind::integer:
      out += "integer";
      break;
    case shape_kind::number:
      out += "number";
      break;
    case shape_kind::string:
      out += "string";
      break;
    case shape_kind::array:
      out += "array";
      break;
    case shape_kind::object:
      out += "object";
      break;
    case shape_kind::mixed:
      out += "mixed";
      break;
  }
  out += '"';
  if (node.kind == shape_kind::array && node.item_node != kNoShapeNode) {
    out += ",\"items\":";
    append_shape(out, nodes, node.item_node);
  }
  if (node.kind == shape_kind::object) {
    out += ",\"fields\":{";
    bool first = true;
    for (const shape_field& field : node.fields) {
      if (!first) {
        out.push_back(',');
      }
      first = false;
      append_canonical_string(out, field.key, false);
      out.push_back(':');
      append_shape(out, nodes, field.value_node);
    }
    out += "},\"required\":[";
    first = true;
    if (node.required_count != 0) {
      for (const shape_field& field : node.fields) {
        if (!field.required) {
          continue;
        }
        if (!first) {
          out.push_back(',');
        }
        first = false;
        append_canonical_string(out, field.key, false);
      }
    }
    out += ']';
  }
  out.push_back('}');
}

inline std::uint64_t low_bits_mask(std::size_t count) noexcept {
  if (count == 0) {
    return 0;
  }
  if (count >= 64) {
    return ~std::uint64_t{0};
  }
  return (std::uint64_t{1} << count) - 1;
}

struct minify_state {
  char* dst = nullptr;
  std::size_t written = 0;
  bool in_string = false;
  bool pending_escape = false;
};

inline void minify_copy(minify_state& state, const char* src,
                        std::size_t length) noexcept {
  if (length == 0) {
    return;
  }
  if (length < 16) {
    for (std::size_t i = 0; i < length; ++i) {
      state.dst[state.written + i] = src[i];
    }
  } else {
    std::memcpy(state.dst + state.written, src, length);
  }
  state.written += length;
}

// Marks bytes preceded by an odd run of backslashes and carries escape state
// from the last valid byte into the next block.
inline std::uint64_t minify_escaped_chars(std::uint64_t backslash,
                                          std::uint64_t& carry,
                                          std::size_t length) noexcept {
  if (length == 0) {
    return 0;
  }
  if (backslash == 0) {
    const std::uint64_t escaped = carry;
    carry = 0;
    return escaped;
  }
  constexpr std::uint64_t kOddBits = 0xAAAAAAAAAAAAAAAAULL;
  const std::uint64_t potential_escape = backslash & ~carry;
  const std::uint64_t maybe_escaped = potential_escape << 1;
  const std::uint64_t maybe_escaped_and_odd = maybe_escaped | kOddBits;
  const std::uint64_t even_series_codes_and_odd =
      maybe_escaped_and_odd - potential_escape;
  const std::uint64_t escape_and_terminal_code =
      even_series_codes_and_odd ^ kOddBits;
  const std::uint64_t escaped =
      escape_and_terminal_code ^ (backslash | carry);
  const std::uint64_t escape = escape_and_terminal_code & backslash;
  carry = (escape >> (length - 1)) & 1U;
  return escaped;
}

// Update string and escape state across a block whose bytes are copied
// verbatim (no whitespace). Unescaped quotes toggle string state in parallel.
inline void minify_update_state(minify_state& state, std::size_t length,
                                std::uint64_t quote,
                                std::uint64_t backslash) noexcept {
  const std::uint64_t all = low_bits_mask(length);
  std::uint64_t carry = state.pending_escape ? std::uint64_t{1} : 0;
  const std::uint64_t escaped =
      minify_escaped_chars(backslash & all, carry, length);
  state.pending_escape = (carry & 1U) != 0;
  const std::uint64_t unescaped_quotes = quote & all & ~escaped;
  if ((static_cast<unsigned>(std::popcount(unescaped_quotes)) & 1U) != 0) {
    state.in_string = !state.in_string;
  }
}

// Compact one classified block (up to 64 bytes) of an already-validated JSON
// document. Outside strings only JSON whitespace is dropped; inside strings
// every byte is copied verbatim and backslash-escaped bytes are consumed as
// pairs, matching the scalar state machine exactly.
inline void minify_block(minify_state& state, const char* data,
                         std::size_t length,
                         const simd::block_masks& masks) noexcept {
  const std::uint64_t all = low_bits_mask(length);
  const std::uint64_t quote = masks.quote & all;
  const std::uint64_t backslash = masks.backslash & all;
  const std::uint64_t whitespace = masks.whitespace & all;
  if (whitespace == 0) {
    minify_copy(state, data, length);
    minify_update_state(state, length, quote, backslash);
    return;
  }
  if (state.in_string && (quote | backslash) == 0) {
    state.pending_escape = false;
    minify_copy(state, data, length);
    return;
  }
  std::size_t index = 0;
  if (state.pending_escape) {
    state.dst[state.written++] = data[0];
    state.pending_escape = false;
    index = 1;
  }
  while (index < length) {
    const std::uint64_t remaining = all & (~std::uint64_t{0} << index);
    if (!state.in_string) {
      const std::uint64_t events = (quote | whitespace) & remaining;
      if (events == 0) {
        minify_copy(state, data + index, length - index);
        return;
      }
      const std::size_t hit =
          static_cast<std::size_t>(std::countr_zero(events));
      if (hit > index) {
        const std::uint64_t range =
            low_bits_mask(hit) & ~low_bits_mask(index);
        std::uint64_t plain = (~whitespace) & range;
        while (plain != 0) {
          const std::size_t start =
              static_cast<std::size_t>(std::countr_zero(plain));
          const std::uint64_t ws_after =
              whitespace & range & (~std::uint64_t{0} << start);
          const std::size_t stop =
              ws_after != 0
                  ? static_cast<std::size_t>(std::countr_zero(ws_after))
                  : hit;
          minify_copy(state, data + start, stop - start);
          plain &= ~low_bits_mask(stop);
        }
      }
      if (((quote >> hit) & 1U) != 0) {
        state.dst[state.written++] = '"';
        state.in_string = true;
        index = hit + 1;
        continue;
      }
      const std::uint64_t after =
          (~whitespace) & remaining & ~low_bits_mask(hit + 1);
      if (after == 0) {
        return;
      }
      index = static_cast<std::size_t>(std::countr_zero(after));
      continue;
    }
    const std::uint64_t events = (quote | backslash) & remaining;
    if (events == 0) {
      minify_copy(state, data + index, length - index);
      return;
    }
    const std::size_t hit =
          static_cast<std::size_t>(std::countr_zero(events));
    if (hit > index) {
      minify_copy(state, data + index, hit - index);
    }
    if (((backslash >> hit) & 1U) != 0) {
      state.dst[state.written++] = '\\';
      if (hit + 1 < length) {
        state.dst[state.written++] = data[hit + 1];
        index = hit + 2;
      } else {
        state.pending_escape = true;
        return;
      }
    } else {
      state.dst[state.written++] = '"';
      state.in_string = false;
      index = hit + 1;
    }
  }
}

inline std::string minify_validated(std::string_view input) {
  std::string out;
  out.resize_and_overwrite(input.size(), [&](char* buffer, std::size_t) {
    detail::minify_state state;
    state.dst = buffer;
    std::size_t position = 0;
    constexpr std::size_t kBatchBlocks = 8;
    constexpr std::size_t kBatchBytes = kBatchBlocks * 64;
    REFLECT_CLEAN_INDETERMINATE simd::block_masks batch[kBatchBlocks];
    const char* const data = input.data();
    while (position + kBatchBytes <= input.size()) {
      simd::classify_blocks(data + position, kBatchBlocks, batch);
      for (std::size_t block = 0; block < kBatchBlocks; ++block) {
        detail::minify_block(state, data + position + block * 64, 64,
                             batch[block]);
      }
      position += kBatchBytes;
    }
    while (position + 64 <= input.size()) {
      detail::minify_block(state, data + position, 64,
                           simd::classify_block(data + position));
      position += 64;
    }
    if (position < input.size()) {
      const std::size_t tail = input.size() - position;
      detail::minify_block(state, data + position, tail,
                           simd::classify_tail(data + position, tail));
    }
    return state.written;
  });
  return out;
}

// Reports whether pruning can remove or alter any node in the tree. When no
// node is affected, rebuilding the document is unnecessary because parsing
// already produced the normalized value model that stringify consumes.
inline bool prune_changes(const engine::value& input,
                          const prune_options& options) {
  switch (input.type()) {
    case engine::kind::null_value:
      return options.remove_nulls;
    case engine::kind::array: {
      if (input.size() == 0) {
        return options.remove_empty_arrays;
      }
      for (std::size_t i = 0; i < input.size(); ++i) {
        if (prune_changes(input[i], options)) {
          return true;
        }
      }
      return false;
    }
    case engine::kind::object: {
      if (input.size() == 0) {
        return options.remove_empty_objects;
      }
      for (std::size_t i = 0; i < input.size(); ++i) {
        if (prune_changes(input[i], options)) {
          return true;
        }
      }
      return false;
    }
    case engine::kind::boolean:
    case engine::kind::integer:
    case engine::kind::floating:
    case engine::kind::string:
      return false;
  }
  return true;
}

inline constexpr std::size_t kSmallShapeInputLimit = 1024U;
inline constexpr std::size_t kSmallShapeNodeLimit = 64U;
inline constexpr std::size_t kSmallShapeFieldLimit = 128U;
inline constexpr std::size_t kSmallShapeFieldsPerNodeLimit = 16U;
inline constexpr std::size_t kSmallShapeMembersLimit = 16U;
inline constexpr std::size_t kSmallShapeDepthLimit = 32U;
inline constexpr std::uint16_t kNoSmallShapeField = 0xFFFFU;

// Deterministic eligibility gate for the small-shape token-tape path. A
// single lightweight pass confirms that the document contains object
// structure (an object brace outside a string) and has balanced containers
// without dangling commas, missing keys, or missing values. Lexical details
// and number ranges are not accepted here: candidates still go through the
// scanner and builder, which validate them and fall back to the parser on any
// mismatch. Inputs rejected by this gate go directly to the parser, so
// primitive arrays/scalars take the lean parser path and malformed documents
// are diagnosed once with the parser's exact errors. When a dangling comma
// follows only simple tokens, the parser's exact diagnostic is known and is
// returned directly without reparsing.
inline bool small_shape_object_candidate(std::string_view input,
                                         engine::error* direct_error,
                                         bool* direct_error_set) noexcept {
  const std::size_t size = input.size();
  if (std::memchr(input.data(), '{', size) == nullptr) {
    return false;
  }
  enum class state : std::uint8_t {
    value,
    value_or_end,
    key_or_end,
    key,
    colon,
    comma_or_end,
  };
  char containers[kSmallShapeDepthLimit + 1U];
  std::size_t depth = 0;
  bool saw_object = false;
  bool simple = true;
  std::size_t pos = 0;
  state next = state::value;
  const auto skip_whitespace = [&]() noexcept {
    while (pos < size) {
      const char c = input[pos];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos;
      } else {
        break;
      }
    }
  };
  const auto skip_string = [&]() noexcept -> bool {
    ++pos;
    while (pos < size) {
      const char c = input[pos++];
      if (c == '"') {
        return true;
      }
      if (c == '\\') {
        simple = false;
        if (pos >= size) {
          return false;
        }
        ++pos;
      } else if (static_cast<unsigned char>(c) < 0x20U) {
        return false;
      } else if (static_cast<unsigned char>(c) >= 0x80U) {
        simple = false;
      }
    }
    return false;
  };
  const auto fail_dangling = [&](const char* message) noexcept {
    if (simple && direct_error != nullptr && direct_error_set != nullptr) {
      *direct_error = engine::error{pos, message, engine::error_code::syntax};
      engine::locate_error(input, *direct_error);
      *direct_error_set = true;
    }
    return false;
  };
  const auto consume_scalar = [&]() noexcept -> bool {
    const char c = input[pos];
    if (c == 't' || c == 'f' || c == 'n') {
      const std::string_view literal = c == 't'   ? std::string_view{"true"}
                                       : c == 'f' ? std::string_view{"false"}
                                                  : std::string_view{"null"};
      if (size - pos < literal.size() ||
          input.substr(pos, literal.size()) != literal) {
        return false;
      }
      pos += literal.size();
      return true;
    }
    if (c != '-' && (c < '0' || c > '9')) {
      return false;
    }
    const std::size_t start = pos;
    if (input[pos] == '-') {
      ++pos;
    }
    const std::size_t digits_start = pos;
    bool integer_digits = true;
    while (pos < size) {
      const char d = input[pos];
      if ((d >= '0' && d <= '9') || d == '.' || d == 'e' || d == 'E' ||
          d == '+' || d == '-') {
        if (d < '0' || d > '9') {
          integer_digits = false;
        }
        ++pos;
      } else {
        break;
      }
    }
    if (pos == start) {
      return false;
    }
    if (pos == digits_start) {
      return false;
    }
    const std::size_t digits = pos - digits_start;
    if (!integer_digits || digits > 18U ||
        (digits > 1U && input[digits_start] == '0')) {
      simple = false;
    }
    if (pos < size) {
      const char d = input[pos];
      if (d != ' ' && d != '\t' && d != '\n' && d != '\r' && d != ',' &&
          d != ']' && d != '}') {
        return false;
      }
    }
    return true;
  };
  while (true) {
    skip_whitespace();
    if (depth == 0 && next == state::comma_or_end) {
      return saw_object && pos == size;
    }
    if (pos >= size) {
      return false;
    }
    const char c = input[pos];
    switch (next) {
      case state::value:
      case state::value_or_end:
        if (c == ']' && next == state::value_or_end) {
          if (depth == 0 || containers[depth - 1U] != '[') {
            return false;
          }
          ++pos;
          --depth;
          next = state::comma_or_end;
          break;
        }
        if (c == ']' && next == state::value) {
          return depth != 0 && containers[depth - 1U] == '['
                     ? fail_dangling("expected value")
                     : false;
        }
        if (c == '"') {
          if (!skip_string()) {
            return false;
          }
          next = state::comma_or_end;
        } else if (c == '[' || c == '{') {
          if (depth > kSmallShapeDepthLimit) {
            return false;
          }
          if (c == '{') {
            saw_object = true;
          }
          containers[depth++] = c;
          ++pos;
          next = c == '[' ? state::value_or_end : state::key_or_end;
        } else if (consume_scalar()) {
          next = state::comma_or_end;
        } else {
          return false;
        }
        break;
      case state::key_or_end:
      case state::key:
        if (c == '}' && next == state::key_or_end) {
          if (depth == 0 || containers[depth - 1U] != '{') {
            return false;
          }
          ++pos;
          --depth;
          next = state::comma_or_end;
          break;
        }
        if (c == '}' && next == state::key) {
          return depth != 0 && containers[depth - 1U] == '{'
                     ? fail_dangling("expected string key")
                     : false;
        }
        if (c != '"' || !skip_string()) {
          return false;
        }
        next = state::colon;
        break;
      case state::colon:
        if (c != ':') {
          return false;
        }
        ++pos;
        next = state::value;
        break;
      case state::comma_or_end:
        if (c == ',') {
          ++pos;
          next = containers[depth - 1U] == '[' ? state::value : state::key;
        } else if (c == ']' && containers[depth - 1U] == '[') {
          ++pos;
          --depth;
          next = state::comma_or_end;
        } else if (c == '}' && containers[depth - 1U] == '{') {
          ++pos;
          --depth;
          next = state::comma_or_end;
        } else {
          return false;
        }
        break;
    }
  }
}

struct small_shape_node {
  shape_kind kind = shape_kind::null_value;
  std::uint16_t first_field = kNoSmallShapeField;
  std::uint16_t field_count = 0;
  std::uint16_t required_count = 0;
  std::int16_t item_node = -1;
};

struct small_shape_field {
  std::string_view key;
  std::uint16_t value_node = 0;
  std::uint16_t next = kNoSmallShapeField;
  bool required = false;
  bool seen = false;
};

inline bool small_shape_integer_lexeme(std::string_view lexeme) noexcept {
  if (lexeme.find_first_of(".eE") != std::string_view::npos) {
    return false;
  }
  const std::size_t size = lexeme.size();
  std::size_t start = 0;
  const bool negative = size != 0 && lexeme[0] == '-';
  if (negative) {
    start = 1;
  }
  if (start >= size) {
    return false;
  }
  for (std::size_t i = start; i < size; ++i) {
    if (!decimal_digit(lexeme[i])) {
      return false;
    }
  }
  const std::size_t digits = size - start;
  if (digits < 19U) {
    return true;
  }
  if (digits > 19U) {
    return false;
  }
  static constexpr char max_positive[] = "9223372036854775807";
  static constexpr char max_negative[] = "9223372036854775808";
  const char* const limit = negative ? max_negative : max_positive;
  return std::memcmp(lexeme.data() + start, limit, 19U) <= 0;
}

inline bool small_shape_valid_double(std::string_view lexeme) noexcept {
  double parsed = 0.0;
  const char* const first = lexeme.data();
  const char* const last = first + lexeme.size();
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  return ec == std::errc{} && ptr == last && std::isfinite(parsed);
}

inline bool small_shape_number_valid(std::string_view lexeme) noexcept {
  if (small_shape_integer_lexeme(lexeme)) {
    return true;
  }
  return small_shape_valid_double(lexeme);
}

inline bool small_shape_validate_numbers(
    std::string_view input, const scanner::structural_index& index) noexcept {
  for (const scanner::token& item : index.tokens()) {
    if (item.kind != scanner::token_kind::number) {
      continue;
    }
    const std::string_view lexeme = input.substr(
        item.begin, static_cast<std::size_t>(item.end - item.begin));
    if (!small_shape_number_valid(lexeme)) {
      return false;
    }
  }
  return true;
}

inline shape_kind small_shape_token_kind(std::string_view input,
                                         const scanner::token& token) noexcept {
  switch (token.kind) {
    case scanner::token_kind::null_value:
      return shape_kind::null_value;
    case scanner::token_kind::false_value:
    case scanner::token_kind::true_value:
      return shape_kind::boolean;
    case scanner::token_kind::number: {
      const std::string_view lexeme = input.substr(
          token.begin, static_cast<std::size_t>(token.end - token.begin));
      return small_shape_integer_lexeme(lexeme) ? shape_kind::integer
                                                : shape_kind::number;
    }
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return shape_kind::string;
    case scanner::token_kind::array:
      return shape_kind::array;
    case scanner::token_kind::object:
      return shape_kind::object;
  }
  return shape_kind::mixed;
}

// Small-document shape inference directly over the scanner token tape using a
// fixed-size node/field arena. Escaped keys, oversized trees, and invalid
// numbers fall back to the general parser path so output and errors stay
// byte-for-byte identical.
class small_shape_builder {
 public:
  small_shape_builder(std::string_view input,
                      const scanner::structural_index& index) noexcept
      : input_(input), index_(index), node_count_(0), field_count_(0) {}

  bool build(std::string& out) {
    const std::int16_t root = infer(0, 0);
    if (root < 0) {
      return false;
    }
    out.reserve(input_.size() * 3U + 64U);
    append(out, static_cast<std::uint16_t>(root));
    return true;
  }

 private:
  struct small_member_ref {
    std::string_view key;
    std::uint32_t value_index = 0;
  };

  std::int16_t add_node(shape_kind kind) noexcept {
    if (node_count_ >= kSmallShapeNodeLimit) {
      return -1;
    }
    const std::uint16_t index = static_cast<std::uint16_t>(node_count_++);
    nodes_[index] = small_shape_node{};
    nodes_[index].kind = kind;
    return static_cast<std::int16_t>(index);
  }

  bool add_field(std::int16_t node_index, std::string_view key,
                 std::uint16_t value_node, bool required) noexcept {
    if (field_count_ >= kSmallShapeFieldLimit ||
        nodes_[node_index].field_count >= kSmallShapeFieldsPerNodeLimit) {
      return false;
    }
    const std::uint16_t index = static_cast<std::uint16_t>(field_count_++);
    small_shape_field& field = fields_[index];
    field.key = key;
    field.value_node = value_node;
    field.required = required;
    field.seen = false;
    field.next = nodes_[node_index].first_field;
    nodes_[node_index].first_field = index;
    ++nodes_[node_index].field_count;
    return true;
  }

  std::int16_t find_field(std::int16_t node_index,
                          std::string_view key) const noexcept {
    for (std::uint16_t index = nodes_[node_index].first_field;
         index != kNoSmallShapeField; index = fields_[index].next) {
      if (fields_[index].key == key) {
        return static_cast<std::int16_t>(index);
      }
    }
    return -1;
  }

  void clear_node(std::int16_t node_index) noexcept {
    small_shape_node& node = nodes_[node_index];
    node.first_field = kNoSmallShapeField;
    node.field_count = 0;
    node.required_count = 0;
    node.item_node = -1;
  }

  bool collect_members(const scanner::token& object,
                       std::size_t token_index,
                       small_member_ref* members,
                       std::size_t& member_count) const {
    if (object.count > kSmallShapeMembersLimit) {
      return false;
    }
    member_count = 0;
    std::size_t cursor = token_index + 1U;
    for (std::uint32_t i = 0; i < object.count; ++i) {
      const scanner::token& key_token = index_.at(cursor);
      if (key_token.kind == scanner::token_kind::string_escaped) {
        return false;
      }
      const std::string_view key = input_.substr(
          key_token.begin + 1U,
          static_cast<std::size_t>(key_token.end - key_token.begin - 2U));
      const std::size_t value_index = cursor + 1U;
      bool duplicate = false;
      for (std::size_t j = 0; j < member_count; ++j) {
        if (byte_less::compare(members[j].key, key) == 0) {
          members[j].value_index =
              static_cast<std::uint32_t>(value_index);
          duplicate = true;
          break;
        }
      }
      if (!duplicate) {
        members[member_count++] =
            small_member_ref{key, static_cast<std::uint32_t>(value_index)};
      }
      const scanner::token& value_token = index_.at(value_index);
      cursor = value_token.is_container()
                   ? static_cast<std::size_t>(value_token.subtree_end)
                   : value_index + 1U;
    }
    return true;
  }

  std::int16_t infer(std::size_t token_index, std::size_t depth) {
    if (depth > kSmallShapeDepthLimit) {
      return -1;
    }
    const scanner::token& token = index_.at(token_index);
    const shape_kind kind = small_shape_token_kind(input_, token);
    const std::int16_t node_index = add_node(kind);
    if (node_index < 0) {
      return -1;
    }
    if (kind == shape_kind::array) {
      if (token.count == 0) {
        return node_index;
      }
      std::size_t cursor = token_index + 1U;
      const scanner::token& first = index_.at(cursor);
      const std::int16_t item = infer(cursor, depth + 1U);
      if (item < 0) {
        return -1;
      }
      nodes_[node_index].item_node = item;
      cursor = first.is_container()
                   ? static_cast<std::size_t>(first.subtree_end)
                   : cursor + 1U;
      for (std::uint32_t i = 1; i < token.count; ++i) {
        if (!merge_into(item, cursor, depth + 1U)) {
          return -1;
        }
        const scanner::token& child = index_.at(cursor);
        cursor = child.is_container()
                     ? static_cast<std::size_t>(child.subtree_end)
                     : cursor + 1U;
      }
      return node_index;
    }
    if (kind == shape_kind::object) {
      REFLECT_CLEAN_INDETERMINATE
      small_member_ref members[kSmallShapeMembersLimit];
      std::size_t member_count = 0;
      if (!collect_members(token, token_index, members, member_count)) {
        return -1;
      }
      for (std::size_t i = 0; i < member_count; ++i) {
        const std::int16_t child =
            infer(members[i].value_index, depth + 1U);
        if (child < 0 ||
            !add_field(node_index, members[i].key,
                       static_cast<std::uint16_t>(child), true)) {
          return -1;
        }
      }
      nodes_[node_index].required_count =
          static_cast<std::uint16_t>(member_count);
    }
    return node_index;
  }

  bool merge_into(std::int16_t node_index, std::size_t token_index,
                  std::size_t depth) {
    if (depth > kSmallShapeDepthLimit) {
      return false;
    }
    const scanner::token& token = index_.at(token_index);
    const shape_kind incoming = small_shape_token_kind(input_, token);
    if (nodes_[node_index].kind != incoming) {
      const bool widen =
          (nodes_[node_index].kind == shape_kind::integer &&
           incoming == shape_kind::number) ||
          (nodes_[node_index].kind == shape_kind::number &&
           incoming == shape_kind::integer);
      nodes_[node_index].kind = widen ? shape_kind::number : shape_kind::mixed;
      clear_node(node_index);
      return true;
    }
    if (incoming == shape_kind::array) {
      if (token.count == 0) {
        return true;
      }
      std::size_t cursor = token_index + 1U;
      const scanner::token& first = index_.at(cursor);
      std::int16_t item = nodes_[node_index].item_node;
      if (item < 0) {
        item = infer(cursor, depth + 1U);
        if (item < 0) {
          return false;
        }
        nodes_[node_index].item_node = item;
        cursor = first.is_container()
                     ? static_cast<std::size_t>(first.subtree_end)
                     : cursor + 1U;
        for (std::uint32_t i = 1; i < token.count; ++i) {
          if (!merge_into(item, cursor, depth + 1U)) {
            return false;
          }
          const scanner::token& child = index_.at(cursor);
          cursor = child.is_container()
                       ? static_cast<std::size_t>(child.subtree_end)
                       : cursor + 1U;
        }
        return true;
      }
      for (std::uint32_t i = 0; i < token.count; ++i) {
        if (!merge_into(item, cursor, depth + 1U)) {
          return false;
        }
        const scanner::token& child = index_.at(cursor);
        cursor = child.is_container()
                     ? static_cast<std::size_t>(child.subtree_end)
                     : cursor + 1U;
      }
      return true;
    }
    if (incoming == shape_kind::object) {
      return merge_object(node_index, token_index, depth);
    }
    return true;
  }

  bool merge_object(std::int16_t node_index, std::size_t token_index,
                    std::size_t depth) {
    const scanner::token& token = index_.at(token_index);
    REFLECT_CLEAN_INDETERMINATE
    small_member_ref members[kSmallShapeMembersLimit];
    std::size_t member_count = 0;
    if (!collect_members(token, token_index, members, member_count)) {
      return false;
    }
    const bool track_required = nodes_[node_index].required_count != 0;
    if (track_required) {
      for (std::uint16_t index = nodes_[node_index].first_field;
           index != kNoSmallShapeField; index = fields_[index].next) {
        if (fields_[index].required) {
          fields_[index].seen = false;
        }
      }
    }
    for (std::size_t i = 0; i < member_count; ++i) {
      const std::int16_t field_index =
          find_field(node_index, members[i].key);
      if (field_index >= 0) {
        small_shape_field& field = fields_[field_index];
        if (!merge_into(static_cast<std::int16_t>(field.value_node),
                        members[i].value_index, depth + 1U)) {
          return false;
        }
        if (track_required && field.required) {
          field.seen = true;
        }
      } else {
        const std::int16_t child =
            infer(members[i].value_index, depth + 1U);
        if (child < 0 ||
            !add_field(node_index, members[i].key,
                       static_cast<std::uint16_t>(child), false)) {
          return false;
        }
      }
    }
    if (track_required) {
      std::uint16_t remaining = nodes_[node_index].required_count;
      for (std::uint16_t index = nodes_[node_index].first_field;
           index != kNoSmallShapeField; index = fields_[index].next) {
        if (fields_[index].required && !fields_[index].seen) {
          fields_[index].required = false;
          --remaining;
        }
      }
      nodes_[node_index].required_count = remaining;
    }
    return true;
  }

  void append(std::string& out, std::uint16_t node_index) const {
    const small_shape_node& node = nodes_[node_index];
    out += "{\"type\":\"";
    switch (node.kind) {
      case shape_kind::null_value:
        out += "null";
        break;
      case shape_kind::boolean:
        out += "boolean";
        break;
      case shape_kind::integer:
        out += "integer";
        break;
      case shape_kind::number:
        out += "number";
        break;
      case shape_kind::string:
        out += "string";
        break;
      case shape_kind::array:
        out += "array";
        break;
      case shape_kind::object:
        out += "object";
        break;
      case shape_kind::mixed:
        out += "mixed";
        break;
    }
    out += '"';
    if (node.kind == shape_kind::array && node.item_node >= 0) {
      out += ",\"items\":";
      append(out, static_cast<std::uint16_t>(node.item_node));
    }
    if (node.kind == shape_kind::object) {
      out += ",\"fields\":{";
      REFLECT_CLEAN_INDETERMINATE
      std::uint16_t order[kSmallShapeFieldsPerNodeLimit];
      std::size_t count = 0;
      for (std::uint16_t index = node.first_field;
           index != kNoSmallShapeField; index = fields_[index].next) {
        order[count++] = index;
      }
      for (std::size_t i = 1; i < count; ++i) {
        const std::uint16_t current = order[i];
        const std::string_view key = fields_[current].key;
        std::size_t position = i;
        while (position > 0 &&
               byte_less::compare(key, fields_[order[position - 1]].key) < 0) {
          order[position] = order[position - 1];
          --position;
        }
        order[position] = current;
      }
      bool first = true;
      for (std::size_t i = 0; i < count; ++i) {
        if (!first) {
          out.push_back(',');
        }
        first = false;
        const small_shape_field& field = fields_[order[i]];
        append_canonical_string(out, field.key, false);
        out.push_back(':');
        append(out, field.value_node);
      }
      out += "},\"required\":[";
      first = true;
      for (std::size_t i = 0; i < count; ++i) {
        const small_shape_field& field = fields_[order[i]];
        if (!field.required) {
          continue;
        }
        if (!first) {
          out.push_back(',');
        }
        first = false;
        append_canonical_string(out, field.key, false);
      }
      out += ']';
    }
    out.push_back('}');
  }

  std::string_view input_;
  const scanner::structural_index& index_;
  small_shape_node nodes_[kSmallShapeNodeLimit];
  small_shape_field fields_[kSmallShapeFieldLimit];
  std::size_t node_count_;
  std::size_t field_count_;
};

inline bool build_small_shape(std::string_view input,
                              const scanner::structural_index& index,
                              std::string& out) {
  if (!small_shape_validate_numbers(input, index)) {
    return false;
  }
  REFLECT_CLEAN_INDETERMINATE small_shape_builder builder{input, index};
  return builder.build(out);
}

}  // namespace detail

inline std::string digest::hex() const {
  std::string out(16, '0');
  for (std::size_t i = 0; i < 16; ++i) {
    const std::size_t shift = (15 - i) * 4;
    out[i] = detail::hex_digits[static_cast<std::size_t>(
        (value >> shift) & 0x0FU)];
  }
  return out;
}

inline engine::result<std::string> minify(std::string_view input) {
  engine::result<scanner::structural_index> index = scanner::build(input);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  return detail::minify_validated(input);
}

inline engine::result<std::string> pretty(std::string_view input,
                                          const pretty_options& options) {
  engine::result<scanner::structural_index> index = scanner::build(input);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  REFLECT_CLEAN_INDETERMINATE detail::pretty_writer writer{input, *index,
                                                           options};
  return writer.run();
}

inline engine::result<std::string> canonical(std::string_view input,
                                             const canonical_options& options) {
  engine::format::parse_options parse_options;
  parse_options.duplicates = options.duplicates;
  engine::result<scanner::structural_index> index =
      scanner::build(input, parse_options);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  engine::error number_error;
  if (!detail::validate_numbers(input, *index, number_error)) {
    return std::unexpected<engine::error>{std::move(number_error)};
  }
  REFLECT_CLEAN_INDETERMINATE detail::canonical_writer writer{input, *index,
                                                              options};
  return writer.run();
}

inline engine::result<std::string> prune(std::string_view input,
                                         const prune_options& options) {
  engine::result<engine::document> parsed = parser::parse(input);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  if (!detail::prune_changes(parsed->root(), options)) {
    return reflect::json::stringify(*parsed);
  }
  std::string out;
  out.reserve(input.size() + 64);
  REFLECT_CLEAN_INDETERMINATE detail::compact_buffer buffer{out};
  detail::prune_writer writer{options, buffer};
  if (!writer.emit(parsed->root())) {
    switch (parsed->root().type()) {
      case engine::kind::array:
        buffer.write("[]", 2U);
        break;
      case engine::kind::object:
        buffer.write("{}", 2U);
        break;
      case engine::kind::null_value:
      default:
        buffer.write("null", 4U);
        break;
    }
  }
  buffer.flush();
  return out;
}

inline engine::result<std::string> merge(std::string_view left,
                                         std::string_view right,
                                         const merge_options& options) {
  engine::result<engine::document> parsed_left = parser::parse(left);
  if (!parsed_left) {
    return std::unexpected<engine::error>{std::move(parsed_left.error())};
  }
  engine::result<engine::document> parsed_right = parser::parse(right);
  if (!parsed_right) {
    return std::unexpected<engine::error>{std::move(parsed_right.error())};
  }
  const std::size_t total = left.size() + right.size();
  std::string out;
  out.reserve(total + total / 8 + 64);
  REFLECT_CLEAN_INDETERMINATE detail::compact_buffer buffer{out};
  detail::merge_writer writer{options, buffer};
  const std::string path;
  engine::error error;
  if (!writer.merge(parsed_left->root(), parsed_right->root(), path, error)) {
    return std::unexpected<engine::error>{std::move(error)};
  }
  buffer.flush();
  return out;
}

inline engine::result<digest> fingerprint(std::string_view input) {
  engine::result<std::string> canonical_text = canonical(input);
  if (!canonical_text) {
    return std::unexpected<engine::error>{std::move(canonical_text.error())};
  }
  std::uint64_t hash = 14695981039346656037ULL;
  for (const char c : *canonical_text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  return digest{hash};
}

inline engine::result<std::string> shape(std::string_view input) {
  engine::error direct_error;
  bool direct_error_set = false;
  if (input.size() <= detail::kSmallShapeInputLimit &&
      detail::small_shape_object_candidate(input, &direct_error,
                                           &direct_error_set)) {
    engine::result<scanner::structural_index> index = scanner::build(input);
    if (index) {
      std::string out;
      if (detail::build_small_shape(input, *index, out)) {
        return out;
      }
    }
  }
  if (direct_error_set) {
    return std::unexpected<engine::error>{std::move(direct_error)};
  }
  engine::result<engine::document> parsed = parser::parse(input);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  detail::shape_builder builder;
  const std::uint32_t root = builder.infer(parsed->root());
  std::string out;
  out.reserve(256);
  detail::append_shape(out, builder.nodes(), root);
  return out;
}

}  // namespace reflect::json::clean
