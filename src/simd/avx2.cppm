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

inline constexpr std::uint8_t kAvx2Byte1F = 0x1F;
inline constexpr std::uint8_t kAvx2ByteCurl = 0x20;
inline constexpr std::uint8_t kAvx2ByteQuote = static_cast<std::uint8_t>('"');
inline constexpr std::uint8_t kAvx2ByteBackslash =
    static_cast<std::uint8_t>('\\');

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

[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint64_t
combine_lane_masks_avx2(__m256i low_lane, __m256i high_lane) noexcept {
  const std::uint64_t low_bits =
      static_cast<std::uint32_t>(_mm256_movemask_epi8(low_lane));
  const std::uint64_t high_bits =
      static_cast<std::uint32_t>(_mm256_movemask_epi8(high_lane));
  return low_bits | (high_bits << 32);
}

// AVX2 classifier core: two 32-byte lanes per 64-byte block. Whitespace,
// structural bytes, and digits come from low-nibble shuffle lookups compared
// against the input; control bytes use the shared signed outside compare and
// structural matches clear the two control-byte false positives from the
// OR 0x20 fold.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline block_masks
classify_block_core_avx2(
    const char* data, __m256i ws_table, __m256i op_table,
    __m256i digit_table, __m256i curl_mask,
    __m256i quote_char, __m256i backslash_char) noexcept {
  const __m256i v0 =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data));
  const __m256i v1 =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + 32));

  const __m256i ws0 =
      _mm256_cmpeq_epi8(v0, _mm256_shuffle_epi8(ws_table, v0));
  const __m256i ws1 =
      _mm256_cmpeq_epi8(v1, _mm256_shuffle_epi8(ws_table, v1));
  const std::uint64_t ws_bits = combine_lane_masks_avx2(ws0, ws1);

  const __m256i op0 = _mm256_cmpeq_epi8(_mm256_or_si256(v0, curl_mask),
                                        _mm256_shuffle_epi8(op_table, v0));
  const __m256i op1 = _mm256_cmpeq_epi8(_mm256_or_si256(v1, curl_mask),
                                        _mm256_shuffle_epi8(op_table, v1));

  // Signed 0x20 > v covers control bytes and non-ASCII bytes (negative).
  const __m256i outside0 = _mm256_cmpgt_epi8(curl_mask, v0);
  const __m256i outside1 = _mm256_cmpgt_epi8(curl_mask, v1);
  const __m256i control0 = _mm256_andnot_si256(v0, outside0);
  const __m256i control1 = _mm256_andnot_si256(v1, outside1);
  const std::uint64_t control_bits =
      combine_lane_masks_avx2(control0, control1);
  // Structural matches include two control-byte false positives from the
  // OR 0x20 fold; clearing control bytes removes them.
  const __m256i structural0 = _mm256_andnot_si256(control0, op0);
  const __m256i structural1 = _mm256_andnot_si256(control1, op1);
  const std::uint64_t structural_bits =
      combine_lane_masks_avx2(structural0, structural1);
  const std::uint64_t non_ascii_bits = combine_lane_masks_avx2(v0, v1);

  const __m256i digits0 =
      _mm256_cmpeq_epi8(v0, _mm256_shuffle_epi8(digit_table, v0));
  const __m256i digits1 =
      _mm256_cmpeq_epi8(v1, _mm256_shuffle_epi8(digit_table, v1));
  const std::uint64_t digits_bits = combine_lane_masks_avx2(digits0, digits1);

  const __m256i quote0 = _mm256_cmpeq_epi8(v0, quote_char);
  const __m256i quote1 = _mm256_cmpeq_epi8(v1, quote_char);
  const std::uint64_t quote_bits = combine_lane_masks_avx2(quote0, quote1);

  const __m256i backslash0 = _mm256_cmpeq_epi8(v0, backslash_char);
  const __m256i backslash1 = _mm256_cmpeq_epi8(v1, backslash_char);
  const std::uint64_t backslash_bits =
      combine_lane_masks_avx2(backslash0, backslash1);

  block_masks masks;
  masks.whitespace = ws_bits;
  masks.structural = structural_bits;
  masks.quote = quote_bits;
  masks.backslash = backslash_bits;
  masks.control = control_bits;
  masks.non_ascii = non_ascii_bits;
  masks.digits = digits_bits;
  return masks;
}

