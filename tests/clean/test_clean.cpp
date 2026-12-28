#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error_code;
using reflect::json::clean::canonical;
using reflect::json::clean::conflict_policy;
using reflect::json::clean::digest;
using reflect::json::clean::fingerprint;
using reflect::json::clean::merge;
using reflect::json::clean::minify;
using reflect::json::clean::pretty;
using reflect::json::clean::prune;
using reflect::json::clean::shape;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string clean_ok(reflect::engine::result<std::string> value,
                     std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return std::move(*value);
}

void expect_error(const reflect::engine::result<std::string>& value,
                  std::size_t offset, error_code code,
                  std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(*value));
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail(std::string{what} + " wrong error: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

std::uint64_t fnv1a64(std::string_view text) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const char c : text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::string hex64(std::uint64_t value) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out(16, '0');
  for (std::size_t i = 0; i < 16; ++i) {
    const std::size_t shift = (15 - i) * 4;
    out[i] = digits[static_cast<std::size_t>((value >> shift) & 0x0FU)];
  }
  return out;
}

// @test clean.minify.basic
[[maybe_unused]] static const registrar test_clean_minify_basic{
    "clean.minify.basic", [] {
      check_eq(clean_ok(minify(" { \"a\" : [ 1 , true , null ] } "),
                        "minify"),
               std::string{"{\"a\":[1,true,null]}"});
      check_eq(clean_ok(minify("\n\t\r 42 \n"), "minify"), std::string{"42"});
      check_eq(clean_ok(minify("  \"x\"  "), "minify"),
               std::string{"\"x\""});
      check_eq(clean_ok(minify("{}"), "minify"), std::string{"{}"});
      check_eq(clean_ok(minify("[]"), "minify"), std::string{"[]"});
    }};

// @test clean.minify.strings
[[maybe_unused]] static const registrar test_clean_minify_strings{
    "clean.minify.strings", [] {
      check_eq(clean_ok(minify(R"(" a  b ")"), "minify"),
               std::string{R"(" a  b ")"});
      check_eq(clean_ok(minify(R"(" quote \" and \\ and \t ")"), "minify"),
               std::string{R"(" quote \" and \\ and \t ")"});
      check_eq(clean_ok(minify(" { \"k\" : \" v \" } "), "minify"),
               std::string{"{\"k\":\" v \"}"});
      check_eq(clean_ok(minify("\"\\u0020\\u000a\""), "minify"),
               std::string{"\"\\u0020\\u000a\""});
      check_eq(clean_ok(minify(" \n\"\xc3\xa9\"\t"), "minify"),
               std::string{"\"\xc3\xa9\""});
    }};

// @test clean.minify.block_boundaries
[[maybe_unused]] static const registrar test_clean_minify_block_boundaries{
    "clean.minify.block_boundaries", [] {
      for (std::size_t pad = 0; pad <= 130; ++pad) {
        std::string input{"["};
        input.append(pad, ' ');
        input += '"';
        input.append(pad, 'x');
        input += "\\\"";
        input += "\\\\";
        input += "\\t";
        input.append(96, 'y');
        input += "\",";
        input.append(pad + 1, '\n');
        input += "42\t]";
        std::string expected{"[\""};
        expected.append(pad, 'x');
        expected += "\\\"\\\\\\t";
        expected.append(96, 'y');
        expected += "\",42]";
        check_eq(clean_ok(minify(input), "minify"), expected);
      }
      for (std::size_t pad = 0; pad <= 130; ++pad) {
        std::string input{"[\""};
        input.append(pad, 'a');
        input += "\\\"";
        input += "\\\\";
        input += "\\t";
        input.append(96, 'b');
        input += "\"]";
        check_eq(clean_ok(minify(input), "minify"), input);
      }
    }};

// @test clean.minify.batch_and_string_whitespace
[[maybe_unused]] static const registrar test_clean_minify_batch_whitespace{
    "clean.minify.batch_and_string_whitespace", [] {
      for (std::size_t pad = 0; pad <= 520; ++pad) {
        std::string input{"{ \"key\" : [ \""};
        input.append(pad, ' ');
        input += "x\\\"y\\\\z\\tw space\\n end";
        input += "\" , \"k2\" ] }\n";
        std::string expected{"{\"key\":[\""};
        expected.append(pad, ' ');
        expected +=
            "x\\\"y\\\\z\\tw space\\n end\",\"k2\"]}";
        check_eq(clean_ok(minify(input), "minify"), expected);
      }
      for (std::size_t pad = 0; pad <= 520; ++pad) {
        std::string input{"[\""};
        input.append(pad, 'a');
        input += "\\\"\\\\\\t";
        input.append(96, 'b');
        input += "\"]";
        check_eq(clean_ok(minify(input), "minify"), input);
      }
      for (std::size_t gap : {std::size_t{0}, std::size_t{63}, std::size_t{64},
                              std::size_t{511}, std::size_t{512},
                              std::size_t{600}}) {
        std::string input{" [ 1 ,"};
        input.append(gap, ' ');
        input += "2\t] ";
        check_eq(clean_ok(minify(input), "minify"), std::string{"[1,2]"});
      }
    }};

// @test clean.minify.preserves_lexemes
[[maybe_unused]] static const registrar test_clean_minify_preserves_lexemes{
    "clean.minify.preserves_lexemes", [] {
      check_eq(clean_ok(minify(" [ 1.0 , 1e+2 , -0 , 0.50 ] "), "minify"),
               std::string{"[1.0,1e+2,-0,0.50]"});
      check_eq(clean_ok(minify(" { \"b\" : 1 , \"a\" : 2 } "), "minify"),
               std::string{"{\"b\":1,\"a\":2}"});
      check_eq(clean_ok(minify(" { \"a\" : 1 , \"a\" : 2 } "), "minify"),
               std::string{"{\"a\":1,\"a\":2}"});
      check_eq(clean_ok(minify(" { \"b\" : 1 , \"a\" : 2 } "), "minify"),
               std::string{"{\"b\":1,\"a\":2}"});
      check_eq(clean_ok(minify(" [ true , false , null ] "), "minify"),
               std::string{"[true,false,null]"});
    }};

// @test clean.minify.errors
[[maybe_unused]] static const registrar test_clean_minify_errors{
    "clean.minify.errors", [] {
      expect_error(minify(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "empty minify");
      expect_error(minify("[1,]"), 3, error_code::syntax,
                   "trailing comma in array", "trailing comma minify");
      expect_error(minify("{\"a\" 1}"), 5, error_code::syntax,
                   "expected ':' after object key", "missing colon minify");
      expect_error(minify("1 2"), 2, error_code::trailing_data,
                   "trailing data after JSON value", "trailing data minify");
      expect_error(minify("tru"), 0, error_code::invalid_literal,
                   "invalid literal", "literal minify");
      expect_error(minify("\"abc"), 0, error_code::invalid_string,
                   "unterminated string", "string minify");
    }};

// @test clean.minify.diagnostics_location
[[maybe_unused]] static const registrar test_clean_minify_diagnostics_location{
    "clean.minify.diagnostics_location", [] {
      auto parsed = minify("{\n  \"a\": [1,]\n}");
      check(!parsed, "malformed minify fails");
      if (!parsed) {
        check_eq(parsed.error().line, std::uint32_t{2});
        check_eq(parsed.error().column, std::uint32_t{11});
        check_eq(parsed.error().offset, std::size_t{12});
        const std::string formatted =
            reflect::engine::format_error("{\n  \"a\": [1,]\n}",
                                          parsed.error());
        check(formatted.find("line 2, column 11") != std::string::npos,
              "formatted location");
        check(formatted.find("^") != std::string::npos, "caret present");
      }
    }};

// @test clean.pretty.basic
[[maybe_unused]] static const registrar test_clean_pretty_basic{
    "clean.pretty.basic", [] {
      check_eq(clean_ok(pretty(R"({"a":[1,2],"b":{}})"), "pretty"),
               std::string{"{\n  \"a\": [\n    1,\n    2\n  ],\n  "
                           "\"b\": {}\n}"});
      check_eq(clean_ok(pretty("[1,2]"), "pretty"),
               std::string{"[\n  1,\n  2\n]"});
      check_eq(clean_ok(pretty("[]"), "pretty"), std::string{"[]"});
      check_eq(clean_ok(pretty("{}"), "pretty"), std::string{"{}"});
      check_eq(clean_ok(pretty("  true  "), "pretty"), std::string{"true"});
      check_eq(clean_ok(pretty(" \"x\" "), "pretty"), std::string{"\"x\""});
    }};

// @test clean.pretty.indent_width
[[maybe_unused]] static const registrar test_clean_pretty_indent_width{
    "clean.pretty.indent_width", [] {
      reflect::json::clean::pretty_options options;
      options.indent = 4;
      check_eq(clean_ok(pretty(R"({"a":1})", options), "pretty4"),
               std::string{"{\n    \"a\": 1\n}"});
      options.indent = 0;
      check_eq(clean_ok(pretty(R"({"a":1})", options), "pretty0"),
               std::string{"{\n\"a\": 1\n}"});
      options.indent = 1;
      check_eq(clean_ok(pretty("[1]", options), "pretty1"),
               std::string{"[\n 1\n]"});
    }};

// @test clean.pretty.indent_limit
[[maybe_unused]] static const registrar test_clean_pretty_indent_limit{
    "clean.pretty.indent_limit", [] {
      reflect::json::clean::pretty_options options;
      options.indent = reflect::json::max_pretty_indent;
      const std::string pad(reflect::json::max_pretty_indent, ' ');
      check_eq(clean_ok(pretty("[1]", options), "indent at limit"),
               "[\n" + pad + "1\n]");

      options.indent = reflect::json::max_pretty_indent + 1U;
      expect_error(pretty("[1]", options), 0U, error_code::out_of_range,
                   "indent exceeds maximum supported value",
                   "indent above limit");
      options.indent = ~std::size_t{0};
      expect_error(pretty("[1]", options), 0U, error_code::out_of_range,
                   "indent exceeds maximum supported value",
                   "size_t-max indent");
    }};

// @test clean.pretty.nested
[[maybe_unused]] static const registrar test_clean_pretty_nested{
    "clean.pretty.nested", [] {
      check_eq(clean_ok(pretty(R"({"a":[{"b":[true,false]},[]]})"), "nested"),
               std::string{"{\n  \"a\": [\n    {\n      \"b\": [\n        "
                           "true,\n        false\n      ]\n    },\n    []\n  "
                           "]\n}"});
      check_eq(clean_ok(pretty(R"([[[[1]]]])"), "deep"),
               std::string{"[\n  [\n    [\n      [\n        1\n      ]\n    "
                           "]\n  ]\n]"});
    }};

// @test clean.pretty.sort_keys
[[maybe_unused]] static const registrar test_clean_pretty_sort_keys{
    "clean.pretty.sort_keys", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"b":1,"a":{"d":2,"c":3}})", options),
                        "sorted"),
               std::string{"{\n  \"a\": {\n    \"c\": 3,\n    \"d\": 2\n  },\n  "
                           "\"b\": 1\n}"});
      check_eq(clean_ok(pretty(R"({"b":1,"a":2,"B":3})", options),
                        "sorted byte order"),
               std::string{"{\n  \"B\": 3,\n  \"a\": 2,\n  \"b\": 1\n}"});
    }};

