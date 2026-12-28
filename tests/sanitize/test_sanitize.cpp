#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import reflect.engine;
import reflect.sanitize;
import reflect.test.harness;

using reflect::sanitize::append_report_entry_json;
using reflect::sanitize::category;
using reflect::sanitize::check_builder_node_index;
using reflect::sanitize::check_builder_pool_class;
using reflect::sanitize::check_builder_size;
using reflect::sanitize::check_dom;
using reflect::sanitize::check_escape_decode;
using reflect::sanitize::check_patch_frame_next;
using reflect::sanitize::check_patch_node;
using reflect::sanitize::check_patch_path_token;
using reflect::sanitize::check_stream_rebase;
using reflect::sanitize::check_stream_segment;
using reflect::sanitize::check_tape;
using reflect::sanitize::check_text_range;
using reflect::sanitize::check_utf8;
using reflect::sanitize::code;
using reflect::sanitize::code_name;
using reflect::sanitize::diagnostic;
using reflect::sanitize::dom_witness;
using reflect::sanitize::member_witness;
using reflect::sanitize::node_witness;
using reflect::sanitize::no_value;
using reflect::sanitize::provenance_entry;
using reflect::sanitize::site_location;
using reflect::sanitize::category_name;
using reflect::sanitize::category_of;
using reflect::sanitize::check_builder_mark;
using reflect::sanitize::check_builder_mark_history;
using reflect::sanitize::check_ondemand_depth_walk;
using reflect::sanitize::check_ondemand_token_index;
using reflect::sanitize::check_ondemand_token_pointer;
using reflect::sanitize::check_parser;
using reflect::sanitize::check_simd_block;
using reflect::sanitize::parser_witness;
using reflect::sanitize::simd_block_witness;
using reflect::sanitize::report_builder;
using reflect::sanitize::render_report_json;
using reflect::sanitize::render_report_json_fixed;
using reflect::sanitize::sha256_hasher;
using reflect::sanitize::sha256_hex;
using reflect::sanitize::write_report_json;
using reflect::sanitize::tape_kind;
using reflect::sanitize::tape_token;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

std::string make_bytes(std::initializer_list<unsigned char> bytes) {
  std::string out;
  out.reserve(bytes.size());
  for (const unsigned char byte : bytes) {
    out.push_back(static_cast<char>(byte));
  }
  return out;
}

dom_witness valid_dom() {
  static constexpr node_witness nodes[] = {
      node_witness{reflect::engine::kind::null_value, false, 0, 0},
      node_witness{reflect::engine::kind::string, false, 0, 3},
      node_witness{reflect::engine::kind::array, false, 0, 2},
      node_witness{reflect::engine::kind::integer, false, 0, 0},
      node_witness{reflect::engine::kind::boolean, true, 0, 0},
      node_witness{reflect::engine::kind::object, false, 0, 1},
  };
  static constexpr std::uint32_t elements[] = {3, 4};
  static constexpr member_witness members[] = {
      member_witness{0, 1, 4},
  };
  return dom_witness{nodes, elements, members, 3, 5};
}

void expect_ok(const std::expected<void, diagnostic>& result,
               std::string_view what) {
  if (!result) {
    fail(std::string{what} + " unexpectedly failed with " +
         std::string{code_name(result.error().code_id)});
  }
}

void expect_code(const std::expected<void, diagnostic>& result, code expected,
                 std::string_view what) {
  if (result) {
    fail(std::string{what} + " unexpectedly passed");
  }
  check_eq(result.error().code_id, expected);
}

// @test sanitize.text.range_valid_and_invalid
[[maybe_unused]] static const registrar test_sanitize_text_range{
    "sanitize.text.range_valid_and_invalid", [] {
      expect_ok(check_text_range(16, 0, 0), "empty range at zero");
      expect_ok(check_text_range(16, 16, 0), "empty range at end");
      expect_ok(check_text_range(16, 7, 9), "full suffix range");
      expect_ok(check_text_range(0, 0, 0), "empty arena");
      const auto offset = check_text_range(16, 17, 0);
      expect_code(offset, code::text_offset_out_of_range, "offset past end");
      check_eq(offset.error().offset, std::size_t{17});
      check_eq(offset.error().limit, std::size_t{16});
      const auto length = check_text_range(16, 10, 7);
      expect_code(length, code::text_range_out_of_bounds, "length overflow");
      check_eq(length.error().offset, std::size_t{10});
      check_eq(length.error().length, std::size_t{7});
      check_eq(length.error().limit, std::size_t{16});
      expect_code(check_text_range(0, 0, 1), code::text_range_out_of_bounds,
                  "length past empty arena");
      // A 32-bit range must not wrap when widened to size_t.
      expect_code(check_text_range(1024, 1023, 0xFFFFFFFFU),
                  code::text_range_out_of_bounds, "wrapped length");
    }};

// @test sanitize.dom.valid_document
[[maybe_unused]] static const registrar test_sanitize_dom_valid{
    "sanitize.dom.valid_document", [] {
      const dom_witness witness = valid_dom();
      expect_ok(check_dom(witness), "valid document");
      expect_ok(check_dom(dom_witness{}), "degenerate empty document");
      const auto raw_float = dom_witness{
          std::span<const node_witness>{witness.nodes},
          witness.elements,
          witness.members,
          3,
          1,
      };
      // Root is a string; its text range is still valid.
      expect_ok(check_dom(raw_float), "string root document");
    }};

