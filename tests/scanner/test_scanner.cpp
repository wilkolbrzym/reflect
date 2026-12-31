#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

import reflect.engine;
import reflect.engine.format;
import reflect.json.ondemand;
import reflect.json.scanner;
import reflect.simd;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::scanner::build;
using reflect::json::scanner::build_padded;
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

constexpr std::size_t kScannerPaddingBytes = 64;
constexpr unsigned kScannerPaddingVariants = 12;

std::string padded_storage(std::string_view input, unsigned variant) {
  static constexpr unsigned char junk[] = {
      '"',  '\\', 0x01, 0x1F, 0x80, 0xC3, '}',  ',',
      '[',  ']',  '{',  ':',  '0',  't',  'r',  'u',
      'e',  'n',  0xFF, 0xC0, 0x00, 0x7F, 0x0B, 0x06};
  static constexpr unsigned char fills[] = {'"', '\\', 0x01, 0xFF};
  std::string storage(input.size() + kScannerPaddingBytes, '\0');
  if (!input.empty()) {
    std::memcpy(storage.data(), input.data(), input.size());
  }
  for (std::size_t i = 0; i < kScannerPaddingBytes; ++i) {
    const unsigned char value =
        variant < 8
            ? junk[(i + static_cast<std::size_t>(variant) * 5U) %
                   (sizeof(junk) / sizeof(junk[0]))]
            : fills[(variant - 8U) % (sizeof(fills) / sizeof(fills[0]))];
    storage[input.size() + i] = static_cast<char>(value);
  }
  return storage;
}

std::string padded_fill_storage(std::string_view input, unsigned char fill) {
  std::string storage(input.size() + kScannerPaddingBytes, '\0');
  if (!input.empty()) {
    std::memcpy(storage.data(), input.data(), input.size());
  }
  for (std::size_t i = 0; i < kScannerPaddingBytes; ++i) {
    storage[input.size() + i] = static_cast<char>(fill);
  }
  return storage;
}

template <class A, class B>
void expect_scanner_outcome_equal(const A& baseline, const B& actual,
                                  std::string_view what,
                                  std::source_location location =
                                      std::source_location::current()) {
  if (baseline.has_value() != actual.has_value()) {
    fail(std::string{what} + ": success mismatch", location);
  }
  if (!baseline) {
    const error& expected = baseline.error();
    const error& got = actual.error();
    check_eq(got.offset, expected.offset, location);
    check_eq(static_cast<int>(got.code), static_cast<int>(expected.code),
             location);
    check_eq(got.message, expected.message, location);
    check_eq(got.line, expected.line, location);
    check_eq(got.column, expected.column, location);
    check_eq(got.path, expected.path, location);
    return;
  }
  check_eq(actual->size(), baseline->size(), location);
  if (actual->size() != baseline->size()) {
    return;
  }
  for (std::size_t i = 0; i < baseline->size(); ++i) {
    const auto& expected = baseline->at(i);
    const auto& got = actual->at(i);
    check_eq(got.begin, expected.begin, location);
    check_eq(got.end, expected.end, location);
    check_eq(got.subtree_end, expected.subtree_end, location);
    check_eq(got.count, expected.count, location);
    check_eq(static_cast<int>(got.kind), static_cast<int>(expected.kind),
             location);
  }
}

