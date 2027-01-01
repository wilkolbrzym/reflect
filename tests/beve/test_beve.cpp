#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::engine::result;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

namespace {

struct typed_record {
  std::string name;
  int count = 0;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const typed_record&) {
  return std::tuple{
      reflect::engine::field{"name", &typed_record::name},
      reflect::engine::field{"count", &typed_record::count},
      reflect::engine::field{"active", &typed_record::active},
      reflect::engine::field{"score", &typed_record::score},
  };
}

std::string bytes(std::initializer_list<unsigned int> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned int value : values) {
    out.push_back(static_cast<char>(value & 0xFFU));
  }
  return out;
}

std::string compressed(std::uint64_t value) {
  std::string out;
  reflect::beve::serializer::append_compressed(out, value);
  return out;
}

std::string tagged_string(std::string_view text) {
  std::string out;
  out.push_back(static_cast<char>(0x02U));
  out += compressed(static_cast<std::uint64_t>(text.size()));
  out.append(text);
  return out;
}

std::string canonical_int(std::int64_t value) {
  std::string out;
  out.push_back(static_cast<char>(0x69U));
  const auto raw = static_cast<std::uint64_t>(value);
  for (unsigned int shift = 0; shift < 64U; shift += 8U) {
    out.push_back(static_cast<char>((raw >> shift) & 0xFFU));
  }
  return out;
}

std::string canonical_double(double value) {
  std::string out;
  out.push_back(static_cast<char>(0x61U));
  const auto raw = std::bit_cast<std::uint64_t>(value);
  for (unsigned int shift = 0; shift < 64U; shift += 8U) {
    out.push_back(static_cast<char>((raw >> shift) & 0xFFU));
  }
  return out;
}

result<document> parse_beve(std::string_view input,
                            parse_options options = {}) {
  return reflect::beve::parser::parse(input, options);
}

std::string stringify_beve(const document& doc) {
  return reflect::beve::serializer::stringify(doc);
}

std::string canonical_bytes(const document& doc) {
  return reflect::format::stringify<reflect::beve::tag>(doc);
}

result<document> format_parse_beve(std::string_view input,
                                   parse_options options = {}) {
  return reflect::format::parse<reflect::beve::tag>(input, options);
}

static_assert(reflect::format::format_frontend<reflect::beve::tag>);
static_assert(reflect::format::is_format_frontend_v<reflect::beve::tag>);
static_assert(reflect::format::format_traits<reflect::beve::tag>::frontend);
static_assert(reflect::format::format_traits<reflect::beve::tag>::parse);
static_assert(reflect::format::format_traits<reflect::beve::tag>::stringify);
static_assert(reflect::format::format_traits<reflect::beve::tag>::validate);
static_assert(reflect::format::format_traits<reflect::beve::tag>::parse_typed);
static_assert(
    reflect::format::format_traits<reflect::beve::tag>::stringify_typed);
static_assert(!reflect::format::format_traits<reflect::beve::tag>::native_validate);
static_assert(!reflect::format::format_traits<reflect::beve::tag>::stream);
static_assert(!reflect::format::format_traits<reflect::beve::tag>::ondemand);
static_assert(reflect::format::format_name<reflect::beve::tag>() ==
              std::string_view{"beve"});
static_assert(reflect::format::format_traits<reflect::beve::tag>::name() ==
              std::string_view{"beve"});
static_assert(reflect::engine::format::format_name<reflect::beve::tag>() ==
              std::string_view{"beve"});
static_assert(!reflect::format::native_validate_format<reflect::beve::tag>);
static_assert(!reflect::format::stream_format<reflect::beve::tag>);
static_assert(!reflect::format::ondemand_format<reflect::beve::tag>);
static_assert(
    reflect::beve::format_name(reflect::beve::frontend) ==
    std::string_view{"beve"});

// @test beve.contract.hooks
[[maybe_unused]] static const registrar test_beve_contract_hooks{
    "beve.contract.hooks", [] {
      const parse_options defaults;
      check_eq(defaults.max_depth, std::size_t{512});
      check_eq(defaults.allow_trailing, false);
      check_eq(defaults.validate_utf8, true);
      check(defaults.duplicates == duplicate_keys::last_wins,
            "default duplicate policy is last_wins");

      result<document> parsed =
          reflect::engine::format::parse<reflect::beve::tag>(bytes({0x00U}));
      check(parsed.has_value(), "engine format parse accepts BEVE null");
      check(parsed->root().is_null(), "null root kind");
      check_eq(reflect::engine::format::stringify_document<reflect::beve::tag>(
                   *parsed),
               bytes({0x00U}));
    }};

// @test beve.golden.scalars
[[maybe_unused]] static const registrar test_beve_golden_scalars{
    "beve.golden.scalars", [] {
      reflect::engine::builder null_builder;
      const std::uint32_t null_node = null_builder.make_null();
      const document null_doc = null_builder.finish(null_node);
      check_eq(canonical_bytes(null_doc), bytes({0x00U}));

      const document false_doc = reflect::engine::to_document(false);
      check_eq(canonical_bytes(false_doc), bytes({0x08U}));

      const document true_doc = reflect::engine::to_document(true);
      check_eq(canonical_bytes(true_doc), bytes({0x18U}));

      const document zero_doc = reflect::engine::to_document(std::int64_t{0});
      check_eq(canonical_bytes(zero_doc),
               bytes({0x69U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
                      0x00U}));

      const document one_doc = reflect::engine::to_document(std::int64_t{1});
      check_eq(canonical_bytes(one_doc), canonical_int(1));

      const document negative_doc =
          reflect::engine::to_document(std::int64_t{-2});
      check_eq(canonical_bytes(negative_doc),
               bytes({0x69U, 0xFEU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU,
                      0xFFU}));

      const document double_doc = reflect::engine::to_document(1.5);
      check_eq(canonical_bytes(double_doc),
               bytes({0x61U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xF8U,
                      0x3FU}));

      const document string_doc = reflect::engine::to_document(std::string{"hi"});
      check_eq(canonical_bytes(string_doc),
               bytes({0x02U, 0x08U, 'h', 'i'}));

      const document empty_string_doc =
          reflect::engine::to_document(std::string{});
      check_eq(canonical_bytes(empty_string_doc), bytes({0x02U, 0x00U}));
    }};

