module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

export module reflect.json.scanner;

import reflect.engine;
import reflect.engine.format;
import reflect.simd;

export namespace reflect::json::scanner {

inline constexpr std::size_t max_depth = 512;

enum class token_kind : std::uint8_t {
  null_value,
  false_value,
  true_value,
  number,
  string,
  string_escaped,
  array,
  object,
};

// Compact preorder tape entry.
//   scalar/string: begin..end is the full lexeme (strings include quotes).
//   container: begin..end spans the matching brackets; subtree_end is one past
//   the last token of the subtree; count is the number of elements (array) or
//   members (object).
struct token {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t subtree_end = 0;
  std::uint32_t count = 0;
  token_kind kind = token_kind::null_value;

  bool is_container() const noexcept {
    return kind == token_kind::array || kind == token_kind::object;
  }

  bool is_string() const noexcept {
    return kind == token_kind::string || kind == token_kind::string_escaped;
  }
};

class structural_index {
 public:
  structural_index() = default;
  structural_index(const structural_index&) = delete;
  structural_index& operator=(const structural_index&) = delete;
  structural_index(structural_index&&) noexcept = default;
  structural_index& operator=(structural_index&&) noexcept = default;

  // Parse and validate a complete JSON document. Never reads past input.size()
  // and requires no padding.
  static engine::result<structural_index> build(
      std::string_view input,
      const engine::format::parse_options& options = {});

  const std::vector<token>& tokens() const noexcept { return tokens_; }
  const token& at(std::size_t index) const noexcept { return tokens_[index]; }
  std::size_t size() const noexcept { return tokens_.size(); }
  bool empty() const noexcept { return tokens_.empty(); }

 private:
  std::vector<token> tokens_;
};

namespace detail {

inline bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

inline int hex_value(unsigned char c) noexcept {
  if (c >= '0' && c <= '9') {
    return static_cast<int>(c - '0');
  }
  if (c >= 'a' && c <= 'f') {
    return static_cast<int>(c - 'a' + 10U);
  }
  if (c >= 'A' && c <= 'F') {
    return static_cast<int>(c - 'A' + 10U);
  }
  return -1;
}

// Strict UTF-8 decoder. Returns false on overlong, surrogate, truncated, or
// out-of-range sequences.
inline bool decode_utf8(std::string_view text, std::size_t pos,
                        std::uint32_t& codepoint, std::size_t& length) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return false;
  }
  const unsigned char b0 = static_cast<unsigned char>(text[pos]);
  if (b0 < 0x80U) {
    codepoint = b0;
    length = 1;
    return true;
  }
  auto continuation = [&](std::size_t offset, unsigned char low,
                          unsigned char high) noexcept -> bool {
    if (pos + offset >= size) {
      return false;
    }
    const unsigned char b = static_cast<unsigned char>(text[pos + offset]);
    return b >= low && b <= high;
  };
  if (b0 >= 0xC2U && b0 <= 0xDFU) {
    if (!continuation(1, 0x80U, 0xBFU)) {
      return false;
    }
    codepoint = (static_cast<std::uint32_t>(b0 & 0x1FU) << 6) |
                static_cast<std::uint32_t>(
                    static_cast<unsigned char>(text[pos + 1]) & 0x3FU);
    length = 2;
    return true;
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU) {
    unsigned char low = 0x80U;
    unsigned char high = 0xBFU;
    if (b0 == 0xE0U) {
      low = 0xA0U;
    } else if (b0 == 0xEDU) {
      high = 0x9FU;
    }
    if (!continuation(1, low, high) || !continuation(2, 0x80U, 0xBFU)) {
      return false;
    }
    codepoint = (static_cast<std::uint32_t>(b0 & 0x0FU) << 12) |
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(text[pos + 1]) & 0x3FU)
                 << 6) |
                static_cast<std::uint32_t>(
                    static_cast<unsigned char>(text[pos + 2]) & 0x3FU);
    length = 3;
    return true;
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U) {
    unsigned char low = 0x80U;
    unsigned char high = 0xBFU;
    if (b0 == 0xF0U) {
      low = 0x90U;
    } else if (b0 == 0xF4U) {
      high = 0x8FU;
    }
    if (!continuation(1, low, high) || !continuation(2, 0x80U, 0xBFU) ||
        !continuation(3, 0x80U, 0xBFU)) {
      return false;
    }
    codepoint = (static_cast<std::uint32_t>(b0 & 0x07U) << 18) |
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(text[pos + 1]) & 0x3FU)
                 << 12) |
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(text[pos + 2]) & 0x3FU)
                 << 6) |
                static_cast<std::uint32_t>(
                    static_cast<unsigned char>(text[pos + 3]) & 0x3FU);
    length = 4;
    return true;
  }
  return false;
}

inline void append_utf8(std::string& out, std::uint32_t codepoint) {
  if (codepoint <= 0x7FU) {
    out.push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (codepoint >> 6)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else if (codepoint <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (codepoint >> 12)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (codepoint >> 18)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 12) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  }
}

inline bool append_hex_escape(std::string_view body, std::size_t& i,
                              std::size_t base, std::uint32_t& unit,
                              engine::error& error, const char* message) {
  if (i + 4 > body.size()) {
    error.offset = base + i;
    error.message = message;
    return false;
  }
  std::uint32_t value = 0;
  for (std::size_t k = 0; k < 4; ++k) {
    const int digit = hex_value(static_cast<unsigned char>(body[i + k]));
    if (digit < 0) {
      error.offset = base + i + k;
      error.message = "invalid hex digit in \\u escape";
      return false;
    }
    value = (value << 4) | static_cast<std::uint32_t>(digit);
  }
  unit = value;
  i += 4;
  return true;
}

