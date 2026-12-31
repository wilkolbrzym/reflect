#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

struct perf_address_t {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const perf_address_t&) {
  return std::tuple{
      reflect::engine::field{"city", &perf_address_t::city},
      reflect::engine::field{"zip", &perf_address_t::zip},
  };
}

struct perf_person_t {
  std::string name;
  int age = 0;
  double score = 0.0;
  bool active = false;
  std::vector<int> scores;
  std::optional<std::string> nickname;
  perf_address_t address;
};

auto reflect_fields(const perf_person_t&) {
  return std::tuple{
      reflect::engine::field{"name", &perf_person_t::name},
      reflect::engine::field{"age", &perf_person_t::age},
      reflect::engine::field{"score", &perf_person_t::score},
      reflect::engine::field{"active", &perf_person_t::active},
      reflect::engine::field{"scores", &perf_person_t::scores},
      reflect::engine::field{"nickname", &perf_person_t::nickname},
      reflect::engine::field{"address", &perf_person_t::address},
  };
}

struct perf_optional_t {
  std::optional<int> value;
  std::optional<std::string> label;
};

auto reflect_fields(const perf_optional_t&) {
  return std::tuple{
      reflect::engine::field{"value", &perf_optional_t::value},
      reflect::engine::field{"label", &perf_optional_t::label},
  };
}

