#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

import reflect.sanitize.runtime;
import reflect.sanitize.core;
import reflect.test.harness;

using reflect::sanitize::core::code;
using reflect::sanitize::core::diagnostic;
using reflect::sanitize::core::no_value;
using reflect::sanitize::runtime::active_runtime;
using reflect::sanitize::runtime::build_default_options;
using reflect::sanitize::runtime::check_text_range_witness;
using reflect::sanitize::runtime::config_error;
using reflect::sanitize::runtime::config_error_code;
using reflect::sanitize::runtime::config_error_name;
using reflect::sanitize::runtime::default_options;
using reflect::sanitize::runtime::mode;
using reflect::sanitize::runtime::mode_name;
using reflect::sanitize::runtime::option_layer;
using reflect::sanitize::runtime::parse_mode;
using reflect::sanitize::runtime::parse_option_layer;
using reflect::sanitize::runtime::parse_runtime_options;
using reflect::sanitize::runtime::render_active_report_json;
using reflect::sanitize::runtime::reset_runtime;
using reflect::sanitize::runtime::resolve_option_layers;
using reflect::sanitize::runtime::resolve_from_environment;
using reflect::sanitize::runtime::runtime_options;
using reflect::sanitize::runtime::runtime_state;
using reflect::sanitize::runtime::violation_action;
using reflect::sanitize::runtime::site_manifest;
using reflect::sanitize::runtime::site_manifest_valid;
using reflect::sanitize::runtime::fold_site_key;
using reflect::sanitize::runtime::witness_site_key;
using reflect::sanitize::runtime::witness_site_id;
using reflect::sanitize::runtime::violation_action_name;
using reflect::sanitize::runtime::write_active_report_json;
using reflect::sanitize::core::category_name;
using reflect::sanitize::core::category_of;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

namespace {

runtime_options collect_options() {
  runtime_options options = build_default_options();
  options.selected_mode = mode::full;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 16;
  return options;
}

template <typename Result>
const config_error& expect_config_error(const Result& result,
                                        config_error_code expected,
                                        std::string_view what) {
  if (result.has_value()) {
    reflect::test::fail(std::string{what} + " unexpectedly succeeded");
  }
  if (result.error().code_id != expected) {
    reflect::test::fail(std::string{what} + " returned " +
                        std::string{config_error_name(result.error().code_id)});
  }
  return result.error();
}

long process_identifier() noexcept {
#if defined(_WIN32)
  return static_cast<long>(::_getpid());
#else
  return static_cast<long>(::getpid());
#endif
}

std::filesystem::path make_unique_replay_dir(std::string_view prefix) {
  const std::filesystem::path base =
      std::filesystem::temp_directory_path();
  const std::string stem =
      std::string{prefix} + "-" + std::to_string(process_identifier());
  for (std::size_t attempt = 0;; ++attempt) {
    const std::filesystem::path candidate =
        base / (stem + "-" + std::to_string(attempt));
    std::error_code error;
    if (std::filesystem::create_directories(candidate, error)) {
      return candidate;
    }
    if (error) {
      reflect::test::fail("cannot create temporary directory '" +
                          candidate.string() + "': " + error.message());
    }
  }
}

}  // namespace

