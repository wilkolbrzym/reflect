#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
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

std::optional<std::size_t> reference_array_index(
    std::string_view token) {
  if (token.empty() || (token.size() > 1 && token.front() == '0')) {
    return std::nullopt;
  }
  std::size_t parsed = 0;
  for (const char character : token) {
    if (character < '0' || character > '9') {
      return std::nullopt;
    }
    const std::size_t digit =
        static_cast<std::size_t>(character - '0');
    if (parsed > (std::numeric_limits<std::size_t>::max() - digit) / 10U) {
      return std::nullopt;
    }
    parsed = parsed * 10U + digit;
  }
  return parsed;
}

// Reference traversal through the public token-sequence parser. This mirrors
// the previous token-vector resolver so tests can verify that streaming
// resolution preserves every result and diagnostic.
reflect::engine::result<value> reference_resolve(const document& doc,
                                        std::string_view pointer) {
  const value root = doc.root();
  if (!root.valid()) {
    return std::unexpected<error>{error{
        0, "invalid root value", error_code::missing_key, 0, 0,
        std::string{pointer}}};
  }
  auto parsed = parse(pointer);
  if (!parsed) {
    return std::unexpected<error>{parsed.error()};
  }
  value current = root;
  for (const std::string& token : *parsed) {
    if (current.is_object()) {
      std::optional<value> next = current.find(token);
      if (!next.has_value()) {
        return std::unexpected<error>{error{
            0, "missing key '" + token + "'", error_code::missing_key, 0, 0,
            std::string{pointer}}};
      }
      current = *next;
    } else if (current.is_array()) {
      const std::optional<std::size_t> index =
          reference_array_index(token);
      if (!index.has_value()) {
        return std::unexpected<error>{error{
            0, "invalid array index in pointer",
            error_code::invalid_pointer, 0, 0, std::string{pointer}}};
      }
      if (*index >= current.size()) {
        return std::unexpected<error>{error{
            0, "array index out of range", error_code::out_of_range, 0, 0,
            std::string{pointer}}};
      }
      current = current[*index];
    } else {
      return std::unexpected<error>{error{
          0, "pointer step into scalar value", error_code::type_mismatch, 0,
          0, std::string{pointer}}};
    }
  }
  return current;
}

