module;

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#define REFLECT_ALWAYS_INLINE [[gnu::always_inline]] inline
#define REFLECT_COLD [[gnu::cold]]
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#define REFLECT_ALWAYS_INLINE __forceinline
#define REFLECT_COLD
#else
#define REFLECT_NOINLINE
#define REFLECT_ALWAYS_INLINE inline
#define REFLECT_COLD
#endif

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

export module reflect.json.lexer;

import reflect.engine;
import reflect.simd;

namespace reflect::json::lexer::detail {

inline constexpr std::array<std::uint8_t, 256> make_whitespace_table() {
  std::array<std::uint8_t, 256> table{};
  table[static_cast<std::size_t>(' ')] = 1;
  table[static_cast<std::size_t>('\t')] = 1;
  table[static_cast<std::size_t>('\n')] = 1;
  table[static_cast<std::size_t>('\r')] = 1;
  return table;
}

inline constexpr std::array<std::uint8_t, 256> whitespace_table =
    make_whitespace_table();

inline constexpr std::array<std::uint8_t, 256> make_hex_table() {
  std::array<std::uint8_t, 256> table{};
  table.fill(0xFFU);
  for (std::uint32_t digit = 0; digit < 10; ++digit) {
    table[static_cast<std::size_t>('0' + digit)] =
        static_cast<std::uint8_t>(digit);
  }
  for (std::uint32_t digit = 0; digit < 6; ++digit) {
    const std::uint8_t value = static_cast<std::uint8_t>(10 + digit);
    table[static_cast<std::size_t>('a' + digit)] = value;
    table[static_cast<std::size_t>('A' + digit)] = value;
  }
  return table;
}

inline constexpr std::array<std::uint8_t, 256> hex_table = make_hex_table();

inline constexpr std::array<std::uint8_t, 256> make_escape_table() {
  std::array<std::uint8_t, 256> table{};
  table[static_cast<std::size_t>('"')] = static_cast<std::uint8_t>('"');
  table[static_cast<std::size_t>('\\')] = static_cast<std::uint8_t>('\\');
  table[static_cast<std::size_t>('/')] = static_cast<std::uint8_t>('/');
  table[static_cast<std::size_t>('b')] = 0x08U;
  table[static_cast<std::size_t>('f')] = 0x0CU;
  table[static_cast<std::size_t>('n')] = 0x0AU;
  table[static_cast<std::size_t>('r')] = 0x0DU;
  table[static_cast<std::size_t>('t')] = 0x09U;
  table[static_cast<std::size_t>('u')] = 0xFFU;
  return table;
}

inline constexpr std::array<std::uint8_t, 256> escape_table =
    make_escape_table();

// Packed as (length << 16) | (second_min << 8) | second_max so one 32-bit
// table load yields the sequence length and both continuation bounds.
inline constexpr std::uint32_t utf8_entry(std::uint8_t length,
                                          std::uint8_t second_min,
                                          std::uint8_t second_max) {
  return (static_cast<std::uint32_t>(length) << 16U) |
         (static_cast<std::uint32_t>(second_min) << 8U) |
         static_cast<std::uint32_t>(second_max);
}

inline constexpr std::array<std::uint32_t, 256> make_utf8_table() {
  std::array<std::uint32_t, 256> table{};
  for (std::size_t byte = 0xC2; byte <= 0xDF; ++byte) {
    table[byte] = utf8_entry(2, 0x80, 0xBF);
  }
  table[0xE0] = utf8_entry(3, 0xA0, 0xBF);
  for (std::size_t byte = 0xE1; byte <= 0xEC; ++byte) {
    table[byte] = utf8_entry(3, 0x80, 0xBF);
  }
  table[0xED] = utf8_entry(3, 0x80, 0x9F);
  for (std::size_t byte = 0xEE; byte <= 0xEF; ++byte) {
    table[byte] = utf8_entry(3, 0x80, 0xBF);
  }
  table[0xF0] = utf8_entry(4, 0x90, 0xBF);
  for (std::size_t byte = 0xF1; byte <= 0xF3; ++byte) {
    table[byte] = utf8_entry(4, 0x80, 0xBF);
  }
  table[0xF4] = utf8_entry(4, 0x80, 0x8F);
  return table;
}

inline constexpr std::array<std::uint32_t, 256> utf8_table =
    make_utf8_table();

inline constexpr std::array<std::uint8_t, 256> make_plain_table() {
  std::array<std::uint8_t, 256> table{};
  for (std::size_t byte = 0x20; byte <= 0x7FU; ++byte) {
    if (byte != 0x22U && byte != 0x5CU) {
      table[byte] = 1;
    }
  }
  return table;
}

inline constexpr std::array<std::uint8_t, 256> plain_table = make_plain_table();

inline bool is_digit(unsigned char value) noexcept {
  return static_cast<unsigned>(value - '0') <= 9U;
}

inline engine::error_code code_for(std::string_view message) noexcept {
  if (message.starts_with("invalid unicode escape") ||
      message.starts_with("unpaired high surrogate") ||
      message.starts_with("unpaired low surrogate") ||
      message.starts_with("invalid escape sequence")) {
    return engine::error_code::invalid_escape;
  }
  if (message.starts_with("unterminated string") ||
      message.starts_with("control character in string")) {
    return engine::error_code::invalid_string;
  }
  if (message.starts_with("invalid UTF-8")) {
    return engine::error_code::invalid_utf8;
  }
  if (message.starts_with("invalid number") ||
      message.starts_with("leading zero") ||
      message.starts_with("expected digit")) {
    return engine::error_code::invalid_number;
  }
  return engine::error_code::syntax;
}

inline void set_error(engine::error& err, std::size_t offset,
                      const char* message) {
  err.offset = offset;
  err.message = message;
  err.code = code_for(message);
  err.line = 0;
  err.column = 0;
}

// Cold error reporting stays out of line so token scanners keep only the
// successful path in their inlined bodies.
REFLECT_NOINLINE inline bool fail_token(std::string_view input,
                                         engine::error& err,
                                         std::size_t offset,
                                         const char* message) {
  set_error(err, offset, message);
  engine::locate_error(input, err);
  return false;
}

REFLECT_NOINLINE inline bool fail_string(std::string& out,
                                          std::size_t original_size,
                                          std::string_view input,
                                          engine::error& err,
                                          std::size_t offset,
                                          const char* message) {
  out.resize(original_size);
  return fail_token(input, err, offset, message);
}

inline std::uint32_t load_u32_le(const char* data) noexcept {
  std::uint32_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

// Bit 7 of every byte that is a quote, backslash, control byte, or non-ASCII
// byte. Bytes are loaded in little-endian lane order so bit 8 * i corresponds
// to data[i] on every host byte order. Plain bytes never borrow across lanes,
// so the lowest set bit is the first special byte.
inline std::uint64_t non_plain_word_mask(const char* bytes) noexcept {
  constexpr std::uint64_t high_bits = 0x8080808080808080ULL;
  constexpr std::uint64_t low_bits = 0x0101010101010101ULL;
  constexpr std::uint64_t space_bytes = 0x2020202020202020ULL;
  constexpr std::uint64_t quote_bytes = 0x2222222222222222ULL;
  constexpr std::uint64_t slash_bytes = 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t word = reflect::simd::detail::load_u64_le(bytes);
  const std::uint64_t control = (word - space_bytes) & ~word & high_bits;
  const std::uint64_t quoted = word ^ quote_bytes;
  const std::uint64_t quote = (quoted - low_bits) & ~quoted & high_bits;
  const std::uint64_t slashed = word ^ slash_bytes;
  const std::uint64_t backslash =
      (slashed - low_bits) & ~slashed & high_bits;
  return control | quote | backslash | (word & high_bits);
}

// Returns the index of the first byte that is not a plain ASCII string byte.
// Very short runs use a word-at-a-time scan; longer runs delegate to
// reflect::simd::scan_plain_run so the active SIMD kernel is used.
inline std::size_t scan_plain_run(std::string_view text,
                                  std::size_t index) noexcept {
  const std::size_t size = text.size();
  if (index >= size) {
    return size;
  }
  const char* const data = text.data();
  const std::size_t scalar_limit = size - index < 32 ? size : index + 32;
  while (index + 8U <= scalar_limit) {
    const std::uint64_t mask = non_plain_word_mask(data + index);
    if (mask != 0) {
      return index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
    }
    index += 8U;
  }
  while (index < scalar_limit &&
         plain_table[static_cast<unsigned char>(data[index])] != 0U) {
    ++index;
  }
  if (index < scalar_limit || index >= size) {
    return index;
  }
  return reflect::simd::scan_plain_run(text, index);
}

// High bit in every byte of a word that is not an ASCII digit. The mask is
// exact for the first non-digit lane regardless of carries from later lanes.
inline std::uint64_t non_digit_word_mask(std::uint64_t word) noexcept {
  const std::uint64_t x = word ^ 0x3030303030303030ULL;
  return (x | (x + 0x7676767676767676ULL)) & 0x8080808080808080ULL;
}

// Scans a run of ASCII digits starting at index. The first 32 bytes and the
// final tail use word-at-a-time SWAR; long runs use the digit mask from the
// active SIMD classifier.
REFLECT_NOINLINE std::size_t scan_digit_run(std::string_view text,
                                              std::size_t index) noexcept {
  const std::size_t size = text.size();
  if (index >= size) {
    return size;
  }
  const char* const data = text.data();
  const std::size_t scalar_limit = size - index < 32 ? size : index + 32;
  while (scalar_limit - index >= 8U) {
    const std::uint64_t mask =
        non_digit_word_mask(reflect::simd::detail::load_u64_le(data + index));
    if (mask != 0) {
      return index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
    }
    index += 8U;
  }
  while (index < scalar_limit) {
    const unsigned char byte = static_cast<unsigned char>(data[index]);
    if (byte < 0x30U || byte > 0x39U) {
      return index;
    }
    ++index;
  }
  if (index >= size) {
    return size;
  }
  while (size - index >= 64) {
    const reflect::simd::block_masks masks =
        reflect::simd::classify_block(data + index);
    const std::uint64_t not_digits = ~masks.digits;
    if (not_digits != 0) {
      return index +
             static_cast<std::size_t>(std::countr_zero(not_digits));
    }
    index += 64;
  }
  while (size - index >= 8U) {
    const std::uint64_t mask =
        non_digit_word_mask(reflect::simd::detail::load_u64_le(data + index));
    if (mask != 0) {
      return index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
    }
    index += 8U;
  }
  while (index < size) {
    const unsigned char byte = static_cast<unsigned char>(data[index]);
    if (byte < 0x30U || byte > 0x39U) {
      break;
    }
    ++index;
  }
  return index;
}

// Handles the common short digit run with one speculative word load so the
// out-of-line long-run scanner is only entered for runs of 8+ digits.
inline std::size_t scan_digit_run_fast(std::string_view text,
                                       std::size_t index) noexcept {
  const std::size_t size = text.size();
  if (index < size && size - index >= 8U) {
    const std::uint64_t mask = non_digit_word_mask(
        reflect::simd::detail::load_u64_le(text.data() + index));
    if (mask != 0) {
      return index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
    }
    return scan_digit_run(text, index + 8U);
  }
  return scan_digit_run(text, index);
}

// Parses exactly four hexadecimal digits at index. On failure sets bad_offset
// to the first missing or non-hex position and returns false. A complete
// four-digit window is decoded without a loop; the per-digit hex table still
// decides the exact first invalid offset.
inline bool parse_hex4(std::string_view text, std::size_t& index,
                       std::uint32_t& value, std::size_t& bad_offset) noexcept {
  const std::size_t size = text.size();
  const char* const data = text.data();
  if (index <= size && size - index >= 4U) {
    const std::uint8_t first =
        hex_table[static_cast<unsigned char>(data[index])];
    const std::uint8_t second =
        hex_table[static_cast<unsigned char>(data[index + 1U])];
    const std::uint8_t third =
        hex_table[static_cast<unsigned char>(data[index + 2U])];
    const std::uint8_t fourth =
        hex_table[static_cast<unsigned char>(data[index + 3U])];
    if (((first | second | third | fourth) & 0xF0U) == 0U) {
      value = (static_cast<std::uint32_t>(first) << 12U) |
              (static_cast<std::uint32_t>(second) << 8U) |
              (static_cast<std::uint32_t>(third) << 4U) |
              static_cast<std::uint32_t>(fourth);
      index += 4U;
      return true;
    }
    if (first == 0xFFU) {
      bad_offset = index;
      return false;
    }
    if (second == 0xFFU) {
      bad_offset = index + 1U;
      return false;
    }
    if (third == 0xFFU) {
      bad_offset = index + 2U;
      return false;
    }
    bad_offset = index + 3U;
    return false;
  }
  std::uint32_t decoded = 0;
  for (int digit_index = 0; digit_index < 4; ++digit_index) {
    if (index >= size) {
      bad_offset = size;
      return false;
    }
    const std::uint8_t digit =
        hex_table[static_cast<unsigned char>(data[index])];
    if (digit == 0xFFU) {
      bad_offset = index;
      return false;
    }
    decoded = (decoded << 4) | static_cast<std::uint32_t>(digit);
    ++index;
  }
  value = decoded;
  return true;
}

// Encodes one Unicode scalar as UTF-8 directly into the destination string.
// Short byte sequences use push_back so no temporary buffer or append call is
// needed for the common two- and three-byte cases.
inline void append_utf8(std::string& out, std::uint32_t code_point) {
  if (code_point <= 0x7FU) {
    out.push_back(static_cast<char>(code_point));
    return;
  }
  if (code_point <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (code_point >> 6)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
    return;
  }
  if (code_point <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (code_point >> 12)));
    out.push_back(static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
    return;
  }
  out.push_back(static_cast<char>(0xF0U | (code_point >> 18)));
  out.push_back(static_cast<char>(0x80U | ((code_point >> 12) & 0x3FU)));
  out.push_back(static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
  out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
}

}  // namespace reflect::json::lexer::detail

export namespace reflect::json::lexer {

enum class token_kind : std::uint8_t {
  end_of_input,
  null_value,
  boolean,
  number,
  string,
  array_begin,
  array_end,
  object_begin,
  object_end,
};

struct cursor {
  std::string_view input;
  std::size_t pos = 0;
  bool validate_utf8 = true;

