#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.json.ondemand;
import reflect.json.patch;
import reflect.json.parser;
import reflect.json.scanner;
import reflect.json.serializer;
import reflect.json.stream;
import reflect.sanitize.core;
import reflect.sanitize.runtime;
import reflect.test.harness;

using reflect::sanitize::core::code;
using reflect::sanitize::core::dom_witness;
using reflect::sanitize::core::member_witness;
using reflect::sanitize::core::node_kind;
using reflect::sanitize::core::node_witness;
using reflect::sanitize::core::parser_witness;
using reflect::sanitize::core::simd_block_witness;
using reflect::sanitize::core::tape_kind;
using reflect::sanitize::core::tape_token;
using reflect::sanitize::runtime::active_runtime;
using reflect::sanitize::runtime::build_default_options;
using reflect::sanitize::runtime::check_builder_node_index_witness;
using reflect::sanitize::runtime::check_builder_pool_class_witness;
using reflect::sanitize::runtime::check_builder_size_witness;
using reflect::sanitize::runtime::check_dom_witness;
using reflect::sanitize::runtime::check_escape_decode_witness;
using reflect::sanitize::runtime::check_ondemand_depth_walk_witness;
using reflect::sanitize::runtime::check_ondemand_token_index_witness;
using reflect::sanitize::runtime::check_ondemand_token_pointer_witness;
using reflect::sanitize::runtime::check_parser_witness;
using reflect::sanitize::runtime::check_simd_block_witness;
using reflect::sanitize::runtime::check_patch_frame_next_witness;
using reflect::sanitize::runtime::check_patch_node_witness;
using reflect::sanitize::runtime::check_patch_path_witness;
using reflect::sanitize::runtime::check_stream_rebase_witness;
using reflect::sanitize::runtime::check_stream_segment_witness;
using reflect::sanitize::runtime::check_tape_witness;
using reflect::sanitize::runtime::check_text_range_witness;
using reflect::sanitize::runtime::check_utf8_witness;
using reflect::sanitize::runtime::mode;
using reflect::sanitize::runtime::render_active_report_json;
using reflect::sanitize::runtime::reset_runtime;
using reflect::sanitize::runtime::runtime_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

namespace {

runtime_options witness_collect_options() {
  runtime_options options = build_default_options();
  options.selected_mode = mode::full;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 32;
  return options;
}

}  // namespace

// @test sanitize.witness.valid_inputs_clean_and_hooks_active
[[maybe_unused]] static const registrar test_witness_valid{
    "sanitize.witness.valid_inputs_clean_and_hooks_active", [] {
      reset_runtime(witness_collect_options());
      const std::string_view input =
          "{\"alpha\":[1,true,null,\"x\"],\"beta\":-2.5}";
      auto parsed = reflect::json::parser::parse(input);
      check(parsed.has_value(), "valid document parses");
      const std::string expected =
          "{\"alpha\":[1,true,null,\"x\"],\"beta\":-2.5}";
      check_eq(reflect::json::stringify(*parsed), expected);

      auto scanned = reflect::json::scanner::structural_index::build(input);
      check(scanned.has_value(), "valid document scans");
      check_eq(scanned->size(), std::size_t{9});

      reflect::engine::builder builder;
      const std::uint32_t key_offset = builder.append_text("key");
      const std::uint32_t text = builder.make_string_range(key_offset, 3);
      const std::uint32_t number = builder.make_int64(17);
      const std::uint32_t array =
          builder.make_array(std::vector<std::uint32_t>{text, number});
      const std::uint32_t object = builder.make_object(
          std::vector<reflect::engine::builder::object_entry>{
              {"values", array}});
      reflect::engine::document doc = builder.finish(object);
      check_eq(reflect::json::stringify(doc),
               std::string{"{\"values\":[\"key\",17]}"});

      auto ondemand_doc =
          reflect::json::ondemand::parse(std::string_view{"{\"k\":\"\\u0041\"}"});
      check(ondemand_doc.has_value(), "escaped on-demand document parses");
      const auto decoded = (*ondemand_doc)["k"].get_string();
      check(decoded.has_value(), "escaped on-demand string decodes");
      check_eq(*decoded, std::string_view{"A"});
      check_eq((*ondemand_doc)["k"].current_depth(), std::size_t{1});
      const auto typed = (*ondemand_doc)["k"].get<std::string>();
      check(typed.has_value() && *typed == "A",
            "typed on-demand string read succeeds");

      const auto& state = active_runtime();
      check(!state.violation_seen, "valid inputs produce no violation");
      check_eq(state.report.entries().size(), std::size_t{0});
      check_eq(state.exit_code(), 0);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(state.checks_checked >= std::uint64_t{8},
            "parser, scanner, builder, serializer, and ondemand hooks ran");
#else
      check_eq(state.checks_checked, std::uint64_t{0});
#endif
      reset_runtime(build_default_options());
    }};