// @test clean.pretty.sort_decoded_keys
[[maybe_unused]] static const registrar test_clean_pretty_sort_decoded_keys{
    "clean.pretty.sort_decoded_keys", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"\u0062":1,"a":2})", options),
                        "decoded sort"),
               std::string{"{\n  \"a\": 2,\n  \"\\u0062\": 1\n}"});
      check_eq(clean_ok(pretty(R"({"z":1,"a":2,"z":3})", options),
                        "stable duplicate sort"),
               std::string{"{\n  \"a\": 2,\n  \"z\": 1,\n  \"z\": 3\n}"});
    }};

// @test clean.pretty.trailing_newline
[[maybe_unused]] static const registrar test_clean_pretty_trailing_newline{
    "clean.pretty.trailing_newline", [] {
      reflect::json::clean::pretty_options options;
      options.trailing_newline = true;
      check_eq(clean_ok(pretty("[1]", options), "pretty newline"),
               std::string{"[\n  1\n]\n"});
      check_eq(clean_ok(pretty("null", options), "scalar newline"),
               std::string{"null\n"});
      options.trailing_newline = false;
      check_eq(clean_ok(pretty("[1]", options), "pretty no newline"),
               std::string{"[\n  1\n]"});
    }};

// @test clean.pretty.preserves_tokens
[[maybe_unused]] static const registrar test_clean_pretty_preserves_tokens{
    "clean.pretty.preserves_tokens", [] {
      check_eq(clean_ok(pretty(R"({"a":1.0e+2,"b":"\/\u0041"})"), "lexemes"),
               std::string{"{\n  \"a\": 1.0e+2,\n  \"b\": \"\\/\\u0041\"\n}"});
      check_eq(clean_ok(pretty(R"({"a":1,"a":2})"), "duplicates"),
               std::string{"{\n  \"a\": 1,\n  \"a\": 2\n}"});
    }};

// @test clean.pretty.errors
[[maybe_unused]] static const registrar test_clean_pretty_errors{
    "clean.pretty.errors", [] {
      expect_error(pretty("{" ), 1, error_code::unexpected_eof,
                   "unexpected end of input in object", "unterminated pretty");
      expect_error(pretty("[1 2]"), 3, error_code::syntax,
                   "expected ',' or ']' in array", "separator pretty");
      expect_error(pretty("{\"a\":}"), 5, error_code::syntax,
                   "unexpected token", "missing value pretty");
      expect_error(pretty("01"), 1, error_code::invalid_number,
                   "invalid number: leading zero", "leading zero pretty");
    }};