// @test sanitize.dom.invalid_node_table
[[maybe_unused]] static const registrar test_sanitize_dom_invalid_nodes{
    "sanitize.dom.invalid_node_table", [] {
      const dom_witness base = valid_dom();
      node_witness nodes[6] = {base.nodes[0], base.nodes[1], base.nodes[2],
                               base.nodes[3], base.nodes[4], base.nodes[5]};
      dom_witness witness = base;
      witness.nodes = nodes;
      witness.root_index = 6;
      const auto root = check_dom(witness);
      expect_code(root, code::dom_root_out_of_range, "root past node count");
      check_eq(root.error().limit, std::size_t{6});
      witness.root_index = 5;

      nodes[0] = node_witness{reflect::engine::kind::boolean, true, 0, 0};
      expect_code(check_dom(witness), code::dom_node_zero_not_null,
                  "node zero not null");
      nodes[0] = base.nodes[0];

      nodes[1] = node_witness{static_cast<reflect::engine::kind>(99), false,
                              0, 0};
      expect_code(check_dom(witness), code::dom_node_kind_invalid,
                  "invalid node kind");
      nodes[1] = base.nodes[1];

      nodes[1] = node_witness{reflect::engine::kind::string, true, 0, 3};
      expect_code(check_dom(witness), code::dom_flag_invalid,
                  "flag on string node");
      nodes[1] = base.nodes[1];

      nodes[1] = node_witness{reflect::engine::kind::string, false, 1, 3};
      const auto text = check_dom(witness);
      expect_code(text, code::dom_node_range_out_of_bounds,
                  "string range past text");
      check_eq(text.error().index, std::size_t{1});
      check_eq(text.error().offset, std::size_t{1});
      check_eq(text.error().length, std::size_t{3});
      check_eq(text.error().limit, std::size_t{3});
    }};

// @test sanitize.dom.invalid_children_and_members
[[maybe_unused]] static const registrar test_sanitize_dom_children{
    "sanitize.dom.invalid_children_and_members", [] {
      const dom_witness base = valid_dom();
      std::uint32_t elements[2] = {3, 1};
      dom_witness witness = base;
      witness.elements = elements;
      elements[1] = 6;
      const auto child = check_dom(witness);
      expect_code(child, code::dom_child_index_out_of_range,
                  "element child index past node count");
      check_eq(child.error().index, std::size_t{1});
      check_eq(child.error().offset, std::size_t{6});
      check_eq(child.error().limit, std::size_t{6});
      elements[1] = 4;

      node_witness nodes[6] = {base.nodes[0], base.nodes[1], base.nodes[2],
                               base.nodes[3], base.nodes[4], base.nodes[5]};
      nodes[2] = node_witness{reflect::engine::kind::array, false, 1, 2};
      witness.nodes = nodes;
      const auto array = check_dom(witness);
      expect_code(array, code::dom_node_range_out_of_bounds,
                  "array slice past elements");
      check_eq(array.error().limit, std::size_t{2});
      nodes[2] = base.nodes[2];

      nodes[5] = node_witness{reflect::engine::kind::object, false, 0, 2};
      const auto object = check_dom(witness);
      expect_code(object, code::dom_node_range_out_of_bounds,
                  "object slice past members");
      check_eq(object.error().limit, std::size_t{1});
      nodes[5] = base.nodes[5];

      member_witness members[1] = {member_witness{4, 0, 4}};
      witness.members = members;
      const auto key_offset = check_dom(witness);
      expect_code(key_offset, code::dom_key_offset_out_of_range,
                  "key offset past text");
      members[0] = member_witness{2, 2, 4};
      const auto key_range = check_dom(witness);
      expect_code(key_range, code::dom_key_range_out_of_bounds,
                  "key length past text");
      check_eq(key_range.error().index, std::size_t{0});
      check_eq(key_range.error().offset, std::size_t{2});
      check_eq(key_range.error().length, std::size_t{2});
      members[0] = member_witness{0, 1, 6};
      const auto value = check_dom(witness);
      expect_code(value, code::dom_child_index_out_of_range,
                  "member value past node count");
      check_eq(value.error().index, std::size_t{0});
      check_eq(value.error().offset, std::size_t{6});
    }};

// @test sanitize.dom.empty_node_table_nonempty_tables
[[maybe_unused]] static const registrar test_sanitize_dom_empty_nodes{
    "sanitize.dom.empty_node_table_nonempty_tables", [] {
      expect_ok(check_dom(dom_witness{}), "degenerate empty document");

      dom_witness witness{};
      witness.root_index = 7;
      const auto root = check_dom(witness);
      expect_code(root, code::dom_root_out_of_range,
                  "empty node table with non-zero root");
      check_eq(root.error().offset, std::size_t{7});
      check_eq(root.error().limit, std::size_t{0});

      std::uint32_t elements[1] = {99};
      witness = dom_witness{};
      witness.elements = elements;
      const auto child = check_dom(witness);
      expect_code(child, code::dom_child_index_out_of_range,
                  "empty node table with element table");
      check_eq(child.error().index, std::size_t{0});
      check_eq(child.error().offset, std::size_t{99});
      check_eq(child.error().limit, std::size_t{0});

      member_witness members[1] = {member_witness{5, 5, 99}};
      witness = dom_witness{};
      witness.members = members;
      const auto key_offset = check_dom(witness);
      expect_code(key_offset, code::dom_key_offset_out_of_range,
                  "empty node table with member key offset");
      check_eq(key_offset.error().index, std::size_t{0});
      check_eq(key_offset.error().offset, std::size_t{5});
      check_eq(key_offset.error().length, std::size_t{5});
      check_eq(key_offset.error().limit, std::size_t{0});

      members[0] = member_witness{0, 5, 99};
      const auto key_range = check_dom(witness);
      expect_code(key_range, code::dom_key_range_out_of_bounds,
                  "empty node table with member key length");
      check_eq(key_range.error().index, std::size_t{0});
      check_eq(key_range.error().offset, std::size_t{0});
      check_eq(key_range.error().length, std::size_t{5});
      check_eq(key_range.error().limit, std::size_t{0});

      members[0] = member_witness{0, 0, 99};
      const auto value = check_dom(witness);
      expect_code(value, code::dom_child_index_out_of_range,
                  "empty node table with member value index");
      check_eq(value.error().index, std::size_t{0});
      check_eq(value.error().offset, std::size_t{99});
      check_eq(value.error().limit, std::size_t{0});

      witness.root_index = 1;
      const auto root_and_tables = check_dom(witness);
      expect_code(root_and_tables, code::dom_root_out_of_range,
                  "empty node table root checked before tables");
    }};