// @test sanitize.witness.fixtures_detected_and_deterministic
[[maybe_unused]] static const registrar test_witness_fixtures{
    "sanitize.witness.fixtures_detected_and_deterministic", [] {
      const auto run_fixtures = [&]() -> std::string {
        reset_runtime(witness_collect_options());
        const node_witness nodes[] = {
            node_witness{node_kind::null_value, false, 0, 0},
            node_witness{node_kind::array, false, 0, 2},
            node_witness{node_kind::integer, false, 0, 0},
        };
        const std::uint32_t elements[] = {2, 99};
        const dom_witness dom{
            std::span<const node_witness>{nodes},
            std::span<const std::uint32_t>{elements},
            std::span<const member_witness>{},
            0,
            1,
        };
        check_dom_witness(
            dom, reflect::sanitize::runtime::site_engine_builder_finish);

        const std::string_view tape_input = "{\"a\":1}";
        const tape_token tokens[] = {
            tape_token{0, 7, 3, 2, tape_kind::object},
            tape_token{1, 4, 0, 0, tape_kind::string},
            tape_token{5, 6, 0, 0, tape_kind::number},
        };
        check_tape_witness(
            std::span<const tape_token>{tokens}, tape_input, 512,
            reflect::sanitize::runtime::site_scanner_tape_build);

        const std::string overlong{"\xC0\xAF", 2};
        check_utf8_witness(overlong, 31);
        check_text_range_witness(16, 10, 7, 32);

        check_parser_witness(
            reflect::sanitize::core::parser_witness{4, 5, 0, 0},
            reflect::sanitize::runtime::site_parser_run);
        check_parser_witness(
            reflect::sanitize::core::parser_witness{
                4, 0, std::uint64_t{0xFFFFFFFFU} - 1U, 0},
            reflect::sanitize::runtime::site_parser_run);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        reflect::engine::builder text_builder;
        text_builder.append_text("abc");
        check(text_builder.text_view(10, 1).empty(),
              "out-of-range text view keeps fallback");
        // Text append runs the size and pooled-allocation witnesses and the
        // text view runs the text-range witness, in addition to the six
        // fixtures. Builder construction stays allocation-free until the
        // first node or text is appended.
        constexpr std::size_t expected_entries = 7;
        constexpr std::size_t expected_checks = 9;
#else
        constexpr std::size_t expected_entries = 6;
        constexpr std::size_t expected_checks = 6;
#endif

        const auto& state = active_runtime();
        check(state.violation_seen, "violations recorded");
        check_eq(state.violations_seen,
                 static_cast<std::uint64_t>(expected_entries));
        check_eq(state.checks_checked,
                 static_cast<std::uint64_t>(expected_checks));
        check_eq(state.report.entries().size(), expected_entries);
        check(state.report.entries()[0].error.code_id ==
                  code::dom_child_index_out_of_range,
              "dom fixture code");
        check(state.report.entries()[1].error.code_id ==
                  code::tape_child_count_mismatch,
              "tape fixture code");
        check(state.report.entries()[2].error.code_id == code::utf8_overlong,
              "utf8 fixture code");
        check(state.report.entries()[3].error.code_id ==
                  code::text_range_out_of_bounds,
              "text fixture code");
        check_eq(state.report.entries()[1].site_id,
                 reflect::sanitize::runtime::site_scanner_tape_build);
        check_eq(state.report.entries()[3].site_id, std::uint32_t{32});
        check(state.report.entries()[4].error.code_id ==
                  code::parser_pos_out_of_bounds,
              "parser position fixture code");
        check(state.report.entries()[5].error.code_id ==
                  code::parser_source_base_overflow,
              "parser source base fixture code");
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        check(state.report.entries()[6].error.code_id ==
                  code::text_offset_out_of_range,
              "builder text view fixture code");
        check_eq(state.report.entries()[6].site_id,
                 reflect::sanitize::runtime::site_engine_builder_text_view);
#endif

        check_text_range_witness(16, 10, 7, 32);
        check_eq(state.report.entries().size(), expected_entries);
        check_eq(state.report.dropped_count(), std::size_t{1});
        check_eq(state.exit_code(), 2);
        return render_active_report_json(7);
      };

      const std::string first = run_fixtures();
      const std::string second = run_fixtures();
      check_eq(first, second);
      check(first.rfind("{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\",\"input_size\":7,", 0) == 0U,
            "report header order");
      check(first.find("\"name\":\"dom_child_index_out_of_range\"") !=
                std::string::npos,
            "dom code rendered");
      check(first.find("\"name\":\"tape_child_count_mismatch\"") !=
                std::string::npos,
            "tape code rendered");
      check(first.find("\"name\":\"utf8_overlong\"") != std::string::npos,
            "utf8 code rendered");
      check(first.find("\"name\":\"text_range_out_of_bounds\"") !=
                std::string::npos,
            "text code rendered");
      check(first.find("\"dropped_count\":1") != std::string::npos,
            "duplicate dropped count");
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(first.find("\"file\":\"src/engine/engine.cppm\"") !=
                std::string::npos,
            "builder site metadata rendered");
#endif
      check(first.find("\"category\":\"reflect\"") != std::string::npos,
            "reflect category rendered");
      reset_runtime(build_default_options());
    }};

