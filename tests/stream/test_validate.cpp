#include <cstddef>
#include <initializer_list>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::canonical;
using reflect::json::canonical_options;
using reflect::json::conflict_policy;
using reflect::json::digest;
using reflect::json::fingerprint;
using reflect::json::is_valid;
using reflect::json::is_valid_many;
using reflect::json::merge;
using reflect::json::merge_options;
using reflect::json::minify;
using reflect::json::pretty;
using reflect::json::pretty_options;
using reflect::json::prune;
using reflect::json::prune_options;
using reflect::json::shape;
using reflect::json::stream_format;
using reflect::json::stream_options;
using reflect::json::validate;
using reflect::json::validate_many;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string string_ok(reflect::engine::result<std::string> value,
                      std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return std::move(*value);
}

std::uint64_t count_ok(reflect::engine::result<std::size_t> value,
                       std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return static_cast<std::uint64_t>(*value);
}

digest digest_ok(reflect::engine::result<digest> value, std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return *value;
}

void expect_validate_error(const reflect::engine::result<void>& value,
                           std::size_t offset, error_code code,
                           std::uint32_t line, std::uint32_t column,
                           std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const error& got = value.error();
  if (got.offset != offset || got.code != code || got.line != line ||
      got.column != column || std::string_view{got.message} != message) {
    fail(std::string{what} + " wrong error: got offset=" +
         std::to_string(got.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(got.code)) + " line=" +
         std::to_string(got.line) + " column=" + std::to_string(got.column) +
         " message=" + quote(got.message) + " expected offset=" +
         std::to_string(offset) + " code=" +
         std::to_string(static_cast<unsigned int>(code)) + " line=" +
         std::to_string(line) + " column=" + std::to_string(column) +
         " message=" + quote(message));
  }
}

void expect_string_error(const reflect::engine::result<std::string>& value,
                         std::size_t offset, error_code code,
                         std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " + quote(*value));
  }
  const error& got = value.error();
  if (got.offset != offset || got.code != code ||
      std::string_view{got.message} != message) {
    fail(std::string{what} + " wrong error: got offset=" +
         std::to_string(got.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(got.code)) + " message=" +
         quote(got.message) + " expected offset=" + std::to_string(offset) +
         " code=" + std::to_string(static_cast<unsigned int>(code)) +
         " message=" + quote(message));
  }
}

void expect_validate_many_error(
    const reflect::engine::result<std::size_t>& value, std::size_t offset,
    error_code code, std::uint32_t line, std::uint32_t column,
    std::string_view path, std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with count " +
         std::to_string(*value));
  }
  const error& got = value.error();
  if (got.offset != offset || got.code != code || got.line != line ||
      got.column != column || std::string_view{got.path} != path ||
      std::string_view{got.message} != message) {
    fail(std::string{what} + " wrong error: got offset=" +
         std::to_string(got.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(got.code)) + " line=" +
         std::to_string(got.line) + " column=" + std::to_string(got.column) +
         " path=" + std::string{got.path} + " message=" + quote(got.message) +
         " expected offset=" + std::to_string(offset) + " code=" +
         std::to_string(static_cast<unsigned int>(code)) + " line=" +
         std::to_string(line) + " column=" + std::to_string(column) +
         " path=" + std::string{path} + " message=" + quote(message));
  }
}

}  // namespace

// @test validate.scalars_and_containers
[[maybe_unused]] static const registrar test_validate_scalars_and_containers{
    "validate.scalars_and_containers", [] {
      const std::string_view valid[] = {
          "null",
          "true",
          "false",
          "0",
          "-0",
          "42",
          "-42",
          "3.14",
          "1e10",
          "-1.5E+2",
          "\"hello\"",
          "\"\"",
          "\"a\\nb\\t\\\"c\\\"\"",
          "\"\\u0041\\u00e9\"",
          "[]",
          "{}",
          "[1,2,3]",
          "{\"a\":1,\"b\":[true,null,\"x\"]}",
          "  {\n \"a\" : [ 1 , 2 ] \n}\n",
          "[[[[[[[[[[1]]]]]]]]]]",
      };
      for (const std::string_view input : valid) {
        auto result = validate(input);
        if (!result) {
          fail("valid input rejected: " + quote(input) + " error " +
               reflect::test::describe(result.error()));
        }
        check(is_valid(input), "is_valid agrees on valid input");
      }
      check(validate(R"( { "nested": { "a": [1, {"b": null}], "c": "}" } } )")
                .has_value(),
            "nested valid");
      check(is_valid(R"({"a":1})"), "object valid");
      check(is_valid("[]"), "empty array valid");
      check(is_valid("\"text\""), "string valid");
    }};

// @test validate.empty_and_whitespace
[[maybe_unused]] static const registrar test_validate_empty_and_whitespace{
    "validate.empty_and_whitespace", [] {
      expect_validate_error(validate(""), 0, error_code::unexpected_eof, 1, 1,
                            "unexpected end of input", "empty input");
      expect_validate_error(validate("   "), 3, error_code::unexpected_eof, 1,
                            4, "unexpected end of input",
                            "whitespace only input");
      expect_validate_error(validate("\n\t\r"), 3, error_code::unexpected_eof,
                            2, 3, "unexpected end of input",
                            "mixed whitespace only input");
      check(!is_valid(""), "empty is invalid");
      check(!is_valid(" \t\r\n"), "whitespace is invalid");
      check(is_valid(" null "), "leading/trailing ws valid");
      check(is_valid("\r\n\t[1]\r\n"), "crlf ws valid");
      std::string bom = "\xEF\xBB\xBF" "1";
      expect_validate_error(validate(bom), 0, error_code::syntax, 1, 1,
                            "unexpected non-ASCII byte outside string",
                            "BOM rejected");
      std::string control = "1";
      control.insert(control.begin(), '\x01');
      expect_validate_error(validate(control), 0, error_code::syntax, 1, 1,
                            "invalid control character", "control outside");
      std::string form_feed = "\x0C";
      expect_validate_error(validate(form_feed), 0, error_code::syntax, 1, 1,
                            "invalid control character",
                            "form feed not JSON whitespace");
    }};

// @test validate.syntax_errors
[[maybe_unused]] static const registrar test_validate_syntax_errors{
    "validate.syntax_errors", [] {
      expect_validate_error(validate("[1,]"), 3, error_code::syntax, 1, 4,
                            "trailing comma in array", "array trailing comma");
      expect_validate_error(validate("{\"a\":1,}"), 7, error_code::syntax, 1,
                            8, "trailing comma in object",
                            "object trailing comma");
      expect_validate_error(validate("{\"a\" 1}"), 5, error_code::syntax, 1, 6,
                            "expected ':' after object key",
                            "missing colon");
      expect_validate_error(validate("{\"a\":}"), 5, error_code::syntax, 1, 6,
                            "unexpected token", "missing value");
      expect_validate_error(validate("[1 2]"), 3, error_code::syntax, 1, 4,
                            "expected ',' or ']' in array",
                            "array missing comma");
      expect_validate_error(validate("{\"a\":1 \"b\":2}"), 7,
                            error_code::syntax, 1, 8,
                            "expected ',' or '}' in object",
                            "object missing comma");
      expect_validate_error(validate("1 2"), 2, error_code::trailing_data, 1, 3,
                            "trailing data after JSON value",
                            "trailing scalar");
      expect_validate_error(validate("{} []"), 3, error_code::trailing_data, 1,
                            4, "trailing data after JSON value",
                            "trailing container");
      expect_validate_error(validate("{\"a\":1}\n{\"b\":2}"), 8,
                            error_code::trailing_data, 2, 1,
                            "trailing data after JSON value",
                            "trailing multiline object");
      expect_validate_error(validate("]"), 0, error_code::syntax, 1, 1,
                            "unexpected token", "stray bracket");
      expect_validate_error(validate("{"), 1, error_code::unexpected_eof, 1, 2,
                            "unexpected end of input in object",
                            "unclosed object");
      expect_validate_error(validate("[1,2"), 4, error_code::unexpected_eof, 1,
                            5, "unexpected end of input in array",
                            "unclosed array");
      expect_validate_error(validate("\"abc"), 0, error_code::invalid_string,
                            1, 1, "unterminated string", "unterminated string");
      expect_validate_error(validate("{\n  \"a\": [1,]\n}"), 12,
                            error_code::syntax, 2, 11,
                            "trailing comma in array", "multiline diagnostics");
    }};

// @test validate.strings_and_escapes
[[maybe_unused]] static const registrar test_validate_strings_and_escapes{
    "validate.strings_and_escapes", [] {
      const std::string_view valid[] = {
          R"("quote \" slash \\ solidus \/")",
          R"("\b\f\n\r\t")",
          R"("\u0000\u001f\u0020")",
          R"("\u0041\u00e9\u20ac")",
          R"("\uD83D\uDE00")",
          "\"\xC3\xA9\"",
          "\"\xF0\x9F\x98\x80\"",
      };
      for (const std::string_view input : valid) {
        check(is_valid(input), "valid string accepted: " + std::string{input});
      }
      expect_validate_error(validate(R"("a\q")"), 2, error_code::invalid_escape,
                            1, 3, "invalid escape sequence", "bad escape");
      expect_validate_error(validate(R"("\uZZZZ")"), 3,
                            error_code::invalid_escape, 1, 4,
                            "invalid hex digit in \\u escape", "bad hex");
      expect_validate_error(validate(R"("\u12")"), 3,
                            error_code::invalid_escape, 1, 4,
                            "incomplete \\u escape", "short unicode escape");
      expect_validate_error(validate(R"("\uD800")"), 1,
                            error_code::invalid_escape, 1, 2,
                            "missing low surrogate in \\u escape",
                            "missing low surrogate");
      expect_validate_error(validate(R"("\uD800x")"), 1,
                            error_code::invalid_escape, 1, 2,
                            "missing low surrogate in \\u escape",
                            "missing low surrogate before x");
      expect_validate_error(validate(R"("\uDC00")"), 1,
                            error_code::invalid_escape, 1, 2,
                            "unexpected low surrogate in \\u escape",
                            "lone low surrogate");
      expect_validate_error(validate(R"("\uD800\u0041")"), 1,
                            error_code::invalid_escape, 1, 2,
                            "invalid low surrogate in \\u escape",
                            "bad low surrogate");
      std::string control = "\"a";
      control.push_back('\x01');
      control.push_back('"');
      expect_validate_error(validate(control), 2, error_code::invalid_string,
                            1, 3, "invalid control character in string",
                            "raw control in string");
      std::string newline = "\"a\nb\"";
      expect_validate_error(validate(newline), 2, error_code::invalid_string,
                            1, 3, "invalid control character in string",
                            "raw newline in string");
      std::string invalid_utf8 = "\"a";
      invalid_utf8.push_back(static_cast<char>(0xC3));
      invalid_utf8.push_back(static_cast<char>(0x28));
      invalid_utf8.push_back('"');
      expect_validate_error(validate(invalid_utf8), 2,
                            error_code::invalid_utf8, 1, 3,
                            "invalid UTF-8 sequence", "invalid utf8 sequence");
      std::string lone_continuation = "\"";
      lone_continuation.push_back(static_cast<char>(0x80));
      lone_continuation.push_back('"');
      expect_validate_error(validate(lone_continuation), 1,
                            error_code::invalid_utf8, 1, 2,
                            "invalid UTF-8 sequence", "lone continuation");
      std::string overlong = "\"";
      overlong.push_back(static_cast<char>(0xC0));
      overlong.push_back(static_cast<char>(0xAF));
      overlong.push_back('"');
      expect_validate_error(validate(overlong), 1, error_code::invalid_utf8,
                            1, 2, "invalid UTF-8 sequence", "overlong sequence");
    }};

