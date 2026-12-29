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

#include <immintrin.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

module reflect.simd;

import :common;
import :sse2;

namespace reflect::simd::detail {

// SSE2 baseline classifier: four 16-byte lanes per 64-byte block.
REFLECT_NOINLINE block_masks classify_block_sse2(const char* data) noexcept {
  const __m128i zero = _mm_setzero_si128();
  const __m128i sp_space = _mm_set1_epi8(' ');
  const __m128i sp_tab = _mm_set1_epi8('\t');
  const __m128i sp_nl = _mm_set1_epi8('\n');
  const __m128i sp_cr = _mm_set1_epi8('\r');
  const __m128i st_comma = _mm_set1_epi8(',');
  const __m128i st_colon = _mm_set1_epi8(':');
  const __m128i st_lbracket = _mm_set1_epi8('[');
  const __m128i st_rbracket = _mm_set1_epi8(']');
  const __m128i st_lbrace = _mm_set1_epi8('{');
  const __m128i st_rbrace = _mm_set1_epi8('}');
  const __m128i ch_quote = _mm_set1_epi8('"');
  const __m128i ch_backslash = _mm_set1_epi8('\\');
  const __m128i ctrl_limit = _mm_set1_epi8(0x1F);
  const __m128i digit_low = _mm_set1_epi8('0' - 1);
  const __m128i digit_high = _mm_set1_epi8('9' + 1);

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 16) {
    const __m128i v =
        _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + offset));

    __m128i whitespace = _mm_cmpeq_epi8(v, sp_space);
    whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_tab));
    whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_nl));
    whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_cr));

    __m128i structural = _mm_cmpeq_epi8(v, st_comma);
    structural = _mm_or_si128(structural, _mm_cmpeq_epi8(v, st_colon));
    structural = _mm_or_si128(structural, _mm_cmpeq_epi8(v, st_lbracket));
    structural = _mm_or_si128(structural, _mm_cmpeq_epi8(v, st_rbracket));
    structural = _mm_or_si128(structural, _mm_cmpeq_epi8(v, st_lbrace));
    structural = _mm_or_si128(structural, _mm_cmpeq_epi8(v, st_rbrace));

    const __m128i quote = _mm_cmpeq_epi8(v, ch_quote);
    const __m128i backslash = _mm_cmpeq_epi8(v, ch_backslash);
    const __m128i control =
        _mm_cmpeq_epi8(_mm_subs_epu8(v, ctrl_limit), zero);
    const __m128i non_ascii = _mm_cmpgt_epi8(zero, v);
    const __m128i digits = _mm_and_si128(_mm_cmpgt_epi8(v, digit_low),
                                         _mm_cmplt_epi8(v, digit_high));

    const unsigned int shift = static_cast<unsigned int>(offset);
    const auto to_u64 = [shift](__m128i value) noexcept -> std::uint64_t {
      const unsigned int bits =
          static_cast<unsigned int>(_mm_movemask_epi8(value)) & 0xFFFFU;
      return static_cast<std::uint64_t>(bits) << shift;
    };

    masks.whitespace |= to_u64(whitespace);
    masks.structural |= to_u64(structural);
    masks.quote |= to_u64(quote);
    masks.backslash |= to_u64(backslash);
    masks.control |= to_u64(control);
    masks.non_ascii |= to_u64(non_ascii);
    masks.digits |= to_u64(digits);
  }
  return masks;
}

