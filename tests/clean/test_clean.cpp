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


template <class Actual, class Expected>
void expect_eq_text(const Actual& actual, const Expected& expected) {
  if (!(actual == expected)) {
    reflect::test::fail("expected equality, actual " +
                        reflect::test::describe(actual) + ", expected " +
                        reflect::test::describe(expected));
  }
}

template <class Actual, class Expected>
void expect_eq_text(const Actual& actual, const Expected& expected,
                    std::string_view message) {
  if (!(actual == expected)) {
    reflect::test::fail(std::string{message} + ": expected equality, actual " +
                        reflect::test::describe(actual) + ", expected " +
                        reflect::test::describe(expected));
  }
}

// @test clean.shape.ordering_and_widening_regressions
[[maybe_unused]] static const registrar test_clean_shape_ordering_widening{
    "clean.shape.ordering_and_widening_regressions", [] {
      const std::string first = clean_ok(
          shape(R"({"z":1,"a":2,"m":3})"), "field order first");
      const std::string second = clean_ok(
          shape(R"({"m":3,"z":1,"a":2})"), "field order second");
      expect_eq_text(first, second, "object field order is insertion independent");
      expect_eq_text(
          first,
          std::string{
              R"({"type":"object","fields":{"a":{"type":"integer"},"m":{"type":"integer"},"z":{"type":"integer"}},"required":["a","m","z"]})"},
          "object fields sorted bytewise");

      expect_eq_text(
          clean_ok(
              shape(R"([{"z":1,"a":2},{"a":3,"m":4,"z":5}])"),
              "required intersection"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"m":{"type":"integer"},"z":{"type":"integer"}},"required":["a","z"]}})"},
          "array required intersection keeps sorted common fields");

      expect_eq_text(
          clean_ok(
              shape(R"([{"a":1,"b":2},{"a":2.5,"b":3},{"a":4,"b":5.5}])"),
              "all fields widen"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"number"},"b":{"type":"number"}},"required":["a","b"]}})"},
          "integer to number widen keeps required fields");

      expect_eq_text(
          clean_ok(
              shape(R"([{"a":1},{"a":2.5},{"a":"x"}])"),
              "field widens then mixes"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})"},
          "number then string widens field to mixed");

      expect_eq_text(
          clean_ok(
              shape(R"([{"n":1},{"n":true},{"n":null}])"),
              "field mixed null bool"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"n":{"type":"mixed"}},"required":["n"]}})"},
          "integer then boolean/null widens field to mixed");

      expect_eq_text(
          clean_ok(
              shape(R"([[],[{"b":1,"a":2}],[{"a":3,"c":4}]])"),
              "nested empty array merge"),
          std::string{
              R"({"type":"array","items":{"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"c":{"type":"integer"}},"required":["a"]}}})"},
          "nested empty array merge produces sorted fields");

      expect_eq_text(
          clean_ok(
              shape(R"([{"m":{"z":1,"b":2}},{"m":{"a":3,"y":4,"b":5}}])"),
              "nested object sorted insertion"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"m":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"y":{"type":"integer"},"z":{"type":"integer"}},"required":["b"]}},"required":["m"]}})"},
          "nested object merge sorts newly inserted fields");

      expect_eq_text(
          clean_ok(
              shape(R"([{"a":[]},{"a":{}}])"),
              "array object mixed"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})"},
          "array and object field shape mixes");
      expect_eq_text(
          clean_ok(shape(R"([{},{"a":1},{}])"), "empty records"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"}},"required":[]}})"},
          "empty objects clear required fields");
      expect_eq_text(
          clean_ok(shape(R"([{"a":[1]},{"a":[2.5]}])"), "array widen"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"array","items":{"type":"number"}}},"required":["a"]}})"},
          "array item integer to number widen");

      expect_eq_text(
          clean_ok(
              shape(R"([{"x":{"k":1,"z":2}},{"x":{"z":3,"k":4}},{"x":{"k":5,"a":6}}])"),
              "nested reorder"),
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"x":{"type":"object","fields":{"a":{"type":"integer"},"k":{"type":"integer"},"z":{"type":"integer"}},"required":["k"]}},"required":["x"]}})"},
          "reordered nested objects preserve sorted fields and required");

      const std::string repeated =
          clean_ok(shape(R"([{"a":1,"b":{"c":[1,2.5]}},{"b":{"c":[3]},"a":4}])"),
                   "repeated merge");
      expect_eq_text(
          repeated,
          std::string{
              R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"object","fields":{"c":{"type":"array","items":{"type":"number"}}},"required":["c"]}},"required":["a","b"]}})"},
          "nested merge result deterministic");
      check(reflect::json::parse(repeated).has_value(),
            "shape output is valid JSON");
    }};


