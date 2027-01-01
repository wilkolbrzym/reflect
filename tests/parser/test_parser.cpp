#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::value;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::describe;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string result;
  for (const unsigned char byte : values) {
    result.push_back(static_cast<char>(byte));
  }
  return result;
}

std::uint64_t fnv1a64(std::string_view data) noexcept {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const char value : data) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::string make_records_document(int count) {
  std::string input;
  input.reserve(static_cast<std::size_t>(count) * 64U + 2U);
  input.push_back('[');
  for (int i = 0; i < count; ++i) {
    if (i != 0) {
      input.push_back(',');
    }
    input += "{\"id\":";
    input += std::to_string(i);
    input += ",\"name\":\"user";
    input += std::to_string(i);
    input += "\",\"active\":";
    input += (i % 2 == 0) ? "true" : "false";
    input += ",\"score\":";
    input += std::to_string(i % 100);
    input.push_back('.');
    input.push_back(static_cast<char>('0' + ((i * 7) % 100) / 10));
    input.push_back(static_cast<char>('0' + ((i * 7) % 100) % 10));
    input.push_back('}');
  }
  input.push_back(']');
  return input;
}

document parse_ok(std::string_view input,
                  std::source_location location =
                      std::source_location::current()) {
  auto result = reflect::json::parse(input);
  if (!result) {
    fail("expected parse to succeed for " + quote(input) + " but got " +
             describe(result.error()),
         location);
  }
  return std::move(*result);
}

void expect_error(std::string_view input, std::size_t expected_offset,
                  std::string_view expected_message,
                  std::source_location location =
                      std::source_location::current()) {
  auto result = reflect::json::parse(input);
  if (result) {
    fail("expected parse to fail for " + quote(input) +
             " but it succeeded with root kind " +
             describe(result->root().type()),
         location);
  }
  const auto& failure = result.error();
  if (failure.offset != expected_offset) {
    fail("error offset mismatch for " + quote(input) + ": actual " +
             describe(failure.offset) + " " + describe(failure) +
             ", expected offset " + describe(expected_offset) + " and message " +
             quote(expected_message),
         location);
  }
  if (std::string_view{failure.message} != expected_message) {
    fail("error message mismatch for " + quote(input) + ": actual " +
             quote(failure.message) + ", expected " + quote(expected_message),
         location);
  }
}

void expect_error_depth_parity(
    const reflect::engine::format::parse_options& options) {
  const std::string deep{"[[[1]]]"};
  auto result = reflect::json::parse(deep, options);
  if (result) {
    fail("expected depth limit to reject nested input");
  }
  check_eq(result.error().offset, std::size_t{2});
  check_eq(std::string_view{result.error().message},
           std::string_view{"maximum nesting depth exceeded"});
}

void expect_fast_slow_error_parity(std::string_view input,
                                   std::string_view expected_message = {}) {
  reflect::engine::format::parse_options slow_options;
  slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
  auto fast = reflect::json::parse(input);
  auto slow = reflect::json::parse(input, slow_options);
  if (fast) {
    fail("expected parse failure for " + quote(input));
  }
  if (slow) {
    fail("expected slow parse failure for " + quote(input));
  }
  check_eq(fast.error().offset, slow.error().offset);
  check_eq(std::string_view{fast.error().message},
           std::string_view{slow.error().message});
  check_eq(fast.error().code, slow.error().code);
  if (!expected_message.empty()) {
    check_eq(std::string_view{fast.error().message}, expected_message);
  }
}

