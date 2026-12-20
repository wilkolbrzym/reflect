module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

export module reflect.json.lexer;

import reflect.engine;

namespace reflect::json::lexer::detail {

inline constexpr std::uint64_t swar_high_bits = 0x8080808080808080ULL;
inline constexpr std::uint64_t swar_low_bits = 0x0101010101010101ULL;
inline constexpr std::uint64_t swar_space_bytes = 0x2020202020202020ULL;
inline constexpr std::uint64_t swar_quote_bytes = 0x2222222222222222ULL;
inline constexpr std::uint64_t swar_backslash_bytes = 0x5C5C5C5C5C5C5C5CULL;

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

inline constexpr std::array<std::uint8_t, 256> make_digit_table() {
  std::array<std::uint8_t, 256> table{};
  table.fill(0xFFU);
  for (std::uint32_t digit = 0; digit < 10; ++digit) {
    table[static_cast<std::size_t>('0' + digit)] =
        static_cast<std::uint8_t>(digit);
  }
  return table;
}

inline constexpr std::array<std::uint8_t, 256> digit_table =
    make_digit_table();

struct utf8_info {
  std::uint8_t length;
  std::uint8_t second_min;
  std::uint8_t second_max;
};

inline constexpr std::array<utf8_info, 256> make_utf8_table() {
  std::array<utf8_info, 256> table{};
  for (std::size_t byte = 0xC2; byte <= 0xDF; ++byte) {
    table[byte] = utf8_info{2, 0x80, 0xBF};
  }
  table[0xE0] = utf8_info{3, 0xA0, 0xBF};
  for (std::size_t byte = 0xE1; byte <= 0xEC; ++byte) {
    table[byte] = utf8_info{3, 0x80, 0xBF};
  }
  table[0xED] = utf8_info{3, 0x80, 0x9F};
  for (std::size_t byte = 0xEE; byte <= 0xEF; ++byte) {
    table[byte] = utf8_info{3, 0x80, 0xBF};
  }
  table[0xF0] = utf8_info{4, 0x90, 0xBF};
  for (std::size_t byte = 0xF1; byte <= 0xF3; ++byte) {
    table[byte] = utf8_info{4, 0x80, 0xBF};
  }
  table[0xF4] = utf8_info{4, 0x80, 0x8F};
  return table;
}

inline constexpr std::array<utf8_info, 256> utf8_table = make_utf8_table();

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
  return digit_table[value] != 0xFFU;
}

inline void set_error(engine::error& err, std::size_t offset,
                      const char* message) {
  err.offset = offset;
  err.message = message;
}

// Returns true if the 8-byte word contains a byte that is not a plain ASCII
// string byte: a byte in [0x20, 0x7F] other than '"' and '\'. Carries from one
// lane into the next may add extra set bits only when the word really does
// contain such a byte, so the caller can safely fall back to a scalar scan.
inline bool has_non_plain_byte(std::uint64_t word) noexcept {
  const std::uint64_t high = word & swar_high_bits;
  const std::uint64_t control =
      (word - swar_space_bytes) & ~word & swar_high_bits;

  const std::uint64_t quoted = word ^ swar_quote_bytes;
  const std::uint64_t quote =
      (quoted - swar_low_bits) & ~quoted & swar_high_bits;

  const std::uint64_t slashed = word ^ swar_backslash_bytes;
  const std::uint64_t backslash =
      (slashed - swar_low_bits) & ~slashed & swar_high_bits;

  return (high | control | quote | backslash) != 0;
}

// Returns the index of the first byte that is not a plain ASCII string byte.
// Processes 16 bytes per iteration, then 8, then a scalar tail.
inline std::size_t scan_plain_run(std::string_view text,
                                  std::size_t index) noexcept {
  const std::size_t size = text.size();
  const char* const data = text.data();

  // Scan the first few bytes scalar-wise. Short ASCII runs and runs that are
  // immediately followed by non-ASCII or escapes are common in mixed text and
  // do not amortize the SWAR setup.
  const std::size_t scalar_limit =
      size - index < 8 ? size : index + 8;
  while (index < scalar_limit &&
         plain_table[static_cast<unsigned char>(data[index])] != 0U) {
    ++index;
  }
  if (index < scalar_limit) {
    return index;
  }

  while (size - index >= 16) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::memcpy(&first, data + index, sizeof(first));
    std::memcpy(&second, data + index + 8, sizeof(second));
    if (has_non_plain_byte(first) || has_non_plain_byte(second)) {
      break;
    }
    index += 16;
  }

  while (size - index >= 8) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + index, sizeof(word));
    if (has_non_plain_byte(word)) {
      break;
    }
    index += 8;
  }

  while (index < size &&
         plain_table[static_cast<unsigned char>(data[index])] != 0U) {
    ++index;
  }
  return index;
}