template <class T>
T must_parse_dom(std::string_view input,
                 const parse_options& options = {}) {
  auto parsed = reflect::json::parse<T>(input, options);
  if (!parsed) {
    fail("expected DOM typed parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
T must_parse_ondemand(std::string_view input,
                      const parse_options& options = {}) {
  auto parsed = reflect::json::ondemand::parse<T>(input, options);
  if (!parsed) {
    fail("expected on-demand typed parse success for " + quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

struct perf_big_record_t {
  std::int64_t id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const perf_big_record_t&) {
  return std::tuple{
      reflect::engine::field{"id", &perf_big_record_t::id},
      reflect::engine::field{"name", &perf_big_record_t::name},
      reflect::engine::field{"active", &perf_big_record_t::active},
      reflect::engine::field{"score", &perf_big_record_t::score},
  };
}

struct perf_map_record_t {
  std::map<std::string, int> values;
  std::string name;
  std::optional<int> limit;
};

auto reflect_fields(const perf_map_record_t&) {
  return std::tuple{
      reflect::engine::field{"values", &perf_map_record_t::values},
      reflect::engine::field{"name", &perf_map_record_t::name},
      reflect::engine::field{"limit", &perf_map_record_t::limit},
  };
}

struct perf_inherited_base_t {
  int base_value = 0;
  std::string base_label;
};

auto reflect_fields(const perf_inherited_base_t&) {
  return std::tuple{
      reflect::engine::field{"base_value", &perf_inherited_base_t::base_value},
      reflect::engine::field{"base_label", &perf_inherited_base_t::base_label},
  };
}

struct perf_inherited_t : perf_inherited_base_t {
  std::vector<int> items;
  bool enabled = false;
};

auto reflect_fields(const perf_inherited_t&) {
  return std::tuple{
      reflect::engine::field{"items", &perf_inherited_t::items},
      reflect::engine::field{"enabled", &perf_inherited_t::enabled},
  };
}

auto reflect_bases(const perf_inherited_t&) {
  return std::tuple{reflect::engine::base<perf_inherited_base_t>{}};
}

struct perf_wide_collision_t {
  int f0 = 0;
  int f1 = 0;
  int f2 = 0;
  int f3 = 0;
  int f4 = 0;
  int f5 = 0;
  int f6 = 0;
  int f7 = 0;
  int f8 = 0;
  int f9 = 0;
  int f10 = 0;
  int f11 = 0;
  int f12 = 0;
  int f13 = 0;
  int f14 = 0;
  int f15 = 0;
};

auto reflect_fields(const perf_wide_collision_t&) {
  return std::tuple{
      reflect::engine::field{"a0", &perf_wide_collision_t::f0},
      reflect::engine::field{"a1", &perf_wide_collision_t::f1},
      reflect::engine::field{"a2", &perf_wide_collision_t::f2},
      reflect::engine::field{"a3", &perf_wide_collision_t::f3},
      reflect::engine::field{"a4", &perf_wide_collision_t::f4},
      reflect::engine::field{"a5", &perf_wide_collision_t::f5},
      reflect::engine::field{"a6", &perf_wide_collision_t::f6},
      reflect::engine::field{"a7", &perf_wide_collision_t::f7},
      reflect::engine::field{"a8", &perf_wide_collision_t::f8},
      reflect::engine::field{"a9", &perf_wide_collision_t::f9},
      reflect::engine::field{"a10", &perf_wide_collision_t::f10},
      reflect::engine::field{"a11", &perf_wide_collision_t::f11},
      reflect::engine::field{"a12", &perf_wide_collision_t::f12},
      reflect::engine::field{"a13", &perf_wide_collision_t::f13},
      reflect::engine::field{"a14", &perf_wide_collision_t::f14},
      reflect::engine::field{"a15", &perf_wide_collision_t::f15},
  };
}

struct perf_empty_collision_t {
  int empty = 0;
  int aa = 0;
  int ab = 0;
};

auto reflect_fields(const perf_empty_collision_t&) {
  return std::tuple{
      reflect::engine::field{"", &perf_empty_collision_t::empty},
      reflect::engine::field{"aa", &perf_empty_collision_t::aa},
      reflect::engine::field{"ab", &perf_empty_collision_t::ab},
  };
}

std::string perf_dynamic_name = "alpha";

struct perf_dynamic_name_t {
  std::string key_storage;
  int value = 0;

  perf_dynamic_name_t() : key_storage(perf_dynamic_name) {}
};

auto reflect_fields(const perf_dynamic_name_t& input) {
  return std::tuple{
      reflect::engine::field{std::string_view{input.key_storage},
                               &perf_dynamic_name_t::value},
  };
}

std::string perf_dynamic_collision_a = "aa";
std::string perf_dynamic_collision_b = "ab";

struct perf_dynamic_collision_t {
  std::string name_a;
  std::string name_b;
  int first = 0;
  int second = 0;

  perf_dynamic_collision_t()
      : name_a(perf_dynamic_collision_a),
        name_b(perf_dynamic_collision_b) {}
};

auto reflect_fields(const perf_dynamic_collision_t& input) {
  return std::tuple{
      reflect::engine::field{std::string_view{input.name_a},
                               &perf_dynamic_collision_t::first},
      reflect::engine::field{std::string_view{input.name_b},
                               &perf_dynamic_collision_t::second},
  };
}

struct error_fingerprint {
  std::size_t offset = 0;
  error_code code = error_code::syntax;
  std::string message;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string path;
};

error_fingerprint fingerprint(const error& value) {
  return error_fingerprint{value.offset, value.code, value.message,
                           value.line, value.column, value.path};
}

void expect_same_error(const error_fingerprint& actual,
                       const error_fingerprint& expected,
                       std::string_view input) {
  if (actual.offset != expected.offset || actual.code != expected.code ||
      actual.message != expected.message || actual.line != expected.line ||
      actual.column != expected.column || actual.path != expected.path) {
    fail("error mismatch for " + quote(input) + ": got " +
         actual.message + " offset " + std::to_string(actual.offset) +
         " path " + actual.path + " expected " + expected.message +
         " offset " + std::to_string(expected.offset) + " path " +
         expected.path);
  }
}

void check_person_equal(const perf_person_t& left,
                        const perf_person_t& right) {
  check_eq(left.name, right.name);
  check_eq(left.age, right.age);
  check_eq(std::bit_cast<std::uint64_t>(left.score),
           std::bit_cast<std::uint64_t>(right.score));
  check_eq(left.active, right.active);
  check_eq(left.scores, right.scores);
  check_eq(left.nickname, right.nickname);
  check_eq(left.address.city, right.address.city);
  check_eq(left.address.zip, right.address.zip);
}

// @test perf_typed.wide_collision_metadata
[[maybe_unused]] static const registrar test_perf_typed_wide_collision_metadata{
    "perf_typed.wide_collision_metadata", [] {
      std::string input = "{";
      std::string expected = "{";
      for (int i = 15; i >= 0; --i) {
        if (i != 15) {
          input.push_back(',');
        }
        if (i == 1) {
          input += "\"a\\u0031\":";  // decodes to a1
        } else {
          input += "\"a" + std::to_string(i) + "\":";
        }
        input += std::to_string(i);
      }
      input.push_back('}');
      for (int i = 0; i < 16; ++i) {
        if (i != 0) {
          expected.push_back(',');
        }
        expected += "\"a" + std::to_string(i) + "\":";
        expected += std::to_string(i);
      }
      expected.push_back('}');

      auto dom = reflect::json::parse<perf_wide_collision_t>(input);
      auto od = reflect::json::ondemand::parse<perf_wide_collision_t>(input);
      auto dom_doc = reflect::json::parse(input);
      auto od_doc = reflect::json::ondemand::parse(input);
      check(dom.has_value(), "wide collision DOM parse");
      check(od.has_value(), "wide collision on-demand parse");
      check(dom_doc.has_value(), "wide collision DOM document");
      check(od_doc.has_value(), "wide collision on-demand document");
      if (!dom || !od || !dom_doc || !od_doc) {
        return;
      }
      check_eq(reflect::json::stringify(*dom), expected);
      check_eq(reflect::json::stringify(*od), expected);
      check_eq((*dom).f0, 0);
      check_eq((*dom).f1, 1);
      check_eq((*dom).f7, 7);
      check_eq((*dom).f15, 15);
      check_eq((*od).f0, 0);
      check_eq((*od).f1, 1);
      check_eq((*od).f7, 7);
      check_eq((*od).f15, 15);
      auto from_doc = reflect::engine::from_document<perf_wide_collision_t>(
          *dom_doc);
      auto from_val = reflect::engine::from_value<perf_wide_collision_t>(
          dom_doc->root());
      auto from_od = od_doc->root().template get<perf_wide_collision_t>();
      check(from_doc.has_value(), "wide collision from_document");
      check(from_val.has_value(), "wide collision from_value");
      check(from_od.has_value(), "wide collision tape get");
      if (from_doc) {
        check_eq(reflect::json::stringify(*from_doc), expected);
      }
      if (from_val) {
        check_eq(reflect::json::stringify(*from_val), expected);
      }
      if (from_od) {
        check_eq(reflect::json::stringify(*from_od), expected);
      }

      const std::string duplicate = input.substr(0, input.size() - 1) +
                                    ",\"a7\":117}";
      auto dup_dom = reflect::json::parse<perf_wide_collision_t>(duplicate);
      auto dup_od =
          reflect::json::ondemand::parse<perf_wide_collision_t>(duplicate);
      check(dup_dom.has_value() && dup_dom->f7 == 117,
            "wide duplicate last wins DOM");
      check(dup_od.has_value() && dup_od->f7 == 117,
            "wide duplicate last wins on-demand");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_dom =
          reflect::json::parse<perf_wide_collision_t>(duplicate, first);
      auto first_od =
          reflect::json::ondemand::parse<perf_wide_collision_t>(duplicate,
                                                                first);
      check(first_dom.has_value() && first_dom->f7 == 7,
            "wide duplicate first wins DOM");
      check(first_od.has_value() && first_od->f7 == 7,
            "wide duplicate first wins on-demand");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto reject_dom =
          reflect::json::parse<perf_wide_collision_t>(duplicate, reject);
      auto reject_od =
          reflect::json::ondemand::parse<perf_wide_collision_t>(duplicate,
                                                                reject);
      auto reject_dom_doc = reflect::json::parse(duplicate, reject);
      auto reject_od_doc = reflect::json::ondemand::parse(duplicate, reject);
      check(!reject_dom.has_value() && !reject_od.has_value(),
            "wide duplicate reject fails");
      check(!reject_dom_doc.has_value() && !reject_od_doc.has_value(),
            "wide duplicate reject document fails");
      if (!reject_dom && reject_dom_doc) {
        expect_same_error(fingerprint(reject_dom.error()),
                          fingerprint(reject_dom_doc.error()), duplicate);
      }
      if (!reject_od && reject_od_doc) {
        expect_same_error(fingerprint(reject_od.error()),
                          fingerprint(reject_od_doc.error()), duplicate);
      }
      if (!reject_dom && !reject_od) {
        check_eq(reject_od.error().code, reject_dom.error().code);
        check_eq(reject_od.error().message, reject_dom.error().message);
        check_eq(reject_od.error().path, reject_dom.error().path);
      }

      const std::string missing_input = [] {
        std::string text = "{";
        for (int i = 1; i < 16; ++i) {
          if (i != 1) {
            text.push_back(',');
          }
          text += "\"a" + std::to_string(i) + "\":" + std::to_string(i);
        }
        text.push_back('}');
        return text;
      }();
      auto missing_dom =
          reflect::json::parse<perf_wide_collision_t>(missing_input);
      auto missing_od =
          reflect::json::ondemand::parse<perf_wide_collision_t>(
              missing_input);
      auto missing_dom_doc = reflect::json::parse(missing_input);
      auto missing_od_doc = reflect::json::ondemand::parse(missing_input);
      check(!missing_dom.has_value(), "wide missing field DOM fails");
      check(!missing_od.has_value(), "wide missing field on-demand fails");
      if (missing_dom_doc && missing_od_doc) {
        auto legacy_dom =
            reflect::engine::from_document<perf_wide_collision_t>(
                *missing_dom_doc);
        auto legacy_od =
            missing_od_doc->root().template get<perf_wide_collision_t>();
        check(!legacy_dom.has_value(), "wide missing field legacy DOM fails");
        check(!legacy_od.has_value(),
              "wide missing field legacy on-demand fails");
        if (!missing_dom && !legacy_dom) {
          expect_same_error(fingerprint(missing_dom.error()),
                            fingerprint(legacy_dom.error()), missing_input);
        }
        if (!missing_od && !legacy_od) {
          expect_same_error(fingerprint(missing_od.error()),
                            fingerprint(legacy_od.error()), missing_input);
        }
      }
      if (!missing_dom && !missing_od) {
        check_eq(missing_dom.error().code, error_code::missing_field);
        check_eq(missing_dom.error().message,
                 std::string{"missing field 'a0'"});
        check_eq(missing_dom.error().path, std::string{"/a0"});
        check_eq(missing_od.error().code, missing_dom.error().code);
        check_eq(missing_od.error().message, missing_dom.error().message);
        check_eq(missing_od.error().path, missing_dom.error().path);
      }

      const std::string wrong_type = [] {
        std::string text = "{";
        for (int i = 0; i < 16; ++i) {
          if (i != 0) {
            text.push_back(',');
          }
          text += "\"a" + std::to_string(i) + "\":";
          if (i == 9) {
            text += "\"bad\"";
          } else {
            text += std::to_string(i);
          }
        }
        text.push_back('}');
        return text;
      }();
      auto bad_dom =
          reflect::json::parse<perf_wide_collision_t>(wrong_type);
      auto bad_od =
          reflect::json::ondemand::parse<perf_wide_collision_t>(wrong_type);
      auto bad_dom_doc = reflect::json::parse(wrong_type);
      auto bad_od_doc = reflect::json::ondemand::parse(wrong_type);
      check(!bad_dom.has_value(), "wide wrong type DOM fails");
      check(!bad_od.has_value(), "wide wrong type on-demand fails");
      if (bad_dom_doc && bad_od_doc) {
        auto legacy_dom =
            reflect::engine::from_document<perf_wide_collision_t>(
                *bad_dom_doc);
        auto legacy_od =
            bad_od_doc->root().template get<perf_wide_collision_t>();
        if (!bad_dom && !legacy_dom) {
          expect_same_error(fingerprint(bad_dom.error()),
                            fingerprint(legacy_dom.error()), wrong_type);
        }
        if (!bad_od && !legacy_od) {
          expect_same_error(fingerprint(bad_od.error()),
                            fingerprint(legacy_od.error()), wrong_type);
        }
      }
      if (!bad_dom && !bad_od) {
        check_eq(bad_dom.error().code, error_code::type_mismatch);
        check_eq(bad_dom.error().message,
                 std::string{"field 'a9': expected integer"});
        check_eq(bad_dom.error().path, std::string{"/a9"});
        check_eq(bad_od.error().code, bad_dom.error().code);
        check_eq(bad_od.error().message, bad_dom.error().message);
        check_eq(bad_od.error().path, bad_dom.error().path);
      }
    }};

// @test perf_typed.empty_and_dynamic_metadata
[[maybe_unused]] static const registrar
    test_perf_typed_empty_and_dynamic_metadata{
        "perf_typed.empty_and_dynamic_metadata", [] {
          const std::string empty_input =
              R"({"ab":3,"":1,"aa":2,"a\u0061":22})";
          auto empty_dom =
              reflect::json::parse<perf_empty_collision_t>(empty_input);
          auto empty_od =
              reflect::json::ondemand::parse<perf_empty_collision_t>(
                  empty_input);
          auto empty_dom_doc = reflect::json::parse(empty_input);
          auto empty_od_doc = reflect::json::ondemand::parse(empty_input);
          check(empty_dom.has_value(), "empty name DOM parse");
          check(empty_od.has_value(), "empty name on-demand parse");
          if (empty_dom) {
            check_eq(empty_dom->empty, 1);
            check_eq(empty_dom->aa, 22);
            check_eq(empty_dom->ab, 3);
          }
          if (empty_od) {
            check_eq(empty_od->empty, 1);
            check_eq(empty_od->aa, 22);
            check_eq(empty_od->ab, 3);
          }
          if (empty_dom_doc && empty_od_doc) {
            auto legacy_dom =
                reflect::engine::from_document<perf_empty_collision_t>(
                    *empty_dom_doc);
            auto legacy_od =
                empty_od_doc->root().template get<perf_empty_collision_t>();
            check(legacy_dom.has_value(), "empty name legacy DOM");
            check(legacy_od.has_value(), "empty name legacy on-demand");
          }
          parse_options first;
          first.duplicates = duplicate_keys::first_wins;
          auto first_dom =
              reflect::json::parse<perf_empty_collision_t>(empty_input,
                                                           first);
          auto first_od =
              reflect::json::ondemand::parse<perf_empty_collision_t>(
                  empty_input, first);
          check(first_dom.has_value() && first_dom->aa == 2,
                "empty name duplicate first wins DOM");
          check(first_od.has_value() && first_od->aa == 2,
                "empty name duplicate first wins on-demand");
          parse_options reject;
          reject.duplicates = duplicate_keys::reject;
          auto reject_dom =
              reflect::json::parse<perf_empty_collision_t>(empty_input,
                                                           reject);
          auto reject_od =
              reflect::json::ondemand::parse<perf_empty_collision_t>(
                  empty_input, reject);
          check(!reject_dom.has_value() && !reject_od.has_value(),
                "empty name duplicate reject fails");
          const std::string missing_empty = R"({"aa":2,"ab":3})";
          auto missing_dom =
              reflect::json::parse<perf_empty_collision_t>(missing_empty);
          auto missing_od =
              reflect::json::ondemand::parse<perf_empty_collision_t>(
                  missing_empty);
          check(!missing_dom.has_value() && !missing_od.has_value(),
                "missing empty name fails");
          if (!missing_dom && !missing_od) {
            check_eq(missing_dom.error().code, error_code::missing_field);
            check_eq(missing_dom.error().message,
                     std::string{"missing field ''"});
            check_eq(missing_dom.error().path, std::string{"/"});
            check_eq(missing_od.error().code, missing_dom.error().code);
            check_eq(missing_od.error().message, missing_dom.error().message);
            check_eq(missing_od.error().path, missing_dom.error().path);
          }

          perf_dynamic_name = "alpha";
          auto alpha_dom =
              reflect::json::parse<perf_dynamic_name_t>(R"({"alpha":1})");
          auto alpha_od =
              reflect::json::ondemand::parse<perf_dynamic_name_t>(
                  R"({"alpha":1})");
          check(alpha_dom.has_value() && alpha_dom->value == 1,
                "dynamic alpha DOM");
          check(alpha_od.has_value() && alpha_od->value == 1,
                "dynamic alpha on-demand");
          perf_dynamic_name = "beta";
          auto beta_dom =
              reflect::json::parse<perf_dynamic_name_t>(R"({"beta":2})");
          auto beta_od =
              reflect::json::ondemand::parse<perf_dynamic_name_t>(
                  R"({"beta":2})");
          check(beta_dom.has_value() && beta_dom->value == 2,
                "dynamic beta DOM");
          check(beta_od.has_value() && beta_od->value == 2,
                "dynamic beta on-demand");
          perf_dynamic_name = "";
          auto empty_name_dom =
              reflect::json::parse<perf_dynamic_name_t>(R"({"":3})");
          auto empty_name_od =
              reflect::json::ondemand::parse<perf_dynamic_name_t>(
                  R"({"":3})");
          auto empty_name_doc = reflect::json::parse(R"({"":4})");
          auto empty_name_od_doc = reflect::json::ondemand::parse(
              R"({"":5})");
          check(empty_name_dom.has_value() && empty_name_dom->value == 3,
                "dynamic empty name DOM");
          check(empty_name_od.has_value() && empty_name_od->value == 3,
                "dynamic empty name on-demand");
          if (empty_name_doc) {
            auto legacy =
                reflect::engine::from_document<perf_dynamic_name_t>(
                    *empty_name_doc);
            check(legacy.has_value() && legacy->value == 4,
                  "dynamic empty name legacy DOM");
          }
          if (empty_name_od_doc) {
            auto legacy =
                empty_name_od_doc->root()
                    .template get<perf_dynamic_name_t>();
            check(legacy.has_value() && legacy->value == 5,
                  "dynamic empty name legacy tape");
          }
          perf_dynamic_name = "alpha";

          perf_dynamic_collision_a = "aa";
          perf_dynamic_collision_b = "ab";
          auto collision_dom =
              reflect::json::parse<perf_dynamic_collision_t>(
                  R"({"aa":1,"ab":2})");
          auto collision_od =
              reflect::json::ondemand::parse<perf_dynamic_collision_t>(
                  R"({"aa":1,"ab":2})");
          check(collision_dom.has_value() && collision_dom->first == 1 &&
                    collision_dom->second == 2,
                "dynamic collision DOM");
          check(collision_od.has_value() && collision_od->first == 1 &&
                    collision_od->second == 2,
                "dynamic collision on-demand");
          perf_dynamic_collision_a = "ac";
          perf_dynamic_collision_b = "ad";
          auto changed_dom =
              reflect::json::parse<perf_dynamic_collision_t>(
                  R"({"ad":4,"ac":3})");
          auto changed_od =
              reflect::json::ondemand::parse<perf_dynamic_collision_t>(
                  R"({"ad":4,"ac":3})");
          check(changed_dom.has_value() && changed_dom->first == 3 &&
                    changed_dom->second == 4,
                "dynamic collision changed DOM");
          check(changed_od.has_value() && changed_od->first == 3 &&
                    changed_od->second == 4,
                "dynamic collision changed on-demand");
          perf_dynamic_collision_a = "ac";
          perf_dynamic_collision_b = "";
          auto changed_empty_dom =
              reflect::json::parse<perf_dynamic_collision_t>(
                  R"({"":5,"ac":6})");
          auto changed_empty_od =
              reflect::json::ondemand::parse<perf_dynamic_collision_t>(
                  R"({"":5,"ac":6})");
          check(changed_empty_dom.has_value() &&
                    changed_empty_dom->first == 6 &&
                    changed_empty_dom->second == 5,
                "dynamic collision empty name DOM");
          check(changed_empty_od.has_value() &&
                    changed_empty_od->first == 6 &&
                    changed_empty_od->second == 5,
                "dynamic collision empty name on-demand");
          perf_dynamic_collision_a = "aa";
          perf_dynamic_collision_b = "ab";
        }};

// @test perf_typed.single_pass_keys
[[maybe_unused]] static const registrar test_perf_typed_single_pass_keys{
    "perf_typed.single_pass_keys", [] {
      const std::string escaped =
          R"json({"c\u0069ty":"Krakow","z\u0069p":42})json";
      const perf_address_t dom = must_parse_dom<perf_address_t>(escaped);
      check_eq(dom.city, std::string{"Krakow"});
      check_eq(dom.zip, 42);
      const perf_address_t od =
          must_parse_ondemand<perf_address_t>(escaped);
      check_eq(od.city, std::string{"Krakow"});
      check_eq(od.zip, 42);

      auto dom_doc = reflect::json::parse(escaped);
      check(dom_doc.has_value(), "untyped DOM parse");
      if (dom_doc) {
        auto extracted = reflect::engine::from_document<perf_address_t>(
            *dom_doc);
        check(extracted.has_value(), "from_document escaped keys");
        if (extracted) {
          check_eq(extracted->city, std::string{"Krakow"});
          check_eq(extracted->zip, 42);
        }
      }
      auto od_doc = reflect::json::ondemand::parse(escaped);
      check(od_doc.has_value(), "untyped on-demand parse");
      if (od_doc) {
        auto extracted = od_doc->root().template get<perf_address_t>();
        check(extracted.has_value(), "on-demand get escaped keys");
        if (extracted) {
          check_eq(extracted->city, std::string{"Krakow"});
          check_eq(extracted->zip, 42);
        }
      }

      const char* const reversed =
          R"json({"zip":7,"city":"Lodz","extra":[1,2,3],"flag":true})json";
      const perf_address_t dom_rev = must_parse_dom<perf_address_t>(reversed);
      check_eq(dom_rev.city, std::string{"Lodz"});
      check_eq(dom_rev.zip, 7);
      const perf_address_t od_rev =
          must_parse_ondemand<perf_address_t>(reversed);
      check_eq(od_rev.city, std::string{"Lodz"});
      check_eq(od_rev.zip, 7);

      const std::string unicode =
          "{\"city\":\"\xC3\x85rhus\",\"zip\":1}";
      const perf_address_t uni_dom = must_parse_dom<perf_address_t>(unicode);
      check_eq(uni_dom.city, std::string{"\xC3\x85rhus"});
      const perf_address_t uni_od =
          must_parse_ondemand<perf_address_t>(unicode);
      check_eq(uni_od.city, std::string{"\xC3\x85rhus"});
    }};

// @test perf_typed.duplicate_policies
[[maybe_unused]] static const registrar test_perf_typed_duplicate_policies{
    "perf_typed.duplicate_policies", [] {
      const std::string dup_city =
          R"json({"city":"A","zip":1,"city":"B"})json";
      const perf_address_t last_dom =
          must_parse_dom<perf_address_t>(dup_city);
      check_eq(last_dom.city, std::string{"B"});
      const perf_address_t last_od =
          must_parse_ondemand<perf_address_t>(dup_city);
      check_eq(last_od.city, std::string{"B"});

      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      const perf_address_t first_dom =
          must_parse_dom<perf_address_t>(dup_city, first);
      check_eq(first_dom.city, std::string{"A"});
      const perf_address_t first_od =
          must_parse_ondemand<perf_address_t>(dup_city, first);
      check_eq(first_od.city, std::string{"A"});

      auto od_doc = reflect::json::ondemand::parse(dup_city, first);
      check(od_doc.has_value(), "on-demand first_wins document parse");
      if (od_doc) {
        check_eq(od_doc->duplicate_policy(), duplicate_keys::first_wins);
        auto extracted = od_doc->root().template get<perf_address_t>();
        check(extracted.has_value(), "on-demand first_wins get");
        if (extracted) {
          check_eq(extracted->city, std::string{"A"});
        }
      }
      auto dom_doc = reflect::json::parse(dup_city, first);
      check(dom_doc.has_value(), "DOM first_wins document parse");
      if (dom_doc) {
        auto extracted =
            reflect::engine::from_document<perf_address_t>(*dom_doc);
        check(extracted.has_value(), "from_document first_wins");
        if (extracted) {
          check_eq(extracted->city, std::string{"A"});
        }
      }

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto dom_reject = reflect::json::parse<perf_address_t>(dup_city, reject);
      check(!dom_reject.has_value(), "DOM reject duplicate");
      if (!dom_reject) {
        check_eq(dom_reject.error().code, error_code::duplicate_key);
      }
      auto od_reject =
          reflect::json::ondemand::parse<perf_address_t>(dup_city, reject);
      check(!od_reject.has_value(), "on-demand reject duplicate");
      if (!od_reject) {
        check_eq(od_reject.error().code, error_code::duplicate_key);
      }

      const std::string escaped_dup =
          R"json({"city":"X","\u0063ity":"Y","zip":2})json";
      const perf_address_t esc_last =
          must_parse_dom<perf_address_t>(escaped_dup);
      check_eq(esc_last.city, std::string{"Y"});
      const perf_address_t esc_last_od =
          must_parse_ondemand<perf_address_t>(escaped_dup);
      check_eq(esc_last_od.city, std::string{"Y"});
      const perf_address_t esc_first_dom =
          must_parse_dom<perf_address_t>(escaped_dup, first);
      const perf_address_t esc_first_od =
          must_parse_ondemand<perf_address_t>(escaped_dup, first);
      check_eq(esc_first_dom.city, std::string{"X"});
      check_eq(esc_first_od.city, std::string{"X"});
      auto rejected_escaped =
          reflect::json::parse<perf_address_t>(escaped_dup, reject);
      check(!rejected_escaped.has_value(), "escaped duplicate rejected DOM");
      if (!rejected_escaped) {
        check_eq(rejected_escaped.error().code, error_code::duplicate_key);
      }
      auto rejected_escaped_od =
          reflect::json::ondemand::parse<perf_address_t>(escaped_dup, reject);
      check(!rejected_escaped_od.has_value(),
            "escaped duplicate rejected on-demand");
      if (!rejected_escaped_od) {
        check_eq(rejected_escaped_od.error().code, error_code::duplicate_key);
      }
    }};

// @test perf_typed.optional_missing_null
[[maybe_unused]] static const registrar test_perf_typed_optional_missing_null{
    "perf_typed.optional_missing_null", [] {
      const perf_optional_t empty_dom =
          must_parse_dom<perf_optional_t>("{}");
      check(!empty_dom.value.has_value(), "missing optional value");
      check(!empty_dom.label.has_value(), "missing optional label");
      const perf_optional_t empty_od =
          must_parse_ondemand<perf_optional_t>("{}");
      check(!empty_od.value.has_value(), "missing optional value od");
      check(!empty_od.label.has_value(), "missing optional label od");

      const perf_optional_t nulls_dom =
          must_parse_dom<perf_optional_t>(
              R"json({"value":null,"label":null})json");
      check(!nulls_dom.value.has_value(), "null optional value");
      check(!nulls_dom.label.has_value(), "null optional label");
      const perf_optional_t nulls_od =
          must_parse_ondemand<perf_optional_t>(
              R"json({"value":null,"label":null})json");
      check(!nulls_od.value.has_value(), "null optional value od");
      check(!nulls_od.label.has_value(), "null optional label od");

      const perf_optional_t some_dom =
          must_parse_dom<perf_optional_t>(
              R"json({"value":-5,"label":"ok"})json");
      check_eq(*some_dom.value, -5);
      check_eq(*some_dom.label, std::string{"ok"});
      const perf_optional_t some_od =
          must_parse_ondemand<perf_optional_t>(
              R"json({"value":-5,"label":"ok"})json");
      check_eq(*some_od.value, -5);
      check_eq(*some_od.label, std::string{"ok"});

      const std::string missing_zip = R"json({"city":"X"})json";
      auto dom_err = reflect::json::parse<perf_address_t>(missing_zip);
      check(!dom_err.has_value(), "DOM missing field fails");
      if (!dom_err) {
        check_eq(dom_err.error().code, error_code::missing_field);
        check_eq(dom_err.error().message, std::string{"missing field 'zip'"});
        check_eq(dom_err.error().offset, std::size_t{0});
        check_eq(dom_err.error().path, std::string{"/zip"});
      }
      auto od_err = reflect::json::ondemand::parse<perf_address_t>(
          missing_zip);
      check(!od_err.has_value(), "on-demand missing field fails");
      if (!od_err) {
        check_eq(od_err.error().code, error_code::missing_field);
        check_eq(od_err.error().message,
                 std::string{"missing field 'zip'"});
        check_eq(od_err.error().offset, std::size_t{0});
        check_eq(od_err.error().path, std::string{"/zip"});
      }
    }};

// @test perf_typed.nested_errors_and_paths
[[maybe_unused]] static const registrar test_perf_typed_nested_errors_and_paths{
    "perf_typed.nested_errors_and_paths", [] {
      const std::string missing_zip =
          R"json({"name":"A","age":1,"score":1.5,"active":true,)json"
          R"json("scores":[],"address":{"city":"X"}})json";
      auto dom_missing = reflect::json::parse<perf_person_t>(missing_zip);
      auto od_missing = reflect::json::ondemand::parse<perf_person_t>(
          missing_zip);
      check(!dom_missing.has_value(), "DOM nested missing fails");
      check(!od_missing.has_value(), "on-demand nested missing fails");
      if (!dom_missing && !od_missing) {
        check_eq(dom_missing.error().message,
                 std::string{"field 'address': missing field 'zip'"});
        check_eq(od_missing.error().message,
                 std::string{"field 'address': missing field 'zip'"});
        check_eq(dom_missing.error().path, std::string{"/address/zip"});
        check_eq(od_missing.error().path, std::string{"/address/zip"});
        check_eq(dom_missing.error().offset, std::size_t{0});
        check_eq(od_missing.error().offset, missing_zip.find("{\"city\""));
      }

      const std::string bad_zip = R"json({"city":"X","zip":"bad"})json";
      auto dom_bad = reflect::json::parse<perf_address_t>(bad_zip);
      auto od_bad = reflect::json::ondemand::parse<perf_address_t>(bad_zip);
      check(!dom_bad.has_value(), "DOM bad zip fails");
      check(!od_bad.has_value(), "on-demand bad zip fails");
      if (!dom_bad && !od_bad) {
        check_eq(dom_bad.error().message,
                 std::string{"field 'zip': expected integer"});
        check_eq(od_bad.error().message,
                 std::string{"field 'zip': expected integer"});
        check_eq(dom_bad.error().path, std::string{"/zip"});
        check_eq(od_bad.error().path, std::string{"/zip"});
        check_eq(dom_bad.error().offset, std::size_t{0});
        check_eq(od_bad.error().offset, bad_zip.find("\"bad\""));
      }

      const std::string vector_bad =
          R"json([{"city":"A","zip":1},{"city":"B","zip":"x"}])json";
      auto dom_vec =
          reflect::json::parse<std::vector<perf_address_t>>(vector_bad);
      auto od_vec =
          reflect::json::ondemand::parse<std::vector<perf_address_t>>(
              vector_bad);
      check(!dom_vec.has_value(), "DOM vector element error");
      check(!od_vec.has_value(), "on-demand vector element error");
      if (!dom_vec && !od_vec) {
        check_eq(dom_vec.error().message,
                 std::string{"field 'zip': expected integer"});
        check_eq(od_vec.error().message,
                 std::string{"field 'zip': expected integer"});
        check_eq(dom_vec.error().path, std::string{"/1/zip"});
        check_eq(od_vec.error().path, std::string{"/1/zip"});
        check_eq(dom_vec.error().offset, std::size_t{0});
        check_eq(od_vec.error().offset, vector_bad.find("\"x\""));
      }

      const std::string nested_person =
          R"json({"name":"A","age":1,"score":1e400,"active":true,)json"
          R"json("scores":[],"address":{"city":"X","zip":2}})json";
      auto dom_range = reflect::json::parse<perf_person_t>(nested_person);
      auto od_range =
          reflect::json::ondemand::parse<perf_person_t>(nested_person);
      check(!dom_range.has_value(), "DOM number range error");
      check(!od_range.has_value(), "on-demand number range error");
      if (!dom_range && !od_range) {
        check_eq(dom_range.error().code, error_code::number_out_of_range);
        check_eq(dom_range.error().message,
                 std::string{"number out of range"});
        check_eq(dom_range.error().path, std::string{});
        check_eq(dom_range.error().offset, nested_person.find("1e400"));
        check_eq(od_range.error().code, error_code::number_out_of_range);
        check_eq(od_range.error().message,
                 std::string{"field 'score': number out of range"});
        check_eq(od_range.error().path, std::string{"/score"});
        check_eq(od_range.error().offset, nested_person.find("1e400"));
      }
    }};

// @test perf_typed.fast_double_differential
[[maybe_unused]] static const registrar test_perf_typed_fast_double_differential{
    "perf_typed.fast_double_differential", [] {
      const std::vector<std::string> corpus{
          "0", "-0", "0.0", "-0.0", "42", "-42", "98.5", "45.67",
          "0.00123", "1.25e2", "-1.25e2", "1e-22", "1.5e22",
          "999999999999999", "999999999999999e22", "123456789012345",
          "1234567890123456", "12345678901234567", "0.1", "0.3",
          "3.141592653589793", "2.718281828459045", "9007199254740993",
          "123456789012345.5", "0.0000000000000000001",
          "0.00000000000000000001", "-5e-324", "2.2250738585072014e-308",
          "1e-300", "1.7976931348623157e308"};
      for (const std::string& lexeme : corpus) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            lexeme.data(), lexeme.data() + lexeme.size(), expected,
            std::chars_format::general);
        if (ec != std::errc{} || ptr != lexeme.data() + lexeme.size()) {
          continue;
        }
        const auto dom = reflect::json::parse<double>(lexeme);
        const auto od = reflect::json::ondemand::parse<double>(lexeme);
        check(dom.has_value(), "DOM fast double parse: " + lexeme);
        check(od.has_value(), "on-demand fast double parse: " + lexeme);
        if (dom) {
          check_eq(std::bit_cast<std::uint64_t>(*dom),
                   std::bit_cast<std::uint64_t>(expected));
        }
        if (od) {
          check_eq(std::bit_cast<std::uint64_t>(*od),
                   std::bit_cast<std::uint64_t>(expected));
        }
        auto od_doc = reflect::json::ondemand::parse(lexeme);
        check(od_doc.has_value(), "on-demand untyped parse: " + lexeme);
        if (od_doc) {
          check_eq(std::bit_cast<std::uint64_t>(od_doc->root().as_double()),
                   std::bit_cast<std::uint64_t>(expected));
        }
      }

      auto overflow_dom = reflect::json::parse<double>("1e400");
      auto overflow_od = reflect::json::ondemand::parse<double>("1e400");
      check(!overflow_dom.has_value(), "DOM overflow rejected");
      check(!overflow_od.has_value(), "on-demand overflow rejected");
      if (!overflow_dom) {
        check_eq(overflow_dom.error().code, error_code::number_out_of_range);
      }
      if (!overflow_od) {
        check_eq(overflow_od.error().code, error_code::number_out_of_range);
      }
      const auto underflow_dom = reflect::json::parse<double>("1e-400");
      const auto underflow_od =
          reflect::json::ondemand::parse<double>("1e-400");
      check(!underflow_dom.has_value(),
            "DOM underflow rejected as number out of range");
      if (!underflow_dom) {
        check_eq(underflow_dom.error().code, error_code::number_out_of_range);
      }
      check(underflow_od.has_value(), "on-demand underflow parses to zero");
      if (underflow_od) {
        check_eq(*underflow_od, 0.0);
      }
      const auto neg_underflow = reflect::json::ondemand::parse<double>(
          "-1e-400");
      check(neg_underflow.has_value(), "negative underflow parses");
      if (neg_underflow) {
        check(std::signbit(*neg_underflow), "negative underflow sign kept");
      }
      check_eq(must_parse_ondemand<double>("5e-324"),
               std::numeric_limits<double>::denorm_min());
      check_eq(must_parse_dom<double>("5e-324"),
               std::numeric_limits<double>::denorm_min());

      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      for (int iteration = 0; iteration < 400; ++iteration) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const int digits = static_cast<int>((state >> 32) % 16U) + 1;
        std::string lexeme;
        if ((state & 1U) != 0U) {
          lexeme.push_back('-');
        }
        lexeme.push_back(static_cast<char>('1' + (state >> 40) % 9U));
        for (int i = 1; i < digits; ++i) {
          state = state * 6364136223846793005ULL + 1442695040888963407ULL;
          lexeme.push_back(
              static_cast<char>('0' + ((state >> 33) % 10U)));
        }
        const bool fraction = ((state >> 20) & 1U) != 0U;
        if (fraction) {
          lexeme.push_back('.');
          for (int i = 0; i < 3; ++i) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            lexeme.push_back(
                static_cast<char>('0' + ((state >> 35) % 10U)));
          }
        }
        if (((state >> 21) & 3U) == 1U) {
          lexeme.push_back('e');
          const int exponent = static_cast<int>((state >> 44) % 40U) - 20;
          if (exponent < 0) {
            lexeme.push_back('-');
          }
          const int magnitude =
              exponent < 0 ? -exponent : exponent;
          lexeme.push_back(static_cast<char>('0' + (magnitude % 10)));
          if (magnitude >= 10) {
            lexeme.insert(lexeme.size() - 1, 1,
                          static_cast<char>('0' + (magnitude / 10)));
          }
        }
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            lexeme.data(), lexeme.data() + lexeme.size(), expected,
            std::chars_format::general);
        if (ec != std::errc{} || ptr != lexeme.data() + lexeme.size() ||
            !std::isfinite(expected)) {
          continue;
        }
        auto dom = reflect::json::parse<double>(lexeme);
        auto od = reflect::json::ondemand::parse<double>(lexeme);
        check(dom.has_value(), "DOM random double parse: " + lexeme);
        check(od.has_value(), "on-demand random double parse: " + lexeme);
        if (dom) {
          check_eq(std::bit_cast<std::uint64_t>(*dom),
                   std::bit_cast<std::uint64_t>(expected));
        }
        if (od) {
          check_eq(std::bit_cast<std::uint64_t>(*od),
                   std::bit_cast<std::uint64_t>(expected));
        }
      }
    }};

// @test perf_typed.direct_vs_fallback_equivalence
[[maybe_unused]] static const registrar test_perf_typed_direct_vs_fallback{
    "perf_typed.direct_vs_fallback_equivalence", [] {
      const std::vector<std::string> valid_person_inputs{
          R"json({"name":"Ada\nLovelace","age":36,"score":98.5,)json"
          R"json("active":true,"scores":[100,95,97],"nickname":null,)json"
          R"json("address":{"city":"London","zip":12345}})json",
          R"json({"name":"caf\u00e9","age":1,"score":2,)json"
          R"json("active":false,"scores":[],"nickname":"Bee",)json"
          R"json("address":{"zip":9,"city":"Y"}})json",
          "{ \"name\" : \"Pl\" , \"age\" : 0 , \"score\" : -0.0 , "
          "\"active\" : true , \"scores\" : [ 1 , 2 ] , "
          "\"address\" : { \"city\" : \"Z\" , \"zip\" : -3 } }",
          "{\"name\":\"\xE2\x82\xAC\",\"age\":2,\"score\":1e-5,"
          "\"active\":true,\"scores\":[],\"address\":"
          "{\"city\":\"Q\",\"zip\":0},\"unknown\":[true,null]}",
          R"json({"name":"Dup","age":1,"score":1,"active":true,)json"
          R"json("scores":[],"address":{"city":"C","zip":1},)json"
          R"json("address":{"city":"D","zip":2}})json"};
      for (const std::string& input : valid_person_inputs) {
        auto dom = reflect::json::parse<perf_person_t>(input);
        auto od = reflect::json::ondemand::parse<perf_person_t>(input);
        auto dom_doc = reflect::json::parse(input);
        auto od_doc = reflect::json::ondemand::parse(input);
        check(dom.has_value(), "DOM typed success: " + input);
        check(od.has_value(), "on-demand typed success: " + input);
        check(dom_doc.has_value(), "DOM document success");
        check(od_doc.has_value(), "on-demand document success");
        if (!dom || !od || !dom_doc || !od_doc) {
          continue;
        }
        auto legacy_dom =
            reflect::engine::from_document<perf_person_t>(*dom_doc);
        auto legacy_od = od_doc->root().template get<perf_person_t>();
        check(legacy_dom.has_value(), "legacy DOM extraction success");
        check(legacy_od.has_value(), "legacy on-demand extraction success");
        if (legacy_dom) {
          check_person_equal(*dom, *legacy_dom);
        }
        if (legacy_od) {
          check_person_equal(*od, *legacy_od);
        }
      }

      parse_options trailing;
      trailing.allow_trailing = true;
      auto trailing_dom =
          reflect::json::parse<perf_address_t>(
              R"json({"city":"A","zip":1} trailing)json", trailing);
      auto trailing_od =
          reflect::json::ondemand::parse<perf_address_t>(
              R"json({"city":"A","zip":1} trailing)json", trailing);
      check(trailing_dom.has_value(), "DOM trailing allowed");
      check(trailing_od.has_value(), "on-demand trailing allowed");
      if (trailing_dom) {
        check_eq(trailing_dom->city, std::string{"A"});
      }
      if (trailing_od) {
        check_eq(trailing_od->city, std::string{"A"});
      }

      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string invalid_utf8 =
          "{\"city\":\"" + std::string("\xC0\xAF") + "\",\"zip\":1}";
      auto lenient_dom =
          reflect::json::parse<perf_address_t>(invalid_utf8, lenient);
      auto lenient_od = reflect::json::ondemand::parse<perf_address_t>(
          invalid_utf8, lenient);
      auto lenient_od_doc =
          reflect::json::ondemand::parse(invalid_utf8, lenient);
      check(lenient_dom.has_value(), "DOM lenient utf8 success");
      check(lenient_od.has_value(), "on-demand lenient utf8 success");
      if (lenient_dom && lenient_od && lenient_od_doc) {
        auto legacy =
            lenient_od_doc->root().template get<perf_address_t>();
        check(legacy.has_value(), "lenient legacy get");
        if (legacy) {
          check_eq(lenient_dom->city, legacy->city);
          check_eq(lenient_od->city, legacy->city);
        }
      }

      const std::vector<std::string> malformed_inputs{
          "", "[1,]", "{\"city\":\"A\",\"zip\":}", "{\"city\":1,\"zip\":2}",
          "{\"city\":\"A\",\"zip\":1.5}", "{\"city\":\"A\",\"zip\":2} x",
          "{\"city\":\"\\x\",\"zip\":1}", "{\"city\":\"a\nb\",\"zip\":1}",
          "[\"unterminated", "{\"city\":\"A\",\"zip\":99999999999999999999}",
          "{\"city\":\"A\",\"zip\":1,\"city\":\"B\"}"};
      for (const std::string& input : malformed_inputs) {
        for (const duplicate_keys policy :
             {duplicate_keys::last_wins, duplicate_keys::reject}) {
          parse_options options;
          options.duplicates = policy;
          auto dom_doc = reflect::json::parse(input, options);
          auto od_doc = reflect::json::ondemand::parse(input, options);
          auto legacy_dom = dom_doc
                                ? reflect::engine::from_document<
                                      perf_address_t>(*dom_doc)
                                : std::expected<perf_address_t, error>{
                                      std::unexpect, dom_doc.error()};
          auto legacy_od = od_doc
                               ? od_doc->root().template get<perf_address_t>()
                               : std::expected<perf_address_t, error>{
                                     std::unexpect, od_doc.error()};
          auto dom = reflect::json::parse<perf_address_t>(input, options);
          auto od =
              reflect::json::ondemand::parse<perf_address_t>(input, options);
          check(dom.has_value() == legacy_dom.has_value(),
                "DOM typed vs legacy outcome: " + input);
          check(od.has_value() == legacy_od.has_value(),
                "on-demand typed vs legacy outcome: " + input);
          if (!legacy_dom && !dom) {
            expect_same_error(fingerprint(dom.error()),
                              fingerprint(legacy_dom.error()), input);
          }
          if (!legacy_od && !od) {
            expect_same_error(fingerprint(od.error()),
                              fingerprint(legacy_od.error()), input);
          }
          if (legacy_dom && dom) {
            check_eq(dom->city, legacy_dom->city);
            check_eq(dom->zip, legacy_dom->zip);
          }
          if (legacy_od && od) {
            check_eq(od->city, legacy_od->city);
            check_eq(od->zip, legacy_od->zip);
          }
        }
      }

      parse_options shallow;
      shallow.max_depth = 0;
      const std::string deep = R"json({"city":"A","zip":1})json";
      auto deep_dom = reflect::json::parse<perf_address_t>(deep, shallow);
      auto deep_od =
          reflect::json::ondemand::parse<perf_address_t>(deep, shallow);
      auto deep_legacy = reflect::json::parse(deep, shallow);
      check(!deep_dom.has_value(), "DOM max_depth zero applies");
      check(!deep_od.has_value(), "on-demand max_depth zero applies");
      check(!deep_legacy.has_value(), "untyped max_depth zero applies");
      if (!deep_dom && !deep_od && !deep_legacy) {
        check_eq(deep_dom.error().code, error_code::max_depth);
        check_eq(deep_od.error().code, error_code::max_depth);
        check_eq(deep_legacy.error().code, error_code::max_depth);
        check_eq(deep_dom.error().offset, deep_legacy.error().offset);
        check_eq(deep_od.error().offset, deep_legacy.error().offset);
      }
    }};

// @test perf_typed.large_roundtrip_checksum
[[maybe_unused]] static const registrar test_perf_typed_large_roundtrip{
    "perf_typed.large_roundtrip_checksum", [] {
      std::string payload;
      payload.reserve(40000);
      payload.push_back('[');
      constexpr int record_count = 512;
      for (int index = 0; index < record_count; ++index) {
        if (index != 0) {
          payload.push_back(',');
        }
        payload += "{\"id\":";
        payload += std::to_string(index * 17 - 100);
        payload += ",\"name\":\"user";
        payload += std::to_string(index);
        payload += "\",\"active\":";
        payload += (index % 2 == 0) ? "true" : "false";
        payload += ",\"score\":";
        const int whole = index % 100;
        const int hundredths = (index * 7) % 100;
        payload += std::to_string(whole);
        payload.push_back('.');
        payload.push_back(static_cast<char>('0' + (hundredths / 10)));
        payload.push_back(static_cast<char>('0' + (hundredths % 10)));
        payload.push_back('}');
      }
      payload.push_back(']');

      auto dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(payload);
      auto od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              payload);
      check(dom.has_value(), "large DOM typed parse");
      check(od.has_value(), "large on-demand typed parse");
      if (!dom || !od) {
        return;
      }
      check_eq(dom->size(), static_cast<std::size_t>(record_count));
      check_eq(od->size(), static_cast<std::size_t>(record_count));
      if (dom->size() != od->size()) {
        return;
      }
      auto hash_records = [](const std::vector<perf_big_record_t>& records) {
        std::uint64_t hash = 1469598103934665603ULL;
        auto mix = [&hash](std::uint64_t value) {
          for (int shift = 0; shift < 64; shift += 8) {
            hash ^= (value >> shift) & 0xFFU;
            hash *= 1099511628211ULL;
          }
        };
        for (const perf_big_record_t& record : records) {
          mix(static_cast<std::uint64_t>(record.id));
          mix(record.name.size());
          for (const char c : record.name) {
            mix(static_cast<std::uint64_t>(
                static_cast<unsigned char>(c)));
          }
          mix(record.active ? 1U : 0U);
          mix(std::bit_cast<std::uint64_t>(record.score));
        }
        return hash;
      };
      const std::uint64_t dom_hash = hash_records(*dom);
      const std::uint64_t od_hash = hash_records(*od);
      check_eq(dom_hash, od_hash);

      auto untyped_dom = reflect::json::parse(payload);
      check(untyped_dom.has_value(), "large untyped DOM parse");
      if (untyped_dom) {
        auto extracted =
            reflect::engine::from_document<std::vector<perf_big_record_t>>(
                *untyped_dom);
        check(extracted.has_value(), "large from_document parse");
        if (extracted) {
          check_eq(hash_records(*extracted), dom_hash);
        }
      }
      auto untyped_od = reflect::json::ondemand::parse(payload);
      check(untyped_od.has_value(), "large untyped on-demand parse");
      if (untyped_od) {
        auto extracted =
            untyped_od->root()
                .template get<std::vector<perf_big_record_t>>();
        check(extracted.has_value(), "large on-demand get");
        if (extracted) {
          check_eq(hash_records(*extracted), od_hash);
        }
      }
      const perf_big_record_t& first = dom->front();
      const perf_big_record_t& last = dom->back();
      check_eq(first.id, std::int64_t{-100});
      check_eq(first.name, std::string{"user0"});
      check_eq(last.id, std::int64_t{512 * 17 - 100 - 17});
      check_eq(last.name, std::string{"user511"});
      check_eq(last.active, false);
    }};


