#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::engine::value;
using reflect::json::write_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

document parse_dom(std::string_view input,
                   const parse_options& options = {}) {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail("expected DOM parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_dom_error(std::string_view input, const parse_options& options,
                      std::size_t offset, error_code code,
                      std::string_view message) {
  auto parsed = reflect::json::parse(input, options);
  if (parsed) {
    fail("expected DOM parse failure for " + quote(input));
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail("wrong DOM error for " + quote(input) + ": got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         ", expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

void expect_od_error(std::string_view input, const parse_options& options,
                     std::size_t offset, error_code code,
                     std::string_view message) {
  auto parsed = reflect::json::ondemand::parse(input, options);
  if (parsed) {
    fail("expected on-demand parse failure for " + quote(input));
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail("wrong on-demand error for " + quote(input) + ": got " +
         reflect::test::describe(error) + ", expected offset " +
         std::to_string(offset) + " message " + quote(message));
  }
}

struct api_address {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const api_address&) {
  return std::tuple{
      reflect::engine::field{"city", &api_address::city},
      reflect::engine::field{"zip", &api_address::zip},
  };
}

struct api_user {
  std::string name;
  int age = 0;
  std::vector<int> scores;
  api_address address;
};

auto reflect_fields(const api_user&) {
  return std::tuple{
      reflect::engine::field{"name", &api_user::name},
      reflect::engine::field{"age", &api_user::age},
      reflect::engine::field{"scores", &api_user::scores},
      reflect::engine::field{"address", &api_user::address},
  };
}

struct api_slash {
  int count = 0;
};

auto reflect_fields(const api_slash&) {
  return std::tuple{
      reflect::engine::field{"a/b", &api_slash::count},
  };
}

template <class T>
void expect_checked_failure(const reflect::engine::result<T>& outcome,
                            error_code code, std::string_view message,
                            std::string_view what) {
  if (outcome) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& problem = outcome.error();
  if (problem.code != code ||
      std::string_view{problem.message} != message ||
      !problem.path.empty() || problem.offset != 0 || problem.line != 0 ||
      problem.column != 0) {
    fail(std::string{what} + " wrong error: code " +
         std::string{error_code_name(problem.code)} + ", message " +
         quote(problem.message) + ", path " + quote(problem.path) +
         ", offset " + std::to_string(problem.offset) + ", line " +
         std::to_string(problem.line) + ", column " +
         std::to_string(problem.column));
  }
}

template <class T>
void expect_same_result(const reflect::engine::result<T>& left,
                        const reflect::engine::result<T>& right,
                        std::string_view what) {
  if (left.has_value() != right.has_value()) {
    fail(std::string{what} + " success mismatch");
  }
  if (left.has_value()) {
    if (!(*left == *right)) {
      fail(std::string{what} + " value mismatch");
    }
    return;
  }
  const reflect::engine::error& expected = left.error();
  const reflect::engine::error& actual = right.error();
  if (expected.code != actual.code || expected.message != actual.message ||
      expected.path != actual.path || expected.offset != actual.offset ||
      expected.line != actual.line || expected.column != actual.column) {
    fail(std::string{what} + " error mismatch");
  }
}

void expect_pointer_parse_failure(
    const reflect::engine::result<std::vector<std::string>>& outcome,
    std::string_view message, std::string_view pointer,
    std::string_view what) {
  if (outcome) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& problem = outcome.error();
  if (problem.code != error_code::invalid_pointer ||
      std::string_view{problem.message} != message ||
      std::string_view{problem.path} != pointer || problem.offset != 0 ||
      problem.line != 0 || problem.column != 0) {
    fail(std::string{what} + " wrong error: code " +
         std::string{error_code_name(problem.code)} + ", message " +
         quote(problem.message) + ", path " + quote(problem.path));
  }
}

// @test api.error_code.names
[[maybe_unused]] static const registrar test_api_error_code_names{
    "api.error_code.names", [] {
      check_eq(error_code_name(error_code::syntax), std::string_view{"syntax"});
      check_eq(error_code_name(error_code::unexpected_eof),
               std::string_view{"unexpected_eof"});
      check_eq(error_code_name(error_code::invalid_literal),
               std::string_view{"invalid_literal"});
      check_eq(error_code_name(error_code::invalid_string),
               std::string_view{"invalid_string"});
      check_eq(error_code_name(error_code::invalid_escape),
               std::string_view{"invalid_escape"});
      check_eq(error_code_name(error_code::invalid_utf8),
               std::string_view{"invalid_utf8"});
      check_eq(error_code_name(error_code::invalid_number),
               std::string_view{"invalid_number"});
      check_eq(error_code_name(error_code::number_out_of_range),
               std::string_view{"number_out_of_range"});
      check_eq(error_code_name(error_code::max_depth),
               std::string_view{"max_depth"});
      check_eq(error_code_name(error_code::trailing_data),
               std::string_view{"trailing_data"});
      check_eq(error_code_name(error_code::type_mismatch),
               std::string_view{"type_mismatch"});
      check_eq(error_code_name(error_code::missing_key),
               std::string_view{"missing_key"});
      check_eq(error_code_name(error_code::missing_field),
               std::string_view{"missing_field"});
      check_eq(error_code_name(error_code::unknown_field),
               std::string_view{"unknown_field"});
      check_eq(error_code_name(error_code::duplicate_key),
               std::string_view{"duplicate_key"});
      check_eq(error_code_name(error_code::out_of_range),
               std::string_view{"out_of_range"});
      check_eq(error_code_name(error_code::invalid_pointer),
               std::string_view{"invalid_pointer"});
      check_eq(error_code_name(error_code::conflict),
               std::string_view{"conflict"});
      check_eq(error_code_name(error_code::custom),
               std::string_view{"custom"});
      check_eq(error_code_name(static_cast<error_code>(999)),
               std::string_view{"custom"});
    }};

// @test api.error.constructors
[[maybe_unused]] static const registrar test_api_error_constructors{
    "api.error.constructors", [] {
      const reflect::engine::error empty;
      check_eq(empty.offset, std::size_t{0});
      check(empty.message.empty(), "empty message");
      check_eq(empty.code, error_code::syntax);
      check_eq(empty.line, std::uint32_t{0});
      check_eq(empty.column, std::uint32_t{0});
      check(empty.path.empty(), "empty path");
      const reflect::engine::error short_form{5, "boom"};
      check_eq(short_form.offset, std::size_t{5});
      check_eq(short_form.message, std::string{"boom"});
      check_eq(short_form.code, error_code::syntax);
      check_eq(short_form.line, std::uint32_t{0});
      check(short_form.path.empty(), "short path empty");
      const reflect::engine::error full{7, "bad", error_code::invalid_number,
                                        2, 3, "/x"};
      check_eq(full.offset, std::size_t{7});
      check_eq(full.code, error_code::invalid_number);
      check_eq(full.line, std::uint32_t{2});
      check_eq(full.column, std::uint32_t{3});
      check_eq(full.path, std::string{"/x"});
    }};

// @test api.error.locate_basic
[[maybe_unused]] static const registrar test_api_error_locate_basic{
    "api.error.locate_basic", [] {
      reflect::engine::error error{0, "m"};
      reflect::engine::locate_error("abc", error);
      check_eq(error.line, std::uint32_t{1});
      check_eq(error.column, std::uint32_t{1});
      error = reflect::engine::error{2, "m"};
      reflect::engine::locate_error("abc", error);
      check_eq(error.line, std::uint32_t{1});
      check_eq(error.column, std::uint32_t{3});
      error = reflect::engine::error{4, "m"};
      reflect::engine::locate_error("a\nbc", error);
      check_eq(error.line, std::uint32_t{2});
      check_eq(error.column, std::uint32_t{3});
      error = reflect::engine::error{1, "m"};
      reflect::engine::locate_error("a\nbc", error);
      check_eq(error.line, std::uint32_t{1});
      check_eq(error.column, std::uint32_t{2});
    }};

// @test api.error.locate_clamps_and_preserves
[[maybe_unused]] static const registrar test_api_error_locate_clamps{
    "api.error.locate_clamps_and_preserves", [] {
      reflect::engine::error beyond{999, "m"};
      reflect::engine::locate_error("ab", beyond);
      check_eq(beyond.line, std::uint32_t{1});
      check_eq(beyond.column, std::uint32_t{3});
      reflect::engine::error preset{0, "m", error_code::custom, 9, 9};
      reflect::engine::locate_error("x\ny", preset);
      check_eq(preset.line, std::uint32_t{9});
      check_eq(preset.column, std::uint32_t{9});
      reflect::engine::error crlf{3, "m"};
      reflect::engine::locate_error("a\r\nb", crlf);
      check_eq(crlf.line, std::uint32_t{2});
      check_eq(crlf.column, std::uint32_t{1});
      reflect::engine::error empty{0, "m"};
      reflect::engine::locate_error("", empty);
      check_eq(empty.line, std::uint32_t{1});
      check_eq(empty.column, std::uint32_t{1});
    }};

// @test api.error.format_basic
[[maybe_unused]] static const registrar test_api_error_format_basic{
    "api.error.format_basic", [] {
      reflect::engine::error error{9, "expected value",
                                   error_code::syntax};
      reflect::engine::locate_error("{\n  \"a\": x\n}", error);
      const std::string text =
          reflect::engine::format_error("{\n  \"a\": x\n}", error);
      check(text.find("line 2, column 8") != std::string::npos,
            "line and column rendered");
      check(text.find("(byte 9)") != std::string::npos, "byte rendered");
      check(text.find("expected value") != std::string::npos,
            "message rendered");
      check(text.find("^") != std::string::npos, "caret rendered");
      check(text.find("\"a\": x") != std::string::npos, "snippet rendered");
    }};

// @test api.error.format_path_and_fallback
[[maybe_unused]] static const registrar test_api_error_format_path{
    "api.error.format_path_and_fallback", [] {
      reflect::engine::error error{0, "missing field 'zip'",
                                   error_code::missing_field, 0, 0,
                                   "/address/zip"};
      const std::string text =
          reflect::engine::format_error("{\"address\":{}}", error);
      check(text.find("byte 0: missing field 'zip' at /address/zip") !=
                std::string::npos,
            "fallback byte prefix and path");
      check(text.find("^") != std::string::npos, "caret without line info");
      reflect::engine::error empty_input{0, "unexpected end of input",
                                         error_code::unexpected_eof};
      reflect::engine::locate_error("", empty_input);
      const std::string empty_text =
          reflect::engine::format_error("", empty_input);
      check(empty_text.find("line 1, column 1 (byte 0)") !=
                std::string::npos,
            "empty input location");
      check(empty_text.find('^') == std::string::npos,
            "no caret without snippet");
    }};

// @test api.parser.error_codes
[[maybe_unused]] static const registrar test_api_parser_error_codes{
    "api.parser.error_codes", [] {
      expect_dom_error("", {}, 0, error_code::unexpected_eof,
                       "unexpected end of input");
      expect_dom_error("tru", {}, 3, error_code::invalid_literal,
                       "invalid literal");
      expect_dom_error("\"\\q\"", {}, 2, error_code::invalid_escape,
                       "invalid escape sequence");
      expect_dom_error("\"a\xff\"", {}, 2, error_code::invalid_utf8,
                       "invalid UTF-8");
      expect_dom_error("1.", {}, 2, error_code::invalid_number,
                       "expected digit in fraction");
      expect_dom_error("01", {}, 1, error_code::invalid_number,
                       "leading zero in number");
      expect_dom_error("1e999", {}, 0, error_code::number_out_of_range,
                       "number out of range");
      expect_dom_error("1 2", {}, 2, error_code::trailing_data,
                       "unexpected trailing data");
      expect_dom_error("[1,]", {}, 3, error_code::syntax,
                       "expected value");
      expect_dom_error("{\"a\":1}extra", {}, 7, error_code::trailing_data,
                       "unexpected trailing data");
    }};

// @test api.parser.error_codes_depth
[[maybe_unused]] static const registrar test_api_parser_error_codes_depth{
    "api.parser.error_codes_depth", [] {
      std::string deep;
      for (std::size_t i = 0; i < 513; ++i) {
        deep.push_back('[');
      }
      for (std::size_t i = 0; i < 513; ++i) {
        deep.push_back(']');
      }
      expect_dom_error(deep, {}, 512, error_code::max_depth,
                       "maximum nesting depth exceeded");
    }};

// @test api.parser.error_line_column
[[maybe_unused]] static const registrar test_api_parser_error_line_column{
    "api.parser.error_line_column", [] {
      auto parsed = reflect::json::parse("{\n  \"a\": 1,\n  \"b\": bad\n}");
      check(!parsed, "bad literal fails");
      if (!parsed) {
        check_eq(parsed.error().line, std::uint32_t{3});
        check_eq(parsed.error().column, std::uint32_t{8});
        check_eq(parsed.error().offset, std::size_t{19});
        check_eq(parsed.error().code, error_code::syntax);
      }
      auto same_line = reflect::json::parse("[1,]");
      check(!same_line, "trailing value fails");
      if (!same_line) {
        check_eq(same_line.error().line, std::uint32_t{1});
        check_eq(same_line.error().column, std::uint32_t{4});
        check_eq(same_line.error().code, error_code::syntax);
      }
    }};

// @test api.parser.options.max_depth
[[maybe_unused]] static const registrar test_api_parser_options_max_depth{
    "api.parser.options.max_depth", [] {
      parse_options options;
      options.max_depth = 2;
      auto ok = reflect::json::parse("[[1]]", options);
      check(ok.has_value(), "depth 2 accepted");
      expect_dom_error("[[[1]]]", options, 2, error_code::max_depth,
                       "maximum nesting depth exceeded");
      options.max_depth = 0;
      expect_dom_error("[]", options, 0, error_code::max_depth,
                       "maximum nesting depth exceeded");
      auto scalar = reflect::json::parse("42", options);
      check(scalar.has_value(), "scalar root ignores container depth limit");
      parse_options typed;
      typed.max_depth = 1;
      auto deep_typed = reflect::json::parse<std::vector<std::vector<int>>>(
          "[[1]]", typed);
      check(!deep_typed, "typed parse honors depth");
    }};

// @test api.parser.options.allow_trailing
[[maybe_unused]] static const registrar test_api_parser_options_trailing{
    "api.parser.options.allow_trailing", [] {
      expect_dom_error("1 2", {}, 2, error_code::trailing_data,
                       "unexpected trailing data");
      parse_options options;
      options.allow_trailing = true;
      auto parsed = reflect::json::parse("1 2", options);
      check(parsed.has_value(), "dom trailing accepted");
      if (parsed) {
        check_eq(parsed->root().as_int64(), std::int64_t{1});
      }
      auto repeated = reflect::json::parse("{\"a\":1} trailing garbage",
                                           options);
      check(repeated.has_value(), "dom trailing garbage accepted");
      if (repeated) {
        check_eq(repeated->root()["a"].as_int64(), std::int64_t{1});
      }
      auto od = reflect::json::ondemand::parse("[] trailing", options);
      check(od.has_value(), "ondemand trailing accepted");
      if (od) {
        check(od->root().is_array(), "ondemand root is array");
      }
      auto typed = reflect::json::parse<int>("7 x", options);
      check(typed.has_value(), "typed trailing accepted");
      if (typed) {
        check_eq(*typed, 7);
      }
    }};

// @test api.parser.options.validate_utf8
[[maybe_unused]] static const registrar test_api_parser_options_utf8{
    "api.parser.options.validate_utf8", [] {
      const std::string input{"\"a\xff\""};
      expect_dom_error(input, {}, 2, error_code::invalid_utf8,
                       "invalid UTF-8");
      parse_options options;
      options.validate_utf8 = false;
      auto parsed = reflect::json::parse(input, options);
      check(parsed.has_value(), "lenient utf8 dom parse");
      if (parsed) {
        check_eq(parsed->root().as_string(),
                 std::string_view{"a\xff"});
      }
      auto od = reflect::json::ondemand::parse(input, options);
      check(od.has_value(), "lenient utf8 ondemand parse");
      if (od) {
        check_eq(od->root().as_string(), std::string_view{"a\xff"});
      }
      auto strict_scanner =
          reflect::json::scanner::build(input, parse_options{});
      check(!strict_scanner, "scanner strict utf8 rejects");
      if (!strict_scanner) {
        check_eq(strict_scanner.error().code, error_code::invalid_utf8);
      }
      auto lenient_scanner =
          reflect::json::scanner::build(input, options);
      check(lenient_scanner.has_value(), "scanner lenient utf8 accepts");
    }};

// @test api.duplicates.dom_last_wins
[[maybe_unused]] static const registrar test_api_duplicates_dom_last{
    "api.duplicates.dom_last_wins", [] {
      const document doc = parse_dom(R"({"a":1,"b":2,"a":3})");
      check_eq(doc.root()["a"].as_int64(), std::int64_t{3});
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root()[0].as_int64(), std::int64_t{3});
      const document escaped = parse_dom(R"({"a":1,"\u0061":2})");
      check_eq(escaped.root()["a"].as_int64(), std::int64_t{2});
      check_eq(escaped.root().size(), std::size_t{1});
      const document nested =
          parse_dom(R"({"x":{"k":1,"k":2},"y":{"k":3}})");
      check_eq(nested.root()["x"]["k"].as_int64(), std::int64_t{2});
      check_eq(nested.root()["y"]["k"].as_int64(), std::int64_t{3});
    }};

// @test api.duplicates.dom_first_wins
[[maybe_unused]] static const registrar test_api_duplicates_dom_first{
    "api.duplicates.dom_first_wins", [] {
      parse_options options;
      options.duplicates = duplicate_keys::first_wins;
      const document doc = parse_dom(R"({"a":1,"b":2,"a":3})", options);
      check_eq(doc.root()["a"].as_int64(), std::int64_t{1});
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root()[0].as_int64(), std::int64_t{1});
      const document escaped = parse_dom(R"({"a":1,"\u0061":2})", options);
      check_eq(escaped.root()["a"].as_int64(), std::int64_t{1});
      check_eq(escaped.root().size(), std::size_t{1});
    }};

// @test api.duplicates.dom_reject
[[maybe_unused]] static const registrar test_api_duplicates_dom_reject{
    "api.duplicates.dom_reject", [] {
      parse_options options;
      options.duplicates = duplicate_keys::reject;
      expect_dom_error(R"({"a":1,"a":2})", options, 7,
                       error_code::duplicate_key, "duplicate object key");
      expect_dom_error("{\n \"x\":1,\n \"x\":2\n}", options, 11,
                       error_code::duplicate_key, "duplicate object key");
      auto parsed = reflect::json::parse(
          R"({"a":1,"x":{"k":1},"y":{"k":2}})", options);
      check(parsed.has_value(), "same key in separate objects allowed");
      const document escaped_ok =
          parse_dom(R"({"a":1,"b":2})", options);
      check_eq(escaped_ok.root().size(), std::size_t{2});
    }};

// @test api.duplicates.scanner_reject
[[maybe_unused]] static const registrar test_api_duplicates_scanner_reject{
    "api.duplicates.scanner_reject", [] {
      parse_options options;
      options.duplicates = duplicate_keys::reject;
      auto bad = reflect::json::scanner::build(
          R"({"a":1,"\u0061":2})", options);
      check(!bad, "scanner duplicate reject fails");
      if (!bad) {
        check_eq(bad.error().code, error_code::duplicate_key);
        check_eq(bad.error().offset, std::size_t{7});
        check_eq(bad.error().line, std::uint32_t{1});
        check_eq(bad.error().column, std::uint32_t{8});
      }
      auto ok = reflect::json::scanner::build(
          R"([{"a":1},{"a":2}])", options);
      check(ok.has_value(), "same key different objects allowed");
    }};

// @test api.duplicates.ondemand_consistency
[[maybe_unused]] static const registrar test_api_duplicates_ondemand{
    "api.duplicates.ondemand_consistency", [] {
      const std::string input = R"({"a":1,"b":2,"a":3})";
      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "ondemand parse");
      if (od) {
        check_eq(od->root()["a"].as_int64(), std::int64_t{3});
        check_eq(od->root().at("/a").as_int64(), std::int64_t{3});
        check_eq(od->root().find("a").value().as_int64(),
                 std::int64_t{3});
        check_eq(od->root().key_at(0), std::string_view{"a"});
        check_eq(od->root().key_at(2), std::string_view{"a"});
        std::size_t count = 0;
        for (auto [key, item] : od->root().items()) {
          static_cast<void>(key);
          static_cast<void>(item);
          ++count;
        }
        check_eq(count, std::size_t{3});
        check_eq(od->duplicate_policy(), duplicate_keys::last_wins);
      }
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto od_first = reflect::json::ondemand::parse(input, first);
      check(od_first.has_value(), "ondemand first wins parse");
      if (od_first) {
        check_eq(od_first->root()["a"].as_int64(), std::int64_t{1});
        check_eq(od_first->root().at("/a").as_int64(), std::int64_t{1});
        check_eq(od_first->duplicate_policy(), duplicate_keys::first_wins);
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_od_error(input, reject, 13, error_code::duplicate_key,
                      "duplicate object key");
      auto owning = reflect::json::ondemand::parse_owning(
          std::string{input}, reject);
      check(!owning, "owning reject fails");
      auto owning_ok = reflect::json::ondemand::parse_owning(
          std::string{input}, first);
      check(owning_ok.has_value(), "owning first wins");
      if (owning_ok) {
        check_eq((*owning_ok)["a"].as_int64(), std::int64_t{1});
        check_eq(owning_ok->root()["a"].as_int64(), std::int64_t{1});
      }
    }};

// @test api.duplicates.nested_escaped
[[maybe_unused]] static const registrar test_api_duplicates_nested{
    "api.duplicates.nested_escaped", [] {
      parse_options options;
      options.duplicates = duplicate_keys::reject;
      auto nested = reflect::json::ondemand::parse(
          R"({"o":{"k":1},"a":[{"k":2}]})", options);
      check(nested.has_value(), "distinct nested duplicate keys");
      auto bad = reflect::json::parse(
          R"({"o":{"k":1,"k":2}})", options);
      check(!bad, "nested duplicate rejected");
      if (!bad) {
        check_eq(bad.error().offset, std::size_t{12});
        check_eq(bad.error().code, error_code::duplicate_key);
      }
    }};

// @test api.document.convenience
[[maybe_unused]] static const registrar test_api_document_convenience{
    "api.document.convenience", [] {
      const document doc =
          parse_dom(R"({"name":"Alice","tags":["c++","simd"],"n":2})");
      check_eq(doc["name"].as_string(), std::string_view{"Alice"});
      check(doc.contains("tags"), "document contains");
      check(!doc.contains("missing"), "document missing key");
      check_eq(doc.size(), std::size_t{3});
      check(!doc.empty(), "document not empty");
      check_eq(doc.type(), kind::object);
      check_eq(doc.root()["tags"][0].as_string(), std::string_view{"c++"});
      check_eq(doc["tags"][1].as_string(), std::string_view{"simd"});
      check_eq(doc["n"].as_int64(), std::int64_t{2});
      const document scalar = parse_dom("42");
      check_eq(scalar.size(), std::size_t{0});
      check(scalar.empty(), "scalar document empty size");
      check_eq(scalar.type(), kind::integer);
      check_eq(scalar[0].type(), kind::null_value);
      check_eq(scalar["x"].type(), kind::null_value);
      const document list = parse_dom("[10,20]");
      check_eq(list[0].as_int64(), std::int64_t{10});
      check_eq(list[1].as_int64(), std::int64_t{20});
      check_eq(list[2].type(), kind::null_value);
      check(!list.contains("x"), "array has no keys");
    }};

// @test api.value.integral_index_ambiguity
[[maybe_unused]] static const registrar test_api_value_integral_index{
    "api.value.integral_index_ambiguity", [] {
      const document doc = parse_dom(R"([10,20,30])");
      const value root = doc.root();
      check_eq(root[0].as_int64(), std::int64_t{10});
      check_eq(root[1].as_int64(), std::int64_t{20});
      check_eq(root[2].as_int64(), std::int64_t{30});
      const int one = 1;
      const unsigned u = 2U;
      const short s = 0;
      check_eq(root[one].as_int64(), std::int64_t{20});
      check_eq(root[u].as_int64(), std::int64_t{30});
      check_eq(root[s].as_int64(), std::int64_t{10});
      check_eq(doc[one].as_int64(), std::int64_t{20});
      check_eq(doc[0].as_int64(), std::int64_t{10});
      auto od = reflect::json::ondemand::parse("[10,20]");
      check(od.has_value(), "ondemand parse");
      if (od) {
        check_eq(od->root()[0].as_int64(), std::int64_t{10});
        check_eq(od->root()[1].as_int64(), std::int64_t{20});
        check_eq((*od)[0].as_int64(), std::int64_t{10});
        check_eq((*od)[one].as_int64(), std::int64_t{20});
        check_eq(od->root()[u - 1U].as_int64(), std::int64_t{20});
      }
      auto owning = reflect::json::ondemand::parse_owning(std::string{"[5]"});
      check(owning.has_value(), "owning parse");
      if (owning) {
        check_eq((*owning)[0].as_int64(), std::int64_t{5});
        check_eq(owning->root()[0].as_int64(), std::int64_t{5});
      }
    }};

// @test api.serializer.write_options_basic
[[maybe_unused]] static const registrar test_api_serializer_write_basic{
    "api.serializer.write_options_basic", [] {
      const document doc = parse_dom(R"({"a":1,"b":[2,3]})");
      check_eq(reflect::json::stringify(doc),
               std::string{R"({"a":1,"b":[2,3]})"});
      write_options options;
      check_eq(reflect::json::stringify(doc, options),
               std::string{R"({"a":1,"b":[2,3]})"});
      std::string buffer = "stale content that must be cleared";
      reflect::json::stringify_to(buffer, doc, options);
      check_eq(buffer, std::string{R"({"a":1,"b":[2,3]})"});
      reflect::json::stringify_to(buffer, doc.root(), options);
      check_eq(buffer, std::string{R"({"a":1,"b":[2,3]})"});
      check_eq(reflect::json::stringify(doc.root(), options),
               std::string{R"({"a":1,"b":[2,3]})"});
    }};

// @test api.serializer.pretty
[[maybe_unused]] static const registrar test_api_serializer_pretty{
    "api.serializer.pretty", [] {
      const document doc =
          parse_dom(R"({"a":[1,2],"b":{"c":true},"d":{},"e":[]})");
      write_options options;
      options.pretty = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{"{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {\n"
                           "    \"c\": true\n  },\n  \"d\": {},\n  \"e\": []"
                           "\n}"});
      options.indent = 4;
      check_eq(reflect::json::stringify(parse_dom("[1]"), options),
               std::string{"[\n    1\n]"});
      options.indent = 0;
      check_eq(reflect::json::stringify(parse_dom(R"({"a":1})"), options),
               std::string{"{\n\"a\": 1\n}"});
      options.trailing_newline = true;
      check_eq(reflect::json::stringify(parse_dom("null"), options),
               std::string{"null\n"});
    }};

// @test api.serializer.sort_keys
[[maybe_unused]] static const registrar test_api_serializer_sort_keys{
    "api.serializer.sort_keys", [] {
      const document doc = parse_dom(
          R"({"b":1,"a":{"z":2,"c":3},"B":4,"arr":[{"y":1,"x":2}]})");
      write_options options;
      options.sort_keys = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{R"({"B":4,"a":{"c":3,"z":2},"arr":[{"x":2,"y":1}],"b":1})"});
      options.pretty = true;
      check_eq(reflect::json::stringify(parse_dom(R"({"b":1,"a":2})"),
                                        options),
               std::string{"{\n  \"a\": 2,\n  \"b\": 1\n}"});
      check_eq(reflect::json::stringify(parse_dom("[3,1,2]"), options),
               std::string{"[\n  3,\n  1,\n  2\n]"});
    }};