[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
load_avx2_splat(const avx2_splat& splat) noexcept {
  return _mm256_load_si256(reinterpret_cast<const __m256i*>(splat.bytes));
}

// Materializes a single-byte splat with one vpbroadcastb memory operand.
// Without the volatile read, compilers fold the constant into an immediate
// and synthesize the broadcast with mov + vmovd + vpbroadcastd, which adds
// two instructions per splat constant in a short per-block kernel.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
broadcast_byte_const_avx2(const std::uint8_t& value) noexcept {
  const volatile std::uint8_t* source = &value;
  return _mm256_set1_epi8(static_cast<char>(*source));
}

// Returns the allowed-byte vector for one 32-byte lane of the plain-run scan.
// Every byte that is not plain (0x20..0x7F except quote and backslash) is 0x00.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
scan_plain_allowed_vec_avx2(const char* lane, __m256i lower_limit,
                            __m256i special_table) noexcept {
  const __m256i v =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(lane));
  // Signed compare accepts exactly 0x20..0x7F (non-ASCII is negative).
  const __m256i plain = _mm256_cmpgt_epi8(v, lower_limit);
  const __m256i special =
      _mm256_cmpeq_epi8(v, _mm256_shuffle_epi8(special_table, v));
  return _mm256_andnot_si256(special, plain);
}

// Returns the stop mask for one 32-byte lane of the plain-run scan.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint32_t
scan_plain_stop_mask_avx2(const char* lane, __m256i lower_limit,
                          __m256i special_table) noexcept {
  return ~static_cast<std::uint32_t>(_mm256_movemask_epi8(
      scan_plain_allowed_vec_avx2(lane, lower_limit, special_table)));
}

// Returns the whitespace-match vector for one 32-byte lane of the skip scan.
// Whitespace bytes are 0xFF and every other byte is 0x00.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
whitespace_match_vec_avx2(const char* lane, __m256i ws_table) noexcept {
  const __m256i v =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(lane));
  return _mm256_cmpeq_epi8(v, _mm256_shuffle_epi8(ws_table, v));
}

// Returns the non-whitespace mask for one 32-byte lane of the whitespace skip.
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint32_t
whitespace_stop_mask_avx2(const char* lane, __m256i ws_table) noexcept {
  return ~static_cast<std::uint32_t>(
      _mm256_movemask_epi8(whitespace_match_vec_avx2(lane, ws_table)));
}

// Returns the stop vector for one 32-byte lane of the escape scan. A byte is
// marked when it needs string escaping: control bytes (< 0x20), quote, and
// backslash, plus non-ASCII bytes when EscapeNonAscii is set.
template <bool EscapeNonAscii>
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
escape_stop_vec_avx2(const char* lane, __m256i ctrl_limit,
                     __m256i quote_char, __m256i backslash_char) noexcept {
  const __m256i v =
      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(lane));
  // Signed 0x20 > v covers control bytes and non-ASCII bytes (negative).
  const __m256i outside = _mm256_cmpgt_epi8(ctrl_limit, v);
  const __m256i quote = _mm256_cmpeq_epi8(v, quote_char);
  const __m256i backslash = _mm256_cmpeq_epi8(v, backslash_char);
  if constexpr (EscapeNonAscii) {
    return _mm256_or_si256(_mm256_or_si256(outside, quote), backslash);
  } else {
    // Clear high bytes from the signed outside compare so they pass through.
    const __m256i control = _mm256_andnot_si256(v, outside);
    return _mm256_or_si256(_mm256_or_si256(control, quote), backslash);
  }
}

