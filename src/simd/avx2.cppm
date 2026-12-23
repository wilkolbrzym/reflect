module;

#include <immintrin.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

export module reflect.simd:avx2;

export import :common;

#if defined(__clang__)
#define REFLECT_SIMD_TARGET_AVX2 __attribute__((target("avx2")))
#else
#define REFLECT_SIMD_TARGET_AVX2
#endif

export namespace reflect::simd::detail {

struct alignas(32) avx2_splat {
  std::uint8_t bytes[32];
};

inline constexpr avx2_splat make_avx2_splat(std::uint8_t value) noexcept {
  avx2_splat out{};
  for (std::size_t index = 0; index < 32; ++index) {
    out.bytes[index] = value;
  }
  return out;
}

inline constexpr avx2_splat kAvx2Splat1F = make_avx2_splat(0x1F);
inline constexpr avx2_splat kAvx2SplatQuote = make_avx2_splat('"');
inline constexpr avx2_splat kAvx2SplatBackslash = make_avx2_splat('\\');

inline constexpr avx2_splat make_avx2_table(
    const std::uint8_t (&entries)[16]) noexcept {
  avx2_splat out{};
  for (std::size_t index = 0; index < 32; ++index) {
    out.bytes[index] = entries[index & 15U];
  }
  return out;
}

// Low-nibble lookups compared against the original byte are exact for all
// byte values: the table byte carries its full high nibble, and shuffle
// produces zero for bytes with the high bit set.
inline constexpr std::uint8_t kAvx2WhitespaceEntries[16] = {
    ' ', 100, 100, 100, 17, 100, 113, 2,
    100, '\t', '\n', 112, 100, '\r', 100, 100,
};
inline constexpr std::uint8_t kAvx2SpecialEntries[16] = {
    0, 0, '"', 0, 0, 0, 0, 0, 0, 0, 0, 0, '\\', 0, 0, 0,
};
inline constexpr std::uint8_t kAvx2OpEntries[16] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ':', '{', ',', '}', 0, 0,
};
inline constexpr std::uint8_t kAvx2DigitEntries[16] = {
    '0', '1', '2', '3', '4', '5', '6', '7',
    '8', '9', 0, 0, 0, 0, 0, 0,
};
inline constexpr avx2_splat kAvx2WhitespaceTable =
    make_avx2_table(kAvx2WhitespaceEntries);
inline constexpr avx2_splat kAvx2SpecialTable =
    make_avx2_table(kAvx2SpecialEntries);
inline constexpr avx2_splat kAvx2OpTable = make_avx2_table(kAvx2OpEntries);
inline constexpr avx2_splat kAvx2DigitTable = make_avx2_table(kAvx2DigitEntries);

}  // namespace reflect::simd::detail

// Intrinsic-typed helpers stay in a non-exported namespace inside the AVX2
// module translation unit. Exporting them would expose TU-local intrinsic
// entities through the module interface on Clang.
namespace reflect::simd::detail {

// AVX2 classifier core: two 32-byte lanes per 64-byte block. Whitespace
// and structural bytes come from low-nibble shuffle lookups compared against
// the byte itself; digits use two signed range compares. Control bytes use
// the same unsigned saturating compare as the portable reference.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline block_masks
classify_block_core_avx2(
    const char* data, __m256i ws_table, __m256i op_table,
    __m256i digit_table, __m256i curl_mask,
    __m256i quote_char, __m256i backslash_char) noexcept {
  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 32) {
    const __m256i v =
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + offset));
    const __m256i ws = _mm256_cmpeq_epi8(
        v, _mm256_shuffle_epi8(ws_table, v));
    const __m256i op = _mm256_cmpeq_epi8(_mm256_or_si256(v, curl_mask),
                                         _mm256_shuffle_epi8(op_table, v));
    // Signed 0x20 > v covers 0x00..0x1F plus non-ASCII; clearing bytes whose
    // own sign bit is set removes the non-ASCII false positives.
    const __m256i control = _mm256_andnot_si256(
        v, _mm256_cmpgt_epi8(curl_mask, v));
    const __m256i structural = _mm256_andnot_si256(control, op);
    const __m256i digits = _mm256_cmpeq_epi8(
        v, _mm256_shuffle_epi8(digit_table, v));
    const __m256i quote = _mm256_cmpeq_epi8(v, quote_char);
    const __m256i backslash = _mm256_cmpeq_epi8(v, backslash_char);
    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(ws))) << shift;
    masks.structural |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(structural))) << shift;
    masks.quote |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(quote))) << shift;
    masks.backslash |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(backslash))) << shift;
    masks.control |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(control))) << shift;
    masks.non_ascii |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(v))) << shift;
    masks.digits |=
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(_mm256_movemask_epi8(digits))) << shift;
  }
  return masks;
}

[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
load_avx2_splat(const avx2_splat& splat) noexcept {
  return _mm256_load_si256(reinterpret_cast<const __m256i*>(splat.bytes));
}

// Returns the stop mask for one 32-byte lane of the plain-run scan.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint32_t
scan_plain_stop_mask_avx2(const char* lane, __m256i lower_limit,
                          __m256i special_table) noexcept {
  const __m256i v =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(lane));
  // Signed compare accepts exactly 0x20..0x7F (non-ASCII is negative).
  const __m256i plain = _mm256_cmpgt_epi8(v, lower_limit);
  const __m256i special =
      _mm256_cmpeq_epi8(v, _mm256_shuffle_epi8(special_table, v));
  const __m256i allowed = _mm256_andnot_si256(special, plain);
  return ~static_cast<std::uint32_t>(_mm256_movemask_epi8(allowed));
}