// @test validate.numbers
[[maybe_unused]] static const registrar test_validate_numbers{
    "validate.numbers", [] {
      const std::string_view valid[] = {
          "0", "-0", "1", "-1", "2147483648", "9223372036854775808",
          "1.0", "1.25", "-0.5", "1e0", "1E10", "1e+10", "1e-10",
          "-1.5E+2", "0e0", "1e999999",
      };
      for (const std::string_view input : valid) {
        check(is_valid(input), "valid number accepted: " + std::string{input});
      }
      expect_validate_error(validate("01"), 1, error_code::invalid_number, 1, 2,
                            "invalid number: leading zero", "leading zero");
      expect_validate_error(validate("-01"), 2, error_code::invalid_number, 1, 3,
                            "invalid number: leading zero", "negative leading zero");
      expect_validate_error(validate("1."), 2, error_code::invalid_number, 1, 3,
                            "invalid number: expected fraction digit",
                            "missing fraction");
      expect_validate_error(validate("1e"), 2, error_code::invalid_number, 1, 3,
                            "invalid number: expected exponent digit",
                            "missing exponent");
      expect_validate_error(validate("1e+"), 3, error_code::invalid_number, 1, 4,
                            "invalid number: expected exponent digit",
                            "missing signed exponent");
      expect_validate_error(validate(".1"), 0, error_code::invalid_number, 1, 1,
                            "invalid number", "leading dot");
      expect_validate_error(validate("+1"), 0, error_code::invalid_number, 1, 1,
                            "invalid number", "leading plus");
      expect_validate_error(validate("-"), 1, error_code::invalid_number, 1, 2,
                            "invalid number", "bare sign");
      expect_validate_error(validate("1true"), 1, error_code::invalid_number, 1,
                            2, "invalid number", "digits attached to letters");
      expect_validate_error(validate("tru"), 0, error_code::invalid_literal, 1,
                            1, "invalid literal", "bad literal");
      expect_validate_error(validate("falsex"), 0, error_code::invalid_literal,
                            1, 1, "invalid literal", "bad false literal");
    }};

// @test validate.max_depth
[[maybe_unused]] static const registrar test_validate_max_depth{
    "validate.max_depth", [] {
      parse_options options;
      options.max_depth = 2;
      check(validate("[[1]]", options).has_value(), "depth 2 allowed");
      expect_validate_error(validate("[[[1]]]", options), 2,
                            error_code::max_depth, 1, 3,
                            "maximum nesting depth exceeded",
                            "depth 3 rejected");
      options.max_depth = 0;
      expect_validate_error(validate("[]", options), 0, error_code::max_depth,
                            1, 1, "maximum nesting depth exceeded",
                            "depth 0 rejects array");
      check(validate("1", options).has_value(), "scalar no depth");
      options.max_depth = 1;
      check(validate("{\"a\":1}", options).has_value(), "object depth 1");
      check(validate("[{\"a\":[]}]", parse_options{}).has_value(),
            "default depth handles nesting");
      parse_options huge;
      huge.max_depth = static_cast<std::size_t>(-1);
      check(is_valid("[[[1]]]", huge), "huge depth clamps and accepts");
      std::string closed_4096(4096, '[');
      closed_4096.append(4096, ']');
      parse_options maxed;
      maxed.max_depth = 4096;
      check(validate(closed_4096, maxed).has_value(),
            "hard_max_depth 4096 accepted by validate");
      const std::string open_4097(4097, '[');
      auto over_4096 = validate(open_4097, maxed);
      expect_validate_error(over_4096, 4096, error_code::max_depth, 1, 4097,
                            "maximum nesting depth exceeded",
                            "hard_max_depth 4097 rejected by validate");
    }};

// @test validate.options
[[maybe_unused]] static const registrar test_validate_options{
    "validate.options", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      check(validate("1 2", trailing).has_value(), "scalar trailing allowed");
      check(validate("{} []", trailing).has_value(),
            "container trailing allowed");
      check(validate("truex", trailing).has_value(),
            "attached true prefix allowed");
      check(!validate("1 2").has_value(), "trailing rejected by default");

      parse_options utf8;
      utf8.validate_utf8 = false;
      std::string raw_invalid = "\"";
      raw_invalid.push_back(static_cast<char>(0xFF));
      raw_invalid.push_back('"');
      check(!validate(raw_invalid).has_value(), "utf8 rejected by default");
      check(validate(raw_invalid, utf8).has_value(),
            "utf8 disabled accepts bytes");
      expect_validate_error(validate(R"("\uD800")", utf8), 1,
                            error_code::invalid_escape, 1, 2,
                            "missing low surrogate in \\u escape",
                            "utf8 disabled still checks escapes");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_validate_error(validate(R"({"a":1,"a":2})", reject), 7,
                            error_code::duplicate_key, 1, 8,
                            "duplicate object key", "duplicate reject");
      expect_validate_error(validate(R"({"a":1,"\u0061":2})", reject), 7,
                            error_code::duplicate_key, 1, 8,
                            "duplicate object key", "escaped duplicate reject");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      check(validate(R"({"a":1,"a":2})", first).has_value(),
            "first wins valid");
      check(validate(R"({"a":1,"a":2})", last).has_value(),
            "last wins valid");
      check(is_valid(R"({"a":1,"a":2})", reject) == false,
            "is_valid honors options");
      check(is_valid("1 2", trailing), "is_valid honors trailing option");
    }};

// @test validate.is_valid
[[maybe_unused]] static const registrar test_validate_is_valid{
    "validate.is_valid", [] {
      check(is_valid("{\"a\":1}"), "valid object");
      check(!is_valid("{\"a\":}"), "invalid object");
      check(is_valid("  [1,2,3]  "), "padded array");
      check(!is_valid("[1,]"), "trailing comma invalid");
      check(is_valid("\"\\u00e9\""), "escaped unicode valid");
      check(!is_valid("\"\\u00e9"), "unterminated valid escape invalid");
      check(is_valid("null"), "null valid");
      check(!is_valid("nul"), "short null invalid");
      check(!is_valid("0x10"), "hex number invalid");
      check(is_valid("-12.5e-3"), "scientific valid");
      check(!is_valid("--1"), "double minus invalid");
      check(!is_valid("[] []"), "two documents invalid single validate");
      parse_options trailing;
      trailing.allow_trailing = true;
      check(is_valid("[] []", trailing), "single validate trailing option");
    }};

// @test validate.diagnostics_format
[[maybe_unused]] static const registrar test_validate_diagnostics_format{
    "validate.diagnostics_format", [] {
      const std::string input = "{\n  \"name\": \"ok\",\n  \"age\":\n}";
      auto result = validate(input);
      check(!result, "multiline malformed rejected");
      const error& problem = result.error();
      check_eq(problem.offset, std::size_t{27});
      check_eq(problem.code, error_code::syntax);
      check_eq(problem.line, std::uint32_t{4});
      check_eq(problem.column, std::uint32_t{1});
      check_eq(std::string_view{problem.message}, "unexpected token");
      check(problem.path.empty(), "single validate has no path");
      const std::string rendered = reflect::engine::format_error(input, problem);
      check(rendered.find("line 4") != std::string::npos, "line rendered");
      check(rendered.find("column 1") != std::string::npos, "column rendered");
      check(rendered.find("byte 27") != std::string::npos, "offset rendered");
      check(rendered.find("unexpected token") != std::string::npos,
            "message rendered");
      check(rendered.find("^") != std::string::npos, "caret rendered");

      const std::string bad_utf8_input = "[\n  \"";
      std::string bad_utf8 = bad_utf8_input;
      bad_utf8.push_back(static_cast<char>(0xC0));
      bad_utf8.push_back(static_cast<char>(0x80));
      bad_utf8.push_back('"');
      bad_utf8.push_back('\n');
      bad_utf8.push_back(']');
      auto utf8_result = validate(bad_utf8);
      check(!utf8_result, "bad utf8 rejected");
      check_eq(utf8_result.error().line, std::uint32_t{2});
      check_eq(utf8_result.error().column, std::uint32_t{4});
      check_eq(utf8_result.error().offset, std::size_t{5});
      check_eq(utf8_result.error().code, error_code::invalid_utf8);
      check_eq(std::string_view{utf8_result.error().message},
               "invalid UTF-8 sequence");
    }};

// @test validate.many.whitespace
[[maybe_unused]] static const registrar test_validate_many_whitespace{
    "validate.many.whitespace", [] {
      const std::string input =
          "{\"a\":1}\n{\"b\":2}\n[1,2]\n\"x\"\n";
      check_eq(count_ok(validate_many(input), "validate_many"), 4U);
      check_eq(count_ok(validate_many(""), "validate empty"), 0U);
      check_eq(count_ok(validate_many(" \t\r\n"), "validate ws"), 0U);
      check_eq(count_ok(validate_many("1 2 3"), "validate scalars"), 3U);
      check(is_valid_many(input), "is_valid_many valid");
      check(is_valid_many(""), "is_valid_many empty");
      check(is_valid_many(" 1 \n 2 "), "is_valid_many scalars");

      expect_validate_many_error(validate_many("{\"a\":1}\n{\"b\":}\n"), 13,
                                 error_code::syntax, 2, 6, "/1",
                                 "unexpected token", "many second malformed");
      expect_validate_many_error(validate_many("1\n2\n1true\n"), 5,
                                 error_code::invalid_number, 3, 2, "/2",
                                 "invalid number", "many third malformed");
      expect_validate_many_error(validate_many("{}x"), 2, error_code::syntax,
                                 1, 3, "/1",
                                 "expected whitespace between JSON values",
                                 "many adjacent values");
      expect_validate_many_error(validate_many("1 , 2"), 2,
                                 error_code::syntax, 1, 3, "/1",
                                 "expected JSON value",
                                 "many comma not separator");
      check(!is_valid_many("1 2 x"), "is_valid_many malformed");
      check(!is_valid_many("{}x"), "is_valid_many adjacent");
    }};

