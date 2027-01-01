#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.test.harness;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.runtime;
#endif

using reflect::engine::builder;
using reflect::engine::document;
using reflect::engine::kind;
using reflect::engine::value;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string result;
  for (const unsigned char byte : values) {
    result.push_back(static_cast<char>(byte));
  }
  return result;
}

std::string_view view(std::string_view text) { return text; }

std::uint64_t mix_checksum(std::uint64_t hash,
                           std::uint64_t value) noexcept {
  hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6U) + (hash >> 2U);
  return hash;
}

std::uint64_t hash_bytes(std::uint64_t hash,
                         std::string_view bytes) noexcept {
  for (const char byte : bytes) {
    hash ^= static_cast<unsigned char>(byte);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::uint64_t hash_value_tree(const value& node, std::uint64_t hash) {
  hash = mix_checksum(hash, static_cast<std::uint64_t>(node.type()));
  switch (node.type()) {
    case kind::null_value:
      return hash;
    case kind::boolean:
      return mix_checksum(hash, node.as_bool() ? 1U : 0U);
    case kind::integer:
      return mix_checksum(hash, static_cast<std::uint64_t>(node.as_int64()));
    case kind::floating:
      return mix_checksum(
          hash, std::bit_cast<std::uint64_t>(node.as_double()));
    case kind::string:
      return hash_bytes(hash, node.as_string());
    case kind::array: {
      hash = mix_checksum(hash, node.size());
      for (std::size_t index = 0; index < node.size(); ++index) {
        hash = hash_value_tree(node[index], hash);
      }
      return hash;
    }
    case kind::object: {
      hash = mix_checksum(hash, node.size());
      for (std::size_t index = 0; index < node.size(); ++index) {
        hash = hash_bytes(hash, node.key_at(index));
        hash = hash_value_tree(node[index], hash);
      }
      return hash;
    }
  }
  return hash;
}

// @test engine.document.type_traits
[[maybe_unused]] static const registrar test_engine_document_type_traits{
    "engine.document.type_traits", [] {
      static_assert(!std::is_copy_constructible_v<document>);
      static_assert(!std::is_copy_assignable_v<document>);
      static_assert(std::is_nothrow_move_constructible_v<document>);
      static_assert(std::is_nothrow_move_assignable_v<document>);
      static_assert(std::is_default_constructible_v<document>);
      check(true, "document type traits");
    }};

// @test engine.document.default_root_null
[[maybe_unused]] static const registrar test_engine_document_default_root_null{
    "engine.document.default_root_null", [] {
      const document doc;
      check(doc.root().is_null(), "default document root is null");
      check(!doc.root().is_bool(), "default root is not bool");
      check(!doc.root().is_int64(), "default root is not integer");
      check(!doc.root().is_double(), "default root is not double");
      check(!doc.root().is_number(), "default root is not number");
      check(!doc.root().is_string(), "default root is not string");
      check(!doc.root().is_array(), "default root is not array");
      check(!doc.root().is_object(), "default root is not object");
      check_eq(doc.root().type(), kind::null_value);
    }};

// @test engine.document.default_node_count_zero
[[maybe_unused]] static const registrar test_engine_document_default_node_count_zero{
    "engine.document.default_node_count_zero", [] {
      const document doc;
      check_eq(doc.node_count(), std::size_t{0});
    }};

// @test engine.document.default_root_conversions_zero
[[maybe_unused]] static const registrar test_engine_document_default_root_conversions_zero{
    "engine.document.default_root_conversions_zero", [] {
      const value root = document{}.root();
      check_eq(root.as_bool(), false);
      check_eq(root.as_int64(), std::int64_t{0});
      check_eq(root.as_double(), 0.0);
      check_eq(root.as_string(), std::string_view{});
      check_eq(root.size(), std::size_t{0});
      check(root.empty(), "null value is empty");
      check(!root.contains("anything"), "null contains no keys");
      check(root["anything"].is_null(), "null key lookup returns null");
      check(root[std::size_t{0}].is_null(), "null index lookup returns null");
      check_eq(root.key_at(0), std::string_view{});
    }};

// @test engine.document.move_construct_transfers_root
[[maybe_unused]] static const registrar test_engine_document_move_construct_transfers_root{
    "engine.document.move_construct_transfers_root", [] {
      builder b;
      const auto number = b.make_int64(4321);
      document original = b.finish(number);
      document moved{std::move(original)};
      check(moved.root().is_int64(), "moved document has integer root");
      check_eq(moved.root().as_int64(), std::int64_t{4321});
      check_eq(moved.node_count(), std::size_t{2});
      document restored;
      restored = std::move(moved);
      check_eq(restored.root().as_int64(), std::int64_t{4321});
    }};

// @test engine.document.move_assign_transfers_root
[[maybe_unused]] static const registrar test_engine_document_move_assign_transfers_root{
    "engine.document.move_assign_transfers_root", [] {
      builder first_builder;
      const auto first_value = first_builder.make_string("first");
      document source = first_builder.finish(first_value);

      builder second_builder;
      const auto second_value = second_builder.make_bool(true);
      document target = second_builder.finish(second_value);

      target = std::move(source);
      check(target.root().is_string(), "target now holds moved string");
      check_eq(target.root().as_string(), std::string_view{"first"});
      check_eq(target.node_count(), std::size_t{2});
    }};

// @test engine.document.reuse_after_move
[[maybe_unused]] static const registrar test_engine_document_reuse_after_move{
    "engine.document.reuse_after_move", [] {
      builder original_builder;
      const auto original_value = original_builder.make_int64(10);
      document original = original_builder.finish(original_value);
      document moved{std::move(original)};

      builder replacement_builder;
      const auto replacement_value = replacement_builder.make_bool(false);
      original = replacement_builder.finish(replacement_value);

      check(original.root().is_bool(), "moved-from document reusable by move");
      check_eq(original.root().as_bool(), false);
      check_eq(moved.root().as_int64(), std::int64_t{10});
    }};

// @test engine.builder.first_node_is_null
[[maybe_unused]] static const registrar test_engine_builder_first_node_is_null{
    "engine.builder.first_node_is_null", [] {
      builder b;
      document doc = b.finish(0);
      check(doc.root().is_null(), "root index zero is null");
      check_eq(doc.node_count(), std::size_t{1});
      check_eq(doc.root().type(), kind::null_value);
    }};

// @test engine.builder.make_null_index_and_kind
[[maybe_unused]] static const registrar test_engine_builder_make_null_index_and_kind{
    "engine.builder.make_null_index_and_kind", [] {
      builder b;
      const std::uint32_t index = b.make_null();
      check_eq(index, std::uint32_t{1});
      document doc = b.finish(index);
      check(doc.root().is_null(), "explicit null is null");
      check_eq(doc.node_count(), std::size_t{2});
      check_eq(doc.root().type(), kind::null_value);
    }};

// @test engine.builder.node_count_tracks_nodes
[[maybe_unused]] static const registrar test_engine_builder_node_count_tracks_nodes{
    "engine.builder.node_count_tracks_nodes", [] {
      builder b;
      document empty_doc = b.finish(0);
      check_eq(empty_doc.node_count(), std::size_t{1});

      builder counted;
      const auto a = counted.make_null();
      const auto c = counted.make_bool(true);
      const auto d = counted.make_int64(5);
      const auto e = counted.make_double(1.5);
      const auto f = counted.make_string("text");
      check_eq(a, std::uint32_t{1});
      check_eq(c, std::uint32_t{2});
      check_eq(d, std::uint32_t{3});
      check_eq(e, std::uint32_t{4});
      check_eq(f, std::uint32_t{5});
      document doc = counted.finish(f);
      check_eq(doc.node_count(), std::size_t{6});
    }};

// @test engine.builder.finish_invalid_root_becomes_null
[[maybe_unused]] static const registrar test_engine_builder_finish_invalid_root_becomes_null{
    "engine.builder.finish_invalid_root_becomes_null", [] {
      builder b;
      static_cast<void>(b.make_bool(true));
      document doc = b.finish(9999);
      check(doc.root().is_null(), "invalid root index falls back to null");
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test engine.builder.finish_root_zero_with_nodes
[[maybe_unused]] static const registrar test_engine_builder_finish_root_zero_with_nodes{
    "engine.builder.finish_root_zero_with_nodes", [] {
      builder b;
      static_cast<void>(b.make_string("not the root"));
      document doc = b.finish(0);
      check(doc.root().is_null(), "explicit root zero is null");
      check_eq(doc.node_count(), std::size_t{2});
    }};

// @test engine.builder.finish_keeps_unreachable_nodes
[[maybe_unused]] static const registrar test_engine_builder_finish_keeps_unreachable_nodes{
    "engine.builder.finish_keeps_unreachable_nodes", [] {
      builder b;
      static_cast<void>(b.make_string("orphan"));
      const auto root_index = b.make_int64(7);
      static_cast<void>(b.make_bool(true));
      document doc = b.finish(root_index);
      check_eq(doc.root().as_int64(), std::int64_t{7});
      check_eq(doc.node_count(), std::size_t{4});
    }};

// @test engine.value.default_constructed_is_null
[[maybe_unused]] static const registrar test_engine_value_default_constructed_is_null{
    "engine.value.default_constructed_is_null", [] {
      const value item;
      check(item.is_null(), "default value is null");
      check_eq(item.type(), kind::null_value);
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.as_string(), std::string_view{});
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "default value empty");
      check(!item.contains("x"), "default value contains nothing");
      check(item["x"].is_null(), "default lookup null");
      check(item[std::size_t{3}].is_null(), "default index lookup null");
      check_eq(item.key_at(0), std::string_view{});
    }};

// @test engine.value.bool_true
[[maybe_unused]] static const registrar test_engine_value_bool_true{
    "engine.value.bool_true", [] {
      builder b;
      const auto index = b.make_bool(true);
      document doc = b.finish(index);
      const value item = doc.root();
      check(item.is_bool(), "true value is bool");
      check_eq(item.type(), kind::boolean);
      check_eq(item.as_bool(), true);
      check(!item.is_null(), "bool is not null");
      check(!item.is_int64(), "bool is not int");
      check(!item.is_double(), "bool is not double");
      check(!item.is_number(), "bool is not number");
      check(!item.is_string(), "bool is not string");
      check(!item.is_array(), "bool is not array");
      check(!item.is_object(), "bool is not object");
    }};

// @test engine.value.bool_false
[[maybe_unused]] static const registrar test_engine_value_bool_false{
    "engine.value.bool_false", [] {
      builder b;
      const auto index = b.make_bool(false);
      document doc = b.finish(index);
      const value item = doc.root();
      check(item.is_bool(), "false value is bool");
      check_eq(item.as_bool(), false);
      check_eq(item.type(), kind::boolean);
    }};

// @test engine.value.bool_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_bool_wrong_conversions{
    "engine.value.bool_wrong_conversions", [] {
      builder b;
      const auto true_index = b.make_bool(true);
      const auto false_index = b.make_bool(false);
      builder root_builder;
      document doc_true = [&] {
        builder local;
        const auto t = local.make_bool(true);
        return local.finish(t);
      }();
      document doc_false = [&] {
        builder local;
        const auto f = local.make_bool(false);
        return local.finish(f);
      }();
      static_cast<void>(true_index);
      static_cast<void>(false_index);
      check_eq(doc_true.root().as_int64(), std::int64_t{0});
      check_eq(doc_true.root().as_double(), 0.0);
      check_eq(doc_true.root().as_string(), std::string_view{});
      check_eq(doc_true.root().size(), std::size_t{0});
      check_eq(doc_false.root().as_int64(), std::int64_t{0});
      check_eq(doc_false.root().as_double(), 0.0);
      check_eq(doc_false.root().as_string(), std::string_view{});
      static_cast<void>(root_builder);
    }};

// @test engine.value.int64_zero
[[maybe_unused]] static const registrar test_engine_value_int64_zero{
    "engine.value.int64_zero", [] {
      builder b;
      document doc = b.finish(b.make_int64(0));
      const value item = doc.root();
      check(item.is_int64(), "zero is int64");
      check_eq(item.type(), kind::integer);
      check_eq(item.as_int64(), std::int64_t{0});
      check(item.is_number(), "integer is number");
      check(!item.is_double(), "integer is not double");
      check(!item.is_bool(), "integer is not bool");
      check_eq(item.as_bool(), false);
      check_eq(item.as_string(), std::string_view{});
    }};

// @test engine.value.int64_positive
[[maybe_unused]] static const registrar test_engine_value_int64_positive{
    "engine.value.int64_positive", [] {
      builder b;
      document doc = b.finish(b.make_int64(123456789));
      check_eq(doc.root().as_int64(), std::int64_t{123456789});
      check_eq(doc.root().type(), kind::integer);
    }};

// @test engine.value.int64_negative
[[maybe_unused]] static const registrar test_engine_value_int64_negative{
    "engine.value.int64_negative", [] {
      builder b;
      document doc = b.finish(b.make_int64(-42));
      check_eq(doc.root().as_int64(), std::int64_t{-42});
      check_eq(doc.root().type(), kind::integer);
    }};

// @test engine.value.int64_min
[[maybe_unused]] static const registrar test_engine_value_int64_min{
    "engine.value.int64_min", [] {
      builder b;
      constexpr std::int64_t minimum = std::numeric_limits<std::int64_t>::min();
      document doc = b.finish(b.make_int64(minimum));
      check_eq(doc.root().as_int64(), minimum);
      check(doc.root().is_int64(), "int64 min preserved");
    }};

// @test engine.value.int64_max
[[maybe_unused]] static const registrar test_engine_value_int64_max{
    "engine.value.int64_max", [] {
      builder b;
      constexpr std::int64_t maximum = std::numeric_limits<std::int64_t>::max();
      document doc = b.finish(b.make_int64(maximum));
      check_eq(doc.root().as_int64(), maximum);
      check(doc.root().is_int64(), "int64 max preserved");
    }};

// @test engine.value.int64_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_int64_wrong_conversions{
    "engine.value.int64_wrong_conversions", [] {
      builder b;
      document doc = b.finish(b.make_int64(1));
      const value item = doc.root();
      check_eq(item.as_bool(), false);
      check_eq(item.as_string(), std::string_view{});
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "scalar integer size is zero");
    }};

// @test engine.value.double_basic
[[maybe_unused]] static const registrar test_engine_value_double_basic{
    "engine.value.double_basic", [] {
      builder b;
      document doc = b.finish(b.make_double(1.5));
      const value item = doc.root();
      check(item.is_double(), "1.5 is double");
      check_eq(item.type(), kind::floating);
      check_eq(item.as_double(), 1.5);
      check(item.is_number(), "double is number");
      check(!item.is_int64(), "double is not int");
      check(!item.is_bool(), "double is not bool");
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_string(), std::string_view{});
    }};

// @test engine.value.double_negative_zero_sign
[[maybe_unused]] static const registrar test_engine_value_double_negative_zero_sign{
    "engine.value.double_negative_zero_sign", [] {
      builder b;
      document doc = b.finish(b.make_double(-0.0));
      const double result = doc.root().as_double();
      check_eq(result, 0.0);
      check(std::signbit(result), "negative zero sign preserved");
    }};

// @test engine.value.double_fraction
[[maybe_unused]] static const registrar test_engine_value_double_fraction{
    "engine.value.double_fraction", [] {
      builder b;
      document doc = b.finish(b.make_double(0.125));
      check_eq(doc.root().as_double(), 0.125);
      check_eq(doc.root().type(), kind::floating);
    }};

// @test engine.value.double_limits_and_nonfinite
[[maybe_unused]] static const registrar test_engine_value_double_limits_and_nonfinite{
    "engine.value.double_limits_and_nonfinite", [] {
      const double infinity = std::numeric_limits<double>::infinity();
      builder a;
      document inf_doc = a.finish(a.make_double(infinity));
      check(inf_doc.root().is_double(), "infinity stored as double");
      check(std::isinf(inf_doc.root().as_double()), "infinity preserved");

      const double quiet_nan = std::numeric_limits<double>::quiet_NaN();
      builder b;
      document nan_doc = b.finish(b.make_double(quiet_nan));
      check(nan_doc.root().is_double(), "nan stored as double");
      check(std::isnan(nan_doc.root().as_double()), "nan preserved");

      const double max = std::numeric_limits<double>::max();
      builder c;
      document max_doc = c.finish(c.make_double(max));
      check_eq(max_doc.root().as_double(), max);
      const double lowest = std::numeric_limits<double>::lowest();
      builder d;
      document low_doc = d.finish(d.make_double(lowest));
      check_eq(low_doc.root().as_double(), lowest);
    }};

