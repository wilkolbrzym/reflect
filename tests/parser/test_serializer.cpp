#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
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

// Independent byte-at-a-time reference for string escaping, including the
// escape_non_ascii UTF-8 decoder fallback for malformed bytes.
std::string reference_escape(std::string_view text, bool escape_non_ascii) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out;
  out.push_back('"');
  const auto put_unit = [&out](std::uint32_t unit) {
    out += "\\u";
    out.push_back(digits[static_cast<std::size_t>((unit >> 12U) & 0x0FU)]);
    out.push_back(digits[static_cast<std::size_t>((unit >> 8U) & 0x0FU)]);
    out.push_back(digits[static_cast<std::size_t>((unit >> 4U) & 0x0FU)]);
    out.push_back(digits[static_cast<std::size_t>(unit & 0x0FU)]);
  };
  const auto byte_at = [&text](std::size_t index) {
    return static_cast<unsigned char>(text[index]);
  };
  std::size_t pos = 0;
  while (pos < text.size()) {
    const unsigned char byte = byte_at(pos);
    if (byte == 0x22U) {
      out += "\\\"";
      ++pos;
      continue;
    }
    if (byte == 0x5CU) {
      out += "\\\\";
      ++pos;
      continue;
    }
    if (byte == 0x08U) {
      out += "\\b";
      ++pos;
      continue;
    }
    if (byte == 0x0CU) {
      out += "\\f";
      ++pos;
      continue;
    }
    if (byte == 0x0AU) {
      out += "\\n";
      ++pos;
      continue;
    }
    if (byte == 0x0DU) {
      out += "\\r";
      ++pos;
      continue;
    }
    if (byte == 0x09U) {
      out += "\\t";
      ++pos;
      continue;
    }
    if (byte < 0x20U) {
      put_unit(static_cast<std::uint32_t>(byte));
      ++pos;
      continue;
    }
    if (!escape_non_ascii || byte < 0x80U) {
      out.push_back(static_cast<char>(byte));
      ++pos;
      continue;
    }
    std::uint32_t codepoint = 0;
    std::size_t length = 0;
    if (byte >= 0xC2U && byte <= 0xDFU && pos + 1U < text.size()) {
      const unsigned char b1 = byte_at(pos + 1U);
      if ((b1 & 0xC0U) == 0x80U) {
        codepoint = (static_cast<std::uint32_t>(byte & 0x1FU) << 6U) |
                    static_cast<std::uint32_t>(b1 & 0x3FU);
        length = 2U;
      }
    } else if (byte >= 0xE0U && byte <= 0xEFU && pos + 2U < text.size()) {
      const unsigned char b1 = byte_at(pos + 1U);
      const unsigned char b2 = byte_at(pos + 2U);
      if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U &&
          !(byte == 0xE0U && b1 < 0xA0U) && !(byte == 0xEDU && b1 >= 0xA0U)) {
        codepoint = (static_cast<std::uint32_t>(byte & 0x0FU) << 12U) |
                    (static_cast<std::uint32_t>(b1 & 0x3FU) << 6U) |
                    static_cast<std::uint32_t>(b2 & 0x3FU);
        length = 3U;
      }
    } else if (byte >= 0xF0U && byte <= 0xF4U && pos + 3U < text.size()) {
      const unsigned char b1 = byte_at(pos + 1U);
      const unsigned char b2 = byte_at(pos + 2U);
      const unsigned char b3 = byte_at(pos + 3U);
      if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U &&
          (b3 & 0xC0U) == 0x80U && !(byte == 0xF0U && b1 < 0x90U) &&
          !(byte == 0xF4U && b1 >= 0x90U)) {
        codepoint = (static_cast<std::uint32_t>(byte & 0x07U) << 18U) |
                    (static_cast<std::uint32_t>(b1 & 0x3FU) << 12U) |
                    (static_cast<std::uint32_t>(b2 & 0x3FU) << 6U) |
                    static_cast<std::uint32_t>(b3 & 0x3FU);
        length = 4U;
      }
    }
    if (length == 0U) {
      put_unit(static_cast<std::uint32_t>(byte));
      ++pos;
      continue;
    }
    if (codepoint <= 0xFFFFU) {
      put_unit(codepoint);
    } else {
      const std::uint32_t adjusted = codepoint - 0x10000U;
      put_unit(static_cast<std::uint32_t>(0xD800U + (adjusted >> 10U)));
      put_unit(static_cast<std::uint32_t>(0xDC00U + (adjusted & 0x3FFU)));
    }
    pos += length;
  }
  out.push_back('"');
  return out;
}

std::string reference_object(
    std::initializer_list<std::pair<std::string_view, std::string_view>> members,
    bool escape_non_ascii) {
  std::string out;
  out.push_back('{');
  bool first = true;
  for (const auto& [key, value] : members) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    out += reference_escape(key, escape_non_ascii);
    out.push_back(':');
    out += reference_escape(value, escape_non_ascii);
  }
  out.push_back('}');
  return out;
}

document make_string_document(std::string_view text) {
  builder b;
  const std::uint32_t id = b.make_string(text);
  return b.finish(id);
}

document make_object_document(
    std::initializer_list<std::pair<std::string_view, std::string_view>> members) {
  builder b;
  std::vector<builder::object_entry> entries;
  entries.reserve(members.size());
  for (const auto& [key, value] : members) {
    const std::uint32_t value_id = b.make_string(value);
    entries.push_back(builder::object_entry{key, value_id});
  }
  const std::uint32_t object_id = b.make_object(std::move(entries));
  return b.finish(object_id);
}

std::string escaped_boundary_text(std::size_t length) {
  std::string text(length, 'b');
  const auto put = [&text](std::size_t index, char value) {
    if (index < text.size()) {
      text[index] = value;
    }
  };
  put(0U, '"');
  put(1U, '\x01');
  put(length / 2U, '\\');
  put(30U, '\n');
  put(31U, '\x00');
  put(32U, '\t');
  put(62U, '\x1f');
  put(63U, '"');
  put(64U, '\\');
  put(94U, '\x7f');
  put(95U, '"');
  put(126U, '\x1f');
  put(127U, '\\');
  put(128U, '\n');
  if (length > 0U) {
    text[length - 1U] = '"';
  }
  return text;
}

struct isa_override_scope {
  isa_override_scope() { reflect::simd::clear_isa_override(); }
  ~isa_override_scope() { reflect::simd::clear_isa_override(); }
  isa_override_scope(const isa_override_scope&) = delete;
  isa_override_scope& operator=(const isa_override_scope&) = delete;
};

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

// @test serializer.scalar.int64_boundaries
[[maybe_unused]] static const registrar test_serializer_scalar_int64_boundaries{
    "serializer.scalar.int64_boundaries", [] {
      std::vector<std::int64_t> values;
      values.push_back(0);
      values.push_back(1);
      values.push_back(-1);
      values.push_back(9);
      values.push_back(10);
      values.push_back(-9);
      values.push_back(-10);
      std::int64_t power = 10;
      for (int digits = 2; digits <= 18; ++digits) {
        values.push_back(power - 1);
        values.push_back(power);
        values.push_back(power + 1);
        values.push_back(-power);
        values.push_back(-(power - 1));
        if (digits < 18) {
          power *= 10;
        }
      }
      values.push_back(std::numeric_limits<std::int64_t>::max());
      values.push_back(std::numeric_limits<std::int64_t>::max() - 1);
      values.push_back(std::numeric_limits<std::int64_t>::min());
      values.push_back(std::numeric_limits<std::int64_t>::min() + 1);
      std::uint64_t state = 0x9e3779b97f4a7c15ULL;
      for (int index = 0; index < 256; ++index) {
        state = state * 6364136223846793005ULL +
                1442695040888963407ULL;
        std::int64_t value = static_cast<std::int64_t>(state);
        if (index % 3 == 0) {
          value = static_cast<std::int64_t>(state % 1000000ULL) - 500000LL;
        } else if (index % 3 == 1) {
          const std::uint64_t magnitude = state % 999999999999999999ULL;
          value = (state & 1U) != 0U ? -static_cast<std::int64_t>(magnitude)
                                     : static_cast<std::int64_t>(magnitude);
        }
        values.push_back(value);
      }
      for (const std::int64_t value : values) {
        char buffer[32];
        const auto [end, error] =
            std::to_chars(buffer, buffer + sizeof(buffer), value);
        check(error == std::errc{}, "to_chars formats int64 boundary");
        const std::string expected(buffer, end);
        check_eq(reflect::json::stringify(value), expected);
        std::string reused = "stale";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, expected);
        expect_stringify(expected, expected);
      }
      const std::string typed = reflect::json::stringify(values);
      auto parsed = reflect::json::parse(typed);
      check(parsed.has_value(), "int64 boundary array reparses");
      if (parsed) {
        check_eq(reflect::json::stringify(*parsed), typed);
      }
    }};

