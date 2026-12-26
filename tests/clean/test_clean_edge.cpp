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
using reflect::test::check_ne;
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

void expect_failure(const reflect::engine::result<std::string>& value,
                    std::size_t offset, error_code code,
                    std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(*value));
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != code) {
    fail(std::string{what} + " wrong failure: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

void expect_failure_message(const reflect::engine::result<std::string>& value,
                            std::size_t offset, error_code code,
                            std::string_view message,
                            std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(*value));
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail(std::string{what} + " wrong failure: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

void expect_failure_line(const reflect::engine::result<std::string>& value,
                         std::size_t offset, error_code code,
                         std::uint32_t line, std::uint32_t column,
                         std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(*value));
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != code ||
      error.line != line || error.column != column) {
    fail(std::string{what} + " wrong failure: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " offset " + std::to_string(error.offset) + " line " +
         std::to_string(error.line) + " column " +
         std::to_string(error.column) + " expected offset " +
         std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " line " +
         std::to_string(line) + " column " + std::to_string(column));
  }
}

void expect_error_line(const reflect::engine::error& error,
                       std::size_t offset, error_code code,
                       std::uint32_t line, std::uint32_t column,
                       std::string_view what) {
  if (error.offset != offset || error.code != code ||
      error.line != line || error.column != column) {
    fail(std::string{what} + " wrong failure: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " offset " + std::to_string(error.offset) + " line " +
         std::to_string(error.line) + " column " +
         std::to_string(error.column) + " expected offset " +
         std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " line " +
         std::to_string(line) + " column " + std::to_string(column));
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

// @test clean.edge.minify_whitespace_forms
[[maybe_unused]] static const registrar test_clean_edge_minify_whitespace{
    "clean.edge.minify_whitespace_forms", [] {
      check_eq(clean_ok(minify("\r\n\t { \"a\" : [ 1 , 2 ] }\n\r\t"),
                        "crlf form"),
               std::string{"{\"a\":[1,2]}"});
      check_eq(clean_ok(minify(" [\n1\r,\t2 ] "), "mixed whitespace"),
               std::string{"[1,2]"});
      check_eq(clean_ok(minify("\r{\r\"k\"\r:\r\"v\"\r}\r"), "cr only"),
               std::string{"{\"k\":\"v\"}"});
      check_eq(clean_ok(minify("\n\n\ntrue\n\n"), "newlines scalar"),
               std::string{"true"});
      check_eq(clean_ok(minify("\t\"v\"\t"), "tabs scalar"),
               std::string{"\"v\""});
      check_eq(clean_ok(minify("[]"), "empty array"), std::string{"[]"});
      check_eq(clean_ok(minify("{}"), "empty object"), std::string{"{}"});
    }};

// @test clean.edge.minify.partial_block_carry
[[maybe_unused]] static const registrar test_clean_edge_minify_carry{
    "clean.edge.minify.partial_block_carry", [] {
      reflect::json::clean::detail::minify_state state;
      state.in_string = true;
      const std::uint64_t backslash = std::uint64_t{1} << 8U;
      reflect::json::clean::detail::minify_update_state(state, 9U, 0U,
                                                        backslash);
      check(state.in_string, "partial block stays in string");
      check(state.pending_escape, "partial block trailing escape carries");

      reflect::json::clean::detail::minify_update_state(state, 1U, 1U, 0U);
      check(state.in_string, "escaped quote does not close string");
      check(!state.pending_escape, "carry consumed by escaped byte");

      state.in_string = false;
      state.pending_escape = true;
      reflect::json::clean::detail::minify_update_state(state, 0U, 0U, 0U);
      check(state.pending_escape, "empty update preserves escape carry");
    }};

// @test clean.edge.minify.string_escapes
[[maybe_unused]] static const registrar test_clean_edge_minify_escapes{
    "clean.edge.minify.string_escapes", [] {
      check_eq(clean_ok(minify(R"("a\"b")"), "escaped quote"),
               std::string{R"("a\"b")"});
      check_eq(clean_ok(minify(R"("a\\ b")"), "escaped backslash"),
               std::string{R"("a\\ b")"});
      check_eq(clean_ok(minify(R"("a\\\"b")"), "backslash quote"),
               std::string{R"("a\\\"b")"});
      check_eq(clean_ok(minify(" [ \"x y\" , \"z\" ] "), "spaces in string"),
               std::string{"[\"x y\",\"z\"]"});
      check_eq(clean_ok(minify(R"("\u0020")"), "unicode space"),
               std::string{R"("\u0020")"});
      check_eq(clean_ok(minify(R"("a\/b")"), "escaped slash"),
               std::string{R"("a\/b")"});
      check_eq(clean_ok(minify(" \"\xc3\xa9\" "), "utf8"),
               std::string{"\"\xc3\xa9\""});
      check_eq(clean_ok(minify(" \"a\\tb\\nc\" "), "short escapes"),
               std::string{R"("a\tb\nc")"});
    }};

// @test clean.edge.minify.duplicate_keys_preserved
[[maybe_unused]] static const registrar test_clean_edge_minify_duplicates{
    "clean.edge.minify.duplicate_keys_preserved", [] {
      check_eq(clean_ok(minify(R"( { "b" : 1 , "a" : 2 , "b" : 3 , "a" : 4 } )"),
                        "duplicates"),
               std::string{R"({"b":1,"a":2,"b":3,"a":4})"});
      check_eq(clean_ok(minify(R"({"x":{"k":1,"k":2},"x":3})"), "nested"),
               std::string{R"({"x":{"k":1,"k":2},"x":3})"});
      check_eq(clean_ok(minify(R"({"a":1,"\u0061":2})"), "escaped duplicate"),
               std::string{R"({"a":1,"\u0061":2})"});
    }};

// @test clean.edge.minify.errors
[[maybe_unused]] static const registrar test_clean_edge_minify_errors{
    "clean.edge.minify.errors", [] {
      expect_failure_message(minify("   "), 3, error_code::unexpected_eof,
                             "unexpected end of input", "whitespace only");
      expect_failure_message(minify("{\"a\":1,}"), 7, error_code::syntax,
                             "trailing comma in object", "trailing object ");
      expect_failure_message(minify("{\"a\" 1}"), 5, error_code::syntax,
                             "expected ':' after object key", "missing colon");
      expect_failure_message(minify("tru"), 0, error_code::invalid_literal,
                             "invalid literal", "bad literal");
      expect_failure_message(minify("\"abc"), 0, error_code::invalid_string,
                             "unterminated string", "unterminated");
      expect_failure_message(minify("1 2"), 2, error_code::trailing_data,
                             "trailing data after JSON value", "trailing");
      auto scan_exp = reflect::json::scanner::build("1e");
      check(!scan_exp.has_value(), "scanner rejects bad exponent");
      if (!scan_exp) {
        check_eq(scan_exp.error().code, error_code::invalid_number);
        check_eq(scan_exp.error().offset, std::size_t{2});
      }
      expect_failure(minify("1e"), 2, error_code::invalid_number,
                     "bad exponent");
      expect_failure(minify("\"a\x01\""), 2, error_code::invalid_string,
                     "control in string");
      expect_failure(minify("\xc3"), 0, error_code::syntax,
                     "raw non ascii");
      expect_failure(minify("[1,]"), 3, error_code::syntax,
                     "array trailing comma");
    }};

// @test clean.edge.minify.diagnostics_location
[[maybe_unused]] static const registrar test_clean_edge_minify_location{
    "clean.edge.minify.diagnostics_location", [] {
      const std::string input = "{\n  \"a\": 1,\n  \"b\": ]\n}";
      auto parsed = minify(input);
      check(!parsed, "malformed multiline minify fails");
      if (!parsed) {
        check_eq(parsed.error().line, std::uint32_t{3});
        check_eq(parsed.error().column, std::uint32_t{8});
        check_eq(parsed.error().offset, input.find(']'));
        const std::string formatted =
            reflect::engine::format_error(input, parsed.error());
        check(formatted.find("line 3, column 8") != std::string::npos,
              "minify diagnostic line");
        check(formatted.find("  \"b\": ]") != std::string::npos,
              "minify diagnostic snippet");
        check(formatted.find("^") != std::string::npos, "minify caret");
      }
    }};

// @test clean.edge.pretty.empty_and_scalars
[[maybe_unused]] static const registrar test_clean_edge_pretty_scalars{
    "clean.edge.pretty.empty_and_scalars", [] {
      check_eq(clean_ok(pretty(" { } "), "empty object"), std::string{"{}"});
      check_eq(clean_ok(pretty(" [ ] "), "empty array"), std::string{"[]"});
      check_eq(clean_ok(pretty("null"), "null"), std::string{"null"});
      check_eq(clean_ok(pretty(" -12 "), "negative"), std::string{"-12"});
      check_eq(clean_ok(pretty(" 1.50e+2 "), "lexeme number"),
               std::string{"1.50e+2"});
      check_eq(clean_ok(pretty(" \"a\\tb\" "), "string lexeme"),
               std::string{"\"a\\tb\""});
      check_eq(clean_ok(pretty(" \"\xc3\xa9\" "), "utf8 string"),
               std::string{"\"\xc3\xa9\""});
      check_eq(clean_ok(pretty("false"), "false"), std::string{"false"});
    }};

// @test clean.edge.pretty.deep_indentation
[[maybe_unused]] static const registrar test_clean_edge_pretty_deep_indent{
    "clean.edge.pretty.deep_indentation", [] {
      reflect::json::clean::pretty_options options;
      options.indent = 3;
      check_eq(clean_ok(pretty(R"({"a":{"b":[1]}})", options), "indent 3"),
               std::string{"{\n   \"a\": {\n      \"b\": [\n         "
                           "1\n      ]\n   }\n}"});
      options.indent = 4;
      check_eq(clean_ok(pretty(R"([{"x":[true]}])", options), "indent 4"),
               std::string{"[\n    {\n        \"x\": [\n            true\n"
                           "        ]\n    }\n]"});
      options.indent = 1;
      options.trailing_newline = true;
      check_eq(clean_ok(pretty(R"({"a":[]})", options), "indent 1 newline"),
               std::string{"{\n \"a\": []\n}\n"});
      options.indent = 8;
      options.trailing_newline = false;
      check_eq(clean_ok(pretty("[[]]", options), "indent 8"),
               std::string{"[\n        []\n]"});
    }};

// @test clean.edge.pretty.sort_nested_arrays
[[maybe_unused]] static const registrar test_clean_edge_pretty_sort_arrays{
    "clean.edge.pretty.sort_nested_arrays", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"b":[{"z":1,"a":2},{"y":3,"b":4}],"a":0})",
                              options),
                        "array of objects"),
               std::string{"{\n  \"a\": 0,\n  \"b\": [\n    {\n      \"a\": "
                           "2,\n      \"z\": 1\n    },\n    {\n      \"b\": "
                           "4,\n      \"y\": 3\n    }\n  ]\n}"});
      check_eq(clean_ok(pretty(R"({"10":1,"2":2,"1":3})", options),
                        "numeric keys"),
               std::string{"{\n  \"1\": 3,\n  \"10\": 1,\n  \"2\": 2\n}"});
      check_eq(clean_ok(pretty(std::string{"{\"z\":1,\"\xc3\xa9\":2,\"Z\":3}"},
                               options),
                        "unicode byte order"),
               std::string{"{\n  \"Z\": 3,\n  \"z\": 1,\n  \"\xc3\xa9\": 2\n}"});
      check_eq(clean_ok(pretty(R"({"b":{"d":1,"c":2},"a":[3,1,2]})", options),
                        "nested sort"),
               std::string{"{\n  \"a\": [\n    3,\n    1,\n    2\n  ],\n  "
                           "\"b\": {\n    \"c\": 2,\n    \"d\": 1\n  }\n}"});
    }};

// @test clean.edge.pretty.sort_decoded_and_escaped
[[maybe_unused]] static const registrar test_clean_edge_pretty_sort_escaped{
    "clean.edge.pretty.sort_decoded_and_escaped", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"\u0062":1,"a":2})", options),
                        "decoded sort keeps lexeme"),
               std::string{"{\n  \"a\": 2,\n  \"\\u0062\": 1\n}"});
      check_eq(clean_ok(pretty(R"({"\u0062":1,"b":2})", options),
                        "stable equal decoded keys"),
               std::string{"{\n  \"\\u0062\": 1,\n  \"b\": 2\n}"});
      check_eq(clean_ok(pretty(R"({"b":1,"\u0061":2})", options),
                        "escaped before b"),
               std::string{"{\n  \"\\u0061\": 2,\n  \"b\": 1\n}"});
      check_eq(clean_ok(pretty(R"({"a\/b":1,"a~b":2})", options),
                        "distinct escaped keys"),
               std::string{"{\n  \"a\\/b\": 1,\n  \"a~b\": 2\n}"});
    }};

// @test clean.edge.pretty.duplicates_preserved
[[maybe_unused]] static const registrar test_clean_edge_pretty_duplicates{
    "clean.edge.pretty.duplicates_preserved", [] {
      check_eq(clean_ok(pretty(R"({"a":1,"a":2})"), "top duplicate"),
               std::string{"{\n  \"a\": 1,\n  \"a\": 2\n}"});
      check_eq(clean_ok(pretty(R"([{"k":1,"k":2},{"k":3}])"), "nested"),
               std::string{"[\n  {\n    \"k\": 1,\n    \"k\": 2\n  },\n  "
                           "{\n    \"k\": 3\n  }\n]"});
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(R"({"z":1,"a":2,"z":3})", options),
                        "stable sorted duplicates"),
               std::string{"{\n  \"a\": 2,\n  \"z\": 1,\n  \"z\": 3\n}"});
    }};

// @test clean.edge.pretty.errors
[[maybe_unused]] static const registrar test_clean_edge_pretty_errors{
    "clean.edge.pretty.errors", [] {
      expect_failure_message(pretty("["), 1, error_code::unexpected_eof,
                             "unexpected end of input in array",
                             "unterminated array");
      expect_failure_message(pretty("{\"a\":1,}"), 7, error_code::syntax,
                             "trailing comma in object", "trailing object");
      expect_failure_message(pretty("{\"a\" 1}"), 5, error_code::syntax,
                             "expected ':' after object key", "colon");
      expect_failure_message(pretty("01"), 1, error_code::invalid_number,
                             "invalid number: leading zero", "leading zero");
      expect_failure_message(pretty("1 2"), 2, error_code::trailing_data,
                             "trailing data after JSON value", "trailing");
      expect_failure(pretty("\"a\xff\""), 2, error_code::invalid_utf8,
                     "bad utf8 pretty");
      expect_failure(pretty("\"\\ud800\""), 1, error_code::invalid_escape,
                     "surrogate pretty");
    }};