// @test engine.value.double_from_integer
[[maybe_unused]] static const registrar test_engine_value_double_from_integer{
    "engine.value.double_from_integer", [] {
      builder b;
      const auto wide = b.make_int64(9007199254740993);
      document doc = b.finish(wide);
      check_eq(doc.root().as_double(), 9007199254740992.0);
      check(doc.root().is_int64(), "source node remains integer");
    }};

// @test engine.value.double_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_double_wrong_conversions{
    "engine.value.double_wrong_conversions", [] {
      builder b;
      document doc = b.finish(b.make_double(2.5));
      const value item = doc.root();
      check_eq(item.as_bool(), false);
      check_eq(item.as_string(), std::string_view{});
      check_eq(item.size(), std::size_t{0});
    }};

// @test engine.value.string_empty
[[maybe_unused]] static const registrar test_engine_value_string_empty{
    "engine.value.string_empty", [] {
      builder b;
      document doc = b.finish(b.make_string(""));
      const value item = doc.root();
      check(item.is_string(), "empty string is string");
      check_eq(item.type(), kind::string);
      check_eq(item.as_string(), std::string_view{});
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "empty string has empty size");
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
    }};

// @test engine.value.string_ascii
[[maybe_unused]] static const registrar test_engine_value_string_ascii{
    "engine.value.string_ascii", [] {
      builder b;
      document doc = b.finish(b.make_string("hello world"));
      const value item = doc.root();
      check(item.is_string(), "ascii text is string");
      check_eq(item.as_string(), std::string_view{"hello world"});
      check_eq(item.size(), std::size_t{11});
      check(!item.empty(), "non-empty string");
      check(!item.is_number(), "string is not number");
      check(!item.is_array(), "string is not array");
      check(!item.is_object(), "string is not object");
    }};

// @test engine.value.string_embedded_nul
[[maybe_unused]] static const registrar test_engine_value_string_embedded_nul{
    "engine.value.string_embedded_nul", [] {
      const std::string_view source{"a\0b", 3};
      builder b;
      document doc = b.finish(b.make_string(source));
      const value item = doc.root();
      check_eq(item.as_string(), source);
      check_eq(item.size(), std::size_t{3});
      check_eq(item.as_string().data()[1], '\0');
    }};

// @test engine.value.string_quotes_and_backslash
[[maybe_unused]] static const registrar test_engine_value_string_quotes_and_backslash{
    "engine.value.string_quotes_and_backslash", [] {
      const std::string_view source{"quote \" and slash \\ and slash /"};
      builder b;
      document doc = b.finish(b.make_string(source));
      check_eq(doc.root().as_string(), source);
      check_eq(doc.root().size(), source.size());
    }};

// @test engine.value.string_utf8_bytes
[[maybe_unused]] static const registrar test_engine_value_string_utf8_bytes{
    "engine.value.string_utf8_bytes", [] {
      const std::string source = bytes({0xE2, 0x82, 0xAC, 0x20, 0xF0, 0x9F, 0x98, 0x80});
      builder b;
      document doc = b.finish(b.make_string(source));
      check_eq(doc.root().as_string(), std::string_view{source});
      check_eq(doc.root().size(), source.size());
      check_eq(doc.root().as_string(), view(source));
    }};

// @test engine.value.string_embedded_zero_byte_in_middle
[[maybe_unused]] static const registrar test_engine_value_string_embedded_zero_byte_in_middle{
    "engine.value.string_embedded_zero_byte_in_middle", [] {
      std::string source;
      source.push_back('x');
      source.push_back('\0');
      source.push_back('y');
      source.push_back('\0');
      builder b;
      document doc = b.finish(b.make_string(source));
      const std::string_view result = doc.root().as_string();
      check_eq(result.size(), std::size_t{4});
      check_eq(result, std::string_view{source});
      check_eq(result[0], 'x');
      check_eq(result[1], '\0');
      check_eq(result[2], 'y');
      check_eq(result[3], '\0');
    }};

// @test engine.value.string_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_string_wrong_conversions{
    "engine.value.string_wrong_conversions", [] {
      builder b;
      document doc = b.finish(b.make_string("123"));
      const value item = doc.root();
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.contains("1"), false);
      check(item["1"].is_null(), "string key lookup is null");
      check(item[std::size_t{0}].is_null(), "string index lookup is null");
      check_eq(item.key_at(0), std::string_view{});
    }};

// @test engine.value.string_copies_source_memory
[[maybe_unused]] static const registrar test_engine_value_string_copies_source_memory{
    "engine.value.string_copies_source_memory", [] {
      std::string source = "original";
      builder b;
      const auto index = b.make_string(source);
      source[0] = 'X';
      source += " mutated";
      document doc = b.finish(index);
      check_eq(doc.root().as_string(), std::string_view{"original"});
    }};

// @test engine.value.string_views_stable_after_more_nodes
[[maybe_unused]] static const registrar test_engine_value_string_views_stable_after_more_nodes{
    "engine.value.string_views_stable_after_more_nodes", [] {
      builder b;
      const auto first_index = b.make_string("stable text");
      for (int iteration = 0; iteration < 200; ++iteration) {
        static_cast<void>(b.make_string("padding string that grows the arena"));
      }
      const auto last_index = b.make_string("last text");
      document doc = b.finish(first_index);
      check_eq(doc.root().as_string(), std::string_view{"stable text"});
      check_eq(doc.root().as_string(), view("stable text"));
      static_cast<void>(last_index);
    }};

// @test engine.value.string_large_content
[[maybe_unused]] static const registrar test_engine_value_string_large_content{
    "engine.value.string_large_content", [] {
      std::string large(10000, 'q');
      large[0] = 'A';
      large[large.size() - 1] = 'Z';
      builder b;
      document doc = b.finish(b.make_string(large));
      check_eq(doc.root().size(), std::size_t{10000});
      check_eq(doc.root().as_string(), std::string_view{large});
      check_eq(doc.root().as_string().front(), 'A');
      check_eq(doc.root().as_string().back(), 'Z');
    }};

// @test engine.value.array_empty
[[maybe_unused]] static const registrar test_engine_value_array_empty{
    "engine.value.array_empty", [] {
      builder b;
      document doc = b.finish(b.make_array({}));
      const value item = doc.root();
      check(item.is_array(), "empty array is array");
      check_eq(item.type(), kind::array);
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "empty array is empty");
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.as_string(), std::string_view{});
      check_eq(item.contains("x"), false);
      check_eq(item.key_at(0), std::string_view{});
    }};

// @test engine.value.array_sizes
[[maybe_unused]] static const registrar test_engine_value_array_sizes{
    "engine.value.array_sizes", [] {
      builder b;
      const auto one = b.make_int64(1);
      const auto two = b.make_int64(2);
      const auto three = b.make_int64(3);
      const auto one_element = b.make_array({one});
      const auto three_elements = b.make_array({one, two, three});
      document doc = b.finish(three_elements);
      check_eq(doc.root().size(), std::size_t{3});
      check(!doc.root().empty(), "three element array is not empty");
      check_eq(doc.root()[0].as_int64(), std::int64_t{1});
      check_eq(doc.root()[1].as_int64(), std::int64_t{2});
      check_eq(doc.root()[2].as_int64(), std::int64_t{3});
      static_cast<void>(one_element);
    }};

// @test engine.value.array_index_access
[[maybe_unused]] static const registrar test_engine_value_array_index_access{
    "engine.value.array_index_access", [] {
      builder b;
      const auto a = b.make_int64(10);
      const auto s = b.make_string("middle");
      const auto t = b.make_bool(true);
      document doc = b.finish(b.make_array({a, s, t}));
      const value root = doc.root();
      check(root[0].is_int64(), "index 0 integer");
      check_eq(root[0].as_int64(), std::int64_t{10});
      check(root[1].is_string(), "index 1 string");
      check_eq(root[1].as_string(), std::string_view{"middle"});
      check(root[2].is_bool(), "index 2 bool");
      check_eq(root[2].as_bool(), true);
    }};

// @test engine.value.array_out_of_range_is_null
[[maybe_unused]] static const registrar test_engine_value_array_out_of_range_is_null{
    "engine.value.array_out_of_range_is_null", [] {
      builder b;
      const auto a = b.make_int64(1);
      document doc = b.finish(b.make_array({a}));
      const value root = doc.root();
      check(root[1].is_null(), "index at size is null");
      check(root[std::size_t{100}].is_null(), "far out of range is null");
      check(root[std::numeric_limits<std::size_t>::max()].is_null(),
            "size_t max index is null");
    }};

// @test engine.value.array_key_lookup_is_null
[[maybe_unused]] static const registrar test_engine_value_array_key_lookup_is_null{
    "engine.value.array_key_lookup_is_null", [] {
      builder b;
      const auto a = b.make_bool(true);
      document doc = b.finish(b.make_array({a}));
      const value root = doc.root();
      check(root["0"].is_null(), "string lookup on array is null");
      check(!root.contains("0"), "array contains no keys");
      check_eq(root.key_at(0), std::string_view{});
    }};

// @test engine.value.array_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_array_wrong_conversions{
    "engine.value.array_wrong_conversions", [] {
      builder b;
      document doc = b.finish(b.make_array({}));
      const value item = doc.root();
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.as_string(), std::string_view{});
      check(!item.is_number(), "array is not number");
    }};

// @test engine.value.array_nested
[[maybe_unused]] static const registrar test_engine_value_array_nested{
    "engine.value.array_nested", [] {
      builder b;
      const auto inner_a = b.make_int64(1);
      const auto inner_b = b.make_int64(2);
      const auto inner = b.make_array({inner_a, inner_b});
      const auto singleton = b.make_array({inner});
      const auto outer = b.make_array({singleton, inner});
      document doc = b.finish(outer);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{2});
      check(root[0].is_array(), "first nested item is array");
      check_eq(root[0].size(), std::size_t{1});
      check_eq(root[0][0].size(), std::size_t{2});
      check_eq(root[0][0][0].as_int64(), std::int64_t{1});
      check_eq(root[0][0][1].as_int64(), std::int64_t{2});
      check_eq(root[1][1].as_int64(), std::int64_t{2});
      check(root[1][2].is_null(), "nested out of range null");
    }};

// @test engine.value.array_mixed_kinds
[[maybe_unused]] static const registrar test_engine_value_array_mixed_kinds{
    "engine.value.array_mixed_kinds", [] {
      builder b;
      const auto n = b.make_null();
      const auto t = b.make_bool(true);
      const auto i = b.make_int64(-5);
      const auto d = b.make_double(2.25);
      const auto s = b.make_string("text");
      const auto o = b.make_object({{"k", i}});
      document doc = b.finish(b.make_array({n, t, i, d, s, o}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{6});
      check(root[0].is_null(), "mixed array element 0 null");
      check(root[1].is_bool(), "mixed array element 1 bool");
      check(root[2].is_int64(), "mixed array element 2 int");
      check(root[3].is_double(), "mixed array element 3 double");
      check(root[4].is_string(), "mixed array element 4 string");
      check(root[5].is_object(), "mixed array element 5 object");
      check_eq(root[5]["k"].as_int64(), std::int64_t{-5});
    }};

// @test engine.value.array_many_elements
[[maybe_unused]] static const registrar test_engine_value_array_many_elements{
    "engine.value.array_many_elements", [] {
      builder b;
      std::vector<std::uint32_t> indices;
      indices.reserve(120);
      for (int value_index = 0; value_index < 120; ++value_index) {
        indices.push_back(b.make_int64(value_index));
      }
      document doc = b.finish(b.make_array(std::move(indices)));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{120});
      for (int value_index = 0; value_index < 120; ++value_index) {
        check_eq(root[static_cast<std::size_t>(value_index)].as_int64(),
                 static_cast<std::int64_t>(value_index));
      }
    }};

// @test engine.value.object_empty
[[maybe_unused]] static const registrar test_engine_value_object_empty{
    "engine.value.object_empty", [] {
      builder b;
      document doc = b.finish(b.make_object({}));
      const value item = doc.root();
      check(item.is_object(), "empty object is object");
      check_eq(item.type(), kind::object);
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "empty object empty");
      check(!item.contains("any"), "empty object contains nothing");
      check(item["any"].is_null(), "empty object missing key null");
      check_eq(item.key_at(0), std::string_view{});
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.as_string(), std::string_view{});
    }};

