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

#include <cstddef>
#include <cstdint>
#include <string_view>

export module reflect.simd:avx512;

export import :common;

export namespace reflect::simd::detail {

// Nibble lookup tables indexed by the low nibble of each input byte and
// replicated across the 128-bit lanes by vpshufb. Non-members hold a
// sentinel that cannot equal an input byte. The structural table stores the
// uppercase form so '[' and ']' can share entries with '{' and '}' after the
// input is ORed with 0x20.
alignas(16) inline constexpr std::uint8_t kAvx512WhitespaceTable[16] = {
    ' ',  0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, '\t', '\n', 0xFF, 0xFF, '\r', 0xFF, 0xFF,
};

alignas(16) inline constexpr std::uint8_t kAvx512StructuralTable[16] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ':', '{', ',', '}', 0, 0,
};

alignas(16) inline constexpr std::uint8_t kAvx512QuoteBackslashTable[16] = {
    0xFF, 0xFF, '"',  0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, '\\', 0xFF, 0xFF, 0xFF,
};

REFLECT_NOINLINE block_masks classify_block_avx512(const char* data) noexcept;
REFLECT_NOINLINE std::size_t scan_plain_run_avx512(
    std::string_view text, std::size_t pos) noexcept;
REFLECT_NOINLINE std::size_t skip_whitespace_avx512(
    std::string_view text, std::size_t pos) noexcept;

}  // namespace reflect::simd::detail
