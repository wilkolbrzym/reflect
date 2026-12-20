#include <cstddef>
#include <cstdint>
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
using reflect::engine::field;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

std::string json_of(const auto& value) {
  return reflect::json::stringify(value);
}

template <class T>
T parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse<T>(input);
  if (!parsed) {
    fail("expected parse to succeed for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

struct reflection_address_t {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const reflection_address_t&) {
  return std::tuple{
      field{"city", &reflection_address_t::city},
      field{"zip", &reflection_address_t::zip},
  };
}

struct reflection_person_t {
  std::string name;
  int age = 0;
  double score = 0.0;
  bool active = false;
  std::vector<int> scores;
  std::optional<std::string> nickname;
  reflection_address_t address;
};

auto reflect_fields(const reflection_person_t&) {
  return std::tuple{
      field{"name", &reflection_person_t::name},
      field{"age", &reflection_person_t::age},
      field{"score", &reflection_person_t::score},
      field{"active", &reflection_person_t::active},
      field{"scores", &reflection_person_t::scores},
      field{"nickname", &reflection_person_t::nickname},
      field{"address", &reflection_person_t::address},
  };
}

struct reflection_empty_t {};

auto reflect_fields(const reflection_empty_t&) { return std::tuple<>{}; }

struct reflection_unsigned_t {
  unsigned int count = 0;
};

auto reflect_fields(const reflection_unsigned_t&) {
  return std::tuple{field{"count", &reflection_unsigned_t::count}};
}

struct reflection_nested_optional_t {
  std::optional<reflection_address_t> address;
};

auto reflect_fields(const reflection_nested_optional_t&) {
  return std::tuple{field{"address", &reflection_nested_optional_t::address}};
}

// @test reflection.stringify.basic_struct
[[maybe_unused]] static const registrar test_reflection_stringify_basic_struct{
    "reflection.stringify.basic_struct", [] {
      const reflection_address_t address{"Warsaw", 12345};
      check_eq(json_of(address), std::string{R"json({"city":"Warsaw","zip":12345})json"});
    }};

// @test reflection.stringify.nested_struct
[[maybe_unused]] static const registrar test_reflection_stringify_nested_struct{
    "reflection.stringify.nested_struct", [] {
      const reflection_person_t person{
          "Alice", 30, 9.5, true, {1, 2, 3}, std::string{"Ali"},
          reflection_address_t{"Krakow", 30000}};
      const std::string text = json_of(person);
      check_eq(
          text,
          std::string{R"json({"name":"Alice","age":30,"score":9.5,"active":true,"scores":[1,2,3],"nickname":"Ali","address":{"city":"Krakow","zip":30000}})json"});
    }};

// @test reflection.stringify.optional_null
[[maybe_unused]] static const registrar test_reflection_stringify_optional_null{
    "reflection.stringify.optional_null", [] {
      const reflection_person_t person{"Bob", 20, 0.0, false, {}, std::nullopt,
                                       reflection_address_t{"Gdansk", 80000}};
      check(json_of(person).find(R"json("nickname":null)json") !=
                std::string::npos,
            "missing optional serializes as null");
    }};

// @test reflection.stringify.empty_struct
[[maybe_unused]] static const registrar test_reflection_stringify_empty_struct{
    "reflection.stringify.empty_struct", [] {
      check_eq(json_of(reflection_empty_t{}), std::string{"{}"});
    }};

// @test reflection.parse.basic_struct
[[maybe_unused]] static const registrar test_reflection_parse_basic_struct{
    "reflection.parse.basic_struct", [] {
      const auto address = parse_ok<reflection_address_t>(
          R"json({"city":"Warsaw","zip":12345})json");
      check_eq(address.city, std::string{"Warsaw"});
      check_eq(address.zip, 12345);
    }};

// @test reflection.parse.nested_struct_roundtrip
[[maybe_unused]] static const registrar test_reflection_parse_nested_struct_roundtrip{
    "reflection.parse.nested_struct_roundtrip", [] {
      const reflection_person_t input{
          "Alice", 30, 9.5, true, {1, 2, 3}, std::string{"Ali"},
          reflection_address_t{"Krakow", 30000}};
      const reflection_person_t output =
          parse_ok<reflection_person_t>(json_of(input));
      check_eq(output.name, input.name);
      check_eq(output.age, input.age);
      check_eq(output.score, input.score);
      check_eq(output.active, input.active);
      check_eq(output.scores, input.scores);
      check_eq(output.nickname, input.nickname);
      check_eq(output.address.city, input.address.city);
      check_eq(output.address.zip, input.address.zip);
    }};

// @test reflection.parse.optional_missing
[[maybe_unused]] static const registrar test_reflection_parse_optional_missing{
    "reflection.parse.optional_missing", [] {
      const auto person = parse_ok<reflection_person_t>(
          R"json({"name":"Bob","age":20,"score":1.0,"active":false,"scores":[],"address":{"city":"Gdansk","zip":1}})json");
      check(!person.nickname.has_value(), "missing optional is nullopt");
    }};

// @test reflection.parse.optional_present
[[maybe_unused]] static const registrar test_reflection_parse_optional_present{
    "reflection.parse.optional_present", [] {
      const auto person = parse_ok<reflection_person_t>(
          R"json({"name":"Bob","age":20,"score":1.0,"active":false,"scores":[],"nickname":"Bobby","address":{"city":"Gdansk","zip":1}})json");
      check(person.nickname.has_value(), "optional present");
      check_eq(*person.nickname, std::string{"Bobby"});
    }};

// @test reflection.parse.extra_fields_ignored
[[maybe_unused]] static const registrar test_reflection_parse_extra_fields_ignored{
    "reflection.parse.extra_fields_ignored", [] {
      const auto address = parse_ok<reflection_address_t>(
          R"json({"city":"Warsaw","zip":12345,"country":"PL","extra":[1,2]})json");
      check_eq(address.city, std::string{"Warsaw"});
      check_eq(address.zip, 12345);
    }};

// @test reflection.parse.integer_into_double
[[maybe_unused]] static const registrar test_reflection_parse_integer_into_double{
    "reflection.parse.integer_into_double", [] {
      const auto person = parse_ok<reflection_person_t>(
          R"json({"name":"A","age":1,"score":10,"active":true,"scores":[],"address":{"city":"X","zip":2}})json");
      check_eq(person.score, 10.0);
    }};

// @test reflection.parse.empty_struct
[[maybe_unused]] static const registrar test_reflection_parse_empty_struct{
    "reflection.parse.empty_struct", [] {
      const reflection_empty_t value = parse_ok<reflection_empty_t>("{}");
      static_cast<void>(value);
      check(true, "empty struct parsed");
    }};

// @test reflection.error.missing_field
[[maybe_unused]] static const registrar test_reflection_error_missing_field{
    "reflection.error.missing_field", [] {
      auto parsed = reflect::json::parse<reflection_address_t>(R"json({"city":"X"})json");
      check(!parsed, "missing field fails");
      if (parsed) {
        return;
      }
      check_eq(parsed.error().offset, std::size_t{0});
      check(parsed.error().message.find("missing field 'zip'") !=
                std::string::npos,
            "error names missing field");
    }};

// @test reflection.error.wrong_scalar_type
[[maybe_unused]] static const registrar test_reflection_error_wrong_scalar_type{
    "reflection.error.wrong_scalar_type", [] {
      auto parsed = reflect::json::parse<reflection_address_t>(
          R"json({"city":"X","zip":"not-an-int"})json");
      check(!parsed, "wrong field type fails");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("field 'zip'") != std::string::npos,
            "error names field");
      check(parsed.error().message.find("expected integer") !=
                std::string::npos,
            "error names expected type");
    }};

// @test reflection.error.int_out_of_range
[[maybe_unused]] static const registrar test_reflection_error_int_out_of_range{
    "reflection.error.int_out_of_range", [] {
      auto parsed = reflect::json::parse<reflection_address_t>(
          R"json({"city":"X","zip":9223372036854775807})json");
      check(!parsed, "out-of-range int fails");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("integer out of range") !=
                std::string::npos,
            "range error");
    }};

