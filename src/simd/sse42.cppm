module;

#include <immintrin.h>

#include <cstddef>
#include <cstdint>

export module reflect.simd:sse42;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_SSE42 __attribute__((target("sse4.2")))
#else
#define REFLECT_SIMD_TARGET_SSE42
#endif

export namespace reflect::simd::detail {

// SSE4.2 classifier: four 16-byte lanes using PCMPESTRM set/range comparisons.
[[gnu::noinline]] REFLECT_SIMD_TARGET_SSE42 block_masks
classify_block_sse42(const char* data) noexcept {
  alignas(16) const char whitespace_set[16] = {' ', '\t', '\n', '\r'};
  alignas(16) const char structural_set[16] = {',', ':', '[', ']', '{', '}'};
  alignas(16) const char digit_set[16] = {'0', '9'};
  const __m128i whitespace_needle =
      _mm_loadu_si128(reinterpret_cast<const __m128i*>(whitespace_set));
  const __m128i structural_needle =
      _mm_loadu_si128(reinterpret_cast<const __m128i*>(structural_set));
  const __m128i digit_needle =
      _mm_load_si128(reinterpret_cast<const __m128i*>(digit_set));
  const __m128i ch_quote = _mm_set1_epi8('"');
  const __m128i ch_backslash = _mm_set1_epi8('\\');
  const __m128i ctrl_limit = _mm_set1_epi8(0x1F);
  const __m128i zero = _mm_setzero_si128();

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 16) {
    const __m128i v =
        _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + offset));

    const std::uint32_t whitespace = static_cast<std::uint32_t>(
        _mm_cvtsi128_si32(_mm_cmpestrm(
            whitespace_needle, 4, v, 16,
            _SIDD_UBYTE_OPS | _SIDD_CMP_EQUAL_ANY | _SIDD_BIT_MASK))) &
        0xFFFFU;
    const std::uint32_t structural = static_cast<std::uint32_t>(
        _mm_cvtsi128_si32(_mm_cmpestrm(
            structural_needle, 6, v, 16,
            _SIDD_UBYTE_OPS | _SIDD_CMP_EQUAL_ANY | _SIDD_BIT_MASK))) &
        0xFFFFU;
    const std::uint32_t digits = static_cast<std::uint32_t>(
        _mm_cvtsi128_si32(_mm_cmpestrm(
            digit_needle, 2, v, 16,
            _SIDD_UBYTE_OPS | _SIDD_CMP_RANGES | _SIDD_BIT_MASK))) &
        0xFFFFU;
    const std::uint32_t control = static_cast<std::uint32_t>(
        _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_subs_epu8(v, ctrl_limit), zero))) &
        0xFFFFU;
    const std::uint32_t non_ascii = static_cast<std::uint32_t>(
        _mm_movemask_epi8(_mm_cmpgt_epi8(zero, v))) & 0xFFFFU;
    const std::uint32_t quote = static_cast<std::uint32_t>(
        _mm_movemask_epi8(_mm_cmpeq_epi8(v, ch_quote))) & 0xFFFFU;
    const std::uint32_t backslash = static_cast<std::uint32_t>(
        _mm_movemask_epi8(_mm_cmpeq_epi8(v, ch_backslash))) & 0xFFFFU;

    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |= static_cast<std::uint64_t>(whitespace) << shift;
    masks.structural |= static_cast<std::uint64_t>(structural) << shift;
    masks.quote |= static_cast<std::uint64_t>(quote) << shift;
    masks.backslash |= static_cast<std::uint64_t>(backslash) << shift;
    masks.control |= static_cast<std::uint64_t>(control) << shift;
    masks.non_ascii |= static_cast<std::uint64_t>(non_ascii) << shift;
    masks.digits |= static_cast<std::uint64_t>(digits) << shift;
  }
  return masks;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_SSE42
#endif
