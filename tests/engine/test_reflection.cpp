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

import reflect;
import reflect.test.harness;

using reflect::engine::builder;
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

struct reflection_dispatch_t {
  int aa = 0;
  int ab = 0;
  std::string ac;
  int zz = 0;
};

auto reflect_fields(const reflection_dispatch_t&) {
  return std::tuple{
      field{"aa", &reflection_dispatch_t::aa},
      field{"ab", &reflection_dispatch_t::ab},
      field{"ac", &reflection_dispatch_t::ac},
      field{"zz", &reflection_dispatch_t::zz},
  };
}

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

struct reflection_c2_bounds_t {
  std::int8_t tiny = 0;
  std::uint8_t utiny = 0;
  std::int64_t wide = 0;
  std::uint64_t uwide = 0;
  float ratio = 0.0F;
  long double precise = 0.0L;
};

auto reflect_fields(const reflection_c2_bounds_t&) {
  return std::tuple{
      field{"tiny", &reflection_c2_bounds_t::tiny},
      field{"utiny", &reflection_c2_bounds_t::utiny},
      field{"wide", &reflection_c2_bounds_t::wide},
      field{"uwide", &reflection_c2_bounds_t::uwide},
      field{"ratio", &reflection_c2_bounds_t::ratio},
      field{"precise", &reflection_c2_bounds_t::precise},
  };
}

struct reflection_c2_float_t {
  double value = 0.0;
  float single = 0.0F;
};

auto reflect_fields(const reflection_c2_float_t&) {
  return std::tuple{
      field{"value", &reflection_c2_float_t::value},
      field{"single", &reflection_c2_float_t::single},
  };
}

struct reflection_c2_optional_t {
  std::optional<int> maybe_count;
  std::optional<std::string> maybe_name;
  std::optional<std::vector<int>> maybe_list;
};

auto reflect_fields(const reflection_c2_optional_t&) {
  return std::tuple{
      field{"maybe_count", &reflection_c2_optional_t::maybe_count},
      field{"maybe_name", &reflection_c2_optional_t::maybe_name},
      field{"maybe_list", &reflection_c2_optional_t::maybe_list},
  };
}

struct reflection_c2_vector_bool_t {
  std::vector<bool> flags;
};

auto reflect_fields(const reflection_c2_vector_bool_t&) {
  return std::tuple{field{"flags", &reflection_c2_vector_bool_t::flags}};
}

struct reflection_c2_outer_t {
  reflection_address_t address;
  int code = 0;
};

auto reflect_fields(const reflection_c2_outer_t&) {
  return std::tuple{
      field{"address", &reflection_c2_outer_t::address},
      field{"code", &reflection_c2_outer_t::code},
  };
}

struct reflection_c2_string_view_t {
  std::string_view text;
  int number = 0;
};

auto reflect_fields(const reflection_c2_string_view_t&) {
  return std::tuple{
      field{"text", &reflection_c2_string_view_t::text},
      field{"number", &reflection_c2_string_view_t::number},
  };
}

struct reflection_c2_batch_t {
  std::vector<reflection_address_t> addresses;
  std::vector<std::uint64_t> ids;
};

auto reflect_fields(const reflection_c2_batch_t&) {
  return std::tuple{
      field{"addresses", &reflection_c2_batch_t::addresses},
      field{"ids", &reflection_c2_batch_t::ids},
  };
}

struct reflection_c2_unsigned64_t {
  std::uint64_t value = 0;
};

auto reflect_fields(const reflection_c2_unsigned64_t&) {
  return std::tuple{field{"value", &reflection_c2_unsigned64_t::value}};
}

document reflection_c2_int_doc(std::int64_t input) {
  builder b;
  return b.finish(b.make_int64(input));
}

