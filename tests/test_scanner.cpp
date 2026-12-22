#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.json.scanner;
import reflect.simd;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::scanner::build;
using reflect::json::scanner::decode_string;
using reflect::json::scanner::max_depth;
using reflect::json::scanner::scan_only;
using reflect::json::scanner::structural_index;
using reflect::json::scanner::token_kind;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char value : values) {
    out.push_back(static_cast<char>(value));
  }
  return out;
}

structural_index parse_ok(std::string_view input,
                          std::source_location location =
                              std::source_location::current()) {
  auto parsed = build(input);
  if (!parsed) {
    fail("expected scanner success for " + quote(input) + " but got " +
             reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

void expect_error(std::string_view input, std::size_t offset,
                  std::string_view message,
                  std::source_location location =
                      std::source_location::current()) {
  auto parsed = build(input);
  if (parsed) {
    fail("expected scanner failure for " + quote(input), location);
  }
  const error got = parsed.error();
  if (got.offset != offset || got.message != message) {
    fail("for " + quote(input) + " expected error{offset=" +
             std::to_string(offset) + ", message=" + quote(message) +
             "} but got " + reflect::test::describe(got),
         location);
  }
}

void expect_kind(const structural_index& index, std::size_t position,
                 token_kind kind,
                 std::source_location location =
                     std::source_location::current()) {
  check(position < index.size(), "token position in range", location);
  check_eq(static_cast<int>(index.at(position).kind),
           static_cast<int>(kind), location);
}

std::string_view scanned_slice(std::string_view input,
                               const structural_index& index,
                               std::size_t position) {
  const auto& item = index.at(position);
  return input.substr(item.begin, item.end - item.begin);
}


// @test scanner.empty_and_whitespace
[[maybe_unused]] static const registrar test_scanner_empty_and_whitespace{
    "scanner.empty_and_whitespace", [] {
      expect_error("", 0, "unexpected end of input");
      expect_error(" ", 1, "unexpected end of input");
      expect_error(" \t\r\n", 4, "unexpected end of input");
      const structural_index spaced = parse_ok(" \t\r\n  null \r\n\t ");
      check_eq(spaced.size(), std::size_t{1});
      expect_kind(spaced, 0, token_kind::null_value);
      check_eq(spaced.at(0).begin, std::uint32_t{6});
      check_eq(spaced.at(0).end, std::uint32_t{10});
    }};

// @test scanner.scalars
[[maybe_unused]] static const registrar test_scanner_scalars{
    "scanner.scalars", [] {
      const structural_index truth = parse_ok("true");
      check_eq(truth.size(), std::size_t{1});
      expect_kind(truth, 0, token_kind::true_value);
      check_eq(truth.at(0).begin, std::uint32_t{0});
      check_eq(truth.at(0).end, std::uint32_t{4});

      expect_kind(parse_ok("false"), 0, token_kind::false_value);
      expect_kind(parse_ok("null"), 0, token_kind::null_value);
      const structural_index number = parse_ok("-123.5e+2");
      expect_kind(number, 0, token_kind::number);
      check_eq(number.at(0).begin, std::uint32_t{0});
      check_eq(number.at(0).end, std::uint32_t{9});

      const structural_index plain = parse_ok("\"hello\"");
      check_eq(plain.size(), std::size_t{1});
      expect_kind(plain, 0, token_kind::string);
      check_eq(plain.at(0).begin, std::uint32_t{0});
      check_eq(plain.at(0).end, std::uint32_t{7});

      const structural_index escaped = parse_ok("\"he\\\"llo\"");
      expect_kind(escaped, 0, token_kind::string_escaped);
      check_eq(escaped.at(0).begin, std::uint32_t{0});
      check_eq(escaped.at(0).end, std::uint32_t{9});

      const structural_index empty_string = parse_ok("\"\"");
      expect_kind(empty_string, 0, token_kind::string);
      check_eq(empty_string.at(0).begin, std::uint32_t{0});
      check_eq(empty_string.at(0).end, std::uint32_t{2});
    }};

// @test scanner.containers
[[maybe_unused]] static const registrar test_scanner_containers{
    "scanner.containers", [] {
      const std::string input = R"({"a":[1,true,null],"b":{"c":"x"}})";
      const structural_index index = parse_ok(input);
      check_eq(index.size(), std::size_t{10});

      const auto& root = index.at(0);
      expect_kind(index, 0, token_kind::object);
      check_eq(root.begin, std::uint32_t{0});
      check_eq(root.end, static_cast<std::uint32_t>(input.size()));
      check_eq(root.subtree_end, std::uint32_t{10});
      check_eq(root.count, std::uint32_t{2});

      expect_kind(index, 1, token_kind::string);
      check_eq(index.at(1).begin, std::uint32_t{1});
      check_eq(index.at(1).end, std::uint32_t{4});

      const auto& items = index.at(2);
      expect_kind(index, 2, token_kind::array);
      check_eq(items.begin, std::uint32_t{5});
      check_eq(items.end, std::uint32_t{18});
      check_eq(items.subtree_end, std::uint32_t{6});
      check_eq(items.count, std::uint32_t{3});

      expect_kind(index, 3, token_kind::number);
      check_eq(index.at(3).begin, std::uint32_t{6});
      check_eq(index.at(3).end, std::uint32_t{7});
      expect_kind(index, 4, token_kind::true_value);
      check_eq(index.at(4).begin, std::uint32_t{8});
      check_eq(index.at(4).end, std::uint32_t{12});
      expect_kind(index, 5, token_kind::null_value);
      check_eq(index.at(5).begin, std::uint32_t{13});
      check_eq(index.at(5).end, std::uint32_t{17});

      expect_kind(index, 6, token_kind::string);
      check_eq(index.at(6).begin, std::uint32_t{19});
      check_eq(index.at(6).end, std::uint32_t{22});

      const auto& nested = index.at(7);
      expect_kind(index, 7, token_kind::object);
      check_eq(nested.begin, std::uint32_t{23});
      check_eq(nested.end, std::uint32_t{32});
      check_eq(nested.subtree_end, std::uint32_t{10});
      check_eq(nested.count, std::uint32_t{1});

      expect_kind(index, 8, token_kind::string);
      expect_kind(index, 9, token_kind::string);
      check_eq(index.at(8).begin, std::uint32_t{24});
      check_eq(index.at(8).end, std::uint32_t{27});
      check_eq(index.at(9).begin, std::uint32_t{28});
      check_eq(index.at(9).end, std::uint32_t{31});
    }};

// @test scanner.empty_containers
[[maybe_unused]] static const registrar test_scanner_empty_containers{
    "scanner.empty_containers", [] {
      const structural_index empty_array = parse_ok("[ ]");
      check_eq(empty_array.size(), std::size_t{1});
      expect_kind(empty_array, 0, token_kind::array);
      check_eq(empty_array.at(0).begin, std::uint32_t{0});
      check_eq(empty_array.at(0).end, std::uint32_t{3});
      check_eq(empty_array.at(0).subtree_end, std::uint32_t{1});
      check_eq(empty_array.at(0).count, std::uint32_t{0});

      const structural_index empty_object = parse_ok("{\n\t}");
      check_eq(empty_object.size(), std::size_t{1});
      expect_kind(empty_object, 0, token_kind::object);
      check_eq(empty_object.at(0).begin, std::uint32_t{0});
      check_eq(empty_object.at(0).end, std::uint32_t{4});
      check_eq(empty_object.at(0).subtree_end, std::uint32_t{1});
      check_eq(empty_object.at(0).count, std::uint32_t{0});

      const structural_index nested = parse_ok("[[],{}]");
      check_eq(nested.size(), std::size_t{3});
      check_eq(nested.at(0).count, std::uint32_t{2});
      check_eq(nested.at(1).count, std::uint32_t{0});
      check_eq(nested.at(2).count, std::uint32_t{0});
      check_eq(nested.at(0).subtree_end, std::uint32_t{3});
    }};

// @test scanner.whitespace_between_tokens
[[maybe_unused]] static const registrar test_scanner_whitespace_between_tokens{
    "scanner.whitespace_between_tokens", [] {
      const std::string_view spaced_input =
          " \t{ \r\n \"a\" \t : \n [ \r 1 , \t 2 ] \n } \t";
      const structural_index spaced = parse_ok(spaced_input);
      check_eq(spaced.size(), std::size_t{5});
      expect_kind(spaced, 0, token_kind::object);
      expect_kind(spaced, 1, token_kind::string);
      expect_kind(spaced, 2, token_kind::array);
      expect_kind(spaced, 3, token_kind::number);
      expect_kind(spaced, 4, token_kind::number);
      check_eq(spaced.at(0).count, std::uint32_t{1});
      check_eq(spaced.at(2).count, std::uint32_t{2});
      check_eq(scanned_slice(spaced_input, spaced, 1),
               std::string_view{"\"a\""});
    }};

// @test scanner.raw_spans
[[maybe_unused]] static const registrar test_scanner_raw_spans{
    "scanner.raw_spans", [] {
      const std::string input = " { \"key\" : [ -1.5e2 , \"v\" ] } ";
      const structural_index index = parse_ok(input);
      check_eq(index.size(), std::size_t{5});
      check_eq(scanned_slice(input, index, 0), "{ \"key\" : [ -1.5e2 , \"v\" ] }");
      check_eq(scanned_slice(input, index, 1), "\"key\"");
      check_eq(scanned_slice(input, index, 2), "[ -1.5e2 , \"v\" ]");
      check_eq(scanned_slice(input, index, 3), "-1.5e2");
      check_eq(scanned_slice(input, index, 4), "\"v\"");
    }};

// @test scanner.block_boundary_quotes
[[maybe_unused]] static const registrar test_scanner_block_boundary_quotes{
    "scanner.block_boundary_quotes", [] {
      // Closing quote lands exactly on byte 64 (first byte of block 2).
      {
        std::string input;
        input.push_back('"');
        input.append(63, 'a');
        input.push_back('"');
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::string);
        check_eq(index.at(0).begin, std::uint32_t{0});
        check_eq(index.at(0).end, std::uint32_t{65});
      }
      // Escaped quote straddles the boundary: backslash at 63, quote at 64.
      {
        std::string input;
        input.push_back('"');
        input.append(62, 'a');
        input.push_back('\\');
        input.push_back('"');
        input.push_back('"');
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::string_escaped);
        check_eq(index.at(0).begin, std::uint32_t{0});
        check_eq(index.at(0).end, std::uint32_t{66});
        std::string decoded;
        error failure;
        check(decode_string(std::string_view{input}.substr(1, 64), 1, decoded,
                            failure),
              "decode escaped quote at boundary");
        check_eq(decoded, std::string(62, 'a') + "\"");
      }
      // Two trailing backslashes at 62..63 then closing quote at 64.
      {
        std::string input;
        input.push_back('"');
        input.append(61, 'a');
        input.push_back('\\');
        input.push_back('\\');
        input.push_back('"');
        const structural_index index = parse_ok(input);
        expect_kind(index, 0, token_kind::string_escaped);
        std::string decoded;
        error failure;
        check(decode_string(std::string_view{input}.substr(1, 63), 1, decoded,
                            failure),
              "decode escaped backslash at boundary");
        check_eq(decoded, std::string(61, 'a') + "\\");
      }
      // Three trailing backslashes (odd) then escaped quote at 64.
      {
        std::string input;
        input.push_back('"');
        input.append(60, 'a');
        input.push_back('\\');
        input.push_back('\\');
        input.push_back('\\');
        input.push_back('"');
        input.push_back('"');
        const structural_index index = parse_ok(input);
        expect_kind(index, 0, token_kind::string_escaped);
        std::string decoded;
        error failure;
        check(decode_string(std::string_view{input}.substr(1, 64), 1, decoded,
                            failure),
              "decode three backslashes and escaped quote");
        check_eq(decoded, std::string(60, 'a') + "\\\"");
      }
      // Odd backslash run crosses the boundary: backslash at 63, backslash at
      // 64, quote at 65 becomes unescaped.
      {
        std::string input;
        input.push_back('"');
        input.append(62, 'a');
        input.push_back('\\');
        input.push_back('\\');
        input.push_back('"');
        const structural_index index = parse_ok(input);
        expect_kind(index, 0, token_kind::string_escaped);
        std::string decoded;
        error failure;
        check(decode_string(std::string_view{input}.substr(1, 64), 1, decoded,
                            failure),
              "decode cross-block backslash pair");
        check_eq(decoded, std::string(62, 'a') + "\\");
      }
    }};

// @test scanner.block_boundary_tails
[[maybe_unused]] static const registrar test_scanner_block_boundary_tails{
    "scanner.block_boundary_tails", [] {
      for (std::size_t length = 0; length <= 70; ++length) {
        std::string text(length, 'x');
        const std::string input = "[\"" + text + "\"]";
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{2});
        expect_kind(index, 0, token_kind::array);
        expect_kind(index, 1, token_kind::string);
        check_eq(index.at(1).begin, std::uint32_t{1});
        check_eq(index.at(1).end,
                 static_cast<std::uint32_t>(input.size() - 1));
      }
      // Scalar token spanning the 64-byte boundary.
      {
        std::string input(60, ' ');
        input += "1234567890";
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::number);
        check_eq(index.at(0).begin, std::uint32_t{60});
        check_eq(index.at(0).end, std::uint32_t{70});
      }
      // Whitespace-only block followed by a token in the next block.
      {
        std::string input(128, ' ');
        input += "\"tail\"";
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::string);
        check_eq(index.at(0).begin, std::uint32_t{128});
        check_eq(index.at(0).end, std::uint32_t{134});
      }
      // Literal spanning blocks.
      {
        std::string input(62, ' ');
        input += "false";
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::false_value);
        check_eq(index.at(0).begin, std::uint32_t{62});
        check_eq(index.at(0).end, std::uint32_t{67});
      }
    }};