// @test engine.value.object_key_order
[[maybe_unused]] static const registrar test_engine_value_object_key_order{
    "engine.value.object_key_order", [] {
      builder b;
      const auto a = b.make_int64(1);
      const auto c = b.make_int64(2);
      const auto d = b.make_int64(3);
      document doc =
          b.finish(b.make_object({{"alpha", a}, {"beta", c}, {"gamma", d}}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{3});
      check_eq(root.key_at(0), std::string_view{"alpha"});
      check_eq(root.key_at(1), std::string_view{"beta"});
      check_eq(root.key_at(2), std::string_view{"gamma"});
      check_eq(root["alpha"].as_int64(), std::int64_t{1});
      check_eq(root["beta"].as_int64(), std::int64_t{2});
      check_eq(root["gamma"].as_int64(), std::int64_t{3});
      check_eq(root.key_at(3), std::string_view{});
    }};

// @test engine.value.object_lookup
[[maybe_unused]] static const registrar test_engine_value_object_lookup{
    "engine.value.object_lookup", [] {
      builder b;
      const auto i = b.make_int64(77);
      const auto s = b.make_string("value");
      const auto t = b.make_bool(false);
      document doc = b.finish(
          b.make_object({{"number", i}, {"string", s}, {"flag", t}}));
      const value root = doc.root();
      check(root["number"].is_int64(), "number field type");
      check_eq(root["number"].as_int64(), std::int64_t{77});
      check(root["string"].is_string(), "string field type");
      check_eq(root["string"].as_string(), std::string_view{"value"});
      check(root["flag"].is_bool(), "flag field type");
      check_eq(root["flag"].as_bool(), false);
      check(root["missing"].is_null(), "missing key null");
    }};

// @test engine.value.object_contains
[[maybe_unused]] static const registrar test_engine_value_object_contains{
    "engine.value.object_contains", [] {
      builder b;
      const auto i = b.make_int64(1);
      document doc = b.finish(b.make_object({{"present", i}, {"", i}}));
      const value root = doc.root();
      check(root.contains("present"), "contains present key");
      check(root.contains(""), "contains empty key");
      check(!root.contains("absent"), "absent key not found");
      check(!root.contains("Present"), "lookup is case-sensitive");
      check(!root.contains("present "), "lookup does not trim");
      check(!root.contains("pre"), "lookup does not prefix-match");
    }};

// @test engine.value.object_contains_non_object_false
[[maybe_unused]] static const registrar test_engine_value_object_contains_non_object_false{
    "engine.value.object_contains_non_object_false", [] {
      builder b;
      const auto i = b.make_int64(1);
      const auto arr = b.make_array({i});
      const auto str = b.make_string("key");
      const auto null_index = b.make_null();
      builder root_builder;
      static_cast<void>(root_builder);
      document doc = [&] {
        builder local;
        const auto inner = local.make_int64(1);
        const auto array = local.make_array({inner});
        return local.finish(array);
      }();
      check(!doc.root().contains("0"), "array contains is false");
      builder second;
      const auto null_node = second.make_null();
      document null_doc = second.finish(null_node);
      check(!null_doc.root().contains(""), "null contains is false");
      static_cast<void>(arr);
      static_cast<void>(str);
      static_cast<void>(null_index);
      static_cast<void>(i);
    }};

// @test engine.value.object_empty_key
[[maybe_unused]] static const registrar test_engine_value_object_empty_key{
    "engine.value.object_empty_key", [] {
      builder b;
      const auto value_index = b.make_int64(9);
      document doc = b.finish(b.make_object({{"", value_index}}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{1});
      check_eq(root.key_at(0), std::string_view{});
      check(root.contains(""), "empty key present");
      check(root[""].is_int64(), "empty key lookup works");
      check_eq(root[""].as_int64(), std::int64_t{9});
    }};

// @test engine.value.object_embedded_nul_key
[[maybe_unused]] static const registrar test_engine_value_object_embedded_nul_key{
    "engine.value.object_embedded_nul_key", [] {
      const std::string_view key{"a\0b", 3};
      builder b;
      const auto value_index = b.make_int64(5);
      document doc = b.finish(b.make_object({{key, value_index}}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{1});
      check_eq(root.key_at(0), key);
      check(root.contains(key), "embedded nul key found");
      check(!root.contains("a"), "prefix key not found");
      check_eq(root[key].as_int64(), std::int64_t{5});
    }};

// @test engine.value.object_utf8_key
[[maybe_unused]] static const registrar test_engine_value_object_utf8_key{
    "engine.value.object_utf8_key", [] {
      const std::string key = bytes({0xE2, 0x82, 0xAC, 0x20, 0x6B, 0x65, 0x79});
      builder b;
      const auto value_index = b.make_string("euro");
      document doc = b.finish(b.make_object({{key, value_index}}));
      const value root = doc.root();
      check_eq(root.key_at(0), std::string_view{key});
      check(root.contains(key), "utf8 key present");
      check_eq(root[key].as_string(), std::string_view{"euro"});
    }};

// @test engine.value.object_key_copies_source_memory
[[maybe_unused]] static const registrar test_engine_value_object_key_copies_source_memory{
    "engine.value.object_key_copies_source_memory", [] {
      std::string key = "key";
      builder b;
      const auto value_index = b.make_int64(1);
      std::vector<builder::object_entry> entries;
      entries.push_back(builder::object_entry{key, value_index});
      const auto object_index = b.make_object(std::move(entries));
      key[0] = 'X';
      key += " changed";
      document doc = b.finish(object_index);
      check_eq(doc.root().key_at(0), std::string_view{"key"});
      check(doc.root().contains("key"), "original key copied");
      check(!doc.root().contains("Xey"), "mutated key absent");
    }};

// @test engine.value.object_wrong_conversions
[[maybe_unused]] static const registrar test_engine_value_object_wrong_conversions{
    "engine.value.object_wrong_conversions", [] {
      builder b;
      document doc = b.finish(b.make_object({}));
      const value item = doc.root();
      check_eq(item.as_bool(), false);
      check_eq(item.as_int64(), std::int64_t{0});
      check_eq(item.as_double(), 0.0);
      check_eq(item.as_string(), std::string_view{});
      check(item[std::size_t{0}].is_null(), "object index lookup is null");
      check(!item.is_number(), "object is not number");
    }};

// @test engine.value.object_many_members
[[maybe_unused]] static const registrar test_engine_value_object_many_members{
    "engine.value.object_many_members", [] {
      builder b;
      std::vector<std::string> keys;
      keys.reserve(64);
      std::vector<std::uint32_t> value_indices;
      value_indices.reserve(64);
      for (int member_index = 0; member_index < 64; ++member_index) {
        keys.push_back("key_" + std::to_string(member_index));
        value_indices.push_back(b.make_int64(member_index * 2));
      }
      std::vector<builder::object_entry> entries;
      entries.reserve(64);
      for (std::size_t member_index = 0; member_index < keys.size(); ++member_index) {
        entries.push_back(builder::object_entry{keys[member_index],
                                                value_indices[member_index]});
      }
      document doc = b.finish(b.make_object(std::move(entries)));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{64});
      for (int member_index = 0; member_index < 64; ++member_index) {
        const std::string key = "key_" + std::to_string(member_index);
        check(root.contains(key), "many-member key present");
        check_eq(root[key].as_int64(), static_cast<std::int64_t>(member_index * 2));
      }
      check_eq(root.key_at(0), std::string_view{"key_0"});
      check_eq(root.key_at(63), std::string_view{"key_63"});
    }};

// @test engine.value.object_literal_key_lookup
[[maybe_unused]] static const registrar test_engine_value_object_literal_key_lookup{
    "engine.value.object_literal_key_lookup", [] {
      builder b;
      std::vector<std::string> keys;
      keys.reserve(90);
      for (int i = 0; i < 72; ++i) {
        keys.push_back("pad_" + std::to_string(i));
      }
      keys.push_back("");
      keys.push_back("a");
      keys.push_back("ab");
      keys.push_back("abc");
      keys.push_back("abcd");
      keys.push_back("abcde");
      keys.push_back("abcdef");
      keys.push_back("abcdefg");
      keys.push_back("abcdefgh");
      keys.push_back("abcdefghi");
      keys.push_back("abcdefghij");
      keys.push_back("abcdefghijklmno");
      keys.push_back("abcdefghijklmnop");
      keys.push_back("abcdefghijklmnopqrstuvwxyz");
      keys.push_back("dup");
      keys.push_back("dup");
      keys.push_back(std::string{"a\0b", 3});
      keys.push_back("\xE2\x82\xAC key");
      std::vector<std::uint32_t> values;
      values.reserve(keys.size());
      for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::int64_t expected = i < 72
                                          ? static_cast<std::int64_t>(i)
                                          : static_cast<std::int64_t>(100 + i - 72);
        values.push_back(b.make_int64(expected));
      }
      std::vector<builder::object_entry> entries;
      entries.reserve(keys.size());
      for (std::size_t i = 0; i < keys.size(); ++i) {
        entries.push_back(builder::object_entry{keys[i], values[i]});
      }
      document doc = b.finish(b.make_object(std::move(entries)));
      check_eq(doc.root().size(), std::size_t{90});
      check_eq(doc.root()["pad_0"].as_int64(), std::int64_t{0});
      check_eq(doc.root()["pad_71"].as_int64(), std::int64_t{71});
      check_eq(doc.root()[""].as_int64(), std::int64_t{100});
      check_eq(doc.root()["a"].as_int64(), std::int64_t{101});
      check_eq(doc.root()["ab"].as_int64(), std::int64_t{102});
      check_eq(doc.root()["abc"].as_int64(), std::int64_t{103});
      check_eq(doc.root()["abcd"].as_int64(), std::int64_t{104});
      check_eq(doc.root()["abcde"].as_int64(), std::int64_t{105});
      check_eq(doc.root()["abcdef"].as_int64(), std::int64_t{106});
      check_eq(doc.root()["abcdefg"].as_int64(), std::int64_t{107});
      check_eq(doc.root()["abcdefgh"].as_int64(), std::int64_t{108});
      check_eq(doc.root()["abcdefghi"].as_int64(), std::int64_t{109});
      check_eq(doc.root()["abcdefghij"].as_int64(), std::int64_t{110});
      check_eq(doc.root()["abcdefghijklmno"].as_int64(), std::int64_t{111});
      check_eq(doc.root()["abcdefghijklmnop"].as_int64(), std::int64_t{112});
      check_eq(doc.root()["abcdefghijklmnopqrstuvwxyz"].as_int64(),
               std::int64_t{113});
      check_eq(doc.root()["dup"].as_int64(), std::int64_t{114});
      check_eq(doc.root()["a\0b"].as_int64(), std::int64_t{116});
      check_eq(doc.root()["\xE2\x82\xAC key"].as_int64(),
               std::int64_t{117});
      check_eq(doc.root()[std::string_view{"abc"}].as_int64(),
               std::int64_t{103});
      check_eq(doc.root()[std::string_view{"a\0b", 3}].as_int64(),
               std::int64_t{116});
      check_eq(doc.root()[std::string_view{"\xE2\x82\xAC key"}].as_int64(),
               std::int64_t{117});
      check(doc.root().contains("abcdefghijklmnop"), "wide key present");
      check(!doc.root().contains("abcdefghijklmno "), "trailing space absent");
      check(doc.root()["missing"].valid(),
            "missing key on object returns stored null node");
      check(doc.root()["missing"].is_null(), "missing literal key is null");
      check_eq(doc.root()["missing"].as_int64(), std::int64_t{0});
      check_eq(doc["abcdef"].as_int64(), std::int64_t{106});
      check_eq(doc["pad_71"].as_int64(), std::int64_t{71});

      for (int round = 0; round < 50; ++round) {
        check_eq(doc.root()["abcdef"].as_int64(), std::int64_t{106});
        check_eq(doc.root()[std::string_view{"abcdef"}].as_int64(),
                 std::int64_t{106});
        check_eq(doc.root()["dup"].as_int64(), std::int64_t{114});
        check_eq(doc.root()[""].as_int64(), std::int64_t{100});
        check_eq(doc.root()["missing"].is_null(), true);
      }

      const std::string key_copy{"abcdefghijklmnop"};
      check_eq(doc.root()[key_copy].as_int64(), std::int64_t{112});

      document moved{std::move(doc)};
      check_eq(moved.root()["abcdefghijklmnop"].as_int64(),
               std::int64_t{112});
      check_eq(moved.root()[std::string_view{"a\0b", 3}].as_int64(),
               std::int64_t{116});

      builder non_object_builder;
      const std::uint32_t scalar = non_object_builder.make_int64(1);
      document scalar_doc =
          non_object_builder.finish(non_object_builder.make_array({scalar}));
      check(!scalar_doc.root()["a"].valid(),
            "literal key lookup on array is invalid");
      const document empty_doc;
      check(!empty_doc.root()["a"].valid(),
            "literal key lookup on default document is invalid");
    }};

// @test engine.value.object_literal_key_concurrent_reads
[[maybe_unused]] static const registrar test_engine_value_object_literal_key_concurrent_reads{
    "engine.value.object_literal_key_concurrent_reads", [] {
      builder b;
      std::vector<std::string> keys;
      keys.reserve(40);
      for (int i = 0; i < 32; ++i) {
        keys.push_back("pad_" + std::to_string(i));
      }
      keys.push_back("target");
      keys.push_back("");
      keys.push_back(std::string{"a\0b", 3});
      keys.push_back("\xE2\x82\xAC");
      std::vector<std::uint32_t> values;
      values.reserve(keys.size());
      for (std::size_t i = 0; i < keys.size(); ++i) {
        values.push_back(b.make_int64(static_cast<std::int64_t>(i + 1)));
      }
      std::vector<builder::object_entry> entries;
      entries.reserve(keys.size());
      for (std::size_t i = 0; i < keys.size(); ++i) {
        entries.push_back(builder::object_entry{keys[i], values[i]});
      }
      const document doc = b.finish(b.make_object(std::move(entries)));
      std::atomic<bool> ok{true};
      auto reader = [&doc, &ok]() {
        for (int round = 0; round < 200; ++round) {
          if (doc.root()["target"].as_int64() != 33) {
            ok.store(false, std::memory_order_relaxed);
          }
          if (doc.root()[std::string_view{"target"}].as_int64() != 33) {
            ok.store(false, std::memory_order_relaxed);
          }
          if (doc.root()[""].as_int64() != 34) {
            ok.store(false, std::memory_order_relaxed);
          }
          if (doc.root()[std::string_view{"a\0b", 3}].as_int64() != 35) {
            ok.store(false, std::memory_order_relaxed);
          }
        }
      };
      std::thread first(reader);
      std::thread second(reader);
      std::thread third(reader);
      first.join();
      second.join();
      third.join();
      check(ok.load(std::memory_order_relaxed),
            "concurrent literal key lookups consistent");
    }};

// @test engine.value.object_duplicate_keys_first_wins
[[maybe_unused]] static const registrar test_engine_value_object_duplicate_keys_first_wins{
    "engine.value.object_duplicate_keys_first_wins", [] {
      builder b;
      const auto first = b.make_int64(1);
      const auto second = b.make_int64(2);
      document doc =
          b.finish(b.make_object({{"same", first}, {"other", first}, {"same", second}}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{3});
      check_eq(root.key_at(0), std::string_view{"same"});
      check_eq(root.key_at(1), std::string_view{"other"});
      check_eq(root.key_at(2), std::string_view{"same"});
      check_eq(root["same"].as_int64(), std::int64_t{1});
    }};

// @test engine.value.object_nested_lookup
[[maybe_unused]] static const registrar test_engine_value_object_nested_lookup{
    "engine.value.object_nested_lookup", [] {
      builder b;
      const auto port = b.make_int64(8080);
      const auto host = b.make_string("localhost");
      const auto server = b.make_object({{"host", host}, {"port", port}});
      const auto enabled = b.make_bool(true);
      const auto root_index =
          b.make_object({{"server", server}, {"enabled", enabled}});
      document doc = b.finish(root_index);
      const value root = doc.root();
      check(root.is_object(), "root object");
      check_eq(root.size(), std::size_t{2});
      check(root["server"].is_object(), "nested object");
      check_eq(root["server"]["host"].as_string(), std::string_view{"localhost"});
      check_eq(root["server"]["port"].as_int64(), std::int64_t{8080});
      check_eq(root["enabled"].as_bool(), true);
      check(root["server"]["missing"].is_null(), "nested missing key null");
      check(root["server"]["host"].as_int64() == 0, "wrong type reads zero");
    }};

// @test engine.value.nested_mixed_document
[[maybe_unused]] static const registrar test_engine_value_nested_mixed_document{
    "engine.value.nested_mixed_document", [] {
      builder b;
      const auto one = b.make_int64(1);
      const auto two = b.make_int64(2);
      const auto name = b.make_string("widget");
      const auto tags = b.make_array({name, one});
      const auto inner = b.make_object({{"tags", tags}, {"count", two}});
      const auto empty = b.make_object({});
      const auto root_index = b.make_object({{"item", inner}, {"empty", empty}});
      document doc = b.finish(root_index);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{2});
      check(root["item"].is_object(), "nested item object");
      check(root["item"]["tags"].is_array(), "nested tags array");
      check_eq(root["item"]["tags"].size(), std::size_t{2});
      check_eq(root["item"]["tags"][0].as_string(), std::string_view{"widget"});
      check_eq(root["item"]["tags"][1].as_int64(), std::int64_t{1});
      check_eq(root["item"]["count"].as_int64(), std::int64_t{2});
      check(root["empty"].is_object(), "empty nested object");
      check(root["empty"].empty(), "empty nested object empty");
    }};

// @test engine.value.nested_size_and_key_at
[[maybe_unused]] static const registrar test_engine_value_nested_size_and_key_at{
    "engine.value.nested_size_and_key_at", [] {
      builder b;
      const auto n = b.make_int64(1);
      const auto inner = b.make_object({{"a", n}, {"b", n}});
      const auto outer = b.make_object({{"x", inner}, {"y", n}});
      document doc = b.finish(outer);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{2});
      check_eq(root["x"].size(), std::size_t{2});
      check_eq(root["x"].key_at(0), std::string_view{"a"});
      check_eq(root["x"].key_at(1), std::string_view{"b"});
      check_eq(root["x"].key_at(2), std::string_view{});
      check_eq(root["y"].size(), std::size_t{0});
    }};

// @test engine.value.scalar_sizes_zero
[[maybe_unused]] static const registrar test_engine_value_scalar_sizes_zero{
    "engine.value.scalar_sizes_zero", [] {
      builder b;
      const auto null_index = b.make_null();
      const auto bool_index = b.make_bool(true);
      const auto int_index = b.make_int64(42);
      const auto double_index = b.make_double(4.5);
      builder array_builder;
      document null_doc = [&] {
        builder local;
        return local.finish(local.make_null());
      }();
      document bool_doc = [&] {
        builder local;
        return local.finish(local.make_bool(true));
      }();
      document int_doc = [&] {
        builder local;
        return local.finish(local.make_int64(42));
      }();
      document double_doc = [&] {
        builder local;
        return local.finish(local.make_double(4.5));
      }();
      check_eq(null_doc.root().size(), std::size_t{0});
      check_eq(bool_doc.root().size(), std::size_t{0});
      check_eq(int_doc.root().size(), std::size_t{0});
      check_eq(double_doc.root().size(), std::size_t{0});
      check(null_doc.root().empty(), "null empty");
      check(bool_doc.root().empty(), "bool empty");
      check(int_doc.root().empty(), "int empty");
      check(double_doc.root().empty(), "double empty");
      static_cast<void>(null_index);
      static_cast<void>(bool_index);
      static_cast<void>(int_index);
      static_cast<void>(double_index);
      static_cast<void>(array_builder);
    }};

