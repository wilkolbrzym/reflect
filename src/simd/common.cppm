module;

#include <cstdint>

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

}  // namespace reflect::simd