// @test reflection.error.unsigned_negative
[[maybe_unused]] static const registrar test_reflection_error_unsigned_negative{
    "reflection.error.unsigned_negative", [] {
      auto parsed = reflect::json::parse<reflection_unsigned_t>(
          R"json({"count":-1})json");
      check(!parsed, "negative unsigned fails");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("integer out of range") !=
                std::string::npos,
            "range error");
    }};

// @test reflection.error.bool_from_int
[[maybe_unused]] static const registrar test_reflection_error_bool_from_int{
    "reflection.error.bool_from_int", [] {
      auto parsed = reflect::json::parse<reflection_person_t>(
          R"json({"name":"A","age":1,"score":1.0,"active":1,"scores":[],"address":{"city":"X","zip":2}})json");
      check(!parsed, "bool field rejects integer");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("expected boolean") !=
                std::string::npos,
            "bool type error");
    }};

// @test reflection.error.vector_element_wrong_type
[[maybe_unused]] static const registrar test_reflection_error_vector_element_wrong_type{
    "reflection.error.vector_element_wrong_type", [] {
      auto parsed = reflect::json::parse<reflection_address_t>(
          R"json({"city":"X","zip":1})json");
      check(parsed.has_value(), "sanity");
      auto bad = reflect::json::parse<reflection_person_t>(
          R"json({"name":"A","age":1,"score":1.0,"active":true,"scores":[1,"two"],"address":{"city":"X","zip":2}})json");
      check(!bad, "bad vector element fails");
      if (bad) {
        return;
      }
      check(bad.error().message.find("field 'scores'") != std::string::npos,
            "vector field named");
      check(bad.error().message.find("expected integer") != std::string::npos,
            "vector element type error");
    }};

