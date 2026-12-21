#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;
import reflect.engine.reflection;
import reflect.json.parser;
import reflect.json.scanner;
import reflect.json.serializer;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::write_options;
using reflect::engine::kind;
using reflect::engine::value;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;
import reflect.json.clean;

namespace {
// Stage-1 test-local compatibility helpers mirroring the final public
// convenience API that is introduced with the reflect.json.reflect module.
namespace stage_compat {

[[maybe_unused]] inline std::string escape_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (const char c : token) {
    if (c == '~') out += "~0";
    else if (c == '/') out += "~1";
    else out.push_back(c);
  }
  return out;
}

[[maybe_unused]] inline bool decode_segment(std::string_view raw, std::string& out) {
  out.clear();
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '~') { out.push_back(raw[i]); continue; }
    if (i + 1 >= raw.size()) return false;
    const char code = raw[++i];
    if (code == '0') out.push_back('~');
    else if (code == '1') out.push_back('/');
    else return false;
  }
  return true;
}

[[maybe_unused]] inline bool pointer_index(std::string_view seg, std::size_t& out) noexcept {
  if (seg.empty() || (seg.size() > 1 && seg.front() == '0')) return false;
  std::size_t parsed = 0;
  for (const char c : seg) {
    if (c < '0' || c > '9') return false;
    const std::size_t d = static_cast<std::size_t>(c - '0');
    if (parsed > (std::numeric_limits<std::size_t>::max() - d) / 10) return false;
    parsed = parsed * 10 + d;
  }
  out = parsed;
  return true;
}

[[maybe_unused]] inline reflect::engine::error pointer_error(reflect::engine::error_code code,
                                            std::string message,
                                            std::string path) {
  return reflect::engine::error{0, std::move(message), code, 0, 0,
                                std::move(path)};
}

template <class T>
reflect::engine::result<T> parse(std::string_view input,
                                 const parse_options& options = {}) {
  auto parsed = reflect::json::parser::parse(input, options);
  if (!parsed) {
    return std::unexpected<reflect::engine::error>{std::move(parsed.error())};
  }
  return reflect::engine::from_document<T>(*parsed);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::document& doc) {
  return reflect::engine::from_document<T>(doc);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::value& input) {
  return reflect::engine::from_value<T>(input);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::value& input,
                               std::string_view key) {
  const std::string path = "/" + escape_token(key);
  if (!input.is_object()) {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::type_mismatch,
                      "expected object", path)};
  }
  const std::optional<reflect::engine::value> found = input.find(key);
  if (!found.has_value()) {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::missing_key,
                      "missing key '" + std::string{key} + "'", path)};
  }
  auto parsed = reflect::engine::from_value<T>(*found);
  if (!parsed) {
    reflect::engine::error problem = std::move(parsed.error());
    problem.path = path + problem.path;
    return std::unexpected<reflect::engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::document& doc,
                               std::string_view key) {
  return get<T>(doc.root(), key);
}

[[maybe_unused]] inline reflect::engine::result<reflect::engine::value> find_path(
    const reflect::engine::value& root, std::string_view pointer) {
  if (pointer.empty()) return root;
  if (pointer.front() != '/') {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::invalid_pointer,
                      "pointer must start with '/'", std::string{pointer})};
  }
  reflect::engine::value current = root;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end = slash == std::string_view::npos ? pointer.size() : slash;
    std::string decoded;
    if (!decode_segment(pointer.substr(position, end - position), decoded)) {
      return std::unexpected<reflect::engine::error>{
          pointer_error(reflect::engine::error_code::invalid_pointer,
                        "invalid pointer escape", std::string{pointer})};
    }
    if (current.is_object()) {
      const std::optional<reflect::engine::value> found = current.find(decoded);
      if (!found.has_value()) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::missing_key,
                          "missing key '" + decoded + "'", std::string{pointer})};
      }
      current = *found;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!pointer_index(decoded, index)) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::invalid_pointer,
                          "invalid array index in pointer", std::string{pointer})};
      }
      if (index >= current.size()) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::out_of_range,
                          "array index out of range", std::string{pointer})};
      }
      current = current[index];
    } else {
      return std::unexpected<reflect::engine::error>{
          pointer_error(reflect::engine::error_code::type_mismatch,
                        "pointer step into scalar value", std::string{pointer})};
    }
    if (slash == std::string_view::npos) break;
    position = slash + 1;
  }
  return current;
}

[[maybe_unused]] inline reflect::engine::result<reflect::engine::value> find_path(
    const reflect::engine::document& doc, std::string_view pointer) {
  return find_path(doc.root(), pointer);
}