// @test clean.canonical.key_order
[[maybe_unused]] static const registrar test_clean_canonical_key_order{
    "clean.canonical.key_order", [] {
      check_eq(clean_ok(canonical(R"({ "b" : 2 , "a" : 1 })"), "canonical"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(clean_ok(canonical(R"({"z":0,"a":1,"m":2,"B":3,"0":4})"),
                        "byte order"),
               std::string{R"({"0":4,"B":3,"a":1,"m":2,"z":0})"});
      check_eq(clean_ok(canonical(
                   R"({"b":{"d":1,"c":[{"y":1,"x":2}]},"a":null})"),
                   "nested canonical"),
               std::string{R"({"a":null,"b":{"c":[{"x":2,"y":1}],"d":1}})"});
    }};

// @test clean.canonical.escaped_keys
[[maybe_unused]] static const registrar test_clean_canonical_escaped_keys{
    "clean.canonical.escaped_keys", [] {
      check_eq(clean_ok(canonical(R"({"\u0062":1,"a":2})"), "escaped key"),
               std::string{R"({"a":2,"b":1})"});
      check_eq(clean_ok(canonical(R"({"a\/b":1,"a~b":2})"), "escape keys"),
               std::string{R"({"a/b":1,"a~b":2})"});
      check_eq(clean_ok(canonical(R"({"\u00e9":1,"e":2})"), "unicode sort"),
               std::string{"{\"e\":2,\"\xc3\xa9\":1}"});
    }};

// @test clean.canonical.string_escapes
[[maybe_unused]] static const registrar test_clean_canonical_string_escapes{
    "clean.canonical.string_escapes", [] {
      check_eq(clean_ok(canonical(R"("\u0041\u0062")"), "unicode simple"),
               std::string{R"("Ab")"});
      check_eq(clean_ok(canonical(R"("\/")"), "slash"),
               std::string{R"("/")"});
      check_eq(clean_ok(canonical(R"("\\")"), "backslash"),
               std::string{R"("\\")"});
      check_eq(clean_ok(canonical(R"("\"")"), "quote"),
               std::string{R"("\"")"});
      check_eq(clean_ok(canonical(R"("\b\f\n\r\t")"), "short escapes"),
               std::string{R"("\b\f\n\r\t")"});
      check_eq(clean_ok(canonical(R"("\u0000\u0001\u001f")"), "controls"),
               std::string{R"("\u0000\u0001\u001f")"});
      check_eq(clean_ok(canonical(R"("\u0022\u005c")"), "escaped quote"),
               std::string{R"("\"\\")"});
      check_eq(clean_ok(canonical("\"\xc3\xa9\""), "utf8 kept"),
               std::string{"\"\xc3\xa9\""});
    }};

// @test clean.canonical.ascii_only
[[maybe_unused]] static const registrar test_clean_canonical_ascii_only{
    "clean.canonical.ascii_only", [] {
      reflect::json::clean::canonical_options options;
      options.ascii_only = true;
      check_eq(clean_ok(canonical("\"\xc3\xa9\"", options), "2-byte"),
               std::string{"\"\\u00e9\""});
      check_eq(clean_ok(canonical("\"\xe2\x82\xac\"", options), "3-byte"),
               std::string{"\"\\u20ac\""});
      check_eq(clean_ok(canonical("\"\xf0\x9f\x98\x80\"", options), "4-byte"),
               std::string{"\"\\ud83d\\ude00\""});
      check_eq(clean_ok(canonical(R"("\u00e9")", options), "escaped"),
               std::string{"\"\\u00e9\""});
      check_eq(clean_ok(canonical(R"("\u000a")", options), "control"),
               std::string{R"("\n")"});
    }};

// @test clean.canonical.number_integers
[[maybe_unused]] static const registrar test_clean_canonical_number_integers{
    "clean.canonical.number_integers", [] {
      check_eq(clean_ok(canonical("0"), "0"), std::string{"0"});
      check_eq(clean_ok(canonical("-0"), "-0"), std::string{"0"});
      check_eq(clean_ok(canonical("42"), "42"), std::string{"42"});
      check_eq(clean_ok(canonical("-42"), "-42"), std::string{"-42"});
      check_eq(clean_ok(canonical("9223372036854775807"), "max"),
               std::string{"9223372036854775807"});
      check_eq(clean_ok(canonical("-9223372036854775808"), "min"),
               std::string{"-9223372036854775808"});
      check_eq(clean_ok(canonical("[ 1 , -2 , 0 ]"), "array"),
               std::string{"[1,-2,0]"});
    }};

// @test clean.canonical.number_floats
[[maybe_unused]] static const registrar test_clean_canonical_number_floats{
    "clean.canonical.number_floats", [] {
      check_eq(clean_ok(canonical("1.0"), "1.0"), std::string{"1"});
      check_eq(clean_ok(canonical("1.50"), "1.50"), std::string{"1.5"});
      check_eq(clean_ok(canonical("0.0"), "0.0"), std::string{"0"});
      check_eq(clean_ok(canonical("-0.0"), "-0.0"), std::string{"0"});
      check_eq(clean_ok(canonical("1e2"), "1e2"), std::string{"100"});
      check_eq(clean_ok(canonical("1e-2"), "1e-2"), std::string{"0.01"});
      check_eq(clean_ok(canonical("-2.5e1"), "-2.5e1"), std::string{"-25"});
      check_eq(clean_ok(canonical("1e-400"), "underflow"),
               std::string{"0"});
      check_eq(clean_ok(canonical("-1e-400"), "negative underflow"),
               std::string{"0"});
    }};

// @test clean.canonical.number_errors
[[maybe_unused]] static const registrar test_clean_canonical_number_errors{
    "clean.canonical.number_errors", [] {
      expect_error(canonical("1e400"), 0, error_code::number_out_of_range,
                   "number out of range", "overflow");
      expect_error(canonical("[1, 1e999]"), 4,
                   error_code::number_out_of_range, "number out of range",
                   "overflow nested");
      expect_error(canonical("-1e400"), 0, error_code::number_out_of_range,
                   "number out of range", "negative overflow");
    }};

// @test clean.canonical.duplicates_last_wins
[[maybe_unused]] static const registrar test_clean_canonical_duplicates_last{
    "clean.canonical.duplicates_last_wins", [] {
      check_eq(clean_ok(canonical(R"({"a":1,"a":2})"), "last"),
               std::string{R"({"a":2})"});
      check_eq(clean_ok(canonical(R"({"a":1,"b":2,"a":3,"b":4})"), "last2"),
               std::string{R"({"a":3,"b":4})"});
      check_eq(clean_ok(canonical(R"({"a":1,"\u0061":2})"), "escaped dup"),
               std::string{R"({"a":2})"});
    }};

// @test clean.canonical.duplicates_first_wins
[[maybe_unused]] static const registrar test_clean_canonical_duplicates_first{
    "clean.canonical.duplicates_first_wins", [] {
      reflect::json::clean::canonical_options options;
      options.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(R"({"a":1,"a":2})", options), "first"),
               std::string{R"({"a":1})"});
      check_eq(clean_ok(canonical(R"({"a":1,"b":2,"a":3})", options),
                        "first2"),
               std::string{R"({"a":1,"b":2})"});
    }};

// @test clean.canonical.duplicates_reject
[[maybe_unused]] static const registrar test_clean_canonical_duplicates_reject{
    "clean.canonical.duplicates_reject", [] {
      reflect::json::clean::canonical_options options;
      options.duplicates = reflect::engine::format::duplicate_keys::reject;
      expect_error(canonical(R"({"a":1,"a":2})", options), 7,
                   error_code::duplicate_key, "duplicate object key",
                   "reject duplicate");
      expect_error(canonical(R"({"a":1,"b":2,"a":3})", options), 13,
                   error_code::duplicate_key, "duplicate object key",
                   "reject duplicate later");
      check_eq(clean_ok(canonical(R"({"a":1,"b":2})", options), "unique"),
               std::string{R"({"a":1,"b":2})"});
    }};

// @test clean.canonical.empty_and_scalars
[[maybe_unused]] static const registrar test_clean_canonical_empty_scalars{
    "clean.canonical.empty_and_scalars", [] {
      check_eq(clean_ok(canonical("null"), "null"), std::string{"null"});
      check_eq(clean_ok(canonical(" true "), "true"), std::string{"true"});
      check_eq(clean_ok(canonical("false"), "false"), std::string{"false"});
      check_eq(clean_ok(canonical("[]"), "[]"), std::string{"[]"});
      check_eq(clean_ok(canonical("{}"), "{}"), std::string{"{}"});
      check_eq(clean_ok(canonical(R"([[],{},null])"), "nested empties"),
               std::string{"[[],{},null]"});
    }};

// @test clean.canonical.idempotent
[[maybe_unused]] static const registrar test_clean_canonical_idempotent{
    "clean.canonical.idempotent", [] {
      const std::string samples[] = {
          R"({"b":[1.0,{"d":true,"c":null}],"a":"\u0041"})",
          R"([1e2,-0.0,"\u00e9","\/"])",
          R"({"x":{"y":{"z":[3,2,1]}}})",
          R"([[],[{}],{"a":[]}])",
      };
      for (const std::string& sample : samples) {
        const std::string first = clean_ok(canonical(sample), "canonical");
        const std::string second =
            clean_ok(canonical(first), "canonical second");
        check_eq(second, first);
      }
    }};

// @test clean.canonical.errors
[[maybe_unused]] static const registrar test_clean_canonical_errors{
    "clean.canonical.errors", [] {
      expect_error(canonical("{\"a\":}"), 5, error_code::syntax,
                   "unexpected token", "missing value");
      expect_error(canonical("[1,]"), 3, error_code::syntax,
                   "trailing comma in array", "trailing comma");
      expect_error(canonical("\"\\u12zz\""), 5, error_code::invalid_escape,
                   "invalid hex digit in \\u escape", "bad escape");
      expect_error(canonical("\"a\x01\""), 2, error_code::invalid_string,
                   "invalid control character in string", "control char");
      expect_error(canonical("01"), 1, error_code::invalid_number,
                   "invalid number: leading zero", "leading zero");
      expect_error(canonical("{\"a\" 1}"), 5, error_code::syntax,
                   "expected ':' after object key", "missing colon");
    }};

// @test clean.prune.default
[[maybe_unused]] static const registrar test_clean_prune_default{
    "clean.prune.default", [] {
      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{},"d":1})"), "prune"),
               std::string{R"({"d":1})"});
      check_eq(clean_ok(prune(
                   R"({"a":null,"b":[],"c":{},"d":[null,{}],"e":{"x":null},"f":0,"g":false,"h":""})"),
                   "prune mixed"),
               std::string{R"({"f":0,"g":false,"h":""})"});
      check_eq(clean_ok(prune(R"([null,[],{},[null],{"a":null}])"), "array"),
               std::string{"[]"});
      check_eq(clean_ok(prune(R"({"keep":{"a":1,"b":null}})"), "nested"),
               std::string{R"({"keep":{"a":1}})"});
    }};

