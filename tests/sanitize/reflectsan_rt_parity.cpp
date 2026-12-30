#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "reflectsan_rt.h"

import reflect.sanitize.core;
import reflect.sanitize.runtime;
import reflect.sanitize.shadow;

namespace {

#if defined(REFLECTSAN_TEST_WRAP_NEW)
constexpr std::size_t parity_fail_none = static_cast<std::size_t>(-1);
thread_local std::size_t parity_fail_allocation = parity_fail_none;
thread_local std::size_t parity_allocation_count = 0U;
#endif

namespace core = reflect::sanitize::core;

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

long process_identifier() noexcept {
#if defined(_WIN32)
  return static_cast<long>(::_getpid());
#else
  return static_cast<long>(::getpid());
#endif
}

std::filesystem::path make_unique_replay_root(std::string_view prefix) {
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
      std::fprintf(stderr, "FAIL: cannot create temporary directory '%s': %s\n",
                   candidate.string().c_str(), error.message().c_str());
      ++failures;
      return {};
    }
  }
}

std::string_view view(const char* text) {
  return text == nullptr ? std::string_view{} : std::string_view{text};
}

const char* const mode_names[] = {"fast", "full", "fuzz", "ci", "turbo", ""};

static_assert(REFLECTSAN_RT_ABI_VERSION == 2U,
              "C ABI version must be 2");

int abi_version_compatible(std::uint32_t expected_version,
                           std::uint32_t actual_version) {
  return expected_version == actual_version;
}