inline bool decode_string_impl(std::string_view body, std::size_t base,
                               std::string* out, engine::error& error,
                               bool validate_utf8 = true) {
  const std::size_t size = body.size();
  std::size_t i = 0;
  while (i < size) {
    const unsigned char c = static_cast<unsigned char>(body[i]);
    if (c == '\\') {
      const std::size_t escape_offset = base + i;
      if (i + 1 >= size) {
        error.offset = escape_offset;
        error.message = "unterminated escape sequence";
        return false;
      }
      const char escaped = body[i + 1];
      i += 2;
      switch (escaped) {
        case '"':
          if (out != nullptr) {
            out->push_back('"');
          }
          continue;
        case '\\':
          if (out != nullptr) {
            out->push_back('\\');
          }
          continue;
        case '/':
          if (out != nullptr) {
            out->push_back('/');
          }
          continue;
        case 'b':
          if (out != nullptr) {
            out->push_back('\b');
          }
          continue;
        case 'f':
          if (out != nullptr) {
            out->push_back('\f');
          }
          continue;
        case 'n':
          if (out != nullptr) {
            out->push_back('\n');
          }
          continue;
        case 'r':
          if (out != nullptr) {
            out->push_back('\r');
          }
          continue;
        case 't':
          if (out != nullptr) {
            out->push_back('\t');
          }
          continue;
        case 'u': {
          std::uint32_t first = 0;
          if (!append_hex_escape(body, i, base, first, error,
                                 "incomplete \\u escape")) {
            return false;
          }
          std::uint32_t codepoint = first;
          if (first >= 0xD800U && first <= 0xDBFFU) {
            if (i + 6 > size || body[i] != '\\' || body[i + 1] != 'u') {
              error.offset = escape_offset;
              error.message = "missing low surrogate in \\u escape";
              return false;
            }
            i += 2;
            std::uint32_t second = 0;
            if (!append_hex_escape(body, i, base, second, error,
                                   "incomplete \\u escape")) {
              return false;
            }
            if (second < 0xDC00U || second > 0xDFFFU) {
              error.offset = escape_offset;
              error.message = "invalid low surrogate in \\u escape";
              return false;
            }
            codepoint = 0x10000U + ((first - 0xD800U) << 10) +
                        (second - 0xDC00U);
          } else if (first >= 0xDC00U && first <= 0xDFFFU) {
            error.offset = escape_offset;
            error.message = "unexpected low surrogate in \\u escape";
            return false;
          }
          if (out != nullptr) {
            append_utf8(*out, codepoint);
          }
          continue;
        }
        default:
          error.offset = escape_offset;
          error.message = "invalid escape sequence";
          return false;
      }
    }
    if (c < 0x20U) {
      error.offset = base + i;
      error.message = "invalid control character in string";
      return false;
    }
    if (c < 0x80U) {
      if (out != nullptr) {
        out->push_back(static_cast<char>(c));
      }
      ++i;
      continue;
    }
    if (!validate_utf8) {
      if (out != nullptr) {
        out->push_back(static_cast<char>(c));
      }
      ++i;
      continue;
    }
    std::uint32_t codepoint = 0;
    std::size_t length = 0;
    if (!decode_utf8(body, i, codepoint, length)) {
      error.offset = base + i;
      error.message = "invalid UTF-8 sequence";
      return false;
    }
    if (out != nullptr) {
      out->append(body.data() + i, length);
    }
    i += length;
  }
  return true;
}

enum class raw_kind : std::uint8_t {
  lbrace,
  rbrace,
  lbracket,
  rbracket,
  comma,
  colon,
  string_unescaped,
  string_utf8,
  string_escaped,
  scalar,
};

struct raw_token {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  raw_kind kind = raw_kind::scalar;
};

inline std::uint64_t valid_mask(std::size_t length) noexcept {
  if (length >= 64) {
    return ~std::uint64_t{0};
  }
  if (length == 0) {
    return 0;
  }
  return (std::uint64_t{1} << length) - 1;
}

struct structural_lookup {
  std::uint8_t values[256];

  constexpr structural_lookup() noexcept : values{} {
    for (std::uint8_t& value : values) {
      value = 0xFFU;
    }
    values[static_cast<unsigned char>('{')] =
        static_cast<std::uint8_t>(raw_kind::lbrace);
    values[static_cast<unsigned char>('}')] =
        static_cast<std::uint8_t>(raw_kind::rbrace);
    values[static_cast<unsigned char>('[')] =
        static_cast<std::uint8_t>(raw_kind::lbracket);
    values[static_cast<unsigned char>(']')] =
        static_cast<std::uint8_t>(raw_kind::rbracket);
    values[static_cast<unsigned char>(',')] =
        static_cast<std::uint8_t>(raw_kind::comma);
    values[static_cast<unsigned char>(':')] =
        static_cast<std::uint8_t>(raw_kind::colon);
  }
};

inline constexpr structural_lookup kStructuralLookup{};