// @test clean.edge.canonical.number_forms
[[maybe_unused]] static const registrar test_clean_edge_canonical_numbers{
    "clean.edge.canonical.number_forms", [] {
      check_eq(clean_ok(canonical("0"), "zero"), std::string{"0"});
      check_eq(clean_ok(canonical("-0"), "neg zero"), std::string{"0"});
      check_eq(clean_ok(canonical("0.0"), "zero float"), std::string{"0"});
      check_eq(clean_ok(canonical("-0.0"), "neg zero float"),
               std::string{"0"});
      check_eq(clean_ok(canonical("1e0"), "1e0"), std::string{"1"});
      check_eq(clean_ok(canonical("1E2"), "1E2"), std::string{"100"});
      check_eq(clean_ok(canonical("1e+2"), "1e+2"), std::string{"100"});
      check_eq(clean_ok(canonical("2.5e1"), "2.5e1"), std::string{"25"});
      check_eq(clean_ok(canonical("-2.5e-1"), "-2.5e-1"),
               std::string{"-0.25"});
      check_eq(clean_ok(canonical("100.0"), "100.0"), std::string{"100"});
      check_eq(clean_ok(canonical("0.1"), "0.1"), std::string{"0.1"});
      check_eq(clean_ok(canonical("0.30000000000000004"), "precision"),
               std::string{"0.30000000000000004"});
      check_eq(clean_ok(canonical("9007199254740993"), "above 2^53"),
               std::string{"9007199254740993"});
    }};

// @test clean.edge.canonical.number_ranges
[[maybe_unused]] static const registrar test_clean_edge_canonical_ranges{
    "clean.edge.canonical.number_ranges", [] {
      const std::string huge_int = "9223372036854775808";
      const std::string huge_float = "9223372036854775808.0";
      const std::string huge = clean_ok(canonical(huge_int), "int overflow");
      check_eq(huge, clean_ok(canonical(huge_float), "float equivalent"));
      check_eq(clean_ok(canonical(huge), "idempotent huge"), huge);
      const std::string small_exp = clean_ok(canonical("1e-5"), "tiny exp");
      check_eq(clean_ok(canonical("0.00001"), "tiny decimal"), small_exp);
      check_eq(clean_ok(canonical(small_exp), "idempotent tiny"), small_exp);
      const std::string tiny_decimal = "0." + std::string(400, '0') + "1";
      auto tiny = canonical(tiny_decimal);
      check(tiny.has_value(), "decimal underflow normalizes");
      if (tiny) {
        check_eq(*tiny, std::string{"0"});
      }
      check(clean_ok(canonical("1.5e-400"), "exp underflow") == "0",
            "negative exponent underflow");
      expect_failure_message(canonical("1e309"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "overflow 1e309");
      expect_failure_message(canonical("-1e309"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "negative overflow");
      expect_failure_message(canonical("[0, 1e999]"), 4,
                             error_code::number_out_of_range,
                             "number out of range", "nested overflow");
      check(canonical("1.7976931348623157e308").has_value(),
            "max double accepted");
    }};

// @test clean.edge.canonical.unicode_escapes
[[maybe_unused]] static const registrar test_clean_edge_canonical_unicode{
    "clean.edge.canonical.unicode_escapes", [] {
      const std::string pair = std::string{"\"\\ud83d\\ude00\""};
      check_eq(clean_ok(canonical(pair), "surrogate pair"),
               std::string{"\"\xf0\x9f\x98\x80\""});
      reflect::json::clean::canonical_options options;
      options.ascii_only = true;
      check_eq(clean_ok(canonical(pair, options), "surrogate ascii"),
               std::string{"\"\\ud83d\\ude00\""});
      check_eq(clean_ok(canonical(std::string{"\"\xc2\x80\""}, options),
                        "c1 control"),
               std::string{"\"\\u0080\""});
      check_eq(clean_ok(canonical(std::string{"\"\x7f\""}, options),
                        "del raw"),
               std::string{"\"\x7f\""});
      check_eq(clean_ok(canonical(std::string{"\"A\xc3\xa9\xe2\x82\xac\xf0"
                                              "\x9f\x98\x80\""},
                                  options),
                        "mixed ascii"),
               std::string{"\"A\\u00e9\\u20ac\\ud83d\\ude00\""});
      check_eq(clean_ok(canonical("{\"\xc3\xa9\":1}", options),
                        "ascii key"),
               std::string{"{\"\\u00e9\":1}"});
      check_eq(clean_ok(canonical("{\"\xc3\xa9\":1,\"z\":2}"), "utf8 order"),
               std::string{"{\"z\":2,\"\xc3\xa9\":1}"});
    }};

// @test clean.edge.canonical.control_characters
[[maybe_unused]] static const registrar test_clean_edge_canonical_controls{
    "clean.edge.canonical.control_characters", [] {
      check_eq(clean_ok(canonical(
                   R"("\u0000\u0007\u0008\u0009\u000a\u000b\u000c\u000d\u000e\u001f")"),
                   "controls"),
               std::string{"\"\\u0000\\u0007\\b\\t\\n\\u000b\\f\\r\\u000e"
                           "\\u001f\""});
      check_eq(clean_ok(canonical(R"("\u0022\u005c\u002f")"), "escaped set"),
               std::string{"\"\\\"\\\\/\""});
      check_eq(clean_ok(canonical(R"("\u0061")"), "ascii escape"),
               std::string{"\"a\""});
      check_eq(clean_ok(canonical(R"("\u00a0")"), "nbsp"),
               std::string{"\"\xc2\xa0\""});
      reflect::json::clean::canonical_options options;
      options.ascii_only = true;
      check_eq(clean_ok(canonical(R"("\u007f")", options), "del via ascii"),
               std::string{"\"\x7f\""});
    }};

// @test clean.edge.canonical.duplicates_nested
[[maybe_unused]] static const registrar test_clean_edge_canonical_dups{
    "clean.edge.canonical.duplicates_nested", [] {
      check_eq(clean_ok(canonical(R"({"o":{"k":1,"k":2},"p":{"k":3,"k":4}})"),
                        "last nested"),
               std::string{R"({"o":{"k":2},"p":{"k":4}})"});
      reflect::json::clean::canonical_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(
                   R"({"o":{"k":1,"k":2},"p":{"k":3,"k":4}})", first),
                        "nested first"),
               std::string{R"({"o":{"k":1},"p":{"k":3}})"});
      check_eq(clean_ok(canonical(R"({"a":1,"\u0061":2,"b":3})", first),
                        "escaped first"),
               std::string{R"({"a":1,"b":3})"});
      reflect::json::clean::canonical_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      expect_failure_message(canonical(R"({"a":1,"\u0061":2})", reject), 7,
                             error_code::duplicate_key,
                             "duplicate object key", "escaped duplicate");
      expect_failure_message(canonical(R"({"o":{"k":1,"k":2}})", reject), 12,
                             error_code::duplicate_key,
                             "duplicate object key", "nested duplicate");
      const std::string multiline = "{\n  \"a\": 1,\n  \"a\": 2\n}";
      expect_failure_line(canonical(multiline, reject),
                          multiline.rfind("\"a\""),
                          error_code::duplicate_key, 3, 3,
                          "multiline duplicate");
      check_eq(clean_ok(canonical(R"({"a":1,"b":{"a":2}})", reject),
                        "distinct scopes"),
               std::string{R"({"a":1,"b":{"a":2}})"});
    }};

// @test clean.edge.canonical.nested_sorting
[[maybe_unused]] static const registrar test_clean_edge_canonical_sorting{
    "clean.edge.canonical.nested_sorting", [] {
      check_eq(clean_ok(canonical(
                   R"({"z":[{"b":1,"a":2},{"d":3,"c":4}],"a":{"y":1,"x":2}})"),
                   "nested sort"),
               std::string{"{\"a\":{\"x\":2,\"y\":1},\"z\":[{\"a\":2,"
                           "\"b\":1},{\"c\":4,\"d\":3}]}"});
      check_eq(clean_ok(canonical(R"({"10":1,"2":2,"1":3})"), "numeric keys"),
               std::string{R"({"1":3,"10":1,"2":2})"});
      check_eq(clean_ok(canonical(R"({"a\/b":1,"a~b":2,"a b":3})"),
                        "escaped keys"),
               std::string{"{\"a b\":3,\"a/b\":1,\"a~b\":2}"});
      check_eq(clean_ok(canonical(R"({"":1,"a":2})"), "empty key"),
               std::string{R"({"":1,"a":2})"});
      check_eq(clean_ok(canonical(R"({"B":1,"a":2,"0":3,"_":4})"),
                        "byte order symbols"),
               std::string{R"({"0":3,"B":1,"_":4,"a":2})"});
    }};

// @test clean.edge.canonical.keys_nul_utf8
[[maybe_unused]] static const registrar test_clean_edge_canonical_keys_nul_utf8{
    "clean.edge.canonical.keys_nul_utf8", [] {
      check_eq(clean_ok(canonical(
                   R"({"\u0000b":1,"\u0000a":2,"a":3,"\u0000":4,"":5})"),
                   "nul key order"),
               std::string{"{\"\":5,\"\\u0000\":4,\"\\u0000a\":2,"
                           "\"\\u0000b\":1,\"a\":3}"});
      check_eq(clean_ok(canonical(
                   "{\"\\u00e9\":1,\"\xc3\xa9\":2,\"z\":3,"
                   "\"\\u00e8\":4}"),
                   "utf8 duplicate last wins"),
               std::string{"{\"z\":3,\"\xc3\xa8\":4,\"\xc3\xa9\":2}"});
      reflect::json::clean::canonical_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(
                   "{\"\\u00e9\":1,\"\xc3\xa9\":2,\"z\":3,"
                   "\"\\u00e8\":4}", first),
                   "utf8 duplicate first wins"),
               std::string{"{\"z\":3,\"\xc3\xa8\":4,\"\xc3\xa9\":1}"});
      check_eq(clean_ok(canonical(
                   "{\"\\u00e9\":1,\"\xc3\xa9\":2}", first),
                   "decoded utf8 duplicate"),
               std::string{"{\"\xc3\xa9\":1}"});
    }};

// @test clean.edge.pretty.keys_nul_utf8_sorted
[[maybe_unused]] static const registrar test_clean_edge_pretty_keys_nul_utf8{
    "clean.edge.pretty.keys_nul_utf8_sorted", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      check_eq(clean_ok(pretty(
                   R"({"\u0000b":1,"\u0000a":2,"a":3,"\u0000":4,"":5})",
                   options),
                   "nul sorted keys"),
               std::string{"{\n  \"\": 5,\n  \"\\u0000\": 4,\n  "
                           "\"\\u0000a\": 2,\n  \"\\u0000b\": 1,\n  "
                           "\"a\": 3\n}"});
      check_eq(clean_ok(pretty(
                   "{\"\\u00e9\":1,\"b\":2,\"\xc3\xa9\":3,"
                   "\"\\u00e8\":4}", options),
                   "utf8 sorted keys keep lexemes"),
               std::string{"{\n  \"b\": 2,\n  \"\\u00e8\": 4,\n  "
                           "\"\\u00e9\": 1,\n  \"\xc3\xa9\": 3\n}"});
      check_eq(clean_ok(pretty(
                   R"({"\u0061":1,"a":2,"a":3,"\u0061":4})", options),
                   "stable equal decoded keys"),
               std::string{"{\n  \"\\u0061\": 1,\n  \"a\": 2,\n  "
                           "\"a\": 3,\n  \"\\u0061\": 4\n}"});
    }};

// @test clean.edge.canonical.large_object
[[maybe_unused]] static const registrar test_clean_edge_canonical_large_object{
    "clean.edge.canonical.large_object", [] {
      std::string input{"{"};
      for (int i = 63; i >= 0; --i) {
        if (i != 63) {
          input.push_back(',');
        }
        input += "\"k";
        input.push_back(static_cast<char>('0' + i / 10));
        input.push_back(static_cast<char>('0' + i % 10));
        input += "\":";
        input += std::to_string(i);
      }
      input += R"(,"\u006b20":2000,"\u006b05":5000})";
      std::string expected{"{"};
      for (int i = 0; i < 64; ++i) {
        if (i != 0) {
          expected.push_back(',');
        }
        expected += "\"k";
        expected.push_back(static_cast<char>('0' + i / 10));
        expected.push_back(static_cast<char>('0' + i % 10));
        expected += "\":";
        if (i == 5) {
          expected += "5000";
        } else if (i == 20) {
          expected += "2000";
        } else {
          expected += std::to_string(i);
        }
      }
      expected.push_back('}');
      check_eq(clean_ok(canonical(input), "large object last wins"),
               expected);
      reflect::json::clean::canonical_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      std::string expected_first{"{"};
      for (int i = 0; i < 64; ++i) {
        if (i != 0) {
          expected_first.push_back(',');
        }
        expected_first += "\"k";
        expected_first.push_back(static_cast<char>('0' + i / 10));
        expected_first.push_back(static_cast<char>('0' + i % 10));
        expected_first += "\":";
        expected_first += std::to_string(i);
      }
      expected_first.push_back('}');
      check_eq(clean_ok(canonical(input, first), "large object first wins"),
               expected_first);
      check_eq(clean_ok(canonical(expected, first), "large object idempotent"),
               expected);
      check_eq(clean_ok(canonical(expected), "large canonical idempotent"),
               expected);
    }};

// @test clean.edge.canonical.deep_nested_objects
[[maybe_unused]] static const registrar test_clean_edge_canonical_deep_nested{
    "clean.edge.canonical.deep_nested_objects", [] {
      constexpr int depth = 200;
      std::string input{"null"};
      for (int i = depth - 1; i >= 0; --i) {
        input = "{\"b\":" + input + ",\"a\":" + std::to_string(i) + "}";
      }
      std::string expected{"null"};
      for (int i = depth - 1; i >= 0; --i) {
        expected =
            "{\"a\":" + std::to_string(i) + ",\"b\":" + expected + "}";
      }
      check_eq(clean_ok(canonical(input), "deep canonical"), expected);
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      const std::string sorted = clean_ok(
          pretty(input, options), "deep sorted pretty");
      check_eq(clean_ok(canonical(sorted), "deep sorted canonical"), expected);
      const std::string plain =
          clean_ok(pretty(input), "deep plain pretty");
      check_eq(clean_ok(canonical(plain), "deep canonical pretty"),
               expected);
    }};

// @test clean.edge.canonical.pretty_sorted_equivalence
[[maybe_unused]] static const registrar
    test_clean_edge_canonical_pretty_sorted_equivalence{
        "clean.edge.canonical.pretty_sorted_equivalence", [] {
          const std::string samples[] = {
              R"({"b":1,"a":{"d":2,"c":3},"b":4})",
              R"({"\/":1,"/":2,"":3,"\u0000":4})",
              "{\"\\u00e9\":1,\"z\":2,\"\\u00e8\":3,\"\xc3\xa9\":4}",
              R"([{"b":[1,{"d":null,"c":true}],"a":"\u00e9"},[],{}])",
          };
          reflect::json::clean::pretty_options sorted_options;
          sorted_options.sort_keys = true;
          for (const std::string& sample : samples) {
            const std::string canon =
                clean_ok(canonical(sample), "sample canonical");
            const std::string sorted = clean_ok(
                pretty(sample, sorted_options), "sample sorted pretty");
            check_eq(clean_ok(canonical(sorted), "sorted canonical"),
                     canon);
            const std::string plain = clean_ok(
                pretty(sample), "sample plain pretty");
            check_eq(clean_ok(canonical(plain), "plain canonical"),
                     canon);
          }
        }};