  bool eof() const noexcept { return pos >= input.size(); }

  char peek() const noexcept {
    return pos < input.size() ? input[pos] : '\0';
  }

  void skip_whitespace() noexcept;

  bool consume_literal(std::string_view literal) noexcept;

  // Assumes input[pos] == '"'. Decodes the string into out and advances past
  // the closing quote. On failure fills err and returns false.
  bool scan_string(std::string& out, engine::error& err);

  // Scans a JSON number lexeme. On failure fills err and returns false.
  bool scan_number(std::string_view& raw, engine::error& err);
};

inline void cursor::skip_whitespace() noexcept {
  const std::size_t size = input.size();
  const char* const data = input.data();
  std::size_t index = pos;
  if (index >= size ||
      static_cast<unsigned char>(data[index]) > 0x20U) {
    return;
  }
  std::size_t steps = 0;
  while (index < size && steps < 16 &&
         detail::whitespace_table[static_cast<unsigned char>(data[index])] !=
             0U) {
    ++index;
    ++steps;
  }
  if (index < size && steps >= 16 &&
      detail::whitespace_table[static_cast<unsigned char>(data[index])] != 0U) {
    index = reflect::simd::skip_whitespace(input, index);
  }
  pos = index;
}

inline bool cursor::consume_literal(std::string_view literal) noexcept {
  const std::size_t size = input.size();
  if (pos > size || size - pos < literal.size()) {
    return false;
  }
  const std::size_t length = literal.size();
  if (length == 0) {
    return true;
  }
  const char* const source = input.data() + pos;
  const char* const expected = literal.data();
  if (length == 4U) {
    if (detail::load_u32_le(source) != detail::load_u32_le(expected)) {
      return false;
    }
  } else if (length == 5U) {
    if ((detail::load_u32_le(source) != detail::load_u32_le(expected)) |
        (source[4] != expected[4])) {
      return false;
    }
  } else {
    for (std::size_t i = 0; i < length; ++i) {
      if (source[i] != expected[i]) {
        return false;
      }
    }
  }
  pos += length;
  return true;
}

inline bool cursor::scan_string(std::string& out, engine::error& err) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  const std::size_t begin = pos;
  if (begin >= size || data[begin] != '"') {
    detail::set_error(err, begin <= size ? begin : size, "expected string");
    engine::locate_error(input, err);
    return false;
  }