// @test parser.scalar.null
[[maybe_unused]] static const registrar test_parser_scalar_null{
    "parser.scalar.null", [] {
      const document doc = parse_ok("null");
      check(doc.root().is_null(), "root is null");
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.scalar.true
[[maybe_unused]] static const registrar test_parser_scalar_true{
    "parser.scalar.true", [] {
      const document doc = parse_ok("true");
      check(doc.root().is_bool(), "root is bool");
      check_eq(doc.root().as_bool(), true);
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.scalar.false
[[maybe_unused]] static const registrar test_parser_scalar_false{
    "parser.scalar.false", [] {
      const document doc = parse_ok("false");
      check(doc.root().is_bool(), "root is bool");
      check_eq(doc.root().as_bool(), false);
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.scalar.whitespace_around_null
[[maybe_unused]] static const registrar test_parser_scalar_whitespace_around_null{
    "parser.scalar.whitespace_around_null", [] {
      const document doc = parse_ok(" \t\r\nnull\n\r\t ");
      check(doc.root().is_null(), "whitespace-wrapped null");
    }};

// @test parser.scalar.whitespace_around_true
[[maybe_unused]] static const registrar test_parser_scalar_whitespace_around_true{
    "parser.scalar.whitespace_around_true", [] {
      const document doc = parse_ok("  true  ");
      check_eq(doc.root().as_bool(), true);
      check(doc.root().is_bool(), "whitespace-wrapped true");
    }};

// @test parser.scalar.whitespace_around_false
[[maybe_unused]] static const registrar test_parser_scalar_whitespace_around_false{
    "parser.scalar.whitespace_around_false", [] {
      const document doc = parse_ok("\tfalse\n");
      check_eq(doc.root().as_bool(), false);
      check(doc.root().is_bool(), "whitespace-wrapped false");
    }};

// @test parser.scalar.string_empty
[[maybe_unused]] static const registrar test_parser_scalar_string_empty{
    "parser.scalar.string_empty", [] {
      const document doc = parse_ok(R"("")");
      check(doc.root().is_string(), "root string");
      check_eq(doc.root().as_string(), std::string_view{});
      check_eq(doc.root().size(), std::size_t{0});
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.scalar.string_basic
[[maybe_unused]] static const registrar test_parser_scalar_string_basic{
    "parser.scalar.string_basic", [] {
      const document doc = parse_ok(R"("hello world")");
      check(doc.root().is_string(), "root string");
      check_eq(doc.root().as_string(), std::string_view{"hello world"});
    }};

// @test parser.scalar.string_escapes
[[maybe_unused]] static const registrar test_parser_scalar_string_escapes{
    "parser.scalar.string_escapes", [] {
      const document doc = parse_ok(R"("a\"b\\c\/d\be\ff\ng\rh\ti")");
      check_eq(doc.root().as_string(),
               std::string_view{"a\"b\\c/d\be\ff\ng\rh\ti"});
    }};

// @test parser.scalar.string_unicode_escape
[[maybe_unused]] static const registrar test_parser_scalar_string_unicode_escape{
    "parser.scalar.string_unicode_escape", [] {
      const document doc = parse_ok(R"("\u0041\u20ac")");
      const std::string expected =
          std::string{"A"} + bytes({0xE2, 0x82, 0xAC});
      check_eq(doc.root().as_string(), std::string_view{expected});
    }};

// @test parser.scalar.string_surrogate_pair
[[maybe_unused]] static const registrar test_parser_scalar_string_surrogate_pair{
    "parser.scalar.string_surrogate_pair", [] {
      const document doc = parse_ok(R"("\uD83D\uDE00")");
      const std::string expected = bytes({0xF0, 0x9F, 0x98, 0x80});
      check_eq(doc.root().as_string(), std::string_view{expected});
    }};

// @test parser.scalar.string_raw_utf8
[[maybe_unused]] static const registrar test_parser_scalar_string_raw_utf8{
    "parser.scalar.string_raw_utf8", [] {
      const std::string utf8 = bytes({0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80});
      const std::string input = "\"" + utf8 + "\"";
      const document doc = parse_ok(input);
      check_eq(doc.root().as_string(), std::string_view{utf8});
    }};

// @test parser.scalar.string_embedded_nul
[[maybe_unused]] static const registrar test_parser_scalar_string_embedded_nul{
    "parser.scalar.string_embedded_nul", [] {
      const document doc = parse_ok(R"("a\u0000b")");
      const std::string expected{"a\0b", 3};
      check_eq(doc.root().as_string(), std::string_view{expected});
      check_eq(doc.root().size(), std::size_t{3});
    }};

// @test parser.scalar.string_long
[[maybe_unused]] static const registrar test_parser_scalar_string_long{
    "parser.scalar.string_long", [] {
      std::string content(5000, 'x');
      content[0] = 'A';
      content[content.size() - 1] = 'Z';
      const std::string input = "\"" + content + "\"";
      const document doc = parse_ok(input);
      check_eq(doc.root().as_string(), std::string_view{content});
      check_eq(doc.root().size(), std::size_t{5000});
    }};

// @test parser.scalar.string_whitespace_preserved
[[maybe_unused]] static const registrar test_parser_scalar_string_whitespace_preserved{
    "parser.scalar.string_whitespace_preserved", [] {
      const document doc = parse_ok(R"("  \t text \n ")");
      check_eq(doc.root().as_string(), std::string_view{"  \t text \n "});
    }};

// @test parser.scalar.string_whitespace_inner_raw_tab
[[maybe_unused]] static const registrar test_parser_scalar_string_whitespace_inner_raw_tab{
    "parser.scalar.string_whitespace_inner_raw_tab", [] {
      std::string input{"\""};
      input.push_back('\t');
      input += "\"";
      expect_error(input, 1, "control character in string");
    }};

// @test parser.number.zero
[[maybe_unused]] static const registrar test_parser_number_zero{
    "parser.number.zero", [] {
      const document doc = parse_ok("0");
      check(doc.root().is_int64(), "zero is integer");
      check_eq(doc.root().as_int64(), std::int64_t{0});
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.number.negative_zero_int
[[maybe_unused]] static const registrar test_parser_number_negative_zero_int{
    "parser.number.negative_zero_int", [] {
      const document doc = parse_ok("-0");
      check(doc.root().is_int64(), "minus zero is integer");
      check_eq(doc.root().as_int64(), std::int64_t{0});
    }};

// @test parser.number.positive_int
[[maybe_unused]] static const registrar test_parser_number_positive_int{
    "parser.number.positive_int", [] {
      check_eq(parse_ok("42").root().as_int64(), std::int64_t{42});
      check_eq(parse_ok("123456789").root().as_int64(),
               std::int64_t{123456789});
    }};

// @test parser.number.negative_int
[[maybe_unused]] static const registrar test_parser_number_negative_int{
    "parser.number.negative_int", [] {
      check_eq(parse_ok("-42").root().as_int64(), std::int64_t{-42});
      check_eq(parse_ok("-123456789").root().as_int64(),
               std::int64_t{-123456789});
    }};

// @test parser.number.int64_max
[[maybe_unused]] static const registrar test_parser_number_int64_max{
    "parser.number.int64_max", [] {
      const document doc = parse_ok("9223372036854775807");
      check(doc.root().is_int64(), "int64 max is integer");
      check_eq(doc.root().as_int64(),
               std::numeric_limits<std::int64_t>::max());
    }};

// @test parser.number.int64_min
[[maybe_unused]] static const registrar test_parser_number_int64_min{
    "parser.number.int64_min", [] {
      const document doc = parse_ok("-9223372036854775808");
      check(doc.root().is_int64(), "int64 min is integer");
      check_eq(doc.root().as_int64(),
               std::numeric_limits<std::int64_t>::min());
    }};

// @test parser.number.float_simple
[[maybe_unused]] static const registrar test_parser_number_float_simple{
    "parser.number.float_simple", [] {
      const document doc = parse_ok("1.5");
      check(doc.root().is_double(), "1.5 is double");
      check_eq(doc.root().as_double(), 1.5);
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.number.float_negative
[[maybe_unused]] static const registrar test_parser_number_float_negative{
    "parser.number.float_negative", [] {
      const document doc = parse_ok("-1.5");
      check(doc.root().is_double(), "-1.5 is double");
      check_eq(doc.root().as_double(), -1.5);
    }};

// @test parser.number.float_tenth
[[maybe_unused]] static const registrar test_parser_number_float_tenth{
    "parser.number.float_tenth", [] {
      const document doc = parse_ok("0.1");
      check(doc.root().is_double(), "0.1 is double");
      check_eq(doc.root().as_double(), 0.1);
    }};

// @test parser.number.float_negative_zero_sign
[[maybe_unused]] static const registrar test_parser_number_float_negative_zero_sign{
    "parser.number.float_negative_zero_sign", [] {
      const document doc = parse_ok("-0.0");
      check(doc.root().is_double(), "negative zero is double");
      check_eq(doc.root().as_double(), 0.0);
      check(std::signbit(doc.root().as_double()), "negative zero sign");
    }};

// @test parser.number.float_exponents
[[maybe_unused]] static const registrar test_parser_number_float_exponents{
    "parser.number.float_exponents", [] {
      check_eq(parse_ok("1e2").root().as_double(), 100.0);
      check_eq(parse_ok("1E2").root().as_double(), 100.0);
      check_eq(parse_ok("2.5e3").root().as_double(), 2500.0);
      check_eq(parse_ok("-1.25e-2").root().as_double(), -0.0125);
      check(parse_ok("1e2").root().is_double(), "exponent without fraction is double");
    }};

// @test parser.number.float_exponent_signs
[[maybe_unused]] static const registrar test_parser_number_float_exponent_signs{
    "parser.number.float_exponent_signs", [] {
      check_eq(parse_ok("1e+2").root().as_double(), 100.0);
      check_eq(parse_ok("1e-2").root().as_double(), 1e-2);
      check_eq(parse_ok("1E+2").root().as_double(), 100.0);
      check_eq(parse_ok("1E-2").root().as_double(), 1e-2);
      check_eq(parse_ok("0e0").root().as_double(), 0.0);
    }};

// @test parser.number.float_fraction_and_exponent
[[maybe_unused]] static const registrar test_parser_number_float_fraction_and_exponent{
    "parser.number.float_fraction_and_exponent", [] {
      check_eq(parse_ok("1.5e-3").root().as_double(), 1.5e-3);
      check_eq(parse_ok("-2.5E+7").root().as_double(), -2.5e7);
      check_eq(parse_ok("0.0e0").root().as_double(), 0.0);
      check_eq(parse_ok("12.25e10").root().as_double(), 12.25e10);
    }};

// @test parser.number.float_integral_forms_are_double
[[maybe_unused]] static const registrar test_parser_number_float_integral_forms_are_double{
    "parser.number.float_integral_forms_are_double", [] {
      const document dot = parse_ok("1.0");
      check(dot.root().is_double(), "1.0 is double");
      check_eq(dot.root().as_double(), 1.0);
      const document zero = parse_ok("0.0");
      check(zero.root().is_double(), "0.0 is double");
      const document padded = parse_ok("100.00");
      check(padded.root().is_double(), "100.00 is double");
      check_eq(padded.root().as_double(), 100.0);
    }};

// @test parser.number.float_large_finite
[[maybe_unused]] static const registrar test_parser_number_float_large_finite{
    "parser.number.float_large_finite", [] {
      check_eq(parse_ok("1e308").root().as_double(), 1e308);
      check_eq(parse_ok("1e-308").root().as_double(), 1e-308);
    }};

// @test parser.number.float_max_double
[[maybe_unused]] static const registrar test_parser_number_float_max_double{
    "parser.number.float_max_double", [] {
      const document doc = parse_ok("1.7976931348623157e308");
      check(doc.root().is_double(), "max double is double");
      check_eq(doc.root().as_double(), std::numeric_limits<double>::max());
    }};

// @test parser.number.integer_overflow_to_double_positive
[[maybe_unused]] static const registrar test_parser_number_integer_overflow_to_double_positive{
    "parser.number.integer_overflow_to_double_positive", [] {
      const document doc = parse_ok("9223372036854775808");
      check(doc.root().is_double(), "int64 overflow becomes double");
      check_eq(doc.root().as_double(), 9223372036854775808.0);
    }};

// @test parser.number.integer_overflow_to_double_negative
[[maybe_unused]] static const registrar test_parser_number_integer_overflow_to_double_negative{
    "parser.number.integer_overflow_to_double_negative", [] {
      const document doc = parse_ok("-9223372036854775809");
      check(doc.root().is_double(), "negative int64 overflow becomes double");
      check_eq(doc.root().as_double(), -9223372036854775808.0);
    }};

// @test parser.number.long_integer_to_double
[[maybe_unused]] static const registrar test_parser_number_long_integer_to_double{
    "parser.number.long_integer_to_double", [] {
      const document doc = parse_ok("123456789012345678901234567890");
      check(doc.root().is_double(), "very long integer becomes double");
      check(doc.root().as_double() > 1e29, "long integer magnitude lower bound");
      check(doc.root().as_double() < 1e30, "long integer magnitude upper bound");
    }};

// @test parser.number.huge_integer_out_of_range
[[maybe_unused]] static const registrar test_parser_number_huge_integer_out_of_range{
    "parser.number.huge_integer_out_of_range", [] {
      const std::string input(400, '9');
      expect_error(input, 0, "number out of range");
    }};

// @test parser.number.error_overflow_exponent
[[maybe_unused]] static const registrar test_parser_number_error_overflow_exponent{
    "parser.number.error_overflow_exponent", [] {
      expect_error("1e309", 0, "number out of range");
      expect_error("1e400", 0, "number out of range");
    }};

// @test parser.number.error_underflow_exponent
[[maybe_unused]] static const registrar test_parser_number_error_underflow_exponent{
    "parser.number.error_underflow_exponent", [] {
      expect_error("1e-400", 0, "number out of range");
    }};

// @test parser.number.error_overflow_negative
[[maybe_unused]] static const registrar test_parser_number_error_overflow_negative{
    "parser.number.error_overflow_negative", [] {
      expect_error("-1e309", 0, "number out of range");
    }};

// @test parser.number.error_overflow_with_whitespace
[[maybe_unused]] static const registrar test_parser_number_error_overflow_with_whitespace{
    "parser.number.error_overflow_with_whitespace", [] {
      expect_error("   1e999", 3, "number out of range");
      expect_error("  -1e999", 2, "number out of range");
    }};

// @test parser.number.error_leading_zero
[[maybe_unused]] static const registrar test_parser_number_error_leading_zero{
    "parser.number.error_leading_zero", [] {
      expect_error("01", 1, "leading zero in number");
      expect_error("00", 1, "leading zero in number");
      expect_error("01.5", 1, "leading zero in number");
      expect_error("01e2", 1, "leading zero in number");
    }};

// @test parser.number.error_leading_zero_negative
[[maybe_unused]] static const registrar test_parser_number_error_leading_zero_negative{
    "parser.number.error_leading_zero_negative", [] {
      expect_error("-01", 2, "leading zero in number");
      expect_error("-00", 2, "leading zero in number");
    }};

// @test parser.number.error_fraction_no_digit
[[maybe_unused]] static const registrar test_parser_number_error_fraction_no_digit{
    "parser.number.error_fraction_no_digit", [] {
      expect_error("1.", 2, "expected digit in fraction");
      expect_error("1.x", 2, "expected digit in fraction");
      expect_error("-2.e3", 3, "expected digit in fraction");
      expect_error("1..2", 2, "expected digit in fraction");
    }};

// @test parser.number.error_exponent_no_digit
[[maybe_unused]] static const registrar test_parser_number_error_exponent_no_digit{
    "parser.number.error_exponent_no_digit", [] {
      expect_error("1e", 2, "expected digit in exponent");
      expect_error("1ex", 2, "expected digit in exponent");
      expect_error("1.5e", 4, "expected digit in exponent");
      expect_error("1e+", 3, "expected digit in exponent");
      expect_error("1e-", 3, "expected digit in exponent");
      expect_error("1e+x", 3, "expected digit in exponent");
    }};

// @test parser.number.error_minus_only
[[maybe_unused]] static const registrar test_parser_number_error_minus_only{
    "parser.number.error_minus_only", [] {
      expect_error("-", 1, "invalid number");
    }};

// @test parser.number.error_minus_invalid_char
[[maybe_unused]] static const registrar test_parser_number_error_minus_invalid_char{
    "parser.number.error_minus_invalid_char", [] {
      expect_error("-x", 1, "invalid number");
      expect_error("- 1", 1, "invalid number");
      expect_error("--1", 1, "invalid number");
      expect_error("-Infinity", 1, "invalid number");
    }};

// @test parser.number.error_plus_sign
[[maybe_unused]] static const registrar test_parser_number_error_plus_sign{
    "parser.number.error_plus_sign", [] {
      expect_error("+1", 0, "expected value");
    }};

// @test parser.number.error_leading_dot
[[maybe_unused]] static const registrar test_parser_number_error_leading_dot{
    "parser.number.error_leading_dot", [] {
      expect_error(".5", 0, "expected value");
    }};

// @test parser.number.error_nan_and_infinity
[[maybe_unused]] static const registrar test_parser_number_error_nan_and_infinity{
    "parser.number.error_nan_and_infinity", [] {
      expect_error("NaN", 0, "expected value");
      expect_error("Infinity", 0, "expected value");
      expect_error("-NaN", 1, "invalid number");
    }};

// @test parser.number.node_counts
[[maybe_unused]] static const registrar test_parser_number_node_counts{
    "parser.number.node_counts", [] {
      check_eq(parse_ok("1.5").node_count(), std::size_t{2});
      check_eq(parse_ok("-99").node_count(), std::size_t{2});
      check_eq(parse_ok("[1,2,3]").node_count(), std::size_t{5});
    }};

// @test parser.array.empty
[[maybe_unused]] static const registrar test_parser_array_empty{
    "parser.array.empty", [] {
      const document doc = parse_ok("[]");
      check(doc.root().is_array(), "root array");
      check_eq(doc.root().size(), std::size_t{0});
      check(doc.root().empty(), "empty array");
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.array.empty_with_whitespace
[[maybe_unused]] static const registrar test_parser_array_empty_with_whitespace{
    "parser.array.empty_with_whitespace", [] {
      const document doc = parse_ok("[ \t\r\n ]");
      check(doc.root().is_array(), "root array");
      check(doc.root().empty(), "empty array with whitespace");
    }};

// @test parser.array.single_int
[[maybe_unused]] static const registrar test_parser_array_single_int{
    "parser.array.single_int", [] {
      const document doc = parse_ok("[42]");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()[0].as_int64(), std::int64_t{42});
    }};

// @test parser.array.multiple_ints
[[maybe_unused]] static const registrar test_parser_array_multiple_ints{
    "parser.array.multiple_ints", [] {
      const document doc = parse_ok("[1, 2, 3, 4, 5]");
      check_eq(doc.root().size(), std::size_t{5});
      for (int index = 0; index < 5; ++index) {
        check_eq(doc.root()[static_cast<std::size_t>(index)].as_int64(),
                 static_cast<std::int64_t>(index + 1));
      }
    }};

// @test parser.array.mixed_scalars
[[maybe_unused]] static const registrar test_parser_array_mixed_scalars{
    "parser.array.mixed_scalars", [] {
      const document doc = parse_ok(R"([null,true,false,1,-2,3.5,"text"])");
      check_eq(doc.root().size(), std::size_t{7});
      check(doc.root()[0].is_null(), "element 0 null");
      check_eq(doc.root()[1].as_bool(), true);
      check_eq(doc.root()[2].as_bool(), false);
      check_eq(doc.root()[3].as_int64(), std::int64_t{1});
      check_eq(doc.root()[4].as_int64(), std::int64_t{-2});
      check_eq(doc.root()[5].as_double(), 3.5);
      check_eq(doc.root()[6].as_string(), std::string_view{"text"});
    }};

// @test parser.array.nested
[[maybe_unused]] static const registrar test_parser_array_nested{
    "parser.array.nested", [] {
      const document doc = parse_ok("[[1,2],[3,4]]");
      check_eq(doc.root().size(), std::size_t{2});
      check(doc.root()[0].is_array(), "first nested array");
      check_eq(doc.root()[0].size(), std::size_t{2});
      check_eq(doc.root()[0][0].as_int64(), std::int64_t{1});
      check_eq(doc.root()[0][1].as_int64(), std::int64_t{2});
      check_eq(doc.root()[1][0].as_int64(), std::int64_t{3});
      check_eq(doc.root()[1][1].as_int64(), std::int64_t{4});
    }};

// @test parser.array.deep_nested_three
[[maybe_unused]] static const registrar test_parser_array_deep_nested_three{
    "parser.array.deep_nested_three", [] {
      const document doc = parse_ok("[[[1]]]");
      check_eq(doc.root()[0][0][0].as_int64(), std::int64_t{1});
      check_eq(doc.root()[0][0].size(), std::size_t{1});
    }};

// @test parser.array.objects
[[maybe_unused]] static const registrar test_parser_array_objects{
    "parser.array.objects", [] {
      const document doc =
          parse_ok(R"([{"id":1,"name":"a"},{"id":2,"name":"b"}])");
      check_eq(doc.root().size(), std::size_t{2});
      check(doc.root()[0].is_object(), "first item object");
      check_eq(doc.root()[0]["id"].as_int64(), std::int64_t{1});
      check_eq(doc.root()[0]["name"].as_string(), std::string_view{"a"});
      check_eq(doc.root()[1]["id"].as_int64(), std::int64_t{2});
      check_eq(doc.root()[1]["name"].as_string(), std::string_view{"b"});
    }};

// @test parser.array.of_nested_arrays
[[maybe_unused]] static const registrar test_parser_array_of_nested_arrays{
    "parser.array.of_nested_arrays", [] {
      const document doc = parse_ok("[[[]],[[],[1]],[]]");
      check_eq(doc.root().size(), std::size_t{3});
      check(doc.root()[0].size() == 1, "first branch size");
      check(doc.root()[0][0].empty(), "inner empty array");
      check_eq(doc.root()[1].size(), std::size_t{2});
      check(doc.root()[1][0].empty(), "second branch empty array");
      check_eq(doc.root()[1][1][0].as_int64(), std::int64_t{1});
      check(doc.root()[2].empty(), "third branch empty");
    }};

// @test parser.array.whitespace_everywhere
[[maybe_unused]] static const registrar test_parser_array_whitespace_everywhere{
    "parser.array.whitespace_everywhere", [] {
      const document doc = parse_ok(" [ 1 , 2 , 3 ] ");
      check_eq(doc.root().size(), std::size_t{3});
      check_eq(doc.root()[2].as_int64(), std::int64_t{3});
    }};

// @test parser.array.tabs_newlines_inside
[[maybe_unused]] static const registrar test_parser_array_tabs_newlines_inside{
    "parser.array.tabs_newlines_inside", [] {
      const document doc = parse_ok("[\n\t1,\r\n\t2\n]");
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[1].as_int64(), std::int64_t{2});
    }};

// @test parser.array.node_count
[[maybe_unused]] static const registrar test_parser_array_node_count{
    "parser.array.node_count", [] {
      check_eq(parse_ok("[1,2]").node_count(), std::size_t{4});
      check_eq(parse_ok("[1,[2]]").node_count(), std::size_t{5});
    }};

// @test parser.array.error.unterminated_open
[[maybe_unused]] static const registrar test_parser_array_error_unterminated_open{
    "parser.array.error.unterminated_open", [] {
      expect_error("[", 1, "unterminated array");
    }};

// @test parser.array.error.unterminated_open_whitespace
[[maybe_unused]] static const registrar test_parser_array_error_unterminated_open_whitespace{
    "parser.array.error.unterminated_open_whitespace", [] {
      expect_error("[   ", 4, "unterminated array");
      expect_error("[\n\t", 3, "unterminated array");
    }};

// @test parser.array.error.unterminated_after_element
[[maybe_unused]] static const registrar test_parser_array_error_unterminated_after_element{
    "parser.array.error.unterminated_after_element", [] {
      expect_error("[1", 2, "expected ',' or ']'");
      expect_error("[1,2", 4, "expected ',' or ']'");
      expect_error("[1,2,3 ", 7, "expected ',' or ']'");
    }};

// @test parser.array.error.unterminated_after_comma
[[maybe_unused]] static const registrar test_parser_array_error_unterminated_after_comma{
    "parser.array.error.unterminated_after_comma", [] {
      expect_error("[1,", 3, "unexpected end of input");
      expect_error("[1, ", 4, "unexpected end of input");
    }};

// @test parser.array.error.trailing_comma_bracket
[[maybe_unused]] static const registrar test_parser_array_error_trailing_comma_bracket{
    "parser.array.error.trailing_comma_bracket", [] {
      expect_error("[1,]", 3, "expected value");
      expect_error("[1,2,]", 5, "expected value");
      expect_error("[true,]", 6, "expected value");
    }};

// @test parser.array.error.trailing_comma_with_space
[[maybe_unused]] static const registrar test_parser_array_error_trailing_comma_with_space{
    "parser.array.error.trailing_comma_with_space", [] {
      expect_error("[1, ]", 4, "expected value");
      expect_error("[1, \n ]", 6, "expected value");
    }};

// @test parser.array.error.leading_comma
[[maybe_unused]] static const registrar test_parser_array_error_leading_comma{
    "parser.array.error.leading_comma", [] {
      expect_error("[,]", 1, "expected value");
      expect_error("[,1]", 1, "expected value");
    }};

// @test parser.array.error.double_comma
[[maybe_unused]] static const registrar test_parser_array_error_double_comma{
    "parser.array.error.double_comma", [] {
      expect_error("[1,,2]", 3, "expected value");
    }};

// @test parser.array.error.missing_comma
[[maybe_unused]] static const registrar test_parser_array_error_missing_comma{
    "parser.array.error.missing_comma", [] {
      expect_error("[1 2]", 3, "expected ',' or ']'");
      expect_error("[true false]", 6, "expected ',' or ']'");
    }};

// @test parser.array.error.semicolon_separator
[[maybe_unused]] static const registrar test_parser_array_error_semicolon_separator{
    "parser.array.error.semicolon_separator", [] {
      expect_error("[1;2]", 2, "expected ',' or ']'");
    }};

// @test parser.array.error.bad_token
[[maybe_unused]] static const registrar test_parser_array_error_bad_token{
    "parser.array.error.bad_token", [] {
      expect_error("[x]", 1, "expected value");
      expect_error("[1,x]", 3, "expected value");
    }};

// @test parser.array.error.trailing_data_extra_bracket
[[maybe_unused]] static const registrar test_parser_array_error_trailing_data_extra_bracket{
    "parser.array.error.trailing_data_extra_bracket", [] {
      expect_error("[]]", 2, "unexpected trailing data");
      expect_error("[1,2]]", 5, "unexpected trailing data");
    }};

// @test parser.array.error.nested_inner_trailing_comma
[[maybe_unused]] static const registrar test_parser_array_error_nested_inner_trailing_comma{
    "parser.array.error.nested_inner_trailing_comma", [] {
      expect_error("[[1,]", 4, "expected value");
      expect_error("[[1],]", 5, "expected value");
    }};

// @test parser.array.error.nested_unterminated
[[maybe_unused]] static const registrar test_parser_array_error_nested_unterminated{
    "parser.array.error.nested_unterminated", [] {
      expect_error("[[1]", 4, "expected ',' or ']'");
      expect_error("[[1", 3, "expected ',' or ']'");
    }};

// @test parser.object.empty
[[maybe_unused]] static const registrar test_parser_object_empty{
    "parser.object.empty", [] {
      const document doc = parse_ok("{}");
      check(doc.root().is_object(), "root object");
      check_eq(doc.root().size(), std::size_t{0});
      check(doc.root().empty(), "empty object");
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test parser.object.empty_with_whitespace
[[maybe_unused]] static const registrar test_parser_object_empty_with_whitespace{
    "parser.object.empty_with_whitespace", [] {
      const document doc = parse_ok("{ \t\n\r }");
      check(doc.root().is_object(), "root object");
      check(doc.root().empty(), "empty object with whitespace");
    }};

// @test parser.object.single_pair
[[maybe_unused]] static const registrar test_parser_object_single_pair{
    "parser.object.single_pair", [] {
      const document doc = parse_ok(R"({"a":1})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{1});
      check_eq(doc.node_count(), std::size_t{3});
    }};

// @test parser.object.multiple_pairs
[[maybe_unused]] static const registrar test_parser_object_multiple_pairs{
    "parser.object.multiple_pairs", [] {
      const document doc = parse_ok(R"({"a":1,"b":2,"c":3})");
      check_eq(doc.root().size(), std::size_t{3});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{1});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});
      check_eq(doc.root()["c"].as_int64(), std::int64_t{3});
    }};

// @test parser.object.nested
[[maybe_unused]] static const registrar test_parser_object_nested{
    "parser.object.nested", [] {
      const document doc =
          parse_ok(R"({"user":{"name":"ada","tags":["x","y"]}})");
      check(doc.root()["user"].is_object(), "nested user object");
      check_eq(doc.root()["user"]["name"].as_string(),
               std::string_view{"ada"});
      check_eq(doc.root()["user"]["tags"].size(), std::size_t{2});
      check_eq(doc.root()["user"]["tags"][1].as_string(),
               std::string_view{"y"});
    }};

// @test parser.object.with_array_value
[[maybe_unused]] static const registrar test_parser_object_with_array_value{
    "parser.object.with_array_value", [] {
      const document doc = parse_ok(R"({"items":[1,2,3]})");
      check(doc.root()["items"].is_array(), "array value");
      check_eq(doc.root()["items"].size(), std::size_t{3});
      check_eq(doc.root()["items"][2].as_int64(), std::int64_t{3});
    }};

// @test parser.object.mixed_values
[[maybe_unused]] static const registrar test_parser_object_mixed_values{
    "parser.object.mixed_values", [] {
      const document doc =
          parse_ok(R"({"n":null,"t":true,"f":false,"i":7,"d":1.25,"s":"x"})");
      check(doc.root()["n"].is_null(), "null member");
      check_eq(doc.root()["t"].as_bool(), true);
      check_eq(doc.root()["f"].as_bool(), false);
      check_eq(doc.root()["i"].as_int64(), std::int64_t{7});
      check_eq(doc.root()["d"].as_double(), 1.25);
      check_eq(doc.root()["s"].as_string(), std::string_view{"x"});
    }};

// @test parser.object.empty_key
[[maybe_unused]] static const registrar test_parser_object_empty_key{
    "parser.object.empty_key", [] {
      const document doc = parse_ok(R"({"":42})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root().key_at(0), std::string_view{});
      check(doc.root().contains(""), "empty key present");
      check_eq(doc.root()[""].as_int64(), std::int64_t{42});
    }};

// @test parser.object.escaped_key
[[maybe_unused]] static const registrar test_parser_object_escaped_key{
    "parser.object.escaped_key", [] {
      const document doc = parse_ok(R"({"a\"b\nc":1})");
      check_eq(doc.root().key_at(0), std::string_view{"a\"b\nc"});
      check_eq(doc.root()["a\"b\nc"].as_int64(), std::int64_t{1});
    }};

// @test parser.object.unicode_key
[[maybe_unused]] static const registrar test_parser_object_unicode_key{
    "parser.object.unicode_key", [] {
      const document doc = parse_ok(R"({"\u20ac":1})");
      const std::string key = bytes({0xE2, 0x82, 0xAC});
      check_eq(doc.root().key_at(0), std::string_view{key});
      check_eq(doc.root()[key].as_int64(), std::int64_t{1});
    }};

// @test parser.object.unicode_surrogate_key
[[maybe_unused]] static const registrar test_parser_object_unicode_surrogate_key{
    "parser.object.unicode_surrogate_key", [] {
      const document doc = parse_ok(R"({"\uD83D\uDE00":1})");
      const std::string key = bytes({0xF0, 0x9F, 0x98, 0x80});
      check_eq(doc.root().key_at(0), std::string_view{key});
      check(doc.root().contains(key), "surrogate key present");
    }};

// @test parser.object.whitespace_everywhere
[[maybe_unused]] static const registrar test_parser_object_whitespace_everywhere{
    "parser.object.whitespace_everywhere", [] {
      const document doc = parse_ok("  { \n \"a\" \t : \r 1 , \n \"b\" : 2 \t } ");
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{1});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});
    }};

// @test parser.object.key_order_preserved
[[maybe_unused]] static const registrar test_parser_object_key_order_preserved{
    "parser.object.key_order_preserved", [] {
      const document doc = parse_ok(R"({"z":1,"a":2,"m":3,"b":4})");
      check_eq(doc.root().key_at(0), std::string_view{"z"});
      check_eq(doc.root().key_at(1), std::string_view{"a"});
      check_eq(doc.root().key_at(2), std::string_view{"m"});
      check_eq(doc.root().key_at(3), std::string_view{"b"});
    }};

// @test parser.object.nested_member_staging
[[maybe_unused]] static const registrar test_parser_object_nested_member_staging{
    "parser.object.nested_member_staging", [] {
      const std::string_view cases[] = {
          R"({"a":1,"b":{"c":2},"d":3})",
          R"({"a":1,"b":[{"c":2}],"d":3})",
          R"({"a":1,"b":{},"c":2})",
          R"({"a":1,"b":[],"c":2})",
          R"({"a":1,"b":[[{"c":2}]],"d":[1,2]})",
          R"({"a\"b":1,"c":{"d":2},"e":3})",
          R"({"":[{"x":1}],"tail":2})",
          R"({"id":0,"tags":["alpha","beta","gamma"],"meta":{"active":true,"scores":[1.5,2.5,3.5],"info":{"level":3,"label":"nested-node"}}})",
      };
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      for (const std::string_view input : cases) {
        const document fast = parse_ok(input);
        check_eq(reflect::json::stringify(fast), std::string{input});
        check_eq(fnv1a64(reflect::json::stringify(fast)), fnv1a64(input));
        auto slow = reflect::json::parse(input, slow_options);
        check(slow.has_value(), "full parser accepts nested staging case");
        if (slow) {
          check_eq(reflect::json::stringify(*slow), std::string{input});
          check_eq(slow->node_count(), fast.node_count());
        }
      }
      const document record = parse_ok(cases[7]);
      check_eq(record.root().size(), std::size_t{3});
      check_eq(record.root().key_at(0), std::string_view{"id"});
      check_eq(record.root().key_at(1), std::string_view{"tags"});
      check_eq(record.root().key_at(2), std::string_view{"meta"});
      check_eq(record.root()["tags"][2].as_string(),
               std::string_view{"gamma"});
      check_eq(record.root()["meta"].size(), std::size_t{3});
      check_eq(record.root()["meta"].key_at(0), std::string_view{"active"});
      check_eq(record.root()["meta"].key_at(1), std::string_view{"scores"});
      check_eq(record.root()["meta"].key_at(2), std::string_view{"info"});
      check_eq(record.root()["meta"]["scores"][1].as_double(), 2.5);
      check_eq(record.root()["meta"]["info"]["level"].as_int64(),
               std::int64_t{3});
      check_eq(record.root()["meta"]["info"]["label"].as_string(),
               std::string_view{"nested-node"});
    }};

// @test parser.object.nested_member_duplicates
[[maybe_unused]] static const registrar test_parser_object_nested_member_duplicates{
    "parser.object.nested_member_duplicates", [] {
      const std::string_view input = R"({"a":1,"b":{"c":2},"a":3,"b":4})";
      const document last = parse_ok(input);
      check_eq(reflect::json::stringify(last),
               std::string{R"({"a":3,"b":4})"});
      check_eq(last.root().key_at(0), std::string_view{"a"});
      check_eq(last.root().key_at(1), std::string_view{"b"});

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first = reflect::json::parse(input, first_options);
      check(first.has_value(), "first_wins accepts duplicate after nested");
      if (first) {
        check_eq(reflect::json::stringify(*first),
                 std::string{R"({"a":1,"b":{"c":2}})"});
      }

      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto rejected = reflect::json::parse(input, reject_options);
      check(!rejected.has_value(), "reject duplicate after nested fails");
      if (!rejected) {
        check_eq(rejected.error().offset, std::size_t{19});
        check_eq(rejected.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{rejected.error().message},
                 std::string_view{"duplicate object key"});
      }

      const document duplicate_value =
          parse_ok(R"({"a":{"c":1},"b":2,"a":3})");
      check_eq(reflect::json::stringify(duplicate_value),
               std::string{R"({"a":3,"b":2})"});
      check_eq(reflect::json::stringify(parse_ok(
                   R"({"a":[1],"b":{"c":2},"a":[2,3]})")),
               std::string{R"({"a":[2,3],"b":{"c":2}})"});
    }};

// @test parser.object.nested_member_errors
[[maybe_unused]] static const registrar test_parser_object_nested_member_errors{
    "parser.object.nested_member_errors", [] {
      const std::string_view inputs[] = {
          R"({"a":1,"b":{)",
          R"({"a":1,"b":{"c":2}",)",
          R"({"a":1,"b":[1,)}",
          R"({"a":1,"b":{"c":2},})",
          R"({"a":1,"b":{"c":2})",
          R"({"a":1,"b":[{"c":2}],"d")",
      };
      for (const std::string_view input : inputs) {
        auto fast = reflect::json::parse(input);
        check(!fast.has_value(), "malformed nested object fails");
        if (fast) {
          continue;
        }
        reflect::engine::format::parse_options slow_options;
        slow_options.duplicates =
            reflect::engine::format::duplicate_keys::reject;
        auto slow = reflect::json::parse(input, slow_options);
        check(!slow.has_value(), "full parser rejects malformed nested input");
        if (!slow) {
          check_eq(fast.error().offset, slow.error().offset);
          check_eq(std::string_view{fast.error().message},
                   std::string_view{slow.error().message});
          check_eq(fast.error().code, slow.error().code);
        }
      }
    }};

// @test parser.object.nested_member_wide_deep_spill
[[maybe_unused]] static const registrar
    test_parser_object_nested_member_wide_deep_spill{
    "parser.object.nested_member_wide_deep_spill", [] {
      std::string wide = "{";
      for (int i = 0; i < 70; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"k";
        wide += std::to_string(i);
        wide += "\":";
        wide += std::to_string(i);
      }
      wide += ",\"nested\":{\"leaf\":[1,2,3]},\"tail\":99}";
      const document wide_doc = parse_ok(wide);
      check_eq(wide_doc.root().size(), std::size_t{72});
      check_eq(wide_doc.root().key_at(0), std::string_view{"k0"});
      check_eq(wide_doc.root().key_at(69), std::string_view{"k69"});
      check_eq(wide_doc.root().key_at(70), std::string_view{"nested"});
      check_eq(wide_doc.root().key_at(71), std::string_view{"tail"});
      check_eq(wide_doc.root()["nested"]["leaf"][2].as_int64(),
               std::int64_t{3});
      check_eq(wide_doc.root()["tail"].as_int64(), std::int64_t{99});
      check_eq(reflect::json::stringify(wide_doc), wide);

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first = reflect::json::parse(wide, first_options);
      check(first.has_value(), "wide first_wins parse");
      if (first) {
        check_eq(reflect::json::stringify(*first), wide);
      }

      const auto wide_prefix = [] {
        std::string text;
        for (int i = 0; i < 20; ++i) {
          if (i != 0) {
            text.push_back(',');
          }
          text += "\"k";
          text += std::to_string(i);
          text += "\":";
          text += std::to_string(i);
        }
        return text;
      };
      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;

      const std::string direct_dup =
          std::string{"{"} + wide_prefix() +
          R"(,"k3":300,"nested":{"x":1},"tail":7})";
      const document direct_last = parse_ok(direct_dup);
      check_eq(direct_last.root()["k3"].as_int64(), std::int64_t{300});
      check_eq(direct_last.root()["nested"]["x"].as_int64(),
               std::int64_t{1});
      check_eq(direct_last.root()["tail"].as_int64(), std::int64_t{7});
      check_eq(direct_last.root().size(), std::size_t{22});
      auto direct_first = reflect::json::parse(direct_dup, first_options);
      check(direct_first.has_value(), "direct first_wins parse");
      if (direct_first) {
        check_eq(direct_first->root()["k3"].as_int64(), std::int64_t{3});
        check_eq(direct_first->root().size(), std::size_t{22});
      }
      auto direct_reject = reflect::json::parse(direct_dup, reject_options);
      check(!direct_reject.has_value(), "direct duplicate rejects");
      if (!direct_reject) {
        check_eq(direct_reject.error().code,
                 reflect::engine::error_code::duplicate_key);
      }

      const std::string direct_dup_object =
          std::string{"{"} + wide_prefix() +
          R"(,"k3":{"y":2},"tail":7})";
      const document direct_object_last = parse_ok(direct_dup_object);
      check_eq(direct_object_last.root()["k3"]["y"].as_int64(),
               std::int64_t{2});
      check_eq(direct_object_last.root()["tail"].as_int64(),
               std::int64_t{7});
      check_eq(direct_object_last.root().size(), std::size_t{21});
      auto direct_object_first =
          reflect::json::parse(direct_dup_object, first_options);
      check(direct_object_first.has_value(),
            "direct container duplicate first_wins parse");
      if (direct_object_first) {
        check_eq(direct_object_first->root()["k3"].as_int64(),
                 std::int64_t{3});
        check_eq(direct_object_first->root().size(), std::size_t{21});
      }
      auto direct_object_reject =
          reflect::json::parse(direct_dup_object, reject_options);
      check(!direct_object_reject.has_value(),
            "direct container duplicate rejects");
      if (!direct_object_reject) {
        check_eq(direct_object_reject.error().code,
                 reflect::engine::error_code::duplicate_key);
      }

      const std::string direct_array_object =
          std::string{"{"} + wide_prefix() +
          R"(,"arr":[{"q":1}],"tail":8})";
      const document direct_array_doc = parse_ok(direct_array_object);
      check_eq(direct_array_doc.root()["arr"][0]["q"].as_int64(),
               std::int64_t{1});
      check_eq(direct_array_doc.root()["tail"].as_int64(), std::int64_t{8});
      check_eq(direct_array_doc.root().size(), std::size_t{22});
      check_eq(reflect::json::stringify(direct_array_doc),
               direct_array_object);

      const std::string spilled_dup =
          std::string{"{"} + wide_prefix() +
          R"(,"nested":{"x":1},"k3":300,"extra":7})";
      const document last = parse_ok(spilled_dup);
      check_eq(last.root()["k0"].as_int64(), std::int64_t{0});
      check_eq(last.root()["k3"].as_int64(), std::int64_t{300});
      check_eq(last.root()["nested"]["x"].as_int64(), std::int64_t{1});
      check_eq(last.root()["extra"].as_int64(), std::int64_t{7});
      check_eq(last.root().size(), std::size_t{22});
      auto spilled_first = reflect::json::parse(spilled_dup, first_options);
      check(spilled_first.has_value(), "spilled first_wins parse");
      if (spilled_first) {
        check_eq(spilled_first->root()["k3"].as_int64(), std::int64_t{3});
        check_eq(spilled_first->root().size(), std::size_t{22});
      }
      auto spilled_reject =
          reflect::json::parse(spilled_dup, reject_options);
      check(!spilled_reject.has_value(), "spilled duplicate rejects");
      if (!spilled_reject) {
        check_eq(spilled_reject.error().code,
                 reflect::engine::error_code::duplicate_key);
      }

      std::string deep;
      const int levels = 24;
      for (int i = 0; i < levels; ++i) {
        deep += "{\"id\":";
        deep += std::to_string(i);
        deep += ",\"next\":";
      }
      deep += R"({"leaf":true})";
      deep.append(static_cast<std::size_t>(levels), '}');
      const document deep_doc = parse_ok(deep);
      value cursor = deep_doc.root();
      for (int i = 0; i < levels; ++i) {
        check_eq(cursor["id"].as_int64(), std::int64_t{i});
        cursor = cursor["next"];
      }
      check_eq(cursor["leaf"].as_bool(), true);
      check_eq(reflect::json::stringify(deep_doc), deep);
    }};

// @test parser.object.nested_member_staging_workspace
[[maybe_unused]] static const registrar test_parser_object_nested_member_workspace{
    "parser.object.nested_member_staging_workspace", [] {
      const std::string_view input =
          R"([{"id":0,"tags":["alpha","beta"],"meta":{"active":true,"scores":[1.5,2.5],"info":{"level":1,"label":"x"}}},)"
          R"({"id":1,"tags":["gamma"],"meta":{"active":false,"scores":[3.5],"info":{"level":2,"label":"y"}}}])";
      reflect::json::parser::workspace workspace;
      auto parsed = reflect::json::parser::parse(input, {}, workspace);
      check(parsed.has_value(), "workspace nested parse succeeds");
      if (parsed) {
        check_eq(parsed->root().size(), std::size_t{2});
        check_eq(reflect::json::stringify(*parsed), std::string{input});
      }
      check(workspace.pending_members().empty(),
            "nested objects within local staging leave pending buffer empty");
      check_eq(workspace.pending_members().capacity(), std::size_t{0});

      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      reflect::json::parser::workspace slow_workspace;
      auto slow = reflect::json::parser::parse(input, slow_options,
                                               slow_workspace);
      check(slow.has_value(), "full workspace nested parse succeeds");
      check_eq(slow_workspace.pending_members().capacity(), std::size_t{0});

      std::string wide = "{";
      for (int i = 0; i < 20; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"k";
        wide += std::to_string(i);
        wide += "\":";
        wide += std::to_string(i);
      }
      wide += ",\"nested\":{\"leaf\":true}}";
      reflect::json::parser::workspace spill_workspace;
      auto spilled = reflect::json::parser::parse(wide, {}, spill_workspace);
      check(spilled.has_value(), "wide workspace parse succeeds");
      if (spilled) {
        check_eq(reflect::json::stringify(*spilled), wide);
      }
      check(spill_workspace.pending_members().empty(),
            "spilled staging leaves pending buffer empty after finish");
      check(spill_workspace.pending_members().capacity() >= std::size_t{20},
            "wide object spills into pending storage");
    }};

// @test parser.object.error.unterminated_open
[[maybe_unused]] static const registrar test_parser_object_error_unterminated_open{
    "parser.object.error.unterminated_open", [] {
      expect_error("{", 1, "unterminated object");
    }};

// @test parser.object.error.unterminated_open_whitespace
[[maybe_unused]] static const registrar test_parser_object_error_unterminated_open_whitespace{
    "parser.object.error.unterminated_open_whitespace", [] {
      expect_error("{   ", 4, "unterminated object");
    }};

// @test parser.object.error.missing_colon_eof
[[maybe_unused]] static const registrar test_parser_object_error_missing_colon_eof{
    "parser.object.error.missing_colon_eof", [] {
      expect_error(R"({"a")", 4, "expected ':' after object key");
      expect_error(R"({"a" )", 5, "expected ':' after object key");
    }};

// @test parser.object.error.missing_colon_value
[[maybe_unused]] static const registrar test_parser_object_error_missing_colon_value{
    "parser.object.error.missing_colon_value", [] {
      expect_error(R"({"a" 1})", 5, "expected ':' after object key");
      expect_error(R"({"a" "b"})", 5, "expected ':' after object key");
    }};

// @test parser.object.error.missing_value
[[maybe_unused]] static const registrar test_parser_object_error_missing_value{
    "parser.object.error.missing_value", [] {
      expect_error(R"({"a":})", 5, "expected value");
      expect_error(R"({"a": })", 6, "expected value");
    }};

// @test parser.object.error.missing_value_eof
[[maybe_unused]] static const registrar test_parser_object_error_missing_value_eof{
    "parser.object.error.missing_value_eof", [] {
      expect_error(R"({"a":)", 5, "unexpected end of input");
      expect_error(R"({"a": )", 6, "unexpected end of input");
    }};

// @test parser.object.error.missing_comma_or_brace_eof
[[maybe_unused]] static const registrar test_parser_object_error_missing_comma_or_brace_eof{
    "parser.object.error.missing_comma_or_brace_eof", [] {
      expect_error(R"({"a":1)", 6, "expected ',' or '}'");
      expect_error(R"({"a":1 )", 7, "expected ',' or '}'");
    }};

// @test parser.object.error.missing_comma
[[maybe_unused]] static const registrar test_parser_object_error_missing_comma{
    "parser.object.error.missing_comma", [] {
      expect_error(R"({"a":1 "b":2})", 7, "expected ',' or '}'");
    }};

// @test parser.object.error.trailing_comma_eof
[[maybe_unused]] static const registrar test_parser_object_error_trailing_comma_eof{
    "parser.object.error.trailing_comma_eof", [] {
      expect_error(R"({"a":1,)", 7, "unterminated object");
    }};

// @test parser.object.error.trailing_comma_brace
[[maybe_unused]] static const registrar test_parser_object_error_trailing_comma_brace{
    "parser.object.error.trailing_comma_brace", [] {
      expect_error(R"({"a":1,})", 7, "expected string key");
    }};

// @test parser.object.error.trailing_comma_space_brace
[[maybe_unused]] static const registrar test_parser_object_error_trailing_comma_space_brace{
    "parser.object.error.trailing_comma_space_brace", [] {
      expect_error(R"({"a":1, })", 8, "expected string key");
    }};

// @test parser.object.error.double_comma
[[maybe_unused]] static const registrar test_parser_object_error_double_comma{
    "parser.object.error.double_comma", [] {
      expect_error(R"({"a":1,,"b":2})", 7, "expected string key");
    }};

// @test parser.object.error.non_string_key_number
[[maybe_unused]] static const registrar test_parser_object_error_non_string_key_number{
    "parser.object.error.non_string_key_number", [] {
      expect_error("{1:2}", 1, "expected string key");
      expect_error(R"({"a":1, 2:3})", 8, "expected string key");
    }};

// @test parser.object.error.non_string_key_ident
[[maybe_unused]] static const registrar test_parser_object_error_non_string_key_ident{
    "parser.object.error.non_string_key_ident", [] {
      expect_error("{a:1}", 1, "expected string key");
      expect_error("{true:1}", 1, "expected string key");
    }};

// @test parser.object.error.leading_comma_key
[[maybe_unused]] static const registrar test_parser_object_error_leading_comma_key{
    "parser.object.error.leading_comma_key", [] {
      expect_error("{,}", 1, "expected string key");
      expect_error(R"({,"a":1})", 1, "expected string key");
    }};

// @test parser.object.error.string_key_unterminated
[[maybe_unused]] static const registrar test_parser_object_error_string_key_unterminated{
    "parser.object.error.string_key_unterminated", [] {
      expect_error(R"({"abc})", 6, "unterminated string");
      expect_error(R"({"abc)", 5, "unterminated string");
    }};

// @test parser.object.error.key_escape_error
[[maybe_unused]] static const registrar test_parser_object_error_key_escape_error{
    "parser.object.error.key_escape_error", [] {
      expect_error(R"({"\q":1})", 3, "invalid escape sequence");
    }};

// @test parser.object.error.key_control_char
[[maybe_unused]] static const registrar test_parser_object_error_key_control_char{
    "parser.object.error.key_control_char", [] {
      std::string input{"{\"a"};
      input.push_back('\x01');
      input += R"(b":1})";
      expect_error(input, 3, "control character in string");
    }};

// @test parser.object.error.key_invalid_utf8
[[maybe_unused]] static const registrar test_parser_object_error_key_invalid_utf8{
    "parser.object.error.key_invalid_utf8", [] {
      std::string input{"{\""};
      input.push_back(static_cast<char>(0x80));
      input += R"(":1})";
      expect_error(input, 2, "invalid UTF-8");
    }};

// @test parser.object.error.nested_value_error_propagates
[[maybe_unused]] static const registrar test_parser_object_error_nested_value_error_propagates{
    "parser.object.error.nested_value_error_propagates", [] {
      expect_error(R"({"a":})", 5, "expected value");
      expect_error(R"({"a":[1,]})", 8, "expected value");
      expect_error(R"({"a":{"b":}})", 10, "expected value");
    }};

// @test parser.object.error.nested_value_string_error
[[maybe_unused]] static const registrar test_parser_object_error_nested_value_string_error{
    "parser.object.error.nested_value_string_error", [] {
      expect_error(R"({"a":"\q"})", 7, "invalid escape sequence");
      expect_error(R"({"a":"abc})", 10, "unterminated string");
      expect_error(R"({"a":"\u12G4"})", 10, "invalid unicode escape");
    }};

