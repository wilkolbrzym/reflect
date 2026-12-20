module;

#include <immintrin.h>

#include <cstdint>

export module reflect.simd:avx512;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_AVX512 __attribute__((target("avx512f,avx512bw")))
#else
#define REFLECT_SIMD_TARGET_AVX512
#endif

export namespace reflect::simd::detail {

// AVX-512BW classifier: one 64-byte vector with mask-register comparisons.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 block_masks
classify_block_avx512(const char* data) noexcept {
  const __m512i v = _mm512_loadu_si512(data);
  const __m512i sp_space = _mm512_set1_epi8(' ');
  const __m512i sp_tab = _mm512_set1_epi8('\t');
  const __m512i sp_nl = _mm512_set1_epi8('\n');
  const __m512i sp_cr = _mm512_set1_epi8('\r');
  const __m512i st_comma = _mm512_set1_epi8(',');
  const __m512i st_colon = _mm512_set1_epi8(':');
  const __m512i st_lbracket = _mm512_set1_epi8('[');
  const __m512i st_rbracket = _mm512_set1_epi8(']');
  const __m512i st_lbrace = _mm512_set1_epi8('{');
  const __m512i st_rbrace = _mm512_set1_epi8('}');
  const __m512i ch_quote = _mm512_set1_epi8('"');
  const __m512i ch_backslash = _mm512_set1_epi8('\\');
  const __m512i ctrl_limit = _mm512_set1_epi8(0x20);
  const __m512i digit_low = _mm512_set1_epi8('0');
  const __m512i digit_high = _mm512_set1_epi8('9' + 1);

  block_masks masks;
  masks.whitespace = static_cast<std::uint64_t>(
      _mm512_cmpeq_epi8_mask(v, sp_space) |
      _mm512_cmpeq_epi8_mask(v, sp_tab) |
      _mm512_cmpeq_epi8_mask(v, sp_nl) |
      _mm512_cmpeq_epi8_mask(v, sp_cr));
  masks.structural = static_cast<std::uint64_t>(
      _mm512_cmpeq_epi8_mask(v, st_comma) |
      _mm512_cmpeq_epi8_mask(v, st_colon) |
      _mm512_cmpeq_epi8_mask(v, st_lbracket) |
      _mm512_cmpeq_epi8_mask(v, st_rbracket) |
      _mm512_cmpeq_epi8_mask(v, st_lbrace) |
      _mm512_cmpeq_epi8_mask(v, st_rbrace));
  masks.quote =
      static_cast<std::uint64_t>(_mm512_cmpeq_epi8_mask(v, ch_quote));
  masks.backslash =
      static_cast<std::uint64_t>(_mm512_cmpeq_epi8_mask(v, ch_backslash));
  masks.control = static_cast<std::uint64_t>(
      _mm512_cmp_epu8_mask(v, ctrl_limit, _MM_CMPINT_LT));
  masks.non_ascii = static_cast<std::uint64_t>(_mm512_movepi8_mask(v));
  masks.digits = static_cast<std::uint64_t>(
      _mm512_cmp_epu8_mask(v, digit_low, _MM_CMPINT_GE) &
      _mm512_cmp_epu8_mask(v, digit_high, _MM_CMPINT_LT));
  return masks;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_AVX512
#endif
