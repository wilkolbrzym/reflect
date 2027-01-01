#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::test::check;
using reflect::test::registrar;

namespace {

template <class Actual, class Expected>
void expect_eq(const Actual& actual, const Expected& expected,
               std::string_view context = {}) {
  if (!(actual == expected)) {
    std::string message = "expected equality";
    if (!context.empty()) {
      message += ": ";
      message += context;
    }
    reflect::test::fail(std::move(message));
  }
}

std::uint64_t splitmix64(std::uint64_t& state) noexcept {
  std::uint64_t value = (state += 0x9E3779B97F4A7C15ULL);
  value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31U);
}

std::string format_double(double value, bool portable) {
  char buffer[64];
  std::memset(buffer, 0x7F, sizeof(buffer));
  char* end = portable
                  ? reflect::json::detail::write_double_decimal_portable(
                        buffer, value)
                  : reflect::json::detail::write_double_decimal(buffer, value);
  const std::size_t length = static_cast<std::size_t>(end - buffer);
  check(length <= 32U, "double output stays within the 32-byte contract");
  for (std::size_t index = length; index < sizeof(buffer); ++index) {
    check(static_cast<unsigned char>(buffer[index]) == 0x7FU,
          "double formatter writes only through the returned pointer");
  }
  return std::string(buffer, static_cast<std::size_t>(end - buffer));
}

std::string format_float(float value, bool portable) {
  char buffer[64];
  std::memset(buffer, 0x7F, sizeof(buffer));
  char* end = portable
                  ? reflect::json::detail::write_float_decimal_portable(
                        buffer, value)
                  : reflect::json::detail::write_float_decimal(buffer, value);
  const std::size_t length = static_cast<std::size_t>(end - buffer);
  check(length <= 32U, "float output stays within the 32-byte contract");
  for (std::size_t index = length; index < sizeof(buffer); ++index) {
    check(static_cast<unsigned char>(buffer[index]) == 0x7FU,
          "float formatter writes only through the returned pointer");
  }
  return std::string(buffer, static_cast<std::size_t>(end - buffer));
}

template <class T>
double as_double(T value) noexcept {
  return static_cast<double>(value);
}

void check_double(double value, std::string_view context = {}) {
  const std::string native = format_double(value, false);
  const std::string portable = format_double(value, true);
  expect_eq(portable, native, "portable double parity: " +
                                  std::string{context});
  double parsed = 0.0;
  const auto [ptr, ec] = std::from_chars(
      native.data(), native.data() + native.size(), parsed,
      std::chars_format::general);
  check(ec == std::errc{}, "double round-trip parse: " +
                               std::string{context} + " -> " + native);
  if (ec == std::errc{}) {
    check(ptr == native.data() + native.size(),
          "double round-trip consumes full spelling");
    expect_eq(std::bit_cast<std::uint64_t>(parsed),
              std::bit_cast<std::uint64_t>(value),
              "double round-trip bits: " + std::string{context} + " -> " +
                  native);
  }
}

void check_float(float value, std::string_view context = {}) {
  const std::string native = format_float(value, false);
  const std::string portable = format_float(value, true);
  expect_eq(portable, native, "portable float parity: " +
                                  std::string{context});
  float parsed = 0.0F;
  const auto [ptr, ec] = std::from_chars(
      native.data(), native.data() + native.size(), parsed,
      std::chars_format::general);
  check(ec == std::errc{}, "float round-trip parse: " +
                               std::string{context} + " -> " + native);
  if (ec == std::errc{}) {
    check(ptr == native.data() + native.size(),
          "float round-trip consumes full spelling");
    expect_eq(std::bit_cast<std::uint32_t>(parsed),
              std::bit_cast<std::uint32_t>(value),
              "float round-trip bits: " + std::string{context} + " -> " +
                  native);
  }
}

template <class T>
T parse_decimal(std::string_view text) {
  T value{};
  const auto [ptr, ec] = std::from_chars(
      text.data(), text.data() + text.size(), value,
      std::chars_format::general);
  check(ec == std::errc{} && ptr == text.data() + text.size(),
        "corpus lexeme parses: " + std::string{text});
  return value;
}