// @test beve.golden.containers
[[maybe_unused]] static const registrar test_beve_golden_containers{
    "beve.golden.containers", [] {
      const document empty_array =
          reflect::engine::to_document(std::vector<int>{});
      check_eq(canonical_bytes(empty_array), bytes({0x05U, 0x00U}));

      reflect::engine::builder empty_builder;
      const std::uint32_t empty_object_node =
          empty_builder.make_object(std::vector<
                                    reflect::engine::builder::object_entry>{});
      const document empty_object = empty_builder.finish(empty_object_node);
      check_eq(canonical_bytes(empty_object), bytes({0x03U, 0x00U}));

      const document array_doc = reflect::engine::to_document(
          std::vector<std::string>{"x"});
      check_eq(canonical_bytes(array_doc),
               bytes({0x05U, 0x04U, 0x02U, 0x04U, 'x'}));

      // Parse then canonical stringify checks exact member order and layout.
      const std::string wire = bytes({0x03U, 0x08U, 0x04U, 0x61U, 0x69U,
                                      0x01U, 0x00U, 0x00U, 0x00U, 0x00U,
                                      0x00U, 0x00U, 0x00U, 0x04U, 0x62U,
                                      0x18U});
      result<document> parsed = parse_beve(wire);
      check(parsed.has_value(), "golden object parses");
      if (parsed) {
        check_eq(parsed->root().size(), std::size_t{2});
        check_eq(parsed->root().key_at(0), std::string_view{"a"});
        check_eq(parsed->root().key_at(1), std::string_view{"b"});
        check_eq(parsed->root()["a"].as_int64(), std::int64_t{1});
        check(parsed->root()["b"].as_bool(), "b is true");
        check_eq(canonical_bytes(*parsed), wire);
      }

      const std::string array_wire =
          bytes({0x05U, 0x0CU, 0x00U, 0x18U, 0x02U, 0x04U, 'x'});
      result<document> parsed_array = parse_beve(array_wire);
      check(parsed_array.has_value(), "golden array parses");
      if (parsed_array) {
        check_eq(parsed_array->root().size(), std::size_t{3});
        check(parsed_array->root()[0].is_null(), "element 0 null");
        check(parsed_array->root()[1].as_bool(), "element 1 true");
        check_eq(parsed_array->root()[2].as_string(), std::string_view{"x"});
        check_eq(canonical_bytes(*parsed_array), array_wire);
      }
    }};

// @test beve.stringify.document_and_value
[[maybe_unused]] static const registrar test_beve_stringify_document_and_value{
    "beve.stringify.document_and_value", [] {
      document doc = reflect::engine::to_document(typed_record{
          "Ada", -7, true, 2.5});
      const std::string direct = stringify_beve(doc);
      const std::string facade = canonical_bytes(doc);
      check_eq(direct, facade);
      check_eq(stringify_beve(doc), direct);

      result<document> reparsed = parse_beve(direct);
      check(reparsed.has_value(), "canonical bytes parse");
      if (reparsed) {
        check_eq(stringify_beve(*reparsed), direct);
        check_eq(reparsed->root()["name"].as_string(),
                 std::string_view{"Ada"});
        check_eq(reparsed->root()["count"].as_int64(), std::int64_t{-7});
        check(reparsed->root()["active"].as_bool(), "active true");
        check_eq(reparsed->root()["score"].as_double(), 2.5);
      }

      const std::string value_bytes =
          reflect::beve::serializer::stringify(reparsed->root());
      check_eq(value_bytes, direct);
    }};

// @test beve.roundtrip.typed
[[maybe_unused]] static const registrar test_beve_roundtrip_typed{
    "beve.roundtrip.typed", [] {
      const typed_record input{"Grace", 85, true, 99.25};
      const std::string encoded =
          reflect::engine::format::stringify<reflect::beve::tag>(input);
      result<typed_record> parsed =
          reflect::engine::format::parse_typed<reflect::beve::tag,
                                               typed_record>(encoded);
      check(parsed.has_value(), "engine typed parse succeeds");
      if (parsed) {
        check_eq(parsed->name, input.name);
        check_eq(parsed->count, input.count);
        check_eq(parsed->active, input.active);
        check_eq(parsed->score, input.score);
      }

      const std::string via_facade =
          reflect::format::stringify_typed<typed_record, reflect::beve::tag>(
              input);
      check_eq(via_facade, encoded);
      result<typed_record> facade_parsed =
          reflect::format::parse_typed<typed_record, reflect::beve::tag>(
              via_facade);
      check(facade_parsed.has_value(), "facade typed parse succeeds");
      if (facade_parsed) {
        check_eq(facade_parsed->name, input.name);
        check_eq(facade_parsed->count, input.count);
        check_eq(facade_parsed->active, input.active);
        check_eq(facade_parsed->score, input.score);
      }

      result<typed_record> mismatched =
          reflect::format::parse_typed<typed_record, reflect::beve::tag>(
              reflect::engine::format::stringify<reflect::beve::tag>(
                  std::vector<int>{1, 2, 3}));
      check(!mismatched.has_value(), "array input fails typed conversion");
      if (!mismatched) {
        check(!mismatched.error().message.empty(), "conversion error message");
      }
    }};