template <bool EscapeNonAscii>
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline
    std::size_t scan_escape_run_impl_avx2(
    std::string_view text, std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  const __m256i ctrl_limit = broadcast_byte_const_avx2(kAvx2ByteCurl);
  const __m256i quote_char = broadcast_byte_const_avx2(kAvx2ByteQuote);
  const __m256i backslash_char =
      broadcast_byte_const_avx2(kAvx2ByteBackslash);
  while (size - pos >= 128) {
    const __m256i stop0 = escape_stop_vec_avx2<EscapeNonAscii>(
        data + pos, ctrl_limit, quote_char, backslash_char);
    const __m256i stop1 = escape_stop_vec_avx2<EscapeNonAscii>(
        data + pos + 32, ctrl_limit, quote_char, backslash_char);
    const __m256i stop2 = escape_stop_vec_avx2<EscapeNonAscii>(
        data + pos + 64, ctrl_limit, quote_char, backslash_char);
    const __m256i stop3 = escape_stop_vec_avx2<EscapeNonAscii>(
        data + pos + 96, ctrl_limit, quote_char, backslash_char);
    const __m256i any = _mm256_or_si256(
        _mm256_or_si256(stop0, stop1), _mm256_or_si256(stop2, stop3));
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(any)) == 0U) {
      pos += 128;
      continue;
    }
    const std::uint32_t bits0 = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(stop0));
    if (bits0 != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bits0));
    }
    const std::uint32_t bits1 = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(stop1));
    if (bits1 != 0U) {
      return pos + 32 + static_cast<std::size_t>(std::countr_zero(bits1));
    }
    const std::uint32_t bits2 = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(stop2));
    if (bits2 != 0U) {
      return pos + 64 + static_cast<std::size_t>(std::countr_zero(bits2));
    }
    const std::uint32_t bits3 = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(stop3));
    return pos + 96 + static_cast<std::size_t>(std::countr_zero(bits3));
  }
  while (size - pos >= 32) {
    const __m256i stop = escape_stop_vec_avx2<EscapeNonAscii>(
        data + pos, ctrl_limit, quote_char, backslash_char);
    const std::uint32_t bits = static_cast<std::uint32_t>(
        _mm256_movemask_epi8(stop));
    if (bits != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bits));
    }
    pos += 32;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte == '"' || byte == '\\' ||
        (EscapeNonAscii && byte >= 0x80U)) {
      return pos;
    }
    ++pos;
  }
  return size;
}

template <bool EscapeNonAscii>
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline std::uint64_t
escape_block_mask_impl_avx2(const char* data) noexcept {
  const __m256i ctrl_limit = broadcast_byte_const_avx2(kAvx2ByteCurl);
  const __m256i quote_char = broadcast_byte_const_avx2(kAvx2ByteQuote);
  const __m256i backslash_char =
      broadcast_byte_const_avx2(kAvx2ByteBackslash);
  const __m256i stop0 = escape_stop_vec_avx2<EscapeNonAscii>(
      data, ctrl_limit, quote_char, backslash_char);
  const __m256i stop1 = escape_stop_vec_avx2<EscapeNonAscii>(
      data + 32, ctrl_limit, quote_char, backslash_char);
  const std::uint64_t low = static_cast<std::uint32_t>(
      _mm256_movemask_epi8(stop0));
  const std::uint64_t high = static_cast<std::uint32_t>(
      _mm256_movemask_epi8(stop1));
  return low | (high << 32U);
}

