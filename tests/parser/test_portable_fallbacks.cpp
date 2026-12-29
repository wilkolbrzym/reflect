#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error_code;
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

std::uint64_t double_bits(double value) noexcept {
  return std::bit_cast<std::uint64_t>(value);
}

double reference_double(std::string_view lexeme, bool& valid) {
  double value = 0.0;
  const auto [ptr, ec] =
      std::from_chars(lexeme.data(), lexeme.data() + lexeme.size(), value,
                      std::chars_format::general);
  valid = ec == std::errc{} && ptr == lexeme.data() + lexeme.size() &&
          std::isfinite(value);
  return value;
}

void check_parse_token(std::string_view lexeme) {
  bool reference_valid = false;
  const double reference = reference_double(lexeme, reference_valid);
  const bool native_valid =
      reflect::engine::detail::validate_double_token(lexeme);
  const bool portable_valid =
      reflect::engine::detail::validate_double_token_portable(lexeme);
  expect_eq(native_valid, reference_valid,
           "native validation parity for " + std::string{lexeme});
  expect_eq(portable_valid, reference_valid,
           "portable validation parity for " + std::string{lexeme});

  const double native =
      reflect::engine::detail::decode_double_token(lexeme);
  const double portable =
      reflect::engine::detail::decode_double_token_portable(lexeme);
  if (reference_valid) {
    expect_eq(double_bits(native), double_bits(reference),
             "native decode parity for " + std::string{lexeme});
    expect_eq(double_bits(portable), double_bits(reference),
             "portable decode parity for " + std::string{lexeme});
  } else {
    expect_eq(double_bits(native), double_bits(portable),
             "invalid-token decode parity for " + std::string{lexeme});
  }

  const auto typed = reflect::json::parse<double>(lexeme);
  if (reference_valid) {
    check(typed.has_value(),
          "typed parse accepts " + std::string{lexeme});
    if (typed) {
      expect_eq(double_bits(*typed), double_bits(reference),
               "typed parse parity for " + std::string{lexeme});
    }
  } else {
    check(!typed.has_value(),
          "typed parse rejects " + std::string{lexeme});
    if (!typed) {
      expect_eq(typed.error().code, error_code::number_out_of_range,
               "typed parse range error for " + std::string{lexeme});
    }
  }
}

std::string format_with(bool portable, double value) {
  char buffer[64];
  std::memset(buffer, 0x7F, sizeof(buffer));
  char* end = nullptr;
  if (portable) {
    end = reflect::json::detail::write_double_decimal_portable(buffer, value);
  } else {
    end = reflect::json::detail::write_double_decimal(buffer, value);
  }
  const std::size_t length = static_cast<std::size_t>(end - buffer);
  check(length <= 32U, "double output stays within the 32-byte contract");
  for (std::size_t index = length; index < sizeof(buffer); ++index) {
    check(static_cast<unsigned char>(buffer[index]) == 0x7FU,
          "double formatter does not write past the returned pointer");
  }
  return std::string(buffer, end);
}

std::string format_with(bool portable, float value) {
  char buffer[64];
  std::memset(buffer, 0x7F, sizeof(buffer));
  char* end = nullptr;
  if (portable) {
    end = reflect::json::detail::write_float_decimal_portable(buffer, value);
  } else {
    end = reflect::json::detail::write_float_decimal(buffer, value);
  }
  const std::size_t length = static_cast<std::size_t>(end - buffer);
  check(length <= 32U, "float output stays within the 32-byte contract");
  for (std::size_t index = length; index < sizeof(buffer); ++index) {
    check(static_cast<unsigned char>(buffer[index]) == 0x7FU,
          "float formatter does not write past the returned pointer");
  }
  return std::string(buffer, end);
}

}  // namespace