inline bool tokenize(std::string_view input, std::vector<raw_token>& out,
                     engine::error& error) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  out.clear();
  out.reserve(size / 2 + 32);

  bool in_string = false;
  bool string_escaped = false;
  bool string_non_ascii = false;
  bool carry_odd = false;
  bool in_scalar = false;
  std::uint32_t string_begin = 0;
  std::uint32_t scalar_begin = 0;
  std::size_t pos = 0;

  const auto current_string_kind = [&]() noexcept -> raw_kind {
    if (string_escaped) {
      return raw_kind::string_escaped;
    }
    if (string_non_ascii) {
      return raw_kind::string_utf8;
    }
    return raw_kind::string_unescaped;
  };

  while (pos < size) {
    const std::size_t block_len = (size - pos) < 64 ? (size - pos) : 64;
    const simd::block_masks masks =
        block_len == 64 ? simd::classify_block(data + pos)
                        : simd::classify_tail(data + pos, block_len);
    const std::uint64_t ws = masks.whitespace;
    const std::uint64_t structural = masks.structural;
    const std::uint64_t quote = masks.quote;
    const std::uint64_t backslash = masks.backslash;
    const std::uint64_t control = masks.control;
    const std::uint64_t non_ascii = masks.non_ascii;
    const std::uint64_t string_special = backslash | control | non_ascii;
    // Backslash is an ordinary scalar byte outside strings; including it
    // here would split a scalar into an empty token at the backslash and
    // loop forever.
    const std::uint64_t delimiters =
        ws | structural | quote | control | non_ascii;
    const std::uint64_t valid = valid_mask(block_len);
    std::size_t i = 0;

    if (in_scalar) {
      if (delimiters == 0) {
        pos += block_len;
        continue;
      }
      const std::size_t stop =
          static_cast<std::size_t>(std::countr_zero(delimiters));
      out.push_back(raw_token{scalar_begin,
                                 static_cast<std::uint32_t>(pos + stop),
                                 raw_kind::scalar});
      in_scalar = false;
      i = stop;
    }

    while (i < block_len) {
      if (in_string) {
        if (i == 0 && carry_odd) {
          const unsigned char first = static_cast<unsigned char>(data[pos]);
          if (first == '\\') {
            const std::uint64_t inverted = ~backslash;
            std::size_t run = inverted == 0
                                  ? 64
                                  : static_cast<std::size_t>(
                                        std::countr_zero(inverted));
            if (run > block_len) {
              run = block_len;
            }
            const bool odd = ((1U + static_cast<unsigned int>(run)) & 1U) != 0;
            string_escaped = true;
            if (run >= block_len) {
              carry_odd = odd;
              i = block_len;
              break;
            }
            const unsigned char next =
                static_cast<unsigned char>(data[pos + run]);
            if (next == '"') {
              if (odd) {
                carry_odd = false;
                i = run + 1;
                continue;
              }
              out.push_back(raw_token{
                  string_begin,
                  static_cast<std::uint32_t>(pos + run + 1),
                  current_string_kind()});
              in_string = false;
              carry_odd = false;
              i = run + 1;
              continue;
            }
            if (next < 0x20U) {
              error.offset = pos + run;
              error.message = "invalid control character in string";
              return false;
            }
            carry_odd = false;
            i = run + 1;
            continue;
          }
          if (first == '"') {
            carry_odd = false;
            i = 1;
            continue;
          }
          if (first < 0x20U) {
            error.offset = pos;
            error.message = "invalid control character in string";
            return false;
          }
          if (first >= 0x80U) {
            string_non_ascii = true;
          }
          carry_odd = false;
          i = 1;
          continue;
        }

        const std::uint64_t events =
            (quote | string_special) & (~std::uint64_t{0} << i);
        if (events == 0) {
          i = block_len;
          break;
        }
        const std::size_t bit =
            static_cast<std::size_t>(std::countr_zero(events));
        const std::uint64_t bit_mask = std::uint64_t{1} << bit;
        if ((quote & bit_mask) != 0) {
          out.push_back(raw_token{
              string_begin, static_cast<std::uint32_t>(pos + bit + 1),
              current_string_kind()});
          in_string = false;
          carry_odd = false;
          i = bit + 1;
          continue;
        }
        if ((control & bit_mask) != 0) {
          error.offset = pos + bit;
          error.message = "invalid control character in string";
          return false;
        }
        if ((non_ascii & bit_mask) != 0) {
          string_non_ascii = true;
          i = bit + 1;
          continue;
        }
        string_escaped = true;
        const std::uint64_t shifted = backslash >> bit;
        const std::uint64_t inverted = ~shifted;
        std::size_t run = inverted == 0
                              ? 64
                              : static_cast<std::size_t>(
                                    std::countr_zero(inverted));
        if (run > block_len - bit) {
          run = block_len - bit;
        }
        if (bit + run >= block_len) {
          carry_odd = (run & 1U) != 0;
          i = block_len;
          break;
        }
        const std::size_t next_pos = bit + run;
        const unsigned char next =
            static_cast<unsigned char>(data[pos + next_pos]);
        if (next == '"') {
          if ((run & 1U) != 0) {
            i = next_pos + 1;
            continue;
          }
          out.push_back(raw_token{
              string_begin,
              static_cast<std::uint32_t>(pos + next_pos + 1),
              current_string_kind()});
          in_string = false;
          carry_odd = false;
          i = next_pos + 1;
          continue;
        }
        if (next < 0x20U) {
          error.offset = pos + next_pos;
          error.message = "invalid control character in string";
          return false;
        }
        i = next_pos + 1;
        continue;
      }

      const std::uint64_t candidates =
          (~ws) & valid & (~std::uint64_t{0} << i);
      if (candidates == 0) {
        i = block_len;
        break;
      }
      const std::size_t bit =
          static_cast<std::size_t>(std::countr_zero(candidates));
      const std::uint64_t bit_mask = std::uint64_t{1} << bit;
      if ((quote & bit_mask) != 0) {
        string_begin = static_cast<std::uint32_t>(pos + bit);
        string_escaped = false;
        string_non_ascii = false;
        in_string = true;
        carry_odd = false;
        i = bit + 1;
        continue;
      }
      if ((structural & bit_mask) != 0) {
        const std::uint8_t kind =
            kStructuralLookup.values[static_cast<unsigned char>(
                data[pos + bit])];
        if (kind == 0xFFU) {
          error.offset = pos + bit;
          error.message = "unexpected structural character";
          return false;
        }
        out.push_back(raw_token{
            static_cast<std::uint32_t>(pos + bit),
            static_cast<std::uint32_t>(pos + bit + 1),
            static_cast<raw_kind>(kind)});
        i = bit + 1;
        continue;
      }
      if ((control & bit_mask) != 0) {
        error.offset = pos + bit;
        error.message = "invalid control character";
        return false;
      }
      if ((non_ascii & bit_mask) != 0) {
        error.offset = pos + bit;
        error.message = "unexpected non-ASCII byte outside string";
        return false;
      }
      const std::uint64_t after = delimiters & ~(bit_mask - 1);
      if (after == 0) {
        in_scalar = true;
        scalar_begin = static_cast<std::uint32_t>(pos + bit);
        i = block_len;
        break;
      }
      const std::size_t stop =
          static_cast<std::size_t>(std::countr_zero(after));
      out.push_back(raw_token{static_cast<std::uint32_t>(pos + bit),
                                 static_cast<std::uint32_t>(pos + stop),
                                 raw_kind::scalar});
      i = stop;
    }
    pos += block_len;
  }

  if (in_string) {
    error.offset = string_begin;
    error.message = "unterminated string";
    return false;
  }
  if (in_scalar) {
    out.push_back(raw_token{scalar_begin,
                               static_cast<std::uint32_t>(size),
                               raw_kind::scalar});
  }
  return true;
}

inline bool validate_number(std::string_view text, std::size_t base,
                            engine::error& error) {
  const std::size_t size = text.size();
  std::size_t i = 0;
  if (i < size && text[i] == '-') {
    ++i;
  }
  if (i >= size) {
    error.offset = base + i;
    error.message = "invalid number";
    return false;
  }
  if (text[i] == '0') {
    ++i;
    if (i < size && is_digit(text[i])) {
      error.offset = base + i;
      error.message = "invalid number: leading zero";
      return false;
    }
  } else if (text[i] >= '1' && text[i] <= '9') {
    ++i;
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  } else {
    error.offset = base + i;
    error.message = "invalid number";
    return false;
  }
  if (i < size && text[i] == '.') {
    ++i;
    if (i >= size || !is_digit(text[i])) {
      error.offset = base + i;
      error.message = "invalid number: expected fraction digit";
      return false;
    }
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  }
  if (i < size && (text[i] == 'e' || text[i] == 'E')) {
    ++i;
    if (i < size && (text[i] == '+' || text[i] == '-')) {
      ++i;
    }
    if (i >= size || !is_digit(text[i])) {
      error.offset = base + i;
      error.message = "invalid number: expected exponent digit";
      return false;
    }
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  }
  if (i != size) {
    error.offset = base + i;
    error.message = "invalid number";
    return false;
  }
  return true;
}