// @test parser.object.error.after_key_missing_colon_closed
[[maybe_unused]] static const registrar test_parser_object_error_after_key_missing_colon_closed{
    "parser.object.error.after_key_missing_colon_closed", [] {
      expect_error(R"({"a",1})", 4, "expected ':' after object key");
      expect_error(R"({"a"})", 4, "expected ':' after object key");
    }};

// @test parser.object.error.double_colon
[[maybe_unused]] static const registrar test_parser_object_error_double_colon{
    "parser.object.error.double_colon", [] {
      expect_error(R"({"a"::1})", 5, "expected value");
    }};

// @test parser.object.node_count
[[maybe_unused]] static const registrar test_parser_object_node_count{
    "parser.object.node_count", [] {
      check_eq(parse_ok(R"({"a":1})").node_count(), std::size_t{3});
      check_eq(parse_ok(R"({"a":1,"b":2})").node_count(), std::size_t{4});
      check_eq(parse_ok(R"({"a":{}})").node_count(), std::size_t{3});
    }};

// @test parser.duplicate_keys.last_wins
[[maybe_unused]] static const registrar test_parser_duplicate_keys_last_wins{
    "parser.duplicate_keys.last_wins", [] {
      const document doc = parse_ok(R"({"a":1,"a":2})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.first_position_kept
[[maybe_unused]] static const registrar test_parser_duplicate_keys_first_position_kept{
    "parser.duplicate_keys.first_position_kept", [] {
      const document doc = parse_ok(R"({"a":1,"b":2,"a":3})");
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{3});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.middle_duplicate
[[maybe_unused]] static const registrar test_parser_duplicate_keys_middle_duplicate{
    "parser.duplicate_keys.middle_duplicate", [] {
      const document doc = parse_ok(R"({"a":1,"b":2,"c":3,"b":4})");
      check_eq(doc.root().size(), std::size_t{3});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root().key_at(2), std::string_view{"c"});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{4});
    }};

// @test parser.duplicate_keys.different_types
[[maybe_unused]] static const registrar test_parser_duplicate_keys_different_types{
    "parser.duplicate_keys.different_types", [] {
      const document doc = parse_ok(R"({"a":"text","a":[1,2]})");
      check_eq(doc.root().size(), std::size_t{1});
      check(doc.root()["a"].is_array(), "last value type wins");
      check_eq(doc.root()["a"][1].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.null_overwrites_value
[[maybe_unused]] static const registrar test_parser_duplicate_keys_null_overwrites_value{
    "parser.duplicate_keys.null_overwrites_value", [] {
      const document doc = parse_ok(R"({"a":1,"a":null})");
      check(doc.root().contains("a"), "key still present");
      check(doc.root()["a"].is_null(), "last null wins");
    }};

// @test parser.duplicate_keys.three_duplicates
[[maybe_unused]] static const registrar test_parser_duplicate_keys_three_duplicates{
    "parser.duplicate_keys.three_duplicates", [] {
      const document doc = parse_ok(R"({"k":1,"k":2,"k":3})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()["k"].as_int64(), std::int64_t{3});
    }};

// @test parser.duplicate_keys.nested_independent
[[maybe_unused]] static const registrar test_parser_duplicate_keys_nested_independent{
    "parser.duplicate_keys.nested_independent", [] {
      const document doc =
          parse_ok(R"({"x":{"a":1,"a":2},"y":{"a":3,"a":4}})");
      check_eq(doc.root()["x"].size(), std::size_t{1});
      check_eq(doc.root()["y"].size(), std::size_t{1});
      check_eq(doc.root()["x"]["a"].as_int64(), std::int64_t{2});
      check_eq(doc.root()["y"]["a"].as_int64(), std::int64_t{4});
    }};

// @test parser.duplicate_keys.escaped_equivalent
[[maybe_unused]] static const registrar test_parser_duplicate_keys_escaped_equivalent{
    "parser.duplicate_keys.escaped_equivalent", [] {
      const document doc = parse_ok(R"({"a":1,"\u0061":2})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.unicode_equivalent
[[maybe_unused]] static const registrar test_parser_duplicate_keys_unicode_equivalent{
    "parser.duplicate_keys.unicode_equivalent", [] {
      const document doc = parse_ok(R"({"\u20ac":1,"€":2})");
      const std::string key = bytes({0xE2, 0x82, 0xAC});
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()[key].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.empty_key_duplicate
[[maybe_unused]] static const registrar test_parser_duplicate_keys_empty_key_duplicate{
    "parser.duplicate_keys.empty_key_duplicate", [] {
      const document doc = parse_ok(R"({"":1,"":2})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()[""].as_int64(), std::int64_t{2});
    }};

// @test parser.duplicate_keys.node_count_includes_overwritten
[[maybe_unused]] static const registrar test_parser_duplicate_keys_node_count_includes_overwritten{
    "parser.duplicate_keys.node_count_includes_overwritten", [] {
      const document doc = parse_ok(R"({"a":1,"a":2})");
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.node_count(), std::size_t{4});
    }};

// @test parser.trailing.null_then_null
[[maybe_unused]] static const registrar test_parser_trailing_null_then_null{
    "parser.trailing.null_then_null", [] {
      expect_error("null null", 5, "unexpected trailing data");
    }};

// @test parser.trailing.number_then_number
[[maybe_unused]] static const registrar test_parser_trailing_number_then_number{
    "parser.trailing.number_then_number", [] {
      expect_error("1 2", 2, "unexpected trailing data");
    }};

// @test parser.trailing.string_then_string
[[maybe_unused]] static const registrar test_parser_trailing_string_then_string{
    "parser.trailing.string_then_string", [] {
      expect_error(R"("a" "b")", 4, "unexpected trailing data");
    }};

// @test parser.trailing.true_false
[[maybe_unused]] static const registrar test_parser_trailing_true_false{
    "parser.trailing.true_false", [] {
      expect_error("truefalse", 4, "unexpected trailing data");
    }};

// @test parser.trailing.array_then_object
[[maybe_unused]] static const registrar test_parser_trailing_array_then_object{
    "parser.trailing.array_then_object", [] {
      expect_error("[] {}", 3, "unexpected trailing data");
    }};

// @test parser.trailing.object_then_array
[[maybe_unused]] static const registrar test_parser_trailing_object_then_array{
    "parser.trailing.object_then_array", [] {
      expect_error("{} []", 3, "unexpected trailing data");
    }};

// @test parser.trailing.zero_x
[[maybe_unused]] static const registrar test_parser_trailing_zero_x{
    "parser.trailing.zero_x", [] {
      expect_error("0x10", 1, "unexpected trailing data");
    }};

// @test parser.trailing.second_dot
[[maybe_unused]] static const registrar test_parser_trailing_second_dot{
    "parser.trailing.second_dot", [] {
      expect_error("1.2.3", 3, "unexpected trailing data");
      expect_error("1e2e3", 3, "unexpected trailing data");
    }};

// @test parser.trailing.nul_byte
[[maybe_unused]] static const registrar test_parser_trailing_nul_byte{
    "parser.trailing.nul_byte", [] {
      const std::string input{"null\0", 5};
      expect_error(input, 4, "unexpected trailing data");
    }};

// @test parser.trailing.bom_rejected_at_start
[[maybe_unused]] static const registrar test_parser_trailing_bom_rejected_at_start{
    "parser.trailing.bom_rejected_at_start", [] {
      const std::string input =
          bytes({0xEF, 0xBB, 0xBF}) + std::string{"null"};
      expect_error(input, 0, "expected value");
    }};

// @test parser.literal.error_nul_prefix
[[maybe_unused]] static const registrar test_parser_literal_error_nul_prefix{
    "parser.literal.error_nul_prefix", [] {
      expect_error("n", 1, "invalid literal");
      expect_error("nu", 2, "invalid literal");
      expect_error("nul", 3, "invalid literal");
      expect_error("nulx", 3, "invalid literal");
    }};

// @test parser.literal.error_true_prefix
[[maybe_unused]] static const registrar test_parser_literal_error_true_prefix{
    "parser.literal.error_true_prefix", [] {
      expect_error("t", 1, "invalid literal");
      expect_error("tr", 2, "invalid literal");
      expect_error("tru", 3, "invalid literal");
      expect_error("trux", 3, "invalid literal");
    }};

// @test parser.literal.error_false_prefix
[[maybe_unused]] static const registrar test_parser_literal_error_false_prefix{
    "parser.literal.error_false_prefix", [] {
      expect_error("f", 1, "invalid literal");
      expect_error("fa", 2, "invalid literal");
      expect_error("fal", 3, "invalid literal");
      expect_error("fals", 4, "invalid literal");
      expect_error("falsx", 4, "invalid literal");
    }};

// @test parser.literal.error_trailing_garbage
[[maybe_unused]] static const registrar test_parser_literal_error_trailing_garbage{
    "parser.literal.error_trailing_garbage", [] {
      expect_error("nullx", 4, "unexpected trailing data");
      expect_error("truex", 4, "unexpected trailing data");
      expect_error("falsex", 5, "unexpected trailing data");
    }};

// @test parser.literal.error_case_sensitive
[[maybe_unused]] static const registrar test_parser_literal_error_case_sensitive{
    "parser.literal.error_case_sensitive", [] {
      expect_error("True", 0, "expected value");
      expect_error("False", 0, "expected value");
      expect_error("NULL", 0, "expected value");
      expect_error("nULL", 1, "invalid literal");
    }};

// @test parser.literal.error_in_array
[[maybe_unused]] static const registrar test_parser_literal_error_in_array{
    "parser.literal.error_in_array", [] {
      expect_error("[nul]", 4, "invalid literal");
      expect_error("[tru]", 4, "invalid literal");
      expect_error("[fals]", 5, "invalid literal");
    }};

// @test parser.literal.error_in_object
[[maybe_unused]] static const registrar test_parser_literal_error_in_object{
    "parser.literal.error_in_object", [] {
      expect_error(R"({"a":tru})", 8, "invalid literal");
      expect_error(R"({"a":nul})", 8, "invalid literal");
    }};

// @test parser.literal.error_in_nested_array
[[maybe_unused]] static const registrar test_parser_literal_error_in_nested_array{
    "parser.literal.error_in_nested_array", [] {
      expect_error("[[tru]]", 5, "invalid literal");
    }};

// @test parser.string.error.unterminated_open
[[maybe_unused]] static const registrar test_parser_string_error_unterminated_open{
    "parser.string.error.unterminated_open", [] {
      expect_error(R"(")", 1, "unterminated string");
    }};

// @test parser.string.error.unterminated_content
[[maybe_unused]] static const registrar test_parser_string_error_unterminated_content{
    "parser.string.error.unterminated_content", [] {
      expect_error(R"("abc)", 4, "unterminated string");
      expect_error(R"("abc\")", 6, "unterminated string");
    }};

// @test parser.string.error.unterminated_in_array
[[maybe_unused]] static const registrar test_parser_string_error_unterminated_in_array{
    "parser.string.error.unterminated_in_array", [] {
      expect_error(R"(["abc)", 5, "unterminated string");
    }};

// @test parser.string.error.unterminated_in_object
[[maybe_unused]] static const registrar test_parser_string_error_unterminated_in_object{
    "parser.string.error.unterminated_in_object", [] {
      expect_error(R"({"k":"abc)", 9, "unterminated string");
    }};

// @test parser.string.error.invalid_escape
[[maybe_unused]] static const registrar test_parser_string_error_invalid_escape{
    "parser.string.error.invalid_escape", [] {
      expect_error(R"("\q")", 2, "invalid escape sequence");
      expect_error(R"("\x")", 2, "invalid escape sequence");
      expect_error(R"("\a")", 2, "invalid escape sequence");
    }};

// @test parser.string.error.invalid_escape_in_array
[[maybe_unused]] static const registrar test_parser_string_error_invalid_escape_in_array{
    "parser.string.error.invalid_escape_in_array", [] {
      expect_error(R"(["a\q"])", 4, "invalid escape sequence");
    }};

// @test parser.string.error.invalid_unicode_escape
[[maybe_unused]] static const registrar test_parser_string_error_invalid_unicode_escape{
    "parser.string.error.invalid_unicode_escape", [] {
      expect_error(R"("\u12G4")", 5, "invalid unicode escape");
      expect_error(R"("\uZZZZ")", 3, "invalid unicode escape");
      expect_error(R"("\u123")", 6, "invalid unicode escape");
    }};

// @test parser.string.error.unpaired_high_surrogate
[[maybe_unused]] static const registrar test_parser_string_error_unpaired_high_surrogate{
    "parser.string.error.unpaired_high_surrogate", [] {
      expect_error(R"("\uD800")", 1, "unpaired high surrogate");
      expect_error(R"("\uD800\uD800")", 1, "unpaired high surrogate");
      expect_error(R"("\uD800x")", 1, "unpaired high surrogate");
    }};

// @test parser.string.error.unpaired_low_surrogate
[[maybe_unused]] static const registrar test_parser_string_error_unpaired_low_surrogate{
    "parser.string.error.unpaired_low_surrogate", [] {
      expect_error(R"("\uDC00")", 1, "unpaired low surrogate");
      expect_error(R"("\uDFFF")", 1, "unpaired low surrogate");
    }};

// @test parser.string.error.control_character
[[maybe_unused]] static const registrar test_parser_string_error_control_character{
    "parser.string.error.control_character", [] {
      std::string input{"\"a"};
      input.push_back('\x01');
      input += "b\"";
      expect_error(input, 2, "control character in string");
    }};

// @test parser.string.error.control_in_object_value
[[maybe_unused]] static const registrar test_parser_string_error_control_in_object_value{
    "parser.string.error.control_in_object_value", [] {
      std::string input{R"({"k":"a)"};
      input.pop_back();
      input.push_back('\x1F');
      input += R"("})";
      expect_error(input, 6, "control character in string");
    }};

// @test parser.string.error.invalid_utf8
[[maybe_unused]] static const registrar test_parser_string_error_invalid_utf8{
    "parser.string.error.invalid_utf8", [] {
      std::string input{"\"a"};
      input.push_back(static_cast<char>(0xFF));
      input += "\"";
      expect_error(input, 2, "invalid UTF-8");
    }};

// @test parser.string.error.utf8_overlong
[[maybe_unused]] static const registrar test_parser_string_error_utf8_overlong{
    "parser.string.error.utf8_overlong", [] {
      std::string input{"\""};
      input.push_back(static_cast<char>(0xC0));
      input.push_back(static_cast<char>(0x80));
      input += "\"";
      expect_error(input, 1, "invalid UTF-8");
    }};

// @test parser.string.error.utf8_truncated
[[maybe_unused]] static const registrar test_parser_string_error_utf8_truncated{
    "parser.string.error.utf8_truncated", [] {
      std::string input{"\""};
      input.push_back(static_cast<char>(0xE2));
      input.push_back(static_cast<char>(0x82));
      input += "\"";
      expect_error(input, 3, "invalid UTF-8");
    }};

// @test parser.string.error.offset_after_prefix
[[maybe_unused]] static const registrar test_parser_string_error_offset_after_prefix{
    "parser.string.error.offset_after_prefix", [] {
      expect_error(R"("ab\q")", 4, "invalid escape sequence");
      expect_error(R"("ab\u12G4")", 7, "invalid unicode escape");
    }};

// @test parser.empty.input_empty
[[maybe_unused]] static const registrar test_parser_empty_input_empty{
    "parser.empty.input_empty", [] {
      expect_error("", 0, "unexpected end of input");
    }};

// @test parser.empty.input_space
[[maybe_unused]] static const registrar test_parser_empty_input_space{
    "parser.empty.input_space", [] {
      expect_error(" ", 1, "unexpected end of input");
    }};

// @test parser.empty.input_all_whitespace
[[maybe_unused]] static const registrar test_parser_empty_input_all_whitespace{
    "parser.empty.input_all_whitespace", [] {
      expect_error("\t\r\n ", 4, "unexpected end of input");
    }};

// @test parser.empty.input_comment_slash
[[maybe_unused]] static const registrar test_parser_empty_input_comment_slash{
    "parser.empty.input_comment_slash", [] {
      expect_error("// comment", 0, "expected value");
    }};

// @test parser.empty.input_comment_slash_star
[[maybe_unused]] static const registrar test_parser_empty_input_comment_slash_star{
    "parser.empty.input_comment_slash_star", [] {
      expect_error("/* comment */", 0, "expected value");
    }};

// @test parser.empty.input_single_quote
[[maybe_unused]] static const registrar test_parser_empty_input_single_quote{
    "parser.empty.input_single_quote", [] {
      expect_error("'a'", 0, "expected value");
    }};

// @test parser.empty.input_unquoted_ident
[[maybe_unused]] static const registrar test_parser_empty_input_unquoted_ident{
    "parser.empty.input_unquoted_ident", [] {
      expect_error("undefined", 0, "expected value");
      expect_error("None", 0, "expected value");
    }};

// @test parser.empty.input_invalid_utf8_at_root
[[maybe_unused]] static const registrar test_parser_empty_input_invalid_utf8_at_root{
    "parser.empty.input_invalid_utf8_at_root", [] {
      const std::string input = bytes({0x80});
      expect_error(input, 0, "expected value");
    }};

// @test parser.whitespace.between_all_tokens
[[maybe_unused]] static const registrar test_parser_whitespace_between_all_tokens{
    "parser.whitespace.between_all_tokens", [] {
      const document doc = parse_ok(
          " \t\n\r { \t\n\r \"a\" \t\n\r : \t\n\r [ \t\n\r 1 \t\n\r , \t\n\r 2 "
          "\t\n\r ] \t\n\r } \t\n\r ");
      check_eq(doc.root()["a"][1].as_int64(), std::int64_t{2});
    }};

// @test parser.whitespace.compact_document
[[maybe_unused]] static const registrar test_parser_whitespace_compact_document{
    "parser.whitespace.compact_document", [] {
      const document doc = parse_ok(R"({"a":[1,2,{"b":true}],"c":null})");
      check_eq(doc.root()["a"][2]["b"].as_bool(), true);
      check(doc.root()["c"].is_null(), "null member");
    }};

// @test parser.depth.arrays_512_valid
[[maybe_unused]] static const registrar test_parser_depth_arrays_512_valid{
    "parser.depth.arrays_512_valid", [] {
      const std::string input =
          std::string(512, '[') + "0" + std::string(512, ']');
      const document doc = parse_ok(input);
      value current = doc.root();
      for (int level = 0; level < 512; ++level) {
        check(current.is_array(), "each level is an array");
        check_eq(current.size(), std::size_t{1});
        current = current[0];
      }
      check(current.is_int64(), "innermost value is integer");
      check_eq(current.as_int64(), std::int64_t{0});
    }};

// @test parser.depth.objects_512_valid
[[maybe_unused]] static const registrar test_parser_depth_objects_512_valid{
    "parser.depth.objects_512_valid", [] {
      std::string input;
      for (int level = 0; level < 512; ++level) {
        input += "{\"a\":";
      }
      input += "0";
      input += std::string(512, '}');
      const document doc = parse_ok(input);
      value current = doc.root();
      for (int level = 0; level < 512; ++level) {
        check(current.is_object(), "each level is an object");
        current = current["a"];
      }
      check_eq(current.as_int64(), std::int64_t{0});
    }};

// @test parser.depth.mixed_512_valid
[[maybe_unused]] static const registrar test_parser_depth_mixed_512_valid{
    "parser.depth.mixed_512_valid", [] {
      std::string input(256, '[');
      for (int level = 0; level < 256; ++level) {
        input += "{\"a\":";
      }
      input += "7";
      input += std::string(256, '}');
      input += std::string(256, ']');
      const document doc = parse_ok(input);
      value current = doc.root();
      for (int level = 0; level < 256; ++level) {
        current = current[0];
      }
      for (int level = 0; level < 256; ++level) {
        current = current["a"];
      }
      check_eq(current.as_int64(), std::int64_t{7});
    }};

// @test parser.depth.arrays_513_fails
[[maybe_unused]] static const registrar test_parser_depth_arrays_513_fails{
    "parser.depth.arrays_513_fails", [] {
      const std::string input =
          std::string(513, '[') + "0" + std::string(513, ']');
      expect_error(input, 512, "maximum nesting depth exceeded");
    }};

// @test parser.depth.objects_513_fails
[[maybe_unused]] static const registrar test_parser_depth_objects_513_fails{
    "parser.depth.objects_513_fails", [] {
      std::string input;
      for (int level = 0; level < 513; ++level) {
        input += "{\"a\":";
      }
      input += "0";
      input += std::string(513, '}');
      expect_error(input, 2560, "maximum nesting depth exceeded");
    }};

// @test parser.depth.mixed_513_fails
[[maybe_unused]] static const registrar test_parser_depth_mixed_513_fails{
    "parser.depth.mixed_513_fails", [] {
      std::string input(256, '[');
      for (int level = 0; level < 257; ++level) {
        input += "{\"a\":";
      }
      input += "0";
      input += std::string(257, '}');
      input += std::string(256, ']');
      expect_error(input, 1536, "maximum nesting depth exceeded");
    }};

// @test parser.depth.arrays_513_with_leading_space
[[maybe_unused]] static const registrar test_parser_depth_arrays_513_with_leading_space{
    "parser.depth.arrays_513_with_leading_space", [] {
      const std::string input =
          "   " + std::string(513, '[') + "0" + std::string(513, ']');
      expect_error(input, 515, "maximum nesting depth exceeded");
    }};

// @test parser.depth.arrays_512_missing_close
[[maybe_unused]] static const registrar test_parser_depth_arrays_512_missing_close{
    "parser.depth.arrays_512_missing_close", [] {
      const std::string input =
          std::string(512, '[') + "0" + std::string(511, ']');
      expect_error(input, input.size(), "expected ',' or ']'");
    }};

// @test parser.depth.error_offset_with_whitespace
[[maybe_unused]] static const registrar test_parser_depth_error_offset_with_whitespace{
    "parser.depth.error_offset_with_whitespace", [] {
      std::string input;
      for (int level = 0; level < 512; ++level) {
        input += "[ ";
      }
      input += '[';
      input += "0";
      for (int level = 0; level < 513; ++level) {
        input += ']';
      }
      expect_error(input, 1024, "maximum nesting depth exceeded");
    }};

// @test parser.depth.fast_failure_leading_containers
[[maybe_unused]] static const registrar test_parser_depth_fast_failure_leading_containers{
    "parser.depth.fast_failure_leading_containers", [] {
      struct depth_case {
        std::string_view input;
        std::size_t max_depth;
        std::size_t offset;
      };
      const depth_case depth_cases[] = {
          {"{{", 1, 1},
          {"{[]}", 1, 1},
          {"{{\"a\":1}}", 1, 1},
          {"[[]", 1, 1},
          {"[[", 1, 1},
          {"  {{", 1, 3},
          {"{\n{", 1, 2},
          {"{[{\"a\":1}", 1, 1},
          {"{{{\"a\":1}}}", 2, 2},
          {"[[[1]]", 2, 2},
          {"  [\n[[", 2, 5},
          {"{[{\"a\":1}}", 2, 2},
      };
      const reflect::engine::format::duplicate_keys fast_policies[] = {
          reflect::engine::format::duplicate_keys::last_wins,
          reflect::engine::format::duplicate_keys::first_wins};
      for (const depth_case& item : depth_cases) {
        reflect::engine::format::parse_options full_options;
        full_options.max_depth = item.max_depth;
        full_options.duplicates =
            reflect::engine::format::duplicate_keys::reject;
        auto full = reflect::json::parse(item.input, full_options);
        check(!full.has_value(), "depth case rejects");
        if (full) {
          continue;
        }
        const auto& expected = full.error();
        check_eq(expected.code, reflect::engine::error_code::max_depth);
        check_eq(expected.offset, item.offset);
        check_eq(std::string_view{expected.message},
                 std::string_view{"maximum nesting depth exceeded"});
        for (const auto policy : fast_policies) {
          reflect::engine::format::parse_options options = full_options;
          options.duplicates = policy;
          auto fast = reflect::json::parse(item.input, options);
          check(!fast.has_value(), "fast path rejects depth case");
          if (!fast) {
            check_eq(fast.error().code, expected.code);
            check_eq(fast.error().offset, expected.offset);
            check_eq(fast.error().message, expected.message);
            check_eq(fast.error().line, expected.line);
            check_eq(fast.error().column, expected.column);
          }
        }
      }

      const std::string_view malformed[] = {
          "{}]", "{,}", "{\"a\":}", "{\"a\":1,}", "[1 2]",
          "{\"a\" 1}", "{[]}", "[{\"a\":}]", "{\"a\":[1,]}",
          "[[1,]]"};
      for (const std::string_view input : malformed) {
        for (const std::size_t max_depth : {std::size_t{1},
                                            std::size_t{2},
                                            std::size_t{3}}) {
          reflect::engine::format::parse_options full_options;
          full_options.max_depth = max_depth;
          full_options.duplicates =
              reflect::engine::format::duplicate_keys::reject;
          auto full = reflect::json::parse(input, full_options);
          check(!full.has_value(), "malformed input rejects");
          if (full) {
            continue;
          }
          const auto& expected = full.error();
          for (const auto policy : fast_policies) {
            reflect::engine::format::parse_options options = full_options;
            options.duplicates = policy;
            auto fast = reflect::json::parse(input, options);
            check(!fast.has_value(), "fast path rejects malformed input");
            if (fast) {
              continue;
            }
            check_eq(fast.error().code, expected.code);
            check_eq(fast.error().offset, expected.offset);
            check_eq(fast.error().message, expected.message);
            check_eq(fast.error().line, expected.line);
            check_eq(fast.error().column, expected.column);
          }
        }
      }
    }};

// @test parser.structure.complex_document
[[maybe_unused]] static const registrar test_parser_structure_complex_document{
    "parser.structure.complex_document", [] {
      const document doc = parse_ok(R"({
        "name": "reflect",
        "version": 1,
        "active": true,
        "score": 98.5,
        "tags": ["c++", "modules", "json"],
        "meta": {
          "nested": [1, 2, {"deep": null}],
          "empty_array": [],
          "empty_object": {}
        }
      })");
      const value root = doc.root();
      check_eq(root.size(), std::size_t{6});
      check_eq(root["name"].as_string(), std::string_view{"reflect"});
      check_eq(root["version"].as_int64(), std::int64_t{1});
      check_eq(root["active"].as_bool(), true);
      check_eq(root["score"].as_double(), 98.5);
      check_eq(root["tags"].size(), std::size_t{3});
      check_eq(root["tags"][1].as_string(), std::string_view{"modules"});
      check_eq(root["meta"]["nested"][2]["deep"].is_null(), true);
      check(root["meta"]["empty_array"].empty(), "empty nested array");
      check(root["meta"]["empty_object"].empty(), "empty nested object");
    }};

// @test parser.structure.array_of_objects_node_count
[[maybe_unused]] static const registrar test_parser_structure_array_of_objects_node_count{
    "parser.structure.array_of_objects_node_count", [] {
      const document doc = parse_ok(R"([{"a":1},{"a":2}])");
      check_eq(doc.node_count(), std::size_t{6});
      check_eq(doc.root().size(), std::size_t{2});
    }};

// @test parser.structure.object_with_nested_arrays
[[maybe_unused]] static const registrar test_parser_structure_object_with_nested_arrays{
    "parser.structure.object_with_nested_arrays", [] {
      const document doc = parse_ok(R"({"matrix":[[1,2],[3,4]],"empty":[[]]})");
      check_eq(doc.root()["matrix"][1][0].as_int64(), std::int64_t{3});
      check(doc.root()["empty"][0].is_array(), "nested empty array");
      check(doc.root()["empty"][0].empty(), "inner empty");
    }};

// @test parser.structure.repeated_lookup_after_parse
[[maybe_unused]] static const registrar test_parser_structure_repeated_lookup_after_parse{
    "parser.structure.repeated_lookup_after_parse", [] {
      const document doc = parse_ok(R"({"key":"value","num":123})");
      for (int iteration = 0; iteration < 20; ++iteration) {
        check_eq(doc.root()["key"].as_string(), std::string_view{"value"});
        check_eq(doc.root()["num"].as_int64(), std::int64_t{123});
        check(doc.root().contains("key"), "key present");
        check_eq(doc.root().key_at(1), std::string_view{"num"});
      }
    }};

// @test parser.misc.document_move_after_parse
[[maybe_unused]] static const registrar test_parser_misc_document_move_after_parse{
    "parser.misc.document_move_after_parse", [] {
      document doc = parse_ok(R"({"a":1})");
      document moved{std::move(doc)};
      check_eq(moved.root()["a"].as_int64(), std::int64_t{1});
    }};

// @test parser.misc.parse_independent_documents
[[maybe_unused]] static const registrar test_parser_misc_parse_independent_documents{
    "parser.misc.parse_independent_documents", [] {
      const document first = parse_ok(R"({"a":1})");
      const document second = parse_ok(R"({"a":2})");
      check_eq(first.root()["a"].as_int64(), std::int64_t{1});
      check_eq(second.root()["a"].as_int64(), std::int64_t{2});
    }};

// @test parser.misc.escaped_slash_string
[[maybe_unused]] static const registrar test_parser_misc_escaped_slash_string{
    "parser.misc.escaped_slash_string", [] {
      const document doc = parse_ok(R"("a\/b")");
      check_eq(doc.root().as_string(), std::string_view{"a/b"});
    }};

// @test parser.misc.escaped_object_key_lookup
[[maybe_unused]] static const registrar test_parser_misc_escaped_object_key_lookup{
    "parser.misc.escaped_object_key_lookup", [] {
      const document doc = parse_ok(R"({"a\nb":1})");
      check_eq(doc.root()["a\nb"].as_int64(), std::int64_t{1});
    }};

// @test parser.misc.number_array_mixed
[[maybe_unused]] static const registrar test_parser_misc_number_array_mixed{
    "parser.misc.number_array_mixed", [] {
      const document doc = parse_ok("[0,-1,2.5,3e2,-4.5e-1]");
      check_eq(doc.root().size(), std::size_t{5});
      check(doc.root()[0].is_int64(), "first is int");
      check_eq(doc.root()[0].as_int64(), std::int64_t{0});
      check_eq(doc.root()[1].as_int64(), std::int64_t{-1});
      check_eq(doc.root()[2].as_double(), 2.5);
      check_eq(doc.root()[3].as_double(), 300.0);
      check_eq(doc.root()[4].as_double(), -0.45);
    }};

// @test parser.misc.nested_empty_containers
[[maybe_unused]] static const registrar test_parser_misc_nested_empty_containers{
    "parser.misc.nested_empty_containers", [] {
      const document doc = parse_ok(R"({"a":[[]],"b":[{},{}],"c":{"d":{}}})");
      check(doc.root()["a"][0].empty(), "nested empty array");
      check(doc.root()["b"][0].empty(), "first empty object");
      check(doc.root()["b"][1].empty(), "second empty object");
      check(doc.root()["c"]["d"].empty(), "double nested empty object");
    }};

// @test parser.misc.malformed_returns_value_not_throw
[[maybe_unused]] static const registrar test_parser_misc_malformed_returns_value_not_throw{
    "parser.misc.malformed_returns_value_not_throw", [] {
      bool returned = false;
      try {
        const auto result = reflect::json::parse(R"({"broken": [1, 2})");
        returned = true;
        check(!result.has_value(), "malformed input returns error");
        check_eq(result.error().offset, std::size_t{16});
        check_eq(std::string_view{result.error().message},
                 std::string_view{"expected ',' or ']'"});
      } catch (...) {
        fail("parse threw an exception on malformed input");
      }
      check(returned, "parse returned normally");
    }};

// @test parser.misc.json_parse_non_template_wrapper
[[maybe_unused]] static const registrar test_parser_misc_json_parse_non_template_wrapper{
    "parser.misc.json_parse_non_template_wrapper", [] {
      const auto result = reflect::json::parse("123");
      check(result.has_value(), "non-template parse wrapper succeeds");
      check_eq(result->root().as_int64(), std::int64_t{123});
    }};

// @test parser.misc.kind_matches_value
[[maybe_unused]] static const registrar test_parser_misc_kind_matches_value{
    "parser.misc.kind_matches_value", [] {
      check(parse_ok("null").root().is_null(), "null kind");
      check(parse_ok("true").root().is_bool(), "bool kind");
      check(parse_ok("1").root().is_int64(), "int kind");
      check(parse_ok("1.5").root().is_double(), "double kind");
      check(parse_ok(R"("s")").root().is_string(), "string kind");
      check(parse_ok("[]").root().is_array(), "array kind");
      check(parse_ok("{}").root().is_object(), "object kind");
    }};

// @test parser.c3.long_plain_string_boundaries
[[maybe_unused]] static const registrar test_parser_c3_long_plain_string_boundaries{
    "parser.c3.long_plain_string_boundaries", [] {
      for (const std::size_t length : {31U, 32U, 63U, 64U, 65U, 127U, 128U,
                                       129U, 300U}) {
        std::string input;
        input.reserve(length + 2);
        input.push_back('"');
        input.append(length, 'x');
        input.push_back('"');
        const document doc = parse_ok(input);
        check(doc.root().is_string(), "long plain string type");
        check_eq(doc.root().as_string().size(), length);
        check_eq(doc.root().as_string().front(), 'x');
        check_eq(doc.root().as_string().back(), 'x');
      }
    }};

// @test parser.c3.string_escapes_and_utf8_large
[[maybe_unused]] static const registrar test_parser_c3_string_escapes_and_utf8_large{
    "parser.c3.string_escapes_and_utf8_large", [] {
      std::string input = "\"";
      for (int i = 0; i < 40; ++i) {
        input += "abc\\n\\t\\\"\\\\";
      }
      input += "caf\xC3\xA9-\xE2\x82\xAC-\xF0\x9F\x98\x80";
      input += "\"";
      const document doc = parse_ok(input);
      check_eq(doc.root().as_string().size(),
               std::size_t{40 * 7 + 14});
      const auto out = reflect::json::stringify(doc);
      auto roundtrip = reflect::json::parse(out);
      check(roundtrip.has_value(), "escaped utf8 roundtrip parses");
      if (roundtrip) {
        check_eq(roundtrip->root().as_string(), doc.root().as_string());
      }
    }};

// @test parser.c3.number_fast_path_edges
[[maybe_unused]] static const registrar test_parser_c3_number_fast_path_edges{
    "parser.c3.number_fast_path_edges", [] {
      const document min_doc = parse_ok("-9223372036854775808");
      check(min_doc.root().is_int64(), "int64 min is integer");
      check_eq(min_doc.root().as_int64(),
               std::numeric_limits<std::int64_t>::min());
      const document max_doc = parse_ok("9223372036854775807");
      check_eq(max_doc.root().as_int64(),
               std::numeric_limits<std::int64_t>::max());
      const document zero_doc = parse_ok("-0");
      check(zero_doc.root().is_int64(), "negative zero is integer zero");
      check_eq(zero_doc.root().as_int64(), std::int64_t{0});
      const document overflow = parse_ok("9223372036854775808");
      check(overflow.root().is_double(), "positive int64 overflow is double");
      const document underflow = parse_ok("-9223372036854775809");
      check(underflow.root().is_double(), "negative int64 overflow is double");
      const document fraction = parse_ok("0.125");
      check_eq(fraction.root().as_double(), 0.125);
      const document exponent = parse_ok("1.5e3");
      check_eq(exponent.root().as_double(), 1500.0);
      const auto bad_zero = reflect::json::parse("01");
      check(!bad_zero.has_value(), "leading zero rejected");
      check_eq(bad_zero.error().offset, std::size_t{1});
      const auto huge = reflect::json::parse("1e400");
      check(!huge.has_value(), "overflowing double rejected");
      check_eq(std::string_view{huge.error().message},
               std::string_view{"number out of range"});
    }};

// @test parser.c3.large_arrays_and_objects_scratch
[[maybe_unused]] static const registrar test_parser_c3_large_arrays_and_objects_scratch{
    "parser.c3.large_arrays_and_objects_scratch", [] {
      std::string input = "[";
      for (int i = 0; i < 600; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += "[";
        for (int j = 0; j < 3; ++j) {
          if (j != 0) {
            input.push_back(',');
          }
          input += std::to_string(i * 10 + j);
        }
        input += "]";
      }
      input += "]";
      const document array_doc = parse_ok(input);
      check_eq(array_doc.root().size(), std::size_t{600});
      check_eq(array_doc.root()[499][2].as_int64(), std::int64_t{4992});

      std::string object = "{";
      for (int i = 0; i < 200; ++i) {
        if (i != 0) {
          object.push_back(',');
        }
        object += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
      }
      object.push_back('}');
      const document object_doc = parse_ok(object);
      check_eq(object_doc.root().size(), std::size_t{200});
      check_eq(object_doc.root()["k199"].as_int64(), std::int64_t{199});
    }};

// @test parser.c3.long_whitespace_runs
[[maybe_unused]] static const registrar test_parser_c3_long_whitespace_runs{
    "parser.c3.long_whitespace_runs", [] {
      std::string input;
      input.append(30, ' ');
      input += "[";
      input.append(64, '\n');
      input += "1";
      input.append(70, '\t');
      input += ",";
      input.append(130, '\r');
      input += "2";
      input.append(20, ' ');
      input += "]";
      input.append(90, '\n');
      const document doc = parse_ok(input);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[1].as_int64(), std::int64_t{2});
    }};

// @test parser.c3.duplicate_keys_escaped_and_positions
[[maybe_unused]] static const registrar test_parser_c3_duplicate_keys_escaped_and_positions{
    "parser.c3.duplicate_keys_escaped_and_positions", [] {
      const document doc =
          parse_ok(R"({"a":1,"b":2,"a":3,"x\u0061":4,"\u0061":5})");
      check_eq(doc.root().size(), std::size_t{3});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root().key_at(2), std::string_view{"xa"});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{5});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});
      check_eq(doc.root()["xa"].as_int64(), std::int64_t{4});
    }};

// @test parser.c3.error_offsets_fast_path
[[maybe_unused]] static const registrar test_parser_c3_error_offsets_fast_path{
    "parser.c3.error_offsets_fast_path", [] {
      const auto trailing = reflect::json::parse("1 2");
      check(!trailing.has_value(), "trailing data rejected");
      check_eq(trailing.error().offset, std::size_t{2});
      const auto word = reflect::json::parse("1x");
      check(!word.has_value(), "number followed by letter rejected");
      check_eq(word.error().offset, std::size_t{1});
      const auto minus = reflect::json::parse("-");
      check(!minus.has_value(), "lone minus rejected");
      check_eq(std::string_view{minus.error().message},
               std::string_view{"invalid number"});
      const auto broken = reflect::json::parse("[1,2,]");
      check(!broken.has_value(), "trailing array comma rejected");
      check_eq(broken.error().offset, std::size_t{5});
    }};

// @test parser.c3.integer_corpus
[[maybe_unused]] static const registrar test_parser_c3_integer_corpus{
    "parser.c3.integer_corpus", [] {
      const std::pair<std::string_view, std::int64_t> cases[] = {
          {"0", 0},
          {"-0", 0},
          {"1", 1},
          {"-1", -1},
          {"2147483647", 2147483647},
          {"-2147483648", -2147483648},
          {"9007199254740993", 9007199254740993LL},
          {"1000000000000000000", 1000000000000000000LL},
          {"123456789012345678", 123456789012345678LL},
      };
      for (const auto& [text, expected] : cases) {
        const document doc = parse_ok(text);
        check(doc.root().is_int64(), "integer corpus stays integer");
        check_eq(doc.root().as_int64(), expected);
      }
    }};

// @test parser.c3.unicode_escape_corpus
[[maybe_unused]] static const registrar test_parser_c3_unicode_escape_corpus{
    "parser.c3.unicode_escape_corpus", [] {
      const document zero = parse_ok(R"("\u0000ab")");
      check_eq(zero.root().as_string().size(), std::size_t{3});
      check_eq(zero.root().as_string().front(), '\0');
      const document smile = parse_ok(R"("\uD83D\uDE00")");
      check_eq(smile.root().as_string(), std::string_view{"\xF0\x9F\x98\x80"});
      const document slash = parse_ok(R"("\/\b\f\n\r\t")");
      check_eq(slash.root().as_string(), std::string_view{"/\b\f\n\r\t"});
      const auto high = reflect::json::parse(R"("\uD83Dx")");
      check(!high.has_value(), "unpaired high surrogate rejected");
      const auto low = reflect::json::parse(R"("\uDE00")");
      check(!low.has_value(), "unpaired low surrogate rejected");
    }};

// @test parser.c3.whitespace_and_separator_errors
[[maybe_unused]] static const registrar test_parser_c3_whitespace_and_separator_errors{
    "parser.c3.whitespace_and_separator_errors", [] {
      const auto missing_colon = reflect::json::parse(R"({"a" 1})");
      check(!missing_colon.has_value(), "missing colon rejected");
      check_eq(missing_colon.error().offset, std::size_t{5});
      const auto missing_key = reflect::json::parse("{1:2}");
      check(!missing_key.has_value(), "integer key rejected");
      check_eq(missing_key.error().offset, std::size_t{1});
      const auto array_sep = reflect::json::parse("[1 2]");
      check(!array_sep.has_value(), "missing array comma rejected");
      check_eq(array_sep.error().offset, std::size_t{3});
      const document spaced = parse_ok(" { \"a\" : [ 1 , 2 ] } ");
      check_eq(spaced.root()["a"].size(), std::size_t{2});
    }};

// @test parser.c3.nested_depth_accepts_limit
[[maybe_unused]] static const registrar test_parser_c3_nested_depth_accepts_limit{
    "parser.c3.nested_depth_accepts_limit", [] {
      std::string input;
      input.reserve(1100);
      for (int i = 0; i < 512; ++i) {
        input.push_back('[');
      }
      input.push_back('1');
      for (int i = 0; i < 512; ++i) {
        input.push_back(']');
      }
      const document doc = parse_ok(input);
      value current = doc.root();
      for (int i = 0; i < 512; ++i) {
        check(current.is_array(), "nested levels are arrays");
        current = current[0];
      }
      check_eq(current.as_int64(), std::int64_t{1});
      input.insert(input.begin(), '[');
      const auto too_deep = reflect::json::parse(input);
      check(!too_deep.has_value(), "depth above limit rejected");
      check_eq(std::string_view{too_deep.error().message},
               std::string_view{"maximum nesting depth exceeded"});
    }};

// @test parser.lazy_numbers.differential_edges
[[maybe_unused]] static const registrar test_parser_lazy_numbers_differential_edges{
    "parser.lazy_numbers.differential_edges", [] {
      const char* const tokens[] = {
          "0.0", "-0.0", "0.1", "-0.1", "1.5", "-2.5E+7", "1e2", "1e-2",
          "1e308", "1e-308", "1.7976931348623157e308",
          "2.2250738585072014e-308", "2.2250738585072011e-308",
          "2.5e-324", "4.9406564584124654e-324", "1e-323", "1.2e-320",
          "0.000000000000000000000000000000000000000000000000001",
          "123456789012345678901234567890.123456789",
          "1.00000000000000011102230246251565404236316680908203125",
          "0.1e1", "0.01e2", "123.456e-2", "-0.0e-999", "0e999", "-0e999",
          "-0.0e999999999999999999999", "0e-999999999999999999999",
          "-0.000e-999999999999999999999", "-0e+0",
          "9007199254740992.0", "9007199254740993.0",
          "1.2345678901234567e-100", "1e300", "9.999999999999999e300",
          "0.000001", "-5e-324", "9223372036854775808",
          "-9223372036854775809", "123456789012345678901234567890"};
      for (const char* token : tokens) {
        const std::string_view text{token};
        double expected = 0.0;
        const auto [ptr, ec] =
            std::from_chars(text.data(), text.data() + text.size(), expected,
                            std::chars_format::general);
        check(ec == std::errc{} && ptr == text.data() + text.size() &&
                  std::isfinite(expected),
              "edge token must be convertible by from_chars: " +
                  std::string{token});
        const document doc = parse_ok(text);
        check(doc.root().is_double(), "lazy token classified as floating");
        const double actual = doc.root().as_double();
        check_eq(std::bit_cast<std::uint64_t>(actual),
                 std::bit_cast<std::uint64_t>(expected));
        check_eq(std::bit_cast<std::uint64_t>(doc.root().as_double()),
                 std::bit_cast<std::uint64_t>(actual));
        check_eq(doc.root().as_int64(), std::int64_t{0});
        check_eq(doc.root().size(), std::size_t{0});
      }
    }};

// @test parser.lazy_numbers.differential_random
[[maybe_unused]] static const registrar test_parser_lazy_numbers_differential_random{
    "parser.lazy_numbers.differential_random", [] {
      std::uint64_t state = 0x123456789ABCDEF0ULL;
      auto next = [&state]() noexcept {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state;
      };
      for (int iteration = 0; iteration < 300; ++iteration) {
        std::string token;
        const std::uint64_t seed = next();
        if ((seed & 1U) != 0U) {
          token.push_back('-');
        }
        const std::size_t int_digits = 1U + static_cast<std::size_t>((seed >> 1U) % 12U);
        const unsigned first = 1U + static_cast<unsigned>((seed >> 8U) % 9U);
        token.push_back(static_cast<char>('0' + first));
        for (std::size_t i = 1; i < int_digits; ++i) {
          token.push_back(
              static_cast<char>('0' + static_cast<unsigned>(next() % 10U)));
        }
        if (((seed >> 16U) & 3U) != 0U) {
          token.push_back('.');
          const std::size_t frac_digits =
              1U + static_cast<std::size_t>((seed >> 18U) % 15U);
          for (std::size_t i = 0; i < frac_digits; ++i) {
            token.push_back(
                static_cast<char>('0' + static_cast<unsigned>(next() % 10U)));
          }
        }
        if (((seed >> 24U) & 1U) != 0U) {
          token.push_back(((seed >> 25U) & 1U) != 0U ? 'E' : 'e');
          if (((seed >> 26U) & 1U) != 0U) {
            token.push_back(((seed >> 27U) & 1U) != 0U ? '+' : '-');
          }
          const long long exp_value =
              static_cast<long long>((seed >> 28U) % 700U) - 350;
          token += std::to_string(exp_value < 0 ? -exp_value : exp_value);
        }
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            token.data(), token.data() + token.size(), expected,
            std::chars_format::general);
        const bool convertible =
            ec == std::errc{} && ptr == token.data() + token.size() &&
            std::isfinite(expected);
        auto parsed = reflect::json::parse(token);
        if (!convertible) {
          check(!parsed.has_value(), "range error parity");
          check_eq(parsed.error().offset, std::size_t{0});
          check_eq(std::string_view{parsed.error().message},
                   std::string_view{"number out of range"});
          continue;
        }
        check(parsed.has_value(), "accepted token parses");
        const double actual = parsed->root().as_double();
        check_eq(std::bit_cast<std::uint64_t>(actual),
                 std::bit_cast<std::uint64_t>(expected));
      }
    }};

// @test parser.lazy_numbers.underflow_boundary_errors
[[maybe_unused]] static const registrar test_parser_lazy_numbers_underflow_boundary_errors{
    "parser.lazy_numbers.underflow_boundary_errors", [] {
      expect_error("1e-324", 0, "number out of range");
      expect_error("2.47e-324", 0, "number out of range");
      expect_error("0.000000000000000000000000000000000000000000000000001e-300",
                   0, "number out of range");
      expect_error("1.7976931348623159e308", 0, "number out of range");
      expect_error("-1.7976931348623159e308", 0, "number out of range");
      const document lazy = parse_ok("-2.48e-324");
      check(lazy.root().is_double(), "smallest boundary accepted as double");
      const double value = lazy.root().as_double();
      check(value < 0.0 && value > -1e-323, "negative subnormal decoded");
      const document signed_zero = parse_ok("-0.0");
      check(std::signbit(signed_zero.root().as_double()),
            "lazy negative zero sign preserved");
    }};


// @test parser.c2.simd_fast_path_block_boundaries
[[maybe_unused]] static const registrar test_parser_c2_simd_fast_path_block_boundaries{
    "parser.c2.simd_fast_path_block_boundaries", [] {
      const std::string long_plain(150, 'a');
      std::string long_utf8{"caf\xC3\xA9-"};
      for (int i = 0; i < 20; ++i) {
        long_utf8 += "\xE2\x82\xAC";
      }
      std::string long_escaped = long_plain;
      long_escaped += "\\n";
      long_escaped += long_plain;
      long_escaped += "\\u00e9";
      std::string expected_escaped = long_plain;
      expected_escaped.push_back('\n');
      expected_escaped += long_plain;
      expected_escaped += "\xC3\xA9";

      std::string input = "{\n  \"plain\" : \"";
      input += long_plain;
      input += "\",\n  \"utf8\"\t:\t\"";
      input += long_utf8;
      input += "\",\n  \"escaped\" : \"";
      input += long_escaped;
      input += "\",\n  \"longint\" : 123456789012345678,\n  \"flags\" : ";
      input += "[true, false, null, -9223372036854775808]\n}";
      const document doc = parse_ok(input);
      check_eq(doc.root()["plain"].as_string(), std::string_view{long_plain});
      check_eq(doc.root()["utf8"].as_string(), std::string_view{long_utf8});
      check_eq(doc.root()["escaped"].as_string(),
               std::string_view{expected_escaped});
      check_eq(doc.root()["longint"].as_int64(), std::int64_t{123456789012345678LL});
      check_eq(doc.root()["flags"][std::size_t{0}].as_bool(), true);
      check_eq(doc.root()["flags"][std::size_t{1}].as_bool(), false);
      check(doc.root()["flags"][std::size_t{2}].is_null(), "null element");
      check_eq(doc.root()["flags"][std::size_t{3}].as_int64(),
               std::numeric_limits<std::int64_t>::min());

      std::string spaces(80, ' ');
      spaces += "\n\t";
      std::string spaced = spaces + "42" + spaces;
      const document ws = parse_ok(spaced);
      check_eq(ws.root().as_int64(), std::int64_t{42});
      std::string key_spaces(70, ' ');
      std::string spaced_object =
          "{" + key_spaces + "\"key\"" + key_spaces + ":" + key_spaces + "\"v\"" +
          key_spaces + "}";
      const document so = parse_ok(spaced_object);
      check_eq(so.root()["key"].as_string(), std::string_view{"v"});

      reflect::engine::format::parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string invalid_utf8 = bytes({'"'}) + std::string(70, 'a') +
                                      bytes({0xC3, 0x28, '"'});
      auto strict = reflect::json::parse(invalid_utf8);
      check(!strict.has_value(), "strict rejects invalid UTF-8");
      check_eq(strict.error().offset, std::size_t{72});
      check_eq(std::string_view{strict.error().message},
               std::string_view{"invalid UTF-8"});
      auto loose = reflect::json::parse(invalid_utf8, lenient);
      check(loose.has_value(), "lenient accepts raw invalid bytes");
      if (loose) {
        check_eq(loose->root().as_string().size(), std::size_t{72});
      }
    }};

// @test parser.c2.word_lane_order
[[maybe_unused]] static const registrar test_parser_c2_word_lane_order{
    "parser.c2.word_lane_order", [] {
      // Every byte lane in an 8-byte SWAR word must report its own position
      // as the first special byte on every host byte order.
      for (std::size_t position = 0; position < 80; ++position) {
        std::string control = "\"";
        control.append(position, 'a');
        control.push_back('\x01');
        control += "rest\"";
        expect_error(control, position + 1, "control character in string");

        std::string invalid_utf8 = "\"";
        invalid_utf8.append(position, 'a');
        invalid_utf8 += bytes({0xC3, 0x28});
        invalid_utf8 += "\"";
        expect_error(invalid_utf8, position + 2, "invalid UTF-8");

        std::string escaped = "\"";
        escaped.append(position, 'a');
        escaped += "\\n";
        escaped.append(3, 'b');
        escaped += "\"";
        std::string expected(position, 'a');
        expected.push_back('\n');
        expected.append(3, 'b');
        const document doc = parse_ok(escaped);
        check_eq(doc.root().as_string(), std::string_view{expected});
      }
      for (std::size_t position = 0; position < 16; ++position) {
        std::string key = "{\"";
        key.append(position, 'k');
        key.push_back('\x01');
        key += "\":1}";
        expect_error(key, position + 2, "control character in string");
      }
      // Integer chunks are loaded and packed in little-endian lane order.
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      const std::pair<const char*, std::int64_t> integers[] = {
          {"12345678", 12345678LL},
          {"87654321", 87654321LL},
          {"10203040", 10203040LL},
          {"90000009", 90000009LL},
          {"1234567890123456", 1234567890123456LL},
          {"9000000000000009", 9000000000000009LL}};
      for (const auto& [text, expected_value] : integers) {
        const auto slow = reflect::json::parse(text, slow_options);
        check(slow.has_value(), "full parser accepts integer chunk");
        if (slow) {
          check_eq(slow->root().as_int64(), expected_value);
        }
        const document fast = parse_ok(text);
        check_eq(fast.root().as_int64(), expected_value);
      }
    }};

// @test parser.c2.simd_error_parity_and_options
[[maybe_unused]] static const registrar test_parser_c2_simd_error_parity_and_options{
    "parser.c2.simd_error_parity_and_options", [] {
      const std::string unterminated =
          bytes({'"'}) + std::string(150, 'a');
      expect_error(unterminated, unterminated.size(), "unterminated string");
      const std::string control =
          bytes({'"'}) + std::string(70, 'a') + bytes({'\n', '"'});
      expect_error(control, std::size_t{71}, "control character in string");
      const std::string bad_escape =
          bytes({'"'}) + std::string(70, 'a') + bytes({'\\', 'q', '"'});
      expect_error(bad_escape, std::size_t{72}, "invalid escape sequence");
      const std::string leading_zero =
          "[" + std::string(70, ' ') + "01]";
      expect_error(leading_zero, std::size_t{72}, "leading zero in number");
      const std::string missing_colon =
          "{\"" + std::string(70, 'k') + "\"" + std::string(70, ' ') + "1}";
      expect_error(missing_colon, std::size_t{143},
                   "expected ':' after object key");
      expect_error("[1,2,]" + std::string(70, ' '), std::size_t{5},
                   "expected value");

      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      const std::string dup = "{\"" + std::string(80, 'k') + "\":1,\"" +
                              std::string(80, 'k') + "\":2}";
      auto rejected = reflect::json::parse(dup, reject);
      check(!rejected.has_value(), "duplicate reject option errors");
      if (!rejected) {
        check_eq(rejected.error().code, reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{rejected.error().message},
                 std::string_view{"duplicate object key"});
      }
      reflect::engine::format::parse_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      auto first_win = reflect::json::parse(dup, first);
      check(first_win.has_value(), "first_wins parses duplicate");
      if (first_win) {
        check_eq(first_win->root()[std::string(80, 'k')].as_int64(),
                 std::int64_t{1});
      }
      auto last_win = reflect::json::parse(dup);
      check(last_win.has_value(), "last_wins parses duplicate");
      if (last_win) {
        check_eq(last_win->root()[std::string(80, 'k')].as_int64(),
                 std::int64_t{2});
      }
      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      auto trailing_ok = reflect::json::parse("1 trailing", trailing);
      check(trailing_ok.has_value(), "allow_trailing accepted");
      if (trailing_ok) {
        check_eq(trailing_ok->root().as_int64(), std::int64_t{1});
      }
      expect_error("1 trailing", std::size_t{2}, "unexpected trailing data");
      reflect::engine::format::parse_options shallow;
      shallow.max_depth = 2;
      expect_error_depth_parity(shallow);
    }};

// @test parser.c2.cached_double_and_isa_parity
[[maybe_unused]] static const registrar test_parser_c2_cached_double_and_isa_parity{
    "parser.c2.cached_double_and_isa_parity", [] {
      const std::string payload =
          "[0.1,-0.0,1.25e10,-6.02e-23,123456789.987654321,"
          "\"x\\ny\",true,null,{\"k\":42}]";
      const reflect::simd::isa original = reflect::simd::active_isa();
      const reflect::simd::isa candidates[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      std::string first_text;
      std::uint64_t first_hash = 0;
      for (const reflect::simd::isa candidate : candidates) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate), "isa override set");
        const document doc = parse_ok(payload);
        const value root = doc.root();
        check_eq(root.size(), std::size_t{9});
        check_eq(root[std::size_t{2}].as_double(), 12500000000.0);
        const double first_read = root[std::size_t{3}].as_double();
        const double second_read = root[std::size_t{3}].as_double();
        check_eq(std::bit_cast<std::uint64_t>(first_read),
                 std::bit_cast<std::uint64_t>(second_read));
        check_eq(std::bit_cast<std::uint64_t>(first_read),
                 std::bit_cast<std::uint64_t>(-6.02e-23));
        std::string serialized = reflect::json::stringify(doc);
        std::uint64_t hash = 1469598103934665603ULL;
        for (const char byte : serialized) {
          hash ^= static_cast<unsigned char>(byte);
          hash *= 1099511628211ULL;
        }
        if (first_text.empty()) {
          first_text = serialized;
          first_hash = hash;
        } else {
          check_eq(serialized, first_text);
          check_eq(hash, first_hash);
        }
      }
      check(reflect::simd::set_isa_override(original), "restore original isa");
      const document moved_check = parse_ok("-0.0");
      const double neg_zero = moved_check.root().as_double();
      check_eq(neg_zero, 0.0);
      check(std::signbit(neg_zero), "cached negative zero preserved");
      check(std::signbit(moved_check.root().as_double()),
            "repeated cached negative zero preserved");
    }};