// @test clean.prune.root_cases
[[maybe_unused]] static const registrar test_clean_prune_root_cases{
    "clean.prune.root_cases", [] {
      check_eq(clean_ok(prune("null"), "root null"), std::string{"null"});
      check_eq(clean_ok(prune("[null]"), "root array"), std::string{"[]"});
      check_eq(clean_ok(prune(R"({"a":null})"), "root object"),
               std::string{"{}"});
      check_eq(clean_ok(prune("42"), "root int"), std::string{"42"});
      check_eq(clean_ok(prune("\"x\""), "root string"), std::string{"\"x\""});
    }};

// @test clean.prune.options
[[maybe_unused]] static const registrar test_clean_prune_options{
    "clean.prune.options", [] {
      reflect::json::clean::prune_options options;
      options.remove_nulls = false;
      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{},"d":[null]})",
                              options),
                        "keep null"),
               std::string{R"({"a":null,"d":[null]})"});
      options.remove_nulls = true;
      options.remove_empty_arrays = false;
      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{}})", options),
                        "keep arrays"),
               std::string{R"({"b":[]})"});
      options.remove_empty_arrays = true;
      options.remove_empty_objects = false;
      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{},"d":{"x":null}})",
                              options),
                        "keep objects"),
               std::string{R"({"c":{},"d":{}})"});
      options.remove_nulls = false;
      options.remove_empty_arrays = false;
      options.remove_empty_objects = false;
      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{}})", options),
                        "keep all"),
               std::string{R"({"a":null,"b":[],"c":{}})"});
    }};

// @test clean.prune.preserves_order_and_escapes
[[maybe_unused]] static const registrar test_clean_prune_preserves{
    "clean.prune.preserves_order_and_escapes", [] {
      check_eq(clean_ok(prune(
                   R"({"z":1,"a":{"y":"\u00e9","x":null},"m":"\/"})"),
                   "order"),
               std::string{"{\"z\":1,\"a\":{\"y\":\"\xc3\xa9\"},\"m\":\"/\"}"});
      check_eq(clean_ok(prune(R"({"b":1.50,"a":1.0})"), "numbers"),
               std::string{R"({"b":1.5,"a":1})"});
      check_eq(clean_ok(prune(R"({"a":1,"a":2,"b":"\u00e9"})"),
                        "duplicates"),
               std::string{"{\"a\":2,\"b\":\"\xc3\xa9\"}"});
    }};

// @test clean.prune.errors
[[maybe_unused]] static const registrar test_clean_prune_errors{
    "clean.prune.errors", [] {
      expect_error(prune("{"), 1, error_code::unexpected_eof,
                   "unterminated object", "prune malformed");
      expect_error(prune("[1,"), 3, error_code::unexpected_eof,
                   "unexpected end of input", "prune array eof");
      expect_error(prune("{\"a\":}"), 5, error_code::syntax,
                   "expected value", "prune missing value");
    }};

// @test clean.merge.objects_default
[[maybe_unused]] static const registrar test_clean_merge_objects_default{
    "clean.merge.objects_default", [] {
      check_eq(clean_ok(merge(
                   R"({"a":1,"b":{"x":1,"y":2}})",
                   R"({"b":{"y":3,"z":4},"c":5})"),
                   "merge default"),
               std::string{R"({"a":1,"b":{"x":1,"y":3,"z":4},"c":5})"});
      check_eq(clean_ok(merge(R"({"a":1})", R"({"b":2})"), "disjoint"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(clean_ok(merge(R"({"a":{"x":1}})", R"({"a":{"y":2}})"),
                        "nested"),
               std::string{R"({"a":{"x":1,"y":2}})"});
    }};

// @test clean.merge.prefer_left
[[maybe_unused]] static const registrar test_clean_merge_prefer_left{
    "clean.merge.prefer_left", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::prefer_left;
      check_eq(clean_ok(merge(R"({"a":1})", R"({"a":2})", options), "left"),
               std::string{R"({"a":1})"});
      check_eq(clean_ok(merge(R"({"a":[1,2]})", R"({"a":[3]})", options),
                        "left array"),
               std::string{R"({"a":[1,2]})"});
      check_eq(clean_ok(merge(R"({"a":{"x":1}})",
                              R"({"a":{"x":2,"y":3}})", options),
                        "left nested"),
               std::string{R"({"a":{"x":1,"y":3}})"});
    }};

// @test clean.merge.prefer_right
[[maybe_unused]] static const registrar test_clean_merge_prefer_right{
    "clean.merge.prefer_right", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::prefer_right;
      check_eq(clean_ok(merge(R"({"a":1})", R"({"a":2})", options), "right"),
               std::string{R"({"a":2})"});
      check_eq(clean_ok(merge(R"({"a":{"x":1}})", R"({"a":[1]})", options),
                        "right array"),
               std::string{R"({"a":[1]})"});
      check_eq(clean_ok(merge(R"([1,2])", R"({"a":1})", options),
                        "right type"),
               std::string{R"({"a":1})"});
    }};

// @test clean.merge.reject_conflict
[[maybe_unused]] static const registrar test_clean_merge_reject_conflict{
    "clean.merge.reject_conflict", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::reject;
      auto result =
          merge(R"({"a":{"b":1}})", R"({"a":{"b":2}})", options);
      check(!result, "reject conflict fails");
      if (!result) {
        check_eq(result.error().code, error_code::conflict);
        check_eq(result.error().path, std::string{"/a/b"});
        check_eq(result.error().message, std::string{"merge conflict"});
      }
      auto root_conflict = merge("1", "2", options);
      check(!root_conflict, "root conflict fails");
      if (!root_conflict) {
        check_eq(root_conflict.error().code, error_code::conflict);
        check_eq(root_conflict.error().path, std::string{});
      }
      auto escaped = merge(R"({"a/b":1})", R"({"a/b":2})", options);
      check(!escaped, "escaped path conflict");
      if (!escaped) {
        check_eq(escaped.error().path, std::string{"/a~1b"});
      }
      auto equal = merge(R"({"a":1,"b":[1,2]})", R"({"b":[1,2],"a":1})",
                         options);
      check(equal.has_value(), "equal values do not conflict");
      if (equal) {
        check_eq(*equal, std::string{R"({"a":1,"b":[1,2]})"});
      }
    }};