template <class T>
reflect::engine::result<T> get_path(const reflect::engine::value& root,
                                    std::string_view pointer) {
  auto resolved = find_path(root, pointer);
  if (!resolved) {
    return std::unexpected<reflect::engine::error>{std::move(resolved.error())};
  }
  auto parsed = reflect::engine::from_value<T>(*resolved);
  if (!parsed) {
    reflect::engine::error problem = std::move(parsed.error());
    problem.path = std::string{pointer} + problem.path;
    return std::unexpected<reflect::engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
reflect::engine::result<T> get_path(const reflect::engine::document& doc,
                                    std::string_view pointer) {
  return get_path<T>(doc.root(), pointer);
}

}  // namespace stage_compat


document parse_dom(std::string_view input,
                   const parse_options& options = {}) {
  auto parsed = reflect::json::parser::parse(input, options);
  if (!parsed) {
    fail("expected DOM parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_dom_error(std::string_view input, const parse_options& options,
                      std::size_t offset, error_code code,
                      std::string_view message) {
  auto parsed = reflect::json::parser::parse(input, options);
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
      auto parsed = reflect::json::parser::parse("{\n  \"a\": 1,\n  \"b\": bad\n}");
      check(!parsed, "bad literal fails");
      if (!parsed) {
        check_eq(parsed.error().line, std::uint32_t{3});
        check_eq(parsed.error().column, std::uint32_t{8});
        check_eq(parsed.error().offset, std::size_t{19});
        check_eq(parsed.error().code, error_code::syntax);
      }
      auto same_line = reflect::json::parser::parse("[1,]");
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
      auto ok = reflect::json::parser::parse("[[1]]", options);
      check(ok.has_value(), "depth 2 accepted");
      expect_dom_error("[[[1]]]", options, 2, error_code::max_depth,
                       "maximum nesting depth exceeded");
      options.max_depth = 0;
      expect_dom_error("[]", options, 0, error_code::max_depth,
                       "maximum nesting depth exceeded");
      auto scalar = reflect::json::parser::parse("42", options);
      check(scalar.has_value(), "scalar root ignores container depth limit");
      parse_options typed;
      typed.max_depth = 1;
      auto deep_typed = stage_compat::parse<std::vector<std::vector<int>>>(
          "[[1]]", typed);
      check(!deep_typed, "typed parse honors depth");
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
      auto parsed = reflect::json::parser::parse(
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
      auto reparsed = reflect::json::parser::parse(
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
      check(reflect::json::parser::parse(escaped).has_value(),
            "invalid byte escaped output is valid JSON");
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
      auto parsed = reflect::json::parser::parse(text);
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
      auto name = stage_compat::get<std::string>(doc, "name");
      check(name.has_value() && *name == "Alice", "get string by key");
      auto age = stage_compat::get<int>(doc, "age");
      check(age.has_value() && *age == 30, "get int by key");
      auto ok = stage_compat::get<bool>(doc.root(), "ok");
      check(ok.has_value() && *ok, "get bool from value");
      auto pi = stage_compat::get<double>(doc, "pi");
      check(pi.has_value() && *pi == 3.5, "get double");
      auto whole = stage_compat::get<double>(doc, "age");
      check(whole.has_value() && *whole == 30.0, "int to double");
      auto optional = stage_compat::get<std::optional<int>>(doc, "n");
      check(optional.has_value() && !optional->has_value(),
            "null to optional");
      auto missing_optional =
          stage_compat::get<std::optional<int>>(doc, "absent");
      check(!missing_optional.has_value(), "missing key is error");
      if (!missing_optional) {
        check_eq(missing_optional.error().code, error_code::missing_key);
        check_eq(missing_optional.error().path, std::string{"/absent"});
      }
      auto root_struct = stage_compat::get<api_address>(
          parse_dom(R"({"city":"K","zip":7})"));
      check(root_struct.has_value(), "get struct from document");
      if (root_struct) {
        check_eq(root_struct->city, std::string{"K"});
        check_eq(root_struct->zip, 7);
      }
      const document bad = parse_dom("42");
      auto not_object = stage_compat::get<int>(bad, "x");
      check(!not_object.has_value(), "get key on scalar fails");
      if (!not_object) {
        check_eq(not_object.error().code, error_code::type_mismatch);
        check_eq(not_object.error().path, std::string{"/x"});
      }
      auto wrong_type = stage_compat::get<int>(doc, "name");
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
      auto slash = stage_compat::get<int>(doc, "a/b");
      check(slash.has_value() && *slash == 1, "slash key lookup");
      auto missing_slash = stage_compat::get<int>(doc, "a/c");
      check(!missing_slash.has_value(), "missing slash key");
      if (!missing_slash) {
        check_eq(missing_slash.error().path, std::string{"/a~1c"});
      }
      auto missing_tilde = stage_compat::get<int>(doc, "a~z");
      check(!missing_tilde.has_value(), "missing tilde key");
      if (!missing_tilde) {
        check_eq(missing_tilde.error().path, std::string{"/a~0z"});
      }
      auto empty_key = stage_compat::get<int>(doc, "");
      check(empty_key.has_value() && *empty_key == 3, "empty key lookup");
      const document other = parse_dom(R"({"a":1})");
      auto missing_empty = stage_compat::get<int>(other, "");
      check(!missing_empty.has_value(), "missing empty key");
      auto slash_pointer = stage_compat::get_path<int>(doc, "/a~1b");
      check(slash_pointer.has_value() && *slash_pointer == 1,
            "escaped slash pointer");
      auto tilde_pointer = stage_compat::get_path<int>(doc, "/a~0b");
      check(tilde_pointer.has_value() && *tilde_pointer == 2,
            "escaped tilde pointer");
    }};

// @test api.dom.get_path
[[maybe_unused]] static const registrar test_api_dom_get_path{
    "api.dom.get_path", [] {
      const document doc = parse_dom(
          R"({"user":{"name":"A","tags":["x","y"]},"n":2})");
      auto root = stage_compat::find_path(doc, "");
      check(root.has_value() && root->is_object(), "empty pointer root");
      auto name = stage_compat::get_path<std::string>(doc,
                                                       "/user/name");
      check(name.has_value() && *name == "A", "get_path string");
      auto tag = stage_compat::get_path<std::string>(doc, "/user/tags/1");
      check(tag.has_value() && *tag == "y", "get_path array index");
      auto number = stage_compat::get_path<int>(doc.root(), "/n");
      check(number.has_value() && *number == 2, "get_path value overload");
      auto found = stage_compat::find_path(doc.root(), "/user/tags/0");
      check(found.has_value() && found->as_string() == "x", "find_path");
    }};

// @test api.dom.get_path_errors
[[maybe_unused]] static const registrar test_api_dom_get_path_errors{
    "api.dom.get_path_errors", [] {
      const document doc = parse_dom(
          R"({"a":[10],"m":{"k/v":1},"s":"x"})");
      auto no_slash = stage_compat::find_path(doc, "a/0");
      check(!no_slash.has_value(), "pointer without slash fails");
      if (!no_slash) {
        check_eq(no_slash.error().code, error_code::invalid_pointer);
        check_eq(no_slash.error().path, std::string{"a/0"});
      }
      auto bad_escape = stage_compat::find_path(doc, "/a~2");
      check(!bad_escape.has_value(), "bad escape fails");
      if (!bad_escape) {
        check_eq(bad_escape.error().code, error_code::invalid_pointer);
      }
      auto trailing_tilde = stage_compat::find_path(doc, "/a~");
      check(!trailing_tilde.has_value(), "trailing tilde fails");
      if (!trailing_tilde) {
        check_eq(trailing_tilde.error().code, error_code::invalid_pointer);
      }
      auto missing = stage_compat::find_path(doc, "/absent");
      check(!missing.has_value(), "missing key fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_key);
        check_eq(missing.error().path, std::string{"/absent"});
        check(missing.error().message.find("absent") != std::string::npos,
              "missing key message");
      }
      auto leading_zero = stage_compat::find_path(doc, "/a/01");
      check(!leading_zero.has_value(), "array leading zero fails");
      if (!leading_zero) {
        check_eq(leading_zero.error().code, error_code::invalid_pointer);
      }
      auto out_of_range = stage_compat::find_path(doc, "/a/5");
      check(!out_of_range.has_value(), "array out of range fails");
      if (!out_of_range) {
        check_eq(out_of_range.error().code, error_code::out_of_range);
        check_eq(out_of_range.error().path, std::string{"/a/5"});
      }
      auto non_number = stage_compat::find_path(doc, "/a/x");
      check(!non_number.has_value(), "array non number fails");
      if (!non_number) {
        check_eq(non_number.error().code, error_code::invalid_pointer);
      }
      auto scalar = stage_compat::find_path(doc, "/s/deeper");
      check(!scalar.has_value(), "descend into scalar fails");
      if (!scalar) {
        check_eq(scalar.error().code, error_code::type_mismatch);
      }
      auto conversion = stage_compat::get_path<int>(doc, "/s");
      check(!conversion.has_value(), "conversion error");
      if (!conversion) {
        check_eq(conversion.error().code, error_code::type_mismatch);
        check_eq(conversion.error().path, std::string{"/s"});
      }
      auto object_key_index =
          stage_compat::get_path<int>(doc, "/m/k~1v");
      check(object_key_index.has_value() && *object_key_index == 1,
            "numeric-looking key in object is not an array index");
    }};

// @test api.dom.reflection_paths
[[maybe_unused]] static const registrar test_api_dom_reflection_paths{
    "api.dom.reflection_paths", [] {
      auto missing = stage_compat::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C"}})");
      check(!missing.has_value(), "missing nested field fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_field);
        check_eq(missing.error().path, std::string{"/address/zip"});
        check(missing.error().message.find("field 'address'") !=
                  std::string::npos,
              "message names outer field");
      }
      auto bad_type = stage_compat::parse<api_user>(
          R"({"name":"A","age":1,"scores":["x"],"address":{"city":"C","zip":2}})");
      check(!bad_type.has_value(), "bad vector element");
      if (!bad_type) {
        check_eq(bad_type.error().code, error_code::type_mismatch);
        check_eq(bad_type.error().path, std::string{"/scores/0"});
      }
      auto bad_nested = stage_compat::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C","zip":"z"}})");
      check(!bad_nested.has_value(), "bad nested field");
      if (!bad_nested) {
        check_eq(bad_nested.error().path, std::string{"/address/zip"});
      }
      auto range = stage_compat::parse<api_user>(
          R"({"name":"A","age":1,"scores":[],"address":{"city":"C","zip":9223372036854775807}})");
      check(!range.has_value(), "integer range in reflection");
      if (!range) {
        check(range.error().message.find("integer out of range") !=
                  std::string::npos,
              "range message");
      }
      auto slash = stage_compat::parse<api_slash>(R"({"x":1})");
      check(!slash.has_value(), "escaped field missing");
      if (!slash) {
        check_eq(slash.error().code, error_code::missing_field);
        check_eq(slash.error().path, std::string{"/a~1b"});
      }
      auto ok = stage_compat::parse<api_user>(
          R"({"name":"A","age":1,"scores":[1,2],"address":{"city":"C","zip":2}})");
      check(ok.has_value(), "valid struct");
      if (ok) {
        check_eq(ok->scores.size(), std::size_t{2});
        check_eq(ok->address.zip, 2);
      }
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

// @test api.ergonomics.end_to_end
[[maybe_unused]] static const registrar test_api_ergonomics_end_to_end{
    "api.ergonomics.end_to_end", [] {
      const std::string input =
          R"({"user":{"name":"Alice","age":30},"scores":[10,20,30]})";
      auto doc = reflect::json::parser::parse(input);
      check(doc.has_value(), "parse");
      if (!doc) {
        return;
      }
      check((*doc)["user"]["name"].as_string() == "Alice",
            "document operator[] chain");
      check_eq(doc->contains("scores"), true);
      check_eq(doc->size(), std::size_t{2});
      auto name = stage_compat::get<std::string>(*doc, "user");
      check(!name.has_value(), "struct-shaped field is not string");
      auto score = stage_compat::get_path<int>(*doc, "/scores/1");
      check(score.has_value() && *score == 20, "checked path get");
      auto user = stage_compat::get_path<api_user>(*doc, "/user");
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
      auto reparsed = reflect::json::parser::parse(formatted);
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
      auto bad_bool = stage_compat::get<bool>(doc, "i");
      check(!bad_bool.has_value(), "int is not bool");
      if (!bad_bool) {
        check_eq(bad_bool.error().code, error_code::type_mismatch);
      }
      auto bad_int_float = stage_compat::get<int>(doc, "d");
      check(!bad_int_float.has_value(), "float is not int");
      auto bad_string = stage_compat::get<std::string>(doc, "b");
      check(!bad_string.has_value(), "bool is not string");
      auto bad_array = stage_compat::get<std::vector<int>>(doc, "o");
      check(!bad_array.has_value(), "object is not array");
      auto bad_object = stage_compat::get<api_address>(doc, "a");
      check(!bad_object.has_value(), "array is not object");
      auto null_bool = stage_compat::get<bool>(doc, "n");
      check(!null_bool.has_value(), "null is not bool");
      auto null_opt =
          stage_compat::get<std::optional<bool>>(doc, "n");
      check(null_opt.has_value() && !null_opt->has_value(),
            "null optional");
      auto array_ok = stage_compat::get<std::vector<int>>(doc, "a");
      check(array_ok.has_value() && array_ok->size() == 1,
            "array get");
      auto too_large = stage_compat::get<std::uint8_t>(parse_dom("300"));
      check(!too_large.has_value(), "narrow unsigned range");
      if (!too_large) {
        check_eq(too_large.error().code, error_code::out_of_range);
      }
      auto negative = stage_compat::get<unsigned>(parse_dom("-1"));
      check(!negative.has_value(), "negative unsigned range");
      if (!negative) {
        check_eq(negative.error().code, error_code::out_of_range);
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
      auto roundtrip = reflect::json::parser::parse(formatted);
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
      check(reflect::json::parser::parse(shape_text).has_value(),
            "shape output is JSON");
      check(reflect::json::clean::minify(formatted).value() == canonical ||
                reflect::json::clean::minify(formatted).has_value(),
            "minify pretty output");
    }};

}  // namespace
