#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

import reflect;
import reflect.engine;
import reflect.test.harness;

using reflect::engine::builder;
using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::value;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

std::uint64_t double_bits(double value) {
  return std::bit_cast<std::uint64_t>(value);
}

document parse_ok(std::string_view input,
                  const reflect::engine::format::parse_options& options = {},
                  std::string_view what = "parse") {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_parse_error(std::string_view input, std::size_t offset,
                        error_code code, std::string_view message,
                        std::string_view what,
                        const reflect::engine::format::parse_options&
                            options = {}) {
  auto parsed = reflect::json::parse(input, options);
  if (parsed) {
    fail(std::string{what} + " unexpectedly parsed");
  }
  const auto& error = parsed.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail(std::string{what} + " wrong error: got offset " +
         std::to_string(error.offset) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " message " + reflect::test::quote(error.message) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         reflect::test::quote(message));
  }
}

// @test perf_dom.builder.direct_ranges
[[maybe_unused]] static const registrar test_perf_dom_builder_direct{
    "perf_dom.builder.direct_ranges", [] {
      const std::string source = "{\"alpha\":123,\"beta\":true}";
      builder b;
      b.reserve(16, source.size() + 32, 8, 8);
      const std::uint32_t base = b.bind_source(source);
      check_eq(base, std::uint32_t{0});
      const std::uint32_t text = b.append_text(",tail");
      check_eq(b.text_view(text, 5), std::string_view{",tail"});
      const std::uint32_t number = b.make_int64(123);
      const std::uint32_t boolean = b.make_bool(true);
      const std::size_t mark = b.member_mark();
      b.push_member_range(2, 5, number);      // "alpha"
      b.push_member_range(14, 4, boolean);    // "beta"
      check_eq(b.member_count(), std::size_t{2});
      check_eq(b.member_key(0), std::string_view{"alpha"});
      check_eq(b.member_key_offset(1), std::uint32_t{14});
      check_eq(b.member_key_length(1), std::uint32_t{4});
      check_eq(b.member_value_index(0), number);
      const std::uint32_t replacement = b.make_int64(456);
      b.set_member_value_index(0, replacement);
      check_eq(b.member_value_index(0), replacement);
      const std::uint32_t object = b.make_object_since(mark);
      const std::size_t amark = b.element_mark();
      b.push_element(object);
      b.push_element(number);
      check_eq(b.element_at(amark), object);
      const std::uint32_t array = b.make_array_since(amark);
      const document doc = b.finish(array);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[0]["alpha"].as_int64(), std::int64_t{456});
      check_eq(doc.root()[0]["beta"].as_bool(), true);
      check_eq(doc.root()[1].as_int64(), std::int64_t{123});
      check_eq(doc.root()[0]["alpha"].as_string(), std::string_view{});
    }};

// @test perf_dom.builder.truncate_members
[[maybe_unused]] static const registrar test_perf_dom_builder_truncate{
    "perf_dom.builder.truncate_members", [] {
      builder b;
      const std::uint32_t text = b.append_text("discarded");
      const std::uint32_t first = b.make_int64(1);
      const std::uint32_t second = b.make_int64(2);
      const std::size_t mark = b.member_mark();
      b.push_member_range(text, 9, first);
      b.push_member_range(text, 9, second);
      check_eq(b.member_count(), mark + 2);
      b.truncate_members(mark);
      check_eq(b.member_count(), mark);
      b.truncate_members(mark + 16);
      check_eq(b.member_count(), mark);
      const std::uint32_t kept = b.make_int64(3);
      b.push_member_range(text, 7, kept);
      const std::uint32_t object = b.make_object_since(mark);
      const document doc = b.finish(object);
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root().key_at(0), std::string_view{"discard"});
      check_eq(doc.root()["discard"].as_int64(), std::int64_t{3});
    }};

