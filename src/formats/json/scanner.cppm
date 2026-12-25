module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

// Clang rejects intrinsic-typed inline helpers in module interface units
// (-WTU-local-entity-exposure), so the inline AVX2 writer is GCC-only; Clang
// uses the portable bit indexer with identical output.
#if !defined(__clang__) && defined(__AVX2__) && \
    (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86))
#include <immintrin.h>
#define REFLECT_SCANNER_AVX2_WRITER 1
#endif

#if defined(__clang__)
#define REFLECT_SCANNER_NO_VECTORIZE _Pragma("clang loop vectorize(disable)")
#elif defined(__GNUC__)
#define REFLECT_SCANNER_NO_VECTORIZE _Pragma("GCC novector")
#else
#define REFLECT_SCANNER_NO_VECTORIZE
#endif

export module reflect.json.scanner;

import reflect.engine;
import reflect.engine.format;
import reflect.simd;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.core;
import reflect.sanitize.runtime;
#endif

#if defined(REFLECT_SCANNER_AVX2_WRITER)
#if defined(__clang__)
#define REFLECT_SCANNER_TARGET_AVX2 __attribute__((target("avx2")))
#else
#define REFLECT_SCANNER_TARGET_AVX2
#endif

// Intrinsic-typed event writer kept in a non-exported namespace so Clang
// module interface checks stay clean.
namespace reflect::json::scanner::simd_writer {

struct alignas(16) bit_offset_table {
  std::uint8_t bytes[256][8];
  constexpr bit_offset_table() noexcept : bytes{} {
    for (std::uint32_t mask = 0; mask < 256; ++mask) {
      std::uint32_t slot = 0;
      for (std::uint32_t bit = 0; bit < 8; ++bit) {
        if ((mask & (1U << bit)) != 0U) {
          bytes[mask][slot++] = static_cast<std::uint8_t>(bit);
        }
      }
    }
  }
};
inline constexpr bit_offset_table kBitOffsets{};

[[gnu::always_inline]] REFLECT_SCANNER_TARGET_AVX2 inline void
write_bits_avx2(std::uint32_t*& tail, std::uint32_t base,
                std::uint64_t bits) noexcept {
  if (bits == 0) {
    return;
  }
  std::uint32_t* dst = tail;
  while (bits != 0) {
    // Skip whole empty bytes in one step: event masks are sparse in typical
    // JSON, so most 8-bit lanes carry no events.
    const unsigned int skip =
        static_cast<unsigned int>(std::countr_zero(bits)) & ~7U;
    bits >>= skip;
    base += skip;
    const unsigned int low = static_cast<unsigned int>(bits & 0xFFU);
    const __m128i packed =
        _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kBitOffsets.bytes[low]));
    const __m256i offsets = _mm256_cvtepu8_epi32(packed);
    const __m256i base_vec = _mm256_set1_epi32(static_cast<int>(base));
    const __m256i values = _mm256_add_epi32(base_vec, offsets);
    // Module-imported inline code can lower a vector store to an aligned
    // move that faults on the 16-byte aligned tape storage; memcpy keeps
    // the store alignment-agnostic regardless of the importing target.
    std::memcpy(dst, &values, sizeof(values));
    dst += static_cast<std::size_t>(std::popcount(low));
    bits >>= 8;
    base += 8;
  }
  tail = dst;
}

}  // namespace reflect::json::scanner::simd_writer
#endif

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
// their exact offsets, messages, and error precedence. The scalar digit
// loops remain the fallback for tails, long numbers, and non-AVX2 builds;
// their explicit no-vectorize pragma avoids a larger scalar loop prologue.
#if defined(REFLECT_SCANNER_AVX2_WRITER)
inline std::size_t avx2_digit_run(std::uint32_t mask, std::size_t i,
                                  std::size_t size) noexcept {
  if (i >= size || ((mask >> i) & 1U) == 0U) {
    return 0;
  }
  const std::uint32_t bits = mask >> i;
  const std::uint32_t inverted = ~bits;
  std::size_t run = inverted == 0U
                        ? 32U - i
                        : static_cast<std::size_t>(
                              std::countr_zero(inverted));
  const std::size_t remaining = size - i;
  return run < remaining ? run : remaining;
}

// Validates JSON number syntax for scalars that fit in one 32-byte vector.
// A single vector compare builds the digit bitmask; the grammar segments are
// then checked with bit scans instead of walking each digit.
inline bool validate_number_fast_avx2(const char* data,
                                      std::size_t size,
                                      std::size_t available) noexcept {
  if (size > 32U || available < 32U) {
    return false;
  }
  const __m256i bytes = _mm256_loadu_si256(
      reinterpret_cast<const __m256i_u*>(data));
  const __m256i shifted =
      _mm256_sub_epi8(bytes, _mm256_set1_epi8('0'));
  const __m256i nine = _mm256_set1_epi8(9);
  const __m256i digits = _mm256_cmpeq_epi8(
      _mm256_min_epu8(shifted, nine), shifted);
  std::uint32_t mask =
      static_cast<std::uint32_t>(_mm256_movemask_epi8(digits));
  if (size < 32U) {
    mask &= (1U << size) - 1U;
  }
  std::size_t i = 0;
  if (data[0] == '-') {
    ++i;
    if (i >= size) {
      return false;
    }
  }
  const char first = data[i];
  if (first == '0') {
    ++i;
    if (i < size && ((mask >> i) & 1U) != 0U) {
      return false;
    }
  } else if (first >= '1' && first <= '9') {
    const std::size_t run = avx2_digit_run(mask, i, size);
    if (run == 0) {
      return false;
    }
    i += run;
  } else {
    return false;
  }
  if (i < size && data[i] == '.') {
    ++i;
    if (i >= size || ((mask >> i) & 1U) == 0U) {
      return false;
    }
    i += avx2_digit_run(mask, i, size);
  }
  if (i < size && (data[i] == 'e' || data[i] == 'E')) {
    ++i;
    if (i < size && (data[i] == '+' || data[i] == '-')) {
      ++i;
    }
    if (i >= size || ((mask >> i) & 1U) == 0U) {
      return false;
    }
    i += avx2_digit_run(mask, i, size);
  }
  return i == size;
}
#endif