// @test beve.parse.numbers
[[maybe_unused]] static const registrar test_beve_parse_numbers{
    "beve.parse.numbers", [] {
      check_eq(parse_beve(bytes({0x09U, 0xFEU}))->root().as_int64(),
               std::int64_t{-2});
      check_eq(parse_beve(bytes({0x29U, 0x34U, 0x12U}))->root().as_int64(),
               std::int64_t{4660});
      check_eq(parse_beve(bytes({0x49U, 0xFEU, 0xFFU, 0xFFU, 0xFFU}))
                   ->root()
                   .as_int64(),
               std::int64_t{-2});
      check_eq(parse_beve(bytes({0x11U, 0xFFU}))->root().as_int64(),
               std::int64_t{255});
      check_eq(parse_beve(bytes({0x31U, 0x34U, 0x12U}))->root().as_int64(),
               std::int64_t{4660});
      check_eq(parse_beve(bytes({0x51U, 0x78U, 0x56U, 0x34U, 0x12U}))
                   ->root()
                   .as_int64(),
               std::int64_t{305419896});

      result<document> f32 = parse_beve(bytes(
          {0x41U, 0x00U, 0x00U, 0xC0U, 0x3FU}));
      check(f32.has_value(), "f32 parses");
      if (f32) {
        check(f32->root().is_double(), "f32 is floating");
        check_eq(f32->root().as_double(), 1.5);
      }

      result<document> f64 = parse_beve(canonical_double(-0.5));
      check(f64.has_value(), "f64 parses");
      if (f64) {
        check_eq(f64->root().as_double(), -0.5);
      }

      const std::string u64_max =
          bytes({0x71U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU,
                 0xFFU});
      result<document> big_unsigned = parse_beve(u64_max);
      check(big_unsigned.has_value(), "u64 max parses");
      if (big_unsigned) {
        check(big_unsigned->root().is_double(),
              "u64 above int64 becomes double");
        check_eq(big_unsigned->root().as_double(),
                 static_cast<double>(~std::uint64_t{0}));
      }

      const std::string u64_fit =
          bytes({0x71U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU,
                 0x7FU});
      result<document> fit = parse_beve(u64_fit);
      check(fit.has_value(), "u64 int64 max parses");
      if (fit) {
        check(fit->root().is_int64(), "u64 int64 max stays integer");
        check_eq(fit->root().as_int64(),
                 (std::numeric_limits<std::int64_t>::max)());
      }
    }};

// @test beve.parse.typed_arrays
[[maybe_unused]] static const registrar test_beve_parse_typed_arrays{
    "beve.parse.typed_arrays", [] {
      // f64 typed array: tag 0x64, count 2, 1.5 and -0.5.
      const std::string f64_array = bytes(
          {0x64U, 0x08U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xF8U,
           0x3FU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xE0U, 0xBFU});
      result<document> doubles = parse_beve(f64_array);
      check(doubles.has_value(), "f64 typed array parses");
      if (doubles) {
        check(doubles->root().is_array(), "typed array is array");
        check_eq(doubles->root().size(), std::size_t{2});
        check_eq(doubles->root()[0].as_double(), 1.5);
        check_eq(doubles->root()[1].as_double(), -0.5);
        check_eq(canonical_bytes(*doubles),
                 bytes({0x05U, 0x08U}) + canonical_double(1.5) +
                     canonical_double(-0.5));
      }

      // i16 typed array: tag 0x4C, count 2, values -1 and 2.
      result<document> signed_values =
          parse_beve(bytes({0x2CU, 0x08U, 0xFFU, 0xFFU, 0x02U, 0x00U}));
      check(signed_values.has_value(), "i16 typed array parses");
      if (signed_values) {
        check_eq(signed_values->root()[0].as_int64(), std::int64_t{-1});
        check_eq(signed_values->root()[1].as_int64(), std::int64_t{2});
      }

      // u8 typed array: tag 0x14, count 3, values 1, 2, 255.
      result<document> unsigned_values =
          parse_beve(bytes({0x14U, 0x0CU, 0x01U, 0x02U, 0xFFU}));
      check(unsigned_values.has_value(), "u8 typed array parses");
      if (unsigned_values) {
        check_eq(unsigned_values->root().size(), std::size_t{3});
        check_eq(unsigned_values->root()[2].as_int64(), std::int64_t{255});
      }

      // Boolean typed array: tag 0x1C, count 5, bits 10110 (LSB first).
      result<document> bools =
          parse_beve(bytes({0x1CU, 0x14U, 0x16U}));
      check(bools.has_value(), "bool typed array parses");
      if (bools) {
        check_eq(bools->root().size(), std::size_t{5});
        check(!bools->root()[0].as_bool(), "bit 0 false");
        check(bools->root()[1].as_bool(), "bit 1 true");
        check(bools->root()[2].as_bool(), "bit 2 true");
        check(!bools->root()[3].as_bool(), "bit 3 false");
        check(bools->root()[4].as_bool(), "bit 4 true");
      }

      // String typed array: tag 0x3C, count 2, "a", "bc".
      result<document> strings =
          parse_beve(bytes({0x3CU, 0x08U, 0x04U, 'a', 0x08U, 'b', 'c'}));
      check(strings.has_value(), "string typed array parses");
      if (strings) {
        check_eq(strings->root().size(), std::size_t{2});
        check_eq(strings->root()[0].as_string(), std::string_view{"a"});
        check_eq(strings->root()[1].as_string(), std::string_view{"bc"});
      }
    }};