// @test clean.edge.canonical.whitespace_insensitive
[[maybe_unused]] static const registrar test_clean_edge_canonical_space{
    "clean.edge.canonical.whitespace_insensitive", [] {
      const std::string samples[] = {
          R"({"b":[1,2],"a":{"d":true,"c":null}})",
          R"([1.50,"\u00e9",{"y":0,"x":-0.0}])",
          R"({"k":"v","k":"w","n":1e2})",
          R"([[],{},[{"b":1,"a":2}]])",
      };
      for (const std::string& sample : samples) {
        const std::string canon = clean_ok(canonical(sample), "canonical");
        const std::string spaced = clean_ok(
            pretty(sample, reflect::json::clean::pretty_options{
                               .indent = 3, .sort_keys = false,
                               .trailing_newline = true}),
            "pretty spaced");
        check_eq(clean_ok(canonical(spaced), "canonical spaced"), canon);
        check_eq(clean_ok(canonical(minify(sample).value_or("")),
                          "canonical minified"),
                 canon);
      }
    }};

// @test clean.edge.canonical.errors
[[maybe_unused]] static const registrar test_clean_edge_canonical_errors{
    "clean.edge.canonical.errors", [] {
      expect_failure_message(canonical(""), 0, error_code::unexpected_eof,
                             "unexpected end of input", "empty");
      expect_failure_message(canonical("1 2"), 2, error_code::trailing_data,
                             "trailing data after JSON value", "trailing");
      expect_failure_message(canonical("{\"a\":}"), 5, error_code::syntax,
                             "unexpected token", "missing value");
      expect_failure_message(canonical("[1,]"), 3, error_code::syntax,
                             "trailing comma in array", "trailing comma");
      expect_failure_message(canonical("01"), 1, error_code::invalid_number,
                             "invalid number: leading zero", "leading zero");
      expect_failure(canonical("\"\\q\""), 1, error_code::invalid_escape,
                     "bad escape");
      expect_failure(canonical("\"a\xff\""), 2, error_code::invalid_utf8,
                     "bad utf8");
      expect_failure(canonical("\"\\ud800\""), 1,
                     error_code::invalid_escape, "lone high surrogate");
      expect_failure(canonical("\"\\udc00\""), 1,
                     error_code::invalid_escape, "lone low surrogate");
      expect_failure(canonical("{\"a\" 1}"), 5, error_code::syntax,
                     "missing colon");
      expect_failure(canonical("{\"a\":1,}"), 7, error_code::syntax,
                     "object trailing comma");
    }};

// @test clean.edge.canonical.idempotent_more
[[maybe_unused]] static const registrar test_clean_edge_canonical_idempotent{
    "clean.edge.canonical.idempotent_more", [] {
      const std::string samples[] = {
          R"({"b":1.50,"a":"\u00e9","c":-0.0,"d":1e2})",
          R"({"x":{"y":{"z":[3,{"b":2,"a":1}]}}})",
          R"(["\ud83d\ude00","\/","\u000a",true,false,null])",
          R"({"b":{"a":1},"a":{"b":2},"1":3})",
          R"({"k":"v","k":"v2"})",
      };
      for (const std::string& sample : samples) {
        const std::string first = clean_ok(canonical(sample), "first");
        const std::string second = clean_ok(canonical(first), "second");
        check_eq(second, first);
        check_eq(clean_ok(canonical(minify(first).value_or("")), "minified"),
                 first);
      }
      reflect::json::clean::canonical_options ascii;
      ascii.ascii_only = true;
      const std::string escaped =
          clean_ok(canonical(R"({"k":"\u00e9\ud83d\ude00"})", ascii), "ascii");
      check_eq(clean_ok(canonical(escaped, ascii), "ascii second"), escaped);
    }};

// @test clean.edge.prune.boundaries
[[maybe_unused]] static const registrar test_clean_edge_prune_boundaries{
    "clean.edge.prune.boundaries", [] {
      check_eq(clean_ok(prune("null"), "root null"), std::string{"null"});
      check_eq(clean_ok(prune("[]"), "root empty array"), std::string{"[]"});
      check_eq(clean_ok(prune("{}"), "root empty object"), std::string{"{}"});
      check_eq(clean_ok(prune("[null,[],{},[[null]],{\"a\":{}}]"),
                        "all removed"),
               std::string{"[]"});
      check_eq(clean_ok(prune("{\"a\":{\"b\":{\"c\":null}}}"),
                        "deep empty object"),
               std::string{"{}"});
      check_eq(clean_ok(prune(
                   R"({"f":false,"z":0,"e":"","n":null,"a":[],"o":{}})"),
                   "falsy kept"),
               std::string{R"({"f":false,"z":0,"e":""})"});
      check_eq(clean_ok(prune(R"({"":null,"k":1})"), "empty key"),
               std::string{R"({"k":1})"});
      check_eq(clean_ok(prune(R"({"":1})"), "empty key kept"),
               std::string{R"({"":1})"});
    }};

// @test clean.edge.prune.ordering_and_duplicates
[[maybe_unused]] static const registrar test_clean_edge_prune_order{
    "clean.edge.prune.ordering_and_duplicates", [] {
      check_eq(clean_ok(prune(
                   R"({"z":1,"a":null,"m":[1,null,2,null],"b":{},"c":3})"),
                   "order"),
               std::string{R"({"z":1,"m":[1,2],"c":3})"});
      check_eq(clean_ok(prune(R"({"a":1,"a":null})"), "last null"),
               std::string{"{}"});
      check_eq(clean_ok(prune(R"({"a":null,"a":2})"), "last value"),
               std::string{R"({"a":2})"});
      check_eq(clean_ok(prune(R"({"b":1,"a":0,"b":null,"a":2})"),
                        "duplicate order"),
               std::string{R"({"a":2})"});
      check_eq(clean_ok(prune(R"([[null,1],[],{}])"), "array shapes"),
               std::string{"[[1]]"});
    }};

// @test clean.edge.prune.strings_and_numbers
[[maybe_unused]] static const registrar test_clean_edge_prune_values{
    "clean.edge.prune.strings_and_numbers", [] {
      check_eq(clean_ok(prune(
                   R"({"s":"line\nbreak","u":"\u00e9","slash":"a\/b"})"),
                   "strings"),
               std::string{"{\"s\":\"line\\nbreak\",\"u\":\"\xc3\xa9\","
                           "\"slash\":\"a/b\"}"});
      check_eq(clean_ok(prune(R"({"a":1.0,"b":1.50,"c":1e2,"d":-0})"),
                        "numbers"),
               std::string{R"({"a":1,"b":1.5,"c":100,"d":0})"});
      check_eq(clean_ok(prune(R"({"q":"a\"b\\c","t":"\t"})"), "escapes"),
               std::string{R"({"q":"a\"b\\c","t":"\t"})"});
      check_eq(clean_ok(prune(R"({"a":9223372036854775807})"), "max"),
               std::string{R"({"a":9223372036854775807})"});
      check_eq(clean_ok(prune(R"({"e":" "})"), "space string"),
               std::string{R"({"e":" "})"});
    }};

// @test clean.edge.prune.large_fallback
[[maybe_unused]] static const registrar test_clean_edge_prune_large{
    "clean.edge.prune.large_fallback", [] {
      std::string input = "{\"items\":[";
      std::string expected = "{\"items\":[";
      bool first = true;
      for (int i = 0; i < 2500; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        if (i % 5 == 0) {
          input += "null";
        } else if (i % 7 == 0) {
          input += "{\"empty\":[],\"nil\":null}";
        } else {
          const std::string item =
              "{\"id\":" + std::to_string(i) + ",\"note\":\"value-" +
              std::to_string(i) + "\"}";
          input += item;
          if (!first) {
            expected.push_back(',');
          }
          first = false;
          expected += item;
        }
      }
      input += "],\"empty_after\":{\"x\":[null,{}]}}";
      expected += "]}";
      check_eq(clean_ok(prune(input), "large prune fallback"), expected);
      check_eq(clean_ok(prune("[" + input + "]"), "large wrapped prune"),
               "[" + expected + "]");
      std::string empties = "[";
      for (int i = 0; i < 3000; ++i) {
        if (i != 0) {
          empties.push_back(',');
        }
        if (i % 3 == 0) {
          empties += "null";
        } else if (i % 3 == 1) {
          empties += "{}";
        } else {
          empties += "[]";
        }
      }
      empties.push_back(']');
      check_eq(clean_ok(prune(empties), "large root prune"),
               std::string{"[]"});
    }};

// @test clean.edge.prune.options_nested
[[maybe_unused]] static const registrar test_clean_edge_prune_options{
    "clean.edge.prune.options_nested", [] {
      reflect::json::clean::prune_options options;
      options.remove_nulls = false;
      check_eq(clean_ok(prune(
                   R"({"a":null,"b":{"x":null,"y":[]},"c":[null,{}]})",
                   options),
                   "keep null nested"),
               std::string{R"({"a":null,"b":{"x":null},"c":[null]})"});
      options = {};
      options.remove_empty_arrays = false;
      check_eq(clean_ok(prune(R"({"a":[],"b":[null],"c":{"x":[]}})",
                              options),
                        "keep arrays nested"),
               std::string{R"({"a":[],"b":[],"c":{"x":[]}})"});
      options = {};
      options.remove_empty_objects = false;
      check_eq(clean_ok(prune(R"({"a":{},"b":{"x":null},"c":[{}]})",
                              options),
                        "keep objects nested"),
               std::string{R"({"a":{},"b":{},"c":[{}]})"});
      options = {};
      options.remove_nulls = false;
      options.remove_empty_arrays = false;
      options.remove_empty_objects = false;
      const std::string input = R"({"a":null,"b":[],"c":{},"d":[null]})";
      check_eq(clean_ok(prune(input, options), "keep everything"), input);
    }};

// @test clean.edge.prune.errors
[[maybe_unused]] static const registrar test_clean_edge_prune_errors{
    "clean.edge.prune.errors", [] {
      expect_failure_message(prune("{"), 1, error_code::unexpected_eof,
                             "unterminated object", "open object");
      expect_failure_message(prune("[1,"), 3, error_code::unexpected_eof,
                             "unexpected end of input", "array eof");
      expect_failure_message(prune("{\"a\":}"), 5, error_code::syntax,
                             "expected value", "missing value");
      expect_failure(prune("\"abc"), 4, error_code::invalid_string,
                     "unterminated string");
      expect_failure(prune("tru"), 3, error_code::invalid_literal,
                     "invalid literal");
      expect_failure_message(prune("1e999"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "overflow");
      expect_failure(prune("[1 2]"), 3, error_code::syntax,
                     "array missing comma");
      expect_failure(prune("{\"a\":1} junk"), 8, error_code::trailing_data,
                     "trailing data");
    }};

// @test clean.edge.merge.concat_arrays
[[maybe_unused]] static const registrar test_clean_edge_merge_concat{
    "clean.edge.merge.concat_arrays", [] {
      reflect::json::clean::merge_options options;
      options.concat_arrays = true;
      options.policy = conflict_policy::prefer_left;
      check_eq(clean_ok(merge("[1,2]", "[3]", options), "left concat"),
               std::string{"[1,2,3]"});
      options.policy = conflict_policy::prefer_right;
      check_eq(clean_ok(merge("[1,2]", "[3]", options), "right concat"),
               std::string{"[1,2,3]"});
      options.policy = conflict_policy::reject;
      check_eq(clean_ok(merge("[1]", "[1]", options), "reject concat"),
               std::string{"[1,1]"});
      check_eq(clean_ok(merge("[]", "[]", options), "empty concat"),
               std::string{"[]"});
      check_eq(clean_ok(merge("[1]", "[]", options), "right empty"),
               std::string{"[1]"});
      check_eq(clean_ok(merge(R"({"a":[1],"b":{"c":[2]}})",
                              R"({"a":[3],"b":{"c":[4]}})", options),
                        "nested concat"),
               std::string{R"({"a":[1,3],"b":{"c":[2,4]}})"});
      check_eq(clean_ok(merge(R"({"a":[{"x":1}]})",
                              R"({"a":[{"y":2}]})", options),
                        "objects in arrays"),
               std::string{R"({"a":[{"x":1},{"y":2}]})"});
      options.concat_arrays = false;
      expect_failure(merge("[1]", "[2]", options), 0, error_code::conflict,
                     "arrays conflict without concat");
    }};

// @test clean.edge.merge.nested_conflicts
[[maybe_unused]] static const registrar test_clean_edge_merge_paths{
    "clean.edge.merge.nested_conflicts", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::reject;
      auto deep = merge(R"({"a":{"b":{"c":1}}})",
                        R"({"a":{"b":{"c":2}}})", options);
      check(!deep.has_value(), "deep conflict");
      if (!deep) {
        check_eq(deep.error().code, error_code::conflict);
        check_eq(deep.error().path, std::string{"/a/b/c"});
        check_eq(deep.error().message, std::string{"merge conflict"});
        check_eq(deep.error().offset, std::size_t{0});
        check_eq(deep.error().line, std::uint32_t{0});
        check_eq(deep.error().column, std::uint32_t{0});
      }
      auto escaped = merge(R"({"x~y":{"a/b":1}})",
                           R"({"x~y":{"a/b":2}})", options);
      check(!escaped.has_value(), "escaped conflict");
      if (!escaped) {
        check_eq(escaped.error().path, std::string{"/x~0y/a~1b"});
      }
      auto nested_pick = merge(R"({"a":{"b":1},"z":9})",
                               R"({"a":{"b":2},"z":8})", options);
      check(!nested_pick.has_value(), "first conflict wins");
      if (!nested_pick) {
        check_eq(nested_pick.error().path, std::string{"/a/b"});
      }
      options.policy = conflict_policy::prefer_left;
      auto deep_left = merge(R"({"a":{"b":1}})","{\"a\":{\"b\":2}}",
                             options);
      check(deep_left.has_value(), "deep prefer left");
      if (deep_left) {
        check_eq(*deep_left, std::string{R"({"a":{"b":1}})"});
      }
      options.policy = conflict_policy::prefer_right;
      auto deep_right = merge(R"({"a":{"b":1}})",
                              R"({"a":{"b":2}})", options);
      check(deep_right.has_value(), "deep prefer right");
      if (deep_right) {
        check_eq(*deep_right, std::string{R"({"a":{"b":2}})"});
      }
    }};

// @test clean.edge.merge.equality_rules
[[maybe_unused]] static const registrar test_clean_edge_merge_equality{
    "clean.edge.merge.equality_rules", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::reject;
      auto equal_objects = merge(R"({"a":1,"b":{"x":1,"y":[1,2]}})",
                                 R"({"b":{"y":[1,2],"x":1},"a":1})",
                                 options);
      check(equal_objects.has_value(), "objects equal by content");
      if (equal_objects) {
        check_eq(*equal_objects,
                 std::string{R"({"a":1,"b":{"x":1,"y":[1,2]}})"});
      }
      auto array_order = merge("[1,2]", "[2,1]", options);
      check(!array_order.has_value(), "array order matters");
      auto int_float = merge("1", "1.0", options);
      check(!int_float.has_value(), "int vs float");
      auto bool_int = merge("false", "0", options);
      check(!bool_int.has_value(), "bool vs int");
      auto string_int = merge("\"1\"", "1", options);
      check(!string_int.has_value(), "string vs int");
      auto null_null = merge("null", "null", options);
      check(null_null.has_value() && *null_null == "null",
            "null equal");
      auto bool_equal = merge("true", "true", options);
      check(bool_equal.has_value() && *bool_equal == "true",
            "bool equal");
      auto string_equal = merge("\"x\"", "\"\\u0078\"", options);
      check(string_equal.has_value() && *string_equal == "\"x\"",
            "string escape equal");
      auto arrays_equal = merge(R"([{"a":1},{"b":2}])",
                                R"([{"a":1},{"b":2}])", options);
      check(arrays_equal.has_value(), "arrays equal");
      auto nested_missing = merge(R"({"a":{"x":1}})",
                                  R"({"a":{"x":1,"y":2}})", options);
      check(nested_missing.has_value(), "extra key merges");
      if (nested_missing) {
        check_eq(*nested_missing,
                 std::string{R"({"a":{"x":1,"y":2}})"});
      }
    }};

