#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include <source_location>
import reflect;
import reflect.test.harness;

namespace engine = reflect::engine;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::kind;
using reflect::json::builder;
using reflect::json::builder_options;
using reflect::json::write_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

void check(bool condition,
           std::source_location location = std::source_location::current()) {
  reflect::test::check(condition, "condition", location);
}

struct test_address {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const test_address&) {
  return std::tuple{
      reflect::engine::field{"city", &test_address::city},
      reflect::engine::field{"zip", &test_address::zip},
  };
}

struct test_profile {
  std::string name;
  int age = 0;
  bool active = false;
  double score = 0.0;
  std::vector<int> tags;
  std::optional<std::string> nickname;
  test_address address;
};

auto reflect_fields(const test_profile&) {
  return std::tuple{
      reflect::engine::field{"name", &test_profile::name},
      reflect::engine::field{"age", &test_profile::age},
      reflect::engine::field{"active", &test_profile::active},
      reflect::engine::field{"score", &test_profile::score},
      reflect::engine::field{"tags", &test_profile::tags},
      reflect::engine::field{"nickname", &test_profile::nickname},
      reflect::engine::field{"address", &test_profile::address},
  };
}

enum class test_color : int { red = 1, green = 2, blue = 3 };

auto reflect_enum(const test_color&) {
  return std::tuple{
      reflect::engine::enum_entry<test_color>{test_color::red, "red"},
      reflect::engine::enum_entry<test_color>{test_color::green, "green"},
  };
}

enum class test_plain_enum : int { low = 3, high = 9 };

enum class test_bool_enum : bool { off = false, on = true };

struct test_measurement {
  std::string label;
  double value = 0.0;
};

auto reflect_fields(const test_measurement&) {
  return std::tuple{
      reflect::engine::field{"label", &test_measurement::label},
      reflect::engine::field{"value", &test_measurement::value},
  };
}

struct test_palette {
  std::string name;
  test_color color = test_color::red;
};

auto reflect_fields(const test_palette&) {
  return std::tuple{
      reflect::engine::field{"name", &test_palette::name},
      reflect::engine::field{"color", &test_palette::color},
  };
}

struct test_empty_struct {};

auto reflect_fields(const test_empty_struct&) { return std::tuple<>{}; }

enum class test_wide_enum : std::uint64_t {
  big = std::numeric_limits<std::uint64_t>::max(),
  small = 11,
};

enum class test_negative_enum : int { negative = -5 };

struct test_throwing_reflection {
  int value = 0;
};

auto reflect_fields(const test_throwing_reflection& input) {
  if (input.value < 0) {
    throw std::invalid_argument("invalid argument hook");
  }
  return std::tuple{
      reflect::engine::field{"value", &test_throwing_reflection::value},
  };
}

struct test_throwing_runtime {
  int value = 0;
};

auto reflect_fields(const test_throwing_runtime& input) {
  if (input.value < 0) {
    throw std::runtime_error("runtime hook");
  }
  return std::tuple{
      reflect::engine::field{"value", &test_throwing_runtime::value},
  };
}

struct test_text_view {
  std::string_view text;
  int count = 0;
};

auto reflect_fields(const test_text_view&) {
  return std::tuple{
      reflect::engine::field{"text", &test_text_view::text},
      reflect::engine::field{"count", &test_text_view::count},
  };
}

test_profile sample_profile() {
  return test_profile{
      "Alice",
      30,
      true,
      9.5,
      {1, 2},
      std::string{"Al"},
      test_address{"Warsaw", 12345},
  };
}

constexpr std::string_view sample_profile_json =
    R"json({"name":"Alice","age":30,"active":true,"score":9.5,)json"
    R"json("tags":[1,2],"nickname":"Al","address":{"city":"Warsaw","zip":12345}})json";

document build_ok(builder& input) {
  auto built = input.build();
  if (!built) {
    fail("expected builder build success but got " +
         reflect::test::describe(built.error()));
  }
  return std::move(*built);
}

std::string str_ok(builder& input, const write_options& options = {}) {
  auto output = input.str(options);
  if (!output) {
    fail("expected builder str success but got " +
         reflect::test::describe(output.error()));
  }
  return std::move(*output);
}

document parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    fail("expected parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_build_error(const engine::result<document>& value,
                        error_code code, std::string_view message) {
  if (value) {
    fail("expected build failure but got " +
         quote(reflect::json::stringify(*value)));
  }
  check_eq(value.error().code, code);
  check_eq(std::string_view{value.error().message}, message);
}

void expect_str_error(const engine::result<std::string>& value,
                      error_code code, std::string_view message) {
  if (value) {
    fail("expected str failure but got " + quote(*value));
  }
  check_eq(value.error().code, code);
  check_eq(std::string_view{value.error().message}, message);
}

void expect_builder_error(const builder& input, error_code code,
                          std::string_view message) {
  check(input.failed());
  check(!input.ok());
  check_eq(input.error().code, code);
  check_eq(std::string_view{input.error().message}, message);
}

// @test builder.initial_state.defaults
[[maybe_unused]] static const registrar test_builder_initial_state_defaults{
    "builder.initial_state.defaults", [] {
      builder b;
      check(b.ok());
      check(!b.failed());
      check(b.empty());
      check(!b.complete());
      check_eq(b.depth(), std::size_t{0});
      check_eq(b.options().max_depth, std::size_t{512});
      check_eq(b.options().duplicates, duplicate_keys::reject);

      auto built = b.build();
      expect_build_error(built, error_code::syntax,
                         "cannot build: document has no root value");
      check(b.ok());
      check(!b.failed());

      auto text = b.str();
      expect_str_error(text, error_code::syntax,
                       "cannot build: document has no root value");
      check(b.ok());
      check(b.empty());
      check(!b.complete());
    }};

// @test builder.root.construction_and_reuse
[[maybe_unused]] static const registrar test_builder_root_construction_reuse{
    "builder.root.construction_and_reuse", [] {
      const auto check_root = [](builder& b, std::string_view expected) {
        check(!b.empty());
        check(b.complete());
        check_eq(b.depth(), std::size_t{0});
        const std::string output = str_ok(b);
        check_eq(output, std::string{expected});
        check(b.ok());
        check(b.empty());
        check(!b.complete());
      };

      builder scalar;
      scalar.null();
      check_root(scalar, "null");
      scalar.boolean(true);
      check_root(scalar, "true");
      scalar.integer(-42);
      check_root(scalar, "-42");
      scalar.number(1.5);
      check_root(scalar, "1.5");
      scalar.string("text");
      check_root(scalar, "\"text\"");

      scalar.begin_array().integer(1).string("two").null().end_array();
      check_root(scalar, "[1,\"two\",null]");
      scalar.begin_object()
          .key("a")
          .begin_object()
          .key("b")
          .boolean(false)
          .end_object()
          .key("c")
          .begin_array()
          .end_array()
          .end_object();
      check_root(scalar, R"({"a":{"b":false},"c":[]})");
      scalar.begin_array().end_array();
      check_root(scalar, "[]");
      scalar.begin_object().end_object();
      check_root(scalar, "{}");

      builder nested;
      nested.begin_object()
          .key("empty_object")
          .begin_object()
          .end_object()
          .key("empty_array")
          .begin_array()
          .end_array()
          .key("deep")
          .begin_object()
          .key("array")
          .begin_array()
          .begin_object()
          .end_object()
          .end_array()
          .end_object()
          .end_object();
      check_root(nested, R"({"empty_object":{},"empty_array":[],"deep":{"array":[{}]}})");

      builder reused;
      for (int round = 0; round < 4; ++round) {
        reused.begin_object()
            .key("round")
            .integer(round)
            .key("values")
            .begin_array()
            .integer(round)
            .string("v")
            .end_array()
            .end_object();
        const document doc = build_ok(reused);
        const std::string expected =
            R"({"round":)" + std::to_string(round) +
            R"(,"values":[)" + std::to_string(round) + R"(,"v"]})";
        check_eq(reflect::json::stringify(doc), expected);
        check(reused.ok());
        check(reused.empty());
        check(!reused.complete());
      }

      builder moved;
      moved.begin_object().key("x").integer(1).end_object();
      builder destination{std::move(moved)};
      check_root(destination, R"({"x":1})");
    }};

// @test builder.root.error_recovery_and_stringify
[[maybe_unused]] static const registrar test_builder_root_error_recovery{
    "builder.root.error_recovery_and_stringify", [] {
      builder b;
      auto incomplete = b.build();
      expect_build_error(incomplete, error_code::syntax,
                         "cannot build: document has no root value");
      check(b.ok() && b.empty());
      b.begin_array().integer(1).end_array();
      check_eq(str_ok(b), std::string{"[1]"});
      check(b.empty());

      b.null();
      check(b.complete());
      b.boolean(true);
      expect_builder_error(b, error_code::trailing_data,
                           "a root value is already present; call clear() "
                           "before building another");
      auto trailing_build = b.build();
      expect_build_error(trailing_build, error_code::trailing_data,
                         "a root value is already present; call clear() "
                         "before building another");
      b.clear();
      check(b.ok() && b.empty());

      b.begin_object()
          .key("empty")
          .begin_object()
          .end_object()
          .key("value")
          .number(-2.5)
          .end_object();
      write_options pretty;
      pretty.pretty = true;
      pretty.indent = 2;
      check_eq(str_ok(b, pretty),
               std::string{"{\n  \"empty\": {},\n  \"value\": -2.5\n}"});
      check(b.empty());

      b.begin_object().key("a").integer(1).end_object();
      b.clear();
      b.begin_array().begin_object().key("b").null().end_object().end_array();
      check_eq(str_ok(b), std::string{R"([{"b":null}])"});

      builder first;
      first.begin_object().key("x").integer(1).end_object();
      builder second;
      second.begin_array().integer(2).end_array();
      first = std::move(second);
      check_eq(str_ok(first), std::string{"[2]"});
    }};

// @test builder.scalar.null
[[maybe_unused]] static const registrar test_builder_scalar_null{
    "builder.scalar.null", [] {
      builder b;
      b.null();
      check(b.ok());
      check(b.complete());
      check(!b.empty());
      check_eq(b.depth(), std::size_t{0});
      const document doc = build_ok(b);
      check(doc.root().is_null());
      check_eq(doc.type(), kind::null_value);
      check_eq(reflect::json::stringify(doc), std::string{"null"});
      check(b.ok());
      check(b.empty());
      check(!b.complete());
      check_eq(reflect::json::stringify(doc.root()), std::string{"null"});
    }};

// @test builder.scalar.booleans
[[maybe_unused]] static const registrar test_builder_scalar_booleans{
    "builder.scalar.booleans", [] {
      builder b;
      b.boolean(true);
      const document yes = build_ok(b);
      check(yes.root().is_bool());
      check(yes.root().as_bool());
      check_eq(reflect::json::stringify(yes), std::string{"true"});

      b.boolean(false);
      const document no = build_ok(b);
      check(no.root().is_bool());
      check(!no.root().as_bool());
      check_eq(reflect::json::stringify(no), std::string{"false"});
    }};

// @test builder.scalar.integers
[[maybe_unused]] static const registrar test_builder_scalar_integers{
    "builder.scalar.integers", [] {
      builder b;
      const std::int64_t values[] = {
          0,
          1,
          -1,
          42,
          -42,
          std::numeric_limits<std::int64_t>::max(),
          std::numeric_limits<std::int64_t>::min(),
      };
      for (const std::int64_t value : values) {
        b.integer(value);
        const document doc = build_ok(b);
        check(doc.root().is_int64());
        check_eq(doc.root().as_int64(), value);
        check_eq(reflect::json::stringify(doc), std::to_string(value));
        const document reparsed = parse_ok(std::to_string(value));
        check_eq(reparsed.root().as_int64(), value);
      }
      check(b.ok());
      check(b.empty());
    }};

// @test builder.scalar.numbers
[[maybe_unused]] static const registrar test_builder_scalar_numbers{
    "builder.scalar.numbers", [] {
      builder b;
      b.number(1.5);
      const document first = build_ok(b);
      check(first.root().is_double());
      check_eq(first.root().as_double(), 1.5);
      check_eq(reflect::json::stringify(first), std::string{"1.5"});

      b.number(-0.25);
      auto negative = b.str();
      check(negative.has_value());
      check_eq(*negative, std::string{"-0.25"});

      b.number(0.0);
      auto zero = b.str();
      check(zero.has_value());
      check_eq(*zero, std::string{"0"});

      b.number(-0.0);
      auto negative_zero = b.str();
      check(negative_zero.has_value());
      check_eq(*negative_zero, std::string{"-0"});

      b.number(1e20);
      auto text = b.str();
      check(text.has_value());
      const document parsed = parse_ok(*text);
      check(parsed.root().is_double());
      check_eq(parsed.root().as_double(), 1e20);

      b.number(1.2345678901234567);
      const document precise = build_ok(b);
      const std::string serialized = reflect::json::stringify(precise);
      const document roundtrip = parse_ok(serialized);
      check_eq(roundtrip.root().as_double(), 1.2345678901234567);
    }};

// @test builder.scalar.nonfinite_rejected
[[maybe_unused]] static const registrar test_builder_scalar_nonfinite_rejected{
    "builder.scalar.nonfinite_rejected", [] {
      const double invalid[] = {
          std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity(),
          -std::numeric_limits<double>::infinity(),
      };
      builder b;
      for (const double value : invalid) {
        b.clear();
        b.number(value);
        expect_builder_error(b, error_code::number_out_of_range,
                             "number() requires a finite double value");
        auto built = b.build();
        expect_build_error(built, error_code::number_out_of_range,
                           "number() requires a finite double value");
        auto text = b.str();
        expect_str_error(text, error_code::number_out_of_range,
                         "number() requires a finite double value");

        b.clear();
        b.value(value);
        expect_builder_error(b, error_code::number_out_of_range,
                             "number() requires a finite double value");
      }
    }};

// @test builder.scalar.strings
[[maybe_unused]] static const registrar test_builder_scalar_strings{
    "builder.scalar.strings", [] {
      struct case_type {
        std::string input;
        std::string expected;
      };
      const case_type cases[] = {
          {"", R"json("")json"},
          {"hello world", R"json("hello world")json"},
          {R"json(a"b)json", R"json("a\"b")json"},
          {R"json(a\b)json", R"json("a\\b")json"},
          {"\b\f\n\r\t", R"json("\b\f\n\r\t")json"},
          {"\x01\x1f", R"json("\u0001\u001f")json"},
          {std::string{"a\0b", 3}, R"json("a\u0000b")json"},
          {"\xC3\xA9", "\"\xC3\xA9\""},
          {"\xF0\x9F\x98\x80", "\"\xF0\x9F\x98\x80\""},
      };
      builder b;
      for (const case_type& item : cases) {
        b.clear();
        b.string(item.input);
        const document doc = build_ok(b);
        check(doc.root().is_string());
        check_eq(doc.root().as_string(), item.input);
        check_eq(reflect::json::stringify(doc), item.expected);

        b.clear();
        b.string(item.input);
        const std::string text = str_ok(b);
        check_eq(text, item.expected);
        const document reparsed = parse_ok(text);
        check_eq(reparsed.root().as_string(), item.input);
      }
    }};