// @test beve.options.duplicates
[[maybe_unused]] static const registrar test_beve_options_duplicates{
    "beve.options.duplicates", [] {
      // Object with members "a": 1, "a": 2, "b": true, "a": 3.
      std::string wire = bytes({0x03U, 0x10U});
      wire += bytes({0x04U, 'a'});  // key length 1
      wire += canonical_int(1);
      wire += bytes({0x04U, 'a'});
      wire += canonical_int(2);
      wire += bytes({0x04U, 'b'});
      wire += bytes({0x18U});
      wire += bytes({0x04U, 'a'});
      wire += canonical_int(3);

      result<document> last = parse_beve(wire);
      check(last.has_value(), "last_wins accepts duplicates");
      if (last) {
        check_eq(last->root().size(), std::size_t{2});
        check_eq(last->root().key_at(0), std::string_view{"a"});
        check_eq(last->root().key_at(1), std::string_view{"b"});
        check_eq(last->root()["a"].as_int64(), std::int64_t{3});
      }

      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      result<document> first = parse_beve(wire, first_options);
      check(first.has_value(), "first_wins accepts duplicates");
      if (first) {
        check_eq(first->root().size(), std::size_t{2});
        check_eq(first->root()["a"].as_int64(), std::int64_t{1});
      }

      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      result<document> rejected = parse_beve(wire, reject_options);
      check(!rejected.has_value(), "reject rejects duplicates");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::duplicate_key);
        check_eq(rejected.error().offset, std::size_t{13});
        check_eq(rejected.error().message, std::string{"duplicate object key"});
        check_eq(rejected.error().line, std::uint32_t{1});
        check_eq(rejected.error().column, std::uint32_t{14});
      }

      // Duplicate nested keys report the inner key offset.
      std::string nested = bytes({0x03U, 0x04U, 0x04U, 'o'});
      nested += bytes({0x03U, 0x08U, 0x04U, 'k', 0x08U, 0x04U, 'k', 0x18U});
      result<document> nested_reject = parse_beve(nested, reject_options);
      check(!nested_reject.has_value(), "nested duplicate rejected");
      if (!nested_reject) {
        check_eq(nested_reject.error().code, error_code::duplicate_key);
        check_eq(nested_reject.error().offset, std::size_t{9});
      }

      // Different value kinds still follow the duplicate policy.
      std::string mixed = bytes({0x03U, 0x08U, 0x04U, 'a'});
      mixed += bytes({0x02U, 0x04U, 'x'});
      mixed += bytes({0x04U, 'a'});
      mixed += bytes({0x18U});
      result<document> mixed_last = parse_beve(mixed);
      check(mixed_last.has_value(), "mixed duplicate parses");
      if (mixed_last) {
        check(mixed_last->root()["a"].is_bool(), "last type wins");
        check(mixed_last->root()["a"].as_bool(), "bool value true");
      }
      parse_options reject_mixed;
      reject_mixed.duplicates = duplicate_keys::reject;
      result<document> mixed_reject = parse_beve(mixed, reject_mixed);
      check(!mixed_reject.has_value(), "mixed duplicate rejected");
      if (mixed_reject) {
        check_eq(mixed_reject.error().code, error_code::duplicate_key);
      }
    }};

// @test beve.options.max_depth
[[maybe_unused]] static const registrar test_beve_options_max_depth{
    "beve.options.max_depth", [] {
      // Two nested arrays containing null.
      const std::string nested = bytes({0x05U, 0x04U, 0x05U, 0x04U, 0x00U});
      parse_options shallow;
      shallow.max_depth = 1;
      result<document> rejected = parse_beve(nested, shallow);
      check(!rejected.has_value(), "max_depth 1 rejects nested array");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::max_depth);
        check_eq(rejected.error().offset, std::size_t{2});
      }

      parse_options enough;
      enough.max_depth = 2;
      result<document> accepted = parse_beve(nested, enough);
      check(accepted.has_value(), "max_depth 2 accepts two levels");

      parse_options zero;
      zero.max_depth = 0;
      result<document> scalar_zero = parse_beve(bytes({0x00U}), zero);
      check(!scalar_zero.has_value(), "max_depth 0 rejects any document");
      if (!scalar_zero) {
        check_eq(scalar_zero.error().code, error_code::max_depth);
        check_eq(scalar_zero.error().offset, std::size_t{0});
      }

      parse_options scalar_depth;
      scalar_depth.max_depth = 1;
      result<document> scalar = parse_beve(bytes({0x18U}), scalar_depth);
      check(scalar.has_value(), "scalar root accepted at max_depth 1");

      std::string nested_1024;
      const std::string array_one = bytes({0x05U, 0x04U});
      for (int level = 0; level < 1024; ++level) {
        nested_1024 += array_one;
      }
      nested_1024 += bytes({0x00U});
      parse_options deep_options;
      deep_options.max_depth = 1024;
      result<document> deep_ok = parse_beve(nested_1024, deep_options);
      check(deep_ok.has_value(), "1024 nested arrays accepted at limit");
      parse_options one_short;
      one_short.max_depth = 1023;
      result<document> deep_rejected = parse_beve(nested_1024, one_short);
      check(!deep_rejected.has_value(), "1024 nested arrays exceed 1023");
      if (!deep_rejected) {
        check_eq(deep_rejected.error().code, error_code::max_depth);
        check_eq(deep_rejected.error().offset, std::size_t{1023U * 2U});
      }
    }};

