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

inline constexpr avx2_splat kAvx2Splat0F = make_avx2_splat(0x0F);
inline constexpr avx2_splat kAvx2Splat03 = make_avx2_splat(0x03);
inline constexpr avx2_splat kAvx2Splat1C = make_avx2_splat(0x1C);
inline constexpr avx2_splat kAvx2Splat1F = make_avx2_splat(0x1F);
inline constexpr avx2_splat kAvx2SplatQuote = make_avx2_splat('"');
inline constexpr avx2_splat kAvx2SplatBackslash = make_avx2_splat('\\');
inline constexpr avx2_splat kAvx2Splat20 = make_avx2_splat(0x20);
inline constexpr avx2_splat kAvx2Splat5F = make_avx2_splat(0x5F);
inline constexpr avx2_splat kAvx2SplatTab = make_avx2_splat('\t');
inline constexpr avx2_splat kAvx2SplatNl = make_avx2_splat('\n');
inline constexpr avx2_splat kAvx2SplatCr = make_avx2_splat('\r');

}  // namespace reflect::simd::detail

// Keep intrinsic-typed code inside the AVX2 translation unit; importers are
// compiled without AVX enabled.
#define REFLECT_LOAD_AVX2(splat) \
  _mm256_load_si256(reinterpret_cast<const __m256i*>((splat).bytes))

export namespace reflect::simd::detail {

// AVX2 classifier: two 32-byte lanes per 64-byte block. Classification uses
// two nibble lookups combined by AND, which keeps register pressure low.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 block_masks
classify_block_avx2(const char* data) noexcept {
  const __m256i zero = _mm256_setzero_si256();
  const __m256i nibble_mask = REFLECT_LOAD_AVX2(kAvx2Splat0F);
  const __m256i low_table = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(kNibbleClassLow));
  const __m256i high_table = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(kNibbleClassHigh));
  const __m256i ws_bits = REFLECT_LOAD_AVX2(kAvx2Splat03);
  const __m256i struct_bits = REFLECT_LOAD_AVX2(kAvx2Splat1C);
  const __m256i ctrl_limit = REFLECT_LOAD_AVX2(kAvx2Splat1F);
  const __m256i quote_char = REFLECT_LOAD_AVX2(kAvx2SplatQuote);
  const __m256i backslash_char = REFLECT_LOAD_AVX2(kAvx2SplatBackslash);

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 32) {
    const __m256i v =
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + offset));
    const __m256i low = _mm256_and_si256(v, nibble_mask);
    const __m256i high =
        _mm256_and_si256(_mm256_srli_epi16(v, 4), nibble_mask);
    const __m256i cls = _mm256_and_si256(
        _mm256_shuffle_epi8(low_table, low),
        _mm256_shuffle_epi8(high_table, high));

    const std::uint32_t ws_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(
            _mm256_and_si256(cls, ws_bits), zero)));
    const std::uint32_t struct_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(
            _mm256_and_si256(cls, struct_bits), zero)));
    const std::uint32_t quote_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, quote_char)));
    const std::uint32_t backslash_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, backslash_char)));
    const std::uint32_t control_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(
            _mm256_subs_epu8(v, ctrl_limit), zero)));
    const std::uint32_t non_ascii_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(v));
    const std::uint32_t digits_raw = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(cls));

    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |= static_cast<std::uint64_t>(~ws_raw) << shift;
    masks.structural |= static_cast<std::uint64_t>(~struct_raw) << shift;
    masks.quote |= static_cast<std::uint64_t>(quote_raw) << shift;
    masks.backslash |= static_cast<std::uint64_t>(backslash_raw) << shift;
    masks.control |= static_cast<std::uint64_t>(control_raw) << shift;
    masks.non_ascii |= static_cast<std::uint64_t>(non_ascii_raw) << shift;
    masks.digits |= static_cast<std::uint64_t>(digits_raw) << shift;
  }
  return masks;
}

// Scans for the first byte outside the plain ASCII range 0x20..0x7F, except
// quote and backslash, using two 32-byte lanes per block.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::size_t
scan_plain_run_avx2(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m256i low_base = REFLECT_LOAD_AVX2(kAvx2Splat20);
  const __m256i range_limit = REFLECT_LOAD_AVX2(kAvx2Splat5F);
  const __m256i quote_char = REFLECT_LOAD_AVX2(kAvx2SplatQuote);
  const __m256i backslash_char = REFLECT_LOAD_AVX2(kAvx2SplatBackslash);
  const __m256i zero = _mm256_setzero_si256();

  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 32) {
      const __m256i v = _mm256_loadu_si256(
          reinterpret_cast<const __m256i*>(data + pos + offset));
      const __m256i shifted = _mm256_sub_epi8(v, low_base);
      const __m256i excess = _mm256_subs_epu8(shifted, range_limit);
      const __m256i plain = _mm256_cmpeq_epi8(excess, zero);
      const __m256i quote = _mm256_cmpeq_epi8(v, quote_char);
      const __m256i backslash = _mm256_cmpeq_epi8(v, backslash_char);
      const __m256i allowed =
          _mm256_andnot_si256(backslash, _mm256_andnot_si256(quote, plain));
      const std::uint32_t bad =
          ~static_cast<std::uint32_t>(_mm256_movemask_epi8(allowed));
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

// Skips the four whitespace bytes using two 32-byte lanes per block.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::size_t
skip_whitespace_avx2(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m256i sp_space = REFLECT_LOAD_AVX2(kAvx2Splat20);
  const __m256i sp_tab = REFLECT_LOAD_AVX2(kAvx2SplatTab);
  const __m256i sp_nl = REFLECT_LOAD_AVX2(kAvx2SplatNl);
  const __m256i sp_cr = REFLECT_LOAD_AVX2(kAvx2SplatCr);

  while (size - pos >= 64) {
    std::uint64_t stop = 0;
    for (std::size_t offset = 0; offset < 64; offset += 32) {
      const __m256i v = _mm256_loadu_si256(
          reinterpret_cast<const __m256i*>(data + pos + offset));
      __m256i whitespace = _mm256_cmpeq_epi8(v, sp_space);
      whitespace = _mm256_or_si256(whitespace,
                                   _mm256_cmpeq_epi8(v, sp_tab));
      whitespace = _mm256_or_si256(whitespace, _mm256_cmpeq_epi8(v, sp_nl));
      whitespace = _mm256_or_si256(whitespace, _mm256_cmpeq_epi8(v, sp_cr));
      const std::uint32_t bad =
          ~static_cast<std::uint32_t>(_mm256_movemask_epi8(whitespace));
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

#undef REFLECT_LOAD_AVX2
#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_AVX2
#endif
