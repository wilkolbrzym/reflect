module;

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>

export module reflect.simd;

export import :common;
export import :swar;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
export import :sse2;
export import :sse42;
export import :avx2;
export import :avx512;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
export import :neon;
#endif

export namespace reflect::simd {

inline constexpr bool is_x86 =
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    true;
#else
    false;
#endif

inline constexpr bool is_arm64 =
#if defined(__aarch64__) || defined(_M_ARM64)
    true;
#else
    false;
#endif

namespace detail {

using classify_fn = block_masks (*)(const char*) noexcept;

struct override_state {
  std::atomic<int> value{-1};
};

inline override_state& overrides() noexcept {
  static override_state state;
  return state;
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
inline void init_cpu() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  __builtin_cpu_init();
#endif
}

inline bool cpu_supports_sse42() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return __builtin_cpu_supports("sse4.2") != 0;
#else
  return false;
#endif
}

inline bool cpu_supports_avx2() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return __builtin_cpu_supports("avx2") != 0;
#else
  return false;
#endif
}

inline bool cpu_supports_avx512() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return __builtin_cpu_supports("avx512f") != 0 &&
         __builtin_cpu_supports("avx512bw") != 0;
#else
  return false;
#endif
}
#endif

}  // namespace detail

inline std::string_view isa_name(isa current) noexcept {
  switch (current) {
    case isa::swar:
      return "swar";
    case isa::sse2:
      return "sse2";
    case isa::sse42:
      return "sse42";
    case isa::avx2:
      return "avx2";
    case isa::avx512:
      return "avx512";
    case isa::neon:
      return "neon";
  }
  return "unknown";
}

inline bool parse_isa_name(std::string_view name, isa& out) noexcept {
  if (name == "swar") {
    out = isa::swar;
  } else if (name == "sse2") {
    out = isa::sse2;
  } else if (name == "sse42" || name == "sse4.2") {
    out = isa::sse42;
  } else if (name == "avx2") {
    out = isa::avx2;
  } else if (name == "avx512" || name == "avx512bw") {
    out = isa::avx512;
  } else if (name == "neon") {
    out = isa::neon;
  } else {
    return false;
  }
  return true;
}

inline isa best_isa() noexcept {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  detail::init_cpu();
  if (detail::cpu_supports_avx512()) {
    return isa::avx512;
  }
  if (detail::cpu_supports_avx2()) {
    return isa::avx2;
  }
  if (detail::cpu_supports_sse42()) {
    return isa::sse42;
  }
  return isa::sse2;
#elif defined(__aarch64__) || defined(_M_ARM64)
  return isa::neon;
#else
  return isa::swar;
#endif
}

inline bool is_isa_supported(isa candidate) noexcept {
  if (candidate == isa::swar) {
    return true;
  }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  detail::init_cpu();
  switch (candidate) {
    case isa::sse2:
      return true;
    case isa::sse42:
      return detail::cpu_supports_sse42();
    case isa::avx2:
      return detail::cpu_supports_avx2();
    case isa::avx512:
      return detail::cpu_supports_avx512();
    case isa::neon:
      return false;
    case isa::swar:
      return true;
  }
  return false;
#elif defined(__aarch64__) || defined(_M_ARM64)
  return candidate == isa::neon;
#else
  return false;
#endif
}

namespace detail {

inline isa environment_isa() noexcept {
  const char* raw = std::getenv("REFLECT_ISA");
  if (raw == nullptr || raw[0] == '\0') {
    return best_isa();
  }
  isa parsed = best_isa();
  if (parse_isa_name(raw, parsed) && is_isa_supported(parsed)) {
    return parsed;
  }
  return best_isa();
}

inline isa active_isa_impl() noexcept {
  const int forced = overrides().value.load(std::memory_order_relaxed);
  if (forced >= 0) {
    return static_cast<isa>(forced);
  }
  static const isa from_env = environment_isa();
  return from_env;
}

inline classify_fn select_classify(isa selected) noexcept {
  switch (selected) {
    case isa::swar:
      return &classify_block_swar;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    case isa::sse2:
      return &classify_block_sse2;
    case isa::sse42:
      return &classify_block_sse42;
    case isa::avx2:
      return &classify_block_avx2;
    case isa::avx512:
      return &classify_block_avx512;
#elif defined(__aarch64__) || defined(_M_ARM64)
    case isa::neon:
      return &classify_block_neon;
#endif
    default:
      return &classify_block_swar;
  }
}

inline std::uint64_t prefix_mask(std::size_t count) noexcept {
  if (count >= 64) {
    return ~std::uint64_t{0};
  }
  if (count == 0) {
    return 0;
  }
  return (std::uint64_t{1} << count) - 1;
}

inline bool all_digits8(std::uint64_t word, std::uint64_t& value) noexcept {
  const std::uint64_t x = word ^ 0x3030303030303030ULL;
  if (((x | (x + 0x7676767676767676ULL)) & 0x8080808080808080ULL) != 0) {
    return false;
  }
  const std::uint64_t low = x & 0x00FF00FF00FF00FFULL;
  const std::uint64_t high = (x >> 8) & 0x00FF00FF00FF00FFULL;
  const std::uint64_t pairs = low * 10U + high;
  const std::uint64_t pair_low = pairs & 0x0000FFFF0000FFFFULL;
  const std::uint64_t pair_high = (pairs >> 16) & 0x0000FFFF0000FFFFULL;
  const std::uint64_t quads = pair_low * 100U + pair_high;
  const std::uint64_t first = quads & 0xFFFFFFFFULL;
  const std::uint64_t second = quads >> 32;
  value = first * 10000U + second;
  return true;
}

}  // namespace detail

