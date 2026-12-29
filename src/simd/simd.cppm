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

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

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

inline constexpr std::uint32_t kCodeMask = 0xFFU;
inline constexpr std::uint32_t kForcedShift = 8U;
inline constexpr std::uint32_t kAvx2Code =
    static_cast<std::uint32_t>(isa::avx2) + 1U;

// Low byte: resolved ISA code (0 when not resolved yet). Next byte: explicit
// override code (0 none). Both fields are updated in one atomic store so
// override updates and lazy default resolution never overwrite each other.
// Code 0 means the default is not resolved yet; dispatch tables map code 0 to
// the slow resolver. Putting the resolved code in the low byte lets the hot
// path read it with one mask instead of a shift and mask; override checks
// shift the cold byte instead.
struct dispatch_state {
  std::atomic<std::uint32_t> bits{0U};
};

inline dispatch_state& dispatch() noexcept {
  static dispatch_state state;
  return state;
}

inline constexpr std::uint32_t encode_isa(isa value) noexcept {
  return static_cast<std::uint32_t>(value) + 1U;
}

inline constexpr isa decode_isa(std::uint32_t code) noexcept {
  return static_cast<isa>(code - 1U);
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
inline void init_cpu() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  __builtin_cpu_init();
#endif
}

inline bool cpu_supports_sse2() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
  // SSE2 is part of the x86-64 baseline architecture.
  return true;
#elif defined(__clang__) || defined(__GNUC__)
  return __builtin_cpu_supports("sse2") != 0;
#else
  // 32-bit x86 without a runtime CPUID facility: stay on the SWAR fallback
  // rather than executing SSE2 instructions unconditionally.
  return false;
#endif
}

inline bool cpu_supports_sse42() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return cpu_supports_sse2() && __builtin_cpu_supports("sse4.2") != 0;
#else
  return false;
#endif
}

inline bool cpu_supports_avx2() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return cpu_supports_sse2() && __builtin_cpu_supports("avx2") != 0;
#else
  return false;
#endif
}

inline bool cpu_supports_avx512() noexcept {
#if defined(__clang__) || defined(__GNUC__)
  return cpu_supports_sse2() && __builtin_cpu_supports("avx512f") != 0 &&
         __builtin_cpu_supports("avx512bw") != 0;
#else
  return false;
#endif
}

// AVX-512 is developer-only for now: the kernels remain compiled and
// testable, but normal dispatch keeps AVX2/SSE/SWAR as the supported surface.
// Set REFLECT_ENABLE_AVX512=1 to opt in when both the CPU and an explicit ISA
// override request AVX-512.
inline bool avx512_dev_enabled() noexcept {
  const char* raw = std::getenv("REFLECT_ENABLE_AVX512");
  return raw != nullptr && raw[0] == '1' && raw[1] == '\0';
}