document reflection_c2_double_doc(double input) {
  builder b;
  return b.finish(b.make_double(input));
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

// @test reflection.c2.document_field_order_and_node_count
[[maybe_unused]] static const registrar test_reflection_c2_document_field_order_and_node_count{
    "reflection.c2.document_field_order_and_node_count", [] {
      const reflection_person_t input{
          "Alice", 30, 9.5, true, {1, 2, 3}, std::string{"Ali"},
          reflection_address_t{"Krakow", 30000}};
      const document doc = reflect::engine::to_document(input);
      check_eq(doc.node_count(), std::size_t{14});
      check(doc.capacity() >= doc.node_count(), "capacity covers requested size");
      const auto root = doc.root();
      check_eq(root.size(), std::size_t{7});
      check_eq(root.key_at(0), std::string_view{"name"});
      check_eq(root.key_at(1), std::string_view{"age"});
      check_eq(root.key_at(2), std::string_view{"score"});
      check_eq(root.key_at(3), std::string_view{"active"});
      check_eq(root.key_at(4), std::string_view{"scores"});
      check_eq(root.key_at(5), std::string_view{"nickname"});
      check_eq(root.key_at(6), std::string_view{"address"});
      check_eq(root["name"].as_string(), std::string_view{"Alice"});
      check(root["scores"].is_array(), "scores serialized as array");
      check_eq(root["scores"].size(), std::size_t{3});
      check_eq(root["address"]["city"].as_string(), std::string_view{"Krakow"});
      check_eq(root["address"]["zip"].as_int64(), std::int64_t{30000});
      auto parsed = reflect::engine::from_document<reflection_person_t>(doc);
      check(parsed.has_value(), "person read from document");
      if (parsed) {
        check_eq(parsed->name, input.name);
        check_eq(parsed->age, input.age);
        check_eq(parsed->score, input.score);
        check_eq(parsed->active, input.active);
        check_eq(parsed->scores, input.scores);
        check_eq(parsed->nickname, input.nickname);
        check_eq(parsed->address.city, input.address.city);
        check_eq(parsed->address.zip, input.address.zip);
      }
      const reflection_person_t no_nickname{
          "Bob", 20, 0.0, false, {}, std::nullopt,
          reflection_address_t{"Gdansk", 80000}};
      const document null_doc = reflect::engine::to_document(no_nickname);
      check(null_doc.root()["nickname"].is_null(), "nullopt serialized as null");
      auto parsed_null =
          reflect::engine::from_document<reflection_person_t>(null_doc);
      check(parsed_null.has_value(), "nullopt reads back");
      if (parsed_null) {
        check(!parsed_null->nickname.has_value(), "nullopt preserved");
      }
    }};

// @test reflection.c2.large_vector_and_batch_roundtrip
[[maybe_unused]] static const registrar test_reflection_c2_large_vector_and_batch_roundtrip{
    "reflection.c2.large_vector_and_batch_roundtrip", [] {
      std::vector<int> numbers;
      numbers.reserve(2000);
      for (int i = 0; i < 2000; ++i) {
        numbers.push_back(i * 7 - 500);
      }
      const document number_doc = reflect::engine::to_document(numbers);
      check_eq(number_doc.node_count(), std::size_t{2002});
      check(number_doc.capacity() >= std::size_t{2002}, "capacity covers requested size");
      check_eq(number_doc.root().size(), std::size_t{2000});
      check_eq(number_doc.root()[0].as_int64(), std::int64_t{-500});
      check_eq(number_doc.root()[1999].as_int64(), std::int64_t{13493});
      auto parsed_numbers = reflect::engine::from_document<std::vector<int>>(number_doc);
      check(parsed_numbers.has_value(), "large vector reads back");
      if (parsed_numbers) {
        check_eq(*parsed_numbers, numbers);
      }

      reflection_c2_batch_t batch;
      batch.addresses.reserve(120);
      batch.ids.reserve(120);
      for (int i = 0; i < 120; ++i) {
        batch.addresses.push_back(
            reflection_address_t{"city_" + std::to_string(i), i * 3});
        batch.ids.push_back(static_cast<std::uint64_t>(i) * 11);
      }
      const document batch_doc = reflect::engine::to_document(batch);
      check_eq(batch_doc.node_count(), std::size_t{484});
      check(batch_doc.capacity() >= std::size_t{484}, "capacity covers requested size");
      check_eq(batch_doc.root().size(), std::size_t{2});
      check_eq(batch_doc.root()["addresses"].size(), std::size_t{120});
      check_eq(batch_doc.root()["ids"].size(), std::size_t{120});
      check_eq(batch_doc.root()["addresses"][119]["city"].as_string(),
               std::string_view{"city_119"});
      auto parsed_batch = reflect::engine::from_document<reflection_c2_batch_t>(batch_doc);
      check(parsed_batch.has_value(), "batch reads back");
      if (parsed_batch) {
        check_eq(parsed_batch->addresses.size(), std::size_t{120});
        check_eq(parsed_batch->ids, batch.ids);
        check_eq(parsed_batch->addresses[0].city, std::string{"city_0"});
        check_eq(parsed_batch->addresses[119].zip, 119 * 3);
      }
    }};

// @test reflection.c2.unsigned_boundaries_and_messages
[[maybe_unused]] static const registrar test_reflection_c2_unsigned_boundaries_and_messages{
    "reflection.c2.unsigned_boundaries_and_messages", [] {
      auto negative = reflect::engine::from_document<unsigned int>(
          reflection_c2_int_doc(-1));
      check(!negative, "negative unsigned rejected");
      if (!negative) {
        check_eq(negative.error().offset, std::size_t{0});
        check_eq(negative.error().message, std::string{"integer out of range"});
      }
      constexpr std::int64_t max32 = 4294967295LL;
      auto max_unsigned = reflect::engine::from_document<unsigned int>(
          reflection_c2_int_doc(max32));
      check(max_unsigned.has_value(), "uint32 max accepted");
      if (max_unsigned) {
        check_eq(*max_unsigned, 4294967295U);
      }
      auto over_unsigned = reflect::engine::from_document<unsigned int>(
          reflection_c2_int_doc(max32 + 1));
      check(!over_unsigned, "uint32 overflow rejected");
      if (!over_unsigned) {
        check_eq(over_unsigned.error().message, std::string{"integer out of range"});
      }
      const std::uint64_t max64 = std::numeric_limits<std::uint64_t>::max();
      const document max64_doc = reflect::engine::to_document(max64);
      check(max64_doc.root().is_double(), "uint64 max encoded as double");
      check(std::isfinite(max64_doc.root().as_double()), "uint64 max double finite");
      auto read_max64 = reflect::engine::from_document<std::uint64_t>(max64_doc);
      check(!read_max64, "double does not read as integer");
      if (!read_max64) {
        check_eq(read_max64.error().message, std::string{"expected integer"});
      }
      const std::int64_t max_int64 = std::numeric_limits<std::int64_t>::max();
      const document edge_doc =
          reflect::engine::to_document(static_cast<std::uint64_t>(max_int64));
      check(edge_doc.root().is_int64(), "uint64 at int64 max stays integer");
      auto read_edge = reflect::engine::from_document<std::uint64_t>(edge_doc);
      check(read_edge.has_value(), "uint64 at int64 max reads back");
      if (read_edge) {
        check_eq(*read_edge, static_cast<std::uint64_t>(max_int64));
      }
      const document over_doc =
          reflect::engine::to_document(static_cast<std::uint64_t>(max_int64) + 1);
      check(over_doc.root().is_double(), "uint64 above int64 max becomes double");
      const reflection_c2_unsigned64_t field_input{max64};
      const document field_doc = reflect::engine::to_document(field_input);
      check(field_doc.root()["value"].is_double(), "uint64 field encoded as double");
      auto field_read =
          reflect::engine::from_document<reflection_c2_unsigned64_t>(field_doc);
      check(!field_read, "uint64 max field cannot read from double");
      if (!field_read) {
        check_eq(field_read.error().offset, std::size_t{0});
        check_eq(field_read.error().message,
                 std::string{"field 'value': expected integer"});
      }
    }};

// @test reflection.c2.integral_narrow_ranges
[[maybe_unused]] static const registrar test_reflection_c2_integral_narrow_ranges{
    "reflection.c2.integral_narrow_ranges", [] {
      auto i8_min = reflect::engine::from_document<std::int8_t>(
          reflection_c2_int_doc(-128));
      check(i8_min.has_value() && *i8_min == static_cast<std::int8_t>(-128),
            "int8 min accepted");
      auto i8_low = reflect::engine::from_document<std::int8_t>(
          reflection_c2_int_doc(-129));
      check(!i8_low, "int8 underflow rejected");
      auto i8_max = reflect::engine::from_document<std::int8_t>(
          reflection_c2_int_doc(127));
      check(i8_max.has_value() && *i8_max == static_cast<std::int8_t>(127),
            "int8 max accepted");
      auto i8_high = reflect::engine::from_document<std::int8_t>(
          reflection_c2_int_doc(128));
      check(!i8_high, "int8 overflow rejected");
      auto u8_max = reflect::engine::from_document<std::uint8_t>(
          reflection_c2_int_doc(255));
      check(u8_max.has_value() && *u8_max == static_cast<std::uint8_t>(255),
            "uint8 max accepted");
      auto u8_high = reflect::engine::from_document<std::uint8_t>(
          reflection_c2_int_doc(256));
      check(!u8_high, "uint8 overflow rejected");
      auto u8_neg = reflect::engine::from_document<std::uint8_t>(
          reflection_c2_int_doc(-1));
      check(!u8_neg, "uint8 negative rejected");
      auto i16_min = reflect::engine::from_document<std::int16_t>(
          reflection_c2_int_doc(-32768));
      check(i16_min.has_value() &&
                *i16_min == static_cast<std::int16_t>(-32768),
            "int16 min accepted");
      auto i16_low = reflect::engine::from_document<std::int16_t>(
          reflection_c2_int_doc(-32769));
      check(!i16_low, "int16 underflow rejected");
      auto u16_max = reflect::engine::from_document<std::uint16_t>(
          reflection_c2_int_doc(65535));
      check(u16_max.has_value() && *u16_max == static_cast<std::uint16_t>(65535),
            "uint16 max accepted");
      auto u16_high = reflect::engine::from_document<std::uint16_t>(
          reflection_c2_int_doc(65536));
      check(!u16_high, "uint16 overflow rejected");
      if (!u16_high) {
        check_eq(u16_high.error().offset, std::size_t{0});
        check_eq(u16_high.error().message, std::string{"integer out of range"});
      }
    }};

// @test reflection.c2.int64_limits_and_wrong_types
[[maybe_unused]] static const registrar test_reflection_c2_int64_limits_and_wrong_types{
    "reflection.c2.int64_limits_and_wrong_types", [] {
      constexpr std::int64_t minimum = std::numeric_limits<std::int64_t>::min();
      constexpr std::int64_t maximum = std::numeric_limits<std::int64_t>::max();
      const document min_doc = reflect::engine::to_document(minimum);
      const document max_doc = reflect::engine::to_document(maximum);
      check_eq(min_doc.root().as_int64(), minimum);
      check_eq(max_doc.root().as_int64(), maximum);
      check(min_doc.root().is_int64(), "int64 min document integer");
      check(max_doc.root().is_int64(), "int64 max document integer");
      auto read_min = reflect::engine::from_document<std::int64_t>(min_doc);
      auto read_max = reflect::engine::from_document<std::int64_t>(max_doc);
      check(read_min.has_value() && *read_min == minimum, "int64 min roundtrip");
      check(read_max.has_value() && *read_max == maximum, "int64 max roundtrip");
      auto narrow_max = reflect::engine::from_document<int>(max_doc);
      check(!narrow_max, "int overflow from int64 max");
      if (!narrow_max) {
        check_eq(narrow_max.error().offset, std::size_t{0});
        check_eq(narrow_max.error().message, std::string{"integer out of range"});
      }
      auto narrow_min = reflect::engine::from_document<int>(min_doc);
      check(!narrow_min, "int underflow from int64 min");
      if (!narrow_min) {
        check_eq(narrow_min.error().message, std::string{"integer out of range"});
      }
      auto from_double =
          reflect::engine::from_document<std::int64_t>(reflection_c2_double_doc(1.0));
      check(!from_double, "double rejected for integer");
      if (!from_double) {
        check_eq(from_double.error().offset, std::size_t{0});
        check_eq(from_double.error().message, std::string{"expected integer"});
      }
      builder b;
      const document bool_doc = b.finish(b.make_bool(true));
      auto from_bool = reflect::engine::from_document<std::int64_t>(bool_doc);
      check(!from_bool, "bool rejected for integer");
      if (!from_bool) {
        check_eq(from_bool.error().message, std::string{"expected integer"});
      }
      const document null_doc;
      auto from_null = reflect::engine::from_document<std::int64_t>(null_doc);
      check(!from_null, "null rejected for integer");
      if (!from_null) {
        check_eq(from_null.error().message, std::string{"expected integer"});
      }
    }};

// @test reflection.c2.nonfinite_build_and_read
[[maybe_unused]] static const registrar test_reflection_c2_nonfinite_build_and_read{
    "reflection.c2.nonfinite_build_and_read", [] {
      const double inf = std::numeric_limits<double>::infinity();
      const double nan = std::numeric_limits<double>::quiet_NaN();
      const float finf = std::numeric_limits<float>::infinity();
      const document inf_doc = reflect::engine::to_document(inf);
      const document nan_doc = reflect::engine::to_document(nan);
      const document finf_doc = reflect::engine::to_document(finf);
      const document ninf_doc = reflect::engine::to_document(-inf);
      check(inf_doc.root().is_null(), "double inf builds null");
      check(nan_doc.root().is_null(), "double nan builds null");
      check(finf_doc.root().is_null(), "float inf builds null");
      check(ninf_doc.root().is_null(), "negative inf builds null");
      check_eq(inf_doc.node_count(), std::size_t{2});
      check_eq(nan_doc.node_count(), std::size_t{2});
      const reflection_c2_float_t nonfinite{inf, finf};
      const document struct_doc = reflect::engine::to_document(nonfinite);
      check(struct_doc.root()["value"].is_null(), "nonfinite double field null");
      check(struct_doc.root()["single"].is_null(), "nonfinite float field null");
      auto parsed = reflect::engine::from_document<reflection_c2_float_t>(struct_doc);
      check(!parsed, "null field rejected for floating");
      if (!parsed) {
        check_eq(parsed.error().offset, std::size_t{0});
        check_eq(parsed.error().message,
                 std::string{"field 'value': expected number"});
      }
      auto read_inf = reflect::engine::from_document<double>(
          reflection_c2_double_doc(inf));
      check(!read_inf, "inf document rejected for double");
      if (!read_inf) {
        check_eq(read_inf.error().offset, std::size_t{0});
        check_eq(read_inf.error().message, std::string{"number out of range"});
      }
      auto read_nan = reflect::engine::from_document<float>(
          reflection_c2_double_doc(nan));
      check(!read_nan, "nan document rejected for float");
      if (!read_nan) {
        check_eq(read_nan.error().message, std::string{"number out of range"});
      }
      auto read_ld = reflect::engine::from_document<long double>(
          reflection_c2_double_doc(inf));
      check(!read_ld, "inf document rejected for long double");
      if (!read_ld) {
        check_eq(read_ld.error().message, std::string{"number out of range"});
      }
      const document max_doc =
          reflect::engine::to_document(std::numeric_limits<double>::max());
      check_eq(max_doc.root().as_double(), std::numeric_limits<double>::max());
      const document float_doc = reflect::engine::to_document(1.25F);
      auto read_float = reflect::engine::from_document<float>(float_doc);
      check(read_float.has_value() && *read_float == 1.25F, "finite float roundtrip");
      const document integer_doc = reflection_c2_int_doc(7);
      auto mixed = reflect::engine::from_document<double>(integer_doc);
      check(mixed.has_value() && *mixed == 7.0, "integer reads as double");
      builder b;
      const document bool_doc = b.finish(b.make_bool(false));
      auto from_bool = reflect::engine::from_document<double>(bool_doc);
      check(!from_bool, "bool rejected for floating");
      if (!from_bool) {
        check_eq(from_bool.error().message, std::string{"expected number"});
      }
    }};

// @test reflection.c2.optional_missing_null_and_roundtrip
[[maybe_unused]] static const registrar test_reflection_c2_optional_missing_null_and_roundtrip{
    "reflection.c2.optional_missing_null_and_roundtrip", [] {
      const reflection_c2_optional_t empty;
      const document empty_doc = reflect::engine::to_document(empty);
      check_eq(empty_doc.root().size(), std::size_t{3});
      check(empty_doc.root()["maybe_count"].is_null(), "missing count null");
      check(empty_doc.root()["maybe_name"].is_null(), "missing name null");
      check(empty_doc.root()["maybe_list"].is_null(), "missing list null");
      auto empty_parsed =
          reflect::engine::from_document<reflection_c2_optional_t>(empty_doc);
      check(empty_parsed.has_value(), "all-null optionals read back");
      if (empty_parsed) {
        check(!empty_parsed->maybe_count.has_value(), "count nullopt");
        check(!empty_parsed->maybe_name.has_value(), "name nullopt");
        check(!empty_parsed->maybe_list.has_value(), "list nullopt");
      }
      const reflection_c2_optional_t full{
          11, std::string{"hello"}, std::vector<int>{1, 2, 3}};
      const document full_doc = reflect::engine::to_document(full);
      check_eq(full_doc.root()["maybe_count"].as_int64(), std::int64_t{11});
      check_eq(full_doc.root()["maybe_name"].as_string(), std::string_view{"hello"});
      check_eq(full_doc.root()["maybe_list"].size(), std::size_t{3});
      auto full_parsed =
          reflect::engine::from_document<reflection_c2_optional_t>(full_doc);
      check(full_parsed.has_value(), "populated optionals read back");
      if (full_parsed) {
        check(full_parsed->maybe_count.has_value() && *full_parsed->maybe_count == 11,
              "count preserved");
        check_eq(*full_parsed->maybe_name, std::string{"hello"});
        check_eq(*full_parsed->maybe_list, (std::vector<int>{1, 2, 3}));
      }
      builder b;
      const auto null_index = b.make_null();
      const auto name_index = b.make_string("x");
      const auto list_bad = b.make_string("not-an-int");
      const auto bad_array = b.make_array({list_bad});
      const auto bad_index =
          b.make_object({{"maybe_count", null_index},
                         {"maybe_name", name_index},
                         {"maybe_list", bad_array}});
      document bad_doc = b.finish(bad_index);
      auto bad_parsed =
          reflect::engine::from_document<reflection_c2_optional_t>(bad_doc);
      check(!bad_parsed, "bad optional list rejected");
      if (!bad_parsed) {
        check_eq(bad_parsed.error().offset, std::size_t{0});
        check_eq(bad_parsed.error().message,
                 std::string{"field 'maybe_list': expected integer"});
      }
      builder c;
      const auto missing_list_doc =
          c.finish(c.make_object({{"maybe_count", c.make_null()}, {"maybe_name", c.make_string("n")}}));
      auto missing_parsed =
          reflect::engine::from_document<reflection_c2_optional_t>(missing_list_doc);
      check(missing_parsed.has_value(), "missing optional fields allowed");
      if (missing_parsed) {
        check(!missing_parsed->maybe_count.has_value(), "explicit null optional");
        check_eq(*missing_parsed->maybe_name, std::string{"n"});
        check(!missing_parsed->maybe_list.has_value(), "missing optional nullopt");
      }
    }};

// @test reflection.c2.vector_bool_roundtrip_and_errors
[[maybe_unused]] static const registrar test_reflection_c2_vector_bool_roundtrip_and_errors{
    "reflection.c2.vector_bool_roundtrip_and_errors", [] {
      const std::vector<bool> flags{true, false, true};
      const document doc = reflect::engine::to_document(flags);
      check_eq(doc.node_count(), std::size_t{5});
      check_eq(doc.root().size(), std::size_t{3});
      check(doc.root()[0].is_bool(), "bool vector item is bool");
      check_eq(doc.root()[0].as_bool(), true);
      check_eq(doc.root()[1].as_bool(), false);
      check_eq(doc.root()[2].as_bool(), true);
      auto parsed = reflect::engine::from_document<std::vector<bool>>(doc);
      check(parsed.has_value(), "vector<bool> reads back");
      if (parsed) {
        check_eq(*parsed, flags);
      }
      const std::vector<bool> empty;
      const document empty_doc = reflect::engine::to_document(empty);
      check_eq(empty_doc.node_count(), std::size_t{2});
      auto empty_parsed = reflect::engine::from_document<std::vector<bool>>(empty_doc);
      check(empty_parsed.has_value() && empty_parsed->empty(), "empty vector<bool>");
      const reflection_c2_vector_bool_t input{{true, true, false, true}};
      const document struct_doc = reflect::engine::to_document(input);
      check_eq(struct_doc.root()["flags"].size(), std::size_t{4});
      auto struct_parsed =
          reflect::engine::from_document<reflection_c2_vector_bool_t>(struct_doc);
      check(struct_parsed.has_value(), "bool vector field reads back");
      if (struct_parsed) {
        check_eq(struct_parsed->flags, input.flags);
      }
      builder b;
      const auto bad_element = b.make_int64(1);
      const auto bad_array = b.make_array({bad_element});
      const auto root_bad = b.make_object({{"flags", bad_array}});
      document bad_doc = b.finish(root_bad);
      auto bad_parsed =
          reflect::engine::from_document<reflection_c2_vector_bool_t>(bad_doc);
      check(!bad_parsed, "integer in bool vector rejected");
      if (!bad_parsed) {
        check_eq(bad_parsed.error().offset, std::size_t{0});
        check_eq(bad_parsed.error().message,
                 std::string{"field 'flags': expected boolean"});
      }
      builder c;
      const auto not_array = c.make_string("bad");
      document array_doc = c.finish(c.make_object({{"flags", not_array}}));
      auto array_bad =
          reflect::engine::from_document<reflection_c2_vector_bool_t>(array_doc);
      check(!array_bad, "non-array bool vector rejected");
      if (!array_bad) {
        check_eq(array_bad.error().message,
                 std::string{"field 'flags': expected array"});
      }
    }};

// @test reflection.c2.string_view_lifetime_and_embedded_nul
[[maybe_unused]] static const registrar test_reflection_c2_string_view_lifetime_and_embedded_nul{
    "reflection.c2.string_view_lifetime_and_embedded_nul", [] {
      std::string source{"alpha\0beta", 10};
      const std::string original = source;
      const document doc = reflect::engine::to_document(source);
      source[0] = 'X';
      source += " changed";
      auto as_string = reflect::engine::from_document<std::string>(doc);
      check(as_string.has_value(), "string reads back");
      if (as_string) {
        check_eq(*as_string, original);
      }
      auto as_view = reflect::engine::from_document<std::string_view>(doc);
      check(as_view.has_value(), "string_view reads back");
      if (as_view) {
        check_eq(*as_view, std::string_view{original});
        check_eq(as_view->size(), std::size_t{10});
        check_eq((*as_view)[5], '\0');
      }
      std::string mutable_text{"view-source"};
      std::string original_text{"view-source"};
      const reflection_c2_string_view_t input{mutable_text, 7};
      const document struct_doc = reflect::engine::to_document(input);
      mutable_text[0] = 'Y';
      mutable_text += " extra";
      auto struct_parsed =
          reflect::engine::from_document<reflection_c2_string_view_t>(struct_doc);
      check(struct_parsed.has_value(), "string_view field reads back");
      if (struct_parsed) {
        check_eq(struct_parsed->text, std::string_view{original_text});
        check_eq(struct_parsed->number, 7);
      }
      const reflection_c2_string_view_t empty{"", 0};
      const document empty_doc = reflect::engine::to_document(empty);
      check(empty_doc.root()["text"].is_string(), "empty string_view is string");
      check_eq(empty_doc.root()["text"].as_string(), std::string_view{});
      auto empty_parsed =
          reflect::engine::from_document<reflection_c2_string_view_t>(empty_doc);
      check(empty_parsed.has_value() && empty_parsed->text.empty(),
            "empty string_view field roundtrip");
      auto wrong = reflect::engine::from_document<std::string_view>(
          reflection_c2_int_doc(1));
      check(!wrong, "integer rejected for string_view");
      if (!wrong) {
        check_eq(wrong.error().message, std::string{"expected string"});
      }
    }};

// @test reflection.c2.nested_error_messages_and_offsets
[[maybe_unused]] static const registrar test_reflection_c2_nested_error_messages_and_offsets{
    "reflection.c2.nested_error_messages_and_offsets", [] {
      builder b;
      const auto city = b.make_string("X");
      const auto bad_zip = b.make_string("bad");
      const auto address = b.make_object({{"city", city}, {"zip", bad_zip}});
      const auto code = b.make_int64(1);
      const auto root = b.make_object({{"address", address}, {"code", code}});
      const document bad_doc = b.finish(root);
      auto parsed = reflect::engine::from_document<reflection_c2_outer_t>(bad_doc);
      check(!parsed, "nested wrong type fails");
      if (!parsed) {
        check_eq(parsed.error().offset, std::size_t{0});
        check_eq(parsed.error().message,
                 std::string{"field 'address': field 'zip': expected integer"});
      }
      builder c;
      const auto inner_city = c.make_string("Y");
      const auto missing_zip = c.make_object({{"city", inner_city}});
      const auto outer_code = c.make_int64(2);
      const auto missing_inner =
          c.make_object({{"address", missing_zip}, {"code", outer_code}});
      const document missing_inner_doc = c.finish(missing_inner);
      auto missing_inner_parsed =
          reflect::engine::from_document<reflection_c2_outer_t>(missing_inner_doc);
      check(!missing_inner_parsed, "missing nested field fails");
      if (!missing_inner_parsed) {
        check_eq(missing_inner_parsed.error().offset, std::size_t{0});
        check_eq(missing_inner_parsed.error().message,
                 std::string{"field 'address': missing field 'zip'"});
      }
      builder d;
      const auto outer_city = d.make_string("Z");
      const auto outer_zip = d.make_int64(3);
      const auto valid_address =
          d.make_object({{"city", outer_city}, {"zip", outer_zip}});
      const document missing_code_doc =
          d.finish(d.make_object({{"address", valid_address}}));
      auto missing_code =
          reflect::engine::from_document<reflection_c2_outer_t>(missing_code_doc);
      check(!missing_code, "missing outer field fails");
      if (!missing_code) {
        check_eq(missing_code.error().offset, std::size_t{0});
        check_eq(missing_code.error().message,
                 std::string{"missing field 'code'"});
      }
      auto wrong_root = reflect::engine::from_document<reflection_c2_outer_t>(
          reflection_c2_int_doc(5));
      check(!wrong_root, "scalar outer root rejected");
      if (!wrong_root) {
        check_eq(wrong_root.error().offset, std::size_t{0});
        check_eq(wrong_root.error().message, std::string{"expected object"});
      }
      builder e;
      const auto null_address = e.make_null();
      const auto code_ok = e.make_int64(4);
      const document null_address_doc =
          e.finish(e.make_object({{"address", null_address}, {"code", code_ok}}));
      auto null_address_parsed =
          reflect::engine::from_document<reflection_c2_outer_t>(null_address_doc);
      check(!null_address_parsed, "null nested object rejected");
      if (!null_address_parsed) {
        check_eq(null_address_parsed.error().message,
                 std::string{"field 'address': expected object"});
      }
      builder f;
      const auto first_city = f.make_string("A");
      const auto first_zip = f.make_int64(1);
      const auto first_address =
          f.make_object({{"city", first_city}, {"zip", first_zip}});
      const auto second_city = f.make_string("B");
      const auto second_zip = f.make_string("oops");
      const auto second_address =
          f.make_object({{"city", second_city}, {"zip", second_zip}});
      const auto address_array = f.make_array({first_address, second_address});
      const auto ids_array = f.make_array({});
      const auto batch_root =
          f.make_object({{"addresses", address_array}, {"ids", ids_array}});
      const document batch_doc = f.finish(batch_root);
      auto batch_bad =
          reflect::engine::from_document<reflection_c2_batch_t>(batch_doc);
      check(!batch_bad, "nested vector element error fails");
      if (!batch_bad) {
        check_eq(batch_bad.error().offset, std::size_t{0});
        check_eq(batch_bad.error().message,
                 std::string{"field 'addresses': field 'zip': expected integer"});
      }
    }};

// @test reflection.c2.adl_bounds_fields_roundtrip
[[maybe_unused]] static const registrar test_reflection_c2_adl_bounds_fields_roundtrip{
    "reflection.c2.adl_bounds_fields_roundtrip", [] {
      const reflection_c2_bounds_t input{
          static_cast<std::int8_t>(-5), static_cast<std::uint8_t>(250),
          std::numeric_limits<std::int64_t>::min(), 9000000000000000000ULL,
          1.25F, 2.5L};
      const document doc = reflect::engine::to_document(input);
      check_eq(doc.node_count(), std::size_t{8});
      check(doc.capacity() >= std::size_t{8}, "capacity covers requested size");
      const auto root = doc.root();
      check_eq(root.size(), std::size_t{6});
      check_eq(root.key_at(0), std::string_view{"tiny"});
      check_eq(root.key_at(1), std::string_view{"utiny"});
      check_eq(root.key_at(2), std::string_view{"wide"});
      check_eq(root.key_at(3), std::string_view{"uwide"});
      check_eq(root.key_at(4), std::string_view{"ratio"});
      check_eq(root.key_at(5), std::string_view{"precise"});
      check_eq(root["tiny"].as_int64(), std::int64_t{-5});
      check_eq(root["utiny"].as_int64(), std::int64_t{250});
      check_eq(root["wide"].as_int64(), std::numeric_limits<std::int64_t>::min());
      check_eq(root["uwide"].as_int64(), std::int64_t{9000000000000000000LL});
      check_eq(root["ratio"].as_double(), 1.25);
      check_eq(root["precise"].as_double(), 2.5);
      auto parsed = reflect::engine::from_document<reflection_c2_bounds_t>(doc);
      check(parsed.has_value(), "bounds struct reads back");
      if (parsed) {
        check(parsed->tiny == static_cast<std::int8_t>(-5), "int8 roundtrip");
        check(parsed->utiny == static_cast<std::uint8_t>(250), "uint8 roundtrip");
        check_eq(parsed->wide, input.wide);
        check_eq(parsed->uwide, input.uwide);
        check_eq(parsed->ratio, input.ratio);
        check_eq(parsed->precise, input.precise);
      }
      const std::int8_t i8_min = std::numeric_limits<std::int8_t>::min();
      const document i8_doc = reflect::engine::to_document(i8_min);
      check_eq(i8_doc.root().as_int64(), std::int64_t{-128});
      auto i8_parsed = reflect::engine::from_document<std::int8_t>(i8_doc);
      check(i8_parsed.has_value() && *i8_parsed == i8_min, "int8 min roundtrip");
    }};

// @test reflection.c2.empty_and_extra_fields
[[maybe_unused]] static const registrar test_reflection_c2_empty_and_extra_fields{
    "reflection.c2.empty_and_extra_fields", [] {
      const document empty_doc = reflect::engine::to_document(reflection_empty_t{});
      check_eq(empty_doc.node_count(), std::size_t{2});
      check(empty_doc.root().is_object(), "empty struct builds object");
      check_eq(empty_doc.root().size(), std::size_t{0});
      auto empty_parsed =
          reflect::engine::from_document<reflection_empty_t>(empty_doc);
      check(empty_parsed.has_value(), "empty struct reads back");
      builder b;
      const auto city = b.make_string("Warsaw");
      const auto zip = b.make_int64(12345);
      const auto extra_string = b.make_string("ignored");
      const auto extra_array = b.make_array({zip});
      const auto root = b.make_object(
          {{"city", city}, {"zip", zip}, {"country", extra_string},
           {"extra", extra_array}});
      const document extra_doc = b.finish(root);
      auto parsed = reflect::engine::from_document<reflection_address_t>(extra_doc);
      check(parsed.has_value(), "extra fields ignored");
      if (parsed) {
        check_eq(parsed->city, std::string{"Warsaw"});
        check_eq(parsed->zip, 12345);
      }
      builder c;
      const auto item = c.make_int64(1);
      const document array_doc = c.finish(c.make_array({item}));
      auto array_parsed =
          reflect::engine::from_document<reflection_address_t>(array_doc);
      check(!array_parsed, "array rejected for struct");
      if (!array_parsed) {
        check_eq(array_parsed.error().offset, std::size_t{0});
        check_eq(array_parsed.error().message, std::string{"expected object"});
      }
      const document null_doc;
      auto null_parsed =
          reflect::engine::from_document<reflection_address_t>(null_doc);
      check(!null_parsed, "null rejected for struct");
      if (!null_parsed) {
        check_eq(null_parsed.error().message, std::string{"expected object"});
      }
    }};


// @test reflection.metadata_dispatch_parity
[[maybe_unused]] static const registrar test_reflection_metadata_dispatch_parity{
    "reflection.metadata_dispatch_parity", [] {
      const std::string input =
          "{\"unknown\":[1,2],\"ac\":\"text\",\"ab\":2,\"zz\":4,\"aa\":1}";
      auto parsed_doc = reflect::json::parse(input);
      check(parsed_doc.has_value(), "DOM parse succeeds");
      if (!parsed_doc) {
        return;
      }
      auto parsed =
          reflect::engine::from_document<reflection_dispatch_t>(*parsed_doc);
      check(parsed.has_value(), "metadata dispatch reads all fields");
      if (parsed) {
        check_eq(parsed->aa, 1);
        check_eq(parsed->ab, 2);
        check_eq(parsed->ac, std::string{"text"});
        check_eq(parsed->zz, 4);
        check_eq(reflect::json::stringify(*parsed),
                 std::string{"{\"aa\":1,\"ab\":2,\"ac\":\"text\",\"zz\":4}"});
      }
      auto value_parsed = reflect::engine::from_value<reflection_dispatch_t>(
          parsed_doc->root());
      check(value_parsed.has_value(), "from_value metadata dispatch");
      if (value_parsed) {
        check_eq(value_parsed->ac, std::string{"text"});
        check_eq(value_parsed->zz, 4);
      }
      auto typed = reflect::json::parse<reflection_dispatch_t>(input);
      check(typed.has_value(), "typed parse uses matching metadata");
      if (typed) {
        check_eq(typed->aa, 1);
        check_eq(typed->ac, std::string{"text"});
      }
      auto typed_od =
          reflect::json::ondemand::parse<reflection_dispatch_t>(input);
      check(typed_od.has_value(), "on-demand typed parse");
      if (typed_od) {
        check_eq(typed_od->aa, 1);
        check_eq(typed_od->ac, std::string{"text"});
      }
      const std::string escaped =
          "{\"a\\u0061\":9,\"z\\u007a\":8,\"ab\":7,\"ac\":\"s\"}";
      auto escaped_doc = reflect::json::parse(escaped);
      check(escaped_doc.has_value(), "escaped key DOM parse");
      if (escaped_doc) {
        auto escaped_parsed = reflect::engine::from_document<
            reflection_dispatch_t>(*escaped_doc);
        check(escaped_parsed.has_value(), "escaped keys dispatch");
        if (escaped_parsed) {
          check_eq(escaped_parsed->aa, 9);
          check_eq(escaped_parsed->ab, 7);
          check_eq(escaped_parsed->ac, std::string{"s"});
          check_eq(escaped_parsed->zz, 8);
        }
      }
      auto missing = reflect::json::parse<reflection_dispatch_t>("{\"aa\":1}");
      check(!missing.has_value(), "missing field reports error");
      if (!missing) {
        check_eq(missing.error().code, reflect::engine::error_code::missing_field);
        check_eq(missing.error().message, std::string{"missing field 'ab'"});
      }
      const std::string duplicate =
          "{\"zz\":1,\"aa\":2,\"ab\":3,\"ac\":\"x\",\"zz\":4}";
      auto duplicate_doc = reflect::json::parse(duplicate);
      check(duplicate_doc.has_value(), "duplicate DOM parse");
      if (duplicate_doc) {
        auto duplicate_parsed = reflect::engine::from_document<
            reflection_dispatch_t>(*duplicate_doc);
        check(duplicate_parsed.has_value(), "duplicate dispatch");
        if (duplicate_parsed) {
          check_eq(duplicate_parsed->zz, 4);
          check_eq(duplicate_parsed->ab, 3);
        }
      }
    }};


static_assert(
    reflect::engine::contains_string_view_v<std::array<std::string_view, 2>>);
static_assert(reflect::engine::contains_string_view_v<
              std::pair<int, std::string_view>>);
static_assert(reflect::engine::contains_string_view_v<
              std::tuple<int, std::vector<std::string_view>>>);
static_assert(reflect::engine::contains_string_view_v<
              std::map<std::string_view, int>>);
static_assert(reflect::engine::contains_string_view_v<
              std::unordered_map<std::string, std::array<std::string_view, 1>>>);
static_assert(!reflect::engine::contains_string_view_v<std::array<int, 3>>);
static_assert(!reflect::engine::contains_string_view_v<std::map<std::string, int>>);

enum class reflection_color : int { red = 1, green = 2, blue = 3 };
enum class reflection_level : std::uint8_t { low = 1, high = 2 };
enum class reflection_mode { fast, balanced, safe };

auto reflect_enum(const reflection_mode&) {
  return std::tuple{
      reflect::engine::enum_entry<reflection_mode>{reflection_mode::fast,
                                                   "fast"},
      reflect::engine::enum_entry<reflection_mode>{reflection_mode::balanced,
                                                   "balanced"},
      reflect::engine::enum_entry<reflection_mode>{reflection_mode::safe,
                                                   "safe"},
  };
}

struct reflection_breadth_t {
  std::array<int, 3> triple;
  std::pair<std::string, int> pair_value;
  std::tuple<int, bool, std::string> tuple_value;
  reflection_mode mode = reflection_mode::fast;
};

auto reflect_fields(const reflection_breadth_t&) {
  return std::tuple{
      field{"triple", &reflection_breadth_t::triple},
      field{"pair_value", &reflection_breadth_t::pair_value},
      field{"tuple_value", &reflection_breadth_t::tuple_value},
      field{"mode", &reflection_breadth_t::mode},
  };
}

static_assert(reflect::engine::detail::reflection_supported<
              reflection_breadth_t>());
static_assert(!reflect::engine::detail::reflection_supported<int*>());
static_assert(reflect::engine::detail::reflection_supported_v<
              reflection_breadth_t>);
static_assert(!reflect::engine::detail::reflection_supported_v<int*>);
static_assert(reflect::engine::detail::reflection_supported_v<
              reflection_breadth_t> ==
              reflect::engine::detail::reflection_supported<
                  reflection_breadth_t>());
static_assert(reflect::engine::detail::reflection_supported_v<int*> ==
              reflect::engine::detail::reflection_supported<int*>());
static_assert(reflect::engine::field_names_unique_v<reflection_empty_t>);
static_assert(reflect::engine::detail::unsupported_type_message<int*>().find(
                  "int") != std::string_view::npos);
static_assert(reflect::engine::detail::unsupported_type_message<int*>().find(
                  '*') != std::string_view::npos);
static_assert(
    reflect::engine::detail::unsupported_field_message<reflection_breadth_t,
                                                       int*>().find(
        "reflection_breadth_t") != std::string_view::npos);

// @test reflection.breadth.array_pair_tuple
[[maybe_unused]] static const registrar test_reflection_breadth_array_pair_tuple{
    "reflection.breadth.array_pair_tuple", [] {
      const std::array<int, 3> triple = parse_ok<std::array<int, 3>>(
          "[1,2,3]");
      check_eq(triple[0], 1);
      check_eq(triple[2], 3);
      check_eq(json_of(triple), std::string{"[1,2,3]"});

      const std::pair<std::string, int> pair_value =
          parse_ok<std::pair<std::string, int>>("[\"k\",4]");
      check_eq(pair_value.first, std::string{"k"});
      check_eq(pair_value.second, 4);
      check_eq(json_of(pair_value), std::string{"[\"k\",4]"});

      const std::tuple<int, bool, std::string> tuple_value =
          parse_ok<std::tuple<int, bool, std::string>>("[5,false,\"z\"]");
      check_eq(std::get<0>(tuple_value), 5);
      check_eq(std::get<1>(tuple_value), false);
      check_eq(std::get<2>(tuple_value), std::string{"z"});
      check_eq(json_of(tuple_value), std::string{"[5,false,\"z\"]"});
      const std::tuple<> empty_tuple = parse_ok<std::tuple<>>("[]");
      check_eq(json_of(empty_tuple), std::string{"[]"});

      const reflection_breadth_t record = parse_ok<reflection_breadth_t>(
          R"({"triple":[1,2,3],"pair_value":["k",4],)"
          R"("tuple_value":[5,false,"z"],"mode":"fast"})");
      check_eq(record.triple[1], 2);
      check_eq(record.pair_value.second, 4);
      check_eq(std::get<2>(record.tuple_value), std::string{"z"});
      check(record.mode == reflection_mode::fast, "named enum field");
      const std::string serialized = json_of(record);
      const reflection_breadth_t roundtrip =
          parse_ok<reflection_breadth_t>(serialized);
      check_eq(roundtrip.triple[2], 3);
      check_eq(roundtrip.pair_value.first, std::string{"k"});
      check(roundtrip.mode == reflection_mode::fast, "enum roundtrip");

      auto array_size = reflect::json::parse<std::array<int, 3>>("[1,2]");
      check(!array_size.has_value(), "array size mismatch rejected");
      if (!array_size) {
        check_eq(array_size.error().code, reflect::engine::error_code::type_mismatch);
        check_eq(array_size.error().message,
                 std::string{"array size mismatch: expected 3"});
        check_eq(array_size.error().path, std::string{});
      }
      auto array_shape = reflect::json::parse<std::array<int, 3>>("{}");
      check(!array_shape.has_value(), "array shape rejected");
      if (!array_shape) {
        check_eq(array_shape.error().message, std::string{"expected array"});
      }
      auto array_element = reflect::json::parse<std::array<int, 3>>(
          "[1,\"bad\",3]");
      check(!array_element.has_value(), "array element type rejected");
      if (!array_element) {
        check_eq(array_element.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(array_element.error().message,
                 std::string{"expected integer"});
        check_eq(array_element.error().path, std::string{"/1"});
      }
      auto pair_size =
          reflect::json::parse<std::pair<int, int>>("[1,2,3]");
      check(!pair_size.has_value(), "pair size mismatch rejected");
      if (!pair_size) {
        check_eq(pair_size.error().message,
                 std::string{"array size mismatch: expected 2"});
      }
      auto tuple_element =
          reflect::json::parse<std::tuple<int, bool, std::string>>(
              "[5,1,\"z\"]");
      check(!tuple_element.has_value(), "tuple element type rejected");
      if (!tuple_element) {
        check_eq(tuple_element.error().message,
                 std::string{"expected boolean"});
        check_eq(tuple_element.error().path, std::string{"/1"});
      }
      auto vector_of_arrays =
          reflect::json::parse<std::vector<std::array<int, 2>>>(
              "[[1,2],[3]]");
      check(!vector_of_arrays.has_value(),
            "nested array size mismatch rejected");
      if (!vector_of_arrays) {
        check_eq(vector_of_arrays.error().message,
                 std::string{"array size mismatch: expected 2"});
        check_eq(vector_of_arrays.error().path, std::string{"/1"});
      }
      auto optional_array =
          reflect::json::parse<std::optional<std::array<int, 2>>>("null");
      check(optional_array.has_value() && !optional_array->has_value(),
            "optional array null");
    }};

// @test reflection.breadth.maps_and_policies
[[maybe_unused]] static const registrar test_reflection_breadth_maps{
    "reflection.breadth.maps_and_policies", [] {
      const std::map<std::string, int> ordered{{"b", 2}, {"a", 1}};
      check_eq(json_of(ordered), std::string{R"({"a":1,"b":2})"});
      const std::map<std::string, int> parsed_map =
          parse_ok<std::map<std::string, int>>(R"({"b":2,"a":1})");
      check_eq(parsed_map.size(), std::size_t{2});
      check_eq(parsed_map.at("a"), 1);
      check_eq(parsed_map.at("b"), 2);

      const std::unordered_map<std::string, int> unordered{
          {"b", 2}, {"a", 1}};
      check_eq(json_of(unordered), std::string{R"({"a":1,"b":2})"});
      const std::unordered_map<std::string, int> parsed_unordered =
          parse_ok<std::unordered_map<std::string, int>>(
              R"({"b":2,"a":1})");
      check_eq(parsed_unordered.size(), std::size_t{2});
      check_eq(parsed_unordered.at("b"), 2);

      const auto live_doc = reflect::json::parse(std::string_view{
          R"({"x":7,"y":8})"});
      check(live_doc.has_value(), "map string_view document parse");
      if (live_doc) {
        auto views = reflect::engine::from_document<
            std::map<std::string_view, int>>(*live_doc);
        check(views.has_value(), "map string_view extraction");
        if (views) {
          check_eq(views->at("x"), 7);
          check_eq(views->at("y"), 8);
        }
      }
      const auto escaped_key =
          reflect::json::parse<std::map<std::string, int>>(
              R"({"a\u0062":1})");
      check(escaped_key.has_value(), "map escaped key parse");
      if (escaped_key) {
        check_eq(escaped_key->at("ab"), 1);
      }

      auto wrong_shape = reflect::json::parse<std::map<std::string, int>>(
          "[]");
      check(!wrong_shape.has_value(), "map expects object");
      if (!wrong_shape) {
        check_eq(wrong_shape.error().message, std::string{"expected object"});
      }
      auto bad_value = reflect::json::parse<std::map<std::string, int>>(
          R"({"a":"x"})");
      check(!bad_value.has_value(), "map value type rejected");
      if (!bad_value) {
        check_eq(bad_value.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(bad_value.error().message,
                 std::string{"field 'a': expected integer"});
        check_eq(bad_value.error().path, std::string{"/a"});
      }

      const std::string duplicate = R"({"a":1,"a":2})";
      const std::map<std::string, int> last =
          parse_ok<std::map<std::string, int>>(duplicate);
      check_eq(last.at("a"), 2);
      reflect::engine::format::parse_options first;
      first.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      auto first_parsed = reflect::json::parse<std::map<std::string, int>>(
          duplicate, first);
      check(first_parsed.has_value(), "map first_wins parse");
      if (first_parsed) {
        check_eq(first_parsed->at("a"), 1);
      }
      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto rejected = reflect::json::parse<std::map<std::string, int>>(
          duplicate, reject);
      check(!rejected.has_value(), "map reject duplicates");
      if (!rejected) {
        check_eq(rejected.error().code,
                 reflect::engine::error_code::duplicate_key);
      }

      using nested_type =
          std::vector<std::map<std::string, std::array<int, 2>>>;
      const nested_type nested = parse_ok<nested_type>(
          R"([{"m":[1,2]},{"n":[3,4]}])");
      check_eq(nested.size(), std::size_t{2});
      check_eq(nested[0].at("m")[1], 2);
      check_eq(nested[1].at("n")[0], 3);
      const nested_type nested_roundtrip =
          parse_ok<nested_type>(json_of(nested));
      check_eq(nested_roundtrip[0].at("m")[0], 1);
    }};

// @test reflection.breadth.enums_numeric_and_named
[[maybe_unused]] static const registrar test_reflection_breadth_enums{
    "reflection.breadth.enums_numeric_and_named", [] {
      const reflection_color color = parse_ok<reflection_color>("2");
      check(color == reflection_color::green, "numeric enum parse");
      check_eq(json_of(reflection_color::blue), std::string{"3"});
      auto enum_type = reflect::json::parse<reflection_color>("\"red\"");
      check(!enum_type.has_value(), "numeric enum rejects string");
      if (!enum_type) {
        check_eq(enum_type.error().message, std::string{"expected integer"});
      }
      auto enum_range = reflect::json::parse<reflection_level>("300");
      check(!enum_range.has_value(), "numeric enum range rejected");
      if (!enum_range) {
        check_eq(enum_range.error().code,
                 reflect::engine::error_code::out_of_range);
        check_eq(enum_range.error().message,
                 std::string{"integer out of range"});
      }

      const reflection_mode mode = parse_ok<reflection_mode>("\"balanced\"");
      check(mode == reflection_mode::balanced, "named enum parse");
      check_eq(json_of(reflection_mode::safe), std::string{"\"safe\""});
      auto unknown =
          reflect::json::parse<reflection_mode>("\"oops\"");
      check(!unknown.has_value(), "named enum rejects unknown");
      if (!unknown) {
        check_eq(unknown.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(unknown.error().message,
                 std::string{"unknown enum value 'oops'"});
      }
      auto named_non_string =
          reflect::json::parse<reflection_mode>("3");
      check(!named_non_string.has_value(), "named enum rejects integer");
      if (!named_non_string) {
        check_eq(named_non_string.error().message,
                 std::string{"expected enum name"});
      }
      auto nested_unknown = reflect::json::parse<reflection_breadth_t>(
          R"({"triple":[1,2,3],"pair_value":["k",4],)"
          R"("tuple_value":[5,false,"z"],"mode":"oops"})");
      check(!nested_unknown.has_value(), "nested named enum rejected");
      if (!nested_unknown) {
        check_eq(nested_unknown.error().path, std::string{"/mode"});
        check_eq(nested_unknown.error().message,
                 std::string{"field 'mode': unknown enum value 'oops'"});
      }
      auto optional_mode =
          reflect::json::parse<std::optional<reflection_mode>>("null");
      check(optional_mode.has_value() && !optional_mode->has_value(),
            "optional named enum null");
      bool threw = false;
      try {
        const reflection_mode bad = static_cast<reflection_mode>(99);
        static_cast<void>(json_of(bad));
      } catch (const std::invalid_argument&) {
        threw = true;
      }
      check(threw, "unlisted named enum serialization throws");
    }};

struct reflection_enum_record_t {
  reflection_mode mode = reflection_mode::fast;
  std::optional<reflection_mode> fallback;
  std::vector<reflection_mode> modes;
};

auto reflect_fields(const reflection_enum_record_t&) {
  return std::tuple{
      field{"mode", &reflection_enum_record_t::mode},
      field{"fallback", &reflection_enum_record_t::fallback},
      field{"modes", &reflection_enum_record_t::modes},
  };
}

// @test reflection.enum.fallible_serialization_contract
[[maybe_unused]] static const registrar test_reflection_enum_fallible_serialization{
    "reflection.enum.fallible_serialization_contract", [] {
      const reflect::engine::error_code type_mismatch =
          reflect::engine::error_code::type_mismatch;
      const reflection_mode bad = static_cast<reflection_mode>(99);
      const auto root_ok =
          reflect::engine::try_to_document(reflection_mode::safe);
      check(root_ok.has_value(),
            "valid named enum try_to_document succeeds");
      if (root_ok) {
        check_eq(reflect::json::stringify(*root_ok),
                 std::string{"\"safe\""});
      }

      const auto root_bad = reflect::engine::try_to_document(bad);
      check(!root_bad.has_value(),
            "unlisted enum try_to_document returns error");
      if (!root_bad) {
        check_eq(root_bad.error().code, type_mismatch);
        check_eq(root_bad.error().offset, std::size_t{0});
        check_eq(root_bad.error().line, std::uint32_t{0});
        check_eq(root_bad.error().column, std::uint32_t{0});
        check(root_bad.error().path.empty(),
              "root enum error has empty path");
        check_eq(root_bad.error().message,
                 std::string{"enum value is not listed in reflect_enum"});
      }

      const reflection_breadth_t breadth{
          {1, 2, 3}, {"k", 4}, {5, false, "z"}, bad};
      const auto nested_bad = reflect::engine::try_to_document(breadth);
      check(!nested_bad.has_value(),
            "nested unlisted enum try_to_document returns error");
      if (!nested_bad) {
        check_eq(nested_bad.error().code, type_mismatch);
        check_eq(nested_bad.error().message,
                 std::string{"field 'mode': enum value is not listed in "
                             "reflect_enum"});
        check_eq(nested_bad.error().path, std::string{"/mode"});
      }

      const std::vector<reflection_mode> vector_bad{
          reflection_mode::fast, bad};
      const auto vector_bad_result =
          reflect::engine::try_to_document(vector_bad);
      check(!vector_bad_result.has_value(),
            "vector element enum error is returned");
      if (!vector_bad_result) {
        check_eq(vector_bad_result.error().code, type_mismatch);
        check_eq(vector_bad_result.error().message,
                 std::string{"enum value is not listed in reflect_enum"});
        check_eq(vector_bad_result.error().path, std::string{"/1"});
      }

      const std::map<std::string, reflection_mode> map_bad{
          {"a~b/c", bad}};
      const auto map_bad_result =
          reflect::engine::try_to_document(map_bad);
      check(!map_bad_result.has_value(), "map value enum error is returned");
      if (!map_bad_result) {
        check_eq(map_bad_result.error().code, type_mismatch);
        check_eq(map_bad_result.error().message,
                 std::string{"field 'a~b/c': enum value is not listed in "
                             "reflect_enum"});
        check_eq(map_bad_result.error().path,
                 std::string{"/a~0b~1c"});
      }

      const std::unordered_map<std::string, reflection_mode> unordered_bad{
          {"a", bad}, {"z", bad}};
      const auto unordered_bad_result =
          reflect::engine::try_to_document(unordered_bad);
      check(!unordered_bad_result.has_value(),
            "unordered map enum error is returned");
      if (!unordered_bad_result) {
        check_eq(unordered_bad_result.error().code, type_mismatch);
        check_eq(unordered_bad_result.error().message,
                 std::string{"field 'a': enum value is not listed in "
                             "reflect_enum"});
        check_eq(unordered_bad_result.error().path, std::string{"/a"});
      }
      const auto unordered_stringify =
          reflect::json::try_stringify(unordered_bad);
      check(!unordered_stringify.has_value(),
            "unordered map try_stringify returns enum error");
      if (!unordered_stringify) {
        check_eq(unordered_stringify.error().code, type_mismatch);
        check_eq(unordered_stringify.error().message,
                 std::string{"field 'a': enum value is not listed in "
                             "reflect_enum"});
        check_eq(unordered_stringify.error().path, std::string{"/a"});
      }

      const std::optional<reflection_mode> optional_bad{bad};
      const auto optional_bad_result =
          reflect::engine::try_to_document(optional_bad);
      check(!optional_bad_result.has_value(),
            "optional enum error is returned");
      if (!optional_bad_result) {
        check_eq(optional_bad_result.error().code, type_mismatch);
        check_eq(optional_bad_result.error().message,
                 std::string{"enum value is not listed in reflect_enum"});
        check(optional_bad_result.error().path.empty(),
              "optional root enum error has empty path");
      }

      const auto json_root_bad = reflect::json::try_to_document(bad);
      check(!json_root_bad.has_value(),
            "json try_to_document returns enum error");
      if (!json_root_bad) {
        check_eq(json_root_bad.error().code, type_mismatch);
        check_eq(json_root_bad.error().message,
                 std::string{"enum value is not listed in reflect_enum"});
      }

      const auto stringify_bad = reflect::json::try_stringify(bad);
      check(!stringify_bad.has_value(),
            "try_stringify returns enum error");
      if (!stringify_bad) {
        check_eq(stringify_bad.error().code, type_mismatch);
        check_eq(stringify_bad.error().message,
                 std::string{"enum value is not listed in reflect_enum"});
        check(stringify_bad.error().path.empty(),
              "root try_stringify enum error has empty path");
      }

      const auto stringify_nested_bad =
          reflect::json::try_stringify(breadth);
      check(!stringify_nested_bad.has_value(),
            "nested try_stringify returns enum error");
      if (!stringify_nested_bad) {
        check_eq(stringify_nested_bad.error().code, type_mismatch);
        check_eq(stringify_nested_bad.error().message,
                 std::string{"field 'mode': enum value is not listed in "
                             "reflect_enum"});
        check_eq(stringify_nested_bad.error().path,
                 std::string{"/mode"});
      }

      const auto stringify_valid =
          reflect::json::try_stringify(reflection_mode::balanced);
      check(stringify_valid.has_value() &&
                *stringify_valid == "\"balanced\"",
            "try_stringify valid enum output");
      const reflect::json::write_options pretty_options{.pretty = true};
      const reflection_breadth_t valid_breadth{
          {1, 2, 3}, {"k", 4}, {5, false, "z"}, reflection_mode::safe};
      const auto stringify_pretty =
          reflect::json::try_stringify(valid_breadth, pretty_options);
      check(stringify_pretty.has_value(), "try_stringify pretty succeeds");
      if (stringify_pretty) {
        check_eq(*stringify_pretty,
                 reflect::json::stringify(valid_breadth, pretty_options));
      }

      reflect::json::write_options oversized;
      oversized.pretty = true;
      oversized.indent = reflect::json::max_pretty_indent + 1;
      const auto bad_options = reflect::json::try_stringify(
          reflection_mode::safe, oversized);
      check(!bad_options.has_value(),
            "try_stringify rejects oversized indentation");
      if (!bad_options) {
        check_eq(bad_options.error().code,
                 reflect::engine::error_code::out_of_range);
        check_eq(bad_options.error().message,
                 std::string{"write_options::indent exceeds maximum "
                             "supported value"});
        check(bad_options.error().path.empty(),
              "invalid options error has empty path");
      }

      bool engine_threw = false;
      try {
        static_cast<void>(reflect::engine::to_document(bad));
      } catch (const std::invalid_argument& problem) {
        engine_threw = std::string_view{problem.what()} ==
                       "enum value is not listed in reflect_enum";
      }
      check(engine_threw,
            "engine to_document keeps throwing enum contract");
      bool json_threw = false;
      try {
        static_cast<void>(reflect::json::to_document(bad));
      } catch (const std::invalid_argument& problem) {
        json_threw = std::string_view{problem.what()} ==
                     "enum value is not listed in reflect_enum";
      }
      check(json_threw,
            "json to_document keeps throwing enum contract");
      bool stringify_threw = false;
      try {
        static_cast<void>(reflect::json::stringify(bad));
      } catch (const std::invalid_argument& problem) {
        stringify_threw = std::string_view{problem.what()} ==
                          "enum value is not listed in reflect_enum";
      }
      check(stringify_threw,
            "json stringify keeps throwing enum contract");

      reflect::json::builder enum_builder;
      enum_builder.value(bad);
      check(enum_builder.failed(), "builder latches invalid enum");
      check_eq(enum_builder.error().code, type_mismatch);
      check_eq(enum_builder.error().message,
               std::string{"enum value is not listed in reflect_enum"});
    }};

// @test reflection.enum.conversion_contract
[[maybe_unused]] static const registrar test_reflection_enum_conversion_contract{
    "reflection.enum.conversion_contract", [] {
      const std::string valid =
          R"({"mode":"balanced","fallback":null,)"
          R"("modes":["fast","safe"]})";
      auto parsed = reflect::json::parse<reflection_enum_record_t>(valid);
      check(parsed.has_value(), "named enum record parses");
      if (parsed) {
        check(parsed->mode == reflection_mode::balanced,
              "parsed required enum name");
        check(!parsed->fallback.has_value(),
              "parsed null optional enum");
        check_eq(parsed->modes.size(), std::size_t{2});
        check_eq(static_cast<int>(parsed->modes[0]),
                 static_cast<int>(reflection_mode::fast));
        check_eq(static_cast<int>(parsed->modes[1]),
                 static_cast<int>(reflection_mode::safe));
      }

      const auto valid_doc = reflect::json::parse(valid);
      check(valid_doc.has_value(), "valid enum document parses");
      if (valid_doc) {
        auto from_doc =
            reflect::engine::from_document<reflection_enum_record_t>(
                *valid_doc);
        check(from_doc.has_value(), "from_document named enum succeeds");
        auto from_val =
            reflect::engine::from_value<reflection_enum_record_t>(
                valid_doc->root());
        check(from_val.has_value(), "from_value named enum succeeds");
        if (from_doc) {
          const auto rebuilt =
              reflect::engine::try_to_document(*from_doc);
          check(rebuilt.has_value(), "try_to_document roundtrip succeeds");
          if (rebuilt) {
            check_eq(reflect::json::stringify(*rebuilt), valid);
          }
        }
      }

      auto missing = reflect::json::parse<reflection_enum_record_t>(
          R"({"modes":[]})");
      check(!missing.has_value(), "missing enum field rejected");
      if (!missing) {
        check_eq(missing.error().code,
                 reflect::engine::error_code::missing_field);
        check_eq(missing.error().message,
                 std::string{"missing field 'mode'"});
        check_eq(missing.error().path, std::string{"/mode"});
      }

      auto optional_absent = reflect::json::parse<reflection_enum_record_t>(
          R"({"mode":"fast","modes":[]})");
      check(optional_absent.has_value() &&
                !optional_absent->fallback.has_value() &&
                optional_absent->modes.empty(),
            "absent optional enum field accepted");

      auto unknown = reflect::json::parse<reflection_enum_record_t>(
          R"({"mode":"oops","modes":[]})");
      check(!unknown.has_value(), "unknown enum name rejected");
      if (!unknown) {
        check_eq(unknown.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(unknown.error().message,
                 std::string{"field 'mode': unknown enum value 'oops'"});
        check_eq(unknown.error().path, std::string{"/mode"});
      }

      auto wrong_type = reflect::json::parse<reflection_enum_record_t>(
          R"({"mode":3,"modes":[]})");
      check(!wrong_type.has_value(), "non-string enum rejected");
      if (!wrong_type) {
        check_eq(wrong_type.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(wrong_type.error().message,
                 std::string{"field 'mode': expected enum name"});
        check_eq(wrong_type.error().path, std::string{"/mode"});
      }

      auto optional_unknown =
          reflect::json::parse<reflection_enum_record_t>(
              R"({"mode":"fast","fallback":"oops"})");
      check(!optional_unknown.has_value(),
            "unknown optional enum name rejected");
      if (!optional_unknown) {
        check_eq(optional_unknown.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(optional_unknown.error().message,
                 std::string{"field 'fallback': unknown enum value 'oops'"});
        check_eq(optional_unknown.error().path,
                 std::string{"/fallback"});
      }

      auto vector_unknown =
          reflect::json::parse<reflection_enum_record_t>(
              R"({"mode":"fast","modes":["safe","oops"]})");
      check(!vector_unknown.has_value(),
            "unknown vector enum name rejected");
      if (!vector_unknown) {
        check_eq(vector_unknown.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(vector_unknown.error().message,
                 std::string{"field 'modes': unknown enum value 'oops'"});
        check_eq(vector_unknown.error().path,
                 std::string{"/modes/1"});
      }

      const auto unknown_doc = reflect::json::parse(std::string_view{
          R"({"mode":"oops","fallback":"fast","modes":[]})"});
      check(unknown_doc.has_value(), "unknown enum document parses");
      if (unknown_doc) {
        auto failed_doc =
            reflect::engine::from_document<reflection_enum_record_t>(
                *unknown_doc);
        check(!failed_doc.has_value(),
              "from_document rejects unknown enum name");
        if (!failed_doc) {
          check_eq(failed_doc.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(failed_doc.error().message,
                   std::string{"field 'mode': unknown enum value 'oops'"});
          check_eq(failed_doc.error().path, std::string{"/mode"});
        }
        auto failed_val =
            reflect::engine::from_value<reflection_enum_record_t>(
                unknown_doc->root());
        check(!failed_val.has_value(),
              "from_value rejects unknown enum name");
        if (!failed_val) {
          check_eq(failed_val.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(failed_val.error().message,
                   std::string{"field 'mode': unknown enum value 'oops'"});
          check_eq(failed_val.error().path, std::string{"/mode"});
        }
      }
    }};

// @test reflection.breadth.api_symmetry
[[maybe_unused]] static const registrar test_reflection_breadth_api{
    "reflection.breadth.api_symmetry", [] {
      const std::string input =
          R"({"triple":[1,2,3],"pair_value":["k",4],)"
          R"("tuple_value":[5,false,"z"],"mode":"safe"})";
      const auto doc = reflect::json::parse(input);
      check(doc.has_value(), "document parse for api symmetry");
      if (doc) {
        auto from_doc =
            reflect::json::get<reflection_breadth_t>(*doc);
        check(from_doc.has_value(), "get<document>");
        if (from_doc) {
          check(from_doc->mode == reflection_mode::safe, "get mode");
        }
        auto from_root =
            reflect::json::get<reflection_breadth_t>(doc->root());
        check(from_root.has_value(), "get<value> root");
        if (from_root) {
          check_eq(from_root->triple[2], 3);
          check_eq(from_root->pair_value.first, std::string{"k"});
          check_eq(from_root->pair_value.second, 4);
          check_eq(std::get<0>(from_root->tuple_value), 5);
          check_eq(std::get<1>(from_root->tuple_value), false);
          check_eq(std::get<2>(from_root->tuple_value), std::string{"z"});
          check(from_root->mode == reflection_mode::safe, "from_root mode");
        }
        auto from_value = reflect::json::from_value<reflection_breadth_t>(
            doc->root());
        check(from_value.has_value(), "from_value");
        if (from_value) {
          check_eq(from_value->triple[2], 3);
          check(from_value->mode == reflection_mode::safe, "from_value mode");
        }
        auto path_mode =
            reflect::json::get_path<reflection_mode>(*doc, "/mode");
        check(path_mode.has_value(), "get_path map-ish path");
        if (path_mode) {
          check(*path_mode == reflection_mode::safe, "get_path enum");
        }
      }
      const reflection_breadth_t value = parse_ok<reflection_breadth_t>(
          input);
      const document built = reflect::engine::to_document(value);
      const auto built_back =
          reflect::engine::from_document<reflection_breadth_t>(built);
      check(built_back.has_value(), "to_document/from_document");
      if (built_back) {
        check_eq(built_back->triple[0], 1);
        check(built_back->mode == reflection_mode::safe, "built enum");
      }
      const std::string text = reflect::json::stringify(value);
      check_eq(text, json_of(value));
      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "on-demand document parse");
      if (od) {
        auto od_value =
            od->root().template get<reflection_breadth_t>();
        check(od_value.has_value(), "on-demand get new types");
        if (od_value) {
          check_eq(od_value->pair_value.second, 4);
          check(od_value->mode == reflection_mode::safe, "od enum");
        }
      }
    }};


std::string dynamic_reflection_name = "alpha";

struct dynamic_named_t {
  std::string key_storage;
  int value = 0;

  dynamic_named_t() : key_storage(dynamic_reflection_name) {}
};

auto reflect_fields(const dynamic_named_t& input) {
  return std::tuple{
      field{std::string_view{input.key_storage}, &dynamic_named_t::value},
  };
}

struct reflection_unsigned_field_t {
  std::uint64_t wide = 0;
  std::uint32_t narrow = 0;
};

auto reflect_fields(const reflection_unsigned_field_t&) {
  return std::tuple{
      field{"wide", &reflection_unsigned_field_t::wide},
      field{"narrow", &reflection_unsigned_field_t::narrow},
  };
}

// @test reflection.audit.dynamic_metadata_cache
[[maybe_unused]] static const registrar test_reflection_dynamic_metadata{
    "reflection.audit.dynamic_metadata_cache", [] {
      dynamic_reflection_name = "alpha";
      const dynamic_named_t first = parse_ok<dynamic_named_t>(
          R"({"alpha":7})");
      check_eq(first.value, 7);
      const auto missing = reflect::json::parse<dynamic_named_t>(
          R"({"beta":7})");
      check(!missing.has_value(), "stale cached name rejected");
      dynamic_reflection_name = "beta";
      const dynamic_named_t second = parse_ok<dynamic_named_t>(
          R"({"beta":9})");
      check_eq(second.value, 9);
      const auto stale = reflect::json::parse<dynamic_named_t>(
          R"({"alpha":9})");
      check(!stale.has_value(), "old name rejected after change");
      const auto doc = reflect::json::parse(std::string_view{
          R"({"beta":11})"});
      check(doc.has_value(), "dynamic name document parse");
      if (doc) {
        auto extracted =
            reflect::engine::from_document<dynamic_named_t>(*doc);
        check(extracted.has_value(), "dynamic engine metadata lookup");
        if (extracted) {
          check_eq(extracted->value, 11);
        }
      }
      dynamic_reflection_name = "alpha";
    }};

// @test reflection.audit.unsigned64_typed
[[maybe_unused]] static const registrar test_reflection_unsigned64_typed{
    "reflection.audit.unsigned64_typed", [] {
      constexpr std::uint64_t max64 =
          std::numeric_limits<std::uint64_t>::max();
      const auto root = reflect::json::parse<std::uint64_t>(
          "18446744073709551615");
      check(root.has_value(), "DOM typed parse uint64 max");
      if (root) {
        check_eq(*root, max64);
      }
      const auto mid = reflect::json::parse<std::uint64_t>(
          "9223372036854775808");
      check(mid.has_value(), "DOM typed parse int64 max plus one");
      if (mid) {
        check_eq(*mid, std::uint64_t{9223372036854775808ULL});
      }
      const auto over = reflect::json::parse<std::uint64_t>(
          "18446744073709551616");
      check(!over.has_value(), "DOM typed parse uint64 overflow");
      if (!over) {
        // DOM stores integers beyond int64 as double, so the DOM fallback
        // reports a type mismatch rather than out_of_range.
        check_eq(over.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(over.error().message, std::string{"expected integer"});
      }
      const auto negative = reflect::json::parse<std::uint64_t>("-1");
      check(!negative.has_value(), "DOM typed parse uint64 negative");
      if (!negative) {
        check_eq(negative.error().code,
                 reflect::engine::error_code::out_of_range);
      }
      const auto fractional = reflect::json::parse<std::uint64_t>("1.5");
      check(!fractional.has_value(), "DOM typed parse uint64 fraction");
      if (!fractional) {
        check_eq(fractional.error().code,
                 reflect::engine::error_code::type_mismatch);
      }
      const auto record = reflect::json::parse<reflection_unsigned_field_t>(
          R"({"wide":18446744073709551615,"narrow":4294967295})");
      check(record.has_value(), "DOM typed struct uint64 max");
      if (record) {
        check_eq(record->wide, max64);
        check_eq(record->narrow, std::uint32_t{4294967295U});
      }
      const auto narrow_over =
          reflect::json::parse<reflection_unsigned_field_t>(
              R"({"wide":1,"narrow":4294967296})");
      check(!narrow_over.has_value(), "DOM typed struct uint32 overflow");
    }};

// @test reflection.audit.plain_string_boundaries
[[maybe_unused]] static const registrar test_reflection_string_boundaries{
    "reflection.audit.plain_string_boundaries", [] {
      for (std::size_t length = 0; length <= 40; ++length) {
        const std::string text(length, static_cast<char>('a' + length % 26));
        const std::string input =
            "{\"city\":\"" + text + "\",\"zip\":7}";
        const auto parsed = reflect::json::parse<reflection_address_t>(input);
        check(parsed.has_value(),
              "plain string boundary parse length " +
                  std::to_string(length));
        if (parsed) {
          check_eq(parsed->city, text);
          check_eq(parsed->zip, 7);
        }
      }
    }};


enum class reflection_bool_flag : bool { off = false, on = true };

struct reflection_u64_labeled_t {
  std::string label;
  std::uint64_t value = 0;
};

auto reflect_fields(const reflection_u64_labeled_t&) {
  return std::tuple{
      field{"label", &reflection_u64_labeled_t::label},
      field{"value", &reflection_u64_labeled_t::value},
  };
}

std::string w3_dup_a = "x";
std::string w3_dup_b = "y";

struct w3_dynamic_dup_t {
  std::string name_a;
  std::string name_b;
  std::optional<int> first;
  std::optional<int> second;

  w3_dynamic_dup_t() : name_a(w3_dup_a), name_b(w3_dup_b) {}
};

auto reflect_fields(const w3_dynamic_dup_t& input) {
  return std::tuple{
      field{std::string_view{input.name_a}, &w3_dynamic_dup_t::first},
      field{std::string_view{input.name_b}, &w3_dynamic_dup_t::second},
  };
}

// @test reflection.audit.wave3_parity
[[maybe_unused]] static const registrar test_reflection_wave3_parity{
    "reflection.audit.wave3_parity", [] {
      constexpr std::uint64_t max64 =
          std::numeric_limits<std::uint64_t>::max();
      const std::string escaped_sibling =
          R"({"label":"a\nb","value":18446744073709551615})";
      const auto sibling =
          reflect::json::parse<reflection_u64_labeled_t>(escaped_sibling);
      check(sibling.has_value(), "uint64 max with escaped sibling");
      if (sibling) {
        check_eq(sibling->label, std::string{"a\nb"});
        check_eq(sibling->value, max64);
      }
      const std::string escaped_key =
          R"({"l\u0061bel":"x","value":18446744073709551615})";
      const auto keyed =
          reflect::json::parse<reflection_u64_labeled_t>(escaped_key);
      check(keyed.has_value(), "uint64 max with escaped key");
      if (keyed) {
        check_eq(keyed->label, std::string{"x"});
        check_eq(keyed->value, max64);
      }
      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      const std::string trailing_input =
          R"({"label":"t","value":18446744073709551615} trailing)";
      const auto trailing_parsed =
          reflect::json::parse<reflection_u64_labeled_t>(trailing_input,
                                                         trailing);
      check(trailing_parsed.has_value(),
            "uint64 max with allow_trailing");
      if (trailing_parsed) {
        check_eq(trailing_parsed->value, max64);
      }

      const auto zero_unsigned =
          reflect::json::parse<std::uint64_t>("-0");
      check(zero_unsigned.has_value(), "DOM parse -0 as unsigned");
      if (zero_unsigned) {
        check_eq(*zero_unsigned, std::uint64_t{0});
      }
      const auto zero_byte = reflect::json::parse<std::uint8_t>("-0");
      check(zero_byte.has_value(), "DOM parse -0 as uint8");
      if (zero_byte) {
        check_eq(*zero_byte, std::uint8_t{0});
      }
      const auto zero_field = reflect::json::parse<reflection_u64_labeled_t>(
          R"({"label":"z","value":-0})");
      check(zero_field.has_value(), "DOM parse -0 field");
      if (zero_field) {
        check_eq(zero_field->value, std::uint64_t{0});
      }

      const document bool_doc =
          reflect::engine::to_document(reflection_bool_flag::on);
      check(bool_doc.root().is_bool(), "bool enum encodes as JSON bool");
      check_eq(bool_doc.root().as_bool(), true);
      check_eq(reflect::json::stringify(reflection_bool_flag::on),
               std::string{"true"});
      check_eq(reflect::json::stringify(reflection_bool_flag::off),
               std::string{"false"});
      const auto bool_back =
          reflect::engine::from_document<reflection_bool_flag>(bool_doc);
      check(bool_back.has_value(), "bool enum from_document");
      if (bool_back) {
        check(*bool_back == reflection_bool_flag::on, "bool enum roundtrip");
      }
      const auto bool_parsed =
          reflect::json::parse<reflection_bool_flag>("false");
      check(bool_parsed.has_value(), "bool enum parse");
      if (bool_parsed) {
        check(*bool_parsed == reflection_bool_flag::off, "bool enum off");
      }
      const auto bool_bad = reflect::json::parse<reflection_bool_flag>("1");
      check(!bool_bad.has_value(), "bool enum rejects integer");
      if (!bool_bad) {
        check_eq(bool_bad.error().message, std::string{"expected boolean"});
      }

      w3_dup_a = "x";
      w3_dup_b = "y";
      const w3_dynamic_dup_t baseline =
          parse_ok<w3_dynamic_dup_t>(R"({"x":1,"y":2})");
      check(baseline.first.has_value() && *baseline.first == 1,
            "dynamic duplicate baseline first");
      check(baseline.second.has_value() && *baseline.second == 2,
            "dynamic duplicate baseline second");
      w3_dup_a = "y";
      w3_dup_b = "y";
      const w3_dynamic_dup_t duplicate_live =
          parse_ok<w3_dynamic_dup_t>(R"({"y":5})");
      check(duplicate_live.first.has_value() &&
                *duplicate_live.first == 5,
            "duplicate live names choose first field");
      check(!duplicate_live.second.has_value(),
            "duplicate live names leave second unset");
      const auto dup_doc = reflect::json::parse(std::string_view{R"({"y":6})"});
      check(dup_doc.has_value(), "duplicate live doc parse");
      if (dup_doc) {
        const auto dup_engine =
            reflect::engine::from_document<w3_dynamic_dup_t>(*dup_doc);
        check(!dup_engine.has_value(),
              "engine duplicate live extract rejected");
        if (!dup_engine) {
          check_eq(dup_engine.error().code,
                   reflect::engine::error_code::duplicate_key);
          check_eq(dup_engine.error().message,
                   std::string{"duplicate reflected field name 'y'"});
          check_eq(dup_engine.error().path, std::string{"/y"});
        }
      }
      w3_dup_a = "x";
      w3_dup_b = "y";

      bool threw_message = false;
      try {
        const reflection_mode bad = static_cast<reflection_mode>(99);
        static_cast<void>(reflect::json::stringify(bad));
      } catch (const std::invalid_argument& problem) {
        threw_message =
            std::string_view{problem.what()}.find("reflect_enum") !=
            std::string_view::npos;
      }
      check(threw_message, "enum serialization error names hook");
    }};

struct reflection_typed_double_t {
  double score = 0.0;
};

constexpr auto reflect_fields(const reflection_typed_double_t&) {
  return std::tuple{field{"score", &reflection_typed_double_t::score}};
}

// @test reflection.audit.typed_underflow_policy
[[maybe_unused]] static const registrar test_reflection_typed_underflow{
    "reflection.audit.typed_underflow_policy", [] {
      const std::string text = R"({"score":1e-400})";
      auto dom = reflect::json::parse<reflection_typed_double_t>(text);
      check(!dom.has_value(), "DOM typed struct rejects underflow");
      if (!dom) {
        check_eq(dom.error().code,
                 reflect::engine::error_code::number_out_of_range);
        check_eq(dom.error().offset, text.find("1e-400"));
      }
      auto od = reflect::json::ondemand::parse<reflection_typed_double_t>(text);
      check(od.has_value(), "on-demand typed struct parses underflow to zero");
      if (od) {
        check_eq(od->score, 0.0);
      }
    }};

template <int Depth>
struct reflection_nest_t {
  reflection_nest_t<Depth - 1> inner;
};

template <>
struct reflection_nest_t<0> {
  int leaf = 0;
};

template <int Depth>
constexpr auto reflect_fields(const reflection_nest_t<Depth>&) {
  if constexpr (Depth == 0) {
    return std::tuple{
        field{"leaf", &reflection_nest_t<Depth>::leaf},
    };
  } else {
    return std::tuple{
        field{"inner", &reflection_nest_t<Depth>::inner},
    };
  }
}

struct reflection_order_types_t {
  int a = 0;
  int b = 0;
};

constexpr auto reflect_fields(const reflection_order_types_t&) {
  return std::tuple{
      field{"a", &reflection_order_types_t::a},
      field{"b", &reflection_order_types_t::b},
  };
}

// @test reflection.audit.deep_error_single_pass
[[maybe_unused]] static const registrar test_reflection_audit_deep_error_single_pass{
    "reflection.audit.deep_error_single_pass", [] {
      constexpr int depth = 40;
      std::string nested = "{}";
      for (int level = 0; level < depth; ++level) {
        nested = "{\"inner\":" + nested + "}";
      }
      auto doc = reflect::json::parse(nested);
      check(doc.has_value(), "deep missing leaf document parse");
      if (!doc) {
        return;
      }
      const auto failed =
          reflect::engine::from_document<reflection_nest_t<depth>>(*doc);
      check(!failed.has_value(), "deep missing leaf fails");
      if (!failed) {
        check_eq(failed.error().code,
                 reflect::engine::error_code::missing_field);
        check(failed.error().message.find("missing field 'leaf'") !=
                  std::string::npos,
              "deep error names missing leaf");
        std::string expected_path;
        for (int level = 0; level < depth; ++level) {
          expected_path += "/inner";
        }
        expected_path += "/leaf";
        check_eq(failed.error().path, expected_path);
      }
    }};

// @test reflection.audit.ordered_error_precedence
[[maybe_unused]] static const registrar test_reflection_audit_ordered_error_precedence{
    "reflection.audit.ordered_error_precedence", [] {
      const auto both_bad = reflect::json::parse<reflection_order_types_t>(
          R"({"b":"bad","a":"bad"})");
      check(!both_bad.has_value(), "out-of-order invalid fields fail");
      if (!both_bad) {
        check_eq(both_bad.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(both_bad.error().message,
                 std::string{"field 'a': expected integer"});
        check_eq(both_bad.error().path, std::string{"/a"});
      }
      const auto missing_first = reflect::json::parse<reflection_order_types_t>(
          R"({"b":"bad"})");
      check(!missing_first.has_value(), "missing required field precedes error");
      if (!missing_first) {
        check_eq(missing_first.error().code,
                 reflect::engine::error_code::missing_field);
        check_eq(missing_first.error().message,
                 std::string{"missing field 'a'"});
        check_eq(missing_first.error().path, std::string{"/a"});
      }

      reflect::engine::builder raw;
      const auto one = raw.make_int64(1);
      const auto two = raw.make_int64(2);
      const auto invalid = raw.make_string("bad");
      const document duplicate_doc = raw.finish(raw.make_object(
          {{"a", one}, {"a", invalid}, {"b", two}}));
      const auto duplicate =
          reflect::engine::from_document<reflection_order_types_t>(
              duplicate_doc);
      check(duplicate.has_value(),
            "duplicate input keys use the first occurrence");
      if (duplicate) {
        check_eq(duplicate->a, 1);
        check_eq(duplicate->b, 2);
      }
    }};

static_assert(reflect::engine::reflection_max_depth ==
                  reflect::engine::format::hard_max_depth,
              "reflection depth bound must match format hard_max_depth");

struct reflection_recursive_node_t {
  std::vector<reflection_recursive_node_t> children;
};

constexpr auto reflect_fields(const reflection_recursive_node_t&) {
  return std::tuple{
      field{"children", &reflection_recursive_node_t::children},
  };
}

document make_reflection_chain_document(std::size_t levels) {
  reflect::engine::builder raw;
  std::uint32_t root = raw.make_object({{"children", raw.make_array({})}});
  for (std::size_t level = 0; level < levels; ++level) {
    const std::uint32_t array = raw.make_array({root});
    root = raw.make_object({{"children", array}});
  }
  return raw.finish(root);
}

std::string reflection_chain_expected_path() {
  std::string path;
  const std::size_t pairs = reflect::engine::reflection_max_depth / 2;
  path.reserve(pairs * 11);
  for (std::size_t index = 0; index < pairs; ++index) {
    path += "/children/0";
  }
  return path;
}

void check_reflection_depth_error(const reflect::engine::error& problem) {
  check_eq(problem.code, reflect::engine::error_code::max_depth);
  check_eq(problem.offset, std::size_t{0});
  check_eq(problem.line, std::uint32_t{0});
  check_eq(problem.column, std::uint32_t{0});
  const std::string_view message{problem.message};
  check(message.ends_with("maximum nesting depth exceeded"),
        "depth error keeps deterministic message suffix");
  check_eq(problem.path, reflection_chain_expected_path());
}

// @test reflection.depth_bound.document_traversal
[[maybe_unused]] static const registrar test_reflection_depth_bound_document{
    "reflection.depth_bound.document_traversal", [] {
      const document boundary_doc =
          make_reflection_chain_document(
              reflect::engine::reflection_max_depth / 2 - 1);
      auto boundary =
          reflect::engine::from_document<reflection_recursive_node_t>(
              boundary_doc);
      check(boundary.has_value(),
            "document at the exact reflection depth bound converts");
      if (boundary) {
        std::size_t levels = 0;
        const reflection_recursive_node_t* cursor = &*boundary;
        while (!cursor->children.empty()) {
          cursor = &cursor->children.front();
          ++levels;
        }
        check_eq(levels,
                 reflect::engine::reflection_max_depth / 2 - 1);
      }

      const document deep_doc = make_reflection_chain_document(200000);
      auto deep_documented =
          reflect::engine::from_document<reflection_recursive_node_t>(
              deep_doc);
      check(!deep_documented.has_value(),
            "deep document returns a deterministic depth error");
      if (!deep_documented) {
        check_reflection_depth_error(deep_documented.error());
      }
      auto deep_value =
          reflect::engine::from_value<reflection_recursive_node_t>(
              deep_doc.root());
      check(!deep_value.has_value(),
            "deep value returns a deterministic depth error");
      if (!deep_value) {
        check_reflection_depth_error(deep_value.error());
      }
    }};

// @test reflection.depth_bound.slim_type_error_diagnostics
[[maybe_unused]] static const registrar test_reflection_depth_bound_slim_error{
    "reflection.depth_bound.slim_type_error_diagnostics", [] {
      const std::size_t levels = 80;
      reflect::engine::builder raw;
      std::uint32_t root =
          raw.make_object({{"children", raw.make_string("bad")}});
      for (std::size_t level = 0; level < levels; ++level) {
        const std::uint32_t array = raw.make_array({root});
        root = raw.make_object({{"children", array}});
      }
      const document doc = raw.finish(root);
      std::string expected_path;
      for (std::size_t level = 0; level < levels; ++level) {
        expected_path += "/children/0";
      }
      expected_path += "/children";

      auto check_error = [&](const reflect::engine::error& problem) {
        check_eq(problem.code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(problem.offset, std::size_t{0});
        check_eq(problem.line, std::uint32_t{0});
        check_eq(problem.column, std::uint32_t{0});
        check_eq(problem.path, expected_path);
        check(problem.message.ends_with("expected array"),
              "deep type error keeps leaf diagnostic");
        check_eq(problem.message.find("field 'children':"),
                 std::size_t{0});
      };
      const auto from_doc =
          reflect::engine::from_document<reflection_recursive_node_t>(doc);
      check(!from_doc.has_value(), "deep malformed document fails");
      if (!from_doc) {
        check_error(from_doc.error());
      }
      const auto from_val =
          reflect::engine::from_value<reflection_recursive_node_t>(doc.root());
      check(!from_val.has_value(), "deep malformed value fails");
      if (!from_val) {
        check_error(from_val.error());
      }
    }};

// @test reflection.depth_bound.value_serialization
[[maybe_unused]] static const registrar test_reflection_depth_bound_serialization{
    "reflection.depth_bound.value_serialization", [] {
      reflection_recursive_node_t value;
      reflection_recursive_node_t* cursor = &value;
      const std::size_t max_levels =
          reflect::engine::reflection_max_depth / 2 - 1;
      for (std::size_t level = 0; level < max_levels; ++level) {
        cursor->children.emplace_back();
        cursor = &cursor->children.back();
      }
      const document built = reflect::engine::to_document(value);
      auto roundtrip =
          reflect::engine::from_document<reflection_recursive_node_t>(built);
      check(roundtrip.has_value(),
            "value at the exact reflection depth bound round-trips");

      cursor->children.emplace_back();
      bool document_threw = false;
      try {
        static_cast<void>(reflect::engine::to_document(value));
      } catch (const std::length_error& problem) {
        document_threw =
            std::string_view{problem.what()} ==
            "maximum nesting depth exceeded";
      }
      check(document_threw,
            "deep to_document throws deterministic length_error");

      bool stringify_threw = false;
      try {
        static_cast<void>(reflect::json::stringify(value));
      } catch (const std::length_error& problem) {
        stringify_threw =
            std::string_view{problem.what()} ==
            "maximum nesting depth exceeded";
      }
      check(stringify_threw,
            "deep stringify throws deterministic length_error");

      auto fallible_depth = reflect::engine::try_to_document(value);
      check(!fallible_depth.has_value(),
            "deep try_to_document returns error");
      if (!fallible_depth) {
        check_eq(fallible_depth.error().code,
                 reflect::engine::error_code::max_depth);
        check(std::string_view{fallible_depth.error().message}.ends_with(
                  "maximum nesting depth exceeded"),
              "fallible depth error keeps deterministic message suffix");
        check(!fallible_depth.error().path.empty(),
              "fallible depth error carries a path");
      }
      auto fallible_stringify = reflect::json::try_stringify(value);
      check(!fallible_stringify.has_value(),
            "deep try_stringify returns error");
      if (!fallible_stringify) {
        check_eq(fallible_stringify.error().code,
                 reflect::engine::error_code::max_depth);
        check(std::string_view{fallible_stringify.error().message}.ends_with(
                  "maximum nesting depth exceeded"),
              "fallible stringify depth error keeps message suffix");
        check(!fallible_stringify.error().path.empty(),
              "fallible stringify depth error carries a path");
      }
    }};


struct reflection_direct_scalar_t {
  int id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const reflection_direct_scalar_t&) {
  return std::tuple{
      field{"id", &reflection_direct_scalar_t::id},
      field{"name", &reflection_direct_scalar_t::name},
      field{"active", &reflection_direct_scalar_t::active},
      field{"score", &reflection_direct_scalar_t::score},
  };
}

struct reflection_direct_nested_t {
  std::vector<std::vector<int>> matrix;
  std::array<reflection_direct_scalar_t, 2> records{};
  std::map<std::string, int> ordered;
  std::unordered_map<std::string, int> hashed;
  std::optional<std::string> note;
};

auto reflect_fields(const reflection_direct_nested_t&) {
  return std::tuple{
      field{"matrix", &reflection_direct_nested_t::matrix},
      field{"records", &reflection_direct_nested_t::records},
      field{"ordered", &reflection_direct_nested_t::ordered},
      field{"hashed", &reflection_direct_nested_t::hashed},
      field{"note", &reflection_direct_nested_t::note},
  };
}

struct reflection_direct_enum_t {
  reflection_mode mode = reflection_mode::fast;
  int count = 0;
};

auto reflect_fields(const reflection_direct_enum_t&) {
  return std::tuple{
      field{"mode", &reflection_direct_enum_t::mode},
      field{"count", &reflection_direct_enum_t::count},
  };
}

struct reflection_direct_numbers_t {
  std::vector<int> numbers;
};

auto reflect_fields(const reflection_direct_numbers_t&) {
  return std::tuple{
      field{"numbers", &reflection_direct_numbers_t::numbers},
  };
}

// @test reflection.audit.direct_build_hot_paths
[[maybe_unused]] static const registrar test_reflection_direct_build_hot_paths{
    "reflection.audit.direct_build_hot_paths", [] {
      const std::vector<reflection_direct_scalar_t> records{
          reflection_direct_scalar_t{1, "one", true, 1.5},
          reflection_direct_scalar_t{2, "two", false, 2.25},
      };
      const document record_doc = reflect::engine::to_document(records);
      check_eq(reflect::json::stringify(record_doc),
               std::string{R"([{"id":1,"name":"one","active":true,"score":1.5},)"
                           R"({"id":2,"name":"two","active":false,"score":2.25}])"});
      check_eq(record_doc.node_count(), std::size_t{12});
      check_eq(record_doc.root().size(), std::size_t{2});
      const auto record_back =
          reflect::engine::from_document<std::vector<
              reflection_direct_scalar_t>>(record_doc);
      check(record_back.has_value(), "scalar record roundtrip");
      if (record_back) {
        check_eq(record_back->size(), std::size_t{2});
        check_eq(record_back->front().id, 1);
        check_eq(record_back->front().name, std::string{"one"});
        check_eq(record_back->front().active, true);
        check_eq(record_back->front().score, 1.5);
        check_eq(record_back->back().id, 2);
        check_eq(record_back->back().name, std::string{"two"});
      }

      const std::vector<std::vector<int>> matrix{{1, 2}, {}, {3}};
      check_eq(json_of(matrix), std::string{"[[1,2],[],[3]]"});
      const auto matrix_doc = reflect::engine::to_document(matrix);
      check_eq(reflect::json::stringify(matrix_doc),
               std::string{"[[1,2],[],[3]]"});
      const auto matrix_back =
          reflect::engine::from_document<std::vector<std::vector<int>>>(
              matrix_doc);
      check(matrix_back.has_value(), "nested vector staging roundtrip");
      if (matrix_back) {
        check_eq(matrix_back->size(), std::size_t{3});
        check_eq((*matrix_back)[0][1], 2);
        check_eq((*matrix_back)[1].size(), std::size_t{0});
        check_eq((*matrix_back)[2][0], 3);
      }

      reflection_direct_nested_t nested;
      nested.matrix = {{4, 5}, {6}};
      nested.records[0] = reflection_direct_scalar_t{3, "a", true, 0.5};
      nested.records[1] = reflection_direct_scalar_t{4, "b", false, 0.25};
      nested.ordered = {{"b", 2}, {"a", 1}};
      nested.hashed = {{"y", 8}, {"x", 7}};
      nested.note = std::string{"n"};
      const document nested_doc = reflect::engine::to_document(nested);
      const std::string nested_json = reflect::json::stringify(nested_doc);
      check_eq(nested_json,
               std::string{R"({"matrix":[[4,5],[6]],)"
                           R"("records":[{"id":3,"name":"a","active":true,"score":0.5},)"
                           R"({"id":4,"name":"b","active":false,"score":0.25}],)"
                           R"("ordered":{"a":1,"b":2},)"
                           R"("hashed":{"x":7,"y":8},"note":"n"})"});
      const auto nested_back =
          reflect::engine::from_document<reflection_direct_nested_t>(
              nested_doc);
      check(nested_back.has_value(), "nested containers roundtrip");
      if (nested_back) {
        check_eq(nested_back->matrix[0][1], 5);
        check_eq(nested_back->records[1].name, std::string{"b"});
        check_eq(nested_back->ordered.at("a"), 1);
        check_eq(nested_back->hashed.at("y"), 8);
        check(nested_back->note.has_value() &&
                  *nested_back->note == std::string{"n"},
              "optional field roundtrip");
      }

      const std::map<std::string, std::vector<int>> map_vectors{
          {"b", {3}}, {"a", {1, 2}}};
      check_eq(json_of(map_vectors),
               std::string{R"({"a":[1,2],"b":[3]})"});
      const std::map<std::string, reflection_direct_scalar_t> map_records{
          {"z", reflection_direct_scalar_t{9, "z", false, 0.75}},
          {"a", reflection_direct_scalar_t{1, "a", true, 1.25}},
      };
      const document map_records_doc =
          reflect::engine::to_document(map_records);
      check_eq(map_records_doc.root().key_at(0), std::string_view{"a"});
      check_eq(map_records_doc.root().key_at(1), std::string_view{"z"});
      check_eq(reflect::json::stringify(map_records_doc),
               std::string{R"({"a":{"id":1,"name":"a","active":true,"score":1.25},)"
                           R"("z":{"id":9,"name":"z","active":false,"score":0.75}})"});
      const auto map_records_back =
          reflect::engine::from_document<
              std::map<std::string, reflection_direct_scalar_t>>(
              map_records_doc);
      check(map_records_back.has_value(), "map of records roundtrip");
      if (map_records_back) {
        check_eq(map_records_back->at("z").name, std::string{"z"});
      }
    }};

// @test reflection.audit.direct_read_hot_paths
[[maybe_unused]] static const registrar test_reflection_direct_read_hot_paths{
    "reflection.audit.direct_read_hot_paths", [] {
      builder raw;
      const auto kept_name = raw.make_string("kept");
      const auto first_id = raw.make_int64(4);
      const auto unknown = raw.make_int64(1);
      const auto second_id = raw.make_int64(7);
      const auto active = raw.make_bool(true);
      const auto score = raw.make_double(2.5);
      const document duplicate_doc = raw.finish(raw.make_object({
          {"name", kept_name},
          {"id", first_id},
          {"unknown", unknown},
          {"id", second_id},
          {"active", active},
          {"score", score},
      }));
      const auto document_read =
          reflect::engine::from_document<reflection_direct_scalar_t>(
              duplicate_doc);
      check(document_read.has_value(), "first duplicate field wins");
      if (document_read) {
        check_eq(document_read->id, 4);
        check_eq(document_read->name, std::string{"kept"});
        check_eq(document_read->active, true);
        check_eq(document_read->score, 2.5);
      }
      const auto value_read =
          reflect::engine::from_value<reflection_direct_scalar_t>(
              duplicate_doc.root());
      check(value_read.has_value(), "value extraction matches document");
      if (value_read) {
        check_eq(value_read->id, 4);
        check_eq(value_read->name, std::string{"kept"});
      }

      const reflection_direct_enum_t enum_input{reflection_mode::safe, 3};
      const document enum_doc = reflect::engine::to_document(enum_input);
      check_eq(reflect::json::stringify(enum_doc),
               std::string{R"({"mode":"safe","count":3})"});
      const auto enum_back =
          reflect::engine::from_document<reflection_direct_enum_t>(enum_doc);
      check(enum_back.has_value(), "named enum roundtrip");
      if (enum_back) {
        check(enum_back->mode == reflection_mode::safe,
              "named enum preserved");
        check_eq(enum_back->count, 3);
      }
      const auto bad_enum = reflect::json::parse(
          std::string_view{R"({"mode":"oops","count":1})"});
      check(bad_enum.has_value(), "bad enum document parse");
      if (bad_enum) {
        const auto enum_failed =
            reflect::engine::from_document<reflection_direct_enum_t>(
                *bad_enum);
        check(!enum_failed, "unknown enum name rejected");
        if (!enum_failed) {
          check_eq(enum_failed.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(enum_failed.error().message,
                   std::string{"field 'mode': unknown enum value 'oops'"});
          check_eq(enum_failed.error().path, std::string{"/mode"});
        }
      }

      const auto bad_bool = reflect::json::parse(std::string_view{
          R"({"id":1,"name":"n","active":1,"score":1.0})"});
      check(bad_bool.has_value(), "bad bool document parse");
      if (bad_bool) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_scalar_t>(
                *bad_bool);
        check(!failed, "integer rejected for bool field");
        if (!failed) {
          check_eq(failed.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(failed.error().offset, std::size_t{0});
          check_eq(failed.error().message,
                   std::string{"field 'active': expected boolean"});
          check_eq(failed.error().path, std::string{"/active"});
        }
      }

      const auto bad_names = reflect::json::parse(std::string_view{
          R"({"id":1,"name":5,"active":true,"score":1.0})"});
      check(bad_names.has_value(), "bad string document parse");
      if (bad_names) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_scalar_t>(
                *bad_names);
        check(!failed, "integer rejected for string field");
        if (!failed) {
          check_eq(failed.error().message,
                   std::string{"field 'name': expected string"});
          check_eq(failed.error().path, std::string{"/name"});
        }
      }

      const auto bad_number = reflect::json::parse(std::string_view{
          R"({"id":1,"name":"n","active":true,"score":"x"})"});
      check(bad_number.has_value(), "bad number document parse");
      if (bad_number) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_scalar_t>(
                *bad_number);
        check(!failed, "string rejected for number field");
        if (!failed) {
          check_eq(failed.error().message,
                   std::string{"field 'score': expected number"});
          check_eq(failed.error().path, std::string{"/score"});
        }
      }

      const auto bad_integer = reflect::json::parse(std::string_view{
          R"({"id":"x","name":"n","active":true,"score":1.0})"});
      check(bad_integer.has_value(), "bad integer document parse");
      if (bad_integer) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_scalar_t>(
                *bad_integer);
        check(!failed, "string rejected for integer field");
        if (!failed) {
          check_eq(failed.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(failed.error().message,
                   std::string{"field 'id': expected integer"});
          check_eq(failed.error().path, std::string{"/id"});
        }
      }

      const auto bad_vector = reflect::json::parse(std::string_view{
          R"({"numbers":[1,"two",3]})"});
      check(bad_vector.has_value(), "bad vector document parse");
      if (bad_vector) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_numbers_t>(
                *bad_vector);
        check(!failed, "wrong vector element rejected");
        if (!failed) {
          check_eq(failed.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(failed.error().offset, std::size_t{0});
          check_eq(failed.error().message,
                   std::string{"field 'numbers': expected integer"});
          check_eq(failed.error().path, std::string{"/numbers/1"});
        }
      }

      const auto missing_vector_item = reflect::json::parse(
          std::string_view{R"({"numbers":[1,null]})"});
      check(missing_vector_item.has_value(),
            "null vector element document parse");
      if (missing_vector_item) {
        const auto failed =
            reflect::engine::from_document<reflection_direct_numbers_t>(
                *missing_vector_item);
        check(!failed, "null vector element rejected");
        if (!failed) {
          check_eq(failed.error().message,
                   std::string{"field 'numbers': expected integer"});
          check_eq(failed.error().path, std::string{"/numbers/1"});
        }
      }
    }};

struct reflection_long_names_t {
  int first = 0;
  int second = 0;
};

auto reflect_fields(const reflection_long_names_t&) {
  return std::tuple{
      field{"long_field_one", &reflection_long_names_t::first},
      field{"long_field_two", &reflection_long_names_t::second},
  };
}

struct reflection_direct_map_t {
  std::map<std::string, int> counts;
  std::unordered_map<std::string, std::string> labels;
};

auto reflect_fields(const reflection_direct_map_t&) {
  return std::tuple{
      field{"counts", &reflection_direct_map_t::counts},
      field{"labels", &reflection_direct_map_t::labels},
  };
}

struct reflection_direct_inherited_base_t {
  int base_value = 0;
};

struct reflection_direct_inherited_t : reflection_direct_inherited_base_t {
  int own_value = 0;
};

constexpr auto reflect_fields(const reflection_direct_inherited_base_t&) {
  return std::tuple{
      field{"base_value", &reflection_direct_inherited_base_t::base_value},
  };
}

constexpr auto reflect_fields(const reflection_direct_inherited_t&) {
  return std::tuple{
      field{"own_value", &reflection_direct_inherited_t::own_value},
  };
}

constexpr auto reflect_bases(const reflection_direct_inherited_t&) {
  return std::tuple{reflect::engine::base<reflection_direct_inherited_base_t>{}};
}

// @test reflection.audit.direct_member_append_and_scalar_read
[[maybe_unused]] static const registrar
    test_reflection_direct_member_append_and_scalar_read{
        "reflection.audit.direct_member_append_and_scalar_read", [] {
          const reflection_long_names_t names{1, 2};
          const document names_doc = reflect::engine::to_document(names);
          check_eq(reflect::json::stringify(names_doc),
                   std::string{R"({"long_field_one":1,"long_field_two":2})"});
          const auto long_input = reflect::json::parse(std::string_view{
              R"({"long_field_one":3,"unknown":9,"long_field_two":4,)"
              R"("long_field_one":5})"});
          check(long_input.has_value(), "long field name document parse");
          if (long_input) {
            const auto parsed =
                reflect::engine::from_document<reflection_long_names_t>(
                    *long_input);
            check(parsed.has_value(), "long field names resolve");
            if (parsed) {
              check_eq(parsed->first, 5);
              check_eq(parsed->second, 4);
            }
          }

          const reflection_direct_map_t maps{
              {{"b", 2}, {"a", 1}}, {{"z", "last"}, {"a", "first"}}};
          const document map_doc = reflect::engine::to_document(maps);
          check_eq(reflect::json::stringify(map_doc),
                   std::string{R"({"counts":{"a":1,"b":2},)"
                               R"("labels":{"a":"first","z":"last"}})"});
          const auto map_back =
              reflect::engine::from_document<reflection_direct_map_t>(map_doc);
          check(map_back.has_value(), "direct map conversion roundtrip");
          if (map_back) {
            check_eq(map_back->counts.at("b"), 2);
            check_eq(map_back->labels.at("z"), std::string{"last"});
          }

          reflection_direct_inherited_t inherited;
          inherited.base_value = 7;
          inherited.own_value = 8;
          const document inherited_doc =
              reflect::engine::to_document(inherited);
          check_eq(reflect::json::stringify(inherited_doc),
                   std::string{R"({"base_value":7,"own_value":8})"});
          const auto inherited_back =
              reflect::engine::from_document<reflection_direct_inherited_t>(
                  inherited_doc);
          check(inherited_back.has_value(), "inherited direct build roundtrip");
          if (inherited_back) {
            check_eq(inherited_back->base_value, 7);
            check_eq(inherited_back->own_value, 8);
          }

          const std::vector<reflection_direct_scalar_t> records{
              reflection_direct_scalar_t{1, "one", true, 1.5},
              reflection_direct_scalar_t{2, "two", false, 2.5}};
          const document records_doc = reflect::engine::to_document(records);
          const auto records_back =
              reflect::engine::from_document<std::vector<
                  reflection_direct_scalar_t>>(records_doc);
          check(records_back.has_value(), "vector direct object read");
          if (records_back) {
            check_eq(records_back->size(), std::size_t{2});
            check_eq((*records_back)[1].name, std::string{"two"});
            check_eq((*records_back)[1].score, 2.5);
          }
          const auto bad_record = reflect::json::parse(std::string_view{
              R"([{"id":1,"name":"ok","active":true,"score":1.0},)"
              R"({"id":"bad","name":"x","active":false,"score":2.0}])"});
          check(bad_record.has_value(), "vector direct error document parse");
          if (bad_record) {
            const auto failed =
                reflect::engine::from_document<std::vector<
                    reflection_direct_scalar_t>>(*bad_record);
            check(!failed, "vector direct object read error");
            if (!failed) {
              check_eq(failed.error().code,
                       reflect::engine::error_code::type_mismatch);
              check_eq(failed.error().message,
                       std::string{"field 'id': expected integer"});
              check_eq(failed.error().path, std::string{"/1/id"});
              check_eq(failed.error().offset, std::size_t{0});
            }
          }
        }};

}  // namespace