// Scans the longest valid JSON number prefix of text. Used only for a root
// scalar when allow_trailing ignores bytes attached to the value.
inline bool scan_number_prefix(std::string_view text, std::size_t& consumed,
                               std::size_t& error_offset) noexcept {
  const std::size_t size = text.size();
  std::size_t i = 0;
  if (i < size && text[i] == '-') {
    ++i;
  }
  if (i >= size) {
    error_offset = i;
    return false;
  }
  if (text[i] == '0') {
    ++i;
    if (i < size && is_digit(text[i])) {
      error_offset = i;
      return false;
    }
  } else if (text[i] >= '1' && text[i] <= '9') {
    ++i;
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  } else {
    error_offset = i;
    return false;
  }
  if (i < size && text[i] == '.') {
    ++i;
    if (i >= size || !is_digit(text[i])) {
      error_offset = i;
      return false;
    }
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  }
  if (i < size && (text[i] == 'e' || text[i] == 'E')) {
    ++i;
    if (i < size && (text[i] == '+' || text[i] == '-')) {
      ++i;
    }
    if (i >= size || !is_digit(text[i])) {
      error_offset = i;
      return false;
    }
    while (i < size && is_digit(text[i])) {
      ++i;
    }
  }
  if (i == 0) {
    error_offset = 0;
    return false;
  }
  consumed = i;
  return true;
}

inline engine::error_code classify_message(std::string_view message) noexcept {
  if (message.starts_with("invalid hex digit") ||
      message.starts_with("incomplete \\u") ||
      message.starts_with("unterminated escape") ||
      message.starts_with("missing low surrogate") ||
      message.starts_with("invalid low surrogate") ||
      message.starts_with("unexpected low surrogate") ||
      message.starts_with("invalid escape")) {
    return engine::error_code::invalid_escape;
  }
  if (message.starts_with("invalid control character in string") ||
      message.starts_with("unterminated string")) {
    return engine::error_code::invalid_string;
  }
  if (message.starts_with("invalid UTF-8")) {
    return engine::error_code::invalid_utf8;
  }
  if (message.starts_with("invalid number") ||
      message.starts_with("leading zero")) {
    return engine::error_code::invalid_number;
  }
  if (message.starts_with("invalid literal")) {
    return engine::error_code::invalid_literal;
  }
  if (message.starts_with("maximum nesting")) {
    return engine::error_code::max_depth;
  }
  if (message.starts_with("trailing data")) {
    return engine::error_code::trailing_data;
  }
  if (message.starts_with("unexpected end")) {
    return engine::error_code::unexpected_eof;
  }
  if (message.starts_with("duplicate object key")) {
    return engine::error_code::duplicate_key;
  }
  return engine::error_code::syntax;
}

struct tape_builder {
  std::string_view input;
  const std::vector<raw_token>& raw;
  std::vector<token>& tape;
  engine::error& error;
  engine::format::parse_options options;

  bool fail(std::size_t offset, const char* message) {
    error.offset = offset;
    error.message = message;
    return false;
  }

  bool validate_string_token(const raw_token& item) {
    if (item.kind == raw_kind::string_unescaped) {
      return true;
    }
    if (item.kind == raw_kind::string_utf8 && !options.validate_utf8) {
      return true;
    }
    const std::string_view body =
        input.substr(item.begin + 1,
                     static_cast<std::size_t>(item.end - item.begin - 2));
    const std::size_t base = static_cast<std::size_t>(item.begin) + 1;
    if (item.kind == raw_kind::string_utf8) {
      std::size_t i = 0;
      while (i < body.size()) {
        const unsigned char byte = static_cast<unsigned char>(body[i]);
        if (byte < 0x80U) {
          ++i;
          continue;
        }
        std::uint32_t codepoint = 0;
        std::size_t length = 0;
        if (!decode_utf8(body, i, codepoint, length)) {
          error.offset = base + i;
          error.message = "invalid UTF-8 sequence";
          return false;
        }
        i += length;
      }
      return true;
    }
    engine::error local;
    if (!decode_string_impl(body, base, nullptr, local,
                            options.validate_utf8)) {
      error = std::move(local);
      return false;
    }
    return true;
  }