void expect_padded_parity(std::string_view input, const parse_options& options,
                          std::string_view what,
                          std::source_location location =
                              std::source_location::current()) {
  const auto baseline = build(input, options);
  for (unsigned variant = 0; variant < kScannerPaddingVariants; ++variant) {
    const std::string storage = padded_storage(input, variant);
    const std::string_view view{storage.data(), input.size()};
    const auto actual = build_padded(view, options);
    std::string context = std::string{what} + " length=" +
                          std::to_string(input.size()) + " variant=" +
                          std::to_string(variant);
    if (input.size() <= 64) {
      context += " input=" + quote(input);
    }
    expect_scanner_outcome_equal(baseline, actual, context, location);
  }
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

// @test scanner.word_lane_order
[[maybe_unused]] static const registrar test_scanner_word_lane_order{
    "scanner.word_lane_order", [] {
      const std::string raw = bytes({0x01, 0x02, 0x03, 0x04,
                                     0x05, 0x06, 0x07, 0x08});
      check_eq(reflect::json::scanner::detail::load_u64_fast(raw.data()),
               std::uint64_t{0x0807060504030201ULL});

      const std::string plain(8, 'a');
      check_eq(reflect::json::scanner::detail::string_special_high_bits(
                   reflect::json::scanner::detail::load_u64_fast(plain.data())),
               std::uint64_t{0});
      const unsigned char specials[] = {0x01U, 0x5CU, 0x80U};
      for (std::size_t lane = 0; lane < 8; ++lane) {
        for (const unsigned char special : specials) {
          std::string word = plain;
          word[lane] = static_cast<char>(special);
          const std::uint64_t mask =
              reflect::json::scanner::detail::string_special_high_bits(
                  reflect::json::scanner::detail::load_u64_fast(word.data()));
          check(mask != 0, "special byte sets a lane bit");
          if (mask != 0) {
            check_eq(static_cast<std::size_t>(std::countr_zero(mask)) / 8U,
                     lane);
          }
        }
      }
      // Invalid escapes and controls in an early lane must not be skipped
      // when a non-ASCII byte follows in the same word.
      const std::string utf8 = bytes({0xC3, 0xA9});
      for (std::size_t position = 0; position < 6; ++position) {
        std::string bad_escape = "[\"";
        bad_escape.append(position, 'a');
        bad_escape += "\\q";
        bad_escape.append(5 - position, 'a');
        bad_escape += utf8;
        bad_escape += "\"]";
        expect_same_as_legacy(bad_escape, parse_options{});
        check(!build(bad_escape).has_value(),
              "invalid escape before non-ASCII is rejected");
      }
      for (std::size_t position = 0; position < 7; ++position) {
        std::string control = "[\"";
        control.append(position, 'a');
        control.push_back('\x01');
        control.append(6 - position, 'a');
        control += utf8;
        control += "\"]";
        expect_same_as_legacy(control, parse_options{});
        check(!build(control).has_value(),
              "control before non-ASCII is rejected");
      }
      std::string body = "\\q";
      body.append(5, 'a');
      body += utf8;
      check(!reflect::json::scanner::detail::validate_string_body_fast(
                body, true),
            "validator rejects early invalid escape");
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

// @test scanner.wave4_differential_matrix
[[maybe_unused]] static const registrar test_scanner_wave4_differential_matrix{
    "scanner.wave4_differential_matrix", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      const parse_options options[] = {parse_options{}, lenient, shallow};
      const char* cases[] = {
          "0",
          "[0]",
          "[0,0]",
          "{\"v\":0}",
          "-0",
          "[-0]",
          "[-0,-0]",
          "{\"v\":-0}",
          "1",
          "[1]",
          "[1,1]",
          "{\"v\":1}",
          "-1",
          "[-1]",
          "[-1,-1]",
          "{\"v\":-1}",
          "42",
          "[42]",
          "[42,42]",
          "{\"v\":42}",
          "-99",
          "[-99]",
          "[-99,-99]",
          "{\"v\":-99}",
          "3.14",
          "[3.14]",
          "[3.14,3.14]",
          "{\"v\":3.14}",
          "-0.5",
          "[-0.5]",
          "[-0.5,-0.5]",
          "{\"v\":-0.5}",
          "1e10",
          "[1e10]",
          "[1e10,1e10]",
          "{\"v\":1e10}",
          "1E-10",
          "[1E-10]",
          "[1E-10,1E-10]",
          "{\"v\":1E-10}",
          "2.5e+3",
          "[2.5e+3]",
          "[2.5e+3,2.5e+3]",
          "{\"v\":2.5e+3}",
          "-7.25E-4",
          "[-7.25E-4]",
          "[-7.25E-4,-7.25E-4]",
          "{\"v\":-7.25E-4}",
          "18446744073709551615",
          "[18446744073709551615]",
          "[18446744073709551615,18446744073709551615]",
          "{\"v\":18446744073709551615}",
          "0.0",
          "[0.0]",
          "[0.0,0.0]",
          "{\"v\":0.0}",
          "10.01",
          "[10.01]",
          "[10.01,10.01]",
          "{\"v\":10.01}",
          "123456789",
          "[123456789]",
          "[123456789,123456789]",
          "{\"v\":123456789}",
          "01",
          "[01]",
          "{\"v\":01}",
          "-01",
          "[-01]",
          "{\"v\":-01}",
          "1.",
          "[1.]",
          "{\"v\":1.}",
          "-.5",
          "[-.5]",
          "{\"v\":-.5}",
          "1e",
          "[1e]",
          "{\"v\":1e}",
          "1e+",
          "[1e+]",
          "{\"v\":1e+}",
          "--1",
          "[--1]",
          "{\"v\":--1}",
          "+1",
          "[+1]",
          "{\"v\":+1}",
          ".5",
          "[.5]",
          "{\"v\":.5}",
          "00",
          "[00]",
          "{\"v\":00}",
          "1e+-2",
          "[1e+-2]",
          "{\"v\":1e+-2}",
          "\"\"",
          "[\"\"]",
          "[\"\",\"\"]",
          "{\"k\":\"\"}",
          "\"a\"",
          "[\"a\"]",
          "[\"a\",\"a\"]",
          "{\"k\":\"a\"}",
          "\"hello\"",
          "[\"hello\"]",
          "[\"hello\",\"hello\"]",
          "{\"k\":\"hello\"}",
          "\"a b c\"",
          "[\"a b c\"]",
          "[\"a b c\",\"a b c\"]",
          "{\"k\":\"a b c\"}",
          "\"x\\ny\"",
          "[\"x\\ny\"]",
          "[\"x\\ny\",\"x\\ny\"]",
          "{\"k\":\"x\\ny\"}",
          "\"q\\\"w\"",
          "[\"q\\\"w\"]",
          "[\"q\\\"w\",\"q\\\"w\"]",
          "{\"k\":\"q\\\"w\"}",
          "\"s\\\\t\"",
          "[\"s\\\\t\"]",
          "[\"s\\\\t\",\"s\\\\t\"]",
          "{\"k\":\"s\\\\t\"}",
          "\"\\u0041\"",
          "[\"\\u0041\"]",
          "[\"\\u0041\",\"\\u0041\"]",
          "{\"k\":\"\\u0041\"}",
          "\"\\u00e9\"",
          "[\"\\u00e9\"]",
          "[\"\\u00e9\",\"\\u00e9\"]",
          "{\"k\":\"\\u00e9\"}",
          "\"\\u20ac\"",
          "[\"\\u20ac\"]",
          "[\"\\u20ac\",\"\\u20ac\"]",
          "{\"k\":\"\\u20ac\"}",
          "\"\\ud83d\\ude00\"",
          "[\"\\ud83d\\ude00\"]",
          "[\"\\ud83d\\ude00\",\"\\ud83d\\ude00\"]",
          "{\"k\":\"\\ud83d\\ude00\"}",
          "\"tab\\there\"",
          "[\"tab\\there\"]",
          "[\"tab\\there\",\"tab\\there\"]",
          "{\"k\":\"tab\\there\"}",
          "\"a\\/b\"",
          "[\"a\\/b\"]",
          "[\"a\\/b\",\"a\\/b\"]",
          "{\"k\":\"a\\/b\"}",
          "\"\\b\\f\\n\\r\\t\"",
          "[\"\\b\\f\\n\\r\\t\"]",
          "[\"\\b\\f\\n\\r\\t\",\"\\b\\f\\n\\r\\t\"]",
          "{\"k\":\"\\b\\f\\n\\r\\t\"}",
          "\"\\q\"",
          "[\"\\q\"]",
          "\"\\u12\"",
          "[\"\\u12\"]",
          "\"\\u12G4\"",
          "[\"\\u12G4\"]",
          "\"\\ud800\"",
          "[\"\\ud800\"]",
          "\"\\udc00\"",
          "[\"\\udc00\"]",
          "\"\\ud800\\u0041\"",
          "[\"\\ud800\\u0041\"]",
          "\"unterminated",
          "[\"unterminated]",
          "\"a\nb\"",
          "[\"a\nb\"]",
          "true",
          "[true]",
          "{\"v\":true}",
          "false",
          "[false]",
          "{\"v\":false}",
          "null",
          "[null]",
          "{\"v\":null}",
          "[{\"id\":178,\"name\":\"user178\",\"ok\":false,\"score\":78.25}]",
          "{\"a\":[178,179],\"b\":\"text178\",\"c\":null}",
          "[{\"k\":\"v\\t178\"},{\"n\":-178.5e-1}]",
          "[{\"id\":181,\"name\":\"user181\",\"ok\":true,\"score\":81.25}]",
          "{\"a\":[181,182],\"b\":\"text181\",\"c\":null}",
          "[{\"k\":\"v\\t181\"},{\"n\":-181.5e-1}]",
          "[{\"id\":184,\"name\":\"user184\",\"ok\":false,\"score\":84.25}]",
          "{\"a\":[184,185],\"b\":\"text184\",\"c\":null}",
          "[{\"k\":\"v\\t184\"},{\"n\":-184.5e-1}]",
          "[{\"id\":187,\"name\":\"user187\",\"ok\":true,\"score\":87.25}]",
          "{\"a\":[187,188],\"b\":\"text187\",\"c\":null}",
          "[{\"k\":\"v\\t187\"},{\"n\":-187.5e-1}]",
          "[{\"id\":190,\"name\":\"user190\",\"ok\":false,\"score\":90.25}]",
          "{\"a\":[190,191],\"b\":\"text190\",\"c\":null}",
          "[{\"k\":\"v\\t190\"},{\"n\":-190.5e-1}]",
          "[{\"id\":193,\"name\":\"user193\",\"ok\":true,\"score\":93.25}]",
          "{\"a\":[193,194],\"b\":\"text193\",\"c\":null}",
          "[{\"k\":\"v\\t193\"},{\"n\":-193.5e-1}]",
          "[{\"id\":196,\"name\":\"user196\",\"ok\":false,\"score\":96.25}]",
          "{\"a\":[196,197],\"b\":\"text196\",\"c\":null}",
          "[{\"k\":\"v\\t196\"},{\"n\":-196.5e-1}]",
          "[{\"id\":199,\"name\":\"user199\",\"ok\":true,\"score\":99.25}]",
          "{\"a\":[199,200],\"b\":\"text199\",\"c\":null}",
          "[{\"k\":\"v\\t199\"},{\"n\":-199.5e-1}]",
          "[{\"id\":202,\"name\":\"user202\",\"ok\":false,\"score\":2.25}]",
          "{\"a\":[202,203],\"b\":\"text202\",\"c\":null}",
          "[{\"k\":\"v\\t202\"},{\"n\":-202.5e-1}]",
          "[{\"id\":205,\"name\":\"user205\",\"ok\":true,\"score\":5.25}]",
          "{\"a\":[205,206],\"b\":\"text205\",\"c\":null}",
          "[{\"k\":\"v\\t205\"},{\"n\":-205.5e-1}]",
          "[{\"id\":208,\"name\":\"user208\",\"ok\":false,\"score\":8.25}]",
          "{\"a\":[208,209],\"b\":\"text208\",\"c\":null}",
          "[{\"k\":\"v\\t208\"},{\"n\":-208.5e-1}]",
          "[{\"id\":211,\"name\":\"user211\",\"ok\":true,\"score\":11.25}]",
          "{\"a\":[211,212],\"b\":\"text211\",\"c\":null}",
          "[{\"k\":\"v\\t211\"},{\"n\":-211.5e-1}]",
          "[{\"id\":214,\"name\":\"user214\",\"ok\":false,\"score\":14.25}]",
          "{\"a\":[214,215],\"b\":\"text214\",\"c\":null}",
          "[{\"k\":\"v\\t214\"},{\"n\":-214.5e-1}]",
          "[{\"id\":217,\"name\":\"user217\",\"ok\":true,\"score\":17.25}]",
          "{\"a\":[217,218],\"b\":\"text217\",\"c\":null}",
          "[{\"k\":\"v\\t217\"},{\"n\":-217.5e-1}]",
          "[{\"id\":220,\"name\":\"user220\",\"ok\":false,\"score\":20.25}]",
          "{\"a\":[220,221],\"b\":\"text220\",\"c\":null}",
          "[{\"k\":\"v\\t220\"},{\"n\":-220.5e-1}]",
          "[{\"id\":223,\"name\":\"user223\",\"ok\":true,\"score\":23.25}]",
          "{\"a\":[223,224],\"b\":\"text223\",\"c\":null}",
          "[{\"k\":\"v\\t223\"},{\"n\":-223.5e-1}]",
          "[{\"id\":226,\"name\":\"user226\",\"ok\":false,\"score\":26.25}]",
          "{\"a\":[226,227],\"b\":\"text226\",\"c\":null}",
          "[{\"k\":\"v\\t226\"},{\"n\":-226.5e-1}]",
          "[{\"id\":229,\"name\":\"user229\",\"ok\":true,\"score\":29.25}]",
          "{\"a\":[229,230],\"b\":\"text229\",\"c\":null}",
          "[{\"k\":\"v\\t229\"},{\"n\":-229.5e-1}]",
          "[{\"id\":232,\"name\":\"user232\",\"ok\":false,\"score\":32.25}]",
          "{\"a\":[232,233],\"b\":\"text232\",\"c\":null}",
          "[{\"k\":\"v\\t232\"},{\"n\":-232.5e-1}]",
          "[{\"id\":235,\"name\":\"user235\",\"ok\":true,\"score\":35.25}]",
          "{\"a\":[235,236],\"b\":\"text235\",\"c\":null}",
          "[{\"k\":\"v\\t235\"},{\"n\":-235.5e-1}]",
          "[{\"id\":238,\"name\":\"user238\",\"ok\":false,\"score\":38.25}]",
          "{\"a\":[238,239],\"b\":\"text238\",\"c\":null}",
          "[{\"k\":\"v\\t238\"},{\"n\":-238.5e-1}]",
          "[{\"id\":241,\"name\":\"user241\",\"ok\":true,\"score\":41.25}]",
          "{\"a\":[241,242],\"b\":\"text241\",\"c\":null}",
          "[{\"k\":\"v\\t241\"},{\"n\":-241.5e-1}]",
          "[{\"id\":244,\"name\":\"user244\",\"ok\":false,\"score\":44.25}]",
          "{\"a\":[244,245],\"b\":\"text244\",\"c\":null}",
          "[{\"k\":\"v\\t244\"},{\"n\":-244.5e-1}]",
          "[{\"id\":247,\"name\":\"user247\",\"ok\":true,\"score\":47.25}]",
          "{\"a\":[247,248],\"b\":\"text247\",\"c\":null}",
          "[{\"k\":\"v\\t247\"},{\"n\":-247.5e-1}]",
          "[{\"id\":250,\"name\":\"user250\",\"ok\":false,\"score\":50.25}]",
          "{\"a\":[250,251],\"b\":\"text250\",\"c\":null}",
          "[{\"k\":\"v\\t250\"},{\"n\":-250.5e-1}]",
          "[{\"id\":253,\"name\":\"user253\",\"ok\":true,\"score\":53.25}]",
          "{\"a\":[253,254],\"b\":\"text253\",\"c\":null}",
          "[{\"k\":\"v\\t253\"},{\"n\":-253.5e-1}]",
          "[{\"id\":256,\"name\":\"user256\",\"ok\":false,\"score\":56.25}]",
          "{\"a\":[256,257],\"b\":\"text256\",\"c\":null}",
          "[{\"k\":\"v\\t256\"},{\"n\":-256.5e-1}]",
          "[{\"id\":259,\"name\":\"user259\",\"ok\":true,\"score\":59.25}]",
          "{\"a\":[259,260],\"b\":\"text259\",\"c\":null}",
          "[{\"k\":\"v\\t259\"},{\"n\":-259.5e-1}]",
          "[{\"id\":262,\"name\":\"user262\",\"ok\":false,\"score\":62.25}]",
          "{\"a\":[262,263],\"b\":\"text262\",\"c\":null}",
          "[{\"k\":\"v\\t262\"},{\"n\":-262.5e-1}]",
          "[{\"id\":265,\"name\":\"user265\",\"ok\":true,\"score\":65.25}]",
          "{\"a\":[265,266],\"b\":\"text265\",\"c\":null}",
          "[{\"k\":\"v\\t265\"},{\"n\":-265.5e-1}]",
          "[{\"id\":268,\"name\":\"user268\",\"ok\":false,\"score\":68.25}]",
          "{\"a\":[268,269],\"b\":\"text268\",\"c\":null}",
          "[{\"k\":\"v\\t268\"},{\"n\":-268.5e-1}]",
          "[{\"id\":271,\"name\":\"user271\",\"ok\":true,\"score\":71.25}]",
          "{\"a\":[271,272],\"b\":\"text271\",\"c\":null}",
          "[{\"k\":\"v\\t271\"},{\"n\":-271.5e-1}]",
          "[{\"id\":274,\"name\":\"user274\",\"ok\":false,\"score\":74.25}]",
          "{\"a\":[274,275],\"b\":\"text274\",\"c\":null}",
          "[{\"k\":\"v\\t274\"},{\"n\":-274.5e-1}]",
          "[{\"id\":277,\"name\":\"user277\",\"ok\":true,\"score\":77.25}]",
          "{\"a\":[277,278],\"b\":\"text277\",\"c\":null}",
          "[{\"k\":\"v\\t277\"},{\"n\":-277.5e-1}]",
          "[{\"id\":280,\"name\":\"user280\",\"ok\":false,\"score\":80.25}]",
          "{\"a\":[280,281],\"b\":\"text280\",\"c\":null}",
          "[{\"k\":\"v\\t280\"},{\"n\":-280.5e-1}]",
          "[{\"id\":283,\"name\":\"user283\",\"ok\":true,\"score\":83.25}]",
          "{\"a\":[283,284],\"b\":\"text283\",\"c\":null}",
          "[{\"k\":\"v\\t283\"},{\"n\":-283.5e-1}]",
          "[{\"id\":286,\"name\":\"user286\",\"ok\":false,\"score\":86.25}]",
          "{\"a\":[286,287],\"b\":\"text286\",\"c\":null}",
          "[{\"k\":\"v\\t286\"},{\"n\":-286.5e-1}]",
          "[{\"id\":289,\"name\":\"user289\",\"ok\":true,\"score\":89.25}]",
          "{\"a\":[289,290],\"b\":\"text289\",\"c\":null}",
          "[{\"k\":\"v\\t289\"},{\"n\":-289.5e-1}]",
          "[{\"id\":292,\"name\":\"user292\",\"ok\":false,\"score\":92.25}]",
          "{\"a\":[292,293],\"b\":\"text292\",\"c\":null}",
          "[{\"k\":\"v\\t292\"},{\"n\":-292.5e-1}]",
          "[{\"id\":295,\"name\":\"user295\",\"ok\":true,\"score\":95.25}]",
          "{\"a\":[295,296],\"b\":\"text295\",\"c\":null}",
          "[{\"k\":\"v\\t295\"},{\"n\":-295.5e-1}]",
          "[{\"id\":298,\"name\":\"user298\",\"ok\":false,\"score\":98.25}]",
          "{\"a\":[298,299],\"b\":\"text298\",\"c\":null}",
          "[{\"k\":\"v\\t298\"},{\"n\":-298.5e-1}]",
          "[{\"id\":301,\"name\":\"user301\",\"ok\":true,\"score\":1.25}]",
          "{\"a\":[301,302],\"b\":\"text301\",\"c\":null}",
          "[{\"k\":\"v\\t301\"},{\"n\":-301.5e-1}]",
          "[{\"id\":304,\"name\":\"user304\",\"ok\":false,\"score\":4.25}]",
          "{\"a\":[304,305],\"b\":\"text304\",\"c\":null}",
          "[{\"k\":\"v\\t304\"},{\"n\":-304.5e-1}]",
          "[{\"id\":307,\"name\":\"user307\",\"ok\":true,\"score\":7.25}]",
          "{\"a\":[307,308],\"b\":\"text307\",\"c\":null}",
          "[{\"k\":\"v\\t307\"},{\"n\":-307.5e-1}]",
          "[{\"id\":310,\"name\":\"user310\",\"ok\":false,\"score\":10.25}]",
          "{\"a\":[310,311],\"b\":\"text310\",\"c\":null}",
          "[{\"k\":\"v\\t310\"},{\"n\":-310.5e-1}]",
          "[{\"id\":313,\"name\":\"user313\",\"ok\":true,\"score\":13.25}]",
          "{\"a\":[313,314],\"b\":\"text313\",\"c\":null}",
          "[{\"k\":\"v\\t313\"},{\"n\":-313.5e-1}]",
          "[{\"id\":316,\"name\":\"user316\",\"ok\":false,\"score\":16.25}]",
          "{\"a\":[316,317],\"b\":\"text316\",\"c\":null}",
          "[{\"k\":\"v\\t316\"},{\"n\":-316.5e-1}]",
          "[{\"id\":319,\"name\":\"user319\",\"ok\":true,\"score\":19.25}]",
          "{\"a\":[319,320],\"b\":\"text319\",\"c\":null}",
          "[{\"k\":\"v\\t319\"},{\"n\":-319.5e-1}]",
          "[{\"id\":322,\"name\":\"user322\",\"ok\":false,\"score\":22.25}]",
          "{\"a\":[322,323],\"b\":\"text322\",\"c\":null}",
          "[{\"k\":\"v\\t322\"},{\"n\":-322.5e-1}]",
          "[{\"id\":325,\"name\":\"user325\",\"ok\":true,\"score\":25.25}]",
          "{\"a\":[325,326],\"b\":\"text325\",\"c\":null}",
          "[{\"k\":\"v\\t325\"},{\"n\":-325.5e-1}]",
          "[{\"id\":328,\"name\":\"user328\",\"ok\":false,\"score\":28.25}]",
          "{\"a\":[328,329],\"b\":\"text328\",\"c\":null}",
          "[{\"k\":\"v\\t328\"},{\"n\":-328.5e-1}]",
          "[{\"id\":331,\"name\":\"user331\",\"ok\":true,\"score\":31.25}]",
          "{\"a\":[331,332],\"b\":\"text331\",\"c\":null}",
          "[{\"k\":\"v\\t331\"},{\"n\":-331.5e-1}]",
          "[{\"id\":334,\"name\":\"user334\",\"ok\":false,\"score\":34.25}]",
          "{\"a\":[334,335],\"b\":\"text334\",\"c\":null}",
          "[{\"k\":\"v\\t334\"},{\"n\":-334.5e-1}]",
          "[{\"id\":337,\"name\":\"user337\",\"ok\":true,\"score\":37.25}]",
          "{\"a\":[337,338],\"b\":\"text337\",\"c\":null}",
          "[{\"k\":\"v\\t337\"},{\"n\":-337.5e-1}]",
          "[{\"id\":340,\"name\":\"user340\",\"ok\":false,\"score\":40.25}]",
          "{\"a\":[340,341],\"b\":\"text340\",\"c\":null}",
          "[{\"k\":\"v\\t340\"},{\"n\":-340.5e-1}]",
          "[{\"id\":343,\"name\":\"user343\",\"ok\":true,\"score\":43.25}]",
          "{\"a\":[343,344],\"b\":\"text343\",\"c\":null}",
          "[{\"k\":\"v\\t343\"},{\"n\":-343.5e-1}]",
          "[{\"id\":346,\"name\":\"user346\",\"ok\":false,\"score\":46.25}]",
          "{\"a\":[346,347],\"b\":\"text346\",\"c\":null}",
          "[{\"k\":\"v\\t346\"},{\"n\":-346.5e-1}]",
          "[{\"id\":349,\"name\":\"user349\",\"ok\":true,\"score\":49.25}]",
          "{\"a\":[349,350],\"b\":\"text349\",\"c\":null}",
          "[{\"k\":\"v\\t349\"},{\"n\":-349.5e-1}]",
          "[{\"id\":352,\"name\":\"user352\",\"ok\":false,\"score\":52.25}]",
          "{\"a\":[352,353],\"b\":\"text352\",\"c\":null}",
          "[{\"k\":\"v\\t352\"},{\"n\":-352.5e-1}]",
          "[{\"id\":355,\"name\":\"user355\",\"ok\":true,\"score\":55.25}]",
          "{\"a\":[355,356],\"b\":\"text355\",\"c\":null}",
          "[{\"k\":\"v\\t355\"},{\"n\":-355.5e-1}]",
          "[{\"id\":358,\"name\":\"user358\",\"ok\":false,\"score\":58.25}]",
          "{\"a\":[358,359],\"b\":\"text358\",\"c\":null}",
          "[{\"k\":\"v\\t358\"},{\"n\":-358.5e-1}]",
          "[{\"id\":361,\"name\":\"user361\",\"ok\":true,\"score\":61.25}]",
          "{\"a\":[361,362],\"b\":\"text361\",\"c\":null}",
          "[{\"k\":\"v\\t361\"},{\"n\":-361.5e-1}]",
          "[{\"id\":364,\"name\":\"user364\",\"ok\":false,\"score\":64.25}]",
          "{\"a\":[364,365],\"b\":\"text364\",\"c\":null}",
          "[{\"k\":\"v\\t364\"},{\"n\":-364.5e-1}]",
          "[{\"id\":367,\"name\":\"user367\",\"ok\":true,\"score\":67.25}]",
          "{\"a\":[367,368],\"b\":\"text367\",\"c\":null}",
          "[{\"k\":\"v\\t367\"},{\"n\":-367.5e-1}]",
          "[{\"id\":370,\"name\":\"user370\",\"ok\":false,\"score\":70.25}]",
          "{\"a\":[370,371],\"b\":\"text370\",\"c\":null}",
          "[{\"k\":\"v\\t370\"},{\"n\":-370.5e-1}]",
          "[{\"id\":373,\"name\":\"user373\",\"ok\":true,\"score\":73.25}]",
          "{\"a\":[373,374],\"b\":\"text373\",\"c\":null}",
          "[{\"k\":\"v\\t373\"},{\"n\":-373.5e-1}]",
          "[{\"id\":376,\"name\":\"user376\",\"ok\":false,\"score\":76.25}]",
          "{\"a\":[376,377],\"b\":\"text376\",\"c\":null}",
          "[{\"k\":\"v\\t376\"},{\"n\":-376.5e-1}]",
          "[{\"id\":379,\"name\":\"user379\",\"ok\":true,\"score\":79.25}]",
          "{\"a\":[379,380],\"b\":\"text379\",\"c\":null}",
          "[{\"k\":\"v\\t379\"},{\"n\":-379.5e-1}]",
          "[{\"id\":382,\"name\":\"user382\",\"ok\":false,\"score\":82.25}]",
          "{\"a\":[382,383],\"b\":\"text382\",\"c\":null}",
          "[{\"k\":\"v\\t382\"},{\"n\":-382.5e-1}]",
          "[{\"id\":385,\"name\":\"user385\",\"ok\":true,\"score\":85.25}]",
          "{\"a\":[385,386],\"b\":\"text385\",\"c\":null}",
          "[{\"k\":\"v\\t385\"},{\"n\":-385.5e-1}]",
          "[{\"id\":388,\"name\":\"user388\",\"ok\":false,\"score\":88.25}]",
          "{\"a\":[388,389],\"b\":\"text388\",\"c\":null}",
          "[{\"k\":\"v\\t388\"},{\"n\":-388.5e-1}]",
          "[{\"id\":391,\"name\":\"user391\",\"ok\":true,\"score\":91.25}]",
          "{\"a\":[391,392],\"b\":\"text391\",\"c\":null}",
          "[{\"k\":\"v\\t391\"},{\"n\":-391.5e-1}]",
          "[{\"id\":394,\"name\":\"user394\",\"ok\":false,\"score\":94.25}]",
          "{\"a\":[394,395],\"b\":\"text394\",\"c\":null}",
          "[{\"k\":\"v\\t394\"},{\"n\":-394.5e-1}]",
          "[{\"id\":397,\"name\":\"user397\",\"ok\":true,\"score\":97.25}]",
          "{\"a\":[397,398],\"b\":\"text397\",\"c\":null}",
          "[{\"k\":\"v\\t397\"},{\"n\":-397.5e-1}]",
          "[{\"id\":400,\"name\":\"user400\",\"ok\":false,\"score\":0.25}]",
          "{\"a\":[400,401],\"b\":\"text400\",\"c\":null}",
          "[{\"k\":\"v\\t400\"},{\"n\":-400.5e-1}]",
          "[{\"id\":403,\"name\":\"user403\",\"ok\":true,\"score\":3.25}]",
          "{\"a\":[403,404],\"b\":\"text403\",\"c\":null}",
          "[{\"k\":\"v\\t403\"},{\"n\":-403.5e-1}]",
          "[{\"id\":406,\"name\":\"user406\",\"ok\":false,\"score\":6.25}]",
          "{\"a\":[406,407],\"b\":\"text406\",\"c\":null}",
          "[{\"k\":\"v\\t406\"},{\"n\":-406.5e-1}]",
          "[{\"id\":409,\"name\":\"user409\",\"ok\":true,\"score\":9.25}]",
          "{\"a\":[409,410],\"b\":\"text409\",\"c\":null}",
          "[{\"k\":\"v\\t409\"},{\"n\":-409.5e-1}]",
          "[{\"id\":412,\"name\":\"user412\",\"ok\":false,\"score\":12.25}]",
          "{\"a\":[412,413],\"b\":\"text412\",\"c\":null}",
          "[{\"k\":\"v\\t412\"},{\"n\":-412.5e-1}]",
          "[{\"id\":415,\"name\":\"user415\",\"ok\":true,\"score\":15.25}]",
          "{\"a\":[415,416],\"b\":\"text415\",\"c\":null}",
          "[{\"k\":\"v\\t415\"},{\"n\":-415.5e-1}]",
          "[{\"id\":418,\"name\":\"user418\",\"ok\":false,\"score\":18.25}]",
          "{\"a\":[418,419],\"b\":\"text418\",\"c\":null}",
          "[{\"k\":\"v\\t418\"},{\"n\":-418.5e-1}]",
          "[{\"id\":421,\"name\":\"user421\",\"ok\":true,\"score\":21.25}]",
          "{\"a\":[421,422],\"b\":\"text421\",\"c\":null}",
          "[{\"k\":\"v\\t421\"},{\"n\":-421.5e-1}]",
          "[{\"id\":424,\"name\":\"user424\",\"ok\":false,\"score\":24.25}]",
          "{\"a\":[424,425],\"b\":\"text424\",\"c\":null}",
          "[{\"k\":\"v\\t424\"},{\"n\":-424.5e-1}]",
          "[{\"id\":427,\"name\":\"user427\",\"ok\":true,\"score\":27.25}]",
          "{\"a\":[427,428],\"b\":\"text427\",\"c\":null}",
          "[{\"k\":\"v\\t427\"},{\"n\":-427.5e-1}]",
          "[{\"id\":430,\"name\":\"user430\",\"ok\":false,\"score\":30.25}]",
          "{\"a\":[430,431],\"b\":\"text430\",\"c\":null}",
          "[{\"k\":\"v\\t430\"},{\"n\":-430.5e-1}]",
          "[{\"id\":433,\"name\":\"user433\",\"ok\":true,\"score\":33.25}]",
          "{\"a\":[433,434],\"b\":\"text433\",\"c\":null}",
          "[{\"k\":\"v\\t433\"},{\"n\":-433.5e-1}]",
          "[{\"id\":436,\"name\":\"user436\",\"ok\":false,\"score\":36.25}]",
          "{\"a\":[436,437],\"b\":\"text436\",\"c\":null}",
          "[{\"k\":\"v\\t436\"},{\"n\":-436.5e-1}]",
          "[{\"id\":439,\"name\":\"user439\",\"ok\":true,\"score\":39.25}]",
          "{\"a\":[439,440],\"b\":\"text439\",\"c\":null}",
          "[{\"k\":\"v\\t439\"},{\"n\":-439.5e-1}]",
          "[{\"id\":442,\"name\":\"user442\",\"ok\":false,\"score\":42.25}]",
          "{\"a\":[442,443],\"b\":\"text442\",\"c\":null}",
          "[{\"k\":\"v\\t442\"},{\"n\":-442.5e-1}]",
          "[{\"id\":445,\"name\":\"user445\",\"ok\":true,\"score\":45.25}]",
          "{\"a\":[445,446],\"b\":\"text445\",\"c\":null}",
          "[{\"k\":\"v\\t445\"},{\"n\":-445.5e-1}]",
          "[{\"id\":448,\"name\":\"user448\",\"ok\":false,\"score\":48.25}]",
          "{\"a\":[448,449],\"b\":\"text448\",\"c\":null}",
          "[{\"k\":\"v\\t448\"},{\"n\":-448.5e-1}]",
          "[{\"id\":451,\"name\":\"user451\",\"ok\":true,\"score\":51.25}]",
          "{\"a\":[451,452],\"b\":\"text451\",\"c\":null}",
          "[{\"k\":\"v\\t451\"},{\"n\":-451.5e-1}]",
          "[{\"id\":454,\"name\":\"user454\",\"ok\":false,\"score\":54.25}]",
          "{\"a\":[454,455],\"b\":\"text454\",\"c\":null}",
          "[{\"k\":\"v\\t454\"},{\"n\":-454.5e-1}]",
          "[{\"id\":457,\"name\":\"user457\",\"ok\":true,\"score\":57.25}]",
          "{\"a\":[457,458],\"b\":\"text457\",\"c\":null}",
          "[{\"k\":\"v\\t457\"},{\"n\":-457.5e-1}]",
          "[{\"id\":460,\"name\":\"user460\",\"ok\":false,\"score\":60.25}]",
          "{\"a\":[460,461],\"b\":\"text460\",\"c\":null}",
          "[{\"k\":\"v\\t460\"},{\"n\":-460.5e-1}]",
          "[{\"id\":463,\"name\":\"user463\",\"ok\":true,\"score\":63.25}]",
          "{\"a\":[463,464],\"b\":\"text463\",\"c\":null}",
          "[{\"k\":\"v\\t463\"},{\"n\":-463.5e-1}]",
          "[{\"id\":466,\"name\":\"user466\",\"ok\":false,\"score\":66.25}]",
          "{\"a\":[466,467],\"b\":\"text466\",\"c\":null}",
          "[{\"k\":\"v\\t466\"},{\"n\":-466.5e-1}]",
          "[{\"id\":469,\"name\":\"user469\",\"ok\":true,\"score\":69.25}]",
          "{\"a\":[469,470],\"b\":\"text469\",\"c\":null}",
          "[{\"k\":\"v\\t469\"},{\"n\":-469.5e-1}]",
          "[{\"id\":472,\"name\":\"user472\",\"ok\":false,\"score\":72.25}]",
          "{\"a\":[472,473],\"b\":\"text472\",\"c\":null}",
          "[{\"k\":\"v\\t472\"},{\"n\":-472.5e-1}]",
          "[{\"id\":475,\"name\":\"user475\",\"ok\":true,\"score\":75.25}]",
          "{\"a\":[475,476],\"b\":\"text475\",\"c\":null}",
          "[{\"k\":\"v\\t475\"},{\"n\":-475.5e-1}]",
          "[{\"id\":478,\"name\":\"user478\",\"ok\":false,\"score\":78.25}]",
          "{\"a\":[478,479],\"b\":\"text478\",\"c\":null}",
          "[{\"k\":\"v\\t478\"},{\"n\":-478.5e-1}]",
          "[{\"id\":481,\"name\":\"user481\",\"ok\":true,\"score\":81.25}]",
          "{\"a\":[481,482],\"b\":\"text481\",\"c\":null}",
          "[{\"k\":\"v\\t481\"},{\"n\":-481.5e-1}]",
          "[{\"id\":484,\"name\":\"user484\",\"ok\":false,\"score\":84.25}]",
          "{\"a\":[484,485],\"b\":\"text484\",\"c\":null}",
          "[{\"k\":\"v\\t484\"},{\"n\":-484.5e-1}]",
          "[{\"id\":487,\"name\":\"user487\",\"ok\":true,\"score\":87.25}]",
          "{\"a\":[487,488],\"b\":\"text487\",\"c\":null}",
          "[{\"k\":\"v\\t487\"},{\"n\":-487.5e-1}]",
          "[{\"id\":490,\"name\":\"user490\",\"ok\":false,\"score\":90.25}]",
          "{\"a\":[490,491],\"b\":\"text490\",\"c\":null}",
          "[{\"k\":\"v\\t490\"},{\"n\":-490.5e-1}]",
          "[{\"id\":493,\"name\":\"user493\",\"ok\":true,\"score\":93.25}]",
          "{\"a\":[493,494],\"b\":\"text493\",\"c\":null}",
          "[{\"k\":\"v\\t493\"},{\"n\":-493.5e-1}]",
          "[{\"id\":496,\"name\":\"user496\",\"ok\":false,\"score\":96.25}]",
          "{\"a\":[496,497],\"b\":\"text496\",\"c\":null}",
          "[{\"k\":\"v\\t496\"},{\"n\":-496.5e-1}]",
          "[{\"id\":499,\"name\":\"user499\",\"ok\":true,\"score\":99.25}]",
          "{\"a\":[499,500],\"b\":\"text499\",\"c\":null}",
          "[{\"k\":\"v\\t499\"},{\"n\":-499.5e-1}]",
          "[{\"id\":502,\"name\":\"user502\",\"ok\":false,\"score\":2.25}]",
          "{\"a\":[502,503],\"b\":\"text502\",\"c\":null}",
          "[{\"k\":\"v\\t502\"},{\"n\":-502.5e-1}]",
          "[{\"id\":505,\"name\":\"user505\",\"ok\":true,\"score\":5.25}]",
          "{\"a\":[505,506],\"b\":\"text505\",\"c\":null}",
          "[{\"k\":\"v\\t505\"},{\"n\":-505.5e-1}]",
          "[{\"id\":508,\"name\":\"user508\",\"ok\":false,\"score\":8.25}]",
          "{\"a\":[508,509],\"b\":\"text508\",\"c\":null}",
          "[{\"k\":\"v\\t508\"},{\"n\":-508.5e-1}]",
          "[{\"id\":511,\"name\":\"user511\",\"ok\":true,\"score\":11.25}]",
          "{\"a\":[511,512],\"b\":\"text511\",\"c\":null}",
          "[{\"k\":\"v\\t511\"},{\"n\":-511.5e-1}]",
          "[{\"id\":514,\"name\":\"user514\",\"ok\":false,\"score\":14.25}]",
          "{\"a\":[514,515],\"b\":\"text514\",\"c\":null}",
          "[{\"k\":\"v\\t514\"},{\"n\":-514.5e-1}]",
          "[{\"id\":517,\"name\":\"user517\",\"ok\":true,\"score\":17.25}]",
          "{\"a\":[517,518],\"b\":\"text517\",\"c\":null}",
          "[{\"k\":\"v\\t517\"},{\"n\":-517.5e-1}]",
          "[{\"id\":520,\"name\":\"user520\",\"ok\":false,\"score\":20.25}]",
          "{\"a\":[520,521],\"b\":\"text520\",\"c\":null}",
          "[{\"k\":\"v\\t520\"},{\"n\":-520.5e-1}]",
          "[{\"id\":523,\"name\":\"user523\",\"ok\":true,\"score\":23.25}]",
          "{\"a\":[523,524],\"b\":\"text523\",\"c\":null}",
          "[{\"k\":\"v\\t523\"},{\"n\":-523.5e-1}]",
          "[{\"id\":526,\"name\":\"user526\",\"ok\":false,\"score\":26.25}]",
          "{\"a\":[526,527],\"b\":\"text526\",\"c\":null}",
          "[{\"k\":\"v\\t526\"},{\"n\":-526.5e-1}]",
          "[{\"id\":529,\"name\":\"user529\",\"ok\":true,\"score\":29.25}]",
          "{\"a\":[529,530],\"b\":\"text529\",\"c\":null}",
          "[{\"k\":\"v\\t529\"},{\"n\":-529.5e-1}]",
          "[{\"id\":532,\"name\":\"user532\",\"ok\":false,\"score\":32.25}]",
          "{\"a\":[532,533],\"b\":\"text532\",\"c\":null}",
          "[{\"k\":\"v\\t532\"},{\"n\":-532.5e-1}]",
          "[{\"id\":535,\"name\":\"user535\",\"ok\":true,\"score\":35.25}]",
          "{\"a\":[535,536],\"b\":\"text535\",\"c\":null}",
          "[{\"k\":\"v\\t535\"},{\"n\":-535.5e-1}]",
          "[{\"id\":538,\"name\":\"user538\",\"ok\":false,\"score\":38.25}]",
          "{\"a\":[538,539],\"b\":\"text538\",\"c\":null}",
          "[{\"k\":\"v\\t538\"},{\"n\":-538.5e-1}]",
          "[{\"id\":541,\"name\":\"user541\",\"ok\":true,\"score\":41.25}]",
          "{\"a\":[541,542],\"b\":\"text541\",\"c\":null}",
          "[{\"k\":\"v\\t541\"},{\"n\":-541.5e-1}]",
          "[{\"id\":544,\"name\":\"user544\",\"ok\":false,\"score\":44.25}]",
          "{\"a\":[544,545],\"b\":\"text544\",\"c\":null}",
          "[{\"k\":\"v\\t544\"},{\"n\":-544.5e-1}]",
          "[{\"id\":547,\"name\":\"user547\",\"ok\":true,\"score\":47.25}]",
          "{\"a\":[547,548],\"b\":\"text547\",\"c\":null}",
          "[{\"k\":\"v\\t547\"},{\"n\":-547.5e-1}]",
          "[{\"id\":550,\"name\":\"user550\",\"ok\":false,\"score\":50.25}]",
          "{\"a\":[550,551],\"b\":\"text550\",\"c\":null}",
          "[{\"k\":\"v\\t550\"},{\"n\":-550.5e-1}]",
          "[{\"id\":553,\"name\":\"user553\",\"ok\":true,\"score\":53.25}]",
          "{\"a\":[553,554],\"b\":\"text553\",\"c\":null}",
          "[{\"k\":\"v\\t553\"},{\"n\":-553.5e-1}]",
          "[{\"id\":556,\"name\":\"user556\",\"ok\":false,\"score\":56.25}]",
          "{\"a\":[556,557],\"b\":\"text556\",\"c\":null}",
          "[{\"k\":\"v\\t556\"},{\"n\":-556.5e-1}]",
          "[{\"id\":559,\"name\":\"user559\",\"ok\":true,\"score\":59.25}]",
          "{\"a\":[559,560],\"b\":\"text559\",\"c\":null}",
          "[{\"k\":\"v\\t559\"},{\"n\":-559.5e-1}]",
          "[{\"id\":562,\"name\":\"user562\",\"ok\":false,\"score\":62.25}]",
          "{\"a\":[562,563],\"b\":\"text562\",\"c\":null}",
          "[{\"k\":\"v\\t562\"},{\"n\":-562.5e-1}]",
          "[{\"id\":565,\"name\":\"user565\",\"ok\":true,\"score\":65.25}]",
          "{\"a\":[565,566],\"b\":\"text565\",\"c\":null}",
          "[{\"k\":\"v\\t565\"},{\"n\":-565.5e-1}]",
          "[{\"id\":568,\"name\":\"user568\",\"ok\":false,\"score\":68.25}]",
          "{\"a\":[568,569],\"b\":\"text568\",\"c\":null}",
          "[{\"k\":\"v\\t568\"},{\"n\":-568.5e-1}]",
          "[{\"id\":571,\"name\":\"user571\",\"ok\":true,\"score\":71.25}]",
          "{\"a\":[571,572],\"b\":\"text571\",\"c\":null}",
          "[{\"k\":\"v\\t571\"},{\"n\":-571.5e-1}]",
          "[{\"id\":574,\"name\":\"user574\",\"ok\":false,\"score\":74.25}]",
          "{\"a\":[574,575],\"b\":\"text574\",\"c\":null}",
          "[{\"k\":\"v\\t574\"},{\"n\":-574.5e-1}]",
          "[{\"id\":577,\"name\":\"user577\",\"ok\":true,\"score\":77.25}]",
          "{\"a\":[577,578],\"b\":\"text577\",\"c\":null}",
          "[{\"k\":\"v\\t577\"},{\"n\":-577.5e-1}]",
          "[{\"id\":580,\"name\":\"user580\",\"ok\":false,\"score\":80.25}]",
          "{\"a\":[580,581],\"b\":\"text580\",\"c\":null}",
          "[{\"k\":\"v\\t580\"},{\"n\":-580.5e-1}]",
          "[{\"id\":583,\"name\":\"user583\",\"ok\":true,\"score\":83.25}]",
          "{\"a\":[583,584],\"b\":\"text583\",\"c\":null}",
          "[{\"k\":\"v\\t583\"},{\"n\":-583.5e-1}]",
          "[{\"id\":586,\"name\":\"user586\",\"ok\":false,\"score\":86.25}]",
          "{\"a\":[586,587],\"b\":\"text586\",\"c\":null}",
          "[{\"k\":\"v\\t586\"},{\"n\":-586.5e-1}]",
          "[{\"id\":589,\"name\":\"user589\",\"ok\":true,\"score\":89.25}]",
          "{\"a\":[589,590],\"b\":\"text589\",\"c\":null}",
          "[{\"k\":\"v\\t589\"},{\"n\":-589.5e-1}]",
          "[{\"id\":592,\"name\":\"user592\",\"ok\":false,\"score\":92.25}]",
          "{\"a\":[592,593],\"b\":\"text592\",\"c\":null}",
          "[{\"k\":\"v\\t592\"},{\"n\":-592.5e-1}]",
          "[{\"id\":595,\"name\":\"user595\",\"ok\":true,\"score\":95.25}]",
          "{\"a\":[595,596],\"b\":\"text595\",\"c\":null}",
          "[{\"k\":\"v\\t595\"},{\"n\":-595.5e-1}]",
          "[{\"id\":598,\"name\":\"user598\",\"ok\":false,\"score\":98.25}]",
          "{\"a\":[598,599],\"b\":\"text598\",\"c\":null}",
          "[{\"k\":\"v\\t598\"},{\"n\":-598.5e-1}]",
          "[{\"id\":601,\"name\":\"user601\",\"ok\":true,\"score\":1.25}]",
          "{\"a\":[601,602],\"b\":\"text601\",\"c\":null}",
          "[{\"k\":\"v\\t601\"},{\"n\":-601.5e-1}]",
          "[{\"id\":604,\"name\":\"user604\",\"ok\":false,\"score\":4.25}]",
          "{\"a\":[604,605],\"b\":\"text604\",\"c\":null}",
          "[{\"k\":\"v\\t604\"},{\"n\":-604.5e-1}]",
          "[{\"id\":607,\"name\":\"user607\",\"ok\":true,\"score\":7.25}]",
          "{\"a\":[607,608],\"b\":\"text607\",\"c\":null}",
          "[{\"k\":\"v\\t607\"},{\"n\":-607.5e-1}]",
          "[{\"id\":610,\"name\":\"user610\",\"ok\":false,\"score\":10.25}]",
          "{\"a\":[610,611],\"b\":\"text610\",\"c\":null}",
          "[{\"k\":\"v\\t610\"},{\"n\":-610.5e-1}]",
          "[{\"id\":613,\"name\":\"user613\",\"ok\":true,\"score\":13.25}]",
          "{\"a\":[613,614],\"b\":\"text613\",\"c\":null}",
          "[{\"k\":\"v\\t613\"},{\"n\":-613.5e-1}]",
          "[{\"id\":616,\"name\":\"user616\",\"ok\":false,\"score\":16.25}]",
          "{\"a\":[616,617],\"b\":\"text616\",\"c\":null}",
          "[{\"k\":\"v\\t616\"},{\"n\":-616.5e-1}]",
          "[{\"id\":619,\"name\":\"user619\",\"ok\":true,\"score\":19.25}]",
          "{\"a\":[619,620],\"b\":\"text619\",\"c\":null}",
          "[{\"k\":\"v\\t619\"},{\"n\":-619.5e-1}]",
          "[{\"id\":622,\"name\":\"user622\",\"ok\":false,\"score\":22.25}]",
          "{\"a\":[622,623],\"b\":\"text622\",\"c\":null}",
          "[{\"k\":\"v\\t622\"},{\"n\":-622.5e-1}]",
          "[{\"id\":625,\"name\":\"user625\",\"ok\":true,\"score\":25.25}]",
          "{\"a\":[625,626],\"b\":\"text625\",\"c\":null}",
          "[{\"k\":\"v\\t625\"},{\"n\":-625.5e-1}]",
          "[{\"id\":628,\"name\":\"user628\",\"ok\":false,\"score\":28.25}]",
          "{\"a\":[628,629],\"b\":\"text628\",\"c\":null}",
          "[{\"k\":\"v\\t628\"},{\"n\":-628.5e-1}]",
          "[{\"id\":631,\"name\":\"user631\",\"ok\":true,\"score\":31.25}]",
          "{\"a\":[631,632],\"b\":\"text631\",\"c\":null}",
          "[{\"k\":\"v\\t631\"},{\"n\":-631.5e-1}]",
          "[{\"id\":634,\"name\":\"user634\",\"ok\":false,\"score\":34.25}]",
          "{\"a\":[634,635],\"b\":\"text634\",\"c\":null}",
          "[{\"k\":\"v\\t634\"},{\"n\":-634.5e-1}]",
          "[{\"id\":637,\"name\":\"user637\",\"ok\":true,\"score\":37.25}]",
          "{\"a\":[637,638],\"b\":\"text637\",\"c\":null}",
          "[{\"k\":\"v\\t637\"},{\"n\":-637.5e-1}]",
          "[{\"id\":640,\"name\":\"user640\",\"ok\":false,\"score\":40.25}]",
          "{\"a\":[640,641],\"b\":\"text640\",\"c\":null}",
          "[{\"k\":\"v\\t640\"},{\"n\":-640.5e-1}]",
          "[{\"id\":643,\"name\":\"user643\",\"ok\":true,\"score\":43.25}]",
          "{\"a\":[643,644],\"b\":\"text643\",\"c\":null}",
          "[{\"k\":\"v\\t643\"},{\"n\":-643.5e-1}]",
          "[{\"id\":646,\"name\":\"user646\",\"ok\":false,\"score\":46.25}]",
          "{\"a\":[646,647],\"b\":\"text646\",\"c\":null}",
          "[{\"k\":\"v\\t646\"},{\"n\":-646.5e-1}]",
          "[{\"id\":649,\"name\":\"user649\",\"ok\":true,\"score\":49.25}]",
          "{\"a\":[649,650],\"b\":\"text649\",\"c\":null}",
          "[{\"k\":\"v\\t649\"},{\"n\":-649.5e-1}]",
          "[{\"id\":652,\"name\":\"user652\",\"ok\":false,\"score\":52.25}]",
          "{\"a\":[652,653],\"b\":\"text652\",\"c\":null}",
          "[{\"k\":\"v\\t652\"},{\"n\":-652.5e-1}]",
          "[{\"id\":655,\"name\":\"user655\",\"ok\":true,\"score\":55.25}]",
          "{\"a\":[655,656],\"b\":\"text655\",\"c\":null}",
          "[{\"k\":\"v\\t655\"},{\"n\":-655.5e-1}]",
          "[{\"id\":658,\"name\":\"user658\",\"ok\":false,\"score\":58.25}]",
          "{\"a\":[658,659],\"b\":\"text658\",\"c\":null}",
          "[{\"k\":\"v\\t658\"},{\"n\":-658.5e-1}]",
          "[{\"id\":661,\"name\":\"user661\",\"ok\":true,\"score\":61.25}]",
          "{\"a\":[661,662],\"b\":\"text661\",\"c\":null}",
          "[{\"k\":\"v\\t661\"},{\"n\":-661.5e-1}]",
          "[{\"id\":664,\"name\":\"user664\",\"ok\":false,\"score\":64.25}]",
          "{\"a\":[664,665],\"b\":\"text664\",\"c\":null}",
          "[{\"k\":\"v\\t664\"},{\"n\":-664.5e-1}]",
          "[{\"id\":667,\"name\":\"user667\",\"ok\":true,\"score\":67.25}]",
          "{\"a\":[667,668],\"b\":\"text667\",\"c\":null}",
          "[{\"k\":\"v\\t667\"},{\"n\":-667.5e-1}]",
          "[{\"id\":670,\"name\":\"user670\",\"ok\":false,\"score\":70.25}]",
          "{\"a\":[670,671],\"b\":\"text670\",\"c\":null}",
          "[{\"k\":\"v\\t670\"},{\"n\":-670.5e-1}]",
          "[{\"id\":673,\"name\":\"user673\",\"ok\":true,\"score\":73.25}]",
          "{\"a\":[673,674],\"b\":\"text673\",\"c\":null}",
          "[{\"k\":\"v\\t673\"},{\"n\":-673.5e-1}]",
          "[{\"id\":676,\"name\":\"user676\",\"ok\":false,\"score\":76.25}]",
          "{\"a\":[676,677],\"b\":\"text676\",\"c\":null}",
          "[{\"k\":\"v\\t676\"},{\"n\":-676.5e-1}]",
          "[{\"id\":679,\"name\":\"user679\",\"ok\":true,\"score\":79.25}]",
          "{\"a\":[679,680],\"b\":\"text679\",\"c\":null}",
          "[{\"k\":\"v\\t679\"},{\"n\":-679.5e-1}]",
          "[{\"id\":682,\"name\":\"user682\",\"ok\":false,\"score\":82.25}]",
          "{\"a\":[682,683],\"b\":\"text682\",\"c\":null}",
          "[{\"k\":\"v\\t682\"},{\"n\":-682.5e-1}]",
          "[{\"id\":685,\"name\":\"user685\",\"ok\":true,\"score\":85.25}]",
          "{\"a\":[685,686],\"b\":\"text685\",\"c\":null}",
          "[{\"k\":\"v\\t685\"},{\"n\":-685.5e-1}]",
          "[{\"id\":688,\"name\":\"user688\",\"ok\":false,\"score\":88.25}]",
          "{\"a\":[688,689],\"b\":\"text688\",\"c\":null}",
          "[{\"k\":\"v\\t688\"},{\"n\":-688.5e-1}]",
          "[{\"id\":691,\"name\":\"user691\",\"ok\":true,\"score\":91.25}]",
          "{\"a\":[691,692],\"b\":\"text691\",\"c\":null}",
          "[{\"k\":\"v\\t691\"},{\"n\":-691.5e-1}]",
          "[{\"id\":694,\"name\":\"user694\",\"ok\":false,\"score\":94.25}]",
          "{\"a\":[694,695],\"b\":\"text694\",\"c\":null}",
          "[{\"k\":\"v\\t694\"},{\"n\":-694.5e-1}]",
          "[{\"id\":697,\"name\":\"user697\",\"ok\":true,\"score\":97.25}]",
          "{\"a\":[697,698],\"b\":\"text697\",\"c\":null}",
          "[{\"k\":\"v\\t697\"},{\"n\":-697.5e-1}]",
          "[{\"id\":700,\"name\":\"user700\",\"ok\":false,\"score\":0.25}]",
          "{\"a\":[700,701],\"b\":\"text700\",\"c\":null}",
          "[{\"k\":\"v\\t700\"},{\"n\":-700.5e-1}]",
          "[{\"id\":703,\"name\":\"user703\",\"ok\":true,\"score\":3.25}]",
          "{\"a\":[703,704],\"b\":\"text703\",\"c\":null}",
          "[{\"k\":\"v\\t703\"},{\"n\":-703.5e-1}]",
          "[{\"id\":706,\"name\":\"user706\",\"ok\":false,\"score\":6.25}]",
          "{\"a\":[706,707],\"b\":\"text706\",\"c\":null}",
          "[{\"k\":\"v\\t706\"},{\"n\":-706.5e-1}]",
          "[{\"id\":709,\"name\":\"user709\",\"ok\":true,\"score\":9.25}]",
          "{\"a\":[709,710],\"b\":\"text709\",\"c\":null}",
          "[{\"k\":\"v\\t709\"},{\"n\":-709.5e-1}]",
          "[{\"id\":712,\"name\":\"user712\",\"ok\":false,\"score\":12.25}]",
          "{\"a\":[712,713],\"b\":\"text712\",\"c\":null}",
          "[{\"k\":\"v\\t712\"},{\"n\":-712.5e-1}]",
          "[{\"id\":715,\"name\":\"user715\",\"ok\":true,\"score\":15.25}]",
          "{\"a\":[715,716],\"b\":\"text715\",\"c\":null}",
          "[{\"k\":\"v\\t715\"},{\"n\":-715.5e-1}]",
          "[{\"id\":718,\"name\":\"user718\",\"ok\":false,\"score\":18.25}]",
          "{\"a\":[718,719],\"b\":\"text718\",\"c\":null}",
          "[{\"k\":\"v\\t718\"},{\"n\":-718.5e-1}]",
          "[{\"id\":721,\"name\":\"user721\",\"ok\":true,\"score\":21.25}]",
          "{\"a\":[721,722],\"b\":\"text721\",\"c\":null}",
          "[{\"k\":\"v\\t721\"},{\"n\":-721.5e-1}]",
          "[{\"id\":724,\"name\":\"user724\",\"ok\":false,\"score\":24.25}]",
          "{\"a\":[724,725],\"b\":\"text724\",\"c\":null}",
          "[{\"k\":\"v\\t724\"},{\"n\":-724.5e-1}]",
          "[{\"id\":727,\"name\":\"user727\",\"ok\":true,\"score\":27.25}]",
          "{\"a\":[727,728],\"b\":\"text727\",\"c\":null}",
          "[{\"k\":\"v\\t727\"},{\"n\":-727.5e-1}]",
          "[{\"id\":730,\"name\":\"user730\",\"ok\":false,\"score\":30.25}]",
          "{\"a\":[730,731],\"b\":\"text730\",\"c\":null}",
          "[{\"k\":\"v\\t730\"},{\"n\":-730.5e-1}]",
          "[{\"id\":733,\"name\":\"user733\",\"ok\":true,\"score\":33.25}]",
          "{\"a\":[733,734],\"b\":\"text733\",\"c\":null}",
          "[{\"k\":\"v\\t733\"},{\"n\":-733.5e-1}]",
          "[{\"id\":736,\"name\":\"user736\",\"ok\":false,\"score\":36.25}]",
          "{\"a\":[736,737],\"b\":\"text736\",\"c\":null}",
          "[{\"k\":\"v\\t736\"},{\"n\":-736.5e-1}]",
          "[{\"id\":739,\"name\":\"user739\",\"ok\":true,\"score\":39.25}]",
          "{\"a\":[739,740],\"b\":\"text739\",\"c\":null}",
          "[{\"k\":\"v\\t739\"},{\"n\":-739.5e-1}]",
          "[{\"id\":742,\"name\":\"user742\",\"ok\":false,\"score\":42.25}]",
          "{\"a\":[742,743],\"b\":\"text742\",\"c\":null}",
          "[{\"k\":\"v\\t742\"},{\"n\":-742.5e-1}]",
          "[{\"id\":745,\"name\":\"user745\",\"ok\":true,\"score\":45.25}]",
          "{\"a\":[745,746],\"b\":\"text745\",\"c\":null}",
          "[{\"k\":\"v\\t745\"},{\"n\":-745.5e-1}]",
          "[{\"id\":748,\"name\":\"user748\",\"ok\":false,\"score\":48.25}]",
          "{\"a\":[748,749],\"b\":\"text748\",\"c\":null}",
          "[{\"k\":\"v\\t748\"},{\"n\":-748.5e-1}]",
          "[{\"id\":751,\"name\":\"user751\",\"ok\":true,\"score\":51.25}]",
          "{\"a\":[751,752],\"b\":\"text751\",\"c\":null}",
          "[{\"k\":\"v\\t751\"},{\"n\":-751.5e-1}]",
          "[{\"id\":754,\"name\":\"user754\",\"ok\":false,\"score\":54.25}]",
          "{\"a\":[754,755],\"b\":\"text754\",\"c\":null}",
          "[{\"k\":\"v\\t754\"},{\"n\":-754.5e-1}]",
          "[{\"id\":757,\"name\":\"user757\",\"ok\":true,\"score\":57.25}]",
          "{\"a\":[757,758],\"b\":\"text757\",\"c\":null}",
          "[{\"k\":\"v\\t757\"},{\"n\":-757.5e-1}]",
          "[{\"id\":760,\"name\":\"user760\",\"ok\":false,\"score\":60.25}]",
          "{\"a\":[760,761],\"b\":\"text760\",\"c\":null}",
          "[{\"k\":\"v\\t760\"},{\"n\":-760.5e-1}]",
          "[{\"id\":763,\"name\":\"user763\",\"ok\":true,\"score\":63.25}]",
          "{\"a\":[763,764],\"b\":\"text763\",\"c\":null}",
          "[{\"k\":\"v\\t763\"},{\"n\":-763.5e-1}]",
          "[{\"id\":766,\"name\":\"user766\",\"ok\":false,\"score\":66.25}]",
          "{\"a\":[766,767],\"b\":\"text766\",\"c\":null}",
          "[{\"k\":\"v\\t766\"},{\"n\":-766.5e-1}]",
          "[{\"id\":769,\"name\":\"user769\",\"ok\":true,\"score\":69.25}]",
          "{\"a\":[769,770],\"b\":\"text769\",\"c\":null}",
          "[{\"k\":\"v\\t769\"},{\"n\":-769.5e-1}]",
          "[{\"id\":772,\"name\":\"user772\",\"ok\":false,\"score\":72.25}]",
          "{\"a\":[772,773],\"b\":\"text772\",\"c\":null}",
          "[{\"k\":\"v\\t772\"},{\"n\":-772.5e-1}]",
          "[{\"id\":775,\"name\":\"user775\",\"ok\":true,\"score\":75.25}]",
          "{\"a\":[775,776],\"b\":\"text775\",\"c\":null}",
          "[{\"k\":\"v\\t775\"},{\"n\":-775.5e-1}]",
          "[{\"id\":778,\"name\":\"user778\",\"ok\":false,\"score\":78.25}]",
          "{\"a\":[778,779],\"b\":\"text778\",\"c\":null}",
          "[{\"k\":\"v\\t778\"},{\"n\":-778.5e-1}]",
          "[{\"id\":781,\"name\":\"user781\",\"ok\":true,\"score\":81.25}]",
          "{\"a\":[781,782],\"b\":\"text781\",\"c\":null}",
          "[{\"k\":\"v\\t781\"},{\"n\":-781.5e-1}]",
          "[{\"id\":784,\"name\":\"user784\",\"ok\":false,\"score\":84.25}]",
          "{\"a\":[784,785],\"b\":\"text784\",\"c\":null}",
          "[{\"k\":\"v\\t784\"},{\"n\":-784.5e-1}]",
          "[{\"id\":787,\"name\":\"user787\",\"ok\":true,\"score\":87.25}]",
          "{\"a\":[787,788],\"b\":\"text787\",\"c\":null}",
          "[{\"k\":\"v\\t787\"},{\"n\":-787.5e-1}]",
          "[{\"id\":790,\"name\":\"user790\",\"ok\":false,\"score\":90.25}]",
          "{\"a\":[790,791],\"b\":\"text790\",\"c\":null}",
          "[{\"k\":\"v\\t790\"},{\"n\":-790.5e-1}]",
          "[{\"id\":793,\"name\":\"user793\",\"ok\":true,\"score\":93.25}]",
          "{\"a\":[793,794],\"b\":\"text793\",\"c\":null}",
          "[{\"k\":\"v\\t793\"},{\"n\":-793.5e-1}]",
          "[{\"id\":796,\"name\":\"user796\",\"ok\":false,\"score\":96.25}]",
          "{\"a\":[796,797],\"b\":\"text796\",\"c\":null}",
          "[{\"k\":\"v\\t796\"},{\"n\":-796.5e-1}]",
          "[{\"id\":799,\"name\":\"user799\",\"ok\":true,\"score\":99.25}]",
          "{\"a\":[799,800],\"b\":\"text799\",\"c\":null}",
          "[{\"k\":\"v\\t799\"},{\"n\":-799.5e-1}]",
          "[{\"id\":802,\"name\":\"user802\",\"ok\":false,\"score\":2.25}]",
          "{\"a\":[802,803],\"b\":\"text802\",\"c\":null}",
          "[{\"k\":\"v\\t802\"},{\"n\":-802.5e-1}]",
          "[{\"id\":805,\"name\":\"user805\",\"ok\":true,\"score\":5.25}]",
          "{\"a\":[805,806],\"b\":\"text805\",\"c\":null}",
          "[{\"k\":\"v\\t805\"},{\"n\":-805.5e-1}]",
          "[{\"id\":808,\"name\":\"user808\",\"ok\":false,\"score\":8.25}]",
          "{\"a\":[808,809],\"b\":\"text808\",\"c\":null}",
          "[{\"k\":\"v\\t808\"},{\"n\":-808.5e-1}]",
          "[{\"id\":811,\"name\":\"user811\",\"ok\":true,\"score\":11.25}]",
          "{\"a\":[811,812],\"b\":\"text811\",\"c\":null}",
          "[{\"k\":\"v\\t811\"},{\"n\":-811.5e-1}]",
          "[{\"id\":814,\"name\":\"user814\",\"ok\":false,\"score\":14.25}]",
          "{\"a\":[814,815],\"b\":\"text814\",\"c\":null}",
          "[{\"k\":\"v\\t814\"},{\"n\":-814.5e-1}]",
          "[{\"id\":817,\"name\":\"user817\",\"ok\":true,\"score\":17.25}]",
          "{\"a\":[817,818],\"b\":\"text817\",\"c\":null}",
          "[{\"k\":\"v\\t817\"},{\"n\":-817.5e-1}]",
          "[{\"id\":820,\"name\":\"user820\",\"ok\":false,\"score\":20.25}]",
          "{\"a\":[820,821],\"b\":\"text820\",\"c\":null}",
          "[{\"k\":\"v\\t820\"},{\"n\":-820.5e-1}]",
          "[{\"id\":823,\"name\":\"user823\",\"ok\":true,\"score\":23.25}]",
          "{\"a\":[823,824],\"b\":\"text823\",\"c\":null}",
          "[{\"k\":\"v\\t823\"},{\"n\":-823.5e-1}]",
          "[{\"id\":826,\"name\":\"user826\",\"ok\":false,\"score\":26.25}]",
          "{\"a\":[826,827],\"b\":\"text826\",\"c\":null}",
          "[{\"k\":\"v\\t826\"},{\"n\":-826.5e-1}]",
          "[{\"id\":829,\"name\":\"user829\",\"ok\":true,\"score\":29.25}]",
          "{\"a\":[829,830],\"b\":\"text829\",\"c\":null}",
          "[{\"k\":\"v\\t829\"},{\"n\":-829.5e-1}]",
          "[{\"id\":832,\"name\":\"user832\",\"ok\":false,\"score\":32.25}]",
          "{\"a\":[832,833],\"b\":\"text832\",\"c\":null}",
          "[{\"k\":\"v\\t832\"},{\"n\":-832.5e-1}]",
          "[{\"id\":835,\"name\":\"user835\",\"ok\":true,\"score\":35.25}]",
          "{\"a\":[835,836],\"b\":\"text835\",\"c\":null}",
          "[{\"k\":\"v\\t835\"},{\"n\":-835.5e-1}]",
          "[{\"id\":838,\"name\":\"user838\",\"ok\":false,\"score\":38.25}]",
          "{\"a\":[838,839],\"b\":\"text838\",\"c\":null}",
          "[{\"k\":\"v\\t838\"},{\"n\":-838.5e-1}]",
          "[{\"id\":841,\"name\":\"user841\",\"ok\":true,\"score\":41.25}]",
          "{\"a\":[841,842],\"b\":\"text841\",\"c\":null}",
          "[{\"k\":\"v\\t841\"},{\"n\":-841.5e-1}]",
          "[{\"id\":844,\"name\":\"user844\",\"ok\":false,\"score\":44.25}]",
          "{\"a\":[844,845],\"b\":\"text844\",\"c\":null}",
          "[{\"k\":\"v\\t844\"},{\"n\":-844.5e-1}]",
          "[{\"id\":847,\"name\":\"user847\",\"ok\":true,\"score\":47.25}]",
          "{\"a\":[847,848],\"b\":\"text847\",\"c\":null}",
          "[{\"k\":\"v\\t847\"},{\"n\":-847.5e-1}]",
          "[{\"id\":850,\"name\":\"user850\",\"ok\":false,\"score\":50.25}]",
          "{\"a\":[850,851],\"b\":\"text850\",\"c\":null}",
          "[{\"k\":\"v\\t850\"},{\"n\":-850.5e-1}]",
          "[{\"id\":853,\"name\":\"user853\",\"ok\":true,\"score\":53.25}]",
          "{\"a\":[853,854],\"b\":\"text853\",\"c\":null}",
          "[{\"k\":\"v\\t853\"},{\"n\":-853.5e-1}]",
          "[{\"id\":856,\"name\":\"user856\",\"ok\":false,\"score\":56.25}]",
          "{\"a\":[856,857],\"b\":\"text856\",\"c\":null}",
          "[{\"k\":\"v\\t856\"},{\"n\":-856.5e-1}]",
          "[{\"id\":859,\"name\":\"user859\",\"ok\":true,\"score\":59.25}]",
          "{\"a\":[859,860],\"b\":\"text859\",\"c\":null}",
          "[{\"k\":\"v\\t859\"},{\"n\":-859.5e-1}]",
          "[{\"id\":862,\"name\":\"user862\",\"ok\":false,\"score\":62.25}]",
          "{\"a\":[862,863],\"b\":\"text862\",\"c\":null}",
          "[{\"k\":\"v\\t862\"},{\"n\":-862.5e-1}]",
          "[{\"id\":865,\"name\":\"user865\",\"ok\":true,\"score\":65.25}]",
          "{\"a\":[865,866],\"b\":\"text865\",\"c\":null}",
          "[{\"k\":\"v\\t865\"},{\"n\":-865.5e-1}]",
          "[{\"id\":868,\"name\":\"user868\",\"ok\":false,\"score\":68.25}]",
          "{\"a\":[868,869],\"b\":\"text868\",\"c\":null}",
          "[{\"k\":\"v\\t868\"},{\"n\":-868.5e-1}]",
          "[{\"id\":871,\"name\":\"user871\",\"ok\":true,\"score\":71.25}]",
          "{\"a\":[871,872],\"b\":\"text871\",\"c\":null}",
          "[{\"k\":\"v\\t871\"},{\"n\":-871.5e-1}]",
          "[{\"id\":874,\"name\":\"user874\",\"ok\":false,\"score\":74.25}]",
          "{\"a\":[874,875],\"b\":\"text874\",\"c\":null}",
          "[{\"k\":\"v\\t874\"},{\"n\":-874.5e-1}]",
          "[{\"id\":877,\"name\":\"user877\",\"ok\":true,\"score\":77.25}]",
          "{\"a\":[877,878],\"b\":\"text877\",\"c\":null}",
          "[{\"k\":\"v\\t877\"},{\"n\":-877.5e-1}]",
          "[{\"id\":880,\"name\":\"user880\",\"ok\":false,\"score\":80.25}]",
          "{\"a\":[880,881],\"b\":\"text880\",\"c\":null}",
          "[{\"k\":\"v\\t880\"},{\"n\":-880.5e-1}]",
          "[{\"id\":883,\"name\":\"user883\",\"ok\":true,\"score\":83.25}]",
          "{\"a\":[883,884],\"b\":\"text883\",\"c\":null}",
          "[{\"k\":\"v\\t883\"},{\"n\":-883.5e-1}]",
          "[{\"id\":886,\"name\":\"user886\",\"ok\":false,\"score\":86.25}]",
          "{\"a\":[886,887],\"b\":\"text886\",\"c\":null}",
          "[{\"k\":\"v\\t886\"},{\"n\":-886.5e-1}]",
          "[{\"id\":889,\"name\":\"user889\",\"ok\":true,\"score\":89.25}]",
          "{\"a\":[889,890],\"b\":\"text889\",\"c\":null}",
          "[{\"k\":\"v\\t889\"},{\"n\":-889.5e-1}]",
          "[{\"id\":892,\"name\":\"user892\",\"ok\":false,\"score\":92.25}]",
          "{\"a\":[892,893],\"b\":\"text892\",\"c\":null}",
          "[{\"k\":\"v\\t892\"},{\"n\":-892.5e-1}]",
          "[{\"id\":895,\"name\":\"user895\",\"ok\":true,\"score\":95.25}]",
          "{\"a\":[895,896],\"b\":\"text895\",\"c\":null}",
          "[{\"k\":\"v\\t895\"},{\"n\":-895.5e-1}]",
          "[{\"id\":898,\"name\":\"user898\",\"ok\":false,\"score\":98.25}]",
          "{\"a\":[898,899],\"b\":\"text898\",\"c\":null}",
          "[{\"k\":\"v\\t898\"},{\"n\":-898.5e-1}]",
          "[{\"id\":901,\"name\":\"user901\",\"ok\":true,\"score\":1.25}]",
          "{\"a\":[901,902],\"b\":\"text901\",\"c\":null}",
          "[{\"k\":\"v\\t901\"},{\"n\":-901.5e-1}]",
          "[{\"id\":904,\"name\":\"user904\",\"ok\":false,\"score\":4.25}]",
      };
      for (const char* text : cases) {
        for (const parse_options& option : options) {
          expect_same_as_legacy(text, option);
          auto built = build(text, option);
          if (built) {
            verify_tape(text, *built);
          }
        }
      }
    }};

// @test scanner.fast_legacy_differential_matrix
[[maybe_unused]] static const registrar test_scanner_fast_legacy_differential{
    "scanner.fast_legacy_differential_matrix", [] {
      std::uint64_t state = 0x123456789ABCDEF0ULL;
      const auto next = [&state]() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
      };
      const auto gen_ws = [&next](std::size_t max_len) {
        std::string s;
        const std::size_t n =
            static_cast<std::size_t>(next() % (max_len + 1U));
        for (std::size_t i = 0; i < n; ++i) {
          const char ws[] = {' ', '\t', '\n', '\r'};
          s.push_back(ws[static_cast<std::size_t>(next() % 4U)]);
        }
        return s;
      };
      const auto gen_string = [&next]() {
        std::string s{"\""};
        const std::size_t n = static_cast<std::size_t>(next() % 80U);
        for (std::size_t i = 0; i < n; ++i) {
          switch (static_cast<unsigned int>(next() % 14U)) {
            case 0U: s += "\\n"; break;
            case 1U: s += "\\\""; break;
            case 2U: s += "\\\\"; break;
            case 3U: s += "\\u0041"; break;
            case 4U: s += "\\uD83D\\uDE00"; break;
            case 5U: s.append("\xC3\xA9", 2); break;
            case 6U: s.append("\xE2\x82\xAC", 3); break;
            case 7U: s += "\\/"; break;
            case 8U: s += "\\t"; break;
            default:
              s.push_back(static_cast<char>(
                  static_cast<int>('a') + static_cast<int>(next() % 26U)));
              break;
          }
        }
        s.push_back('"');
        return s;
      };
      const auto gen_number = [&next]() {
        static constexpr const char* nums[] = {
            "0", "-0", "1", "-1", "12", "-12.5", "1.25e+3", "-3.5E-2",
            "1e0", "0.001", "1234567890123456789"};
        return std::string{nums[static_cast<std::size_t>(next() % 11U)]};
      };
      const auto gen_value = [&](auto& self, int depth) -> std::string {
        const std::uint64_t r = next() % 10U;
        if (depth > 4 || r < 4U) {
          switch (static_cast<unsigned int>(next() % 7U)) {
            case 0U: return "true";
            case 1U: return "false";
            case 2U: return "null";
            case 3U: return gen_number();
            case 4U: return std::string{"\"a\""};
            case 5U: return std::string{"123"};
            default: return gen_string();
          }
        }
        std::string out;
        if (r < 7U) {
          out += "[";
          const std::size_t n = static_cast<std::size_t>(next() % 5U);
          for (std::size_t i = 0; i < n; ++i) {
            if (i != 0U) {
              out += ",";
            }
            out += gen_ws(2);
            out += self(self, depth + 1);
            out += gen_ws(2);
          }
          out += "]";
        } else {
          out += "{";
          const std::size_t n = static_cast<std::size_t>(next() % 4U);
          for (std::size_t i = 0; i < n; ++i) {
            if (i != 0U) {
              out += ",";
            }
            out += gen_ws(1);
            out += "\"k";
            out += std::to_string(i);
            out += "\"";
            out += gen_ws(1);
            out += ":";
            out += gen_ws(1);
            out += self(self, depth + 1);
            out += gen_ws(1);
          }
          out += "}";
        }
        return out;
      };

      parse_options lenient;
      lenient.validate_utf8 = false;
      const parse_options variants[] = {parse_options{}, lenient};
      static constexpr std::string_view alphabet =
          "[]{},:\"\\ 0123456789-+eE.tfn"
          "\x01\x1f\x7f\x80\xc3\xa9\xff";
      for (int iteration = 0; iteration < 8000; ++iteration) {
        std::string input;
        const bool generated_valid = (next() & 3U) != 0U;
        if (generated_valid) {
          input = gen_ws(3) + gen_value(gen_value, 0) + gen_ws(3);
        } else {
          const std::size_t len = static_cast<std::size_t>(next() % 260U);
          for (std::size_t i = 0; i < len; ++i) {
            input.push_back(
                alphabet[static_cast<std::size_t>(next() % alphabet.size())]);
          }
        }
        const bool mutated = (next() & 1U) != 0U && !input.empty();
        if (mutated) {
          const std::size_t pos =
              static_cast<std::size_t>(next() % input.size());
          const std::uint64_t mode = next() % 3U;
          if (mode == 0U) {
            input[pos] = static_cast<char>(next() & 0xFFU);
          } else if (mode == 1U) {
            input.erase(pos, 1);
          } else {
            input.insert(pos, 1, static_cast<char>(next() & 0xFFU));
          }
        }
        if (generated_valid && !mutated) {
          const structural_index built = parse_ok(input);
          verify_tape(input, built);
        }
        for (const parse_options& options : variants) {
          expect_same_as_legacy(input, options);
        }
      }
    }};


// @test scanner.fuzz_differential_matrix
[[maybe_unused]] static const registrar test_scanner_fuzz_differential{
    "scanner.fuzz_differential_matrix", [] {
      std::uint64_t state = 0xA5C31D7E9B2F4C81ULL;
      const auto next = [&state]() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
      };
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      parse_options one;
      one.max_depth = 1;
      const parse_options variants[] = {parse_options{}, lenient, shallow, one};
      static constexpr std::uint8_t specials[] = {
          '"', '"', '\\', '\\', '\\', '[', ']', '{', '}', ',', ':', ' ',
          '\t', '\n', '0', '1', '9', '-', '+', '.', 'e', 'E', 't', 'r',
          'u', 'f', 'a', 'l', 's', 'n', 0x01, 0x1f, 0x7f, 0x80, 0xc0,
          0xc3, 0xff};
      for (int iter = 0; iter < 1200000; ++iter) {
        std::string input;
        const int mode = static_cast<int>(next() % 4U);
        if (mode == 0) {
          const std::size_t len = static_cast<std::size_t>(next() % 330U);
          input.reserve(len);
          for (std::size_t i = 0; i < len; ++i) {
            input.push_back(static_cast<char>(
                specials[static_cast<std::size_t>(next() %
                                                  (sizeof(specials)))]));
          }
        } else if (mode == 1) {
          const std::size_t pad = static_cast<std::size_t>(next() % 75U);
          input.append(pad, ' ');
          input.push_back('[');
          const std::size_t count = static_cast<std::size_t>(next() % 9U);
          for (std::size_t i = 0; i < count; ++i) {
            if (i != 0) {
              input.push_back(',');
            }
            const std::size_t kind = static_cast<std::size_t>(next() % 5U);
            if (kind == 0) {
              input.push_back('"');
              const std::size_t body = static_cast<std::size_t>(next() % 90U);
              for (std::size_t j = 0; j < body; ++j) {
                const std::size_t pick = static_cast<std::size_t>(next() % 12U);
                if (pick == 0) {
                  input += "\\n";
                } else if (pick == 1) {
                  input += "\\\"";
                } else if (pick == 2) {
                  const std::size_t run = 1U + static_cast<std::size_t>(next() % 9U);
                  input.append(run, '\\');
                } else if (pick == 3) {
                  input += "\\u00e9";
                } else if (pick == 4) {
                  input += "\\uD83D\\uDE00";
                } else if (pick == 5) {
                  input += "\xC3\xA9";
                } else if (pick == 6) {
                  input += "\\";
                  input.push_back(static_cast<char>(
                      specials[static_cast<std::size_t>(next() % 17U)]));
                } else if (pick == 7) {
                  input.push_back(static_cast<char>(0x80U + (next() & 0x7FU)));
                } else {
                  input.push_back(static_cast<char>('a' + (next() % 26U)));
                }
              }
              input.push_back('"');
            } else if (kind == 1) {
              input += "true";
            } else if (kind == 2) {
              input += "-12.5e+3";
            } else if (kind == 3) {
              input += (next() & 1U) ? "null" : "false";
            } else {
              input += std::to_string(static_cast<long long>(next() & 0xFFFFU));
            }
          }
          input.push_back(']');
          const std::size_t tail = static_cast<std::size_t>(next() % 5U);
          for (std::size_t i = 0; i < tail; ++i) {
            input.push_back((next() & 1U) ? ' ' : '\n');
          }
          if ((next() & 7U) == 0U) {
            input.push_back(static_cast<char>(specials[static_cast<std::size_t>(
                next() % (sizeof(specials)))]));
          }
        } else {
          const std::size_t len = static_cast<std::size_t>(next() % 300U);
          input.reserve(len);
          for (std::size_t i = 0; i < len; ++i) {
            const std::size_t pick = static_cast<std::size_t>(next() % 20U);
            if (pick < 8) {
              input.push_back(static_cast<char>(specials[static_cast<std::size_t>(
                  next() % (sizeof(specials)))]));
            } else if (pick < 13) {
              input.push_back('a');
            } else if (pick < 16) {
              input.push_back(static_cast<char>('0' + (next() % 10U)));
            } else {
              input.push_back('"');
            }
          }
        }
        const parse_options& options = variants[next() % 4U];
        expect_same_as_legacy(input, options);
      }
    }};