  const std::size_t original_out_size = out.size();
  const auto fail = [this, &out, original_out_size, &err](
                        std::size_t offset, const char* message) {
    return detail::fail_string(out, original_out_size, input, err, offset,
                               message);
  };

  // Unescaped bytes (plain ASCII and validated UTF-8) are copied verbatim.
  // Delay the append until the closing quote or the next escape so strings
  // that mix ASCII and UTF-8 still produce a single copy per segment.
  std::size_t segment_start = begin + 1;
  std::size_t index = segment_start;
  while (true) {
    index = detail::scan_plain_run(input, index);

    if (index >= size) {
      return fail(size, "unterminated string");
    }

    const unsigned char byte = static_cast<unsigned char>(data[index]);
    if (byte == 0x22U) {
      if (index > segment_start) {
        out.append(data + segment_start, index - segment_start);
      }
      pos = index + 1;
      return true;
    }

    if (byte == 0x5CU) {
      if (index > segment_start) {
        out.append(data + segment_start, index - segment_start);
      }
      const std::size_t escape_start = index;
      ++index;
      if (index >= size) {
        return fail(size, "unterminated string");
      }
      const unsigned char escaped = static_cast<unsigned char>(data[index]);
      ++index;
      const unsigned char decoded_byte = detail::escape_table[escaped];
      if (decoded_byte == 0xFFU) {  // 'u'
        std::uint32_t code_point = 0;
        std::size_t bad_offset = 0;
        if (!detail::parse_hex4(input, index, code_point, bad_offset)) {
          return fail(bad_offset, "invalid unicode escape");
        }
        if (code_point >= 0xD800U && code_point <= 0xDBFFU) {
          if (size - index < 2 || data[index] != '\\' ||
              data[index + 1] != 'u') {
            return fail(escape_start, "unpaired high surrogate");
          }
          index += 2;
          std::uint32_t low = 0;
          if (!detail::parse_hex4(input, index, low, bad_offset)) {
            return fail(bad_offset, "invalid unicode escape");
          }
          if (low < 0xDC00U || low > 0xDFFFU) {
            return fail(escape_start, "unpaired high surrogate");
          }
          code_point =
              0x10000U + ((code_point - 0xD800U) << 10) + (low - 0xDC00U);
        } else if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
          return fail(escape_start, "unpaired low surrogate");
        }
        detail::append_utf8(out, code_point);
      } else if (decoded_byte != 0U) {
        out.push_back(static_cast<char>(decoded_byte));
      } else {
        return fail(index - 1, "invalid escape sequence");
      }
      segment_start = index;
      continue;
    }