// @test scanner.decode_escapes
[[maybe_unused]] static const registrar test_scanner_decode_escapes{
    "scanner.decode_escapes", [] {
      auto decode = [](std::string_view body, std::uint32_t offset = 1) {
        std::string out;
        error failure;
        const bool ok = decode_string(body, offset, out, failure);
        if (!ok) {
          fail("decode failed: " + reflect::test::describe(failure));
        }
        return out;
      };
      check_eq(decode(R"(\"\\\/\b\f\n\r\t)"),
               std::string{"\"\\/\b\f\n\r\t"});
      check_eq(decode("plain"), std::string{"plain"});
      check_eq(decode(R"(\u0041)"), std::string{"A"});
      check_eq(decode(R"(\u00e9)"), bytes({0xC3, 0xA9}));
      check_eq(decode(R"(\u20AC)"), bytes({0xE2, 0x82, 0xAC}));
      check_eq(decode(R"(\uD83D\uDE00)"),
               bytes({0xF0, 0x9F, 0x98, 0x80}));
      check_eq(decode(R"(\uD800\uDC00)"),
               bytes({0xF0, 0x90, 0x80, 0x80}));
      const std::string nul = decode(R"(\u0000)");
      check_eq(nul.size(), std::size_t{1});
      check_eq(static_cast<unsigned char>(nul[0]), static_cast<unsigned char>(0));

      std::string appended = "prefix:";
      error failure;
      check(decode_string(R"(a\nb)", 10, appended, failure),
            "decode appends to existing string");
      check_eq(appended, std::string{"prefix:a\nb"});

      error validation;
      check(reflect::json::scanner::validate_string(R"(ok\u0041)", 1,
                                                    validation),
            "validate_string accepts valid escape");
    }};