// @test perf_typed.literal_keys_and_repeat_stability
[[maybe_unused]] static const registrar test_perf_typed_literal_and_repeat{
    "perf_typed.literal_keys_and_repeat_stability", [] {
      const std::string input =
          "{\"city\":\"Krakow\",\"zip\":123,\"extra\":[1,2,3]}";
      const std::string_view city_key = "city";
      const perf_address_t direct = must_parse_ondemand<perf_address_t>(input);
      const perf_address_t dom = must_parse_dom<perf_address_t>(input);
      check_eq(direct.city, dom.city);
      check_eq(direct.zip, dom.zip);
      auto parsed = reflect::json::ondemand::parse(input);
      check(parsed.has_value(), "untyped parse for lookup parity");
      if (parsed) {
        const auto root = parsed->root();
        auto literal_city = root.get<std::string>("city");
        auto runtime_city = root.get<std::string>(city_key);
        check(literal_city.has_value() && runtime_city.has_value(),
              "literal and runtime key get succeed");
        if (literal_city && runtime_city) {
          check_eq(*literal_city, *runtime_city);
          check_eq(*literal_city, std::string{"Krakow"});
        }
        auto literal_zip = root.get<std::int64_t>("zip");
        auto runtime_zip =
            root.get<std::int64_t>(std::string_view{"zip"});
        check(literal_zip.has_value() && runtime_zip.has_value(),
              "literal and runtime integer get succeed");
        if (literal_zip && runtime_zip) {
          check_eq(*literal_zip, *runtime_zip);
          check_eq(*literal_zip, std::int64_t{123});
        }
        check_eq(root.find_field("zip").has_value(), true);
        check_eq(root.find_field(std::string_view{"zip"}).has_value(), true);
      }
      for (int repeat = 0; repeat < 3; ++repeat) {
        const perf_address_t again =
            must_parse_ondemand<perf_address_t>(input);
        check_eq(again.city, direct.city);
        check_eq(again.zip, direct.zip);
      }
      const std::string payload = [] {
        std::string out = "[";
        for (int i = 0; i < 16; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "{\"city\":\"C";
          out += std::to_string(i);
          out += "\",\"zip\":";
          out += std::to_string(i * 7);
          out.push_back('}');
        }
        out.push_back(']');
        return out;
      }();
      auto direct_batch =
          reflect::json::ondemand::parse<std::vector<perf_address_t>>(payload);
      auto doc_batch = reflect::json::ondemand::parse(payload);
      check(direct_batch.has_value(), "direct vector batch");
      check(doc_batch.has_value(), "document vector batch");
      if (direct_batch && doc_batch) {
        auto extracted =
            doc_batch->root().get<std::vector<perf_address_t>>();
        check(extracted.has_value(), "tape vector batch");
        if (extracted) {
          check_eq(extracted->size(), direct_batch->size());
          for (std::size_t i = 0; i < extracted->size(); ++i) {
            check_eq((*extracted)[i].city, (*direct_batch)[i].city);
            check_eq((*extracted)[i].zip, (*direct_batch)[i].zip);
          }
        }
      }
    }};