// @test clean.edge.merge.ordering_and_new_keys
[[maybe_unused]] static const registrar test_clean_edge_merge_order{
    "clean.edge.merge.ordering_and_new_keys", [] {
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::prefer_left;
      check_eq(clean_ok(merge(R"({"z":1,"a":2})",
                              R"({"m":3,"a":4,"z":5})", options),
                        "top order"),
               std::string{R"({"z":1,"a":2,"m":3})"});
      check_eq(clean_ok(merge(R"({"a":{"x":1}})",
                              R"({"a":{"y":2,"x":3}})", options),
                        "nested key order"),
               std::string{R"({"a":{"x":1,"y":2}})"});
      options.policy = conflict_policy::prefer_right;
      check_eq(clean_ok(merge(R"({"a":{"x":1}})",
                              R"({"a":{"y":2,"x":3}})", options),
                        "nested right values"),
               std::string{R"({"a":{"x":3,"y":2}})"});
      check_eq(clean_ok(merge("{}", R"({"a":1,"b":2})", options),
                        "empty left"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(clean_ok(merge(R"({"a":1,"b":2})", "{}", options),
                        "empty right"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(clean_ok(merge(R"({"a":1,"a":2})", R"({"b":3})", options),
                        "duplicate left last wins"),
               std::string{R"({"a":2,"b":3})"});
      check_eq(clean_ok(merge(R"({"a":1})", R"({"a":2,"a":3})", options),
                        "duplicate right last wins"),
               std::string{R"({"a":3})"});
    }};

// @test clean.edge.merge.errors
[[maybe_unused]] static const registrar test_clean_edge_merge_errors{
    "clean.edge.merge.errors", [] {
      expect_failure_message(merge("{", "{}"), 1, error_code::unexpected_eof,
                             "unterminated object", "left malformed");
      expect_failure_message(merge("{}", "[1,]"), 3, error_code::syntax,
                             "expected value", "right malformed");
      expect_failure_message(merge("1e999", "{}"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "left overflow");
      expect_failure_message(merge("{}", "1e999"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "right overflow");
      expect_failure(merge("", "{}"), 0, error_code::unexpected_eof,
                     "empty left");
      expect_failure(merge("{}", "\"x"), 2, error_code::invalid_string,
                     "unterminated right");
      expect_failure_line(merge("{\n  \"a\": }", "{}"), 9,
                          error_code::syntax, 2, 8, "left location");
      reflect::json::clean::merge_options options;
      options.policy = conflict_policy::reject;
      expect_failure_message(merge("[]", "{}", options), 0,
                             error_code::conflict, "merge conflict",
                             "root conflict");
    }};

// @test clean.edge.merge.compact_formatting
[[maybe_unused]] static const registrar test_clean_edge_merge_formatting{
    "clean.edge.merge.compact_formatting", [] {
      const std::string sample =
          R"({"z":1.0,"a":[1.50,-0.0,0.1,99999.99,1e5,1e300,1e-300,)"
          R"(1.7976931348623157e308,2.2250738585072014e-308],)"
          R"("escaped":"line\nquote\"slash\\\u0001caf\u00e9",)"
          R"("quote\"slash\\key":null,)"
          R"("long":"plain-ascii-text-without-escapes-0123456789 then \n",)"
          R"("long_key_without_escapes_0123456789":true})";
      auto parsed = reflect::json::parse(sample);
      check(parsed.has_value(), "sample parses");
      const std::string expected = reflect::json::stringify(*parsed);
      reflect::json::clean::merge_options prefer_left;
      prefer_left.policy = conflict_policy::prefer_left;
      check_eq(clean_ok(merge(sample, "null", prefer_left),
                        "compact left formatting"),
               expected);
      const std::string wrapped = "[" + sample + "]";
      auto parsed_wrapped = reflect::json::parse(wrapped);
      check(parsed_wrapped.has_value(), "array sample parses");
      const std::string expected_wrapped =
          reflect::json::stringify(*parsed_wrapped);
      const std::string inner =
          expected_wrapped.substr(1, expected_wrapped.size() - 2);
      reflect::json::clean::merge_options concat;
      concat.concat_arrays = true;
      check_eq(clean_ok(merge(wrapped, wrapped, concat),
                        "array concat formatting"),
               "[" + inner + "," + inner + "]");
      check_eq(clean_ok(merge("[]", "[1,2]", concat), "empty left concat"),
               std::string{"[1,2]"});
      check_eq(clean_ok(merge("[1,2]", "[]", concat), "empty right concat"),
               std::string{"[1,2]"});
    }};

// @test clean.edge.fingerprint.known_vectors_more
[[maybe_unused]] static const registrar test_clean_edge_fingerprint_vectors{
    "clean.edge.fingerprint.known_vectors_more", [] {
      check_eq((*fingerprint("true")).hex(),
               std::string{"5b5c98ef514dbfa5"});
      check_eq((*fingerprint("false")).hex(),
               std::string{"b5fae2c14238b978"});
      check_eq((*fingerprint("[]")).hex(),
               std::string{"09612b07b5ecb5a5"});
      check_eq((*fingerprint("{}")).hex(),
               std::string{"08f44b07b5901a25"});
      check_eq((*fingerprint("-1")).hex(),
               std::string{"07d00b07b497d12b"});
      check_eq((*fingerprint("[1,2]")).hex(),
               std::string{"6a12f12d4705a9b6"});
      check_eq((*fingerprint(R"({"a":1})")).hex(),
               std::string{"9c3e82dd6fcae8b1"});
      check_eq((*fingerprint(R"("x")")).hex(),
               std::string{"d47c1617d80fa71f"});
      check_eq((*fingerprint(R"("a")")).value,
               std::uint64_t{0xd4272417d7c77eeaULL});
      const digest empty;
      check_eq(empty.value, std::uint64_t{0});
      check_eq(empty.hex(), std::string{"0000000000000000"});
      check(empty == digest{}, "default digest equality");
      check(empty != *fingerprint("null"), "digest inequality");
    }};

// @test clean.edge.fingerprint.invariances_more
[[maybe_unused]] static const registrar test_clean_edge_fingerprint_invariance{
    "clean.edge.fingerprint.invariances_more", [] {
      check_eq((*fingerprint(R"({"a":1,"a":2})")).value,
               (*fingerprint(R"({"a":2})")).value);
      check_eq((*fingerprint("\"\\/\"")).value,
               (*fingerprint("\"/\"")).value);
      check_eq((*fingerprint("\"\\u0041\"")).value,
               (*fingerprint("\"A\"")).value);
      check_eq((*fingerprint("\"\\u00e9\"")).value,
               (*fingerprint("\"\xc3\xa9\"")).value);
      check_eq((*fingerprint("1.0")).value, (*fingerprint("1")).value);
      check_eq((*fingerprint("1e2")).value, (*fingerprint("100")).value);
      check_eq((*fingerprint("-0")).value, (*fingerprint("0")).value);
      check_eq((*fingerprint("-0.0")).value, (*fingerprint("0.0")).value);
      check_ne((*fingerprint("true")).value, (*fingerprint("false")).value);
      check_ne((*fingerprint("1")).value, (*fingerprint("\"1\"")).value);
      check_ne((*fingerprint("[]")).value, (*fingerprint("{}")).value);
      check_ne((*fingerprint("[1,2]")).value,
               (*fingerprint("[2,1]")).value);
      check_ne((*fingerprint(R"({"a":1})")).value,
               (*fingerprint(R"({"a":2})")).value);
    }};

// @test clean.edge.fingerprint.errors
[[maybe_unused]] static const registrar test_clean_edge_fingerprint_errors{
    "clean.edge.fingerprint.errors", [] {
      auto empty = fingerprint("");
      check(!empty.has_value(), "empty fails");
      if (!empty) {
        check_eq(empty.error().code, error_code::unexpected_eof);
        check_eq(empty.error().offset, std::size_t{0});
      }
      auto truncated = fingerprint("[1,");
      check(!truncated.has_value(), "truncated fails");
      if (!truncated) {
        check_eq(truncated.error().code, error_code::unexpected_eof);
        check_eq(truncated.error().offset, std::size_t{3});
      }
      auto escape = fingerprint("\"\\q\"");
      check(!escape.has_value(), "bad escape fails");
      if (!escape) {
        check_eq(escape.error().code, error_code::invalid_escape);
        check_eq(escape.error().offset, std::size_t{1});
      }
      auto utf8 = fingerprint("\"a\xff\"");
      check(!utf8.has_value(), "bad utf8 fails");
      if (!utf8) {
        check_eq(utf8.error().code, error_code::invalid_utf8);
      }
      auto overflow = fingerprint("1e999");
      check(!overflow.has_value(), "overflow fails");
      if (!overflow) {
        check_eq(overflow.error().code, error_code::number_out_of_range);
        check_eq(overflow.error().offset, std::size_t{0});
      }
      auto trailing = fingerprint("1 2");
      check(!trailing.has_value(), "trailing fails");
      if (!trailing) {
        check_eq(trailing.error().code, error_code::trailing_data);
        check_eq(trailing.error().offset, std::size_t{2});
      }
    }};

// @test clean.edge.shape.merge_rules
[[maybe_unused]] static const registrar test_clean_edge_shape_merge{
    "clean.edge.shape.merge_rules", [] {
      check_eq(clean_ok(shape(R"([{"a":1,"b":2},{"b":3,"a":4.5}])"),
                        "required intersection"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"a\":{\"type\":\"number\"},"
                           "\"b\":{\"type\":\"integer\"}},"
                           "\"required\":[\"a\",\"b\"]}}"});
      check_eq(clean_ok(shape(R"([{"a":1},{"a":"x"}])"), "field mixed"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"a\":{\"type\":\"mixed\"}},"
                           "\"required\":[\"a\"]}}"});
      check_eq(clean_ok(shape(R"([{"a":{"x":1}},{"a":{"y":2}}])"),
                        "nested object merge"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"a\":{\"type\":\"object\",\"fields\":"
                           "{\"x\":{\"type\":\"integer\"},"
                           "\"y\":{\"type\":\"integer\"}},"
                           "\"required\":[]}},\"required\":[\"a\"]}}"});
      check_eq(clean_ok(shape(R"([null,null])"), "null items"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"null\"}}"});
      check_eq(clean_ok(shape(R"([true,"x"])"), "bool string mixed"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"mixed\"}}"});
      check_eq(clean_ok(shape(R"([1,[2]])"), "int array mixed"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"mixed\"}}"});
      check_eq(clean_ok(shape(R"([[],[]])"), "empty arrays"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"array\"}}"});
    }};

// @test clean.edge.shape.all_kinds
[[maybe_unused]] static const registrar test_clean_edge_shape_all_kinds{
    "clean.edge.shape.all_kinds", [] {
      check_eq(clean_ok(shape(
                   R"({"a":null,"b":1,"c":1.5,"d":true,"e":"s","f":[],"g":{}})"),
                   "all kinds"),
               std::string{"{\"type\":\"object\",\"fields\":{\"a\":{\"type\":"
                           "\"null\"},\"b\":{\"type\":\"integer\"},\"c\":{"
                           "\"type\":\"number\"},\"d\":{\"type\":\"boolean\"},"
                           "\"e\":{\"type\":\"string\"},\"f\":{\"type\":"
                           "\"array\"},\"g\":{\"type\":\"object\",\"fields\":"
                           "{},\"required\":[]}},\"required\":[\"a\",\"b\","
                           "\"c\",\"d\",\"e\",\"f\",\"g\"]}"});
      check_eq(clean_ok(shape(R"([[1],[2.5]])"), "array number"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"array\","
                           "\"items\":{\"type\":\"number\"}}}"});
      check_eq(clean_ok(shape(R"([{"a":1},1])"), "object int mixed"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"mixed\"}}"});
      check_eq(clean_ok(shape(R"({"a":[1,2.5]})"), "array field"),
               std::string{"{\"type\":\"object\",\"fields\":{\"a\":{\"type\":"
                           "\"array\",\"items\":{\"type\":\"number\"}}},"
                           "\"required\":[\"a\"]}"});
    }};

// @test clean.edge.shape.escaping
[[maybe_unused]] static const registrar test_clean_edge_shape_escaping{
    "clean.edge.shape.escaping", [] {
      const std::string input =
          R"({"a/b":1,"a~b":2,"q\"z":3,"\n":4,"\u00e9":5})";
      const std::string output = clean_ok(shape(input), "escaped shape");
      const std::string expected =
          "{\"type\":\"object\",\"fields\":{\"\\n\":{\"type\":\"integer\"},"
          "\"a/b\":{\"type\":\"integer\"},"
          "\"a~b\":{\"type\":\"integer\"},"
          "\"q\\\"z\":{\"type\":\"integer\"},"
          "\"\xc3\xa9\":{\"type\":\"integer\"}},"
          "\"required\":[\"\\n\",\"a/b\",\"a~b\",\"q\\\"z\","
          "\"\xc3\xa9\"]}";
      check_eq(output, expected);
      auto reparsed = reflect::json::parse(output);
      check(reparsed.has_value(), "escaped shape parses");
      check_eq(clean_ok(shape("{\"\":true}"), "empty key shape"),
               std::string{"{\"type\":\"object\",\"fields\":{\"\":{\"type\":"
                           "\"boolean\"}},\"required\":[\"\"]}"});
    }};

// @test clean.edge.shape.errors_and_determinism
[[maybe_unused]] static const registrar test_clean_edge_shape_errors{
    "clean.edge.shape.errors_and_determinism", [] {
      expect_failure_message(shape(""), 0, error_code::unexpected_eof,
                             "unexpected end of input", "empty");
      expect_failure_message(shape("[1,"), 3, error_code::unexpected_eof,
                             "unexpected end of input", "truncated");
      expect_failure_message(shape("{\"a\":}"), 5, error_code::syntax,
                             "expected value", "missing value");
      expect_failure_message(shape("1e999"), 0,
                             error_code::number_out_of_range,
                             "number out of range", "overflow");
      expect_failure(shape("\"a"), 2, error_code::invalid_string,
                     "unterminated string");
      const std::string first =
          clean_ok(shape(R"({"b":[1,{"z":2}],"a":"\u00e9"})"), "first");
      const std::string second =
          clean_ok(shape(R"({"a":"\u00e9","b":[1,{"z":2}]})"), "second");
      check_eq(second, first);
      auto reparsed = reflect::json::parse(first);
      check(reparsed.has_value(), "shape output is JSON");
      check_eq(clean_ok(shape(R"({"a":1,"a":2})"), "duplicate last"),
               clean_ok(shape(R"({"a":2})"), "duplicate single"));
    }};

// @test clean.edge.shape.nul_and_utf8_keys
[[maybe_unused]] static const registrar test_clean_edge_shape_nul_utf8{
    "clean.edge.shape.nul_and_utf8_keys", [] {
      const std::string input =
          "{\"\\u0000\":1,\"\\u00e9\":2,\"\\u20ac\":3,"
          "\"a\\u0000b\":4,\"\":5,\"A\":6,\"z\":7}";
      const std::string expected =
          "{\"type\":\"object\",\"fields\":{"
          "\"\":{\"type\":\"integer\"},"
          "\"\\u0000\":{\"type\":\"integer\"},"
          "\"A\":{\"type\":\"integer\"},"
          "\"a\\u0000b\":{\"type\":\"integer\"},"
          "\"z\":{\"type\":\"integer\"},"
          "\"\xc3\xa9\":{\"type\":\"integer\"},"
          "\"\xe2\x82\xac\":{\"type\":\"integer\"}},"
          "\"required\":[\"\",\"\\u0000\",\"A\",\"a\\u0000b\","
          "\"z\",\"\xc3\xa9\",\"\xe2\x82\xac\"]}";
      check_eq(clean_ok(shape(input), "nul utf8 shape"), expected);
      auto reparsed = reflect::json::parse(expected);
      check(reparsed.has_value(), "nul utf8 shape parses");
      if (reparsed) {
        check_eq(reparsed->root().size(), std::size_t{3});
        check_eq(reparsed->root()["fields"].size(), std::size_t{7});
      }
    }};

// @test clean.edge.shape.duplicate_keys
[[maybe_unused]] static const registrar test_clean_edge_shape_duplicates{
    "clean.edge.shape.duplicate_keys", [] {
      check_eq(clean_ok(shape(R"({"a":1,"a":"x"})"), "duplicate mixed"),
               clean_ok(shape(R"({"a":"x"})"), "duplicate mixed single"));
      check_eq(clean_ok(shape(R"({"a":1,"\u0061":2.5})"), "duplicate escaped"),
               clean_ok(shape(R"({"a":2.5})"), "duplicate escaped single"));
      check_eq(
          clean_ok(shape(R"([{"a":1},{"a":true,"a":2.5}])"),
                   "duplicate array"),
          std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                      "\"fields\":{\"a\":{\"type\":\"number\"}},"
                      "\"required\":[\"a\"]}}"});
      check_eq(
          clean_ok(shape(R"([{"a":1},{}])"), "empty object clears required"),
          std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                      "\"fields\":{\"a\":{\"type\":\"integer\"}},"
                      "\"required\":[]}}"});
      check_eq(
          clean_ok(shape(R"([{},{"a":1}])"), "empty object first"),
          std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                      "\"fields\":{\"a\":{\"type\":\"integer\"}},"
                      "\"required\":[]}}"});
      check_eq(
          clean_ok(shape(R"({"a":[{},{}]})"), "nested empty objects"),
          std::string{"{\"type\":\"object\",\"fields\":{\"a\":{\"type\":"
                      "\"array\",\"items\":{\"type\":\"object\",\"fields\":{},"
                      "\"required\":[]}}},\"required\":[\"a\"]}"});
      check_eq(clean_ok(shape(R"([[],[1],[],[]])"), "empty arrays"),
               clean_ok(shape(R"([[1]])"), "empty arrays nonempty"));
      check_eq(
          clean_ok(shape(R"([{"a":{"b":1}},{"a":{}}])"), "nested required"),
          std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                      "\"fields\":{\"a\":{\"type\":\"object\",\"fields\":{"
                      "\"b\":{\"type\":\"integer\"}},\"required\":[]}},"
                      "\"required\":[\"a\"]}}"});
      check_eq(
          clean_ok(shape(R"([{"a":1},{"b":2},{"c":3,"a":4}])"),
                   "required exhausted then new fields"),
          std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                      "\"fields\":{\"a\":{\"type\":\"integer\"},"
                      "\"b\":{\"type\":\"integer\"},"
                      "\"c\":{\"type\":\"integer\"}},"
                      "\"required\":[]}}"});
    }};