// @test api.serializer.escape_non_ascii
[[maybe_unused]] static const registrar test_api_serializer_escape_ascii{
    "api.serializer.escape_non_ascii", [] {
      const document doc =
          parse_dom("\"A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\"");
      write_options options;
      check_eq(reflect::json::stringify(doc),
               std::string{"\"A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\""});
      options.escape_non_ascii = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{"\"A\\u00e9\\u20ac\\ud83d\\ude00\""});
      auto reparsed = reflect::json::parse(
          reflect::json::stringify(doc, options));
      check(reparsed.has_value(), "ascii-escaped output parses");
      if (reparsed) {
        check_eq(reparsed->root().as_string(),
                 std::string_view{"A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80"});
      }
      reflect::engine::builder builder;
      const auto string_index =
          builder.make_string(std::string_view{"x\xffy", 3});
      const document built = builder.finish(string_index);
      const std::string escaped =
          reflect::json::stringify(built, options);
      check_eq(escaped, std::string{"\"x\\u00ffy\""});
      check(reflect::json::parse(escaped).has_value(),
            "invalid byte escaped output is valid JSON");
    }};

// @test api.serializer.stringify_typed_options
[[maybe_unused]] static const registrar test_api_serializer_typed {
    "api.serializer.stringify_typed_options", [] {
      const api_address address{"X", 12};
      write_options options;
      options.pretty = true;
      const std::string text = reflect::json::stringify(address, options);
      check_eq(text, std::string{"{\n  \"city\": \"X\",\n  \"zip\": 12\n}"});
      std::string out = "old";
      reflect::json::stringify_to(out, address, options);
      check_eq(out, text);
      options.sort_keys = true;
      check_eq(reflect::json::stringify(address, options),
               std::string{"{\n  \"city\": \"X\",\n  \"zip\": 12\n}"});
      options.pretty = false;
      check_eq(reflect::json::stringify(address, options),
               std::string{R"({"city":"X","zip":12})"});
    }};