// @test perf_typed.direct_reader_compact_and_fallback
[[maybe_unused]] static const registrar test_perf_typed_direct_reader_matrix{
    "perf_typed.direct_reader_compact_and_fallback", [] {
      auto check_records_equal =
          [](const std::vector<perf_big_record_t>& left,
             const std::vector<perf_big_record_t>& right,
             std::string_view label) {
            check_eq(left.size(), right.size());
            if (left.size() != right.size()) {
              return;
            }
            for (std::size_t i = 0; i < left.size(); ++i) {
              check_eq(left[i].id, right[i].id);
              check_eq(left[i].name, right[i].name);
              check_eq(left[i].active, right[i].active);
              check_eq(std::bit_cast<std::uint64_t>(left[i].score),
                       std::bit_cast<std::uint64_t>(right[i].score));
            }
            static_cast<void>(label);
          };
      const std::string compact =
          R"([{"id":1,"name":"user1","active":true,"score":12.34},)"
          R"({"id":-22,"name":"","active":false,"score":-0.5},)"
          R"({"id":3450,"name":"a-very-long-name-over-ss o","active":true,"score":99.0},)"
          R"({"id":7,"name":"z","active":false,"score":0.0}])";
      auto dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(compact);
      auto od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              compact);
      check(dom.has_value(), "compact direct DOM parse");
      check(od.has_value(), "compact direct ondemand parse");
      if (dom && od) {
        check_records_equal(*dom, *od, "compact DOM vs ondemand");
        check_eq(dom->size(), std::size_t{4});
        check_eq((*dom)[1].name, std::string{});
        check_eq((*dom)[2].name,
                 std::string{"a-very-long-name-over-ss o"});
        check_eq((*dom)[3].id, std::int64_t{7});
      }
      const std::string spaced =
          R"( [ {"id" : 1 , "name" : "space" , "active" : true , "score" : 1.5} ] )";
      auto spaced_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(spaced);
      auto spaced_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              spaced);
      check(spaced_dom.has_value(), "spaced fallback DOM parse");
      check(spaced_od.has_value(), "spaced fallback ondemand parse");
      if (spaced_dom && spaced_od) {
        check_records_equal(*spaced_dom, *spaced_od, "spaced");
      }
      const std::string reordered =
          R"([{"score":1.5,"name":"r","id":2,"active":true}])";
      auto reordered_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(reordered);
      auto reordered_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              reordered);
      check(reordered_dom.has_value(), "reordered fallback DOM");
      check(reordered_od.has_value(), "reordered fallback ondemand");
      if (reordered_dom && reordered_od) {
        check_records_equal(*reordered_dom, *reordered_od, "reordered");
        check_eq(reordered_dom->front().id, std::int64_t{2});
      }
      const std::string escaped =
          R"([{"id":3,"name":"a\nb","active":true,"score":2.5}])";
      auto escaped_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(escaped);
      auto escaped_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              escaped);
      check(escaped_dom.has_value(), "escaped fallback DOM");
      check(escaped_od.has_value(), "escaped fallback ondemand");
      if (escaped_dom && escaped_od) {
        check_eq(escaped_dom->front().name, std::string{"a\nb"});
        check_eq(escaped_od->front().name, std::string{"a\nb"});
      }
      const std::string escaped_key =
          R"([{"i\u0064":4,"name":"k","active":false,"score":3.5}])";
      auto escaped_key_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(escaped_key);
      auto escaped_key_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              escaped_key);
      check(escaped_key_dom.has_value(), "escaped key fallback DOM");
      check(escaped_key_od.has_value(), "escaped key fallback ondemand");
      if (escaped_key_dom && escaped_key_od) {
        check_eq(escaped_key_dom->front().id, std::int64_t{4});
        check_eq(escaped_key_od->front().id, std::int64_t{4});
      }
      const std::string extra =
          R"([{"id":5,"extra":[1,2],"name":"x","active":true,"score":4.5}])";
      auto extra_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(extra);
      auto extra_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              extra);
      check(extra_dom.has_value(), "extra field fallback DOM");
      check(extra_od.has_value(), "extra field fallback ondemand");
      if (extra_dom && extra_od) {
        check_records_equal(*extra_dom, *extra_od, "extra");
      }
      const std::string duplicate =
          R"([{"id":6,"name":"dup","active":true,"score":5.5,"id":7}])";
      auto duplicate_dom =
          reflect::json::parse<std::vector<perf_big_record_t>>(duplicate);
      auto duplicate_od =
          reflect::json::ondemand::parse<std::vector<perf_big_record_t>>(
              duplicate);
      check(duplicate_dom.has_value(), "duplicate fallback DOM");
      check(duplicate_od.has_value(), "duplicate fallback ondemand");
      if (duplicate_dom && duplicate_od) {
        check_eq(duplicate_dom->front().id, std::int64_t{7});
        check_eq(duplicate_od->front().id, std::int64_t{7});
      }
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_dom = reflect::json::parse<std::vector<perf_big_record_t>>(
          duplicate, first);
      auto first_od = reflect::json::ondemand::parse<
          std::vector<perf_big_record_t>>(duplicate, first);
      check(first_dom.has_value() && first_dom->front().id == 6,
            "duplicate first_wins DOM");
      check(first_od.has_value() && first_od->front().id == 6,
            "duplicate first_wins ondemand");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto reject_dom = reflect::json::parse<std::vector<perf_big_record_t>>(
          duplicate, reject);
      auto reject_od = reflect::json::ondemand::parse<
          std::vector<perf_big_record_t>>(duplicate, reject);
      check(!reject_dom.has_value() && !reject_od.has_value(),
            "duplicate reject both fail");
      if (!reject_dom && !reject_od) {
        expect_same_error(fingerprint(reject_dom.error()),
                          fingerprint(reject_od.error()), duplicate);
      }
      parse_options trailing;
      trailing.allow_trailing = true;
      const std::string trailing_input =
          R"([{"id":8,"name":"t","active":true,"score":6.5}] trailing)";
      auto trailing_dom = reflect::json::parse<std::vector<perf_big_record_t>>(
          trailing_input, trailing);
      auto trailing_od = reflect::json::ondemand::parse<
          std::vector<perf_big_record_t>>(trailing_input, trailing);
      check(trailing_dom.has_value(), "trailing direct DOM fallback");
      check(trailing_od.has_value(), "trailing direct ondemand fallback");
      const auto trailing_bad = reflect::json::parse<
          std::vector<perf_big_record_t>>(trailing_input);
      check(!trailing_bad.has_value(), "trailing rejected by default");
      auto trailing_bad_od = reflect::json::ondemand::parse<
          std::vector<perf_big_record_t>>(trailing_input);
      check(!trailing_bad_od.has_value(),
            "trailing rejected by ondemand default");

      const std::vector<std::string> compact_malformed{
          R"([{"id":1,"name":2,"active":true,"score":1.5}])",
          R"([{"id":1,"name":"x","active":1,"score":1.5}])",
          R"([{"name":"x","active":true,"score":1.5}])",
          R"([{"id":1,"active":true,"score":1.5}])",
          R"([{"id":1,"name":"x","active":true,"score":"bad"}])",
          R"([{"id":1,"name":"x","active":true,"score":1.5},])",
          R"([{"id":1,"name":"x","active":true,"score":1.5})",
          R"([{"id":1,"name":"x","active":true,"score":1.5}]]",
          R"([{"id":1,"name":"x","active":true,"score":1.5} )"};
      for (const std::string& input : compact_malformed) {
        auto dom_parsed =
            reflect::json::parse<std::vector<perf_big_record_t>>(input);
        auto dom_doc = reflect::json::parse(input);
        auto legacy_dom =
            dom_doc
                ? reflect::engine::from_document<
                      std::vector<perf_big_record_t>>(*dom_doc)
                : std::expected<std::vector<perf_big_record_t>, error>{
                      std::unexpect, dom_doc.error()};
        check(dom_parsed.has_value() == legacy_dom.has_value(),
              "DOM compact malformed parity: " + input);
        if (!dom_parsed && !legacy_dom) {
          expect_same_error(fingerprint(dom_parsed.error()),
                            fingerprint(legacy_dom.error()), input);
        }
        auto od_parsed = reflect::json::ondemand::parse<
            std::vector<perf_big_record_t>>(input);
        auto od_doc = reflect::json::ondemand::parse(input);
        auto legacy_od =
            od_doc
                ? od_doc->root()
                      .template get<std::vector<perf_big_record_t>>()
                : std::expected<std::vector<perf_big_record_t>, error>{
                      std::unexpect, od_doc.error()};
        check(od_parsed.has_value() == legacy_od.has_value(),
              "ondemand compact malformed parity: " + input);
        if (!od_parsed && !legacy_od) {
          expect_same_error(fingerprint(od_parsed.error()),
                            fingerprint(legacy_od.error()), input);
        }
      }
      parse_options shallow;
      shallow.max_depth = 1;
      const std::string nested_array = R"([[{"id":1}]])";
      auto shallow_dom = reflect::json::parse<
          std::vector<std::vector<perf_big_record_t>>>(nested_array, shallow);
      check(!shallow_dom.has_value(), "direct max_depth fallback DOM error");
      auto shallow_od = reflect::json::ondemand::parse<
          std::vector<std::vector<perf_big_record_t>>>(nested_array, shallow);
      check(!shallow_od.has_value(), "direct max_depth fallback ondemand error");
      if (!shallow_dom && !shallow_od) {
        check_eq(shallow_dom.error().code, error_code::max_depth);
        check_eq(shallow_od.error().code, error_code::max_depth);
      }
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string invalid_utf8 =
          "[{\"id\":1,\"name\":\"\xC0\xAF\",\"active\":true,\"score\":1.5}]";
      auto lenient_dom = reflect::json::parse<
          std::vector<perf_big_record_t>>(invalid_utf8, lenient);
      auto lenient_od = reflect::json::ondemand::parse<
          std::vector<perf_big_record_t>>(invalid_utf8, lenient);
      check(lenient_dom.has_value(), "lenient utf8 direct fallback DOM");
      check(lenient_od.has_value(), "lenient utf8 direct fallback ondemand");
    }};