// @test engine.builder.make_array_copies_elements
[[maybe_unused]] static const registrar test_engine_builder_make_array_copies_elements{
    "engine.builder.make_array_copies_elements", [] {
      builder b;
      const auto first = b.make_int64(1);
      const auto second = b.make_int64(2);
      std::vector<std::uint32_t> elements{first, second};
      const auto array_index = b.make_array(elements);
      elements.clear();
      elements.push_back(first);
      document doc = b.finish(array_index);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[0].as_int64(), std::int64_t{1});
      check_eq(doc.root()[1].as_int64(), std::int64_t{2});
    }};

// @test engine.builder.make_object_copies_entries
[[maybe_unused]] static const registrar test_engine_builder_make_object_copies_entries{
    "engine.builder.make_object_copies_entries", [] {
      builder b;
      const auto value_index = b.make_int64(3);
      std::vector<builder::object_entry> entries;
      entries.push_back(builder::object_entry{"first", value_index});
      entries.push_back(builder::object_entry{"second", value_index});
      const auto object_index = b.make_object(entries);
      entries.clear();
      document doc = b.finish(object_index);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root().key_at(0), std::string_view{"first"});
      check_eq(doc.root().key_at(1), std::string_view{"second"});
      check_eq(doc.root()["second"].as_int64(), std::int64_t{3});
    }};

// @test engine.builder.large_document_many_nodes
[[maybe_unused]] static const registrar test_engine_builder_large_document_many_nodes{
    "engine.builder.large_document_many_nodes", [] {
      builder b;
      std::vector<std::uint32_t> roots;
      roots.reserve(500);
      for (int entry_index = 0; entry_index < 500; ++entry_index) {
        roots.push_back(b.make_int64(entry_index));
      }
      const auto array_index = b.make_array(std::move(roots));
      document doc = b.finish(array_index);
      check_eq(doc.node_count(), std::size_t{502});
      check_eq(doc.root().size(), std::size_t{500});
      check_eq(doc.root()[0].as_int64(), std::int64_t{0});
      check_eq(doc.root()[499].as_int64(), std::int64_t{499});
    }};

// @test engine.value.value_copy_is_independent_view
[[maybe_unused]] static const registrar test_engine_value_value_copy_is_independent_view{
    "engine.value.value_copy_is_independent_view", [] {
      builder b;
      const auto key_value = b.make_string("abc");
      const auto object_index = b.make_object({{"key", key_value}});
      document doc = b.finish(object_index);
      const value first_view = doc.root();
      const value second_view = first_view;
      check_eq(first_view["key"].as_string(), std::string_view{"abc"});
      check_eq(second_view["key"].as_string(), std::string_view{"abc"});
      const value missing = first_view["absent"];
      check(missing.is_null(), "copy default null view");
    }};

// @test engine.value.object_with_all_kinds
[[maybe_unused]] static const registrar test_engine_value_object_with_all_kinds{
    "engine.value.object_with_all_kinds", [] {
      builder b;
      const auto n = b.make_null();
      const auto t = b.make_bool(true);
      const auto i = b.make_int64(-3);
      const auto d = b.make_double(1.75);
      const auto s = b.make_string("str");
      const auto inner = b.make_array({n, i});
      const auto o = b.make_object({{"inner", inner}});
      const auto root_index = b.make_object({{"null", n},
                                             {"bool", t},
                                             {"int", i},
                                             {"double", d},
                                             {"string", s},
                                             {"object", o}});
      document doc = b.finish(root_index);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{6});
      check(root["null"].is_null(), "object null field");
      check(root["bool"].is_bool(), "object bool field");
      check(root["int"].is_int64(), "object int field");
      check(root["double"].is_double(), "object double field");
      check(root["string"].is_string(), "object string field");
      check(root["object"].is_object(), "object object field");
      check_eq(root["double"].as_double(), 1.75);
      check_eq(root["object"]["inner"][1].as_int64(), std::int64_t{-3});
    }};

// @test engine.value.chained_array_of_objects
[[maybe_unused]] static const registrar test_engine_value_chained_array_of_objects{
    "engine.value.chained_array_of_objects", [] {
      builder b;
      const auto x1 = b.make_int64(1);
      const auto y1 = b.make_int64(2);
      const auto first = b.make_object({{"x", x1}, {"y", y1}});
      const auto x2 = b.make_int64(3);
      const auto y2 = b.make_int64(4);
      const auto second = b.make_object({{"x", x2}, {"y", y2}});
      document doc = b.finish(b.make_array({first, second}));
      const value root = doc.root();
      check_eq(root.size(), std::size_t{2});
      check_eq(root[0]["x"].as_int64(), std::int64_t{1});
      check_eq(root[0]["y"].as_int64(), std::int64_t{2});
      check_eq(root[1]["x"].as_int64(), std::int64_t{3});
      check_eq(root[1]["y"].as_int64(), std::int64_t{4});
    }};

// @test engine.value.repeated_lookups_are_consistent
[[maybe_unused]] static const registrar test_engine_value_repeated_lookups_are_consistent{
    "engine.value.repeated_lookups_are_consistent", [] {
      builder b;
      const auto number = b.make_int64(99);
      const auto text = b.make_string("repeat");
      const auto object_index = b.make_object({{"number", number}, {"text", text}});
      document doc = b.finish(object_index);
      for (int iteration = 0; iteration < 50; ++iteration) {
        check(doc.root().contains("text"), "text key still present");
        check_eq(doc.root()["text"].as_string(), std::string_view{"repeat"});
        check_eq(doc.root()["number"].as_int64(), std::int64_t{99});
        check_eq(doc.root().key_at(1), std::string_view{"text"});
      }
    }};

// @test engine.layout.scalar_union_alias_checks
[[maybe_unused]] static const registrar test_engine_layout_scalar_union_alias_checks{
    "engine.layout.scalar_union_alias_checks", [] {
      constexpr std::int64_t wide_bits =
          (std::int64_t{1} << 32) | std::int64_t{5};
      builder b;
      document doc = b.finish(b.make_int64(wide_bits));
      const value item = doc.root();
      check_eq(item.as_int64(), wide_bits);
      check_eq(item.size(), std::size_t{0});
      check(item.empty(), "integer size stays zero");
      check(item[std::size_t{0}].is_null(), "integer index lookup null");
      check(item[std::size_t{1}].is_null(), "integer far index lookup null");
      check_eq(item.key_at(0), std::string_view{});
      check_eq(item.as_bool(), false);
      check_eq(item.as_double(), static_cast<double>(wide_bits));
      check_eq(item.as_string(), std::string_view{});
      check(!item.contains("5"), "integer contains false");

      builder d;
      document double_doc = d.finish(d.make_double(-123.5));
      const value dbl = double_doc.root();
      check_eq(dbl.as_double(), -123.5);
      check_eq(dbl.as_int64(), std::int64_t{0});
      check_eq(dbl.as_bool(), false);
      check_eq(dbl.size(), std::size_t{0});
      check_eq(dbl.as_string(), std::string_view{});
      check(dbl[std::size_t{0}].is_null(), "double index lookup null");

      builder s;
      document string_doc = s.finish(s.make_string("slice"));
      const value str = string_doc.root();
      check_eq(str.as_string(), std::string_view{"slice"});
      check_eq(str.as_int64(), std::int64_t{0});
      check_eq(str.as_double(), 0.0);
      check_eq(str.as_bool(), false);
      check_eq(str.size(), std::size_t{5});

      builder t;
      document bool_doc = t.finish(t.make_bool(true));
      const value flag = bool_doc.root();
      check_eq(flag.as_bool(), true);
      check_eq(flag.as_int64(), std::int64_t{0});
      check_eq(flag.as_double(), 0.0);
      check_eq(flag.as_string(), std::string_view{});
      check_eq(flag.size(), std::size_t{0});
      check(flag[std::size_t{0}].is_null(), "bool index lookup null");
    }};

// @test engine.builder.reserve_capacity_and_defaults
[[maybe_unused]] static const registrar test_engine_builder_reserve_capacity_and_defaults{
    "engine.builder.reserve_capacity_and_defaults", [] {
      builder plain;
      document default_doc = plain.finish(0);
      check(default_doc.capacity() >= std::size_t{1}, "capacity covers requested size");
      check_eq(default_doc.node_count(), std::size_t{1});

      builder b;
      b.reserve(256, 4096, 128, 64);
      b.reserve(32, 0, 0, 0);
      const auto index = b.make_int64(123);
      document doc = b.finish(index);
      check(doc.capacity() >= std::size_t{256}, "capacity covers requested size");
      check_eq(doc.node_count(), std::size_t{2});
      check_eq(doc.root().as_int64(), std::int64_t{123});

      builder only_nodes;
      only_nodes.reserve(77);
      document nodes_doc = only_nodes.finish(0);
      check(nodes_doc.capacity() >= std::size_t{77}, "capacity covers requested size");
    }};

// @test engine.builder.reserve_move_and_reuse
[[maybe_unused]] static const registrar test_engine_builder_reserve_move_and_reuse{
    "engine.builder.reserve_move_and_reuse", [] {
      builder source;
      source.reserve(48, 256, 16, 16);
      const auto source_index = source.make_string("transferred");
      builder moved{std::move(source)};
      document moved_doc = moved.finish(source_index);
      check_eq(moved_doc.root().as_string(), std::string_view{"transferred"});
      check(moved_doc.capacity() >= std::size_t{48}, "capacity covers requested size");

      const auto fresh_index = source.make_int64(777);
      check_eq(fresh_index, std::uint32_t{1});
      document reused = source.finish(fresh_index);
      check_eq(reused.node_count(), std::size_t{2});
      check_eq(reused.root().as_int64(), std::int64_t{777});

      builder first;
      first.reserve(24, 128, 8, 8);
      const auto first_index = first.make_bool(true);
      builder target;
      target.reserve(100, 1000, 50, 50);
      static_cast<void>(target.make_int64(9));
      target = std::move(first);
      document first_doc = target.finish(first_index);
      check_eq(first_doc.root().as_bool(), true);
      check(first_doc.capacity() >= std::size_t{24}, "capacity covers requested size");

      const auto second_index = first.make_double(2.5);
      check_eq(second_index, std::uint32_t{1});
      document second_doc = first.finish(second_index);
      check_eq(second_doc.node_count(), std::size_t{2});
      check_eq(second_doc.root().as_double(), 2.5);
    }};

// @test engine.builder.reserve_large_array_elements
[[maybe_unused]] static const registrar test_engine_builder_reserve_large_array_elements{
    "engine.builder.reserve_large_array_elements", [] {
      constexpr int count = 4096;
      builder b;
      b.reserve(static_cast<std::size_t>(count) + 2, 0, static_cast<std::size_t>(count), 0);
      std::vector<std::uint32_t> elements;
      elements.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        elements.push_back(b.make_int64(static_cast<std::int64_t>(i) * 3));
      }
      document doc = b.finish(b.make_array(std::move(elements)));
      check(doc.capacity() >= static_cast<std::size_t>(count) + 2, "capacity covers requested size");
      check_eq(doc.node_count(), static_cast<std::size_t>(count) + 2);
      const value root = doc.root();
      check_eq(root.size(), static_cast<std::size_t>(count));
      check_eq(root[0].as_int64(), std::int64_t{0});
      check_eq(root[2047].as_int64(), std::int64_t{6141});
      check_eq(root[4095].as_int64(), std::int64_t{12285});
      check(root[static_cast<std::size_t>(count)].is_null(), "array tail index null");
    }};

// @test engine.builder.array_arena_first_move_and_append
[[maybe_unused]] static const registrar test_engine_builder_array_arena_first_move_and_append{
    "engine.builder.array_arena_first_move_and_append", [] {
      builder b;
      b.reserve(64, 0, 64, 0);
      const auto a = b.make_int64(1);
      const auto c = b.make_int64(2);
      const auto d = b.make_int64(3);
      const auto first = b.make_array({a, c});
      const auto empty = b.make_array({});
      const auto second = b.make_array({d, a, c});
      const auto root_index = b.make_array({first, empty, second});
      document doc = b.finish(root_index);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{3});
      check_eq(root[0].size(), std::size_t{2});
      check_eq(root[0][0].as_int64(), std::int64_t{1});
      check_eq(root[0][1].as_int64(), std::int64_t{2});
      check(root[1].is_array(), "middle empty array is array");
      check_eq(root[1].size(), std::size_t{0});
      check(root[1][0].is_null(), "empty array element null");
      check_eq(root[2].size(), std::size_t{3});
      check_eq(root[2][0].as_int64(), std::int64_t{3});
      check_eq(root[2][1].as_int64(), std::int64_t{1});
      check_eq(root[2][2].as_int64(), std::int64_t{2});

      builder lone;
      lone.reserve(16, 0, 32, 0);
      std::vector<std::uint32_t> single{lone.make_int64(42)};
      document lone_doc = lone.finish(lone.make_array(std::move(single)));
      check_eq(lone_doc.root().size(), std::size_t{1});
      check_eq(lone_doc.root()[0].as_int64(), std::int64_t{42});
    }};

// @test engine.builder.object_large_members_and_keys
[[maybe_unused]] static const registrar test_engine_builder_object_large_members_and_keys{
    "engine.builder.object_large_members_and_keys", [] {
      constexpr int count = 400;
      builder b;
      b.reserve(static_cast<std::size_t>(count) + 2,
                static_cast<std::size_t>(count) * 16,
                static_cast<std::size_t>(count) + 1,
                static_cast<std::size_t>(count));
      std::vector<std::string> keys;
      keys.reserve(static_cast<std::size_t>(count));
      std::vector<std::uint32_t> values;
      values.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        keys.push_back("member_key_" + std::to_string(i) + "_payload");
        values.push_back(b.make_string("value_" + std::to_string(i)));
      }
      std::vector<builder::object_entry> entries;
      entries.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        entries.push_back(builder::object_entry{keys[static_cast<std::size_t>(i)],
                                                values[static_cast<std::size_t>(i)]});
      }
      document doc = b.finish(b.make_object(std::move(entries)));
      const value root = doc.root();
      check_eq(root.size(), static_cast<std::size_t>(count));
      check_eq(root.key_at(0), std::string_view{keys[0]});
      check_eq(root.key_at(399), std::string_view{keys[399]});
      check_eq(root.key_at(400), std::string_view{});
      check(root.contains(keys[0]), "first large object key present");
      check(root.contains(keys[200]), "middle large object key present");
      check(root.contains(keys[399]), "last large object key present");
      check_eq(root[keys[0]].as_string(), std::string_view{"value_0"});
      check_eq(root[keys[200]].as_string(), std::string_view{"value_200"});
      check_eq(root[keys[399]].as_string(), std::string_view{"value_399"});
      check(!root.contains("member_key_400_payload"), "missing key absent");
    }};

// @test engine.builder.string_arena_large_reserve_and_empty
[[maybe_unused]] static const registrar test_engine_builder_string_arena_large_reserve_and_empty{
    "engine.builder.string_arena_large_reserve_and_empty", [] {
      builder b;
      b.reserve(8, 200000, 0, 0);
      const auto empty_first = b.make_string("");
      const auto small = b.make_string("x");
      std::string large(150000, 'k');
      large.front() = 'S';
      large.back() = 'E';
      large[75000] = '\0';
      const auto huge = b.make_string(large);
      const auto empty_after = b.make_string("");
      const auto root_index =
          b.make_array({empty_first, small, huge, empty_after});
      document doc = b.finish(root_index);
      const value root = doc.root();
      check_eq(root[0].as_string(), std::string_view{});
      check_eq(root[0].size(), std::size_t{0});
      check(root[0].is_string(), "empty first entry remains string");
      check_eq(root[1].as_string(), std::string_view{"x"});
      check_eq(root[2].size(), std::size_t{150000});
      check_eq(root[2].as_string(), std::string_view{large});
      check_eq(root[2].as_string().front(), 'S');
      check_eq(root[2].as_string().back(), 'E');
      check_eq(root[2].as_string()[75000], '\0');
      check_eq(root[3].as_string(), std::string_view{});
      check(root[3].is_string(), "empty trailing string remains string");
      check(doc.capacity() >= std::size_t{8}, "capacity covers requested size");
    }};