// @test clean.merge.conflict_kinds
[[maybe_unused]] static const registrar test_clean_merge_conflict_kinds{
    "clean.merge.conflict_kinds", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::reject;
      check(!merge("1", "1.0", options), "integer vs float conflict");
      check(!merge("null", "false", options), "null vs bool conflict");
      check(!merge("[1]", "[1,2]", options), "array length conflict");
      auto arrays = merge("[1,2]", "[3]", options);
      check(!arrays, "arrays conflict without concat");
      options.concat_arrays = true;
      auto concatenated = merge("[1,2]", "[3]", options);
      check(concatenated.has_value(), "arrays concat");
      if (concatenated) {
        check_eq(*concatenated, std::string{"[1,2,3]"});
      }
      options.policy = conflict_policy::prefer_right;
      auto nested = merge(R"({"a":[1],"b":2})", R"({"a":[3],"b":4})",
                          options);
      check(nested.has_value(), "nested concat prefer right");
      if (nested) {
        check_eq(*nested, std::string{R"({"a":[1,3],"b":4})"});
      }
    }};

// @test clean.merge.errors
[[maybe_unused]] static const registrar test_clean_merge_errors{
    "clean.merge.errors", [] {
      expect_error(merge("{", "{}"), 1, error_code::unexpected_eof,
                   "unterminated object", "merge left error");
      expect_error(merge("{}", "[1,]"), 3, error_code::syntax,
                   "expected value", "merge right error");
      expect_error(merge("x", "{}"), 0, error_code::syntax,
                   "expected value", "merge left invalid");
    }};

// @test clean.merge.roundtrip_and_order
[[maybe_unused]] static const registrar test_clean_merge_roundtrip{
    "clean.merge.roundtrip_and_order", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::prefer_left;
      check_eq(clean_ok(merge(
                   R"({"z":"\u00e9","a":1,"list":[true,null]})",
                   R"({"a":9,"new":false})", options),
                   "merge roundtrip"),
               std::string{"{\"z\":\"\xc3\xa9\",\"a\":1,\"list\":[true,null],"
                           "\"new\":false}"});
      check_eq(clean_ok(merge(" null ", " null "), "null merge"),
               std::string{"null"});
    }};

// @test clean.fingerprint.known_vectors
[[maybe_unused]] static const registrar test_clean_fingerprint_vectors{
    "clean.fingerprint.known_vectors", [] {
      const digest null_digest = *fingerprint("null");
      check_eq(null_digest.value, std::uint64_t{0x5b9bc4ba528108e4ULL});
      check_eq(null_digest.hex(), std::string{"5b9bc4ba528108e4"});
      const digest object_digest = *fingerprint(R"({"b":2, "a":1})");
      check_eq(object_digest.value, std::uint64_t{0xa0ebc03bdc71de7bULL});
      check_eq(object_digest.hex(), std::string{"a0ebc03bdc71de7b"});
      const digest list_digest = *fingerprint(R"([1.50, "x", true])");
      check_eq(list_digest.value, std::uint64_t{0x77fb820ba9a52befULL});
      const digest nested_digest =
          *fingerprint(R"({"a":[1,2],"b":{"c":"d"}})");
      check_eq(nested_digest.value, std::uint64_t{0x30e55ad89c690944ULL});
      check_eq((*fingerprint("0")).hex(), std::string{"af63ad4c86019caf"});
    }};

// @test clean.fingerprint.invariance
[[maybe_unused]] static const registrar test_clean_fingerprint_invariance{
    "clean.fingerprint.invariance", [] {
      const digest first = *fingerprint(R"({ "b" : [ 1 , 2 ] , "a" : 1 })");
      const digest second = *fingerprint(R"({"a":1,"b":[1,2]})");
      check(first == second, "whitespace and key order invariant");
      const digest third = *fingerprint(R"({"a":1.0,"b":[1.0,2.0]})");
      check(first == third, "number normalization invariant");
      const digest different = *fingerprint(R"({"a":2,"b":[1,2]})");
      check(first != different, "value change changes digest");
      const digest unicode_a = *fingerprint(R"("\u0041")");
      const digest unicode_b = *fingerprint("\"A\"");
      check(unicode_a == unicode_b, "unicode escape normalization");
      check_eq((*fingerprint(" 1.0 ")).hex(), (*fingerprint("1")).hex());
    }};

// @test clean.fingerprint.matches_fnv_of_canonical
[[maybe_unused]] static const registrar test_clean_fingerprint_matches_fnv{
    "clean.fingerprint.matches_fnv_of_canonical", [] {
      const std::string samples[] = {
          R"({"b":2,"a":1})",
          R"([true,false,null,"x",1.5])",
          R"({"nested":{"k":"\u00e9"},"z":[0,-1]})",
          R"("plain")",
          R"({"a":1,"a":2})",
      };
      for (const std::string& sample : samples) {
        const std::string canon = clean_ok(canonical(sample), "canonical");
        const digest got = *fingerprint(sample);
        check_eq(got.value, fnv1a64(canon));
        check_eq(got.hex(), hex64(fnv1a64(canon)));
        check_eq(got.hex().size(), std::size_t{16});
      }
    }};

// @test clean.fingerprint.errors
[[maybe_unused]] static const registrar test_clean_fingerprint_errors{
    "clean.fingerprint.errors", [] {
      auto bad = fingerprint("[1,");
      check(!bad, "fingerprint malformed fails");
      if (!bad) {
        check_eq(bad.error().code, error_code::unexpected_eof);
        check_eq(bad.error().offset, std::size_t{3});
      }
      auto overflow = fingerprint("1e999");
      check(!overflow, "fingerprint overflow fails");
      if (!overflow) {
        check_eq(overflow.error().code, error_code::number_out_of_range);
      }
    }};

// @test clean.shape.scalars
[[maybe_unused]] static const registrar test_clean_shape_scalars{
    "clean.shape.scalars", [] {
      check_eq(clean_ok(shape("null"), "shape null"),
               std::string{R"({"type":"null"})"});
      check_eq(clean_ok(shape("true"), "shape bool"),
               std::string{R"({"type":"boolean"})"});
      check_eq(clean_ok(shape("1"), "shape int"),
               std::string{R"({"type":"integer"})"});
      check_eq(clean_ok(shape("1.5"), "shape float"),
               std::string{R"({"type":"number"})"});
      check_eq(clean_ok(shape("\"x\""), "shape string"),
               std::string{R"({"type":"string"})"});
    }};