// @test scanner.invalid_escapes
[[maybe_unused]] static const registrar test_scanner_invalid_escapes{
    "scanner.invalid_escapes", [] {
      expect_error(R"("\x")", 1, "invalid escape sequence");
      expect_error(R"("\q")", 1, "invalid escape sequence");
      expect_error(R"("\u12")", 3, "incomplete \\u escape");
      expect_error(R"("\u12G4")", 5, "invalid hex digit in \\u escape");
      expect_error(R"("\uDC00")", 1,
                   "unexpected low surrogate in \\u escape");
      expect_error(R"("\uD800")", 1,
                   "missing low surrogate in \\u escape");
      expect_error(R"("\uD800\u0041")", 1,
                   "invalid low surrogate in \\u escape");
      expect_error(R"("\uD800xx")", 1,
                   "missing low surrogate in \\u escape");
      expect_error("\"abc\\", 0, "unterminated string");
      expect_error("\"abc", 0, "unterminated string");
    }};

// @test scanner.utf8_validation
[[maybe_unused]] static const registrar test_scanner_utf8_validation{
    "scanner.utf8_validation", [] {
      const std::string valid2 = bytes({'"', 0xC3, 0xA9, '"'});
      expect_kind(parse_ok(valid2), 0, token_kind::string);
      const std::string valid3 = bytes({'"', 0xE2, 0x82, 0xAC, '"'});
      expect_kind(parse_ok(valid3), 0, token_kind::string);
      const std::string valid4 =
          bytes({'"', 0xF0, 0x9F, 0x98, 0x80, '"'});
      expect_kind(parse_ok(valid4), 0, token_kind::string);
      const std::string mixed =
          bytes({'"', 'a', 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 'b', '"'});
      const structural_index mixed_index = parse_ok(mixed);
      expect_kind(mixed_index, 0, token_kind::string);
      check_eq(mixed_index.at(0).end, static_cast<std::uint32_t>(mixed.size()));

      expect_error(bytes({'"', 0xC0, 0xAF, '"'}), 1, "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xE0, 0x80, 0xAF, '"'}), 1,
                   "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xED, 0xA0, 0x80, '"'}), 1,
                   "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xF4, 0x90, 0x80, 0x80, '"'}), 1,
                   "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xC3, '"'}), 1, "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xC3, 0x28, '"'}), 1, "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0x80, '"'}), 1, "invalid UTF-8 sequence");
      expect_error(bytes({'"', 0xFF, '"'}), 1, "invalid UTF-8 sequence");
      expect_error(bytes({'1', 0xC3, 0xA9}), 1,
                   "unexpected non-ASCII byte outside string");
      expect_error(bytes({0xE2, 0x82, 0xAC}), 0,
                   "unexpected non-ASCII byte outside string");
      expect_error(bytes({'"', 'a', 0xE2, 0x82, '"'}), 2,
                   "invalid UTF-8 sequence");
    }};

// @test scanner.control_characters
[[maybe_unused]] static const registrar test_scanner_control_characters{
    "scanner.control_characters", [] {
      expect_error(bytes({'"', 'a', '\n', 'b', '"'}), 2,
                   "invalid control character in string");
      expect_error(bytes({'"', 'a', '\t', 'b', '"'}), 2,
                   "invalid control character in string");
      expect_error(bytes({'"', 'a', 0x00, 'b', '"'}), 2,
                   "invalid control character in string");
      expect_error(bytes({'"', 'a', 0x1F, 'b', '"'}), 2,
                   "invalid control character in string");
      expect_error(bytes({'1', 0x01}), 1, "invalid control character");
      expect_error(bytes({0x00}), 0, "invalid control character");
      expect_error(bytes({'"', '\\', '\n', '"'}), 2,
                   "invalid control character in string");
      const structural_index allowed =
          parse_ok(bytes({' ', '\t', '\r', '\n', '1', ' ', '\n'}));
      check_eq(allowed.size(), std::size_t{1});
      expect_kind(allowed, 0, token_kind::number);
    }};

// @test scanner.numbers
[[maybe_unused]] static const registrar test_scanner_numbers{
    "scanner.numbers", [] {
      const char* valid[] = {
          "0",
          "-0",
          "1",
          "-1",
          "10",
          "1234567890",
          "0.0",
          "-0.0",
          "0.5",
          "1.25",
          "-1.25",
          "1e0",
          "1E0",
          "1e+10",
          "1e-10",
          "1E+10",
          "1.25e+3",
          "1.25E-3",
          "-123.456e-78",
          "18446744073709551615",
          "999999999999999999999999999999999999999999",
      };
      for (const char* text : valid) {
        const structural_index index = parse_ok(text);
        check_eq(index.size(), std::size_t{1});
        expect_kind(index, 0, token_kind::number);
        check_eq(index.at(0).begin, std::uint32_t{0});
        check_eq(index.at(0).end, static_cast<std::uint32_t>(
                                      std::string_view{text}.size()));
      }

      expect_error("01", 1, "invalid number: leading zero");
      expect_error("-01", 2, "invalid number: leading zero");
      expect_error("00", 1, "invalid number: leading zero");
      expect_error(".5", 0, "invalid number");
      expect_error("-", 1, "invalid number");
      expect_error("--1", 1, "invalid number");
      expect_error("1.", 2, "invalid number: expected fraction digit");
      expect_error("1.e2", 2, "invalid number: expected fraction digit");
      expect_error("1e", 2, "invalid number: expected exponent digit");
      expect_error("1e+", 3, "invalid number: expected exponent digit");
      expect_error("1e-", 3, "invalid number: expected exponent digit");
      expect_error("1e1e1", 3, "invalid number");
      expect_error("1.2.3", 3, "invalid number");
      expect_error("1x", 1, "invalid number");
      expect_error("0x10", 1, "invalid number");
      expect_error("1e1.5", 3, "invalid number");
      expect_error("+1", 0, "invalid number");
      expect_error("NaN", 0, "invalid literal");
      expect_error("Infinity", 0, "invalid literal");
    }};

// @test scanner.literals
[[maybe_unused]] static const registrar test_scanner_literals{
    "scanner.literals", [] {
      expect_kind(parse_ok("true"), 0, token_kind::true_value);
      expect_kind(parse_ok("false"), 0, token_kind::false_value);
      expect_kind(parse_ok("null"), 0, token_kind::null_value);
      expect_error("True", 0, "invalid literal");
      expect_error("FALSE", 0, "invalid literal");
      expect_error("tru", 0, "invalid literal");
      expect_error("truee", 0, "invalid literal");
      expect_error("nul", 0, "invalid literal");
      expect_error("nil", 0, "invalid literal");
      expect_error("falsee", 0, "invalid literal");
      expect_error("true false", 5, "trailing data after JSON value");
      expect_error("null null", 5, "trailing data after JSON value");
      expect_error("truefalse", 0, "invalid literal");
    }};