// @test scanner.event_writer_edges
[[maybe_unused]] static const registrar test_scanner_event_writer_edges{
    "scanner.event_writer_edges", [] {
      std::vector<std::string> inputs;
      for (std::size_t offset = 0; offset < 64; offset += 5) {
        std::string sparse = "[";
        sparse.append(offset, ' ');
        sparse += "\"a\",";
        sparse.append(64, ' ');
        sparse += "123,";
        sparse.append(offset % 9, ' ');
        sparse += "true,null]";
        inputs.push_back(std::move(sparse));
      }
      std::string dense = "[";
      for (std::size_t i = 0; i < 300; ++i) {
        if (i != 0) {
          dense.push_back(',');
        }
        if (i % 3 == 0) {
          dense += "null";
        } else if (i % 3 == 1) {
          dense += "true";
        } else {
          dense += "\"x\"";
        }
      }
      dense.push_back(']');
      inputs.push_back(std::move(dense));
      for (std::size_t pad = 0; pad <= 10; ++pad) {
        std::string escaped = "[\"";
        escaped.append(57 + pad, 'a');
        escaped += "\\n\\u00e9";
        escaped.append(pad, 'b');
        escaped += "\xC3\xA9\"]";
        inputs.push_back(std::move(escaped));
      }
      for (const std::size_t pad :
           {std::size_t{0}, std::size_t{1}, std::size_t{7}, std::size_t{8},
            std::size_t{9}, std::size_t{55}, std::size_t{56}, std::size_t{57},
            std::size_t{62}, std::size_t{63}, std::size_t{64}, std::size_t{65},
            std::size_t{127}, std::size_t{128}, std::size_t{129}}) {
        std::string control = "[\"";
        control.append(pad, 'a');
        control.push_back('\n');
        control += "\"]";
        inputs.push_back(std::move(control));
        std::string bad_escape = "[\"";
        bad_escape.append(pad, 'a');
        bad_escape += "\\q\"]";
        inputs.push_back(std::move(bad_escape));
        std::string bad_utf8 = "[\"";
        bad_utf8.append(pad, 'a');
        bad_utf8 += bytes({0xC0});
        bad_utf8 += "\"]";
        inputs.push_back(std::move(bad_utf8));
        std::string bad_number = "[";
        bad_number.append(pad, ' ');
        bad_number += "01]";
        inputs.push_back(std::move(bad_number));
        std::string unterminated = "[\"";
        unterminated.append(pad, 'a');
        inputs.push_back(std::move(unterminated));
        std::string trailing_comma = "[";
        trailing_comma.append(pad, ' ');
        trailing_comma += "1,]";
        inputs.push_back(std::move(trailing_comma));
      }
      for (const std::size_t pad : {std::size_t{51}, std::size_t{52},
                                    std::size_t{53}, std::size_t{54}}) {
        std::string object = "{\"a\":1,\"b\":[true,false,null],\"c\":\"";
        object.append(pad, 'x');
        object += "\"}";
        inputs.push_back(std::move(object));
      }
      const reflect::simd::isa isas[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      for (const std::string& input : inputs) {
        expect_same_as_legacy(input, parse_options{});
        const auto baseline = build(input);
        for (const reflect::simd::isa candidate : isas) {
          if (!reflect::simd::is_isa_supported(candidate) ||
              !reflect::simd::set_isa_override(candidate)) {
            continue;
          }
          const auto current = build(input);
          reflect::simd::clear_isa_override();
          check(current.has_value() == baseline.has_value(),
                "ISA success parity for " + quote(input));
          if (!current || !baseline) {
            if (!current && !baseline) {
              check_eq(current.error().offset, baseline.error().offset);
              check_eq(current.error().message, baseline.error().message);
              check_eq(static_cast<int>(current.error().code),
                       static_cast<int>(baseline.error().code));
            }
            continue;
          }
          check_eq(current->size(), baseline->size());
          if (current->size() != baseline->size()) {
            continue;
          }
          for (std::size_t i = 0; i < baseline->size(); ++i) {
            const auto& a = baseline->at(i);
            const auto& b = current->at(i);
            check_eq(b.begin, a.begin);
            check_eq(b.end, a.end);
            check_eq(b.subtree_end, a.subtree_end);
            check_eq(b.count, a.count);
            check_eq(static_cast<int>(b.kind), static_cast<int>(a.kind));
          }
        }
      }
    }};

// @test scanner.popcount_event_writer_boundaries
[[maybe_unused]] static const registrar
    test_scanner_popcount_event_writer_boundaries{
        "scanner.popcount_event_writer_boundaries", [] {
          std::vector<std::string> inputs;
          // Event masks with 1..128 set bits across one or more 64-byte blocks.
          for (const std::size_t tokens :
               {std::size_t{1}, std::size_t{2}, std::size_t{4},
                std::size_t{7}, std::size_t{8}, std::size_t{15},
                std::size_t{16}, std::size_t{31}, std::size_t{32},
                std::size_t{48}, std::size_t{63}, std::size_t{64},
                std::size_t{65}, std::size_t{128}}) {
            std::string input = "[";
            for (std::size_t i = 0; i < tokens; ++i) {
              if (i != 0) {
                input.push_back(',');
              }
              input += (i & 1U) == 0U ? "0" : "\"k\"";
            }
            input.push_back(']');
            inputs.push_back(std::move(input));
          }
          // Tails and block-boundary padding for event, close-quote, and
          // scalar spans.
          for (std::size_t pad = 0; pad <= 130; ++pad) {
            std::string tail = "[";
            tail.append(pad, ' ');
            tail += "1,\"a\",true]";
            inputs.push_back(std::move(tail));
          }
          for (const std::size_t pad :
               {std::size_t{0}, std::size_t{1}, std::size_t{3},
                std::size_t{4}, std::size_t{7}, std::size_t{8},
                std::size_t{63}, std::size_t{64}}) {
            std::string object = "{\"a\":[";
            for (std::size_t i = 0; i < pad; ++i) {
              object += "0,";
            }
            object += "\"tail\"]}";
            inputs.push_back(std::move(object));
          }
          for (const std::string& input : inputs) {
            expect_same_as_legacy(input, parse_options{});
          }
          // Error offset and message parity at block and tail boundaries.
          for (std::size_t pad = 0; pad <= 66; ++pad) {
            std::string control = "[\"";
            control.append(pad, 'a');
            control += "\n\"]";
            expect_same_as_legacy(control, parse_options{});
            std::string number = "[";
            number.append(pad, ' ');
            number += "01]";
            expect_same_as_legacy(number, parse_options{});
          }
        }};

// @test scanner.ondemand_path_parity
[[maybe_unused]] static const registrar test_scanner_ondemand_path_parity{
    "scanner.ondemand_path_parity", [] {
      const std::string records =
          " [ {\"id\":0,\"name\":\"alpha\",\"active\":true,\"score\":1.5},"
          "{\"id\":-1,\"name\":\"beta\\n\\u00e9\",\"active\":false,"
          "\"score\":-2.25},"
          "{\"id\":2,\"name\":\"\",\"active\":true,\"score\":3e1} ] ";
      const std::string edge =
          " { \"empty\" : [ ] , \"nested\" : { \"k\" : [true,false,null,0,"
          "-0.5e+2] } , \"utf8\":\"\xC3\xA9\xE2\x82\xAC\", "
          "\"escaped\":\"a\\\"b\\\\c\\uD83D\\uDE00\", \"zero\":-0.0, "
          "\"pad\":\"01234567890123456789012345678901234567890123456789"
          "012345678901234567890123456789\" } ";
      const std::string escaped_key = "{\"a\\u0062\":[1,2],\"c\":3}";
      const std::vector<std::string> inputs = {records, edge, escaped_key};

      for (const std::string& input : inputs) {
        const auto baseline = build(input);
        check(baseline.has_value(), "baseline scanner build succeeds");
        const reflect::simd::isa candidates[] = {
            reflect::simd::isa::swar, reflect::simd::isa::avx2};
        for (const reflect::simd::isa candidate : candidates) {
          if (!reflect::simd::is_isa_supported(candidate) ||
              !reflect::simd::set_isa_override(candidate)) {
            continue;
          }
          const auto scanned = build(input);
          const auto parsed = reflect::json::ondemand::parse(input);
          reflect::simd::clear_isa_override();
          check(scanned.has_value(), "scanner build succeeds per ISA");
          check(parsed.has_value(), "ondemand parse succeeds per ISA");
          if (!scanned || !parsed) {
            continue;
          }
          check_eq(scanned->size(), baseline->size());
          check_eq(parsed->token_count(), scanned->size());
          for (std::size_t i = 0; i < scanned->size(); ++i) {
            const auto& a = baseline->at(i);
            const auto& b = scanned->at(i);
            check_eq(b.begin, a.begin);
            check_eq(b.end, a.end);
            check_eq(b.subtree_end, a.subtree_end);
            check_eq(b.count, a.count);
            check_eq(static_cast<int>(b.kind), static_cast<int>(a.kind));
          }

          // Preorder recursion over the on-demand views must reproduce the
          // scanner tape exactly, including positional indexing, key lookup,
          // element/member iteration, and count_elements().
          const std::string_view input_view{input};
          std::size_t token_pos = 0;
          auto check_value = [&](auto&& self, const auto& value,
                                 std::size_t& cursor) -> void {
            check(cursor < scanned->size(), "token cursor in range");
            if (cursor >= scanned->size()) {
              return;
            }
            const auto& item = scanned->at(cursor);
            check(value.valid(), "ondemand value valid");
            const std::string_view slice =
                input_view.substr(item.begin, item.end - item.begin);
            check_eq(value.raw(), slice);
            check_eq(value.count_elements(), item.count);
            if (item.kind == token_kind::array) {
              check(value.is_array(), "array token matches array view");
              check_eq(value.size(), item.count);
              std::size_t index = 0;
              std::size_t child_cursor = cursor + 1;
              for (const auto element : value.elements()) {
                const std::size_t element_token = child_cursor;
                const auto indexed = value[index];
                check_eq(indexed.raw(),
                         input_view.substr(scanned->at(element_token).begin,
                                           scanned->at(element_token).end -
                                               scanned->at(element_token).begin));
                self(self, element, child_cursor);
                check(child_cursor > element_token, "child cursor advances");
                ++index;
              }
              check_eq(index, item.count);
              check_eq(child_cursor, item.subtree_end);
              cursor = item.subtree_end;
            } else if (item.kind == token_kind::object) {
              check(value.is_object(), "object token matches object view");
              check_eq(value.size(), item.count);
              std::size_t index = 0;
              std::size_t child_cursor = cursor + 1;
              for (const auto member : value.members()) {
                const auto& key_token = scanned->at(child_cursor);
                check(key_token.is_string(), "object key token is string");
                const std::string_view key_body = input_view.substr(
                    key_token.begin + 1,
                    static_cast<std::size_t>(key_token.end -
                                             key_token.begin - 2));
                if (key_token.kind == token_kind::string_escaped) {
                  std::string decoded;
                  error decode_error;
                  check(decode_string(key_body, key_token.begin + 1, decoded,
                                      decode_error),
                        "decode escaped key");
                  check_eq(member.key, decoded);
                } else {
                  check_eq(member.key, key_body);
                }
                ++child_cursor;
                self(self, member.value, child_cursor);
                ++index;
              }
              check_eq(index, item.count);
              check_eq(child_cursor, item.subtree_end);
              cursor = item.subtree_end;
            } else {
              check(value.is_scalar(), "scalar token matches scalar view");
              ++cursor;
            }
          };
          const auto root = parsed->root();
          check_value(check_value, root, token_pos);
          check_eq(token_pos, scanned->size());

          // Lazy field lookup and root arity on the parse path.
          check_eq(parsed->count_elements(), root.size());
          if (root.is_array()) {
            check(root.size() >= 3, "records root array arity");
            check_eq(root[std::size_t{1}]["id"].raw(), std::string_view{"-1"});
          } else {
            check_eq(root.find("missing").has_value(), false);
            if (input == escaped_key) {
              check_eq(root["ab"].raw(), std::string_view{"[1,2]"});
            } else {
              const auto nested = root["nested"];
              check(nested.valid(), "lazy field lookup finds nested");
              check(nested.is_object(), "lazy field lookup type");
              check_eq(root["empty"].size(), std::size_t{0});
            }
          }
        }
      }

      // Error precedence, offsets, and codes match between the scanner and
      // on-demand parse across the ISA dispatches.
      const std::string invalid_inputs[] = {
          "",          " ",           "[1,]",      "{\"a\":1,}",
          "{\"a\"}",   "[01]",        "[1.]",      "[1e+]",
          "[tru]",     "[\"a\\q\"]",  "[\"a\n\"]", "[\"unterminated",
          "[1 2]",     "{\"a\":1} x", "[false true]",
      };
      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      for (const reflect::simd::isa candidate :
           {reflect::simd::isa::swar, reflect::simd::isa::avx2}) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        for (const std::string& input : invalid_inputs) {
          if (!reflect::simd::set_isa_override(candidate)) {
            break;
          }
          const auto scanned = build(input);
          const auto parsed = reflect::json::ondemand::parse(input);
          reflect::simd::clear_isa_override();
          check(!scanned.has_value(), "scanner rejects invalid input");
          check(!parsed.has_value(), "ondemand rejects invalid input");
          if (scanned || parsed) {
            continue;
          }
          const error& a = scanned.error();
          const error& b = parsed.error();
          check_eq(a.offset, b.offset);
          check_eq(a.message, b.message);
          check_eq(static_cast<int>(a.code), static_cast<int>(b.code));
          check_eq(a.line, b.line);
          check_eq(a.column, b.column);
        }
        const std::string duplicate = "{\"a\":1,\"b\":2,\"a\":3}";
        if (!reflect::simd::set_isa_override(candidate)) {
          continue;
        }
        const auto scanned_dup = build(duplicate, reject_options);
        const auto parsed_dup =
            reflect::json::ondemand::parse(duplicate, reject_options);
        reflect::simd::clear_isa_override();
        check(!scanned_dup.has_value(), "scanner rejects duplicate keys");
        check(!parsed_dup.has_value(), "ondemand rejects duplicate keys");
        if (!scanned_dup && !parsed_dup) {
          check_eq(scanned_dup.error().offset, parsed_dup.error().offset);
          check_eq(scanned_dup.error().message, parsed_dup.error().message);
          check_eq(static_cast<int>(scanned_dup.error().code),
                   static_cast<int>(parsed_dup.error().code));
        }
      }
    }};

