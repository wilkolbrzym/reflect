#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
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
using reflect::json::clean::conflict_policy;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::check_ne;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

static_assert(std::is_same_v<reflect::json::document, reflect::engine::document>);
static_assert(std::is_same_v<reflect::json::value, reflect::engine::value>);
static_assert(std::is_same_v<reflect::json::parse_options,
                             reflect::engine::format::parse_options>);

document parse_dom(std::string_view input,
                   const parse_options& options = {}) {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail("expected DOM parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_dom_failure(std::string_view input, const parse_options& options,
                        std::size_t offset, error_code code,
                        std::string_view what) {
  auto parsed = reflect::json::parse(input, options);
  if (parsed) {
    fail(std::string{what} + " unexpectedly parsed " + quote(input));
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code) {
    fail(std::string{what} + " wrong DOM error for " + quote(input) +
         ": got " + reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

void expect_dom_failure_message(std::string_view input,
                                const parse_options& options,
                                std::size_t offset, error_code code,
                                std::string_view message,
                                std::string_view what) {
  auto parsed = reflect::json::parse(input, options);
  if (parsed) {
    fail(std::string{what} + " unexpectedly parsed " + quote(input));
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail(std::string{what} + " wrong DOM error: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

void expect_od_failure(std::string_view input, const parse_options& options,
                       std::size_t offset, error_code code,
                       std::string_view what) {
  auto parsed = reflect::json::ondemand::parse(input, options);
  if (parsed) {
    fail(std::string{what} + " unexpectedly parsed " + quote(input));
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code) {
    fail(std::string{what} + " wrong on-demand error for " + quote(input) +
         ": got " + reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

template <class T>
void expect_result_error(const reflect::engine::result<T>& value,
                         error_code code, std::string_view path,
                         std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& error = value.error();
  if (error.code != code || std::string_view{error.path} != path) {
    fail(std::string{what} + " wrong result error: got " +
         reflect::test::describe(error) + " path " + quote(error.path) +
         " code " + std::to_string(static_cast<unsigned int>(error.code)) +
         " expected path " + quote(path) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

template <class T>
void expect_result_code(const reflect::engine::result<T>& value,
                        error_code code, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  if (value.error().code != code) {
    fail(std::string{what} + " wrong result code: got " +
         reflect::test::describe(value.error()) + " code " +
         std::to_string(static_cast<unsigned int>(value.error().code)));
  }
}

void expect_error_location(const reflect::engine::error& error,
                           std::size_t offset, error_code code,
                           std::uint32_t line, std::uint32_t column,
                           std::string_view what) {
  if (error.offset != offset || error.code != code ||
      error.line != line || error.column != column) {
    fail(std::string{what} + " wrong error: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " offset " + std::to_string(error.offset) + " line " +
         std::to_string(error.line) + " column " +
         std::to_string(error.column) + " expected offset " +
         std::to_string(offset) + " line " + std::to_string(line) +
         " column " + std::to_string(column) + " code " +
         std::to_string(static_cast<unsigned int>(code)));
  }
}

std::size_t caret_position(std::string_view formatted) {
  const std::size_t caret = formatted.rfind('^');
  if (caret == std::string_view::npos) {
    fail("formatted error has no caret: " + quote(formatted));
  }
  const std::size_t line_start = formatted.rfind('\n', caret);
  return caret - line_start - 3;
}

struct edge_address {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const edge_address&) {
  return std::tuple{
      reflect::engine::field{"city", &edge_address::city},
      reflect::engine::field{"zip", &edge_address::zip},
  };
}

struct edge_user {
  std::string name;
  int age = 0;
  std::vector<int> scores;
  edge_address address;
};

auto reflect_fields(const edge_user&) {
  return std::tuple{
      reflect::engine::field{"name", &edge_user::name},
      reflect::engine::field{"age", &edge_user::age},
      reflect::engine::field{"scores", &edge_user::scores},
      reflect::engine::field{"address", &edge_user::address},
  };
}

struct edge_slash {
  int count = 0;
};

auto reflect_fields(const edge_slash&) {
  return std::tuple{
      reflect::engine::field{"a/b", &edge_slash::count},
  };
}

struct edge_tilde {
  int count = 0;
};

auto reflect_fields(const edge_tilde&) {
  return std::tuple{
      reflect::engine::field{"a~b", &edge_tilde::count},
  };
}

struct edge_item {
  int id = 0;
  std::string label;
};

auto reflect_fields(const edge_item&) {
  return std::tuple{
      reflect::engine::field{"id", &edge_item::id},
      reflect::engine::field{"label", &edge_item::label},
  };
}

struct edge_bag {
  std::vector<edge_item> items;
  std::optional<double> ratio;
  std::vector<std::string> tags;
};

auto reflect_fields(const edge_bag&) {
  return std::tuple{
      reflect::engine::field{"items", &edge_bag::items},
      reflect::engine::field{"ratio", &edge_bag::ratio},
      reflect::engine::field{"tags", &edge_bag::tags},
  };
}

// @test api.edge.error_code.all_names
[[maybe_unused]] static const registrar test_api_edge_error_code_names{
    "api.edge.error_code.all_names", [] {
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
      for (unsigned int raw = 0; raw < 18U; ++raw) {
        const auto code = static_cast<error_code>(raw);
        const std::string_view name = error_code_name(code);
        check(!name.empty(), "name non-empty");
        check_ne(name, std::string_view{"custom"});
        check_eq(error_code_name(static_cast<error_code>(raw + 1000U)),
                 std::string_view{"custom"});
      }
    }};

// @test api.edge.error.constructors_defaults
[[maybe_unused]] static const registrar test_api_edge_error_constructors{
    "api.edge.error.constructors_defaults", [] {
      const reflect::engine::error empty;
      check_eq(empty.offset, std::size_t{0});
      check(empty.message.empty(), "default message empty");
      check_eq(empty.code, error_code::syntax);
      check_eq(empty.line, std::uint32_t{0});
      check_eq(empty.column, std::uint32_t{0});
      check(empty.path.empty(), "default path empty");
      const reflect::engine::error short_error{12, "boom"};
      check_eq(short_error.offset, std::size_t{12});
      check_eq(short_error.message, std::string{"boom"});
      check_eq(short_error.code, error_code::syntax);
      check_eq(short_error.line, std::uint32_t{0});
      check_eq(short_error.column, std::uint32_t{0});
      check(short_error.path.empty(), "short path empty");
      const reflect::engine::error full{3, "bad", error_code::invalid_number,
                                        5, 7, "/x"};
      check_eq(full.offset, std::size_t{3});
      check_eq(full.message, std::string{"bad"});
      check_eq(full.code, error_code::invalid_number);
      check_eq(full.line, std::uint32_t{5});
      check_eq(full.column, std::uint32_t{7});
      check_eq(full.path, std::string{"/x"});
      reflect::engine::error copy = full;
      check_eq(copy.offset, full.offset);
      check_eq(copy.path, full.path);
    }};

// @test api.edge.error.locate_multiline
[[maybe_unused]] static const registrar test_api_edge_error_locate_multiline{
    "api.edge.error.locate_multiline", [] {
      const std::string input = "a\nbb\nccc";
      auto located = [&](std::size_t offset) {
        reflect::engine::error error{offset, "m"};
        reflect::engine::locate_error(input, error);
        return error;
      };
      check_eq(located(0).line, std::uint32_t{1});
      check_eq(located(0).column, std::uint32_t{1});
      check_eq(located(2).line, std::uint32_t{2});
      check_eq(located(2).column, std::uint32_t{1});
      check_eq(located(4).line, std::uint32_t{2});
      check_eq(located(4).column, std::uint32_t{3});
      check_eq(located(5).line, std::uint32_t{3});
      check_eq(located(5).column, std::uint32_t{1});
      check_eq(located(8).line, std::uint32_t{3});
      check_eq(located(8).column, std::uint32_t{4});
      check_eq(located(9).line, std::uint32_t{3});
      check_eq(located(9).column, std::uint32_t{4});
    }};

// @test api.edge.error.locate_boundaries
[[maybe_unused]] static const registrar test_api_edge_error_locate_bounds{
    "api.edge.error.locate_boundaries", [] {
      reflect::engine::error clamped{999, "m"};
      reflect::engine::locate_error("ab\ncd", clamped);
      check_eq(clamped.line, std::uint32_t{2});
      check_eq(clamped.column, std::uint32_t{3});
      reflect::engine::error crlf{3, "m"};
      reflect::engine::locate_error("a\r\nb", crlf);
      check_eq(crlf.line, std::uint32_t{2});
      check_eq(crlf.column, std::uint32_t{1});
      reflect::engine::error crlf_carriage{2, "m"};
      reflect::engine::locate_error("a\r\nb", crlf_carriage);
      check_eq(crlf_carriage.line, std::uint32_t{1});
      check_eq(crlf_carriage.column, std::uint32_t{3});
      reflect::engine::error empty{0, "m"};
      reflect::engine::locate_error("", empty);
      check_eq(empty.line, std::uint32_t{1});
      check_eq(empty.column, std::uint32_t{1});
      reflect::engine::error preset{0, "m", error_code::custom, 7, 0};
      reflect::engine::locate_error("abc", preset);
      check_eq(preset.line, std::uint32_t{7});
      check_eq(preset.column, std::uint32_t{0});
      reflect::engine::error after_newline{5, "m"};
      reflect::engine::locate_error("a\n", after_newline);
      check_eq(after_newline.line, std::uint32_t{2});
      check_eq(after_newline.column, std::uint32_t{1});
    }};

// @test api.edge.error.locate_cache
[[maybe_unused]] static const registrar test_api_edge_error_locate_cache{
    "api.edge.error.locate_cache", [] {
      const std::string input = "a\nbb\nccc\n";
      reflect::engine::error_location_cache cache;
      const auto expect_same = [&](std::string_view source,
                                   std::size_t offset) {
        reflect::engine::error direct{offset, "m"};
        reflect::engine::locate_error(source, direct);
        reflect::engine::error cached{offset, "m"};
        reflect::engine::locate_error(source, cached, cache);
        check_eq(cached.offset, direct.offset);
        check_eq(cached.line, direct.line);
        check_eq(cached.column, direct.column);
      };
      expect_same(input, 0);
      expect_same(input, 2);
      expect_same(input, 6);
      expect_same(input, 4);
      expect_same(input, 8);
      expect_same(input, 6);
      expect_same(input, 999);
      expect_same("x\ny", 2);
      expect_same(input, 3);
      reflect::engine::error preset{0, "m", error_code::custom, 5, 7};
      reflect::engine::locate_error(input, preset, cache);
      check_eq(preset.line, std::uint32_t{5});
      check_eq(preset.column, std::uint32_t{7});
    }};

// @test api.edge.error.locate_cache_inplace_mutation
[[maybe_unused]] static const registrar test_api_edge_error_locate_cache_inplace_mutation{
    "api.edge.error.locate_cache_inplace_mutation", [] {
      std::string mutable_input = "aa\na";
      const char* const original_data = mutable_input.data();
      const std::size_t original_size = mutable_input.size();
      reflect::engine::error_location_cache cache;
      reflect::engine::error first{4, "m"};
      reflect::engine::locate_error(mutable_input, first, cache);
      check_eq(first.line, std::uint32_t{2});
      check_eq(first.column, std::uint32_t{2});

      mutable_input = "a\naa";
      check(mutable_input.data() == original_data,
            "mutation preserves backing address");
      check_eq(mutable_input.size(), original_size);

      cache.reset();
      reflect::engine::error mutated{4, "m"};
      reflect::engine::locate_error(mutable_input, mutated, cache);
      reflect::engine::error direct{4, "m"};
      reflect::engine::locate_error(mutable_input, direct);
      check_eq(mutated.line, std::uint32_t{2});
      check_eq(mutated.column, std::uint32_t{3});
      check_eq(mutated.line, direct.line);
      check_eq(mutated.column, direct.column);
    }};

// @test api.edge.error.locate_line_saturation
[[maybe_unused]] static const registrar test_api_edge_error_locate_line_saturation{
    "api.edge.error.locate_line_saturation", [] {
      check_eq(reflect::engine::next_error_line(std::uint32_t{1}),
               std::uint32_t{2});
      const std::uint32_t maximum = std::numeric_limits<std::uint32_t>::max();
      check_eq(reflect::engine::next_error_line(maximum - 1U), maximum);
      check_eq(reflect::engine::next_error_line(maximum), maximum);
      const std::string input = "a\n\nb";
      reflect::engine::error error{input.size(), "m"};
      reflect::engine::locate_error(input, error);
      check_eq(error.line, std::uint32_t{3});
      check_eq(error.column, std::uint32_t{2});
      check_ne(error.line, std::uint32_t{0});
    }};

// @test api.edge.error.locate_utf8_bytes
[[maybe_unused]] static const registrar test_api_edge_error_locate_utf8{
    "api.edge.error.locate_utf8_bytes", [] {
      const std::string input{"\"\xc3\xa9\" x"};
      reflect::engine::error error{4, "m"};
      reflect::engine::locate_error(input, error);
      check_eq(error.line, std::uint32_t{1});
      check_eq(error.column, std::uint32_t{5});
      reflect::engine::error first{1, "m"};
      reflect::engine::locate_error(input, first);
      check_eq(first.line, std::uint32_t{1});
      check_eq(first.column, std::uint32_t{2});
    }};

// @test api.edge.error.format_multiline
[[maybe_unused]] static const registrar test_api_edge_error_format_multi{
    "api.edge.error.format_multiline", [] {
      const std::string input = "first line\n  bad token here\nlast";
      const std::size_t bad = input.find("bad");
      reflect::engine::error error{bad, "unexpected token",
                                   error_code::syntax};
      reflect::engine::locate_error(input, error);
      const std::string text =
          reflect::engine::format_error(input, error);
      check(text.starts_with("line 2, column 3 (byte 13): unexpected token"),
            "prefix with location");
      check(text.find("\n    bad token here\n    ^") != std::string::npos,
            "snippet line with caret");
      check_eq(caret_position(text), std::size_t{2});
      check(text.find("first line") == std::string::npos,
            "other lines excluded");
      reflect::engine::error with_path = error;
      with_path.path = "/a/b";
      const std::string path_text =
          reflect::engine::format_error(input, with_path);
      check(path_text.find(" at /a/b\n") != std::string::npos,
            "path appended before snippet");
      const std::string escaped_input = "x\nquery\n";
      reflect::engine::error second{2, "oops", error_code::syntax};
      reflect::engine::locate_error(escaped_input, second);
      const std::string second_text =
          reflect::engine::format_error(escaped_input, second);
      check(second_text.find("line 2, column 1 (byte 2)") !=
                std::string::npos,
            "second line column one");
      check(second_text.find("\n  query\n  ^") != std::string::npos,
            "second line caret");
    }};

// @test api.edge.error.format_fallbacks
[[maybe_unused]] static const registrar test_api_edge_error_format_falls{
    "api.edge.error.format_fallbacks", [] {
      const std::string input = "alpha beta";
      const reflect::engine::error unlocated{6, "broken",
                                             error_code::custom};
      const std::string text =
          reflect::engine::format_error(input, unlocated);
      check(text.starts_with("byte 6: broken"), "byte fallback prefix");
      check(text.find("\n  alpha beta\n        ^") != std::string::npos,
            "fallback caret column");
      reflect::engine::error empty_input{0, "unexpected end of input",
                                         error_code::unexpected_eof};
      reflect::engine::locate_error("", empty_input);
      const std::string empty_text =
          reflect::engine::format_error("", empty_input);
      check(empty_text.starts_with("line 1, column 1 (byte 0): "),
            "empty input prefix");
      check(empty_text.find('^') == std::string::npos,
            "no snippet on empty input");
      reflect::engine::error beyond{100, "past end", error_code::custom};
      const std::string beyond_text =
          reflect::engine::format_error("short", beyond);
      check(beyond_text.starts_with("byte 100: past end"),
            "unclamped offset in prefix");
      check(beyond_text.find("\n  short\n       ^") != std::string::npos,
            "clamped caret at end of line");
      reflect::engine::error blank_line{0, "blank", error_code::syntax};
      reflect::engine::locate_error("\nabc", blank_line);
      const std::string blank_text =
          reflect::engine::format_error("\nabc", blank_line);
      check(blank_text.find("line 1, column 1 (byte 0)") !=
                std::string::npos,
            "blank first line located");
      check(blank_text.find('^') == std::string::npos,
            "no snippet for empty line");
      reflect::engine::error preset_line{0, "preset",
                                         error_code::custom, 9, 0};
      const std::string preset_text =
          reflect::engine::format_error("abc", preset_line);
      check(preset_text.starts_with("line 9, column 0 (byte 0)"),
            "preset line and column rendered");
    }};

// @test api.edge.parser.dom_error_matrix
[[maybe_unused]] static const registrar test_api_edge_parser_error_matrix{
    "api.edge.parser.dom_error_matrix", [] {
      expect_dom_failure_message("", {}, 0, error_code::unexpected_eof,
                                 "unexpected end of input", "empty");
      expect_dom_failure_message("tru", {}, 3, error_code::invalid_literal,
                                 "invalid literal", "short literal");
      expect_dom_failure_message("\"\\q\"", {}, 2,
                                 error_code::invalid_escape,
                                 "invalid escape sequence", "bad escape");
      expect_dom_failure_message("\"a\xff\"", {}, 2,
                                 error_code::invalid_utf8, "invalid UTF-8",
                                 "bad utf8");
      expect_dom_failure_message("1.", {}, 2, error_code::invalid_number,
                                 "expected digit in fraction", "fraction");
      expect_dom_failure_message("01", {}, 1, error_code::invalid_number,
                                 "leading zero in number", "leading zero");
      expect_dom_failure_message("1e999", {}, 0,
                                 error_code::number_out_of_range,
                                 "number out of range", "overflow");
      expect_dom_failure_message("1 2", {}, 2,
                                 error_code::trailing_data,
                                 "unexpected trailing data", "trailing");
      expect_dom_failure_message("[1,]", {}, 3, error_code::syntax,
                                 "expected value", "trailing comma array");
      expect_dom_failure_message("{\"a\":1}x", {}, 7,
                                 error_code::trailing_data,
                                 "unexpected trailing data", "object tail");
      expect_dom_failure_message("{\"a\" 1}", {}, 5, error_code::syntax,
                                 "expected ':' after object key",
                                 "missing colon");
      expect_dom_failure_message("[1 2]", {}, 3, error_code::syntax,
                                 "expected ',' or ']'", "array separator");
      expect_dom_failure("nul", {}, 3, error_code::invalid_literal,
                         "null prefix");
      expect_dom_failure("\"a\x01\"", {}, 2, error_code::invalid_string,
                         "control character");
      expect_dom_failure("1e", {}, 2, error_code::invalid_number,
                         "exponent digit");
      expect_dom_failure("-", {}, 1, error_code::invalid_number,
                         "lone minus");
      expect_dom_failure("{", {}, 1, error_code::unexpected_eof,
                         "unterminated object");
      expect_dom_failure("[", {}, 1, error_code::unexpected_eof,
                         "unterminated array");
      expect_dom_failure("+1", {}, 0, error_code::syntax, "plus sign");
      expect_dom_failure(".5", {}, 0, error_code::syntax, "leading dot");
    }};

// @test api.edge.parser.dom_error_locations
[[maybe_unused]] static const registrar test_api_edge_parser_locations{
    "api.edge.parser.dom_error_locations", [] {
      const std::string first = "{\n  \"a\": 1,\n  \"b\": bad\n}";
      auto parsed = reflect::json::parse(first);
      check(!parsed.has_value(), "bad literal fails");
      if (!parsed) {
        expect_error_location(parsed.error(), 19, error_code::syntax, 3, 8,
                              "bad value location");
      }
      const std::string second = "[\n  1,\n  ]";
      auto trailing = reflect::json::parse(second);
      check(!trailing.has_value(), "trailing comma fails");
      if (!trailing) {
        check_eq(trailing.error().code, error_code::syntax);
        check_eq(trailing.error().line, std::uint32_t{3});
        check_eq(trailing.error().column, std::uint32_t{3});
        check_eq(trailing.error().offset, second.rfind(']'));
      }
      const std::string third = "[1,\n  01]";
      auto leading = reflect::json::parse(third);
      check(!leading.has_value(), "leading zero fails");
      if (!leading) {
        expect_error_location(leading.error(), third.find("01") + 1,
                              error_code::invalid_number, 2, 4,
                              "leading zero location");
      }
    }};

// @test api.edge.parser.max_depth_boundaries
[[maybe_unused]] static const registrar test_api_edge_parser_max_depth{
    "api.edge.parser.max_depth_boundaries", [] {
      parse_options zero;
      zero.max_depth = 0;
      auto scalar = reflect::json::parse("42", zero);
      check(scalar.has_value(), "scalar ignores depth zero");
      auto scalar_string = reflect::json::parse("\"x\"", zero);
      check(scalar_string.has_value(), "string ignores depth zero");
      expect_dom_failure_message("[]", zero, 0, error_code::max_depth,
                                 "maximum nesting depth exceeded",
                                 "depth zero array");
      expect_dom_failure_message("{}", zero, 0, error_code::max_depth,
                                 "maximum nesting depth exceeded",
                                 "depth zero object");
      parse_options one;
      one.max_depth = 1;
      check(reflect::json::parse("[1]", one).has_value(), "depth one array");
      check(reflect::json::parse("{\"a\":1}", one).has_value(),
            "depth one object");
      expect_dom_failure("[[1]]", one, 1, error_code::max_depth,
                         "depth one nested array");
      expect_dom_failure("{\"a\":[]}", one, 5, error_code::max_depth,
                         "depth one nested object");
      parse_options two;
      two.max_depth = 2;
      check(reflect::json::parse("[[1]]", two).has_value(),
            "depth two array");
      check(reflect::json::parse("{\"a\":{\"b\":1}}", two).has_value(),
            "depth two object");
      expect_dom_failure("[[[1]]]", two, 2, error_code::max_depth,
                         "depth two triple array");
      expect_dom_failure("{\"a\":{\"b\":{}}}", two, 10,
                         error_code::max_depth, "depth two triple object");
      parse_options three;
      three.max_depth = 3;
      check(reflect::json::parse("[[[1]]]", three).has_value(),
            "depth three accepted");
      expect_dom_failure("[[[[1]]]]", three, 3, error_code::max_depth,
                         "depth three rejected");
      auto typed = reflect::json::parse<std::vector<std::vector<int>>>(
          "[[1]]", two);
      check(typed.has_value(), "typed parse depth two");
      check_eq((*typed)[0][0], 1);
      expect_result_code(
          reflect::json::parse<std::vector<std::vector<int>>>("[[[1]]]", two),
          error_code::max_depth, "typed parse depth failure");
      expect_result_code(
          reflect::json::parse<std::vector<int>>("[1]", zero),
          error_code::max_depth, "typed depth zero");
    }};

// @test api.edge.parser.max_depth_scanner
[[maybe_unused]] static const registrar test_api_edge_scanner_max_depth{
    "api.edge.parser.max_depth_scanner", [] {
      parse_options zero;
      zero.max_depth = 0;
      auto scalar = reflect::json::scanner::build("42", zero);
      check(scalar.has_value(), "scanner scalar depth zero");
      auto array_zero = reflect::json::scanner::build("[]", zero);
      check(!array_zero.has_value(), "scanner array depth zero fails");
      if (!array_zero) {
        check_eq(array_zero.error().code, error_code::max_depth);
        check_eq(array_zero.error().offset, std::size_t{0});
      }
      parse_options one;
      one.max_depth = 1;
      check(reflect::json::scanner::build("[1]", one).has_value(),
            "scanner depth one accepted");
      auto nested_one = reflect::json::scanner::build("[[1]]", one);
      check(!nested_one.has_value(), "scanner depth one rejected");
      if (!nested_one) {
        check_eq(nested_one.error().code, error_code::max_depth);
        check_eq(nested_one.error().offset, std::size_t{1});
      }
      parse_options two;
      two.max_depth = 2;
      check(reflect::json::scanner::build("[[1]]", two).has_value(),
            "scanner depth two accepted");
      auto nested_two = reflect::json::scanner::build("[[[1]]]", two);
      check(!nested_two.has_value(), "scanner depth two rejected");
      if (!nested_two) {
        check_eq(nested_two.error().offset, std::size_t{2});
      }
      auto spaced = reflect::json::scanner::build(
          "[  [  1  ]  ]", two);
      check(spaced.has_value(), "scanner depth counts containers only");
      auto object_deep = reflect::json::scanner::build(
          "{\"a\":{\"b\":1}}", one);
      check(!object_deep.has_value(), "scanner object depth one rejected");
      if (!object_deep) {
        check_eq(object_deep.error().offset, std::size_t{5});
      }
      auto od = reflect::json::ondemand::parse("[[1]]", one);
      check(!od.has_value(), "on-demand depth one rejected");
      if (!od) {
        check_eq(od.error().code, error_code::max_depth);
        check_eq(od.error().offset, std::size_t{1});
      }
    }};

// @test api.edge.parser.allow_trailing_dom
[[maybe_unused]] static const registrar test_api_edge_trailing_dom{
    "api.edge.parser.allow_trailing_dom", [] {
      check(reflect::json::parse("  42  ").has_value(),
            "trailing whitespace allowed");
      check(reflect::json::parse("{\"a\":1}\n\t ").has_value(),
            "trailing newlines allowed");
      expect_dom_failure("1 2", {}, 2, error_code::trailing_data,
                         "strict trailing number");
      expect_dom_failure("{} []", {}, 3, error_code::trailing_data,
                         "strict trailing array");
      parse_options trailing;
      trailing.allow_trailing = true;
      const document first = parse_dom("1 2", trailing);
      check_eq(first.root().as_int64(), std::int64_t{1});
      check_eq(first.node_count(), std::size_t{2});
      const document second = parse_dom("{\"a\":1} [garbage,", trailing);
      check_eq(second["a"].as_int64(), std::int64_t{1});
      const document third = parse_dom("true false null", trailing);
      check_eq(third.type(), kind::boolean);
      check_eq(third.root().as_bool(), true);
      auto typed = reflect::json::parse<int>("7 x", trailing);
      check(typed.has_value() && *typed == 7, "typed trailing");
      auto typed_vector =
          reflect::json::parse<std::vector<int>>("[1,2] trailing", trailing);
      check(typed_vector.has_value() && typed_vector->size() == 2,
            "typed vector trailing");
      auto strict_typed = reflect::json::parse<int>("7 x");
      check(!strict_typed.has_value(), "typed strict trailing fails");
      if (!strict_typed) {
        check_eq(strict_typed.error().code, error_code::trailing_data);
      }
    }};

// @test api.edge.parser.allow_trailing_scanner_ondemand
[[maybe_unused]] static const registrar test_api_edge_trailing_others{
    "api.edge.parser.allow_trailing_scanner_ondemand", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      auto scanner = reflect::json::scanner::build("1 2 3", trailing);
      check(scanner.has_value(), "scanner trailing accepted");
      if (scanner) {
        check_eq(scanner->size(), std::size_t{1});
        check_eq(scanner->at(0).kind, reflect::json::scanner::token_kind::number);
        check_eq(scanner->at(0).begin, std::uint32_t{0});
        check_eq(scanner->at(0).end, std::uint32_t{1});
      }
      auto scanner_strict = reflect::json::scanner::build("1 2 3");
      check(!scanner_strict.has_value(), "scanner strict trailing fails");
      if (!scanner_strict) {
        check_eq(scanner_strict.error().code, error_code::trailing_data);
        check_eq(scanner_strict.error().offset, std::size_t{2});
      }
      auto od = reflect::json::ondemand::parse("[1,2] trailing", trailing);
      check(od.has_value(), "on-demand trailing accepted");
      if (od) {
        check(od->root().is_array(), "on-demand root array");
        check_eq(od->root().size(), std::size_t{2});
        check_eq(od->root()[1].as_int64(), std::int64_t{2});
        check_eq(od->token_count(), std::size_t{3});
      }
      expect_od_failure("[1,2] trailing", {}, 6,
                        error_code::trailing_data, "strict on-demand trailing");
      auto owning =
          reflect::json::ondemand::parse_owning(std::string{"42 junk"},
                                                trailing);
      check(owning.has_value(), "owning trailing accepted");
      if (owning) {
        check_eq(owning->root().as_int64(), std::int64_t{42});
      }
      auto whitespace = reflect::json::scanner::build(" [ 1 ] \n");
      check(whitespace.has_value(), "scanner trailing whitespace accepted");
      if (whitespace) {
        check_eq(whitespace->at(0).begin, std::uint32_t{1});
      }
    }};

// @test api.edge.parser.validate_utf8_dom
[[maybe_unused]] static const registrar test_api_edge_utf8_dom{
    "api.edge.parser.validate_utf8_dom", [] {
      const std::string bad_value{"\"\xff\""};
      expect_dom_failure_message(bad_value, {}, 1, error_code::invalid_utf8,
                                 "invalid UTF-8", "bad value byte");
      const std::string bad_key{"{\"\xff\":1}"};
      expect_dom_failure(bad_key, {}, 2, error_code::invalid_utf8,
                         "bad key byte");
      expect_dom_failure("\"\xc0\x80\"", {}, 1, error_code::invalid_utf8,
                         "overlong sequence");
      expect_dom_failure("\"\xc3\"", {}, 2, error_code::invalid_utf8,
                         "truncated sequence");
      expect_dom_failure("\"\xed\xa0\x80\"", {}, 2, error_code::invalid_utf8,
                         "utf8 surrogate");
      parse_options lenient;
      lenient.validate_utf8 = false;
      const document value_doc = parse_dom(bad_value, lenient);
      check_eq(value_doc.root().as_string(), std::string_view{"\xff"});
      const document key_doc = parse_dom(bad_key, lenient);
      check_eq(key_doc.root().size(), std::size_t{1});
      check_eq(key_doc.root().key_at(0), std::string_view{"\xff"});
      check_eq(key_doc["\xff"].as_int64(), std::int64_t{1});
      auto lenient_typed =
          reflect::json::parse<std::string>(bad_value, lenient);
      check(lenient_typed.has_value(), "lenient typed string");
      if (lenient_typed) {
        check_eq(lenient_typed->size(), std::size_t{1});
      }
      expect_dom_failure("\"\\ud800\"", lenient, 1,
                         error_code::invalid_escape,
                         "escaped surrogate still validated");
      expect_dom_failure("\"\\q\"", lenient, 2, error_code::invalid_escape,
                         "bad escape still validated");
      check(reflect::json::parse("\"\xc3\xa9\"").has_value(),
            "valid utf8 accepted strict");
      check(reflect::json::parse("\"\xf0\x9f\x98\x80\"").has_value(),
            "valid astral accepted strict");
    }};

// @test api.edge.parser.validate_utf8_scanner_ondemand
[[maybe_unused]] static const registrar test_api_edge_utf8_others{
    "api.edge.parser.validate_utf8_scanner_ondemand", [] {
      const std::string input{"{\"k\":\"\xff\",\"v\":\"\\u00e9\"}"};
      auto strict_scanner = reflect::json::scanner::build(input);
      check(!strict_scanner.has_value(), "scanner strict utf8 fails");
      if (!strict_scanner) {
        check_eq(strict_scanner.error().code, error_code::invalid_utf8);
        check_eq(strict_scanner.error().offset, input.find('\xff'));
      }
      parse_options lenient;
      lenient.validate_utf8 = false;
      auto lenient_scanner = reflect::json::scanner::build(input, lenient);
      check(lenient_scanner.has_value(), "scanner lenient utf8 accepts");
      if (lenient_scanner) {
        check_eq(lenient_scanner->size(), std::size_t{5});
      }
      auto od = reflect::json::ondemand::parse(input, lenient);
      check(od.has_value(), "on-demand lenient utf8 accepts");
      if (od) {
        check_eq(od->root()["k"].as_string(), std::string_view{"\xff"});
        check_eq(od->root()["v"].as_string(), std::string_view{"\xc3\xa9"});
        check_eq(od->root()["k"].raw_string(), std::string_view{"\xff"});
      }
      auto strict_od = reflect::json::ondemand::parse(input);
      check(!strict_od.has_value(), "on-demand strict utf8 fails");
      if (!strict_od) {
        check_eq(strict_od.error().code, error_code::invalid_utf8);
      }
      auto lenient_owning =
          reflect::json::ondemand::parse_owning(std::string{input}, lenient);
      check(lenient_owning.has_value(), "owning lenient utf8");
      if (lenient_owning) {
        check_eq(lenient_owning->get<std::string>("v").value_or(""),
                 std::string{"\xc3\xa9"});
      }
      expect_od_failure(input, {}, input.find('\xff'),
                        error_code::invalid_utf8, "on-demand strict offset");
      auto key_only = reflect::json::scanner::build("{\"\xff\":1}",
                                                    parse_options{});
      check(!key_only.has_value(), "scanner key utf8 strict");
      if (!key_only) {
        check_eq(key_only.error().code, error_code::invalid_utf8);
      }
    }};

// @test api.edge.parser.duplicates_dom_matrix
[[maybe_unused]] static const registrar test_api_edge_duplicates_dom{
    "api.edge.parser.duplicates_dom_matrix", [] {
      const document last = parse_dom(R"({"a":1,"b":2,"a":3})");
      check_eq(last.root()["a"].as_int64(), std::int64_t{3});
      check_eq(last.root().size(), std::size_t{2});
      check_eq(last.root().key_at(0), std::string_view{"a"});
      check_eq(last.root().key_at(1), std::string_view{"b"});
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      const document first_doc =
          parse_dom(R"({"a":1,"b":2,"a":3})", first);
      check_eq(first_doc.root()["a"].as_int64(), std::int64_t{1});
      check_eq(first_doc.root().size(), std::size_t{2});
      check_eq(first_doc.root()[0].as_int64(), std::int64_t{1});
      const document first_nested = parse_dom(
          R"({"o":{"k":1,"k":2},"a":[{"k":3,"k":4}]})", first);
      check_eq(first_nested.root()["o"]["k"].as_int64(), std::int64_t{1});
      check_eq(first_nested.root()["a"][0]["k"].as_int64(),
               std::int64_t{3});
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_dom_failure_message(R"({"a":1,"a":2})", reject, 7,
                                 error_code::duplicate_key,
                                 "duplicate object key", "plain reject");
      expect_dom_failure_message(R"({"a":1,"b":2,"a":3})", reject, 13,
                                 error_code::duplicate_key,
                                 "duplicate object key", "later reject");
      expect_dom_failure_message(R"({"a":1,"\u0061":2})", reject, 7,
                                 error_code::duplicate_key,
                                 "duplicate object key", "escaped reject");
      expect_dom_failure_message(R"({"o":{"k":1,"k":2}})", reject, 12,
                                 error_code::duplicate_key,
                                 "duplicate object key", "nested reject");
      const document distinct = parse_dom(
          R"({"x":{"k":1},"y":{"k":2},"z":[{"k":3},{"k":4}]})", reject);
      check_eq(distinct.root().size(), std::size_t{3});
      const std::string multiline = "{\n  \"a\": 1,\n  \"a\": 2\n}";
      auto duplicate = reflect::json::parse(multiline, reject);
      check(!duplicate.has_value(), "multiline duplicate fails");
      if (!duplicate) {
        expect_error_location(duplicate.error(), multiline.rfind("\"a\""),
                              error_code::duplicate_key, 3, 3,
                              "multiline duplicate");
      }
    }};

// @test api.edge.parser.duplicates_scanner_matrix
[[maybe_unused]] static const registrar test_api_edge_duplicates_scanner{
    "api.edge.parser.duplicates_scanner_matrix", [] {
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto plain = reflect::json::scanner::build(R"({"a":1,"a":2})", reject);
      check(!plain.has_value(), "scanner rejects plain duplicate");
      if (!plain) {
        check_eq(plain.error().code, error_code::duplicate_key);
        check_eq(plain.error().offset, std::size_t{7});
        check_eq(plain.error().line, std::uint32_t{1});
        check_eq(plain.error().column, std::uint32_t{8});
      }
      auto escaped =
          reflect::json::scanner::build(R"({"a":1,"\u0061":2})", reject);
      check(!escaped.has_value(), "scanner rejects escaped duplicate");
      if (!escaped) {
        check_eq(escaped.error().code, error_code::duplicate_key);
        check_eq(escaped.error().offset, std::size_t{7});
      }
      auto nested = reflect::json::scanner::build(
          R"({"o":{"k":1,"k":2}})", reject);
      check(!nested.has_value(), "scanner rejects nested duplicate");
      if (!nested) {
        check_eq(nested.error().offset, std::size_t{12});
      }
      auto separate = reflect::json::scanner::build(
          R"({"a":1,"b":{"a":2},"c":[{"a":3}]})", reject);
      check(separate.has_value(), "scanner allows separate scopes");
      auto first = reflect::json::scanner::build(
          R"({"a":1,"a":2})",
          parse_options{.duplicates = duplicate_keys::first_wins});
      check(first.has_value(), "scanner accepts first wins");
      if (first) {
        check_eq(first->size(), std::size_t{5});
      }
      auto last = reflect::json::scanner::build(R"({"a":1,"a":2})");
      check(last.has_value(), "scanner default last wins");
      const std::string multiline = "{\n  \"a\": 1,\n  \"a\": 2\n}";
      auto multiline_scan =
          reflect::json::scanner::build(multiline, reject);
      check(!multiline_scan.has_value(), "scanner multiline duplicate");
      if (!multiline_scan) {
        check_eq(multiline_scan.error().line, std::uint32_t{3});
        check_eq(multiline_scan.error().column, std::uint32_t{3});
      }
    }};

// @test api.edge.parser.duplicates_ondemand_matrix
[[maybe_unused]] static const registrar test_api_edge_duplicates_ondemand{
    "api.edge.parser.duplicates_ondemand_matrix", [] {
      const std::string input = R"({"a":1,"b":2,"a":3})";
      auto last = reflect::json::ondemand::parse(input);
      check(last.has_value(), "ondemand last parse");
      if (last) {
        check_eq(last->root()["a"].as_int64(), std::int64_t{3});
        check_eq(last->root().find("a").value().as_int64(),
                 std::int64_t{3});
        check_eq(last->root().at("/a").as_int64(), std::int64_t{3});
        check_eq(last->duplicate_policy(), duplicate_keys::last_wins);
      }
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_doc = reflect::json::ondemand::parse(input, first);
      check(first_doc.has_value(), "ondemand first parse");
      if (first_doc) {
        check_eq(first_doc->root()["a"].as_int64(), std::int64_t{1});
        check_eq(first_doc->root().find("a").value().as_int64(),
                 std::int64_t{1});
        check_eq(first_doc->root().at("/a").as_int64(), std::int64_t{1});
        check_eq(first_doc->get<int>("a").value_or(0), 1);
        check_eq(first_doc->duplicate_policy(), duplicate_keys::first_wins);
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_od_failure(input, reject, 13, error_code::duplicate_key,
                        "ondemand reject");
      auto owning_fail =
          reflect::json::ondemand::parse_owning(std::string{input}, reject);
      check(!owning_fail.has_value(), "owning reject fails");
      if (!owning_fail) {
        check_eq(owning_fail.error().code, error_code::duplicate_key);
        check_eq(owning_fail.error().offset, std::size_t{13});
      }
      auto owning_first =
          reflect::json::ondemand::parse_owning(std::string{input}, first);
      check(owning_first.has_value(), "owning first accepted");
      if (owning_first) {
        check_eq(owning_first->root()["a"].as_int64(), std::int64_t{1});
        check_eq(owning_first->as_document().duplicate_policy(),
                 duplicate_keys::first_wins);
      }
      auto nested_ok = reflect::json::ondemand::parse(
          R"({"o":{"k":1},"a":[{"k":2}]})", reject);
      check(nested_ok.has_value(), "ondemand separate scopes allowed");
      auto typed = reflect::json::ondemand::parse<std::vector<int>>(
          "[1, 2] tail", parse_options{.allow_trailing = true});
      check(typed.has_value() && typed->size() == 2, "ondemand typed trailing");
    }};

// @test api.edge.parser.options_defaults_matrix
[[maybe_unused]] static const registrar test_api_edge_parse_defaults{
    "api.edge.parser.options_defaults_matrix", [] {
      const parse_options defaults;
      check_eq(defaults.max_depth, std::size_t{512});
      check_eq(defaults.allow_trailing, false);
      check_eq(defaults.validate_utf8, true);
      check_eq(defaults.duplicates, duplicate_keys::last_wins);
      parse_options designated{.max_depth = 4, .allow_trailing = true,
                               .validate_utf8 = false,
                               .duplicates = duplicate_keys::reject};
      check_eq(designated.max_depth, std::size_t{4});
      check_eq(designated.allow_trailing, true);
      check_eq(designated.validate_utf8, false);
      check_eq(designated.duplicates, duplicate_keys::reject);
      parse_options copy = designated;
      check_eq(copy.max_depth, std::size_t{4});
      check_eq(copy.duplicates, duplicate_keys::reject);
      const reflect::json::parse_options alias_defaults;
      check_eq(alias_defaults.max_depth, std::size_t{512});
      check(static_cast<bool>(static_cast<int>(duplicate_keys::last_wins) == 0),
            "last wins first enumerator");
      check_eq(static_cast<int>(duplicate_keys::first_wins), 1);
      check_eq(static_cast<int>(duplicate_keys::reject), 2);
    }};

// @test api.edge.scanner.tokens_and_options
[[maybe_unused]] static const registrar test_api_edge_scanner_tokens{
    "api.edge.scanner.tokens_and_options", [] {
      const std::string input = R"({"a":[1,true]})";
      auto index = reflect::json::scanner::build(input);
      check(index.has_value(), "scanner build");
      if (!index) {
        return;
      }
      check_eq(index->size(), std::size_t{5});
      const auto& object = index->at(0);
      check_eq(object.kind,
               reflect::json::scanner::token_kind::object);
      check_eq(object.begin, std::uint32_t{0});
      check_eq(object.end, std::uint32_t{14});
      check_eq(object.count, std::uint32_t{1});
      check(object.is_container(), "object container");
      const auto& key = index->at(1);
      check_eq(key.kind,
               reflect::json::scanner::token_kind::string);
      check_eq(key.begin, std::uint32_t{1});
      check_eq(key.end, std::uint32_t{4});
      check(key.is_string(), "key string");
      const auto& array = index->at(2);
      check_eq(array.kind,
               reflect::json::scanner::token_kind::array);
      check_eq(array.begin, std::uint32_t{5});
      check_eq(array.end, std::uint32_t{13});
      check_eq(array.count, std::uint32_t{2});
      check_eq(array.subtree_end, std::uint32_t{5});
      const auto& number = index->at(3);
      check_eq(number.kind,
               reflect::json::scanner::token_kind::number);
      check_eq(number.begin, std::uint32_t{6});
      check_eq(number.end, std::uint32_t{7});
      const auto& boolean = index->at(4);
      check_eq(boolean.kind,
               reflect::json::scanner::token_kind::true_value);
      check_eq(boolean.begin, std::uint32_t{8});
      check_eq(boolean.end, std::uint32_t{12});
      auto escaped = reflect::json::scanner::build(R"({"a\u0062":1})");
      check(escaped.has_value(), "escaped scanner");
      if (escaped) {
        check_eq(escaped->at(1).kind,
                 reflect::json::scanner::token_kind::string_escaped);
        check(escaped->at(1).is_string(), "escaped string trait");
      }
      auto empty = reflect::json::scanner::build("[]");
      check(empty.has_value(), "empty scanner");
      if (empty) {
        check_eq(empty->size(), std::size_t{1});
        check_eq(empty->at(0).count, std::uint32_t{0});
        check_eq(empty->at(0).subtree_end, std::uint32_t{1});
      }
    }};

// @test api.edge.scanner.errors
[[maybe_unused]] static const registrar test_api_edge_scanner_errors{
    "api.edge.scanner.errors", [] {
      auto empty = reflect::json::scanner::build("");
      check(!empty.has_value(), "scanner empty fails");
      if (!empty) {
        check_eq(empty.error().code, error_code::unexpected_eof);
        check_eq(empty.error().offset, std::size_t{0});
      }
      auto colon = reflect::json::scanner::build("{\"a\" 1}");
      check(!colon.has_value(), "scanner missing colon");
      if (!colon) {
        check_eq(colon.error().code, error_code::syntax);
        check_eq(colon.error().offset, std::size_t{5});
        check_eq(colon.error().line, std::uint32_t{1});
        check_eq(colon.error().column, std::uint32_t{6});
      }
      auto trailing = reflect::json::scanner::build("[1,2] tail");
      check(!trailing.has_value(), "scanner trailing");
      if (!trailing) {
        check_eq(trailing.error().code, error_code::trailing_data);
        check_eq(trailing.error().offset, std::size_t{6});
        check_eq(trailing.error().message,
                 std::string{"trailing data after JSON value"});
      }
      auto control = reflect::json::scanner::build("\"a\x01\"");
      check(!control.has_value(), "scanner control char");
      if (!control) {
        check_eq(control.error().code, error_code::invalid_string);
        check_eq(control.error().offset, std::size_t{2});
      }
      auto literal = reflect::json::scanner::build("tru");
      check(!literal.has_value(), "scanner literal");
      if (!literal) {
        check_eq(literal.error().code, error_code::invalid_literal);
        check_eq(literal.error().message, std::string{"invalid literal"});
      }
      auto number = reflect::json::scanner::build("1e+");
      check(!number.has_value(), "scanner exponent");
      if (!number) {
        check_eq(number.error().code, error_code::invalid_number);
        check_eq(number.error().offset, std::size_t{3});
      }
    }};

// @test api.edge.dom.get_root_and_key
[[maybe_unused]] static const registrar test_api_edge_dom_get_root_key{
    "api.edge.dom.get_root_and_key", [] {
      auto root_address =
          reflect::json::get<edge_address>(parse_dom(R"({"city":"K","zip":9})"));
      check(root_address.has_value(), "get root struct");
      if (root_address) {
        check_eq(root_address->city, std::string{"K"});
        check_eq(root_address->zip, 9);
      }
      auto root_int = reflect::json::get<int>(parse_dom("42"));
      check(root_int.has_value() && *root_int == 42, "get root int");
      const document doc =
          parse_dom(R"({"name":"Alice","age":30,"a/b":1,"a~b":2,"":3})");
      check_eq(reflect::json::get<std::string>(doc, "name").value_or(""),
               std::string{"Alice"});
      check_eq(reflect::json::get<int>(doc.root(), "age").value_or(0), 30);
      check_eq(reflect::json::get<int>(doc, "a/b").value_or(0), 1);
      check_eq(reflect::json::get<int>(doc.root(), "a~b").value_or(0), 2);
      check_eq(reflect::json::get<int>(doc, "").value_or(0), 3);
      auto missing = reflect::json::get<int>(doc, "nope");
      expect_result_error(missing, error_code::missing_key, "/nope",
                          "missing key get");
      if (!missing) {
        check(missing.error().message.find("nope") != std::string::npos,
              "missing key message");
      }
      auto missing_slash = reflect::json::get<int>(doc, "a/c");
      expect_result_error(missing_slash, error_code::missing_key, "/a~1c",
                          "escaped slash missing path");
      auto missing_tilde = reflect::json::get<int>(doc, "a~z");
      expect_result_error(missing_tilde, error_code::missing_key, "/a~0z",
                          "escaped tilde missing path");
      auto wrong_type = reflect::json::get<bool>(doc, "age");
      expect_result_error(wrong_type, error_code::type_mismatch, "/age",
                          "wrong type keyed get");
      const document scalar = parse_dom("42");
      auto non_object = reflect::json::get<int>(scalar, "x");
      expect_result_error(non_object, error_code::type_mismatch, "/x",
                          "non object keyed get");
      auto escaped_key = reflect::json::get<int>(parse_dom("42"), "a/b");
      expect_result_error(escaped_key, error_code::type_mismatch, "/a~1b",
                          "non object escaped path");
    }};

// @test api.edge.dom.get_nested_errors
[[maybe_unused]] static const registrar test_api_edge_dom_get_nested{
    "api.edge.dom.get_nested_errors", [] {
      const document doc = parse_dom(
          R"({"user":{"name":"A","age":1,"scores":[],"address":{"city":"C"}},"nums":[1,"x"],"obj":[1,"y"]})");
      auto user = reflect::json::get<edge_user>(doc, "user");
      expect_result_error(user, error_code::missing_field,
                          "/user/address/zip", "keyed nested missing");
      if (!user) {
        check(user.error().message.find("field 'address'") !=
                  std::string::npos,
              "keyed nested message");
      }
      auto nums = reflect::json::get<std::vector<int>>(doc, "nums");
      expect_result_error(nums, error_code::type_mismatch, "/nums/1",
                          "vector element keyed");
      auto resolved = reflect::json::find_path(doc, "/obj");
      check(resolved.has_value(), "find obj");
      auto from_value = reflect::json::get<std::vector<int>>(*resolved);
      expect_result_error(from_value, error_code::type_mismatch, "/1",
                          "vector element value relative");
      auto pointer_path =
          reflect::json::get_path<std::vector<int>>(doc, "/obj");
      expect_result_error(pointer_path, error_code::type_mismatch, "/obj/1",
                          "vector element pointer prefix");
      auto conversion = reflect::json::get_path<int>(doc, "/user");
      expect_result_error(conversion, error_code::type_mismatch, "/user",
                          "struct to int pointer");
      auto pointer_missing =
          reflect::json::get_path<edge_user>(doc, "/user");
      expect_result_error(pointer_missing, error_code::missing_field,
                          "/user/address/zip", "pointer nested missing");
      auto root_user = reflect::json::get<edge_user>(parse_dom(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})"));
      expect_result_error(root_user, error_code::missing_field,
                          "/address/zip", "root nested missing");
    }};

// @test api.edge.dom.get_optional_and_null
[[maybe_unused]] static const registrar test_api_edge_get_optional{
    "api.edge.dom.get_optional_and_null", [] {
      const document doc =
          parse_dom(R"({"n":null,"v":5,"s":"x","obj":{"a":1},"arr":[1,2]})");
      auto null_opt = reflect::json::get<std::optional<int>>(doc, "n");
      check(null_opt.has_value() && !null_opt->has_value(),
            "null optional");
      auto value_opt = reflect::json::get<std::optional<int>>(doc, "v");
      check(value_opt.has_value() && value_opt->has_value() &&
                **value_opt == 5,
            "present optional");
      auto missing_opt = reflect::json::get<std::optional<int>>(doc, "missing");
      expect_result_error(missing_opt, error_code::missing_key, "/missing",
                          "missing optional is still error");
      auto bad_opt = reflect::json::get<std::optional<int>>(doc, "s");
      expect_result_error(bad_opt, error_code::type_mismatch, "/s",
                          "optional wrong type");
      auto nested_opt =
          reflect::json::get<std::optional<std::vector<int>>>(doc, "arr");
      check(nested_opt.has_value() && nested_opt->has_value() &&
                (*nested_opt)->size() == 2,
            "optional vector");
      auto vector_optionals =
          reflect::json::get<std::vector<std::optional<int>>>(
              parse_dom("[1,null,2]"));
      check(vector_optionals.has_value() &&
                vector_optionals->size() == 3 &&
                !(*vector_optionals)[1].has_value() &&
                *(*vector_optionals)[2] == 2,
            "vector of optionals");
      auto scalar_opt = reflect::json::get<std::optional<int>>(parse_dom("7"));
      check(scalar_opt.has_value() && **scalar_opt == 7,
            "root optional");
    }};

// @test api.edge.dom.find_path_edges
[[maybe_unused]] static const registrar test_api_edge_find_path_edges{
    "api.edge.dom.find_path_edges", [] {
      const document doc = parse_dom(
          R"({"":{"":{"":1}},"a/b":{"m~n":[10,20]},"arr":[{"k":1}],"01":5,"neg":-1})");
      check(reflect::json::find_path(doc, "").has_value(), "empty root");
      check(reflect::json::find_path(doc.root(), "").has_value(),
            "value empty root");
      auto empty_one = reflect::json::find_path(doc, "/");
      check(empty_one.has_value() && empty_one->is_object(),
            "empty key segment");
      auto empty_two = reflect::json::find_path(doc, "//");
      check(empty_two.has_value() && empty_two->is_object(),
            "two empty segments");
      auto empty_three = reflect::json::find_path(doc, "///");
      check(empty_three.has_value(), "three empty segments");
      if (empty_three) {
        check_eq(empty_three->as_int64(), std::int64_t{1});
      }
      auto escaped = reflect::json::find_path(doc, "/a~1b/m~0n/1");
      check(escaped.has_value(), "escaped pointer");
      if (escaped) {
        check_eq(escaped->as_int64(), std::int64_t{20});
      }
      auto array = reflect::json::find_path(doc, "/arr/0/k");
      check(array.has_value() && array->as_int64() == 1, "array step");
      auto leading_zero = reflect::json::find_path(doc, "/arr/01");
      expect_result_error(leading_zero, error_code::invalid_pointer, "/arr/01",
                          "array leading zero");
      auto negative = reflect::json::find_path(doc, "/arr/-1");
      expect_result_error(negative, error_code::invalid_pointer, "/arr/-1",
                          "array negative index");
      auto non_number = reflect::json::find_path(doc, "/arr/x");
      expect_result_error(non_number, error_code::invalid_pointer, "/arr/x",
                          "array non number");
      auto overflow = reflect::json::find_path(
          doc, "/arr/999999999999999999999999999999999");
      expect_result_error(overflow, error_code::invalid_pointer,
                          "/arr/999999999999999999999999999999999",
                          "array index overflow");
      auto out_of_range = reflect::json::find_path(doc, "/arr/1");
      expect_result_error(out_of_range, error_code::out_of_range, "/arr/1",
                          "array out of range");
      auto numeric_key = reflect::json::find_path(doc, "/01");
      check(numeric_key.has_value() && numeric_key->as_int64() == 5,
            "numeric object key");
      auto scalar_step = reflect::json::find_path(doc, "/neg/x");
      expect_result_error(scalar_step, error_code::type_mismatch, "/neg/x",
                          "step into scalar");
      auto trailing_step = reflect::json::find_path(doc, "/arr/0/k/");
      expect_result_error(trailing_step, error_code::type_mismatch,
                          "/arr/0/k/", "trailing empty into scalar");
      auto missing = reflect::json::find_path(doc, "/missing");
      expect_result_error(missing, error_code::missing_key, "/missing",
                          "missing pointer key");
      if (!missing) {
        check(missing.error().message.find("missing") != std::string::npos,
              "missing pointer message");
      }
      auto no_slash = reflect::json::find_path(doc, "a/0");
      expect_result_error(no_slash, error_code::invalid_pointer, "a/0",
                          "pointer without slash");
      auto bad_escape = reflect::json::find_path(doc, "/a~2");
      expect_result_error(bad_escape, error_code::invalid_pointer, "/a~2",
                          "bad pointer escape");
      auto trailing_tilde = reflect::json::find_path(doc, "/a~");
      expect_result_error(trailing_tilde, error_code::invalid_pointer, "/a~",
                          "trailing tilde");
      auto document_overload = reflect::json::find_path(doc.root(), "/arr/0");
      check(document_overload.has_value(), "value pointer overload");
    }};

// @test api.edge.dom.find_path_invalid_root
[[maybe_unused]] static const registrar test_api_edge_find_path_invalid_root{
    "api.edge.dom.find_path_invalid_root", [] {
      const value invalid{};
      check(!invalid.valid(), "default DOM value invalid");
      check(invalid.failed(), "default DOM value failed");
      check(parse_dom("null").root().valid(), "parsed null root valid");
      check(!parse_dom("1").root()["missing"].valid(),
            "non-object key lookup invalid");
      check(!parse_dom("[1]").root()[5].valid(),
            "out-of-range lookup invalid");
      const document empty_doc;
      check(!empty_doc.root().valid(), "empty document root invalid");

      auto expect_invalid_root = [&](const auto& result,
                                     std::string_view pointer,
                                     std::string_view what) {
        if (result) {
          fail(std::string{what} + " unexpectedly succeeded");
        }
        const auto& error = result.error();
        if (error.code != error_code::missing_key ||
            error.message != "invalid root value" ||
            std::string_view{error.path} != pointer ||
            error.offset != 0 || error.line != 0 || error.column != 0) {
          fail(std::string{what} + " wrong error: got " +
               reflect::test::describe(error));
        }
      };

      for (const std::string_view pointer :
           {std::string_view{}, std::string_view{"/a"}}) {
        expect_invalid_root(reflect::json::find_path(invalid, pointer),
                            pointer, "invalid value find_path");
        expect_invalid_root(reflect::json::find_path(empty_doc, pointer),
                            pointer, "empty document find_path");
        expect_invalid_root(reflect::json::get_path<int>(invalid, pointer),
                            pointer, "invalid value get_path");
        expect_invalid_root(reflect::json::get_path<int>(empty_doc, pointer),
                            pointer, "empty document get_path");
      }

      const reflect::json::ondemand::value od_invalid{};
      const auto dom_error = reflect::json::get_path<int>(invalid, "");
      const auto od_error = od_invalid.get_path<int>("");
      check(!dom_error.has_value(), "DOM invalid root get_path fails");
      check(!od_error.has_value(), "on-demand invalid root get_path fails");
      if (!dom_error && !od_error) {
        check_eq(dom_error.error().code, od_error.error().code);
        check_eq(dom_error.error().message, od_error.error().message);
        check_eq(dom_error.error().path, od_error.error().path);
      }
    }};

// @test api.edge.numbers.negative_zero_unsigned
[[maybe_unused]] static const registrar test_api_edge_negative_zero_unsigned{
    "api.edge.numbers.negative_zero_unsigned", [] {
      const document doc = parse_dom("-0");
      check_eq(*reflect::json::get<std::uint64_t>(doc), std::uint64_t{0});
      check_eq(*reflect::json::get_path<std::uint64_t>(doc, ""),
               std::uint64_t{0});
      check_eq(*reflect::json::get<std::int64_t>(doc), std::int64_t{0});
      const auto negative =
          reflect::json::get<std::uint64_t>(parse_dom("-1"));
      expect_result_error(negative, error_code::out_of_range, "",
                          "DOM unsigned get rejects -1");
      if (!negative) {
        check_eq(negative.error().message,
                 std::string{"integer out of range"});
      }
      const auto fraction =
          reflect::json::get<std::uint64_t>(parse_dom("-0.0"));
      expect_result_error(fraction, error_code::type_mismatch, "",
                          "DOM unsigned get rejects -0.0");
      if (!fraction) {
        check_eq(fraction.error().message, std::string{"expected integer"});
      }
    }};

// @test api.edge.dom.get_path_typed
[[maybe_unused]] static const registrar test_api_edge_get_path_typed{
    "api.edge.dom.get_path_typed", [] {
      const document doc = parse_dom(
          R"({"user":{"name":"A","age":2,"scores":[3,4],)"
          R"("address":{"city":"C","zip":5}},"opt":null,"n":7,"b":true,)"
          R"("f":1.5})");
      auto user = reflect::json::get_path<edge_user>(doc, "/user");
      check(user.has_value(), "pointer struct");
      if (user) {
        check_eq(user->name, std::string{"A"});
        check_eq(user->scores.size(), std::size_t{2});
        check_eq(user->address.zip, 5);
      }
      auto scores = reflect::json::get_path<std::vector<int>>(doc, "/user/scores");
      check(scores.has_value() && scores->size() == 2, "pointer vector");
      auto opt = reflect::json::get_path<std::optional<int>>(doc, "/opt");
      check(opt.has_value() && !opt->has_value(), "pointer optional null");
      check_eq(reflect::json::get_path<int>(doc.root(), "/n").value_or(0), 7);
      check_eq(reflect::json::get_path<bool>(doc, "/b").value_or(false), true);
      check_eq(reflect::json::get_path<double>(doc, "/f").value_or(0.0), 1.5);
      auto root_conversion =
          reflect::json::get_path<int>(parse_dom("1"), "");
      check(root_conversion.has_value() && *root_conversion == 1,
            "empty pointer conversion");
      auto missing = reflect::json::get_path<int>(doc, "/nope");
      expect_result_error(missing, error_code::missing_key, "/nope",
                          "pointer missing");
      auto wrong = reflect::json::get_path<int>(doc, "/user/scores/0/x");
      expect_result_error(wrong, error_code::type_mismatch,
                          "/user/scores/0/x", "pointer scalar step");
      auto out_range = reflect::json::get_path<int>(doc, "/user/scores/5");
      expect_result_error(out_range, error_code::out_of_range,
                          "/user/scores/5", "pointer out of range");
      auto bad_pointer = reflect::json::get_path<int>(doc, "n");
      expect_result_error(bad_pointer, error_code::invalid_pointer, "n",
                          "pointer syntax error");
      auto vector_error = reflect::json::get_path<std::vector<int>>(
          parse_dom(R"({"a":[1,"x"]})"), "/a");
      check(!vector_error.has_value(), "vector conversion fails");
      if (vector_error) {
        check_eq(vector_error.error().code, error_code::type_mismatch);
        check_eq(vector_error.error().path, std::string{"/a/1"});
      }
    }};

// @test api.edge.dom.reflection_unknown_optional
[[maybe_unused]] static const registrar test_api_edge_reflection_extra{
    "api.edge.dom.reflection_unknown_optional", [] {
      auto address = reflect::json::parse<edge_address>(
          R"({"city":"X","zip":1,"country":"Y","extra":[1,2]})");
      check(address.has_value(), "unknown fields ignored");
      if (address) {
        check_eq(address->city, std::string{"X"});
        check_eq(address->zip, 1);
      }
      auto bag = reflect::json::parse<edge_bag>(
          R"({"items":[],"tags":["a"],"unknown":true})");
      check(bag.has_value(), "optional missing allowed");
      if (bag) {
        check(!bag->ratio.has_value(), "missing optional is nullopt");
        check_eq(bag->tags.size(), std::size_t{1});
      }
      auto bag_null = reflect::json::parse<edge_bag>(
          R"({"items":[],"ratio":null,"tags":[]})");
      check(bag_null.has_value() && !bag_null->ratio.has_value(),
            "null optional is nullopt");
      auto bag_value = reflect::json::parse<edge_bag>(
          R"({"items":[],"ratio":0.25,"tags":[]})");
      check(bag_value.has_value() && bag_value->ratio.has_value() &&
                *bag_value->ratio == 0.25,
            "present optional value");
      auto bools = reflect::json::parse<std::vector<bool>>("[true,false,true]");
      check(bools.has_value() && bools->size() == 3 && (*bools)[1] == false,
            "vector bool parse");
      check(reflect::json::get<std::vector<bool>>(parse_dom("[true]"))
                .value_or(std::vector<bool>{})
                .size() == 1,
            "vector bool get");
      auto bad_bag = reflect::json::parse<edge_bag>(
          R"({"items":[{"id":1,"label":"a"}],"ratio":"x","tags":[]})");
      expect_result_error(bad_bag, error_code::type_mismatch, "/ratio",
                          "optional wrong type path");
    }};

// @test api.edge.dom.reflection_ranges
[[maybe_unused]] static const registrar test_api_edge_reflection_ranges{
    "api.edge.dom.reflection_ranges", [] {
      check_eq(reflect::json::get<std::int8_t>(parse_dom("-128")).value_or(0),
               static_cast<std::int8_t>(-128));
      check_eq(reflect::json::get<std::int8_t>(parse_dom("127")).value_or(0),
               static_cast<std::int8_t>(127));
      expect_result_code(reflect::json::get<std::int8_t>(parse_dom("128")),
                         error_code::out_of_range, "int8 max");
      expect_result_code(reflect::json::get<std::int8_t>(parse_dom("-129")),
                         error_code::out_of_range, "int8 min");
      check_eq(reflect::json::get<std::uint8_t>(parse_dom("255")).value_or(0),
               static_cast<std::uint8_t>(255));
      expect_result_code(reflect::json::get<std::uint8_t>(parse_dom("256")),
                         error_code::out_of_range, "uint8 max");
      expect_result_code(reflect::json::get<std::uint8_t>(parse_dom("-1")),
                         error_code::out_of_range, "uint8 negative");
      check_eq(reflect::json::get<std::int16_t>(parse_dom("-32768")).value_or(0),
               static_cast<std::int16_t>(-32768));
      expect_result_code(reflect::json::get<std::int16_t>(parse_dom("32768")),
                         error_code::out_of_range, "int16 max");
      check_eq(reflect::json::get<std::uint16_t>(parse_dom("65535")).value_or(0),
               static_cast<std::uint16_t>(65535));
      expect_result_code(reflect::json::get<std::uint16_t>(parse_dom("65536")),
                         error_code::out_of_range, "uint16 max");
      check_eq(reflect::json::get<std::int32_t>(parse_dom("2147483647"))
                   .value_or(0),
               std::int32_t{2147483647});
      expect_result_code(
          reflect::json::get<std::int32_t>(parse_dom("2147483648")),
          error_code::out_of_range, "int32 max");
      check_eq(reflect::json::get<std::uint32_t>(parse_dom("4294967295"))
                   .value_or(0),
               std::uint32_t{4294967295U});
      expect_result_code(
          reflect::json::get<std::uint32_t>(parse_dom("4294967296")),
          error_code::out_of_range, "uint32 max");
      check_eq(reflect::json::get<std::int64_t>(
                   parse_dom("9223372036854775807")).value_or(0),
               std::int64_t{9223372036854775807LL});
      check_eq(reflect::json::get<std::int64_t>(
                   parse_dom("-9223372036854775808")).value_or(0),
               std::int64_t{-9223372036854775807LL - 1});
      check_eq(reflect::json::get<std::uint64_t>(
                   parse_dom("9223372036854775807")).value_or(0),
               std::uint64_t{9223372036854775807ULL});
      expect_result_code(reflect::json::get<std::int64_t>(parse_dom("1.0")),
                         error_code::type_mismatch, "float as int");
      expect_result_code(reflect::json::get<int>(parse_dom("true")),
                         error_code::type_mismatch, "bool as int");
      expect_result_code(reflect::json::get<bool>(parse_dom("1")),
                         error_code::type_mismatch, "int as bool");
      expect_result_code(reflect::json::get<int>(parse_dom("\"1\"")),
                         error_code::type_mismatch, "string as int");
      check_eq(reflect::json::get<double>(parse_dom("2")).value_or(0.0), 2.0);
      check_eq(reflect::json::get<float>(parse_dom("1.5")).value_or(0.0F),
               1.5F);
      const document keyed = parse_dom(R"({"v":128})");
      auto keyed_range = reflect::json::get<std::int8_t>(keyed, "v");
      expect_result_error(keyed_range, error_code::out_of_range, "/v",
                          "keyed range path");
    }};

// @test api.edge.dom.reflection_nested_paths
[[maybe_unused]] static const registrar test_api_edge_reflection_paths{
    "api.edge.dom.reflection_nested_paths", [] {
      auto items = reflect::json::parse<edge_bag>(
          R"({"items":[{"id":1,"label":"a"},{"id":"bad","label":"b"}],"ratio":null,"tags":[]})");
      check(!items.has_value(), "bad item id");
      if (!items) {
        check_eq(items.error().code, error_code::type_mismatch);
        check_eq(items.error().path, std::string{"/items/1/id"});
        check(items.error().message.find("field 'id'") != std::string::npos,
              "item field message");
      }
      auto slash = reflect::json::parse<edge_slash>("{\"x\":1}");
      expect_result_error(slash, error_code::missing_field, "/a~1b",
                          "escaped slash missing");
      if (!slash) {
        check_eq(slash.error().message,
                 std::string{"missing field 'a/b'"});
      }
      auto tilde = reflect::json::parse<edge_tilde>(R"({"a~b":"s"})");
      expect_result_error(tilde, error_code::type_mismatch, "/a~0b",
                          "escaped tilde type mismatch");
      if (!tilde) {
        check(tilde.error().message.find("field 'a~b'") !=
                  std::string::npos,
              "escaped tilde message");
      }
      auto top_missing = reflect::json::parse<edge_address>("{}");
      expect_result_error(top_missing, error_code::missing_field, "/city",
                          "top missing field");
      if (!top_missing) {
        check_eq(top_missing.error().message,
                 std::string{"missing field 'city'"});
      }
      auto nested_missing = reflect::json::parse<edge_user>(
          R"({"name":"A","age":1,"scores":[],"address":{}})");
      expect_result_error(nested_missing, error_code::missing_field,
                          "/address/city", "nested missing field");
      if (!nested_missing) {
        check_eq(nested_missing.error().message,
                 std::string{"field 'address': missing field 'city'"});
      }
      auto nested_zip = reflect::json::parse<edge_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})");
      expect_result_error(nested_zip, error_code::missing_field,
                          "/address/zip", "nested zip missing");
      auto not_object = reflect::json::parse<edge_address>("[]");
      expect_result_error(not_object, error_code::type_mismatch, "",
                          "struct from array");
      auto empty_item = reflect::json::parse<edge_bag>(
          R"({"items":[{}],"tags":[]})");
      expect_result_error(empty_item, error_code::missing_field,
                          "/items/0/id", "empty item path");
    }};

// @test api.edge.dom.from_value_and_document
[[maybe_unused]] static const registrar test_api_edge_from_value{
    "api.edge.dom.from_value_and_document", [] {
      const document doc = parse_dom(
          R"({"user":{"name":"A","age":1,"scores":[],"address":{"city":"C"}},"s":"x","n":4})");
      auto direct = reflect::engine::from_value<edge_address>(
          doc["user"]["address"]);
      expect_result_error(direct, error_code::missing_field, "/zip",
                          "from_value relative path");
      auto via_doc = reflect::engine::from_document<edge_address>(doc);
      expect_result_error(via_doc, error_code::missing_field, "/city",
                          "from_document relative path");
      auto good_doc = reflect::engine::from_document<edge_address>(
          parse_dom(R"({"city":"C","zip":2})"));
      check(good_doc.has_value() && good_doc->zip == 2, "from_document ok");
      auto good_value = reflect::engine::from_value<int>(doc["n"]);
      check(good_value.has_value() && *good_value == 4, "from_value scalar");
      auto bad_value = reflect::engine::from_value<int>(doc["s"]);
      expect_result_error(bad_value, error_code::type_mismatch, "",
                          "from_value scalar type mismatch");
      auto keyed = reflect::json::get<edge_address>(doc, "user");
      expect_result_error(keyed, error_code::missing_field, "/user/city",
                          "keyed get prepends user");
      auto pointed = reflect::json::get_path<edge_address>(doc, "/user");
      expect_result_error(pointed, error_code::missing_field, "/user/city",
                          "pointer get prepends user");
      auto pointed_zip =
          reflect::json::get_path<edge_address>(doc, "/user/address");
      expect_result_error(pointed_zip, error_code::missing_field,
                          "/user/address/zip",
                          "pointer get nested zip path");
      auto document_view = reflect::json::get<edge_address>(parse_dom(
          R"({"city":"C","zip":2})"));
      check(document_view.has_value(), "get document root");
      const document second = parse_dom(R"({"city":"D","zip":3})");
      auto value_view = reflect::json::get<edge_address>(second.root());
      check(value_view.has_value() && value_view->zip == 3,
            "get value root");
      auto to_doc = reflect::engine::to_document(edge_address{"T", 8});
      check_eq(to_doc["city"].as_string(), std::string_view{"T"});
      check_eq(to_doc["zip"].as_int64(), std::int64_t{8});
    }};

// @test api.edge.ondemand.get_matrix
[[maybe_unused]] static const registrar test_api_edge_ondemand_get{
    "api.edge.ondemand.get_matrix", [] {
      const std::string input =
          R"({"user":{"name":"Alice","scores":[1,2]},"age":30,"a/b":5})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "ondemand parse");
      if (!doc) {
        return;
      }
      check_eq(doc->get<int>("age").value_or(0), 30);
      check_eq(doc->root().get<std::string>("name").value_or(""),
               std::string{});
      check_eq(doc->root()["user"].get<std::string>("name").value_or(""),
               std::string{"Alice"});
      check_eq(doc->get_path<int>("/user/scores/1").value_or(0), 2);
      check_eq(doc->root().get_path<int>("/user/scores/0").value_or(0), 1);
      check_eq(doc->root()["age"].get<int>().value_or(0), 30);
      check_eq(doc->root()["age"].to<int>().value_or(0), 30);
      check_eq(doc->to<int>().has_value(), false);
      auto missing = doc->get<int>("missing");
      expect_result_error(missing, error_code::missing_key, "/missing",
                          "ondemand missing key");
      auto wrong = doc->get<int>("user");
      expect_result_error(wrong, error_code::type_mismatch, "/user",
                          "ondemand wrong type");
      auto non_object = doc->root()["age"].get<int>("x");
      expect_result_error(non_object, error_code::type_mismatch, "/x",
                          "ondemand scalar get keyed");
      auto pointer_missing = doc->get_path<int>("/user/nope");
      expect_result_error(pointer_missing, error_code::missing_key,
                          "/user/nope", "ondemand pointer missing");
      auto pointer_bad = doc->get_path<int>("age");
      expect_result_error(pointer_bad, error_code::invalid_pointer, "age",
                          "ondemand pointer syntax");
      auto pointer_range = doc->get_path<int>("/user/scores/9");
      expect_result_error(pointer_range, error_code::out_of_range,
                          "/user/scores/9", "ondemand pointer range");
      auto pointer_scalar = doc->get_path<int>("/age/x");
      expect_result_error(pointer_scalar, error_code::type_mismatch,
                          "/age/x", "ondemand pointer scalar");
      auto escaped = doc->root()["a/b"].get<int>();
      check(escaped.has_value() && *escaped == 5, "escaped member get");
      auto escaped_path = doc->get_path<int>("/a~1b");
      check(escaped_path.has_value() && *escaped_path == 5,
            "escaped pointer");
    }};

// @test api.edge.ondemand.value_getters
[[maybe_unused]] static const registrar test_api_edge_ondemand_getters{
    "api.edge.ondemand.value_getters", [] {
      const std::string input =
          R"({"s":"x\ny","i":-42,"f":1.5,"big":9223372036854775808,"huge":1e999,"b":true,"n":null})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "ondemand parse getters");
      if (!doc) {
        return;
      }
      auto text = doc->root()["s"].get_string();
      check(text.has_value() && *text == "x\ny", "get_string decoded");
      auto integer = doc->root()["i"].get_int64();
      check(integer.has_value() && *integer == -42, "get_int64");
      auto floating = doc->root()["f"].get_double();
      check(floating.has_value() && *floating == 1.5, "get_double");
      auto int_as_double = doc->root()["i"].get_double();
      check(int_as_double.has_value() && *int_as_double == -42.0,
            "int as double");
      auto big = doc->root()["big"].get_int64();
      expect_result_error(big, error_code::out_of_range, "",
                          "int64 overflow");
      if (big) {
        check(big.error().message.find("integer out of range") !=
                  std::string::npos,
              "out of range message");
      }
      auto huge = doc->root()["huge"].get_double();
      expect_result_code(huge, error_code::number_out_of_range,
                         "double overflow");
      auto fraction = doc->root()["f"].get_int64();
      expect_result_error(fraction, error_code::type_mismatch, "",
                          "float get_int64");
      if (!fraction) {
        check_eq(fraction.error().message, std::string{"expected integer"});
      }
      auto wrong_string = doc->root()["i"].get_string();
      expect_result_error(wrong_string, error_code::type_mismatch, "",
                          "int get_string");
      if (!wrong_string) {
        check_eq(wrong_string.error().message, std::string{"expected string"});
        check_eq(wrong_string.error().line, std::uint32_t{1});
      }
      auto wrong_double = doc->root()["b"].get_double();
      expect_result_error(wrong_double, error_code::type_mismatch, "",
                          "bool get_double");
      auto boolean = doc->root()["b"].as_bool();
      check_eq(boolean, true);
      check(doc->root()["n"].is_null(), "null trait");
      check(doc->root()["b"].is_bool(), "bool trait");
      check(doc->root()["i"].is_int64(), "int trait");
      check(doc->root()["f"].is_double(), "double trait");
      check(doc->root()["f"].is_number(), "number trait");
      check(doc->root()["s"].is_string(), "string trait");
      check_eq(doc->root()["s"].raw_string(), std::string_view{"x\\ny"});
      check_eq(doc->root()["s"].raw(), std::string_view{"\"x\\ny\""});
      auto escaped_doc = reflect::json::ondemand::parse("\"\\u0041\"");
      check(escaped_doc.has_value(), "escaped parse");
      if (escaped_doc) {
        check_eq(escaped_doc->root().get_string().value_or(""),
                 std::string{"A"});
        check_eq(escaped_doc->root().raw_string(), std::string_view{"\\u0041"});
      }
    }};

// @test api.edge.ondemand.at_pointers
[[maybe_unused]] static const registrar test_api_edge_ondemand_at{
    "api.edge.ondemand.at_pointers", [] {
      const std::string input =
          R"({"a/b":{"m~n":[10,20]},"01":"key","s":"x"})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "ondemand parse at");
      if (!doc) {
        return;
      }
      const auto root = doc->root();
      check(root.at("").valid(), "at empty pointer root");
      check_eq(root.at("/a~1b/m~0n/1").as_int64(), std::int64_t{20});
      check_eq(root.at("/a~1b/m~0n/0").as_int64(), std::int64_t{10});
      check_eq(root.at("/01").as_string(), std::string_view{"key"});
      check(root.at("/s").valid(), "at scalar");
      check(!root.at("s").valid(), "at invalid pointer fails");
      check(root.at("s").failed(), "at failed trait");
      check(!root.at("/missing").valid(), "at missing key fails");
      check(!root.at("/a~1b/m~0n/5").valid(), "at out of range fails");
      check(!root.at("/a~1b/m~0n/x").valid(), "at bad index fails");
      check(!root.at("/s/deeper").valid(), "at scalar step fails");
      check(!root.at("/a~2").valid(), "at bad escape fails");
      check(!root.at("/a~1b/m~0n/5").is_array(), "failed at not array");
      const auto doc_at = doc->at("/a~1b/m~0n/1");
      check(doc_at.valid(), "document at valid");
      if (doc_at.valid()) {
        check_eq(doc_at.as_int64(), std::int64_t{20});
      }
      auto owning = reflect::json::ondemand::parse_owning(std::string{input});
      check(owning.has_value(), "owning parse at");
      if (owning) {
        check_eq(owning->at("/a~1b/m~0n/0").as_int64(), std::int64_t{10});
        check(!owning->at("/nope").valid(), "owning at missing");
      }
    }};

// @test api.edge.ondemand.iteration_and_find
[[maybe_unused]] static const registrar test_api_edge_ondemand_iteration{
    "api.edge.ondemand.iteration_and_find", [] {
      const std::string input = R"({"a":1,"b":[2,3],"a":4})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "ondemand parse iteration");
      if (!doc) {
        return;
      }
      const auto root = doc->root();
      check_eq(root.size(), std::size_t{3});
      check(!root.empty(), "root not empty");
      check(root.contains("a"), "contains a");
      check(root.contains("b"), "contains b");
      check(!root.contains("c"), "missing c");
      check_eq(root.key_at(0), std::string_view{"a"});
      check_eq(root.key_at(1), std::string_view{"b"});
      check_eq(root.key_at(2), std::string_view{"a"});
      check_eq(root.key_at(3), std::string_view{});
      std::size_t member_count = 0;
      std::vector<std::string> keys;
      std::vector<std::int64_t> numbers;
      for (auto [key, item] : root.items()) {
        keys.emplace_back(key);
        if (item.is_number()) {
          numbers.push_back(item.as_int64());
        }
        ++member_count;
      }
      check_eq(member_count, std::size_t{3});
      check_eq(keys.size(), std::size_t{3});
      check_eq(keys[0], std::string{"a"});
      check_eq(keys[1], std::string{"b"});
      check_eq(keys[2], std::string{"a"});
      check_eq(numbers.size(), std::size_t{2});
      check_eq(numbers[0], std::int64_t{1});
      check_eq(numbers[1], std::int64_t{4});
      std::size_t element_count = 0;
      std::int64_t sum = 0;
      for (const auto element : root["b"].elements()) {
        sum += element.as_int64();
        ++element_count;
      }
      check_eq(element_count, std::size_t{2});
      check_eq(sum, std::int64_t{5});
      check_eq(root["b"][0].as_int64(), std::int64_t{2});
      check_eq(root["b"][1].as_int64(), std::int64_t{3});
      check(!root["b"][2].valid(), "array out of range invalid");
      check(!root["b"]["x"].valid(), "array string lookup invalid");
      check_eq(root.find("a").value().as_int64(), std::int64_t{4});
      check(!root.find("missing").has_value(), "find missing");
      std::size_t empty_members = 0;
      for (auto member : root["b"].members()) {
        static_cast<void>(member);
        ++empty_members;
      }
      check_eq(empty_members, std::size_t{0});
      check_eq(root["b"].key_at(0), std::string_view{});
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_doc = reflect::json::ondemand::parse(input, first);
      check(first_doc.has_value(), "first parse iteration");
      if (first_doc) {
        check_eq(first_doc->root()["a"].as_int64(), std::int64_t{1});
        check_eq(first_doc->root().find("a").value().as_int64(),
                 std::int64_t{1});
        check_eq(first_doc->root().key_at(2), std::string_view{"a"});
      }
    }};

// @test api.edge.ondemand.owning_behaviour
[[maybe_unused]] static const registrar test_api_edge_ondemand_owning{
    "api.edge.ondemand.owning_behaviour", [] {
      const std::string input =
          R"({"s":"\u00e9","a":[1,2],"o":{"k":"v"},"a":3})";
      parse_options options;
      options.duplicates = duplicate_keys::first_wins;
      options.max_depth = 8;
      auto owned =
          reflect::json::ondemand::parse_owning(input, options);
      check(owned.has_value(), "owning parse");
      if (!owned) {
        return;
      }
      check_eq(owned->input(), std::string_view{input});
      check_eq(owned->size(), input.size());
      check(!owned->empty(), "owning not empty");
      check_eq(owned->type(), kind::object);
      check(owned->contains("a"), "owning contains");
      check(!owned->contains("missing"), "owning missing");
      check_eq(owned->operator[]("a")[1].as_int64(), std::int64_t{2});
      check_eq(owned->at("/o/k").as_string(), std::string_view{"v"});
      check_eq(owned->get<std::vector<int>>("a").value_or(
                   std::vector<int>{}).size(),
               std::size_t{2});
      check_eq(owned->get_path<std::string>("/o/k").value_or(""),
               std::string{"v"});
      check_eq(owned->root().get<std::string>("s").value_or(""),
               std::string{"\xc3\xa9"});
      check_eq(owned->as_document().duplicate_policy(),
               duplicate_keys::first_wins);
      check(!owned->raw().empty(), "owning raw");
      auto root_to = owned->to<edge_bag>();
      expect_result_code(root_to, error_code::missing_field,
                         "owning root to wrong struct");
      reflect::json::ondemand::owning_document moved{std::move(*owned)};
      check_eq(moved.input(), std::string_view{input});
      check_eq(moved.get_path<std::string>("/o/k").value_or(""),
               std::string{"v"});
      check_eq(moved.root()["a"][0].as_int64(), std::int64_t{1});
      check_eq(moved.root()["a"][1].as_int64(), std::int64_t{2});
      auto error_path = moved.get_path<int>("/o/missing");
      expect_result_error(error_path, error_code::missing_key, "/o/missing",
                          "moved owning error path");
      reflect::json::ondemand::owning_document assigned;
      assigned = std::move(moved);
      check_eq(assigned.input(), std::string_view{input});
      check_eq(assigned.at("/s").as_string(), std::string_view{"\xc3\xa9"});
      check_eq(assigned.get<int>("a").has_value(), false);
      check_eq(assigned.root().size(), std::size_t{4});
    }};

// @test api.edge.ondemand.owning_errors
[[maybe_unused]] static const registrar test_api_edge_ondemand_owning_errors{
    "api.edge.ondemand.owning_errors", [] {
      auto empty = reflect::json::ondemand::parse_owning(std::string{});
      check(!empty.has_value(), "owning empty fails");
      if (!empty) {
        check_eq(empty.error().code, error_code::unexpected_eof);
        check_eq(empty.error().offset, std::size_t{0});
      }
      const std::string malformed = "{\n  \"a\": [1 2]\n}";
      auto bad = reflect::json::ondemand::parse_owning(std::string{malformed});
      check(!bad.has_value(), "owning malformed fails");
      if (!bad) {
        check_eq(bad.error().code, error_code::syntax);
        check_eq(bad.error().line, std::uint32_t{2});
        check_eq(bad.error().column, std::uint32_t{11});
        const std::string formatted =
            reflect::engine::format_error(malformed, bad.error());
        check(formatted.find("line 2, column 11") != std::string::npos,
              "owning error format line");
        check(formatted.find("^") != std::string::npos,
              "owning error format caret");
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto duplicate = reflect::json::ondemand::parse_owning(
          std::string{R"({"a":1,"a":2})"}, reject);
      check(!duplicate.has_value(), "owning duplicate reject");
      if (!duplicate) {
        expect_error_location(duplicate.error(), 7, error_code::duplicate_key,
                              1, 8, "owning duplicate location");
      }
      const std::string good = "{\n  \"a\": 1\n}";
      auto owned =
          reflect::json::ondemand::parse_owning(std::string{good});
      check(owned.has_value(), "owning good");
      if (owned) {
        auto missing = owned->get_path<int>("/missing");
        expect_result_error(missing, error_code::missing_key, "/missing",
                            "owning get_path missing");
        if (!missing) {
          const std::string formatted =
              reflect::engine::format_error(owned->input(), missing.error());
          check(formatted.find("line 1") != std::string::npos,
                "owning get error located");
          check(formatted.find("at /missing") != std::string::npos,
                "owning get error path");
        }
        auto conversion = owned->get<int>("a");
        check(conversion.has_value() && *conversion == 1,
              "owning keyed get");
        auto invalid = owned->get_path<int>("a");
        expect_result_error(invalid, error_code::invalid_pointer, "a",
                            "owning invalid pointer");
        auto scalar_step = owned->get_path<int>("/a/x");
        expect_result_error(scalar_step, error_code::type_mismatch, "/a/x",
                            "owning scalar step");
      }
    }};

// @test api.edge.ondemand.reflection_paths
[[maybe_unused]] static const registrar test_api_edge_ondemand_reflection{
    "api.edge.ondemand.reflection_paths", [] {
      auto missing = reflect::json::ondemand::parse<edge_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})");
      expect_result_error(missing, error_code::missing_field,
                          "/address/zip", "ondemand nested missing");
      if (!missing) {
        check_eq(missing.error().message,
                 std::string{"field 'address': missing field 'zip'"});
        check_eq(missing.error().line, std::uint32_t{1});
        check(missing.error().offset > 0, "ondemand missing offset");
      }
      auto bad_item = reflect::json::ondemand::parse<edge_bag>(
          R"({"items":[{"id":1,"label":"a"},{"id":"x","label":"b"}],"tags":[]})");
      expect_result_error(bad_item, error_code::type_mismatch,
                          "/items/1/id", "ondemand vector item error");
      auto bad_vector = reflect::json::ondemand::parse<edge_user>(
          R"({"name":"A","age":1,"scores":["x"],"address":{"city":"C","zip":2}})");
      expect_result_error(bad_vector, error_code::type_mismatch, "/scores/0",
                          "ondemand vector element error");
      if (!bad_vector) {
        check(bad_vector.error().message.find("field 'scores'") !=
                  std::string::npos,
              "ondemand field message");
      }
      auto unknown = reflect::json::ondemand::parse<edge_address>(
          R"({"city":"A","zip":2,"extra":true})");
      check(unknown.has_value() && unknown->zip == 2,
            "ondemand unknown fields ignored");
      auto optional_bag = reflect::json::ondemand::parse<edge_bag>(
          R"({"items":[],"tags":[]})");
      check(optional_bag.has_value() && !optional_bag->ratio.has_value(),
            "ondemand optional missing");
      auto escaped = reflect::json::ondemand::parse<edge_slash>("{\"x\":1}");
      expect_result_error(escaped, error_code::missing_field, "/a~1b",
                          "ondemand escaped field path");
      auto not_object = reflect::json::ondemand::parse<edge_address>("[]");
      expect_result_error(not_object, error_code::type_mismatch, "",
                          "ondemand struct not object");
      auto typed_options = reflect::json::ondemand::parse<edge_address>(
          R"({"city":"A","zip":2})", parse_options{.max_depth = 1});
      check(typed_options.has_value(), "ondemand typed options");
      auto typed_deep = reflect::json::ondemand::parse<edge_bag>(
          R"({"items":[],"tags":[]})", parse_options{.max_depth = 1});
      check(!typed_deep.has_value(), "ondemand typed depth rejects");
      if (!typed_deep) {
        check_eq(typed_deep.error().code, error_code::max_depth);
      }
    }};

// @test api.edge.ondemand.duplicates_lookup_methods
[[maybe_unused]] static const registrar test_api_edge_ondemand_duplicate_lookups{
    "api.edge.ondemand.duplicates_lookup_methods", [] {
      const std::string input =
          R"({"o":{"k":1,"k":2},"a":3,"a":4})";
      auto last = reflect::json::ondemand::parse(input);
      check(last.has_value(), "last parse");
      auto first_opts = parse_options{};
      first_opts.duplicates = duplicate_keys::first_wins;
      auto first = reflect::json::ondemand::parse(input, first_opts);
      check(first.has_value(), "first parse");
      if (last && first) {
        check_eq(last->get<int>("a").value_or(0), 4);
        check_eq(last->get_path<int>("/a").value_or(0), 4);
        check_eq(last->at("/a").as_int64(), std::int64_t{4});
        check_eq(last->root()["o"]["k"].as_int64(), std::int64_t{2});
        check_eq(last->get_path<int>("/o/k").value_or(0), 2);
        check_eq(first->get<int>("a").value_or(0), 3);
        check_eq(first->get_path<int>("/a").value_or(0), 3);
        check_eq(first->at("/a").as_int64(), std::int64_t{3});
        check_eq(first->root()["o"]["k"].as_int64(), std::int64_t{1});
        check_eq(first->get_path<int>("/o/k").value_or(0), 1);
        std::size_t count = 0;
        for (auto [key, item] : first->root()["o"].items()) {
          static_cast<void>(key);
          static_cast<void>(item);
          ++count;
        }
        check_eq(count, std::size_t{2});
      }
      auto owning_last =
          reflect::json::ondemand::parse_owning(std::string{input});
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto owning_reject = reflect::json::ondemand::parse_owning(
          std::string{input}, reject);
      check(owning_last.has_value(), "owning last parse");
      check(!owning_reject.has_value(), "owning reject parse");
      if (owning_last) {
        check_eq(owning_last->get<int>("a").value_or(0), 4);
        check_eq(owning_last->get_path<int>("/o/k").value_or(0), 2);
      }
    }};

// @test api.edge.serializer.defaults_and_designated
[[maybe_unused]] static const registrar test_api_edge_serializer_defaults{
    "api.edge.serializer.defaults_and_designated", [] {
      const write_options defaults;
      check_eq(defaults.pretty, false);
      check_eq(defaults.indent, std::size_t{2});
      check_eq(defaults.sort_keys, false);
      check_eq(defaults.escape_non_ascii, false);
      check_eq(defaults.trailing_newline, false);
      const document doc = parse_dom(R"({"b":1,"a":[2,3]})");
      check_eq(reflect::json::stringify(doc),
               std::string{R"({"b":1,"a":[2,3]})"});
      check_eq(reflect::json::stringify(doc.root()),
               std::string{R"({"b":1,"a":[2,3]})"});
      const std::string designated = reflect::json::stringify(
          doc, write_options{.pretty = false, .indent = 4,
                             .sort_keys = true, .escape_non_ascii = false,
                             .trailing_newline = false});
      check_eq(designated, std::string{R"({"a":[2,3],"b":1})"});
      const std::string pretty_designated = reflect::json::stringify(
          doc, write_options{.pretty = true, .indent = 1,
                             .sort_keys = true, .escape_non_ascii = true,
                             .trailing_newline = true});
      check_eq(pretty_designated,
               std::string{"{\n \"a\": [\n  2,\n  3\n ],\n \"b\": 1\n}\n"});
      check_eq(reflect::json::stringify(parse_dom("42")), std::string{"42"});
      check_eq(reflect::json::stringify(parse_dom("true")),
               std::string{"true"});
      check_eq(reflect::json::stringify(parse_dom("null")),
               std::string{"null"});
      std::string out = "stale";
      reflect::json::stringify_to(out, doc, write_options{.sort_keys = true});
      check_eq(out, std::string{R"({"a":[2,3],"b":1})"});
    }};

// @test api.edge.serializer.pretty_matrix
[[maybe_unused]] static const registrar test_api_edge_serializer_pretty{
    "api.edge.serializer.pretty_matrix", [] {
      const document nested =
          parse_dom(R"({"a":[1,{"b":[]}],"c":{}})");
      write_options options;
      options.pretty = true;
      check_eq(reflect::json::stringify(nested, options),
               std::string{"{\n  \"a\": [\n    1,\n    {\n      \"b\": []"
                           "\n    }\n  ],\n  \"c\": {}\n}"});
      options.indent = 3;
      check_eq(reflect::json::stringify(parse_dom(R"({"a":[1]})"), options),
               std::string{"{\n   \"a\": [\n      1\n   ]\n}"});
      options.indent = 0;
      check_eq(reflect::json::stringify(parse_dom(R"({"a":1})"), options),
               std::string{"{\n\"a\": 1\n}"});
      options.indent = 1;
      check_eq(reflect::json::stringify(parse_dom("[1,2]"), options),
               std::string{"[\n 1,\n 2\n]"});
      options.indent = 4;
      options.trailing_newline = true;
      check_eq(reflect::json::stringify(parse_dom("[]"), options),
               std::string{"[]\n"});
      check_eq(reflect::json::stringify(parse_dom("{}"), options),
               std::string{"{}\n"});
      check_eq(reflect::json::stringify(parse_dom("true"), options),
               std::string{"true\n"});
      check_eq(reflect::json::stringify(parse_dom(R"([[],{"a":[]}])"),
                                        options),
               std::string{"[\n    [],\n    {\n        \"a\": []\n    }\n]\n"});
      options.indent = 2;
      options.pretty = false;
      check_eq(reflect::json::stringify(parse_dom(R"({"a":[1]})"), options),
               std::string{"{\"a\":[1]}\n"});
    }};

// @test api.edge.serializer.sort_matrix
[[maybe_unused]] static const registrar test_api_edge_serializer_sort{
    "api.edge.serializer.sort_matrix", [] {
      const document doc = parse_dom(
          R"({"b":1,"a":{"z":2,"c":3},"B":4,"10":5,"2":6,"arr":[{"y":1,"x":2}]})");
      write_options options;
      options.sort_keys = true;
      check_eq(reflect::json::stringify(doc, options),
               std::string{"{\"10\":5,\"2\":6,\"B\":4,\"a\":{\"c\":3,\"z\":2},"
                           "\"arr\":[{\"x\":2,\"y\":1}],\"b\":1}"});
      options.pretty = true;
      options.indent = 2;
      check_eq(reflect::json::stringify(parse_dom(R"({"b":1,"a":2})"),
                                        options),
               std::string{"{\n  \"a\": 2,\n  \"b\": 1\n}"});
      check_eq(reflect::json::stringify(parse_dom(R"({"a":1,"B":2})"),
                                        options),
               std::string{"{\n  \"B\": 2,\n  \"a\": 1\n}"});
      reflect::engine::builder builder;
      const auto one = builder.make_int64(1);
      const auto two = builder.make_int64(2);
      const auto three = builder.make_int64(3);
      const std::uint32_t root = builder.make_object(
          std::vector<reflect::engine::builder::object_entry>{
              {"b", one}, {"a", two}, {"b", three}});
      const document duplicate_doc = builder.finish(root);
      options.pretty = false;
      check_eq(reflect::json::stringify(duplicate_doc, options),
               std::string{R"({"a":2,"b":1,"b":3})"});
      check_eq(reflect::json::stringify(duplicate_doc),
               std::string{R"({"b":1,"a":2,"b":3})"});
      options.escape_non_ascii = true;
      const document unicode =
          parse_dom(std::string{"{\"\xc3\xa9\":1,\"a\":\"\xc3\xa9\"}"});
      check_eq(reflect::json::stringify(unicode, options),
               std::string{"{\"a\":\"\\u00e9\",\"\\u00e9\":1}"});
    }};

// @test api.edge.serializer.escape_ascii_matrix
[[maybe_unused]] static const registrar test_api_edge_serializer_escape{
    "api.edge.serializer.escape_ascii_matrix", [] {
      reflect::engine::builder builder;
      const std::string mixed =
          "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\xc2\x80\x7f"
          "\n\t\"\\/";
      const auto index = builder.make_string(mixed);
      const document built = builder.finish(index);
      write_options options;
      check_eq(reflect::json::stringify(built, options),
               std::string{"\"A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\xc2\x80"
                           "\x7f\\n\\t\\\"\\\\/\""});
      options.escape_non_ascii = true;
      const std::string escaped =
          reflect::json::stringify(built, options);
      check_eq(escaped,
               std::string{"\"A\\u00e9\\u20ac\\ud83d\\ude00\\u0080\x7f"
                           "\\n\\t\\\"\\\\/\""});
      auto reparsed = reflect::json::parse(escaped);
      check(reparsed.has_value(), "ascii escaped parses");
      if (reparsed) {
        check_eq(reparsed->root().as_string(), std::string_view{mixed});
      }
      const document controls = parse_dom(
          R"("\u0000\u0001\b\f\n\r\t\u001f")");
      check_eq(reflect::json::stringify(controls, options),
               std::string{"\"\\u0000\\u0001\\b\\f\\n\\r\\t\\u001f\""});
      check_eq(reflect::json::stringify(controls),
               std::string{"\"\\u0000\\u0001\\b\\f\\n\\r\\t"
                           "\\u001f\""});
      auto control_roundtrip = reflect::json::parse(
          reflect::json::stringify(controls));
      check(control_roundtrip.has_value(), "control output reparses");
      if (control_roundtrip) {
        check_eq(control_roundtrip->root().as_string(),
                 std::string_view{"\x00\x01\b\f\n\r\t\x1f", 8});
      }
      reflect::engine::builder invalid_builder;
      const auto invalid =
          invalid_builder.make_string(std::string_view{"x\xffy", 3});
      const document invalid_doc = invalid_builder.finish(invalid);
      const std::string invalid_text =
          reflect::json::stringify(invalid_doc, options);
      check_eq(invalid_text, std::string{"\"x\\u00ffy\""});
      check(reflect::json::parse(invalid_text).has_value(),
            "escaped invalid byte is valid JSON");
      const document u0080 =
          parse_dom(std::string{"\"\xc2\x80\""});
      check_eq(reflect::json::stringify(u0080, options),
               std::string{"\"\\u0080\""});
      check_eq(reflect::json::stringify(parse_dom(R"("a\/b")")),
               std::string{"\"a/b\""});
    }};

// @test api.edge.serializer.stringify_to_reuse
[[maybe_unused]] static const registrar test_api_edge_stringify_to{
    "api.edge.serializer.stringify_to_reuse", [] {
      const document big = parse_dom(
          R"({"a":[1,2,3,4],"b":"long string value","c":{"d":true}})");
      const document small = parse_dom(R"({"x":1})");
      std::string buffer = "previous contents";
      reflect::json::stringify_to(buffer, big);
      check_eq(buffer, reflect::json::stringify(big));
      check(buffer.size() > 20, "big output written");
      reflect::json::stringify_to(buffer, small);
      check_eq(buffer, std::string{R"({"x":1})"});
      check_eq(buffer.size(), std::size_t{7});
      reflect::json::stringify_to(buffer, small.root(),
                                  write_options{.sort_keys = true});
      check_eq(buffer, std::string{R"({"x":1})"});
      const edge_address address{"City", 123};
      reflect::json::stringify_to(buffer, address);
      check_eq(buffer, std::string{R"({"city":"City","zip":123})"});
      reflect::json::stringify_to(
          buffer, address,
          write_options{.pretty = true, .indent = 2,
                        .sort_keys = true, .trailing_newline = true});
      check_eq(buffer,
               std::string{"{\n  \"city\": \"City\",\n  \"zip\": 123\n}\n"});
      reflect::json::stringify_to(buffer, parse_dom("null"));
      check_eq(buffer, std::string{"null"});
      reflect::json::stringify_to(buffer, parse_dom("null"),
                                  write_options{.trailing_newline = true});
      check_eq(buffer, std::string{"null\n"});
      std::string untouched = "keep";
      reflect::json::stringify_to(untouched, edge_address{"X", 1});
      check_eq(untouched, std::string{R"({"city":"X","zip":1})"});
    }};

// @test api.edge.serializer.typed_roundtrip
[[maybe_unused]] static const registrar test_api_edge_serializer_typed{
    "api.edge.serializer.typed_roundtrip", [] {
      edge_bag bag;
      bag.items = {edge_item{1, "one"}, edge_item{2, "two"}};
      bag.ratio = 0.5;
      bag.tags = {"a", "b"};
      write_options options;
      options.sort_keys = true;
      const std::string text = reflect::json::stringify(bag, options);
      check_eq(text,
               std::string{"{\"items\":[{\"id\":1,\"label\":\"one\"},"
                           "{\"id\":2,\"label\":\"two\"}],\"ratio\":0.5,"
                           "\"tags\":[\"a\",\"b\"]}"});
      auto parsed = reflect::json::parse<edge_bag>(text);
      check(parsed.has_value(), "typed roundtrip parses");
      if (parsed) {
        check_eq(parsed->items.size(), std::size_t{2});
        check_eq(parsed->items[1].label, std::string{"two"});
        check(parsed->ratio.has_value() && *parsed->ratio == 0.5,
              "typed optional roundtrip");
        check_eq(parsed->tags.size(), std::size_t{2});
      }
      edge_bag no_ratio;
      no_ratio.tags = {"only"};
      check_eq(reflect::json::stringify(no_ratio),
               std::string{R"({"items":[],"ratio":null,"tags":["only"]})"});
      std::string out = "old";
      reflect::json::stringify_to(out, bag, options);
      check_eq(out, text);
      options.pretty = true;
      const std::string pretty = reflect::json::stringify(bag, options);
      auto reparsed = reflect::json::parse(pretty);
      check(reparsed.has_value(), "pretty typed parses");
      check_eq(reflect::json::stringify(reparsed->root(), options), pretty);
      edge_address address{"A", 2};
      check_eq(reflect::json::stringify(address),
               std::string{R"({"city":"A","zip":2})"});
      std::string typed_out;
      reflect::json::stringify_to(typed_out, address,
                                  write_options{.pretty = true});
      check_eq(typed_out,
               std::string{"{\n  \"city\": \"A\",\n  \"zip\": 2\n}"});
    }};

// @test api.edge.serializer.builder_values
[[maybe_unused]] static const registrar test_api_edge_serializer_builder{
    "api.edge.serializer.builder_values", [] {
      reflect::engine::builder builder;
      const auto null_index = builder.make_null();
      const auto bool_index = builder.make_bool(true);
      const auto int_index = builder.make_int64(-7);
      const auto double_index = builder.make_double(1.5);
      const auto string_index = builder.make_string("a\"b\n");
      const auto array_index = builder.make_array(
          std::vector<std::uint32_t>{null_index, bool_index, int_index});
      const auto object_index = builder.make_object(
          std::vector<reflect::engine::builder::object_entry>{
              {"double", double_index}, {"string", string_index},
              {"array", array_index}});
      const document doc = builder.finish(object_index);
      check_eq(doc.node_count(), std::size_t{8});
      check_eq(reflect::json::stringify(doc),
               std::string{"{\"double\":1.5,\"string\":\"a\\\"b\\n\","
                           "\"array\":[null,true,-7]}"});
      check_eq(reflect::json::stringify(doc["string"]),
               std::string{"\"a\\\"b\\n\""});
      check_eq(reflect::json::stringify(doc["array"][1]),
               std::string{"true"});
      check_eq(reflect::json::stringify(doc["double"]),
               std::string{"1.5"});
      const document scalar = builder.finish(null_index);
      check_eq(reflect::json::stringify(scalar), std::string{"null"});
      check_eq(reflect::json::stringify(doc, write_options{.sort_keys = true}),
               std::string{"{\"array\":[null,true,-7],\"double\":1.5,"
                           "\"string\":\"a\\\"b\\n\"}"});
    }};

// @test api.edge.clean_namespace_api
[[maybe_unused]] static const registrar test_api_edge_clean_namespace{
    "api.edge.clean_namespace_api", [] {
      const reflect::json::clean::pretty_options pretty_options{
          .indent = 4, .sort_keys = true, .trailing_newline = true};
      auto formatted = reflect::json::clean::pretty(
          R"({"b":1,"a":2})", pretty_options);
      check(formatted.has_value(), "clean pretty options");
      if (formatted) {
        check_eq(*formatted,
                 std::string{"{\n    \"a\": 2,\n    \"b\": 1\n}\n"});
      }
      const reflect::json::clean::canonical_options canonical_options{
          .duplicates = duplicate_keys::first_wins, .ascii_only = true};
      auto canonical = reflect::json::clean::canonical(
          std::string{"{\"\xc3\xa9\":1,\"\xc3\xa9\":2}"}, canonical_options);
      check(canonical.has_value(), "clean canonical options");
      if (canonical) {
        check_eq(*canonical, std::string{"{\"\\u00e9\":1}"});
      }
      const reflect::json::clean::merge_options merge_opts{
          .policy = conflict_policy::prefer_left, .concat_arrays = false};
      auto merged = reflect::json::clean::merge(
          R"({"a":1})", R"({"a":2})", merge_opts);
      check(merged.has_value() && *merged == R"({"a":1})",
            "clean merge options");
      const reflect::json::clean::prune_options prune_opts{
          .remove_nulls = false, .remove_empty_arrays = true,
          .remove_empty_objects = true};
      auto pruned = reflect::json::clean::prune(
          R"({"a":null,"b":[]})", prune_opts);
      check(pruned.has_value() && *pruned == R"({"a":null})",
            "clean prune options");
      auto digest = reflect::json::clean::fingerprint(R"({"a":1})");
      check(digest.has_value(), "clean fingerprint");
      if (digest) {
        check_eq(digest->hex().size(), std::size_t{16});
        check_eq(digest->hex(), std::string{"9c3e82dd6fcae8b1"});
      }
      const reflect::json::clean::digest zero;
      check_eq(zero.hex(), std::string{"0000000000000000"});
      auto shape = reflect::json::clean::shape(R"({"a":[1,2]})");
      check(shape.has_value(), "clean shape");
      if (shape) {
        check(shape->find("\"type\":\"object\"") != std::string::npos,
              "shape object output");
      }
      auto failure = reflect::json::clean::minify("{\n  \"a\": [1,]\n}");
      check(!failure.has_value(), "clean failure");
      if (!failure) {
        check_eq(failure.error().code, error_code::syntax);
        check_eq(failure.error().line, std::uint32_t{2});
        check_eq(failure.error().column, std::uint32_t{11});
        const std::string diagnostic = reflect::engine::format_error(
            "{\n  \"a\": [1,]\n}", failure.error());
        check(diagnostic.find("line 2, column 11") != std::string::npos,
              "clean diagnostic location");
      }
    }};

// @test api.edge.error_format_integration
[[maybe_unused]] static const registrar test_api_edge_format_integration{
    "api.edge.error_format_integration", [] {
      const std::string malformed = "{\n  \"a\": [1,]\n}";
      const std::size_t bad = malformed.find(']');
      auto dom = reflect::json::parse(malformed);
      check(!dom.has_value(), "dom malformed");
      if (!dom) {
        const std::string text =
            reflect::engine::format_error(malformed, dom.error());
        check(text.find("line 2, column 11 (byte 12)") != std::string::npos,
              "dom formatted location");
        check(text.find("expected value") != std::string::npos,
              "dom formatted message");
        check(text.find("\n    \"a\": [1,]\n") != std::string::npos,
              "dom formatted snippet");
        check_eq(caret_position(text),
                 bad - malformed.find('\n', 0) - 1);
      }
      auto od = reflect::json::ondemand::parse(malformed);
      check(!od.has_value(), "ondemand malformed");
      if (!od) {
        check_eq(od.error().line, std::uint32_t{2});
        check_eq(od.error().column, std::uint32_t{11});
        const std::string text =
            reflect::engine::format_error(malformed, od.error());
        check(text.find("line 2, column 11") != std::string::npos,
              "ondemand formatted location");
        check(text.find("^") != std::string::npos,
              "ondemand formatted caret");
      }
      const std::string input =
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})";
      auto dom_typed = reflect::json::parse<edge_user>(input);
      check(!dom_typed.has_value(), "dom typed missing");
      if (!dom_typed) {
        check_eq(dom_typed.error().path, std::string{"/address/zip"});
        const std::string text =
            reflect::engine::format_error(input, dom_typed.error());
        check(text.find("missing field 'zip'") != std::string::npos,
              "dom typed message");
        check(text.find(" at /address/zip") != std::string::npos,
              "dom typed path suffix");
        check(text.find("byte 0:") != std::string::npos,
              "dom typed fallback prefix");
      }
      auto od_typed = reflect::json::ondemand::parse<edge_user>(input);
      check(!od_typed.has_value(), "ondemand typed missing");
      if (!od_typed) {
        check_eq(od_typed.error().line, std::uint32_t{1});
        const std::string text =
            reflect::engine::format_error(input, od_typed.error());
        check(text.find("line 1, column ") != std::string::npos,
              "ondemand typed located");
        check(text.find(" at /address/zip") != std::string::npos,
              "ondemand typed path suffix");
        check(text.find("missing field 'zip'") != std::string::npos,
              "ondemand typed message");
      }
    }};

// @test api.edge.parser.combined_options
[[maybe_unused]] static const registrar test_api_edge_combined_options{
    "api.edge.parser.combined_options", [] {
      parse_options options;
      options.max_depth = 16;
      options.allow_trailing = true;
      options.validate_utf8 = false;
      options.duplicates = duplicate_keys::first_wins;
      const std::string input =
          "{\"a\":1,\"a\":2,\"s\":\"\xff\"} trailing";
      const document dom = parse_dom(input, options);
      check_eq(dom.root()["a"].as_int64(), std::int64_t{1});
      check_eq(dom.root()["s"].as_string(), std::string_view{"\xff"});
      check_eq(dom.root().size(), std::size_t{2});
      auto od = reflect::json::ondemand::parse(input, options);
      check(od.has_value(), "combined ondemand");
      if (od) {
        check_eq(od->root()["a"].as_int64(), std::int64_t{1});
        check_eq(od->duplicate_policy(), duplicate_keys::first_wins);
        check_eq(od->token_count(), std::size_t{7});
      }
      auto owning =
          reflect::json::ondemand::parse_owning(std::string{input}, options);
      check(owning.has_value(), "combined owning");
      if (owning) {
        check_eq(owning->get<int>("a").value_or(0), 1);
        check_eq(owning->root()["s"].as_string(),
                 std::string_view{"\xff"});
      }
      auto scanner = reflect::json::scanner::build(input, options);
      check(scanner.has_value(), "combined scanner");
      if (scanner) {
        check_eq(scanner->size(), std::size_t{7});
      }
      auto typed =
          reflect::json::ondemand::parse<std::vector<int>>("[1,2] x", options);
      check(typed.has_value() && typed->size() == 2, "combined typed");
      parse_options reject = options;
      reject.duplicates = duplicate_keys::reject;
      expect_dom_failure(input, reject, 7, error_code::duplicate_key,
                         "combined reject dom");
      expect_od_failure(input, reject, 7, error_code::duplicate_key,
                        "combined reject ondemand");
      parse_options strict = options;
      strict.allow_trailing = false;
      expect_dom_failure(input, strict, input.size() - 8,
                         error_code::trailing_data, "combined strict trailing");
    }};

// @test api.edge.clean_pipeline_with_api
[[maybe_unused]] static const registrar test_api_edge_clean_with_api{
    "api.edge.clean_pipeline_with_api", [] {
      const std::string input =
          R"({ "users" : [ { "name" : "A" , "scores" : [ ] } , )"
          R"({ "name" : "B" , "scores" : [ 1 , 2 ] } ] , "meta" : null })";
      auto pruned_result = reflect::json::clean::prune(input);
      check(pruned_result.has_value(), "prune succeeds");
      if (!pruned_result) {
        return;
      }
      const std::string pruned = *pruned_result;
      check_eq(pruned,
               std::string{"{\"users\":[{\"name\":\"A\"},{\"name\":\"B\","
                           "\"scores\":[1,2]}]}"});
      const std::string canonical =
          *reflect::json::clean::canonical(pruned);
      const std::string pretty = *reflect::json::clean::pretty(
          canonical, reflect::json::clean::pretty_options{
                         .indent = 2, .sort_keys = true,
                         .trailing_newline = true});
      check(pretty.find("\"meta\"") == std::string::npos,
            "pruned meta removed");
      check(pretty.find("\"users\"") != std::string::npos,
            "users kept");
      check_eq(pretty.back(), '\n');
      auto dom = reflect::json::parse(pretty);
      check(dom.has_value(), "clean pretty output parses");
      if (dom) {
        check_eq((*dom)["users"][0]["name"].as_string(),
                 std::string_view{"A"});
        check_eq((*dom)["users"][1]["scores"][1].as_int64(),
                 std::int64_t{2});
      }
      auto od = reflect::json::ondemand::parse(pruned);
      check(od.has_value(), "clean minify output parses ondemand");
      if (od) {
        check_eq(od->get_path<std::string>("/users/1/name").value_or(""),
                 std::string{"B"});
      }
      write_options write;
      write.pretty = true;
      write.sort_keys = true;
      write.trailing_newline = true;
      const std::string serialized = reflect::json::stringify(*dom, write);
      check_eq(serialized, pretty);
      check_eq(reflect::json::clean::fingerprint(pruned)->value,
               reflect::json::clean::fingerprint(serialized)->value);
      const std::string merged = *reflect::json::clean::merge(
          R"({"a":{"x":1},"b":null})", R"({"a":{"y":2},"c":[1,2]})");
      check_eq(merged,
               std::string{"{\"a\":{\"x\":1,\"y\":2},\"b\":null,\"c\":[1,2]}"});
      const std::string shaped =
          *reflect::json::clean::shape(pruned);
      check(reflect::json::parse(shaped).has_value(),
            "shape output parses through api");
      check_eq((*reflect::json::clean::minify(pretty)),
               std::string{"{\"users\":[{\"name\":\"A\"},{\"name\":\"B\","
                           "\"scores\":[1,2]}]}"});
    }};

// @test api.edge.ondemand.options_error_locations
[[maybe_unused]] static const registrar test_api_edge_ondemand_options_errors{
    "api.edge.ondemand.options_error_locations", [] {
      const std::string malformed = "{\n  \"a\": [1,]\n}";
      expect_od_failure(malformed, {}, malformed.find(']'),
                        error_code::syntax, "ondemand located error");
      parse_options options;
      options.max_depth = 2;
      auto deep = reflect::json::ondemand::parse(malformed, options);
      check(!deep.has_value(), "ondemand shallow limit");
      if (!deep) {
        check_eq(deep.error().code, error_code::syntax);
        check_eq(deep.error().line, std::uint32_t{2});
      }
      auto ok = reflect::json::ondemand::parse("[[1]]", options);
      check(ok.has_value(), "ondemand depth two ok");
      if (ok) {
        check_eq(ok->get_path<int>("/0/0").value_or(0), 1);
      }
      auto first_opts = parse_options{};
      first_opts.duplicates = duplicate_keys::first_wins;
      const std::string dup = "{\n  \"k\": 1,\n  \"k\": 2\n}";
      auto first = reflect::json::ondemand::parse(dup, first_opts);
      check(first.has_value(), "first wins duplicate parse");
      if (first) {
        check_eq(first->get<int>("k").value_or(0), 1);
        check_eq(first->get_path<int>("/k").value_or(0), 1);
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto rejected = reflect::json::ondemand::parse(dup, reject);
      check(!rejected.has_value(), "reject duplicate parse");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::duplicate_key);
        check_eq(rejected.error().line, std::uint32_t{3});
        check_eq(rejected.error().column, std::uint32_t{3});
      }
    }};

}  // namespace