// @test serializer.small_document.buffer_paths
[[maybe_unused]] static const registrar test_serializer_small_document_buffer_paths{
    "serializer.small_document.buffer_paths", [] {
      expect_stringify("[]", "[]");
      expect_stringify("{}", "{}");
      expect_stringify("[1,2,3,4,5]", "[1,2,3,4,5]");
      expect_stringify(R"json("hello world")json", R"json("hello world")json");
      const std::string tiny_object =
          R"json({"id":42,"name":"alice","active":true})json";
      expect_stringify(tiny_object, tiny_object);
      const document doc = parse_ok(tiny_object);
      std::string out;
      reflect::json::stringify_to(out, doc);
      check_eq(out, tiny_object);
      out.assign(512, 'x');
      reflect::json::stringify_to(out, doc);
      check_eq(out, tiny_object);
      out.assign(512, 'x');
      reflect::json::stringify_to(out, doc.root());
      check_eq(out, tiny_object);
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

  for (std::size_t indent = 0; indent <= 8; ++indent) {
    for (const bool sorted_keys : {false, true}) {
      for (const bool escape_ascii : {false, true}) {
        for (const bool trailing : {false, true}) {
          reflect::json::write_options matrix;
          matrix.pretty = true;
          matrix.indent = indent;
          matrix.sort_keys = sorted_keys;
          matrix.escape_non_ascii = escape_ascii;
          matrix.trailing_newline = trailing;
          const std::string expected_matrix = legacy_stringify(value, matrix);
          check_eq(reflect::json::stringify(value, matrix), expected_matrix);
          std::string reused_matrix = "stale output must be replaced";
          reflect::json::stringify_to(reused_matrix, value, matrix);
          check_eq(reused_matrix, expected_matrix);
        }
      }
    }
  }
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

// @test serializer.typed.leaf_direct_exactness
[[maybe_unused]] static const registrar test_serializer_typed_leaf_direct_exactness{
    "serializer.typed.leaf_direct_exactness", [] {
      constexpr std::int64_t signed_values[] = {
          0,
          1,
          -1,
          9,
          10,
          99,
          100,
          999,
          1000,
          9999,
          10000,
          12345,
          99999,
          100000,
          123456789,
          99999999,
          100000000,
          1234567890,
          4294967295LL,
          std::numeric_limits<std::int64_t>::max(),
          std::numeric_limits<std::int64_t>::min(),
      };
      for (const std::int64_t value : signed_values) {
        const std::string expected = std::to_string(value);
        check_eq(reflect::json::stringify(value), expected);
        check_eq(reflect::json::stringify(value),
                 legacy_stringify_default(value));
        std::string reused(512U, 'z');
        reflect::json::stringify_to(reused, value);
        check_eq(reused, expected);
      }
      constexpr std::uint64_t unsigned_values[] = {
          0U,
          1U,
          12345U,
          99999999U,
          100000000U,
          4294967295U,
          static_cast<std::uint64_t>(
              std::numeric_limits<std::int64_t>::max()),
          std::numeric_limits<std::uint64_t>::max(),
      };
      for (const std::uint64_t value : unsigned_values) {
        const std::string expected = legacy_stringify_default(value);
        check_eq(reflect::json::stringify(value), expected);
        std::string reused(512U, 'z');
        reflect::json::stringify_to(reused, value);
        check_eq(reused, expected);
        if (value <= static_cast<std::uint64_t>(
                         std::numeric_limits<std::int64_t>::max())) {
          check_eq(expected, std::to_string(value));
        }
      }
      check_eq(reflect::json::stringify(std::int32_t{-42}),
               std::string{"-42"});
      check_eq(reflect::json::stringify(std::uint32_t{12345}),
               std::string{"12345"});
      check_eq(reflect::json::stringify(true), std::string{"true"});
      check_eq(reflect::json::stringify(false), std::string{"false"});

      constexpr std::size_t clean_lengths[] = {
          0U,   1U,   7U,   8U,   9U,   15U,  16U,  17U,  31U,
          32U,  33U,  63U,  64U,  65U,  66U,  127U, 512U, 513U};
      for (const std::size_t length : clean_lengths) {
        std::string text(length, 'a');
        if (length >= 2U) {
          text[0] = 'A';
          text[length - 1U] = 'z';
        }
        const std::string expected = "\"" + text + "\"";
        check_eq(reflect::json::stringify(text), expected);
        check_eq(reflect::json::stringify(std::string_view{text}), expected);
        std::string reused(30000U, 'q');
        reflect::json::stringify_to(reused, text);
        check_eq(reused, expected);
        reused.assign(30000U, 'x');
        reflect::json::stringify_to(reused, std::string_view{text});
        check_eq(reused, expected);
      }

      std::string special = "prefix-\x01-\"-\x5c-\xC3\xA9-";
      special += std::string(48U, 'q');
      special.push_back('\0');
      special += "tail";
      const std::string plain_expected = reference_escape(special, false);
      const std::string ascii_expected = reference_escape(special, true);
      check_eq(reflect::json::stringify(special), plain_expected);
      check_eq(reflect::json::stringify(std::string_view{special}),
               plain_expected);
      std::string reused(30000U, 's');
      reflect::json::stringify_to(reused, special);
      check_eq(reused, plain_expected);
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      check_eq(reflect::json::stringify(special, ascii), ascii_expected);
      reused.assign(30000U, 's');
      reflect::json::stringify_to(reused, special, ascii);
      check_eq(reused, ascii_expected);

      std::string self = "clean-string-";
      self += std::string(70U, 'm');
      const std::string self_expected = legacy_stringify_default(self);
      reflect::json::stringify_to(self, self);
      check_eq(self, self_expected);
    }};

struct serializer_test_inherited_base {
  int id = 0;
  std::string tag;
};

auto reflect_fields(const serializer_test_inherited_base&) {
  return std::tuple{
      field{"id", &serializer_test_inherited_base::id},
      field{"tag", &serializer_test_inherited_base::tag},
  };
}

struct serializer_test_inherited : serializer_test_inherited_base {
  std::string note;
  int count = 0;
};

auto reflect_fields(const serializer_test_inherited&) {
  return std::tuple{
      field{"note", &serializer_test_inherited::note},
      field{"count", &serializer_test_inherited::count},
  };
}

auto reflect_bases(const serializer_test_inherited&) {
  return std::tuple{
      reflect::engine::base<serializer_test_inherited_base>{}};
}

struct serializer_test_inherited_holder {
  serializer_test_inherited item;
  bool active = false;
};

auto reflect_fields(const serializer_test_inherited_holder&) {
  return std::tuple{
      field{"item", &serializer_test_inherited_holder::item},
      field{"active", &serializer_test_inherited_holder::active},
  };
}

// @test serializer.typed.inherited_reflection_fallback
[[maybe_unused]] static const registrar test_serializer_typed_inherited_fallback{
    "serializer.typed.inherited_reflection_fallback", [] {
      serializer_test_inherited value;
      value.id = 7;
      value.tag = "base";
      value.note = std::string(64U, 'n');
      value.count = -3;
      const std::string expected =
          R"({"id":7,"tag":"base","note":")" + std::string(64U, 'n') +
          R"(","count":-3})";
      check_eq(reflect::json::stringify(value), expected);
      check_eq(reflect::json::stringify(value),
               legacy_stringify_default(value));
      std::string reused(5000U, 'r');
      reflect::json::stringify_to(reused, value);
      check_eq(reused, expected);

      reflect::json::write_options pretty;
      pretty.pretty = true;
      pretty.indent = 4U;
      pretty.sort_keys = true;
      check_eq(reflect::json::stringify(value, pretty),
               legacy_stringify(value, pretty));

      serializer_test_inherited_holder holder;
      holder.item = value;
      holder.active = true;
      const std::string expected_holder = legacy_stringify_default(holder);
      check_eq(reflect::json::stringify(holder), expected_holder);
      reused.assign(5000U, 'h');
      reflect::json::stringify_to(reused, holder);
      check_eq(reused, expected_holder);

      constexpr double precision_values[] = {
          0.1, 1.0 / 3.0, 1e-7, 1e20, -0.0, 12.5};
      for (const double precision_value : precision_values) {
        const std::string expected_precision =
            legacy_stringify_default(precision_value);
        check_eq(reflect::json::stringify(precision_value),
                 expected_precision);
        reused.assign(256U, 'p');
        reflect::json::stringify_to(reused, precision_value);
        check_eq(reused, expected_precision);
      }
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

// @test serializer.dom.stringify_to_borrowed_alias
[[maybe_unused]] static const registrar test_serializer_dom_stringify_to_borrowed_alias{
    "serializer.dom.stringify_to_borrowed_alias", [] {
      const auto check_alias = [](std::string source,
                                  const reflect::json::write_options& options,
                                  bool value_overload) {
        auto parsed = reflect::json::parser::parse_borrowed(source);
        if (!parsed) {
          fail("expected borrowed parse to succeed but got " +
               reflect::test::describe(parsed.error()));
        }
        const std::string expected =
            value_overload ? reflect::json::stringify(parsed->root(), options)
                           : reflect::json::stringify(*parsed, options);
        if (value_overload) {
          reflect::json::stringify_to(source, parsed->root(), options);
        } else {
          reflect::json::stringify_to(source, *parsed, options);
        }
        check_eq(source, expected);
      };

      const auto long_root_string = [] {
        return "\"" + std::string(40000, 'a') + "\"";
      };
      check_alias(long_root_string(), {}, false);
      check_alias(long_root_string(), {}, true);

      reflect::json::write_options pretty;
      pretty.pretty = true;
      const auto pretty_object = [] {
        std::string source = "{\"a\":\"";
        source.append(40000, 'p');
        source += "\"}";
        return source;
      };
      check_alias(pretty_object(), pretty, false);
      check_alias(pretty_object(), pretty, true);

      reflect::json::write_options escape;
      escape.escape_non_ascii = true;
      const auto non_ascii_string = [] {
        std::string source = "\"";
        for (int index = 0; index < 20000; ++index) {
          source += "\xC3\xA9";
        }
        source.push_back('"');
        return source;
      };
      check_alias(non_ascii_string(), escape, false);
      check_alias(non_ascii_string(), escape, true);

      reflect::json::write_options sorted;
      sorted.sort_keys = true;
      const auto reversed_object = [] {
        std::string source = "{\"b\":\"";
        source.append(20000, 'x');
        source += "\",\"a\":\"";
        source.append(20000, 'y');
        source += "\"}";
        return source;
      };
      check_alias(reversed_object(), sorted, false);
      check_alias(reversed_object(), sorted, true);

      {
        std::string source = long_root_string();
        source.reserve(200000);
        auto parsed = reflect::json::parser::parse_borrowed(source);
        if (!parsed) {
          fail("expected borrowed parse to succeed but got " +
               reflect::test::describe(parsed.error()));
        }
        const std::string expected = reflect::json::stringify(*parsed);
        reflect::json::stringify_to(source, *parsed);
        check_eq(source, expected);
      }

      {
        std::string source = long_root_string();
        document doc;
        auto parsed =
            reflect::json::parser::parse_into_borrowed(doc, source);
        if (!parsed) {
          fail("expected borrowed parse into document to succeed but got " +
               reflect::test::describe(parsed.error()));
        }
        const std::string expected = reflect::json::stringify(doc);
        reflect::json::stringify_to(source, doc);
        check_eq(source, expected);
      }
    }};

// @test serializer.typed.stringify_to_cleared_capacity_alias
[[maybe_unused]] static const registrar
    test_serializer_typed_cleared_capacity_alias{
        "serializer.typed.stringify_to_cleared_capacity_alias", [] {
          {
            const std::string text(40000, 'a');
            std::string target = "X" + text;
            const std::string_view view(target.data() + 1, text.size());
            const std::string expected =
                reflect::json::stringify(std::string_view{text});
            target.clear();
            reflect::json::stringify_to(target, view);
            check_eq(target, expected);
          }
          {
            std::string text(40000, 'a');
            for (std::size_t index = 0; index < text.size(); index += 97U) {
              text[index] = (index % 2U == 0U) ? '"' : '\\';
            }
            std::string target = "X" + text;
            const std::string_view view(target.data() + 1, text.size());
            const std::string expected = reflect::json::stringify(view);
            target.clear();
            reflect::json::stringify_to(target, view);
            check_eq(target, expected);
          }
          {
            const std::string text(12000, 's');
            std::string target = text;
            target.reserve(text.size() * 2U);
            const std::string_view view(target.data() + 1000U, 10000U);
            const std::string expected = reflect::json::stringify(view);
            target.resize(100U);
            reflect::json::stringify_to(target, view);
            check_eq(target, expected);
          }
          reflect::json::write_options pretty;
          pretty.pretty = true;
          pretty.indent = 2;
          pretty.trailing_newline = true;
          for (const bool use_pretty : {false, true}) {
            const reflect::json::write_options options =
                use_pretty ? pretty : reflect::json::write_options{};
            {
              std::string target = "X" + std::string(12000, 'h');
              const std::string_view view(target.data() + 1, 12000);
              const serializer_test_view_holder holder{view, 5};
              const std::string expected =
                  reflect::json::stringify(holder, options);
              target.clear();
              reflect::json::stringify_to(target, holder, options);
              check_eq(target, expected);
            }
            {
              std::string target(12000, 'h');
              target.reserve(24000);
              const std::string_view view(target.data() + 1000U, 10000U);
              const serializer_test_view_holder holder{view, 5};
              const std::string expected =
                  reflect::json::stringify(holder, options);
              target.resize(100U);
              reflect::json::stringify_to(target, holder, options);
              check_eq(target, expected);
            }
          }
        }};

std::string_view serializer_test_descriptor_name;
std::string_view serializer_test_descriptor_mode_name;
std::string_view serializer_test_descriptor_pretty_mode_name;

struct serializer_test_descriptor_item {
  int value = 7;
};

auto reflect_fields(const serializer_test_descriptor_item&) {
  return std::tuple{
      field{serializer_test_descriptor_name,
            &serializer_test_descriptor_item::value},
  };
}

struct serializer_test_descriptor_child {
  std::string text;
};

auto reflect_fields(const serializer_test_descriptor_child&) {
  return std::tuple{
      field{serializer_test_descriptor_name,
            &serializer_test_descriptor_child::text},
  };
}

struct serializer_test_descriptor_parent {
  serializer_test_descriptor_child child;
};

auto reflect_fields(const serializer_test_descriptor_parent&) {
  return std::tuple{
      field{"child", &serializer_test_descriptor_parent::child},
  };
}

enum class serializer_test_descriptor_mode { ready };

auto reflect_enum(const serializer_test_descriptor_mode&) {
  return std::tuple{
      reflect::engine::enum_entry<serializer_test_descriptor_mode>{
          serializer_test_descriptor_mode::ready,
          serializer_test_descriptor_mode_name},
  };
}

enum class serializer_test_descriptor_pretty_mode { ready };

auto reflect_enum(const serializer_test_descriptor_pretty_mode&) {
  return std::tuple{
      reflect::engine::enum_entry<serializer_test_descriptor_pretty_mode>{
          serializer_test_descriptor_pretty_mode::ready,
          serializer_test_descriptor_pretty_mode_name},
  };
}

// @test serializer.typed.stringify_to_descriptor_name_alias
[[maybe_unused]] static const registrar
    test_serializer_typed_descriptor_name_alias{
        "serializer.typed.stringify_to_descriptor_name_alias", [] {
          const auto check_alias =
              [](std::string target, std::size_t view_offset,
                 std::size_t view_length,
                 const reflect::json::write_options& options, bool clear,
                 bool shrink) {
                serializer_test_descriptor_name =
                    std::string_view{target.data() + view_offset,
                                     view_length};
                const serializer_test_descriptor_item value{};
                const std::string expected =
                    reflect::json::stringify(value, options);
                if (clear) {
                  target.clear();
                } else if (shrink) {
                  target.resize(100U);
                }
                reflect::json::stringify_to(target, value, options);
                check_eq(target, expected);
                check_eq(value.value, 7);
              };

          for (const bool use_pretty : {false, true}) {
            reflect::json::write_options options;
            if (use_pretty) {
              options.pretty = true;
              options.indent = 4;
              options.trailing_newline = true;
            }
            check_alias("X" + std::string(40000, 'a'), 1, 40000, options,
                        false, false);
            check_alias("X" + std::string(12000, 'b'), 1, 12000, options,
                        true, false);
            std::string shrunk(12000, 'c');
            shrunk.reserve(24000);
            check_alias(std::move(shrunk), 1000, 10000, options, false,
                        true);

            std::string target = "X" + std::string(12000, 'n');
            serializer_test_descriptor_name =
                std::string_view{target.data() + 1, 12000};
            const serializer_test_descriptor_parent parent{{"payload"}};
            const std::string expected =
                reflect::json::stringify(parent, options);
            target.clear();
            reflect::json::stringify_to(target, parent, options);
            check_eq(target, expected);
            check_eq(parent.child.text, std::string{"payload"});
          }
          serializer_test_descriptor_name = {};
        }};

// @test serializer.typed.stringify_to_enum_name_alias
[[maybe_unused]] static const registrar
    test_serializer_typed_enum_name_alias{
        "serializer.typed.stringify_to_enum_name_alias", [] {
          {
            std::string target(12000, 'e');
            serializer_test_descriptor_mode_name =
                std::string_view{target.data(), target.size()};
            const auto mode = serializer_test_descriptor_mode::ready;
            const std::string expected = reflect::json::stringify(mode);
            reflect::json::stringify_to(target, mode);
            check_eq(target, expected);
          }
          {
            reflect::json::write_options pretty;
            pretty.pretty = true;
            pretty.indent = 2;
            pretty.trailing_newline = true;
            std::string target = "X" + std::string(12000, 'p');
            serializer_test_descriptor_pretty_mode_name =
                std::string_view{target.data() + 1, 12000};
            const auto mode =
                serializer_test_descriptor_pretty_mode::ready;
            const std::string expected =
                reflect::json::stringify(mode, pretty);
            target.clear();
            reflect::json::stringify_to(target, mode, pretty);
            check_eq(target, expected);
          }
          serializer_test_descriptor_mode_name = {};
          serializer_test_descriptor_pretty_mode_name = {};
        }};

// @test serializer.dom.stringify_to_cleared_borrowed_alias
[[maybe_unused]] static const registrar
    test_serializer_dom_cleared_borrowed_alias{
        "serializer.dom.stringify_to_cleared_borrowed_alias", [] {
          reflect::json::write_options pretty;
          pretty.pretty = true;
          pretty.indent = 2;
          pretty.sort_keys = true;
          pretty.trailing_newline = true;
          const auto check_cleared = [](std::string source,
                                        const reflect::json::write_options&
                                            options,
                                        bool value_overload) {
            source.reserve(source.size() + 65536U);
            auto parsed = reflect::json::parser::parse_borrowed(source);
            if (!parsed) {
              fail("expected borrowed parse to succeed but got " +
                   reflect::test::describe(parsed.error()));
            }
            const std::string expected =
                value_overload
                    ? reflect::json::stringify(parsed->root(), options)
                    : reflect::json::stringify(*parsed, options);
            source.clear();
            if (value_overload) {
              reflect::json::stringify_to(source, parsed->root(), options);
            } else {
              reflect::json::stringify_to(source, *parsed, options);
            }
            check_eq(source, expected);
          };

          const std::string object_source =
              "{\"a\":\"" + std::string(1000, 'b') + "\"}";
          check_cleared(object_source, pretty, false);
          check_cleared(object_source, pretty, true);
          const std::string string_source =
              "\"" + std::string(40000, 'q') + "\"";
          check_cleared(string_source, {}, false);
          check_cleared(string_source, {}, true);

          std::string source = object_source;
          source.reserve(source.size() + 65536U);
          document doc;
          auto parsed =
              reflect::json::parser::parse_into_borrowed(doc, source);
          if (!parsed) {
            fail("expected borrowed parse into document to succeed but got " +
                 reflect::test::describe(parsed.error()));
          }
          const std::string expected =
              reflect::json::stringify(doc, pretty);
          source.clear();
          reflect::json::stringify_to(source, doc, pretty);
          check_eq(source, expected);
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

      for (const std::size_t boundary :
           {std::size_t{31}, std::size_t{32}, std::size_t{33}}) {
        reflect::engine::builder boundary_builder;
        std::uint32_t boundary_root = boundary_builder.make_int64(7);
        std::string boundary_expected = "7";
        for (std::size_t level = 0; level < boundary; ++level) {
          const std::uint32_t key = boundary_builder.make_int64(
              static_cast<std::int64_t>(level));
          boundary_root = boundary_builder.make_object(
              {{"b", key}, {"a", boundary_root}});
          boundary_expected =
              "{\"a\":" + boundary_expected + ",\"b\":" +
              std::to_string(level) + "}";
        }
        const document boundary_doc = boundary_builder.finish(boundary_root);
        check_eq(reflect::json::stringify(boundary_doc, sorted_options),
                 boundary_expected);
      }
    }};

// @test serializer.avx2.plain_length_boundaries
[[maybe_unused]] static const registrar test_serializer_avx2_plain_length_boundaries{
    "serializer.avx2.plain_length_boundaries", [] {
      constexpr std::size_t lengths[] = {
          0,     1,     2,     3,     4,     5,     7,     8,
          9,     15,    16,    17,    23,    31,    32,    33,
          47,    63,    64,    65,    95,    96,    127,   128,
          129,   255,   256,   257,   1023,  1024,  4095,  4096,
          16381, 16382, 16383, 16384, 16385, 20000};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      for (const std::size_t length : lengths) {
        const std::string text(length, 'a');
        const document doc = make_string_document(text);
        const std::string expected = reference_escape(text, false);
        check_eq(reflect::json::stringify(doc), expected);
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc);
        check_eq(reused, expected);
        check_eq(reflect::json::stringify(text), expected);
        check_eq(reflect::json::stringify(text, ascii), expected);
        reused = "stale output";
        reflect::json::stringify_to(reused, text, ascii);
        check_eq(reused, expected);
      }
    }};

// @test serializer.avx2.escaped_length_boundaries
[[maybe_unused]] static const registrar test_serializer_avx2_escaped_length_boundaries{
    "serializer.avx2.escaped_length_boundaries", [] {
      constexpr std::size_t lengths[] = {
          0,     1,     2,     7,     8,     9,     15,    16,
          17,    31,    32,    33,    47,    63,    64,    65,
          95,    96,    127,   128,   129,   255,   256,   257,
          1023,  1024,  4095,  4096,  16381, 16382, 16383, 16384,
          16385, 20000};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      for (const std::size_t length : lengths) {
        const std::string text = escaped_boundary_text(length);
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc, ascii);
        check_eq(reused, expected_ascii);

        const auto parsed_plain = reflect::json::parse(expected_plain);
        check(parsed_plain.has_value(), "escaped output parses");
        if (parsed_plain) {
          check(parsed_plain->root().as_string() == std::string_view{text},
                "escaped output roundtrips");
        }
        const auto parsed_ascii = reflect::json::parse(expected_ascii);
        check(parsed_ascii.has_value(), "ascii escaped output parses");
        if (parsed_ascii) {
          check(parsed_ascii->root().as_string() == std::string_view{text},
                "ascii escaped output roundtrips");
        }
      }
    }};

// @test serializer.string.medium_plain_boundaries
[[maybe_unused]] static const registrar test_serializer_string_medium_plain_boundaries{
    "serializer.string.medium_plain_boundaries", [] {
      constexpr unsigned char specials[] = {0x22U, 0x5CU, 0x0AU, 0x01U};
      for (std::size_t length = 9U; length <= 40U; ++length) {
        const std::string plain(length, 'm');
        const std::string plain_expected = reference_escape(plain, false);
        const document plain_doc = make_string_document(plain);
        check_eq(reflect::json::stringify(plain_doc), plain_expected);
        check_eq(reflect::json::stringify(plain), plain_expected);
        if (length <= 34U) {
          for (std::size_t position = 0; position < length; ++position) {
            std::string escaped(length, 'm');
            escaped[position] = static_cast<char>(
                specials[(position + length) % (sizeof(specials) /
                                                sizeof(specials[0]))]);
            const std::string expected = reference_escape(escaped, false);
            const document escaped_doc = make_string_document(escaped);
            check_eq(reflect::json::stringify(escaped_doc), expected);
            check_eq(reflect::json::stringify(escaped), expected);
            std::string reused = "stale output";
            reflect::json::stringify_to(reused, escaped_doc);
            check_eq(reused, expected);
          }
        }
      }
    }};

