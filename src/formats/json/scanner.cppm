module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.scanner;

import reflect.engine;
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
  static engine::result<structural_index> build(std::string_view input);

  const std::vector<token>& tokens() const noexcept { return tokens_; }
  const token& at(std::size_t index) const noexcept { return tokens_[index]; }
  std::size_t size() const noexcept { return tokens_.size(); }
  bool empty() const noexcept { return tokens_.empty(); }

 private:
  friend engine::result<structural_index> build(std::string_view input);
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
                               std::string* out, engine::error& error) {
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

inline std::uint64_t bits_from(std::size_t bit) noexcept {
  if (bit >= 64) {
    return 0;
  }
  return ~std::uint64_t{0} << bit;
}

inline bool tokenize(std::string_view input, std::vector<raw_token>& out,
                     engine::error& error) {
  const std::size_t size = input.size();
  const char* const data = input.data();
  out.clear();
  out.reserve(size / 4 + 16);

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
    const std::uint64_t valid = valid_mask(block_len);
    std::size_t i = 0;

    if (in_scalar) {
      const std::uint64_t delimiters =
          (masks.whitespace | masks.structural | masks.quote | masks.control |
           masks.non_ascii) &
          valid;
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
            const std::uint64_t backslashes = masks.backslash & valid;
            const std::uint64_t inverted = ~backslashes;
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
            (masks.quote | masks.backslash | masks.control |
             masks.non_ascii) &
            (valid & bits_from(i));
        if (events == 0) {
          i = block_len;
          break;
        }
        const std::size_t bit =
            static_cast<std::size_t>(std::countr_zero(events));
        const unsigned char byte =
            static_cast<unsigned char>(data[pos + bit]);
        if (byte < 0x20U) {
          error.offset = pos + bit;
          error.message = "invalid control character in string";
          return false;
        }
        if (byte >= 0x80U) {
          string_non_ascii = true;
          i = bit + 1;
          continue;
        }
        if (byte == '\\') {
          string_escaped = true;
          const std::uint64_t shifted = masks.backslash >> bit;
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
        out.push_back(raw_token{
            string_begin, static_cast<std::uint32_t>(pos + bit + 1),
            current_string_kind()});
        in_string = false;
        carry_odd = false;
        i = bit + 1;
        continue;
      }

      const std::uint64_t candidates =
          (~masks.whitespace) & valid & bits_from(i);
      if (candidates == 0) {
        i = block_len;
        break;
      }
      const std::size_t bit =
          static_cast<std::size_t>(std::countr_zero(candidates));
      const unsigned char byte =
          static_cast<unsigned char>(data[pos + bit]);
      if (byte == '"') {
        string_begin = static_cast<std::uint32_t>(pos + bit);
        string_escaped = false;
        string_non_ascii = false;
        in_string = true;
        carry_odd = false;
        i = bit + 1;
        continue;
      }
      if ((masks.structural & (std::uint64_t{1} << bit)) != 0) {
        raw_kind kind = raw_kind::lbrace;
        switch (byte) {
          case '{':
            kind = raw_kind::lbrace;
            break;
          case '}':
            kind = raw_kind::rbrace;
            break;
          case '[':
            kind = raw_kind::lbracket;
            break;
          case ']':
            kind = raw_kind::rbracket;
            break;
          case ',':
            kind = raw_kind::comma;
            break;
          case ':':
            kind = raw_kind::colon;
            break;
          default:
            error.offset = pos + bit;
            error.message = "unexpected structural character";
            return false;
        }
        out.push_back(raw_token{static_cast<std::uint32_t>(pos + bit),
                                   static_cast<std::uint32_t>(pos + bit + 1),
                                   kind});
        i = bit + 1;
        continue;
      }
      if (byte < 0x20U) {
        error.offset = pos + bit;
        error.message = "invalid control character";
        return false;
      }
      if (byte >= 0x80U) {
        error.offset = pos + bit;
        error.message = "unexpected non-ASCII byte outside string";
        return false;
      }
      const std::uint64_t delimiters =
          (masks.whitespace | masks.structural | masks.quote | masks.control |
           masks.non_ascii) &
          valid & bits_from(bit);
      if (delimiters == 0) {
        in_scalar = true;
        scalar_begin = static_cast<std::uint32_t>(pos + bit);
        i = block_len;
        break;
      }
      const std::size_t stop =
          static_cast<std::size_t>(std::countr_zero(delimiters));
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

struct tape_builder {
  std::string_view input;
  const std::vector<raw_token>& raw;
  std::vector<token>& tape;
  engine::error& error;

  bool fail(std::size_t offset, const char* message) {
    error.offset = offset;
    error.message = message;
    return false;
  }

  bool validate_string_token(const raw_token& item) {
    if (item.kind == raw_kind::string_unescaped) {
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
    if (!decode_string_impl(body, base, nullptr, local)) {
      error = std::move(local);
      return false;
    }
    return true;
  }

  bool classify_scalar(const raw_token& item, token_kind& kind) {
    const std::string_view text =
        input.substr(item.begin,
                     static_cast<std::size_t>(item.end - item.begin));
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
      error.offset = item.begin;
      error.message = "invalid literal";
      return false;
    }
    if (text[0] == 'f') {
      if (text == "false") {
        kind = token_kind::false_value;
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
    if ((is_digit(text[0]) || text[0] == '-') && text.size() <= 20) {
      std::int64_t value = 0;
      if (reflect::simd::parse_i64_fast(text.data(), text.size(), value)) {
        if (text[0] == '0' && text.size() > 1) {
          error.offset = item.begin + 1;
          error.message = "invalid number: leading zero";
          return false;
        }
        if (text[0] == '-' && text.size() > 2 && text[1] == '0') {
          error.offset = item.begin + 2;
          error.message = "invalid number: leading zero";
          return false;
        }
        kind = token_kind::number;
        return true;
      }
    }
    if (!validate_number(text, item.begin, error)) {
      return false;
    }
    kind = token_kind::number;
    return true;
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
        if (!classify_scalar(item, kind)) {
          return false;
        }
        tape.push_back(token{item.begin, item.end, 0, 0, kind});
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
    if (depth > max_depth) {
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
    if (depth > max_depth) {
      return fail(open.begin, "maximum nesting depth exceeded");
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

}  // namespace detail

// Validate and decode a raw string body (bytes between the quotes). `out` is
// appended to. On failure, error.offset is an absolute byte offset into the
// original JSON input when content_offset is the first body byte's offset.
inline bool decode_string(std::string_view raw_body, std::size_t content_offset,
                          std::string& out, engine::error& error) {
  return detail::decode_string_impl(raw_body, content_offset, &out, error);
}

inline bool validate_string(std::string_view raw_body,
                            std::size_t content_offset,
                            engine::error& error) {
  return detail::decode_string_impl(raw_body, content_offset, nullptr, error);
}

inline engine::result<structural_index> structural_index::build(
    std::string_view input) {
  if (input.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected<engine::error>{
        engine::error{0, "input too large"}};
  }
  thread_local std::vector<detail::raw_token> raw;
  raw.clear();
  engine::error error;
  if (!detail::tokenize(input, raw, error)) {
    return std::unexpected<engine::error>{std::move(error)};
  }
  std::vector<token> tape;
  tape.reserve(raw.size() / 2 + 32);
  detail::tape_builder builder{input, raw, tape, error};
  std::size_t index = 0;
  if (!builder.parse_value(index, 1)) {
    return std::unexpected<engine::error>{std::move(error)};
  }
  if (index != raw.size()) {
    error.offset = raw[index].begin;
    error.message = "trailing data after JSON value";
    return std::unexpected<engine::error>{std::move(error)};
  }
  structural_index result;
  result.tokens_ = std::move(tape);
  return result;
}

inline engine::result<structural_index> build(std::string_view input) {
  return structural_index::build(input);
}

// Alias kept for benchmark call sites that only need the structural tape.
inline engine::result<structural_index> scan_only(std::string_view input) {
  return structural_index::build(input);
}

}  // namespace reflect::json::scanner