// @test perf_typed.eisel_lemire_wide_exponents
[[maybe_unused]] static const registrar test_perf_typed_eisel_wide{
    "perf_typed.eisel_lemire_wide_exponents", [] {
      auto check_lexeme = [](const std::string& lexeme) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            lexeme.data(), lexeme.data() + lexeme.size(), expected,
            std::chars_format::general);
        if (ec != std::errc{} || ptr != lexeme.data() + lexeme.size() ||
            !std::isfinite(expected)) {
          return;
        }
        const auto od = reflect::json::ondemand::parse<double>(lexeme);
        check(od.has_value(), "wide exponent ondemand parse: " + lexeme);
        if (od) {
          check_eq(std::bit_cast<std::uint64_t>(*od),
                   std::bit_cast<std::uint64_t>(expected));
        }
        const auto dom = reflect::json::parse<double>(lexeme);
        check(dom.has_value(), "wide exponent DOM parse: " + lexeme);
        if (dom) {
          check_eq(std::bit_cast<std::uint64_t>(*dom),
                   std::bit_cast<std::uint64_t>(expected));
        }
        auto doc = reflect::json::ondemand::parse(lexeme);
        check(doc.has_value(), "wide exponent untyped parse: " + lexeme);
        if (doc) {
          check_eq(
              std::bit_cast<std::uint64_t>(doc->root().as_double()),
              std::bit_cast<std::uint64_t>(expected));
        }
      };
      for (const std::string& lexeme :
           std::vector<std::string>{
               "1e23", "-1e23", "1e-23", "-6.02e-23", "1.25e-300",
               "1e-300", "123456789012345e200", "123456789012345e-200",
               "999999999999999e-300", "2.2250738585072014e-308",
               "5e-324", "1.7976931348623157e308"}) {
        check_lexeme(lexeme);
      }
      std::uint64_t state = 0xD1B54A32D192ED03ULL;
      auto next = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state;
      };
      for (int iteration = 0; iteration < 400; ++iteration) {
        const int digits = static_cast<int>(next() % 15U) + 1;
        std::string lexeme;
        if ((next() & 1U) != 0U) {
          lexeme.push_back('-');
        }
        lexeme.push_back(static_cast<char>('1' + static_cast<int>(next() % 9U)));
        for (int i = 1; i < digits; ++i) {
          lexeme.push_back(static_cast<char>('0' + static_cast<int>(next() % 10U)));
        }
        if ((next() & 1U) != 0U) {
          lexeme.push_back('.');
          const int fraction = static_cast<int>(next() % 3U) + 1;
          for (int i = 0; i < fraction; ++i) {
            lexeme.push_back(static_cast<char>('0' + static_cast<int>(next() % 10U)));
          }
        }
        const int exponent = static_cast<int>(next() % 601U) - 330;
        lexeme.push_back('e');
        if (exponent < 0) {
          lexeme.push_back('-');
        }
        const int magnitude = exponent < 0 ? -exponent : exponent;
        lexeme += std::to_string(magnitude);
        check_lexeme(lexeme);
      }
    }};