// @test scanner.fast_path_block_boundary_differential
[[maybe_unused]] static const registrar test_scanner_fast_path_block_boundary_differential{
    "scanner.fast_path_block_boundary_differential", [] {
      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      const auto next = [&state]() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
      };
      const char* pieces[] = {
          "\"", "\\", "\\\\", "\\\"", "\\n", "\\u20ac", "\\uD83D\\uDE00",
          "\xC3\xA9", "\xE2\x82\xAC", "a", "b", " ", "\t", "[", "]", "{",
          "}", ",", ":", "0", "12345", "true", "null", "-1.5e+2"};
      for (int iter = 0; iter < 40000; ++iter) {
        std::string input;
        const int shape = static_cast<int>(next() % 3U);
        if (shape == 0) {
          const std::size_t pad1 = static_cast<std::size_t>(next() % 600U);
          const std::size_t pad2 = static_cast<std::size_t>(next() % 600U);
          input = "[";
          input.append(pad1, ' ');
          input += "\"";
          const std::size_t body = static_cast<std::size_t>(next() % 400U);
          for (std::size_t i = 0; i < body; ++i) {
            input += pieces[next() % (sizeof(pieces) / sizeof(pieces[0]))];
          }
          input += "\",";
          input.append(pad2, '\n');
          input += "{\"k\":\"";
          const std::size_t body2 = static_cast<std::size_t>(next() % 300U);
          for (std::size_t i = 0; i < body2; ++i) {
            input += pieces[next() % (sizeof(pieces) / sizeof(pieces[0]))];
          }
          input += "\",\"n\":";
          input += std::to_string(next() & 0x7FFFFFFFU);
          input += "}]";
        } else if (shape == 1) {
          const std::size_t pad = static_cast<std::size_t>(next() % 300U);
          input = "\"";
          input.append(pad, 'x');
          input += (next() & 1U) ? "\\uD83D\\uDE00" : "\xF0\x9F\x98\x80";
          input.append(static_cast<std::size_t>(next() % 200U), 'y');
          input += "\"";
        } else {
          const std::size_t len = static_cast<std::size_t>(next() % 1500U);
          for (std::size_t i = 0; i < len; ++i) {
            input += pieces[next() % (sizeof(pieces) / sizeof(pieces[0]))];
          }
        }
        parse_options lenient;
        lenient.validate_utf8 = false;
        const parse_options& opts = (next() & 1U) ? parse_options{} : lenient;
        expect_same_as_legacy(input, opts);
        const auto built = build(input, opts);
        if (built) {
          verify_tape(input, *built);
        }
      }
    }};