// @test sanitize.runtime.modes_and_defaults
[[maybe_unused]] static const registrar test_runtime_modes{
    "sanitize.runtime.modes_and_defaults", [] {
      check(parse_mode("fast").value() == mode::fast, "fast mode");
      check(parse_mode("full").value() == mode::full, "full mode");
      check(parse_mode("fuzz").value() == mode::fuzz, "fuzz mode");
      check(parse_mode("ci").value() == mode::ci, "ci mode");
      check(!parse_mode("turbo").has_value(), "unknown mode");
      check_eq(mode_name(mode::fast), std::string_view{"fast"});
      check_eq(mode_name(mode::ci), std::string_view{"ci"});

      const runtime_options fast = default_options(mode::fast);
      check_eq(fast.quarantine_bytes, std::size_t{0});
      const runtime_options full = default_options(mode::full);
      check_eq(full.quarantine_bytes,
               reflect::sanitize::runtime::compiled_default_quarantine_bytes);
      check_eq(full.report_limit,
               reflect::sanitize::runtime::compiled_default_report_limit);
      check(full.exit_on_error, "exit_on_error defaults on");
      check(!full.continue_mode, "continue_mode defaults off");
      check(full.artifact_dir.empty(), "artifact dir defaults empty");

      const auto empty = parse_runtime_options("");
      check(empty.has_value(), "empty options resolve");
      check(empty->selected_mode == build_default_options().selected_mode,
            "empty options use build default mode");

      const auto fast_parsed = parse_runtime_options("mode=fast");
      check(fast_parsed.has_value(), "fast parses");
      check(fast_parsed->selected_mode == mode::fast, "fast selected");
      check_eq(fast_parsed->quarantine_bytes, std::size_t{0});

      const auto explicit_fast =
          parse_runtime_options("mode=fast quarantine_bytes=64");
      check(explicit_fast.has_value(), "explicit fast quarantine");
      check_eq(explicit_fast->quarantine_bytes, std::size_t{64});

      const auto full_parsed = parse_runtime_options(
          "mode=full, quarantine_bytes=4096, report_limit=8, "
          "continue_mode=true, exit_on_error=false, symbolize=true, "
          "flush_each_report=true");
      check(full_parsed.has_value(), "full options parse");
      check(full_parsed->selected_mode == mode::full, "full selected");
      check_eq(full_parsed->quarantine_bytes, std::size_t{4096});
      check_eq(full_parsed->report_limit, std::size_t{8});
      check(full_parsed->continue_mode, "continue mode set");
      check(!full_parsed->exit_on_error, "exit on error cleared");
      check(full_parsed->symbolize, "symbolize set");
      check(full_parsed->flush_each_report, "flush set");

      const auto missing_artifact = parse_runtime_options("mode=fuzz");
      expect_config_error(missing_artifact,
                          config_error_code::artifact_dir_required,
                          "fuzz without artifact dir");
      const auto fuzz_parsed =
          parse_runtime_options("mode=fuzz artifact_dir=/tmp/reports");
      check(fuzz_parsed.has_value(), "fuzz with artifact dir");
      check(fuzz_parsed->selected_mode == mode::fuzz, "fuzz selected");
      check_eq(fuzz_parsed->artifact_dir, std::string{"/tmp/reports"});

      check_eq(config_error_name(config_error_code::unknown_key),
               std::string_view{"unknown_key"});
      check_eq(config_error_name(config_error_code::seed_not_supported),
               std::string_view{"seed_not_supported"});
      check_eq(config_error_name(config_error_code::mode_mismatch),
               std::string_view{"mode_mismatch"});
      check(!full.unsigned_overflow, "unsigned overflow defaults off");
      const auto unsigned_full = parse_runtime_options(
          "mode=full unsigned_overflow=true");
      check(unsigned_full.has_value(), "unsigned overflow in full");
      check(unsigned_full->unsigned_overflow, "unsigned overflow set");
      const auto unsigned_fast = parse_runtime_options(
          "mode=fast unsigned_overflow=true");
      const config_error& unsigned_error =
          expect_config_error(unsigned_fast,
                              config_error_code::mode_mismatch,
                              "unsigned overflow in fast");
      check_eq(unsigned_error.key, std::string{"unsigned_overflow"});
      check(reflect::sanitize::runtime::mode_compatible(mode::fast, mode::fast),
            "fast build accepts fast");
      check(!reflect::sanitize::runtime::mode_compatible(mode::fast,
                                                         mode::full),
            "fast build rejects full");
      check(reflect::sanitize::runtime::mode_compatible(mode::full,
                                                        mode::fast),
            "full build accepts fast");
      check_eq(reflect::sanitize::runtime::reflect_code(
                   config_error_code::unknown_key),
               code::config_unknown_option);
      const auto mapped = reflect::sanitize::runtime::
          config_diagnostic(config_error{config_error_code::seed_not_supported,
                                         "seed", "seed rejected"});
      check(mapped.code_id == code::config_seed_rejected,
            "config diagnostic code");
      check_eq(category_name(category_of(mapped.code_id)),
               std::string_view{"config"});
    }};