// Returns the non-whitespace mask for one 32-byte lane of the whitespace skip.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint32_t
whitespace_stop_mask_avx2(const char* lane, __m256i ws_table) noexcept {
  const __m256i v =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(lane));
  const __m256i whitespace =
      _mm256_cmpeq_epi8(v, _mm256_shuffle_epi8(ws_table, v));
  return ~static_cast<std::uint32_t>(_mm256_movemask_epi8(whitespace));
}

}  // namespace reflect::simd::detail

export namespace reflect::simd::detail {

[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 block_masks
classify_block_avx2(
    const char* data) noexcept {
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  const __m256i op_table = load_avx2_splat(kAvx2OpTable);
  const __m256i digit_table = load_avx2_splat(kAvx2DigitTable);
  const __m256i curl_mask = _mm256_set1_epi8(0x20);
  const __m256i quote_char = load_avx2_splat(kAvx2SplatQuote);
  const __m256i backslash_char = load_avx2_splat(kAvx2SplatBackslash);
  return classify_block_core_avx2(data, ws_table, op_table, digit_table,
                                  curl_mask, quote_char, backslash_char);
}

// Classifies a batch of 64-byte blocks with the lookup constants loaded once.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 void classify_blocks_avx2(
    const char* data, std::size_t block_count, block_masks* out) noexcept {
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  const __m256i op_table = load_avx2_splat(kAvx2OpTable);
  const __m256i digit_table = load_avx2_splat(kAvx2DigitTable);
  const __m256i curl_mask = _mm256_set1_epi8(0x20);
  const __m256i quote_char = load_avx2_splat(kAvx2SplatQuote);
  const __m256i backslash_char = load_avx2_splat(kAvx2SplatBackslash);
  std::size_t index = 0;
  for (; index + 2 <= block_count; index += 2) {
    out[index] = classify_block_core_avx2(
        data + index * 64, ws_table, op_table, digit_table, curl_mask,
        quote_char, backslash_char);
    out[index + 1] = classify_block_core_avx2(
        data + (index + 1) * 64, ws_table, op_table, digit_table, curl_mask,
        quote_char, backslash_char);
  }
  if (index < block_count) {
    out[index] = classify_block_core_avx2(
        data + index * 64, ws_table, op_table, digit_table, curl_mask,
        quote_char, backslash_char);
  }
}

// Scans for the first byte outside the plain ASCII range 0x20..0x7F, except
// quote and backslash. Processing one 32-byte vector per step returns as soon
// as a stop byte is found.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::size_t
scan_plain_run_avx2(
    std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m256i lower_limit = load_avx2_splat(kAvx2Splat1F);
  const __m256i special_table = load_avx2_splat(kAvx2SpecialTable);
  while (size - pos >= 128) {
    const std::uint32_t bad0 = scan_plain_stop_mask_avx2(
        data + pos, lower_limit, special_table);
    const std::uint32_t bad1 = scan_plain_stop_mask_avx2(
        data + pos + 32, lower_limit, special_table);
    const std::uint32_t bad2 = scan_plain_stop_mask_avx2(
        data + pos + 64, lower_limit, special_table);
    const std::uint32_t bad3 = scan_plain_stop_mask_avx2(
        data + pos + 96, lower_limit, special_table);
    if ((bad0 | bad1 | bad2 | bad3) != 0U) {
      if (bad0 != 0U) {
        return pos + static_cast<std::size_t>(std::countr_zero(bad0));
      }
      if (bad1 != 0U) {
        return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
      }
      if (bad2 != 0U) {
        return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
      }
      return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
    }
    pos += 128;
  }
  while (size - pos >= 32) {
    const std::uint32_t bad =
        scan_plain_stop_mask_avx2(data + pos, lower_limit, special_table);
    if (bad != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad));
    }
    pos += 32;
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

// Skips the four whitespace bytes one 32-byte lane at a time using a single
// low-nibble shuffle compare.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::size_t
skip_whitespace_avx2(
    std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  while (size - pos >= 128) {
    const std::uint32_t bad0 =
        whitespace_stop_mask_avx2(data + pos, ws_table);
    const std::uint32_t bad1 =
        whitespace_stop_mask_avx2(data + pos + 32, ws_table);
    const std::uint32_t bad2 =
        whitespace_stop_mask_avx2(data + pos + 64, ws_table);
    const std::uint32_t bad3 =
        whitespace_stop_mask_avx2(data + pos + 96, ws_table);
    if ((bad0 | bad1 | bad2 | bad3) != 0U) {
      if (bad0 != 0U) {
        return pos + static_cast<std::size_t>(std::countr_zero(bad0));
      }
      if (bad1 != 0U) {
        return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
      }
      if (bad2 != 0U) {
        return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
      }
      return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
    }
    pos += 128;
  }
  while (size - pos >= 32) {
    const std::uint32_t bad = whitespace_stop_mask_avx2(data + pos, ws_table);
    if (bad != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad));
    }
    pos += 32;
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
#undef REFLECT_SIMD_TARGET_AVX2
#endif
