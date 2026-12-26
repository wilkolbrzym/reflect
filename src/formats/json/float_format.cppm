module;

#include <cstddef>
#include <cstdint>
#include <cstring>

export module reflect.json.float_format;

// Deterministic shortest round-trip decimal formatting for finite binary32 and
// binary64 values. Digit generation follows the Ryu interval algorithm
// (Ulf Adams, Apache-2.0/BSL-1.0); the powers-of-five tables are generated
// from exact integer arithmetic. Rendering matches libstdc++ std::to_chars'
// default ("plain") shortest form so existing JSON bytes are preserved for
// doubles, while floats use their own shortest form instead of being promoted.

namespace reflect::json::detail::float_format {

__extension__ using uint128_t = unsigned __int128;

inline constexpr std::uint32_t double_pow5_inv_size = 342U;
inline constexpr std::uint32_t double_pow5_size = 326U;
inline constexpr std::uint32_t float_pow5_inv_size = 55U;
inline constexpr std::uint32_t float_pow5_size = 47U;

// Precomputed powers-of-five tables are defined in the implementation unit.
extern const std::uint64_t double_pow5_inv_split[double_pow5_inv_size * 2U];

extern const std::uint64_t double_pow5_split[double_pow5_size * 2U];

extern const std::uint64_t float_pow5_inv_split[float_pow5_inv_size];

extern const std::uint64_t float_pow5_split[float_pow5_size];

inline constexpr char digit_pairs[] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

inline std::uint32_t decimal_length9(std::uint32_t value) noexcept {
  if (value >= 100000000U) { return 9U; }
  if (value >= 10000000U) { return 8U; }
  if (value >= 1000000U) { return 7U; }
  if (value >= 100000U) { return 6U; }
  if (value >= 10000U) { return 5U; }
  if (value >= 1000U) { return 4U; }
  if (value >= 100U) { return 3U; }
  if (value >= 10U) { return 2U; }
  return 1U;
}

inline std::uint32_t decimal_length17(std::uint64_t value) noexcept {
  if (value >= 10000000000000000ULL) { return 17U; }
  if (value >= 1000000000000000ULL) { return 16U; }
  if (value >= 100000000000000ULL) { return 15U; }
  if (value >= 10000000000000ULL) { return 14U; }
  if (value >= 1000000000000ULL) { return 13U; }
  if (value >= 100000000000ULL) { return 12U; }
  if (value >= 10000000000ULL) { return 11U; }
  if (value >= 1000000000ULL) { return 10U; }
  if (value >= 100000000ULL) { return 9U; }
  if (value >= 10000000ULL) { return 8U; }
  if (value >= 1000000ULL) { return 7U; }
  if (value >= 100000ULL) { return 6U; }
  if (value >= 10000ULL) { return 5U; }
  if (value >= 1000ULL) { return 4U; }
  if (value >= 100ULL) { return 3U; }
  if (value >= 10ULL) { return 2U; }
  return 1U;
}

inline std::uint32_t pow5_bits(std::int32_t exponent) noexcept {
  return (static_cast<std::uint32_t>(exponent) * 1217359U >> 19U) + 1U;
}

inline std::uint32_t log10_pow2(std::int32_t exponent) noexcept {
  return static_cast<std::uint32_t>(exponent) * 78913U >> 18U;
}

inline std::uint32_t log10_pow5(std::int32_t exponent) noexcept {
  return static_cast<std::uint32_t>(exponent) * 732923U >> 20U;
}

inline std::uint32_t pow5_factor(std::uint64_t value) noexcept {
  constexpr std::uint64_t inverse5 = 14757395258967641293ULL;
  constexpr std::uint64_t max_quotient = 3689348814741910323ULL;
  std::uint32_t count = 0U;
  for (;;) {
    value *= inverse5;
    if (value > max_quotient) {
      break;
    }
    ++count;
  }
  return count;
}

inline bool multiple_of_power_of_5(std::uint64_t value,
                                   std::uint32_t power) noexcept {
  return pow5_factor(value) >= power;
}

inline bool multiple_of_power_of_2(std::uint64_t value,
                                   std::uint32_t power) noexcept {
  return (value & ((1ULL << power) - 1ULL)) == 0ULL;
}

inline std::uint32_t pow5_factor_32(std::uint32_t value) noexcept {
  std::uint32_t count = 0U;
  for (;;) {
    const std::uint32_t quotient = value / 5U;
    if (value - quotient * 5U != 0U) {
      break;
    }
    value = quotient;
    ++count;
  }
  return count;
}

inline bool multiple_of_power_of_5_32(std::uint32_t value,
                                      std::uint32_t power) noexcept {
  return pow5_factor_32(value) >= power;
}

inline bool multiple_of_power_of_2_32(std::uint32_t value,
                                      std::uint32_t power) noexcept {
  return (value & ((1U << power) - 1U)) == 0U;
}

struct decimal64 {
  std::uint64_t mantissa;
  std::int32_t exponent;
};

struct decimal32 {
  std::uint32_t mantissa;
  std::int32_t exponent;
};

inline std::uint64_t mul_shift64(std::uint64_t value,
                                 const std::uint64_t* factor,
                                 std::int32_t shift) noexcept {
  const uint128_t low = static_cast<uint128_t>(value) * factor[0];
  const uint128_t high = static_cast<uint128_t>(value) * factor[1];
  return static_cast<std::uint64_t>(
      ((low >> 64U) + high) >> static_cast<unsigned>(shift - 64));
}

inline std::uint64_t mul_shift_all64(std::uint64_t value,
                                     const std::uint64_t* factor,
                                     std::int32_t shift, std::uint64_t& upper,
                                     std::uint64_t& lower,
                                     std::uint32_t lower_shift) noexcept {
  upper = mul_shift64(4ULL * value + 2ULL, factor, shift);
  lower = mul_shift64(4ULL * value - 1ULL - static_cast<std::uint64_t>(lower_shift),
                      factor, shift);
  return mul_shift64(4ULL * value, factor, shift);
}

inline std::uint32_t mul_shift32(std::uint32_t value, std::uint64_t factor,
                                 std::int32_t shift) noexcept {
  const std::uint32_t factor_low = static_cast<std::uint32_t>(factor);
  const std::uint32_t factor_high = static_cast<std::uint32_t>(factor >> 32U);
  const std::uint64_t low_product =
      static_cast<std::uint64_t>(value) * factor_low;
  const std::uint64_t high_product =
      static_cast<std::uint64_t>(value) * factor_high;
  const std::uint64_t sum = (low_product >> 32U) + high_product;
  return static_cast<std::uint32_t>(sum >> static_cast<unsigned>(shift - 32));
}

inline std::uint32_t mul_pow5_inv_div_pow2(std::uint32_t value,
                                           std::uint32_t index,
                                           std::int32_t shift) noexcept {
  return mul_shift32(value, float_pow5_inv_split[index], shift);
}

inline std::uint32_t mul_pow5_div_pow2(std::uint32_t value,
                                       std::uint32_t index,
                                       std::int32_t shift) noexcept {
  return mul_shift32(value, float_pow5_split[index], shift);
}

inline void strip_trailing_zeros(std::uint64_t& mantissa,
                                 std::int32_t& exponent) noexcept {
  if (mantissa % 100000000ULL == 0ULL) {
    mantissa /= 100000000ULL;
    exponent += 8;
  }
  if (mantissa % 10000ULL == 0ULL) {
    mantissa /= 10000ULL;
    exponent += 4;
  }
  if (mantissa % 100ULL == 0ULL) {
    mantissa /= 100ULL;
    exponent += 2;
  }
  if (mantissa % 10ULL == 0ULL) {
    mantissa /= 10ULL;
    ++exponent;
  }
}

inline bool small_integer32(std::uint32_t ieee_mantissa,
                            std::uint32_t ieee_exponent,
                            decimal32& out) noexcept {
  const std::uint32_t m2 = (1U << 23U) | ieee_mantissa;
  const std::int32_t e2 =
      static_cast<std::int32_t>(ieee_exponent) - 127 - 23;
  if (e2 > 0 || e2 < -23) {
    return false;
  }
  const unsigned shift = static_cast<unsigned>(-e2);
  const std::uint32_t mask = (1U << shift) - 1U;
  if ((m2 & mask) != 0U) {
    return false;
  }
  std::uint32_t mantissa = m2 >> shift;
  std::int32_t exponent = 0;
  if (mantissa % 10000U == 0U) {
    mantissa /= 10000U;
    exponent += 4;
  }
  if (mantissa % 100U == 0U) {
    mantissa /= 100U;
    exponent += 2;
  }
  if (mantissa % 10U == 0U) {
    mantissa /= 10U;
    ++exponent;
  }
  out.mantissa = mantissa;
  out.exponent = exponent;
  return true;
}

inline bool small_integer64(std::uint64_t ieee_mantissa,
                            std::uint32_t ieee_exponent,
                            decimal64& out) noexcept {
  const std::uint64_t m2 = (1ULL << 52U) | ieee_mantissa;
  const std::int32_t e2 =
      static_cast<std::int32_t>(ieee_exponent) - 1023 - 52;
  if (e2 > 0 || e2 < -52) {
    return false;
  }
  const unsigned shift = static_cast<unsigned>(-e2);
  const std::uint64_t mask = (1ULL << shift) - 1ULL;
  if ((m2 & mask) != 0ULL) {
    return false;
  }
  std::uint64_t mantissa = m2 >> shift;
  std::int32_t exponent = 0;
  strip_trailing_zeros(mantissa, exponent);
  out.mantissa = mantissa;
  out.exponent = exponent;
  return true;
}

inline decimal64 shortest_decimal64(std::uint64_t ieee_mantissa,
                                    std::uint32_t ieee_exponent) noexcept {
  std::int32_t e2;
  std::uint64_t m2;
  if (ieee_exponent == 0U) {
    e2 = 1 - 1023 - 52 - 2;
    m2 = ieee_mantissa;
  } else {
    e2 = static_cast<std::int32_t>(ieee_exponent) - 1023 - 52 - 2;
    m2 = (1ULL << 52U) | ieee_mantissa;
  }
  const bool accept_bounds = (m2 & 1ULL) == 0ULL;
  const std::uint64_t mv = 4ULL * m2;
  const std::uint32_t mm_shift =
      (ieee_mantissa != 0ULL || ieee_exponent <= 1U) ? 1U : 0U;

  std::uint64_t vr;
  std::uint64_t vp;
  std::uint64_t vm;
  std::int32_t e10;
  bool vm_is_trailing_zeros = false;
  bool vr_is_trailing_zeros = false;
  if (e2 >= 0) {
    const std::uint32_t q =
        log10_pow2(e2) - (e2 > 3 ? 1U : 0U);
    e10 = static_cast<std::int32_t>(q);
    const std::int32_t k =
        125 + static_cast<std::int32_t>(pow5_bits(static_cast<std::int32_t>(q))) - 1;
    const std::int32_t i = -e2 + static_cast<std::int32_t>(q) + k;
    vr = mul_shift_all64(m2,
                         &double_pow5_inv_split[static_cast<std::size_t>(q) * 2U],
                         i, vp, vm, mm_shift);
    if (q <= 21U) {
      if (mv % 5ULL == 0ULL) {
        vr_is_trailing_zeros = multiple_of_power_of_5(mv, q);
      } else if (accept_bounds) {
        vm_is_trailing_zeros = multiple_of_power_of_5(
            mv - 1ULL - static_cast<std::uint64_t>(mm_shift), q);
      } else {
        vp -= multiple_of_power_of_5(mv + 2ULL, q) ? 1ULL : 0ULL;
      }
    }
  } else {
    const std::uint32_t q =
        log10_pow5(-e2) - (-e2 > 1 ? 1U : 0U);
    e10 = static_cast<std::int32_t>(q) + e2;
    const std::int32_t i = -e2 - static_cast<std::int32_t>(q);
    const std::int32_t k =
        static_cast<std::int32_t>(pow5_bits(i)) - 125;
    const std::int32_t j = static_cast<std::int32_t>(q) - k;
    vr = mul_shift_all64(m2,
                         &double_pow5_split[static_cast<std::size_t>(i) * 2U],
                         j, vp, vm, mm_shift);
    if (q <= 1U) {
      vr_is_trailing_zeros = true;
      if (accept_bounds) {
        vm_is_trailing_zeros = mm_shift == 1U;
      } else {
        --vp;
      }
    } else if (q < 63U) {
      vr_is_trailing_zeros = multiple_of_power_of_2(mv, q);
    }
  }

  std::int32_t removed = 0;
  std::uint8_t last_removed_digit = 0U;
  std::uint64_t output;
  if (vm_is_trailing_zeros || vr_is_trailing_zeros) {
    for (;;) {
      const std::uint64_t vp_div10 = vp / 10ULL;
      const std::uint64_t vm_div10 = vm / 10ULL;
      if (vp_div10 <= vm_div10) {
        break;
      }
      const std::uint32_t vm_mod10 =
          static_cast<std::uint32_t>(vm) -
          10U * static_cast<std::uint32_t>(vm_div10);
      const std::uint64_t vr_div10 = vr / 10ULL;
      const std::uint32_t vr_mod10 =
          static_cast<std::uint32_t>(vr) -
          10U * static_cast<std::uint32_t>(vr_div10);
      vm_is_trailing_zeros = vm_is_trailing_zeros && vm_mod10 == 0U;
      vr_is_trailing_zeros = vr_is_trailing_zeros && last_removed_digit == 0U;
      last_removed_digit = static_cast<std::uint8_t>(vr_mod10);
      vr = vr_div10;
      vp = vp_div10;
      vm = vm_div10;
      ++removed;
    }
    if (vm_is_trailing_zeros) {
      for (;;) {
        const std::uint64_t vm_div10 = vm / 10ULL;
        const std::uint32_t vm_mod10 =
            static_cast<std::uint32_t>(vm) -
            10U * static_cast<std::uint32_t>(vm_div10);
        if (vm_mod10 != 0U) {
          break;
        }
        const std::uint64_t vp_div10 = vp / 10ULL;
        const std::uint64_t vr_div10 = vr / 10ULL;
        const std::uint32_t vr_mod10 =
            static_cast<std::uint32_t>(vr) -
            10U * static_cast<std::uint32_t>(vr_div10);
        vr_is_trailing_zeros = vr_is_trailing_zeros && last_removed_digit == 0U;
        last_removed_digit = static_cast<std::uint8_t>(vr_mod10);
        vr = vr_div10;
        vp = vp_div10;
        vm = vm_div10;
        ++removed;
      }
    }
    if (vr_is_trailing_zeros && last_removed_digit == 5U &&
        (vr & 1ULL) == 0ULL) {
      last_removed_digit = 4U;
    }
    const bool round_up =
        (vr == vm && (!accept_bounds || !vm_is_trailing_zeros)) ||
        last_removed_digit >= 5U;
    output = vr + (round_up ? 1ULL : 0ULL);
  } else {
    bool round_up = false;
    const std::uint64_t vp_div100 = vp / 100ULL;
    const std::uint64_t vm_div100 = vm / 100ULL;
    if (vp_div100 > vm_div100) {
      const std::uint64_t vr_div100 = vr / 100ULL;
      const std::uint32_t vr_mod100 =
          static_cast<std::uint32_t>(vr) -
          100U * static_cast<std::uint32_t>(vr_div100);
      round_up = vr_mod100 >= 50U;
      vr = vr_div100;
      vp = vp_div100;
      vm = vm_div100;
      removed += 2;
    }
    for (;;) {
      const std::uint64_t vp_div10 = vp / 10ULL;
      const std::uint64_t vm_div10 = vm / 10ULL;
      if (vp_div10 <= vm_div10) {
        break;
      }
      const std::uint64_t vr_div10 = vr / 10ULL;
      const std::uint32_t vr_mod10 =
          static_cast<std::uint32_t>(vr) -
          10U * static_cast<std::uint32_t>(vr_div10);
      round_up = vr_mod10 >= 5U;
      vr = vr_div10;
      vp = vp_div10;
      vm = vm_div10;
      ++removed;
    }
    output = vr + ((vr == vm || round_up) ? 1ULL : 0ULL);
  }
  return decimal64{output, e10 + removed};
}

inline decimal32 shortest_decimal32(std::uint32_t ieee_mantissa,
                                    std::uint32_t ieee_exponent) noexcept {
  std::int32_t e2;
  std::uint32_t m2;
  if (ieee_exponent == 0U) {
    e2 = 1 - 127 - 23 - 2;
    m2 = ieee_mantissa;
  } else {
    e2 = static_cast<std::int32_t>(ieee_exponent) - 127 - 23 - 2;
    m2 = (1U << 23U) | ieee_mantissa;
  }
  const bool accept_bounds = (m2 & 1U) == 0U;
  const std::uint32_t mv = 4U * m2;
  const std::uint32_t mp = 4U * m2 + 2U;
  const std::uint32_t mm_shift =
      (ieee_mantissa != 0U || ieee_exponent <= 1U) ? 1U : 0U;
  const std::uint32_t mm = 4U * m2 - 1U - mm_shift;

  std::uint32_t vr;
  std::uint32_t vp;
  std::uint32_t vm;
  std::int32_t e10;
  bool vm_is_trailing_zeros = false;
  bool vr_is_trailing_zeros = false;
  std::uint8_t last_removed_digit = 0U;
  if (e2 >= 0) {
    const std::uint32_t q = log10_pow2(e2);
    e10 = static_cast<std::int32_t>(q);
    const std::int32_t k =
        59 + static_cast<std::int32_t>(pow5_bits(static_cast<std::int32_t>(q))) - 1;
    const std::int32_t i = -e2 + static_cast<std::int32_t>(q) + k;
    vr = mul_pow5_inv_div_pow2(mv, q, i);
    vp = mul_pow5_inv_div_pow2(mp, q, i);
    vm = mul_pow5_inv_div_pow2(mm, q, i);
    if (q != 0U && (vp - 1U) / 10U <= vm / 10U) {
      const std::int32_t l =
          59 + static_cast<std::int32_t>(pow5_bits(static_cast<std::int32_t>(q - 1U))) - 1;
      last_removed_digit = static_cast<std::uint8_t>(
          mul_pow5_inv_div_pow2(mv, q - 1U,
                                -e2 + static_cast<std::int32_t>(q) - 1 + l) %
          10U);
    }
    if (q <= 9U) {
      if (mv % 5U == 0U) {
        vr_is_trailing_zeros = multiple_of_power_of_5_32(mv, q);
      } else if (accept_bounds) {
        vm_is_trailing_zeros = multiple_of_power_of_5_32(mm, q);
      } else {
        vp -= multiple_of_power_of_5_32(mp, q) ? 1U : 0U;
      }
    }
  } else {
    const std::uint32_t q = log10_pow5(-e2);
    e10 = static_cast<std::int32_t>(q) + e2;
    const std::int32_t i = -e2 - static_cast<std::int32_t>(q);
    const std::int32_t k =
        static_cast<std::int32_t>(pow5_bits(i)) - 61;
    std::int32_t j = static_cast<std::int32_t>(q) - k;
    vr = mul_pow5_div_pow2(mv, static_cast<std::uint32_t>(i), j);
    vp = mul_pow5_div_pow2(mp, static_cast<std::uint32_t>(i), j);
    vm = mul_pow5_div_pow2(mm, static_cast<std::uint32_t>(i), j);
    if (q != 0U && (vp - 1U) / 10U <= vm / 10U) {
      j = static_cast<std::int32_t>(q) - 1 -
          (static_cast<std::int32_t>(pow5_bits(i + 1)) - 61);
      last_removed_digit = static_cast<std::uint8_t>(
          mul_pow5_div_pow2(mv, static_cast<std::uint32_t>(i + 1), j) % 10U);
    }
    if (q <= 1U) {
      vr_is_trailing_zeros = true;
      if (accept_bounds) {
        vm_is_trailing_zeros = mm_shift == 1U;
      } else {
        --vp;
      }
    } else if (q < 31U) {
      vr_is_trailing_zeros = multiple_of_power_of_2_32(mv, q - 1U);
    }
  }

  std::int32_t removed = 0;
  std::uint32_t output;
  if (vm_is_trailing_zeros || vr_is_trailing_zeros) {
    while (vp / 10U > vm / 10U) {
      vm_is_trailing_zeros = vm_is_trailing_zeros && vm % 10U == 0U;
      vr_is_trailing_zeros = vr_is_trailing_zeros && last_removed_digit == 0U;
      last_removed_digit = static_cast<std::uint8_t>(vr % 10U);
      vr /= 10U;
      vp /= 10U;
      vm /= 10U;
      ++removed;
    }
    if (vm_is_trailing_zeros) {
      while (vm % 10U == 0U) {
        vr_is_trailing_zeros = vr_is_trailing_zeros && last_removed_digit == 0U;
        last_removed_digit = static_cast<std::uint8_t>(vr % 10U);
        vr /= 10U;
        vp /= 10U;
        vm /= 10U;
        ++removed;
      }
    }
    if (vr_is_trailing_zeros && last_removed_digit == 5U &&
        (vr & 1U) == 0U) {
      last_removed_digit = 4U;
    }
    const bool round_up =
        (vr == vm && (!accept_bounds || !vm_is_trailing_zeros)) ||
        last_removed_digit >= 5U;
    output = vr + (round_up ? 1U : 0U);
  } else {
    while (vp / 10U > vm / 10U) {
      last_removed_digit = static_cast<std::uint8_t>(vr % 10U);
      vr /= 10U;
      vp /= 10U;
      vm /= 10U;
      ++removed;
    }
    const bool round_up = (vr == vm) || last_removed_digit >= 5U;
    output = vr + (round_up ? 1U : 0U);
  }
  return decimal32{output, e10 + removed};
}

inline void fill_digits(char* out, std::uint64_t value,
                        std::uint32_t length) noexcept {
  char* cursor = out + length;
  while (value >= 10000ULL) {
    const std::uint64_t quotient = value / 10000ULL;
    const std::uint32_t remainder =
        static_cast<std::uint32_t>(value - quotient * 10000ULL);
    const std::uint32_t high = (remainder / 100U) * 2U;
    const std::uint32_t low = (remainder % 100U) * 2U;
    cursor -= 4;
    cursor[0] = digit_pairs[high];
    cursor[1] = digit_pairs[high + 1U];
    cursor[2] = digit_pairs[low];
    cursor[3] = digit_pairs[low + 1U];
    value = quotient;
  }
  std::uint32_t remaining = static_cast<std::uint32_t>(value);
  if (remaining >= 1000U) {
    cursor -= 4;
    cursor[0] = static_cast<char>('0' + remaining / 1000U);
    cursor[1] = static_cast<char>('0' + (remaining / 100U) % 10U);
    const std::uint32_t low = (remaining % 100U) * 2U;
    cursor[2] = digit_pairs[low];
    cursor[3] = digit_pairs[low + 1U];
  } else if (remaining >= 100U) {
    cursor -= 3;
    cursor[0] = static_cast<char>('0' + remaining / 100U);
    const std::uint32_t low = (remaining % 100U) * 2U;
    cursor[1] = digit_pairs[low];
    cursor[2] = digit_pairs[low + 1U];
  } else if (remaining >= 10U) {
    cursor -= 2;
    const std::uint32_t pair = remaining * 2U;
    cursor[0] = digit_pairs[pair];
    cursor[1] = digit_pairs[pair + 1U];
  } else {
    *--cursor = static_cast<char>('0' + remaining);
  }
}

inline void copy_bytes(char* out, const char* in,
                       std::uint32_t length) noexcept {
  if (length >= 16U) {
    std::uint64_t first = 0U;
    std::uint64_t second = 0U;
    std::memcpy(&first, in, sizeof(first));
    std::memcpy(&second, in + 8, sizeof(second));
    std::memcpy(out, &first, sizeof(first));
    std::memcpy(out + 8, &second, sizeof(second));
    out += 16;
    in += 16;
    length -= 16U;
  }
  if (length >= 8U) {
    std::uint64_t value = 0U;
    std::memcpy(&value, in, sizeof(value));
    std::memcpy(out, &value, sizeof(value));
    out += 8;
    in += 8;
    length -= 8U;
  }
  if (length >= 4U) {
    std::uint32_t value = 0U;
    std::memcpy(&value, in, sizeof(value));
    std::memcpy(out, &value, sizeof(value));
    out += 4;
    in += 4;
    length -= 4U;
  }
  if (length >= 2U) {
    std::uint16_t value = 0U;
    std::memcpy(&value, in, sizeof(value));
    std::memcpy(out, &value, sizeof(value));
    out += 2;
    in += 2;
    length -= 2U;
  }
  if (length != 0U) {
    *out = *in;
  }
}

inline char* append_zeros(char* out, std::int32_t count) noexcept {
  switch (count) {
    case 5:
      out[4] = '0';
      [[fallthrough]];
    case 4:
      out[3] = '0';
      [[fallthrough]];
    case 3:
      out[2] = '0';
      [[fallthrough]];
    case 2:
      out[1] = '0';
      [[fallthrough]];
    case 1:
      out[0] = '0';
      break;
    default:
      break;
  }
  return out + count;
}

inline char* write_uint64_digits(char* out, std::uint64_t value) noexcept {
  char scratch[20];
  char* cursor = scratch + sizeof(scratch);
  while (value >= 100ULL) {
    const std::uint32_t remainder =
        static_cast<std::uint32_t>(value % 100ULL);
    value /= 100ULL;
    cursor -= 2;
    cursor[0] = digit_pairs[remainder * 2U];
    cursor[1] = digit_pairs[remainder * 2U + 1U];
  }
  if (value >= 10ULL) {
    const std::uint32_t pair =
        static_cast<std::uint32_t>(value) * 2U;
    cursor -= 2;
    cursor[0] = digit_pairs[pair];
    cursor[1] = digit_pairs[pair + 1U];
  } else {
    *--cursor = static_cast<char>('0' + static_cast<unsigned>(value));
  }
  const std::uint32_t length = static_cast<std::uint32_t>(
      scratch + sizeof(scratch) - cursor);
  copy_bytes(out, cursor, length);
  return out + length;
}

inline char* write_integer(char* out, uint128_t value) noexcept {
  const std::uint64_t low = static_cast<std::uint64_t>(value);
  if ((value >> 64U) == 0U) {
    return write_uint64_digits(out, low);
  }
  constexpr std::uint64_t chunk = 1000000000000000000ULL;
  const std::uint64_t high =
      static_cast<std::uint64_t>(value / chunk);
  const std::uint64_t tail = static_cast<std::uint64_t>(
      value - static_cast<uint128_t>(high) * chunk);
  char* cursor = write_uint64_digits(out, high);
  char scratch[18];
  char* tail_cursor = scratch + sizeof(scratch);
  std::uint64_t remaining = tail;
  for (std::uint32_t index = 0; index < 9U; ++index) {
    const std::uint32_t digits =
        static_cast<std::uint32_t>(remaining % 100ULL);
    remaining /= 100ULL;
    tail_cursor -= 2;
    tail_cursor[0] = digit_pairs[digits * 2U];
    tail_cursor[1] = digit_pairs[digits * 2U + 1U];
  }
  copy_bytes(cursor, scratch, 18U);
  return cursor + 18U;
}

inline bool use_fixed_format(std::uint32_t length,
                             std::int32_t exponent) noexcept {
  std::int32_t lower = -static_cast<std::int32_t>(length) - 3;
  std::int32_t upper = 5;
  if (length == 1U) {
    ++lower;
    --upper;
  }
  return exponent >= lower && exponent <= upper;
}

inline char* emit_shortest(char* out, bool negative, std::uint64_t mantissa,
                           std::uint32_t length,
                           std::int32_t exponent) noexcept {
  if (negative) {
    *out++ = '-';
  }
  if (use_fixed_format(length, exponent)) {
    if (exponent < 0) {
      const std::int32_t fractional = -exponent;
      if (static_cast<std::int32_t>(length) <= fractional) {
        *out++ = '0';
        *out++ = '.';
        const std::int32_t zeros =
            fractional - static_cast<std::int32_t>(length);
        if (zeros != 0) {
          out = append_zeros(out, zeros);
        }
        fill_digits(out, mantissa, length);
        return out + length;
      }
      fill_digits(out + 1U, mantissa, length);
      const std::uint32_t split = static_cast<std::uint32_t>(
          static_cast<std::int32_t>(length) + exponent);
      for (std::uint32_t index = 0; index < split; ++index) {
        out[index] = out[index + 1U];
      }
      out[split] = '.';
      return out + length + 1U;
    }
    fill_digits(out, mantissa, length);
    out += length;
    if (exponent != 0) {
      out = append_zeros(out, exponent);
    }
    return out;
  }
  if (length > 1U) {
    fill_digits(out + 1U, mantissa, length);
    out[0] = out[1];
    out[1] = '.';
    out += length + 1U;
  } else {
    fill_digits(out, mantissa, 1U);
    out += 1;
  }
  *out++ = 'e';
  std::int32_t scientific_exponent =
      exponent + static_cast<std::int32_t>(length) - 1;
  if (scientific_exponent < 0) {
    *out++ = '-';
    scientific_exponent = -scientific_exponent;
  } else {
    *out++ = '+';
  }
  if (scientific_exponent >= 100) {
    *out++ = static_cast<char>('0' + scientific_exponent / 100);
    *out++ = static_cast<char>('0' + (scientific_exponent / 10) % 10);
    *out++ = static_cast<char>('0' + scientific_exponent % 10);
  } else if (scientific_exponent >= 10) {
    *out++ = static_cast<char>('0' + scientific_exponent / 10);
    *out++ = static_cast<char>('0' + scientific_exponent % 10);
  } else {
    *out++ = '0';
    *out++ = static_cast<char>('0' + scientific_exponent);
  }
  return out;
}

inline char* write_double(char* out, double value) noexcept {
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
  decimal64 decimal;
  const bool integer_fast =
      small_integer64(ieee_mantissa, ieee_exponent, decimal);
  if (!integer_fast) {
    decimal = shortest_decimal64(ieee_mantissa, ieee_exponent);
  }
  const std::uint32_t length = decimal_length17(decimal.mantissa);
  if (use_fixed_format(length, decimal.exponent) && decimal.exponent >= 0) {
    if (negative) {
      *out++ = '-';
    }
    if (integer_fast) {
      fill_digits(out, decimal.mantissa, length);
      out += length;
      if (decimal.exponent != 0) {
        out = append_zeros(out, decimal.exponent);
      }
      return out;
    }
    std::int32_t e2;
    std::uint64_t m2;
    if (ieee_exponent == 0U) {
      e2 = 1 - 1023 - 52;
      m2 = ieee_mantissa;
    } else {
      e2 = static_cast<std::int32_t>(ieee_exponent) - 1023 - 52;
      m2 = (1ULL << 52U) | ieee_mantissa;
    }
    uint128_t exact;
    if (e2 >= 0) {
      exact = static_cast<uint128_t>(m2) << static_cast<unsigned>(e2);
    } else {
      const unsigned shift = static_cast<unsigned>(-e2);
      exact = static_cast<uint128_t>(m2 >> shift);
    }
    return write_integer(out, exact);
  }
  return emit_shortest(out, negative, decimal.mantissa, length,
                       decimal.exponent);
}

inline char* write_float(char* out, float value) noexcept {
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
  decimal32 decimal;
  const bool integer_fast =
      small_integer32(ieee_mantissa, ieee_exponent, decimal);
  if (!integer_fast) {
    decimal = shortest_decimal32(ieee_mantissa, ieee_exponent);
  }
  const std::uint32_t length = decimal_length9(decimal.mantissa);
  if (use_fixed_format(length, decimal.exponent) && decimal.exponent >= 0) {
    if (negative) {
      *out++ = '-';
    }
    if (integer_fast) {
      fill_digits(out, static_cast<std::uint64_t>(decimal.mantissa),
                  length);
      out += length;
      if (decimal.exponent != 0) {
        out = append_zeros(out, decimal.exponent);
      }
      return out;
    }
    std::int32_t e2;
    std::uint32_t m2;
    if (ieee_exponent == 0U) {
      e2 = 1 - 127 - 23;
      m2 = ieee_mantissa;
    } else {
      e2 = static_cast<std::int32_t>(ieee_exponent) - 127 - 23;
      m2 = (1U << 23U) | ieee_mantissa;
    }
    std::uint64_t exact;
    if (e2 >= 0) {
      exact = static_cast<std::uint64_t>(m2)
              << static_cast<unsigned>(e2);
    } else {
      const unsigned shift = static_cast<unsigned>(-e2);
      exact = static_cast<std::uint64_t>(m2 >> shift);
    }
    return write_uint64_digits(out, exact);
  }
  return emit_shortest(out, negative, static_cast<std::uint64_t>(decimal.mantissa),
                       length, decimal.exponent);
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

}  // namespace reflect::json::detail