// @test parser.c3.deep_nesting_stack_safety
[[maybe_unused]] static const registrar test_parser_c3_deep_nesting_stack_safety{
    "parser.c3.deep_nesting_stack_safety", [] {
      reflect::engine::format::parse_options huge;
      huge.max_depth = 100000;
      std::string deep(10000, '[');
      auto rejected = reflect::json::parse(deep, huge);
      check(!rejected.has_value(), "clamped depth rejected");
      if (!rejected) {
        check_eq(rejected.error().code, reflect::engine::error_code::max_depth);
        check_eq(rejected.error().offset,
                 reflect::engine::format::hard_max_depth);
      }
      std::string valid_depth;
      valid_depth.reserve(1026);
      valid_depth.append(512, '[');
      valid_depth.push_back('1');
      valid_depth.append(512, ']');
      const document parsed = parse_ok(valid_depth);
      value nested = parsed.root();
      for (int level = 0; level < 512; ++level) {
        check(nested.is_array(), "nested level is array");
        nested = nested[std::size_t{0}];
      }
      check_eq(nested.as_int64(), std::int64_t{1});
      std::string edges(129, '[');
      edges.push_back('1');
      edges.append(129, ']');
      const document edge = parse_ok(edges);
      value edge_value = edge.root();
      for (int level = 0; level < 129; ++level) {
        edge_value = edge_value[std::size_t{0}];
      }
      check_eq(edge_value.as_int64(), std::int64_t{1});
    }};

