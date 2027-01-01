#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.ondemand;
import reflect.simd;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::kind;
using reflect::json::ondemand::document;
using reflect::json::ondemand::field;
using reflect::json::ondemand::number_type;
using reflect::json::ondemand::object_lookup;
using reflect::json::ondemand::owning_document;
using reflect::json::ondemand::raw_json_string;
using reflect::json::ondemand::value;
using reflect::test::check;
using reflect::test::check_eq;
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

document parse_doc(std::string_view input,
                   std::source_location location =
                       std::source_location::current()) {
  auto parsed = reflect::json::ondemand::parse(input);
  if (!parsed) {
    fail("expected ondemand parse success for " + quote(input) +
             " but got " + reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

template <class T>
T parse_typed(std::string_view input,
              std::source_location location =
                  std::source_location::current()) {
  auto parsed = reflect::json::ondemand::parse<T>(input);
  if (!parsed) {
    fail("expected typed parse success for " + quote(input) + " but got " +
             reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

void expect_parse_error(std::string_view input, std::size_t offset,
                        std::string_view message,
                        std::source_location location =
                            std::source_location::current()) {
  auto parsed = reflect::json::ondemand::parse(input);
  if (parsed) {
    fail("expected parse failure for " + quote(input), location);
  }
  const error got = parsed.error();
  if (got.offset != offset || got.message != message) {
    fail("for " + quote(input) + " expected error{offset=" +
             std::to_string(offset) + ", message=" + quote(message) +
             "} but got " + reflect::test::describe(got),
         location);
  }
}

template <class T>
void expect_typed_error(std::string_view input, std::size_t offset,
                        std::string_view message,
                        std::source_location location =
                            std::source_location::current()) {
  auto parsed = reflect::json::ondemand::parse<T>(input);
  if (parsed) {
    fail("expected typed parse failure for " + quote(input), location);
  }
  const error got = parsed.error();
  if (got.offset != offset || got.message != message) {
    fail("for " + quote(input) + " as typed value expected error{offset=" +
             std::to_string(offset) + ", message=" + quote(message) +
             "} but got " + reflect::test::describe(got),
         location);
  }
}

struct od_address_t {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const od_address_t&) {
  return std::tuple{
      field{"city", &od_address_t::city},
      field{"zip", &od_address_t::zip},
  };
}

struct od_person_t {
  std::string name;
  int age = 0;
  double score = 0.0;
  bool active = false;
  std::vector<int> scores;
  std::optional<std::string> nickname;
  od_address_t address;
};

auto reflect_fields(const od_person_t&) {
  return std::tuple{
      field{"name", &od_person_t::name},
      field{"age", &od_person_t::age},
      field{"score", &od_person_t::score},
      field{"active", &od_person_t::active},
      field{"scores", &od_person_t::scores},
      field{"nickname", &od_person_t::nickname},
      field{"address", &od_person_t::address},
  };
}

struct od_unsigned_t {
  unsigned int count = 0;
  unsigned int limit = 0;
};

auto reflect_fields(const od_unsigned_t&) {
  return std::tuple{
      field{"count", &od_unsigned_t::count},
      field{"limit", &od_unsigned_t::limit},
  };
}

struct od_empty_t {};

auto reflect_fields(const od_empty_t&) { return std::tuple<>{}; }

struct od_nested_optional_t {
  std::optional<od_address_t> address;
};

auto reflect_fields(const od_nested_optional_t&) {
  return std::tuple{
      field{"address", &od_nested_optional_t::address},
  };
}

struct od_item_t {
  int id = 0;
  std::string name;
  bool flag = false;
  std::vector<int> vals;
};

auto reflect_fields(const od_item_t&) {
  return std::tuple{
      field{"id", &od_item_t::id},
      field{"name", &od_item_t::name},
      field{"flag", &od_item_t::flag},
      field{"vals", &od_item_t::vals},
  };
}

struct od_dispatch_t {
  int aa = 0;
  int ab = 0;
  std::string ac;
  int other = 0;
};

auto reflect_fields(const od_dispatch_t&) {
  return std::tuple{
      field{"aa", &od_dispatch_t::aa},
      field{"ab", &od_dispatch_t::ab},
      field{"ac", &od_dispatch_t::ac},
      field{"other", &od_dispatch_t::other},
  };
}

struct od_empty_name_t {
  int value = 0;
};

auto reflect_fields(const od_empty_name_t&) {
  return std::tuple{
      field{"", &od_empty_name_t::value},
  };
}

struct od_limits_t {
  std::int64_t lo = 0;
  std::int64_t hi = 0;
  double value = 0.0;
  std::string text;
  bool flag = false;
};

auto reflect_fields(const od_limits_t&) {
  return std::tuple{
      field{"lo", &od_limits_t::lo},
      field{"hi", &od_limits_t::hi},
      field{"value", &od_limits_t::value},
      field{"text", &od_limits_t::text},
      field{"flag", &od_limits_t::flag},
  };
}

// @test ondemand.parse_root_types
[[maybe_unused]] static const registrar test_ondemand_parse_root_types{
    "ondemand.parse_root_types", [] {
      document null_doc = parse_doc("null");
      check(null_doc.valid(), "document valid");
      check_eq(null_doc.size(), std::size_t{4});
      check_eq(null_doc.input().size(), std::size_t{4});
      value null_value = null_doc.root();
      check(null_value.valid(), "root valid");
      check(null_value.is_null(), "root is null");
      check(!null_value.is_bool(), "null is not bool");
      check_eq(static_cast<int>(null_value.type()),
               static_cast<int>(kind::null_value));
      check_eq(null_value.raw(), std::string_view{"null"});
      check_eq(null_value.as_bool(), false);
      check_eq(null_value.as_int64(), std::int64_t{0});
      check_eq(null_value.as_string(), std::string_view{});
      check_eq(null_value.size(), std::size_t{0});
      check(null_value.empty(), "scalar empty");
      check_eq(static_cast<int>(null_doc.type()),
               static_cast<int>(kind::null_value));
      check_eq(null_doc.raw(), std::string_view{"null"});

      document true_doc = parse_doc("true");
      check(true_doc.root().is_bool(), "true is bool");
      check(true_doc.root().as_bool(), "true value");
      check_eq(static_cast<int>(true_doc.root().type()),
               static_cast<int>(kind::boolean));
      document false_doc = parse_doc("false");
      check(!false_doc.root().as_bool(), "false value");

      document int_doc = parse_doc("42");
      value int_value = int_doc.root();
      check(int_value.is_int64(), "42 is int64");
      check(int_value.is_number(), "42 is number");
      check(!int_value.is_double(), "42 is not double");
      check_eq(static_cast<int>(int_value.type()),
               static_cast<int>(kind::integer));
      check_eq(int_value.as_int64(), std::int64_t{42});
      check_eq(int_value.as_double(), 42.0);
      check(int_value.get_int64().has_value(), "get_int64 succeeds");
      check_eq(*int_value.get_int64(), std::int64_t{42});
      check_eq(*int_value.get_double(), 42.0);

      document negative_doc = parse_doc("-42");
      check_eq(negative_doc.root().as_int64(), std::int64_t{-42});

      document double_doc = parse_doc("3.5");
      value double_value = double_doc.root();
      check(double_value.is_double(), "3.5 is double");
      check(double_value.is_number(), "3.5 is number");
      check(!double_value.is_int64(), "3.5 not int64");
      check_eq(static_cast<int>(double_value.type()),
               static_cast<int>(kind::floating));
      check_eq(double_value.as_double(), 3.5);
      check_eq(double_value.as_int64(), std::int64_t{0});

      document exponent_doc = parse_doc("1e2");
      check(exponent_doc.root().is_double(), "1e2 is floating kind");
      check(exponent_doc.root().is_number(), "1e2 is number");
      check_eq(exponent_doc.root().as_double(), 100.0);
      check_eq(exponent_doc.root().as_int64(), std::int64_t{0});

      document huge_int_doc = parse_doc("999999999999999999999999");
      check(huge_int_doc.root().is_number(), "huge integer is number");
      check(huge_int_doc.root().is_double(), "huge integer classifies double");
      check_eq(huge_int_doc.root().as_int64(), std::int64_t{0});
      check(huge_int_doc.root().as_double() > 9.9e22, "huge double value");

      document string_doc = parse_doc("\"hello\"");
      value string_value = string_doc.root();
      check(string_value.is_string(), "string type");
      check_eq(static_cast<int>(string_value.type()),
               static_cast<int>(kind::string));
      check_eq(string_value.as_string(), std::string_view{"hello"});
      check_eq(string_value.raw(), std::string_view{"\"hello\""});
      check_eq(string_value.raw_string(), std::string_view{"hello"});
      check_eq(*string_value.get_string(), std::string_view{"hello"});
      check_eq(string_doc.to<std::string>(), std::string{"hello"});

      document array_doc = parse_doc("[1,2]");
      check(array_doc.root().is_array(), "array type");
      check_eq(static_cast<int>(array_doc.root().type()),
               static_cast<int>(kind::array));
      check_eq(array_doc.root().size(), std::size_t{2});

      document object_doc = parse_doc("{\"a\":1}");
      check(object_doc.root().is_object(), "object type");
      check_eq(static_cast<int>(object_doc.root().type()),
               static_cast<int>(kind::object));
      check_eq(object_doc.root().size(), std::size_t{1});
    }};

// @test ondemand.zero_copy_strings
[[maybe_unused]] static const registrar test_ondemand_zero_copy_strings{
    "ondemand.zero_copy_strings", [] {
      const std::string input =
          "{\"a\":\"hello world\",\"b\":[\"nested\"],\"c\":{\"d\":\"deep\"}}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      const value a = root["a"];
      check(a.is_string(), "a is string");
      const std::string_view a_text = a.as_string();
      check_eq(a_text, std::string_view{"hello world"});
      check(a_text.data() == input.data() + input.find("hello world"),
            "unescaped string points into input");
      const std::string_view a_typed = *a.get<std::string_view>();
      check(a_typed.data() == a_text.data(), "typed string_view zero-copy");
      check_eq(a_typed.size(), std::size_t{11});
      check(root.key_at(0).data() == input.data() + input.find("\"a\"") + 1,
            "unescaped key points into input");
      check(root.key_at(0) == std::string_view{"a"}, "key_at zero-copy");

      const value b0 = root["b"][0];
      check(b0.as_string().data() == input.data() + input.find("nested"),
            "nested array string zero-copy");
      check_eq(b0.as_string(), std::string_view{"nested"});

      const value deep = root["c"]["d"];
      check(deep.as_string().data() == input.data() + input.find("deep"),
            "deep object string zero-copy");
      check_eq(deep.as_string(), std::string_view{"deep"});

      const std::string root_input = "\"standalone\"";
      const document root_doc = parse_doc(root_input);
      const std::string_view standalone = root_doc.root().as_string();
      check(standalone.data() == root_input.data() + 1,
            "root string starts after opening quote");
      check_eq(standalone, std::string_view{"standalone"});
      check_eq(root_doc.root().raw(), std::string_view{"\"standalone\""});
      check_eq(root_doc.root().raw_string(), std::string_view{"standalone"});
    }};

// @test ondemand.escaped_strings
[[maybe_unused]] static const registrar test_ondemand_escaped_strings{
    "ondemand.escaped_strings", [] {
      const std::string input = R"json({
        "a": "line\n\"quote\"\\slash\/\b\f\r\t",
        "b": "\u0041\u00e9\u20ac",
        "emoji": "\uD83D\uDE00",
        "nul": "a\u0000b",
        "k\u0065y": "escaped-key",
        "num": 7
      })json";
      const document doc = parse_doc(input);
      const value root = doc.root();
      const value a = root["a"];
      check(a.is_string(), "escaped string is string");
      check_eq(a.as_string(),
               std::string_view{"line\n\"quote\"\\slash/\b\f\r\t"});
      check_eq(*a.get_string(),
               std::string_view{"line\n\"quote\"\\slash/\b\f\r\t"});
      check_eq(a.raw(),
               std::string_view{R"json("line\n\"quote\"\\slash\/\b\f\r\t")json"});
      check_eq(a.raw_string(),
               std::string_view{R"json(line\n\"quote\"\\slash\/\b\f\r\t)json"});
      check_eq(*a.get<std::string>(),
               std::string{"line\n\"quote\"\\slash/\b\f\r\t"});

      const value b = root["b"];
      check_eq(b.as_string(),
               std::string{"A"} + bytes({0xC3, 0xA9}) +
                   bytes({0xE2, 0x82, 0xAC}));
      check_eq(root["emoji"].as_string(), bytes({0xF0, 0x9F, 0x98, 0x80}));

      const std::string_view nul = root["nul"].as_string();
      check_eq(nul.size(), std::size_t{3});
      check_eq(nul[0], 'a');
      check_eq(nul[1], '\0');
      check_eq(nul[2], 'b');

      const value escaped_key = root["key"];
      check(escaped_key.valid(), "escaped key lookup works");
      check_eq(escaped_key.as_string(), std::string_view{"escaped-key"});
      check(root.contains("key"), "contains escaped key");
      check_eq(root.key_at(0), std::string_view{"a"});
      check_eq(root.key_at(4), std::string_view{"key"});

      const value decoded_first = root["a"];
      const std::string_view first_view = decoded_first.as_string();
      const std::string_view second_view = root["b"].as_string();
      check_eq(first_view,
               std::string_view{"line\n\"quote\"\\slash/\b\f\r\t"});
      check_eq(second_view,
               std::string{"A"} + bytes({0xC3, 0xA9}) +
                   bytes({0xE2, 0x82, 0xAC}));

      const auto error = root["num"].get_string();
      check(!error.has_value(), "get_string rejects number");
      check_eq(error.error().offset, input.find("7"));
      check_eq(error.error().message, std::string{"expected string"});
    }};

// @test ondemand.arrays_iteration
[[maybe_unused]] static const registrar test_ondemand_arrays_iteration{
    "ondemand.arrays_iteration", [] {
      const document doc =
          parse_doc("[1,\"two\",[3,4],{\"five\":5},null,true,[],{}]");
      const value root = doc.root();
      check(root.is_array(), "root array");
      check_eq(root.size(), std::size_t{8});
      check(!root.empty(), "non-empty array");
      check_eq(root[0].as_int64(), std::int64_t{1});
      check_eq(root[1].as_string(), std::string_view{"two"});
      check(root[2].is_array(), "nested array");
      check_eq(root[2].size(), std::size_t{2});
      check_eq(root[2][1].as_int64(), std::int64_t{4});
      check_eq(root[3]["five"].as_int64(), std::int64_t{5});
      check(root[4].is_null(), "array null");
      check(root[5].as_bool(), "array true");
      check(root[6].empty(), "array empty nested");
      check(root[7].empty(), "object empty nested");
      check(!root[8].valid(), "out of range invalid");
      check(!root[0][0].valid(), "scalar subscript invalid");

      const auto elements = root.elements();
      check_eq(elements.size(), std::size_t{8});
      check(!elements.empty(), "elements not empty");
      std::size_t index = 0;
      for (value element : elements) {
        if (index == 0) {
          check_eq(element.as_int64(), std::int64_t{1});
        } else if (index == 1) {
          check_eq(element.as_string(), std::string_view{"two"});
        } else if (index == 2) {
          check_eq(element.size(), std::size_t{2});
        } else if (index == 3) {
          check_eq(element["five"].as_int64(), std::int64_t{5});
        } else if (index == 4) {
          check(element.is_null(), "iter null");
        } else if (index == 5) {
          check(element.as_bool(), "iter true");
        } else if (index == 6 || index == 7) {
          check(element.empty(), "iter empty container");
        }
        ++index;
      }
      check_eq(index, std::size_t{8});

      const document nested_doc = parse_doc("[[1,2],[3,[4,5]],[]]");
      const value nested = nested_doc.root();
      check_eq(nested[0][0].as_int64(), std::int64_t{1});
      check_eq(nested[0][1].as_int64(), std::int64_t{2});
      check_eq(nested[1][0].as_int64(), std::int64_t{3});
      check_eq(nested[1][1][1].as_int64(), std::int64_t{5});
      check(nested[2].empty(), "empty nested array");
      std::vector<std::int64_t> collected;
      for (value pair : nested[0].elements()) {
        collected.push_back(pair.as_int64());
      }
      check_eq(collected.size(), std::size_t{2});
      check_eq(collected[0], std::int64_t{1});
      check_eq(collected[1], std::int64_t{2});

      const value earlier = nested[1];
      const value later = nested[0];
      check_eq(later[0].as_int64(), std::int64_t{1});
      check_eq(earlier[1][0].as_int64(), std::int64_t{4});

      const document empty_doc = parse_doc("[]");
      check(empty_doc.root().empty(), "empty array");
      check_eq(empty_doc.root().size(), std::size_t{0});
      std::size_t count = 0;
      for (value ignored : empty_doc.root().elements()) {
        (void)ignored;
        ++count;
      }
      check_eq(count, std::size_t{0});
    }};

// @test ondemand.objects_iteration
[[maybe_unused]] static const registrar test_ondemand_objects_iteration{
    "ondemand.objects_iteration", [] {
      const document doc = parse_doc(
          "{\"a\":1,\"b\":{\"c\":2},\"d\":[3,4],\"e\":null,\"f\":false}");
      const value root = doc.root();
      check(root.is_object(), "root object");
      check_eq(root.size(), std::size_t{5});
      check(root.contains("a"), "contains a");
      check(root.contains("b"), "contains b");
      check(root.contains("e"), "contains null member");
      check(!root.contains("missing"), "missing key");
      check(root.find("a").has_value(), "find present");
      check(!root.find("missing").has_value(), "find absent");

      const value found_e = root.find("e").value();
      check(found_e.valid(), "present null value valid");
      check(found_e.is_null(), "present null is null");
      check(!root["missing"].valid(), "missing value invalid");
      check(!root["missing"].is_null(), "missing value is not valid null");

      check_eq(root.key_at(0), std::string_view{"a"});
      check_eq(root.key_at(1), std::string_view{"b"});
      check_eq(root.key_at(2), std::string_view{"d"});
      check_eq(root.key_at(3), std::string_view{"e"});
      check_eq(root.key_at(4), std::string_view{"f"});
      check_eq(root.key_at(5), std::string_view{});

      const auto members = root.members();
      check_eq(members.size(), std::size_t{5});
      check(!members.empty(), "members not empty");
      std::vector<std::string> keys;
      std::vector<std::string> kinds;
      for (auto [key, item] : root.items()) {
        keys.emplace_back(key);
        if (item.is_number()) {
          kinds.emplace_back("number:" + std::to_string(item.as_int64()));
        } else if (item.is_object()) {
          kinds.emplace_back("object:" +
                             std::to_string(item["c"].as_int64()));
        } else if (item.is_array()) {
          kinds.emplace_back("array:" +
                             std::to_string(item[1].as_int64()));
        } else if (item.is_null()) {
          kinds.emplace_back("null");
        } else if (item.is_bool()) {
          kinds.emplace_back(item.as_bool() ? "true" : "false");
        } else {
          kinds.emplace_back("other");
        }
      }
      check_eq(keys.size(), std::size_t{5});
      check_eq(keys[0], std::string{"a"});
      check_eq(keys[1], std::string{"b"});
      check_eq(keys[2], std::string{"d"});
      check_eq(keys[3], std::string{"e"});
      check_eq(keys[4], std::string{"f"});
      check_eq(kinds[0], std::string{"number:1"});
      check_eq(kinds[1], std::string{"object:2"});
      check_eq(kinds[2], std::string{"array:4"});
      check_eq(kinds[3], std::string{"null"});
      check_eq(kinds[4], std::string{"false"});

      for (const auto& member : root.members()) {
        check(!member.key.empty(), "member key not empty");
        check(member.value.valid(), "member value valid");
      }
      for (auto [key, item] : root["b"].items()) {
        check_eq(key, std::string_view{"c"});
        check_eq(item.as_int64(), std::int64_t{2});
      }

      const document escaped_doc = parse_doc("{\"a\\u0062\":true}");
      check(escaped_doc.root().contains("ab"), "escaped key contains");
      check(escaped_doc.root()["ab"].as_bool(), "escaped key access");
      check_eq(escaped_doc.root().key_at(0), std::string_view{"ab"});
      for (auto [key, item] : escaped_doc.root().items()) {
        check_eq(key, std::string_view{"ab"});
        check(item.as_bool(), "escaped key member value");
      }

      const document empty_doc = parse_doc("{}");
      check(empty_doc.root().empty(), "empty object");
      check_eq(empty_doc.root().size(), std::size_t{0});
      std::size_t count = 0;
      for (auto [key, item] : empty_doc.root().members()) {
        (void)key;
        (void)item;
        ++count;
      }
      check_eq(count, std::size_t{0});
      check(!empty_doc.root().contains("x"), "empty contains false");
      check(!empty_doc.root()["x"].valid(), "empty lookup invalid");
    }};

// @test ondemand.json_pointer
[[maybe_unused]] static const registrar test_ondemand_json_pointer{
    "ondemand.json_pointer", [] {
      const document doc = parse_doc(
          "{\"a\":[10,{\"b\":true}],\"m~n\":{\"slash/key\":[1,2]},"
          "\"\":{\"x\":null},\"arr\":[[5]],\"01\":\"key\"}");
      const value root = doc.root();

      check(root.at("").valid(), "empty pointer is root");
      check_eq(root.at("/a/0").as_int64(), std::int64_t{10});
      check(root.at("/a/1/b").as_bool(), "pointer bool");
      check_eq(root.at("/m~0n/slash~1key/1").as_int64(), std::int64_t{2});
      check(root.at("//x").valid(), "empty key pointer");
      check(root.at("//x").is_null(), "empty key pointer null");
      check_eq(root.at("/arr/0/0").as_int64(), std::int64_t{5});
      check_eq(root.at("/01").as_string(), std::string_view{"key"});
      check_eq(root.at("/a/0").offset(), std::size_t{6});
      check_eq(root.at_pointer("/m~0n/slash~1key/1").as_int64(),
               std::int64_t{2});

      check(!root.at("a/0").valid(), "pointer needs leading slash");
      check(!root.at("/a/01").valid(), "array index leading zero invalid");
      check(!root.at("/a/5").valid(), "array index out of range");
      check(!root.at("/missing").valid(), "missing pointer key");
      check(!root.at("/m~2n").valid(), "bad tilde escape");
      check(!root.at("/m~").valid(), "trailing tilde");
      check(!root.at("/a/-").valid(), "non-numeric array index");
      check(!root.at("/a/0/x").valid(), "descend into scalar");
      check(!root.at("/a/999999999999999999999999999999").valid(),
            "overflowing index invalid");
      check(!root.at("/missing/a~2").valid(),
            "malformed escape masked by missing key rejected");
      check(!root.at("/a/0/deeper/a~2").valid(),
            "malformed escape masked by scalar rejected");
      const auto early_escape = root.get_path<int>("/missing/a~2");
      check(!early_escape.has_value(), "get_path prevalidates escapes");
      if (!early_escape) {
        check_eq(early_escape.error().code, error_code::invalid_pointer);
        check_eq(early_escape.error().message,
                 std::string{"invalid pointer escape"});
        check_eq(early_escape.error().path, std::string{"/missing/a~2"});
        check_eq(early_escape.error().offset, std::size_t{0});
        check_eq(early_escape.error().line, std::uint32_t{1});
        check_eq(early_escape.error().column, std::uint32_t{1});
      }
      const auto bad_index = root.get_path<int>("/a/01");
      check(!bad_index.has_value(), "get_path rejects leading zero index");
      if (!bad_index) {
        check_eq(bad_index.error().code, error_code::invalid_pointer);
        check_eq(bad_index.error().message,
                 std::string{"invalid array index in pointer"});
        check_eq(bad_index.error().path, std::string{"/a/01"});
      }
    }};

// @test ondemand.owning_and_moves
[[maybe_unused]] static const registrar test_ondemand_owning_and_moves{
    "ondemand.owning_and_moves", [] {
      std::string source =
          "{\"id\":123,\"name\":\"a-long-owning-document-with-enough-bytes-"
          "to-avoid-short-string-optimization\",\"escaped\":\"line\\nnext\","
          "\"nested\":[1,2,3]}";
      auto owned_result =
          reflect::json::ondemand::parse_owning(std::string{source});
      check(owned_result.has_value(), "parse_owning succeeds");
      owning_document owned = std::move(*owned_result);
      check_eq(owned.input().size(), source.size());
      check_eq(owned.size(), source.size());
      check(!owned.empty(), "owning doc not empty");
      check_eq(owned.type() == kind::object, true);
      check(owned.raw() == source, "owning raw root");
      check_eq(owned["id"].as_int64(), std::int64_t{123});
      const value owned_name = owned["name"];
      check_eq(owned_name.as_string(),
               std::string_view{"a-long-owning-document-with-enough-bytes-"
                                "to-avoid-short-string-optimization"});
      check(owned_name.as_string().data() >= owned.input().data() &&
                owned_name.as_string().data() <
                    owned.input().data() + owned.input().size(),
            "owning string points into owned storage");
      check_eq(owned["escaped"].as_string(), std::string_view{"line\nnext"});
      check_eq(owned["nested"][1].as_int64(), std::int64_t{2});
      check_eq(owned.to<od_address_t>().has_value(), false);

      owning_document moved = std::move(owned);
      check_eq(moved["id"].as_int64(), std::int64_t{123});
      const value moved_name = moved["name"];
      check(moved_name.as_string().data() >= moved.input().data(),
            "moved owning string points into new storage");
      check_eq(moved_name.as_string(),
               std::string_view{"a-long-owning-document-with-enough-bytes-"
                                "to-avoid-short-string-optimization"});
      check_eq(moved["escaped"].as_string(), std::string_view{"line\nnext"});
      check_eq(moved["nested"][2].as_int64(), std::int64_t{3});

      owning_document assigned;
      assigned = std::move(moved);
      check_eq(assigned["nested"][0].as_int64(), std::int64_t{1});
      check_eq(assigned.root().size(), std::size_t{4});
      check_eq(assigned.as_document().root()["id"].as_int64(),
               std::int64_t{123});

      const auto bad_owned =
          reflect::json::ondemand::parse_owning(std::string{"[1,"});
      check(!bad_owned.has_value(), "parse_owning rejects malformed");
      check_eq(bad_owned.error().offset, std::size_t{3});
      check_eq(bad_owned.error().message,
               std::string{"unexpected end of input in array"});

      const std::string external = "{\"a\":[1,2],\"b\":\"x\"}";
      document doc = parse_doc(external);
      check_eq(doc.root()["b"].as_string(), std::string_view{"x"});
      document moved_doc = std::move(doc);
      check(moved_doc.valid(), "moved document valid");
      check_eq(moved_doc.root()["a"][0].as_int64(), std::int64_t{1});
      check_eq(moved_doc.root()["b"].as_string(), std::string_view{"x"});
      document assigned_doc;
      assigned_doc = std::move(moved_doc);
      check_eq(assigned_doc.root()["a"][1].as_int64(), std::int64_t{2});
      check_eq(assigned_doc.root()["b"].as_string(), std::string_view{"x"});
    }};

// @test ondemand.malformed_parse_errors
[[maybe_unused]] static const registrar test_ondemand_malformed_parse_errors{
    "ondemand.malformed_parse_errors", [] {
      expect_parse_error("", 0, "unexpected end of input");
      expect_parse_error("[1,]", 3, "trailing comma in array");
      expect_parse_error("{\"a\":1} x", 8, "trailing data after JSON value");
      expect_parse_error("bad", 0, "invalid literal");
      expect_parse_error("\"\\x\"", 1, "invalid escape sequence");
      expect_parse_error("[1 2]", 3, "expected ',' or ']' in array");
      expect_parse_error("{\"a\" 1}", 5, "expected ':' after object key");
      expect_parse_error("01", 1, "invalid number: leading zero");
      expect_typed_error<int>("[1,]", 3, "trailing comma in array");
      expect_typed_error<int>("\"hi\"", 0, "expected integer");
      expect_parse_error(bytes({'"', 0xC0, 0xAF, '"'}), 1,
                         "invalid UTF-8 sequence");
      const auto embedded = reflect::json::ondemand::parse("\"a\nb\"");
      check(!embedded.has_value(), "raw newline rejected");
      check_eq(embedded.error().offset, std::size_t{2});
      check_eq(embedded.error().message,
               std::string{"invalid control character in string"});
    }};

// @test ondemand.failed_accessor_location_budget
[[maybe_unused]] static const registrar test_ondemand_failed_accessor_location_budget{
    "ondemand.failed_accessor_location_budget", [] {
      constexpr std::size_t line_count = 64;
      std::string multiline = "[\n";
      for (std::size_t i = 0; i < line_count; ++i) {
        if (i != 0) {
          multiline += ",\n";
        }
        multiline += " 0";
      }
      multiline += "\n]";
      const document line_doc = parse_doc(multiline);
      std::size_t line_index = 0;
      for (const value element : line_doc.root().elements()) {
        const std::size_t offset = 3U + line_index * 4U;
        const std::uint32_t expected_line =
            static_cast<std::uint32_t>(line_index + 2U);
        const auto object = element.get_object();
        check(!object.has_value(), "multiline element is not object");
        if (!object) {
          check_eq(object.error().offset, offset);
          check_eq(object.error().line, expected_line);
          check_eq(object.error().column, std::uint32_t{2});
        }
        ++line_index;
      }
      check_eq(line_index, line_count);

      constexpr std::size_t element_count = 100000;
      std::string input;
      input.reserve(element_count * 2U + 1U);
      input.push_back('[');
      for (std::size_t i = 0; i < element_count; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input.push_back('0');
      }
      input.push_back(']');
      const document doc = parse_doc(input);
      const auto elements = doc.root().elements();
      check_eq(elements.size(), element_count);
      const auto started = std::chrono::steady_clock::now();
      bool exact = true;
      std::size_t mismatch_index = element_count;
      std::size_t index = 0;
      for (const value element : elements) {
        const std::size_t offset = 1U + index * 2U;
        const std::uint32_t column =
            static_cast<std::uint32_t>(offset + 1U);
        const auto verify = [&](const auto& result,
                                std::string_view message) {
          if (result.has_value()) {
            exact = false;
            if (mismatch_index == element_count) {
              mismatch_index = index;
            }
            return;
          }
          const error& problem = result.error();
          if (problem.code != error_code::type_mismatch ||
              problem.message != message || problem.offset != offset ||
              problem.line != std::uint32_t{1} ||
              problem.column != column) {
            exact = false;
            if (mismatch_index == element_count) {
              mismatch_index = index;
            }
          }
        };
        verify(element.get_object(), "expected object");
        verify(element.get_string(), "expected string");
        verify(element.get_bool(), "expected boolean");
        ++index;
      }
      const double elapsed_ms =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - started)
              .count();
      check_eq(index, element_count);
      check(exact, "all failed accessor diagnostics exact at index " +
                       std::to_string(mismatch_index));
      check(elapsed_ms < 10000.0,
            "repeated failed accessors within budget: " +
                std::to_string(elapsed_ms) + " ms");
    }};

// @test ondemand.typed_scalars
[[maybe_unused]] static const registrar test_ondemand_typed_scalars{
    "ondemand.typed_scalars", [] {
      check_eq(parse_typed<bool>("true"), true);
      check_eq(parse_typed<bool>("false"), false);
      expect_typed_error<bool>("1", 0, "expected boolean");
      expect_typed_error<bool>("null", 0, "expected boolean");
      expect_typed_error<bool>("\"true\"", 0, "expected boolean");

      check_eq(parse_typed<int>("42"), 42);
      check_eq(parse_typed<int>("-42"), -42);
      check_eq(parse_typed<std::int64_t>("9223372036854775807"),
               std::numeric_limits<std::int64_t>::max());
      check_eq(parse_typed<std::int64_t>("-9223372036854775808"),
               std::numeric_limits<std::int64_t>::min());
      check_eq(parse_typed<std::int8_t>("127"),
               std::numeric_limits<std::int8_t>::max());
      check_eq(parse_typed<std::int8_t>("-128"),
               std::numeric_limits<std::int8_t>::min());
      check_eq(parse_typed<std::uint8_t>("255"), std::uint8_t{255});
      check_eq(parse_typed<unsigned int>("4294967295"), 4294967295U);
      expect_typed_error<std::int8_t>("128", 0, "integer out of range");
      expect_typed_error<std::int8_t>("-129", 0, "integer out of range");
      expect_typed_error<std::uint8_t>("-1", 0, "integer out of range");
      expect_typed_error<std::uint8_t>("256", 0, "integer out of range");
      expect_typed_error<int>("1.0", 0, "expected integer");
      expect_typed_error<int>("1e2", 0, "expected integer");
      expect_typed_error<int>("999999999999999999999999", 0,
                              "integer out of range");
      expect_typed_error<int>("true", 0, "expected integer");
      expect_typed_error<int>("\"7\"", 0, "expected integer");

      check_eq(parse_typed<double>("3.5"), 3.5);
      check_eq(parse_typed<double>("-1.25e2"), -125.0);
      check_eq(parse_typed<double>("42"), 42.0);
      check_eq(parse_typed<float>("2.5"), 2.5F);
      expect_typed_error<double>("1e400", 0, "number out of range");
      expect_typed_error<float>("1e40", 0, "number out of range");
      expect_typed_error<double>("true", 0, "expected number");
      expect_typed_error<double>("\"1.5\"", 0, "expected number");

      check_eq(parse_typed<std::string>("\"hi\""), std::string{"hi"});
      check_eq(parse_typed<std::string>("\"a\\nb\""), std::string{"a\nb"});
      expect_typed_error<std::string>("42", 0, "expected string");
      expect_typed_error<std::string>("null", 0, "expected string");

      const std::string input = "\"view\"";
      const std::string_view view = parse_typed<std::string_view>(input);
      check_eq(view, std::string_view{"view"});
      check(view.data() == input.data() + 1, "typed string_view zero-copy");
      expect_typed_error<std::string_view>("[]", 0, "expected string");

      const auto null_optional = parse_typed<std::optional<int>>("null");
      check(!null_optional.has_value(), "optional null becomes nullopt");
      check_eq(parse_typed<std::optional<int>>("5"), 5);
      check_eq(*parse_typed<std::optional<std::string>>("\"x\""),
               std::string{"x"});
      expect_typed_error<std::optional<int>>("\"x\"", 0,
                                             "expected integer");

      const std::vector<int> numbers =
          parse_typed<std::vector<int>>("[1,-2,3]");
      check_eq(numbers.size(), std::size_t{3});
      check_eq(numbers[0], 1);
      check_eq(numbers[1], -2);
      check_eq(numbers[2], 3);
      check(parse_typed<std::vector<int>>("[]").empty(),
            "empty vector parsed");
      const std::vector<std::string> words =
          parse_typed<std::vector<std::string>>("[\"a\",\"b\\nc\"]");
      check_eq(words.size(), std::size_t{2});
      check_eq(words[0], std::string{"a"});
      check_eq(words[1], std::string{"b\nc"});
      const std::vector<std::vector<int>> matrix =
          parse_typed<std::vector<std::vector<int>>>("[[1,2],[],[3]]");
      check_eq(matrix.size(), std::size_t{3});
      check_eq(matrix[0][1], 2);
      check(matrix[1].empty(), "nested empty vector");
      check_eq(matrix[2][0], 3);
      expect_typed_error<std::vector<int>>("{}", 0, "expected array");
      expect_typed_error<std::vector<int>>("[1,true]", 3,
                                           "expected integer");
      expect_typed_error<std::vector<std::string>>("[\"a\",2]", 5,
                                                   "expected string");
    }};

// @test ondemand.typed_structs
[[maybe_unused]] static const registrar test_ondemand_typed_structs{
    "ondemand.typed_structs", [] {
      const std::string person_text = R"json({
        "name": "Ada",
        "age": 36,
        "score": 98.5,
        "active": true,
        "scores": [100, 95, 97],
        "nickname": null,
        "address": {"city": "London", "zip": 12345}
      })json";
      const od_person_t person = parse_typed<od_person_t>(person_text);
      check_eq(person.name, std::string{"Ada"});
      check_eq(person.age, 36);
      check_eq(person.score, 98.5);
      check_eq(person.active, true);
      check_eq(person.scores.size(), std::size_t{3});
      check_eq(person.scores[1], 95);
      check(!person.nickname.has_value(), "null nickname -> nullopt");
      check_eq(person.address.city, std::string{"London"});
      check_eq(person.address.zip, 12345);

      const auto without_nickname = parse_typed<od_person_t>(
          "{\"name\":\"B\",\"age\":1,\"score\":2,\"active\":false,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}");
      check(!without_nickname.nickname.has_value(),
            "missing optional field allowed");

      const auto with_nickname = parse_typed<od_person_t>(
          "{\"name\":\"B\\nC\",\"age\":2,\"score\":3.5,\"active\":true,"
          "\"scores\":[1],\"nickname\":\"Bee\","
          "\"address\":{\"city\":\"Y\",\"zip\":9}}");
      check_eq(with_nickname.name, std::string{"B\nC"});
      check(with_nickname.nickname.has_value(), "nickname parsed");
      check_eq(*with_nickname.nickname, std::string{"Bee"});

      const od_empty_t empty = parse_typed<od_empty_t>("{}");
      (void)empty;

      const od_unsigned_t unsigned_values =
          parse_typed<od_unsigned_t>("{\"count\":42,\"limit\":4000000000}");
      check_eq(unsigned_values.count, 42U);
      check_eq(unsigned_values.limit, 4000000000U);

      const auto missing_address = parse_typed<od_nested_optional_t>("{}");
      check(!missing_address.address.has_value(),
            "missing nested optional allowed");
      const auto present_address = parse_typed<od_nested_optional_t>(
          "{\"address\":{\"city\":\"Z\",\"zip\":7}}");
      check(present_address.address.has_value(), "present nested optional");
      check_eq(present_address.address->city, std::string{"Z"});
      check_eq(present_address.address->zip, 7);

      const std::vector<od_address_t> addresses = parse_typed<
          std::vector<od_address_t>>(
          "[{\"city\":\"A\",\"zip\":1},{\"city\":\"B\",\"zip\":2}]");
      check_eq(addresses.size(), std::size_t{2});
      check_eq(addresses[0].city, std::string{"A"});
      check_eq(addresses[1].zip, 2);

      const document doc = parse_doc(person_text);
      const auto from_root = doc.root().to<od_person_t>();
      check(from_root.has_value(), "value.to<T> works");
      check_eq(from_root->name, std::string{"Ada"});
      const auto from_doc = doc.get<od_person_t>();
      check(from_doc.has_value(), "document.get<T> works");
      check_eq(from_doc->address.zip, 12345);
      const value address_value = doc["address"];
      const auto address_from_value = address_value.get<od_address_t>();
      check(address_from_value.has_value(), "nested value get<T>");
      check_eq(address_from_value->city, std::string{"London"});
    }};

// @test ondemand.typed_struct_errors
[[maybe_unused]] static const registrar test_ondemand_typed_struct_errors{
    "ondemand.typed_struct_errors", [] {
      expect_typed_error<od_person_t>(
          "{\"age\":1,\"score\":2,\"active\":true,\"scores\":[],"
          "\"address\":{\"city\":\"X\",\"zip\":0}}",
          0, "missing field 'name'");
      expect_typed_error<od_person_t>(
          "{\"name\":\"n\",\"score\":2,\"active\":true,\"scores\":[],"
          "\"address\":{\"city\":\"X\",\"zip\":0}}",
          0, "missing field 'age'");
      const std::string missing_zip =
          "{\"name\":\"n\",\"age\":1,\"score\":2,\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\"}}";
      expect_typed_error<od_person_t>(
          missing_zip, missing_zip.find("{\"city\":\"X\"}"),
          "field 'address': missing field 'zip'");

      const std::string wrong_name =
          "{\"name\":42,\"age\":1,\"score\":2,\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(wrong_name,
                                      wrong_name.find("42"),
                                      "field 'name': expected string");
      const std::string wrong_age =
          "{\"name\":\"n\",\"age\":\"old\",\"score\":2,\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(wrong_age, wrong_age.find("\"old\""),
                                      "field 'age': expected integer");
      const std::string fractional_age =
          "{\"name\":\"n\",\"age\":1.5,\"score\":2,\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(fractional_age,
                                      fractional_age.find("1.5"),
                                      "field 'age': expected integer");
      const std::string wrong_score =
          "{\"name\":\"n\",\"age\":1,\"score\":\"high\",\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(wrong_score,
                                      wrong_score.find("\"high\""),
                                      "field 'score': expected number");
      const std::string huge_score =
          "{\"name\":\"n\",\"age\":1,\"score\":1e400,\"active\":true,"
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(huge_score, huge_score.find("1e400"),
                                      "field 'score': number out of range");
      const std::string wrong_active =
          "{\"name\":\"n\",\"age\":1,\"score\":2,\"active\":\"yes\","
          "\"scores\":[],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(wrong_active,
                                      wrong_active.find("\"yes\""),
                                      "field 'active': expected boolean");
      const std::string bad_scores =
          "{\"name\":\"n\",\"age\":1,\"score\":2,\"active\":true,"
          "\"scores\":[1,false],\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(bad_scores,
                                      bad_scores.find("false"),
                                      "field 'scores': expected integer");
      const std::string bad_nickname =
          "{\"name\":\"n\",\"age\":1,\"score\":2,\"active\":true,"
          "\"scores\":[],\"nickname\":5,"
          "\"address\":{\"city\":\"X\",\"zip\":0}}";
      expect_typed_error<od_person_t>(bad_nickname,
                                      bad_nickname.find("5"),
                                      "field 'nickname': expected string");
      const std::string wrong_address =
          "{\"name\":\"n\",\"age\":1,\"score\":2,\"active\":true,"
          "\"scores\":[],\"address\":[]}";
      expect_typed_error<od_person_t>(wrong_address,
                                      wrong_address.rfind("[]"),
                                      "field 'address': expected object");

      expect_typed_error<od_empty_t>("[]", 0, "expected object");
      const std::string zip_fraction =
          "{\"city\":\"X\",\"zip\":1.5}";
      expect_typed_error<od_address_t>(
          zip_fraction, zip_fraction.find("1.5"),
          "field 'zip': expected integer");
      const std::string zip_huge =
          "{\"city\":\"X\",\"zip\":99999999999999999999}";
      expect_typed_error<od_address_t>(
          zip_huge, zip_huge.find("999"),
          "field 'zip': integer out of range");
      const std::string second_address_missing_zip =
          "[{\"city\":\"A\",\"zip\":1},{\"city\":\"B\"}]";
      expect_typed_error<std::vector<od_address_t>>(
          second_address_missing_zip,
          second_address_missing_zip.find("{\"city\":\"B\"}"),
          "missing field 'zip'");
    }};