// @test engine.value.find_present_missing_and_null
[[maybe_unused]] static const registrar test_engine_value_find_present_missing_and_null{
    "engine.value.find_present_missing_and_null", [] {
      builder b;
      const auto number = b.make_int64(55);
      const auto null_index = b.make_null();
      const auto object_index = b.make_object(
          {{"present", number}, {"empty_value", null_index}, {"", number}});
      document doc = b.finish(object_index);
      const value root = doc.root();
      const auto present = root.find("present");
      check(present.has_value(), "find returns present value");
      if (present) {
        check_eq(present->as_int64(), std::int64_t{55});
      }
      const auto empty_value = root.find("empty_value");
      check(empty_value.has_value(), "find returns present null value");
      if (empty_value) {
        check(empty_value->is_null(), "found null value is null");
      }
      check(!root.find("absent").has_value(), "find missing returns nullopt");
      const auto empty_key = root.find("");
      check(empty_key.has_value(), "find empty key returns value");

      builder array_builder;
      const auto item = array_builder.make_bool(true);
      document array_doc = array_builder.finish(array_builder.make_array({item}));
      check(!array_doc.root().find("present").has_value(), "array find nullopt");

      const document empty_doc;
      check(!empty_doc.root().find("any").has_value(), "default value find nullopt");
    }};

// @test engine.value.compact_lookup_embedded_nul_and_prefixes
[[maybe_unused]] static const registrar test_engine_value_compact_lookup_embedded_nul_and_prefixes{
    "engine.value.compact_lookup_embedded_nul_and_prefixes", [] {
      const std::string_view embedded{"a\0b", 3};
      const std::string_view prefix{"a"};
      builder b;
      const auto one = b.make_int64(1);
      const auto two = b.make_int64(2);
      const auto three = b.make_int64(3);
      const auto object_index = b.make_object(
          {{embedded, one}, {prefix, two}, {"prefix_long", three}, {"a\0b", one}});
      document doc = b.finish(object_index);
      const value root = doc.root();
      check_eq(root.size(), std::size_t{4});
      check(root.contains(embedded), "embedded nul key found");
      check(root.contains(prefix), "prefix key found");
      check(root.contains("prefix_long"), "long prefix key found");
      check_eq(root[embedded].as_int64(), std::int64_t{1});
      check_eq(root[prefix].as_int64(), std::int64_t{2});
      check_eq(root[std::string_view{"a\0b", 3}].as_int64(), std::int64_t{1});
      check(!root.contains(std::string_view{"a\0c", 3}),
            "different embedded nul key absent");
      check(!root.contains("prefi"), "shorter prefix absent");
      check_eq(root.key_at(0), embedded);
      check_eq(root.key_at(1), prefix);
      check_eq(root.key_at(2), std::string_view{"prefix_long"});
      const auto found = root.find("prefix_long");
      check(found.has_value(), "find long key present");
      if (found) {
        check_eq(found->as_int64(), std::int64_t{3});
      }
      check_eq(root[std::size_t{1}].as_int64(), std::int64_t{2});
      check_eq(root[std::size_t{2}].as_int64(), std::int64_t{3});
      check(root[std::size_t{4}].is_null(), "object member index tail null");
    }};

// @test engine.value.nested_large_structure_and_node_count
[[maybe_unused]] static const registrar test_engine_value_nested_large_structure_and_node_count{
    "engine.value.nested_large_structure_and_node_count", [] {
      constexpr int count = 200;
      builder b;
      std::vector<std::uint32_t> objects;
      objects.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        const auto id = b.make_int64(static_cast<std::int64_t>(i) * 10);
        const auto name = b.make_string("item_" + std::to_string(i));
        objects.push_back(b.make_object({{"id", id}, {"name", name}}));
      }
      document doc = b.finish(b.make_array(std::move(objects)));
      check_eq(doc.node_count(), std::size_t{1 + 1 + count * 3});
      const value root = doc.root();
      check_eq(root.size(), static_cast<std::size_t>(count));
      check_eq(root[0]["id"].as_int64(), std::int64_t{0});
      check_eq(root[0]["name"].as_string(), std::string_view{"item_0"});
      check_eq(root[100]["id"].as_int64(), std::int64_t{1000});
      check_eq(root[100]["name"].as_string(), std::string_view{"item_100"});
      check_eq(root[199]["id"].as_int64(), std::int64_t{1990});
      check_eq(root[199]["name"].as_string(), std::string_view{"item_199"});
      check_eq(root[100]["id"].type(), kind::integer);
      check_eq(root[100]["name"].key_at(0), std::string_view{});
      for (int i = 0; i < count; i += 37) {
        check_eq(root[static_cast<std::size_t>(i)].key_at(0), std::string_view{"id"});
        check_eq(root[static_cast<std::size_t>(i)].key_at(1), std::string_view{"name"});
      }
    }};

// @test engine.value.string_views_stable_after_arena_growth
[[maybe_unused]] static const registrar test_engine_value_string_views_stable_after_arena_growth{
    "engine.value.string_views_stable_after_arena_growth", [] {
      builder b;
      const auto first_index = b.make_string("first stable slice");
      for (int i = 0; i < 1500; ++i) {
        static_cast<void>(b.make_string("growing arena entry " + std::to_string(i)));
      }
      const auto last_index = b.make_string("last stable slice");
      const auto empty_index = b.make_string("");
      document doc = b.finish(b.make_array({first_index, last_index, empty_index}));
      const value root = doc.root();
      const std::string_view first = root[0].as_string();
      const std::string_view last = root[1].as_string();
      check_eq(first, std::string_view{"first stable slice"});
      check_eq(last, std::string_view{"last stable slice"});
      check_eq(first.size(), std::size_t{18});
      check_eq(last.front(), 'l');
      check_eq(last.back(), 'e');
      check_eq(root[2].as_string(), std::string_view{});
      check(root[2].is_string(), "empty arena string type stable");
      for (int i = 0; i < 20; ++i) {
        check_eq(doc.root()[0].as_string(), first);
        check_eq(doc.root()[1].as_string(), last);
      }
    }};

// @test engine.document.move_preserves_capacity_and_content
[[maybe_unused]] static const registrar test_engine_document_move_preserves_capacity_and_content{
    "engine.document.move_preserves_capacity_and_content", [] {
      builder b;
      b.reserve(128, 256, 16, 16);
      const auto text = b.make_string("capacity text");
      const auto object = b.make_object({{"text", text}});
      document original = b.finish(object);
      const std::size_t original_capacity = original.capacity();
      const std::size_t original_nodes = original.node_count();
      document moved{std::move(original)};
      check(moved.capacity() >= original_capacity, "capacity covers requested size");
      check_eq(moved.node_count(), original_nodes);
      check_eq(moved.root()["text"].as_string(), std::string_view{"capacity text"});
      document assigned;
      assigned = std::move(moved);
      check_eq(assigned.root()["text"].as_string(), std::string_view{"capacity text"});
      check(assigned.capacity() >= std::size_t{128}, "capacity covers requested size");
      check_eq(assigned.node_count(), original_nodes);
    }};

// @test engine.builder.finish_root_bounds_and_scalar_lookup
[[maybe_unused]] static const registrar test_engine_builder_finish_root_bounds_and_scalar_lookup{
    "engine.builder.finish_root_bounds_and_scalar_lookup", [] {
      builder b;
      b.reserve(4, 0, 0, 0);
      const auto a = b.make_int64(11);
      const auto c = b.make_string("two");
      document at_size = b.finish(b.make_bool(true));
      static_cast<void>(a);
      static_cast<void>(c);
      check_eq(at_size.node_count(), std::size_t{4});
      check_eq(at_size.root().as_bool(), true);
      check(at_size.root()[std::size_t{0}].is_null(), "bool root index zero null");
      check_eq(at_size.root().type(), kind::boolean);

      builder bounds;
      static_cast<void>(bounds.make_int64(1));
      document invalid = bounds.finish(std::numeric_limits<std::uint32_t>::max());
      check(invalid.root().is_null(), "max root index falls back null");
      check_eq(invalid.node_count(), std::size_t{2});
    }};

// @test engine.builder.double_range_lazy_decoding
[[maybe_unused]] static const registrar test_engine_builder_double_range_lazy_decoding{
    "engine.builder.double_range_lazy_decoding", [] {
      builder b;
      const std::uint32_t base = b.bind_source("12.5 -0.0 1e309");
      const auto positive = b.make_double_range(base, 4);
      const auto negative_zero = b.make_double_range(base + 5, 4);
      const auto invalid = b.make_double_range(base + 10, 5);
      const auto missing = b.make_double_range(9999, 4);
      const auto root =
          b.make_array({positive, negative_zero, invalid, missing});
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      auto options = reflect::sanitize::runtime::build_default_options();
      options.continue_mode = true;
      options.exit_on_error = false;
      reflect::sanitize::runtime::reset_runtime(options);
#endif
      document doc = b.finish(root);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(reflect::sanitize::runtime::active_runtime().violation_seen,
            "raw floating range violation reported");
      reflect::sanitize::runtime::reset_runtime_to_defaults();
#endif
      check(doc.root()[0].is_double(), "range node is double");
      check_eq(doc.root()[0].as_double(), 12.5);
      check_eq(doc.root()[0].as_int64(), std::int64_t{0});
      check_eq(doc.root()[0].size(), std::size_t{0});
      const double zero = doc.root()[1].as_double();
      check_eq(zero, 0.0);
      check(std::signbit(zero), "range negative zero sign preserved");
      check_eq(doc.root()[2].as_double(), 0.0);
      check_eq(doc.root()[3].as_double(), 0.0);
      document moved{std::move(doc)};
      check_eq(moved.root()[0].as_double(), 12.5);
    }};

// @test engine.builder.member_key_equals
[[maybe_unused]] static const registrar test_engine_builder_member_key_equals{
    "engine.builder.member_key_equals", [] {
      builder keys;
      const auto value = keys.make_int64(2);
      const auto object =
          keys.make_object({{"alpha", value}, {"", value}, {"beta", value}});
      check_eq(keys.member_key_equals(0, "alpha", 5), true);
      check_eq(keys.member_key_equals(0, "alphb", 5), false);
      check_eq(keys.member_key_equals(0, "alpha", 4), false);
      check_eq(keys.member_key_equals(1, "", 0), true);
      check_eq(keys.member_key_equals(2, "beta", 4), true);
      check_eq(keys.member_key_equals(3, "beta", 4), false);
      check_eq(keys.member_key_equals(0, nullptr, 0), false);
      document doc = keys.finish(object);
      check_eq(doc.root().size(), std::size_t{3});
    }};


// @test engine.value.double_range_cache_repeated_reads
[[maybe_unused]] static const registrar test_engine_value_double_range_cache_repeated_reads{
    "engine.value.double_range_cache_repeated_reads", [] {
      builder b;
      const std::uint32_t base = b.bind_source("12.5 -0.0 1e309 3.25e2");
      const auto positive = b.make_double_range(base, 4);
      const auto negative_zero = b.make_double_range(base + 5, 4);
      const auto invalid = b.make_double_range(base + 10, 5);
      const auto scaled = b.make_double_range(base + 16, 6);
      document doc =
          b.finish(b.make_array({positive, negative_zero, invalid, scaled}));
      for (int round = 0; round < 4; ++round) {
        check_eq(doc.root()[std::size_t{0}].as_double(), 12.5);
        const double zero = doc.root()[std::size_t{1}].as_double();
        check_eq(zero, 0.0);
        check(std::signbit(zero), "negative zero sign kept across cache");
        check_eq(doc.root()[std::size_t{2}].as_double(), 0.0);
        check_eq(doc.root()[std::size_t{3}].as_double(), 325.0);
      }
      document moved{std::move(doc)};
      check_eq(moved.root()[std::size_t{0}].as_double(), 12.5);
      check_eq(moved.root()[std::size_t{3}].as_double(), 325.0);
    }};

// @test engine.builder.member_range_helpers
[[maybe_unused]] static const registrar test_engine_builder_member_range_helpers{
    "engine.builder.member_range_helpers", [] {
      builder b;
      const std::uint32_t key = b.append_text("key");
      const std::uint32_t other = b.append_text("other");
      const std::uint32_t same = b.append_text("key");
      const auto value = b.make_int64(7);
      b.push_member_range(key, 3, value);
      b.push_member_range(other, 5, value);
      check_eq(b.member_count(), std::size_t{2});
      check_eq(b.find_member_duplicate(0, 2, same, 3), std::size_t{0});
      check_eq(b.find_member_duplicate(0, 2, other, 5), std::size_t{1});
      check_eq(b.find_member_duplicate(0, 2, key, 2), std::size_t{2});
      check_eq(b.find_member_duplicate(1, 1, key, 3), std::size_t{1});
      check(b.text_range_equals(key, 3, same, 3), "equal ranges match");
      check(!b.text_range_equals(key, 3, other, 5), "different length");
      check(!b.text_range_equals(key, 3, other, 3), "different bytes");
      check(!b.text_range_equals(9999, 3, key, 3), "out of range false");
    }};

// @test engine.builder.malformed_member_ranges_rejected
[[maybe_unused]] static const registrar test_engine_builder_malformed_member_ranges{
    "engine.builder.malformed_member_ranges_rejected", [] {
      builder b;
      const std::uint32_t key = b.append_text("key");
      const auto value = b.make_int64(7);
      b.push_member_range(key, 3, value);
      b.push_member_range(9999, 3, value);
      b.push_member_range(100, 0, value);
      check_eq(b.member_key(0), std::string_view{"key"});
      check_eq(b.member_key(1), std::string_view{});
      check_eq(b.member_key(2), std::string_view{});
      check_eq(b.find_member_duplicate(0, 3, key, 3), std::size_t{0});
      check_eq(b.find_member_duplicate(1, 3, key, 3), std::size_t{3});
      const std::uint32_t empty = b.append_text("");
      check_eq(b.find_member_duplicate(2, 3, empty, 0), std::size_t{2});
      check(!b.member_key_equals(0, nullptr, 3),
            "null bytes never compare equal to a non-empty key");
      check(b.member_key_equals(2, nullptr, 0),
            "empty key compares equal with null and zero length");
      check(!b.text_range_equals(9999, 3, key, 3),
            "out-of-range text compare is false");
    }};

// @test engine.pool.thread_teardown_ordering
[[maybe_unused]] static const registrar test_engine_pool_thread_teardown_ordering{
    "engine.pool.thread_teardown_ordering", [] {
      std::thread worker([] {
        thread_local document held;
        check_eq(held.node_count(), std::size_t{0});
        builder b;
        const auto key = b.append_text("a");
        const auto value = b.make_int64(5);
        b.push_member_range(key, 1, value);
        held = b.finish(b.make_object_since(0));
        check_eq(held.root()["a"].as_int64(), std::int64_t{5});
      });
      worker.join();
      check(true, "thread-local document teardown succeeded");
    }};


// @test engine.value.double_range_concurrent_const_reads
[[maybe_unused]] static const registrar test_engine_value_double_range_concurrent_const_reads{
    "engine.value.double_range_concurrent_const_reads", [] {
      builder b;
      const std::uint32_t base = b.bind_source("-0.0 12.5 1.25e2");
      const auto negative_zero = b.make_double_range(base, 4);
      const auto positive = b.make_double_range(base + 5, 4);
      const auto scaled = b.make_double_range(base + 10, 6);
      document doc = b.finish(
          b.make_array({negative_zero, positive, scaled}));
      std::atomic<bool> ok{true};
      auto reader = [&doc, &ok]() {
        for (int round = 0; round < 200; ++round) {
          const double zero = doc.root()[std::size_t{0}].as_double();
          if (!(zero == 0.0 && std::signbit(zero))) {
            ok.store(false, std::memory_order_relaxed);
          }
          if (doc.root()[std::size_t{1}].as_double() != 12.5) {
            ok.store(false, std::memory_order_relaxed);
          }
          if (doc.root()[std::size_t{2}].as_double() != 125.0) {
            ok.store(false, std::memory_order_relaxed);
          }
        }
      };
      std::thread first(reader);
      std::thread second(reader);
      std::thread third(reader);
      first.join();
      second.join();
      third.join();
      check(ok.load(std::memory_order_relaxed),
            "concurrent lazy double reads consistent");
    }};

