module;

#include <immintrin.h>

#include <cstddef>
#include <cstdint>

export module reflect.simd:sse42;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_SSE42 __attribute__((target("ssse3,sse4.2")))
#else
#define REFLECT_SIMD_TARGET_SSE42
#endif

export namespace reflect::simd::detail {

// SSE4.2 classifier: four 16-byte lanes using the shared nibble lookup
// tables, which needs fewer comparisons than range checks per character class.
[[gnu::noinline]] REFLECT_SIMD_TARGET_SSE42 block_masks
classify_block_sse42(const char* data) noexcept {
  const __m128i zero = _mm_setzero_si128();
  const __m128i nibble_mask = _mm_set1_epi8(0x0F);
  const __m128i low_table = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kNibbleClassLow));
  const __m128i high_table = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kNibbleClassHigh));
  const __m128i ws_bits = _mm_set1_epi8(0x03);
  const __m128i struct_bits = _mm_set1_epi8(0x1C);
  const __m128i ctrl_limit = _mm_set1_epi8(0x1F);
  const __m128i quote_char = _mm_set1_epi8('"');
  const __m128i backslash_char = _mm_set1_epi8('\\');

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 16) {
    const __m128i v =
        _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + offset));
    const __m128i low = _mm_and_si128(v, nibble_mask);
    const __m128i high =
        _mm_and_si128(_mm_srli_epi16(v, 4), nibble_mask);
    const __m128i cls = _mm_and_si128(_mm_shuffle_epi8(low_table, low),
                                      _mm_shuffle_epi8(high_table, high));

    const std::uint32_t ws_raw =
        static_cast<std::uint32_t>(_mm_movemask_epi8(
            _mm_cmpeq_epi8(_mm_and_si128(cls, ws_bits), zero))) &
        0xFFFFU;
    const std::uint32_t struct_raw =
        static_cast<std::uint32_t>(_mm_movemask_epi8(
            _mm_cmpeq_epi8(_mm_and_si128(cls, struct_bits), zero))) &
        0xFFFFU;
    const std::uint32_t quote_raw =
        static_cast<std::uint32_t>(
            _mm_movemask_epi8(_mm_cmpeq_epi8(v, quote_char))) &
        0xFFFFU;
    const std::uint32_t backslash_raw =
        static_cast<std::uint32_t>(
            _mm_movemask_epi8(_mm_cmpeq_epi8(v, backslash_char))) &
        0xFFFFU;
    const std::uint32_t control_raw =
        static_cast<std::uint32_t>(_mm_movemask_epi8(
            _mm_cmpeq_epi8(_mm_subs_epu8(v, ctrl_limit), zero))) &
        0xFFFFU;
    const std::uint32_t non_ascii_raw =
        static_cast<std::uint32_t>(_mm_movemask_epi8(v)) & 0xFFFFU;
    const std::uint32_t digits_raw =
        static_cast<std::uint32_t>(_mm_movemask_epi8(cls)) & 0xFFFFU;

    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |=
        static_cast<std::uint64_t>((~ws_raw) & 0xFFFFU) << shift;
    masks.structural |=
        static_cast<std::uint64_t>((~struct_raw) & 0xFFFFU) << shift;
    masks.quote |= static_cast<std::uint64_t>(quote_raw) << shift;
    masks.backslash |= static_cast<std::uint64_t>(backslash_raw) << shift;
    masks.control |= static_cast<std::uint64_t>(control_raw) << shift;
    masks.non_ascii |= static_cast<std::uint64_t>(non_ascii_raw) << shift;
    masks.digits |= static_cast<std::uint64_t>(digits_raw) << shift;
  }
  return masks;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_SSE42
#endif