  bool classify_scalar(const raw_token& item, token_kind& kind,
                       std::size_t& consumed, bool allow_prefix) {
    const std::string_view text =
        input.substr(item.begin,
                     static_cast<std::size_t>(item.end - item.begin));
    consumed = text.size();
    if (text.empty()) {
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (text[0] == 't') {
      if (text == "true") {
        kind = token_kind::true_value;
        return true;
      }
      if (allow_prefix && text.size() > 4 && text.substr(0, 4) == "true") {
        kind = token_kind::true_value;
        consumed = 4;
        return true;
      }
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (text[0] == 'f') {
      if (text == "false") {
        kind = token_kind::false_value;
        return true;
      }
      if (allow_prefix && text.size() > 5 && text.substr(0, 5) == "false") {
        kind = token_kind::false_value;
        consumed = 5;
        return true;
      }
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (text[0] == 'n') {
      if (text == "null") {
        kind = token_kind::null_value;
        return true;
      }
      if (allow_prefix && text.size() > 4 && text.substr(0, 4) == "null") {
        kind = token_kind::null_value;
        consumed = 4;
        return true;
      }
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (!is_digit(text[0]) && text[0] != '-' && text[0] != '+' &&
        text[0] != '.') {
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (validate_number(text, item.begin, error)) {
      kind = token_kind::number;
      return true;
    }
    if (allow_prefix) {
      std::size_t prefix_length = 0;
      std::size_t prefix_error = 0;
      if (scan_number_prefix(text, prefix_length, prefix_error) &&
          prefix_length > 0 && prefix_length < text.size()) {
        kind = token_kind::number;
        consumed = prefix_length;
        return true;
      }
    }
    return false;
  }

  bool parse_value(std::size_t& index, std::uint32_t depth) {
    if (index >= raw.size()) {
      return fail(input.size(), "unexpected end of input");
    }
    const raw_token item = raw[index];
    switch (item.kind) {
      case raw_kind::string_unescaped:
      case raw_kind::string_utf8:
      case raw_kind::string_escaped: {
        if (item.kind != raw_kind::string_unescaped &&
            !validate_string_token(item)) {
          return false;
        }
        tape.push_back(token{
            item.begin, item.end, 0, 0,
            item.kind == raw_kind::string_escaped
                ? token_kind::string_escaped
                : token_kind::string});
        ++index;
        return true;
      }
      case raw_kind::scalar: {
        token_kind kind = token_kind::null_value;
        std::size_t consumed = 0;
        if (!classify_scalar(item, kind, consumed,
                             options.allow_trailing && depth == 1)) {
          return false;
        }
        tape.push_back(token{
            item.begin,
            static_cast<std::uint32_t>(item.begin + consumed), 0, 0, kind});
        ++index;
        return true;
      }
      case raw_kind::lbrace:
        return parse_object(index, depth);
      case raw_kind::lbracket:
        return parse_array(index, depth);
      case raw_kind::rbrace:
      case raw_kind::rbracket:
      case raw_kind::comma:
      case raw_kind::colon:
        return fail(item.begin, "unexpected token");
    }
    return fail(item.begin, "unexpected token");
  }

  bool parse_array(std::size_t& index, std::uint32_t depth) {
    const raw_token open = raw[index];
    if (depth > options.max_depth) {
      return fail(open.begin, "maximum nesting depth exceeded");
    }
    const std::uint32_t tape_index = static_cast<std::uint32_t>(tape.size());
    tape.push_back(token{open.begin, open.begin, 0, 0, token_kind::array});
    ++index;
    if (index < raw.size() && raw[index].kind == raw_kind::rbracket) {
      const raw_token close = raw[index];
      ++index;
      tape[tape_index].end = close.begin + 1;
      tape[tape_index].subtree_end = static_cast<std::uint32_t>(tape.size());
      tape[tape_index].count = 0;
      return true;
    }
    std::uint32_t count = 0;
    for (;;) {
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in array");
      }
      if (!parse_value(index, depth + 1)) {
        return false;
      }
      ++count;
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in array");
      }
      const raw_token separator = raw[index];
      if (separator.kind == raw_kind::comma) {
        ++index;
        if (index < raw.size() && raw[index].kind == raw_kind::rbracket) {
          return fail(raw[index].begin, "trailing comma in array");
        }
        continue;
      }
      if (separator.kind == raw_kind::rbracket) {
        ++index;
        tape[tape_index].end = separator.begin + 1;
        tape[tape_index].subtree_end =
            static_cast<std::uint32_t>(tape.size());
        tape[tape_index].count = count;
        return true;
      }
      return fail(separator.begin, "expected ',' or ']' in array");
    }
  }

  bool parse_object(std::size_t& index, std::uint32_t depth) {
    const raw_token open = raw[index];
    if (depth > options.max_depth) {
      return fail(open.begin, "maximum nesting depth exceeded");
    }
    std::unordered_set<std::string> seen_keys;
    if (options.duplicates == engine::format::duplicate_keys::reject) {
      seen_keys.reserve(8);
    }
    const std::uint32_t tape_index = static_cast<std::uint32_t>(tape.size());
    tape.push_back(token{open.begin, open.begin, 0, 0, token_kind::object});
    ++index;
    if (index < raw.size() && raw[index].kind == raw_kind::rbrace) {
      const raw_token close = raw[index];
      ++index;
      tape[tape_index].end = close.begin + 1;
      tape[tape_index].subtree_end = static_cast<std::uint32_t>(tape.size());
      tape[tape_index].count = 0;
      return true;
    }
    std::uint32_t count = 0;
    for (;;) {
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in object");
      }
      const raw_token key = raw[index];
      if (key.kind != raw_kind::string_unescaped &&
          key.kind != raw_kind::string_utf8 &&
          key.kind != raw_kind::string_escaped) {
        return fail(key.begin, "expected object key string");
      }
      if (key.kind != raw_kind::string_unescaped &&
          !validate_string_token(key)) {
        return false;
      }
      if (options.duplicates == engine::format::duplicate_keys::reject) {
        const std::string_view body = input.substr(
            key.begin + 1,
            static_cast<std::size_t>(key.end - key.begin - 2));
        std::string decoded;
        if (key.kind == raw_kind::string_unescaped) {
          decoded.assign(body);
        } else {
          engine::error local;
          static_cast<void>(decode_string_impl(
              body, static_cast<std::size_t>(key.begin) + 1, &decoded, local,
              options.validate_utf8));
        }
        const auto [position, inserted] =
            seen_keys.insert(std::move(decoded));
        static_cast<void>(position);
        if (!inserted) {
          return fail(key.begin, "duplicate object key");
        }
      }
      tape.push_back(token{
          key.begin, key.end, 0, 0,
          key.kind == raw_kind::string_escaped ? token_kind::string_escaped
                                              : token_kind::string});
      ++index;
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in object");
      }
      if (raw[index].kind != raw_kind::colon) {
        return fail(raw[index].begin, "expected ':' after object key");
      }
      ++index;
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in object");
      }
      if (!parse_value(index, depth + 1)) {
        return false;
      }
      ++count;
      if (index >= raw.size()) {
        return fail(input.size(), "unexpected end of input in object");
      }
      const raw_token separator = raw[index];
      if (separator.kind == raw_kind::comma) {
        ++index;
        if (index < raw.size() && raw[index].kind == raw_kind::rbrace) {
          return fail(raw[index].begin, "trailing comma in object");
        }
        continue;
      }
      if (separator.kind == raw_kind::rbrace) {
        ++index;
        tape[tape_index].end = separator.begin + 1;
        tape[tape_index].subtree_end =
            static_cast<std::uint32_t>(tape.size());
        tape[tape_index].count = count;
        return true;
      }
      return fail(separator.begin, "expected ',' or '}' in object");
    }
  }
};


// Fast-path validation/classification helpers. Any false result sends the
// document through the legacy tokenizer/tape builder so diagnostics keep
// their exact offsets, messages, and error precedence.
inline bool validate_number_fast(const char* data,
                                 std::size_t size) noexcept {
  std::size_t i = 0;
  if (data[0] == '-') {
    ++i;
    if (i >= size) {
      return false;
    }
  }
  const unsigned char first = static_cast<unsigned char>(data[i]);
  if (first == static_cast<unsigned char>('0')) {
    ++i;
    if (i < size && is_digit(data[i])) {
      return false;
    }
  } else if (first >= static_cast<unsigned char>('1') &&
             first <= static_cast<unsigned char>('9')) {
    ++i;
    while (i < size && is_digit(data[i])) {
      ++i;
    }
  } else {
    return false;
  }
  if (i < size && data[i] == '.') {
    ++i;
    if (i >= size || !is_digit(data[i])) {
      return false;
    }
    ++i;
    while (i < size && is_digit(data[i])) {
      ++i;
    }
  }
  if (i < size && (data[i] == 'e' || data[i] == 'E')) {
    ++i;
    if (i < size && (data[i] == '+' || data[i] == '-')) {
      ++i;
    }
    if (i >= size || !is_digit(data[i])) {
      return false;
    }
    ++i;
    while (i < size && is_digit(data[i])) {
      ++i;
    }
  }
  return i == size;
}

