#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

document parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    fail("expected parse to succeed for " + reflect::test::quote(input) +
         " but got " + reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_stringify(std::string_view input, std::string_view expected) {
  const document doc = parse_ok(input);
  check_eq(reflect::json::stringify(doc), std::string{expected});
  check_eq(reflect::json::stringify(doc.root()), std::string{expected});
}

void expect_roundtrip(std::string_view input) {
  const document first = parse_ok(input);
  const std::string text = reflect::json::stringify(first);
  auto second = reflect::json::parse(text);
  if (!second) {
    fail("roundtrip parse failed for " + reflect::test::quote(text) +
         ": " + reflect::test::describe(second.error()));
  }
  check_eq(reflect::json::stringify(*second), text);
}

// @test serializer.scalar.null
[[maybe_unused]] static const registrar test_serializer_scalar_null{
    "serializer.scalar.null", [] { expect_stringify("null", "null"); }};

// @test serializer.scalar.true_false
[[maybe_unused]] static const registrar test_serializer_scalar_true_false{
    "serializer.scalar.true_false", [] {
      expect_stringify("true", "true");
      expect_stringify("false", "false");
    }};

// @test serializer.scalar.integers
[[maybe_unused]] static const registrar test_serializer_scalar_integers{
    "serializer.scalar.integers", [] {
      expect_stringify("0", "0");
      expect_stringify("-0", "0");
      expect_stringify("42", "42");
      expect_stringify("-42", "-42");
      expect_stringify("9223372036854775807", "9223372036854775807");
      expect_stringify("-9223372036854775808", "-9223372036854775808");
    }};

// @test serializer.scalar.simple_doubles
[[maybe_unused]] static const registrar test_serializer_scalar_simple_doubles{
    "serializer.scalar.simple_doubles", [] {
      expect_stringify("1.5", "1.5");
      expect_stringify("-0.25", "-0.25");
      expect_stringify("-0.0", "-0");
      expect_stringify("0.0", "0");
    }};

// @test serializer.scalar.exponent_double_roundtrip
[[maybe_unused]] static const registrar test_serializer_scalar_exponent_double_roundtrip{
    "serializer.scalar.exponent_double_roundtrip", [] {
      expect_roundtrip("1e20");
      expect_roundtrip("1.234567890123456e-100");
      expect_roundtrip("-9.87654321e+50");
    }};

// @test serializer.scalar.double_integer_equivalence
[[maybe_unused]] static const registrar test_serializer_scalar_double_integer_equivalence{
    "serializer.scalar.double_integer_equivalence", [] {
      expect_stringify("1.0", "1");
      expect_stringify("-2.0", "-2");
    }};

// @test serializer.scalar.string_empty
[[maybe_unused]] static const registrar test_serializer_scalar_string_empty{
    "serializer.scalar.string_empty", [] {
      expect_stringify(R"json("")json", R"json("")json");
    }};

// @test serializer.scalar.string_plain
[[maybe_unused]] static const registrar test_serializer_scalar_string_plain{
    "serializer.scalar.string_plain", [] {
      expect_stringify(R"json("hello world")json", R"json("hello world")json");
    }};

// @test serializer.string.quote_escape
[[maybe_unused]] static const registrar test_serializer_string_quote_escape{
    "serializer.string.quote_escape", [] {
      expect_stringify(R"json("a\"b")json", R"json("a\"b")json");
    }};

// @test serializer.string.backslash_escape
[[maybe_unused]] static const registrar test_serializer_string_backslash_escape{
    "serializer.string.backslash_escape", [] {
      expect_stringify(R"json("a\\b")json", R"json("a\\b")json");
    }};

// @test serializer.string.solidus_is_not_escaped
[[maybe_unused]] static const registrar test_serializer_string_solidus_is_not_escaped{
    "serializer.string.solidus_is_not_escaped", [] {
      expect_stringify(R"json("a\/b")json", R"json("a/b")json");
    }};

// @test serializer.string.short_escapes
[[maybe_unused]] static const registrar test_serializer_string_short_escapes{
    "serializer.string.short_escapes", [] {
      expect_stringify(R"json("\b\f\n\r\t")json", R"json("\b\f\n\r\t")json");
    }};

// @test serializer.string.control_char_unicode_escape
[[maybe_unused]] static const registrar test_serializer_string_control_char_unicode_escape{
    "serializer.string.control_char_unicode_escape", [] {
      expect_stringify(R"json("\u0001\u001f")json", R"json("\u0001\u001f")json");
    }};

// @test serializer.string.nul_unicode_escape
[[maybe_unused]] static const registrar test_serializer_string_nul_unicode_escape{
    "serializer.string.nul_unicode_escape", [] {
      expect_stringify(R"json("\u0000")json", R"json("\u0000")json");
    }};

// @test serializer.string.unicode_is_preserved
[[maybe_unused]] static const registrar test_serializer_string_unicode_is_preserved{
    "serializer.string.unicode_is_preserved", [] {
      expect_stringify(R"json("zażółć gęślą jaźń")json",
                       R"json("zażółć gęślą jaźń")json");
      expect_stringify(R"json("\u00e9")json", R"json("é")json");
      expect_stringify(R"json("\uD83D\uDE00")json",
                       std::string{"\"\xF0\x9F\x98\x80\""});
    }};

// @test serializer.array.empty
[[maybe_unused]] static const registrar test_serializer_array_empty{
    "serializer.array.empty", [] { expect_stringify("[]", "[]"); }};

// @test serializer.array.mixed_scalars
[[maybe_unused]] static const registrar test_serializer_array_mixed_scalars{
    "serializer.array.mixed_scalars", [] {
      expect_stringify(R"json([null,true,false,1,2.5,"x"])json",
                       R"json([null,true,false,1,2.5,"x"])json");
    }};

// @test serializer.array.nested
[[maybe_unused]] static const registrar test_serializer_array_nested{
    "serializer.array.nested", [] {
      expect_stringify("[[],[1],[[2,3]]]", "[[],[1],[[2,3]]]");
    }};

// @test serializer.object.empty
[[maybe_unused]] static const registrar test_serializer_object_empty{
    "serializer.object.empty", [] { expect_stringify("{}", "{}"); }};

// @test serializer.object.member_values_are_not_null_regression
[[maybe_unused]] static const registrar test_serializer_object_member_values_are_not_null_regression{
    "serializer.object.member_values_are_not_null_regression", [] {
      expect_stringify(R"json({"a":[1,true,null,"x\n"]})json",
                       R"json({"a":[1,true,null,"x\n"]})json");
      expect_stringify(R"json({"a":1,"b":{"c":2}})json",
                       R"json({"a":1,"b":{"c":2}})json");
    }};

// @test serializer.object.key_escaping
[[maybe_unused]] static const registrar test_serializer_object_key_escaping{
    "serializer.object.key_escaping", [] {
      expect_stringify(R"json({"a\"b":1,"c\\d":2,"e\nf":3})json",
                       R"json({"a\"b":1,"c\\d":2,"e\nf":3})json");
    }};

