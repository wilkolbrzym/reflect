module;

#include <immintrin.h>

#include <cstddef>
#include <cstdint>

export module reflect.simd:sse2;

export import :common;

export namespace reflect::simd::detail {

// SSE2 baseline classifier: four 16-byte lanes per 64-byte block.
[[gnu::noinline]] block_masks classify_block_sse2(const char* data) noexcept {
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

}  // namespace reflect::simd::detail