// @test ondemand.raw_and_offsets
[[maybe_unused]] static const registrar test_ondemand_raw_and_offsets{
    "ondemand.raw_and_offsets", [] {
      const std::string input =
          "{\"n\":12.5,\"s\":\"a\\nb\",\"a\":[1,true],\"o\":{}}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.raw(), std::string_view{input});
      check_eq(root["n"].raw(), std::string_view{"12.5"});
      check_eq(root["s"].raw(), std::string_view{"\"a\\nb\""});
      check_eq(root["s"].raw_string(), std::string_view{"a\\nb"});
      check_eq(root["a"].raw(), std::string_view{"[1,true]"});
      check_eq(root["o"].raw(), std::string_view{"{}"});
      check_eq(root["a"][1].raw(), std::string_view{"true"});
      check_eq(root["n"].offset(), input.find("12.5"));
      check_eq(root["a"][0].offset(), input.find("[1,true]") + 1);
      check_eq(root["s"].offset(), input.find("\"a\\nb\""));

      const document numbers = parse_doc("[1.5,99999999999999999999,\"x\"]");
      const value array = numbers.root();
      check_eq(*array[0].get_double(), 1.5);
      const auto fraction_int = array[0].get_int64();
      check(!fraction_int.has_value(), "fraction rejected as integer");
      check_eq(fraction_int.error().offset, std::size_t{1});
      check_eq(fraction_int.error().message, std::string{"expected integer"});
      const auto overflow_int = array[1].get_int64();
      check(!overflow_int.has_value(), "overflow rejected as integer");
      check_eq(overflow_int.error().offset, std::size_t{5});
      check_eq(overflow_int.error().message,
               std::string{"integer out of range"});
      const auto string_int = array[2].get_int64();
      check(!string_int.has_value(), "string rejected as integer");
      check_eq(string_int.error().offset, std::size_t{26});
      check_eq(string_int.error().message, std::string{"expected integer"});
      const auto string_double = array[2].get_double();
      check(!string_double.has_value(), "string rejected as double");
      check_eq(string_double.error().offset, std::size_t{26});
      check_eq(string_double.error().message, std::string{"expected number"});

      value invalid;
      check(!invalid.valid(), "default value invalid");
      check(invalid.failed(), "default value failed");
      check_eq(invalid.offset(), std::size_t{0});
      check_eq(static_cast<int>(invalid.type()),
               static_cast<int>(kind::null_value));
      check_eq(invalid.size(), std::size_t{0});
      check(invalid.empty(), "invalid empty");
      check_eq(invalid.raw(), std::string_view{});
      check_eq(invalid.as_string(), std::string_view{});
      check(!invalid["x"].valid(), "invalid subscript stays invalid");
      check(!invalid[0].valid(), "invalid index stays invalid");
      check(!invalid.at("/a").valid(), "invalid pointer stays invalid");
      check(invalid.elements().begin() == invalid.elements().end(),
            "invalid elements empty");
    }};

// @test ondemand.block_boundary_payload
[[maybe_unused]] static const registrar test_ondemand_block_boundary_payload{
    "ondemand.block_boundary_payload", [] {
      std::string input = "{\"pad\":\"";
      input.append(70, 'p');
      input += "\",\"esc\":\"";
      input.append(61, 'a');
      input += "\\\\\\\"";
      input += "\",\"num\":12345678901234567890}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root["pad"].as_string().size(), std::size_t{70});
      check(root["pad"].as_string().data() == input.data() + 8,
            "padded string zero-copy");
      check_eq(root["esc"].as_string(), std::string(61, 'a') + "\\\"");
      check_eq(root["num"].as_string(), std::string_view{});
      check(root["num"].is_number(), "cross-block number is number");
      check(root["num"].as_double() > 1e19, "cross-block number value");

      std::string many = "[";
      for (int i = 0; i < 40; ++i) {
        if (i != 0) {
          many += ',';
        }
        many += "{\"id\":";
        many += std::to_string(i);
        many += ",\"name\":\"item-";
        many += std::to_string(i);
        many += "-with-some-length\",\"flag\":";
        many += (i % 2 == 0) ? "true" : "false";
        many += ",\"vals\":[";
        many += std::to_string(i);
        many += ',';
        many += std::to_string(i + 1);
        many += ',';
        many += std::to_string(i + 2);
        many += "]}";
      }
      many += "]";
      check(many.size() > 2048, "large on-demand payload");
      const document many_doc = parse_doc(many);
      const value many_root = many_doc.root();
      check_eq(many_root.size(), std::size_t{40});
      std::size_t count = 0;
      for (value element : many_root.elements()) {
        const int expected_id = static_cast<int>(count);
        check_eq(element["id"].as_int64(),
                 static_cast<std::int64_t>(expected_id));
        const std::string name = "item-" + std::to_string(expected_id) +
                                 "-with-some-length";
        check_eq(element["name"].as_string(), std::string_view{name});
        check(element["name"].as_string().data() >= many.data() &&
                  element["name"].as_string().data() <
                      many.data() + many.size(),
              "large payload zero-copy");
        check_eq(element["flag"].as_bool(), expected_id % 2 == 0);
        check_eq(element["vals"].size(), std::size_t{3});
        check_eq(element["vals"][2].as_int64(),
                 static_cast<std::int64_t>(expected_id + 2));
        ++count;
      }
      check_eq(count, std::size_t{40});
      const std::vector<od_item_t> typed = parse_typed<std::vector<od_item_t>>(
          many);
      check_eq(typed.size(), std::size_t{40});
      check_eq(typed[17].id, 17);
      check_eq(typed[17].name, std::string{"item-17-with-some-length"});
      check_eq(typed[17].flag, false);
      check_eq(typed[17].vals.size(), std::size_t{3});
      check_eq(typed[17].vals[0], 17);
      check_eq(typed[17].vals[2], 19);
    }};

// @test ondemand.string_escapes_and_unicode
[[maybe_unused]] static const registrar test_ondemand_string_escapes_and_unicode{
    "ondemand.string_escapes_and_unicode", [] {
      const std::string input =
          R"json(["\"\\\/\b\f\n\r\t","\u0000","\u0041","\u00E9","\u20AC","\uD83D\uDE00","plain"])json";
      const document doc = parse_doc(input);
      const value array = doc.root();
      check_eq(array.size(), std::size_t{7});
      check_eq(array[0].as_string(), std::string_view{"\"\\/\b\f\n\r\t"});
      check_eq(array[1].as_string().size(), std::size_t{1});
      check_eq(array[1].as_string()[0], '\0');
      check_eq(array[2].as_string(), std::string_view{"A"});
      check_eq(array[3].as_string(), bytes({0xC3, 0xA9}));
      check_eq(array[4].as_string(), bytes({0xE2, 0x82, 0xAC}));
      check_eq(array[5].as_string(), bytes({0xF0, 0x9F, 0x98, 0x80}));
      check_eq(array[6].as_string(), std::string_view{"plain"});
      check(array[6].as_string().data() == input.data() + input.find("plain"),
            "plain string zero-copy even after escaped siblings");
    }};

// @test ondemand.deep_nested_iteration
[[maybe_unused]] static const registrar test_ondemand_deep_nested_iteration{
    "ondemand.deep_nested_iteration", [] {
      const document doc = parse_doc(
          "{\"level1\":{\"level2\":[{\"k\":\"v1\"},{\"k\":\"v2\"},"
          "{\"k\":\"v3\"}]},\"count\":3}");
      const value root = doc.root();
      const value items = root["level1"]["level2"];
      check_eq(items.size(), std::size_t{3});
      std::string joined;
      for (value item : items.elements()) {
        joined += item["k"].as_string();
        joined += ';';
      }
      check_eq(joined, std::string{"v1;v2;v3;"});
      const value third = items[2];
      check_eq(third["k"].as_string(), std::string_view{"v3"});
      check_eq(third.key_at(0), std::string_view{"k"});
    }};


// @test ondemand.api_number_type_and_scalars
[[maybe_unused]] static const registrar test_ondemand_api_number_type_and_scalars{
    "ondemand.api_number_type_and_scalars", [] {
      const std::string input =
          "{\"i\":42,\"neg\":-7,\"f\":3.5,\"e\":1e2,"
          "\"u\":18446744073709551615,\"big\":99999999999999999999,"
          "\"min\":-9223372036854775808,\"max\":9223372036854775807,"
          "\"u63\":9223372036854775808,\"z\":-0,\"t\":true,"
          "\"f2\":false,\"s\":\"hi\",\"a\":[1,2],\"o\":{\"x\":1}}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      auto expect_type = [&](std::string_view key, number_type expected) {
        const value item = root[key];
        check(item.number_type().has_value(), "number_type present");
        check_eq(static_cast<int>(*item.number_type()),
                 static_cast<int>(expected));
      };
      expect_type("i", number_type::signed_integer);
      expect_type("neg", number_type::signed_integer);
      expect_type("f", number_type::floating_point);
      expect_type("e", number_type::floating_point);
      expect_type("u", number_type::unsigned_integer);
      expect_type("big", number_type::floating_point);
      expect_type("min", number_type::signed_integer);
      expect_type("max", number_type::signed_integer);
      expect_type("u63", number_type::unsigned_integer);
      expect_type("z", number_type::signed_integer);
      check(root["i"].is_integer(), "42 is integer");
      check(!root["i"].is_negative(), "42 not negative");
      check(root["neg"].is_integer(), "-7 is integer");
      check(root["neg"].is_negative(), "-7 negative");
      check(!root["f"].is_integer(), "3.5 not integer");
      check(!root["f"].is_negative(), "3.5 not negative");
      check(root["u"].is_integer(), "uint64 max is integer");
      check(!root["big"].is_integer(), "big integer is not 64-bit integer");
      check(root["min"].is_negative(), "int64 min negative");
      check(root["z"].is_negative(), "-0 lexically negative");
      check(!root["t"].number_type().has_value(), "bool has no number_type");
      check(!root["s"].is_integer(), "string not integer");
      check(!root["t"].is_negative(), "bool not negative");
      check_eq(*root["i"].get_int64(), std::int64_t{42});
      check_eq(*root["i"].get_uint64(), std::uint64_t{42});
      check_eq(*root["neg"].get_int64(), std::int64_t{-7});
      check_eq(*root["u"].get_uint64(),
               std::uint64_t{18446744073709551615ULL});
      check_eq(*root["u63"].get_uint64(),
               std::uint64_t{9223372036854775808ULL});
      check_eq(*root["max"].get_uint64(),
               std::uint64_t{9223372036854775807ULL});
      check_eq(*root["min"].get_int64(),
               std::numeric_limits<std::int64_t>::min());
      check_eq(*root["max"].get_int64(),
               std::numeric_limits<std::int64_t>::max());
      check_eq(*root["z"].get_int64(), std::int64_t{0});
      check_eq(*root["f"].get_double(), 3.5);
      check_eq(*root["t"].get_bool(), true);
      check_eq(*root["f2"].get_bool(), false);
      const auto neg_u = root["neg"].get_uint64();
      check(!neg_u.has_value(), "negative uint64 rejected");
      if (!neg_u) {
        check_eq(neg_u.error().code, error_code::type_mismatch);
        check_eq(neg_u.error().message,
                 std::string{"expected unsigned integer"});
      }
      const auto frac_u = root["f"].get_uint64();
      check(!frac_u.has_value(), "fraction uint64 rejected");
      if (!frac_u) {
        check_eq(frac_u.error().code, error_code::type_mismatch);
      }
      const auto big_u = root["big"].get_uint64();
      check(!big_u.has_value(), "overflow uint64 rejected");
      if (!big_u) {
        check_eq(big_u.error().code, error_code::out_of_range);
        check_eq(big_u.error().message, std::string{"integer out of range"});
      }
      const auto overflow_i = root["u"].get_int64();
      check(!overflow_i.has_value(), "uint64 max rejected as int64");
      if (!overflow_i) {
        check_eq(overflow_i.error().code, error_code::out_of_range);
      }
      const auto string_bool = root["s"].get_bool();
      check(!string_bool.has_value(), "string bool rejected");
      if (!string_bool) {
        check_eq(string_bool.error().code, error_code::type_mismatch);
        check_eq(string_bool.error().message,
                 std::string{"expected boolean"});
      }
      const auto array_result = root["a"].get_array();
      check(array_result.has_value(), "get_array succeeds");
      if (array_result) {
        check_eq(array_result->size(), std::size_t{2});
        check_eq(array_result->count_elements(), std::size_t{2});
      }
      const auto object_result = root["o"].get_object();
      check(object_result.has_value(), "get_object succeeds");
      if (object_result) {
        check_eq(object_result->size(), std::size_t{1});
        check_eq(object_result->count_elements(), std::size_t{1});
      }
      check_eq(root["a"].as_array().size(), std::size_t{2});
      check_eq(root["o"].as_object().size(), std::size_t{1});
      check_eq(root["s"].as_array().size(), std::size_t{0});
      check_eq(root["s"].as_object().size(), std::size_t{0});
      const auto bad_array = root["o"].get_array();
      check(!bad_array.has_value(), "object not array");
      if (!bad_array) {
        check_eq(bad_array.error().code, error_code::type_mismatch);
        check_eq(bad_array.error().message, std::string{"expected array"});
      }
      const auto bad_object = root["a"].get_object();
      check(!bad_object.has_value(), "array not object");
      if (!bad_object) {
        check_eq(bad_object.error().code, error_code::type_mismatch);
        check_eq(bad_object.error().message, std::string{"expected object"});
      }
      check_eq(root.count_elements(), std::size_t{15});
      check_eq(doc.count_elements(), std::size_t{15});
      check(!doc.get_bool().has_value(), "object has no bool value");
      const auto root_object = doc.root().get_object();
      check(root_object.has_value(), "document root get_object");
      if (root_object) {
        check_eq(root_object->size(), std::size_t{15});
      }
      value item = root["i"];
      const char* const location = item.current_location();
      check(location != nullptr, "current_location non-null");
      check_eq(static_cast<std::size_t>(location - input.data()),
               item.offset());
      check_eq(item.source(), std::string_view{input});
      item.reset();
      check(item.valid(), "reset is a no-op");
      check_eq(*doc.get<std::int64_t>("i"), std::int64_t{42});
      check_eq(*doc.get<std::int64_t>(std::string_view{"i"}),
               std::int64_t{42});

      const std::string number_input = "18446744073709551615";
      auto number_doc = reflect::json::ondemand::parse(number_input);
      check(number_doc.has_value(), "numeric document parses");
      if (number_doc) {
        check_eq(static_cast<int>(*number_doc->number_type()),
                 static_cast<int>(number_type::unsigned_integer));
        check_eq(*number_doc->get_uint64(),
                 std::uint64_t{18446744073709551615ULL});
        check(number_doc->current_location() == number_input.data(),
              "document current_location");
        check_eq(number_doc->count_elements(), std::size_t{0});
      }
      auto owned = reflect::json::ondemand::parse_owning(input);
      check(owned.has_value(), "owning parse");
      if (owned) {
        check_eq(*owned->get<std::int64_t>("i"), std::int64_t{42});
        check_eq(owned->count_elements(), std::size_t{15});
      }
    }};

// @test ondemand.api.unsigned_negative_zero
[[maybe_unused]] static const registrar test_ondemand_api_unsigned_negative_zero{
    "ondemand.api.unsigned_negative_zero", [] {
      const document doc = parse_doc("-0");
      const value root = doc.root();
      check_eq(*root.get_uint64(), std::uint64_t{0});
      check_eq(*root.get_uint32(), std::uint32_t{0});
      check_eq(*root.get_uint16(), std::uint16_t{0});
      check_eq(*root.get_uint8(), std::uint8_t{0});
      check_eq(*doc.get_uint64(), std::uint64_t{0});
      check_eq(*doc.root().get<std::uint64_t>(), std::uint64_t{0});
      check_eq(*root.get<unsigned int>(), 0U);
      check_eq(*root.get<std::uint8_t>(), std::uint8_t{0});
      check_eq(*root.get_int64(), std::int64_t{0});

      const auto typed64 = reflect::json::ondemand::parse<std::uint64_t>("-0");
      check(typed64.has_value(), "typed -0 uint64 parses");
      if (typed64) {
        check_eq(*typed64, std::uint64_t{0});
      }
      const auto typed8 = reflect::json::ondemand::parse<std::uint8_t>("-0");
      check(typed8.has_value(), "typed -0 uint8 parses");
      if (typed8) {
        check_eq(*typed8, std::uint8_t{0});
      }

      const document object_doc = parse_doc(R"({"z":-0})");
      check_eq(*object_doc.root()["z"].get_uint64(), std::uint64_t{0});
      check_eq(*object_doc.root().get<std::uint64_t>("z"), std::uint64_t{0});

      const auto checked_negative = parse_doc("-1").root().get_uint64();
      check(!checked_negative.has_value(), "checked -1 rejected");
      if (!checked_negative) {
        check_eq(checked_negative.error().code, error_code::type_mismatch);
        check_eq(checked_negative.error().message,
                 std::string{"expected unsigned integer"});
      }
      const auto checked_fraction = parse_doc("-0.0").root().get_uint64();
      check(!checked_fraction.has_value(), "checked -0.0 rejected");
      if (!checked_fraction) {
        check_eq(checked_fraction.error().code, error_code::type_mismatch);
        check_eq(checked_fraction.error().message,
                 std::string{"expected unsigned integer"});
      }
      const auto typed_negative =
          reflect::json::ondemand::parse<std::uint64_t>("-1");
      check(!typed_negative.has_value(), "typed -1 rejected");
      if (!typed_negative) {
        check_eq(typed_negative.error().code, error_code::out_of_range);
        check_eq(typed_negative.error().message,
                 std::string{"integer out of range"});
      }
      const auto typed_fraction =
          reflect::json::ondemand::parse<std::uint64_t>("-0.0");
      check(!typed_fraction.has_value(), "typed -0.0 rejected");
    }};

// @test ondemand.api_raw_json_string
[[maybe_unused]] static const registrar test_ondemand_api_raw_json_string{
    "ondemand.api_raw_json_string", [] {
      const std::string input =
          "{\"plain\":\"abc\",\"esc\":\"a\\nb\\u0041\",\"n\":5}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      const auto plain_result = root["plain"].get_raw_json_string();
      check(plain_result.has_value(), "plain raw string");
      if (plain_result) {
        const raw_json_string& raw = *plain_result;
        check(raw.valid(), "plain raw valid");
        check(!raw.is_escaped(), "plain not escaped");
        check(!raw.empty(), "plain not empty");
        check_eq(raw.size(), std::size_t{3});
        check_eq(raw.raw(), std::string_view{"abc"});
        check_eq(raw.value(), std::string_view{"abc"});
        check_eq(raw.unescape(), std::string_view{"abc"});
        check(raw == std::string_view{"abc"}, "raw equality");
        check(!(raw == std::string_view{"abd"}), "raw inequality");
      }
      const auto esc_result = root["esc"].get_raw_json_string();
      check(esc_result.has_value(), "escaped raw string");
      if (esc_result) {
        const raw_json_string& raw = *esc_result;
        check(raw.valid(), "escaped raw valid");
        check(raw.is_escaped(), "escaped flag");
        check(!raw.empty(), "escaped not empty");
        check_eq(raw.size(), std::size_t{4});
        check_eq(raw.raw(), std::string_view{"a\\nb\\u0041"});
        check_eq(raw.value(), std::string_view{"a\nbA"});
        check_eq(raw.unescape(), std::string_view{"a\nbA"});
        const char* const first = raw.value().data();
        check(raw.value().data() == first, "decoded view cached");
        check_eq(root["esc"].as_string(), std::string_view{"a\nbA"});
        check(raw == std::string_view{"a\nbA"}, "escaped equality");
      }
      const auto number_raw = root["n"].get_raw_json_string();
      check(!number_raw.has_value(), "number raw string rejected");
      if (!number_raw) {
        check_eq(number_raw.error().code, error_code::type_mismatch);
        check_eq(number_raw.error().message, std::string{"expected string"});
      }
      const raw_json_string invalid;
      check(!invalid.valid(), "default raw invalid");
      check(!invalid.is_escaped(), "default raw not escaped");
      check(invalid.empty(), "default raw empty");
      check_eq(invalid.size(), std::size_t{0});
      check_eq(invalid.value(), std::string_view{});
      check_eq(invalid.raw(), std::string_view{});
      const std::string root_string = "\"top-level\"";
      const document string_doc = parse_doc(root_string);
      const auto root_raw = string_doc.root().get_raw_json_string();
      check(root_raw.has_value(), "document get_raw_json_string");
      if (root_raw) {
        check_eq(root_raw->value(), std::string_view{"top-level"});
      }
      const std::string owned_input = "{\"s\":\"x\\ty\"}";
      auto owned = reflect::json::ondemand::parse_owning(owned_input);
      check(owned.has_value(), "owning raw string parse");
      if (owned) {
        const auto owned_raw =
            owned->root().find_field("s")->get_raw_json_string();
        check(owned_raw.has_value(), "owning get_raw_json_string");
        if (owned_raw) {
          check(owned_raw->is_escaped(), "owning escaped");
          check_eq(owned_raw->value(), std::string_view{"x\ty"});
        }
      }
    }};