// @test serializer.string.escape_scan_boundaries
[[maybe_unused]] static const registrar test_serializer_escape_scan_boundaries{
    "serializer.string.escape_scan_boundaries", [] {
      const std::string golden{"\x1f\x20\x22\x5c\x7f\xc5\xbc"};
      check_eq(reflect::json::stringify(golden),
               std::string{"\"\\u001f \\\"\\\\\x7f\xc5\xbc\""});
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      check_eq(reflect::json::stringify(golden, ascii),
               std::string{"\"\\u001f \\\"\\\\\x7f\\u017c\""});

      const std::string pattern =
          "ab\x1f \x22\x5c\x7f\xc5\xbc\xe2\x82\xac\xf0\x9f\x98\x80"
          "\xff";
      const std::string valid_utf8 =
          "ab\x1f \x22\x5c\x7f\xc5\xbc\xe2\x82\xac\xf0\x9f\x98\x80";
      constexpr std::size_t lengths[] = {
          0,     1,     7,     8,     9,     31,    32,    33,    62,    63,
          64,    65,    66,    126,   127,   128,   129,   130,   255,   256,
          257,   511,   512,   513,   4095,  4096,  4097,  16383, 16384, 16385,
          20000};
      for (const std::size_t length : lengths) {
        const auto repeat_to = [length](std::string_view unit) {
          std::string text;
          text.reserve(length);
          while (text.size() < length) {
            const std::size_t remaining = length - text.size();
            text.append(unit.substr(0, remaining));
          }
          return text;
        };
        const auto repeat_utf8_to = [length](std::string_view unit) {
          std::string text;
          text.reserve(length);
          std::size_t index = 0;
          while (text.size() < length) {
            const unsigned char lead =
                static_cast<unsigned char>(unit[index]);
            const std::size_t width =
                lead < 0x80U ? 1U
                : (lead & 0xE0U) == 0xC0U ? 2U
                : (lead & 0xF0U) == 0xE0U ? 3U : 4U;
            if (width > length - text.size()) {
              text.append(length - text.size(), 'a');
              break;
            }
            text.append(unit.substr(index, width));
            index = (index + width) % unit.size();
          }
          return text;
        };
        const std::string mixed = repeat_to(pattern);
        const std::string valid = repeat_utf8_to(valid_utf8);
        const std::string high = repeat_to(std::string_view{"\x80\xff"});
        for (const std::string* text : {&mixed, &valid, &high}) {
          const document doc = make_string_document(*text);
          const std::string plain_expected = reference_escape(*text, false);
          const std::string ascii_expected = reference_escape(*text, true);
          check_eq(reflect::json::stringify(doc), plain_expected);
          check_eq(reflect::json::stringify(*text), plain_expected);
          check_eq(reflect::json::stringify(doc, ascii), ascii_expected);
          check_eq(reflect::json::stringify(*text, ascii), ascii_expected);
          std::string reused = "stale output";
          reflect::json::stringify_to(reused, doc, ascii);
          check_eq(reused, ascii_expected);
        }
        const auto parse_plain =
            reflect::json::parse(reference_escape(valid, false));
        check(parse_plain.has_value(), "plain utf8 output parses");
        if (parse_plain) {
          check(parse_plain->root().as_string() == std::string_view{valid},
                "plain utf8 output roundtrips");
        }
        const auto parse_ascii =
            reflect::json::parse(reference_escape(valid, true));
        check(parse_ascii.has_value(), "ascii escaped output parses");
        if (parse_ascii) {
          check(parse_ascii->root().as_string() == std::string_view{valid},
                "ascii escaped output roundtrips");
        }
        const auto parse_mixed_ascii =
            reflect::json::parse(reference_escape(mixed, true));
        check(parse_mixed_ascii.has_value(),
              "invalid bytes escaped output parses");
      }

      static constexpr char specials[] = {'\x1f', '\x20', '"', '\\', '\n',
                                          '\t',    '\x7f', static_cast<char>(0x80),
                                          static_cast<char>(0xff)};
      for (const std::size_t cut : {std::size_t{0}, std::size_t{1},
                                    std::size_t{31}, std::size_t{32},
                                    std::size_t{63}, std::size_t{64},
                                    std::size_t{127}, std::size_t{128},
                                    std::size_t{255}, std::size_t{256},
                                    std::size_t{511}, std::size_t{512},
                                    std::size_t{16383}, std::size_t{16384}}) {
        std::string text(16400, 'x');
        for (std::size_t offset = 0; offset < sizeof(specials); ++offset) {
          const std::size_t position = cut + offset;
          if (position < text.size()) {
            text[position] = specials[offset];
          }
        }
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text, ascii), expected_ascii);
      }
    }};

// @test serializer.avx2.utf8_escape_non_ascii_modes
[[maybe_unused]] static const registrar test_serializer_avx2_utf8_escape_non_ascii_modes{
    "serializer.avx2.utf8_escape_non_ascii_modes", [] {
      const std::string valid =
          "\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87-\xE2\x82\xAC-\xE4\xB8\xAD-"
          "\xF0\x9F\x98\x80";
      constexpr std::size_t prefixes[] = {0,  1,  15, 31, 32, 33, 63,
                                          64, 65, 95, 96, 127, 128};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      for (const std::size_t prefix : prefixes) {
        std::string text(prefix, 'x');
        text += valid;
        text.append(17U, 'y');
        text += valid;
        text += "\"\\\n";
        text += valid;
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check(expected_ascii.find("\\u017c") != std::string::npos,
              "reference emits unicode escapes");
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc, ascii);
        check_eq(reused, expected_ascii);

        const auto parsed_plain = reflect::json::parse(expected_plain);
        check(parsed_plain.has_value(), "utf8 output parses");
        if (parsed_plain) {
          check(parsed_plain->root().as_string() == std::string_view{text},
                "utf8 output roundtrips");
        }
        const auto parsed_ascii = reflect::json::parse(expected_ascii);
        check(parsed_ascii.has_value(), "utf8 ascii escaped output parses");
        if (parsed_ascii) {
          check(parsed_ascii->root().as_string() == std::string_view{text},
                "utf8 ascii escaped output roundtrips");
        }
      }
    }};

// @test serializer.avx2.malformed_utf8_escape_non_ascii
[[maybe_unused]] static const registrar test_serializer_avx2_malformed_utf8_escape_non_ascii{
    "serializer.avx2.malformed_utf8_escape_non_ascii", [] {
      const std::string malformed =
          "\xC3\x28\xE0\x80\x80\xED\xA0\x80\xF0\x80\x80\x80\xF4\x90\x80\x80"
          "\xFF\xC2";
      constexpr std::size_t prefixes[] = {0,  1,  30, 31, 32,
                                          33, 63, 64, 95, 96};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      for (const std::size_t prefix : prefixes) {
        std::string text(prefix, 'q');
        text += malformed;
        text += "\"\\\x01";
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc, ascii);
        check_eq(reused, expected_ascii);
      }
    }};

// @test serializer.avx2.keys_options_and_typed_map
[[maybe_unused]] static const registrar test_serializer_avx2_keys_options_and_typed_map{
    "serializer.avx2.keys_options_and_typed_map", [] {
      std::string key_a = "a-";
      key_a.append(40U, 'k');
      key_a += "\"\\";
      std::string key_b = "b-";
      key_b.append(36U, 'm');
      key_b += "\xC5\xBC\xE2\x82\xAC";
      std::string key_c = "c-";
      key_c.append(64U, 'n');
      key_c += "\x01\n";
      std::string value_a = "value-";
      value_a.append(80U, 'v');
      value_a += "\xF0\x9F\x98\x80";
      std::string value_b = "value-";
      value_b.append(37U, 'w');
      value_b += "\xC3\xA9-\xE4\xB8\xAD";
      std::string value_c = "value-";
      value_c.append(70U, 'x');
      value_c += "\"\\\t\x1f";

      const document doc = make_object_document(
          {{key_b, value_b}, {key_a, value_a}, {key_c, value_c}});
      const std::string expected_plain = reference_object(
          {{key_b, value_b}, {key_a, value_a}, {key_c, value_c}}, false);
      const std::string expected_ascii = reference_object(
          {{key_b, value_b}, {key_a, value_a}, {key_c, value_c}}, true);
      check_eq(reflect::json::stringify(doc), expected_plain);
      std::string reused = "stale output";
      reflect::json::stringify_to(reused, doc);
      check_eq(reused, expected_plain);

      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
      reused = "stale output";
      reflect::json::stringify_to(reused, doc, ascii);
      check_eq(reused, expected_ascii);

      reflect::json::write_options pretty;
      pretty.pretty = true;
      pretty.indent = 4;
      pretty.sort_keys = true;
      pretty.trailing_newline = true;
      const std::string expected_pretty =
          "{\n    " + reference_escape(key_a, false) + ": " +
          reference_escape(value_a, false) + ",\n    " +
          reference_escape(key_b, false) + ": " +
          reference_escape(value_b, false) + ",\n    " +
          reference_escape(key_c, false) + ": " +
          reference_escape(value_c, false) + "\n}\n";
      check_eq(reflect::json::stringify(doc, pretty), expected_pretty);

      std::map<std::string, std::string> typed_map;
      typed_map.emplace(key_c, value_c);
      typed_map.emplace(key_a, value_a);
      typed_map.emplace(key_b, value_b);
      const auto expected_map = [&typed_map](bool escape_non_ascii) {
        std::string out;
        out.push_back('{');
        bool first = true;
        for (const auto& [key, value] : typed_map) {
          if (!first) {
            out.push_back(',');
          }
          first = false;
          out += reference_escape(key, escape_non_ascii);
          out.push_back(':');
          out += reference_escape(value, escape_non_ascii);
        }
        out.push_back('}');
        return out;
      };
      const std::string map_plain = expected_map(false);
      const std::string map_ascii = expected_map(true);
      check_eq(reflect::json::stringify(typed_map), map_plain);
      reused = "stale output";
      reflect::json::stringify_to(reused, typed_map);
      check_eq(reused, map_plain);
      check_eq(reflect::json::stringify(typed_map, ascii), map_ascii);
      reused = "stale output";
      reflect::json::stringify_to(reused, typed_map, ascii);
      check_eq(reused, map_ascii);
    }};

// @test serializer.string.word_lane_order_escaping
[[maybe_unused]] static const registrar test_serializer_string_word_lane_order{
    "serializer.string.word_lane_order_escaping", [] {
      constexpr char specials[] = {'"', '\\', '\n', '\t', '\x01', '\x1f'};
      isa_override_scope scope;
      auto check_text = [](const std::string& text) {
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        reflect::json::write_options ascii;
        ascii.escape_non_ascii = true;
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        check_eq(reflect::json::stringify(text, ascii), expected_ascii);
      };
      const auto select_isa = [](reflect::simd::isa candidate) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          return false;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set lane-order ISA override");
        return true;
      };
      for (const std::size_t length :
           {std::size_t{8}, std::size_t{16}, std::size_t{40}}) {
        for (std::size_t position = 0; position < length; ++position) {
          for (const char special : specials) {
            std::string text(length, 'a');
            text[position] = special;
            check_text(text);
          }
        }
        for (std::size_t lane = 0; lane < 8; ++lane) {
          std::string text(length, 'a');
          text[lane] = '"';
          text[lane + 8 < length ? lane + 8 : length - 1] = '\\';
          check_text(text);
        }
      }
      constexpr std::size_t long_lengths[] = {72, 80, 129};
      const auto check_long_tail = [&]() {
        for (const std::size_t length : long_lengths) {
          check_text(std::string(length, 'a'));
          for (std::size_t lane = 0; lane < 8; ++lane) {
            for (const char special : specials) {
              std::string text(length, 'a');
              text[length - 8 + lane] = special;
              check_text(text);
            }
            std::string pair(length, 'a');
            pair[64 + lane] = '"';
            pair[64 + ((lane + 3) % 8)] = '\\';
            check_text(pair);
          }
          for (const char special : specials) {
            std::string text(length, 'a');
            text[0] = special;
            text[64] = special;
            check_text(text);
          }
        }
      };
      if (select_isa(reflect::simd::isa::avx2)) {
        check_long_tail();
        for (std::size_t lane = 0; lane < 8; ++lane) {
          for (const char special : specials) {
            std::string text(72, 'a');
            text[64 + lane] = special;
            const document doc = make_string_document(text);
            const std::string expected = reference_escape(text, false);
            check_eq(reflect::json::stringify(doc), expected);
            reflect::json::write_options ascii;
            ascii.escape_non_ascii = true;
            check_eq(reflect::json::stringify(doc, ascii),
                     reference_escape(text, true));
          }
        }
      }
      if (select_isa(reflect::simd::isa::swar)) {
        check_long_tail();
      }
      if (select_isa(reflect::simd::isa::sse2)) {
        check_long_tail();
      }
      reflect::simd::clear_isa_override();
    }};

// @test serializer.avx2.dispatch_parity
[[maybe_unused]] static const registrar test_serializer_avx2_dispatch_parity{
    "serializer.avx2.dispatch_parity", [] {
      isa_override_scope scope;
      std::string key_a = "alpha-";
      key_a.append(48U, 'a');
      key_a += "\"\\";
      std::string key_b = "beta-";
      key_b.append(35U, 'b');
      key_b += "\xC3\xA9\xF0\x9F\x98\x80";
      std::string value_a = "value-";
      value_a.append(70U, 'v');
      value_a += "\n\t\x01";
      std::string value_b = "value-";
      value_b.append(45U, 'w');
      value_b += "\xE2\x82\xAC";
      const document doc =
          make_object_document({{key_b, value_b}, {key_a, value_a}});
      std::string long_text(20000U, 'l');
      long_text[31] = '\n';
      long_text[32] = '"';
      long_text[10000] = '\\';
      long_text += "\xC5\xBC-\xF0\x9F\x98\x80";
      std::map<std::string, std::string> typed_map;
      typed_map.emplace(key_b, value_b);
      typed_map.emplace(key_a, value_a);
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      reflect::json::write_options pretty;
      pretty.pretty = true;
      pretty.sort_keys = true;
      pretty.indent = 2;
      pretty.escape_non_ascii = true;
      pretty.trailing_newline = true;
      const auto collect = [&]() {
        std::vector<std::string> outputs;
        outputs.push_back(reflect::json::stringify(doc));
        outputs.push_back(reflect::json::stringify(doc, ascii));
        outputs.push_back(reflect::json::stringify(doc, pretty));
        outputs.push_back(reflect::json::stringify(long_text));
        outputs.push_back(reflect::json::stringify(typed_map));
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc, ascii);
        outputs.push_back(reused);
        reused = "stale output";
        reflect::json::stringify_to(reused, long_text);
        outputs.push_back(reused);
        return outputs;
      };
      const std::vector<std::string> baseline_outputs = collect();
      const reflect::simd::isa candidates[] = {
          reflect::simd::isa::swar,   reflect::simd::isa::sse2,
          reflect::simd::isa::sse42,  reflect::simd::isa::avx2,
          reflect::simd::isa::avx512, reflect::simd::isa::neon};
      for (const reflect::simd::isa candidate : candidates) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported ISA override");
        const std::vector<std::string> outputs = collect();
        const std::string message =
            std::string("serializer output differs under ") +
            std::string(reflect::simd::isa_name(candidate));
        check(outputs == baseline_outputs, message);
        reflect::simd::clear_isa_override();
      }
    }};

// @test serializer.simd.escaped_mixed_blocks
[[maybe_unused]] static const registrar test_serializer_simd_escaped_mixed_blocks{
    "serializer.simd.escaped_mixed_blocks", [] {
      isa_override_scope scope;
      constexpr std::size_t lengths[] = {
          63U,   64U,   65U,   95U,   96U,   127U,  128U,  129U,
          255U,  256U,  257U,  4095U, 4096U, 4097U, 16384U, 16385U};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      const auto make_mixed = [](std::size_t length, int mode) {
        std::string text(length, 'a');
        const auto put = [&text](std::size_t index, std::string_view bytes) {
          if (index + bytes.size() <= text.size()) {
            for (std::size_t offset = 0; offset < bytes.size(); ++offset) {
              text[index + offset] = bytes[offset];
            }
          }
        };
        if (length == 0U) {
          return text;
        }
        if (mode == 0) {
          put(0U, "\"\\\x01\n");
          put(length - 1U, "\x1f");
        } else if (mode == 1) {
          put(length / 2U, std::string_view{"\\\"\x00\t", 4U});
          put(31U, "\n");
          if (length >= 69U) {
            put(62U, "\xE2\x82\xAC\xF0\x9F\x98\x80");
          }
          put(length - 2U, "\"\\");
        } else {
          put(0U, "plain-utf8-\xC3\xA9-");
          put(63U, "\"\\");
          put(64U, "\x01");
          put(127U, "\xF0\x9F\x98\x80");
          put(128U, "\\");
          put(length - 3U, "\x0a\x09");
        }
        return text;
      };
      std::vector<std::string> texts;
      texts.reserve(std::size(lengths) * 3U);
      for (const std::size_t length : lengths) {
        for (int mode = 0; mode < 3; ++mode) {
          texts.push_back(make_mixed(length, mode));
        }
      }
      for (const std::string& text : texts) {
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        check_eq(reflect::json::stringify(text, ascii), expected_ascii);
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, doc, ascii);
        check_eq(reused, expected_ascii);
        reused = "stale output";
        reflect::json::stringify_to(reused, text);
        check_eq(reused, expected_plain);
      }
      const auto collect = [&texts, &ascii]() {
        std::vector<std::string> outputs;
        outputs.reserve(texts.size() * 2U);
        for (const std::string& text : texts) {
          outputs.push_back(reflect::json::stringify(text));
          outputs.push_back(reflect::json::stringify(text, ascii));
        }
        return outputs;
      };
      const std::vector<std::string> baseline_outputs = collect();
      const reflect::simd::isa candidates[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      for (const reflect::simd::isa candidate : candidates) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported ISA override");
        const std::vector<std::string> outputs = collect();
        check(outputs == baseline_outputs,
              std::string("mixed escaping differs under ") +
                  std::string(reflect::simd::isa_name(candidate)));
      }
    }};

