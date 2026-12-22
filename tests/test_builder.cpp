#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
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
      check(last.failed());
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

}  // namespace