// @test builder.string.write_options
[[maybe_unused]] static const registrar test_builder_string_write_options{
    "builder.string.write_options", [] {
      builder b;
      b.begin_object()
          .key("b")
          .string("\xC3\xA9")
          .key("a")
          .string("\xF0\x9F\x98\x80")
          .end_object();
      write_options options;
      options.pretty = true;
      options.indent = 4;
      options.sort_keys = true;
      options.escape_non_ascii = true;
      options.trailing_newline = true;
      const std::string output = str_ok(b, options);
      const std::string expected =
          "{\n"
          "    \"a\": \"\\ud83d\\ude00\",\n"
          "    \"b\": \"\\u00e9\"\n"
          "}\n";
      check_eq(output, expected);
    }};

// @test builder.object.empty
[[maybe_unused]] static const registrar test_builder_object_empty{
    "builder.object.empty", [] {
      builder b;
      b.begin_object().end_object();
      const document doc = build_ok(b);
      check(doc.root().is_object());
      check_eq(doc.root().size(), std::size_t{0});
      check(doc.root().empty());
      check_eq(reflect::json::stringify(doc), std::string{"{}"});
    }};

// @test builder.object.insertion_order
[[maybe_unused]] static const registrar test_builder_object_insertion_order{
    "builder.object.insertion_order", [] {
      builder b;
      b.begin_object()
          .key("c")
          .integer(3)
          .key("a")
          .integer(1)
          .key("b")
          .integer(2)
          .end_object();
      const document doc = build_ok(b);
      const auto root = doc.root();
      check_eq(root.size(), std::size_t{3});
      check_eq(root.key_at(0), std::string_view{"c"});
      check_eq(root.key_at(1), std::string_view{"a"});
      check_eq(root.key_at(2), std::string_view{"b"});
      check_eq(root["c"].as_int64(), std::int64_t{3});
      check_eq(root["a"].as_int64(), std::int64_t{1});
      check_eq(root["b"].as_int64(), std::int64_t{2});
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"c":3,"a":1,"b":2})json"});

      b.begin_object()
          .key("c")
          .integer(3)
          .key("a")
          .integer(1)
          .key("b")
          .integer(2)
          .end_object();
      write_options sorted;
      sorted.sort_keys = true;
      check_eq(str_ok(b, sorted),
               std::string{R"json({"a":1,"b":2,"c":3})json"});
    }};

// @test builder.object.nested_mixed
[[maybe_unused]] static const registrar test_builder_object_nested_mixed{
    "builder.object.nested_mixed", [] {
      builder b;
      b.begin_object()
          .key("outer")
          .begin_object()
          .key("inner")
          .begin_array()
          .integer(1)
          .integer(2)
          .begin_object()
          .key("x")
          .null()
          .end_object()
          .end_array()
          .end_object()
          .key("flag")
          .boolean(true)
          .end_object();
      const document doc = build_ok(b);
      const std::string expected =
          R"json({"outer":{"inner":[1,2,{"x":null}]},"flag":true})json";
      check_eq(reflect::json::stringify(doc), expected);
      const auto outer = doc.root()["outer"];
      check(outer.is_object());
      const auto inner = outer["inner"];
      check(inner.is_array());
      check_eq(inner.size(), std::size_t{3});
      check_eq(inner[0].as_int64(), std::int64_t{1});
      check(inner[2].contains("x"));
      check(inner[2]["x"].is_null());
      check(doc.root()["flag"].as_bool());
    }};

// @test builder.object.empty_and_escaped_keys
[[maybe_unused]] static const registrar test_builder_object_empty_and_escaped_keys{
    "builder.object.empty_and_escaped_keys", [] {
      builder b;
      b.begin_object().key("").integer(0).end_object();
      check_eq(str_ok(b), std::string{R"json({"":0})json"});

      b.begin_object()
          .key("a\"b\\c\n")
          .string("v")
          .key("\xC3\xA9")
          .integer(1)
          .end_object();
      const std::string output = str_ok(b);
      check_eq(output, std::string{"{\"a\\\"b\\\\c\\n\":\"v\",\"\xC3\xA9\":1}"});
      const document parsed = parse_ok(output);
      check(parsed.root().contains("a\"b\\c\n"));
      check_eq(parsed.root().key_at(1), std::string_view{"\xC3\xA9"});
    }};

// @test builder.array.empty
[[maybe_unused]] static const registrar test_builder_array_empty{
    "builder.array.empty", [] {
      builder b;
      b.begin_array().end_array();
      const document doc = build_ok(b);
      check(doc.root().is_array());
      check_eq(doc.root().size(), std::size_t{0});
      check(doc.root().empty());
      check_eq(reflect::json::stringify(doc), std::string{"[]"});
    }};

// @test builder.array.mixed_values
[[maybe_unused]] static const registrar test_builder_array_mixed_values{
    "builder.array.mixed_values", [] {
      builder b;
      b.begin_array()
          .null()
          .boolean(true)
          .boolean(false)
          .integer(0)
          .integer(-5)
          .number(1.5)
          .string("x")
          .begin_array()
          .integer(1)
          .end_array()
          .begin_object()
          .key("k")
          .string("v")
          .end_object()
          .end_array();
      const document doc = build_ok(b);
      const auto root = doc.root();
      check(root.is_array());
      check_eq(root.size(), std::size_t{9});
      check(root[0].is_null());
      check_eq(root[1].as_bool(), true);
      check_eq(root[2].as_bool(), false);
      check_eq(root[3].as_int64(), std::int64_t{0});
      check_eq(root[4].as_int64(), std::int64_t{-5});
      check_eq(root[5].as_double(), 1.5);
      check_eq(root[6].as_string(), std::string_view{"x"});
      check(root[7].is_array());
      check_eq(root[7].size(), std::size_t{1});
      check(root[8].is_object());
      check_eq(root[8]["k"].as_string(), std::string_view{"v"});
      check_eq(
          reflect::json::stringify(doc),
          std::string{
              R"json([null,true,false,0,-5,1.5,"x",[1],{"k":"v"}])json"});
    }};

// @test builder.array.nested_depth
[[maybe_unused]] static const registrar test_builder_array_nested_depth{
    "builder.array.nested_depth", [] {
      builder b;
      b.begin_array()
          .begin_array()
          .begin_array()
          .begin_array()
          .integer(4)
          .end_array()
          .integer(3)
          .end_array()
          .integer(2)
          .end_array()
          .integer(1)
          .end_array();
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{"[[[[4],3],2],1]"});
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[0][0][0][0].as_int64(), std::int64_t{4});
      check_eq(doc.root()[1].as_int64(), std::int64_t{1});
    }};

// @test builder.chain.fluent_reference
[[maybe_unused]] static const registrar test_builder_chain_fluent_reference{
    "builder.chain.fluent_reference", [] {
      builder b;
      builder* returned = &b.begin_object();
      check(returned == &b);
      const std::string output =
          b.key("x")
              .integer(7)
              .key("y")
              .begin_array()
              .string("a")
              .null()
              .boolean(false)
              .end_array()
              .end_object()
              .str()
              .value();
      check_eq(output, std::string{R"json({"x":7,"y":["a",null,false]})json"});
    }};

// @test builder.object.duplicate_keys_reject
[[maybe_unused]] static const registrar test_builder_object_duplicate_keys_reject{
    "builder.object.duplicate_keys_reject", [] {
      builder b;
      b.begin_object().key("a").integer(1).key("a").integer(2);
      expect_builder_error(b, error_code::duplicate_key,
                           "duplicate object key 'a'");
      auto built = b.build();
      expect_build_error(built, error_code::duplicate_key,
                         "duplicate object key 'a'");
      b.end_object();
      expect_builder_error(b, error_code::duplicate_key,
                           "duplicate object key 'a'");

      b.clear();
      b.begin_object().key("").integer(1).key("").integer(2);
      expect_builder_error(b, error_code::duplicate_key,
                           "duplicate object key ''");

      b.clear();
      b.begin_object()
          .key("outer")
          .begin_object()
          .key("x")
          .integer(1)
          .key("x")
          .integer(2);
      expect_builder_error(b, error_code::duplicate_key,
                           "duplicate object key 'x'");
    }};

// @test builder.object.duplicate_keys_first_wins
[[maybe_unused]] static const registrar test_builder_object_duplicate_keys_first_wins{
    "builder.object.duplicate_keys_first_wins", [] {
      builder_options options;
      options.duplicates = duplicate_keys::first_wins;
      builder b(options);
      b.begin_object()
          .key("a")
          .integer(1)
          .key("b")
          .integer(2)
          .key("a")
          .integer(3)
          .key("c")
          .integer(4)
          .end_object();
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":1,"b":2,"c":4})json"});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root().key_at(2), std::string_view{"c"});

      b.begin_object()
          .key("a")
          .integer(1)
          .key("a")
          .begin_object()
          .key("discarded")
          .begin_array()
          .integer(1)
          .integer(2)
          .end_array()
          .end_object()
          .key("b")
          .integer(2)
          .end_object();
      const document nested = build_ok(b);
      check_eq(reflect::json::stringify(nested),
               std::string{R"json({"a":1,"b":2})json"});
      check_eq(nested.root().size(), std::size_t{2});
    }};

// @test builder.object.duplicate_keys_last_wins
[[maybe_unused]] static const registrar test_builder_object_duplicate_keys_last_wins{
    "builder.object.duplicate_keys_last_wins", [] {
      builder_options options;
      options.duplicates = duplicate_keys::last_wins;
      builder b(options);
      b.begin_object()
          .key("a")
          .integer(1)
          .key("b")
          .integer(2)
          .key("a")
          .number(9.5)
          .key("c")
          .integer(3)
          .end_object();
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":9.5,"b":2,"c":3})json"});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root().key_at(2), std::string_view{"c"});

      b.begin_object()
          .key("a")
          .integer(1)
          .key("a")
          .begin_array()
          .integer(7)
          .end_array()
          .end_object();
      const document replaced = build_ok(b);
      check_eq(reflect::json::stringify(replaced),
               std::string{R"json({"a":[7]})json"});
    }};

// @test builder.object.duplicate_keys_linear_threshold
[[maybe_unused]] static const registrar
    test_builder_object_duplicate_keys_linear_threshold{
        "builder.object.duplicate_keys_linear_threshold", [] {
          builder_options first_options;
          first_options.duplicates = duplicate_keys::first_wins;
          builder first(first_options);
          first.begin_object();
          for (int index = 0; index < 8; ++index) {
            first.key("k" + std::to_string(index)).integer(index);
          }
          // Duplicate at the threshold keeps the linear key list.
          first.key("k1").integer(-1);
          first.key("k8").integer(8);
          first.key("k7").integer(-2);
          first.end_object();
          const document kept = build_ok(first);
          check_eq(kept.root().size(), std::size_t{9});
          check_eq(kept.root().key_at(8), std::string_view{"k8"});
          check_eq(kept.root()["k1"].as_int64(), std::int64_t{1});
          check_eq(kept.root()["k7"].as_int64(), std::int64_t{7});

          builder_options last_options;
          last_options.duplicates = duplicate_keys::last_wins;
          builder last(last_options);
          last.begin_object();
          for (int index = 0; index < 8; ++index) {
            last.key("k" + std::to_string(index)).integer(index);
          }
          last.key("k2").integer(22);
          last.key("k8").integer(88);
          last.key("k2").integer(222);
          last.key("k0").integer(0);
          last.end_object();
          const document replaced = build_ok(last);
          check_eq(replaced.root().size(), std::size_t{9});
          check_eq(replaced.root().key_at(0), std::string_view{"k0"});
          check_eq(replaced.root().key_at(2), std::string_view{"k2"});
          check_eq(replaced.root().key_at(8), std::string_view{"k8"});
          check_eq(replaced.root()["k2"].as_int64(), std::int64_t{222});
          check_eq(replaced.root()["k3"].as_int64(), std::int64_t{3});

          builder reject;
          reject.begin_object();
          for (int index = 0; index < 8; ++index) {
            reject.key("k" + std::to_string(index)).integer(index);
          }
          reject.key("k4").integer(-1);
          expect_builder_error(reject, error_code::duplicate_key,
                               "duplicate object key 'k4'");
        }};

// @test builder.value.scalars
[[maybe_unused]] static const registrar test_builder_value_scalars{
    "builder.value.scalars", [] {
      const std::uint64_t signed_max =
          static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
      const std::uint64_t beyond = signed_max + std::uint64_t{1};
      builder b;
      b.begin_array()
          .value(nullptr)
          .value(true)
          .value(42)
          .value(-7)
          .value(static_cast<unsigned int>(5))
          .value(signed_max)
          .value(beyond)
          .value(3.5)
          .value("literal")
          .value(std::string{"owned"})
          .value(std::string_view{"view"})
          .value(static_cast<const char*>(nullptr))
          .end_array();
      const document doc = build_ok(b);
      const auto root = doc.root();
      check_eq(root.size(), std::size_t{12});
      check(root[0].is_null());
      check_eq(root[1].as_bool(), true);
      check_eq(root[2].as_int64(), std::int64_t{42});
      check_eq(root[3].as_int64(), std::int64_t{-7});
      check_eq(root[4].as_int64(), std::int64_t{5});
      check_eq(root[5].as_int64(), std::numeric_limits<std::int64_t>::max());
      check(root[6].is_double());
      check_eq(root[6].as_double(), static_cast<double>(beyond));
      check_eq(root[7].as_double(), 3.5);
      check_eq(root[8].as_string(), std::string_view{"literal"});
      check_eq(root[9].as_string(), std::string_view{"owned"});
      check_eq(root[10].as_string(), std::string_view{"view"});
      check(root[11].is_null());
    }};

// @test builder.value.reflected_struct
[[maybe_unused]] static const registrar test_builder_value_reflected_struct{
    "builder.value.reflected_struct", [] {
      const test_profile profile = sample_profile();
      builder b;
      b.value(profile);
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{sample_profile_json});
      const auto root = doc.root();
      check_eq(root["name"].as_string(), std::string_view{"Alice"});
      check_eq(root["age"].as_int64(), std::int64_t{30});
      check(root["active"].as_bool());
      check_eq(root["tags"].size(), std::size_t{2});
      check_eq(root["address"]["zip"].as_int64(), std::int64_t{12345});

      auto converted = reflect::engine::from_document<test_profile>(doc);
      check(converted.has_value());
      check_eq(converted->name, profile.name);
      check_eq(converted->age, profile.age);
      check_eq(converted->active, profile.active);
      check_eq(converted->score, profile.score);
      check_eq(converted->tags, profile.tags);
      check_eq(converted->nickname, profile.nickname);
      check_eq(converted->address.city, profile.address.city);
      check_eq(converted->address.zip, profile.address.zip);

      test_profile without_nickname = profile;
      without_nickname.nickname = std::nullopt;
      b.begin_object().key("profile").value(without_nickname).end_object();
      const std::string output = str_ok(b);
      check(output.find(R"json("nickname":null)json") != std::string::npos);
      const document parsed = parse_ok(output);
      check(parsed.root()["profile"]["nickname"].is_null());
    }};