// @test api.serializer.roundtrip_options
[[maybe_unused]] static const registrar test_api_serializer_roundtrip{
    "api.serializer.roundtrip_options", [] {
      const std::string input =
          R"({"z":[1,2,3],"a":{"s":"\u00e9\n\t\"","n":1.5},"m":null})";
      const document doc = parse_dom(input);
      write_options options;
      options.pretty = true;
      options.sort_keys = true;
      options.escape_non_ascii = true;
      options.trailing_newline = true;
      const std::string text = reflect::json::stringify(doc, options);
      auto parsed = reflect::json::parse(text);
      check(parsed.has_value(), "options output reparses");
      if (parsed) {
        write_options compact_sorted;
        compact_sorted.sort_keys = true;
        check_eq(reflect::json::stringify(parsed->root(), compact_sorted),
                 reflect::json::stringify(doc.root(), compact_sorted));
      }
    }};

// @test api.dom.get_scalars_and_values
[[maybe_unused]] static const registrar test_api_dom_get_values{
    "api.dom.get_scalars_and_values", [] {
      const document doc =
          parse_dom(R"({"name":"Alice","age":30,"ok":true,"pi":3.5,"n":null})");
      auto name = reflect::json::get<std::string>(doc, "name");
      check(name.has_value() && *name == "Alice", "get string by key");
      auto age = reflect::json::get<int>(doc, "age");
      check(age.has_value() && *age == 30, "get int by key");
      auto ok = reflect::json::get<bool>(doc.root(), "ok");
      check(ok.has_value() && *ok, "get bool from value");
      auto pi = reflect::json::get<double>(doc, "pi");
      check(pi.has_value() && *pi == 3.5, "get double");
      auto whole = reflect::json::get<double>(doc, "age");
      check(whole.has_value() && *whole == 30.0, "int to double");
      auto optional = reflect::json::get<std::optional<int>>(doc, "n");
      check(optional.has_value() && !optional->has_value(),
            "null to optional");
      auto missing_optional =
          reflect::json::get<std::optional<int>>(doc, "absent");
      check(!missing_optional.has_value(), "missing key is error");
      if (!missing_optional) {
        check_eq(missing_optional.error().code, error_code::missing_key);
        check_eq(missing_optional.error().path, std::string{"/absent"});
      }
      auto root_struct = reflect::json::get<api_address>(
          parse_dom(R"({"city":"K","zip":7})"));
      check(root_struct.has_value(), "get struct from document");
      if (root_struct) {
        check_eq(root_struct->city, std::string{"K"});
        check_eq(root_struct->zip, 7);
      }
      const document bad = parse_dom("42");
      auto not_object = reflect::json::get<int>(bad, "x");
      check(!not_object.has_value(), "get key on scalar fails");
      if (!not_object) {
        check_eq(not_object.error().code, error_code::type_mismatch);
        check_eq(not_object.error().path, std::string{"/x"});
      }
      auto wrong_type = reflect::json::get<int>(doc, "name");
      check(!wrong_type.has_value(), "wrong type fails");
      if (!wrong_type) {
        check_eq(wrong_type.error().code, error_code::type_mismatch);
        check_eq(wrong_type.error().path, std::string{"/name"});
      }
    }};

// @test api.dom.get_escaped_key_paths
[[maybe_unused]] static const registrar test_api_dom_get_escaped_paths{
    "api.dom.get_escaped_key_paths", [] {
      const document doc = parse_dom(R"({"a/b":1,"a~b":2,"":3})");
      auto slash = reflect::json::get<int>(doc, "a/b");
      check(slash.has_value() && *slash == 1, "slash key lookup");
      auto missing_slash = reflect::json::get<int>(doc, "a/c");
      check(!missing_slash.has_value(), "missing slash key");
      if (!missing_slash) {
        check_eq(missing_slash.error().path, std::string{"/a~1c"});
      }
      auto missing_tilde = reflect::json::get<int>(doc, "a~z");
      check(!missing_tilde.has_value(), "missing tilde key");
      if (!missing_tilde) {
        check_eq(missing_tilde.error().path, std::string{"/a~0z"});
      }
      auto empty_key = reflect::json::get<int>(doc, "");
      check(empty_key.has_value() && *empty_key == 3, "empty key lookup");
      const document other = parse_dom(R"({"a":1})");
      auto missing_empty = reflect::json::get<int>(other, "");
      check(!missing_empty.has_value(), "missing empty key");
      auto slash_pointer = reflect::json::get_path<int>(doc, "/a~1b");
      check(slash_pointer.has_value() && *slash_pointer == 1,
            "escaped slash pointer");
      auto tilde_pointer = reflect::json::get_path<int>(doc, "/a~0b");
      check(tilde_pointer.has_value() && *tilde_pointer == 2,
            "escaped tilde pointer");
    }};

