module;

#include <immintrin.h>

#include <cstddef>
#include <cstdint>

export module reflect.simd:avx2;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_AVX2 __attribute__((target("avx2")))
#else
#define REFLECT_SIMD_TARGET_AVX2
#endif

export namespace reflect::simd::detail {

// AVX2 classifier: two 32-byte lanes per 64-byte block.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 block_masks
classify_block_avx2(const char* data) noexcept {
  const __m256i zero = _mm256_setzero_si256();
  const __m256i sp_space = _mm256_set1_epi8(' ');
  const __m256i sp_tab = _mm256_set1_epi8('\t');
  const __m256i sp_nl = _mm256_set1_epi8('\n');
  const __m256i sp_cr = _mm256_set1_epi8('\r');
  const __m256i st_comma = _mm256_set1_epi8(',');
  const __m256i st_colon = _mm256_set1_epi8(':');
  const __m256i st_lbracket = _mm256_set1_epi8('[');
  const __m256i st_rbracket = _mm256_set1_epi8(']');
  const __m256i st_lbrace = _mm256_set1_epi8('{');
  const __m256i st_rbrace = _mm256_set1_epi8('}');
  const __m256i ch_quote = _mm256_set1_epi8('"');
  const __m256i ch_backslash = _mm256_set1_epi8('\\');
  const __m256i ctrl_limit = _mm256_set1_epi8(0x1F);
  const __m256i digit_low = _mm256_set1_epi8('0' - 1);
  const __m256i digit_high = _mm256_set1_epi8('9' + 1);

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 32) {
    const __m256i v =
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + offset));

    __m256i whitespace = _mm256_cmpeq_epi8(v, sp_space);
    whitespace = _mm256_or_si256(whitespace, _mm256_cmpeq_epi8(v, sp_tab));
    whitespace = _mm256_or_si256(whitespace, _mm256_cmpeq_epi8(v, sp_nl));
    whitespace = _mm256_or_si256(whitespace, _mm256_cmpeq_epi8(v, sp_cr));

    __m256i structural = _mm256_cmpeq_epi8(v, st_comma);
    structural = _mm256_or_si256(structural, _mm256_cmpeq_epi8(v, st_colon));
    structural = _mm256_or_si256(structural, _mm256_cmpeq_epi8(v, st_lbracket));
    structural = _mm256_or_si256(structural, _mm256_cmpeq_epi8(v, st_rbracket));
    structural = _mm256_or_si256(structural, _mm256_cmpeq_epi8(v, st_lbrace));
    structural = _mm256_or_si256(structural, _mm256_cmpeq_epi8(v, st_rbrace));

    const __m256i quote = _mm256_cmpeq_epi8(v, ch_quote);
    const __m256i backslash = _mm256_cmpeq_epi8(v, ch_backslash);
    const __m256i control =
        _mm256_cmpeq_epi8(_mm256_subs_epu8(v, ctrl_limit), zero);
    const __m256i non_ascii = _mm256_cmpgt_epi8(zero, v);
    const __m256i digits = _mm256_and_si256(
        _mm256_cmpgt_epi8(v, digit_low),
        _mm256_cmpgt_epi8(digit_high, v));

    const unsigned int shift = static_cast<unsigned int>(offset);
    const auto widen = [shift](int value) noexcept -> std::uint64_t {
      return static_cast<std::uint64_t>(
                 static_cast<unsigned int>(value))
             << shift;
    };
    masks.whitespace |= widen(_mm256_movemask_epi8(whitespace));
    masks.structural |= widen(_mm256_movemask_epi8(structural));
    masks.quote |= widen(_mm256_movemask_epi8(quote));
    masks.backslash |= widen(_mm256_movemask_epi8(backslash));
    masks.control |= widen(_mm256_movemask_epi8(control));
    masks.non_ascii |= widen(_mm256_movemask_epi8(non_ascii));
    masks.digits |= widen(_mm256_movemask_epi8(digits));
  }
  return masks;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_AVX2
#endif