inline bool validate_number_fast(const char* data,
                                 std::size_t size,
                                 [[maybe_unused]] std::size_t available) noexcept {
#if defined(REFLECT_SCANNER_AVX2_WRITER)
  if (size <= 32U && available >= 32U) {
    return validate_number_fast_avx2(data, size, available);
  }
#endif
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
    REFLECT_SCANNER_NO_VECTORIZE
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
    REFLECT_SCANNER_NO_VECTORIZE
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
    REFLECT_SCANNER_NO_VECTORIZE
    while (i < size && is_digit(data[i])) {
      ++i;
    }
  }
  return i == size;
}

// Loads eight bytes in little-endian lane order: data[0] occupies the least
// significant byte so bit 8 * i corresponds to data[i] on every host byte
// order.
inline std::uint64_t load_u64_fast(const char* data) noexcept {
  return reflect::simd::detail::load_u64_le(data);
}

// Returns the high bit of each byte in a string body that must be handled
// individually: backslash, control (< 0x20), or non-ASCII. `word` must come
// from load_u64_fast so lane order matches byte order. The lowest set bit is
// exact; carry or borrow may set later bits after it. This mirrors simdjson's
// SWAR byte-run checks.
inline std::uint64_t string_special_high_bits(std::uint64_t word) noexcept {
  constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
  constexpr std::uint64_t kOnes = 0x0101010101010101ULL;
  constexpr std::uint64_t kSpaces = 0x2020202020202020ULL;
  constexpr std::uint64_t kBackslashes = 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t backslash = word ^ kBackslashes;
  const std::uint64_t equals_backslash =
      (backslash - kOnes) & ~backslash & kHigh;
  const std::uint64_t control = (word - kSpaces) & ~word & kHigh;
  return equals_backslash | control | (word & kHigh);
}