// @test serializer.object.preserves_member_order
[[maybe_unused]] static const registrar test_serializer_object_preserves_member_order{
    "serializer.object.preserves_member_order", [] {
      expect_stringify(R"json({"z":1,"a":2,"m":3})json",
                       R"json({"z":1,"a":2,"m":3})json");
    }};

// @test serializer.object.duplicate_key_last_wins
[[maybe_unused]] static const registrar test_serializer_object_duplicate_key_last_wins{
    "serializer.object.duplicate_key_last_wins", [] {
      expect_stringify(R"json({"a":1,"a":2})json", R"json({"a":2})json");
      expect_stringify(R"json({"a":1,"b":2,"a":[3]})json",
                       R"json({"a":[3],"b":2})json");
    }};

// @test serializer.object.nested_arrays
[[maybe_unused]] static const registrar test_serializer_object_nested_arrays{
    "serializer.object.nested_arrays", [] {
      expect_roundtrip(R"json({"matrix":[[1,2],[3,4]],"empty":[[]]})json");
    }};

// @test serializer.roundtrip.complex_document
[[maybe_unused]] static const registrar test_serializer_roundtrip_complex_document{
    "serializer.roundtrip.complex_document", [] {
      expect_roundtrip(
          R"json({"users":[{"id":1,"name":"Alice","active":true,"score":9.5,"tags":["a","b"],"meta":null},{"id":2,"name":"Bob","active":false,"score":-1.25,"tags":[],"meta":{"x":[1,2,3]}}],"count":2})json");
    }};