// @test parser.depth.recursive_cap_contract
[[maybe_unused]] static const registrar test_parser_depth_recursive_cap_contract{
    "parser.depth.recursive_cap_contract", [] {
      reflect::engine::format::parse_options huge;
      huge.max_depth = reflect::engine::format::hard_max_depth;
      auto nested_arrays = [](std::size_t depth) {
        std::string input(depth, '[');
        input.push_back('1');
        input.append(depth, ']');
        return input;
      };
      auto nested_objects = [](std::size_t depth) {
        std::string input;
        input.reserve(depth * 6 + 1);
        for (std::size_t level = 0; level < depth; ++level) {
          input += "{\"a\":";
        }
        input.push_back('1');
        input.append(depth, '}');
        return input;
      };
      auto expect_depth_failure =
          [](const reflect::engine::result<document>& result,
             std::size_t expected_offset, std::string_view label) {
            check(!result.has_value(), std::string{label} + " should fail");
            if (!result) {
              check_eq(result.error().code,
                       reflect::engine::error_code::max_depth);
              check_eq(result.error().offset, expected_offset);
              check_eq(std::string_view{result.error().message},
                       std::string_view{"maximum nesting depth exceeded"});
            }
          };
      const std::string arrays_1024 = nested_arrays(1024);
      auto accepted_arrays = reflect::json::parse(arrays_1024, huge);
      check(accepted_arrays.has_value(),
            "DOM accepts 1024 nested arrays under max_depth 4096");
      if (accepted_arrays) {
        value current = accepted_arrays->root();
        for (std::size_t level = 0; level < 1024; ++level) {
          check(current.is_array(), "nested array level");
          current = current[std::size_t{0}];
        }
        check_eq(current.as_int64(), std::int64_t{1});
      }
      expect_depth_failure(reflect::json::parse(nested_arrays(1025), huge),
                           std::size_t{1024},
                           "DOM rejects 1025 nested arrays");
      // 4096 nested arrays pass the leading-run pre-scan check but still
      // trip the recursive parser's 1024 container cap.
      expect_depth_failure(reflect::json::parse(nested_arrays(4096), huge),
                           std::size_t{1024},
                           "DOM caps 4096 nested arrays at 1024");
      const std::string objects_1024 = nested_objects(1024);
      auto accepted_objects = reflect::json::parse(objects_1024, huge);
      check(accepted_objects.has_value(),
            "DOM accepts 1024 nested objects under max_depth 4096");
      if (accepted_objects) {
        value current = accepted_objects->root();
        for (std::size_t level = 0; level < 1024; ++level) {
          check(current.is_object(), "nested object level");
          current = current["a"];
        }
        check_eq(current.as_int64(), std::int64_t{1});
      }
      expect_depth_failure(reflect::json::parse(nested_objects(1025), huge),
                           std::size_t{5120},
                           "DOM rejects 1025 nested objects");
      std::string mixed(512, '[');
      for (int level = 0; level < 513; ++level) {
        mixed += "{\"a\":";
      }
      mixed.push_back('1');
      mixed.append(513, '}');
      mixed.append(512, ']');
      expect_depth_failure(reflect::json::parse(mixed, huge),
                           std::size_t{3072},
                           "DOM depth cap counts mixed containers");
      reflect::engine::format::parse_options once_over;
      once_over.max_depth = 1025;
      expect_depth_failure(
          reflect::json::parse(nested_arrays(1025), once_over),
          std::size_t{1024},
          "DOM rejects depth 1025 with max_depth 1025");
    }};

