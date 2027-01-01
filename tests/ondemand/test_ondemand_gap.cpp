#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.ondemand;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::ondemand::document;
using reflect::json::ondemand::object_lookup;
using reflect::json::ondemand::owning_document;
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

void append_member(std::string& out, std::string_view raw_key,
                   std::string_view raw_value) {
  if (out.size() > 1U) {
    out.push_back(',');
  }
  out.push_back('"');
  out.append(raw_key);
  out += "\":";
  out.append(raw_value);
}

document parse_doc(std::string_view input,
                   const parse_options& options = {},
                   std::source_location location =
                       std::source_location::current()) {
  auto parsed = reflect::json::ondemand::parse(input, options);
  if (!parsed) {
    fail("expected ondemand parse success for " + quote(input) + " but got " +
             reflect::test::describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

template <class T>
T parse_typed(std::string_view input, const parse_options& options = {}) {
  auto parsed = reflect::json::ondemand::parse<T>(input, options);
  if (!parsed) {
    fail("expected typed ondemand parse success for " + quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_parse_error(std::string_view input, error_code code,
                        std::size_t offset, std::string_view message,
                        const parse_options& options = {}) {
  auto parsed = reflect::json::ondemand::parse(input, options);
  if (parsed) {
    fail("expected parse failure for " + quote(input));
  }
  const error got = parsed.error();
  if (got.code != code || got.offset != offset || got.message != message) {
    fail("for " + quote(input) + " expected error{code=" +
             std::string{reflect::engine::error_code_name(code)} +
             ", offset=" + std::to_string(offset) + ", message=" +
             quote(message) + "} but got " + reflect::test::describe(got));
  }
}

template <class T>
void expect_typed_error(std::string_view input, error_code code,
                        std::size_t offset, std::string_view message,
                        const parse_options& options = {}) {
  auto parsed = reflect::json::ondemand::parse<T>(input, options);
  if (parsed) {
    fail("expected typed parse failure for " + quote(input));
  }
  const error got = parsed.error();
  if (got.code != code || got.offset != offset || got.message != message) {
    fail("for " + quote(input) + " as typed value expected error{code=" +
             std::string{reflect::engine::error_code_name(code)} +
             ", offset=" + std::to_string(offset) + ", message=" +
             quote(message) + "} but got " + reflect::test::describe(got));
  }
}

constexpr char gap_k17_literal[] = "seventeen_len_017";
constexpr char gap_k65_literal[] =
    "key65_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
constexpr char gap_utf8_key_text[] = "caf\xC3\xA9";

struct gap_inner_t {
  int value = 0;
  std::string label;
};

auto reflect_fields(const gap_inner_t&) {
  return std::tuple{
      reflect::engine::field{"value", &gap_inner_t::value},
      reflect::engine::field{"label", &gap_inner_t::label},
  };
}

struct gap_typed_t {
  std::int64_t id = 0;
  std::string name;
  std::vector<int> nums;
  std::map<std::string, int> attributes;
  gap_inner_t inner;
  std::optional<std::string> note;
  int long_value = 0;
  int mid_value = 0;
};

auto reflect_fields(const gap_typed_t&) {
  return std::tuple{
      reflect::engine::field{"id", &gap_typed_t::id},
      reflect::engine::field{"name", &gap_typed_t::name},
      reflect::engine::field{"nums", &gap_typed_t::nums},
      reflect::engine::field{"attributes", &gap_typed_t::attributes},
      reflect::engine::field{"inner", &gap_typed_t::inner},
      reflect::engine::field{"note", &gap_typed_t::note},
      reflect::engine::field{gap_k65_literal, &gap_typed_t::long_value},
      reflect::engine::field{gap_k17_literal, &gap_typed_t::mid_value},
  };
}

// @test ondemand.gap.small_field_access_matrix
[[maybe_unused]] static const registrar
    test_ondemand_gap_small_field_access{
        "ondemand.gap.small_field_access_matrix", [] {
          const std::string utf8_key = gap_utf8_key_text;
          const std::string k17 = gap_k17_literal;
          const std::string k33 = "thirty_three_bytes_long_key_00033";
          const std::string k65 = gap_k65_literal;
          check_eq(k17.size(), std::size_t{17});
          check_eq(k33.size(), std::size_t{33});
          check_eq(k65.size(), std::size_t{65});

          struct member {
            std::string decoded_key;
            std::size_t value_offset = 0;
            std::int64_t number = 0;
            bool is_container = false;
          };
          std::string input = "{";
          std::vector<member> members;
          const auto add = [&](std::string_view raw_key,
                               std::string decoded_key,
                               std::string_view raw_value,
                               std::int64_t number,
                               bool is_container = false) {
            append_member(input, raw_key, raw_value);
            members.push_back(member{
                std::move(decoded_key), input.size() - raw_value.size(),
                number, is_container});
          };
          add("id", "id", "41", 41);
          add("", "", "7", 7);
          add("esc\\u0061ped", "escaped", "8", 8);
          add(utf8_key, utf8_key, "9", 9);
          add(k17, k17, "17", 17);
          add(k33, k33, "33", 33);
          add("nested", "nested",
              "{\"inner\":[1,{\"leaf\":true}],\"flag\":false}", 0, true);
          input.push_back('}');
          check_eq(members.size(), std::size_t{7});

          const document doc = parse_doc(input);
          value root = doc.root();
          check(root.is_object(), "small root object");
          check_eq(root.size(), std::size_t{7});
          check_eq(root.count_elements(), std::size_t{7});
          check(!root.empty(), "small object non-empty");
          for (std::size_t index = 0; index < members.size(); ++index) {
            check_eq(root.key_at(index),
                     std::string_view{members[index].decoded_key});
          }
          check_eq(root.key_at(7), std::string_view{});

          std::size_t iterated = 0;
          std::int64_t sum = 0;
          for (const auto& item : root.members()) {
            check(iterated < members.size(), "member count bounded");
            if (iterated >= members.size()) {
              break;
            }
            check_eq(item.key, std::string_view{members[iterated].decoded_key});
            check_eq(item.value.offset(), members[iterated].value_offset);
            if (members[iterated].is_container) {
              check(item.value.is_object(), "nested member object");
              check_eq(item.value.size(), std::size_t{2});
              check_eq(item.value["inner"][0].as_int64(), std::int64_t{1});
              check_eq(item.value["inner"][1]["leaf"].get_bool().value_or(false),
                       true);
              check_eq(item.value["flag"].get_bool().value_or(true), false);
            } else {
              check_eq(item.value.as_int64(), members[iterated].number);
              sum += item.value.as_int64();
            }
            ++iterated;
          }
          check_eq(iterated, std::size_t{7});
          check_eq(sum, std::int64_t{115});

          // Compile-time literals of every fixed_key_words size class.
          check_eq(*root["id"].get_int64(), std::int64_t{41});
          check_eq(*root[""].get_int64(), std::int64_t{7});
          check_eq(*root["escaped"].get_int64(), std::int64_t{8});
          check_eq(*root[gap_utf8_key_text].get_int64(), std::int64_t{9});
          check_eq(*root[gap_k17_literal].get_int64(), std::int64_t{17});
          check_eq(*root[std::string_view{k33}].get_int64(), std::int64_t{33});
          check(!root[gap_k65_literal].valid(),
                "small 65-byte literal miss");
          check_eq(*root["nested"]["inner"][1]["leaf"].get_bool(),
                   true);
          for (std::size_t index = 0; index < members.size(); ++index) {
            const std::string_view key{members[index].decoded_key};
            const value subscripted = root[key];
            const auto found = root.find_field(key);
            const auto unordered = root.find_field_unordered(key);
            check(subscripted.valid(), "small subscript hit");
            check(found.has_value(), "small find_field hit");
            check(unordered.has_value(), "small find_field_unordered hit");
            check_eq(subscripted.offset(), members[index].value_offset);
            if (found) {
              check_eq(found->offset(), members[index].value_offset);
            }
            if (unordered) {
              check_eq(unordered->offset(), members[index].value_offset);
            }
            check(root.contains(key), "small contains hit");
          }
          check(!root["absent"].valid(), "small literal miss");
          check(!root["caf\xC3\xA8"].valid(), "small utf8 miss");
          check(!root.find_field("absent").has_value(),
                "small find_field miss");
          check(!root.find_field_unordered("absent").has_value(),
                "small unordered miss");
          check(!root.contains("absent"), "small contains miss");
          check_eq(*doc.get<std::int64_t>("id"), std::int64_t{41});
          check_eq(doc["nested"]["inner"][0].as_int64(), std::int64_t{1});
          check_eq(doc.find_field("escaped")->offset(),
                   members[2].value_offset);
          for (int round = 0; round < 3; ++round) {
            root.reset();
            doc.rewind();
            for (std::size_t index = 0; index < members.size(); ++index) {
              if (members[index].is_container) {
                continue;
              }
              const std::string_view key{members[index].decoded_key};
              check_eq(*root[key].get_int64(), members[index].number);
              check_eq(root[key].offset(), members[index].value_offset);
            }
          }

          object_lookup lookup = root.lookup();
          check(lookup.valid(), "small lookup valid");
          check(lookup.is_object(), "small lookup is_object");
          check_eq(lookup.size(), std::size_t{7});
          check_eq(lookup.count_elements(), std::size_t{7});
          check(!lookup.empty(), "small lookup non-empty");
          check_eq(lookup.position(), std::size_t{0});
          check(!lookup.at_end(), "small lookup starts before end");
          for (std::size_t index = 0; index < members.size(); ++index) {
            const auto found =
                lookup.find_field(std::string_view{members[index].decoded_key});
            check(found.has_value(), "small ordered lookup hit");
            if (!found) {
              break;
            }
            check_eq(lookup.position(), index + 1);
            check_eq(found->offset(), members[index].value_offset);
            if (!members[index].is_container) {
              check_eq(found->as_int64(), members[index].number);
            } else {
              check(found->is_object(), "small ordered nested object");
            }
          }
          check_eq(lookup.position(), std::size_t{7});
          check(lookup.at_end(), "small ordered lookup at end");
          const auto consumed = lookup.find_field("id");
          check(!consumed.has_value(), "small ordered consumed miss");
          if (!consumed) {
            check_eq(consumed.error().code, error_code::missing_key);
            check_eq(consumed.error().message, std::string{"missing key 'id'"});
            check_eq(consumed.error().offset, std::size_t{0});
            check_eq(consumed.error().line, std::uint32_t{1});
            check_eq(consumed.error().column, std::uint32_t{1});
            check(consumed.error().path.empty(), "lookup error has no path");
          }
          lookup.rewind();
          check_eq(lookup.position(), std::size_t{0});
          check(!lookup.at_end(), "rewind restores small cursor");
          for (std::size_t step = 0; step < members.size(); ++step) {
            const std::size_t index = members.size() - 1U - step;
            const auto found =
                lookup.find_field_unordered(
                    std::string_view{members[index].decoded_key});
            check(found.has_value(), "small reverse unordered hit");
            if (!found) {
              break;
            }
            check_eq(found->offset(), members[index].value_offset);
            check_eq(lookup.position(), index + 1);
          }
          lookup.reset();
          check_eq(lookup.position(), std::size_t{0});
          const auto after_reset = lookup.find_field("id");
          check(after_reset.has_value(), "reset restores ordered lookup");
          check_eq(lookup.position(), std::size_t{1});

          object_lookup first = root.lookup();
          object_lookup second = first;
          const auto first_id = first.find_field("id");
          check(first_id.has_value(), "copy lookup first hit");
          check_eq(first.position(), std::size_t{1});
          check_eq(second.position(), std::size_t{0});
          const auto second_nested = second.find_field("nested");
          check(second_nested.has_value(), "copy lookup nested hit");
          check_eq(second.position(), std::size_t{7});
          check_eq(first.position(), std::size_t{1});

          object_lookup outer = root.lookup();
          const auto nested_value = outer.find_field("nested");
          check(nested_value.has_value(), "nested lookup outer hit");
          if (nested_value) {
            object_lookup inner = nested_value->lookup();
            check(inner.valid(), "nested lookup valid");
            check_eq(inner.size(), std::size_t{2});
            check_eq(*inner.find_field("flag")->get_bool(), false);
            check_eq(inner.position(), std::size_t{2});
            const auto passed_inner = inner.find_field("inner");
            check(!passed_inner.has_value(), "nested ordered passed miss");
            if (!passed_inner) {
              check_eq(passed_inner.error().code, error_code::missing_key);
              check_eq(passed_inner.error().message,
                       std::string{"missing key 'inner'"});
              check_eq(passed_inner.error().offset,
                       members[6].value_offset);
            }
            inner.rewind();
            const auto inner_array = inner.find_field("inner");
            check(inner_array.has_value(), "nested rewind inner hit");
            if (inner_array) {
              check_eq(inner_array->size(), std::size_t{2});
            }
            check_eq(inner.position(), std::size_t{1});
          }
        }};

// @test ondemand.gap.wide_object_iteration_and_lookup
[[maybe_unused]] static const registrar test_ondemand_gap_wide_object{
    "ondemand.gap.wide_object_iteration_and_lookup", [] {
      const std::string utf8_key = gap_utf8_key_text;
      const std::string k17 = gap_k17_literal;
      const std::string k33 = "thirty_three_bytes_long_key_00033";
      const std::string k65 = gap_k65_literal;
      constexpr std::size_t field_count = 128;
      const auto expected_number = [](std::size_t index) -> std::int64_t {
        switch (index) {
          case 0:
            return 7;
          case 2:
            return 21;
          case 3:
            return 22;
          case 4:
            return 23;
          case 5:
            return 24;
          case 6:
            return 25;
          case 10:
            return 110;
          case 11:
            return 111;
          case 12:
            return 112;
          case 13:
            return 113;
          case 14:
            return 114;
          case 15:
            return 115;
          case 16:
            return 116;
          case 17:
            return 117;
          case 18:
            return 118;
          case 19:
            return 119;
          default:
            return static_cast<std::int64_t>(index * 3U + 1U);
        }
      };
      std::string input = "{";
      std::vector<std::string> decoded_keys(field_count);
      std::vector<std::size_t> value_offsets(field_count);
      for (std::size_t index = 0; index < field_count; ++index) {
        std::string raw_key;
        std::string decoded;
        std::string raw_value;
        if (index == 0U) {
          raw_key = "id";
          decoded = raw_key;
          raw_value = "7";
        } else if (index == 1U) {
          raw_key = "name";
          decoded = raw_key;
          raw_value = "\"wide\"";
        } else if (index == 2U) {
          raw_key = "esc\\u0061ped";
          decoded = "escaped";
          raw_value = "21";
        } else if (index == 3U) {
          raw_key = utf8_key;
          decoded = raw_key;
          raw_value = "22";
        } else if (index == 4U) {
          raw_key = k17;
          decoded = raw_key;
          raw_value = "23";
        } else if (index == 5U) {
          raw_key = k33;
          decoded = raw_key;
          raw_value = "24";
        } else if (index == 6U) {
          raw_key = k65;
          decoded = raw_key;
          raw_value = "25";
        } else if (index == 7U) {
          raw_key = "flag";
          decoded = raw_key;
          raw_value = "true";
        } else if (index == 8U) {
          raw_key = "payload";
          decoded = raw_key;
          raw_value = "{\"inner\":[10,{\"deep\":11}],\"label\":\"p\"}";
        } else if (index == 9U) {
          raw_key = "arr";
          decoded = raw_key;
          raw_value = "[1,2,3,4,5]";
        } else if (index >= 10U && index <= 19U) {
          static constexpr std::string_view collision_keys[10] = {
              "afmt", "caoz", "hmtn", "isny", "fxfx",
              "jrst", "hlin", "klvp", "imcp", "mrff"};
          raw_key = collision_keys[index - 10U];
          decoded = raw_key;
          raw_value = std::to_string(expected_number(index));
        } else if (index == 20U) {
          raw_key = "empty_obj";
          decoded = raw_key;
          raw_value = "{}";
        } else if (index == 21U) {
          raw_key = "empty_arr";
          decoded = raw_key;
          raw_value = "[]";
        } else {
          raw_key = "attr_" + std::to_string(index);
          decoded = raw_key;
          raw_value = std::to_string(expected_number(index));
        }
        append_member(input, raw_key, raw_value);
        decoded_keys[index] = std::move(decoded);
        value_offsets[index] = input.size() - raw_value.size();
      }
      input.push_back('}');

      const auto check_wide_value = [&](std::size_t index,
                                        const value& item) {
        check(item.valid(), "wide member valid");
        if (!item.valid()) {
          return;
        }
        if (index == 0U) {
          check_eq(*item.get_int64(), std::int64_t{7});
        } else if (index == 1U) {
          check_eq(*item.get_string(), std::string_view{"wide"});
        } else if (index == 7U) {
          check_eq(*item.get_bool(), true);
        } else if (index == 8U) {
          check(item.is_object(), "wide payload object");
          check_eq(item.size(), std::size_t{2});
          check_eq(*item["inner"][0].get_int64(), std::int64_t{10});
          check_eq(*item["inner"][1]["deep"].get_int64(),
                   std::int64_t{11});
          check_eq(*item["label"].get_string(), std::string_view{"p"});
        } else if (index == 9U) {
          check(item.is_array(), "wide arr array");
          check_eq(item.size(), std::size_t{5});
          std::int64_t sum = 0;
          for (const value element : item.elements()) {
            sum += element.as_int64();
          }
          check_eq(sum, std::int64_t{15});
        } else if (index == 20U) {
          check(item.is_object(), "wide empty object");
          check(item.empty(), "wide empty object arity");
        } else if (index == 21U) {
          check(item.is_array(), "wide empty array");
          check(item.empty(), "wide empty array arity");
        } else {
          check_eq(*item.get_int64(), expected_number(index));
        }
      };

      const document doc = parse_doc(input);
      const value root = doc.root();
      check(root.is_object(), "wide root object");
      check_eq(root.size(), field_count);
      check_eq(root.count_elements(), field_count);
      for (std::size_t index = 0; index < field_count; ++index) {
        check_eq(root.key_at(index), std::string_view{decoded_keys[index]});
      }
      check_eq(root.key_at(field_count), std::string_view{});
      check_eq(root.key_at(field_count + 7U), std::string_view{});

      std::size_t iterated = 0;
      std::int64_t numeric_sum = 0;
      for (const auto& item : root.members()) {
        check(iterated < field_count, "wide iteration bounded");
        if (iterated >= field_count) {
          break;
        }
        check_eq(item.key, std::string_view{decoded_keys[iterated]});
        check_eq(item.value.offset(), value_offsets[iterated]);
        check_wide_value(iterated, item.value);
        if (iterated != 1U && iterated != 7U && iterated != 8U &&
            iterated != 9U && iterated != 20U && iterated != 21U) {
          numeric_sum += expected_number(iterated);
        }
        ++iterated;
      }
      check_eq(iterated, field_count);
      std::int64_t expected_sum = 0;
      for (std::size_t index = 0; index < field_count; ++index) {
        if (index != 1U && index != 7U && index != 8U && index != 9U &&
            index != 20U && index != 21U) {
          expected_sum += expected_number(index);
        }
      }
      check_eq(numeric_sum, expected_sum);

      // Literal overloads covering 17-byte and 65-byte compile-time keys.
      check_eq(*root["id"].get_int64(), std::int64_t{7});
      check_eq(*root["name"].get_string(), std::string_view{"wide"});
      check_eq(*root["escaped"].get_int64(), std::int64_t{21});
      check_eq(*root[gap_utf8_key_text].get_int64(), std::int64_t{22});
      check_eq(*root[gap_k17_literal].get_int64(), std::int64_t{23});
      check_eq(*root[gap_k65_literal].get_int64(), std::int64_t{25});
      check_eq(*root["afmt"].get_int64(), std::int64_t{110});
      check_eq(*root["mrff"].get_int64(), std::int64_t{119});
      check_eq(*root["attr_64"].get_int64(), std::int64_t{193});
      check_eq(*root["attr_127"].get_int64(), std::int64_t{382});
      check(!root["attr_128"].valid(), "wide literal absent key");
      check(!root["absent"].valid(), "wide literal miss");
      check_eq(*doc.get<std::int64_t>("id"), std::int64_t{7});
      check_eq(*root.at("/payload/inner/1/deep").get_int64(),
               std::int64_t{11});
      check_eq(*root.at("/arr/4").get_int64(), std::int64_t{5});

      for (int round = 0; round < 3; ++round) {
        for (std::size_t index = 0; index < field_count; ++index) {
          const std::string_view key{decoded_keys[index]};
          const value subscripted = root[key];
          check_eq(subscripted.offset(), value_offsets[index]);
          check_wide_value(index, subscripted);
          const auto found = root.find_field(key);
          check(found.has_value(), "wide find_field hit");
          if (found) {
            check_eq(found->offset(), value_offsets[index]);
            check_wide_value(index, *found);
          }
          const auto unordered = root.find_field_unordered(key);
          check(unordered.has_value(), "wide find_field_unordered hit");
          if (unordered) {
            check_eq(unordered->offset(), value_offsets[index]);
          }
          check(root.contains(key), "wide contains hit");
        }
        check(!root.find_field("missing").has_value(),
              "wide find_field miss");
        check(!root.find_field_unordered("missing").has_value(),
              "wide unordered miss");
        check(!root.contains("missing"), "wide contains miss");
      }

      object_lookup lookup = root.lookup();
      check_eq(lookup.size(), field_count);
      for (std::size_t index = 0; index < field_count; ++index) {
        const auto found =
            lookup.find_field(std::string_view{decoded_keys[index]});
        check(found.has_value(), "wide ordered cursor hit");
        if (!found) {
          break;
        }
        check_eq(lookup.position(), index + 1U);
        check_eq(found->offset(), value_offsets[index]);
        check_wide_value(index, *found);
      }
      check_eq(lookup.position(), field_count);
      check(lookup.at_end(), "wide cursor at end");
      const auto exhausted = lookup.find_field("id");
      check(!exhausted.has_value(), "wide cursor exhausted miss");
      if (!exhausted) {
        check_eq(exhausted.error().code, error_code::missing_key);
        check_eq(exhausted.error().message, std::string{"missing key 'id'"});
        check_eq(exhausted.error().offset, std::size_t{0});
        check_eq(exhausted.error().line, std::uint32_t{1});
        check_eq(exhausted.error().column, std::uint32_t{1});
      }
      lookup.rewind();
      for (std::size_t step = 0; step < field_count; ++step) {
        const std::size_t index = field_count - 1U - step;
        const auto found =
            lookup.find_field_unordered(std::string_view{decoded_keys[index]});
        check(found.has_value(), "wide unordered cursor hit");
        if (!found) {
          break;
        }
        check_eq(lookup.position(), index + 1U);
        check_eq(found->offset(), value_offsets[index]);
        check_wide_value(index, *found);
      }
      check_eq(lookup.position(), std::size_t{1});
      const auto next = lookup.find_field("name");
      check(next.has_value(), "wide ordered continuation after unordered");
      check_eq(lookup.position(), std::size_t{2});
      lookup.reset();

      object_lookup copy_source = root.lookup();
      const auto mid = copy_source.find_field("payload");
      check(mid.has_value(), "wide mid lookup hit");
      check_eq(copy_source.position(), std::size_t{9});
      object_lookup copy = copy_source;
      const auto copy_label = copy.find_field("name");
      check(!copy_label.has_value(), "copy ordered passed miss");
      if (!copy_label) {
        check_eq(copy_label.error().code, error_code::missing_key);
        check_eq(copy.position(), field_count);
      }
      check_eq(copy_source.position(), std::size_t{9});
      const auto source_next = copy_source.find_field("arr");
      check(source_next.has_value(), "copy source independent progression");
      check_eq(copy_source.position(), std::size_t{10});

      const auto payload = root.find_field("payload");
      check(payload.has_value(), "wide payload find");
      if (payload) {
        object_lookup inner = payload->lookup();
        check_eq(inner.size(), std::size_t{2});
        const auto inner_array = inner.find_field("inner");
        check(inner_array.has_value(), "wide payload inner hit");
        if (inner_array) {
          check(inner_array->is_array(), "wide payload inner array");
          check_eq(inner_array->size(), std::size_t{2});
          check_eq(*inner_array->at(1)["deep"].get_int64(),
                   std::int64_t{11});
        }
        check_eq(*inner.find_field("label")->get_string(),
                 std::string_view{"p"});
        check_eq(inner.position(), std::size_t{2});
      }
    }};

// @test ondemand.gap.wide_lookup_cache_eviction
[[maybe_unused]] static const registrar test_ondemand_gap_cache_eviction{
    "ondemand.gap.wide_lookup_cache_eviction", [] {
      const std::string utf8_key = gap_utf8_key_text;
      const std::string k65 = gap_k65_literal;
      constexpr std::size_t object_count = 6;
      std::vector<std::string> objects;
      objects.reserve(object_count);
      for (std::size_t index = 0; index < object_count; ++index) {
        const std::int64_t base = static_cast<std::int64_t>(index * 100U);
        std::string object = "{";
        append_member(object, "id", std::to_string(base + 1));
        append_member(object, "esc\\u0061ped", std::to_string(base + 2));
        append_member(object, k65, std::to_string(base + 3));
        append_member(object, utf8_key, std::to_string(base + 4));
        append_member(object, "afmt", std::to_string(base + 5));
        append_member(object, "caoz", std::to_string(base + 6));
        append_member(object, "nested",
                      "{\"v\":" + std::to_string(index) + "}");
        for (int field = 0; field < 5; ++field) {
          append_member(object, "attr_" + std::to_string(field),
                        std::to_string(base + 10 + field));
        }
        object.push_back('}');
        objects.push_back(std::move(object));
      }
      std::string input = "[";
      std::vector<std::size_t> bases;
      bases.reserve(object_count);
      for (std::size_t index = 0; index < object_count; ++index) {
        if (index != 0U) {
          input.push_back(',');
        }
        bases.push_back(input.size());
        input += objects[index];
      }
      input.push_back(']');
      const auto local_value_offset = [](const std::string& object,
                                         std::string_view raw_key) {
        const std::string needle =
            "\"" + std::string{raw_key} + "\":";
        return object.find(needle) + needle.size();
      };

      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), object_count);
      for (int round = 0; round < 3; ++round) {
        for (std::size_t step = 0; step < object_count; ++step) {
          const std::size_t index =
              round % 2 == 0 ? step : object_count - 1U - step;
          const std::int64_t base = static_cast<std::int64_t>(index * 100U);
          const value object = root[index];
          check(object.is_object(), "cache eviction object valid");
          check_eq(root[index].offset(), bases[index]);
          const std::string& text = objects[index];
          const auto offset_of = [&](std::string_view raw_key) {
            return bases[index] + local_value_offset(text, raw_key);
          };
          check_eq(*object["id"].get_int64(), base + 1);
          check_eq(object["id"].offset(), offset_of("id"));
          check_eq(*object["escaped"].get_int64(), base + 2);
          check_eq(object["escaped"].offset(),
                   offset_of("esc\\u0061ped"));
          check_eq(*object[std::string_view{k65}].get_int64(), base + 3);
          check_eq(object[std::string_view{k65}].offset(), offset_of(k65));
          check_eq(*object[std::string_view{utf8_key}].get_int64(),
                   base + 4);
          check_eq(object[std::string_view{utf8_key}].offset(),
                   offset_of(utf8_key));
          check_eq(*object["afmt"].get_int64(), base + 5);
          check_eq(*object["caoz"].get_int64(), base + 6);
          check_eq(object["afmt"].offset(), offset_of("afmt"));
          check_eq(object["caoz"].offset(), offset_of("caoz"));
          for (int field = 0; field < 5; ++field) {
            const std::string key = "attr_" + std::to_string(field);
            check_eq(*object[std::string_view{key}].get_int64(),
                     base + 10 + field);
            check_eq(object[std::string_view{key}].offset(),
                     offset_of(key));
          }
          const auto found = object.find_field("caoz");
          check(found.has_value(), "cache eviction find hit");
          if (found) {
            check_eq(*found->get_int64(), base + 6);
          }
          const auto unordered =
              object.find_field_unordered(std::string_view{k65});
          check(unordered.has_value(), "cache eviction unordered hit");
          if (unordered) {
            check_eq(*unordered->get_int64(), base + 3);
          }
          check(!object["absent"].valid(), "cache eviction miss");
          check(!object.find_field("absent").has_value(),
                "cache eviction find miss");
          const auto nested = object.find_field("nested");
          check(nested.has_value(), "cache eviction nested hit");
          if (nested) {
            check_eq(*nested->get<std::int64_t>("v") >= 0, true);
            check_eq(*nested->get<std::int64_t>("v"),
                     static_cast<std::int64_t>(index));
          }
        }
      }

      // Cache arity boundary: 7 members stay on the direct scan path, 8
      // members use the lookup cache. Both must honor duplicate policies.
      const std::string small_seven =
          "{\"dup\":1,\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5,\"dup\":6}";
      const std::string cached_eight =
          "{\"dup\":1,\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5,\"f\":6,"
          "\"dup\":7}";
      const std::string escaped_eight =
          "{\"\\u0064up\":1,\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5,"
          "\"f\":6,\"dup\":7}";
      const std::array<std::pair<std::string, std::int64_t>, 3> duplicates = {
          std::pair{small_seven, std::int64_t{6}},
          std::pair{cached_eight, std::int64_t{7}},
          std::pair{escaped_eight, std::int64_t{7}}};
      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      for (const auto& [duplicate_input, last_value] : duplicates) {
        const document last_doc = parse_doc(duplicate_input);
        const value last_root = last_doc.root();
        check_eq(last_doc.duplicate_policy(), duplicate_keys::last_wins);
        check_eq(*last_root["dup"].get_int64(), last_value);
        check_eq(*last_root.find_field("dup")->get_int64(), last_value);
        check_eq(*last_root.find_field_unordered("dup")->get_int64(),
                 last_value);
        object_lookup last_lookup = last_root.lookup();
        check_eq(*last_lookup.find_field("dup")->get_int64(),
                 std::int64_t{1});
        check_eq(last_root.key_at(0), std::string_view{"dup"});
        check_eq(last_root.key_at(duplicate_input == small_seven ? 6U : 7U),
                 std::string_view{"dup"});
        check_eq(last_root.key_at(duplicate_input == small_seven ? 7U : 8U),
                 std::string_view{});

        const document first_doc =
            parse_doc(duplicate_input, first_options);
        check_eq(first_doc.duplicate_policy(), duplicate_keys::first_wins);
        check_eq(*first_doc.root()["dup"].get_int64(), std::int64_t{1});
        check_eq(*first_doc.root().find_field("dup")->get_int64(),
                 std::int64_t{1});
        check_eq(*first_doc.root().find_field_unordered("dup")->get_int64(),
                 std::int64_t{1});
        const value first_root = first_doc.root();
        object_lookup first_lookup = first_root.lookup();
        check_eq(*first_lookup.find_field("dup")->get_int64(),
                 std::int64_t{1});
        check_eq(*first_lookup.find_field("dup")->get_int64(), last_value);

        auto rejected =
            reflect::json::ondemand::parse(duplicate_input, reject_options);
        check(!rejected.has_value(), "cache boundary reject duplicate");
        if (!rejected) {
          check_eq(rejected.error().code, error_code::duplicate_key);
          check_eq(rejected.error().message,
                   std::string{"duplicate object key"});
          check_eq(rejected.error().offset,
                   duplicate_input.rfind("\"dup\""));
          check_eq(rejected.error().line, std::uint32_t{1});
          check_eq(rejected.error().column,
                   static_cast<std::uint32_t>(
                       duplicate_input.rfind("\"dup\"") + 1U));
        }
      }
    }};

// @test ondemand.gap.hash_collision_keys
[[maybe_unused]] static const registrar test_ondemand_gap_hash_collisions{
    "ondemand.gap.hash_collision_keys", [] {
      // Keys sharing the lookup cache hash exercise linear probing on both
      // cache rebuild and cached lookup.
      const std::string input =
          "{\"afmt\":1,\"pad0\":0,\"caoz\":2,\"pad1\":1,\"hmtn\":3,"
          "\"pad2\":2,\"isny\":4,\"pad3\":3,\"fxfx\":5,\"pad4\":4,"
          "\"jrst\":6,\"pad5\":5,\"hlin\":7,\"pad6\":6,\"klvp\":8,"
          "\"pad7\":7,\"imcp\":9,\"pad8\":8,\"mrff\":10,\"pad9\":9}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{20});
      const std::array<std::pair<std::string_view, std::int64_t>, 10>
          colliding = {
              std::pair<std::string_view, std::int64_t>{"afmt", 1},
              std::pair<std::string_view, std::int64_t>{"caoz", 2},
              std::pair<std::string_view, std::int64_t>{"hmtn", 3},
              std::pair<std::string_view, std::int64_t>{"isny", 4},
              std::pair<std::string_view, std::int64_t>{"fxfx", 5},
              std::pair<std::string_view, std::int64_t>{"jrst", 6},
              std::pair<std::string_view, std::int64_t>{"hlin", 7},
              std::pair<std::string_view, std::int64_t>{"klvp", 8},
              std::pair<std::string_view, std::int64_t>{"imcp", 9},
              std::pair<std::string_view, std::int64_t>{"mrff", 10}};
      const auto value_offset = [&](std::string_view raw_key) {
        const std::string needle =
            "\"" + std::string{raw_key} + "\":";
        return input.find(needle) + needle.size();
      };
      for (int round = 0; round < 3; ++round) {
        for (const auto& [key, expected] : colliding) {
          const value subscripted = root[key];
          check(subscripted.valid(), "collision subscript hit");
          check_eq(subscripted.offset(), value_offset(key));
          check_eq(*subscripted.get_int64(), expected);
          const auto found = root.find_field(key);
          check(found.has_value(), "collision find hit");
          if (found) {
            check_eq(*found->get_int64(), expected);
            check_eq(found->offset(), value_offset(key));
          }
          const auto unordered = root.find_field_unordered(key);
          check(unordered.has_value(), "collision unordered hit");
          if (unordered) {
            check_eq(*unordered->get_int64(), expected);
          }
          check(root.contains(key), "collision contains hit");
        }
        for (const std::string_view miss :
             {"afmx", "caoy", "hmtm", "isnx", "fxfw", "jrsu", "hlim",
              "klvq", "imcq", "mrfe"}) {
          check(!root[miss].valid(), "collision near miss invalid");
          check(!root.find_field(miss).has_value(),
                "collision near miss find");
          check(!root.contains(miss), "collision near miss contains");
        }
      }
      object_lookup lookup = root.lookup();
      std::size_t found_index = 0;
      for (const auto& [key, expected] : colliding) {
        const auto found = lookup.find_field(key);
        check(found.has_value(), "collision cursor hit");
        if (!found) {
          break;
        }
        check_eq(*found->get_int64(), expected);
        check_eq(found->offset(), value_offset(key));
        check_eq(lookup.position(), 1U + found_index * 2U);
        ++found_index;
      }
      check_eq(lookup.position(), std::size_t{19});
      const auto pad_miss = lookup.find_field("pad9");
      check(pad_miss.has_value(), "collision final pad lookup");
      check_eq(lookup.position(), std::size_t{20});
      check(lookup.at_end(), "collision cursor at end");

      std::size_t key_index = 0;
      for (const auto& member : root.members()) {
        if (key_index % 2U == 0U) {
          check_eq(member.key,
                   colliding[key_index / 2U].first);
          check_eq(member.value.as_int64(),
                   colliding[key_index / 2U].second);
        }
        ++key_index;
      }
      check_eq(key_index, std::size_t{20});
      const std::array<std::string, 10> order = {
          "afmt", "pad0", "caoz", "pad1", "hmtn", "pad2",
          "isny", "pad3", "fxfx", "pad4"};
      for (std::size_t index = 0; index < order.size(); ++index) {
        check_eq(root.key_at(index), std::string_view{order[index]});
      }
    }};

// @test ondemand.gap.escaped_duplicate_policies
[[maybe_unused]] static const registrar test_ondemand_gap_duplicates{
    "ondemand.gap.escaped_duplicate_policies", [] {
      struct duplicate_case {
        std::string input;
        std::string key;
        std::vector<std::string> decoded_keys;
        std::vector<int> values;
        std::vector<std::size_t> positions;
        std::int64_t first_value = 0;
        std::int64_t last_value = 0;
        std::string duplicate_raw_key;
      };
      const std::string utf8_key = gap_utf8_key_text;
      const std::string surrogate_key =
          bytes({0xF0, 0x9F, 0x98, 0x80});
      const std::string e_acute = bytes({0xC3, 0xA9});
      std::vector<duplicate_case> cases;
      cases.push_back(duplicate_case{
          "{\"a\":1,\"\\u0061\":2,\"b\":3,\"a\":4}", "a",
          {"a", "a", "b", "a"}, {1, 2, 3, 4}, {1, 2, 4}, 1, 4,
          "\\u0061"});
      cases.push_back(duplicate_case{
          "{\"caf\xC3\xA9\":1,\"caf\\u00e9\":2}", utf8_key,
          {utf8_key, utf8_key}, {1, 2}, {1, 2}, 1, 2, "caf\\u00e9"});
      cases.push_back(duplicate_case{
          "{\"\\uD83D\\uDE00\":1,\"\xF0\x9F\x98\x80\":2}", surrogate_key,
          {surrogate_key, surrogate_key}, {1, 2}, {1, 2}, 1, 2,
          surrogate_key});
      cases.push_back(duplicate_case{
          "{\"a\\/b\":1,\"a/b\":2}", "a/b", {"a/b", "a/b"}, {1, 2},
          {1, 2}, 1, 2, "a/b"});
      cases.push_back(duplicate_case{
          "{\"\\u00e9\":1,\"\\u00E9\":2}", e_acute, {e_acute, e_acute},
          {1, 2}, {1, 2}, 1, 2, "\\u00E9"});
      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;

      for (const duplicate_case& item : cases) {
        const document last_doc = parse_doc(item.input);
        const value last_root = last_doc.root();
        const std::string_view key{item.key};
        const std::size_t last_offset =
            item.input.rfind(":" + std::to_string(item.last_value)) + 1U;
        check_eq(last_doc.duplicate_policy(), duplicate_keys::last_wins);
        check_eq(*last_root[key].get_int64(), item.last_value);
        check_eq(last_root[key].offset(), last_offset);
        const auto last_found = last_root.find_field(key);
        check(last_found.has_value(), "duplicate last find");
        if (last_found) {
          check_eq(*last_found->get_int64(), item.last_value);
          check_eq(last_found->offset(), last_offset);
        }
        const auto last_unordered = last_root.find_field_unordered(key);
        check(last_unordered.has_value(), "duplicate last unordered");
        if (last_unordered) {
          check_eq(*last_unordered->get_int64(), item.last_value);
          check_eq(last_unordered->offset(), last_offset);
        }
        check_eq(last_root.size(), item.decoded_keys.size());
        for (std::size_t index = 0; index < item.decoded_keys.size();
             ++index) {
          check_eq(last_root.key_at(index),
                   std::string_view{item.decoded_keys[index]});
        }
        check_eq(last_root.key_at(item.decoded_keys.size()),
                 std::string_view{});
        std::size_t iterated = 0;
        for (const auto& member : last_root.members()) {
          check(iterated < item.values.size(), "duplicate iteration bounded");
          if (iterated >= item.values.size()) {
            break;
          }
          check_eq(member.key,
                   std::string_view{item.decoded_keys[iterated]});
          check_eq(member.value.as_int64(),
                   static_cast<std::int64_t>(item.values[iterated]));
          ++iterated;
        }
        check_eq(iterated, item.values.size());

        object_lookup ordered = last_root.lookup();
        for (std::size_t occurrence = 0;
             occurrence < item.positions.size(); ++occurrence) {
          const auto hit = ordered.find_field(key);
          check(hit.has_value(), "duplicate ordered scan hit");
          if (!hit) {
            break;
          }
          const int expected_value = item.values[item.positions[occurrence] - 1U];
          check_eq(*hit->get_int64(),
                   static_cast<std::int64_t>(expected_value));
          check_eq(ordered.position(), item.positions[occurrence]);
        }
        check(ordered.at_end(), "duplicate ordered scan at end");
        const auto exhausted = ordered.find_field(key);
        check(!exhausted.has_value(), "duplicate ordered exhausted");
        if (!exhausted) {
          check_eq(exhausted.error().code, error_code::missing_key);
          check_eq(exhausted.error().message,
                   "missing key '" + item.key + "'");
        }
        object_lookup unordered = last_root.lookup();
        const auto first_unordered = unordered.find_field_unordered(key);
        check(first_unordered.has_value(), "duplicate unordered first");
        if (first_unordered) {
          check_eq(*first_unordered->get_int64(), item.first_value);
        }
        check_eq(unordered.position(), std::size_t{1});
        const auto second_unordered = unordered.find_field_unordered(key);
        check(second_unordered.has_value(), "duplicate unordered suffix");
        if (second_unordered) {
          check_eq(*second_unordered->get_int64(),
                   static_cast<std::int64_t>(item.values[1]));
          check_eq(second_unordered->offset(),
                   item.input.find(":2") + 1U);
        }
        check_eq(unordered.position(), item.positions[1]);

        const document first_doc = parse_doc(item.input, first_options);
        const value first_root = first_doc.root();
        check_eq(first_doc.duplicate_policy(), duplicate_keys::first_wins);
        check_eq(*first_root[key].get_int64(), item.first_value);
        check_eq(*first_root.find_field(key)->get_int64(),
                 item.first_value);
        check_eq(*first_root.find_field_unordered(key)->get_int64(),
                 item.first_value);
        object_lookup first_lookup = first_root.lookup();
        check_eq(*first_lookup.find_field(key)->get_int64(),
                 item.first_value);
        if (item.values.size() > 1U) {
          check_eq(*first_lookup.find_field(key)->get_int64(),
                   static_cast<std::int64_t>(item.values[1]));
        }
        const std::size_t duplicate_offset =
            item.input.rfind("\"" + item.duplicate_raw_key + "\"");
        check(duplicate_offset != std::string::npos,
              "duplicate raw key located");
        auto rejected =
            reflect::json::ondemand::parse(item.input, reject_options);
        check(!rejected.has_value(), "duplicate reject parse fails");
        if (!rejected) {
          check_eq(rejected.error().code, error_code::duplicate_key);
          check_eq(rejected.error().message,
                   std::string{"duplicate object key"});
          check_eq(rejected.error().line, std::uint32_t{1});
          check_eq(rejected.error().offset, duplicate_offset);
          check_eq(rejected.error().column,
                   static_cast<std::uint32_t>(duplicate_offset + 1U));
        }
      }

      // Rejecting duplicate keys reports the opening quote of the first
      // duplicate occurrence for both tiny and large inputs.
      const std::string nested_duplicate =
          "{\"outer\":{\"a\":1,\"\\u0061\":2},\"a\":3}";
      const std::size_t nested_offset =
          nested_duplicate.rfind("\"\\u0061\"");
      expect_parse_error(nested_duplicate, error_code::duplicate_key,
                         nested_offset, "duplicate object key",
                         reject_options);
      const document nested_last = parse_doc(nested_duplicate);
      check_eq(*nested_last.root()["a"].get_int64(), std::int64_t{3});
      check_eq(*nested_last.root()["outer"]["a"].get_int64(),
               std::int64_t{2});
      const document nested_first =
          parse_doc(nested_duplicate, first_options);
      check_eq(*nested_first.root()["a"].get_int64(), std::int64_t{3});
      check_eq(*nested_first.root()["outer"]["a"].get_int64(),
               std::int64_t{1});

      // Duplicate keys in separate scopes are allowed under reject.
      const std::string separate_scopes = "{\"a\":1,\"b\":{\"a\":2}}";
      const document separate_doc =
          parse_doc(separate_scopes, reject_options);
      check_eq(*separate_doc.root()["a"].get_int64(), std::int64_t{1});
      check_eq(*separate_doc.root()["b"]["a"].get_int64(),
               std::int64_t{2});

      std::string large;
      large = "{";
      append_member(large, "padding_01",
                    "\"0123456789abcdef0123456789abcdef\"");
      append_member(large, "padding_02",
                    "\"0123456789abcdef0123456789abcdef\"");
      append_member(large, "dup", "1");
      append_member(large, "padding_03",
                    "\"0123456789abcdef0123456789abcdef\"");
      append_member(large, "\\u0064up", "2");
      large.push_back('}');
      check(large.size() > std::size_t{128}, "large duplicate input size");
      const std::size_t large_duplicate_offset =
          large.rfind("\"\\u0064up\"");
      expect_parse_error(large, error_code::duplicate_key,
                         large_duplicate_offset, "duplicate object key",
                         reject_options);
      const document large_last = parse_doc(large);
      check_eq(*large_last.root()["dup"].get_int64(), std::int64_t{2});
      check_eq(large_last.root().key_at(0),
               std::string_view{"padding_01"});
      check_eq(large_last.root().key_at(4), std::string_view{"dup"});
      check_eq(large_last.root().key_at(5), std::string_view{});
      const document large_first = parse_doc(large, first_options);
      check_eq(*large_first.root()["dup"].get_int64(), std::int64_t{1});
      const auto owned_reject =
          reflect::json::ondemand::parse_owning(large, reject_options);
      check(!owned_reject.has_value(), "owning reject duplicate fails");
      if (!owned_reject) {
        check_eq(owned_reject.error().code, error_code::duplicate_key);
        check_eq(owned_reject.error().offset, large_duplicate_offset);
      }
    }};

// @test ondemand.gap.object_lookup_cursor_matrix
[[maybe_unused]] static const registrar test_ondemand_gap_cursor_matrix{
    "ondemand.gap.object_lookup_cursor_matrix", [] {
      const std::string input =
          "{\"z\":0,\"nested\":[1,{\"k\":2}],\"\":3,\"a\":4,"
          "\"nested2\":{\"x\":5},\"esc\\u0061ped\":6}";
      const std::array<std::string, 6> keys = {
          "z", "nested", "", "a", "nested2", "escaped"};
      const std::array<std::size_t, 6> value_offsets = {
          input.find("\"z\":") + 4U,
          input.find("\"nested\":") + 9U,
          input.find("\"\":") + 3U,
          input.find("\"a\":") + 4U,
          input.find("\"nested2\":") + 10U,
          input.find(":6}") + 1U};
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{6});
      for (std::size_t index = 0; index < keys.size(); ++index) {
        check_eq(root.key_at(index), std::string_view{keys[index]});
      }
      const auto check_target_value = [&](std::size_t target,
                                          const value& item) {
        switch (target) {
          case 0:
            check_eq(*item.get_int64(), std::int64_t{0});
            break;
          case 1:
            check(item.is_array(), "cursor target nested array");
            check_eq(item.size(), std::size_t{2});
            check_eq(item[1]["k"].as_int64(), std::int64_t{2});
            break;
          case 2:
            check_eq(*item.get_int64(), std::int64_t{3});
            break;
          case 3:
            check_eq(*item.get_int64(), std::int64_t{4});
            break;
          case 4:
            check(item.is_object(), "cursor target nested2 object");
            check_eq(item["x"].as_int64(), std::int64_t{5});
            break;
          case 5:
            check_eq(*item.get_int64(), std::int64_t{6});
            break;
          default:
            break;
        }
      };
      for (std::size_t start = 0; start <= keys.size(); ++start) {
        object_lookup base = root.lookup();
        for (std::size_t step = 0; step < start; ++step) {
          const auto advanced =
              base.find_field(std::string_view{keys[step]});
          check(advanced.has_value(), "cursor matrix setup advance");
          check_eq(base.position(), step + 1U);
        }
        for (std::size_t target = 0; target < keys.size(); ++target) {
          const std::string_view key{keys[target]};
          object_lookup ordered = base;
          const auto hit = ordered.find_field(key);
          if (target >= start) {
            check(hit.has_value(), "cursor matrix ordered hit");
            if (!hit) {
              continue;
            }
            check_eq(hit->offset(), value_offsets[target]);
            check_target_value(target, *hit);
            check_eq(ordered.position(), target + 1U);
          } else {
            check(!hit.has_value(), "cursor matrix ordered miss");
            if (hit) {
              continue;
            }
            check_eq(hit.error().code, error_code::missing_key);
            check_eq(hit.error().message, "missing key '" + keys[target] + "'");
            check_eq(hit.error().offset, std::size_t{0});
            check_eq(hit.error().line, std::uint32_t{1});
            check_eq(hit.error().column, std::uint32_t{1});
            check(hit.error().path.empty(), "cursor miss has no path");
            check_eq(ordered.position(), keys.size());
            check(ordered.at_end(), "cursor ordered miss at end");
          }
          object_lookup unordered = base;
          const auto unordered_hit = unordered.find_field_unordered(key);
          check(unordered_hit.has_value(), "cursor matrix unordered hit");
          if (!unordered_hit) {
            continue;
          }
          check_eq(unordered_hit->offset(), value_offsets[target]);
          check_target_value(target, *unordered_hit);
          check_eq(unordered.position(), target + 1U);
        }
      }

      // Duplicate keys: ordered scans move forward, unordered scans prefer
      // the suffix before rewinding to the prefix.
      const std::string duplicate_input = "{\"a\":1,\"b\":2,\"a\":3,\"c\":4}";
      const document duplicate_doc = parse_doc(duplicate_input);
      const value duplicate_root = duplicate_doc.root();
      object_lookup lookup = duplicate_root.lookup();
      const auto first_b = lookup.find_field("b");
      check(first_b.has_value(), "duplicate cursor b hit");
      check_eq(lookup.position(), std::size_t{2});
      const auto suffix_a = lookup.find_field_unordered("a");
      check(suffix_a.has_value(), "duplicate cursor unordered suffix hit");
      if (suffix_a) {
        check_eq(*suffix_a->get_int64(), std::int64_t{3});
      }
      check_eq(lookup.position(), std::size_t{3});
      const auto rewind_a = lookup.find_field_unordered("a");
      check(rewind_a.has_value(), "duplicate cursor unordered rewind hit");
      if (rewind_a) {
        check_eq(*rewind_a->get_int64(), std::int64_t{1});
      }
      check_eq(lookup.position(), std::size_t{1});
      const auto forward_a = lookup.find_field("a");
      check(forward_a.has_value(), "duplicate cursor forward next hit");
      if (forward_a) {
        check_eq(*forward_a->get_int64(), std::int64_t{3});
      }
      check_eq(lookup.position(), std::size_t{3});
      const auto exhausted = lookup.find_field("a");
      check(!exhausted.has_value(), "duplicate cursor exhausted");
      if (!exhausted) {
        check_eq(exhausted.error().code, error_code::missing_key);
        check_eq(exhausted.error().message, std::string{"missing key 'a'"});
      }
      check_eq(lookup.position(), std::size_t{4});
      check(lookup.at_end(), "duplicate cursor at end");

      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      const document first_doc = parse_doc(duplicate_input, first_options);
      check_eq(*first_doc.root().find_field("a")->get_int64(),
               std::int64_t{1});
      object_lookup first_lookup = first_doc.root().lookup();
      check_eq(*first_lookup.find_field("a")->get_int64(),
               std::int64_t{1});
      check_eq(*first_lookup.find_field("a")->get_int64(),
               std::int64_t{3});

      // Skipping nested container subtrees during ordered progression.
      const std::string nested_input =
          "{\"first\":{\"deep\":[1,2,{\"x\":3}]},"
          "\"second\":[{\"y\":4},5],\"third\":6}";
      const document nested_doc = parse_doc(nested_input);
      const value nested_root = nested_doc.root();
      object_lookup nested_lookup = nested_root.lookup();
      check_eq(*nested_lookup.find_field("first")->at("/deep/2/x")
                   .get_int64(),
               std::int64_t{3});
      check_eq(nested_lookup.position(), std::size_t{1});
      const auto third = nested_lookup.find_field("third");
      check(third.has_value(), "nested cursor skip containers");
      if (third) {
        check_eq(*third->get_int64(), std::int64_t{6});
      }
      check_eq(nested_lookup.position(), std::size_t{3});
      nested_lookup.rewind();
      const auto second = nested_lookup.find_field("second");
      check(second.has_value(), "nested cursor second hit");
      if (second) {
        check_eq(second->size(), std::size_t{2});
        check_eq(*second->at(0)["y"].get_int64(), std::int64_t{4});
        check_eq(*second->at(1).get_int64(), std::int64_t{5});
      }
      check_eq(nested_lookup.position(), std::size_t{2});
      check(!nested_lookup.find_field("first").has_value(),
            "nested cursor passed first");
      check_eq(nested_lookup.position(), std::size_t{3});
    }};

// @test ondemand.gap.large_array_iteration
[[maybe_unused]] static const registrar test_ondemand_gap_large_array{
    "ondemand.gap.large_array_iteration", [] {
      constexpr std::size_t element_count = 8192;
      std::string input = "[";
      std::vector<std::size_t> offsets;
      offsets.reserve(element_count);
      std::int64_t expected_sum = 0;
      for (std::size_t index = 0; index < element_count; ++index) {
        if (index != 0U) {
          input.push_back(',');
        }
        const std::int64_t value =
            static_cast<std::int64_t>((index * 37U) % 1000U) - 500;
        const std::string text = std::to_string(value);
        offsets.push_back(input.size());
        input += text;
        expected_sum += value;
      }
      input.push_back(']');
      const document doc = parse_doc(input);
      value root = doc.root();
      check(root.is_array(), "large root array");
      check_eq(root.size(), element_count);
      check_eq(root.count_elements(), element_count);
      check(!root.empty(), "large array non-empty");

      std::size_t iterated = 0;
      std::int64_t iterated_sum = 0;
      for (const value element : root.elements()) {
        check_eq(element.offset(), offsets[iterated]);
        iterated_sum += element.as_int64();
        ++iterated;
      }
      check_eq(iterated, element_count);
      check_eq(iterated_sum, expected_sum);

      const auto elements = root.elements();
      check_eq(elements.size(), element_count);
      for (const std::size_t index :
           {std::size_t{0}, std::size_t{1}, std::size_t{15},
            std::size_t{16}, std::size_t{17}, std::size_t{63},
            std::size_t{64}, std::size_t{4095}, std::size_t{4096},
            std::size_t{8191}}) {
        const std::int64_t expected =
            static_cast<std::int64_t>((index * 37U) % 1000U) - 500;
        check_eq(*root[index].get_int64(), expected);
        check_eq(root[index].offset(), offsets[index]);
        check_eq(*root.at(index).get_int64(), expected);
        check_eq(*doc.at(index).get_int64(), expected);
        check_eq(*elements.at(index).get_int64(), expected);
        check_eq(elements.at(index).offset(), offsets[index]);
      }
      check(!root[element_count].valid(), "large array out of range");
      check(!root.at(element_count).valid(), "large array at out of range");
      check(!root[std::size_t{100000}].valid(),
            "large array huge index invalid");
      check(!root.at(-1).valid(), "large array negative integral invalid");
      check(!doc.at(element_count).valid(), "large document at invalid");
      check(!elements.at(element_count).valid(),
            "large elements view at invalid");

      for (int round = 0; round < 3; ++round) {
        doc.rewind();
        root.reset();
        std::int64_t forward_sum = 0;
        for (std::size_t index = 0; index < element_count; ++index) {
          const value element = root[index];
          check_eq(element.offset(), offsets[index]);
          forward_sum += element.as_int64();
        }
        check_eq(forward_sum, expected_sum);
        std::int64_t reverse_sum = 0;
        for (std::size_t index = element_count; index > 0; --index) {
          const value element = root.at(index - 1U);
          check_eq(element.offset(), offsets[index - 1U]);
          reverse_sum += element.as_int64();
        }
        check_eq(reverse_sum, expected_sum);
      }

      // Nested arrays and objects inside a large mixed array.
      constexpr std::size_t record_count = 512;
      std::string mixed = "[";
      std::int64_t mixed_id_sum = 0;
      std::int64_t mixed_val_sum = 0;
      for (std::size_t index = 0; index < record_count; ++index) {
        if (index != 0U) {
          mixed.push_back(',');
        }
        mixed += "{\"id\":";
        mixed += std::to_string(index);
        mixed += ",\"vals\":[";
        mixed += std::to_string(index);
        mixed.push_back(',');
        mixed += std::to_string(index + 1U);
        mixed.push_back(',');
        mixed += std::to_string(index + 2U);
        mixed += "],\"nested\":{\"sum\":";
        mixed += std::to_string(index * 3U + 3U);
        mixed += "}}";
        mixed_id_sum += static_cast<std::int64_t>(index);
        mixed_val_sum += static_cast<std::int64_t>(index * 3U + 3U);
      }
      mixed.push_back(']');
      const document mixed_doc = parse_doc(mixed);
      const value mixed_root = mixed_doc.root();
      check_eq(mixed_root.size(), record_count);
      std::int64_t id_sum = 0;
      std::int64_t val_sum = 0;
      for (const value record : mixed_root.elements()) {
        id_sum += *record["id"].get_int64();
        val_sum += *record["nested"]["sum"].get_int64();
        const value vals = record["vals"];
        check_eq(vals.size(), std::size_t{3});
        for (const value entry : vals.elements()) {
          check(entry.is_number(), "mixed vals number");
        }
      }
      check_eq(id_sum, mixed_id_sum);
      check_eq(val_sum, mixed_val_sum);
      check_eq(*mixed_root.at(511).at("/id").get_int64(),
               std::int64_t{511});
      check_eq(*mixed_root[64]["vals"][2].get_int64(), std::int64_t{66});
      check_eq(*mixed_root.at(256).at("/nested/sum").get_int64(),
               std::int64_t{771});

      auto typed = mixed_doc.root().get<std::vector<int>>();
      check(!typed.has_value(), "mixed records not integer vector");
      if (!typed) {
        check_eq(typed.error().code, error_code::type_mismatch);
      }
    }};

// @test ondemand.gap.large_pretty_iteration
[[maybe_unused]] static const registrar test_ondemand_gap_pretty{
    "ondemand.gap.large_pretty_iteration", [] {
      constexpr std::size_t element_count = 1024;
      std::string input = "[";
      std::vector<std::size_t> offsets;
      offsets.reserve(element_count);
      std::int64_t expected_sum = 0;
      for (std::size_t index = 0; index < element_count; ++index) {
        if (index != 0U) {
          input += " , ";
        }
        if (index % 3U == 0U) {
          input += "\r\n";
        } else if (index % 2U == 0U) {
          input += "\n";
        } else {
          input += "\t";
        }
        input += "   ";
        const std::int64_t value =
            static_cast<std::int64_t>((index * 13U) % 997U);
        offsets.push_back(input.size());
        input += std::to_string(value);
        expected_sum += value;
      }
      input += " \n\t]";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check(root.is_array(), "pretty root array");
      check_eq(root.size(), element_count);
      check_eq(root.raw(), std::string_view{input});
      std::size_t iterated = 0;
      std::int64_t sum = 0;
      for (const value element : root.elements()) {
        check_eq(element.offset(), offsets[iterated]);
        sum += element.as_int64();
        ++iterated;
      }
      check_eq(iterated, element_count);
      check_eq(sum, expected_sum);
      for (const std::size_t index :
           {std::size_t{0}, std::size_t{1}, std::size_t{2},
            std::size_t{511}, std::size_t{512}, std::size_t{1023}}) {
        const std::int64_t expected =
            static_cast<std::int64_t>((index * 13U) % 997U);
        check_eq(*root[index].get_int64(), expected);
        check_eq(root[index].offset(), offsets[index]);
        check_eq(*root.at(index).get_int64(), expected);
        check_eq(*doc.at(index).get_int64(), expected);
      }

      // Pretty wide object with whitespace around every token.
      constexpr std::size_t field_count = 32;
      std::string object_input = "{\n";
      std::vector<std::size_t> object_offsets;
      object_offsets.reserve(field_count);
      std::int64_t object_sum = 0;
      for (std::size_t index = 0; index < field_count; ++index) {
        if (index != 0U) {
          object_input += " ,\n";
        }
        object_input += "\t \"attr_";
        object_input += std::to_string(index);
        object_input += "\" :\t";
        const std::int64_t value = static_cast<std::int64_t>(index * 5U + 1U);
        object_offsets.push_back(object_input.size());
        object_input += std::to_string(value);
        object_sum += value;
      }
      object_input += "\n}";
      const document object_doc = parse_doc(object_input);
      const value object_root = object_doc.root();
      check_eq(object_root.size(), field_count);
      std::size_t object_iterated = 0;
      std::int64_t iterated_object_sum = 0;
      for (const auto& member : object_root.members()) {
        check_eq(member.value.offset(), object_offsets[object_iterated]);
        iterated_object_sum += member.value.as_int64();
        ++object_iterated;
      }
      check_eq(object_iterated, field_count);
      check_eq(iterated_object_sum, object_sum);
      for (std::size_t index = 0; index < field_count; ++index) {
        const std::string key = "attr_" + std::to_string(index);
        check_eq(*object_root[std::string_view{key}].get_int64(),
                 static_cast<std::int64_t>(index * 5U + 1U));
        check_eq(object_root[std::string_view{key}].offset(),
                 object_offsets[index]);
      }
      object_lookup lookup = object_root.lookup();
      for (std::size_t index = 0; index < field_count; ++index) {
        const std::string key = "attr_" + std::to_string(index);
        const auto found = lookup.find_field(std::string_view{key});
        check(found.has_value(), "pretty object lookup hit");
        if (!found) {
          break;
        }
        check_eq(found->offset(), object_offsets[index]);
        check_eq(lookup.position(), index + 1U);
      }
      check(lookup.at_end(), "pretty object lookup at end");

      const std::string pretty_bad = "[\n 1,\n 2,\n]";
      const auto bad = reflect::json::ondemand::parse(pretty_bad);
      check(!bad.has_value(), "pretty trailing comma rejected");
      if (!bad) {
        check_eq(bad.error().code, error_code::syntax);
        check_eq(bad.error().offset, std::size_t{10});
        check_eq(bad.error().line, std::uint32_t{4});
        check_eq(bad.error().column, std::uint32_t{1});
        check_eq(bad.error().message, std::string{"trailing comma in array"});
      }
    }};

// @test ondemand.gap.nested_arrays_objects
[[maybe_unused]] static const registrar test_ondemand_gap_nested_containers{
    "ondemand.gap.nested_arrays_objects", [] {
      const std::string input =
          "{\"layers\":[{\"name\":\"a\",\"items\":[[1,2],[3,[4,5]],[]],"
          "\"meta\":{\"count\":3}},{\"name\":\"b\",\"items\":[[6],[7,8,9]],"
          "\"meta\":{\"count\":2}}],\"total\":6,\"flags\":[true,false,null],"
          "\"empty\":{\"obj\":{},\"arr\":[]}}";
      const document doc = parse_doc(input);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{4});
      check_eq(root.count_elements(), std::size_t{4});
      check_eq(root.key_at(0), std::string_view{"layers"});
      check_eq(root.key_at(1), std::string_view{"total"});
      check_eq(root.key_at(2), std::string_view{"flags"});
      check_eq(root.key_at(3), std::string_view{"empty"});
      check_eq(root.current_depth(), std::size_t{0});
      check_eq(root["layers"].current_depth(), std::size_t{1});
      check_eq(root["layers"][0].current_depth(), std::size_t{2});
      check_eq(root["layers"][0]["items"].current_depth(),
               std::size_t{3});
      check_eq(root["layers"][0]["items"][1].current_depth(),
               std::size_t{4});
      check_eq(root["layers"][0]["items"][1][1].current_depth(),
               std::size_t{5});

      const value layers = root["layers"];
      check_eq(layers.size(), std::size_t{2});
      std::int64_t total = 0;
      std::size_t layer_index = 0;
      for (const value layer : layers.elements()) {
        check(layer.is_object(), "layer is object");
        const value items = layer["items"];
        for (const value item : items.elements()) {
          if (item.is_array()) {
            for (const value entry : item.elements()) {
              if (entry.is_array()) {
                for (const value nested : entry.elements()) {
                  total += nested.as_int64();
                }
              } else {
                total += entry.as_int64();
              }
            }
          }
        }
        const value meta = layer["meta"];
        check_eq(meta.size(), std::size_t{1});
        check_eq(*meta["count"].get_int64(),
                 layer_index == 0U ? std::int64_t{3} : std::int64_t{2});
        object_lookup lookup = layer.lookup();
        const auto layer_name = lookup.find_field("name");
        check(layer_name.has_value(), "layer name lookup hit");
        if (layer_name) {
          check_eq(layer_name->as_string(),
                   layer_index == 0U ? std::string_view{"a"}
                                     : std::string_view{"b"});
        }
        check_eq(lookup.position(), std::size_t{1});
        const auto layer_items = lookup.find_field("items");
        check(layer_items.has_value(), "layer items lookup hit");
        if (layer_items) {
          check_eq(layer_items->size(),
                   layer_index == 0U ? std::size_t{3} : std::size_t{2});
        }
        check_eq(lookup.position(), std::size_t{2});
        const auto layer_meta = lookup.find_field("meta");
        check(layer_meta.has_value(), "layer meta lookup hit");
        if (layer_meta) {
          check_eq(layer_meta->size(), std::size_t{1});
        }
        check_eq(lookup.position(), std::size_t{3});
        check(lookup.at_end(), "layer lookup at end");
        ++layer_index;
      }
      check_eq(layer_index, std::size_t{2});
      check_eq(total, std::int64_t{45});
      check_eq(root["layers"][0]["items"][2].empty(), true);
      check_eq(root["layers"][0]["items"][2].size(), std::size_t{0});

      const value flags = root["flags"];
      check_eq(flags.size(), std::size_t{3});
      check_eq(*flags[0].get_bool(), true);
      check_eq(*flags[1].get_bool(), false);
      check(flags[2].is_null(), "nested null flag");
      check(!flags[3].valid(), "nested flag out of range");

      const value empty = root["empty"];
      check_eq(empty.size(), std::size_t{2});
      check(empty["obj"].is_object(), "nested empty object");
      check(empty["obj"].empty(), "nested empty object arity");
      check(empty["arr"].is_array(), "nested empty array");
      check(empty["arr"].empty(), "nested empty array arity");
      check_eq(empty["obj"].key_at(0), std::string_view{});
      object_lookup empty_lookup = empty["obj"].lookup();
      check(empty_lookup.valid(), "nested empty lookup valid");
      check_eq(empty_lookup.size(), std::size_t{0});
      check_eq(empty_lookup.position(), std::size_t{0});
      check(empty_lookup.at_end(), "nested empty lookup at end");
      const auto empty_miss = empty_lookup.find_field("x");
      check(!empty_miss.has_value(), "nested empty lookup miss");
      if (!empty_miss) {
        check_eq(empty_miss.error().code, error_code::missing_key);
        check_eq(empty_miss.error().message,
                 std::string{"missing key 'x'"});
        check_eq(empty_miss.error().offset, input.find("\"obj\":{}") + 6U);
      }
      std::size_t empty_iterations = 0;
      for (const auto& ignored : empty["obj"].members()) {
        (void)ignored;
        ++empty_iterations;
      }
      for (const value ignored : empty["arr"].elements()) {
        (void)ignored;
        ++empty_iterations;
      }
      check_eq(empty_iterations, std::size_t{0});

      check_eq(root.at("/layers/0/items/1/1/1").as_int64(),
               std::int64_t{5});
      check_eq(root.at("/layers/1/items/1/2").as_int64(),
               std::int64_t{9});
      check_eq(root.at("/total").as_int64(), std::int64_t{6});
      check_eq(root.at("/flags/2").is_null(), true);
      check(!root.at("/layers/2").valid(), "nested pointer out of range");
    }};

// @test ondemand.gap.depth_limit_and_parse_errors
[[maybe_unused]] static const registrar test_ondemand_gap_depth_errors{
    "ondemand.gap.depth_limit_and_parse_errors", [] {
      const auto nest_arrays = [](std::size_t depth) {
        return std::string(depth, '[') + "1" + std::string(depth, ']');
      };
      const auto nest_objects = [](std::size_t depth) {
        std::string out;
        for (std::size_t level = 0; level < depth; ++level) {
          out += "{\"k\":";
        }
        out.push_back('1');
        for (std::size_t level = 0; level < depth; ++level) {
          out.push_back('}');
        }
        return out;
      };
      for (const std::size_t limit :
           {std::size_t{0}, std::size_t{1}, std::size_t{2},
            std::size_t{4}, std::size_t{32}, std::size_t{512}}) {
        parse_options options;
        options.max_depth = limit;
        const std::string accepted = nest_arrays(limit);
        const document ok_doc = parse_doc(accepted, options);
        if (limit == 0U) {
          check(ok_doc.root().is_int64(), "depth zero scalar allowed");
          check_eq(*ok_doc.root().get_int64(), std::int64_t{1});
        } else {
          check(ok_doc.root().is_array(), "depth boundary array accepted");
          check_eq(ok_doc.root().size(), std::size_t{1});
        }
        const std::string rejected = nest_arrays(limit + 1U);
        const auto failed =
            reflect::json::ondemand::parse(rejected, options);
        check(!failed.has_value(), "depth limit array rejected");
        if (!failed) {
          check_eq(failed.error().code, error_code::max_depth);
          check_eq(failed.error().offset, limit);
          check_eq(failed.error().line, std::uint32_t{1});
          check_eq(failed.error().column,
                   static_cast<std::uint32_t>(limit + 1U));
          check_eq(failed.error().message,
                   std::string{"maximum nesting depth exceeded"});
        }
      }
      for (const std::size_t limit :
           {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        parse_options options;
        options.max_depth = limit;
        const document ok_doc = parse_doc(nest_objects(limit), options);
        check(ok_doc.root().is_object(), "depth boundary object accepted");
        check_eq(ok_doc.root().size(), std::size_t{1});
        const auto failed = reflect::json::ondemand::parse(
            nest_objects(limit + 1U), options);
        check(!failed.has_value(), "depth limit object rejected");
        if (!failed) {
          check_eq(failed.error().code, error_code::max_depth);
          check_eq(failed.error().offset, limit * 5U);
          check_eq(failed.error().message,
                   std::string{"maximum nesting depth exceeded"});
        }
      }

      // Default limit (512) and the effective hard maximum (4096).
      const document default_ok = parse_doc(nest_arrays(512));
      check_eq(default_ok.root().size(), std::size_t{1});
      const auto default_deep =
          reflect::json::ondemand::parse(nest_arrays(513));
      check(!default_deep.has_value(), "default depth 513 rejected");
      if (!default_deep) {
        check_eq(default_deep.error().code, error_code::max_depth);
        check_eq(default_deep.error().offset, std::size_t{512});
      }
      parse_options clamp_options;
      clamp_options.max_depth = 100000;
      const document clamped_ok =
          parse_doc(nest_arrays(4096), clamp_options);
      check_eq(clamped_ok.root().size(), std::size_t{1});
      const auto clamped_deep = reflect::json::ondemand::parse(
          nest_arrays(4097), clamp_options);
      check(!clamped_deep.has_value(), "clamped depth 4097 rejected");
      if (!clamped_deep) {
        check_eq(clamped_deep.error().code, error_code::max_depth);
        check_eq(clamped_deep.error().offset, std::size_t{4096});
        check_eq(clamped_deep.error().message,
                 std::string{"maximum nesting depth exceeded"});
      }
      parse_options typed_depth;
      typed_depth.max_depth = 1;
      const auto typed_ok = reflect::json::ondemand::parse<std::vector<int>>(
          "[1]", typed_depth);
      check(typed_ok.has_value(), "typed depth boundary accepted");
      const auto typed_fail =
          reflect::json::ondemand::parse<std::vector<std::vector<int>>>(
              "[[1]]", typed_depth);
      check(!typed_fail.has_value(), "typed depth limit rejected");
      if (!typed_fail) {
        check_eq(typed_fail.error().code, error_code::max_depth);
        check_eq(typed_fail.error().offset, std::size_t{1});
        check_eq(typed_fail.error().message,
                 std::string{"maximum nesting depth exceeded"});
      }

      expect_parse_error("", error_code::unexpected_eof, 0,
                         "unexpected end of input");
      expect_parse_error("[1,2", error_code::unexpected_eof, 4,
                         "unexpected end of input in array");
      expect_parse_error("{\"a\":1,", error_code::unexpected_eof, 7,
                         "unexpected end of input in object");
      expect_parse_error("{\"a\"", error_code::unexpected_eof, 4,
                         "unexpected end of input in object");
      expect_parse_error("[1,]", error_code::syntax, 3,
                         "trailing comma in array");
      expect_parse_error("{\"a\":1} x", error_code::trailing_data, 8,
                         "trailing data after JSON value");
      expect_parse_error("bad", error_code::invalid_literal, 0,
                         "invalid literal");
      expect_parse_error("\"\\x\"", error_code::invalid_escape, 1,
                         "invalid escape sequence");
      expect_parse_error("[1 2]", error_code::syntax, 3,
                         "expected ',' or ']' in array");
      expect_parse_error("{\"a\" 1}", error_code::syntax, 5,
                         "expected ':' after object key");
      expect_parse_error("01", error_code::invalid_number, 1,
                         "invalid number: leading zero");
      expect_parse_error("\"a\nb\"", error_code::invalid_string, 2,
                         "invalid control character in string");

      const std::string bad_utf8 = bytes({'"', 0xC0, 0xAF, '"'});
      expect_parse_error(bad_utf8, error_code::invalid_utf8, 1,
                         "invalid UTF-8 sequence");
      parse_options lenient;
      lenient.validate_utf8 = false;
      const document lenient_doc = parse_doc(bad_utf8, lenient);
      check_eq(lenient_doc.root().as_string(),
               std::string_view{bad_utf8.data() + 1, 2});

      const std::string multiline_bad = "[\n 1,\n 2,\n]";
      const auto multiline_error =
          reflect::json::ondemand::parse(multiline_bad);
      check(!multiline_error.has_value(), "multiline trailing comma rejected");
      if (!multiline_error) {
        check_eq(multiline_error.error().code, error_code::syntax);
        check_eq(multiline_error.error().offset, std::size_t{10});
        check_eq(multiline_error.error().line, std::uint32_t{4});
        check_eq(multiline_error.error().column, std::uint32_t{1});
        check_eq(multiline_error.error().message,
                 std::string{"trailing comma in array"});
      }
      const auto owning_error =
          reflect::json::ondemand::parse_owning(std::string{"[1,"});
      check(!owning_error.has_value(), "owning truncated input rejected");
      if (!owning_error) {
        check_eq(owning_error.error().code, error_code::unexpected_eof);
        check_eq(owning_error.error().offset, std::size_t{3});
        check_eq(owning_error.error().message,
                 std::string{"unexpected end of input in array"});
      }
    }};

// @test ondemand.gap.typed_extraction_keys
[[maybe_unused]] static const registrar test_ondemand_gap_typed_keys{
    "ondemand.gap.typed_extraction_keys", [] {
      const std::string utf8_key = gap_utf8_key_text;
      std::string input = "{";
      append_member(input, "id", "77");
      append_member(input, "name", "\"typed-\\u00e9\"");
      append_member(input, "nums", "[3,1,4,1,5,9]");
      append_member(input, "attributes",
                    "{\"alpha\":1,\"beta\":2,\"\\u0067amma\":3,\"" +
                        std::string{gap_k65_literal} + "\":4,\"" + utf8_key +
                        "\":5}");
      append_member(input, "inner",
                    "{\"value\":8,\"label\":\"in\\u0073ide\"}");
      append_member(input, "note", "null");
      append_member(input, gap_k65_literal, "65");
      append_member(input, gap_k17_literal, "17");
      input.push_back('}');

      const gap_typed_t parsed = parse_typed<gap_typed_t>(input);
      check_eq(parsed.id, std::int64_t{77});
      check_eq(parsed.name,
               std::string{"typed-\xC3\xA9"});
      check(parsed.nums == std::vector<int>({3, 1, 4, 1, 5, 9}),
            "typed nums values");
      check_eq(parsed.attributes.size(), std::size_t{5});
      check_eq(parsed.attributes.at("alpha"), 1);
      check_eq(parsed.attributes.at("beta"), 2);
      check_eq(parsed.attributes.at("gamma"), 3);
      check_eq(parsed.attributes.at(std::string{gap_k65_literal}), 4);
      check_eq(parsed.attributes.at(utf8_key), 5);
      check_eq(parsed.inner.value, 8);
      check_eq(parsed.inner.label, std::string{"inside"});
      check(!parsed.note.has_value(), "typed null optional");
      check_eq(parsed.long_value, 65);
      check_eq(parsed.mid_value, 17);

      const document doc = parse_doc(input);
      const value root = doc.root();
      auto from_root = root.get<gap_typed_t>();
      check(from_root.has_value(), "typed root get");
      if (from_root) {
        check_eq(from_root->id, std::int64_t{77});
        check_eq(from_root->long_value, 65);
        check_eq(from_root->mid_value, 17);
        check_eq(from_root->attributes.at("gamma"), 3);
      }
      auto inner = doc.get<gap_inner_t>("inner");
      check(inner.has_value(), "typed document key get");
      if (inner) {
        check_eq(inner->value, 8);
        check_eq(inner->label, std::string{"inside"});
      }
      check_eq(*doc.get_path<int>("/attributes/alpha"),
               std::int64_t{1});
      check_eq(*root.get_path<int>("/inner/value"), std::int64_t{8});
      auto nums = root.get<std::vector<int>>("nums");
      check(nums.has_value(), "typed vector field get");
      if (nums) {
        check(*nums == std::vector<int>({3, 1, 4, 1, 5, 9}),
              "typed vector values");
      }
      auto attributes =
          root.get<std::map<std::string, int>>("attributes");
      check(attributes.has_value(), "typed map field get");
      if (attributes) {
        check_eq(attributes->size(), std::size_t{5});
        check_eq(attributes->at("gamma"), 3);
        check_eq(attributes->at(std::string{gap_k65_literal}), 4);
      }

      // Escaped, long, and UTF-8 map keys through parse<T>.
      const std::string map_input =
          "{\"\\u0061lpha\":1,\"" + std::string{gap_k17_literal} +
          "\":2,\"" + utf8_key + "\":3}";
      const auto map = parse_typed<std::map<std::string, int>>(map_input);
      check_eq(map.size(), std::size_t{3});
      check_eq(map.at("alpha"), 1);
      check_eq(map.at(std::string{gap_k17_literal}), 2);
      check_eq(map.at(utf8_key), 3);

      // Typed missing and wrong-type errors carry the long key path.
      std::string missing_long = "{";
      append_member(missing_long, "id", "1");
      append_member(missing_long, "name", "\"n\"");
      append_member(missing_long, "nums", "[]");
      append_member(missing_long, "attributes", "{}");
      append_member(missing_long, "inner", "{\"value\":1,\"label\":\"x\"}");
      append_member(missing_long, gap_k17_literal, "17");
      missing_long.push_back('}');
      auto missing = reflect::json::ondemand::parse<gap_typed_t>(missing_long);
      check(!missing.has_value(), "typed missing long field fails");
      if (!missing) {
        check_eq(missing.error().code, error_code::missing_field);
        check_eq(missing.error().offset, std::size_t{0});
        check_eq(missing.error().message,
                 "missing field '" + std::string{gap_k65_literal} + "'");
        check_eq(missing.error().path,
                 "/" + std::string{gap_k65_literal});
      }
      std::string wrong_long = "{";
      append_member(wrong_long, "id", "1");
      append_member(wrong_long, "name", "\"n\"");
      append_member(wrong_long, "nums", "[]");
      append_member(wrong_long, "attributes", "{}");
      append_member(wrong_long, "inner", "{\"value\":1,\"label\":\"x\"}");
      append_member(wrong_long, gap_k65_literal, "\"bad\"");
      append_member(wrong_long, gap_k17_literal, "17");
      wrong_long.push_back('}');
      auto wrong = reflect::json::ondemand::parse<gap_typed_t>(wrong_long);
      check(!wrong.has_value(), "typed wrong-type long field fails");
      if (!wrong) {
        check_eq(wrong.error().code, error_code::type_mismatch);
        check_eq(wrong.error().offset, wrong_long.find("\"bad\""));
        check_eq(wrong.error().message,
                 "field '" + std::string{gap_k65_literal} +
                     "': expected integer");
        check_eq(wrong.error().path,
                 "/" + std::string{gap_k65_literal});
      }
      auto missing_inner = reflect::json::ondemand::parse<gap_typed_t>(
          "{\"id\":1,\"name\":\"n\",\"nums\":[],\"attributes\":{},"
          "\"inner\":{\"value\":1},\"" +
          std::string{gap_k65_literal} + "\":65,\"" +
          std::string{gap_k17_literal} + "\":17}");
      check(!missing_inner.has_value(), "typed nested missing field fails");
      if (!missing_inner) {
        check_eq(missing_inner.error().code, error_code::missing_field);
        check_eq(missing_inner.error().message,
                 std::string{"field 'inner': missing field 'label'"});
        check_eq(missing_inner.error().path, std::string{"/inner/label"});
      }

      // Duplicate policy for struct fields and maps with escaped keys.
      const std::string duplicate_struct =
          "{\"id\":1,\"name\":\"first\",\"\\u006eame\":\"second\","
          "\"nums\":[],\"attributes\":{},\"inner\":{\"value\":1,"
          "\"label\":\"x\"},\"" +
          std::string(gap_k65_literal) + "\":65,\"" +
          std::string(gap_k17_literal) + "\":17}";
      const gap_typed_t last_struct =
          parse_typed<gap_typed_t>(duplicate_struct);
      check_eq(last_struct.name, std::string{"second"});
      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      const gap_typed_t first_struct =
          parse_typed<gap_typed_t>(duplicate_struct, first_options);
      check_eq(first_struct.name, std::string{"first"});
      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      auto reject_struct = reflect::json::ondemand::parse<gap_typed_t>(
          duplicate_struct, reject_options);
      check(!reject_struct.has_value(), "typed reject escaped duplicate");
      if (!reject_struct) {
        check_eq(reject_struct.error().code, error_code::duplicate_key);
        check_eq(reject_struct.error().offset,
                 duplicate_struct.rfind("\"\\u006eame\""));
        check_eq(reject_struct.error().message,
                 std::string{"duplicate object key"});
      }
      const std::string duplicate_map =
          "{\"a\":1,\"\\u0061\":2}";
      const auto last_map =
          parse_typed<std::map<std::string, int>>(duplicate_map);
      check_eq(last_map.at("a"), 2);
      const auto first_map =
          parse_typed<std::map<std::string, int>>(duplicate_map,
                                                  first_options);
      check_eq(first_map.at("a"), 1);
      expect_typed_error<std::map<std::string, int>>(
          duplicate_map, error_code::duplicate_key,
          duplicate_map.rfind("\"\\u0061\""), "duplicate object key",
          reject_options);
    }};

// @test ondemand.gap.noexcept_and_invalid_handles
[[maybe_unused]] static const registrar test_ondemand_gap_noexcept_invalid{
    "ondemand.gap.noexcept_and_invalid_handles", [] {
      static_assert(noexcept(std::declval<const document&>().root()));
      static_assert(noexcept(std::declval<const document&>().valid()));
      static_assert(
          noexcept(std::declval<const document&>()[std::string_view{}]));
      static_assert(noexcept(std::declval<const document&>().at(0)));
      static_assert(noexcept(std::declval<const document&>().at(
          std::string_view{})));
      static_assert(noexcept(std::declval<const document&>().find_field(
          std::string_view{})));
      static_assert(noexcept(std::declval<const document&>()
                                 .find_field_unordered(std::string_view{})));
      static_assert(noexcept(std::declval<const document&>().lookup()));
      static_assert(noexcept(std::declval<const document&>().get_array()));
      static_assert(noexcept(std::declval<const document&>().get_object()));
      static_assert(noexcept(std::declval<const value&>()
                                 [std::string_view{}]));
      static_assert(noexcept(std::declval<const value&>().at(0)));
      static_assert(noexcept(std::declval<const value&>().at(
          std::string_view{})));
      static_assert(noexcept(std::declval<const value&>().key_at(0)));
      static_assert(noexcept(std::declval<const value&>().size()));
      static_assert(noexcept(std::declval<const value&>().count_elements()));
      static_assert(noexcept(std::declval<const value&>().current_depth()));
      static_assert(noexcept(std::declval<const value&>().offset()));
      static_assert(noexcept(std::declval<const value&>().find_field(
          std::string_view{})));
      static_assert(noexcept(std::declval<const value&>().lookup()));
      static_assert(noexcept(std::declval<value&>().reset()));
      static_assert(noexcept(std::declval<const value&>().get_array()));
      static_assert(noexcept(std::declval<const value&>().get_object()));
      static_assert(noexcept(std::declval<const value&>().elements()));
      static_assert(noexcept(std::declval<const value&>().members()));
      static_assert(noexcept(std::declval<object_lookup&>().rewind()));
      static_assert(noexcept(std::declval<object_lookup&>().reset()));
      static_assert(noexcept(std::declval<object_lookup&>().find_field(
          std::string_view{})));
      static_assert(noexcept(std::declval<object_lookup&>()
                                 .find_field_unordered(std::string_view{})));
      static_assert(noexcept(std::declval<const object_lookup&>().position()));
      static_assert(noexcept(std::declval<const object_lookup&>().at_end()));
      static_assert(noexcept(std::declval<const document&>().rewind()));
      static_assert(!noexcept(std::declval<const value&>().get_string()));

      const document invalid_doc;
      check(!invalid_doc.valid(), "default document invalid");
      check(invalid_doc.empty(), "default document empty");
      check_eq(invalid_doc.size(), std::size_t{0});
      const value invalid_root = invalid_doc.root();
      check(!invalid_root.valid(), "default root invalid");
      check(invalid_root.failed(), "default root failed");
      check_eq(invalid_root.offset(), std::size_t{0});
      check(invalid_root.source().empty(), "default root empty source");
      check(invalid_root.current_location() == nullptr,
            "default root no location");
      check_eq(invalid_root.size(), std::size_t{0});
      check_eq(invalid_root.count_elements(), std::size_t{0});
      check(invalid_root.empty(), "default root empty arity");
      check_eq(invalid_root.raw(), std::string_view{});
      check_eq(invalid_root.to_debug_string(), std::string{"<invalid>"});
      check_eq(invalid_root.as_int64(), std::int64_t{0});
      check_eq(invalid_root.as_double(), 0.0);
      check_eq(invalid_root.as_bool(), false);
      check_eq(invalid_root.key_at(0), std::string_view{});
      check_eq(invalid_root.current_depth(), std::size_t{0});
      check(!invalid_root.find_field("x").has_value(),
            "default value find miss");
      check(!invalid_root.contains("x"), "default value contains false");
      check(!invalid_root[0].valid(), "default value index invalid");
      check(!invalid_root.at(0).valid(), "default value at invalid");
      check(!invalid_root.at("/x").valid(), "default pointer invalid");
      check_eq(invalid_root.elements().size(), std::size_t{0});
      check_eq(invalid_root.members().size(), std::size_t{0});
      check(!invalid_root.elements().at(0).valid(),
            "default array_view at invalid");
      for (const auto& member : invalid_root.members()) {
        (void)member;
        fail("default members must be empty");
      }
      const auto invalid_int = invalid_root.get_int64();
      check(!invalid_int.has_value(), "default value get_int64 fails");
      if (!invalid_int) {
        check_eq(invalid_int.error().code, error_code::type_mismatch);
        check_eq(invalid_int.error().message,
                 std::string{"expected integer"});
        check_eq(invalid_int.error().path, std::string{});
      }
      const auto invalid_string = invalid_root.get_string();
      check(!invalid_string.has_value(), "default value get_string fails");
      if (!invalid_string) {
        check_eq(invalid_string.error().message,
                 std::string{"expected string"});
      }
      const auto invalid_bool = invalid_root.get_bool();
      check(!invalid_bool.has_value(), "default value get_bool fails");
      if (!invalid_bool) {
        check_eq(invalid_bool.error().message,
                 std::string{"expected boolean"});
      }
      const auto invalid_array = invalid_root.get_array();
      check(!invalid_array.has_value(), "default value get_array fails");
      if (!invalid_array) {
        check_eq(invalid_array.error().code, error_code::type_mismatch);
        check_eq(invalid_array.error().message,
                 std::string{"expected array"});
      }
      const auto invalid_object = invalid_root.get_object();
      check(!invalid_object.has_value(), "default value get_object fails");
      if (!invalid_object) {
        check_eq(invalid_object.error().message,
                 std::string{"expected object"});
      }

      object_lookup invalid_lookup = invalid_doc.lookup();
      check(!invalid_lookup.valid(), "default lookup invalid");
      check(!invalid_lookup.is_object(), "default lookup not object");
      check_eq(invalid_lookup.size(), std::size_t{0});
      check_eq(invalid_lookup.position(), std::size_t{0});
      check(invalid_lookup.at_end(), "default lookup at end");
      const auto invalid_miss = invalid_lookup.find_field("x");
      check(!invalid_miss.has_value(), "default lookup miss");
      if (!invalid_miss) {
        check_eq(invalid_miss.error().code, error_code::type_mismatch);
        check_eq(invalid_miss.error().message,
                 std::string{"expected object"});
        check_eq(invalid_miss.error().offset, std::size_t{0});
      }
      const auto default_miss = object_lookup{}.find_field("x");
      check(!default_miss.has_value(), "empty lookup miss");
      if (!default_miss) {
        check_eq(default_miss.error().code, error_code::type_mismatch);
        check_eq(default_miss.error().message,
                 std::string{"expected object"});
      }
      invalid_lookup.rewind();
      invalid_lookup.reset();
      check_eq(invalid_lookup.position(), std::size_t{0});

      const owning_document invalid_owned;
      check(invalid_owned.empty(), "default owning empty");
      check_eq(invalid_owned.size(), std::size_t{0});
      check(!invalid_owned.root().valid(), "default owning root invalid");
      check(!invalid_owned.lookup().valid(), "default owning lookup invalid");
      check(!invalid_owned.at(0).valid(), "default owning at invalid");
      check(!invalid_owned["x"].valid(), "default owning key invalid");

      const document scalar_doc = parse_doc("42");
      const value scalar = scalar_doc.root();
      check(scalar.is_scalar(), "scalar is_scalar");
      check(!scalar.is_array(), "scalar is not array");
      check(!scalar.is_object(), "scalar is not object");
      const auto scalar_elements = scalar.elements();
      check_eq(scalar_elements.size(), std::size_t{0});
      check(!scalar_elements.at(0).valid(), "scalar elements at invalid");
      object_lookup scalar_lookup = scalar.lookup();
      check(!scalar_lookup.valid(), "scalar lookup invalid");
      const auto scalar_miss = scalar_lookup.find_field("x");
      check(!scalar_miss.has_value(), "scalar lookup miss");
      if (!scalar_miss) {
        check_eq(scalar_miss.error().code, error_code::type_mismatch);
        check_eq(scalar_miss.error().message,
                 std::string{"expected object"});
      }
      const auto scalar_as_array = scalar.get_array();
      check(!scalar_as_array.has_value(), "scalar get_array fails");
      if (!scalar_as_array) {
        check_eq(scalar_as_array.error().message,
                 std::string{"expected array"});
      }
      const document empty_obj_doc = parse_doc("{}");
      check(empty_obj_doc.root().empty(), "empty object root");
      check(empty_obj_doc.root().valid(), "empty object root valid handle");
      object_lookup empty_object = empty_obj_doc.lookup();
      check(empty_object.valid(), "empty object lookup valid");
      check(empty_object.at_end(), "empty object lookup at end");
      const auto empty_object_miss = empty_object.find_field("");
      check(!empty_object_miss.has_value(), "empty object miss");
      if (!empty_object_miss) {
        check_eq(empty_object_miss.error().code, error_code::missing_key);
        check_eq(empty_object_miss.error().message,
                 std::string{"missing key ''"});
        check_eq(empty_object_miss.error().offset, std::size_t{0});
      }
    }};

}  // namespace