// @test sanitize.runtime.option_parsing_errors
[[maybe_unused]] static const registrar test_runtime_option_errors{
    "sanitize.runtime.option_parsing_errors", [] {
      const auto unknown = parse_runtime_options("bogus=1");
      const config_error& unknown_error =
          expect_config_error(unknown, config_error_code::unknown_key,
                              "unknown key");
      check_eq(unknown_error.key, std::string{"bogus"});

      const auto duplicate = parse_runtime_options(
          "report_limit=10,report_limit=20");
      const config_error& duplicate_error =
          expect_config_error(duplicate,
                              config_error_code::duplicate_conflicting_key,
                              "conflicting duplicate");
      check_eq(duplicate_error.key, std::string{"report_limit"});

      const auto same_duplicate =
          parse_runtime_options("report_limit=10,report_limit=10");
      check(same_duplicate.has_value(), "identical duplicate accepted");
      check_eq(same_duplicate->report_limit, std::size_t{10});

      const auto semantic_duplicate =
          parse_runtime_options("exit_on_error=true,exit_on_error=1");
      check(semantic_duplicate.has_value(), "equivalent boolean duplicate");
      check(semantic_duplicate->exit_on_error, "equivalent value kept");

      const auto missing_value = parse_runtime_options("mode=");
      expect_config_error(missing_value, config_error_code::missing_value,
                          "empty value");
      const auto missing_equals = parse_runtime_options("mode");
      const config_error& syntax_error =
          expect_config_error(missing_equals,
                              config_error_code::missing_value,
                              "missing equals");
      check_eq(syntax_error.key, std::string{"mode"});
      const auto empty_key = parse_runtime_options("=value");
      expect_config_error(empty_key, config_error_code::missing_value,
                          "empty key");

      const auto invalid_mode = parse_runtime_options("mode=turbo");
      const config_error& mode_error =
          expect_config_error(invalid_mode,
                              config_error_code::invalid_value,
                              "invalid mode");
      check_eq(mode_error.key, std::string{"mode"});

      const auto negative_size = parse_runtime_options("quarantine_bytes=-1");
      expect_config_error(negative_size, config_error_code::invalid_value,
                          "negative size");
      const auto text_size = parse_runtime_options("quarantine_bytes=abc");
      expect_config_error(text_size, config_error_code::invalid_value,
                          "non numeric size");
      const auto overflow_size = parse_runtime_options(
          "quarantine_bytes=99999999999999999999999999999999");
      expect_config_error(overflow_size, config_error_code::invalid_value,
                          "overflowing size");
      const auto zero_limit = parse_runtime_options("report_limit=0");
      const config_error& limit_error =
          expect_config_error(zero_limit, config_error_code::invalid_value,
                              "zero report limit");
      check_eq(limit_error.key, std::string{"report_limit"});

      const auto invalid_bool = parse_runtime_options("symbolize=yes");
      expect_config_error(invalid_bool, config_error_code::invalid_value,
                          "invalid boolean");

      const auto seed = parse_runtime_options("mode=ci,seed=7");
      const config_error& seed_error =
          expect_config_error(seed, config_error_code::seed_not_supported,
                              "seed rejected");
      check_eq(seed_error.key, std::string{"seed"});

      const auto empty_dir =
          parse_runtime_options("mode=full artifact_dir=");
      expect_config_error(empty_dir, config_error_code::missing_value,
                          "empty artifact dir");
      const auto control_dir =
          parse_runtime_options("artifact_dir=/tmp/\x01" "bad");
      expect_config_error(control_dir, config_error_code::invalid_value,
                          "control byte artifact dir");
    }};

// @test sanitize.runtime.layer_precedence_and_environment
[[maybe_unused]] static const registrar test_runtime_precedence{
    "sanitize.runtime.layer_precedence_and_environment", [] {
      const auto config_layer =
          parse_option_layer("mode=fast quarantine_bytes=100 report_limit=5 "
                             "symbolize=true artifact_dir=/tmp/config");
      check(config_layer.has_value(), "config layer parses");
      const auto env_layer = parse_option_layer(
          "mode=ci quarantine_bytes=200 report_limit=7 flush_each_report=true");
      check(env_layer.has_value(), "env layer parses");
      const auto cli_layer = parse_option_layer("mode=full report_limit=9");
      check(cli_layer.has_value(), "cli layer parses");

      const auto resolved =
          resolve_option_layers(*cli_layer, *env_layer, *config_layer);
      check(resolved.has_value(), "layers resolve");
      check(resolved->selected_mode == mode::full, "cli mode wins");
      check_eq(resolved->quarantine_bytes, std::size_t{200});
      check_eq(resolved->report_limit, std::size_t{9});
      check(resolved->symbolize, "config value for unset key");
      check(resolved->flush_each_report, "env boolean");
      check_eq(resolved->artifact_dir, std::string{"/tmp/config"});

      const auto env_and_config =
          resolve_option_layers(option_layer{}, *env_layer, *config_layer);
      check(env_and_config.has_value(), "env over config resolves");
      check(env_and_config->selected_mode == mode::ci, "env mode wins");
      check_eq(env_and_config->quarantine_bytes, std::size_t{200});
      check_eq(env_and_config->report_limit, std::size_t{7});

      const auto config_only =
          resolve_option_layers(option_layer{}, option_layer{},
                                *config_layer);
      check(config_only.has_value(), "config only resolves");
      check(config_only->selected_mode == mode::fast, "config mode");
      check_eq(config_only->quarantine_bytes, std::size_t{100});
      check_eq(config_only->report_limit, std::size_t{5});

      static_cast<void>(::setenv("REFLECTSAN_TEST_OPTIONS",
                                 "report_limit=11 mode=ci", 1));
      const auto config_ci =
          parse_option_layer("symbolize=true");
      check(config_ci.has_value(), "ci config layer");
      const auto from_env = resolve_from_environment(
          "report_limit=12", *config_ci, "REFLECTSAN_TEST_OPTIONS");
      check(from_env.has_value(), "environment resolves");
      check(from_env->selected_mode == mode::ci, "environment mode");
      check_eq(from_env->report_limit, std::size_t{12});
      check(from_env->symbolize, "config preserved");
      static_cast<void>(::unsetenv("REFLECTSAN_TEST_OPTIONS"));

      static_cast<void>(::setenv("REFLECTSAN_TEST_OPTIONS", "bad key", 1));
      const auto bad_env = resolve_from_environment(
          "", option_layer{}, "REFLECTSAN_TEST_OPTIONS");
      expect_config_error(bad_env, config_error_code::missing_value,
                          "bad environment");
      static_cast<void>(::unsetenv("REFLECTSAN_TEST_OPTIONS"));

      const auto resolved_fast = parse_runtime_options("mode=fast");
      check_eq(resolved_fast->quarantine_bytes, std::size_t{0});
    }};

