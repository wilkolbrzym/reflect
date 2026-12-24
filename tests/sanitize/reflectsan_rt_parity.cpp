#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "reflectsan_rt.h"

import reflect.sanitize.core;
import reflect.sanitize.runtime;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

std::string_view view(const char* text) {
  return text == nullptr ? std::string_view{} : std::string_view{text};
}

const char* const mode_names[] = {"fast", "full", "fuzz", "ci", "turbo", ""};

void test_metadata() {
  using namespace reflect::sanitize::runtime;
  check(reflectsan_rt_abi_version() == abi_version, "abi version");
  check(std::string_view{reflectsan_rt_tool_version()} == tool_version,
        "tool version");
  check(std::string_view{reflectsan_rt_report_schema()} == "reflectsan.report.v1",
        "report schema");
  check(std::string_view{reflectsan_rt_replay_schema()} == replay_schema,
        "replay schema");
  for (const char* text : mode_names) {
    const auto module_mode = parse_mode(text);
    reflectsan_rt_mode abi_mode = REFLECTSAN_RT_MODE_FAST;
    const int parsed = reflectsan_rt_parse_mode(text, &abi_mode);
    check(module_mode.has_value() == (parsed != 0), "parse mode result");
    if (module_mode.has_value() && parsed != 0) {
      check(std::string_view{reflectsan_rt_mode_name(abi_mode)} ==
                mode_name(*module_mode),
            "mode name");
      check(static_cast<int>(*module_mode) ==
                static_cast<int>(abi_mode),
            "mode value");
    }
  }
  for (int left = 0; left < 4; ++left) {
    for (int right = 0; right < 4; ++right) {
      const auto compiled = static_cast<mode>(left);
      const auto selected = static_cast<mode>(right);
      check(mode_compatible(compiled, selected) ==
                (reflectsan_rt_mode_compatible(
                     static_cast<reflectsan_rt_mode>(left),
                     static_cast<reflectsan_rt_mode>(right)) != 0),
            "mode compatibility");
    }
  }
  check(reflectsan_rt_compiled_default_mode() ==
            static_cast<int>(build_default_mode()),
        "compiled default mode");
  check(reflectsan_rt_compiled_default_quarantine_bytes() ==
            compiled_default_quarantine_bytes,
        "compiled default quarantine");
  check(reflectsan_rt_compiled_default_report_limit() ==
            compiled_default_report_limit,
        "compiled default report limit");
}

void test_sites() {
  using namespace reflect::sanitize::runtime;
  const auto module_sites = site_manifest();
  check(site_manifest_valid(), "module manifest valid");
  check(reflectsan_rt_site_manifest_valid() != 0, "abi manifest valid");
  check(reflectsan_rt_site_manifest_count() == module_sites.size(),
        "manifest count");
  const reflectsan_rt_site_descriptor* abi_sites =
      reflectsan_rt_site_manifest();
  check(abi_sites != nullptr, "abi manifest pointer");
  for (std::size_t index = 0; index < module_sites.size(); ++index) {
    const auto& module_site = module_sites[index];
    const auto& abi_site = abi_sites[index];
    check(module_site.site_id == abi_site.site_id, "site id");
    check(module_site.site_key == abi_site.site_key, "site key");
    check(module_site.file == view(abi_site.file), "site file");
    check(module_site.line == abi_site.line, "site line");
    check(module_site.column == abi_site.column, "site column");
    check(module_site.function == view(abi_site.function), "site function");
    check(module_site.check_class == view(abi_site.check_class),
          "site check class");
    check(module_site.proof_status == view(abi_site.proof_status),
          "site proof status");
    check(module_site.proof_rule == view(abi_site.proof_rule),
          "site proof rule");
    check(module_site.witness_class == view(abi_site.witness_class),
          "site witness class");
    for (std::uint32_t ordinal = 0; ordinal < 3; ++ordinal) {
      const std::string file{module_site.file};
      const std::string function{module_site.function};
      const std::string check_class{module_site.check_class};
      check(witness_site_key(file, module_site.line, module_site.column,
                             function, check_class, ordinal) ==
                reflectsan_rt_site_key(file.c_str(), module_site.line,
                                       module_site.column,
                                       function.c_str(), check_class.c_str(),
                                       ordinal),
            "site key parity");
      check(witness_site_id(file, module_site.line, module_site.column,
                            function, check_class, ordinal) ==
                reflectsan_rt_site_id(file.c_str(), module_site.line,
                                      module_site.column, function.c_str(),
                                      check_class.c_str(), ordinal),
            "site id parity");
    }
    const reflectsan_rt_site_descriptor* found =
        reflectsan_rt_site_find(module_site.site_id);
    check(found != nullptr && found->site_key == module_site.site_key,
          "site find");
  }
}

