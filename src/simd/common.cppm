module;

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

}  // namespace detail

}  // namespace reflect::simd