// @test parser.lazy_numbers.exponent_saturation_fallback
[[maybe_unused]] static const registrar test_parser_lazy_numbers_exponent_saturation_fallback{
    "parser.lazy_numbers.exponent_saturation_fallback", [] {
      const std::string overflow =
          "0." + std::string(1000000, '0') + "1e10001000";
      expect_error(overflow, 0, "number out of range");
      const std::string underflow =
          "1" + std::string(999999, '0') + "e-10001000";
      expect_error(underflow, 0, "number out of range");
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      for (const std::string& input : {overflow, underflow}) {
        const auto slow = reflect::json::parse(input, slow_options);
        check(!slow.has_value(),
              "slow parser rejects saturated exponent range error");
        if (!slow) {
          check_eq(slow.error().code,
                   reflect::engine::error_code::number_out_of_range);
          check_eq(std::string_view{slow.error().message},
                   std::string_view{"number out of range"});
        }
      }
      const auto zero =
          reflect::json::parse("0e999999999999999999999");
      check(zero.has_value(), "zero saturated exponent still accepted");
      if (zero) {
        check_eq(zero->root().as_double(), 0.0);
      }
    }};

// @test parser.perf_dom.large_records_fast_slow_checksum_parity
[[maybe_unused]] static const registrar test_parser_perf_dom_large_records_fast_slow_checksum_parity{
    "parser.perf_dom.large_records_fast_slow_checksum_parity", [] {
      constexpr int count = 3000;
      const std::string input = make_records_document(count);
      const document fast = parse_ok(input);
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto slow_result = reflect::json::parse(input, slow_options);
      if (!slow_result) {
        fail("slow parser failed on records: " + describe(slow_result.error()));
        return;
      }
      const document& slow = *slow_result;
      check_eq(fast.root().size(), static_cast<std::size_t>(count));
      check_eq(slow.root().size(), fast.root().size());
      check_eq(fast.node_count(), static_cast<std::size_t>(count) * 5U + 2U);
      check_eq(slow.node_count(), fast.node_count());
      check_eq(fast.root()[0]["name"].as_string(), std::string_view{"user0"});
      check_eq(fast.root()[2999]["name"].as_string(),
               std::string_view{"user2999"});
      check_eq(fast.root()[2500]["score"].as_double(),
               slow.root()[2500]["score"].as_double());
      check_eq(fast.root()[2999]["score"].as_double(),
               slow.root()[2999]["score"].as_double());
      const std::string fast_text = reflect::json::stringify(fast);
      const std::string slow_text = reflect::json::stringify(slow);
      check_eq(fast_text.size(), slow_text.size());
      const std::uint64_t fast_hash = fnv1a64(fast_text);
      const std::uint64_t slow_hash = fnv1a64(slow_text);
      check_eq(fast_hash, slow_hash);
      check(fast_hash != 0U, "checksum is non-zero");
      check(reflect::json::validate(input).has_value(),
            "validation-only path accepts records");
      check(reflect::json::validate(input, slow_options).has_value(),
            "validation-only reject path accepts duplicate-free records");
    }};

// @test parser.perf_dom.duplicate_key_length_mask_semantics
[[maybe_unused]] static const registrar test_parser_perf_dom_duplicate_key_length_mask_semantics{
    "parser.perf_dom.duplicate_key_length_mask_semantics", [] {
      const document nested =
          parse_ok(R"({"meta":{"a":1,"a":2},"x":3,"y":4,"x":5})");
      check_eq(nested.root().size(), std::size_t{3});
      check_eq(nested.root()["meta"].size(), std::size_t{1});
      check_eq(nested.root()["meta"]["a"].as_int64(), std::int64_t{2});
      check_eq(nested.root()["x"].as_int64(), std::int64_t{5});
      check_eq(nested.root()["y"].as_int64(), std::int64_t{4});

      std::string long_keys = "{";
      long_keys += "\"" + std::string(63, 'a') + "\":1,";
      long_keys += "\"" + std::string(63, 'b') + "\":2,";
      long_keys += "\"" + std::string(63, 'a') + "\":3,";
      long_keys += "\"" + std::string(64, 'c') + "\":4,";
      long_keys += "\"" + std::string(64, 'c') + "\":5,";
      long_keys += "\"" + std::string(65, 'd') + "\":6,";
      long_keys += "\"" + std::string(65, 'd') + "\":7}";
      const document long_doc = parse_ok(long_keys);
      check_eq(long_doc.root().size(), std::size_t{4});
      check_eq(long_doc.root()[std::string(63, 'a')].as_int64(),
               std::int64_t{3});
      check_eq(long_doc.root()[std::string(63, 'b')].as_int64(),
               std::int64_t{2});
      check_eq(long_doc.root()[std::string(64, 'c')].as_int64(),
               std::int64_t{5});
      check_eq(long_doc.root()[std::string(65, 'd')].as_int64(),
               std::int64_t{7});

      const document empty_keys = parse_ok(R"({"":1,"":2,"a":3,"":4})");
      check_eq(empty_keys.root().size(), std::size_t{2});
      check_eq(empty_keys.root()[""].as_int64(), std::int64_t{4});
      check_eq(empty_keys.root()["a"].as_int64(), std::int64_t{3});

      const document escaped = parse_ok(R"({"a":1,"\u0061":2})");
      check_eq(escaped.root().size(), std::size_t{1});
      check_eq(escaped.root()["a"].as_int64(), std::int64_t{2});

      std::string wide = "{";
      constexpr int wide_count = 200;
      for (int i = 0; i < wide_count; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
      }
      wide += ",\"k0\":999}";
      const document wide_doc = parse_ok(wide);
      check_eq(wide_doc.root().size(), static_cast<std::size_t>(wide_count));
      check_eq(wide_doc.root()["k0"].as_int64(), std::int64_t{999});
      check_eq(wide_doc.root()["k199"].as_int64(), std::int64_t{199});

      reflect::engine::format::parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first_result = reflect::json::parse(wide, first_wins);
      check(first_result.has_value(), "first_wins parses wide duplicate");
      if (first_result) {
        check_eq(first_result->root().size(),
                 static_cast<std::size_t>(wide_count));
        check_eq(first_result->root()["k0"].as_int64(), std::int64_t{0});
        check_eq(first_result->root()["k199"].as_int64(),
                 std::int64_t{199});
      }

      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      const std::string duplicate_input = R"({"a":1,"bb":2,"a":3})";
      auto rejected = reflect::json::parse(duplicate_input, reject);
      check(!rejected.has_value(), "reject rejects duplicate");
      if (!rejected) {
        check_eq(rejected.error().offset, std::size_t{14});
        check_eq(rejected.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{rejected.error().message},
                 std::string_view{"duplicate object key"});
      }
    }};

// @test parser.perf_dom.deep_nesting_boundary_offsets
[[maybe_unused]] static const registrar test_parser_perf_dom_deep_nesting_boundary_offsets{
    "parser.perf_dom.deep_nesting_boundary_offsets", [] {
      for (const int depth : {127, 128, 129}) {
        const std::string input =
            std::string(static_cast<std::size_t>(depth), '[') + "42" +
            std::string(static_cast<std::size_t>(depth), ']');
        const document doc = parse_ok(input);
        check_eq(doc.node_count(),
                 static_cast<std::size_t>(depth) + 2U);
        value current = doc.root();
        for (int level = 0; level < depth; ++level) {
          check(current.is_array(), "nested boundary level is array");
          current = current[std::size_t{0}];
        }
        check_eq(current.as_int64(), std::int64_t{42});
      }

      const std::string broken =
          std::string(129, '[') + "0" + std::string(128, ']');
      auto fast_failure = reflect::json::parse(broken);
      check(!fast_failure.has_value(), "deep missing close rejected");
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto slow_failure = reflect::json::parse(broken, slow_options);
      check(!slow_failure.has_value(), "slow deep missing close rejected");
      if (!fast_failure && !slow_failure) {
        check_eq(fast_failure.error().offset, broken.size());
        check_eq(slow_failure.error().offset, fast_failure.error().offset);
        check_eq(std::string_view{fast_failure.error().message},
                 std::string_view{"expected ',' or ']'"});
        check_eq(std::string_view{slow_failure.error().message},
                 std::string_view{"expected ',' or ']'"});
      }

      reflect::engine::format::parse_options limit;
      limit.max_depth = 130;
      const std::string too_deep =
          std::string(131, '[') + "0" + std::string(131, ']');
      auto limited = reflect::json::parse(too_deep, limit);
      check(!limited.has_value(), "configured depth limit rejects input");
      limit.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto limited_slow = reflect::json::parse(too_deep, limit);
      check(!limited_slow.has_value(), "slow parser obeys configured depth");
      if (!limited && !limited_slow) {
        check_eq(limited.error().offset, std::size_t{130});
        check_eq(limited_slow.error().offset, limited.error().offset);
        check_eq(std::string_view{limited.error().message},
                 std::string_view{"maximum nesting depth exceeded"});
        check_eq(std::string_view{limited_slow.error().message},
                 std::string_view{"maximum nesting depth exceeded"});
      }
    }};