// @test builder.value.embeds_document_and_value
[[maybe_unused]] static const registrar test_builder_value_embeds_document_and_value{
    "builder.value.embeds_document_and_value", [] {
      builder b;
      {
        const document source =
            parse_ok(R"json({"b":2,"a":[1,{"c":null}]})json");
        b.value(source);
      }
      const document copy = build_ok(b);
      check_eq(reflect::json::stringify(copy),
               std::string{R"json({"b":2,"a":[1,{"c":null}]})json"});
      check_eq(copy.root().key_at(0), std::string_view{"b"});

      const document source = parse_ok(R"json({"x":true,"y":[2,3]})json");
      b.begin_object()
          .key("sub")
          .value(source.root())
          .key("doc")
          .value(source)
          .end_object();
      const std::string output = str_ok(b);
      check_eq(
          output,
          std::string{
              R"json({"sub":{"x":true,"y":[2,3]},"doc":{"x":true,"y":[2,3]}})json"});
    }};

// @test builder.value.nonfinite_document_rejected
[[maybe_unused]] static const registrar test_builder_value_nonfinite_document_rejected{
    "builder.value.nonfinite_document_rejected", [] {
      reflect::engine::builder raw;
      const std::uint32_t number =
          raw.make_double(std::numeric_limits<double>::quiet_NaN());
      const std::uint32_t array = raw.make_array({number});
      const document bad = raw.finish(array);

      builder b;
      b.begin_object().key("bad").value(bad.root());
      expect_builder_error(b, error_code::number_out_of_range,
                           "value contains a non-finite number");
      auto built = b.build();
      expect_build_error(built, error_code::number_out_of_range,
                         "value contains a non-finite number");
    }};

// @test builder.value.depth_limit
[[maybe_unused]] static const registrar test_builder_value_depth_limit{
    "builder.value.depth_limit", [] {
      const test_profile profile = sample_profile();

      builder_options too_shallow;
      too_shallow.max_depth = 2;
      builder shallow(too_shallow);
      shallow.begin_object().key("p").value(profile).end_object();
      expect_builder_error(shallow, error_code::max_depth,
                           "maximum nesting depth exceeded");

      builder_options enough;
      enough.max_depth = 3;
      builder accepted(enough);
      accepted.begin_object().key("p").value(profile).end_object();
      const document doc = build_ok(accepted);
      check_eq(doc.root()["p"]["address"]["city"].as_string(),
               std::string_view{"Warsaw"});

      builder_options scalar_only;
      scalar_only.max_depth = 0;
      builder flat(scalar_only);
      flat.integer(7);
      const document scalar = build_ok(flat);
      check_eq(scalar.root().as_int64(), std::int64_t{7});
      flat.begin_object();
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
    }};

// @test builder.error.end_without_begin
[[maybe_unused]] static const registrar test_builder_error_end_without_begin{
    "builder.error.end_without_begin", [] {
      builder b;
      b.end_object();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_object() without matching begin_object()");
      auto built = b.build();
      expect_build_error(built, error_code::type_mismatch,
                         "end_object() without matching begin_object()");

      b.clear();
      b.end_array();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_array() without matching begin_array()");

      b.clear();
      b.begin_object();
      b.end_array();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_array() cannot close an object");

      b.clear();
      b.begin_array();
      b.end_object();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_object() cannot close an array");
    }};

// @test builder.error.key_misuse
[[maybe_unused]] static const registrar test_builder_error_key_misuse{
    "builder.error.key_misuse", [] {
      builder b;
      b.key("a");
      expect_builder_error(b, error_code::type_mismatch,
                           "key() is only valid inside an object");

      b.clear();
      b.begin_array().key("a");
      expect_builder_error(b, error_code::type_mismatch,
                           "key() is only valid inside an object");

      b.clear();
      b.begin_object().key("a").key("b");
      expect_builder_error(b, error_code::syntax,
                           "key() called before the previous key 'a' "
                           "received a value");

      b.clear();
      b.begin_object().key("a").end_object();
      expect_builder_error(b, error_code::syntax,
                           "object key 'a' has no value");

      b.clear();
      b.begin_object().integer(1);
      expect_builder_error(b, error_code::syntax,
                           "object value requires key() before the value");

      b.clear();
      b.begin_object().begin_array();
      expect_builder_error(b, error_code::syntax,
                           "object value requires key() before the value");

      b.clear();
      b.begin_object().value(42);
      expect_builder_error(b, error_code::syntax,
                           "object value requires key() before the value");
    }};

// @test builder.error.root_trailing_value
[[maybe_unused]] static const registrar test_builder_error_root_trailing_value{
    "builder.error.root_trailing_value", [] {
      builder b;
      b.integer(1);
      b.integer(2);
      expect_builder_error(
          b, error_code::trailing_data,
          "a root value is already present; call clear() before building "
          "another");
      b.null();
      b.begin_object();
      check_eq(b.depth(), std::size_t{0});
      expect_builder_error(
          b, error_code::trailing_data,
          "a root value is already present; call clear() before building "
          "another");

      b.clear();
      b.begin_array().end_array().begin_object();
      expect_builder_error(
          b, error_code::trailing_data,
          "a root value is already present; call clear() before building "
          "another");
    }};

// @test builder.error.max_depth_operations
[[maybe_unused]] static const registrar test_builder_error_max_depth_operations{
    "builder.error.max_depth_operations", [] {
      builder_options options;
      options.max_depth = 2;
      builder b(options);
      b.begin_array().begin_array().integer(1).end_array().end_array();
      const document accepted = build_ok(b);
      check_eq(reflect::json::stringify(accepted), std::string{"[[1]]"});

      b.begin_object().key("x").begin_array().begin_object();
      expect_builder_error(b, error_code::max_depth,
                           "maximum nesting depth exceeded");
      auto built = b.build();
      expect_build_error(built, error_code::max_depth,
                         "maximum nesting depth exceeded");
      b.clear();
      check(b.ok());
      check_eq(b.options().max_depth, std::size_t{2});
    }};

// @test builder.build.incomplete_is_recoverable
[[maybe_unused]] static const registrar test_builder_build_incomplete_is_recoverable{
    "builder.build.incomplete_is_recoverable", [] {
      builder b;
      b.begin_object().key("a");
      auto built = b.build();
      expect_build_error(built, error_code::syntax,
                         "cannot build: key 'a' has no value");
      check(b.ok());
      check_eq(b.depth(), std::size_t{1});

      b.integer(1);
      auto object_open = b.build();
      expect_build_error(object_open, error_code::syntax,
                         "cannot build: unclosed object");
      auto text_open = b.str();
      expect_str_error(text_open, error_code::syntax,
                       "cannot build: unclosed object");
      check(b.ok());

      b.end_object();
      const std::string output = str_ok(b);
      check_eq(output, std::string{R"json({"a":1})json"});
      check(b.ok());
      check(b.empty());

      b.begin_array().integer(2);
      auto array_open = b.build();
      expect_build_error(array_open, error_code::syntax,
                         "cannot build: unclosed array");
      b.end_array();
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc), std::string{"[2]"});
    }};

// @test builder.build.consume_and_reuse
[[maybe_unused]] static const registrar test_builder_build_consume_and_reuse{
    "builder.build.consume_and_reuse", [] {
      builder b;
      b.begin_object().key("first").boolean(true).end_object();
      const document first = build_ok(b);
      check_eq(reflect::json::stringify(first),
               std::string{R"json({"first":true})json"});
      check(b.ok());
      check(b.empty());
      check(!b.complete());

      b.integer(5);
      const document second = build_ok(b);
      check_eq(second.root().as_int64(), std::int64_t{5});
      auto empty_str = b.str();
      expect_str_error(empty_str, error_code::syntax,
                       "cannot build: document has no root value");

      write_options options;
      options.pretty = true;
      options.indent = 2;
      b.begin_array().integer(1).integer(2).end_array();
      check_eq(str_ok(b, options), std::string{"[\n  1,\n  2\n]"});
    }};

// @test builder.state.inspectors_and_clear
[[maybe_unused]] static const registrar test_builder_state_inspectors_and_clear{
    "builder.state.inspectors_and_clear", [] {
      builder_options options;
      options.duplicates = duplicate_keys::first_wins;
      options.max_depth = 8;
      builder b(options);
      check(b.ok());
      check(b.empty());
      check(b.error().message.empty());
      check_eq(b.depth(), std::size_t{0});

      b.begin_object();
      check_eq(b.depth(), std::size_t{1});
      check(!b.complete());
      b.key("a");
      b.begin_array();
      check_eq(b.depth(), std::size_t{2});
      b.integer(1);
      check_eq(b.depth(), std::size_t{2});
      b.end_array();
      check_eq(b.depth(), std::size_t{1});
      check(!b.complete());
      b.end_object();
      check_eq(b.depth(), std::size_t{0});
      check(b.complete());
      check(!b.empty());

      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":[1]})json"});

      b.begin_object().key("x").key("y");
      check(b.failed());
      check(!b.ok());
      check(!b.complete());
      check(!b.error().message.empty());
      check_eq(b.depth(), std::size_t{1});
      b.clear();
      check(b.ok());
      check(b.empty());
      check(!b.complete());
      check_eq(b.depth(), std::size_t{0});
      check(b.error().message.empty());
      check_eq(b.options().duplicates, duplicate_keys::first_wins);
      check_eq(b.options().max_depth, std::size_t{8});

      b.begin_object().key("x").integer(1).key("x").integer(2).end_object();
      const document recovered = build_ok(b);
      check_eq(reflect::json::stringify(recovered),
               std::string{R"json({"x":1})json"});
    }};

// @test builder.error.sticky_noop_after_error
[[maybe_unused]] static const registrar test_builder_error_sticky_noop_after_error{
    "builder.error.sticky_noop_after_error", [] {
      builder b;
      b.key("bad");
      const std::string message = b.error().message;
      b.begin_object();
      b.key("x");
      b.null();
      b.boolean(true);
      b.integer(1);
      b.number(2.5);
      b.string("text");
      b.value(42);
      b.end_object();
      auto built = b.build();
      if (built) {
        fail("expected latched error from build");
      }
      check_eq(b.error().code, error_code::type_mismatch);
      check_eq(b.error().message, message);
      check_eq(built.error().code, error_code::type_mismatch);
      check_eq(built.error().message, message);
      check_eq(b.depth(), std::size_t{0});
      check(b.empty());
      check(!b.complete());
    }};

// @test builder.large.deterministic_document
[[maybe_unused]] static const registrar test_builder_large_deterministic_document{
    "builder.large.deterministic_document", [] {
      builder b;
      b.begin_object();
      for (int index = 0; index < 128; ++index) {
        b.key("k" + std::to_string(index)).integer(index);
      }
      b.key("text").string(std::string(4096, 'x'));
      b.key("list").begin_array();
      for (int index = 0; index < 256; ++index) {
        b.integer(index * 2);
      }
      b.end_array();
      b.end_object();
      const std::string output = str_ok(b);
      check(output.size() > 5000U);
      const document parsed = parse_ok(output);
      check_eq(parsed.root().size(), std::size_t{130});
      check_eq(parsed.root().key_at(0), std::string_view{"k0"});
      check_eq(parsed.root().key_at(127), std::string_view{"k127"});
      check_eq(parsed.root().key_at(128), std::string_view{"text"});
      check_eq(parsed.root()["k100"].as_int64(), std::int64_t{100});
      check_eq(parsed.root()["text"].as_string().size(), std::size_t{4096});
      check_eq(parsed.root()["list"].size(), std::size_t{256});
      check_eq(parsed.root()["list"][255].as_int64(), std::int64_t{510});
      check_eq(reflect::json::stringify(parsed), output);
    }};

// @test builder.roundtrip.complex_pretty
[[maybe_unused]] static const registrar test_builder_roundtrip_complex_pretty{
    "builder.roundtrip.complex_pretty", [] {
      builder b;
      b.begin_object()
          .key("title")
          .string("line\nbreak")
          .key("items")
          .begin_array()
          .begin_object()
          .key("id")
          .integer(1)
          .key("meta")
          .begin_object()
          .key("ok")
          .boolean(true)
          .key("nothing")
          .null()
          .end_object()
          .end_object()
          .end_array()
          .key("ratio")
          .number(0.125)
          .end_object();
      const std::string compact = str_ok(b);
      const document parsed = parse_ok(compact);
      check_eq(reflect::json::stringify(parsed), compact);

      builder c(b.options());
      c.value(parsed);
      write_options pretty;
      pretty.pretty = true;
      pretty.indent = 2;
      pretty.trailing_newline = true;
      const std::string formatted = str_ok(c, pretty);
      check(formatted.back() == '\n');
      const document reparsed = parse_ok(formatted);
      check_eq(reflect::json::stringify(reparsed), compact);
    }};

// @test builder.lifetime.copies_keys_and_strings
[[maybe_unused]] static const registrar test_builder_lifetime_copies_keys_and_strings{
    "builder.lifetime.copies_keys_and_strings", [] {
      builder b;
      std::string key_name = "dynamic_key";
      std::string text = "dynamic value";
      b.begin_object().key(key_name).string(text).end_object();
      key_name.assign(32, 'x');
      text.assign(32, 'y');
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"dynamic_key":"dynamic value"})json"});
      check(doc.root().contains("dynamic_key"));
      check_eq(doc.root()["dynamic_key"].as_string(),
               std::string_view{"dynamic value"});

      b.begin_object().key(std::string{"temporary"}).integer(1).end_object();
      check_eq(str_ok(b), std::string{R"json({"temporary":1})json"});
    }};

// @test builder.lifetime.moved_builder
[[maybe_unused]] static const registrar test_builder_lifetime_moved_builder{
    "builder.lifetime.moved_builder", [] {
      builder source;
      source.begin_object().key("a").integer(1).end_object();
      builder moved(std::move(source));
      const document doc = build_ok(moved);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":1})json"});
    }};

// @test builder.state.clear_while_open_and_failed
[[maybe_unused]] static const registrar test_builder_state_clear_while_open_and_failed{
    "builder.state.clear_while_open_and_failed", [] {
      builder b;
      b.begin_object().key("a").begin_array();
      check_eq(b.depth(), std::size_t{2});
      b.clear();
      check(b.ok());
      check(b.empty());
      check_eq(b.depth(), std::size_t{0});
      b.begin_array().integer(1).end_array();
      check_eq(str_ok(b), std::string{"[1]"});

      b.begin_object().key("a").integer(1).key("a");
      check(b.failed());
      b.clear();
      check(b.ok());
      check_eq(b.depth(), std::size_t{0});
      b.begin_object().key("a").integer(2).end_object();
      check_eq(str_ok(b),
               std::string{R"json({"a":2})json"});
    }};