// @test clean.shape.arrays
[[maybe_unused]] static const registrar test_clean_shape_arrays{
    "clean.shape.arrays", [] {
      check_eq(clean_ok(shape("[]"), "empty"),
               std::string{R"({"type":"array"})"});
      check_eq(clean_ok(shape("[1,2,3]"), "ints"),
               std::string{R"({"type":"array","items":{"type":"integer"}})"});
      check_eq(clean_ok(shape("[1,2.5]"), "number widen"),
               std::string{R"({"type":"array","items":{"type":"number"}})"});
      check_eq(clean_ok(shape("[1,\"x\"]"), "mixed"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
      check_eq(clean_ok(shape("[[1],[2.5]]"), "nested"),
               std::string{R"({"type":"array","items":{"type":"array","items":{"type":"number"}}})"});
      check_eq(clean_ok(shape("[[], [1]]"), "empty plus nonempty"),
               std::string{R"({"type":"array","items":{"type":"array","items":{"type":"integer"}}})"});
    }};

// @test clean.shape.objects
[[maybe_unused]] static const registrar test_clean_shape_objects{
    "clean.shape.objects", [] {
      check_eq(clean_ok(shape(R"({"b":1,"a":"x"})"), "sorted fields"),
               std::string{R"({"type":"object","fields":{"a":{"type":"string"},)"
                           R"("b":{"type":"integer"}},"required":["a","b"]})"});
      check_eq(clean_ok(shape("{}"), "empty object"),
               std::string{R"({"type":"object","fields":{},"required":[]})"});
      check_eq(clean_ok(shape(R"({"a/b":1,"a\"b":2})"), "escaped keys"),
               std::string{R"({"type":"object","fields":{"a\"b":{"type":"integer"},)"
                           R"("a/b":{"type":"integer"}},"required":["a\"b","a/b"]})"});
    }};

// @test clean.shape.object_arrays
[[maybe_unused]] static const registrar test_clean_shape_object_arrays{
    "clean.shape.object_arrays", [] {
      check_eq(clean_ok(shape(
                   R"([{"a":1,"b":2},{"a":3,"c":"x"}])"),
                   "merged objects"),
               std::string{R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},)"
                           R"("b":{"type":"integer"},"c":{"type":"string"}},"required":["a"]}})"});
      check_eq(clean_ok(shape(R"([{"a":1},{"a":2.5}])"), "field widen"),
               std::string{R"({"type":"array","items":{"type":"object","fields":)"
                           R"({"a":{"type":"number"}},"required":["a"]}})"});
      check_eq(clean_ok(shape(R"([{"a":1},{"b":2}])"), "no required"),
               std::string{R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},)"
                           R"("b":{"type":"integer"}},"required":[]}})"});
    }};

