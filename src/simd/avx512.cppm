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

// AVX-512BW classifier: one 64-byte vector with mask-register comparisons.
// Whitespace, structural bytes, and digits share a nibble lookup table pair
// (two vpshufb and one AND), which replaces thirteen byte comparisons.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 block_masks
classify_block_avx512(const char* data) noexcept {
  const __m512i v = _mm512_loadu_si512(data);
  const __m512i zero = _mm512_setzero_si512();
  const __m512i nibble_mask = _mm512_set1_epi8(0x0F);
  const __m512i low_table = _mm512_broadcast_i32x4(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kNibbleClassLow)));
  const __m512i high_table = _mm512_broadcast_i32x4(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kNibbleClassHigh)));
  const __m512i ws_bits = _mm512_set1_epi8(0x03);
  const __m512i struct_bits = _mm512_set1_epi8(0x1C);
  const __m512i ch_quote = _mm512_set1_epi8('"');
  const __m512i ch_backslash = _mm512_set1_epi8('\\');
  const __m512i ctrl_limit = _mm512_set1_epi8(0x20);

  const __m512i low = _mm512_and_si512(v, nibble_mask);
  const __m512i high =
      _mm512_and_si512(_mm512_srli_epi16(v, 4), nibble_mask);
  const __m512i cls = _mm512_and_si512(_mm512_shuffle_epi8(low_table, low),
                                      _mm512_shuffle_epi8(high_table, high));

  block_masks masks;
  masks.whitespace = static_cast<std::uint64_t>(~_mm512_cmpeq_epi8_mask(
      _mm512_and_si512(cls, ws_bits), zero));
  masks.structural = static_cast<std::uint64_t>(~_mm512_cmpeq_epi8_mask(
      _mm512_and_si512(cls, struct_bits), zero));
  masks.quote =
      static_cast<std::uint64_t>(_mm512_cmpeq_epi8_mask(v, ch_quote));
  masks.backslash =
      static_cast<std::uint64_t>(_mm512_cmpeq_epi8_mask(v, ch_backslash));
  masks.control = static_cast<std::uint64_t>(
      _mm512_cmp_epu8_mask(v, ctrl_limit, _MM_CMPINT_LT));
  masks.non_ascii = static_cast<std::uint64_t>(_mm512_movepi8_mask(v));
  masks.digits = static_cast<std::uint64_t>(_mm512_movepi8_mask(cls));
  return masks;
}

// Scans for the first byte outside the plain ASCII range 0x20..0x7F, except
// quote and backslash.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 std::size_t
scan_plain_run_avx512(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m512i lower_limit = _mm512_set1_epi8(0x1F);
  const __m512i quote_char = _mm512_set1_epi8('"');
  const __m512i backslash_char = _mm512_set1_epi8('\\');
  while (size - pos >= 64) {
    const __m512i v =
        _mm512_loadu_si512(reinterpret_cast<const void*>(data + pos));
    __mmask64 allowed = _mm512_cmpgt_epi8_mask(v, lower_limit);
    allowed &= static_cast<__mmask64>(
        ~_mm512_cmpeq_epi8_mask(v, quote_char));
    allowed &= static_cast<__mmask64>(
        ~_mm512_cmpeq_epi8_mask(v, backslash_char));
    const std::uint64_t bad = static_cast<std::uint64_t>(~allowed);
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

// Skips the four whitespace bytes.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX512 std::size_t
skip_whitespace_avx512(std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m512i sp_space = _mm512_set1_epi8(' ');
  const __m512i sp_tab = _mm512_set1_epi8('\t');
  const __m512i sp_nl = _mm512_set1_epi8('\n');
  const __m512i sp_cr = _mm512_set1_epi8('\r');
  while (size - pos >= 64) {
    const __m512i v =
        _mm512_loadu_si512(reinterpret_cast<const void*>(data + pos));
    const __mmask64 ws = static_cast<__mmask64>(
        _mm512_cmpeq_epi8_mask(v, sp_space) |
        _mm512_cmpeq_epi8_mask(v, sp_tab) |
        _mm512_cmpeq_epi8_mask(v, sp_nl) |
        _mm512_cmpeq_epi8_mask(v, sp_cr));
    const std::uint64_t stop = static_cast<std::uint64_t>(~ws);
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
