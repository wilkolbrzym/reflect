module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

export module reflect.json.float_format;

// Deterministic shortest round-trip decimal formatting for finite binary32 and
// binary64 values. The shortest-decimal conversion follows the algorithm
// described by Victor Zverovich's Zmij (MIT license; see NOTICE); the cached
// powers-of-ten and exponent-shift tables are generated from exact integer
// arithmetic. Rendering matches libstdc++ std::to_chars' default ("plain")
// shortest form so existing JSON bytes are preserved for doubles, while floats
// use their own shortest form instead of being promoted.

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_FLOAT_ALWAYS_INLINE [[gnu::always_inline]] inline
#define REFLECT_FLOAT_NOINLINE [[gnu::noinline]]
#elif defined(_MSC_VER)
#define REFLECT_FLOAT_ALWAYS_INLINE __forceinline
#define REFLECT_FLOAT_NOINLINE __declspec(noinline)
#else
#define REFLECT_FLOAT_ALWAYS_INLINE inline
#define REFLECT_FLOAT_NOINLINE
#endif

namespace reflect::json::detail::float_format {

// Portable 128-bit unsigned integer for compilers without __int128. The
// operations cover the subset used by the exact decimal formatting paths and
// wrap modulo 2^128 like an unsigned 128-bit builtin. The type is compiled
// unconditionally so tests can verify it against the native __int128 path.
struct portable_uint128_t {
  std::uint64_t hi = 0;
  std::uint64_t lo = 0;

  constexpr portable_uint128_t() noexcept = default;
  constexpr portable_uint128_t(std::uint64_t value) noexcept : lo(value) {}
  constexpr portable_uint128_t(std::uint64_t high, std::uint64_t low) noexcept
      : hi(high), lo(low) {}

