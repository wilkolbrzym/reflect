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

export module reflect.simd:sse2;

export import :common;

export namespace reflect::simd::detail {

REFLECT_NOINLINE block_masks classify_block_sse2(const char* data) noexcept;
REFLECT_NOINLINE std::size_t scan_plain_run_sse2(std::string_view text,
                                                  std::size_t pos) noexcept;
REFLECT_NOINLINE std::uint64_t escape_block_mask_sse2(
    const char* data, bool escape_non_ascii) noexcept;
REFLECT_NOINLINE std::size_t scan_escape_run_sse2(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept;
REFLECT_NOINLINE std::size_t skip_whitespace_sse2(std::string_view text,
                                                   std::size_t pos) noexcept;

}  // namespace reflect::simd::detail
