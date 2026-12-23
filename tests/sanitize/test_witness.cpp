#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import reflect.engine;
import reflect.json.parser;
import reflect.json.scanner;
import reflect.json.serializer;
import reflect.sanitize.core;
import reflect.sanitize.runtime;
import reflect.test.harness;

using reflect::sanitize::core::code;
using reflect::sanitize::core::dom_witness;
using reflect::sanitize::core::member_witness;
using reflect::sanitize::core::node_kind;
using reflect::sanitize::core::node_witness;
using reflect::sanitize::core::tape_kind;
using reflect::sanitize::core::tape_token;
using reflect::sanitize::runtime::active_runtime;
using reflect::sanitize::runtime::build_default_options;
using reflect::sanitize::runtime::check_dom_witness;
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

      const auto& state = active_runtime();
      check(!state.violation_seen, "valid inputs produce no violation");
      check_eq(state.report.entries().size(), std::size_t{0});
      check_eq(state.exit_code(), 0);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      check(state.checks_checked >= std::uint64_t{3},
            "parser, scanner, and builder hooks ran");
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

        const auto& state = active_runtime();
        check(state.violation_seen, "violations recorded");
        check_eq(state.violations_seen, std::uint64_t{4});
        check_eq(state.checks_checked, std::uint64_t{4});
        check_eq(state.report.entries().size(), std::size_t{4});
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

        check_text_range_witness(16, 10, 7, 32);
        check_eq(state.report.entries().size(), std::size_t{4});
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
      reset_runtime(build_default_options());
    }};