// Scans for the first byte outside the plain ASCII range 0x20..0x7F, except
// quote and backslash, using four 16-byte lanes per block.
REFLECT_NOINLINE std::size_t scan_plain_run_sse2(std::string_view text,
                                                  std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m128i lower_limit = _mm_set1_epi8(0x1F);
  const __m128i quote_char = _mm_set1_epi8('"');
  const __m128i backslash_char = _mm_set1_epi8('\\');

  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 16) {
      const __m128i v = _mm_loadu_si128(
          reinterpret_cast<const __m128i*>(data + pos + offset));
      // Signed compare accepts exactly 0x20..0x7F (non-ASCII is negative).
      const __m128i plain = _mm_cmpgt_epi8(v, lower_limit);
      const __m128i quote = _mm_cmpeq_epi8(v, quote_char);
      const __m128i backslash = _mm_cmpeq_epi8(v, backslash_char);
      const __m128i allowed =
          _mm_andnot_si128(backslash, _mm_andnot_si128(quote, plain));
      const std::uint32_t bad =
          (~static_cast<std::uint32_t>(_mm_movemask_epi8(allowed))) & 0xFFFFU;
      stop |= static_cast<std::uint64_t>(bad)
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
REFLECT_NOINLINE std::uint64_t escape_block_mask_sse2(
    const char* data, bool escape_non_ascii) noexcept {
  const __m128i zero = _mm_setzero_si128();
  const __m128i ctrl_limit = _mm_set1_epi8(0x1F);
  const __m128i quote_char = _mm_set1_epi8('"');
  const __m128i backslash_char = _mm_set1_epi8('\\');
  std::uint64_t mask = 0;
  for (std::size_t offset = 0; offset < 64; offset += 16) {
    const __m128i v = _mm_loadu_si128(
        reinterpret_cast<const __m128i*>(data + offset));
    const __m128i control =
        _mm_cmpeq_epi8(_mm_subs_epu8(v, ctrl_limit), zero);
    const __m128i quote = _mm_cmpeq_epi8(v, quote_char);
    const __m128i backslash = _mm_cmpeq_epi8(v, backslash_char);
    std::uint32_t bits = static_cast<std::uint32_t>(
                             _mm_movemask_epi8(_mm_or_si128(
                                 _mm_or_si128(control, quote), backslash))) &
                         0xFFFFU;
    if (escape_non_ascii) {
      bits |= static_cast<std::uint32_t>(_mm_movemask_epi8(v)) & 0xFFFFU;
    }
    mask |= static_cast<std::uint64_t>(bits)
            << static_cast<unsigned int>(offset);
  }
  return mask;
}

// Scans for the first string-escape byte using four 16-byte lanes per block.
REFLECT_NOINLINE std::size_t scan_escape_run_sse2(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m128i zero = _mm_setzero_si128();
  const __m128i ctrl_limit = _mm_set1_epi8(0x1F);
  const __m128i quote_char = _mm_set1_epi8('"');
  const __m128i backslash_char = _mm_set1_epi8('\\');
  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 16) {
      const __m128i v = _mm_loadu_si128(
          reinterpret_cast<const __m128i*>(data + pos + offset));
      const __m128i control =
          _mm_cmpeq_epi8(_mm_subs_epu8(v, ctrl_limit), zero);
      const __m128i quote = _mm_cmpeq_epi8(v, quote_char);
      const __m128i backslash = _mm_cmpeq_epi8(v, backslash_char);
      std::uint32_t bits = static_cast<std::uint32_t>(
                               _mm_movemask_epi8(_mm_or_si128(
                                   _mm_or_si128(control, quote),
                                   backslash))) &
                           0xFFFFU;
      if (escape_non_ascii) {
        bits |= static_cast<std::uint32_t>(_mm_movemask_epi8(v)) & 0xFFFFU;
      }
      stop |= static_cast<std::uint64_t>(bits)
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

// Skips the four whitespace bytes using four 16-byte lanes per block.
REFLECT_NOINLINE std::size_t skip_whitespace_sse2(std::string_view text,
                                                   std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m128i sp_space = _mm_set1_epi8(' ');
  const __m128i sp_tab = _mm_set1_epi8('\t');
  const __m128i sp_nl = _mm_set1_epi8('\n');
  const __m128i sp_cr = _mm_set1_epi8('\r');

  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 16) {
      const __m128i v = _mm_loadu_si128(
          reinterpret_cast<const __m128i*>(data + pos + offset));
      __m128i whitespace = _mm_cmpeq_epi8(v, sp_space);
      whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_tab));
      whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_nl));
      whitespace = _mm_or_si128(whitespace, _mm_cmpeq_epi8(v, sp_cr));
      const std::uint32_t bad =
          (~static_cast<std::uint32_t>(_mm_movemask_epi8(whitespace))) &
          0xFFFFU;
      stop |= static_cast<std::uint64_t>(bad)
              << static_cast<unsigned int>(offset);
    }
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

}  // namespace reflect::simd::detail