// @test sanitize.runtime.environment_variable_validation
[[maybe_unused]] static const registrar test_runtime_environment_validation{
    "sanitize.runtime.environment_variable_validation", [] {
      const auto null_variable =
          resolve_from_environment("", option_layer{}, nullptr);
      const config_error& null_error =
          expect_config_error(null_variable, config_error_code::invalid_value,
                              "null environment variable");
      check_eq(null_error.key, std::string{"variable"});
      check_eq(null_error.detail,
               std::string_view{"environment variable name must not be null"});

      const auto empty_variable =
          resolve_from_environment("", option_layer{}, "");
      const config_error& empty_error =
          expect_config_error(empty_variable, config_error_code::invalid_value,
                              "empty environment variable");
      check_eq(empty_error.key, std::string{"variable"});
      check_eq(empty_error.detail,
               std::string_view{"environment variable name must not be empty"});
    }};

// @test sanitize.runtime.long_artifact_dir
[[maybe_unused]] static const registrar test_runtime_long_artifact_dir{
    "sanitize.runtime.long_artifact_dir", [] {
      const std::string dir15 = "/tmp/1234567890";
      const std::string dir16 = "/tmp/12345678901";
      const std::string dir32 = "/tmp/reflectsan-artifacts-long-directory-name";
      check_eq(dir15.size(), std::size_t{15});
      check_eq(dir16.size(), std::size_t{16});

      for (const std::string& dir : {dir15, dir16}) {
        const auto parsed = parse_runtime_options(
            "mode=full artifact_dir=" + dir);
        check(parsed.has_value(), "long artifact dir parses");
        if (parsed) {
          check_eq(parsed->artifact_dir, dir);
        }
      }

      const auto config_layer = parse_option_layer("artifact_dir=" + dir15);
      const auto env_layer = parse_option_layer("artifact_dir=" + dir16);
      const auto cli_layer = parse_option_layer("artifact_dir=" + dir32);
      check(config_layer.has_value(), "config layer with dir15");
      check(env_layer.has_value(), "env layer with dir16");
      check(cli_layer.has_value(), "cli layer with dir32");
      if (config_layer && env_layer && cli_layer) {
        const auto cli_wins =
            resolve_option_layers(*cli_layer, *env_layer, *config_layer);
        check(cli_wins.has_value(), "cli long dir resolves");
        if (cli_wins) {
          check_eq(cli_wins->artifact_dir, dir32);
        }
        const auto env_wins =
            resolve_option_layers(option_layer{}, *env_layer, *config_layer);
        check(env_wins.has_value(), "env long dir resolves");
        if (env_wins) {
          check_eq(env_wins->artifact_dir, dir16);
        }
        const auto config_wins =
            resolve_option_layers(option_layer{}, option_layer{},
                                  *config_layer);
        check(config_wins.has_value(), "config long dir resolves");
        if (config_wins) {
          check_eq(config_wins->artifact_dir, dir15);
        }
      }

      for (const std::string& dir : {dir15, dir16}) {
        const std::string env_text = "mode=full artifact_dir=" + dir;
        static_cast<void>(
            ::setenv("REFLECTSAN_TEST_LONG_OPTIONS", env_text.c_str(), 1));
        const auto from_env = resolve_from_environment(
            "", option_layer{}, "REFLECTSAN_TEST_LONG_OPTIONS");
        check(from_env.has_value(), "long artifact dir from environment");
        if (from_env) {
          check_eq(from_env->artifact_dir, dir);
        }
        static_cast<void>(::unsetenv("REFLECTSAN_TEST_LONG_OPTIONS"));
      }
    }};