// @test scanner.number_validation_boundaries
[[maybe_unused]] static const registrar test_scanner_number_validation_boundaries{
    "scanner.number_validation_boundaries", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      const parse_options variants[] = {parse_options{}, lenient};

      // Integer, negative, and decimal tokens around the 16-byte vector
      // threshold, including lengths that leave fewer than 16 bytes in the
      // input at the end of the document.
      for (std::size_t length = 1; length <= 40; ++length) {
        std::string integer(1, '1');
        integer.append(length - 1, '2');
        expect_same_as_legacy(integer, parse_options{});
        for (const parse_options& options : variants) {
          const auto parsed = build(integer, options);
          check(parsed.has_value(),
                "integer boundary parses: length " + std::to_string(length));
          if (parsed) {
            check_eq(static_cast<int>(parsed->at(0).kind),
                     static_cast<int>(token_kind::number));
            check_eq(parsed->at(0).begin, std::uint32_t{0});
            check_eq(parsed->at(0).end, static_cast<std::uint32_t>(length));
          }
          const std::string negative = "-" + integer;
          const std::string decimal = integer + ".25e+3";
          expect_same_as_legacy(negative, options);
          expect_same_as_legacy(decimal, options);
          expect_same_as_legacy(integer + " \t\r\n", options);
          expect_same_as_legacy("[" + integer + "]", options);
        }
        expect_same_as_legacy("0" + std::string(length, '1'),
                              parse_options{});
        expect_same_as_legacy(integer + ".", parse_options{});
        expect_same_as_legacy(integer + "e", parse_options{});
        expect_same_as_legacy(integer + "e+", parse_options{});
        expect_same_as_legacy("--" + integer, parse_options{});
      }

      const char* valid_numbers[] = {
          "0", "-0", "1", "-1", "12.5", "-12.5e-3", "1e+2", "-1E-10",
          "123456789012345", "1234567890123456", "12345678901234567"};
      for (const char* raw : valid_numbers) {
        const std::string number(raw);
        for (const parse_options& options : variants) {
          expect_same_as_legacy(number, options);
          expect_same_as_legacy(number + " ", options);
          expect_same_as_legacy("[" + number + "]", options);
          auto parsed = build(number, options);
          check(parsed.has_value(),
                "valid number parses: " + quote(number));
          if (parsed) {
            check_eq(static_cast<int>(parsed->at(0).kind),
                     static_cast<int>(token_kind::number));
            check_eq(parsed->at(0).end,
                     static_cast<std::uint32_t>(number.size()));
          }
        }
      }

      const char* invalid_numbers[] = {
          "01",
          "-01",
          "1.",
          "1e",
          "1e+",
          "--1",
          "+1",
          ".5",
          "123456789012345a",
          "123456789012345.",
          "123456789012345e+",
          "00000000000000001"};
      for (const char* raw : invalid_numbers) {
        for (const parse_options& options : variants) {
          expect_same_as_legacy(raw, options);
          expect_same_as_legacy(std::string{"["} + raw + "]", options);
        }
      }
    }};