// @test ondemand.api_document_accessors
[[maybe_unused]] static const registrar test_ondemand_api_document_accessors{
    "ondemand.api_document_accessors", [] {
      const std::string object_input =
          "{\"plain\":\"abc\",\"esc\":\"a\\nb\\u0041\",\"n\":5,"
          "\"arr\":[1,{\"x\":2}],\"obj\":{\"k\":\"v\"},\"empty_arr\":[],"
          "\"id\":1,\"id\":2}";
      const document doc = parse_doc(object_input);
      const value root = doc.root();

      const auto object_result = doc.get_object();
      check(object_result.has_value(), "document get_object root");
      if (object_result) {
        check_eq(object_result->size(), std::size_t{8});
        check_eq(object_result->count_elements(), std::size_t{8});
        check(!object_result->empty(), "root object non-empty");
        const auto value_object = root.get_object();
        check(value_object.has_value(), "value get_object root");
        if (value_object) {
          check_eq(object_result->size(), value_object->size());
        }
        std::size_t matched = 0;
        for (const auto& member : *object_result) {
          if (member.key == "n") {
            check_eq(*member.value.get_int64(), std::int64_t{5});
            ++matched;
          } else if (member.key == "obj") {
            const auto nested = member.value.get_object();
            check(nested.has_value(), "document object member get_object");
            if (nested) {
              check_eq(nested->size(), std::size_t{1});
              for (const auto& nested_member : *nested) {
                check_eq(nested_member.key, std::string_view{"k"});
                check_eq(nested_member.value.as_string(),
                         std::string_view{"v"});
              }
            }
            ++matched;
          }
        }
        check_eq(matched, std::size_t{2});
      }

      const auto doc_bad_array = doc.get_array();
      check(!doc_bad_array.has_value(), "document get_array rejects object");
      if (!doc_bad_array) {
        check_eq(doc_bad_array.error().code, error_code::type_mismatch);
        check_eq(doc_bad_array.error().message,
                 std::string{"expected array"});
        check_eq(doc_bad_array.error().offset, std::size_t{0});
        check_eq(doc_bad_array.error().line, std::uint32_t{1});
        check_eq(doc_bad_array.error().column, std::uint32_t{1});
        check(doc_bad_array.error().path.empty(), "array error has no path");
        const auto value_bad_array = root.get_array();
        check(!value_bad_array.has_value(), "value get_array rejects object");
        if (!value_bad_array) {
          check_eq(doc_bad_array.error().code,
                   value_bad_array.error().code);
          check_eq(doc_bad_array.error().message,
                   value_bad_array.error().message);
          check_eq(doc_bad_array.error().offset,
                   value_bad_array.error().offset);
          check_eq(doc_bad_array.error().line, value_bad_array.error().line);
          check_eq(doc_bad_array.error().column,
                   value_bad_array.error().column);
          check_eq(doc_bad_array.error().path, value_bad_array.error().path);
        }
      }

      const auto doc_bad_raw = doc.get_raw_json_string();
      check(!doc_bad_raw.has_value(), "document raw rejects object");
      if (!doc_bad_raw) {
        check_eq(doc_bad_raw.error().code, error_code::type_mismatch);
        check_eq(doc_bad_raw.error().message, std::string{"expected string"});
        const auto root_bad_raw = root.get_raw_json_string();
        check(!root_bad_raw.has_value(), "value raw rejects object");
        if (!root_bad_raw) {
          check_eq(doc_bad_raw.error().code, root_bad_raw.error().code);
          check_eq(doc_bad_raw.error().message, root_bad_raw.error().message);
          check_eq(doc_bad_raw.error().offset, root_bad_raw.error().offset);
        }
      }

      const std::string_view id_key = "id";
      const auto doc_find = doc.find_field("id");
      check(doc_find.has_value(), "document find_field literal");
      if (doc_find) {
        check_eq(*doc_find->get_int64(), std::int64_t{2});
      }
      const auto doc_find_view = doc.find_field(id_key);
      check(doc_find_view.has_value(), "document find_field view");
      if (doc_find_view) {
        check_eq(*doc_find_view->get_int64(), std::int64_t{2});
      }
      const auto doc_find_unordered = doc.find_field_unordered("id");
      check(doc_find_unordered.has_value(),
            "document find_field_unordered literal");
      if (doc_find_unordered) {
        check_eq(*doc_find_unordered->get_int64(), std::int64_t{2});
      }
      const auto doc_find_unordered_view = doc.find_field_unordered(id_key);
      check(doc_find_unordered_view.has_value(),
            "document find_field_unordered view");
      if (doc_find_unordered_view) {
        check_eq(*doc_find_unordered_view->get_int64(), std::int64_t{2});
      }
      check(!doc.find_field("missing").has_value(),
            "document find_field missing");
      check(!doc.find_field_unordered("missing").has_value(),
            "document find_field_unordered missing");
      check_eq(*doc.find_field("n")->get_int64(), std::int64_t{5});
      check_eq(*doc.find_field_unordered(std::string_view{"n"})->get_int64(),
               std::int64_t{5});

      const std::string array_input = "[10,{\"x\":7},\"tail\"]";
      const document array_doc = parse_doc(array_input);
      const value array_root = array_doc.root();
      const auto array_result = array_doc.get_array();
      check(array_result.has_value(), "document get_array root");
      if (array_result) {
        check_eq(array_result->size(), std::size_t{3});
        check_eq(array_result->count_elements(), std::size_t{3});
        check(!array_result->empty(), "root array non-empty");
        const auto value_array = array_root.get_array();
        check(value_array.has_value(), "value get_array root");
        if (value_array) {
          check_eq(array_result->size(), value_array->size());
        }
        std::size_t index = 0;
        for (const value element : *array_result) {
          if (index == 0) {
            check_eq(*element.get_int64(), std::int64_t{10});
          } else if (index == 1) {
            const auto element_object = element.get_object();
            check(element_object.has_value(), "array element get_object");
            if (element_object) {
              check_eq(element_object->size(), std::size_t{1});
              for (const auto& member : *element_object) {
                check_eq(member.key, std::string_view{"x"});
                check_eq(*member.value.get_int64(), std::int64_t{7});
              }
            }
          } else if (index == 2) {
            check_eq(*element.get_string(), std::string_view{"tail"});
          }
          ++index;
        }
        check_eq(index, std::size_t{3});
      }
      const auto array_bad_object = array_doc.get_object();
      check(!array_bad_object.has_value(),
            "document get_object rejects array");
      if (!array_bad_object) {
        check_eq(array_bad_object.error().code, error_code::type_mismatch);
        check_eq(array_bad_object.error().message,
                 std::string{"expected object"});
        const auto value_bad_object = array_root.get_object();
        check(!value_bad_object.has_value(), "value get_object rejects array");
        if (!value_bad_object) {
          check_eq(array_bad_object.error().code,
                   value_bad_object.error().code);
          check_eq(array_bad_object.error().message,
                   value_bad_object.error().message);
          check_eq(array_bad_object.error().offset,
                   value_bad_object.error().offset);
        }
      }
      const auto array_bad_raw = array_doc.get_raw_json_string();
      check(!array_bad_raw.has_value(), "document raw rejects array");
      if (!array_bad_raw) {
        check_eq(array_bad_raw.error().code, error_code::type_mismatch);
        check_eq(array_bad_raw.error().message,
                 std::string{"expected string"});
      }
      check(!array_doc.find_field("x").has_value(),
            "array document find_field missing");
      check(!array_doc.find_field_unordered("x").has_value(),
            "array document find_field_unordered missing");
      check_eq(array_doc.count_elements(), std::size_t{3});
      check_eq(array_doc.current_depth(), std::size_t{0});
      check(array_doc.current_location() == array_input.data(),
            "array document current_location");
      check(array_doc.type() == kind::array, "array document type");

      const std::string escaped_input = "\"a\\nb\\u0041\"";
      const document escaped_doc = parse_doc(escaped_input);
      const auto raw_result = escaped_doc.get_raw_json_string();
      check(raw_result.has_value(), "document get_raw_json_string root");
      if (raw_result) {
        const raw_json_string& raw = *raw_result;
        check(raw.valid(), "root raw valid");
        check(raw.is_escaped(), "root raw escaped");
        check(!raw.empty(), "root raw not empty");
        check_eq(raw.size(), std::size_t{4});
        check_eq(raw.raw(), std::string_view{"a\\nb\\u0041"});
        check_eq(raw.value(), std::string_view{"a\nbA"});
        check_eq(raw.unescape(), std::string_view{"a\nbA"});
        check(raw == std::string_view{"a\nbA"}, "root raw equality");
        check(raw.raw().data() == escaped_input.data() + 1,
              "raw view borrows input");
        check_eq(*escaped_doc.get_string(), std::string_view{"a\nbA"});
        const char* const decoded = raw.value().data();
        const auto again = escaped_doc.get_raw_json_string();
        check(again.has_value(), "document raw second handle");
        if (again) {
          check(again->value().data() == decoded, "decoded view cached");
          check(again->raw().data() == raw.raw().data(),
                "raw view stable across handles");
        }
        check(raw.value().data() == decoded, "decoded view remains valid");
      }
      const auto escaped_bad_array = escaped_doc.get_array();
      check(!escaped_bad_array.has_value(), "document get_array rejects string");
      if (!escaped_bad_array) {
        check_eq(escaped_bad_array.error().code, error_code::type_mismatch);
        check_eq(escaped_bad_array.error().message,
                 std::string{"expected array"});
      }
      const auto escaped_bad_object = escaped_doc.get_object();
      check(!escaped_bad_object.has_value(),
            "document get_object rejects string");
      if (!escaped_bad_object) {
        check_eq(escaped_bad_object.error().code, error_code::type_mismatch);
        check_eq(escaped_bad_object.error().message,
                 std::string{"expected object"});
      }
      check(!escaped_doc.find_field("a").has_value(),
            "string document find_field missing");
      check_eq(escaped_doc.count_elements(), std::size_t{0});
      check(escaped_doc.is_scalar(), "string document is_scalar");
      check(escaped_doc.type() == kind::string, "string document type");

      const std::string empty_input = "\"\"";
      const document empty_doc = parse_doc(empty_input);
      const auto empty_raw = empty_doc.get_raw_json_string();
      check(empty_raw.has_value(), "document raw empty root string");
      if (empty_raw) {
        check(empty_raw->valid(), "empty raw valid");
        check(!empty_raw->is_escaped(), "empty raw not escaped");
        check(empty_raw->empty(), "empty raw handle");
        check_eq(empty_raw->size(), std::size_t{0});
        check_eq(empty_raw->raw(), std::string_view{});
        check_eq(empty_raw->value(), std::string_view{});
      }

      const std::string scalar_input = " 42 ";
      const document scalar_doc = parse_doc(scalar_input);
      check(scalar_doc.current_location() == scalar_input.data() + 1,
            "scalar document current_location skips whitespace");
      check_eq(*scalar_doc.get_int64(), std::int64_t{42});
      check_eq(*scalar_doc.root().get_int64(), std::int64_t{42});
      const auto scalar_bad_array = scalar_doc.get_array();
      check(!scalar_bad_array.has_value(), "scalar document get_array");
      if (!scalar_bad_array) {
        check_eq(scalar_bad_array.error().code, error_code::type_mismatch);
        check_eq(scalar_bad_array.error().message,
                 std::string{"expected array"});
        check_eq(scalar_bad_array.error().offset, std::size_t{1});
        check_eq(scalar_bad_array.error().line, std::uint32_t{1});
        check_eq(scalar_bad_array.error().column, std::uint32_t{2});
        const auto root_bad_array = scalar_doc.root().get_array();
        check(!root_bad_array.has_value(), "scalar value get_array");
        if (!root_bad_array) {
          check_eq(scalar_bad_array.error().offset,
                   root_bad_array.error().offset);
          check_eq(scalar_bad_array.error().message,
                   root_bad_array.error().message);
        }
      }
      const auto scalar_bad_object = scalar_doc.get_object();
      check(!scalar_bad_object.has_value(), "scalar document get_object");
      if (!scalar_bad_object) {
        check_eq(scalar_bad_object.error().code, error_code::type_mismatch);
        check_eq(scalar_bad_object.error().message,
                 std::string{"expected object"});
        check_eq(scalar_bad_object.error().offset, std::size_t{1});
      }
      const auto scalar_bad_raw = scalar_doc.get_raw_json_string();
      check(!scalar_bad_raw.has_value(), "scalar document raw");
      if (!scalar_bad_raw) {
        check_eq(scalar_bad_raw.error().code, error_code::type_mismatch);
        check_eq(scalar_bad_raw.error().message,
                 std::string{"expected string"});
        check_eq(scalar_bad_raw.error().offset, std::size_t{1});
      }
      check(!scalar_doc.find_field("x").has_value(),
            "scalar document find_field missing");
      check_eq(scalar_doc.count_elements(), std::size_t{0});

      auto owned = reflect::json::ondemand::parse_owning(object_input);
      check(owned.has_value(), "owning parse for accessor parity");
      if (owned) {
        const auto owned_object = owned->get_object();
        check(owned_object.has_value(), "owning get_object root");
        if (owned_object) {
          check_eq(owned_object->size(), std::size_t{8});
        }
        const auto owned_bad_array = owned->get_array();
        check(!owned_bad_array.has_value(), "owning get_array rejects object");
        if (!owned_bad_array && !doc_bad_array) {
          check_eq(owned_bad_array.error().code, doc_bad_array.error().code);
          check_eq(owned_bad_array.error().message,
                   doc_bad_array.error().message);
          check_eq(owned_bad_array.error().offset,
                   doc_bad_array.error().offset);
        }
        const auto owned_bad_raw = owned->get_raw_json_string();
        check(!owned_bad_raw.has_value(), "owning raw rejects object");
        if (!owned_bad_raw && !doc_bad_raw) {
          check_eq(owned_bad_raw.error().code, doc_bad_raw.error().code);
          check_eq(owned_bad_raw.error().message, doc_bad_raw.error().message);
          check_eq(owned_bad_raw.error().offset, doc_bad_raw.error().offset);
        }
        const auto owned_find = owned->find_field("id");
        check(owned_find.has_value(), "owning find_field");
        if (owned_find && doc_find) {
          check_eq(*owned_find->get_int64(), *doc_find->get_int64());
        }
        check(!owned->find_field("missing").has_value(),
              "owning find_field missing");
      }

      auto owned_string = reflect::json::ondemand::parse_owning(escaped_input);
      check(owned_string.has_value(), "owning string parse");
      if (owned_string) {
        const auto owned_raw = owned_string->get_raw_json_string();
        check(owned_raw.has_value(), "owning root raw string");
        if (owned_raw && raw_result) {
          check_eq(owned_raw->raw(), raw_result->raw());
          check_eq(owned_raw->value(), raw_result->value());
          check_eq(owned_raw->size(), raw_result->size());
          check(owned_raw->is_escaped() == raw_result->is_escaped(),
                "owning and document escape parity");
          check(owned_raw->raw().data() == owned_string->input().data() + 1,
                "owning raw borrows owned input");
        }
      }

      const document invalid_doc;
      check(!invalid_doc.valid(), "default document invalid");
      const auto invalid_array = invalid_doc.get_array();
      check(!invalid_array.has_value(), "invalid document get_array");
      if (!invalid_array) {
        check_eq(invalid_array.error().code, error_code::type_mismatch);
        check_eq(invalid_array.error().message,
                 std::string{"expected array"});
        const auto invalid_value = value{}.get_array();
        if (!invalid_value) {
          check_eq(invalid_array.error().message,
                   invalid_value.error().message);
          check_eq(invalid_array.error().offset, invalid_value.error().offset);
        }
      }
      const auto invalid_object = invalid_doc.get_object();
      check(!invalid_object.has_value(), "invalid document get_object");
      if (!invalid_object) {
        check_eq(invalid_object.error().message,
                 std::string{"expected object"});
      }
      const auto invalid_raw = invalid_doc.get_raw_json_string();
      check(!invalid_raw.has_value(), "invalid document raw");
      if (!invalid_raw) {
        check_eq(invalid_raw.error().message, std::string{"expected string"});
      }
      check(!invalid_doc.find_field("x").has_value(),
            "invalid document find_field missing");
    }};

// @test ondemand.api_literal_keys_and_duplicates
[[maybe_unused]] static const registrar test_ondemand_api_literal_keys_and_duplicates{
    "ondemand.api_literal_keys_and_duplicates", [] {
      const std::string duplicate =
          "{\"id\":1,\"name\":\"a\",\"id\":2,\"id\":3}";
      const document last_doc = parse_doc(duplicate);
      const value last = last_doc.root();
      const std::string_view id_key = "id";
      check_eq(*last["id"].get_int64(), std::int64_t{3});
      check_eq(*last[id_key].get_int64(), std::int64_t{3});
      check(last.find_field("id").has_value(), "find_field present");
      check_eq(*last.find_field("id")->get_int64(), std::int64_t{3});
      check_eq(*last.find_field_unordered("id")->get_int64(),
               std::int64_t{3});
      check(last.find_field(std::string_view{"id"}).has_value(),
            "runtime find_field");
      check(!last.find_field("missing").has_value(), "find_field missing");
      check(last.contains("id"), "contains literal");
      check(last.find_field_unordered("id").has_value(),
            "unordered alias literal");
      check_eq(*last.at_pointer("/id").get_int64(), std::int64_t{3});
      check_eq(*last_doc.at_pointer("/id").get_int64(), std::int64_t{3});
      check_eq(*last_doc.get<std::int64_t>("id"), std::int64_t{3});

      reflect::engine::format::parse_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      auto first_doc = reflect::json::ondemand::parse(duplicate, first);
      check(first_doc.has_value(), "first_wins parse");
      if (first_doc) {
        check_eq(*first_doc->root()["id"].get_int64(), std::int64_t{1});
        check_eq(*first_doc->root()[id_key].get_int64(), std::int64_t{1});
        check_eq(*first_doc->root().find_field("id")->get_int64(),
                 std::int64_t{1});
      }
      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto reject_doc = reflect::json::ondemand::parse(duplicate, reject);
      check(!reject_doc.has_value(), "reject duplicate fails");
      if (!reject_doc) {
        check_eq(reject_doc.error().code, error_code::duplicate_key);
      }

      const std::string escaped_key = "{\"a\\u0061\":5,\"b\":6}";
      const document escaped_doc = parse_doc(escaped_key);
      const value escaped_root = escaped_doc.root();
      check_eq(*escaped_root["aa"].get_int64(), std::int64_t{5});
      check_eq(*escaped_root["b"].get_int64(), std::int64_t{6});
      const std::string_view aa_key = "aa";
      check_eq(*escaped_root[aa_key].get_int64(), std::int64_t{5});
      check_eq(*escaped_root.find_field("aa")->get_int64(),
               std::int64_t{5});
    }};

// @test ondemand.typed_metadata_dispatch_and_fallback
[[maybe_unused]] static const registrar test_ondemand_typed_metadata_dispatch{
    "ondemand.typed_metadata_dispatch_and_fallback", [] {
      const std::string ordered =
          "{\"other\":4,\"ab\":2,\"ac\":\"s\",\"aa\":1}";
      const od_dispatch_t direct = parse_typed<od_dispatch_t>(ordered);
      check_eq(direct.aa, 1);
      check_eq(direct.ab, 2);
      check_eq(direct.ac, std::string{"s"});
      check_eq(direct.other, 4);
      const document doc = parse_doc(ordered);
      const auto from_document = doc.root().get<od_dispatch_t>();
      check(from_document.has_value(), "metadata dispatch from document");
      if (from_document) {
        check_eq(from_document->aa, 1);
        check_eq(from_document->ab, 2);
        check_eq(from_document->ac, std::string{"s"});
        check_eq(from_document->other, 4);
      }
      const std::string with_unknown =
          "{\"unknown\":[1,2],\"ac\":\"t\",\"aa\":7,\"ab\":8,\"other\":9}";
      const od_dispatch_t fallback = parse_typed<od_dispatch_t>(with_unknown);
      check_eq(fallback.aa, 7);
      check_eq(fallback.ab, 8);
      check_eq(fallback.ac, std::string{"t"});
      check_eq(fallback.other, 9);
      const document unknown_doc = parse_doc(with_unknown);
      const auto unknown_get = unknown_doc.root().get<od_dispatch_t>();
      check(unknown_get.has_value(), "unknown fields skipped in tape path");
      if (unknown_get) {
        check_eq(unknown_get->aa, 7);
        check_eq(unknown_get->ac, std::string{"t"});
      }
      const od_empty_name_t empty_name =
          parse_typed<od_empty_name_t>("{\"\":11}");
      check_eq(empty_name.value, 11);
      const document empty_doc = parse_doc("{\"\":12}");
      const auto empty_get = empty_doc.root().get<od_empty_name_t>();
      check(empty_get.has_value(), "empty key tape path");
      if (empty_get) {
        check_eq(empty_get->value, 12);
      }
      const std::string limits_input =
          "{\"lo\":-9223372036854775808,\"hi\":9223372036854775807,"
          "\"value\":-0.25,\"text\":\"a\\u0041b\",\"flag\":true}";
      const od_limits_t limits = parse_typed<od_limits_t>(limits_input);
      check_eq(limits.lo, std::numeric_limits<std::int64_t>::min());
      check_eq(limits.hi, std::numeric_limits<std::int64_t>::max());
      check_eq(limits.value, -0.25);
      check_eq(limits.text, std::string{"aAb"});
      check_eq(limits.flag, true);
      const document limits_doc = parse_doc(limits_input);
      const auto legacy_limits = limits_doc.root().get<od_limits_t>();
      check(legacy_limits.has_value(), "fallback limits parse");
      if (legacy_limits) {
        check_eq(legacy_limits->lo, limits.lo);
        check_eq(legacy_limits->hi, limits.hi);
        check_eq(legacy_limits->value, limits.value);
        check_eq(legacy_limits->text, limits.text);
        check_eq(legacy_limits->flag, limits.flag);
      }
      const od_limits_t duplicates = parse_typed<od_limits_t>(
          "{\"lo\":1,\"hi\":2,\"value\":3,\"text\":\"a\",\"flag\":false,"
          "\"lo\":4}");
      check_eq(duplicates.lo, std::int64_t{4});
      const std::string plain_input =
          "{\"lo\":-1,\"hi\":1,\"value\":12.5,\"text\":\"plain\",\"flag\":false}";
      const od_limits_t plain = parse_typed<od_limits_t>(plain_input);
      const document plain_doc = parse_doc(plain_input);
      const auto plain_legacy = plain_doc.root().get<od_limits_t>();
      check(plain_legacy.has_value(), "plain legacy parse");
      if (plain_legacy) {
        check_eq(plain.value, plain_legacy->value);
        check_eq(plain.text, plain_legacy->text);
      }
    }};


enum class od_priority : std::uint8_t { low = 1, normal = 5, high = 9 };
enum class od_tier { silver, gold };

auto reflect_enum(const od_tier&) {
  return std::tuple{
      reflect::json::ondemand::enum_entry<od_tier>{od_tier::silver,
                                                   "silver"},
      reflect::json::ondemand::enum_entry<od_tier>{od_tier::gold, "gold"},
  };
}

struct od_spread_t {
  std::array<int, 2> point;
  std::pair<std::string, int> pair_value;
  std::tuple<int, bool> tuple_value;
  std::map<std::string, std::array<int, 2>> grid;
  std::unordered_map<std::string, std::string> labels;
  od_priority priority = od_priority::low;
  od_tier tier = od_tier::silver;
  std::optional<std::array<int, 1>> maybe;
};

auto reflect_fields(const od_spread_t&) {
  return std::tuple{
      field{"point", &od_spread_t::point},
      field{"pair_value", &od_spread_t::pair_value},
      field{"tuple_value", &od_spread_t::tuple_value},
      field{"grid", &od_spread_t::grid},
      field{"labels", &od_spread_t::labels},
      field{"priority", &od_spread_t::priority},
      field{"tier", &od_spread_t::tier},
      field{"maybe", &od_spread_t::maybe},
  };
}

// @test ondemand.breadth.containers_and_enums
[[maybe_unused]] static const registrar test_ondemand_breadth_containers{
    "ondemand.breadth.containers_and_enums", [] {
      const std::string object_input =
          R"({"point":[1,2],"pair_value":["k",3],"tuple_value":[4,true],)"
          R"("grid":{"a":[5,6]},"labels":{"x":"y","a":"b"},)"
          R"("priority":9,"tier":"gold","maybe":[7]})";
      const od_spread_t direct = parse_typed<od_spread_t>(object_input);
      check_eq(direct.point[1], 2);
      check_eq(direct.pair_value.first, std::string{"k"});
      check_eq(std::get<0>(direct.tuple_value), 4);
      check_eq(direct.grid.at("a")[0], 5);
      check_eq(direct.labels.at("x"), std::string{"y"});
      check(direct.priority == od_priority::high, "numeric enum tape");
      check(direct.tier == od_tier::gold, "named enum tape");
      check(direct.maybe.has_value() && (*direct.maybe)[0] == 7,
            "optional array present");

      const document doc = parse_doc(object_input);
      const auto extracted = doc.root().get<od_spread_t>();
      check(extracted.has_value(), "document root get breadth");
      if (extracted) {
        check_eq(extracted->point[0], 1);
        check_eq(extracted->grid.at("a")[1], 6);
        check_eq(extracted->labels.at("a"), std::string{"b"});
        check(extracted->priority == od_priority::high, "enum doc");
        check(extracted->tier == od_tier::gold, "named enum doc");
      }

      const auto tuple_value =
          parse_typed<std::tuple<int, bool, std::string>>("[1,false,\"x\"]");
      check_eq(std::get<2>(tuple_value), std::string{"x"});
      const auto pair_value =
          parse_typed<std::pair<int, std::string>>("[2,\"y\"]");
      check_eq(pair_value.second, std::string{"y"});
      const auto array_value = parse_typed<std::array<int, 3>>("[4,5,6]");
      check_eq(array_value[2], 6);
      const auto map_value =
          parse_typed<std::map<std::string, int>>(R"({"a":1,"b":2})");
      check_eq(map_value.at("b"), 2);
      const auto unordered_value =
          parse_typed<std::unordered_map<std::string, int>>(
              R"({"a":1,"b":2})");
      check_eq(unordered_value.at("a"), 1);

      const std::string array_bad = "[4,5]";
      auto array_error = reflect::json::ondemand::parse<std::array<int, 3>>(
          array_bad);
      check(!array_error.has_value(), "ondemand array size mismatch");
      if (!array_error) {
        check_eq(array_error.error().code, error_code::type_mismatch);
        check_eq(array_error.error().message,
                 std::string{"array size mismatch: expected 3"});
        check_eq(array_error.error().offset, std::size_t{0});
        check_eq(array_error.error().path, std::string{});
      }
      const std::string pair_bad = "[1]";
      auto pair_error =
          reflect::json::ondemand::parse<std::pair<int, int>>(pair_bad);
      check(!pair_error.has_value(), "ondemand pair size mismatch");
      if (!pair_error) {
        check_eq(pair_error.error().message,
                 std::string{"array size mismatch: expected 2"});
      }
      const std::string tuple_bad = "[1,\"no\"]";
      auto tuple_error =
          reflect::json::ondemand::parse<std::tuple<int, bool>>(tuple_bad);
      check(!tuple_error.has_value(), "ondemand tuple element error");
      if (!tuple_error) {
        check_eq(tuple_error.error().code, error_code::type_mismatch);
        check_eq(tuple_error.error().message,
                 std::string{"expected boolean"});
        check_eq(tuple_error.error().path, std::string{"/1"});
        check_eq(tuple_error.error().offset, tuple_bad.find("\"no\""));
      }

      const std::string map_bad = R"({"a":"x"})";
      auto map_error = reflect::json::ondemand::parse<
          std::map<std::string, int>>(map_bad);
      check(!map_error.has_value(), "ondemand map value error");
      if (!map_error) {
        check_eq(map_error.error().code, error_code::type_mismatch);
        check_eq(map_error.error().message,
                 std::string{"field 'a': expected integer"});
        check_eq(map_error.error().path, std::string{"/a"});
        check_eq(map_error.error().offset, map_bad.find("\"x\""));
      }
      const std::string enum_bad = "\"oops\"";
      auto enum_error =
          reflect::json::ondemand::parse<od_tier>(enum_bad);
      check(!enum_error.has_value(), "ondemand named enum unknown");
      if (!enum_error) {
        check_eq(enum_error.error().code, error_code::type_mismatch);
        check_eq(enum_error.error().message,
                 std::string{"unknown enum value 'oops'"});
        check_eq(enum_error.error().offset, std::size_t{0});
      }
      auto enum_type_error =
          reflect::json::ondemand::parse<od_tier>("5");
      check(!enum_type_error.has_value(), "ondemand named enum type error");
      if (!enum_type_error) {
        check_eq(enum_type_error.error().message,
                 std::string{"expected enum name"});
      }
      auto numeric_enum_error =
          reflect::json::ondemand::parse<od_priority>("\"high\"");
      check(!numeric_enum_error.has_value(),
            "ondemand numeric enum rejects string");
      if (!numeric_enum_error) {
        check_eq(numeric_enum_error.error().message,
                 std::string{"expected integer"});
      }
      auto numeric_enum_range =
          reflect::json::ondemand::parse<od_priority>("300");
      check(!numeric_enum_range.has_value(),
            "ondemand numeric enum range error");
      if (!numeric_enum_range) {
        check_eq(numeric_enum_range.error().code, error_code::out_of_range);
        check_eq(numeric_enum_range.error().message,
                 std::string{"integer out of range"});
      }

      const std::string nested_bad =
          R"({"point":[1,2],"pair_value":["k",3],)"
          R"("tuple_value":[4,true],"grid":{"a":[5,6]},)"
          R"("labels":{},"priority":1,"tier":"oops"})";
      auto nested_error =
          reflect::json::ondemand::parse<od_spread_t>(nested_bad);
      check(!nested_error.has_value(), "ondemand nested enum error");
      if (!nested_error) {
        check_eq(nested_error.error().path, std::string{"/tier"});
        check_eq(nested_error.error().message,
                 std::string{"field 'tier': unknown enum value 'oops'"});
        check_eq(nested_error.error().offset, nested_bad.find("\"oops\""));
      }

      const std::string duplicate = R"({"k":1,"k":2})";
      const auto last = parse_typed<std::map<std::string, int>>(duplicate);
      check_eq(last.at("k"), 2);
      reflect::engine::format::parse_options first;
      first.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first_map = reflect::json::ondemand::parse<
          std::map<std::string, int>>(duplicate, first);
      check(first_map.has_value(), "ondemand map first_wins");
      if (first_map) {
        check_eq(first_map->at("k"), 1);
      }
      const std::string duplicate_doc_input = duplicate;
      auto first_doc =
          reflect::json::ondemand::parse(duplicate_doc_input, first);
      check(first_doc.has_value(), "document first_wins parse");
      if (first_doc) {
        auto first_again =
            first_doc->root().get<std::map<std::string, int>>();
        check(first_again.has_value(), "document first_wins map get");
        if (first_again) {
          check_eq(first_again->at("k"), 1);
        }
      }
      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto rejected = reflect::json::ondemand::parse<
          std::map<std::string, int>>(duplicate, reject);
      check(!rejected.has_value(), "ondemand map reject duplicate");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::duplicate_key);
      }

      const std::string view_input = R"({"a\u0062":7,"c":8})";
      const document view_doc = parse_doc(view_input);
      const auto views =
          view_doc.root().get<std::map<std::string_view, int>>();
      check(views.has_value(), "map string_view keys from document");
      if (views) {
        check_eq(views->at("ab"), 7);
        check_eq(views->at("c"), 8);
      }
    }};


std::string od_dynamic_name = "alpha";

struct od_dynamic_t {
  std::string key_storage;
  int value = 0;

  od_dynamic_t() : key_storage(od_dynamic_name) {}
};

auto reflect_fields(const od_dynamic_t& input) {
  return std::tuple{
      field{std::string_view{input.key_storage}, &od_dynamic_t::value},
  };
}

struct od_unsigned_fields_t {
  std::uint64_t wide = 0;
  std::uint32_t narrow = 0;
};

auto reflect_fields(const od_unsigned_fields_t&) {
  return std::tuple{
      field{"wide", &od_unsigned_fields_t::wide},
      field{"narrow", &od_unsigned_fields_t::narrow},
  };
}

struct od_text_record_t {
  std::string text;
  int code = 0;
};

auto reflect_fields(const od_text_record_t&) {
  return std::tuple{
      field{"text", &od_text_record_t::text},
      field{"code", &od_text_record_t::code},
  };
}