// @test scanner.syntax_errors
[[maybe_unused]] static const registrar test_scanner_syntax_errors{
    "scanner.syntax_errors", [] {
      expect_error("]", 0, "unexpected token");
      expect_error("}", 0, "unexpected token");
      expect_error(",", 0, "unexpected token");
      expect_error(":", 0, "unexpected token");
      expect_error("[1,]", 3, "trailing comma in array");
      expect_error("[,]", 1, "unexpected token");
      expect_error("[1,,2]", 3, "unexpected token");
      expect_error("[1 2]", 3, "expected ',' or ']' in array");
      expect_error("[1}", 2, "expected ',' or ']' in array");
      expect_error("[1", 2, "unexpected end of input in array");
      expect_error("[", 1, "unexpected end of input in array");
      expect_error("{\"a\":1,}", 7, "trailing comma in object");
      expect_error("{\"a\" 1}", 5, "expected ':' after object key");
      expect_error("{\"a\":1 \"b\":2}", 7, "expected ',' or '}' in object");
      expect_error("{\"a\":1]", 6, "expected ',' or '}' in object");
      expect_error("{\"a\":1", 6, "unexpected end of input in object");
      expect_error("{\"a\":", 5, "unexpected end of input in object");
      expect_error("{", 1, "unexpected end of input in object");
      expect_error("{\"a\"}", 4, "expected ':' after object key");
      expect_error("{\"a\":}", 5, "unexpected token");
      expect_error("{1:2}", 1, "expected object key string");
      expect_error("{,\"a\":1}", 1, "expected object key string");
      expect_error("[,]", 1, "unexpected token");
      expect_error("[1,,2]", 3, "unexpected token");
      expect_error("\"a\" \"b\"", 4, "trailing data after JSON value");
      expect_error("1 2", 2, "trailing data after JSON value");
      expect_error("[1] x", 4, "trailing data after JSON value");
      expect_error("{} {}", 3, "trailing data after JSON value");
      expect_error("\"a\"x", 3, "trailing data after JSON value");
      expect_error("123\"x\"", 3, "trailing data after JSON value");
      expect_error("[1] [2]", 4, "trailing data after JSON value");
    }};

// @test scanner.valid_complex
[[maybe_unused]] static const registrar test_scanner_valid_complex{
    "scanner.valid_complex", [] {
      const std::string input = R"json({
        "name": "reflect",
        "version": 26,
        "tags": ["json", "simd", "on-demand"],
        "meta": {
          "active": true,
          "score": -12.5e2,
          "extra": null,
          "nested": [[1, 2], [3, [4, 5]], []]
        }
      })json";
      const structural_index index = parse_ok(input);
      check(index.size() > 20, "complex document has many tokens");
      check_eq(index.at(0).kind == token_kind::object, true);
      check_eq(index.at(0).count, std::uint32_t{4});
      check_eq(index.at(0).begin, static_cast<std::uint32_t>(input.find('{')));
      check_eq(index.at(0).end,
               static_cast<std::uint32_t>(input.find_last_of('}') + 1));
    }};

// @test scanner.depth_limit
[[maybe_unused]] static const registrar test_scanner_depth_limit{
    "scanner.depth_limit", [] {
      std::string allowed(max_depth, '[');
      allowed.append(max_depth, ']');
      const structural_index deep = parse_ok(allowed);
      check_eq(deep.size(), max_depth);
      expect_kind(deep, 0, token_kind::array);
      expect_kind(deep, max_depth - 1, token_kind::array);
      check_eq(deep.at(max_depth - 1).count, std::uint32_t{0});
      check_eq(deep.at(max_depth - 1).subtree_end,
               static_cast<std::uint32_t>(max_depth));

      std::string too_deep(max_depth + 1, '[');
      too_deep.append(max_depth + 1, ']');
      expect_error(too_deep, max_depth, "maximum nesting depth exceeded");

      std::string objects;
      for (std::size_t i = 0; i < max_depth; ++i) {
        objects += "{\"a\":";
      }
      objects += "1";
      objects.append(max_depth, '}');
      const structural_index object_index = parse_ok(objects);
      check_eq(object_index.at(0).count, std::uint32_t{1});

      std::string too_many_objects;
      for (std::size_t i = 0; i <= max_depth; ++i) {
        too_many_objects += "{\"a\":";
      }
      too_many_objects += "1";
      too_many_objects.append(max_depth + 1, '}');
      expect_error(too_many_objects, max_depth * 5,
                   "maximum nesting depth exceeded");
    }};

// @test scanner.large_payload
[[maybe_unused]] static const registrar test_scanner_large_payload{
    "scanner.large_payload", [] {
      std::string input = "[";
      for (int i = 0; i < 200; ++i) {
        if (i != 0) {
          input += ',';
        }
        input += "{\"id\":";
        input += std::to_string(i);
        input += ",\"text\":\"item-";
        input += std::to_string(i);
        input += "\"}";
      }
      input += "]";
      check(input.size() > 4096, "payload spans many SIMD blocks");
      const structural_index index = parse_ok(input);
      check_eq(index.at(0).kind, token_kind::array);
      check_eq(index.at(0).count, std::uint32_t{200});
      check_eq(index.at(0).subtree_end,
               static_cast<std::uint32_t>(index.size()));
      check_eq(index.at(0).begin, std::uint32_t{0});
      check_eq(index.at(0).end, static_cast<std::uint32_t>(input.size()));

      std::size_t position = 1;
      for (int i = 0; i < 200; ++i) {
        expect_kind(index, position, token_kind::object);
        check_eq(index.at(position).count, std::uint32_t{2});
        expect_kind(index, position + 1, token_kind::string);
        expect_kind(index, position + 2, token_kind::number);
        expect_kind(index, position + 3, token_kind::string);
        expect_kind(index, position + 4, token_kind::string);
        position = index.at(position).subtree_end;
      }
      check_eq(position, index.size());
    }};

// @test scanner.api_and_moves
[[maybe_unused]] static const registrar test_scanner_api_and_moves{
    "scanner.api_and_moves", [] {
      auto first = scan_only("[1,2,3]");
      check(first.has_value(), "scan_only succeeds");
      structural_index moved = std::move(*first);
      check_eq(moved.size(), std::size_t{4});
      check_eq(moved.tokens().size(), std::size_t{4});
      check(!moved.empty(), "moved index not empty");
      check_eq(moved.at(0).count, std::uint32_t{3});

      structural_index assigned;
      assigned = std::move(moved);
      check_eq(assigned.size(), std::size_t{4});
      check_eq(assigned.at(0).kind, token_kind::array);

      auto bad = build("[1,");
      check(!bad.has_value(), "malformed input fails");
      check_eq(bad.error().offset, std::size_t{3});
      check_eq(bad.error().message,
               std::string{"unexpected end of input in array"});
    }};

// @test scanner.isa_consistency
[[maybe_unused]] static const registrar test_scanner_isa_consistency{
    "scanner.isa_consistency", [] {
      const std::string input =
          "{\"a\":[1,true,null,\"x\\\\y\\\"z\"],\"b\":-12.5e2,"
          "\"c\":\"01234567890123456789012345678901234567890123456789"
          "012345678901234567890123456789\"}";
      auto baseline = build(input);
      check(baseline.has_value(), "baseline parse succeeds");

      const bool overridden = reflect::simd::set_isa_override(
          reflect::simd::isa::swar);
      if (overridden) {
        auto swar = build(input);
        check(swar.has_value(), "swar override parse succeeds");
        check_eq(swar->size(), baseline->size());
        for (std::size_t i = 0; i < baseline->size(); ++i) {
          check_eq(static_cast<int>(swar->at(i).kind),
                   static_cast<int>(baseline->at(i).kind));
          check_eq(swar->at(i).begin, baseline->at(i).begin);
          check_eq(swar->at(i).end, baseline->at(i).end);
          check_eq(swar->at(i).subtree_end, baseline->at(i).subtree_end);
          check_eq(swar->at(i).count, baseline->at(i).count);
        }
        reflect::simd::clear_isa_override();
      }
    }};


