module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

export module reflect.simd:swar;

export import :common;

export namespace reflect::simd {

// Straightforward byte-at-a-time classifier used as an independent reference
// and as a safe fallback for hosts without wider SIMD support.
inline block_masks classify_block_reference(const char* data) noexcept {
  block_masks masks;
  for (std::size_t i = 0; i < 64; ++i) {
    const unsigned char byte = static_cast<unsigned char>(data[i]);
    const std::uint64_t bit = std::uint64_t{1} << i;
    if (byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r') {
      masks.whitespace |= bit;
    }
    if (byte == ',' || byte == ':' || byte == '[' || byte == ']' ||
        byte == '{' || byte == '}') {
      masks.structural |= bit;
    }
    if (byte == '"') {
      masks.quote |= bit;
    }
    if (byte == '\\') {
      masks.backslash |= bit;
    }
    if (byte < 0x20U) {
      masks.control |= bit;
    }
    if (byte >= 0x80U) {
      masks.non_ascii |= bit;
    }
    if (byte >= '0' && byte <= '9') {
      masks.digits |= bit;
    }
  }
  return masks;
}

namespace detail {

namespace swar_detail {

inline constexpr std::uint64_t kLow7 = 0x7F7F7F7F7F7F7F7FULL;
inline constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
inline constexpr std::uint64_t kHighNibbles = 0xF0F0F0F0F0F0F0F0ULL;
inline constexpr std::uint64_t kLowNibbles = 0x0F0F0F0F0F0F0F0FULL;
inline constexpr std::uint64_t kSplat01 = 0x0101010101010101ULL;
inline constexpr std::uint64_t kSix = 0x0606060606060606ULL;
inline constexpr std::uint64_t kBit4 = 0x1010101010101010ULL;
inline constexpr std::uint64_t kGather = 0x0002040810204081ULL;
inline constexpr std::uint64_t kTop3 = 0xE0E0E0E0E0E0E0E0ULL;

// Returns 0x80 in each byte whose value is zero, and zero elsewhere. The
// intermediate additions never carry across byte lanes because bit 7 is
// cleared before adding 0x7F.
inline constexpr std::uint64_t zero_high_bits(std::uint64_t value) noexcept {
  return ~(((value & kLow7) + kLow7) | value | kLow7);
}

inline constexpr std::uint64_t splat(unsigned char byte) noexcept {
  return static_cast<std::uint64_t>(byte) * kSplat01;
}

inline constexpr std::uint64_t equal_high_bits(std::uint64_t value,
                                               std::uint64_t pattern) noexcept {
  return zero_high_bits(value ^ pattern);
}

inline constexpr std::uint64_t compress_high_bits(std::uint64_t mask) noexcept {
  return ((mask * kGather) >> 56) & 0xFFU;
}

inline constexpr std::uint64_t digit_high_bits(std::uint64_t value) noexcept {
  const std::uint64_t high = value & kHighNibbles;
  const std::uint64_t low = value & kLowNibbles;
  const std::uint64_t high_ok = equal_high_bits(high, splat(0x30U));
  const std::uint64_t low_bad = ((low + kSix) & kBit4) << 3;
  return high_ok & ~low_bad & kHigh;
}

inline constexpr std::uint64_t control_high_bits(std::uint64_t value) noexcept {
  return zero_high_bits(value & kTop3);
}

inline constexpr std::uint64_t non_ascii_high_bits(std::uint64_t value) noexcept {
  return value & kHigh;
}

}  // namespace swar_detail

// Portable word-at-a-time classifier: eight 8-byte words per 64-byte block.
// All masks are exact for every byte value 0..255.
[[gnu::noinline]] block_masks classify_block_swar(const char* data) noexcept {
  using namespace swar_detail;
  const std::uint64_t ws_space = splat(' ');
  const std::uint64_t ws_tab = splat('\t');
  const std::uint64_t ws_nl = splat('\n');
  const std::uint64_t ws_cr = splat('\r');
  const std::uint64_t st_comma = splat(',');
  const std::uint64_t st_colon = splat(':');
  const std::uint64_t st_lbracket = splat('[');
  const std::uint64_t st_rbracket = splat(']');
  const std::uint64_t st_lbrace = splat('{');
  const std::uint64_t st_rbrace = splat('}');
  const std::uint64_t ch_quote = splat('"');
  const std::uint64_t ch_backslash = splat('\\');

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 8) {
    const std::uint64_t word = load_u64_le(data + offset);

    const std::uint64_t whitespace =
        equal_high_bits(word, ws_space) | equal_high_bits(word, ws_tab) |
        equal_high_bits(word, ws_nl) | equal_high_bits(word, ws_cr);
    const std::uint64_t structural =
        equal_high_bits(word, st_comma) | equal_high_bits(word, st_colon) |
        equal_high_bits(word, st_lbracket) |
        equal_high_bits(word, st_rbracket) | equal_high_bits(word, st_lbrace) |
        equal_high_bits(word, st_rbrace);
    const std::uint64_t quote = equal_high_bits(word, ch_quote);
    const std::uint64_t backslash = equal_high_bits(word, ch_backslash);
    const std::uint64_t control = control_high_bits(word);
    const std::uint64_t non_ascii = non_ascii_high_bits(word);
    const std::uint64_t digits = digit_high_bits(word);

    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |= compress_high_bits(whitespace) << shift;
    masks.structural |= compress_high_bits(structural) << shift;
    masks.quote |= compress_high_bits(quote) << shift;
    masks.backslash |= compress_high_bits(backslash) << shift;
    masks.control |= compress_high_bits(control) << shift;
    masks.non_ascii |= compress_high_bits(non_ascii) << shift;
    masks.digits |= compress_high_bits(digits) << shift;
  }
  return masks;
}

// Word-at-a-time scan for the first byte outside the plain ASCII range
// 0x20..0x7F, except quote and backslash.
[[gnu::noinline]] std::size_t scan_plain_run_swar(std::string_view text,
                                                   std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const std::uint64_t ch_quote = swar_detail::splat('"');
  const std::uint64_t ch_backslash = swar_detail::splat('\\');
  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 8) {
      const std::uint64_t word = load_u64_le(data + pos + offset);
      const std::uint64_t special =
          swar_detail::equal_high_bits(word, ch_quote) |
          swar_detail::equal_high_bits(word, ch_backslash) |
          swar_detail::control_high_bits(word) |
          swar_detail::non_ascii_high_bits(word);
      stop |= swar_detail::compress_high_bits(special)
              << static_cast<unsigned int>(offset);
    }
    if (stop != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(stop));
    }
    pos += 64;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
      return pos;
    }
    ++pos;
  }
  return size;
}