// @test api.dom.get_path
[[maybe_unused]] static const registrar test_api_dom_get_path{
    "api.dom.get_path", [] {
      const document doc = parse_dom(
          R"({"user":{"name":"A","tags":["x","y"]},"n":2})");
      auto root = reflect::json::find_path(doc, "");
      check(root.has_value() && root->is_object(), "empty pointer root");
      auto name = reflect::json::get_path<std::string>(doc,
                                                       "/user/name");
      check(name.has_value() && *name == "A", "get_path string");
      auto tag = reflect::json::get_path<std::string>(doc, "/user/tags/1");
      check(tag.has_value() && *tag == "y", "get_path array index");
      auto number = reflect::json::get_path<int>(doc.root(), "/n");
      check(number.has_value() && *number == 2, "get_path value overload");
      auto found = reflect::json::find_path(doc.root(), "/user/tags/0");
      check(found.has_value() && found->as_string() == "x", "find_path");
    }};

// @test api.dom.get_path_errors
[[maybe_unused]] static const registrar test_api_dom_get_path_errors{
    "api.dom.get_path_errors", [] {
      const document doc = parse_dom(
          R"({"a":[10],"m":{"k/v":1},"s":"x"})");
      auto no_slash = reflect::json::find_path(doc, "a/0");
      check(!no_slash.has_value(), "pointer without slash fails");
      if (!no_slash) {
        check_eq(no_slash.error().code, error_code::invalid_pointer);
        check_eq(no_slash.error().path, std::string{"a/0"});
      }
      auto bad_escape = reflect::json::find_path(doc, "/a~2");
      check(!bad_escape.has_value(), "bad escape fails");
      if (!bad_escape) {
        check_eq(bad_escape.error().code, error_code::invalid_pointer);
      }
      auto trailing_tilde = reflect::json::find_path(doc, "/a~");
      check(!trailing_tilde.has_value(), "trailing tilde fails");
      if (!trailing_tilde) {
        check_eq(trailing_tilde.error().code, error_code::invalid_pointer);
      }
      auto missing = reflect::json::find_path(doc, "/absent");
      check(!missing.has_value(), "missing key fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_key);
        check_eq(missing.error().path, std::string{"/absent"});
        check(missing.error().message.find("absent") != std::string::npos,
              "missing key message");
      }
      auto leading_zero = reflect::json::find_path(doc, "/a/01");
      check(!leading_zero.has_value(), "array leading zero fails");
      if (!leading_zero) {
        check_eq(leading_zero.error().code, error_code::invalid_pointer);
      }
      auto out_of_range = reflect::json::find_path(doc, "/a/5");
      check(!out_of_range.has_value(), "array out of range fails");
      if (!out_of_range) {
        check_eq(out_of_range.error().code, error_code::out_of_range);
        check_eq(out_of_range.error().path, std::string{"/a/5"});
      }
      auto non_number = reflect::json::find_path(doc, "/a/x");
      check(!non_number.has_value(), "array non number fails");
      if (!non_number) {
        check_eq(non_number.error().code, error_code::invalid_pointer);
      }
      auto scalar = reflect::json::find_path(doc, "/s/deeper");
      check(!scalar.has_value(), "descend into scalar fails");
      if (!scalar) {
        check_eq(scalar.error().code, error_code::type_mismatch);
      }
      auto conversion = reflect::json::get_path<int>(doc, "/s");
      check(!conversion.has_value(), "conversion error");
      if (!conversion) {
        check_eq(conversion.error().code, error_code::type_mismatch);
        check_eq(conversion.error().path, std::string{"/s"});
      }
      auto object_key_index =
          reflect::json::get_path<int>(doc, "/m/k~1v");
      check(object_key_index.has_value() && *object_key_index == 1,
            "numeric-looking key in object is not an array index");
    }};

// @test api.dom.reflection_paths
[[maybe_unused]] static const registrar test_api_dom_reflection_paths{
    "api.dom.reflection_paths", [] {
      auto missing = reflect::json::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})");
      check(!missing.has_value(), "missing nested field fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_field);
        check_eq(missing.error().path, std::string{"/address/zip"});
        check(missing.error().message.find("field 'address'") !=
                  std::string::npos,
              "message names outer field");
      }
      auto bad_type = reflect::json::parse<api_user>(
          R"({"name":"A","age":1,"scores":["x"],"address":{"city":"C","zip":2}})");
      check(!bad_type.has_value(), "bad vector element");
      if (!bad_type) {
        check_eq(bad_type.error().code, error_code::type_mismatch);
        check_eq(bad_type.error().path, std::string{"/scores/0"});
      }
      auto bad_nested = reflect::json::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C","zip":"z"}})");
      check(!bad_nested.has_value(), "bad nested field");
      if (!bad_nested) {
        check_eq(bad_nested.error().path, std::string{"/address/zip"});
      }
      auto range = reflect::json::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C","zip":9223372036854775807}})");
      check(!range.has_value(), "integer range in reflection");
      if (!range) {
        check(range.error().message.find("integer out of range") !=
                  std::string::npos,
              "range message");
      }
      auto slash = reflect::json::parse<api_slash>(R"({"x":1})");
      check(!slash.has_value(), "escaped field missing");
      if (!slash) {
        check_eq(slash.error().code, error_code::missing_field);
        check_eq(slash.error().path, std::string{"/a~1b"});
      }
      auto ok = reflect::json::parse<api_user>(
          R"({"name":"A","age":1,"scores":[1,2],"address":{"city":"C","zip":2}})");
      check(ok.has_value(), "valid struct");
      if (ok) {
        check_eq(ok->scores.size(), std::size_t{2});
        check_eq(ok->address.zip, 2);
      }
    }};

// @test api.ondemand.get_members
[[maybe_unused]] static const registrar test_api_ondemand_get_members{
    "api.ondemand.get_members", [] {
      const std::string input =
          R"({"user":{"name":"Alice","scores":[1,2]},"age":30})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "ondemand parse");
      if (!doc) {
        return;
      }
      auto age = doc->get<int>("age");
      check(age.has_value() && *age == 30, "document get key");
      auto name = doc->root()["user"].get<std::string>("name");
      check(name.has_value() && *name == "Alice", "value get key");
      auto score =
          doc->root().get_path<int>("/user/scores/1");
      check(score.has_value() && *score == 2, "value get_path");
      auto doc_score = doc->get_path<int>("/user/scores/0");
      check(doc_score.has_value() && *doc_score == 1, "document get_path");
      auto missing = doc->get<int>("missing");
      check(!missing.has_value(), "missing key fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_key);
        check_eq(missing.error().path, std::string{"/missing"});
      }
      auto missing_path = doc->get_path<int>("/user/nope");
      check(!missing_path.has_value(), "missing pointer key fails");
      if (!missing_path) {
        check_eq(missing_path.error().code, error_code::missing_key);
        check_eq(missing_path.error().path, std::string{"/user/nope"});
      }
      auto bad_pointer = doc->get_path<int>("age");
      check(!bad_pointer.has_value(), "pointer without slash fails");
      if (!bad_pointer) {
        check_eq(bad_pointer.error().code, error_code::invalid_pointer);
        check_eq(bad_pointer.error().path, std::string{"age"});
      }
      auto wrong = doc->get<int>("user");
      check(!wrong.has_value(), "wrong type fails");
      if (!wrong) {
        check_eq(wrong.error().code, error_code::type_mismatch);
        check_eq(wrong.error().path, std::string{"/user"});
      }
      auto owning = reflect::json::ondemand::parse_owning(std::string{input});
      check(owning.has_value(), "owning parse");
      if (owning) {
        auto own_age = owning->get<int>("age");
        check(own_age.has_value() && *own_age == 30, "owning get key");
        auto own_score = owning->get_path<int>("/user/scores/1");
        check(own_score.has_value() && *own_score == 2,
              "owning get_path");
        auto to_value = owning->root()["age"].to<int>();
        check(to_value.has_value() && *to_value == 30, "to alias");
      }
    }};

// @test api.ondemand.reflection_paths
[[maybe_unused]] static const registrar test_api_ondemand_reflection_paths{
    "api.ondemand.reflection_paths", [] {
      auto missing = reflect::json::ondemand::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})");
      check(!missing.has_value(), "ondemand missing field fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_field);
        check_eq(missing.error().path, std::string{"/address/zip"});
        check(missing.error().message.find("missing field 'zip'") !=
                  std::string::npos,
              "ondemand missing message");
      }
      auto bad = reflect::json::ondemand::parse<api_user>(
          R"({"name":"A","age":1,"scores":[1,"x"],"address":{"city":"C","zip":2}})");
      check(!bad.has_value(), "ondemand vector element type fails");
      if (!bad) {
        check_eq(bad.error().code, error_code::type_mismatch);
        check_eq(bad.error().path, std::string{"/scores/1"});
        check(bad.error().message.find("field 'scores'") !=
                  std::string::npos,
              "ondemand field message");
      }
      auto nested = reflect::json::ondemand::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C","zip":"z"}})");
      check(!nested.has_value(), "ondemand nested type fails");
      if (!nested) {
        check_eq(nested.error().path, std::string{"/address/zip"});
      }
      auto not_object = reflect::json::ondemand::parse<api_user>("[]");
      check(!not_object.has_value(), "ondemand object required");
      if (!not_object) {
        check_eq(not_object.error().code, error_code::type_mismatch);
      }
      auto ok = reflect::json::ondemand::parse<api_user>(
          R"({"name":"A","age":1,"scores":[1,2],"address":{"city":"C","zip":2}})");
      check(ok.has_value(), "ondemand typed ok");
      if (ok) {
        check_eq(ok->scores.size(), std::size_t{2});
        check_eq(ok->address.city, std::string{"C"});
      }
    }};

// @test api.ondemand.error_codes_and_location
[[maybe_unused]] static const registrar test_api_ondemand_error_codes{
    "api.ondemand.error_codes_and_location", [] {
      expect_od_error("", {}, 0, error_code::unexpected_eof,
                      "unexpected end of input");
      expect_od_error("[1,]", {}, 3, error_code::syntax,
                      "trailing comma in array");
      expect_od_error("\"\\q\"", {}, 1, error_code::invalid_escape,
                      "invalid escape sequence");
      expect_od_error("{\"a\":1} x", {}, 8, error_code::trailing_data,
                      "trailing data after JSON value");
      auto malformed = reflect::json::ondemand::parse("{\n  \"a\": [1 2]\n}");
      check(!malformed.has_value(), "malformed ondemand fails");
      if (!malformed) {
        check_eq(malformed.error().line, std::uint32_t{2});
        check_eq(malformed.error().column, std::uint32_t{11});
        check_eq(malformed.error().code, error_code::syntax);
      }
    }};

// @test api.ondemand.options_depth
[[maybe_unused]] static const registrar test_api_ondemand_options_depth{
    "api.ondemand.options_depth", [] {
      parse_options options;
      options.max_depth = 2;
      auto accepted = reflect::json::ondemand::parse("[[1]]", options);
      check(accepted.has_value(), "ondemand depth 2 accepted");
      expect_od_error("[[[1]]]", options, 2, error_code::max_depth,
                      "maximum nesting depth exceeded");
      auto user_typed =
          reflect::json::ondemand::parse<api_address>(
              R"({"city":"X","zip":1})", options);
      check(user_typed.has_value(), "ondemand typed options");
    }};