// @test builder.error.nested_mismatch_and_pending
[[maybe_unused]] static const registrar test_builder_error_nested_mismatch_and_pending{
    "builder.error.nested_mismatch_and_pending", [] {
      builder b;
      b.begin_object().key("a").end_array();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_array() cannot close an object");

      b.clear();
      b.begin_object().key("a").begin_array().end_object();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_object() cannot close an array");

      b.clear();
      b.begin_array().begin_object().key("x").end_array();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_array() cannot close an object");

      b.clear();
      b.begin_object().key("a");
      check_eq(b.depth(), std::size_t{1});
      b.clear();
      b.begin_object().key("b").null().end_object();
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"b":null})json"});
    }};

// @test builder.options.defensive_copy
[[maybe_unused]] static const registrar test_builder_options_defensive_copy{
    "builder.options.defensive_copy", [] {
      builder_options options;
      options.max_depth = 1;
      options.duplicates = duplicate_keys::last_wins;
      builder b(options);
      options.max_depth = 64;
      options.duplicates = duplicate_keys::reject;
      check_eq(b.options().max_depth, std::size_t{1});
      check_eq(b.options().duplicates, duplicate_keys::last_wins);
      b.begin_array().begin_array();
      expect_builder_error(b, error_code::max_depth,
                           "maximum nesting depth exceeded");
      b.clear();
      b.begin_object().key("a").integer(1).key("a").integer(2).end_object();
      check_eq(str_ok(b), std::string{R"json({"a":2})json"});
    }};

// @test builder.depth.default_limit_boundary
[[maybe_unused]] static const registrar test_builder_depth_default_limit_boundary{
    "builder.depth.default_limit_boundary", [] {
      builder b;
      for (int index = 0; index < 512; ++index) {
        b.begin_array();
      }
      check(b.ok());
      check_eq(b.depth(), std::size_t{512});
      b.integer(1);
      for (int index = 0; index < 512; ++index) {
        b.end_array();
      }
      const document doc = build_ok(b);
      check_eq(doc.root().size(), std::size_t{1});
      const std::string text = reflect::json::stringify(doc);
      check_eq(text.size(), std::size_t{1025});
      auto parsed = reflect::json::parse(text);
      check(parsed.has_value());
      check_eq(reflect::json::stringify(*parsed), text);

      builder too_deep;
      for (int index = 0; index < 512; ++index) {
        too_deep.begin_array();
      }
      too_deep.begin_array();
      expect_builder_error(too_deep, error_code::max_depth,
                           "maximum nesting depth exceeded");
      check_eq(too_deep.depth(), std::size_t{512});
    }};

// @test builder.number.exponent_values
[[maybe_unused]] static const registrar test_builder_number_exponent_values{
    "builder.number.exponent_values", [] {
      const double values[] = {1e-100, 1e20, -3.141592653589793};
      builder b;
      for (const double value : values) {
        b.number(value);
        const document doc = build_ok(b);
        check(doc.root().is_double());
        check_eq(doc.root().as_double(), value);
        const std::string text = reflect::json::stringify(doc);
        const document reparsed = parse_ok(text);
        check(reparsed.root().is_double());
        check_eq(reparsed.root().as_double(), value);
      }
    }};

// @test builder.value.optional_and_vector
[[maybe_unused]] static const registrar test_builder_value_optional_and_vector{
    "builder.value.optional_and_vector", [] {
      builder b;
      b.value(std::vector<int>{1, 2, 3});
      const document list = build_ok(b);
      check(list.root().is_array());
      check_eq(list.root().size(), std::size_t{3});
      check_eq(list.root()[2].as_int64(), std::int64_t{3});

      b.value(std::optional<int>{});
      const document nothing = build_ok(b);
      check(nothing.root().is_null());

      b.value(std::optional<int>{5});
      const document present = build_ok(b);
      check_eq(present.root().as_int64(), std::int64_t{5});

      b.value(std::vector<bool>{true, false, true});
      const document flags = build_ok(b);
      check(flags.root().is_array());
      check_eq(flags.root().size(), std::size_t{3});
      check_eq(flags.root()[0].as_bool(), true);
      check_eq(flags.root()[1].as_bool(), false);
      check_eq(flags.root()[2].as_bool(), true);

      b.value(std::string{});
      const document empty_text = build_ok(b);
      check(empty_text.root().is_string());
      check(empty_text.root().as_string().empty());
    }};

// @test builder.value.reflected_vector
[[maybe_unused]] static const registrar test_builder_value_reflected_vector{
    "builder.value.reflected_vector", [] {
      test_profile second = sample_profile();
      second.name = "Bob";
      second.age = 41;
      second.nickname = std::nullopt;
      second.tags = {3};
      second.address = test_address{"Krakow", 30000};
      const std::vector<test_profile> profiles{sample_profile(), second};

      builder b;
      b.begin_object().key("items").value(profiles).end_object();
      const document doc = build_ok(b);
      const auto items = doc.root()["items"];
      check(items.is_array());
      check_eq(items.size(), std::size_t{2});
      check_eq(items[0]["name"].as_string(), std::string_view{"Alice"});
      check_eq(items[1]["name"].as_string(), std::string_view{"Bob"});
      check(items[1]["nickname"].is_null());
      check_eq(items[1]["address"]["zip"].as_int64(), std::int64_t{30000});
      const std::string text = reflect::json::stringify(doc);
      const document reparsed = parse_ok(text);
      check_eq(reflect::json::stringify(reparsed), text);
    }};

// @test builder.value.integer_widths
[[maybe_unused]] static const registrar test_builder_value_integer_widths{
    "builder.value.integer_widths", [] {
      builder b;
      b.begin_array()
          .value(static_cast<std::int8_t>(-128))
          .value(static_cast<std::uint8_t>(255))
          .value(static_cast<std::int16_t>(-300))
          .value(static_cast<std::uint16_t>(65535))
          .value(static_cast<std::int32_t>(-70000))
          .value(static_cast<std::uint32_t>(4000000000U))
          .value(std::numeric_limits<std::uint64_t>::max())
          .end_array();
      const document doc = build_ok(b);
      const auto root = doc.root();
      check_eq(root.size(), std::size_t{7});
      check_eq(root[0].as_int64(), std::int64_t{-128});
      check_eq(root[1].as_int64(), std::int64_t{255});
      check_eq(root[2].as_int64(), std::int64_t{-300});
      check_eq(root[3].as_int64(), std::int64_t{65535});
      check_eq(root[4].as_int64(), std::int64_t{-70000});
      check_eq(root[5].as_int64(), std::int64_t{4000000000LL});
      check(root[6].is_double());
      check_eq(root[6].as_double(),
               static_cast<double>(std::numeric_limits<std::uint64_t>::max()));
    }};

// @test builder.error.fields_and_pretty_empty_containers
[[maybe_unused]] static const registrar test_builder_error_fields_and_pretty_empty_containers{
    "builder.error.fields_and_pretty_empty_containers", [] {
      builder b;
      b.key("x");
      check_eq(b.error().offset, std::size_t{0});
      check_eq(b.error().line, std::uint32_t{0});
      check_eq(b.error().column, std::uint32_t{0});
      check(b.error().path.empty());

      b.clear();
      b.begin_object()
          .key("obj")
          .begin_object()
          .end_object()
          .key("arr")
          .begin_array()
          .end_array()
          .end_object();
      write_options options;
      options.pretty = true;
      const std::string output = str_ok(b, options);
      check_eq(output,
               std::string{"{\n  \"obj\": {},\n  \"arr\": []\n}"});
    }};

// @test builder.string.long_escape_paths
[[maybe_unused]] static const registrar test_builder_string_long_escape_paths{
    "builder.string.long_escape_paths", [] {
      std::string input = "prefix-abcdefghijklmnopqrstuvwxyz";
      input.push_back('"');
      input += "0123456789abcdefghijklmnopqrstuvwxyz";
      input.push_back('\\');
      input += "trailing-control\n";
      input.push_back('\x01');
      input += "tail";
      builder b;
      b.string(input);
      const std::string compact = str_ok(b);
      const document parsed = parse_ok(compact);
      check_eq(parsed.root().as_string(), input);
      check(compact.find("\\\"") != std::string::npos);
      check(compact.find("\\\\") != std::string::npos);
      check(compact.find("\\n") != std::string::npos);
      check(compact.find("\\u0001") != std::string::npos);

      b.string(input);
      write_options options;
      options.escape_non_ascii = true;
      const std::string escaped = str_ok(b, options);
      const document escaped_back = parse_ok(escaped);
      check_eq(escaped_back.root().as_string(), input);
    }};

// @test builder.string.mixed_unicode_escape
[[maybe_unused]] static const registrar test_builder_string_mixed_unicode_escape{
    "builder.string.mixed_unicode_escape", [] {
      const std::string input =
          "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80Z\n";
      builder b;
      b.string(input);
      write_options options;
      options.escape_non_ascii = true;
      const std::string output = str_ok(b, options);
      check_eq(output,
               std::string{"\"A\\u00e9\\u20ac\\ud83d\\ude00Z\\n\""});
      const document parsed = parse_ok(output);
      check_eq(parsed.root().as_string(), input);

      b.string(input);
      const std::string plain = str_ok(b);
      check_eq(plain,
               std::string{"\"A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80Z\\n\""});
      const document plain_parsed = parse_ok(plain);
      check_eq(plain_parsed.root().as_string(), input);
    }};

// @test builder.pretty.nested_arrays_and_objects
[[maybe_unused]] static const registrar test_builder_pretty_nested_arrays_and_objects{
    "builder.pretty.nested_arrays_and_objects", [] {
      builder b;
      b.begin_object()
          .key("items")
          .begin_array()
          .begin_object()
          .key("id")
          .integer(1)
          .end_object()
          .begin_array()
          .integer(2)
          .integer(3)
          .end_array()
          .end_array()
          .key("empty")
          .begin_object()
          .end_object()
          .end_object();
      write_options options;
      options.pretty = true;
      options.indent = 2;
      const std::string output = str_ok(b, options);
      const std::string expected =
          "{\n"
          "  \"items\": [\n"
          "    {\n"
          "      \"id\": 1\n"
          "    },\n"
          "    [\n"
          "      2,\n"
          "      3\n"
          "    ]\n"
          "  ],\n"
          "  \"empty\": {}\n"
          "}";
      check_eq(output, expected);
    }};

// @test builder.move.assignment
[[maybe_unused]] static const registrar test_builder_move_assignment{
    "builder.move.assignment", [] {
      builder source;
      source.begin_object().key("moved").boolean(true).end_object();
      builder target;
      target.begin_array().integer(1).end_array();
      target = std::move(source);
      const document doc = build_ok(target);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"moved":true})json"});
    }};

// @test builder.move.self_assignment
[[maybe_unused]] static const registrar test_builder_move_self_assignment{
    "builder.move.self_assignment", [] {
      builder b;
      b.begin_object().key("open").begin_array().integer(1);
      check_eq(b.depth(), std::size_t{2});
      builder* const alias = &b;
      b = std::move(*alias);
      check(b.ok() && !b.failed());
      check_eq(b.depth(), std::size_t{2});
      check(!b.empty());
      b.integer(2).end_array().end_object();
      check_eq(str_ok(b), std::string{R"json({"open":[1,2]})json"});

      builder failed;
      failed.begin_object().key("a").end_array();
      check(failed.failed());
      builder* const failed_alias = &failed;
      failed = std::move(*failed_alias);
      check(failed.failed());
      expect_builder_error(failed, error_code::type_mismatch,
                           "end_array() cannot close an object");
      failed.clear();
      failed.begin_array().integer(9).end_array();
      check_eq(str_ok(failed), std::string{"[9]"});
    }};

// @test builder.object.duplicate_mixed_positions
[[maybe_unused]] static const registrar test_builder_object_duplicate_mixed_positions{
    "builder.object.duplicate_mixed_positions", [] {
      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.begin_object()
          .key("a")
          .integer(1)
          .key("b")
          .string("keep")
          .key("a")
          .string("drop")
          .key("b")
          .integer(9)
          .end_object();
      const document first_doc = build_ok(first);
      check_eq(reflect::json::stringify(first_doc),
               std::string{R"json({"a":1,"b":"keep"})json"});

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.begin_object()
          .key("a")
          .integer(1)
          .key("b")
          .string("old")
          .key("a")
          .string("new")
          .key("b")
          .key("c");
      // The call above is invalid on purpose; verify recovery after clear.
      expect_builder_error(
          last, error_code::syntax,
          "key() called before the previous key 'b' received a value");
      last.clear();
      last.begin_object()
          .key("a")
          .integer(1)
          .key("b")
          .string("old")
          .key("a")
          .string("new")
          .key("b")
          .null()
          .end_object();
      const document last_doc = build_ok(last);
      check_eq(reflect::json::stringify(last_doc),
               std::string{R"json({"a":"new","b":null})json"});
    }};

// @test builder.error.invalid_state_combinations
[[maybe_unused]] static const registrar test_builder_error_invalid_state_combinations{
    "builder.error.invalid_state_combinations", [] {
      builder b;
      b.begin_array();
      b.begin_object();
      b.end_array();
      expect_builder_error(b, error_code::type_mismatch,
                           "end_array() cannot close an object");

      b.clear();
      b.begin_object()
          .key("a")
          .begin_object()
          .key("b")
          .integer(1)
          .end_object()
          .key("a")
          .integer(2);
      // The duplicate is detected in the outer object after the nested value.
      expect_builder_error(b, error_code::duplicate_key,
                           "duplicate object key 'a'");

      b.clear();
      b.begin_array()
          .begin_array()
          .end_array()
          .key("bad");
      expect_builder_error(b, error_code::type_mismatch,
                           "key() is only valid inside an object");
    }};

// @test builder.value.document_max_depth
[[maybe_unused]] static const registrar test_builder_value_document_max_depth{
    "builder.value.document_max_depth", [] {
      const document nested = parse_ok(R"json({"outer":{"inner":1}})json");
      builder_options shallow_options;
      shallow_options.max_depth = 2;
      builder shallow(shallow_options);
      shallow.begin_object().key("copy").value(nested);
      expect_builder_error(shallow, error_code::max_depth,
                           "maximum nesting depth exceeded");

      builder_options enough_options;
      enough_options.max_depth = 3;
      builder accepted(enough_options);
      accepted.begin_object().key("copy").value(nested).end_object();
      const document doc = build_ok(accepted);
      check_eq(doc.root()["copy"]["outer"]["inner"].as_int64(),
               std::int64_t{1});
    }};