// @test serializer.roundtrip.escaped_values
[[maybe_unused]] static const registrar test_serializer_roundtrip_escaped_values{
    "serializer.roundtrip.escaped_values", [] {
      expect_roundtrip(R"json({"text":"line1\nline2\t\"quoted\" \\ slash / \u0001"})json");
    }};

// @test serializer.manual.builder_document
[[maybe_unused]] static const registrar test_serializer_manual_builder_document{
    "serializer.manual.builder_document", [] {
      builder b;
      const std::uint32_t value_id = b.make_int64(7);
      const std::uint32_t key_id = b.make_string("n");
      const std::uint32_t object_id = b.make_object(
          {reflect::engine::builder::object_entry{"n", value_id}});
      static_cast<void>(key_id);
      const document doc = b.finish(object_id);
      check_eq(reflect::json::stringify(doc), std::string{R"json({"n":7})json"});
    }};

// @test serializer.manual.value_overload
[[maybe_unused]] static const registrar test_serializer_manual_value_overload{
    "serializer.manual.value_overload", [] {
      const document doc = parse_ok(R"json({"a":[1,2,3]})json");
      check_eq(reflect::json::stringify(doc.root()["a"]),
               std::string{"[1,2,3]"});
      check_eq(reflect::json::stringify(doc.root()["missing"]),
               std::string{"null"});
    }};

// @test serializer.manual.non_finite_double_is_null
[[maybe_unused]] static const registrar test_serializer_manual_non_finite_double_is_null{
    "serializer.manual.non_finite_double_is_null", [] {
      builder b;
      const std::uint32_t nan_id =
          b.make_double(std::numeric_limits<double>::quiet_NaN());
      const document nan_doc = b.finish(nan_id);
      check_eq(reflect::json::stringify(nan_doc), std::string{"null"});

      builder b2;
      const std::uint32_t inf_id =
          b2.make_double(std::numeric_limits<double>::infinity());
      const document inf_doc = b2.finish(inf_id);
      check_eq(reflect::json::stringify(inf_doc), std::string{"null"});
    }};

// @test serializer.document.default_is_null
[[maybe_unused]] static const registrar test_serializer_document_default_is_null{
    "serializer.document.default_is_null", [] {
      const document doc;
      check_eq(reflect::json::stringify(doc), std::string{"null"});
    }};

// @test serializer.array.empty_nested_objects
[[maybe_unused]] static const registrar test_serializer_array_empty_nested_objects{
    "serializer.array.empty_nested_objects", [] {
      expect_stringify("[{},[],{}]", "[{},[],{}]");
    }};

// @test serializer.string.long_escape_run
[[maybe_unused]] static const registrar test_serializer_string_long_escape_run{
    "serializer.string.long_escape_run", [] {
      std::string input = "\"";
      for (int i = 0; i < 64; ++i) {
        input += R"json(\n)json";
      }
      input += "\"";
      const document doc = parse_ok(input);
      const std::string out = reflect::json::stringify(doc);
      check_eq(out, input);
    }};

// @test serializer.double.large_and_small_roundtrip
[[maybe_unused]] static const registrar test_serializer_double_large_and_small_roundtrip{
    "serializer.double.large_and_small_roundtrip", [] {
      expect_roundtrip("1e308");
      expect_roundtrip("-1e308");
      expect_roundtrip("5e-324");
      expect_roundtrip("2.2250738585072014e-308");
    }};

// @test serializer.c3.long_plain_and_control_strings
[[maybe_unused]] static const registrar test_serializer_c3_long_plain_and_control_strings{
    "serializer.c3.long_plain_and_control_strings", [] {
      std::string plain = "\"";
      plain.append(200, 'z');
      plain.push_back('"');
      const document plain_doc = parse_ok(plain);
      check_eq(reflect::json::stringify(plain_doc), plain);
      std::string control = "\"";
      for (int i = 0; i < 16; ++i) {
        control.push_back('a');
        control += "\\u0001\\b\\f";
      }
      control.push_back('"');
      const document control_doc = parse_ok(control);
      const std::string out = reflect::json::stringify(control_doc);
      check_eq(out, control);
    }};