// @test engine.pool.thread_churn_bounded
[[maybe_unused]] static const registrar test_engine_pool_thread_churn_bounded{
    "engine.pool.thread_churn_bounded", [] {
      std::atomic<bool> ok{true};
      for (int round = 0; round < 4; ++round) {
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 4; ++worker) {
          workers.emplace_back([&ok] {
            builder b;
            b.reserve(64, 256, 32, 32);
            const auto text = b.make_string("payload");
            const auto number = b.make_int64(9);
            const auto object =
                b.make_object({{"text", text}, {"number", number}});
            document doc = b.finish(object);
            if (doc.root()["text"].as_string() != std::string_view{"payload"} ||
                doc.root()["number"].as_int64() != std::int64_t{9}) {
              ok.store(false, std::memory_order_relaxed);
            }
          });
        }
        for (std::thread& worker : workers) {
          worker.join();
        }
      }
      check(ok.load(std::memory_order_relaxed), "thread pool churn completed");
    }};

// @test engine.builder.arena_growth_boundaries
[[maybe_unused]] static const registrar test_engine_builder_arena_growth_boundaries{
    "engine.builder.arena_growth_boundaries", [] {
      builder b;
      constexpr int count = 300;
      std::vector<std::uint32_t> values;
      values.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        values.push_back(b.make_string("value-" + std::to_string(i)));
      }
      const std::size_t member_mark = b.member_mark();
      for (int i = 0; i < count; ++i) {
        const std::string key = "key_" + std::to_string(i);
        const std::uint32_t key_offset = b.append_text(std::string_view{key});
        b.push_member_range(key_offset, static_cast<std::uint32_t>(key.size()),
                            values[static_cast<std::size_t>(i)]);
      }
      const std::uint32_t object = b.make_object_since(member_mark);
      const std::size_t element_mark = b.element_mark();
      for (int i = 0; i < count; ++i) {
        b.push_element(object);
      }
      const std::uint32_t root = b.make_array_since(element_mark);
      document doc = b.finish(root);
      check(doc.capacity() >= doc.node_count(), "node capacity covers growth");
      check_eq(doc.node_count(), static_cast<std::size_t>(count) + 3U);
      check_eq(doc.root().size(), static_cast<std::size_t>(count));
      check_eq(doc.root()[std::size_t{0}].size(),
               static_cast<std::size_t>(count));
      check_eq(doc.root()[std::size_t{0}].key_at(0),
               std::string_view{"key_0"});
      check_eq(doc.root()[std::size_t{0}].key_at(299),
               std::string_view{"key_299"});
      check_eq(doc.root()[std::size_t{0}]["key_0"].as_string(),
               std::string_view{"value-0"});
      check_eq(doc.root()[std::size_t{0}]["key_299"].as_string(),
               std::string_view{"value-299"});
      check_eq(doc.root()[std::size_t{299}]["key_150"].as_string(),
               std::string_view{"value-150"});
    }};

// @test engine.builder.growth_boundaries_large_flat
[[maybe_unused]] static const registrar test_engine_builder_growth_boundaries_large_flat{
    "engine.builder.growth_boundaries_large_flat", [] {
      builder b;
      const std::size_t first_count = 5000;
      const std::size_t first_mark = b.element_mark();
      for (std::size_t index = 0; index < first_count; ++index) {
        const auto node = b.make_int64(static_cast<std::int64_t>(index * 3));
        b.push_element(node);
      }
      const auto first_array = b.make_array_since(first_mark);

      const std::size_t second_count = 3000;
      const std::size_t second_mark = b.element_mark();
      for (std::size_t index = 0; index < second_count; ++index) {
        const auto node = b.make_int64(
            static_cast<std::int64_t>(index * 5 + 1));
        b.push_element(node);
      }
      const auto second_array = b.make_array_since(second_mark);

      const auto root = b.make_array({first_array, second_array});
      document doc = b.finish(root);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root()[std::size_t{0}].size(), first_count);
      check_eq(doc.root()[std::size_t{1}].size(), second_count);
      check_eq(doc.root()[std::size_t{0}][std::size_t{0}].as_int64(),
               std::int64_t{0});
      check_eq(
          doc.root()[std::size_t{0}][first_count - 1].as_int64(),
          static_cast<std::int64_t>((first_count - 1) * 3));
      check_eq(
          doc.root()[std::size_t{1}][second_count - 1].as_int64(),
          static_cast<std::int64_t>((second_count - 1) * 5 + 1));
      check(doc.capacity() >= doc.node_count(),
            "capacity covers grown node arena");

      const auto reuse_value = b.make_int64(77);
      document reused = b.finish(reuse_value);
      check_eq(reused.root().as_int64(), std::int64_t{77});
      check_eq(reused.node_count(), std::size_t{2});
    }};

// @test engine.builder.large_object_members_reserve_and_alias
[[maybe_unused]] static const registrar test_engine_builder_large_object_members_reserve_and_alias{
    "engine.builder.large_object_members_reserve_and_alias", [] {
      builder b;
      const std::size_t count = 2048;
      std::vector<std::string> keys;
      keys.reserve(count);
      std::vector<builder::object_entry> entries;
      entries.reserve(count);
      for (std::size_t index = 0; index < count; ++index) {
        keys.push_back("field_" + std::to_string(index));
        const auto value = b.make_int64(static_cast<std::int64_t>(index));
        entries.push_back(builder::object_entry{keys.back(), value});
      }
      const auto object = b.make_object(std::move(entries));
      document doc = b.finish(object);
      check_eq(doc.root().size(), count);
      check_eq(doc.root().key_at(0), std::string_view{"field_0"});
      check_eq(doc.root().key_at(count / 2),
               std::string_view{"field_1024"});
      check_eq(doc.root().key_at(count - 1),
               std::string_view{"field_2047"});
      check_eq(doc.root()[0].as_int64(), std::int64_t{0});
      check_eq(doc.root()[count - 1].as_int64(), std::int64_t{2047});

      builder aliased;
      aliased.reserve(16, 512, 8, 8);
      const std::uint32_t base = aliased.append_text("alpha-beta");
      const std::uint32_t number = aliased.make_int64(5);
      std::vector<builder::object_entry> alias_entries;
      alias_entries.push_back(builder::object_entry{
          aliased.text_view(base, 5), number});
      alias_entries.push_back(builder::object_entry{
          aliased.text_view(base + 6, 4), number});
      const auto alias_object = aliased.make_object(std::move(alias_entries));
      document alias_doc = aliased.finish(alias_object);
      check_eq(alias_doc.root().size(), std::size_t{2});
      check_eq(alias_doc.root().key_at(0), std::string_view{"alpha"});
      check_eq(alias_doc.root().key_at(1), std::string_view{"beta"});
      check_eq(alias_doc.root()["alpha"].as_int64(), std::int64_t{5});
      check_eq(alias_doc.root()["beta"].as_int64(), std::int64_t{5});
    }};

// @test engine.builder.aliased_text_growth_preserves_bytes
[[maybe_unused]] static const registrar test_engine_builder_aliased_text_growth_preserves_bytes{
    "engine.builder.aliased_text_growth_preserves_bytes", [] {
      builder b;
      b.reserve(16, 10, 4, 4);
      const std::uint32_t base = b.append_text("alpha-beta");
      const std::uint32_t number = b.make_int64(5);
      std::vector<builder::object_entry> entries;
      entries.push_back(builder::object_entry{b.text_view(base, 5), number});
      entries.push_back(builder::object_entry{b.text_view(base + 6, 4), number});
      const auto object = b.make_object(std::move(entries));
      document doc = b.finish(object);
      check_eq(doc.root().size(), std::size_t{2});
      check_eq(doc.root().key_at(0), std::string_view{"alpha"});
      check_eq(doc.root().key_at(1), std::string_view{"beta"});
      check_eq(doc.root()["alpha"].as_int64(), std::int64_t{5});
      check_eq(doc.root()["beta"].as_int64(), std::int64_t{5});

      builder from;
      from.reserve(16, 10, 4, 4);
      const std::uint32_t from_base = from.append_text("alpha-beta");
      const std::uint32_t from_value = from.make_int64(6);
      const std::array<builder::object_entry, 2> source{{
          builder::object_entry{from.text_view(from_base, 5), from_value},
          builder::object_entry{from.text_view(from_base + 6, 4), from_value}}};
      const auto from_object =
          from.make_object_from(source.data(), source.size());
      document from_doc = from.finish(from_object);
      check_eq(from_doc.root().size(), std::size_t{2});
      check_eq(from_doc.root().key_at(0), std::string_view{"alpha"});
      check_eq(from_doc.root().key_at(1), std::string_view{"beta"});
      check_eq(from_doc.root()["alpha"].as_int64(), std::int64_t{6});
      check_eq(from_doc.root()["beta"].as_int64(), std::int64_t{6});

      builder text_builder;
      text_builder.reserve(8, 8, 0, 0);
      const std::uint32_t text_base = text_builder.append_text("abcdefgh");
      const auto copied =
          text_builder.make_string(text_builder.text_view(text_base, 8));
      const std::uint32_t extended =
          text_builder.append_text(text_builder.text_view(text_base, 8));
      const std::uint32_t bound =
          text_builder.bind_source(text_builder.text_view(text_base, 8));
      const auto member_value = text_builder.make_int64(7);
      text_builder.push_member(text_builder.text_view(text_base, 8),
                               member_value);
      check_eq(text_builder.member_key(0), std::string_view{"abcdefgh"});
      check(text_builder.text_range_equals(text_base, 8, extended, 8),
            "append_text alias copied");
      check(text_builder.text_range_equals(text_base, 8, bound, 8),
            "bind_source alias copied");
      const auto text_root = text_builder.make_array({copied, member_value});
      document text_doc = text_builder.finish(text_root);
      check_eq(text_doc.root().size(), std::size_t{2});
      check_eq(text_doc.root()[std::size_t{0}].as_string(),
               std::string_view{"abcdefgh"});
    }};

// @test engine.builder.bind_source_external_aliasing
[[maybe_unused]] static const registrar test_engine_builder_bind_source_external_aliasing{
    "engine.builder.bind_source_external_aliasing", [] {
      {
        builder b;
        b.reserve(16, 16, 4, 4);
        const std::uint32_t base = b.append_text("abcdefgh");
        const std::uint32_t copied =
            b.bind_source_external(b.text_view(base, 8));
        check(copied < std::uint32_t{0x80000000U},
              "builder-arena view falls back to arena offset");
        b.append_text(std::string(64U, 'x'));
        const std::uint32_t text_node = b.make_string_range(copied + 2U, 3U);
        const std::uint32_t number = b.make_int64(1);
        document doc = b.finish(b.make_array({text_node, number}));
        check_eq(doc.root().size(), std::size_t{2});
        check_eq(doc.root()[std::size_t{0}].as_string(),
                 std::string_view{"cde"});
      }
      {
        std::string first = "alpha-beta";
        std::string second = "gamma-delta";
        builder b;
        const std::uint32_t first_base = b.bind_source_external(first);
        const std::uint32_t first_node =
            b.make_string_range(first_base, 5U);
        const std::uint32_t second_base = b.bind_source_external(second);
        const std::uint32_t second_node =
            b.make_string_range(second_base, 5U);
        document doc = b.finish(b.make_array({first_node, second_node}));
        check_eq(doc.root().size(), std::size_t{2});
        check_eq(doc.root()[std::size_t{0}].as_string(),
                 std::string_view{"alpha"});
        check_eq(doc.root()[std::size_t{1}].as_string(),
                 std::string_view{"gamma"});
      }
      {
        std::string source = "same-source";
        builder b;
        const std::uint32_t first_base = b.bind_source_external(source);
        const std::uint32_t second_base = b.bind_source_external(source);
        check_eq(first_base, second_base);
        const std::uint32_t first_node = b.make_string_range(first_base, 4U);
        const std::uint32_t second_node =
            b.make_string_range(second_base + 5U, 6U);
        document doc = b.finish(b.make_array({first_node, second_node}));
        check_eq(doc.root()[std::size_t{0}].as_string(),
                 std::string_view{"same"});
        check_eq(doc.root()[std::size_t{1}].as_string(),
                 std::string_view{"source"});
      }
    }};

// @test engine.document.deep_move_clear_reuse_checksum
[[maybe_unused]] static const registrar test_engine_document_deep_move_clear_reuse_checksum{
    "engine.document.deep_move_clear_reuse_checksum", [] {
      constexpr int depth_count = 300;
      constexpr std::uint64_t seed = 1469598103934665603ULL;
      auto build_deep = []() {
        builder b;
        b.reserve(2048, 4096, 1024, 1024);
        std::uint32_t current = b.make_int64(7);
        for (int depth = 0; depth < depth_count; ++depth) {
          if ((depth & 1) == 0) {
            current = b.make_array({current});
          } else {
            const auto marker = b.make_int64(depth);
            current = b.make_object({{"k", current}, {"d", marker}});
          }
        }
        return b.finish(current);
      };

      document deep = build_deep();
      const std::uint64_t expected = hash_value_tree(deep.root(), seed);
      value cursor = deep.root();
      for (int depth = depth_count - 1; depth >= 0; --depth) {
        if ((depth & 1) == 0) {
          check(cursor.is_array(), "deep array layer type");
          cursor = cursor[std::size_t{0}];
        } else {
          check(cursor.is_object(), "deep object layer type");
          check_eq(cursor["d"].as_int64(), std::int64_t{depth});
          cursor = cursor["k"];
        }
      }
      check_eq(cursor.as_int64(), std::int64_t{7});

      document moved{std::move(deep)};
      check_eq(hash_value_tree(moved.root(), seed), expected);
      builder other;
      const auto flag = other.make_bool(true);
      document target = other.finish(flag);
      target = std::move(moved);
      check_eq(hash_value_tree(target.root(), seed), expected);

      document second = build_deep();
      check_eq(hash_value_tree(second.root(), seed), expected);

      builder small;
      const auto small_value = small.make_string("clear");
      document replacement = small.finish(small_value);
      target = std::move(replacement);
      check_eq(target.root().as_string(), std::string_view{"clear"});
      check_eq(hash_value_tree(second.root(), seed), expected);
    }};

// @test engine.pool.large_reserve_reuse_and_flush
[[maybe_unused]] static const registrar test_engine_pool_large_reserve_reuse_and_flush{
    "engine.pool.large_reserve_reuse_and_flush", [] {
      constexpr std::size_t boundary = std::size_t{4} * 1024 * 1024;
      constexpr std::size_t large_nodes = boundary / 16 + 1;
      constexpr std::size_t large_elements = boundary / 4 + 1;
      constexpr std::size_t large_members = boundary / 12 + 1;
      constexpr std::size_t large_text = boundary + 1;
      auto build = [](std::size_t nodes, std::string_view text) {
        builder b;
        b.reserve(nodes, large_text, large_elements, large_members);
        const auto value = b.make_string(text);
        return b.finish(value);
      };

      for (int repeat = 0; repeat < 3; ++repeat) {
        document doc = build(large_nodes, "large-arena");
        check(doc.capacity() >= large_nodes,
              "large node reserve capacity preserved");
        check_eq(doc.root().as_string(), std::string_view{"large-arena"});
        document moved{std::move(doc)};
        check_eq(moved.root().as_string(), std::string_view{"large-arena"});
      }

      document first = build(large_nodes, "first-large");
      document shifted = build(large_nodes + 1, "shifted-large");
      check(shifted.capacity() >= large_nodes + 1,
            "shifted large reserve capacity preserved");
      check_eq(shifted.root().as_string(),
               std::string_view{"shifted-large"});
      first = std::move(shifted);
      check_eq(first.root().as_string(), std::string_view{"shifted-large"});
      check(first.capacity() >= large_nodes + 1,
            "moved large capacity preserved");
    }};