// @test parser.perf_dom.malformed_large_error_offsets
[[maybe_unused]] static const registrar test_parser_perf_dom_malformed_large_error_offsets{
    "parser.perf_dom.malformed_large_error_offsets", [] {
      const std::string valid = make_records_document(500);
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;

      std::string bad_separator = valid;
      bad_separator.back() = '}';
      auto fast_sep = reflect::json::parse(bad_separator);
      auto slow_sep = reflect::json::parse(bad_separator, slow_options);
      check(!fast_sep.has_value(), "large bad separator rejected");
      check(!slow_sep.has_value(), "slow large bad separator rejected");
      if (!fast_sep && !slow_sep) {
        check_eq(fast_sep.error().offset, bad_separator.size() - 1U);
        check_eq(slow_sep.error().offset, fast_sep.error().offset);
        check_eq(std::string_view{fast_sep.error().message},
                 std::string_view{"expected ',' or ']'"});
        check_eq(std::string_view{slow_sep.error().message},
                 std::string_view{"expected ',' or ']'"});
      }

      std::string bad_value = valid.substr(0, valid.size() - 1U);
      bad_value += ",invalid]";
      const std::size_t bad_value_offset =
          bad_value.size() - std::string_view{"invalid]"}.size();
      auto fast_value = reflect::json::parse(bad_value);
      auto slow_value = reflect::json::parse(bad_value, slow_options);
      check(!fast_value.has_value(), "large bad value rejected");
      check(!slow_value.has_value(), "slow large bad value rejected");
      if (!fast_value && !slow_value) {
        check_eq(fast_value.error().offset, bad_value_offset);
        check_eq(slow_value.error().offset, fast_value.error().offset);
        check_eq(std::string_view{fast_value.error().message},
                 std::string_view{"expected value"});
        check_eq(std::string_view{slow_value.error().message},
                 std::string_view{"expected value"});
      }

      std::string unterminated = valid.substr(0, valid.size() - 1U);
      unterminated += ",\"tail";
      expect_error(unterminated, unterminated.size(), "unterminated string");

      std::string wide = "{";
      constexpr int wide_count = 200;
      for (int i = 0; i < wide_count; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
      }
      wide += ",\"k120\":7}";
      const std::size_t duplicate_offset =
          wide.size() - std::string_view{"\"k120\":7}"}.size();
      auto wide_doc = reflect::json::parse(wide);
      check(wide_doc.has_value(), "large object duplicate last_wins parses");
      if (wide_doc) {
        check_eq(wide_doc->root().size(), static_cast<std::size_t>(wide_count));
        check_eq(wide_doc->root()["k120"].as_int64(), std::int64_t{7});
      }
      auto rejected = reflect::json::parse(wide, slow_options);
      check(!rejected.has_value(), "large object duplicate reject fails");
      if (!rejected) {
        check_eq(rejected.error().offset, duplicate_offset);
        check_eq(rejected.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{rejected.error().message},
                 std::string_view{"duplicate object key"});
      }
    }};

// @test parser.perf_dom.ndjson_multi_document_parity
[[maybe_unused]] static const registrar test_parser_perf_dom_ndjson_multi_document_parity{
    "parser.perf_dom.ndjson_multi_document_parity", [] {
      constexpr int lines = 120;
      std::string ndjson = "\n";
      for (int i = 0; i < lines; ++i) {
        ndjson += "{\"id\":";
        ndjson += std::to_string(i);
        ndjson += ",\"name\":\"line-";
        ndjson += std::to_string(i);
        ndjson += "\",\"ok\":";
        ndjson += (i % 2 == 0) ? "true" : "false";
        ndjson += "}\n";
        if (i == 60) {
          ndjson.push_back('\n');
        }
      }
      const auto format = reflect::json::stream_format::newline_delimited;
      auto documents = reflect::json::parse_many(ndjson, format);
      std::size_t count = 0;
      for (;;) {
        auto next = documents.next();
        if (!next) {
          fail("parse_many failed on valid ndjson: " +
               describe(next.error()));
          break;
        }
        if (!*next) {
          break;
        }
        const auto id = (*next)->get<std::int64_t>("id");
        if (!id) {
          fail("stream document id lookup failed: " + describe(id.error()));
        } else {
          check_eq(*id, static_cast<std::int64_t>(count));
        }
        check_eq((*next)->index(), count);
        const std::string_view source = (*next)->source();
        auto dom = reflect::json::parse(source);
        if (!dom) {
          fail("DOM parse of stream source failed: " +
               describe(dom.error()));
        } else {
          check_eq(dom->root()["id"].as_int64(),
                   static_cast<std::int64_t>(count));
          check_eq(dom->root()["ok"].as_bool(), count % 2U == 0U);
        }
        ++count;
      }
      check_eq(count, static_cast<std::size_t>(lines));
      auto validated = reflect::json::validate_many(ndjson, format);
      check(validated.has_value(), "validate_many accepts ndjson");
      if (validated) {
        check_eq(*validated, static_cast<std::size_t>(lines));
      }
      auto validated_spaced = reflect::json::validate_many(
          ndjson, reflect::json::stream_format::whitespace_delimited);
      check(validated_spaced.has_value(),
            "validate_many accepts whitespace-delimited json");
      if (validated_spaced) {
        check_eq(*validated_spaced, static_cast<std::size_t>(lines));
      }

      const std::string_view bad_doc = "{\"id\":120,}";
      auto bad_line = reflect::json::parse(bad_doc);
      check(!bad_line.has_value(), "malformed final document rejected");
      const std::size_t last_start = ndjson.size();
      const std::string bad = ndjson + std::string{bad_doc} + "\n";
      auto bad_documents = reflect::json::parse_many(bad, format);
      bool stream_failed = false;
      for (;;) {
        auto next = bad_documents.next();
        if (!next) {
          stream_failed = true;
          if (!bad_line) {
            check_eq(next.error().offset,
                     last_start + bad_line.error().offset);
          }
          break;
        }
        if (!*next) {
          break;
        }
      }
      check(stream_failed, "parse_many reports malformed final document");
      auto bad_validated = reflect::json::validate_many(bad, format);
      check(!bad_validated.has_value(),
            "validate_many rejects malformed final document");
      if (!bad_validated && !bad_line) {
        check_eq(bad_validated.error().offset,
                 last_start + bad_line.error().offset);
      }
    }};

// @test parser.perf_dom.validation_only_parity
[[maybe_unused]] static const registrar test_parser_perf_dom_validation_only_parity{
    "parser.perf_dom.validation_only_parity", [] {
      const struct {
        std::string_view input;
        bool expected;
        bool compare_offset;
      } cases[] = {
          {"[1,2,3]", true, false},
          {"{\"a\":{\"b\":[true,false,null]},\"c\":\"text\"}", true, false},
          {"  { \"a\" : [ 1 , 2 ] }  ", true, false},
          {"[1,2,]", false, true},
          {"{\"a\" 1}", false, true},
          {"\"unterminated", false, false},
          {"01", false, true},
          {"[1 2]", false, true},
          {"{\"a\":1} extra", false, true},
          {"-", false, true},
      };
      for (const auto& entry : cases) {
        const auto parsed = reflect::json::parse(entry.input);
        const auto validated = reflect::json::validate(entry.input);
        check_eq(parsed.has_value(), entry.expected);
        check_eq(validated.has_value(), entry.expected);
        if (!parsed && !validated && entry.compare_offset) {
          check_eq(parsed.error().offset, validated.error().offset);
        }
      }
      const std::string records = make_records_document(50);
      check(reflect::json::validate(records).has_value(),
            "validate accepts records payload");
      check(reflect::json::parse(records).has_value(),
            "parse accepts records payload");
    }};

// @test parser.perf_dom.swar_integer_parity
[[maybe_unused]] static const registrar test_parser_perf_dom_swar_integer_parity{
    "parser.perf_dom.swar_integer_parity", [] {
      const char* const tokens[] = {
          "12345678",
          "87654321",
          "99999999",
          "10000000",
          "1234567",
          "123456789",
          "123456789012345",
          "1234567890123456",
          "12345678901234567",
          "123456789012345678",
          "9223372036854775807",
          "-9223372036854775808",
          "12345678.5",
          "1234567890123456789.25",
          "12345678e2",
      };
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      for (const char* token : tokens) {
        const std::string input{token};
        auto fast = reflect::json::parse(input);
        auto slow = reflect::json::parse(input, slow_options);
        check(fast.has_value(), "fast parses integer boundary token");
        check(slow.has_value(), "slow parses integer boundary token");
        if (fast && slow) {
          check_eq(fast->root().is_double(), slow->root().is_double());
          if (fast->root().is_double()) {
            check_eq(fast->root().as_double(), slow->root().as_double());
          } else {
            check_eq(fast->root().as_int64(), slow->root().as_int64());
          }
        }
      }
      const document twenty_digits = parse_ok("12345678901234567890");
      check(twenty_digits.root().is_double(), "20-digit integer is double");
      const auto too_big = reflect::json::parse("1" + std::string(400, '0'));
      check(!too_big.has_value(), "400-digit number out of range");
    }};

// @test parser.perf_dom.large_numeric_array_arena_growth
[[maybe_unused]] static const registrar test_parser_perf_dom_large_numeric_array_arena_growth{
    "parser.perf_dom.large_numeric_array_arena_growth", [] {
      constexpr int count = 40000;
      std::string input;
      input.reserve(static_cast<std::size_t>(count) * 6U + 2U);
      input.push_back('[');
      for (int i = 0; i < count; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += std::to_string(i);
      }
      input.push_back(']');
      const document doc = parse_ok(input);
      check_eq(doc.root().size(), static_cast<std::size_t>(count));
      check_eq(doc.node_count(), static_cast<std::size_t>(count) + 2U);
      check(doc.capacity() >= doc.node_count(), "capacity covers node growth");
      check_eq(doc.root()[0].as_int64(), std::int64_t{0});
      check_eq(doc.root()[count / 2].as_int64(),
               static_cast<std::int64_t>(count / 2));
      check_eq(doc.root()[count - 1].as_int64(),
               static_cast<std::int64_t>(count - 1));
      check(reflect::json::is_valid(input),
            "validation-only path accepts numeric array");
    }};

// @test parser.full_path_integer_and_duplicate_parity
[[maybe_unused]] static const registrar test_parser_full_path_integer_and_duplicate_parity{
    "parser.full_path_integer_and_duplicate_parity", [] {
      std::uint64_t state = 0xD1B54A32D192ED03ULL;
      const auto next = [&state]() noexcept {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
      };
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      for (int iter = 0; iter < 30000; ++iter) {
        std::string token;
        const bool negative = (next() & 1U) != 0U;
        if (negative) {
          token.push_back('-');
        }
        const std::size_t length = 1U + static_cast<std::size_t>(next() % 24U);
        const unsigned first = 1U + static_cast<unsigned>(next() % 9U);
        token.push_back(static_cast<char>('0' + first));
        for (std::size_t i = 1; i < length; ++i) {
          token.push_back(static_cast<char>('0' + (next() % 10U)));
        }
        if ((next() & 3U) == 0U) {
          token.push_back('.');
          const std::size_t fraction = 1U + static_cast<std::size_t>(next() % 12U);
          for (std::size_t i = 0; i < fraction; ++i) {
            token.push_back(static_cast<char>('0' + (next() % 10U)));
          }
        }
        if ((next() & 3U) == 1U) {
          token.push_back((next() & 1U) ? 'e' : 'E');
          if (next() & 1U) {
            token.push_back((next() & 1U) ? '+' : '-');
          }
          token += std::to_string(static_cast<int>(next() % 400U));
        }
        auto fast = reflect::json::parse(token);
        auto slow = reflect::json::parse(token, slow_options);
        check(fast.has_value() == slow.has_value(),
              "fast/full number acceptance parity for " + token);
        if (fast && slow) {
          check_eq(fast->root().is_double(), slow->root().is_double());
          if (fast->root().is_double()) {
            check_eq(std::bit_cast<std::uint64_t>(fast->root().as_double()),
                     std::bit_cast<std::uint64_t>(slow->root().as_double()));
          } else {
            check_eq(fast->root().as_int64(), slow->root().as_int64());
          }
        } else if (!fast && !slow) {
          check_eq(fast.error().offset, slow.error().offset);
          check_eq(std::string_view{fast.error().message},
                   std::string_view{slow.error().message});
        }
      }
      for (int iter = 0; iter < 300; ++iter) {
        const std::size_t lengths[] = {0U, 1U, 2U, 7U, 63U, 64U, 65U};
        std::string object = "{";
        const int members = 2 + static_cast<int>(next() % 12U);
        for (int i = 0; i < members; ++i) {
          if (i != 0) {
            object.push_back(',');
          }
          const std::size_t len =
              lengths[next() % (sizeof(lengths) / sizeof(lengths[0]))];
          object.push_back('"');
          for (std::size_t j = 0; j < len; ++j) {
            object.push_back(static_cast<char>('a' + (next() % 4U)));
          }
          object.push_back('"');
          object.push_back(':');
          object += std::to_string(static_cast<int>(next() % 100U));
        }
        object.push_back('}');
        for (const auto policy :
             {reflect::engine::format::duplicate_keys::last_wins,
              reflect::engine::format::duplicate_keys::first_wins}) {
          reflect::engine::format::parse_options options;
          options.duplicates = policy;
          auto fast = reflect::json::parse(object, options);
          const int depth = 130;
          const std::string wrapped =
              std::string(static_cast<std::size_t>(depth), '[') + object +
              std::string(static_cast<std::size_t>(depth), ']');
          auto full = reflect::json::parse(wrapped, options);
          check(fast.has_value(), "fast duplicate object parses");
          check(full.has_value(), "full duplicate object parses");
          if (fast && full) {
            const std::string fast_text = reflect::json::stringify(*fast);
            const std::string full_text = reflect::json::stringify(*full);
            check_eq(fast_text,
                     full_text.substr(static_cast<std::size_t>(depth),
                                      fast_text.size()));
          }
        }
      }
    }};

// @test parser.hotpaths.string_scan_boundaries
[[maybe_unused]] static const registrar test_parser_hotpaths_string_scan_boundaries{
    "parser.hotpaths.string_scan_boundaries", [] {
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      for (std::size_t length = 0; length <= 72; ++length) {
        std::string raw;
        raw.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
          raw.push_back(static_cast<char>('a' + static_cast<int>(i % 26U)));
        }
        const std::string input = "\"" + raw + "\"";
        const document fast = parse_ok(input);
        check_eq(fast.root().as_string(), std::string_view{raw});
        auto slow = reflect::json::parse(input, slow_options);
        if (!slow) {
          fail("slow parser failed on plain string length " +
               std::to_string(length) + ": " + describe(slow.error()));
        } else {
          check_eq(slow->root().as_string(), std::string_view{raw});
        }
      }

      const std::string unicode =
          "caf\xC3\xA9-\xE2\x82\xAC-\xE4\xB8\xAD";
      for (const std::size_t prefix :
           {std::size_t{0}, std::size_t{7}, std::size_t{8}, std::size_t{15},
            std::size_t{16}, std::size_t{17}, std::size_t{23},
            std::size_t{24}, std::size_t{31}, std::size_t{32},
            std::size_t{33}, std::size_t{63}}) {
        std::string raw(prefix, 'x');
        raw += unicode;
        raw += "-tail";
        const std::string input = "\"" + raw + "\"";
        const document fast = parse_ok(input);
        check_eq(fast.root().as_string(), std::string_view{raw});
        auto slow = reflect::json::parse(input, slow_options);
        if (!slow) {
          fail("slow parser failed on unicode string: " +
               describe(slow.error()));
        } else {
          check_eq(slow->root().as_string(), std::string_view{raw});
        }
      }

      for (const std::size_t prefix :
           {std::size_t{0}, std::size_t{7}, std::size_t{8}, std::size_t{15},
            std::size_t{16}, std::size_t{17}, std::size_t{31},
            std::size_t{32}, std::size_t{33}}) {
        const std::string plain(prefix, 'p');
        const std::string input = "\"" + plain +
                                  "\\n\\t\\\"\\\\\\u00e9\\u20ac" +
                                  plain + "\"";
        std::string expected = plain;
        expected += "\n\t\"\\";
        expected += "\xC3\xA9\xE2\x82\xAC";
        expected += plain;
        const document fast = parse_ok(input);
        check_eq(fast.root().as_string(), std::string_view{expected});
        auto slow = reflect::json::parse(input, slow_options);
        if (!slow) {
          fail("slow parser failed on escaped string: " +
               describe(slow.error()));
        } else {
          check_eq(slow->root().as_string(), std::string_view{expected});
        }
      }
    }};

// @test parser.hotpaths.whitespace_runs
[[maybe_unused]] static const registrar test_parser_hotpaths_whitespace_runs{
    "parser.hotpaths.whitespace_runs", [] {
      for (std::size_t length = 0; length <= 70; ++length) {
        std::string ws;
        ws.reserve(length);
        while (ws.size() < length) {
          ws.push_back(" \t\r\n"[ws.size() % 4U]);
        }
        const std::string input = ws + "{\"a\"" + ws + ":" + ws + "[" + ws +
                                  "1" + ws + "," + ws + "true" + ws + "," + ws +
                                  "null" + ws + "]" + ws + "}" + ws;
        const document doc = parse_ok(input);
        check_eq(doc.root()["a"].size(), std::size_t{3});
        check_eq(doc.root()["a"][std::size_t{0}].as_int64(),
                 std::int64_t{1});
        check_eq(doc.root()["a"][std::size_t{1}].as_bool(), true);
        check(doc.root()["a"][std::size_t{2}].is_null(), "whitespace null");
        check(reflect::json::validate(input).has_value(),
              "validation accepts whitespace runs");
      }

      for (const std::size_t length :
           {std::size_t{0}, std::size_t{1}, std::size_t{3}, std::size_t{4},
            std::size_t{5}, std::size_t{15}, std::size_t{16},
            std::size_t{17}, std::size_t{63}, std::size_t{64},
            std::size_t{65}}) {
        std::string ws;
        ws.reserve(length);
        while (ws.size() < length) {
          ws.push_back(" \t\r\n"[ws.size() % 4U]);
        }
        const std::string bad = ws + "[1," + ws + "]";
        const std::size_t bracket = ws.size() + 3U + ws.size();
        expect_error(bad, bracket, "expected value");
        expect_fast_slow_error_parity(bad, "expected value");
        expect_error(std::string(10, ' ') + "\x0b" + "1", 10,
                     "expected value");
      }
    }};

// @test parser.hotpaths.literal_and_boundary_errors
[[maybe_unused]] static const registrar test_parser_hotpaths_literal_and_boundary_errors{
    "parser.hotpaths.literal_and_boundary_errors", [] {
      const document scalars = parse_ok(" [null , true , false] ");
      check(scalars.root()[std::size_t{0}].is_null(), "literal null");
      check_eq(scalars.root()[std::size_t{1}].as_bool(), true);
      check_eq(scalars.root()[std::size_t{2}].as_bool(), false);
      const std::string spaced = "[" + std::string(70, ' ') +
                                 "true," + std::string(33, '\t') +
                                 "false," + std::string(16, '\n') + "null]";
      const document spaced_doc = parse_ok(spaced);
      check_eq(spaced_doc.root().size(), std::size_t{3});
      check_eq(spaced_doc.root()[std::size_t{0}].as_bool(), true);
      check_eq(spaced_doc.root()[std::size_t{1}].as_bool(), false);
      check(spaced_doc.root()[std::size_t{2}].is_null(), "spaced null");

      for (const std::string_view input :
           {"nul", "nulx", "tru", "trux", "fals", "falsx", "[nul]",
            "[tru,false]", "{\"a\":fals}", "nullx", "truex", "falsex",
            "[null,true,false] extra"}) {
        expect_fast_slow_error_parity(input);
      }
      expect_error("nullx", std::size_t{4}, "unexpected trailing data");
      expect_error("truex", std::size_t{4}, "unexpected trailing data");
      expect_error("falsex", std::size_t{5}, "unexpected trailing data");
      const std::string long_partial = "[" + std::string(70, ' ') + "fals]";
      expect_error(long_partial, long_partial.size() - 1U, "invalid literal");
      expect_fast_slow_error_parity(long_partial, "invalid literal");
    }};

// @test parser.hotpaths.malformed_long_string_offsets
[[maybe_unused]] static const registrar test_parser_hotpaths_malformed_long_string_offsets{
    "parser.hotpaths.malformed_long_string_offsets", [] {
      for (const std::size_t prefix :
           {std::size_t{0}, std::size_t{7}, std::size_t{8}, std::size_t{15},
            std::size_t{16}, std::size_t{17}, std::size_t{31},
            std::size_t{32}, std::size_t{33}, std::size_t{63},
            std::size_t{64}, std::size_t{65}}) {
        const std::string control = "\"" + std::string(prefix, 'a') +
                                    "\n\"";
        expect_fast_slow_error_parity(control, "control character in string");
        auto control_result = reflect::json::parse(control);
        if (!control_result) {
          check_eq(control_result.error().offset, 1U + prefix);
        }
        const std::string escape = "\"" + std::string(prefix, 'a') +
                                   "\\q\"";
        expect_fast_slow_error_parity(escape, "invalid escape sequence");
        auto escape_result = reflect::json::parse(escape);
        if (!escape_result) {
          check_eq(escape_result.error().offset, 2U + prefix);
        }
        const std::string utf8 = "\"" + std::string(prefix, 'a') +
                                 "\xC3\x28\"";
        expect_fast_slow_error_parity(utf8, "invalid UTF-8");
        auto utf8_result = reflect::json::parse(utf8);
        if (!utf8_result) {
          check_eq(utf8_result.error().offset, 2U + prefix);
        }
        check(!reflect::json::validate(control).has_value(),
              "validation rejects control character");
        check(!reflect::json::validate(escape).has_value(),
              "validation rejects bad escape");
        check(!reflect::json::validate(utf8).has_value(),
              "validation rejects invalid UTF-8");
      }
      const std::string unterminated = "\"" + std::string(80, 'a');
      expect_error(unterminated, unterminated.size(), "unterminated string");
      expect_fast_slow_error_parity(unterminated, "unterminated string");
    }};