inline bool avx512_available() noexcept {
  return cpu_supports_avx512() && avx512_dev_enabled();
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
  if (detail::cpu_supports_avx2()) {
    return isa::avx2;
  }
  if (detail::cpu_supports_sse42()) {
    return isa::sse42;
  }
  if (detail::cpu_supports_sse2()) {
    return isa::sse2;
  }
  return isa::swar;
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
      return detail::cpu_supports_sse2();
    case isa::sse42:
      return detail::cpu_supports_sse42();
    case isa::avx2:
      return detail::cpu_supports_avx2();
    case isa::avx512:
      return detail::avx512_available();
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

inline isa default_isa() noexcept {
  static const isa from_env = environment_isa();
  return from_env;
}

REFLECT_NOINLINE inline isa resolve_isa_slow() noexcept {
  const isa selected = default_isa();
  const std::uint32_t selected_code = encode_isa(selected);
  auto& state = dispatch().bits;
  std::uint32_t expected = state.load(std::memory_order_relaxed);
  for (;;) {
    const std::uint32_t forced =
        (expected >> kForcedShift) & kCodeMask;
    if (forced != 0U) {
      return decode_isa(forced);
    }
    const std::uint32_t resolved = expected & kCodeMask;
    if (resolved != 0U) {
      return decode_isa(resolved);
    }
    const std::uint32_t desired = selected_code;
    if (state.compare_exchange_weak(expected, desired,
                                    std::memory_order_release,
                                    std::memory_order_relaxed)) {
      return selected;
    }
  }
}

inline block_masks classify_block_slow(const char* data) noexcept;

// Index 0 is the unresolved default; entries 1..6 correspond to isa codes.
inline constexpr classify_fn kClassifyTable[7] = {
    &classify_block_slow,
    &classify_block_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &classify_block_sse2,
    &classify_block_sse42,
    &classify_block_avx2,
    &classify_block_avx512,
    &classify_block_swar,
#elif defined(__aarch64__) || defined(_M_ARM64)
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_neon,
#else
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_swar,
    &classify_block_swar,
#endif
};

inline block_masks classify_block_slow(const char* data) noexcept {
  const isa selected = resolve_isa_slow();
  return kClassifyTable[encode_isa(selected)](data);
}

inline std::uint32_t resolved_isa_code() noexcept {
  return dispatch().bits.load(std::memory_order_relaxed) & kCodeMask;
}

inline std::size_t scan_plain_run_scalar(std::string_view text,
                                         std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  const char* const data = text.data();
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
      return pos;
    }
    ++pos;
  }
  return size;
}

using run_fn = std::size_t (*)(std::string_view, std::size_t) noexcept;

inline std::size_t scan_plain_run_slow(
    std::string_view text, std::size_t pos) noexcept;

inline constexpr run_fn kScanPlainTable[7] = {
    &scan_plain_run_slow,
    &scan_plain_run_scalar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &scan_plain_run_sse2,
    &scan_plain_run_sse2,
    &scan_plain_run_avx2,
    &scan_plain_run_avx512,
    &scan_plain_run_scalar,
#elif defined(__aarch64__) || defined(_M_ARM64)
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
#else
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
    &scan_plain_run_scalar,
#endif
};

inline std::size_t scan_plain_run_slow(
    std::string_view text, std::size_t pos) noexcept {
  const isa selected = resolve_isa_slow();
  return kScanPlainTable[encode_isa(selected)](text, pos);
}

using escape_block_fn = std::uint64_t (*)(const char*, bool) noexcept;

inline std::uint64_t escape_block_mask_slow(
    const char* data, bool escape_non_ascii) noexcept;

inline constexpr escape_block_fn kEscapeBlockTable[7] = {
    &escape_block_mask_slow,
    &escape_block_mask_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &escape_block_mask_sse2,
    &escape_block_mask_sse2,
    &escape_block_mask_avx2,
    &escape_block_mask_avx2,
    &escape_block_mask_swar,
#elif defined(__aarch64__) || defined(_M_ARM64)
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
#else
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
    &escape_block_mask_swar,
#endif
};

inline std::uint64_t escape_block_mask_slow(
    const char* data, bool escape_non_ascii) noexcept {
  const isa selected = resolve_isa_slow();
  return kEscapeBlockTable[encode_isa(selected)](data, escape_non_ascii);
}

using escape_run_fn = std::size_t (*)(
    std::string_view, std::size_t, bool) noexcept;