// @test validate.many.formats
[[maybe_unused]] static const registrar test_validate_many_formats{
    "validate.many.formats", [] {
      check_eq(count_ok(validate_many("1, 2, 3", stream_format::comma_delimited),
                        "comma many"),
               3U);
      expect_validate_many_error(
          validate_many("1,2,", stream_format::comma_delimited), 4,
          error_code::unexpected_eof, 1, 5, "/2",
          "unexpected end of input after ','", "comma trailing");
      check_eq(count_ok(validate_many("1\n2\n3", stream_format::newline_delimited),
                        "newline many"),
               3U);
      expect_validate_many_error(
          validate_many("1 2\n", stream_format::newline_delimited), 2,
          error_code::syntax, 1, 3, "/1",
          "expected newline after JSON value", "newline same line");
      check_eq(
          count_ok(validate_many("[1,{\"a\":2},\"x\"]",
                                 stream_format::comma_delimited_array),
                   "array many"),
          3U);
      check_eq(
          count_ok(validate_many("[]", stream_format::comma_delimited_array),
                   "empty array many"),
          0U);
      expect_validate_many_error(
          validate_many("[1,]", stream_format::comma_delimited_array), 3,
          error_code::syntax, 1, 4, "/1",
          "trailing comma in comma_delimited_array stream", "array trailing");
      check_eq(
          count_ok(validate_many("\x1e" "1\n\x1e" "{\"a\":2}\n",
                                 stream_format::json_sequence),
                   "sequence many"),
          2U);
      expect_validate_many_error(
          validate_many("1", stream_format::json_sequence), 0,
          error_code::syntax, 1, 1, "/0",
          "expected record separator (0x1E) before JSON text",
          "sequence missing prefix");

      stream_options comma;
      comma.format = stream_format::comma_delimited;
      check_eq(count_ok(validate_many("4,5", comma), "comma options"), 2U);
      check(is_valid_many("4,5", comma), "is_valid_many comma options");
      check(is_valid_many("4,5", stream_format::comma_delimited),
            "is_valid_many comma format");
      check(!is_valid_many("4,", comma), "is_valid_many comma trailing");
      check(!is_valid_many("4,", stream_format::comma_delimited),
            "is_valid_many comma format trailing");
    }};

// @test validate.many.options
[[maybe_unused]] static const registrar test_validate_many_options{
    "validate.many.options", [] {
      parse_options depth;
      depth.max_depth = 1;
      stream_options options;
      options.value_options = depth;
      const std::string input = "[]\n[1]\n[[2]]\n";
      expect_validate_many_error(validate_many(input, options), 8,
                                 error_code::max_depth, 3, 2, "/2",
                                 "maximum nesting depth exceeded",
                                 "many depth option");
      check_eq(count_ok(validate_many("[]\n[1]\n", options), "many shallow"),
               2U);

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      options.value_options = reject;
      expect_validate_many_error(
          validate_many("{\"a\":1,\"a\":2}\n{\"b\":3}", options), 7,
          error_code::duplicate_key, 1, 8, "/0", "duplicate object key",
          "many duplicate reject");
      check_eq(count_ok(validate_many("{\"a\":1}\n{\"b\":3}", options),
                        "many unique"),
               2U);

      parse_options no_utf8;
      no_utf8.validate_utf8 = false;
      options.value_options = no_utf8;
      std::string raw = "\"";
      raw.push_back(static_cast<char>(0xFF));
      raw.push_back('"');
      check_eq(count_ok(validate_many(raw, options), "many lenient utf8"), 1U);
      check(!is_valid_many(raw), "many strict utf8 default");
    }};

// @test validate.many.mixed_documents
[[maybe_unused]] static const registrar test_validate_many_mixed_documents{
    "validate.many.mixed_documents", [] {
      const std::string input =
          "{\"id\":1,\"tags\":[\"a\",\"b\"]}\r\n"
          "  [true, false, null]  \r\n"
          "\"escaped \\\"quote\\\" and \\\\ backslash\"\r\n"
          "{\"nested\":{\"numbers\":[0,-1,1.5,1e3]}}\r\n";
      check_eq(count_ok(validate_many(input), "mixed ndjson"), 4U);
      check(is_valid_many(input), "mixed is_valid_many");
      auto malformed = validate_many(input + "{\"bad\":\n}");
      check(!malformed, "mixed trailing malformed rejected");
      if (!malformed) {
        check_eq(malformed.error().code, error_code::syntax);
        check_eq(std::string_view{malformed.error().path}, "/4");
        check_eq(malformed.error().line, std::uint32_t{6});
      }
      check_eq(count_ok(validate_many("null\tfalse\t0\t\"\"", stream_format::whitespace_delimited),
                        "tabs"),
               4U);
      check_eq(count_ok(validate_many("{\"a\":1},{\"b\":2}",
                                      stream_format::comma_delimited),
                        "comma containers"),
               2U);
      check_eq(count_ok(validate_many("[\n1,\n2\n]",
                                      stream_format::comma_delimited_array),
                        "multiline array many"),
               2U);
    }};

// @test validate.wrappers.minify
[[maybe_unused]] static const registrar test_validate_wrappers_minify{
    "validate.wrappers.minify", [] {
      check_eq(string_ok(minify(" { \"a\" : [ 1 , true , null ] } "),
                         "minify wrapper"),
               std::string{"{\"a\":[1,true,null]}"});
      check_eq(string_ok(minify(" 1.0 "), "minify lexeme"),
               std::string{"1.0"});
      check_eq(string_ok(minify(R"(" a  b ")"), "minify string"),
               std::string{R"(" a  b ")"});
      expect_string_error(minify(""), 0, error_code::unexpected_eof,
                          "unexpected end of input", "minify empty error");
      expect_string_error(minify("[1,]"), 3, error_code::syntax,
                          "trailing comma in array", "minify syntax error");
      auto direct = reflect::json::clean::minify(" { \"a\" : 1 } ");
      check(direct.has_value(), "clean minify direct");
      check_eq(string_ok(minify(" { \"a\" : 1 } "), "minify compare"),
               *direct);
    }};

// @test validate.wrappers.pretty
[[maybe_unused]] static const registrar test_validate_wrappers_pretty{
    "validate.wrappers.pretty", [] {
      check_eq(string_ok(pretty(R"({"a":[1,2],"b":{}})"), "pretty wrapper"),
               std::string{"{\n  \"a\": [\n    1,\n    2\n  ],\n  "
                           "\"b\": {}\n}"});
      check_eq(string_ok(pretty("[1,2]"), "pretty array"),
               std::string{"[\n  1,\n  2\n]"});
      check_eq(string_ok(pretty("  true  "), "pretty scalar"),
               std::string{"true"});
      pretty_options options;
      options.indent = 4;
      options.sort_keys = true;
      options.trailing_newline = true;
      check_eq(string_ok(pretty(R"({"b":1,"a":[2]})", options), "pretty opts"),
               std::string{"{\n    \"a\": [\n        2\n    ],\n    "
                           "\"b\": 1\n}\n"});
      expect_string_error(pretty("{"), 1, error_code::unexpected_eof,
                          "unexpected end of input in object",
                          "pretty error");
      auto direct = reflect::json::clean::pretty(R"({"a":1})");
      check(direct.has_value(), "clean pretty direct");
      check_eq(string_ok(pretty(R"({"a":1})"), "pretty compare"), *direct);
    }};