// @test beve.options.validate_utf8
[[maybe_unused]] static const registrar test_beve_options_validate_utf8{
    "beve.options.validate_utf8", [] {
      const std::string valid = tagged_string("caf\xC3\xA9");
      result<document> accepted = parse_beve(valid);
      check(accepted.has_value(), "valid UTF-8 accepted");
      if (accepted) {
        check_eq(accepted->root().as_string(),
                 std::string_view{"caf\xC3\xA9"});
      }

      const std::string invalid = bytes({0x02U, 0x08U, 0x61U, 0xFFU});
      result<document> rejected = parse_beve(invalid);
      check(!rejected.has_value(), "invalid UTF-8 rejected by default");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::invalid_utf8);
        check_eq(rejected.error().offset, std::size_t{2});
        check_eq(rejected.error().line, std::uint32_t{1});
        check_eq(rejected.error().column, std::uint32_t{3});
      }

      parse_options relaxed;
      relaxed.validate_utf8 = false;
      result<document> raw = parse_beve(invalid, relaxed);
      check(raw.has_value(), "validate_utf8=false accepts raw bytes");
      if (raw) {
        check_eq(raw->root().as_string().size(), std::size_t{2});
      }

      const std::string overlong = bytes({0x02U, 0x08U, 0xC0U, 0xAFU});
      result<document> overlong_parse = parse_beve(overlong);
      check(!overlong_parse.has_value(), "overlong UTF-8 rejected");
      if (!overlong_parse) {
        check_eq(overlong_parse.error().code, error_code::invalid_utf8);
      }

      const std::string surrogate = bytes({0x02U, 0x0CU, 0xEDU, 0xA0U, 0x80U});
      check(!parse_beve(surrogate).has_value(), "surrogate rejected");

      const std::string bad_continuation =
          bytes({0x02U, 0x08U, 0xC3U, 0x28U});
      result<document> continuation = parse_beve(bad_continuation);
      check(!continuation.has_value(), "bad continuation byte rejected");
      if (!continuation) {
        check_eq(continuation.error().code, error_code::invalid_utf8);
      }

      const std::string truncated_utf8 = bytes({0x02U, 0x04U, 0xC3U});
      check(!parse_beve(truncated_utf8).has_value(), "truncated UTF-8 rejected");

      // Object keys follow the same validation policy.
      const std::string bad_key =
          bytes({0x03U, 0x04U, 0x04U, 0xFFU, 0x00U});
      result<document> key_rejected = parse_beve(bad_key);
      check(!key_rejected.has_value(), "invalid UTF-8 key rejected");
      if (!key_rejected) {
        check_eq(key_rejected.error().code, error_code::invalid_utf8);
        check_eq(key_rejected.error().offset, std::size_t{3});
      }
      result<document> key_raw = parse_beve(bad_key, relaxed);
      check(key_raw.has_value(), "raw key accepted with validate_utf8=false");

      const std::string bad_string_array =
          bytes({0x3CU, 0x04U, 0x04U, 0xFFU});
      result<document> array_rejected = parse_beve(bad_string_array);
      check(!array_rejected.has_value(),
            "invalid UTF-8 in string typed array rejected");
      if (!array_rejected) {
        check_eq(array_rejected.error().code, error_code::invalid_utf8);
      }
    }};

// @test beve.options.allow_trailing
[[maybe_unused]] static const registrar test_beve_options_allow_trailing{
    "beve.options.allow_trailing", [] {
      const std::string wire = bytes({0x18U, 0x00U, 0x69U});
      result<document> strict = parse_beve(wire);
      check(!strict.has_value(), "trailing bytes rejected by default");
      if (!strict) {
        check_eq(strict.error().code, error_code::trailing_data);
        check_eq(strict.error().offset, std::size_t{1});
        check_eq(strict.error().line, std::uint32_t{1});
        check_eq(strict.error().column, std::uint32_t{2});
      }

      parse_options trailing;
      trailing.allow_trailing = true;
      result<document> relaxed = parse_beve(wire, trailing);
      check(relaxed.has_value(), "allow_trailing accepts trailing bytes");
      if (relaxed) {
        check(relaxed->root().as_bool(), "root parses before trailing data");
      }

      result<document> empty_trailing = parse_beve(bytes({0x00U, 0x00U}));
      check(!empty_trailing.has_value(), "null followed by byte is trailing");
      if (!empty_trailing) {
        check_eq(empty_trailing.error().code, error_code::trailing_data);
        check_eq(empty_trailing.error().offset, std::size_t{1});
      }
    }};

// @test beve.errors.truncation
[[maybe_unused]] static const registrar test_beve_errors_truncation{
    "beve.errors.truncation", [] {
      struct case_entry {
        std::string input;
        error_code code;
        std::size_t offset;
      };
      const std::string number_truncated = bytes({0x69U, 0x01U, 0x02U});
      const std::string string_truncated = bytes({0x02U, 0x0CU, 'a'});
      const std::string compressed_truncated = bytes({0x02U, 0x05U});
      const std::string array_truncated = bytes({0x05U, 0x08U, 0x00U});
      const std::string object_truncated =
          bytes({0x03U, 0x08U, 0x04U, 'a'});
      const std::string typed_truncated =
          bytes({0x64U, 0x08U, 0x00U, 0x00U});
      const std::string bool_array_truncated = bytes({0x1CU, 0x14U});
      const std::string string_array_truncated =
          bytes({0x3CU, 0x08U, 0x04U});
      const case_entry cases[] = {
          {"", error_code::unexpected_eof, 0},
          {number_truncated, error_code::unexpected_eof,
           number_truncated.size()},
          {string_truncated, error_code::unexpected_eof,
           string_truncated.size()},
          {compressed_truncated, error_code::unexpected_eof,
           compressed_truncated.size()},
          {array_truncated, error_code::unexpected_eof,
           array_truncated.size()},
          {object_truncated, error_code::unexpected_eof,
           object_truncated.size()},
          {typed_truncated, error_code::unexpected_eof,
           typed_truncated.size()},
          {bool_array_truncated, error_code::unexpected_eof,
           bool_array_truncated.size()},
          {string_array_truncated, error_code::unexpected_eof,
           string_array_truncated.size()},
      };
      for (const case_entry& item : cases) {
        result<document> parsed = parse_beve(item.input);
        check(!parsed.has_value(), "truncated input rejected");
        if (!parsed) {
          check_eq(parsed.error().code, item.code);
          check_eq(parsed.error().offset, item.offset);
          check(!parsed.error().message.empty(), "error has message");
        }
      }

      // Truncation across every prefix of a valid document must fail cleanly.
      const std::string valid = bytes({0x03U, 0x08U, 0x04U, 'k', 0x05U,
                                       0x08U, 0x08U, 0x00U});
      for (std::size_t cut = 0; cut < valid.size(); ++cut) {
        result<document> parsed =
            parse_beve(std::string_view{valid}.substr(0, cut));
        check(!parsed.has_value(), "every proper prefix is truncated");
        if (!parsed) {
          check_eq(parsed.error().code, error_code::unexpected_eof);
        }
      }
    }};