// @test scanner.event_writer_mask_and_length_boundaries
[[maybe_unused]] static const registrar
    test_scanner_event_writer_mask_and_length_boundaries{
        "scanner.event_writer_mask_and_length_boundaries", [] {
          // Direct event-writer masks: empty, sparse, highest bit, mixed
          // lanes, and all bits. Tail must advance by the exact popcount.
          const std::uint64_t masks[] = {
              std::uint64_t{0},
              std::uint64_t{1},
              std::uint64_t{1} << 63,
              (std::uint64_t{1} << 63) | std::uint64_t{1},
              0x8000000000000000ULL | 0x0000000000000080ULL,
              0x5555555555555555ULL,
              0xAAAAAAAAAAAAAAAAULL,
              0xFFFFFFFFFFFFFFFFULL};
          for (const std::uint64_t mask : masks) {
            std::vector<std::uint32_t> slots(128, 0xDEADBEEFU);
            std::uint32_t* tail = slots.data();
            reflect::json::scanner::detail::write_event_bits(tail, 1000U,
                                                             mask);
            std::size_t expected = 0;
            for (unsigned int bit = 0; bit < 64; ++bit) {
              if (((mask >> bit) & 1ULL) != 0ULL) {
                ++expected;
              }
            }
            check_eq(static_cast<std::size_t>(tail - slots.data()), expected);
            std::size_t cursor = 0;
            for (unsigned int bit = 0; bit < 64; ++bit) {
              if (((mask >> bit) & 1ULL) == 0ULL) {
                continue;
              }
              if (cursor < expected) {
                check_eq(slots[cursor], 1000U + bit);
              }
              ++cursor;
            }
            check_eq(cursor, expected);
          }

          // Dense events with short tokens and escaped strings crossing block
          // boundaries must keep exact tape spans and legacy parity.
          std::string dense = "[";
          for (int i = 0; i < 160; ++i) {
            if (i != 0) {
              dense.push_back(',');
            }
            switch (i % 5) {
              case 0:
                dense += "\"\"";
                break;
              case 1:
                dense += "0";
                break;
              case 2:
                dense += "true";
                break;
              case 3:
                dense += "null";
                break;
              default:
                dense += "\"a\\n\\u0041\xC3\xA9\"";
                break;
            }
          }
          dense.push_back(']');
          expect_same_as_legacy(dense, parse_options{});
          verify_tape(dense, parse_ok(dense));

          // Multiple scalars at varying offsets exercise scalar spans across
          // block tails and the final short tail.
          for (std::size_t pad = 0; pad <= 70; pad += 7) {
            std::string input = "[";
            input.append(pad, ' ');
            input += "1234567890123456,-12.5e-3,true,false,null,\"x\"]";
            expect_same_as_legacy(input, parse_options{});
            verify_tape(input, parse_ok(input));
          }
        }};