// @test clean.shape.mixed_nested
[[maybe_unused]] static const registrar test_clean_shape_mixed_nested{
    "clean.shape.mixed_nested", [] {
      check_eq(clean_ok(shape("[null,1]"), "null int"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
      check_eq(clean_ok(shape(R"({"a":[1,{"x":true}]})"), "object nested"),
               std::string{R"({"type":"object","fields":{"a":{"type":"array",)"
                           R"("items":{"type":"mixed"}}},"required":["a"]})"});
      check_eq(clean_ok(shape(R"({"a":null,"b":false})"), "null bool"),
               std::string{R"({"type":"object","fields":{"a":{"type":"null"},)"
                           R"("b":{"type":"boolean"}},"required":["a","b"]})"});
    }};

// @test clean.shape.direct_merge_edges
[[maybe_unused]] static const registrar test_clean_shape_direct_merge_edges{
    "clean.shape.direct_merge_edges", [] {
      check_eq(
          clean_ok(shape(R"([{"a":1},{"a":2.5,"b":"x"},{"b":true}])"),
                   "widen"),
          std::string{R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"number"},"b":{"type":"mixed"}},"required":[]}})"});
      check_eq(clean_ok(shape(R"([[[1]],[[2.5],[]]])"), "nested"),
               std::string{R"({"type":"array","items":{"type":"array","items":{"type":"array","items":{"type":"number"}}}})"});
      check_eq(
          clean_ok(shape(R"([{"o":{"a":1,"b":[true]},"n":null},)"
                         R"({"o":{"a":2.5,"c":"x"},"n":3}])"),
                   "nested object"),
          std::string{R"({"type":"array","items":{"type":"object","fields":{"n":{"type":"mixed"},"o":{"type":"object","fields":{"a":{"type":"number"},"b":{"type":"array","items":{"type":"boolean"}},"c":{"type":"string"}},"required":["a"]}},"required":["n","o"]}})"});
      check_eq(clean_ok(shape(R"([{"a":1},1,{"b":2}])"), "mixed"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
    }};

// @test clean.shape.deterministic
[[maybe_unused]] static const registrar test_clean_shape_deterministic{
    "clean.shape.deterministic", [] {
      const std::string input =
          R"({"z":[1,2],"a":{"y":"\u00e9","x":[true,null]},"m":2.5})";
      const std::string first = clean_ok(shape(input), "shape first");
      const std::string second = clean_ok(shape(input), "shape second");
      check_eq(second, first);
      auto nested = shape(first);
      check(nested.has_value(), "shape of shape succeeds");
      if (nested) {
        check(nested->find("\"type\":\"object\"") != std::string::npos,
              "shape of shape is an object shape");
        check(nested->find("\"fields\"") != std::string::npos,
              "shape of shape lists fields");
      }
    }};

// @test clean.shape.errors
[[maybe_unused]] static const registrar test_clean_shape_errors{
    "clean.shape.errors", [] {
      expect_error(shape(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "shape empty");
      expect_error(shape("[1,"), 3, error_code::unexpected_eof,
                   "unexpected end of input", "shape truncated");
      expect_error(shape(R"({"a":})"), 5, error_code::syntax,
                   "expected value", "shape missing value");
      expect_error(shape("1e999"), 0, error_code::number_out_of_range,
                   "number out of range", "shape overflow");
    }};

// @test clean.result_equivalence
[[maybe_unused]] static const registrar test_clean_result_equivalence{
    "clean.result_equivalence", [] {
      const std::string samples[] = {
          R"({"b":2,"a":1})",
          R"([1,2,3])",
          R"({"a":{"b":[true,false,null],"c":"\u00e9"},"d":{}, "e":[]})",
      };
      for (const std::string& sample : samples) {
        const std::string minified = clean_ok(minify(sample), "minify");
        const std::string canon = clean_ok(canonical(sample), "canonical");
        auto parsed_min = reflect::json::parse(minified);
        auto parsed_canon = reflect::json::parse(canon);
        check(parsed_min.has_value(), "minified parses");
        check(parsed_canon.has_value(), "canonical parses");
        if (parsed_min && parsed_canon) {
          check_eq(reflect::json::clean::fingerprint(minified).value(),
                   reflect::json::clean::fingerprint(canon).value());
        }
        const std::string formatted = clean_ok(pretty(sample), "pretty");
        check(reflect::json::parse(formatted).has_value(),
              "pretty output parses");
      }
    }};


template <class Result>
void expect_located_eof(const Result& value, std::size_t offset,
                        std::uint32_t line, std::uint32_t column,
                        std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != error_code::unexpected_eof ||
      std::string_view{error.message} != "unexpected end of input" ||
      error.line != line || error.column != column) {
    fail(std::string{what} + " wrong error: got offset=" +
         std::to_string(error.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(error.code)) + " line=" +
         std::to_string(error.line) + " column=" +
         std::to_string(error.column) + " message=" +
         quote(error.message) + " expected offset=" +
         std::to_string(offset) + " code=" +
         std::to_string(static_cast<unsigned int>(
             error_code::unexpected_eof)) +
         " line=" + std::to_string(line) + " column=" +
         std::to_string(column));
  }
}

// @test clean.edge.tiny_whitespace_boundaries
[[maybe_unused]] static const registrar test_clean_edge_tiny_whitespace{
    "clean.edge.tiny_whitespace_boundaries", [] {
      const auto check_all = [](std::string_view input, std::uint32_t line,
                                std::uint32_t column,
                                std::string_view what) {
        const std::size_t offset = input.size();
        expect_located_eof(minify(input), offset, line, column,
                           std::string{what} + " minify");
        expect_located_eof(pretty(input), offset, line, column,
                           std::string{what} + " pretty");
        expect_located_eof(canonical(input), offset, line, column,
                           std::string{what} + " canonical");
        expect_located_eof(prune(input), offset, line, column,
                           std::string{what} + " prune");
        expect_located_eof(fingerprint(input), offset, line, column,
                           std::string{what} + " fingerprint");
        expect_located_eof(shape(input), offset, line, column,
                           std::string{what} + " shape");
      };
      check_all("", 1U, 1U, "empty");
      check_all(" ", 1U, 2U, "single space");
      check_all("\t", 1U, 2U, "tab");
      check_all("\r", 1U, 2U, "cr");
      check_all("\n", 2U, 1U, "lf");
      check_all("\r\n", 2U, 1U, "crlf");
      check_all(" \t\r\n ", 2U, 2U, "mixed four byte cycle");
      check_all("  \n\t  ", 2U, 4U, "mixed with lf");
      check_all("\n\n  ", 3U, 3U, "two blank lines");

      std::string spaces_128(128, ' ');
      check_all(spaces_128, 1U, 129U, "128 spaces");
      std::string cycle_128;
      cycle_128.reserve(128);
      for (std::size_t i = 0; i < 128; ++i) {
        static constexpr char cycle[] = {' ', '\t', '\n', '\r'};
        cycle_128.push_back(cycle[i % 4U]);
      }
      check_eq(cycle_128.size(), std::size_t{128});
      check_all(cycle_128, 33U, 2U, "128 mixed whitespace");

      std::string spaces_129(129, ' ');
      check_all(spaces_129, 1U, 130U, "129 spaces");
      std::string cycle_129 = cycle_128;
      cycle_129.push_back('\n');
      check_all(cycle_129, 34U, 1U, "129 mixed whitespace");

      const std::string almost = std::string(128, ' ');
      expect_error(minify(almost + "x"), 128, error_code::invalid_literal,
                   "invalid literal", "non-ws scans at byte 128");
      std::string boundary_doc = std::string(127, ' ');
      boundary_doc.push_back('1');
      check_eq(clean_ok(minify(boundary_doc), "127 spaces doc"),
               std::string{"1"});
      std::string boundary_doc_129 = std::string(128, ' ');
      boundary_doc_129.push_back('1');
      check_eq(clean_ok(minify(boundary_doc_129), "128 spaces doc"),
               std::string{"1"});
      check_eq(clean_ok(pretty(boundary_doc_129), "pretty 128 spaces doc"),
               std::string{"1"});
    }};

// @test clean.edge.member_scratch_nested
[[maybe_unused]] static const registrar test_clean_edge_member_scratch{
    "clean.edge.member_scratch_nested", [] {
      check_eq(clean_ok(canonical(R"({"a":{"\u007a":1},"\u0062":2})"),
                        "nested release"),
               std::string{R"({"a":{"z":1},"b":2})"});
      check_eq(
          clean_ok(canonical(
              R"({"m":{"\u0062":1,"a":2},"\u0061":{"z":{"\u0062":3,"\u0061":4}},"b":5})"),
              "three levels"),
          std::string{R"({"a":{"z":{"a":4,"b":3}},"b":5,"m":{"a":2,"b":1}})"});
      check_eq(
          clean_ok(canonical(
              R"({"m":{"\u0062":1,"a":2},"\u0061":{"z":{"\u0062":3,"\u0061":4}},"b":5})"),
              "three levels repeat"),
          clean_ok(canonical(
              R"({"b":5,"\u0061":{"z":{"\u0061":4,"\u0062":3}},"m":{"a":2,"\u0062":1}})"),
              "reordered input"));
      check_eq(clean_ok(canonical(R"({"\u0061":1,"a":2,"\u0061":3})"),
                        "duplicate last"),
               std::string{R"({"a":3})"});
      reflect::json::clean::canonical_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(R"({"\u0061":1,"a":2,"\u0061":3})",
                                  first_wins),
                        "duplicate first"),
               std::string{R"({"a":1})"});
      check_eq(clean_ok(canonical(R"({"b":1,"\u0061":2,"a":3,"B":4})"),
                        "group last"),
               std::string{R"({"B":4,"a":3,"b":1})"});
      check_eq(clean_ok(canonical(R"({"b":1,"\u0061":2,"a":3,"B":4})",
                                  first_wins),
                        "group first"),
               std::string{R"({"B":4,"a":2,"b":1})"});
      check_eq(clean_ok(canonical(R"({"":1,"\u0000":2,"a":3})"),
                        "empty and nul keys"),
               std::string{"{\"\":1,\"\\u0000\":2,\"a\":3}"});
      reflect::json::clean::canonical_options ascii;
      ascii.ascii_only = true;
      check_eq(clean_ok(canonical("{\"\xc3\xa9\":{\"a\":1},\"b\":2}", ascii),
                        "nested ascii key"),
               std::string{R"({"b":2,"\u00e9":{"a":1}})"});

      reflect::json::clean::pretty_options sorted;
      sorted.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"b":1,"\u0061":2,"a":3,"b":4})", sorted),
                        "pretty stable duplicates"),
               std::string{"{\n  \"\\u0061\": 2,\n  \"a\": 3,\n"
                           "  \"b\": 1,\n  \"b\": 4\n}"});
      check_eq(clean_ok(pretty(R"({"z":{"\u0062":1,"a":2},"a":3})", sorted),
                        "pretty nested sort"),
               std::string{"{\n  \"a\": 3,\n  \"z\": {\n"
                           "    \"a\": 2,\n    \"\\u0062\": 1\n  }\n}"});

      constexpr std::size_t member_count = 32;
      std::string wide{"{"};
      std::string wide_expected{"{"};
      for (std::size_t step = 0; step < member_count; ++step) {
        const std::size_t index = (step * 11U) % member_count;
        if (step != 0) {
          wide.push_back(',');
        }
        wide += "\"m";
        wide.push_back(static_cast<char>('0' + (index / 10U)));
        wide.push_back(static_cast<char>('0' + (index % 10U)));
        wide += "\":";
        wide += std::to_string(index);
      }
      wide.push_back('}');
      for (std::size_t index = 0; index < member_count; ++index) {
        if (index != 0) {
          wide_expected.push_back(',');
        }
        wide_expected += "\"m";
        wide_expected.push_back(static_cast<char>('0' + (index / 10U)));
        wide_expected.push_back(static_cast<char>('0' + (index % 10U)));
        wide_expected += "\":";
        wide_expected += std::to_string(index);
      }
      wide_expected.push_back('}');
      check_eq(clean_ok(canonical(wide), "wide member scratch"),
               wide_expected);
    }};

