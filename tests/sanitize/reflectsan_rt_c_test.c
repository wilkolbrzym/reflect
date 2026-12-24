#include "reflectsan_rt.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(condition)                                                     \
  do {                                                                       \
    if (!(condition)) {                                                      \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
      ++failures;                                                            \
    }                                                                        \
  } while (0)

static void test_metadata(void) {
  CHECK(reflectsan_rt_abi_version() == REFLECTSAN_RT_ABI_VERSION);
  CHECK(strcmp(reflectsan_rt_tool_version(), "0.1.0") == 0);
  CHECK(strcmp(reflectsan_rt_report_schema(), "reflectsan.report.v1") == 0);
  CHECK(strcmp(reflectsan_rt_replay_schema(), "reflectsan.replay.v1") == 0);
  CHECK(strcmp(reflectsan_rt_mode_name(REFLECTSAN_RT_MODE_FAST), "fast") == 0);
  CHECK(strcmp(reflectsan_rt_mode_name(REFLECTSAN_RT_MODE_FULL), "full") == 0);
  CHECK(strcmp(reflectsan_rt_mode_name(REFLECTSAN_RT_MODE_FUZZ), "fuzz") == 0);
  CHECK(strcmp(reflectsan_rt_mode_name(REFLECTSAN_RT_MODE_CI), "ci") == 0);
  CHECK(strcmp(reflectsan_rt_mode_name((reflectsan_rt_mode)99), "unknown") == 0);

  reflectsan_rt_mode mode = REFLECTSAN_RT_MODE_FULL;
  CHECK(reflectsan_rt_parse_mode("fast", &mode) == 1);
  CHECK(mode == REFLECTSAN_RT_MODE_FAST);
  CHECK(reflectsan_rt_parse_mode("full", &mode) == 1);
  CHECK(mode == REFLECTSAN_RT_MODE_FULL);
  CHECK(reflectsan_rt_parse_mode("fuzz", &mode) == 1);
  CHECK(mode == REFLECTSAN_RT_MODE_FUZZ);
  CHECK(reflectsan_rt_parse_mode("ci", &mode) == 1);
  CHECK(mode == REFLECTSAN_RT_MODE_CI);
  mode = REFLECTSAN_RT_MODE_FULL;
  CHECK(reflectsan_rt_parse_mode("turbo", &mode) == 0);
  CHECK(mode == REFLECTSAN_RT_MODE_FULL);
  CHECK(reflectsan_rt_parse_mode(NULL, &mode) == 0);
  CHECK(reflectsan_rt_parse_mode("full", NULL) == 0);

  CHECK(reflectsan_rt_mode_compatible(REFLECTSAN_RT_MODE_FAST,
                                      REFLECTSAN_RT_MODE_FAST) == 1);
  CHECK(reflectsan_rt_mode_compatible(REFLECTSAN_RT_MODE_FAST,
                                      REFLECTSAN_RT_MODE_FULL) == 0);
  CHECK(reflectsan_rt_mode_compatible(REFLECTSAN_RT_MODE_FULL,
                                      REFLECTSAN_RT_MODE_FAST) == 1);
  CHECK(reflectsan_rt_mode_compatible(REFLECTSAN_RT_MODE_FULL,
                                      REFLECTSAN_RT_MODE_CI) == 1);
  CHECK(reflectsan_rt_mode_compatible(REFLECTSAN_RT_MODE_FUZZ,
                                      REFLECTSAN_RT_MODE_FULL) == 1);
  CHECK(reflectsan_rt_mode_compatible((reflectsan_rt_mode)99,
                                      REFLECTSAN_RT_MODE_FAST) == 0);
}

