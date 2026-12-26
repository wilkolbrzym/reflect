#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::value;
using reflect::json::pointer::contains;
using reflect::json::pointer::find;
using reflect::json::pointer::format;
using reflect::json::pointer::parse;
using reflect::json::pointer::resolve;
using reflect::json::pointer::set;
using reflect::json::pointer::token_sequence;
using reflect::test::check;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

document parse_ok(std::string_view input,
                  const parse_options& options = {},
                  std::source_location location =
                      std::source_location::current()) {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail("expected JSON parse success for " + quote(input) + " but got " +
             reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

token_sequence parse_pointer_ok(
    std::string_view pointer,
    std::source_location location = std::source_location::current()) {
  auto parsed = parse(pointer);
  if (!parsed) {
    fail("expected pointer parse success for " + quote(pointer) +
             " but got " + reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

void expect_tokens(const token_sequence& actual,
                   const token_sequence& expected, std::string_view what) {
  if (actual == expected) {
    return;
  }
  std::string detail = std::string{what} + ": token mismatch, actual [";
  for (std::size_t i = 0; i < actual.size(); ++i) {
    if (i != 0) {
      detail += ", ";
    }
    detail += quote(actual[i]);
  }
  detail += "], expected [";
  for (std::size_t i = 0; i < expected.size(); ++i) {
    if (i != 0) {
      detail += ", ";
    }
    detail += quote(expected[i]);
  }
  detail += "]";
  fail(std::move(detail));
}

template <class T>
void expect_pointer_error(const reflect::engine::result<T>& result,
                          error_code expected_code,
                          std::string_view expected_message,
                          std::string_view expected_path,
                          std::string_view what) {
  if (result) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const error& problem = result.error();
  if (problem.code != expected_code ||
      std::string_view{problem.message} != expected_message ||
      std::string_view{problem.path} != expected_path ||
      problem.offset != 0 || problem.line != 0 || problem.column != 0) {
    fail(std::string{what} + ": wrong error, got code " +
         std::to_string(static_cast<unsigned int>(problem.code)) +
         " message " + quote(problem.message) + " path " +
         quote(problem.path) + " offset " +
         std::to_string(problem.offset) + " line " +
         std::to_string(problem.line) + " column " +
         std::to_string(problem.column) + ", expected code " +
         std::to_string(static_cast<unsigned int>(expected_code)) +
         " message " + quote(expected_message) + " path " +
         quote(expected_path) + " with zero location");
  }
}

void expect_int(const value& actual, std::int64_t expected,
                std::string_view what) {
  if (!actual.valid() || !actual.is_int64() ||
      actual.as_int64() != expected) {
    fail(std::string{what} + ": expected integer " +
         std::to_string(expected));
  }
}

void expect_string(const value& actual, std::string_view expected,
                   std::string_view what) {
  if (!actual.valid() || !actual.is_string() ||
      actual.as_string() != expected) {
    fail(std::string{what} + ": expected string " + quote(expected));
  }
}

struct pointer_case {
  std::string pointer;
  token_sequence tokens;
};

void expect_resolve_int(const document& doc, std::string_view pointer,
                        std::int64_t expected, std::string_view what) {
  auto resolved_doc = resolve(doc, pointer);
  if (!resolved_doc) {
    fail(std::string{what} + ": document resolve failed for " +
         quote(pointer) + " with " +
         reflect::test::describe(resolved_doc.error()));
  }
  expect_int(*resolved_doc, expected, what);
  auto resolved_value = resolve(doc.root(), pointer);
  if (!resolved_value) {
    fail(std::string{what} + ": value resolve failed for " +
         quote(pointer) + " with " +
         reflect::test::describe(resolved_value.error()));
  }
  expect_int(*resolved_value, expected, what);
  auto found_doc = find(doc, pointer);
  auto found_value = find(doc.root(), pointer);
  if (!found_doc.has_value() || !found_value.has_value()) {
    fail(std::string{what} + ": find failed for " + quote(pointer));
  }
  expect_int(*found_doc, expected, what);
  expect_int(*found_value, expected, what);
  check(contains(doc, pointer), "document contains pointer");
  check(contains(doc.root(), pointer), "value contains pointer");
}

// @test api.pointer.parse_and_format_contract
[[maybe_unused]] static const registrar test_pointer_parse_format{
    "api.pointer.parse_and_format_contract", [] {
      const pointer_case cases[] = {
          {"", {}},
          {"/", {""}},
          {"//", {"", ""}},
          {"/a", {"a"}},
          {"/a/", {"a", ""}},
          {"/a//b", {"a", "", "b"}},
          {"/foo/0", {"foo", "0"}},
          {"/a~1b", {"a/b"}},
          {"/m~0n", {"m~n"}},
          {"/~01", {"~1"}},
          {"/~10", {"/0"}},
          {"/~0~1", {"~/"}},
          {"/ ", {" "}},
          {"/c%d", {"c%d"}},
          {"/e^f", {"e^f"}},
          {"/g|h", {"g|h"}},
          {"/i\\j", {"i\\j"}},
          {"/k\"l", {"k\"l"}},
          {"/~0/~1/~01", {"~", "/", "~1"}},
      };
      for (const pointer_case& entry : cases) {
        const token_sequence decoded = parse_pointer_ok(entry.pointer);
        expect_tokens(decoded, entry.tokens,
                      "parse " + quote(entry.pointer));
        check(format(decoded) == entry.pointer,
              "format(parse(pointer)) roundtrip");
        check(format(entry.tokens) == entry.pointer,
              "format(tokens) roundtrip");
        expect_tokens(parse_pointer_ok(format(entry.tokens)), entry.tokens,
                      "parse(format(tokens)) roundtrip");
      }
      check(format(token_sequence{}) == "", "empty token list");
      check(format(token_sequence{""}) == "/", "one empty token");
      check(format(token_sequence{"a/b", "m~n", ""}) ==
                "/a~1b/m~0n/",
            "escaped token formatting");
      check(format({"a/b", "c~d"}) == "/a~1b/c~0d",
            "initializer list token format");
    }};

// @test api.pointer.parse_errors
[[maybe_unused]] static const registrar test_pointer_parse_errors{
    "api.pointer.parse_errors", [] {
      const struct {
        std::string_view pointer;
        std::string_view message;
      } invalid[] = {
          {"foo", "pointer must start with '/'"},
          {"~0", "pointer must start with '/'"},
          {"a/b", "pointer must start with '/'"},
          {"bad~2", "pointer must start with '/'"},
          {"/~", "invalid pointer escape"},
          {"/~2", "invalid pointer escape"},
          {"/~a", "invalid pointer escape"},
          {"/~/", "invalid pointer escape"},
          {"/a~", "invalid pointer escape"},
          {"/a~1~", "invalid pointer escape"},
          {"/a~~0", "invalid pointer escape"},
          {"/a~2/b", "invalid pointer escape"},
          {"//~x", "invalid pointer escape"},
      };
      for (const auto& entry : invalid) {
        expect_pointer_error(parse(entry.pointer),
                             error_code::invalid_pointer, entry.message,
                             entry.pointer,
                             "parse " + quote(entry.pointer));
      }
      const std::string invalid_nul{"/a\0~2", 5};
      expect_pointer_error(parse(invalid_nul), error_code::invalid_pointer,
                           "invalid pointer escape", invalid_nul,
                           "parse invalid escape after NUL");
      const std::string missing_slash_nul{"a\0b", 3};
      expect_pointer_error(parse(missing_slash_nul),
                           error_code::invalid_pointer,
                           "pointer must start with '/'",
                           missing_slash_nul,
                           "parse missing slash with NUL");
    }};

// @test api.pointer.resolve_rfc6901_examples
[[maybe_unused]] static const registrar test_pointer_rfc_examples{
    "api.pointer.resolve_rfc6901_examples", [] {
      const document doc = parse_ok(
          R"json({"foo":["bar","baz"],"":0,"a/b":1,"c%d":2,"e^f":3,)json"
          R"json("g|h":4,"i\\j":5,"k\"l":6," ":7,"m~n":8})json");
      check(doc.root().is_object(), "RFC example root is object");
      check(doc.root().size() == 10, "RFC example member count");

      auto root = resolve(doc, "");
      if (!root) {
        fail("empty pointer resolve failed: " +
             reflect::test::describe(root.error()));
      }
      check(root->valid() && root->is_object() &&
                root->size() == 10,
            "empty pointer selects whole document");

      auto foo = resolve(doc, "/foo");
      if (!foo) {
        fail("foo resolve failed: " +
             reflect::test::describe(foo.error()));
      }
      check(foo->is_array() && foo->size() == 2, "foo is two-element array");
      expect_string(resolve(doc, "/foo/0").value_or(value{}), "bar",
                    "RFC /foo/0");
      expect_string(resolve(doc, "/foo/1").value_or(value{}), "baz",
                    "RFC /foo/1");

      expect_resolve_int(doc, "/", 0, "RFC empty key");
      expect_resolve_int(doc, "/a~1b", 1, "RFC escaped slash");
      expect_resolve_int(doc, "/c%d", 2, "RFC percent key");
      expect_resolve_int(doc, "/e^f", 3, "RFC caret key");
      expect_resolve_int(doc, "/g|h", 4, "RFC pipe key");
      expect_resolve_int(doc, "/i\\j", 5, "RFC backslash key");
      expect_resolve_int(doc, "/k\"l", 6, "RFC quote key");
      expect_resolve_int(doc, "/ ", 7, "RFC space key");
      expect_resolve_int(doc, "/m~0n", 8, "RFC escaped tilde");
    }};

// @test api.pointer.resolve_array_and_object_tokens
[[maybe_unused]] static const registrar test_pointer_collections{
    "api.pointer.resolve_array_and_object_tokens", [] {
      const document doc = parse_ok(
          R"json({"arr":[10,20,30],"obj":{"0":"zero","1":"one",)json"
          R"json("01":"leading","00":"double","-":"dash",)json"
          R"json("-1":"negative","+1":"plus","1e2":"exp","":"empty",)json"
          R"json("18446744073709551616":"huge",)json"
          R"json("999999999999999999999999":"big"}})json");
      expect_resolve_int(doc, "/arr/0", 10, "array first");
      expect_resolve_int(doc, "/arr/2", 30, "array last");

      expect_string(resolve(doc, "/obj/0").value_or(value{}), "zero",
                    "object numeric zero key");
      expect_string(resolve(doc, "/obj/1").value_or(value{}), "one",
                    "object numeric one key");
      expect_string(resolve(doc, "/obj/01").value_or(value{}), "leading",
                    "object leading-zero key");
      expect_string(resolve(doc, "/obj/00").value_or(value{}), "double",
                    "object double-zero key");
      expect_string(resolve(doc, "/obj/-").value_or(value{}), "dash",
                    "object dash key");
      expect_string(resolve(doc, "/obj/-1").value_or(value{}), "negative",
                    "object negative key");
      expect_string(resolve(doc, "/obj/+1").value_or(value{}), "plus",
                    "object plus key");
      expect_string(resolve(doc, "/obj/1e2").value_or(value{}), "exp",
                    "object exponent key");
      expect_string(resolve(doc, "/obj/").value_or(value{}), "empty",
                    "object empty key");
      expect_string(resolve(doc, "/obj/18446744073709551616").value_or(
                       value{}),
                    "huge", "object huge numeric key");
      expect_string(
          resolve(doc, "/obj/999999999999999999999999").value_or(value{}),
          "big", "object oversized numeric key");

      const char* invalid_array[] = {
          "/arr/01", "/arr/00", "/arr/-", "/arr/-1", "/arr/+1",
          "/arr/1e2", "/arr/1.0", "/arr/ 1", "/arr/",
          "/arr/999999999999999999999999999999",
      };
      for (const char* pointer : invalid_array) {
        expect_pointer_error(resolve(doc, pointer),
                             error_code::invalid_pointer,
                             "invalid array index in pointer", pointer,
                             "array invalid index " + quote(pointer));
      }
      expect_pointer_error(resolve(doc, "/arr/3"),
                           error_code::out_of_range,
                           "array index out of range", "/arr/3",
                           "array index equal to size");
      expect_pointer_error(resolve(doc, "/arr/99"),
                           error_code::out_of_range,
                           "array index out of range", "/arr/99",
                           "array index beyond size");
    }};

// @test api.pointer.resolve_errors_and_validation_order
[[maybe_unused]] static const registrar test_pointer_errors{
    "api.pointer.resolve_errors_and_validation_order", [] {
      const document doc = parse_ok(
          R"json({"a":1,"obj":{},"arr":[1,2],"a/b":2,"m~n":3})json");
      expect_pointer_error(resolve(doc, "/missing"),
                           error_code::missing_key,
                           "missing key 'missing'", "/missing",
                           "missing root member");
      expect_pointer_error(resolve(doc, "/obj/missing"),
                           error_code::missing_key,
                           "missing key 'missing'", "/obj/missing",
                           "missing nested member");
      expect_pointer_error(resolve(doc, "/obj/"),
                           error_code::missing_key, "missing key ''",
                           "/obj/", "missing empty key");
      expect_pointer_error(resolve(doc, "/a~1c"),
                           error_code::missing_key, "missing key 'a/c'",
                           "/a~1c", "missing escaped slash key");
      expect_pointer_error(resolve(doc, "/m~0x"),
                           error_code::missing_key, "missing key 'm~x'",
                           "/m~0x", "missing escaped tilde key");

      expect_pointer_error(resolve(doc, "/arr/2"),
                           error_code::out_of_range,
                           "array index out of range", "/arr/2",
                           "out-of-range nested path");

      expect_pointer_error(resolve(doc, "/a/x"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/a/x",
                           "step into integer");
      expect_pointer_error(resolve(doc, "/arr/0/x"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/arr/0/x",
                           "step into array scalar");
      expect_pointer_error(resolve(parse_ok("null"), "/0"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/0",
                           "step into null");
      expect_pointer_error(resolve(parse_ok("true"), "/0"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/0",
                           "step into boolean");
      expect_pointer_error(resolve(parse_ok("\"text\""), "/0"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/0",
                           "step into string");
      expect_pointer_error(resolve(parse_ok("5"), "/0"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/0",
                           "step into numeric root");

      expect_pointer_error(resolve(doc, "a"),
                           error_code::invalid_pointer,
                           "pointer must start with '/'", "a",
                           "missing slash");
      expect_pointer_error(resolve(doc, "~0"),
                           error_code::invalid_pointer,
                           "pointer must start with '/'", "~0",
                           "missing slash before escape");
      expect_pointer_error(resolve(doc, "/~"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/~",
                           "trailing tilde");
      expect_pointer_error(resolve(doc, "/~2"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/~2",
                           "unknown escape");

      expect_pointer_error(resolve(doc, "/a/x~2"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/a/x~2",
                           "escape validated before scalar step");
      expect_pointer_error(resolve(doc, "/missing/~9"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/missing/~9",
                           "escape validated before missing key");
      expect_pointer_error(resolve(doc, "/arr/9/~x"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/arr/9/~x",
                           "escape validated before array range");
      expect_pointer_error(resolve(doc, "a~2"),
                           error_code::invalid_pointer,
                           "pointer must start with '/'", "a~2",
                           "leading slash checked before escape");

      value invalid_value;
      expect_pointer_error(resolve(invalid_value, ""),
                           error_code::missing_key, "invalid root value",
                           "", "invalid value empty pointer");
      expect_pointer_error(resolve(invalid_value, "/a"),
                           error_code::missing_key, "invalid root value",
                           "/a", "invalid value nonempty pointer");
      expect_pointer_error(resolve(invalid_value, "/~2"),
                           error_code::missing_key, "invalid root value",
                           "/~2", "invalid root checked before syntax");
      expect_pointer_error(resolve(invalid_value, "bad"),
                           error_code::missing_key, "invalid root value",
                           "bad", "invalid root checked before slash");

      document invalid_doc;
      expect_pointer_error(resolve(invalid_doc, ""),
                           error_code::missing_key, "invalid root value",
                           "", "invalid document empty pointer");
      expect_pointer_error(resolve(invalid_doc, "/~2"),
                           error_code::missing_key, "invalid root value",
                           "/~2", "invalid document checked before syntax");
    }};

// @test api.pointer.unicode_nul_and_raw_bytes
[[maybe_unused]] static const registrar test_pointer_bytes{
    "api.pointer.unicode_nul_and_raw_bytes", [] {
      const document doc = parse_ok(
          R"json({"\u00e9":"caf\u00e9","\u65e5\u672c":["x"],)json"
          R"json("a\u0000b":42,"~key":1,"/key":2,"a~1b":3,)json"
          R"json("\uD83D\uDE00":4})json");
      const std::string e_acute{"\xC3\xA9"};
      const std::string japanese{"\xE6\x97\xA5\xE6\x9C\xAC"};
      const std::string cafe{"caf\xC3\xA9"};
      const std::string emoji{"\xF0\x9F\x98\x80"};

      const std::string acute_pointer = "/" + e_acute;
      expect_string(resolve(doc, acute_pointer).value_or(value{}), cafe,
                    "UTF-8 object key");
      expect_tokens(parse_pointer_ok(acute_pointer), {e_acute},
                    "UTF-8 parse token");
      check(format(token_sequence{e_acute}) == acute_pointer,
            "UTF-8 format pointer");

      const std::string japanese_pointer = "/" + japanese;
      auto japanese_value = resolve(doc, japanese_pointer);
      if (!japanese_value) {
        fail("UTF-8 array key resolve failed: " +
             reflect::test::describe(japanese_value.error()));
      }
      check(japanese_value->is_array() && japanese_value->size() == 1,
            "UTF-8 key selects array");
      expect_string(resolve(doc, japanese_pointer + "/0").value_or(
                       value{}),
                    "x", "UTF-8 nested array element");
      expect_tokens(parse_pointer_ok(japanese_pointer), {japanese},
                    "UTF-8 multi-byte token");
      check(format(parse_pointer_ok(japanese_pointer)) ==
                japanese_pointer,
            "UTF-8 roundtrip");

      const std::string emoji_pointer = "/" + emoji;
      expect_resolve_int(doc, emoji_pointer, 4, "UTF-8 surrogate key");

      expect_resolve_int(doc, "/~0key", 1, "escaped tilde key");
      expect_resolve_int(doc, "/~1key", 2, "escaped slash key");
      expect_resolve_int(doc, "/a~01b", 3, "tilde-one literal key");

      const std::string nul_pointer{"/a\0b", 4};
      expect_resolve_int(doc, nul_pointer, 42, "NUL key resolution");
      const token_sequence nul_tokens =
          parse_pointer_ok(nul_pointer);
      expect_tokens(nul_tokens, {std::string{"a\0b", 3}},
                    "NUL parse token");
      check(format(nul_tokens) == nul_pointer, "NUL format roundtrip");
      check(format(token_sequence{std::string{"a\0b", 3}}) ==
                nul_pointer,
            "NUL token format");
      check(find(doc, nul_pointer).has_value(), "NUL find");
      check(contains(doc, nul_pointer), "NUL contains");

      const std::string missing_nul{"/a\0c", 4};
      std::string missing_message = "missing key '";
      missing_message.append("a\0c", 3);
      missing_message += "'";
      expect_pointer_error(resolve(doc, missing_nul),
                           error_code::missing_key, missing_message,
                           missing_nul, "NUL missing key error");

      const token_sequence raw{
          std::string{"\xFF\xFE", 2},
          std::string{"x/y~", 4},
      };
      const std::string encoded = format(raw);
      std::string expected_encoded;
      expected_encoded.push_back('/');
      expected_encoded.append("\xFF\xFE", 2);
      expected_encoded += "/x~1y~0";
      check(encoded == expected_encoded,
            "arbitrary raw bytes preserved by format");
      expect_tokens(parse_pointer_ok(encoded), raw,
                    "arbitrary raw bytes roundtrip");
    }};

// @test api.pointer.duplicate_key_behavior
[[maybe_unused]] static const registrar test_pointer_duplicates{
    "api.pointer.duplicate_key_behavior", [] {
      const document last_wins_doc =
          parse_ok(R"json({"a":1,"b":2,"a":3})json");
      check(last_wins_doc.root().size() == 2,
            "last_wins keeps one member");
      check(last_wins_doc.root().key_at(0) == "a",
            "last_wins keeps first key position");
      check(last_wins_doc.root().key_at(1) == "b",
            "last_wins keeps second key position");
      expect_resolve_int(last_wins_doc, "/a", 3, "last_wins value");

      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      const document first_doc =
          parse_ok(R"json({"a":1,"b":2,"a":3})json", first_wins);
      check(first_doc.root().size() == 2,
            "first_wins keeps one member");
      expect_resolve_int(first_doc, "/a", 1, "first_wins value");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto rejected = reflect::json::parse(R"json({"a":1,"a":2})json",
                                           reject);
      check(!rejected.has_value(), "reject policy fails duplicate key");
      if (!rejected) {
        check(rejected.error().code == error_code::duplicate_key,
              "reject policy reports duplicate_key");
      }

      reflect::engine::builder builder;
      const std::uint32_t first = builder.make_int64(1);
      const std::uint32_t second = builder.make_int64(2);
      const std::uint32_t third = builder.make_int64(3);
      const std::uint32_t root =
          builder.make_object({{"a", first}, {"a", second},
                               {"a", third}});
      const document duplicate_doc = builder.finish(root);
      check(duplicate_doc.root().size() == 3,
            "low-level builder preserves duplicate members");
      expect_resolve_int(duplicate_doc, "/a", 1,
                         "low-level duplicates use first stored member");

      reflect::engine::builder nested_builder;
      const std::uint32_t first_k = nested_builder.make_int64(10);
      const std::uint32_t first_obj =
          nested_builder.make_object({{"k", first_k}});
      const std::uint32_t second_k = nested_builder.make_int64(20);
      const std::uint32_t second_obj =
          nested_builder.make_object({{"k", second_k}});
      const std::uint32_t nested_root = nested_builder.make_object(
          {{"a", first_obj}, {"a", second_obj}});
      const document nested_doc = nested_builder.finish(nested_root);
      expect_resolve_int(nested_doc, "/a/k", 10,
                         "nested low-level duplicate path");
    }};

// @test api.pointer.find_and_contains_helpers
[[maybe_unused]] static const registrar test_pointer_find_contains{
    "api.pointer.find_and_contains_helpers", [] {
      const document doc = parse_ok(
          R"json({"n":null,"f":false,"z":0,"s":"","e":[],)json"
          R"json("o":{"k":1},"a":[0,1]})json");

      auto root = find(doc, "");
      if (!root.has_value()) {
        fail("find empty pointer should select root");
      }
      check(root->valid() && root->is_object() && root->size() == 7,
            "find empty pointer root");

      auto null_value = find(doc, "/n");
      if (!null_value.has_value()) {
        fail("find valid null should return engaged optional");
      }
      check(null_value->valid() && null_value->is_null(),
            "null target is valid null handle");
      check(contains(doc, "/n"), "null target contains true");

      auto false_value = find(doc, "/f");
      check(false_value.has_value() && false_value->valid() &&
                false_value->is_bool() && !false_value->as_bool(),
            "false target");
      auto zero_value = find(doc, "/z");
      check(zero_value.has_value() && zero_value->valid() &&
                zero_value->is_int64() && zero_value->as_int64() == 0,
            "zero target");
      auto empty_string = find(doc, "/s");
      check(empty_string.has_value() && empty_string->valid() &&
                empty_string->is_string() &&
                empty_string->as_string().empty(),
            "empty string target");
      auto empty_array = find(doc, "/e");
      check(empty_array.has_value() && empty_array->valid() &&
                empty_array->is_array() && empty_array->size() == 0,
            "empty array target");

      auto nested_key = find(doc, "/o/k");
      auto nested_index = find(doc, "/a/1");
      if (!nested_key.has_value() || !nested_index.has_value()) {
        fail("find nested targets");
      }
      expect_int(*nested_key, 1, "find nested object member");
      expect_int(*nested_index, 1, "find nested array element");

      auto root_find = find(doc.root(), "/o/k");
      check(root_find.has_value(), "find value overload");
      if (root_find) {
        expect_int(*root_find, 1, "find value overload member");
      }
      check(contains(doc.root(), "/a/0"), "contains value overload");

      const char* failures[] = {
          "/missing", "/a/2", "/a/01", "/n/x", "/a/0/x", "a", "/~2",
          "bad~2",
      };
      for (const char* pointer : failures) {
        check(!find(doc, pointer).has_value(),
              "find failure returns nullopt");
        check(!find(doc.root(), pointer).has_value(),
              "root find failure returns nullopt");
        check(!contains(doc, pointer),
              "contains failure returns false");
        check(!contains(doc.root(), pointer),
              "root contains failure returns false");
      }

      value invalid_value;
      check(!find(invalid_value, "").has_value(),
            "find invalid value empty pointer");
      check(!find(invalid_value, "/a").has_value(),
            "find invalid value nonempty pointer");
      check(!contains(invalid_value, ""),
            "contains invalid value empty pointer");
      check(!contains(invalid_value, "/a"),
            "contains invalid value nonempty pointer");

      document invalid_doc;
      check(!find(invalid_doc, "").has_value(),
            "find invalid document empty pointer");
      check(!contains(invalid_doc, "/a"),
            "contains invalid document nonempty pointer");

      const document scalar_doc = parse_ok("true");
      check(contains(scalar_doc, ""), "scalar root reachable with empty");
      auto scalar_root = find(scalar_doc, "");
      check(scalar_root.has_value() && scalar_root->valid() &&
                scalar_root->is_bool() && scalar_root->as_bool(),
            "scalar root find");
      check(!contains(scalar_doc, "/0"),
            "scalar root rejects nonempty pointer");
    }};

// @test api.pointer.deep_wide_and_large_queries
[[maybe_unused]] static const registrar test_pointer_deep_wide{
    "api.pointer.deep_wide_and_large_queries", [] {
      constexpr std::size_t array_depth = 4096;
      reflect::engine::builder deep_array_builder;
      std::uint32_t deep_array_root = deep_array_builder.make_int64(77);
      for (std::size_t level = 0; level < array_depth; ++level) {
        deep_array_root =
            deep_array_builder.make_array({deep_array_root});
      }
      const document deep_array = deep_array_builder.finish(deep_array_root);
      const token_sequence array_tokens(array_depth, "0");
      const std::string array_pointer = format(array_tokens);
      check(array_pointer.size() == array_depth * 2,
            "deep array pointer length");
      expect_tokens(parse_pointer_ok(array_pointer), array_tokens,
                    "deep array pointer parse");
      auto deep_array_value = resolve(deep_array, array_pointer);
      if (!deep_array_value) {
        fail("deep array resolve failed: " +
             reflect::test::describe(deep_array_value.error()));
      }
      expect_int(*deep_array_value, 77, "deep array leaf");
      auto deep_array_find = find(deep_array, array_pointer);
      check(deep_array_find.has_value(), "deep array find");
      check(contains(deep_array, array_pointer), "deep array contains");

      constexpr std::size_t object_depth = 2048;
      reflect::engine::builder deep_object_builder;
      std::uint32_t deep_object_root = deep_object_builder.make_int64(88);
      for (std::size_t level = 0; level < object_depth; ++level) {
        deep_object_root = deep_object_builder.make_object(
            {{"k", deep_object_root}});
      }
      const document deep_object =
          deep_object_builder.finish(deep_object_root);
      const token_sequence object_tokens(object_depth, "k");
      const std::string object_pointer = format(object_tokens);
      expect_tokens(parse_pointer_ok(object_pointer), object_tokens,
                    "deep object pointer parse");
      auto deep_object_value = resolve(deep_object, object_pointer);
      if (!deep_object_value) {
        fail("deep object resolve failed: " +
             reflect::test::describe(deep_object_value.error()));
      }
      expect_int(*deep_object_value, 88, "deep object leaf");
      check(contains(deep_object, object_pointer),
            "deep object contains");

      constexpr std::size_t escaped_depth = 256;
      const std::string escaped_key = "a/b~c";
      reflect::engine::builder escaped_builder;
      std::uint32_t escaped_root = escaped_builder.make_int64(99);
      for (std::size_t level = 0; level < escaped_depth; ++level) {
        escaped_root =
            escaped_builder.make_object({{escaped_key, escaped_root}});
      }
      const document escaped_doc = escaped_builder.finish(escaped_root);
      const token_sequence escaped_tokens(escaped_depth, escaped_key);
      const std::string escaped_pointer = format(escaped_tokens);
      auto escaped_value = resolve(escaped_doc, escaped_pointer);
      if (!escaped_value) {
        fail("deep escaped key resolve failed: " +
             reflect::test::describe(escaped_value.error()));
      }
      expect_int(*escaped_value, 99, "deep escaped key leaf");
      expect_tokens(parse_pointer_ok(escaped_pointer), escaped_tokens,
                    "deep escaped key parse");
      check(format(parse_pointer_ok(escaped_pointer)) == escaped_pointer,
            "deep escaped key roundtrip");

      constexpr std::size_t wide_count = 5000;
      reflect::engine::builder wide_array_builder;
      std::vector<std::uint32_t> elements;
      elements.reserve(wide_count);
      for (std::size_t index = 0; index < wide_count; ++index) {
        elements.push_back(wide_array_builder.make_int64(
            static_cast<std::int64_t>(index)));
      }
      const document wide_array = wide_array_builder.finish(
          wide_array_builder.make_array(std::move(elements)));
      expect_resolve_int(wide_array, "/4999", 4999,
                         "wide array last element");
      expect_pointer_error(resolve(wide_array, "/5000"),
                           error_code::out_of_range,
                           "array index out of range", "/5000",
                           "wide array out of range");

      constexpr std::size_t wide_object_count = 1000;
      std::vector<std::string> keys;
      keys.reserve(wide_object_count);
      for (std::size_t index = 0; index < wide_object_count; ++index) {
        keys.push_back("key" + std::to_string(index));
      }
      reflect::engine::builder wide_object_builder;
      std::vector<reflect::engine::builder::object_entry> members;
      members.reserve(wide_object_count);
      for (std::size_t index = 0; index < wide_object_count; ++index) {
        const std::uint32_t member =
            wide_object_builder.make_int64(
                static_cast<std::int64_t>(index));
        members.push_back({keys[index], member});
      }
      const document wide_object = wide_object_builder.finish(
          wide_object_builder.make_object(std::move(members)));
      expect_resolve_int(wide_object, "/key999", 999,
                         "wide object last member");
      expect_pointer_error(resolve(wide_object, "/key1000"),
                           error_code::missing_key,
                           "missing key 'key1000'", "/key1000",
                           "wide object missing member");

      constexpr std::size_t large_token_count = 2048;
      const token_sequence large_tokens(large_token_count, "");
      const std::string large_pointer = format(large_tokens);
      check(large_pointer.size() == large_token_count,
            "empty token pointer length");
      expect_tokens(parse_pointer_ok(large_pointer), large_tokens,
                    "large empty token pointer roundtrip");
    }};

// @test api.pointer.set_tokens_and_pointer
[[maybe_unused]] static const registrar test_pointer_set_helpers{
    "api.pointer.set_tokens_and_pointer", [] {
      const document original = parse_ok(
          R"json({"a":[1,2],"obj":{"x/y":10,"~key":20,)json"
          R"json("\u00e9":30,"a\u0000b":40},"s":"text"})json");
      const document values = parse_ok(
          R"json({"n5":5,"n9":9,"n11":11,"n12":12,"n21":21,"n31":31,)json"
          R"json("n41":41,"n99":99,"obj":{"z":1},"arr":[4,5]})json");
      const value n99 = values.root()["n99"];
      const value n12 = values.root()["n12"];
      const value n31 = values.root()["n31"];
      const value n41 = values.root()["n41"];
      const value n5 = values.root()["n5"];

      // Array element and whole-container replacement without mutating source.
      auto array_set = set(original, "/a/1", n99);
      if (!array_set) {
        fail("set /a/1 failed: " +
             reflect::test::describe(array_set.error()));
      }
      expect_int(resolve(*array_set, "/a/1").value_or(value{}), 99,
                 "array element updated");
      expect_int(resolve(*array_set, "/a/0").value_or(value{}), 1,
                 "other array element retained");
      expect_int(resolve(original, "/a/1").value_or(value{}), 2,
                 "source document unchanged");
      auto array_whole = set(original, "/a", values.root()["arr"]);
      check(array_whole.has_value(), "replace whole array member");
      if (array_whole) {
        expect_int(resolve(*array_whole, "/a/0").value_or(value{}), 4,
                   "replaced array first");
        expect_int(resolve(*array_whole, "/a/1").value_or(value{}), 5,
                   "replaced array second");
      }
      auto object_whole = set(original, "/obj", values.root()["obj"]);
      check(object_whole.has_value(), "replace whole object member");
      if (object_whole) {
        expect_int(resolve(*object_whole, "/obj/z").value_or(value{}), 1,
                   "replaced object member");
      }

      // Escaped, UTF-8, and embedded NUL keys.
      auto slash_set = set(original, "/obj/x~1y", n12);
      check(slash_set.has_value(), "set escaped slash key");
      if (slash_set) {
        expect_int(resolve(*slash_set, "/obj/x~1y").value_or(value{}), 12,
                   "escaped slash value");
      }
      auto tilde_set = set(original, "/obj/~0key", n12);
      check(tilde_set.has_value(), "set escaped tilde key");
      if (tilde_set) {
        expect_int(resolve(*tilde_set, "/obj/~0key").value_or(value{}), 12,
                   "escaped tilde value");
      }
      const std::string e_acute{"\xC3\xA9"};
      const std::string utf8_pointer = "/obj/" + e_acute;
      auto utf8_set = set(original, utf8_pointer, n31);
      check(utf8_set.has_value(), "set UTF-8 key");
      if (utf8_set) {
        expect_int(resolve(*utf8_set, utf8_pointer).value_or(value{}), 31,
                   "UTF-8 value");
      }
      const std::string nul_pointer{"/obj/a\0b", 8};
      auto nul_set = set(original, nul_pointer, n41);
      check(nul_set.has_value(), "set NUL key");
      if (nul_set) {
        expect_int(resolve(*nul_set, nul_pointer).value_or(value{}), 41,
                   "NUL value");
      }

      // Root and empty pointer handling.
      auto root_set = set(original, "", values.root()["obj"]);
      check(root_set.has_value(), "empty pointer replaces root");
      if (root_set) {
        expect_int(resolve(*root_set, "/z").value_or(value{}), 1,
                   "replacement root object");
      }
      const document scalar = parse_ok("true");
      auto scalar_root = set(scalar, "", n5);
      check(scalar_root.has_value(), "empty pointer on scalar root");
      if (scalar_root) {
        expect_int(resolve(*scalar_root, "").value_or(value{}), 5,
                   "scalar root replaced");
      }
      expect_pointer_error(set(scalar, "/0", n5),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/0",
                           "scalar root nonempty pointer");

      // Decoded token-sequence overloads.
      const token_sequence tokens{"obj", "x/y"};
      auto token_set = set(original, tokens, n12);
      check(token_set.has_value(), "token sequence set");
      if (token_set) {
        expect_int(resolve(*token_set, "/obj/x~1y").value_or(value{}), 12,
                   "token sequence updated value");
      }
      const token_sequence array_tokens{"a", "1"};
      auto token_array = set(original, array_tokens, n12);
      check(token_array.has_value(), "token sequence array set");
      if (token_array) {
        expect_int(resolve(*token_array, "/a/1").value_or(value{}), 12,
                   "token sequence array value");
      }
      auto token_root = set(original, token_sequence{}, n5);
      check(token_root.has_value(), "empty token sequence replaces root");
      if (token_root) {
        expect_int(resolve(*token_root, "").value_or(value{}), 5,
                   "root replaced through tokens");
      }
      expect_pointer_error(set(original, token_sequence{"missing"}, n5),
                           error_code::missing_key,
                           "missing key 'missing'", "/missing",
                           "token sequence missing key path");
      expect_pointer_error(set(original, token_sequence{"a", "01"}, n5),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/a/01",
                           "token sequence array index path");

      // Exact error contract and zero location.
      expect_pointer_error(set(original, "/missing", n5),
                           error_code::missing_key,
                           "missing key 'missing'", "/missing",
                           "set missing key");
      expect_pointer_error(set(original, "/a/2", n5),
                           error_code::out_of_range,
                           "array index out of range", "/a/2",
                           "set out of range");
      expect_pointer_error(set(original, "/a/01", n5),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/a/01",
                           "set invalid array index");
      expect_pointer_error(set(original, "/a/-", n5),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/a/-",
                           "set dash array index");
      expect_pointer_error(set(original, "/a/0/x", n5),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/a/0/x",
                           "set scalar traversal");
      expect_pointer_error(set(original, "/s/deeper", n5),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/s/deeper",
                           "set string traversal");
      expect_pointer_error(set(original, "/missing/a~2", n5),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/missing/a~2",
                           "set prevalidates escapes");
      expect_pointer_error(set(original, "a/0", n5),
                           error_code::invalid_pointer,
                           "pointer must start with '/'", "a/0",
                           "set missing leading slash");
      const std::string missing_nul{"/obj/a\0c", 8};
      std::string missing_nul_message = "missing key '";
      missing_nul_message.append("a\0c", 3);
      missing_nul_message += "'";
      expect_pointer_error(set(original, missing_nul, n5),
                           error_code::missing_key, missing_nul_message,
                           missing_nul, "set missing NUL key");

      // Invalid root and replacement handles.
      const document invalid_doc;
      expect_pointer_error(set(invalid_doc, "/a", n5),
                           error_code::missing_key, "invalid root value",
                           "/a", "set invalid document root");
      expect_pointer_error(set(invalid_doc, "", n5),
                           error_code::missing_key, "invalid root value",
                           "", "set invalid document empty root");
      expect_pointer_error(set(invalid_doc, "~2", n5),
                           error_code::missing_key, "invalid root value",
                           "~2", "set invalid root before syntax");
      const value invalid_value;
      expect_pointer_error(set(invalid_value, "/a", n5),
                           error_code::missing_key, "invalid root value",
                           "/a", "set invalid value root");
      const value invalid_replacement;
      expect_pointer_error(set(original, "/a/0", invalid_replacement),
                           error_code::type_mismatch,
                           "invalid replacement value", "/a/0",
                           "set invalid replacement");
      expect_pointer_error(
          set(original, token_sequence{"a", "0"}, invalid_replacement),
          error_code::type_mismatch, "invalid replacement value", "/a/0",
          "set invalid replacement through tokens");
      expect_pointer_error(set(original, "", invalid_replacement),
                           error_code::type_mismatch,
                           "invalid replacement value", "",
                           "set invalid replacement at root");

      // Duplicate-key documents preserve stored members and update the first
      // member selected by value::find.
      reflect::engine::builder duplicate_builder;
      const std::uint32_t first_dup =
          duplicate_builder.make_int64(1);
      const std::uint32_t second_dup =
          duplicate_builder.make_int64(2);
      const std::uint32_t other =
          duplicate_builder.make_int64(3);
      const std::uint32_t duplicate_root =
          duplicate_builder.make_object(
              {{"a", first_dup}, {"a", second_dup}, {"b", other}});
      const document duplicates =
          duplicate_builder.finish(duplicate_root);
      auto duplicate_set =
          set(duplicates, "/a", values.root()["n9"]);
      check(duplicate_set.has_value(), "set low-level duplicate key");
      if (duplicate_set) {
        check(duplicate_set->root().size() == 3,
              "duplicate members preserved");
        check(duplicate_set->root().key_at(0) == "a",
              "first duplicate key retained");
        check(duplicate_set->root().key_at(1) == "a",
              "second duplicate key retained");
        check(duplicate_set->root().key_at(2) == "b",
              "following key retained");
        expect_int(resolve(*duplicate_set, "/a").value_or(value{}), 9,
                   "first duplicate replaced for resolution");
        expect_int(duplicate_set->root()[1], 2,
                   "second duplicate value preserved");
        expect_int(resolve(duplicates, "/a").value_or(value{}), 1,
                   "source duplicate document unchanged");
      }
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      const document parsed_duplicates =
          parse_ok(R"json({"a":1,"b":2,"a":3})json", first_wins);
      auto parsed_set =
          set(parsed_duplicates, "/a", values.root()["n9"]);
      check(parsed_set.has_value(), "set parsed duplicate key");
      if (parsed_set) {
        check(parsed_set->root().size() == 2,
              "parsed duplicate policy keeps member count");
        expect_int(resolve(*parsed_set, "/a").value_or(value{}), 9,
                   "parsed duplicate update");
      }
    }};

// @test api.pointer.shared_walker_parity
[[maybe_unused]] static const registrar test_pointer_shared_walker_parity{
    "api.pointer.shared_walker_parity", [] {
      const document doc = parse_ok(
          R"json({"a/b":{"c~d":[0,1],"":2},)json"
          R"json("long~key/with~tildes":4})json");
      expect_int(resolve(doc, "/a~1b/c~0d/1").value_or(value{}), 1,
                 "mixed escaped object and array traversal");
      expect_int(resolve(doc, "/a~1b/").value_or(value{}), 2,
                 "escaped object empty trailing token");
      const std::string long_key = "long~key/with~tildes";
      const std::string long_pointer = "/long~0key~1with~0tildes";
      expect_int(resolve(doc, long_pointer).value_or(value{}), 4,
                 "long escaped key traversal");
      expect_tokens(parse_pointer_ok(long_pointer), {long_key},
                    "long escaped key parse");
      check(format(token_sequence{long_key}) == long_pointer,
            "long escaped key format roundtrip");
      check(find(doc, long_pointer).has_value(),
            "long escaped key find");
      check(contains(doc, long_pointer),
            "long escaped key contains");

      expect_pointer_error(resolve(doc, "/a~1b/c~0d/01"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer",
                           "/a~1b/c~0d/01",
                           "escaped path invalid array index");
      expect_pointer_error(resolve(doc, "/a~1b/c~0d/-"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer",
                           "/a~1b/c~0d/-",
                           "escaped path dash index");
      expect_pointer_error(resolve(doc, "/a~1b/c~0d/0/x"),
                           error_code::type_mismatch,
                           "pointer step into scalar value",
                           "/a~1b/c~0d/0/x",
                           "escaped path scalar traversal");
      expect_pointer_error(resolve(doc, "/missing/a~0b~1c~0d"),
                           error_code::missing_key,
                           "missing key 'missing'",
                           "/missing/a~0b~1c~0d",
                           "escaped path missing key");
      expect_pointer_error(resolve(doc, "/a~1b/x~2"),
                           error_code::invalid_pointer,
                           "invalid pointer escape", "/a~1b/x~2",
                           "escaped path invalid escape");
      const token_sequence long_tokens{long_key};
      expect_pointer_error(
          set(doc, token_sequence{"a/b", "c~d", "01"},
              doc.root()["a/b"]["c~d"][0]),
          error_code::invalid_pointer,
          "invalid array index in pointer", "/a~1b/c~0d/01",
          "token path invalid array index");
      expect_pointer_error(
          set(doc, token_sequence{"a/b", "c~d", "1"}, value{}),
          error_code::type_mismatch, "invalid replacement value",
          "/a~1b/c~0d/1", "token path formatted error path");
      check(set(doc, long_tokens, doc.root()["a/b"]["c~d"][0]).has_value(),
            "token path set with long escaped token");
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

// @test api.pointer.recovered_query_error_parity
[[maybe_unused]] static const registrar test_pointer_recovered_query_parity{
    "api.pointer.recovered_query_error_parity", [] {
      const document doc = parse_ok(
          R"json({"a":[1,2],"s":"text","obj":{"x/y":7,"~key":8,"":9,)json"
          R"json("a\u0000b":10},"mix":{"arr":[{"k":"v"}],"flag":true}})json");
      const document values = parse_ok(
          R"json({"v":42,"arr":[3,4],"obj":{"k":5},"nil":null})json");
      const value replacement = values.root()["v"];
      const std::string original_text = reflect::json::stringify(doc);
      const auto same_error = [](const error& left, const error& right,
                                 std::string_view what) {
        if (left.code != right.code ||
            std::string_view{left.message} != right.message ||
            std::string_view{left.path} != right.path ||
            left.offset != right.offset || left.line != right.line ||
            left.column != right.column) {
          fail(std::string{what} + ": pointer error parity mismatch");
        }
      };
      const auto same_value = [](const value& left, const value& right,
                                 auto&& self) -> bool {
        if (left.type() != right.type()) {
          return false;
        }
        switch (left.type()) {
          case reflect::engine::kind::null_value:
            return true;
          case reflect::engine::kind::boolean:
            return left.as_bool() == right.as_bool();
          case reflect::engine::kind::integer:
            return left.as_int64() == right.as_int64();
          case reflect::engine::kind::floating:
            return left.as_double() == right.as_double();
          case reflect::engine::kind::string:
            return left.as_string() == right.as_string();
          case reflect::engine::kind::array:
            if (left.size() != right.size()) {
              return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i) {
              if (!self(left[i], right[i], self)) {
                return false;
              }
            }
            return true;
          case reflect::engine::kind::object:
            if (left.size() != right.size()) {
              return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i) {
              if (left.key_at(i) != right.key_at(i) ||
                  !self(left[i], right[i], self)) {
                return false;
              }
            }
            return true;
        }
        return false;
      };
      const std::string valid_pointers[] = {
          "",          "/a",          "/a/0",      "/a/1",
          "/s",        "/obj",        "/obj/",     "/obj/x~1y",
          "/obj/~0key", "/mix",       "/mix/arr",  "/mix/arr/0",
          "/mix/arr/0/k", "/mix/flag",
      };
      for (const std::string& pointer : valid_pointers) {
        const token_sequence tokens = parse_pointer_ok(pointer);
        expect_eq_text(format(tokens), pointer, "format roundtrip");
        auto doc_resolved = resolve(doc, pointer);
        auto root_resolved = resolve(doc.root(), pointer);
        check(doc_resolved.has_value() == root_resolved.has_value(),
              "resolve success parity: " + pointer);
        if (doc_resolved && root_resolved) {
          check(same_value(*doc_resolved, *root_resolved, same_value),
                "resolve value parity: " + pointer);
        }
        check(find(doc, pointer).has_value() ==
                  find(doc.root(), pointer).has_value(),
              "find success parity: " + pointer);
        check(contains(doc, pointer) == contains(doc.root(), pointer),
              "contains parity: " + pointer);
        auto doc_set = set(doc, pointer, replacement);
        auto token_set = set(doc, tokens, replacement);
        check(doc_set.has_value() == token_set.has_value(),
              "set success parity: " + pointer);
        if (doc_set && token_set) {
          expect_eq_text(reflect::json::stringify(*doc_set),
                         reflect::json::stringify(*token_set),
                         "set document parity: " + pointer);
        }
        auto value_set = set(doc.root(), pointer, replacement);
        auto value_token_set = set(doc.root(), tokens, replacement);
        check(value_set.has_value() && value_token_set.has_value(),
              "value set parity: " + pointer);
        if (value_set && value_token_set) {
          expect_eq_text(reflect::json::stringify(*value_set),
                         reflect::json::stringify(*value_token_set),
                         "value set byte parity: " + pointer);
        }
      }
      const std::string failing_pointers[] = {
          "/missing", "/a/2", "/a/01", "/a/-", "/a/0/x",
          "/s/deeper", "/obj/missing", "/mix/arr/0/k/deep",
          "/mix/arr/1", "/mix/flag/x",
      };
      for (const std::string& pointer : failing_pointers) {
        const token_sequence tokens = parse_pointer_ok(pointer);
        auto doc_error = resolve(doc, pointer);
        auto root_error = resolve(doc.root(), pointer);
        check(!doc_error && !root_error, "failing resolve: " + pointer);
        if (!doc_error && !root_error) {
          same_error(doc_error.error(), root_error.error(),
                     "resolve error parity: " + pointer);
        }
        auto doc_set = set(doc, pointer, replacement);
        auto token_set = set(doc, tokens, replacement);
        check(!doc_set && !token_set, "failing set: " + pointer);
        if (!doc_set && !token_set) {
          same_error(doc_set.error(), token_set.error(),
                     "set error parity: " + pointer);
        }
        check(!find(doc, pointer).has_value() &&
                  !find(doc.root(), pointer).has_value(),
              "failing find parity: " + pointer);
        check(!contains(doc, pointer) &&
                  !contains(doc.root(), pointer),
              "failing contains parity: " + pointer);
      }
      expect_eq_text(reflect::json::stringify(doc), original_text,
               "query and set preserve source document");
      const std::string nul_key{"a\0b", 3};
      const token_sequence special_tokens{std::string{}, "a/b", "m~n", nul_key};
      const std::string special_pointer = format(special_tokens);
      expect_tokens(parse_pointer_ok(special_pointer), special_tokens,
                    "special token roundtrip");
      expect_pointer_error(set(doc, token_sequence{"obj", "a/b"}, replacement),
                           error_code::missing_key, "missing key 'a/b'",
                           "/obj/a~1b", "token set missing escaped key");
      expect_pointer_error(set(doc, token_sequence{"a", "00"}, replacement),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/a/00",
                           "token set leading zero index");
      std::string missing_nul_message = "missing key '";
      missing_nul_message.append("a\0c", 3);
      missing_nul_message += "'";
      expect_pointer_error(
          set(doc, std::string_view{"/obj/a\0c", 8}, replacement),
          error_code::missing_key, missing_nul_message,
          std::string_view{"/obj/a\0c", 8},
          "string set missing NUL key path");
      const value invalid_value;
      expect_pointer_error(set(doc, token_sequence{"s"}, invalid_value),
                           error_code::type_mismatch,
                           "invalid replacement value", "/s",
                           "token set invalid replacement");
      expect_pointer_error(set(doc, "", invalid_value),
                           error_code::type_mismatch,
                           "invalid replacement value", "",
                           "token set invalid root replacement");
    }};

}  // namespace