void test_metadata() {
  using namespace reflect::sanitize::runtime;
  check(REFLECTSAN_RT_ABI_VERSION == 2U, "abi macro value");
  check(reflectsan_rt_abi_version() == REFLECTSAN_RT_ABI_VERSION,
        "abi header/runtime parity");
  check(reflectsan_rt_abi_version() == 2U, "abi runtime value");
  check(abi_version == 2U, "module abi version value");
  check(reflectsan_rt_abi_version() == abi_version, "abi version");
  check(abi_version_compatible(REFLECTSAN_RT_ABI_VERSION,
                               reflectsan_rt_abi_version()) == 1,
        "abi version check accepts current");
  check(abi_version_compatible(1U, reflectsan_rt_abi_version()) == 0,
        "abi version check rejects legacy");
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

using shadow_runtime_default =
    reflect::sanitize::shadow::shadow_runtime<>;
using shadow_record = reflect::sanitize::shadow::allocation_record;
using shadow_diagnostic = reflect::sanitize::core::diagnostic;

void compare_shadow_record(const char* what, const shadow_record& expected,
                           const reflectsan_rt_allocation_record& actual) {
  check(expected.id == actual.id, what);
  check(expected.base == actual.base, what);
  check(expected.size == actual.size, what);
  check(static_cast<int>(expected.region) ==
            static_cast<int>(actual.region),
        what);
  check(static_cast<int>(expected.state) == static_cast<int>(actual.state),
        what);
  check(expected.generation == actual.generation, what);
  check(expected.allocator_tag == actual.allocator_tag, what);
  check(expected.alloc_site_id == actual.alloc_site_id, what);
  check(expected.free_site_id == actual.free_site_id, what);
  check(expected.scope_id == actual.scope_id, what);
  check(expected.frame_id == actual.frame_id, what);
  check(expected.arena_id == actual.arena_id, what);
  check(expected.arena_epoch == actual.arena_epoch, what);
  check(expected.provenance == actual.provenance, what);
}

void compare_shadow_diag(const char* what,
                         const shadow_diagnostic& expected,
                         const reflectsan_rt_diagnostic& actual) {
  check(static_cast<unsigned int>(expected.code_id) ==
            static_cast<unsigned int>(actual.code),
        what);
  check(expected.index == actual.index, what);
  check(expected.offset == actual.offset, what);
  check(expected.length == actual.length, what);
  check(expected.limit == actual.limit, what);
  check(expected.detail == std::string_view{actual.detail}, what);
}

void compare_shadow_state(const char* what,
                          const shadow_runtime_default& module,
                          const reflectsan_rt_shadow_state& abi) {
  check(module.window_base() == abi.window_base, what);
  check(module.quarantine_limit_bytes() == abi.quarantine_capacity_bytes,
        what);
  check(module.quarantine_bytes() == abi.quarantine_used_bytes, what);
  check(module.quarantine_count() == abi.quarantine_count, what);
  check(module.record_count() == abi.record_count, what);
  check(module.provenance_count() == abi.provenance_count, what);
  const auto module_records = module.records();
  check(module_records.size() == abi.record_count, what);
  for (std::size_t index = 0;
       index < module_records.size() && index < abi.record_count; ++index) {
    compare_shadow_record(what, module_records[index], abi.records[index]);
  }
  const auto module_nodes = module.provenance_nodes();
  check(module_nodes.size() == abi.provenance_count, what);
  for (std::size_t index = 0;
       index < module_nodes.size() && index < abi.provenance_count; ++index) {
    check(static_cast<int>(module_nodes[index].kind) ==
              static_cast<int>(abi.provenance[index].kind),
          what);
    check(module_nodes[index].site_id == abi.provenance[index].site_id,
          what);
    check(module_nodes[index].parent == abi.provenance[index].parent, what);
    check(module_nodes[index].depth == abi.provenance[index].depth, what);
  }
  check(shadow_runtime_default::shadow_cell_count ==
            REFLECTSAN_RT_SHADOW_WINDOW_BYTES /
                REFLECTSAN_RT_SHADOW_ALIGN_GRANULE,
        what);
  for (std::size_t index = 0;
       index < shadow_runtime_default::shadow_cell_count; ++index) {
    const auto expected = module.shadow_value(
        module.window_base() + static_cast<std::uintptr_t>(index) * 8U);
    check(expected.has_value(), what);
    if (expected.has_value()) {
      check(*expected == abi.shadow[index], what);
    }
  }
}

struct shadow_parity_env {
  shadow_runtime_default module;
  reflectsan_rt_shadow_state abi{};

  explicit shadow_parity_env(std::size_t quarantine_bytes = 16U,
                             std::uintptr_t window_base = 0x1000U)
      : module(quarantine_bytes, window_base) {
    check(reflectsan_rt_shadow_init(&abi, quarantine_bytes, window_base) == 1,
          "shadow init");
  }

  void compare(const char* what) {
    compare_shadow_state(what, module, abi);
  }

  void compare_value(const char* what, std::uintptr_t address) {
    const auto expected = module.shadow_value(address);
    uint8_t actual = 0U;
    const int ok = reflectsan_rt_shadow_value(&abi, address, &actual);
    check(expected.has_value() == (ok != 0), what);
    if (expected.has_value() && ok != 0) {
      check(*expected == actual, what);
    }
  }

  bool append_provenance(const char* what,
                         reflect::sanitize::shadow::provenance_kind kind,
                         std::uint32_t site_id, std::int32_t parent,
                         std::int32_t* out_node) {
    const auto expected = module.append_provenance(kind, site_id, parent);
    std::int32_t actual_node = -1;
    reflectsan_rt_diagnostic diag;
    const int ok = reflectsan_rt_shadow_append_provenance(
        &abi,
        static_cast<reflectsan_rt_provenance_kind>(
            static_cast<int>(kind)),
        site_id, parent, &actual_node, &diag);
    check(expected.has_value() == (ok != 0), what);
    if (out_node != nullptr) {
      *out_node = actual_node;
    }
    if (expected.has_value() && ok != 0) {
      check(*expected == actual_node, what);
    } else if (!expected.has_value() && ok == 0) {
      compare_shadow_diag(what, expected.error(), diag);
    }
    compare(what);
    return expected.has_value();
  }

  const shadow_record* allocate(
      const char* what, std::uintptr_t base, std::size_t size,
      reflect::sanitize::shadow::region_kind region, std::uint32_t tag,
      std::uint32_t site, std::int32_t provenance = -1,
      std::uint32_t scope = 0U, std::uint32_t frame = 0U,
      std::uint32_t arena = 0U, std::uint64_t epoch = 0U) {
    const auto expected = module.allocate(base, size, region, tag, site,
                                          provenance, scope, frame, arena,
                                          epoch);
    reflectsan_rt_diagnostic diag;
    const auto* actual = reflectsan_rt_shadow_allocate(
        &abi, base, size,
        static_cast<reflectsan_rt_region_kind>(
            static_cast<int>(region)),
        tag, site, provenance, scope, frame, arena, epoch, &diag);
    check(expected.has_value() == (actual != nullptr), what);
    if (expected.has_value() && actual != nullptr) {
      compare_shadow_record(what, *expected.value(), *actual);
    } else if (!expected.has_value() && actual == nullptr) {
      compare_shadow_diag(what, expected.error(), diag);
    }
    compare(what);
    return expected.has_value() ? expected.value() : nullptr;
  }

  const shadow_record* free_block(const char* what, std::uintptr_t base,
                                  std::uint32_t tag,
                                  std::uint32_t site) {
    const auto expected = module.free_block(base, tag, site);
    reflectsan_rt_diagnostic diag;
    const auto* actual = reflectsan_rt_shadow_free(
        &abi, base, tag, site, &diag);
    check(expected.has_value() == (actual != nullptr), what);
    if (expected.has_value() && actual != nullptr) {
      compare_shadow_record(what, *expected.value(), *actual);
    } else if (!expected.has_value() && actual == nullptr) {
      compare_shadow_diag(what, expected.error(), diag);
    }
    compare(what);
    return expected.has_value() ? expected.value() : nullptr;
  }

  std::size_t leave_scope(const char* what, std::uint32_t scope_id) {
    const auto expected = module.leave_scope(scope_id);
    std::size_t changed = 999U;
    reflectsan_rt_diagnostic diag;
    const int ok = reflectsan_rt_shadow_leave_scope(
        &abi, scope_id, &changed, &diag);
    check(expected.has_value() && ok == 1, what);
    if (expected.has_value()) {
      check(*expected == changed, what);
    }
    compare(what);
    return expected.has_value() ? *expected : 0U;
  }

  std::size_t return_frame(const char* what, std::uint32_t frame_id) {
    const auto expected = module.return_frame(frame_id);
    std::size_t changed = 999U;
    reflectsan_rt_diagnostic diag;
    const int ok = reflectsan_rt_shadow_return_frame(
        &abi, frame_id, &changed, &diag);
    check(expected.has_value() && ok == 1, what);
    if (expected.has_value()) {
      check(*expected == changed, what);
    }
    compare(what);
    return expected.has_value() ? *expected : 0U;
  }

  const shadow_record* check_access(
      const char* what,
      const reflect::sanitize::shadow::access_query& query) {
    const auto expected = module.check_access(query);
    reflectsan_rt_access_query abi_query{};
    abi_query.address = query.address;
    abi_query.size = query.size;
    abi_query.alignment = query.alignment;
    abi_query.expected_generation = query.expected_generation;
    abi_query.provenance = query.provenance;
    abi_query.arena_id = query.arena_id;
    abi_query.arena_epoch = query.arena_epoch;
    reflectsan_rt_diagnostic diag;
    const auto* actual =
        reflectsan_rt_shadow_check_access(&abi, &abi_query, &diag);
    check(expected.has_value() == (actual != nullptr), what);
    if (expected.has_value() && actual != nullptr) {
      compare_shadow_record(what, *expected.value(), *actual);
    } else if (!expected.has_value() && actual == nullptr) {
      compare_shadow_diag(what, expected.error(), diag);
    }
    return expected.has_value() ? expected.value() : nullptr;
  }

  bool check_generation(const char* what, std::uintptr_t base,
                        std::uint64_t generation) {
    const auto expected = module.check_generation(base, generation);
    reflectsan_rt_diagnostic diag;
    const int ok =
        reflectsan_rt_shadow_check_generation(&abi, base, generation, &diag);
    check(expected.has_value() == (ok != 0), what);
    if (!expected.has_value() && ok == 0) {
      compare_shadow_diag(what, expected.error(), diag);
    }
    return expected.has_value();
  }
};

void test_shadow_state() {
  using namespace reflect::sanitize::shadow;
  for (int value = 0; value <= 4; ++value) {
    const auto region = static_cast<region_kind>(value);
    check(static_cast<int>(region) == value, "region enum value");
    check(std::string_view{reflectsan_rt_region_name(
              static_cast<reflectsan_rt_region_kind>(value))} ==
              region_name(region),
          "region name parity");
  }
  for (int value = 0; value <= 5; ++value) {
    const auto state = static_cast<allocation_state>(value);
    check(static_cast<int>(state) == value, "state enum value");
    check(std::string_view{reflectsan_rt_allocation_state_name(
              static_cast<reflectsan_rt_allocation_state>(value))} ==
              allocation_state_name(state),
          "state name parity");
    const auto kind = static_cast<provenance_kind>(value);
    check(static_cast<int>(kind) == value, "provenance enum value");
    check(std::string_view{reflectsan_rt_provenance_kind_name(
              static_cast<reflectsan_rt_provenance_kind>(value))} ==
              provenance_kind_name(kind),
          "provenance name parity");
  }

  shadow_parity_env env(16U, 0x1000U);
  env.compare("initial state");
  check(env.abi.next_id == 1U, "initial next id");

  std::int32_t root = -1;
  check(env.append_provenance("root provenance",
                              provenance_kind::alloc, 100U, -1, &root),
        "root provenance ok");
  check(root == 0, "root provenance index");
  std::int32_t copy = -1;
  check(env.append_provenance("copy provenance",
                              provenance_kind::copy, 101U, root, &copy),
        "copy provenance ok");
  check(copy == 1, "copy provenance index");
  std::int32_t other = -1;
  check(env.append_provenance("other provenance",
                              provenance_kind::alloc, 200U, -1, &other),
        "other provenance ok");
  check(other == 2, "other provenance index");
  std::int32_t invalid_node = 0;
  check(!env.append_provenance("invalid provenance parent",
                               provenance_kind::copy, 1U, 99,
                               &invalid_node),
        "invalid parent rejected");
  check(invalid_node == -1, "invalid parent output");
  std::int32_t previous = root;
  for (std::uint32_t depth = 1U; depth < 16U; ++depth) {
    std::int32_t next = -1;
    check(env.append_provenance("provenance chain",
                                provenance_kind::copy, depth, previous,
                                &next),
          "provenance chain append");
    previous = next;
  }
  check(!env.append_provenance("provenance depth limit",
                               provenance_kind::copy, 16U, previous,
                               &invalid_node),
        "provenance depth limit rejected");

  const auto* a = env.allocate("allocate a", 0x1000U, 16U, region_kind::heap,
                               7U, 100U);
  check(a != nullptr, "allocate a result");
  const auto* b = env.allocate("allocate b", 0x1010U, 8U, region_kind::heap,
                               4U, 101U);
  check(b != nullptr, "allocate b result");
  const auto* c = env.allocate("allocate c", 0x1020U, 4U, region_kind::heap,
                               5U, 102U);
  check(c != nullptr, "allocate c result");
  const auto* empty = env.allocate("allocate zero-size", 0x1028U, 0U,
                                   region_kind::heap, 3U, 103U);
  check(empty != nullptr && empty->size == 0U, "zero-size allocation");
  check(env.allocate("allocate partial", 0x1040U, 5U, region_kind::heap, 1U,
                     104U) != nullptr,
        "partial granule allocation");
  check(env.allocate("allocate nine", 0x1048U, 9U, region_kind::heap, 1U,
                     105U) != nullptr,
        "nine-byte allocation");
  check(env.allocate("allocate overlap", 0x1008U, 8U, region_kind::heap, 1U,
                     106U) == nullptr,
        "overlapping allocation rejected");
  check(env.allocate("zero-size inside allocation", 0x1008U, 0U,
                     region_kind::heap, 1U, 106U) == nullptr,
        "zero-size point inside allocation rejected");
  check(env.allocate("zero-size at allocation end", 0x1018U, 0U,
                     region_kind::heap, 1U, 106U) == nullptr,
        "zero-size point at allocation end rejected");
  check(env.allocate("allocate null", 0U, 8U, region_kind::heap, 1U, 107U) ==
            nullptr,
        "null allocation rejected");
  check(env.allocate("allocate unaligned", 0x1001U, 8U, region_kind::heap,
                     1U, 108U) == nullptr,
        "unaligned allocation rejected");
  check(env.allocate("allocate outside", 0x9000U, 8U, region_kind::heap, 1U,
                     109U) == nullptr,
        "outside allocation rejected");
  check(env.allocate("allocate invalid provenance", 0x1058U, 8U,
                     region_kind::heap, 1U, 110U, 77) == nullptr,
        "invalid provenance rejected");
  env.compare_value("shadow live first", 0x1000U);
  env.compare_value("shadow partial granule", 0x1040U);
  env.compare_value("shadow nine second granule", 0x1050U);
  env.compare_value("shadow outside window", 0x2000U);

  access_query query{};
  query.address = 0x1000U;
  query.size = 16U;
  query.alignment = 8U;
  check(env.check_access("full access", query) != nullptr,
        "full access valid");
  query.address = 0x100FU;
  query.size = 1U;
  query.alignment = 1U;
  check(env.check_access("last byte access", query) != nullptr,
        "last byte valid");
  query.size = 2U;
  check(env.check_access("cross allocation access", query) == nullptr,
        "cross allocation rejected");
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 3U;
  check(env.check_access("non power alignment", query) == nullptr,
        "non power of two alignment rejected");
  query.alignment = 16U;
  query.address = 0x1008U;
  check(env.check_access("misaligned address", query) == nullptr,
        "misaligned access rejected");
  query = access_query{};
  check(env.check_access("null access", query) == nullptr,
        "null access rejected");
  query.address = 0x5000U;
  query.alignment = 1U;
  check(env.check_access("unmapped access", query) == nullptr,
        "unmapped access rejected");
  query.address = 0x1028U;
  query.size = 0U;
  check(env.check_access("zero-size access", query) != nullptr,
        "zero-size access at zero allocation valid");
  query.address = 0x1029U;
  check(env.check_access("zero-size unmapped", query) == nullptr,
        "zero-size outside allocation rejected");

  const auto* proven = env.allocate("allocate with provenance", 0x1060U, 16U,
                                    region_kind::heap, 1U, 111U, root);
  check(proven != nullptr, "provenance allocation");
  query = access_query{};
  query.address = 0x1060U;
  query.size = 8U;
  query.alignment = 1U;
  query.provenance = copy;
  check(env.check_access("derived provenance", query) != nullptr,
        "derived provenance valid");
  query.provenance = other;
  check(env.check_access("provenance mismatch", query) == nullptr,
        "concrete provenance mismatch rejected");
  query.provenance = 500;
  check(env.check_access("provenance out of range", query) == nullptr,
        "out of range provenance rejected");
  query.provenance = -1;
  query.expected_generation = 9U;
  check(env.check_access("generation mismatch", query) == nullptr,
        "access generation mismatch rejected");

  const auto* arena = env.allocate("allocate arena", 0x10A0U, 8U,
                                   region_kind::arena, 2U, 112U, root, 0U,
                                   0U, 3U, 7U);
  check(arena != nullptr, "arena allocation");
  query = access_query{};
  query.address = 0x10A0U;
  query.size = 8U;
  query.alignment = 1U;
  query.arena_id = 3U;
  query.arena_epoch = 7U;
  query.provenance = copy;
  check(env.check_access("arena valid", query) != nullptr,
        "arena access valid");
  query.arena_id = 4U;
  check(env.check_access("arena identity mismatch", query) == nullptr,
        "arena identity mismatch rejected");
  query.arena_id = 3U;
  query.arena_epoch = 8U;
  check(env.check_access("arena epoch mismatch", query) == nullptr,
        "arena epoch mismatch rejected");
  query.arena_epoch = 7U;
  query.provenance = other;
  check(env.check_access("arena provenance mismatch", query) == nullptr,
        "arena provenance mismatch rejected");

  check(env.free_block("free null", 0U, 7U, 20U) == nullptr,
        "null free rejected");
  check(env.free_block("free interior", 0x1004U, 7U, 20U) == nullptr,
        "interior free rejected");
  check(env.free_block("free unknown", 0x5000U, 7U, 20U) == nullptr,
        "unknown free rejected");
  check(env.free_block("free tag mismatch", 0x1000U, 9U, 20U) == nullptr,
        "tag mismatch free rejected");
  check(env.free_block("free a", 0x1000U, 7U, 20U) != nullptr,
        "free a succeeds");
  query = access_query{};
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 1U;
  check(env.check_access("quarantine access", query) == nullptr,
        "quarantine access rejected");
  check(env.free_block("double free a", 0x1000U, 7U, 21U) == nullptr,
        "double free rejected");
  check(env.free_block("free b evicts a", 0x1010U, 4U, 22U) != nullptr,
        "free b succeeds");
  check(env.check_access("recycled access", query) == nullptr,
        "recycled access rejected");
  check(!env.check_generation("stale generation check", 0x1000U, 1U),
        "stale generation rejected");
  check(!env.check_generation("recycled generation check", 0x1000U, 2U),
        "recycled base never matches generation");
  check(env.free_block("free c", 0x1020U, 5U, 23U) != nullptr,
        "free c succeeds");
  const auto* large = env.allocate("allocate large", 0x1100U, 32U,
                                   region_kind::heap, 6U, 113U);
  check(large != nullptr, "large allocation");
  const auto* freed_large = env.free_block("free large", 0x1100U, 6U, 24U);
  check(freed_large != nullptr, "large free succeeds");
  query.address = 0x1100U;
  check(env.check_access("large recycled access", query) == nullptr,
        "large recycled access rejected");

  check(env.allocate("allocate stack", 0x1080U, 8U, region_kind::stack, 1U,
                     114U, -1, 5U, 9U) != nullptr,
        "stack allocation");
  check(env.allocate("allocate heap in scope", 0x1088U, 8U, region_kind::heap,
                     1U, 115U, -1, 5U, 9U) != nullptr,
        "heap allocation in scope");
  check(env.free_block("free stack", 0x1080U, 1U, 25U) == nullptr,
        "stack free rejected");
  check(env.leave_scope("leave scope", 5U) == 1U, "leave scope count");
  check(env.leave_scope("leave scope again", 5U) == 0U,
        "repeated leave scope");
  query = access_query{};
  query.address = 0x1080U;
  query.size = 1U;
  query.alignment = 1U;
  check(env.check_access("use after scope", query) == nullptr,
        "use after scope rejected");
  query.address = 0x1088U;
  check(env.check_access("heap after scope", query) != nullptr,
        "heap unaffected by scope exit");
  check(env.allocate("allocate return slot", 0x1090U, 8U,
                     region_kind::return_slot, 1U, 116U, -1, 0U, 11U) !=
            nullptr,
        "return slot allocation");
  check(env.allocate("allocate frame stack", 0x1098U, 8U, region_kind::stack,
                     1U, 117U, -1, 0U, 11U) != nullptr,
        "frame stack allocation");
  check(env.return_frame("return frame", 11U) == 2U, "return frame count");
  check(env.return_frame("return frame again", 11U) == 0U,
        "repeated return frame");
  check(env.return_frame("unknown frame", 99U) == 0U,
        "unknown frame returns zero");
  query.address = 0x1090U;
  check(env.check_access("use after return slot", query) == nullptr,
        "return slot after frame return rejected");
  query.address = 0x1098U;
  check(env.check_access("use after return stack", query) == nullptr,
        "stack after frame return rejected");

  while (env.append_provenance("fill provenance",
                               provenance_kind::alloc, 1U, -1, &previous)) {
  }
  check(env.module.provenance_count() ==
            shadow_runtime_default::provenance_capacity,
        "provenance table filled");

  shadow_parity_env full(0U, 0x1000U);
  for (std::size_t index = 0;
       index < shadow_runtime_default::allocation_capacity; ++index) {
    check(full.allocate("fill allocation table",
                        0x1000U + static_cast<std::uintptr_t>(index) * 8U,
                        8U, region_kind::heap, 1U,
                        static_cast<std::uint32_t>(index)) != nullptr,
          "allocation table fill");
  }
  check(full.allocate("allocation table overflow", 0x1200U, 8U,
                      region_kind::heap, 1U, 200U) == nullptr,
        "allocation table overflow rejected");
  check(full.free_block("free without quarantine", 0x1000U, 1U, 3U) !=
            nullptr,
        "freed state allocation");
  query = access_query{};
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 1U;
  check(full.check_access("use after free", query) == nullptr,
        "use after free rejected");
  check(full.check_generation("freed generation check", 0x1000U, 1U),
        "freed record keeps generation");

  const auto* reused =
      full.allocate("reuse freed address", 0x1000U, 8U, region_kind::heap,
                    1U, 201U);
  check(reused != nullptr, "freed address reuse");
  if (reused != nullptr) {
    check(reused->id == 65U, "freed address reuse id");
    check(reused->generation == 2U, "freed address reuse generation");
    check(reused->state == allocation_state::live,
          "freed address reuse live");
  }
  query.address = 0x1000U;
  query.size = 8U;
  query.alignment = 1U;
  const auto* reused_access =
      full.check_access("freed reuse access", query);
  check(reused_access != nullptr && reused_access->id == 65U,
        "freed reuse access live");
  check(!full.check_generation("freed reuse old generation", 0x1000U, 1U),
        "freed reuse old generation stale");
  check(full.check_generation("freed reuse new generation", 0x1000U, 2U),
        "freed reuse new generation valid");
}

void test_shadow_reuse_parity() {
  using namespace reflect::sanitize::shadow;
  shadow_parity_env spare(0U, 0x2000U);
  check(spare.allocate("spare allocate a", 0x2000U, 16U,
                       region_kind::heap, 2U, 10U) != nullptr,
        "spare allocation");
  const auto* spare_freed = spare.free_block(
      "spare free without quarantine", 0x2000U, 2U, 11U);
  check(spare_freed != nullptr, "spare free succeeds");
  if (spare_freed != nullptr) {
    check(spare_freed->id == 1U, "spare freed id");
    check(spare_freed->generation == 1U, "spare freed generation");
    check(spare_freed->state == allocation_state::freed,
          "spare freed state");
  }
  spare.compare_value("spare freed shadow", 0x2000U);
  const auto* spare_reused =
      spare.allocate("spare reuse freed address", 0x2000U, 16U,
                     region_kind::heap, 2U, 12U);
  check(spare_reused != nullptr, "spare freed address reuse");
  if (spare_reused != nullptr) {
    check(spare_reused->id == 2U, "spare reuse id");
    check(spare_reused->generation == 2U, "spare reuse generation");
    check(spare_reused->state == allocation_state::live,
          "spare reuse live");
  }
  check(spare.module.record_count() == 1U, "spare reuse keeps record count");
  spare.compare_value("spare reuse shadow", 0x2000U);
  access_query query{};
  query.address = 0x2000U;
  query.size = 16U;
  query.alignment = 8U;
  const auto* spare_access = spare.check_access("spare reuse access", query);
  check(spare_access != nullptr && spare_access->id == 2U,
        "spare reuse access live");
  check(!spare.check_generation("spare reuse old generation", 0x2000U, 1U),
        "spare reuse old generation stale");
  check(spare.check_generation("spare reuse new generation", 0x2000U, 2U),
        "spare reuse new generation valid");

  shadow_parity_env oversized(64U, 0x3000U);
  check(oversized.allocate("oversized allocate", 0x3010U, 128U,
                           region_kind::heap, 1U, 20U) != nullptr,
        "oversized allocation");
  const auto* oversized_freed =
      oversized.free_block("oversized free", 0x3010U, 1U, 21U);
  check(oversized_freed != nullptr, "oversized free succeeds");
  if (oversized_freed != nullptr) {
    check(oversized_freed->state == allocation_state::recycled,
          "oversized free recycled");
    check(oversized_freed->generation == 2U,
          "oversized free generation");
  }
  oversized.compare_value("oversized recycled shadow", 0x3010U);
  const auto* oversized_reused =
      oversized.allocate("oversized reuse recycled address", 0x3010U, 8U,
                         region_kind::heap, 1U, 22U);
  check(oversized_reused != nullptr, "oversized recycled address reuse");
  if (oversized_reused != nullptr) {
    check(oversized_reused->id == 2U, "oversized reuse id");
    check(oversized_reused->generation == 3U,
          "oversized reuse generation");
    check(oversized_reused->state == allocation_state::live,
          "oversized reuse live");
  }
  check(oversized.module.record_count() == 1U,
        "oversized reuse keeps record count");
  oversized.compare_value("oversized reuse shadow", 0x3010U);
  query = access_query{};
  query.address = 0x3010U;
  query.size = 8U;
  query.alignment = 8U;
  const auto* oversized_access =
      oversized.check_access("oversized reuse access", query);
  check(oversized_access != nullptr && oversized_access->id == 2U,
        "oversized reuse access live");
  check(!oversized.check_generation("oversized reuse old generation",
                                    0x3010U, 2U),
        "oversized old generation stale");
  check(oversized.check_generation("oversized reuse new generation",
                                   0x3010U, 3U),
        "oversized new generation valid");

  shadow_parity_env evicted(16U, 0x4000U);
  check(evicted.allocate("eviction allocate a", 0x4010U, 8U,
                         region_kind::heap, 1U, 30U) != nullptr,
        "eviction allocation a");
  check(evicted.allocate("eviction allocate b", 0x4020U, 8U,
                         region_kind::heap, 1U, 31U) != nullptr,
        "eviction allocation b");
  check(evicted.allocate("eviction allocate c", 0x4030U, 8U,
                         region_kind::heap, 1U, 32U) != nullptr,
        "eviction allocation c");
  check(evicted.free_block("eviction free a", 0x4010U, 1U, 33U) != nullptr,
        "eviction free a succeeds");
  check(evicted.free_block("eviction free b", 0x4020U, 1U, 34U) != nullptr,
        "eviction free b succeeds");
  const auto* evicted_c =
      evicted.free_block("eviction free c", 0x4030U, 1U, 35U);
  check(evicted_c != nullptr, "eviction free c succeeds");
  const auto* evicted_a = evicted.module.record_by_id(1U);
  check(evicted_a != nullptr && evicted_a->state == allocation_state::recycled,
        "eviction recycled oldest");
  if (evicted_a != nullptr) {
    check(evicted_a->generation == 2U, "eviction recycled generation");
  }
  const auto* evicted_b = evicted.module.record_by_id(2U);
  check(evicted_b != nullptr &&
            evicted_b->state == allocation_state::quarantined,
        "eviction keeps second quarantined");
  evicted.compare_value("evicted recycled shadow", 0x4010U);
  const auto* evicted_reused =
      evicted.allocate("eviction reuse recycled address", 0x4010U, 8U,
                       region_kind::heap, 1U, 36U);
  check(evicted_reused != nullptr, "evicted recycled address reuse");
  if (evicted_reused != nullptr) {
    check(evicted_reused->id == 4U, "eviction reuse id");
    check(evicted_reused->generation == 3U, "eviction reuse generation");
    check(evicted_reused->state == allocation_state::live,
          "eviction reuse live");
  }
  check(evicted.module.record_count() == 3U,
        "eviction reuse keeps record count");
  evicted.compare_value("evicted reuse shadow", 0x4010U);
  query = access_query{};
  query.address = 0x4010U;
  query.size = 8U;
  query.alignment = 8U;
  const auto* evicted_access =
      evicted.check_access("eviction reuse access", query);
  check(evicted_access != nullptr && evicted_access->id == 4U,
        "eviction reuse access live");
  check(!evicted.check_generation("eviction reuse old generation",
                                  0x4010U, 2U),
        "eviction old generation stale");
  check(evicted.check_generation("eviction reuse new generation",
                                 0x4010U, 3U),
        "eviction new generation valid");

  shadow_parity_env reserved(64U, 0x5000U);
  check(reserved.allocate("reserved quarantine allocate", 0x5010U, 8U,
                          region_kind::heap, 1U, 40U) != nullptr,
        "quarantined allocation");
  check(reserved.free_block("reserved quarantine free", 0x5010U, 1U, 41U) !=
            nullptr,
        "quarantined free");
  check(reserved.allocate("quarantine overlap rejected", 0x5010U, 8U,
                          region_kind::heap, 1U, 42U) == nullptr,
        "quarantined record reserves range");
  check(reserved.allocate("quarantine partial overlap rejected", 0x5010U,
                          16U, region_kind::heap, 1U, 43U) == nullptr,
        "quarantined record reserves partial range");
  check(reserved.allocate("scope allocation", 0x5020U, 8U,
                          region_kind::stack, 1U, 44U, -1, 5U, 9U) != nullptr,
        "scope allocation");
  check(reserved.allocate("frame allocation", 0x5030U, 8U,
                          region_kind::return_slot, 1U, 45U, -1, 0U,
                          10U) != nullptr,
        "frame allocation");
  check(reserved.leave_scope("reserved leave scope", 5U) == 1U,
        "reserved leave scope count");
  check(reserved.return_frame("reserved return frame", 10U) == 1U,
        "reserved return frame count");
  check(reserved.allocate("scope-left overlap rejected", 0x5020U, 8U,
                          region_kind::heap, 1U, 46U) == nullptr,
        "scope-left record reserves range");
  check(reserved.allocate("frame-returned overlap rejected", 0x5030U, 8U,
                          region_kind::heap, 1U, 47U) == nullptr,
        "frame-returned record reserves range");

  shadow_parity_env fallback(0U, 0x6000U);
  constexpr std::size_t capacity =
      shadow_runtime_default::allocation_capacity;
  for (std::size_t index = 0; index < capacity; ++index) {
    check(fallback.allocate("fallback fill allocation table",
                            0x6000U + static_cast<std::uintptr_t>(index) * 8U,
                            8U, region_kind::heap, 1U,
                            static_cast<std::uint32_t>(index)) != nullptr,
          "fallback allocation table fill");
  }
  for (const std::size_t freed_index : {std::size_t{5}, std::size_t{20},
                                        std::size_t{40}}) {
    check(fallback.free_block("fallback free reusable slot",
                              0x6000U + static_cast<std::uintptr_t>(
                                            freed_index) * 8U,
                              1U, 50U) != nullptr,
          "fallback reusable free");
  }
  check(fallback.allocate("fallback table stays full", 0x6200U, 8U,
                          region_kind::heap, 1U, 51U) != nullptr,
        "full table reuses first reusable slot");
  check(fallback.module.record_count() == capacity,
        "fallback keeps table capacity");
  const auto* fallback_reused = fallback.module.record_by_id(65U);
  check(fallback_reused != nullptr, "fallback reused id exists");
  if (fallback_reused != nullptr) {
    check(fallback_reused->base == 0x6200U, "fallback reused base");
    check(fallback_reused->generation == 2U, "fallback reused generation");
    check(fallback_reused->state == allocation_state::live,
          "fallback reused live");
  }
  check(fallback.abi.records[5].id == 65U,
        "fallback reuses earliest reusable slot");
  check(fallback.module.record_by_id(6U) == nullptr,
        "fallback replaces earliest record");
  check(fallback.module.record_by_id(1U) != nullptr,
        "fallback keeps unrelated live record");
  query = access_query{};
  query.address = 0x6200U;
  query.size = 8U;
  query.alignment = 8U;
  const auto* fallback_access =
      fallback.check_access("fallback reuse access", query);
  check(fallback_access != nullptr && fallback_access->id == 65U,
        "fallback reuse access live");
  check(fallback.check_generation("fallback reused generation valid",
                                  0x6200U, 2U),
        "fallback reused generation valid");
}

void add_report_entry_both(reflect::sanitize::core::report_builder& module,
                           reflectsan_rt_report_state& abi,
                           std::uint32_t site_id, std::uint32_t thread_id,
                           const reflect::sanitize::core::diagnostic& error,
                           const reflect::sanitize::core::site_location& location) {
  using namespace reflect::sanitize::core;
  std::vector<std::string> kinds;
  std::vector<std::string> details;
  kinds.reserve(error.provenance.size());
  details.reserve(error.provenance.size());
  for (const provenance_entry& item : error.provenance) {
    kinds.emplace_back(item.kind);
    details.emplace_back(item.detail);
  }
  std::vector<reflectsan_rt_provenance_entry> abi_provenance;
  abi_provenance.reserve(error.provenance.size());
  for (std::size_t index = 0; index < error.provenance.size(); ++index) {
    reflectsan_rt_provenance_entry entry{};
    entry.kind = kinds[index].c_str();
    entry.site_id = error.provenance[index].site_id;
    entry.detail = details[index].c_str();
    abi_provenance.push_back(entry);
  }
  const std::string path{error.path};
  const std::string detail{error.detail};
  const std::string file{location.file};
  const std::string function{location.function};
  reflectsan_rt_report_error abi_error{};
  abi_error.code = static_cast<std::uint16_t>(error.code_id);
  abi_error.index = error.index;
  abi_error.offset = error.offset;
  abi_error.length = error.length;
  abi_error.limit = error.limit;
  abi_error.path = path.empty() ? nullptr : path.c_str();
  abi_error.detail = detail.empty() ? nullptr : detail.c_str();
  abi_error.provenance =
      abi_provenance.empty() ? nullptr : abi_provenance.data();
  abi_error.provenance_count = abi_provenance.size();
  reflectsan_rt_report_location abi_location{};
  abi_location.file = file.empty() ? nullptr : file.c_str();
  abi_location.line = location.line;
  abi_location.column = location.column;
  abi_location.function = function.empty() ? nullptr : function.c_str();
  const std::size_t before = module.entries().size();
  module.add(site_id, error, location, thread_id);
  const int retained =
      reflectsan_rt_report_add(&abi, site_id, thread_id, &abi_error,
                               &abi_location);
  check((before + 1U == module.entries().size()) == (retained != 0),
        "report add retention parity");
}

void compare_report_state(const reflect::sanitize::core::report_builder& module,
                          const reflectsan_rt_report_state& abi,
                          std::size_t expected_limit) {
  check(module.entries().size() ==
            reflectsan_rt_report_entry_count(&abi),
        "report entry count parity");
  check(module.dropped_count() ==
            reflectsan_rt_report_dropped_count(&abi),
        "report dropped count parity");
  check(module.limit() ==
            reflectsan_rt_report_limit(&abi),
        "report limit parity");
  check(reflectsan_rt_report_limit(&abi) == expected_limit,
        "report clamped limit");
  const auto& entries = module.entries();
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const auto& expected = entries[index];
    const reflectsan_rt_report_entry* actual =
        reflectsan_rt_report_entry_at(&abi, index);
    check(actual != nullptr, "report entry pointer");
    if (actual == nullptr) {
      continue;
    }
    check(expected.sequence == actual->sequence, "report sequence");
    check(expected.thread_id == actual->thread_id, "report thread id");
    check(expected.site_id == actual->site_id, "report site id");
    check(static_cast<int>(expected.error.code_id) == actual->code,
          "report code");
    check(expected.error.index == actual->index, "report index");
    check(expected.error.offset == actual->offset, "report offset");
    check(expected.error.length == actual->length, "report length");
    check(expected.error.limit == actual->limit, "report limit field");
    check(expected.file == view(actual->file), "report file");
    check(expected.line == actual->line, "report line");
    check(expected.column == actual->column, "report column");
    check(expected.function == view(actual->function), "report function");
    check(expected.path == view(actual->path), "report path");
    check(expected.detail == view(actual->detail), "report detail");
    check(expected.provenance.size() == actual->provenance_count,
          "report provenance count");
    const std::size_t count =
        expected.provenance.size() < actual->provenance_count
            ? expected.provenance.size()
            : actual->provenance_count;
    for (std::size_t item = 0; item < count; ++item) {
      check(expected.provenance[item].kind ==
                view(actual->provenance[item].kind),
            "report provenance kind");
      check(expected.provenance[item].site_id ==
                actual->provenance[item].site_id,
            "report provenance site id");
      check(expected.provenance[item].detail ==
                view(actual->provenance[item].detail),
            "report provenance detail");
    }
  }
  check(reflectsan_rt_report_entry_at(&abi, entries.size()) == nullptr,
        "report entry at out of range");
}

