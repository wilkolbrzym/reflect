#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::base;
using reflect::engine::document;
using reflect::engine::field;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

std::string stringify_of(const auto& value) {
  return reflect::json::stringify(value);
}

template <class T>
T dom_parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse<T>(input);
  if (!parsed) {
    fail("expected DOM parse success for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
T ondemand_parse_ok(std::string_view input) {
  auto parsed = reflect::json::ondemand::parse<T>(input);
  if (!parsed) {
    fail("expected on-demand parse success for " +
         reflect::test::quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
reflect::engine::error dom_parse_error(std::string_view input) {
  auto parsed = reflect::json::parse<T>(input);
  if (parsed) {
    fail("expected DOM parse failure for " + reflect::test::quote(input));
  }
  return parsed.error();
}

template <class T>
reflect::engine::error ondemand_parse_error(std::string_view input) {
  auto parsed = reflect::json::ondemand::parse<T>(input);
  if (parsed) {
    fail("expected on-demand parse failure for " +
         reflect::test::quote(input));
  }
  return parsed.error();
}

// ---------------------------------------------------------------------------
// Types with constexpr hooks: duplicate field names are a compile-time error
// for these shapes, so every real hierarchy below asserts uniqueness.

struct inh_base_t {
  int id = 0;
  std::string tag;
  std::optional<int> bonus;
};

constexpr auto reflect_fields(const inh_base_t&) {
  return std::tuple{
      field{"id", &inh_base_t::id},
      field{"tag", &inh_base_t::tag},
      field{"bonus", &inh_base_t::bonus},
  };
}

struct inh_derived_t : inh_base_t {
  double score = 0.0;
};

constexpr auto reflect_fields(const inh_derived_t&) {
  return std::tuple{field{"score", &inh_derived_t::score}};
}

constexpr auto reflect_bases(const inh_derived_t&) {
  return std::tuple{base<inh_base_t>{}};
}

struct lvl1_t {
  int a = 0;
};

struct lvl2_t : lvl1_t {
  int b = 0;
};

struct lvl3_t : lvl2_t {
  int c = 0;
};

constexpr auto reflect_fields(const lvl1_t&) {
  return std::tuple{field{"a", &lvl1_t::a}};
}

constexpr auto reflect_fields(const lvl2_t&) {
  return std::tuple{field{"b", &lvl2_t::b}};
}

constexpr auto reflect_fields(const lvl3_t&) {
  return std::tuple{field{"c", &lvl3_t::c}};
}

constexpr auto reflect_bases(const lvl2_t&) {
  return std::tuple{base<lvl1_t>{}};
}

constexpr auto reflect_bases(const lvl3_t&) {
  return std::tuple{base<lvl2_t>{}};
}

struct mb_a_t {
  int a = 0;
};

struct mb_b_t {
  int b = 0;
};

struct mb_derived_t : mb_a_t, mb_b_t {
  int own = 0;
};

constexpr auto reflect_fields(const mb_a_t&) {
  return std::tuple{field{"a", &mb_a_t::a}};
}

constexpr auto reflect_fields(const mb_b_t&) {
  return std::tuple{field{"b", &mb_b_t::b}};
}

constexpr auto reflect_fields(const mb_derived_t&) {
  return std::tuple{field{"own", &mb_derived_t::own}};
}

constexpr auto reflect_bases(const mb_derived_t&) {
  return std::tuple{base<mb_a_t>{}, base<mb_b_t>{}};
}

struct vd_base_t {
  int root = 0;
};

struct vd_left_t : virtual vd_base_t {
  int left = 0;
};

struct vd_right_t : virtual vd_base_t {
  int right = 0;
};

struct vd_diamond_t : vd_left_t, vd_right_t {
  int own = 0;
};

constexpr auto reflect_fields(const vd_base_t&) {
  return std::tuple{field{"root", &vd_base_t::root}};
}

constexpr auto reflect_fields(const vd_left_t&) {
  return std::tuple{field{"left", &vd_left_t::left}};
}

constexpr auto reflect_fields(const vd_right_t&) {
  return std::tuple{field{"right", &vd_right_t::right}};
}

constexpr auto reflect_fields(const vd_diamond_t&) {
  return std::tuple{field{"own", &vd_diamond_t::own}};
}

constexpr auto reflect_bases(const vd_left_t&) {
  return std::tuple{base<vd_base_t>{}};
}

constexpr auto reflect_bases(const vd_right_t&) {
  return std::tuple{base<vd_base_t>{}};
}

constexpr auto reflect_bases(const vd_diamond_t&) {
  return std::tuple{base<vd_left_t>{}, base<vd_right_t>{}};
}

struct nv_base_t {
  int shared = 0;
};

struct nv_left_t : nv_base_t {
  int left = 0;
};

struct nv_right_t : nv_base_t {
  int right = 0;
};

struct nv_diamond_t : nv_left_t, nv_right_t {
  int own = 0;
};

constexpr auto reflect_fields(const nv_base_t&) {
  return std::tuple{field{"shared", &nv_base_t::shared}};
}

constexpr auto reflect_fields(const nv_left_t&) {
  return std::tuple{field{"left", &nv_left_t::left}};
}

constexpr auto reflect_fields(const nv_right_t&) {
  return std::tuple{field{"right", &nv_right_t::right}};
}

constexpr auto reflect_fields(const nv_diamond_t&) {
  return std::tuple{field{"own", &nv_diamond_t::own}};
}

constexpr auto reflect_bases(const nv_left_t&) {
  return std::tuple{base<nv_base_t>{}};
}

constexpr auto reflect_bases(const nv_right_t&) {
  return std::tuple{base<nv_base_t>{}};
}

constexpr auto reflect_bases(const nv_diamond_t&) {
  return std::tuple{base<nv_left_t>{}, base<nv_right_t>{}};
}

struct empty_base_t {};

constexpr auto reflect_fields(const empty_base_t&) {
  return std::tuple<>{};
}

struct empty_derived_t : empty_base_t {
  int value = 0;
};

constexpr auto reflect_fields(const empty_derived_t&) {
  return std::tuple{field{"value", &empty_derived_t::value}};
}

constexpr auto reflect_bases(const empty_derived_t&) {
  return std::tuple{base<empty_base_t>{}};
}

// A derived type with no own reflect_fields at all: only its listed base
// contributes fields.
struct base_only_t : inh_base_t {};

constexpr auto reflect_bases(const base_only_t&) {
  return std::tuple{base<inh_base_t>{}};
}

struct sv_base_t {
  std::string_view text;
};

struct sv_derived_t : sv_base_t {
  int count = 0;
};

constexpr auto reflect_fields(const sv_base_t&) {
  return std::tuple{field{"text", &sv_base_t::text}};
}

constexpr auto reflect_fields(const sv_derived_t&) {
  return std::tuple{field{"count", &sv_derived_t::count}};
}

constexpr auto reflect_bases(const sv_derived_t&) {
  return std::tuple{base<sv_base_t>{}};
}

struct inh_holder_t {
  inh_derived_t item;
  std::vector<inh_derived_t> items;
  std::optional<inh_derived_t> maybe;
};

constexpr auto reflect_fields(const inh_holder_t&) {
  return std::tuple{
      field{"item", &inh_holder_t::item},
      field{"items", &inh_holder_t::items},
      field{"maybe", &inh_holder_t::maybe},
  };
}

struct vd_holder_t {
  std::vector<vd_diamond_t> diamonds;
};

constexpr auto reflect_fields(const vd_holder_t&) {
  return std::tuple{field{"diamonds", &vd_holder_t::diamonds}};
}

// Compile-time duplicate name shapes. The traits are evaluated without
// instantiating serialization for these types, which would fire static_assert.
struct dup_bases_a_t {
  int x = 0;
};

struct dup_bases_b_t {
  int x = 1;
};

struct dup_bases_t : dup_bases_a_t, dup_bases_b_t {
  int own = 0;
};

constexpr auto reflect_fields(const dup_bases_a_t&) {
  return std::tuple{field{"x", &dup_bases_a_t::x}};
}

constexpr auto reflect_fields(const dup_bases_b_t&) {
  return std::tuple{field{"x", &dup_bases_b_t::x}};
}

constexpr auto reflect_fields(const dup_bases_t&) {
  return std::tuple{field{"own", &dup_bases_t::own}};
}

constexpr auto reflect_bases(const dup_bases_t&) {
  return std::tuple{base<dup_bases_a_t>{}, base<dup_bases_b_t>{}};
}

struct dup_own_base_t {
  int x = 0;
};

struct dup_own_derived_t : dup_own_base_t {
  int x = 1;
};

constexpr auto reflect_fields(const dup_own_base_t&) {
  return std::tuple{field{"x", &dup_own_base_t::x}};
}

constexpr auto reflect_fields(const dup_own_derived_t&) {
  return std::tuple{field{"x", &dup_own_derived_t::x}};
}

constexpr auto reflect_bases(const dup_own_derived_t&) {
  return std::tuple{base<dup_own_base_t>{}};
}

struct dup_same_t {
  int a = 0;
  int b = 0;
};

constexpr auto reflect_fields(const dup_same_t&) {
  return std::tuple{
      field{"same", &dup_same_t::a},
      field{"same", &dup_same_t::b},
  };
}

struct deep_dup_t : lvl2_t {
  int a = 9;
};

constexpr auto reflect_fields(const deep_dup_t&) {
  return std::tuple{field{"a", &deep_dup_t::a}};
}

constexpr auto reflect_bases(const deep_dup_t&) {
  return std::tuple{base<lvl2_t>{}};
}

struct non_constexpr_fields_t {
  int a = 0;
};

auto reflect_fields(const non_constexpr_fields_t&) {
  return std::tuple{field{"a", &non_constexpr_fields_t::a}};
}

// Non-constexpr hooks cannot be inspected in a constant expression. Valid
// hierarchies still work and duplicate names are rejected at runtime.
struct rt_base_t {
  int a = 0;
};

struct rt_derived_t : rt_base_t {
  int b = 0;
};

auto reflect_fields(const rt_base_t&) {
  return std::tuple{field{"a", &rt_base_t::a}};
}

auto reflect_fields(const rt_derived_t&) {
  return std::tuple{field{"b", &rt_derived_t::b}};
}

auto reflect_bases(const rt_derived_t&) {
  return std::tuple{base<rt_base_t>{}};
}

struct rt_dup_base_t {
  int x = 0;
};

struct rt_dup_derived_t : rt_dup_base_t {
  int x = 1;
};

auto reflect_fields(const rt_dup_base_t&) {
  return std::tuple{field{"x", &rt_dup_base_t::x}};
}

auto reflect_fields(const rt_dup_derived_t&) {
  return std::tuple{field{"x", &rt_dup_derived_t::x}};
}

auto reflect_bases(const rt_dup_derived_t&) {
  return std::tuple{base<rt_dup_base_t>{}};
}

// Compile-time traits: valid hierarchies are unique and inspectable.
static_assert(reflect::engine::has_reflect_bases_v<inh_derived_t>);
static_assert(!reflect::engine::has_reflect_bases_v<inh_base_t>);
static_assert(reflect::engine::field_names_unique_v<inh_derived_t>);
static_assert(!reflect::engine::has_duplicate_field_names_v<inh_derived_t>);
static_assert(reflect::engine::field_names_unique_v<vd_diamond_t>);
static_assert(!reflect::engine::has_duplicate_field_names_v<vd_diamond_t>);
static_assert(reflect::engine::field_names_unique_v<nv_diamond_t>);
static_assert(reflect::engine::field_names_unique_v<lvl3_t>);
static_assert(reflect::engine::field_names_unique_v<mb_derived_t>);
static_assert(reflect::engine::field_names_unique_v<base_only_t>);

// Duplicate fields across bases, base/derived, deep inheritance and own list.
static_assert(reflect::engine::has_duplicate_field_names_v<dup_bases_t>);
static_assert(!reflect::engine::field_names_unique_v<dup_bases_t>);
static_assert(reflect::engine::has_duplicate_field_names_v<dup_own_derived_t>);
static_assert(reflect::engine::has_duplicate_field_names_v<dup_same_t>);
static_assert(reflect::engine::has_duplicate_field_names_v<deep_dup_t>);

// Non-constexpr hooks are not inspectable and are assumed unique at compile
// time; runtime parsing rejects their duplicate names instead.
static_assert(
    reflect::engine::field_names_unique_v<non_constexpr_fields_t>);
static_assert(reflect::engine::field_names_unique_v<rt_base_t>);

// string_view detection follows bases as well as own fields.
static_assert(reflect::engine::contains_string_view_v<sv_base_t>);
static_assert(reflect::engine::contains_string_view_v<sv_derived_t>);
static_assert(reflect::engine::has_string_view_members_v<sv_derived_t>);
static_assert(!reflect::engine::contains_string_view_v<inh_base_t>);
static_assert(!reflect::engine::contains_string_view_v<inh_derived_t>);

// @test inheritance.simple.stringify_order
[[maybe_unused]] static const registrar test_inheritance_simple_stringify{
    "inheritance.simple.stringify_order", [] {
      inh_derived_t input;
      input.id = 7;
      input.tag = "base";
      input.bonus = 3;
      input.score = 2.5;
      check_eq(stringify_of(input),
               std::string{
                   R"({"id":7,"tag":"base","bonus":3,"score":2.5})"});
      input.bonus.reset();
      check_eq(stringify_of(input),
               std::string{
                   R"({"id":7,"tag":"base","bonus":null,"score":2.5})"});
    }};

// @test inheritance.simple.dom_parse
[[maybe_unused]] static const registrar test_inheritance_simple_dom_parse{
    "inheritance.simple.dom_parse", [] {
      const inh_derived_t parsed = dom_parse_ok<inh_derived_t>(
          R"({"id":9,"tag":"hello","bonus":4,"score":1.25})");
      check_eq(parsed.id, 9);
      check_eq(parsed.tag, std::string{"hello"});
      check(parsed.bonus.has_value(), "optional base field present");
      check_eq(*parsed.bonus, 4);
      check_eq(parsed.score, 1.25);
    }};

// @test inheritance.simple.ondemand_parse
[[maybe_unused]] static const registrar test_inheritance_simple_ondemand_parse{
    "inheritance.simple.ondemand_parse", [] {
      const inh_derived_t parsed = ondemand_parse_ok<inh_derived_t>(
          R"({"score":2.0,"tag":"od","id":11,"bonus":null})");
      check_eq(parsed.id, 11);
      check_eq(parsed.tag, std::string{"od"});
      check(!parsed.bonus.has_value(), "null optional base field");
      check_eq(parsed.score, 2.0);
    }};

// @test inheritance.simple.engine_roundtrip
[[maybe_unused]] static const registrar test_inheritance_simple_engine{
    "inheritance.simple.engine_roundtrip", [] {
      inh_derived_t input;
      input.id = 3;
      input.tag = "engine";
      input.bonus = 8;
      input.score = 0.5;
      const document doc = reflect::engine::to_document(input);
      check_eq(doc.root().key_at(0), std::string_view{"id"});
      check_eq(doc.root().key_at(1), std::string_view{"tag"});
      check_eq(doc.root().key_at(2), std::string_view{"bonus"});
      check_eq(doc.root().key_at(3), std::string_view{"score"});
      auto from_doc = reflect::engine::from_document<inh_derived_t>(doc);
      check(from_doc.has_value(), "from_document inherited");
      if (from_doc) {
        check_eq(from_doc->id, 3);
        check_eq(from_doc->tag, std::string{"engine"});
        check_eq(*from_doc->bonus, 8);
        check_eq(from_doc->score, 0.5);
      }
      auto from_val =
          reflect::engine::from_value<inh_derived_t>(doc.root());
      check(from_val.has_value(), "from_value inherited");
      if (from_val) {
        check_eq(from_val->id, 3);
        check_eq(from_val->score, 0.5);
      }
      std::string out;
      reflect::json::stringify_to(out, input);
      check_eq(out, reflect::json::stringify(doc));
    }};

// @test inheritance.simple.optional_base_states
[[maybe_unused]] static const registrar test_inheritance_optional_base{
    "inheritance.simple.optional_base_states", [] {
      const auto absent = dom_parse_ok<inh_derived_t>(
          R"({"id":1,"tag":"t","score":3})");
      check(!absent.bonus.has_value(), "absent optional base field");
      const auto nulled = ondemand_parse_ok<inh_derived_t>(
          R"({"id":1,"tag":"t","bonus":null,"score":3})");
      check(!nulled.bonus.has_value(), "null optional base field");
      const auto present = ondemand_parse_ok<inh_derived_t>(
          R"({"id":1,"tag":"t","bonus":5,"score":3})");
      check(present.bonus.has_value(), "present optional base field");
      check_eq(*present.bonus, 5);
    }};

// @test inheritance.simple.missing_base_field_errors
[[maybe_unused]] static const registrar test_inheritance_missing_base_field{
    "inheritance.simple.missing_base_field_errors", [] {
      const auto dom = dom_parse_error<inh_derived_t>(
          R"({"tag":"t","bonus":1,"score":2})");
      check_eq(dom.code, reflect::engine::error_code::missing_field);
      check_eq(dom.message, std::string{"missing field 'id'"});
      check_eq(dom.path, std::string{"/id"});
      const auto od = ondemand_parse_error<inh_derived_t>(
          R"({"tag":"t","bonus":1,"score":2})");
      check_eq(od.code, reflect::engine::error_code::missing_field);
      check_eq(od.message, std::string{"missing field 'id'"});
      check_eq(od.path, std::string{"/id"});
      const auto own = ondemand_parse_error<inh_derived_t>(
          R"({"id":1,"tag":"t","bonus":1})");
      check_eq(own.code, reflect::engine::error_code::missing_field);
      check_eq(own.message, std::string{"missing field 'score'"});
      check_eq(own.path, std::string{"/score"});
    }};

// @test inheritance.simple.type_error_in_base
[[maybe_unused]] static const registrar test_inheritance_type_error_base{
    "inheritance.simple.type_error_in_base", [] {
      const auto dom = dom_parse_error<inh_derived_t>(
          R"({"id":"nope","tag":"t","bonus":1,"score":2})");
      check_eq(dom.code, reflect::engine::error_code::type_mismatch);
      check_eq(dom.message, std::string{"field 'id': expected integer"});
      check_eq(dom.path, std::string{"/id"});
      const auto od = ondemand_parse_error<inh_derived_t>(
          R"({"id":1,"tag":4,"bonus":1,"score":2})");
      check_eq(od.code, reflect::engine::error_code::type_mismatch);
      check_eq(od.message, std::string{"field 'tag': expected string"});
      check_eq(od.path, std::string{"/tag"});
    }};

// @test inheritance.multilevel.order_and_parse
[[maybe_unused]] static const registrar test_inheritance_multilevel{
    "inheritance.multilevel.order_and_parse", [] {
      lvl3_t input;
      input.a = 1;
      input.b = 2;
      input.c = 3;
      check_eq(stringify_of(input), std::string{R"({"a":1,"b":2,"c":3})"});
      const auto dom =
          dom_parse_ok<lvl3_t>(R"({"c":30,"b":20,"a":10})");
      check_eq(dom.a, 10);
      check_eq(dom.b, 20);
      check_eq(dom.c, 30);
      const auto od =
          ondemand_parse_ok<lvl3_t>(R"({"b":22,"a":11,"c":33})");
      check_eq(od.a, 11);
      check_eq(od.b, 22);
      check_eq(od.c, 33);
      const auto err =
          ondemand_parse_error<lvl3_t>(R"({"a":1,"c":3})");
      check_eq(err.code, reflect::engine::error_code::missing_field);
      check_eq(err.message, std::string{"missing field 'b'"});
      check_eq(err.path, std::string{"/b"});
    }};

// @test inheritance.multibase.order_and_parse
[[maybe_unused]] static const registrar test_inheritance_multibase{
    "inheritance.multibase.order_and_parse", [] {
      mb_derived_t input;
      input.a = 4;
      input.b = 5;
      input.own = 6;
      check_eq(stringify_of(input),
               std::string{R"({"a":4,"b":5,"own":6})"});
      const auto dom =
          dom_parse_ok<mb_derived_t>(R"({"own":60,"b":50,"a":40})");
      check_eq(dom.a, 40);
      check_eq(dom.b, 50);
      check_eq(dom.own, 60);
      const auto od =
          ondemand_parse_ok<mb_derived_t>(R"({"b":51,"own":61,"a":41})");
      check_eq(od.a, 41);
      check_eq(od.b, 51);
      check_eq(od.own, 61);
      const auto err =
          dom_parse_error<mb_derived_t>(R"({"a":1,"b":2})");
      check_eq(err.message, std::string{"missing field 'own'"});
    }};

// @test inheritance.virtual_diamond.serialize_and_parse
[[maybe_unused]] static const registrar test_inheritance_virtual_diamond{
    "inheritance.virtual_diamond.serialize_and_parse", [] {
      vd_diamond_t input;
      input.root = 1;
      input.left = 2;
      input.right = 3;
      input.own = 4;
      check_eq(stringify_of(input),
               std::string{
                   R"({"root":1,"left":2,"right":3,"own":4})"});
      const auto dom = dom_parse_ok<vd_diamond_t>(
          R"({"root":10,"left":20,"right":30,"own":40})");
      check_eq(dom.root, 10);
      check_eq(dom.left, 20);
      check_eq(dom.right, 30);
      check_eq(dom.own, 40);
      const auto od = ondemand_parse_ok<vd_diamond_t>(
          R"({"right":31,"root":11,"own":41,"left":21})");
      check_eq(od.root, 11);
      check_eq(od.left, 21);
      check_eq(od.right, 31);
      check_eq(od.own, 41);
      const auto err = ondemand_parse_error<vd_diamond_t>(
          R"({"left":1,"right":2,"own":3})");
      check_eq(err.message, std::string{"missing field 'root'"});
      check_eq(err.path, std::string{"/root"});
    }};

// @test inheritance.nonvirtual_diamond.first_path_wins
[[maybe_unused]] static const registrar test_inheritance_nonvirtual_diamond{
    "inheritance.nonvirtual_diamond.first_path_wins", [] {
      nv_diamond_t input;
      static_cast<nv_left_t&>(input).shared = 7;
      input.left = 8;
      input.right = 9;
      input.own = 10;
      check_eq(stringify_of(input),
               std::string{
                   R"({"shared":7,"left":8,"right":9,"own":10})"});
      const auto dom = dom_parse_ok<nv_diamond_t>(
          R"({"shared":17,"left":18,"right":19,"own":20})");
      check_eq(static_cast<const nv_left_t&>(dom).shared, 17);
      check_eq(static_cast<const nv_right_t&>(dom).shared, 0);
      check_eq(dom.left, 18);
      check_eq(dom.right, 19);
      check_eq(dom.own, 20);
      const auto od = ondemand_parse_ok<nv_diamond_t>(
          R"({"shared":27,"left":28,"right":29,"own":30})");
      const nv_left_t& left_view = static_cast<const nv_left_t&>(od);
      const nv_right_t& right_view = static_cast<const nv_right_t&>(od);
      check_eq(left_view.shared, 27);
      check_eq(left_view.left, 28);
      check_eq(right_view.shared, 0);
      check_eq(right_view.right, 29);
      check_eq(od.own, 30);
      const auto err = dom_parse_error<nv_diamond_t>(
          R"({"left":1,"right":2,"own":3})");
      check_eq(err.message, std::string{"missing field 'shared'"});
    }};

// @test inheritance.empty_and_base_only
[[maybe_unused]] static const registrar test_inheritance_empty_and_base_only{
    "inheritance.empty_and_base_only", [] {
      empty_derived_t empty_derived;
      empty_derived.value = 12;
      check_eq(stringify_of(empty_derived), std::string{R"({"value":12})"});
      const auto parsed = dom_parse_ok<empty_derived_t>(
          R"({"value":13})");
      check_eq(parsed.value, 13);
      const auto od = ondemand_parse_ok<empty_derived_t>(
          R"({"value":14})");
      check_eq(od.value, 14);

      base_only_t only;
      only.id = 21;
      only.tag = "only";
      only.bonus = std::nullopt;
      check_eq(stringify_of(only),
               std::string{R"({"id":21,"tag":"only","bonus":null})"});
      const auto dom_only = dom_parse_ok<base_only_t>(
          R"({"id":22,"tag":"dom","bonus":2})");
      check_eq(dom_only.id, 22);
      check_eq(dom_only.tag, std::string{"dom"});
      check_eq(*dom_only.bonus, 2);
      const auto od_only = ondemand_parse_ok<base_only_t>(
          R"({"id":23,"tag":"od","bonus":3})");
      check_eq(od_only.id, 23);
      check_eq(od_only.tag, std::string{"od"});
      check_eq(*od_only.bonus, 3);
      const auto err = ondemand_parse_error<base_only_t>(R"({"id":1})");
      check_eq(err.message, std::string{"missing field 'tag'"});
    }};

// @test inheritance.nested_containers
[[maybe_unused]] static const registrar test_inheritance_nested_containers{
    "inheritance.nested_containers", [] {
      inh_holder_t holder;
      holder.item.id = 1;
      holder.item.tag = "one";
      holder.item.bonus = 10;
      holder.item.score = 1.5;
      inh_derived_t second;
      second.id = 2;
      second.tag = "two";
      second.score = 2.5;
      holder.items.push_back(holder.item);
      holder.items.push_back(second);
      holder.maybe = second;
      check_eq(
          stringify_of(holder),
          std::string{
              R"({"item":{"id":1,"tag":"one","bonus":10,"score":1.5},)"
              R"("items":[{"id":1,"tag":"one","bonus":10,"score":1.5},)"
              R"({"id":2,"tag":"two","bonus":null,"score":2.5}],)"
              R"("maybe":{"id":2,"tag":"two","bonus":null,"score":2.5}})"});
      const std::string text = R"json({
        "item": {"id": 3, "tag": "three", "bonus": 30, "score": 3.5},
        "items": [
          {"id": 4, "tag": "four", "score": 4.5},
          {"id": 5, "tag": "five", "bonus": 50, "score": 5.5}
        ],
        "maybe": null
      })json";
      const auto dom = dom_parse_ok<inh_holder_t>(text);
      check_eq(dom.item.id, 3);
      check_eq(dom.item.tag, std::string{"three"});
      check_eq(*dom.item.bonus, 30);
      check_eq(dom.items.size(), std::size_t{2});
      check_eq(dom.items[0].tag, std::string{"four"});
      check(!dom.items[0].bonus.has_value(), "optional absent in vector");
      check_eq(dom.items[1].id, 5);
      check(!dom.maybe.has_value(), "optional inherited struct null");
      const auto od = ondemand_parse_ok<inh_holder_t>(text);
      check_eq(od.item.id, 3);
      check_eq(od.item.score, 3.5);
      check_eq(od.items.size(), std::size_t{2});
      check_eq(od.items[1].bonus.has_value(), true);
      check_eq(*od.items[1].bonus, 50);
      check(!od.maybe.has_value(), "on-demand optional null");
    }};

// @test inheritance.nested_containers.vector_diamond
[[maybe_unused]] static const registrar test_inheritance_vector_diamond{
    "inheritance.nested_containers.vector_diamond", [] {
      const auto parsed = dom_parse_ok<vd_holder_t>(
          R"({"diamonds":[{"root":1,"left":2,"right":3,"own":4},)"
          R"({"root":5,"left":6,"right":7,"own":8}]})");
      check_eq(parsed.diamonds.size(), std::size_t{2});
      check_eq(parsed.diamonds[0].root, 1);
      check_eq(parsed.diamonds[0].own, 4);
      check_eq(parsed.diamonds[1].left, 6);
      check_eq(parsed.diamonds[1].right, 7);
      const auto od = ondemand_parse_ok<vd_holder_t>(
          R"({"diamonds":[{"root":9,"left":10,"right":11,"own":12}]})");
      check_eq(od.diamonds.size(), std::size_t{1});
      check_eq(od.diamonds[0].root, 9);
      check_eq(od.diamonds[0].own, 12);
    }};

// @test inheritance.paths.get_and_get_path
[[maybe_unused]] static const registrar test_inheritance_paths{
    "inheritance.paths.get_and_get_path", [] {
      const std::string text = R"({
        "item": {"id": 31, "tag": "item", "bonus": 32, "score": 1.5},
        "items": [],
        "maybe": {"id": 41, "tag": "maybe", "score": 2.5}
      })";
      const auto dom_doc = reflect::json::parse(text);
      check(dom_doc.has_value(), "DOM parse");
      if (dom_doc) {
        auto item = reflect::json::get<inh_derived_t>(*dom_doc, "item");
        check(item.has_value(), "DOM get<T>(doc, key)");
        if (item) {
          check_eq(item->id, 31);
          check_eq(item->tag, std::string{"item"});
          check_eq(item->score, 1.5);
        }
        auto item_path =
            reflect::json::get_path<inh_derived_t>(*dom_doc, "/item");
        check(item_path.has_value(), "DOM get_path<T>");
        if (item_path) {
          check_eq(item_path->id, 31);
          check_eq(item_path->bonus.has_value(), true);
          check_eq(*item_path->bonus, 32);
        }
        auto base_scalar =
            reflect::json::get_path<int>(*dom_doc, "/item/id");
        check(base_scalar.has_value(), "pointer reads base field");
        if (base_scalar) {
          check_eq(*base_scalar, 31);
        }
        auto maybe_path =
            reflect::json::get_path<inh_derived_t>(*dom_doc, "/maybe");
        check(maybe_path.has_value(), "get_path optional absent base field");
        if (maybe_path) {
          check_eq(maybe_path->id, 41);
          check(!maybe_path->bonus.has_value(), "absent optional");
        }
      }
      const auto od_doc = reflect::json::ondemand::parse(text);
      check(od_doc.has_value(), "on-demand parse");
      if (od_doc) {
        auto item = od_doc->get<inh_derived_t>("item");
        check(item.has_value(), "on-demand get<T>(key)");
        if (item) {
          check_eq(item->id, 31);
          check_eq(item->score, 1.5);
        }
        auto item_path = od_doc->get_path<inh_derived_t>("/item");
        check(item_path.has_value(), "on-demand get_path<T>");
        if (item_path) {
          check_eq(item_path->tag, std::string{"item"});
          check_eq(*item_path->bonus, 32);
        }
      }
    }};

// @test inheritance.paths.nested_error_paths
[[maybe_unused]] static const registrar test_inheritance_nested_error_paths{
    "inheritance.paths.nested_error_paths", [] {
      const auto dom = dom_parse_error<inh_holder_t>(
          R"({"item":{"tag":"t","score":1},"items":[],"maybe":null})");
      check_eq(dom.code, reflect::engine::error_code::missing_field);
      check(dom.message.find("field 'item'") != std::string::npos,
            "DOM error names containing field");
      check(dom.message.find("missing field 'id'") != std::string::npos,
            "DOM error names missing base field");
      check_eq(dom.path, std::string{"/item/id"});
      const auto od = ondemand_parse_error<inh_holder_t>(
          R"({"item":{"id":1,"tag":"t","score":1},)"
          R"("items":[{"id":2,"tag":"t2","score":"bad"}],"maybe":null})");
      check_eq(od.code, reflect::engine::error_code::type_mismatch);
      check(od.message.find("field 'items'") != std::string::npos,
            "on-demand error names vector field");
      check(od.message.find("field 'score': expected number") !=
                std::string::npos,
            "on-demand error names inherited field");
      check_eq(od.path, std::string{"/items/0/score"});

      const auto doc = reflect::json::parse(
          R"({"item":{"tag":"t","score":1},"items":[],"maybe":null})");
      check(doc.has_value(), "DOC parse");
      if (doc) {
        auto item = reflect::json::get_path<inh_derived_t>(*doc, "/item");
        check(!item.has_value(), "get_path missing base field fails");
        if (!item) {
          check_eq(item.error().code,
                   reflect::engine::error_code::missing_field);
          check_eq(item.error().message,
                   std::string{"missing field 'id'"});
          check_eq(item.error().path, std::string{"/item/id"});
        }
      }
      const auto od_doc = reflect::json::ondemand::parse(
          R"({"item":{"id":1,"tag":"t","score":1},)"
          R"("items":[],"maybe":null})");
      check(od_doc.has_value(), "ondemand doc parse");
      if (od_doc) {
        auto item = od_doc->get_path<inh_derived_t>("/item");
        check(item.has_value(), "valid inherited get_path");
        if (item) {
          check_eq(item->id, 1);
        }
      }
    }};

// @test inheritance.string_view_trait_base
[[maybe_unused]] static const registrar test_inheritance_string_view_trait{
    "inheritance.string_view_trait_base", [] {
      sv_base_t base_value;
      base_value.text = "view";
      const document doc = reflect::engine::to_document(base_value);
      check_eq(reflect::json::stringify(doc),
               std::string{R"({"text":"view"})"});
      sv_derived_t derived;
      derived.text = "base-view";
      derived.count = 4;
      const document derived_doc = reflect::engine::to_document(derived);
      check_eq(reflect::json::stringify(derived_doc),
               std::string{R"({"text":"base-view","count":4})"});
      // string_view members are read through a live document.
      auto from_doc =
          reflect::engine::from_document<sv_derived_t>(derived_doc);
      check(from_doc.has_value(), "from_document string_view via base");
      if (from_doc) {
        check_eq(from_doc->text, std::string_view{"base-view"});
        check_eq(from_doc->count, 4);
      }
    }};

// @test inheritance.nonconstexpr_hooks_valid
[[maybe_unused]] static const registrar test_inheritance_nonconstexpr_hooks{
    "inheritance.nonconstexpr_hooks_valid", [] {
      rt_derived_t input;
      input.a = 1;
      input.b = 2;
      check_eq(stringify_of(input), std::string{R"({"a":1,"b":2})"});
      const auto dom =
          dom_parse_ok<rt_derived_t>(R"({"a":3,"b":4})");
      check_eq(dom.a, 3);
      check_eq(dom.b, 4);
      const auto od =
          ondemand_parse_ok<rt_derived_t>(R"({"b":6,"a":5})");
      check_eq(od.a, 5);
      check_eq(od.b, 6);
      const non_constexpr_fields_t plain = dom_parse_ok<non_constexpr_fields_t>(
          R"({"a":7})");
      check_eq(plain.a, 7);
    }};

// @test inheritance.nonconstexpr_duplicate_runtime_error
[[maybe_unused]] static const registrar test_inheritance_runtime_duplicate{
    "inheritance.nonconstexpr_duplicate_runtime_error", [] {
      const auto dom =
          dom_parse_error<rt_dup_derived_t>(R"({"x":1})");
      check_eq(dom.code, reflect::engine::error_code::duplicate_key);
      check_eq(dom.message,
               std::string{"duplicate reflected field name 'x'"});
      check_eq(dom.path, std::string{"/x"});
      const auto od =
          ondemand_parse_error<rt_dup_derived_t>(R"({"x":1})");
      check_eq(od.code, reflect::engine::error_code::duplicate_key);
      check_eq(od.message,
               std::string{"duplicate reflected field name 'x'"});
      check_eq(od.path, std::string{"/x"});
    }};

// @test inheritance.extra_fields_and_unknown
[[maybe_unused]] static const registrar test_inheritance_extra_fields{
    "inheritance.extra_fields_and_unknown", [] {
      const inh_derived_t dom = dom_parse_ok<inh_derived_t>(
          R"({"id":1,"tag":"t","bonus":2,"score":3,"extra":[1,2,3]})");
      check_eq(dom.id, 1);
      check_eq(dom.score, 3.0);
      const inh_derived_t od = ondemand_parse_ok<inh_derived_t>(
          R"({"meta":{"x":true},"score":4,"id":2,"tag":"u","extra":null})");
      check_eq(od.id, 2);
      check_eq(od.tag, std::string{"u"});
      check_eq(od.score, 4.0);
    }};

// @test inheritance.from_value_and_get_root
[[maybe_unused]] static const registrar test_inheritance_from_value_root{
    "inheritance.from_value_and_get_root", [] {
      const auto doc = reflect::json::parse(
          R"({"id":15,"tag":"root","bonus":16,"score":1.0})");
      check(doc.has_value(), "document parse");
      if (!doc) {
        return;
      }
      auto dom_get = reflect::json::get<inh_derived_t>(*doc);
      check(dom_get.has_value(), "DOM get<T>(doc)");
      if (dom_get) {
        check_eq(dom_get->id, 15);
        check_eq(*dom_get->bonus, 16);
      }
      auto dom_value = reflect::json::get<inh_derived_t>(doc->root());
      check(dom_value.has_value(), "DOM get<T>(value)");
      if (dom_value) {
        check_eq(dom_value->score, 1.0);
      }
      const auto od_doc = reflect::json::ondemand::parse(
          R"({"id":25,"tag":"odroot","bonus":26,"score":2.0})");
      check(od_doc.has_value(), "on-demand document parse");
      if (!od_doc) {
        return;
      }
      auto od_root = od_doc->root().get<inh_derived_t>();
      check(od_root.has_value(), "on-demand root get<T>");
      if (od_root) {
        check_eq(od_root->id, 25);
        check_eq(*od_root->bonus, 26);
        check_eq(od_root->tag, std::string{"odroot"});
      }
    }};

// @test inheritance.type_mismatch_root
[[maybe_unused]] static const registrar test_inheritance_type_mismatch_root{
    "inheritance.type_mismatch_root", [] {
      const auto dom = dom_parse_error<inh_derived_t>(R"([1,2])");
      check_eq(dom.code, reflect::engine::error_code::type_mismatch);
      check_eq(dom.message, std::string{"expected object"});
      const auto od = ondemand_parse_error<inh_derived_t>(R"("x")");
      check_eq(od.code, reflect::engine::error_code::type_mismatch);
      check_eq(od.message, std::string{"expected object"});
    }};

}  // namespace