// Parses exactly four hexadecimal digits at index. On failure sets bad_offset
// to the first missing or non-hex position and returns false.
inline bool parse_hex4(std::string_view text, std::size_t& index,
                       std::uint32_t& value, std::size_t& bad_offset) noexcept {
  const std::size_t size = text.size();
  const char* const data = text.data();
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

inline void append_utf8(std::string& out, std::uint32_t code_point) {
  if (code_point <= 0x7FU) {
    out.push_back(static_cast<char>(code_point));
  } else if (code_point <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (code_point >> 6)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else if (code_point <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (code_point >> 12)));
    out.push_back(
        static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (code_point >> 18)));
    out.push_back(
        static_cast<char>(0x80U | ((code_point >> 12) & 0x3FU)));
    out.push_back(
        static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  }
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

void cursor::skip_whitespace() noexcept {
  const std::size_t size = input.size();
  const char* const data = input.data();
  std::size_t index = pos;
  while (index < size &&
         detail::whitespace_table[static_cast<unsigned char>(data[index])] !=
             0U) {
    ++index;
  }
  pos = index;
}

bool cursor::consume_literal(std::string_view literal) noexcept {
  const std::size_t size = input.size();
  if (pos > size || size - pos < literal.size()) {
    return false;
  }
  if (literal.empty()) {
    return true;
  }
  if (input.compare(pos, literal.size(), literal) != 0) {
    return false;
  }
  pos += literal.size();
  return true;
}

bool cursor::scan_string(std::string& out, engine::error& err) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  const std::size_t begin = pos;
  if (begin >= size || data[begin] != '"') {
    detail::set_error(err, begin <= size ? begin : size, "expected string");
    return false;
  }

  const std::size_t original_out_size = out.size();
  const auto fail = [&out, original_out_size, &err](std::size_t offset,
                                                    const char* message) {
    out.resize(original_out_size);
    detail::set_error(err, offset, message);
    return false;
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
      switch (escaped) {
        case 0x22U:  // '"'
          out.push_back('"');
          break;
        case 0x5CU:  // '\\'
          out.push_back('\\');
          break;
        case 0x2FU:  // '/'
          out.push_back('/');
          break;
        case 0x62U:  // 'b'
          out.push_back('\b');
          break;
        case 0x66U:  // 'f'
          out.push_back('\f');
          break;
        case 0x6EU:  // 'n'
          out.push_back('\n');
          break;
        case 0x72U:  // 'r'
          out.push_back('\r');
          break;
        case 0x74U:  // 't'
          out.push_back('\t');
          break;
        case 0x75U: {  // 'u'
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
          break;
        }
        default:
          return fail(index - 1, "invalid escape sequence");
      }
      segment_start = index;
      continue;
    }

    if (byte < 0x20U) {
      return fail(index, "control character in string");
    }

    // byte >= 0x80: validate a contiguous run of UTF-8 sequences. The bytes
    // stay in the pending unescaped segment and are copied when the segment
    // ends.
    while (index < size &&
           static_cast<unsigned char>(data[index]) >= 0x80U) {
      const unsigned char lead = static_cast<unsigned char>(data[index]);
      const detail::utf8_info info = detail::utf8_table[lead];
      if (info.length == 0U) {
        return fail(index, "invalid UTF-8");
      }
      const std::size_t length = info.length;
      if (length > size - index) {
        return fail(size, "unterminated string");
      }
      const unsigned char second =
          static_cast<unsigned char>(data[index + 1]);
      if (static_cast<unsigned>(second - info.second_min) >
          static_cast<unsigned>(info.second_max - info.second_min)) {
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

bool cursor::scan_number(std::string_view& raw, engine::error& err) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  const std::size_t start = pos < size ? pos : size;
  std::size_t index = start;

  if (index < size && data[index] == '-') {
    ++index;
  }

  if (index >= size) {
    detail::set_error(err, index, "invalid number");
    return false;
  }

  const unsigned char first = static_cast<unsigned char>(data[index]);
  if (first == 0x30U) {  // '0'
    ++index;
    if (index < size &&
        detail::is_digit(static_cast<unsigned char>(data[index]))) {
      detail::set_error(err, index, "leading zero in number");
      return false;
    }
  } else if (detail::is_digit(first)) {
    ++index;
    while (index < size &&
           detail::is_digit(static_cast<unsigned char>(data[index]))) {
      ++index;
    }
  } else {
    detail::set_error(err, index, "invalid number");
    return false;
  }

  if (index < size && data[index] == '.') {
    ++index;
    const std::size_t fraction_start = index;
    while (index < size &&
           detail::is_digit(static_cast<unsigned char>(data[index]))) {
      ++index;
    }
    if (index == fraction_start) {
      detail::set_error(err, index, "expected digit in fraction");
      return false;
    }
  }

  if (index < size && (data[index] == 'e' || data[index] == 'E')) {
    ++index;
    if (index < size && (data[index] == '+' || data[index] == '-')) {
      ++index;
    }
    const std::size_t exponent_start = index;
    while (index < size &&
           detail::is_digit(static_cast<unsigned char>(data[index]))) {
      ++index;
    }
    if (index == exponent_start) {
      detail::set_error(err, index, "expected digit in exponent");
      return false;
    }
  }

  raw = input.substr(start, index - start);
  pos = index;
  return true;
}

}  // namespace reflect::json::lexer
