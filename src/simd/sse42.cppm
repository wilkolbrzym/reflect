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

export module reflect.simd:sse42;

export import :common;

export namespace reflect::simd::detail {

REFLECT_NOINLINE block_masks classify_block_sse42(const char* data) noexcept;
REFLECT_NOINLINE bool utf8_check_blocks_sse42(
    const char* data, std::size_t block_count, utf8_state& state) noexcept;
REFLECT_NOINLINE bool utf8_check_ascii_sse42(utf8_state& state) noexcept;
REFLECT_NOINLINE bool utf8_finish_sse42(const utf8_state& state) noexcept;

}  // namespace reflect::simd::detail