// @test serializer.simd.escaped_keys_and_options
[[maybe_unused]] static const registrar test_serializer_simd_escaped_keys_and_options{
    "serializer.simd.escaped_keys_and_options", [] {
      isa_override_scope scope;
      std::string key8 = "12345678";
      std::string key9 = "123456789";
      std::string key31(31U, 'k');
      key31[0] = '"';
      key31[30] = '\\';
      std::string key64(64U, 'm');
      key64[0] = '"';
      key64[31] = '\\';
      key64[62] = '\n';
      key64[63] = '\x01';
      std::string key65(65U, 'n');
      key65[63] = '"';
      key65[64] = '\\';
      std::string key129(129U, 'p');
      key129[63] = '"';
      key129[64] = '\\';
      key129.replace(120U, 4U, "\xF0\x9F\x98\x80");
      key129[128] = '\x1f';
      std::string key4097(4097U, 'q');
      key4097[0] = '\x01';
      key4097[2048] = '\\';
      key4097.replace(4090U, 3U, "\xE2\x82\xAC");
      key4097[4096] = '"';
      std::string value_mixed(200U, 'v');
      value_mixed[0] = '"';
      value_mixed[31] = '\\';
      value_mixed[63] = '\n';
      value_mixed[64] = '\x00';
      value_mixed.replace(124U, 3U, "\xE2\x82\xAC");
      value_mixed[199] = '\x1f';
      const std::vector<std::pair<std::string, std::string>> members = {
          {"short", "value"},
          {key8, "eight"},
          {key9, "nine"},
          {key31, "tail"},
          {key64, "\x0a" + value_mixed},
          {key65, "sixty-five"},
          {key129, value_mixed},
          {key4097, "long-key"},
      };
      builder b;
      std::vector<builder::object_entry> entries;
      entries.reserve(members.size());
      for (const auto& [key, value] : members) {
        entries.push_back(builder::object_entry{key, b.make_string(value)});
      }
      const document doc = b.finish(b.make_object(std::move(entries)));
      const auto ordered = [&members](bool sorted) {
        std::vector<std::pair<std::string, std::string>> result = members;
        if (sorted) {
          std::stable_sort(result.begin(), result.end(),
                           [](const auto& left, const auto& right) {
                             return left.first < right.first;
                           });
        }
        return result;
      };
      const auto expected_compact = [&ordered](bool escape_ascii,
                                               bool sorted) {
        const auto list = ordered(sorted);
        std::string out = "{";
        bool first = true;
        for (const auto& [key, value] : list) {
          if (!first) {
            out.push_back(',');
          }
          first = false;
          out += reference_escape(key, escape_ascii);
          out.push_back(':');
          out += reference_escape(value, escape_ascii);
        }
        out.push_back('}');
        return out;
      };
      const auto expected_pretty = [&ordered](bool escape_ascii, bool sorted,
                                              std::size_t indent) {
        const auto list = ordered(sorted);
        const std::string pad(indent, ' ');
        std::string out = "{\n";
        bool first = true;
        for (const auto& [key, value] : list) {
          if (!first) {
            out += ",\n";
          }
          first = false;
          out += pad;
          out += reference_escape(key, escape_ascii);
          out += ": ";
          out += reference_escape(value, escape_ascii);
        }
        out += "\n}\n";
        return out;
      };
      const auto verify_options = [&doc, &expected_compact, &expected_pretty]() {
        std::vector<std::string> outputs;
        outputs.reserve(8U);
        for (int index = 0; index < 8; ++index) {
          const bool escape_ascii = (index & 1) != 0;
          const bool sorted = (index & 2) != 0;
          const bool pretty = (index & 4) != 0;
          reflect::json::write_options options;
          options.sort_keys = sorted;
          options.escape_non_ascii = escape_ascii;
          options.pretty = pretty;
          options.indent = 2U;
          options.trailing_newline = pretty;
          const std::string expected =
              pretty ? expected_pretty(escape_ascii, sorted, 2U)
                     : expected_compact(escape_ascii, sorted);
          check_eq(reflect::json::stringify(doc, options), expected);
          outputs.push_back(reflect::json::stringify(doc, options));
          std::string reused = "stale output";
          reflect::json::stringify_to(reused, doc, options);
          check_eq(reused, expected);
        }
        return outputs;
      };
      const std::vector<std::string> baseline_outputs = verify_options();
      const reflect::simd::isa candidates[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      for (const reflect::simd::isa candidate : candidates) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported ISA override");
        const std::vector<std::string> outputs = verify_options();
        check(outputs == baseline_outputs,
              std::string("key escaping differs under ") +
                  std::string(reflect::simd::isa_name(candidate)));
      }
      std::map<std::string, std::string> typed_map;
      for (const auto& [key, value] : members) {
        typed_map.emplace(key, value);
      }
      std::string expected_map = "{";
      bool map_first = true;
      for (const auto& [key, value] : typed_map) {
        if (!map_first) {
          expected_map.push_back(',');
        }
        map_first = false;
        expected_map += reference_escape(key, false);
        expected_map.push_back(':');
        expected_map += reference_escape(value, false);
      }
      expected_map.push_back('}');
      check_eq(reflect::json::stringify(typed_map), expected_map);
      std::string reused = "stale output";
      reflect::json::stringify_to(reused, typed_map);
      check_eq(reused, expected_map);
    }};

// @test serializer.simd.utf8_block_boundaries
[[maybe_unused]] static const registrar test_serializer_simd_utf8_block_boundaries{
    "serializer.simd.utf8_block_boundaries", [] {
      isa_override_scope scope;
      constexpr std::string_view valid_sequences[] = {
          "\xC3\xA9", "\xE2\x82\xAC", "\xE4\xB8\xAD",
          "\xF0\x9F\x98\x80", "\xC5\xBC"};
      constexpr std::size_t offsets[] = {59U,  60U,  61U,  62U,  63U,
                                         64U,  65U,  124U, 125U, 126U,
                                         127U, 128U, 129U};
      reflect::json::write_options ascii;
      ascii.escape_non_ascii = true;
      std::vector<std::string> texts;
      for (const std::size_t offset : offsets) {
        for (const std::string_view sequence : valid_sequences) {
          for (const std::size_t tail : {std::size_t{0}, std::size_t{17}}) {
            std::string text(offset, 'q');
            text += sequence;
            text.append(tail, 'r');
            texts.push_back(text);
          }
          std::string with_escape(offset, 's');
          with_escape += "\\\"";
          with_escape += sequence;
          with_escape += "\x01";
          texts.push_back(with_escape);
        }
      }
      constexpr std::string_view malformed_sequences[] = {
          "\xC3" "a",         "\xE2\x82" "a",    "\xF0\x9F\x98" "a",
          "\xFF",             "\xC0\xAF",         "\xED\xA0\x80",
          "\xF4\x90\x80\x80", "\xC2"};
      for (const std::size_t offset :
           {std::size_t{60}, std::size_t{61}, std::size_t{62},
            std::size_t{63}, std::size_t{64}, std::size_t{126},
            std::size_t{127}, std::size_t{128}}) {
        for (const std::string_view sequence : malformed_sequences) {
          std::string text(offset, 'u');
          text += sequence;
          text += "\"\\\n";
          texts.push_back(text);
        }
      }
      for (const std::string& text : texts) {
        const document doc = make_string_document(text);
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        check_eq(reflect::json::stringify(text, ascii), expected_ascii);
        const auto parsed = reflect::json::parse(expected_ascii);
        check(parsed.has_value(), "utf8 boundary output parses");
      }
      const auto collect = [&texts, &ascii]() {
        std::vector<std::string> outputs;
        for (std::size_t index = 0; index < texts.size(); index += 7U) {
          outputs.push_back(reflect::json::stringify(texts[index]));
          outputs.push_back(reflect::json::stringify(texts[index], ascii));
        }
        return outputs;
      };
      const std::vector<std::string> baseline_outputs = collect();
      const reflect::simd::isa candidates[] = {
          reflect::simd::isa::swar, reflect::simd::isa::sse2,
          reflect::simd::isa::sse42, reflect::simd::isa::avx2,
          reflect::simd::isa::avx512};
      for (const reflect::simd::isa candidate : candidates) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "set supported ISA override");
        const std::vector<std::string> outputs = collect();
        check(outputs == baseline_outputs,
              std::string("utf8 boundary escaping differs under ") +
                  std::string(reflect::simd::isa_name(candidate)));
      }
    }};

// @test serializer.double.exact_integer_general_format
[[maybe_unused]] static const registrar test_serializer_double_exact_integer_general_format{
    "serializer.double.exact_integer_general_format", [] {
      const auto reference = [](double value) {
        char buffer[64];
        const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer),
                                             value);
        check(ec == std::errc{}, "reference to_chars succeeds");
        return std::string(buffer, ptr);
      };
      const double values[] = {
          99999.0,         100000.0,            999999.0,
          1000000.0,       1234567.0,           12500000000.0,
          -12500000000.0,  1000000000000000.0,  1234500000.0,
          123456789012345.0, 9007199254740991.0, 9007199254740992.0,
          -0.0,            1234500.0,           12000000000.0};
      for (const double value : values) {
        const std::string expected = reference(value);
        check_eq(reflect::json::stringify(value), expected);
        builder b;
        const document doc = b.finish(b.make_double(value));
        check_eq(reflect::json::stringify(doc), expected);
      }
      std::uint64_t state = 0x9e3779b97f4a7c15ULL;
      for (int index = 0; index < 300; ++index) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const std::uint64_t bits = (state >> 11U) & ((1ULL << 53U) - 1U);
        const double value = static_cast<double>(bits);
        check_eq(reflect::json::stringify(value), reference(value));
      }
    }};

// @test serializer.format.pretty_sorted_objects
[[maybe_unused]] static const registrar test_serializer_format_pretty_sorted_objects{
    "serializer.format.pretty_sorted_objects", [] {
      std::vector<std::pair<std::string, std::string>> members;
      for (int index = 19; index >= 0; --index) {
        const int number = index;
        const std::string suffix = number < 10 ? "0" + std::to_string(number)
                                               : std::to_string(number);
        members.emplace_back("key" + suffix, "v\"\\\n" + suffix);
      }
      members.emplace_back("esc\"\\key", "caf\xC3\xA9");
      members.emplace_back("long-key-with-many-bytes", "tail");
      builder b;
      std::vector<builder::object_entry> entries;
      entries.reserve(members.size());
      for (const auto& [key, value] : members) {
        entries.push_back(builder::object_entry{key, b.make_string(value)});
      }
      const document doc = b.finish(b.make_object(std::move(entries)));
      auto sorted = members;
      std::stable_sort(sorted.begin(), sorted.end(),
                       [](const auto& left, const auto& right) {
                         return left.first < right.first;
                       });
      const auto expected_compact = [&sorted](bool escape_ascii) {
        std::string out = "{";
        bool first = true;
        for (const auto& [key, value] : sorted) {
          if (!first) {
            out.push_back(',');
          }
          first = false;
          out += reference_escape(key, escape_ascii);
          out.push_back(':');
          out += reference_escape(value, escape_ascii);
        }
        out.push_back('}');
        return out;
      };
      const auto expected_pretty = [&sorted](bool escape_ascii,
                                             std::size_t indent) {
        const std::string pad(indent, ' ');
        std::string out = "{\n";
        bool first = true;
        for (const auto& [key, value] : sorted) {
          if (!first) {
            out += ",\n";
          }
          first = false;
          out += pad;
          out += reference_escape(key, escape_ascii);
          out += ": ";
          out += reference_escape(value, escape_ascii);
        }
        out += "\n}";
        return out;
      };
      for (const bool escape_ascii : {false, true}) {
        reflect::json::write_options options;
        options.sort_keys = true;
        options.escape_non_ascii = escape_ascii;
        check_eq(reflect::json::stringify(doc, options),
                 expected_compact(escape_ascii));
        options.pretty = true;
        options.indent = 2U;
        check_eq(reflect::json::stringify(doc, options),
                 expected_pretty(escape_ascii, 2U));
        options.indent = 4U;
        check_eq(reflect::json::stringify(doc, options),
                 expected_pretty(escape_ascii, 4U));
      }
      builder large_indent;
      const document large_doc = large_indent.finish(large_indent.make_object(
          {builder::object_entry{"a", large_indent.make_string("b")}}));
      reflect::json::write_options wide;
      wide.pretty = true;
      wide.indent = 20000U;
      std::string expected = "{\n";
      expected.append(20000U, ' ');
      expected += "\"a\": \"b\"\n}";
      check_eq(reflect::json::stringify(large_doc, wide), expected);
    }};

template <class T>
std::string reference_shortest_number(T value) {
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (result.ec != std::errc{}) {
    fail("std::to_chars failed while producing a reference number");
  }
  return std::string(buffer, result.ptr);
}

template <class T>
void check_shortest_number(T value) {
  const std::string text = reflect::json::stringify(value);
  check_eq(text, reference_shortest_number(value));
  T parsed{};
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), parsed);
  check(result.ec == std::errc{}, "formatted number parses back");
  check(result.ptr == text.data() + text.size(),
        "formatted number consumes the full input");
  check(std::memcmp(&value, &parsed, sizeof(T)) == 0,
        "formatted number round-trips bitwise");
}

std::uint64_t next_splitmix64(std::uint64_t& state) {
  state += 0x9E3779B97F4A7C15ULL;
  std::uint64_t value = state;
  value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31U);
}

// @test serializer.number.shortest_golden_bytes
[[maybe_unused]] static const registrar test_serializer_number_shortest_golden{
    "serializer.number.shortest_golden_bytes", [] {
      const auto expect_double = [](double value, std::string_view expected) {
        check_eq(reflect::json::stringify(value), std::string{expected});
        check_eq(reference_shortest_number(value), std::string{expected});
      };
      const auto expect_float = [](float value, std::string_view expected) {
        check_eq(reflect::json::stringify(value), std::string{expected});
        check_eq(reference_shortest_number(value), std::string{expected});
      };

      expect_double(0.0, "0");
      expect_double(-0.0, "-0");
      expect_double(1.0, "1");
      expect_double(-2.0, "-2");
      expect_double(0.1, "0.1");
      expect_double(1.5, "1.5");
      expect_double(0.0001, "1e-04");
      expect_double(0.00012, "0.00012");
      expect_double(0.00001, "1e-05");
      expect_double(10000.0, "10000");
      expect_double(100000.0, "1e+05");
      expect_double(120000.0, "120000");
      expect_double(1200000.0, "1200000");
      expect_double(12000000.0, "1.2e+07");
      expect_double(1e15, "1e+15");
      expect_double(1e16, "1e+16");
      expect_double(1e20, "1e+20");
      expect_double(1.234567890123456e-100, "1.234567890123456e-100");
      expect_double(-9.87654321e50, "-9.87654321e+50");
      expect_double(5e-324, "5e-324");
      expect_double(2.2250738585072014e-308, "2.2250738585072014e-308");
      expect_double(1.7976931348623157e308, "1.7976931348623157e+308");
      expect_double(1.0000000000000001e18, "1000000000000000128");
      expect_double(1.2345678901234567e19, "12345678901234567168");
      expect_double(1234567890123456.0, "1234567890123456");

      expect_float(0.0F, "0");
      expect_float(-0.0F, "-0");
      expect_float(1.5F, "1.5");
      expect_float(0.1F, "0.1");
      expect_float(0.0001F, "1e-04");
      expect_float(0.00012F, "0.00012");
      expect_float(100000.0F, "1e+05");
      expect_float(120000.0F, "120000");
      expect_float(1200000.0F, "1200000");
      expect_float(12000000.0F, "1.2e+07");
      expect_float(16777216.0F, "16777216");
      expect_float(3.40282347e38F, "3.4028235e+38");
      expect_float(1.17549435e-38F, "1.1754944e-38");
      expect_float(1.40129846e-45F, "1e-45");
    }};

// @test serializer.number.boundary_roundtrips
[[maybe_unused]] static const registrar test_serializer_number_boundary_roundtrips{
    "serializer.number.boundary_roundtrips", [] {
      const double doubles[] = {
          0.0,
          -0.0,
          1.0,
          -1.0,
          std::numeric_limits<double>::denorm_min(),
          -std::numeric_limits<double>::denorm_min(),
          std::numeric_limits<double>::min(),
          -std::numeric_limits<double>::min(),
          std::numeric_limits<double>::max(),
          -std::numeric_limits<double>::max(),
          1e-4,
          1.2e-4,
          1e4,
          1e5,
          1.2e5,
          1.2e6,
          1.2e7,
          std::nextafter(1.0, 0.0),
          std::nextafter(1.0, 2.0),
          std::nextafter(10.0, 0.0),
          std::nextafter(10.0, 11.0),
          std::nextafter(1e16, 0.0),
          std::nextafter(1e16, 2e16),
          9007199254740992.0,
          9007199254740994.0,
          1.0000000000000001e18,
          1.2345678901234567e19,
          999999999999999.9,
      };
      for (const double value : doubles) {
        check_shortest_number(value);
      }
      const float floats[] = {
          0.0F,
          -0.0F,
          1.0F,
          -1.0F,
          std::numeric_limits<float>::denorm_min(),
          -std::numeric_limits<float>::denorm_min(),
          std::numeric_limits<float>::min(),
          -std::numeric_limits<float>::min(),
          std::numeric_limits<float>::max(),
          -std::numeric_limits<float>::max(),
          1e-4F,
          1.2e-4F,
          1e4F,
          1e5F,
          1.2e5F,
          1.2e6F,
          1.2e7F,
          std::nextafter(1.0F, 0.0F),
          std::nextafter(1.0F, 2.0F),
          std::nextafter(1e5F, 0.0F),
          std::nextafter(1e5F, 2e5F),
          16777215.0F,
          16777216.0F,
          33554432.0F,
      };
      for (const float value : floats) {
        check_shortest_number(value);
      }
    }};

// @test serializer.number.differential_corpus
[[maybe_unused]] static const registrar test_serializer_number_differential_corpus{
    "serializer.number.differential_corpus", [] {
      std::uint64_t state = 0x123456789ABCDEF0ULL;
      std::size_t checked = 0;
      for (std::size_t index = 0; index < 250000U; ++index) {
        const std::uint64_t bits = next_splitmix64(state);
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        if (std::isfinite(value)) {
          check_shortest_number(value);
          ++checked;
        }
      }
      for (std::size_t index = 0; index < 250000U; ++index) {
        const std::uint32_t bits =
            static_cast<std::uint32_t>(next_splitmix64(state));
        float value = 0.0F;
        std::memcpy(&value, &bits, sizeof(value));
        if (std::isfinite(value)) {
          check_shortest_number(value);
          ++checked;
        }
      }
      // Structured coverage of every float exponent with mantissa edges.
      for (std::uint32_t exponent = 0U; exponent < 255U; ++exponent) {
        const std::uint32_t mantissas[] = {
            0U, 1U, 2U, 0x3FFFFFU, 0x7FFFFEU, 0x7FFFFFU};
        for (const std::uint32_t mantissa : mantissas) {
          const std::uint32_t bits = (exponent << 23U) | mantissa;
          float value = 0.0F;
          std::memcpy(&value, &bits, sizeof(value));
          check_shortest_number(value);
          ++checked;
        }
      }
      // Structured coverage of every double exponent with mantissa edges.
      for (std::uint32_t exponent = 0U; exponent < 2047U; exponent += 3U) {
        const std::uint64_t mantissas[] = {
            0ULL, 1ULL, 2ULL, (1ULL << 51U), (1ULL << 52U) - 2ULL,
            (1ULL << 52U) - 1ULL};
        for (const std::uint64_t mantissa : mantissas) {
          const std::uint64_t bits =
              (static_cast<std::uint64_t>(exponent) << 52U) | mantissa;
          double value = 0.0;
          std::memcpy(&value, &bits, sizeof(value));
          check_shortest_number(value);
          ++checked;
        }
      }
      check(checked > 500000U, "differential corpus exercised enough values");
    }};