// @test sanitize.runtime.site_id_contract
[[maybe_unused]] static const registrar test_runtime_site_ids{
    "sanitize.runtime.site_id_contract", [] {
      constexpr std::uint32_t expected = 2135981310U;
      constexpr std::uint32_t actual =
          witness_site_id("src/example.cppm", 42, 7, "ns::function", "dom", 3);
      static_assert(actual == expected, "site id hash contract changed");
      check_eq(actual, expected);
      check_eq(witness_site_id("src/example.cppm", 42, 7, "ns::function",
                               "dom", 3),
               expected);
      const std::uint64_t key = witness_site_key(
          "src/example.cppm", 42, 7, "ns::function", "dom", 3);
      check_eq(fold_site_key(key), expected);
      check(key != static_cast<std::uint64_t>(expected),
            "64-bit key differs from folded id");
      const std::uint32_t base =
          witness_site_id("src/example.cppm", 42, 7, "ns::function", "dom");
      const std::uint32_t next_ordinal =
          witness_site_id("src/example.cppm", 42, 7, "ns::function", "dom", 4);
      const std::uint32_t next_line =
          witness_site_id("src/example.cppm", 43, 7, "ns::function", "dom");
      const std::uint32_t next_class =
          witness_site_id("src/example.cppm", 42, 7, "ns::function", "tape");
      check(base != next_ordinal, "ordinal participates");
      check(base != next_line, "line participates");
      check(base != next_class, "check class participates");
      check_eq(reflect::sanitize::runtime::site_engine_builder_finish,
               witness_site_id("src/engine/engine.cppm", 1606, 1,
                               "reflect::engine::builder::finish", "dom", 0));
      check_eq(reflect::sanitize::runtime::site_serializer_stringify,
               witness_site_id("src/formats/json/serializer.cppm", 1730, 1,
                               "reflect::json::stringify", "dom", 0));
      check_eq(reflect::sanitize::runtime::site_parser_run,
               witness_site_id("src/formats/json/parser.cppm", 175, 1,
                               "reflect::json::parser::detail::parser::run",
                               "parser", 0));
      const auto location =
          reflect::sanitize::runtime::site_location_for(
              reflect::sanitize::runtime::site_parser_run);
      check_eq(location.file, std::string_view{"src/formats/json/parser.cppm"});
      check_eq(location.line, std::uint32_t{175});
      check_eq(reflect::sanitize::runtime::site_scanner_tape_build,
               witness_site_id("src/formats/json/scanner.cppm", 2123, 1,
                               "reflect::json::scanner::structural_index::build",
                               "tape", 0));
    }};

// @test sanitize.runtime.site_manifest
[[maybe_unused]] static const registrar test_runtime_site_manifest{
    "sanitize.runtime.site_manifest", [] {
      check(site_manifest_valid(), "static site manifest is valid");
      const auto sites = site_manifest();
      check_eq(sites.size(), std::size_t{25});
      for (std::size_t index = 0; index < sites.size(); ++index) {
        const auto& site = sites[index];
        check(!site.file.empty(), "descriptor has a file");
        check_eq(site.column, std::uint32_t{1});
        check(!site.check_class.empty(), "descriptor has a check class");
        check_eq(site.proof_status, std::string_view{"checked"});
        check(site.proof_rule.empty(), "witness sites have no proof rule");
        check_eq(site.witness_class, std::string_view{"reflect_witness"});
        check_eq(site.site_id,
                 witness_site_id(site.file, site.line, site.column,
                                 site.function, site.check_class));
        check_eq(site.site_key,
                 witness_site_key(site.file, site.line, site.column,
                                  site.function, site.check_class));
        if (index > 0U) {
          check(sites[index - 1U].site_id < site.site_id,
                "manifest ids are strictly sorted");
          check(sites[index - 1U].site_key != site.site_key,
                "manifest keys are unique");
        }
      }
      const bool found_builder = std::any_of(
          sites.begin(), sites.end(), [](const auto& site) {
            return site.site_id ==
                       reflect::sanitize::runtime::site_engine_builder_finish &&
                   site.file == "src/engine/engine.cppm" &&
                   site.function == "reflect::engine::builder::finish" &&
                   site.check_class == "dom" &&
                   site.witness_class == "reflect_witness";
          });
      check(found_builder, "manifest contains builder finish site");
      const bool found_patch = std::any_of(
          sites.begin(), sites.end(), [](const auto& site) {
            return site.site_id ==
                       reflect::sanitize::runtime::site_patch_copy_node &&
                   site.check_class == "patch-node";
          });
      check(found_patch, "manifest contains patch copy node site");
      const bool found_array_mark = std::any_of(
          sites.begin(), sites.end(), [](const auto& site) {
            return site.site_id ==
                       reflect::sanitize::runtime::
                           site_engine_builder_make_array_since &&
                   site.function == "reflect::engine::builder::make_array_since" &&
                   site.check_class == "builder-mark" &&
                   site.line == 1440;
          });
      check(found_array_mark, "manifest contains builder array mark site");
      const bool found_object_mark = std::any_of(
          sites.begin(), sites.end(), [](const auto& site) {
            return site.site_id ==
                       reflect::sanitize::runtime::
                           site_engine_builder_make_object_since &&
                   site.function ==
                       "reflect::engine::builder::make_object_since" &&
                   site.check_class == "builder-mark" &&
                   site.line == 1482;
          });
      check(found_object_mark, "manifest contains builder object mark site");
      const auto location = reflect::sanitize::runtime::site_location_for(
          reflect::sanitize::runtime::site_serializer_stringify);
      check_eq(location.file,
               std::string_view{"src/formats/json/serializer.cppm"});
      check_eq(location.line, std::uint32_t{1730});
    }};