// @test scanner.padded.boundary_parity
[[maybe_unused]] static const registrar test_scanner_padded_boundary_parity{
    "scanner.padded.boundary_parity", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 4;
      const parse_options variants[] = {parse_options{}, trailing, reject,
                                        first_wins, lenient_utf8, shallow};

      // Strings and whitespace-filled arrays cover every tail length from
      // empty through two full SIMD blocks, including 32/64-byte boundaries.
      for (std::size_t length = 0; length <= 130; ++length) {
        const std::string string_doc = "\"" + std::string(length, 'a') + "\"";
        const std::string space_array =
            "[" + std::string(length, ' ') + "]";
        for (const parse_options& options : variants) {
          expect_padded_parity(string_doc, options, "string boundary");
          expect_padded_parity(space_array, options, "space array boundary");
        }
      }

      // Exact block-boundary sizes with leading and trailing whitespace,
      // escaped strings, numbers, and nested containers.
      for (const std::size_t target : {31U, 32U, 33U, 63U, 64U, 65U,
                                       95U, 96U, 97U, 127U, 128U, 129U}) {
        const std::string escaped_base = R"("\u0041\n\t\"\\\/")";
        check(target > escaped_base.size(), "boundary target fits base");
        const std::string leading =
            std::string(target - escaped_base.size(), ' ') + escaped_base;
        const std::string object_base = R"({"a":[1,true,null],"b":"x\n"})";
        check(target > object_base.size(), "boundary target fits object");
        const std::string trailing_doc =
            object_base + std::string(target - object_base.size(), ' ');
        for (const parse_options& options : variants) {
          expect_padded_parity(leading, options, "leading boundary");
          expect_padded_parity(trailing_doc, options, "trailing boundary");
          if (target >= object_base.size() + 3) {
            const std::string array_object =
                std::string(1, ' ') + "[" + object_base + "]" +
                std::string(target - object_base.size() - 3, ' ');
            expect_padded_parity(array_object, options, "nested boundary");
          }
        }
      }

      // Deep nesting around the default depth limit and a shallow limit.
      for (const std::size_t depth : {1U, 3U, 4U, 5U, 31U, 32U, 33U,
                                      63U, 64U, 65U, 511U, 512U, 513U,
                                      520U}) {
        std::string nested(depth, '[');
        nested += "1";
        nested.append(depth, ']');
        expect_padded_parity(nested, parse_options{}, "deep default");
        expect_padded_parity(nested, shallow, "deep shallow");
      }

      // Large padded payloads exercise multiple full blocks plus a short tail.
      std::string large = "[";
      for (std::size_t i = 0; i < 256; ++i) {
        if (i != 0) {
          large.push_back(',');
        }
        large += "{\"id\":";
        large += std::to_string(i);
        large += ",\"text\":\"line\\n\\u00e9\\\"";
        large += std::string(i % 17, 'x');
        large += "\",\"ok\":";
        large += (i % 2 == 0) ? "true" : "false";
        large += ",\"values\":[1,-2.5e3,null]}";
      }
      large.push_back(']');
      const std::string long_string = "\"" + std::string(4096, 'z') + "\"";
      expect_padded_parity(large, parse_options{}, "large records");
      expect_padded_parity(large, trailing, "large records trailing");
      expect_padded_parity(large, reject, "large records reject");
      expect_padded_parity(long_string, parse_options{}, "large string");
      expect_padded_parity(long_string, lenient_utf8, "large string lenient");

      // The static member entry point accepts the same padded contract.
      const std::string doc = "{\"a\":\"tail\"}";
      const std::string storage = padded_storage(doc, 3);
      const std::string_view view{storage.data(), doc.size()};
      auto via_static = structural_index::build_padded(view);
      auto via_free = build_padded(view);
      expect_scanner_outcome_equal(build(doc), via_static, "static padded");
      expect_scanner_outcome_equal(build(doc), via_free, "free padded");
    }};