// @test beve.errors.wire
[[maybe_unused]] static const registrar test_beve_errors_wire{
    "beve.errors.wire", [] {
      const std::string invalid_tags[] = {
          bytes({0x0BU}),           // numeric-keyed object (signed)
          bytes({0x13U}),           // numeric-keyed object (unsigned)
          bytes({0x06U}),           // extension delimiter
          bytes({0x0EU}),           // legacy extension tag
          bytes({0x5CU}),           // aligned typed array
          bytes({0x28U}),           // boolean with invalid high bit
          bytes({0x07U}),           // reserved tag
          bytes({0x02U, 0x00U, 0x01U}),  // valid string then trailing
      };
      for (std::size_t index = 0; index + 1 < std::size(invalid_tags); ++index) {
        result<document> parsed = parse_beve(invalid_tags[index]);
        check(!parsed.has_value(), "invalid wire tag rejected");
        if (!parsed) {
          check_eq(parsed.error().code, error_code::syntax);
          check_eq(parsed.error().offset, std::size_t{0});
        }
      }

      result<document> trailing =
          parse_beve(invalid_tags[std::size(invalid_tags) - 1]);
      check(!trailing.has_value(), "trailing byte after string rejected");
      if (!trailing) {
        check_eq(trailing.error().code, error_code::trailing_data);
      }

      // Unsupported number widths: half float, 128-bit integer.
      result<document> half = parse_beve(bytes({0x21U, 0x00U, 0x3CU}));
      check(!half.has_value(), "f16 rejected");
      if (!half) {
        check_eq(half.error().code, error_code::syntax);
      }
      result<document> i128 =
          parse_beve(bytes({0x89U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
                            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
                            0x00U, 0x00U, 0x00U, 0x00U}));
      check(!i128.has_value(), "i128 rejected");
      if (!i128) {
        check_eq(i128.error().code, error_code::syntax);
      }

      // Compressed integer above 2^48 is rejected as out_of_range.
      const std::string huge_length = bytes(
          {0x02U, 0x07U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x00U});
      result<document> huge = parse_beve(huge_length);
      check(!huge.has_value(), "compressed integer above 2^48 rejected");
      if (!huge) {
        check_eq(huge.error().code, error_code::out_of_range);
        check_eq(huge.error().offset, std::size_t{1});
      }

      // Boolean array padding bits must be zero.
      result<document> bad_padding =
          parse_beve(bytes({0x1CU, 0x0CU, 0xFEU}));
      check(!bad_padding.has_value(), "bool array padding rejected");
      if (!bad_padding) {
        check_eq(bad_padding.error().code, error_code::syntax);
      }

      // Huge counts with short payloads fail without iterating.
      const std::string huge_array = bytes({0x05U, 0xFFU, 0xFFU, 0xFFU, 0xFFU});
      result<document> array = parse_beve(huge_array);
      check(!array.has_value(), "impossible array count rejected");
      if (!array) {
        check_eq(array.error().code, error_code::unexpected_eof);
      }

      const std::string huge_object = bytes({0x03U, 0xFFU, 0xFFU, 0xFFU, 0xFFU});
      result<document> object = parse_beve(huge_object);
      check(!object.has_value(), "impossible object count rejected");
      if (!object) {
        check_eq(object.error().code, error_code::unexpected_eof);
      }
    }};

// @test beve.errors.diagnostics
[[maybe_unused]] static const registrar test_beve_errors_diagnostics{
    "beve.errors.diagnostics", [] {
      // Object with duplicate key after a value containing a newline.
      std::string wire = bytes({0x03U, 0x10U, 0x04U, 'a'});
      wire += bytes({0x02U, 0x08U, 'x', '\n'});
      wire += bytes({0x04U, 'a', 0x00U});
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      result<document> parsed = parse_beve(wire, reject);
      check(!parsed.has_value(), "duplicate rejected");
      if (!parsed) {
        check_eq(parsed.error().code, error_code::duplicate_key);
        check_eq(parsed.error().offset, std::size_t{8});
        check_eq(parsed.error().line, std::uint32_t{2});
        check_eq(parsed.error().column, std::uint32_t{1});
        check(parsed.error().has_location(), "location attached");
        check(parsed.error().path.empty(), "parse error has no path");
      }

      result<document> empty = parse_beve("");
      check(!empty.has_value(), "empty input fails");
      if (empty) {
        check_eq(empty.error().code, error_code::unexpected_eof);
        check_eq(empty.error().offset, std::size_t{0});
        check_eq(empty.error().line, std::uint32_t{1});
        check_eq(empty.error().column, std::uint32_t{1});
      }
    }};