inline std::size_t scan_escape_run_slow(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept;

inline constexpr escape_run_fn kEscapeScanTable[7] = {
    &scan_escape_run_slow,
    &scan_escape_run_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &scan_escape_run_sse2,
    &scan_escape_run_sse2,
    &scan_escape_run_avx2,
    &scan_escape_run_avx2,
    &scan_escape_run_swar,
#elif defined(__aarch64__) || defined(_M_ARM64)
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
#else
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
    &scan_escape_run_swar,
#endif
};

inline std::size_t scan_escape_run_slow(
    std::string_view text, std::size_t pos, bool escape_non_ascii) noexcept {
  const isa selected = resolve_isa_slow();
  return kEscapeScanTable[encode_isa(selected)](text, pos, escape_non_ascii);
}

inline std::size_t skip_whitespace_slow(
    std::string_view text, std::size_t pos) noexcept;

inline constexpr run_fn kWhitespaceTable[7] = {
    &skip_whitespace_slow,
    &skip_whitespace_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &skip_whitespace_sse2,
    &skip_whitespace_sse2,
    &skip_whitespace_avx2,
    &skip_whitespace_avx512,
    &skip_whitespace_swar,
#elif defined(__aarch64__) || defined(_M_ARM64)
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
#else
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
    &skip_whitespace_swar,
#endif
};

inline std::size_t skip_whitespace_slow(
    std::string_view text, std::size_t pos) noexcept {
  const isa selected = resolve_isa_slow();
  return kWhitespaceTable[encode_isa(selected)](text, pos);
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

#if defined(__SSE2__)
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-WTU-local-entity-exposure"
#endif
// Parses exactly 16 decimal digits from data using one SSE2 load. Byte lane 0
// is the most significant digit. Returns false for any non-digit byte and
// leaves value untouched on failure. Kept inline so callers with a constant
// digit count can fold the final combine and keep the vector constants hoisted
// out of parsing loops.
inline bool parse_u64_digits_16_sse2(const char* data,
                                     std::uint64_t& value) noexcept {
  const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data));
  const __m128i zero = _mm_setzero_si128();
  const __m128i digits = _mm_sub_epi8(raw, _mm_set1_epi8('0'));
  const __m128i bad = _mm_subs_epu8(digits, _mm_set1_epi8(9));
  if (static_cast<unsigned int>(
          _mm_movemask_epi8(_mm_cmpeq_epi8(bad, zero))) != 0xFFFFU) {
    return false;
  }
  const __m128i weights10 = _mm_setr_epi16(10, 1, 10, 1, 10, 1, 10, 1);
  const __m128i ones = _mm_setr_epi16(1, 1, 1, 1, 1, 1, 1, 1);
  const __m128i pairs_lo = _mm_madd_epi16(
      _mm_mullo_epi16(_mm_unpacklo_epi8(digits, zero), weights10), ones);
  const __m128i pairs_hi = _mm_madd_epi16(
      _mm_mullo_epi16(_mm_unpackhi_epi8(digits, zero), weights10), ones);
  const __m128i pairs = _mm_packs_epi32(pairs_lo, pairs_hi);
  const __m128i groups = _mm_madd_epi16(
      pairs, _mm_setr_epi16(100, 1, 100, 1, 100, 1, 100, 1));
  const __m128i quads = _mm_packs_epi32(groups, groups);
  const __m128i reduced = _mm_madd_epi16(
      quads, _mm_setr_epi16(10000, 1, 10000, 1, 10000, 1, 10000, 1));
  const std::uint64_t packed =
      static_cast<std::uint64_t>(_mm_cvtsi128_si64(reduced));
  value = (packed & 0xFFFFFFFFULL) * 100000000ULL + (packed >> 32);
  return true;
}
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#endif

inline bool all_digits8(std::uint64_t word, std::uint64_t& value) noexcept {
  // The word bytes are in little-endian lane order: data[0] is the least
  // significant byte. Callers load through detail::load_u64_le.
  const std::uint64_t x = word ^ 0x3030303030303030ULL;
  if (((x | (x + 0x7676767676767676ULL)) & 0x8080808080808080ULL) != 0) {
    return false;
  }
  const std::uint64_t pairs =
      (x * 10U + (x >> 8)) & 0x00FF00FF00FF00FFULL;
  const std::uint64_t quads =
      (pairs * 100U + (pairs >> 16)) & 0x0000FFFF0000FFFFULL;
  value = static_cast<std::uint32_t>(quads * 10000U + (quads >> 32));
  return true;
}

using utf8_blocks_fn = bool (*)(const char*, std::size_t, utf8_state&) noexcept;
using utf8_state_fn = bool (*)(utf8_state&) noexcept;
using utf8_finish_fn = bool (*)(const utf8_state&) noexcept;