// @test perf_dom.builder.scalar_array_direct_members
[[maybe_unused]] static const registrar test_perf_dom_builder_scalar_array_direct{
    "perf_dom.builder.scalar_array_direct_members", [] {
      builder b;
      const std::uint32_t key_a = b.append_text("a");
      const std::uint32_t key_tags = b.append_text("tags");
      const std::uint32_t key_b = b.append_text("b");
      const std::uint32_t one = b.make_int64(1);
      const std::uint32_t two = b.make_int64(2);
      const std::uint32_t alpha = b.make_string("alpha");
      const std::uint32_t beta = b.make_string("beta");
      const std::size_t mark = b.member_mark();
      b.push_member_range(key_a, 1, one);
      check_eq(b.member_count(), mark + 1);
      const std::size_t elements = b.element_mark();
      b.push_element(alpha);
      b.push_element(beta);
      const std::uint32_t array = b.make_array_since(elements);
      // Scalar array contents append elements, never object member entries.
      check_eq(b.member_count(), mark + 1);
      b.push_member_range(key_tags, 4, array);
      b.push_member_range(key_b, 1, two);
      const std::uint32_t object = b.make_object_since(mark);
      const document doc = b.finish(object);
      check_eq(doc.root().size(), std::size_t{3});
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(1), std::string_view{"tags"});
      check_eq(doc.root().key_at(2), std::string_view{"b"});
      check_eq(doc.root()["tags"][1].as_string(), std::string_view{"beta"});
      check_eq(doc.root()["b"].as_int64(), std::int64_t{2});
    }};

// @test perf_dom.builder.object_member_rollback_order
[[maybe_unused]] static const registrar test_perf_dom_builder_object_rollback_order{
    "perf_dom.builder.object_member_rollback_order", [] {
      builder b;
      const std::uint32_t key_a = b.append_text("a");
      const std::uint32_t key_b = b.append_text("b");
      const std::uint32_t key_c = b.append_text("c");
      const std::uint32_t one = b.make_int64(1);
      const std::uint32_t two = b.make_int64(2);
      const std::size_t mark = b.member_mark();
      b.push_member_range(key_a, 1, one);
      const builder::range_entry direct{b.member_key_offset(mark),
                                        b.member_key_length(mark),
                                        b.member_value_index(mark)};
      b.truncate_members(mark);
      const std::size_t nested_mark = b.member_mark();
      b.push_member_range(key_c, 1, two);
      const std::uint32_t inner = b.make_object_since(nested_mark);
      const builder::range_entry staged[] = {
          direct, {key_b, 1, inner}};
      const std::uint32_t outer = b.make_object_from_ranges(staged, 2);
      // Staging the direct member before the nested object leaves only the
      // three live entries: b.c, a, and b.
      check_eq(b.member_count() - mark, std::size_t{3});
      const document doc = b.finish(outer);
      check_eq(reflect::json::stringify(doc),
               std::string{R"({"a":1,"b":{"c":2}})"});
    }};

// @test perf_dom.builder.range_entries_and_text_copy
[[maybe_unused]] static const registrar test_perf_dom_builder_ranges{
    "perf_dom.builder.range_entries_and_text_copy", [] {
      builder b;
      const std::uint32_t stored = b.append_text("stored-key");
      const std::uint32_t value = b.make_string("value");
      const std::uint32_t str = b.make_string_range(stored, 10);
      const builder::range_entry entries[] = {
          {stored, 10, value}, {stored, 10, str}};
      std::size_t mark = b.member_mark();
      const std::uint32_t object = b.make_object_from_ranges(entries, 1);
      const builder::range_entry one[] = {
          {stored, 10, object}};
      const std::uint32_t outer = b.make_object_from_ranges(one, 1);
      check_eq(b.member_count() - mark, std::size_t{2});
      const document doc = b.finish(outer);
      check_eq(doc.root().size(), std::size_t{1});
      check_eq(doc.root()["stored-key"].size(), std::size_t{1});
      check_eq(doc.root()["stored-key"]["stored-key"].as_string(),
               std::string_view{"value"});
    }};