template <int N>
[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
utf8_prev_avx2(__m256i current, __m256i previous) noexcept {
  return _mm256_alignr_epi8(
      current, _mm256_permute2x128_si256(previous, current, 0x21), 16 - N);
}

[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline __m256i
utf8_lookup_avx2(__m256i table, __m256i index) noexcept {
  return _mm256_shuffle_epi8(table, index);
}

[[gnu::always_inline]] REFLECT_SIMD_TARGET_AVX2 static inline void
utf8_check_vector_avx2(__m256i input, __m256i& prev_input,
                       __m256i& prev_incomplete, __m256i& error,
                       __m256i prev_high_table, __m256i prev_low_table,
                       __m256i curr_high_table, __m256i incomplete_max,
                       __m256i nibble_mask, __m256i high_bits,
                       __m256i minus_e0, __m256i minus_f0) noexcept {
  const __m256i prev1 = utf8_prev_avx2<1>(input, prev_input);
  const __m256i prev_high =
      _mm256_and_si256(_mm256_srli_epi16(prev1, 4), nibble_mask);
  const __m256i prev_low = _mm256_and_si256(prev1, nibble_mask);
  const __m256i input_high =
      _mm256_and_si256(_mm256_srli_epi16(input, 4), nibble_mask);
  const __m256i special = _mm256_and_si256(
      _mm256_and_si256(utf8_lookup_avx2(prev_high_table, prev_high),
                       utf8_lookup_avx2(prev_low_table, prev_low)),
      utf8_lookup_avx2(curr_high_table, input_high));
  const __m256i prev2 = utf8_prev_avx2<2>(input, prev_input);
  const __m256i prev3 = utf8_prev_avx2<3>(input, prev_input);
  const __m256i must23 =
      _mm256_or_si256(_mm256_subs_epu8(prev2, minus_e0),
                      _mm256_subs_epu8(prev3, minus_f0));
  const __m256i lengths =
      _mm256_xor_si256(_mm256_and_si256(must23, high_bits), special);
  error = _mm256_or_si256(error, lengths);
  prev_input = input;
  prev_incomplete = _mm256_subs_epu8(input, incomplete_max);
}

}  // namespace reflect::simd::detail

export namespace reflect::simd::detail {

#if defined(__AVX2__) && defined(__clang__)
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-WTU-local-entity-exposure"
#endif
// In Clang AVX2-enabled builds the whole caller is compiled for AVX2, so
// allow the single-block kernel to inline and keep its lookup constants
// hoisted across caller loops. Generic builds and compilers that reject
// exposing TU-local intrinsic helpers from exported inline module functions
// keep it out of line.
[[gnu::always_inline]] inline REFLECT_SIMD_TARGET_AVX2 block_masks
classify_block_avx2(
    const char* data) noexcept {
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  const __m256i op_table = load_avx2_splat(kAvx2OpTable);
  const __m256i digit_table = load_avx2_splat(kAvx2DigitTable);
  const __m256i curl_mask = broadcast_byte_const_avx2(kAvx2ByteCurl);
  const __m256i quote_char = broadcast_byte_const_avx2(kAvx2ByteQuote);
  const __m256i backslash_char =
      broadcast_byte_const_avx2(kAvx2ByteBackslash);
  return classify_block_core_avx2(data, ws_table, op_table, digit_table,
                                  curl_mask, quote_char, backslash_char);
}
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#else
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 block_masks
classify_block_avx2(
    const char* data) noexcept {
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  const __m256i op_table = load_avx2_splat(kAvx2OpTable);
  const __m256i digit_table = load_avx2_splat(kAvx2DigitTable);
  const __m256i curl_mask = broadcast_byte_const_avx2(kAvx2ByteCurl);
  const __m256i quote_char = broadcast_byte_const_avx2(kAvx2ByteQuote);
  const __m256i backslash_char =
      broadcast_byte_const_avx2(kAvx2ByteBackslash);
  return classify_block_core_avx2(data, ws_table, op_table, digit_table,
                                  curl_mask, quote_char, backslash_char);
}
#endif

// Classifies a batch of 64-byte blocks with the lookup constants loaded once.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 void classify_blocks_avx2(
    const char* data, std::size_t block_count, block_masks* out) noexcept {
  const __m256i ws_table = load_avx2_splat(kAvx2WhitespaceTable);
  const __m256i op_table = load_avx2_splat(kAvx2OpTable);
  const __m256i digit_table = load_avx2_splat(kAvx2DigitTable);
  const __m256i curl_mask = broadcast_byte_const_avx2(kAvx2ByteCurl);
  const __m256i quote_char = broadcast_byte_const_avx2(kAvx2ByteQuote);
  const __m256i backslash_char =
      broadcast_byte_const_avx2(kAvx2ByteBackslash);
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
  const __m256i lower_limit = broadcast_byte_const_avx2(kAvx2Byte1F);
  const __m256i special_table = load_avx2_splat(kAvx2SpecialTable);
  while (size - pos >= 256) {
    const __m256i allowed0 = scan_plain_allowed_vec_avx2(
        data + pos, lower_limit, special_table);
    const __m256i allowed1 = scan_plain_allowed_vec_avx2(
        data + pos + 32, lower_limit, special_table);
    const __m256i allowed2 = scan_plain_allowed_vec_avx2(
        data + pos + 64, lower_limit, special_table);
    const __m256i allowed3 = scan_plain_allowed_vec_avx2(
        data + pos + 96, lower_limit, special_table);
    const __m256i allowed4 = scan_plain_allowed_vec_avx2(
        data + pos + 128, lower_limit, special_table);
    const __m256i allowed5 = scan_plain_allowed_vec_avx2(
        data + pos + 160, lower_limit, special_table);
    const __m256i allowed6 = scan_plain_allowed_vec_avx2(
        data + pos + 192, lower_limit, special_table);
    const __m256i allowed7 = scan_plain_allowed_vec_avx2(
        data + pos + 224, lower_limit, special_table);
    const __m256i all_plain = _mm256_and_si256(
        _mm256_and_si256(
            _mm256_and_si256(allowed0, allowed1),
            _mm256_and_si256(allowed2, allowed3)),
        _mm256_and_si256(
            _mm256_and_si256(allowed4, allowed5),
            _mm256_and_si256(allowed6, allowed7)));
    // One movemask tests all eight lanes instead of extracting eight masks.
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(all_plain)) ==
        0xFFFFFFFFU) {
      pos += 256;
      continue;
    }
    const std::uint32_t bad0 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed0));
    if (bad0 != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad0));
    }
    const std::uint32_t bad1 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed1));
    if (bad1 != 0U) {
      return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
    }
    const std::uint32_t bad2 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed2));
    if (bad2 != 0U) {
      return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
    }
    const std::uint32_t bad3 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed3));
    if (bad3 != 0U) {
      return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
    }
    const std::uint32_t bad4 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed4));
    if (bad4 != 0U) {
      return pos + 128 + static_cast<std::size_t>(std::countr_zero(bad4));
    }
    const std::uint32_t bad5 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed5));
    if (bad5 != 0U) {
      return pos + 160 + static_cast<std::size_t>(std::countr_zero(bad5));
    }
    const std::uint32_t bad6 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed6));
    if (bad6 != 0U) {
      return pos + 192 + static_cast<std::size_t>(std::countr_zero(bad6));
    }
    const std::uint32_t bad7 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed7));
    return pos + 224 + static_cast<std::size_t>(std::countr_zero(bad7));
  }
  while (size - pos >= 128) {
    const __m256i allowed0 = scan_plain_allowed_vec_avx2(
        data + pos, lower_limit, special_table);
    const __m256i allowed1 = scan_plain_allowed_vec_avx2(
        data + pos + 32, lower_limit, special_table);
    const __m256i allowed2 = scan_plain_allowed_vec_avx2(
        data + pos + 64, lower_limit, special_table);
    const __m256i allowed3 = scan_plain_allowed_vec_avx2(
        data + pos + 96, lower_limit, special_table);
    const __m256i all_plain = _mm256_and_si256(
        _mm256_and_si256(allowed0, allowed1),
        _mm256_and_si256(allowed2, allowed3));
    // One movemask tests all four lanes instead of extracting four masks.
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(all_plain)) ==
        0xFFFFFFFFU) {
      pos += 128;
      continue;
    }
    const std::uint32_t bad0 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed0));
    if (bad0 != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad0));
    }
    const std::uint32_t bad1 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed1));
    if (bad1 != 0U) {
      return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
    }
    const std::uint32_t bad2 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed2));
    if (bad2 != 0U) {
      return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
    }
    const std::uint32_t bad3 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(allowed3));
    return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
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
  while (size - pos >= 512) {
    __m256i all_low = whitespace_match_vec_avx2(data + pos, ws_table);
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 32, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 64, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 96, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 128, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 160, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 192, ws_table));
    all_low = _mm256_and_si256(
        all_low, whitespace_match_vec_avx2(data + pos + 224, ws_table));
    __m256i all_high = whitespace_match_vec_avx2(data + pos + 256, ws_table);
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 288, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 320, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 352, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 384, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 416, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 448, ws_table));
    all_high = _mm256_and_si256(
        all_high, whitespace_match_vec_avx2(data + pos + 480, ws_table));
    const __m256i all_ws = _mm256_and_si256(all_low, all_high);
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(all_ws)) !=
        0xFFFFFFFFU) {
      break;
    }
    pos += 512;
  }
  while (size - pos >= 256) {
    const __m256i ws0 = whitespace_match_vec_avx2(data + pos, ws_table);
    const __m256i ws1 = whitespace_match_vec_avx2(data + pos + 32, ws_table);
    const __m256i ws2 = whitespace_match_vec_avx2(data + pos + 64, ws_table);
    const __m256i ws3 = whitespace_match_vec_avx2(data + pos + 96, ws_table);
    const __m256i ws4 = whitespace_match_vec_avx2(data + pos + 128, ws_table);
    const __m256i ws5 = whitespace_match_vec_avx2(data + pos + 160, ws_table);
    const __m256i ws6 = whitespace_match_vec_avx2(data + pos + 192, ws_table);
    const __m256i ws7 = whitespace_match_vec_avx2(data + pos + 224, ws_table);
    const __m256i all_ws = _mm256_and_si256(
        _mm256_and_si256(
            _mm256_and_si256(ws0, ws1), _mm256_and_si256(ws2, ws3)),
        _mm256_and_si256(
            _mm256_and_si256(ws4, ws5), _mm256_and_si256(ws6, ws7)));
    // One movemask tests all eight lanes instead of extracting eight masks.
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(all_ws)) ==
        0xFFFFFFFFU) {
      pos += 256;
      continue;
    }
    const std::uint32_t bad0 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws0));
    if (bad0 != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad0));
    }
    const std::uint32_t bad1 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws1));
    if (bad1 != 0U) {
      return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
    }
    const std::uint32_t bad2 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws2));
    if (bad2 != 0U) {
      return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
    }
    const std::uint32_t bad3 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws3));
    if (bad3 != 0U) {
      return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
    }
    const std::uint32_t bad4 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws4));
    if (bad4 != 0U) {
      return pos + 128 + static_cast<std::size_t>(std::countr_zero(bad4));
    }
    const std::uint32_t bad5 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws5));
    if (bad5 != 0U) {
      return pos + 160 + static_cast<std::size_t>(std::countr_zero(bad5));
    }
    const std::uint32_t bad6 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws6));
    if (bad6 != 0U) {
      return pos + 192 + static_cast<std::size_t>(std::countr_zero(bad6));
    }
    const std::uint32_t bad7 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws7));
    return pos + 224 + static_cast<std::size_t>(std::countr_zero(bad7));
  }
  while (size - pos >= 128) {
    const __m256i ws0 = whitespace_match_vec_avx2(data + pos, ws_table);
    const __m256i ws1 = whitespace_match_vec_avx2(data + pos + 32, ws_table);
    const __m256i ws2 = whitespace_match_vec_avx2(data + pos + 64, ws_table);
    const __m256i ws3 = whitespace_match_vec_avx2(data + pos + 96, ws_table);
    const __m256i all_ws = _mm256_and_si256(
        _mm256_and_si256(ws0, ws1), _mm256_and_si256(ws2, ws3));
    // One movemask tests all four lanes instead of extracting four masks.
    if (static_cast<std::uint32_t>(_mm256_movemask_epi8(all_ws)) ==
        0xFFFFFFFFU) {
      pos += 128;
      continue;
    }
    const std::uint32_t bad0 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws0));
    if (bad0 != 0U) {
      return pos + static_cast<std::size_t>(std::countr_zero(bad0));
    }
    const std::uint32_t bad1 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws1));
    if (bad1 != 0U) {
      return pos + 32 + static_cast<std::size_t>(std::countr_zero(bad1));
    }
    const std::uint32_t bad2 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws2));
    if (bad2 != 0U) {
      return pos + 64 + static_cast<std::size_t>(std::countr_zero(bad2));
    }
    const std::uint32_t bad3 = ~static_cast<std::uint32_t>(
        _mm256_movemask_epi8(ws3));
    return pos + 96 + static_cast<std::size_t>(std::countr_zero(bad3));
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