// @test engine.pool.large_block_thread_churn
[[maybe_unused]] static const registrar test_engine_pool_large_block_thread_churn{
    "engine.pool.large_block_thread_churn", [] {
      constexpr std::size_t large_nodes =
          (std::size_t{4} * 1024 * 1024) / 16 + 1;
      std::atomic<bool> ok{true};
      std::vector<std::thread> workers;
      for (int worker = 0; worker < 3; ++worker) {
        workers.emplace_back([&ok, worker] {
          const std::size_t nodes =
              large_nodes + static_cast<std::size_t>(worker);
          for (int round = 0; round < 6; ++round) {
            builder b;
            b.reserve(nodes, 0, 0, 0);
            const auto value = b.make_int64(worker);
            document doc = b.finish(value);
            if (doc.capacity() < nodes ||
                doc.root().as_int64() != static_cast<std::int64_t>(worker)) {
              ok.store(false, std::memory_order_relaxed);
            }
          }
        });
      }
      for (std::thread& worker : workers) {
        worker.join();
      }
      check(ok.load(std::memory_order_relaxed),
            "large block concurrent reuse completed");
    }};

// @test engine.builder.storage_limit_guards
[[maybe_unused]] static const registrar test_engine_builder_storage_limits{
    "engine.builder.storage_limit_guards", [] {
      constexpr std::size_t limit =
          static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
      auto expect_limit = [](auto&& call, std::string_view message) {
        bool threw = false;
        try {
          call();
        } catch (const std::length_error& problem) {
          threw = true;
          check_eq(std::string_view{problem.what()}, message);
        } catch (...) {
          check(false, "unexpected exception type for builder limit");
        }
        check(threw, "builder storage limit throws length_error");
      };
      builder b;
      expect_limit([&] { b.reserve(limit + 1, 0, 0, 0); },
                   "document nodes exceed 32-bit storage limit");
      expect_limit([&] { b.reserve(0, limit + 1, 0, 0); },
                   "document text exceeds 32-bit storage limit");
      expect_limit([&] { b.reserve(0, 0, limit + 1, 0); },
                   "document elements exceed 32-bit storage limit");
      expect_limit([&] { b.reserve(0, 0, 0, limit + 1); },
                   "document members exceed 32-bit storage limit");

      std::uint32_t dummy_element = 0;
      expect_limit(
          [&] { b.make_array_from(&dummy_element, limit + 1); },
          "document elements exceed 32-bit storage limit");
      builder::object_entry dummy_entry{"key", 0};
      expect_limit(
          [&] { b.make_object_from(&dummy_entry, limit + 1); },
          "document members exceed 32-bit storage limit");
      builder::range_entry dummy_range{};
      expect_limit(
          [&] { b.make_object_from_ranges(&dummy_range, limit + 1); },
          "document members exceed 32-bit storage limit");
      check(b.make_array_from(nullptr, limit + 1) != 0,
            "null element pointer still treats count as zero");
      check(b.make_object_from(nullptr, limit + 1) != 0,
            "null member pointer still treats count as zero");

      builder checked;
      const std::size_t element_mark = checked.element_mark();
      const std::size_t member_mark = checked.member_mark();
      expect_limit(
          [&] { checked.make_array_since(limit + 1); },
          "document elements exceed 32-bit storage limit");
      check_eq(checked.element_mark(), element_mark);
      check_eq(checked.member_mark(), member_mark);
      expect_limit(
          [&] { checked.make_object_since(limit + 1); },
          "document members exceed 32-bit storage limit");
      check_eq(checked.element_mark(), element_mark);
      check_eq(checked.member_mark(), member_mark);

      const std::uint32_t zero_ranges =
          checked.make_object_from_ranges(nullptr, limit + 1);
      check(zero_ranges != 0,
            "null range pointer still treats count as zero");
      const std::uint32_t empty_array =
          checked.make_array_since(checked.element_mark());
      const std::uint32_t empty_object =
          checked.make_object_since(checked.member_mark());
      const std::uint32_t marker = checked.make_int64(7);
      const std::uint32_t root = checked.make_array(
          {empty_array, empty_object, zero_ranges, marker});
      document doc = checked.finish(root);
      check_eq(doc.node_count(), std::size_t{6});
      check_eq(doc.root().size(), std::size_t{4});
      check(doc.root()[std::size_t{0}].is_array() &&
                doc.root()[std::size_t{0}].size() == 0,
            "zero-count array has no elements");
      check(doc.root()[std::size_t{1}].is_object() &&
                doc.root()[std::size_t{1}].size() == 0,
            "zero-count object has no members");
      check(doc.root()[std::size_t{2}].is_object() &&
                doc.root()[std::size_t{2}].size() == 0,
            "zero-count range object has no members");
      check_eq(doc.root()[std::size_t{3}].as_int64(), std::int64_t{7});

      const auto final_root = b.make_object({{"ok", b.make_int64(9)}});
      document final_doc = b.finish(final_root);
      check_eq(final_doc.root()["ok"].as_int64(), std::int64_t{9});
      check_eq(final_doc.root().size(), std::size_t{1});
    }};


// @test engine.document.move_construct_handles_follow_storage
[[maybe_unused]] static const registrar test_engine_document_move_construct_handles_follow{
    "engine.document.move_construct_handles_follow_storage", [] {
      builder b;
      const auto text = b.make_string("moved text");
      const auto count = b.make_int64(17);
      const auto array = b.make_array({text, count});
      const auto root = b.make_object({{"text", text}, {"array", array}});
      auto source = std::make_unique<document>(b.finish(root));
      const value text_handle = (*source)["text"];
      const value array_handle = (*source)["array"];
      const value count_handle = array_handle[1];
      const value missing_handle = (*source)["missing"];
      const std::string_view text_slice = text_handle.as_string();
      const std::string_view key_slice = source->root().key_at(0);
      const reflect::engine::array_view elements = array_handle.elements();
      const reflect::engine::object_view members = source->root().members();
      const reflect::engine::member_view first_member = *members.begin();
      const std::string_view first_member_key = first_member.key;
      document moved{std::move(*source)};
      source.reset();

      check(moved.root().is_object(), "moved-to root remains object");
      check_eq(moved.root()["text"].as_string(), std::string_view{"moved text"});
      check_eq(moved.root()["array"][1].as_int64(), std::int64_t{17});

      check(text_handle.valid(), "moved string handle remains valid");
      check(text_handle.is_string(), "moved string handle keeps kind");
      check_eq(text_handle.as_string(), std::string_view{"moved text"});
      check_eq(text_slice, std::string_view{"moved text"});
      check_eq(key_slice, std::string_view{"text"});
      check(array_handle.valid(), "moved array handle remains valid");
      check_eq(array_handle.size(), std::size_t{2});
      check(count_handle.valid(), "moved child handle remains valid");
      check_eq(count_handle.as_int64(), std::int64_t{17});
      check(missing_handle.valid(), "moved missing-key handle stays valid null");
      check(missing_handle.is_null(), "moved missing-key handle is null");
      check_eq(elements.size(), std::size_t{2});
      check_eq((*elements.begin()).as_string(), std::string_view{"moved text"});
      check_eq(members.size(), std::size_t{2});
      check_eq(first_member_key, std::string_view{"text"});
      check(first_member.value.valid(), "moved member value remains valid");
      check_eq(first_member.value.as_string(),
               std::string_view{"moved text"});

      std::size_t visited = 0;
      for (const auto& member : members) {
        if (visited == 0) {
          check_eq(member.key, std::string_view{"text"});
          check_eq(member.value.as_string(), std::string_view{"moved text"});
        } else {
          check_eq(member.key, std::string_view{"array"});
          check_eq(member.value.size(), std::size_t{2});
        }
        ++visited;
      }
      check_eq(visited, std::size_t{2});
      std::size_t total = 0;
      for (const value item : elements) {
        if (total == 1) {
          check_eq(item.as_int64(), std::int64_t{17});
        }
        ++total;
      }
      check_eq(total, std::size_t{2});
    }};

// @test engine.document.move_assign_invalidates_target_handles
[[maybe_unused]] static const registrar test_engine_document_move_assign_invalidates_target{
    "engine.document.move_assign_invalidates_target_handles", [] {
      builder target_builder;
      const auto old_text = target_builder.make_string("old target");
      const auto old_number = target_builder.make_int64(3);
      const auto old_array =
          target_builder.make_array({old_number, old_number});
      const auto old_root = target_builder.make_object(
          {{"old", old_text}, {"items", old_array}});
      document target = target_builder.finish(old_root);
      const value old_handle = target.root()["old"];
      const value old_array_handle = target.root()["items"];
      const reflect::engine::array_view old_elements =
          old_array_handle.elements();
      const reflect::engine::object_view old_members =
          target.root().members();
      const reflect::engine::member_view old_first = *old_members.begin();
      const std::string_view old_slice = old_handle.as_string();

      value source_handle;
      value source_child;
      reflect::engine::array_view source_elements;
      reflect::engine::object_view source_members;
      std::string_view source_slice;
      std::string_view source_key_slice;
      {
        builder source_builder;
        const auto new_text = source_builder.make_string("new source");
        const auto new_array = source_builder.make_array(
            {source_builder.make_int64(5), source_builder.make_int64(6),
             source_builder.make_int64(7)});
        const auto source_root = source_builder.make_object(
            {{"new", new_text}, {"list", new_array}});
        document source = source_builder.finish(source_root);
        source_handle = source.root()["new"];
        source_child = source.root()["list"][2];
        source_elements = source.root()["list"].elements();
        source_members = source.root().members();
        source_slice = source_handle.as_string();
        source_key_slice = source.root().key_at(0);

        target = std::move(source);
      }

      check_eq(target.root()["new"].as_string(), std::string_view{"new source"});
      check_eq(target.root()["list"][2].as_int64(), std::int64_t{7});

      check(!old_handle.valid(), "overwritten target handle invalidated");
      check_eq(old_handle.type(), kind::null_value);
      check(old_handle.is_null(), "invalidated target handle reports null");
      check(old_handle.failed(), "invalidated target handle failed()");
      check_eq(old_handle.as_string(), std::string_view{});
      check_eq(old_handle.as_int64(), std::int64_t{0});
      check_eq(old_handle.as_double(), 0.0);
      check_eq(old_handle.as_bool(), false);
      check_eq(old_handle.size(), std::size_t{0});
      check(old_handle.empty(), "invalidated handle is empty");
      check(!old_handle.contains("x"), "invalidated handle contains nothing");
      check(!old_handle["old"].valid(), "invalidated child lookup invalid");
      check(!old_handle[std::size_t{0}].valid(),
            "invalidated index lookup invalid");
      check_eq(old_handle.key_at(0), std::string_view{});
      check(!old_handle.find("old").has_value(),
            "invalidated find returns nullopt");
      const auto failed = old_handle.get_string();
      check(!failed.has_value(), "invalidated checked access fails");
      check_eq(failed.error().code, reflect::engine::error_code::type_mismatch);
      check(old_handle.elements().empty(), "invalidated elements empty");
      check(old_handle.members().empty(), "invalidated members empty");
      check(old_handle.items().empty(), "invalidated items empty");
      check_eq(old_handle.elements().size(), std::size_t{0});
      check_eq(old_handle.members().size(), std::size_t{0});
      check(old_handle.elements().begin() == old_handle.elements().end(),
            "invalidated array iterators equal");
      check(old_handle.members().begin() == old_handle.members().end(),
            "invalidated object iterators equal");

      check(old_elements.empty(), "prior array view invalidated");
      check_eq(old_elements.size(), std::size_t{0});
      check(old_elements.begin() == old_elements.end(),
            "prior array view iterators collapse");
      check(old_members.empty(), "prior object view invalidated");
      check_eq(old_members.size(), std::size_t{0});
      check(old_members.begin() == old_members.end(),
            "prior object view iterators collapse");
      check(!old_first.value.valid(), "prior member value invalidated");
      check_eq(old_first.value.type(), kind::null_value);
      (void)old_slice;

      check(source_handle.valid(), "source handle follows target");
      check_eq(source_handle.as_string(), std::string_view{"new source"});
      check_eq(source_slice, std::string_view{"new source"});
      check_eq(source_key_slice, std::string_view{"new"});
      check(source_child.valid(), "source child handle follows target");
      check_eq(source_child.as_int64(), std::int64_t{7});
      check_eq(source_elements.size(), std::size_t{3});
      check_eq((*source_elements.begin()).as_int64(), std::int64_t{5});
      check_eq(source_members.size(), std::size_t{2});
      check_eq((*source_members.begin()).key, std::string_view{"new"});
      check_eq((*source_members.begin()).value.as_string(),
               std::string_view{"new source"});
    }};

// @test engine.document.move_assign_empty_target_follows_source
[[maybe_unused]] static const registrar test_engine_document_move_assign_empty_target{
    "engine.document.move_assign_empty_target_follows_source", [] {
      document moved;
      value stale;
      reflect::engine::array_view stale_elements;
      std::string_view stale_slice;
      {
        builder b;
        const auto text = b.make_string("follow me");
        const auto number = b.make_int64(41);
        const auto root = b.make_object(
            {{"text", text}, {"values", b.make_array({number})}});
        document source = b.finish(root);
        stale = source.root()["text"];
        stale_elements = source.root()["values"].elements();
        stale_slice = stale.as_string();
        moved = std::move(source);
      }
      check(moved.root().is_object(), "moved-to document owns content");
      check(stale.valid(), "stale source handle remains valid");
      check_eq(stale.as_string(), std::string_view{"follow me"});
      check_eq(stale_slice, std::string_view{"follow me"});
      check_eq(stale_elements.size(), std::size_t{1});
      check_eq((*stale_elements.begin()).as_int64(), std::int64_t{41});
    }};

// @test engine.builder.adopt_invalidates_prior_handles
[[maybe_unused]] static const registrar test_engine_builder_adopt_invalidates_handles{
    "engine.builder.adopt_invalidates_prior_handles", [] {
      builder first_builder;
      const auto first_text = first_builder.make_string("adopted");
      document first = first_builder.finish(first_text);
      const value stale = first.root();
      const std::string_view stale_slice = stale.as_string();

      builder reused;
      reused.adopt(std::move(first));
      check(!stale.valid(), "adopted document handles invalidated");
      check_eq(stale.type(), kind::null_value);
      check_eq(stale.as_string(), std::string_view{});
      (void)stale_slice;

      const auto replacement = reused.make_string("replacement");
      document result = reused.finish(replacement);
      check(!stale.valid(), "adopted handles stay invalid after finish");
      check_eq(result.root().as_string(), std::string_view{"replacement"});
      check_eq(result.node_count(), std::size_t{2});
    }};


// @test engine.builder.release_document_publishes_root
[[maybe_unused]] static const registrar test_engine_builder_release_document_publishes_root{
    "engine.builder.release_document_publishes_root", [] {
      builder b;
      const auto text = b.make_string("released");
      const auto number = b.make_int64(9);
      static_cast<void>(b.make_array({text, number}));
      document released = b.release_document();
      check_eq(released.node_count(), std::size_t{4});
      check(released.root().valid(),
            "fresh builder release_document publishes a valid root handle");
      check(released.root().is_null(),
            "unfinished root is the initial null node");
      check_eq(released.type(), kind::null_value);

      document moved{std::move(released)};
      check_eq(moved.node_count(), std::size_t{4});
      check(moved.root().valid(), "moved released root remains valid");

      builder reused;
      reused.adopt(std::move(moved));
      const auto replacement = reused.make_string("continued");
      document finished = reused.finish(replacement);
      check_eq(finished.root().as_string(), std::string_view{"continued"});
    }};

// @test engine.document.move_assign_repeated_reuse_bounded
[[maybe_unused]] static const registrar test_engine_document_move_assign_repeated_reuse{
    "engine.document.move_assign_repeated_reuse_bounded", [] {
      document target;
      value source_handle;
      value previous_target;
      constexpr int iterations = 2000;
      for (int iteration = 0; iteration < iterations; ++iteration) {
        builder b;
        const std::string text =
            "iteration-" + std::to_string(iteration);
        const auto node = b.make_string(text);
        document next = b.finish(node);
        if (iteration == 0) {
          source_handle = next.root();
        }
        previous_target = target.root();
        target = std::move(next);
        check_eq(target.root().as_string(), std::string_view{text});
        if (iteration == 0) {
          check(source_handle.valid(),
                "first source handle follows moved storage");
          check_eq(source_handle.as_string(),
                   std::string_view{"iteration-0"});
        } else {
          check(!source_handle.valid(),
                "source handle stays invalid after storage reuse");
          check_eq(source_handle.type(), kind::null_value);
          check_eq(source_handle.as_string(), std::string_view{});
          check(!previous_target.valid(),
                "previous target handle invalidated on reuse");
          check_eq(previous_target.type(), kind::null_value);
          check_eq(previous_target.as_string(), std::string_view{});
        }
      }
      check_eq(target.root().as_string(),
               std::string_view{"iteration-1999"});
    }};