// @test builder.number.exact_roundtrip_values
[[maybe_unused]] static const registrar test_builder_number_exact_roundtrip_values{
    "builder.number.exact_roundtrip_values", [] {
      const double values[] = {
          0.1,
          0.2,
          0.30000000000000004,
          -123.456,
          9007199254740993.0,
          std::numeric_limits<double>::max(),
          std::numeric_limits<double>::min(),
      };
      builder b;
      for (const double value : values) {
        b.number(value);
        const std::string text = str_ok(b);
        auto parsed = reflect::json::parse(text);
        if (!parsed) {
          fail("cannot parse serialized double " + quote(text) + ": " +
               reflect::test::describe(parsed.error()));
        }
        check(parsed->root().is_double() || parsed->root().is_int64());
        check_eq(parsed->root().as_double(), value);
      }
    }};

// @test builder.value.reflected_map
[[maybe_unused]] static const registrar test_builder_value_reflected_map{
    "builder.value.reflected_map", [] {
      const std::map<std::string, int> counts{{"b", 2}, {"a", 1}, {"c", 3}};
      builder b;
      b.value(counts);
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":1,"b":2,"c":3})json"});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});

      b.begin_object().key("counts").value(counts).end_object();
      const std::string output = str_ok(b);
      check_eq(output,
               std::string{R"json({"counts":{"a":1,"b":2,"c":3}})json"});
      const document parsed = parse_ok(output);
      check_eq(parsed.root()["counts"]["c"].as_int64(), std::int64_t{3});
    }};

// @test builder.value.char_arrays
[[maybe_unused]] static const registrar test_builder_value_char_arrays{
    "builder.value.char_arrays", [] {
      struct guarded_buffer {
        char bytes[3] = {'x', 'y', 'z'};
        char guard = 'Q';
      };
      builder b;
      b.value("literal");
      const document literal = build_ok(b);
      check_eq(literal.root().as_string(), std::string_view{"literal"});
      check_eq(reflect::json::stringify(literal),
               std::string{R"("literal")"});

      b.value("");
      const document empty = build_ok(b);
      check(empty.root().is_string());
      check(empty.root().as_string().empty());
      check_eq(reflect::json::stringify(empty), std::string{R"("")"});

      char raw[3] = {'a', 'b', 'c'};
      b.value(raw);
      const document raw_doc = build_ok(b);
      check_eq(raw_doc.root().as_string(), std::string_view{"abc"});
      check_eq(raw_doc.root().as_string().size(), std::size_t{3});

      guarded_buffer guarded;
      b.value(guarded.bytes);
      const document guarded_doc = build_ok(b);
      check_eq(guarded_doc.root().as_string(), std::string_view{"xyz"});

      const char const_raw[4] = {'w', 'x', 'y', 'z'};
      b.value(const_raw);
      const document const_doc = build_ok(b);
      check_eq(const_doc.root().as_string(), std::string_view{"wxyz"});

      char with_nul[4] = {'a', 'b', 'c', '\0'};
      b.value(with_nul);
      const document nul_doc = build_ok(b);
      check_eq(nul_doc.root().as_string(), std::string_view{"abc"});

      char embedded[5] = {'a', '\0', 'b', 'c', 'd'};
      b.value(embedded);
      const document embedded_doc = build_ok(b);
      const std::string_view embedded_view = embedded_doc.root().as_string();
      check_eq(embedded_view.size(), std::size_t{5});
      check_eq(embedded_view, std::string_view{"a\0bcd", 5});
      check_eq(reflect::json::stringify(embedded_doc),
               std::string{R"("a\u0000bcd")"});
      const document embedded_roundtrip =
          parse_ok(reflect::json::stringify(embedded_doc));
      check_eq(embedded_roundtrip.root().as_string(),
               std::string_view{"a\0bcd", 5});

      char mixed[7] = {'a', '\0', 'b', 'c', 'd', 'e', '\0'};
      b.value(mixed);
      const document mixed_doc = build_ok(b);
      check_eq(mixed_doc.root().as_string(),
               std::string_view{"a\0bcde", 6});

      char all_nul[3] = {'\0', '\0', '\0'};
      b.value(all_nul);
      const document nulls = build_ok(b);
      check_eq(nulls.root().as_string().size(), std::size_t{2});
      check_eq(nulls.root().as_string(), std::string_view{"\0\0", 2});

      b.value("a\0b");
      const document literal_nul = build_ok(b);
      check_eq(literal_nul.root().as_string(),
               std::string_view{"a\0b", 3});

      b.begin_array().value("one").value(raw).value(embedded).end_array();
      const document nested = build_ok(b);
      check_eq(nested.root().size(), std::size_t{3});
      check_eq(nested.root()[0].as_string(), std::string_view{"one"});
      check_eq(nested.root()[1].as_string(), std::string_view{"abc"});
      check_eq(nested.root()[2].as_string(),
               std::string_view{"a\0bcd", 5});
    }};

// @test builder.value.reflected_enum
[[maybe_unused]] static const registrar test_builder_value_reflected_enum{
    "builder.value.reflected_enum", [] {
      builder b;
      b.value(test_color::green);
      const document named = build_ok(b);
      check(named.root().is_string());
      check_eq(named.root().as_string(), std::string_view{"green"});
      check_eq(reflect::json::stringify(named), std::string{R"("green")"});

      b.begin_array()
          .value(test_color::red)
          .value(test_color::green)
          .end_array();
      const document list = build_ok(b);
      check_eq(reflect::json::stringify(list),
               std::string{R"(["red","green"])"});

      b.value(test_plain_enum::high);
      const document plain = build_ok(b);
      check(plain.root().is_int64());
      check_eq(plain.root().as_int64(), std::int64_t{9});

      b.value(test_bool_enum::on);
      const document flag = build_ok(b);
      check(flag.root().is_bool());
      check(flag.root().as_bool());

      const test_palette palette{"warm", test_color::green};
      b.value(palette);
      const document palette_doc = build_ok(b);
      check_eq(reflect::json::stringify(palette_doc),
               std::string{R"json({"name":"warm","color":"green"})json"});

      b.value(std::optional<test_color>{});
      const document empty_optional = build_ok(b);
      check(empty_optional.root().is_null());

      b.value(std::optional<test_color>{test_color::red});
      const document optional_color = build_ok(b);
      check_eq(optional_color.root().as_string(), std::string_view{"red"});

      b.value(std::vector<test_color>{test_color::green, test_color::red});
      const document colors = build_ok(b);
      check_eq(reflect::json::stringify(colors),
               std::string{R"(["green","red"])"});
    }};

// @test builder.value.invalid_enum_latches
[[maybe_unused]] static const registrar test_builder_value_invalid_enum_latches{
    "builder.value.invalid_enum_latches", [] {
      const test_color invalid = static_cast<test_color>(3);
      builder b;
      b.begin_object().key("before").integer(1).key("bad").value(invalid);
      expect_builder_error(b, error_code::type_mismatch,
                           "enum value is not listed in reflect_enum");
      check_eq(b.depth(), std::size_t{1});
      check(!b.empty());
      check(!b.complete());
      check_eq(b.error().offset, std::size_t{0});
      check_eq(b.error().line, std::uint32_t{0});
      check_eq(b.error().column, std::uint32_t{0});
      check(b.error().path.empty());
      auto built = b.build();
      expect_build_error(built, error_code::type_mismatch,
                         "enum value is not listed in reflect_enum");
      auto text = b.str();
      expect_str_error(text, error_code::type_mismatch,
                       "enum value is not listed in reflect_enum");
      b.clear();
      check(b.ok());
      check(b.empty());
      b.begin_object().key("ok").value(test_color::red).end_object();
      check_eq(str_ok(b), std::string{R"json({"ok":"red"})json"});

      const test_palette bad_palette{"broken", invalid};
      b.value(bad_palette);
      expect_builder_error(b, error_code::type_mismatch,
                           "enum value is not listed in reflect_enum");
      auto palette_built = b.build();
      expect_build_error(palette_built, error_code::type_mismatch,
                         "enum value is not listed in reflect_enum");
      b.clear();

      const std::vector<test_color> bad_vector{test_color::red, invalid};
      b.begin_array().integer(5).value(bad_vector);
      expect_builder_error(b, error_code::type_mismatch,
                           "enum value is not listed in reflect_enum");
      check_eq(b.depth(), std::size_t{1});
      auto vector_built = b.build();
      expect_build_error(vector_built, error_code::type_mismatch,
                         "enum value is not listed in reflect_enum");
      b.clear();

      const std::optional<test_color> bad_optional{invalid};
      b.value(bad_optional);
      expect_builder_error(b, error_code::type_mismatch,
                           "enum value is not listed in reflect_enum");
      b.clear();

      const std::map<std::string, test_color> bad_map{{"c", invalid}};
      b.value(bad_map);
      expect_builder_error(b, error_code::type_mismatch,
                           "enum value is not listed in reflect_enum");
      b.clear();

      b.integer(42);
      const document recovered = build_ok(b);
      check_eq(recovered.root().as_int64(), std::int64_t{42});
    }};

// @test builder.value.reflected_nonfinite_rejected
[[maybe_unused]] static const registrar test_builder_value_reflected_nonfinite_rejected{
    "builder.value.reflected_nonfinite_rejected", [] {
      const double nan = std::numeric_limits<double>::quiet_NaN();
      const double inf = std::numeric_limits<double>::infinity();
      const double negative_inf = -std::numeric_limits<double>::infinity();
      auto check_nonfinite = [&](const auto& input) {
        builder b;
        b.begin_object().key("before").integer(1).key("bad").value(input);
        expect_builder_error(b, error_code::number_out_of_range,
                             "value contains a non-finite number");
        check_eq(b.depth(), std::size_t{1});
        check(!b.empty());
        auto built = b.build();
        expect_build_error(built, error_code::number_out_of_range,
                           "value contains a non-finite number");
        auto text = b.str();
        expect_str_error(text, error_code::number_out_of_range,
                         "value contains a non-finite number");
        b.clear();
        check(b.ok());
        check(b.empty());
        b.integer(3);
        const document recovered = build_ok(b);
        check_eq(recovered.root().as_int64(), std::int64_t{3});
      };

      check_nonfinite(test_measurement{"m", nan});
      check_nonfinite(test_measurement{"m", inf});
      check_nonfinite(test_measurement{"m", negative_inf});
      check_nonfinite(std::vector<double>{1.0, nan, 2.0});
      check_nonfinite(std::vector<double>{inf});
      check_nonfinite(
          std::vector<float>{1.0F, -std::numeric_limits<float>::infinity()});
      check_nonfinite(
          std::vector<test_measurement>{{"ok", 1.0}, {"bad", inf}});
      check_nonfinite(std::optional<double>{nan});
      check_nonfinite(
          std::optional<test_measurement>{test_measurement{"m", inf}});
      check_nonfinite(
          std::map<std::string, double>{{"ok", 1.0}, {"bad", negative_inf}});
      check_nonfinite(
          std::map<std::string, std::vector<double>>{{"v", {nan}}});
      check_nonfinite(std::array<double, 2>{1.0, nan});
      check_nonfinite(
          std::array<test_measurement, 1>{test_measurement{"m", inf}});
      check_nonfinite(std::pair<std::string, double>{"p", nan});
      check_nonfinite(std::tuple<int, double>{1, inf});
      check_nonfinite(std::tuple<std::string, test_measurement>{
          "t", test_measurement{"m", negative_inf}});
      check_nonfinite(
          std::unordered_map<std::string, double>{{"a", 1.0}, {"z", nan}});

      for (const double direct_value : {nan, inf, negative_inf}) {
        builder direct;
        direct.value(direct_value);
        expect_builder_error(direct, error_code::number_out_of_range,
                             "number() requires a finite double value");
        auto direct_built = direct.build();
        expect_build_error(direct_built, error_code::number_out_of_range,
                           "number() requires a finite double value");
      }

      builder b;
      b.begin_object()
          .key("measure")
          .value(test_measurement{"speed", 2.5})
          .key("list")
          .value(std::vector<double>{0.5, 1.5})
          .key("opt")
          .value(std::optional<double>{4.5})
          .key("map")
          .value(std::map<std::string, double>{{"b", 2.0}, {"a", 1.0}})
          .key("arr")
          .value(std::array<double, 2>{3.5, 4.5})
          .key("tup")
          .value(std::tuple<int, double>{6, 5.5})
          .key("pair")
          .value(std::pair<std::string, double>{"k", 7.5})
          .key("flags")
          .value(std::vector<bool>{true, false})
          .end_object();
      const document doc = build_ok(b);
      check_eq(doc.root()["measure"]["label"].as_string(),
               std::string_view{"speed"});
      check_eq(doc.root()["measure"]["value"].as_double(), 2.5);
      check_eq(doc.root()["list"].size(), std::size_t{2});
      check_eq(doc.root()["list"][0].as_double(), 0.5);
      check_eq(doc.root()["opt"].as_double(), 4.5);
      check_eq(doc.root()["map"].size(), std::size_t{2});
      check_eq(doc.root()["map"].key_at(0), std::string_view{"a"});
      check_eq(doc.root()["map"]["b"].as_double(), 2.0);
      check_eq(doc.root()["arr"].size(), std::size_t{2});
      check_eq(doc.root()["arr"][1].as_double(), 4.5);
      check_eq(doc.root()["tup"].size(), std::size_t{2});
      check_eq(doc.root()["tup"][0].as_int64(), std::int64_t{6});
      check_eq(doc.root()["tup"][1].as_double(), 5.5);
      check_eq(doc.root()["pair"][0].as_string(), std::string_view{"k"});
      check_eq(doc.root()["pair"][1].as_double(), 7.5);
      check_eq(doc.root()["flags"].size(), std::size_t{2});
      check_eq(doc.root()["flags"][0].as_bool(), true);
      check_eq(doc.root()["flags"][1].as_bool(), false);
    }};

// @test builder.value.unordered_map_deterministic
[[maybe_unused]] static const registrar test_builder_value_unordered_map_deterministic{
    "builder.value.unordered_map_deterministic", [] {
      const std::unordered_map<std::string, int> values{
          {"c", 3}, {"a", 1}, {"b", 2}};
      builder b;
      b.value(values);
      const document doc = build_ok(b);
      check_eq(reflect::json::stringify(doc),
               std::string{R"json({"a":1,"b":2,"c":3})json"});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"b"});
      check_eq(doc.root().key_at(2), std::string_view{"c"});

      const std::unordered_map<std::string, std::vector<double>> nested{
          {"z", {1.0}}, {"a", {0.0, 2.0}}, {"m", {}}};
      b.value(nested);
      const document nested_doc = build_ok(b);
      check_eq(
          reflect::json::stringify(nested_doc),
          std::string{
              R"json({"a":[0,2],"m":[],"z":[1]})json"});
    }};