// @test serializer.c3.large_mixed_document_roundtrip
[[maybe_unused]] static const registrar test_serializer_c3_large_mixed_document_roundtrip{
    "serializer.c3.large_mixed_document_roundtrip", [] {
      std::string input = "{\"items\":[";
      for (int i = 0; i < 120; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += "{\"id\":" + std::to_string(i) +
                 ",\"v\":" + std::to_string(i * 3) + ".25}";
      }
      input += "],\"ok\":true,\"none\":null}";
      const document doc = parse_ok(input);
      const std::string out = reflect::json::stringify(doc);
      auto roundtrip = reflect::json::parse(out);
      check(roundtrip.has_value(), "large mixed document roundtrips");
      if (roundtrip) {
        check_eq(roundtrip->node_count(), doc.node_count());
        check_eq(roundtrip->root()["items"].size(), std::size_t{120});
        check_eq(roundtrip->root()["items"][119]["id"].as_int64(),
                 std::int64_t{119});
      }
    }};


enum class serializer_test_mode { fast, balanced, safe };

auto reflect_enum(const serializer_test_mode&) {
  return std::tuple{
      reflect::engine::enum_entry<serializer_test_mode>{
          serializer_test_mode::fast, "fast"},
      reflect::engine::enum_entry<serializer_test_mode>{
          serializer_test_mode::balanced, "balanced"},
      reflect::engine::enum_entry<serializer_test_mode>{
          serializer_test_mode::safe, "safe"},
  };
}

enum class serializer_test_flag : bool { off = false, on = true };

struct serializer_test_inner {
  std::string text;
  int count = 0;
};

auto reflect_fields(const serializer_test_inner&) {
  return std::tuple{
      field{"text", &serializer_test_inner::text},
      field{"count", &serializer_test_inner::count},
  };
}

struct serializer_test_payload {
  std::string name;
  std::string escaped;
  std::int64_t id = 0;
  std::uint64_t big = 0;
  double score = 0.0;
  float ratio = 0.0F;
  long double wide = 0.0L;
  bool active = false;
  std::optional<int> maybe;
  std::vector<int> numbers;
  std::vector<bool> flags;
  std::array<int, 2> pair_array{{0, 0}};
  std::pair<std::string, int> entry;
  std::tuple<int, bool, std::string> triple;
  std::map<std::string, int> ordered;
  std::unordered_map<std::string, int> unordered;
  serializer_test_mode mode = serializer_test_mode::fast;
  serializer_test_inner inner;
};

auto reflect_fields(const serializer_test_payload&) {
  return std::tuple{
      field{"name", &serializer_test_payload::name},
      field{"escaped", &serializer_test_payload::escaped},
      field{"id", &serializer_test_payload::id},
      field{"big", &serializer_test_payload::big},
      field{"score", &serializer_test_payload::score},
      field{"ratio", &serializer_test_payload::ratio},
      field{"wide", &serializer_test_payload::wide},
      field{"active", &serializer_test_payload::active},
      field{"maybe", &serializer_test_payload::maybe},
      field{"numbers", &serializer_test_payload::numbers},
      field{"flags", &serializer_test_payload::flags},
      field{"pair_array", &serializer_test_payload::pair_array},
      field{"entry", &serializer_test_payload::entry},
      field{"triple", &serializer_test_payload::triple},
      field{"ordered", &serializer_test_payload::ordered},
      field{"unordered", &serializer_test_payload::unordered},
      field{"mode", &serializer_test_payload::mode},
      field{"inner", &serializer_test_payload::inner},
  };
}

struct serializer_test_empty {};

auto reflect_fields(const serializer_test_empty&) { return std::tuple<>{}; }

template <class T>
std::string legacy_stringify_default(const T& value) {
  const document doc = reflect::engine::to_document(value);
  return reflect::json::stringify(doc);
}

template <class T>
std::string legacy_stringify(const T& value,
                             const reflect::json::write_options& options) {
  const document doc = reflect::engine::to_document(value);
  return reflect::json::stringify(doc, options);
}

template <class T>
void expect_direct_equivalence(const T& value) {
  const std::string expected = legacy_stringify_default(value);
  check_eq(reflect::json::stringify(value), expected);
  std::string reused = "stale output must be replaced";
  reflect::json::stringify_to(reused, value);
  check_eq(reused, expected);
  reused.assign(4096, 'x');
  reflect::json::stringify_to(reused, value);
  check_eq(reused, expected);

  reflect::json::write_options pretty;
  pretty.pretty = true;
  pretty.trailing_newline = true;
  check_eq(reflect::json::stringify(value, pretty),
           legacy_stringify(value, pretty));
  std::string pretty_out = "stale";
  reflect::json::stringify_to(pretty_out, value, pretty);
  check_eq(pretty_out, legacy_stringify(value, pretty));

  reflect::json::write_options sorted;
  sorted.sort_keys = true;
  sorted.indent = 4;
  check_eq(reflect::json::stringify(value, sorted),
           legacy_stringify(value, sorted));

  reflect::json::write_options ascii;
  ascii.escape_non_ascii = true;
  check_eq(reflect::json::stringify(value, ascii),
           legacy_stringify(value, ascii));

  reflect::json::write_options newline;
  newline.trailing_newline = true;
  check_eq(reflect::json::stringify(value, newline),
           legacy_stringify(value, newline));
}