static void test_sites(void) {
  const char* path = "src/engine/engine.cppm";
  const char* function = "reflect::engine::builder::finish";
  const char* check_class = "dom";
  const uint64_t key =
      reflectsan_rt_site_key(path, 1606U, 1U, function, check_class, 0U);
  const uint32_t id =
      reflectsan_rt_site_id(path, 1606U, 1U, function, check_class, 0U);
  CHECK(key == 4938493500667538117ULL);
  CHECK(id == 877930345U);
  CHECK(reflectsan_rt_site_key(path, 1606U, 1U, function, check_class, 1U) !=
        key);
  CHECK(reflectsan_rt_site_key("", 0U, 0U, "", "", 0U) ==
        reflectsan_rt_site_key(NULL, 0U, 0U, NULL, NULL, 0U));

  CHECK(reflectsan_rt_site_manifest_count() ==
        REFLECTSAN_RT_SITE_MANIFEST_COUNT);
  const reflectsan_rt_site_descriptor* manifest =
      reflectsan_rt_site_manifest();
  CHECK(manifest != NULL);
  CHECK(reflectsan_rt_site_manifest_valid() == 1);
  uint32_t previous = 0;
  for (size_t index = 0; index < REFLECTSAN_RT_SITE_MANIFEST_COUNT; ++index) {
    const reflectsan_rt_site_descriptor* descriptor = &manifest[index];
    CHECK(descriptor->site_key ==
          reflectsan_rt_site_key(descriptor->file, descriptor->line,
                                 descriptor->column, descriptor->function,
                                 descriptor->check_class, 0U));
    CHECK(descriptor->site_id ==
          reflectsan_rt_site_id(descriptor->file, descriptor->line,
                                descriptor->column, descriptor->function,
                                descriptor->check_class, 0U));
    CHECK(descriptor->site_id > previous);
    previous = descriptor->site_id;
    CHECK(strcmp(descriptor->proof_status, "checked") == 0);
    CHECK(descriptor->proof_rule[0] == '\0');
    CHECK(strcmp(descriptor->witness_class, "reflect_witness") == 0);
    const reflectsan_rt_site_descriptor* found =
        reflectsan_rt_site_find(descriptor->site_id);
    CHECK(found == descriptor);
  }
  const reflectsan_rt_site_descriptor* found =
      reflectsan_rt_site_find(id);
  CHECK(found != NULL);
  if (found != NULL) {
    CHECK(found->site_key == key);
    CHECK(strcmp(found->file, path) == 0);
    CHECK(found->line == 1606U);
    CHECK(found->column == 1U);
    CHECK(strcmp(found->function, function) == 0);
    CHECK(strcmp(found->check_class, check_class) == 0);
  }
  CHECK(reflectsan_rt_site_find(0U) == NULL);
}