struct legacy_outcome {
  bool ok = false;
  std::vector<reflect::json::scanner::token> tokens;
  error failure;
};

legacy_outcome build_legacy(std::string_view input,
                            const parse_options& options) {
  legacy_outcome result;
  parse_options effective = options;
  effective.max_depth = reflect::engine::format::effective_max_depth(options);
  const auto finalize = [&]() {
    result.failure.code =
        reflect::json::scanner::detail::classify_message(result.failure.message);
    reflect::engine::locate_error(input, result.failure);
    return std::move(result);
  };
  std::vector<reflect::json::scanner::detail::raw_token> raw;
  if (!reflect::json::scanner::detail::tokenize(input, raw, result.failure)) {
    return finalize();
  }
  result.tokens.reserve(raw.size() / 2 + 32);
  reflect::json::scanner::detail::tape_builder builder{
      input, raw, result.tokens, result.failure, effective};
  std::size_t index = 0;
  if (!builder.parse_value(index, 1)) {
    return finalize();
  }
  if (index != raw.size()) {
    result.failure.offset = raw[index].begin;
    result.failure.message = "trailing data after JSON value";
    return finalize();
  }
  result.ok = true;
  return result;
}

void expect_same_as_legacy(std::string_view input, const parse_options& options,
                           std::source_location location =
                               std::source_location::current()) {
  auto fast = build(input, options);
  legacy_outcome legacy = build_legacy(input, options);
  check(fast.has_value() == legacy.ok,
        "fast/legacy success mismatch for " + quote(input), location);
  if (!fast) {
    const error& got = fast.error();
    check_eq(got.offset, legacy.failure.offset, location);
    check_eq(got.message, legacy.failure.message, location);
    check_eq(static_cast<int>(got.code),
             static_cast<int>(legacy.failure.code), location);
    check_eq(got.line, legacy.failure.line, location);
    check_eq(got.column, legacy.failure.column, location);
    return;
  }
  check_eq(fast->size(), legacy.tokens.size(), location);
  if (fast->size() != legacy.tokens.size()) {
    return;
  }
  for (std::size_t i = 0; i < fast->size(); ++i) {
    const auto& a = fast->at(i);
    const auto& b = legacy.tokens[i];
    check_eq(a.begin, b.begin, location);
    check_eq(a.end, b.end, location);
    check_eq(a.subtree_end, b.subtree_end, location);
    check_eq(a.count, b.count, location);
    check_eq(static_cast<int>(a.kind), static_cast<int>(b.kind), location);
  }
}

std::size_t verify_subtree(std::string_view input,
                           const structural_index& index, std::size_t position,
                           std::source_location location) {
  const auto& item = index.at(position);
  check(item.begin <= item.end, "token begin <= end", location);
  check(item.end <= input.size(), "token end within input", location);
  if (item.is_container()) {
    check(item.subtree_end > position && item.subtree_end <= index.size(),
          "container subtree span", location);
    const char open = item.kind == token_kind::object ? '{' : '[';
    const char close = item.kind == token_kind::object ? '}' : ']';
    check(item.end >= item.begin + 2, "container has two delimiters", location);
    check(input[item.begin] == open && input[item.end - 1] == close,
          "container delimiters match", location);
    std::size_t child = position + 1;
    std::uint32_t counted = 0;
    while (child < item.subtree_end) {
      const auto& first = index.at(child);
      check(first.begin >= item.begin && first.end <= item.end,
            "child inside parent", location);
      if (item.kind == token_kind::object) {
        check(first.is_string(), "object member starts with string key",
              location);
        child = verify_subtree(input, index, child, location);
        check(child < item.subtree_end, "object key has value", location);
      }
      child = verify_subtree(input, index, child, location);
      ++counted;
    }
    check_eq(child, static_cast<std::size_t>(item.subtree_end), location);
    check_eq(counted, item.count, location);
    return static_cast<std::size_t>(item.subtree_end);
  }
  check_eq(item.subtree_end, std::uint32_t{0}, location);
  check_eq(item.count, std::uint32_t{0}, location);
  if (item.is_string()) {
    check(item.end >= item.begin + 2 && input[item.begin] == '"' &&
              input[item.end - 1] == '"',
          "string token spans quotes", location);
  }
  return position + 1;
}

void verify_tape(std::string_view input, const structural_index& index,
                 std::source_location location =
                     std::source_location::current()) {
  check(!index.empty(), "tape has root", location);
  if (index.empty()) {
    return;
  }
  if (index.at(0).is_container()) {
    check_eq(index.at(0).subtree_end,
             static_cast<std::uint32_t>(index.size()), location);
  }
  check_eq(verify_subtree(input, index, 0, location), index.size(), location);
}

std::vector<std::string> differential_corpus() {
  std::vector<std::string> corpus = {
      "true", "false", "null", "0", "-0", "1", "123.45e-6", "1E+10",
      "\"\"", "\"plain\"", "\"esc\\n\\t\\\\\\\"\\/\"",
      "\"\\u00e9\\u20AC\\uD83D\\uDE00\"", "\"caf\xC3\xA9\"",
      "{\"a\":[1,2,{\"b\":null}],\"c\":\"x\"}", " [ ] \n\t", "{}", "[]",
      "[[[[1]]]]", "", " ", "\\", "1\\2", "[\\]", "true\\",
      "\"unterminated", "\"\\x\"", "\"\\u12\"", "\"\\uD800\"",
      "\"\\uDC00\"", "\"\\uD800\\u0041\"", "\"a\nb\"", "01", "-01", "1.",
      "1e", "1e+", "--1", "+1", ".5", "NaN", "tru", "truex", "[1,]", "[,]",
      "[1 2]", "[1}", "[1", "{", "{\"a\" 1}", "{\"a\":1,}", "{\"a\":1]",
      "{1:2}", "{\"a\":1} x", "1 2", "\"a\"x",
      "{\"k\":\"v\",\"k2\":[true,false,null,-1.5e+3]}",
      " {\n \"a\" : 1 ,\n \"b\" : [ ] \n } "};
  corpus.push_back(bytes({'1', 0x01}));
  corpus.push_back(bytes({0xE2, 0x82, 0xAC}));
  corpus.push_back(bytes({'"', 0xC0, 0xAF, '"'}));
  corpus.push_back(bytes({'"', 0xFF, '"'}));
  for (std::size_t len = 0; len <= 130; ++len) {
    std::string plain = "\"";
    plain.append(len, 'a');
    plain.push_back('"');
    corpus.push_back(plain);
    std::string escaped = "\"";
    escaped.append(len, 'a');
    escaped += "\\n";
    escaped.append(len % 7, 'b');
    escaped.push_back('"');
    corpus.push_back(escaped);
    std::string utf8 = "\"";
    utf8.append(len, 'x');
    utf8 += "\xC3\xA9";
    utf8.push_back('"');
    corpus.push_back(utf8);
  }
  for (std::size_t pad = 0; pad <= 12; ++pad) {
    std::string escaped_quote = "[\"";
    escaped_quote.append(58 + pad, 'a');
    escaped_quote += "\\\"tail\"]";
    corpus.push_back(escaped_quote);
    std::string escaped_backslash = "[\"";
    escaped_backslash.append(58 + pad, 'a');
    escaped_backslash += "\\\\\\\\\"]";
    corpus.push_back(escaped_backslash);
    std::string unicode_span = "\"";
    unicode_span.append(58 + pad, 'z');
    unicode_span += "\xE2\x82\xAC\"";
    corpus.push_back(unicode_span);
  }
  std::string scalar_span(60, ' ');
  scalar_span += "12345";
  corpus.push_back(scalar_span);
  std::string literal_span(62, ' ');
  literal_span += "false";
  corpus.push_back(literal_span);
  return corpus;
}