inline bool validate_string_body_fast(std::string_view body,
                                      bool validate_utf8) noexcept {
  const std::size_t size = body.size();
  const char* const data = body.data();
  std::size_t i = 0;
  while (i < size) {
    const unsigned char c = static_cast<unsigned char>(data[i]);
    if (c == static_cast<unsigned char>('\\')) {
      if (i + 1 >= size) {
        return false;
      }
      const char escaped = data[i + 1];
      i += 2;
      if (escaped == 'u') {
        if (i + 4 > size) {
          return false;
        }
        std::uint32_t value = 0;
        for (std::size_t k = 0; k < 4; ++k) {
          const int digit =
              hex_value(static_cast<unsigned char>(data[i + k]));
          if (digit < 0) {
            return false;
          }
          value = (value << 4) | static_cast<std::uint32_t>(digit);
        }
        i += 4;
        if (value >= 0xD800U && value <= 0xDBFFU) {
          if (i + 6 > size || data[i] != '\\' || data[i + 1] != 'u') {
            return false;
          }
          i += 2;
          std::uint32_t low = 0;
          for (std::size_t k = 0; k < 4; ++k) {
            const int digit =
                hex_value(static_cast<unsigned char>(data[i + k]));
            if (digit < 0) {
              return false;
            }
            low = (low << 4) | static_cast<std::uint32_t>(digit);
          }
          i += 4;
          if (low < 0xDC00U || low > 0xDFFFU) {
            return false;
          }
        } else if (value >= 0xDC00U && value <= 0xDFFFU) {
          return false;
        }
        continue;
      }
      switch (escaped) {
        case '"':
        case '\\':
        case '/':
        case 'b':
        case 'f':
        case 'n':
        case 'r':
        case 't':
          continue;
        default:
          return false;
      }
    }
    if (c < 0x20U) {
      return false;
    }
    if (c < 0x80U) {
      ++i;
      continue;
    }
    if (!validate_utf8) {
      ++i;
      continue;
    }
    std::uint32_t codepoint = 0;
    std::size_t length = 0;
    if (!decode_utf8(body, i, codepoint, length)) {
      return false;
    }
    i += length;
  }
  return true;
}

inline bool classify_scalar_fast(const char* data, std::size_t size,
                                 token_kind& kind) noexcept {
  if (size == 0) {
    return false;
  }
  const char first = data[0];
  if ((first >= '0' && first <= '9') || first == '-') {
    if (!validate_number_fast(data, size)) {
      return false;
    }
    kind = token_kind::number;
    return true;
  }
  if (first == 't') {
    if (size == 4 && data[1] == 'r' && data[2] == 'u' && data[3] == 'e') {
      kind = token_kind::true_value;
      return true;
    }
    return false;
  }
  if (first == 'f') {
    if (size == 5 && data[1] == 'a' && data[2] == 'l' && data[3] == 's' &&
        data[4] == 'e') {
      kind = token_kind::false_value;
      return true;
    }
    return false;
  }
  if (first == 'n') {
    if (size == 4 && data[1] == 'u' && data[2] == 'l' && data[3] == 'l') {
      kind = token_kind::null_value;
      return true;
    }
    return false;
  }
  return false;
}

struct fast_frame {
  std::uint32_t tape_index = 0;
  std::uint32_t count = 0;
  std::uint8_t type = 0;   // 0 root, 1 array, 2 object
  std::uint8_t state = 0;
};

// Single-pass fused scanner: builds the preorder token tape directly from
// SIMD block masks while validating strings, numbers, literals, grammar, and
// depth. It never synthesizes diagnostics; on any failure the caller falls
// back to the legacy path to reproduce exact error details.
class fast_scanner {
 public:
  fast_scanner(std::string_view input,
               const engine::format::parse_options& options,
               std::vector<token>& tape) noexcept
      : data_(input.data()),
        size_(input.size()),
        validate_utf8_(options.validate_utf8),
        max_depth_(options.max_depth),
        tape_(tape) {
    frames_[0] = fast_frame{};
  }

  bool run() {
    constexpr std::size_t kBatchBlocks = 32;
    simd::block_masks batch[kBatchBlocks];
    std::size_t pos = 0;
    while (size_ - pos >= 64) {
      const std::size_t blocks = (size_ - pos) / 64;
      const std::size_t count =
          blocks < kBatchBlocks ? blocks : kBatchBlocks;
      simd::classify_blocks(data_ + pos, count, batch);
      for (std::size_t block = 0; block < count; ++block) {
        if (!process_block<true>(batch[block], pos + block * 64, 64,
                                 ~std::uint64_t{0})) {
          return false;
        }
      }
      pos += count * 64;
    }
    if (pos < size_) {
      const std::size_t tail = size_ - pos;
      const simd::block_masks masks = simd::classify_tail(data_ + pos, tail);
      if (!process_block<false>(masks, pos, tail, valid_mask(tail))) {
        return false;
      }
    }
    if (in_scalar_) {
      if (!emit_scalar(scalar_begin_, static_cast<std::uint32_t>(size_))) {
        return false;
      }
    }
    if (in_string_) {
      return false;
    }
    return depth_ == 1 && frames_[0].state == 1;
  }