// Indices follow encode_isa(): 0 unresolved, 1 swar, 2 sse2, 3 sse42,
// 4 avx2, 5 avx512, 6 neon. SSE2 lacks a byte shuffle, so it uses the
// scalar/SWAR kernel; AVX-512 uses the AVX2 kernel because every AVX-512
// x86 implementation also supports AVX2. NEON falls back to the portable
// kernel until it gets a dedicated backend.
inline constexpr utf8_blocks_fn kUtf8BlocksTable[7] = {
    &utf8_check_blocks_swar,
    &utf8_check_blocks_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &utf8_check_blocks_swar,
    &utf8_check_blocks_sse42,
    &utf8_check_blocks_avx2,
    &utf8_check_blocks_avx2,
    &utf8_check_blocks_swar,
#else
    &utf8_check_blocks_swar,
    &utf8_check_blocks_swar,
    &utf8_check_blocks_swar,
    &utf8_check_blocks_swar,
    &utf8_check_blocks_swar,
#endif
};

inline constexpr utf8_state_fn kUtf8AsciiTable[7] = {
    &utf8_check_ascii_swar,
    &utf8_check_ascii_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &utf8_check_ascii_swar,
    &utf8_check_ascii_sse42,
    &utf8_check_ascii_avx2,
    &utf8_check_ascii_avx2,
    &utf8_check_ascii_swar,
#else
    &utf8_check_ascii_swar,
    &utf8_check_ascii_swar,
    &utf8_check_ascii_swar,
    &utf8_check_ascii_swar,
    &utf8_check_ascii_swar,
#endif
};

inline constexpr utf8_finish_fn kUtf8FinishTable[7] = {
    &utf8_finish_swar,
    &utf8_finish_swar,
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    &utf8_finish_swar,
    &utf8_finish_sse42,
    &utf8_finish_avx2,
    &utf8_finish_avx2,
    &utf8_finish_swar,
#else
    &utf8_finish_swar,
    &utf8_finish_swar,
    &utf8_finish_swar,
    &utf8_finish_swar,
    &utf8_finish_swar,
#endif
};

}  // namespace detail

inline isa active_isa() noexcept {
  const std::uint32_t bits =
      detail::dispatch().bits.load(std::memory_order_relaxed);
  const std::uint32_t forced =
      (bits >> detail::kForcedShift) & detail::kCodeMask;
  if (forced != 0U) {
    return detail::decode_isa(forced);
  }
  const std::uint32_t resolved = bits & detail::kCodeMask;
  if (resolved == 0U) {
    return detail::resolve_isa_slow();
  }
  return detail::decode_isa(resolved);
}

inline bool set_isa_override(isa requested) noexcept {
  if (!is_isa_supported(requested)) {
    return false;
  }
  const std::uint32_t code = detail::encode_isa(requested);
  detail::dispatch().bits.store(
      code | (code << detail::kForcedShift), std::memory_order_release);
  return true;
}

inline void clear_isa_override() noexcept {
  detail::dispatch().bits.store(0U, std::memory_order_release);
}

inline block_masks classify_block(const char* data) noexcept {
  const std::uint32_t bits =
      detail::dispatch().bits.load(std::memory_order_relaxed);
  const std::uint32_t code = bits & detail::kCodeMask;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    return detail::classify_block_avx2(data);
  }
#endif
  return detail::kClassifyTable[code](data);
}

// Classifies block_count consecutive 64-byte blocks and writes one result per
// block. The kernel is resolved once for the whole batch.
inline void classify_blocks(const char* data, std::size_t block_count,
                            block_masks* out) noexcept {
  if (block_count == 0 || out == nullptr) {
    return;
  }
  std::uint32_t code = detail::resolved_isa_code();
  if (code == 0U) {
    (void)detail::resolve_isa_slow();
    code = detail::resolved_isa_code();
  }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    detail::classify_blocks_avx2(data, block_count, out);
    return;
  }
#endif
  const detail::classify_fn kernel = detail::kClassifyTable[code];
  for (std::size_t index = 0; index < block_count; ++index) {
    out[index] = kernel(data + index * 64);
  }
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
  const std::uint32_t code = detail::resolved_isa_code();
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    return detail::scan_plain_run_avx2(text, pos);
  }
