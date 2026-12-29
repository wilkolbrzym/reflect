module;

#include <cstddef>
#include <cstdint>
#include <string_view>

export module reflect.simd:sse2;

export import :common;

export namespace reflect::simd::detail {

[[gnu::noinline]] block_masks classify_block_sse2(const char* data) noexcept;
[[gnu::noinline]] std::size_t scan_plain_run_sse2(std::string_view text,
                                                  std::size_t pos) noexcept;
[[gnu::noinline]] std::uint64_t escape_block_mask_sse2(
    const char* data, bool escape_non_ascii) noexcept;
[[gnu::noinline]] std::size_t scan_escape_run_sse2(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept;
[[gnu::noinline]] std::size_t skip_whitespace_sse2(std::string_view text,
                                                   std::size_t pos) noexcept;

}  // namespace reflect::simd::detail