// @test sanitize.tape.valid_documents
[[maybe_unused]] static const registrar test_sanitize_tape_valid{
    "sanitize.tape.valid_documents", [] {
      const std::string_view input = "{\"a\":[1,true]}";
      const std::vector<tape_token> tokens{
          tape_token{0, 14, 5, 1, tape_kind::object},
          tape_token{1, 4, 0, 0, tape_kind::string},
          tape_token{5, 13, 5, 2, tape_kind::array},
          tape_token{6, 7, 0, 0, tape_kind::number},
          tape_token{8, 12, 0, 0, tape_kind::true_value},
      };
      expect_ok(check_tape(tokens, input), "nested object and array");

      const std::string_view scalar = "null";
      const std::vector<tape_token> one{
          tape_token{0, 4, 0, 0, tape_kind::null_value},
      };
      expect_ok(check_tape(one, scalar), "single scalar root");

      const std::string_view empty_array = "[]";
      const std::vector<tape_token> empty{
          tape_token{0, 2, 1, 0, tape_kind::array},
      };
      expect_ok(check_tape(empty, empty_array), "empty array");

      const std::string_view escaped = "\"a\\nb\"";
      const std::vector<tape_token> string_token{
          tape_token{0, 6, 0, 0, tape_kind::string_escaped},
      };
      expect_ok(check_tape(string_token, escaped), "escaped string token");
    }};

// @test sanitize.tape.invalid_ranges_and_tokens
[[maybe_unused]] static const registrar test_sanitize_tape_invalid_ranges{
    "sanitize.tape.invalid_ranges_and_tokens", [] {
      const std::string_view input = "[]";
      expect_code(check_tape({}, input), code::tape_empty, "empty tape");

      std::vector<tape_token> tokens{
          tape_token{0, 2, 1, 0, static_cast<tape_kind>(99)},
      };
      expect_code(check_tape(tokens, input), code::tape_kind_invalid,
                  "invalid tape kind");

      tokens[0] = tape_token{2, 1, 1, 0, tape_kind::array};
      expect_code(check_tape(tokens, input), code::tape_range_invalid,
                  "end before begin");

      tokens[0] = tape_token{0, 3, 1, 0, tape_kind::array};
      expect_code(check_tape(tokens, input), code::tape_offset_out_of_range,
                  "end past input");

      tokens[0] = tape_token{0, 1, 1, 0, tape_kind::array};
      expect_code(check_tape(tokens, input), code::tape_range_invalid,
                  "container shorter than delimiters");

      const std::string_view braces = "{}";
      tokens[0] = tape_token{0, 2, 1, 0, tape_kind::array};
      expect_code(check_tape(tokens, braces), code::tape_delimiter_mismatch,
                  "delimiter mismatch");

      const std::string_view quoted = "\"x\"";
      std::vector<tape_token> string_tokens{
          tape_token{0, 3, 0, 0, tape_kind::string},
      };
      expect_ok(check_tape(string_tokens, quoted), "quoted string");
      string_tokens[0].begin = 1;
      string_tokens[0].end = 3;
      expect_code(check_tape(string_tokens, quoted),
                  code::tape_literal_invalid, "string missing opening quote");
      string_tokens[0] = tape_token{0, 1, 0, 0, tape_kind::string};
      expect_code(check_tape(string_tokens, quoted), code::tape_range_invalid,
                  "string shorter than two quotes");

      const std::string_view number = "12";
      std::vector<tape_token> number_tokens{
          tape_token{0, 2, 0, 0, tape_kind::true_value},
      };
      expect_code(check_tape(number_tokens, number),
                  code::tape_literal_invalid, "true literal mismatch");
      number_tokens[0] = tape_token{0, 2, 0, 0, tape_kind::number};
      expect_ok(check_tape(number_tokens, number), "number token");
      const std::string_view bad_number = "+1";
      expect_code(check_tape(number_tokens, bad_number),
                  code::tape_literal_invalid, "number prefix");
    }};

// @test sanitize.tape.invalid_structure
[[maybe_unused]] static const registrar test_sanitize_tape_structure{
    "sanitize.tape.invalid_structure", [] {
      const std::string_view input = "{\"a\":1}";
      std::vector<tape_token> tokens{
          tape_token{0, 7, 3, 1, tape_kind::object},
          tape_token{1, 4, 0, 0, tape_kind::string},
          tape_token{5, 6, 0, 0, tape_kind::number},
      };
      expect_ok(check_tape(tokens, input), "valid object");
      tokens[0].subtree_end = 0;
      expect_code(check_tape(tokens, input), code::tape_subtree_range_invalid,
                  "subtree_end at token index");
      tokens[0].subtree_end = 4;
      expect_code(check_tape(tokens, input), code::tape_subtree_range_invalid,
                  "subtree_end past tape");
      tokens[0].subtree_end = 3;
      tokens[0].count = 2;
      const auto count =
          check_tape(tokens, input);
      expect_code(count, code::tape_child_count_mismatch,
                  "object member count mismatch");
      check_eq(count.error().offset, std::size_t{1});
      check_eq(count.error().limit, std::size_t{2});
      tokens[0].count = 1;
      tokens[1] = tape_token{5, 6, 0, 0, tape_kind::number};
      expect_code(check_tape(tokens, input), code::tape_object_member_invalid,
                  "non-string object key");
      tokens[1] = tape_token{1, 4, 0, 0, tape_kind::string};

      const std::string_view array_input = "[1]";
      std::vector<tape_token> array_tokens{
          tape_token{0, 3, 2, 1, tape_kind::array},
          tape_token{1, 2, 0, 0, tape_kind::number},
      };
      expect_ok(check_tape(array_tokens, array_input), "valid array");
      array_tokens[0].count = 0;
      expect_code(check_tape(array_tokens, array_input),
                  code::tape_child_count_mismatch,
                  "array element count mismatch");
      array_tokens[0].count = 1;
      array_tokens[0].subtree_end = 0;
      expect_code(check_tape(array_tokens, array_input),
                  code::tape_subtree_range_invalid,
                  "array subtree ends at token index");

      const std::string_view trailing = "[] []";
      std::vector<tape_token> trailing_tokens{
          tape_token{0, 2, 1, 0, tape_kind::array},
      };
      // Adding a second root token is a trailing-token violation.
      const std::string_view two_roots = "[][]";
      trailing_tokens[0].end = 2;
      trailing_tokens.push_back(tape_token{2, 4, 3, 0, tape_kind::array});
      expect_code(check_tape(trailing_tokens, two_roots),
                  code::tape_trailing_tokens, "two root tokens");
      check(trailing.size() == 5, "input fixture length is stable");

      const std::string_view nested = "[[[]]]";
      const std::vector<tape_token> nested_tokens{
          tape_token{0, 6, 3, 1, tape_kind::array},
          tape_token{1, 5, 3, 1, tape_kind::array},
          tape_token{2, 4, 3, 0, tape_kind::array},
      };
      expect_ok(check_tape(nested_tokens, nested, 3), "depth at limit");
      expect_code(check_tape(nested_tokens, nested, 2),
                  code::tape_depth_limit, "depth over limit");
    }};

