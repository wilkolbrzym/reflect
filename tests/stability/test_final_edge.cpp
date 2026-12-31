#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <cstring>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::json::clean::canonical;
using reflect::json::clean::canonical_options;
using reflect::json::clean::conflict_policy;
using reflect::json::clean::digest;
using reflect::json::clean::fingerprint;
using reflect::json::clean::merge;
using reflect::json::clean::merge_options;
using reflect::json::clean::minify;
using reflect::json::clean::pretty;
using reflect::json::clean::pretty_options;
using reflect::json::clean::prune;
using reflect::json::clean::prune_options;
using reflect::json::clean::shape;
using reflect::json::scanner::structural_index;
using reflect::json::scanner::token;
using reflect::json::scanner::token_kind;
using reflect::json::write_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::check_ne;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char byte : values) {
    out.push_back(static_cast<char>(byte));
  }
  return out;
}

template <class T>
T ok(reflect::engine::result<T> value, std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return std::move(*value);
}

document dom_ok(std::string_view input, const parse_options& options = {}) {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail("expected DOM parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
void expect_error(const reflect::engine::result<T>& value,
                  std::size_t offset, error_code code,
                  std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const error& got = value.error();
  if (got.offset != offset || got.code != code ||
      std::string_view{got.message} != message) {
    fail(std::string{what} + " wrong error: got " +
         reflect::test::describe(got) + " code " +
         std::to_string(static_cast<unsigned int>(got.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

template <class T>
void expect_code_at(const reflect::engine::result<T>& value,
                    std::size_t offset, error_code code,
                    std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const error& got = value.error();
  if (got.offset != offset || got.code != code) {
    fail(std::string{what} + " wrong error: got " +
         reflect::test::describe(got) + " code " +
         std::to_string(static_cast<unsigned int>(got.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

void expect_location(const error& got, std::size_t offset, error_code code,
                     std::uint32_t line, std::uint32_t column,
                     std::string_view what) {
  if (got.offset != offset || got.code != code || got.line != line ||
      got.column != column) {
    fail(std::string{what} + " wrong located error: got " +
         reflect::test::describe(got) + " code " +
         std::to_string(static_cast<unsigned int>(got.code)) +
         " line " + std::to_string(got.line) + " column " +
         std::to_string(got.column) + " expected offset " +
         std::to_string(offset) + " line " + std::to_string(line) +
         " column " + std::to_string(column));
  }
}

std::string double_text(std::string_view lexeme) {
  double parsed = 0.0;
  const auto [ptr, ec] = std::from_chars(
      lexeme.data(), lexeme.data() + lexeme.size(), parsed,
      std::chars_format::general);
  if (ec != std::errc{} || ptr != lexeme.data() + lexeme.size()) {
    return "<from_chars>";
  }
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), parsed);
  if (result.ec != std::errc{}) {
    return "<to_chars>";
  }
  return std::string(buffer, result.ptr);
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

structural_index scan_ok(std::string_view input,
                         const parse_options& options = {},
                         std::string_view what = "scan") {
  auto parsed = reflect::json::scanner::build(input, options);
  if (!parsed) {
    fail(std::string{what} + " failed for " + quote(input) + ": " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void compare_tapes(std::string_view input, const structural_index& left,
                   const structural_index& right, std::string_view what) {
  if (left.size() != right.size()) {
    fail(std::string{what} + " tape size mismatch for " + quote(input) +
         ": " + std::to_string(left.size()) + " vs " +
         std::to_string(right.size()));
  }
  for (std::size_t i = 0; i < left.size(); ++i) {
    const token& a = left.at(i);
    const token& b = right.at(i);
    if (a.begin != b.begin || a.end != b.end ||
        a.subtree_end != b.subtree_end || a.count != b.count ||
        a.kind != b.kind) {
      fail(std::string{what} + " token " + std::to_string(i) +
           " mismatch for " + quote(input) + ": begin " +
           std::to_string(a.begin) + "/" + std::to_string(b.begin) +
           " end " + std::to_string(a.end) + "/" + std::to_string(b.end) +
           " subtree " + std::to_string(a.subtree_end) + "/" +
           std::to_string(b.subtree_end) + " count " +
           std::to_string(a.count) + "/" + std::to_string(b.count));
    }
  }
}

void validate_tape(std::string_view input, const structural_index& index,
                   std::string_view what) {
  check(!index.empty(), std::string{what} + ": tape non-empty");
  for (std::size_t i = 0; i < index.size(); ++i) {
    const token& item = index.at(i);
    check(item.begin < item.end, std::string{what} + ": begin < end");
    check(item.end <= input.size(), std::string{what} + ": end in bounds");
    check(item.subtree_end <= index.size(),
          std::string{what} + ": subtree_end in bounds");
    if (item.is_container()) {
      check(item.subtree_end > i, std::string{what} + ": subtree advances");
      check(item.begin < item.end, std::string{what} + ": container span");
      const char open = input[item.begin];
      const char close = input[item.end - 1];
      if (item.kind == token_kind::array) {
        check(open == '[' && close == ']',
              std::string{what} + ": array brackets");
      } else {
        check(open == '{' && close == '}',
              std::string{what} + ": object braces");
      }
    } else if (item.is_string()) {
      check(input[item.begin] == '"' && input[item.end - 1] == '"',
            std::string{what} + ": string quotes");
    } else {
      check(item.subtree_end == 0, std::string{what} + ": scalar subtree");
    }
  }
  if (index.at(0).is_container()) {
    check_eq(index.at(0).subtree_end, index.size());
  } else {
    check_eq(index.at(0).subtree_end, std::uint32_t{0});
  }
}

// @test final.scanner.boundary_parity
[[maybe_unused]] static const registrar test_final_scanner_boundary{
    "final.scanner.boundary_parity", [] {
      std::string escaped = R"json(line\nquote\"slash\\tab\tu\u00e9pair\ud83d\ude00)json";
      const std::string raw_utf8 =
          std::string{"caf"} + bytes({0xC3, 0xA9}) + " " +
          bytes({0xF0, 0x9F, 0x98, 0x80});
      std::string backslashes;
      for (int i = 0; i < 12; ++i) {
        backslashes += "\\\\";
      }
      const std::string bodies[] = {
          std::string(140, 'q'), escaped, raw_utf8, backslashes};
      const char* numbers[] = {"0", "-0", "1.5e+2", "-123.456E-7"};
      const char* keys[] = {"a", "pad", "k"};
      parse_options fallback;
      fallback.allow_trailing = true;
      for (std::size_t pad = 0; pad <= 70; ++pad) {
        const std::string& body = bodies[pad % 4];
        const std::string& body2 = bodies[(pad + 2) % 4];
        std::string input;
        input.reserve(512);
        input += "{\"";
        input += keys[pad % 3];
        input += "\":\"";
        input.append(pad, 'x');
        input += body;
        input += "\",\"b\":";
        input += numbers[pad % 4];
        input += ",\"c\":[true,false,null],\"d\":{\"e\":\"";
        input.append(pad / 2, 'y');
        input += body2;
        input += "\"}}";
        const structural_index fast = scan_ok(input, {}, "fast boundary");
        const structural_index slow =
            scan_ok(input, fallback, "fallback boundary");
        compare_tapes(input, fast, slow, "boundary");
        validate_tape(input, fast, "boundary tape");
        check_eq(fast.size(), std::size_t{14});
        const token& root = fast.at(0);
        check_eq(root.kind, token_kind::object);
        check_eq(root.count, std::uint32_t{4});
        check_eq(fast.at(6).kind, token_kind::array);
        check_eq(fast.at(6).count, std::uint32_t{3});
        const token& first_string = fast.at(2);
        check(first_string.is_string(), "first value is string");
        check_eq(input.substr(first_string.begin,
                              first_string.end - first_string.begin),
                 "\"" + std::string(pad, 'x') + body + "\"");
        const token& value_key = fast.at(1);
        check_eq(input.substr(value_key.begin, value_key.end - value_key.begin),
                 "\"" + std::string{keys[pad % 3]} + "\"");
        const bool expect_escaped =
            body.find('\\') != std::string::npos;
        check_eq(first_string.kind == token_kind::string_escaped,
                 expect_escaped);
      }
      const structural_index alias =
          ok(reflect::json::scanner::scan_only("{\"a\":[1,2]}"),
             "scan_only alias");
      check_eq(alias.size(), std::size_t{5});
    }};

// @test final.scanner.number_literal_and_backslash
[[maybe_unused]] static const registrar test_final_scanner_numbers{
    "final.scanner.number_literal_and_backslash", [] {
      const std::string valid[] = {
          "0", "-0", "1", "-1", "10", "1.0", "1e0", "1E+0", "1e-0",
          "-12.34e+56", "123456789012345678901234567890",
          "1.7976931348623157e308", "5e-324", "0.0000000000000000001"};
      for (const std::string& text : valid) {
        const structural_index index = scan_ok(text, {}, "valid number");
        check_eq(index.size(), std::size_t{1});
        check_eq(index.at(0).kind, token_kind::number);
        check_eq(index.at(0).begin, std::uint32_t{0});
        check_eq(index.at(0).end,
                 static_cast<std::uint32_t>(text.size()));
        const document dom = dom_ok(text);
        check(dom.root().is_number(), "DOM number");
      }
      struct number_case {
        const char* input;
        std::size_t offset;
        const char* message;
      };
      const number_case numbers[] = {
          {"01", 1, "invalid number: leading zero"},
          {"-01", 2, "invalid number: leading zero"},
          {"1.", 2, "invalid number: expected fraction digit"},
          {"1.e2", 2, "invalid number: expected fraction digit"},
          {"1e", 2, "invalid number: expected exponent digit"},
          {"1e+", 3, "invalid number: expected exponent digit"},
          {"1e-", 3, "invalid number: expected exponent digit"},
          {"-", 1, "invalid number"},
          {"--1", 1, "invalid number"},
          {"+1", 0, "invalid number"},
          {".5", 0, "invalid number"},
          {"1.2.3", 3, "invalid number"},
          {"0x10", 1, "invalid number"},
          {"1e++2", 3, "invalid number: expected exponent digit"},
      };
      for (const number_case& item : numbers) {
        auto built = reflect::json::scanner::build(item.input);
        expect_error(built, item.offset, error_code::invalid_number,
                     item.message, item.input);
        auto dom = reflect::json::parse(item.input);
        check(!dom.has_value(), "DOM rejects " + std::string{item.input});
        const std::string_view number_input{item.input};
        auto trailing = reflect::json::scanner::build(
            item.input, parse_options{.allow_trailing = true});
        if (number_input == "1.2.3" || number_input == "0x10") {
          check(trailing.has_value(),
                "allow_trailing accepts numeric prefix " + std::string{number_input});
          if (trailing) {
            check_eq(trailing->size(), std::size_t{1});
            check_eq(trailing->at(0).kind, token_kind::number);
            check_eq(trailing->at(0).end,
                     number_input == "1.2.3" ? std::uint32_t{3}
                                             : std::uint32_t{1});
          }
        } else {
          check(!trailing.has_value(),
                "allow_trailing still rejects number " + std::string{number_input});
          if (!trailing) {
            check_eq(trailing.error().offset, item.offset);
            check_eq(trailing.error().code, error_code::invalid_number);
          }
        }
      }
      struct literal_case {
        const char* input;
        std::size_t offset;
      };
      const literal_case literals[] = {
          {"tru", 0}, {"truex", 0}, {"fals", 0}, {"falsey", 0},
          {"nul", 0}, {"nullz", 0}, {"TRUE", 0}, {"NaN", 0},
          {"Infinity", 0}, {"\\", 0},   {"[\\]", 1},
          {"{\"a\":\\}", 5}, {"[1,\\]", 3}};
      for (const literal_case& item : literals) {
        auto built = reflect::json::scanner::build(item.input);
        expect_error(built, item.offset, error_code::invalid_literal,
                     "invalid literal", item.input);
        auto dom = reflect::json::parse(item.input);
        check(!dom.has_value(), "DOM rejects literal " +
                                    std::string{item.input});
        auto trailing = reflect::json::scanner::build(
            item.input, parse_options{.allow_trailing = true});
        if (!trailing.has_value()) {
          check_eq(trailing.error().code, error_code::invalid_literal);
        }
      }
      auto backslash_key =
          reflect::json::scanner::build("{\"a\":1,\\}");
      expect_error(backslash_key, 7, error_code::syntax,
                   "expected object key string", "backslash in key slot");
      auto backslash_key_trailing = reflect::json::scanner::build(
          "{\"a\":1,\\}", parse_options{.allow_trailing = true});
      check(!backslash_key_trailing.has_value(),
            "backslash key slot rejected with trailing");
    }};

// @test final.scanner.depth_bounds_and_hard_clamp
[[maybe_unused]] static const registrar test_final_scanner_depth{
    "final.scanner.depth_bounds_and_hard_clamp", [] {
      parse_options one;
      one.max_depth = 1;
      const structural_index root_array = scan_ok("[]", one, "depth one");
      check_eq(root_array.size(), std::size_t{1});
      const structural_index root_object = scan_ok("{}", one, "depth one obj");
      check_eq(root_object.at(0).kind, token_kind::object);
      auto nested = reflect::json::scanner::build("[[]]", one);
      expect_error(nested, 1, error_code::max_depth,
                   "maximum nesting depth exceeded", "nested depth one");
      auto nested_object = reflect::json::scanner::build("{\"a\":{}}", one);
      expect_error(nested_object, 5, error_code::max_depth,
                   "maximum nesting depth exceeded", "nested object");
      parse_options two;
      two.max_depth = 2;
      const structural_index allowed = scan_ok("[[]]", two, "depth two");
      check_eq(allowed.size(), std::size_t{2});
      check_eq(allowed.at(0).count, std::uint32_t{1});
      check_eq(allowed.at(1).subtree_end, std::uint32_t{2});
      auto too_deep = reflect::json::scanner::build("[[[]]]", two);
      expect_error(too_deep, 2, error_code::max_depth,
                   "maximum nesting depth exceeded", "depth three");
      parse_options zero;
      zero.max_depth = 0;
      check(scan_ok("42", zero, "depth zero scalar").size() == 1,
            "scalar ignores depth zero");
      auto zero_array = reflect::json::scanner::build("[]", zero);
      expect_error(zero_array, 0, error_code::max_depth,
                   "maximum nesting depth exceeded", "depth zero array");

      parse_options huge;
      huge.max_depth = 100000;
      const std::string open_4097(4097, '[');
      auto over = reflect::json::scanner::build(open_4097, huge);
      expect_error(over, 4096, error_code::max_depth,
                   "maximum nesting depth exceeded", "clamped overflow");
      std::string closed_4096(4096, '[');
      closed_4096.append(4096, ']');
      const structural_index maxed =
          scan_ok(closed_4096, huge, "clamped max exact");
      check_eq(maxed.size(), std::size_t{4096});
      check_eq(maxed.at(0).begin, std::uint32_t{0});
      check_eq(maxed.at(0).end, std::uint32_t{8192});
      check_eq(maxed.at(0).subtree_end, std::uint32_t{4096});
      check_eq(maxed.at(0).count, std::uint32_t{1});
      const token& deepest = maxed.at(4095);
      check_eq(deepest.begin, std::uint32_t{4095});
      check_eq(deepest.end, std::uint32_t{4097});
      check_eq(deepest.count, std::uint32_t{0});
      check_eq(deepest.subtree_end, std::uint32_t{4096});
      auto explicit_bound = reflect::json::scanner::build(
          closed_4096, parse_options{.max_depth = 4096});
      check(explicit_bound.has_value(), "explicit 4096 accepted");
      auto one_more = reflect::json::scanner::build(
          closed_4096 + "", parse_options{.max_depth = 4095});
      check(!one_more.has_value(), "4095 rejects 4096 nesting");
      if (!one_more) {
        check_eq(one_more.error().code, error_code::max_depth);
        check_eq(one_more.error().offset, std::size_t{4095});
      }
    }};

// @test final.scanner.duplicates_escaped_and_lenient
[[maybe_unused]] static const registrar test_final_scanner_duplicates{
    "final.scanner.duplicates_escaped_and_lenient", [] {
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto plain = reflect::json::scanner::build(R"({"a":1,"a":2})", reject);
      expect_error(plain, 7, error_code::duplicate_key,
                   "duplicate object key", "plain duplicate");
      if (!plain) {
        expect_location(plain.error(), 7, error_code::duplicate_key, 1, 8,
                        "plain duplicate location");
      }
      auto escaped =
          reflect::json::scanner::build(R"({"\u0062":1,"b":2})", reject);
      expect_error(escaped, 12, error_code::duplicate_key,
                   "duplicate object key", "escaped duplicate");
      auto nested = reflect::json::scanner::build(
          R"({"o":{"k":1},"a":[{"k":2}]})", reject);
      check(nested.has_value(), "distinct nested scopes accepted");
      auto nested_dup = reflect::json::scanner::build(
          R"({"o":{"k":1,"\u006b":2}})", reject);
      check(!nested_dup.has_value(), "nested escaped duplicate rejected");
      if (!nested_dup) {
        check_eq(nested_dup.error().code, error_code::duplicate_key);
        check_eq(nested_dup.error().offset, std::size_t{12});
      }
      const std::string escaped_dup = R"({"a":1,"\u0061":2})";
      auto rejected = reflect::json::scanner::build(escaped_dup, reject);
      expect_error(rejected, 7, error_code::duplicate_key,
                   "duplicate object key", "ascii escaped duplicate");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      const structural_index first_tape =
          scan_ok(escaped_dup, first, "first wins tape");
      const structural_index last_tape =
          scan_ok(escaped_dup, last, "last wins tape");
      compare_tapes(escaped_dup, first_tape, last_tape, "duplicate policies");
      check_eq(first_tape.size(), std::size_t{5});
      check_eq(first_tape.at(0).count, std::uint32_t{2});
      check_eq(first_tape.at(1).kind, token_kind::string);
      check_eq(first_tape.at(3).kind, token_kind::string_escaped);
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string raw_keys =
          bytes({'{', '"', 0xFF, '"', ':', '1', ',', '"', 0xC3, '"', ':', '2',
                 '}'});
      const structural_index lenient_tape =
          scan_ok(raw_keys, lenient, "lenient distinct keys");
      check_eq(lenient_tape.at(0).count, std::uint32_t{2});
      lenient.duplicates = duplicate_keys::reject;
      const std::string duplicate_raw =
          bytes({'{', '"', 0xFF, '"', ':', '1', ',', '"', 0xFF, '"', ':', '2',
                 '}'});
      auto bad = reflect::json::scanner::build(duplicate_raw, lenient);
      expect_error(bad, 7, error_code::duplicate_key,
                   "duplicate object key", "lenient duplicate invalid utf8");
      auto bad_escaped = reflect::json::scanner::build(
          escaped_dup, lenient);
      expect_error(bad_escaped, 7, error_code::duplicate_key,
                   "duplicate object key", "lenient escaped duplicate");
      const std::string raw_invalid_value =
          bytes({'{', '"', 'a', '"', ':', '"', 0xFF, '\\', 'n', '"', '}'});
      auto lenient_ok = reflect::json::scanner::build(raw_invalid_value,
                                                      lenient);
      check(lenient_ok.has_value(), "lenient escaped raw value accepted");
      if (lenient_ok) {
        check_eq(lenient_ok->size(), std::size_t{3});
        check_eq(lenient_ok->at(2).kind, token_kind::string_escaped);
      }
      auto distinct_bad_keys = reflect::json::scanner::build(
          bytes({'{', '"', 0xFF, '"', ':', '1', ',', '"', 0xFE, '"', ':', '2',
                 '}'}),
          lenient);
      check(distinct_bad_keys.has_value(), "distinct invalid keys accepted");
    }};

// @test final.scanner.tape_invariants_and_trailing
[[maybe_unused]] static const registrar test_final_scanner_tape{
    "final.scanner.tape_invariants_and_trailing", [] {
      const std::string doc =
          " \n{\"a\" : [ 1 , \"x\\n\" , {\"b\":true} ] , \"c\" : null } \r\n";
      const structural_index index = scan_ok(doc, {}, "complex tape");
      validate_tape(doc, index, "complex");
      check_eq(index.size(), std::size_t{10});
      check_eq(index.at(0).kind, token_kind::object);
      check_eq(index.at(0).count, std::uint32_t{2});
      check_eq(index.at(2).kind, token_kind::array);
      check_eq(index.at(2).count, std::uint32_t{3});
      check_eq(index.at(5).kind, token_kind::object);
      check_eq(index.at(5).count, std::uint32_t{1});
      check_eq(index.at(4).kind, token_kind::string_escaped);
      check_eq(index.at(7).kind, token_kind::true_value);
      const structural_index scalar = scan_ok("42", {}, "scalar tape");
      validate_tape("42", scalar, "scalar");
      check_eq(scalar.at(0).subtree_end, std::uint32_t{0});
      const structural_index empty_obj = scan_ok("{}", {}, "empty object");
      validate_tape("{}", empty_obj, "empty object");
      check_eq(empty_obj.at(0).subtree_end, std::uint32_t{1});

      auto trailing = reflect::json::scanner::build("[1] xyz");
      expect_error(trailing, 4, error_code::trailing_data,
                   "trailing data after JSON value", "trailing data");
      parse_options allowed;
      allowed.allow_trailing = true;
      const structural_index trailing_ok =
          scan_ok("[1] xyz", allowed, "trailing allowed");
      validate_tape("[1] xyz", trailing_ok, "trailing allowed");
      check_eq(trailing_ok.size(), std::size_t{2});
      check_eq(trailing_ok.at(0).end, std::uint32_t{3});
      check_eq(trailing_ok.at(1).end, std::uint32_t{2});
      const structural_index prefix_num =
          scan_ok("1x", allowed, "prefix number");
      check_eq(prefix_num.size(), std::size_t{1});
      check_eq(prefix_num.at(0).end, std::uint32_t{1});
      const structural_index prefix_true =
          scan_ok("truex", allowed, "prefix true");
      check_eq(prefix_true.at(0).end, std::uint32_t{4});
      const structural_index prefix_null =
          scan_ok("null!", allowed, "prefix null");
      check_eq(prefix_null.at(0).end, std::uint32_t{4});
      const structural_index prefix_ws =
          scan_ok("null \t rest", allowed, "prefix whitespace");
      check_eq(prefix_ws.at(0).end, std::uint32_t{4});
      auto root_prefix_invalid =
          reflect::json::scanner::build("tru", allowed);
      expect_error(root_prefix_invalid, 0, error_code::invalid_literal,
                   "invalid literal", "root prefix invalid");
      const structural_index ignoring_space = ok(
          reflect::json::scanner::build("{\"a\":1} junk [", allowed),
          "trailing junk allowed");
      validate_tape("{\"a\":1} junk [", ignoring_space,
                    "ignoring trailing junk");
      check_eq(ignoring_space.at(0).end, std::uint32_t{7});
      auto empty = reflect::json::scanner::build("");
      expect_error(empty, 0, error_code::unexpected_eof,
                   "unexpected end of input", "empty scanner input");
      auto spaces = reflect::json::scanner::build(" \t\r\n");
      expect_error(spaces, 4, error_code::unexpected_eof,
                   "unexpected end of input", "spaces scanner input");
      const structural_index alias =
          ok(reflect::json::scanner::scan_only(doc), "scan_only complex");
      compare_tapes(doc, index, alias, "scan_only");
    }};

// @test final.scanner.lenient_utf8_escaped_parity
[[maybe_unused]] static const registrar test_final_scanner_lenient{
    "final.scanner.lenient_utf8_escaped_parity", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options fallback = lenient;
      fallback.allow_trailing = true;
      struct utf8_case {
        std::string raw;
        std::string decoded;
        std::size_t error_offset;
      };
      std::vector<utf8_case> cases;
      cases.push_back({bytes({'"', 'a', 0xFF, 'b', '"'}),
                       bytes({'a', 0xFF, 'b'}), 2});
      cases.push_back({bytes({'"', 0xC3, '"'}), bytes({0xC3}), 1});
      cases.push_back({bytes({'"', 0xC0, 0xAF, '"'}),
                       bytes({0xC0, 0xAF}), 1});
      cases.push_back({bytes({'"', 0x80, '"'}), bytes({0x80}), 1});
      cases.push_back({bytes({'"', 0xED, 0xA0, 0x80, '"'}),
                       bytes({0xED, 0xA0, 0x80}), 1});
      cases.push_back({bytes({'"', 'x', 0xFF, '\\', 'n', '\\', 'u', '0', '0',
                              'e', '9', '"'}),
                       bytes({'x', 0xFF, '\n', 0xC3, 0xA9}), 2});
      cases.push_back({bytes({'"', 0xF4, 0x90, 0x80, 0x80, '\\', 't', '"'}),
                       bytes({0xF4, 0x90, 0x80, 0x80, '\t'}), 1});
      for (const utf8_case& item : cases) {
        auto strict = reflect::json::scanner::build(item.raw);
        check(!strict.has_value(), "strict rejects " + quote(item.raw));
        if (!strict) {
          check_eq(strict.error().code, error_code::invalid_utf8);
          check_eq(strict.error().offset, item.error_offset);
        }
        const structural_index fast =
            scan_ok(item.raw, lenient, "lenient fast utf8");
        const structural_index slow =
            scan_ok(item.raw, fallback, "lenient fallback utf8");
        compare_tapes(item.raw, fast, slow, "lenient utf8");
        check_eq(fast.size(), std::size_t{1});
        check_eq(fast.at(0).kind,
                 item.raw.find('\\') != std::string::npos
                     ? token_kind::string_escaped
                     : token_kind::string);
        const document dom = dom_ok(item.raw, lenient);
        check_eq(dom.root().as_string(), std::string_view{item.decoded});
        auto ondemand = reflect::json::ondemand::parse(item.raw, lenient);
        check(ondemand.has_value(), "ondemand lenient utf8");
        if (ondemand) {
          check_eq(ondemand->root().as_string(),
                   std::string_view{item.decoded});
        }
        auto strict_dom = reflect::json::parse(item.raw);
        check(!strict_dom.has_value(), "strict DOM rejects invalid utf8");
      }
      const std::string key_input =
          bytes({'{', '"', 0xFF, '"', ':', '"', '\\', 'u', '0', '0', 'e',
                 '9', '"', '}'});
      const document key_dom = dom_ok(key_input, lenient);
      const std::string key_bytes = bytes({0xFF});
      const document checked = dom_ok(
          bytes({'{', '"', 0xFF, '"', ':', '7', '}'}), lenient);
      check_eq(checked.root()[key_bytes].as_int64(), std::int64_t{7});
      check_eq(key_dom.root()[key_bytes].as_string(),
               std::string_view{bytes({0xC3, 0xA9})});
      auto esc_key = reflect::json::scanner::build(key_input, lenient);
      check(esc_key.has_value(), "lenient key with escaped value");
      const std::string control = bytes({'"', 'a', 0x01, '"'});
      auto control_strict = reflect::json::scanner::build(control);
      expect_error(control_strict, 2, error_code::invalid_string,
                   "invalid control character in string", "raw control");
      auto control_lenient = reflect::json::scanner::build(control, lenient);
      expect_error(control_lenient, 2, error_code::invalid_string,
                   "invalid control character in string",
                   "raw control lenient");
      auto lone = reflect::json::scanner::build(R"("\ud800")", lenient);
      expect_error(lone, 1, error_code::invalid_escape,
                   "missing low surrogate in \\u escape", "lone surrogate");
      auto bad_escape = reflect::json::scanner::build(R"("\q")", lenient);
      expect_error(bad_escape, 1, error_code::invalid_escape,
                   "invalid escape sequence", "escape still rejected");
    }};

// @test final.clean.canonical_number_extremes
[[maybe_unused]] static const registrar test_final_canonical_numbers{
    "final.clean.canonical_number_extremes", [] {
      check_eq(ok(canonical("0"), "zero"), std::string{"0"});
      check_eq(ok(canonical("-0"), "negative zero"), std::string{"0"});
      check_eq(ok(canonical("-0.0"), "negative zero float"),
               std::string{"0"});
      check_eq(ok(canonical("-0e0"), "negative zero exponent"),
               std::string{"0"});
      check_eq(ok(canonical("0e999999999999999999"), "zero huge exponent"),
               std::string{"0"});
      check_eq(ok(canonical("9223372036854775807"), "int64 max"),
               std::string{"9223372036854775807"});
      check_eq(ok(canonical("-9223372036854775808"), "int64 min"),
               std::string{"-9223372036854775808"});
      check_eq(ok(canonical("9007199254740993"), "above double precision"),
               std::string{"9007199254740993"});
      check_eq(ok(canonical("-9007199254740993"), "negative exact"),
               std::string{"-9007199254740993"});
      check_eq(ok(canonical("9223372036854775808"), "int64 overflow float"),
               double_text("9223372036854775808"));
      check_eq(ok(canonical("-9223372036854775809"), "negative overflow"),
               double_text("-9223372036854775809"));
      check_eq(ok(canonical("18446744073709551615"), "uint64 max to double"),
               double_text("18446744073709551615"));
      check_eq(ok(canonical("5e-324"), "denorm min"),
               double_text("5e-324"));
      check_eq(ok(canonical("2.2250738585072014e-308"), "normal min"),
               double_text("2.2250738585072014e-308"));
      check_eq(ok(canonical("1.7976931348623157e308"), "double max"),
               double_text("1.7976931348623157e308"));
      check_eq(ok(canonical("1.0000000000000002"), "shortest fraction"),
               double_text("1.0000000000000002"));
      check_eq(ok(canonical("0.30000000000000004"), "rounding shortest"),
               double_text("0.30000000000000004"));
      check_eq(ok(canonical("123.4500"), "trailing zeros"),
               std::string{"123.45"});
      check_eq(ok(canonical("1E+0"), "exponent zero"), std::string{"1"});
      check_eq(ok(canonical("1e+2"), "exponent positive"),
               std::string{"100"});
      check_eq(ok(canonical("-2.5e-1"), "fraction exponent"),
               std::string{"-0.25"});
      const std::string zero_underflow = "0." + std::string(350, '0') + "1";
      check_eq(ok(canonical(zero_underflow), "decimal underflow"),
               std::string{"0"});
      check_eq(ok(canonical("1e-400"), "exponent underflow"),
               std::string{"0"});
      check_eq(ok(canonical("-1e-400"), "negative underflow"),
               std::string{"0"});
      check_eq(ok(canonical("[1e-400,-1e-400,0e999]"), "underflow array"),
               std::string{"[0,0,0]"});
      const std::vector<std::string> normalized = {
          "9223372036854775807", "-9223372036854775808",
          "9223372036854775808", "5e-324",
          double_text("1.7976931348623157e308"), "1.0000000000000002",
          "123.45", "1", "100", "-0.25"};
      for (const std::string& text : normalized) {
        check_eq(ok(canonical(text), "idempotent number"), text);
      }
      expect_error(canonical("1e309"), 0, error_code::number_out_of_range,
                   "number out of range", "overflow exponent");
      expect_error(canonical("-1e309"), 0, error_code::number_out_of_range,
                   "number out of range", "negative overflow");
      expect_error(canonical("1.7976931348623159e308"), 0,
                   error_code::number_out_of_range, "number out of range",
                   "overflow max double");
      expect_error(canonical("[0, 1e999]"), 4,
                   error_code::number_out_of_range, "number out of range",
                   "nested overflow");
      auto multiline = canonical("[0,\n 1e999]");
      check(!multiline.has_value(), "multiline overflow fails");
      if (!multiline) {
        expect_location(multiline.error(), 5,
                        error_code::number_out_of_range, 2, 2,
                        "multiline overflow location");
        check_eq(multiline.error().message,
                 std::string{"number out of range"});
      }
      auto nested = canonical(R"({"a":[1, 1e400]})");
      check(!nested.has_value(), "nested object overflow fails");
      if (!nested) {
        expect_location(nested.error(), 9,
                        error_code::number_out_of_range, 1, 10,
                        "nested overflow location");
      }
      auto huge_pos = canonical("1e999999999999999999999999");
      expect_error(huge_pos, 0, error_code::number_out_of_range,
                   "number out of range", "huge positive exponent");
    }};

// @test final.clean.canonical_strings_and_unsigned_order
[[maybe_unused]] static const registrar test_final_canonical_strings{
    "final.clean.canonical_strings_and_unsigned_order", [] {
      check_eq(ok(canonical(R"("a\/b")"), "slash escape"),
               std::string{"\"a/b\""});
      check_eq(ok(canonical(R"("q\"\\\b\f\n\r\t")"), "standard escapes"),
               std::string{R"("q\"\\\b\f\n\r\t")"});
      const std::string raw_utf8 =
          std::string{"caf"} + bytes({0xC3, 0xA9});
      check_eq(ok(canonical("\"" + raw_utf8 + "\""), "raw utf8 unchanged"),
               "\"" + raw_utf8 + "\"");
      const std::string expected_unicode =
          "\"A" + bytes({0xC3, 0xA9, 0xF0, 0x9F, 0x98, 0x80}) + "\"";
      check_eq(ok(canonical(R"("\u0041\u00e9\ud83d\ude00")"),
                  "decoded unicode"),
               expected_unicode);
      canonical_options ascii;
      ascii.ascii_only = true;
      check_eq(ok(canonical(R"("\u0041\u00e9\ud83d\ude00")", ascii),
                  "ascii unicode"),
               std::string{R"("A\u00e9\ud83d\ude00")"});
      check_eq(ok(canonical("\"" + raw_utf8 + "\"", ascii),
                  "ascii raw utf8"),
               std::string{"\"caf\\u00e9\""});
      check_eq(ok(canonical(R"("\u0000\u001f\u007f\u0080")", ascii),
                  "ascii controls"),
               std::string{"\"\\u0000\\u001f\x7f\\u0080\""});
      const std::string raw_del_and_c1 =
          std::string{"\""} + bytes({0x7F, 0xC2, 0x80}) + "\"";
      check_eq(ok(canonical(R"("\u007f\u0080")"), "raw del c1"),
               raw_del_and_c1);
      check_eq(ok(canonical("\"" + raw_utf8 + "\"", canonical_options{}),
                  "default raw utf8"),
               "\"" + raw_utf8 + "\"");
      const std::string key_input =
          R"({"z":1,"~":2,"\u007f":3,"\u0080":4,"\u00e9":5,)"
          R"("\u20ac":6,"\ud83d\ude00":7,"A":8,"":9})";
      const std::string expected_order =
          "{\"\":9,\"A\":8,\"z\":1,\"~\":2,\"" + bytes({0x7F}) + "\":3,\"" +
          bytes({0xC2, 0x80}) + "\":4,\"" + bytes({0xC3, 0xA9}) + "\":5,\"" +
          bytes({0xE2, 0x82, 0xAC}) + "\":6,\"" +
          bytes({0xF0, 0x9F, 0x98, 0x80}) + "\":7}";
      check_eq(ok(canonical(key_input), "unsigned key order"),
               expected_order);
      const std::string expected_ascii_order =
          "{\"\":9,\"A\":8,\"z\":1,\"~\":2,\"" + bytes({0x7F}) +
          "\":3,\"\\u0080\":4,\"\\u00e9\":5,\"\\u20ac\":6,"
          "\"\\ud83d\\ude00\":7}";
      check_eq(ok(canonical(key_input, ascii), "ascii key order"),
               expected_ascii_order);
      const std::string escaped_duplicate = R"({"a":1,"\u0061":2})";
      canonical_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_error(canonical(escaped_duplicate, reject), 7,
                   error_code::duplicate_key, "duplicate object key",
                   "escaped duplicate reject");
      expect_error(canonical("\"a\xff\""), 2, error_code::invalid_utf8,
                   "invalid UTF-8 sequence", "invalid raw utf8");
      expect_error(canonical(R"("\ud800")"), 1, error_code::invalid_escape,
                   "missing low surrogate in \\u escape", "high surrogate");
      expect_error(canonical(R"("\udc00")"), 1, error_code::invalid_escape,
                   "unexpected low surrogate in \\u escape",
                   "low surrogate");
      expect_error(canonical(R"("\q")"), 1, error_code::invalid_escape,
                   "invalid escape sequence", "bad escape");
      std::string multiline = "{\n  \"\\u0061\": 1,\n  \"a\": 2\n}";
      auto duplicate_multiline = canonical(multiline, reject);
      check(!duplicate_multiline.has_value(), "multiline escaped duplicate");
      if (!duplicate_multiline) {
        expect_location(duplicate_multiline.error(), 19,
                        error_code::duplicate_key, 3, 3,
                        "multiline duplicate location");
      }
    }};

// @test final.clean.canonical_duplicate_matrix
[[maybe_unused]] static const registrar test_final_canonical_duplicates{
    "final.clean.canonical_duplicate_matrix", [] {
      canonical_options first;
      first.duplicates = duplicate_keys::first_wins;
      canonical_options last;
      last.duplicates = duplicate_keys::last_wins;
      canonical_options reject;
      reject.duplicates = duplicate_keys::reject;
      struct duplicate_case {
        std::string input;
        std::string last_output;
        std::string first_output;
        std::size_t reject_offset;
      };
      const std::string unicode_key =
          "{\"\\u00e9\":1,\"" + bytes({0xC3, 0xA9}) + "\":2}";
      const std::string unicode_last =
          "{\"" + bytes({0xC3, 0xA9}) + "\":2}";
      const std::string unicode_first =
          "{\"" + bytes({0xC3, 0xA9}) + "\":1}";
      const std::vector<duplicate_case> cases = {
          {R"({"a":1,"a":2})", R"({"a":2})", R"({"a":1})", 7},
          {R"({"\u0061":1,"a":2})", R"({"a":2})", R"({"a":1})", 12},
          {R"({"o":{"k":1,"k":2},"p":{"k":3,"k":4}})",
           R"({"o":{"k":2},"p":{"k":4}})",
           R"({"o":{"k":1},"p":{"k":3}})", 12},
          {R"([{"a":1,"a":2},{"a":3}])", R"([{"a":2},{"a":3}])",
           R"([{"a":1},{"a":3}])", 8},
          {unicode_key, unicode_last, unicode_first, 12},
      };
      for (const duplicate_case& item : cases) {
        const std::string last_text =
            ok(canonical(item.input, last), "last wins duplicate");
        check_eq(last_text, item.last_output);
        const std::string first_text =
            ok(canonical(item.input, first), "first wins duplicate");
        check_eq(first_text, item.first_output);
        expect_error(canonical(item.input, reject), item.reject_offset,
                     error_code::duplicate_key, "duplicate object key",
                     "reject duplicate");
        check_eq(ok(canonical(last_text, last), "last idempotent"),
                 last_text);
        check_eq(ok(canonical(first_text, first), "first idempotent"),
                 first_text);
        check_eq(ok(canonical(ok(pretty(item.input), "pretty source")),
                    "canonical pretty"),
                 last_text);
        const std::string compact = ok(minify(item.input), "minify source");
        check_eq(ok(canonical(compact), "canonical minified"), last_text);
      }
      const std::string multiline = "{\n  \"a\": 1,\n  \"a\": 2\n}";
      auto bad = canonical(multiline, reject);
      check(!bad.has_value(), "multiline duplicate rejected");
      if (!bad) {
        expect_location(bad.error(), 14, error_code::duplicate_key, 3, 3,
                        "multiline duplicate location");
        check_eq(bad.error().message, std::string{"duplicate object key"});
      }
      check_eq(ok(canonical(R"({"a":1,"b":{"a":2}})", reject),
                  "separate scopes"),
               std::string{R"({"a":1,"b":{"a":2}})"});
      check_eq(ok(canonical(R"([{"k":1},{"k":2}])", reject),
                  "separate array objects"),
               std::string{R"([{"k":1},{"k":2}])"});
    }};

// @test final.clean.pretty_indent_sort_and_lexemes
[[maybe_unused]] static const registrar test_final_pretty_edges{
    "final.clean.pretty_indent_sort_and_lexemes", [] {
      const std::string nested =
          R"({"b": [1.50, "\u00e9", {"d": -0, "c": 1e+2}], "a": {}})";
      pretty_options four;
      four.indent = 4;
      four.trailing_newline = true;
      check_eq(ok(pretty(nested, four), "indent four"),
               std::string{"{\n    \"b\": [\n        1.50,\n"
                           "        \"\\u00e9\",\n        {\n"
                           "            \"d\": -0,\n"
                           "            \"c\": 1e+2\n        }\n"
                           "    ],\n    \"a\": {}\n}\n"});
      pretty_options sorted;
      sorted.sort_keys = true;
      const std::string duplicates = R"({"z":1,"a":2,"z":3,"a":4})";
      check_eq(ok(pretty(duplicates, sorted), "stable sorted duplicates"),
               std::string{"{\n  \"a\": 2,\n  \"a\": 4,\n  \"z\": 1,\n"
                           "  \"z\": 3\n}"});
      check_eq(ok(pretty(R"({"b":1,"\u0061":2,"A":3})", sorted),
                  "sorted escaped key"),
               std::string{"{\n  \"A\": 3,\n  \"\\u0061\": 2,\n"
                           "  \"b\": 1\n}"});
      check_eq(ok(pretty(R"({"c":{"b":1,"a":2},"a":[3,{"z":1,"y":2}]})",
                         sorted),
                  "nested sort"),
               std::string{"{\n  \"a\": [\n    3,\n    {\n      \"y\": 2,\n"
                           "      \"z\": 1\n    }\n  ],\n  \"c\": {\n"
                           "    \"a\": 2,\n    \"b\": 1\n  }\n}"});
      pretty_options zero;
      zero.indent = 0;
      check_eq(ok(pretty("[1,{\"a\":2}]", zero), "indent zero"),
               std::string{"[\n1,\n{\n\"a\": 2\n}\n]"});
      check_eq(ok(pretty("null"), "scalar null"), std::string{"null"});
      check_eq(ok(pretty("[]"), "empty array"), std::string{"[]"});
      check_eq(ok(pretty("{}", sorted), "empty object"), std::string{"{}"});
      check_eq(ok(pretty("42", pretty_options{.trailing_newline = true}),
                  "scalar trailing newline"),
               std::string{"42\n"});
      check_eq(ok(pretty("-0.5e+1", pretty_options{.indent = 8}),
                  "negative scalar"),
               std::string{"-0.5e+1"});
      const std::string lexemes =
          R"([1.50,1e+2,-0,"a\/b","\u00e9","\u000a"])";
      check_eq(ok(pretty(lexemes), "lexeme preservation"),
               std::string{"[\n  1.50,\n  1e+2,\n  -0,\n"
                           "  \"a\\/b\",\n  \"\\u00e9\",\n"
                           "  \"\\u000a\"\n]"});
      check_eq(ok(pretty(ok(pretty(nested, four), "pretty twice"), four),
                  "pretty idempotent"),
               ok(pretty(nested, four), "pretty original"));
      check_eq(ok(pretty("1e999"), "pretty preserves overflow"),
               std::string{"1e999"});
      expect_error(pretty("["), 1, error_code::unexpected_eof,
                   "unexpected end of input in array", "pretty open array");
      expect_error(pretty("{\"a\":1,}"), 7, error_code::syntax,
                   "trailing comma in object", "pretty trailing comma");
      expect_error(pretty("\"\\ud800\""), 1, error_code::invalid_escape,
                   "missing low surrogate in \\u escape",
                   "pretty lone surrogate");
      expect_error(pretty("1 2"), 2, error_code::trailing_data,
                   "trailing data after JSON value", "pretty trailing");
      expect_error(pretty("{\"a\" 1}"), 5, error_code::syntax,
                   "expected ':' after object key", "pretty missing colon");
    }};

// @test final.clean.minify_lexemes_and_errors
[[maybe_unused]] static const registrar test_final_minify_edges{
    "final.clean.minify_lexemes_and_errors", [] {
      const std::string input =
          " \n\t[ 1.50 , \" a \\t b \" , { \"k\" : \"q\\\"r\" } , "
          "null , true ] \r\n";
      check_eq(ok(minify(input), "minify complex"),
               std::string{"[1.50,\" a \\t b \",{\"k\":\"q\\\"r\"},"
                           "null,true]"});
      check_eq(ok(minify(R"(" a  b ")"), "spaces inside string"),
               std::string{R"(" a  b ")"});
      check_eq(ok(minify(R"({"a":1,"a":2})"), "duplicates"),
               std::string{R"({"a":1,"a":2})"});
      check_eq(ok(minify(R"({"a\/b":"x\u000a"})"), "escaped key value"),
               std::string{R"({"a\/b":"x\u000a"})"});
      check_eq(ok(minify("1e999"), "out of range lexeme"),
               std::string{"1e999"});
      check_eq(ok(minify(" \t\r\n [ \n\t 1 \r ] \n"), "whitespace forms"),
               std::string{"[1]"});
      check_eq(ok(minify("-0.5E+2"), "number lexeme"),
               std::string{"-0.5E+2"});
      const std::string samples[] = {
          R"({"b":[1,2],"a":{"d":true,"c":null}})",
          R"([1.50,"\u00e9",{"y":0,"x":-0.0}])",
          R"({"k":"v","k":"w","n":1e2})",
          R"([[],{},[{"b":1,"a":2}]])",
      };
      for (const std::string& sample : samples) {
        const std::string compact = ok(minify(sample), "minify sample");
        check_eq(ok(minify(compact), "minify idempotent"), compact);
        const std::string canon = ok(canonical(sample), "canonical sample");
        check_eq(ok(minify(canon), "minify canonical"), canon);
      }
      expect_error(minify(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "minify empty");
      expect_error(minify("[1,]"), 3, error_code::syntax,
                   "trailing comma in array", "minify array comma");
      expect_error(minify("{\"a\":1,}"), 7, error_code::syntax,
                   "trailing comma in object", "minify object comma");
      expect_error(minify("\"\\q\""), 1, error_code::invalid_escape,
                   "invalid escape sequence", "minify bad escape");
      expect_error(minify("\"\\ud800\""), 1, error_code::invalid_escape,
                   "missing low surrogate in \\u escape",
                   "minify lone surrogate");
      expect_error(minify("\"a\xff\""), 2, error_code::invalid_utf8,
                   "invalid UTF-8 sequence", "minify bad utf8");
      expect_error(minify("01"), 1, error_code::invalid_number,
                   "invalid number: leading zero", "minify leading zero");
      expect_error(minify("1 2"), 2, error_code::trailing_data,
                   "trailing data after JSON value", "minify trailing");
      expect_error(minify("\"unterminated"), 0, error_code::invalid_string,
                   "unterminated string", "minify unterminated string");
      expect_error(minify("{\"a\" 1}"), 5, error_code::syntax,
                   "expected ':' after object key", "minify missing colon");
      expect_error(minify("[1 2]"), 3, error_code::syntax,
                   "expected ',' or ']' in array", "minify array separator");
      expect_error(minify("{\"a\":1 \"b\":2}"), 7, error_code::syntax,
                   "expected ',' or '}' in object",
                   "minify object separator");
      expect_error(minify("{\"a\":\x01}"), 5, error_code::syntax,
                   "invalid control character", "minify control scalar");
    }};

// @test final.clean.prune_root_options_and_cascade
[[maybe_unused]] static const registrar test_final_prune_edges{
    "final.clean.prune_root_options_and_cascade", [] {
      check_eq(ok(prune("null"), "root null"), std::string{"null"});
      check_eq(ok(prune("[]"), "root array"), std::string{"[]"});
      check_eq(ok(prune("{}"), "root object"), std::string{"{}"});
      check_eq(ok(prune("null", prune_options{.remove_nulls = false}),
                  "root null keep"),
               std::string{"null"});
      prune_options keep_all;
      keep_all.remove_nulls = false;
      keep_all.remove_empty_arrays = false;
      keep_all.remove_empty_objects = false;
      check_eq(ok(prune("null", keep_all), "root null all keep"),
               std::string{"null"});
      check_eq(ok(prune(R"({"a":null,"b":[],"c":{}})", keep_all),
                  "empty containers kept"),
               std::string{R"({"a":null,"b":[],"c":{}})"});
      const std::string complex =
          R"({"a":null,"b":[],"c":{},"d":[null,[],{},[1,null,2],)"
          R"({"x":null,"y":[]}],"e":{"f":{"g":null},"h":""},"i":0,)"
          R"("j":false})";
      check_eq(ok(prune(complex), "complex prune"),
               std::string{R"({"d":[[1,2]],"e":{"h":""},"i":0,"j":false})"});
      const std::string options_input =
          R"({"a":null,"b":[],"c":{"x":null},"d":[null]})";
      check_eq(ok(prune(options_input, prune_options{.remove_nulls = false}),
                  "keep nulls only"),
               std::string{R"({"a":null,"c":{"x":null},"d":[null]})"});
      check_eq(ok(prune(options_input,
                        prune_options{.remove_nulls = true,
                                      .remove_empty_arrays = false,
                                      .remove_empty_objects = true}),
                  "keep empty arrays only"),
               std::string{R"({"b":[],"d":[]})"});
      check_eq(ok(prune(options_input,
                        prune_options{.remove_nulls = true,
                                      .remove_empty_arrays = true,
                                      .remove_empty_objects = false}),
                  "keep empty objects only"),
               std::string{R"({"c":{}})"});
      check_eq(ok(prune(R"({"a":1,"a":null})"), "last null duplicate"),
               std::string{"{}"});
      check_eq(ok(prune(R"({"a":null,"a":2})"), "last value duplicate"),
               std::string{R"({"a":2})"});
      check_eq(ok(prune(R"({"b":1,"a":null,"b":2})"), "duplicate order"),
               std::string{R"({"b":2})"});
      check_eq(ok(prune(R"({"a\nb":1,"c":null})"), "escaped key"),
               std::string{"{\"a\\nb\":1}"});
      check_eq(ok(prune(R"({"k":"a\/b"})"), "string normalization"),
               std::string{R"({"k":"a/b"})"});
      std::string large = "[";
      for (int i = 0; i < 400; ++i) {
        if (i != 0) {
          large.push_back(',');
        }
        if (i % 2 == 0) {
          large += "null";
        } else {
          large += std::to_string(i);
        }
      }
      large.push_back(']');
      const std::string pruned_large = ok(prune(large), "large prune");
      const document large_dom = dom_ok(pruned_large);
      check_eq(large_dom.root().size(), std::size_t{200});
      check_eq(large_dom.root()[0].as_int64(), std::int64_t{1});
      check_eq(large_dom.root()[199].as_int64(), std::int64_t{399});
      check_eq(ok(prune(pruned_large), "prune idempotent"),
               pruned_large);
      expect_error(prune(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "prune empty");
      expect_error(prune("["), 1, error_code::unexpected_eof,
                   "unterminated array", "prune open array");
      expect_error(prune("[1,]"), 3, error_code::syntax,
                   "expected value", "prune trailing comma");
      expect_error(prune("{\"a\":1,}"), 7, error_code::syntax,
                   "expected string key", "prune object trailing comma");
      expect_error(prune("1 2"), 2, error_code::trailing_data,
                   "unexpected trailing data", "prune trailing data");
      expect_error(prune("[1e400]"), 1, error_code::number_out_of_range,
                   "number out of range", "prune overflow");
      expect_error(prune("{\"a\":1 \"b\":2}"), 7, error_code::syntax,
                   "expected ',' or '}'", "prune object separator");
      expect_error(prune("{\"a\":}"), 5, error_code::syntax,
                   "expected value", "prune missing value");
    }};

// @test final.clean.merge_paths_policies_and_kinds
[[maybe_unused]] static const registrar test_final_merge_edges{
    "final.clean.merge_paths_policies_and_kinds", [] {
      check_eq(ok(merge(R"({"a":1,"b":2})", R"({"b":3,"c":4})"),
                  "merge default"),
               std::string{R"({"a":1,"b":3,"c":4})"});
      check_eq(ok(merge(R"({"a":1,"b":2})", R"({"b":3,"c":4})",
                        merge_options{.policy = conflict_policy::prefer_left}),
                  "merge prefer left"),
               std::string{R"({"a":1,"b":2,"c":4})"});
      check_eq(ok(merge(R"({"a":1})", R"({"a":2})",
                        merge_options{.policy = conflict_policy::prefer_right}),
                  "merge prefer right scalar"),
               std::string{R"({"a":2})"});
      auto nested_conflict = merge(
          R"({"a/b":{"c~d":1},"x":{"y":1}})",
          R"({"a/b":{"c~d":2},"x":{"y":1}})",
          merge_options{.policy = conflict_policy::reject});
      check(!nested_conflict.has_value(), "nested conflict rejected");
      if (!nested_conflict) {
        const error& got = nested_conflict.error();
        check_eq(got.code, error_code::conflict);
        check_eq(got.message, std::string{"merge conflict"});
        check_eq(got.path, std::string{"/a~1b/c~0d"});
        check_eq(got.offset, std::size_t{0});
        check_eq(got.line, std::uint32_t{0});
        check_eq(got.column, std::uint32_t{0});
      }
      auto root_conflict = merge("1", "2",
                                 merge_options{.policy = conflict_policy::reject});
      check(!root_conflict.has_value(), "root conflict");
      if (!root_conflict) {
        check_eq(root_conflict.error().code, error_code::conflict);
        check_eq(root_conflict.error().path, std::string{});
        check_eq(root_conflict.error().message, std::string{"merge conflict"});
      }
      auto object_array = merge(R"({"a":1})", "[1]",
                                merge_options{.policy = conflict_policy::reject});
      check(!object_array.has_value(), "object array conflict");
      if (!object_array) {
        check_eq(object_array.error().code, error_code::conflict);
        check_eq(object_array.error().path, std::string{});
      }
      check_eq(ok(merge("1", "2"), "default scalar right"),
               std::string{"2"});
      check_eq(ok(merge("1", "2",
                        merge_options{.policy = conflict_policy::prefer_left}),
                  "scalar left"),
               std::string{"1"});
      auto bool_conflict = merge(
          "true", "false",
          merge_options{.policy = conflict_policy::reject});
      check(!bool_conflict.has_value(), "bool conflict rejected");
      if (!bool_conflict) {
        check_eq(bool_conflict.error().code, error_code::conflict);
        check_eq(bool_conflict.error().path, std::string{});
      }
      check_eq(ok(merge("null", "null",
                        merge_options{.policy = conflict_policy::reject}),
                  "null equal"),
               std::string{"null"});
      check_eq(ok(merge("100", "100",
                        merge_options{.policy = conflict_policy::reject}),
                  "integer equal"),
               std::string{"100"});
      check_eq(ok(merge(R"({"a":1,"b":2})", R"({"b":2,"a":1})",
                        merge_options{.policy = conflict_policy::reject}),
                  "equal object different order"),
               std::string{R"({"a":1,"b":2})"});
      check_eq(ok(merge(R"([1,{"x":2}])", R"([1,{"x":2}])",
                        merge_options{.policy = conflict_policy::reject}),
                  "equal nested array"),
               std::string{R"([1,{"x":2}])"});
      auto int_float = merge(R"({"a":1})", R"({"a":1.0})",
                             merge_options{.policy = conflict_policy::reject});
      check(!int_float.has_value(), "integer float kind conflict");
      if (!int_float) {
        check_eq(int_float.error().code, error_code::conflict);
        check_eq(int_float.error().path, std::string{"/a"});
      }
      check_eq(ok(merge(R"({"a":1})", R"({"a":2.5})"), "float prefers right"),
               std::string{R"({"a":2.5})"});
      check_eq(ok(merge(R"({"o":{"a":[1,{"b":2}]}})",
                        R"({"o":{"a":[1,{"b":2}]}})",
                        merge_options{.policy = conflict_policy::reject}),
                  "deep equal structure"),
               std::string{R"({"o":{"a":[1,{"b":2}]}})"});
      auto array_reject = merge(R"({"a":[1]})", R"({"a":[2]})",
                                merge_options{.policy = conflict_policy::reject});
      check(!array_reject.has_value(), "array conflict rejected");
      if (!array_reject) {
        check_eq(array_reject.error().code, error_code::conflict);
        check_eq(array_reject.error().path, std::string{"/a"});
      }
      check_eq(ok(merge("[1,2]", "[3]"), "array default right"),
               std::string{"[3]"});
      check_eq(ok(merge("[1,2]", "[3]",
                        merge_options{.policy = conflict_policy::prefer_left}),
                  "array prefer left"),
               std::string{"[1,2]"});
      auto array_root_reject = merge(
          "[1,2]", "[3]", merge_options{.policy = conflict_policy::reject});
      check(!array_root_reject.has_value(), "root array conflict");
      if (!array_root_reject) {
        check_eq(array_root_reject.error().path, std::string{});
      }
      check_eq(ok(merge("[1,2]", "[3]",
                        merge_options{.policy = conflict_policy::prefer_right,
                                      .concat_arrays = true}),
                  "concat arrays"),
               std::string{"[1,2,3]"});
      check_eq(ok(merge("[1]", "[1]",
                        merge_options{.policy = conflict_policy::prefer_right,
                                      .concat_arrays = true}),
                  "concat equal arrays"),
               std::string{"[1,1]"});
      check_eq(ok(merge(R"({"a":[1],"b":2})", R"({"a":[3],"c":4})",
                        merge_options{.policy = conflict_policy::prefer_right,
                                      .concat_arrays = true}),
                  "nested concat"),
               std::string{R"({"a":[1,3],"b":2,"c":4})"});
      check_eq(ok(merge("[]", "[]",
                        merge_options{.policy = conflict_policy::reject,
                                      .concat_arrays = false}),
                  "equal empty arrays"),
               std::string{"[]"});
      check_eq(ok(merge("{}", R"({"a":1})"), "empty left object"),
               std::string{R"({"a":1})"});
      check_eq(ok(merge(R"({"a":1})", "{}"), "empty right object"),
               std::string{R"({"a":1})"});
      check_eq(ok(merge(R"({"k":"a\/b"})", R"({"z":null})"),
                  "string normalization"),
               std::string{R"({"k":"a/b","z":null})"});
      expect_error(merge("{", "{}"), 1, error_code::unexpected_eof,
                   "unterminated object", "merge left parse error");
      expect_error(merge("{}", "[1,]"), 3, error_code::syntax,
                   "expected value", "merge right parse error");
      expect_error(merge("1e999", "{}"), 0, error_code::number_out_of_range,
                   "number out of range", "merge left overflow");
      expect_error(merge("{}", R"({"a":1e999})"), 5,
                   error_code::number_out_of_range, "number out of range",
                   "merge right overflow");
    }};

// @test final.clean.fingerprint_and_shape_edges
[[maybe_unused]] static const registrar test_final_fingerprint_shape{
    "final.clean.fingerprint_and_shape_edges", [] {
      const digest null_digest = ok(fingerprint("null"), "fingerprint null");
      check_eq(null_digest.value, fnv1a64("null"));
      check_eq(null_digest.hex(), hex64(fnv1a64("null")));
      check_eq(null_digest.hex().size(), std::size_t{16});
      check_eq(null_digest, digest{fnv1a64("null")});
      check_ne(null_digest, digest{fnv1a64("false")});
      check_eq(ok(fingerprint(" 0 \n"), "fingerprint spaced zero").value,
               fnv1a64("0"));
      const std::string raw_key_value =
          "{\"a\":1,\"k\":\"" + bytes({0xC3, 0xA9}) + "\"}";
      const std::string escaped_key_value =
          R"({"a":1,"k":"\u00e9"})";
      const std::vector<std::pair<std::string, std::string>> equivalents = {
          {R"({"b":2,"a":1})", R"({"a":1,"b":2})"},
          {R"({"a":1,"a":2})", R"({"a":2})"},
          {raw_key_value, escaped_key_value},
          {R"([1.0,1e0,1])", "[1,1,1]"},
          {"1e-400", "0"},
          {"-0", "0"},
          {"  \t{\n\"x\" : 1}\r\n", R"({"x":1})"},
          {R"("\u0041")", R"("A")"},
      };
      for (const auto& pair : equivalents) {
        const digest left = ok(fingerprint(pair.first), "left digest");
        const digest right = ok(fingerprint(pair.second), "right digest");
        check_eq(left.value, right.value);
        check_eq(left.hex(), right.hex());
        const std::string canon = ok(canonical(pair.first), "canonical");
        check_eq(left.value, fnv1a64(canon));
        check_eq(left.hex(), hex64(left.value));
      }
      const std::vector<std::pair<std::string, std::string>> distinct = {
          {R"({"a":1})", R"({"a":2})"},
          {"[true]", "[false]"},
          {R"("a")", R"("b")"},
          {R"({"ab":1})", R"({"a":1})"},
          {"[]", "{}"},
          {"0", "0.1"},
      };
      for (const auto& pair : distinct) {
        auto left = fingerprint(pair.first);
        auto right = fingerprint(pair.second);
        check(left.has_value() == right.has_value(),
              "distinct fingerprint parse parity");
        if (left && right) {
          check_ne(left->value, right->value);
          check_ne(left->hex(), right->hex());
        }
      }
      expect_error(fingerprint(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "fingerprint empty");
      expect_error(fingerprint("1e400"), 0,
                   error_code::number_out_of_range, "number out of range",
                   "fingerprint overflow");
      expect_error(fingerprint("[1,]"), 3, error_code::syntax,
                   "trailing comma in array", "fingerprint trailing comma");
      expect_error(fingerprint("\"a\xff\""), 2, error_code::invalid_utf8,
                   "invalid UTF-8 sequence", "fingerprint bad utf8");

      check_eq(ok(shape("null"), "shape null"),
               std::string{R"({"type":"null"})"});
      check_eq(ok(shape("true"), "shape bool"),
               std::string{R"({"type":"boolean"})"});
      check_eq(ok(shape("1"), "shape int"),
               std::string{R"({"type":"integer"})"});
      check_eq(ok(shape("1.5"), "shape number"),
               std::string{R"({"type":"number"})"});
      check_eq(ok(shape(R"("s")"), "shape string"),
               std::string{R"({"type":"string"})"});
      check_eq(ok(shape("[]"), "shape empty array"),
               std::string{R"({"type":"array"})"});
      check_eq(ok(shape("[1,2]"), "shape int array"),
               std::string{R"({"type":"array","items":{"type":"integer"}})"});
      check_eq(ok(shape("[1,2.5]"), "shape number array"),
               std::string{R"({"type":"array","items":{"type":"number"}})"});
      check_eq(ok(shape(R"([1,"x"])"), "shape mixed array"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
      check_eq(ok(shape("[[1],[2.5]]"), "shape nested numbers"),
               std::string{R"({"type":"array","items":{"type":"array",)"
                           R"("items":{"type":"number"}}})"});
      check_eq(ok(shape("[[],[1]]"), "shape empty then int"),
               std::string{R"({"type":"array","items":{"type":"array",)"
                           R"("items":{"type":"integer"}}})"});
      check_eq(ok(shape(R"({"b":1,"a":"x"})"), "shape object sorted"),
               std::string{R"({"type":"object","fields":{"a":{"type":"string"},)"
                           R"("b":{"type":"integer"}},"required":["a","b"]})"});
      check_eq(ok(shape(R"([{"a":1,"b":2},{"a":3,"c":4}])"),
                  "shape required intersection"),
               std::string{R"({"type":"array","items":{"type":"object",)"
                           R"("fields":{"a":{"type":"integer"},)"
                           R"("b":{"type":"integer"},"c":{"type":"integer"}},)"
                           R"("required":["a"]}})"});
      check_eq(ok(shape(R"([{"a":1},{"a":2.5}])"), "shape int number merge"),
               std::string{R"({"type":"array","items":{"type":"object",)"
                           R"("fields":{"a":{"type":"number"}},)"
                           R"("required":["a"]}})"});
      check_eq(ok(shape(R"([{"a":1},{"a":true}])"), "shape mixed field"),
               std::string{R"({"type":"array","items":{"type":"object",)"
                           R"("fields":{"a":{"type":"mixed"}},)"
                           R"("required":["a"]}})"});
      check_eq(ok(shape(R"({"x":[{"y":[1,true]}]})"), "shape deep"),
               std::string{R"({"type":"object","fields":{"x":{"type":"array",)"
                           R"("items":{"type":"object","fields":{"y":)"
                           R"({"type":"array","items":{"type":"mixed"}}},)"
                           R"("required":["y"]}}},"required":["x"]})"});
      const std::string escaped_shape_input =
          "{\"a\\nb\":1,\"\\u00e9\":2}";
      const std::string escaped_key_output =
          "{\"type\":\"object\",\"fields\":{\"a\\nb\":{\"type\":\"integer\"},"
          "\"" + bytes({0xC3, 0xA9}) +
          "\":{\"type\":\"integer\"}},\"required\":[\"a\\nb\",\"" +
          bytes({0xC3, 0xA9}) + "\"]}";
      check_eq(ok(shape(escaped_shape_input), "shape escaped keys"),
               escaped_key_output);
      const std::string spaced_shape =
          "{\n  \"b\" : [ 1, 2 ],\n  \"a\" : null\n}";
      check_eq(ok(shape(spaced_shape), "shape whitespace invariant"),
               ok(shape(R"({"a":null,"b":[1,2]})"), "shape compact"));
      expect_error(shape(""), 0, error_code::unexpected_eof,
                   "unexpected end of input", "shape empty");
      expect_error(shape("["), 1, error_code::unexpected_eof,
                   "unterminated array", "shape open array");
      expect_error(shape("{\"a\":1,}"), 7, error_code::syntax,
                   "expected string key", "shape trailing comma");
      expect_error(shape("1 2"), 2, error_code::trailing_data,
                   "unexpected trailing data", "shape trailing");
      expect_error(shape("[1e400]"), 1,
                   error_code::number_out_of_range, "number out of range",
                   "shape overflow");
    }};

// @test final.clean.error_code_location_consistency
[[maybe_unused]] static const registrar test_final_error_consistency{
    "final.clean.error_code_location_consistency", [] {
      const auto check_scanner_group =
          [](std::string_view input, std::size_t offset, error_code code,
             std::string_view message, std::uint32_t line,
             std::uint32_t column) {
            auto verify = [&](const auto& result, std::string_view what) {
              if (result) {
                fail(std::string{what} + " unexpectedly succeeded for " +
                     quote(input));
              }
              const error& got = result.error();
              if (got.offset != offset || got.code != code ||
                  std::string_view{got.message} != message ||
                  got.line != line || got.column != column) {
                fail(std::string{what} + " wrong error for " + quote(input) +
                     ": got offset " + std::to_string(got.offset) +
                     " code " +
                     std::to_string(static_cast<unsigned int>(got.code)) +
                     " line " + std::to_string(got.line) + " col " +
                     std::to_string(got.column) + " message " +
                     quote(got.message));
              }
            };
            verify(minify(input), "minify");
            verify(pretty(input), "pretty");
            verify(canonical(input), "canonical");
            verify(fingerprint(input), "fingerprint");
            verify(pretty(input, pretty_options{.sort_keys = true}),
                   "pretty sorted");
            verify(canonical(input, canonical_options{.ascii_only = true}),
                   "canonical ascii");
          };
      check_scanner_group("[1,]", 3, error_code::syntax,
                          "trailing comma in array", 1, 4);
      const std::string bad_object = "{\n  \"a\": 1,\n  \"b\": }\n";
      const std::size_t close_brace = bad_object.find('}');
      check_scanner_group(bad_object, close_brace, error_code::syntax,
                          "unexpected token", 3, 8);
      check_scanner_group("[1,\n", 4, error_code::unexpected_eof,
                          "unexpected end of input in array", 2, 1);
      check_scanner_group("01", 1, error_code::invalid_number,
                          "invalid number: leading zero", 1, 2);
      check_scanner_group("\"a\xff\"", 2, error_code::invalid_utf8,
                          "invalid UTF-8 sequence", 1, 3);
      check_scanner_group("{\"a\" 1}", 5, error_code::syntax,
                          "expected ':' after object key", 1, 6);
      const auto check_parser_group =
          [](std::string_view input, std::size_t offset, error_code code,
             std::string_view message, std::uint32_t line,
             std::uint32_t column) {
            auto verify = [&](const auto& result, std::string_view what) {
              if (result) {
                fail(std::string{what} + " unexpectedly succeeded for " +
                     quote(input));
              }
              const error& got = result.error();
              if (got.offset != offset || got.code != code ||
                  std::string_view{got.message} != message ||
                  got.line != line || got.column != column) {
                fail(std::string{what} + " wrong error for " + quote(input) +
                     ": got offset " + std::to_string(got.offset) +
                     " code " +
                     std::to_string(static_cast<unsigned int>(got.code)) +
                     " line " + std::to_string(got.line) + " col " +
                     std::to_string(got.column) + " message " +
                     quote(got.message));
              }
            };
            verify(prune(input), "prune");
            verify(shape(input), "shape");
            verify(merge(input, "{}"), "merge left");
            verify(merge("{}", input), "merge right");
          };
      check_parser_group("[1,]", 3, error_code::syntax, "expected value", 1,
                         4);
      check_parser_group(bad_object, close_brace, error_code::syntax,
                         "expected value", 3, 8);
      check_parser_group("[1,\n", 4, error_code::unexpected_eof,
                         "unexpected end of input", 2, 1);
      check_parser_group("{\"a\":1,}", 7, error_code::syntax,
                         "expected string key", 1, 8);
      check_parser_group("01", 1, error_code::invalid_number,
                         "leading zero in number", 1, 2);
      check_parser_group("1 2", 2, error_code::trailing_data,
                         "unexpected trailing data", 1, 3);
      check_parser_group("[1e400]", 1, error_code::number_out_of_range,
                         "number out of range", 1, 2);
    }};

// @test final.api.dom_pointer_find_and_errors
[[maybe_unused]] static const registrar test_final_api_dom_pointer{
    "final.api.dom_pointer_find_and_errors", [] {
      const std::string input =
          "{\n"
          "  \"a/b\": {\"c~d\": 5, \"\": 7},\n"
          "  \"arr\": [10, {\"x/y\": \"z\"}],\n"
          "  \"s\": \"text\",\n"
          "  \"n\": null\n"
          "}";
      const document doc = dom_ok(input);
      check_eq(ok(reflect::json::get_path<int>(doc, "/a~1b/c~0d"),
                  "dom slash tilde"),
               std::int64_t{5});
      check_eq(ok(reflect::json::get_path<int>(doc, "/a~1b/"), "dom empty key"),
               std::int64_t{7});
      check_eq(ok(reflect::json::get_path<std::string>(doc, "/arr/1/x~1y"),
                  "dom array obj"),
               std::string{"z"});
      check_eq(ok(reflect::json::get_path<int>(doc, "/arr/0"), "dom array int"),
               std::int64_t{10});
      const auto root = reflect::json::find_path(doc, "");
      check(root.has_value() && root->is_object(), "find_path empty root");
      const auto found = reflect::json::find_path(doc, "/arr/1/x~1y");
      check(found.has_value(), "find_path escaped array object");
      if (found) {
        check_eq(found->as_string(), std::string_view{"z"});
      }
      const auto empty_pointer = reflect::json::find_path(doc, "");
      check(empty_pointer.has_value() && empty_pointer->is_object(),
            "find_path empty pointer root");
      const auto escaped_slash =
          reflect::json::find_path(doc, "/a~1b/c~0d");
      check(escaped_slash.has_value() &&
                escaped_slash->as_int64() == 5,
            "find_path escaped value");
      const auto empty_key_path = reflect::json::find_path(doc, "/a~1b/");
      check(empty_key_path.has_value() &&
                empty_key_path->as_int64() == 7,
            "find_path empty key");
      const auto invalid_path =
          reflect::json::find_path(doc, "/does/not/exist");
      check(!invalid_path.has_value(), "find_path missing invalid");
      check_eq(doc.root()["a/b"]["c~d"].as_int64(), std::int64_t{5});
      check_eq(doc.root()["a/b"][""].as_int64(), std::int64_t{7});
      const auto missing = reflect::json::find_path(doc, "/a~1b/missing");
      check(!missing.has_value(), "find_path missing key");
      if (!missing) {
        const error& got = missing.error();
        check_eq(got.code, error_code::missing_key);
        check_eq(got.message, std::string{"missing key 'missing'"});
        check_eq(got.path, std::string{"/a~1b/missing"});
        check_eq(got.offset, std::size_t{0});
        check_eq(got.line, std::uint32_t{0});
        check_eq(got.column, std::uint32_t{0});
      }
      auto check_pointer_error = [&](std::string_view pointer,
                                     error_code code, std::string_view message) {
        auto result = reflect::json::find_path(doc, pointer);
        check(!result.has_value(),
              "pointer should fail: " + std::string{pointer});
        if (!result) {
          const error& got = result.error();
          if (got.code != code ||
              std::string_view{got.message} != message ||
              std::string_view{got.path} != pointer) {
            fail("pointer error mismatch for " + quote(pointer) + ": got " +
                 reflect::test::describe(got) + " path " + quote(got.path));
          }
        }
      };
      check_pointer_error("a/0", error_code::invalid_pointer,
                          "pointer must start with '/'");
      check_pointer_error("/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      check_pointer_error("/a~", error_code::invalid_pointer,
                          "invalid pointer escape");
      // Pointer escape syntax is validated for the whole pointer before
      // traversal, so an earlier missing segment or scalar cannot mask a
      // later malformed escape.
      check_pointer_error("/missing/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      check_pointer_error("/missing/a~", error_code::invalid_pointer,
                          "invalid pointer escape");
      check_pointer_error("/a~1b/missing/c~9", error_code::invalid_pointer,
                          "invalid pointer escape");
      check_pointer_error("/s/deeper/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      auto early_escape_error =
          reflect::json::get_path<int>(doc, "/missing/a~2");
      check(!early_escape_error.has_value(),
            "get_path pre-validates pointer escapes");
      if (!early_escape_error) {
        check_eq(early_escape_error.error().code,
                 error_code::invalid_pointer);
        check_eq(early_escape_error.error().message,
                 std::string{"invalid pointer escape"});
        check_eq(early_escape_error.error().path,
                 std::string{"/missing/a~2"});
      }
      check_pointer_error("/arr/01", error_code::invalid_pointer,
                          "invalid array index in pointer");
      check_pointer_error("/arr/-1", error_code::invalid_pointer,
                          "invalid array index in pointer");
      check_pointer_error("/arr/x", error_code::invalid_pointer,
                          "invalid array index in pointer");
      check_pointer_error("/arr/999999999999999999999999999999",
                          error_code::invalid_pointer,
                          "invalid array index in pointer");
      check_pointer_error("/arr/2", error_code::out_of_range,
                          "array index out of range");
      check_pointer_error("/s/deeper", error_code::type_mismatch,
                          "pointer step into scalar value");
      auto conversion = reflect::json::get_path<int>(doc, "/s");
      check(!conversion.has_value(), "dom get_path conversion error");
      if (!conversion) {
        check_eq(conversion.error().code, error_code::type_mismatch);
        check_eq(conversion.error().path, std::string{"/s"});
      }
      auto key_error = reflect::json::get<int>(doc, "a/b");
      check(!key_error.has_value(), "get escaped key type mismatch");
      if (!key_error) {
        check_eq(key_error.error().code, error_code::type_mismatch);
        check_eq(key_error.error().path, std::string{"/a~1b"});
      }
      auto nested_key = reflect::json::get<int>(doc.root()["a/b"], "c~d");
      check(nested_key.has_value() && *nested_key == 5,
            "nested get escaped key");

      const std::size_t scalar_offset = input.find("\"text\"");
      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "ondemand multiline parse");
      if (od) {
        check_eq(ok(od->get_path<int>("/a~1b/c~0d"), "od slash tilde"),
                 std::int64_t{5});
        check_eq(ok(od->root().get_path<int>("/a~1b/"), "od empty key"),
                 std::int64_t{7});
        check_eq(ok(od->root().get_path<std::string>("/arr/1/x~1y"),
                    "od array obj"),
                 std::string{"z"});
        check_eq(od->root()["a/b"]["c~d"].as_int64(), std::int64_t{5});
        check(od->root().find("a/b").has_value(), "find escaped key");
        check(od->root().contains("a/b"), "contains escaped key");
        const std::size_t object_offset = input.find("{\"c~d\"");
        const std::size_t array_offset = input.find('[');
        auto od_error = [&](std::string_view pointer, error_code code,
                            std::string_view message, std::size_t offset,
                            std::uint32_t line, std::uint32_t column) {
          auto result = od->root().get_path<int>(pointer);
          check(!result.has_value(),
                "ondemand pointer should fail: " + std::string{pointer});
          if (!result) {
            const error& got = result.error();
            if (got.code != code ||
                std::string_view{got.message} != message ||
                std::string_view{got.path} != pointer ||
                got.offset != offset || got.line != line ||
                got.column != column) {
              fail("ondemand pointer error mismatch for " +
                   quote(pointer) + ": got " +
                   reflect::test::describe(got) + " path " +
                   quote(got.path) + " line " + std::to_string(got.line) +
                   " col " + std::to_string(got.column));
            }
          }
        };
        od_error("/a~1b/missing", error_code::missing_key,
                 "missing key 'missing'", object_offset, 2, 10);
        od_error("a", error_code::invalid_pointer,
                 "pointer must start with '/'", 0, 1, 1);
        od_error("/a~3", error_code::invalid_pointer,
                 "invalid pointer escape", 0, 1, 1);
        od_error("/arr/01", error_code::invalid_pointer,
                 "invalid array index in pointer", array_offset, 3, 10);
        od_error("/arr/2", error_code::out_of_range,
                 "array index out of range", array_offset, 3, 10);
        od_error("/s/deeper", error_code::type_mismatch,
                 "pointer step into scalar value", scalar_offset, 4, 8);
        auto bad_convert = od->get_path<int>("/s");
        check(!bad_convert.has_value(), "ondemand conversion error");
        if (!bad_convert) {
          check_eq(bad_convert.error().code, error_code::type_mismatch);
          check_eq(bad_convert.error().path, std::string{"/s"});
          check_eq(bad_convert.error().offset, scalar_offset);
        }
      }

      auto owning =
          reflect::json::ondemand::parse_owning(std::string{input});
      check(owning.has_value(), "owning parse");
      if (owning) {
        check_eq(owning->root()["a/b"]["c~d"].as_int64(), std::int64_t{5});
        check_eq(ok(owning->get_path<int>("/a~1b/c~0d"), "owning get_path"),
                 std::int64_t{5});
        check_eq(ok(owning->get_path<int>("/arr/0"), "owning array path"),
                 std::int64_t{10});
        check_eq(ok(owning->get<std::string>("s"), "owning key get"),
                 std::string{"text"});
        check_eq(owning->at("/arr/1/x~1y").as_string(), std::string_view{"z"});
        check_eq(owning->as_document().get_path<int>("/arr/0").value(),
                 std::int64_t{10});
        auto own_bad = owning->get_path<int>("/s");
        check(!own_bad.has_value(), "owning conversion error");
        if (!own_bad) {
          check_eq(own_bad.error().code, error_code::type_mismatch);
          check_eq(own_bad.error().path, std::string{"/s"});
          check_eq(own_bad.error().offset, scalar_offset);
        }
        auto own_missing = owning->get<int>("missing");
        check(!own_missing.has_value(), "owning missing key");
        if (!own_missing) {
          check_eq(own_missing.error().code, error_code::missing_key);
          check_eq(own_missing.error().path, std::string{"/missing"});
          check_eq(own_missing.error().message,
                   std::string{"missing key 'missing'"});
        }
        auto own_pointer = owning->get_path<int>("/arr/01");
        check(!own_pointer.has_value(), "owning bad pointer");
        if (!own_pointer) {
          check_eq(own_pointer.error().code, error_code::invalid_pointer);
          check_eq(own_pointer.error().path, std::string{"/arr/01"});
        }
      }
      auto first_owning =
          reflect::json::ondemand::parse_owning(std::string{input});
      check(first_owning.has_value(), "second owning parse");
      if (first_owning) {
        reflect::json::ondemand::owning_document moved =
            std::move(*first_owning);
        check_eq(moved.input(), std::string_view{input});
        check_eq(moved.root()["s"].as_string(), std::string_view{"text"});
        check_eq(ok(moved.get_path<int>("/a~1b/c~0d"), "moved owning"),
                 std::int64_t{5});
        reflect::json::ondemand::owning_document other;
        other = std::move(moved);
        check_eq(other.root()["a/b"]["c~d"].as_int64(),
                 std::int64_t{5});
        check_eq(other.input(), std::string_view{input});
      }
      static_assert(!std::is_copy_constructible_v<
                    reflect::json::ondemand::owning_document>);
      static_assert(std::is_move_constructible_v<
                    reflect::json::ondemand::owning_document>);
    }};

// @test final.api.pointer_parity_dom_ondemand
[[maybe_unused]] static const registrar test_final_api_pointer_parity{
    "final.api.pointer_parity_dom_ondemand", [] {
      const std::string input =
          R"({"a/b":{"c~d":5,"":7,"~1":"tilde-one","arr":[10,{"x/y":"z"}]},"arr":[10,{"x/y":"z"}],"s":"text","n":null,"~":{"0":"zero-key"},"01":"object-key","empty_obj":{},"empty_arr":[]})";
      const document dom = dom_ok(input);
      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "pointer parity ondemand parse");
      if (!od) {
        return;
      }

      auto expect_int_path = [&](std::string_view pointer,
                                 std::int64_t expected) {
        check_eq(ok(reflect::json::get_path<std::int64_t>(dom, pointer),
                    "DOM get_path " + std::string{pointer}),
                 expected);
        const auto dom_found = reflect::json::find_path(dom, pointer);
        check(dom_found.has_value(),
              "DOM find_path " + std::string{pointer});
        if (dom_found) {
          check_eq(dom_found->as_int64(), expected);
        }
        check_eq(ok(od->get_path<std::int64_t>(pointer),
                    "ondemand get_path " + std::string{pointer}),
                 expected);
        check_eq(ok(od->root().get_path<std::int64_t>(pointer),
                    "ondemand value get_path " + std::string{pointer}),
                 expected);
        const auto at_value = od->root().at_pointer(pointer);
        check(at_value.valid(),
              "ondemand at_pointer " + std::string{pointer});
        if (at_value.valid()) {
          check_eq(at_value.as_int64(), expected);
        }
        const auto doc_at = od->at_pointer(pointer);
        check(doc_at.valid(),
              "ondemand document at_pointer " + std::string{pointer});
        if (doc_at.valid()) {
          check_eq(doc_at.as_int64(), expected);
        }
      };
      auto expect_string_path = [&](std::string_view pointer,
                                    std::string_view expected) {
        check_eq(ok(reflect::json::get_path<std::string>(dom, pointer),
                    "DOM get_path " + std::string{pointer}),
                 std::string{expected});
        const auto dom_found = reflect::json::find_path(dom, pointer);
        check(dom_found.has_value(),
              "DOM find_path " + std::string{pointer});
        if (dom_found) {
          check_eq(dom_found->as_string(), expected);
        }
        check_eq(ok(od->get_path<std::string>(pointer),
                    "ondemand get_path " + std::string{pointer}),
                 std::string{expected});
        const auto at_value = od->root().at_pointer(pointer);
        check(at_value.valid(),
              "ondemand at_pointer " + std::string{pointer});
        if (at_value.valid()) {
          check_eq(at_value.as_string(), expected);
        }
        const auto doc_at = od->at_pointer(pointer);
        check(doc_at.valid(),
              "ondemand document at_pointer " + std::string{pointer});
        if (doc_at.valid()) {
          check_eq(doc_at.as_string(), expected);
        }
      };

      const auto dom_root = reflect::json::find_path(dom, "");
      check(dom_root.has_value() && dom_root->is_object(),
            "DOM empty pointer resolves root");
      const auto od_root = od->at_pointer("");
      check(od_root.valid() && od_root.is_object(),
            "ondemand empty pointer resolves root");
      check(od->root().at_pointer("").is_object(),
            "ondemand value empty pointer resolves root");

      expect_int_path("/a~1b/c~0d", 5);
      expect_int_path("/a~1b/", 7);
      expect_string_path("/a~1b/~01", "tilde-one");
      expect_string_path("/a~1b/arr/1/x~1y", "z");
      expect_int_path("/arr/0", 10);
      expect_string_path("/arr/1/x~1y", "z");
      expect_string_path("/~0/0", "zero-key");
      expect_string_path("/01", "object-key");
      expect_string_path("/s", "text");
      const auto dom_null = reflect::json::find_path(dom, "/n");
      check(dom_null.has_value() && dom_null->is_null(),
            "DOM pointer null value");
      const auto od_null = od->at_pointer("/n");
      check(od_null.valid() && od_null.is_null(),
            "ondemand at_pointer null value");
      check(od->at_pointer("/empty_obj").is_object(),
            "ondemand at_pointer empty object");
      check(od->at_pointer("/empty_arr").is_array(),
            "ondemand at_pointer empty array");

      const std::size_t nested_object = input.find("{\"c~d\"");
      const std::size_t top_array =
          input.find('[', input.rfind("\"arr\":[10"));
      const std::size_t empty_array =
          input.find('[', input.find("\"empty_arr\""));
      const std::size_t text_scalar = input.find("\"text\"");
      const std::size_t null_scalar = input.find("null");

      auto expect_shared_error = [&](std::string_view pointer,
                                     error_code code,
                                     std::string_view message,
                                     std::size_t od_offset) {
        const auto dom_found = reflect::json::find_path(dom, pointer);
        check(!dom_found.has_value(),
              "DOM find_path should fail " + std::string{pointer});
        if (!dom_found) {
          const error& got = dom_found.error();
          if (got.code != code ||
              std::string_view{got.message} != message ||
              std::string_view{got.path} != pointer || got.offset != 0 ||
              got.line != 0 || got.column != 0) {
            fail("DOM pointer error mismatch for " + quote(pointer) +
                 ": got " + reflect::test::describe(got) + " path " +
                 quote(got.path));
          }
        }
        const auto dom_typed = reflect::json::get_path<int>(dom, pointer);
        check(!dom_typed.has_value(),
              "DOM get_path should fail " + std::string{pointer});
        if (!dom_typed) {
          const error& got = dom_typed.error();
          if (got.code != code ||
              std::string_view{got.message} != message ||
              std::string_view{got.path} != pointer) {
            fail("DOM get_path error mismatch for " + quote(pointer) +
                 ": got " + reflect::test::describe(got) + " path " +
                 quote(got.path));
          }
        }
        auto check_od_error = [&](const auto& result,
                                  std::string_view what) {
          check(!result.has_value(),
                std::string{what} + " should fail " +
                    std::string{pointer});
          if (!result) {
            const error& got = result.error();
            if (got.code != code ||
                std::string_view{got.message} != message ||
                std::string_view{got.path} != pointer ||
                got.offset != od_offset || got.line != 1 ||
                got.column != static_cast<std::uint32_t>(od_offset + 1)) {
              fail(std::string{what} + " pointer error mismatch for " +
                   quote(pointer) + ": got " +
                   reflect::test::describe(got) + " path " +
                   quote(got.path) + " line " + std::to_string(got.line) +
                   " col " + std::to_string(got.column));
            }
          }
        };
        check_od_error(od->get_path<int>(pointer), "ondemand get_path");
        check_od_error(od->root().get_path<int>(pointer),
                       "ondemand value get_path");
        check(od->root().at_pointer(pointer).failed(),
              "ondemand value at_pointer should fail " +
                  std::string{pointer});
        check(od->root().at(pointer).failed(),
              "ondemand value at should fail " + std::string{pointer});
        check(od->at_pointer(pointer).failed(),
              "ondemand document at_pointer should fail " +
                  std::string{pointer});
        check(od->at(pointer).failed(),
              "ondemand document at should fail " +
                  std::string{pointer});
      };

      expect_shared_error("/missing/a~2", error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/missing/a~", error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/a~1b/missing/c~9",
                          error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/s/deeper/a~2", error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/arr/99/a~2", error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/~2", error_code::invalid_pointer,
                          "invalid pointer escape", 0);
      expect_shared_error("/arr/01", error_code::invalid_pointer,
                          "invalid array index in pointer", top_array);
      expect_shared_error("/arr/-", error_code::invalid_pointer,
                          "invalid array index in pointer", top_array);
      expect_shared_error("/arr/-1", error_code::invalid_pointer,
                          "invalid array index in pointer", top_array);
      expect_shared_error("/arr/x", error_code::invalid_pointer,
                          "invalid array index in pointer", top_array);
      expect_shared_error("/arr/999999999999999999999999999999",
                          error_code::invalid_pointer,
                          "invalid array index in pointer", top_array);
      expect_shared_error("/arr/2", error_code::out_of_range,
                          "array index out of range", top_array);
      expect_shared_error("/empty_arr/0", error_code::out_of_range,
                          "array index out of range", empty_array);
      expect_shared_error("/missing", error_code::missing_key,
                          "missing key 'missing'", 0);
      expect_shared_error("/a~1b/missing", error_code::missing_key,
                          "missing key 'missing'", nested_object);
      expect_shared_error("/s/deeper", error_code::type_mismatch,
                          "pointer step into scalar value", text_scalar);
      expect_shared_error("/n/deeper", error_code::type_mismatch,
                          "pointer step into scalar value", null_scalar);
      expect_shared_error("/arr/0/x", error_code::type_mismatch,
                          "pointer step into scalar value",
                          top_array + 1);

      // Leading slash diagnostics are checked explicitly for both layers.
      const auto dom_leading = reflect::json::find_path(dom, "a/0");
      check(!dom_leading.has_value(), "DOM leading slash rejected");
      if (!dom_leading) {
        const error& got = dom_leading.error();
        check_eq(got.code, error_code::invalid_pointer);
        check_eq(got.message,
                 std::string{"pointer must start with '/'"});
        check_eq(got.path, std::string{"a/0"});
        check_eq(got.offset, std::size_t{0});
        check_eq(got.line, std::uint32_t{0});
        check_eq(got.column, std::uint32_t{0});
      }
      const auto od_leading = od->get_path<int>("a/0");
      check(!od_leading.has_value(), "ondemand leading slash rejected");
      if (!od_leading) {
        const error& got = od_leading.error();
        check_eq(got.code, error_code::invalid_pointer);
        check_eq(got.message,
                 std::string{"pointer must start with '/'"});
        check_eq(got.path, std::string{"a/0"});
        check_eq(got.offset, std::size_t{0});
        check_eq(got.line, std::uint32_t{1});
        check_eq(got.column, std::uint32_t{1});
      }

      auto owning =
          reflect::json::ondemand::parse_owning(std::string{input});
      check(owning.has_value(), "pointer parity owning parse");
      if (owning) {
        check_eq(ok(owning->get_path<int>("/a~1b/c~0d"),
                    "owning parity get_path"),
                 std::int64_t{5});
        check_eq(owning->at_pointer("/a~1b/arr/1/x~1y").as_string(),
                 std::string_view{"z"});
        check_eq(owning->at("/~0/0").as_string(),
                 std::string_view{"zero-key"});
        check(owning->at_pointer("/missing/a~2").failed(),
              "owning at_pointer prevalidates escapes");
        const auto own_early = owning->get_path<int>("/missing/a~2");
        check(!own_early.has_value(),
              "owning get_path prevalidates escapes");
        if (!own_early) {
          const error& got = own_early.error();
          check_eq(got.code, error_code::invalid_pointer);
          check_eq(got.message,
                   std::string{"invalid pointer escape"});
          check_eq(got.path, std::string{"/missing/a~2"});
          check_eq(got.offset, std::size_t{0});
          check_eq(got.line, std::uint32_t{1});
          check_eq(got.column, std::uint32_t{1});
        }
      }
    }};

// @test final.api.document_accessors_dom_parity
[[maybe_unused]] static const registrar test_final_api_document_accessors_dom{
    "final.api.document_accessors_dom_parity", [] {
      const std::string object_input =
          R"({"plain":"abc","esc":"a\nb\u0041","n":5,)"
          R"("arr":[1,{"x":7}],"obj":{"k":"v"}})";
      const document dom = dom_ok(object_input);
      auto od = reflect::json::ondemand::parse(object_input);
      check(od.has_value(), "document accessors parity parse");
      if (od) {
        check_eq(static_cast<int>(od->type()),
                 static_cast<int>(dom.type()));
        check(od->type() == kind::object, "ondemand root kind object");
        check_eq(od->type() == kind::object, dom.root().is_object());
        const auto dom_root = dom.root();
        const auto od_object = od->get_object();
        check(od_object.has_value(), "ondemand root object handle");
        if (od_object) {
          check_eq(od_object->size(), dom_root.size());
          check_eq(od_object->count_elements(), dom_root.size());
        }
        check_eq(od->count_elements(), dom_root.size());
        check_eq(od->is_scalar(), dom_root.is_scalar());
        check_eq(od->get_array().has_value(), dom_root.is_array());
        check_eq(od->get_raw_json_string().has_value(),
                 dom_root.is_string());
        const auto dom_find = dom.root().find("n");
        const auto od_find = od->find_field("n");
        check(dom_find.has_value(), "DOM find");
        check(od_find.has_value(), "ondemand find_field");
        if (dom_find && od_find) {
          check_eq(dom_find->as_int64(), *od_find->get_int64());
        }
        const auto od_find_unordered = od->find_field_unordered("n");
        check(od_find_unordered.has_value(),
              "ondemand find_field_unordered parity");
        if (od_find_unordered && dom_find) {
          check_eq(dom_find->as_int64(),
                   *od_find_unordered->get_int64());
        }
        check(!od->find_field("missing").has_value(),
              "ondemand find_field missing parity");
        const auto dom_esc = dom.root()["esc"];
        const auto od_esc = od->root()["esc"].get_raw_json_string();
        check(od_esc.has_value(), "ondemand nested raw");
        if (od_esc) {
          check_eq(od_esc->value(), dom_esc.as_string());
          check_eq(od_esc->value(), std::string_view{"a\nbA"});
        }
        const auto od_esc_doc = od->find_field("esc");
        check(od_esc_doc.has_value(), "document find escaped field");
        if (od_esc_doc) {
          const auto raw = od_esc_doc->get_raw_json_string();
          check(raw.has_value(), "document find field raw");
          if (raw) {
            check_eq(raw->value(), dom_esc.as_string());
          }
        }
      }

      const std::string string_input = "\"top\\nline\\u0021\"";
      const document dom_string = dom_ok(string_input);
      auto od_string = reflect::json::ondemand::parse(string_input);
      check(od_string.has_value(), "root string parity parse");
      if (od_string) {
        check_eq(static_cast<int>(od_string->type()),
                 static_cast<int>(dom_string.type()));
        check_eq(od_string->type() == kind::string,
                 dom_string.root().is_string());
        const auto raw = od_string->get_raw_json_string();
        check(raw.has_value(), "ondemand root raw parity");
        if (raw) {
          check(raw->valid(), "root raw handle valid");
          check(raw->is_escaped(), "root raw handle escaped");
          check_eq(raw->value(), dom_string.root().as_string());
          check_eq(raw->value(), std::string_view{"top\nline!"});
          check_eq(raw->raw(),
                   std::string_view{"top\\nline\\u0021"});
          check(raw->raw().data() == string_input.data() + 1,
                "root raw points into input");
        }
        check_eq(*od_string->get_string(),
                 dom_string.root().as_string());
        const auto od_bad_array = od_string->get_array();
        check(!od_bad_array.has_value(), "string root no array");
        if (!od_bad_array) {
          check_eq(od_bad_array.error().code,
                   error_code::type_mismatch);
          check_eq(od_bad_array.error().message,
                   std::string{"expected array"});
        }
        const auto od_bad_object = od_string->get_object();
        check(!od_bad_object.has_value(), "string root no object");
        if (!od_bad_object) {
          check_eq(od_bad_object.error().code,
                   error_code::type_mismatch);
          check_eq(od_bad_object.error().message,
                   std::string{"expected object"});
        }
        check_eq(od_string->count_elements(), std::size_t{0});
        check_eq(od_string->current_depth(), std::size_t{0});
        check(od_string->current_location() == string_input.data(),
              "root string location");
      }

      const std::string array_input = "[1,2,3]";
      const document dom_array = dom_ok(array_input);
      auto od_array = reflect::json::ondemand::parse(array_input);
      check(od_array.has_value(), "root array parity parse");
      if (od_array) {
        const auto arr = od_array->get_array();
        check(arr.has_value(), "ondemand root array handle");
        if (arr) {
          check_eq(arr->size(), dom_array.root().size());
          check_eq(arr->count_elements(), dom_array.root().size());
          std::size_t index = 0;
          for (const auto element : *arr) {
            check_eq(*element.get_int64(),
                     dom_array.root()[index].as_int64());
            ++index;
          }
          check_eq(index, dom_array.root().size());
        }
        check_eq(od_array->count_elements(), dom_array.root().size());
        const auto od_bad_object = od_array->get_object();
        check(!od_bad_object.has_value(), "array root no object");
        if (!od_bad_object) {
          check_eq(od_bad_object.error().code,
                   error_code::type_mismatch);
          check_eq(od_bad_object.error().message,
                   std::string{"expected object"});
        }
        check(!od_array->get_raw_json_string().has_value(),
              "array root no raw string");
        check(!od_array->find_field("0").has_value(),
              "array root find_field missing");
      }

      const std::string number_input = " -12.5";
      const document dom_number = dom_ok(number_input);
      auto od_number = reflect::json::ondemand::parse(number_input);
      check(od_number.has_value(), "root number parity parse");
      if (od_number) {
        check_eq(*od_number->get_double(),
                 dom_number.root().as_double());
        check_eq(*od_number->get_double(), -12.5);
        check_eq(od_number->type() == kind::floating,
                 dom_number.root().is_double());
        check_eq(od_number->count_elements(), std::size_t{0});
        check_eq(od_number->is_scalar(), dom_number.root().is_scalar());
        const auto bad_array = od_number->get_array();
        check(!bad_array.has_value(), "number root no array");
        if (!bad_array) {
          check_eq(bad_array.error().code, error_code::type_mismatch);
          check_eq(bad_array.error().message,
                   std::string{"expected array"});
          check_eq(bad_array.error().offset, std::size_t{1});
          check_eq(bad_array.error().line, std::uint32_t{1});
          check_eq(bad_array.error().column, std::uint32_t{2});
        }
        check(!od_number->get_object().has_value(),
              "number root no object");
        check(!od_number->get_raw_json_string().has_value(),
              "number root no raw string");
      }
    }};

// @test final.api.dom_combined_options_and_error_format
[[maybe_unused]] static const registrar test_final_api_options_format{
    "final.api.dom_combined_options_and_error_format", [] {
      parse_options combined;
      combined.validate_utf8 = false;
      combined.allow_trailing = true;
      combined.duplicates = duplicate_keys::first_wins;
      combined.max_depth = 4;
      const std::string lenient_input = bytes(
          {'{', '"', 'k', '"', ':', '"', 0xFF, '"', ',', '"', 'k', '"', ':',
           '1', '}', ' ', 'x', 'y'});
      const document dom = dom_ok(lenient_input, combined);
      check_eq(dom.root()["k"].as_string(),
               std::string_view{bytes({0xFF})});
      check_eq(dom.root().size(), std::size_t{1});
      auto od = reflect::json::ondemand::parse(lenient_input, combined);
      check(od.has_value(), "combined ondemand parse");
      if (od) {
        check_eq(od->root()["k"].as_string(),
                 std::string_view{bytes({0xFF})});
        check_eq(od->duplicate_policy(), duplicate_keys::first_wins);
        check_eq(od->root().size(), std::size_t{2});
      }
      const structural_index tape =
          scan_ok(lenient_input, combined, "combined scanner");
      check_eq(tape.size(), std::size_t{5});
      check_eq(tape.at(0).count, std::uint32_t{2});
      const std::string deep = "[[[[[]]]]]";
      auto deep_dom = reflect::json::parse(deep, combined);
      check(!deep_dom.has_value(), "combined max_depth DOM");
      if (!deep_dom) {
        check_eq(deep_dom.error().code, error_code::max_depth);
        check_eq(deep_dom.error().offset, std::size_t{4});
      }
      auto deep_od = reflect::json::ondemand::parse(deep, combined);
      check(!deep_od.has_value(), "combined max_depth ondemand");
      if (!deep_od) {
        check_eq(deep_od.error().code, error_code::max_depth);
        check_eq(deep_od.error().offset, std::size_t{4});
      }
      auto deep_scan = reflect::json::scanner::build(deep, combined);
      check(!deep_scan.has_value(), "combined max_depth scanner");
      if (!deep_scan) {
        check_eq(deep_scan.error().code, error_code::max_depth);
        check_eq(deep_scan.error().offset, std::size_t{4});
      }
      const std::string duplicate_input = R"({"a":1,"\u0061":2})";
      const document first_dom = dom_ok(duplicate_input, parse_options{
          .duplicates = duplicate_keys::first_wins});
      check_eq(first_dom.root()["a"].as_int64(), std::int64_t{1});
      check_eq(first_dom.root().size(), std::size_t{1});
      const document last_dom = dom_ok(duplicate_input);
      check_eq(last_dom.root()["a"].as_int64(), std::int64_t{2});
      auto first_od = reflect::json::ondemand::parse(
          duplicate_input,
          parse_options{.duplicates = duplicate_keys::first_wins});
      check(first_od.has_value(), "first wins ondemand");
      if (first_od) {
        check_eq(first_od->root()["a"].as_int64(), std::int64_t{1});
        check_eq(first_od->root().size(), std::size_t{2});
        check_eq(first_od->root().key_at(0), std::string_view{"a"});
        check_eq(first_od->root().key_at(1), std::string_view{"a"});
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto reject_dom = reflect::json::parse(duplicate_input, reject);
      check(!reject_dom.has_value(), "reject DOM");
      auto reject_od = reflect::json::ondemand::parse(duplicate_input, reject);
      check(!reject_od.has_value(), "reject ondemand");
      auto reject_scan =
          reflect::json::scanner::build(duplicate_input, reject);
      check(!reject_scan.has_value(), "reject scanner");
      if (!reject_dom && !reject_od && !reject_scan) {
        check_eq(reject_dom.error().offset, std::size_t{7});
        check_eq(reject_od.error().offset, std::size_t{7});
        check_eq(reject_scan.error().offset, std::size_t{7});
        check_eq(reject_dom.error().code, error_code::duplicate_key);
        check_eq(reject_od.error().code, error_code::duplicate_key);
        check_eq(reject_scan.error().code, error_code::duplicate_key);
      }

      const std::string formatted_input =
          "{\n  \"a\": [\n    1\n  ]\n}";
      auto format_od = reflect::json::ondemand::parse(formatted_input);
      check(format_od.has_value(), "format ondemand");
      if (format_od) {
        auto bad_path = format_od->root().get_path<int>("/a/nope");
        check(!bad_path.has_value(), "format missing path");
        if (!bad_path) {
          const error& got = bad_path.error();
          check_eq(got.code, error_code::invalid_pointer);
          check_eq(got.path, std::string{"/a/nope"});
          check_eq(got.line, std::uint32_t{2});
          check_eq(got.offset, formatted_input.find('['));
          const std::string rendered =
              reflect::engine::format_error(formatted_input, got);
          const std::string prefix =
              "line 2, column 8 (byte " +
              std::to_string(formatted_input.find('[')) +
              "): invalid array index in pointer at /a/nope";
          check(rendered.starts_with(prefix), "format_error prefix");
          check(rendered.find("\n    \"a\": [\n") != std::string::npos,
                "format_error snippet");
          check(rendered.ends_with("\n         ^"), "format_error caret");
        }
        auto bad_convert = format_od->root().get_path<int>("/a/0");
        check(bad_convert.has_value() && *bad_convert == 1, "get format a 0");
        auto out_range = format_od->root().get_path<int>("/a/1");
        check(!out_range.has_value(), "format out of range");
        if (!out_range) {
          check_eq(out_range.error().code, error_code::out_of_range);
          check_eq(out_range.error().path, std::string{"/a/1"});
        }
      }
      auto canonical_bad = canonical("{\n  \"a\": 1,\n  \"b\": }\n");
      check(!canonical_bad.has_value(), "canonical malformed object");
      if (!canonical_bad) {
        const std::string bad_input = "{\n  \"a\": 1,\n  \"b\": }\n";
        const std::string rendered =
            reflect::engine::format_error(bad_input,
                                          canonical_bad.error());
        check(rendered.starts_with("line 3, column 8 (byte "),
              "canonical error location prefix");
        check(rendered.find("): unexpected token\n") != std::string::npos,
              "canonical error message");
        check(rendered.find("\n    \"b\": }\n") != std::string::npos,
              "canonical error snippet");
        check(rendered.ends_with("\n         ^"), "canonical error caret");
      }
      const document scalar_doc = dom_ok("42");
      auto object_error = reflect::json::get<int>(scalar_doc, "x");
      check(!object_error.has_value(), "get on scalar object error");
      if (!object_error) {
        check_eq(object_error.error().code, error_code::type_mismatch);
        check_eq(object_error.error().message,
                 std::string{"expected object"});
        check_eq(object_error.error().path, std::string{"/x"});
        check_eq(reflect::engine::format_error("42", object_error.error()),
                 std::string{"byte 0: expected object at /x\n  42\n  ^"});
      }
      error eof_error{3, "boom", error_code::custom};
      reflect::engine::locate_error("ab\n", eof_error);
      check_eq(reflect::engine::format_error("ab\n", eof_error),
               std::string{"line 2, column 1 (byte 3): boom"});
      error preset{0, "fixed", error_code::custom, 9, 4, "/p"};
      check_eq(reflect::engine::format_error("", preset),
               std::string{"line 9, column 4 (byte 0): fixed at /p"});
      error past_end{99, "clamped", error_code::custom};
      reflect::engine::locate_error("xy", past_end);
      check_eq(reflect::engine::format_error("xy", past_end),
               std::string{"line 1, column 3 (byte 99): clamped\n  xy\n"
                           "    ^"});
    }};

// @test final.api.serializer_options_and_invalid_bytes
[[maybe_unused]] static const registrar test_final_api_serializer{
    "final.api.serializer_options_and_invalid_bytes", [] {
      const std::string input =
          R"({"b":1,"a":{"d":"\u00e9","c":[true,null]}})";
      const document doc = dom_ok(input);
      const std::string utf8 = bytes({0xC3, 0xA9});
      check_eq(reflect::json::stringify(doc),
               "{\"b\":1,\"a\":{\"d\":\"" + utf8 +
                   "\",\"c\":[true,null]}}");
      write_options full;
      full.pretty = true;
      full.indent = 2;
      full.sort_keys = true;
      full.escape_non_ascii = true;
      full.trailing_newline = true;
      check_eq(reflect::json::stringify(doc, full),
               std::string{"{\n  \"a\": {\n    \"c\": [\n      true,\n"
                           "      null\n    ],\n    \"d\": \"\\u00e9\"\n"
                           "  },\n  \"b\": 1\n}\n"});
      write_options compact_ascii;
      compact_ascii.sort_keys = true;
      compact_ascii.escape_non_ascii = true;
      check_eq(reflect::json::stringify(doc.root(), compact_ascii),
               std::string{"{\"a\":{\"c\":[true,null],\"d\":\"\\u00e9\"},"
                           "\"b\":1}"});
      write_options zero_indent;
      zero_indent.pretty = true;
      zero_indent.indent = 0;
      const document plain = dom_ok("[1,2]");
      check_eq(reflect::json::stringify(plain, zero_indent),
               std::string{"[\n1,\n2\n]"});
      write_options trailing_only;
      trailing_only.trailing_newline = true;
      check_eq(reflect::json::stringify(dom_ok("{}"), trailing_only),
               std::string{"{}\n"});
      check_eq(reflect::json::stringify(dom_ok("[]")),
               std::string{"[]"});
      reflect::engine::builder invalid_builder;
      const std::string invalid = bytes({0xFF, 'a', 0x80, 0xC3, 0xF5});
      const std::uint32_t invalid_node = invalid_builder.make_string(invalid);
      const document invalid_doc = invalid_builder.finish(invalid_node);
      write_options escape_ascii;
      escape_ascii.escape_non_ascii = true;
      check_eq(reflect::json::stringify(invalid_doc, escape_ascii),
               std::string{"\"\\u00ffa\\u0080\\u00c3\\u00f5\""});
      check_eq(reflect::json::stringify(invalid_doc),
               "\"" + invalid + "\"");
      reflect::engine::builder partial_builder;
      const std::string partial = bytes({0xC3, 0xA9, 0xE2, 0x82});
      const std::uint32_t partial_node = partial_builder.make_string(partial);
      const document partial_doc = partial_builder.finish(partial_node);
      check_eq(reflect::json::stringify(partial_doc, escape_ascii),
               std::string{"\"\\u00e9\\u00e2\\u0082\""});
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string raw_invalid =
          bytes({'{', '"', 'k', '"', ':', '"', 0xFF, '"', '}'});
      const document raw_doc = dom_ok(raw_invalid, lenient);
      check_eq(reflect::json::stringify(raw_doc, escape_ascii),
               std::string{"{\"k\":\"\\u00ff\"}"});
      check_eq(reflect::json::stringify(raw_doc),
               raw_invalid);
      auto reparsed = reflect::json::parse(
          reflect::json::stringify(raw_doc, escape_ascii));
      check(reparsed.has_value(), "escaped invalid bytes reparse");
      if (reparsed) {
        check_eq(reparsed->root()["k"].as_string(),
                 std::string_view{bytes({0xC3, 0xBF})});
      }
      reflect::engine::builder dup_builder;
      const std::uint32_t one = dup_builder.make_int64(1);
      const std::uint32_t two = dup_builder.make_int64(2);
      const std::uint32_t three = dup_builder.make_int64(3);
      const std::uint32_t nested_dup = dup_builder.make_object(
          {{"b", one}, {"a", two}, {"b", three}});
      const std::uint32_t outer_dup = dup_builder.make_object(
          {{"z", nested_dup}, {"y", dup_builder.make_int64(9)}});
      const document dup_doc = dup_builder.finish(outer_dup);
      check_eq(reflect::json::stringify(dup_doc, compact_ascii),
               std::string{"{\"y\":9,\"z\":{\"a\":2,\"b\":1,\"b\":3}}"});
      std::string buffer(20000, 'X');
      reflect::json::stringify_to(buffer, dup_doc, compact_ascii);
      check_eq(buffer, reflect::json::stringify(dup_doc, compact_ascii));
      reflect::json::stringify_to(buffer, dup_doc.root(), full);
      check_eq(buffer, reflect::json::stringify(dup_doc.root(), full));
      std::string small = "prefix";
      reflect::json::stringify_to(small, plain.root(), zero_indent);
      check_eq(small, std::string{"[\n1,\n2\n]"});
      reflect::engine::builder special_builder;
      const std::uint32_t inf = special_builder.make_double(
          std::numeric_limits<double>::infinity());
      const document inf_doc = special_builder.finish(inf);
      check_eq(reflect::json::stringify(inf_doc), std::string{"null"});
      reflect::engine::builder nan_builder;
      const std::uint32_t nan = nan_builder.make_double(
          std::numeric_limits<double>::quiet_NaN());
      const document nan_doc = nan_builder.finish(nan);
      check_eq(reflect::json::stringify(nan_doc), std::string{"null"});
      reflect::engine::builder zero_builder;
      const std::uint32_t neg_zero = zero_builder.make_double(-0.0);
      const document zero_doc = zero_builder.finish(neg_zero);
      check_eq(reflect::json::stringify(zero_doc), std::string{"-0"});
      check_eq(reflect::json::stringify(std::vector<int>{1, 2, 3}),
               std::string{"[1,2,3]"});
      std::string typed_out;
      reflect::json::stringify_to(typed_out, std::vector<int>{4, 5});
      check_eq(typed_out, std::string{"[4,5]"});
      check_eq(reflect::json::stringify(std::optional<int>{}),
               std::string{"null"});
      check_eq(reflect::json::stringify(std::optional<int>{7}),
               std::string{"7"});
      check_eq(reflect::json::stringify(std::string_view{"view"}),
               std::string{"\"view\""});
    }};

struct final_meta_t {
  std::string label;
  std::optional<int> rank;
  std::vector<std::string> tags;
};

auto reflect_fields(const final_meta_t&) {
  return std::tuple{
      reflect::engine::field{"label", &final_meta_t::label},
      reflect::engine::field{"rank", &final_meta_t::rank},
      reflect::engine::field{"tags", &final_meta_t::tags},
  };
}

struct final_record_t {
  std::int64_t id = 0;
  std::string name;
  double score = 0.0;
  bool active = false;
  final_meta_t meta;
};

auto reflect_fields(const final_record_t&) {
  return std::tuple{
      reflect::engine::field{"id", &final_record_t::id},
      reflect::engine::field{"name", &final_record_t::name},
      reflect::engine::field{"score", &final_record_t::score},
      reflect::engine::field{"active", &final_record_t::active},
      reflect::engine::field{"meta", &final_record_t::meta},
  };
}

struct final_float_t {
  float value = 0.0F;
};

auto reflect_fields(const final_float_t&) {
  return std::tuple{
      reflect::engine::field{"value", &final_float_t::value},
  };
}

struct final_plain_t {
  int value = 0;
};

[[maybe_unused]] auto reflect_fields(const final_plain_t&) {
  return std::tuple{
      reflect::engine::field{"value", &final_plain_t::value},
  };
}

struct final_sv_holder {
  std::string_view name;
  int id = 0;
};

auto reflect_fields(const final_sv_holder&) {
  return std::tuple{
      reflect::engine::field{"name", &final_sv_holder::name},
      reflect::engine::field{"id", &final_sv_holder::id},
  };
}

struct final_sv_nested {
  std::optional<std::vector<final_sv_holder>> items;
};

auto reflect_fields(const final_sv_nested&) {
  return std::tuple{
      reflect::engine::field{"items", &final_sv_nested::items},
  };
}

static_assert(!reflect::engine::contains_string_view_v<int>);
static_assert(!reflect::engine::contains_string_view_v<std::string>);
static_assert(!reflect::engine::contains_string_view_v<final_plain_t>);
static_assert(reflect::engine::contains_string_view_v<std::string_view>);
static_assert(reflect::engine::contains_string_view_v<
              std::optional<std::string_view>>);
static_assert(reflect::engine::contains_string_view_v<
              std::vector<std::string_view>>);
static_assert(reflect::engine::contains_string_view_v<final_sv_holder>);
static_assert(reflect::engine::contains_string_view_v<final_sv_nested>);
static_assert(reflect::engine::contains_string_view_v<final_sv_holder&>);

void check_record_equal(const final_record_t& left,
                        const final_record_t& right) {
  check_eq(left.id, right.id);
  check_eq(left.name, right.name);
  check_eq(std::bit_cast<std::uint64_t>(left.score),
           std::bit_cast<std::uint64_t>(right.score));
  check_eq(left.active, right.active);
  check_eq(left.meta.label, right.meta.label);
  check_eq(left.meta.rank, right.meta.rank);
  check_eq(left.meta.tags, right.meta.tags);
}

std::string error_key(const error& value) {
  return std::to_string(value.offset) + "|" +
         std::to_string(static_cast<unsigned int>(value.code)) + "|" +
         value.message + "|" + std::to_string(value.line) + "|" +
         std::to_string(value.column) + "|" + value.path;
}

// @test final.api.typed_direct_fallback_and_float
[[maybe_unused]] static const registrar test_final_api_typed{
    "final.api.typed_direct_fallback_and_float", [] {
      const std::vector<std::string> valid_inputs = {
          R"({"id":7,"name":"Ada","score":98.5,"active":true,)"
          R"("meta":{"label":"L","rank":2,"tags":["a","b"]}})",
          R"({"meta":{"tags":[],"label":"M","rank":null},)"
          R"("active":false,"score":-0.0,"name":"caf\u00e9","id":-5})",
          "{\n  \"id\" : 0 , \"name\" : \"N\" , \"score\" : 1.5 ,"
          "\n  \"active\" : true , \"meta\" : { \"label\" : \"X\" ,"
          "\n  \"tags\" : [ \"t\" ] }\n}",
          R"({"id":2,"name":"E","score":1.25,"active":false,)"
          R"("\u006deta":{"label":"escaped key","tags":["x"],)"
          R"("rank":0},"unknown":[1,null]})",
      };
      for (const std::string& input : valid_inputs) {
        auto dom_typed = reflect::json::parse<final_record_t>(input);
        auto od_typed =
            reflect::json::ondemand::parse<final_record_t>(input);
        auto dom_doc = reflect::json::parse(input);
        auto od_doc = reflect::json::ondemand::parse(input);
        check(dom_typed.has_value(), "DOM typed valid: " + input);
        check(od_typed.has_value(), "ondemand typed valid: " + input);
        check(dom_doc.has_value(), "DOM doc valid: " + input);
        check(od_doc.has_value(), "ondemand doc valid: " + input);
        if (!dom_typed || !od_typed || !dom_doc || !od_doc) {
          continue;
        }
        check_record_equal(*dom_typed, *od_typed);
        auto legacy_dom =
            reflect::engine::from_document<final_record_t>(*dom_doc);
        auto legacy_od = od_doc->root().get<final_record_t>();
        auto json_get = reflect::json::get<final_record_t>(*dom_doc);
        check(legacy_dom.has_value(), "legacy DOM valid");
        check(legacy_od.has_value(), "legacy ondemand valid");
        check(json_get.has_value(), "json get valid");
        if (legacy_dom) {
          check_record_equal(*dom_typed, *legacy_dom);
        }
        if (legacy_od) {
          check_record_equal(*od_typed, *legacy_od);
        }
        if (json_get) {
          check_record_equal(*dom_typed, *json_get);
        }
        const std::string reserialized =
            reflect::json::stringify(*dom_typed);
        auto reparsed =
            reflect::json::ondemand::parse<final_record_t>(reserialized);
        check(reparsed.has_value(),
              "roundtrip stringify: " + reserialized);
        if (reparsed) {
          check_record_equal(*dom_typed, *reparsed);
        }
      }
      const std::string duplicate_input =
          R"({"id":1,"name":"A","score":1,"active":true,)"
          R"("meta":{"label":"L","tags":[]},"id":2})";
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto dup_dom = reflect::json::parse<final_record_t>(duplicate_input,
                                                          first);
      auto dup_od = reflect::json::ondemand::parse<final_record_t>(
          duplicate_input, first);
      check(dup_dom.has_value() && dup_dom->id == 1, "direct first wins");
      check(dup_od.has_value() && dup_od->id == 1, "od first wins");
      auto dup_last = reflect::json::parse<final_record_t>(duplicate_input);
      check(dup_last.has_value() && dup_last->id == 2, "direct last wins");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto dup_reject =
          reflect::json::parse<final_record_t>(duplicate_input, reject);
      check(!dup_reject.has_value(), "direct reject duplicate");
      if (!dup_reject) {
        check_eq(dup_reject.error().code, error_code::duplicate_key);
      }
      const std::vector<std::string> malformed = {
          "",
          "{",
          R"({"id":1})",
          R"({"id":"x","name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l"}})",
          R"({"id":1.5,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l"}})",
          R"({"id":1,"name":1,"score":0,"active":true,)"
          R"("meta":{"label":"l"}})",
          R"({"id":1,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l","tags":"not-array"}})",
          R"({"id":1,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":5}})",
          R"({"id":1,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l"}} x)",
          R"({"id":1e999,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l"}})",
          R"({"id":1,"name":"\q","score":0,"active":true,)"
          R"("meta":{"label":"l"}})",
          R"({"id":1,"name":"n","score":0,"active":true,)"
          R"("meta":{"label":"l","rank":99999999999999999999}})",
      };
      for (const std::string& input : malformed) {
        for (const duplicate_keys policy :
             {duplicate_keys::last_wins, duplicate_keys::reject}) {
          parse_options options;
          options.duplicates = policy;
          auto dom_doc = reflect::json::parse(input, options);
          auto od_doc = reflect::json::ondemand::parse(input, options);
          auto typed_dom = reflect::json::parse<final_record_t>(input,
                                                               options);
          auto typed_od = reflect::json::ondemand::parse<final_record_t>(
              input, options);
          if (!dom_doc) {
            const auto legacy = reflect::engine::result<final_record_t>{
                std::unexpect, dom_doc.error()};
            check(!typed_dom.has_value(),
                  "typed DOM matches parse failure: " + input);
            if (!typed_dom) {
              check_eq(error_key(typed_dom.error()),
                       error_key(legacy.error()));
            }
          } else {
            auto legacy =
                reflect::engine::from_document<final_record_t>(*dom_doc);
            check(typed_dom.has_value() == legacy.has_value(),
                  "typed DOM outcome matches: " + input);
            if (!typed_dom && !legacy) {
              check_eq(error_key(typed_dom.error()),
                       error_key(legacy.error()));
            }
          }
          if (!od_doc) {
            check(!typed_od.has_value(),
                  "typed od matches parse failure: " + input);
            if (!typed_od) {
              check_eq(typed_od.error().code, od_doc.error().code);
              check_eq(typed_od.error().offset, od_doc.error().offset);
            }
          } else {
            auto legacy = od_doc->root().get<final_record_t>();
            check(typed_od.has_value() == legacy.has_value(),
                  "typed od outcome matches: " + input);
            if (!typed_od && !legacy) {
              check_eq(error_key(typed_od.error()),
                       error_key(legacy.error()));
            }
          }
        }
      }
      parse_options zero_depth;
      zero_depth.max_depth = 0;
      const std::string valid_record =
          R"({"id":1,"name":"N","score":1.5,"active":false,)"
          R"("meta":{"label":"L","tags":[]}})";
      auto deep_dom =
          reflect::json::parse<final_record_t>(valid_record, zero_depth);
      auto deep_od = reflect::json::ondemand::parse<final_record_t>(
          valid_record, zero_depth);
      auto deep_parse = reflect::json::parse(valid_record, zero_depth);
      check(!deep_dom.has_value(), "direct DOM depth zero rejected");
      check(!deep_od.has_value(), "direct od depth zero rejected");
      check(!deep_parse.has_value(), "parser depth zero rejected");
      if (!deep_dom && !deep_od && !deep_parse) {
        check_eq(deep_parse.error().code, error_code::max_depth);
        check_eq(deep_dom.error().code, error_code::max_depth);
        check_eq(deep_od.error().code, error_code::max_depth);
        check_eq(error_key(deep_dom.error()),
                 error_key(deep_parse.error()));
      }

      struct float_case {
        const char* input;
        bool valid;
        error_code code;
        const char* message;
      };
      const float_case float_cases[] = {
          {R"({"value":1.25})", true, error_code::syntax, ""},
          {R"({"value":-2.5})", true, error_code::syntax, ""},
          {R"({"value":0})", true, error_code::syntax, ""},
          {R"({"value":1e38})", true, error_code::syntax, ""},
          {R"({"value":1e300})", false,
           error_code::number_out_of_range,
           "field 'value': number out of range"},
          {R"({"value":-3.5e38})", false,
           error_code::number_out_of_range,
           "field 'value': number out of range"},
          {R"({"value":"x"})", false, error_code::type_mismatch,
           "field 'value': expected number"},
          {R"({"value":true})", false, error_code::type_mismatch,
           "field 'value': expected number"},
          {R"({})", false, error_code::missing_field, ""},
      };
      for (const float_case& item : float_cases) {
        auto dom_float = reflect::json::parse<final_float_t>(item.input);
        auto od_float =
            reflect::json::ondemand::parse<final_float_t>(item.input);
        check(dom_float.has_value() == item.valid,
              std::string{"DOM float outcome: "} + item.input);
        check(od_float.has_value() == item.valid,
              std::string{"od float outcome: "} + item.input);
        if (!item.valid) {
          if (!dom_float) {
            check_eq(dom_float.error().code, item.code);
            if (item.message[0] != '\0') {
              check_eq(dom_float.error().message,
                       std::string{item.message});
            }
            if (item.code == error_code::number_out_of_range) {
              check_eq(dom_float.error().path, std::string{"/value"});
            }
          }
          if (!od_float) {
            check_eq(od_float.error().code, item.code);
            if (item.message[0] != '\0') {
              check_eq(od_float.error().message,
                       std::string{item.message});
            }
            if (item.code == error_code::number_out_of_range) {
              check_eq(od_float.error().path, std::string{"/value"});
            }
          }
        } else if (dom_float && od_float) {
          check_eq(dom_float->value, od_float->value);
        }
      }
      auto max_float =
          reflect::json::parse<final_float_t>(R"({"value":1e38})");
      check(max_float.has_value(), "1e38 fits float");
      if (max_float) {
        check(max_float->value > 9.9e37F, "1e38 magnitude");
      }
    }};

// @test final.api.string_view_live_views_and_builder_ranges
[[maybe_unused]] static const registrar test_final_api_views_builder{
    "final.api.string_view_live_views_and_builder_ranges", [] {
      std::string plain_input = "\"view\"";
      auto free_view =
          reflect::json::ondemand::parse<std::string_view>(plain_input);
      check(free_view.has_value(), "free string_view parse");
      if (free_view) {
        check_eq(*free_view, std::string_view{"view"});
        check(free_view->data() == plain_input.data() + 1,
              "free view points into caller input");
      }
      auto escaped_view =
          reflect::json::ondemand::parse<std::string_view>(R"("a\nb")");
      check(!escaped_view.has_value(), "escaped string_view rejected");
      if (!escaped_view) {
        check_eq(escaped_view.error().code, error_code::type_mismatch);
        check_eq(escaped_view.error().message,
                 std::string{"escaped string cannot be returned as "
                             "string_view"});
      }
      auto non_string_view =
          reflect::json::ondemand::parse<std::string_view>("1");
      check(!non_string_view.has_value(), "int as string_view rejected");
      if (!non_string_view) {
        check_eq(non_string_view.error().code, error_code::type_mismatch);
        check_eq(non_string_view.error().message,
                 std::string{"expected string"});
      }
      const std::string live_input = R"({"name":"abc","id":9})";
      auto live_od = reflect::json::ondemand::parse(live_input);
      check(live_od.has_value(), "live ondemand parse");
      if (live_od) {
        auto holder = live_od->root().get<final_sv_holder>();
        check(holder.has_value(), "live holder get");
        if (holder) {
          check_eq(holder->name, std::string_view{"abc"});
          check_eq(holder->id, 9);
          check(holder->name.data() == live_input.data() + 9,
                "live view points into input");
        }
      }
      const std::string nested_input =
          R"({"items":[{"name":"x","id":1},{"name":"y","id":2}]})";
      auto nested_od = reflect::json::ondemand::parse(nested_input);
      check(nested_od.has_value(), "nested od parse");
      if (nested_od) {
        auto nested = nested_od->root().get<final_sv_nested>();
        check(nested.has_value(), "nested string_view get");
        if (nested && nested->items) {
          check_eq(nested->items->size(), std::size_t{2});
          check_eq((*nested->items)[0].name, std::string_view{"x"});
          check_eq((*nested->items)[1].id, 2);
          check((*nested->items)[0].name.data() >= nested_input.data() &&
                    (*nested->items)[0].name.data() <
                        nested_input.data() + nested_input.size(),
                "nested view inside input");
        }
      }
      auto live_dom = reflect::json::parse(live_input);
      check(live_dom.has_value(), "live DOM parse");
      if (live_dom) {
        auto holder =
            reflect::engine::from_document<final_sv_holder>(*live_dom);
        check(holder.has_value(), "DOM string_view holder");
        if (holder) {
          check_eq(holder->name, std::string_view{"abc"});
          check_eq(holder->id, 9);
        }
      }
      const std::string escaped_live = R"({"name":"a\nb","id":1})";
      auto escaped_od = reflect::json::ondemand::parse(escaped_live);
      check(escaped_od.has_value(), "escaped live parse");
      if (escaped_od) {
        auto holder = escaped_od->root().get<final_sv_holder>();
        check(holder.has_value(), "escaped live holder get");
        if (holder) {
          check_eq(holder->name, std::string_view{"a\nb"});
          const auto* ptr = holder->name.data();
          auto again = escaped_od->root().get<final_sv_holder>();
          check(again.has_value(), "escaped live repeat");
          if (again) {
            check(again->name.data() == ptr,
                  "escaped cache view stable");
          }
        }
      }
      check(reflect::engine::has_string_view_members_v<final_sv_holder>,
            "has_string_view_members true");
      check(!reflect::engine::has_string_view_members_v<final_plain_t>,
            "has_string_view_members false");

      std::string source = "{\"alpha\":123,\"beta\":true}";
      reflect::engine::builder builder;
      builder.reserve(64, source.size() + 64, 16, 16);
      const std::uint32_t base = builder.bind_source(source);
      check_eq(base, std::uint32_t{0});
      check_eq(builder.text_view(base + 2, 5), std::string_view{"alpha"});
      const std::uint32_t tail_offset = builder.append_text(",tail");
      check_eq(builder.text_view(tail_offset, 5), std::string_view{",tail"});
      std::string gamma_source = "gamma";
      const std::uint32_t gamma_offset = builder.append_text(gamma_source);
      source.assign(source.size(), 'Z');
      gamma_source.assign(gamma_source.size(), 'Q');
      check_eq(builder.text_view(base + 2, 5), std::string_view{"alpha"});
      check_eq(builder.text_view(gamma_offset, 5), std::string_view{"gamma"});
      const std::uint32_t alpha_range = builder.make_string_range(base + 2, 5);
      const std::uint32_t gamma_range =
          builder.make_string_range(gamma_offset, 5);
      const std::uint32_t exact_int = builder.make_int64(123);
      const std::uint32_t bool_true = builder.make_bool(true);
      const std::size_t alpha_mark = builder.member_mark();
      builder.push_member_range(base + 2, 5, alpha_range);
      const std::size_t single_object = builder.make_object_since(alpha_mark);
      check_eq(builder.member_count(), alpha_mark + std::size_t{1});
      check_eq(builder.member_key(alpha_mark), std::string_view{"alpha"});
      check_eq(builder.member_key_offset(alpha_mark),
               static_cast<std::uint32_t>(base + 2));
      check_eq(builder.member_key_length(alpha_mark), std::uint32_t{5});
      check_eq(builder.member_value_index(alpha_mark), alpha_range);
      const std::uint32_t replacement = builder.make_string_range(gamma_offset,
                                                                  5);
      builder.set_member_value_index(alpha_mark, replacement);
      check_eq(builder.member_value_index(alpha_mark), replacement);

      std::string blob;
      std::vector<std::uint32_t> key_offsets;
      std::vector<std::uint32_t> key_lengths;
      for (int i = 0; i < 64; ++i) {
        const std::string key = "key" + std::to_string(i);
        key_offsets.push_back(static_cast<std::uint32_t>(blob.size()));
        key_lengths.push_back(static_cast<std::uint32_t>(key.size()));
        blob += key;
      }
      const std::uint32_t blob_base = builder.append_text(blob);
      const std::size_t many_mark = builder.member_mark();
      std::vector<std::uint32_t> values;
      for (std::size_t i = 0; i < 64; ++i) {
        values.push_back(builder.make_int64(
            static_cast<std::int64_t>(i * 10)));
        builder.push_member_range(blob_base + key_offsets[i], key_lengths[i],
                                  values.back());
      }
      const std::uint32_t many_object = builder.make_object_since(many_mark);
      check_eq(builder.member_count() - many_mark, std::size_t{64});
      for (std::size_t i = 0; i < 64; ++i) {
        const std::size_t index = many_mark + i;
        check_eq(builder.member_key(index),
                 std::string_view{"key" + std::to_string(i)});
        check_eq(builder.member_key_length(index), key_lengths[i]);
        check_eq(builder.member_value_index(index), values[i]);
      }
      const std::size_t element_mark = builder.element_mark();
      const std::uint32_t first_element = builder.make_int64(1);
      const std::uint32_t second_element = builder.make_int64(2);
      builder.push_element(first_element);
      builder.push_element(second_element);
      check_eq(builder.element_at(element_mark), first_element);
      check_eq(builder.element_at(element_mark + 1), second_element);
      const std::uint32_t small_array = builder.make_array_since(element_mark);
      const std::uint32_t empty_array = builder.make_array_from(nullptr, 0);
      const std::uint32_t empty_object =
          builder.make_object_from(nullptr, 0);
      const reflect::engine::builder::range_entry entries[] = {
          {blob_base + key_offsets[0], key_lengths[0], many_object},
          {blob_base + key_offsets[1], key_lengths[1],
           static_cast<std::uint32_t>(single_object)},
          {blob_base + key_offsets[2], key_lengths[2], alpha_range},
      };
      const std::uint32_t ranged_object =
          builder.make_object_from_ranges(entries, 3);
      const std::uint32_t root_values[] = {
          ranged_object, small_array, empty_array, empty_object,
          exact_int, bool_true, gamma_range};
      const std::uint32_t root = builder.make_array_from(root_values, 7);
      document built = builder.finish(root);
      check_eq(built.root().size(), std::size_t{7});
      check_eq(built.root()[0].size(), std::size_t{3});
      check_eq(built.root()[0]["key0"].size(), std::size_t{64});
      check_eq(built.root()[0]["key0"]["key63"].as_int64(),
               std::int64_t{630});
      check_eq(built.root()[0]["key1"]["alpha"].as_string(),
               std::string_view{"gamma"});
      check_eq(built.root()[0]["key2"].as_string(),
               std::string_view{"alpha"});
      check_eq(built.root()[1].size(), std::size_t{2});
      check_eq(built.root()[1][0].as_int64(), std::int64_t{1});
      check_eq(built.root()[1][1].as_int64(), std::int64_t{2});
      check_eq(built.root()[2].size(), std::size_t{0});
      check_eq(built.root()[3].size(), std::size_t{0});
      check_eq(built.root()[4].as_int64(), std::int64_t{123});
      check_eq(built.root()[5].as_bool(), true);
      check_eq(built.root()[6].as_string(), std::string_view{"gamma"});
      check_eq(reflect::json::stringify(built),
               std::string{"[{\"key0\":{\"key0\":0,\"key1\":10,"
                           "\"key2\":20,\"key3\":30,\"key4\":40,\"key5\":50,"
                           "\"key6\":60,\"key7\":70,\"key8\":80,\"key9\":90,"
                           "\"key10\":100,\"key11\":110,\"key12\":120,"
                           "\"key13\":130,\"key14\":140,\"key15\":150,"
                           "\"key16\":160,\"key17\":170,\"key18\":180,"
                           "\"key19\":190,\"key20\":200,\"key21\":210,"
                           "\"key22\":220,\"key23\":230,\"key24\":240,"
                           "\"key25\":250,\"key26\":260,\"key27\":270,"
                           "\"key28\":280,\"key29\":290,\"key30\":300,"
                           "\"key31\":310,\"key32\":320,\"key33\":330,"
                           "\"key34\":340,\"key35\":350,\"key36\":360,"
                           "\"key37\":370,\"key38\":380,\"key39\":390,"
                           "\"key40\":400,\"key41\":410,\"key42\":420,"
                           "\"key43\":430,\"key44\":440,\"key45\":450,"
                           "\"key46\":460,\"key47\":470,\"key48\":480,"
                           "\"key49\":490,\"key50\":500,\"key51\":510,"
                           "\"key52\":520,\"key53\":530,\"key54\":540,"
                           "\"key55\":550,\"key56\":560,\"key57\":570,"
                           "\"key58\":580,\"key59\":590,\"key60\":600,"
                           "\"key61\":610,\"key62\":620,\"key63\":630},"
                           "\"key1\":{\"alpha\":\"gamma\"},"
                           "\"key2\":\"alpha\"},[1,2],[],{},123,true,"
                           "\"gamma\"]"});
      document moved_doc = std::move(built);
      check_eq(moved_doc.root()[0]["key0"]["key63"].as_int64(),
               std::int64_t{630});
      check_eq(moved_doc.root()[6].as_string(), std::string_view{"gamma"});
      const std::string_view gamma_view = moved_doc.root()[6].as_string();
      check(gamma_view.data() != nullptr, "moved string view valid");
    }};

// @test final.simd.classify_tails_and_byte_classes
[[maybe_unused]] static const registrar test_final_simd_classify{
    "final.simd.classify_tails_and_byte_classes", [] {
      auto reference = [](const char* data, std::size_t size) {
        reflect::simd::block_masks masks;
        for (std::size_t i = 0; i < size && i < 64; ++i) {
          const unsigned char byte = static_cast<unsigned char>(data[i]);
          const std::uint64_t bit = std::uint64_t{1} << i;
          if (byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r') {
            masks.whitespace |= bit;
          }
          if (byte == ',' || byte == ':' || byte == '[' || byte == ']' ||
              byte == '{' || byte == '}') {
            masks.structural |= bit;
          }
          if (byte == '"') {
            masks.quote |= bit;
          }
          if (byte == '\\') {
            masks.backslash |= bit;
          }
          if (byte < 0x20U) {
            masks.control |= bit;
          }
          if (byte >= 0x80U) {
            masks.non_ascii |= bit;
          }
          if (byte >= '0' && byte <= '9') {
            masks.digits |= bit;
          }
        }
        return masks;
      };
      auto same = [](const reflect::simd::block_masks& left,
                     const reflect::simd::block_masks& right) {
        return left.whitespace == right.whitespace &&
               left.structural == right.structural &&
               left.quote == right.quote &&
               left.backslash == right.backslash &&
               left.control == right.control &&
               left.non_ascii == right.non_ascii &&
               left.digits == right.digits;
      };
      char block[64];
      std::memset(block, 'a', sizeof(block));
      block[0] = ' ';
      block[1] = '\t';
      block[2] = '\n';
      block[3] = '\r';
      block[4] = ',';
      block[5] = ':';
      block[6] = '[';
      block[7] = ']';
      block[8] = '{';
      block[9] = '}';
      block[10] = '"';
      block[11] = '\\';
      block[12] = 0x00;
      block[13] = 0x1F;
      block[16] = '0';
      block[17] = '9';
      block[18] = 0x7F;
      block[19] = static_cast<char>(0x80);
      block[20] = static_cast<char>(0xFF);
      const reflect::simd::block_masks masks =
          reflect::simd::classify_block(block);
      check_eq(masks.whitespace, std::uint64_t{0x000000000000000FULL});
      check_eq(masks.structural, std::uint64_t{0x00000000000003F0ULL});
      check_eq(masks.quote, std::uint64_t{1ULL << 10});
      check_eq(masks.backslash, std::uint64_t{1ULL << 11});
      check_eq(masks.control, std::uint64_t{0x300EULL});
      check_eq(masks.digits, std::uint64_t{0x30000ULL});
      check_eq(masks.non_ascii, std::uint64_t{0x180000ULL});
      check(same(masks, reference(block, 64)), "reference byte classes");

      char pattern[64];
      for (int i = 0; i < 64; ++i) {
        pattern[i] = static_cast<char>((i * 37 + 11) & 0xFF);
      }
      for (std::size_t size = 0; size <= 64; ++size) {
        const reflect::simd::block_masks tail =
            reflect::simd::classify_tail(pattern, size);
        const reflect::simd::block_masks expected =
            reference(pattern, size);
        if (!same(tail, expected)) {
          fail("classify_tail mismatch at size " + std::to_string(size));
        }
      }
      const reflect::simd::block_masks full =
          reflect::simd::classify_tail(pattern, 64);
      check(same(full, reflect::simd::classify_block(pattern)),
            "tail size 64 equals block");
      const reflect::simd::block_masks over =
          reflect::simd::classify_tail(pattern, 100);
      check(same(over, reflect::simd::classify_block(pattern)),
            "tail size over 64 uses block");
      const reflect::simd::block_masks zero =
          reflect::simd::classify_tail(pattern, 0);
      check_eq(zero.whitespace, std::uint64_t{0});
      check_eq(zero.control, std::uint64_t{0});

      for (int base = 0; base < 256; base += 64) {
        char all_bytes[64];
        for (int i = 0; i < 64; ++i) {
          all_bytes[i] = static_cast<char>((base + i) & 0xFF);
        }
        const reflect::simd::block_masks got =
            reflect::simd::classify_block(all_bytes);
        check(same(got, reference(all_bytes, 64)),
              "all byte values block " + std::to_string(base));
        const reflect::simd::block_masks tail57 =
            reflect::simd::classify_tail(all_bytes, 57);
        check(same(tail57, reference(all_bytes, 57)),
              "all byte values tail " + std::to_string(base));
      }

      char batch_data[4 * 64];
      for (int i = 0; i < 4 * 64; ++i) {
        batch_data[i] = static_cast<char>((i * 73 + 17) & 0xFF);
      }
      reflect::simd::block_masks batch_out[4];
      for (std::size_t count = 0; count <= 4; ++count) {
        for (std::size_t i = 0; i < 4; ++i) {
          batch_out[i] = reflect::simd::block_masks{};
        }
        reflect::simd::classify_blocks(batch_data, count, batch_out);
        for (std::size_t i = 0; i < count; ++i) {
          const reflect::simd::block_masks expected =
              reference(batch_data + i * 64, 64);
          check(same(batch_out[i], expected),
                "classify_blocks count " + std::to_string(count) +
                    " block " + std::to_string(i));
          check(same(batch_out[i],
                     reflect::simd::classify_block(batch_data + i * 64)),
                "classify_blocks block parity");
        }
        for (std::size_t i = count; i < 4; ++i) {
          check_eq(batch_out[i].whitespace, std::uint64_t{0});
        }
      }
      const reflect::simd::block_masks before = batch_out[0];
      reflect::simd::classify_blocks(batch_data, 0, nullptr);
      reflect::simd::classify_blocks(batch_data, 3, nullptr);
      check(same(batch_out[0], before), "null out leaves output untouched");
    }};

// @test final.simd.runs_whitespace_and_digits
[[maybe_unused]] static const registrar test_final_simd_helpers{
    "final.simd.runs_whitespace_and_digits", [] {
      auto plain_reference = [](std::string_view text, std::size_t pos) {
        const std::size_t size = text.size();
        if (pos >= size) {
          return size;
        }
        while (pos < size) {
          const unsigned char byte =
              static_cast<unsigned char>(text[pos]);
          if (byte < 0x20U || byte >= 0x80U || byte == '"' ||
              byte == '\\') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      const unsigned char specials[] = {
          0x00, 0x01, 0x1F, '"', '\\', 0x80, 0xFF, 0x7F};
      const std::size_t positions[] = {0, 1, 31, 32, 63, 64, 65, 100, 129};
      for (std::size_t index = 0; index < 9; ++index) {
        const std::size_t at = positions[index];
        for (const unsigned char special : specials) {
          std::string text(130, 'a');
          text[at] = static_cast<char>(special);
          const bool is_breaker = special < 0x20U || special >= 0x80U ||
                                  special == '"' || special == '\\';
          const std::size_t start_after = at + 1;
          const std::size_t starts[] = {0, 1, at, start_after, 63, 64, 130,
                                        140};
          for (const std::size_t start : starts) {
            const std::size_t got = reflect::simd::scan_plain_run(text,
                                                                  start);
            const std::size_t expected = plain_reference(text, start);
            if (got != expected) {
              fail("scan_plain_run mismatch at special " +
                   std::to_string(special) + " pos " +
                   std::to_string(at) + " start " +
                   std::to_string(start) + ": got " +
                   std::to_string(got) + " expected " +
                   std::to_string(expected));
            }
            if (is_breaker && start <= at) {
              check_eq(got, at);
            }
            if (start == 0 && !is_breaker) {
              check_eq(got, text.size());
            }
          }
        }
      }
      for (std::size_t size = 0; size <= 70; ++size) {
        const std::string plain(size, 'q');
        check_eq(reflect::simd::scan_plain_run(plain, 0), size);
        check_eq(reflect::simd::scan_plain_run(plain, size), size);
        if (size != 0) {
          check_eq(reflect::simd::scan_plain_run(plain, size / 2), size);
        }
      }
      auto whitespace_reference = [](std::string_view text,
                                     std::size_t pos) {
        const std::size_t size = text.size();
        if (pos >= size) {
          return size;
        }
        while (pos < size) {
          const char c = text[pos];
          if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      const char ws_chars[] = {' ', '\t', '\n', '\r'};
      for (std::size_t prefix = 0; prefix <= 70; ++prefix) {
        std::string text;
        text.reserve(prefix + 8);
        for (std::size_t i = 0; i < prefix; ++i) {
          text.push_back(ws_chars[i % 4]);
        }
        text += "value";
        const std::size_t starts[] = {0, 1, prefix / 2, prefix, prefix + 1,
                                      text.size(), text.size() + 3};
        for (const std::size_t start : starts) {
          check_eq(reflect::simd::skip_whitespace(text, start),
                   whitespace_reference(text, start));
        }
      }
      const std::string vertical_tab = "\v  x";
      check_eq(reflect::simd::skip_whitespace(vertical_tab, 0),
               std::size_t{0});
      const std::string all_ws = " \t\r\n \t";
      check_eq(reflect::simd::skip_whitespace(all_ws, 0), all_ws.size());
      check_eq(reflect::simd::skip_whitespace(all_ws, 3), all_ws.size());
      check_eq(reflect::simd::skip_whitespace(all_ws, 100), all_ws.size());
      check_eq(reflect::simd::skip_whitespace("", 0), std::size_t{0});
      check_eq(reflect::simd::skip_whitespace("x", 0), std::size_t{0});

      const std::string u64_valid[] = {
          "0", "1", "9", "10", "99", "100", "12345678", "123456789",
          "1234567890123456", "12345678901234567", "123456789012345678",
          "1234567890123456789", "9999999999999999999",
          "0000000000000000000", "0000000000000000001",
          "9223372036854775807", "9223372036854775808"};
      for (const std::string& text : u64_valid) {
        std::uint64_t got = 0;
        check(reflect::simd::parse_u64_digits(text.data(), text.size(), got),
              "u64 valid " + text);
        std::uint64_t expected = 0;
        const auto [ptr, ec] = std::from_chars(
            text.data(), text.data() + text.size(), expected);
        check(ec == std::errc{} && ptr == text.data() + text.size(),
              "from_chars reference " + text);
        check_eq(got, expected);
      }
      std::uint64_t ignored = 0;
      check(!reflect::simd::parse_u64_digits("", 0, ignored),
            "u64 empty rejected");
      const std::string too_long = "18446744073709551615";
      check(!reflect::simd::parse_u64_digits(too_long.data(),
                                             too_long.size(), ignored),
            "u64 20 digits rejected");
      const std::string twenty_zeros = "00000000000000000000";
      check(!reflect::simd::parse_u64_digits(
                twenty_zeros.data(), twenty_zeros.size(), ignored),
            "u64 20 zeros rejected");
      const char bad_chars[] = {'a', ' ', '-', '+', '/', ':'};
      for (const char bad : bad_chars) {
        for (std::size_t position = 0; position < 8; ++position) {
          std::string text = "12345678";
          text[position] = bad;
          if (reflect::simd::parse_u64_digits(text.data(), text.size(),
                                              ignored)) {
            fail("u64 accepted invalid char at " + std::to_string(position));
          }
        }
      }
      for (const std::size_t size : {std::size_t{0}, std::size_t{7},
                                     std::size_t{8}, std::size_t{9},
                                     std::size_t{15}, std::size_t{16},
                                     std::size_t{17}, std::size_t{18},
                                     std::size_t{19}}) {
        std::string text(size, '9');
        if (size == 0) {
          check(!reflect::simd::parse_u64_digits(text.data(), 0, ignored),
                "u64 size zero");
        } else {
          std::uint64_t expected = 0;
          const auto [ptr, ec] = std::from_chars(
              text.data(), text.data() + text.size(), expected);
          check(ec == std::errc{} && ptr == text.data() + text.size(),
                "u64 from_chars size " + std::to_string(size));
          std::uint64_t got = 0;
          check(reflect::simd::parse_u64_digits(text.data(), text.size(),
                                                got),
                "u64 nines size " + std::to_string(size));
          check_eq(got, expected);
        }
      }

      const std::string i64_valid[] = {
          "0", "-0", "1", "-1", "42", "-42", "9223372036854775807",
          "-9223372036854775808", "001", "0000000000000000000",
          "-9223372036854775807", "9007199254740993"};
      for (const std::string& text : i64_valid) {
        std::int64_t got = 1;
        check(reflect::simd::parse_i64_fast(text.data(), text.size(), got),
              "i64 valid " + text);
        std::int64_t expected = 0;
        const auto [ptr, ec] = std::from_chars(
            text.data(), text.data() + text.size(), expected);
        check(ec == std::errc{} && ptr == text.data() + text.size(),
              "i64 from_chars " + text);
        check_eq(got, expected);
      }
      const char* i64_bad[] = {"", "-", "--1", "+1", "1.5", " 1", "1 ",
                               "9223372036854775808",
                               "-9223372036854775809",
                               "9999999999999999999",
                               "-9999999999999999999",
                               "12345678901234567890", "1234567x",
                               "12345678x", "12345678901234567x8"};
      for (const char* text : i64_bad) {
        std::int64_t got = 5;
        const std::string_view view{text};
        if (reflect::simd::parse_i64_fast(view.data(), view.size(), got)) {
          fail("i64 accepted invalid: " + quote(view));
        }
      }
      for (std::size_t size = 1; size <= 18; ++size) {
        const std::string text(size, '7');
        std::int64_t expected = 0;
        const auto [ptr, ec] = std::from_chars(
            text.data(), text.data() + text.size(), expected);
        check(ec == std::errc{} && ptr == text.data() + text.size(),
              "i64 repeated from_chars");
        std::int64_t got = 0;
        check(reflect::simd::parse_i64_fast(text.data(), text.size(), got),
              "i64 repeated " + std::to_string(size));
        check_eq(got, expected);
        const std::string negative = "-" + text;
        const auto [nptr, nec] = std::from_chars(
            negative.data(), negative.data() + negative.size(), expected);
        check(nec == std::errc{} && nptr == negative.data() + negative.size(),
              "i64 negative from_chars");
        check(reflect::simd::parse_i64_fast(negative.data(),
                                            negative.size(), got),
              "i64 negative " + std::to_string(size));
        check_eq(got, expected);
      }
    }};

// @test final.simd.forced_isa_differential
[[maybe_unused]] static const registrar test_final_simd_forced_isa{
    "final.simd.forced_isa_differential", [] {
      using reflect::simd::isa;
      const isa all_isas[] = {isa::swar, isa::sse2, isa::sse42, isa::avx2,
                              isa::avx512, isa::neon};
      for (const isa candidate : all_isas) {
        isa parsed = isa::avx2;
        check(reflect::simd::parse_isa_name(
                  reflect::simd::isa_name(candidate), parsed),
              "isa name roundtrip");
        check_eq(parsed, candidate);
      }
      isa alias = isa::swar;
      check(reflect::simd::parse_isa_name("sse4.2", alias), "sse4.2 alias");
      check_eq(alias, isa::sse42);
      check(reflect::simd::parse_isa_name("avx512bw", alias),
            "avx512bw alias");
      check_eq(alias, isa::avx512);
      isa unchanged = isa::avx2;
      check(!reflect::simd::parse_isa_name("", unchanged), "empty isa name");
      check(!reflect::simd::parse_isa_name("SWAR", unchanged),
            "case sensitive isa");
      check(!reflect::simd::parse_isa_name("avx", unchanged), "partial isa");
      check(!reflect::simd::parse_isa_name("sse", unchanged), "partial sse");
      check_eq(unchanged, isa::avx2);
      check_eq(reflect::simd::isa_name(static_cast<isa>(99)),
               std::string_view{"unknown"});
      check(reflect::simd::is_isa_supported(isa::swar),
            "swar always supported");
      if constexpr (reflect::simd::is_x86) {
        check(!reflect::simd::is_isa_supported(isa::neon),
              "x86 neon unsupported");
#if defined(__x86_64__) || defined(_M_X64)
        check(reflect::simd::is_isa_supported(isa::sse2),
              "x86-64 sse2 baseline supported");
#endif
        if (reflect::simd::is_isa_supported(isa::sse2)) {
          check(static_cast<int>(reflect::simd::best_isa()) >=
                    static_cast<int>(isa::sse2),
                "x86 best is at least sse2 when sse2 is supported");
        } else {
          check(reflect::simd::best_isa() == isa::swar,
                "sse2-unavailable x86 falls back to swar");
          check(!reflect::simd::is_isa_supported(isa::sse2),
                "x86 sse2 unsupported");
          check(!reflect::simd::is_isa_supported(isa::sse42),
                "x86 sse42 requires sse2");
          check(!reflect::simd::is_isa_supported(isa::avx2),
                "x86 avx2 requires sse2");
          check(!reflect::simd::is_isa_supported(isa::avx512),
                "x86 avx512 requires sse2");
        }
        if (reflect::simd::is_isa_supported(isa::sse42)) {
          check(reflect::simd::is_isa_supported(isa::sse2),
                "sse42 requires sse2");
        }
        if (reflect::simd::is_isa_supported(isa::avx2)) {
          check(reflect::simd::is_isa_supported(isa::sse2),
                "avx2 requires sse2");
        }
        if (reflect::simd::is_isa_supported(isa::avx512)) {
          check(reflect::simd::is_isa_supported(isa::sse2),
                "avx512 requires sse2");
        }
      }
      if constexpr (reflect::simd::is_arm64) {
        check(reflect::simd::is_isa_supported(isa::neon),
              "arm64 neon supported");
        check(!reflect::simd::is_isa_supported(isa::sse2),
              "arm64 sse2 unsupported");
      }

      unsigned char data[4 * 64];
      const char specials[] = {
          ' ', '\t', '\n', '\r', ',', ':', '[', ']', '{', '}', '"', '\\',
          '\0', 0x1F, 0x7F, static_cast<char>(0x80),
          static_cast<char>(0xFF), '0', '9', 'a', 'Z', '-'};
      for (int i = 0; i < 64; ++i) {
        data[i] = static_cast<unsigned char>((i * 37 + 11) & 0xFF);
        data[64 + i] =
            static_cast<unsigned char>(specials[i % 18]);
        data[128 + i] =
            static_cast<unsigned char>((i % 5 == 0) ? 0x90 : ('@' + i % 40));
        data[192 + i] =
            static_cast<unsigned char>((i & 1) == 0 ? (i % 32) : (0xE0 + i % 32));
      }
      const char* raw = reinterpret_cast<const char*>(data);
      std::string text(raw, sizeof(data));
      auto reference = [](const char* bytes, std::size_t size) {
        reflect::simd::block_masks masks;
        for (std::size_t i = 0; i < size && i < 64; ++i) {
          const unsigned char byte = static_cast<unsigned char>(bytes[i]);
          const std::uint64_t bit = std::uint64_t{1} << i;
          if (byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r') {
            masks.whitespace |= bit;
          }
          if (byte == ',' || byte == ':' || byte == '[' || byte == ']' ||
              byte == '{' || byte == '}') {
            masks.structural |= bit;
          }
          if (byte == '"') {
            masks.quote |= bit;
          }
          if (byte == '\\') {
            masks.backslash |= bit;
          }
          if (byte < 0x20U) {
            masks.control |= bit;
          }
          if (byte >= 0x80U) {
            masks.non_ascii |= bit;
          }
          if (byte >= '0' && byte <= '9') {
            masks.digits |= bit;
          }
        }
        return masks;
      };
      auto same = [](const reflect::simd::block_masks& left,
                     const reflect::simd::block_masks& right) {
        return left.whitespace == right.whitespace &&
               left.structural == right.structural &&
               left.quote == right.quote &&
               left.backslash == right.backslash &&
               left.control == right.control &&
               left.non_ascii == right.non_ascii &&
               left.digits == right.digits;
      };
      auto plain_reference = [](std::string_view input, std::size_t pos) {
        const std::size_t size = input.size();
        if (pos >= size) {
          return size;
        }
        while (pos < size) {
          const unsigned char byte =
              static_cast<unsigned char>(input[pos]);
          if (byte < 0x20U || byte >= 0x80U || byte == '"' ||
              byte == '\\') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      auto ws_reference = [](std::string_view input, std::size_t pos) {
        const std::size_t size = input.size();
        if (pos >= size) {
          return size;
        }
        while (pos < size) {
          const char c = input[pos];
          if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      const std::size_t run_positions[] = {
          0, 1, 7, 31, 32, 63, 64, 65, 127, 128, 191, 192, 255, 256, 300};
      for (const isa candidate : all_isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        if (!reflect::simd::set_isa_override(candidate)) {
          fail("set_isa_override failed for supported " +
               std::string{reflect::simd::isa_name(candidate)});
        }
        check_eq(reflect::simd::active_isa(), candidate);
        for (int block_index = 0; block_index < 4; ++block_index) {
          const char* ptr = raw + block_index * 64;
          check(same(reflect::simd::classify_block(ptr),
                     reference(ptr, 64)),
                "forced classify_block " +
                    std::string{reflect::simd::isa_name(candidate)});
        }
        reflect::simd::block_masks batch[4];
        reflect::simd::classify_blocks(raw, 4, batch);
        for (int block_index = 0; block_index < 4; ++block_index) {
          check(same(batch[block_index],
                     reference(raw + block_index * 64, 64)),
                "forced classify_blocks " +
                    std::string{reflect::simd::isa_name(candidate)});
        }
        for (std::size_t size = 0; size <= 64; ++size) {
          check(same(reflect::simd::classify_tail(raw, size),
                     reference(raw, size)),
                "forced classify_tail " +
                    std::string{reflect::simd::isa_name(candidate)} + " " +
                    std::to_string(size));
        }
        for (const std::size_t pos : run_positions) {
          check_eq(reflect::simd::scan_plain_run(text, pos),
                   plain_reference(text, pos));
          check_eq(reflect::simd::skip_whitespace(text, pos),
                   ws_reference(text, pos));
        }
        const std::string ws_text = " \t\n\r " + std::string(120, ' ') + "x";
        check_eq(reflect::simd::skip_whitespace(ws_text, 0),
                 ws_text.find('x'));
        std::uint64_t u64 = 0;
        check(reflect::simd::parse_u64_digits("1234567890123456789", 19,
                                              u64),
              "forced u64 parse");
        check_eq(u64, std::uint64_t{1234567890123456789ULL});
        std::int64_t i64 = 0;
        check(reflect::simd::parse_i64_fast("-9223372036854775808", 20,
                                            i64),
              "forced i64 parse");
        check_eq(i64, std::numeric_limits<std::int64_t>::min());
        reflect::simd::clear_isa_override();
      }
      isa unsupported = isa::swar;
      bool found_unsupported = false;
      for (const isa candidate : all_isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          unsupported = candidate;
          found_unsupported = true;
          break;
        }
      }
      check(found_unsupported, "at least one isa unsupported");
      if (found_unsupported) {
        check(reflect::simd::set_isa_override(isa::swar),
              "set swar before unsupported");
        check_eq(reflect::simd::active_isa(), isa::swar);
        check(!reflect::simd::set_isa_override(unsupported),
              "unsupported override rejected");
        check_eq(reflect::simd::active_isa(), isa::swar);
        reflect::simd::clear_isa_override();
      }
      check(reflect::simd::set_isa_override(isa::swar), "set swar override");
      check_eq(reflect::simd::active_isa(), isa::swar);
      if (reflect::simd::is_isa_supported(isa::avx2)) {
        check(reflect::simd::set_isa_override(isa::avx2),
              "switch override avx2");
        check_eq(reflect::simd::active_isa(), isa::avx2);
      }
      reflect::simd::clear_isa_override();
      const isa resolved = reflect::simd::active_isa();
      check(reflect::simd::is_isa_supported(resolved),
            "resolved isa supported");
      reflect::simd::clear_isa_override();
      check_eq(reflect::simd::active_isa(), resolved);
      const reflect::simd::block_masks after =
          reflect::simd::classify_block(raw);
      check(same(after, reference(raw, 64)), "classify after clear");
    }};

std::string shortest_double(double value) {
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (result.ec != std::errc{}) {
    return "<to_chars>";
  }
  return std::string(buffer, result.ptr);
}

// @test final.perf.large_documents_roundtrip
[[maybe_unused]] static const registrar test_final_perf_large{
    "final.perf.large_documents_roundtrip", [] {
      constexpr int record_count = 2000;
      std::string input;
      input.reserve(260000);
      input.push_back('[');
      std::string expected_text;
      expected_text.reserve(80000);
      std::vector<double> scores;
      scores.reserve(static_cast<std::size_t>(record_count));
      for (int i = 0; i < record_count; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        const std::string name = "rec" + std::to_string(i);
        const double score = static_cast<double>(i % 97) + 0.5;
        const std::string score_text = shortest_double(score);
        std::string decoded_note = "line" + std::to_string(i);
        std::string encoded_note = "line" + std::to_string(i);
        if (i % 5 == 0) {
          encoded_note += "\\nnext";
          decoded_note += "\nnext";
        }
        if (i % 7 == 0) {
          encoded_note += "\\\"q\\\"";
          decoded_note += "\"q\"";
        }
        if (i % 11 == 0) {
          encoded_note += "\\u00e9";
          decoded_note += bytes({0xC3, 0xA9});
        }
        if (i % 13 == 0) {
          encoded_note += "\\u000a";
          decoded_note += "\n";
        }
        input += "{\"id\":";
        input += std::to_string(i);
        input += ",\"name\":\"";
        input += name;
        input += "\",\"active\":";
        input += (i % 2 == 0) ? "true" : "false";
        input += ",\"score\":";
        input += score_text;
        input += ",\"tags\":[\"a";
        input += std::to_string(i);
        input += "\",\"b\"],\"note\":\"";
        input += encoded_note;
        input += "\"}";
        expected_text += name;
        expected_text += decoded_note;
        scores.push_back(score);
      }
      input.push_back(']');
      check(input.size() > 150000, "large input generated");
      const document dom = dom_ok(input);
      check_eq(dom.root().size(), std::size_t{record_count});
      std::string actual_text;
      actual_text.reserve(expected_text.size());
      for (int i = 0; i < record_count; ++i) {
        const auto item = dom.root()[static_cast<std::size_t>(i)];
        check_eq(item["id"].as_int64(), static_cast<std::int64_t>(i));
        check_eq(item["active"].as_bool(), (i % 2 == 0));
        check_eq(item["name"].as_string(),
                 std::string_view{"rec" + std::to_string(i)});
        check_eq(item["tags"].size(), std::size_t{2});
        check_eq(item["tags"][0].as_string(),
                 std::string_view{"a" + std::to_string(i)});
        check(std::bit_cast<std::uint64_t>(item["score"].as_double()) ==
                  std::bit_cast<std::uint64_t>(
                      scores[static_cast<std::size_t>(i)]),
              "score value matches");
        actual_text += item["name"].as_string();
        actual_text += item["note"].as_string();
      }
      check_eq(actual_text.size(), expected_text.size());
      check_eq(fnv1a64(actual_text), fnv1a64(expected_text));
      check_eq(actual_text, expected_text);

      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "large ondemand parse");
      if (od) {
        std::size_t count = 0;
        std::string od_text;
        od_text.reserve(expected_text.size());
        for (const auto item : od->root().elements()) {
          const std::size_t i = count;
          check_eq(item["id"].as_int64(), static_cast<std::int64_t>(i));
          od_text += item["name"].as_string();
          od_text += item["note"].as_string();
          ++count;
        }
        check_eq(count, std::size_t{record_count});
        check_eq(od_text, expected_text);
        check_eq(fnv1a64(od_text), fnv1a64(expected_text));
      }
      const structural_index tape = scan_ok(input, {}, "large tape");
      validate_tape(input, tape, "large tape");
      check_eq(tape.size(), std::size_t{1 + record_count * 15});
      check_eq(tape.at(0).count, std::uint32_t{record_count});
      check_eq(tape.at(0).end, static_cast<std::uint32_t>(input.size()));

      check_eq(ok(minify(input), "large minify"), input);
      const std::string dom_text = reflect::json::stringify(dom);
      const document dom_roundtrip = dom_ok(dom_text);
      check_eq(dom_roundtrip.root().size(), std::size_t{record_count});
      const std::string pretty_text = ok(pretty(input), "large pretty");
      check(pretty_text.size() > input.size(), "pretty grows document");
      const std::string canonical_text = ok(canonical(input), "large canon");
      check_eq(ok(canonical(pretty_text), "canonical pretty"),
               canonical_text);
      check_eq(ok(canonical(canonical_text), "canonical idempotent"),
               canonical_text);
      check_eq(ok(canonical(dom_text), "canonical dom text"),
               canonical_text);
      const digest input_digest = ok(fingerprint(input), "large digest");
      check_eq(input_digest.value, fnv1a64(canonical_text));
      check_eq(input_digest.hex(), hex64(fnv1a64(canonical_text)));
      check_eq(ok(fingerprint(dom_text), "dom digest").value,
               input_digest.value);
      check_eq(ok(fingerprint(pretty_text), "pretty digest").value,
               input_digest.value);
      check_eq(ok(minify(canonical_text), "minify canonical"),
               canonical_text);
      const std::string pruned_text = ok(prune(input), "large prune");
      const document pruned_dom = dom_ok(pruned_text);
      check_eq(pruned_dom.root().size(), std::size_t{record_count});
      check_eq(ok(prune(pruned_text), "prune idempotent"), pruned_text);
      std::string pruned_text_sample;
      pruned_text_sample.reserve(expected_text.size());
      for (int i = 0; i < record_count; ++i) {
        const auto item = pruned_dom.root()[static_cast<std::size_t>(i)];
        pruned_text_sample += item["name"].as_string();
        pruned_text_sample += item["note"].as_string();
      }
      check_eq(pruned_text_sample, expected_text);
      check_eq(ok(shape(input), "large shape"),
               std::string{"{\"type\":\"array\",\"items\":{\"type\":\"object\","
                           "\"fields\":{\"active\":{\"type\":\"boolean\"},"
                           "\"id\":{\"type\":\"integer\"},"
                           "\"name\":{\"type\":\"string\"},"
                           "\"note\":{\"type\":\"string\"},"
                           "\"score\":{\"type\":\"number\"},"
                           "\"tags\":{\"type\":\"array\",\"items\":"
                           "{\"type\":\"string\"}}},\"required\":[\"active\","
                           "\"id\",\"name\",\"note\",\"score\",\"tags\"]}}"});

      std::string blob_decoded;
      std::string blob_encoded;
      const std::string plain_part(63, 'a');
      const std::string tail_part(30, 'b');
      for (int i = 0; i < 3000; ++i) {
        blob_decoded += plain_part;
        blob_decoded.push_back('\n');
        blob_decoded += bytes({0xC3, 0xA9});
        blob_decoded.push_back('"');
        blob_decoded.push_back('\\');
        blob_decoded += tail_part;
        blob_encoded += plain_part;
        blob_encoded += "\\n\\u00e9\\\"\\\\";
        blob_encoded += tail_part;
      }
      const std::string blob_json =
          "{\"blob\":\"" + blob_encoded + "\"}";
      check(blob_json.size() > 260000, "large blob generated");
      const document blob_doc = dom_ok(blob_json);
      const struct {
        std::string_view text;
      } blob_check{blob_doc.root()["blob"].as_string()};
      check_eq(blob_check.text.size(), blob_decoded.size());
      check_eq(fnv1a64(blob_check.text), fnv1a64(blob_decoded));
      check_eq(ok(minify(blob_json), "blob minify"), blob_json);
      const std::string blob_canonical =
          ok(canonical(blob_json), "blob canonical");
      auto blob_canonical_dom = reflect::json::parse(blob_canonical);
      check(blob_canonical_dom.has_value(), "blob canonical reparses");
      if (blob_canonical_dom) {
        check_eq(blob_canonical_dom->root()["blob"].as_string().size(),
                 blob_decoded.size());
        check_eq(fnv1a64(blob_canonical_dom->root()["blob"].as_string()),
                 fnv1a64(blob_decoded));
      }
      const std::string blob_pretty = ok(pretty(blob_json), "blob pretty");
      auto blob_pretty_dom = reflect::json::parse(blob_pretty);
      check(blob_pretty_dom.has_value(), "blob pretty reparses");
      if (blob_pretty_dom) {
        check_eq(fnv1a64(blob_pretty_dom->root()["blob"].as_string()),
                 fnv1a64(blob_decoded));
      }
      const structural_index blob_tape =
          scan_ok(blob_json, {}, "blob tape");
      check_eq(blob_tape.size(), std::size_t{3});
      check_eq(blob_tape.at(0).count, std::uint32_t{1});
      validate_tape(blob_json, blob_tape, "blob tape");

      std::string ints_json = "[";
      std::int64_t int_sum = 0;
      for (int i = 0; i < 4000; ++i) {
        if (i != 0) {
          ints_json.push_back(',');
        }
        const int value = (i * 17) % 1000 - 500;
        ints_json += std::to_string(value);
        int_sum += value;
      }
      ints_json.push_back(']');
      auto od_ints = reflect::json::ondemand::parse<std::vector<int>>(
          ints_json);
      auto dom_ints = reflect::json::parse<std::vector<int>>(ints_json);
      auto doc_ints = reflect::json::parse(ints_json);
      check(od_ints.has_value(), "typed vector ondemand");
      check(dom_ints.has_value(), "typed vector DOM");
      check(doc_ints.has_value(), "typed vector document");
      if (od_ints && dom_ints && doc_ints) {
        check_eq(od_ints->size(), std::size_t{4000});
        check_eq(*od_ints, *dom_ints);
        std::int64_t od_sum = 0;
        std::int64_t dom_sum = 0;
        for (const int value : *od_ints) {
          od_sum += value;
        }
        for (const int value : *dom_ints) {
          dom_sum += value;
        }
        check_eq(od_sum, int_sum);
        check_eq(dom_sum, int_sum);
        auto legacy = reflect::engine::from_document<std::vector<int>>(
            *doc_ints);
        check(legacy.has_value(), "legacy int vector");
        if (legacy) {
          check_eq(*legacy, *od_ints);
        }
      }
    }};

enum class final_edge_color : int { red = 1, green = 2 };

auto reflect_enum(const final_edge_color&) {
  return std::tuple{
      reflect::engine::enum_entry<final_edge_color>{final_edge_color::red,
                                                    "red"},
      reflect::engine::enum_entry<final_edge_color>{final_edge_color::green,
                                                    "green"},
  };
}

enum class final_edge_plain : int { low = 1, high = 2 };

struct final_edge_container {
  std::int64_t id = 0;
  double score = 0.0;
  bool active = false;
  std::string label;
  std::array<int, 2> point{0, 0};
  std::pair<std::string, int> pair_value;
  std::tuple<int, bool> tuple_value;
  std::map<std::string, int> table;
  final_edge_color color = final_edge_color::red;
  std::optional<int> extra;
};

auto reflect_fields(const final_edge_container&) {
  return std::tuple{
      reflect::engine::field{"id", &final_edge_container::id},
      reflect::engine::field{"score", &final_edge_container::score},
      reflect::engine::field{"active", &final_edge_container::active},
      reflect::engine::field{"label", &final_edge_container::label},
      reflect::engine::field{"point", &final_edge_container::point},
      reflect::engine::field{"pair_value",
                             &final_edge_container::pair_value},
      reflect::engine::field{"tuple_value",
                             &final_edge_container::tuple_value},
      reflect::engine::field{"table", &final_edge_container::table},
      reflect::engine::field{"color", &final_edge_container::color},
      reflect::engine::field{"extra", &final_edge_container::extra},
  };
}

struct final_stream_item {
  int id = 0;
  final_edge_color color = final_edge_color::red;
};

auto reflect_fields(const final_stream_item&) {
  return std::tuple{
      reflect::engine::field{"id", &final_stream_item::id},
      reflect::engine::field{"color", &final_stream_item::color},
  };
}

void check_edge_container_equal(const final_edge_container& left,
                                const final_edge_container& right) {
  check_eq(left.id, right.id);
  check_eq(left.score, right.score);
  check_eq(left.active, right.active);
  check_eq(left.label, right.label);
  check_eq(left.point[0], right.point[0]);
  check_eq(left.point[1], right.point[1]);
  check_eq(left.pair_value.first, right.pair_value.first);
  check_eq(left.pair_value.second, right.pair_value.second);
  check_eq(std::get<0>(left.tuple_value),
           std::get<0>(right.tuple_value));
  check_eq(std::get<1>(left.tuple_value),
           std::get<1>(right.tuple_value));
  check_eq(left.table.size(), right.table.size());
  check(left.table == right.table, "tables equal");
  check(left.color == right.color, "colors equal");
  check(left.extra == right.extra, "extras equal");
}

// @test final.api.direct_typed.compact_fallback_edges
[[maybe_unused]] static const registrar test_final_direct_typed_edges{
    "final.api.direct_typed.compact_fallback_edges", [] {
      const std::string compact =
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null})";
      auto check_parsers = [&](const std::string& input,
                               const parse_options& options,
                               std::int64_t expected_id,
                               std::string_view what) {
        auto dom = reflect::json::parse<final_edge_container>(input, options);
        auto od = reflect::json::ondemand::parse<final_edge_container>(
            input, options);
        auto doc = reflect::json::parse(input, options);
        if (!dom || !od || !doc) {
          fail(std::string{what} + ": expected all parsers to succeed");
        }
        check_eq(dom->id, expected_id);
        check_edge_container_equal(*dom, *od);
        auto legacy =
            reflect::engine::from_document<final_edge_container>(*doc);
        auto got = reflect::json::get<final_edge_container>(*doc);
        auto from_value =
            reflect::json::from_value<final_edge_container>(doc->root());
        if (!legacy || !got || !from_value) {
          fail(std::string{what} + ": expected reflection APIs to succeed");
        }
        check_edge_container_equal(*dom, *legacy);
        check_edge_container_equal(*dom, *got);
        check_edge_container_equal(*dom, *from_value);
        const std::string reserialized = reflect::json::stringify(*dom);
        auto reparsed = reflect::json::ondemand::parse<
            final_edge_container>(reserialized);
        check(reparsed.has_value(),
              std::string{what} + ": reserialized reparses");
        if (reparsed) {
          check_edge_container_equal(*dom, *reparsed);
        }
      };
      check_parsers(compact, parse_options{}, 5, "compact");
      const std::string spaced =
          R"( { "extra" : null , "color" : "green" , "table" : { "x" : 5 } ,)"
          R"( "tuple_value" : [ 4 , false ] , "pair_value" : [ "k" , 3 ] ,)"
          R"( "point" : [ 1 , 2 ] , "label" : "alpha" , "active" : true ,)"
          R"( "score" : 2.5 , "id" : 5 } )";
      check_parsers(spaced, parse_options{}, 5, "spaced");
      const std::string escaped =
          R"({"i\u0064":5,"score":-0.0,"active":true,"label":"a\u0062c",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("t\u0061ble":{"x":5},"color":"green","extra":7})";
      auto escaped_dom =
          reflect::json::parse<final_edge_container>(escaped);
      auto escaped_od =
          reflect::json::ondemand::parse<final_edge_container>(escaped);
      check(escaped_dom.has_value() && escaped_od.has_value(),
            "escaped keys parse");
      if (escaped_dom && escaped_od) {
        check_eq(escaped_dom->label, std::string{"abc"});
        check_eq(escaped_dom->table.at("x"), 5);
        check(std::signbit(escaped_dom->score), "negative zero DOM");
        check(std::signbit(escaped_od->score), "negative zero ondemand");
        check_edge_container_equal(*escaped_dom, *escaped_od);
      }
      const std::string unknown =
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null,)"
          R"("unknown":{"deep":[1,2,3]}})";
      check_parsers(unknown, parse_options{}, 5, "unknown field fallback");
      const std::string duplicate =
          R"({"id":1,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null,"id":9})";
      check_parsers(duplicate, parse_options{}, 9, "duplicate last");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_dom =
          reflect::json::parse<final_edge_container>(duplicate, first);
      auto first_od = reflect::json::ondemand::parse<final_edge_container>(
          duplicate, first);
      check(first_dom.has_value() && first_dom->id == 1, "first DOM");
      check(first_od.has_value() && first_od->id == 1, "first ondemand");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto reject_dom =
          reflect::json::parse<final_edge_container>(duplicate, reject);
      auto reject_od = reflect::json::ondemand::parse<final_edge_container>(
          duplicate, reject);
      check(!reject_dom.has_value() && !reject_od.has_value(),
            "reject duplicate");
      if (!reject_dom && !reject_od) {
        check_eq(reject_dom.error().code, error_code::duplicate_key);
        check_eq(reject_od.error().code, error_code::duplicate_key);
      }
      const std::vector<std::string> malformed = {
          "",
          "{",
          R"({"id":5})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"oops","extra":null})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":"s"},"color":"green","extra":null})",
          R"({"id":5,"score":1e999,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,2],)"
          R"("table":{"x":5},"color":"green","extra":null})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":1.5})",
          R"({"id":5,"score":2.5,"active":true,"label":"alpha",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"color":"green","extra":null} x)",
      };
      for (const std::string& input : malformed) {
        for (const duplicate_keys policy :
             {duplicate_keys::last_wins, duplicate_keys::reject}) {
          parse_options options;
          options.duplicates = policy;
          auto dom = reflect::json::parse<final_edge_container>(input,
                                                                 options);
          auto od = reflect::json::ondemand::parse<final_edge_container>(
              input, options);
          check(!dom.has_value() && !od.has_value(),
                "malformed typed rejected: " + input);
          if (dom || od) {
            continue;
          }
          auto doc = reflect::json::parse(input, options);
          if (!doc) {
            check_eq(error_key(dom.error()), error_key(doc.error()));
          } else {
            auto legacy =
                reflect::engine::from_document<final_edge_container>(*doc);
            if (legacy) {
              fail("legacy DOM unexpectedly succeeded: " + input);
            }
            check_eq(error_key(dom.error()), error_key(legacy.error()));
          }
          auto od_doc = reflect::json::ondemand::parse(input, options);
          if (!od_doc) {
            check_eq(od.error().code, od_doc.error().code);
            check_eq(od.error().offset, od_doc.error().offset);
          } else {
            auto legacy_od = od_doc->root().get<final_edge_container>();
            if (legacy_od) {
              fail("legacy ondemand unexpectedly succeeded: " + input);
            }
            check_eq(error_key(od.error()), error_key(legacy_od.error()));
          }
        }
      }
      parse_options shallow;
      shallow.max_depth = 1;
      auto depth_dom = reflect::json::parse<final_edge_container>(compact,
                                                                  shallow);
      auto depth_od = reflect::json::ondemand::parse<final_edge_container>(
          compact, shallow);
      auto depth_doc = reflect::json::parse(compact, shallow);
      check(!depth_dom.has_value() && !depth_od.has_value() &&
                !depth_doc.has_value(),
            "shallow depth rejects nested record");
      if (!depth_dom && !depth_od && !depth_doc) {
        check_eq(depth_doc.error().code, error_code::max_depth);
        check_eq(depth_dom.error().code, error_code::max_depth);
        check_eq(depth_od.error().code, error_code::max_depth);
      }

      const auto arr = reflect::json::parse<std::array<int, 3>>("[1,2,3]");
      check(arr.has_value() && (*arr)[1] == 2, "array breadth");
      auto arr_bad = reflect::json::parse<std::array<int, 3>>("[1,2]");
      check(!arr_bad.has_value(), "array size mismatch");
      if (!arr_bad) {
        check_eq(arr_bad.error().message,
                 std::string{"array size mismatch: expected 3"});
      }
      const auto pair_value =
          reflect::json::parse<std::pair<std::string, int>>(R"(["p",8])");
      check(pair_value.has_value() && pair_value->second == 8,
            "pair breadth");
      const auto tuple_value =
          reflect::json::parse<std::tuple<int, bool, std::string>>(
              R"([9,false,"t"])");
      check(tuple_value.has_value() && !std::get<1>(*tuple_value),
            "tuple breadth");
      const auto map_value =
          reflect::json::parse<std::map<std::string, int>>(
              R"({"z":2,"a":1})");
      check(map_value.has_value(), "map breadth");
      if (map_value) {
        check_eq(reflect::json::stringify(*map_value),
                 std::string{R"({"a":1,"z":2})"});
      }
      auto map_bad =
          reflect::json::parse<std::map<std::string, int>>(R"({"a":"x"})");
      check(!map_bad.has_value(), "map bad value");
      if (!map_bad) {
        check_eq(map_bad.error().path, std::string{"/a"});
      }
      const auto named_enum =
          reflect::json::parse<final_edge_color>(R"("green")");
      check(named_enum.has_value() && *named_enum == final_edge_color::green,
            "named enum breadth");
      auto enum_bad =
          reflect::json::parse<final_edge_color>(R"("blue")");
      check(!enum_bad.has_value(), "unknown enum breadth");
      if (!enum_bad) {
        check_eq(enum_bad.error().message,
                 std::string{"unknown enum value 'blue'"});
      }
      const auto plain_enum =
          reflect::json::parse<final_edge_plain>("2");
      check(plain_enum.has_value() && *plain_enum == final_edge_plain::high,
            "plain enum breadth");
      auto sv_doc = reflect::json::parse(R"({"k":4,"m":5})");
      check(sv_doc.has_value(), "map string_view document");
      if (sv_doc) {
        auto sv_map = reflect::engine::from_document<
            std::map<std::string_view, int>>(*sv_doc);
        check(sv_map.has_value(), "map string_view extraction");
        if (sv_map) {
          check_eq(sv_map->at("k"), 4);
          check_eq(sv_map->at("m"), 5);
        }
      }
      std::string serialized;
      reflect::json::stringify_to(serialized, std::vector<int>{1, 2});
      check_eq(serialized, std::string{"[1,2]"});
      auto uint_value =
          reflect::json::ondemand::parse<std::uint64_t>(
              "18446744073709551615");
      check(uint_value.has_value(), "ondemand uint64 max");
      if (uint_value) {
        check_eq(*uint_value, std::numeric_limits<std::uint64_t>::max());
      }
    }};

// @test final.scanner.stage2.indexer_boundaries
[[maybe_unused]] static const registrar test_final_scanner_stage2_indexer{
    "final.scanner.stage2.indexer_boundaries", [] {
      const parse_options legacy_options = [] {
        parse_options options;
        options.duplicates = duplicate_keys::reject;
        return options;
      }();
      const std::string mixed =
          R"([true,false,null,0,-12,1.5e-3,"s","a\u0042\n"])";
      for (std::size_t shift = 0; shift <= 63; ++shift) {
        const std::string input = std::string(shift, ' ') + mixed;
        const structural_index fast = scan_ok(input, {}, "shift fast");
        const structural_index legacy =
            scan_ok(input, legacy_options, "shift legacy");
        compare_tapes(input, fast, legacy,
                      "bit indexer shift " + std::to_string(shift));
        validate_tape(input, fast,
                      "bit indexer shift " + std::to_string(shift));
        check_eq(fast.at(0).kind, token_kind::array);
        check_eq(fast.at(0).begin, static_cast<std::uint32_t>(shift));
        check_eq(fast.at(0).count, std::uint32_t{8});
        check_eq(fast.at(0).subtree_end, std::uint32_t{9});
        check_eq(fast.at(8).kind, token_kind::string_escaped);
        check_eq(fast.at(8).end,
                 static_cast<std::uint32_t>(input.size() - 1));
      }
      std::string nested_object;
      for (int depth = 0; depth < 64; ++depth) {
        nested_object += "{\"k\":";
      }
      nested_object += "1";
      nested_object.append(64, '}');
      const structural_index nested_fast =
          scan_ok(nested_object, {}, "nested objects fast");
      const structural_index nested_legacy =
          scan_ok(nested_object, legacy_options, "nested objects legacy");
      compare_tapes(nested_object, nested_fast, nested_legacy,
                    "nested 64 objects");
      validate_tape(nested_object, nested_fast, "nested 64 objects");
      check_eq(nested_fast.size(), std::size_t{129});
      check_eq(nested_fast.at(0).kind, token_kind::object);
      check_eq(nested_fast.at(0).end,
               static_cast<std::uint32_t>(nested_object.size()));
      check_eq(nested_fast.at(128).kind, token_kind::number);
      check_eq(nested_fast.at(128).begin,
               static_cast<std::uint32_t>(nested_object.size() - 65));
      check_eq(nested_fast.at(128).end,
               static_cast<std::uint32_t>(nested_object.size() - 64));

      const std::string spaced_string =
          "[\"" + std::string(60, 'a') + "\\ud83d\\ude00" + "\",123]";
      const structural_index surrogate_fast =
          scan_ok(spaced_string, {}, "surrogate fast");
      const structural_index surrogate_legacy =
          scan_ok(spaced_string, legacy_options, "surrogate legacy");
      compare_tapes(spaced_string, surrogate_fast, surrogate_legacy,
                    "surrogate pair across block");
      validate_tape(spaced_string, surrogate_fast, "surrogate pair");
      check_eq(surrogate_fast.at(1).kind, token_kind::string_escaped);
      check_eq(surrogate_fast.at(1).end,
               static_cast<std::uint32_t>(spaced_string.size() - 5));

      for (const std::size_t count :
           {std::size_t{63}, std::size_t{64}, std::size_t{65},
            std::size_t{127}, std::size_t{128}, std::size_t{129}}) {
        std::string array = "[";
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            array.push_back(',');
          }
          array += (i % 3 == 0) ? "true" : (i % 3 == 1) ? "1.25" : "\"x\"";
        }
        array.push_back(']');
        const structural_index fast = scan_ok(array, {}, "count fast");
        const structural_index legacy =
            scan_ok(array, legacy_options, "count legacy");
        compare_tapes(array, fast, legacy,
                      "count boundary " + std::to_string(count));
        validate_tape(array, fast,
                      "count boundary " + std::to_string(count));
        check_eq(fast.size(), count + 1);
        check_eq(fast.at(0).count, static_cast<std::uint32_t>(count));
        check_eq(fast.at(0).subtree_end,
                 static_cast<std::uint32_t>(count + 1));
      }
      const std::string root_scalar = "  true \t\n";
      const structural_index scalar_tape =
          scan_ok(root_scalar, {}, "root scalar whitespace");
      check_eq(scalar_tape.size(), std::size_t{1});
      check_eq(scalar_tape.at(0).kind, token_kind::true_value);
      check_eq(scalar_tape.at(0).begin, std::uint32_t{2});
      check_eq(scalar_tape.at(0).end, std::uint32_t{6});
      const structural_index scalar_legacy =
          scan_ok(root_scalar, legacy_options, "root scalar legacy");
      compare_tapes(root_scalar, scalar_tape, scalar_legacy,
                    "root scalar whitespace parity");
      const std::string duplicate = R"({"a":1,"a":2})";
      auto duplicate_reject =
          reflect::json::scanner::build(duplicate, legacy_options);
      check(!duplicate_reject.has_value(), "duplicate reject fails");
      if (!duplicate_reject) {
        check_eq(duplicate_reject.error().code, error_code::duplicate_key);
      }
      parse_options trailing;
      trailing.allow_trailing = true;
      const structural_index trailing_tape =
          scan_ok("[1] junk [", trailing, "trailing tape");
      check_eq(trailing_tape.size(), std::size_t{2});
      check_eq(trailing_tape.at(0).end, std::uint32_t{3});
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string raw_utf8 = "[\"" + std::string(65, 'x') +
                                   "\xFF\"]";
      auto lenient_scan = reflect::json::scanner::build(raw_utf8, lenient);
      auto strict_scan = reflect::json::scanner::build(raw_utf8);
      check(lenient_scan.has_value(), "lenient utf8 tape");
      check(!strict_scan.has_value(), "strict utf8 fails");
      if (!strict_scan) {
        check_eq(strict_scan.error().code, error_code::invalid_utf8);
      }
    }};

// @test final.builder.io.stream_validate_edges
[[maybe_unused]] static const registrar test_final_builder_io_stream_edges{
    "final.builder.io.stream_validate_edges", [] {
      using reflect::json::builder;
      using reflect::json::builder_options;

      struct guarded_chars {
        char bytes[3] = {'a', 'b', 'c'};
        char guard = 'Z';
      };
      guarded_chars guarded;
      builder text;
      text.value(guarded.bytes);
      const document guarded_doc = ok(text.build(), "guarded char array");
      check_eq(guarded_doc.root().as_string(), std::string_view{"abc"});
      check_eq(guarded.guard, 'Z');
      char terminated[4] = {'w', 'x', 'y', '\0'};
      text.value(terminated);
      const document terminated_doc =
          ok(text.build(), "terminated char array");
      check_eq(terminated_doc.root().as_string(), std::string_view{"wxy"});
      const char bare[2] = {'m', 'n'};
      text.value(bare);
      const document bare_doc = ok(text.build(), "const char array");
      check_eq(bare_doc.root().as_string(), std::string_view{"mn"});
      char embedded[4] = {'a', '\0', 'b', 'c'};
      text.value(embedded);
      const document embedded_doc = ok(text.build(), "embedded nul array");
      check_eq(embedded_doc.root().as_string(),
               std::string_view{"a\0bc", 4});
      const std::string encoded = reflect::json::stringify(embedded_doc);
      check_eq(encoded, std::string{R"("a\u0000bc")"});
      const document decoded = dom_ok(encoded);
      check_eq(decoded.root().as_string(), std::string_view{"a\0bc", 4});
      const char* null_pointer = nullptr;
      text.value(null_pointer);
      const document null_doc = ok(text.build(), "null char pointer");
      check(null_doc.root().is_null(), "null char pointer builds null");
      text.begin_array().value(embedded).value("lit").end_array();
      const document array_doc = ok(text.build(), "char array container");
      check_eq(array_doc.root().size(), std::size_t{2});
      check_eq(array_doc.root()[1].as_string(), std::string_view{"lit"});

      builder enums;
      enums.value(final_edge_color::green);
      const document named_doc = ok(enums.build(), "named enum");
      check_eq(named_doc.root().as_string(), std::string_view{"green"});
      enums.value(final_edge_plain::high);
      const document plain_doc = ok(enums.build(), "plain enum");
      check_eq(plain_doc.root().as_int64(), std::int64_t{2});
      enums.value(std::vector<final_edge_color>{final_edge_color::red,
                                                final_edge_color::green});
      const document enum_vec_doc = ok(enums.build(), "enum vector");
      check_eq(reflect::json::stringify(enum_vec_doc),
               std::string{R"(["red","green"])"});
      const final_edge_color invalid =
          static_cast<final_edge_color>(7);
      enums.begin_object().key("bad").value(invalid);
      check(enums.failed(), "invalid enum latches");
      check_eq(enums.error().code, error_code::type_mismatch);
      check_eq(enums.error().message,
               std::string{"enum value is not listed in reflect_enum"});
      auto enum_build = enums.build();
      check(!enum_build.has_value(), "invalid enum build fails");
      enums.clear();
      enums.value(final_edge_color::red);
      const document enum_recovered = ok(enums.build(), "enum recovery");
      check_eq(enum_recovered.root().as_string(), std::string_view{"red"});

      builder numbers;
      for (const double value :
           {std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::infinity(),
            -std::numeric_limits<double>::infinity()}) {
        numbers.clear();
        numbers.number(value);
        check(numbers.failed(), "non-finite number latches");
        check_eq(numbers.error().code, error_code::number_out_of_range);
        check_eq(numbers.error().message,
                 std::string{"number() requires a finite double value"});
        auto built = numbers.build();
        check(!built.has_value(), "non-finite build fails");
        if (!built) {
          check_eq(built.error().code, error_code::number_out_of_range);
        }
      }
      numbers.clear();
      numbers.value(final_float_t{
          std::numeric_limits<float>::infinity()});
      check(numbers.failed(), "reflected non-finite latches");
      check_eq(numbers.error().message,
               std::string{"value contains a non-finite number"});
      auto reflected_build = numbers.build();
      check(!reflected_build.has_value(),
            "reflected non-finite build fails");
      numbers.clear();
      numbers.value(std::vector<double>{
          1.0, std::numeric_limits<double>::quiet_NaN()});
      check(numbers.failed(), "vector non-finite latches");
      numbers.clear();
      numbers.value(-0.0);
      const document negative_zero = ok(numbers.build(), "negative zero");
      check(std::signbit(negative_zero.root().as_double()),
            "builder negative zero preserved");

      builder reject;
      reject.begin_object();
      for (int index = 0; index < 1024; ++index) {
        reject.key("k" + std::to_string(index)).integer(index);
      }
      reject.key("k1000").integer(-1);
      check(reject.failed(), "duplicate in large object latches");
      check_eq(reject.error().code, error_code::duplicate_key);
      check_eq(reject.error().message,
               std::string{"duplicate object key 'k1000'"});
      auto reject_build = reject.build();
      check(!reject_build.has_value(), "duplicate build fails");
      reject.clear();
      reject.integer(4);
      const document reject_recovered = ok(reject.build(), "reject recover");
      check_eq(reject_recovered.root().as_int64(), std::int64_t{4});

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.begin_object();
      for (int index = 0; index < 700; ++index) {
        last.key("k" + std::to_string(index)).integer(index);
      }
      last.key("k0")
          .begin_object()
          .key("k0")
          .integer(1)
          .end_object()
          .key("k0")
          .integer(8)
          .key("k699")
          .integer(-2)
          .end_object();
      const document last_doc = ok(last.build(), "last wins large");
      check_eq(last_doc.root().size(), std::size_t{700});
      check_eq(last_doc.root().key_at(0), std::string_view{"k0"});
      check_eq(last_doc.root()["k0"].as_int64(), std::int64_t{8});
      check_eq(last_doc.root()["k699"].as_int64(), std::int64_t{-2});
      check_eq(last_doc.root()["k350"].as_int64(), std::int64_t{350});

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.begin_object()
          .key("same")
          .integer(1)
          .key("child")
          .begin_object()
          .key("same")
          .integer(2)
          .key("same")
          .integer(3)
          .end_object()
          .key("same")
          .integer(4)
          .end_object();
      const document first_doc = ok(first.build(), "first wins frames");
      check_eq(reflect::json::stringify(first_doc),
               std::string{R"({"same":1,"child":{"same":2}})"});

      const std::filesystem::path empty;
      auto read = reflect::json::io::read_text_file(empty);
      check(!read.has_value(), "empty read path");
      if (!read) {
        check_eq(read.error().code, error_code::custom);
        check_eq(read.error().message,
                 std::string{"file does not exist: ''"});
      }
      auto parsed_file = reflect::json::io::parse_file(empty);
      check(!parsed_file.has_value(), "empty parse path");
      if (!parsed_file) {
        check_eq(parsed_file.error().message,
                 std::string{"file does not exist: ''"});
      }
      auto written = reflect::json::io::write_text_file(empty, "x");
      check(!written.has_value(), "empty write path");
      if (!written) {
        check_eq(written.error().message,
                 std::string{"cannot open file '' for writing"});
      }
      const document empty_doc = dom_ok("{}");
      auto write_doc = reflect::json::io::write_file(empty, empty_doc);
      auto write_val =
          reflect::json::io::write_file(empty, empty_doc.root());
      check(!write_doc.has_value() && !write_val.has_value(),
            "empty write_file paths");
      if (!write_doc && !write_val) {
        check_eq(write_doc.error().message,
                 std::string{"cannot open file '' for writing"});
        check_eq(write_val.error().message, write_doc.error().message);
      }

      const std::string ndjson =
          "{\"id\":1,\"color\":\"red\"}\r\n"
          "{\"id\":2,\"color\":\"green\"}\n";
      auto items = reflect::json::parse_many_typed<final_stream_item>(
          ndjson, reflect::json::stream::stream_format::newline_delimited);
      check(items.has_value(), "typed stream records");
      if (items) {
        check_eq(items->size(), std::size_t{2});
        check_eq(items->at(1).id, 2);
        check(items->at(1).color == final_edge_color::green,
              "stream enum value");
      }
      const std::string sequence =
          std::string{'\x1e'} + "{\"id\":3,\"color\":\"green\"}\n" +
          std::string{'\x1e'} + "{\"id\":4,\"color\":\"red\"}\n";
      auto sequence_items = reflect::json::parse_many_typed<final_stream_item>(
          sequence, reflect::json::stream::stream_format::json_sequence);
      check(sequence_items.has_value() && sequence_items->size() == 2,
            "json_sequence typed records");
      auto bad_sequence = reflect::json::parse_many_typed<final_stream_item>(
          "{\"id\":3,\"color\":\"green\"}\n",
          reflect::json::stream::stream_format::json_sequence);
      check(!bad_sequence.has_value(), "json_sequence missing separator");
      const std::string array_stream =
          R"([{"id":5,"color":"red"},{"id":6,"color":"green"}])";
      auto array_items = reflect::json::parse_many_typed<final_stream_item>(
          array_stream,
          reflect::json::stream::stream_format::comma_delimited_array);
      check(array_items.has_value() && array_items->size() == 2,
            "comma_delimited_array typed");
      auto comma_items = reflect::json::parse_many_typed<final_stream_item>(
          R"({"id":7,"color":"red"},{"id":8,"color":"green"})",
          reflect::json::stream::stream_format::comma_delimited);
      check(comma_items.has_value() && comma_items->size() == 2,
            "comma_delimited typed");
      auto owning = reflect::json::parse_many_owning(
          std::string{"1\n2\n3\n"},
          reflect::json::stream::stream_format::newline_delimited);
      std::size_t owning_count = 0;
      for (const auto& doc : owning) {
        static_cast<void>(doc.type());
        ++owning_count;
      }
      check_eq(owning_count, std::size_t{3});
      check(!owning.failed(), "owning stream completes");
      check(reflect::json::validate("[1,2,3]").has_value(),
            "validate valid document");
      check(!reflect::json::validate("{\"a\":}").has_value(),
            "validate malformed document");
      check(reflect::json::is_valid(R"({"a":1})"), "is_valid true");
      check(!reflect::json::is_valid("1 2"), "is_valid false");
      auto count = reflect::json::validate_many("1\n2\n3\n");
      check(count.has_value() && *count == 3, "validate_many count");
      check(reflect::json::is_valid_many("1 2 3"),
            "is_valid_many true");
      check(!reflect::json::is_valid_many("1 x"), "is_valid_many false");
      auto bad_many = reflect::json::validate_many(
          "{\"a\":1}\n{\"a\":}\n");
      check(!bad_many.has_value(), "validate_many malformed");
      if (!bad_many) {
        check_eq(bad_many.error().code, error_code::syntax);
        check_eq(std::string_view{bad_many.error().path},
                 std::string_view{"/1"});
      }
      auto bad_typed = reflect::json::parse_many_typed<final_stream_item>(
          "{\"id\":1,\"color\":\"red\"}\n{\"id\":2,\"color\":\"oops\"}\n",
          reflect::json::stream::stream_format::newline_delimited);
      check(!bad_typed.has_value(), "typed stream enum error");
      if (!bad_typed) {
        check_eq(bad_typed.error().code, error_code::type_mismatch);
      }
    }};

// @test final.depth.recursive_vs_scanner_contract
[[maybe_unused]] static const registrar test_final_depth_frontends{
    "final.depth.recursive_vs_scanner_contract", [] {
      parse_options huge;
      huge.max_depth = reflect::engine::format::hard_max_depth;
      auto nested_arrays = [](std::size_t depth) {
        std::string input(depth, '[');
        input.push_back('1');
        input.append(depth, ']');
        return input;
      };
      const std::string arrays_1024 = nested_arrays(1024);
      const std::string arrays_1025 = nested_arrays(1025);
      auto dom_1024 = reflect::json::parse(arrays_1024, huge);
      check(dom_1024.has_value(), "DOM accepts 1024 nesting");
      auto dom_1025 = reflect::json::parse(arrays_1025, huge);
      check(!dom_1025.has_value(), "DOM rejects 1025 nesting");
      if (!dom_1025) {
        check_eq(dom_1025.error().code, error_code::max_depth);
        check_eq(dom_1025.error().offset, std::size_t{1024});
        check_eq(std::string_view{dom_1025.error().message},
                 std::string_view{"maximum nesting depth exceeded"});
      }
      // The scanner honors the full hard clamp of 4096 even though the
      // recursive DOM parser is capped at 1024.
      const structural_index scanned_1025 =
          scan_ok(arrays_1025, huge, "scanner 1025");
      check_eq(scanned_1025.size(), std::size_t{1026});
      const std::string arrays_4096 = nested_arrays(4096);
      const structural_index scanned_4096 =
          scan_ok(arrays_4096, huge, "scanner 4096");
      check_eq(scanned_4096.size(), std::size_t{4097});
      auto scanned_4097 =
          reflect::json::scanner::build(nested_arrays(4097), huge);
      check(!scanned_4097.has_value(), "scanner rejects 4097 nesting");
      if (!scanned_4097) {
        check_eq(scanned_4097.error().code, error_code::max_depth);
        check_eq(scanned_4097.error().offset, std::size_t{4096});
      }
      // The on-demand document parser is scanner-backed and accepts 4096.
      auto od_1025 = reflect::json::ondemand::parse(arrays_1025, huge);
      check(od_1025.has_value(), "on-demand accepts 1025 nesting");
      auto od_4096 = reflect::json::ondemand::parse(arrays_4096, huge);
      check(od_4096.has_value(), "on-demand accepts 4096 nesting");
      if (od_4096) {
        check(od_4096->valid(), "on-demand 4096 document valid");
        check(od_4096->root().is_array(), "on-demand 4096 root array");
      }
      // Typed reflect::json::parse<T> falls back to the recursive DOM parser
      // when the direct reader rejects the input, so it inherits the 1024 cap.
      auto typed_1025 =
          reflect::json::parse<std::vector<int>>(arrays_1025, huge);
      check(!typed_1025.has_value(),
            "typed parse fallback rejects 1025 nesting");
      if (!typed_1025) {
        check_eq(typed_1025.error().code, error_code::max_depth);
        check_eq(typed_1025.error().offset, std::size_t{1024});
      }
    }};


enum class final_audit_enum : int { listed = 1 };

[[maybe_unused]] auto reflect_enum(const final_audit_enum&) {
  return std::tuple{reflect::engine::enum_entry<final_audit_enum>{
      final_audit_enum::listed, "listed"}};
}

struct final_audit_base {
  final_audit_enum mode = final_audit_enum::listed;
};

struct final_audit_derived : final_audit_base {
  int value = 0;
};

[[maybe_unused]] auto reflect_fields(const final_audit_base&) {
  return std::tuple{
      reflect::engine::field{"mode", &final_audit_base::mode}};
}

[[maybe_unused]] auto reflect_fields(const final_audit_derived&) {
  return std::tuple{
      reflect::engine::field{"value", &final_audit_derived::value}};
}

[[maybe_unused]] auto reflect_bases(const final_audit_derived&) {
  return std::tuple{reflect::engine::base<final_audit_base>{}};
}

// @test final.api.try_stringify.error_precedence
[[maybe_unused]] static const registrar test_final_try_stringify_errors{
    "final.api.try_stringify.error_precedence", [] {
      write_options bad_options;
      bad_options.pretty = true;
      bad_options.indent = reflect::json::max_pretty_indent + 1U;

      final_audit_derived bad_derived;
      bad_derived.mode = static_cast<final_audit_enum>(9);
      bool derived_threw = false;
      try {
        (void)reflect::json::stringify(bad_derived, bad_options);
      } catch (const std::invalid_argument& problem) {
        derived_threw = std::string_view{problem.what()} ==
                        "enum value is not listed in reflect_enum";
      }
      check(derived_threw,
            "stringify DOM path reports conversion error before options");
      auto derived_error =
          reflect::json::try_stringify(bad_derived, bad_options);
      check(!derived_error.has_value(),
            "try_stringify DOM path reports conversion error");
      if (!derived_error) {
        check_eq(derived_error.error().code, error_code::type_mismatch);
        check_eq(derived_error.error().message,
                 std::string{"field 'mode': enum value is not listed in "
                             "reflect_enum"});
      }

      final_audit_derived valid_derived;
      valid_derived.value = 3;
      check_eq(reflect::json::stringify(valid_derived),
               std::string{R"({"mode":"listed","value":3})"});
      auto derived_indent =
          reflect::json::try_stringify(valid_derived, bad_options);
      check(!derived_indent.has_value(),
            "try_stringify rejects oversized indentation");
      if (!derived_indent) {
        check_eq(derived_indent.error().code, error_code::out_of_range);
        check_eq(derived_indent.error().message,
                 std::string{"write_options::indent exceeds maximum "
                             "supported value"});
      }

      const auto bad_scalar = static_cast<final_audit_enum>(9);
      bool scalar_threw = false;
      try {
        (void)reflect::json::stringify(bad_scalar, bad_options);
      } catch (const std::invalid_argument& problem) {
        scalar_threw = std::string_view{problem.what()} ==
                       "write_options::indent exceeds maximum supported "
                       "value";
      }
      check(scalar_threw,
            "typed stringify validates options before enum conversion");
      auto scalar_error =
          reflect::json::try_stringify(bad_scalar, bad_options);
      check(!scalar_error.has_value(),
            "typed try_stringify returns option error");
      if (!scalar_error) {
        check_eq(scalar_error.error().code, error_code::out_of_range);
        check_eq(scalar_error.error().message,
                 std::string{"write_options::indent exceeds maximum "
                             "supported value"});
      }
    }};

// __APPEND7__




}  // namespace