    if (byte < 0x20U) {
      return fail(index, "control character in string");
    }

    if (!validate_utf8 && byte >= 0x80U) {
      do {
        ++index;
      } while (index < size &&
               static_cast<unsigned char>(data[index]) >= 0x80U);
      continue;
    }

    // byte >= 0x80: validate a contiguous run of UTF-8 sequences. The bytes
    // stay in the pending unescaped segment and are copied when the segment
    // ends.
    while (index < size &&
           static_cast<unsigned char>(data[index]) >= 0x80U) {
      const unsigned char lead = static_cast<unsigned char>(data[index]);
      const std::uint32_t info = detail::utf8_table[lead];
      const std::size_t length = static_cast<std::size_t>(info >> 16U);
      if (length == 0U) {
        return fail(index, "invalid UTF-8");
      }
      if (length > size - index) {
        return fail(size, "unterminated string");
      }
      const unsigned char second =
          static_cast<unsigned char>(data[index + 1]);
      const unsigned second_min = (info >> 8U) & 0xFFU;
      const unsigned second_max = info & 0xFFU;
      if (static_cast<unsigned>(second - second_min) >
          second_max - second_min) {
        return fail(index + 1, "invalid UTF-8");
      }
      if (length > 2U) {
        const unsigned char third =
            static_cast<unsigned char>(data[index + 2]);
        if ((third & 0xC0U) != 0x80U) {
          return fail(index + 2, "invalid UTF-8");
        }
        if (length > 3U) {
          const unsigned char fourth =
              static_cast<unsigned char>(data[index + 3]);
          if ((fourth & 0xC0U) != 0x80U) {
            return fail(index + 3, "invalid UTF-8");
          }
        }
      }
      index += length;
    }
  }
}