// @test ondemand.audit.uint64_typed_and_metadata
[[maybe_unused]] static const registrar test_ondemand_audit_uint64_metadata{
    "ondemand.audit.uint64_typed_and_metadata", [] {
      constexpr std::uint64_t max64 =
          std::numeric_limits<std::uint64_t>::max();
      const std::uint64_t direct_max =
          parse_typed<std::uint64_t>("18446744073709551615");
      check_eq(direct_max, max64);
      const std::uint64_t direct_mid =
          parse_typed<std::uint64_t>("9223372036854775808");
      check_eq(direct_mid, std::uint64_t{9223372036854775808ULL});

      const document max_doc = parse_doc("18446744073709551615");
      const auto tape_max = max_doc.root().get<std::uint64_t>();
      check(tape_max.has_value(), "tape uint64 max");
      if (tape_max) {
        check_eq(*tape_max, max64);
      }
      const auto template_get = max_doc.root().template get<std::uint64_t>();
      check(template_get.has_value(), "value.get<uint64_t> max");
      if (template_get) {
        check_eq(*template_get, max64);
      }
      const document mid_doc = parse_doc("9223372036854775808");
      const auto tape_mid = mid_doc.root().template get<std::uint64_t>();
      check(tape_mid.has_value(), "value.get<uint64_t> int64 max plus one");
      if (tape_mid) {
        check_eq(*tape_mid, std::uint64_t{9223372036854775808ULL});
      }

      auto overflow =
          reflect::json::ondemand::parse<std::uint64_t>(
              "18446744073709551616");
      check(!overflow.has_value(), "uint64 overflow rejected");
      if (!overflow) {
        check_eq(overflow.error().code, error_code::out_of_range);
        check_eq(overflow.error().message,
                 std::string{"integer out of range"});
      }
      auto negative = reflect::json::ondemand::parse<std::uint64_t>("-1");
      check(!negative.has_value(), "uint64 negative rejected");
      if (!negative) {
        check_eq(negative.error().code, error_code::out_of_range);
      }
      auto fractional =
          reflect::json::ondemand::parse<std::uint64_t>("1.5");
      check(!fractional.has_value(), "uint64 fraction rejected");
      if (!fractional) {
        check_eq(fractional.error().code, error_code::type_mismatch);
        check_eq(fractional.error().message,
                 std::string{"expected integer"});
      }
      auto exponent = reflect::json::ondemand::parse<std::uint64_t>("1e3");
      check(!exponent.has_value(), "uint64 exponent rejected");
      if (!exponent) {
        check_eq(exponent.error().code, error_code::type_mismatch);
      }

      const std::string fields_input =
          R"({"wide":18446744073709551615,"narrow":4294967295})";
      const od_unsigned_fields_t direct_fields =
          parse_typed<od_unsigned_fields_t>(fields_input);
      check_eq(direct_fields.wide, max64);
      check_eq(direct_fields.narrow, std::uint32_t{4294967295U});
      const document fields_doc = parse_doc(fields_input);
      const auto tape_fields =
          fields_doc.root().get<od_unsigned_fields_t>();
      check(tape_fields.has_value(), "tape struct uint64 fields");
      if (tape_fields) {
        check_eq(tape_fields->wide, max64);
        check_eq(tape_fields->narrow, std::uint32_t{4294967295U});
      }
      auto narrow_over = reflect::json::ondemand::parse<od_unsigned_fields_t>(
          R"({"wide":1,"narrow":4294967296})");
      check(!narrow_over.has_value(), "struct uint32 overflow rejected");
      if (!narrow_over) {
        check_eq(narrow_over.error().code, error_code::out_of_range);
        check_eq(narrow_over.error().message,
                 std::string{"field 'narrow': integer out of range"});
        check_eq(narrow_over.error().path, std::string{"/narrow"});
      }
      auto wide_negative =
          reflect::json::ondemand::parse<od_unsigned_fields_t>(
              R"({"wide":-1,"narrow":2})");
      check(!wide_negative.has_value(), "struct uint64 negative rejected");
      if (!wide_negative) {
        check_eq(wide_negative.error().code, error_code::out_of_range);
        check_eq(wide_negative.error().path, std::string{"/wide"});
      }

      od_dynamic_name = "alpha";
      const od_dynamic_t alpha = parse_typed<od_dynamic_t>(
          R"({"alpha":3})");
      check_eq(alpha.value, 3);
      const auto alpha_missing =
          reflect::json::ondemand::parse<od_dynamic_t>(R"({"beta":3})");
      check(!alpha_missing.has_value(), "ondemand stale dynamic name fails");
      od_dynamic_name = "beta";
      const od_dynamic_t beta = parse_typed<od_dynamic_t>(
          R"({"beta":4})");
      check_eq(beta.value, 4);
      const document dynamic_doc = parse_doc(R"({"beta":5})");
      const auto dynamic_value = dynamic_doc.root().get<od_dynamic_t>();
      check(dynamic_value.has_value(), "tape dynamic field name");
      if (dynamic_value) {
        check_eq(dynamic_value->value, 5);
      }
      od_dynamic_name = "alpha";
    }};

// @test ondemand.audit.plain_string_boundaries
[[maybe_unused]] static const registrar test_ondemand_audit_string_boundaries{
    "ondemand.audit.plain_string_boundaries", [] {
      for (std::size_t length = 0; length <= 40; ++length) {
        const std::string text(length, static_cast<char>('a' + length % 26));
        const std::string input =
            "{\"text\":\"" + text + "\",\"code\":9}";
        const od_text_record_t direct =
            parse_typed<od_text_record_t>(input);
        check_eq(direct.text, text);
        check_eq(direct.code, 9);
        const document doc = parse_doc(input);
        const auto tape = doc.root().get<od_text_record_t>();
        check(tape.has_value(), "tape string boundary");
        if (tape) {
          check_eq(tape->text, text);
          check_eq(tape->code, 9);
        }
      }
    }};


struct od_order_record_t {
  int first = 0;
  std::string second;
  bool third = false;
  double fourth = 0.0;
};

auto reflect_fields(const od_order_record_t&) {
  return std::tuple{
      field{"first", &od_order_record_t::first},
      field{"second", &od_order_record_t::second},
      field{"third", &od_order_record_t::third},
      field{"fourth", &od_order_record_t::fourth},
  };
}

// @test ondemand.api.parity_helpers
[[maybe_unused]] static const registrar test_ondemand_api_parity_helpers{
    "ondemand.api.parity_helpers", [] {
      const std::string input =
          R"({"null":null,"bool":true,"neg":-7,"u8":255,"i8":127,)"
          R"("i16":-32768,"u16":65535,"i32":-2147483648,)"
          R"("u32":4294967295,"u64":18446744073709551615,)"
          R"("big":9007199254740993,"float":3.5,"str":"hi",)"
          R"("arr":[1,{"x":2}],"obj":{"x":2}})";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check(!root.is_scalar(), "object is not scalar");
      check(root["null"].is_scalar(), "null is scalar");
      check(root["bool"].is_scalar(), "bool is scalar");
      check(root["neg"].is_scalar(), "number is scalar");
      check(root["str"].is_scalar(), "string is scalar");
      check(!root["arr"].is_scalar(), "array is not scalar");
      check(!root["obj"].is_scalar(), "object is not scalar");
      check(!value{}.is_scalar(), "invalid is not scalar");
      check(doc.is_scalar() == false, "document is_scalar mirrors root");
      check(doc.current_depth() == 0, "document depth zero");
      check_eq(root.current_depth(), std::size_t{0});
      check_eq(root["obj"].current_depth(), std::size_t{1});
      check_eq(root["obj"]["x"].current_depth(), std::size_t{2});
      check_eq(root["arr"].current_depth(), std::size_t{1});
      check_eq(root["arr"][1].current_depth(), std::size_t{2});
      check_eq(root["arr"][1]["x"].current_depth(), std::size_t{3});

      check(root.is_number_type(number_type::signed_integer) == false,
            "object is not a number type");
      check(root["neg"].is_number_type(number_type::signed_integer),
            "negative is signed integer");
      check(root["big"].is_number_type(number_type::signed_integer),
            "big signed integer");
      check(root["u64"].is_number_type(number_type::unsigned_integer),
            "u64 is unsigned integer");
      check(root["float"].is_number_type(number_type::floating_point),
            "fraction is floating point");
      check(root["neg"].get_number_type().has_value(), "get_number_type alias");
      check(*root["neg"].get_number_type() ==
                number_type::signed_integer,
            "get_number_type classification");
      check(!root["str"].get_number_type().has_value(),
            "string has no number type");

      check_eq(*root["i8"].get_int8(), std::int8_t{127});
      check_eq(*root["i16"].get_int16(), std::int16_t{-32768});
      check_eq(*root["i32"].get_int32(), std::int32_t{-2147483648});
      check_eq(*root["neg"].get_int64(), std::int64_t{-7});
      check_eq(*root["u8"].get_uint8(), std::uint8_t{255});
      check_eq(*root["u16"].get_uint16(), std::uint16_t{65535});
      check_eq(*root["u32"].get_uint32(), std::uint32_t{4294967295U});
      check_eq(*root["u64"].get_uint64(),
               std::uint64_t{18446744073709551615ULL});
      auto i8_over = root["u8"].get_int8();
      check(!i8_over.has_value(), "int8 overflow rejected");
      if (!i8_over) {
        check_eq(i8_over.error().code, error_code::out_of_range);
        check_eq(i8_over.error().message,
                 std::string{"integer out of range"});
      }
      auto u8_under = root["neg"].get_uint8();
      check(!u8_under.has_value(), "uint8 negative rejected");
      if (!u8_under) {
        check_eq(u8_under.error().code, error_code::type_mismatch);
        check_eq(u8_under.error().message,
                 std::string{"expected unsigned integer"});
      }
      auto i32_under = root["i16"].get_uint32();
      check(!i32_under.has_value(), "uint32 negative rejected");
      const auto root_i8 = doc.get_int8();
      check(!root_i8.has_value(), "document narrow getter rejects object");

      check_eq(root["arr"].raw_json(), std::string{"[1,{\"x\":2}]"});
      check_eq(root["obj"].raw_json(), std::string{"{\"x\":2}"});
      check_eq(root["str"].raw_json(), std::string{"\"hi\""});
      check_eq(root["obj"].to_debug_string(),
               std::string{"<object count=1>"});
      check_eq(root["arr"].to_debug_string(),
               std::string{"<array count=2>"});
      check_eq(root["str"].to_debug_string(), std::string{"\"hi\""});
      check_eq(root["neg"].to_debug_string(), std::string{"-7"});
      check_eq(root["bool"].to_debug_string(), std::string{"true"});
      check_eq(root["null"].to_debug_string(), std::string{"null"});
      check_eq(value{}.to_debug_string(), std::string{"<invalid>"});
      check_eq(doc.to_debug_string(), std::string{"<object count=15>"});

      auto owning = reflect::json::ondemand::parse_owning(input);
      check(owning.has_value(), "owning parse for helpers");
      if (owning) {
        check(!owning->is_scalar(), "owning is_scalar");
        check_eq(owning->current_depth(), std::size_t{0});
        check_eq(owning->raw_json(), std::string{input});
        check(owning->is_number_type(number_type::floating_point) == false,
              "owning is_number_type on object");
        check_eq(owning->to_debug_string(),
                 std::string{"<object count=15>"});
        const auto root_object = owning->root()["u32"];
        check_eq(*root_object.get_uint32(), std::uint32_t{4294967295U});
      }
    }};

// @test ondemand.typed.order_and_fallback_parity
[[maybe_unused]] static const registrar test_ondemand_typed_order_parity{
    "ondemand.typed.order_and_fallback_parity", [] {
      const std::string ordered =
          R"({"first":1,"second":"a","third":true,"fourth":1.5})";
      const od_order_record_t in_order =
          parse_typed<od_order_record_t>(ordered);
      check_eq(in_order.first, 1);
      check_eq(in_order.second, std::string{"a"});
      check_eq(in_order.third, true);
      check(in_order.fourth == 1.5, "ordered double");
      const document ordered_doc = parse_doc(ordered);
      const auto from_tape = ordered_doc.root().get<od_order_record_t>();
      check(from_tape.has_value(), "ordered tape parse");
      if (from_tape) {
        check_eq(from_tape->first, in_order.first);
        check_eq(from_tape->second, in_order.second);
      }

      const std::string reordered =
          R"({"fourth":2.5,"second":"b","first":7,"third":false})";
      const od_order_record_t reordered_value =
          parse_typed<od_order_record_t>(reordered);
      check_eq(reordered_value.first, 7);
      check_eq(reordered_value.second, std::string{"b"});
      check_eq(reordered_value.third, false);
      check(reordered_value.fourth == 2.5, "reordered double");

      const std::string escaped =
          R"({"f\u0069rst":4,"second":"c","third":true,"fourth":0.5})";
      const od_order_record_t escaped_value =
          parse_typed<od_order_record_t>(escaped);
      check_eq(escaped_value.first, 4);
      check_eq(escaped_value.second, std::string{"c"});

      const std::string extra =
          R"({"first":5,"extra":[1,2],"second":"d","third":true,)"
          R"("fourth":3.5})";
      const od_order_record_t extra_value =
          parse_typed<od_order_record_t>(extra);
      check_eq(extra_value.first, 5);
      check_eq(extra_value.second, std::string{"d"});
      check_eq(extra_value.third, true);
      check(extra_value.fourth == 3.5, "extra field double");

      const std::string duplicate =
          R"({"first":1,"second":"e","third":true,"fourth":1.0,)"
          R"("first":9})";
      const od_order_record_t last =
          parse_typed<od_order_record_t>(duplicate);
      check_eq(last.first, 9);
      reflect::engine::format::parse_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      auto first_result = reflect::json::ondemand::parse<od_order_record_t>(
          duplicate, first);
      check(first_result.has_value(), "duplicate first_wins");
      if (first_result) {
        check_eq(first_result->first, 1);
      }

      const std::string bad_type =
          R"({"first":"bad","second":"f","third":true,"fourth":1.5})";
      auto bad_typed = reflect::json::ondemand::parse<od_order_record_t>(
          bad_type);
      check(!bad_typed.has_value(), "in-order wrong type fails");
      if (!bad_typed) {
        check_eq(bad_typed.error().code, error_code::type_mismatch);
        check_eq(bad_typed.error().message,
                 std::string{"field 'first': expected integer"});
        check_eq(bad_typed.error().path, std::string{"/first"});
        check_eq(bad_typed.error().offset, bad_type.find("\"bad\""));
      }
      const std::string missing =
          R"({"second":"g","third":true,"fourth":1.5})";
      auto missing_typed = reflect::json::ondemand::parse<od_order_record_t>(
          missing);
      check(!missing_typed.has_value(), "missing field fails");
      if (!missing_typed) {
        check_eq(missing_typed.error().code, error_code::missing_field);
        check_eq(missing_typed.error().message,
                 std::string{"missing field 'first'"});
        check_eq(missing_typed.error().path, std::string{"/first"});
      }
    }};


enum class od_bool_flag : bool { off = false, on = true };

struct od_labeled_u64_t {
  std::string label;
  std::uint64_t value = 0;
};

auto reflect_fields(const od_labeled_u64_t&) {
  return std::tuple{
      field{"label", &od_labeled_u64_t::label},
      field{"value", &od_labeled_u64_t::value},
  };
}

std::string od_w3_dup_a = "x";
std::string od_w3_dup_b = "y";

struct od_w3_dup_t {
  std::string name_a;
  std::string name_b;
  std::optional<int> first;
  std::optional<int> second;

  od_w3_dup_t() : name_a(od_w3_dup_a), name_b(od_w3_dup_b) {}
};

auto reflect_fields(const od_w3_dup_t& input) {
  return std::tuple{
      field{std::string_view{input.name_a}, &od_w3_dup_t::first},
      field{std::string_view{input.name_b}, &od_w3_dup_t::second},
  };
}

// @test ondemand.audit.wave3_parity
[[maybe_unused]] static const registrar test_ondemand_wave3_parity{
    "ondemand.audit.wave3_parity", [] {
      constexpr std::uint64_t max64 =
          std::numeric_limits<std::uint64_t>::max();
      const std::string escaped_sibling =
          R"({"label":"a\nb","value":18446744073709551615})";
      const od_labeled_u64_t sibling =
          parse_typed<od_labeled_u64_t>(escaped_sibling);
      check_eq(sibling.label, std::string{"a\nb"});
      check_eq(sibling.value, max64);
      const std::string escaped_key =
          R"({"l\u0061bel":"x","value":18446744073709551615})";
      const od_labeled_u64_t keyed =
          parse_typed<od_labeled_u64_t>(escaped_key);
      check_eq(keyed.label, std::string{"x"});
      check_eq(keyed.value, max64);
      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      auto trailing_parsed = reflect::json::ondemand::parse<
          od_labeled_u64_t>(
          R"({"label":"t","value":18446744073709551615} trailing)",
          trailing);
      check(trailing_parsed.has_value(), "ondemand trailing uint64 max");
      if (trailing_parsed) {
        check_eq(trailing_parsed->value, max64);
      }

      const std::uint64_t zero_unsigned =
          parse_typed<std::uint64_t>("-0");
      check_eq(zero_unsigned, std::uint64_t{0});
      const std::uint8_t zero_byte = parse_typed<std::uint8_t>("-0");
      check_eq(zero_byte, std::uint8_t{0});
      const od_labeled_u64_t zero_field =
          parse_typed<od_labeled_u64_t>(R"({"label":"z","value":-0})");
      check_eq(zero_field.value, std::uint64_t{0});
      const auto negative_one =
          reflect::json::ondemand::parse<std::uint64_t>("-1");
      check(!negative_one.has_value(), "ondemand -1 unsigned rejected");

      const auto bool_doc = parse_doc("true");
      const auto bool_back = bool_doc.root().get<od_bool_flag>();
      check(bool_back.has_value(), "ondemand bool enum get");
      if (bool_back) {
        check(*bool_back == od_bool_flag::on, "ondemand bool enum value");
      }
      const auto bool_from_text =
          parse_typed<od_bool_flag>("false");
      check(bool_from_text == od_bool_flag::off, "ondemand bool enum parse");
      const auto bool_bad =
          reflect::json::ondemand::parse<od_bool_flag>("1");
      check(!bool_bad.has_value(), "ondemand bool enum rejects integer");
      if (!bool_bad) {
        check_eq(bool_bad.error().message,
                 std::string{"expected boolean"});
      }

      od_w3_dup_a = "x";
      od_w3_dup_b = "y";
      const od_w3_dup_t baseline =
          parse_typed<od_w3_dup_t>(R"({"x":1,"y":2})");
      check(baseline.first.has_value() && *baseline.first == 1,
            "ondemand dynamic baseline first");
      check(baseline.second.has_value() && *baseline.second == 2,
            "ondemand dynamic baseline second");
      od_w3_dup_a = "y";
      od_w3_dup_b = "y";
      const od_w3_dup_t duplicate_live =
          parse_typed<od_w3_dup_t>(R"({"y":5})");
      check(duplicate_live.first.has_value() &&
                *duplicate_live.first == 5,
            "ondemand duplicate live first match");
      check(!duplicate_live.second.has_value(),
            "ondemand duplicate live second unset");
      const document dup_doc = parse_doc(R"({"y":6})");
      const auto dup_tape = dup_doc.root().get<od_w3_dup_t>();
      check(dup_tape.has_value(), "ondemand tape duplicate live");
      if (dup_tape) {
        check(dup_tape->first.has_value() && *dup_tape->first == 6,
              "ondemand tape duplicate first match");
        check(!dup_tape->second.has_value(),
              "ondemand tape duplicate second unset");
      }
      od_w3_dup_a = "x";
      od_w3_dup_b = "y";
    }};


// @test ondemand.direct_reader.compact_matrix
[[maybe_unused]] static const registrar test_ondemand_direct_reader_matrix{
    "ondemand.direct_reader.compact_matrix", [] {
      const std::string compact =
          R"({"point":[1,2],"pair_value":["k",3],"tuple_value":[4,true],)"
          R"("grid":{"a":[5,6]},"labels":{"x":"y","a":"b"},)"
          R"("priority":9,"tier":"gold","maybe":[7]})";
      const od_spread_t direct = parse_typed<od_spread_t>(compact);
      const document doc = parse_doc(compact);
      const auto tape = doc.root().get<od_spread_t>();
      check(tape.has_value(), "compact tape spread parse");
      if (tape) {
        check_eq(direct.point[0], tape->point[0]);
        check_eq(direct.point[1], tape->point[1]);
        check_eq(direct.pair_value.first, tape->pair_value.first);
        check_eq(direct.pair_value.second, tape->pair_value.second);
        check_eq(std::get<0>(direct.tuple_value),
                 std::get<0>(tape->tuple_value));
        check_eq(std::get<1>(direct.tuple_value),
                 std::get<1>(tape->tuple_value));
        check_eq(direct.grid.at("a")[0], tape->grid.at("a")[0]);
        check_eq(direct.grid.at("a")[1], tape->grid.at("a")[1]);
        check_eq(direct.labels.at("a"), tape->labels.at("a"));
        check_eq(direct.labels.at("x"), tape->labels.at("x"));
        check(direct.priority == od_priority::high, "compact numeric enum");
        check(direct.tier == od_tier::gold, "compact named enum");
        check(direct.maybe.has_value() && (*direct.maybe)[0] == 7,
              "compact optional array");
      }
      const std::string compact_batch =
          "[{\"point\":[1,2],\"pair_value\":[\"k\",3],\"tuple_value\":[4,true],"
          "\"grid\":{},\"labels\":{},\"priority\":1,\"tier\":\"silver\","
          "\"maybe\":null},{\"point\":[8,9],\"pair_value\":[\"m\",10],"
          "\"tuple_value\":[11,false],\"grid\":{\"z\":[1,2]},"
          "\"labels\":{\"q\":\"r\"},\"priority\":5,\"tier\":\"gold\","
          "\"maybe\":null}]";
      const auto batch = parse_typed<std::vector<od_spread_t>>(compact_batch);
      check_eq(batch.size(), std::size_t{2});
      check_eq(batch[0].point[1], 2);
      check(batch[0].grid.empty(), "compact empty map");
      check(batch[0].labels.empty(), "compact empty unordered map");
      check(batch[0].tier == od_tier::silver, "compact batch enum");
      check(batch[1].grid.at("z")[1], "compact batch nested map");
      check(batch[1].tier == od_tier::gold, "compact batch second enum");
      const std::string spaced =
          R"( { "point" : [ 1 , 2 ] , "pair_value" : [ "k" , 3 ] ,)"
          R"( "tuple_value" : [ 4 , true ] , "grid" : { "a" : [ 5 , 6 ] } ,)"
          R"( "labels" : { "x" : "y" , "a" : "b" } , "priority" : 9 ,)"
          R"( "tier" : "gold" , "maybe" : [ 7 ] } )";
      const od_spread_t spaced_value = parse_typed<od_spread_t>(spaced);
      check_eq(spaced_value.point[0], 1);
      check_eq(spaced_value.grid.at("a")[1], 6);
      check(spaced_value.priority == od_priority::high, "spaced enum");
      const std::string escaped_map =
          R"({"point":[1,2],"pair_value":["k",3],"tuple_value":[4,true],)"
          R"("grid":{"a\u0062":[5,6]},"labels":{},"priority":1,)"
          R"("tier":"silver","maybe":null})";
      const od_spread_t escaped_value = parse_typed<od_spread_t>(escaped_map);
      check_eq(escaped_value.grid.at("ab")[0], 5);
      const auto empty_containers = parse_typed<
          std::tuple<std::vector<int>, std::array<int, 0>,
                     std::map<std::string, int>, std::optional<int>>>(
          "[[],[],{},null]");
      check(std::get<0>(empty_containers).empty(), "empty vector compact");
      check(std::get<2>(empty_containers).empty(), "empty map compact");
      check(!std::get<3>(empty_containers).has_value(),
            "null optional compact");
      const auto bool_enum =
          parse_typed<std::optional<od_bool_flag>>("true");
      check(bool_enum.has_value() && *bool_enum == od_bool_flag::on,
            "compact bool enum");
      const auto unsigned_zero = parse_typed<std::uint64_t>("-0");
      check_eq(unsigned_zero, std::uint64_t{0});
      const std::string escaped_u64 =
          R"({"label":"a\nb","value":18446744073709551615})";
      const od_labeled_u64_t escaped_u64_value =
          parse_typed<od_labeled_u64_t>(escaped_u64);
      check_eq(escaped_u64_value.value,
               std::numeric_limits<std::uint64_t>::max());
      const std::string malformed = R"({"point":[1],"pair_value":["k",3]})";
      auto bad = reflect::json::ondemand::parse<od_spread_t>(malformed);
      const document bad_doc = parse_doc(malformed);
      const auto bad_legacy = bad_doc.root().get<od_spread_t>();
      check(!bad.has_value() && !bad_legacy.has_value(),
            "malformed compact both fail");
      if (!bad && !bad_legacy) {
        check_eq(bad.error().code, bad_legacy.error().code);
        check_eq(bad.error().message, bad_legacy.error().message);
        check_eq(bad.error().path, bad_legacy.error().path);
        check_eq(bad.error().offset, bad_legacy.error().offset);
      }
      const std::string invalid_double =
          R"({"point":[1,2],"pair_value":["k",3],"tuple_value":[4,true],)"
          R"("grid":{},"labels":{},"priority":1,"tier":"silver",)"
          R"("maybe":1.25e2})";
      auto bad_double = reflect::json::ondemand::parse<od_spread_t>(
          invalid_double);
      check(!bad_double.has_value(), "wrong optional array type fails");
    }};

// @test ondemand.escaped_decode_cache_stability
[[maybe_unused]] static const registrar test_ondemand_decode_cache_stability{
    "ondemand.escaped_decode_cache_stability", [] {
      std::string payload = "[";
      for (int i = 0; i < 64; ++i) {
        if (i != 0) {
          payload.push_back(',');
        }
        payload += "\"escaped-" + std::to_string(i) + "\\n\\tvalue\"";
      }
      payload.push_back(']');
      auto parsed = reflect::json::ondemand::parse(payload);
      check(parsed.has_value(), "escaped payload parse");
      if (!parsed) {
        return;
      }
      const auto root = parsed->root();
      std::vector<std::string> expected;
      std::vector<std::string_view> views;
      expected.reserve(64);
      views.reserve(64);
      for (std::size_t i = 0; i < 64; ++i) {
        const std::string_view view = root[i].as_string();
        std::string text = "escaped-" + std::to_string(i) + "\n\tvalue";
        expected.push_back(text);
        views.push_back(view);
      }
      for (std::size_t i = 0; i < 64; ++i) {
        check_eq(std::string{views[i]}, expected[i]);
        const std::string_view again = root[i].as_string();
        check(again.data() == views[i].data(), "cached view stable");
        check_eq(std::string{again}, expected[i]);
      }
      const std::string escaped_key = R"({"k\u0065y":"a\nb"})";
      auto keyed = reflect::json::ondemand::parse(escaped_key);
      check(keyed.has_value(), "escaped key parse");
      if (keyed) {
        check(keyed->root()["key"].valid(), "escaped key lookup");
        check_eq(std::string{keyed->root()["key"].as_string()},
                 std::string{"a\nb"});
      }
    }};

// @test ondemand.typed.map_duplicate_last_wins_skips_bad_earlier
[[maybe_unused]] static const registrar test_ondemand_typed_map_duplicate_last_wins{
    "ondemand.typed.map_duplicate_last_wins_skips_bad_earlier", [] {
      const std::string input =
          R"({"k":"bad","k":1,"other":"bad","\u006fther":2})";
      auto od =
          reflect::json::ondemand::parse<std::map<std::string, int>>(input);
      check(od.has_value(),
            "on-demand map last_wins skips invalid earlier value");
      if (od) {
        check_eq(od->size(), std::size_t{2});
        check_eq(od->at("k"), 1);
        check_eq(od->at("other"), 2);
      }
      const document doc = parse_doc(input);
      const auto from_tape = doc.root().get<std::map<std::string, int>>();
      check(from_tape.has_value(),
            "tape map last_wins skips invalid earlier value");
      if (from_tape) {
        check_eq(from_tape->size(), std::size_t{2});
        check_eq(from_tape->at("k"), 1);
        check_eq(from_tape->at("other"), 2);
      }
      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      const std::string first_input = R"({"k":1,"k":"bad"})";
      auto first =
          reflect::json::ondemand::parse<std::map<std::string, int>>(
              first_input, first_options);
      check(first.has_value(),
            "on-demand map first_wins keeps valid first value");
      if (first) {
        check_eq(first->at("k"), 1);
      }
    }};

// @test ondemand.numeric.lexeme_parity
[[maybe_unused]] static const registrar test_ondemand_numeric_lexeme_parity{
    "ondemand.numeric.lexeme_parity", [] {
      constexpr std::array<std::string_view, 29> double_cases{{
          "0", "-0", "0.0", "-0.0", "0.00", "-0.00", "0.01", "-0.01",
          "0.05", "0.99", "1.00", "1.2", "3.5", "9.99", "10.00",
          "53.42", "99.99", "100.00", "999.99", "-999.99", "-53.42",
          "123456.78", "999999.99", "1234567.89", "0.00123",
          "1.25e+10", "-6.02e-23", "1e2", "5e-324",
      }};
      for (const std::string_view lexeme : double_cases) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            lexeme.data(), lexeme.data() + lexeme.size(), expected,
            std::chars_format::general);
        check(ec == std::errc{} && ptr == lexeme.data() + lexeme.size(),
              "double reference from_chars");
        const document doc = parse_doc(lexeme);
        const double actual = doc.root().as_double();
        check_eq(std::bit_cast<std::uint64_t>(actual),
                 std::bit_cast<std::uint64_t>(expected));
        const auto typed =
            reflect::json::ondemand::parse<double>(lexeme);
        check(typed.has_value(), "typed double parse");
        if (typed) {
          check_eq(std::bit_cast<std::uint64_t>(*typed),
                   std::bit_cast<std::uint64_t>(expected));
        }
        const auto got = doc.root().get_double();
        check(got.has_value(), "get_double parse");
        if (got) {
          check_eq(std::bit_cast<std::uint64_t>(*got),
                   std::bit_cast<std::uint64_t>(expected));
        }
      }

      const document huge = parse_doc("1e400");
      check(std::isinf(huge.root().as_double()), "as_double overflow inf");
      const auto huge_get = huge.root().get_double();
      check(!huge_get.has_value(), "get_double overflow rejected");
      if (!huge_get) {
        check_eq(huge_get.error().code, error_code::number_out_of_range);
      }
      const document underflow = parse_doc("1e-400");
      check_eq(underflow.root().as_double(), 0.0);
      const document negative_underflow = parse_doc("-1e-400");
      check(std::signbit(negative_underflow.root().as_double()),
            "negative underflow keeps sign");
      const document negative_zero = parse_doc("-0.00");
      check(std::signbit(negative_zero.root().as_double()),
            "negative zero fixed point keeps sign");

      const std::string integer_input =
          "{\"i0\":0,\"i1\":9,\"i8\":12345678,\"i9\":123456789,"
          "\"i16\":1234567890123456,\"i17\":12345678901234567,"
          "\"i18\":123456789012345678,\"i19\":1234567890123456789,"
          "\"neg19\":-9223372036854775808,"
          "\"max\":9223372036854775807,\"min\":-9223372036854775808,"
          "\"u63\":9223372036854775808,"
          "\"umax\":18446744073709551615,\"neg0\":-0}";
      const document integers = parse_doc(integer_input);
      const value int_root = integers.root();
      struct integer_expect {
        std::string_view key;
        bool int_ok;
        std::int64_t int_value;
        bool uint_ok;
        std::uint64_t uint_value;
        number_type type;
      };
      constexpr std::array<integer_expect, 13> integer_cases{{
          {"i0", true, 0, true, 0, number_type::signed_integer},
          {"i1", true, 9, true, 9, number_type::signed_integer},
          {"i8", true, 12345678, true, 12345678,
           number_type::signed_integer},
          {"i9", true, 123456789, true, 123456789,
           number_type::signed_integer},
          {"i16", true, 1234567890123456, true, 1234567890123456ULL,
           number_type::signed_integer},
          {"i17", true, 12345678901234567, true, 12345678901234567ULL,
           number_type::signed_integer},
          {"i18", true, 123456789012345678, true, 123456789012345678ULL,
           number_type::signed_integer},
          {"i19", true, 1234567890123456789, true,
           1234567890123456789ULL, number_type::signed_integer},
          {"neg19", true, std::numeric_limits<std::int64_t>::min(), false,
           0, number_type::signed_integer},
          {"max", true, std::numeric_limits<std::int64_t>::max(), true,
           static_cast<std::uint64_t>(
               std::numeric_limits<std::int64_t>::max()),
           number_type::signed_integer},
          {"min", true, std::numeric_limits<std::int64_t>::min(), false, 0,
           number_type::signed_integer},
          {"u63", false, 0, true, 9223372036854775808ULL,
           number_type::unsigned_integer},
          {"umax", false, 0, true, 18446744073709551615ULL,
           number_type::unsigned_integer},
      }};
      for (const integer_expect& item : integer_cases) {
        const value entry = int_root[item.key];
        const auto classified = entry.number_type();
        check(classified.has_value(), "number_type present");
        if (classified) {
          check_eq(static_cast<int>(*classified),
                   static_cast<int>(item.type));
        }
        check_eq(entry.as_int64(), item.int_ok ? item.int_value : 0);
        const auto got_int = entry.get_int64();
        check_eq(got_int.has_value(), item.int_ok);
        if (item.int_ok) {
          check_eq(*got_int, item.int_value);
        } else if (!got_int) {
          check_eq(got_int.error().code, error_code::out_of_range);
        }
        const auto got_uint = entry.get_uint64();
        check_eq(got_uint.has_value(), item.uint_ok);
        if (item.uint_ok) {
          check_eq(*got_uint, item.uint_value);
        } else if (!got_uint) {
          check_eq(got_uint.error().code, error_code::type_mismatch);
        }
      }
      check_eq(int_root["neg0"].as_int64(), std::int64_t{0});
      check_eq(*int_root["neg0"].get_int64(), std::int64_t{0});
      const auto neg0_uint = int_root["neg0"].get_uint64();
      check(neg0_uint.has_value(), "negative zero accepted as unsigned");
      if (neg0_uint) {
        check_eq(*neg0_uint, std::uint64_t{0});
      }

      const document uint_edge = parse_doc(
          "{\"f\":1.5,\"e\":1e3,\"big\":18446744073709551616}");
      const value uint_root = uint_edge.root();
      const auto fractional_u = uint_root["f"].get_uint64();
      const auto exponent_u = uint_root["e"].get_uint64();
      const auto overflow_u = uint_root["big"].get_uint64();
      check(!fractional_u.has_value(), "fraction unsigned rejected");
      if (!fractional_u) {
        check_eq(fractional_u.error().code, error_code::type_mismatch);
      }
      check(!exponent_u.has_value(), "exponent unsigned rejected");
      if (!exponent_u) {
        check_eq(exponent_u.error().code, error_code::type_mismatch);
      }
      check(!overflow_u.has_value(), "overflow unsigned rejected");
      if (!overflow_u) {
        check_eq(overflow_u.error().code, error_code::out_of_range);
      }
      const auto big_type = uint_root["big"].number_type();
      check(big_type.has_value(), "big number_type present");
      if (big_type) {
        check_eq(static_cast<int>(*big_type),
                 static_cast<int>(number_type::floating_point));
      }

      const std::string parity_input =
          "[0,9,-0,12345678,123456789,1234567890123456,"
          "12345678901234567,123456789012345678,"
          "1234567890123456789,-9223372036854775808,"
          "9223372036854775807,9223372036854775808,"
          "18446744073709551615,0.00,-0.00,0.05,53.42,"
          "999.99,123456.78,1.25e+10,-6.02e-23,3.141592653589793]";
      auto snapshot = [&](std::string_view input) {
        std::vector<std::uint64_t> out;
        const document doc = parse_doc(input);
        const value root = doc.root();
        for (std::size_t i = 0; i < root.size(); ++i) {
          const value item = root[i];
          const auto type = item.number_type();
          out.push_back(type ? static_cast<std::uint64_t>(
                                   static_cast<int>(*type))
                             : 99U);
          out.push_back(
              std::bit_cast<std::uint64_t>(item.as_double()));
          out.push_back(static_cast<std::uint64_t>(item.as_int64()));
          const auto u64 = item.get_uint64();
          out.push_back(u64 ? *u64 : 0xFFFFFFFFFFFFFFFFULL);
          out.push_back(u64 ? 1U : 0U);
        }
        return out;
      };
      const std::vector<std::uint64_t> baseline =
          snapshot(parity_input);
      struct override_reset {
        ~override_reset() { reflect::simd::clear_isa_override(); }
      };
      override_reset reset;
      constexpr std::array<reflect::simd::isa, 6> isas{
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512, reflect::simd::isa::neon};
      for (const reflect::simd::isa candidate : isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported isa");
        const std::vector<std::uint64_t> current =
            snapshot(parity_input);
        check_eq(current.size(), baseline.size());
        for (std::size_t i = 0; i < baseline.size() && i < current.size();
             ++i) {
          check_eq(current[i], baseline[i]);
        }
      }
    }};