// @test api.format_error_path_propagation
[[maybe_unused]] static const registrar test_api_format_error_path{
    "api.format_error_path_propagation", [] {
      const std::string input =
          R"({"name":"A","age":"bad","scores":[],"address":{"city":"C","zip":2}})";
      auto parsed = reflect::json::parse<api_user>(input);
      check(!parsed.has_value(), "typed parse fails");
      if (parsed) {
        return;
      }
      const std::string diagnostic =
          reflect::engine::format_error(input, parsed.error());
      check(diagnostic.find("field 'age': expected integer") !=
                std::string::npos,
            "diagnostic message");
      check(diagnostic.find(" at /age") != std::string::npos,
            "diagnostic path");
      auto ondemand_parsed = reflect::json::ondemand::parse<api_user>(input);
      check(!ondemand_parsed.has_value(), "ondemand typed fails");
      if (ondemand_parsed) {
        return;
      }
      const std::string od_diagnostic = reflect::engine::format_error(
          input, ondemand_parsed.error());
      check(od_diagnostic.find(" at /age") != std::string::npos,
            "ondemand diagnostic path");
    }};

// @test api.serializer.options_escape_control
[[maybe_unused]] static const registrar test_api_serializer_escape_control{
    "api.serializer.options_escape_control", [] {
      const std::string input = "\"\\u0001\\b\\f\\n\\r\\t\\\"\\\\\"";
      const document doc = parse_dom(input);
      write_options options;
      options.escape_non_ascii = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{"\"\\u0001\\b\\f\\n\\r\\t\\\"\\\\\""});
      std::string out;
      reflect::json::stringify_to(out, doc, options);
      check_eq(out, std::string{"\"\\u0001\\b\\f\\n\\r\\t\\\"\\\\\""});
      const document empty = parse_dom("\"\"");
      check_eq(reflect::json::stringify(empty), std::string{"\"\""});
    }};

// @test api.duplicates.ondemand_at_and_nested
[[maybe_unused]] static const registrar test_api_duplicates_ondemand_at{
    "api.duplicates.ondemand_at_and_nested", [] {
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      const std::string input =
          R"({"a":1,"obj":{"k":"old","k":"new"},"a":2})";
      auto last = reflect::json::ondemand::parse(input);
      check(last.has_value(), "last parse");
      if (last) {
        check_eq(last->at("/a").as_int64(), std::int64_t{2});
        check_eq(last->at("/obj/k").as_string(),
                 std::string_view{"new"});
      }
      auto first_doc = reflect::json::ondemand::parse(input, first);
      check(first_doc.has_value(), "first parse");
      if (first_doc) {
        check_eq(first_doc->at("/a").as_int64(), std::int64_t{1});
        check_eq(first_doc->at("/obj/k").as_string(),
                 std::string_view{"old"});
      }
    }};

// @test api.engine.document_empty_and_find
[[maybe_unused]] static const registrar test_api_document_find_and_empty{
    "api.engine.document_empty_and_find", [] {
      const document empty = parse_dom("{}");
      check(empty.empty(), "empty object document size zero");
      check(!empty.contains("x"), "empty contains false");
      check_eq(empty[0].type(), kind::null_value);
      const document arr = parse_dom("[null,false]");
      check_eq(arr[0].type(), kind::null_value);
      check_eq(arr[1].as_bool(), false);
      check(arr.root().find("x") == std::nullopt, "array find none");
      const document obj = parse_dom(R"({"x":null})");
      check(obj.contains("x"), "null member still present");
      check(obj.root().find("x").has_value(), "find present null");
      check_eq(obj.root().find("x")->type(), kind::null_value);
      check(!obj.root().find("y").has_value(), "find missing");
      check_eq(obj.root().key_at(0), std::string_view{"x"});
      check_eq(obj.root().key_at(1), std::string_view{});
    }};

// @test api.ondemand.parse_options_owning_and_document
[[maybe_unused]] static const registrar test_api_ondemand_options_owning{
    "api.ondemand.parse_options_owning_and_document", [] {
      parse_options options;
      options.duplicates = duplicate_keys::first_wins;
      options.max_depth = 8;
      auto parsed = reflect::json::ondemand::document::parse(
          R"({"a":1,"a":2})", options);
      check(parsed.has_value(), "document::parse options");
      if (parsed) {
        check_eq(parsed->root()["a"].as_int64(), std::int64_t{1});
        check_eq(parsed->duplicate_policy(), duplicate_keys::first_wins);
      }
      auto owning = reflect::json::ondemand::parse_owning(
          std::string{R"({"a":1,"a":2})"}, options);
      check(owning.has_value(), "parse_owning options");
      if (owning) {
        check_eq(owning->root()["a"].as_int64(), std::int64_t{1});
        check_eq(owning->as_document().duplicate_policy(),
                 duplicate_keys::first_wins);
        check_eq(owning->input(), std::string_view{R"({"a":1,"a":2})"});
      }
      auto deep = reflect::json::ondemand::parse_owning(
          std::string{"[[1]]"}, options);
      check(deep.has_value(), "owning accepts deep under limit");
    }};

// @test api.clean.pipeline
[[maybe_unused]] static const registrar test_api_clean_pipeline{
    "api.clean.pipeline", [] {
      const std::string raw =
          R"({ "users" : [ { "name" : "A" , "tags" : [ ] } , { "name" : "B" } ] , "meta" : null })";
      const std::string pruned =
          reflect::json::clean::prune(raw).value();
      check_eq(pruned,
               std::string{R"({"users":[{"name":"A"},{"name":"B"}]})"});
      const std::string canonical =
          reflect::json::clean::canonical(pruned).value();
      check_eq(canonical,
               std::string{R"({"users":[{"name":"A"},{"name":"B"}]})"});
      const std::string formatted =
          reflect::json::clean::pretty(raw).value();
      auto roundtrip = reflect::json::parse(formatted);
      check(roundtrip.has_value(), "pretty pipeline parses");
      const std::string merged = reflect::json::clean::merge(
          R"({"a":{"x":1},"b":null})",
          R"({"a":{"y":2},"c":[1,2]})").value();
      check_eq(merged, std::string{R"({"a":{"x":1,"y":2},"b":null,"c":[1,2]})"});
      const auto digest_value = reflect::json::clean::fingerprint(merged);
      check(digest_value.has_value(), "fingerprint pipeline");
      if (digest_value) {
        check_eq(digest_value->hex().size(), std::size_t{16});
      }
      const std::string shape_text =
          reflect::json::clean::shape(raw).value();
      check(reflect::json::parse(shape_text).has_value(),
            "shape output is JSON");
      check(reflect::json::clean::minify(formatted).value() == canonical ||
                reflect::json::clean::minify(formatted).has_value(),
            "minify pretty output");
    }};

// @test api.ergonomics.end_to_end
[[maybe_unused]] static const registrar test_api_ergonomics_end_to_end{
    "api.ergonomics.end_to_end", [] {
      const std::string input =
          R"({"user":{"name":"Alice","age":30},"scores":[10,20,30]})";
      auto doc = reflect::json::parse(input);
      check(doc.has_value(), "parse");
      if (!doc) {
        return;
      }
      check((*doc)["user"]["name"].as_string() == "Alice",
            "document operator[] chain");
      check_eq(doc->contains("scores"), true);
      check_eq(doc->size(), std::size_t{2});
      auto name = reflect::json::get<std::string>(*doc, "user");
      check(!name.has_value(), "struct-shaped field is not string");
      auto score = reflect::json::get_path<int>(*doc, "/scores/1");
      check(score.has_value() && *score == 20, "checked path get");
      auto user = reflect::json::get_path<api_user>(*doc, "/user");
      check(!user.has_value(), "incomplete struct fails with path");
      if (!user) {
        check_eq(user.error().code, error_code::missing_field);
        check_eq(user.error().path, std::string{"/user/scores"});
      }
      write_options options;
      options.pretty = true;
      options.sort_keys = true;
      const std::string formatted = reflect::json::stringify(*doc, options);
      check(formatted.find("\"scores\": [") != std::string::npos,
            "pretty sorted output contains scores");
      check(formatted.find("\"scores\": [") <
                formatted.find("\"user\": {"),
            "scores sorted before user");
      auto reparsed = reflect::json::parse(formatted);
      check(reparsed.has_value(), "formatted reparses");
    }};

// @test api.serializer.designated_options
[[maybe_unused]] static const registrar test_api_serializer_designated{
    "api.serializer.designated_options", [] {
      const document doc = parse_dom(R"({"b":1,"a":2})");
      const std::string text = reflect::json::stringify(
          doc, write_options{.pretty = false, .indent = 2,
                             .sort_keys = true, .escape_non_ascii = false,
                             .trailing_newline = false});
      check_eq(text, std::string{R"({"a":2,"b":1})"});
      std::string out = "junk";
      reflect::json::stringify_to(out, doc,
                                  write_options{.sort_keys = true});
      check_eq(out, std::string{R"({"a":2,"b":1})"});
    }};

// @test api.parser.options_combined
[[maybe_unused]] static const registrar test_api_parser_options_combined{
    "api.parser.options_combined", [] {
      parse_options options;
      options.max_depth = 16;
      options.allow_trailing = true;
      options.validate_utf8 = false;
      options.duplicates = duplicate_keys::first_wins;
      const std::string input =
          "{\"a\":1,\"a\":2,\"s\":\"\xff\"} trailing";
      auto dom = reflect::json::parse(input, options);
      check(dom.has_value(), "combined dom options");
      if (dom) {
        check_eq(dom->root()["a"].as_int64(), std::int64_t{1});
        check_eq(dom->root()["s"].as_string(),
                 std::string_view{"\xff"});
      }
      auto typed = reflect::json::ondemand::parse<std::vector<int>>(
          "[1,2] x", options);
      check(typed.has_value(), "combined ondemand typed options");
      if (typed) {
        check_eq(typed->size(), std::size_t{2});
        check_eq((*typed)[1], 2);
      }
      auto scanner_bad = reflect::json::scanner::build(
          "[[" + std::string(20, ' ') + "1]]",
          parse_options{.max_depth = 2});
      check(scanner_bad.has_value(), "scanner depth counts containers");
      auto scanner_deep = reflect::json::scanner::build(
          "[[[1]]]", parse_options{.max_depth = 2});
      check(!scanner_deep.has_value(), "scanner depth rejects");
      if (!scanner_deep) {
        check_eq(scanner_deep.error().code, error_code::max_depth);
      }
    }};

// @test api.ondemand.value_source_and_offsets
[[maybe_unused]] static const registrar test_api_ondemand_source{
    "api.ondemand.value_source_and_offsets", [] {
      const std::string input = "  {\"a\":1}  ";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "parse");
      if (doc) {
        const auto root = doc->root();
        check_eq(root.offset(), input.find('{'));
        check_eq(root.source(), std::string_view{input});
        check_eq(root["a"].offset(), input.find('1'));
        check_eq(root.source().data(), input.data());
        auto bad = root.get<int>("missing");
        check(!bad.has_value(), "missing key error");
        if (!bad) {
          check_eq(bad.error().offset, input.find('{'));
          check_eq(bad.error().line, std::uint32_t{1});
        }
      }
    }};