// @test parser.hotpaths.utf8_validation_modes
[[maybe_unused]] static const registrar test_parser_hotpaths_utf8_validation_modes{
    "parser.hotpaths.utf8_validation_modes", [] {
      reflect::engine::format::parse_options lenient;
      lenient.validate_utf8 = false;
      reflect::engine::format::parse_options lenient_slow = lenient;
      lenient_slow.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      const std::string raw = "\"" + std::string(70, 'a') + "\xC3\x28" +
                              "\\n\"";
      auto fast = reflect::json::parse(raw, lenient);
      check(fast.has_value(), "lenient parser accepts invalid UTF-8");
      auto slow = reflect::json::parse(raw, lenient_slow);
      check(slow.has_value(), "slow lenient parser accepts invalid UTF-8");
      std::string expected(70, 'a');
      expected += "\xC3\x28";
      expected.push_back('\n');
      if (fast) {
        check_eq(fast->root().as_string(), std::string_view{expected});
      }
      if (slow) {
        check_eq(slow->root().as_string(), std::string_view{expected});
      }
      const std::string raw_key =
          "{\"" + std::string(70, 'k') + "\xC3\x28\":" + "1}";
      auto key_fast = reflect::json::parse(raw_key, lenient);
      check(key_fast.has_value(), "lenient parser accepts invalid UTF-8 key");
      if (key_fast) {
        std::string key(70, 'k');
        key += "\xC3\x28";
        check_eq(key_fast->root()[std::string_view{key}].as_int64(),
                 std::int64_t{1});
      }
    }};

// @test parser.hotpaths.large_whitespace_and_escapes_parity
[[maybe_unused]] static const registrar test_parser_hotpaths_large_whitespace_and_escapes_parity{
    "parser.hotpaths.large_whitespace_and_escapes_parity", [] {
      constexpr int count = 600;
      const std::string long_plain(70, 'n');
      std::string input;
      input.reserve(static_cast<std::size_t>(count) * 192U + 64U);
      input += "{\n  \"meta\" : { \"kind\" : \"hotpath\", \"size\" : ";
      input += std::to_string(count);
      input += " },\n  \"items\" : [";
      for (int i = 0; i < count; ++i) {
        if (i != 0) {
          input += ",\n";
        }
        input += "    {\n      \"id\" : ";
        input += std::to_string(i);
        input += ",\n      \"plain\" : \"";
        input += long_plain;
        input += "\",\n      \"escaped\" : \"line\\n\\t\\\"\\u00e9\\u20ac\",\n      \"utf8\" : \"caf";
        input += "\xC3\xA9-\xE2\x82\xAC\",\n      \"ok\" : ";
        input += (i % 2 == 0) ? "true" : "false";
        input += ",\n      \"nested\" : { \"value\" : ";
        input += std::to_string(i % 17);
        input += " }\n    }";
      }
      input += "\n  ]\n}\n";
      const document fast = parse_ok(input);
      reflect::engine::format::parse_options slow_options;
      slow_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto slow_result = reflect::json::parse(input, slow_options);
      if (!slow_result) {
        fail("slow parser failed on large hotpath document: " +
             describe(slow_result.error()));
        return;
      }
      const document& slow = *slow_result;
      check_eq(fast.root()["items"].size(), static_cast<std::size_t>(count));
      check_eq(fast.node_count(), slow.node_count());
      check_eq(fast.root()["meta"]["size"].as_int64(),
               static_cast<std::int64_t>(count));
      check_eq(fast.root()["items"][count - 1]["id"].as_int64(),
               static_cast<std::int64_t>(count - 1));
      check_eq(fast.root()["items"][count - 1]["nested"]["value"].as_int64(),
               static_cast<std::int64_t>((count - 1) % 17));
      const std::string fast_text = reflect::json::stringify(fast);
      const std::string slow_text = reflect::json::stringify(slow);
      check_eq(fast_text.size(), slow_text.size());
      check_eq(fnv1a64(fast_text), fnv1a64(slow_text));
      check(reflect::json::validate(input).has_value(),
            "validation accepts large hotpath document");

      std::string bad = input;
      bad.back() = '}';
      expect_fast_slow_error_parity(bad, "unexpected trailing data");
      std::string unterminated = input;
      constexpr std::string_view closing = "\n  ]\n}\n";
      if (!unterminated.ends_with(closing)) {
        fail("large hotpath document has unexpected closing bytes");
      }
      unterminated.resize(unterminated.size() - closing.size());
      unterminated += ",\n    \"tail";
      expect_error(unterminated, unterminated.size(), "unterminated string");
      expect_fast_slow_error_parity(unterminated, "unterminated string");
    }};

// @test parser.alloc_path.scalar_lazy_source_parity
[[maybe_unused]] static const registrar test_parser_alloc_path_scalar{
    "parser.alloc_path.scalar_lazy_source_parity", [] {
      using reflect::engine::format::duplicate_keys;
      using reflect::engine::format::parse_options;
      const std::string_view scalars[] = {
          "0", "42", "-7", "true", "false", "null", "\"x\"", "[]",
          "{}", "[1,2,3]", "{\"a\":1}", "1.5", "-0.0", "1e2",
          "9223372036854775808", "[1.5,-2.5,3e2]"};
      for (const std::string_view input : scalars) {
        auto fast = reflect::json::parse(input);
        check(fast.has_value(), "tiny fast parse succeeds");
        if (!fast) {
          continue;
        }
        parse_options reject_options;
        reject_options.duplicates = duplicate_keys::reject;
        auto slow = reflect::json::parse(input, reject_options);
        check(slow.has_value(), "tiny slow parse succeeds");
        if (!slow) {
          continue;
        }
        check_eq(fast->node_count(), slow->node_count());
        check_eq(reflect::json::stringify(*fast),
                 reflect::json::stringify(*slow));
        check(fast->capacity() >= fast->node_count(),
              "tiny capacity covers nodes");
      }

      const document big_integer = parse_ok("9223372036854775808");
      check_eq(big_integer.root().as_double(), 9223372036854775808.0);
      check(big_integer.root().is_double(),
            "out-of-range scalar integer stored as double");
      check_eq(parse_ok("1.5").root().as_double(), 1.5);
      check_eq(parse_ok("-0.0").root().as_double(), -0.0);
      check(parse_ok("\"plain\"").root().as_string() == "plain",
            "scalar string content");

      const std::string_view mixed =
          "[\"\\n\",\"raw\",{\"\\u0061\":\"v\",\"b\":\"w\"}]";
      const document decoded_first = parse_ok(mixed);
      check_eq(decoded_first.root()[std::size_t{0}].as_string(),
               std::string_view{"\n"});
      check_eq(decoded_first.root()[std::size_t{1}].as_string(),
               std::string_view{"raw"});
      check_eq(decoded_first.root()[std::size_t{2}]["a"].as_string(),
               std::string_view{"v"});
      check_eq(decoded_first.root()[std::size_t{2}]["b"].as_string(),
               std::string_view{"w"});

      const std::string unpadded_backing =
          "{\"a\":[1,true,\"xy\"],\"b\":null} \tGARBAGE";
      const std::string_view unpadded{unpadded_backing.data(),
                                      unpadded_backing.size() - 9U};
      const document viewed = parse_ok(unpadded);
      check_eq(viewed.root()["a"][std::size_t{0}].as_int64(),
               std::int64_t{1});
      check_eq(viewed.root()["a"][std::size_t{2}].as_string(),
               std::string_view{"xy"});
      check_eq(unpadded_backing.substr(unpadded.size()),
               std::string_view{" \tGARBAGE"});

      for (const std::string_view invalid :
           {std::string_view{"tru"}, std::string_view{"01"},
            std::string_view{"\"abc"}, std::string_view{"\"a\\q\""},
            std::string_view{"[1,"}, std::string_view{"{"},
            std::string_view{"\"\\uD800\""},
            std::string_view{"{\"a\":\"\\uD800\"}"}}) {
        expect_fast_slow_error_parity(invalid);
      }
      expect_error("/**/", 0, "expected value");
      expect_error("", 0, "unexpected end of input");
    }};

// @test parser.alloc_path.concurrent_reuse
[[maybe_unused]] static const registrar test_parser_alloc_path_concurrent{
    "parser.alloc_path.concurrent_reuse", [] {
      const std::string object_input =
          "{\"id\":42,\"name\":\"caf\xC3\xA9\",\"values\":[1,2.5,"
          "true,null,\"tail\"],\"nested\":{\"a\":1}}";
      const std::string array_input = "[1,2,3,4,5,6,7,8,9,10]";
      std::atomic<bool> ok{true};
      std::vector<std::thread> workers;
      std::vector<document> held(8);
      for (std::size_t worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&ok, &held, &object_input, &array_input,
                              worker] {
          for (int round = 0; round < 120; ++round) {
            auto parsed = reflect::json::parse(object_input);
            auto numbers = reflect::json::parse(array_input);
            auto scalar = reflect::json::parse("1e2");
            auto broken = reflect::json::parse("{");
            if (!parsed || !numbers || !scalar || broken.has_value() ||
                parsed->root()["id"].as_int64() != 42 ||
                parsed->root()["name"].as_string() != "caf\xC3\xA9" ||
                parsed->root()["values"][std::size_t{1}].as_double() !=
                    2.5 ||
                numbers->root().size() != 10 ||
                scalar->root().as_double() != 100.0) {
              ok.store(false, std::memory_order_relaxed);
              return;
            }
            if (round == 0) {
              // Keep documents from each thread to destroy on another thread.
              held[worker] = std::move(*parsed);
            }
          }
        });
      }
      for (std::thread& worker : workers) {
        worker.join();
      }
      check(ok.load(std::memory_order_relaxed),
            "concurrent tiny parses stay consistent");
      for (const document& doc : held) {
        check_eq(doc.root()["id"].as_int64(), std::int64_t{42});
      }
      held.clear();
      const document after = parse_ok(object_input);
      check_eq(after.root()["nested"]["a"].as_int64(), std::int64_t{1});
    }};


// @test parser.alloc_path.lazy_source_boundaries
[[maybe_unused]] static const registrar test_parser_alloc_lazy_source{
    "parser.alloc_path.lazy_source_boundaries", [] {
      const std::string long_text(1500, 'x');
      const std::string document_text =
          "{\"raw\":\"plain text " + long_text + "\","
          "\"escaped\":\"line\\nquote\\\"slash\\\\tab\\t\","
          "\"unicode\":\"caf\xC3\xA9 \\u20ac\","
          "\"nested\":{\"items\":[1,2.5,true,false,null,\"\",\"tail\"]},"
          "\"empty\":\"\"}";
      const document parsed = parse_ok(document_text);
      check_eq(parsed.root()["raw"].as_string(),
               std::string_view{"plain text " + long_text});
      check_eq(parsed.root()["escaped"].as_string(),
               std::string_view{"line\nquote\"slash\\tab\t"});
      check_eq(parsed.root()["unicode"].as_string(),
               std::string_view{"caf\xC3\xA9 \xE2\x82\xAC"});
      check_eq(parsed.root()["nested"]["items"].size(), std::size_t{7});
      check_eq(parsed.root()["empty"].as_string(), std::string_view{});
      const std::string rendered = reflect::json::stringify(parsed);
      check_eq(reflect::json::stringify(parse_ok(rendered)), rendered);

      for (std::size_t length : {std::size_t{0}, std::size_t{1},
                                 std::size_t{2}, std::size_t{7},
                                 std::size_t{8}, std::size_t{63},
                                 std::size_t{64}, std::size_t{65},
                                 std::size_t{1023}, std::size_t{1024},
                                 std::size_t{1025}, std::size_t{2048}}) {
        std::string text;
        std::string decoded;
        text.reserve(length + 32);
        decoded.reserve(length);
        text += "{\"k";
        text += std::to_string(length);
        text += "\":\"";
        for (std::size_t i = 0; i < length; ++i) {
          if (i % 31 == 0 && i + 1 < length) {
            text += "\\\"";
            decoded.push_back('"');
            ++i;
          } else if (i % 47 == 0) {
            text += "\\\\";
            decoded.push_back('\\');
          } else {
            const char c = static_cast<char>('a' + (i % 26));
            text.push_back(c);
            decoded.push_back(c);
          }
        }
        text += "\",\"kind\":";
        text += std::to_string(static_cast<int>(length));
        text.push_back('}');
        const document doc = parse_ok(text);
        const auto key = "k" + std::to_string(length);
        check(doc.root().key_at(0) == std::string_view{key},
              "lazy source key preserved");
        check_eq(doc.root()[std::string_view{key}].as_string(),
                 std::string_view{decoded});
        check_eq(doc.root()["kind"].as_int64(),
                 static_cast<std::int64_t>(length));
        auto copied = reflect::json::parse(std::string{text});
        check(copied.has_value(), "lazy source copied parse");
        if (copied) {
          check_eq(reflect::json::stringify(*copied),
                   reflect::json::stringify(doc));
        }

        std::string backing = text + " \tTRAILING";
        const std::string_view slice{backing.data(), text.size()};
        auto sliced = reflect::json::parse(slice);
        check(sliced.has_value(), "sliced lazy source parses");
        if (sliced) {
          check_eq(reflect::json::stringify(*sliced),
                   reflect::json::stringify(doc));
        }
        check_eq(backing.substr(text.size()),
                 std::string_view{" \tTRAILING"});
        backing[0] = '{';
      }

      std::string raw_input = "{\"s\":\"";
      std::string raw_decoded;
      for (std::size_t i = 0; i < 512; ++i) {
        if (i % 9 == 0) {
          raw_input += "\\n";
          raw_decoded.push_back('\n');
        } else {
          raw_input += "abcdefghij";
          raw_decoded += "abcdefghij";
        }
      }
      raw_input += "\"}";
      for (int repeat = 0; repeat < 16; ++repeat) {
        const document doc = parse_ok(raw_input);
        check_eq(doc.root()["s"].as_string(),
                 std::string_view{raw_decoded});
        const std::string again = reflect::json::stringify(doc);
        check(again.find("\\n") != std::string::npos,
              "lazy source escapes retained");
        check_eq(parse_ok(again).root()["s"].as_string(),
                 doc.root()["s"].as_string());
      }

      for (std::size_t pad : {std::size_t{0}, std::size_t{1},
                              std::size_t{7}, std::size_t{64}}) {
        std::string scalar(pad, ' ');
        scalar += "\"raw\\\"value\"";
        const document raw_doc = parse_ok(scalar);
        check_eq(raw_doc.root().as_string(),
                 std::string_view{"raw\"value"});
        std::string number(pad, ' ');
        number += "12345.5e1";
        const document num_doc = parse_ok(number);
        check_eq(num_doc.root().as_double(), 123455.0);
      }
    }};



// @test parser.misc.parse_into_reuse_invalidates_handles
[[maybe_unused]] static const registrar test_parser_misc_parse_into_reuse_invalidates{
    "parser.misc.parse_into_reuse_invalidates_handles", [] {
      document slot;
      auto first = reflect::json::parser::parse_into(
          slot, std::string_view{R"({"name":"first","items":[1,2]})"});
      check(first.has_value(), "initial parse_into succeeds");
      const value stale_name = slot.root()["name"];
      const value stale_items = slot.root()["items"];
      const reflect::engine::array_view stale_elements =
          stale_items.elements();
      const reflect::engine::object_view stale_members =
          slot.root().members();
      const reflect::engine::member_view stale_member =
          *stale_members.begin();
      const std::string_view stale_slice = stale_name.as_string();

      const std::string second =
          R"({"name":"second replacement value with additional bytes","items":[9,8,7,6,5]})";
      auto replacement =
          reflect::json::parser::parse_into(slot, std::string_view{second});
      check(replacement.has_value(), "replacement parse_into succeeds");
      check(!stale_name.valid(), "reused slot value handle invalidated");
      check_eq(stale_name.type(), reflect::engine::kind::null_value);
      check_eq(stale_name.as_string(), std::string_view{});
      check_eq(stale_name.get_string().error().code,
               reflect::engine::error_code::type_mismatch);
      check(!stale_items.valid(), "reused slot container handle invalidated");
      check(stale_elements.empty(), "reused slot array view empty");
      check_eq(stale_elements.size(), std::size_t{0});
      check(stale_elements.begin() == stale_elements.end(),
            "reused slot array view iterators equal");
      check(stale_members.empty(), "reused slot object view empty");
      check_eq(stale_members.size(), std::size_t{0});
      check(stale_members.begin() == stale_members.end(),
            "reused slot object view iterators equal");
      check(!stale_member.value.valid(), "reused slot member value invalid");
      (void)stale_slice;

      check_eq(slot.root()["name"].as_string(),
               std::string_view{"second replacement value with additional bytes"});
      check_eq(slot.root()["items"].size(), std::size_t{5});
      check_eq(slot.root()["items"][4].as_int64(), std::int64_t{5});
      const value fresh = slot.root()["name"];
      check(fresh.valid(), "fresh handle after reuse is valid");
      check_eq(fresh.as_string(),
               std::string_view{"second replacement value with additional bytes"});

      document borrowed_slot;
      std::string borrowed_first =
          R"({"text":"borrowed one","values":[1,2]})";
      auto borrowed_initial = reflect::json::parser::parse_into_borrowed(
          borrowed_slot, std::string_view{borrowed_first});
      check(borrowed_initial.has_value(),
            "initial parse_into_borrowed succeeds");
      const value stale_borrowed_text = borrowed_slot.root()["text"];
      const std::string_view stale_borrowed_slice =
          stale_borrowed_text.as_string();
      const reflect::engine::array_view stale_borrowed_values =
          borrowed_slot.root()["values"].elements();
      check(stale_borrowed_slice.data() >= borrowed_first.data() &&
                stale_borrowed_slice.data() <
                    borrowed_first.data() + borrowed_first.size(),
            "initial borrowed view aliases caller input");

      std::string borrowed_second =
          R"({"text":"borrowed two","values":[3,4,5,6]})";
      auto borrowed_reused = reflect::json::parser::parse_into_borrowed(
          borrowed_slot, std::string_view{borrowed_second});
      check(borrowed_reused.has_value(),
            "reused parse_into_borrowed succeeds");
      check(!stale_borrowed_text.valid(),
            "borrowed reuse invalidates prior handle");
      check(stale_borrowed_values.empty(),
            "borrowed reuse invalidates prior array view");
      (void)stale_borrowed_slice;
      const value fresh_borrowed = borrowed_slot.root()["text"];
      const std::string_view fresh_borrowed_slice =
          fresh_borrowed.as_string();
      check(fresh_borrowed.valid(), "fresh borrowed handle is valid");
      check_eq(fresh_borrowed_slice, std::string_view{"borrowed two"});
      check(fresh_borrowed_slice.data() >= borrowed_second.data() &&
                fresh_borrowed_slice.data() <
                    borrowed_second.data() + borrowed_second.size(),
            "fresh borrowed view aliases new caller input");
      check_eq(borrowed_slot.root()["values"].size(), std::size_t{4});

      document borrowed_moved{std::move(borrowed_slot)};
      check(borrowed_slot.empty(), "moved-from borrowed slot is empty");
      check(!borrowed_slot.root().valid(),
            "moved-from borrowed slot root invalid");
      check(fresh_borrowed.valid(), "borrowed handle follows move");
      check_eq(fresh_borrowed.as_string(),
               std::string_view{"borrowed two"});
      check_eq(fresh_borrowed_slice.data(), borrowed_second.data() + 9);
      check_eq(borrowed_moved.root()["text"].as_string(),
               std::string_view{"borrowed two"});
    }};

// @test parser.misc.parse_into_failure_invalidates_handles_safely
[[maybe_unused]] static const registrar test_parser_misc_parse_into_failure_invalidates{
    "parser.misc.parse_into_failure_invalidates_handles_safely", [] {
      document slot;
      auto initial = reflect::json::parser::parse_into(
          slot, std::string_view{R"({"keep":"value"})"});
      check(initial.has_value(), "setup parse_into succeeds");
      const value stale = slot.root()["keep"];
      const reflect::engine::object_view stale_members =
          slot.root().members();
      const std::string_view stale_slice = stale.as_string();

      auto failed = reflect::json::parser::parse_into(
          slot, std::string_view{R"({"broken":)"});
      check(!failed.has_value(), "malformed parse_into returns error");
      check(slot.empty(), "failed parse_into leaves empty slot");
      check_eq(slot.node_count(), std::size_t{0});
      check(!stale.valid(), "failed parse_into invalidates prior handle");
      check_eq(stale.type(), reflect::engine::kind::null_value);
      check_eq(stale.as_string(), std::string_view{});
      check(stale_members.empty(), "failed parse_into invalidates views");
      (void)stale_slice;

      auto recovered = reflect::json::parser::parse_into(
          slot, std::string_view{R"({"ok":true})"});
      check(recovered.has_value(), "parse_into recovers after failure");
      check(!stale.valid(), "prior handle stays invalid after recovery");
      check(slot.root()["ok"].as_bool(), "recovered document has new root");

      document borrowed_slot;
      std::string borrowed_input = R"({"keep":"borrowed"})";
      auto borrowed = reflect::json::parser::parse_into_borrowed(
          borrowed_slot, std::string_view{borrowed_input});
      check(borrowed.has_value(), "borrowed setup succeeds");
      const value stale_borrowed = borrowed_slot.root()["keep"];
      auto borrowed_failed = reflect::json::parser::parse_into_borrowed(
          borrowed_slot, std::string_view{R"({"broken":)"});
      check(!borrowed_failed.has_value(),
            "malformed parse_into_borrowed returns error");
      check(borrowed_slot.empty(),
            "failed parse_into_borrowed leaves empty slot");
      check(!stale_borrowed.valid(),
            "failed borrowed reuse invalidates prior handle");
      check_eq(stale_borrowed.as_string(), std::string_view{});
    }};

}  // namespace