void test_options() {
  using namespace reflect::sanitize::runtime;
  for (int mode_value = 0; mode_value < 4; ++mode_value) {
    const auto selected = static_cast<mode>(mode_value);
    const runtime_options module_options = default_options(selected);
    reflectsan_rt_options abi_options;
    check(reflectsan_rt_options_defaults(
              static_cast<reflectsan_rt_mode>(mode_value),
              &abi_options) == 1,
          "defaults success");
    check(static_cast<int>(module_options.selected_mode) ==
              abi_options.mode,
          "defaults mode");
    check(module_options.quarantine_bytes ==
              abi_options.quarantine_bytes,
          "defaults quarantine");
    check(module_options.report_limit == abi_options.report_limit,
          "defaults report limit");
    check(module_options.exit_on_error == (abi_options.exit_on_error != 0),
          "defaults exit on error");
  }

  const std::vector<std::string> cases = {
      "",
      "mode=full",
      "mode=fast",
      "mode=fuzz",
      "mode=fuzz artifact_dir=/tmp/reports",
      "mode=ci",
      "mode=full, quarantine_bytes=4096, report_limit=8, "
      "continue_mode=true, exit_on_error=false, symbolize=true, "
      "flush_each_report=true",
      "mode=full unsigned_overflow=true",
      "mode=fast unsigned_overflow=true",
      "mode=full artifact_dir=/tmp/a artifact_dir=/tmp/a",
      "mode=full artifact_dir=/tmp/a artifact_dir=/tmp/b",
      "mode=full mode=fast",
      "seed=1",
      "turbo=1",
      "mode=fast mode=fast",
      "continue_mode=maybe",
      "continue_mode=1",
      "exit_on_error=0",
      "report_limit=0",
      "report_limit=",
      "quarantine_bytes=abc",
      "quarantine_bytes=99999999999999999999",
      "mode",
      "=full",
      "mode=full artifact_dir=/tmp/a\001b",
      "mode=full artifact_dir=",
      "unsigned_overflow=true",
      "mode=full report_limit=1",
  };
  for (const std::string& text : cases) {
    const auto module_result = parse_runtime_options(text);
    reflectsan_rt_options abi_options;
    reflectsan_rt_option_error abi_error;
    const int abi_ok =
        reflectsan_rt_parse_options(text.c_str(), &abi_options, &abi_error);
    check(module_result.has_value() == (abi_ok != 0),
          "option parse result");
    if (module_result.has_value() && abi_ok != 0) {
      const runtime_options& expected = *module_result;
      check(static_cast<int>(expected.selected_mode) ==
                abi_options.mode,
            "option mode");
      check(expected.quarantine_bytes == abi_options.quarantine_bytes,
            "option quarantine");
      check(expected.report_limit == abi_options.report_limit,
            "option report limit");
      check(expected.continue_mode == (abi_options.continue_mode != 0),
            "option continue mode");
      check(expected.exit_on_error == (abi_options.exit_on_error != 0),
            "option exit on error");
      check(expected.symbolize == (abi_options.symbolize != 0),
            "option symbolize");
      check(expected.flush_each_report ==
                (abi_options.flush_each_report != 0),
            "option flush");
      check(expected.unsigned_overflow ==
                (abi_options.unsigned_overflow != 0),
            "option unsigned overflow");
      check(expected.artifact_dir ==
                std::string{abi_options.artifact_dir},
            "option artifact dir");
    } else if (!module_result.has_value() && abi_ok == 0) {
      const config_error& expected = module_result.error();
      check(static_cast<int>(expected.code_id) == abi_error.code,
            "option error code");
      check(expected.key == std::string{abi_error.key},
            "option error key");
      check(expected.detail == std::string{abi_error.detail},
            "option error detail");
    }
  }
}

}  // namespace

int main() {
  test_metadata();
  test_sites();
  test_options();
  if (failures != 0) {
    std::fprintf(stderr, "%d ABI parity check(s) failed\n", failures);
    return 1;
  }
  std::printf("reflectsan_rt ABI parity checks passed\n");
  return 0;
}