struct perf_utf8_record_t {
  std::string text;
};

auto reflect_fields(const perf_utf8_record_t&) {
  return std::tuple{
      reflect::engine::field{"caf\xC3\xA9", &perf_utf8_record_t::text},
  };
}

// @test perf_typed.utf8_plain_strings
[[maybe_unused]] static const registrar test_perf_typed_utf8_plain_strings{
    "perf_typed.utf8_plain_strings", [] {
      const std::string valid =
          "{\"caf\xC3\xA9\":\"\xC3\x85rhus-\xE2\x82\xAC-\xE4\xB8\xAD-\xF0\x9F\x98\x80\"}";
      const perf_utf8_record_t od =
          must_parse_ondemand<perf_utf8_record_t>(valid);
      const perf_utf8_record_t dom =
          must_parse_dom<perf_utf8_record_t>(valid);
      check_eq(od.text, dom.text);
      check_eq(od.text,
               std::string{"\xC3\x85rhus-\xE2\x82\xAC-\xE4\xB8\xAD-\xF0\x9F\x98\x80"});

      auto untyped = reflect::json::ondemand::parse(valid);
      check(untyped.has_value(), "UTF-8 key untyped parse");
      if (untyped) {
        check_eq(untyped->root()["caf\xC3\xA9"].as_string(),
                 std::string_view{
                     "\xC3\x85rhus-\xE2\x82\xAC-\xE4\xB8\xAD-\xF0\x9F\x98\x80"});
      }

      const std::string boundary =
          "{\"caf\xC3\xA9\":\"\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEE\x80\x80"
          "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF\"}";
      const perf_utf8_record_t edge =
          must_parse_ondemand<perf_utf8_record_t>(boundary);
      check_eq(edge.text,
               std::string{"\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEE\x80\x80"
                           "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"});

      using map_type = std::map<std::string, std::string>;
      const map_type utf8_map =
          must_parse_ondemand<map_type>("{\"caf\xC3\xA9\":\"th\xC3\xA9\"}");
      check_eq(utf8_map.at("caf\xC3\xA9"), std::string{"th\xC3\xA9"});

      const perf_utf8_record_t escaped_key =
          must_parse_ondemand<perf_utf8_record_t>(
              "{\"caf\\u00e9\":\"decoded\"}");
      check_eq(escaped_key.text, std::string{"decoded"});

      const std::vector<std::string> invalid{
          "{\"caf\xC3\xA9\":\"\xC0\xAF\"}",
          "{\"caf\xC3\xA9\":\"\xE0\x80\xAF\"}",
          "{\"caf\xC3\xA9\":\"\xED\xA0\x80\"}",
          "{\"caf\xC3\xA9\":\"\xF4\x90\x80\x80\"}",
          "{\"caf\xC3\xA9\":\"\xE2\x82\"}",
          "{\"caf\xC3\xA9\":\"\xC3\"}",
          "{\"caf\xC3\xA9\":\"\x80\"}",
          "{\"caf\xC3\xA9\":\"\xF0\x9F\x98\"}",
      };
      for (const std::string& input : invalid) {
        auto dom_result = reflect::json::parse(input);
        auto od_result = reflect::json::ondemand::parse(input);
        auto dom_typed = reflect::json::parse<perf_utf8_record_t>(input);
        auto od_typed =
            reflect::json::ondemand::parse<perf_utf8_record_t>(input);
        check(!dom_result.has_value(), "invalid UTF-8 DOM rejects");
        check(!od_result.has_value(), "invalid UTF-8 on-demand rejects");
        check(!dom_typed.has_value(), "invalid UTF-8 typed DOM rejects");
        check(!od_typed.has_value(), "invalid UTF-8 typed on-demand rejects");
        if (!dom_result && !dom_typed) {
          expect_same_error(fingerprint(dom_typed.error()),
                            fingerprint(dom_result.error()), input);
        }
        if (!od_result && !od_typed) {
          expect_same_error(fingerprint(od_typed.error()),
                            fingerprint(od_result.error()), input);
        }
      }
    }};

