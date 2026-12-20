#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::builder;
using reflect::engine::document;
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

}  // namespace