void check_non_finite_double(double value, std::string_view context) {
  for (const bool portable : {false, true}) {
    char buffer[64];
    std::memset(buffer, 0x5A, sizeof(buffer));
    char* const end =
        portable
            ? reflect::json::detail::write_double_decimal_portable(buffer,
                                                                   value)
            : reflect::json::detail::write_double_decimal(buffer, value);
    check(end == buffer, "non-finite double leaves buffer untouched: " +
                             std::string{context});
    for (const char byte : buffer) {
      check(static_cast<unsigned char>(byte) == 0x5AU,
            "non-finite double sentinel: " + std::string{context});
    }
  }
}

void check_non_finite_float(float value, std::string_view context) {
  for (const bool portable : {false, true}) {
    char buffer[64];
    std::memset(buffer, 0x5A, sizeof(buffer));
    char* const end =
        portable
            ? reflect::json::detail::write_float_decimal_portable(buffer,
                                                                  value)
            : reflect::json::detail::write_float_decimal(buffer, value);
    check(end == buffer, "non-finite float leaves buffer untouched: " +
                             std::string{context});
    for (const char byte : buffer) {
      check(static_cast<unsigned char>(byte) == 0x5AU,
            "non-finite float sentinel: " + std::string{context});
    }
  }
}

}  // namespace

// @test parser.float_format_parity.exact_spellings
[[maybe_unused]] static const registrar test_parser_float_format_parity_exact{
    "parser.float_format_parity.exact_spellings", [] {
      const std::pair<double, std::string_view> double_cases[] = {
          {0.0, "0"},
          {-0.0, "-0"},
          {1.0, "1"},
          {-1.0, "-1"},
          {0.1, "0.1"},
          {0.3, "0.3"},
          {1.25e-5, "1.25e-05"},
          {1.2e-4, "0.00012"},
          {1e6, "1e+06"},
          {1e15, "1e+15"},
          {123456.0, "123456"},
          {16777216.0, "16777216"},
          {9007199254740992.0, "9007199254740992"},
          {1677168336599936512.0, "1677168336599936512"},
          {std::numeric_limits<double>::denorm_min(), "5e-324"},
          {std::numeric_limits<double>::min(), "2.2250738585072014e-308"},
          {std::numeric_limits<double>::max(), "1.7976931348623157e+308"}};
      for (const auto& [value, text] : double_cases) {
        check_double(value, text);
        expect_eq(format_double(value, false), std::string{text},
                 "double spelling");
      }
      const std::pair<float, std::string_view> float_cases[] = {
          {0.0F, "0"},
          {-0.0F, "-0"},
          {0.1F, "0.1"},
          {1.2e-4F, "0.00012"},
          {1e-5F, "1e-05"},
          {1.2e5F, "120000"},
          {1.2e7F, "1.2e+07"},
          {16777216.0F, "16777216"},
          {0.33333334F, "0.33333334"},
          {std::numeric_limits<float>::denorm_min(), "1e-45"},
          {std::numeric_limits<float>::min(), "1.1754944e-38"},
          {std::numeric_limits<float>::max(), "3.4028235e+38"}};
      for (const auto& [value, text] : float_cases) {
        check_float(value, text);
        expect_eq(format_float(value, false), std::string{text},
                 "float spelling");
      }
      check_non_finite_double(std::numeric_limits<double>::infinity(), "inf");
      check_non_finite_double(-std::numeric_limits<double>::infinity(), "-inf");
      check_non_finite_double(std::numeric_limits<double>::quiet_NaN(), "nan");
      check_non_finite_float(std::numeric_limits<float>::infinity(), "inf");
      check_non_finite_float(-std::numeric_limits<float>::infinity(), "-inf");
      check_non_finite_float(std::numeric_limits<float>::quiet_NaN(), "nan");
    }};