// @test scanner.perf_differential_legacy
[[maybe_unused]] static const registrar test_scanner_perf_differential_legacy{
    "scanner.perf_differential_legacy", [] {
      const std::vector<std::string> corpus = differential_corpus();
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      const parse_options variants[] = {parse_options{}, lenient, shallow};
      for (const std::string& input : corpus) {
        for (const parse_options& options : variants) {
          expect_same_as_legacy(input, options);
        }
      }
    }};

// @test scanner.perf_token_invariants
[[maybe_unused]] static const registrar test_scanner_perf_token_invariants{
    "scanner.perf_token_invariants", [] {
      std::vector<std::string> inputs = {
          "[]", "{}", " \n\t [ 1 , true , null , \"x\" ] \t",
          R"({"a":[1,2,{"b":"c"}],"d":{},"e":[]})",
          R"("he\\\\llo \"world\" \u00e9")",
          "{\"n\":-12.5e+2,\"s\":\"plain\",\"t\":true}"};
      std::string records = "[";
      for (int i = 0; i < 400; ++i) {
        if (i != 0) {
          records.push_back(',');
        }
        records += "{\"id\":";
        records += std::to_string(i);
        records += ",\"name\":\"user";
        records += std::to_string(i);
        records += "\",\"active\":";
        records += (i % 2 == 0) ? "true" : "false";
        records += ",\"score\":0.25}";
      }
      records += "]";
      inputs.push_back(records);
      for (const std::string& input : inputs) {
        const structural_index index = parse_ok(input);
        verify_tape(input, index);
      }
    }};

// @test scanner.perf_block_boundaries
[[maybe_unused]] static const registrar test_scanner_perf_block_boundaries{
    "scanner.perf_block_boundaries", [] {
      for (std::size_t len = 0; len <= 140; ++len) {
        std::string text;
        text.push_back('"');
        text.append(len, 'a');
        text.push_back('"');
        const structural_index index = parse_ok(text);
        check_eq(index.size(), std::size_t{1});
        check_eq(index.at(0).kind, token_kind::string);
        check_eq(index.at(0).end, static_cast<std::uint32_t>(text.size()));
      }
      for (std::size_t pad = 0; pad <= 12; ++pad) {
        std::string with_utf8{"\""};
        with_utf8.append(58 + pad, 'x');
        with_utf8 += "\xE2\x82\xAC\"";
        const structural_index index = parse_ok(with_utf8);
        check_eq(index.at(0).kind, token_kind::string);
        check_eq(index.at(0).end,
                 static_cast<std::uint32_t>(with_utf8.size()));
        std::string with_escape{"\""};
        with_escape.append(58 + pad, 'x');
        with_escape += "\\u20AC\"";
        const structural_index escaped = parse_ok(with_escape);
        check_eq(escaped.at(0).kind, token_kind::string_escaped);
        check_eq(escaped.at(0).end,
                 static_cast<std::uint32_t>(with_escape.size()));
      }
      for (std::size_t length = 0; length <= 70; ++length) {
        std::string text(length, 'x');
        const std::string input = "[\"" + text + "\"]";
        const structural_index index = parse_ok(input);
        check_eq(index.size(), std::size_t{2});
        check_eq(index.at(1).begin, std::uint32_t{1});
        check_eq(index.at(1).end,
                 static_cast<std::uint32_t>(input.size() - 1));
      }
      const std::string span(60, ' ');
      const structural_index scalar = parse_ok(span + "1234567890");
      check_eq(scalar.at(0).kind, token_kind::number);
      check_eq(scalar.at(0).begin, std::uint32_t{60});
      check_eq(scalar.at(0).end, std::uint32_t{70});
    }};

// @test scanner.perf_backslash_scalars
[[maybe_unused]] static const registrar test_scanner_perf_backslash_scalars{
    "scanner.perf_backslash_scalars", [] {
      expect_error("\\", 0, "invalid literal");
      expect_error("1\\2", 1, "invalid number");
      expect_error("[\\]", 1, "invalid literal");
      expect_error("true\\", 0, "invalid literal");
      const structural_index escaped = parse_ok(R"("back\\slash")");
      check_eq(escaped.at(0).kind, token_kind::string_escaped);
      std::string decoded;
      error failure;
      check(decode_string(R"(back\\slash)", 1, decoded, failure),
            "decode backslash scalar test");
      check_eq(decoded, std::string{"back\\slash"});
    }};

// @test scanner.perf_options_matrix
[[maybe_unused]] static const registrar test_scanner_perf_options_matrix{
    "scanner.perf_options_matrix", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      const char* accepted[] = {"truex", "falsey", "nullz", "1x", "-0x",
                                "1.2.3", "1e2e3", "0x10", "1 \"unterminated",
                                "[1] trailing", "{\"a\":1} [garbage,"};
      for (const char* input : accepted) {
        check(build(input, trailing).has_value(),
              std::string{"trailing accepts "} + input);
        check(!build(input).has_value(),
              std::string{"strict rejects "} + input);
      }
      const char* rejected[] = {"01", "1..2", "1e", "[truex]",
                                "{\"a\":1x}", "[1,]", "{\"a\":}"};
      for (const char* input : rejected) {
        check(!build(input, trailing).has_value(),
              std::string{"trailing rejects "} + input);
      }
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string mixed = bytes({'"', 0xFF, '\\', 'n', '"'});
      check(!build(mixed).has_value(), "strict rejects invalid utf8 mixed");
      auto lenient_index = build(mixed, lenient);
      check(lenient_index.has_value(), "lenient accepts invalid utf8 mixed");
      if (lenient_index) {
        check_eq(lenient_index->size(), std::size_t{1});
        check_eq(lenient_index->at(0).kind, token_kind::string_escaped);
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto duplicate = build(R"({"a":1,"a":2})", reject);
      check(!duplicate.has_value(), "reject duplicate fails");
      if (!duplicate) {
        check_eq(duplicate.error().offset, std::size_t{7});
        check_eq(duplicate.error().message,
                 std::string{"duplicate object key"});
        check_eq(duplicate.error().code, error_code::duplicate_key);
        check_eq(duplicate.error().line, std::uint32_t{1});
        check_eq(duplicate.error().column, std::uint32_t{8});
      }
      auto escaped_dup = build(R"({"a":1,"\u0061":2})", reject);
      check(!escaped_dup.has_value(), "reject escaped duplicate fails");
      if (!escaped_dup) {
        check_eq(escaped_dup.error().offset, std::size_t{7});
      }
      check(build(R"({"a":1,"b":{"a":2}})", reject).has_value(),
            "reject allows separate scopes");
      parse_options huge;
      huge.max_depth = 100000;
      std::string clamped_ok(4096, '[');
      clamped_ok.append(4096, ']');
      auto max_index = build(clamped_ok, huge);
      check(max_index.has_value(), "clamped 4096 depth succeeds");
      if (max_index) {
        check_eq(max_index->size(), std::size_t{4096});
        check_eq(max_index->at(0).subtree_end, std::uint32_t{4096});
      }
      std::string clamped_bad(4097, '[');
      clamped_bad.append(4097, ']');
      auto too_deep = build(clamped_bad, huge);
      check(!too_deep.has_value(), "clamped 4097 depth fails");
      if (!too_deep) {
        check_eq(too_deep.error().offset,
                 reflect::engine::format::hard_max_depth);
        check_eq(too_deep.error().code, error_code::max_depth);
      }
      parse_options zero;
      zero.max_depth = 0;
      check(build("42", zero).has_value(), "depth zero scalar succeeds");
      check(!build("[]", zero).has_value(), "depth zero array fails");
      parse_options depth_one;
      depth_one.max_depth = 1;
      check(build("[1]", depth_one).has_value(), "depth one root array");
      check(!build("[[1]]", depth_one).has_value(),
            "depth two nested array fails");
    }};