void compare_report_render(const reflect::sanitize::core::report_builder& module,
                           const reflectsan_rt_report_state& abi,
                           const char* mode, std::size_t input_size) {
  using namespace reflect::sanitize::core;
  const std::string expected = render_report_json(module, mode, input_size);
  std::vector<char> buffer(expected.size() + 16U, static_cast<char>(0xA5));
  int complete = -1;
  const std::size_t length = reflectsan_rt_report_render_fixed(
      &abi, buffer.data(), buffer.size(), mode, input_size, &complete);
  check(length == expected.size(), "report fixed length");
  check(complete == 1, "report fixed complete");
  check(std::memcmp(buffer.data(), expected.data(), expected.size()) == 0,
        "report fixed bytes");

  const std::size_t capacities[] = {0U, 1U, 5U, expected.size() / 2U,
                                    expected.size() - 1U, expected.size(),
                                    expected.size() + 4U};
  for (const std::size_t capacity : capacities) {
    std::vector<char> abi_buffer(expected.size() + 8U,
                                 static_cast<char>(0xA5));
    std::vector<char> module_buffer(expected.size() + 8U,
                                    static_cast<char>(0xA5));
    const auto module_result = render_report_json_fixed(
        module, module_buffer.data(), capacity, mode, input_size);
    int abi_complete = -1;
    const std::size_t abi_length = reflectsan_rt_report_render_fixed(
        &abi, abi_buffer.data(), capacity, mode, input_size, &abi_complete);
    check(abi_length == module_result.size, "report fixed size parity");
    check((abi_complete != 0) == module_result.complete,
          "report fixed complete parity");
    check(std::memcmp(abi_buffer.data(), module_buffer.data(),
                      module_buffer.size()) == 0,
          "report fixed partial bytes parity");
  }

}