// @test perf_dom.parser.zero_copy_lifetime
[[maybe_unused]] static const registrar test_perf_dom_zero_copy_lifetime{
    "perf_dom.parser.zero_copy_lifetime", [] {
      document doc;
      {
        std::string input =
            "{\"plain\":\"hello world\",\"escaped\":\"a\\nb\","
            "\"unicode\":\"caf\xC3\xA9\",\"\\u006b\":\"v\"}";
        doc = parse_ok(input, {}, "zero-copy parse");
        input.assign(input.size(), 'X');
        input.shrink_to_fit();
      }
      document moved{std::move(doc)};
      doc = std::move(moved);
      check_eq(doc.root()["plain"].as_string(),
               std::string_view{"hello world"});
      check_eq(doc.root()["escaped"].as_string(),
               std::string_view{"a\nb"});
      check_eq(doc.root()["unicode"].as_string(),
               std::string_view{"caf\xC3\xA9"});
      check_eq(doc.root()["k"].as_string(), std::string_view{"v"});
      check_eq(doc.root().key_at(0), std::string_view{"plain"});
      check_eq(doc.root().key_at(3), std::string_view{"k"});
      check(doc.root()["plain"].as_string().data() != nullptr,
            "plain string points into owned storage");
    }};

// @test perf_dom.parser.nested_hybrid_layout
[[maybe_unused]] static const registrar test_perf_dom_nested_hybrid{
    "perf_dom.parser.nested_hybrid_layout", [] {
      const document doc = parse_ok(
          "[1,[2,3],{\"a\":[4,{\"b\":5}]},[6],[]]", {}, "nested");
      const value root = doc.root();
      check_eq(root.size(), std::size_t{5});
      check_eq(root[0].as_int64(), std::int64_t{1});
      check_eq(root[1].size(), std::size_t{2});
      check_eq(root[1][0].as_int64(), std::int64_t{2});
      check_eq(root[1][1].as_int64(), std::int64_t{3});
      check_eq(root[2]["a"].size(), std::size_t{2});
      check_eq(root[2]["a"][0].as_int64(), std::int64_t{4});
      check_eq(root[2]["a"][1]["b"].as_int64(), std::int64_t{5});
      check_eq(root[3].size(), std::size_t{1});
      check_eq(root[3][0].as_int64(), std::int64_t{6});
      check_eq(root[4].size(), std::size_t{0});

      const document deep = parse_ok(
          "{\"x\":{\"h\":{\"a\":1,\"b\":2},\"i\":3},\"y\":[1,2],\"z\":4}",
          {}, "deep");
      check_eq(deep.root()["x"]["h"]["a"].as_int64(), std::int64_t{1});
      check_eq(deep.root()["x"]["h"]["b"].as_int64(), std::int64_t{2});
      check_eq(deep.root()["x"]["i"].as_int64(), std::int64_t{3});
      check_eq(deep.root()["y"].size(), std::size_t{2});
      check_eq(deep.root()["y"][1].as_int64(), std::int64_t{2});
      check_eq(deep.root()["z"].as_int64(), std::int64_t{4});
    }};

// @test perf_dom.parser.duplicates_hybrid
[[maybe_unused]] static const registrar test_perf_dom_duplicates_hybrid{
    "perf_dom.parser.duplicates_hybrid", [] {
      using reflect::engine::format::duplicate_keys;
      auto options = [](duplicate_keys policy) {
        reflect::engine::format::parse_options opts;
        opts.duplicates = policy;
        return opts;
      };
      const std::string input =
          "{\"k\":1,\"d\":2,\"k\":{\"nested\":3}}";
      const document last =
          parse_ok(input, options(duplicate_keys::last_wins), "last_wins");
      check_eq(last.root()["k"]["nested"].as_int64(),
               std::int64_t{3});
      check_eq(last.root()["k"].size(), std::size_t{1});
      check_eq(last.root()["d"].as_int64(), std::int64_t{2});
      check_eq(last.root().key_at(0), std::string_view{"k"});

      const document first =
          parse_ok(input, options(duplicate_keys::first_wins), "first_wins");
      check_eq(first.root()["k"].as_int64(), std::int64_t{1});
      check_eq(first.root()["d"].as_int64(), std::int64_t{2});

      expect_parse_error(input, 13, error_code::duplicate_key,
                         "duplicate object key", "reject nested duplicate",
                         options(duplicate_keys::reject));

      const std::string escaped = "{\"\\u0061\":1,\"a\":2}";
      const document esc_last =
          parse_ok(escaped, options(duplicate_keys::last_wins),
                   "escaped last");
      check_eq(esc_last.root().size(), std::size_t{1});
      check_eq(esc_last.root()["a"].as_int64(), std::int64_t{2});
      const document esc_first =
          parse_ok(escaped, options(duplicate_keys::first_wins),
                   "escaped first");
      check_eq(esc_first.root()["a"].as_int64(), std::int64_t{1});
      expect_parse_error(escaped, 12, error_code::duplicate_key,
                         "duplicate object key",
                         "escaped reject",
                         options(duplicate_keys::reject));
    }};