#endif
  return detail::kScanPlainTable[code](text, pos);
}

// Returns a 64-bit mask marking string-escape bytes in one 64-byte block:
// control bytes (< 0x20), '"' and '\\', plus bytes >= 0x80 when
// escape_non_ascii is true.
inline std::uint64_t escape_block_mask(const char* data,
                                       bool escape_non_ascii) noexcept {
  const std::uint32_t bits =
      detail::dispatch().bits.load(std::memory_order_relaxed);
  const std::uint32_t code = bits & detail::kCodeMask;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    return detail::escape_block_mask_avx2(data, escape_non_ascii);
  }
#endif
  return detail::kEscapeBlockTable[code](data, escape_non_ascii);
}

// Scans for the first byte that needs string escaping. Bytes >= 0x80 stop the
// scan only when escape_non_ascii is true; otherwise they pass through.
inline std::size_t scan_escape_run(std::string_view text, std::size_t pos,
                                   bool escape_non_ascii) noexcept {
  const std::uint32_t code = detail::resolved_isa_code();
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    return detail::scan_escape_run_avx2(text, pos, escape_non_ascii);
  }
#endif
  return detail::kEscapeScanTable[code](text, pos, escape_non_ascii);
}

inline std::size_t skip_whitespace(std::string_view text,
                                   std::size_t pos) noexcept {
  const std::uint32_t code = detail::resolved_isa_code();
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  if (code == detail::kAvx2Code) {
    return detail::skip_whitespace_avx2(text, pos);
  }
#endif
  return detail::kWhitespaceTable[code](text, pos);
}

namespace detail {

// Reduce a little-endian packed four-digit word. The caller is responsible for
// loading the word with load_u32_le so the lane order is host-independent.
inline bool parse_u64_four_digits_word(std::uint32_t word,
                                       std::uint64_t& out) noexcept {
  const std::uint32_t x = word ^ 0x30303030U;
  if (((x | (x + 0x76767676U)) & 0x80808080U) != 0U) {
    return false;
  }
  const std::uint32_t pairs = (x * 10U + (x >> 8)) & 0x00FF00FFU;
  out = static_cast<std::uint64_t>(
      (pairs * 100U + (pairs >> 16)) & 0xFFFFU);
  return true;
}

}  // namespace detail

inline bool parse_u64_digits(const char* data, std::size_t size,
                             std::uint64_t& out) noexcept {
  // Four-digit integers are common enough that a single 4-byte SWAR check
  // and reduction avoids the generic pair/scalar branch chain. The high-bit
  // check is exact for every byte value: a byte either carries the bad bit or
  // its 0x76 addition does, and invalid bytes cannot suppress another byte's
  // check bit.
  if (size == 4) {
    return detail::parse_u64_four_digits_word(detail::load_u32_le(data), out);
  }
  if (size == 0 || size > 19) {
    return false;
  }
#if defined(__SSE2__)
  if (size >= 16) {
    const std::size_t head_len = size - 16;
    std::uint64_t head = 0;
    for (std::size_t index = 0; index < head_len; ++index) {
      const unsigned char digit =
          static_cast<unsigned char>(data[index] - '0');
      if (digit > 9U) {
        return false;
      }
      head = head * 10U + digit;
    }
    std::uint64_t tail = 0;
    if (!detail::parse_u64_digits_16_sse2(data + head_len, tail)) {
      return false;
    }
    out = head == 0 ? tail : head * 10000000000000000ULL + tail;
    return true;
  }
#endif
  std::uint64_t value = 0;
  std::size_t index = 0;
  const std::size_t leading = size % 8 == 0 ? 0 : size % 8;
  while (index + 2 <= leading) {
    const std::uint32_t x =
        static_cast<std::uint32_t>(detail::load_u16_le(data + index)) ^
        0x3030U;
    if (((x | (x + 0x7676U)) & 0x8080U) != 0U) {
      return false;
    }
    value = value * 100U + (x & 0xFFU) * 10U + (x >> 8);
    index += 2;
  }
  for (; index < leading; ++index) {
    const unsigned char digit = static_cast<unsigned char>(data[index] - '0');
    if (digit > 9U) {
      return false;
    }
    value = value * 10U + digit;
  }
  const std::size_t remaining = size - index;
  if (remaining == 16) {
    const std::uint64_t high = detail::load_u64_le(data + index);
    const std::uint64_t low = detail::load_u64_le(data + index + 8);
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    const bool first_ok = detail::all_digits8(high, first);
    const bool second_ok = detail::all_digits8(low, second);
    if (!first_ok || !second_ok) {
      return false;
    }
    out = value * 10000000000000000ULL + first * 100000000ULL + second;
    return true;
  }
  if (remaining == 8) {
    const std::uint64_t chunk = detail::load_u64_le(data + index);
    std::uint64_t parsed = 0;
    if (!detail::all_digits8(chunk, parsed)) {
      return false;
    }
    out = value * 100000000ULL + parsed;
    return true;
  }
  out = value;
  return true;
}