constexpr char od_simd_long_key_text[] =
    "simd-long-key-0123456789-abcdefghijklmnopqrstuvwxyz-"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ-0123456789-"
    "tail-boundary-key-sentinel";

constexpr char od_simd_utf8_key_text[] =
    "simd-key-caf\xC3\xA9-euro-\xE2\x82\xAC-cjk-\xE4\xB8\xAD-"
    "long-suffix-0123456789-abcdefghijklmnopqrstuvwxyz";

struct od_simd_long_key_record_t {
  int value = 0;
  std::string label;
};

auto reflect_fields(const od_simd_long_key_record_t&) {
  return std::tuple{
      field{std::string_view{od_simd_long_key_text},
            &od_simd_long_key_record_t::value},
      field{std::string_view{od_simd_utf8_key_text},
            &od_simd_long_key_record_t::label},
  };
}

std::string od_simd_replace_utf8_e_acute(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8U);
  for (std::size_t i = 0; i < text.size();) {
    if (i + 1U < text.size() &&
        static_cast<unsigned char>(text[i]) == 0xC3U &&
        static_cast<unsigned char>(text[i + 1U]) == 0xA9U) {
      out += "\\u00e9";
      i += 2U;
    } else {
      out.push_back(text[i]);
      ++i;
    }
  }
  return out;
}

// @test ondemand.simd.string_scan_parity
[[maybe_unused]] static const registrar test_ondemand_simd_string_scan_parity{
    "ondemand.simd.string_scan_parity", [] {
      using reflect::engine::format::parse_options;
      auto ok_snapshot = [](const od_text_record_t& parsed) {
        std::string out{"ok:"};
        out += std::to_string(parsed.code);
        out.push_back(':');
        out.append(parsed.text);
        return out;
      };
      auto error_snapshot = [](const error& problem) {
        std::string out{"err:"};
        out += std::to_string(problem.offset);
        out.push_back(':');
        out += std::to_string(static_cast<int>(problem.code));
        out.push_back(':');
        out += problem.message;
        out.push_back(':');
        out += problem.path;
        return out;
      };
      auto typed_snapshot = [&](std::string_view input,
                                const parse_options& opts) {
        auto parsed =
            reflect::json::ondemand::parse<od_text_record_t>(input, opts);
        if (parsed) {
          return ok_snapshot(*parsed);
        }
        return error_snapshot(parsed.error());
      };
      auto document_snapshot = [&](std::string_view input,
                                   const parse_options& opts) {
        auto parsed = reflect::json::ondemand::parse(input, opts);
        if (!parsed) {
          return error_snapshot(parsed.error());
        }
        auto extracted = parsed->root().get<od_text_record_t>();
        if (!extracted) {
          return error_snapshot(extracted.error());
        }
        return ok_snapshot(*extracted);
      };
      auto wrap_text = [](std::string_view payload, int code) {
        std::string out{"{\"text\":\""};
        out.append(payload);
        out += "\",\"code\":";
        out += std::to_string(code);
        out.push_back('}');
        return out;
      };

      std::vector<std::string> valid_inputs;
      constexpr std::size_t ascii_lengths[] = {
          0U,   1U,   2U,   7U,   8U,   9U,   15U,  16U,  23U,  24U,  25U,
          31U,  32U,  33U,  47U,  48U,  63U,  64U,  65U,  79U,  80U,  95U,
          96U,  97U,  111U, 112U, 127U, 128U, 129U, 191U, 192U, 193U, 255U,
          256U, 257U, 511U, 512U, 513U, 1023U, 1024U, 4095U};
      for (const std::size_t length : ascii_lengths) {
        const std::string payload(
            length,
            static_cast<char>('a' + static_cast<int>(length % 26U)));
        valid_inputs.push_back(wrap_text(payload, static_cast<int>(length)));
      }
      const std::array<std::string, 3> utf8_sequences{
          bytes({0xC3, 0xA9}), bytes({0xE2, 0x82, 0xAC}),
          bytes({0xF0, 0x9F, 0x98, 0x80})};
      constexpr std::size_t utf8_prefixes[] = {0U,  1U,  7U,  31U, 63U, 64U,
                                              65U, 95U, 96U, 97U, 127U, 128U};
      constexpr std::size_t utf8_suffixes[] = {0U,  1U,  7U,  8U,  31U,
                                              32U, 63U, 64U, 97U, 129U};
      for (const std::size_t prefix : utf8_prefixes) {
        for (const std::size_t suffix : utf8_suffixes) {
          for (const std::string& sequence : utf8_sequences) {
            std::string payload(prefix, 'a');
            payload += sequence;
            payload.append(suffix, 'b');
            valid_inputs.push_back(
                wrap_text(payload, static_cast<int>(prefix + suffix)));
          }
        }
      }
      {
        std::string payload(70U, 'a');
        payload += bytes({0xC3, 0xA9});
        payload.append(150U, 'b');
        payload += bytes({0xF0, 0x9F, 0x98, 0x80});
        payload.append(80U, 'c');
        valid_inputs.push_back(wrap_text(payload, 77));
      }
      constexpr std::size_t escape_prefixes[] = {0U, 63U, 64U, 96U, 128U};
      constexpr std::string_view escapes[] = {
          "\\n", "\\\"", "\\\\", "\\u20ac", "\\/", "\\t"};
      for (const std::size_t prefix : escape_prefixes) {
        for (const std::string_view escape : escapes) {
          std::string payload(prefix, 'a');
          payload += escape;
          payload.append(prefix + 32U, 'b');
          valid_inputs.push_back(wrap_text(
              payload, static_cast<int>(prefix * 2U + escape.size())));
        }
      }

      std::vector<std::string> invalid_inputs;
      invalid_inputs.push_back("{\"text\":\"" + std::string(100U, 'a'));
      constexpr std::size_t bad_positions[] = {0U, 63U, 64U, 95U, 96U, 127U,
                                               128U};
      const std::array<std::string, 6> bad_sequences{
          bytes({0xC0, 0x80}), bytes({0x80}), bytes({0xE2, 0x82}),
          bytes({0xED, 0xA0, 0x80}), bytes({0xF4, 0x90, 0x80, 0x80}),
          bytes({0xC2})};
      for (const std::size_t position : bad_positions) {
        std::string control(position, 'a');
        control.push_back(static_cast<char>(0x1F));
        control.append(80U, 'b');
        invalid_inputs.push_back(wrap_text(control, 1));
        for (const std::string& sequence : bad_sequences) {
          std::string payload(position, 'a');
          payload += sequence;
          payload.append(80U, 'b');
          invalid_inputs.push_back(wrap_text(payload, 2));
        }
        std::string bad_escape(position, 'a');
        bad_escape += "\\x";
        bad_escape.append(80U, 'b');
        invalid_inputs.push_back(wrap_text(bad_escape, 3));
        std::string trailing_slash(position, 'a');
        trailing_slash.push_back('\\');
        invalid_inputs.push_back(wrap_text(trailing_slash, 4));
      }

      std::vector<std::string> raw_utf8_inputs;
      constexpr std::size_t raw_positions[] = {0U, 63U, 64U, 96U, 128U};
      for (const std::size_t position : raw_positions) {
        std::string payload(position, 'a');
        payload += bytes({0xFF, 0x80, 0xC0, 0xAF});
        payload.append(96U, 'b');
        raw_utf8_inputs.push_back(wrap_text(payload, 5));
        std::string valid_utf8(position, 'c');
        valid_utf8 += bytes({0xE2, 0x82, 0xAC});
        valid_utf8.append(96U, 'd');
        raw_utf8_inputs.push_back(wrap_text(valid_utf8, 6));
      }

      const parse_options default_options{};
      parse_options utf8_disabled{};
      utf8_disabled.validate_utf8 = false;

      std::vector<std::string> expected_valid;
      expected_valid.reserve(valid_inputs.size());
      for (const std::string& input : valid_inputs) {
        const std::string expected = document_snapshot(input, default_options);
        check(expected.rfind("ok:", 0U) == 0U,
              "valid string payload scans in canonical parser");
        expected_valid.push_back(expected);
      }
      std::vector<std::string> expected_invalid;
      expected_invalid.reserve(invalid_inputs.size());
      for (const std::string& input : invalid_inputs) {
        const std::string expected = document_snapshot(input, default_options);
        check(expected.rfind("err:", 0U) == 0U,
              "invalid string payload rejected by canonical parser");
        expected_invalid.push_back(expected);
      }
      std::vector<std::string> expected_raw_utf8;
      expected_raw_utf8.reserve(raw_utf8_inputs.size());
      for (const std::string& input : raw_utf8_inputs) {
        const std::string expected =
            document_snapshot(input, utf8_disabled);
        check(expected.rfind("ok:", 0U) == 0U,
              "utf8-disabled payload scans in canonical parser");
        expected_raw_utf8.push_back(expected);
      }

      struct override_reset {
        ~override_reset() { reflect::simd::clear_isa_override(); }
      };
      override_reset reset;
      constexpr std::array<reflect::simd::isa, 6> isas{
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512, reflect::simd::isa::neon};
      for (const reflect::simd::isa candidate : isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported isa");
        for (std::size_t i = 0; i < valid_inputs.size(); ++i) {
          check_eq(typed_snapshot(valid_inputs[i], default_options),
                   expected_valid[i]);
        }
        for (std::size_t i = 0; i < invalid_inputs.size(); ++i) {
          check_eq(typed_snapshot(invalid_inputs[i], default_options),
                   expected_invalid[i]);
        }
        for (std::size_t i = 0; i < raw_utf8_inputs.size(); ++i) {
          check_eq(typed_snapshot(raw_utf8_inputs[i], utf8_disabled),
                   expected_raw_utf8[i]);
        }
      }
    }};

// @test ondemand.direct_reader.word_lane_order
[[maybe_unused]] static const registrar test_ondemand_direct_reader_word_lane{
    "ondemand.direct_reader.word_lane_order", [] {
      const auto wrap = [](std::string_view raw_body, int code) {
        std::string input{"{\"text\":\""};
        input.append(raw_body);
        input += "\",\"code\":";
        input += std::to_string(code);
        input.push_back('}');
        return input;
      };
      const auto expect_value = [&](std::string_view input,
                                    std::string_view expected_text, int code) {
        const od_text_record_t direct =
            parse_typed<od_text_record_t>(input);
        check_eq(direct.text, std::string{expected_text});
        check_eq(direct.code, code);
        const document doc = parse_doc(input);
        const auto tape = doc.root().get<od_text_record_t>();
        check(tape.has_value(), "tape lane-order string");
        if (tape) {
          check_eq(tape->text, std::string{expected_text});
          check_eq(tape->code, code);
        }
      };
      const auto expect_error = [&](std::string_view input) {
        auto direct =
            reflect::json::ondemand::parse<od_text_record_t>(input);
        auto canonical = reflect::json::ondemand::parse(input);
        check(!direct.has_value(), "raw control rejected by typed parse");
        check(!canonical.has_value(),
              "raw control rejected by document parse");
        if (!direct && !canonical) {
          check_eq(direct.error().offset, canonical.error().offset);
        }
      };
      constexpr char control_bytes[] = {'\x01', '\x1f'};
      for (std::size_t lane = 0; lane < 8; ++lane) {
        for (const char special : {'"', '\\'}) {
          std::string raw(32, 'b');
          raw[lane] = '\\';
          raw[lane + 1] = special;
          std::string expected(32, 'b');
          expected[lane] = special;
          expected.erase(expected.begin() +
                         static_cast<std::ptrdiff_t>(lane + 1));
          expect_value(wrap(raw, 11), expected, 11);
        }
        for (const char control : control_bytes) {
          static constexpr char digits[] = "0123456789abcdef";
          const unsigned char byte = static_cast<unsigned char>(control);
          std::string raw(24, 'c');
          raw[lane] = '\\';
          raw[lane + 1] = 'u';
          raw[lane + 2] = '0';
          raw[lane + 3] = '0';
          raw[lane + 4] = digits[byte >> 4U];
          raw[lane + 5] = digits[byte & 0x0FU];
          std::string expected(19, 'c');
          expected[lane] = control;
          expect_value(wrap(raw, 12), expected, 12);
        }
      }
      for (std::size_t lane = 0; lane < 6; ++lane) {
        for (const char special : {'"', '\\'}) {
          std::string raw(lane, 'a');
          raw += '\\';
          raw.push_back(special);
          raw.append(5 - lane, 'b');
          std::string expected(lane, 'a');
          expected.push_back(special);
          expected.append(5 - lane, 'b');
          expect_value(wrap(raw, 15), expected, 15);
        }
      }
      for (std::size_t lane = 0; lane < 2; ++lane) {
        for (const char control : control_bytes) {
          static constexpr char digits[] = "0123456789abcdef";
          const unsigned char byte = static_cast<unsigned char>(control);
          std::string raw(lane, 'a');
          raw += "\\u00";
          raw.push_back(digits[byte >> 4U]);
          raw.push_back(digits[byte & 0x0FU]);
          std::string expected(lane, 'a');
          expected.push_back(control);
          expect_value(wrap(raw, 16), expected, 16);
        }
      }
      const std::string prefix(64, 'a');
      for (std::size_t lane = 0; lane < 8; ++lane) {
        std::string raw = prefix;
        raw += "\xC3\xA9";
        raw.append(lane, 'b');
        raw += "\\\"";
        std::string expected = prefix;
        expected += "\xC3\xA9";
        expected.append(lane, 'b');
        expected.push_back('"');
        expect_value(wrap(raw, 13), expected, 13);
        std::string raw_control = prefix;
        raw_control += "\xC3\xA9";
        raw_control.append(lane, 'd');
        raw_control += "\\u001f";
        std::string expected_control = prefix;
        expected_control += "\xC3\xA9";
        expected_control.append(lane, 'd');
        expected_control.push_back('\x1f');
        expect_value(wrap(raw_control, 14), expected_control, 14);
      }
      for (std::size_t lane = 0; lane < 7; ++lane) {
        for (const char control : control_bytes) {
          std::string content(7, 'a');
          content[lane] = control;
          expect_error(wrap(content, 7));
        }
      }
      for (std::size_t lane = 0; lane < 7; ++lane) {
        for (const char control : control_bytes) {
          std::string raw = prefix;
          raw += "\xC3\xA9";
          raw.append(lane, 'b');
          raw.push_back(control);
          raw.append(6 - lane, 'b');
          expect_error(wrap(raw, 8));
        }
      }
    }};

// @test ondemand.simd.long_key_lookup
[[maybe_unused]] static const registrar test_ondemand_simd_long_key_lookup{
    "ondemand.simd.long_key_lookup", [] {
      const std::string long_key{od_simd_long_key_text};
      const std::string utf8_key{od_simd_utf8_key_text};
      const std::string escaped_utf8_key =
          od_simd_replace_utf8_e_acute(od_simd_utf8_key_text);
      const std::string struct_input =
          "{\"" + long_key + "\":42,\"" + utf8_key + "\":\"plain-ok\"}";
      const std::string escaped_struct_input =
          "{\"" + long_key + "\":43,\"" + escaped_utf8_key +
          "\":\"escaped-ok\"}";
      const std::string map_input =
          "{\"" + long_key + "\":1,\"short\":2,\"" + utf8_key + "\":3}";
      std::string long_text(180U, 'x');
      long_text += bytes({0xC3, 0xA9});
      long_text.append(140U, 'y');
      const std::string vector_input =
          "[\"" + long_text + "\",\"" + long_key + "\",\"" +
          bytes({0xE2, 0x82, 0xAC}) + "escape\\nend\",\"short\"]";
      const std::string plain_vector_input =
          "[\"" + long_text + "\",\"" + long_key + "\",\"short\"]";
      const std::string lookup_input =
          "{\"" + long_key + "\":7,\"" + escaped_utf8_key + "\":9}";
      const std::string malformed_invalid_utf8 =
          "{\"" + std::string(90U, 'k') + bytes({0xC0, 0x80}) + "\":1}";

      auto record_snapshot = [](auto&& parsed) {
        if (!parsed) {
          const error problem = parsed.error();
          std::string out{"err:"};
          out += std::to_string(problem.offset);
          out.push_back(':');
          out += problem.message;
          return out;
        }
        std::string out{"ok:"};
        out += std::to_string(parsed->value);
        out.push_back(':');
        out += parsed->label;
        return out;
      };
      auto typed_record = [&](std::string_view input) {
        return record_snapshot(
            reflect::json::ondemand::parse<od_simd_long_key_record_t>(input));
      };
      auto document_record = [&](std::string_view input) {
        auto doc = reflect::json::ondemand::parse(input);
        if (!doc) {
          const error problem = doc.error();
          std::string out{"err:"};
          out += std::to_string(problem.offset);
          out.push_back(':');
          out += problem.message;
          return out;
        }
        return record_snapshot(
            doc->root().get<od_simd_long_key_record_t>());
      };

      auto format_vector = [](const std::vector<std::string>& items) {
        std::string out;
        for (const std::string& item : items) {
          out += std::to_string(item.size());
          out.push_back(':');
          out.append(item);
          out.push_back('|');
        }
        return out;
      };
      auto format_map = [](const std::map<std::string, int>& entries) {
        std::string out;
        for (const auto& [key, value] : entries) {
          out += std::to_string(key.size());
          out.push_back(':');
          out.append(key);
          out.push_back('=');
          out += std::to_string(value);
          out.push_back('|');
        }
        return out;
      };
      auto vector_snapshot = [&](std::string_view input) {
        auto parsed =
            reflect::json::ondemand::parse<std::vector<std::string>>(input);
        if (!parsed) {
          return std::string{"err"};
        }
        return format_vector(*parsed);
      };
      auto map_snapshot = [&](std::string_view input) {
        auto parsed = reflect::json::ondemand::parse<
            std::map<std::string, int>>(input);
        if (!parsed) {
          return std::string{"err"};
        }
        return format_map(*parsed);
      };
      auto document_vector_snapshot = [&](std::string_view input) {
        auto doc = reflect::json::ondemand::parse(input);
        if (!doc) {
          return std::string{"err"};
        }
        auto parsed = doc->root().get<std::vector<std::string>>();
        if (!parsed) {
          return std::string{"err"};
        }
        return format_vector(*parsed);
      };
      auto document_map_snapshot = [&](std::string_view input) {
        auto doc = reflect::json::ondemand::parse(input);
        if (!doc) {
          return std::string{"err"};
        }
        auto parsed =
            doc->root().get<std::map<std::string, int>>();
        if (!parsed) {
          return std::string{"err"};
        }
        return format_map(*parsed);
      };

      const std::string expected_struct = document_record(struct_input);
      const std::string expected_escaped =
          document_record(escaped_struct_input);
      const std::string expected_malformed =
          document_record(malformed_invalid_utf8);
      const std::string expected_vector =
          document_vector_snapshot(vector_input);
      const std::string expected_plain_vector =
          document_vector_snapshot(plain_vector_input);
      const std::string expected_map =
          document_map_snapshot(map_input);

      struct override_reset {
        ~override_reset() { reflect::simd::clear_isa_override(); }
      };
      override_reset reset;
      constexpr std::array<reflect::simd::isa, 6> isas{
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512, reflect::simd::isa::neon};
      for (const reflect::simd::isa candidate : isas) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported isa");
        const std::string struct_snapshot = typed_record(struct_input);
        check_eq(struct_snapshot, expected_struct);
        check(struct_snapshot.rfind("ok:42:plain-ok", 0U) == 0U,
              "long plain key struct parse");
        const std::string escaped_snapshot =
            typed_record(escaped_struct_input);
        check_eq(escaped_snapshot, expected_escaped);
        check(escaped_snapshot.rfind("ok:43:escaped-ok", 0U) == 0U,
              "long escaped key struct parse");
        check_eq(typed_record(malformed_invalid_utf8),
                 expected_malformed);
        check_eq(vector_snapshot(vector_input), expected_vector);
        check_eq(vector_snapshot(plain_vector_input),
                 expected_plain_vector);
        check_eq(map_snapshot(map_input), expected_map);

        const document key_doc = parse_doc(lookup_input);
        const value key_root = key_doc.root();
        check_eq(key_root[od_simd_long_key_text].as_int64(),
                 std::int64_t{7});
        check_eq(key_root[std::string_view{long_key}].as_int64(),
                 std::int64_t{7});
        check_eq(key_root[od_simd_utf8_key_text].as_int64(),
                 std::int64_t{9});
        check(key_root.contains(std::string_view{utf8_key}),
              "long escaped key contains");
        const auto found =
            key_root.find(std::string_view{utf8_key});
        check(found.has_value(), "long escaped key find");
        if (found) {
          check_eq(found->as_int64(), std::int64_t{9});
        }
        std::string mismatch_key{long_key};
        mismatch_key.back() = 'Z';
        const value missing =
            key_root[std::string_view{mismatch_key}];
        check(!missing.valid(), "long key trailing mismatch rejected");
      }
    }};

// @test ondemand.lookup.cache_parity
[[maybe_unused]] static const registrar test_ondemand_lookup_cache_parity{
    "ondemand.lookup.cache_parity", [] {
      const std::string utf8_key = bytes({0x63, 0x61, 0x66, 0xC3, 0xA9});
      const std::string long_key(48U, 'k');
      std::string wide = "{";
      std::vector<std::pair<std::string, std::int64_t>> numeric_fields;
      const auto append_member = [&](std::string_view raw_key,
                                     std::string_view raw_value) {
        if (wide.size() > 1U) {
          wide.push_back(',');
        }
        wide.push_back('"');
        wide.append(raw_key);
        wide += "\":";
        wide.append(raw_value);
      };
      for (std::size_t index = 0; index < 64U; ++index) {
        if (index == 0U) {
          append_member("id", "7");
        } else if (index == 8U) {
          append_member("name", "\"wide\"");
        } else if (index == 15U) {
          append_member("esc\\u0061ped", "77");
          numeric_fields.emplace_back("escaped", 77);
        } else if (index == 22U) {
          append_member(utf8_key, "88");
          numeric_fields.emplace_back(utf8_key, 88);
        } else if (index == 33U) {
          append_member(long_key, "99");
          numeric_fields.emplace_back(long_key, 99);
        } else if (index == 45U) {
          append_member(
              "nested",
              "{\"a\":[1,2,{\"b\":3}],\"c\":{\"d\":4}}");
        } else {
          const std::string key = "f" + std::to_string(index);
          append_member(key, std::to_string(index * 3U));
          numeric_fields.emplace_back(
              key, static_cast<std::int64_t>(index * 3U));
        }
      }
      wide.push_back('}');
      const document doc = parse_doc(wide);
      const value root = doc.root();
      check_eq(*root["id"].get_int64(), std::int64_t{7});
      check_eq(*root["name"].get_string(), std::string_view{"wide"});
      check_eq(*root["escaped"].get_int64(), std::int64_t{77});
      check_eq(*root[std::string_view{utf8_key}].get_int64(),
               std::int64_t{88});
      check_eq(*root[std::string_view{long_key}].get_int64(),
               std::int64_t{99});
      check_eq(*root.at("/nested/a/2/b").get_int64(), std::int64_t{3});
      check_eq(*root["nested"].at("/c/d").get_int64(), std::int64_t{4});
      check_eq(*root["f63"].get_int64(), std::int64_t{189});
      check_eq(*root["f44"].get_int64(), std::int64_t{132});
      check_eq(*root["f46"].get_int64(), std::int64_t{138});
      for (const auto& [key, expected] : numeric_fields) {
        const std::string_view key_view = key;
        const value by_view = root[key_view];
        const std::optional<value> by_literal =
            root.find_field(std::string_view{key_view});
        const std::optional<value> by_unordered =
            root.find_field_unordered(std::string_view{key_view});
        check(by_view.valid(), "wide lookup operator[]");
        check(by_literal.has_value(), "wide lookup find_field");
        check(by_unordered.has_value(),
              "wide lookup find_field_unordered");
        check_eq(by_view.as_int64(), expected);
        if (by_literal) {
          check_eq(by_literal->as_int64(), expected);
          check_eq(by_literal->offset(), by_view.offset());
        }
        if (by_unordered) {
          check_eq(by_unordered->as_int64(), expected);
        }
        check(root.contains(key_view), "wide contains");
      }
      check(!root["missing"].valid(), "wide miss operator[]");
      check(!root.find_field("missing").has_value(),
            "wide miss find_field");
      check(!root.find_field_unordered("missing").has_value(),
            "wide miss find_field_unordered");
      check(!root.contains("missing"), "wide miss contains");
      check(!root.at("/missing").valid(), "wide miss pointer");
      check_eq(root.find_field("id")->as_int64(), std::int64_t{7});
      check_eq(root.find_field_unordered("id")->as_int64(),
               std::int64_t{7});

      for (int round = 0; round < 3; ++round) {
        for (const auto& [key, expected] : numeric_fields) {
          check_eq(root[std::string_view{key}].as_int64(), expected);
          check(!root["absent"].valid(), "repeated miss");
        }
        doc.root().reset();
        check_eq(root["id"].as_int64(), std::int64_t{7});
        check_eq(root["f47"].as_int64(), std::int64_t{141});
        check_eq(root.at("/nested/c/d").as_int64(), std::int64_t{4});
      }

      const std::string duplicate =
          "{\"dup\":1,\"x\":{\"y\":2},\"dup\":3,\"other\":4,\"dup\":5}";
      const document last = parse_doc(duplicate);
      check_eq(*last.root()["dup"].get_int64(), std::int64_t{5});
      check_eq(*last.root().find_field("dup")->get_int64(), std::int64_t{5});
      check_eq(*last.root().find_field_unordered("dup")->get_int64(),
               std::int64_t{5});
      check_eq(*last.root().find_field("other")->get_int64(),
               std::int64_t{4});
      check(!last.root().find_field("y").has_value(),
            "duplicate nested key not leaked");
      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first = reflect::json::ondemand::parse(duplicate, first_options);
      check(first.has_value(), "duplicate first_wins parse");
      if (first) {
        check_eq(*first->root()["dup"].get_int64(), std::int64_t{1});
        check_eq(*first->root().find_field("dup")->get_int64(),
                 std::int64_t{1});
      }
      const std::string escaped_duplicate = "{\"a\":1,\"\\u0061\":2}";
      const document escaped_last = parse_doc(escaped_duplicate);
      check_eq(*escaped_last.root()["a"].get_int64(), std::int64_t{2});
      auto escaped_first =
          reflect::json::ondemand::parse(escaped_duplicate, first_options);
      check(escaped_first.has_value(), "escaped duplicate first_wins parse");
      if (escaped_first) {
        check_eq(*escaped_first->root()["a"].get_int64(),
                 std::int64_t{1});
      }
      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto rejected = reflect::json::ondemand::parse(duplicate, reject_options);
      check(!rejected.has_value(), "duplicate reject parse fails");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::duplicate_key);
      }

      document moved_from = parse_doc(wide);
      check_eq(*moved_from.root()["f47"].get_int64(), std::int64_t{141});
      document moved_to = std::move(moved_from);
      check_eq(*moved_to.root()["f47"].get_int64(), std::int64_t{141});
      check_eq(*moved_to.root()["id"].get_int64(), std::int64_t{7});
      check(!moved_to.root()["missing"].valid(), "moved miss");
      auto owned = reflect::json::ondemand::parse_owning(wide);
      check(owned.has_value(), "owned wide parse");
      if (owned) {
        check_eq(*owned->find_field("id")->get_int64(), std::int64_t{7});
        check_eq(*owned->root()[std::string_view{long_key}].get_int64(),
                 std::int64_t{99});
        check(!owned->find_field("missing").has_value(), "owned miss");
      }

      std::string deep;
      for (int level = 0; level < 128; ++level) {
        deep += "{\"n\":";
      }
      deep += "{\"v\":321,\"w\":\"deep\"}";
      for (int level = 0; level < 128; ++level) {
        deep.push_back('}');
      }
      const document deep_doc = parse_doc(deep);
      value current = deep_doc.root();
      for (int level = 0; level < 128; ++level) {
        const auto next = current.find_field("n");
        check(next.has_value(), "deep lookup step");
        if (!next) {
          break;
        }
        current = *next;
      }
      check_eq(*current["v"].get_int64(), std::int64_t{321});
      check_eq(*current["w"].get_string(), std::string_view{"deep"});
      check(!current["missing"].valid(), "deep miss");

      auto malformed = reflect::json::ondemand::parse("{\"a\":1,");
      check(!malformed.has_value(), "malformed lookup input rejected");
      if (!malformed) {
        check_eq(malformed.error().code, error_code::unexpected_eof);
      }
    }};

