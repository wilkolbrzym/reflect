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

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#include <cstddef>
#include <cstdint>

export module reflect.simd:neon;

export import :common;
export import :swar;

export namespace reflect::simd::detail {

#if defined(__aarch64__) || defined(_M_ARM64)

// NEON classifier: four 16-byte lanes per 64-byte block.
REFLECT_NOINLINE block_masks classify_block_neon(const char* data) noexcept {
  alignas(8) const std::uint8_t weight_bytes[8] = {1, 2, 4, 8, 16, 32, 64, 128};
  const uint8x8_t weights = vld1_u8(weight_bytes);
  const auto to_mask = [weights](uint8x16_t compare) noexcept -> std::uint32_t {
    const std::uint8_t low = vaddv_u8(vand_u8(vget_low_u8(compare), weights));
    const std::uint8_t high =
        vaddv_u8(vand_u8(vget_high_u8(compare), weights));
    return static_cast<std::uint32_t>(low) |
           (static_cast<std::uint32_t>(high) << 8);
  };

  const uint8x16_t sp_space = vdupq_n_u8(static_cast<std::uint8_t>(' '));
  const uint8x16_t sp_tab = vdupq_n_u8(static_cast<std::uint8_t>('\t'));
  const uint8x16_t sp_nl = vdupq_n_u8(static_cast<std::uint8_t>('\n'));
  const uint8x16_t sp_cr = vdupq_n_u8(static_cast<std::uint8_t>('\r'));
  const uint8x16_t st_comma = vdupq_n_u8(static_cast<std::uint8_t>(','));
  const uint8x16_t st_colon = vdupq_n_u8(static_cast<std::uint8_t>(':'));
  const uint8x16_t st_lbracket =
      vdupq_n_u8(static_cast<std::uint8_t>('['));
  const uint8x16_t st_rbracket =
      vdupq_n_u8(static_cast<std::uint8_t>(']'));
  const uint8x16_t st_lbrace = vdupq_n_u8(static_cast<std::uint8_t>('{'));
  const uint8x16_t st_rbrace = vdupq_n_u8(static_cast<std::uint8_t>('}'));
  const uint8x16_t ch_quote = vdupq_n_u8(static_cast<std::uint8_t>('"'));
  const uint8x16_t ch_backslash =
      vdupq_n_u8(static_cast<std::uint8_t>('\\'));
  const uint8x16_t ctrl_limit = vdupq_n_u8(static_cast<std::uint8_t>(0x20U));
  const uint8x16_t digit_low =
      vdupq_n_u8(static_cast<std::uint8_t>('0'));
  const uint8x16_t digit_high =
      vdupq_n_u8(static_cast<std::uint8_t>('9' + 1));
  const uint8x16_t high_bit = vdupq_n_u8(static_cast<std::uint8_t>(0x80U));

  block_masks masks;
  for (std::size_t offset = 0; offset < 64; offset += 16) {
    const uint8x16_t v = vld1q_u8(
        reinterpret_cast<const std::uint8_t*>(data + offset));

    uint8x16_t whitespace = vceqq_u8(v, sp_space);
    whitespace = vorrq_u8(whitespace, vceqq_u8(v, sp_tab));
    whitespace = vorrq_u8(whitespace, vceqq_u8(v, sp_nl));
    whitespace = vorrq_u8(whitespace, vceqq_u8(v, sp_cr));

    uint8x16_t structural = vceqq_u8(v, st_comma);
    structural = vorrq_u8(structural, vceqq_u8(v, st_colon));
    structural = vorrq_u8(structural, vceqq_u8(v, st_lbracket));
    structural = vorrq_u8(structural, vceqq_u8(v, st_rbracket));
    structural = vorrq_u8(structural, vceqq_u8(v, st_lbrace));
    structural = vorrq_u8(structural, vceqq_u8(v, st_rbrace));

    const uint8x16_t quote = vceqq_u8(v, ch_quote);
    const uint8x16_t backslash = vceqq_u8(v, ch_backslash);
    const uint8x16_t control = vcltq_u8(v, ctrl_limit);
    const uint8x16_t non_ascii = vcgeq_u8(v, high_bit);
    const uint8x16_t digits =
        vandq_u8(vcgeq_u8(v, digit_low), vcltq_u8(v, digit_high));

    const unsigned int shift = static_cast<unsigned int>(offset);
    masks.whitespace |= static_cast<std::uint64_t>(to_mask(whitespace)) << shift;
    masks.structural |= static_cast<std::uint64_t>(to_mask(structural)) << shift;
    masks.quote |= static_cast<std::uint64_t>(to_mask(quote)) << shift;
    masks.backslash |= static_cast<std::uint64_t>(to_mask(backslash)) << shift;
    masks.control |= static_cast<std::uint64_t>(to_mask(control)) << shift;
    masks.non_ascii |= static_cast<std::uint64_t>(to_mask(non_ascii)) << shift;
    masks.digits |= static_cast<std::uint64_t>(to_mask(digits)) << shift;
  }
  return masks;
}

#else

// Non-ARM builds never dispatch to this partition; keep the symbol available
// for generic references without using architecture-specific intrinsics.
REFLECT_NOINLINE block_masks classify_block_neon(const char* data) noexcept {
  return classify_block_swar(data);
}

#endif

}  // namespace reflect::simd::detail