// Result of a raw RFC 3629 UTF-8 validation pass.
struct utf8_validation_result {
  bool valid = true;
  // Byte offset of the first ill-formed sequence's lead byte when invalid.
  std::size_t offset = 0;
};

// Streaming UTF-8 checker. `check_blocks` consumes 64-byte blocks,
// `check_ascii_blocks` fast-forwards through an all-ASCII block range, and
// `check_tail` consumes any remaining bytes without reading past the input.
// `check_eof` reports whether the whole stream is valid and ends on a code
// point boundary.
class utf8_checker {
 public:
  utf8_checker() noexcept { reset(); }

  void reset() noexcept {
    state_ = detail::utf8_state{};
    std::uint32_t code = detail::resolved_isa_code();
    if (code == 0U) {
      (void)detail::resolve_isa_slow();
      code = detail::resolved_isa_code();
    }
    isa_code_ = code;
  }

  void check_blocks(const char* data, std::size_t block_count) noexcept {
    if (block_count == 0U || state_.failed) {
      return;
    }
    (void)detail::kUtf8BlocksTable[isa_code_](data, block_count, state_);
  }

  void check_ascii_blocks() noexcept {
    if (state_.failed) {
      return;
    }
    (void)detail::kUtf8AsciiTable[isa_code_](state_);
  }

  void check_tail(const char* data, std::size_t size) noexcept {
    if (size >= 64U) {
      const std::size_t blocks = size / 64U;
      check_blocks(data, blocks);
      data += blocks * 64U;
      size -= blocks * 64U;
    }
    if (size == 0U || state_.failed) {
      return;
    }
    alignas(64) char padded[64];
    std::memset(padded, ' ', sizeof(padded));
    std::memcpy(padded, data, size);
    (void)detail::kUtf8BlocksTable[isa_code_](padded, 1U, state_);
  }

  bool has_error() const noexcept { return state_.failed; }

  bool check_eof() const noexcept {
    if (state_.failed) {
      return false;
    }
    return detail::kUtf8FinishTable[isa_code_](state_);
  }

 private:
  detail::utf8_state state_{};
  std::uint32_t isa_code_ = 1U;
};

// Validates raw bytes as strict RFC 3629 UTF-8 (ASCII fast path, SIMD block
// classification, tail padding, runtime ISA dispatch). On failure offset is
// the lead byte of the first ill-formed sequence, following the scanner error
// contract.
inline utf8_validation_result validate_utf8(std::string_view text) noexcept {
  utf8_checker checker;
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size >= 64U) {
    checker.check_blocks(data, size / 64U);
  }
  const std::size_t tail = size % 64U;
  if (!checker.has_error() && tail != 0U) {
    checker.check_tail(data + size - tail, tail);
  }
  if (checker.check_eof()) {
    return utf8_validation_result{true, 0};
  }
  return utf8_validation_result{false,
                                detail::utf8_error_offset_scalar(text)};
}

inline bool is_valid_utf8(std::string_view text) noexcept {
  return validate_utf8(text).valid;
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