// @test sanitize.witness.stream_and_patch_hooks
[[maybe_unused]] static const registrar test_witness_stream_patch{
    "sanitize.witness.stream_and_patch_hooks", [] {
      reset_runtime(witness_collect_options());
      auto stream = reflect::json::stream::parse_many(
          "1 2",
          reflect::json::stream::stream_format::whitespace_delimited);
      const auto first = stream.next();
      check(first.has_value() && first->has_value(),
            "first streamed document parses");
      const auto second = stream.next();
      check(second.has_value() && second->has_value(),
            "second streamed document parses");
      const auto end = stream.next();
      check(end.has_value() && !end->has_value(), "stream ends cleanly");

      const auto patched = reflect::json::patch::apply_patch(
          std::string_view{"[1,2]"},
          std::string_view{
              "[{\"op\":\"replace\",\"path\":\"/1\",\"value\":3}]"});
      check(patched.has_value(), "valid patch applies");
      check_eq(reflect::json::stringify(*patched), std::string{"[1,3]"});

      const auto& clean_state = active_runtime();
      check(!clean_state.violation_seen,
            "valid stream and patch inputs stay clean");
      check_eq(clean_state.report.entries().size(), std::size_t{0});
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(clean_state.checks_checked >= std::uint64_t{6},
            "stream and patch hooks ran");
#else
      check_eq(clean_state.checks_checked, std::uint64_t{0});
#endif

      reset_runtime(witness_collect_options());
      check_stream_segment_witness(
          10, 8, 12,
          reflect::sanitize::runtime::site_stream_segment_bounds);
      check_stream_rebase_witness(
          10, 8, 5,
          reflect::sanitize::runtime::site_stream_rebase);
      const std::string invalid_utf8{"\xC0\xAF", 2};
      check_patch_path_witness(
          invalid_utf8,
          reflect::sanitize::runtime::site_patch_path_token);
      check_patch_frame_next_witness(
          4, 5, reflect::sanitize::runtime::site_patch_frame_next);
      check_patch_node_witness(
          9, reflect::sanitize::runtime::site_patch_copy_node);

      const auto& state = active_runtime();
      check_eq(state.report.entries().size(), std::size_t{5});
      check(state.report.entries()[0].error.code_id ==
                code::stream_segment_bounds_invalid,
            "stream segment fixture code");
      check(state.report.entries()[1].error.code_id ==
                code::stream_rebase_overflow,
            "stream rebase fixture code");
      check(state.report.entries()[2].error.code_id ==
                code::patch_path_decode_invalid,
            "patch path fixture code");
      check(state.report.entries()[3].error.code_id ==
                code::patch_frame_next_out_of_range,
            "patch frame fixture code");
      check(state.report.entries()[4].error.code_id ==
                code::patch_copy_node_invalid,
            "patch node fixture code");
      check_eq(state.report.entries()[0].site_id,
               reflect::sanitize::runtime::site_stream_segment_bounds);
      check_eq(state.report.entries()[2].site_id,
               reflect::sanitize::runtime::site_patch_path_token);
      check_eq(state.report.entries()[4].site_id,
               reflect::sanitize::runtime::site_patch_copy_node);
      check_eq(state.report.entries()[0].file,
               std::string{"src/formats/json/stream.cppm"});
      check_eq(state.report.entries()[2].file,
               std::string{"src/formats/json/patch.cppm"});
      const std::string report = render_active_report_json(10);
      check(report.find("\"name\":\"stream_segment_bounds_invalid\"") !=
                std::string::npos,
            "stream segment code rendered");
      check(report.find("\"name\":\"patch_copy_node_invalid\"") !=
                std::string::npos,
            "patch node code rendered");
      reset_runtime(build_default_options());
    }};