// @test builder.object.large_hash_duplicates
[[maybe_unused]] static const registrar test_builder_object_large_hash_duplicates{
    "builder.object.large_hash_duplicates", [] {
      builder b;
      b.begin_object();
      for (int index = 0; index < 2048; ++index) {
        b.key("k" + std::to_string(index)).integer(index);
      }
      b.end_object();
      const document large = build_ok(b);
      check_eq(large.root().size(), std::size_t{2048});
      check_eq(large.root().key_at(0), std::string_view{"k0"});
      check_eq(large.root().key_at(1024), std::string_view{"k1024"});
      check_eq(large.root().key_at(2047), std::string_view{"k2047"});
      check_eq(large.root()["k0"].as_int64(), std::int64_t{0});
      check_eq(large.root()["k2047"].as_int64(), std::int64_t{2047});

      builder reject;
      reject.begin_object();
      for (int index = 0; index < 512; ++index) {
        reject.key("k" + std::to_string(index)).integer(index);
      }
      reject.key("k37").integer(-1);
      expect_builder_error(reject, error_code::duplicate_key,
                           "duplicate object key 'k37'");
      auto reject_built = reject.build();
      expect_build_error(reject_built, error_code::duplicate_key,
                         "duplicate object key 'k37'");
      reject.clear();

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.begin_object();
      for (int index = 0; index < 1024; ++index) {
        last.key("k" + std::to_string(index)).integer(index);
      }
      last.key("k500")
          .integer(9001)
          .key("k0")
          .integer(-1)
          .key("k1023")
          .integer(-2)
          .end_object();
      const document replaced = build_ok(last);
      check_eq(replaced.root().size(), std::size_t{1024});
      check_eq(replaced.root().key_at(0), std::string_view{"k0"});
      check_eq(replaced.root().key_at(500), std::string_view{"k500"});
      check_eq(replaced.root().key_at(1023), std::string_view{"k1023"});
      check_eq(replaced.root()["k500"].as_int64(), std::int64_t{9001});
      check_eq(replaced.root()["k0"].as_int64(), std::int64_t{-1});
      check_eq(replaced.root()["k1023"].as_int64(), std::int64_t{-2});
      check_eq(replaced.root()["k512"].as_int64(), std::int64_t{512});

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.begin_object();
      for (int index = 0; index < 512; ++index) {
        first.key("k" + std::to_string(index)).integer(index);
      }
      first.key("k17")
          .integer(-5)
          .key("k511")
          .string("ignored")
          .key("tail")
          .integer(77)
          .end_object();
      const document kept = build_ok(first);
      check_eq(kept.root().size(), std::size_t{513});
      check_eq(kept.root()["k17"].as_int64(), std::int64_t{17});
      check_eq(kept.root()["k511"].as_int64(), std::int64_t{511});
      check_eq(kept.root()["tail"].as_int64(), std::int64_t{77});
      check_eq(kept.root().key_at(512), std::string_view{"tail"});
    }};

// @test builder.value.reflected_container_depth_limits
[[maybe_unused]] static const registrar test_builder_value_reflected_container_depth_limits{
    "builder.value.reflected_container_depth_limits", [] {
      builder_options zero_options;
      zero_options.max_depth = 0;
      builder flat(zero_options);
      flat.value(std::vector<int>{1, 2});
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
      flat.clear();
      flat.value(std::array<int, 1>{1});
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
      flat.clear();
      flat.value(std::tuple<int>{1});
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
      flat.clear();
      flat.value(std::map<std::string, int>{{"a", 1}});
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
      flat.clear();
      flat.value(test_measurement{"m", 1.0});
      expect_builder_error(flat, error_code::max_depth,
                           "maximum nesting depth exceeded");
      flat.clear();
      flat.value(std::optional<double>{2.5});
      const document optional_scalar = build_ok(flat);
      check_eq(optional_scalar.root().as_double(), 2.5);

      builder_options shallow_options;
      shallow_options.max_depth = 1;
      builder shallow(shallow_options);
      shallow.value(std::vector<int>{1, 2});
      const document flat_array = build_ok(shallow);
      check_eq(flat_array.root().size(), std::size_t{2});

      shallow.value(std::vector<std::vector<int>>{{1}});
      expect_builder_error(shallow, error_code::max_depth,
                           "maximum nesting depth exceeded");
      shallow.clear();
      shallow.value(test_measurement{"m", 1.0});
      const document flat_object = build_ok(shallow);
      check_eq(flat_object.root()["label"].as_string(),
               std::string_view{"m"});
      shallow.value(sample_profile());
      expect_builder_error(shallow, error_code::max_depth,
                           "maximum nesting depth exceeded");
      shallow.clear();

      builder_options two_options;
      two_options.max_depth = 2;
      builder two(two_options);
      two.begin_object()
          .key("good")
          .value(std::vector<int>{1})
          .key("bad")
          .value(std::vector<std::vector<int>>{{1}});
      expect_builder_error(two, error_code::max_depth,
                           "maximum nesting depth exceeded");
      check_eq(two.depth(), std::size_t{1});
      auto two_built = two.build();
      expect_build_error(two_built, error_code::max_depth,
                         "maximum nesting depth exceeded");
      two.clear();
      two.begin_object()
          .key("m")
          .value(std::map<std::string, int>{{"a", 1}})
          .end_object();
      const document two_doc = build_ok(two);
      check_eq(two_doc.root()["m"]["a"].as_int64(), std::int64_t{1});
    }};

// @test builder.value.reflected_empty_containers
[[maybe_unused]] static const registrar test_builder_value_reflected_empty_containers{
    "builder.value.reflected_empty_containers", [] {
      builder b;
      b.value(test_empty_struct{});
      check_eq(str_ok(b), std::string{"{}"});

      b.value(std::vector<int>{});
      check_eq(str_ok(b), std::string{"[]"});

      b.value(std::array<int, 0>{});
      check_eq(str_ok(b), std::string{"[]"});

      b.value(std::tuple<>{});
      check_eq(str_ok(b), std::string{"[]"});

      b.value(std::map<std::string, int>{});
      check_eq(str_ok(b), std::string{"{}"});

      b.value(std::unordered_map<std::string, int>{});
      check_eq(str_ok(b), std::string{"{}"});

      b.value(std::optional<test_empty_struct>{});
      check_eq(str_ok(b), std::string{"null"});

      b.value(std::optional<test_empty_struct>{test_empty_struct{}});
      check_eq(str_ok(b), std::string{"{}"});

      b.value(std::vector<test_empty_struct>{test_empty_struct{}});
      check_eq(str_ok(b), std::string{"[{}]"});

      b.begin_array()
          .value(std::vector<int>{})
          .value(std::tuple<>{})
          .value(std::array<int, 0>{})
          .end_array();
      check_eq(str_ok(b), std::string{"[[],[],[]]"});
    }};

// @test builder.value.reflected_enum_underlying_types
[[maybe_unused]] static const registrar test_builder_value_reflected_enum_underlying_types{
    "builder.value.reflected_enum_underlying_types", [] {
      builder b;
      b.value(test_wide_enum::big);
      const document wide = build_ok(b);
      check(wide.root().is_double());
      check_eq(wide.root().as_double(),
               static_cast<double>(
                   std::numeric_limits<std::uint64_t>::max()));

      b.value(test_wide_enum::small);
      const document small = build_ok(b);
      check(small.root().is_int64());
      check_eq(small.root().as_int64(), std::int64_t{11});

      b.value(test_negative_enum::negative);
      const document negative = build_ok(b);
      check(negative.root().is_int64());
      check_eq(negative.root().as_int64(), std::int64_t{-5});

      b.value(std::map<std::string, test_color>{
          {"first", test_color::green}, {"second", test_color::red}});
      const document mapped = build_ok(b);
      check_eq(reflect::json::stringify(mapped),
               std::string{
                   R"json({"first":"green","second":"red"})json"});

      b.value(std::array<test_plain_enum, 2>{
          test_plain_enum::low, test_plain_enum::high});
      const document sequence = build_ok(b);
      check_eq(reflect::json::stringify(sequence),
               std::string{"[3,9]"});
    }};

// @test builder.value.reflected_string_views_copied
[[maybe_unused]] static const registrar test_builder_value_reflected_string_views_copied{
    "builder.value.reflected_string_views_copied", [] {
      std::string backing = "long-enough-to-avoid-sso";
      test_text_view view{backing, 7};
      builder b;
      b.value(view);
      backing.assign(64, 'x');
      const document doc = build_ok(b);
      check_eq(doc.root()["text"].as_string(),
               std::string_view{"long-enough-to-avoid-sso"});
      check_eq(doc.root()["count"].as_int64(), std::int64_t{7});

      std::string alpha = "alpha";
      std::string beta = "beta";
      std::string gamma = "gamma";
      const std::map<std::string_view, int> entries{
          {beta, 2}, {alpha, 1}, {gamma, 3}};
      b.value(entries);
      alpha.assign(32, 'z');
      beta.assign(32, 'y');
      gamma.assign(32, 'x');
      const std::string output = str_ok(b);
      check_eq(output,
               std::string{R"json({"alpha":1,"beta":2,"gamma":3})json"});

      b.value(test_text_view{"static-view", 1});
      const document static_doc = build_ok(b);
      check_eq(static_doc.root()["text"].as_string(),
               std::string_view{"static-view"});
    }};

// @test builder.value.reflected_hook_exceptions_latched
[[maybe_unused]] static const registrar test_builder_value_reflected_hook_exceptions_latched{
    "builder.value.reflected_hook_exceptions_latched", [] {
      builder b;
      b.value(test_throwing_reflection{5});
      const document valid = build_ok(b);
      check_eq(valid.root()["value"].as_int64(), std::int64_t{5});
      b.value(test_throwing_runtime{8});
      const document runtime_valid = build_ok(b);
      check_eq(runtime_valid.root()["value"].as_int64(), std::int64_t{8});

      b.begin_array().integer(1).value(test_throwing_reflection{-1});
      expect_builder_error(b, error_code::type_mismatch,
                           "value conversion failed: invalid argument hook");
      check_eq(b.depth(), std::size_t{1});
      check(!b.empty());
      auto built = b.build();
      expect_build_error(built, error_code::type_mismatch,
                         "value conversion failed: invalid argument hook");
      auto text = b.str();
      expect_str_error(text, error_code::type_mismatch,
                       "value conversion failed: invalid argument hook");
      b.clear();
      check(b.ok());

      b.begin_object()
          .key("ok")
          .value(test_throwing_runtime{4})
          .key("bad")
          .value(test_throwing_runtime{-2});
      expect_builder_error(b, error_code::custom,
                           "value conversion failed: runtime hook");
      check_eq(b.depth(), std::size_t{1});
      auto runtime_built = b.build();
      expect_build_error(runtime_built, error_code::custom,
                         "value conversion failed: runtime hook");
      b.clear();

      b.value(std::vector<test_throwing_runtime>{
          test_throwing_runtime{1}, test_throwing_runtime{-3}});
      expect_builder_error(b, error_code::custom,
                           "value conversion failed: runtime hook");
      b.clear();
      b.begin_array().value(test_throwing_reflection{2}).end_array();
      check_eq(str_ok(b), std::string{"[{\"value\":2}]"});
    }};

// @test builder.object.hash_index_per_frame
[[maybe_unused]] static const registrar test_builder_object_hash_index_per_frame{
    "builder.object.hash_index_per_frame", [] {
      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.begin_object()
          .key("outer")
          .integer(1)
          .key("nested")
          .begin_object()
          .key("outer")
          .integer(2)
          .key("outer")
          .integer(3)
          .key("other")
          .integer(4)
          .end_object()
          .key("outer")
          .integer(5)
          .end_object();
      const document nested = build_ok(last);
      check_eq(reflect::json::stringify(nested),
               std::string{
                   R"json({"outer":5,"nested":{"outer":3,"other":4}})json"});
      check_eq(nested.root().key_at(0), std::string_view{"outer"});
      check_eq(nested.root().key_at(1), std::string_view{"nested"});
      check_eq(nested.root()["nested"].key_at(0),
               std::string_view{"outer"});
      check_eq(nested.root()["nested"].key_at(1),
               std::string_view{"other"});

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.begin_object()
          .key("dup")
          .integer(1)
          .key("nested")
          .begin_object()
          .key("dup")
          .integer(2)
          .key("dup")
          .integer(3)
          .end_object()
          .key("dup")
          .integer(4)
          .end_object();
      const document kept = build_ok(first);
      check_eq(reflect::json::stringify(kept),
               std::string{
                   R"json({"dup":1,"nested":{"dup":2}})json"});

      builder reject;
      reject.begin_object()
          .key("same")
          .integer(1)
          .key("child")
          .begin_object()
          .key("same")
          .integer(2)
          .key("same")
          .integer(3);
      expect_builder_error(reject, error_code::duplicate_key,
                           "duplicate object key 'same'");
      auto reject_built = reject.build();
      expect_build_error(reject_built, error_code::duplicate_key,
                         "duplicate object key 'same'");
    }};

// @test builder.value.reflected_optional_chain
[[maybe_unused]] static const registrar test_builder_value_reflected_optional_chain{
    "builder.value.reflected_optional_chain", [] {
      builder b;
      b.value(std::optional<std::optional<int>>{});
      check_eq(str_ok(b), std::string{"null"});

      b.value(std::optional<std::optional<int>>{
          std::optional<int>{}});
      check_eq(str_ok(b), std::string{"null"});

      b.value(std::optional<std::optional<int>>{
          std::optional<int>{7}});
      check_eq(str_ok(b), std::string{"7"});

      b.value(std::vector<std::optional<int>>{1, std::nullopt, 3});
      check_eq(str_ok(b), std::string{"[1,null,3]"});

      b.value(std::map<std::string, std::optional<double>>{
          {"present", 1.5}, {"absent", std::nullopt}});
      check_eq(str_ok(b), std::string{R"json({"absent":null,"present":1.5})json"});

      const double invalid = std::numeric_limits<double>::quiet_NaN();
      b.value(std::vector<std::optional<double>>{1.0, invalid});
      expect_builder_error(b, error_code::number_out_of_range,
                           "value contains a non-finite number");
      b.clear();
    }};

