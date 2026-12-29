module;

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

[[gnu::noinline]] block_masks classify_block_avx512(const char* data) noexcept;
[[gnu::noinline]] std::size_t scan_plain_run_avx512(
    std::string_view text, std::size_t pos) noexcept;
[[gnu::noinline]] std::size_t skip_whitespace_avx512(
    std::string_view text, std::size_t pos) noexcept;

}  // namespace reflect::simd::detail