// @test sanitize.witness.builder_mark_hooks
[[maybe_unused]] static const registrar test_witness_builder_marks{
    "sanitize.witness.builder_mark_hooks", [] {
      reset_runtime(witness_collect_options());
      reflect::engine::builder valid;
      const std::size_t array_mark = valid.element_mark();
      const std::uint32_t number = valid.make_int64(3);
      valid.push_element(number);
      const std::uint32_t array = valid.make_array_since(array_mark);
      const std::size_t member_mark = valid.member_mark();
      const std::uint32_t key_offset = valid.append_text("k");
      valid.push_member_range(key_offset, 1, array);
      const std::uint32_t object = valid.make_object_since(member_mark);
      reflect::engine::document doc = valid.finish(object);
      check_eq(reflect::json::stringify(doc), std::string{"{\"k\":[3]}"});
      const auto& clean_state = active_runtime();
      check(!clean_state.violation_seen,
            "valid builder marks produce no violation");
      check_eq(clean_state.report.entries().size(), std::size_t{0});
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(clean_state.checks_checked >= std::uint64_t{2},
            "builder mark hooks ran");
#endif

      reset_runtime(witness_collect_options());
      reflect::engine::builder invalid_array;
      static_cast<void>(invalid_array.make_array_since(5));
      const auto& array_state = active_runtime();
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(array_state.violation_seen, "invalid array mark detected");
      check_eq(array_state.report.entries().size(), std::size_t{1});
      check(array_state.report.entries()[0].error.code_id ==
                code::builder_mark_nonmonotonic,
            "builder mark fixture code");
      check_eq(array_state.report.entries()[0].site_id,
               reflect::sanitize::runtime::
                   site_engine_builder_make_array_since);
      check_eq(array_state.report.entries()[0].file,
               std::string{"src/engine/engine.cppm"});
      check_eq(array_state.report.entries()[0].line, std::uint32_t{1440});
      check_eq(array_state.report.entries()[0].column, std::uint32_t{1});
      check_eq(array_state.report.entries()[0].function,
               std::string{"reflect::engine::builder::make_array_since"});
      const std::string array_report = render_active_report_json(4);
      check(array_report.find("\"name\":\"builder_mark_nonmonotonic\"") !=
                std::string::npos,
            "builder mark code rendered");
#else
      check(!array_state.violation_seen, "witness build only hook");
      check_eq(array_state.report.entries().size(), std::size_t{0});
#endif

      reset_runtime(witness_collect_options());
      reflect::engine::builder invalid_object;
      const std::uint32_t object_mark = invalid_object.make_object_since(3);
      check_eq(object_mark, std::uint32_t{1});
      const auto& object_state = active_runtime();
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(object_state.violation_seen, "invalid object mark detected");
      check_eq(object_state.report.entries().size(), std::size_t{1});
      check(object_state.report.entries()[0].error.code_id ==
                code::builder_mark_nonmonotonic,
            "builder object mark fixture code");
      check_eq(object_state.report.entries()[0].site_id,
               reflect::sanitize::runtime::
                   site_engine_builder_make_object_since);
      check_eq(object_state.report.entries()[0].line, std::uint32_t{1482});
      check_eq(object_state.report.entries()[0].function,
               std::string{"reflect::engine::builder::make_object_since"});
#else
      check(!object_state.violation_seen, "witness build only object hook");
      check_eq(object_state.report.entries().size(), std::size_t{0});
#endif

      reset_runtime(witness_collect_options());
      reflect::engine::builder reused;
      const std::size_t first_mark = reused.element_mark();
      const std::uint32_t element = reused.make_int64(9);
      reused.push_element(element);
      const std::uint32_t first_array = reused.make_array_since(first_mark);
      const std::uint32_t second_array = reused.make_array_since(first_mark);
      reflect::engine::document reused_doc =
          reused.finish(reused.make_array({first_array, second_array}));
      check_eq(reflect::json::stringify(reused_doc), std::string{"[[9],[9]]"});
      const auto& reuse_state = active_runtime();
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(reuse_state.violation_seen,
            "reused lower builder mark detected across calls");
      check_eq(reuse_state.report.entries().size(), std::size_t{1});
      check(reuse_state.report.entries()[0].error.code_id ==
                code::builder_mark_nonmonotonic,
            "builder mark history fixture code");
      check_eq(reuse_state.report.entries()[0].error.offset, std::size_t{0});
      check_eq(reuse_state.report.entries()[0].error.length, std::size_t{1});
      check_eq(reuse_state.report.entries()[0].error.limit, std::size_t{1});
      check_eq(reuse_state.report.entries()[0].detail,
               std::string{
                   "builder mark precedes previously closed range"});
      check(reuse_state.report.entries()[0].error.detail.empty(),
            "builder mark entry error detail view cleared");
      check_eq(reuse_state.report.entries()[0].site_id,
               reflect::sanitize::runtime::
                   site_engine_builder_make_array_since);
#else
      check(!reuse_state.violation_seen,
            "normal build keeps builder fallback without witness");
      check_eq(reuse_state.report.entries().size(), std::size_t{0});
#endif
      reset_runtime(build_default_options());
    }};