// @test sanitize.utf8.valid_and_invalid
[[maybe_unused]] static const registrar test_sanitize_utf8{
    "sanitize.utf8.valid_and_invalid", [] {
      expect_ok(check_utf8(""), "empty");
      expect_ok(check_utf8("hello"), "ascii");
      expect_ok(check_utf8(make_bytes({0xC2, 0xA2})), "two-byte sequence");
      expect_ok(check_utf8(make_bytes({0xE2, 0x82, 0xAC})),
                "three-byte sequence");
      expect_ok(check_utf8(make_bytes({0xF0, 0x9F, 0x98, 0x80})),
                "four-byte sequence");
      expect_ok(check_utf8(make_bytes({0xED, 0x9F, 0xBF})),
                "largest non-surrogate");

      const auto truncated =
          check_utf8(make_bytes({0xE2, 0x82}));
      expect_code(truncated, code::utf8_truncated, "truncated");
      check_eq(truncated.error().offset, std::size_t{0});
      expect_code(check_utf8(make_bytes({0x80})), code::utf8_invalid_lead,
                  "continuation lead");
      const auto continuation =
          check_utf8(make_bytes({0x41, 0xC3, 0x41}));
      expect_code(continuation, code::utf8_invalid_continuation,
                  "bad continuation");
      check_eq(continuation.error().offset, std::size_t{1});
      check_eq(continuation.error().index, std::size_t{2});
      expect_code(check_utf8(make_bytes({0xC0, 0xAF})), code::utf8_overlong,
                  "overlong lead");
      expect_code(check_utf8(make_bytes({0xE0, 0x80, 0x80})),
                  code::utf8_overlong, "overlong three-byte");
      expect_code(check_utf8(make_bytes({0xF0, 0x80, 0x80, 0x80})),
                  code::utf8_overlong, "overlong four-byte");
      expect_code(check_utf8(make_bytes({0xED, 0xA0, 0x80})),
                  code::utf8_surrogate, "surrogate");
      expect_code(check_utf8(make_bytes({0xF4, 0x90, 0x80, 0x80})),
                  code::utf8_codepoint_out_of_range, "above U+10FFFF");
      expect_code(check_utf8(make_bytes({0xF5, 0x80, 0x80, 0x80})),
                  code::utf8_codepoint_out_of_range, "invalid lead above F4");
    }};

// @test sanitize.report.deterministic_json_and_dedup
[[maybe_unused]] static const registrar test_sanitize_report_json{
    "sanitize.report.deterministic_json_and_dedup", [] {
      report_builder report;
      const diagnostic first{code::dom_child_index_out_of_range, 2, 3,
                             no_value, 5, "child index exceeds node table"};
      report.add(7, first);
      report.add(7, first);
      const diagnostic second{code::tape_empty, no_value, no_value, no_value,
                              no_value, "tape is empty"};
      report.add(9, second);
      check_eq(report.entries().size(), std::size_t{2});
      check_eq(report.dropped_count(), std::size_t{1});
      check_eq(report.entries()[0].sequence, std::uint64_t{0});
      check_eq(report.entries()[1].sequence, std::uint64_t{1});
      check_eq(category_name(category_of(first.code_id)),
               std::string_view{"reflect"});
      const std::string json = render_report_json(report, "full", 128);
      const std::string expected =
          "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
          "\"input_size\":128,\"error_count\":2,\"dropped_count\":1,"
          "\"errors\":["
          "{\"sequence\":0,\"thread_id\":0,\"site_id\":7,"
          "\"category\":\"reflect\",\"code\":1007,"
          "\"name\":\"dom_child_index_out_of_range\","
          "\"index\":2,\"offset\":3,\"length\":null,\"limit\":5,"
          "\"file\":null,\"line\":null,\"column\":null,"
          "\"function\":null,\"path\":null,"
          "\"detail\":\"child index exceeds node table\",\"provenance\":null},"
          "{\"sequence\":1,\"thread_id\":0,\"site_id\":9,"
          "\"category\":\"reflect\",\"code\":1010,"
          "\"name\":\"tape_empty\",\"index\":null,"
          "\"offset\":null,\"length\":null,\"limit\":null,"
          "\"file\":null,\"line\":null,\"column\":null,"
          "\"function\":null,\"path\":null,"
          "\"detail\":\"tape is empty\",\"provenance\":null}]}\n";
      check_eq(json, expected);
      check_eq(render_report_json(report, "full", 128), json);
      check_eq(render_report_json(report, "full"), std::string{
          "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
          "\"input_size\":null,\"error_count\":2,\"dropped_count\":1,"
          "\"errors\":["
          "{\"sequence\":0,\"thread_id\":0,\"site_id\":7,"
          "\"category\":\"reflect\",\"code\":1007,"
          "\"name\":\"dom_child_index_out_of_range\","
          "\"index\":2,\"offset\":3,\"length\":null,\"limit\":5,"
          "\"file\":null,\"line\":null,\"column\":null,"
          "\"function\":null,\"path\":null,"
          "\"detail\":\"child index exceeds node table\",\"provenance\":null},"
          "{\"sequence\":1,\"thread_id\":0,\"site_id\":9,"
          "\"category\":\"reflect\",\"code\":1010,"
          "\"name\":\"tape_empty\",\"index\":null,"
          "\"offset\":null,\"length\":null,\"limit\":null,"
          "\"file\":null,\"line\":null,\"column\":null,"
          "\"function\":null,\"path\":null,"
          "\"detail\":\"tape is empty\",\"provenance\":null}]}\n"});
    }};