// @test engine.document.concurrent_recycle_stale_handles
[[maybe_unused]] static const registrar test_engine_document_concurrent_recycle_stale{
    "engine.document.concurrent_recycle_stale_handles", [] {
      document target;
      value stale_text;
      value stale_item;
      reflect::engine::array_view stale_items;
      reflect::engine::object_view stale_members;
      std::string_view stale_slice;
      {
        builder b;
        const auto text = b.make_string("initial text");
        const auto number = b.make_int64(42);
        const auto array = b.make_array({number, text});
        const auto root =
            b.make_object({{"text", text}, {"items", array}});
        target = b.finish(root);
        stale_text = target.root()["text"];
        stale_item = target.root()["items"][0];
        stale_items = target.root()["items"].elements();
        stale_members = target.root().members();
        stale_slice = stale_text.as_string();
      }

      std::atomic<bool> stop{false};
      std::atomic<int> failures{0};
      auto reader = [&] {
        int rounds = 0;
        while (!stop.load(std::memory_order_acquire) || rounds < 5000) {
          value copy = stale_text;
          const kind current_kind = copy.type();
          if (current_kind != kind::string &&
              current_kind != kind::null_value) {
            ++failures;
          }
          const std::string_view text = copy.as_string();
          if (!text.empty() && text != std::string_view{"initial text"}) {
            ++failures;
          }
          if (stale_slice != std::string_view{"initial text"}) {
            ++failures;
          }
          const std::size_t element_count = stale_items.size();
          if (element_count != 0 && element_count != 2) {
            ++failures;
          }
          const std::size_t member_count = stale_members.size();
          if (member_count != 0 && member_count != 2) {
            ++failures;
          }
          value item = stale_item;
          const std::int64_t item_value = item.as_int64();
          if (item_value != 0 && item_value != 42) {
            ++failures;
          }
          ++rounds;
        }
      };
      auto writer = [&](int seed) {
        for (int iteration = 0; iteration < 1200; ++iteration) {
          builder b;
          const std::string text = "value-" + std::to_string(iteration) +
                                   "-" + std::to_string(seed);
          const auto text_index = b.make_string(text);
          const auto number = b.make_int64(iteration);
          const auto array = b.make_array({number, text_index});
          const auto root = b.make_object(
              {{"text", text_index}, {"items", array}});
          document next = b.finish(root);
          document local;
          local = std::move(next);
          if ((iteration & 7) == 0) {
            local = document{};
          }
        }
      };

      std::thread reader_thread{reader};
      std::thread writer_one{writer, 1};
      std::thread writer_two{writer, 2};
      for (int iteration = 0; iteration < 1200; ++iteration) {
        builder b;
        const std::string text =
            "target-" + std::to_string(iteration);
        const auto text_index = b.make_string(text);
        const auto number = b.make_int64(iteration);
        const auto array = b.make_array({number, text_index});
        const auto root = b.make_object(
            {{"text", text_index}, {"items", array}});
        target = b.finish(root);
        if ((iteration & 15) == 0) {
          target = document{};
        }
      }
      writer_one.join();
      writer_two.join();
      stop.store(true, std::memory_order_release);
      reader_thread.join();

      check_eq(failures.load(), 0);
      check(!stale_text.valid(),
            "stale handle invalid after concurrent recycling");
      check_eq(stale_text.type(), kind::null_value);
      check_eq(stale_text.as_string(), std::string_view{});
      check(!stale_item.valid(), "stale child handle invalid");
      check(stale_items.empty(), "stale array view empty after recycling");
      check(stale_members.empty(),
            "stale object view empty after recycling");
      check_eq(stale_slice, std::string_view{"initial text"});
    }};

// @test engine.value.checked_integer_and_container_getters
[[maybe_unused]] static const registrar test_engine_value_checked_getters{
    "engine.value.checked_integer_and_container_getters", [] {
      auto expect_failure = [](const auto& result,
                               reflect::engine::error_code code,
                               std::string_view message,
                               std::string_view what) {
        if (result.has_value()) {
          reflect::test::fail(std::string{what} + " unexpectedly succeeded");
          return;
        }
        const auto& error = result.error();
        check_eq(error.code, code);
        check_eq(error.message, std::string{message});
        check_eq(error.offset, std::size_t{0});
        check_eq(error.line, std::uint32_t{0});
        check_eq(error.column, std::uint32_t{0});
        check(error.path.empty(), "checked accessor error has empty path");
      };
      auto int_doc = [](std::int64_t number) {
        builder b;
        return b.finish(b.make_int64(number));
      };
      const document small = int_doc(42);
      check_eq(*small.root().get_int64(), std::int64_t{42});
      check_eq(*small.root().get_int32(), std::int32_t{42});
      check_eq(*small.root().get_int16(), std::int16_t{42});
      check_eq(*small.root().get_int8(), std::int8_t{42});
      check_eq(*small.root().get_uint64(), std::uint64_t{42});
      check_eq(*small.root().get_uint32(), std::uint32_t{42});
      check_eq(*small.root().get_uint16(), std::uint16_t{42});
      check_eq(*small.root().get_uint8(), std::uint8_t{42});

      const document narrow = int_doc(300);
      check_eq(*narrow.root().get_uint16(), std::uint16_t{300});
      check_eq(*narrow.root().get_int16(), std::int16_t{300});
      expect_failure(narrow.root().get_uint8(),
                     reflect::engine::error_code::out_of_range,
                     "integer out of range", "get_uint8 overflow");
      expect_failure(narrow.root().get_int8(),
                     reflect::engine::error_code::out_of_range,
                     "integer out of range", "get_int8 overflow");

      const document negative = int_doc(-7);
      check_eq(*negative.root().get_int8(), std::int8_t{-7});
      expect_failure(negative.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "negative get_uint64");
      expect_failure(negative.root().get_uint8(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "negative get_uint8");

      const document wide = int_doc(std::numeric_limits<std::int64_t>::max());
      check_eq(*wide.root().get_uint64(),
               static_cast<std::uint64_t>(
                   std::numeric_limits<std::int64_t>::max()));
      expect_failure(wide.root().get_int32(),
                     reflect::engine::error_code::out_of_range,
                     "integer out of range", "get_int32 overflow");

      builder double_builder;
      const document fractional =
          double_builder.finish(double_builder.make_double(2.5));
      expect_failure(fractional.root().get_int64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected integer", "get_int64 on double");
      expect_failure(fractional.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "get_uint64 on fraction");
      expect_failure(fractional.root().get_int8(),
                     reflect::engine::error_code::type_mismatch,
                     "expected integer", "get_int8 on double");

      builder whole_builder;
      const document whole =
          whole_builder.finish(whole_builder.make_double(42.0));
      expect_failure(whole.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "get_uint64 on float");

      builder raw_unsigned_builder;
      const auto raw_unsigned_offset =
          raw_unsigned_builder.bind_source("18446744073709551615");
      const document raw_unsigned = raw_unsigned_builder.finish(
          raw_unsigned_builder.make_double_range(raw_unsigned_offset, 20));
      check(raw_unsigned.root().is_double(),
            "large unsigned lexeme is floating storage");
      check_eq(*raw_unsigned.root().get_uint64(),
               std::uint64_t{18446744073709551615ULL});
      expect_failure(raw_unsigned.root().get_uint32(),
                     reflect::engine::error_code::out_of_range,
                     "integer out of range", "large unsigned get_uint32");
      expect_failure(raw_unsigned.root().get_int64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected integer", "large unsigned get_int64");

      builder raw_big_builder;
      const auto raw_big_offset =
          raw_big_builder.bind_source("99999999999999999999");
      const document raw_big = raw_big_builder.finish(
          raw_big_builder.make_double_range(raw_big_offset, 20));
      expect_failure(raw_big.root().get_uint64(),
                     reflect::engine::error_code::out_of_range,
                     "integer out of range", "get_uint64 overflow");

      builder raw_negative_builder;
      const auto raw_negative_offset = raw_negative_builder.bind_source("-1");
      const document raw_negative = raw_negative_builder.finish(
          raw_negative_builder.make_double_range(raw_negative_offset, 2));
      expect_failure(raw_negative.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "raw negative lexeme");

      builder raw_negative_zero_builder;
      const auto raw_negative_zero_offset =
          raw_negative_zero_builder.bind_source("-0");
      const document raw_negative_zero =
          raw_negative_zero_builder.finish(
              raw_negative_zero_builder.make_double_range(
                  raw_negative_zero_offset, 2));
      check_eq(*raw_negative_zero.root().get_uint64(), std::uint64_t{0});

      builder raw_fraction_builder;
      const auto raw_fraction_offset = raw_fraction_builder.bind_source("-0.0");
      const document raw_fraction = raw_fraction_builder.finish(
          raw_fraction_builder.make_double_range(raw_fraction_offset, 4));
      expect_failure(raw_fraction.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "raw fractional lexeme");

      builder bool_builder;
      const document boolean = bool_builder.finish(bool_builder.make_bool(true));
      expect_failure(boolean.root().get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "get_uint64 on bool");
      expect_failure(value{}.get_uint64(),
                     reflect::engine::error_code::type_mismatch,
                     "expected unsigned integer", "get_uint64 on default");

      builder array_builder;
      const auto array_item = array_builder.make_int64(9);
      const auto array_index = array_builder.make_array({array_item});
      const document array_doc = array_builder.finish(array_index);
      const auto got_array = array_doc.root().get_array();
      check(got_array.has_value(), "get_array succeeds");
      if (got_array) {
        check(got_array->is_array(), "get_array returns array handle");
        check_eq(got_array->size(), std::size_t{1});
        check_eq((*got_array)[0].as_int64(), std::int64_t{9});
      }
      expect_failure(array_doc.root().get_object(),
                     reflect::engine::error_code::type_mismatch,
                     "expected object", "get_object on array");

      builder object_builder;
      const auto object_value = object_builder.make_int64(3);
      const auto object_index =
          object_builder.make_object({{"k", object_value}});
      const document object_doc = object_builder.finish(object_index);
      const auto got_object = object_doc.root().get_object();
      check(got_object.has_value(), "get_object succeeds");
      if (got_object) {
        check(got_object->is_object(), "get_object returns object handle");
        check_eq(got_object->size(), std::size_t{1});
        check_eq((*got_object)["k"].as_int64(), std::int64_t{3});
      }
      expect_failure(object_doc.root().get_array(),
                     reflect::engine::error_code::type_mismatch,
                     "expected array", "get_array on object");
      expect_failure(value{}.get_array(),
                     reflect::engine::error_code::type_mismatch,
                     "expected array", "get_array on default");
      expect_failure(value{}.get_object(),
                     reflect::engine::error_code::type_mismatch,
                     "expected object", "get_object on default");
    }};

// @test engine.document.root_forwarding
[[maybe_unused]] static const registrar test_engine_document_root_forwarding{
    "engine.document.root_forwarding", [] {
      builder int_builder;
      const document int_doc = int_builder.finish(int_builder.make_int64(-7));
      check(int_doc.is_int64(), "document is_int64");
      check(int_doc.is_integer(), "document is_integer alias");
      check(int_doc.is_number(), "document is_number");
      check(!int_doc.is_double(), "negative integer is not double");
      check(!int_doc.is_null(), "integer is not null");
      check(!int_doc.is_bool(), "integer is not bool");
      check(!int_doc.is_string(), "integer is not string");
      check(!int_doc.is_array(), "integer is not array");
      check(!int_doc.is_object(), "integer is not object");
      check(int_doc.is_scalar(), "integer is scalar");
      check(int_doc.number_type().has_value() &&
                *int_doc.number_type() ==
                    reflect::engine::number_type::signed_integer,
            "document number_type");
      check(int_doc.get_number_type().has_value() &&
                *int_doc.get_number_type() ==
                    reflect::engine::number_type::signed_integer,
            "document get_number_type");
      check(int_doc.is_number_type(
                reflect::engine::number_type::signed_integer),
            "document is_number_type");
      check(int_doc.is_negative(), "negative document is_negative");
      check_eq(int_doc.as_int64(), std::int64_t{-7});
      check_eq(int_doc.as_double(), -7.0);
      check_eq(int_doc.as_bool(), false);
      check_eq(int_doc.as_string(), std::string_view{});
      check_eq(*int_doc.get_int32(), std::int32_t{-7});
      check_eq(*int_doc.get_int16(), std::int16_t{-7});
      check_eq(*int_doc.get_int8(), std::int8_t{-7});

      builder double_builder;
      const document double_doc =
          double_builder.finish(double_builder.make_double(-0.0));
      check(double_doc.is_double(), "document is_double");
      check(double_doc.is_number(), "double document is_number");
      check(double_doc.is_negative(), "-0.0 document is_negative");
      check(std::signbit(double_doc.as_double()),
            "document as_double preserves sign");

      builder bool_builder;
      const document bool_doc =
          bool_builder.finish(bool_builder.make_bool(true));
      check(bool_doc.is_bool(), "document is_bool");
      check(bool_doc.as_bool(), "document as_bool");

      builder string_builder;
      const document string_doc =
          string_builder.finish(string_builder.make_string("abc"));
      check(string_doc.is_string(), "document is_string");
      check_eq(string_doc.as_string(), std::string_view{"abc"});
      check_eq(*string_doc.get_string(), std::string_view{"abc"});

      builder array_builder;
      const auto array_item = array_builder.make_int64(9);
      const document array_doc =
          array_builder.finish(array_builder.make_array({array_item}));
      check(array_doc.is_array(), "document is_array");
      check(!array_doc.is_scalar(), "array document is not scalar");
      const auto document_array = array_doc.get_array();
      check(document_array.has_value(), "document get_array");
      if (document_array) {
        check_eq(document_array->size(), std::size_t{1});
      }

      builder object_builder;
      const auto object_value = object_builder.make_int64(300);
      const document object_doc = object_builder.finish(
          object_builder.make_object({{"k", object_value}}));
      check(object_doc.is_object(), "document is_object");
      const auto document_object = object_doc.get_object();
      check(document_object.has_value(), "document get_object");
      if (document_object) {
        check_eq((*document_object)["k"].as_int64(), std::int64_t{300});
      }
      builder narrow_builder;
      const document narrow_doc =
          narrow_builder.finish(narrow_builder.make_int64(300));
      check_eq(*narrow_doc.get_uint16(), std::uint16_t{300});
      check(!object_doc.get_array().has_value(),
            "document get_array rejects object");

      const document default_doc;
      check(default_doc.is_null(), "default document is_null");
      check(!default_doc.is_number(), "default document is not number");
      check(!default_doc.number_type().has_value(),
            "default document has no number_type");
      check(!default_doc.is_negative(), "default document not negative");
      check(default_doc.is_scalar(), "default document scalar semantics");
      check_eq(default_doc.as_bool(), false);
      check_eq(default_doc.as_int64(), std::int64_t{0});
      check_eq(default_doc.as_double(), 0.0);
      check_eq(default_doc.as_string(), std::string_view{});
    }};

// @test engine.error.has_location
[[maybe_unused]] static const registrar test_engine_error_has_location{
    "engine.error.has_location", [] {
      reflect::engine::error unlocated;
      check(!unlocated.has_location(), "default error is unlocated");
      reflect::engine::locate_error(std::string_view{}, unlocated);
      check(unlocated.has_location(), "located error reports location");
      check_eq(unlocated.line, std::uint32_t{1});
      check_eq(unlocated.column, std::uint32_t{1});

      reflect::engine::error located_byte_zero{
          0, "syntax", reflect::engine::error_code::syntax, 1, 1, {}};
      check(located_byte_zero.has_location(),
            "byte-zero located error has location");

      builder b;
      const document doc = b.finish(b.make_bool(true));
      const auto mismatch = doc.get_int64();
      check(!mismatch.has_value(), "bool get_int64 fails");
      if (!mismatch) {
        check(!mismatch.error().has_location(),
              "checked access error is unlocated");
        check_eq(mismatch.error().offset, std::size_t{0});
      }
    }};

}  // namespace