// @test clean.edge.shape.large_and_deep
[[maybe_unused]] static const registrar test_clean_edge_shape_large_deep{
    "clean.edge.shape.large_and_deep", [] {
      constexpr std::size_t kDepth = 200;
      std::string deep;
      deep.reserve(kDepth * 2 + 1);
      for (std::size_t i = 0; i < kDepth; ++i) {
        deep.push_back('[');
      }
      deep.push_back('1');
      for (std::size_t i = 0; i < kDepth; ++i) {
        deep.push_back(']');
      }
      std::string expected_deep;
      expected_deep.reserve(64 + kDepth * 24);
      for (std::size_t i = 0; i < kDepth; ++i) {
        expected_deep += "{\"type\":\"array\",\"items\":";
      }
      expected_deep += "{\"type\":\"integer\"}";
      expected_deep.append(kDepth, '}');
      check_eq(clean_ok(shape(deep), "deep arrays"), expected_deep);

      constexpr std::size_t kWide = 512;
      const auto wide_key = [](std::size_t index) {
        std::string key = "k";
        key.push_back(static_cast<char>('0' + (index / 100U)));
        key.push_back(static_cast<char>('0' + ((index / 10U) % 10U)));
        key.push_back(static_cast<char>('0' + (index % 10U)));
        return key;
      };
      std::string wide = "{";
      for (std::size_t i = 0; i < kWide; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"";
        wide += wide_key(i);
        wide += "\":";
        wide += (i % 2 == 0) ? "1" : "\"x\"";
      }
      wide.push_back('}');
      std::string expected_wide = "{\"type\":\"object\",\"fields\":{";
      for (std::size_t i = 0; i < kWide; ++i) {
        if (i != 0) {
          expected_wide.push_back(',');
        }
        expected_wide += "\"";
        expected_wide += wide_key(i);
        expected_wide += "\":{\"type\":\"";
        expected_wide += (i % 2 == 0) ? "integer" : "string";
        expected_wide += "\"}";
      }
      expected_wide += "},\"required\":[";
      for (std::size_t i = 0; i < kWide; ++i) {
        if (i != 0) {
          expected_wide.push_back(',');
        }
        expected_wide += "\"";
        expected_wide += wide_key(i);
        expected_wide += "\"";
      }
      expected_wide += "]}";
      check_eq(clean_ok(shape(wide), "wide object"), expected_wide);

      std::string large = "[";
      for (std::size_t i = 0; i < 400; ++i) {
        if (i != 0) {
          large.push_back(',');
        }
        large += "{\"id\":";
        large += std::to_string(i);
        large += ",\"value\":";
        large += (i % 3 == 0) ? "1" : ((i % 3 == 1) ? "1.5" : "true");
        large += ",\"maybe\":";
        large += (i % 4 == 0) ? "null" : "\"s\"";
        if (i % 2 == 0) {
          large += ",\"even\":true";
        }
        large.push_back('}');
      }
      large.push_back(']');
      const std::string expected_large =
          "{\"type\":\"array\",\"items\":{\"type\":\"object\",\"fields\":{"
          "\"even\":{\"type\":\"boolean\"},"
          "\"id\":{\"type\":\"integer\"},"
          "\"maybe\":{\"type\":\"mixed\"},"
          "\"value\":{\"type\":\"mixed\"}},"
          "\"required\":[\"id\",\"maybe\",\"value\"]}}";
      check_eq(clean_ok(shape(large), "large array shape"), expected_large);
    }};

// @test clean.edge.errors_all_located
[[maybe_unused]] static const registrar test_clean_edge_errors_located{
    "clean.edge.errors_all_located", [] {
      const std::string input = "{\n  \"a\": 1,\n  \"b\": tru\n}";
      const std::size_t bad = input.find("tru");
      expect_failure_line(minify(input), bad, error_code::invalid_literal,
                          3, 8, "minify located");
      expect_failure_line(pretty(input), bad, error_code::invalid_literal,
                          3, 8, "pretty located");
      expect_failure_line(canonical(input), bad, error_code::invalid_literal,
                          3, 8, "canonical located");
      auto printed = fingerprint(input);
      check(!printed.has_value(), "fingerprint located fails");
      if (!printed) {
        expect_error_line(printed.error(), bad, error_code::invalid_literal,
                          3, 8, "fingerprint located");
      }
      const std::size_t dom_bad = input.find('\n', bad);
      expect_failure_line(prune(input), dom_bad, error_code::invalid_literal,
                          3, 11, "prune located");
      auto merged = merge(input, "{}");
      check(!merged.has_value(), "merge located fails");
      if (!merged) {
        check_eq(merged.error().offset, dom_bad);
        check_eq(merged.error().line, std::uint32_t{3});
        check_eq(merged.error().column, std::uint32_t{11});
      }
      auto shaped = shape(input);
      check(!shaped.has_value(), "shape located fails");
      if (!shaped) {
        check_eq(shaped.error().offset, dom_bad);
        check_eq(shaped.error().line, std::uint32_t{3});
        check_eq(shaped.error().column, std::uint32_t{11});
      }
    }};

// @test clean.edge.pipeline_consistency
[[maybe_unused]] static const registrar test_clean_edge_pipeline{
    "clean.edge.pipeline_consistency", [] {
      const std::string samples[] = {
          R"({"b":{"d":[1,2.5,null],"c":true},"a":"\u00e9","e":[]})",
          R"({"users":[{"name":"A","tags":[]},{"name":"B","note":null}]})",
          R"({"z":1e2,"y":-0.0,"x":"a\/b"})",
      };
      for (const std::string& sample : samples) {
        const std::string compact = clean_ok(minify(sample), "minify");
        const std::string formatted = clean_ok(pretty(sample), "pretty");
        const std::string canon = clean_ok(canonical(sample), "canonical");
        const std::string pruned = clean_ok(prune(sample), "prune");
        const std::string shaped = clean_ok(shape(sample), "shape");
        check(reflect::json::parse(compact).has_value(), "minify parses");
        check(reflect::json::parse(formatted).has_value(), "pretty parses");
        check(reflect::json::parse(canon).has_value(), "canonical parses");
        check(reflect::json::parse(pruned).has_value(), "prune parses");
        check(reflect::json::parse(shaped).has_value(), "shape parses");
        check_eq((*fingerprint(sample)).value,
                 (*fingerprint(compact)).value);
        check_eq((*fingerprint(sample)).value,
                 (*fingerprint(formatted)).value);
        check_eq((*fingerprint(sample)).value,
                 (*fingerprint(canon)).value);
        check_eq(clean_ok(canonical(compact), "canonical compact"), canon);
        check_eq(clean_ok(canonical(formatted), "canonical formatted"),
                 canon);
        check_eq(clean_ok(canonical(pruned), "canonical pruned"),
                 clean_ok(canonical(pruned), "canonical pruned idempotent"));
        check_eq((*fingerprint(canon)).hex(),
                 hex64(fnv1a64(canon)));
      }
    }};

// @test clean.edge.merge_roundtrip_canonical
[[maybe_unused]] static const registrar test_clean_edge_merge_roundtrip{
    "clean.edge.merge_roundtrip_canonical", [] {
      const std::string left =
          R"({"a":{"x":1,"y":"\u00e9"},"list":[1,2],"same":true})";
      const std::string right =
          R"({"a":{"y":"z","z":null},"list":[3],"new":"\/"})";
      const std::string merged =
          clean_ok(merge(left, right), "merge");
      check_eq(merged,
               std::string{"{\"a\":{\"x\":1,\"y\":\"z\",\"z\":null},"
                           "\"list\":[3],\"same\":true,\"new\":\"/\"}"});
      const std::string canon = clean_ok(canonical(merged), "canonical");
      auto reparsed = reflect::json::parse(merged);
      check(reparsed.has_value(), "merged parses");
      auto reparsed_canon = reflect::json::parse(canon);
      check(reparsed_canon.has_value(), "canonical merged parses");
      if (reparsed_canon) {
        check_eq(reflect::json::stringify(*reparsed_canon),
                 std::string{"{\"a\":{\"x\":1,\"y\":\"z\",\"z\":null},"
                             "\"list\":[3],\"new\":\"/\",\"same\":true}"});
      }
      const std::string pruned = clean_ok(prune(merged), "prune merged");
      check_eq(pruned,
               std::string{"{\"a\":{\"x\":1,\"y\":\"z\"},\"list\":[3],"
                           "\"same\":true,\"new\":\"/\"}"});
    }};

// @test clean.edge.canonical_string_idempotence
[[maybe_unused]] static const registrar test_clean_edge_canonical_strings{
    "clean.edge.canonical_string_idempotence", [] {
      const std::string inputs[] = {
          R"("")",
          R"("plain text")",
          R"("quote \" backslash \\ slash \/")",
          R"("\b\f\n\r\t")",
          R"("\u0000\u001f\u0020\u007f")",
          "\"\xc3\xa9\xe2\x82\xac\"",
          "\"\xf0\x9f\x98\x80\"",
          R"("\ud834\udd1e")",
      };
      for (const std::string& input : inputs) {
        const std::string first = clean_ok(canonical(input), "first");
        const std::string second = clean_ok(canonical(first), "second");
        check_eq(second, first);
        auto parsed = reflect::json::parse(first);
        check(parsed.has_value(), "canonical string parses");
        if (parsed) {
          check_eq(parsed->root().as_string(),
                   reflect::json::parse(input)->root().as_string());
        }
      }
    }};

// @test clean.edge.pretty_minify_roundtrip
[[maybe_unused]] static const registrar test_clean_edge_pretty_roundtrip{
    "clean.edge.pretty_minify_roundtrip", [] {
      const std::string samples[] = {
          R"({"a":[1,2,{"b":null}],"c":{},"d":[]})",
          R"([true,false,"x\ny",-1.5,1e+3])",
          R"({"u":"\u00e9","s":"\"\\\/"})",
          R"({"a":1,"a":2})",
      };
      for (const std::string& sample : samples) {
        const std::string compact = clean_ok(minify(sample), "minify");
        const std::string formatted = clean_ok(
            pretty(sample, reflect::json::clean::pretty_options{
                               .indent = 2, .sort_keys = false,
                               .trailing_newline = true}),
            "pretty");
        check(compact.back() != '\n', "minify has no newline");
        check(formatted.back() == '\n', "pretty trailing newline");
        check_eq(clean_ok(minify(formatted), "minify formatted"), compact);
        check_eq(clean_ok(minify(compact), "minify compact"), compact);
        check_eq((*fingerprint(compact)).value,
                 (*fingerprint(formatted)).value);
      }
    }};

// @test clean.edge.shape.shape_shape
[[maybe_unused]] static const registrar test_clean_edge_shape_shape{
    "clean.edge.shape.shape_shape", [] {
      const std::string original =
          R"([{"a":1,"b":"x"},{"a":2.5,"c":null}])";
      const std::string first = clean_ok(shape(original), "shape");
      const std::string second = clean_ok(shape(first), "shape of shape");
      check_eq(second, clean_ok(shape(first), "shape deterministic"));
      check(second.find("\"type\":\"object\"") != std::string::npos,
            "shape of shape has object type");
      check(second.find("\"required\"") != std::string::npos,
            "shape of shape has required");
      auto parsed = reflect::json::parse(second);
      check(parsed.has_value(), "shape of shape parses");
      const std::string reordered = clean_ok(
          canonical(original), "canonical original");
      check_eq(clean_ok(shape(reordered), "shape canonical"), first);
    }};