struct parity_stream_context {
  std::string data;
  int reject_after = -1;
};

int parity_stream_write(void* context, const char* data, std::size_t size) {
  auto* target = static_cast<parity_stream_context*>(context);
  if (target->reject_after >= 0 &&
      target->data.size() + size >
          static_cast<std::size_t>(target->reject_after)) {
    return 0;
  }
  target->data.append(data, size);
  return 1;
}

void compare_report_stream(const reflect::sanitize::core::report_builder& module,
                           const reflectsan_rt_report_state& abi,
                           const char* mode, std::size_t input_size) {
  using namespace reflect::sanitize::core;
  const std::string expected = render_report_json(module, mode, input_size);
  parity_stream_context context;
  check(reflectsan_rt_report_write_json(&abi, mode, input_size,
                                        parity_stream_write, &context) == 1,
        "report stream success");
  check(context.data == expected, "report stream bytes");
  context = parity_stream_context{};
  context.reject_after = 7;
  check(reflectsan_rt_report_write_json(&abi, mode, input_size,
                                        parity_stream_write, &context) == 0,
        "report stream rejection");
  check(reflectsan_rt_report_write_json(&abi, mode, input_size, nullptr,
                                        nullptr) == 0,
        "report stream null callback");
}

void test_report_state() {
  using namespace reflect::sanitize::core;
  const std::size_t limit = 2U;
  report_builder module{limit};
  reflectsan_rt_report_state abi;
  check(reflectsan_rt_report_init(&abi, limit) == 1, "report abi init");
  for (int value = 0; value < 5; ++value) {
    const auto category = category_of(static_cast<code>(1001U));
    check(category == category::reflect, "category check");
  }
  check(static_cast<int>(category_of(static_cast<code>(2000U))) ==
            static_cast<int>(REFLECTSAN_RT_CATEGORY_ADDRESS),
        "category address parity");
  check(static_cast<int>(category_of(static_cast<code>(65535U))) ==
            static_cast<int>(REFLECTSAN_RT_CATEGORY_CONFIG),
        "category config parity");
  const std::uint16_t code_values[] = {1001U, 1027U, 2006U, 2007U, 3006U,
                                       6012U};
  for (const std::uint16_t code_value : code_values) {
    check(code_name(static_cast<code>(code_value)) ==
              std::string_view{reflectsan_rt_code_name(code_value)},
          "code name parity");
  }
  check(std::string_view{reflectsan_rt_code_name(9999U)} == "unknown",
        "unknown code name");
  compare_report_state(module, abi, limit);
  compare_report_render(module, abi, "ci", no_value);
  compare_report_stream(module, abi, "ci", no_value);

  const std::string path{"src/a.c"};
  const std::string detail{
      "detail \"x\"\n\t\\\x01\x7f\xc3\xa9 \xe2\x82\xac \x80"};
  const std::string kind0{"alloc"};
  const std::string provenance_detail0{"root"};
  const std::string kind1{"copy"};
  const std::string provenance_detail1{"child"};
  const provenance_entry provenance_list[] = {
      provenance_entry{kind0, 9U, provenance_detail0},
      provenance_entry{kind1, 10U, provenance_detail1},
  };
  const std::string file{"src/formats/json/parser.cppm"};
  const std::string function{"reflect::json::parser::run"};
  const site_location location{file, 910U, 1U, function};
  diagnostic error{};
  error.code_id = code::parser_pos_out_of_bounds;
  error.index = no_value;
  error.offset = 2U;
  error.length = 3U;
  error.limit = 5U;
  error.detail = detail;
  error.path = path;
  error.provenance = provenance_list;
  add_report_entry_both(module, abi, 42U, 7U, error, location);
  add_report_entry_both(module, abi, 42U, 7U, error, location);
  compare_report_state(module, abi, limit);
  compare_report_render(module, abi, "fuzz", 9U);
  compare_report_stream(module, abi, "fuzz", 9U);

  diagnostic second = error;
  second.code_id = code::utf8_invalid_lead;
  second.offset = 12U;
  second.provenance = std::span<const provenance_entry>{};
  second.path = std::string_view{};
  second.detail = "plain";
  add_report_entry_both(module, abi, 43U, 8U, second,
                        site_location{});
  compare_report_state(module, abi, limit);
  compare_report_render(module, abi, "full", no_value);
  compare_report_stream(module, abi, "full", no_value);

  diagnostic third = second;
  third.code_id = code::dom_node_kind_invalid;
  add_report_entry_both(module, abi, 44U, 9U, third, location);
  compare_report_state(module, abi, limit);
  compare_report_render(module, abi, "full", 99U);
  compare_report_stream(module, abi, "full", 99U);
}