// @test scanner.padded.error_parity
[[maybe_unused]] static const registrar test_scanner_padded_error_parity{
    "scanner.padded.error_parity", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      const parse_options variants[] = {parse_options{}, trailing, reject,
                                        first_wins, lenient_utf8, shallow};

      // Truncated and malformed inputs whose error lands around the block
      // boundaries; padding must never change the error offset, code, or text.
      for (std::size_t length = 0; length <= 130; ++length) {
        const std::string prefix = "\"" + std::string(length, 'a');
        const std::string bad_utf8 = prefix + "\xC3\"";
        const std::string nul_in_string =
            prefix + std::string(1, '\0') + "\"";
        const std::string inputs[] = {
            prefix,
            prefix + "\\",
            prefix + "\\q\"",
            prefix + "\x01\"",
            bad_utf8,
            nul_in_string,
        };
        for (const std::string& input : inputs) {
          expect_padded_parity(input, parse_options{}, "string error");
        }
        expect_padded_parity(bad_utf8, lenient_utf8, "lenient utf8");
      }

      // Structural, literal, number, escape, UTF-8, NUL, and duplicate errors.
      const std::string invalid_cases[] = {
          "",
          " ",
          " \t\r\n ",
          "[",
          "{",
          "[1,2",
          "{\"a\":}",
          "{\"a\":1,}",
          "[1,]",
          "{\"a\" 1}",
          "{} trailing",
          "{} x",
          "tru",
          "nul",
          "fals",
          "01",
          "-01",
          "1.",
          "1e",
          "1e+",
          "-",
          "+1",
          ".5",
          std::string("null\0", 5),
          std::string("null\0x", 6),
          std::string("\"a\"\0", 4),
          std::string("\0", 1),
          "\"\\uD800\"",
          "\"\\uDC00\"",
          "\"\\u12\"",
          "\"\\q\"",
          "\"abc\\",
          "\"abc",
          "{\"a\":1,\"a\":2}",
          "{\"\\u0061\":1,\"a\":2}",
          "   [1, 2, 3] trailing",
      };
      for (const std::string& input : invalid_cases) {
        for (const parse_options& options : variants) {
          expect_padded_parity(input, options, "structural error");
        }
      }

      // Deep nesting errors at the logical end, not in the padding.
      for (const std::size_t depth : {3U, 4U, 513U, 520U}) {
        std::string nested(depth, '[');
        nested += "0";
        nested.append(depth, ']');
        expect_padded_parity(nested, parse_options{}, "depth default");
        expect_padded_parity(nested, shallow, "depth shallow");
      }
    }};

// @test scanner.padded.block_mask_parity
[[maybe_unused]] static const registrar test_scanner_padded_block_mask_parity{
    "scanner.padded.block_mask_parity", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 2;
      const parse_options variants[] = {
          parse_options{}, trailing, reject, first_wins, lenient_utf8, shallow};
      const unsigned char fills[] = {
          static_cast<unsigned char>('"'),
          static_cast<unsigned char>('\\'),
          static_cast<unsigned char>('{'),
          static_cast<unsigned char>('}'),
          static_cast<unsigned char>('['),
          static_cast<unsigned char>(']'),
          static_cast<unsigned char>(','),
          static_cast<unsigned char>(':'),
          0x01U,
          0x00U,
          0xFFU,
      };
      const auto expect_solid = [&](std::string_view input,
                                    const parse_options& options,
                                    const char* label) {
        const auto baseline = build(input, options);
        for (const unsigned char fill : fills) {
          const std::string storage = padded_fill_storage(input, fill);
          const std::string_view view{storage.data(), input.size()};
          const auto actual = build_padded(view, options);
          const std::string context =
              std::string{label} + " size=" + std::to_string(input.size()) +
              " fill=" + std::to_string(static_cast<unsigned>(fill));
          expect_scanner_outcome_equal(baseline, actual, context);
        }
      };

      // Exact 129-byte documents place a one-byte final block at offset 128.
      const std::string nul(1, '\0');
      const std::vector<std::string> exact_129 = {
          std::string(128, ' ') + "1",
          std::string(127, ' ') + "[]",
          std::string(127, ' ') + "{}",
          "\"" + std::string(127, 'a') + "\"",
          "\"" + std::string(125, 'a') + "\\n\"",
          std::string(127, ' ') + "\"\\",
          std::string(128, ' ') + "\"",
          std::string(128, ' ') + "]",
          std::string(128, ' ') + "x",
          std::string(128, ' ') + nul,
          std::string(127, ' ') + "\"" + nul,
          std::string(126, ' ') + "\"" + nul + "\"",
          std::string(125, ' ') + "\"\\q\"",
          std::string(126, ' ') + "\"\x01\"",
          std::string(126, ' ') + "\"\xC3\"",
          std::string(116, ' ') + "{\"a\":1,\"a\":2}",
      };
      for (const std::string& input : exact_129) {
        check(input.size() == std::size_t{129},
              "exact 129-byte document");
        for (const parse_options& options : variants) {
          expect_solid(input, options, "exact 129");
        }
      }

      // Every logical tail length after two full blocks, including 32-byte
      // and 64-byte boundaries.
      for (std::size_t tail = 1; tail <= 63; ++tail) {
        const std::size_t size = 128 + tail;
        const std::vector<std::string> inputs = {
            std::string(size - 1, ' ') + "1",
            "\"" + std::string(size - 2, 'a') + "\"",
            std::string(size - 1, ' ') + "]",
            std::string(size - 2, ' ') + "\"\\",
            std::string(size - 3, ' ') + "\"" + nul + "\"",
        };
        for (const std::string& input : inputs) {
          check(input.size() == size, "tail-boundary document size");
          for (const unsigned char fill : fills) {
            const std::string storage = padded_fill_storage(input, fill);
            const std::string_view view{storage.data(), input.size()};
            const auto baseline = build(input);
            const auto actual = build_padded(view);
            const std::string context =
                "tail=" + std::to_string(tail) + " size=" +
                std::to_string(size) + " fill=" +
                std::to_string(static_cast<unsigned>(fill));
            expect_scanner_outcome_equal(baseline, actual, context);
          }
        }
      }

      // Block boundaries around 32/64-byte tails and exact multiples.
      for (const std::size_t size : {32U, 33U, 63U, 64U, 65U, 95U, 96U,
                                     97U, 127U, 128U, 129U, 130U, 160U,
                                     161U, 191U, 192U, 193U, 224U, 225U,
                                     255U, 256U, 257U}) {
        const std::vector<std::string> inputs = {
            std::string(size - 1, ' ') + "1",
            "\"" + std::string(size - 2, 'a') + "\"",
            "\"" + std::string(size - 4, 'a') + "\\n\"",
            std::string(size - 1, ' ') + "]",
            std::string(size - 3, ' ') + "\"" + nul + "\"",
            std::string(size - 13, ' ') + "{\"a\":1,\"a\":2}",
        };
        for (const std::string& input : inputs) {
          check(input.size() == size, "boundary document size");
          for (const parse_options& options : variants) {
            expect_solid(input, options, "block boundary");
          }
        }
      }
    }};

// @test scanner.padded.ignored_padding_decisions
[[maybe_unused]] static const registrar test_scanner_padded_ignored_padding{
    "scanner.padded.ignored_padding_decisions", [] {
      // A quote in the padding must not terminate a truncated string.
      const std::string truncated = "\"" + std::string(63, 'a');
      for (unsigned variant = 0; variant < kScannerPaddingVariants; ++variant) {
        const std::string storage = padded_storage(truncated, variant);
        const std::string_view view{storage.data(), truncated.size()};
        auto parsed = build_padded(view);
        check(!parsed.has_value(),
              "quote padding must not terminate string");
        if (parsed) {
          continue;
        }
        check_eq(parsed.error().offset, std::size_t{0});
        check_eq(parsed.error().message, std::string{"unterminated string"});
        check_eq(static_cast<int>(parsed.error().code),
                 static_cast<int>(error_code::invalid_string));
        check_eq(parsed.error().line, std::uint32_t{1});
        check_eq(parsed.error().column, std::uint32_t{1});
      }

      // A backslash/quote in the padding must not complete a truncated escape.
      const std::string truncated_escape = "\"abc\\";
      for (unsigned variant = 0; variant < kScannerPaddingVariants; ++variant) {
        const std::string storage =
            padded_storage(truncated_escape, variant);
        const std::string_view view{storage.data(), truncated_escape.size()};
        auto baseline = build(truncated_escape);
        auto actual = build_padded(view);
        expect_scanner_outcome_equal(baseline, actual, "truncated escape");
        check(!actual.has_value(),
              "padding must not complete truncated escape");
      }

      // Padding that looks like trailing data or extra depth must be ignored.
      const std::string scalar = "null";
      for (unsigned variant = 0; variant < kScannerPaddingVariants; ++variant) {
        const std::string storage = padded_storage(scalar, variant);
        const std::string_view view{storage.data(), scalar.size()};
        auto parsed = build_padded(view);
        if (!parsed) {
          fail("padding triggered trailing data or syntax error");
        }
        check_eq(parsed->size(), std::size_t{1});
        check_eq(parsed->at(0).begin, std::uint32_t{0});
        check_eq(parsed->at(0).end, std::uint32_t{4});
      }

      // Padding control bytes and invalid UTF-8 must not fail a valid string,
      // and valid bytes at the logical tail keep exact token bounds.
      const std::string string_doc = "\"" + std::string(62, 'q') + "\"";
      for (unsigned variant = 0; variant < kScannerPaddingVariants; ++variant) {
        const std::string storage = padded_storage(string_doc, variant);
        const std::string_view view{storage.data(), string_doc.size()};
        auto parsed = build_padded(view);
        if (!parsed) {
          fail("control/UTF-8 padding affected valid string");
        }
        check_eq(parsed->size(), std::size_t{1});
        check_eq(parsed->at(0).begin, std::uint32_t{0});
        check_eq(parsed->at(0).end,
                 static_cast<std::uint32_t>(string_doc.size()));
        check_eq(static_cast<int>(parsed->at(0).kind),
                 static_cast<int>(token_kind::string));
      }

      // Raw NUL padding outside the logical size is ignored; NUL inside the
      // logical input remains an error matching build().
      const std::string nul_input = std::string("null\0", 5);
      expect_padded_parity(nul_input, parse_options{}, "nul input");
      const std::string nul_view_storage = padded_storage("null", 0);
      const std::string_view nul_view{nul_view_storage.data(), 4};
      auto nul_parsed = build_padded(nul_view);
      if (!nul_parsed) {
        fail("null padding after scalar failed");
      }
      check_eq(nul_parsed->size(), std::size_t{1});
    }};

#if defined(__unix__) || defined(__APPLE__)
// Places payload at the end of a readable page followed by a PROT_NONE page
// so any read past input.size() faults.
class guarded_payload {
 public:
  explicit guarded_payload(std::string_view payload) {
    const long raw_page = ::sysconf(_SC_PAGESIZE);
    if (raw_page <= 0) {
      return;
    }
    page_size_ = static_cast<std::size_t>(raw_page);
    if (payload.size() > page_size_) {
      return;
    }
    void* mapping = ::mmap(nullptr, page_size_ * 2, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
      return;
    }
    mapping_ = mapping;
    char* base = static_cast<char*>(mapping_);
    if (::mprotect(base + page_size_, page_size_, PROT_NONE) != 0) {
      close_mapping();
      return;
    }
    char* const destination = base + page_size_ - payload.size();
    data_ = destination;
    size_ = payload.size();
    if (!payload.empty()) {
      std::memcpy(destination, payload.data(), payload.size());
    }
  }
  ~guarded_payload() { close_mapping(); }
  guarded_payload(const guarded_payload&) = delete;
  guarded_payload& operator=(const guarded_payload&) = delete;

  bool valid() const noexcept { return mapping_ != nullptr; }
  std::string_view view() const noexcept {
    return {data_, data_ == nullptr ? std::size_t{0} : size_};
  }

 private:
  void close_mapping() noexcept {
    if (mapping_ != nullptr) {
      ::munmap(mapping_, page_size_ * 2);
      mapping_ = nullptr;
    }
  }

  void* mapping_ = nullptr;
  std::size_t page_size_ = 0;
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};
#endif

// @test scanner.padded.guard_page_unpadded_safety
[[maybe_unused]] static const registrar test_scanner_padded_guard_page{
    "scanner.padded.guard_page_unpadded_safety", [] {
#if defined(__unix__) || defined(__APPLE__)
      std::vector<std::string> inputs;
      inputs.emplace_back("");
      inputs.emplace_back(" ");
      inputs.emplace_back("null");
      inputs.emplace_back("{\"k\":[1,2,3],\"s\":\"x\\n\"}");
      for (const std::size_t length : {30U, 31U, 32U, 33U, 62U, 63U,
                                       64U, 65U, 126U, 127U, 128U}) {
        inputs.push_back("\"" + std::string(length, 'g') + "\"");
        inputs.push_back("\"" + std::string(length, 't'));
        inputs.push_back("[" + std::string(length, ' ') + "]");
      }
      inputs.push_back("\"abc\\");
      inputs.push_back("\"bad\\q\"");
      inputs.push_back("\"ctl\x01\"");
      inputs.push_back("\"utf\xC3\"");
      inputs.push_back(std::string(520, '[') + "1" + std::string(520, ']'));
      inputs.push_back("{\"a\":1} trailing");
      inputs.push_back("01");
      inputs.push_back(std::string("\"a\0b\"", 5));

      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      const parse_options variants[] = {parse_options{}, trailing, reject,
                                        first_wins, lenient_utf8};

      for (const std::string& input : inputs) {
        guarded_payload guarded{std::string_view{input}};
        if (!guarded.valid()) {
          continue;
        }
        // Unpadded build/scan_only must never touch the PROT_NONE page.
        for (const parse_options& options : variants) {
          auto baseline = build(input, options);
          auto actual = build(guarded.view(), options);
          expect_scanner_outcome_equal(baseline, actual,
                                       "guarded unpadded build");
        }
        auto baseline_default = build(input);
        auto scan = scan_only(guarded.view());
        expect_scanner_outcome_equal(baseline_default, scan,
                                     "guarded scan_only");
      }
#endif
    }};

}  // namespace