// @test serializer.number.typed_containers_and_non_finite
[[maybe_unused]] static const registrar test_serializer_number_typed_containers{
    "serializer.number.typed_containers_and_non_finite", [] {
      const std::vector<float> floats{0.1F, -0.0F, 1.17549435e-38F,
                                      3.40282347e38F};
      check_eq(reflect::json::stringify(floats),
               std::string{"[0.1,-0,1.1754944e-38,3.4028235e+38]"});
      std::string reused = "stale";
      reflect::json::stringify_to(reused, floats);
      check_eq(reused,
               std::string{"[0.1,-0,1.1754944e-38,3.4028235e+38]"});

      const std::vector<double> doubles{0.1, -0.0, 5e-324, 1e20};
      check_eq(reflect::json::stringify(doubles),
               std::string{"[0.1,-0,5e-324,1e+20]"});

      const std::vector<float> non_finite{
          std::numeric_limits<float>::quiet_NaN(),
          std::numeric_limits<float>::infinity(),
          -std::numeric_limits<float>::infinity()};
      check_eq(reflect::json::stringify(non_finite),
               std::string{"[null,null,null]"});
      check_eq(reflect::json::stringify(
                   std::numeric_limits<float>::quiet_NaN()),
               std::string{"null"});

      // DOM serialization still formats stored doubles with binary64 rules.
      const document doc = parse_ok("[0.1,1e20,5e-324]");
      check_eq(reflect::json::stringify(doc),
               std::string{"[0.1,1e+20,5e-324]"});
    }};

// @test serializer.number.plain_format_thresholds
[[maybe_unused]] static const registrar test_serializer_number_plain_thresholds{
    "serializer.number.plain_format_thresholds", [] {
      const struct {
        double value;
        const char* text;
      } cases[] = {
          {1e-5, "1e-05"},        {1.2e-5, "1.2e-05"},
          {1.234e-4, "0.0001234"}, {1e-3, "0.001"},
          {1e4, "10000"},          {1.2e4, "12000"},
          {1e5, "1e+05"},          {1.2e5, "120000"},
          {1e6, "1e+06"},          {1.2e6, "1200000"},
          {1e7, "1e+07"},          {1.2e7, "1.2e+07"},
          {123456.0, "123456"},    {1234567.0, "1234567"},
          {999999.0, "999999"},    {1000000.0, "1e+06"},
          {9.99999e5, "999999"},   {1e15, "1e+15"},
          {1.2e15, "1.2e+15"},     {1e16, "1e+16"},
          {1.2e16, "1.2e+16"},     {1e-100, "1e-100"},
          {1e100, "1e+100"},       {1.25e-10, "1.25e-10"},
          {-1.25e-10, "-1.25e-10"}, {1.25e10, "1.25e+10"},
          {-1.25e10, "-1.25e+10"}, {123.456, "123.456"},
          {-123.456, "-123.456"},  {1.0 / 3.0, "0.3333333333333333"},
      };
      for (const auto& item : cases) {
        check_eq(reflect::json::stringify(item.value), std::string{item.text});
      }
      const struct {
        float value;
        const char* text;
      } float_cases[] = {
          {1e-5F, "1e-05"},      {1.234e-4F, "0.0001234"},
          {1e4F, "10000"},       {1e5F, "1e+05"},
          {1.2e5F, "120000"},    {1.2e6F, "1200000"},
          {1e7F, "1e+07"},       {1.2e7F, "1.2e+07"},
          {123.0F, "123"},       {123.5F, "123.5"},
          {-123.5F, "-123.5"},   {1e-45F, "1e-45"},
          {1e-38F, "1e-38"},     {1e38F, "1e+38"},
          {-1e38F, "-1e+38"},    {0.33333334F, "0.33333334"},
      };
      for (const auto& item : float_cases) {
        check_eq(reflect::json::stringify(item.value), std::string{item.text});
      }
    }};

template <class T>
char* format_decimal_primitive(char* out, T value) {
  static_assert(std::is_same_v<T, float> || std::is_same_v<T, double>,
                "primitive formatter supports float and double only");
  if constexpr (std::is_same_v<T, float>) {
    return reflect::json::detail::write_float_decimal(out, value);
  } else {
    return reflect::json::detail::write_double_decimal(out, value);
  }
}

template <class T>
void check_decimal_primitive(T value, std::string_view expected) {
  char buffer[64];
  std::memset(buffer, 0x7F, sizeof(buffer));
  char* const end = format_decimal_primitive(buffer, value);
  const std::size_t length = static_cast<std::size_t>(end - buffer);
  check(length <= 32U, "primitive output stays within the 32-byte contract");
  check_eq(std::string(buffer, end), std::string{expected});
  for (std::size_t index = length; index < sizeof(buffer); ++index) {
    check(static_cast<unsigned char>(buffer[index]) == 0x7FU,
          "primitive does not write past the returned pointer");
  }
}

template <class T>
void check_decimal_primitive_non_finite(T value) {
  char buffer[64];
  std::memset(buffer, 0x5A, sizeof(buffer));
  char* const end = format_decimal_primitive(buffer, value);
  check(end == buffer, "non-finite primitive returns the input pointer");
  for (const char byte : buffer) {
    check(static_cast<unsigned char>(byte) == 0x5AU,
          "non-finite primitive leaves the buffer untouched");
  }
}

// @test serializer.float_format.primitives
[[maybe_unused]] static const registrar test_serializer_float_format_primitives{
    "serializer.float_format.primitives", [] {
      check_decimal_primitive(0.0F, "0");
      check_decimal_primitive(-0.0F, "-0");
      check_decimal_primitive(0.1F, "0.1");
      check_decimal_primitive(1e-5F, "1e-05");
      check_decimal_primitive(1.2e-4F, "0.00012");
      check_decimal_primitive(1.2e5F, "120000");
      check_decimal_primitive(1.2e7F, "1.2e+07");
      check_decimal_primitive(16777216.0F, "16777216");
      check_decimal_primitive(std::numeric_limits<float>::min(),
                              "1.1754944e-38");
      check_decimal_primitive(std::numeric_limits<float>::max(),
                              "3.4028235e+38");
      check_decimal_primitive(std::numeric_limits<float>::denorm_min(),
                              "1e-45");
      check_decimal_primitive(0.0, "0");
      check_decimal_primitive(-0.0, "-0");
      check_decimal_primitive(0.1, "0.1");
      check_decimal_primitive(1e-5, "1e-05");
      check_decimal_primitive(1.2e-4, "0.00012");
      check_decimal_primitive(1.2e5, "120000");
      check_decimal_primitive(1.2e7, "1.2e+07");
      check_decimal_primitive(1e100, "1e+100");
      check_decimal_primitive(1e-100, "1e-100");
      check_decimal_primitive(std::numeric_limits<double>::min(),
                              "2.2250738585072014e-308");
      check_decimal_primitive(std::numeric_limits<double>::max(),
                              "1.7976931348623157e+308");
      check_decimal_primitive(std::numeric_limits<double>::denorm_min(),
                              "5e-324");
      check_decimal_primitive_non_finite(
          std::numeric_limits<float>::infinity());
      check_decimal_primitive_non_finite(
          -std::numeric_limits<float>::infinity());
      check_decimal_primitive_non_finite(
          std::numeric_limits<float>::quiet_NaN());
      check_decimal_primitive_non_finite(
          std::numeric_limits<double>::infinity());
      check_decimal_primitive_non_finite(
          -std::numeric_limits<double>::infinity());
      check_decimal_primitive_non_finite(
          std::numeric_limits<double>::quiet_NaN());
    }};

// @test serializer.float_format.structured_sweep
[[maybe_unused]] static const registrar test_serializer_float_format_sweep{
    "serializer.float_format.structured_sweep", [] {
      std::size_t checked = 0;
      for (std::uint32_t exponent = 1U; exponent < 255U; ++exponent) {
        const std::uint32_t mantissas[] = {0U, 1U, 0x3FFFFFU, 0x7FFFFEU,
                                           0x7FFFFFU};
        for (const std::uint32_t mantissa : mantissas) {
          const std::uint32_t bits = (exponent << 23U) | mantissa;
          float value = 0.0F;
          std::memcpy(&value, &bits, sizeof(value));
          char buffer[32];
          char* const end = format_decimal_primitive(buffer, value);
          const std::string text(buffer, end);
          check_eq(text, reference_shortest_number(value));
          float parsed = 0.0F;
          const auto parsed_result =
              std::from_chars(text.data(), text.data() + text.size(), parsed);
          check(parsed_result.ec == std::errc{}, "float sweep parses back");
          check(std::memcmp(&value, &parsed, sizeof(value)) == 0,
                "float sweep round-trips bitwise");
          ++checked;
        }
      }
      for (std::uint32_t exponent = 1U; exponent < 2047U; exponent += 17U) {
        const std::uint64_t mantissas[] = {
            0ULL, 1ULL, (1ULL << 51U), (1ULL << 52U) - 2ULL,
            (1ULL << 52U) - 1ULL};
        for (const std::uint64_t mantissa : mantissas) {
          const std::uint64_t bits =
              (static_cast<std::uint64_t>(exponent) << 52U) | mantissa;
          double value = 0.0;
          std::memcpy(&value, &bits, sizeof(value));
          char buffer[32];
          char* const end = format_decimal_primitive(buffer, value);
          const std::string text(buffer, end);
          check_eq(text, reference_shortest_number(value));
          double parsed = 0.0;
          const auto parsed_result =
              std::from_chars(text.data(), text.data() + text.size(), parsed);
          check(parsed_result.ec == std::errc{}, "double sweep parses back");
          check(std::memcmp(&value, &parsed, sizeof(value)) == 0,
                "double sweep round-trips bitwise");
          ++checked;
        }
      }
      check(checked > 1500U, "structured primitive sweep covered enough values");
    }};

struct serializer_float_payload {
  float fraction = 0.1F;
  float integral = 120000.0F;
  float scientific = 1.2e7F;
  double double_integral = 120000.0;
  double double_scientific = 1.2e20;
  double negative_zero = -0.0;
  long double extended = 1.5L;
};

auto reflect_fields(const serializer_float_payload&) {
  return std::tuple{
      field{"fraction", &serializer_float_payload::fraction},
      field{"integral", &serializer_float_payload::integral},
      field{"scientific", &serializer_float_payload::scientific},
      field{"double_integral", &serializer_float_payload::double_integral},
      field{"double_scientific", &serializer_float_payload::double_scientific},
      field{"negative_zero", &serializer_float_payload::negative_zero},
      field{"extended", &serializer_float_payload::extended},
  };
}

struct serializer_non_finite_payload {
  float narrow = 0.0F;
  double wide = 0.0;
  long double extended = 0.0L;
};

auto reflect_fields(const serializer_non_finite_payload&) {
  return std::tuple{
      field{"narrow", &serializer_non_finite_payload::narrow},
      field{"wide", &serializer_non_finite_payload::wide},
      field{"extended", &serializer_non_finite_payload::extended},
  };
}

// @test serializer.number.typed_float_structs
[[maybe_unused]] static const registrar test_serializer_number_typed_structs{
    "serializer.number.typed_float_structs", [] {
      serializer_float_payload payload;
      const std::string expected =
          "{\"fraction\":0.1,\"integral\":120000,\"scientific\":1.2e+07,"
          "\"double_integral\":120000,\"double_scientific\":1.2e+20,"
          "\"negative_zero\":-0,\"extended\":1.5}";
      check_eq(reflect::json::stringify(payload), expected);
      std::string reused = "stale";
      reflect::json::stringify_to(reused, payload);
      check_eq(reused, expected);

      serializer_non_finite_payload non_finite;
      non_finite.narrow = std::numeric_limits<float>::quiet_NaN();
      non_finite.wide = std::numeric_limits<double>::infinity();
      non_finite.extended = -std::numeric_limits<long double>::infinity();
      check_eq(reflect::json::stringify(non_finite),
               std::string{"{\"narrow\":null,\"wide\":null,"
                           "\"extended\":null}"});
      check_eq(reflect::json::stringify(
                   std::numeric_limits<long double>::quiet_NaN()),
               std::string{"null"});
    }};

// @test serializer.float_format.parser_roundtrip
[[maybe_unused]] static const registrar test_serializer_float_format_roundtrip{
    "serializer.float_format.parser_roundtrip", [] {
      const double doubles[] = {0.1,    1.5,      -1.25,  0.00012,
                                123.456, 120000.0, 1.2e7, 1e20,
                                1e-5,   2.5e-7,  -1.2e20, 99999.5,
                                99999.99, 0.004,
                                std::numeric_limits<double>::denorm_min(),
                                std::numeric_limits<double>::max()};
      for (const double value : doubles) {
        const std::string text = reflect::json::stringify(value);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "formatted double parses as JSON");
        check_eq(reflect::json::stringify(*parsed), text);
        std::string reused = "stale";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
      }
      const float floats[] = {0.1F, 1.5F, -123.5F, 123.5F, 120000.0F, 1.2e7F,
                               99999.99F, 0.004F,
                               std::numeric_limits<float>::denorm_min(),
                               std::numeric_limits<float>::max()};
      for (const float value : floats) {
        const std::string text = reflect::json::stringify(value);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "formatted float parses as JSON");
        check_eq(reflect::json::stringify(*parsed), text);
        std::string reused = "stale";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
      }
      const struct {
        double value;
        const char* error;
      } invalid[] = {
          {std::numeric_limits<double>::quiet_NaN(), "null"},
          {std::numeric_limits<double>::infinity(), "null"},
          {-std::numeric_limits<double>::infinity(), "null"},
      };
      for (const auto& item : invalid) {
        check_eq(reflect::json::stringify(item.value),
                 std::string{item.error});
        std::string reused = "stale";
        reflect::json::stringify_to(reused, item.value);
        check_eq(reused, std::string{item.error});
      }
    }};

// @test serializer.buffer.small_document_reuse_exact
[[maybe_unused]] static const registrar test_serializer_buffer_small_document_reuse_exact{
    "serializer.buffer.small_document_reuse_exact", [] {
      const std::string stale(20000U, 'z');
      const std::string small_doc =
          R"({"id":12345,"name":"Alice Smith","active":true})";
      const std::string expected_small =
          R"({"id":12345,"name":"Alice Smith","active":true})";
      check_eq(reflect::json::stringify(parse_ok(small_doc)), expected_small);
      check_eq(reflect::json::stringify(parse_ok(small_doc).root()),
               expected_small);
      std::string reused = stale;
      reflect::json::stringify_to(reused, parse_ok(small_doc));
      check_eq(reused, expected_small);
      reflect::json::stringify_to(reused, parse_ok(small_doc).root());
      check_eq(reused, expected_small);

      constexpr std::size_t lengths[] = {0U,  1U,  7U,    8U,    9U,
                                         15U, 16U, 17U,   63U,   64U,
                                         65U, 127U, 128U, 129U, 16384U,
                                         20000U};
      constexpr unsigned char specials[] = {0x22U, 0x5CU, 0x0AU, 0x1FU};
      for (const std::size_t length : lengths) {
        std::string text(length, 's');
        for (std::size_t position = 0; position < length;
             position += 97U) {
          text[position] = static_cast<char>(
              specials[(position / 97U + length) % 4U]);
        }
        const std::string expected = reference_escape(text, false);
        const document text_doc = make_string_document(text);
        check_eq(reflect::json::stringify(text_doc), expected);
        check_eq(reflect::json::stringify(text_doc.root()), expected);
        check_eq(reflect::json::stringify(text), expected);
        reused = stale;
        reflect::json::stringify_to(reused, text_doc);
        check_eq(reused, expected);
        reused = stale;
        reflect::json::stringify_to(reused, text);
        check_eq(reused, expected);
      }
    }};