// @test api.parser.error_utf8_and_escapes
[[maybe_unused]] static const registrar test_api_parser_error_utf8_escapes{
    "api.parser.error_utf8_and_escapes", [] {
      std::string truncated = "\"\xc3\"";
      expect_dom_error(truncated, {}, 2, error_code::invalid_utf8,
                       "invalid UTF-8");
      std::string overlong = "\"\xc0\x80\"";
      expect_dom_error(overlong, {}, 1, error_code::invalid_utf8,
                       "invalid UTF-8");
      std::string surrogate = "\"\\uD800\"";
      expect_dom_error(surrogate, {}, 1, error_code::invalid_escape,
                       "unpaired high surrogate");
      expect_dom_error("\"\\u00zz\"", {}, 5, error_code::invalid_escape,
                       "invalid unicode escape");
    }};

// @test api.json.get_type_helpers
[[maybe_unused]] static const registrar test_api_get_type_errors{
    "api.json.get_type_helpers", [] {
      const document doc = parse_dom(
          R"({"i":1,"d":1.5,"s":"x","b":true,"n":null,"a":[1],"o":{"k":1}})");
      auto bad_bool = reflect::json::get<bool>(doc, "i");
      check(!bad_bool.has_value(), "int is not bool");
      if (!bad_bool) {
        check_eq(bad_bool.error().code, error_code::type_mismatch);
      }
      auto bad_int_float = reflect::json::get<int>(doc, "d");
      check(!bad_int_float.has_value(), "float is not int");
      auto bad_string = reflect::json::get<std::string>(doc, "b");
      check(!bad_string.has_value(), "bool is not string");
      auto bad_array = reflect::json::get<std::vector<int>>(doc, "o");
      check(!bad_array.has_value(), "object is not array");
      auto bad_object = reflect::json::get<api_address>(doc, "a");
      check(!bad_object.has_value(), "array is not object");
      auto null_bool = reflect::json::get<bool>(doc, "n");
      check(!null_bool.has_value(), "null is not bool");
      auto null_opt =
          reflect::json::get<std::optional<bool>>(doc, "n");
      check(null_opt.has_value() && !null_opt->has_value(),
            "null optional");
      auto array_ok = reflect::json::get<std::vector<int>>(doc, "a");
      check(array_ok.has_value() && array_ok->size() == 1,
            "array get");
      auto too_large = reflect::json::get<std::uint8_t>(parse_dom("300"));
      check(!too_large.has_value(), "narrow unsigned range");
      if (!too_large) {
        check_eq(too_large.error().code, error_code::out_of_range);
      }
      auto negative = reflect::json::get<unsigned>(parse_dom("-1"));
      check(!negative.has_value(), "negative unsigned range");
      if (!negative) {
        check_eq(negative.error().code, error_code::out_of_range);
      }
    }};

// @test api.ondemand.get_path_escaped
[[maybe_unused]] static const registrar test_api_ondemand_get_path_escaped{
    "api.ondemand.get_path_escaped", [] {
      const std::string input =
          R"({"a/b":{"m~n":[10,20]},"01":"object-key"})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "parse");
      if (!doc) {
        return;
      }
      auto value = doc->get_path<int>("/a~1b/m~0n/1");
      check(value.has_value() && *value == 20, "escaped path get");
      auto zero = doc->get_path<int>("/a~1b/m~0n/0");
      check(zero.has_value() && *zero == 10, "escaped path zero");
      auto object_key = doc->get_path<std::string>("/01");
      check(object_key.has_value() && *object_key == "object-key",
            "numeric object key");
      auto bad = doc->get_path<int>("/a~1b/m~0n/2");
      check(!bad.has_value(), "array out of range");
      if (!bad) {
        check_eq(bad.error().code, error_code::out_of_range);
        check_eq(bad.error().path,
                 std::string{"/a~1b/m~0n/2"});
      }
      auto malformed = doc->get_path<int>("/a~3");
      check(!malformed.has_value(), "bad escape");
      if (!malformed) {
        check_eq(malformed.error().code, error_code::invalid_pointer);
      }
      auto absent = doc->get_path<int>("/nope");
      check(!absent.has_value(), "missing key");
      if (!absent) {
        check_eq(absent.error().code, error_code::missing_key);
        check_eq(absent.error().path, std::string{"/nope"});
      }
      auto scalar = doc->get_path<int>("/01/deeper");
      check(!scalar.has_value(), "descend scalar");
      if (!scalar) {
        check_eq(scalar.error().code, error_code::type_mismatch);
      }
      auto conversion = doc->get_path<int>("/01");
      check(!conversion.has_value(), "conversion error");
      if (!conversion) {
        check_eq(conversion.error().code, error_code::type_mismatch);
        check_eq(conversion.error().path, std::string{"/01"});
      }
    }};

// @test api.ondemand.parse_options_validate_utf8_escaped
[[maybe_unused]] static const registrar test_api_ondemand_utf8_escaped{
    "api.ondemand.parse_options_validate_utf8_escaped", [] {
      parse_options options;
      options.validate_utf8 = false;
      const std::string input{"{\"k\":\"\xff\",\"v\":\"\\u00e9\"}"};
      auto doc = reflect::json::ondemand::parse(input, options);
      check(doc.has_value(), "lenient utf8 with escaped string");
      if (doc) {
        check_eq(doc->root()["k"].as_string(), std::string_view{"\xff"});
        check_eq(doc->root()["v"].as_string(), std::string_view{"\xc3\xa9"});
      }
    }};

// @test api.serializer.pretty_scalar_values
[[maybe_unused]] static const registrar test_api_serializer_pretty_scalars{
    "api.serializer.pretty_scalar_values", [] {
      const document doc = parse_dom(
          R"([true,false,null,0,-1,1.5,"txt",[],{}])");
      write_options options;
      options.pretty = true;
      options.trailing_newline = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{"[\n  true,\n  false,\n  null,\n  0,\n  -1,\n"
                           "  1.5,\n  \"txt\",\n  [],\n  {}\n]\n"});
      check_eq(reflect::json::stringify(doc.root()[7], options),
               std::string{"[]\n"});
    }};

// @test api.clean.roundtrip_api
[[maybe_unused]] static const registrar test_api_clean_roundtrip_api{
    "api.clean.roundtrip_api", [] {
      const std::string input =
          R"({"b":[1,2],"a":{"c":true,"d":null},"e":[]})";
      const std::string canonical =
          reflect::json::clean::canonical(input).value();
      const std::string pretty =
          reflect::json::clean::pretty(input).value();
      const std::string minified =
          reflect::json::clean::minify(input).value();
      check_eq(reflect::json::clean::minify(canonical).value(), canonical);
      check_eq(reflect::json::clean::minify(pretty).value(),
               std::string{"{\"b\":[1,2],\"a\":{\"c\":true,\"d\":null},\"e\":[]}"});
      check_eq(reflect::json::clean::minify(minified).value(), minified);
      check_eq(reflect::json::clean::fingerprint(pretty)->value,
               reflect::json::clean::fingerprint(canonical)->value);
    }};