inline bool cursor::scan_number(std::string_view& raw, engine::error& err) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  const std::size_t start = pos < size ? pos : size;
  std::size_t index = start;

  if (index < size && data[index] == '-') {
    ++index;
  }

  if (index >= size) {
    return detail::fail_token(input, err, index, "invalid number");
  }

  const unsigned char first = static_cast<unsigned char>(data[index]);
  if (first == 0x30U) {  // '0'
    ++index;
    if (index < size &&
        detail::is_digit(static_cast<unsigned char>(data[index]))) {
      return detail::fail_token(input, err, index, "leading zero in number");
    }
  } else if (detail::is_digit(first)) {
    index = detail::scan_digit_run_fast(input, index + 1);
  } else {
    return detail::fail_token(input, err, index, "invalid number");
  }

  if (index < size && data[index] == '.') {
    ++index;
    const std::size_t fraction_start = index;
    index = detail::scan_digit_run_fast(input, index);
    if (index == fraction_start) {
      return detail::fail_token(input, err, index,
                                "expected digit in fraction");
    }
  }

  if (index < size && (data[index] == 'e' || data[index] == 'E')) {
    ++index;
    if (index < size && (data[index] == '+' || data[index] == '-')) {
      ++index;
    }
    const std::size_t exponent_start = index;
    index = detail::scan_digit_run_fast(input, index);
    if (index == exponent_start) {
      return detail::fail_token(input, err, index,
                                "expected digit in exponent");
    }
  }

  raw = input.substr(start, index - start);
  pos = index;
  return true;
}

}  // namespace reflect::json::lexer
