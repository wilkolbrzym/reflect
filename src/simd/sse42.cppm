module;

#include <cstddef>
#include <cstdint>

export module reflect.simd:sse42;

export import :common;

export namespace reflect::simd::detail {

[[gnu::noinline]] block_masks classify_block_sse42(const char* data) noexcept;
[[gnu::noinline]] bool utf8_check_blocks_sse42(
    const char* data, std::size_t block_count, utf8_state& state) noexcept;
[[gnu::noinline]] bool utf8_check_ascii_sse42(utf8_state& state) noexcept;
[[gnu::noinline]] bool utf8_finish_sse42(const utf8_state& state) noexcept;

}  // namespace reflect::simd::detail