// @test scanner.perf_isa_matrix
[[maybe_unused]] static const registrar test_scanner_perf_isa_matrix{
    "scanner.perf_isa_matrix", [] {
      std::string input = "{\"a\":[";
      for (int i = 0; i < 40; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += "{\"k\":\"v";
        input += std::to_string(i);
        input += "\\\\q\\\"\xC3\xA9\",\"n\":-12.5e+2,\"b\":true}";
      }
      input += "]}";
      const auto baseline = build(input);
      check(baseline.has_value(), "baseline ISA matrix parse");
      if (baseline) {
        verify_tape(input, *baseline);
      }
      const std::string invalid = "{\"a\":[1,2,";
      const auto invalid_baseline = build(invalid);
      const reflect::simd::isa isas[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      for (const reflect::simd::isa candidate : isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        if (!reflect::simd::set_isa_override(candidate)) {
          continue;
        }
        const auto current = build(input);
        check(current.has_value(), "ISA override parse succeeds");
        if (baseline && current) {
          check_eq(current->size(), baseline->size());
          for (std::size_t i = 0; i < baseline->size() && i < current->size();
               ++i) {
            const auto& a = baseline->at(i);
            const auto& b = current->at(i);
            check_eq(b.begin, a.begin);
            check_eq(b.end, a.end);
            check_eq(b.subtree_end, a.subtree_end);
            check_eq(b.count, a.count);
            check_eq(static_cast<int>(b.kind), static_cast<int>(a.kind));
          }
        }
        const auto bad = build(invalid);
        check(bad.has_value() == invalid_baseline.has_value(),
              "ISA override error parity");
        if (!bad && !invalid_baseline) {
          check_eq(bad.error().offset, invalid_baseline.error().offset);
          check_eq(bad.error().message, invalid_baseline.error().message);
        }
        reflect::simd::clear_isa_override();
      }
    }};


// @test scanner.fast_mask_edge_cases
[[maybe_unused]] static const registrar test_scanner_fast_mask_edge_cases{
    "scanner.fast_mask_edge_cases", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      const parse_options variants[] = {parse_options{}, lenient};
      // Strings whose escapes or non-ASCII bytes straddle 64-byte boundaries.
      for (std::size_t pad = 0; pad <= 70; ++pad) {
        const std::string prefix(pad, ' ');
        std::string escaped = prefix + "\"";
        escaped.append(pad, 'a');
        escaped += "\\\\\\\"";
        escaped.append(pad % 5, 'b');
        escaped += "\\u20AC";
        escaped.push_back('"');
        std::string utf8 = prefix + "\"";
        utf8.append(pad, 'u');
        utf8 += "\xF0\x9F\x98\x80";
        utf8.append(pad % 3, 'v');
        utf8.push_back('"');
        std::string stacked = prefix + "[\"";
        stacked.append(pad + 40, 'x');
        stacked.append((pad % 7) | 1U, '\\');
        stacked += "\"tail\",";
        stacked.append(pad % 4, ' ');
        stacked += "\"ok\"]";
        const std::string inputs[] = {escaped, utf8, stacked};
        for (const std::string& input : inputs) {
          for (const parse_options& options : variants) {
            expect_same_as_legacy(input, options);
            auto built = build(input, options);
            check(built.has_value(),
                  "boundary string parses: " + quote(input));
            if (built) {
              verify_tape(input, *built);
            }
          }
        }
      }
      // Invalid control bytes and invalid UTF-8 inside strings must keep the
      // legacy diagnostics even when they straddle block boundaries.
      for (std::size_t pad : {std::size_t{0}, std::size_t{31},
                              std::size_t{32}, std::size_t{61},
                              std::size_t{62}, std::size_t{63},
                              std::size_t{64}, std::size_t{65}}) {
        std::string control = "\"";
        control.append(pad, 'a');
        control.push_back('\x01');
        control.append(70, 'b');
        control.push_back('"');
        expect_error(control, pad + 1, "invalid control character in string");
        std::string bad_utf8 = "\"";
        bad_utf8.append(pad, 'a');
        bad_utf8 += "\xE2\x28\xA1";
        bad_utf8.append(70, 'b');
        bad_utf8.push_back('"');
        expect_same_as_legacy(bad_utf8, parse_options{});
        expect_same_as_legacy(bad_utf8, lenient);
        std::string escaped_quote = "\"";
        escaped_quote.append(pad + 30, 'q');
        escaped_quote += "\\\"";
        escaped_quote.append(pad % 4, 'r');
        escaped_quote.push_back('"');
        expect_same_as_legacy(escaped_quote, parse_options{});
      }
      // Large multi-block document with mixed escapes, UTF-8, numbers and
      // nested containers: tape invariants and legacy parity.
      std::string large = "[";
      for (int i = 0; i < 260; ++i) {
        if (i != 0) {
          large.push_back(',');
        }
        large += "{\"id\":";
        large += std::to_string(-i * 13);
        large += ",\"name\":\"user\\t";
        large += std::to_string(i);
        large += " \xC3\xA9\",\"score\":";
        large += std::to_string(i % 97);
        large += ".25e-1,\"flag\":";
        large += (i % 2 == 0) ? "true" : "null";
        large += ",\"tags\":[\"a\",\"b\\u20ac\",{}]}";
      }
      large.push_back(']');
      for (const parse_options& options : variants) {
        expect_same_as_legacy(large, options);
        auto built = build(large, options);
        check(built.has_value(), "large mixed document parses");
        if (built) {
          verify_tape(large, *built);
        }
      }
      // Fast path must not accept truncated/unclosed strings or malformed
      // escapes even when the failure appears in a later block.
      std::string unclosed = "[\"";
      unclosed.append(130, 'z');
      expect_same_as_legacy(unclosed, parse_options{});
      std::string bad_escape = "[\"";
      bad_escape.append(70, 'z');
      bad_escape += "\\q\"]";
      expect_same_as_legacy(bad_escape, parse_options{});
      expect_same_as_legacy(bad_escape, lenient);
    }};