serializer_test_payload make_payload() {
  serializer_test_payload payload;
  payload.name = "plain ascii name";
  payload.escaped = "quote\" slash\\ control\x01\n\t end";
  payload.escaped += "\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87";  // Polish text
  payload.id = -1234567890123LL;
  payload.big = std::numeric_limits<std::uint64_t>::max();
  payload.score = -0.0;
  payload.ratio = 1.5F;
  payload.wide = 3.25L;
  payload.active = true;
  payload.maybe = 42;
  payload.numbers = {1, -2, 3};
  payload.flags = {true, false, true};
  payload.pair_array = {7, 8};
  payload.entry = {"key", 9};
  payload.triple = {10, false, "tail"};
  payload.ordered = {{"b", 2}, {"a", 1}};
  payload.unordered = {{"z", 26}, {"a", 1}, {"m", 13}};
  payload.mode = serializer_test_mode::balanced;
  payload.inner = serializer_test_inner{"inner", 11};
  return payload;
}

// @test serializer.typed.direct_equivalence
[[maybe_unused]] static const registrar test_serializer_typed_direct_equivalence{
    "serializer.typed.direct_equivalence", [] {
      expect_direct_equivalence(make_payload());
      expect_direct_equivalence(serializer_test_payload{});
      expect_direct_equivalence(serializer_test_empty{});
      expect_direct_equivalence(std::string{"raw \xC3\x28 bytes \xFF"});
      expect_direct_equivalence(std::string_view{"view text"});
      expect_direct_equivalence(std::optional<int>{});
      expect_direct_equivalence(std::vector<bool>{true, false, true});
      expect_direct_equivalence(std::vector<serializer_test_inner>{
          {"one", 1}, {"two", 2}});
      expect_direct_equivalence(std::map<std::string_view, int>{
          {"b", 2}, {"a", 1}});
      expect_direct_equivalence(std::unordered_map<std::string, int>{
          {"b", 2}, {"a", 1}, {"c", 3}});
      expect_direct_equivalence(std::array<int, 0>{});
      expect_direct_equivalence(std::tuple<>{});
      expect_direct_equivalence(std::pair<std::string, int>{"k", 4});
      expect_direct_equivalence(serializer_test_mode::safe);
      expect_direct_equivalence(serializer_test_flag::on);
      expect_direct_equivalence(static_cast<serializer_test_flag>(true));
    }};

// @test serializer.typed.scalar_boundaries_equivalence
[[maybe_unused]] static const registrar test_serializer_typed_scalar_boundaries{
    "serializer.typed.scalar_boundaries_equivalence", [] {
      expect_direct_equivalence(std::int64_t{0});
      expect_direct_equivalence(std::numeric_limits<std::int64_t>::min());
      expect_direct_equivalence(std::numeric_limits<std::int64_t>::max());
      expect_direct_equivalence(std::numeric_limits<std::uint64_t>::max());
      expect_direct_equivalence(
          static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()));
      expect_direct_equivalence(
          static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) +
          1ULL);
      expect_direct_equivalence(std::uint8_t{255});
      expect_direct_equivalence(-0.0);
      expect_direct_equivalence(0.0);
      expect_direct_equivalence(std::numeric_limits<double>::infinity());
      expect_direct_equivalence(-std::numeric_limits<double>::infinity());
      expect_direct_equivalence(std::numeric_limits<double>::quiet_NaN());
      expect_direct_equivalence(std::numeric_limits<float>::quiet_NaN());
      expect_direct_equivalence(std::numeric_limits<long double>::infinity());
      expect_direct_equivalence(double{1e20});
      expect_direct_equivalence(double{-1.234567890123456e-100});
      expect_direct_equivalence(std::string{});
      std::string raw;
      raw.push_back('\xFF');
      raw.push_back('\xC3');
      raw.push_back('(');
      raw.push_back('\0');
      raw.push_back('\x1F');
      expect_direct_equivalence(raw);
    }};