// @test sanitize.report.per_thread_sequences
[[maybe_unused]] static const registrar test_sanitize_report_per_thread{
    "sanitize.report.per_thread_sequences", [] {
      report_builder report;
      const diagnostic first{code::dom_child_index_out_of_range, 2, 3,
                             no_value, 5, "first"};
      const diagnostic second{code::tape_empty, no_value, no_value, no_value,
                              no_value, "second"};
      const diagnostic third{code::utf8_invalid_lead, 1, 1, 1, 1, "third"};
      const diagnostic fourth{code::utf8_truncated, 1, 1, 1, 1, "fourth"};
      const diagnostic fifth{code::utf8_overlong, 1, 1, 1, 1, "fifth"};
      report.add(1, first, {}, 0U);
      report.add(2, second, {}, 1U);
      report.add(3, third, {}, 0U);
      report.add(1, first, {}, 0U);
      report.add(4, fourth, {}, 1U);
      report.add(5, fifth, {}, 0U);
      check_eq(report.entries().size(), std::size_t{5});
      check_eq(report.dropped_count(), std::size_t{1});
      check_eq(report.entries()[0].thread_id, std::uint32_t{0});
      check_eq(report.entries()[0].sequence, std::uint64_t{0});
      check_eq(report.entries()[1].thread_id, std::uint32_t{1});
      check_eq(report.entries()[1].sequence, std::uint64_t{0});
      check_eq(report.entries()[2].thread_id, std::uint32_t{0});
      check_eq(report.entries()[2].sequence, std::uint64_t{1});
      check_eq(report.entries()[3].thread_id, std::uint32_t{1});
      check_eq(report.entries()[3].sequence, std::uint64_t{1});
      check_eq(report.entries()[4].thread_id, std::uint32_t{0});
      check_eq(report.entries()[4].sequence, std::uint64_t{2});
    }};

// @test sanitize.report.cap_and_escaping
[[maybe_unused]] static const registrar test_sanitize_report_cap{
    "sanitize.report.cap_and_escaping", [] {
      report_builder capped(1);
      const diagnostic error{code::utf8_truncated, 1, 1, no_value, 2,
                             "quote \" and \\ and \n"};
      capped.add(3, error);
      capped.add(4, diagnostic{code::utf8_invalid_lead, 0, 0, no_value, 1,
                               "other"});
      capped.add(3, error);
      check_eq(capped.entries().size(), std::size_t{1});
      check_eq(capped.dropped_count(), std::size_t{2});
      const std::string json = render_report_json(capped, "full");
      check(json.find("quote \\\" and \\\\ and \\n") != std::string::npos,
            "report escaping");
      check(json.find("\"error_count\":1") != std::string::npos,
            "report count");
      check(json.find("\"dropped_count\":2") != std::string::npos,
            "report dropped count");
      check_eq(std::string{code_name(code::utf8_truncated)}, "utf8_truncated");
      check_eq(std::string{category_name(category::reflect)}, "reflect");
      check_eq(std::string{category_name(category::config)}, "config");
      check(category_of(code::utf8_truncated) == category::reflect,
            "reflect code range");
      check(category_of(code::parser_pos_out_of_bounds) == category::reflect,
            "new reflect code range");
      check(category_of(static_cast<code>(2000)) == category::address,
            "address range");
      check(category_of(static_cast<code>(3000)) == category::temporal,
            "temporal range");
      check(category_of(static_cast<code>(4000)) == category::arithmetic,
            "arithmetic range");
      check(category_of(static_cast<code>(5000)) == category::type,
            "type range");
      check(category_of(code::config_unknown_option) == category::config,
            "config range");
      check_eq(std::string{code_name(code::parser_pos_out_of_bounds)},
               "parser_pos_out_of_bounds");
      check_eq(std::string{code_name(code::config_mode_mismatch)},
               "config_mode_mismatch");
    }};

// @test sanitize.report.site_metadata_dedup_and_copies
[[maybe_unused]] static const registrar test_sanitize_report_metadata{
    "sanitize.report.site_metadata_dedup_and_copies", [] {
      report_builder report(8);
      std::string detail = "first detail";
      std::string path = "/items/0";
      std::string provenance_detail = "allocation 12";
      const provenance_entry provenance[] = {
          provenance_entry{"alloc", 11, provenance_detail},
      };
      diagnostic error{code::parser_pos_out_of_bounds, 1, 2, 3, 4, detail,
                       path, provenance};
      const site_location location{"src/a.cppm", 12, 3,
                                   "reflect::detail::parse"};
      report.add(5, error, location, 0);
      // Mutate caller storage; the report owns its normalized copies.
      detail = "mutated";
      path = "/mutated";
      provenance_detail = "mutated";
      error.detail = detail;
      error.path = path;
      error.provenance = {};
      check_eq(report.entries().size(), std::size_t{1});
      check_eq(report.entries()[0].detail, std::string{"first detail"});
      check_eq(report.entries()[0].path, std::string{"/items/0"});
      check_eq(report.entries()[0].provenance.size(), std::size_t{1});
      check_eq(report.entries()[0].provenance[0].detail,
               std::string{"allocation 12"});
      check_eq(report.entries()[0].line, std::uint32_t{12});
      check(report.entries()[0].error.detail.empty(),
            "entry error detail view cleared");
      check(report.entries()[0].error.path.empty(),
            "entry error path view cleared");
      check(report.entries()[0].error.provenance.empty(),
            "entry error provenance view cleared");

      const std::string json = render_report_json(report, "ci", 9);
      check(json.find("\"mode\":\"ci\"") != std::string::npos,
            "mode echoed");
      check(json.find("\"file\":\"src/a.cppm\"") != std::string::npos,
            "file rendered");
      check(json.find("\"line\":12,\"column\":3") != std::string::npos,
            "location rendered");
      check(json.find("\"function\":\"reflect::detail::parse\"") !=
                std::string::npos,
            "function rendered");
      check(json.find("\"path\":\"/items/0\"") != std::string::npos,
            "path rendered");
      check(json.find("\"provenance\":[{\"kind\":\"alloc\","
                      "\"site_id\":11,\"detail\":\"allocation 12\"}]") !=
                std::string::npos,
            "provenance rendered");
      check(json.find("first detail") != std::string::npos,
            "original detail rendered");

      // Equal canonical entries dedup only when limit, path, and provenance
      // also match. Sequence numbers are assigned only to retained entries.
      std::string detail_copy = "first detail";
      std::string path_copy = "/items/0";
      std::string provenance_copy = "allocation 12";
      const provenance_entry provenance_same[] = {
          provenance_entry{"alloc", 11, provenance_copy},
      };
      report.add(5, diagnostic{code::parser_pos_out_of_bounds, 1, 2, 3, 4,
                               detail_copy, path_copy, provenance_same},
                 location, 0);
      check_eq(report.entries().size(), std::size_t{1});
      check_eq(report.dropped_count(), std::size_t{1});
      report.add(5, diagnostic{code::parser_pos_out_of_bounds, 1, 2, 3, 6,
                               detail_copy, path_copy, provenance_same},
                 location, 0);
      report.add(5, diagnostic{code::parser_pos_out_of_bounds, 1, 2, 3, 4,
                               detail_copy, "/other", provenance_same},
                 location, 0);
      const provenance_entry provenance_other[] = {
          provenance_entry{"free", 11, provenance_copy},
      };
      report.add(5, diagnostic{code::parser_pos_out_of_bounds, 1, 2, 3, 4,
                               detail_copy, path_copy, provenance_other},
                 location, 0);
      check_eq(report.entries().size(), std::size_t{4});
      check_eq(report.entries()[1].sequence, std::uint64_t{1});
      check_eq(report.entries()[2].sequence, std::uint64_t{2});
      check_eq(report.entries()[3].sequence, std::uint64_t{3});
    }};