reflect::sanitize::runtime::runtime_options module_options_from_abi(
    const reflectsan_rt_options& abi) {
  using namespace reflect::sanitize::runtime;
  runtime_options options = default_options(static_cast<mode>(abi.mode));
  options.quarantine_bytes = abi.quarantine_bytes;
  options.report_limit = abi.report_limit;
  options.continue_mode = abi.continue_mode != 0U;
  options.exit_on_error = abi.exit_on_error != 0U;
  options.symbolize = abi.symbolize != 0U;
  options.flush_each_report = abi.flush_each_report != 0U;
  options.unsigned_overflow = abi.unsigned_overflow != 0U;
  options.artifact_dir = abi.artifact_dir;
  return options;
}

std::string read_file_bytes(const std::filesystem::path& path) {
  std::ifstream stream{path, std::ios::binary};
  return std::string{std::istreambuf_iterator<char>{stream},
                     std::istreambuf_iterator<char>{}};
}

std::size_t directory_entry_count(const std::filesystem::path& directory) {
  std::error_code error;
  std::size_t count = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator{directory, error}) {
    static_cast<void>(entry);
    ++count;
  }
  return error ? static_cast<std::size_t>(-1) : count;
}

void compare_replay_texts(const reflectsan_rt_options& abi_options,
                          const reflect::sanitize::runtime::runtime_options&
                              module_options,
                          const reflect::sanitize::core::report_builder&
                              module_report,
                          const reflectsan_rt_report_state& abi_report,
                          std::size_t input_size) {
  using namespace reflect::sanitize::runtime;
  const std::string canonical =
      canonical_replay_options(module_options);
  char buffer[1024];
  int complete = -1;
  std::size_t length = reflectsan_rt_replay_canonical_options(
      &abi_options, buffer, sizeof(buffer), &complete);
  check(length == canonical.size(), "canonical options length");
  check(complete == 1, "canonical options complete");
  check(std::string_view{buffer, length} == canonical,
        "canonical options bytes");

  const std::size_t canonical_caps[] = {0U, 4U, canonical.size() - 1U,
                                        canonical.size(),
                                        canonical.size() + 3U};
  for (const std::size_t capacity : canonical_caps) {
    char partial[1024];
    std::memset(partial, 0xA5, sizeof(partial));
    complete = -1;
    length = reflectsan_rt_replay_canonical_options(
        &abi_options, partial, capacity, &complete);
    check(length == canonical.size(), "canonical partial length");
    check((complete != 0) == (canonical.size() <= capacity),
          "canonical partial complete");
    const std::size_t written =
        capacity < canonical.size() ? capacity : canonical.size();
    check(std::memcmp(partial, canonical.data(), written) == 0,
          "canonical partial bytes");
    if (written < sizeof(partial)) {
      check(static_cast<unsigned char>(partial[written]) == 0xA5U,
            "canonical partial untouched tail");
    }
  }
  complete = -1;
  check(reflectsan_rt_replay_canonical_options(nullptr, buffer,
                                               sizeof(buffer),
                                               &complete) == 0U,
        "canonical null options");
  check(complete == 0, "canonical null options complete");

  const std::string command = replay_command_text(module_options);
  complete = -1;
  length = reflectsan_rt_replay_command(&abi_options, buffer,
                                        sizeof(buffer), &complete);
  check(length == command.size(), "replay command length");
  check(complete == 1, "replay command complete");
  check(std::string_view{buffer, length} == command,
        "replay command bytes");
  complete = -1;
  check(reflectsan_rt_replay_command(&abi_options, nullptr, 0U,
                                     &complete) == command.size(),
        "replay command null buffer");
  check(complete == 0, "replay command null buffer complete");

  const std::string meta = render_replay_meta_json(
      module_options, module_report, std::string_view{}, "abc");
  char meta_buffer[8192];
  complete = -1;
  length = reflectsan_rt_replay_render_meta_fixed(
      &abi_options, &abi_report, 0U, "abc", meta_buffer,
      sizeof(meta_buffer), &complete);
  check(length == meta.size(), "replay meta length");
  check(complete == 1, "replay meta complete");
  check(std::string_view{meta_buffer, length} == meta,
        "replay meta bytes");

  parity_stream_context stream_context;
  check(reflectsan_rt_replay_write_meta_json(
            &abi_options, &abi_report, 0U, "abc", parity_stream_write,
            &stream_context) == 1,
        "replay meta stream success");
  check(stream_context.data == meta, "replay meta stream bytes");
  stream_context = parity_stream_context{};
  stream_context.reject_after = 5;
  check(reflectsan_rt_replay_write_meta_json(
            &abi_options, &abi_report, 0U, "abc", parity_stream_write,
            &stream_context) == 0,
        "replay meta stream rejection");
  (void)input_size;
}

void test_replay_metadata_and_hash() {
  using namespace reflect::sanitize::core;
  using namespace reflect::sanitize::runtime;
  const std::vector<std::string> option_texts = {
      "",
      "mode=fast",
      "mode=full",
      "mode=fuzz artifact_dir=/tmp/artifacts",
      "mode=ci quarantine_bytes=4096 report_limit=8 continue_mode=true "
      "exit_on_error=false symbolize=true flush_each_report=true "
      "unsigned_overflow=true artifact_dir=/tmp/artifacts",
      "mode=full unsigned_overflow=true",
  };
  const std::string input{"{\"bad\":1}"};
  const std::string binary_input{"a\0b\xff", 4};
  for (const std::string& text : option_texts) {
    reflectsan_rt_options abi_options;
    reflectsan_rt_option_error option_error;
    int abi_ok = 0;
    if (text.empty()) {
      abi_ok = reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                              &abi_options);
    } else {
      abi_ok = reflectsan_rt_parse_options(text.c_str(), &abi_options,
                                           &option_error);
    }
    check(abi_ok == 1, "replay options parsed");
    if (abi_ok == 0) {
      continue;
    }
    const runtime_options module_options =
        module_options_from_abi(abi_options);
    report_builder module_report;
    reflectsan_rt_report_state abi_report;
    check(reflectsan_rt_report_init(&abi_report, 256U) == 1,
          "replay report init");
    compare_replay_texts(abi_options, module_options, module_report,
                         abi_report, 0U);

    for (const std::string* sample : {&input, &binary_input}) {
      const std::string expected = replay_sha256(module_options, *sample);
      char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
      check(reflectsan_rt_replay_sha256(&abi_options, sample->data(),
                                        sample->size(), sha,
                                        sizeof(sha)) == 1,
            "replay sha success");
      check(std::string_view{sha} == expected, "replay sha bytes");
    }
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    check(reflectsan_rt_replay_sha256(&abi_options, nullptr, 0U, sha,
                                      sizeof(sha)) == 1,
          "replay sha empty");
    check(std::string_view{sha} == replay_sha256(module_options, ""),
          "replay sha empty parity");

    const std::string path{"p"};
    const std::string detail{"detail \"x\"\n"};
    const std::string file{"a.c"};
    const std::string function{"f"};
    diagnostic error{};
    error.code_id = code::parser_pos_out_of_bounds;
    error.index = no_value;
    error.offset = 1U;
    error.length = 2U;
    error.limit = 3U;
    error.detail = detail;
    error.path = path;
    add_report_entry_both(module_report, abi_report, 42U, 7U, error,
                          site_location{file, 4U, 5U, function});
    compare_replay_texts(abi_options, module_options, module_report,
                         abi_report, 9U);
    const std::string meta = render_replay_meta_json(
        module_options, module_report, input, "deadbeef");
    char meta_buffer[8192];
    int complete = -1;
    const std::size_t length = reflectsan_rt_replay_render_meta_fixed(
        &abi_options, &abi_report, input.size(), "deadbeef", meta_buffer,
        sizeof(meta_buffer), &complete);
    check(length == meta.size(), "replay meta first error length");
    check(complete == 1, "replay meta first error complete");
    check(std::string_view{meta_buffer, length} == meta,
          "replay meta first error bytes");
    check(meta.find("\"first_error\":{") != std::string::npos,
          "replay meta first error present");
  }
}