// @test serializer.typed.enum_error_preserves_output
[[maybe_unused]] static const registrar test_serializer_typed_enum_error{
    "serializer.typed.enum_error_preserves_output", [] {
      const serializer_test_mode bad =
          static_cast<serializer_test_mode>(99);
      bool threw = false;
      try {
        static_cast<void>(reflect::json::stringify(bad));
      } catch (const std::invalid_argument& problem) {
        threw = std::string_view{problem.what()}.find("reflect_enum") !=
                std::string_view::npos;
      }
      check(threw, "direct stringify throws enum hook message");
      std::string out = "keep me";
      threw = false;
      try {
        reflect::json::stringify_to(out, bad);
      } catch (const std::invalid_argument&) {
        threw = true;
      }
      check(threw, "direct stringify_to throws for unlisted enum");
      check_eq(out, std::string{"keep me"});

      serializer_test_payload payload = make_payload();
      payload.mode = bad;
      out = "keep nested";
      threw = false;
      try {
        reflect::json::stringify_to(out, payload);
      } catch (const std::invalid_argument&) {
        threw = true;
      }
      check(threw, "nested unlisted enum throws");
      check_eq(out, std::string{"keep nested"});
    }};

// @test serializer.typed.stringify_to_reuse_checksum
[[maybe_unused]] static const registrar test_serializer_typed_stringify_to_reuse{
    "serializer.typed.stringify_to_reuse_checksum", [] {
      std::vector<serializer_test_inner> items;
      for (int i = 0; i < 1000; ++i) {
        items.push_back(serializer_test_inner{"item_" + std::to_string(i), i});
      }
      const std::string expected = legacy_stringify_default(items);
      std::string out;
      for (int pass = 0; pass < 3; ++pass) {
        reflect::json::stringify_to(out, items);
        check_eq(out, expected);
      }
      check_eq(reflect::json::stringify(items), expected);
      auto parsed = reflect::json::parse(out);
      check(parsed.has_value(), "direct typed output reparses");
      if (parsed) {
        check_eq(parsed->root().size(), std::size_t{1000});
        check_eq(parsed->root()[999]["count"].as_int64(),
                 std::int64_t{999});
      }
    }};


struct serializer_test_view_holder {
  std::string_view text;
  int count = 0;
};

auto reflect_fields(const serializer_test_view_holder&) {
  return std::tuple{
      field{"text", &serializer_test_view_holder::text},
      field{"count", &serializer_test_view_holder::count},
  };
}

// @test serializer.typed.stringify_to_self_alias
[[maybe_unused]] static const registrar test_serializer_typed_stringify_to_self_alias{
    "serializer.typed.stringify_to_self_alias", [] {
      std::string text = "self \" quote\\ control\x01";
      const std::string expected = legacy_stringify_default(text);
      reflect::json::stringify_to(text, text);
      check_eq(text, expected);

      std::string long_text = "begin ";
      long_text.append(40000, 'x');
      long_text += " end";
      const std::string long_expected = legacy_stringify_default(long_text);
      reflect::json::stringify_to(long_text, long_text);
      check_eq(long_text, long_expected);

      std::string view_target = "view \" text";
      const std::string_view view_input = view_target;
      const std::string view_expected = legacy_stringify_default(view_input);
      reflect::json::stringify_to(view_target, view_input);
      check_eq(view_target, view_expected);

      std::string long_view_target = "view ";
      long_view_target.append(40000, 'v');
      const std::string_view long_view_input = long_view_target;
      const std::string long_view_expected =
          legacy_stringify_default(long_view_input);
      reflect::json::stringify_to(long_view_target, long_view_input);
      check_eq(long_view_target, long_view_expected);

      std::string holder_target = "holder ";
      holder_target.append(40000, 'h');
      const serializer_test_view_holder holder{holder_target, 5};
      const std::string holder_expected = legacy_stringify_default(holder);
      reflect::json::stringify_to(holder_target, holder);
      check_eq(holder_target, holder_expected);
    }};

struct serializer_test_alias_holder {
  std::string name;
  int count = 0;
  std::vector<std::string> tags;
  std::optional<std::string> note;
};