// Scans for the first string-escape byte. Bytes >= 0x80 only stop the scan when
// escape_non_ascii is true; otherwise they pass through.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::size_t
scan_escape_run_avx2(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept {
  if (escape_non_ascii) {
    return scan_escape_run_impl_avx2<true>(text, pos);
  }
  return scan_escape_run_impl_avx2<false>(text, pos);
}

[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 std::uint64_t
escape_block_mask_avx2(const char* data, bool escape_non_ascii) noexcept {
  if (escape_non_ascii) {
    return escape_block_mask_impl_avx2<true>(data);
  }
  return escape_block_mask_impl_avx2<false>(data);
}

// Validates `block_count` 64-byte blocks with the Keiser-Lemire lookup DFA
// (two 32-byte AVX2 lanes per block). State carries the previous vector and
// incomplete suffix markers across calls.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 bool utf8_check_blocks_avx2(
    const char* data, std::size_t block_count, utf8_state& state) noexcept {
  if (state.failed || block_count == 0) {
    return !state.failed;
  }
  __m256i prev_input = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(state.prev_input));
  __m256i prev_incomplete = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(state.prev_incomplete));
  const __m256i zero = _mm256_setzero_si256();
  __m256i error = zero;
  const __m256i nibble_mask = _mm256_set1_epi8(0x0F);
  const __m256i high_bits = _mm256_set1_epi8(static_cast<char>(0x80));
  const __m256i minus_e0 =
      _mm256_set1_epi8(static_cast<char>(0xE0 - 0x80));
  const __m256i minus_f0 =
      _mm256_set1_epi8(static_cast<char>(0xF0 - 0x80));
  const __m256i prev_high_table = _mm256_broadcastsi128_si256(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kUtf8PrevHigh)));
  const __m256i prev_low_table = _mm256_broadcastsi128_si256(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kUtf8PrevLow)));
  const __m256i curr_high_table = _mm256_broadcastsi128_si256(
      _mm_load_si128(reinterpret_cast<const __m128i*>(kUtf8CurrHigh)));
  const __m256i incomplete_max = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(kUtf8IncompleteLimits.data() + 32));

  for (std::size_t block = 0; block < block_count; ++block) {
    const char* const offset = data + block * 64U;
    const __m256i first = _mm256_loadu_si256(
        reinterpret_cast<const __m256i*>(offset));
    const __m256i second = _mm256_loadu_si256(
        reinterpret_cast<const __m256i*>(offset + 32U));
    if (_mm256_testz_si256(_mm256_or_si256(first, second), high_bits) != 0) {
      error = _mm256_or_si256(error, prev_incomplete);
      prev_input = second;
      prev_incomplete = zero;
      continue;
    }
    utf8_check_vector_avx2(first, prev_input, prev_incomplete, error,
                           prev_high_table, prev_low_table, curr_high_table,
                           incomplete_max, nibble_mask, high_bits, minus_e0,
                           minus_f0);
    utf8_check_vector_avx2(second, prev_input, prev_incomplete, error,
                           prev_high_table, prev_low_table, curr_high_table,
                           incomplete_max, nibble_mask, high_bits, minus_e0,
                           minus_f0);
  }
  _mm256_store_si256(reinterpret_cast<__m256i*>(state.prev_input),
                     prev_input);
  _mm256_store_si256(reinterpret_cast<__m256i*>(state.prev_incomplete),
                     prev_incomplete);
  if (_mm256_testz_si256(error, error) == 0) {
    state.failed = true;
    return false;
  }
  return true;
}

// Closes any open continuation obligation when an all-ASCII block follows.
[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 bool utf8_check_ascii_avx2(
    utf8_state& state) noexcept {
  if (state.failed) {
    return false;
  }
  const __m256i zero = _mm256_setzero_si256();
  const __m256i incomplete = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(state.prev_incomplete));
  if (_mm256_testz_si256(incomplete, incomplete) == 0) {
    state.failed = true;
    return false;
  }
  _mm256_store_si256(reinterpret_cast<__m256i*>(state.prev_input), zero);
  _mm256_store_si256(reinterpret_cast<__m256i*>(state.prev_incomplete), zero);
  return true;
}

[[gnu::noinline]] REFLECT_SIMD_TARGET_AVX2 bool utf8_finish_avx2(
    const utf8_state& state) noexcept {
  if (state.failed) {
    return false;
  }
  const __m256i incomplete = _mm256_load_si256(
      reinterpret_cast<const __m256i*>(state.prev_incomplete));
  return _mm256_testz_si256(incomplete, incomplete) != 0;
}

}  // namespace reflect::simd::detail

#if defined(__clang__)
#undef REFLECT_SIMD_TARGET_AVX2
#endif