// @test serializer.buffer.small_document_latency_edges
[[maybe_unused]] static const registrar test_serializer_buffer_small_document_latency_edges{
    "serializer.buffer.small_document_latency_edges", [] {
      constexpr std::pair<std::string_view, std::string_view> scalar_cases[] = {
          {"{}", "{}"},
          {"[]", "[]"},
          {"null", "null"},
          {"true", "true"},
          {"false", "false"},
          {"0", "0"},
          {"-0", "0"},
          {"1", "1"},
          {"-1", "-1"},
          {"12.5", "12.5"},
          {"-0.0", "-0"},
          {"9223372036854775807", "9223372036854775807"},
          {"-9223372036854775808", "-9223372036854775808"},
          {"\"\"", "\"\""},
          {"\"\\u0000\"", "\"\\u0000\""},
      };
      for (const auto& [input, expected] : scalar_cases) {
        expect_stringify(input, expected);
      }

      expect_direct_equivalence(serializer_test_empty{});
      expect_direct_equivalence(true);
      expect_direct_equivalence(false);
      expect_direct_equivalence(std::int64_t{0});
      expect_direct_equivalence(std::int64_t{-1});
      expect_direct_equivalence(std::numeric_limits<std::int64_t>::min());
      expect_direct_equivalence(std::numeric_limits<std::int64_t>::max());
      expect_direct_equivalence(0.0);
      expect_direct_equivalence(-0.0);
      expect_direct_equivalence(12.5);
      expect_direct_equivalence(std::string{});
      expect_direct_equivalence(std::vector<int>{});
      expect_direct_equivalence(std::vector<bool>{});
      expect_direct_equivalence(std::map<std::string, int>{});
      expect_direct_equivalence(std::optional<int>{});
      expect_direct_equivalence(std::optional<int>{0});
      expect_direct_equivalence(std::pair<int, bool>{0, false});
      expect_direct_equivalence(std::array<double, 2>{{-0.0, 12.5}});

      std::string edge_text;
      edge_text.push_back('A');
      edge_text.push_back('\0');
      edge_text.push_back('"');
      edge_text.push_back('\\');
      edge_text.push_back('\n');
      edge_text.push_back(static_cast<char>(0xC5));
      edge_text.push_back(static_cast<char>(0xBC));
      edge_text.push_back(static_cast<char>(0xF0));
      edge_text.push_back(static_cast<char>(0x9F));
      edge_text.push_back(static_cast<char>(0x98));
      edge_text.push_back(static_cast<char>(0x80));
      serializer_test_inner edge_inner;
      edge_inner.text = edge_text;
      edge_inner.count = -1;
      expect_direct_equivalence(edge_inner);

      constexpr std::size_t lengths[] = {
          0U,     1U,     7U,     8U,     9U,     15U,    16U,    17U,
          31U,    32U,    33U,    61U,    62U,    63U,    64U,    65U,
          66U,    127U,   128U,   129U,   16381U, 16382U, 16383U, 16384U,
          16385U, 20000U};
      constexpr unsigned char specials[] = {
          0x00U, 0x22U, 0x5CU, 0x0AU, 0x01U, 0xC5U, 0xBCU};
      reflect::json::write_options ascii_options;
      ascii_options.escape_non_ascii = true;
      std::string reused(20000U, 'z');
      for (const std::size_t length : lengths) {
        std::string text(length, 's');
        if (length != 0U) {
          text[0] = static_cast<char>(
              specials[(length / 7U) % (sizeof(specials) / sizeof(specials[0]))]);
          text[length - 1U] = static_cast<char>(
              specials[(length / 3U) % (sizeof(specials) / sizeof(specials[0]))]);
        }
        if (length >= 9U) {
          const std::size_t middle = length / 2U;
          text[middle - 1U] = static_cast<char>(0x22U);
          text[middle] = static_cast<char>(0x5CU);
          text[middle + 1U] = static_cast<char>(0x0AU);
        }
        if (length >= 16U) {
          text[7U] = static_cast<char>(0x00U);
          text[8U] = static_cast<char>(0xC5U);
          text[9U] = static_cast<char>(0xBCU);
          text[12U] = static_cast<char>(0xF0U);
          text[13U] = static_cast<char>(0x9FU);
          text[14U] = static_cast<char>(0x98U);
          text[15U] = static_cast<char>(0x80U);
        }
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        const document text_doc = make_string_document(text);
        check_eq(reflect::json::stringify(text_doc), expected_plain);
        check_eq(reflect::json::stringify(text_doc.root()), expected_plain);
        check_eq(reflect::json::stringify(text), expected_plain);
        check_eq(reflect::json::stringify(text_doc, ascii_options),
                 expected_ascii);
        check_eq(reflect::json::stringify(text, ascii_options),
                 expected_ascii);
        reused.assign(20000U, 'z');
        reflect::json::stringify_to(reused, text_doc);
        check_eq(reused, expected_plain);
        reused.assign(20000U, 'z');
        reflect::json::stringify_to(reused, text_doc.root());
        check_eq(reused, expected_plain);
        reused.assign(20000U, 'z');
        reflect::json::stringify_to(reused, text);
        check_eq(reused, expected_plain);
        reused.assign(20000U, 'z');
        reflect::json::stringify_to(reused, text_doc, ascii_options);
        check_eq(reused, expected_ascii);
        reused.assign(20000U, 'z');
        reflect::json::stringify_to(reused, text, ascii_options);
        check_eq(reused, expected_ascii);
      }

      reused.assign(20000U, 'z');
      const document small_doc =
          parse_ok(R"({"id":12345,"name":"Alice Smith","active":true})");
      const std::string small_expected =
          R"({"id":12345,"name":"Alice Smith","active":true})";
      for (int repeat = 0; repeat < 3; ++repeat) {
        reflect::json::stringify_to(reused, small_doc);
        check_eq(reused, small_expected);
        reflect::json::stringify_to(reused, small_doc.root());
        check_eq(reused, small_expected);
        const std::string large_text(17000U, 'q');
        const document large_doc = make_string_document(large_text);
        const std::string large_expected = reference_escape(large_text, false);
        reflect::json::stringify_to(reused, large_doc);
        check_eq(reused, large_expected);
        reflect::json::stringify_to(reused, small_doc);
        check_eq(reused, small_expected);
      }
    }};


// @test serializer.pretty.options_golden_matrix
[[maybe_unused]] static const registrar
    test_serializer_pretty_options_golden_matrix{
        "serializer.pretty.options_golden_matrix", [] {
          const document doc = parse_ok(
              R"json({"z":[1,{"b":"x","a":"y"}],"a":{},"e":[],"u":"A\u0000\"\\\t\u017c"})json");
          const std::string unicode_text("A\0\"\\\t\xC5\xBC", 7U);
          const std::string root_unsorted[] = {"z", "a", "e", "u"};
          const std::string root_sorted[] = {"a", "e", "u", "z"};
          const auto expected_for = [&](std::size_t indent, bool sorted,
                                        bool escape_ascii, bool newline) {
            const std::string pad(indent, ' ');
            const std::string pad2 = pad + pad;
            const std::string pad3 = pad2 + pad;
            const std::string u = reference_escape(unicode_text, escape_ascii);
            std::string out = "{\n";
            bool first = true;
            const auto emit_key = [&](std::string_view key) {
              if (!first) {
                out += ",\n";
              }
              first = false;
              out += pad;
              out += reference_escape(key, escape_ascii);
              out += ": ";
            };
            const auto& order = sorted ? root_sorted : root_unsorted;
            for (std::size_t index = 0; index < 4U; ++index) {
              const std::string& key = order[index];
              emit_key(key);
              if (key == "z") {
                out += "[\n";
                out += pad2;
                out += "1,\n";
                out += pad2;
                out += "{\n";
                const auto emit_nested = [&](std::string_view nested_key,
                                             std::string_view nested_value,
                                             bool last) {
                  out += pad3;
                  out += reference_escape(nested_key, escape_ascii);
                  out += ": ";
                  out += reference_escape(nested_value, escape_ascii);
                  out += last ? "\n" : ",\n";
                };
                if (sorted) {
                  emit_nested("a", "y", false);
                  emit_nested("b", "x", true);
                } else {
                  emit_nested("b", "x", false);
                  emit_nested("a", "y", true);
                }
                out += pad2;
                out += "}\n";
                out += pad;
                out += "]";
              } else if (key == "a") {
                out += "{}";
              } else if (key == "e") {
                out += "[]";
              } else {
                out += u;
              }
            }
            out += "\n}";
            if (newline) {
              out += "\n";
            }
            return out;
          };
          std::string reused(20000U, 'q');
          for (std::size_t indent = 0; indent <= 8; ++indent) {
            for (const bool sorted : {false, true}) {
              for (const bool escape_ascii : {false, true}) {
                for (const bool newline : {false, true}) {
                  reflect::json::write_options options;
                  options.pretty = true;
                  options.indent = indent;
                  options.sort_keys = sorted;
                  options.escape_non_ascii = escape_ascii;
                  options.trailing_newline = newline;
                  const std::string expected =
                      expected_for(indent, sorted, escape_ascii, newline);
                  check_eq(reflect::json::stringify(doc, options), expected);
                  check_eq(reflect::json::stringify(doc.root(), options),
                           expected);
                  reused.assign(20000U, 'q');
                  reflect::json::stringify_to(reused, doc, options);
                  check_eq(reused, expected);
                  reused.assign(20000U, 'q');
                  reflect::json::stringify_to(reused, doc.root(), options);
                  check_eq(reused, expected);
                  std::string stale = "stale";
                  reflect::json::stringify_to(stale, doc, options);
                  check_eq(stale, expected);
                }
              }
            }
          }
        }};

// @test serializer.pretty.duplicate_members_sorted
[[maybe_unused]] static const registrar
    test_serializer_pretty_duplicate_members_sorted{
        "serializer.pretty.duplicate_members_sorted", [] {
          builder b;
          std::vector<builder::object_entry> entries;
          entries.push_back(
              builder::object_entry{"b", b.make_int64(1)});
          entries.push_back(
              builder::object_entry{"a", b.make_int64(2)});
          entries.push_back(
              builder::object_entry{"b", b.make_int64(3)});
          entries.push_back(
              builder::object_entry{"a", b.make_int64(4)});
          const document doc = b.finish(b.make_object(std::move(entries)));
          check_eq(reflect::json::stringify(doc),
                   std::string{R"json({"b":1,"a":2,"b":3,"a":4})json"});
          reflect::json::write_options pretty;
          pretty.pretty = true;
          pretty.indent = 2;
          check_eq(reflect::json::stringify(doc, pretty),
                   std::string{"{\n  \"b\": 1,\n  \"a\": 2,\n"
                               "  \"b\": 3,\n  \"a\": 4\n}"});
          pretty.sort_keys = true;
          check_eq(reflect::json::stringify(doc, pretty),
                   std::string{"{\n  \"a\": 2,\n  \"a\": 4,\n"
                               "  \"b\": 1,\n  \"b\": 3\n}"});
          pretty.indent = 0;
          pretty.trailing_newline = true;
          check_eq(reflect::json::stringify(doc, pretty),
                   std::string{"{\n\"a\": 2,\n\"a\": 4,\n"
                               "\"b\": 1,\n\"b\": 3\n}\n"});
          std::string reused = "stale output";
          reflect::json::stringify_to(reused, doc, pretty);
          check_eq(reused, std::string{"{\n\"a\": 2,\n\"a\": 4,\n"
                                       "\"b\": 1,\n\"b\": 3\n}\n"});
        }};

// @test serializer.typed.pretty_stringify_to_alias
[[maybe_unused]] static const registrar
    test_serializer_typed_pretty_stringify_to_alias{
        "serializer.typed.pretty_stringify_to_alias", [] {
          reflect::json::write_options pretty;
          pretty.pretty = true;
          pretty.indent = 4;
          pretty.trailing_newline = true;
          {
            serializer_test_alias_holder holder{
                "hello", 1, {"a", "b"}, std::string("note")};
            const std::string expected = legacy_stringify(holder, pretty);
            reflect::json::stringify_to(holder.name, holder, pretty);
            check_eq(holder.name, expected);
            check_eq(holder.count, 1);
            check_eq(holder.tags.size(), std::size_t{2});
            check_eq(*holder.note, std::string{"note"});
          }
          {
            std::vector<std::string> values{"alpha", "beta"};
            const std::string expected = legacy_stringify(values, pretty);
            reflect::json::stringify_to(values[0], values, pretty);
            check_eq(values[0], expected);
            check_eq(values[1], std::string{"beta"});
          }
          {
            std::optional<std::string> item = std::string("hello");
            const std::string expected = legacy_stringify(item, pretty);
            reflect::json::stringify_to(*item, item, pretty);
            check_eq(*item, expected);
          }
          {
            std::array<std::string, 2> items{"left", "right"};
            const std::string expected = legacy_stringify(items, pretty);
            reflect::json::stringify_to(items[1], items, pretty);
            check_eq(items[1], expected);
            check_eq(items[0], std::string{"left"});
          }
        }};

// @test serializer.number.small_path_boundaries
[[maybe_unused]] static const registrar test_serializer_number_small_path{
    "serializer.number.small_path_boundaries", [] {
      const double doubles[] = {
          0.0,     0.001,     0.004,      0.0049,
          0.005,   0.006,     0.0099,     0.01,
          0.015,   0.02,      0.025,      0.1,
          0.125,   0.25,      0.5,        0.75,
          0.99,    1.0,       -1.0,       1.01,
          12.34,   123.45,    999.99,     1000.0,
          9999.99, 12345.67,  99999.0,    99999.25,
          99999.5, 99999.99,  99999.995,  100000.0,
          -99999.99, -100000.0, 0.123,     1.2345,
          123.456, 0.0001,    1e-5,       1e5,
          1e20,
      };
      for (const double value : doubles) {
        check_shortest_number(value);
        const std::string text = reflect::json::stringify(value);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "small double path output parses");
        if (parsed) {
          check_eq(parsed->root().as_double(), value);
        }
        std::string reused = "stale";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
      }
      const float floats[] = {
          0.0F,     0.001F,   0.0049F,  0.005F,
          -0.005F,  0.006F,   0.01F,    0.025F,
          0.1F,     0.125F,   0.25F,    0.5F,
          0.75F,    1.0F,     12.34F,   123.45F,
          999.99F,  9999.99F, 12345.67F, 99999.0F,
          99999.25F, 99999.5F, 99999.99F, 100000.0F,
          -99999.99F, 0.123F, 1.2345F,  123.456F,
          0.0001F,  1e-5F,    1e5F,     1e20F,
      };
      for (const float value : floats) {
        check_shortest_number(value);
        const std::string text = reflect::json::stringify(value);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "small float path output parses");
        if (parsed) {
          check_eq(reflect::json::stringify(*parsed), text);
        }
        std::string reused = "stale";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
      }
      for (int index = 0; index <= 2000; index += 7) {
        const double value = static_cast<double>(index) / 100.0;
        check_shortest_number(value);
        check_shortest_number(-value);
        const float narrow = static_cast<float>(index) / 100.0F;
        check_shortest_number(narrow);
        check_shortest_number(-narrow);
      }
      for (int index = 0; index < 100; ++index) {
        const double value = 99999.0 + static_cast<double>(index) / 100.0;
        check_shortest_number(value);
      }
    }};

// @test serializer.pretty.sorted_wide_escaped_duplicates
[[maybe_unused]] static const registrar
    test_serializer_pretty_sorted_wide_escaped_duplicates{
        "serializer.pretty.sorted_wide_escaped_duplicates", [] {
          builder b;
          std::vector<builder::object_entry> entries;
          std::vector<std::string> keys;
          for (int index = 17; index >= 0; --index) {
            keys.push_back("k" + (index < 10 ? std::string{"0"} : std::string{}) +
                           std::to_string(index));
          }
          keys.push_back("a/b");
          keys.push_back("a~b");
          keys.push_back("");
          keys.push_back("k05");
          std::vector<std::uint32_t> values;
          for (std::size_t index = 0; index < keys.size(); ++index) {
            values.push_back(
                b.make_int64(static_cast<std::int64_t>(index + 1)));
          }
          for (std::size_t index = 0; index < keys.size(); ++index) {
            entries.push_back(builder::object_entry{keys[index], values[index]});
          }
          const document doc = b.finish(b.make_object(std::move(entries)));
          std::vector<std::pair<std::string, std::int64_t>> sorted_pairs;
          for (std::size_t index = 0; index < keys.size(); ++index) {
            sorted_pairs.push_back(
                {keys[index], static_cast<std::int64_t>(index + 1)});
          }
          std::stable_sort(
              sorted_pairs.begin(), sorted_pairs.end(),
              [](const auto& left, const auto& right) {
                return left.first < right.first;
              });
          std::string expected{"{"};
          for (std::size_t index = 0; index < sorted_pairs.size(); ++index) {
            if (index != 0) {
              expected.push_back(',');
            }
            expected += reflect::json::stringify(sorted_pairs[index].first);
            expected.push_back(':');
            expected += std::to_string(sorted_pairs[index].second);
          }
          expected.push_back('}');
          reflect::json::write_options options;
          options.sort_keys = true;
          const std::string actual = reflect::json::stringify(doc, options);
          check_eq(actual, expected);
          std::string reused = "stale output";
          reflect::json::stringify_to(reused, doc, options);
          check_eq(reused, expected);

          reflect::json::write_options pretty = options;
          pretty.pretty = true;
          pretty.indent = 2;
          pretty.trailing_newline = true;
          const std::string pretty_text =
              reflect::json::stringify(doc, pretty);
          auto reparsed = reflect::json::parse(pretty_text);
          check(reparsed.has_value(), "pretty sorted duplicate document parses");
          std::string pretty_reused = "stale";
          reflect::json::stringify_to(pretty_reused, doc, pretty);
          check_eq(pretty_reused, pretty_text);

          reflect::json::write_options unsorted;
          const std::string unsorted_text =
              reflect::json::stringify(doc, unsorted);
          check(unsorted_text.find("\"k17\"") < unsorted_text.find("\"k00\""),
                "unsorted output keeps insertion order");
        }};