 private:
  template <bool Full>
  bool process_block(const simd::block_masks& masks, std::size_t pos,
                     std::size_t block_len, std::uint64_t valid) {
    static_cast<void>(valid);
    const std::size_t limit = Full ? std::size_t{64} : block_len;
    const std::uint64_t ws = masks.whitespace;
    const std::uint64_t structural = masks.structural;
    const std::uint64_t quote = masks.quote;
    const std::uint64_t backslash = masks.backslash;
    const std::uint64_t control = masks.control;
    const std::uint64_t non_ascii = masks.non_ascii;
    const std::uint64_t bad_outside = control | non_ascii;
    const std::uint64_t scalar_delimiters =
        ws | structural | quote | control | non_ascii;
    const std::uint64_t string_events = quote | backslash | control | non_ascii;
    const char* const block = data_ + pos;
    std::size_t i = 0;

    if (in_scalar_) {
      if (scalar_delimiters == 0) {
        return true;
      }
      const std::size_t stop =
          static_cast<std::size_t>(std::countr_zero(scalar_delimiters));
      const std::uint32_t end = static_cast<std::uint32_t>(pos + stop);
      if (!emit_scalar(scalar_begin_, end)) {
        return false;
      }
      in_scalar_ = false;
      i = stop;
    }

    while (i < limit) {
      if (in_string_) {
        if (i == 0 && carry_odd_) {
          const unsigned char first = static_cast<unsigned char>(block[0]);
          if (first == '\\') {
            const std::uint64_t inverted = ~backslash;
            std::size_t run =
                inverted == 0
                    ? std::size_t{64}
                    : static_cast<std::size_t>(std::countr_zero(inverted));
            if (run > limit) {
              run = limit;
            }
            const bool odd =
                ((1U + static_cast<unsigned int>(run)) & 1U) != 0;
            string_escaped_ = true;
            if (run >= limit) {
              carry_odd_ = odd;
              i = limit;
              break;
            }
            const unsigned char next =
                static_cast<unsigned char>(block[run]);
            if (next == '"') {
              if (odd) {
                carry_odd_ = false;
                i = run + 1;
                continue;
              }
              const std::uint32_t end =
                  static_cast<std::uint32_t>(pos + run + 1);
              if (!emit_string(string_begin_, end, string_escaped_,
                               string_non_ascii_)) {
                return false;
              }
              in_string_ = false;
              carry_odd_ = false;
              i = run + 1;
              continue;
            }
            if (next < 0x20U) {
              return false;
            }
            carry_odd_ = false;
            i = run + 1;
            continue;
          }
          if (first == '"') {
            carry_odd_ = false;
            i = 1;
            continue;
          }
          if (first < 0x20U) {
            return false;
          }
          if (first >= 0x80U) {
            string_non_ascii_ = true;
          }
          carry_odd_ = false;
          i = 1;
          continue;
        }

        const std::uint64_t events =
            string_events & (~std::uint64_t{0} << i);
        if (events == 0) {
          i = limit;
          break;
        }
        const std::size_t bit =
            static_cast<std::size_t>(std::countr_zero(events));
        const std::uint64_t bit_mask = std::uint64_t{1} << bit;
        if ((quote & bit_mask) != 0) {
          const std::uint32_t end =
              static_cast<std::uint32_t>(pos + bit + 1);
          if (!emit_string(string_begin_, end, string_escaped_,
                           string_non_ascii_)) {
            return false;
          }
          in_string_ = false;
          carry_odd_ = false;
          i = bit + 1;
          continue;
        }
        if ((control & bit_mask) != 0) {
          return false;
        }
        if ((non_ascii & bit_mask) != 0) {
          string_non_ascii_ = true;
          i = bit + 1;
          continue;
        }
        string_escaped_ = true;
        const std::uint64_t shifted = backslash >> bit;
        const std::uint64_t inverted = ~shifted;
        std::size_t run =
            inverted == 0
                ? std::size_t{64}
                : static_cast<std::size_t>(std::countr_zero(inverted));
        if (run > limit - bit) {
          run = limit - bit;
        }
        if (bit + run >= limit) {
          carry_odd_ = (run & 1U) != 0;
          i = limit;
          break;
        }
        const std::size_t next_pos = bit + run;
        const unsigned char next =
            static_cast<unsigned char>(block[next_pos]);
        if (next == '"') {
          if ((run & 1U) != 0) {
            i = next_pos + 1;
            continue;
          }
          const std::uint32_t end =
              static_cast<std::uint32_t>(pos + next_pos + 1);
          if (!emit_string(string_begin_, end, string_escaped_,
                           string_non_ascii_)) {
            return false;
          }
          in_string_ = false;
          carry_odd_ = false;
          i = next_pos + 1;
          continue;
        }
        if (next < 0x20U) {
          return false;
        }
        i = next_pos + 1;
        continue;
      }

      std::uint64_t candidates = (~ws) & (~std::uint64_t{0} << i);
      if constexpr (!Full) {
        candidates &= valid;
      }
      if (candidates == 0) {
        i = limit;
        break;
      }
      const std::size_t bit =
          static_cast<std::size_t>(std::countr_zero(candidates));
      const std::uint64_t bit_mask = std::uint64_t{1} << bit;
      if ((quote & bit_mask) != 0) {
        string_begin_ = static_cast<std::uint32_t>(pos + bit);
        string_escaped_ = false;
        string_non_ascii_ = false;
        in_string_ = true;
        carry_odd_ = false;
        i = bit + 1;
        continue;
      }
      if ((structural & bit_mask) != 0) {
        const std::uint8_t kind = kStructuralLookup.values[
            static_cast<unsigned char>(block[bit])];
        if (kind == 0xFFU ||
            !emit_structural(static_cast<raw_kind>(kind),
                             static_cast<std::uint32_t>(pos + bit))) {
          return false;
        }
        i = bit + 1;
        continue;
      }
      if ((bad_outside & bit_mask) != 0) {
        return false;
      }
      const std::uint64_t after = scalar_delimiters & ~(bit_mask - 1);
      if (after == 0) {
        in_scalar_ = true;
        scalar_begin_ = static_cast<std::uint32_t>(pos + bit);
        i = limit;
        break;
      }
      const std::size_t stop =
          static_cast<std::size_t>(std::countr_zero(after));
      if (!emit_scalar(static_cast<std::uint32_t>(pos + bit),
                       static_cast<std::uint32_t>(pos + stop))) {
        return false;
      }
      i = stop;
    }
    return true;
  }

  bool emit_scalar(std::uint32_t begin, std::uint32_t end) {
    token_kind kind = token_kind::null_value;
    if (!classify_scalar_fast(
            data_ + begin, static_cast<std::size_t>(end - begin), kind)) {
      return false;
    }
    fast_frame& frame = frames_[depth_ - 1];
    if (frame.type == 0) {
      if (frame.state != 0) {
        return false;
      }
      tape_.push_back(token{begin, end, 0, 0, kind});
      frame.state = 1;
      return true;
    }
    if (frame.type == 1) {
      if (frame.state != 0 && frame.state != 2) {
        return false;
      }
    } else if (frame.state != 3) {
      return false;
    }
    tape_.push_back(token{begin, end, 0, 0, kind});
    frame.state = 1;
    ++frame.count;
    return true;
  }

  bool emit_string(std::uint32_t begin, std::uint32_t end, bool escaped,
                   bool non_ascii) {
    if (escaped || (non_ascii && validate_utf8_)) {
      const std::string_view body{
          data_ + begin + 1,
          static_cast<std::size_t>(end - begin) - 2};
      if (!validate_string_body_fast(body, validate_utf8_)) {
        return false;
      }
    }
    const token_kind kind =
        escaped ? token_kind::string_escaped : token_kind::string;
    fast_frame& frame = frames_[depth_ - 1];
    if (frame.type == 2 && (frame.state == 0 || frame.state == 2)) {
      tape_.push_back(token{begin, end, 0, 0, kind});
      frame.state = 4;
      return true;
    }
    if (frame.type == 0) {
      if (frame.state != 0) {
        return false;
      }
      tape_.push_back(token{begin, end, 0, 0, kind});
      frame.state = 1;
      return true;
    }
    if (frame.type == 1) {
      if (frame.state != 0 && frame.state != 2) {
        return false;
      }
    } else if (frame.state != 3) {
      return false;
    }
    tape_.push_back(token{begin, end, 0, 0, kind});
    frame.state = 1;
    ++frame.count;
    return true;
  }