inline isa active_isa() noexcept {
  return detail::active_isa_impl();
}

inline bool set_isa_override(isa requested) noexcept {
  if (!is_isa_supported(requested)) {
    return false;
  }
  detail::overrides().value.store(static_cast<int>(requested),
                                  std::memory_order_relaxed);
  return true;
}

inline void clear_isa_override() noexcept {
  detail::overrides().value.store(-1, std::memory_order_relaxed);
}

inline block_masks classify_block(const char* data) noexcept {
  return detail::select_classify(active_isa())(data);
}

inline block_masks classify_tail(const char* data, std::size_t size) noexcept {
  if (size >= 64) {
    return classify_block(data);
  }
  if (size == 0) {
    return {};
  }
  alignas(64) char buffer[64] = {};
  std::memcpy(buffer, data, size);
  block_masks masks = classify_block(buffer);
  const std::uint64_t keep = detail::prefix_mask(size);
  masks.whitespace &= keep;
  masks.structural &= keep;
  masks.quote &= keep;
  masks.backslash &= keep;
  masks.control &= keep;
  masks.non_ascii &= keep;
  masks.digits &= keep;
  return masks;
}

inline std::size_t scan_plain_run(std::string_view text,
                                  std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  while (size - pos >= 64) {
    const block_masks masks = classify_block(data + pos);
    const std::uint64_t special =
        masks.quote | masks.backslash | masks.control | masks.non_ascii;
    if (special != 0) {
      return pos + static_cast<std::size_t>(std::countr_zero(special));
    }
    pos += 64;
  }
  const std::size_t remaining = size - pos;
  if (remaining == 0) {
    return size;
  }
  const block_masks masks = classify_tail(data + pos, remaining);
  const std::uint64_t special =
      masks.quote | masks.backslash | masks.control | masks.non_ascii;
  if (special != 0) {
    return pos + static_cast<std::size_t>(std::countr_zero(special));
  }
  return size;
}

inline std::size_t skip_whitespace(std::string_view text,
                                   std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  while (size - pos >= 64) {
    const std::uint64_t whitespace =
        classify_block(data + pos).whitespace;
    if (whitespace != ~std::uint64_t{0}) {
      const std::uint64_t stopped = ~whitespace;
      return pos + static_cast<std::size_t>(std::countr_zero(stopped));
    }
    pos += 64;
  }
  const std::size_t remaining = size - pos;
  if (remaining == 0) {
    return size;
  }
  const block_masks masks = classify_tail(data + pos, remaining);
  const std::uint64_t keep = detail::prefix_mask(remaining);
  const std::uint64_t not_whitespace = (~masks.whitespace) & keep;
  if (not_whitespace != 0) {
    return pos + static_cast<std::size_t>(std::countr_zero(not_whitespace));
  }
  return size;
}

inline bool parse_u64_digits(const char* data, std::size_t size,
                             std::uint64_t& out) noexcept {
  if (size == 0 || size > 19) {
    return false;
  }
  std::uint64_t value = 0;
  std::size_t index = 0;
  const std::size_t leading = size % 8 == 0 ? 0 : size % 8;
  for (; index < leading; ++index) {
    const unsigned char digit = static_cast<unsigned char>(data[index] - '0');
    if (digit > 9U) {
      return false;
    }
    value = value * 10U + digit;
  }
  while (index + 8 <= size) {
    std::uint64_t chunk = 0;
    std::memcpy(&chunk, data + index, sizeof(chunk));
    std::uint64_t parsed = 0;
    if (!detail::all_digits8(chunk, parsed)) {
      return false;
    }
    value = value * 100000000ULL + parsed;
    index += 8;
  }
  out = value;
  return true;
}

inline bool parse_i64_fast(const char* data, std::size_t size,
                           std::int64_t& out) noexcept {
  if (size == 0) {
    return false;
  }
  bool negative = false;
  std::size_t index = 0;
  if (data[0] == '-') {
    negative = true;
    index = 1;
    if (size == 1) {
      return false;
    }
  }
  std::uint64_t magnitude = 0;
  if (!parse_u64_digits(data + index, size - index, magnitude)) {
    return false;
  }
  constexpr std::uint64_t positive_limit =
      static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
  if (negative) {
    if (magnitude > negative_limit) {
      return false;
    }
    if (magnitude == negative_limit) {
      out = std::numeric_limits<std::int64_t>::min();
    } else {
      out = -static_cast<std::int64_t>(magnitude);
    }
    return true;
  }
  if (magnitude > positive_limit) {
    return false;
  }
  out = static_cast<std::int64_t>(magnitude);
  return true;
}

}  // namespace reflect::simd