// @test sanitize.witness.boundary_hooks
[[maybe_unused]] static const registrar test_witness_boundary_hooks{
    "sanitize.witness.boundary_hooks", [] {
      reset_runtime(witness_collect_options());
      check_parser_witness(parser_witness{4, 0, 0, 0, {}, 4, 3, true},
                           reflect::sanitize::runtime::
                               site_parser_value_boundary);
      check_ondemand_token_pointer_witness(
          3, 3, reflect::sanitize::runtime::site_ondemand_token_pointer);
      check_ondemand_token_index_witness(
          3, 3, reflect::sanitize::runtime::site_ondemand_token_index);
      check_ondemand_depth_walk_witness(
          3, 2, 3, reflect::sanitize::runtime::site_ondemand_depth_walk);
      check_simd_block_witness(
          simd_block_witness{10, 6, 4, 0xF, 0x10},
          reflect::sanitize::runtime::site_scanner_simd_block);

      const auto& state = active_runtime();
      check(state.violation_seen, "boundary fixtures detected");
      check_eq(state.report.entries().size(), std::size_t{5});
      check(state.report.entries()[0].error.code_id ==
                code::parser_depth_exceeded,
            "parser depth fixture code");
      check(state.report.entries()[1].error.code_id ==
                code::ondemand_token_pointer_invalid,
            "on-demand pointer fixture code");
      check(state.report.entries()[2].error.code_id ==
                code::ondemand_token_index_invalid,
            "on-demand index fixture code");
      check(state.report.entries()[3].error.code_id ==
                code::ondemand_depth_walk_invalid,
            "on-demand depth fixture code");
      check(state.report.entries()[4].error.code_id ==
                code::simd_mask_count_mismatch,
            "SIMD mask fixture code");
      check_eq(state.report.entries()[0].file,
               std::string{"src/formats/json/parser.cppm"});
      check_eq(state.report.entries()[1].file,
               std::string{"src/formats/json/ondemand.cppm"});
      check_eq(state.report.entries()[4].file,
               std::string{"src/formats/json/scanner.cppm"});
      check_eq(state.report.entries()[4].site_id,
               reflect::sanitize::runtime::site_scanner_simd_block);
      const std::string report = render_active_report_json(8);
      check(report.find("\"name\":\"parser_depth_exceeded\"") !=
                std::string::npos,
            "parser depth code rendered");
      check(report.find("\"name\":\"simd_mask_count_mismatch\"") !=
                std::string::npos,
            "SIMD mask code rendered");
      reset_runtime(build_default_options());
    }};