// @test clean.edge.merge.type_matrix
[[maybe_unused]] static const registrar test_clean_edge_merge_types{
    "clean.edge.merge.type_matrix", [] {
      reflect::json::clean::merge_options reject;
      reject.policy = conflict_policy::reject;
      const std::string values[] = {
          "null", "true", "false", "0", "1", "1.5", "\"x\"", "[]", "[1]",
          "{}", R"({"a":1})",
      };
      for (const std::string& left : values) {
        for (const std::string& right : values) {
          auto merged = merge(left, right, reject);
          const bool same = left == right;
          if (same) {
            check(merged.has_value(),
                  "equal values merge: " + left);
          } else if ((left == "{}" && right.starts_with("{")) ||
                     (right == "{}" && left.starts_with("{"))) {
            check(merged.has_value(),
                  "objects merge with empty: " + left + " " + right);
          } else {
            check(!merged.has_value(),
                  "distinct values conflict: " + left + " vs " + right);
            if (!merged) {
              check_eq(merged.error().code, error_code::conflict);
            }
          }
        }
      }
    }};

// @test clean.edge.fingerprint_canonical_equivalence
[[maybe_unused]] static const registrar test_clean_edge_fingerprint_equiv{
    "clean.edge.fingerprint_canonical_equivalence", [] {
      const std::string samples[] = {
          R"({"b":2,"a":1})",
          R"([true,false,null,1.5,"x"])",
          R"({"u":"\u00e9","e":1e2,"z":-0})",
          R"("escaped \u0041 \/ \n")",
      };
      for (const std::string& sample : samples) {
        const std::string canon = clean_ok(canonical(sample), "canonical");
        auto fp = fingerprint(sample);
        check(fp.has_value(), "fingerprint succeeds");
        if (fp) {
          check_eq(fp->value, fnv1a64(canon));
          check_eq(fp->hex(), hex64(fnv1a64(canon)));
          check_eq(fp->hex().size(), std::size_t{16});
          for (const char c : fp->hex()) {
            check((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'),
                  "hex digit lowercase");
          }
        }
      }
      auto empty_fp = fingerprint("");
      check(!empty_fp.has_value(), "empty fingerprint fails");
      if (!empty_fp) {
        check_eq(empty_fp.error().code, error_code::unexpected_eof);
      }
    }};


// @test clean.edge.shape.arena_wide_fields
[[maybe_unused]] static const registrar test_clean_edge_shape_arena_wide{
    "clean.edge.shape.arena_wide_fields", [] {
      constexpr std::size_t field_count = 24;
      std::string input{"{"};
      for (std::size_t step = 0; step < field_count; ++step) {
        const std::size_t index = (step * 7U) % field_count;
        if (step != 0) {
          input.push_back(',');
        }
        input += "\"k";
        input.push_back(static_cast<char>('0' + (index / 10U)));
        input.push_back(static_cast<char>('0' + (index % 10U)));
        input += "\":";
        if (index == 3) {
          input += "[]";
        } else if (index == 4) {
          input += "{}";
        } else if (index == 18) {
          input += "true";
        } else if (index == 19) {
          input += "null";
        } else if (index == 20) {
          input += "\"s\"";
        } else if (index == 21) {
          input += "1.5";
        } else {
          input += std::to_string(index);
        }
      }
      input.push_back('}');

      const auto append_wide_type = [](std::string& out, std::size_t index) {
        if (index == 3) {
          out += "\"array\"";
        } else if (index == 4) {
          out += "\"object\",\"fields\":{},\"required\":[]";
        } else if (index == 18) {
          out += "\"boolean\"";
        } else if (index == 19) {
          out += "\"null\"";
        } else if (index == 20) {
          out += "\"string\"";
        } else if (index == 21) {
          out += "\"number\"";
        } else {
          out += "\"integer\"";
        }
      };
      const auto append_key = [](std::string& out, std::size_t index) {
        out += "\"k";
        out.push_back(static_cast<char>('0' + (index / 10U)));
        out.push_back(static_cast<char>('0' + (index % 10U)));
        out.push_back('"');
      };

      std::string expected{
          "{\"type\":\"object\",\"fields\":{"};
      for (std::size_t index = 0; index < field_count; ++index) {
        if (index != 0) {
          expected.push_back(',');
        }
        append_key(expected, index);
        expected.push_back(':');
        expected.push_back('{');
        expected += "\"type\":";
        append_wide_type(expected, index);
        expected.push_back('}');
      }
      expected += "},\"required\":[";
      for (std::size_t index = 0; index < field_count; ++index) {
        if (index != 0) {
          expected.push_back(',');
        }
        append_key(expected, index);
      }
      expected += "]}";
      check_eq(clean_ok(shape(input), "wide shape"), expected);
      check_eq(
          clean_ok(shape(clean_ok(canonical(input), "wide canonical")),
                   "wide canonical shape"),
          expected);

      std::string merged = "[";
      merged += input;
      merged += R"(,{"k00":true,"k12":"w","k23":null}])";
      std::string merged_expected{
          "{\"type\":\"array\",\"items\":{\"type\":\"object\","
          "\"fields\":{"};
      for (std::size_t index = 0; index < field_count; ++index) {
        if (index != 0) {
          merged_expected.push_back(',');
        }
        append_key(merged_expected, index);
        merged_expected.push_back(':');
        merged_expected.push_back('{');
        merged_expected += "\"type\":";
        if (index == 0 || index == 12 || index == 23) {
          merged_expected += "\"mixed\"";
        } else {
          append_wide_type(merged_expected, index);
        }
        merged_expected.push_back('}');
      }
      merged_expected += "},\"required\":[\"k00\",\"k12\",\"k23\"]}}";
      check_eq(clean_ok(shape(merged), "wide merged shape"),
               merged_expected);
    }};

// @test clean.edge.shape.required_intersection
[[maybe_unused]] static const registrar test_clean_edge_shape_required{
    "clean.edge.shape.required_intersection", [] {
      struct shape_case {
        std::string_view input;
        std::string_view expected;
        std::string_view what;
      };
      const shape_case cases[] = {
          {R"([{"a":1,"b":2,"c":3},{"a":4,"c":5},{"b":6,"c":7}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"c":{"type":"integer"}},"required":["c"]}})",
           "shrink from both sides"},
          {R"([{"a":1},{"a":2,"b":3},{"a":4}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"}},"required":["a"]}})",
           "optional stays optional"},
          {R"([{"a":1,"b":2},{"c":3,"d":4}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"c":{"type":"integer"},"d":{"type":"integer"}},"required":[]}})",
           "disjoint fields"},
          {R"([{"a":1,"b":2},{}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"}},"required":[]}})",
           "empty object clears required"},
          {R"([{},{"a":1}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"}},"required":[]}})",
           "new field is optional"},
          {R"([{"a":{"x":1,"y":2}},{"a":{"x":3,"z":4}},{"a":{"x":5}}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"object","fields":{"x":{"type":"integer"},"y":{"type":"integer"},"z":{"type":"integer"}},"required":["x"]}},"required":["a"]}})",
           "nested intersection"},
          {R"([{"a":[1]},{"a":[2.5]},{"a":[]}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"array","items":{"type":"number"}}},"required":["a"]}})",
           "empty array ignored in merge"},
          {R"([{"a":{}},{"a":[]}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})",
           "object replaced by array"},
          {R"([{"a":1},[],{"a":2}])",
           R"({"type":"array","items":{"type":"mixed"}})",
           "array mixed stays mixed"},
          {R"([[{"a":1}],[{"b":2}]])",
           R"({"type":"array","items":{"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"}},"required":[]}}})",
           "nested arrays merge objects"},
          {R"({"":1,"a":2})",
           R"({"type":"object","fields":{"":{"type":"integer"},"a":{"type":"integer"}},"required":["","a"]})",
           "empty key ordering"},
          {R"([{"\u0061":1},{"a":"x"}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})",
           "decoded keys match raw keys"},
          {R"([{"a":1,"a":"x"},{"a":true}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})",
           "duplicate object key last wins"},
          {R"({"b":1,"a":2,"0":3})",
           R"({"type":"object","fields":{"0":{"type":"integer"},"a":{"type":"integer"},"b":{"type":"integer"}},"required":["0","a","b"]})",
           "digit key ordering"},
      };
      for (const shape_case& item : cases) {
        check_eq(clean_ok(shape(item.input), item.what), item.expected);
      }
    }};

// @test clean.edge.shape.insertion_points
[[maybe_unused]] static const registrar test_clean_edge_shape_insertion{
    "clean.edge.shape.insertion_points", [] {
      const std::string input =
          R"([{"b":1,"d":2},{"a":3,"c":4,"e":5},{"0":6,"f":7,"z":8},)"
          R"({"a":true,"m":[1],"z":{"q":9}}])";
      const std::string expected =
          R"({"type":"array","items":{"type":"object","fields":{)"
          R"("0":{"type":"integer"},)"
          R"("a":{"type":"mixed"},)"
          R"("b":{"type":"integer"},)"
          R"("c":{"type":"integer"},)"
          R"("d":{"type":"integer"},)"
          R"("e":{"type":"integer"},)"
          R"("f":{"type":"integer"},)"
          R"("m":{"type":"array","items":{"type":"integer"}},)"
          R"("z":{"type":"mixed"}},"required":[]}})";
      check_eq(clean_ok(shape(input), "insertion shape"), expected);
      const std::string pretty_input =
          clean_ok(pretty(input), "insertion pretty");
      check_eq(clean_ok(shape(pretty_input), "pretty insertion shape"),
               expected);
      check_eq(clean_ok(shape(pretty_input), "repeat insertion shape"),
               expected);
    }};

// @test clean.edge.shape.byte_order_and_escapes
[[maybe_unused]] static const registrar test_clean_edge_shape_byte_order{
    "clean.edge.shape.byte_order_and_escapes", [] {
      const std::string input =
          "{\"\\u0080\":1,\"a\":2,\"\\u007f\":3,\"\\u0000\":4}";
      const std::string expected =
          "{\"type\":\"object\",\"fields\":{\"\\u0000\":{\"type\":\"integer\"},"
          "\"a\":{\"type\":\"integer\"},"
          "\"\x7f\":{\"type\":\"integer\"},"
          "\"\xc2\x80\":{\"type\":\"integer\"}},"
          "\"required\":[\"\\u0000\",\"a\",\"\x7f\",\"\xc2\x80\"]}";
      check_eq(clean_ok(shape(input), "byte order shape"), expected);
      auto reparsed = reflect::json::parse(expected);
      check(reparsed.has_value(), "byte order shape parses");
      check_eq(clean_ok(shape(expected), "byte order shape of shape"),
               clean_ok(shape(expected), "byte order shape of shape repeat"));
    }};

// @test clean.edge.number_range_differential
[[maybe_unused]] static const registrar test_clean_edge_number_range_parity{
    "clean.edge.number_range_differential", [] {
      std::string scratch;
      const auto check_parity = [&](std::string_view text,
                                    std::string_view what) {
        std::string normalized;
        const bool expected =
            reflect::json::clean::detail::normalize_number(text, normalized);
        scratch.clear();
        const bool actual =
            reflect::json::clean::detail::number_in_range(text, scratch);
        if (actual != expected) {
          fail(std::string{what} + " parity mismatch for " + quote(text) +
               ": number_in_range=" + (actual ? "true" : "false") +
               " normalize_number=" + (expected ? "true" : "false"));
        }
      };

      const char alphabet[] = {'\0', '0', '1', '9', '-',
                               '+',  '.', 'e', 'E', 'x', ' '};
      constexpr std::size_t alphabet_size =
          sizeof(alphabet) / sizeof(alphabet[0]);
      for (std::size_t length = 0; length <= 4; ++length) {
        std::size_t total = 1;
        for (std::size_t i = 0; i < length; ++i) {
          total *= alphabet_size;
        }
        for (std::size_t combination = 0; combination < total;
             ++combination) {
          std::string text(length, '\0');
          std::size_t value = combination;
          for (std::size_t position = 0; position < length; ++position) {
            text[position] = alphabet[value % alphabet_size];
            value /= alphabet_size;
          }
          check_parity(text, "exhaustive short");
        }
      }

      std::string long_zero_prefix = std::string(400, '0') + "1";
      std::string long_zero_integer(400, '0');
      std::string long_zero_fraction = "0." + std::string(400, '0') + "1";
      std::string long_zero_exponent =
          "1e" + std::string(400, '0') + "1";
      const std::string malformed[] = {
          std::string{},
          std::string{"-"},
          std::string{"+"},
          std::string{"."},
          std::string{"e"},
          std::string{"E"},
          std::string{"1."},
          std::string{".1"},
          std::string{"1e"},
          std::string{"1e+"},
          std::string{"1e-"},
          std::string{"1e++2"},
          std::string{"--1"},
          std::string{"01"},
          std::string{"0001"},
          std::string{"1x"},
          std::string{"1.2x"},
          std::string{"1e2x"},
          std::string{" 1"},
          std::string{"1 "},
          std::string{"1.2.3"},
          std::string{"0x10p2"},
          std::string{"1e2.3"},
          std::string{"1d2"},
          std::string{"inf"},
          std::string{"nan"},
          std::string{"-inf"},
          std::string{"+1"},
          std::string{"1\0", 2},
          std::string{"1.0\0", 4},
          std::string{"1e2\0", 4},
          std::string{"\0", 1},
          std::string{"\0" "1", 2},
          long_zero_prefix,
          long_zero_integer,
          long_zero_fraction,
          long_zero_exponent,
      };
      for (const std::string& text : malformed) {
        check_parity(text, "malformed");
      }

      std::vector<std::string> mantissas = {
          "0",
          "-0",
          "1",
          "-1",
          "9",
          "10",
          "99",
          "123",
          "1.0",
          "-0.0",
          "1.50",
          "0.0001",
          "123.4500",
          "0.000000000000000000000000000001",
          "9223372036854775807",
          "-9223372036854775808",
          "9223372036854775808",
          "1.7976931348623157",
          "-1.7976931348623157",
          "5",
          "1.0000000000000002",
          "0.30000000000000004",
      };
      mantissas.push_back(std::string(307, '9'));
      mantissas.push_back("-" + std::string(307, '9'));
      mantissas.push_back("1" + std::string(307, '0'));
      mantissas.push_back("1" + std::string(308, '0'));
      mantissas.push_back("9" + std::string(308, '9'));
      mantissas.push_back("-9" + std::string(308, '9'));
      mantissas.push_back("1" + std::string(309, '0'));
      mantissas.push_back("17976931348623157" + std::string(292, '0'));
      mantissas.push_back("17976931348623158" + std::string(292, '0'));
      mantissas.push_back("17976931348623159" + std::string(292, '0'));
      mantissas.push_back("0." + std::string(400, '0') + "1");
      const std::string exponents[] = {
          "",
          "e0",
          "e+0",
          "e-0",
          "E0",
          "e1",
          "e-1",
          "e2",
          "e-2",
          "e307",
          "e-307",
          "e308",
          "e-308",
          "e309",
          "e-309",
          "e324",
          "e-324",
          "e400",
          "e500",
          "e999999999999999999999999999999999999999",
          "e-999999999999999999999999999999999999999",
          "e000000000000000000000000000000000000000001",
          "e-0000000000000000000000000000000000000000001",
          "E+0000000000000000000000000000000000000000001",
      };
      for (const std::string& mantissa : mantissas) {
        for (const std::string& exponent : exponents) {
          const std::string candidate = mantissa + exponent;
          check_parity(candidate, "valid");
          std::string normalized;
          const bool expected = reflect::json::clean::detail::normalize_number(
              candidate, normalized);
          auto canon = canonical(candidate);
          if (expected) {
            check(canon.has_value(),
                  "canonical accepts in-range " + quote(candidate));
            if (canon) {
              check_eq(*canon, normalized);
            }
            auto fp = fingerprint(candidate);
            check(fp.has_value(),
                  "fingerprint accepts in-range " + quote(candidate));
            if (fp) {
              check_eq(fp->value, fnv1a64(normalized));
            }
          } else {
            check(!canon.has_value(),
                  "canonical rejects out-of-range " + quote(candidate));
            if (!canon) {
              check_eq(canon.error().code,
                       error_code::number_out_of_range);
              check_eq(canon.error().offset, std::size_t{0});
              check_eq(canon.error().message,
                       std::string{"number out of range"});
            }
            auto fp = fingerprint(candidate);
            check(!fp.has_value(),
                  "fingerprint rejects out-of-range " + quote(candidate));
            if (!fp) {
              check_eq(fp.error().code,
                       error_code::number_out_of_range);
            }
          }
        }
      }

      const std::string embedded_nul{"1\0", 2};
      check(!canonical(embedded_nul).has_value(),
            "canonical rejects numeric NUL");
      check(!fingerprint(embedded_nul).has_value(),
            "fingerprint rejects numeric NUL");
      check(!shape(embedded_nul).has_value(),
            "shape rejects numeric NUL");
      const std::string trailing_nul{"1.5\0later", 9};
      check(!canonical(trailing_nul).has_value(),
            "canonical rejects trailing NUL");
      check(!fingerprint(trailing_nul).has_value(),
            "fingerprint rejects trailing NUL");
      check(!shape(trailing_nul).has_value(),
            "shape rejects trailing NUL");

      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      const std::string prefixed[] = {
          "1.5tail", "-0xyz", "1e2x", "1e+400xyz", "1e-400xyz",
          "1e400tail", "0tail", "1.2.3tail", "9223372036854775808x",
          std::string{"1.5\0tail", 8},
      };
      for (const std::string& input : prefixed) {
        auto index = reflect::json::scanner::build(input, trailing);
        check(index.has_value(),
              "prefix number scanner accepts " + quote(input));
        if (!index) {
          continue;
        }
        check_eq(index->size(), std::size_t{1});
        if (index->size() != 1) {
          continue;
        }
        const auto& token = index->at(0);
        check_eq(token.kind, reflect::json::scanner::token_kind::number);
        const std::string_view lexeme = std::string_view{input}.substr(
            token.begin,
            static_cast<std::size_t>(token.end - token.begin));
        check_parity(lexeme, "prefix");
        std::string normalized;
        const bool expected =
            reflect::json::clean::detail::normalize_number(lexeme, normalized);
        auto canon = canonical(lexeme);
        if (expected) {
          check(canon.has_value(), "prefix lexeme accepted");
          if (canon) {
            check_eq(*canon, normalized);
          }
        } else {
          check(!canon.has_value(), "prefix lexeme rejected");
        }
      }
    }};