void test_replay_artifact_writer() {
  using namespace reflect::sanitize::core;
  using namespace reflect::sanitize::runtime;
  reflectsan_rt_options abi_options;
  reflectsan_rt_option_error option_error;
  check(reflectsan_rt_parse_options(
            "mode=fuzz artifact_dir=/tmp/placeholder", &abi_options,
            &option_error) == 1,
        "replay writer options parsed");
  const std::filesystem::path root =
      make_unique_replay_root("reflectsan-rt-replay-parity-test");
  std::error_code cleanup_error;
  check(!root.empty(), "replay temp root created");
  if (root.empty()) {
    return;
  }
  const std::string root_text = root.string();
  check(root_text.size() < REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY,
        "replay temp root fits");
  std::memcpy(abi_options.artifact_dir, root_text.c_str(),
              root_text.size() + 1U);
  runtime_options module_options = module_options_from_abi(abi_options);
  module_options.artifact_dir = root_text;

  report_builder module_report;
  reflectsan_rt_report_state abi_report;
  check(reflectsan_rt_report_init(&abi_report, 4U) == 1,
        "replay writer report init");
  const std::string input{"{\"bad\":1}"};
  diagnostic error{};
  error.code_id = code::text_range_out_of_bounds;
  error.offset = 1U;
  error.length = 2U;
  error.limit = 3U;
  error.detail = "detail \"x\"\n";
  error.path = "path";
  add_report_entry_both(module_report, abi_report, 77U, 3U, error,
                        site_location{"file.c", 10U, 2U, "fn"});
  add_report_entry_both(module_report, abi_report, 77U, 3U, error,
                        site_location{"file.c", 10U, 2U, "fn"});

  const replay_artifact module_artifact = write_replay_artifact(
      module_options, module_report, input, input.size());
  check(module_artifact.ok(), "module replay artifact written");
  reflectsan_rt_replay_artifact abi_artifact;
  std::memset(&abi_artifact, 0xA5, sizeof(abi_artifact));
  reflectsan_rt_replay_error abi_error;
  std::memset(&abi_error, 0xA5, sizeof(abi_error));
  check(reflectsan_rt_replay_write_artifact(
            &abi_options, &abi_report, input.data(), input.size(),
            REFLECTSAN_RT_NO_VALUE, &abi_artifact, &abi_error) == 1,
        "abi replay artifact written");
  check(abi_error.code == REFLECTSAN_RT_REPLAY_OK, "abi replay ok error");
  check(abi_error.detail[0] == '\0', "abi replay empty error detail");
  check(abi_artifact.sha256 == module_artifact.sha256,
        "replay artifact sha parity");
  check(std::string_view{abi_artifact.sha256} ==
            replay_sha256(module_options, input),
        "replay artifact sha matches canonical hash");
  check(abi_artifact.directory == module_artifact.directory,
        "replay artifact directory parity");
  const std::filesystem::path directory = root / abi_artifact.sha256;
  check(std::string_view{abi_artifact.directory} == directory.string(),
        "replay artifact directory path");
  for (const char* name : {"input.bin", "report.json", "meta.json",
                           "command.txt"}) {
    const std::filesystem::path path = directory / name;
    check(std::filesystem::exists(path), "replay artifact file exists");
    const std::string bytes = read_file_bytes(path);
    check(!bytes.empty(), "replay artifact file nonempty");
    if (std::string_view{name} == "input.bin") {
      check(bytes == input, "replay input bytes");
    }
    if (std::string_view{name} == "report.json") {
      check(bytes == render_report_json(module_report, "fuzz",
                                        input.size()),
            "replay report bytes");
    }
    if (std::string_view{name} == "meta.json") {
      check(bytes == render_replay_meta_json(
                          module_options, module_report, input,
                          module_artifact.sha256),
            "replay meta bytes");
      check(bytes.find(root_text) == std::string::npos,
            "replay meta excludes artifact root");
    }
    if (std::string_view{name} == "command.txt") {
      check(bytes == replay_command_text(module_options) + "\n",
            "replay command bytes");
    }
  }

  reflectsan_rt_report_state declared_report = abi_report;
  const std::size_t declared_size = input.size() + 5U;
  reflectsan_rt_replay_artifact declared_artifact;
  memset(&declared_artifact, 0xA5, sizeof(declared_artifact));
  check(reflectsan_rt_replay_write_artifact(
            &abi_options, &declared_report, input.data(), input.size(),
            declared_size, &declared_artifact, &abi_error) == 1,
        "abi replay declared input size written");
  check(declared_artifact.sha256[0] != '\0', "declared replay sha");
  check(std::string_view{declared_artifact.sha256} ==
            replay_sha256(module_options, input),
        "declared replay sha unchanged");
  check(read_file_bytes(directory / "report.json").find(
            "\"input_size\":" + std::to_string(declared_size)) !=
            std::string::npos,
        "declared report input size recorded");
  check(read_file_bytes(directory / "meta.json").find(
            "\"input_size\":" + std::to_string(input.size())) !=
            std::string::npos,
        "meta input size remains actual");

  reflectsan_rt_options moved = abi_options;
  const std::string moved_text = (root / "other").string();
  std::memcpy(moved.artifact_dir, moved_text.c_str(),
              moved_text.size() + 1U);
  reflectsan_rt_replay_artifact moved_artifact;
  check(reflectsan_rt_replay_write_artifact(
            &moved, &abi_report, input.data(), input.size(),
            REFLECTSAN_RT_NO_VALUE, &moved_artifact, &abi_error) == 1,
        "abi replay moved artifact written");
  check(std::string_view{moved_artifact.sha256} ==
            module_artifact.sha256,
        "moved replay sha unchanged");
  check(std::string_view{moved_artifact.directory} !=
            abi_artifact.directory,
        "moved replay directory changes");

  reflectsan_rt_options empty_now = abi_options;
  std::memset(empty_now.artifact_dir, 0, sizeof(empty_now.artifact_dir));
  reflectsan_rt_replay_artifact failed_artifact;
  memset(&failed_artifact, 0xA5, sizeof(failed_artifact));
  memset(&abi_error, 0x5A, sizeof(abi_error));
  check(reflectsan_rt_replay_write_artifact(
            &empty_now, &abi_report, input.data(), input.size(),
            REFLECTSAN_RT_NO_VALUE, &failed_artifact, &abi_error) == 0,
        "empty artifact dir rejected");
  check(abi_error.code ==
            REFLECTSAN_RT_REPLAY_ARTIFACT_DIR_REQUIRED,
        "empty artifact dir code");
  check(failed_artifact.sha256[0] == '\0' &&
            failed_artifact.directory[0] == '\0',
        "failed artifact cleared");

  const std::filesystem::path file_root = root / "not-a-directory";
  {
    std::ofstream marker{file_root, std::ios::binary | std::ios::trunc};
    marker << "x";
  }
  const std::string file_root_text = file_root.string();
  reflectsan_rt_options blocked = abi_options;
  std::memcpy(blocked.artifact_dir, file_root_text.c_str(),
              file_root_text.size() + 1U);
  memset(&failed_artifact, 0xA5, sizeof(failed_artifact));
  check(reflectsan_rt_replay_write_artifact(
            &blocked, &abi_report, input.data(), input.size(),
            REFLECTSAN_RT_NO_VALUE, &failed_artifact, &abi_error) == 0,
        "filesystem failure rejected");
  check(abi_error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR,
        "filesystem failure code");
  check(std::string_view{abi_error.detail} ==
            "failed to create artifact directory",
        "filesystem failure detail");
  check(failed_artifact.sha256[0] == '\0' &&
            failed_artifact.directory[0] == '\0',
        "filesystem failure artifact cleared");

  const char* const blocked_artifact_files[4] = {
      "input.bin", "report.json", "meta.json", "command.txt"};
  for (const char* blocked_name : blocked_artifact_files) {
    const std::filesystem::path case_root =
        root / (std::string{"blocked-"} + blocked_name);
    std::error_code case_error;
    std::filesystem::create_directories(case_root, case_error);
    check(!case_error, "blocked replay case root created");
    const std::string case_root_text = case_root.string();
    reflectsan_rt_options case_abi_options = abi_options;
    std::memcpy(case_abi_options.artifact_dir, case_root_text.c_str(),
                case_root_text.size() + 1U);
    runtime_options case_module_options =
        module_options_from_abi(case_abi_options);
    case_module_options.artifact_dir = case_root_text;
    const std::filesystem::path case_directory =
        case_root / module_artifact.sha256;
    const std::filesystem::path blocker = case_directory / blocked_name;
    std::error_code blocker_error;
    std::filesystem::create_directories(blocker, blocker_error);
    check(!blocker_error, "blocked replay artifact path created");

    const replay_artifact module_failed = write_replay_artifact(
        case_module_options, module_report, input, input.size());
    check(!module_failed.ok(), "module blocked artifact fails");
    check(module_failed.sha256.empty() &&
              module_failed.directory.empty(),
          "module blocked artifact result cleared");
    reflectsan_rt_replay_artifact abi_blocked_artifact;
    std::memset(&abi_blocked_artifact, 0xA5, sizeof(abi_blocked_artifact));
    std::memset(&abi_error, 0xA5, sizeof(abi_error));
    check(reflectsan_rt_replay_write_artifact(
              &case_abi_options, &abi_report, input.data(), input.size(),
              REFLECTSAN_RT_NO_VALUE, &abi_blocked_artifact,
              &abi_error) == 0,
          "abi blocked artifact fails");
    check(abi_error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR,
          "abi blocked artifact code");
    const std::string expected_detail =
        std::string{"failed to write "} + blocked_name;
    check(view(abi_error.detail) == expected_detail,
          "abi blocked artifact detail");
    check(abi_blocked_artifact.sha256[0] == '\0' &&
              abi_blocked_artifact.directory[0] == '\0',
          "abi blocked artifact outputs cleared");
    check(std::filesystem::is_directory(blocker),
          "blocked replay artifact path remains");
    check(directory_entry_count(case_directory) == 1U,
          "blocked replay directory has only blocker");
    check(directory_entry_count(case_root) == 1U,
          "blocked replay root has no staging leftovers");
  }

  {
    const std::filesystem::path case_root = root / "blocked-final";
    std::error_code case_error;
    std::filesystem::create_directories(case_root, case_error);
    check(!case_error, "blocked final case root created");
    const std::string case_root_text = case_root.string();
    reflectsan_rt_options case_abi_options = abi_options;
    std::memcpy(case_abi_options.artifact_dir, case_root_text.c_str(),
                case_root_text.size() + 1U);
    runtime_options case_module_options =
        module_options_from_abi(case_abi_options);
    case_module_options.artifact_dir = case_root_text;
    const std::filesystem::path final_path =
        case_root / module_artifact.sha256;
    {
      std::ofstream marker{final_path,
                           std::ios::binary | std::ios::trunc};
      marker << "x";
    }
    const replay_artifact module_failed = write_replay_artifact(
        case_module_options, module_report, input, input.size());
    check(!module_failed.ok(), "module blocked final path fails");
    reflectsan_rt_replay_artifact abi_blocked_artifact;
    std::memset(&abi_blocked_artifact, 0xA5, sizeof(abi_blocked_artifact));
    std::memset(&abi_error, 0xA5, sizeof(abi_error));
    check(reflectsan_rt_replay_write_artifact(
              &case_abi_options, &abi_report, input.data(), input.size(),
              REFLECTSAN_RT_NO_VALUE, &abi_blocked_artifact,
              &abi_error) == 0,
          "abi blocked final path fails");
    check(abi_error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR,
          "abi blocked final path code");
    check(view(abi_error.detail) == "failed to create artifact directory",
          "abi blocked final path detail");
    check(abi_blocked_artifact.sha256[0] == '\0' &&
              abi_blocked_artifact.directory[0] == '\0',
          "abi blocked final outputs cleared");
    check(directory_entry_count(case_root) == 1U,
          "blocked final root has no staging leftovers");
  }

#if !defined(_WIN32)
  if (std::filesystem::exists("/dev/full")) {
    const std::filesystem::path case_root = root / "symlink-report";
    std::error_code case_error;
    std::filesystem::create_directories(case_root, case_error);
    check(!case_error, "symlink replay case root created");
    const std::string case_root_text = case_root.string();
    reflectsan_rt_options case_abi_options = abi_options;
    std::memcpy(case_abi_options.artifact_dir, case_root_text.c_str(),
                case_root_text.size() + 1U);
    runtime_options case_module_options =
        module_options_from_abi(case_abi_options);
    case_module_options.artifact_dir = case_root_text;
    const std::filesystem::path case_directory =
        case_root / module_artifact.sha256;
    std::filesystem::create_directories(case_directory, case_error);
    check(!case_error, "symlink replay artifact directory created");
    std::filesystem::create_symlink("/dev/full",
                                    case_directory / "report.json",
                                    case_error);
    check(!case_error, "dev full report symlink created");
    const replay_artifact module_failed = write_replay_artifact(
        case_module_options, module_report, input, input.size());
    check(!module_failed.ok(), "module dev full report fails");
    reflectsan_rt_replay_artifact abi_blocked_artifact;
    std::memset(&abi_blocked_artifact, 0xA5, sizeof(abi_blocked_artifact));
    std::memset(&abi_error, 0xA5, sizeof(abi_error));
    check(reflectsan_rt_replay_write_artifact(
              &case_abi_options, &abi_report, input.data(), input.size(),
              REFLECTSAN_RT_NO_VALUE, &abi_blocked_artifact,
              &abi_error) == 0,
          "abi dev full report fails");
    check(abi_error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR,
          "abi dev full report code");
    check(view(abi_error.detail) == "failed to write report.json",
          "abi dev full report detail");
    check(abi_blocked_artifact.sha256[0] == '\0' &&
              abi_blocked_artifact.directory[0] == '\0',
          "abi dev full outputs cleared");
    check(!std::filesystem::exists(case_directory / "input.bin"),
          "dev full failure leaves no input artifact");
    check(directory_entry_count(case_directory) == 1U,
          "dev full replay directory has only symlink");
    check(directory_entry_count(case_root) == 1U,
          "dev full replay root has no staging leftovers");
  }
#endif

  check(reflectsan_rt_replay_write_artifact(
            &abi_options, &abi_report, nullptr, 1U,
            REFLECTSAN_RT_NO_VALUE, &failed_artifact, &abi_error) == 0,
        "null input with size rejected");
  check(abi_error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT,
        "null input code");

  std::filesystem::remove_all(root, cleanup_error);
}