inline bool validate_string_body_fast(std::string_view body,
                                      bool validate_utf8) noexcept {
  const std::size_t size = body.size();
  const char* const data = body.data();
  std::size_t i = 0;
  while (i < size) {
    REFLECT_SCANNER_NO_VECTORIZE
    while (i + 8 <= size) {
      const std::uint64_t special =
          string_special_high_bits(load_u64_fast(data + i));
      if (special != 0) {
        i += static_cast<std::size_t>(std::countr_zero(special)) / 8;
        break;
      }
      i += 8;
    }
    if (i >= size) {
      break;
    }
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
                                 std::size_t available,
                                 token_kind& kind) noexcept {
  if (size == 0) {
    return false;
  }
  const char first = data[0];
  if ((first >= '0' && first <= '9') || first == '-') {
    if (!validate_number_fast(data, size, available)) {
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

// Direct parser for tiny documents. It accepts exactly the same strict JSON
// grammar, depth, string/UTF-8, and scalar checks as the stage-1/stage-2 fast
// path, writing the same preorder tape when requested, but without building
// event arrays. Any unsupported or malformed input returns false so the
// caller falls back to the exact legacy tokenizer/tape builder for
// diagnostics.
inline constexpr std::size_t kTinyInputLimit = 128;

template <bool StoreTokens>
class tiny_parser {
 public:
  tiny_parser(std::string_view input,
              const engine::format::parse_options& options,
              token* out) noexcept
      : data_(input.data()),
        size_(input.size()),
        max_depth_(options.max_depth),
        validate_utf8_(options.validate_utf8),
        out_(out) {}

  bool run() noexcept {
    std::size_t pos = skip_ws(0);
    if (!parse_value(pos, 0)) {
      return false;
    }
    pos = skip_ws(pos);
    return pos == size_;
  }

  std::size_t token_count() const noexcept { return written_; }

 private:
  static bool is_delimiter(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '{' ||
           c == '}' || c == '[' || c == ']' || c == ',' || c == ':' ||
           c == '"';
  }

  std::size_t skip_ws(std::size_t pos) const noexcept {
    while (pos < size_) {
      const char c = data_[pos];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos;
        continue;
      }
      break;
    }
    return pos;
  }

  bool push(std::size_t begin, std::size_t end, std::size_t subtree_end,
            std::size_t count, token_kind kind) noexcept {
    if constexpr (StoreTokens) {
      if (written_ >= kTinyInputLimit) {
        return false;
      }
      out_[written_] = token{static_cast<std::uint32_t>(begin),
                             static_cast<std::uint32_t>(end),
                             static_cast<std::uint32_t>(subtree_end),
                             static_cast<std::uint32_t>(count), kind};
    }
    ++written_;
    return true;
  }

  void set_container(std::size_t index, std::size_t begin, std::size_t end,
                     std::size_t count, token_kind kind) noexcept {
    if constexpr (StoreTokens) {
      out_[index] = token{static_cast<std::uint32_t>(begin),
                          static_cast<std::uint32_t>(end),
                          static_cast<std::uint32_t>(written_),
                          static_cast<std::uint32_t>(count), kind};
    }
  }

  bool parse_string_lexeme(std::size_t& pos, std::size_t& begin,
                           std::size_t& end, token_kind& kind) const noexcept {
    begin = pos;
    std::size_t i = pos + 1;
    bool escaped = false;
    while (i < size_) {
      const char c = data_[i];
      if (c == '\\') {
        escaped = true;
        i += 2;
        continue;
      }
      if (c == '"') {
        const std::string_view body{data_ + begin + 1, i - begin - 1};
        if (!validate_string_body_fast(body, validate_utf8_)) {
          return false;
        }
        end = i + 1;
        kind = escaped ? token_kind::string_escaped : token_kind::string;
        pos = end;
        return true;
      }
      ++i;
    }
    return false;
  }

  bool parse_string_value(std::size_t& pos) {
    std::size_t begin = 0;
    std::size_t end = 0;
    token_kind kind = token_kind::string;
    if (!parse_string_lexeme(pos, begin, end, kind)) {
      return false;
    }
    return push(begin, end, 0, 0, kind);
  }

  bool parse_scalar(std::size_t& pos) {
    const std::size_t begin = pos;
    std::size_t i = pos;
    while (i < size_ && !is_delimiter(data_[i])) {
      ++i;
    }
    if (i == begin) {
      return false;
    }
    token_kind kind = token_kind::null_value;
    if (!classify_scalar_fast(data_ + begin, i - begin, size_ - begin,
                              kind)) {
      return false;
    }
    if (!push(begin, i, 0, 0, kind)) {
      return false;
    }
    pos = i;
    return true;
  }

  bool parse_array(std::size_t& pos, std::size_t depth) {
    if (depth + 1 > max_depth_) {
      return false;
    }
    const std::size_t begin = pos;
    const std::size_t token_index = written_;
    if (!push(begin, begin, 0, 0, token_kind::array)) {
      return false;
    }
    ++pos;
    const std::size_t child_depth = depth + 1;
    std::size_t count = 0;
    pos = skip_ws(pos);
    if (pos < size_ && data_[pos] == ']') {
      ++pos;
      set_container(token_index, begin, pos, count, token_kind::array);
      return true;
    }
    for (;;) {
      pos = skip_ws(pos);
      if (!parse_value(pos, child_depth)) {
        return false;
      }
      ++count;
      pos = skip_ws(pos);
      if (pos >= size_) {
        return false;
      }
      if (data_[pos] == ',') {
        ++pos;
        pos = skip_ws(pos);
        if (pos < size_ && data_[pos] == ']') {
          return false;
        }
        continue;
      }
      if (data_[pos] == ']') {
        ++pos;
        set_container(token_index, begin, pos, count, token_kind::array);
        return true;
      }
      return false;
    }
  }

  bool parse_object(std::size_t& pos, std::size_t depth) {
    if (depth + 1 > max_depth_) {
      return false;
    }
    const std::size_t begin = pos;
    const std::size_t token_index = written_;
    if (!push(begin, begin, 0, 0, token_kind::object)) {
      return false;
    }
    ++pos;
    const std::size_t child_depth = depth + 1;
    std::size_t count = 0;
    pos = skip_ws(pos);
    if (pos < size_ && data_[pos] == '}') {
      ++pos;
      set_container(token_index, begin, pos, count, token_kind::object);
      return true;
    }
    for (;;) {
      pos = skip_ws(pos);
      if (pos >= size_ || data_[pos] != '"') {
        return false;
      }
      std::size_t key_begin = 0;
      std::size_t key_end = 0;
      token_kind key_kind = token_kind::string;
      if (!parse_string_lexeme(pos, key_begin, key_end, key_kind)) {
        return false;
      }
      if (!push(key_begin, key_end, 0, 0, key_kind)) {
        return false;
      }
      pos = skip_ws(pos);
      if (pos >= size_ || data_[pos] != ':') {
        return false;
      }
      ++pos;
      pos = skip_ws(pos);
      if (!parse_value(pos, child_depth)) {
        return false;
      }
      ++count;
      pos = skip_ws(pos);
      if (pos >= size_) {
        return false;
      }
      if (data_[pos] == ',') {
        ++pos;
        pos = skip_ws(pos);
        if (pos < size_ && data_[pos] == '}') {
          return false;
        }
        continue;
      }
      if (data_[pos] == '}') {
        ++pos;
        set_container(token_index, begin, pos, count, token_kind::object);
        return true;
      }
      return false;
    }
  }

  bool parse_value(std::size_t& pos, std::size_t depth) {
    if (pos >= size_) {
      return false;
    }
    const char c = data_[pos];
    if (c == '"') {
      return parse_string_value(pos);
    }
    if (c == '{') {
      return parse_object(pos, depth);
    }
    if (c == '[') {
      return parse_array(pos, depth);
    }
    return parse_scalar(pos);
  }

  const char* data_;
  std::size_t size_;
  std::size_t max_depth_;
  bool validate_utf8_;
  token* out_;
  std::size_t written_ = 0;
};

inline bool build_tiny_tokens(std::string_view input,
                              const engine::format::parse_options& options,
                              token* out, std::size_t& token_count) noexcept {
  tiny_parser<true> parser{input, options, out};
  if (!parser.run()) {
    return false;
  }
  token_count = parser.token_count();
  return token_count <= kTinyInputLimit;
}

inline bool validate_tiny(std::string_view input,
                          const engine::format::parse_options& options) noexcept {
  tiny_parser<false> parser{input, options, nullptr};
  return parser.run();
}

// Bit helpers for branch-light block tokenisation.
inline std::uint64_t prefix_xor(std::uint64_t value) noexcept {
  value ^= value << 1;
  value ^= value << 2;
  value ^= value << 4;
  value ^= value << 8;
  value ^= value << 16;
  value ^= value << 32;
  return value;
}

inline std::uint64_t bits_from(std::size_t bit) noexcept {
  return ~std::uint64_t{0} << bit;
}

inline std::uint64_t bits_after(std::size_t bit) noexcept {
  return bit >= 63 ? std::uint64_t{0}
                   : (~std::uint64_t{0} << (bit + 1));
}

inline std::uint64_t bits_through(std::size_t bit) noexcept {
  return bit >= 63 ? ~std::uint64_t{0}
                   : ((std::uint64_t{1} << (bit + 1)) - 1);
}

// Marks bytes preceded by an odd run of backslashes and tracks the carry into
// the next block. This is the same bit-parallel scheme used by simdjson's
// stage 1 escape scanner: potential escapes are shifted left by one, and
// subtracting them from an odd-bit mask resolves arbitrary backslash runs in
// three operations.
inline std::uint64_t escaped_char_mask(std::uint64_t backslash,
                                       std::uint64_t& next_is_escaped) noexcept {
  if (backslash == 0) {
    const std::uint64_t escaped = next_is_escaped;
    next_is_escaped = 0;
    return escaped;
  }
  constexpr std::uint64_t kOddBits = 0xAAAAAAAAAAAAAAAAULL;
  const std::uint64_t potential_escape = backslash & ~next_is_escaped;
  const std::uint64_t maybe_escaped = potential_escape << 1;
  const std::uint64_t maybe_escaped_and_odd = maybe_escaped | kOddBits;
  const std::uint64_t even_series_codes_and_odd =
      maybe_escaped_and_odd - potential_escape;
  const std::uint64_t escape_and_terminal_code =
      even_series_codes_and_odd ^ kOddBits;
  const std::uint64_t escaped =
      escape_and_terminal_code ^ (backslash | next_is_escaped);
  const std::uint64_t escape = escape_and_terminal_code & backslash;
  next_is_escaped = escape >> 63;
  return escaped;
}

struct fast_frame {
  std::uint32_t tape_index;
  std::uint32_t count;
  std::uint32_t state;
};

inline constexpr std::uint32_t kFrameInvalid = 0xFFU;
inline constexpr std::uint32_t kRootExpect = 0;
inline constexpr std::uint32_t kRootDone = 1;
inline constexpr std::uint32_t kArrayFirst = 2;
inline constexpr std::uint32_t kArrayValue = 3;
inline constexpr std::uint32_t kArrayComma = 4;
inline constexpr std::uint32_t kObjectFirst = 5;
inline constexpr std::uint32_t kObjectKey = 6;
inline constexpr std::uint32_t kObjectValue = 7;
inline constexpr std::uint32_t kObjectValueDone = 8;
inline constexpr std::uint32_t kObjectCommaKey = 9;

// State after consuming a value or a key; kFrameInvalid rejects the token.
inline constexpr std::uint32_t kValueNext[10] = {
    kRootDone, kFrameInvalid, kArrayValue,    kFrameInvalid, kArrayValue,
    kFrameInvalid, kFrameInvalid, kObjectValueDone, kFrameInvalid,
    kFrameInvalid};
inline constexpr std::uint32_t kKeyNext[10] = {
    kFrameInvalid, kFrameInvalid, kFrameInvalid, kFrameInvalid, kFrameInvalid,
    kObjectKey,    kFrameInvalid, kFrameInvalid, kFrameInvalid, kObjectKey};

inline bool is_json_whitespace(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Positions use 30 bits; the upper bits of opening-quote entries carry the
// escaped-string flag. Documents at or above this limit use the legacy path.
inline constexpr std::uint32_t kPositionMask = 0x3FFFFFFFU;
inline constexpr std::uint32_t kEscapedFlag = 1U << 30;
inline constexpr std::size_t kMaxFastInput = std::size_t{1} << 26;

// Inline SWAR popcount: the baseline x86-64 target has no POPCNT, and
// std::popcount lowers to a libgcc __popcountdi2 call in hot block loops.
inline unsigned popcount64(std::uint64_t value) noexcept {
  value -= (value >> 1) & 0x5555555555555555ULL;
  value = (value & 0x3333333333333333ULL) +
          ((value >> 2) & 0x3333333333333333ULL);
  value = (value + (value >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
  return static_cast<unsigned>((value * 0x0101010101010101ULL) >> 56);
}

// Writes the set bit positions of one 64-byte event mask in ascending order.
// Callers guarantee at least 8 slots of slack beyond the reported tail.
[[gnu::always_inline]] inline void write_event_bits(
    std::uint32_t*& tail, std::uint32_t base, std::uint64_t bits) noexcept {
  if (bits == 0) {
    return;
  }
#if defined(REFLECT_SCANNER_AVX2_WRITER)
  simd_writer::write_bits_avx2(tail, base, bits);
#else
  std::uint32_t* dst = tail;
  do {
    *dst++ = base + static_cast<std::uint32_t>(std::countr_zero(bits));
    bits &= bits - 1;
  } while (bits != 0);
  tail = dst;
#endif
}

inline std::uint64_t bits_below(std::size_t bit) noexcept {
  return bit == 0 ? std::uint64_t{0}
                  : ((std::uint64_t{1} << bit) - std::uint64_t{1});
}

// Stage 1: block-at-a-time structural indexer. Produces a sorted array of
// structural character, scalar-start, and quote positions. Opening quotes
// carry an escaped-string flag in their upper bits; closing quotes follow
// their opening quote directly in the stream. Validation errors are reported
// as false so the caller can fall back to the legacy path for exact
// diagnostics.
class stage1_indexer {
 public:
  stage1_indexer(const char* data, std::size_t size,
                 std::vector<std::uint32_t>& events,
                 std::vector<std::uint32_t>& closes,
                 bool validate_utf8 = true) noexcept
      : data_(data),
        size_(size),
        events_storage_(&events),
        closes_storage_(&closes),
        validate_utf8_(validate_utf8) {
    events_ = events.data();
    tail_ = events_;
    events_limit_ = events_ + events.size();
    closes_ = closes.data();
    close_tail_ = closes_;
    closes_limit_ = closes_ + closes.size();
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
      if (validate_utf8_) {
        bool has_non_ascii = false;
        for (std::size_t block = 0; block < count; ++block) {
          if (batch[block].non_ascii != 0U) {
            has_non_ascii = true;
            break;
          }
        }
        if (has_non_ascii) {
          utf8_checker_.check_blocks(data_ + pos, count);
        } else {
          utf8_checker_.check_ascii_blocks();
        }
        if (utf8_checker_.has_error()) {
          return false;
        }
      }
      ensure_space(count * 64 + 16);
      for (std::size_t block = 0; block < count; ++block) {
        if (!process_block<true>(batch[block], pos + block * 64,
                                 ~std::uint64_t{0})) {
          return false;
        }
      }
      pos += count * 64;
    }
    if (pos < size_) {
      const std::size_t tail = size_ - pos;
      const simd::block_masks masks =
          simd::classify_tail(data_ + pos, tail);
      if (validate_utf8_) {
        utf8_checker_.check_tail(data_ + pos, tail);
        if (utf8_checker_.has_error()) {
          return false;
        }
      }
      ensure_space(80);
      if (!process_block<false>(masks, pos, valid_mask(tail))) {
        return false;
      }
    }
    if (validate_utf8_ && !utf8_checker_.check_eof()) {
      return false;
    }
    return prev_inside_mask_ == 0;
  }

  std::size_t count() const noexcept {
    return static_cast<std::size_t>(tail_ - events_);
  }

  std::size_t close_count() const noexcept {
    return static_cast<std::size_t>(close_tail_ - closes_);
  }

  const std::uint32_t* events() const noexcept { return events_; }
  const std::uint32_t* closes() const noexcept { return closes_; }

 private:
  void ensure_space(std::size_t slack) {
    if (static_cast<std::size_t>(events_limit_ - tail_) >= slack &&
        static_cast<std::size_t>(closes_limit_ - close_tail_) >= slack) {
      return;
    }
    ensure_space_slow(slack);
  }

  [[gnu::noinline]] void ensure_space_slow(std::size_t slack) {
    const std::size_t event_used = count();
    if (static_cast<std::size_t>(events_limit_ - tail_) < slack) {
      std::size_t next = events_storage_->size();
      next += (next >> 1) + 256;
      if (next < event_used + slack + 256) {
        next = event_used + slack + 256;
      }
      events_storage_->resize(next);
      events_ = events_storage_->data();
      tail_ = events_ + event_used;
      events_limit_ = events_ + next;
    }
    const std::size_t close_used = close_count();
    if (static_cast<std::size_t>(closes_limit_ - close_tail_) < slack) {
      std::size_t next = closes_storage_->size();
      next += (next >> 1) + 256;
      if (next < close_used + slack + 256) {
        next = close_used + slack + 256;
      }
      closes_storage_->resize(next);
      closes_ = closes_storage_->data();
      close_tail_ = closes_ + close_used;
      closes_limit_ = closes_ + next;
    }
  }

  template <bool Full>
  bool process_block(const simd::block_masks& masks, std::size_t pos,
                     std::uint64_t valid) {
    if constexpr (Full) {
      valid = ~std::uint64_t{0};
    }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_simd_block_witness(
        reflect::sanitize::core::simd_block_witness{
            size_, pos, static_cast<std::size_t>(popcount64(valid)), valid,
            masks.structural},
        reflect::sanitize::runtime::site_scanner_simd_block);
#endif
    const std::uint64_t ws = masks.whitespace;
    const std::uint64_t structural = masks.structural;
    const std::uint64_t quote = masks.quote;
    const std::uint64_t backslash = masks.backslash;
    const std::uint64_t control = masks.control;
    const std::uint64_t non_ascii = masks.non_ascii;

    const std::uint64_t escaped =
        escaped_char_mask(backslash, next_is_escaped_);
    const std::uint64_t real_quote = quote & ~escaped & valid;
    const std::uint64_t parity =
        prefix_xor(real_quote) ^ prev_inside_mask_;
    const std::uint64_t content = parity & ~real_quote & valid;

    if (control != 0 && (control & (content | ~ws) & valid) != 0) {
      return false;
    }
    if (non_ascii != 0 && (non_ascii & ~content & valid) != 0) {
      return false;
    }

    const std::uint64_t open_quotes = real_quote & parity;
    const std::uint64_t close_quotes = real_quote & ~parity;
    const std::uint64_t outside = (~parity) & (~real_quote) & valid;
    const std::uint64_t structural_out = structural & outside;
    const std::uint64_t scalar_chars = outside & ~ws & ~structural;
    const std::uint64_t follows_scalar =
        (scalar_chars << 1) |
        (prev_scalar_char_ ? std::uint64_t{1} : std::uint64_t{0});
    const std::uint64_t scalar_start = scalar_chars & ~follows_scalar;
    const std::uint64_t event_mask =
        open_quotes | structural_out | scalar_start;

    const std::uint32_t base = static_cast<std::uint32_t>(count());
    write_event_bits(tail_, static_cast<std::uint32_t>(pos), event_mask);
    write_event_bits(close_tail_, static_cast<std::uint32_t>(pos),
                     close_quotes);

    // Raw UTF-8 bytes are validated in stage 1; only escaped strings need
    // stage 2 escape and surrogate validation, so track backslashes alone.
    const bool has_specials = (backslash & valid) != 0;
    const bool starts_inside = prev_inside_mask_ != 0;
    const bool ends_inside = ((parity >> 63) & 1ULL) != 0;
    if (starts_inside) {
      if (close_quotes == 0) {
        pending_escaped_ |= (backslash & content) != 0;
      } else {
        const std::size_t close_bit =
            static_cast<std::size_t>(std::countr_zero(close_quotes));
        const std::uint64_t through = bits_through(close_bit);
        if (has_specials) {
          pending_escaped_ |= (backslash & content & through) != 0;
        }
        if (pending_escaped_) {
          events_[open_slot_] |= kEscapedFlag;
        }
        pending_escaped_ = false;
        open_slot_ = 0;
      }
    }

    if (has_specials) {
      std::uint64_t opens = open_quotes;
      while (opens != 0) {
        const std::size_t open_bit =
            static_cast<std::size_t>(std::countr_zero(opens));
        opens &= opens - 1;
        const std::uint64_t closes_after =
            close_quotes & bits_after(open_bit);
        if (closes_after == 0) {
          const std::uint64_t rank_bits =
              event_mask & bits_below(open_bit);
          open_slot_ = base +
              static_cast<std::uint32_t>(popcount64(rank_bits));
          const std::uint64_t range = bits_from(open_bit);
          pending_escaped_ = (backslash & content & range) != 0;
          break;
        }
        const std::size_t close_bit =
            static_cast<std::size_t>(std::countr_zero(closes_after));
        const std::uint64_t range =
            bits_from(open_bit) & bits_through(close_bit);
        if ((backslash & content & range) != 0) {
          const std::uint64_t rank_bits =
              event_mask & bits_below(open_bit);
          const std::size_t slot = static_cast<std::size_t>(base) +
              static_cast<std::size_t>(popcount64(rank_bits));
          events_[slot] |= kEscapedFlag;
        }
      }
    } else if (ends_inside) {
      const bool opened_here = !starts_inside || close_quotes != 0;
      if (opened_here && open_quotes != 0) {
        const std::size_t open_bit = 63 -
            static_cast<std::size_t>(std::countl_zero(open_quotes));
        const std::uint64_t rank_bits =
            event_mask & bits_below(open_bit);
        open_slot_ = base +
            static_cast<std::uint32_t>(popcount64(rank_bits));
        pending_escaped_ = false;
      }
    }

    prev_inside_mask_ = static_cast<std::uint64_t>(
        static_cast<std::int64_t>(parity) >> 63);
    prev_scalar_char_ = ((scalar_chars >> 63) & 1ULL) != 0;
    return true;
  }

  const char* data_;
  std::size_t size_;
  std::vector<std::uint32_t>* events_storage_;
  std::vector<std::uint32_t>* closes_storage_;
  std::uint32_t* events_;
  std::uint32_t* tail_;
  std::uint32_t* events_limit_;
  std::uint32_t* closes_;
  std::uint32_t* close_tail_;
  std::uint32_t* closes_limit_;
  std::uint64_t next_is_escaped_ = 0;
  std::uint64_t prev_inside_mask_ = 0;
  bool prev_scalar_char_ = false;
  bool pending_escaped_ = false;
  bool validate_utf8_ = true;
  std::uint32_t open_slot_ = 0;
  simd::utf8_checker utf8_checker_{};
};

inline constexpr std::uint16_t kActionInvalid = 0xFFFFU;
inline constexpr std::uint16_t kActionCount = 0x100U;

constexpr std::uint16_t string_action(std::uint32_t state) noexcept {
  if (state == kObjectFirst || state == kObjectCommaKey) {
    return static_cast<std::uint16_t>(kObjectKey);
  }
  const std::uint32_t next = kValueNext[state];
  if (next == kFrameInvalid) {
    return kActionInvalid;
  }
  return static_cast<std::uint16_t>(next | kActionCount);
}

struct string_action_table {
  std::uint16_t values[10];

  constexpr string_action_table() noexcept : values{} {
    for (std::uint32_t state = 0; state < 10; ++state) {
      values[state] = string_action(state);
    }
  }
};

inline constexpr string_action_table kStringAction{};

constexpr std::uint16_t byte_action(std::uint32_t state,
                                    unsigned char c) noexcept {
  const std::uint32_t next = kValueNext[state];
  const bool value_ok = next != kFrameInvalid;
  switch (c) {
    case '{':
      return value_ok ? static_cast<std::uint16_t>(0x200U | next)
                      : kActionInvalid;
    case '[':
      return value_ok ? static_cast<std::uint16_t>(0x100U | next)
                      : kActionInvalid;
    case '}':
      return (state == kObjectFirst || state == kObjectValueDone)
                 ? static_cast<std::uint16_t>(0x301U)
                 : kActionInvalid;
    case ']':
      return (state == kArrayFirst || state == kArrayValue)
                 ? static_cast<std::uint16_t>(0x300U)
                 : kActionInvalid;
    case ',':
      if (state == kArrayValue) {
        return static_cast<std::uint16_t>(kArrayComma);
      }
      if (state == kObjectValueDone) {
        return static_cast<std::uint16_t>(kObjectCommaKey);
      }
      return kActionInvalid;
    case ':':
      return state == kObjectKey
                 ? static_cast<std::uint16_t>(kObjectValue)
                 : kActionInvalid;
    default:
      return value_ok ? static_cast<std::uint16_t>(0x400U | next)
                      : kActionInvalid;
  }
}

struct byte_action_table {
  std::uint16_t values[10][256];

  constexpr byte_action_table() noexcept : values{} {
    for (std::uint32_t state = 0; state < 10; ++state) {
      for (std::uint32_t c = 0; c < 256; ++c) {
        values[state][c] = byte_action(
            state, static_cast<unsigned char>(c));
      }
    }
  }
};

inline constexpr byte_action_table kByteAction{};

// Stage 2: linear tape builder over stage-1 event positions. Grammar
// transitions come from a single state/byte action table; current state and
// element count stay in registers and nested container parents live in a
// reusable thread-local stack. Any failure returns false so the legacy path
// can reproduce exact diagnostics.
class fast_stage2 {
 public:
  fast_stage2(std::string_view input,
              const engine::format::parse_options& options,
              const std::uint32_t* events, std::size_t event_count,
              const std::uint32_t* closes, std::size_t close_count,
              std::vector<token>& tape) noexcept
      : data_(input.data()),
        size_(input.size()),
        events_(events),
        event_count_(event_count),
        closes_(closes),
        close_count_(close_count),
        max_depth_(options.max_depth),
        tape_(tape) {}

  bool run() {
    const char* const data = data_;
    const std::size_t size = size_;
    const std::uint32_t* const events = events_;
    const std::uint32_t* const closes = closes_;
    const std::size_t close_count = close_count_;
    const std::uint32_t event_limit =
        static_cast<std::uint32_t>(event_count_);
    // Every token consumes one event, so the event count is a safe capacity
    // upper bound and lets the loop store tokens directly through out_.
    tape_.resize(static_cast<std::size_t>(event_limit) + 16);
    out_ = tape_.data();
    written_ = 0;
    static thread_local fast_frame frames[engine::format::hard_max_depth + 2];
    fast_frame* const frame_stack = frames;
    std::uint32_t state = kRootExpect;
    std::uint32_t count = 0;
    std::uint32_t container_index = 0;
    std::size_t depth = 0;
    std::uint32_t i = 0;
    std::uint32_t close_cursor = 0;
    while (i < event_limit) {
      const std::uint32_t entry = events[i];
      const std::uint32_t pos = entry & kPositionMask;
      const char c = data[pos];
      if (c == '"') {
        if (close_cursor >= close_count) {
          return finish(false);
        }
        const std::uint32_t close_pos = closes[close_cursor++];
        ++i;
        const std::uint32_t action = kStringAction.values[state];
        if (action == kActionInvalid) {
          return finish(false);
        }
        state = action & 0xFFU;
        if ((action & kActionCount) != 0) {
          ++count;
        }
        const bool escaped = (entry & kEscapedFlag) != 0;
        if (escaped) {
          if (!validate_string_span(data, pos, close_pos + 1)) {
            return finish(false);
          }
        }
        const token_kind kind =
            escaped ? token_kind::string_escaped : token_kind::string;
        push(pos, close_pos + 1, kind);
        continue;
      }
      const std::uint16_t action =
          kByteAction.values[state][static_cast<unsigned char>(c)];
      if (action < 0x10U) {
        state = action;
        ++i;
        continue;
      }
      if (action == kActionInvalid) {
        return finish(false);
      }
      if (action < 0x300U) {
        const std::uint32_t next = action & 0x0FU;
        const bool object = action >= 0x200U;
        ++count;
        if (depth + 1 > max_depth_) {
          return finish(false);
        }
        fast_frame& parent = frame_stack[depth];
        parent.tape_index = container_index;
        parent.count = count;
        parent.state = next;
        ++depth;
        state = next;
        const std::uint32_t tape_index = written_;
        push(pos, pos, object ? token_kind::object : token_kind::array);
        container_index = tape_index;
        count = 0;
        state = object ? kObjectFirst : kArrayFirst;
        ++i;
        continue;
      }
      if (action < 0x400U) {
        token& container = out_[container_index];
        container.end = pos + 1;
        container.subtree_end = written_;
        container.count = count;
        --depth;
        const fast_frame& parent = frame_stack[depth];
        state = parent.state;
        count = parent.count;
        container_index = parent.tape_index;
        ++i;
        continue;
      }
      std::uint32_t end = i + 1 < event_limit
                              ? (events[i + 1] & kPositionMask)
                              : static_cast<std::uint32_t>(size);
      while (end > pos && is_json_whitespace(data[end - 1])) {
        --end;
      }
      token_kind kind = token_kind::null_value;
      if (!classify_scalar_fast(
              data + pos, static_cast<std::size_t>(end - pos),
              size - pos, kind)) {
        return finish(false);
      }
      state = action & 0x0FU;
      ++count;
      push(pos, end, kind);
      ++i;
    }
    if (depth != 0 || state != kRootDone) {
      return finish(false);
    }
    return finish(true);
  }

 private:
  bool finish(bool ok) {
    tape_.resize(written_);
    return ok;
  }

  [[gnu::always_inline]] inline void push(std::uint32_t begin,
                                          std::uint32_t end,
                                          token_kind kind) {
    out_[written_++] = token{begin, end, 0, 0, kind};
  }

  [[gnu::noinline]] static bool validate_string_span(const char* data,
                                                      std::uint32_t begin,
                                                      std::uint32_t end) {
    const std::string_view body{
        data + begin + 1,
        static_cast<std::size_t>(end - begin) - 2};
    // Raw UTF-8 bytes were validated by stage 1 when enabled; escaped strings
    // still require strict escape and surrogate validation.
    return validate_string_body_fast(body, false);
  }

  const char* data_;
  std::size_t size_;
  const std::uint32_t* events_;
  std::size_t event_count_;
  const std::uint32_t* closes_;
  std::size_t close_count_;
  std::size_t max_depth_;
  std::vector<token>& tape_;
  token* out_ = nullptr;
  std::uint32_t written_ = 0;
};

inline bool run_fast_scan(std::string_view input,
                          const engine::format::parse_options& options,
                          std::vector<token>& tape) {
  static thread_local std::vector<std::uint32_t> event_storage;
  static thread_local std::vector<std::uint32_t> close_storage;
  const std::size_t event_hint = input.size() / 2 + 256;
  if (event_storage.size() < event_hint) {
    event_storage.resize(event_hint);
  }
  const std::size_t close_hint = input.size() / 8 + 128;
  if (close_storage.size() < close_hint) {
    close_storage.resize(close_hint);
  }
  stage1_indexer stage1{input.data(), input.size(), event_storage,
                        close_storage, options.validate_utf8};
  if (!stage1.run()) {
    constexpr std::size_t kRetainLimitFail = std::size_t{1} << 20;
    if (event_storage.capacity() > kRetainLimitFail) {
      std::vector<std::uint32_t>().swap(event_storage);
    }
    if (close_storage.capacity() > kRetainLimitFail) {
      std::vector<std::uint32_t>().swap(close_storage);
    }
    return false;
  }
  const std::size_t event_count = stage1.count();
  tape.reserve(event_count + 16);
  fast_stage2 stage2{input, options, stage1.events(), event_count,
                     stage1.closes(), stage1.close_count(), tape};
  const bool ok = stage2.run();
  constexpr std::size_t kRetainLimit = std::size_t{1} << 20;
  if (event_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(event_storage);
  }
  if (close_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(close_storage);
  }
  return ok;
}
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
    return false;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  if (validate_utf8) {
    reflect::sanitize::runtime::check_escape_decode_witness(
        std::string_view{out}.substr(original_size),
        reflect::sanitize::runtime::site_scanner_decode_string);
  }
#endif
  return true;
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  static_assert(static_cast<std::uint8_t>(token_kind::object) ==
                    static_cast<std::uint8_t>(
                        reflect::sanitize::core::tape_kind::object),
                "scanner and sanitize tape kinds must agree");
  const auto verify_tape_witness =
      [&input, &options, &effective](const std::vector<token>& tokens) {
        if (options.allow_trailing) {
          return;
        }
        std::vector<reflect::sanitize::core::tape_token> witness;
        witness.reserve(tokens.size());
        for (const token& entry : tokens) {
          witness.push_back(reflect::sanitize::core::tape_token{
              entry.begin, entry.end, entry.subtree_end, entry.count,
              static_cast<reflect::sanitize::core::tape_kind>(
                  static_cast<std::uint8_t>(entry.kind))});
        }
        reflect::sanitize::runtime::check_tape_witness(
            std::span<const reflect::sanitize::core::tape_token>{witness},
            input, effective.max_depth,
            reflect::sanitize::runtime::site_scanner_tape_build);
      };
#endif
  std::vector<token> tape;
  const bool fast_eligible =
      input.size() <= detail::kMaxFastInput && !options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject;
  if (fast_eligible && input.size() <= detail::kTinyInputLimit) {
    token tiny_tokens[detail::kTinyInputLimit];
    std::size_t tiny_count = 0;
    if (detail::build_tiny_tokens(input, effective, tiny_tokens,
                                  tiny_count)) {
      structural_index result;
      result.tokens_.assign(tiny_tokens, tiny_tokens + tiny_count);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      verify_tape_witness(result.tokens_);
#endif
      return result;
    }
  } else if (fast_eligible) {
    if (detail::run_fast_scan(input, effective, tape)) {
      structural_index result;
      result.tokens_ = std::move(tape);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      verify_tape_witness(result.tokens_);
#endif
      return result;
    }
    tape.clear();
  }
  std::vector<detail::raw_token> raw;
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    verify_tape_witness(result.tokens_);
#endif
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  verify_tape_witness(result.tokens_);
#endif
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