// @test serializer.float_format.primitive_small_bounds
[[maybe_unused]] static const registrar
    test_serializer_float_format_primitive_bounds{
        "serializer.float_format.primitive_small_bounds", [] {
          const struct {
            double value;
            const char* text;
          } double_cases[] = {
              {0.0, "0"},
              {-0.0, "-0"},
              {0.004, "0.004"},
              {0.005, "0.005"},
              {0.01, "0.01"},
              {-0.01, "-0.01"},
              {0.99, "0.99"},
              {1.01, "1.01"},
              {12.34, "12.34"},
              {123.45, "123.45"},
              {999.99, "999.99"},
              {9999.99, "9999.99"},
              {12345.67, "12345.67"},
              {99999.0, "99999"},
              {99999.25, "99999.25"},
              {99999.5, "99999.5"},
              {99999.99, "99999.99"},
              {-99999.99, "-99999.99"},
              {100000.0, "1e+05"},
              {-100000.0, "-1e+05"},
              {0.123, "0.123"},
              {1.2345, "1.2345"},
          };
          for (const auto& item : double_cases) {
            check_decimal_primitive(item.value, item.text);
            check_eq(reflect::json::stringify(item.value),
                     std::string{item.text});
          }
          const struct {
            float value;
            const char* text;
          } float_cases[] = {
              {0.0F, "0"},
              {-0.0F, "-0"},
              {0.004F, "0.004"},
              {0.005F, "0.005"},
              {0.01F, "0.01"},
              {0.125F, "0.125"},
              {0.25F, "0.25"},
              {0.5F, "0.5"},
              {0.75F, "0.75"},
              {12.34F, "12.34"},
              {123.45F, "123.45"},
              {999.99F, "999.99"},
              {99999.0F, "99999"},
              {99999.25F, "99999.25"},
              {-99999.5F, "-99999.5"},
              {100000.0F, "1e+05"},
              {0.123F, "0.123"},
          };
          for (const auto& item : float_cases) {
            check_decimal_primitive(item.value, item.text);
            check_eq(reflect::json::stringify(item.value),
                     std::string{item.text});
          }
          for (int index = 1; index < 400; ++index) {
            const double value = static_cast<double>(index) / 100.0;
            if (value < 1.0) {
              check_decimal_primitive(value,
                                      reference_shortest_number(value));
            }
          }
        }};

// @test serializer.array.small_numbers_roundtrip
[[maybe_unused]] static const registrar
    test_serializer_array_small_numbers_roundtrip{
        "serializer.array.small_numbers_roundtrip", [] {
          std::vector<double> values;
          for (int index = 0; index <= 100; ++index) {
            values.push_back(static_cast<double>(index) / 100.0);
            values.push_back(-static_cast<double>(index) / 100.0);
          }
          values.push_back(99999.99);
          values.push_back(-99999.25);
          values.push_back(0.005);
          const std::string text = reflect::json::stringify(values);
          auto parsed = reflect::json::parse(text);
          check(parsed.has_value(), "small number array parses");
          if (parsed) {
            const auto root = parsed->root();
            check_eq(root.size(), values.size());
            for (std::size_t index = 0; index < values.size(); ++index) {
              check_eq(root[index].as_double(), values[index]);
            }
          }
          std::string reused = "stale";
          reflect::json::stringify_to(reused, values);
          check_eq(reused, text);
        }};

// @test serializer.number.ulp_transitions
[[maybe_unused]] static const registrar test_serializer_number_ulp_transitions{
    "serializer.number.ulp_transitions", [] {
      const double double_anchors[] = {
          0.005,   0.01,     0.015,    0.02,      0.1,
          0.25,    0.5,      0.75,     0.99,      1.0,
          1.5,     9.99,     10.0,     99.99,     100.0,
          999.99,  1000.0,   9999.99,  10000.0,   99999.99,
          100000.0, 1e-5,    1e-4,     1e-3,      1e20,
      };
      const auto check_neighbor = [](double value) {
        check_shortest_number(value);
        check_shortest_number(-value);
        const std::string text = reflect::json::stringify(value);
        check_eq(text, reference_shortest_number(value));
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "ulp neighbor parses back");
        if (parsed) {
          check_eq(reflect::json::stringify(*parsed), text);
          check_eq(parsed->root().as_double(), value);
        }
      };
      for (const double anchor : double_anchors) {
        for (int offset = -2; offset <= 2; ++offset) {
          double value = anchor;
          if (offset > 0) {
            for (int step = 0; step < offset; ++step) {
              value = std::nextafter(
                  value, std::numeric_limits<double>::infinity());
            }
          } else {
            for (int step = 0; step < -offset; ++step) {
              value = std::nextafter(value, 0.0);
            }
          }
          check_neighbor(value);
        }
        check_neighbor(anchor);
      }
      const float float_anchors[] = {
          0.005F,   0.01F,    0.015F,   0.1F,     0.25F,
          0.5F,     0.99F,    1.0F,     9.99F,    10.0F,
          99.99F,   100.0F,   999.99F,  1000.0F,  9999.99F,
          10000.0F, 99999.99F, 100000.0F, 1e-5F,  1e-4F,
      };
      const auto check_float_neighbor = [](float value) {
        check_shortest_number(value);
        check_shortest_number(-value);
        const std::string text = reflect::json::stringify(value);
        check_eq(text, reference_shortest_number(value));
        std::string reused = "stale output";
        reflect::json::stringify_to(reused, value);
        check_eq(reused, text);
        auto parsed = reflect::json::parse(text);
        check(parsed.has_value(), "float ulp neighbor parses back");
        if (parsed) {
          check_eq(reflect::json::stringify(*parsed), text);
        }
      };
      for (const float anchor : float_anchors) {
        for (int offset = -2; offset <= 2; ++offset) {
          float value = anchor;
          if (offset > 0) {
            for (int step = 0; step < offset; ++step) {
              value = std::nextafter(
                  value, std::numeric_limits<float>::infinity());
            }
          } else {
            for (int step = 0; step < -offset; ++step) {
              value = std::nextafter(value, 0.0F);
            }
          }
          check_float_neighbor(value);
        }
        check_float_neighbor(anchor);
      }

      const double extremes[] = {
          std::numeric_limits<double>::denorm_min(),
          std::numeric_limits<double>::min(),
          std::numeric_limits<double>::max(),
          std::numeric_limits<float>::denorm_min(),
          std::numeric_limits<float>::min(),
          std::numeric_limits<float>::max(),
      };
      for (const double value : extremes) {
        check_neighbor(value);
        check_neighbor(std::nextafter(value, 0.0));
      }
      check_eq(reflect::json::stringify(100000.0), std::string{"1e+05"});
      check_eq(reflect::json::stringify(100000.0F), std::string{"1e+05"});
      check_eq(reflect::json::stringify(-0.0), std::string{"-0"});
      check_eq(reflect::json::stringify(-0.0F), std::string{"-0"});
    }};

struct serializer_wide_entry {
  std::map<std::string, int> entries;
  std::vector<float> floats;
  std::vector<double> doubles;
  serializer_test_inner inner;
};

auto reflect_fields(const serializer_wide_entry&) {
  return std::tuple{
      field{"entries", &serializer_wide_entry::entries},
      field{"floats", &serializer_wide_entry::floats},
      field{"doubles", &serializer_wide_entry::doubles},
      field{"inner", &serializer_wide_entry::inner},
  };
}

// @test serializer.pretty.sorted_wide_matrix
[[maybe_unused]] static const registrar test_serializer_pretty_sorted_wide{
    "serializer.pretty.sorted_wide_matrix", [] {
      serializer_wide_entry value;
      value.inner = serializer_test_inner{"inner \"text\"\n\xC3\xA9", 7};
      for (int index = 0; index < 24; ++index) {
        std::string key = "key";
        if (index == 0) {
          key = "";
        } else if (index == 1) {
          key = "a/b";
        } else if (index == 2) {
          key = "a~b";
        } else if (index == 3) {
          key = "quote\"slash\\";
        } else if (index == 4) {
          key = "nul";
          key.push_back('\0');
          key += "tail";
        } else if (index == 5) {
          key = "\xC3\xA9uro";
        } else {
          key += (index < 10 ? "0" : "");
          key += std::to_string(index);
        }
        value.entries.emplace(key, index * 3 - 11);
      }
      value.floats = {0.0F, 0.1F, 0.005F, 99999.99F, 1e-5F, 1e20F,
                      -123.45F};
      value.doubles = {0.0, 0.1, 0.005, 99999.99, 1e-5, 1e20,
                       -123.456};
      serializer_wide_entry matrix_value = value;
      matrix_value.floats.clear();
      expect_direct_equivalence(matrix_value);
      const std::string direct = reflect::json::stringify(value);
      check(direct.find("\"floats\":[0,0.1,0.005,99999.99,1e-05,1e+20,"
                        "-123.45]") != std::string::npos,
            "direct typed float array uses shortest float formatting");
      check(direct.find("\"doubles\":[0,0.1,0.005,99999.99,1e-05,1e+20,"
                        "-123.456]") != std::string::npos,
            "direct typed double array uses shortest double formatting");
      std::string direct_reused = "stale";
      reflect::json::stringify_to(direct_reused, value);
      check_eq(direct_reused, direct);

      reflect::json::write_options options;
      options.pretty = true;
      options.indent = 2;
      options.sort_keys = true;
      options.escape_non_ascii = true;
      options.trailing_newline = true;
      const std::string text = reflect::json::stringify(value, options);
      std::string reused = "stale output";
      reflect::json::stringify_to(reused, value, options);
      check_eq(reused, text);
      auto parsed = reflect::json::parse(text);
      check(parsed.has_value(), "wide sorted payload parses");
      if (parsed) {
        check_eq(reflect::json::stringify(*parsed, options), text);
      }
      const std::string plain = reflect::json::stringify(value);
      auto plain_parsed = reflect::json::parse(plain);
      check(plain_parsed.has_value(), "wide plain payload parses");
      if (plain_parsed) {
        check_eq(reflect::json::stringify(*plain_parsed), plain);
      }
    }};

// @test serializer.string.control_and_utf8_escape_edges
[[maybe_unused]] static const registrar
    test_serializer_string_control_escape_edges{
        "serializer.string.control_and_utf8_escape_edges", [] {
          const auto check_text = [](std::string_view text,
                                     std::string_view what) {
            const std::string plain = reference_escape(text, false);
            const std::string ascii = reference_escape(text, true);
            const document doc = make_string_document(text);
            check_eq(reflect::json::stringify(doc), plain);
            check_eq(reflect::json::stringify(doc.root()), plain);
            check_eq(reflect::json::stringify(std::string{text}), plain);
            reflect::json::write_options escape_ascii;
            escape_ascii.escape_non_ascii = true;
            check_eq(reflect::json::stringify(doc, escape_ascii), ascii);
            check_eq(reflect::json::stringify(std::string{text}, escape_ascii),
                     ascii);
            std::string reused = "stale";
            reflect::json::stringify_to(reused, doc);
            check_eq(reused, plain);
            reused = "stale";
            reflect::json::stringify_to(reused, doc, escape_ascii);
            check_eq(reused, ascii);
            static_cast<void>(what);
          };
          for (int byte = 0; byte < 32; ++byte) {
            const std::string single(1, static_cast<char>(byte));
            check_text(single, "control byte");
            const std::string framed =
                "a" + single + "b" + single + "c";
            check_text(framed, "framed control byte");
          }
          const std::string sequences[] = {
              "plain",
              "quote\"backslash\\slash/",
              "\xC2\xA2",
              "\xC3\xA9",
              "\xE2\x82\xAC",
              "\xF0\x9F\x98\x80",
              "\x80",
              "\xBF",
              "\xC0\xAF",
              "\xC1\xBF",
              "\xE0\x80\xAF",
              "\xED\xA0\x80",
              "\xF5\x80\x80\x80",
              "\xF0\x9F\x98",
              "\xF0\x9F",
              "\xFF\xFE\xFD",
              std::string{"a\0b\0c", 5},
              std::string{"\"\\\n\t\0\x7F", 6},
          };
          for (const std::string& sequence : sequences) {
            check_text(sequence, "sequence escape");
          }
          const std::string dense =
              std::string(128, '"') + std::string(64, '\\') +
              std::string(64, '\0') + "\xC3\xA9";
          check_text(dense, "dense escapes");
          reflect::json::write_options pretty;
          pretty.pretty = true;
          pretty.indent = 2;
          pretty.escape_non_ascii = true;
          pretty.sort_keys = true;
          pretty.trailing_newline = true;
          builder b;
          const std::uint32_t value = b.make_string(dense);
          const document doc = b.finish(b.make_object({{"s", value}}));
          const std::string out = reflect::json::stringify(doc, pretty);
          auto parsed = reflect::json::parse(out);
          check(parsed.has_value(), "pretty dense escapes parse");
          if (parsed) {
            check_eq(parsed->root()["s"].as_string(),
                     std::string_view{dense});
          }
        }};

// @test serializer.pretty.nested_options_idempotent
[[maybe_unused]] static const registrar
    test_serializer_pretty_nested_options_idempotent{
        "serializer.pretty.nested_options_idempotent", [] {
          const document doc = parse_ok(
              R"json({"z":[1,2.5,{"b":"x","a":"y"},[],{}],"a":{"d":"\u00e9","c":true},"m":null,"q":"quote\"\\\n"})json");
          std::string reused(8192, 'x');
          for (std::size_t indent = 0; indent <= 4; ++indent) {
            for (const bool sorted : {false, true}) {
              for (const bool escape_ascii : {false, true}) {
                for (const bool trailing : {false, true}) {
                  reflect::json::write_options options;
                  options.pretty = true;
                  options.indent = indent;
                  options.sort_keys = sorted;
                  options.escape_non_ascii = escape_ascii;
                  options.trailing_newline = trailing;
                  const std::string text =
                      reflect::json::stringify(doc, options);
                  check_eq(reflect::json::stringify(doc.root(), options),
                           text);
                  reused.assign(8192, 'x');
                  reflect::json::stringify_to(reused, doc, options);
                  check_eq(reused, text);
                  auto parsed = reflect::json::parse(text);
                  check(parsed.has_value(), "pretty nested output parses");
                  if (parsed) {
                    check_eq(reflect::json::stringify(*parsed, options), text);
                  }
                  check_eq(text.empty() ? '\0' : text.back(),
                           trailing ? '\n' : '}');
                }
              }
            }
          }
        }};

// @test serializer.buffer.dense_escape_growth
[[maybe_unused]] static const registrar test_serializer_buffer_dense_growth{
    "serializer.buffer.dense_escape_growth", [] {
      constexpr std::size_t lengths[] = {
          0U, 1U, 7U, 8U, 9U, 15U, 16U, 17U, 63U, 64U, 65U,
          127U, 128U, 129U, 255U, 256U, 257U, 1023U, 1024U, 1025U,
      };
      for (const std::size_t length : lengths) {
        std::string text(length, 'x');
        for (std::size_t index = 0; index < length; ++index) {
          switch (index % 5U) {
            case 0:
              text[index] = '"';
              break;
            case 1:
              text[index] = '\\';
              break;
            case 2:
              text[index] = '\0';
              break;
            case 3:
              text[index] = '\n';
              break;
            default:
              text[index] = 'e';
              break;
          }
        }
        const std::string expected_plain = reference_escape(text, false);
        const std::string expected_ascii = reference_escape(text, true);
        const document doc = make_string_document(text);
        check_eq(reflect::json::stringify(doc), expected_plain);
        check_eq(reflect::json::stringify(doc.root()), expected_plain);
        reflect::json::write_options ascii;
        ascii.escape_non_ascii = true;
        check_eq(reflect::json::stringify(doc, ascii), expected_ascii);
        std::string reused(4, 'q');
        reflect::json::stringify_to(reused, doc);
        check_eq(reused, expected_plain);
        reused.assign(65536, 'q');
        reflect::json::stringify_to(reused, doc, ascii);
        check_eq(reused, expected_ascii);
        check_eq(reflect::json::stringify(parse_ok(expected_plain)),
                 expected_plain);
      }
      std::vector<std::string> values;
      for (int index = 0; index < 20; ++index) {
        values.push_back(std::string(static_cast<std::size_t>(index * 7),
                                     '"'));
      }
      const std::string text = reflect::json::stringify(values);
      auto parsed = reflect::json::parse(text);
      check(parsed.has_value(), "dense array parses");
      if (parsed) {
        check_eq(parsed->root().size(), values.size());
        for (std::size_t index = 0; index < values.size(); ++index) {
          check_eq(parsed->root()[index].as_string(), values[index]);
        }
      }
      std::vector<std::string> alias_values{"first", "second", "third"};
      const std::string alias_expected =
          reflect::json::stringify(alias_values);
      reflect::json::stringify_to(alias_values[1], alias_values);
      check_eq(alias_values[1], alias_expected);
      check_eq(alias_values[0], std::string{"first"});
      check_eq(alias_values[2], std::string{"third"});
    }};

