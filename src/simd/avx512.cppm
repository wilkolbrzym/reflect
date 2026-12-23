module;

#include <immintrin.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

export module reflect.simd:avx512;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_AVX512 __attribute__((target("avx512f,avx512bw")))
#else
#define REFLECT_SIMD_TARGET_AVX512
#endif

export namespace reflect::simd::detail {

// Nibble lookup tables indexed by the low nibble of each input byte and
// replicated across the 128-bit lanes by vpshufb. Non-members hold a
// sentinel that cannot equal an input byte. The structural table stores the
// uppercase form so '[' and ']' can share entries with '{' and '}' after the
// input is ORed with 0x20.
alignas(16) inline constexpr std::uint8_t kAvx512WhitespaceTable[16] = {
    ' ',  0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, '\t', '\n', 0xFF, 0xFF, '\r', 0xFF, 0xFF,
};

alignas(16) inline constexpr std::uint8_t kAvx512StructuralTable[16] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ':', '{', ',', '}', 0, 0,
};

alignas(16) inline constexpr std::uint8_t kAvx512QuoteBackslashTable[16] = {
    0xFF, 0xFF, '"',  0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, '\\', 0xFF, 0xFF, 0xFF,
};

// AVX-512BW classifier: one 64-byte vector with mask-register comparisons.
// Whitespace and structural bytes use single nibble table lookups; quote,
// backslash, control, non-ASCII, and digits are derived directly into
// k-masks.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 block_masks
classify_block_avx512(const char* data) noexcept {
  const __m512i v = _mm512_loadu_si512(data);
  const __m512i ws_table = _mm512_broadcast_i32x4(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kAvx512WhitespaceTable)));
  const __m512i struct_table = _mm512_broadcast_i32x4(
      _mm_load_si128(
          reinterpret_cast<const __m128i*>(kAvx512StructuralTable)));
  const __m512i ch_quote = _mm512_set1_epi8('"');
  const __m512i ch_backslash = _mm512_set1_epi8('\\');
  const __m512i ctrl_limit = _mm512_set1_epi8(0x20);
  const __m512i ascii_zero = _mm512_set1_epi8('0');
  const __m512i digit_limit = _mm512_set1_epi8(9);

  // Whitespace: the lookup echoes the input byte for the four whitespace
  // bytes and a sentinel for every other byte.
  const __mmask64 ws = _mm512_cmpeq_epi8_mask(
      v, _mm512_shuffle_epi8(ws_table, v));

  // Structural: OR 0x20 folds '['/'{' and ']'/'}' into single table entries.
  // Reject the two control bytes that collide with ',' (0x0C) and ':' (0x1A).
  const __m512i curlified = _mm512_or_si512(v, _mm512_set1_epi8(0x20));
  const __mmask64 structural_raw = _mm512_cmpeq_epi8_mask(
      curlified, _mm512_shuffle_epi8(struct_table, v));
  const __mmask64 control =
      _mm512_cmp_epu8_mask(v, ctrl_limit, _MM_CMPINT_LT);
  const __mmask64 digits = _mm512_cmple_epu8_mask(
      _mm512_sub_epi8(v, ascii_zero), digit_limit);

  block_masks masks;
  masks.whitespace = static_cast<std::uint64_t>(ws);
  masks.structural =
      static_cast<std::uint64_t>(static_cast<std::uint64_t>(structural_raw) &
                                 ~static_cast<std::uint64_t>(control));
  masks.quote = static_cast<std::uint64_t>(
      _mm512_cmpeq_epi8_mask(v, ch_quote));
  masks.backslash = static_cast<std::uint64_t>(
      _mm512_cmpeq_epi8_mask(v, ch_backslash));
  masks.control = static_cast<std::uint64_t>(control);
  masks.non_ascii = static_cast<std::uint64_t>(_mm512_movepi8_mask(v));
  masks.digits = static_cast<std::uint64_t>(digits);
  return masks;
}

// Scans for the first byte outside the plain ASCII range 0x20..0x7F, except
// quote and backslash. The delimiter lookup folds quote and backslash into a
// single vpshufb + compare; k-mask logic finds the first blocked byte.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 std::size_t
scan_plain_run_avx512(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m512i lower_limit = _mm512_set1_epi8(0x1F);
  const __m512i delimiters = _mm512_broadcast_i32x4(_mm_load_si128(
      reinterpret_cast<const __m128i*>(kAvx512QuoteBackslashTable)));
  while (size - pos >= 64) {
    const __m512i v =
        _mm512_loadu_si512(reinterpret_cast<const void*>(data + pos));
    // Signed compare accepts exactly 0x20..0x7F (non-ASCII is negative).
    const __mmask64 plain = _mm512_cmpgt_epi8_mask(v, lower_limit);
    const __mmask64 delimited = _mm512_cmpeq_epi8_mask(
        v, _mm512_shuffle_epi8(delimiters, v));
    const std::uint64_t bad = static_cast<std::uint64_t>(~plain | delimited);
    if (bad != 0) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad));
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

// Skips the four whitespace bytes using the same single-lookup classifier
// table as classify_block_avx512.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 std::size_t
skip_whitespace_avx512(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m512i ws_table = _mm512_broadcast_i32x4(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kAvx512WhitespaceTable)));
  while (size - pos >= 64) {
    const __m512i v =
        _mm512_loadu_si512(reinterpret_cast<const void*>(data + pos));
    const __mmask64 ws =
        _mm512_cmpeq_epi8_mask(v, _mm512_shuffle_epi8(ws_table, v));
    const std::uint64_t stop = ~static_cast<std::uint64_t>(ws);
    if (stop != 0) {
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

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_AVX512
#endif