void expect_reference_match(const document& doc, std::string_view pointer,
                            std::string_view what) {
  auto actual = resolve(doc, pointer);
  auto expected = reference_resolve(doc, pointer);
  if (actual.has_value() != expected.has_value()) {
    fail(std::string{what} +
         ": resolve and token-sequence reference disagree on success for " +
         quote(pointer));
  }
  if (actual) {
    const std::string actual_text = reflect::json::stringify(*actual);
    const std::string expected_text = reflect::json::stringify(*expected);
    if (actual_text != expected_text) {
      fail(std::string{what} + ": resolved value differs for " +
           quote(pointer) + ": got " + quote(actual_text) + ", expected " +
           quote(expected_text));
    }
  } else {
    const error& got = actual.error();
    const error& want = expected.error();
    if (got.code != want.code || got.message != want.message ||
        got.path != want.path || got.offset != want.offset ||
        got.line != want.line || got.column != want.column) {
      fail(std::string{what} + ": error differs for " + quote(pointer) +
           ": got " + reflect::test::describe(got) + ", expected " +
           reflect::test::describe(want));
    }
  }
  if (find(doc, pointer).has_value() != actual.has_value()) {
    fail(std::string{what} + ": find disagrees with resolve for " +
         quote(pointer));
  }
  if (contains(doc, pointer) != actual.has_value()) {
    fail(std::string{what} + ": contains disagrees with resolve for " +
         quote(pointer));
  }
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

      // Invalid escapes at the start, middle, end, and across token
      // boundaries, including multiple escapes and embedded NUL bytes.
      const std::string positional[] = {
          "/~2",
          "/a~2",
          "/a/b~2",
          "/a/b/c~",
          "/~0~",
          "/~1~2",
          "/a~0/~1b/~2c",
          "/a~0b/~1c/~0~",
          "/a/~2/b",
          "/~0/~1/~2",
          "/~2/~9",
          "/~0~1~2",
          "/a~0b~1c~2",
          std::string{"/a\0~2/b\0~3", 10},
          std::string{"/~0\0~2", 6},
      };
      for (const std::string& pointer : positional) {
        expect_pointer_error(parse(pointer), error_code::invalid_pointer,
                             "invalid pointer escape", pointer,
                             "parse positional invalid escape");
      }

      // A late invalid escape after a wide valid prefix must still fail with
      // the exact raw path and no partial result.
      std::string wide_invalid;
      for (std::size_t index = 0; index < 512; ++index) {
        wide_invalid += "/k~0";
      }
      wide_invalid += "/tail~2";
      expect_pointer_error(parse(wide_invalid),
                           error_code::invalid_pointer,
                           "invalid pointer escape", wide_invalid,
                           "parse wide late invalid escape");
      const std::string wide_middle_invalid =
          "/k0/k1/~2" + std::string(512, '/');
      expect_pointer_error(parse(wide_middle_invalid),
                           error_code::invalid_pointer,
                           "invalid pointer escape", wide_middle_invalid,
                           "parse wide middle invalid escape");

      // Syntax validation runs before traversal, so an invalid escape in a
      // later token wins over an earlier malformed array index, missing key,
      // or scalar step, matching resolve's documented error order.
      const document priority_doc =
          parse_ok(R"json({"arr":[1,2],"obj":{"k":3},"scalar":4})json");
      const struct {
        std::string pointer;
        const char* what;
      } priority[] = {
          {"/arr/01/~2", "invalid escape after leading-zero index"},
          {"/arr/9/~2", "invalid escape after out-of-range index"},
          {"/missing/~2", "invalid escape after missing key"},
          {"/scalar/~2", "invalid escape after scalar step"},
          {"/arr/01/x~2", "invalid escape after bad index token"},
          {"/obj/k/~0~2", "invalid escape after valid prefix"},
          {"/~2/arr/01", "invalid escape before malformed index"},
      };
      for (const auto& entry : priority) {
        expect_pointer_error(parse(entry.pointer),
                             error_code::invalid_pointer,
                             "invalid pointer escape", entry.pointer,
                             std::string{"parse priority: "} + entry.what);
        expect_pointer_error(resolve(priority_doc, entry.pointer),
                             error_code::invalid_pointer,
                             "invalid pointer escape", entry.pointer,
                             std::string{"resolve priority: "} + entry.what);
      }
      check(!find(priority_doc, "/arr/01/~2").has_value() &&
                !contains(priority_doc, "/arr/01/~2"),
            "invalid escape concealment in helpers");
    }};