// @test sanitize.runtime.report_collection_and_exit_policy
[[maybe_unused]] static const registrar test_runtime_report{
    "sanitize.runtime.report_collection_and_exit_policy", [] {
      reset_runtime(collect_options());
      runtime_state& state = active_runtime();
      check_eq(state.checks_checked, std::uint64_t{0});
      check_eq(state.exit_code(), 0);

      check_text_range_witness(16, 17, 0, 7);
      check_eq(state.checks_checked, std::uint64_t{1});
      check(state.violation_seen, "violation recorded");
      check_eq(state.violations_seen, std::uint64_t{1});
      check_eq(state.report.entries().size(), std::size_t{1});
      check_eq(state.report.entries()[0].site_id, std::uint32_t{7});
      check_eq(state.thread_id, std::uint32_t{0});
      check_eq(state.report.entries()[0].thread_id, std::uint32_t{0});
      check(state.report.entries()[0].error.code_id ==
                code::text_offset_out_of_range,
            "first violation code");
      check_eq(state.exit_code(), 2);

      check_text_range_witness(16, 17, 0, 7);
      check_eq(state.violations_seen, std::uint64_t{2});
      check_eq(state.report.entries().size(), std::size_t{1});
      check_eq(state.report.dropped_count(), std::size_t{1});

      state.record(9, diagnostic{code::tape_empty, no_value, no_value,
                                 no_value, no_value, "tape is empty"});
      check_eq(state.report.entries().size(), std::size_t{2});
      const std::string first = render_active_report_json(128);
      check_eq(
          first,
          std::string{
              "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
              "\"input_size\":128,\"error_count\":2,\"dropped_count\":1,"
              "\"errors\":["
              "{\"sequence\":0,\"thread_id\":0,\"site_id\":7,"
              "\"category\":\"reflect\",\"code\":1000,"
              "\"name\":\"text_offset_out_of_range\","
              "\"index\":null,\"offset\":17,\"length\":0,\"limit\":16,"
              "\"file\":null,\"line\":null,\"column\":null,"
              "\"function\":null,\"path\":null,"
              "\"detail\":\"text offset exceeds arena size\","
              "\"provenance\":null},"
              "{\"sequence\":1,\"thread_id\":0,\"site_id\":9,"
              "\"category\":\"reflect\",\"code\":1010,"
              "\"name\":\"tape_empty\","
              "\"index\":null,\"offset\":null,\"length\":null,"
              "\"limit\":null,\"file\":null,\"line\":null,"
              "\"column\":null,\"function\":null,\"path\":null,"
              "\"detail\":\"tape is empty\",\"provenance\":null}]}\n"});
      check_eq(render_active_report_json(128), first);

      reset_runtime(collect_options());
      check_text_range_witness(16, 7, 9, 7);
      check(!state.violation_seen, "valid witness stays clean");
      check_eq(state.exit_code(), 0);
      check_eq(state.report.entries().size(), std::size_t{0});

      runtime_options fatal = collect_options();
      fatal.continue_mode = false;
      fatal.exit_on_error = true;
      runtime_state full_state{fatal};
      check(full_state.policy() == violation_action::abort_process,
            "full fatal policy aborts");
      fatal.selected_mode = mode::ci;
      runtime_state ci_state{fatal};
      check(ci_state.policy() == violation_action::exit_two,
            "ci fatal policy exits 2");
      fatal.selected_mode = mode::full;
      fatal.continue_mode = true;
      runtime_state continue_state{fatal};
      check(continue_state.policy() == violation_action::record_only,
            "continue mode collects reflect witnesses");
      check(continue_state.policy(code::dom_child_index_out_of_range) ==
                violation_action::record_only,
            "reflect witness collected in continue mode");
      check(continue_state.policy(static_cast<code>(2000)) ==
                violation_action::abort_process,
            "address violation stays fatal in continue mode");
      check(continue_state.policy(static_cast<code>(3000)) ==
                violation_action::abort_process,
            "temporal violation stays fatal in continue mode");
      check(continue_state.policy(static_cast<code>(4000)) ==
                violation_action::abort_process,
            "arithmetic violation stays fatal in continue mode");
      check(continue_state.policy(static_cast<code>(5000)) ==
                violation_action::abort_process,
            "type violation stays fatal in continue mode");
      check(continue_state.policy(code::config_unknown_option) ==
                violation_action::exit_three,
            "config failure exits 3");
      fatal.continue_mode = false;
      fatal.exit_on_error = false;
      runtime_state report_state{fatal};
      check(report_state.policy() == violation_action::record_only,
            "exit_on_error false collects reflect witnesses");
      check(report_state.policy(static_cast<code>(2000)) ==
                violation_action::abort_process,
            "address violation ignores exit_on_error false");
      fatal.selected_mode = mode::ci;
      runtime_state ci_fatal{fatal};
      check(ci_fatal.policy(static_cast<code>(2000)) ==
                violation_action::exit_two,
            "ci exits 2 for fatal category");
      check_eq(violation_action_name(violation_action::exit_three),
               std::string_view{"exit_three"});
      check_eq(reflect::sanitize::core::code_name(code::config_unknown_option),
               std::string_view{"config_unknown_option"});

      reset_runtime(build_default_options());
    }};