// Returns a 64-bit mask marking string-escape bytes in one block: control
// bytes (< 0x20), '"' and '\\', plus bytes >= 0x80 when escape_non_ascii is
// true.
[[gnu::noinline]] std::uint64_t escape_block_mask_swar(
    const char* data, bool escape_non_ascii) noexcept {
  using namespace swar_detail;
  const std::uint64_t ch_quote = splat('"');
  const std::uint64_t ch_backslash = splat('\\');
  const std::uint64_t non_ascii_mask =
      escape_non_ascii ? kHigh : std::uint64_t{0};
  std::uint64_t mask = 0;
  for (std::size_t offset = 0; offset < 64; offset += 8) {
    const std::uint64_t word = load_u64_le(data + offset);
    const std::uint64_t special =
        equal_high_bits(word, ch_quote) |
        equal_high_bits(word, ch_backslash) | control_high_bits(word) |
        (word & non_ascii_mask);
    mask |= compress_high_bits(special)
            << static_cast<unsigned int>(offset);
  }
  return mask;
}

// Word-at-a-time scan for the first string-escape byte. Bytes >= 0x80 only stop
// the scan when escape_non_ascii is true; otherwise they pass through.
[[gnu::noinline]] std::size_t scan_escape_run_swar(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const std::uint64_t ch_quote = swar_detail::splat('"');
  const std::uint64_t ch_backslash = swar_detail::splat('\\');
  const std::uint64_t non_ascii_mask =
      escape_non_ascii ? swar_detail::kHigh : std::uint64_t{0};
  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 8) {
      const std::uint64_t word = load_u64_le(data + pos + offset);
      const std::uint64_t special =
          swar_detail::equal_high_bits(word, ch_quote) |
          swar_detail::equal_high_bits(word, ch_backslash) |
          swar_detail::control_high_bits(word) |
          (word & non_ascii_mask);
      stop |= swar_detail::compress_high_bits(special)
              << static_cast<unsigned int>(offset);
    }
    if (stop != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(stop));
    }
    pos += 64;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte == '"' || byte == '\\' ||
        (escape_non_ascii && byte >= 0x80U)) {
      return pos;
    }
    ++pos;
  }
  return size;
}

// Word-at-a-time skip over the four whitespace bytes.
[[gnu::noinline]] std::size_t skip_whitespace_swar(std::string_view text,
                                                   std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const std::uint64_t ws_space = swar_detail::splat(' ');
  const std::uint64_t ws_tab = swar_detail::splat('\t');
  const std::uint64_t ws_nl = swar_detail::splat('\n');
  const std::uint64_t ws_cr = swar_detail::splat('\r');
  while (size - pos >= 64) {
    std::uint64_t whitespace = 0;
    for (std::size_t offset = 0; offset < 64; offset += 8) {
      const std::uint64_t word = load_u64_le(data + pos + offset);
      const std::uint64_t match =
          swar_detail::equal_high_bits(word, ws_space) |
          swar_detail::equal_high_bits(word, ws_tab) |
          swar_detail::equal_high_bits(word, ws_nl) |
          swar_detail::equal_high_bits(word, ws_cr);
      whitespace |= swar_detail::compress_high_bits(match)
                    << static_cast<unsigned int>(offset);
    }
    const std::uint64_t stop = ~whitespace;
    if (stop != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(stop));
    }
    pos += 64;
  }
  while (pos < size) {
    const char ch = data[pos];
    if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
      break;
    }
    ++pos;
  }
  return pos;
}

}  // namespace detail

}  // namespace reflect::simd