// @test clean.edge.small_shape_errors_differential
[[maybe_unused]] static const registrar test_clean_edge_small_shape_errors{
    "clean.edge.small_shape_errors_differential", [] {
      const std::string padding(2048, ' ');
      const std::string samples[] = {
          R"({"a":1,"b":[1,2,3,],"c":{"d":true}})",
          R"({"a" 1})",
          R"({"a":})",
          R"({"a":1,})",
          R"({"a":1} trailing)",
          R"({"a":1e999})",
          R"({"a":"\q"})",
          R"({"a":[1,2})",
          R"({"a":{"b":1})",
          R"({"a":nul})",
      };
      for (const std::string& sample : samples) {
        const auto compact = shape(sample);
        const auto padded = shape(padding + sample);
        check(!compact.has_value(), "compact malformed shape fails");
        check(!padded.has_value(), "padded malformed shape fails");
        if (!compact && !padded) {
          check_eq(compact.error().message, padded.error().message);
          check_eq(compact.error().code, padded.error().code);
          check_eq(padded.error().offset,
                   compact.error().offset + padding.size());
          check_eq(padded.error().line, compact.error().line);
          check_eq(
              padded.error().column,
              compact.error().column +
                  static_cast<std::uint32_t>(padding.size()));
        }
      }
    }};

// @test clean.edge.small_shape_arena_boundaries
[[maybe_unused]] static const registrar test_clean_edge_small_shape_arena{
    "clean.edge.small_shape_arena_boundaries", [] {
      const std::string padding(2048, ' ');
      const auto parity = [&](std::string_view input,
                              std::string_view what) {
        const std::string compact = clean_ok(shape(input), what);
        const std::string padded = clean_ok(
            shape(std::string{padding} + std::string{input}),
            std::string{what} + " padded");
        check_eq(compact, padded);
        auto parsed = reflect::json::parse(compact);
        check(parsed.has_value(), std::string{what} + " parses");
        if (parsed) {
          check_eq(reflect::json::stringify(*parsed), compact);
        }
        return compact;
      };

      const std::string small_base =
          R"({"a":1,"b":[true,null,"x"],"c":{"d":1.5}})";
      const std::string base_shape = parity(small_base, "base");
      constexpr std::size_t input_limits[] = {1023, 1024, 1025, 1026, 2048};
      for (const std::size_t limit : input_limits) {
        check(limit > small_base.size(), "padding limit exceeds base");
        std::string input(limit - small_base.size(), ' ');
        input += small_base;
        check_eq(clean_ok(shape(input), "size-gate shape"), base_shape);
        input.insert(0, "\t\n");
        check_eq(clean_ok(shape(input), "size-gate padded shape"),
                 base_shape);
      }

      const auto make_object = [](std::size_t count, bool duplicate_tail) {
        std::string out{"{"};
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "\"k";
          out += (i < 10 ? "0" : "");
          out += std::to_string(i);
          out += "\":";
          switch (i % 5U) {
            case 0:
              out += std::to_string(static_cast<int>(i));
              break;
            case 1:
              out += "1.5";
              break;
            case 2:
              out += "true";
              break;
            case 3:
              out += "null";
              break;
            default:
              out += "\"v\"";
              break;
          }
        }
        if (duplicate_tail) {
          out += ",\"k00\":99";
        }
        out.push_back('}');
        return out;
      };

      const auto expected_object = [](std::size_t count) {
        std::string out{
            "{\"type\":\"object\",\"fields\":{"};
        const auto type_for = [](std::size_t i) -> const char* {
          switch (i % 5U) {
            case 0:
              return "integer";
            case 1:
              return "number";
            case 2:
              return "boolean";
            case 3:
              return "null";
            default:
              return "string";
          }
        };
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "\"k";
          out += (i < 10 ? "0" : "");
          out += std::to_string(i);
          out += "\":{\"type\":\"";
          out += type_for(i);
          out += "\"}";
        }
        out += "},\"required\":[";
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "\"k";
          out += (i < 10 ? "0" : "");
          out += std::to_string(i);
          out += "\"";
        }
        out += "]}";
        return out;
      };

      constexpr std::size_t member_counts[] = {0, 1, 2, 7, 8, 15, 16, 17, 20};
      for (const std::size_t count : member_counts) {
        const std::string text = make_object(count, false);
        const std::string got = parity(text, "member count");
        check_eq(got, expected_object(count));
        if (count <= 16) {
          const std::string dup = make_object(count, count > 0);
          const std::string dup_got = parity(dup, "duplicate tail");
          if (count > 0) {
            check(dup_got.find("\"k00\":{\"type\":\"integer\"}") !=
                      std::string::npos ||
                  dup_got.find("\"k00\":{\"type\":\"number\"}") !=
                      std::string::npos,
                  "duplicate tail keeps last value type");
            check_eq(dup_got.find("\"k00\""),
                     dup_got.rfind("\"k00\""));
          }
        }
      }
      for (const std::size_t count : {std::size_t{15}, std::size_t{16},
                                      std::size_t{17}, std::size_t{33}}) {
        const std::string dup = make_object(count, true);
        const std::string dup_got = parity(dup, "wide duplicate");
        check(dup_got.find("\"k00\"") != std::string::npos,
              "wide duplicate reports key zero");
      }

      const auto make_unique_field_array = [](std::size_t items) {
        std::string out{"["};
        for (std::size_t i = 0; i < items; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "{\"u";
          out += std::to_string(i);
          out += "\":";
          out += std::to_string(static_cast<int>(i));
          out += "}";
        }
        out.push_back(']');
        return out;
      };
      for (std::size_t items = 1; items <= 70; ++items) {
        const std::string text = make_unique_field_array(items);
        if (text.size() > 1000) {
          continue;
        }
        const std::string got = parity(text, "unique field array");
        check(got.starts_with("{\"type\":\"array\",\"items\":{\"type\":\"object\""),
              "unique field array root shape");
        if (items == 62 || items == 63 || items == 64) {
          check(got.find("\"required\":[]") != std::string::npos,
                "disjoint fields drop required");
        }
      }

      for (std::size_t items : {std::size_t{8}, std::size_t{9}}) {
        std::string out{"["};
        for (std::size_t i = 0; i < items; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += make_object(16, false);
        }
        out.push_back(']');
        const std::string got = parity(out, "field budget array");
        check(got.find("\"k15\"") != std::string::npos,
              "field budget keeps all keys");
        check(got.find("\"required\":[") != std::string::npos,
              "field budget keeps required");
      }

      const auto nested_with_object = [](std::size_t depth) {
        std::string out;
        out.append(depth, '[');
        out += R"({"a":1})";
        out.append(depth, ']');
        return out;
      };
      for (std::size_t depth : {std::size_t{28}, std::size_t{30},
                                std::size_t{31}, std::size_t{32},
                                std::size_t{33}, std::size_t{40}}) {
        const std::string text = nested_with_object(depth);
        const std::string got = parity(text, "nested depth");
        std::string expected;
        expected.reserve(depth * 26 + 40);
        for (std::size_t i = 0; i < depth; ++i) {
          expected += "{\"type\":\"array\",\"items\":";
        }
        expected +=
            "{\"type\":\"object\",\"fields\":{\"a\":{\"type\":\"integer\"}},"
            "\"required\":[\"a\"]}";
        expected.append(depth, '}');
        check_eq(got, expected);
      }

      const auto escaped_key_samples = [] {
        return std::vector<std::string>{
            R"({"a":1,"b":2})",
            R"({"a\u0062":1,"ab":2.5})",
            R"({"q\"k":1,"q\\k":2})",
            "{\"\xc3\xa9\":1,\"a\":2,\"z\":[true,false]}",
            R"({"a":{"b\/c":1},"a":{"b\/c":2.5}})",
            R"({"x":1,"x":2,"y":"\u0000"})",
            R"({"\t":1,"\n":2,"\r":3})",
        };
      };
      for (const std::string& sample : escaped_key_samples()) {
        const std::string got = parity(sample, "escaped keys");
        check_eq(clean_ok(shape(sample), "escaped keys repeat"), got);
        auto parsed = reflect::json::parse(got);
        check(parsed.has_value(), "escaped key shape parses");
      }

      const std::string stress_a = make_object(16, false);
      const std::string stress_b = make_unique_field_array(40);
      const std::string stress_c = nested_with_object(32);
      for (int round = 0; round < 25; ++round) {
        check_eq(clean_ok(shape(stress_a), "stress a"), expected_object(16));
        check_eq(clean_ok(shape(stress_b), "stress b"), parity(stress_b, "b"));
        check_eq(clean_ok(shape(stress_c), "stress c"),
                 clean_ok(shape(padding + stress_c), "stress c padded"));
        const auto bad = shape("{\"a\":[1,2,],\"b\":3}");
        check(!bad.has_value(), "stress bad fails");
        if (!bad) {
          check_eq(bad.error().code, error_code::syntax);
        }
      }
    }};

// @test clean.edge.small_shape_number_lexeme_matrix
[[maybe_unused]] static const registrar test_clean_edge_small_shape_numbers{
    "clean.edge.small_shape_number_lexeme_matrix", [] {
      const std::string padding(2048, ' ');
      const auto parity = [&](std::string_view input,
                              std::string_view what) {
        const auto compact = shape(input);
        const auto padded = shape(std::string{padding} + std::string{input});
        if (compact.has_value() != padded.has_value()) {
          fail(std::string{what} + " acceptance differs for " +
               quote(input));
        }
        if (compact && padded) {
          check_eq(*compact, *padded);
        }
        if (!compact && !padded) {
          check_eq(compact.error().code, padded.error().code);
          check_eq(compact.error().message, padded.error().message);
          check_eq(padded.error().offset,
                   compact.error().offset + padding.size());
          check_eq(compact.error().line, padded.error().line);
          check_eq(padded.error().column,
                   compact.error().column +
                       static_cast<std::uint32_t>(padding.size()));
        }
        return compact;
      };

      const char* const integer_lexemes[] = {
          "0", "-0", "1", "-1", "9", "10", "999", "9223372036854775807",
          "-9223372036854775808", "9223372036854775806",
          "-9223372036854775807", "9223372036854775808",
          "-9223372036854775809", "18446744073709551615",
          "999999999999999999999999999999999999999",
      };
      for (const char* lexeme : integer_lexemes) {
        const auto got = parity(lexeme, "integer lexeme");
        check(got.has_value(), "integer lexeme accepted");
        if (got) {
          const std::string expected =
              lexeme[0] == '-' || (lexeme[0] >= '0' && lexeme[0] <= '9' &&
                                   lexeme[0] != '9')
                  ? std::string{"{\"type\":\"integer\"}"}
                  : (std::string_view{lexeme} == "9" ||
                             std::string_view{lexeme} == "9223372036854775807" ||
                             std::string_view{lexeme} == "9223372036854775806"
                         ? std::string{"{\"type\":\"integer\"}"}
                         : std::string{"{\"type\":\"number\"}"});
          check_eq(*got, expected);
        }
      }

      const char* const decimal_lexemes[] = {
          "0.0", "-0.0", "1.0", "1.5", "-1.5", "0.0001", "1e2", "1E2",
          "1e+2", "1e-2", "1.7976931348623157e308", "5e-324",
          "2.2250738585072014e-308", "1e-400", "0.30000000000000004",
      };
      for (const char* lexeme : decimal_lexemes) {
        const auto got = parity(lexeme, "decimal lexeme");
        check(got.has_value(), "decimal lexeme accepted");
        if (got) {
          check_eq(*got, std::string{"{\"type\":\"number\"}"});
        }
      }

      const char* const overflow_lexemes[] = {
          "1e309", "-1e309", "1.7976931348623159e308",
          "1e999999999999999999999999999999", "1e+400", "1E400",
          "0e999999999999999999999999999999999999999",
      };
      for (const char* lexeme : overflow_lexemes) {
        const auto got = parity(lexeme, "overflow lexeme");
        check(!got.has_value(), "overflow lexeme rejected");
        if (!got) {
          check(got.error().code == error_code::number_out_of_range ||
                    got.error().code == error_code::out_of_range ||
                    got.error().code == error_code::invalid_number,
                "overflow error code");
        }
      }

      const char* const malformed_lexemes[] = {
          "-", "+1", "01", "00", "1.", ".5", "1e", "1e+", "1e-",
          "--1", "1.2.3", "1e2e3", "nan", "inf", "-inf", "0x10",
      };
      for (const char* lexeme : malformed_lexemes) {
        const auto got = parity(lexeme, "malformed lexeme");
        check(!got.has_value(), "malformed lexeme rejected");
        if (got) {
          check(false, "malformed lexeme returned output");
        }
      }

      const std::vector<std::string> wrappers = {
          R"({"n":%})",
          R"([%])",
          R"([{"a":%}])",
          R"({"a":[%,1],"b":{"c":%}})",
          R"([{"x":%,"y":true},{"x":%,"z":null}])",
      };
      const char* const value_lexemes[] = {
          "0", "-0", "1", "-1", "1.0", "1.5", "1e2", "1e-2",
          "9223372036854775807", "-9223372036854775808",
          "9223372036854775808", "1e308", "5e-324", "1e309",
      };
      for (const std::string& wrapper : wrappers) {
        for (const char* lexeme : value_lexemes) {
          std::string input = wrapper;
          const std::size_t at = input.find('%');
          check(at != std::string::npos, "wrapper placeholder");
          input.replace(at, 1, lexeme);
          const auto got = parity(input, "wrapped lexeme");
          if (std::string_view{lexeme} == "1e309") {
            check(!got.has_value(), "wrapped overflow rejected");
          } else {
            check(got.has_value(), "wrapped lexeme accepted");
            if (got) {
              check(reflect::json::parse(*got).has_value(),
                    "wrapped shape parses");
            }
          }
        }
      }

      const std::string long_digits = std::string(400, '9');
      for (const std::string& input :
           {long_digits, "-" + long_digits,
            "0." + std::string(400, '0') + "1",
            "1e" + std::string(400, '0') + "2",
            "1e-" + std::string(400, '0') + "2",
            std::string{"1\0", 2}, std::string{"1.5\0tail", 8}}) {
        check(!shape(input).has_value(),
              "oversized or NUL lexeme rejected");
        check(!shape(padding + input).has_value(),
              "oversized or NUL lexeme padded rejected");
      }
    }};