// @test api.pointer.parse_unescaped_and_escaped_paths
[[maybe_unused]] static const registrar test_pointer_parse_paths{
    "api.pointer.parse_unescaped_and_escaped_paths", [] {
      // Unescaped fast path: no '~' anywhere, tokens copied byte for byte.
      const struct {
        std::string_view pointer;
        token_sequence tokens;
        const char* what;
      } unescaped[] = {
          {"/", {""}, "empty token"},
          {"//", {"", ""}, "two empty tokens"},
          {"/a/", {"a", ""}, "trailing empty token"},
          {"/a//b", {"a", "", "b"}, "interior empty token"},
          {"/0/00/01/-1/+1", {"0", "00", "01", "-1", "+1"},
           "leading zeros and numeric-looking tokens"},
          {"/%2F/$/$a", {"%2F", "$", "$a"},
           "percent and dollar bytes preserved"},
          {"/\xC3\xA9/\xE2\x82\xAC", {"\xC3\xA9", "\xE2\x82\xAC"},
           "UTF-8 bytes preserved"},
      };
      for (const auto& entry : unescaped) {
        check(entry.pointer.find('~') == std::string_view::npos,
              std::string{entry.what} + " must stay on the unescaped path");
        expect_tokens(parse_pointer_ok(entry.pointer), entry.tokens,
                      std::string{entry.what} + " parse");
        check(format(entry.tokens) == entry.pointer,
              std::string{entry.what} + " format roundtrip");
      }
      const std::string unescaped_nul{"/a\0b/c\0", 7};
      check(unescaped_nul.find('~') == std::string::npos,
            "unescaped NUL pointer has no tilde");
      expect_tokens(parse_pointer_ok(unescaped_nul),
                    {std::string{"a\0b", 3}, std::string{"c\0", 2}},
                    "unescaped embedded NUL tokens");
      const std::string long_token_pointer = "/" + std::string(4096, 'x');
      expect_tokens(parse_pointer_ok(long_token_pointer),
                    {std::string(4096, 'x')},
                    "unescaped long token");

      // Escaped path: same shapes after '~' decoding, exercising both '~0'
      // and '~1' plus empty tokens and embedded NUL bytes.
      const std::string escaped_nul{"/a\0~0b/c~1", 10};
      check(escaped_nul.find('~') != std::string::npos,
            "escaped NUL pointer has a tilde");
      expect_tokens(parse_pointer_ok(escaped_nul),
                    {std::string{"a\0~b", 4}, "c/"},
                    "escaped embedded NUL tokens");
      expect_tokens(parse_pointer_ok("/\xC3\xA9~0/\xE2\x82\xAC~1x"),
                    {"\xC3\xA9~", "\xE2\x82\xAC/x"},
                    "escaped UTF-8 tokens");
      expect_tokens(parse_pointer_ok("/0/00/01/-1/+1/~0"),
                    {"0", "00", "01", "-1", "+1", "~"},
                    "escaped numeric-looking and tilde tokens");

      // Wide pointers on both paths: 1024 tokens with empty tokens mixed in.
      std::string wide_unescaped;
      std::string wide_escaped;
      token_sequence wide_unescaped_tokens;
      token_sequence wide_escaped_tokens;
      for (std::size_t index = 0; index < 1024; ++index) {
        const std::string suffix =
            index % 7 == 0 ? std::string{""}
                           : "k" + std::to_string(index);
        wide_unescaped += "/" + suffix;
        wide_unescaped_tokens.push_back(suffix);
        const bool empty_escaped = index % 5 == 0;
        const std::string escaped_token =
            empty_escaped ? std::string{} : "a/b~c" + std::to_string(index);
        const std::string escaped_encoded =
            empty_escaped ? std::string{}
                          : "a~1b~0c" + std::to_string(index);
        wide_escaped += "/" + escaped_encoded;
        wide_escaped_tokens.push_back(escaped_token);
      }
      expect_tokens(parse_pointer_ok(wide_unescaped),
                    wide_unescaped_tokens,
                    "wide unescaped pointer with empty tokens");
      expect_tokens(parse_pointer_ok(wide_escaped), wide_escaped_tokens,
                    "wide escaped pointer with empty tokens");

      // Deep pointers (48 tokens) on both paths.
      token_sequence deep_unescaped_tokens;
      token_sequence deep_escaped_tokens;
      std::string deep_unescaped;
      std::string deep_escaped;
      for (std::size_t level = 0; level < 48; ++level) {
        const std::string plain = "k" + std::to_string(level);
        deep_unescaped += "/" + plain;
        deep_unescaped_tokens.push_back(plain);
        const std::string escaped = "a/b~c" + std::to_string(level);
        deep_escaped += "/a~1b~0c" + std::to_string(level);
        deep_escaped_tokens.push_back(escaped);
      }
      expect_tokens(parse_pointer_ok(deep_unescaped), deep_unescaped_tokens,
                    "deep unescaped pointer");
      expect_tokens(parse_pointer_ok(deep_escaped), deep_escaped_tokens,
                    "deep escaped pointer");
      const std::string long_escaped_pointer =
          "/" + std::string(2048, 'y') + "~0" + std::string(2048, 'z');
      expect_tokens(parse_pointer_ok(long_escaped_pointer),
                    {std::string(2048, 'y') + "~" +
                     std::string(2048, 'z')},
                    "long escaped token");

      // Error priority: missing leading slash wins over invalid escapes,
      // including pointers whose only tilde is an invalid escape.
      const std::string_view bad_starters[] = {"~2", "x~2", "x/y~2",
                                               "~0~2"};
      for (const std::string_view pointer : bad_starters) {
        expect_pointer_error(parse(pointer), error_code::invalid_pointer,
                             "pointer must start with '/'", pointer,
                             std::string{"parse bad starter "} +
                                 quote(pointer));
      }

      // Invalid escapes fail before any token work and preserve the exact
      // raw pointer path on both long unescaped-prefix and escaped-prefix
      // inputs.
      std::string long_plain_then_invalid = "/" + std::string(1024, 'p');
      for (std::size_t index = 0; index < 64; ++index) {
        long_plain_then_invalid += "/k" + std::to_string(index);
      }
      long_plain_then_invalid += "/tail~2";
      expect_pointer_error(parse(long_plain_then_invalid),
                           error_code::invalid_pointer,
                           "invalid pointer escape",
                           long_plain_then_invalid,
                           "invalid escape after long unescaped prefix");
      const std::string escaped_prefix_invalid =
          "/a~0b~1c/~2/" + std::string(256, 'q');
      expect_pointer_error(parse(escaped_prefix_invalid),
                           error_code::invalid_pointer,
                           "invalid pointer escape",
                           escaped_prefix_invalid,
                           "invalid escape after escaped prefix");
      const std::string nul_invalid_escaped{"/a~0\0~2", 7};
      expect_pointer_error(parse(nul_invalid_escaped),
                           error_code::invalid_pointer,
                           "invalid pointer escape", nul_invalid_escaped,
                           "invalid escape after escaped NUL");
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

// @test api.pointer.resolve_streaming_edge_cases
[[maybe_unused]] static const registrar test_pointer_resolve_edge_cases{
    "api.pointer.resolve_streaming_edge_cases", [] {
      const document doc = parse_ok(
          R"json({"":0,"/":1,"~":2,"~1":3,"~01":4,)json"
          R"json("arr":[{"k":10},{"k":20}],"scalar":7,)json"
          R"json("a/b":{"m~n":8},"~key":9,"/key":10})json");
      auto root = resolve(doc, "");
      if (!root) {
        fail("empty pointer resolve failed: " +
             reflect::test::describe(root.error()));
      }
      check(root->valid() && root->is_object() && root->size() == 10,
            "empty pointer selects object root");
      expect_resolve_int(doc, "/", 0, "empty token key");
      expect_resolve_int(doc, "/~0", 2, "escaped tilde key");
      expect_resolve_int(doc, "/~1", 1, "escaped slash key");
      expect_resolve_int(doc, "/~01", 3, "tilde-one literal key");
      expect_resolve_int(doc, "/~0key", 9, "escaped tilde prefix key");
      expect_resolve_int(doc, "/~1key", 10, "escaped slash prefix key");
      expect_resolve_int(doc, "/a~1b/m~0n", 8,
                         "nested escaped tokens");
      expect_pointer_error(resolve(doc, "/~0~1"),
                           error_code::missing_key, "missing key '~/'",
                           "/~0~1", "missing escaped token");

      const document empty_doc = parse_ok(R"json({"":{"":5}})json");
      expect_resolve_int(empty_doc, "//", 5, "two empty tokens");
      expect_pointer_error(resolve(empty_doc, "///"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "///",
                           "empty token through scalar");

      const char* invalid_escapes[] = {
          "/~", "/~2", "/a~", "/a~1~", "/a~2/b", "//~x", "/a/x~9",
      };
      for (const char* pointer : invalid_escapes) {
        expect_pointer_error(resolve(doc, pointer),
                             error_code::invalid_pointer,
                             "invalid pointer escape", pointer,
                             "invalid escape " + quote(pointer));
      }
      expect_pointer_error(resolve(doc, "bad~2"),
                           error_code::invalid_pointer,
                           "pointer must start with '/'", "bad~2",
                           "leading slash checked before escape");

      expect_resolve_int(doc, "/arr/0/k", 10, "array object element");
      expect_resolve_int(doc, "/arr/1/k", 20, "array second element");
      expect_pointer_error(resolve(doc, "/arr/2"),
                           error_code::out_of_range,
                           "array index out of range", "/arr/2",
                           "array index at size");
      expect_pointer_error(resolve(doc, "/arr/01"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/01",
                           "leading zero array index");
      expect_pointer_error(resolve(doc, "/arr/00"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/00",
                           "double zero array index");
      expect_pointer_error(resolve(doc, "/arr/-"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/-",
                           "dash array index");
      expect_pointer_error(resolve(doc, "/arr/+1"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/+1",
                           "plus array index");
      expect_pointer_error(resolve(doc, "/arr/1.0"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/1.0",
                           "decimal array index");
      expect_pointer_error(resolve(doc, "/arr/"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer", "/arr/",
                           "empty array index");
      expect_pointer_error(resolve(doc, "/arr/18446744073709551616"),
                           error_code::invalid_pointer,
                           "invalid array index in pointer",
                           "/arr/18446744073709551616",
                           "overflowing array index");
      expect_pointer_error(resolve(doc, "/arr/18446744073709551615"),
                           error_code::out_of_range,
                           "array index out of range",
                           "/arr/18446744073709551615",
                           "maximum size_t array index");
      expect_pointer_error(resolve(doc, "/scalar/x"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/scalar/x",
                           "scalar traversal");
      expect_pointer_error(resolve(doc, "/arr/0/k/x"),
                           error_code::type_mismatch,
                           "pointer step into scalar value", "/arr/0/k/x",
                           "array scalar traversal");

      const std::string nul_pointer{"/a\0b", 4};
      const document nul_doc = parse_ok(R"json({"a\u0000b":42})json");
      expect_resolve_int(nul_doc, nul_pointer, 42, "NUL key lookup");
      expect_reference_match(nul_doc, nul_pointer, "NUL differential");

      const document bytes_doc = parse_ok(
          R"json({"\u00e9":["caf\u00e9"],"\uD83D\uDE00":4})json");
      const std::string acute = "/\xC3\xA9";
      const std::string emoji = "/\xF0\x9F\x98\x80";
      expect_reference_match(bytes_doc, acute, "UTF-8 differential");
      expect_reference_match(bytes_doc, emoji, "emoji differential");
      expect_reference_match(bytes_doc, acute + "/0",
                             "UTF-8 nested differential");
    }};

// @test api.pointer.resolve_long_escaped_tokens
[[maybe_unused]] static const registrar test_pointer_resolve_long_tokens{
    "api.pointer.resolve_long_escaped_tokens", [] {
      const std::string inline_key(128, '/');
      const std::string dynamic_key(129, '/');
      const std::string tilde_key(256, '~');
      const std::string nul_key{"x/y\0z", 5};
      reflect::engine::builder builder;
      std::vector<reflect::engine::builder::object_entry> members;
      members.push_back({inline_key, builder.make_int64(11)});
      members.push_back({dynamic_key, builder.make_int64(22)});
      members.push_back({tilde_key, builder.make_int64(33)});
      members.push_back({nul_key, builder.make_int64(44)});
      const document doc =
          builder.finish(builder.make_object(std::move(members)));

      const std::string inline_pointer = format(token_sequence{inline_key});
      const std::string dynamic_pointer =
          format(token_sequence{dynamic_key});
      const std::string tilde_pointer = format(token_sequence{tilde_key});
      const std::string nul_pointer = format(token_sequence{nul_key});
      check(inline_pointer.size() == 257, "inline escaped pointer length");
      check(dynamic_pointer.size() == 259,
            "dynamic escaped pointer length");
      expect_resolve_int(doc, inline_pointer, 11,
                         "escaped token at inline buffer limit");
      expect_resolve_int(doc, dynamic_pointer, 22,
                         "escaped token beyond inline buffer");
      expect_resolve_int(doc, tilde_pointer, 33,
                         "long tilde token");
      expect_resolve_int(doc, nul_pointer, 44,
                         "escaped token with NUL");
      expect_reference_match(doc, inline_pointer, "inline token reference");
      expect_reference_match(doc, dynamic_pointer,
                             "dynamic token reference");
      expect_reference_match(doc, tilde_pointer, "tilde token reference");
      expect_reference_match(doc, nul_pointer, "NUL token reference");

      const std::string missing_key(300, '/');
      const std::string missing_pointer =
          format(token_sequence{missing_key});
      std::string missing_message = "missing key '";
      missing_message += missing_key;
      missing_message += "'";
      expect_pointer_error(resolve(doc, missing_pointer),
                           error_code::missing_key, missing_message,
                           missing_pointer, "missing long escaped key");
      expect_reference_match(doc, missing_pointer,
                             "missing long escaped differential");
    }};

// @test api.pointer.resolve_matches_token_sequence_reference
[[maybe_unused]] static const registrar test_pointer_resolve_differential{
    "api.pointer.resolve_matches_token_sequence_reference", [] {
      const document doc = parse_ok(
          R"json({"":0,"/":1,"~":2,"~1":3,"~01":4,)json"
          R"json("arr":[{"k":10},{"k":20}],"scalar":7,)json"
          R"json("a/b":{"m~n":8},"a\u0000b":42,"\u00e9":["caf\u00e9"],)json"
          R"json("\uD83D\uDE00":4})json");
      const std::string nul_pointer{"/a\0b", 4};
      const std::string acute_pointer = "/\xC3\xA9";
      const std::string emoji_pointer = "/\xF0\x9F\x98\x80";
      const std::string pointers[] = {
          "",
          "/",
          "//",
          "/~0",
          "/~1",
          "/~01",
          "/~0~1",
          "/a~1b/m~0n",
          "/~",
          "/~2",
          "/a~",
          "/a~2/b",
          "/a/x~9",
          "/missing/~9",
          "/arr/9/~x",
          "bad~2",
          "~0",
          "a/b",
          "/arr/0",
          "/arr/0/k",
          "/arr/1/k",
          "/arr/2",
          "/arr/01",
          "/arr/00",
          "/arr/-",
          "/arr/+1",
          "/arr/-1",
          "/arr/",
          "/arr/1.0",
          "/arr/18446744073709551615",
          "/arr/18446744073709551616",
          "/missing",
          "/scalar",
          "/scalar/x",
          "/arr/0/k/x",
          nul_pointer,
          acute_pointer,
          acute_pointer + "/0",
          emoji_pointer,
      };
      for (const std::string& pointer : pointers) {
        expect_reference_match(doc, pointer, "edge document reference");
      }

      const document empty_doc = parse_ok(R"json({"":{"":5}})json");
      expect_reference_match(empty_doc, "", "empty document root");
      expect_reference_match(empty_doc, "/", "empty document one token");
      expect_reference_match(empty_doc, "//", "empty document two tokens");
      expect_reference_match(empty_doc, "///",
                             "empty document scalar step");

      const document scalar_docs[] = {
          parse_ok("null"),
          parse_ok("true"),
          parse_ok("5"),
          parse_ok("\"text\""),
      };
      for (const document& scalar_doc : scalar_docs) {
        expect_reference_match(scalar_doc, "", "scalar empty pointer");
        expect_reference_match(scalar_doc, "/0", "scalar step");
      }

      const document last_wins_doc =
          parse_ok(R"json({"a":1,"b":2,"a":3})json");
      parse_options first_wins;
      first_wins.duplicates = duplicate_keys::first_wins;
      const document first_wins_doc =
          parse_ok(R"json({"a":1,"b":2,"a":3})json", first_wins);
      expect_reference_match(last_wins_doc, "/a", "last_wins duplicate");
      expect_reference_match(first_wins_doc, "/a", "first_wins duplicate");

      reflect::engine::builder duplicate_builder;
      const std::uint32_t first = duplicate_builder.make_int64(1);
      const std::uint32_t second = duplicate_builder.make_int64(2);
      const std::uint32_t duplicate_root =
          duplicate_builder.make_object({{"a", first}, {"a", second}});
      const document duplicate_doc =
          duplicate_builder.finish(duplicate_root);
      expect_reference_match(duplicate_doc, "/a",
                             "low-level duplicate first member");
      expect_reference_match(duplicate_doc, "/missing",
                             "low-level duplicate missing");

      value invalid_value;
      auto invalid_actual = resolve(invalid_value, "/a");
      auto invalid_expected = reference_resolve(
          document{}, "/a");
      check(!invalid_actual.has_value() && !invalid_expected.has_value(),
            "invalid root failures");
      if (!invalid_actual.has_value() && !invalid_expected.has_value()) {
        check(invalid_actual.error().code == error_code::missing_key &&
                  invalid_actual.error().message == "invalid root value" &&
                  invalid_actual.error().path == "/a" &&
                  invalid_actual.error().code == invalid_expected.error().code &&
                  invalid_actual.error().message ==
                      invalid_expected.error().message &&
                  invalid_actual.error().path == invalid_expected.error().path,
              "invalid root error parity");
      }
      check(!find(invalid_value, "").has_value() &&
                !contains(invalid_value, ""),
            "invalid value helpers");

      constexpr std::size_t deep_levels = 128;
      reflect::engine::builder deep_builder;
      std::uint32_t deep_root = deep_builder.make_int64(88);
      for (std::size_t level = 0; level < deep_levels; ++level) {
        deep_root = deep_builder.make_object({{"k", deep_root}});
      }
      const document deep_doc = deep_builder.finish(deep_root);
      const std::string deep_pointer =
          format(token_sequence(deep_levels, "k"));
      expect_reference_match(deep_doc, deep_pointer, "deep path reference");
      expect_reference_match(deep_doc, deep_pointer + "/x",
                             "deep path scalar reference");

      constexpr std::size_t wide_count = 256;
      reflect::engine::builder wide_builder;
      std::vector<std::string> wide_keys;
      wide_keys.reserve(wide_count);
      std::vector<reflect::engine::builder::object_entry> wide_members;
      wide_members.reserve(wide_count);
      for (std::size_t index = 0; index < wide_count; ++index) {
        wide_keys.push_back("key" + std::to_string(index));
        wide_members.push_back(
            {wide_keys.back(),
             wide_builder.make_int64(static_cast<std::int64_t>(index))});
      }
      const document wide_doc = wide_builder.finish(
          wide_builder.make_object(std::move(wide_members)));
      expect_reference_match(wide_doc, "/key0", "wide object first");
      expect_reference_match(wide_doc, "/key255", "wide object last");
      expect_reference_match(wide_doc, "/key256", "wide object missing");
    }};


token_sequence reference_parse_tokens(std::string_view pointer,
                                      bool& ok,
                                      std::string& error_message) {
  ok = true;
  error_message.clear();
  if (pointer.empty()) {
    return {};
  }
  if (pointer.front() != '/') {
    ok = false;
    error_message = "pointer must start with '/'";
    return {};
  }
  token_sequence tokens;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    std::string token;
    for (std::size_t i = position; i < end; ++i) {
      const char character = pointer[i];
      if (character != '~') {
        token.push_back(character);
        continue;
      }
      if (i + 1 >= end) {
        ok = false;
        error_message = "invalid pointer escape";
        return {};
      }
      const char escape = pointer[++i];
      if (escape == '0') {
        token.push_back('~');
      } else if (escape == '1') {
        token.push_back('/');
      } else {
        ok = false;
        error_message = "invalid pointer escape";
        return {};
      }
    }
    tokens.push_back(std::move(token));
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return tokens;
}

std::string reference_format_tokens(const token_sequence& tokens) {
  std::string out;
  for (const std::string& token : tokens) {
    out.push_back('/');
    for (const char character : token) {
      if (character == '~') {
        out += "~0";
      } else if (character == '/') {
        out += "~1";
      } else {
        out.push_back(character);
      }
    }
  }
  return out;
}

void expect_parse_reference(std::string_view pointer) {
  bool reference_ok = true;
  std::string reference_error;
  const token_sequence expected =
      reference_parse_tokens(pointer, reference_ok, reference_error);
  auto actual = parse(pointer);
  if (actual.has_value() != reference_ok) {
    fail("parse/reference success mismatch for " + quote(pointer));
  }
  if (!actual) {
    expect_pointer_error(actual, error_code::invalid_pointer, reference_error,
                         pointer, "parse reference error " + quote(pointer));
    return;
  }
  expect_tokens(*actual, expected, "parse reference " + quote(pointer));
  check(format(*actual) == pointer,
        "format(parse(pointer)) reference roundtrip");
}

// @test api.pointer.parse_format_storage_edges
[[maybe_unused]] static const registrar test_pointer_parse_format_edges{
    "api.pointer.parse_format_storage_edges", [] {
      // Token pool covers empty tokens, escapes, UTF-8, embedded NUL, and
      // long tokens. Pairs exercise the reserve-and-decode parse path,
      // format escaping, and the independent reference implementation.
      std::string long_escaped;
      for (int i = 0; i < 300; ++i) {
        long_escaped += (i % 2 == 0) ? "a/" : "~b";
      }
      std::string all_bytes;
      for (int byte = 1; byte < 256; ++byte) {
        all_bytes.push_back(static_cast<char>(byte));
      }
      const token_sequence pool = {
          "",
          "a",
          "0",
          "01",
          "-",
          "~",
          "/",
          "~0",
          "~1",
          "~01",
          "a~1b~0c",
          "é",
          std::string{"x\0y", 3},
          long_escaped,
          all_bytes,
      };
      for (const std::string& first : pool) {
        for (const std::string& second : pool) {
          const token_sequence tokens = {first, second};
          const std::string expected = reference_format_tokens(tokens);
          check(format(tokens) == expected,
                "format matches reference for token pair");
          const std::string pointer = format(tokens);
          expect_parse_reference(pointer);
          const token_sequence decoded = parse_pointer_ok(pointer);
          expect_tokens(decoded, tokens, "pair roundtrip");
        }
      }

      const std::string raw_pointers[] = {
          "",
          "/",
          "//",
          "///",
          "a",
          "a/b",
          "~0",
          "/~",
          "/~2",
          "/~a",
          "/a~",
          "/a~2/b",
          "/~~0",
          "/~01~2",
          "/a~1b~0c/~01/x~0",
          std::string{"//a\0~1/~2", 9},
      };
      for (const std::string& pointer : raw_pointers) {
        expect_parse_reference(pointer);
      }

      // Wide pointers exercise reserved token-vector parsing and formatting.
      token_sequence wide;
      for (std::size_t index = 0; index < 40; ++index) {
        wide.push_back(index % 4 == 0 ? "" : "k" + std::to_string(index));
      }
      const std::string wide_pointer = format(wide);
      expect_tokens(parse_pointer_ok(wide_pointer), wide,
                    "wide token roundtrip");
      check(format(parse_pointer_ok(wide_pointer)) == wide_pointer,
            "wide pointer roundtrip");

      std::string late_invalid = wide_pointer + "/~2";
      expect_pointer_error(parse(late_invalid), error_code::invalid_pointer,
                           "invalid pointer escape", late_invalid,
                           "late invalid escape parse");

      reflect::engine::builder builder;
      std::uint32_t node = builder.make_int64(77);
      for (std::size_t level = 0; level < 40; ++level) {
        node = builder.make_object({{"k", node}});
      }
      const document deep_doc = builder.finish(node);
      for (const std::size_t depth : {31U, 32U, 33U, 40U}) {
        const std::string pointer =
            format(token_sequence(depth, "k"));
        expect_reference_match(deep_doc, pointer,
                               "deep pointer reference");
        check(resolve(deep_doc, pointer).has_value(),
              "deep pointer resolve");
      }
      const std::string missing_deep =
          format(token_sequence(39, "k")) + "/missing";
      expect_reference_match(deep_doc, missing_deep,
                             "deep pointer missing key");
      expect_pointer_error(resolve(deep_doc, missing_deep),
                           error_code::missing_key,
                           "missing key 'missing'", missing_deep,
                           "deep pointer missing error");
      const std::string invalid_deep =
          "/missing" + format(token_sequence(40, "k")) + "/~2";
      expect_reference_match(deep_doc, invalid_deep,
                             "deep pointer invalid escape");
      expect_pointer_error(resolve(deep_doc, invalid_deep),
                           error_code::invalid_pointer,
                           "invalid pointer escape", invalid_deep,
                           "deep pointer validation order");
    }};

}  // namespace