// @test parser.portable_fallbacks.decimal_parity
[[maybe_unused]] static const registrar test_parser_portable_fallbacks_decimal_parity{
    "parser.portable_fallbacks.decimal_parity", [] {
      const std::vector<std::string_view> corpus{
          "0", "0.0", "-0.0", "1", "-1", "0.1", "0.3", "1.5", "3.141592653589793",
          "2.718281828459045", "123.456", "0.00123", "1.25e2", "-1.25e2",
          "1e-22", "1e23", "0.00000000000000000001", "123456789012345.5",
          "0.0000012345678901234567", "0.00004567890123456789",
          "9007199254740991", "9007199254740992",
          "9007199254740993", "9007199254740993.0",
          "12345678901234567890", "12345678901234567890.0",
          "123456789012345678901", "18446744073709551615",
          "18446744073709551616", "18446744073709551616.0",
          "1e308", "1e-308", "1e-323", "1.7976931348623157e308",
          "2.2250738585072014e-308", "5e-324", "-5e-324",
          "1.7976931348623159e308", "1e400", "-1e400", "1e-400", "-1e-400",
          "0e999999999999999999999999", "1e-00000000000000000000000000000000000005"};
      for (const std::string_view lexeme : corpus) {
        check_parse_token(lexeme);
      }

      const auto overflow_dom = reflect::json::parse<double>("1e400");
      check(!overflow_dom.has_value(), "DOM rejects double overflow");
      if (!overflow_dom) {
        expect_eq(overflow_dom.error().code, error_code::number_out_of_range);
      }
      const auto underflow_dom = reflect::json::parse<double>("1e-400");
      check(!underflow_dom.has_value(), "DOM rejects double underflow");
      if (!underflow_dom) {
        expect_eq(underflow_dom.error().code, error_code::number_out_of_range);
      }
      const auto negative_underflow =
          reflect::json::ondemand::parse<double>("-1e-400");
      check(negative_underflow.has_value(),
            "on-demand parses negative underflow");
      if (negative_underflow) {
        expect_eq(*negative_underflow, 0.0);
        check(std::signbit(*negative_underflow),
              "on-demand keeps negative underflow sign");
      }
      const auto overflow_od = reflect::json::ondemand::parse<double>("1e400");
      check(!overflow_od.has_value(), "on-demand rejects double overflow");
      if (!overflow_od) {
        expect_eq(overflow_od.error().code, error_code::number_out_of_range);
      }
      const auto denominator = reflect::json::parse<double>("5e-324");
      check(denominator.has_value(), "DOM parses minimum subnormal");
      if (denominator) {
        expect_eq(double_bits(*denominator),
                 double_bits(std::numeric_limits<double>::denorm_min()));
      }
      const auto max_double =
          reflect::json::parse<double>("1.7976931348623157e308");
      check(max_double.has_value(), "DOM parses max double");
      if (max_double) {
        expect_eq(double_bits(*max_double),
                 double_bits(std::numeric_limits<double>::max()));
      }
      const auto above_max =
          reflect::json::parse<double>("1.7976931348623159e308");
      check(!above_max.has_value(), "DOM rejects value above max double");
      if (!above_max) {
        expect_eq(above_max.error().code, error_code::number_out_of_range);
      }

      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      for (int iteration = 0; iteration < 128; ++iteration) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const int digits = static_cast<int>((state >> 32U) % 16U) + 1;
        std::string lexeme;
        if ((state & 1U) != 0U) {
          lexeme.push_back('-');
        }
        lexeme.push_back(static_cast<char>('1' + (state >> 40U) % 9U));
        for (int digit = 1; digit < digits; ++digit) {
          state = state * 6364136223846793005ULL + 1442695040888963407ULL;
          lexeme.push_back(static_cast<char>('0' + ((state >> 33U) % 10U)));
        }
        if (((state >> 20U) & 1U) != 0U) {
          state = state * 6364136223846793005ULL + 1442695040888963407ULL;
          lexeme.push_back('.');
          const int fraction_digits =
              static_cast<int>((state >> 16U) % 6U) + 1;
          for (int digit = 0; digit < fraction_digits; ++digit) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            lexeme.push_back(
                static_cast<char>('0' + ((state >> 29U) % 10U)));
          }
        }
        if (((state >> 12U) & 1U) != 0U) {
          state = state * 6364136223846793005ULL + 1442695040888963407ULL;
          lexeme.push_back('e');
          const int exponent = static_cast<int>((state >> 24U) % 641U) - 320;
          lexeme += std::to_string(exponent);
        }
        check_parse_token(lexeme);
      }
    }};

