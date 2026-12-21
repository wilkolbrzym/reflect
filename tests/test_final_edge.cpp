#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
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
import reflect.json.clean;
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
import reflect.json.scanner;
import reflect.json.serializer;
import reflect.json.parser;
import reflect.engine.format;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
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
  auto parsed = reflect::json::parser::parse(input, options);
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

[[maybe_unused]] std::string double_text(std::string_view lexeme) {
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

[[maybe_unused]] std::uint64_t fnv1a64(std::string_view text) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const char c : text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  return hash;
}

[[maybe_unused]] std::string hex64(std::uint64_t value) {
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


namespace stage_compat {
template <class T>
std::string stringify_value(const T& input) {
  const reflect::engine::document doc = reflect::engine::to_document(input);
  return reflect::json::stringify(doc);
}
template <class T>
void stringify_to_value(std::string& out, const T& input) {
  const reflect::engine::document doc = reflect::engine::to_document(input);
  reflect::json::stringify_to(out, doc);
}
}  // namespace stage_compat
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
        auto dom = reflect::json::parser::parse(item.input);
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
        auto dom = reflect::json::parser::parse(item.input);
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
      auto reparsed = reflect::json::parser::parse(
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
      check_eq(stage_compat::stringify_value(std::vector<int>{1, 2, 3}),
               std::string{"[1,2,3]"});
      std::string typed_out;
      stage_compat::stringify_to_value(typed_out, std::vector<int>{4, 5});
      check_eq(typed_out, std::string{"[4,5]"});
      check_eq(stage_compat::stringify_value(std::optional<int>{}),
               std::string{"null"});
      check_eq(stage_compat::stringify_value(std::optional<int>{7}),
               std::string{"7"});
      check_eq(stage_compat::stringify_value(std::string_view{"view"}),
               std::string{"\"view\""});
    }};

struct final_meta_t {
  std::string label;
  std::optional<int> rank;
  std::vector<std::string> tags;
};

[[maybe_unused]] auto reflect_fields(const final_meta_t&) {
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

[[maybe_unused]] auto reflect_fields(const final_record_t&) {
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

[[maybe_unused]] auto reflect_fields(const final_float_t&) {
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

[[maybe_unused]] auto reflect_fields(const final_sv_holder&) {
  return std::tuple{
      reflect::engine::field{"name", &final_sv_holder::name},
      reflect::engine::field{"id", &final_sv_holder::id},
  };
}

struct final_sv_nested {
  std::optional<std::vector<final_sv_holder>> items;
};

[[maybe_unused]] auto reflect_fields(const final_sv_nested&) {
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

[[maybe_unused]] void check_record_equal(const final_record_t& left,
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

[[maybe_unused]] std::string error_key(const error& value) {
  return std::to_string(value.offset) + "|" +
         std::to_string(static_cast<unsigned int>(value.code)) + "|" +
         value.message + "|" + std::to_string(value.line) + "|" +
         std::to_string(value.column) + "|" + value.path;
}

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

}  // namespace