void compare_witness_state(const reflectsan_rt_witness_state& abi,
                           const char* label) {
  using namespace reflect::sanitize::runtime;
  const auto& module = active_runtime();
  check(abi.checks_checked == module.checks_checked, label);
  check(abi.violations_seen == module.violations_seen, label);
  check((abi.violation_seen != 0U) == module.violation_seen, label);
  check(abi.report.entry_count == module.report.entries().size(), label);
  check(abi.report.dropped_count == module.report.dropped_count(), label);
  const std::string expected = reflect::sanitize::core::render_report_json(
      module.report, mode_name(module.options.selected_mode),
      reflect::sanitize::core::no_value);
  char buffer[8192];
  int complete = 0;
  const size_t length = reflectsan_rt_report_render_fixed(
      &abi.report, buffer, sizeof(buffer), "full", REFLECTSAN_RT_NO_VALUE,
      &complete);
  check(complete == 1, label);
  check(length < sizeof(buffer), label);
  check(std::string_view{buffer, length} == expected, label);
}

void compare_diagnostic(const reflect::sanitize::core::validation_result& module,
                        int abi_valid, const reflectsan_rt_diagnostic& abi,
                        const char* label) {
  check(module.has_value() == (abi_valid != 0), label);
  if (module.has_value() || abi_valid != 0) {
    return;
  }
  const auto& error = module.error();
  check(static_cast<uint16_t>(error.code_id) == abi.code, label);
  check(error.index == abi.index, label);
  check(error.offset == abi.offset, label);
  check(error.length == abi.length, label);
  check(error.limit == abi.limit, label);
  check(error.detail == std::string_view{abi.detail}, label);
}

void test_witness_parity() {
  using namespace reflect::sanitize::core;
  using namespace reflect::sanitize::runtime;

  runtime_options options = build_default_options();
  options.selected_mode = mode::full;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 32U;
  reset_runtime(options);

  reflectsan_rt_witness_state abi;
  check(reflectsan_rt_witness_init(&abi, 32U) == 1, "witness abi init");
  check(reflectsan_rt_witness_init(NULL, 32U) == 0, "witness abi null init");

  check_text_range_witness(16U, 2U, 3U, site_engine_builder_text_view);
  check(reflectsan_rt_witness_text_range(&abi, site_engine_builder_text_view,
                                         16U, 2U, 3U) == 1,
        "abi text range valid");
  compare_witness_state(abi, "witness parity after valid text range");

  check_builder_mark_history_witness(0U, 1U, 1U,
                                     site_engine_builder_make_array_since);
  check(reflectsan_rt_witness_builder_mark_history(
            &abi, site_engine_builder_make_array_since, 0U, 1U, 1U) == 0,
        "abi mark history violation");
  compare_witness_state(abi, "witness parity after mark history violation");

  check_builder_mark_history_witness(0U, 1U, 1U,
                                     site_engine_builder_make_array_since);
  check(reflectsan_rt_witness_builder_mark_history(
            &abi, site_engine_builder_make_array_since, 0U, 1U, 1U) == 0,
        "abi mark history duplicate");
  compare_witness_state(abi, "witness parity after duplicate mark history");

  const std::string_view decoded = "caf\xC3\xA9";
  check_escape_decode_witness(decoded, site_scanner_decode_string);
  check(reflectsan_rt_witness_escape_decode(
            &abi, site_scanner_decode_string, decoded.data(),
            decoded.size()) == 1,
        "abi escape decode valid");

  check_parser_witness(parser_witness{4U, 5U, 0U, 0U},
                       site_parser_run);
  const reflectsan_rt_parser_witness abi_parser = {4U, 5U, 0U, 0U, 0U, 0U,
                                                   1U};
  check(reflectsan_rt_witness_parser(&abi, site_parser_run, &abi_parser) == 0,
        "abi parser violation");

  check_simd_block_witness(simd_block_witness{10U, 6U, 4U, 0xFU, 0x10U},
                           site_scanner_simd_block);
  const reflectsan_rt_simd_block_witness abi_simd = {10U, 6U, 4U, 0xFU,
                                                     0x10U};
  check(reflectsan_rt_witness_simd_block(&abi, site_scanner_simd_block,
                                         &abi_simd) == 0,
        "abi simd violation");

  const std::string_view invalid_utf8{"\xC0\xAF", 2U};
  check_patch_path_witness(invalid_utf8, site_patch_path_token);
  check(reflectsan_rt_witness_patch_path_token(
            &abi, site_patch_path_token, invalid_utf8.data(),
            invalid_utf8.size()) == 0,
        "abi patch path violation");

  constexpr std::size_t uint32_max =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  check_builder_pool_class_witness(17U, 0U, 16U, 19U,
                                   site_engine_builder_pool_class);
  check(reflectsan_rt_witness_builder_pool_class(
            &abi, site_engine_builder_pool_class, 17U, 0U, 16U, 19U) == 0,
        "abi pool class violation");

  check_builder_size_witness(uint32_max, 1U, site_engine_builder_size);
  check(reflectsan_rt_witness_builder_size(
            &abi, site_engine_builder_size, uint32_max, 1U) == 0,
        "abi builder size violation");

  check_builder_node_index_witness(8U, 8U, site_engine_builder_push);
  check(reflectsan_rt_witness_builder_node_index(
            &abi, site_engine_builder_push, 8U, 8U) == 0,
        "abi builder node index violation");

  check_ondemand_token_pointer_witness(3U, 3U,
                                       site_ondemand_token_pointer);
  check(reflectsan_rt_witness_ondemand_token_pointer(
            &abi, site_ondemand_token_pointer, 3U, 3U) == 0,
        "abi ondemand pointer violation");
  check_ondemand_token_index_witness(3U, 3U, site_ondemand_token_index);
  check(reflectsan_rt_witness_ondemand_token_index(
            &abi, site_ondemand_token_index, 3U, 3U) == 0,
        "abi ondemand index violation");
  check_ondemand_depth_walk_witness(3U, 2U, 3U, site_ondemand_depth_walk);
  check(reflectsan_rt_witness_ondemand_depth_walk(
            &abi, site_ondemand_depth_walk, 3U, 2U, 3U) == 0,
        "abi ondemand depth violation");

  check_stream_segment_witness(10U, 8U, 12U, site_stream_segment_bounds);
  check(reflectsan_rt_witness_stream_segment(
            &abi, site_stream_segment_bounds, 10U, 8U, 12U) == 0,
        "abi stream segment violation");
  check_stream_rebase_witness(10U, 8U, 5U, site_stream_rebase);
  check(reflectsan_rt_witness_stream_rebase(
            &abi, site_stream_rebase, 10U, 8U, 5U) == 0,
        "abi stream rebase violation");
  check_patch_frame_next_witness(4U, 5U, site_patch_frame_next);
  check(reflectsan_rt_witness_patch_frame_next(
            &abi, site_patch_frame_next, 4U, 5U) == 0,
        "abi patch frame violation");
  check_patch_node_witness(9U, site_patch_copy_node);
  check(reflectsan_rt_witness_patch_node(&abi, site_patch_copy_node, 9U) == 0,
        "abi patch node violation");
  check_utf8_witness("\xED\xA0\x80", site_ondemand_decode_token);
  check(reflectsan_rt_witness_utf8(&abi, site_ondemand_decode_token,
                                   "\xED\xA0\x80", 3U) == 0,
        "abi utf8 violation");
  check_escape_decode_witness("\xC0\xAF", site_scanner_decode_string);
  check(reflectsan_rt_witness_escape_decode(&abi, site_scanner_decode_string,
                                            "\xC0\xAF", 2U) == 0,
        "abi escape decode violation");
  compare_witness_state(abi, "witness parity after all violations");

  check(reflectsan_rt_witness_parser(&abi, site_parser_run, NULL) == 0,
        "abi null parser witness rejected");
  check(reflectsan_rt_witness_simd_block(&abi, site_scanner_simd_block,
                                         NULL) == 0,
        "abi null simd witness rejected");
  check_stream_segment_witness(10U, 8U, 12U, site_stream_segment_bounds);
  check(reflectsan_rt_witness_stream_segment(&abi,
                                             site_stream_segment_bounds,
                                             10U, 8U, 12U) == 0,
        "abi duplicate stream segment");
  compare_witness_state(abi, "witness parity after rejects");

  reflectsan_rt_diagnostic diagnostic;
  compare_diagnostic(check_builder_mark_history(1U, 5U, 3U),
                     reflectsan_rt_witness_check_builder_mark_history(
                         1U, 5U, 3U, &diagnostic),
                     diagnostic, "mark history diagnostic parity");
  compare_diagnostic(check_builder_mark_history(4U, 4U, 4U),
                     reflectsan_rt_witness_check_builder_mark_history(
                         4U, 4U, 4U, &diagnostic),
                     diagnostic, "mark history valid parity");
  compare_diagnostic(check_escape_decode("\xC0\xAF"),
                     reflectsan_rt_witness_check_escape_decode(
                         "\xC0\xAF", 2U, &diagnostic),
                     diagnostic, "escape decode diagnostic parity");
  compare_diagnostic(check_utf8("\xED\xA0\x80"),
                     reflectsan_rt_witness_check_utf8("\xED\xA0\x80", 3U,
                                                      &diagnostic),
                     diagnostic, "utf8 diagnostic parity");
  compare_diagnostic(check_builder_pool_class(17U, 0U, 16U, 19U),
                     reflectsan_rt_witness_check_builder_pool_class(
                         17U, 0U, 16U, 19U, &diagnostic),
                     diagnostic, "pool class diagnostic parity");
  compare_diagnostic(check_builder_size(uint32_max, 1U),
                     reflectsan_rt_witness_check_builder_size(
                         uint32_max, 1U, &diagnostic),
                     diagnostic, "builder size diagnostic parity");
  compare_diagnostic(check_builder_node_index(8U, 8U),
                     reflectsan_rt_witness_check_builder_node_index(
                         8U, 8U, &diagnostic),
                     diagnostic, "builder node diagnostic parity");
  compare_diagnostic(check_parser(parser_witness{4U, 5U, 0U, 0U}),
                     reflectsan_rt_witness_check_parser(&abi_parser,
                                                        &diagnostic),
                     diagnostic, "parser diagnostic parity");
  compare_diagnostic(check_ondemand_depth_walk(3U, 2U, 3U),
                     reflectsan_rt_witness_check_ondemand_depth_walk(
                         3U, 2U, 3U, &diagnostic),
                     diagnostic, "ondemand depth diagnostic parity");
  compare_diagnostic(check_simd_block(simd_block_witness{10U, 6U, 4U, 0xFU,
                                                         0x10U}),
                     reflectsan_rt_witness_check_simd_block(&abi_simd,
                                                            &diagnostic),
                     diagnostic, "simd diagnostic parity");
  compare_diagnostic(check_patch_path_token(invalid_utf8),
                     reflectsan_rt_witness_check_patch_path_token(
                         invalid_utf8.data(), invalid_utf8.size(),
                         &diagnostic),
                     diagnostic, "patch path diagnostic parity");

  reset_runtime(build_default_options());
}