// @test perf_dom.parser.literal_key_lookup_escaped_utf8
[[maybe_unused]] static const registrar test_perf_dom_literal_key_escaped{
    "perf_dom.parser.literal_key_lookup_escaped_utf8", [] {
      const std::string input =
          R"({"plain":1,"\u006bey":2,"caf\u00e9":3,"\u20ac":4,"":5,"a\u0000b":6,"dup":7,"pad":8,"dup":9})";
      const document doc = parse_ok(input, {}, "escaped key input");
      const value root = doc.root();
      check_eq(root.size(), std::size_t{8});
      check_eq(root["plain"].as_int64(), std::int64_t{1});
      check_eq(root["key"].as_int64(), std::int64_t{2});
      check_eq(root["caf\xC3\xA9"].as_int64(), std::int64_t{3});
      check_eq(root["\xE2\x82\xAC"].as_int64(), std::int64_t{4});
      check_eq(root[""].as_int64(), std::int64_t{5});
      check_eq(root["a\0b"].as_int64(), std::int64_t{6});
      check_eq(root["dup"].as_int64(), std::int64_t{9});
      check_eq(root["pad"].as_int64(), std::int64_t{8});
      check_eq(root[std::string_view{"key"}].as_int64(), std::int64_t{2});
      check_eq(root[std::string_view{"caf\xC3\xA9"}].as_int64(),
               std::int64_t{3});
      check_eq(root[std::string_view{"a\0b", 3}].as_int64(),
               std::int64_t{6});
      const std::optional<value> found = root.find("key");
      check(found.has_value() && found->as_int64() == 2, "escaped key find");
      check(root["absent"].valid(),
            "missing literal key on object returns stored null");
      check(root["absent"].is_null(), "missing literal key is null");
      check(!root.contains("absent"), "missing literal key absent");
      check_eq(doc["plain"].as_int64(), std::int64_t{1});
      check_eq(doc["key"].as_int64(), std::int64_t{2});
      check_eq(doc["caf\xC3\xA9"].as_int64(), std::int64_t{3});
      check_eq(doc["\xE2\x82\xAC"].as_int64(), std::int64_t{4});
      check_eq(doc["a\0b"].as_int64(), std::int64_t{6});
      for (int round = 0; round < 25; ++round) {
        check_eq(doc.root()["key"].as_int64(), std::int64_t{2});
        check_eq(doc.root()[std::string_view{"caf\xC3\xA9"}].as_int64(),
                 std::int64_t{3});
        check_eq(doc.root()["a\0b"].as_int64(), std::int64_t{6});
        check_eq(doc.root()[""].as_int64(), std::int64_t{5});
      }

      using reflect::engine::format::duplicate_keys;
      reflect::engine::format::parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      const document first =
          parse_ok(input, first_options, "escaped key first wins");
      check_eq(first.root()["dup"].as_int64(), std::int64_t{7});
      check_eq(first.root().size(), std::size_t{8});
      check_eq(first.root()["key"].as_int64(), std::int64_t{2});
    }};