  bool complete_value() {
    fast_frame& frame = frames_[depth_ - 1];
    if (frame.type == 0) {
      if (frame.state != 0) {
        return false;
      }
      frame.state = 1;
      return true;
    }
    if (frame.type == 1) {
      if (frame.state != 0 && frame.state != 2) {
        return false;
      }
    } else if (frame.state != 3) {
      return false;
    }
    frame.state = 1;
    ++frame.count;
    return true;
  }

  bool emit_structural(raw_kind kind, std::uint32_t pos) {
    fast_frame& frame = frames_[depth_ - 1];
    switch (kind) {
      case raw_kind::lbrace:
      case raw_kind::lbracket: {
        if (frame.type == 0) {
          if (frame.state != 0) {
            return false;
          }
        } else if (frame.type == 1) {
          if (frame.state != 0 && frame.state != 2) {
            return false;
          }
        } else if (frame.state != 3) {
          return false;
        }
        if (depth_ > max_depth_) {
          return false;
        }
        const bool object = kind == raw_kind::lbrace;
        const std::uint32_t tape_index =
            static_cast<std::uint32_t>(tape_.size());
        tape_.push_back(token{
            pos, pos, 0, 0,
            object ? token_kind::object : token_kind::array});
        frames_[depth_] = fast_frame{
            tape_index, 0,
            static_cast<std::uint8_t>(object ? 2U : 1U), 0};
        ++depth_;
        return true;
      }
      case raw_kind::rbrace:
      case raw_kind::rbracket: {
        if (depth_ <= 1) {
          return false;
        }
        fast_frame& child = frames_[depth_ - 1];
        const bool object = kind == raw_kind::rbrace;
        if (object) {
          if (child.type != 2) {
            return false;
          }
        } else if (child.type != 1) {
          return false;
        }
        if (child.state != 0 && child.state != 1) {
          return false;
        }
        token& container = tape_[child.tape_index];
        container.end = pos + 1;
        container.subtree_end =
            static_cast<std::uint32_t>(tape_.size());
        container.count = child.count;
        --depth_;
        return complete_value();
      }
      case raw_kind::comma: {
        if (frame.type == 0 || frame.state != 1) {
          return false;
        }
        frame.state = 2;
        return true;
      }
      case raw_kind::colon: {
        if (frame.type != 2 || frame.state != 4) {
          return false;
        }
        frame.state = 3;
        return true;
      }
      default:
        return false;
    }
  }

  const char* data_;
  std::size_t size_;
  bool validate_utf8_;
  std::size_t max_depth_;
  std::vector<token>& tape_;
  fast_frame frames_[engine::format::hard_max_depth + 2];
  std::size_t depth_ = 1;
  bool in_string_ = false;
  bool string_escaped_ = false;
  bool string_non_ascii_ = false;
  bool carry_odd_ = false;
  bool in_scalar_ = false;
  std::uint32_t string_begin_ = 0;
  std::uint32_t scalar_begin_ = 0;
};

}  // namespace detail

// Validate and decode a raw string body (bytes between the quotes). `out` is
// appended to. On failure, error.offset is an absolute byte offset into the
// original JSON input when content_offset is the first body byte's offset.
inline bool decode_string(std::string_view raw_body, std::size_t content_offset,
                          std::string& out, engine::error& error,
                          bool validate_utf8) {
  const std::size_t original_size = out.size();
  const bool ok = detail::decode_string_impl(raw_body, content_offset, &out,
                                             error, validate_utf8);
  if (!ok) {
    out.resize(original_size);
    error.code = detail::classify_message(error.message);
  }
  return ok;
}

inline bool decode_string(std::string_view raw_body, std::size_t content_offset,
                          std::string& out, engine::error& error) {
  return decode_string(raw_body, content_offset, out, error, true);
}

inline bool validate_string(std::string_view raw_body,
                            std::size_t content_offset,
                            engine::error& error, bool validate_utf8) {
  const bool ok = detail::decode_string_impl(raw_body, content_offset, nullptr,
                                             error, validate_utf8);
  if (!ok) {
    error.code = detail::classify_message(error.message);
  }
  return ok;
}

inline bool validate_string(std::string_view raw_body,
                            std::size_t content_offset,
                            engine::error& error) {
  return validate_string(raw_body, content_offset, error, true);
}

inline engine::result<structural_index> structural_index::build(
    std::string_view input, const engine::format::parse_options& options) {
  if (input.size() > std::numeric_limits<std::uint32_t>::max()) {
    engine::error too_large{0, "input too large", engine::error_code::custom};
    engine::locate_error(input, too_large);
    return std::unexpected<engine::error>{std::move(too_large)};
  }
  engine::format::parse_options effective = options;
  effective.max_depth = engine::format::effective_max_depth(options);
  std::vector<token> tape;
  if (!options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject) {
    tape.reserve(input.size() / 4 + 32);
    detail::fast_scanner fast{input, effective, tape};
    if (fast.run()) {
      structural_index result;
      result.tokens_ = std::move(tape);
      return result;
    }
    tape.clear();
  }
  thread_local std::vector<detail::raw_token> raw;
  raw.clear();
  engine::error error;
  const auto finalize = [&input, &error]() {
    error.code = detail::classify_message(error.message);
    engine::locate_error(input, error);
    return std::unexpected<engine::error>{std::move(error)};
  };
  if (!detail::tokenize(input, raw, error)) {
    if (!options.allow_trailing || raw.empty()) {
      return finalize();
    }
    std::vector<token> fallback_tape;
    fallback_tape.reserve(raw.size() / 2 + 32);
    engine::error ignored;
    detail::tape_builder fallback{input, raw, fallback_tape, ignored,
                                  effective};
    std::size_t fallback_index = 0;
    if (!fallback.parse_value(fallback_index, 1)) {
      return finalize();
    }
    structural_index result;
    result.tokens_ = std::move(fallback_tape);
    return result;
  }
  tape.reserve(raw.size() / 2 + 32);
  detail::tape_builder builder{input, raw, tape, error, effective};
  std::size_t index = 0;
  if (!builder.parse_value(index, 1)) {
    return finalize();
  }
  if (index != raw.size() && !options.allow_trailing) {
    error.offset = raw[index].begin;
    error.message = "trailing data after JSON value";
    return finalize();
  }
  structural_index result;
  result.tokens_ = std::move(tape);
  return result;
}

inline engine::result<structural_index> build(
    std::string_view input, const engine::format::parse_options& options = {}) {
  return structural_index::build(input, options);
}

// Alias kept for benchmark call sites that only need the structural tape.
inline engine::result<structural_index> scan_only(std::string_view input) {
  return structural_index::build(input);
}

}  // namespace reflect::json::scanner