// @test serializer.float_format.decimal_transition_matrix
[[maybe_unused]] static const registrar
    test_serializer_float_decimal_transition_matrix{
        "serializer.float_format.decimal_transition_matrix", [] {
          const double doubles[] = {
              -1e308,
              -1e100,
              -1e20,
              -1e16,
              -999999.9999999999,
              -100000.0,
              -99999.99999999999,
              -99999.5,
              -99999.0,
              -9999.999999999998,
              -10000.0,
              -1.0,
              -0.9999999999999999,
              -0.5,
              -0.1,
              -0.0001,
              -9.999999999999999e-5,
              -1e-5,
              -1e-6,
              -1e-20,
              -1e-100,
              -5e-324,
              -2.2250738585072014e-308,
              -2.2250738585072009e-308,
              0.0,
              5e-324,
              2.2250738585072009e-308,
              2.2250738585072014e-308,
              1e-308,
              1e-100,
              1e-20,
              1e-6,
              1e-5,
              1.0000000000000002e-5,
              9.999999999999999e-5,
              0.0001,
              0.00010000000000000002,
              0.00012,
              0.001,
              0.01,
              0.1,
              0.3333333333333333,
              0.5,
              0.6666666666666667,
              0.9999999999999999,
              1.0,
              1.0000000000000002,
              1.5,
              2.0,
              9.999999999999998,
              10.0,
              10.000000000000002,
              99.99999999999999,
              100.0,
              999.9999999999999,
              1000.0,
              9999.999999999998,
              10000.0,
              99999.0,
              99999.49999999999,
              99999.5,
              99999.99999999999,
              100000.0,
              100000.00000000001,
              120000.0,
              130000.0,
              999999.0,
              999999.9999999999,
              1000000.0,
              1000000.0000000001,
              1200000.0,
              9999999.999999998,
              10000000.0,
              12000000.0,
              999999999999999.9,
              1000000000000000.0,
              1e16,
              1.0000000000000002e16,
              9999999999999999.0,
              1e17,
              1e18,
              1e19,
              1e20,
              1e21,
              1e100,
              1e308,
              1.7976931348623157e308,
          };
          for (const double value : doubles) {
            check_shortest_number(value);
            const std::string text = reflect::json::stringify(value);
            std::string reused = "stale-output";
            reflect::json::stringify_to(reused, value);
            check_eq(reused, text);
            auto parsed = reflect::json::parse(text);
            check(parsed.has_value(), "double transition output parses");
            if (parsed) {
              check_eq(reflect::json::stringify(*parsed), text);
            }
          }
          const float floats[] = {
              -3.4028235e38F,
              -1e20F,
              -1e10F,
              -1e7F,
              -1200000.0F,
              -999999.0F,
              -100000.0F,
              -99999.99F,
              -10000.0F,
              -1000.0F,
              -100.0F,
              -10.0F,
              -1.0F,
              -0.5F,
              -0.1F,
              -0.0001F,
              -1e-5F,
              -1e-10F,
              -1e-38F,
              -1e-45F,
              0.0F,
              1e-45F,
              1e-38F,
              1e-10F,
              1e-5F,
              9.999999e-5F,
              0.0001F,
              0.001F,
              0.01F,
              0.1F,
              0.33333334F,
              0.5F,
              0.99999994F,
              1.0F,
              1.5F,
              9.999999F,
              10.0F,
              99.99999F,
              100.0F,
              999.9999F,
              1000.0F,
              9999.999F,
              10000.0F,
              99999.99F,
              100000.0F,
              120000.0F,
              1200000.0F,
              9999999.0F,
              10000000.0F,
              12000000.0F,
              16777215.0F,
              16777216.0F,
              16777218.0F,
              1e20F,
              3.4028235e38F,
          };
          for (const float value : floats) {
            check_shortest_number(value);
            const std::string text = reflect::json::stringify(value);
            std::string reused = "stale-output";
            reflect::json::stringify_to(reused, value);
            check_eq(reused, text);
            auto parsed = reflect::json::parse(text);
            check(parsed.has_value(), "float transition output parses");
            if (parsed) {
              check_eq(reflect::json::stringify(*parsed), text);
            }
          }
          for (int exponent = -320; exponent <= 308; exponent += 7) {
            const double power = std::pow(10.0, static_cast<double>(exponent));
            check_shortest_number(power);
            check_shortest_number(-power);
            check_shortest_number(std::nextafter(power, 0.0));
            check_shortest_number(std::nextafter(power,
                                                 std::numeric_limits<double>::max()));
          }
          for (int exponent = -45; exponent <= 38; exponent += 3) {
            const float power =
                static_cast<float>(std::pow(10.0, static_cast<double>(exponent)));
            check_shortest_number(power);
            check_shortest_number(-power);
            check_shortest_number(std::nextafter(power, 0.0F));
            check_shortest_number(
                std::nextafter(power, std::numeric_limits<float>::max()));
          }
        }};

// @test serializer.pretty.sorted_arena_boundaries
[[maybe_unused]] static const registrar
    test_serializer_pretty_sorted_arena_boundaries{
        "serializer.pretty.sorted_arena_boundaries", [] {
          for (const std::size_t member_count : {std::size_t{1}, std::size_t{15},
                                                 std::size_t{16},
                                                 std::size_t{17},
                                                 std::size_t{32},
                                                 std::size_t{64}}) {
            builder b;
            std::vector<builder::object_entry> entries;
            entries.reserve(member_count);
            std::vector<std::string> keys;
            keys.reserve(member_count);
            for (std::size_t i = 0; i < member_count; ++i) {
              const std::size_t mixed =
                  ((i * 7U) + 5U) % member_count;
              std::string key = "k";
              key += std::to_string(mixed);
              key += "_";
              key.append(mixed % 5U + 1U, 'x');
              keys.push_back(key);
              const std::uint32_t value_id =
                  b.make_string("v" + std::to_string(mixed));
              entries.push_back(builder::object_entry{keys.back(), value_id});
            }
            const std::uint32_t object_id = b.make_object(std::move(entries));
            const document doc = b.finish(object_id);
            reflect::json::write_options options;
            options.pretty = true;
            options.sort_keys = true;
            options.trailing_newline = true;
            const std::string text = reflect::json::stringify(doc, options);
            std::vector<std::string> sorted_keys = keys;
            std::sort(sorted_keys.begin(), sorted_keys.end());
            std::size_t search_from = 0;
            for (const std::string& key : sorted_keys) {
              const std::size_t position = text.find(key, search_from);
              check(position != std::string::npos,
                    "sorted key must appear in output");
              if (position != std::string::npos) {
                search_from = position + key.size();
              }
            }
            auto parsed = reflect::json::parse(text);
            check(parsed.has_value(), "sorted arena output parses");
            if (parsed) {
              check_eq(reflect::json::stringify(*parsed, options), text);
              check_eq(parsed->root().size(), member_count);
            }
            std::string reused(1, 'z');
            reflect::json::stringify_to(reused, doc, options);
            check_eq(reused, text);
          }
        }};

// @test serializer.string.clean_length_boundaries
[[maybe_unused]] static const registrar
    test_serializer_string_clean_length_boundaries{
        "serializer.string.clean_length_boundaries", [] {
          const std::size_t lengths[] = {
              0U, 1U, 2U, 3U, 4U, 7U, 8U, 9U, 10U, 15U, 16U, 17U,
              31U, 32U, 33U, 62U, 63U, 64U, 65U, 66U, 95U, 96U,
              97U, 126U, 127U, 128U, 129U, 255U, 256U, 257U,
          };
          for (const std::size_t length : lengths) {
            std::string plain(length, 'a');
            const document plain_doc = make_string_document(plain);
            const std::string expected = reference_escape(plain, false);
            check_eq(reflect::json::stringify(plain_doc), expected);
            check_eq(reflect::json::stringify(plain_doc.root()), expected);
            reflect::json::write_options ascii;
            ascii.escape_non_ascii = true;
            check_eq(reflect::json::stringify(plain_doc, ascii), expected);
            std::string reused;
            reflect::json::stringify_to(reused, plain_doc);
            check_eq(reused, expected);
            if (length > 0) {
              std::string escaped = plain;
              escaped[0] = '"';
              escaped[length - 1U] = '\\';
              if (length > 2U) {
                escaped[length / 2U] = '\n';
              }
              const document escaped_doc = make_string_document(escaped);
              const std::string escaped_plain =
                  reference_escape(escaped, false);
              const std::string escaped_ascii =
                  reference_escape(escaped, true);
              check_eq(reflect::json::stringify(escaped_doc), escaped_plain);
              check_eq(reflect::json::stringify(escaped_doc, ascii),
                       escaped_ascii);
              std::string escaped_out;
              reflect::json::stringify_to(escaped_out, escaped_doc, ascii);
              check_eq(escaped_out, escaped_ascii);
              check_eq(reflect::json::stringify(parse_ok(escaped_plain)),
                       escaped_plain);
            }
          }
        }};

// @test serializer.pretty.indent_limit
[[maybe_unused]] static const registrar test_serializer_pretty_indent_limit{
    "serializer.pretty.indent_limit", [] {
      const document doc = parse_ok("[1,2]");
      reflect::json::write_options options;
      options.pretty = true;
      options.indent = reflect::json::max_pretty_indent;
      const std::string pad(reflect::json::max_pretty_indent, ' ');
      check_eq(reflect::json::stringify(doc, options),
               "[\n" + pad + "1,\n" + pad + "2\n]");
      check_eq(reflect::json::stringify(doc.root(), options),
               "[\n" + pad + "1,\n" + pad + "2\n]");

      options.indent = reflect::json::max_pretty_indent + 1U;
      bool rejected = false;
      try {
        (void)reflect::json::stringify(doc, options);
      } catch (const std::invalid_argument& error) {
        rejected =
            std::string_view{error.what()} ==
            "write_options::indent exceeds maximum supported value";
      }
      check(rejected, "stringify rejects indent above maximum");

      options.indent = std::numeric_limits<std::size_t>::max();
      rejected = false;
      try {
        (void)reflect::json::stringify(doc.root(), options);
      } catch (const std::invalid_argument&) {
        rejected = true;
      }
      check(rejected, "stringify rejects size_t-max indent");

      std::string out = "preserved";
      rejected = false;
      try {
        reflect::json::stringify_to(out, doc, options);
      } catch (const std::invalid_argument&) {
        rejected = true;
      }
      check(rejected, "stringify_to rejects oversized indent");
      check_eq(out, std::string{"preserved"});

      options.pretty = false;
      check_eq(reflect::json::stringify(doc, options), "[1,2]");
    }};

struct serializer_typed_indent_payload {
  int value = 0;
  std::string name;
};

auto reflect_fields(const serializer_typed_indent_payload&) {
  return std::tuple{
      field{"value", &serializer_typed_indent_payload::value},
      field{"name", &serializer_typed_indent_payload::name},
  };
}

// @test serializer.typed.pretty_indent_limit
[[maybe_unused]] static const registrar
    test_serializer_typed_pretty_indent_limit{
        "serializer.typed.pretty_indent_limit", [] {
          reflect::json::write_options max_options;
          max_options.pretty = true;
          max_options.indent = reflect::json::max_pretty_indent;
          const std::string pad(reflect::json::max_pretty_indent, ' ');

          const int scalar = 7;
          const std::string text = "alias";
          const std::string non_ascii = "\xC3\xA9";
          const std::vector<int> vector_value{1, 2};
          const std::map<std::string, int> map_value{{"k", 1}};
          const std::unordered_map<std::string, int> unordered_value{{"k", 1}};
          const serializer_typed_indent_payload reflected{3, "x"};

          const std::string expected_vector =
              "[\n" + pad + "1,\n" + pad + "2\n]";
          const std::string expected_map = "{\n" + pad + "\"k\": 1\n}";
          const std::string expected_reflected =
              "{\n" + pad + "\"value\": 3,\n" + pad +
              "\"name\": \"x\"\n}";
          check_eq(reflect::json::stringify(scalar, max_options), "7");
          check_eq(reflect::json::stringify(text, max_options),
                   "\"alias\"");
          check_eq(reflect::json::stringify(vector_value, max_options),
                   expected_vector);
          check_eq(reflect::json::stringify(map_value, max_options),
                   expected_map);
          check_eq(reflect::json::stringify(unordered_value, max_options),
                   expected_map);
          check_eq(reflect::json::stringify(reflected, max_options),
                   expected_reflected);
          std::string max_out = "stale";
          reflect::json::stringify_to(max_out, vector_value, max_options);
          check_eq(max_out, expected_vector);
          max_out = "stale";
          reflect::json::stringify_to(max_out, reflected, max_options);
          check_eq(max_out, expected_reflected);

          reflect::json::write_options ascii_options = max_options;
          ascii_options.escape_non_ascii = true;
          ascii_options.trailing_newline = true;
          check_eq(reflect::json::stringify(non_ascii, ascii_options),
                   "\"\\u00e9\"\n");
          std::string ascii_out = "stale";
          reflect::json::stringify_to(ascii_out, non_ascii, ascii_options);
          check_eq(ascii_out, "\"\\u00e9\"\n");

          const std::size_t rejected_indents[] = {
              reflect::json::max_pretty_indent + 1U,
              std::numeric_limits<std::size_t>::max() / 2U,
              std::numeric_limits<std::size_t>::max() - 1U,
              std::numeric_limits<std::size_t>::max(),
          };
          const auto expect_rejected =
              [](const auto& value,
                 const reflect::json::write_options& options) {
                bool rejected = false;
                try {
                  (void)reflect::json::stringify(value, options);
                } catch (const std::invalid_argument& error) {
                  rejected =
                      std::string_view{error.what()} ==
                      "write_options::indent exceeds maximum supported value";
                }
                check(rejected,
                      "typed stringify rejects oversized pretty indent");
                std::string out = "preserved";
                rejected = false;
                try {
                  reflect::json::stringify_to(out, value, options);
                } catch (const std::invalid_argument& error) {
                  rejected =
                      std::string_view{error.what()} ==
                      "write_options::indent exceeds maximum supported value";
                }
                check(rejected,
                      "typed stringify_to rejects oversized pretty indent");
                check_eq(out, std::string{"preserved"});
              };
          const auto check_value = [&](const auto& value) {
            for (const std::size_t indent : rejected_indents) {
              reflect::json::write_options options;
              options.pretty = true;
              options.indent = indent;
              expect_rejected(value, options);
              options.escape_non_ascii = true;
              options.trailing_newline = true;
              expect_rejected(value, options);
              options.sort_keys = true;
              expect_rejected(value, options);
            }
          };
          check_value(scalar);
          check_value(text);
          check_value(vector_value);
          check_value(map_value);
          check_value(unordered_value);
          check_value(reflected);

          reflect::json::write_options invalid;
          invalid.pretty = true;
          invalid.indent = reflect::json::max_pretty_indent + 1U;
          std::string aliased = "preserved";
          bool rejected = false;
          try {
            reflect::json::stringify_to(aliased, aliased, invalid);
          } catch (const std::invalid_argument& error) {
            rejected =
                std::string_view{error.what()} ==
                "write_options::indent exceeds maximum supported value";
          }
          check(rejected, "aliased stringify_to rejects oversized indent");
          check_eq(aliased, std::string{"preserved"});

          reflect::json::write_options ignored_indent;
          ignored_indent.indent = std::numeric_limits<std::size_t>::max();
          ignored_indent.trailing_newline = true;
          check_eq(reflect::json::stringify(vector_value, ignored_indent),
                   "[1,2]\n");
          std::string ignored_out = "stale";
          reflect::json::stringify_to(ignored_out, vector_value,
                                      ignored_indent);
          check_eq(ignored_out, "[1,2]\n");
        }};

// @test serializer.validate_write_options
[[maybe_unused]] static const registrar test_serializer_validate_write_options{
    "serializer.validate_write_options", [] {
      using reflect::json::write_options;
      const auto expect_valid = [](const write_options& options,
                                   const char* what) {
        const auto validation =
            reflect::json::validate_write_options(options);
        check(validation.has_value(), what);
      };
      expect_valid(write_options{}, "default options are valid");
      write_options compact_huge;
      compact_huge.indent = std::numeric_limits<std::size_t>::max();
      expect_valid(compact_huge, "indent is ignored when pretty is false");
      write_options max_pretty;
      max_pretty.pretty = true;
      max_pretty.indent = reflect::json::max_pretty_indent;
      expect_valid(max_pretty, "max pretty indent is valid");
      write_options zero_pretty;
      zero_pretty.pretty = true;
      zero_pretty.indent = 0;
      expect_valid(zero_pretty, "zero pretty indent is valid");

      const std::size_t rejected_indents[] = {
          reflect::json::max_pretty_indent + 1U,
          std::numeric_limits<std::size_t>::max(),
      };
      for (const std::size_t indent : rejected_indents) {
        write_options options;
        options.pretty = true;
        options.indent = indent;
        const auto validation =
            reflect::json::validate_write_options(options);
        check(!validation.has_value(),
              "oversized pretty indent is rejected");
        if (validation) {
          continue;
        }
        const auto& expected = validation.error();
        check_eq(expected.code, reflect::engine::error_code::out_of_range);
        check_eq(
            expected.message,
            std::string{"write_options::indent exceeds maximum supported value"});
        check_eq(expected.offset, std::size_t{0});
        check_eq(expected.line, std::uint32_t{0});
        check_eq(expected.column, std::uint32_t{0});
        check(expected.path.empty(), "validation error has empty path");
        check(!expected.has_location(), "validation error is unlocated");

        const auto fallible = reflect::json::try_stringify(
            std::string_view{"x"}, options);
        check(!fallible.has_value(),
              "try_stringify rejects oversized pretty indent");
        if (!fallible) {
          check_eq(fallible.error().code, expected.code);
          check_eq(fallible.error().message, expected.message);
          check_eq(fallible.error().offset, expected.offset);
          check_eq(fallible.error().line, expected.line);
          check_eq(fallible.error().column, expected.column);
          check_eq(fallible.error().path, expected.path);
        }

        reflect::json::clean::pretty_options clean_options;
        clean_options.indent = indent;
        const auto cleaned =
            reflect::json::clean::pretty("[1]", clean_options);
        check(!cleaned.has_value(),
              "clean::pretty rejects oversized indent");
        if (!cleaned) {
          check_eq(cleaned.error().code, expected.code);
          check_eq(cleaned.error().offset, std::size_t{0});
          check_eq(cleaned.error().line, std::uint32_t{0});
          check_eq(cleaned.error().column, std::uint32_t{0});
          check_eq(cleaned.error().message,
                   std::string{"indent exceeds maximum supported value"});
        }
      }
    }};

}  // namespace