// @test ondemand.positional.cache_parity
[[maybe_unused]] static const registrar test_ondemand_positional_cache_parity{
    "ondemand.positional.cache_parity", [] {
      const std::string input =
          "[0,[10,11,{\"deep\":12}],{\"a\":1,\"b\":[2,3]},\"s\","
          "[4,[5,6]],99,{\"k\":7},8,9]";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{9});
      check_eq(*root[0].get_int64(), std::int64_t{0});
      check_eq(*root[1][0].get_int64(), std::int64_t{10});
      check_eq(*root[1][1].get_int64(), std::int64_t{11});
      check_eq(*root[1][2]["deep"].get_int64(), std::int64_t{12});
      check_eq(*root[2]["a"].get_int64(), std::int64_t{1});
      check_eq(*root[2]["b"][0].get_int64(), std::int64_t{2});
      check_eq(*root[2]["b"][1].get_int64(), std::int64_t{3});
      check_eq(*root[3].get_string(), std::string_view{"s"});
      check_eq(*root[4][0].get_int64(), std::int64_t{4});
      check_eq(*root[4][1][0].get_int64(), std::int64_t{5});
      check_eq(*root[4][1][1].get_int64(), std::int64_t{6});
      check_eq(*root[5].get_int64(), std::int64_t{99});
      check_eq(*root[6]["k"].get_int64(), std::int64_t{7});
      check_eq(*root[7].get_int64(), std::int64_t{8});
      check_eq(*root[8].get_int64(), std::int64_t{9});
      check_eq(*root.at("/1/2/deep").get_int64(), std::int64_t{12});
      check_eq(*root.at("/5").get_int64(), std::int64_t{99});
      check(!root.at("/9").valid(), "pointer out of range");
      check(!root.at("/01").valid(), "pointer leading zero");
      check(!root[9].valid(), "index out of range");
      check(!root[std::size_t{1000}].valid(), "large index out of range");

      std::vector<std::uint64_t> expected;
      for (const value child : root.elements()) {
        expected.push_back(
            child.size() == 0U
                ? static_cast<std::uint64_t>(child.as_int64())
                : static_cast<std::uint64_t>(child.size()));
      }
      for (int round = 0; round < 3; ++round) {
        for (std::size_t index = 0; index < expected.size(); ++index) {
          const value child = root[index];
          const std::uint64_t actual =
              child.size() == 0U
                  ? static_cast<std::uint64_t>(child.as_int64())
                  : static_cast<std::uint64_t>(child.size());
          check_eq(actual, expected[index]);
        }
        for (std::size_t index = expected.size(); index > 0; --index) {
          const value child = root[index - 1U];
          const std::uint64_t actual =
              child.size() == 0U
                  ? static_cast<std::uint64_t>(child.as_int64())
                  : static_cast<std::uint64_t>(child.size());
          check_eq(actual, expected[index - 1U]);
        }
        check_eq(*root[5].get_int64(), std::int64_t{99});
        doc.root().reset();
        check_eq(*root[0].get_int64(), std::int64_t{0});
      }

      const std::string object_input =
          "{\"x\":[1,2],\"y\":{\"z\":3},\"w\":4,\"keep\":5}";
      const document object_doc = parse_doc(object_input);
      const value object = object_doc.root();
      check_eq(object.key_at(0), std::string_view{"x"});
      check_eq(object.key_at(1), std::string_view{"y"});
      check_eq(object.key_at(2), std::string_view{"w"});
      check_eq(object.key_at(3), std::string_view{"keep"});
      check_eq(object.key_at(4), std::string_view{});
      check_eq(object.key_at(0), std::string_view{"x"});
      for (int round = 0; round < 3; ++round) {
        for (std::size_t index = 0; index < 4U; ++index) {
          check(object.key_at(index).size() > 0U, "key_at non-empty");
        }
        for (std::size_t index = 4U; index > 0; --index) {
          check(object.key_at(index - 1U).size() > 0U,
                "reverse key_at non-empty");
        }
        check_eq(object.key_at(3), std::string_view{"keep"});
      }
      check_eq(*object["keep"].get_int64(), std::int64_t{5});
      check_eq(*object["y"]["z"].get_int64(), std::int64_t{3});

      std::string deep;
      deep.reserve(256);
      for (int level = 0; level < 100; ++level) {
        deep.push_back('[');
      }
      deep.push_back('1');
      for (int level = 0; level < 100; ++level) {
        deep.push_back(']');
      }
      const document deep_doc = parse_doc(deep);
      value nested = deep_doc.root();
      for (int level = 0; level < 100; ++level) {
        check(nested.is_array(), "deep positional array");
        nested = nested[0];
      }
      check_eq(*nested.get_int64(), std::int64_t{1});
      value nested_again = deep_doc.root();
      for (int level = 0; level < 100; ++level) {
        nested_again = nested_again[0];
      }
      check_eq(*nested_again.get_int64(), std::int64_t{1});

      const std::string malformed_inputs[] = {
          "[1,2", "[1,2,]", "[1 2]", "{\"a\":[1,}"};
      for (const std::string& malformed : malformed_inputs) {
        auto parsed = reflect::json::ondemand::parse(malformed);
        check(!parsed.has_value(), "malformed positional input rejected");
      }
      const document empty_array = parse_doc("[]");
      check(!empty_array.root()[0].valid(), "empty array index invalid");
      check_eq(empty_array.root().size(), std::size_t{0});
    }};


// @test ondemand.positional.at_rewind_parity
[[maybe_unused]] static const registrar test_ondemand_positional_at_rewind_parity{
    "ondemand.positional.at_rewind_parity", [] {
      const std::string input =
          "[0,[10,11,{\"deep\":12}],{\"a\":1,\"b\":[2,3]},\"s\","
          "[4,[5,6]],99,{\"k\":7},8,9,10,11,[12,13]]";
      const document doc = parse_doc(input);
      const value root = doc.root();
      const auto array_result = doc.get_array();
      check(array_result.has_value(), "document array view");
      if (!array_result) {
        return;
      }
      const auto array = *array_result;
      const std::size_t count = array.count_elements();
      check_eq(count, root.size());
      check_eq(count, std::size_t{12});

      // Repeated rewind plus document.at, value.at, and array.at must match
      // operator[] in forward and reverse order across cached positions.
      for (int round = 0; round < 4; ++round) {
        for (int direction = 0; direction < 2; ++direction) {
          doc.rewind();
          for (std::size_t step = 0; step < count; ++step) {
            const std::size_t index =
                direction == 0 ? step : count - 1U - step;
            const value via_doc = doc.at(index);
            const value via_value = root.at(index);
            const value via_array = array.at(index);
            const value via_subscript = root[index];
            check_eq(via_doc.valid(), via_subscript.valid());
            check_eq(via_value.valid(), via_subscript.valid());
            check_eq(via_array.valid(), via_subscript.valid());
            if (!via_subscript.valid()) {
              continue;
            }
            check_eq(via_doc.offset(), via_subscript.offset());
            check_eq(via_value.offset(), via_subscript.offset());
            check_eq(via_array.offset(), via_subscript.offset());
            check_eq(via_doc.type(), via_subscript.type());
            check_eq(via_doc.current_depth(), via_subscript.current_depth());
            check_eq(via_doc.size(), via_subscript.size());
            if (via_subscript.is_int64()) {
              check_eq(via_doc.as_int64(), via_subscript.as_int64());
            }
          }
        }
      }
      check_eq(*doc.at(1).at(2)["deep"].get_int64(), std::int64_t{12});
      check_eq(*root.at(1).at(2)["deep"].get_int64(), std::int64_t{12});
      check_eq(*array.at(2)["b"].at(1).get_int64(), std::int64_t{3});
      const auto nested_array_result = doc.at(1).get_array();
      check(nested_array_result.has_value(), "nested array view");
      if (nested_array_result) {
        const auto nested_array = *nested_array_result;
        check_eq(*nested_array.at(2)["deep"].get_int64(), std::int64_t{12});
        check(!nested_array.at(3).valid(), "nested array at out of range");
        check(!nested_array.at(std::size_t{1000}).valid(),
              "nested array at large out of range");
      }

      // Bounds, type, pointer overload, and integral conversion semantics.
      doc.rewind();
      check(!doc.at(count).valid(), "document at out of range");
      check(!array.at(count).valid(), "array at out of range");
      check(!doc.at(std::size_t{1000}).valid(), "document at large index");
      check(!root.at(std::size_t{1000}).valid(), "value at large index");
      check(!doc.at(-1).valid(), "negative document index");
      check(!root.at(-1).valid(), "negative value index");
      for (int round = 0; round < 3; ++round) {
        doc.rewind();
        check(!doc.at(count + 4U).valid(), "repeated out of range");
        check(!array.at(count + 4U).valid(), "repeated array out of range");
      }
      check_eq(*doc.at(std::string_view{"/1/2/deep"}).get_int64(),
               std::int64_t{12});
      check_eq(*doc.at("/5").get_int64(), std::int64_t{99});
      check(!doc.at("/99").valid(), "document pointer out of range");
      check(doc.at(std::string_view{}).valid(), "empty pointer root");

      const document object_doc = parse_doc("{\"a\":1}");
      const value object_root = object_doc.root();
      object_doc.rewind();
      check(!object_doc.at(0).valid(), "document at on object root");
      check(!object_root.at(0).valid(), "value at on object");
      check_eq(*object_doc.at("/a").get_int64(), std::int64_t{1});
      const document scalar_doc = parse_doc("42");
      scalar_doc.rewind();
      check(!scalar_doc.at(0).valid(), "document at on scalar root");
      check(!scalar_doc.root().at(0).valid(), "value at on scalar");
      const auto scalar_view = scalar_doc.root().elements();
      check(scalar_view.empty(), "scalar elements view empty");
      check(!scalar_view.at(0).valid(), "empty elements view at");
      const document empty_doc = parse_doc("[]");
      empty_doc.rewind();
      check(!empty_doc.at(0).valid(), "empty array document at");
      check(!empty_doc.root().elements().at(0).valid(),
            "empty array view at");
      document invalid_doc;
      invalid_doc.rewind();
      check(!invalid_doc.at(0).valid(), "invalid document at");
      check(!invalid_doc.root().elements().at(0).valid(),
            "invalid document array view at");

      auto owned = reflect::json::ondemand::parse_owning(input);
      check(owned.has_value(), "owning positional parse");
      if (owned) {
        owned->rewind();
        check_eq(*owned->at(5).get_int64(), std::int64_t{99});
        check_eq(*owned->at(1).at(2)["deep"].get_int64(),
                 std::int64_t{12});
        const auto owned_array_result = owned->get_array();
        check(owned_array_result.has_value(), "owning array view");
        if (owned_array_result) {
          check_eq(owned_array_result->count_elements(), count);
          check_eq(*owned_array_result->at(11).at(1).get_int64(),
                   std::int64_t{13});
          check(!owned_array_result->at(count).valid(),
                "owning array at out of range");
        }
        check(!owned->at(count).valid(), "owning document at out of range");
      }

      std::string deep;
      deep.reserve(256);
      for (int level = 0; level < 128; ++level) {
        deep.push_back('[');
      }
      deep.push_back('7');
      for (int level = 0; level < 128; ++level) {
        deep.push_back(']');
      }
      const document deep_doc = parse_doc(deep);
      for (int round = 0; round < 3; ++round) {
        deep_doc.rewind();
        value nested = deep_doc.at(0);
        int descended = 0;
        while (nested.is_array()) {
          const auto view = *nested.get_array();
          check_eq(view.size(), std::size_t{1});
          nested = view.at(0);
          ++descended;
        }
        check_eq(descended, 127);
        check_eq(*nested.get_int64(), std::int64_t{7});
        check_eq(nested.current_depth(), std::size_t{128});
      }

      const std::string malformed_inputs[] = {
          "[1,2", "[1,2,]", "[1 2]", "[1,,2]", "{\"a\":[1,}"};
      for (const std::string& malformed : malformed_inputs) {
        auto parsed = reflect::json::ondemand::parse(malformed);
        check(!parsed.has_value(), "malformed at/rewind input rejected");
      }
    }};


// @test ondemand.audit.cache_and_direct_parity
[[maybe_unused]] static const registrar test_ondemand_audit_cache_and_direct_parity{
    "ondemand.audit.cache_and_direct_parity", [] {
      const std::string nul_key{"a\0b", 3};
      const std::string utf8_key = bytes({0x63, 0x61, 0x66, 0xC3, 0xA9});
      const std::string wide =
          "{\"id\":7,\"name\":\"wide\",\"dup\":1,\"dup\":2,"
          "\"esc\\u0061ped\":77,\"" + utf8_key + "\":88,"
          "\"a\\u0000b\":99,\"abcdefghi\":100,\"\":101,"
          "\"nested\":{\"x\":1,\"y\":[2,3]},\"tail\":102}";
      auto linear_lookup = [](const value& root, std::string_view key,
                              bool first_wins) -> std::optional<value> {
        std::optional<value> found;
        for (const auto item : root.items()) {
          if (item.key != key) {
            continue;
          }
          if (first_wins) {
            return item.value;
          }
          found = item.value;
        }
        return found;
      };
      auto check_wide = [&](const document& doc, bool first_wins) {
        const value root = doc.root();
        const std::string_view keys[] = {
            std::string_view{"id"}, std::string_view{"name"},
            std::string_view{"dup"}, std::string_view{"escaped"},
            std::string_view{utf8_key}, std::string_view{nul_key},
            std::string_view{"abcdefghi"}, std::string_view{},
            std::string_view{"nested"}, std::string_view{"tail"},
            std::string_view{"missing"}, std::string_view{"esc\\u0061ped"}};
        for (const std::string_view key : keys) {
          const value actual = root[key];
          const auto expected = linear_lookup(root, key, first_wins);
          check_eq(actual.valid(), expected.has_value());
          if (actual.valid() && expected) {
            check_eq(actual.offset(), expected->offset());
            check_eq(actual.type(), expected->type());
            if (actual.is_int64()) {
              check_eq(actual.as_int64(), expected->as_int64());
            }
          }
          const auto found = root.find(key);
          check_eq(found.has_value(), expected.has_value());
        }
        if (first_wins) {
          check_eq(root["dup"].as_int64(), std::int64_t{1});
        } else {
          check_eq(root["dup"].as_int64(), std::int64_t{2});
        }
        check_eq(root["escaped"].as_int64(), std::int64_t{77});
        check_eq(root[std::string_view{utf8_key}].as_int64(), std::int64_t{88});
        check_eq(root[std::string_view{nul_key}].as_int64(), std::int64_t{99});
        check_eq(root["abcdefghi"].as_int64(), std::int64_t{100});
        check_eq(root[""].as_int64(), std::int64_t{101});
        check_eq(root["nested"]["x"].as_int64(), std::int64_t{1});
        check_eq(root["nested"]["y"][1].as_int64(), std::int64_t{3});
        check(!root["missing"].valid(), "wide miss cached");
      };
      check_wide(parse_doc(wide), false);
      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first_doc = reflect::json::ondemand::parse(wide, first_options);
      check(first_doc.has_value(), "wide first_wins parse");
      if (first_doc) {
        check_wide(*first_doc, true);
      }

      // Force lookup cache slot rotation with five wide child objects.
      std::string nested_wide = "{";
      for (int object = 0; object < 5; ++object) {
        if (object != 0) {
          nested_wide.push_back(',');
        }
        nested_wide += "\"o" + std::to_string(object) + "\":{";
        for (int member = 0; member < 9; ++member) {
          if (member != 0) {
            nested_wide.push_back(',');
          }
          nested_wide += "\"k" + std::to_string(member) + "\":";
          nested_wide += std::to_string(object * 10 + member);
        }
        nested_wide.push_back('}');
      }
      nested_wide.push_back('}');
      document nested_doc = parse_doc(nested_wide);
      const value nested_root = nested_doc.root();
      for (int round = 0; round < 4; ++round) {
        for (int object = 0; object < 5; ++object) {
          const value child = nested_root["o" + std::to_string(object)];
          check(child.valid(), "wide child lookup");
          for (int member = 0; member < 9; ++member) {
            const value actual =
                child["k" + std::to_string(member)];
            check_eq(actual.as_int64(),
                     static_cast<std::int64_t>(object * 10 + member));
          }
          check(!child["missing"].valid(), "wide child miss");
        }
      }
      document nested_moved = std::move(nested_doc);
      check_eq(nested_moved.root()["o3"]["k7"].as_int64(),
               std::int64_t{37});
      const value moved_child = nested_moved.root()["o4"];
      check_eq(moved_child["k8"].as_int64(), std::int64_t{48});

      // Positional cache parity across array/object children and rotation.
      const document positional = parse_doc(
          "[0,[10,20,30],[40,[50,60]],{\"a\":1,\"b\":[2,3]},99,8,7,6,5,4]");
      const value pos_root = positional.root();
      for (int round = 0; round < 4; ++round) {
        check_eq(pos_root[std::size_t{9}].as_int64(), std::int64_t{4});
        check_eq(pos_root[std::size_t{1}][std::size_t{2}].as_int64(),
                 std::int64_t{30});
        check_eq(pos_root[std::size_t{2}][std::size_t{1}]
                     [std::size_t{0}].as_int64(),
                 std::int64_t{50});
        check_eq(pos_root[std::size_t{3}]["b"][std::size_t{1}].as_int64(),
                 std::int64_t{3});
        check_eq(pos_root[std::size_t{0}].as_int64(), std::int64_t{0});
        check_eq(pos_root[std::size_t{8}].as_int64(), std::int64_t{5});
        check(!pos_root[std::size_t{10}].valid(), "positional miss");
      }
      const std::string keyed =
          "{\"x\":[1,2],\"y\":{\"z\":3},\"esc\\u0061ped\":4,\"w\":5}";
      const document keyed_doc = parse_doc(keyed);
      const value keyed_root = keyed_doc.root();
      check_eq(keyed_root.key_at(0), std::string_view{"x"});
      check_eq(keyed_root.key_at(1), std::string_view{"y"});
      check_eq(keyed_root.key_at(2), std::string_view{"escaped"});
      check_eq(keyed_root.key_at(3), std::string_view{"w"});
      check_eq(keyed_root.key_at(4), std::string_view{});
      check_eq(keyed_root.key_at(1), std::string_view{"y"});

      // Direct reader vs tape reader on long, UTF-8, escaped, and invalid strings.
      auto fingerprint = [](const error& problem) {
        return std::to_string(problem.offset) + ":" +
               std::to_string(static_cast<int>(problem.code)) + ":" +
               problem.message + ":" + problem.path;
      };
      auto check_text = [&](std::string_view input, bool validate_utf8) {
        reflect::engine::format::parse_options options;
        options.validate_utf8 = validate_utf8;
        auto direct = reflect::json::ondemand::parse<od_text_record_t>(
            input, options);
        auto parsed = reflect::json::ondemand::parse(input, options);
        if (!parsed) {
          check(!direct.has_value(), "direct rejects same as document parse");
          if (!direct) {
            check_eq(fingerprint(direct.error()), fingerprint(parsed.error()));
          }
          return;
        }
        auto generic = parsed->root().get<od_text_record_t>();
        check_eq(direct.has_value(), generic.has_value());
        if (direct && generic) {
          check_eq(direct->text, generic->text);
          check_eq(direct->code, generic->code);
        } else if (!direct && !generic) {
          check_eq(fingerprint(direct.error()), fingerprint(generic.error()));
        }
      };
      for (const std::size_t length :
           {std::size_t{0}, std::size_t{1}, std::size_t{7},
            std::size_t{8}, std::size_t{55}, std::size_t{56},
            std::size_t{63}, std::size_t{64}, std::size_t{65},
            std::size_t{119}, std::size_t{120}, std::size_t{121},
            std::size_t{127}, std::size_t{128}, std::size_t{129},
            std::size_t{200}}) {
        const std::string text(length, static_cast<char>('a' + length % 26U));
        check_text("{\"text\":\"" + text + "\",\"code\":3}", true);
      }
      const std::string utf8_sequences[] = {
          bytes({0xC3, 0xA9}), bytes({0xE2, 0x82, 0xAC}),
          bytes({0xF0, 0x9F, 0x98, 0x80})};
      for (const std::size_t prefix :
           {std::size_t{0}, std::size_t{1}, std::size_t{60},
            std::size_t{63}, std::size_t{64}, std::size_t{65},
            std::size_t{127}, std::size_t{128}}) {
        for (const std::string& sequence : utf8_sequences) {
          std::string text(prefix, 'a');
          text += sequence;
          text.append(70U, 'b');
          check_text("{\"text\":\"" + text + "\",\"code\":4}", true);
        }
      }
      const std::string invalid_sequences[] = {
          bytes({0xC0, 0x80}), bytes({0x80}), bytes({0xE2, 0x82}),
          bytes({0xED, 0xA0, 0x80}), bytes({0xF4, 0x90, 0x80, 0x80}),
          bytes({0xC2})};
      for (const std::size_t prefix :
           {std::size_t{0}, std::size_t{63}, std::size_t{64},
            std::size_t{127}, std::size_t{128}}) {
        for (const std::string& sequence : invalid_sequences) {
          std::string text(prefix, 'a');
          text += sequence;
          text.append(70U, 'b');
          const std::string input =
              "{\"text\":\"" + text + "\",\"code\":5}";
          check_text(input, true);
          check_text(input, false);
        }
      }
      check_text(R"({"text":"line\nnext\u0041","code":6})", true);

      // Direct reader vs tape reader on floating-point boundary lexemes.
      auto check_double = [&](std::string_view lexeme) {
        const std::string input =
            "{\"first\":1,\"second\":\"\",\"third\":false,\"fourth\":" +
            std::string{lexeme} + "}";
        auto direct =
            reflect::json::ondemand::parse<od_order_record_t>(input);
        auto parsed = reflect::json::ondemand::parse(input);
        if (!parsed) {
          check(!direct.has_value(), "direct double rejects invalid");
          if (!direct) {
            check_eq(fingerprint(direct.error()), fingerprint(parsed.error()));
          }
          return;
        }
        auto generic = parsed->root().get<od_order_record_t>();
        check_eq(direct.has_value(), generic.has_value());
        if (direct && generic) {
          check_eq(std::bit_cast<std::uint64_t>(direct->fourth),
                   std::bit_cast<std::uint64_t>(generic->fourth));
        } else if (!direct && !generic) {
          check_eq(fingerprint(direct.error()), fingerprint(generic.error()));
        }
      };
      for (const std::string_view lexeme : {
               "0", "-0", "0.00", "-0.00", "1.5", "-1.25e2", "1e22",
               "1e23", "1e-22", "1e-23", "5e-324", "1e-400", "-1e-400",
               "1e400", "1.7976931348623157e308", "2.2250738585072014e-308",
               "123456789012345.0", "999999999999999e-300", "0e999999"}) {
        check_double(lexeme);
      }
    }};

template <int Depth>
struct od_deep_node_t {
  od_deep_node_t<Depth - 1> inner;
};

template <>
struct od_deep_node_t<0> {
  int leaf = 0;
};

template <int Depth>
auto reflect_fields(const od_deep_node_t<Depth>&) {
  if constexpr (Depth == 0) {
    return std::tuple{field{"leaf", &od_deep_node_t<0>::leaf}};
  } else {
    return std::tuple{field{"inner", &od_deep_node_t<Depth>::inner}};
  }
}

template <int Depth>
struct od_deep_pair_t {
  od_deep_pair_t<Depth - 1> inner;
};

template <>
struct od_deep_pair_t<0> {
  int first = 0;
  int second = 0;
};

template <int Depth>
auto reflect_fields(const od_deep_pair_t<Depth>&) {
  if constexpr (Depth == 0) {
    return std::tuple{
        field{"first", &od_deep_pair_t<0>::first},
        field{"second", &od_deep_pair_t<0>::second},
    };
  } else {
    return std::tuple{field{"inner", &od_deep_pair_t<Depth>::inner}};
  }
}

template <int Depth>
const od_deep_pair_t<0>& od_deep_pair_leaf(
    const od_deep_pair_t<Depth>& node) {
  if constexpr (Depth == 0) {
    return node;
  } else {
    return od_deep_pair_leaf(node.inner);
  }
}

std::string od_nest_inner(std::string_view leaf, int depth) {
  std::string text{leaf};
  for (int level = 0; level < depth; ++level) {
    text = "{\"inner\":" + text + "}";
  }
  return text;
}

std::string od_repeat_inner_path(int depth, std::string_view leaf) {
  std::string path;
  for (int level = 0; level < depth; ++level) {
    path += "/inner";
  }
  path += leaf;
  return path;
}

std::string od_repeat_inner_message(int depth, std::string_view leaf) {
  std::string message;
  for (int level = 0; level < depth; ++level) {
    message += "field 'inner': ";
  }
  message += leaf;
  return message;
}

// @test ondemand.deep_typed_error_budget
[[maybe_unused]] static const registrar test_ondemand_deep_typed_error_budget{
    "ondemand.deep_typed_error_budget", [] {
      constexpr int depth = 40;
      constexpr std::string_view prefix = "{\"inner\":";
      const std::string input = od_nest_inner("{}", depth);
      const std::size_t leaf_offset =
          static_cast<std::size_t>(depth) * prefix.size();
      const std::string expected_path = od_repeat_inner_path(depth, "/leaf");
      const std::string expected_message =
          od_repeat_inner_message(depth, "missing field 'leaf'");

      const auto started = std::chrono::steady_clock::now();
      auto parsed =
          reflect::json::ondemand::parse<od_deep_node_t<depth>>(input);
      const double elapsed_ms =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - started)
              .count();
      check(!parsed.has_value(), "deep missing leaf rejected");
      if (!parsed) {
        check_eq(parsed.error().code, error_code::missing_field);
        check_eq(parsed.error().offset, leaf_offset);
        check_eq(parsed.error().path, expected_path);
        check_eq(parsed.error().message, expected_message);
        check_eq(parsed.error().line, std::uint32_t{1});
        check_eq(parsed.error().column,
                 static_cast<std::uint32_t>(leaf_offset + 1));
      }
      check(elapsed_ms < 5000.0,
            "deep on-demand parse within budget: " +
                std::to_string(elapsed_ms) + " ms");

      auto document = reflect::json::ondemand::parse(input);
      check(document.has_value(), "deep malformed document parses");
      if (document) {
        const auto value_started = std::chrono::steady_clock::now();
        auto extracted = document->root().get<od_deep_node_t<depth>>();
        const double value_elapsed_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - value_started)
                .count();
        check(!extracted.has_value(), "deep value extraction rejected");
        if (!extracted) {
          check_eq(extracted.error().code, error_code::missing_field);
          check_eq(extracted.error().offset, leaf_offset);
          check_eq(extracted.error().path, expected_path);
          check_eq(extracted.error().message, expected_message);
        }
        check(value_elapsed_ms < 5000.0,
              "deep value extraction within budget: " +
                  std::to_string(value_elapsed_ms) + " ms");
      }

      const std::string vector_input = "[" + input + "]";
      const auto vector_started = std::chrono::steady_clock::now();
      auto vector_parsed = reflect::json::ondemand::parse<
          std::vector<od_deep_node_t<depth>>>(vector_input);
      const double vector_elapsed_ms =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - vector_started)
              .count();
      check(!vector_parsed.has_value(), "deep vector element rejected");
      if (!vector_parsed) {
        check_eq(vector_parsed.error().code, error_code::missing_field);
        check_eq(vector_parsed.error().offset, leaf_offset + 1);
        check_eq(vector_parsed.error().path, "/0" + expected_path);
        check_eq(vector_parsed.error().message, expected_message);
      }
      check(vector_elapsed_ms < 5000.0,
            "deep vector parse within budget: " +
                std::to_string(vector_elapsed_ms) + " ms");
    }};

// @test ondemand.deep_typed_error_precedence
[[maybe_unused]] static const registrar test_ondemand_deep_typed_error_precedence{
    "ondemand.deep_typed_error_precedence", [] {
      constexpr int depth = 24;
      constexpr std::string_view prefix = "{\"inner\":";
      const std::size_t leaf_offset =
          static_cast<std::size_t>(depth) * prefix.size();
      const std::string path_first =
          od_repeat_inner_path(depth, "/first");
      const std::string missing_first_message =
          od_repeat_inner_message(depth, "missing field 'first'");
      const std::string type_first_message =
          od_repeat_inner_message(depth, "field 'first': expected integer");

      const std::string missing_first =
          od_nest_inner(R"({"second":"bad"})", depth);
      auto missing = reflect::json::ondemand::parse<
          od_deep_pair_t<depth>>(missing_first);
      check(!missing.has_value(), "descriptor-order missing field wins");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_field);
        check_eq(missing.error().offset, leaf_offset);
        check_eq(missing.error().path, path_first);
        check_eq(missing.error().message, missing_first_message);
      }

      const std::string reversed_errors =
          od_nest_inner(R"({"second":"bad","first":"worse"})", depth);
      auto reversed =
          reflect::json::ondemand::parse<od_deep_pair_t<depth>>(
              reversed_errors);
      check(!reversed.has_value(),
            "descriptor-order error wins over JSON member order");
      if (!reversed) {
        check_eq(reversed.error().code, error_code::type_mismatch);
        check_eq(reversed.error().offset,
                 reversed_errors.find("\"worse\""));
        check_eq(reversed.error().path, path_first);
        check_eq(reversed.error().message, type_first_message);
      }

      const std::string last_good =
          od_nest_inner(R"({"first":"bad","second":1,"first":7})", depth);
      auto last_ok =
          reflect::json::ondemand::parse<od_deep_pair_t<depth>>(last_good);
      check(last_ok.has_value(), "last-wins deep duplicate succeeds");
      if (last_ok) {
        const auto& leaf = od_deep_pair_leaf(*last_ok);
        check_eq(leaf.first, 7);
        check_eq(leaf.second, 1);
      }

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      const std::string first_bad =
          od_nest_inner(R"({"first":"bad","second":1,"first":7})", depth);
      auto first_fail = reflect::json::ondemand::parse<
          od_deep_pair_t<depth>>(first_bad, first_options);
      check(!first_fail.has_value(), "first-wins deep duplicate keeps bad");
      if (!first_fail) {
        check_eq(first_fail.error().code, error_code::type_mismatch);
        check_eq(first_fail.error().offset, first_bad.find("\"bad\""));
        check_eq(first_fail.error().path, path_first);
        check_eq(first_fail.error().message, type_first_message);
      }

      const std::string last_bad =
          od_nest_inner(R"({"first":7,"second":1,"first":"bad"})", depth);
      auto last_fail = reflect::json::ondemand::parse<
          od_deep_pair_t<depth>>(last_bad);
      check(!last_fail.has_value(), "last-wins deep duplicate keeps bad");
      if (!last_fail) {
        check_eq(last_fail.error().code, error_code::type_mismatch);
        check_eq(last_fail.error().offset, last_bad.find("\"bad\""));
        check_eq(last_fail.error().path, path_first);
        check_eq(last_fail.error().message, type_first_message);
      }

      const std::string first_good =
          od_nest_inner(R"({"first":7,"second":1,"first":"bad"})", depth);
      auto first_ok = reflect::json::ondemand::parse<
          od_deep_pair_t<depth>>(first_good, first_options);
      check(first_ok.has_value(), "first-wins deep duplicate succeeds");
      if (first_ok) {
        const auto& leaf = od_deep_pair_leaf(*first_ok);
        check_eq(leaf.first, 7);
        check_eq(leaf.second, 1);
      }
    }};