// @test sanitize.report.entry_owns_text_after_source_lifetime
[[maybe_unused]] static const registrar test_sanitize_report_entry_owns_text{
    "sanitize.report.entry_owns_text_after_source_lifetime", [] {
      report_builder report(4);
      {
        std::string detail = "owned detail";
        std::string path = "/owned";
        std::string provenance_detail = "owned provenance";
        std::vector<provenance_entry> provenance{
            provenance_entry{"alloc", 7, provenance_detail}};
        diagnostic error{code::parser_pos_out_of_bounds, 1, 2, 3, 4, detail,
                         path, std::span<const provenance_entry>{provenance}};
        report.add(12, error,
                   site_location{"src/owned.cppm", 8, 2, "owned"}, 3);
        // Mutate and then destroy all caller-owned strings and arrays.
        detail = "destroyed";
        path.clear();
        provenance_detail.clear();
        provenance.clear();
        error.detail = {};
        error.path = {};
        error.provenance = {};
      }
      check_eq(report.entries().size(), std::size_t{1});
      const auto& entry = report.entries()[0];
      check_eq(entry.detail, std::string{"owned detail"});
      check_eq(entry.path, std::string{"/owned"});
      check_eq(entry.file, std::string{"src/owned.cppm"});
      check_eq(entry.function, std::string{"owned"});
      check_eq(entry.provenance.size(), std::size_t{1});
      check_eq(entry.provenance[0].kind, std::string{"alloc"});
      check_eq(entry.provenance[0].detail, std::string{"owned provenance"});
      check(entry.error.detail.empty() && entry.error.detail.data() == nullptr,
            "entry error detail cleared after source destruction");
      check(entry.error.path.empty() && entry.error.path.data() == nullptr,
            "entry error path cleared after source destruction");
      check(entry.error.provenance.empty() &&
                entry.error.provenance.data() == nullptr,
            "entry error provenance cleared after source destruction");
      check_eq(entry.error.code_id, code::parser_pos_out_of_bounds);
      check_eq(entry.error.limit, std::size_t{4});
      const std::string json = render_report_json(report, "full", 9);
      check(json.find("\"detail\":\"owned detail\"") != std::string::npos,
            "owned detail rendered after source destruction");
      check(json.find("\"provenance\":[{\"kind\":\"alloc\","
                      "\"site_id\":7,\"detail\":\"owned provenance\"}]") !=
                std::string::npos,
            "owned provenance rendered after source destruction");
    }};

// @test sanitize.report.utf8_escaping_contract
[[maybe_unused]] static const registrar test_sanitize_report_utf8_escaping{
    "sanitize.report.utf8_escaping_contract", [] {
      const std::string valid_utf8{"\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"};
      std::string detail = valid_utf8 + " bad " + std::string{"\x80", 1} +
                           " lone " + std::string{"\xC3", 1} + " tail " +
                           std::string{"\xC0\xAF", 2} + " overlong " +
                           std::string{"\xED\xA0\x80", 3} +
                           " surrogate \x7F truncated " +
                           std::string{"\xE2\x82", 2};
      report_builder report(2);
      report.add(5, diagnostic{code::utf8_truncated, 1, 2, 3, 4, detail});
      const std::string json = render_report_json(report, "full", 1);
      const std::string expected_detail =
          std::string{"\""} + valid_utf8 +
          " bad \\u0080 lone \\u00c3 tail \\u00c0\\u00af overlong "
          "\\u00ed\\u00a0\\u0080 surrogate \\u007f truncated \\u00e2\\u0082\"";
      check(json.find("\"detail\":" + expected_detail) != std::string::npos,
            "valid UTF-8 emitted unchanged and invalid bytes escaped");
      check(json.find("\\u00c3\\u00a9") == std::string::npos,
            "UTF-8 is not byte-wise escaped into mojibake");

      std::string buffer(json.size() + 4U, static_cast<char>(0xAA));
      const auto fixed = render_report_json_fixed(
          report, buffer.data(), buffer.size(), "full", 1);
      check(fixed.complete && fixed.size == json.size(),
            "fixed renderer fits UTF-8 report");
      check_eq(buffer.substr(0, json.size()), json);

      std::string streamed;
      const bool stream_ok = write_report_json(
          [](void* context, const char* data,
             std::size_t size) noexcept -> bool {
            static_cast<std::string*>(context)->append(data, size);
            return true;
          },
          &streamed, report, "full", 1);
      check(stream_ok, "stream renderer succeeds on UTF-8 report");
      check_eq(streamed, json);

      check_eq(std::string{code_name(code::shadow_invalid_region)},
               "shadow_invalid_region");
      check_eq(std::string{code_name(code::shadow_invalid_provenance_kind)},
               "shadow_invalid_provenance_kind");
      check(category_of(code::shadow_invalid_region) == category::address,
            "invalid region code uses address range");
    }};