// @test beve.options.forwarding
[[maybe_unused]] static const registrar test_beve_options_forwarding{
    "beve.options.forwarding", [] {
      std::string dup = bytes({0x03U, 0x08U, 0x04U, 'a', 0x00U, 0x04U, 'a',
                               0x18U});
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      result<document> via_format = format_parse_beve(dup, reject);
      check(!via_format.has_value(), "facade parse forwards duplicates");
      if (!via_format) {
        check_eq(via_format.error().code, error_code::duplicate_key);
      }
      result<document> via_engine =
          reflect::engine::format::parse<reflect::beve::tag>(dup, reject);
      check(!via_engine.has_value(), "engine parse forwards duplicates");
      if (!via_engine) {
        check_eq(via_engine.error().code, error_code::duplicate_key);
      }
      result<void> validation =
          reflect::format::validate<reflect::beve::tag>(dup, reject);
      check(!validation.has_value(), "validate forwards duplicates");
      if (!validation) {
        check_eq(validation.error().code, error_code::duplicate_key);
      }
      check(!reflect::format::is_valid<reflect::beve::tag>(dup, reject),
            "is_valid forwards duplicates");
      parse_options accept_duplicates;
      check(reflect::format::is_valid<reflect::beve::tag>(dup, accept_duplicates),
            "is_valid accepts default duplicate policy");

      parse_options trailing;
      trailing.allow_trailing = true;
      check(reflect::format::is_valid<reflect::beve::tag>(
                bytes({0x00U, 0x01U}), trailing),
            "validate forwards allow_trailing");

      parse_options depth;
      depth.max_depth = 1;
      result<document> nested = format_parse_beve(
          bytes({0x05U, 0x04U, 0x05U, 0x04U, 0x00U}), depth);
      check(!nested.has_value(), "facade parse forwards max_depth");
      if (!nested) {
        check_eq(nested.error().code, error_code::max_depth);
      }

      parse_options utf8_off;
      utf8_off.validate_utf8 = false;
      check(reflect::format::is_valid<reflect::beve::tag>(
                bytes({0x02U, 0x04U, 0xFFU}), utf8_off),
            "validate forwards validate_utf8");

      result<typed_record> typed = reflect::format::parse_typed<
          typed_record, reflect::beve::tag>(
          reflect::format::stringify_typed<typed_record, reflect::beve::tag>(
              typed_record{"A", 1, false, 0.5}),
          reject);
      check(typed.has_value(), "typed parse forwards options");
      if (typed) {
        check_eq(typed->name, std::string{"A"});
        check_eq(typed->count, 1);
        check_eq(typed->active, false);
        check_eq(typed->score, 0.5);
      }
    }};

// @test beve.stringify.edge
[[maybe_unused]] static const registrar test_beve_stringify_edge{
    "beve.stringify.edge", [] {
      const document default_doc;
      check_eq(canonical_bytes(default_doc), bytes({0x00U}));

      const std::string long_string(64, 'a');
      const document long_doc =
          reflect::engine::to_document(long_string);
      const std::string long_bytes = canonical_bytes(long_doc);
      check_eq(long_bytes.size(), std::size_t{1 + 2 + 64});
      check_eq(long_bytes.substr(0, 4), bytes({0x02U, 0x01U, 0x01U, 'a'}));
      result<document> long_round = parse_beve(long_bytes);
      check(long_round.has_value(), "64-byte string roundtrip parses");
      if (long_round) {
        check_eq(long_round->root().as_string(), std::string_view{long_string});
      }

      const std::string bigger_string(16384, 'b');
      const document bigger_doc =
          reflect::engine::to_document(bigger_string);
      const std::string bigger_bytes = canonical_bytes(bigger_doc);
      check_eq(bigger_bytes.size(), std::size_t{1 + 4 + 16384});
      check_eq(bigger_bytes.substr(0, 6),
               bytes({0x02U, 0x02U, 0x00U, 0x01U, 0x00U, 'b'}));
      result<document> bigger_round = parse_beve(bigger_bytes);
      check(bigger_round.has_value(), "large string roundtrip parses");

      const std::string with_nul{"a\0b", 3};
      const std::string nul_bytes = tagged_string(with_nul);
      result<document> nul_parse = parse_beve(nul_bytes);
      check(nul_parse.has_value(), "NUL byte in string parses");
      if (nul_parse) {
        check_eq(nul_parse->root().as_string(),
                 std::string_view{"a\0b", 3});
        check_eq(canonical_bytes(*nul_parse), nul_bytes);
      }

      const document negative_zero = reflect::engine::to_document(-0.0);
      const std::string nz = canonical_bytes(negative_zero);
      result<document> nz_parse = parse_beve(nz);
      check(nz_parse.has_value(), "negative zero parses");
      if (nz_parse) {
        check(std::signbit(nz_parse->root().as_double()),
              "negative zero sign preserved");
        check_eq(canonical_bytes(*nz_parse), nz);
      }

      const document string_array =
          reflect::engine::to_document(std::vector<std::string>{"a", "bc"});
      const std::string array_bytes = canonical_bytes(string_array);
      result<document> array_parse = parse_beve(array_bytes);
      check(array_parse.has_value(), "canonical string array parses");
      if (array_parse) {
        check_eq(array_parse->root()[1].as_string(), std::string_view{"bc"});
        check_eq(canonical_bytes(*array_parse), array_bytes);
      }

      reflect::engine::builder ordered_builder;
      const std::uint32_t z_value =
          ordered_builder.make_int64(std::int64_t{1});
      const std::uint32_t a_value =
          ordered_builder.make_int64(std::int64_t{2});
      std::vector<reflect::engine::builder::object_entry> ordered_entries{
          {"z", z_value}, {"a", a_value}};
      const std::uint32_t ordered_node =
          ordered_builder.make_object(std::move(ordered_entries));
      const document object_doc = ordered_builder.finish(ordered_node);
      const std::string object_bytes = canonical_bytes(object_doc);
      result<document> object_parse = parse_beve(object_bytes);
      check(object_parse.has_value(), "canonical object parses");
      if (object_parse) {
        check_eq(object_parse->root().size(), std::size_t{2});
        check_eq(object_parse->root().key_at(0), std::string_view{"z"});
        check_eq(object_parse->root().key_at(1), std::string_view{"a"});
        check_eq(canonical_bytes(*object_parse), object_bytes);
      }
    }};