// @test serializer.portable_fallbacks.float_format_parity
[[maybe_unused]] static const registrar test_serializer_portable_fallbacks_float_format_parity{
    "serializer.portable_fallbacks.float_format_parity", [] {
      const std::vector<std::string_view> double_corpus{
          "0.0", "-0.0", "0.1", "-0.25", "1.5", "3.141592653589793",
          "0.30000000000000004", "1e-5", "1.2e-4", "1.2e5", "1.2e7",
          "123.456", "123456.0", "1000000.0", "999999.0", "1e100", "1e-100",
          "1.7976931348623157e308", "2.2250738585072014e-308", "5e-324",
          "9007199254740991.0", "9007199254740992.0", "9007199254740993.0",
          "12345678901234567890.0", "18446744073709551616.0",
          "123456789012345678901.0", "1.2345678901234567e22",
          "0.0000012345678901234567"};
      for (const std::string_view lexeme : double_corpus) {
        bool valid = false;
        const double value = reference_double(lexeme, valid);
        check(valid, "double corpus parses: " + std::string{lexeme});
        if (!valid) {
          continue;
        }
        const std::string native = format_with(false, value);
        const std::string portable = format_with(true, value);
        expect_eq(portable, native,
                 "portable double formatter parity for " +
                     std::string{lexeme});
        char reference_buffer[64];
        const auto [ptr, ec] = std::to_chars(
            reference_buffer, reference_buffer + sizeof(reference_buffer),
            value);
        check(ec == std::errc{}, "std::to_chars success");
        if (ec == std::errc{}) {
          expect_eq(native,
                   std::string(reference_buffer, ptr),
                   "native matches std::to_chars for " +
                       std::string{lexeme});
        }
      }
      const std::pair<std::string_view, std::string_view> expected[] = {
          {"9007199254740993.0", "9007199254740992"},
          {"12345678901234567890.0", "12345678901234567168"},
          {"18446744073709551616.0", "18446744073709551616"},
          {"123456789012345678901.0", "123456789012345683968"},
          {"1.7976931348623157e308", "1.7976931348623157e+308"},
          {"2.2250738585072014e-308", "2.2250738585072014e-308"},
          {"5e-324", "5e-324"},
          {"0.1", "0.1"},
          {"3.141592653589793", "3.141592653589793"}};
      for (const auto& [lexeme, text] : expected) {
        bool valid = false;
        const double value = reference_double(lexeme, valid);
        check(valid, "expected corpus parses: " + std::string{lexeme});
        if (!valid) {
          continue;
        }
        expect_eq(format_with(true, value), std::string{text},
                 "portable expected spelling for " + std::string{lexeme});
        expect_eq(format_with(false, value), std::string{text},
                 "native expected spelling for " + std::string{lexeme});
      }

      const std::pair<float, std::string_view> float_expected[] = {
          {0.0F, "0"},
          {-0.0F, "-0"},
          {0.1F, "0.1"},
          {1e-5F, "1e-05"},
          {1.2e-4F, "0.00012"},
          {1.2e5F, "120000"},
          {1.2e7F, "1.2e+07"},
          {16777216.0F, "16777216"},
          {std::numeric_limits<float>::min(), "1.1754944e-38"},
          {std::numeric_limits<float>::max(), "3.4028235e+38"},
          {std::numeric_limits<float>::denorm_min(), "1e-45"},
          {123.5F, "123.5"},
          {0.33333334F, "0.33333334"}};
      for (const auto& [value, text] : float_expected) {
        expect_eq(format_with(true, value), std::string{text},
                 "portable float expected spelling");
        expect_eq(format_with(false, value), std::string{text},
                 "native float expected spelling");
      }
      for (const float value :
           {std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::quiet_NaN()}) {
        char buffer[64];
        std::memset(buffer, 0x5A, sizeof(buffer));
        check(reflect::json::detail::write_float_decimal_portable(buffer,
                                                                  value) ==
                  buffer,
              "portable non-finite float leaves buffer untouched");
        check(static_cast<unsigned char>(buffer[0]) == 0x5AU,
              "portable non-finite float untouched sentinel");
      }

      std::uint64_t state = 0x243F6A8885A308D3ULL;
      for (int iteration = 0; iteration < 256; ++iteration) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        std::uint64_t bits = state;
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        if (!std::isfinite(value)) {
          continue;
        }
        expect_eq(format_with(true, value), format_with(false, value),
                 "portable double bit-pattern parity");
      }
    }};