// @test ondemand.cache.concurrent_const_reads
[[maybe_unused]] static const registrar
    test_ondemand_cache_concurrent_const_reads{
    "ondemand.cache.concurrent_const_reads", [] {
      constexpr std::size_t worker_count = 4U;
      constexpr std::size_t round_count = 6U;
      constexpr std::size_t wide_count = 6U;
      constexpr std::size_t array_count = 6U;
      constexpr std::size_t field_count = 12U;
      constexpr std::size_t array_length = 16U;

      std::string input =
          "{\"id\":7,\"esc\\u0061ped\":77,"
          "\"text\":\"line\\nnext\\u0041\",\"dup\":1";
      for (std::size_t object = 0; object < wide_count; ++object) {
        input += ",\"o" + std::to_string(object) + "\":{";
        input += "\"id\":" + std::to_string(object * 100U + 1U);
        input += ",\"name\":\"obj-" + std::to_string(object) + "\"";
        input += ",\"esc\\u0061ped\":" +
                 std::to_string(object * 100U + 2U);
        input += ",\"text\":\"line\\n" + std::to_string(object) +
                 "\\u0041\"";
        for (std::size_t field = 0; field < field_count; ++field) {
          input += ",\"k" + std::to_string(field) + "\":" +
                   std::to_string(object * 1000U + field);
        }
        input += ",\"dup\":" + std::to_string(object * 100U + 3U);
        input += ",\"dup\":" + std::to_string(object * 100U + 4U);
        input.push_back('}');
      }
      for (std::size_t array = 0; array < array_count; ++array) {
        input += ",\"a" + std::to_string(array) + "\":[";
        for (std::size_t index = 0; index < array_length; ++index) {
          if (index != 0U) {
            input.push_back(',');
          }
          input += std::to_string(array * 100U + index);
        }
        input.push_back(']');
      }
      input += ",\"dup\":2}";

      for (std::size_t round = 0; round < round_count; ++round) {
        const bool first_wins = (round % 2U) != 0U;
        reflect::engine::format::parse_options options;
        options.duplicates =
            first_wins
                ? reflect::engine::format::duplicate_keys::first_wins
                : reflect::engine::format::duplicate_keys::last_wins;
        auto parsed = reflect::json::ondemand::parse(input, options);
        check(parsed.has_value(), "concurrent cache parse");
        if (!parsed) {
          return;
        }
        const document& doc = *parsed;
        const std::int64_t root_dup = first_wins ? 1 : 2;
        std::atomic<std::size_t> ready{0};
        std::atomic<bool> start{false};
        std::atomic<std::size_t> failures{0};
        auto expect = [&failures](bool condition) {
          if (!condition) {
            failures.fetch_add(1U, std::memory_order_relaxed);
          }
        };
        std::vector<std::thread> workers;
        workers.reserve(worker_count);
        for (std::size_t worker = 0; worker < worker_count; ++worker) {
          workers.emplace_back([&, worker] {
            ready.fetch_add(1U, std::memory_order_release);
            while (!start.load(std::memory_order_acquire)) {
              std::this_thread::yield();
            }
            const value root = doc.root();
            const auto root_id = doc.find_field("id");
            expect(root_id.has_value() && root_id->as_int64() == 7);
            const auto root_text =
                doc.find_field_unordered("text");
            expect(root_text.has_value());
            if (root_text) {
              expect(root_text->as_string() ==
                     std::string_view{"line\nnextA"});
            }
            expect(doc[std::string_view{"escaped"}].as_int64() == 77);
            expect(root["id"].as_int64() == 7);
            expect(root[std::string_view{"dup"}].as_int64() ==
                   root_dup);
            expect(root.key_at(1) == std::string_view{"escaped"});
            expect(root.key_at(16) == std::string_view{"dup"});
            expect(!root["missing"].valid());
            expect(!root.find_field("missing").has_value());
            expect(!root.find_field_unordered("missing").has_value());
            const auto typed_id = doc.get<std::int64_t>("id");
            expect(typed_id.has_value() && *typed_id == 7);

            for (std::size_t step = 0; step < wide_count; ++step) {
              const std::size_t object =
                  (step + worker) % wide_count;
              const std::string key = "o" + std::to_string(object);
              const value obj = root[std::string_view{key}];
              expect(obj.valid());
              if (!obj.valid()) {
                continue;
              }
              expect(obj["id"].as_int64() ==
                     static_cast<std::int64_t>(object * 100U + 1U));
              expect(obj["name"].as_string() ==
                     std::string_view{"obj-" +
                                      std::to_string(object)});
              expect(obj["escaped"].as_int64() ==
                     static_cast<std::int64_t>(object * 100U + 2U));
              expect(obj["text"].as_string() ==
                     std::string_view{"line\n" +
                                      std::to_string(object) + "A"});
              expect(obj["dup"].as_int64() ==
                     static_cast<std::int64_t>(
                         object * 100U + (first_wins ? 3U : 4U)));
              const std::size_t field =
                  (worker + step) % field_count;
              const std::string field_key =
                  "k" + std::to_string(field);
              const auto found = obj.find_field(field_key);
              expect(found.has_value());
              if (found) {
                expect(found->as_int64() ==
                       static_cast<std::int64_t>(
                           object * 1000U + field));
              }
              const auto unordered =
                  obj.find_field_unordered("name");
              expect(unordered.has_value());
              if (unordered) {
                expect(unordered->as_string() ==
                       std::string_view{"obj-" +
                                        std::to_string(object)});
              }
              expect(obj.key_at(2) == std::string_view{"escaped"});
              expect(obj.key_at(4U + field) ==
                     std::string_view{field_key});
              expect(obj.key_at(16) == std::string_view{"dup"});
              expect(obj.key_at(17) == std::string_view{"dup"});
              expect(obj.key_at(18).empty());
              const auto typed_obj = obj.get<std::int64_t>("id");
              expect(typed_obj.has_value() &&
                     *typed_obj ==
                         static_cast<std::int64_t>(
                             object * 100U + 1U));
              const value missing = obj["absent"];
              expect(!missing.valid());
            }

            for (std::size_t step = 0; step < array_count; ++step) {
              const std::size_t array =
                  (step + worker) % array_count;
              const std::string key = "a" + std::to_string(array);
              const value arr = root[std::string_view{key}];
              expect(arr.valid());
              if (!arr.valid()) {
                continue;
              }
              expect(arr.size() == array_length);
              for (std::size_t index = 0; index < array_length;
                   ++index) {
                const std::int64_t expected =
                    static_cast<std::int64_t>(
                        array * 100U + index);
                expect(arr[index].as_int64() == expected);
                expect(arr[std::size_t{index}].as_int64() ==
                       expected);
                const auto typed = arr[index].to<std::int64_t>();
                expect(typed.has_value() && *typed == expected);
                const std::int64_t reversed =
                    static_cast<std::int64_t>(
                        array * 100U +
                        (array_length - 1U - index));
                expect(arr[array_length - 1U - index].as_int64() ==
                       reversed);
              }
              expect(!arr[array_length].valid());
              expect(root.at("/" + key + "/" +
                             std::to_string(array_length))
                         .failed());
              const auto pointer_value =
                  root.at("/" + key + "/3");
              expect(pointer_value.valid());
              if (pointer_value.valid()) {
                expect(pointer_value.as_int64() ==
                       static_cast<std::int64_t>(
                           array * 100U + 3U));
              }
            }
          });
        }
        while (ready.load(std::memory_order_acquire) < worker_count) {
          std::this_thread::yield();
        }
        start.store(true, std::memory_order_release);
        for (std::thread& worker : workers) {
          worker.join();
        }
        check_eq(failures.load(std::memory_order_relaxed),
                 std::size_t{0});
      }
    }};

// @test ondemand.cache.wide_positional_stress
[[maybe_unused]] static const registrar test_ondemand_cache_wide_positional_stress{
    "ondemand.cache.wide_positional_stress", [] {
      const std::string utf8_key = bytes({0x63, 0x61, 0x66, 0xC3, 0xA9});
      const std::string long_key =
          "long_key_0123456789_abcdefghijklmnopqrstuvwxyz_0123456789";
      constexpr int object_count = 24;
      std::string input = "[";
      for (int object_index = 0; object_index < object_count; ++object_index) {
        if (object_index != 0) {
          input.push_back(',');
        }
        input += "{\"id\":";
        input += std::to_string(object_index);
        input += ",\"nested\":{\"a\":[1,2,{\"b\":";
        input += std::to_string(object_index);
        input += "}],\"c\":";
        input += std::to_string(object_index + 1);
        input += "},\"arr\":[";
        for (int element = 0; element < 12; ++element) {
          if (element != 0) {
            input.push_back(',');
          }
          input += std::to_string(object_index * 100 + element);
        }
        input += "],\"esc\\u0061ped\":";
        input += std::to_string(100 + object_index);
        input += ",\"";
        input += utf8_key;
        input += "\":";
        input += std::to_string(200 + object_index);
        input += ",\"";
        input += long_key;
        input += "\":";
        input += std::to_string(300 + object_index);
        for (int field = 5; field < 48; ++field) {
          input += ",\"attr_";
          input += std::to_string(field);
          input += "\":";
          if (field % 3 == 0) {
            input += "\"value-";
            input += std::to_string(field);
            input += "\"";
          } else if (field % 3 == 1) {
            input += std::to_string(field * 13 + object_index);
          } else {
            input += (field % 2 == 0) ? "true" : "false";
          }
        }
        input.push_back('}');
      }
      input.push_back(']');
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), static_cast<std::size_t>(object_count));
      const std::string_view utf8_view{utf8_key};
      const std::string_view long_view{long_key};
      const auto check_object = [&](std::size_t object_index) {
        const value object = root[object_index];
        check(object.is_object(), "wide object positional valid");
        check_eq(object["id"].as_int64(),
                 static_cast<std::int64_t>(object_index));
        check_eq(object["nested"]["a"][2]["b"].as_int64(),
                 static_cast<std::int64_t>(object_index));
        check_eq(object["nested"]["c"].as_int64(),
                 static_cast<std::int64_t>(object_index + 1));
        check_eq(object["arr"][0].as_int64(),
                 static_cast<std::int64_t>(object_index * 100));
        check_eq(object["arr"][11].as_int64(),
                 static_cast<std::int64_t>(object_index * 100 + 11));
        check_eq(object["escaped"].as_int64(),
                 static_cast<std::int64_t>(100 + object_index));
        check_eq(object[utf8_view].as_int64(),
                 static_cast<std::int64_t>(200 + object_index));
        check_eq(object[long_view].as_int64(),
                 static_cast<std::int64_t>(300 + object_index));
        check_eq(object["attr_6"].as_string(), std::string_view{"value-6"});
        check_eq(object["attr_7"].as_int64(),
                 static_cast<std::int64_t>(91 + object_index));
        check_eq(object["attr_46"].as_int64(),
                 static_cast<std::int64_t>(598 + object_index));
        check(!object["attr_47"].as_bool(), "wide false member");
        check(!object["attr_48"].valid(), "wide out of range absent");
        check(!object["missing"].valid(), "wide miss literal");
        check(!object[std::string_view{"missing"}].valid(),
              "wide miss view");
        check(!object.find_field("missing").has_value(),
              "wide miss find_field");
        check(!object.find_field_unordered("missing").has_value(),
              "wide miss find_field_unordered");
      };
      for (int round = 0; round < 3; ++round) {
        for (std::size_t index = 0; index < object_count; ++index) {
          check_object(index);
        }
        for (std::size_t index = object_count; index > 0; --index) {
          check_object(index - 1);
        }
      }

      const value first = root[0];
      check_eq(first.key_at(0), std::string_view{"id"});
      check_eq(first.key_at(1), std::string_view{"nested"});
      check_eq(first.key_at(2), std::string_view{"arr"});
      check_eq(first.key_at(3), std::string_view{"escaped"});
      check_eq(first.key_at(4), utf8_view);
      check_eq(first.key_at(5), long_view);
      check_eq(first.key_at(6), std::string_view{"attr_5"});
      check_eq(first.key_at(48), std::string_view{"attr_47"});
      check_eq(first.key_at(49), std::string_view{});
      for (int round = 0; round < 3; ++round) {
        for (std::size_t index = 0; index < 49; ++index) {
          check(first.key_at(index).size() > 0U, "key_at forward");
        }
        for (std::size_t index = 49; index > 0; --index) {
          check(first.key_at(index - 1).size() > 0U, "key_at reverse");
        }
        check_eq(first.key_at(48), std::string_view{"attr_47"});
        check_eq(*first["id"].get_int64(), std::int64_t{0});
      }

      const std::string duplicate =
          "{\"dup\":1,\"pad0\":0,\"pad1\":1,\"pad2\":2,"
          "\"nested\":{\"nested\":9,\"deep\":[1,2,3]},\"pad3\":3,"
          "\"pad4\":4,\"pad5\":5,\"dup\":2,\"pad6\":6}";
      const document duplicate_last = parse_doc(duplicate);
      const value duplicate_root = duplicate_last.root();
      check_eq(*duplicate_root["dup"].get_int64(), std::int64_t{2});
      check_eq(*duplicate_root.find_field("dup")->get_int64(),
               std::int64_t{2});
      check_eq(*duplicate_root["nested"]["nested"].get_int64(),
               std::int64_t{9});
      check_eq(duplicate_root.find_field("dup")->offset(),
               duplicate.rfind("\"dup\":2") + 6U);
      check(!duplicate_root.find_field("deep").has_value(),
            "nested duplicate key not leaked from wide cache");
      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto duplicate_first = reflect::json::ondemand::parse(duplicate,
                                                            first_options);
      check(duplicate_first.has_value(), "wide duplicate first_wins parse");
      if (duplicate_first) {
        check_eq(*duplicate_first->root()["dup"].get_int64(),
                 std::int64_t{1});
        check_eq(*duplicate_first->root().find_field("dup")->get_int64(),
                 std::int64_t{1});
      }
      const std::string escaped_duplicate =
          "{\"\\u0064up\":1,\"pad0\":0,\"pad1\":1,\"pad2\":2,\"pad3\":3,"
          "\"pad4\":4,\"pad5\":5,\"dup\":2}";
      const document escaped_last = parse_doc(escaped_duplicate);
      check_eq(*escaped_last.root()["dup"].get_int64(), std::int64_t{2});
      auto escaped_first =
          reflect::json::ondemand::parse(escaped_duplicate, first_options);
      check(escaped_first.has_value(),
            "escaped wide duplicate first_wins parse");
      if (escaped_first) {
        check_eq(*escaped_first->root()["dup"].get_int64(), std::int64_t{1});
      }

      std::string deep;
      deep.reserve(140U * 8U + 128U);
      for (int level = 0; level < 140; ++level) {
        deep += "{\"n\":";
      }
      deep += "{\"v\":321,\"w\":\"deep\"";
      for (int field = 0; field < 10; ++field) {
        deep += ",\"p";
        deep += std::to_string(field);
        deep += "\":";
        deep += std::to_string(field);
      }
      deep.push_back('}');
      for (int level = 0; level < 140; ++level) {
        deep.push_back('}');
      }
      const document deep_doc = parse_doc(deep);
      for (int round = 0; round < 2; ++round) {
        value current = deep_doc.root();
        for (int level = 0; level < 140; ++level) {
          const auto next =
              round == 0 ? current.find_field("n")
                         : current.find(std::string_view{"n"});
          check(next.has_value(), "deep wide lookup step");
          if (!next) {
            break;
          }
          current = *next;
        }
        check_eq(*current["v"].get_int64(), std::int64_t{321});
        check_eq(*current["w"].get_string(), std::string_view{"deep"});
        check_eq(*current["p9"].get_int64(), std::int64_t{9});
        check(!current["missing"].valid(), "deep wide miss");
      }

      auto truncated = reflect::json::ondemand::parse(
          std::string_view{input}.substr(0, input.size() - 1U));
      check(!truncated.has_value(), "truncated wide payload rejected");
      if (!truncated) {
        check_eq(truncated.error().code, error_code::unexpected_eof);
      }
      auto truncated_deep = reflect::json::ondemand::parse(
          std::string_view{deep}.substr(0, deep.size() - 1U));
      check(!truncated_deep.has_value(), "truncated deep payload rejected");
      if (!truncated_deep) {
        check_eq(truncated_deep.error().code, error_code::unexpected_eof);
      }
    }};

// @test ondemand.cache.typed_direct_parity
[[maybe_unused]] static const registrar test_ondemand_cache_typed_direct_parity{
    "ondemand.cache.typed_direct_parity", [] {
      const std::string utf8_text = bytes({0x63, 0x61, 0x66, 0xC3, 0xA9});
      const std::string long_text =
          "a-very-long-plain-string-beyond-small-buffer-0123456789";
      std::string records = "[";
      constexpr int record_count = 80;
      for (int index = 0; index < record_count; ++index) {
        if (index != 0) {
          records.push_back(',');
        }
        const bool reordered = index == 11;
        const bool extra_field = index == 17;
        const bool escaped_key = index == 23;
        const bool escaped_text = index == 29;
        const bool long_value = index == 35;
        if (reordered) {
          records += "{\"flag\":true,\"text\":\"reordered\",\"value\":3.5,";
          records += "\"hi\":2,\"lo\":1}";
          continue;
        }
        records += "{";
        if (!extra_field) {
          records += "\"lo\":";
        } else {
          records += "\"extra\":123,\"lo\":";
        }
        if (index == 0) {
          records += "-9223372036854775808";
        } else if (index == 1) {
          records += "9223372036854775807";
        } else if (index == 2) {
          records += "-0";
        } else {
          records += std::to_string(index * 1000003 - 50000000);
        }
        records += ",\"hi\":";
        records += std::to_string(index * 17);
        records += ",\"value\":";
        switch (index) {
          case 0:
            records += "-0.0";
            break;
          case 1:
            records += "1.5";
            break;
          case 2:
            records += "-2.25";
            break;
          case 3:
            records += "12345.67";
            break;
          case 4:
            records += "1e22";
            break;
          case 5:
            records += "1e-7";
            break;
          case 6:
            records += "123456789012345.0";
            break;
          case 7:
            records += "1234567890123456.0";
            break;
          case 8:
            records += "1.234567890123456e10";
            break;
          case 9:
            records += "-1e-400";
            break;
          default:
            records += "0.25";
            break;
        }
        records += ",\"";
        records += escaped_key ? "t\\u0065xt" : "text";
        records += "\":";
        if (escaped_text) {
          records += "\"line\\nnext\\t\\u00e9\"";
        } else if (long_value) {
          records.push_back('"');
          records += long_text;
          records.push_back('"');
        } else if ((index % 3) == 0) {
          records += "\"";
          records += utf8_text;
          records += "\"";
        } else {
          records += "\"plain-";
          records += std::to_string(index);
          records += "\"";
        }
        records += ",\"flag\":";
        records += ((index % 2) == 0) ? "true" : "false";
        records += "}";
      }
      records.push_back(']');
      const document doc = parse_doc(records);
      const auto expected = doc.root().get<std::vector<od_limits_t>>();
      check(expected.has_value(), "typed document baseline extraction");
      if (!expected) {
        return;
      }
      check_eq(expected->size(), static_cast<std::size_t>(record_count));
      for (int round = 0; round < 2; ++round) {
        const auto direct =
            reflect::json::ondemand::parse<std::vector<od_limits_t>>(records);
        check(direct.has_value(), "typed direct parse");
        if (!direct) {
          continue;
        }
        check_eq(direct->size(), expected->size());
        for (std::size_t index = 0; index < expected->size(); ++index) {
          check_eq((*direct)[index].lo, (*expected)[index].lo);
          check_eq((*direct)[index].hi, (*expected)[index].hi);
          check_eq((*direct)[index].value, (*expected)[index].value);
          check_eq(std::signbit((*direct)[index].value),
                   std::signbit((*expected)[index].value));
          check_eq((*direct)[index].text, (*expected)[index].text);
          check_eq((*direct)[index].flag, (*expected)[index].flag);
        }
      }
      check_eq((*expected)[0].lo,
               std::numeric_limits<std::int64_t>::min());
      check_eq((*expected)[1].lo,
               std::numeric_limits<std::int64_t>::max());
      check_eq((*expected)[2].lo, std::int64_t{0});
      check_eq((*expected)[3].value, 12345.67);
      check_eq((*expected)[9].value, 0.0);
      check(std::signbit((*expected)[9].value), "underflow preserves sign");
      check_eq((*expected)[11].text, std::string_view{"reordered"});
      check_eq((*expected)[17].text, std::string_view{"plain-17"});
      check_eq((*expected)[23].text, std::string_view{"plain-23"});
      check_eq((*expected)[29].text,
               std::string_view{"line\nnext\t\xC3\xA9"});
      check_eq((*expected)[35].text, std::string_view{long_text});

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      const std::string duplicate_records =
          "[{\"lo\":1,\"hi\":2,\"value\":3.5,\"text\":\"first\","
          "\"flag\":true,\"text\":\"last\"}]";
      const auto duplicate_last =
          reflect::json::ondemand::parse<std::vector<od_limits_t>>(
              duplicate_records);
      check(duplicate_last.has_value(), "typed duplicate last_wins parse");
      if (duplicate_last) {
        check_eq(duplicate_last->front().text,
                 std::string_view{"last"});
      }
      auto duplicate_first = reflect::json::ondemand::parse<
          std::vector<od_limits_t>>(duplicate_records, first_options);
      check(duplicate_first.has_value(), "typed duplicate first_wins parse");
      if (duplicate_first) {
        check_eq(duplicate_first->front().text,
                 std::string_view{"first"});
      }

      const std::string person_input =
          "{\"name\":\"caf\\u00e9\",\"age\":42,\"score\":1.25,"
          "\"active\":true,\"scores\":[1,2,3],\"nickname\":null,"
          "\"address\":{\"city\":\"";
      std::string person_json = person_input;
      person_json += utf8_text;
      person_json += "\",\"zip\":12345}}";
      const auto person_direct =
          reflect::json::ondemand::parse<od_person_t>(person_json);
      check(person_direct.has_value(), "person direct parse");
      const document person_doc = parse_doc(person_json);
      const auto person_doc_typed = person_doc.root().get<od_person_t>();
      check(person_doc_typed.has_value(), "person document parse");
      if (person_direct && person_doc_typed) {
        check_eq(person_direct->name, person_doc_typed->name);
        check_eq(person_direct->name, std::string_view{"caf\xC3\xA9"});
        check_eq(person_direct->age, person_doc_typed->age);
        check_eq(person_direct->score, person_doc_typed->score);
        check_eq(person_direct->active, person_doc_typed->active);
        check(person_direct->scores == person_doc_typed->scores,
              "person direct scores parity");
        check(person_direct->nickname == person_doc_typed->nickname,
              "person direct nickname parity");
        check_eq(person_direct->address.city,
                 person_doc_typed->address.city);
        check_eq(person_direct->address.zip, person_doc_typed->address.zip);
      }

      auto malformed_typed =
          reflect::json::ondemand::parse<std::vector<od_limits_t>>(
              "[{\"lo\":1,\"hi\":2,\"value\":3.5,\"text\":\"x\","
              "\"flag\":true}");
      check(!malformed_typed.has_value(), "malformed typed input rejected");
      if (!malformed_typed) {
        check_eq(malformed_typed.error().code, error_code::unexpected_eof);
      }
    }};

// @test ondemand.object_lookup_cursor_progression
[[maybe_unused]] static const registrar test_ondemand_object_lookup_cursor{
    "ondemand.object_lookup_cursor_progression", [] {
      const std::string input =
          "{\"id\":1,\"payload\":{\"nested\":[1,2,{\"deep\":true}]},"
          "\"name\":\"alpha\",\"active\":true,\"score\":1.5}";
      const document doc = parse_doc(input);
      const value root = doc.root();

      object_lookup lookup = root.lookup();
      check(lookup.valid(), "object lookup valid");
      check(lookup.is_object(), "object lookup is_object");
      check_eq(lookup.size(), std::size_t{5});
      check_eq(lookup.count_elements(), std::size_t{5});
      check(!lookup.empty(), "object lookup non-empty");
      check_eq(lookup.position(), std::size_t{0});
      check(!lookup.at_end(), "object lookup starts before end");

      const auto id = lookup.find_field("id");
      check(id.has_value(), "ordered lookup finds leading key");
      if (id) {
        check_eq(*id->get_int64(), std::int64_t{1});
      }
      check_eq(lookup.position(), std::size_t{1});

      const auto name = lookup.find_field("name");
      check(name.has_value(), "ordered lookup skips container subtree");
      if (name) {
        check_eq(*name->get_string(), std::string_view{"alpha"});
      }
      check_eq(lookup.position(), std::size_t{3});

      const auto active = lookup.find_field("active");
      check(active.has_value(), "ordered lookup finds boolean");
      if (active) {
        check_eq(*active->get_bool(), true);
      }
      check_eq(lookup.position(), std::size_t{4});

      const auto score = lookup.find_field("score");
      check(score.has_value(), "ordered lookup finds trailing key");
      if (score) {
        check_eq(*score->get_double(), 1.5);
      }
      check_eq(lookup.position(), std::size_t{5});
      check(lookup.at_end(), "ordered lookup consumed object");

      const auto passed = lookup.find_field("id");
      check(!passed.has_value(), "ordered lookup rejects consumed key");
      if (!passed) {
        check_eq(passed.error().code, error_code::missing_key);
        check_eq(passed.error().message, std::string{"missing key 'id'"});
        check_eq(passed.error().offset, std::size_t{0});
        check_eq(passed.error().line, std::uint32_t{1});
        check_eq(passed.error().column, std::uint32_t{1});
        check(passed.error().path.empty(), "lookup error has no path");
      }
      check_eq(lookup.position(), std::size_t{5});

      lookup.rewind();
      check_eq(lookup.position(), std::size_t{0});
      check(!lookup.at_end(), "rewind restores cursor");
      const auto again = lookup.find_field("id");
      check(again.has_value(), "ordered lookup after rewind");
      if (again) {
        check_eq(*again->get_int64(), std::int64_t{1});
      }
      lookup.reset();
      check_eq(lookup.position(), std::size_t{0});
      const auto payload = lookup.find_field("payload");
      check(payload.has_value(), "ordered lookup finds nested object");
      if (payload) {
        check(payload->is_object(), "nested payload is object");
        object_lookup nested = payload->lookup();
        check(nested.valid(), "nested lookup valid");
        check_eq(nested.size(), std::size_t{1});
        const auto nested_missing = nested.find_field("nested");
        check(nested_missing.has_value(), "nested lookup finds key");
        if (nested_missing) {
          check(nested_missing->is_array(), "nested value is array");
          check_eq(nested_missing->size(), std::size_t{3});
        }
      }
      check_eq(lookup.position(), std::size_t{2});

      // Copies carry independent cursor state and share the document.
      object_lookup first = root.lookup();
      object_lookup second = first;
      const auto first_id = first.find_field("id");
      check(first_id.has_value(), "copy lookup finds key");
      check_eq(first.position(), std::size_t{1});
      check_eq(second.position(), std::size_t{0});
      const auto second_name = second.find_field("name");
      check(second_name.has_value(), "copied lookup independent cursor");
      if (second_name) {
        check_eq(*second_name->get_string(), std::string_view{"alpha"});
      }
      check_eq(second.position(), std::size_t{3});
      check_eq(first.position(), std::size_t{1});

      // Document and owning-document convenience factories.
      auto doc_lookup = doc.lookup();
      check(doc_lookup.valid(), "document lookup valid");
      const auto doc_id = doc_lookup.find_field("id");
      check(doc_id.has_value(), "document lookup finds key");
      auto owned = reflect::json::ondemand::parse_owning(input);
      check(owned.has_value(), "owning parse for lookup");
      if (owned) {
        auto owned_lookup = owned->lookup();
        check(owned_lookup.valid(), "owning lookup valid");
        const auto owned_name = owned_lookup.find_field("name");
        check(owned_name.has_value(), "owning lookup finds key");
        if (owned_name) {
          check_eq(*owned_name->get_string(), std::string_view{"alpha"});
        }
      }
    }};

// @test ondemand.object_lookup_unordered_and_rewind
[[maybe_unused]] static const registrar test_ondemand_object_lookup_unordered{
    "ondemand.object_lookup_unordered_and_rewind", [] {
      const document doc = parse_doc("{\"a\":1,\"b\":2,\"c\":3}");
      const value root = doc.root();

      object_lookup lookup = root.lookup();
      const auto b = lookup.find_field("b");
      check(b.has_value(), "ordered lookup finds middle key");
      if (b) {
        check_eq(*b->get_int64(), std::int64_t{2});
      }
      check_eq(lookup.position(), std::size_t{2});

      const auto passed_a = lookup.find_field("a");
      check(!passed_a.has_value(), "ordered miss for consumed key");
      if (!passed_a) {
        check_eq(passed_a.error().code, error_code::missing_key);
        check_eq(passed_a.error().message, std::string{"missing key 'a'"});
      }
      check_eq(lookup.position(), std::size_t{3});
      check(lookup.at_end(), "ordered miss leaves cursor at end");

      const auto missing = lookup.find_field("missing");
      check(!missing.has_value(), "ordered lookup misses absent key");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_key);
        check_eq(missing.error().message,
                 std::string{"missing key 'missing'"});
      }

      lookup.rewind();
      const auto c = lookup.find_field_unordered("c");
      check(c.has_value(), "unordered lookup finds trailing key");
      if (c) {
        check_eq(*c->get_int64(), std::int64_t{3});
      }
      check_eq(lookup.position(), std::size_t{3});
      check(lookup.at_end(), "unordered lookup consumed suffix");

      const auto a = lookup.find_field_unordered("a");
      check(a.has_value(), "unordered lookup rewinds for prefix key");
      if (a) {
        check_eq(*a->get_int64(), std::int64_t{1});
      }
      check_eq(lookup.position(), std::size_t{1});
      check(!lookup.at_end(), "rewind hit sets cursor after match");

      const auto next_b = lookup.find_field("b");
      check(next_b.has_value(), "ordered lookup continues after rewind hit");
      if (next_b) {
        check_eq(*next_b->get_int64(), std::int64_t{2});
      }
      check_eq(lookup.position(), std::size_t{2});

      const auto unordered_missing = lookup.find_field_unordered("missing");
      check(!unordered_missing.has_value(), "unordered lookup misses key");
      if (!unordered_missing) {
        check_eq(unordered_missing.error().code, error_code::missing_key);
        check_eq(unordered_missing.error().message,
                 std::string{"missing key 'missing'"});
      }
      check_eq(lookup.position(), std::size_t{3});
      check(lookup.at_end(), "unordered miss leaves cursor at end");

      // From the end, unordered lookup rewinds and scans the full object.
      const auto from_end = lookup.find_field_unordered("b");
      check(from_end.has_value(), "unordered lookup from end rewinds");
      if (from_end) {
        check_eq(*from_end->get_int64(), std::int64_t{2});
      }
      check_eq(lookup.position(), std::size_t{2});
    }};

// @test ondemand.object_lookup_duplicate_keys
[[maybe_unused]] static const registrar test_ondemand_object_lookup_duplicates{
    "ondemand.object_lookup_duplicate_keys", [] {
      const std::string input = "{\"a\":1,\"b\":2,\"a\":3}";
      const document last_doc = parse_doc(input);
      check_eq(*last_doc.root().find_field("a")->get_int64(),
               std::int64_t{3});

      object_lookup last = last_doc.lookup();
      const auto first_a = last.find_field("a");
      check(first_a.has_value(), "streaming lookup first duplicate");
      if (first_a) {
        check_eq(*first_a->get_int64(), std::int64_t{1});
      }
      check_eq(last.position(), std::size_t{1});
      const auto middle_b = last.find_field("b");
      check(middle_b.has_value(), "streaming lookup between duplicates");
      if (middle_b) {
        check_eq(*middle_b->get_int64(), std::int64_t{2});
      }
      const auto second_a = last.find_field("a");
      check(second_a.has_value(), "streaming lookup second duplicate");
      if (second_a) {
        check_eq(*second_a->get_int64(), std::int64_t{3});
      }
      check_eq(last.position(), std::size_t{3});
      const auto third_a = last.find_field("a");
      check(!third_a.has_value(), "streaming lookup exhausts duplicates");
      if (!third_a) {
        check_eq(third_a.error().code, error_code::missing_key);
        check_eq(third_a.error().message, std::string{"missing key 'a'"});
      }

      // Unordered scanning returns the first match in scan order before
      // rewinding, then the first match from the start after a rewind.
      last.rewind();
      const auto skip_b = last.find_field("b");
      check(skip_b.has_value(), "unordered duplicate setup");
      const auto suffix_a = last.find_field_unordered("a");
      check(suffix_a.has_value(), "unordered lookup prefers suffix match");
      if (suffix_a) {
        check_eq(*suffix_a->get_int64(), std::int64_t{3});
      }
      check_eq(last.position(), std::size_t{3});
      last.rewind();
      const auto prefix_a = last.find_field_unordered("a");
      check(prefix_a.has_value(), "unordered lookup after rewind");
      if (prefix_a) {
        check_eq(*prefix_a->get_int64(), std::int64_t{1});
      }
      check_eq(last.position(), std::size_t{1});

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first_doc = reflect::json::ondemand::parse(input, first_options);
      check(first_doc.has_value(), "first_wins parse for lookup");
      if (first_doc) {
        check_eq(*first_doc->root().find_field("a")->get_int64(),
                 std::int64_t{1});
        auto lookup = first_doc->lookup();
        check(lookup.valid(), "first_wins lookup valid");
        const auto first = lookup.find_field("a");
        check(first.has_value(), "first_wins ordered duplicate");
        if (first) {
          check_eq(*first->get_int64(), std::int64_t{1});
        }
      }

      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto reject_doc = reflect::json::ondemand::parse(input, reject_options);
      check(!reject_doc.has_value(), "reject duplicates at parse");
      if (!reject_doc) {
        check_eq(reject_doc.error().code, error_code::duplicate_key);
      }
    }};