// @test perf_dom.parser.wide_literal_key_lookup
[[maybe_unused]] static const registrar test_perf_dom_wide_literal_key{
    "perf_dom.parser.wide_literal_key_lookup", [] {
      std::string input = "{";
      for (int i = 0; i < 80; ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += "\"pad_";
        input += std::to_string(i);
        input += "\":";
        input += std::to_string(i);
      }
      input += R"(,"target":4242,"a":1,"ab":2,"abc":3,"same_len_a":4,"same_len_b":5,"":6})";
      const document doc = parse_ok(input, {}, "wide literal input");
      const value root = doc.root();
      check_eq(root.size(), std::size_t{87});
      check_eq(root["pad_0"].as_int64(), std::int64_t{0});
      check_eq(root["pad_79"].as_int64(), std::int64_t{79});
      check_eq(root["target"].as_int64(), std::int64_t{4242});
      check_eq(root["a"].as_int64(), std::int64_t{1});
      check_eq(root["ab"].as_int64(), std::int64_t{2});
      check_eq(root["abc"].as_int64(), std::int64_t{3});
      check_eq(root["same_len_a"].as_int64(), std::int64_t{4});
      check_eq(root["same_len_b"].as_int64(), std::int64_t{5});
      check_eq(root[""].as_int64(), std::int64_t{6});
      check(root["missing"].valid(), "wide missing literal returns stored null");
      check(root["missing"].is_null(), "wide missing literal is null");
      check(!root.contains("missing"), "wide missing literal absent");
      check_eq(doc["target"].as_int64(), std::int64_t{4242});
      for (int round = 0; round < 25; ++round) {
        check_eq(root["target"].as_int64(), std::int64_t{4242});
        check_eq(root[std::string_view{"same_len_b"}].as_int64(),
                 std::int64_t{5});
        check_eq(root["pad_33"].as_int64(), std::int64_t{33});
      }
    }};

// @test perf_dom.parser.whitespace_fast_path
[[maybe_unused]] static const registrar test_perf_dom_whitespace{
    "perf_dom.parser.whitespace_fast_path", [] {
      const document doc = parse_ok(
          " \t\r\n { \"a\" : [ 1 , 2.5 , true , null ] ,"
          "\n\"b\" : { \"c\" : false } } \r\n",
          {}, "whitespace");
      check_eq(doc.root()["a"].size(), std::size_t{4});
      check_eq(doc.root()["a"][0].as_int64(), std::int64_t{1});
      check_eq(doc.root()["a"][1].as_double(), 2.5);
      check_eq(doc.root()["a"][2].as_bool(), true);
      check_eq(doc.root()["a"][3].is_null(), true);
      check_eq(doc.root()["b"]["c"].as_bool(), false);
      expect_parse_error(" \n x", 3, error_code::syntax, "expected value",
                         "whitespace error offset");
      expect_parse_error("[ 1 , ]", 6, error_code::syntax, "expected value",
                         "trailing comma offset");
      const document long_ws = parse_ok(
          std::string(40, ' ') + "[1]" + std::string(40, '\t'),
          {}, "long whitespace");
      check_eq(long_ws.root().size(), std::size_t{1});
    }};

// @test perf_dom.number.fast_path_edges
[[maybe_unused]] static const registrar test_perf_dom_number_edges{
    "perf_dom.number.fast_path_edges", [] {
      const std::string_view cases[] = {
          "0.0",       "-0.0",      "0.50",      "12.34",
          "1.25e+10",  "-6.02e-23", "1e-22",     "1e22",
          "1e23",      "1e-23",     "1e-27",     "1e27",
          "1e-28",     "1e28",      "0.00125",   "123456.789",
          "9007199254740992.0", "9007199254740993.0",
          "1.234567890123456e15", "0.000000000000000000001",
          "0.00000000000000000000000001", "1.7976931348623157e308",
          "2.2250738585072014e-308", "4.9406564584124654e-324",
          "1.0000000000000000000", "100000000000000000000.0",
          "12345678901234567890.5", "-12345678901234567890.5"};
      for (const std::string_view text : cases) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            text.data(), text.data() + text.size(), expected,
            std::chars_format::general);
        auto parsed = reflect::json::parse(text);
        if (ec == std::errc{} && ptr == text.data() + text.size() &&
            std::isfinite(expected)) {
          if (!parsed) {
            fail(std::string{"expected parse of "} + std::string{text} +
                 " but got " + reflect::test::describe(parsed.error()));
          }
          if (!parsed->root().is_double()) {
            fail(std::string{"expected floating for "} + std::string{text});
          }
          if (double_bits(parsed->root().as_double()) !=
              double_bits(expected)) {
            fail(std::string{"bit mismatch for "} + std::string{text});
          }
        } else {
          if (parsed) {
            fail(std::string{"expected range failure for "} +
                 std::string{text});
          }
          check_eq(parsed.error().offset, std::size_t{0});
          check_eq(parsed.error().code, error_code::number_out_of_range);
          check_eq(std::string_view{parsed.error().message},
                   std::string_view{"number out of range"});
        }
      }
    }};