void test_invalid_enum_and_mode_rejection() {
  using namespace reflect::sanitize::core;
  check(static_cast<code>(REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION) ==
            code::shadow_invalid_region,
        "invalid region code parity");
  check(static_cast<code>(REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND) ==
            code::shadow_invalid_provenance_kind,
        "invalid provenance kind code parity");
  check(code_name(code::shadow_invalid_region) == "shadow_invalid_region",
        "invalid region core name");
  check(code_name(code::shadow_invalid_provenance_kind) ==
            "shadow_invalid_provenance_kind",
        "invalid provenance kind core name");

  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  check(reflectsan_rt_shadow_init(&state, 32U, 0x1000U) == 1,
        "invalid enum shadow init");
  check(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, 5, 1U, 1U, -1, 0U, 0U, 0U, 0U,
            &diag) == nullptr,
        "out-of-range region rejected");
  check(diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION,
        "out-of-range region code");
  check(diag.index == REFLECTSAN_RT_NO_VALUE &&
            diag.offset == REFLECTSAN_RT_NO_VALUE &&
            diag.length == REFLECTSAN_RT_NO_VALUE && diag.limit == 5U,
        "out-of-range region diagnostic fields");
  check(view(diag.detail) == "allocation region is out of range",
        "out-of-range region detail");
  check(reflectsan_rt_shadow_record_count(&state) == 0U,
        "out-of-range region leaves state unchanged");
  check(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, -1, 1U, 1U, -1, 0U, 0U, 0U, 0U,
            &diag) == nullptr &&
            diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION,
        "negative region rejected");

  int32_t node = 7;
  check(reflectsan_rt_shadow_append_provenance(
            &state, 6, 3U, -1, &node, &diag) == 0,
        "out-of-range provenance kind rejected");
  check(node == -1, "out-of-range provenance node output");
  check(diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND,
        "out-of-range provenance kind code");
  check(diag.index == REFLECTSAN_RT_NO_VALUE &&
            diag.offset == REFLECTSAN_RT_NO_VALUE &&
            diag.length == REFLECTSAN_RT_NO_VALUE && diag.limit == 6U,
        "out-of-range provenance diagnostic fields");
  check(view(diag.detail) == "provenance kind is out of range",
        "out-of-range provenance detail");
  check(reflectsan_rt_shadow_provenance_count(&state) == 0U,
        "out-of-range provenance leaves state unchanged");
  check(reflectsan_rt_shadow_append_provenance(
            &state, -1, 3U, -1, &node, &diag) == 0 &&
            diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND,
        "negative provenance kind rejected");

  check(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1,
            0U, 0U, 0U, 0U, &diag) != nullptr,
        "valid region still accepted");
  check(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_COPY, 3U, -1, &node,
            &diag) == 1 && node == 0,
        "valid provenance kind still accepted");

  reflectsan_rt_options options;
  check(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                       &options) == 1,
        "invalid mode options defaults");
  reflectsan_rt_report_state report;
  check(reflectsan_rt_report_init(&report, 2U) == 1,
        "invalid mode report init");
  const int invalid_modes[] = {-1, 4, 99};
  for (const int invalid_mode : invalid_modes) {
    options.mode = invalid_mode;
    char buffer[512];
    std::memset(buffer, 0xA5, sizeof(buffer));
    int complete = -1;
    check(reflectsan_rt_replay_canonical_options(
              &options, buffer, sizeof(buffer), &complete) == 0U,
          "invalid mode canonical options rejected");
    check(complete == 0, "invalid mode canonical complete");
    check(static_cast<unsigned char>(buffer[0]) == 0xA5U &&
              static_cast<unsigned char>(buffer[sizeof(buffer) - 1U]) ==
                  0xA5U,
          "invalid mode canonical buffer untouched");
    std::memset(buffer, 0xA5, sizeof(buffer));
    complete = -1;
    check(reflectsan_rt_replay_command(&options, buffer, sizeof(buffer),
                                       &complete) == 0U,
          "invalid mode command rejected");
    check(complete == 0, "invalid mode command complete");
    check(static_cast<unsigned char>(buffer[0]) == 0xA5U &&
              static_cast<unsigned char>(buffer[sizeof(buffer) - 1U]) ==
                  0xA5U,
          "invalid mode command buffer untouched");
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    std::memset(sha, 0xA5, sizeof(sha));
    check(reflectsan_rt_replay_sha256(&options, "x", 1U, sha,
                                      sizeof(sha)) == 0,
          "invalid mode sha rejected");
    check(static_cast<unsigned char>(sha[0]) == 0xA5U &&
              static_cast<unsigned char>(sha[sizeof(sha) - 1U]) == 0xA5U,
          "invalid mode sha untouched");
    std::memset(buffer, 0xA5, sizeof(buffer));
    complete = -1;
    check(reflectsan_rt_replay_render_meta_fixed(
              &options, &report, 1U, "abc", buffer, sizeof(buffer),
              &complete) == 0U,
          "invalid mode meta fixed rejected");
    check(complete == 0, "invalid mode meta complete");
    check(static_cast<unsigned char>(buffer[0]) == 0xA5U &&
              static_cast<unsigned char>(buffer[sizeof(buffer) - 1U]) ==
                  0xA5U,
          "invalid mode meta buffer untouched");
    parity_stream_context stream;
    check(reflectsan_rt_replay_write_meta_json(
              &options, &report, 1U, "abc", parity_stream_write,
              &stream) == 0,
          "invalid mode meta stream rejected");
    check(stream.data.empty(), "invalid mode meta stream has no output");
    reflectsan_rt_replay_artifact artifact;
    std::memset(&artifact, 0xA5, sizeof(artifact));
    reflectsan_rt_replay_error error;
    std::memset(&error, 0xA5, sizeof(error));
    check(reflectsan_rt_replay_write_artifact(
              &options, &report, "x", 1U, REFLECTSAN_RT_NO_VALUE,
              &artifact, &error) == 0,
          "invalid mode artifact rejected");
    check(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT,
          "invalid mode artifact error code");
    check(view(error.detail) == "invalid mode",
          "invalid mode artifact error detail");
    check(artifact.sha256[0] == '\0' && artifact.directory[0] == '\0',
          "invalid mode artifact outputs cleared");
  }
  options.mode = REFLECTSAN_RT_MODE_FULL;
  char buffer[512];
  int complete = -1;
  check(reflectsan_rt_replay_canonical_options(
            &options, buffer, sizeof(buffer), &complete) > 0U &&
            complete == 1,
        "valid mode restored");
}

void test_witness_allocation_failure() {
#if defined(REFLECTSAN_TEST_WRAP_NEW)
  using namespace reflect::sanitize::runtime;
  runtime_options options = build_default_options();
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 16U;

  reset_runtime(options);
  parity_allocation_count = 0U;
  parity_fail_allocation = parity_fail_none;
  check_builder_mark_witness(5U, 2U, site_engine_builder_push);
  const std::size_t allocation_count = parity_allocation_count;
  check(allocation_count > 0U, "witness reporting allocates");
  {
    const runtime_state& state = active_runtime();
    check(state.checks_checked == 1U, "baseline witness check counted");
    check(state.violations_seen == 1U, "baseline witness violation counted");
    check(state.report.entries().size() == 1U,
          "baseline witness report entry retained");
    const std::string rendered = render_active_report_json(0U);
    check(rendered.find("\"error_count\":1") != std::string::npos,
          "baseline witness rendered report has entry");
  }

  for (std::size_t fail_index = 0U; fail_index < allocation_count;
       ++fail_index) {
    reset_runtime(options);
    bool threw = false;
    parity_allocation_count = 0U;
    parity_fail_allocation = fail_index;
    try {
      check_builder_mark_witness(5U, 2U, site_engine_builder_push);
    } catch (...) {
      threw = true;
    }
    parity_fail_allocation = parity_fail_none;
    check(!threw, "witness hook absorbs report allocation failure");
    const runtime_state& state = active_runtime();
    check(state.checks_checked == 1U, "witness check counted after failure");
    check(state.violations_seen == 1U,
          "witness violation counted after failure");
    check(state.report.entries().empty(),
          "failed report entry not retained");
    const std::string rendered = render_active_report_json(0U);
    check(rendered.find("\"error_count\":0") != std::string::npos,
          "failed report entry leaves clean rendered report");
  }

  reset_runtime(options);
  check_builder_mark_witness(5U, 2U, site_engine_builder_push);
  parity_allocation_count = 0U;
  parity_fail_allocation = 0U;
  check_builder_mark_witness(5U, 2U, site_engine_builder_text_view);
  parity_fail_allocation = parity_fail_none;
  {
    const runtime_state& state = active_runtime();
    check(state.report.entries().size() == 1U,
          "existing report entry retained after failed add");
    check(state.report.entries().front().site_id ==
              site_engine_builder_push,
          "retained report entry is the first violation");
  }
  reset_runtime(build_default_options());
#endif
}

}  // namespace

#if defined(REFLECTSAN_TEST_WRAP_NEW)
extern "C" void* __real__Znwm(std::size_t size);
extern "C" void* __wrap__Znwm(std::size_t size) {
  const std::size_t index = parity_allocation_count++;
  if (index == parity_fail_allocation) {
    parity_fail_allocation = parity_fail_none;
    throw std::bad_alloc{};
  }
  return __real__Znwm(size);
}
#endif

int main() {
  test_metadata();
  test_sites();
  test_options();
  test_shadow_state();
  test_shadow_reuse_parity();
  test_invalid_enum_and_mode_rejection();
  test_report_state();
  test_replay_metadata_and_hash();
  test_replay_artifact_writer();
  test_witness_parity();
  test_witness_allocation_failure();
  if (failures != 0) {
    std::fprintf(stderr, "%d ABI parity check(s) failed\n", failures);
    return 1;
  }
  std::printf("reflectsan_rt ABI parity checks passed\n");
  return 0;
}