// @test perf_typed.fast_float_parser_differential
[[maybe_unused]] static const registrar test_perf_typed_fast_float_differential{
    "perf_typed.fast_float_parser_differential", [] {
      auto bits_of = [](double value) {
        return std::bit_cast<std::uint64_t>(value);
      };
      auto float_bits_of = [](float value) {
        return std::bit_cast<std::uint32_t>(value);
      };
      std::uint64_t reflect_hash = 0xCBF29CE484222325ULL;
      std::uint64_t reference_hash = 0xCBF29CE484222325ULL;
      std::uint64_t checked = 0;
      auto mix = [](std::uint64_t& hash, std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001B3ULL;
      };
      auto mix_text = [&](const std::string& text) {
        for (const char character : text) {
          const std::uint64_t byte =
              static_cast<unsigned char>(character);
          mix(reflect_hash, byte);
          mix(reference_hash, byte);
        }
        mix(reflect_hash, text.size());
        mix(reference_hash, text.size());
      };
      auto check_lexeme = [&](const std::string& lexeme) {
        double expected = 0.0;
        const char* const begin = lexeme.data();
        const char* const end = begin + lexeme.size();
        const auto [ptr, ec] =
            std::from_chars(begin, end, expected, std::chars_format::general);
        if (ec != std::errc{} || ptr != end || !std::isfinite(expected)) {
          return;
        }
        const auto dom = reflect::json::parse<double>(lexeme);
        const auto od = reflect::json::ondemand::parse<double>(lexeme);
        check(dom.has_value(), "DOM double parse: " + quote(lexeme));
        check(od.has_value(), "on-demand double parse: " + quote(lexeme));
        if (!dom || !od) {
          return;
        }
        check_eq(bits_of(*dom), bits_of(expected));
        check_eq(bits_of(*od), bits_of(expected));
        const auto od_doc = reflect::json::ondemand::parse(lexeme);
        check(od_doc.has_value(), "untyped on-demand parse: " + quote(lexeme));
        if (od_doc) {
          check_eq(bits_of(od_doc->root().as_double()), bits_of(expected));
        }
        const auto dom_doc = reflect::json::parse(lexeme);
        check(dom_doc.has_value(), "untyped DOM parse: " + quote(lexeme));
        if (dom_doc) {
          // The DOM builder stores integer "-0" as int64 zero, so the untyped
          // as_double() path yields +0.0 rather than negative zero.
          if (lexeme != "-0") {
            check_eq(bits_of(dom_doc->root().as_double()), bits_of(expected));
          }
        }
        mix_text(lexeme);
        const std::uint64_t expected_bits = bits_of(expected);
        mix(reflect_hash, bits_of(*dom));
        mix(reflect_hash, bits_of(*od));
        mix(reference_hash, expected_bits);
        mix(reference_hash, expected_bits);
        ++checked;
      };

      const std::vector<std::string> edge_tokens{
          "0",
          "-0",
          "0.0",
          "-0.0",
          "0e0",
          "-0e0",
          "0.0000000000000000000000000000",
          "-0.000000000000000000000000e-999999",
          "0e9999999999999999999999999999",
          "1",
          "-1",
          "1.0",
          "-1.0",
          "0.1",
          "0.2",
          "0.3",
          "3.141592653589793",
          "2.718281828459045",
          "1.25e2",
          "-1.25e2",
          "1e-22",
          "1e22",
          "1e-23",
          "1e23",
          "9007199254740992",
          "9007199254740993",
          "9007199254740994",
          "123456789012345.5",
          "1234567890123456.5",
          "9999999999999999999",
          "10000000000000000000",
          "18446744073709551615",
          "1234567890123456789",
          "12345678901234567890",
          "123456789012345678901",
          "1.7976931348623157e308",
          "1.7976931348623158e308",
          "-1.7976931348623157e308",
          "2.2250738585072014e-308",
          "2.2250738585072013e-308",
          "2.2250738585072012e-308",
          "2.225073858507201e-308",
          "2.2250738585072009e-308",
          "5e-324",
          "1e-323",
          "1.5e-323",
          "4.9406564584124654e-324",
          "2.4703282292062327e-324",
          "2.4703282292062328e-324",
          "1e-308",
          "9.999999999999999e-309",
          "1e308",
          "9.999999999999999e307",
          "1e-300",
          "1e-320",
          "0.00000000000000000001",
          "0.000000000000000000001",
          "0.0000000000000000000000000000000000000000001",
          "123456789012345678901234567890",
          "-123456789012345678901234567890",
          "1.2345678901234567890123456789012345",
          "0.123456789012345678901234567890123456789",
          "1.2300000000000000000000000000000000000000",
          "9007199254740993.000000000000000000000000",
          "1e0000000000000000000000000000000000000005",
          "-1E-0000000000000000000000000000000000000005",
          "9.999999999999999999999999999999999e307",
          "1.000000000000000000000000000000001e-300",
      };
      for (const std::string& lexeme : edge_tokens) {
        check_lexeme(lexeme);
      }
      check_lexeme("0." + std::string(500, '0') + "1");
      check_lexeme("0." + std::string(500, '0') +
                   "123456789012345678901234567890");
      check_lexeme("1." + std::string(1000, '0'));
      check_lexeme("12345678901234567890." + std::string(1000, '0'));

      std::uint64_t state = 0xD1B54A32D192ED03ULL;
      auto next = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state;
      };
      for (int iteration = 0; iteration < 4000; ++iteration) {
        const double value = std::bit_cast<double>(next());
        if (!std::isfinite(value)) {
          continue;
        }
        char buffer[64];
        const auto converted = std::to_chars(buffer, buffer + sizeof(buffer),
                                             value, std::chars_format::general);
        if (converted.ec != std::errc{}) {
          continue;
        }
        const std::string lexeme(buffer, converted.ptr);
        check_lexeme(lexeme);
        const auto dom = reflect::json::parse<double>(lexeme);
        check(dom.has_value(), "to_chars DOM parse: " + quote(lexeme));
        if (dom) {
          check_eq(bits_of(*dom), bits_of(value));
        }
      }
      for (int iteration = 0; iteration < 10000; ++iteration) {
        const int significant = static_cast<int>(next() % 19U) + 1;
        const int integer_digits =
            static_cast<int>(next() % static_cast<std::uint64_t>(significant)) + 1;
        std::string lexeme;
        if ((next() & 1U) != 0U) {
          lexeme.push_back('-');
        }
        for (int digit_index = 0; digit_index < significant; ++digit_index) {
          if (digit_index == integer_digits) {
            lexeme.push_back('.');
          }
          if (digit_index == 0) {
            lexeme.push_back(
                static_cast<char>('1' + static_cast<int>(next() % 9U)));
          } else {
            lexeme.push_back(
                static_cast<char>('0' + static_cast<int>(next() % 10U)));
          }
        }
        if ((next() & 3U) != 0U) {
          lexeme.push_back((next() & 1U) != 0U ? 'e' : 'E');
          const int power = static_cast<int>(next() % 701U) - 350;
          if (power < 0) {
            lexeme.push_back('-');
          } else if ((next() & 1U) != 0U) {
            lexeme.push_back('+');
          }
          const int magnitude = power < 0 ? -power : power;
          if ((next() % 4U) == 0U) {
            lexeme += std::string(next() % 3U + 1U, '0');
          }
          lexeme += std::to_string(magnitude);
        }
        check_lexeme(lexeme);
      }
      for (int iteration = 0; iteration < 1500; ++iteration) {
        const int count = 20 + static_cast<int>(next() % 60U);
        std::string digits;
        digits.reserve(static_cast<std::size_t>(count));
        digits.push_back(
            static_cast<char>('1' + static_cast<int>(next() % 9U)));
        for (int index = 1; index < count; ++index) {
          digits.push_back(
              static_cast<char>('0' + static_cast<int>(next() % 10U)));
        }
        const int order = static_cast<int>(next() % 628U) - 320;
        std::string lexeme = digits.substr(0, 1) + "." +
                             digits.substr(1) + "e" +
                             std::to_string(order);
        check_lexeme(lexeme);
      }
      for (int iteration = 0; iteration < 500; ++iteration) {
        const int zeros = static_cast<int>(next() % 340U);
        const int digits = static_cast<int>(next() % 19U) + 1;
        std::string lexeme = "0." + std::string(static_cast<std::size_t>(zeros),
                                                '0');
        lexeme.push_back(
            static_cast<char>('1' + static_cast<int>(next() % 9U)));
        for (int index = 1; index < digits; ++index) {
          lexeme.push_back(
              static_cast<char>('0' + static_cast<int>(next() % 10U)));
        }
        check_lexeme(lexeme);
      }
      check(checked > 10000, "differential corpus size");
      check_eq(reflect_hash, reference_hash);

      for (int iteration = 0; iteration < 4000; ++iteration) {
        const std::uint32_t raw =
            static_cast<std::uint32_t>(next()) & 0x7FFFFFFFU;
        const float value = std::bit_cast<float>(raw);
        if (!std::isfinite(value)) {
          continue;
        }
        char buffer[32];
        const auto converted = std::to_chars(buffer, buffer + sizeof(buffer),
                                             value, std::chars_format::general);
        if (converted.ec != std::errc{}) {
          continue;
        }
        const std::string lexeme(buffer, converted.ptr);
        float expected = 0.0F;
        const auto [ptr, ec] = std::from_chars(
            lexeme.data(), lexeme.data() + lexeme.size(), expected,
            std::chars_format::general);
        if (ec != std::errc{} ||
            ptr != lexeme.data() + lexeme.size() ||
            !std::isfinite(expected)) {
          continue;
        }
        const auto dom = reflect::json::parse<float>(lexeme);
        const auto od = reflect::json::ondemand::parse<float>(lexeme);
        check(dom.has_value(), "DOM float parse: " + quote(lexeme));
        check(od.has_value(), "on-demand float parse: " + quote(lexeme));
        if (dom) {
          check_eq(float_bits_of(*dom), float_bits_of(expected));
        }
        if (od) {
          check_eq(float_bits_of(*od), float_bits_of(expected));
        }
      }

      const std::vector<std::string> rejected{
          "",
          "-",
          "+1",
          "01",
          "00",
          "0.",
          ".5",
          "1.",
          "1e",
          "1e+",
          "1e-",
          "1e2e3",
          "1.2.3",
          "--1",
          "1x",
          "1 2",
          "1e400",
          "-1e400",
          "1e-400",
          "1.7976931348623159e308",
          "-1.7976931348623159e308",
          "2.47e-324",
          "1e100000000000000000000000000",
          "NaN",
          "inf",
      };
      for (const std::string& token : rejected) {
        const auto typed = reflect::json::parse<double>(token);
        const auto document = reflect::json::parse(token);
        check(!typed.has_value(), "invalid double rejected: " + quote(token));
        check(!document.has_value(),
              "invalid document rejected: " + quote(token));
        if (!typed && !document) {
          check_eq(typed.error().code, document.error().code);
          check_eq(typed.error().offset, document.error().offset);
          check_eq(typed.error().message, document.error().message);
        }
      }
    }};

