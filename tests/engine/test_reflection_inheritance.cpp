#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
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

template <class T>
T document_extract_ok(std::string_view input) {
  auto doc = reflect::json::parse(input);
  if (!doc) {
    fail("expected document parse success for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(doc.error()));
  }
  auto parsed = reflect::engine::from_document<T>(*doc);
  if (!parsed) {
    fail("expected from_document success for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
reflect::engine::error document_extract_error(std::string_view input) {
  auto doc = reflect::json::parse(input);
  if (!doc) {
    fail("expected document parse success for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(doc.error()));
  }
  auto parsed = reflect::engine::from_document<T>(*doc);
  if (parsed) {
    fail("expected from_document failure for " + reflect::test::quote(input));
  }
  return parsed.error();
}

template <class T>
const T& required_value(const std::optional<T>& value,
                        std::string_view label) {
  if (!value.has_value()) {
    fail("expected optional '" + std::string{label} + "' to be present");
  }
  return *value;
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

struct sv_holder_t {
  sv_derived_t item;
};

constexpr auto reflect_fields(const sv_holder_t&) {
  return std::tuple{field{"item", &sv_holder_t::item}};
}

// Mixed-access diamond: the shared base is public through ma_left_t and
// protected through ma_right_t. Only the public path can list the base in
// reflect_bases (the cast to a protected base is not accessible in the
// library); ma_right_t omits it and contributes only its own field, so the
// base still appears once through ma_left_t.
struct ma_base_t {
  int base_value = 0;
};

struct ma_left_t : virtual public ma_base_t {
  int left_value = 0;
};

struct ma_right_t : virtual protected ma_base_t {
  int right_value = 0;

  int peek_base_value() const { return base_value; }
};

struct ma_diamond_t : public ma_left_t, public ma_right_t {
  int own_value = 0;
};

constexpr auto reflect_fields(const ma_base_t&) {
  return std::tuple{field{"base_value", &ma_base_t::base_value}};
}

constexpr auto reflect_fields(const ma_left_t&) {
  return std::tuple{field{"left_value", &ma_left_t::left_value}};
}

constexpr auto reflect_fields(const ma_right_t&) {
  return std::tuple{field{"right_value", &ma_right_t::right_value}};
}

constexpr auto reflect_fields(const ma_diamond_t&) {
  return std::tuple{field{"own_value", &ma_diamond_t::own_value}};
}

constexpr auto reflect_bases(const ma_left_t&) {
  return std::tuple{base<ma_base_t>{}};
}

constexpr auto reflect_bases(const ma_diamond_t&) {
  return std::tuple{base<ma_left_t>{}, base<ma_right_t>{}};
}

// A non-public base cannot be listed in reflect_bases (the cast would not be
// accessible in the library); omitting it keeps only public bases in the view.
struct private_base_t {
  int hidden = 0;
};

struct public_base_t {
  int visible = 0;
};

struct private_derived_t : private private_base_t, public public_base_t {
  int shown = 0;

  int hidden_value() const { return hidden; }

  void set_hidden_value(int value) { hidden = value; }
};

constexpr auto reflect_fields(const public_base_t&) {
  return std::tuple{field{"visible", &public_base_t::visible}};
}

constexpr auto reflect_fields(const private_derived_t&) {
  return std::tuple{field{"shown", &private_derived_t::shown}};
}

constexpr auto reflect_bases(const private_derived_t&) {
  return std::tuple{base<public_base_t>{}};
}

// Repeated base type entries and an explicitly listed indirect base are both
// visited once by type identity.
struct repeat_base_t {
  int x = 0;
};

struct repeat_direct_t : repeat_base_t {
  int y = 0;
};

struct repeat_indirect_t : repeat_direct_t {
  int z = 0;
};

constexpr auto reflect_fields(const repeat_base_t&) {
  return std::tuple{field{"x", &repeat_base_t::x}};
}

constexpr auto reflect_fields(const repeat_direct_t&) {
  return std::tuple{field{"y", &repeat_direct_t::y}};
}

constexpr auto reflect_fields(const repeat_indirect_t&) {
  return std::tuple{field{"z", &repeat_indirect_t::z}};
}

constexpr auto reflect_bases(const repeat_direct_t&) {
  return std::tuple{base<repeat_base_t>{}, base<repeat_base_t>{}};
}

constexpr auto reflect_bases(const repeat_indirect_t&) {
  return std::tuple{base<repeat_direct_t>{}, base<repeat_base_t>{}};
}

// Deep virtual diamond where the shared virtual base itself has a base.
struct dv_root_t {
  int deep = 0;
};

struct dv_base_t : dv_root_t {
  int root = 0;
};

struct dv_left_t : virtual dv_base_t {
  int left = 0;
};

struct dv_right_t : virtual dv_base_t {
  int right = 0;
};

struct dv_diamond_t : dv_left_t, dv_right_t {
  int own = 0;
};

constexpr auto reflect_fields(const dv_root_t&) {
  return std::tuple{field{"deep", &dv_root_t::deep}};
}

constexpr auto reflect_fields(const dv_base_t&) {
  return std::tuple{field{"root", &dv_base_t::root}};
}

constexpr auto reflect_fields(const dv_left_t&) {
  return std::tuple{field{"left", &dv_left_t::left}};
}

constexpr auto reflect_fields(const dv_right_t&) {
  return std::tuple{field{"right", &dv_right_t::right}};
}

constexpr auto reflect_fields(const dv_diamond_t&) {
  return std::tuple{field{"own", &dv_diamond_t::own}};
}

constexpr auto reflect_bases(const dv_base_t&) {
  return std::tuple{base<dv_root_t>{}};
}

constexpr auto reflect_bases(const dv_left_t&) {
  return std::tuple{base<dv_base_t>{}};
}

constexpr auto reflect_bases(const dv_right_t&) {
  return std::tuple{base<dv_base_t>{}};
}

constexpr auto reflect_bases(const dv_diamond_t&) {
  return std::tuple{base<dv_left_t>{}, base<dv_right_t>{}};
}

// Nested structs and containers of inherited members.
struct record_addr_t {
  std::string city;
  std::vector<int> codes;
};

struct record_base_t {
  record_addr_t address;
  std::vector<int> tags;
  std::optional<record_addr_t> secondary;
};

struct record_derived_t : record_base_t {
  int id = 0;
};

constexpr auto reflect_fields(const record_addr_t&) {
  return std::tuple{
      field{"city", &record_addr_t::city},
      field{"codes", &record_addr_t::codes},
  };
}

constexpr auto reflect_fields(const record_base_t&) {
  return std::tuple{
      field{"address", &record_base_t::address},
      field{"tags", &record_base_t::tags},
      field{"secondary", &record_base_t::secondary},
  };
}

constexpr auto reflect_fields(const record_derived_t&) {
  return std::tuple{field{"id", &record_derived_t::id}};
}

constexpr auto reflect_bases(const record_derived_t&) {
  return std::tuple{base<record_base_t>{}};
}

struct base_only_holder_t {
  std::vector<base_only_t> items;
  std::optional<base_only_t> maybe;
};

constexpr auto reflect_fields(const base_only_holder_t&) {
  return std::tuple{
      field{"items", &base_only_holder_t::items},
      field{"maybe", &base_only_holder_t::maybe},
  };
}

// Field names that need JSON pointer escaping.
struct escaped_base_t {
  int slash = 0;
  int tilde = 0;
};

struct escaped_derived_t : escaped_base_t {
  int own = 0;
};

constexpr auto reflect_fields(const escaped_base_t&) {
  return std::tuple{
      field{"a/b", &escaped_base_t::slash},
      field{"c~d", &escaped_base_t::tilde},
  };
}

constexpr auto reflect_fields(const escaped_derived_t&) {
  return std::tuple{field{"own", &escaped_derived_t::own}};
}

constexpr auto reflect_bases(const escaped_derived_t&) {
  return std::tuple{base<escaped_base_t>{}};
}

// Explicitly empty reflect_bases tuple: the type still takes the inherited
// traversal path.
struct empty_bases_t : empty_base_t {
  int value = 0;
};

constexpr auto reflect_fields(const empty_bases_t&) {
  return std::tuple{field{"value", &empty_bases_t::value}};
}

constexpr auto reflect_bases(const empty_bases_t&) {
  return std::tuple<>{};
}

// An empty base with no reflection hook at all, plus a derived type that has
// nothing to serialize beyond that base.
struct hollow_base_t {};

struct hollow_derived_t : hollow_base_t {
  int value = 0;
};

constexpr auto reflect_fields(const hollow_derived_t&) {
  return std::tuple{field{"value", &hollow_derived_t::value}};
}

constexpr auto reflect_bases(const hollow_derived_t&) {
  return std::tuple{base<hollow_base_t>{}};
}

struct hollow_only_t : hollow_base_t {};

constexpr auto reflect_bases(const hollow_only_t&) {
  return std::tuple{base<hollow_base_t>{}};
}

struct hollow_holder_t {
  std::vector<hollow_only_t> items;
  std::optional<hollow_only_t> maybe;
  std::map<std::string, hollow_only_t> named;
};

constexpr auto reflect_fields(const hollow_holder_t&) {
  return std::tuple{
      field{"items", &hollow_holder_t::items},
      field{"maybe", &hollow_holder_t::maybe},
      field{"named", &hollow_holder_t::named},
  };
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

// Self-base and cyclic reflect_bases hooks are rejected at compile time by
// static_assert in field_names_unique_v/serialization/parsing traversal; only
// hook detection is observable without a compile-fail test.
struct self_base_t {
  int value = 0;
};

[[maybe_unused]] constexpr auto reflect_fields(const self_base_t&) {
  return std::tuple{field{"value", &self_base_t::value}};
}

[[maybe_unused]] constexpr auto reflect_bases(const self_base_t&) {
  return std::tuple{base<self_base_t>{}};
}

struct cycle_a_t {
  int a = 0;
};

struct cycle_b_t : cycle_a_t {
  int b = 0;
};

[[maybe_unused]] constexpr auto reflect_fields(const cycle_a_t&) {
  return std::tuple{field{"a", &cycle_a_t::a}};
}

[[maybe_unused]] constexpr auto reflect_fields(const cycle_b_t&) {
  return std::tuple{field{"b", &cycle_b_t::b}};
}

[[maybe_unused]] constexpr auto reflect_bases(const cycle_a_t&) {
  return std::tuple{base<cycle_b_t>{}};
}

[[maybe_unused]] constexpr auto reflect_bases(const cycle_b_t&) {
  return std::tuple{base<cycle_a_t>{}};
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

struct rt_dup_own_t {
  int a = 0;
  int b = 0;
};

auto reflect_fields(const rt_dup_own_t&) {
  return std::tuple{
      field{"same", &rt_dup_own_t::a},
      field{"same", &rt_dup_own_t::b},
  };
}

// Empty base list still selects the inherited traversal path, where runtime
// duplicate detection rejects the duplicate own field names.
auto reflect_bases(const rt_dup_own_t&) { return std::tuple<>{}; }

struct rt_dup_bases_a_t {
  int x = 0;
};

struct rt_dup_bases_b_t {
  int x = 0;
};

struct rt_dup_bases_t : rt_dup_bases_a_t, rt_dup_bases_b_t {
  int own = 0;
};

auto reflect_fields(const rt_dup_bases_a_t&) {
  return std::tuple{field{"x", &rt_dup_bases_a_t::x}};
}

auto reflect_fields(const rt_dup_bases_b_t&) {
  return std::tuple{field{"x", &rt_dup_bases_b_t::x}};
}

auto reflect_fields(const rt_dup_bases_t&) {
  return std::tuple{field{"own", &rt_dup_bases_t::own}};
}

auto reflect_bases(const rt_dup_bases_t&) {
  return std::tuple{base<rt_dup_bases_a_t>{}, base<rt_dup_bases_b_t>{}};
}

struct rt_deep_dup_t : rt_derived_t {
  int a = 2;
};

auto reflect_fields(const rt_deep_dup_t&) {
  return std::tuple{field{"a", &rt_deep_dup_t::a}};
}

auto reflect_bases(const rt_deep_dup_t&) {
  return std::tuple{base<rt_derived_t>{}};
}

struct rt_dup_holder_t {
  std::vector<rt_dup_derived_t> items;
  std::optional<rt_deep_dup_t> maybe;
  std::map<std::string, rt_dup_derived_t> named;
};

constexpr auto reflect_fields(const rt_dup_holder_t&) {
  return std::tuple{
      field{"items", &rt_dup_holder_t::items},
      field{"maybe", &rt_dup_holder_t::maybe},
      field{"named", &rt_dup_holder_t::named},
  };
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
// Non-constexpr hooks are not inspectable, so duplicate shapes still report
// unique at compile time and are rejected by the runtime fallback instead.
static_assert(reflect::engine::field_names_unique_v<rt_dup_derived_t>);
static_assert(reflect::engine::field_names_unique_v<rt_deep_dup_t>);
static_assert(reflect::engine::field_names_unique_v<rt_dup_own_t>);
static_assert(reflect::engine::field_names_unique_v<rt_dup_bases_t>);
static_assert(reflect::engine::field_names_unique_v<rt_dup_holder_t>);
static_assert(reflect::engine::has_reflect_bases_v<rt_dup_own_t>);
// Self-base and cyclic hooks are detected; traversing them is ill-formed by
// the compile-time cycle static_assert, so no runtime serialization exists.
static_assert(reflect::engine::has_reflect_bases_v<self_base_t>);
static_assert(reflect::engine::has_reflect_bases_v<cycle_a_t>);
static_assert(reflect::engine::has_reflect_bases_v<cycle_b_t>);
static_assert(reflect::engine::has_reflect_bases_v<hollow_only_t>);
static_assert(reflect::engine::field_names_unique_v<hollow_only_t>);
static_assert(reflect::engine::field_names_unique_v<hollow_holder_t>);
static_assert(!reflect::engine::contains_string_view_v<hollow_only_t>);
static_assert(reflect::engine::detail::reflection_supported<hollow_only_t>());
static_assert(reflect::engine::detail::reflection_supported_v<hollow_only_t>);
static_assert(reflect::engine::detail::reflection_supported_v<inh_derived_t>);
static_assert(!reflect::engine::detail::reflection_supported_v<int*>);
static_assert(reflect::engine::has_reflect_bases_v<hollow_derived_t>);
static_assert(reflect::engine::field_names_unique_v<hollow_derived_t>);
static_assert(reflect::engine::detail::reflection_supported<hollow_derived_t>());
static_assert(!reflect::engine::has_duplicate_field_names_v<ma_diamond_t>);
static_assert(reflect::engine::field_names_unique_v<ma_diamond_t>);
static_assert(reflect::engine::has_reflect_bases_v<ma_left_t>);
static_assert(!reflect::engine::has_reflect_bases_v<ma_right_t>);
static_assert(reflect::engine::field_names_unique_v<private_derived_t>);
static_assert(reflect::engine::field_names_unique_v<repeat_direct_t>);
static_assert(reflect::engine::field_names_unique_v<repeat_indirect_t>);
static_assert(reflect::engine::field_names_unique_v<dv_diamond_t>);
static_assert(reflect::engine::field_names_unique_v<record_derived_t>);
static_assert(reflect::engine::field_names_unique_v<escaped_derived_t>);
static_assert(reflect::engine::has_reflect_bases_v<empty_bases_t>);

// string_view detection follows bases as well as own fields.
static_assert(reflect::engine::contains_string_view_v<sv_base_t>);
static_assert(reflect::engine::contains_string_view_v<sv_derived_t>);
static_assert(reflect::engine::has_string_view_members_v<sv_derived_t>);
static_assert(!reflect::engine::contains_string_view_v<inh_base_t>);
static_assert(!reflect::engine::contains_string_view_v<inh_derived_t>);
static_assert(reflect::engine::contains_string_view_v<std::optional<sv_derived_t>>);
static_assert(reflect::engine::contains_string_view_v<std::vector<sv_derived_t>>);
static_assert(reflect::engine::contains_string_view_v<sv_holder_t>);
static_assert(!reflect::engine::contains_string_view_v<std::optional<inh_derived_t>>);
static_assert(!reflect::engine::contains_string_view_v<std::vector<inh_derived_t>>);
// Traits strip cv/ref qualifiers before inspecting the hierarchy.
static_assert(reflect::engine::has_reflect_bases_v<const inh_derived_t&>);
static_assert(reflect::engine::field_names_unique_v<const inh_derived_t&>);
static_assert(reflect::engine::has_duplicate_field_names_v<const dup_bases_t&>);
static_assert(reflect::engine::contains_string_view_v<const sv_derived_t&>);
static_assert(
    reflect::engine::contains_string_view_v<const std::vector<sv_derived_t>&>);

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
      check_eq(required_value(parsed.bonus, "parsed.bonus"), 4);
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
        check_eq(required_value(from_doc->bonus, "from_doc->bonus"), 8);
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
      check_eq(required_value(present.bonus, "present.bonus"), 5);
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
      check_eq(required_value(dom_only.bonus, "dom_only.bonus"), 2);
      const auto od_only = ondemand_parse_ok<base_only_t>(
          R"({"id":23,"tag":"od","bonus":3})");
      check_eq(od_only.id, 23);
      check_eq(od_only.tag, std::string{"od"});
      check_eq(required_value(od_only.bonus, "od_only.bonus"), 3);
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
      check_eq(required_value(dom.item.bonus, "dom.item.bonus"), 30);
      check_eq(dom.items.size(), std::size_t{2});
      check_eq(dom.items[0].tag, std::string{"four"});
      check(!dom.items[0].bonus.has_value(), "optional absent in vector");
      check_eq(dom.items[1].id, 5);
      check(!dom.maybe.has_value(), "optional inherited struct null");
      const auto od = ondemand_parse_ok<inh_holder_t>(text);
      check_eq(od.item.id, 3);
      check_eq(od.item.score, 3.5);
      check_eq(od.items.size(), std::size_t{2});
      check_eq(
          required_value(od.items[1].bonus, "od.items[1].bonus"), 50);
      check(!od.maybe.has_value(), "on-demand optional null");
    }};

// @test inheritance.optional_inherited.absent_and_error
[[maybe_unused]] static const registrar test_inheritance_optional_inherited{
    "inheritance.optional_inherited.absent_and_error", [] {
      const std::string absent_text =
          R"({"item":{"id":1,"tag":"t","score":1.5},"items":[]})";
      const auto dom_absent = dom_parse_ok<inh_holder_t>(absent_text);
      check_eq(dom_absent.item.id, 1);
      check(!dom_absent.maybe.has_value(),
            "omitted optional inherited DOM");
      const auto od_absent = ondemand_parse_ok<inh_holder_t>(absent_text);
      check_eq(od_absent.item.id, 1);
      check(!od_absent.maybe.has_value(),
            "omitted optional inherited on-demand");

      const std::string bad_text =
          R"({"item":{"id":1,"tag":"t","score":1.5},"items":[],)"
          R"("maybe":{"tag":"m","score":2.5}})";
      const auto dom = dom_parse_error<inh_holder_t>(bad_text);
      check_eq(dom.code, reflect::engine::error_code::missing_field);
      check(dom.message.find("field 'maybe'") != std::string::npos,
            "DOM optional error names containing field");
      check(dom.message.find("missing field 'id'") != std::string::npos,
            "DOM optional error names missing base field");
      check_eq(dom.path, std::string{"/maybe/id"});
      const auto od = ondemand_parse_error<inh_holder_t>(bad_text);
      check_eq(od.code, reflect::engine::error_code::missing_field);
      check_eq(od.path, std::string{"/maybe/id"});
      const std::size_t maybe_brace =
          bad_text.find('{', bad_text.find("\"maybe\""));
      check_eq(od.offset, maybe_brace);
      check_eq(od.line, std::uint32_t{1});
      check_eq(od.column, static_cast<std::uint32_t>(maybe_brace + 1));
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
          check_eq(required_value(item_path->bonus, "item_path->bonus"), 32);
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
          check_eq(required_value(item_path->bonus, "item_path->bonus"), 32);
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
      const auto od_missing_doc = reflect::json::ondemand::parse(
          R"({"item":{"tag":"t","score":1},"items":[],"maybe":null})");
      check(od_missing_doc.has_value(), "ondemand missing doc parse");
      if (od_missing_doc) {
        auto item = od_missing_doc->get_path<inh_derived_t>("/item");
        check(!item.has_value(), "ondemand get_path missing base field fails");
        if (!item) {
          check_eq(item.error().code,
                   reflect::engine::error_code::missing_field);
          check_eq(item.error().message,
                   std::string{"missing field 'id'"});
          check_eq(item.error().path, std::string{"/item/id"});
        }
        auto keyed = od_missing_doc->get<inh_derived_t>("item");
        check(!keyed.has_value(), "ondemand get(key) missing base field fails");
        if (!keyed) {
          check_eq(keyed.error().code,
                   reflect::engine::error_code::missing_field);
          check_eq(keyed.error().path, std::string{"/item/id"});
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
      check_eq(dom.offset, std::size_t{0});
      check_eq(od.offset, std::size_t{0});

      const auto dom_bases =
          dom_parse_error<rt_dup_bases_t>(R"({"x":1,"own":2})");
      check_eq(dom_bases.code, reflect::engine::error_code::duplicate_key);
      check_eq(dom_bases.message,
               std::string{"duplicate reflected field name 'x'"});
      check_eq(dom_bases.path, std::string{"/x"});
      check_eq(dom_bases.offset, std::size_t{0});
      const auto od_bases =
          ondemand_parse_error<rt_dup_bases_t>(R"({"x":1,"own":2})");
      check_eq(od_bases.code, reflect::engine::error_code::duplicate_key);
      check_eq(od_bases.message,
               std::string{"duplicate reflected field name 'x'"});
      check_eq(od_bases.path, std::string{"/x"});
      check_eq(od_bases.offset, std::size_t{0});

      static_assert(
          std::is_same_v<reflect::json::ondemand::base<rt_base_t>,
                         reflect::engine::base<rt_base_t>>);
      static_assert(
          std::is_same_v<reflect::json::ondemand::base_descriptor<rt_base_t>,
                         reflect::engine::base_descriptor<rt_base_t>>);
      const rt_dup_derived_t duplicate_value{};
      reflect::json::builder duplicate_builder;
      duplicate_builder.value(duplicate_value);
      check(duplicate_builder.failed(),
            "builder rejects duplicate reflected field names");
      if (duplicate_builder.failed()) {
        check_eq(duplicate_builder.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{duplicate_builder.error().message},
                 std::string_view{"duplicate reflected field name 'x'"});
      }

      // Direct to_document/stringify have no error channel; with
      // non-constexpr hooks they keep both declared fields deterministically.
      const std::string duplicate_json = stringify_of(duplicate_value);
      check_eq(duplicate_json, std::string{R"({"x":0,"x":1})"});
      const document duplicate_doc =
          reflect::json::to_document(duplicate_value);
      check_eq(duplicate_doc.root().size(), std::size_t{2});
      check_eq(duplicate_doc.root().key_at(0), std::string_view{"x"});
      check_eq(duplicate_doc.root().key_at(1), std::string_view{"x"});
      check_eq(reflect::json::stringify(duplicate_doc), duplicate_json);
    }};

// @test inheritance.nonconstexpr_duplicate_nested_error
[[maybe_unused]] static const registrar test_inheritance_runtime_dup_nested{
    "inheritance.nonconstexpr_duplicate_nested_error", [] {
      const std::string vector_text =
          R"({"items":[{"x":1}],"maybe":null,"named":{}})";
      const auto dom_items = dom_parse_error<rt_dup_holder_t>(vector_text);
      check_eq(dom_items.code, reflect::engine::error_code::duplicate_key);
      check(dom_items.message.find("field 'items'") != std::string::npos,
            "DOM duplicate error names containing field");
      check(dom_items.message.find("duplicate reflected field name 'x'") !=
                std::string::npos,
            "DOM duplicate error names repeated inherited field");
      check_eq(dom_items.path, std::string{"/items/0/x"});
      check_eq(dom_items.offset, std::size_t{0});
      const auto od_items =
          ondemand_parse_error<rt_dup_holder_t>(vector_text);
      check_eq(od_items.code, reflect::engine::error_code::duplicate_key);
      check(od_items.message.find("field 'items'") != std::string::npos,
            "on-demand duplicate error names containing field");
      check(od_items.message.find("duplicate reflected field name 'x'") !=
                std::string::npos,
            "on-demand duplicate error names repeated inherited field");
      check_eq(od_items.path, std::string{"/items/0/x"});
      const std::size_t item_brace =
          vector_text.find('{', vector_text.find("\"items\""));
      check_eq(od_items.offset, item_brace);
      check_eq(od_items.line, std::uint32_t{1});
      check_eq(od_items.column,
               static_cast<std::uint32_t>(item_brace + 1));

      // Indirect duplicate through rt_deep_dup_t inside an optional.
      const std::string optional_text =
          R"({"items":[],"maybe":{"a":1,"b":2},"named":{}})";
      const auto dom_maybe =
          dom_parse_error<rt_dup_holder_t>(optional_text);
      check_eq(dom_maybe.code, reflect::engine::error_code::duplicate_key);
      check(dom_maybe.message.find("field 'maybe'") != std::string::npos,
            "DOM duplicate error names optional field");
      check(dom_maybe.message.find("duplicate reflected field name 'a'") !=
                std::string::npos,
            "DOM duplicate error names indirect duplicate");
      check_eq(dom_maybe.path, std::string{"/maybe/a"});
      const auto od_maybe =
          ondemand_parse_error<rt_dup_holder_t>(optional_text);
      check_eq(od_maybe.code, reflect::engine::error_code::duplicate_key);
      check_eq(od_maybe.path, std::string{"/maybe/a"});
      const std::size_t maybe_brace =
          optional_text.find('{', optional_text.find("\"maybe\""));
      check_eq(od_maybe.offset, maybe_brace);
      check_eq(od_maybe.line, std::uint32_t{1});
      check_eq(od_maybe.column,
               static_cast<std::uint32_t>(maybe_brace + 1));

      // Duplicate inside a map value keeps the map key in the path.
      const std::string map_text =
          R"({"items":[],"maybe":null,"named":{"k":{"x":1}}})";
      const auto dom_map = dom_parse_error<rt_dup_holder_t>(map_text);
      check_eq(dom_map.code, reflect::engine::error_code::duplicate_key);
      check_eq(dom_map.path, std::string{"/named/k/x"});
      const auto od_map = ondemand_parse_error<rt_dup_holder_t>(map_text);
      check_eq(od_map.code, reflect::engine::error_code::duplicate_key);
      check_eq(od_map.path, std::string{"/named/k/x"});
      const std::size_t map_brace =
          map_text.find('{', map_text.find("\"k\""));
      check_eq(od_map.offset, map_brace);
      check_eq(od_map.line, std::uint32_t{1});
      check_eq(od_map.column,
               static_cast<std::uint32_t>(map_brace + 1));

      rt_dup_holder_t duplicate_holder;
      duplicate_holder.items.emplace_back();
      reflect::json::builder nested_builder;
      nested_builder.value(duplicate_holder);
      check(nested_builder.failed(),
            "builder rejects nested duplicate reflected field names");
      if (nested_builder.failed()) {
        check_eq(nested_builder.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(std::string_view{nested_builder.error().message},
                 std::string_view{"duplicate reflected field name 'x'"});
      }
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
        check_eq(required_value(dom_get->bonus, "dom_get->bonus"), 16);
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
        check_eq(required_value(od_root->bonus, "od_root->bonus"), 26);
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


// @test inheritance.mixed_access.diamond
[[maybe_unused]] static const registrar test_inheritance_mixed_access_diamond{
    "inheritance.mixed_access.diamond", [] {
      ma_diamond_t input;
      static_cast<ma_left_t&>(input).base_value = 1;
      input.left_value = 2;
      input.right_value = 3;
      input.own_value = 4;
      check_eq(
          stringify_of(input),
          std::string{R"({"base_value":1,"left_value":2,"right_value":3,)"
                      R"("own_value":4})"});
      const auto dom = dom_parse_ok<ma_diamond_t>(
          R"({"right_value":30,"base_value":10,"own_value":40,)"
          R"("left_value":20})");
      check_eq(static_cast<const ma_left_t&>(dom).base_value, 10);
      check_eq(dom.left_value, 20);
      check_eq(dom.right_value, 30);
      check_eq(dom.own_value, 40);
      const auto od = ondemand_parse_ok<ma_diamond_t>(
          R"({"left_value":21,"right_value":31,"base_value":11,)"
          R"("own_value":41})");
      check_eq(static_cast<const ma_left_t&>(od).base_value, 11);
      check_eq(od.left_value, 21);
      check_eq(od.right_value, 31);
      check_eq(od.own_value, 41);

      // With only the protected path, the base is omitted from the view.
      ma_right_t right;
      right.right_value = 5;
      check_eq(stringify_of(right), std::string{R"({"right_value":5})"});
      const auto dom_right = dom_parse_ok<ma_right_t>(
          R"({"right_value":6,"base_value":99})");
      check_eq(dom_right.right_value, 6);
      check_eq(dom_right.peek_base_value(), 0);
      const auto od_right = ondemand_parse_ok<ma_right_t>(
          R"({"base_value":98,"right_value":7})");
      check_eq(od_right.right_value, 7);
      check_eq(od_right.peek_base_value(), 0);
    }};

// @test inheritance.builder.diamond
[[maybe_unused]] static const registrar test_inheritance_builder_diamond{
    "inheritance.builder.diamond", [] {
      vd_diamond_t vd;
      vd.root = 1;
      vd.left = 2;
      vd.right = 3;
      vd.own = 4;
      const std::string vd_json =
          R"({"root":1,"left":2,"right":3,"own":4})";
      check_eq(stringify_of(vd), vd_json);
      reflect::json::builder vd_builder;
      vd_builder.value(std::as_const(vd));
      auto vd_doc = vd_builder.build();
      check(vd_doc.has_value(), "builder virtual diamond");
      if (vd_doc) {
        check_eq(reflect::json::stringify(*vd_doc), vd_json);
      }

      nv_diamond_t nv;
      static_cast<nv_left_t&>(nv).shared = 7;
      static_cast<nv_right_t&>(nv).shared = 99;
      nv.left = 8;
      nv.right = 9;
      nv.own = 10;
      const std::string nv_json =
          R"({"shared":7,"left":8,"right":9,"own":10})";
      check_eq(stringify_of(nv), nv_json);
      reflect::json::builder nv_builder;
      nv_builder.value(std::as_const(nv));
      auto nv_doc = nv_builder.build();
      check(nv_doc.has_value(), "builder non-virtual diamond");
      if (nv_doc) {
        check_eq(reflect::json::stringify(*nv_doc), nv_json);
      }
    }};

// @test inheritance.private_base.omitted
[[maybe_unused]] static const registrar test_inheritance_private_base_omitted{
    "inheritance.private_base.omitted", [] {
      private_derived_t input;
      input.set_hidden_value(99);
      input.visible = 1;
      input.shown = 2;
      check_eq(stringify_of(input),
               std::string{R"({"visible":1,"shown":2})"});
      const auto dom = dom_parse_ok<private_derived_t>(
          R"({"visible":5,"shown":6})");
      check_eq(dom.visible, 5);
      check_eq(dom.shown, 6);
      check_eq(dom.hidden_value(), 0);
      const auto od = ondemand_parse_ok<private_derived_t>(
          R"({"shown":8,"visible":7})");
      check_eq(od.visible, 7);
      check_eq(od.shown, 8);
      check_eq(od.hidden_value(), 0);
    }};

// @test inheritance.repeated_base.dedup
[[maybe_unused]] static const registrar test_inheritance_repeated_base_dedup{
    "inheritance.repeated_base.dedup", [] {
      repeat_direct_t direct;
      direct.x = 1;
      direct.y = 2;
      check_eq(stringify_of(direct), std::string{R"({"x":1,"y":2})"});
      const auto dom_direct = dom_parse_ok<repeat_direct_t>(
          R"({"y":20,"x":10})");
      check_eq(dom_direct.x, 10);
      check_eq(dom_direct.y, 20);
      const auto od_direct = ondemand_parse_ok<repeat_direct_t>(
          R"({"y":21,"x":11})");
      check_eq(od_direct.x, 11);
      check_eq(od_direct.y, 21);

      repeat_indirect_t indirect;
      indirect.x = 1;
      indirect.y = 2;
      indirect.z = 3;
      check_eq(stringify_of(indirect),
               std::string{R"({"x":1,"y":2,"z":3})"});
      const auto dom_indirect = dom_parse_ok<repeat_indirect_t>(
          R"({"z":30,"x":10,"y":20})");
      check_eq(dom_indirect.x, 10);
      check_eq(dom_indirect.y, 20);
      check_eq(dom_indirect.z, 30);
      const auto od_indirect = ondemand_parse_ok<repeat_indirect_t>(
          R"({"y":22,"z":33,"x":12})");
      check_eq(od_indirect.x, 12);
      check_eq(od_indirect.y, 22);
      check_eq(od_indirect.z, 33);
    }};

// @test inheritance.deep_virtual_diamond
[[maybe_unused]] static const registrar test_inheritance_deep_virtual_diamond{
    "inheritance.deep_virtual_diamond", [] {
      dv_diamond_t input;
      input.deep = 1;
      input.root = 2;
      input.left = 3;
      input.right = 4;
      input.own = 5;
      check_eq(
          stringify_of(input),
          std::string{R"({"deep":1,"root":2,"left":3,"right":4,"own":5})"});
      const auto dom = dom_parse_ok<dv_diamond_t>(
          R"({"own":50,"right":40,"deep":10,"left":30,"root":20})");
      check_eq(dom.deep, 10);
      check_eq(dom.root, 20);
      check_eq(dom.left, 30);
      check_eq(dom.right, 40);
      check_eq(dom.own, 50);
      const auto od = ondemand_parse_ok<dv_diamond_t>(
          R"({"left":31,"deep":11,"own":51,"root":21,"right":41})");
      check_eq(od.deep, 11);
      check_eq(od.root, 21);
      check_eq(od.left, 31);
      check_eq(od.right, 41);
      check_eq(od.own, 51);
      const auto err = ondemand_parse_error<dv_diamond_t>(
          R"({"root":2,"left":3,"right":4,"own":5})");
      check_eq(err.code, reflect::engine::error_code::missing_field);
      check_eq(err.message, std::string{"missing field 'deep'"});
      check_eq(err.path, std::string{"/deep"});
    }};

// @test inheritance.nested_struct_base
[[maybe_unused]] static const registrar test_inheritance_nested_struct_base{
    "inheritance.nested_struct_base", [] {
      record_derived_t input;
      input.address.city = "Warsaw";
      input.address.codes = {1, 2};
      input.tags = {3, 4};
      record_addr_t secondary;
      secondary.city = "Krakow";
      secondary.codes = {5};
      input.secondary = secondary;
      input.id = 6;
      check_eq(
          stringify_of(input),
          std::string{R"({"address":{"city":"Warsaw","codes":[1,2]},)"
                      R"("tags":[3,4],)"
                      R"("secondary":{"city":"Krakow","codes":[5]},"id":6})"});
      const std::string text = R"json({
        "address": {"city": "Gdansk", "codes": [7, 8]},
        "tags": [9],
        "secondary": {"city": "Poznan", "codes": []},
        "id": 12
      })json";
      const auto dom = dom_parse_ok<record_derived_t>(text);
      check_eq(dom.address.city, std::string{"Gdansk"});
      check_eq(dom.address.codes, (std::vector<int>{7, 8}));
      check_eq(dom.tags, (std::vector<int>{9}));
      check_eq(required_value(dom.secondary, "dom.secondary").city,
               std::string{"Poznan"});
      check_eq(dom.id, 12);
      const auto od = ondemand_parse_ok<record_derived_t>(text);
      check_eq(od.address.city, std::string{"Gdansk"});
      check_eq(od.address.codes.size(), std::size_t{2});
      check_eq(od.address.codes[1], 8);
      check_eq(required_value(od.secondary, "od.secondary").city,
               std::string{"Poznan"});
      check_eq(od.id, 12);

      const auto dom_missing = dom_parse_error<record_derived_t>(
          R"({"address":{"codes":[1]},"tags":[],"secondary":null,"id":1})");
      check_eq(dom_missing.code, reflect::engine::error_code::missing_field);
      check(dom_missing.message.find("field 'address'") != std::string::npos,
            "DOM error names base nested field");
      check(dom_missing.message.find("missing field 'city'") !=
                std::string::npos,
            "DOM error names nested missing field");
      check_eq(dom_missing.path, std::string{"/address/city"});
      const auto od_missing = ondemand_parse_error<record_derived_t>(
          R"({"address":{"codes":[1]},"tags":[],"secondary":null,"id":1})");
      check_eq(od_missing.code, reflect::engine::error_code::missing_field);
      check_eq(od_missing.path, std::string{"/address/city"});

      const auto dom_bad = dom_parse_error<record_derived_t>(
          R"({"address":{"city":"X","codes":[1,"bad"]},)"
          R"("tags":[],"secondary":null,"id":1})");
      check_eq(dom_bad.code, reflect::engine::error_code::type_mismatch);
      check(dom_bad.message.find("field 'address'") != std::string::npos,
            "DOM error names base field");
      check(dom_bad.message.find("field 'codes'") != std::string::npos,
            "DOM error names nested vector field");
      check_eq(dom_bad.path, std::string{"/address/codes/1"});
      const auto od_bad = ondemand_parse_error<record_derived_t>(
          R"({"address":{"city":"X","codes":[1,"bad"]},)"
          R"("tags":[],"secondary":null,"id":1})");
      check_eq(od_bad.code, reflect::engine::error_code::type_mismatch);
      check_eq(od_bad.path, std::string{"/address/codes/1"});

      const auto doc = reflect::json::parse(text);
      check(doc.has_value(), "nested doc parse");
      if (doc) {
        auto city =
            reflect::json::get_path<std::string>(*doc, "/address/city");
        check(city.has_value(), "pointer nested base city");
        if (city) {
          check_eq(*city, std::string{"Gdansk"});
        }
        auto code =
            reflect::json::get_path<int>(*doc, "/address/codes/1");
        check(code.has_value(), "pointer nested base vector element");
        if (code) {
          check_eq(*code, 8);
        }
        auto secondary_city =
            reflect::json::get_path<std::string>(*doc, "/secondary/city");
        check(secondary_city.has_value(), "pointer optional nested base city");
        if (secondary_city) {
          check_eq(*secondary_city, std::string{"Poznan"});
        }
      }
      const auto od_doc = reflect::json::ondemand::parse(text);
      check(od_doc.has_value(), "nested od doc parse");
      if (od_doc) {
        auto city = od_doc->get_path<std::string>("/address/city");
        check(city.has_value(), "od pointer nested base city");
        if (city) {
          check_eq(*city, std::string{"Gdansk"});
        }
        auto secondary_city =
            od_doc->get_path<std::string>("/secondary/city");
        check(secondary_city.has_value(), "od pointer nested base city");
        if (secondary_city) {
          check_eq(*secondary_city, std::string{"Poznan"});
        }
      }
    }};

// @test inheritance.base_only_containers
[[maybe_unused]] static const registrar test_inheritance_base_only_containers{
    "inheritance.base_only_containers", [] {
      const std::string text =
          R"json({"items":[{"id":1,"tag":"a","bonus":2},)json"
          R"json({"id":3,"tag":"b"}],"maybe":{"id":4,"tag":"c","bonus":null}})json";
      const auto dom = dom_parse_ok<base_only_holder_t>(text);
      check_eq(dom.items.size(), std::size_t{2});
      check_eq(dom.items[0].id, 1);
      check_eq(dom.items[0].tag, std::string{"a"});
      check_eq(required_value(dom.items[0].bonus, "dom.items[0].bonus"), 2);
      check_eq(dom.items[1].tag, std::string{"b"});
      check(!dom.items[1].bonus.has_value(), "absent optional in base-only");
      const auto& dom_maybe = required_value(dom.maybe, "dom.maybe");
      check_eq(dom_maybe.id, 4);
      check(!dom_maybe.bonus.has_value(), "null bonus in optional base-only");

      const auto od = ondemand_parse_ok<base_only_holder_t>(text);
      check_eq(od.items.size(), std::size_t{2});
      check_eq(od.items[1].id, 3);
      const auto& od_maybe = required_value(od.maybe, "od.maybe");
      check_eq(od_maybe.tag, std::string{"c"});

      const auto dom_err = dom_parse_error<base_only_holder_t>(
          R"({"items":[{"id":1,"bonus":null}],"maybe":null})");
      check_eq(dom_err.code, reflect::engine::error_code::missing_field);
      check(dom_err.message.find("field 'items'") != std::string::npos,
            "DOM error names container");
      check(dom_err.message.find("missing field 'tag'") !=
                std::string::npos,
            "DOM error names inherited field in base-only element");
      check_eq(dom_err.path, std::string{"/items/0/tag"});
      const auto od_err = ondemand_parse_error<base_only_holder_t>(
          R"({"items":[{"id":1,"bonus":null}],"maybe":null})");
      check_eq(od_err.code, reflect::engine::error_code::missing_field);
      check_eq(od_err.path, std::string{"/items/0/tag"});
    }};

// @test inheritance.escaped_field_names
[[maybe_unused]] static const registrar test_inheritance_escaped_field_names{
    "inheritance.escaped_field_names", [] {
      escaped_derived_t input;
      input.slash = 1;
      input.tilde = 2;
      input.own = 3;
      check_eq(stringify_of(input),
               std::string{R"({"a/b":1,"c~d":2,"own":3})"});
      const std::string text = R"json({"a/b":5,"c~d":6,"own":7})json";
      const auto dom = dom_parse_ok<escaped_derived_t>(text);
      check_eq(dom.slash, 5);
      check_eq(dom.tilde, 6);
      check_eq(dom.own, 7);
      const auto od = ondemand_parse_ok<escaped_derived_t>(text);
      check_eq(od.slash, 5);
      check_eq(od.tilde, 6);
      check_eq(od.own, 7);

      const auto dom_slash = dom_parse_error<escaped_derived_t>(
          R"({"c~d":6,"own":7})");
      check_eq(dom_slash.code, reflect::engine::error_code::missing_field);
      check_eq(dom_slash.message, std::string{"missing field 'a/b'"});
      check_eq(dom_slash.path, std::string{"/a~1b"});
      const auto od_slash = ondemand_parse_error<escaped_derived_t>(
          R"({"c~d":6,"own":7})");
      check_eq(od_slash.path, std::string{"/a~1b"});
      const auto dom_tilde = dom_parse_error<escaped_derived_t>(
          R"({"a/b":5,"own":7})");
      check_eq(dom_tilde.path, std::string{"/c~0d"});
      const auto od_tilde = ondemand_parse_error<escaped_derived_t>(
          R"({"a/b":5,"own":7})");
      check_eq(od_tilde.path, std::string{"/c~0d"});

      const auto doc = reflect::json::parse(text);
      check(doc.has_value(), "escaped doc parse");
      if (doc) {
        auto slash = reflect::json::get_path<int>(*doc, "/a~1b");
        check(slash.has_value(), "pointer escaped slash key");
        if (slash) {
          check_eq(*slash, 5);
        }
        auto tilde = reflect::json::get_path<int>(*doc, "/c~0d");
        check(tilde.has_value(), "pointer escaped tilde key");
        if (tilde) {
          check_eq(*tilde, 6);
        }
      }
      const auto od_doc = reflect::json::ondemand::parse(text);
      check(od_doc.has_value(), "escaped od doc parse");
      if (od_doc) {
        auto slash = od_doc->get_path<int>("/a~1b");
        check(slash.has_value(), "od pointer escaped slash key");
        if (slash) {
          check_eq(*slash, 5);
        }
        auto tilde = od_doc->get_path<int>("/c~0d");
        check(tilde.has_value(), "od pointer escaped tilde key");
        if (tilde) {
          check_eq(*tilde, 6);
        }
      }

      const auto dom_escaped = dom_parse_ok<inh_derived_t>(
          R"json({"id":1,"tag":"line\nbreak","score":1})json");
      check_eq(dom_escaped.tag, std::string{"line\nbreak"});
      const auto od_escaped = ondemand_parse_ok<inh_derived_t>(
          R"json({"id":1,"tag":"line\nbreak","score":1})json");
      check_eq(od_escaped.tag, std::string{"line\nbreak"});
    }};

// @test inheritance.empty_bases_hook
[[maybe_unused]] static const registrar test_inheritance_empty_bases_hook{
    "inheritance.empty_bases_hook", [] {
      empty_bases_t input;
      input.value = 7;
      check_eq(stringify_of(input), std::string{R"({"value":7})"});
      const auto dom = dom_parse_ok<empty_bases_t>(R"({"value":8})");
      check_eq(dom.value, 8);
      const auto od = ondemand_parse_ok<empty_bases_t>(R"({"value":9})");
      check_eq(od.value, 9);

      hollow_derived_t hollow;
      hollow.value = 5;
      check_eq(stringify_of(hollow), std::string{R"({"value":5})"});
      const auto hollow_dom = dom_parse_ok<hollow_derived_t>(
          R"({"value":6})");
      check_eq(hollow_dom.value, 6);
      const auto hollow_od = ondemand_parse_ok<hollow_derived_t>(
          R"({"value":7})");
      check_eq(hollow_od.value, 7);

      const hollow_only_t empty_value;
      check_eq(stringify_of(empty_value), std::string{"{}"});
      const auto empty_dom = dom_parse_ok<hollow_only_t>(R"({})");
      check_eq(stringify_of(empty_dom), std::string{"{}"});
      const auto empty_dom_extra =
          dom_parse_ok<hollow_only_t>(R"({"ignored":1})");
      check_eq(stringify_of(empty_dom_extra), std::string{"{}"});
      const auto empty_od = ondemand_parse_ok<hollow_only_t>(R"({})");
      check_eq(stringify_of(empty_od), std::string{"{}"});
      const auto empty_dom_err =
          dom_parse_error<hollow_only_t>(R"([])");
      check_eq(empty_dom_err.code,
               reflect::engine::error_code::type_mismatch);
      const auto empty_od_err =
          ondemand_parse_error<hollow_only_t>(R"([1])");
      check_eq(empty_od_err.code,
               reflect::engine::error_code::type_mismatch);
    }};

// @test inheritance.hollow_only.containers
[[maybe_unused]] static const registrar test_inheritance_hollow_containers{
    "inheritance.hollow_only.containers", [] {
      hollow_holder_t holder;
      holder.items.resize(2);
      holder.maybe.emplace();
      holder.named.emplace("k", hollow_only_t{});
      const std::string expected =
          R"({"items":[{},{}],"maybe":{},"named":{"k":{}}})";
      check_eq(stringify_of(holder), expected);

      const auto dom = dom_parse_ok<hollow_holder_t>(expected);
      check_eq(dom.items.size(), std::size_t{2});
      check(dom.maybe.has_value(), "hollow optional present");
      check_eq(dom.named.size(), std::size_t{1});
      check_eq(stringify_of(dom), expected);

      const auto od = ondemand_parse_ok<hollow_holder_t>(expected);
      check_eq(od.items.size(), std::size_t{2});
      check(od.maybe.has_value(), "hollow optional present on-demand");
      check_eq(od.named.size(), std::size_t{1});
      check_eq(stringify_of(od), expected);

      const auto dom_err = dom_parse_error<hollow_holder_t>(
          R"({"items":[[]],"maybe":null,"named":{}})");
      check_eq(dom_err.code, reflect::engine::error_code::type_mismatch);
      check_eq(dom_err.path, std::string{"/items/0"});
      const auto od_err = ondemand_parse_error<hollow_holder_t>(
          R"({"items":[[]],"maybe":null,"named":{}})");
      check_eq(od_err.code, reflect::engine::error_code::type_mismatch);
      check_eq(od_err.path, std::string{"/items/0"});
    }};

// @test inheritance.duplicate_policy.options
[[maybe_unused]] static const registrar test_inheritance_duplicate_policy{
    "inheritance.duplicate_policy.options", [] {
      const std::string text =
          R"json({"id":1,"tag":"a","score":1,"id":2})json";
      const auto dom_last = dom_parse_ok<inh_derived_t>(text);
      check_eq(dom_last.id, 2);
      check_eq(dom_last.tag, std::string{"a"});
      check_eq(dom_last.score, 1.0);

      reflect::engine::format::parse_options first_options;
      first_options.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto dom_first =
          reflect::json::parse<inh_derived_t>(text, first_options);
      check(dom_first.has_value(), "DOM first_wins inherited");
      if (dom_first) {
        check_eq(dom_first->id, 1);
        check_eq(dom_first->score, 1.0);
      }
      auto od_first =
          reflect::json::ondemand::parse<inh_derived_t>(text, first_options);
      check(od_first.has_value(), "ondemand first_wins inherited");
      if (od_first) {
        check_eq(od_first->id, 1);
      }

      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto dom_reject =
          reflect::json::parse<inh_derived_t>(text, reject_options);
      check(!dom_reject.has_value(), "DOM reject duplicate key");
      if (!dom_reject) {
        check_eq(dom_reject.error().code,
                 reflect::engine::error_code::duplicate_key);
      }
      auto od_reject = reflect::json::ondemand::parse<inh_derived_t>(
          text, reject_options);
      check(!od_reject.has_value(), "ondemand reject duplicate key");
      if (!od_reject) {
        check_eq(od_reject.error().code,
                 reflect::engine::error_code::duplicate_key);
      }
      const auto od_last = ondemand_parse_ok<inh_derived_t>(text);
      check_eq(od_last.id, 2);
    }};

// @test inheritance.error.offsets
[[maybe_unused]] static const registrar test_inheritance_error_offsets{
    "inheritance.error.offsets", [] {
      const std::string missing =
          R"json({"tag":"t","bonus":1,"score":2})json";
      const auto od_missing = ondemand_parse_error<inh_derived_t>(missing);
      check_eq(od_missing.offset, std::size_t{0});
      check_eq(od_missing.line, std::uint32_t{1});
      check_eq(od_missing.column, std::uint32_t{1});
      check_eq(od_missing.code, reflect::engine::error_code::missing_field);
      check_eq(od_missing.path, std::string{"/id"});
      const auto dom_missing = dom_parse_error<inh_derived_t>(missing);
      check_eq(dom_missing.offset, std::size_t{0});
      check_eq(dom_missing.line, std::uint32_t{0});
      check_eq(dom_missing.column, std::uint32_t{0});
      check_eq(dom_missing.code, reflect::engine::error_code::missing_field);
      check_eq(dom_missing.path, std::string{"/id"});

      const std::string wrong =
          R"json({"id":"nope","tag":"t","bonus":1,"score":2})json";
      const auto od_wrong = ondemand_parse_error<inh_derived_t>(wrong);
      check_eq(od_wrong.offset, wrong.find("\"nope\""));
      check_eq(od_wrong.line, std::uint32_t{1});
      check_eq(od_wrong.column,
               static_cast<std::uint32_t>(od_wrong.offset + 1));
      check_eq(od_wrong.code, reflect::engine::error_code::type_mismatch);
      check_eq(od_wrong.message,
               std::string{"field 'id': expected integer"});
      check_eq(od_wrong.path, std::string{"/id"});

      const std::string nested =
          R"json({"item":{"tag":"t","score":1},"items":[],"maybe":null})json";
      const auto od_nested = ondemand_parse_error<inh_holder_t>(nested);
      const std::size_t item_brace =
          nested.find('{', nested.find("\"item\""));
      check_eq(od_nested.offset, item_brace);
      check_eq(od_nested.line, std::uint32_t{1});
      check_eq(od_nested.column,
               static_cast<std::uint32_t>(item_brace + 1));
      check_eq(od_nested.code, reflect::engine::error_code::missing_field);
      check_eq(od_nested.path, std::string{"/item/id"});

      const std::string bad_vector =
          R"json({"item":{"id":1,"tag":"t","score":1},)json"
          R"json("items":[{"id":2,"tag":"u","score":"bad"}],"maybe":null})json";
      const auto od_bad_vector =
          ondemand_parse_error<inh_holder_t>(bad_vector);
      check_eq(od_bad_vector.offset, bad_vector.find("\"bad\""));
      check_eq(od_bad_vector.line, std::uint32_t{1});
      check_eq(od_bad_vector.column,
               static_cast<std::uint32_t>(od_bad_vector.offset + 1));
      check_eq(od_bad_vector.code,
               reflect::engine::error_code::type_mismatch);
      check_eq(od_bad_vector.path, std::string{"/items/0/score"});

      const std::string multiline =
          "{\n  \"id\": \"nope\",\n  \"tag\": \"t\",\n"
          "  \"bonus\": 1,\n  \"score\": 2\n}";
      const auto od_multiline =
          ondemand_parse_error<inh_derived_t>(multiline);
      check_eq(od_multiline.offset, multiline.find("\"nope\""));
      check_eq(od_multiline.line, std::uint32_t{2});
      check_eq(od_multiline.column, std::uint32_t{9});
      check_eq(od_multiline.code, reflect::engine::error_code::type_mismatch);
      check_eq(od_multiline.message,
               std::string{"field 'id': expected integer"});

      const std::string nested_multiline =
          "{\n  \"item\": {\n    \"tag\": \"t\",\n    \"score\": 1\n"
          "  },\n  \"items\": [],\n  \"maybe\": null\n}";
      const auto od_nested_multi =
          ondemand_parse_error<inh_holder_t>(nested_multiline);
      check_eq(od_nested_multi.offset,
               nested_multiline.find('{', nested_multiline.find("\"item\"")));
      check_eq(od_nested_multi.line, std::uint32_t{2});
      check_eq(od_nested_multi.column, std::uint32_t{11});
      check_eq(od_nested_multi.code,
               reflect::engine::error_code::missing_field);
      check_eq(od_nested_multi.path, std::string{"/item/id"});
    }};

// @test inheritance.optional_base_type_error
[[maybe_unused]] static const registrar test_inheritance_optional_base_error{
    "inheritance.optional_base_type_error", [] {
      const std::string text =
          R"json({"id":1,"tag":"t","bonus":"bad","score":2})json";
      const auto dom = dom_parse_error<inh_derived_t>(text);
      check_eq(dom.code, reflect::engine::error_code::type_mismatch);
      check_eq(dom.message,
               std::string{"field 'bonus': expected integer"});
      check_eq(dom.path, std::string{"/bonus"});
      const auto od = ondemand_parse_error<inh_derived_t>(text);
      check_eq(od.offset, text.find("\"bad\""));
      check_eq(od.code, reflect::engine::error_code::type_mismatch);
      check_eq(od.message,
               std::string{"field 'bonus': expected integer"});
      check_eq(od.path, std::string{"/bonus"});
    }};

// @test inheritance.string_view_containers
[[maybe_unused]] static const registrar test_inheritance_string_view_containers{
    "inheritance.string_view_containers", [] {
      sv_holder_t input;
      input.item.text = "view";
      input.item.count = 2;
      check_eq(stringify_of(input),
               std::string{R"({"item":{"text":"view","count":2}})"});
      const document doc = reflect::engine::to_document(input);
      auto parsed = reflect::engine::from_document<sv_holder_t>(doc);
      check(parsed.has_value(), "from_document nested string_view base");
      if (parsed) {
        check_eq(parsed->item.text, std::string_view{"view"});
        check_eq(parsed->item.count, 2);
      }
    }};

// @test inheritance.value_to_and_get
[[maybe_unused]] static const registrar test_inheritance_value_to_and_get{
    "inheritance.value_to_and_get", [] {
      const std::string text =
          R"json({"item":{"id":31,"tag":"item","bonus":32,"score":1.5},)json"
          R"json("items":[{"id":41,"tag":"a","score":4.5}],"maybe":null})json";
      const auto doc = reflect::json::parse(text);
      check(doc.has_value(), "doc parse");
      if (doc) {
        auto value_get =
            reflect::json::get<inh_derived_t>(doc->root()["item"]);
        check(value_get.has_value(), "DOM get<T>(value) on member");
        if (value_get) {
          check_eq(value_get->id, 31);
        }
        auto value_key_get =
            reflect::json::get<inh_derived_t>(doc->root(), "item");
        check(value_key_get.has_value(), "DOM get<T>(value, key)");
        if (value_key_get) {
          check_eq(value_key_get->tag, std::string{"item"});
        }
        auto pointer = reflect::json::get_path<int>(*doc, "/items/0/id");
        check(pointer.has_value(), "DOM pointer into vector derived base");
        if (pointer) {
          check_eq(*pointer, 41);
        }
        auto holder = reflect::json::get<inh_holder_t>(*doc);
        check(holder.has_value(), "DOM get<T>(holder)");
        if (holder) {
          check_eq(holder->item.id, 31);
          check_eq(holder->items.size(), std::size_t{1});
          check_eq(holder->items[0].score, 4.5);
        }
      }
      const auto od_doc = reflect::json::ondemand::parse(text);
      check(od_doc.has_value(), "od doc parse");
      if (od_doc) {
        auto value_get = od_doc->root()["item"].get<inh_derived_t>();
        check(value_get.has_value(), "ondemand value::get<T>");
        if (value_get) {
          check_eq(value_get->id, 31);
        }
        auto value_to = od_doc->root()["item"].to<inh_derived_t>();
        check(value_to.has_value(), "ondemand value::to<T>");
        if (value_to) {
          check_eq(required_value(value_to->bonus, "value_to->bonus"), 32);
        }
        auto doc_to = od_doc->to<inh_holder_t>();
        check(doc_to.has_value(), "ondemand document::to<T>");
        if (doc_to) {
          check_eq(doc_to->item.id, 31);
          check_eq(doc_to->items.size(), std::size_t{1});
        }
        auto pointer = od_doc->get_path<int>("/items/0/id");
        check(pointer.has_value(), "ondemand pointer into vector derived base");
        if (pointer) {
          check_eq(*pointer, 41);
        }
      }
    }};

// @test inheritance.nonconstexpr_duplicate_own_runtime_error
[[maybe_unused]] static const registrar test_inheritance_runtime_dup_own{
    "inheritance.nonconstexpr_duplicate_own_runtime_error", [] {
      const auto dom = dom_parse_error<rt_dup_own_t>(R"({"same":1})");
      check_eq(dom.code, reflect::engine::error_code::duplicate_key);
      check_eq(dom.message,
               std::string{"duplicate reflected field name 'same'"});
      check_eq(dom.path, std::string{"/same"});
      const auto od = ondemand_parse_error<rt_dup_own_t>(R"({"same":1})");
      check_eq(od.code, reflect::engine::error_code::duplicate_key);
      check_eq(od.message,
               std::string{"duplicate reflected field name 'same'"});
      check_eq(od.path, std::string{"/same"});
    }};

// Inherited fields carrying the newest reflection categories: arrays, pairs,
// tuples, ordered/unordered maps, named and numeric enums, plus nested
// containers of inherited types.
enum class inh_color : int { red = 1, green = 2, blue = 3 };

auto reflect_enum(const inh_color&) {
  return std::tuple{
      reflect::engine::enum_entry<inh_color>{inh_color::red, "red"},
      reflect::engine::enum_entry<inh_color>{inh_color::green, "green"},
      reflect::engine::enum_entry<inh_color>{inh_color::blue, "blue"},
  };
}

enum class inh_level : std::uint8_t { low = 1, high = 2 };

struct modern_base_t {
  std::array<int, 3> triple{};
  std::pair<std::string, int> label{};
  std::tuple<int, bool, std::string> record{};
  std::map<std::string, int> ordered{};
  std::unordered_map<std::string, int> hashed{};
  inh_color color = inh_color::red;
  inh_level level = inh_level::low;
};

struct modern_derived_t : modern_base_t {
  std::vector<modern_base_t> children;
  std::optional<std::array<int, 2>> pair_opt;
};

constexpr auto reflect_fields(const modern_base_t&) {
  return std::tuple{
      field{"triple", &modern_base_t::triple},
      field{"label", &modern_base_t::label},
      field{"record", &modern_base_t::record},
      field{"ordered", &modern_base_t::ordered},
      field{"hashed", &modern_base_t::hashed},
      field{"color", &modern_base_t::color},
      field{"level", &modern_base_t::level},
  };
}

constexpr auto reflect_fields(const modern_derived_t&) {
  return std::tuple{
      field{"children", &modern_derived_t::children},
      field{"pair_opt", &modern_derived_t::pair_opt},
  };
}

constexpr auto reflect_bases(const modern_derived_t&) {
  return std::tuple{base<modern_base_t>{}};
}

struct inh_container_holder_t {
  std::array<inh_derived_t, 1> array;
  std::pair<int, inh_derived_t> pair;
  std::tuple<inh_derived_t, bool> tuple;
  std::map<std::string, inh_derived_t> map;
};

constexpr auto reflect_fields(const inh_container_holder_t&) {
  return std::tuple{
      field{"array", &inh_container_holder_t::array},
      field{"pair", &inh_container_holder_t::pair},
      field{"tuple", &inh_container_holder_t::tuple},
      field{"map", &inh_container_holder_t::map},
  };
}

static_assert(reflect::engine::has_reflect_bases_v<modern_derived_t>);
static_assert(reflect::engine::field_names_unique_v<modern_derived_t>);
static_assert(!reflect::engine::contains_string_view_v<modern_derived_t>);

// @test inheritance.modern.breadth_containers_enums
[[maybe_unused]] static const registrar test_inheritance_modern_breadth{
    "inheritance.modern.breadth_containers_enums", [] {
      modern_derived_t input;
      input.triple = {1, 2, 3};
      input.label = {"alpha", 4};
      input.record = {5, true, "six"};
      input.ordered = {{"b", 2}, {"a", 1}};
      input.hashed = {{"z", 26}, {"a", 1}};
      input.color = inh_color::green;
      input.level = inh_level::high;
      modern_base_t child;
      child.triple = {7, 8, 9};
      child.color = inh_color::blue;
      input.children.push_back(child);
      input.pair_opt = std::array<int, 2>{10, 11};

      const std::string child_json =
          R"({"triple":[7,8,9],"label":["",0],)"
          R"("record":[0,false,""],"ordered":{},"hashed":{},)"
          R"("color":"blue","level":1})";
      const std::string expected =
          R"({"triple":[1,2,3],"label":["alpha",4],)"
          R"("record":[5,true,"six"],"ordered":{"a":1,"b":2},)"
          R"("hashed":{"a":1,"z":26},"color":"green","level":2,)"
          R"("children":[)" +
          child_json +
          R"(],"pair_opt":[10,11]})";

      check_eq(stringify_of(input), expected);

      const document built = reflect::engine::to_document(input);
      const auto built_back =
          reflect::engine::from_document<modern_derived_t>(built);
      check(built_back.has_value(), "from_document modern inheritance");
      if (built_back) {
        check_eq(built_back->triple, (std::array<int, 3>{1, 2, 3}));
        check_eq(built_back->label.first, std::string{"alpha"});
        check_eq(built_back->label.second, 4);
        check_eq(std::get<0>(built_back->record), 5);
        check_eq(std::get<1>(built_back->record), true);
        check_eq(std::get<2>(built_back->record), std::string{"six"});
        check_eq(built_back->ordered.at("b"), 2);
        check_eq(built_back->hashed.at("z"), 26);
        check(built_back->color == inh_color::green, "named enum in base");
        check(built_back->level == inh_level::high, "numeric enum in base");
        check_eq(built_back->children.size(), std::size_t{1});
        check_eq(built_back->children[0].triple[2], 9);
        const auto& pair_opt =
            required_value(built_back->pair_opt, "built_back->pair_opt");
        check_eq(pair_opt[1], 11);
      }

      const std::string text = R"json({
        "triple": [21, 22, 23],
        "label": ["beta", 24],
        "record": [25, false, "twenty-six"],
        "ordered": {"k": 27},
        "hashed": {"q": 28},
        "color": "red",
        "level": 1,
        "children": [
          {"triple": [1, 2, 3], "label": ["c", 4], "record": [5, true, "s"],
           "ordered": {"x": 6}, "hashed": {"y": 7}, "color": "blue",
           "level": 2}
        ],
        "pair_opt": [29, 30]
      })json";
      const auto dom = dom_parse_ok<modern_derived_t>(text);
      check_eq(dom.triple, (std::array<int, 3>{21, 22, 23}));
      check_eq(dom.label, (std::pair<std::string, int>{"beta", 24}));
      check_eq(dom.record, (std::tuple<int, bool, std::string>{
                               25, false, "twenty-six"}));
      check_eq(dom.ordered.at("k"), 27);
      check_eq(dom.hashed.at("q"), 28);
      check(dom.color == inh_color::red, "DOM named enum base");
      check(dom.level == inh_level::low, "DOM numeric enum base");
      check_eq(dom.children.size(), std::size_t{1});
      check_eq(dom.children[0].triple[1], 2);
      check(dom.children[0].color == inh_color::blue,
            "DOM nested inherited enum");
      check_eq(required_value(dom.pair_opt, "dom.pair_opt")[0], 29);

      const auto od = ondemand_parse_ok<modern_derived_t>(text);
      check_eq(od.triple, (std::array<int, 3>{21, 22, 23}));
      check_eq(od.label.first, std::string{"beta"});
      check_eq(od.label.second, 24);
      check_eq(std::get<2>(od.record), std::string{"twenty-six"});
      check_eq(od.ordered.at("k"), 27);
      check_eq(od.hashed.at("q"), 28);
      check(od.color == inh_color::red, "on-demand named enum base");
      check(od.level == inh_level::low, "on-demand numeric enum base");
      check_eq(od.children.size(), std::size_t{1});
      check_eq(od.children[0].ordered.at("x"), 6);
      check_eq(required_value(od.pair_opt, "od.pair_opt")[1], 30);

      const auto dom_doc = reflect::json::parse(text);
      check(dom_doc.has_value(), "modern DOM document parse");
      if (dom_doc) {
        auto triple = reflect::json::get_path<int>(*dom_doc, "/triple/1");
        check(triple.has_value(), "DOM pointer base array element");
        if (triple) {
          check_eq(*triple, 22);
        }
        auto label =
            reflect::json::get_path<std::string>(*dom_doc, "/label/0");
        check(label.has_value(), "DOM pointer base pair element");
        if (label) {
          check_eq(*label, std::string{"beta"});
        }
        auto record =
            reflect::json::get_path<std::string>(*dom_doc, "/record/2");
        check(record.has_value(), "DOM pointer base tuple element");
        if (record) {
          check_eq(*record, std::string{"twenty-six"});
        }
        auto color =
            reflect::json::get_path<inh_color>(*dom_doc, "/color");
        check(color.has_value(), "DOM pointer named enum in base");
        if (color) {
          check(*color == inh_color::red, "DOM pointer enum value");
        }
        auto child_triple =
            reflect::json::get_path<int>(*dom_doc, "/children/0/triple/2");
        check(child_triple.has_value(), "DOM pointer nested inherited array");
        if (child_triple) {
          check_eq(*child_triple, 3);
        }
        auto pair_opt =
            reflect::json::get_path<int>(*dom_doc, "/pair_opt/1");
        check(pair_opt.has_value(), "DOM pointer optional array in derived");
        if (pair_opt) {
          check_eq(*pair_opt, 30);
        }
      }

      const auto od_doc = reflect::json::ondemand::parse(text);
      check(od_doc.has_value(), "modern on-demand document parse");
      if (od_doc) {
        auto hash =
            od_doc->get_path<int>("/hashed/q");
        check(hash.has_value(), "on-demand pointer base map");
        if (hash) {
          check_eq(*hash, 28);
        }
        auto nested =
            od_doc->get_path<std::string>("/children/0/record/2");
        check(nested.has_value(), "on-demand pointer nested derived tuple");
        if (nested) {
          check_eq(*nested, std::string{"s"});
        }
        auto root = od_doc->to<modern_derived_t>();
        check(root.has_value(), "on-demand document::to inherited breadth");
        if (root) {
          check_eq(root->ordered.at("k"), 27);
          check(root->color == inh_color::red, "on-demand root enum");
        }
      }

      reflect::json::builder staged;
      staged.value(input);
      auto staged_doc = staged.build();
      check(staged_doc.has_value(), "builder::value inherited breadth");
      if (staged_doc) {
        check_eq(reflect::json::stringify(*staged_doc), expected);
      }
    }};

// @test inheritance.modern.containers_of_inherited_roundtrip
[[maybe_unused]] static const registrar
    test_inheritance_modern_containers_roundtrip{
        "inheritance.modern.containers_of_inherited_roundtrip", [] {
          const std::string expected =
              R"({"array":[{"id":1,"tag":"a","bonus":null,"score":1.5}],)"
              R"("pair":[2,{"id":3,"tag":"p","bonus":4,"score":2.5}],)"
              R"("tuple":[{"id":5,"tag":"t","bonus":6,"score":3.5},true],)"
              R"("map":{"k":{"id":7,"tag":"m","bonus":null,"score":4.5}}})";

          inh_container_holder_t input;
          input.array[0].id = 1;
          input.array[0].tag = "a";
          input.array[0].score = 1.5;
          input.pair.first = 2;
          input.pair.second.id = 3;
          input.pair.second.tag = "p";
          input.pair.second.bonus = 4;
          input.pair.second.score = 2.5;
          std::get<0>(input.tuple).id = 5;
          std::get<0>(input.tuple).tag = "t";
          std::get<0>(input.tuple).bonus = 6;
          std::get<0>(input.tuple).score = 3.5;
          std::get<1>(input.tuple) = true;
          input.map["k"].id = 7;
          input.map["k"].tag = "m";
          input.map["k"].score = 4.5;
          check_eq(stringify_of(input), expected);

          const auto dom = dom_parse_ok<inh_container_holder_t>(expected);
          check_eq(dom.array[0].id, 1);
          check(!dom.array[0].bonus.has_value(), "optional absent in array");
          check_eq(dom.pair.second.tag, std::string{"p"});
          check_eq(required_value(dom.pair.second.bonus,
                                  "dom.pair.second.bonus"),
                   4);
          check_eq(std::get<0>(dom.tuple).score, 3.5);
          check_eq(std::get<1>(dom.tuple), true);
          check_eq(dom.map.at("k").tag, std::string{"m"});
          check_eq(dom.map.at("k").score, 4.5);

          const auto od = ondemand_parse_ok<inh_container_holder_t>(expected);
          check_eq(od.array[0].id, 1);
          check_eq(od.pair.first, 2);
          check_eq(od.pair.second.tag, std::string{"p"});
          check_eq(std::get<0>(od.tuple).id, 5);
          check_eq(od.map.at("k").tag, std::string{"m"});

          const auto dom_doc = reflect::json::parse(expected);
          check(dom_doc.has_value(), "containers-of-inherited DOM parse");
          if (dom_doc) {
            auto nested = reflect::json::get_path<int>(
                *dom_doc, "/map/k/id");
            check(nested.has_value(), "DOM map inherited get_path");
            if (nested) {
              check_eq(*nested, 7);
            }
            auto tuple_score = reflect::json::get_path<double>(
                *dom_doc, "/tuple/0/score");
            check(tuple_score.has_value(), "DOM tuple inherited get_path");
            if (tuple_score) {
              check_eq(*tuple_score, 3.5);
            }
          }
          const auto od_doc = reflect::json::ondemand::parse(expected);
          check(od_doc.has_value(), "containers-of-inherited od parse");
          if (od_doc) {
            auto pair_tag = od_doc->get_path<std::string>(
                "/pair/1/tag");
            check(pair_tag.has_value(), "od pair inherited get_path");
            if (pair_tag) {
              check_eq(*pair_tag, std::string{"p"});
            }
            auto array_id = od_doc->get_path<int>("/array/0/id");
            check(array_id.has_value(), "od array inherited get_path");
            if (array_id) {
              check_eq(*array_id, 1);
            }
          }
        }};

// @test inheritance.stream.parse_many_typed
[[maybe_unused]] static const registrar test_inheritance_stream_parse_many{
    "inheritance.stream.parse_many_typed", [] {
      const std::string input =
          "{\"id\":1,\"tag\":\"a\",\"bonus\":2,\"score\":1.5}\n"
          "{\"id\":3,\"tag\":\"b\",\"bonus\":null,\"score\":2.5}\n";
      auto records = reflect::json::parse_many_typed<inh_derived_t>(input);
      check(records.has_value(), "parse_many_typed inherited records");
      if (records) {
        check_eq(records->size(), std::size_t{2});
        check_eq((*records)[0].id, 1);
        check_eq((*records)[0].tag, std::string{"a"});
        check_eq(
            required_value((*records)[0].bonus, "records[0].bonus"), 2);
        check_eq((*records)[0].score, 1.5);
        check_eq((*records)[1].id, 3);
        check_eq((*records)[1].tag, std::string{"b"});
        check(!(*records)[1].bonus.has_value(),
              "null optional inherited stream");
        check_eq((*records)[1].score, 2.5);
      }

      const std::string array_input =
          R"([{"id":4,"tag":"d","score":4.5}])";
      auto tagged = reflect::json::parse_many_typed<inh_derived_t>(
          array_input, reflect::json::stream_format::comma_delimited_array);
      check(tagged.has_value(), "parse_many_typed inherited array format");
      if (tagged) {
        check_eq(tagged->size(), std::size_t{1});
        check_eq((*tagged)[0].id, 4);
        check_eq((*tagged)[0].score, 4.5);
      }

      const std::string bad =
          "{\"id\":1,\"tag\":\"a\",\"score\":1.0}\n"
          "{\"tag\":\"b\",\"score\":2.0}\n";
      auto failed = reflect::json::parse_many_typed<inh_derived_t>(bad);
      check(!failed.has_value(), "parse_many_typed missing inherited field");
      if (!failed) {
        check_eq(failed.error().code,
                 reflect::engine::error_code::missing_field);
        check_eq(failed.error().path, std::string{"/1/id"});
        check_eq(std::string_view{failed.error().message},
                 std::string_view{"missing field 'id'"});
        const std::size_t second_start =
            bad.find('{', bad.find('\n') + 1);
        check_eq(failed.error().offset, second_start);
        check_eq(failed.error().line, std::uint32_t{2});
        check_eq(failed.error().column, std::uint32_t{1});
      }
    }};

// Recursive inherited types: reflection must terminate on the cycle in trait
// checks while still traversing finite values at runtime.
struct rec_tree_base;
struct rec_tree_node;
struct rec_tree_base {
  std::vector<rec_tree_node> children;
};

struct rec_tree_node : rec_tree_base {
  int value = 0;
};

inline constexpr auto reflect_fields(const rec_tree_base&) {
  return std::tuple{field{"children", &rec_tree_base::children}};
}

inline constexpr auto reflect_fields(const rec_tree_node&) {
  return std::tuple{field{"value", &rec_tree_node::value}};
}

inline constexpr auto reflect_bases(const rec_tree_node&) {
  return std::tuple{base<rec_tree_base>{}};
}

// Recursive member first, string_view later: cycle handling must not hide the
// later member from the string_view trait.
struct rec_sv_base;
struct rec_sv_node;
struct rec_sv_base {
  std::vector<rec_sv_node> children;
  std::string_view label;
};

struct rec_sv_node : rec_sv_base {
  int id = 0;
};

[[maybe_unused]] inline constexpr auto reflect_fields(const rec_sv_base&) {
  return std::tuple{
      field{"children", &rec_sv_base::children},
      field{"label", &rec_sv_base::label},
  };
}

[[maybe_unused]] inline constexpr auto reflect_fields(const rec_sv_node&) {
  return std::tuple{field{"id", &rec_sv_node::id}};
}

[[maybe_unused]] inline constexpr auto reflect_bases(const rec_sv_node&) {
  return std::tuple{base<rec_sv_base>{}};
}

static_assert(!reflect::engine::contains_string_view_v<rec_tree_base>);
static_assert(!reflect::engine::contains_string_view_v<rec_tree_node>);
static_assert(
    !reflect::engine::contains_string_view_v<std::vector<rec_tree_node>>);
static_assert(
    !reflect::engine::contains_string_view_v<std::optional<rec_tree_node>>);
static_assert(reflect::engine::field_names_unique_v<rec_tree_node>);
static_assert(reflect::engine::detail::reflection_supported<rec_tree_node>());
static_assert(reflect::engine::contains_string_view_v<rec_sv_base>);
static_assert(reflect::engine::contains_string_view_v<rec_sv_node>);
static_assert(
    reflect::engine::contains_string_view_v<std::vector<rec_sv_node>>);
static_assert(
    reflect::engine::contains_string_view_v<std::optional<rec_sv_node>>);

// @test inheritance.recursive.traits_and_roundtrip
[[maybe_unused]] static const registrar test_inheritance_recursive_tree{
    "inheritance.recursive.traits_and_roundtrip", [] {
      rec_tree_node tree;
      tree.value = 1;
      tree.children.push_back(rec_tree_node{});
      tree.children[0].value = 2;
      tree.children[0].children.push_back(rec_tree_node{});
      tree.children[0].children[0].value = 3;
      const std::string tree_json =
          R"({"children":[{"children":[{"children":[],"value":3}],"value":2}],"value":1})";
      check_eq(stringify_of(tree), tree_json);

      const auto dom = dom_parse_ok<rec_tree_node>(tree_json);
      check_eq(dom.value, 1);
      check_eq(dom.children[0].value, 2);
      check_eq(dom.children[0].children[0].value, 3);
      const auto od = ondemand_parse_ok<rec_tree_node>(tree_json);
      check_eq(od.value, 1);
      check_eq(od.children[0].children[0].value, 3);

      const document doc = reflect::engine::to_document(tree);
      const auto from_doc = reflect::engine::from_document<rec_tree_node>(doc);
      check(from_doc.has_value(), "recursive inherited from_document");
      if (from_doc) {
        check_eq(from_doc->children[0].children[0].value, 3);
      }
      const auto from_val = reflect::engine::from_value<rec_tree_node>(doc.root());
      check(from_val.has_value(), "recursive inherited from_value");
      if (from_val) {
        check_eq(from_val->children[0].value, 2);
      }

      reflect::json::builder staged;
      staged.value(tree);
      auto staged_doc = staged.build();
      check(staged_doc.has_value(), "recursive inherited builder");
      if (staged_doc) {
        check_eq(reflect::json::stringify(*staged_doc), tree_json);
      }

      const auto records =
          reflect::json::parse_many_typed<rec_tree_node>(tree_json + "\n");
      check(records.has_value(), "recursive inherited stream parse");
      if (records) {
        check_eq(records->size(), std::size_t{1});
        check_eq((*records)[0].children[0].value, 2);
      }

      const std::string missing_child_value =
          R"({"children":[{"children":[]}],"value":1})";
      const auto dom_err = dom_parse_error<rec_tree_node>(missing_child_value);
      check_eq(dom_err.code, reflect::engine::error_code::missing_field);
      check(dom_err.message.find("missing field 'value'") != std::string::npos,
            "recursive inherited DOM missing field diagnostic");
      check_eq(dom_err.path, std::string{"/children/0/value"});
      const auto od_err =
          ondemand_parse_error<rec_tree_node>(missing_child_value);
      check_eq(od_err.code, reflect::engine::error_code::missing_field);
      check_eq(od_err.path, std::string{"/children/0/value"});
    }};

// @test inheritance.numeric.underflow_policy
[[maybe_unused]] static const registrar test_inheritance_underflow_policy{
    "inheritance.numeric.underflow_policy", [] {
      const std::string text =
          R"({"id":1,"tag":"t","bonus":2,"score":1e-400})";
      const auto dom = dom_parse_error<inh_derived_t>(text);
      check_eq(dom.code, reflect::engine::error_code::number_out_of_range);
      check_eq(dom.offset, text.find("1e-400"));
      const auto od = ondemand_parse_ok<inh_derived_t>(text);
      check_eq(od.score, 0.0);
      check_eq(od.id, 1);
    }};

// Shadowed member identifiers with distinct serialized names keep base and
// derived storage separate during extraction.
struct shadow_base_t {
  int value = 0;
  std::string label;
  std::int64_t trailing = 0;
};

struct shadow_derived_t : shadow_base_t {
  int value = 1;
  std::optional<int> bonus;
  std::vector<int> items;
};

constexpr auto reflect_fields(const shadow_base_t&) {
  return std::tuple{
      field{"base_value", &shadow_base_t::value},
      field{"label", &shadow_base_t::label},
      field{"trailing", &shadow_base_t::trailing},
  };
}

constexpr auto reflect_fields(const shadow_derived_t&) {
  return std::tuple{
      field{"value", &shadow_derived_t::value},
      field{"bonus", &shadow_derived_t::bonus},
      field{"items", &shadow_derived_t::items},
  };
}

constexpr auto reflect_bases(const shadow_derived_t&) {
  return std::tuple{base<shadow_base_t>{}};
}

struct shadow_holder_t {
  std::vector<shadow_derived_t> items;
  std::optional<shadow_derived_t> maybe;
  std::map<std::string, shadow_derived_t> named;
};

constexpr auto reflect_fields(const shadow_holder_t&) {
  return std::tuple{
      field{"items", &shadow_holder_t::items},
      field{"maybe", &shadow_holder_t::maybe},
      field{"named", &shadow_holder_t::named},
  };
}

// Names with identical first bytes and long shared prefixes exercise the
// linear metadata lookup fallback and wide byte comparisons.
struct scan_base_t {
  int one = 0;
  int two = 0;
};

struct scan_derived_t : scan_base_t {
  int three = 0;
  int four = 0;
};

constexpr auto reflect_fields(const scan_base_t&) {
  return std::tuple{
      field{"shared_prefix_alpha_one", &scan_base_t::one},
      field{"shared_prefix_alpha_two", &scan_base_t::two},
  };
}

constexpr auto reflect_fields(const scan_derived_t&) {
  return std::tuple{
      field{"shared_prefix_alpha_three", &scan_derived_t::three},
      field{"shared_prefix_alpha_four", &scan_derived_t::four},
  };
}

constexpr auto reflect_bases(const scan_derived_t&) {
  return std::tuple{base<scan_base_t>{}};
}

struct empty_key_base_t {
  int value = 0;
};

struct empty_key_derived_t : empty_key_base_t {
  int own = 0;
};

constexpr auto reflect_fields(const empty_key_base_t&) {
  return std::tuple{field{"", &empty_key_base_t::value}};
}

constexpr auto reflect_fields(const empty_key_derived_t&) {
  return std::tuple{field{"own", &empty_key_derived_t::own}};
}

constexpr auto reflect_bases(const empty_key_derived_t&) {
  return std::tuple{base<empty_key_base_t>{}};
}

std::string inherited_dynamic_base_name = "alpha_base";
std::string inherited_dynamic_derived_name = "alpha_own";

struct dyn_inh_base_t {
  std::string key_storage;
  int base_value = 0;

  dyn_inh_base_t() : key_storage(inherited_dynamic_base_name) {}
};

struct dyn_inh_derived_t : dyn_inh_base_t {
  std::string own_key_storage;
  int own_value = 0;

  dyn_inh_derived_t() : own_key_storage(inherited_dynamic_derived_name) {}
};

auto reflect_fields(const dyn_inh_base_t& input) {
  return std::tuple{
      field{std::string_view{input.key_storage}, &dyn_inh_base_t::base_value},
  };
}

auto reflect_fields(const dyn_inh_derived_t& input) {
  return std::tuple{
      field{std::string_view{input.own_key_storage},
            &dyn_inh_derived_t::own_value},
  };
}

auto reflect_bases(const dyn_inh_derived_t&) {
  return std::tuple{base<dyn_inh_base_t>{}};
}

struct dup_prec_base_t {
  int first = 0;
  int x = 0;
};

struct dup_prec_derived_t : dup_prec_base_t {
  int x = 1;
};

auto reflect_fields(const dup_prec_base_t&) {
  return std::tuple{
      field{"first", &dup_prec_base_t::first},
      field{"x", &dup_prec_base_t::x},
  };
}

auto reflect_fields(const dup_prec_derived_t&) {
  return std::tuple{field{"x", &dup_prec_derived_t::x}};
}

auto reflect_bases(const dup_prec_derived_t&) {
  return std::tuple{base<dup_prec_base_t>{}};
}

inline constexpr std::array<std::string_view, 8> chain_field_names{
    "a0", "b1", "c2", "d3", "e4", "f5", "g6", "h7"};

template <int Level>
struct chain_t : chain_t<Level - 1> {
  int value = Level;
};

template <>
struct chain_t<0> {
  int value = 0;
};

template <int Level>
auto reflect_fields(const chain_t<Level>&) {
  return std::tuple{
      field{chain_field_names[static_cast<std::size_t>(Level)],
            &chain_t<Level>::value},
  };
}

template <int Level>
auto reflect_bases(const chain_t<Level>&) {
  if constexpr (Level == 0) {
    return std::tuple<>{};
  } else {
    return std::tuple{base<chain_t<Level - 1>>{}};
  }
}

template <int Level>
const chain_t<Level>& chain_level(const chain_t<7>& object) {
  return static_cast<const chain_t<Level>&>(object);
}

// @test inheritance.extraction.shadowed_members_and_nested_containers
[[maybe_unused]] static const registrar test_inheritance_extraction_shadow{
    "inheritance.extraction.shadowed_members_and_nested_containers", [] {
      const shadow_derived_t parsed = document_extract_ok<shadow_derived_t>(
          R"({"items":[1,2],"base_value":5,"value":9,"label":"x","trailing":7})");
      check_eq(static_cast<const shadow_base_t&>(parsed).value, 5);
      check_eq(parsed.value, 9);
      check_eq(parsed.label, std::string{"x"});
      check_eq(parsed.trailing, std::int64_t{7});
      check(!parsed.bonus.has_value(), "optional shadow field absent");
      check_eq(parsed.items.size(), std::size_t{2});
      check_eq(parsed.items[0], 1);
      check_eq(parsed.items[1], 2);

      const auto label_error =
          document_extract_error<shadow_derived_t>(
              R"({"items":[],"base_value":1,"value":2,"label":3,"trailing":4})");
      check_eq(label_error.code, reflect::engine::error_code::type_mismatch);
      check_eq(label_error.message,
               std::string{"field 'label': expected string"});
      check_eq(label_error.path, std::string{"/label"});
      check_eq(label_error.offset, std::size_t{0});

      const std::string holder_text =
          R"({"items":[{"items":[],"base_value":1,"value":2,"label":"a",)"
          R"("trailing":3}],"maybe":null,"named":{"k":{"items":[4],"base_value":5,)"
          R"("value":6,"label":"b","trailing":7,"bonus":8}}})";
      const shadow_holder_t holder =
          document_extract_ok<shadow_holder_t>(holder_text);
      check_eq(holder.items.size(), std::size_t{1});
      check_eq(holder.items[0].value, 2);
      check_eq(holder.items[0].label, std::string{"a"});
      check(!holder.maybe.has_value(), "optional inherited container absent");
      check_eq(holder.named.size(), std::size_t{1});
      const auto named = holder.named.find("k");
      check(named != holder.named.end(), "named inherited member present");
      if (named != holder.named.end()) {
        check_eq(static_cast<const shadow_base_t&>(named->second).value, 5);
        check_eq(named->second.value, 6);
        check_eq(required_value(named->second.bonus, "named bonus"), 8);
        check_eq(named->second.items.size(), std::size_t{1});
        check_eq(named->second.items[0], 4);
      }

      const document roundtrip =
          reflect::engine::to_document(holder);
      const auto restored =
          reflect::engine::from_document<shadow_holder_t>(roundtrip);
      check(restored.has_value(), "inherited container roundtrip");
      if (restored) {
        check_eq(restored->items.size(), std::size_t{1});
        check_eq(restored->items[0].value, 2);
        check_eq(restored->named.at("k").value, 6);
      }

      const auto nested_error = document_extract_error<shadow_holder_t>(
          R"({"items":[{"items":[],"base_value":1,"value":2,"label":"a",)"
          R"("trailing":3},{"items":[],"base_value":1,"value":2,"label":9,)"
          R"("trailing":3}],"maybe":null,"named":{}})");
      check_eq(nested_error.code, reflect::engine::error_code::type_mismatch);
      check_eq(nested_error.message,
               std::string{"field 'items': field 'label': expected string"});
      check_eq(nested_error.path, std::string{"/items/1/label"});
    }};

// @test inheritance.extraction.prefix_names_empty_key_unknown_fields
[[maybe_unused]] static const registrar test_inheritance_extraction_scan{
    "inheritance.extraction.prefix_names_empty_key_unknown_fields", [] {
      const scan_derived_t parsed = document_extract_ok<scan_derived_t>(
          R"({"shared_prefix_alpha_four":4,"unknown_key":9,)"
          R"("shared_prefix_alpha_three":3,"shared_prefix_alpha_one":1,)"
          R"("shared_prefix_alpha_two":2})");
      check_eq(parsed.one, 1);
      check_eq(parsed.two, 2);
      check_eq(parsed.three, 3);
      check_eq(parsed.four, 4);

      const scan_derived_t updated = document_extract_ok<scan_derived_t>(
          R"({"shared_prefix_alpha_one":1,"shared_prefix_alpha_one":2,)"
          R"("shared_prefix_alpha_two":3,"shared_prefix_alpha_three":4,)"
          R"("shared_prefix_alpha_four":5})");
      check_eq(updated.one, 2);

      const auto near_miss = document_extract_error<scan_derived_t>(
          R"({"shared_prefix_alpha_onx":1,"shared_prefix_alpha_two":2,)"
          R"("shared_prefix_alpha_three":3,"shared_prefix_alpha_four":4})");
      check_eq(near_miss.code, reflect::engine::error_code::missing_field);
      check_eq(near_miss.message,
               std::string{"missing field 'shared_prefix_alpha_one'"});
      check_eq(near_miss.path,
               std::string{"/shared_prefix_alpha_one"});

      const empty_key_derived_t empty_key =
          document_extract_ok<empty_key_derived_t>(R"({"":3,"own":4})");
      check_eq(empty_key.value, 3);
      check_eq(empty_key.own, 4);
      const auto empty_missing =
          document_extract_error<empty_key_derived_t>(R"({"own":4})");
      check_eq(empty_missing.code,
               reflect::engine::error_code::missing_field);
      check_eq(empty_missing.message, std::string{"missing field ''"});
      check_eq(empty_missing.path, std::string{"/"});
    }};

// @test inheritance.extraction.dynamic_runtime_names
[[maybe_unused]] static const registrar test_inheritance_extraction_dynamic{
    "inheritance.extraction.dynamic_runtime_names", [] {
      inherited_dynamic_base_name = "alpha_base";
      inherited_dynamic_derived_name = "alpha_own";
      const dyn_inh_derived_t first = document_extract_ok<dyn_inh_derived_t>(
          R"({"alpha_base":11,"alpha_own":12})");
      check_eq(first.base_value, 11);
      check_eq(first.own_value, 12);

      // Same length and first byte as the cached shape: live bytes still win.
      inherited_dynamic_base_name = "alphb_base";
      inherited_dynamic_derived_name = "alphb_own";
      const dyn_inh_derived_t second = document_extract_ok<dyn_inh_derived_t>(
          R"({"alphb_base":21,"alphb_own":22})");
      check_eq(second.base_value, 21);
      check_eq(second.own_value, 22);
      const auto old_name = document_extract_error<dyn_inh_derived_t>(
          R"({"alpha_base":21,"alphb_own":22})");
      check_eq(old_name.code, reflect::engine::error_code::missing_field);
      check_eq(old_name.path, std::string{"/alphb_base"});

      // Different shape: metadata falls back to a linear name scan.
      inherited_dynamic_base_name = "gamma";
      inherited_dynamic_derived_name = "delta";
      const dyn_inh_derived_t third = document_extract_ok<dyn_inh_derived_t>(
          R"({"delta":32,"gamma":31})");
      check_eq(third.base_value, 31);
      check_eq(third.own_value, 32);

      // Empty live names use the linear fallback and still match the empty key.
      inherited_dynamic_base_name = "";
      inherited_dynamic_derived_name = "own";
      const dyn_inh_derived_t empty_dom =
          document_extract_ok<dyn_inh_derived_t>(R"({"own":42,"":41})");
      check_eq(empty_dom.base_value, 41);
      check_eq(empty_dom.own_value, 42);
      const dyn_inh_derived_t empty_od =
          ondemand_parse_ok<dyn_inh_derived_t>(R"({"own":52,"":51})");
      check_eq(empty_od.base_value, 51);
      check_eq(empty_od.own_value, 52);
      const auto empty_missing =
          document_extract_error<dyn_inh_derived_t>(R"({"own":42})");
      check_eq(empty_missing.code, reflect::engine::error_code::missing_field);
      check_eq(empty_missing.message, std::string{"missing field ''"});
      check_eq(empty_missing.path, std::string{"/"});

      // Runtime duplicate names still report duplicate_key before conversion.
      inherited_dynamic_base_name = "same_key";
      inherited_dynamic_derived_name = "same_key";
      const auto duplicate =
          document_extract_error<dyn_inh_derived_t>(R"({"same_key":1})");
      check_eq(duplicate.code, reflect::engine::error_code::duplicate_key);
      check_eq(duplicate.message,
               std::string{"duplicate reflected field name 'same_key'"});
      check_eq(duplicate.path, std::string{"/same_key"});
      inherited_dynamic_base_name = "alpha_base";
      inherited_dynamic_derived_name = "alpha_own";
    }};

// @test inheritance.extraction.error_precedence
[[maybe_unused]] static const registrar test_inheritance_extraction_precedence{
    "inheritance.extraction.error_precedence", [] {
      const auto missing_first =
          document_extract_error<dup_prec_derived_t>(R"({"x":5})");
      check_eq(missing_first.code,
               reflect::engine::error_code::missing_field);
      check_eq(missing_first.message,
               std::string{"missing field 'first'"});
      check_eq(missing_first.path, std::string{"/first"});

      const auto bad_first = document_extract_error<dup_prec_derived_t>(
          R"({"first":"bad","x":5})");
      check_eq(bad_first.code, reflect::engine::error_code::type_mismatch);
      check_eq(bad_first.message,
               std::string{"field 'first': expected integer"});
      check_eq(bad_first.path, std::string{"/first"});

      const auto missing_base_duplicate =
          document_extract_error<dup_prec_derived_t>(R"({"first":1})");
      check_eq(missing_base_duplicate.code,
               reflect::engine::error_code::missing_field);
      check_eq(missing_base_duplicate.message,
               std::string{"missing field 'x'"});
      check_eq(missing_base_duplicate.path, std::string{"/x"});

      const auto duplicate = document_extract_error<dup_prec_derived_t>(
          R"({"x":5,"first":1})");
      check_eq(duplicate.code, reflect::engine::error_code::duplicate_key);
      check_eq(duplicate.message,
               std::string{"duplicate reflected field name 'x'"});
      check_eq(duplicate.path, std::string{"/x"});
    }};

// @test inheritance.extraction.deep_chain
[[maybe_unused]] static const registrar test_inheritance_extraction_deep_chain{
    "inheritance.extraction.deep_chain", [] {
      const chain_t<7> parsed = document_extract_ok<chain_t<7>>(
          R"({"a0":0,"b1":1,"c2":2,"d3":3,"e4":4,"f5":5,"g6":6,"h7":7})");
      check_eq(chain_level<0>(parsed).value, 0);
      check_eq(chain_level<1>(parsed).value, 1);
      check_eq(chain_level<2>(parsed).value, 2);
      check_eq(chain_level<3>(parsed).value, 3);
      check_eq(chain_level<4>(parsed).value, 4);
      check_eq(chain_level<5>(parsed).value, 5);
      check_eq(chain_level<6>(parsed).value, 6);
      check_eq(chain_level<7>(parsed).value, 7);

      const auto deep_error =
          document_extract_error<chain_t<7>>(
              R"({"a0":0,"b1":1,"c2":2,"d3":3,"e4":4,"f5":5,"g6":"bad",)"
              R"("h7":7})");
      check_eq(deep_error.code, reflect::engine::error_code::type_mismatch);
      check_eq(deep_error.message,
               std::string{"field 'g6': expected integer"});
      check_eq(deep_error.path, std::string{"/g6"});

      const auto deep_missing = document_extract_error<chain_t<7>>(
          R"({"a0":0,"b1":1,"c2":2,"d3":3,"e4":4,"f5":5,"g6":6})");
      check_eq(deep_missing.code, reflect::engine::error_code::missing_field);
      check_eq(deep_missing.message, std::string{"missing field 'h7'"});
      check_eq(deep_missing.path, std::string{"/h7"});
    }};

struct deep_inherited_base_t {
  int base_value = 0;
};

struct deep_inherited_node_t : deep_inherited_base_t {
  std::vector<deep_inherited_node_t> children;
};

constexpr auto reflect_fields(const deep_inherited_base_t&) {
  return std::tuple{
      field{"base_value", &deep_inherited_base_t::base_value}};
}

constexpr auto reflect_fields(const deep_inherited_node_t&) {
  return std::tuple{
      field{"children", &deep_inherited_node_t::children}};
}

constexpr auto reflect_bases(const deep_inherited_node_t&) {
  return std::tuple{base<deep_inherited_base_t>{}};
}

// @test inheritance.depth_bound.recursive_chain
[[maybe_unused]] static const registrar test_inheritance_depth_bound_chain{
    "inheritance.depth_bound.recursive_chain", [] {
      const std::size_t levels =
          reflect::engine::reflection_max_depth / 2 - 1;
      reflect::engine::builder raw;
      std::uint32_t root = raw.make_object(
          {{"base_value", raw.make_int64(0)},
           {"children", raw.make_array({})}});
      for (std::size_t level = 0; level < levels; ++level) {
        const std::uint32_t array = raw.make_array({root});
        root = raw.make_object(
            {{"base_value", raw.make_int64(static_cast<std::int64_t>(
                                level + 1))},
             {"children", array}});
      }
      const document doc = raw.finish(root);
      auto boundary =
          reflect::engine::from_document<deep_inherited_node_t>(doc);
      check(boundary.has_value(),
            "inherited chain at exact depth bound converts");
      if (boundary) {
        const deep_inherited_node_t* cursor = &*boundary;
        std::size_t seen = 0;
        while (!cursor->children.empty()) {
          cursor = &cursor->children.front();
          ++seen;
        }
        check_eq(seen, levels);
        check_eq(cursor->base_value, 0);
      }

      const std::size_t malformed_levels = 80;
      reflect::engine::builder malformed;
      std::uint32_t bad_root = malformed.make_object(
          {{"base_value", malformed.make_string("bad")},
           {"children", malformed.make_array({})}});
      for (std::size_t level = 0; level < malformed_levels; ++level) {
        const std::uint32_t array = malformed.make_array({bad_root});
        bad_root = malformed.make_object(
            {{"base_value", malformed.make_int64(0)}, {"children", array}});
      }
      const document bad_doc = malformed.finish(bad_root);
      auto bad = reflect::engine::from_document<deep_inherited_node_t>(bad_doc);
      check(!bad.has_value(), "deep malformed inherited chain fails");
      if (!bad) {
        std::string expected_path;
        for (std::size_t level = 0; level < malformed_levels; ++level) {
          expected_path += "/children/0";
        }
        expected_path += "/base_value";
        check_eq(bad.error().code,
                 reflect::engine::error_code::type_mismatch);
        check_eq(bad.error().offset, std::size_t{0});
        check_eq(bad.error().line, std::uint32_t{0});
        check_eq(bad.error().column, std::uint32_t{0});
        check_eq(bad.error().path, expected_path);
        check(bad.error().message.ends_with("expected integer"),
              "deep inherited type error keeps leaf diagnostic");
      }

      const std::size_t deep_levels = 3000;
      reflect::engine::builder deep_raw;
      std::uint32_t deep_root = deep_raw.make_object(
          {{"base_value", deep_raw.make_int64(0)},
           {"children", deep_raw.make_array({})}});
      for (std::size_t level = 0; level < deep_levels; ++level) {
        const std::uint32_t array = deep_raw.make_array({deep_root});
        deep_root = deep_raw.make_object(
            {{"base_value", deep_raw.make_int64(0)}, {"children", array}});
      }
      const document deep_doc = deep_raw.finish(deep_root);
      auto deep =
          reflect::engine::from_document<deep_inherited_node_t>(deep_doc);
      check(!deep.has_value(), "deep inherited chain returns depth error");
      if (!deep) {
        check_eq(deep.error().code, reflect::engine::error_code::max_depth);
        check_eq(deep.error().path.size(), std::size_t{22528});
        check(deep.error().message.ends_with("maximum nesting depth exceeded"),
              "deep inherited depth diagnostic");
      }
    }};

struct flat_rt_duplicate_t {
  int first = 0;
  int second = 0;
};

auto reflect_fields(const flat_rt_duplicate_t&) {
  return std::tuple{
      field{"same", &flat_rt_duplicate_t::first},
      field{"same", &flat_rt_duplicate_t::second},
  };
}

// @test inheritance.extraction.flat_runtime_duplicate
[[maybe_unused]] static const registrar test_inheritance_flat_runtime_duplicate{
    "inheritance.extraction.flat_runtime_duplicate", [] {
      auto doc = reflect::json::parse(R"({"same":7})");
      check(doc.has_value(), "flat duplicate input document parses");
      if (!doc) {
        return;
      }
      auto from_doc =
          reflect::engine::from_document<flat_rt_duplicate_t>(*doc);
      check(!from_doc.has_value(), "flat duplicate field names rejected");
      if (!from_doc) {
        check_eq(from_doc.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(from_doc.error().message,
                 std::string{"duplicate reflected field name 'same'"});
        check_eq(from_doc.error().path, std::string{"/same"});
        check_eq(from_doc.error().offset, std::size_t{0});
      }
      auto from_value =
          reflect::engine::from_value<flat_rt_duplicate_t>(doc->root());
      check(!from_value.has_value(), "flat duplicate value rejected");
      if (!from_value) {
        check_eq(from_value.error().code,
                 reflect::engine::error_code::duplicate_key);
        check_eq(from_value.error().message,
                 std::string{"duplicate reflected field name 'same'"});
        check_eq(from_value.error().path, std::string{"/same"});
      }

      auto bad_doc = reflect::json::parse(R"({"same":"bad"})");
      check(bad_doc.has_value(), "flat duplicate bad-type document parses");
      if (bad_doc) {
        auto bad =
            reflect::engine::from_document<flat_rt_duplicate_t>(*bad_doc);
        check(!bad.has_value(), "first field error precedes later duplicate");
        if (!bad) {
          check_eq(bad.error().code,
                   reflect::engine::error_code::type_mismatch);
          check_eq(bad.error().message,
                   std::string{"field 'same': expected integer"});
          check_eq(bad.error().path, std::string{"/same"});
        }
      }
    }};

struct nested_flat_level_t {
  std::vector<nested_flat_level_t> children;
  std::optional<flat_rt_duplicate_t> leaf;
};

inline constexpr auto reflect_fields(const nested_flat_level_t&) {
  return std::tuple{
      field{"children", &nested_flat_level_t::children},
      field{"leaf", &nested_flat_level_t::leaf},
  };
}

#define REFLECT_LEGACY_TEST_FIELDS(X)                                      \
  X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12)    \
  X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23)      \
  X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33) X(34)      \
  X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42) X(43) X(44) X(45)      \
  X(46) X(47) X(48) X(49) X(50) X(51) X(52) X(53) X(54) X(55) X(56)      \
  X(57) X(58) X(59) X(60) X(61) X(62) X(63) X(64)

#define REFLECT_LEGACY_TEST_MEMBER(index) int field_##index = 0;

struct flat_legacy_unique_t {
  REFLECT_LEGACY_TEST_FIELDS(REFLECT_LEGACY_TEST_MEMBER)
};

struct flat_legacy_duplicate_t {
  REFLECT_LEGACY_TEST_FIELDS(REFLECT_LEGACY_TEST_MEMBER)
};

#undef REFLECT_LEGACY_TEST_MEMBER

#define REFLECT_LEGACY_UNIQUE_ENTRY(index) \
  field{"field_" #index, &flat_legacy_unique_t::field_##index},

auto reflect_fields(const flat_legacy_unique_t&) {
  return std::tuple{
      REFLECT_LEGACY_TEST_FIELDS(REFLECT_LEGACY_UNIQUE_ENTRY)};
}

#undef REFLECT_LEGACY_UNIQUE_ENTRY

#define REFLECT_LEGACY_DUPLICATE_ENTRY(index)                              \
  field{((index) < 2) ? "same" : "field_" #index,                          \
        &flat_legacy_duplicate_t::field_##index},

auto reflect_fields(const flat_legacy_duplicate_t&) {
  return std::tuple{
      REFLECT_LEGACY_TEST_FIELDS(REFLECT_LEGACY_DUPLICATE_ENTRY)};
}

#undef REFLECT_LEGACY_DUPLICATE_ENTRY
#undef REFLECT_LEGACY_TEST_FIELDS

// @test inheritance.extraction.flat_runtime_duplicate_slim_and_legacy
[[maybe_unused]] static const registrar
    test_inheritance_flat_runtime_duplicate_slim_and_legacy{
        "inheritance.extraction.flat_runtime_duplicate_slim_and_legacy", [] {
          auto flat_doc = reflect::json::parse(R"({"same":7})");
          check(flat_doc.has_value(), "flat duplicate input parses");
          if (flat_doc) {
            auto slim_depth = reflect::engine::detail::read_node<
                flat_rt_duplicate_t>(flat_doc->root(), 64);
            check(!slim_depth.has_value(),
                  "slim duplicate at depth bound rejected");
            if (!slim_depth) {
              check_eq(slim_depth.error().code,
                       reflect::engine::error_code::duplicate_key);
              check_eq(slim_depth.error().message,
                       std::string{
                           "duplicate reflected field name 'same'"});
              check_eq(slim_depth.error().path, std::string{"/same"});
              check_eq(slim_depth.error().offset, std::size_t{0});
            }
          }

          std::string nested_input =
              R"({"children":[],"leaf":{"same":7}})";
          for (std::size_t level = 0; level < 32; ++level) {
            nested_input =
                std::string{R"({"children":[)"} + nested_input + "]}";
          }
          auto nested_doc = reflect::json::parse(nested_input);
          check(nested_doc.has_value(), "nested slim duplicate parses");
          if (nested_doc) {
            std::string expected_path;
            std::string expected_message;
            for (std::size_t level = 0; level < 32; ++level) {
              expected_path += "/children/0";
              expected_message += "field 'children': ";
            }
            expected_path += "/leaf/same";
            expected_message +=
                "field 'leaf': duplicate reflected field name 'same'";
            auto slim_doc = reflect::engine::from_document<
                nested_flat_level_t>(*nested_doc);
            check(!slim_doc.has_value(),
                  "slim duplicate field names rejected");
            if (!slim_doc) {
              check_eq(slim_doc.error().code,
                       reflect::engine::error_code::duplicate_key);
              check_eq(slim_doc.error().message, expected_message);
              check_eq(slim_doc.error().path, expected_path);
              check_eq(slim_doc.error().offset, std::size_t{0});
            }
            auto slim_value = reflect::engine::from_value<
                nested_flat_level_t>(nested_doc->root());
            check(!slim_value.has_value(),
                  "slim duplicate value rejected");
            if (!slim_value) {
              check_eq(slim_value.error().code,
                       reflect::engine::error_code::duplicate_key);
              check_eq(slim_value.error().message, expected_message);
              check_eq(slim_value.error().path, expected_path);
              check_eq(slim_value.error().offset, std::size_t{0});
            }
          }

          auto duplicate_doc = reflect::json::parse(R"({"same":7})");
          check(duplicate_doc.has_value(),
                "legacy duplicate input parses");
          if (duplicate_doc) {
            auto legacy_doc = reflect::engine::from_document<
                flat_legacy_duplicate_t>(*duplicate_doc);
            check(!legacy_doc.has_value(),
                  "legacy duplicate field names rejected");
            if (!legacy_doc) {
              check_eq(legacy_doc.error().code,
                       reflect::engine::error_code::duplicate_key);
              check_eq(legacy_doc.error().message,
                       std::string{
                           "duplicate reflected field name 'same'"});
              check_eq(legacy_doc.error().path, std::string{"/same"});
              check_eq(legacy_doc.error().offset, std::size_t{0});
            }
            auto legacy_value = reflect::engine::from_value<
                flat_legacy_duplicate_t>(duplicate_doc->root());
            check(!legacy_value.has_value(),
                  "legacy duplicate value rejected");
            if (!legacy_value) {
              check_eq(legacy_value.error().code,
                       reflect::engine::error_code::duplicate_key);
              check_eq(legacy_value.error().message,
                       std::string{
                           "duplicate reflected field name 'same'"});
              check_eq(legacy_value.error().path, std::string{"/same"});
              check_eq(legacy_value.error().offset, std::size_t{0});
            }
          }

          auto bad_doc = reflect::json::parse(R"({"same":"bad"})");
          check(bad_doc.has_value(), "legacy bad-type input parses");
          if (bad_doc) {
            auto bad_doc_result = reflect::engine::from_document<
                flat_legacy_duplicate_t>(*bad_doc);
            check(!bad_doc_result.has_value(),
                  "legacy first field error precedes duplicate");
            if (!bad_doc_result) {
              check_eq(bad_doc_result.error().code,
                       reflect::engine::error_code::type_mismatch);
              check_eq(bad_doc_result.error().message,
                       std::string{"field 'same': expected integer"});
              check_eq(bad_doc_result.error().path,
                       std::string{"/same"});
              check_eq(bad_doc_result.error().offset, std::size_t{0});
            }
            auto bad_value_result = reflect::engine::from_value<
                flat_legacy_duplicate_t>(bad_doc->root());
            check(!bad_value_result.has_value(),
                  "legacy value first field error precedes duplicate");
            if (!bad_value_result) {
              check_eq(bad_value_result.error().code,
                       reflect::engine::error_code::type_mismatch);
              check_eq(bad_value_result.error().message,
                       std::string{"field 'same': expected integer"});
              check_eq(bad_value_result.error().path,
                       std::string{"/same"});
            }
          }

          std::string unique_input = "{";
          for (int index = 0; index < 65; ++index) {
            if (index != 0) {
              unique_input += ",";
            }
            unique_input += "\"field_";
            unique_input += std::to_string(index);
            unique_input += "\":";
            unique_input += std::to_string(index);
          }
          unique_input += "}";
          auto unique_doc = reflect::json::parse(unique_input);
          check(unique_doc.has_value(), "legacy unique input parses");
          if (unique_doc) {
            auto unique_result = reflect::engine::from_document<
                flat_legacy_unique_t>(*unique_doc);
            check(unique_result.has_value(),
                  "legacy unique fields convert");
            if (unique_result) {
              check_eq(unique_result->field_0, 0);
              check_eq(unique_result->field_32, 32);
              check_eq(unique_result->field_64, 64);
            }
            auto unique_value = reflect::engine::from_value<
                flat_legacy_unique_t>(unique_doc->root());
            check(unique_value.has_value(),
                  "legacy unique value converts");
            if (unique_value) {
              check_eq(unique_value->field_1, 1);
              check_eq(unique_value->field_63, 63);
            }
          }
        }};

}  // namespace