auto reflect_fields(const serializer_test_alias_holder&) {
  return std::tuple{
      field{"name", &serializer_test_alias_holder::name},
      field{"count", &serializer_test_alias_holder::count},
      field{"tags", &serializer_test_alias_holder::tags},
      field{"note", &serializer_test_alias_holder::note},
  };
}

struct serializer_test_alias_child {
  std::string label;
};

auto reflect_fields(const serializer_test_alias_child&) {
  return std::tuple{
      field{"label", &serializer_test_alias_child::label},
  };
}

struct serializer_test_alias_parent {
  serializer_test_alias_child child;
  std::string other;
};

auto reflect_fields(const serializer_test_alias_parent&) {
  return std::tuple{
      field{"child", &serializer_test_alias_parent::child},
      field{"other", &serializer_test_alias_parent::other},
  };
}

// @test serializer.typed.stringify_to_nested_string_alias
[[maybe_unused]] static const registrar test_serializer_typed_nested_string_alias{
    "serializer.typed.stringify_to_nested_string_alias", [] {
      {
        std::vector<std::string> values{"alpha", "beta"};
        const std::string expected = reflect::json::stringify(values);
        reflect::json::stringify_to(values[0], values);
        check_eq(values[0], expected);
        check_eq(values[1], std::string{"beta"});
      }
      {
        std::vector<std::string> values{"", "beta"};
        const std::string expected = reflect::json::stringify(values);
        reflect::json::stringify_to(values[0], values);
        check_eq(values[0], expected);
        check_eq(values[1], std::string{"beta"});
      }
      {
        std::vector<std::string> values{std::string(200, 'a'), "tail"};
        const std::string expected = reflect::json::stringify(values);
        reflect::json::stringify_to(values[1], values);
        check_eq(values[1], expected);
        check_eq(values[0], std::string(200, 'a'));
      }
      {
        std::pair<std::string, int> item{"hello", 1};
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(item.first, item);
        check_eq(item.first, expected);
        check_eq(item.second, 1);
      }
      {
        std::pair<std::string, std::string> item{"hello",
                                                 std::string(300, 'b')};
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(item.second, item);
        check_eq(item.second, expected);
        check_eq(item.first, std::string{"hello"});
      }
      {
        std::array<std::string, 2> items{"left", "right"};
        const std::string expected = reflect::json::stringify(items);
        reflect::json::stringify_to(items[1], items);
        check_eq(items[1], expected);
        check_eq(items[0], std::string{"left"});
      }
      {
        std::tuple<int, std::string> item{7, "tuple"};
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(std::get<1>(item), item);
        check_eq(std::get<1>(item), expected);
        check_eq(std::get<0>(item), 7);
      }
      {
        std::optional<std::string> item = std::string("hello");
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(*item, item);
        check_eq(*item, expected);
      }
      {
        std::optional<std::string> item = std::string(400, 'c');
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(*item, item);
        check_eq(*item, expected);
      }
      {
        serializer_test_alias_holder holder{"hello", 1, {"a", "b"},
                                            std::string("note")};
        const std::string expected = reflect::json::stringify(holder);
        reflect::json::stringify_to(holder.name, holder);
        check_eq(holder.name, expected);
        check_eq(holder.count, 1);
        check_eq(holder.tags.size(), std::size_t{2});
      }
      {
        serializer_test_alias_holder holder{"hello", 1, {"a", "b"},
                                            std::string("note")};
        const std::string expected = reflect::json::stringify(holder);
        reflect::json::stringify_to(holder.tags[1], holder);
        check_eq(holder.tags[1], expected);
        check_eq(holder.tags[0], std::string{"a"});
      }
      {
        serializer_test_alias_holder holder{"hello", 1, {"a", "b"},
                                            std::string("note")};
        const std::string expected = reflect::json::stringify(holder);
        reflect::json::stringify_to(*holder.note, holder);
        check_eq(*holder.note, expected);
        check_eq(holder.name, std::string{"hello"});
      }
      {
        serializer_test_alias_parent parent{{"child"}, "top"};
        const std::string expected = reflect::json::stringify(parent);
        reflect::json::stringify_to(parent.child.label, parent);
        check_eq(parent.child.label, expected);
        check_eq(parent.other, std::string{"top"});
      }
      {
        std::map<std::string, std::string> item{{"key", "value"}};
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(item.begin()->second, item);
        check_eq(item.begin()->second, expected);
      }
      {
        std::unordered_map<std::string, std::vector<std::string>> item{
            {"key", {"first", "second"}}};
        const std::string expected = reflect::json::stringify(item);
        reflect::json::stringify_to(item.begin()->second[0], item);
        check_eq(item.begin()->second[0], expected);
        check_eq(item.begin()->second[1], std::string{"second"});
      }
    }};