// @test parser.float_format_parity.subnormals_and_extremes
[[maybe_unused]] static const registrar
    test_parser_float_format_parity_extremes{
        "parser.float_format_parity.subnormals_and_extremes", [] {
          for (const std::uint64_t mantissa :
               {1ULL, 2ULL, 3ULL, 5ULL, 999ULL, 1000003ULL,
                (1ULL << 52U) - 1ULL, 1ULL << 51U}) {
            for (const std::uint64_t sign : {0ULL, 1ULL << 63U}) {
              const std::uint64_t bits = sign | mantissa;
              double value = 0.0;
              std::memcpy(&value, &bits, sizeof(value));
              check_double(value, "double subnormal bits");
            }
          }
          for (const std::uint32_t exponent :
               {1U, 2U, 3U, 4U, 1022U, 1023U, 2044U, 2045U, 2046U}) {
            for (const std::uint64_t mantissa :
                 {0ULL, 1ULL, 0x8000000000000ULL,
                  (1ULL << 52U) - 1ULL}) {
              const std::uint64_t raw =
                  (static_cast<std::uint64_t>(exponent) << 52U) | mantissa;
              double value = 0.0;
              std::memcpy(&value, &raw, sizeof(value));
              check_double(value, "double extreme exponent");
              const double negated = -value;
              check_double(negated, "double negative extreme exponent");
            }
          }
          for (const std::uint32_t mantissa :
               {1U, 2U, 3U, 17U, 0x7FFFFFU, 0x400000U}) {
            for (const std::uint32_t sign : {0U, 0x80000000U}) {
              const std::uint32_t bits = sign | mantissa;
              float value = 0.0F;
              std::memcpy(&value, &bits, sizeof(value));
              check_float(value, "float subnormal bits");
            }
          }
          for (const std::uint32_t exponent :
               {1U, 2U, 3U, 4U, 126U, 127U, 128U, 254U}) {
            for (const std::uint32_t mantissa :
                 {0U, 1U, 0x400000U, 0x7FFFFFU}) {
              const std::uint32_t raw = (exponent << 23U) | mantissa;
              float value = 0.0F;
              std::memcpy(&value, &raw, sizeof(value));
              check_float(value, "float extreme exponent");
              check_float(-value, "float negative extreme exponent");
            }
          }
        }};

// @test parser.float_format_parity.powers_and_integers
[[maybe_unused]] static const registrar
    test_parser_float_format_parity_powers{
        "parser.float_format_parity.powers_and_integers", [] {
          const std::string_view double_powers[] = {
              "5e-324", "1e-323", "2.2250738585072014e-308", "1e-308",
              "1e-100", "1e-22", "1e-5", "1e-4", "1e-3", "1", "10", "100",
              "1000", "1e4", "1e5", "1e6", "1e15", "1e22", "1e100", "1e308",
              "1.7976931348623157e308"};
          for (const std::string_view text : double_powers) {
            const double value = parse_decimal<double>(text);
            check_double(value, text);
            check_double(-value, text);
          }
          const std::string_view float_powers[] = {
              "1e-45", "1e-38", "1e-30", "1e-20", "1e-5", "1e-4", "1e-3",
              "1", "10", "100", "1000", "1e6", "1e7", "1e15", "1e20",
              "1e30", "3.4028235e38"};
          for (const std::string_view text : float_powers) {
            const float value = parse_decimal<float>(text);
            check_float(value, text);
            check_float(-value, text);
          }
          const double double_integers[] = {
              0.0, 1.0, 2.0, 10.0, 99.0, 100.0, 255.0, 1024.0, 65535.0,
              999999.0, 1000000.0, 16777215.0, 16777216.0, 9007199254740991.0,
              9007199254740992.0, 9007199254740993.0, 123456789012345678.0,
              1677168336599936512.0, 1e18, 1e19, 1e20, 1e21, 1e22, -42.0,
              -1000000.0, -9007199254740992.0};
          for (const double value : double_integers) {
            check_double(value, "double integer");
          }
          const float float_integers[] = {
              0.0F, 1.0F, 2.0F, 10.0F, 99.0F, 255.0F, 1024.0F, 65535.0F,
              999999.0F, 1000000.0F, 8388608.0F, 16777215.0F, 16777216.0F,
              100000000.0F, -42.0F, -16777216.0F};
          for (const float value : float_integers) {
            check_float(value, "float integer");
          }
          for (std::uint32_t value = 0; value < 256; ++value) {
            check_double(static_cast<double>(value), "small double integer");
            check_float(static_cast<float>(value), "small float integer");
          }
        }};