  explicit constexpr operator std::uint64_t() const noexcept { return lo; }
};

inline constexpr std::uint64_t portable_mul64_hi(std::uint64_t x,
                                                 std::uint64_t y) noexcept {
  const std::uint64_t x_lo = static_cast<std::uint32_t>(x);
  const std::uint64_t x_hi = x >> 32U;
  const std::uint64_t y_lo = static_cast<std::uint32_t>(y);
  const std::uint64_t y_hi = y >> 32U;
  const std::uint64_t p0 = x_lo * y_lo;
  const std::uint64_t p1 = x_lo * y_hi;
  const std::uint64_t p2 = x_hi * y_lo;
  const std::uint64_t p3 = x_hi * y_hi;
  const std::uint64_t middle =
      (p0 >> 32U) + static_cast<std::uint32_t>(p1) +
      static_cast<std::uint32_t>(p2);
  return p3 + (p1 >> 32U) + (p2 >> 32U) + (middle >> 32U);
}

inline constexpr portable_uint128_t operator*(
    portable_uint128_t left, std::uint64_t right) noexcept {
  const std::uint64_t low = left.lo * right;
  const std::uint64_t high =
      portable_mul64_hi(left.lo, right) + left.hi * right;
  return {high, low};
}

inline constexpr portable_uint128_t operator*(
    std::uint64_t left, portable_uint128_t right) noexcept {
  return right * left;
}

inline constexpr portable_uint128_t operator+(
    portable_uint128_t left, portable_uint128_t right) noexcept {
  const std::uint64_t low = left.lo + right.lo;
  return {left.hi + right.hi + (low < left.lo ? 1ULL : 0ULL), low};
}

inline constexpr portable_uint128_t operator-(
    portable_uint128_t left, portable_uint128_t right) noexcept {
  const std::uint64_t low = left.lo - right.lo;
  return {left.hi - right.hi - (left.lo < right.lo ? 1ULL : 0ULL), low};
}

inline constexpr portable_uint128_t& operator-=(
    portable_uint128_t& left, portable_uint128_t right) noexcept {
  left = left - right;
  return left;
}

inline constexpr portable_uint128_t operator<<(
    portable_uint128_t value, unsigned shift) noexcept {
  if (shift == 0U) {
    return value;
  }
  if (shift >= 128U) {
    return {};
  }
  if (shift >= 64U) {
    return {value.lo << (shift - 64U), 0};
  }
  return {(value.hi << shift) | (value.lo >> (64U - shift)),
          value.lo << shift};
}

inline constexpr portable_uint128_t operator>>(
    portable_uint128_t value, unsigned shift) noexcept {
  if (shift == 0U) {
    return value;
  }
  if (shift >= 128U) {
    return {};
  }
  if (shift >= 64U) {
    return {0, value.hi >> (shift - 64U)};
  }
  return {value.hi >> shift,
          (value.lo >> shift) | (value.hi << (64U - shift))};
}

inline constexpr bool operator==(portable_uint128_t left,
                                 portable_uint128_t right) noexcept {
  return left.hi == right.hi && left.lo == right.lo;
}

inline constexpr bool operator!=(portable_uint128_t left,
                                 portable_uint128_t right) noexcept {
  return !(left == right);
}

inline constexpr bool operator<=(portable_uint128_t left,
                                 portable_uint128_t right) noexcept {
  return left.hi < right.hi ||
         (left.hi == right.hi && left.lo <= right.lo);
}

inline constexpr bool operator>=(portable_uint128_t left,
                                 portable_uint128_t right) noexcept {
  return right <= left;
}

inline constexpr bool operator<(portable_uint128_t left,
                                portable_uint128_t right) noexcept {
  return left.hi < right.hi ||
         (left.hi == right.hi && left.lo < right.lo);
}

#if defined(__SIZEOF_INT128__)
__extension__ using native_uint128_t = unsigned __int128;
#endif

#if defined(__SIZEOF_INT128__) && !defined(REFLECT_FORCE_PORTABLE_UINT128)
using selected_uint128_t = native_uint128_t;
#else
using selected_uint128_t = portable_uint128_t;
#endif

inline constexpr std::uint32_t pow10_table_size = 649U;
inline constexpr std::uint32_t exp_shift_table_size = 2048U;

struct pow10_significand {
  std::uint64_t hi;
  std::uint64_t lo;
};

// Precomputed normalized 128-bit significands of 10**e, e in [-307, 341],
// and per-binary-exponent shifts into the double significand grid. Defined in
// the implementation unit.
extern const pow10_significand pow10_table[pow10_table_size];
extern const unsigned char exp_shift_table[exp_shift_table_size];

inline constexpr std::uint32_t exp_string_table_size = 633U;

struct exp_string_entry {
  char text[7];
  unsigned char length;
};

// Precomputed scientific-notation exponent spellings ("e+05", "e-324").
// Defined in the implementation unit.
extern const exp_string_entry exp_string_table[exp_string_table_size];

// Powers of ten used for decimal digit counts and exact-integer reuse checks.
inline constexpr std::uint64_t pow10_u64[20] = {
    1ULL,
    10ULL,
    100ULL,
    1000ULL,
    10000ULL,
    100000ULL,
    1000000ULL,
    10000000ULL,
    100000000ULL,
    1000000000ULL,
    10000000000ULL,
    100000000000ULL,
    1000000000000ULL,
    10000000000000ULL,
    100000000000000ULL,
    1000000000000000ULL,
    10000000000000000ULL,
    100000000000000000ULL,
    1000000000000000000ULL,
    10000000000000000000ULL};

// 64-bit reciprocals of 10**k (k in [1, 18]) rounded up, used to divide
// 17-digit significands without a hardware 64-bit division. The product's
// high half can be one above the quotient for values below 10**18, which the
// caller corrects with one multiply.
inline constexpr std::uint64_t pow10_reciprocal[19] = {
    0ULL,
    1844674407370955162ULL, 184467440737095517ULL, 18446744073709552ULL,
    1844674407370956ULL, 184467440737096ULL, 18446744073710ULL,
    1844674407371ULL, 184467440738ULL, 18446744074ULL, 1844674408ULL,
    184467441ULL, 18446745ULL, 1844675ULL, 184468ULL, 18447ULL, 1845ULL,
    185ULL, 19ULL};

inline constexpr char digit_pairs[] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

// Offsets that turn the top four bits of the fractional part into the rounded
// decimal digit: (fraction + offsets[top4]) >> 60. The float table truncates
// the fraction to 32 bits; its entry 2 compensates for the truncation.
inline constexpr std::uint64_t digit_offsets[16] = {
    0x0333333333333333ULL, 0ULL, 0xf99999999999999aULL,
    0xf000000000000000ULL, 0xefffffffffffffffULL, 0xe666666666666667ULL,
    0xe000000000000000ULL, 0xdccccccccccccccdULL, 0xd333333333333333ULL,
    0xd000000000000000ULL, 0xc99999999999999aULL, 0xc000000000000000ULL,
    0xc000000000000000ULL, 0xb666666666666667ULL, 0xb000000000000000ULL,
    0xaccccccccccccccdULL};

inline constexpr std::uint32_t float_digit_offsets[16] = {
    0x03333333U, 0x00000000U, 0xf999999aU, 0xf0000000U,
    0xefffffffU, 0xe6666666U, 0xe0000000U, 0xdcccccccU,
    0xd3333333U, 0xd0000000U, 0xc9999999U, 0xc0000000U,
    0xc0000000U, 0xb6666666U, 0xb0000000U, 0xacccccccU};

inline std::int32_t compute_dec_exp(std::int32_t bin_exp,
                                    bool regular = true) noexcept {
  const std::int32_t value = bin_exp * 315653 - (regular ? 0 : 131072);
  return value >> 20;
}

inline std::int32_t compute_exp_shift(std::int32_t bin_exp,
                                      std::int32_t dec_exp) noexcept {
  const std::int32_t pow10_bin_exp = (-dec_exp * 217707) >> 16;
  return bin_exp + pow10_bin_exp + 1;
}

// Returns the normalized 128-bit significand of 10**(-dec_exp - 1).
inline pow10_significand pow10_for(std::int32_t dec_exp) noexcept {
  const std::uint32_t index =
      static_cast<std::uint32_t>(306 - dec_exp);
  return pow10_table[index];
}

template <class Wide>
inline std::uint64_t umul128_hi64(std::uint64_t x,
                                  std::uint64_t y) noexcept {
  return static_cast<std::uint64_t>(
      (static_cast<Wide>(x) * y) >> 64U);
}

// Divides a value below 10**18 by 10**power without a hardware division.
template <class Wide>
inline std::uint64_t divide_by_pow10(std::uint64_t value,
                                     std::uint32_t power) noexcept {
  if (power == 0U) {
    return value;
  }
  const std::uint64_t divisor = pow10_u64[power];
  std::uint64_t quotient =
      umul128_hi64<Wide>(value, pow10_reciprocal[power]);
  if (quotient * divisor > value) {
    --quotient;
  }
  return quotient;
}

template <class Wide>
inline std::uint64_t umul128_add_hi64(std::uint64_t x, std::uint64_t y,
                                      std::uint64_t addend) noexcept {
  return static_cast<std::uint64_t>(
      (static_cast<Wide>(x) * y + addend) >> 64U);
}

struct uint128_value {
  std::uint64_t hi;
  std::uint64_t lo;
};

// Returns the high 128 bits of the 192-bit product (x_hi:x_lo) * y.
template <class Wide>
inline uint128_value umul192_hi128(std::uint64_t x_hi, std::uint64_t x_lo,
                                   std::uint64_t y) noexcept {
  const Wide product = static_cast<Wide>(x_hi) * y;
  const std::uint64_t product_low = static_cast<std::uint64_t>(product);
  const std::uint64_t lo =
      product_low +
      static_cast<std::uint64_t>((static_cast<Wide>(x_lo) * y) >> 64U);
  const std::uint64_t hi =
      static_cast<std::uint64_t>(product >> 64U) +
      (lo < product_low ? 1ULL : 0ULL);
  return {hi, lo};
}

struct decimal64 {
  std::uint64_t significand;
  std::int32_t exponent;
  std::uint32_t last_digit;
  bool has_last_digit;
};

// Converts a finite nonzero binary64 to its shortest round-trip decimal. The
// returned mantissa is padded with one trailing decimal digit (zero unless
// rounding produced a nonzero final digit); callers canonicalize the digits.
template <class Wide>
inline decimal64 shortest_decimal64(std::uint64_t fraction_bits,
                                    std::uint32_t raw_exp) noexcept {
  const bool subnormal = raw_exp == 0U;
  const std::uint64_t bin_sig =
      subnormal ? fraction_bits : ((1ULL << 52U) | fraction_bits);
  const std::int32_t bin_exp =
      static_cast<std::int32_t>(subnormal ? 1U : raw_exp) - 1075;
  const bool regular = subnormal || fraction_bits != 0ULL;

  std::int32_t dec_exp;
  std::uint64_t integral;
  std::uint64_t digit;
  bool has_last_digit;
  if (!regular) {
    dec_exp = compute_dec_exp(bin_exp, false);
    const std::int32_t exp_shift =
        compute_exp_shift(bin_exp, dec_exp + 1);
    const pow10_significand pow10 = pow10_for(dec_exp);
    const unsigned frac_shift =
        static_cast<unsigned>(exp_shift + 52);
    std::uint64_t fractional = pow10.hi << frac_shift;
    fractional |= pow10.lo >> (64U - frac_shift);
    const std::uint64_t half_ulp =
        pow10.hi >> static_cast<unsigned>(1 - exp_shift);
    integral = half_ulp >> (63U - 52U);
    const bool round_up = half_ulp > ~0ULL - fractional;
    const bool round_down = (half_ulp >> 1U) > fractional;
    integral += round_up ? 1ULL : 0ULL;
    digit = umul128_add_hi64<Wide>(fractional, 10ULL, (1ULL << 63U) - 1ULL);
    const std::uint64_t lo =
        umul128_hi64<Wide>(fractional - (half_ulp >> 1U), 10ULL) + 1ULL;
    if (digit < lo) {
      digit = lo;
    }
    has_last_digit = (round_up + round_down) == 0;
  } else {
    dec_exp = compute_dec_exp(bin_exp);
    const unsigned shift =
        exp_shift_table[static_cast<std::uint32_t>(bin_exp + 1075)];
    const pow10_significand pow10 = pow10_for(dec_exp);
    const uint128_value product =
        umul192_hi128<Wide>(pow10.hi, pow10.lo, bin_sig << shift);
    integral = product.hi >> 9U;
    const std::uint64_t fractional =
        (product.hi << 55U) | (product.lo >> 9U);
    const std::uint64_t even = 1ULL - (bin_sig & 1ULL);
    const std::uint64_t half_ulp =
        (pow10.hi >> static_cast<unsigned>(10U - shift)) + even;
    const bool round_up = fractional + half_ulp < fractional;
    const bool round_down = half_ulp > fractional;
    integral += round_up ? 1ULL : 0ULL;
    const std::uint64_t offset =
        digit_offsets[(product.hi >> 5U) & 15U];
    digit = (fractional + offset) >> 60U;
    has_last_digit = (round_up + round_down) == 0;
  }
  return {integral, dec_exp, static_cast<std::uint32_t>(digit), has_last_digit};
}

// Converts a finite nonzero binary32 to its shortest round-trip decimal with
// the same trailing-digit convention as shortest_decimal64.
template <class Wide>
inline decimal64 shortest_decimal32(std::uint32_t fraction_bits,
                                    std::uint32_t raw_exp) noexcept {
  const bool subnormal = raw_exp == 0U;
  const std::uint32_t bin_sig =
      subnormal ? fraction_bits : ((1U << 23U) | fraction_bits);
  const std::int32_t bin_exp =
      static_cast<std::int32_t>(subnormal ? 1U : raw_exp) - 150;
  const bool regular = subnormal || fraction_bits != 0U;

  std::int32_t dec_exp;
  std::uint64_t integral;
  std::uint32_t digit;
  bool has_last_digit;
  if (!regular) {
    dec_exp = compute_dec_exp(bin_exp, false);
    const std::int32_t exp_shift =
        compute_exp_shift(bin_exp, dec_exp + 1);
    const pow10_significand pow10 = pow10_for(dec_exp);
    const unsigned frac_shift =
        static_cast<unsigned>(exp_shift + 23);
    const std::uint64_t fractional = pow10.hi << frac_shift;
    const std::uint64_t half_ulp =
        pow10.hi >> static_cast<unsigned>(1 - exp_shift);
    integral = half_ulp >> (63U - 23U);
    const bool round_up = half_ulp > ~0ULL - fractional;
    const bool round_down = (half_ulp >> 1U) > fractional;
    integral += round_up ? 1ULL : 0ULL;
    digit = static_cast<std::uint32_t>(
        umul128_add_hi64<Wide>(fractional, 10ULL, (1ULL << 63U) - 1ULL));
    const std::uint64_t lo =
        umul128_hi64<Wide>(fractional - (half_ulp >> 1U), 10ULL) + 1ULL;
    if (digit < lo) {
      digit = static_cast<std::uint32_t>(lo);
    }
    has_last_digit = (round_up + round_down) == 0;
  } else {
    dec_exp = compute_dec_exp(bin_exp);
    const unsigned shift =
        exp_shift_table[static_cast<std::uint32_t>(bin_exp + 1075)] +
        32U - 9U;
    const pow10_significand pow10 = pow10_for(dec_exp);
    const std::uint64_t product =
        umul128_hi64<Wide>(pow10.hi, static_cast<std::uint64_t>(bin_sig) << shift);
    integral = product >> 32U;
    const std::uint32_t fractional = static_cast<std::uint32_t>(product);
    const std::uint64_t even = 1ULL - (bin_sig & 1U);
    const std::uint32_t half_ulp = static_cast<std::uint32_t>(
        (pow10.hi >> (65U - shift)) + even);
    const bool round_up =
        static_cast<std::uint32_t>(fractional + half_ulp) < fractional;
    const bool round_down = half_ulp > fractional;
    integral += round_up ? 1ULL : 0ULL;
    const std::uint32_t offset =
        float_digit_offsets[fractional >> 28U];
    digit = static_cast<std::uint32_t>(
        fractional + offset) >> 28U;
    has_last_digit = (round_up + round_down) == 0;
  }
  return {integral, dec_exp, static_cast<std::uint32_t>(digit), has_last_digit};
}

inline constexpr std::uint32_t div10000_sig = 0xD1B71759U;

// value / 100 for value < 10000.
REFLECT_FLOAT_ALWAYS_INLINE std::uint32_t div100(std::uint32_t value) noexcept {
  return static_cast<std::uint32_t>(
      (static_cast<std::uint64_t>(value) * 5243ULL) >> 19U);
}

// value / 10000 for value < 100000000.
REFLECT_FLOAT_ALWAYS_INLINE std::uint32_t div10000(std::uint32_t value) noexcept {
  return static_cast<std::uint32_t>(
      (static_cast<std::uint64_t>(value) * div10000_sig) >> 45U);
}

// value / 100000000 for all 64-bit values.
template <class Wide>
REFLECT_FLOAT_ALWAYS_INLINE std::uint64_t div100000000(std::uint64_t value) noexcept {
  return static_cast<std::uint64_t>(
      (static_cast<Wide>(value) * 0xABCC77118461CEFDULL) >> 90U);
}

REFLECT_FLOAT_ALWAYS_INLINE void store8(char* out, const char* source) noexcept {
  std::memcpy(out, source, 8U);
}

REFLECT_FLOAT_ALWAYS_INLINE void store4(char* out, const char* source) noexcept {
  std::memcpy(out, source, 4U);
}

REFLECT_FLOAT_ALWAYS_INLINE void store2(char* out, const char* source) noexcept {
  std::memcpy(out, source, 2U);
}

REFLECT_FLOAT_ALWAYS_INLINE void write_four_digits(char* out, std::uint32_t value) noexcept {
  const std::uint32_t high = div100(value);
  const std::uint32_t low = value - high * 100U;
  out[0] = digit_pairs[high * 2U];
  out[1] = digit_pairs[high * 2U + 1U];
  out[2] = digit_pairs[low * 2U];
  out[3] = digit_pairs[low * 2U + 1U];
}

REFLECT_FLOAT_ALWAYS_INLINE void write_eight_digits(char* out, std::uint32_t value) noexcept {
  const std::uint32_t high = div10000(value);
  const std::uint32_t low = value - high * 10000U;
  write_four_digits(out, high);
  write_four_digits(out + 4, low);
}

// Copies exactly `count` bytes (1..17) using fixed-width overlapping stores.
REFLECT_FLOAT_ALWAYS_INLINE void copy_exact(char* out, const char* source,
                       std::uint32_t count) noexcept {
  if (count >= 8U) {
    store8(out, source);
    if (count > 8U) {
      if (count <= 16U) {
        store8(out + count - 8U, source + count - 8U);
      } else {
        store8(out + 8U, source + 8U);
        out[16] = source[16];
      }
    }
  } else if (count >= 4U) {
    store4(out, source);
    store4(out + count - 4U, source + count - 4U);
  } else if (count >= 2U) {
    store2(out, source);
    store2(out + count - 2U, source + count - 2U);
  } else if (count != 0U) {
    out[0] = source[0];
  }
}

REFLECT_FLOAT_ALWAYS_INLINE char* write_zeros(char* out, std::uint32_t count) noexcept {
  static constexpr char zeros8[] = "00000000";
  static constexpr char zeros4[] = "0000";
  static constexpr char zeros2[] = "00";
  while (count >= 8U) {
    store8(out, zeros8);
    out += 8;
    count -= 8U;
  }
  if (count >= 4U) {
    store4(out, zeros4);
    out += 4;
    count -= 4U;
  }
  if (count >= 2U) {
    store2(out, zeros2);
    out += 2;
    count -= 2U;
  }
  if (count != 0U) {
    *out++ = '0';
  }
  return out;
}

template <class Wide>
inline char* fill_digits_right(char* end, std::uint64_t value) noexcept {
  while (value >= 100000000ULL) {
    const std::uint64_t high = div100000000<Wide>(value);
    const std::uint32_t low = static_cast<std::uint32_t>(
        value - high * 100000000ULL);
    write_eight_digits(end - 8, low);
    end -= 8;
    value = high;
  }
  std::uint32_t remaining = static_cast<std::uint32_t>(value);
  if (remaining >= 10000U) {
    const std::uint32_t quotient = div10000(remaining);
    const std::uint32_t remainder = remaining - quotient * 10000U;
    write_four_digits(end - 4, remainder);
    end -= 4;
    remaining = quotient;
  }
  if (remaining >= 1000U) {
    end -= 4;
    write_four_digits(end, remaining);
  } else if (remaining >= 100U) {
    end -= 3;
    const std::uint32_t high = div100(remaining);
    const std::uint32_t low = remaining - high * 100U;
    end[0] = static_cast<char>('0' + high);
    end[1] = digit_pairs[low * 2U];
    end[2] = digit_pairs[low * 2U + 1U];
  } else if (remaining >= 10U) {
    end -= 2;
    const std::uint32_t pair = remaining * 2U;
    end[0] = digit_pairs[pair];
    end[1] = digit_pairs[pair + 1U];
  } else {
    *--end = static_cast<char>('0' + remaining);
  }
  return end;
}

inline std::uint32_t strip_trailing_zeros(std::uint64_t& value) noexcept;
inline std::uint32_t decimal_length_u64(std::uint64_t value) noexcept;

struct formatted_decimal {
  const char* first;
  std::uint32_t length;
  std::uint32_t trailing_zeros;
};

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-WTU-local-entity-exposure"
#endif

#if defined(__SSE2__)
// Converts two groups of eight digits (hi and lo, each below 100000000) to
// sixteen packed BCD digits, most significant first.
inline __m128i decimal_digits16(std::uint32_t hi, std::uint32_t lo) noexcept {
  const __m128i div10k = _mm_set1_epi64x(109951163LL);
  const __m128i neg10k = _mm_set1_epi64x(4294957296LL);
  const __m128i x = _mm_set_epi64x(hi, lo);
  const __m128i y = _mm_add_epi64(
      x, _mm_mul_epu32(neg10k,
                       _mm_srli_epi64(_mm_mul_epu32(x, div10k), 40)));
  const __m128i ordered = _mm_shuffle_epi32(y, _MM_SHUFFLE(0, 1, 2, 3));
  const __m128i divided = _mm_srli_epi16(
      _mm_mulhi_epu16(ordered, _mm_set1_epi32(5243)), 3);
  const __m128i remainder =
      _mm_sub_epi16(ordered, _mm_mullo_epi16(divided, _mm_set1_epi32(100)));
  const __m128i pairs =
      _mm_or_si128(_mm_slli_epi32(remainder, 16), divided);
  const __m128i bcd = _mm_sub_epi16(
      _mm_slli_epi16(pairs, 8),
      _mm_mullo_epi16(_mm_set1_epi16(2559),
                      _mm_mulhi_epu16(pairs, _mm_set1_epi16(6554))));
  return bcd;
}
#endif

// Writes the significant decimal digits of a nonzero value below 10**17 into
// `buffer` and returns the digit range together with the count of trailing
// zeros removed. The SSE2 path converts sixteen digits at once and derives
// both digit bounds from the packed nonzero mask.
template <class Wide>
REFLECT_FLOAT_ALWAYS_INLINE formatted_decimal format_decimal_digits(
    std::uint64_t value, char* buffer) noexcept {
#if defined(__SSE2__)
  const std::uint64_t high = value / 100000000ULL;
  const std::uint32_t low =
      static_cast<std::uint32_t>(value - high * 100000000ULL);
  const std::uint32_t top =
      static_cast<std::uint32_t>(high / 100000000ULL);
  const std::uint32_t middle =
      static_cast<std::uint32_t>(high - top * 100000000ULL);
  const __m128i bcd = decimal_digits16(middle, low);
  const std::uint32_t mask = static_cast<std::uint32_t>(_mm_movemask_epi8(
      _mm_cmpgt_epi8(bcd, _mm_setzero_si128())));
  const __m128i ascii = _mm_or_si128(bcd, _mm_set1_epi8('0'));
  // GCC 16 lowers the vector assignment inside _mm_storeu_si128 to an
  // aligned movaps store despite the unaligned pointer type. Use a builtin
  // memcpy so both GCC and Clang emit an unaligned vector store.
#if defined(__GNUC__) || defined(__clang__)
  __builtin_memcpy(buffer + 1, &ascii, sizeof(ascii));
#else
  std::memcpy(buffer + 1, &ascii, sizeof(ascii));
#endif
  if (top != 0U) {
    buffer[0] = static_cast<char>('0' + top);
    if (mask == 0U) {
      return {buffer, 1U, 16U};
    }
    const std::uint32_t last =
        31U - static_cast<std::uint32_t>(std::countl_zero(mask));
    return {buffer, last + 2U, 15U - last};
  }
  if (mask == 0U) {
    buffer[1] = '0';
    return {buffer + 1, 1U, 0U};
  }
  const std::uint32_t lead =
      static_cast<std::uint32_t>(std::countr_zero(mask));
  const std::uint32_t last =
      31U - static_cast<std::uint32_t>(std::countl_zero(mask));
  return {buffer + 1 + lead, last - lead + 1U, 15U - last};
#else
  std::uint64_t remaining = value;
  const std::uint32_t trailing = strip_trailing_zeros(remaining);
  const std::uint32_t length = decimal_length_u64(remaining);
  fill_digits_right<Wide>(buffer + length, remaining);
  return {buffer, length, trailing};
#endif
}

// Writes the significant decimal digits of a nonzero binary32 significand
// below 10**9. The 32-bit division keeps the nine-digit conversion to one
// multiply-based split before the shared sixteen-digit BCD conversion.
template <class Wide>
REFLECT_FLOAT_ALWAYS_INLINE formatted_decimal format_decimal_digits32(
    std::uint32_t value, char* buffer) noexcept {
#if defined(__SSE2__)
  const std::uint32_t top = value / 100000000U;
  const std::uint32_t low = value - top * 100000000U;
  const __m128i bcd = decimal_digits16(top, low);
  const std::uint32_t mask = static_cast<std::uint32_t>(_mm_movemask_epi8(
      _mm_cmpgt_epi8(bcd, _mm_setzero_si128())));
  const __m128i ascii = _mm_or_si128(bcd, _mm_set1_epi8('0'));
#if defined(__GNUC__) || defined(__clang__)
  __builtin_memcpy(buffer + 1, &ascii, sizeof(ascii));
#else
  std::memcpy(buffer + 1, &ascii, sizeof(ascii));
#endif
  if (mask == 0U) {
    buffer[1] = '0';
    return {buffer + 1, 1U, 0U};
  }
  const std::uint32_t lead =
      static_cast<std::uint32_t>(std::countr_zero(mask));
  const std::uint32_t last =
      31U - static_cast<std::uint32_t>(std::countl_zero(mask));
  return {buffer + 1 + lead, last - lead + 1U, 15U - last};
#else
  return format_decimal_digits<Wide>(value, buffer);
#endif
}

// Writes the significant decimal digits of a nonzero 16-digit significand
// below 10**16. The full 128-bit field is converted in one BCD pass, and the
// leading/trailing zero bounds come from the packed nonzero mask.
template <class Wide>
REFLECT_FLOAT_ALWAYS_INLINE formatted_decimal format_decimal_digits16(
    std::uint64_t value, char* buffer) noexcept {
#if defined(__SSE2__)
  const std::uint64_t high = value / 100000000ULL;
  const std::uint32_t low =
      static_cast<std::uint32_t>(value - high * 100000000ULL);
  const std::uint32_t middle = static_cast<std::uint32_t>(high);
  const __m128i bcd = decimal_digits16(middle, low);
  const std::uint32_t mask = static_cast<std::uint32_t>(_mm_movemask_epi8(
      _mm_cmpgt_epi8(bcd, _mm_setzero_si128())));
  const __m128i ascii = _mm_or_si128(bcd, _mm_set1_epi8('0'));
#if defined(__GNUC__) || defined(__clang__)
  __builtin_memcpy(buffer + 1, &ascii, sizeof(ascii));
#else
  std::memcpy(buffer + 1, &ascii, sizeof(ascii));
#endif
  if (mask == 0U) {
    buffer[1] = '0';
    return {buffer + 1, 1U, 0U};
  }
  const std::uint32_t lead =
      static_cast<std::uint32_t>(std::countr_zero(mask));
  const std::uint32_t last =
      31U - static_cast<std::uint32_t>(std::countl_zero(mask));
  return {buffer + 1 + lead, last - lead + 1U, 15U - last};
#else
  return format_decimal_digits<Wide>(value, buffer);
#endif
}

// Writes the significant decimal digits of a nonzero 8-digit significand
// below 10**8, avoiding the multi-limb split.
template <class Wide>
REFLECT_FLOAT_ALWAYS_INLINE formatted_decimal format_decimal_digits8(
    std::uint32_t value, char* buffer) noexcept {
#if defined(__SSE2__)
  const __m128i bcd = decimal_digits16(0U, value);
  const std::uint32_t mask = static_cast<std::uint32_t>(_mm_movemask_epi8(
      _mm_cmpgt_epi8(bcd, _mm_setzero_si128())));
  const __m128i ascii = _mm_or_si128(bcd, _mm_set1_epi8('0'));
#if defined(__GNUC__) || defined(__clang__)
  __builtin_memcpy(buffer + 1, &ascii, sizeof(ascii));
#else
  std::memcpy(buffer + 1, &ascii, sizeof(ascii));
#endif
  if (mask == 0U) {
    buffer[1] = '0';
    return {buffer + 1, 1U, 0U};
  }
  const std::uint32_t lead =
      static_cast<std::uint32_t>(std::countr_zero(mask));
  const std::uint32_t last =
      31U - static_cast<std::uint32_t>(std::countl_zero(mask));
  return {buffer + 1 + lead, last - lead + 1U, 15U - last};
#else
  return format_decimal_digits<Wide>(value, buffer);
#endif
}

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

// Counts and removes trailing decimal zeros from a nonzero value.
inline std::uint32_t strip_trailing_zeros(std::uint64_t& value) noexcept {
  std::uint32_t count = 0U;
  if (value % 100000000ULL == 0ULL) {
    value /= 100000000ULL;
    count += 8U;
    if (value % 100000000ULL == 0ULL) {
      value /= 100000000ULL;
      count += 8U;
    }
  }
  if (value % 10000ULL == 0ULL) {
    value /= 10000ULL;
    count += 4U;
  }
  if (value % 100ULL == 0ULL) {
    value /= 100ULL;
    count += 2U;
  }
  if (value % 10ULL == 0ULL) {
    value /= 10ULL;
    count += 1U;
  }
  return count;
}

inline std::uint32_t decimal_length_u64(std::uint64_t value) noexcept {
  const unsigned bits =
      64U - static_cast<unsigned>(std::countl_zero(value));
  const std::uint32_t estimate = (bits * 1233U) >> 12U;
  return estimate +
         (value >= pow10_u64[estimate] ? 1U : 0U);
}

// Writes `value` in base ten directly into `out` without a temporary.
template <class Wide>
inline char* write_u64(char* out, std::uint64_t value) noexcept {
  if (value == 0ULL) {
    *out = '0';
    return out + 1;
  }
  const std::uint32_t length = decimal_length_u64(value);
  fill_digits_right<Wide>(out + length, value);
  return out + length;
}

// Writes a 128-bit exact integer directly into `out`. Fixed-notation doubles
// reach this with at most 22 decimal digits, so the high 64-bit limb is small.
template <class Wide>
REFLECT_FLOAT_NOINLINE char* write_uint128(char* out, Wide value) noexcept {
  if (value <= static_cast<Wide>(UINT64_MAX)) {
    return write_u64<Wide>(out, static_cast<std::uint64_t>(value));
  }
  constexpr std::uint64_t base = 10000000000000000000ULL;
  constexpr std::uint64_t reciprocal_lo = 0xD83C94FB6D2AC34AULL;
  const std::uint64_t low_limb = static_cast<std::uint64_t>(value);
  const std::uint64_t high_limb =
      static_cast<std::uint64_t>(value >> 64U);
  const std::uint64_t product_hi = static_cast<std::uint64_t>(
      (static_cast<Wide>(low_limb) * reciprocal_lo) >> 64U);
  const Wide middle =
      static_cast<Wide>(high_limb) * reciprocal_lo +
      static_cast<Wide>(low_limb) + product_hi;
  std::uint64_t quotient = high_limb + static_cast<std::uint64_t>(middle >> 64U);
  Wide remainder =
      value - static_cast<Wide>(quotient) * base;
  if (remainder >= base) {
    ++quotient;
    remainder -= base;
  }
  char* cursor = write_u64<Wide>(out, quotient);
  char* const low_end = cursor + 19;
  const char* const low_first =
      fill_digits_right<Wide>(low_end, static_cast<std::uint64_t>(remainder));
  write_zeros(cursor, static_cast<std::uint32_t>(low_first - cursor));
  return low_end;
}

REFLECT_FLOAT_ALWAYS_INLINE bool use_fixed_format(std::uint32_t length,
                             std::int32_t exponent) noexcept {
  const bool single = length == 1U;
  const std::int32_t lower =
      -static_cast<std::int32_t>(length) - 3 +
      (single ? 1 : 0);
  const std::int32_t upper = single ? 4 : 5;
  return exponent >= lower && exponent <= upper;
}

// Emits shortest significant digits in scientific notation.
REFLECT_FLOAT_ALWAYS_INLINE char* emit_scientific(
    char* out, bool negative, const char* digits, std::uint32_t length,
    std::int32_t exponent) noexcept {
  *out = '-';
  out += negative ? 1U : 0U;
  const std::int32_t scientific_exponent =
      exponent + static_cast<std::int32_t>(length) - 1;
  out[0] = digits[0];
  char* exponent_out = out + 1;
  if (length > 1U) {
    out[1] = '.';
    copy_exact(out + 2, digits + 1, length - 1U);
    exponent_out = out + length + 1;
  }
  const exp_string_entry& entry =
      exp_string_table[static_cast<std::uint32_t>(scientific_exponent + 324)];
  store4(exponent_out, entry.text);
  exponent_out[entry.length - 1U] = entry.text[entry.length - 1U];
  return exponent_out + entry.length;
}

// Emits shortest significant digits in fixed notation with a negative
// exponent (fixed positive exponents are handled by the exact-integer path).
REFLECT_FLOAT_ALWAYS_INLINE char* emit_fixed_negative(
    char* out, bool negative, const char* digits, std::uint32_t length,
    std::int32_t exponent) noexcept {
  *out = '-';
  out += negative ? 1U : 0U;
  const std::int32_t leading =
      exponent + static_cast<std::int32_t>(length) - 1;
  if (leading < 0) {
    const std::uint32_t zeros =
        static_cast<std::uint32_t>(-leading - 1);
    out[0] = '0';
    out[1] = '.';
    char* const target = write_zeros(out + 2, zeros);
    copy_exact(target, digits, length);
    return target + length;
  }
  const std::uint32_t split = static_cast<std::uint32_t>(leading + 1);
  copy_exact(out, digits, split);
  out[split] = '.';
  copy_exact(out + split + 1, digits + split, length - split);
  return out + length + 1;
}

template <class Wide>
inline char* write_double_impl(char* out, double value) noexcept {
  std::uint64_t bits = 0U;
  std::memcpy(&bits, &value, sizeof(bits));
  const bool negative = (bits >> 63U) != 0U;
  const std::uint32_t ieee_exponent =
      static_cast<std::uint32_t>((bits >> 52U) & 0x7FFULL);
  const std::uint64_t ieee_mantissa = bits & ((1ULL << 52U) - 1ULL);
  if (ieee_exponent == 0x7FFU) {
    return out;
  }
  if (ieee_exponent == 0U && ieee_mantissa == 0ULL) {
    if (negative) {
      *out++ = '-';
    }
    *out++ = '0';
    return out;
  }
  if (ieee_exponent != 0U) {
    const std::int32_t e2 =
        static_cast<std::int32_t>(ieee_exponent) - 1075;
    if (e2 <= 0 && e2 >= -52) {
      const std::uint64_t m2 = (1ULL << 52U) | ieee_mantissa;
      const unsigned shift = static_cast<unsigned>(-e2);
      const std::uint64_t mask =
          shift == 0U ? 0ULL : ((1ULL << shift) - 1ULL);
      if ((m2 & mask) == 0ULL) {
        const std::uint64_t exact = m2 >> shift;
        char digits[24] = {};
        const formatted_decimal formatted =
            format_decimal_digits<Wide>(exact, digits);
        const std::uint32_t trailing = formatted.trailing_zeros;
        const std::int32_t exponent = static_cast<std::int32_t>(trailing);
        if (use_fixed_format(formatted.length, exponent) && exponent >= 0) {
          if (negative) {
            *out++ = '-';
          }
          copy_exact(out, formatted.first, formatted.length);
          out += formatted.length;
          return write_zeros(out, static_cast<std::uint32_t>(exponent));
        }
        if (use_fixed_format(formatted.length, exponent)) {
          return emit_fixed_negative(out, negative, formatted.first,
                                     formatted.length, exponent);
        }
        return emit_scientific(out, negative, formatted.first,
                               formatted.length, exponent);
      }
    }
  }
  const decimal64 decimal =
      shortest_decimal64<Wide>(ieee_mantissa, ieee_exponent);

  char digits[24] = {};
  const formatted_decimal formatted =
      format_decimal_digits16<Wide>(decimal.significand, digits);
  const char* first = formatted.first;
  std::uint32_t length = formatted.length;
  std::int32_t exponent;
  if (decimal.has_last_digit && decimal.last_digit != 0U) {
    exponent = decimal.exponent;
    if (decimal.significand == 0ULL) {
      digits[0] = static_cast<char>('0' + decimal.last_digit);
      first = digits;
      length = 1U;
    } else {
      char* const tail = const_cast<char*>(first) + length +
                         formatted.trailing_zeros;
      *tail = static_cast<char>('0' + decimal.last_digit);
      length = length + formatted.trailing_zeros + 1U;
    }
  } else {
    exponent = decimal.exponent +
               static_cast<std::int32_t>(formatted.trailing_zeros) + 1;
  }
  const bool fixed = use_fixed_format(length, exponent);
  if (fixed && exponent >= 0) {
    std::int32_t e2;
    std::uint64_t m2;
    if (ieee_exponent == 0U) {
      e2 = 1 - 1023 - 52;
      m2 = ieee_mantissa;
    } else {
      e2 = static_cast<std::int32_t>(ieee_exponent) - 1023 - 52;
      m2 = (1ULL << 52U) | ieee_mantissa;
    }
    Wide exact = 0;
    if (e2 >= 0) {
      exact = static_cast<Wide>(m2) << static_cast<unsigned>(e2);
    } else {
      exact = static_cast<Wide>(m2 >> static_cast<unsigned>(-e2));
    }
    if (negative) {
      *out++ = '-';
    }
    std::uint64_t mantissa;
    if (decimal.has_last_digit && decimal.last_digit != 0U) {
      mantissa = decimal.significand == 0ULL
                     ? decimal.last_digit
                     : decimal.significand * 10ULL + decimal.last_digit;
    } else {
      mantissa = divide_by_pow10<Wide>(decimal.significand,
                                       formatted.trailing_zeros);
    }
    const Wide shortest_integer =
        static_cast<Wide>(mantissa) *
        pow10_u64[static_cast<std::uint32_t>(exponent)];
    if (exact == shortest_integer) {
      copy_exact(out, first, length);
      out += length;
      return write_zeros(out, static_cast<std::uint32_t>(exponent));
    }
    return write_uint128<Wide>(out, exact);
  }
  if (fixed) {
    return emit_fixed_negative(out, negative, first, length, exponent);
  }
  return emit_scientific(out, negative, first, length, exponent);
}

template <class Wide>
inline char* write_float_impl(char* out, float value) noexcept {
  std::uint32_t bits = 0U;
  std::memcpy(&bits, &value, sizeof(bits));
  const bool negative = (bits >> 31U) != 0U;
  const std::uint32_t ieee_exponent = (bits >> 23U) & 0xFFU;
  const std::uint32_t ieee_mantissa = bits & ((1U << 23U) - 1U);
  if (ieee_exponent == 0xFFU) {
    return out;
  }
  if (ieee_exponent == 0U && ieee_mantissa == 0U) {
    if (negative) {
      *out++ = '-';
    }
    *out++ = '0';
    return out;
  }
  if (ieee_exponent != 0U) {
    const std::int32_t e2 =
        static_cast<std::int32_t>(ieee_exponent) - 150;
    if (e2 <= 0 && e2 >= -23) {
      const std::uint32_t m2 = (1U << 23U) | ieee_mantissa;
      const unsigned shift = static_cast<unsigned>(-e2);
      const std::uint32_t mask =
          shift == 0U ? 0U : ((1U << shift) - 1U);
      if ((m2 & mask) == 0U) {
        const std::uint64_t exact = static_cast<std::uint64_t>(m2 >> shift);
        char digits[24] = {};
        const formatted_decimal formatted =
            format_decimal_digits8<Wide>(static_cast<std::uint32_t>(exact),
                                         digits);
        const std::uint32_t trailing = formatted.trailing_zeros;
        const std::int32_t exponent = static_cast<std::int32_t>(trailing);
        if (use_fixed_format(formatted.length, exponent) && exponent >= 0) {
          if (negative) {
            *out++ = '-';
          }
          copy_exact(out, formatted.first, formatted.length);
          out += formatted.length;
          return write_zeros(out, static_cast<std::uint32_t>(exponent));
        }
        if (use_fixed_format(formatted.length, exponent)) {
          return emit_fixed_negative(out, negative, formatted.first,
                                     formatted.length, exponent);
        }
        return emit_scientific(out, negative, formatted.first,
                               formatted.length, exponent);
      }
    }
  }
  const decimal64 decimal =
      shortest_decimal32<Wide>(ieee_mantissa, ieee_exponent);

  char digits[24] = {};
  const formatted_decimal formatted =
      format_decimal_digits8<Wide>(
          static_cast<std::uint32_t>(decimal.significand), digits);
  const char* first = formatted.first;
  std::uint32_t length = formatted.length;
  std::int32_t exponent;
  if (decimal.has_last_digit && decimal.last_digit != 0U) {
    exponent = decimal.exponent;
    if (decimal.significand == 0ULL) {
      digits[0] = static_cast<char>('0' + decimal.last_digit);
      first = digits;
      length = 1U;
    } else {
      char* const tail = const_cast<char*>(first) + length +
                         formatted.trailing_zeros;
      *tail = static_cast<char>('0' + decimal.last_digit);
      length = length + formatted.trailing_zeros + 1U;
    }
  } else {
    exponent = decimal.exponent +
               static_cast<std::int32_t>(formatted.trailing_zeros) + 1;
  }
  const bool fixed = use_fixed_format(length, exponent);
  if (fixed && exponent >= 0) {
    std::int32_t e2;
    std::uint32_t m2;
    if (ieee_exponent == 0U) {
      e2 = 1 - 127 - 23;
      m2 = ieee_mantissa;
    } else {
      e2 = static_cast<std::int32_t>(ieee_exponent) - 127 - 23;
      m2 = (1U << 23U) | ieee_mantissa;
    }
    Wide exact = 0;
    if (e2 >= 0) {
      exact = static_cast<Wide>(m2) << static_cast<unsigned>(e2);
    } else {
      exact = static_cast<Wide>(m2) >> static_cast<unsigned>(-e2);
    }
    if (negative) {
      *out++ = '-';
    }
    std::uint64_t mantissa;
    if (decimal.has_last_digit && decimal.last_digit != 0U) {
      mantissa = decimal.significand == 0ULL
                     ? decimal.last_digit
                     : decimal.significand * 10ULL + decimal.last_digit;
    } else {
      mantissa = divide_by_pow10<Wide>(decimal.significand,
                                       formatted.trailing_zeros);
    }
    const Wide shortest_integer =
        static_cast<Wide>(mantissa) *
        pow10_u64[static_cast<std::uint32_t>(exponent)];
    if (exact == shortest_integer) {
      copy_exact(out, first, length);
      out += length;
      return write_zeros(out, static_cast<std::uint32_t>(exponent));
    }
    return write_uint128<Wide>(out, exact);
  }
  if (fixed) {
    return emit_fixed_negative(out, negative, first, length, exponent);
  }
  return emit_scientific(out, negative, first, length, exponent);
}

inline char* write_double(char* out, double value) noexcept {
  return write_double_impl<selected_uint128_t>(out, value);
}

inline char* write_float(char* out, float value) noexcept {
  return write_float_impl<selected_uint128_t>(out, value);
}

inline char* write_double_portable(char* out, double value) noexcept {
  return write_double_impl<portable_uint128_t>(out, value);
}

inline char* write_float_portable(char* out, float value) noexcept {
  return write_float_impl<portable_uint128_t>(out, value);
}
}  // namespace reflect::json::detail::float_format

export namespace reflect::json::detail {

// Formats a finite float/double into the shortest round-trip JSON number
// spelling used by the serializer. `out` must have room for at least 32 bytes.
inline char* write_float_decimal(char* out, float value) noexcept {
  return float_format::write_float(out, value);
}

inline char* write_double_decimal(char* out, double value) noexcept {
  return float_format::write_double(out, value);
}

// Portable 128-bit fallback selection, compiled on every build so tests can
// verify bit-for-bit parity with the native path.
inline char* write_float_decimal_portable(char* out, float value) noexcept {
  return float_format::write_float_portable(out, value);
}

inline char* write_double_decimal_portable(char* out, double value) noexcept {
  return float_format::write_double_portable(out, value);
}

}  // namespace reflect::json::detail
