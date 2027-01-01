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
#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_USED [[gnu::used]]
#define REFLECT_COLD_SECTION [[gnu::section(".text.cold")]]
#else
#define REFLECT_USED
#define REFLECT_COLD_SECTION
#endif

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

// Small whitespace-only documents are rejected before any scanner or model
// setup. The diagnostic matches the scanner's end-of-input error exactly.
inline bool tiny_whitespace_only(std::string_view input) noexcept {
  if (input.empty()) {
    return true;
  }
  const char first = input.front();
  if (first != ' ' && first != '\t' && first != '\n' && first != '\r') {
    return false;
  }
  if (input.size() > 128U) {
    return false;
  }
  for (const char byte : input) {
    if (byte != ' ' && byte != '\t' && byte != '\n' && byte != '\r') {
      return false;
    }
  }
  return true;
}

[[nodiscard]] inline std::unexpected<engine::error> tiny_whitespace_error(
    std::string_view input) {
  engine::error error;
  error.offset = input.size();
  error.message = "unexpected end of input";
  error.code = engine::error_code::unexpected_eof;
  engine::locate_error(input, error);
  return std::unexpected<engine::error>{std::move(error)};
}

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

  REFLECT_ALWAYS_INLINE static int compare(std::string_view left,
                                           std::string_view right) noexcept {
    const std::size_t common =
        left.size() < right.size() ? left.size() : right.size();
    if (common != 0) {
      const unsigned char first_left =
          static_cast<unsigned char>(left[0]);
      const unsigned char first_right =
          static_cast<unsigned char>(right[0]);
      if (first_left != first_right) {
        return first_left < first_right ? -1 : 1;
      }
      if (common <= 16U) {
        for (std::size_t i = 1; i < common; ++i) {
          const unsigned char byte_left =
              static_cast<unsigned char>(left[i]);
          const unsigned char byte_right =
              static_cast<unsigned char>(right[i]);
          if (byte_left != byte_right) {
            return byte_left < byte_right ? -1 : 1;
          }
        }
      } else {
        const int result = std::memcmp(left.data(), right.data(), common);
        if (result != 0) {
          return result < 0 ? -1 : 1;
        }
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

template <class Output>
inline void append_unicode_escape(Output& out, std::uint32_t unit) {
  out.append("\\u", 2U);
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

REFLECT_ALWAYS_INLINE void canonical_copy_bytes(char* destination,
                                                const char* source,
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

class canonical_output {
 public:
  canonical_output(char* begin, char* end) noexcept
      : begin_(begin), cursor_(begin), end_(end) {}

  REFLECT_ALWAYS_INLINE void push_back(char value) noexcept {
    *cursor_++ = value;
  }

  REFLECT_ALWAYS_INLINE void append(const char* data,
                                    std::size_t length) noexcept {
    if (length != 0U) {
      canonical_copy_bytes(cursor_, data, length);
      cursor_ += length;
    }
  }

  void append(std::string_view text) noexcept {
    append(text.data(), text.size());
  }

  char* mark() const noexcept { return cursor_; }
  void reset(char* position) noexcept { cursor_ = position; }
  std::size_t size() const noexcept {
    return static_cast<std::size_t>(cursor_ - begin_);
  }
  std::size_t capacity() const noexcept {
    return static_cast<std::size_t>(end_ - begin_);
  }

 private:
  char* begin_;
  char* cursor_;
  char* end_;
};

inline bool canonical_plain_byte(unsigned char byte,
                                 bool ascii_only) noexcept {
  if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
    return false;
  }
  return !ascii_only || byte < 0x80U;
}

// Returns the high bit of each lane that needs scalar handling: control
// (< 0x20), backslash, optionally quote, and optionally non-ASCII bytes. The
// lowest set bit is exact; borrow may set later bits after it.
inline std::uint64_t canonical_special_high_bits(
    std::uint64_t word, bool quote_special, bool non_ascii_special) noexcept {
  constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
  constexpr std::uint64_t kOnes = 0x0101010101010101ULL;
  constexpr std::uint64_t kSpaces = 0x2020202020202020ULL;
  constexpr std::uint64_t kQuoteBytes = 0x2222222222222222ULL;
  constexpr std::uint64_t kBackslashBytes = 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t control = (word - kSpaces) & ~word & kHigh;
  const std::uint64_t slashed = word ^ kBackslashBytes;
  const std::uint64_t backslash =
      (slashed - kOnes) & ~slashed & kHigh;
  std::uint64_t special = control | backslash;
  if (quote_special) {
    const std::uint64_t quoted = word ^ kQuoteBytes;
    special |= (quoted - kOnes) & ~quoted & kHigh;
  }
  if (non_ascii_special) {
    special |= word & kHigh;
  }
  return special;
}

template <class Output>
REFLECT_ALWAYS_INLINE void append_utf8_codepoint(Output& out,
                                                 std::uint32_t codepoint) {
  if (codepoint <= 0x7FU) {
    out.push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else if (codepoint <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
    out.push_back(
        static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
    out.push_back(
        static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
    out.push_back(
        static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  }
}

struct canonical_hex_table_type {
  std::int8_t values[256];
};

inline constexpr canonical_hex_table_type canonical_hex_table = []() {
  canonical_hex_table_type table{};
  for (int i = 0; i < 256; ++i) {
    table.values[i] = -1;
  }
  for (int i = 0; i < 10; ++i) {
    table.values[static_cast<std::size_t>('0' + i)] =
        static_cast<std::int8_t>(i);
  }
  for (int i = 0; i < 6; ++i) {
    table.values[static_cast<std::size_t>('a' + i)] =
        static_cast<std::int8_t>(10 + i);
    table.values[static_cast<std::size_t>('A' + i)] =
        static_cast<std::int8_t>(10 + i);
  }
  return table;
}();

REFLECT_ALWAYS_INLINE bool parse_canonical_hex4(
    const char* data, std::size_t size, std::size_t& cursor,
    std::uint32_t& unit) noexcept {
  if (cursor + 4U > size) {
    return false;
  }
  const int d0 = canonical_hex_table.values[
      static_cast<unsigned char>(data[cursor])];
  const int d1 = canonical_hex_table.values[
      static_cast<unsigned char>(data[cursor + 1U])];
  const int d2 = canonical_hex_table.values[
      static_cast<unsigned char>(data[cursor + 2U])];
  const int d3 = canonical_hex_table.values[
      static_cast<unsigned char>(data[cursor + 3U])];
  if ((d0 | d1 | d2 | d3) < 0) {
    return false;
  }
  unit = (static_cast<std::uint32_t>(d0) << 12U) |
         (static_cast<std::uint32_t>(d1) << 8U) |
         (static_cast<std::uint32_t>(d2) << 4U) |
         static_cast<std::uint32_t>(d3);
  cursor += 4U;
  return true;
}

template <class Output>
inline void append_canonical_escape_byte(Output& out,
                                         unsigned char byte) {
  switch (byte) {
    case 0x22U:
      out.append("\\\"", 2U);
      break;
    case 0x5CU:
      out.append("\\\\", 2U);
      break;
    case 0x08U:
      out.append("\\b", 2U);
      break;
    case 0x0CU:
      out.append("\\f", 2U);
      break;
    case 0x0AU:
      out.append("\\n", 2U);
      break;
    case 0x0DU:
      out.append("\\r", 2U);
      break;
    case 0x09U:
      out.append("\\t", 2U);
      break;
    default:
      append_unicode_escape(out, byte);
      break;
  }
}

template <class Output>
REFLECT_ALWAYS_INLINE void append_canonical_codepoint(Output& out,
                                                      std::uint32_t codepoint,
                                                      bool ascii_only) {
  if (codepoint < 0x80U) {
    if (codepoint < 0x20U || codepoint == 0x22U ||
        codepoint == 0x5CU) {
      append_canonical_escape_byte(out,
                                   static_cast<unsigned char>(codepoint));
    } else {
      out.push_back(static_cast<char>(codepoint));
    }
    return;
  }
  if (!ascii_only) {
    append_utf8_codepoint(out, codepoint);
    return;
  }
  if (codepoint <= 0xFFFFU) {
    append_unicode_escape(out, codepoint);
    return;
  }
  const std::uint32_t adjusted = codepoint - 0x10000U;
  append_unicode_escape(out, 0xD800U + (adjusted >> 10U));
  append_unicode_escape(out, 0xDC00U + (adjusted & 0x3FFU));
}

template <class Output>
inline void append_canonical_string(Output& out, std::string_view text,
                                    bool ascii_only) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  out.push_back('"');
  std::size_t pos = 0;
  std::size_t run = 0;
  while (pos < size) {
    while (pos + 8U <= size) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(data + pos);
      const std::uint64_t special =
          canonical_special_high_bits(word, true, ascii_only);
      if (special == 0U) {
        pos += 8U;
        continue;
      }
      pos += static_cast<std::size_t>(std::countr_zero(special)) / 8U;
      break;
    }
    if (pos >= size) {
      break;
    }
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (canonical_plain_byte(byte, ascii_only)) {
      ++pos;
      continue;
    }
    if (pos > run) {
      out.append(data + run, pos - run);
    }
    if (byte < 0x80U) {
      append_canonical_escape_byte(out, byte);
      ++pos;
      run = pos;
      continue;
    }
    std::size_t length = 0;
    const std::uint32_t codepoint = decode_utf8(text, pos, length);
    if (codepoint == 0U) {
      append_unicode_escape(out, byte);
      ++pos;
      run = pos;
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
    run = pos;
  }
  if (run < size) {
    out.append(data + run, size - run);
  }
  out.push_back('"');
}

template <class Output>
REFLECT_ALWAYS_INLINE bool append_canonical_escape_transform(
    Output& out, const char* data, std::size_t size, std::size_t& pos,
    std::size_t& run) noexcept {
  if (data[pos + 1U] == '/') {
    if (pos > run) {
      out.append(data + run, pos - run);
    }
    out.push_back('/');
    pos += 2U;
    run = pos;
    return true;
  }
  std::size_t cursor = pos + 2U;
  std::uint32_t unit = 0;
  if (!parse_canonical_hex4(data, size, cursor, unit)) {
    return false;
  }
  std::uint32_t codepoint = unit;
  if (unit >= 0xD800U && unit <= 0xDBFFU) {
    if (cursor + 6U > size || data[cursor] != '\\' ||
        data[cursor + 1U] != 'u') {
      return false;
    }
    cursor += 2U;
    std::uint32_t low = 0;
    if (!parse_canonical_hex4(data, size, cursor, low)) {
      return false;
    }
    if (low < 0xDC00U || low > 0xDFFFU) {
      return false;
    }
    codepoint = 0x10000U + ((unit - 0xD800U) << 10U) + (low - 0xDC00U);
  } else if (unit >= 0xDC00U && unit <= 0xDFFFU) {
    return false;
  }
  if (pos > run) {
    out.append(data + run, pos - run);
  }
  append_canonical_codepoint(out, codepoint, false);
  pos = cursor;
  run = pos;
  return true;
}

template <class Output>
REFLECT_ALWAYS_INLINE bool append_canonical_escaped_utf8_body(
    Output& out, std::string_view token) noexcept {
  const char* const data = token.data() + 1;
  const std::size_t size = token.size() - 2U;
  constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
  constexpr std::uint64_t kOnes = 0x0101010101010101ULL;
  constexpr std::uint64_t kBackslashBytes = 0x5C5C5C5C5C5C5C5CULL;
  std::size_t pos = 0;
  std::size_t run = 0;
  bool opened = false;
  const auto flush_prefix = [&](std::size_t end) {
    if (!opened) {
      out.push_back('"');
      opened = true;
    }
    if (end > run) {
      out.append(data + run, end - run);
    }
    run = end;
  };
  while (pos + 9U <= size) {
    const std::uint64_t word =
        reflect::simd::detail::load_u64_le(data + pos);
    const std::uint64_t slashed = word ^ kBackslashBytes;
    const std::uint64_t backslash =
        (slashed - kOnes) & ~slashed & kHigh;
    if (backslash == 0U) {
      pos += 8U;
      continue;
    }
    pos += static_cast<std::size_t>(std::countr_zero(backslash)) / 8U;
    const char escaped = data[pos + 1U];
    if (escaped != '/' && escaped != 'u') {
      pos += 2U;
      continue;
    }
    flush_prefix(pos);
    if (!append_canonical_escape_transform(out, data, size, pos, run)) {
      return false;
    }
  }
  while (pos < size) {
    if (data[pos] != '\\') {
      ++pos;
      continue;
    }
    if (pos + 1U >= size) {
      return false;
    }
    const char escaped = data[pos + 1U];
    if (escaped != '/' && escaped != 'u') {
      pos += 2U;
      continue;
    }
    flush_prefix(pos);
    if (!append_canonical_escape_transform(out, data, size, pos, run)) {
      return false;
    }
  }
  if (!opened) {
    out.append(token.data(), token.size());
    return true;
  }
  if (run < size) {
    out.append(data + run, size - run);
  }
  out.push_back('"');
  return true;
}

template <class Output>
inline bool append_canonical_escaped_body(Output& out,
                                          std::string_view body,
                                          bool ascii_only) noexcept {
  const char* const data = body.data();
  const std::size_t size = body.size();
  out.push_back('"');
  std::size_t pos = 0;
  std::size_t run = 0;
  while (pos < size) {
    while (pos + 8U <= size) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(data + pos);
      const std::uint64_t special =
          canonical_special_high_bits(word, true, ascii_only);
      if (special == 0U) {
        pos += 8U;
        continue;
      }
      pos += static_cast<std::size_t>(std::countr_zero(special)) / 8U;
      break;
    }
    if (pos >= size) {
      break;
    }
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte >= 0x20U && byte != 0x22U && byte != 0x5CU &&
        (!ascii_only || byte < 0x80U)) {
      ++pos;
      continue;
    }
    if (byte == 0x5CU) {
      if (pos + 1U >= size) {
        return false;
      }
      const char escaped = data[pos + 1U];
      switch (escaped) {
        case '"':
        case '\\':
        case 'b':
        case 'f':
        case 'n':
        case 'r':
        case 't':
          pos += 2U;
          continue;
        case '/':
          if (pos > run) {
            out.append(data + run, pos - run);
          }
          out.push_back('/');
          pos += 2U;
          run = pos;
          continue;
        case 'u': {
          std::size_t cursor = pos + 2U;
          std::uint32_t unit = 0;
          if (!parse_canonical_hex4(data, size, cursor, unit)) {
            return false;
          }
          std::uint32_t codepoint = unit;
          if (unit >= 0xD800U && unit <= 0xDBFFU) {
            if (cursor + 6U > size || data[cursor] != '\\' ||
                data[cursor + 1U] != 'u') {
              return false;
            }
            cursor += 2U;
            std::uint32_t low = 0;
            if (!parse_canonical_hex4(data, size, cursor, low)) {
              return false;
            }
            if (low < 0xDC00U || low > 0xDFFFU) {
              return false;
            }
            codepoint = 0x10000U + ((unit - 0xD800U) << 10U) +
                        (low - 0xDC00U);
          } else if (unit >= 0xDC00U && unit <= 0xDFFFU) {
            return false;
          }
          if (pos > run) {
            out.append(data + run, pos - run);
          }
          append_canonical_codepoint(out, codepoint, ascii_only);
          pos = cursor;
          run = pos;
          continue;
        }
        default:
          return false;
      }
    }
    if (byte < 0x20U) {
      return false;
    }
    if (byte == 0x22U) {
      if (pos > run) {
        out.append(data + run, pos - run);
      }
      out.append("\\\"", 2U);
      ++pos;
      run = pos;
      continue;
    }
    std::size_t length = 0;
    const std::uint32_t codepoint = decode_utf8(body, pos, length);
    if (codepoint == 0U) {
      return false;
    }
    if (ascii_only) {
      if (pos > run) {
        out.append(data + run, pos - run);
      }
      append_canonical_codepoint(out, codepoint, true);
      pos += length;
      run = pos;
      continue;
    }
    pos += length;
  }
  if (run < size) {
    out.append(data + run, size - run);
  }
  out.push_back('"');
  return true;
}

inline bool decode_escaped_body(std::string_view body, std::string& out) {
  const char* const data = body.data();
  const std::size_t size = body.size();
  std::size_t pos = 0;
  std::size_t run = 0;
  while (pos < size) {
    while (pos + 8U <= size) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(data + pos);
      const std::uint64_t special =
          canonical_special_high_bits(word, false, true);
      if (special == 0U) {
        pos += 8U;
        continue;
      }
      pos += static_cast<std::size_t>(std::countr_zero(special)) / 8U;
      break;
    }
    if (pos >= size) {
      break;
    }
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte >= 0x20U && byte < 0x80U && byte != 0x5CU) {
      ++pos;
      continue;
    }
    if (byte == 0x5CU) {
      if (pos + 1U >= size) {
        return false;
      }
      if (pos > run) {
        out.append(data + run, pos - run);
      }
      const char escaped = data[pos + 1U];
      switch (escaped) {
        case '"':
          out.push_back('"');
          break;
        case '\\':
          out.push_back('\\');
          break;
        case '/':
          out.push_back('/');
          break;
        case 'b':
          out.push_back('\b');
          break;
        case 'f':
          out.push_back('\f');
          break;
        case 'n':
          out.push_back('\n');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'u': {
          std::size_t cursor = pos + 2U;
          std::uint32_t unit = 0;
          if (!parse_canonical_hex4(data, size, cursor, unit)) {
            return false;
          }
          std::uint32_t codepoint = unit;
          if (unit >= 0xD800U && unit <= 0xDBFFU) {
            if (cursor + 6U > size || data[cursor] != '\\' ||
                data[cursor + 1U] != 'u') {
              return false;
            }
            cursor += 2U;
            std::uint32_t low = 0;
            if (!parse_canonical_hex4(data, size, cursor, low)) {
              return false;
            }
            if (low < 0xDC00U || low > 0xDFFFU) {
              return false;
            }
            codepoint = 0x10000U + ((unit - 0xD800U) << 10U) +
                        (low - 0xDC00U);
          } else if (unit >= 0xDC00U && unit <= 0xDFFFU) {
            return false;
          }
          append_utf8_codepoint(out, codepoint);
          pos = cursor;
          run = pos;
          continue;
        }
        default:
          return false;
      }
      pos += 2U;
      run = pos;
      continue;
    }
    if (byte < 0x20U) {
      return false;
    }
    std::size_t length = 0;
    const std::uint32_t codepoint = decode_utf8(body, pos, length);
    if (codepoint == 0U) {
      return false;
    }
    pos += length;
  }
  if (run < size) {
    out.append(data + run, size - run);
  }
  return true;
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
template <class Output>
inline bool normalize_number(std::string_view lexeme, Output& out) {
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
      char buffer[32];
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
    char buffer[64];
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

REFLECT_USED inline bool validate_numbers(std::string_view input,
                                             const scanner::structural_index& index,
                                             engine::error& error) {
  std::string scratch;
  for (const scanner::token& item : index.tokens()) {
    if (item.kind != scanner::token_kind::number) {
      continue;
    }
    scratch.clear();
    const std::string_view lexeme = input.substr(
        item.begin, static_cast<std::size_t>(item.end - item.begin));
    if (!normalize_number(lexeme, scratch)) {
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
  if (decode_escaped_body(body, out)) {
    return true;
  }
  out.clear();
  return scanner::decode_string(body, static_cast<std::size_t>(item.begin) + 1,
                                out, error);
}

struct member_entry {
  std::size_t key_index = 0;
  std::size_t value_index = 0;
  std::size_t decoded_offset = 0;
  std::size_t decoded_size = 0;
  std::string_view raw_key;
  std::uint32_t original = 0;
  bool escaped = false;
};

// Reusable per-writer member storage. Nested objects append after their
// parent's entries and release back to their checkpoint after emission, so a
// single allocation serves the whole document. Escaped keys decode into one
// side arena indexed by offset instead of embedding a string per member.
class member_scratch {
 public:
  struct checkpoint {
    std::size_t entries = 0;
    std::size_t decoded_size = 0;
  };

  checkpoint mark() const noexcept {
    return checkpoint{entries_.size(), decoded_.size()};
  }

  void release(checkpoint saved) noexcept {
    entries_.resize(saved.entries);
    decoded_.resize(saved.decoded_size);
  }

  std::size_t size() const noexcept { return entries_.size(); }

  member_entry& at(std::size_t index) noexcept { return entries_[index]; }

  const member_entry& at(std::size_t index) const noexcept {
    return entries_[index];
  }

  void append(member_entry entry) { entries_.push_back(entry); }

  std::string_view key_of(const member_entry& entry) const noexcept {
    if (!entry.escaped) {
      return entry.raw_key;
    }
    if (entry.decoded_size == 0) {
      return {};
    }
    return std::string_view{decoded_.data() + entry.decoded_offset,
                            entry.decoded_size};
  }

  void store_decoded(member_entry& entry, std::string_view text) {
    entry.decoded_offset = decoded_.size();
    entry.decoded_size = text.size();
    decoded_.append(text);
  }

  void sort_range(std::size_t begin, std::size_t end) {
    const std::size_t count = end - begin;
    if (count < 2U) {
      return;
    }
    if (count <= 16U) {
      for (std::size_t i = begin + 1U; i < end; ++i) {
        member_entry entry = entries_[i];
        std::size_t cursor = i;
        while (cursor > begin) {
          const member_entry& previous = entries_[cursor - 1U];
          const int order =
              byte_less::compare(key_of(previous), key_of(entry));
          if (order < 0 ||
              (order == 0 && previous.original <= entry.original)) {
            break;
          }
          entries_[cursor] = previous;
          --cursor;
        }
        entries_[cursor] = entry;
      }
      return;
    }
    std::sort(
        entries_.begin() + static_cast<std::ptrdiff_t>(begin),
        entries_.begin() + static_cast<std::ptrdiff_t>(end),
        [this](const member_entry& left, const member_entry& right) {
          const int order = byte_less::compare(key_of(left), key_of(right));
          if (order != 0) {
            return order < 0;
          }
          return left.original < right.original;
        });
  }

 private:
  std::vector<member_entry> entries_;
  std::string decoded_;
};

class member_scope {
 public:
  explicit member_scope(member_scratch& scratch) noexcept
      : scratch_(scratch), saved_(scratch.mark()) {}
  member_scope(const member_scope&) = delete;
  member_scope& operator=(const member_scope&) = delete;
  REFLECT_ALWAYS_INLINE ~member_scope() { scratch_.release(saved_); }

  std::size_t begin() const noexcept { return saved_.entries; }

 private:
  member_scratch& scratch_;
  member_scratch::checkpoint saved_;
};

REFLECT_NOINLINE REFLECT_COLD_SECTION inline bool number_cannot_overflow(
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
    return true;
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
      static_cast<std::int64_t>(first_significant) + exponent;
  return order <= 307;
}


class canonical_writer {
 public:
  canonical_writer(std::string_view input,
                   const scanner::structural_index& index,
                   const canonical_options& options)
      : input_(input), tokens_(index.tokens().data()), options_(options) {}

  engine::result<std::string> run() {
    const std::size_t input_size = input_.size();
    const std::size_t capacity = options_.ascii_only
                                    ? input_size * 4U + 256U
                                    : input_size * 2U + 256U;
    std::string out;
    engine::error error;
    bool failed = false;
    out.resize_and_overwrite(
        capacity, [&](char* data, std::size_t size) -> std::size_t {
          canonical_output buffer(data, data + size);
          if (!emit_value(0, buffer, error)) {
            failed = true;
            return 0;
          }
          return buffer.size();
        });
    if (failed) {
      return std::unexpected<engine::error>{std::move(error)};
    }
    if (number_error_) {
      engine::error range_error{
          number_error_offset_, "number out of range",
          engine::error_code::number_out_of_range};
      engine::locate_error(input_, range_error);
      return std::unexpected<engine::error>{std::move(range_error)};
    }
    return out;
  }

 private:
  bool fail(std::size_t offset, engine::error_code code, const char* message,
            engine::error& error) const {
    error = engine::error{offset, message, code};
    engine::locate_error(input_, error);
    return false;
  }

  void record_number_error(std::size_t offset) noexcept {
    if (!number_error_ || offset < number_error_offset_) {
      number_error_ = true;
      number_error_offset_ = offset;
    }
  }

  REFLECT_NOINLINE void validate_subtree_numbers(std::size_t begin) noexcept {
    const std::size_t end =
        tokens_[begin].is_container() ? tokens_[begin].subtree_end
                                      : begin + 1U;
    for (std::size_t index = begin; index < end; ++index) {
      const scanner::token& item = tokens_[index];
      if (item.kind != scanner::token_kind::number) {
        continue;
      }
      const std::string_view lexeme(
          input_.data() + item.begin,
          static_cast<std::size_t>(item.end - item.begin));
      const std::size_t start =
          !lexeme.empty() && lexeme[0] == '-' ? 1U : 0U;
      if (lexeme.size() - start <= 18U && start < lexeme.size()) {
        bool digits = true;
        for (std::size_t i = start; i < lexeme.size(); ++i) {
          if (lexeme[i] < '0' || lexeme[i] > '9') {
            digits = false;
            break;
          }
        }
        if (digits) {
          continue;
        }
      }
      if (number_cannot_overflow(lexeme)) {
        continue;
      }
      scratch_.clear();
      if (!normalize_number(lexeme, scratch_)) {
        record_number_error(item.begin);
      }
    }
  }

  REFLECT_ALWAYS_INLINE bool emit_string(
      const scanner::token& item, canonical_output& out,
      engine::error& error) {
    if (item.kind == scanner::token_kind::string) {
      if (!options_.ascii_only) {
        out.append(input_.data() + item.begin,
                   static_cast<std::size_t>(item.end - item.begin));
        return true;
      }
      const std::string_view body(
          input_.data() + item.begin + 1,
          static_cast<std::size_t>(item.end - item.begin - 2));
      append_canonical_string(out, body, true);
      return true;
    }
    const std::string_view token(
        input_.data() + item.begin,
        static_cast<std::size_t>(item.end - item.begin));
    const std::string_view body(token.data() + 1, token.size() - 2U);
    char* const output_mark = out.mark();
    const bool ok = options_.ascii_only
                        ? append_canonical_escaped_body(out, body, true)
                        : append_canonical_escaped_utf8_body(out, token);
    if (!ok) {
      out.reset(output_mark);
      if (!decode_token_string(input_, item, scratch_, error)) {
        return false;
      }
      append_canonical_string(out, scratch_, options_.ascii_only);
    }
    return true;
  }

  REFLECT_ALWAYS_INLINE bool emit_number(
      const scanner::token& item, canonical_output& out) {
    const std::string_view lexeme(
        input_.data() + item.begin,
        static_cast<std::size_t>(item.end - item.begin));
    if (lexeme.size() <= 18U) {
      const std::size_t start =
          !lexeme.empty() && lexeme[0] == '-' ? 1U : 0U;
      if (start < lexeme.size()) {
        bool digits = true;
        for (std::size_t i = start; i < lexeme.size(); ++i) {
          if (lexeme[i] < '0' || lexeme[i] > '9') {
            digits = false;
            break;
          }
        }
        if (digits &&
            !(start == 1U && lexeme.size() == 2U && lexeme[1] == '0')) {
          out.append(lexeme.data(), lexeme.size());
          return true;
        }
      }
    }
    char* const mark = out.mark();
    if (!normalize_number(lexeme, out)) {
      out.reset(mark);
      record_number_error(item.begin);
    }
    return true;
  }

  REFLECT_ALWAYS_INLINE bool emit_value(
      std::size_t token_index, canonical_output& out, engine::error& error) {
    const scanner::token& item = tokens_[token_index];
    switch (item.kind) {
      case scanner::token_kind::null_value:
        out.append("null", 4U);
        return true;
      case scanner::token_kind::true_value:
        out.append("true", 4U);
        return true;
      case scanner::token_kind::false_value:
        out.append("false", 5U);
        return true;
      case scanner::token_kind::number:
        return emit_number(item, out);
      case scanner::token_kind::string:
        if (!options_.ascii_only) {
          out.append(input_.data() + item.begin,
                     static_cast<std::size_t>(item.end - item.begin));
          return true;
        }
        return emit_string(item, out, error);
      case scanner::token_kind::string_escaped:
        return emit_string(item, out, error);
      case scanner::token_kind::array:
      case scanner::token_kind::object:
        return emit_container(token_index, item, out, error);
      default:
        break;
    }
    return fail(item.begin, engine::error_code::syntax, "invalid token",
                error);
  }

  bool emit_container(std::size_t token_index, const scanner::token& item,
                      canonical_output& out, engine::error& error) {
    if (item.kind == scanner::token_kind::array) {
      out.push_back('[');
      std::size_t cursor = token_index + 1;
      for (std::uint32_t i = 0; i < item.count; ++i) {
        if (i != 0U) {
          out.push_back(',');
        }
        if (!emit_value(cursor, out, error)) {
          return false;
        }
        const scanner::token& child = tokens_[cursor];
        const bool child_container =
            child.kind == scanner::token_kind::array ||
            child.kind == scanner::token_kind::object;
        cursor = child_container ? child.subtree_end : cursor + 1;
      }
      out.push_back(']');
      return true;
    }
    constexpr std::size_t kFastMembers = 8U;
    struct small_member {
      const char* key_data;
      std::uint32_t key_length;
      std::uint32_t value_index;
      std::uint32_t original;
      unsigned char first_byte;
    };
    const std::size_t count = item.count;
    bool fast = count != 0 && count <= kFastMembers;
    small_member small[kFastMembers];
    if (fast) {
      std::size_t small_cursor = token_index + 1;
      for (std::size_t i = 0; i < count; ++i) {
        const scanner::token& key_token = tokens_[small_cursor];
        if (key_token.kind == scanner::token_kind::string_escaped) {
          fast = false;
          break;
        }
        const std::size_t value_index = small_cursor + 1;
        const std::uint32_t key_length =
            key_token.end - key_token.begin - 2U;
        const char* const key_data =
            input_.data() + key_token.begin + 1;
        small[i] = small_member{
            key_data, key_length, static_cast<std::uint32_t>(value_index),
            static_cast<std::uint32_t>(i),
            key_length == 0U
                ? static_cast<unsigned char>(0)
                : static_cast<unsigned char>(key_data[0])};
        const scanner::token& value_token = tokens_[value_index];
        const bool value_container =
            value_token.kind == scanner::token_kind::array ||
            value_token.kind == scanner::token_kind::object;
        small_cursor = value_container ? value_token.subtree_end
                                       : value_index + 1;
      }
    }
    if (fast) {
      const auto compare_small = [&](const small_member& left,
                                     const small_member& right) noexcept {
        if (left.first_byte != right.first_byte) {
          return left.first_byte < right.first_byte ? -1 : 1;
        }
        return byte_less::compare(
            std::string_view(left.key_data, left.key_length),
            std::string_view(right.key_data, right.key_length));
      };
      unsigned char order[kFastMembers];
      for (std::size_t i = 0; i < count; ++i) {
        order[i] = static_cast<unsigned char>(i);
      }
      for (std::size_t i = 1; i < count; ++i) {
        const unsigned char current = order[i];
        std::size_t sort_cursor = i;
        while (sort_cursor > 0) {
          const unsigned char previous = order[sort_cursor - 1U];
          const int comparison =
              compare_small(small[previous], small[current]);
          if (comparison < 0 ||
              (comparison == 0 &&
               small[previous].original <= small[current].original)) {
            break;
          }
          order[sort_cursor] = previous;
          --sort_cursor;
        }
        order[sort_cursor] = current;
      }
      out.push_back('{');
      bool first = true;
      std::size_t position = 0;
      while (position < count) {
        std::size_t group_end = position + 1;
        const unsigned char selected_slot = order[position];
        while (group_end < count &&
               compare_small(small[selected_slot],
                             small[order[group_end]]) == 0) {
          ++group_end;
        }
        const std::size_t selected_index =
            options_.duplicates ==
                    engine::format::duplicate_keys::first_wins
                ? position
                : group_end - 1;
        if (group_end - position > 1U) {
          for (std::size_t skip = position; skip < group_end; ++skip) {
            if (skip != selected_index) {
              validate_subtree_numbers(small[order[skip]].value_index);
            }
          }
        }
        const small_member& selected = small[order[selected_index]];
        if (!first) {
          out.push_back(',');
        }
        first = false;
        if (!options_.ascii_only) {
          out.append(selected.key_data - 1,
                     static_cast<std::size_t>(selected.key_length) + 2U);
        } else {
          append_canonical_string(
              out,
              std::string_view(selected.key_data,
                               static_cast<std::size_t>(selected.key_length)),
              true);
        }
        out.push_back(':');
        if (!emit_value(selected.value_index, out, error)) {
          return false;
        }
        position = group_end;
      }
      out.push_back('}');
      return true;
    }
    member_scope scope{members_};
    const std::size_t base = scope.begin();
    std::size_t cursor = token_index + 1;
    for (std::uint32_t i = 0; i < item.count; ++i) {
      const scanner::token& key_token = tokens_[cursor];
      const std::size_t value_index = cursor + 1;
      member_entry entry;
      entry.key_index = cursor;
      entry.value_index = value_index;
      entry.original = i;
      entry.raw_key = input_.substr(
          key_token.begin + 1,
          static_cast<std::size_t>(key_token.end - key_token.begin - 2));
      if (key_token.kind == scanner::token_kind::string_escaped) {
        entry.escaped = true;
        if (!decode_token_string(input_, key_token, scratch_, error)) {
          return false;
        }
        members_.store_decoded(entry, scratch_);
      }
      members_.append(entry);
      const scanner::token& value_token = tokens_[value_index];
      const bool value_container =
          value_token.kind == scanner::token_kind::array ||
          value_token.kind == scanner::token_kind::object;
      cursor = value_container ? value_token.subtree_end : value_index + 1;
    }
    members_.sort_range(base, base + item.count);
    out.push_back('{');
    bool first = true;
    std::size_t position = 0;
    while (position < item.count) {
      std::size_t group_end = position + 1;
      while (group_end < item.count &&
             byte_less::compare(
                 members_.key_of(members_.at(base + position)),
                 members_.key_of(members_.at(base + group_end))) == 0) {
        ++group_end;
      }
      const std::size_t selected_index =
          options_.duplicates ==
                  engine::format::duplicate_keys::first_wins
              ? position
              : group_end - 1;
      if (group_end - position > 1U) {
        for (std::size_t skip = position; skip < group_end; ++skip) {
          if (skip != selected_index) {
            validate_subtree_numbers(
                members_.at(base + skip).value_index);
          }
        }
      }
      const member_entry& selected = members_.at(base + selected_index);
      const std::size_t value_index = selected.value_index;
      if (!first) {
        out.push_back(',');
      }
      first = false;
      if (!selected.escaped && !options_.ascii_only) {
        const scanner::token& key_token = tokens_[selected.key_index];
        out.append(
            input_.data() + key_token.begin,
            static_cast<std::size_t>(key_token.end - key_token.begin));
      } else {
        append_canonical_string(out, members_.key_of(selected),
                                options_.ascii_only);
      }
      out.push_back(':');
      if (!emit_value(value_index, out, error)) {
        return false;
      }
      position = group_end;
    }
    out.push_back('}');
    return true;
  }

  std::string_view input_;
  const scanner::token* tokens_;
  canonical_options options_;
  std::string scratch_;
  member_scratch members_;
  bool number_error_ = false;
  std::size_t number_error_offset_ = 0;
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
  char buffer[24];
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
    char buffer[16];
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
  char buffer[16];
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
    if (input_.size() > 15U) {
      target_.reserve(input_.size() + input_.size() / 2 + 64);
    }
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
        member_scope scope{members_};
        const std::size_t base = scope.begin();
        std::size_t cursor = token_index + 1;
        for (std::uint32_t i = 0; i < item.count; ++i) {
          const scanner::token& key_token = index_.at(cursor);
          const std::size_t value_index = cursor + 1;
          member_entry entry;
          entry.key_index = cursor;
          entry.value_index = value_index;
          entry.original = i;
          entry.raw_key = input_.substr(
              key_token.begin + 1,
              static_cast<std::size_t>(key_token.end - key_token.begin - 2));
          if (key_token.kind == scanner::token_kind::string_escaped) {
            entry.escaped = true;
            engine::error ignored;
            static_cast<void>(
                decode_token_string(input_, key_token, scratch_, ignored));
            members_.store_decoded(entry, scratch_);
          }
          members_.append(entry);
          const scanner::token& value_token = index_.at(value_index);
          cursor = value_token.is_container() ? value_token.subtree_end
                                              : value_index + 1;
        }
        members_.sort_range(base, base + item.count);
        for (std::size_t i = 0; i < item.count; ++i) {
          if (i != 0U) {
            out_.put(',');
          }
          newline_indent(depth + 1);
          const std::size_t key_index = members_.at(base + i).key_index;
          const std::size_t value_index = members_.at(base + i).value_index;
          append_raw(index_.at(key_index));
          out_.write(": ", 2U);
          emit(value_index, depth + 1);
        }
        newline_indent(depth);
        out_.put('}');
        return;
      }
    }
  }

  std::string_view input_;
  const scanner::structural_index& index_;
  pretty_options options_;
  std::string target_;
  compact_buffer out_;
  std::string scratch_;
  member_scratch members_;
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
      std::string scratch;
      out_.put('[');
      bool wrote = false;
      const auto append_array = [&](const engine::value& array) {
        reflect::json::stringify_to(scratch, array);
        if (scratch.size() > 2U) {
          if (wrote) {
            out_.put(',');
          }
          out_.write(scratch.data() + 1U, scratch.size() - 2U);
          wrote = true;
        }
      };
      append_array(left);
      append_array(right);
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

inline constexpr std::uint32_t shape_none = ~std::uint32_t{0};

struct shape_field {
  std::string_view key;
  std::uint32_t node = shape_none;
  bool required = false;
  bool seen = false;
};

struct shape_node {
  shape_kind kind = shape_kind::null_value;
  std::uint32_t items = shape_none;
  std::vector<shape_field> fields;
};

struct shape_tree {
  shape_tree() { nodes.reserve(16); }

  std::uint32_t add(shape_kind kind) {
    nodes.push_back(shape_node{kind, shape_none, {}});
    return static_cast<std::uint32_t>(nodes.size() - 1);
  }

  std::vector<shape_node> nodes;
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

struct shape_lookup {
  std::size_t index = 0;
  bool found = false;
};

[[nodiscard]] inline shape_lookup find_shape_field(
    const std::vector<shape_field>& fields, std::string_view key) noexcept {
  std::size_t low = 0;
  std::size_t high = fields.size();
  while (low < high) {
    const std::size_t middle = low + ((high - low) / 2);
    if (byte_less::compare(fields[middle].key, key) < 0) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  const bool found =
      low < fields.size() && byte_less::compare(fields[low].key, key) == 0;
  return shape_lookup{low, found};
}

inline std::uint32_t infer_shape(shape_tree& tree, const engine::value& input);

// Merges the shape of input into target directly, matching the join of
// infer_shape(input) with target without constructing an intermediate tree.
inline void merge_shape_into(shape_tree& tree, std::uint32_t target_index,
                             const engine::value& input) {
  const shape_kind incoming = shape_kind_of(input);
  const shape_kind target_kind = tree.nodes[target_index].kind;
  if (target_kind != incoming) {
    const bool widen =
        (target_kind == shape_kind::integer &&
         incoming == shape_kind::number) ||
        (target_kind == shape_kind::number &&
         incoming == shape_kind::integer);
    shape_node& target = tree.nodes[target_index];
    target.kind = widen ? shape_kind::number : shape_kind::mixed;
    target.items = shape_none;
    target.fields.clear();
    return;
  }
  if (target_kind == shape_kind::array) {
    if (input.size() == 0) {
      return;
    }
    if (tree.nodes[target_index].items == shape_none) {
      const std::uint32_t items = infer_shape(tree, input[0]);
      tree.nodes[target_index].items = items;
      for (std::size_t i = 1; i < input.size(); ++i) {
        merge_shape_into(tree, tree.nodes[target_index].items, input[i]);
      }
      return;
    }
    const std::uint32_t items = tree.nodes[target_index].items;
    for (std::size_t i = 0; i < input.size(); ++i) {
      merge_shape_into(tree, items, input[i]);
    }
    return;
  }
  if (target_kind == shape_kind::object) {
    bool track_required = false;
    for (const shape_field& field : tree.nodes[target_index].fields) {
      if (field.required) {
        track_required = true;
        break;
      }
    }
    for (std::size_t i = 0; i < input.size(); ++i) {
      const std::string_view key = input.key_at(i);
      const shape_lookup lookup =
          find_shape_field(tree.nodes[target_index].fields, key);
      if (lookup.found) {
        shape_field& field = tree.nodes[target_index].fields[lookup.index];
        if (track_required && field.required) {
          field.seen = true;
        }
        const std::uint32_t child = field.node;
        merge_shape_into(tree, child, input[i]);
      } else {
        const std::uint32_t child = infer_shape(tree, input[i]);
        std::vector<shape_field>& fields = tree.nodes[target_index].fields;
        fields.insert(
            fields.begin() + static_cast<std::ptrdiff_t>(lookup.index),
            shape_field{key, child, false, false});
      }
    }
    if (track_required) {
      for (shape_field& field : tree.nodes[target_index].fields) {
        if (field.seen) {
          field.seen = false;
        } else if (field.required) {
          field.required = false;
        }
      }
    }
  }
}

inline std::uint32_t infer_shape(shape_tree& tree, const engine::value& input) {
  const std::uint32_t index = tree.add(shape_kind_of(input));
  switch (input.type()) {
    case engine::kind::null_value:
    case engine::kind::boolean:
    case engine::kind::integer:
    case engine::kind::floating:
    case engine::kind::string:
      return index;
    case engine::kind::array: {
      if (input.size() != 0) {
        const std::uint32_t items = infer_shape(tree, input[0]);
        tree.nodes[index].items = items;
        for (std::size_t i = 1; i < input.size(); ++i) {
          merge_shape_into(tree, tree.nodes[index].items, input[i]);
        }
      }
      return index;
    }
    case engine::kind::object: {
      tree.nodes[index].fields.reserve(input.size());
      for (std::size_t i = 0; i < input.size(); ++i) {
        const std::string_view key = input.key_at(i);
        const std::uint32_t child = infer_shape(tree, input[i]);
        tree.nodes[index].fields.push_back(
            shape_field{key, child, true, false});
      }
      std::vector<shape_field>& fields = tree.nodes[index].fields;
      std::sort(fields.begin(), fields.end(),
                [](const shape_field& left, const shape_field& right) {
                  return byte_less::compare(left.key, right.key) < 0;
                });
      return index;
    }
  }
  tree.nodes[index].kind = shape_kind::mixed;
  return index;
}

inline void append_shape(std::string& out, const shape_tree& tree,
                         std::uint32_t index) {
  const shape_node& node = tree.nodes[index];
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
  if (node.kind == shape_kind::array && node.items != shape_none) {
    out += ",\"items\":";
    append_shape(out, tree, node.items);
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
      append_shape(out, tree, field.node);
    }
    out += "},\"required\":[";
    first = true;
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

// Copies the bytes selected by a keep mask in order, preserving relative
// byte order. Runs of kept bytes are copied as contiguous ranges so string
// contents are moved in bulk while whitespace outside strings is dropped.
inline void minify_copy_masked(minify_state& state, const char* data,
                               std::uint64_t keep,
                               std::size_t length) noexcept {
  while (keep != 0) {
    const std::size_t start =
        static_cast<std::size_t>(std::countr_zero(keep));
    const std::uint64_t shifted = keep >> start;
    const std::size_t run =
        shifted == ~std::uint64_t{0}
            ? 64
            : static_cast<std::size_t>(std::countr_zero(~shifted));
    const std::size_t available = length - start;
    const std::size_t count = run < available ? run : available;
    minify_copy(state, data + start, count);
    if (count == available) {
      return;
    }
    keep &= ~low_bits_mask(start + count);
  }
}

// Compact one classified block (up to 64 bytes) of an already-validated JSON
// document. Outside strings only JSON whitespace is dropped; inside strings
// every byte is copied verbatim. Unescaped quotes are paired across blocks
// with a prefix XOR over the block mask, and escaped bytes are consumed as
// pairs with the same SWAR scan as minify_update_state, matching the scalar
// state machine exactly.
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
  std::uint64_t carry = state.pending_escape ? std::uint64_t{1} : 0;
  const std::uint64_t escaped =
      minify_escaped_chars(backslash, carry, length);
  state.pending_escape = (carry & 1U) != 0;
  const std::uint64_t unescaped_quotes = quote & ~escaped;
  std::uint64_t inside = unescaped_quotes;
  inside ^= inside << 1U;
  inside ^= inside << 2U;
  inside ^= inside << 4U;
  inside ^= inside << 8U;
  inside ^= inside << 16U;
  inside ^= inside << 32U;
  inside <<= 1U;
  if (state.in_string) {
    inside = ~inside;
  }
  const std::uint64_t keep = (inside | ~whitespace) & all;
  if (keep == all) {
    minify_copy(state, data, length);
  } else {
    minify_copy_masked(state, data, keep, length);
  }
  if ((static_cast<unsigned>(std::popcount(unescaped_quotes)) & 1U) != 0) {
    state.in_string = !state.in_string;
  }
}

inline std::size_t minify_into_buffer(std::string_view input, char* dst) {
  detail::minify_state state;
  state.dst = dst;
  std::size_t position = 0;
  constexpr std::size_t kBatchBlocks = 8;
  constexpr std::size_t kBatchBytes = kBatchBlocks * 64;
  simd::block_masks batch[kBatchBlocks];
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
}

REFLECT_NOINLINE inline std::string minify_validated_small(
    std::string_view input) {
  constexpr std::size_t kSmallOutputLimit = 512U;
  char output[kSmallOutputLimit];
  const std::size_t written = minify_into_buffer(input, output);
  return std::string(output, written);
}

inline std::string minify_validated(std::string_view input) {
  constexpr std::size_t kSmallOutputLimit = 512U;
  if (input.size() <= kSmallOutputLimit) {
    return minify_validated_small(input);
  }
  std::string out(input.size(), '\0');
  const std::size_t written = minify_into_buffer(input, out.data());
  out.resize(written);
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

// Fast overflow screen for the validation pass: only decimal magnitudes above
// 1e308 can fail normalization, so ordinary integers and decimals avoid the
// from_chars/to_chars round trip. Kept after the writers so canonical and
// pretty code layout is unchanged.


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
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
  engine::result<scanner::structural_index> index = scanner::build(input);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  return detail::minify_validated(input);
}

inline engine::result<std::string> pretty(std::string_view input,
                                          const pretty_options& options) {
  if (options.indent > max_pretty_indent) {
    return std::unexpected<engine::error>{engine::error{
        0, "indent exceeds maximum supported value",
        engine::error_code::out_of_range, 0, 0}};
  }
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
  engine::result<scanner::structural_index> index = scanner::build(input);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  detail::pretty_writer writer{input, *index, options};
  return writer.run();
}

inline engine::result<std::string> canonical(std::string_view input,
                                             const canonical_options& options) {
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
  engine::format::parse_options parse_options;
  parse_options.duplicates = options.duplicates;
  engine::result<scanner::structural_index> index =
      scanner::build(input, parse_options);
  if (!index) {
    return std::unexpected<engine::error>{std::move(index.error())};
  }
  detail::canonical_writer writer{input, *index, options};
  return writer.run();
}

inline engine::result<std::string> prune(std::string_view input,
                                         const prune_options& options) {
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
  engine::result<engine::document> parsed = parser::parse(input);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  if (!detail::prune_changes(parsed->root(), options)) {
    return reflect::json::stringify(*parsed);
  }
  std::string out;
  if (input.size() > 32U) {
    out.reserve(input.size() + 64);
  }
  detail::compact_buffer buffer{out};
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
  detail::compact_buffer buffer{out};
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
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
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
  if (detail::tiny_whitespace_only(input)) {
    return detail::tiny_whitespace_error(input);
  }
  engine::result<engine::document> parsed = parser::parse(input);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  detail::shape_tree tree;
  const std::uint32_t root = detail::infer_shape(tree, parsed->root());
  std::string out;
  detail::append_shape(out, tree, root);
  return out;
}

}  // namespace reflect::json::clean