// @test validate.wrappers.canonical
[[maybe_unused]] static const registrar test_validate_wrappers_canonical{
    "validate.wrappers.canonical", [] {
      check_eq(string_ok(canonical(R"({"b":2,"a":1.0})"), "canonical"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(string_ok(canonical(R"({"a":1,"a":2})"), "canonical dedup"),
               std::string{R"({"a":2})"});
      check_eq(string_ok(canonical(R"([ -0.0 , 1e2 , 1.50 ])"),
                         "canonical numbers"),
               std::string{"[0,100,1.5]"});
      canonical_options ascii;
      ascii.ascii_only = true;
      check_eq(string_ok(canonical("\"\xC3\xA9\"", ascii), "canonical ascii"),
               std::string{"\"\\u00e9\""});
      canonical_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_string_error(canonical(R"({"a":1,"a":2})", reject), 7,
                          error_code::duplicate_key, "duplicate object key",
                          "canonical duplicate reject");
      expect_string_error(canonical("1e400"), 0,
                          error_code::number_out_of_range,
                          "number out of range", "canonical overflow");
      const std::string once = string_ok(canonical(R"({"b":[1],"a":2})"),
                                          "canonical once");
      check_eq(string_ok(canonical(once), "canonical idempotent"), once);
    }};

// @test validate.wrappers.prune
[[maybe_unused]] static const registrar test_validate_wrappers_prune{
    "validate.wrappers.prune", [] {
      check_eq(string_ok(prune(R"({"a":null,"b":[],"c":{},"d":1})"),
                         "prune wrapper"),
               std::string{R"({"d":1})"});
      check_eq(string_ok(prune("[null,[],{},1]"), "prune array"),
               std::string{"[1]"});
      prune_options options;
      options.remove_nulls = false;
      check_eq(string_ok(prune(R"({"a":null,"b":[],"c":{}})", options),
                         "prune keep null"),
               std::string{R"({"a":null})"});
      options.remove_nulls = true;
      options.remove_empty_arrays = false;
      options.remove_empty_objects = false;
      check_eq(string_ok(prune(R"({"a":null,"b":[],"c":{}})", options),
                         "prune keep containers"),
               std::string{R"({"b":[],"c":{}})"});
      expect_string_error(prune("["), 1, error_code::unexpected_eof,
                          "unterminated array", "prune error");
    }};

// @test validate.wrappers.merge
[[maybe_unused]] static const registrar test_validate_wrappers_merge{
    "validate.wrappers.merge", [] {
      check_eq(string_ok(merge(R"({"a":1})", R"({"b":2})"), "merge disjoint"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(string_ok(merge(R"({"a":1})", R"({"a":2})"), "merge right"),
               std::string{R"({"a":2})"});
      merge_options left;
      left.policy = conflict_policy::prefer_left;
      check_eq(string_ok(merge(R"({"a":1})", R"({"a":2})", left),
                         "merge left"),
               std::string{R"({"a":1})"});
      merge_options concat;
      concat.policy = conflict_policy::prefer_right;
      concat.concat_arrays = true;
      check_eq(string_ok(merge("[1,2]", "[3]", concat), "merge concat"),
               std::string{"[1,2,3]"});
      merge_options reject;
      reject.policy = conflict_policy::reject;
      auto conflict =
          merge(R"({"a":{"b":1}})", R"({"a":{"b":2}})", reject);
      check(!conflict, "merge reject conflict");
      if (!conflict) {
        check_eq(conflict.error().code, error_code::conflict);
        check_eq(conflict.error().path, std::string{"/a/b"});
        check_eq(conflict.error().message, std::string{"merge conflict"});
      }
      expect_string_error(merge("{", "{}"), 1, error_code::unexpected_eof,
                          "unterminated object", "merge left error");
      expect_string_error(merge("{}", "[1,]"), 3, error_code::syntax,
                          "expected value", "merge right error");
    }};

// @test validate.wrappers.fingerprint
[[maybe_unused]] static const registrar test_validate_wrappers_fingerprint{
    "validate.wrappers.fingerprint", [] {
      const digest zero = digest_ok(fingerprint("0"), "fingerprint zero");
      check_eq(zero.hex(), std::string{"af63ad4c86019caf"});
      const digest padded = digest_ok(
          fingerprint(" { \"a\" : 1 , \"b\" : [ 2 ] } "), "fingerprint padded");
      const digest sorted =
          digest_ok(fingerprint(R"({"b":[2],"a":1})"), "fingerprint sorted");
      check(padded == sorted, "fingerprint invariant to layout/key order");
      const digest integer = digest_ok(fingerprint("1"), "fingerprint int");
      const digest decimal = digest_ok(fingerprint("1.0"), "fingerprint 1.0");
      check(integer == decimal, "fingerprint canonical number equality");
      auto clean_digest = reflect::json::clean::fingerprint("0");
      check(clean_digest.has_value(), "clean fingerprint direct");
      check(zero == *clean_digest, "fingerprint matches clean");
      auto bad = fingerprint("[1,");
      check(!bad.has_value(), "fingerprint malformed");
      if (!bad) {
        check_eq(bad.error().code, error_code::unexpected_eof);
        check_eq(bad.error().offset, std::size_t{3});
      }
      digest alias_digest = zero;
      check_eq(alias_digest.value, zero.value);
    }};

// @test validate.wrappers.shape
[[maybe_unused]] static const registrar test_validate_wrappers_shape{
    "validate.wrappers.shape", [] {
      check_eq(string_ok(shape("null"), "shape null"),
               std::string{R"({"type":"null"})"});
      check_eq(string_ok(shape("1"), "shape integer"),
               std::string{R"({"type":"integer"})"});
      check_eq(string_ok(shape("[1,2.5]"), "shape number widen"),
               std::string{R"({"type":"array","items":{"type":"number"}})"});
      check_eq(string_ok(shape(R"({"b":1,"a":"x"})"), "shape object"),
               std::string{R"({"type":"object","fields":{"a":{"type":"string"},)"
                           R"("b":{"type":"integer"}},"required":["a","b"]})"});
      expect_string_error(shape("{"), 1, error_code::unexpected_eof,
                          "unterminated object", "shape error");
      auto direct = reflect::json::clean::shape(R"({"a":1})");
      check(direct.has_value(), "clean shape direct");
      check_eq(string_ok(shape(R"({"a":1})"), "shape compare"), *direct);
    }};

// @test validate.option_aliases
[[maybe_unused]] static const registrar test_validate_option_aliases{
    "validate.option_aliases", [] {
      static_assert(std::is_same_v<pretty_options,
                                   reflect::json::clean::pretty_options>);
      static_assert(std::is_same_v<canonical_options,
                                   reflect::json::clean::canonical_options>);
      static_assert(std::is_same_v<prune_options,
                                   reflect::json::clean::prune_options>);
      static_assert(std::is_same_v<merge_options,
                                   reflect::json::clean::merge_options>);
      static_assert(std::is_same_v<conflict_policy,
                                   reflect::json::clean::conflict_policy>);
      static_assert(std::is_same_v<digest, reflect::json::clean::digest>);
      static_assert(std::is_same_v<stream_options,
                                   reflect::json::stream::stream_options>);
      static_assert(std::is_same_v<stream_format,
                                   reflect::json::stream::stream_format>);

      pretty_options pretty_opts;
      pretty_opts.indent = 1;
      pretty_opts.sort_keys = true;
      check_eq(string_ok(pretty(R"({"b":1,"a":2})", pretty_opts),
                         "pretty alias options"),
               std::string{"{\n \"a\": 2,\n \"b\": 1\n}"});
      canonical_options canonical_opts;
      canonical_opts.ascii_only = true;
      canonical_opts.duplicates = duplicate_keys::first_wins;
      check_eq(string_ok(canonical(R"({"a":1,"a":2})", canonical_opts),
                         "canonical alias options"),
               std::string{R"({"a":1})"});
      prune_options prune_opts;
      prune_opts.remove_empty_arrays = false;
      check_eq(string_ok(prune(R"({"a":null,"b":[]})", prune_opts),
                         "prune alias options"),
               std::string{R"({"b":[]})"});
      merge_options merge_opts;
      merge_opts.policy = conflict_policy::prefer_left;
      check_eq(string_ok(merge("1", "2", merge_opts), "merge alias options"),
               std::string{"1"});

    }};

// @test validate.consistency
[[maybe_unused]] static const registrar test_validate_consistency{
    "validate.consistency", [] {
      struct sample {
        std::string_view input;
        bool valid;
        error_code expected;
      };
      const sample samples[] = {
          {"null", true, error_code::syntax},
          {"[1,2,3]", true, error_code::syntax},
          {R"({"a":1})", true, error_code::syntax},
          {"", false, error_code::unexpected_eof},
          {"[1,]", false, error_code::syntax},
          {R"({"a":})", false, error_code::syntax},
          {"1 2", false, error_code::trailing_data},
          {"tru", false, error_code::invalid_literal},
          {"01", false, error_code::invalid_number},
          {"\"\\q\"", false, error_code::invalid_escape},
          {"\"abc", false, error_code::invalid_string},
          {"[[[[[1]]]]]", true, error_code::syntax},
      };
      for (const sample& item : samples) {
        const auto result = validate(item.input);
        check_eq(result.has_value(), item.valid);
        check_eq(is_valid(item.input), item.valid);
        if (!item.valid) {
          check_eq(result.error().code, item.expected);
        }
      }
      const std::string valid_input = "{\"a\":[1,2],\"b\":\"x\"}";
      check_eq(count_ok(validate_many(valid_input), "single doc many"), 1U);
      check(is_valid_many(valid_input), "single doc is_valid_many");
    }};

// @test validate.large_inputs
[[maybe_unused]] static const registrar test_validate_large_inputs{
    "validate.large_inputs", [] {
      std::string nested;
      constexpr int depth = 100;
      nested.reserve(static_cast<std::size_t>(depth) * 2 + 1);
      for (int i = 0; i < depth; ++i) {
        nested.push_back('[');
      }
      nested.push_back('1');
      for (int i = 0; i < depth; ++i) {
        nested.push_back(']');
      }
      check(validate(nested).has_value(), "deep 100 arrays valid");
      check(is_valid(nested), "deep 100 is_valid");

      std::string too_deep;
      constexpr int too_deep_depth = 520;
      too_deep.reserve(static_cast<std::size_t>(too_deep_depth) * 2 + 1);
      for (int i = 0; i < too_deep_depth; ++i) {
        too_deep.push_back('[');
      }
      too_deep.push_back('1');
      for (int i = 0; i < too_deep_depth; ++i) {
        too_deep.push_back(']');
      }
      auto deep_result = validate(too_deep);
      check(!deep_result, "deep 520 arrays rejected");
      check_eq(deep_result.error().code, error_code::max_depth);
      check_eq(deep_result.error().line, std::uint32_t{1});

      std::string ndjson;
      constexpr int count = 300;
      for (int i = 0; i < count; ++i) {
        ndjson += "{\"i\":";
        ndjson += std::to_string(i);
        ndjson += ",\"even\":";
        ndjson += ((i % 2) == 0 ? "true" : "false");
        ndjson += "}\n";
      }
      check_eq(count_ok(validate_many(ndjson), "large ndjson"), 300U);
      check(is_valid_many(ndjson), "large ndjson is_valid_many");
      const std::string malformed = ndjson + "{\"bad\":}\n";
      auto many_result = validate_many(malformed);
      check(!many_result, "large ndjson trailing malformed");
      if (!many_result) {
        check_eq(many_result.error().code, error_code::syntax);
        check_eq(many_result.error().line, std::uint32_t{301});
        check_eq(std::string_view{many_result.error().path}, "/300");
        check_eq(std::string_view{many_result.error().message},
                 "unexpected token");
      }
    }};

// @test validate.fast_path.parity
[[maybe_unused]] static const registrar test_validate_fast_path_parity{
    "validate.fast_path.parity", [] {
      const auto same = [](std::string_view input,
                           const parse_options& options,
                           std::string_view what) {
        const auto reference = reflect::json::scanner::build(input, options);
        const auto result = validate(input, options);
        if (reference) {
          if (!result) {
            fail(std::string{what} + " rejected valid input: " +
                 reflect::test::describe(result.error()));
          }
          check(is_valid(input, options), "is_valid agrees on valid input");
          return;
        }
        if (result) {
          fail(std::string{what} + " accepted invalid input");
        }
        const error& expected = reference.error();
        const error& actual = result.error();
        if (actual.offset != expected.offset || actual.code != expected.code ||
            actual.line != expected.line ||
            actual.column != expected.column ||
            std::string_view{actual.message} != expected.message ||
            std::string_view{actual.path} != expected.path) {
          fail(std::string{what} + " diagnostic mismatch: got " +
               reflect::test::describe(actual) + " expected " +
               reflect::test::describe(expected));
        }
        check(!is_valid(input, options), "is_valid agrees on invalid input");
      };

      const std::string_view corpus[] = {
          "",           " ",          "\t\r\n",       "null",
          "true",       "false",      "0",            "-0",
          "01",         "-",          "1.",           "1e",
          "1e+",        "1e-2",       "1.5E+3",       "\"\"",
          "\"abc\"",    "\"abc",      "\"a\\\"b\"",   "\"\\u0041\"",
          "\"\\uD834\\uDD1E\"",        "\"\\uD834\"",  "\"\\uDD1E\"",
          "\"\\uD834x\"",              "\"\\uD834\\u0041\"",
          "\"\\q\"",    "\"a\nb\"",   "\"\\/\\b\\f\\n\\r\\t\"",
          "[]",         "[1,2,3]",    "[1,]",         "[1 2]",
          "{}",         "{\"a\":1}",  "{\"a\":}",     "{\"a\":1,}",
          "{\"a\" 1}",  "{\"a\":1} x", "\"\\u0000\"", "N",
      };
      for (const std::string_view input : corpus) {
        same(input, parse_options{}, "corpus default");
      }

      const std::string invalid_utf8 = [] {
        std::string text = "\"";
        text.push_back(static_cast<char>(0xFF));
        text += "\"";
        return text;
      }();
      same(invalid_utf8, parse_options{}, "invalid utf8 strict");
      parse_options no_utf8;
      no_utf8.validate_utf8 = false;
      same(invalid_utf8, no_utf8, "invalid utf8 lenient");

      parse_options allow;
      allow.allow_trailing = true;
      same("1 2", allow, "allow trailing");
      same("1x", allow, "allow trailing prefix");
      same("[1] junk", allow, "allow trailing container");
      same("{\"a\":1} trailing", allow, "allow trailing object");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      same("{\"a\":1,\"a\":2}", reject, "reject duplicate");
      same("{\"a\":1,\"b\":2}", reject, "reject unique");
      same("{\"a\":1}\n{\"a\":2}", reject, "reject second");

      parse_options shallow;
      shallow.max_depth = 2;
      same("[[1]]", shallow, "depth ok");
      same("[[[1]]]", shallow, "depth exceeded");
      same("{\"a\":{\"b\":1}}", shallow, "object depth ok");
      same("{\"a\":{\"b\":{}}}", shallow, "object depth exceeded");

      const std::string document =
          "{\"a\":[1,-2.5e+3,true,false,null,\"x\\n\\u00e9\","
          "{\"b\":[]}],\"c\":\"tail\"}";
      for (std::size_t length = 0; length <= document.size(); ++length) {
        same(std::string_view{document}.substr(0, length), parse_options{},
             "prefix");
      }

      std::string big = "[";
      for (int i = 0; i < 1200; ++i) {
        if (i != 0) {
          big.push_back(',');
        }
        big += "{\"i\":";
        big += std::to_string(i);
        big += ",\"s\":\"abcdefghij\"}";
      }
      big.push_back(']');
      same(big, parse_options{}, "large valid");
      same(std::string_view{big}.substr(0, big.size() - 1), parse_options{},
           "large truncated");
      same(std::string{big} + "x", parse_options{}, "large trailing");
      same("[]", parse_options{}, "small after large");

      for (int i = 0; i < 120; ++i) {
        std::string valid = "{\"i\":";
        valid += std::to_string(i);
        valid += ",\"s\":\"";
        valid.append(static_cast<std::size_t>((i * 37) % 300), 'a');
        valid += "\"}";
        same(valid, parse_options{}, "reuse valid");
        same(std::string_view{valid}.substr(0, valid.size() - 1),
             parse_options{}, "reuse malformed");
      }
    }};

// @test validate.many.malformed_exact
[[maybe_unused]] static const registrar test_validate_many_malformed_exact{
    "validate.many.malformed_exact", [] {
      const std::string crlf_input =
          "{\"a\":1}\r\n  {\"b\":[1,2]}\r\n\t{\"c\":}\r\n{\"d\":4}\n";
      check_eq(count_ok(
                   validate_many("{\"a\":1}\r\n  {\"b\":[1,2]}\r\n",
                                 stream_options{}),
                   "crlf valid prefix"),
               2U);
      expect_validate_many_error(validate_many(crlf_input), 30,
                                 error_code::syntax, 3, 7, "/2",
                                 "unexpected token", "crlf malformed doc");

      expect_validate_many_error(validate_many("1 2\n",
                                               stream_format::newline_delimited),
                                 2, error_code::syntax, 1, 3, "/1",
                                 "expected newline after JSON value",
                                 "newline same line");
      expect_validate_many_error(
          validate_many("1\n{\"a\":\n1}\n", stream_format::newline_delimited),
          7, error_code::syntax, 2, 6, "/1",
          "unexpected newline inside newline_delimited document",
          "newline embedded");
      expect_validate_many_error(
          validate_many("[1, 2, ]", stream_format::comma_delimited_array), 7,
          error_code::syntax, 1, 8, "/2",
          "trailing comma in comma_delimited_array stream",
          "array trailing comma");
      expect_validate_many_error(
          validate_many("\x1e" "1\n 2", stream_format::json_sequence), 4,
          error_code::syntax, 2, 2, "/1",
          "expected record separator (0x1E) before JSON text",
          "sequence missing separator");

      std::string invalid_utf8 = "{\"ok\":1}\n{\"s\":\"";
      invalid_utf8.push_back(static_cast<char>(0xFF));
      invalid_utf8 += "\"}\n";
      expect_validate_many_error(validate_many(invalid_utf8), 15,
                                 error_code::invalid_utf8, 2, 7, "/1",
                                 "invalid UTF-8 sequence",
                                 "ndjson second invalid utf8");

      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      stream_options reject_stream;
      reject_stream.value_options = reject_options;
      expect_validate_many_error(
          validate_many("{\"a\":1}\n{\"b\":2}\n{\"d\":1,\"d\":2}\n",
                        reject_stream),
          23, error_code::duplicate_key, 3, 8, "/2", "duplicate object key",
          "ndjson second duplicate");

      expect_validate_many_error(validate_many("  {\"x\":[1,]}"), 10,
                                 error_code::syntax, 1, 11, "/0",
                                 "trailing comma in array",
                                 "first doc malformed");

      std::string large;
      constexpr int documents = 1500;
      large.reserve(static_cast<std::size_t>(documents) * 12 + 32);
      for (int i = 0; i < documents; ++i) {
        large += "{\"i\":";
        large += std::to_string(i);
        large += "}\n";
      }
      check_eq(count_ok(validate_many(large), "large many"), 1500U);
      check(is_valid_many(large), "large many is_valid_many");
      const std::string malformed_tail =
          "{\"i\":" + std::to_string(documents) + ",\"bad\":}\n";
      large += malformed_tail;
      expect_validate_many_error(
          validate_many(large), large.size() - 2, error_code::syntax,
          static_cast<std::uint32_t>(documents + 1), 17, "/1500",
          "unexpected token", "large many malformed tail");
      check(!is_valid_many(large), "large malformed is_valid_many false");
    }};

// @test validate.many.parity
[[maybe_unused]] static const registrar test_validate_many_parity{
    "validate.many.parity", [] {
      const auto check_parity = [](std::string_view input,
                                   const stream_options& options,
                                   std::string_view what) {
        reflect::engine::result<std::size_t> validated = validate_many(input, options);
        reflect::json::stream::document_stream documents =
            reflect::json::stream::parse_many(input, options);
        reflect::engine::result<std::size_t> streamed = [&] {
          std::size_t count = 0;
          for (;;) {
            auto next = documents.next();
            if (!next) {
              return reflect::engine::result<std::size_t>{
                  std::unexpected<error>{std::move(next.error())}};
            }
            if (!*next) {
              break;
            }
            ++count;
          }
          return reflect::engine::result<std::size_t>{count};
        }();
        if (validated.has_value() != streamed.has_value()) {
          fail(std::string{what} + " validity mismatch");
        }
        if (validated) {
          check_eq(validated.value(), streamed.value());
          return;
        }
        const error& got = validated.error();
        const error& expected = streamed.error();
        if (got.offset != expected.offset || got.code != expected.code ||
            got.line != expected.line || got.column != expected.column ||
            std::string_view{got.path} != expected.path ||
            std::string_view{got.message} != expected.message) {
          fail(std::string{what} + " error mismatch: got " +
               reflect::test::describe(got) + " expected " +
               reflect::test::describe(expected));
        }
      };

      stream_options ws;
      check_parity("1 2 \"x\" {} true", ws, "ws valid");
      check_parity("1,2", ws, "ws comma");
      check_parity("\"a\" truex 3", ws, "ws literal error");
      check_parity("{\"a\":1}  {\"b\":}", ws, "ws malformed second");

      stream_options nl;
      nl.format = stream_format::newline_delimited;
      check_parity("{\"a\":1}\r\n\n  [2]\n\"x\"", nl, "newline valid");
      check_parity("{\"a\":1}\n{\"b\":}\n", nl, "newline malformed second");
      check_parity("{\"a\":\n1}\n", nl, "newline embedded");
      check_parity("1\n2 3\n", nl, "newline framing error");

      stream_options comma;
      comma.format = stream_format::comma_delimited;
      check_parity("1, [2], {\"a\":3}", comma, "comma valid");
      check_parity("1, 2,", comma, "comma trailing");
      check_parity("1 2", comma, "comma missing");

      stream_options array;
      array.format = stream_format::comma_delimited_array;
      check_parity("[1, {\"a\":2}, [3]]", array, "array valid");
      check_parity("[1, 2, ]", array, "array trailing comma");
      check_parity("[1, 2] junk", array, "array trailing data");
      check_parity("[1, 2", array, "array eof");

      stream_options sequence;
      sequence.format = stream_format::json_sequence;
      check_parity("\x1e" "1\n\x1e" "{\"a\":2}\n", sequence,
                   "sequence valid");
      check_parity("\x1e" " 1", sequence, "sequence eof");
      check_parity("\x1e" "1\n\x1e" "truex", sequence, "sequence malformed");

      stream_options lenient;
      lenient.value_options.validate_utf8 = false;
      std::string raw_utf8 = "\"";
      raw_utf8.push_back(static_cast<char>(0xFF));
      raw_utf8 += "\"";
      check_parity(raw_utf8, lenient, "lenient utf8 valid");
      check_parity(raw_utf8, stream_options{}, "strict utf8 invalid");
    }};

// @test validate.fast_path.slow_parity
[[maybe_unused]] static const registrar test_validate_fast_path_slow_parity{
    "validate.fast_path.slow_parity", [] {
      const auto check_slow_parity = [](std::string_view input,
                                        std::string_view what) {
        parse_options slow_options;
        slow_options.duplicates = duplicate_keys::reject;
        const auto fast = validate(input);
        const auto slow = validate(input, slow_options);
        if (fast.has_value() != slow.has_value()) {
          fail(std::string{what} + ": validity mismatch on " +
               quote(input) + " fast=" + (fast ? "ok" : "error") +
               " slow=" + (slow ? "ok" : "error"));
        }
        if (slow) {
          return;
        }
        const error& got = fast.error();
        const error& expected = slow.error();
        if (got.offset != expected.offset || got.code != expected.code ||
            got.line != expected.line || got.column != expected.column ||
            std::string_view{got.message} != expected.message) {
          fail(std::string{what} + ": diagnostic mismatch on " + quote(input) +
               " got " + reflect::test::describe(got) + " expected " +
               reflect::test::describe(expected));
        }
      };

      const std::string_view specials[] = {
          "\\n",         "\\\"",      "\\\\",       "\\u00e9",
          "\xC3\xA9",    "\\uD83D\\uDE00", "\\q",    "\xC3\x28",
          "\\uD800",     "\xC0\xAF",  "\\uDC00",    "\xED\xA0\x80",
      };
      for (std::size_t pad = 0; pad <= 96; ++pad) {
        for (const std::string_view special : specials) {
          std::string text = "{\"k\":\"";
          text.append(pad, 'a');
          text.append(special);
          text.append((pad * 7) % 23, 'b');
          text += "\"}";
          check_slow_parity(text, "string special boundary");
          std::string truncated = text;
          truncated.pop_back();
          check_slow_parity(truncated, "string truncated boundary");
        }
        for (const int raw_control : {0x00, 0x01, 0x0A, 0x1F, 0x7F}) {
          const auto control = static_cast<unsigned char>(raw_control);
          std::string raw = "{\"k\":\"";
          raw.append(pad, 'a');
          raw.push_back(static_cast<char>(control));
          raw += "\"}";
          check_slow_parity(raw, "raw control in string boundary");
          std::string outside = "{\"k\":";
          outside.append(pad, ' ');
          outside.push_back(static_cast<char>(control));
          outside += "1}";
          check_slow_parity(outside, "control outside string boundary");
        }
        std::string outer = "[";
        outer.append(pad, ' ');
        outer += "{\"a\":[1,2,{\"b\":\"x\\\"y\"}]}";
        outer.append((pad * 3) % 19, '\t');
        outer += "]";
        check_slow_parity(outer, "container whitespace boundary");
      }

      const std::string numbers[] = {
          "0", "1", "-1", "10", "1.5", "-0.0", "1e0", "1E+9", "1e-12",
          "0e0", "01", "-01", "1.", "1e", "1e+", "1e-", "1.5e", "-",
          "--1", ".1", "+1", "1true", "9223372036854775808",
          "12345678901234567890123456789012",
      };
      for (const std::string& token : numbers) {
        for (std::size_t tail = 0; tail <= 40; ++tail) {
          std::string input = token;
          input.append(tail, ' ');
          check_slow_parity(input, "number with tail");
          std::string wrapped = "[";
          wrapped += token;
          wrapped += "]";
          wrapped.append(tail, ' ');
          check_slow_parity(wrapped, "wrapped number with tail");
        }
      }

      for (std::size_t depth = 1; depth <= 80; ++depth) {
        std::string nested(depth, '[');
        nested += "1";
        nested.append(depth, ']');
        check_slow_parity(nested, "nested boundary");
      }

      const std::string truth_table[] = {
          "t", "tr", "tru", "true", "truex", "f", "fa", "fal", "fals",
          "false", "falsey", "n", "nu", "nul", "null", "nullx",
      };
      for (const std::string& token : truth_table) {
        for (std::size_t tail = 0; tail <= 35; ++tail) {
          std::string input = token;
          input.append(tail, '\t');
          check_slow_parity(input, "literal with tail");
        }
      }
    }};

// @test validate.many.line_boundaries
[[maybe_unused]] static const registrar test_validate_many_line_boundaries{
    "validate.many.line_boundaries", [] {
      stream_options newline;
      newline.format = stream_format::newline_delimited;
      check_eq(count_ok(validate_many("", newline), "empty stream"), 0U);
      check_eq(count_ok(validate_many(" \t\r\n\n  ", newline),
                        "blank lines"),
               0U);
      check_eq(count_ok(validate_many("  1  \r\n", newline),
                        "padded single line"),
               1U);
      check_eq(count_ok(validate_many("\r\n\n  {\"a\":[1,2]}  \r\n2",
                                      newline),
                        "mixed line layout"),
               2U);
      check_eq(count_ok(validate_many("\"\\u00e9\"\r\n{\"s\":\"a\\\"b\"}",
                                      newline),
                        "escaped lines"),
               2U);

      expect_validate_many_error(
          validate_many("1 2\n", newline), 2, error_code::syntax, 1, 3, "/1",
          "expected newline after JSON value", "line fallback two scalars");
      expect_validate_many_error(
          validate_many("{\"a\":1} 2\n", newline), 8, error_code::syntax, 1, 9,
          "/1", "expected newline after JSON value",
          "line fallback trailing scalar");
      expect_validate_many_error(
          validate_many("1\n2 3\n", newline), 4, error_code::syntax, 2, 3,
          "/2", "expected newline after JSON value",
          "second line fallback trailing scalar");

      const std::size_t targets[] = {63, 64, 65, 127, 128};
      for (const std::size_t target : targets) {
        std::string raw = "{\"s\":\"";
        raw.append(target - raw.size(), 'a');
        raw.push_back('\n');
        raw += "\"}\n";
        expect_validate_many_error(
            validate_many(raw, newline), target, error_code::syntax, 1,
            static_cast<std::uint32_t>(target + 1), "/0",
            "unexpected newline inside newline_delimited document",
            "line fallback raw newline in string");
      }

      const std::size_t pads[] = {55, 56, 57, 63, 64, 65, 70};
      for (const std::size_t pad : pads) {
        std::string line = "{\"k\":\"";
        line.append(pad, 'a');
        line += "\\\"q\\\\b\",\"a\":[1,2,{\"z\":true}]}";
        line.push_back('\n');
        check_eq(count_ok(validate_many(line, newline), "swar line"),
                 1U);
      }

      std::string nested;
      for (int index = 0; index < 64; ++index) {
        const int depth = index % 8;
        nested.append(static_cast<std::size_t>(depth), '[');
        nested += std::to_string(index);
        for (int level = 0; level < depth; ++level) {
          nested.push_back(']');
        }
        nested.push_back('\n');
      }
      check_eq(count_ok(validate_many(nested, newline), "varied depth lines"),
               64U);
      check_eq(count_ok(validate_many(nested, newline), "reused depth stack"),
               64U);

      parse_options allow;
      allow.allow_trailing = true;
      stream_options trailing;
      trailing.format = stream_format::newline_delimited;
      trailing.value_options = allow;
      expect_validate_many_error(
          validate_many("1 2\n", trailing), 2, error_code::syntax, 1, 3, "/1",
          "expected newline after JSON value",
          "allow_trailing keeps framing precedence");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      stream_options duplicate;
      duplicate.format = stream_format::newline_delimited;
      duplicate.value_options = reject;
      expect_validate_many_error(
          validate_many("{\"a\":1}\n{\"a\":1,\"a\":2}\n", duplicate), 15,
          error_code::duplicate_key, 2, 8, "/1", "duplicate object key",
          "duplicate reject keeps line fast validation");
    }};

// @test validate.utf8.api
[[maybe_unused]] static const registrar test_validate_utf8_api{
    "validate.utf8.api", [] {
      using reflect::json::is_valid_utf8;
      using reflect::json::validate_utf8;
      const std::string_view valid[] = {
          "",
          "plain ascii",
          "\xC2\x80",
          "\xDF\xBF",
          "\xE0\xA0\x80",
          "\xED\x9F\xBF",
          "\xEF\xBF\xBF",
          "\xF0\x90\x80\x80",
          "\xF4\x8F\xBF\xBF",
          "\xF0\x9F\x91\x8D",
          "a\xE4\xB8\x96\xE7\x95\x8C/\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82",
      };
      for (const std::string_view input : valid) {
        check(validate_utf8(input).has_value(),
              "validate_utf8 accepts valid input");
        check(is_valid_utf8(input), "is_valid_utf8 accepts valid input");
      }
      expect_validate_error(validate_utf8("\x80"), 0, error_code::invalid_utf8,
                            1, 1, "invalid UTF-8 sequence", "lone continuation");
      expect_validate_error(validate_utf8("\xC0\x80"), 0,
                            error_code::invalid_utf8, 1, 1,
                            "invalid UTF-8 sequence", "overlong two byte");
      expect_validate_error(validate_utf8("ok\xC3("), 2,
                            error_code::invalid_utf8, 1, 3,
                            "invalid UTF-8 sequence", "bad continuation");
      expect_validate_error(validate_utf8("\xED\xA0\x80"), 0,
                            error_code::invalid_utf8, 1, 1,
                            "invalid UTF-8 sequence", "surrogate");
      expect_validate_error(validate_utf8("\xF4\x90\x80\x80"), 0,
                            error_code::invalid_utf8, 1, 1,
                            "invalid UTF-8 sequence", "out of range");
      expect_validate_error(validate_utf8("a\nb\xE2\x82"), 3,
                            error_code::invalid_utf8, 2, 2,
                            "invalid UTF-8 sequence", "truncated line 2");
      check(!is_valid_utf8("\xFF"), "is_valid_utf8 rejects invalid input");
      check(!validate_utf8("\xE2\x82").has_value(),
            "truncated sequence rejected");
      // Valid bytes split across every 64-byte block boundary.
      for (std::size_t prefix : {0U, 1U, 31U, 32U, 61U, 62U, 63U, 64U}) {
        std::string input(prefix, 'a');
        input += "\xF0\x9F\x91\x8D";
        input.append(70, 'b');
        check(validate_utf8(input).has_value(), "boundary valid utf8");
        std::string bad(prefix, 'a');
        bad += "\xED\xA0\x80";
        bad.append(70, 'b');
        expect_validate_error(validate_utf8(bad), prefix,
                              error_code::invalid_utf8, 1,
                              static_cast<std::uint32_t>(prefix + 1U),
                              "invalid UTF-8 sequence", "boundary surrogate");
      }
    }};

// @test validate.utf8.json_parity
[[maybe_unused]] static const registrar test_validate_utf8_json_parity{
    "validate.utf8.json_parity", [] {
      std::vector<std::string> corpus;
      corpus.push_back("\"\xE2\x82\xAC\"");
      corpus.push_back("{\"k\":\"\xF0\x9F\x93\xA8\"}");
      corpus.push_back("{\"k\":\"a\xC3\"}");
      corpus.push_back("{\"k\":\"\xED\xA0\x80\"}");
      corpus.push_back("{\"k\":\"\xF4\x90\x80\x80\"}");
      corpus.push_back("{\"\xFF\":1}");
      corpus.push_back("\"\xC0\xAF\"");
      corpus.push_back("\"line1\\n\\u20AC \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82\"");
      corpus.push_back("\"bad \\q \xE2\x82\xAC\"");
      corpus.push_back("\"\\uD800\xE2\x82\xAC\"");
      corpus.push_back("\"\\uDC00\"");
      corpus.push_back("\xE2\x82\xAC");  // non-ASCII outside string
      for (const std::size_t prefix : {0U, 60U, 63U, 64U, 65U, 2040U, 2048U}) {
        std::string valid = "{\"s\":\"";
        valid.append(prefix, 'a');
        valid += "\xE2\x82\xAC\xF0\x9F\x91\x8D";
        valid.append(32, 'b');
        valid += "\"}";
        corpus.push_back(valid);

        std::string escaped = "{\"s\":\"";
        escaped.append(prefix, 'a');
        escaped += "\\n\\u20AC\xC3\xA9";
        escaped.append(32, 'b');
        escaped += "\"}";
        corpus.push_back(escaped);

        std::string bad = "{\"s\":\"";
        bad.append(prefix, 'a');
        bad += "\xED\xA0\x80";
        bad.append(9, 'b');
        bad += "\"}";
        corpus.push_back(bad);

        std::string bad_cont = "{\"s\":\"";
        bad_cont.append(prefix, 'a');
        bad_cont += "\xC3\x28";
        bad_cont.append(9, 'b');
        bad_cont += "\"}";
        corpus.push_back(bad_cont);
      }
      for (const std::string& input : corpus) {
        for (const bool strict : {true, false}) {
          parse_options options;
          options.validate_utf8 = strict;
          parse_options slow = options;
          slow.allow_trailing = true;
          const reflect::engine::result<void> fast =
              reflect::json::validate(input, options);
          const reflect::engine::result<void> legacy =
              reflect::json::validate(input, slow);
          if (fast.has_value() != legacy.has_value()) {
            fail(std::string{"utf8 parity success mismatch for "} +
                 quote(input));
          }
          if (!fast) {
            const error& left = fast.error();
            const error& right = legacy.error();
            if (left.offset != right.offset || left.code != right.code ||
                left.message != right.message || left.line != right.line ||
                left.column != right.column) {
              fail(std::string{"utf8 parity error mismatch for "} +
                   quote(input) + " fast=" + reflect::test::describe(left) +
                   " legacy=" + reflect::test::describe(right));
            }
          }
        }
        auto scanned = reflect::json::scanner::build(input);
        auto validated = reflect::json::validate(input);
        if (scanned.has_value() != validated.has_value()) {
          fail(std::string{"scanner/validate mismatch for "} + quote(input));
        }
        if (!scanned && (scanned.error().offset != validated.error().offset ||
                         scanned.error().code != validated.error().code)) {
          fail(std::string{"scanner/validate error mismatch for "} +
               quote(input));
        }
      }
      // Escapes remain strictly validated even when raw UTF-8 is disabled.
      parse_options lenient;
      lenient.validate_utf8 = false;
      expect_validate_error(reflect::json::validate("\"\\uD800\"", lenient), 1,
                            error_code::invalid_escape, 1, 2,
                            "missing low surrogate in \\u escape",
                            "lenient keeps escape validation");
      expect_validate_error(reflect::json::validate("\"\\q\xFF\"", lenient), 1,
                            error_code::invalid_escape, 1, 2,
                            "invalid escape sequence",
                            "lenient keeps escape validation before bytes");
      check(reflect::json::is_valid("\"\\uD800\"") == false,
            "strict rejects escaped surrogate");
    }};

// @test validate.tiny.differential
[[maybe_unused]] static const registrar test_validate_tiny_differential{
    "validate.tiny.differential", [] {
      const auto same_error = [](const error& got, const error& expected,
                                 std::string_view what) {
        if (got.offset != expected.offset || got.code != expected.code ||
            got.line != expected.line || got.column != expected.column ||
            std::string_view{got.message} != expected.message ||
            std::string_view{got.path} != expected.path) {
          fail(std::string{what} + " error mismatch: got " +
                   reflect::test::describe(got) + " expected " +
                   reflect::test::describe(expected));
        }
      };
      const auto same_tokens = [](const reflect::json::scanner::structural_index& left,
                                  const reflect::json::scanner::structural_index& right,
                                  std::string_view what) {
        if (left.size() != right.size()) {
          fail(std::string{what} + " token count mismatch: " +
               std::to_string(left.size()) + " vs " +
               std::to_string(right.size()));
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
          const auto& a = left.at(i);
          const auto& b = right.at(i);
          if (a.begin != b.begin || a.end != b.end ||
              a.subtree_end != b.subtree_end || a.count != b.count ||
              a.kind != b.kind) {
            fail(std::string{what} + " token " + std::to_string(i) +
                 " mismatch");
          }
        }
      };

      parse_options legacy;
      legacy.allow_trailing = true;
      const auto check_one = [&](std::string_view input,
                                 std::string_view what) {
        const auto def = reflect::json::scanner::build(input);
        const auto ref = reflect::json::scanner::build(input, legacy);
        const auto val = validate(input);
        if (bool(def) != bool(val)) {
          fail(std::string{what} + ": validate/build disagreement");
        }
        if (!def) {
          same_error(val.error(), def.error(), what);
        }
        if (def && ref) {
          same_tokens(*def, *ref, what);
        }
      };

      const std::string_view alphabet = "{}[],:\"\\ 01-.eEtnfaxu";
      std::string input;
      check_one(input, "empty");
      for (const char a : alphabet) {
        input.assign(1, a);
        check_one(input, "len1");
        for (const char b : alphabet) {
          input.assign(1, a);
          input.push_back(b);
          check_one(input, "len2");
          for (const char c : alphabet) {
            input.assign(1, a);
            input.push_back(b);
            input.push_back(c);
            check_one(input, "len3");
          }
        }
      }

      const std::string_view docs[] = {
          "null", "true", "false", "0", "-0", "12.5e-3",
          "\"\"", "\"abc\"", "\"a\\\"b\"", "\"\\u00e9\"", "\"\\uD834\\uDD1E\"",
          "[]", "{}", "[1,2,3]", "{\"a\":1,\"b\":[true,null]}",
          "  {\"s\":\"x\\\\y\",\"n\":-1.5E+2,\"e\":[]}  ",
      };
      for (const std::string_view doc : docs) {
        check_one(doc, "doc corpus");
      }

      std::string escaped = "\"";
      for (int i = 0; i < 100; ++i) {
        escaped += (i % 3 == 0) ? "\\n" : "a";
      }
      escaped += "\"";
      check_one(escaped, "tiny boundary escape string");

      parse_options no_utf8;
      no_utf8.validate_utf8 = false;
      std::string invalid_utf8 = "\"";
      invalid_utf8.push_back(static_cast<char>(0xFF));
      invalid_utf8 += "\"";
      const auto lenient =
          reflect::json::scanner::build(invalid_utf8, no_utf8);
      const auto lenient_val = validate(invalid_utf8, no_utf8);
      if (!lenient || !lenient_val) {
        fail("lenient utf8 tiny validate/build disagreement");
      }

      parse_options shallow;
      shallow.max_depth = 1;
      const auto depth_err = validate("[[1]]", shallow);
      const auto depth_ref =
          reflect::json::scanner::build("[[1]]", shallow);
      if (depth_err || depth_ref) {
        fail("shallow tiny depth must fail");
      }
      same_error(depth_err.error(), depth_ref.error(), "shallow tiny depth");
    }};

// @test validate.tiny.reject_duplicates
[[maybe_unused]] static const registrar test_validate_tiny_reject_duplicates{
    "validate.tiny.reject_duplicates", [] {
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options legacy_reject = reject;
      legacy_reject.allow_trailing = true;
      const auto same_error = [](const error& got, const error& expected,
                                 std::string_view what) {
        if (got.offset != expected.offset || got.code != expected.code ||
            got.line != expected.line || got.column != expected.column ||
            std::string_view{got.message} != expected.message ||
            std::string_view{got.path} != expected.path) {
          fail(std::string{what} + " reject error mismatch: got " +
               reflect::test::describe(got) + " expected " +
               reflect::test::describe(expected));
        }
      };
      const auto same_tokens = [](const reflect::json::scanner::structural_index& left,
                                  const reflect::json::scanner::structural_index& right,
                                  std::string_view what) {
        if (left.size() != right.size()) {
          fail(std::string{what} + " token count mismatch: " +
               std::to_string(left.size()) + " vs " +
               std::to_string(right.size()));
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
          const auto& a = left.at(i);
          const auto& b = right.at(i);
          if (a.begin != b.begin || a.end != b.end ||
              a.subtree_end != b.subtree_end || a.count != b.count ||
              a.kind != b.kind) {
            fail(std::string{what} + " token " + std::to_string(i) +
                 " mismatch");
          }
        }
      };
      const auto check_reject = [&](std::string_view input,
                                    const parse_options& options,
                                    const parse_options& reference,
                                    std::string_view what) {
        const auto ref = reflect::json::scanner::build(input, reference);
        const auto built = reflect::json::scanner::build(input, options);
        const auto val = validate(input, options);
        if (bool(built) != bool(ref)) {
          fail(std::string{what} + ": reject build disagreement");
        }
        if (bool(val) != bool(ref)) {
          fail(std::string{what} + ": reject validate disagreement");
        }
        if (!ref) {
          same_error(val.error(), ref.error(), what);
          same_error(built.error(), ref.error(), what);
          return;
        }
        same_tokens(*built, *ref, what);
      };

      const std::string_view cases[] = {
          "{\"a\":1,\"a\":2}",
          "{\"a\":1,\"\\u0061\":2}",
          "{\"\":1,\"\":2}",
          "{\"a\":1,\"b\":2}",
          "[{\"a\":1},{\"a\":2}]",
          "{\"x\":{\"a\":1},\"y\":{\"a\":2}}",
          "{\"a\":{\"k\":1,\"k\":2},\"b\":3}",
          "{\"a\":1,\"a\":2} x",
          "{\"a\":1,\"a\":2,",
          "{\"a\":1,\"a\":2,}",
          "{\"a\":1,\"a\":2,]}",
          "{\"a\":1,\"a\":2,\"b\":\"\\x\"}",
          "{\"a\":1,\"a\":2,\"b\":\"\n\"}",
          "{\"a\":1,\"b\":{\"k\":1,\"k\":2}}",
          " { \"n\":{\"a\":1,\"a\":2} } ",
      };
      for (const std::string_view input : cases) {
        check_reject(input, reject, legacy_reject, "tiny reject case");
      }

      const auto dup = validate("{\"a\":1,\"a\":2}", reject);
      if (dup) {
        fail("explicit tiny duplicate reject must fail");
      }
      expect_validate_error(dup, 7, error_code::duplicate_key, 1, 8,
                            "duplicate object key",
                            "explicit tiny duplicate reject error");

      parse_options shallow = reject;
      shallow.max_depth = 1;
      parse_options shallow_ref = shallow;
      shallow_ref.allow_trailing = true;
      check_reject("{\"a\":{\"k\":1,\"k\":2}}", shallow, shallow_ref,
                   "tiny reject depth precedence");
      parse_options deep = reject;
      deep.max_depth = 2;
      parse_options deep_ref = deep;
      deep_ref.allow_trailing = true;
      check_reject("{\"a\":{\"k\":1,\"k\":2}}", deep, deep_ref,
                   "tiny reject nested depth");

      std::string key = "\"";
      key.push_back(static_cast<char>(0xFF));
      key.push_back('"');
      const std::string lenient_input =
          "{" + key + ":1," + key + ":2}";
      parse_options lenient = reject;
      lenient.validate_utf8 = false;
      parse_options lenient_ref = lenient;
      lenient_ref.allow_trailing = true;
      check_reject(lenient_input, lenient, lenient_ref,
                   "tiny lenient utf8 duplicate reject");

      parse_options escaped = reject;
      parse_options escaped_ref = escaped;
      escaped_ref.allow_trailing = true;
      const std::string escaped_input =
          "{\"a\":1,\"\\u0061\":2}";
      check_reject(escaped_input, escaped, escaped_ref,
                   "tiny escaped duplicate reject");
    }};

// @test validate.tiny_fast_path
[[maybe_unused]] static const registrar test_validate_tiny_fast_path{
    "validate.tiny_fast_path", [] {
      const auto same = [](std::string_view input,
                           const parse_options& options,
                           std::string_view what) {
        const auto reference = reflect::json::scanner::build(input, options);
        const auto result = validate(input, options);
        if (reference.has_value() != result.has_value()) {
          fail(std::string{what} + " validity mismatch");
        }
        if (reference) {
          return;
        }
        const error& expected = reference.error();
        const error& actual = result.error();
        if (actual.offset != expected.offset || actual.code != expected.code ||
            actual.line != expected.line ||
            actual.column != expected.column ||
            std::string_view{actual.message} != expected.message ||
            std::string_view{actual.path} != expected.path) {
          fail(std::string{what} + " diagnostic mismatch: got " +
               reflect::test::describe(actual) + " expected " +
               reflect::test::describe(expected));
        }
      };

      std::string escaped = "{\"text\":\"";
      escaped.append(360, 'a');
      escaped += "\\\"quoted\\\"\\u20ac\\n\"}";
      same(escaped, parse_options{}, "long tiny escaped string");
      check(is_valid(escaped), "long tiny escaped string valid");

      std::string boundary(511, ' ');
      boundary.push_back('1');
      same(boundary, parse_options{}, "tiny limit valid");
      const std::string whitespace_only(512, ' ');
      same(whitespace_only, parse_options{}, "tiny limit whitespace");

      const std::string_view tiny_errors[] = {
          "{\"k\":\"aaaa\\q\"}",
          "{\"k\":[1,2,]}",
          "{\"k\":\"raw\nnewline\"}",
          "{\"k\":\"\\uD800\"}",
          "{\"k\":\"\xC3\x28\"}",
          "1true",
          "{\"k\":01}",
          "[[[[1]]]]",
      };
      parse_options shallow;
      shallow.max_depth = 3;
      for (const std::string_view input : tiny_errors) {
        same(input, parse_options{}, "tiny invalid parity");
        same(input, shallow, "tiny shallow parity");
      }

      parse_options lenient;
      lenient.validate_utf8 = false;
      std::string raw_byte = "\"";
      raw_byte.push_back(static_cast<char>(0xFF));
      raw_byte += "\"";
      same(raw_byte, lenient, "tiny lenient utf8");

      stream_options newline;
      newline.format = stream_format::newline_delimited;
      const std::string lines =
          "{\"message\":\"escaped \\\"quote\\\" and \\n line\"}\n"
          "{\"text\":\"caf\xC3\xA9\"}\n"
          "{\"value\":[1,-2.5e+3,true,false,null]}\n";
      check_eq(count_ok(validate_many(lines, newline), "tiny lines"), 3U);
      check(is_valid_many(lines, newline), "tiny lines valid");
    }};

// @test validate.many.line_scan_boundaries
[[maybe_unused]] static const registrar test_validate_many_line_scan_boundaries{
    "validate.many.line_scan_boundaries", [] {
      stream_options newline;
      newline.format = stream_format::newline_delimited;

      constexpr std::size_t blank_lengths[] = {
          31U,  32U,  33U,  63U,  64U,  65U,  95U,  96U,  97U,
          127U, 128U, 129U, 255U, 256U, 257U, 511U, 512U, 513U};
      constexpr char cycle[] = {' ', '\t', '\r'};
      for (const std::size_t length : blank_lengths) {
        std::string whitespace;
        whitespace.reserve(length);
        for (std::size_t index = 0; index < length; ++index) {
          whitespace.push_back(cycle[index % 3U]);
        }
        std::string input = whitespace;
        input += "\n{\"k\":\"";
        input.append(length, 'v');
        input += "\"}\r\n";
        input += whitespace;
        input += "\n[true]";
        input += "\n";
        input += whitespace;
        check_eq(count_ok(validate_many(input, newline), "blank scan lines"),
                 2U);
      }

      for (const std::size_t pad :
           {26U,  27U,  28U,  29U,  30U,  31U,  32U,  33U,  62U,  63U,
            64U,  65U,  94U,  95U,  96U,  97U,  126U, 127U, 128U, 129U,
            254U, 255U, 256U, 257U, 510U, 511U, 512U, 513U}) {
        std::string content(pad, 'x');
        content += "\\\"q\\\\b\\n\\u00e9";
        std::string doc = "{\"k\":\"" + content + "\"}";
        std::string input = doc + "\r\n" + doc + "\n";
        check_eq(count_ok(validate_many(input, newline), "escaped scan docs"),
                 2U);
      }

      for (const std::size_t pad :
           {27U,  28U,  29U,  30U,  31U,  32U,  33U,  60U,  61U,  62U,
            63U,  64U,  65U,  124U, 125U, 126U, 127U, 128U, 129U}) {
        std::string raw(pad, 'u');
        raw += "\xC3\xA9\xE2\x82\xAC";
        const std::string doc = "{\"u\":\"" + raw + "\"}";
        const std::string input = doc + "\n" + doc + "\r\n";
        check_eq(count_ok(validate_many(input, newline), "utf8 scan docs"),
                 2U);
      }

      for (const std::size_t target :
           {30U,  31U,  32U,  33U,  34U,  62U,  63U,  64U,  65U,
            66U,  94U,  95U,  96U,  97U,  98U,  126U, 127U, 128U,
            129U, 130U, 158U, 159U, 160U, 161U, 162U}) {
        std::string raw = "{\"s\":\"";
        raw.append(target - raw.size(), 'a');
        raw.push_back('\n');
        raw += "\"}\n";
        expect_validate_many_error(
            validate_many(raw, newline), target, error_code::syntax, 1,
            static_cast<std::uint32_t>(target + 1), "/0",
            "unexpected newline inside newline_delimited document",
            "validate raw lf scan boundary");
      }

      const std::string first_line = "1" + std::string(64U, ' ');
      const std::string bad_literal = first_line + "\nbad\n";
      expect_validate_many_error(validate_many(bad_literal, newline),
                                 first_line.size() + 1U,
                                 error_code::invalid_literal, 2, 1, "/1",
                                 "invalid literal",
                                 "invalid literal after long line");
      const std::string long_string = "{\"s\":\"" + std::string(517U, 'z') +
                                      "\"}";
      check_eq(count_ok(validate_many(long_string + "\r\n", newline),
                        "long single line"),
               1U);
    }};

// @test validate.direct_limits_and_depth_guard
[[maybe_unused]] static const registrar test_validate_direct_limits_and_depth{
    "validate.direct_limits_and_depth_guard", [] {
      const auto same = [](std::string_view input, const parse_options& options,
                           std::string_view what) {
        const auto reference = reflect::json::scanner::build(input, options);
        const auto result = validate(input, options);
        if (reference.has_value() != result.has_value()) {
          fail(std::string{what} + " validity mismatch");
        }
        if (reference) {
          check(is_valid(input, options), "direct path is_valid valid");
          return;
        }
        const error& expected = reference.error();
        const error& actual = result.error();
        if (actual.offset != expected.offset || actual.code != expected.code ||
            actual.line != expected.line ||
            actual.column != expected.column ||
            std::string_view{actual.message} != expected.message ||
            std::string_view{actual.path} != expected.path) {
          fail(std::string{what} + " diagnostic mismatch: got " +
               reflect::test::describe(actual) + " expected " +
               reflect::test::describe(expected));
        }
        check(!is_valid(input, options), "direct path is_valid invalid");
      };

      // Documents above the historical tiny limit use the direct validator
      // and must match the scanner on valid and invalid inputs.
      std::string large;
      large.reserve(4096);
      large.push_back('[');
      for (int index = 0; index < 48; ++index) {
        if (index != 0) {
          large.push_back(',');
        }
        large += "{\"id\":";
        large += std::to_string(index);
        large += ",\"name\":\"user-";
        large += std::to_string(index);
        large += "\",\"text\":\"";
        large.append(static_cast<std::size_t>(index % 40) + 1U, 'a');
        if (index % 5 == 0) {
          large += "\\\"q\\\"\\n\\u20ac";
        } else if (index % 5 == 1) {
          large += "\xC3\xA9\xE2\x82\xAC";
        }
        large += "\",\"value\":";
        large += (index % 2 == 0) ? "true" : "-12.5e+2";
        large.push_back('}');
      }
      large.push_back(']');
      check(large.size() > std::size_t{2048}, "large direct input size");
      same(large, parse_options{}, "large direct valid");
      stream_options newline;
      newline.format = stream_format::newline_delimited;
      check_eq(count_ok(validate_many(large + "\n" + large + "\n", newline),
                        "large ndjson direct"),
               2U);

      for (const std::size_t length :
           {std::size_t{7}, std::size_t{8}, std::size_t{9},
            std::size_t{15}, std::size_t{16}, std::size_t{17},
            std::size_t{31}, std::size_t{32}, std::size_t{33},
            std::size_t{63}, std::size_t{64}, std::size_t{65},
            std::size_t{127}, std::size_t{128}, std::size_t{129}}) {
        std::string value(length, 's');
        value += "\\\"tail\\u00e9";
        const std::string valid_doc = "{\"payload\":\"" + value + "\"}";
        same(valid_doc, parse_options{}, "string scan length parity");
        value[3] = '\x01';
        const std::string invalid_doc = "{\"payload\":\"" + value + "\"}";
        same(invalid_doc, parse_options{}, "string scan control parity");
      }

      // Recursion is bounded in the direct validator: deep documents fall
      // back to the scanner path with identical diagnostics and acceptance.
      const auto nest_arrays = [](std::size_t depth) {
        return std::string(depth, '[') + "1" + std::string(depth, ']');
      };
      for (const std::size_t depth : {std::size_t{256}, std::size_t{257},
                                      std::size_t{300}, std::size_t{512}}) {
        const std::string nested = nest_arrays(depth);
        same(nested, parse_options{}, "depth boundary parity");
        check(is_valid(nested), "depth boundary accepted");
      }
      const std::string too_deep = nest_arrays(513);
      same(too_deep, parse_options{}, "depth 513 parity");
      parse_options shallow;
      shallow.max_depth = 300;
      same(nest_arrays(257), shallow, "shallow depth boundary parity");
      same(nest_arrays(300), shallow, "shallow depth exact parity");
      same(nest_arrays(301), shallow, "shallow depth exceeded parity");

      const std::string deep_invalid =
          std::string(300, '[') + "01" + std::string(300, ']');
      same(deep_invalid, parse_options{}, "deep invalid fallback parity");

      std::string long_line = "{\"s\":\"items:";
      long_line.append(600U, 'x');
      long_line += "\"}";
      check_eq(count_ok(validate_many(long_line + "\n" + long_line + "\n",
                                      newline),
                        "long line direct count"),
               2U);
      std::string bad_line = "{\"s\":\"items:";
      bad_line.append(600U, 'x');
      bad_line += "\\q\"}";
      const std::size_t escape_offset = bad_line.find("\\q");
      expect_validate_many_error(
          validate_many(bad_line + "\n", newline), escape_offset,
          error_code::invalid_escape, 1,
          static_cast<std::uint32_t>(escape_offset + 1U), "/0",
          "invalid escape sequence", "long line invalid escape");
      const std::string whitespace_only(1024U, ' ');
      same(whitespace_only, parse_options{}, "large whitespace parity");
    }};