static void test_options(void) {
  CHECK(reflectsan_rt_compiled_default_mode() == REFLECTSAN_RT_MODE_FULL);
  CHECK(reflectsan_rt_compiled_default_quarantine_bytes() == 1048576U);
  CHECK(reflectsan_rt_compiled_default_report_limit() == 256U);

  reflectsan_rt_options options;
  memset(&options, 0xA5, sizeof(options));
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FAST,
                                       &options) == 1);
  CHECK(options.mode == REFLECTSAN_RT_MODE_FAST);
  CHECK(options.quarantine_bytes == 0U);
  CHECK(options.report_limit == 256U);
  CHECK(options.continue_mode == 0U);
  CHECK(options.exit_on_error == 1U);
  CHECK(options.symbolize == 0U);
  CHECK(options.flush_each_report == 0U);
  CHECK(options.unsigned_overflow == 0U);
  CHECK(options.artifact_dir[0] == '\0');
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                       &options) == 1);
  CHECK(options.quarantine_bytes == 1048576U);
  CHECK(reflectsan_rt_options_defaults((reflectsan_rt_mode)99,
                                       &options) == 0);
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL, NULL) == 0);

  reflectsan_rt_option_error error;
  memset(&options, 0x5A, sizeof(options));
  reflectsan_rt_options sentinel = options;
  CHECK(reflectsan_rt_parse_options(
            "mode=full, quarantine_bytes=4096, report_limit=8, "
            "continue_mode=true, exit_on_error=false, symbolize=true, "
            "flush_each_report=true",
            &options, &error) == 1);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_OK);
  CHECK(error.key[0] == '\0');
  CHECK(error.detail[0] == '\0');
  CHECK(options.mode == REFLECTSAN_RT_MODE_FULL);
  CHECK(options.quarantine_bytes == 4096U);
  CHECK(options.report_limit == 8U);
  CHECK(options.continue_mode == 1U);
  CHECK(options.exit_on_error == 0U);
  CHECK(options.symbolize == 1U);
  CHECK(options.flush_each_report == 1U);
  CHECK(options.unsigned_overflow == 0U);
  CHECK(options.artifact_dir[0] == '\0');

  CHECK(reflectsan_rt_parse_options("mode=fast", &options, &error) == 1);
  CHECK(options.mode == REFLECTSAN_RT_MODE_FAST);
  CHECK(options.quarantine_bytes == 0U);
  CHECK(options.exit_on_error == 1U);

  CHECK(reflectsan_rt_parse_options(
            "mode=full unsigned_overflow=true", &options, &error) == 1);
  CHECK(options.unsigned_overflow == 1U);
  CHECK(reflectsan_rt_parse_options(
            "mode=fuzz artifact_dir=/tmp/reports", &options, &error) == 1);
  CHECK(options.mode == REFLECTSAN_RT_MODE_FUZZ);
  CHECK(strcmp(options.artifact_dir, "/tmp/reports") == 0);
  CHECK(reflectsan_rt_parse_options(
            "mode=full artifact_dir=/tmp/a artifact_dir=/tmp/a", &options,
            &error) == 1);
  CHECK(strcmp(options.artifact_dir, "/tmp/a") == 0);

  options = sentinel;
  CHECK(reflectsan_rt_parse_options("mode=fuzz", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_ARTIFACT_DIR_REQUIRED);
  CHECK(strcmp(error.key, "artifact_dir") == 0);
  CHECK(strcmp(error.detail, "fuzz mode requires artifact_dir") == 0);
  CHECK(memcmp(&options, &sentinel, sizeof(options)) == 0);

  CHECK(reflectsan_rt_parse_options("seed=1", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_SEED_NOT_SUPPORTED);
  CHECK(strcmp(error.key, "seed") == 0);
  CHECK(reflectsan_rt_parse_options("turbo=1", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_UNKNOWN_KEY);
  CHECK(strcmp(error.key, "turbo") == 0);
  CHECK(reflectsan_rt_parse_options("mode=fast unsigned_overflow=true",
                                    &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
  CHECK(strcmp(error.key, "unsigned_overflow") == 0);
  CHECK(reflectsan_rt_parse_options("mode=full mode=fast", &options,
                                    &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_DUPLICATE_CONFLICTING_KEY);
  CHECK(strcmp(error.key, "mode") == 0);
  CHECK(reflectsan_rt_parse_options("mode=full continue_mode=maybe",
                                    &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.key, "continue_mode") == 0);
  CHECK(reflectsan_rt_parse_options("report_limit=0", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.key, "report_limit") == 0);
  CHECK(reflectsan_rt_parse_options("mode", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_MISSING_VALUE);
  CHECK(reflectsan_rt_parse_options("mode=", &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_MISSING_VALUE);
  CHECK(strcmp(error.key, "mode") == 0);
  CHECK(reflectsan_rt_parse_options("quarantine_bytes=99999999999999999999",
                                    &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.key, "quarantine_bytes") == 0);
  CHECK(reflectsan_rt_parse_options("mode=full artifact_dir=/tmp/a\001b",
                                    &options, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.key, "artifact_dir") == 0);
  CHECK(reflectsan_rt_parse_options(NULL, &options, &error) == 0);
  CHECK(reflectsan_rt_parse_options("mode=full", NULL, &error) == 0);
}

int main(void) {
  test_metadata();
  test_sites();
  test_options();
  if (failures != 0) {
    fprintf(stderr, "%d C ABI check(s) failed\n", failures);
    return 1;
  }
  printf("reflectsan_rt C ABI checks passed\n");
  return 0;
}