// @test beve.roundtrip.json_parity
[[maybe_unused]] static const registrar test_beve_roundtrip_json_parity{
    "beve.roundtrip.json_parity", [] {
      const std::string_view json_text =
          R"({"name":"Ada","age":37,"active":true,"score":-12.5,"tags":["a","b"],"none":null})";
      result<document> json_doc = reflect::json::parse(json_text);
      check(json_doc.has_value(), "JSON fixture parses");
      if (json_doc) {
        const std::string beve_bytes = canonical_bytes(*json_doc);
        result<document> beve_doc = parse_beve(beve_bytes);
        check(beve_doc.has_value(), "BEVE translation parses");
        if (beve_doc) {
          check_eq(reflect::json::stringify(*beve_doc),
                   reflect::json::stringify(*json_doc));
          check_eq(canonical_bytes(*beve_doc), beve_bytes);
        }
      }

      const std::string unicode_json = R"({"ключ":"значение"})";
      result<document> unicode_doc = reflect::json::parse(unicode_json);
      check(unicode_doc.has_value(), "unicode JSON parses");
      if (unicode_doc) {
        const std::string bytes_out = canonical_bytes(*unicode_doc);
        result<document> round = parse_beve(bytes_out);
        check(round.has_value(), "unicode BEVE roundtrip parses");
        if (round) {
          check_eq(reflect::json::stringify(*round), unicode_json);
        }
      }

      const std::string exponent_json = "1e2";
      result<document> exponent = reflect::json::parse(exponent_json);
      check(exponent.has_value(), "JSON exponent parses");
      if (exponent) {
        const std::string bytes_out = canonical_bytes(*exponent);
        result<document> round = parse_beve(bytes_out);
        check(round.has_value(), "double BEVE roundtrip parses");
        if (round) {
          check_eq(round->root().as_double(), 100.0);
        }
      }
    }};

// @test beve.compat.glaze_vector
[[maybe_unused]] static const registrar test_beve_compat_glaze_vector{
    "beve.compat.glaze_vector", [] {
      // BEVE bytes produced by Glaze v9.1.0 write_beve on the JSON fixture
      // {"id":12345,"name":"Ada","active":true,"score":-12.5,
      //  "tags":["x","y"],"none":null}.
      const std::string wire = bytes({
          0x03U, 0x18U, 0x08U, 0x69U, 0x64U, 0x61U, 0x00U, 0x00U, 0x00U,
          0x00U, 0x80U, 0x1CU, 0xC8U, 0x40U, 0x10U, 0x6EU, 0x61U, 0x6DU,
          0x65U, 0x02U, 0x0CU, 0x41U, 0x64U, 0x61U, 0x18U, 0x61U, 0x63U,
          0x74U, 0x69U, 0x76U, 0x65U, 0x18U, 0x14U, 0x73U, 0x63U, 0x6FU,
          0x72U, 0x65U, 0x61U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
          0x29U, 0xC0U, 0x10U, 0x74U, 0x61U, 0x67U, 0x73U, 0x05U, 0x08U,
          0x02U, 0x04U, 0x78U, 0x02U, 0x04U, 0x79U, 0x10U, 0x6EU, 0x6FU,
          0x6EU, 0x65U, 0x00U});
      result<document> parsed = parse_beve(wire);
      check(parsed.has_value(), "Glaze-produced BEVE vector parses");
      if (parsed) {
        const auto root = parsed->root();
        check(root.is_object(), "Glaze vector root is object");
        check_eq(root.size(), std::size_t{6});
        check_eq(root.key_at(0), std::string_view{"id"});
        check_eq(root.key_at(1), std::string_view{"name"});
        check_eq(root.key_at(2), std::string_view{"active"});
        check_eq(root.key_at(3), std::string_view{"score"});
        check_eq(root.key_at(4), std::string_view{"tags"});
        check_eq(root.key_at(5), std::string_view{"none"});
        check(root["id"].is_double(), "Glaze generic number is f64");
        check_eq(root["id"].as_double(), 12345.0);
        check_eq(root["name"].as_string(), std::string_view{"Ada"});
        check(root["active"].as_bool(), "active true");
        check_eq(root["score"].as_double(), -12.5);
        check_eq(root["tags"].size(), std::size_t{2});
        check_eq(root["tags"][0].as_string(), std::string_view{"x"});
        check_eq(root["tags"][1].as_string(), std::string_view{"y"});
        check(root["none"].is_null(), "none null");
        check_eq(canonical_bytes(*parsed), wire);
      }
    }};

// @test beve.determinism.canonical_fixed_point
[[maybe_unused]] static const registrar test_beve_determinism_canonical_fixed_point{
    "beve.determinism.canonical_fixed_point", [] {
      const document input = reflect::engine::to_document(typed_record{
          "Ada", 37, true, -12.5});
      const std::string first = canonical_bytes(input);
      const std::string second = canonical_bytes(input);
      check_eq(first, second);

      result<document> parsed = parse_beve(first);
      check(parsed.has_value(), "canonical bytes parse");
      if (parsed) {
        const std::string third = canonical_bytes(*parsed);
        check_eq(third, first);
        result<document> again = parse_beve(third);
        check(again.has_value(), "fixed point reparses");
        if (again) {
          check_eq(canonical_bytes(*again), first);
        }
      }

      // Every non-minimal numeric width parses to the same canonical value.
      result<document> i8 = parse_beve(bytes({0x09U, 0x07U}));
      result<document> i16 = parse_beve(bytes({0x29U, 0x07U, 0x00U}));
      result<document> i32 =
          parse_beve(bytes({0x49U, 0x07U, 0x00U, 0x00U, 0x00U}));
      result<document> i64 = parse_beve(canonical_int(7));
      check(i8.has_value() && i16.has_value() && i32.has_value() &&
                i64.has_value(),
            "all integer widths parse");
      if (i8 && i16 && i32 && i64) {
        check_eq(canonical_bytes(*i8), canonical_bytes(*i64));
        check_eq(canonical_bytes(*i16), canonical_bytes(*i64));
        check_eq(canonical_bytes(*i32), canonical_bytes(*i64));
      }
    }};

}  // namespace