// @test parser.float_format_parity.deterministic_corpus
[[maybe_unused]] static const registrar
    test_parser_float_format_parity_corpus{
        "parser.float_format_parity.deterministic_corpus", [] {
          std::uint64_t state = 0x243F6A8885A308D3ULL;
          for (int iteration = 0; iteration < 4096; ++iteration) {
            const std::uint64_t raw = splitmix64(state);
            std::uint32_t exponent =
                static_cast<std::uint32_t>((raw >> 52U) & 0x7FFU);
            std::uint64_t bits = raw;
            if (exponent == 0x7FFU) {
              bits &= ~(0x7FFULL << 52U);
            }
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            check_double(value, "double random bits");
          }
          state = 0x13198A2E03707344ULL;
          for (int iteration = 0; iteration < 4096; ++iteration) {
            const std::uint64_t raw = splitmix64(state);
            std::uint32_t bits = static_cast<std::uint32_t>(raw);
            const std::uint32_t exponent = (bits >> 23U) & 0xFFU;
            if (exponent == 0xFFU) {
              bits &= ~(0xFFU << 23U);
            }
            float value = 0.0F;
            std::memcpy(&value, &bits, sizeof(value));
            check_float(value, "float random bits");
          }

          const std::string_view realistic[] = {
              "0.001", "0.0001234", "12.34", "123.456", "1234.5678",
              "99999.99", "100000.5", "3141592.653589793", "0.0000012345",
              "98765.4321", "-0.00042", "-76543.21", "1.2345678901234567e-12",
              "9.87654321098765e18", "42", "-7", "0.125", "0.375", "2.5"};
          for (const std::string_view text : realistic) {
            check_double(parse_decimal<double>(text), text);
            check_float(parse_decimal<float>(text), text);
          }

          state = 0xA4093822299F31D0ULL;
          for (int iteration = 0; iteration < 2048; ++iteration) {
            const std::uint64_t raw = splitmix64(state);
            const std::uint64_t mantissa = 100000ULL + (raw % 900000ULL);
            const int exponent = static_cast<int>((raw >> 20U) % 23U) - 12;
            std::string text = std::to_string(mantissa);
            text.push_back('e');
            text += std::to_string(exponent);
            check_double(parse_decimal<double>(text), "realistic decimal");
            check_float(parse_decimal<float>(text), "realistic float decimal");
          }

          state = 0x082EFA98EC4E6C89ULL;
          for (int iteration = 0; iteration < 2048; ++iteration) {
            const std::uint64_t raw = splitmix64(state);
            std::string text;
            switch (raw % 5U) {
              case 0: {
                const std::uint64_t cents = raw % 100000000ULL;
                text = std::to_string(cents / 100U) + ".";
                const std::uint64_t fraction = cents % 100U;
                if (fraction < 10U) text.push_back('0');
                text += std::to_string(fraction);
                break;
              }
              case 1: {
                const std::uint64_t millionths = raw % 900000000ULL + 100000000ULL;
                text = std::to_string(millionths / 1000000U) + ".";
                const std::uint64_t fraction = millionths % 1000000U;
                std::string digits = std::to_string(fraction);
                text += std::string(6U - digits.size(), '0');
                text += digits;
                break;
              }
              case 2:
                text = std::to_string(raw % 1000U) + "e-" +
                       std::to_string((raw >> 12U) % 20U);
                break;
              case 3:
                text = std::to_string(raw % 1000000000ULL);
                break;
              default:
                text = std::to_string(raw % 10000000ULL + 1000000ULL) + "." +
                       std::to_string(raw % 100U);
                break;
            }
            check_double(parse_decimal<double>(text), "json-like double");
            check_float(parse_decimal<float>(text), "json-like float");
          }
        }};