// @test sanitize.runtime.replay_artifact_deterministic
[[maybe_unused]] static const registrar test_runtime_replay_artifact{
    "sanitize.runtime.replay_artifact_deterministic", [] {
      check_eq(reflect::sanitize::core::sha256_hex(""),
               std::string_view{
                   "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b"
                   "7852b855"});
      check_eq(reflect::sanitize::core::sha256_hex("abc"),
               std::string_view{
                   "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff6"
                   "1f20015ad"});

      const std::filesystem::path root =
          make_unique_replay_dir("reflectsan-replay-artifact-test");
      std::error_code cleanup_error;
      check(std::filesystem::is_directory(root),
            "temporary artifact root created");

      runtime_options options = collect_options();
      options.selected_mode = mode::fuzz;
      options.artifact_dir = root.string();
      reset_runtime(options);
      check_text_range_witness(
          16, 17, 0, reflect::sanitize::runtime::site_engine_builder_finish);
      const auto& state = active_runtime();
      check_eq(state.report.entries().size(), std::size_t{1});
      const std::string_view input{"{\"bad\":1}"};

      const auto first =
          reflect::sanitize::runtime::write_replay_artifact(
              options, state.report, input, input.size());
      check(first.ok(), "first artifact written");
      check_eq(first.sha256.size(), std::size_t{64});
      check_eq(reflect::sanitize::runtime::replay_sha256(options, input),
               first.sha256);
      const std::filesystem::path directory = root / first.sha256;
      check_eq(first.directory, directory.string());
      check(std::filesystem::exists(directory / "input.bin"),
            "input artifact exists");
      check(std::filesystem::exists(directory / "report.json"),
            "report artifact exists");
      check(std::filesystem::exists(directory / "meta.json"),
            "meta artifact exists");
      check(std::filesystem::exists(directory / "command.txt"),
            "command artifact exists");

      const auto read = [](const std::filesystem::path& path) {
        std::ifstream stream{path, std::ios::binary};
        return std::string{std::istreambuf_iterator<char>{stream},
                           std::istreambuf_iterator<char>{}};
      };
      const std::string input_bytes = read(directory / "input.bin");
      const std::string report_bytes = read(directory / "report.json");
      const std::string meta_bytes = read(directory / "meta.json");
      const std::string command_bytes = read(directory / "command.txt");
      check_eq(input_bytes, std::string{input});
      check_eq(report_bytes,
               reflect::sanitize::core::render_report_json(
                   state.report, "fuzz", input.size()));
      check(meta_bytes.find("\"schema\":\"reflectsan.replay.v1\"") !=
                std::string::npos,
            "meta schema");
      check(meta_bytes.find("\"tool_version\":\"0.1.0\"") !=
                std::string::npos,
            "meta tool version");
      check_eq(reflect::sanitize::runtime::abi_version, std::uint32_t{2});
      check(meta_bytes.find("\"abi_version\":2") != std::string::npos,
            "meta abi version");
      check(meta_bytes.find("\"mode\":\"fuzz\"") != std::string::npos,
            "meta mode");
      check(meta_bytes.find("mode=fuzz;") != std::string::npos,
            "meta canonical options");
      check(meta_bytes.find("\"input_size\":9") != std::string::npos,
            "meta input size");
      check(meta_bytes.find(first.sha256) != std::string::npos,
            "meta sha256");
      check(meta_bytes.find("\"name\":\"text_offset_out_of_range\"") !=
                std::string::npos,
            "meta first error");
      check(meta_bytes.find(root.string()) == std::string::npos,
            "meta excludes artifact directory path");
      check(command_bytes.find("reflectsan replay --mode fuzz") == 0U,
            "command text starts with replay command");
      check(command_bytes.find("mode=fuzz;") != std::string::npos,
            "command carries canonical options");

      const auto second =
          reflect::sanitize::runtime::write_replay_artifact(
              options, state.report, input, input.size());
      check_eq(second.sha256, first.sha256);
      check_eq(read(directory / "input.bin"), input_bytes);
      check_eq(read(directory / "report.json"), report_bytes);
      check_eq(read(directory / "meta.json"), meta_bytes);
      check_eq(read(directory / "command.txt"), command_bytes);

      runtime_options moved = options;
      moved.artifact_dir = (root / "other").string();
      check_eq(reflect::sanitize::runtime::replay_sha256(moved, input),
               first.sha256);
      moved.report_limit = options.report_limit + 1U;
      check(reflect::sanitize::runtime::replay_sha256(moved, input) !=
                first.sha256,
            "report limit participates in replay hash");

      reset_runtime(build_default_options());
      std::filesystem::remove_all(root, cleanup_error);
    }};

