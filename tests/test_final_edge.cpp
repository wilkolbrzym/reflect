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


}  // namespace