// @test builder.value.duplicate_policies_document
[[maybe_unused]] static const registrar test_builder_value_duplicate_document{
    "builder.value.duplicate_policies_document", [] {
      engine::builder raw;
      const auto one = raw.make_int64(1);
      const auto two = raw.make_int64(2);
      const auto three = raw.make_int64(3);
      const document duplicate_document = raw.finish(raw.make_object(
          {{"a", one}, {"b", two}, {"a", three}}));

      builder rejected;
      rejected.value(duplicate_document);
      expect_builder_error(rejected, error_code::duplicate_key,
                           "duplicate object key 'a'");
      auto rejected_build = rejected.build();
      expect_build_error(rejected_build, error_code::duplicate_key,
                         "duplicate object key 'a'");

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.value(duplicate_document);
      const document first_doc = build_ok(first);
      check_eq(reflect::json::stringify(first_doc),
               std::string{R"json({"a":1,"b":2})json"});

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.value(duplicate_document);
      const document last_doc = build_ok(last);
      check_eq(reflect::json::stringify(last_doc),
               std::string{R"json({"a":3,"b":2})json"});

      engine::builder nested_raw;
      const auto inner_one = nested_raw.make_int64(1);
      const auto inner_two = nested_raw.make_int64(2);
      const auto inner_object = nested_raw.make_object(
          {{"x", inner_one}, {"x", inner_two}});
      const auto outer_one = nested_raw.make_int64(4);
      const document nested_document = nested_raw.finish(
          nested_raw.make_object({{"a", outer_one}, {"nested", inner_object}}));

      builder nested_reject;
      nested_reject.value(nested_document);
      expect_builder_error(nested_reject, error_code::duplicate_key,
                           "duplicate object key 'x'");
      nested_reject.clear();

      builder nested_last(last_options);
      nested_last.value(nested_document);
      const document nested_last_doc = build_ok(nested_last);
      check_eq(reflect::json::stringify(nested_last_doc),
               std::string{R"json({"a":4,"nested":{"x":2}})json"});

      engine::builder large_raw;
      std::vector<std::string> large_keys;
      large_keys.reserve(12);
      std::vector<engine::builder::object_entry> large_entries;
      for (int index = 0; index < 12; ++index) {
        large_keys.push_back("k" + std::to_string(index));
        large_entries.push_back(
            {large_keys.back(), large_raw.make_int64(index)});
      }
      const auto duplicate_value = large_raw.make_int64(99);
      large_entries.push_back({"k3", duplicate_value});
      const document large_document =
          large_raw.finish(large_raw.make_object(std::move(large_entries)));

      builder large_reject;
      large_reject.value(large_document);
      expect_builder_error(large_reject, error_code::duplicate_key,
                           "duplicate object key 'k3'");
      large_reject.clear();

      builder large_first(first_options);
      large_first.value(large_document);
      const document large_first_doc = build_ok(large_first);
      check_eq(large_first_doc.root()["k3"].as_int64(), std::int64_t{3});
      check_eq(large_first_doc.root().size(), std::size_t{12});

      builder large_last(last_options);
      large_last.value(large_document);
      const document large_last_doc = build_ok(large_last);
      check_eq(large_last_doc.root()["k3"].as_int64(), std::int64_t{99});
      check_eq(large_last_doc.root().size(), std::size_t{12});
      check_eq(large_last_doc.root().key_at(3), std::string_view{"k3"});
    }};

// @test builder.value.first_wins_skips_discarded_duplicate_validation
[[maybe_unused]] static const registrar
    test_builder_value_first_wins_discarded_validation{
        "builder.value.first_wins_skips_discarded_duplicate_validation", [] {
          engine::builder raw;
          const auto one = raw.make_int64(1);
          std::uint32_t array_elements[1] = {raw.make_int64(2)};
          const auto array =
              raw.make_array_from(array_elements, 1);
          std::vector<engine::builder::object_entry> entries{
              {"a", one}, {"a", array}};
          const document deep_duplicate =
              raw.finish(raw.make_object(std::move(entries)));

          builder_options first_options;
          first_options.duplicates = duplicate_keys::first_wins;
          first_options.max_depth = 1;
          builder first(first_options);
          first.value(deep_duplicate);
          const document first_doc = build_ok(first);
          check_eq(reflect::json::stringify(first_doc),
                   std::string{R"json({"a":1})json"});

          builder_options shallow_last_options;
          shallow_last_options.duplicates = duplicate_keys::last_wins;
          shallow_last_options.max_depth = 1;
          builder shallow_last(shallow_last_options);
          shallow_last.value(deep_duplicate);
          expect_builder_error(shallow_last, error_code::max_depth,
                               "maximum nesting depth exceeded");

          builder_options last_options;
          last_options.duplicates = duplicate_keys::last_wins;
          last_options.max_depth = 2;
          builder last(last_options);
          last.value(deep_duplicate);
          const document last_doc = build_ok(last);
          check_eq(reflect::json::stringify(last_doc),
                   std::string{R"json({"a":[2]})json"});

          builder_options reject_options;
          reject_options.max_depth = 1;
          builder reject(reject_options);
          reject.value(deep_duplicate);
          expect_builder_error(reject, error_code::duplicate_key,
                               "duplicate object key 'a'");

          engine::builder nonfinite_raw;
          const auto finite = nonfinite_raw.make_int64(7);
          const auto nonfinite =
              nonfinite_raw.make_double(std::numeric_limits<double>::quiet_NaN());
          std::vector<engine::builder::object_entry> nonfinite_entries{
              {"a", finite}, {"a", nonfinite}};
          const document nonfinite_duplicate = nonfinite_raw.finish(
              nonfinite_raw.make_object(std::move(nonfinite_entries)));

          builder nonfinite_first(first_options);
          nonfinite_first.value(nonfinite_duplicate);
          const document nonfinite_first_doc = build_ok(nonfinite_first);
          check_eq(reflect::json::stringify(nonfinite_first_doc),
                   std::string{R"json({"a":7})json"});

          builder nonfinite_last(last_options);
          nonfinite_last.value(nonfinite_duplicate);
          expect_builder_error(nonfinite_last, error_code::number_out_of_range,
                               "value contains a non-finite number");

          engine::builder nested_raw;
          const auto nested_one = nested_raw.make_int64(1);
          std::uint32_t nested_elements[1] = {nested_raw.make_int64(2)};
          const auto nested_array =
              nested_raw.make_array_from(nested_elements, 1);
          std::vector<engine::builder::object_entry> nested_entries{
              {"a", nested_one}, {"a", nested_array}};
          const auto nested_object =
              nested_raw.make_object(std::move(nested_entries));
          std::vector<std::uint32_t> outer_elements{nested_object};
          const auto outer_array =
              nested_raw.make_array(std::move(outer_elements));
          const document nested_document = nested_raw.finish(
              nested_raw.make_object({{"items", outer_array}}));

          builder_options nested_first_options = first_options;
          nested_first_options.max_depth = 3;
          builder nested_first(nested_first_options);
          nested_first.value(nested_document);
          const document nested_first_doc = build_ok(nested_first);
          check_eq(reflect::json::stringify(nested_first_doc),
                   std::string{R"json({"items":[{"a":1}]})json"});

          builder_options nested_last_options = last_options;
          nested_last_options.max_depth = 3;
          builder nested_last(nested_last_options);
          nested_last.value(nested_document);
          expect_builder_error(nested_last, error_code::max_depth,
                               "maximum nesting depth exceeded");
        }};

// @test builder.regression.scalar_replace_and_scratch_reuse
[[maybe_unused]] static const registrar
    test_builder_regression_scalar_replace_and_scratch_reuse{
        "builder.regression.scalar_replace_and_scratch_reuse", [] {
          builder_options last_options;
          last_options.duplicates = duplicate_keys::last_wins;
          builder replaced(last_options);
          replaced.begin_object()
              .key("a")
              .begin_array()
              .integer(1)
              .integer(2)
              .end_array()
              .key("a")
              .string("")
              .key("b")
              .begin_object()
              .key("x")
              .integer(1)
              .end_object()
              .key("b")
              .integer(7)
              .key("")
              .string("empty-key")
              .key("empty")
              .string("")
              .end_object();
          const document doc = build_ok(replaced);
          check_eq(
              reflect::json::stringify(doc),
              std::string{R"json({"a":"","b":7,"":"empty-key","empty":""})json"});

          builder nested;
          nested.begin_array();
          for (int outer = 0; outer < 64; ++outer) {
            nested.begin_object()
                .key("id")
                .integer(outer)
                .key("tag")
                .string("t" + std::to_string(outer))
                .key("items")
                .begin_array();
            for (int inner = 0; inner < 12; ++inner) {
              nested.begin_object()
                  .key("v")
                  .integer(outer * 100 + inner)
                  .end_object();
            }
            nested.end_array().end_object();
          }
          nested.end_array();
          const std::string text = str_ok(nested);
          const document parsed = parse_ok(text);
          check_eq(parsed.root().size(), std::size_t{64});
          check_eq(parsed.root()[63]["items"][11]["v"].as_int64(),
                   std::int64_t{6311});
          check_eq(reflect::json::stringify(parsed), text);
        }};


// @test builder.regression.small_container_reserve_paths
[[maybe_unused]] static const registrar test_builder_small_container_reserve{
    "builder.regression.small_container_reserve_paths", [] {
      {
        builder empty_object;
        empty_object.begin_object().end_object();
        const document doc = build_ok(empty_object);
        check_eq(reflect::json::stringify(doc), std::string{"{}"});
      }
      {
        builder empty_array;
        empty_array.begin_array().end_array();
        const document doc = build_ok(empty_array);
        check_eq(reflect::json::stringify(doc), std::string{"[]"});
      }
      {
        builder nested;
        nested.begin_array()
            .begin_object().end_object()
            .begin_array().end_array()
            .begin_object().key("empty").begin_array().end_array().end_object()
            .begin_array().begin_object().end_object().end_array()
            .end_array();
        const document doc = build_ok(nested);
        check_eq(reflect::json::stringify(doc),
                 std::string{"[{},[],{\"empty\":[]},[{}]]"});
      }
      for (std::size_t count = 1; count <= 20; ++count) {
        builder arrays;
        arrays.begin_array();
        for (std::size_t i = 0; i < count; ++i) {
          arrays.integer(static_cast<std::int64_t>(i));
        }
        arrays.end_array();
        const document array_doc = build_ok(arrays);
        check_eq(array_doc.root().size(), count);
        check_eq(array_doc.root()[0].as_int64(), std::int64_t{0});
        check_eq(array_doc.root()[count - 1].as_int64(),
                 static_cast<std::int64_t>(count - 1));
        const std::string array_text = reflect::json::stringify(array_doc);
        check_eq(reflect::json::stringify(parse_ok(array_text)), array_text);
      }
      for (std::size_t count = 1; count <= 20; ++count) {
        builder objects;
        objects.begin_object();
        for (std::size_t i = 0; i < count; ++i) {
          const std::string key = "k" + std::to_string(i);
          if (i % 3 == 0) {
            objects.key(key).begin_object().key("v").integer(
                static_cast<std::int64_t>(i)).end_object();
          } else if (i % 3 == 1) {
            objects.key(key).begin_array().integer(
                static_cast<std::int64_t>(i)).end_array();
          } else {
            objects.key(key).integer(static_cast<std::int64_t>(i));
          }
        }
        objects.end_object();
        const document object_doc = build_ok(objects);
        check_eq(object_doc.root().size(), count);
        check_eq(object_doc.root().key_at(0), std::string_view{"k0"});
        const auto last_key = "k" + std::to_string(count - 1);
        check_eq(object_doc.root().key_at(count - 1),
                 std::string_view{last_key});
        const std::string object_text = reflect::json::stringify(object_doc);
        check_eq(reflect::json::stringify(parse_ok(object_text)), object_text);
        check(object_doc.root()[std::string_view{"k0"}]["v"].as_int64() == 0);
      }
      {
        builder reused;
        for (std::size_t count = 0; count <= 12; ++count) {
          reused.clear();
          reused.begin_object();
          for (std::size_t i = 0; i < count; ++i) {
            const std::string key = "r" + std::to_string(i);
            reused.key(key).integer(static_cast<std::int64_t>(i * 3));
          }
          reused.end_object();
          const document doc = build_ok(reused);
          check_eq(doc.root().size(), count);
          if (count != 0) {
            check_eq(doc.root().key_at(count - 1),
                     std::string_view{"r" + std::to_string(count - 1)});
            check_eq(doc.root()["r0"].as_int64(), std::int64_t{0});
          }
        }
      }
      {
        builder deep;
        for (std::size_t depth = 0; depth < 16; ++depth) {
          if (depth % 2 == 0) {
            deep.begin_object().key("next");
          } else {
            deep.begin_array();
          }
        }
        deep.integer(42);
        for (std::size_t depth = 0; depth < 16; ++depth) {
          if ((15 - depth) % 2 == 0) {
            deep.end_object();
          } else {
            deep.end_array();
          }
        }
        const document doc = build_ok(deep);
        const std::string text = reflect::json::stringify(doc);
        check_eq(reflect::json::stringify(parse_ok(text)), text);
      }
    }};

// @test builder.regression.pending_key_slot_reuse_and_wide_cases
[[maybe_unused]] static const registrar test_builder_pending_key_reuse{
    "builder.regression.pending_key_slot_reuse_and_wide_cases", [] {
      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;

      builder first(first_options);
      first.begin_object();
      for (int i = 0; i < 12; ++i) {
        const std::string key = "f" + std::to_string(i);
        first.key(key)
            .begin_object()
            .key("id")
            .integer(i)
            .end_object();
      }
      first.key("f0").begin_array().integer(99).end_array();
      first.key("f11").string("ignored");
      first.key("extra").begin_object().key("nested").boolean(true).end_object();
      first.end_object();
      const document first_doc = build_ok(first);
      check_eq(first_doc.root().size(), std::size_t{13});
      check_eq(first_doc.root()["f0"]["id"].as_int64(), std::int64_t{0});
      check_eq(first_doc.root()["f11"]["id"].as_int64(), std::int64_t{11});
      check(first_doc.root()["extra"]["nested"].as_bool());
      check_eq(first_doc.root().key_at(12), std::string_view{"extra"});
      const std::string first_text = reflect::json::stringify(first_doc);
      check_eq(reflect::json::stringify(parse_ok(first_text)), first_text);

      builder last(last_options);
      last.begin_object();
      for (int i = 0; i < 12; ++i) {
        const std::string key = "l" + std::to_string(i);
        if (i % 2 == 0) {
          last.key(key).integer(i);
        } else {
          last.key(key).begin_object().key("id").integer(i).end_object();
        }
      }
      last.key("l0").begin_array().begin_object().key("x").null().end_object()
          .end_array();
      last.key("l1").integer(111);
      last.key("l11").begin_object().key("last").integer(11).end_object();
      last.end_object();
      const document last_doc = build_ok(last);
      check_eq(last_doc.root().size(), std::size_t{12});
      check_eq(last_doc.root()["l0"].size(), std::size_t{1});
      check(last_doc.root()["l0"][0]["x"].is_null());
      check_eq(last_doc.root()["l1"].as_int64(), std::int64_t{111});
      check_eq(last_doc.root()["l11"]["last"].as_int64(),
               std::int64_t{11});
      check_eq(last_doc.root().key_at(0), std::string_view{"l0"});
      const std::string last_text = reflect::json::stringify(last_doc);
      check_eq(reflect::json::stringify(parse_ok(last_text)), last_text);

      builder wide(last_options);
      wide.begin_object();
      for (int i = 0; i < 24; ++i) {
        const std::string key = "w" + std::to_string(i);
        switch (i % 4) {
          case 0:
            wide.key(key).integer(i);
            break;
          case 1:
            wide.key(key).begin_array().integer(i).end_array();
            break;
          case 2:
            wide.key(key).begin_object().key("v").string("s").end_object();
            break;
          default:
            wide.key(key).null();
            break;
        }
      }
      wide.key("w0").boolean(true);
      wide.key("w23").begin_object().key("tail").integer(23).end_object();
      wide.key("").string("empty-key");
      wide.key(std::string_view{"nul\0key", 7}).integer(7);
      wide.end_object();
      const document wide_doc = build_ok(wide);
      check_eq(wide_doc.root().size(), std::size_t{26});
      check(wide_doc.root()["w0"].as_bool());
      check_eq(wide_doc.root()["w23"]["tail"].as_int64(), std::int64_t{23});
      check_eq(wide_doc.root()[""].as_string(),
               std::string_view{"empty-key"});
      check_eq(wide_doc.root()[std::string_view{"nul\0key", 7}].as_int64(),
               std::int64_t{7});
      const std::string wide_text = reflect::json::stringify(wide_doc);
      check_eq(reflect::json::stringify(parse_ok(wide_text)), wide_text);
    }};