// @test sanitize.report.fixed_and_stream_writers
[[maybe_unused]] static const registrar test_sanitize_report_fixed_stream{
    "sanitize.report.fixed_and_stream_writers", [] {
      report_builder report(8);
      std::string detail = "quote \" slash \\ newline \n tab \t high \x7F";
      std::string path = "/items/0";
      std::string provenance_detail = "allocation 12";
      const provenance_entry provenance[] = {
          provenance_entry{"alloc", 11, provenance_detail},
      };
      const site_location location{"src/a.cppm", 12, 3,
                                   "reflect::detail::parse"};
      report.add(5,
                 diagnostic{code::parser_pos_out_of_bounds, 1, 2, 3, 4,
                            detail, path, provenance},
                 location, 0);
      report.add(17,
                 diagnostic{code::utf8_truncated, 1, 1, no_value, 2,
                            "second detail"},
                 {}, 0);
      const std::string expected = render_report_json(report, "ci", 33);
      const std::size_t required = expected.size();

      std::string buffer(required + 8U, static_cast<char>(0xAA));
      const auto fixed = render_report_json_fixed(
          report, buffer.data(), buffer.size(), "ci", 33);
      check(fixed.complete, "fixed buffer fits exact report");
      check_eq(fixed.size, required);
      check_eq(buffer.substr(0, required), expected);
      check(buffer[required] == static_cast<char>(0xAA),
            "fixed buffer tail untouched");

      std::string small(12U, static_cast<char>(0xAA));
      const auto truncated =
          render_report_json_fixed(report, small.data(), 8U, "ci", 33);
      check(!truncated.complete, "small buffer reports incomplete");
      check_eq(truncated.size, required);
      check_eq(small.substr(0, 8U), expected.substr(0, 8U));
      check(small[8] == static_cast<char>(0xAA) &&
                small[11] == static_cast<char>(0xAA),
            "small buffer bytes past capacity untouched");

      const auto counted = render_report_json_fixed(report, nullptr, 0U, "ci",
                                                    33);
      check(!counted.complete, "null buffer reports incomplete");
      check_eq(counted.size, required);
      const auto null_with_capacity =
          render_report_json_fixed(report, nullptr, 16U, "ci", 33);
      check(!null_with_capacity.complete,
            "null buffer with capacity reports incomplete");
      check_eq(null_with_capacity.size, required);

      std::string streamed;
      const bool stream_ok = write_report_json(
          [](void* context, const char* data,
             std::size_t size) noexcept -> bool {
            static_cast<std::string*>(context)->append(data, size);
            return true;
          },
          &streamed, report, "ci", 33);
      check(stream_ok, "stream writer succeeds");
      check_eq(streamed, expected);

      const bool rejected = write_report_json(
          [](void*, const char*, std::size_t) noexcept -> bool {
            return false;
          },
          nullptr, report, "ci", 33);
      check(!rejected, "stream writer propagates callback failure");
      check(!write_report_json(nullptr, nullptr, report, "ci", 33),
            "stream writer rejects a null callback");
    }};


// @test sanitize.builder.mark_valid_and_invalid
[[maybe_unused]] static const registrar test_sanitize_builder_mark{
    "sanitize.builder.mark_valid_and_invalid", [] {
      expect_ok(check_builder_mark(0, 0), "empty table mark");
      expect_ok(check_builder_mark(0, 4), "zero mark");
      expect_ok(check_builder_mark(4, 4), "mark at table end");
      const auto invalid = check_builder_mark(5, 4);
      expect_code(invalid, code::builder_mark_nonmonotonic,
                  "mark past table end");
      check_eq(invalid.error().offset, std::size_t{5});
      check_eq(invalid.error().length, std::size_t{4});
      check_eq(invalid.error().limit, std::size_t{4});
      check_eq(std::string{code_name(code::builder_mark_nonmonotonic)},
               std::string{"builder_mark_nonmonotonic"});
      check(category_of(code::builder_mark_nonmonotonic) == category::reflect,
            "builder mark reflect category");
    }};

// @test sanitize.builder.mark_history_valid_and_invalid
[[maybe_unused]] static const registrar test_sanitize_builder_mark_history{
    "sanitize.builder.mark_history_valid_and_invalid", [] {
      expect_ok(check_builder_mark_history(0, 0, 0), "empty history");
      expect_ok(check_builder_mark_history(4, 4, 4), "closed range boundary");
      expect_ok(check_builder_mark_history(4, 6, 4), "append after close");
      expect_ok(check_builder_mark_history(5, 5, 5), "monotonic advance");

      const auto past = check_builder_mark_history(5, 4, 0);
      expect_code(past, code::builder_mark_nonmonotonic,
                  "history mark past table end");
      check_eq(past.error().offset, std::size_t{5});
      check_eq(past.error().length, std::size_t{4});
      check_eq(past.error().limit, std::size_t{4});

      const auto corrupt = check_builder_mark_history(1, 2, 5);
      expect_code(corrupt, code::builder_mark_nonmonotonic,
                  "history floor past table end");
      check_eq(corrupt.error().offset, std::size_t{5});
      check_eq(corrupt.error().length, std::size_t{1});
      check_eq(corrupt.error().limit, std::size_t{2});

      const auto regressed = check_builder_mark_history(1, 5, 3);
      expect_code(regressed, code::builder_mark_nonmonotonic,
                  "history mark precedes closed range");
      check_eq(regressed.error().offset, std::size_t{1});
      check_eq(regressed.error().length, std::size_t{3});
      check_eq(regressed.error().limit, std::size_t{5});
      check_eq(regressed.error().detail,
               std::string_view{"builder mark precedes previously closed range"});
    }};

