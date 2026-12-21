#include <cmath>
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

}  // namespace