// @test perf_dom.number.differential_random
[[maybe_unused]] static const registrar test_perf_dom_number_differential{
    "perf_dom.number.differential_random", [] {
      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      auto next = [&state]() {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        return state;
      };
      std::vector<std::string> cases;
      for (int round = 0; round < 4000; ++round) {
        std::string text;
        if ((next() & 1U) != 0U) {
          text.push_back('-');
        }
        const unsigned int_digits = 1U + static_cast<unsigned>(next() % 18U);
        text.push_back(static_cast<char>('1' + (next() % 9U)));
        for (unsigned i = 1; i < int_digits; ++i) {
          text.push_back(static_cast<char>('0' + (next() % 10U)));
        }
        if ((next() & 3U) != 0U) {
          text.push_back('.');
          const unsigned frac_digits =
              1U + static_cast<unsigned>(next() % 22U);
          for (unsigned i = 0; i < frac_digits; ++i) {
            text.push_back(static_cast<char>('0' + (next() % 10U)));
          }
        }
        if ((next() & 1U) != 0U) {
          text.push_back(((next() & 1U) != 0U) ? 'e' : 'E');
          const unsigned sign_choice = static_cast<unsigned>(next() % 3U);
          if (sign_choice == 1U) {
            text.push_back('+');
          } else if (sign_choice == 2U) {
            text.push_back('-');
          }
          const unsigned exponent =
              static_cast<unsigned>(next() % 220U);
          text += std::to_string(exponent);
        } else if (text.find('.') == std::string::npos) {
          text.push_back('.');
          text.push_back('5');
        }
        cases.push_back(std::move(text));
      }
      for (const std::string& text : cases) {
        double expected = 0.0;
        const auto [ptr, ec] = std::from_chars(
            text.data(), text.data() + text.size(), expected,
            std::chars_format::general);
        auto parsed = reflect::json::parse(text);
        const bool expected_ok = ec == std::errc{} &&
                                 ptr == text.data() + text.size() &&
                                 std::isfinite(expected);
        if (!expected_ok) {
          if (parsed) {
            fail("expected range failure for " + text);
          }
          if (parsed.error().code != error_code::number_out_of_range ||
              parsed.error().offset != 0) {
            fail("wrong range error for " + text);
          }
          continue;
        }
        if (!parsed) {
          fail("expected success for " + text + " got " +
               reflect::test::describe(parsed.error()));
        }
        if (!parsed->root().is_double()) {
          fail("expected floating for " + text);
        }
        if (double_bits(parsed->root().as_double()) !=
            double_bits(expected)) {
          fail("bit mismatch for " + text);
        }
      }
    }};

// @test perf_dom.parser.long_digits_and_errors
[[maybe_unused]] static const registrar test_perf_dom_long_digits{
    "perf_dom.parser.long_digits_and_errors", [] {
      const std::string long_fraction =
          "0." + std::string(100, '0') + "1e100";
      double expected = 0.0;
      const auto [ptr, ec] = std::from_chars(
          long_fraction.data(),
          long_fraction.data() + long_fraction.size(), expected,
          std::chars_format::general);
      check(ec == std::errc{} &&
                ptr == long_fraction.data() + long_fraction.size(),
            "reference from_chars long fraction");
      const document doc = parse_ok(long_fraction, {}, "long fraction");
      check_eq(double_bits(doc.root().as_double()),
               double_bits(expected));

      expect_parse_error("01", 1, error_code::invalid_number,
                         "leading zero in number", "leading zero");
      expect_parse_error("1.", 2, error_code::invalid_number,
                         "expected digit in fraction", "missing fraction");
      expect_parse_error("1e", 2, error_code::invalid_number,
                         "expected digit in exponent", "missing exponent");
      expect_parse_error("1e400", 0, error_code::number_out_of_range,
                         "number out of range", "overflow");
      expect_parse_error("1e-400", 0, error_code::number_out_of_range,
                         "number out of range", "underflow");
    }};

}  // namespace
