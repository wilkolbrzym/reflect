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

#include <cstddef>
#include <cstdint>

module reflect.simd;

import :common;
import :sse42;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_SSE42 __attribute__((target("ssse3,sse4.2")))
#else
#define REFLECT_SIMD_TARGET_SSE42
#endif

namespace reflect::simd::detail {

template <int N>
REFLECT_ALWAYS_INLINE REFLECT_SIMD_TARGET_SSE42 static __m128i
utf8_prev_sse42(__m128i current, __m128i previous) noexcept {
  return _mm_alignr_epi8(current, previous, 16 - N);
}

REFLECT_ALWAYS_INLINE REFLECT_SIMD_TARGET_SSE42 static __m128i
utf8_lookup_sse42(__m128i table, __m128i index) noexcept {
  return _mm_shuffle_epi8(table, index);
}

}  // namespace reflect::simd::detail

namespace reflect::simd::detail {

// SSE4.2 classifier: four 16-byte lanes using the shared nibble lookup
// tables, which needs fewer comparisons than range checks per character class.
REFLECT_NOINLINE REFLECT_SIMD_TARGET_SSE42 block_masks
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

// Validates `block_count` 64-byte blocks with the Keiser-Lemire lookup DFA
// (16-byte SSE4.2 lanes). State carries the previous vector and incomplete
// suffix markers across calls.
REFLECT_NOINLINE REFLECT_SIMD_TARGET_SSE42 bool utf8_check_blocks_sse42(
    const char* data, std::size_t block_count, utf8_state& state) noexcept {
  if (state.failed || block_count == 0) {
    return !state.failed;
  }
  __m128i prev_input = _mm_load_si128(
      reinterpret_cast<const __m128i*>(state.prev_input));
  __m128i prev_incomplete = _mm_load_si128(
      reinterpret_cast<const __m128i*>(state.prev_incomplete));
  const __m128i zero = _mm_setzero_si128();
  __m128i error = zero;
  const __m128i nibble_mask = _mm_set1_epi8(0x0F);
  const __m128i high_bits = _mm_set1_epi8(static_cast<char>(0x80));
  const __m128i minus_e0 =
      _mm_set1_epi8(static_cast<char>(0xE0 - 0x80));
  const __m128i minus_f0 =
      _mm_set1_epi8(static_cast<char>(0xF0 - 0x80));
  const __m128i prev_high_table = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kUtf8PrevHigh));
  const __m128i prev_low_table = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kUtf8PrevLow));
  const __m128i curr_high_table = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kUtf8CurrHigh));
  const __m128i incomplete_max = _mm_load_si128(
      reinterpret_cast<const __m128i*>(kUtf8IncompleteLimits.data() + 48));

  const std::size_t chunks = block_count * 4U;
  for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
    const __m128i input = _mm_loadu_si128(
        reinterpret_cast<const __m128i*>(data + chunk * 16U));
    if ((_mm_movemask_epi8(input) & 0xFFFF) == 0) {
      error = _mm_or_si128(error, prev_incomplete);
      prev_input = input;
      prev_incomplete = zero;
      continue;
    }
    const __m128i prev1 = utf8_prev_sse42<1>(input, prev_input);
    const __m128i prev_high =
        _mm_and_si128(_mm_srli_epi16(prev1, 4), nibble_mask);
    const __m128i prev_low = _mm_and_si128(prev1, nibble_mask);
    const __m128i input_high =
        _mm_and_si128(_mm_srli_epi16(input, 4), nibble_mask);
    const __m128i special = _mm_and_si128(
        _mm_and_si128(utf8_lookup_sse42(prev_high_table, prev_high),
                      utf8_lookup_sse42(prev_low_table, prev_low)),
        utf8_lookup_sse42(curr_high_table, input_high));
    const __m128i prev2 = utf8_prev_sse42<2>(input, prev_input);
    const __m128i prev3 = utf8_prev_sse42<3>(input, prev_input);
    const __m128i must23 = _mm_or_si128(_mm_subs_epu8(prev2, minus_e0),
                                        _mm_subs_epu8(prev3, minus_f0));
    const __m128i lengths =
        _mm_xor_si128(_mm_and_si128(must23, high_bits), special);
    error = _mm_or_si128(error, lengths);
    prev_input = input;
    prev_incomplete = _mm_subs_epu8(input, incomplete_max);
  }
  _mm_store_si128(reinterpret_cast<__m128i*>(state.prev_input), prev_input);
  _mm_store_si128(reinterpret_cast<__m128i*>(state.prev_incomplete),
                  prev_incomplete);
  if (_mm_movemask_epi8(_mm_cmpeq_epi8(error, zero)) != 0xFFFF) {
    state.failed = true;
    return false;
  }
  return true;
}

// Closes any open continuation obligation when an all-ASCII block follows.
REFLECT_NOINLINE REFLECT_SIMD_TARGET_SSE42 bool utf8_check_ascii_sse42(
    utf8_state& state) noexcept {
  if (state.failed) {
    return false;
  }
  const __m128i zero = _mm_setzero_si128();
  const __m128i incomplete = _mm_load_si128(
      reinterpret_cast<const __m128i*>(state.prev_incomplete));
  if (_mm_movemask_epi8(_mm_cmpeq_epi8(incomplete, zero)) != 0xFFFF) {
    state.failed = true;
    return false;
  }
  _mm_store_si128(reinterpret_cast<__m128i*>(state.prev_input), zero);
  _mm_store_si128(reinterpret_cast<__m128i*>(state.prev_incomplete), zero);
  return true;
}

REFLECT_NOINLINE REFLECT_SIMD_TARGET_SSE42 bool utf8_finish_sse42(
    const utf8_state& state) noexcept {
  if (state.failed) {
    return false;
  }
  const __m128i zero = _mm_setzero_si128();
  const __m128i incomplete = _mm_load_si128(
      reinterpret_cast<const __m128i*>(state.prev_incomplete));
  return _mm_movemask_epi8(_mm_cmpeq_epi8(incomplete, zero)) == 0xFFFF;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_SSE42
#endif