// @test scanner.stage1_flag_boundaries
[[maybe_unused]] static const registrar test_scanner_stage1_flag_boundaries{
    "scanner.stage1_flag_boundaries", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      parse_options reject_duplicates;
      reject_duplicates.duplicates = duplicate_keys::reject;
      parse_options trailing;
      trailing.allow_trailing = true;
      const parse_options variants[] = {parse_options{}, lenient, shallow,
                                        reject_duplicates};

      // Strings crossing several blocks with escapes and UTF-8 must carry
      // their flags to the opening quote entry and keep exact spans.
      for (std::size_t lead = 0; lead < 5; ++lead) {
        std::string input = "[";
        input.append(lead, ' ');
        input += "\"";
        input.append(70 + lead, 'a');
        input += "\\\\\\\"";
        input.append(64, 'b');
        input += "\xE2\x82\xAC";
        input.append(70, 'c');
        input += "\\u20ac";
        input.append(64, 'd');
        input.push_back('"');
        input += ",\"";
        input.append(60, 'e');
        input += "\\n";
        input.append(70, 'f');
        input.push_back('"');
        input.push_back(']');
        for (const parse_options& options : variants) {
          expect_same_as_legacy(input, options);
          auto built = build(input, options);
          check(built.has_value(), "multi-block string parses");
          if (built) {
            verify_tape(input, *built);
          }
        }
      }

      // Multiple strings open or close on both sides of a block boundary.
      for (std::size_t shift = 56; shift < 70; ++shift) {
        std::string input = "[";
        input.append(shift, ' ');
        input += "\"alpha\\t\"";
        input.push_back(',');
        input += "\"";
        input.append(shift % 5, 'x');
        input += "\\u0041\xC3\xA9\"";
        input += ",\"plain\",\"\"";
        input.push_back(']');
        expect_same_as_legacy(input, parse_options{});
        expect_same_as_legacy(input, lenient);
        auto built = build(input);
        check(built.has_value(), "clustered boundary strings parse");
        if (built) {
          verify_tape(input, *built);
        }
      }

      // Scalar and literal failures in later blocks must reproduce legacy
      // offsets, messages, line, and column.
      const char* bad_scalars[] = {
          "01", "1.", "1e", "1e+", "-", "--1", "+1", ".5", "tru", "truex",
          "fals", "nullx", "1 2", "[1 2]", "{\"a\":1 \"b\":2}",
          "[12345678901234567890.0e]x", "{\"x\":01}", "[\"ok\",\"bad\\q\"]",
          "[\"ok\",123abc]", "[true,false,nullx]", "{\"a\":true,\"b\":nul}",
      };
      for (std::size_t pad = 0; pad <= 130; pad += 13) {
        for (const char* bad : bad_scalars) {
          std::string input(pad, ' ');
          input += bad;
          expect_same_as_legacy(input, parse_options{});
          expect_same_as_legacy(input, lenient);
        }
      }

      // Deeply nested containers near the depth limit and mixed options.
      for (std::size_t depth = 1; depth <= 8; ++depth) {
        std::string input(depth, '[');
        input += "{\"k\":[1,2.5e-1,true,false,null,\"s\\n\\u20ac\xC3\xA9\"]}";
        input.append(depth, ']');
        for (const parse_options& options : variants) {
          expect_same_as_legacy(input, options);
          auto built = build(input, options);
          if (built) {
            verify_tape(input, *built);
          }
        }
      }

      // Repeated builds with growing and shrinking inputs exercise the
      // reused event storage and exact token capacity bounds.
      const std::size_t sizes[] = {1, 5, 64, 130, 1024, 37, 4000, 70, 8192};
      for (const std::size_t size : sizes) {
        std::string input = "[";
        std::size_t index = 0;
        while (input.size() < size) {
          if (index != 0) {
            input.push_back(',');
          }
          input += "{\"id\":";
          input += std::to_string(index);
          input += ",\"v\":\"text";
          input += std::to_string(index);
          input += "\\u0041\"}";
          ++index;
        }
        input.push_back(']');
        expect_same_as_legacy(input, parse_options{});
        auto built = build(input);
        check(built.has_value(), "mixed size build parses");
        if (built) {
          verify_tape(input, *built);
        }
      }

      // Duplicate-key, trailing-data, and invalid-UTF-8 behavior must keep
      // using legacy validation when the fast path declines.
      const std::string duplicate = "{\"a\":1,\"b\":2,\"a\":3}";
      for (const parse_options& options : variants) {
        expect_same_as_legacy(duplicate, options);
      }
      const std::string trailing_input = "[1,2,3] trailing";
      for (const parse_options& options : variants) {
        expect_same_as_legacy(trailing_input, options);
      }
      auto trailing_ok = build(trailing_input, trailing);
      check(trailing_ok.has_value(),
            "allow_trailing accepts bytes after the first value");
      if (trailing_ok) {
        check_eq(trailing_ok->size(), std::size_t{4});
        expect_kind(*trailing_ok, 0, token_kind::array);
        expect_kind(*trailing_ok, 1, token_kind::number);
        expect_kind(*trailing_ok, 2, token_kind::number);
        expect_kind(*trailing_ok, 3, token_kind::number);
      }
      auto trailing_rejected = build(trailing_input, parse_options{});
      check(!trailing_rejected.has_value(),
            "default options reject trailing bytes");
      std::string bad_utf8 = "[\"ok\",\"";
      bad_utf8.append(70, 'u');
      bad_utf8 += "\xF4\x90\x80\x80\",\"tail\"]";
      for (const parse_options& options : variants) {
        expect_same_as_legacy(bad_utf8, options);
      }
    }};

// @test scanner.large_and_deep_stress
[[maybe_unused]] static const registrar test_scanner_large_and_deep_stress{
    "scanner.large_and_deep_stress", [] {
      // 1 MiB mixed document: multi-block strings, escapes, UTF-8, numbers,
      // and nested containers. Exercises block batching and buffer growth.
      std::string large = "[";
      std::size_t index = 0;
      while (large.size() < (std::size_t{1} << 20)) {
        if (index != 0) {
          large.push_back(',');
        }
        large += "{\"id\":";
        large += std::to_string(index);
        large += ",\"name\":\"user\\t";
        large += std::to_string(index);
        large += " \xC3\xA9\",\"ok\":";
        large += (index % 2 == 0) ? "true" : "false";
        large += ",\"score\":";
        large += std::to_string(index % 97);
        large += ".25e-1,\"tags\":[\"a\",\"b\\u20ac\",{}]}";
        ++index;
      }
      large.push_back(']');
      auto built = build(large);
      check(built.has_value(), "1 MiB mixed document parses");
      if (built) {
        check(built->size() > 1000, "1 MiB document has many tokens");
        check_eq(static_cast<int>(built->at(0).kind),
                 static_cast<int>(token_kind::array));
        check_eq(built->at(0).end,
                 static_cast<std::uint32_t>(large.size()));
      }
      // Shrinking back to small inputs after a large scan must keep exact
      // behavior and must not reuse stale tokens.
      const structural_index small = parse_ok("{\"a\":[1,2,\"x\"]}");
      check_eq(small.size(), std::size_t{6});
      check_eq(small.at(0).begin, std::uint32_t{0});
      check_eq(small.at(0).end, static_cast<std::uint32_t>(15));

      // Maximum supported nesting depth (4096) with explicit option.
      parse_options deep_options;
      deep_options.max_depth = 4096;
      std::string deep;
      deep.append(4096, '[');
      deep.push_back('0');
      deep.append(4096, ']');
      auto deep_built = build(deep, deep_options);
      check(deep_built.has_value(), "depth 4096 document parses");
      if (deep_built) {
        check_eq(deep_built->size(), std::size_t{4097});
        expect_kind(*deep_built, 0, token_kind::array);
        expect_kind(*deep_built, 4095, token_kind::array);
        expect_kind(*deep_built, 4096, token_kind::number);
        check_eq(deep_built->at(0).end,
                 static_cast<std::uint32_t>(deep.size()));
        check_eq(deep_built->at(0).count, std::uint32_t{1});
      }
      // One level beyond the effective hard limit falls back to legacy
      // diagnostics without overflowing the frame stack.
      std::string too_deep;
      too_deep.append(4097, '[');
      too_deep.push_back('0');
      too_deep.append(4097, ']');
      auto too_deep_built = build(too_deep, deep_options);
      check(!too_deep_built.has_value(), "depth 4097 rejected");
      if (!too_deep_built) {
        check_eq(too_deep_built.error().offset, std::size_t{4096});
        check_eq(too_deep_built.error().message,
                 std::string{"maximum nesting depth exceeded"});
      }
      // Repeated large/small alternation exercises bounded scratch retention.
      for (int round = 0; round < 3; ++round) {
        auto again = build(large);
        check(again.has_value(), "repeated large build parses");
        auto tiny = build("[1]");
        check(tiny.has_value(), "small build after large parses");
        if (tiny) {
          check_eq(tiny->size(), std::size_t{2});
        }
      }
    }};

}  // namespace