// @test sanitize.witness.decode_and_builder_hooks
[[maybe_unused]] static const registrar test_witness_decode_builder{
    "sanitize.witness.decode_and_builder_hooks", [] {
      reset_runtime(witness_collect_options());
      const std::string_view input =
          R"({"k\u0041":"v\u00e9","raw":"plain"})";
      auto parsed = reflect::json::parser::parse(input);
      check(parsed.has_value(), "escaped and raw strings parse");
      check_eq((*parsed)["kA"].as_string(),
               std::string_view{"v\xC3\xA9"});
      check_eq((*parsed)["raw"].as_string(), std::string_view{"plain"});

      reflect::engine::format::parse_options reject_options;
      reject_options.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto legacy = reflect::json::parser::parse(input, reject_options);
      check(legacy.has_value(), "legacy parser decodes escaped and raw strings");
      check_eq((*legacy)["kA"].as_string(),
               std::string_view{"v\xC3\xA9"});
      check_eq((*legacy)["raw"].as_string(), std::string_view{"plain"});

      std::string decoded;
      reflect::engine::error decode_error;
      check(reflect::json::scanner::decode_string("a\\u0041", 1, decoded,
                                                  decode_error, true),
            "scanner decoded escaped string");
      check_eq(decoded, std::string{"aA"});
      decoded.clear();
      check(reflect::json::scanner::decode_string("plain", 1, decoded,
                                                  decode_error, true),
            "scanner decoded raw string");
      check_eq(decoded, std::string{"plain"});

      reflect::engine::builder builder;
      builder.reserve(8, 32, 8, 8);
      const std::uint32_t key = builder.append_text("key");
      static_cast<void>(builder.make_string("value"));
      const std::uint32_t number = builder.make_int64(7);
      builder.push_element(number);
      const std::uint32_t array = builder.make_array_since(0);
      builder.push_member_range(key, 3, array);
      const std::uint32_t object = builder.make_object_since(0);
      reflect::engine::document doc = builder.finish(object);
      check_eq(reflect::json::stringify(doc),
               std::string{"{\"key\":[7]}"});

      const auto& clean = active_runtime();
      check(!clean.violation_seen,
            "valid decode and builder inputs stay clean");
      check_eq(clean.report.entries().size(), std::size_t{0});
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(clean.checks_checked >= std::uint64_t{12},
            "decode and builder hooks ran");
#else
      check_eq(clean.checks_checked, std::uint64_t{0});
#endif

      constexpr std::size_t uint32_max =
          static_cast<std::size_t>(
              std::numeric_limits<std::uint32_t>::max());
      check_builder_node_index_witness(
          1U, 0U, reflect::sanitize::runtime::site_engine_builder_push);
      check_builder_node_index_witness(
          4U, 3U, reflect::sanitize::runtime::site_engine_builder_push);
      check_builder_size_witness(
          uint32_max - 1U, 1U,
          reflect::sanitize::runtime::site_engine_builder_size);
      check_builder_pool_class_witness(
          16U, 0U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_builder_pool_class_witness(
          17U, 1U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_builder_pool_class_witness(
          std::size_t{16} << 18, 18U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_builder_pool_class_witness(
          (std::size_t{16} << 18) + 1U, 19U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_escape_decode_witness(
          "caf\xC3\xA9",
          reflect::sanitize::runtime::site_scanner_decode_string);
      check_escape_decode_witness(
          "",
          reflect::sanitize::runtime::site_parser_decode_string);
      check(!active_runtime().violation_seen,
            "valid boundary witnesses stay clean");

      reset_runtime(witness_collect_options());
      check_builder_node_index_witness(
          8U, 8U, reflect::sanitize::runtime::site_engine_builder_push);
      check_builder_node_index_witness(
          uint32_max + 2U, uint32_max + 1U,
          reflect::sanitize::runtime::site_engine_builder_push);
      check_builder_size_witness(
          uint32_max, 1U,
          reflect::sanitize::runtime::site_engine_builder_size);
      check_builder_pool_class_witness(
          17U, 0U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_builder_pool_class_witness(
          16U, 19U, 16U, 19U,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
      const std::string overlong{"\xC0\xAF", 2};
      const std::string surrogate{"\xED\xA0\x80", 3};
      const std::string too_large{"\xF4\x90\x80\x80", 4};
      const std::string truncated{"x\xE2\x82", 3};
      check_escape_decode_witness(
          overlong, reflect::sanitize::runtime::site_scanner_decode_string);
      check_escape_decode_witness(
          surrogate, reflect::sanitize::runtime::site_parser_decode_string);
      check_escape_decode_witness(
          too_large, reflect::sanitize::runtime::site_parser_decode_string);
      check_escape_decode_witness(
          truncated, reflect::sanitize::runtime::site_scanner_decode_string);

      const auto& state = active_runtime();
      check(state.violation_seen, "decode and builder fixtures detected");
      check_eq(state.report.entries().size(), std::size_t{9});
      check_eq(state.report.dropped_count(), std::size_t{0});
      check(state.report.entries()[0].error.code_id ==
                code::builder_node_index_overflow,
            "builder node table fixture code");
      check(state.report.entries()[1].error.code_id ==
                code::builder_node_index_overflow,
            "builder node range fixture code");
      check(state.report.entries()[2].error.code_id ==
                code::builder_size_truncated,
            "builder size fixture code");
      check(state.report.entries()[3].error.code_id ==
                code::builder_pool_class_invalid,
            "builder pool capacity fixture code");
      check(state.report.entries()[4].error.code_id ==
                code::builder_pool_class_invalid,
            "builder pool sentinel fixture code");
      for (std::size_t index = 5U; index < 9U; ++index) {
        check(state.report.entries()[index].error.code_id ==
                  code::escape_decode_invalid,
              "escape decode fixture code");
      }
      check_eq(state.report.entries()[0].site_id,
               reflect::sanitize::runtime::site_engine_builder_push);
      check_eq(state.report.entries()[2].site_id,
               reflect::sanitize::runtime::site_engine_builder_size);
      check_eq(state.report.entries()[3].site_id,
               reflect::sanitize::runtime::site_engine_builder_pool_class);
      check_eq(state.report.entries()[5].site_id,
               reflect::sanitize::runtime::site_scanner_decode_string);
      check_eq(state.report.entries()[6].site_id,
               reflect::sanitize::runtime::site_parser_decode_string);
      check_eq(state.report.entries()[5].file,
               std::string{"src/formats/json/scanner.cppm"});
      check_eq(state.report.entries()[6].file,
               std::string{"src/formats/json/parser.cppm"});
      check_eq(state.report.entries()[3].file,
               std::string{"src/engine/engine.cppm"});
      const std::string report = render_active_report_json(6);
      check(report.find("\"name\":\"builder_node_index_overflow\"") !=
                std::string::npos,
            "builder node code rendered");
      check(report.find("\"name\":\"builder_size_truncated\"") !=
                std::string::npos,
            "builder size code rendered");
      check(report.find("\"name\":\"builder_pool_class_invalid\"") !=
                std::string::npos,
            "builder pool code rendered");
      check(report.find("\"name\":\"escape_decode_invalid\"") !=
                std::string::npos,
            "escape decode code rendered");
      reset_runtime(build_default_options());
    }};