// @test reflection.error.nested_field_error
[[maybe_unused]] static const registrar test_reflection_error_nested_field_error{
    "reflection.error.nested_field_error", [] {
      auto parsed = reflect::json::parse<reflection_person_t>(
          R"json({"name":"A","age":1,"score":1.0,"active":true,"scores":[],"address":{"city":"X","zip":"bad"}})json");
      check(!parsed, "nested error fails");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("field 'address'") != std::string::npos,
            "outer field named");
      check(parsed.error().message.find("field 'zip'") != std::string::npos,
            "inner field named");
    }};

// @test reflection.error.object_required_for_struct
[[maybe_unused]] static const registrar test_reflection_error_object_required_for_struct{
    "reflection.error.object_required_for_struct", [] {
      auto parsed = reflect::json::parse<reflection_address_t>("[1,2]");
      check(!parsed, "array is not a struct");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("expected object") != std::string::npos,
            "object type error");
    }};

// @test reflection.error.array_required_for_vector
[[maybe_unused]] static const registrar test_reflection_error_array_required_for_vector{
    "reflection.error.array_required_for_vector", [] {
      auto parsed = reflect::json::parse<reflection_person_t>(
          R"json({"name":"A","age":1,"score":1.0,"active":true,"scores":42,"address":{"city":"X","zip":2}})json");
      check(!parsed, "scalar is not a vector");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("expected array") != std::string::npos,
            "array type error");
    }};

// @test reflection.error.string_required_for_string
[[maybe_unused]] static const registrar test_reflection_error_string_required_for_string{
    "reflection.error.string_required_for_string", [] {
      auto parsed = reflect::json::parse<reflection_address_t>(
          R"json({"city":123,"zip":1})json");
      check(!parsed, "number is not a string");
      if (parsed) {
        return;
      }
      check(parsed.error().message.find("expected string") != std::string::npos,
            "string type error");
    }};

// @test reflection.roundtrip.optional_nested_struct
[[maybe_unused]] static const registrar test_reflection_roundtrip_optional_nested_struct{
    "reflection.roundtrip.optional_nested_struct", [] {
      const reflection_nested_optional_t input{
          reflection_address_t{"Lodz", 90000}};
      const reflection_nested_optional_t output =
          parse_ok<reflection_nested_optional_t>(json_of(input));
      check(output.address.has_value(), "nested optional present");
      if (output.address) {
        check_eq(output.address->city, std::string{"Lodz"});
        check_eq(output.address->zip, 90000);
      }
    }};