struct serializer_test_tree {
  int value = 0;
  std::vector<serializer_test_tree> children;
  serializer_test_mode mode = serializer_test_mode::fast;
};

auto reflect_fields(const serializer_test_tree&) {
  return std::tuple{
      field{"value", &serializer_test_tree::value},
      field{"children", &serializer_test_tree::children},
      field{"mode", &serializer_test_tree::mode},
  };
}

// @test serializer.typed.recursive_reflection_equivalence
[[maybe_unused]] static const registrar test_serializer_typed_recursive_reflection{
    "serializer.typed.recursive_reflection_equivalence", [] {
      serializer_test_tree tree;
      tree.value = 1;
      tree.children.push_back(serializer_test_tree{});
      tree.children[0].value = 2;
      tree.children[0].mode = serializer_test_mode::safe;
      tree.children[0].children.push_back(serializer_test_tree{});
      tree.children[0].children[0].value = 3;
      const std::string expected = legacy_stringify_default(tree);
      check_eq(reflect::json::stringify(tree), expected);
      std::string out = "stale";
      reflect::json::stringify_to(out, tree);
      check_eq(out, expected);

      tree.children[0].mode = static_cast<serializer_test_mode>(99);
      std::string preserved = "keep";
      bool threw = false;
      try {
        reflect::json::stringify_to(preserved, tree);
      } catch (const std::invalid_argument&) {
        threw = true;
      }
      check(threw, "recursive unlisted enum throws");
      check_eq(preserved, std::string{"keep"});
    }};



// @test serializer.deep.document_nesting
[[maybe_unused]] static const registrar test_serializer_deep_document_nesting{
    "serializer.deep.document_nesting", [] {
      constexpr std::size_t depth = 200000;
      reflect::engine::builder b;
      std::uint32_t root = b.make_int64(1);
      for (std::size_t level = 0; level < depth; ++level) {
        root = b.make_array({root});
      }
      const document doc = b.finish(root);
      const std::string out = reflect::json::stringify(doc);
      check_eq(out.size(), depth * 2 + 1);
      check_eq(out.front(), '[');
      check_eq(out.back(), ']');
    }};

// @test serializer.deep.option_parity
[[maybe_unused]] static const registrar test_serializer_deep_option_parity{
    "serializer.deep.option_parity", [] {
      constexpr std::size_t depth = 300;
      reflect::engine::builder array_builder;
      std::uint32_t array_root = array_builder.make_int64(1);
      for (std::size_t level = 0; level < depth; ++level) {
        array_root = array_builder.make_array({array_root});
      }
      const document array_doc = array_builder.finish(array_root);

      std::string compact;
      compact.append(depth, '[');
      compact.push_back('1');
      compact.append(depth, ']');
      check_eq(reflect::json::stringify(array_doc), compact);

      std::string pretty;
      for (std::size_t level = 0; level < depth; ++level) {
        pretty += "[\n";
      }
      pretty.push_back('1');
      for (std::size_t level = 0; level < depth; ++level) {
        pretty += "\n]";
      }
      reflect::json::write_options pretty_options;
      pretty_options.pretty = true;
      pretty_options.indent = 0;
      check_eq(reflect::json::stringify(array_doc, pretty_options), pretty);

      reflect::engine::builder object_builder;
      std::uint32_t object_root = object_builder.make_int64(1);
      for (std::size_t level = 0; level < depth; ++level) {
        const std::uint32_t key =
            object_builder.make_int64(static_cast<std::int64_t>(level));
        object_root = object_builder.make_object(
            {{"b", key}, {"a", object_root}});
      }
      const document object_doc = object_builder.finish(object_root);
      std::string sorted;
      sorted = "1";
      for (std::size_t level = 0; level < depth; ++level) {
        sorted = "{\"a\":" + sorted + ",\"b\":" +
                 std::to_string(level) + "}";
      }
      reflect::json::write_options sorted_options;
      sorted_options.sort_keys = true;
      check_eq(reflect::json::stringify(object_doc, sorted_options), sorted);
    }};

}  // namespace
