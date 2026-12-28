module;

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

export module reflect.simd:common;

export namespace reflect::simd {

enum class isa : std::uint8_t {
  swar = 0,
  sse2 = 1,
  sse42 = 2,
  avx2 = 3,
  avx512 = 4,
  neon = 5,
};

// Bit masks for one 64-byte block. Bit i refers to byte i. Bits at or beyond
// the end of a short tail are always zero.
struct block_masks {
  std::uint64_t whitespace = 0;
  std::uint64_t structural = 0;
  std::uint64_t quote = 0;
  std::uint64_t backslash = 0;
  std::uint64_t control = 0;
  std::uint64_t non_ascii = 0;
  std::uint64_t digits = 0;
};

namespace detail {

// Loads little-endian scalars from unaligned byte buffers. The byte at data[0]
// occupies the least significant bits on every host byte order.
inline std::uint16_t load_u16_le(const char* data) noexcept {
  std::uint16_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

inline std::uint32_t load_u32_le(const char* data) noexcept {
  std::uint32_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

inline std::uint64_t load_u64_le(const char* data) noexcept {
  std::uint64_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

// Shared nibble lookup tables for SIMD classifiers. For each byte, the class
// byte is the AND of the low-nibble and high-nibble lookups. Bit 0 and bit 1
// mark whitespace, bits 2..4 mark structural bytes, and bit 7 marks digits.
// Quote, backslash, control, and non-ASCII bytes are detected directly.
alignas(32) inline constexpr std::uint8_t kNibbleClassLow[32] = {
    0x82, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
    0x80, 0x81, 0x05, 0x08, 0x10, 0x09, 0x00, 0x00,
    0x82, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
    0x80, 0x81, 0x05, 0x08, 0x10, 0x09, 0x00, 0x00,
};

alignas(32) inline constexpr std::uint8_t kNibbleClassHigh[32] = {
    0x01, 0x00, 0x12, 0x84, 0x00, 0x08, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x12, 0x84, 0x00, 0x08, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// Cross-block state shared by the UTF-8 validation kernels. Vector kernels
// keep the previous input vector and the vector marking incomplete sequences
// at the end of that vector; the scalar/SWAR kernel uses the continuation
// counter and accepted range. `failed` is sticky once an ill-formed sequence
// has been seen.
struct alignas(64) utf8_state {
  alignas(64) std::uint8_t prev_input[64] = {};
  alignas(64) std::uint8_t prev_incomplete[64] = {};
  std::uint8_t scalar_expected = 0;
  std::uint8_t scalar_min = 0x80U;
  std::uint8_t scalar_max = 0xBFU;
  bool failed = false;
};

// RFC 3629 UTF-8 pair-lookup error classes. A non-zero AND of the three
// nibble lookups marks an illegal (previous byte, current byte) pair. This is
// the Keiser-Lemire/SIMD lookup DFA used by the vector kernels.
inline constexpr std::uint8_t kUtf8ErrTooShort = 1U << 0;
inline constexpr std::uint8_t kUtf8ErrTooLong = 1U << 1;
inline constexpr std::uint8_t kUtf8ErrOverlong3 = 1U << 2;
inline constexpr std::uint8_t kUtf8ErrTooLarge = 1U << 3;
inline constexpr std::uint8_t kUtf8ErrSurrogate = 1U << 4;
inline constexpr std::uint8_t kUtf8ErrOverlong2 = 1U << 5;
inline constexpr std::uint8_t kUtf8ErrTooLargeOrOverlong4 = 1U << 6;
inline constexpr std::uint8_t kUtf8ErrTwoConts = 1U << 7;
inline constexpr std::uint8_t kUtf8ErrCarry =
    kUtf8ErrTooShort | kUtf8ErrTooLong | kUtf8ErrTwoConts;

// Indexed by the high nibble of the previous byte.
alignas(16) inline constexpr std::uint8_t kUtf8PrevHigh[16] = {
    kUtf8ErrTooLong, kUtf8ErrTooLong, kUtf8ErrTooLong,
    kUtf8ErrTooLong, kUtf8ErrTooLong, kUtf8ErrTooLong,
    kUtf8ErrTooLong, kUtf8ErrTooLong,
    kUtf8ErrTwoConts, kUtf8ErrTwoConts, kUtf8ErrTwoConts,
    kUtf8ErrTwoConts,
    kUtf8ErrTooShort | kUtf8ErrOverlong2,
    kUtf8ErrTooShort,
    kUtf8ErrTooShort | kUtf8ErrOverlong3 | kUtf8ErrSurrogate,
    kUtf8ErrTooShort | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
};

// Indexed by the low nibble of the previous byte.
alignas(16) inline constexpr std::uint8_t kUtf8PrevLow[16] = {
    kUtf8ErrCarry | kUtf8ErrOverlong3 | kUtf8ErrOverlong2 |
        kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrOverlong2,
    kUtf8ErrCarry,
    kUtf8ErrCarry,
    kUtf8ErrCarry | kUtf8ErrTooLarge,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4 |
        kUtf8ErrSurrogate,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrCarry | kUtf8ErrTooLarge | kUtf8ErrTooLargeOrOverlong4,
};

// Indexed by the high nibble of the current byte.
alignas(16) inline constexpr std::uint8_t kUtf8CurrHigh[16] = {
    kUtf8ErrTooShort, kUtf8ErrTooShort, kUtf8ErrTooShort,
    kUtf8ErrTooShort, kUtf8ErrTooShort, kUtf8ErrTooShort,
    kUtf8ErrTooShort, kUtf8ErrTooShort,
    kUtf8ErrTooLong | kUtf8ErrOverlong2 | kUtf8ErrTwoConts |
        kUtf8ErrOverlong3 | kUtf8ErrTooLargeOrOverlong4,
    kUtf8ErrTooLong | kUtf8ErrOverlong2 | kUtf8ErrTwoConts |
        kUtf8ErrOverlong3 | kUtf8ErrTooLarge,
    kUtf8ErrTooLong | kUtf8ErrOverlong2 | kUtf8ErrTwoConts |
        kUtf8ErrSurrogate | kUtf8ErrTooLarge,
    kUtf8ErrTooLong | kUtf8ErrOverlong2 | kUtf8ErrTwoConts |
        kUtf8ErrSurrogate | kUtf8ErrTooLarge,
    kUtf8ErrTooShort, kUtf8ErrTooShort, kUtf8ErrTooShort,
    kUtf8ErrTooShort,
};

// Saturating-subtract thresholds for the last three lanes of a vector. A
// non-zero byte after `subs(input, limits)` marks a sequence that runs past
// the register end.
inline constexpr std::array<std::uint8_t, 64> make_utf8_incomplete_limits() {
  std::array<std::uint8_t, 64> limits{};
  limits.fill(0xFFU);
  limits[61] = 0xEFU;  // a 4-byte lead here needs 3 more bytes
  limits[62] = 0xDFU;  // a 3-byte lead here needs 2 more
  limits[63] = 0xBFU;  // any lead here needs at least 1 more
  return limits;
}

alignas(64) inline constexpr std::array<std::uint8_t, 64>
    kUtf8IncompleteLimits = make_utf8_incomplete_limits();

}  // namespace detail

}  // namespace reflect::simd