// @test reflection.roundtrip.optional_nested_null
[[maybe_unused]] static const registrar test_reflection_roundtrip_optional_nested_null{
    "reflection.roundtrip.optional_nested_null", [] {
      const reflection_nested_optional_t input{std::nullopt};
      const reflection_nested_optional_t output =
          parse_ok<reflection_nested_optional_t>(json_of(input));
      check(!output.address.has_value(), "nested optional null");
    }};

// @test reflection.scalar.stringify_primitives
[[maybe_unused]] static const registrar test_reflection_scalar_stringify_primitives{
    "reflection.scalar.stringify_primitives", [] {
      check_eq(json_of(42), std::string{"42"});
      check_eq(json_of(true), std::string{"true"});
      check_eq(json_of(1.5), std::string{"1.5"});
      check_eq(json_of(std::string{"hi"}), std::string{R"json("hi")json"});
      check_eq(json_of(std::vector<int>{1, 2, 3}), std::string{"[1,2,3]"});
      check_eq(json_of(std::optional<int>{7}), std::string{"7"});
      check_eq(json_of(std::optional<int>{}), std::string{"null"});
    }};

// @test reflection.scalar.parse_primitives
[[maybe_unused]] static const registrar test_reflection_scalar_parse_primitives{
    "reflection.scalar.parse_primitives", [] {
      check_eq(parse_ok<int>("42"), 42);
      check_eq(parse_ok<bool>("true"), true);
      check_eq(parse_ok<double>("1.5"), 1.5);
      check_eq(parse_ok<std::string>(R"json("hi")json"), std::string{"hi"});
      check_eq(parse_ok<std::vector<int>>("[1,2,3]"),
               (std::vector<int>{1, 2, 3}));
      check_eq(parse_ok<std::optional<int>>("null"), std::optional<int>{});
      check_eq(parse_ok<std::optional<int>>("7"), std::optional<int>{7});
    }};

// @test reflection.document.to_from_document
[[maybe_unused]] static const registrar test_reflection_document_to_from_document{
    "reflection.document.to_from_document", [] {
      const reflection_address_t address{"Warsaw", 12345};
      const document doc = reflect::engine::to_document(address);
      auto parsed = reflect::engine::from_document<reflection_address_t>(doc);
      check(parsed.has_value(), "from_document succeeds");
      if (parsed) {
        check_eq(parsed->city, std::string{"Warsaw"});
        check_eq(parsed->zip, 12345);
      }
    }};

// @test reflection.roundtrip.large_vector
[[maybe_unused]] static const registrar test_reflection_roundtrip_large_vector{
    "reflection.roundtrip.large_vector", [] {
      reflection_person_t person{"A", 1, 1.0, true, {}, std::nullopt,
                                 reflection_address_t{"X", 2}};
      for (int i = 0; i < 100; ++i) {
        person.scores.push_back(i);
      }
      const reflection_person_t output =
          parse_ok<reflection_person_t>(json_of(person));
      check_eq(output.scores, person.scores);
    }};

// @test reflection.roundtrip.string_with_escapes
[[maybe_unused]] static const registrar test_reflection_roundtrip_string_with_escapes{
    "reflection.roundtrip.string_with_escapes", [] {
      reflection_address_t address{"line1\nline2\t\"quoted\"", 1};
      const reflection_address_t output =
          parse_ok<reflection_address_t>(json_of(address));
      check_eq(output.city, address.city);
    }};

// @test reflection.optional.null_field_roundtrip
[[maybe_unused]] static const registrar test_reflection_optional_null_field_roundtrip{
    "reflection.optional.null_field_roundtrip", [] {
      const reflection_nested_optional_t input{std::nullopt};
      check_eq(json_of(input), std::string{R"json({"address":null})json"});
    }};

}  // namespace