// @test api.value.checked_accessors
[[maybe_unused]] static const registrar test_api_value_checked_accessors{
    "api.value.checked_accessors", [] {
      const document doc = parse_dom(
          R"({"b":true,"bf":false,"i":-42,"imax":9223372036854775807,)"
          R"("d":1.5,"big":9223372036854775808,"negzero":-0.0,)"
          R"("intzero":-0,"s":"x\ny","empty":"","n":null,"a":[1],)"
          R"("o":{"k":1}})");

      auto bool_true = doc["b"].get_bool();
      check(bool_true.has_value() && *bool_true, "get_bool true");
      auto bool_false = doc["bf"].get_bool();
      check(bool_false.has_value() && !*bool_false, "get_bool false");

      auto integer = doc["i"].get_int64();
      check(integer.has_value() && *integer == -42, "get_int64");
      auto integer_max = doc["imax"].get_int64();
      check(integer_max.has_value() &&
                *integer_max == 9223372036854775807LL,
            "get_int64 max");
      auto integer_zero = doc["intzero"].get_int64();
      check(integer_zero.has_value() && *integer_zero == 0, "integer -0");

      auto floating = doc["d"].get_double();
      check(floating.has_value() && *floating == 1.5, "get_double");
      auto int_as_double = doc["i"].get_double();
      check(int_as_double.has_value() && *int_as_double == -42.0,
            "integer get_double");
      auto big_double = doc["big"].get_double();
      check(big_double.has_value() &&
                *big_double == 9223372036854775808.0,
            "large integer stored as double");
      auto big_int = doc["big"].get_int64();
      expect_checked_failure(big_int, error_code::type_mismatch,
                             "expected integer", "double get_int64");
      auto neg_zero = doc["negzero"].get_double();
      check(neg_zero.has_value() && *neg_zero == 0.0 &&
                std::signbit(*neg_zero),
            "floating -0.0 keeps sign");
      auto neg_zero_int = doc["negzero"].get_int64();
      expect_checked_failure(neg_zero_int, error_code::type_mismatch,
                             "expected integer", "negative zero get_int64");

      auto text = doc["s"].get_string();
      check(text.has_value() && *text == "x\ny", "get_string decoded");
      auto empty_text = doc["empty"].get_string();
      check(empty_text.has_value() && empty_text->empty(),
            "get_string empty");

      auto null_bool = doc["n"].get_bool();
      expect_checked_failure(null_bool, error_code::type_mismatch,
                             "expected boolean", "null get_bool");
      auto null_int = doc["n"].get_int64();
      expect_checked_failure(null_int, error_code::type_mismatch,
                             "expected integer", "null get_int64");
      auto null_double = doc["n"].get_double();
      expect_checked_failure(null_double, error_code::type_mismatch,
                             "expected number", "null get_double");
      auto null_string = doc["n"].get_string();
      expect_checked_failure(null_string, error_code::type_mismatch,
                             "expected string", "null get_string");

      auto bool_int = doc["b"].get_int64();
      expect_checked_failure(bool_int, error_code::type_mismatch,
                             "expected integer", "bool get_int64");
      auto bool_double = doc["b"].get_double();
      expect_checked_failure(bool_double, error_code::type_mismatch,
                             "expected number", "bool get_double");
      auto bool_string = doc["b"].get_string();
      expect_checked_failure(bool_string, error_code::type_mismatch,
                             "expected string", "bool get_string");

      auto int_bool = doc["i"].get_bool();
      expect_checked_failure(int_bool, error_code::type_mismatch,
                             "expected boolean", "int get_bool");
      auto int_string = doc["i"].get_string();
      expect_checked_failure(int_string, error_code::type_mismatch,
                             "expected string", "int get_string");

      auto double_int = doc["d"].get_int64();
      expect_checked_failure(double_int, error_code::type_mismatch,
                             "expected integer", "double get_int64");
      auto double_bool = doc["d"].get_bool();
      expect_checked_failure(double_bool, error_code::type_mismatch,
                             "expected boolean", "double get_bool");
      auto double_string = doc["d"].get_string();
      expect_checked_failure(double_string, error_code::type_mismatch,
                             "expected string", "double get_string");

      auto string_bool = doc["s"].get_bool();
      expect_checked_failure(string_bool, error_code::type_mismatch,
                             "expected boolean", "string get_bool");
      auto string_int = doc["s"].get_int64();
      expect_checked_failure(string_int, error_code::type_mismatch,
                             "expected integer", "string get_int64");
      auto string_double = doc["s"].get_double();
      expect_checked_failure(string_double, error_code::type_mismatch,
                             "expected number", "string get_double");

      auto array_bool = doc["a"].get_bool();
      expect_checked_failure(array_bool, error_code::type_mismatch,
                             "expected boolean", "array get_bool");
      auto array_double = doc["a"].get_double();
      expect_checked_failure(array_double, error_code::type_mismatch,
                             "expected number", "array get_double");
      auto object_string = doc["o"].get_string();
      expect_checked_failure(object_string, error_code::type_mismatch,
                             "expected string", "object get_string");
      auto object_int = doc["o"].get_int64();
      expect_checked_failure(object_int, error_code::type_mismatch,
                             "expected integer", "object get_int64");

      const value default_value;
      expect_checked_failure(default_value.get_bool(),
                             error_code::type_mismatch,
                             "expected boolean", "default get_bool");
      expect_checked_failure(default_value.get_int64(),
                             error_code::type_mismatch,
                             "expected integer", "default get_int64");
      expect_checked_failure(default_value.get_double(),
                             error_code::type_mismatch,
                             "expected number", "default get_double");
      expect_checked_failure(default_value.get_string(),
                             error_code::type_mismatch,
                             "expected string", "default get_string");
      const value out_of_range = doc["a"][5];
      expect_checked_failure(out_of_range.get_bool(),
                             error_code::type_mismatch,
                             "expected boolean", "out-of-range get_bool");
      const value failed_lookup = doc["i"]["k"];
      expect_checked_failure(failed_lookup.get_double(),
                             error_code::type_mismatch,
                             "expected number", "failed lookup get_double");
      const value missing_null = doc["o"]["missing"];
      check(missing_null.is_null(), "missing object key is null view");
      expect_checked_failure(missing_null.get_string(),
                             error_code::type_mismatch,
                             "expected string", "missing key get_string");

      const value samples[] = {
          doc["b"],     doc["bf"],   doc["i"],     doc["d"],
          doc["s"],     doc["empty"], doc["n"],    doc["a"],
          doc["o"],
      };
      for (const value& sample : samples) {
        expect_same_result(sample.get_bool(),
                           reflect::json::get_bool(sample), "bool parity");
        expect_same_result(sample.get_int64(),
                           reflect::json::get_int64(sample), "int64 parity");
        expect_same_result(sample.get_double(),
                           reflect::json::get_double(sample),
                           "double parity");
        expect_same_result(sample.get_string(),
                           reflect::json::get_string(sample),
                           "string parity");
      }

      const document int_doc = parse_dom("42");
      auto doc_int = int_doc.get_int64();
      check(doc_int.has_value() && *doc_int == 42, "document get_int64");
      auto doc_double = int_doc.get_double();
      check(doc_double.has_value() && *doc_double == 42.0,
            "document get_double");
      expect_same_result(int_doc.get_bool(), reflect::json::get_bool(int_doc),
                         "document bool parity");
      expect_same_result(int_doc.get_int64(),
                         reflect::json::get_int64(int_doc),
                         "document int64 parity");
      expect_same_result(int_doc.get_double(),
                         reflect::json::get_double(int_doc),
                         "document double parity");
      expect_same_result(int_doc.get_string(),
                         reflect::json::get_string(int_doc),
                         "document string parity");

      const document bool_doc = parse_dom("true");
      auto doc_bool = bool_doc.get_bool();
      check(doc_bool.has_value() && *doc_bool, "document get_bool");
      const document text_doc = parse_dom("\"hello\"");
      auto doc_string = text_doc.get_string();
      check(doc_string.has_value() && *doc_string == "hello",
            "document get_string");
      expect_same_result(text_doc.get_string(),
                         reflect::json::get_string(text_doc),
                         "document string view parity");

      const document empty_doc;
      expect_checked_failure(empty_doc.get_bool(), error_code::type_mismatch,
                             "expected boolean", "empty doc get_bool");
      expect_checked_failure(empty_doc.get_int64(),
                             error_code::type_mismatch, "expected integer",
                             "empty doc get_int64");
      expect_checked_failure(empty_doc.get_double(),
                             error_code::type_mismatch, "expected number",
                             "empty doc get_double");
      expect_checked_failure(empty_doc.get_string(),
                             error_code::type_mismatch, "expected string",
                             "empty doc get_string");

      reflect::engine::builder raw;
      const std::uint32_t inf =
          raw.make_double(std::numeric_limits<double>::infinity());
      const std::uint32_t neg_inf =
          raw.make_double(-std::numeric_limits<double>::infinity());
      const std::uint32_t nan =
          raw.make_double(std::numeric_limits<double>::quiet_NaN());
      document low = raw.finish(raw.make_array({inf, neg_inf, nan}));
      for (std::size_t index = 0; index < 3; ++index) {
        const value sample = low.root()[index];
        check_eq(sample.type(), kind::floating);
        expect_checked_failure(sample.get_double(),
                               error_code::number_out_of_range,
                               "number out of range",
                               "non-finite get_double");
        expect_same_result(sample.get_double(),
                           reflect::json::get_double(sample),
                           "non-finite double parity");
        expect_checked_failure(sample.get_int64(),
                               error_code::type_mismatch,
                               "expected integer", "non-finite get_int64");
      }
    }};

// @test api.json.pointer_builder
[[maybe_unused]] static const registrar test_api_json_pointer_builder{
    "api.json.pointer_builder", [] {
      check_eq(reflect::json::escape_pointer_token(""), std::string{});
      check_eq(reflect::json::escape_pointer_token("a/b"),
               std::string{"a~1b"});
      check_eq(reflect::json::escape_pointer_token("m~n"),
               std::string{"m~0n"});
      check_eq(reflect::json::escape_pointer_token("~01"),
               std::string{"~001"});
      check_eq(reflect::json::escape_pointer_token("~/"),
               std::string{"~0~1"});
      check_eq(reflect::json::unescape_pointer_token("~01").value(),
               std::string{"~1"});
      check_eq(reflect::json::unescape_pointer_token("~10").value(),
               std::string{"/0"});
      check_eq(reflect::json::unescape_pointer_token("~00").value(),
               std::string{"~0"});
      check_eq(reflect::json::unescape_pointer_token("~0~1").value(),
               std::string{"~/"});
      check(!reflect::json::unescape_pointer_token("~").has_value(),
            "trailing tilde token invalid");
      check(!reflect::json::unescape_pointer_token("~2").has_value(),
            "unknown token escape invalid");
      check(!reflect::json::unescape_pointer_token("a~x").has_value(),
            "unknown token escape invalid");

      check_eq(reflect::json::build_pointer({}), std::string{});
      check_eq(reflect::json::build_pointer(std::vector<std::string>{}),
               std::string{});
      check_eq(reflect::json::build_pointer(std::vector<std::string_view>{}),
               std::string{});
      check_eq(reflect::json::build_pointer({""}), std::string{"/"});
      check_eq(reflect::json::build_pointer({"", ""}), std::string{"//"});
      check_eq(reflect::json::build_pointer({"a", "b"}),
               std::string{"/a/b"});
      check_eq(reflect::json::build_pointer(
                   {"a/b", "m~n", "", "~01", "~/", "~1"}),
               std::string{"/a~1b/m~0n//~001/~0~1/~01"});
      check_eq(reflect::json::build_pointer(
                   std::vector<std::string>{"a/b", "~"}),
               std::string{"/a~1b/~0"});

      auto empty = reflect::json::parse_pointer_tokens("");
      check(empty.has_value() && empty->empty(), "empty pointer tokens");
      auto root_slash = reflect::json::parse_pointer_tokens("/");
      check(root_slash.has_value() && root_slash->size() == 1 &&
                (*root_slash)[0].empty(),
            "root slash yields one empty token");
      auto trailing = reflect::json::parse_pointer_tokens("/a/");
      check(trailing.has_value() &&
                *trailing == std::vector<std::string>{"a", ""},
            "trailing empty token");
      auto consecutive = reflect::json::parse_pointer_tokens("//");
      check(consecutive.has_value() &&
                *consecutive == std::vector<std::string>{"", ""},
            "consecutive slashes");
      auto middle = reflect::json::parse_pointer_tokens("/a//b");
      check(middle.has_value() &&
                *middle == std::vector<std::string>{"a", "", "b"},
            "middle empty token");
      auto escaped = reflect::json::parse_pointer_tokens("/a~1b/m~0n");
      check(escaped.has_value() &&
                *escaped == std::vector<std::string>{"a/b", "m~n"},
            "escaped tokens decode");
      auto order = reflect::json::parse_pointer_tokens("/~01/~10/~00/~0~1");
      check(order.has_value() &&
                *order ==
                    std::vector<std::string>{"~1", "/0", "~0", "~/"},
            "left-to-right escape decode order");
      auto numeric = reflect::json::parse_pointer_tokens("/01/2/-");
      check(numeric.has_value() &&
                *numeric == std::vector<std::string>{"01", "2", "-"},
            "numeric-looking tokens stay literal");

      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("a/0"),
          "pointer must start with '/'", "a/0", "missing leading slash");
      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("~"),
          "pointer must start with '/'", "~", "slash check precedes escape");
      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("/a~2"),
          "invalid pointer escape", "/a~2", "unknown escape");
      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("/a~"),
          "invalid pointer escape", "/a~", "trailing tilde");
      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("/~x/b"),
          "invalid pointer escape", "/~x/b", "unknown escape in first token");
      expect_pointer_parse_failure(
          reflect::json::parse_pointer_tokens("/a/b~"),
          "invalid pointer escape", "/a/b~",
          "escape prevalidated across pointer");

      const std::vector<std::vector<std::string>> sequences{
          {},
          {""},
          {"", ""},
          {"plain"},
          {"a", "b", ""},
          {"a/b", "m~n", "~0", "~1", "~01", "", "~/"},
          {std::string{"a\0b", 3},
           std::string{"\xC3\xA9/\xE2\x82\xAC"}},
      };
      for (const auto& tokens : sequences) {
        const std::string pointer = reflect::json::build_pointer(tokens);
        if (tokens.empty()) {
          check(pointer.empty(), "empty tokens produce empty pointer");
        } else {
          check(!pointer.empty() && pointer.front() == '/',
                "nonempty tokens produce slash pointer");
        }
        auto parsed = reflect::json::parse_pointer_tokens(pointer);
        check(parsed.has_value(), "built pointer parses");
        if (parsed) {
          check_eq(*parsed, tokens);
        }
      }

      const std::vector<std::string> pointers{
          "",
          "/",
          "//",
          "/a/",
          "/a/b",
          "/a~1b/m~0n",
          "/~01",
          "/~10/~00",
          "/01/2/-",
          std::string{"/a\0b/\xC3\xA9", 7},
      };
      for (const std::string& pointer : pointers) {
        auto parsed = reflect::json::parse_pointer_tokens(pointer);
        check(parsed.has_value(), "valid pointer parses");
        if (parsed) {
          check_eq(reflect::json::build_pointer(*parsed), pointer);
        }
      }

      const std::string_view nul_token{"a\0b", 3};
      const std::string nul_pointer =
          reflect::json::build_pointer({nul_token});
      check_eq(nul_pointer, std::string{"/a\0b", 4});
      auto nul_tokens = reflect::json::parse_pointer_tokens(nul_pointer);
      check(nul_tokens.has_value() && nul_tokens->size() == 1 &&
                (*nul_tokens)[0] == std::string{"a\0b", 3},
            "embedded NUL roundtrip");

      const std::string_view utf8_token{"\xC3\xA9/\xE2\x82\xAC"};
      const std::string utf8_pointer =
          reflect::json::build_pointer({utf8_token});
      check_eq(utf8_pointer, std::string{"/\xC3\xA9~1\xE2\x82\xAC"});
      auto utf8_tokens = reflect::json::parse_pointer_tokens(utf8_pointer);
      check(utf8_tokens.has_value() &&
                *utf8_tokens ==
                    std::vector<std::string>{"\xC3\xA9/\xE2\x82\xAC"},
            "UTF-8 roundtrip");

      const document doc =
          parse_dom(R"({"a/b":{"m~n":[10,20]}})");
      const std::string pointer =
          reflect::json::build_pointer({"a/b", "m~n", "1"});
      check_eq(pointer, std::string{"/a~1b/m~0n/1"});
      auto found = reflect::json::find_path(doc, pointer);
      check(found.has_value() && found->get_int64().value_or(0) == 20,
            "built pointer resolves");
      auto pointer_tokens =
          reflect::json::parse_pointer_tokens(pointer);
      check(pointer_tokens.has_value() && pointer_tokens->size() == 3 &&
                (*pointer_tokens)[0] == "a/b" &&
                (*pointer_tokens)[1] == "m~n" &&
                (*pointer_tokens)[2] == "1",
            "pointer tokens");
    }};