// @test sanitize.runtime.replay_artifact_failure_cleanup
[[maybe_unused]] static const registrar test_runtime_replay_artifact_failure_cleanup{
    "sanitize.runtime.replay_artifact_failure_cleanup", [] {
      const std::filesystem::path root =
          make_unique_replay_dir("reflectsan-replay-failure-test");
      runtime_options options = collect_options();
      options.selected_mode = mode::fuzz;
      reset_runtime(options);
      check_text_range_witness(
          16, 17, 0, reflect::sanitize::runtime::site_engine_builder_finish);
      const auto& state = active_runtime();
      const std::string_view input{"{\"bad\":1}"};
      const std::string sha =
          reflect::sanitize::runtime::replay_sha256(options, input);
      const auto entry_count = [](const std::filesystem::path& directory) {
        std::error_code error;
        std::size_t count = 0;
        for (const auto& entry :
             std::filesystem::directory_iterator{directory, error}) {
          static_cast<void>(entry);
          ++count;
        }
        return error ? static_cast<std::size_t>(-1) : count;
      };
      const char* const artifact_files[] = {
          "input.bin", "report.json", "meta.json", "command.txt"};
      for (const char* blocked_name : artifact_files) {
        const std::filesystem::path case_root = root / blocked_name;
        const std::filesystem::path directory = case_root / sha;
        const std::filesystem::path blocker = directory / blocked_name;
        std::error_code directory_error;
        check(std::filesystem::create_directories(blocker, directory_error) &&
                  !directory_error,
              "blocked artifact path directory created");
        runtime_options case_options = options;
        case_options.artifact_dir = case_root.string();
        const auto artifact =
            reflect::sanitize::runtime::write_replay_artifact(
                case_options, state.report, input, input.size());
        check(!artifact.ok(), "blocked artifact write fails");
        check(artifact.sha256.empty(), "failed artifact sha cleared");
        check(artifact.directory.empty(), "failed artifact directory cleared");
        check(std::filesystem::is_directory(blocker),
              "blocked artifact entry remains a directory");
        check_eq(entry_count(directory), std::size_t{1});
        check_eq(entry_count(case_root), std::size_t{1});
      }
      reset_runtime(build_default_options());
      std::error_code cleanup_error;
      std::filesystem::remove_all(root, cleanup_error);
    }};

// @test sanitize.runtime.fatal_report_stream_matches_renderer
[[maybe_unused]] static const registrar test_runtime_fatal_stream{
    "sanitize.runtime.fatal_report_stream_matches_renderer", [] {
      reset_runtime(collect_options());
      const diagnostic error{code::parser_pos_out_of_bounds, 1, 2, 3, 4,
                             "streamed \"detail\""};
      static_cast<void>(active_runtime().record(23, error));
      const std::string expected = render_active_report_json(31);

      std::FILE* file = std::tmpfile();
      check(file != nullptr, "temporary report stream");
      if (file == nullptr) {
        return;
      }
      const bool written = write_active_report_json(file, 31);
      check(written, "fatal report stream writes");
      check(std::fflush(file) == 0, "fatal report stream flush");
      std::rewind(file);
      std::string actual;
      char chunk[64];
      for (;;) {
        const std::size_t read =
            std::fread(chunk, 1, sizeof(chunk), file);
        if (read == 0U) {
          break;
        }
        actual.append(chunk, read);
      }
      check(std::fclose(file) == 0, "temporary report stream close");
      check_eq(actual, expected);
      reset_runtime(build_default_options());
    }};