// @test ondemand.object_lookup_escaped_and_empty_keys
[[maybe_unused]] static const registrar test_ondemand_object_lookup_escaped{
    "ondemand.object_lookup_escaped_and_empty_keys", [] {
      const std::string input =
          "{\"\":7,\"\\u0061\":1,\"caf\\u00e9\":2,\"caf\xC3\xA9\":3,"
          "\"a\\/b\":4,\"x\\u0000y\":5}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      const std::string utf8_cafe = "caf\xC3\xA9";
      const std::string nul_key = std::string{"x\0y", 3};

      // Stateless lookups keep duplicate policy: last duplicate wins.
      check_eq(*root.find_field("")->get_int64(), std::int64_t{7});
      check_eq(*root.find_field("a")->get_int64(), std::int64_t{1});
      check_eq(*root.find_field("caf\xC3\xA9")->get_int64(),
               std::int64_t{3});
      check_eq(*root.find_field(std::string_view{utf8_cafe})->get_int64(),
               std::int64_t{3});
      check_eq(*root.find_field("a/b")->get_int64(), std::int64_t{4});
      check_eq(*root.find_field(nul_key)->get_int64(), std::int64_t{5});

      object_lookup lookup = root.lookup();
      check_eq(*lookup.find_field("")->get_int64(), std::int64_t{7});
      check_eq(lookup.position(), std::size_t{1});
      const auto empty_passed = lookup.find_field("");
      check(!empty_passed.has_value(),
            "ordered lookup does not revisit consumed empty key");
      if (!empty_passed) {
        check_eq(empty_passed.error().code, error_code::missing_key);
        check_eq(empty_passed.error().message,
                 std::string{"missing key ''"});
      }
      check_eq(lookup.position(), std::size_t{6});
      check(lookup.at_end(), "empty key miss leaves cursor at end");
      lookup.rewind();
      check_eq(*lookup.find_field("")->get_int64(), std::int64_t{7});
      check_eq(*lookup.find_field("a")->get_int64(), std::int64_t{1});
      check_eq(*lookup.find_field("caf\xC3\xA9")->get_int64(),
               std::int64_t{2});
      check_eq(*lookup.find_field("caf\xC3\xA9")->get_int64(),
               std::int64_t{3});
      check_eq(*lookup.find_field("a/b")->get_int64(), std::int64_t{4});
      check_eq(*lookup.find_field(nul_key)->get_int64(), std::int64_t{5});
      check_eq(lookup.position(), std::size_t{6});
      check(lookup.at_end(), "escaped lookup consumed object");

      lookup.rewind();
      check_eq(*lookup.find_field(std::string_view{})->get_int64(),
               std::int64_t{7});
      check_eq(*lookup.find_field(std::string_view{utf8_cafe})->get_int64(),
               std::int64_t{2});
      check_eq(*lookup.find_field(std::string_view{utf8_cafe})->get_int64(),
               std::int64_t{3});
      check_eq(*lookup.find_field(std::string_view{nul_key})->get_int64(),
               std::int64_t{5});
      check_eq(lookup.position(), std::size_t{6});

      // Escaped and UTF-8 keys match by decoded bytes for unordered scans.
      lookup.rewind();
      check_eq(*lookup.find_field("a/b")->get_int64(), std::int64_t{4});
      check_eq(*lookup.find_field_unordered(nul_key)->get_int64(),
               std::int64_t{5});
      lookup.rewind();
      check_eq(*lookup.find_field("x\0y")->get_int64(), std::int64_t{5});
      const auto escaped_text_miss = lookup.find_field("x\\u0000y");
      check(!escaped_text_miss.has_value(),
            "requested key bytes are not JSON-unescaped");
      if (!escaped_text_miss) {
        check_eq(escaped_text_miss.error().code, error_code::missing_key);
      }
      const auto literal_escaped_miss = lookup.find_field("a\\/b");
      check(!literal_escaped_miss.has_value(),
            "requested key bytes are not JSON-unescaped");
      if (!literal_escaped_miss) {
        check_eq(literal_escaped_miss.error().code,
                 error_code::missing_key);
      }
    }};

// @test ondemand.object_lookup_errors_and_invalid_objects
[[maybe_unused]] static const registrar test_ondemand_object_lookup_errors{
    "ondemand.object_lookup_errors_and_invalid_objects", [] {
      const std::string input = "[ {\"x\":1} ]";
      const document array_doc = parse_doc(input);
      const value root = array_doc.root();
      object_lookup array_lookup = root.lookup();
      check(!array_lookup.valid(), "array lookup invalid");
      check(!array_lookup.is_object(), "array lookup not object");
      check_eq(array_lookup.size(), std::size_t{0});
      check_eq(array_lookup.position(), std::size_t{0});
      check(array_lookup.at_end(), "array lookup at end");
      const auto array_error = array_lookup.find_field("x");
      check(!array_error.has_value(), "array lookup fails");
      if (!array_error) {
        check_eq(array_error.error().code, error_code::type_mismatch);
        check_eq(array_error.error().message,
                 std::string{"expected object"});
        check_eq(array_error.error().offset, std::size_t{0});
        check_eq(array_error.error().line, std::uint32_t{1});
        check_eq(array_error.error().column, std::uint32_t{1});
      }

      const value element = root[0];
      check(element.is_object(), "array element is object");
      object_lookup element_lookup = element.lookup();
      check(element_lookup.valid(), "element lookup valid");
      const auto missing = element_lookup.find_field("missing");
      check(!missing.has_value(), "element lookup missing");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_key);
        check_eq(missing.error().message,
                 std::string{"missing key 'missing'"});
        check_eq(missing.error().offset, input.find('{'));
        check_eq(missing.error().line, std::uint32_t{1});
        check_eq(missing.error().column,
                 static_cast<std::uint32_t>(input.find('{') + 1));
      }

      const value scalar = root[0]["x"];
      object_lookup scalar_lookup = scalar.lookup();
      check(!scalar_lookup.valid(), "scalar lookup invalid");
      const auto scalar_error = scalar_lookup.find_field_unordered("x");
      check(!scalar_error.has_value(), "scalar lookup fails");
      if (!scalar_error) {
        check_eq(scalar_error.error().code, error_code::type_mismatch);
        check_eq(scalar_error.error().message,
                 std::string{"expected object"});
        check_eq(scalar_error.error().offset, input.find('1'));
      }

      const document invalid_doc;
      object_lookup invalid_lookup = invalid_doc.lookup();
      check(!invalid_lookup.valid(), "invalid doc lookup invalid");
      const auto invalid_error = invalid_lookup.find_field("x");
      check(!invalid_error.has_value(), "invalid lookup fails");
      if (!invalid_error) {
        check_eq(invalid_error.error().code, error_code::type_mismatch);
        check_eq(invalid_error.error().message,
                 std::string{"expected object"});
        check_eq(invalid_error.error().offset, std::size_t{0});
      }
      const auto default_error = object_lookup{}.find_field("x");
      check(!default_error.has_value(), "default lookup fails");
      if (!default_error) {
        check_eq(default_error.error().code, error_code::type_mismatch);
        check_eq(default_error.error().message,
                 std::string{"expected object"});
      }
      const auto explicit_error =
          object_lookup{value{}}.find_field_unordered("");
      check(!explicit_error.has_value(), "invalid value lookup fails");
      if (!explicit_error) {
        check_eq(explicit_error.error().code, error_code::type_mismatch);
      }

      // Multiline located error diagnostics for a miss.
      const std::string multiline = "{\n  \"present\":1\n}";
      const document line_doc = parse_doc(multiline);
      object_lookup line_lookup = line_doc.lookup();
      const auto line_miss = line_lookup.find_field("absent");
      check(!line_miss.has_value(), "multiline miss");
      if (!line_miss) {
        check_eq(line_miss.error().code, error_code::missing_key);
        check_eq(line_miss.error().offset, std::size_t{0});
        check_eq(line_miss.error().line, std::uint32_t{1});
        check_eq(line_miss.error().column, std::uint32_t{1});
      }
    }};

// @test ondemand.object_lookup_wide_objects
[[maybe_unused]] static const registrar test_ondemand_object_lookup_wide{
    "ondemand.object_lookup_wide_objects", [] {
      constexpr int field_count = 96;
      std::string input = "{";
      for (int field = 0; field < field_count; ++field) {
        if (field != 0) {
          input.push_back(',');
        }
        if (field == 0) {
          input += "\"id\":41";
        } else if (field == 17) {
          input += "\"name\":\"wide-name\"";
        } else if (field == 20) {
          input += "\"score\":2.5";
        } else if (field == 41) {
          input += "\"email\":\"user@example.com\"";
        } else if (field == 63) {
          input += "\"status\":\"active\"";
        } else if (field == 80) {
          input += "\"updated_at\":1766000041";
        } else if (field == 5) {
          input += "\"attr_5\":[1,2,{\"k\":\"v\"}]";
        } else if (field == 35) {
          input += "\"attr_35\":{\"nested\":[true,false]}";
        } else {
          input += "\"attr_";
          input += std::to_string(field);
          input += "\":";
          input += std::to_string(field * 13);
        }
      }
      input.push_back('}');
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), static_cast<std::size_t>(field_count));

      // Stateless lookups remain available and policy-aware.
      check_eq(*root["id"].get_int64(), std::int64_t{41});
      check_eq(*root.find_field("name")->get_string(),
               std::string_view{"wide-name"});
      check_eq(*root.find_field_unordered("updated_at")->get_int64(),
               std::int64_t{1766000041});

      object_lookup lookup = root.lookup();
      check_eq(lookup.size(), static_cast<std::size_t>(field_count));
      const auto id = lookup.find_field("id");
      check(id.has_value(), "wide ordered id");
      if (id) {
        check_eq(*id->get_int64(), std::int64_t{41});
      }
      check_eq(lookup.position(), std::size_t{1});
      const auto name = lookup.find_field("name");
      check(name.has_value(), "wide ordered name");
      if (name) {
        check_eq(*name->get_string(), std::string_view{"wide-name"});
      }
      check_eq(lookup.position(), std::size_t{18});
      const auto score = lookup.find_field("score");
      check(score.has_value(), "wide ordered score");
      if (score) {
        check_eq(*score->get_double(), 2.5);
      }
      check_eq(lookup.position(), std::size_t{21});
      const auto email = lookup.find_field("email");
      check(email.has_value(), "wide ordered email");
      if (email) {
        check_eq(*email->get_string(),
                 std::string_view{"user@example.com"});
      }
      check_eq(lookup.position(), std::size_t{42});
      const auto status = lookup.find_field("status");
      check(status.has_value(), "wide ordered status");
      if (status) {
        check_eq(*status->get_string(), std::string_view{"active"});
      }
      check_eq(lookup.position(), std::size_t{64});
      const auto updated = lookup.find_field("updated_at");
      check(updated.has_value(), "wide ordered updated_at");
      if (updated) {
        check_eq(*updated->get_int64(), std::int64_t{1766000041});
      }
      check_eq(lookup.position(), std::size_t{81});
      check(!lookup.at_end(), "wide ordered cursor before end");

      // Out-of-order miss does not rescan consumed fields.
      const auto passed = lookup.find_field("id");
      check(!passed.has_value(), "wide ordered passed key");
      if (!passed) {
        check_eq(passed.error().code, error_code::missing_key);
      }
      check_eq(lookup.position(), static_cast<std::size_t>(field_count));
      check(lookup.at_end(), "wide ordered cursor at end");

      // Unordered lookups from the end rewind and find the same fields.
      const auto unordered_id = lookup.find_field_unordered("id");
      check(unordered_id.has_value(), "wide unordered id");
      if (unordered_id) {
        check_eq(*unordered_id->get_int64(), std::int64_t{41});
      }
      check_eq(lookup.position(), std::size_t{1});
      const auto unordered_status = lookup.find_field_unordered("status");
      check(unordered_status.has_value(), "wide unordered status");
      if (unordered_status) {
        check_eq(*unordered_status->get_string(),
                 std::string_view{"active"});
      }
      check_eq(lookup.position(), std::size_t{64});

      // Misses on wide objects leave the cursor at the end.
      const auto wide_missing = lookup.find_field("absent");
      check(!wide_missing.has_value(), "wide missing key");
      if (!wide_missing) {
        check_eq(wide_missing.error().code, error_code::missing_key);
        check_eq(wide_missing.error().message,
                 std::string{"missing key 'absent'"});
      }
      check_eq(lookup.position(), static_cast<std::size_t>(field_count));
      lookup.rewind();
      check_eq(lookup.position(), std::size_t{0});
      const auto wide_attr = lookup.find_field_unordered("attr_35");
      check(wide_attr.has_value(), "wide unordered nested field");
      if (wide_attr) {
        check(wide_attr->is_object(), "wide nested field is object");
        check_eq(wide_attr->size(), std::size_t{1});
      }
    }};


// @test ondemand.audit.document_move_handle_lifetime
[[maybe_unused]] static const registrar test_ondemand_document_move_handles{
    "ondemand.audit.document_move_handle_lifetime", [] {
      const std::string input =
          "{\"x\":1,\"name\":\"a-long-name-value-for-handle-lifetime-"
          "0123456789\",\"esc\":\"line\\nnext\",\"arr\":[10,20,30],"
          "\"obj\":{\"k\":\"v\",\"n\":2}}";
      const std::string_view long_name =
          "a-long-name-value-for-handle-lifetime-0123456789";
      const auto expect_invalid_value = [](const value& handle) {
        check(!handle.valid(), "invalidated value is not valid");
        check(handle.failed(), "invalidated value failed");
        check(handle.type() == kind::null_value,
              "invalidated value type is null");
        check(!handle.is_null(), "invalidated value is not null");
        check_eq(handle.offset(), std::size_t{0});
        check(handle.source().empty(), "invalidated value source empty");
        check(handle.current_location() == nullptr,
              "invalidated value location null");
        check(handle.raw().empty(), "invalidated value raw empty");
        check(handle.raw_string().empty(),
              "invalidated value raw string empty");
        check_eq(handle.as_int64(), std::int64_t{0});
        check_eq(handle.as_double(), 0.0);
        check(handle.as_string().empty(),
              "invalidated value string empty");
        check_eq(handle.as_bool(), false);
        check_eq(handle.size(), std::size_t{0});
        check(handle.empty(), "invalidated value empty");
        check_eq(handle.current_depth(), std::size_t{0});
        check(!handle.find("x").has_value(),
              "invalidated value find fails");
        check(!handle["x"].valid(), "invalidated value subscript invalid");
        const auto string_result = handle.get_string();
        check(!string_result.has_value(),
              "invalidated value get_string fails");
        const auto int_result = handle.get_int64();
        check(!int_result.has_value(),
              "invalidated value get_int64 fails");
      };

      // Move construction: handles follow the transferred tape.
      {
        document source = parse_doc(input);
        const value root = source.root();
        const value x = root["x"];
        const value name = root["name"];
        const value esc_value = root["esc"];
        const value array_value = root["arr"];
        const value object_value = root["obj"];
        auto array = array_value.elements();
        auto members = object_value.members();
        const raw_json_string raw_escaped =
            *esc_value.get_raw_json_string();
        object_lookup lookup = root.lookup();
        check_eq(root.current_depth(), std::size_t{0});
        check_eq(x.current_depth(), std::size_t{1});
        check_eq(object_value.current_depth(), std::size_t{1});
        check_eq(*lookup.find_field("x")->get_int64(), std::int64_t{1});

        document moved = std::move(source);
        check(!source.valid(), "move-constructed source invalid");
        check_eq(source.token_count(), std::size_t{0});
        check(!source.root().valid(), "moved-from root invalid");
        check(!source.root()["x"].valid(), "moved-from lookup invalid");

        check(moved.valid(), "move-constructed target valid");
        check_eq(moved.token_count(), std::size_t{18});
        check(root.valid(), "root handle follows move");
        check(x.valid(), "child handle follows move");
        check_eq(x.as_int64(), std::int64_t{1});
        value copied = x;
        value moved_handle = std::move(copied);
        check(copied.valid(), "moved-from value handle remains usable");
        check_eq(copied.as_int64(), std::int64_t{1});
        check_eq(moved_handle.as_int64(), std::int64_t{1});
        check_eq(x.current_depth(), std::size_t{1});
        const auto found = root.find("x");
        check(found.has_value(), "root find works after move");
        if (found) {
          check_eq(found->as_int64(), std::int64_t{1});
        }
        check(name.valid(), "name handle follows move");
        check_eq(name.as_string(), long_name);
        check_eq(esc_value.as_string(), std::string_view{"line\nnext"});
        check(raw_escaped.valid(), "raw handle follows move");
        check(raw_escaped.is_escaped(), "raw handle still escaped");
        check_eq(raw_escaped.raw(), std::string_view{"line\\nnext"});
        check_eq(raw_escaped.value(), std::string_view{"line\nnext"});
        check_eq(array.size(), std::size_t{3});
        check_eq(array.at(2).as_int64(), std::int64_t{30});
        std::int64_t array_sum = 0;
        for (const value item : array) {
          array_sum += item.as_int64();
        }
        check_eq(array_sum, std::int64_t{60});
        check_eq(members.size(), std::size_t{2});
        bool saw_k = false;
        for (const auto member : members) {
          if (member.key == "k") {
            check_eq(member.value.as_string(), std::string_view{"v"});
            saw_k = true;
          }
        }
        check(saw_k, "object view follows move");
        const auto name_again = lookup.find_field("name");
        check(name_again.has_value(), "lookup cursor follows move");
        if (name_again) {
          check_eq(name_again->as_string(), long_name);
        }
        const auto object_again = lookup.find_field("obj");
        check(object_again.has_value(), "lookup finds object after move");
        if (object_again) {
          check_eq(object_again->current_depth(), std::size_t{1});
          check_eq((*object_again)["n"].as_int64(), std::int64_t{2});
        }
      }

      // Moved-from destruction: handles stay valid while the destination is
      // alive, then become safely inspectable invalid handles.
      {
        document destination;
        value root;
        value number;
        value text;
        value escaped_value;
        raw_json_string raw;
        auto array = root["arr"].elements();
        object_lookup lookup;
        {
          document source = parse_doc(input);
          root = source.root();
          number = root["x"];
          text = root["name"];
          escaped_value = root["esc"];
          raw = *escaped_value.get_raw_json_string();
          array = root["arr"].elements();
          lookup = root.lookup();
          destination = std::move(source);
        }
        check(destination.valid(), "destination holds moved tape");
        check(number.valid(), "handle survives moved-from destruction");
        check_eq(number.as_int64(), std::int64_t{1});
        check_eq(text.as_string(), long_name);
        check_eq(escaped_value.as_string(), std::string_view{"line\nnext"});
        check(raw.valid(), "raw handle survives moved-from destruction");
        check_eq(raw.value(), std::string_view{"line\nnext"});
        check_eq(array.size(), std::size_t{3});
        check_eq(array.at(1).as_int64(), std::int64_t{20});
        const auto found = lookup.find_field("x");
        check(found.has_value(), "lookup survives moved-from destruction");
        if (found) {
          check_eq(found->as_int64(), std::int64_t{1});
        }
      }
      // The handles above are destroyed with their scope; check explicit
      // outliving handles through move assignment and target destruction.
      {
        value stale_root;
        value stale_number;
        value stale_text;
        raw_json_string stale_raw;
        auto stale_array = stale_root["arr"].elements();
        object_lookup stale_lookup;
        {
          document target = parse_doc(
              R"({"t":10,"arr":[9],"str":"target","obj":{"k":1}})");
          document source = parse_doc(input);
          value source_root = source.root();
          value source_number = source_root["x"];
          value source_text = source_root["name"];
          auto source_array = source_root["arr"].elements();
          object_lookup source_lookup = source_root.lookup();

          const value target_root = target.root();
          const value target_t = target_root["t"];
          const raw_json_string target_raw =
              *target_root["str"].get_raw_json_string();
          auto target_array = target_root["arr"].elements();
          auto target_members = target_root["obj"].members();
          object_lookup target_lookup = target_root.lookup();
          auto target_array_iter = target_array.begin();
          auto target_member_iter = target_members.begin();

          target = std::move(source);
          check(!source.valid(), "move-assigned source invalid");
          check(!source.root().valid(), "move-assigned source root invalid");
          check(target.valid(), "move-assigned target valid");

          // Source handles follow moved storage.
          check(source_root.valid(), "source root follows move assignment");
          check(source_number.valid(), "source number follows move assignment");
          check_eq(source_number.as_int64(), std::int64_t{1});
          check_eq(source_text.as_string(), long_name);
          check_eq(source_array.size(), std::size_t{3});
          check_eq(source_array.at(0).as_int64(), std::int64_t{10});
          const auto source_found = source_lookup.find_field("x");
          check(source_found.has_value(), "source lookup follows assignment");
          if (source_found) {
            check_eq(source_found->as_int64(), std::int64_t{1});
          }
          check_eq(target.root()["name"].as_string(), long_name);
          check_eq(target.root()["x"].as_int64(), std::int64_t{1});

          // Target handles are deterministically invalidated.
          expect_invalid_value(target_root);
          expect_invalid_value(target_t);
          expect_invalid_value(target_array.at(0));
          check(!target_raw.valid(), "target raw string invalidated");
          check(!target_raw.is_escaped(), "target raw escaped invalidated");
          check(target_raw.raw().empty(), "target raw string raw empty");
          check(target_raw.value().empty(), "target raw string value empty");
          check_eq(target_array.size(), std::size_t{0});
          check(target_array.empty(), "target array view invalidated empty");
          check(target_array.begin() == target_array.end(),
                "target array view invalidated range empty");
          check_eq(target_members.size(), std::size_t{0});
          check(target_members.empty(),
                "target object view invalidated empty");
          check(target_members.begin() == target_members.end(),
                "target object view invalidated range empty");
          const auto stale_member = *target_member_iter;
          check(stale_member.key.empty(),
                "stale object iterator key empty");
          check(!stale_member.value.valid(),
                "stale object iterator value invalid");
          ++target_member_iter;
          check(!target_lookup.valid(), "target lookup invalidated");
          check(!target_lookup.is_object(),
                "target lookup invalidated not object");
          check_eq(target_lookup.size(), std::size_t{0});
          check_eq(target_lookup.position(), std::size_t{0});
          check(target_lookup.at_end(), "target lookup invalidated at end");
          const auto stale_miss = target_lookup.find_field("t");
          check(!stale_miss.has_value(), "invalidated lookup misses");
          if (!stale_miss) {
            check_eq(stale_miss.error().code, error_code::type_mismatch);
            check_eq(stale_miss.error().message,
                     std::string{"expected object"});
            check_eq(stale_miss.error().offset, std::size_t{0});
            check(stale_miss.error().path.empty(),
                  "invalidated lookup error path empty");
          }
          const value dereferenced = *target_array_iter;
          check(!dereferenced.valid(),
                "stale target array iterator dereference invalid");
          ++target_array_iter;
          check(true, "stale target array iterator increment safe");
          target_lookup.rewind();
          check_eq(target_lookup.position(), std::size_t{0});

          // Self move assignment preserves the destination and its handles.
          document* const self = &target;
          target = std::move(*self);
          check(target.valid(), "self move assignment keeps target valid");
          check_eq(target.root()["x"].as_int64(), std::int64_t{1});
          check(source_number.valid(), "self move keeps source handles valid");
          check_eq(source_number.as_int64(), std::int64_t{1});

          stale_root = source_root;
          stale_number = source_number;
          stale_text = source_text;
          stale_raw = *source_text.get_raw_json_string();
          stale_array = source_root["arr"].elements();
          stale_lookup = source_root.lookup();
        }
        check(!stale_root.valid(), "handle invalid after owner destruction");
        expect_invalid_value(stale_number);
        expect_invalid_value(stale_text);
        check(!stale_raw.valid(), "raw handle invalid after owner destruction");
        check_eq(stale_array.size(), std::size_t{0});
        check(!stale_lookup.valid(),
              "lookup handle invalid after owner destruction");
        const auto dead_miss = stale_lookup.find_field("x");
        check(!dead_miss.has_value(), "lookup after owner destruction fails");
        if (!dead_miss) {
          check_eq(dead_miss.error().code, error_code::type_mismatch);
          check_eq(dead_miss.error().message, std::string{"expected object"});
        }
      }

      // Owning document move construction and assignment rebind the input and
      // update handle owners to the destination storage.
      {
        const std::string long_input =
            "{\"id\":123,\"name\":\"a-long-owning-document-with-enough-bytes-"
            "to-avoid-short-string-optimization\",\"arr\":[1,2],"
            "\"obj\":{\"k\":\"v\"},\"esc\":\"a\\nb\"}";
        const std::string_view long_owned_name =
            "a-long-owning-document-with-enough-bytes-"
            "to-avoid-short-string-optimization";
        auto owned_result =
            reflect::json::ondemand::parse_owning(std::string{long_input});
        check(owned_result.has_value(), "owning parse for handle moves");
        if (!owned_result) {
          return;
        }
        owning_document owned = std::move(*owned_result);
        const value owned_root = owned.root();
        const value owned_name = owned_root["name"];
        const value owned_array_value = owned_root["arr"];
        const value owned_esc_value = owned_root["esc"];
        auto owned_array = owned_array_value.elements();
        auto owned_members = owned_root.members();
        const raw_json_string owned_escaped =
            *owned_esc_value.get_raw_json_string();
        object_lookup owned_lookup = owned_root.lookup();
        const auto owned_id = owned_lookup.find_field("id");
        check(owned_id.has_value(), "owning lookup finds id");
        if (owned_id) {
          check_eq(*owned_id->get_int64(), std::int64_t{123});
        }

        owning_document moved_owned = std::move(owned);
        check(!owned.root().valid(), "moved-from owning root invalid");
        check(moved_owned.root().valid(), "moved owning root valid");
        check(owned_root.valid(), "owning root handle follows move");
        check_eq(owned_name.as_string(), long_owned_name);
        check(owned_name.as_string().data() >= moved_owned.input().data() &&
                  owned_name.as_string().data() <
                      moved_owned.input().data() + moved_owned.input().size(),
              "moved owning name points into destination storage");
        check_eq(owned_array.size(), std::size_t{2});
        check_eq(owned_array.at(1).as_int64(), std::int64_t{2});
        check_eq(owned_members.size(), std::size_t{5});
        check(owned_escaped.valid(), "owning raw handle follows move");
        check_eq(owned_escaped.value(), std::string_view{"a\nb"});
        check(owned_lookup.valid(), "owning lookup follows move");
        const auto owned_name_result = owned_lookup.find_field("name");
        check(owned_name_result.has_value(), "owning lookup finds name");
        if (owned_name_result) {
          check_eq(owned_name_result->as_string(), long_owned_name);
        }

        auto other = reflect::json::ondemand::parse_owning(
            std::string{R"({"other":7,"arr":[5],"name":"other"})"});
        check(other.has_value(), "second owning parse");
        if (other) {
          owning_document assigned = std::move(*other);
          const value other_root = assigned.root();
          const value other_number = other_root["other"];
          const raw_json_string other_raw =
              *other_root["name"].get_raw_json_string();
          auto other_array = other_root["arr"].elements();
          object_lookup other_lookup = other_root.lookup();
          const auto other_found = other_lookup.find_field("other");
          check(other_found.has_value(), "second owning lookup finds other");
          if (other_found) {
            check_eq(*other_found->get_int64(), std::int64_t{7});
          }

          assigned = std::move(moved_owned);
          check(!moved_owned.root().valid(),
                "move-assigned owning source invalid");
          check(assigned.root().valid(), "move-assigned owning target valid");
          check_eq(assigned.root()["id"].as_int64(), std::int64_t{123});
          check(owned_root.valid(), "owning root follows move assignment");
          check_eq(owned_name.as_string(), long_owned_name);
          check(owned_name.as_string().data() >= assigned.input().data() &&
                    owned_name.as_string().data() <
                        assigned.input().data() + assigned.input().size(),
                "assigned owning name points into destination storage");
          check_eq(owned_array.at(1).as_int64(), std::int64_t{2});
          check(owned_lookup.valid(), "owning lookup follows assignment");
          owned_lookup.rewind();
          const auto reassigned_id = owned_lookup.find_field("id");
          check(reassigned_id.has_value(),
                "owning lookup finds id after assignment");
          if (reassigned_id) {
            check_eq(*reassigned_id->get_int64(), std::int64_t{123});
          }
          expect_invalid_value(other_root);
          expect_invalid_value(other_number);
          check(!other_raw.valid(), "overwritten owning raw invalidated");
          check_eq(other_array.size(), std::size_t{0});
          check(!other_lookup.valid(), "overwritten owning lookup invalidated");
        }

        // Short string input may relocate inline storage on move; handles
        // recompute views from the rebound destination input.
        auto short_parsed = reflect::json::ondemand::parse_owning(
            std::string{R"({"a":"xy","b":[1,2]})"});
        check(short_parsed.has_value(), "short owning parse");
        if (short_parsed) {
          owning_document short_owned = std::move(*short_parsed);
          const value short_a = short_owned.root()["a"];
          const value short_b = short_owned.root()["b"];
          const raw_json_string short_raw =
              *short_a.get_raw_json_string();
          auto short_array = short_b.elements();
          owning_document short_moved = std::move(short_owned);
          check(short_a.valid(), "short string handle follows move");
          check_eq(short_a.as_string(), std::string_view{"xy"});
          check(short_a.as_string().data() >= short_moved.input().data() &&
                    short_a.as_string().data() <
                        short_moved.input().data() +
                            short_moved.input().size(),
                "short moved string view points into destination");
          check(short_raw.valid(), "short raw handle follows move");
          check_eq(short_raw.raw(), std::string_view{"xy"});
          check_eq(short_raw.value(), std::string_view{"xy"});
          check_eq(short_array.size(), std::size_t{2});
          check_eq(short_array.at(1).as_int64(), std::int64_t{2});
        }
      }
    }};

// @test ondemand.owning_document.state_and_lookup_forwarding
[[maybe_unused]] static const registrar test_ondemand_owning_forwarding{
    "ondemand.owning_document.state_and_lookup_forwarding", [] {
      using reflect::engine::format::duplicate_keys;
      using reflect::engine::format::parse_options;
      const std::string input =
          R"({"id":7,"name":"box","":9,"nested":{"k":true}})";
      parse_options options;
      options.duplicates = duplicate_keys::first_wins;
      auto owned_result = reflect::json::ondemand::parse_owning(
          std::string{input}, options);
      check(owned_result.has_value(), "owning parse with options");
      if (!owned_result) {
        return;
      }
      owning_document owned = std::move(*owned_result);
      check(owned.valid(), "owning document valid");
      check_eq(owned.duplicate_policy(), duplicate_keys::first_wins);
      document borrowed = parse_doc(input);
      check_eq(owned.token_count(), borrowed.token_count());
      check_eq(owned.index().size(), owned.token_count());
      check_eq(owned.index().size(), borrowed.index().size());
      check(&owned.index() == &owned.as_document().index(),
            "owning index exposes internal tape");

      const auto found = owned.find_field("id");
      check(found.has_value() && found->valid(), "char-array find_field");
      if (found) {
        check_eq(*found->get_int64(), std::int64_t{7});
      }
      const auto found_unordered = owned.find_field_unordered("name");
      check(found_unordered.has_value(), "char-array unordered find_field");
      if (found_unordered) {
        check_eq(found_unordered->as_string(), std::string_view{"box"});
      }
      const auto via_string_view =
          owned.find_field(std::string_view{"id"});
      check(via_string_view.has_value(), "string_view find_field");
      if (via_string_view) {
        check_eq(*via_string_view->get_int64(), std::int64_t{7});
      }
      const auto empty_key = owned.find_field("");
      check(empty_key.has_value(), "char-array empty key find_field");
      if (empty_key) {
        check_eq(*empty_key->get_int64(), std::int64_t{9});
      }
      check(!owned.find_field("i").has_value(),
            "char-array find_field length is exact");
      check(!owned.find_field("missing").has_value(),
            "char-array find_field miss");
      check(!owned.find_field_unordered("missing").has_value(),
            "char-array unordered find_field miss");

      owning_document default_owned;
      check(!default_owned.valid(), "default owning document invalid");
      check_eq(default_owned.token_count(), std::size_t{0});
      check_eq(default_owned.index().size(), std::size_t{0});
      check_eq(default_owned.duplicate_policy(),
               duplicate_keys::last_wins);

      auto scalar_result =
          reflect::json::ondemand::parse_owning(std::string{"5"});
      check(scalar_result.has_value(), "scalar owning parse");
      if (scalar_result) {
        check(scalar_result->valid(), "scalar owning valid");
        check_eq(scalar_result->token_count(), std::size_t{1});
        check_eq(scalar_result->index().size(), std::size_t{1});
        check(!scalar_result->find_field("x").has_value(),
              "scalar owning char-array find_field miss");
      }
    }};

// @test ondemand.audit.control_slot_reuse_invalidates_stale_handles
[[maybe_unused]] static const registrar test_ondemand_control_slot_reuse{
    "ondemand.audit.control_slot_reuse_invalidates_stale_handles", [] {
      value stale_root;
      value stale_number;
      {
        document doc = parse_doc(R"({"a":1,"b":"x"})");
        stale_root = doc.root();
        stale_number = stale_root["a"];
        check_eq(stale_number.as_int64(), std::int64_t{1});
      }
      check(!stale_root.valid(), "stale root invalid after destruction");
      check(!stale_number.valid(), "stale number invalid after destruction");
      for (int iteration = 0; iteration < 8; ++iteration) {
        document fresh = parse_doc(R"({"a":2,"b":"y"})");
        check_eq(fresh.root()["a"].as_int64(), std::int64_t{2});
        check(!stale_root.valid(), "stale root stays invalid after reuse");
        check(!stale_number.valid(), "stale number stays invalid after reuse");
        check_eq(stale_number.as_int64(), std::int64_t{0});
      }
    }};

}  // namespace