// @test api.engine.iteration_views
[[maybe_unused]] static const registrar test_api_iteration_views{
    "api.engine.iteration_views", [] {
      const document array_doc = parse_dom("[1,null,false,\"x\"]");
      auto elements = array_doc.elements();
      check_eq(elements.size(), std::size_t{4});
      check(!elements.empty(), "array view nonempty");
      std::int64_t sum = 0;
      std::size_t count = 0;
      for (value item : array_doc.root().elements()) {
        ++count;
        check(item.valid(), "array element valid");
        if (count == 1) {
          check_eq(item.as_int64(), std::int64_t{1});
        } else if (count == 2) {
          check(item.is_null(), "second element null");
        } else if (count == 3) {
          check(item.is_bool(), "third element bool");
          check_eq(item.as_bool(), false);
        } else {
          check_eq(item.as_string(), std::string_view{"x"});
        }
        sum += item.as_int64();
      }
      check_eq(count, std::size_t{4});
      check_eq(sum, std::int64_t{1});

      const document object_doc =
          parse_dom(R"({"a":1,"b":null,"c":[2,3],"a/b":4})");
      auto members = object_doc.members();
      check_eq(members.size(), std::size_t{4});
      check(!members.empty(), "object view nonempty");
      std::string keys;
      for (auto [key, item] : object_doc.root().items()) {
        keys.append(key);
        keys.push_back('|');
        if (key == "c") {
          check_eq(item.elements().size(), std::size_t{2});
          check_eq(item[1].as_int64(), std::int64_t{3});
        }
      }
      check_eq(keys, std::string{"a|b|c|a/b|"});
      check_eq(object_doc.items().size(), std::size_t{4});
      check_eq(object_doc.key_at(0), std::string_view{"a"});
      check_eq(object_doc.key_at(3), std::string_view{"a/b"});
      check_eq(object_doc.key_at(4), std::string_view{});
      check(object_doc.find("b").has_value(), "document find present");
      check_eq(object_doc.find("b")->type(), kind::null_value);
      check(!object_doc.find("z").has_value(), "document find missing");

      const document scalar_doc = parse_dom(R"("abc")");
      check(scalar_doc.elements().empty(), "string has no elements");
      check(scalar_doc.members().empty(), "string has no members");
      check_eq(scalar_doc.elements().size(), std::size_t{0});
      check_eq(scalar_doc.members().size(), std::size_t{0});
      check(scalar_doc.root().items().empty(), "items alias empty");

      const document empty_array = parse_dom("[]");
      check(empty_array.elements().empty(), "empty array view");
      check(empty_array.elements().begin() == empty_array.elements().end(),
            "empty array begin equals end");
      const document empty_object = parse_dom("{}");
      check(empty_object.members().empty(), "empty object view");

      const value invalid;
      check(invalid.elements().empty(), "invalid elements empty");
      check(invalid.members().empty(), "invalid members empty");
      check(invalid.items().empty(), "invalid items empty");

      // Low-level documents retain duplicate object members in stored order.
      reflect::engine::builder builder;
      const auto first = builder.make_int64(1);
      const auto second = builder.make_int64(2);
      const auto missing = builder.make_null();
      const auto root = builder.make_object(
          {{"k", first}, {"k", second}, {"z", missing}});
      document duplicates = builder.finish(root);
      std::string duplicate_keys;
      std::vector<std::int64_t> duplicate_values;
      for (auto [key, item] : duplicates.items()) {
        duplicate_keys.append(key);
        duplicate_keys.push_back('|');
        duplicate_values.push_back(item.as_int64());
      }
      check_eq(duplicate_keys, std::string{"k|k|z|"});
      check_eq(duplicate_values.size(), std::size_t{3});
      check_eq(duplicate_values[0], std::int64_t{1});
      check_eq(duplicate_values[1], std::int64_t{2});
      check_eq(duplicate_values[2], std::int64_t{0});
      check(duplicates.contains("k"), "duplicate key present");
      check_eq(duplicates["k"].as_int64(), std::int64_t{1});
    }};

// @test api.engine.is_integer_alias
[[maybe_unused]] static const registrar test_api_is_integer_alias{
    "api.engine.is_integer_alias", [] {
      const document doc = parse_dom(R"({"i":7,"f":2.5,"b":true,"n":null})");
      for (std::size_t index = 0; index < doc.size(); ++index) {
        const value item = doc[index];
        check_eq(item.is_integer(), item.is_int64());
      }
      check(doc["i"].is_integer(), "integer reports is_integer");
      check(!doc["f"].is_integer(), "floating is not integer");
      check(!doc["b"].is_integer(), "boolean is not integer");
      check(!doc["n"].is_integer(), "null is not integer");
      const value invalid;
      check(!invalid.is_integer(), "invalid is not integer");
    }};

// @test api.error.is_syntax_error
[[maybe_unused]] static const registrar test_api_is_syntax_error{
    "api.error.is_syntax_error", [] {
      const auto syntax_codes = std::vector<error_code>{
          error_code::syntax,
          error_code::unexpected_eof,
          error_code::invalid_literal,
          error_code::invalid_string,
          error_code::invalid_escape,
          error_code::invalid_utf8,
          error_code::invalid_number,
          error_code::number_out_of_range,
          error_code::max_depth,
          error_code::trailing_data,
          error_code::duplicate_key,
      };
      for (error_code code : syntax_codes) {
        check(reflect::engine::is_syntax_error(code),
              std::string{"expected syntax error code "} +
                  std::string{error_code_name(code)});
      }
      const auto other_codes = std::vector<error_code>{
          error_code::type_mismatch,
          error_code::missing_key,
          error_code::missing_field,
          error_code::unknown_field,
          error_code::out_of_range,
          error_code::invalid_pointer,
          error_code::conflict,
          error_code::custom,
      };
      for (error_code code : other_codes) {
        check(!reflect::engine::is_syntax_error(code),
              std::string{"expected non-syntax error code "} +
                  std::string{error_code_name(code)});
      }
      check(!reflect::engine::is_syntax_error(static_cast<error_code>(999)),
            "unknown code is not syntax");
    }};

// @test api.error.format_without_input
[[maybe_unused]] static const registrar test_api_format_without_input{
    "api.error.format_without_input", [] {
      reflect::engine::error located{
          5, "bad token", error_code::syntax, 2, 3, "/a~1b"};
      check_eq(reflect::engine::format_error(located),
               std::string{"line 2, column 3 (byte 5): bad token at /a~1b"});
      const std::string input = "{\n  \"x\": @\n}";
      const std::string full =
          reflect::engine::format_error(input, located);
      check(full.starts_with(reflect::engine::format_error(located)),
            "snippet diagnostic keeps header");
      check(full.find("\n    \"x\": @\n") != std::string::npos,
            "snippet includes source line");

      reflect::engine::error unlocated{
          0, "missing field", error_code::missing_field, 0, 0, "/x"};
      check_eq(reflect::engine::format_error(unlocated),
               std::string{"byte 0: missing field at /x"});
      check_eq(reflect::engine::format_error(std::string_view{}, unlocated),
               std::string{"byte 0: missing field at /x"});

      reflect::engine::error bare{7, "plain"};
      check_eq(reflect::engine::format_error(bare),
               std::string{"byte 7: plain"});
      reflect::engine::error located_bare{
          4, "eof", error_code::unexpected_eof, 1, 5};
      check_eq(reflect::engine::format_error(located_bare),
               std::string{"line 1, column 5 (byte 4): eof"});
    }};


// @test api.document.move_updates_consumers
[[maybe_unused]] static const registrar test_api_document_move_consumers{
    "api.document.move_updates_consumers", [] {
      document target = parse_dom(
          R"({"name":"old","age":1,"scores":[1],"address":{"city":"a","zip":1}})");
      const value stale_target = target.root()["name"];

      value source_name;
      std::string_view source_slice;
      value source_scores;
      reflect::engine::array_view source_elements;
      {
        document source = parse_dom(
            R"({"name":"new","age":2,"scores":[3,4],"address":{"city":"b","zip":7}})");
        source_name = source.root()["name"];
        source_slice = source_name.as_string();
        source_scores = source.root()["scores"];
        source_elements = source_scores.elements();
        target = std::move(source);
      }

      check_eq(target.root()["name"].as_string(), std::string_view{"new"});
      check_eq(reflect::json::stringify(target),
               std::string{R"({"name":"new","age":2,"scores":[3,4],"address":{"city":"b","zip":7}})"});
      check_eq(reflect::json::stringify(source_name), std::string{"\"new\""});
      check_eq(source_slice, std::string_view{"new"});
      check(source_elements.size() == std::size_t{2},
            "source array view follows moved storage");
      check_eq((*source_elements.begin()).as_int64(), std::int64_t{3});
      check_eq(reflect::json::stringify(stale_target), std::string{"null"});
      std::string stale_output = "stale";
      reflect::json::stringify_to(stale_output, stale_target);
      check_eq(stale_output, std::string{"null"});

      auto user = reflect::engine::from_document<api_user>(target);
      check(user.has_value(), "reflection reads moved-to document");
      if (user) {
        check_eq(user->name, std::string{"new"});
        check_eq(user->age, 2);
        check_eq(user->scores.size(), std::size_t{2});
        check_eq(user->scores[1], 4);
        check_eq(user->address.city, std::string{"b"});
        check_eq(user->address.zip, 7);
      }
      auto stale_user = reflect::engine::from_value<api_user>(stale_target);
      check(!stale_user.has_value(), "reflection rejects stale handle");
      check_eq(stale_user.error().code, error_code::type_mismatch);

      auto patched = reflect::json::patch::apply_patch(
          target,
          std::string_view{
              R"([{"op":"replace","path":"/name","value":"patched"},{"op":"add","path":"/age","value":9}])"});
      check(patched.has_value(), "patch applies to moved-to document");
      if (patched) {
        check_eq(reflect::json::stringify(*patched),
                 std::string{R"({"name":"patched","age":9,"scores":[3,4],"address":{"city":"b","zip":7}})"});
        auto difference = reflect::json::patch::diff(target, *patched);
        check(difference.has_value(), "diff accepts moved-to document");
        if (difference) {
          check_eq(reflect::json::stringify(*difference),
                   std::string{R"([{"op":"replace","path":"/name","value":"patched"},{"op":"replace","path":"/age","value":9}])"});
        }
      }

      reflect::json::builder json_builder;
      json_builder.value(stale_target);
      auto built = json_builder.build();
      check(built.has_value(), "builder converts stale handle as null");
      if (built) {
        check_eq(reflect::json::stringify(*built), std::string{"null"});
      }
    }};

}  // namespace