// @test clean.edge.small_shape_arena_merge_paths
[[maybe_unused]] static const registrar test_clean_edge_small_shape_merge{
    "clean.edge.small_shape_arena_merge_paths", [] {
      const std::string padding(2048, ' ');
      const auto differential = [&](std::string_view input,
                                    std::string_view what) {
        const std::string compact = clean_ok(shape(input), what);
        const std::string padded = clean_ok(
            shape(std::string{padding} + std::string{input}),
            std::string{what} + " padded");
        check_eq(compact, padded);
        return compact;
      };

      struct merge_case {
        std::string_view input;
        std::string_view expected;
      };
      const merge_case cases[] = {
          {R"([1,2.5])",
           R"({"type":"array","items":{"type":"number"}})"},
          {R"([1,2])",
           R"({"type":"array","items":{"type":"integer"}})"},
          {R"([2.5,1])",
           R"({"type":"array","items":{"type":"number"}})"},
          {R"([1,"x"])",
           R"({"type":"array","items":{"type":"mixed"}})"},
          {R"(["x",1])",
           R"({"type":"array","items":{"type":"mixed"}})"},
          {R"([null,true])",
           R"({"type":"array","items":{"type":"mixed"}})"},
          {R"([[1],[2.5,3]])",
           R"({"type":"array","items":{"type":"array","items":{"type":"number"}}})"},
          {R"([{"a":1},{"a":2,"b":3}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"}},"required":["a"]}})"},
          {R"([{"a":1,"b":2},{"b":3,"a":4,"c":"x"}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"c":{"type":"string"}},"required":["a","b"]}})"},
          {R"([{"a":1.0},{"a":2}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"number"}},"required":["a"]}})"},
          {R"([{"a":{"x":1}},{"a":{"x":2.5,"y":true}}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"object","fields":{"x":{"type":"number"},"y":{"type":"boolean"}},"required":["x"]}},"required":["a"]}})"},
          {R"([{"a":[1]},{"a":[]},{"a":[2.5]}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"array","items":{"type":"number"}}},"required":["a"]}})"},
          {R"([{"a":[1]},{"a":[2]},{"a":[]}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"array","items":{"type":"integer"}}},"required":["a"]}})"},
          {R"([{"a":1},{"a":"x"}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})"},
          {R"([{"a":1},{"a":1.5},{"a":"x"}])",
           R"({"type":"array","items":{"type":"object","fields":{"a":{"type":"mixed"}},"required":["a"]}})"},
          {R"({"b":1,"a":2,"c":3})",
           R"({"type":"object","fields":{"a":{"type":"integer"},"b":{"type":"integer"},"c":{"type":"integer"}},"required":["a","b","c"]})"},
          {R"({"a/b":1,"a~b":2,"":3})",
           R"({"type":"object","fields":{"":{"type":"integer"},"a/b":{"type":"integer"},"a~b":{"type":"integer"}},"required":["","a/b","a~b"]})"},
          {R"([{},{}])",
           R"({"type":"array","items":{"type":"object","fields":{},"required":[]}})"},
          {R"([[],{}])",
           R"({"type":"array","items":{"type":"mixed"}})"},
      };
      for (const merge_case& item : cases) {
        const std::string got = differential(item.input, "merge case");
        check_eq(got, std::string{item.expected});
      }

      const auto object_fields = [](std::size_t count) {
        std::string out{"{"};
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "\"f";
          out += std::to_string(i);
          out += "\":";
          out += (i % 2 == 0) ? "1" : "1.5";
        }
        out.push_back('}');
        return out;
      };
      for (std::size_t left_count : {std::size_t{1}, std::size_t{8},
                                     std::size_t{15}, std::size_t{16}}) {
        for (std::size_t right_count : {std::size_t{1}, std::size_t{8},
                                        std::size_t{15},
                                        std::size_t{16}}) {
          std::string input{"["};
          input += object_fields(left_count);
          input.push_back(',');
          input += object_fields(right_count);
          input.push_back(']');
          const std::string got = differential(input, "field merge matrix");
          check(got.find("\"required\":[") != std::string::npos,
                "field merge matrix required present");
          auto parsed = reflect::json::parse(got);
          check(parsed.has_value(), "field merge matrix parses");
        }
      }

      const std::string required_input =
          R"([{"a":1,"b":2,"c":3},{"a":4,"b":5,"d":6},{"a":7,"e":8}])";
      check_eq(differential(required_input, "required intersection"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"a\":{\"type\":\"integer\"},"
                           "\"b\":{\"type\":\"integer\"},"
                           "\"c\":{\"type\":\"integer\"},"
                           "\"d\":{\"type\":\"integer\"},"
                           "\"e\":{\"type\":\"integer\"}},"
                           "\"required\":[\"a\"]}}"});

      const std::string nested_duplicates =
          R"([{"a":1,"a":2.5,"b":{"x":1,"x":"s"}},{"a":3,"b":{"x":4.5}}])";
      check_eq(differential(nested_duplicates, "nested duplicates"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"a\":{\"type\":\"number\"},"
                           "\"b\":{\"type\":\"object\","
                           "\"fields\":{\"x\":{\"type\":\"mixed\"}},"
                           "\"required\":[\"x\"]}},"
                           "\"required\":[\"a\",\"b\"]}}"});

      for (std::size_t items = 1; items <= 20; ++items) {
        std::string input{"["};
        for (std::size_t i = 0; i < items; ++i) {
          if (i != 0) {
            input.push_back(',');
          }
          input += R"({"a":)";
          input += std::to_string(static_cast<int>(i));
          input += R"(,"b":)";
          input += (i % 3 == 0) ? "1.5" : (i % 3 == 1 ? "true" : "null");
          input.push_back('}');
        }
        input.push_back(']');
        const std::string got = differential(input, "array shape length");
        check_eq(got,
                 std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                             "\"fields\":{\"a\":{\"type\":\"integer\"},"
                             "\"b\":{\"type\":\"mixed\"}},"
                             "\"required\":[\"a\",\"b\"]}}"});
      }
    }};


// @test clean.edge.small_shape_direct_error_matrix
[[maybe_unused]] static const registrar test_clean_edge_small_shape_errors_matrix{
    "clean.edge.small_shape_direct_error_matrix", [] {
      std::string padding(2048, ' ');
      struct malformed_case {
        std::string_view input;
        error_code code;
        std::string_view message;
      };
      const malformed_case cases[] = {
          {"{}", error_code::syntax, ""},
          {"{]}", error_code::syntax, ""},
          {R"({"a":})", error_code::syntax, ""},
          {R"({"a" 1})", error_code::syntax, ""},
          {R"({"a":1,})", error_code::syntax, "expected string key"},
          {R"({"a":[1,2,]})", error_code::syntax, "expected value"},
          {R"({"a":[1,,2]})", error_code::syntax, "expected value"},
          {R"({"a":{"b":1,}})", error_code::syntax, "expected string key"},
          {R"({"a":[1,2})", error_code::syntax, ""},
          {R"({"a":{"b":1})", error_code::syntax, ""},
          {R"({"a":1))", error_code::syntax, ""},
          {R"({"a":1} trailing)", error_code::syntax, ""},
          {R"({"a":nul})", error_code::invalid_literal, ""},
          {R"({"a":tru})", error_code::invalid_literal, ""},
          {R"({"a":fals})", error_code::invalid_literal, ""},
          {R"({"a":1e})", error_code::invalid_number, ""},
          {R"({"a":01})", error_code::syntax, ""},
          {R"({"a":"\q"})", error_code::invalid_escape, ""},
          {"{\"a\":\"unterminated}", error_code::unexpected_eof, ""},
          {R"({"a":1} extra)", error_code::syntax, ""},
      };
      for (const malformed_case& item : cases) {
        const auto compact = shape(item.input);
        const auto padded = shape(padding + std::string{item.input});
        if (item.input == "{}") {
          check(compact.has_value(), "empty object shape succeeds");
          check(padded.has_value(), "padded empty object shape succeeds");
          if (compact && padded) {
            check_eq(*compact, *padded);
            check_eq(*compact,
                     std::string{"{\"type\":\"object\",\"fields\":{},"
                                 "\"required\":[]}"});
          }
          continue;
        }
        check(!compact.has_value(),
              "compact malformed shape fails: " + std::string{item.input});
        check(!padded.has_value(),
              "padded malformed shape fails: " + std::string{item.input});
        if (compact && padded) {
          continue;
        }
        if (!compact && !padded) {
          check_eq(compact.error().code, item.code);
          check_eq(padded.error().code, item.code);
          if (!item.message.empty()) {
            check_eq(compact.error().message, item.message);
            check_eq(padded.error().message, item.message);
          }
          check_eq(padded.error().offset,
                   compact.error().offset + padding.size());
          check_eq(compact.error().line, padded.error().line);
          check_eq(padded.error().column,
                   compact.error().column +
                       static_cast<std::uint32_t>(padding.size()));
        }
      }

      const char* const valid_whitespace_forms[] = {
          R"( { "a" : 1 , "b" : [ true , null ] } )",
          "{\n\t\"a\": 1,\r\n\"b\": {\"c\": [1, 2.5]}\n}",
          R"({"outer":{"inner":[{"a":1},{"a":2.5,"b":true}]}})",
          R"([{"a":1}, {"b":2}, {"a":3.5,"c":"x"}])",
          R"({"k0":0,"k1":1,"k2":2,"k3":3,"k4":4,"k5":5,"k6":6,"k7":7})",
          R"({"k0":{"x":[1,2,{"y":null}]},"k1":true,"k2":"s"})",
          R"({"a/b":{"c~d":[{"e":1e2},{"e":1e-2}]}})",
          R"({"unicode":"\u00e9","raw":"é","mix":[false,0,-0,1.0]})",
          R"({"a":[[[[[1]]]]],"b":{"c":{"d":{"e":2}}}})",
          R"({"x":1,"x":2,"y":[{"z":3},{"z":4.5}]})",
      };
      for (const char* text : valid_whitespace_forms) {
        const std::string input{text};
        const std::string compact =
            clean_ok(shape(input), "valid whitespace compact");
        const std::string padded = clean_ok(
            shape(std::string(1024, ' ') + input), "valid whitespace padded");
        const std::string tabbed = clean_ok(
            shape("\t\n" + input + " \r\n"), "valid whitespace edges");
        check_eq(compact, padded);
        check_eq(compact, tabbed);
        check_eq(clean_ok(shape(input), "valid whitespace repeat"), compact);
        auto parsed = reflect::json::parse(compact);
        check(parsed.has_value(), "valid whitespace shape parses");
      }

      for (const std::size_t pad : {std::size_t{1}, std::size_t{7},
                                    std::size_t{31}, std::size_t{63},
                                    std::size_t{64}, std::size_t{65},
                                    std::size_t{127}, std::size_t{128},
                                    std::size_t{129}, std::size_t{1023},
                                    std::size_t{1024}}) {
        const std::string doc =
            R"({"a":[1,2.5],"b":{"c":true,"d":null},"e":"x"})";
        const std::string spaces(pad, ' ');
        const std::string got =
            clean_ok(shape(spaces + doc), "pad boundary shape");
        check_eq(got, clean_ok(shape(doc), "pad boundary base"));
        const std::string wrapped = "{\"p\":" + doc + "}";
        const std::string wrapped_spaces(pad, ' ');
        check_eq(clean_ok(shape(wrapped_spaces + wrapped), "wrap shape"),
                 clean_ok(shape(wrapped), "wrap shape base"));
      }

      const std::string duplicate_root =
          R"({"a":1,"a":2,"a":2.5,"b":{"x":1,"x":2},"b":{"x":3}})";
      check_eq(clean_ok(shape(duplicate_root), "duplicate root"),
               clean_ok(shape(R"({"a":2.5,"b":{"x":3}})"), "duplicate base"));
      check_eq(clean_ok(shape(duplicate_root), "duplicate root repeat"),
               clean_ok(shape(duplicate_root), "duplicate root second"));
      auto duplicate_canon = canonical(duplicate_root);
      check(duplicate_canon.has_value(), "duplicate canonical succeeds");
      if (duplicate_canon) {
        check_eq(clean_ok(shape(*duplicate_canon), "duplicate canonical shape"),
                 clean_ok(shape(duplicate_root), "duplicate raw shape"));
      }
      check_eq((*fingerprint(duplicate_root)).value,
               (*fingerprint(*duplicate_canon)).value);
      check_eq(clean_ok(minify(duplicate_root), "duplicate minify"),
               R"({"a":1,"a":2,"a":2.5,"b":{"x":1,"x":2},"b":{"x":3}})");
      const std::string pretty_dup = clean_ok(
          pretty(duplicate_root,
                 reflect::json::clean::pretty_options{
                     .indent = 0, .sort_keys = true,
                     .trailing_newline = false}),
          "duplicate pretty");
      check_eq(clean_ok(minify(pretty_dup), "pretty duplicate minify"),
               clean_ok(minify(duplicate_root), "raw duplicate minify"));
    }};


}  // namespace