// @test sanitize.boundary.ondemand_parser_simd
[[maybe_unused]] static const registrar test_sanitize_boundary_validators{
    "sanitize.boundary.ondemand_parser_simd", [] {
      expect_ok(check_parser(parser_witness{4, 0, 0, 0}),
                "parser witness defaults");
      expect_ok(check_parser(parser_witness{4, 4, 0, 0, {}, 3, 3, true}),
                "parser depth at maximum");
      const auto depth =
          check_parser(parser_witness{4, 0, 0, 0, {}, 4, 3, false});
      expect_code(depth, code::parser_depth_exceeded,
                  "parser depth above maximum");
      check_eq(depth.error().offset, std::size_t{4});
      check_eq(depth.error().limit, std::size_t{3});
      expect_ok(check_parser(parser_witness{4, 0, 0, 2, {}, 1, 3, false}),
                "parser value boundary permits pending members");

      expect_ok(check_ondemand_token_pointer(3, 2), "token pointer in array");
      const auto pointer = check_ondemand_token_pointer(3, 3);
      expect_code(pointer, code::ondemand_token_pointer_invalid,
                  "token pointer past array");
      check_eq(pointer.error().offset, std::size_t{3});
      check_eq(pointer.error().limit, std::size_t{3});

      expect_ok(check_ondemand_token_index(3, 2), "token index in range");
      const auto index = check_ondemand_token_index(3, 3);
      expect_code(index, code::ondemand_token_index_invalid,
                  "token index past array");
      check_eq(index.error().offset, std::size_t{3});
      check_eq(index.error().limit, std::size_t{3});

      expect_ok(check_ondemand_depth_walk(5, 4, 3), "depth walk in range");
      expect_code(check_ondemand_depth_walk(5, 5, 0),
                  code::ondemand_depth_walk_invalid,
                  "depth walk token index past array");
      expect_code(check_ondemand_depth_walk(5, 4, 5),
                  code::ondemand_depth_walk_invalid,
                  "depth exceeds preceding token count");
      expect_code(check_ondemand_depth_walk(0, 0, 0),
                  code::ondemand_depth_walk_invalid,
                  "depth walk empty token array");

      constexpr std::uint64_t all_bits = ~std::uint64_t{0};
      expect_ok(check_simd_block(simd_block_witness{64, 0, 64, all_bits, 0x5}),
                "full SIMD block");
      expect_ok(check_simd_block(simd_block_witness{10, 6, 4, 0xF, 0x5}),
                "tail SIMD block");
      const auto bounds =
          check_simd_block(simd_block_witness{10, 8, 4, 0xF, 0x1});
      expect_code(bounds, code::simd_block_bounds_invalid,
                  "SIMD block past input");
      check_eq(bounds.error().offset, std::size_t{8});
      check_eq(bounds.error().length, std::size_t{4});
      check_eq(bounds.error().limit, std::size_t{10});
      const auto width =
          check_simd_block(simd_block_witness{128, 0, 65, all_bits, 0});
      expect_code(width, code::simd_block_bounds_invalid,
                  "SIMD block wider than classifier");
      check_eq(width.error().limit, std::size_t{64});
      expect_code(
          check_simd_block(simd_block_witness{10, 0, 4, 0x7, 0x1}),
          code::simd_mask_count_mismatch, "valid mask popcount mismatch");
      const auto observed =
          check_simd_block(simd_block_witness{10, 0, 4, 0xF, 0x10});
      expect_code(observed, code::simd_mask_count_mismatch,
                  "observed mask outside valid region");
      check_eq(observed.error().offset, std::size_t{0});
      check_eq(observed.error().length, std::size_t{1});
      check_eq(observed.error().limit, std::size_t{4});
    }};

// @test sanitize.umbrella.core_reexports
[[maybe_unused]] static const registrar test_sanitize_umbrella_core_reexports{
    "sanitize.umbrella.core_reexports", [] {
      expect_ok(check_stream_segment(4, 1, 3), "stream segment in range");
      expect_code(check_stream_segment(4, 3, 2),
                  code::stream_segment_bounds_invalid,
                  "stream segment reversed");
      expect_ok(check_stream_rebase(8, 2, 6), "stream rebase in range");
      expect_code(check_stream_rebase(8, 6, 3), code::stream_rebase_overflow,
                  "stream rebase overflow");

      expect_ok(check_patch_path_token("ok"), "patch token utf8");
      expect_code(check_patch_path_token(make_bytes({0xFF})),
                  code::patch_path_decode_invalid, "patch token invalid");
      expect_ok(check_patch_frame_next(3, 2), "patch frame next in range");
      expect_code(check_patch_frame_next(3, 4),
                  code::patch_frame_next_out_of_range,
                  "patch frame next past size");
      expect_ok(check_patch_node(6), "patch node in kind range");
      expect_code(check_patch_node(7), code::patch_copy_node_invalid,
                  "patch node outside kind range");

      expect_ok(check_builder_node_index(1, 0), "builder node index");
      expect_code(check_builder_node_index(0, 0),
                  code::builder_node_index_overflow,
                  "builder node index on empty table");
      expect_ok(check_builder_size(10, 20), "builder size in range");
      expect_code(
          check_builder_size(
              static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()),
              1),
          code::builder_size_truncated, "builder size overflow");
      expect_ok(check_builder_pool_class(8, 0, 8, 8),
                "builder pool class exact");
      expect_code(check_builder_pool_class(0, 0, 8, 8),
                  code::builder_pool_class_invalid,
                  "builder pool class zero bytes");

      expect_ok(check_escape_decode("ok"), "escape decode utf8");
      expect_code(check_escape_decode(make_bytes({0xFF})),
                  code::escape_decode_invalid, "escape decode invalid");

      check_eq(sha256_hex("abc"),
               std::string{"ba7816bf8f01cfea414140de5dae2223b00361a396177a9"
                           "cb410ff61f20015ad"});
      sha256_hasher hasher;
      hasher.update("a");
      hasher.update("bc");
      const std::array<std::uint8_t, 32> digest = hasher.finish();
      check_eq(digest[0], std::uint8_t{0xBA});
      check_eq(digest[31], std::uint8_t{0xAD});

      report_builder report(1);
      report.add(7, diagnostic{code::tape_empty, no_value, no_value, no_value,
                               no_value, "empty tape"});
      std::string entry;
      append_report_entry_json(entry, report.entries().front());
      check(entry.find("\"name\":\"tape_empty\"") != std::string::npos,
            "rendered report entry includes code name");
    }};

}  // namespace