// @test clean.edge.canonical.overflow_screen
[[maybe_unused]] static const registrar test_clean_edge_overflow_screen{
    "clean.edge.canonical.overflow_screen", [] {
      check_eq(clean_ok(canonical("1e307"), "1e307"),
               std::string{"1e+307"});
      check_eq(clean_ok(canonical("0.1e308"), "0.1e308"),
               std::string{"1e+307"});
      check_eq(clean_ok(canonical("1e308"), "1e308"),
               std::string{"1e+308"});
      check_eq(clean_ok(canonical("10e307"), "10e307"),
               std::string{"1e+308"});
      check_eq(clean_ok(canonical("0.0001e311"), "0.0001e311"),
               std::string{"1e+307"});
      check_eq(clean_ok(canonical("0.0001e312"), "0.0001e312"),
               std::string{"1e+308"});
      check_eq(clean_ok(canonical("1.7976931348623157e308"), "max double"),
               std::string{"1.7976931348623157e+308"});
      check_eq(clean_ok(canonical("1e-400"), "underflow"),
               std::string{"0"});
      check_eq(clean_ok(canonical("-1.5e-400"), "negative underflow"),
               std::string{"0"});
      check_eq(clean_ok(canonical("1e-999999999999999999999999"),
                        "huge negative exponent"),
               std::string{"0"});
      check_eq(clean_ok(canonical("1e-00000000000000000000000000000000000005"),
                        "padded negative exponent"),
               std::string{"1e-05"});
      check_eq(clean_ok(canonical("1e0000000000005"), "padded exponent"),
               std::string{"1e+05"});
      check_eq(clean_ok(canonical("0e999999999"), "zero huge exponent"),
               std::string{"0"});
      check_eq(clean_ok(canonical("-0.000e999999999"), "neg zero float exp"),
               std::string{"0"});
      check_eq(clean_ok(canonical("0.000e-999999999"), "zero underflow exp"),
               std::string{"0"});
      const std::string max_integer = "1" + std::string(308, '0');
      check_eq(clean_ok(canonical(max_integer), "309 digit integer"),
               std::string{"1e+308"});
      const std::string nines_308(308, '9');
      check_eq(clean_ok(canonical(nines_308), "308 nines"),
               std::string{"1e+308"});
      check_eq(clean_ok(canonical("9999999999999999999.0"),
                        "int64 overflow float"),
               std::string{"1e+19"});
      const std::string nines_309(309, '9');
      check_eq(clean_ok(canonical("0.0001e311"), "repeat 1e307"),
               clean_ok(canonical("1e307"), "repeat 1e307 canonical"));

      expect_error(canonical("1e309"), 0, error_code::number_out_of_range,
                   "number out of range", "1e309");
      expect_error(canonical("-1e309"), 0, error_code::number_out_of_range,
                   "number out of range", "-1e309");
      expect_error(canonical("0.0001e313"), 0,
                   error_code::number_out_of_range, "number out of range",
                   "0.0001e313");
      expect_error(canonical("1.7976931348623159e308"), 0,
                   error_code::number_out_of_range, "number out of range",
                   "just above max double");
      expect_error(canonical("2" + std::string(308, '0')), 0,
                   error_code::number_out_of_range, "number out of range",
                   "2e308 integer");
      expect_error(canonical(nines_309), 0,
                   error_code::number_out_of_range, "number out of range",
                   "309 nines");
      auto located = canonical("[0,\n 1e309]");
      check(!located.has_value(), "located overflow fails");
      if (!located) {
        const auto& error = located.error();
        check_eq(error.offset, std::size_t{5});
        check_eq(error.code, error_code::number_out_of_range);
        check_eq(error.line, std::uint32_t{2});
        check_eq(error.column, std::uint32_t{2});
        check_eq(std::string_view{error.message},
                 std::string_view{"number out of range"});
      }
      auto nested = canonical("[1e999, 1e309]");
      check(!nested.has_value(), "first overflow wins");
      if (!nested) {
        check_eq(nested.error().offset, std::size_t{1});
        check_eq(nested.error().code, error_code::number_out_of_range);
      }
    }};

// @test clean.edge.minify.small_boundaries
[[maybe_unused]] static const registrar test_clean_edge_minify_small{
    "clean.edge.minify.small_boundaries", [] {
      for (const std::size_t length : {std::size_t{511}, std::size_t{512},
                                       std::size_t{513}}) {
        std::string text(length - 2U, 'a');
        std::string document = "\"" + text + "\"";
        check_eq(document.size(), length);
        check_eq(clean_ok(minify(document), "string boundary minify"),
                 document);
      }
      std::string padded;
      padded.push_back('[');
      padded.append(100U, ' ');
      padded += "\"a b\\\"c\"";
      padded.append(100U, '\n');
      padded.push_back(']');
      check_eq(clean_ok(minify(padded), "small whitespace minify"),
               std::string{"[\"a b\\\"c\"]"});

      std::string escaped{"[\""};
      escaped.append(61U, 'a');
      escaped += "\\\"b\"";
      escaped.append(80U, ' ');
      escaped.push_back(']');
      std::string escaped_expected{"[\""};
      escaped_expected.append(61U, 'a');
      escaped_expected += "\\\"b\"]";
      check_eq(clean_ok(minify(escaped), "escape across small boundary"),
               escaped_expected);

      std::string exact_512{"["};
      exact_512.append(509U, ' ');
      exact_512 += "1]";
      check_eq(exact_512.size(), std::size_t{512});
      check_eq(clean_ok(minify(exact_512), "512 batch minify"),
               std::string{"[1]"});
      exact_512.push_back(' ');
      check_eq(exact_512.size(), std::size_t{513});
      check_eq(clean_ok(minify(exact_512), "513 heap minify"),
               std::string{"[1]"});

      const std::string small_pretty = clean_ok(pretty("[1,2,3,4,5,6]"),
                                                "pretty small");
      check_eq(small_pretty, std::string{"[\n  1,\n  2,\n  3,\n  4,\n"
                                         "  5,\n  6\n]"});
      const std::string large_pretty = clean_ok(pretty("[1,2,3,4,5,6,7,8]"),
                                                "pretty large");
      check_eq(large_pretty,
               std::string{"[\n  1,\n  2,\n  3,\n  4,\n  5,\n  6,\n"
                           "  7,\n  8\n]"});
      check_eq(clean_ok(prune(R"({"a":null})"), "prune small"),
               std::string{"{}"});
      check_eq(clean_ok(prune(R"({"a":1})"), "prune small keep"),
               std::string{"{\"a\":1}"});
      check_eq(clean_ok(prune(
                   R"({"keep":1,"drop":null,"empty":[],"nested":{"x":null,"y":2}})"),
                   "prune large"),
               std::string{"{\"keep\":1,\"nested\":{\"y\":2}}"});
    }};

// @test clean.edge.merge.concat_scratch
[[maybe_unused]] static const registrar test_clean_edge_merge_concat_scratch{
    "clean.edge.merge.concat_scratch", [] {
      reflect::json::clean::merge_options options;
      options.concat_arrays = true;
      options.policy = conflict_policy::reject;
      check_eq(clean_ok(merge("[]", "[]", options), "empty arrays"),
               std::string{"[]"});
      check_eq(clean_ok(merge("[]", "[1,2]", options), "left empty"),
               std::string{"[1,2]"});
      check_eq(clean_ok(merge("[1,2]", "[]", options), "right empty"),
               std::string{"[1,2]"});
      check_eq(clean_ok(merge("[1,2]", "[3]", options), "both values"),
               std::string{"[1,2,3]"});
      check_eq(clean_ok(merge("[ 1 , 2 ]", " [ 3 ] ", options),
                        "whitespace arrays"),
               std::string{"[1,2,3]"});
      check_eq(clean_ok(merge("[1]", "[1]", options), "duplicates concat"),
               std::string{"[1,1]"});
      check_eq(clean_ok(merge(R"(["a,b"])", R"([[1,2],{"x":[3,4]}])",
                              options),
                        "nested arrays"),
               std::string{R"(["a,b",[1,2],{"x":[3,4]}])"});
      check_eq(clean_ok(merge(R"({"a":[1],"b":2})",
                              R"({"a":[3],"c":4})", options),
                        "nested object concat"),
               std::string{R"({"a":[1,3],"b":2,"c":4})"});
      check_eq(clean_ok(merge(R"([null,true,""])", R"([{},[]])", options),
                        "mixed elements"),
               std::string{R"([null,true,"",{},[]])"});
      expect_error(merge("[1]", "{}", options), 0, error_code::conflict,
                   "merge conflict", "array object conflict");
      expect_error(merge("[1]", "1", options), 0, error_code::conflict,
                   "merge conflict", "scalar array conflict");
    }};

}  // namespace