// @test builder.regression.malformed_and_pending_key_errors
[[maybe_unused]] static const registrar test_builder_malformed_pending{
    "builder.regression.malformed_and_pending_key_errors", [] {
      {
        builder b;
        b.end_object();
        check(b.failed());
        check_eq(b.error().code, error_code::type_mismatch);
        b.clear();
        b.begin_array().integer(1).end_array();
        const document doc = build_ok(b);
        check_eq(reflect::json::stringify(doc), std::string{"[1]"});
      }
      {
        builder b;
        b.end_array();
        check(b.failed());
        check_eq(b.error().code, error_code::type_mismatch);
      }
      {
        builder b;
        b.begin_array().end_object();
        check(b.failed());
        check_eq(b.error().code, error_code::type_mismatch);
        b.clear();
        b.begin_object().key("a").integer(1).end_object();
        check_eq(str_ok(b), std::string{"{\"a\":1}"});
      }
      {
        builder b;
        b.begin_object().key("a").end_object();
        check(b.failed());
        check_eq(b.error().code, error_code::syntax);
        b.clear();
        b.begin_array().end_array();
        check_eq(str_ok(b), std::string{"[]"});
      }
      {
        builder b;
        b.begin_object().integer(1);
        check(b.failed());
        check_eq(b.error().code, error_code::syntax);
        b.clear();
        b.null();
        check_eq(str_ok(b), std::string{"null"});
      }
      {
        builder b;
        b.begin_object().key("a").integer(1).end_object();
        b.integer(2);
        check(b.failed());
        check_eq(b.error().code, error_code::trailing_data);
        b.clear();
        b.begin_object();
        for (int i = 0; i < 10; ++i) {
          const std::string key = "m" + std::to_string(i);
          b.key(key).integer(i);
        }
        b.end_object();
        const document doc = build_ok(b);
        check_eq(doc.root().size(), std::size_t{10});
      }
      {
        builder_options reject_options;
        reject_options.duplicates = duplicate_keys::reject;
        builder b(reject_options);
        b.begin_object();
        for (int i = 0; i < 9; ++i) {
          const std::string key = "d" + std::to_string(i);
          b.key(key).integer(i);
        }
        b.key("d3").integer(300);
        b.end_object();
        expect_builder_error(b, error_code::duplicate_key,
                             "duplicate object key 'd3'");
        b.clear();
        b.begin_object().key("ok").boolean(true).end_object();
        check_eq(str_ok(b), std::string{"{\"ok\":true}"});
      }
      {
        builder b;
        b.begin_object();
        for (int i = 0; i < 9; ++i) {
          const std::string key = "e" + std::to_string(i);
          b.key(key).begin_object().key("v").integer(i).end_object();
        }
        b.end_array();
        check(b.failed());
        check_eq(b.error().code, error_code::type_mismatch);
      }
      {
        builder_options shallow;
        shallow.max_depth = 2;
        builder b(shallow);
        b.begin_array().begin_array().begin_array();
        check(b.failed());
        check_eq(b.error().code, error_code::max_depth);
        b.clear();
        b.begin_array().begin_object().end_object().end_array();
        const document doc = build_ok(b);
        check_eq(reflect::json::stringify(doc), std::string{"[{}]"});
      }
    }};

// @test builder.regression.wide_container_duplicates_and_nul_keys
[[maybe_unused]] static const registrar
    test_builder_regression_wide_container_duplicates_nul_keys{
        "builder.regression.wide_container_duplicates_and_nul_keys", [] {
          builder_options last_options;
          last_options.duplicates = duplicate_keys::last_wins;
          builder last(last_options);
          const std::string nul_key{"a\0b", 3};
          const std::string long_key(300, 'L');
          last.begin_object();
          for (int index = 0; index < 10; ++index) {
            last.key("wide_" + std::to_string(index))
                .begin_object()
                .key("v")
                .integer(index)
                .end_object();
          }
          last.key(std::string_view{}).null();
          last.key(nul_key).begin_array().integer(1).end_array();
          last.key(long_key).string("long");
          last.key("wide_0")
              .begin_array()
              .integer(7)
              .integer(8)
              .end_array();
          last.key("wide_3").string("replaced");
          last.key("wide_9")
              .begin_object()
              .key("inner")
              .begin_object()
              .key("v")
              .boolean(true)
              .end_object()
              .end_object();
          last.end_object();
          const document replaced = build_ok(last);
          check_eq(replaced.root().size(), std::size_t{13});
          check_eq(replaced.root().key_at(0), std::string_view{"wide_0"});
          check_eq(replaced.root().key_at(9), std::string_view{"wide_9"});
          check_eq(replaced.root().key_at(10), std::string_view{});
          check_eq(replaced.root().key_at(11), std::string_view{nul_key});
          check_eq(replaced.root().key_at(12), std::string_view{long_key});
          check_eq(replaced.root()["wide_0"].size(), std::size_t{2});
          check_eq(replaced.root()["wide_0"][1].as_int64(),
                   std::int64_t{8});
          check_eq(replaced.root()["wide_3"].as_string(),
                   std::string_view{"replaced"});
          check(replaced.root()["wide_9"]["inner"]["v"].as_bool());
          check_eq(replaced.root()[nul_key].size(), std::size_t{1});
          check_eq(replaced.root()[long_key].as_string(),
                   std::string_view{"long"});
          const std::string text = reflect::json::stringify(replaced);
          const document reparsed = parse_ok(text);
          check_eq(reflect::json::stringify(reparsed), text);
          check_eq(reparsed.root()[nul_key][0].as_int64(),
                   std::int64_t{1});

          builder_options first_options;
          first_options.duplicates = duplicate_keys::first_wins;
          builder first(first_options);
          first.begin_object();
          for (int index = 0; index < 10; ++index) {
            first.key("k" + std::to_string(index)).integer(index);
          }
          first.key("k0")
              .begin_object()
              .key("ignored")
              .integer(1)
              .end_object();
          first.key("k9").begin_array().integer(2).end_array();
          first.key("extra")
              .begin_object()
              .key(long_key)
              .begin_object()
              .key("ok")
              .boolean(true)
              .end_object()
              .end_object();
          first.end_object();
          const document kept = build_ok(first);
          check_eq(kept.root().size(), std::size_t{11});
          check_eq(kept.root()["k0"].as_int64(), std::int64_t{0});
          check_eq(kept.root()["k9"].as_int64(), std::int64_t{9});
          check(kept.root()["extra"][long_key]["ok"].as_bool());
          check_eq(kept.root().key_at(10), std::string_view{"extra"});
          const std::string kept_text = reflect::json::stringify(kept);
          check_eq(reflect::json::stringify(parse_ok(kept_text)), kept_text);
        }};


// @test builder.regression.staged_entries_and_key_reuse
[[maybe_unused]] static const registrar test_builder_staged_entries_reuse{
    "builder.regression.staged_entries_and_key_reuse", [] {
      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder b(last_options);
      b.begin_object();
      for (int i = 0; i < 20; ++i) {
        const std::string key = "k" + std::to_string(i);
        b.key(key).begin_object().key("value").integer(i).end_object();
      }
      b.key("k0").begin_array().integer(1).integer(2).end_array();
      b.key("k19").string("replaced");
      b.key(std::string_view{"nul\0key", 7}).boolean(true);
      b.end_object();
      const document doc = build_ok(b);
      check_eq(doc.root().size(), std::size_t{21});
      check_eq(doc.root()["k0"].size(), std::size_t{2});
      check_eq(doc.root()["k0"][std::size_t{1}].as_int64(),
               std::int64_t{2});
      check_eq(doc.root()["k19"].as_string(),
               std::string_view{"replaced"});
      check_eq(doc.root()["k7"]["value"].as_int64(), std::int64_t{7});
      check(doc.root()[std::string_view{"nul\0key", 7}].as_bool());

      const std::string text = reflect::json::stringify(doc);
      const document reparsed = parse_ok(text);
      check_eq(reparsed.root().size(), std::size_t{21});
      check_eq(reparsed.root()["k0"][std::size_t{0}].as_int64(),
               std::int64_t{1});
      check_eq(reparsed.root()["k19"].as_string(),
               std::string_view{"replaced"});
      check(reparsed.root()[std::string_view{"nul\0key", 7}].as_bool());

      builder nested(last_options);
      nested.begin_object();
      for (int i = 0; i < 12; ++i) {
        const std::string key = "outer" + std::to_string(i);
        nested.key(key).begin_array();
        for (int j = 0; j < 10; ++j) {
          nested.begin_object().key("n").integer(i * 10 + j).end_object();
        }
        nested.end_array();
      }
      nested.key("outer0").string("tail");
      nested.key("outer11").begin_object().key("x").null().end_object();
      nested.end_object();
      const document nested_doc = build_ok(nested);
      check_eq(nested_doc.root().size(), std::size_t{12});
      check_eq(nested_doc.root()["outer0"].as_string(),
               std::string_view{"tail"});
      check_eq(nested_doc.root()["outer5"].size(), std::size_t{10});
      check_eq(nested_doc.root()["outer5"][std::size_t{9}]["n"].as_int64(),
               std::int64_t{59});
      check(nested_doc.root()["outer11"]["x"].is_null());

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder kept(first_options);
      kept.begin_object();
      for (int i = 0; i < 18; ++i) {
        const std::string key = "w" + std::to_string(i);
        kept.key(key).begin_object().key("id").integer(i).end_object();
      }
      kept.key("w3").integer(300);
      kept.key("w0").begin_array().integer(9).end_array();
      kept.end_object();
      const document kept_doc = build_ok(kept);
      check_eq(kept_doc.root().size(), std::size_t{18});
      check_eq(kept_doc.root()["w3"]["id"].as_int64(), std::int64_t{3});
      check_eq(kept_doc.root()["w0"]["id"].as_int64(), std::int64_t{0});
      check_eq(kept_doc.root().key_at(0), std::string_view{"w0"});
      check_eq(kept_doc.root().key_at(17), std::string_view{"w17"});

      builder empty;
      empty.begin_object().end_object();
      const document empty_doc = build_ok(empty);
      check_eq(reflect::json::stringify(empty_doc), std::string{"{}"});

      builder malformed;
      malformed.begin_array();
      auto bad = malformed.build();
      check(!bad.has_value());
    }};

// @test builder.value.first_wins_skips_discarded_payload_validation
[[maybe_unused]] static const registrar
    test_builder_first_wins_discarded_payload_validation{
        "builder.value.first_wins_skips_discarded_payload_validation", [] {
          builder_options first_options;
          first_options.duplicates = duplicate_keys::first_wins;
          first_options.max_depth = 1;

          builder scalar(first_options);
          scalar.begin_object()
              .key("a")
              .integer(1)
              .key("a")
              .number(std::numeric_limits<double>::quiet_NaN())
              .key("b")
              .number(2.0)
              .end_object();
          reflect::test::check(
              scalar.ok(), "first_wins drops discarded non-finite scalar");
          const document scalar_doc = build_ok(scalar);
          check_eq(reflect::json::stringify(scalar_doc),
                   std::string{R"({"a":1,"b":2})"});

          builder generic(first_options);
          generic.begin_object()
              .key("a")
              .integer(1)
              .key("a")
              .value(std::vector<int>{2})
              .key("b")
              .integer(3)
              .end_object();
          reflect::test::check(
              generic.ok(), "first_wins drops discarded composite payload");
          const document generic_doc = build_ok(generic);
          check_eq(reflect::json::stringify(generic_doc),
                   std::string{R"({"a":1,"b":3})"});

          engine::builder raw;
          const auto one = raw.make_int64(1);
          std::uint32_t array_elements[1] = {raw.make_int64(2)};
          const auto array = raw.make_array_from(array_elements, 1);
          const document embedded =
              raw.finish(raw.make_object({{"a", one}, {"a", array}}));

          builder embedded_first(first_options);
          embedded_first.begin_object()
              .key("a")
              .integer(7)
              .key("a")
              .value(embedded)
              .end_object();
          reflect::test::check(
              embedded_first.ok(),
              "first_wins drops discarded embedded document payload");
          const document embedded_first_doc = build_ok(embedded_first);
          check_eq(reflect::json::stringify(embedded_first_doc),
                   std::string{R"({"a":7})"});

          engine::builder nan_raw;
          const document nan_document =
              nan_raw.finish(
                  nan_raw.make_double(std::numeric_limits<double>::quiet_NaN()));
          builder nan_first(first_options);
          nan_first.begin_object()
              .key("a")
              .integer(7)
              .key("a")
              .value(nan_document)
              .end_object();
          reflect::test::check(
              nan_first.ok(),
              "first_wins drops discarded non-finite embedded value");
          const document nan_first_doc = build_ok(nan_first);
          check_eq(reflect::json::stringify(nan_first_doc),
                   std::string{R"({"a":7})"});

          builder_options last_options = first_options;
          last_options.duplicates = duplicate_keys::last_wins;
          builder scalar_last(last_options);
          scalar_last.begin_object()
              .key("a")
              .integer(1)
              .key("a")
              .number(std::numeric_limits<double>::quiet_NaN())
              .end_object();
          expect_builder_error(
              scalar_last, error_code::number_out_of_range,
              "number() requires a finite double value");

          builder generic_last(last_options);
          generic_last.begin_object()
              .key("a")
              .integer(1)
              .key("a")
              .value(std::vector<int>{2})
              .end_object();
          expect_builder_error(generic_last, error_code::max_depth,
                               "maximum nesting depth exceeded");

          builder embedded_last(last_options);
          embedded_last.begin_object()
              .key("a")
              .integer(7)
              .key("a")
              .value(embedded)
              .end_object();
          expect_builder_error(embedded_last, error_code::max_depth,
                               "maximum nesting depth exceeded");

          builder nan_last(last_options);
          nan_last.begin_object()
              .key("a")
              .integer(7)
              .key("a")
              .value(nan_document)
              .end_object();
          expect_builder_error(nan_last, error_code::number_out_of_range,
                               "value contains a non-finite number");
        }};

}  // namespace