// @test perf_typed.latency_path_differential
[[maybe_unused]] static const registrar test_perf_typed_latency_differential{
    "perf_typed.latency_path_differential", [] {
      auto check_type = []<class T>(const std::vector<std::string>& inputs,
                               const std::string& label) {
        for (const std::string& input : inputs) {
          for (const duplicate_keys policy :
               {duplicate_keys::last_wins, duplicate_keys::first_wins,
                duplicate_keys::reject}) {
            parse_options options;
            options.duplicates = policy;
            const std::string context =
                label + " policy=" + std::to_string(static_cast<int>(policy)) +
                " input=" + quote(input);
            const auto dom_typed = reflect::json::parse<T>(input, options);
            const auto dom_doc = reflect::json::parse(input, options);
            if (!dom_doc) {
              check(!dom_typed.has_value(), context + " DOM outcome");
              if (!dom_typed) {
                expect_same_error(fingerprint(dom_typed.error()),
                                  fingerprint(dom_doc.error()), context);
              }
            } else {
              const auto dom_legacy =
                  reflect::engine::from_document<T>(*dom_doc);
              check(dom_typed.has_value() == dom_legacy.has_value(),
                    context + " DOM legacy outcome");
              if (dom_typed && dom_legacy) {
                check_eq(reflect::json::stringify(*dom_typed),
                         reflect::json::stringify(*dom_legacy));
              } else if (!dom_typed && !dom_legacy) {
                expect_same_error(fingerprint(dom_typed.error()),
                                  fingerprint(dom_legacy.error()), context);
              }
            }
            const auto od_typed =
                reflect::json::ondemand::parse<T>(input, options);
            const auto od_doc = reflect::json::ondemand::parse(input, options);
            if (!od_doc) {
              check(!od_typed.has_value(), context + " OD outcome");
              if (!od_typed) {
                expect_same_error(fingerprint(od_typed.error()),
                                  fingerprint(od_doc.error()), context);
              }
            } else {
              const auto od_legacy =
                  od_doc->root().template get<T>();
              check(od_typed.has_value() == od_legacy.has_value(),
                    context + " OD legacy outcome");
              if (od_typed && od_legacy) {
                check_eq(reflect::json::stringify(*od_typed),
                         reflect::json::stringify(*od_legacy));
              } else if (!od_typed && !od_legacy) {
                expect_same_error(fingerprint(od_typed.error()),
                                  fingerprint(od_legacy.error()), context);
              }
            }
          }
        }
      };

      check_type.template operator()<perf_address_t>(
          {
              R"json({"city":"Krakow","zip":42})json",
              R"json({"zip":42,"city":"Krakow"})json",
              R"json({"city":"\u004b","zip":-0,"extra":null})json",
              "{ \"city\" : \"A\" , \"zip\" : 1 }",
              R"json({"city":"A"})json",
              R"json({"city":"A","zip":"bad"})json",
              R"json({"city":"A","zip":2147483648})json",
              R"json({"city":"A","zip":1,"city":"B"})json",
              R"json({"city":"a\u0000b","zip":1})json",
              R"json({"city":"A","zip":1,)json",
          },
          "address");

      check_type.template operator()<perf_person_t>(
          {
              R"json({"name":"Ada\nLovelace","age":36,"score":98.5,"active":true,"scores":[100,95,97],"nickname":null,"address":{"city":"London","zip":12345}})json",
              R"json({"address":{"zip":9,"city":"Y"},"scores":[],"active":false,"score":-0.0,"age":0,"name":"caf\u00e9","extra":[true,null]})json",
              "{ \"name\" : \"P\" , \"age\" : 1 , \"score\" : 1e-5 , "
              "\"active\" : true , \"scores\" : [ 1 , 2 ] , "
              "\"address\" : { \"city\" : \"Z\" , \"zip\" : 3 } }",
              R"json({"name":"Ada","age":1,"score":1.5,"active":true,"scores":[],"address":{"city":"X"}})json",
              R"json({"name":"Ada","age":1,"score":1e400,"active":true,"scores":[],"address":{"city":"X","zip":1}})json",
              R"json({"name":"Ada","age":1,"score":1e-400,"active":true,"scores":[],"address":{"city":"X","zip":1}})json",
              R"json({"name":"Ada","age":1,"score":1.5,"active":true,"scores":[],"address":{"city":"X","zip":1},"address":{"city":"Y","zip":2}})json",
              R"json({"name":"Ada","age":1,"score":1.5,"active":true,"scores":["x"],"address":{"city":"X","zip":1}})json",
          },
          "person");

      check_type.template operator()<perf_map_record_t>(
          {
              R"json({"values":{"a":1,"b":2},"name":"m","limit":3})json",
              R"json({"limit":null,"name":"m","values":{}})json",
              R"json({"values":{"a":1},"name":"m"})json",
              R"json({"values":{"a":1,"a":2},"name":"m"})json",
              R"json({"values":{"\u0061":1},"name":"m"})json",
              R"json({"values":{"a":"bad"},"name":"m"})json",
              R"json({"values":[],"name":"m"})json",
              R"json({"name":"m","values":{"a":1},"extra":true})json",
          },
          "map");

      check_type.template operator()<perf_inherited_t>(
          {
              R"json({"base_value":7,"base_label":"root","items":[1,2],"enabled":true})json",
              R"json({"enabled":false,"items":[],"base_label":"root","base_value":7})json",
              R"json({"base_value":7,"items":[1],"enabled":true})json",
              R"json({"base_value":7,"base_label":"root","items":[1],"enabled":true,"extra":0})json",
              R"json({"base_value":7,"base_label":"root","items":[1],"enabled":true,"base_value":8})json",
          },
          "inherited");

      parse_options shallow;
      shallow.max_depth = 0;
      const std::string nested =
          R"json({"city":"A","zip":1})json";
      const auto deep_dom = reflect::json::parse<perf_address_t>(nested, shallow);
      const auto deep_od =
          reflect::json::ondemand::parse<perf_address_t>(nested, shallow);
      check(!deep_dom.has_value(), "typed DOM shallow depth rejected");
      check(!deep_od.has_value(), "typed OD shallow depth rejected");

      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string bad_utf8 =
          "{\"city\":\"" + std::string("\xC0\xAF") + "\",\"zip\":1}";
      const auto lenient_dom =
          reflect::json::parse<perf_address_t>(bad_utf8, lenient);
      const auto lenient_od =
          reflect::json::ondemand::parse<perf_address_t>(bad_utf8, lenient);
      check(lenient_dom.has_value(), "lenient UTF-8 DOM success");
      check(lenient_od.has_value(), "lenient UTF-8 OD success");
      if (lenient_dom && lenient_od) {
        check_eq(lenient_dom->city, lenient_od->city);
        check_eq(lenient_dom->city, std::string{"\xC0\xAF"});
      }
    }};

// @test perf_typed.scalar_parse_fast_path_contract
[[maybe_unused]] static const registrar test_perf_typed_scalar_fast_path_contract{
    "perf_typed.scalar_parse_fast_path_contract", [] {
      auto double_bits = [](double value) {
        return std::bit_cast<std::uint64_t>(value);
      };
      auto float_bits = [](float value) {
        return std::bit_cast<std::uint32_t>(value);
      };
      const std::vector<std::string> fast_tokens{
          "0",          "-0",         "0.0",        "-0.0",
          "1",          "-1",         "1.5",        "-1.5",
          "0.1",        "0.2",        "0.3",        "3.141592653589793",
          "1234567890123456",         "12345678901234567",
          "9007199254740992",         "9007199254740993",
          "1.7976931348623157e308",   "2.2250738585072014e-308",
          "5e-324",     "1e-323",     "0.00000000000000000001",
          "1.25e2",     "-1.25e2",    "1e-22",      "1e22",
          "1e-23",      "1e23",
          "0.0000000000000000000000000000000000000001",
      };
      for (const std::string& token : fast_tokens) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            token.data(), token.data() + token.size(), expected,
            std::chars_format::general);
        check(ec == std::errc{} && ptr == token.data() + token.size(),
              "from_chars reference for " + quote(token));
        const auto parsed = reflect::json::parse<double>(token);
        const auto dom = reflect::json::parse(token);
        check(parsed.has_value(), "scalar double parse " + quote(token));
        check(dom.has_value(), "DOM double parse " + quote(token));
        if (parsed) {
          check_eq(double_bits(*parsed), double_bits(expected));
        }
        if (dom && token != "-0") {
          check_eq(double_bits(dom->root().as_double()),
                   double_bits(expected));
        }
        const float narrowed = static_cast<float>(expected);
        if (std::isfinite(narrowed)) {
          const auto parsed_float = reflect::json::parse<float>(token);
          check(parsed_float.has_value(),
                "scalar float parse " + quote(token));
          if (parsed_float) {
            check_eq(float_bits(*parsed_float), float_bits(narrowed));
          }
        }
      }

      const std::string long_fraction =
          "0." + std::string(40, '0') + "123456789012345678901";
      double long_expected = 0.0;
      const auto [long_ptr, long_ec] = std::from_chars(
          long_fraction.data(), long_fraction.data() + long_fraction.size(),
          long_expected, std::chars_format::general);
      check(long_ec == std::errc{} &&
                long_ptr == long_fraction.data() + long_fraction.size(),
            "from_chars long fraction");
      const auto long_parsed = reflect::json::parse<double>(long_fraction);
      const auto long_dom = reflect::json::parse(long_fraction);
      check(long_parsed.has_value(), "long fraction scalar parse");
      check(long_dom.has_value(), "long fraction DOM parse");
      if (long_parsed) {
        check_eq(double_bits(*long_parsed), double_bits(long_expected));
      }
      if (long_dom) {
        check_eq(double_bits(long_dom->root().as_double()),
                 double_bits(long_expected));
      }

      check_eq(must_parse_dom<double>(" 1.5 "), 1.5);
      parse_options trailing;
      trailing.allow_trailing = true;
      check_eq(must_parse_dom<double>("1.5 trailing", trailing), 1.5);
      const auto strict_trailing = reflect::json::parse<double>("1.5 trailing");
      const auto document_trailing = reflect::json::parse("1.5 trailing");
      check(!strict_trailing.has_value(), "strict trailing rejected");
      check(!document_trailing.has_value(), "strict trailing DOM rejected");
      if (!strict_trailing && !document_trailing) {
        check_eq(strict_trailing.error().code,
                 document_trailing.error().code);
      }

      const auto float_overflow = reflect::json::parse<float>("1e39");
      check(!float_overflow.has_value(), "float overflow rejected");
      if (!float_overflow) {
        check_eq(float_overflow.error().code,
                 error_code::number_out_of_range);
      }
      const auto float_underflow = reflect::json::parse<float>("5e-324");
      check(float_underflow.has_value(), "float underflow to zero parse");
      if (float_underflow) {
        check_eq(float_bits(*float_underflow), std::uint32_t{0});
      }

      const auto neg_zero_double = reflect::json::parse<double>("-0.0");
      check(neg_zero_double.has_value(), "negative zero double parse");
      if (neg_zero_double) {
        check(std::signbit(*neg_zero_double), "double negative zero sign");
      }
      const auto neg_zero_float = reflect::json::parse<float>("-0.0");
      check(neg_zero_float.has_value(), "negative zero float parse");
      if (neg_zero_float) {
        check(std::signbit(*neg_zero_float), "float negative zero sign");
      }
    }};

}  // namespace