// @test clean.small_documents.operations_boundaries
[[maybe_unused]] static const registrar test_clean_small_document_boundaries{
    "clean.small_documents.operations_boundaries", [] {
      const std::size_t whitespace_lengths[] = {
          0U,   1U,   2U,   7U,   15U,  31U,  63U,  64U,  127U,
          128U, 129U, 130U, 255U, 257U, 511U, 512U, 513U, 600U,
      };
      for (const std::size_t length : whitespace_lengths) {
        std::string input(length, ' ');
        if (length > 1U) {
          input[0] = '\t';
          input[length / 2U] = '\n';
          input.back() = '\r';
        }
        expect_error(minify(input), length, error_code::unexpected_eof,
                     "unexpected end of input", "whitespace minify");
        expect_error(pretty(input), length, error_code::unexpected_eof,
                     "unexpected end of input", "whitespace pretty");
        expect_error(canonical(input), length, error_code::unexpected_eof,
                     "unexpected end of input", "whitespace canonical");
        expect_error(prune(input), length, error_code::unexpected_eof,
                     "unexpected end of input", "whitespace prune");
        expect_error(shape(input), length, error_code::unexpected_eof,
                     "unexpected end of input", "whitespace shape");
      }

      const std::string tiny_document =
          R"({"a":1,"b":[true,false,null],"c":"text"})";
      for (std::size_t extra = 0U; extra <= 24U; ++extra) {
        const std::size_t leading = extra / 2U;
        std::string padded(leading, ' ');
        padded += tiny_document;
        padded.append(extra - leading, ' ');
        check_eq(clean_ok(minify(padded), "padded minify"), tiny_document);
        const std::string pretty_text = clean_ok(pretty(padded), "padded pretty");
        check(reflect::json::parse(pretty_text).has_value(),
              "padded pretty output parses");
        const std::string canonical_text =
            clean_ok(canonical(padded), "padded canonical");
        check(reflect::json::parse(canonical_text).has_value(),
              "padded canonical output parses");
        const std::string shape_text = clean_ok(shape(padded), "padded shape");
        check(reflect::json::parse(shape_text).has_value(),
              "padded shape output parses");
      }

      const std::size_t boundary_lengths[] = {510U, 511U, 512U, 513U, 514U};
      for (const std::size_t total : boundary_lengths) {
        const std::string_view core = R"({"a":1})";
        std::string padded(total - core.size(), ' ');
        padded += core;
        check_eq(clean_ok(minify(padded), "boundary minify"),
                 std::string{core});
        check_eq(clean_ok(canonical(padded), "boundary canonical"),
                 std::string{core});
        check_eq(clean_ok(prune(padded), "boundary prune"),
                 std::string{core});
        check_eq(clean_ok(shape(padded), "boundary shape"),
                 std::string{
                     R"({"type":"object","fields":{"a":{"type":"integer"}},"required":["a"]})"});
        check_eq(clean_ok(pretty(padded), "boundary pretty"),
                 std::string{"{\n  \"a\": 1\n}"});
        const std::string pretty_newline = clean_ok(
            pretty(padded, [] {
              reflect::json::clean::pretty_options options;
              options.trailing_newline = true;
              options.indent = 4U;
              return options;
            }()),
            "boundary pretty newline");
        check_eq(pretty_newline, std::string{"{\n    \"a\": 1\n}\n"});
      }

      const std::string_view minify_cases[][2] = {
          {" [ ] ", "[]"},
          {" { } ", "{}"},
          {"\n[1, 2, 3]\t", "[1,2,3]"},
          {"  true  ", "true"},
          {" false ", "false"},
          {" null ", "null"},
          {R"( "text" )", R"("text")"},
          {R"( { "k" : "a\nb\t\"q\"" } )", R"({"k":"a\nb\t\"q\""})"},
          {R"( [ { } , [ ] , true ] )", "[{},[],true]"},
      };
      for (const auto& entry : minify_cases) {
        check_eq(clean_ok(minify(entry[0]), "small minify table"),
                 std::string{entry[1]});
        const std::string pretty_text =
            clean_ok(pretty(entry[0]), "small pretty table");
        check(reflect::json::parse(pretty_text).has_value(),
              "small pretty table parses");
        const std::string canonical_text =
            clean_ok(canonical(entry[0]), "small canonical table");
        check(reflect::json::parse(canonical_text).has_value(),
              "small canonical table parses");
        const std::string prune_text =
            clean_ok(prune(entry[0]), "small prune table");
        check(reflect::json::parse(prune_text).has_value(),
              "small prune table parses");
      }

      check_eq(clean_ok(prune(R"({"a":null,"b":[],"c":{},"d":1})"),
                        "small prune"),
               std::string{R"({"d":1})"});
      check_eq(clean_ok(prune(R"([null,[],{},1,[null],{"a":null}])"),
                        "small prune array"),
               std::string{"[1]"} );
      check_eq(clean_ok(canonical(R"({"b":1,"a":2})"), "small canonical order"),
               std::string{R"({"a":2,"b":1})"});
      reflect::json::clean::canonical_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(R"({"a":1,"a":2})", first_wins),
                        "small canonical first wins"),
               std::string{R"({"a":1})"});
      check_eq(clean_ok(canonical(R"({"a":1,"a":2})"),
                        "small canonical last wins"),
               std::string{R"({"a":2})"});

      reflect::json::clean::pretty_options sorted;
      sorted.sort_keys = true;
      sorted.trailing_newline = true;
      check_eq(clean_ok(pretty(R"({"b":1,"a":2})", sorted),
                        "small pretty sorted"),
               std::string{"{\n  \"a\": 2,\n  \"b\": 1\n}\n"});
      reflect::json::clean::prune_options keep_nulls;
      keep_nulls.remove_nulls = false;
      check_eq(clean_ok(prune(R"({"a":null,"b":[]})", keep_nulls),
                        "small prune keep nulls"),
               std::string{R"({"a":null})"});

      std::string large_input(600, ' ');
      large_input += R"({"data":[1,2,3],"nested":{"flag":true}})";
      large_input.append(600, '\t');
      check_eq(clean_ok(minify(large_input), "large whitespace minify"),
               std::string{R"({"data":[1,2,3],"nested":{"flag":true}})"});
      check(reflect::json::parse(clean_ok(pretty(large_input), "large pretty"))
                .has_value(),
            "large pretty parses");
      check(reflect::json::parse(clean_ok(canonical(large_input),
                                          "large canonical"))
                .has_value(),
            "large canonical parses");
      check(reflect::json::parse(clean_ok(shape(large_input), "large shape"))
                .has_value(),
            "large shape parses");

      expect_error(minify("[1,]"), 3, error_code::syntax,
                   "trailing comma in array", "small bad trailing comma");
      expect_error(pretty(R"({"a" 1})"), 5, error_code::syntax,
                   "expected ':' after object key", "small bad colon");
      expect_error(canonical("1 2"), 2, error_code::trailing_data,
                   "trailing data after JSON value", "small bad trailing");
      expect_error(prune("tru"), 3, error_code::invalid_literal,
                   "invalid literal", "small bad literal prune");
      expect_error(shape("\"abc"), 4, error_code::invalid_string,
                   "unterminated string", "small bad string shape");
    }};

}  // namespace
