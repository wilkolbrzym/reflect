#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "reflectsan_rt.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if !defined(_WIN32)
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures = 0;

_Static_assert(REFLECTSAN_RT_ABI_VERSION == 2U,
               "C ABI version must be 2");

#define CHECK(condition)                                                     \
  do {                                                                       \
    if (!(condition)) {                                                      \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
      ++failures;                                                            \
    }                                                                        \
  } while (0)

static int expected_default_mode(void) {
#ifdef REFLECTSAN_TEST_MODE
  reflectsan_rt_mode mode = REFLECTSAN_RT_MODE_FULL;
  if (reflectsan_rt_parse_mode(REFLECTSAN_TEST_MODE, &mode) != 1) {
    fprintf(stderr, "invalid REFLECTSAN_TEST_MODE\n");
    ++failures;
  }
  return (int)mode;
#else
  return (int)REFLECTSAN_RT_MODE_FULL;
#endif
}

static int compiled_default_is_fast(void) {
  return expected_default_mode() == (int)REFLECTSAN_RT_MODE_FAST;
}

static size_t expected_default_quarantine_bytes(void) {
#ifdef REFLECTSAN_TEST_QUARANTINE_BYTES
  return (size_t)REFLECTSAN_TEST_QUARANTINE_BYTES;
#else
  return 1048576U;
#endif
}

static size_t expected_default_report_limit(void) {
#ifdef REFLECTSAN_TEST_REPORT_LIMIT
  return (size_t)REFLECTSAN_TEST_REPORT_LIMIT;
#else
  return 256U;
#endif
}

static int abi_version_compatible(uint32_t expected_version,
                                  uint32_t actual_version) {
  return expected_version == actual_version;
}

#if !defined(_WIN32)
static int make_replay_test_root(char* out, size_t capacity,
                                 const char* tag) {
  const long pid = (long)getpid();
  unsigned int attempt;
  for (attempt = 0U; attempt < 1000U; ++attempt) {
    const int written = snprintf(out, capacity, "/tmp/reflectsan-rt-%s-%ld-%u",
                                 tag, pid, attempt);
    if (written <= 0 || (size_t)written >= capacity) {
      return 0;
    }
    if (mkdir(out, 0700) == 0) {
      return 1;
    }
    if (errno != EEXIST) {
      return 0;
    }
  }
  return 0;
}

static int replay_test_path_exists(const char* path) {
  struct stat status;
  return stat(path, &status) == 0;
}

static int replay_test_path_is_dir(const char* path) {
  struct stat status;
  return stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

static int replay_test_path_is_regular(const char* path) {
  struct stat status;
  return stat(path, &status) == 0 && S_ISREG(status.st_mode);
}

static size_t replay_test_directory_entries(const char* path) {
  DIR* directory = opendir(path);
  size_t count = 0U;
  struct dirent* entry;
  if (directory == NULL) {
    return (size_t)-1;
  }
  while ((entry = readdir(directory)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 ||
        strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    ++count;
  }
  closedir(directory);
  return count;
}
#endif

static void test_metadata(void) {
  CHECK(REFLECTSAN_RT_ABI_VERSION == 2U);
  CHECK(reflectsan_rt_abi_version() == REFLECTSAN_RT_ABI_VERSION);
  CHECK(reflectsan_rt_abi_version() == 2U);
  CHECK(abi_version_compatible(REFLECTSAN_RT_ABI_VERSION,
                               reflectsan_rt_abi_version()) == 1);
  CHECK(abi_version_compatible(1U, reflectsan_rt_abi_version()) == 0);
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
  CHECK(reflectsan_rt_compiled_default_mode() == expected_default_mode());
  CHECK(reflectsan_rt_compiled_default_quarantine_bytes() ==
        expected_default_quarantine_bytes());
  CHECK(reflectsan_rt_compiled_default_report_limit() ==
        expected_default_report_limit());

  reflectsan_rt_options options;
  memset(&options, 0xA5, sizeof(options));
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FAST,
                                       &options) == 1);
  CHECK(options.mode == REFLECTSAN_RT_MODE_FAST);
  CHECK(options.quarantine_bytes == 0U);
  CHECK(options.report_limit == expected_default_report_limit());
  CHECK(options.continue_mode == 0U);
  CHECK(options.exit_on_error == 1U);
  CHECK(options.symbolize == 0U);
  CHECK(options.flush_each_report == 0U);
  CHECK(options.unsigned_overflow == 0U);
  CHECK(options.artifact_dir[0] == '\0');
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                       &options) == 1);
  CHECK(options.quarantine_bytes == expected_default_quarantine_bytes());
  CHECK(reflectsan_rt_options_defaults((reflectsan_rt_mode)99,
                                       &options) == 0);
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL, NULL) == 0);

  reflectsan_rt_option_error error;
  memset(&options, 0x5A, sizeof(options));
  reflectsan_rt_options sentinel = options;
  if (compiled_default_is_fast()) {
    CHECK(reflectsan_rt_parse_options(
              "mode=full, quarantine_bytes=4096, report_limit=8, "
              "continue_mode=true, exit_on_error=false, symbolize=true, "
              "flush_each_report=true",
              &options, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
    CHECK(strcmp(error.key, "mode") == 0);
    CHECK(memcmp(&options, &sentinel, sizeof(options)) == 0);

    CHECK(reflectsan_rt_parse_options("mode=fast", &options, &error) == 1);
    CHECK(options.mode == REFLECTSAN_RT_MODE_FAST);
    CHECK(options.quarantine_bytes == 0U);
    CHECK(options.exit_on_error == 1U);

    CHECK(reflectsan_rt_parse_options(
              "mode=full unsigned_overflow=true", &options, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
    CHECK(strcmp(error.key, "mode") == 0);
    CHECK(reflectsan_rt_parse_options(
              "mode=fuzz artifact_dir=/tmp/reports", &options, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
    CHECK(strcmp(error.key, "mode") == 0);
    CHECK(reflectsan_rt_parse_options(
              "mode=full artifact_dir=/tmp/a artifact_dir=/tmp/a", &options,
              &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
    CHECK(strcmp(error.key, "mode") == 0);
  } else {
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
  }

  options = sentinel;
  CHECK(reflectsan_rt_parse_options("mode=fuzz", &options, &error) == 0);
  if (compiled_default_is_fast()) {
    CHECK(error.code == REFLECTSAN_RT_CONFIG_MODE_MISMATCH);
    CHECK(strcmp(error.key, "mode") == 0);
  } else {
    CHECK(error.code == REFLECTSAN_RT_CONFIG_ARTIFACT_DIR_REQUIRED);
    CHECK(strcmp(error.key, "artifact_dir") == 0);
    CHECK(strcmp(error.detail, "fuzz mode requires artifact_dir") == 0);
  }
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
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.detail, "text and out must not be null") == 0);
  CHECK(reflectsan_rt_parse_options("mode=full", NULL, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_CONFIG_INVALID_VALUE);
  CHECK(strcmp(error.detail, "text and out must not be null") == 0);
}

static void check_diag(const reflectsan_rt_diagnostic* diag, uint16_t code,
                       size_t index, size_t offset, size_t length,
                       size_t limit, const char* detail) {
  CHECK(diag->code == code);
  CHECK(diag->index == index);
  CHECK(diag->offset == offset);
  CHECK(diag->length == length);
  CHECK(diag->limit == limit);
  CHECK(strcmp(diag->detail, detail) == 0);
}

static void test_shadow_names(void) {
  CHECK(strcmp(reflectsan_rt_region_name(REFLECTSAN_RT_REGION_HEAP),
               "heap") == 0);
  CHECK(strcmp(reflectsan_rt_region_name(REFLECTSAN_RT_REGION_STACK),
               "stack") == 0);
  CHECK(strcmp(reflectsan_rt_region_name(REFLECTSAN_RT_REGION_GLOBAL),
               "global") == 0);
  CHECK(strcmp(reflectsan_rt_region_name(REFLECTSAN_RT_REGION_ARENA),
               "arena") == 0);
  CHECK(strcmp(reflectsan_rt_region_name(REFLECTSAN_RT_REGION_RETURN_SLOT),
               "return_slot") == 0);
  CHECK(strcmp(reflectsan_rt_region_name((reflectsan_rt_region_kind)99),
               "unknown") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_LIVE), "live") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_FREED), "freed") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_QUARANTINED),
               "quarantined") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_RECYCLED), "recycled") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_SCOPE_LEFT),
               "scope_left") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   REFLECTSAN_RT_ALLOCATION_FRAME_RETURNED),
               "frame_returned") == 0);
  CHECK(strcmp(reflectsan_rt_allocation_state_name(
                   (reflectsan_rt_allocation_state)99), "unknown") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_ALLOC), "alloc") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_FREE), "free") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_SCOPE), "scope") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_ARENA), "arena") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_EPOCH), "epoch") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   REFLECTSAN_RT_PROVENANCE_COPY), "copy") == 0);
  CHECK(strcmp(reflectsan_rt_provenance_kind_name(
                   (reflectsan_rt_provenance_kind)99), "unknown") == 0);
}

static void test_shadow_invalid_enums(void) {
  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  int32_t node = 7;
  CHECK(reflectsan_rt_shadow_init(&state, 32U, 0x1000U) == 1);

  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, 5, 1U, 1U, -1, 0U, 0U, 0U, 0U,
            &diag) == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION,
             REFLECTSAN_RT_NO_VALUE, REFLECTSAN_RT_NO_VALUE,
             REFLECTSAN_RT_NO_VALUE, 5U,
             "allocation region is out of range");
  CHECK(reflectsan_rt_shadow_record_count(&state) == 0U);

  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0U, 8U, 99, 1U, 1U, -1, 0U, 0U, 0U, 0U,
            &diag) == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION,
             REFLECTSAN_RT_NO_VALUE, REFLECTSAN_RT_NO_VALUE,
             REFLECTSAN_RT_NO_VALUE, 5U,
             "allocation region is out of range");

  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, -1, 1U, 1U, -1, 0U, 0U, 0U, 0U,
            &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION);
  CHECK(strcmp(diag.detail, "allocation region is out of range") == 0);
  CHECK(reflectsan_rt_shadow_record_count(&state) == 0U);

  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1,
            0U, 0U, 0U, 0U, &diag) != NULL);
  CHECK(reflectsan_rt_shadow_record_count(&state) == 1U);
  CHECK(diag.code == 0U);

  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, 6, 3U, -1, &node, &diag) == 0);
  CHECK(node == -1);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND,
             REFLECTSAN_RT_NO_VALUE, REFLECTSAN_RT_NO_VALUE,
             REFLECTSAN_RT_NO_VALUE, 6U,
             "provenance kind is out of range");
  CHECK(reflectsan_rt_shadow_provenance_count(&state) == 0U);

  node = 9;
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, -1, 3U, -1, &node, &diag) == 0);
  CHECK(node == -1);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND);
  CHECK(reflectsan_rt_shadow_provenance_count(&state) == 0U);

  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_COPY, 3U, -1, &node,
            &diag) == 1);
  CHECK(node == 0);
  CHECK(reflectsan_rt_shadow_provenance_count(&state) == 1U);
  CHECK(diag.code == 0U);
}

static void test_shadow_lifecycle(void) {
  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  uint8_t value = 0;
  CHECK(reflectsan_rt_shadow_init(&state, 32U, 0x1000U) == 1);
  CHECK(reflectsan_rt_shadow_init(NULL, 32U, 0x1000U) == 0);
  CHECK(reflectsan_rt_shadow_record_count(&state) == 0U);
  CHECK(reflectsan_rt_shadow_quarantine_count(&state) == 0U);
  CHECK(reflectsan_rt_shadow_quarantine_bytes(&state) == 0U);
  CHECK(reflectsan_rt_shadow_provenance_count(&state) == 0U);
  CHECK(reflectsan_rt_shadow_record_count(NULL) == 0U);
  CHECK(reflectsan_rt_shadow_value(NULL, 0x1000U, &value) == 0);
  CHECK(reflectsan_rt_shadow_value(&state, 0x9000U, &value) == 0);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1000U, &value) == 1);
  CHECK(value == REFLECTSAN_RT_SHADOW_REDZONE);

  const reflectsan_rt_allocation_record* record =
      reflectsan_rt_shadow_allocate(NULL, 0x1000U, 8U,
                                    REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1,
                                    0U, 0U, 0U, 0U, &diag);
  CHECK(record == NULL);
  record = reflectsan_rt_shadow_allocate(
      &state, 0U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1, 0U, 0U, 0U,
      0U, &diag);
  CHECK(record == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS,
             REFLECTSAN_RT_NO_VALUE, 0U, 8U, REFLECTSAN_RT_NO_VALUE,
             "allocation base must not be null");
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1001U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_MISALIGNED_ACCESS);
  record = reflectsan_rt_shadow_allocate(
      &state, 0x9000U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 1U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_RUNTIME_SHADOW_WINDOW_OVERFLOW,
             REFLECTSAN_RT_NO_VALUE, 0x9000U, 8U, 32768U,
             "allocation is outside the shadow window");

  record = reflectsan_rt_shadow_allocate(
      &state, 0x1000U, 16U, REFLECTSAN_RT_REGION_HEAP, 7U, 100U, -1, 0U,
      0U, 0U, 0U, &diag);
  CHECK(record != NULL);
  if (record != NULL) {
    CHECK(record->id == 1U);
    CHECK(record->base == 0x1000U);
    CHECK(record->size == 16U);
    CHECK(record->region == REFLECTSAN_RT_REGION_HEAP);
    CHECK(record->state == REFLECTSAN_RT_ALLOCATION_LIVE);
    CHECK(record->generation == 1U);
    CHECK(record->allocator_tag == 7U);
    CHECK(record->alloc_site_id == 100U);
    CHECK(record->free_site_id == 0U);
    CHECK(record->provenance == -1);
  }
  CHECK(reflectsan_rt_shadow_record_count(&state) == 1U);
  CHECK(reflectsan_rt_shadow_record_by_id(&state, 1U) == record);
  CHECK(reflectsan_rt_shadow_record_by_id(&state, 99U) == NULL);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1000U, &value) == 1 && value == 0U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1008U, &value) == 1 && value == 0U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1010U, &value) == 1 &&
        value == REFLECTSAN_RT_SHADOW_REDZONE);

  record = reflectsan_rt_shadow_allocate(
      &state, 0x1008U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 2U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_OVERLAPPING_ALLOCATION, 0U,
             0x1008U, 8U, 16U, "allocation overlaps an occupied record");
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1020U, 0U, REFLECTSAN_RT_REGION_HEAP, 1U, 3U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record != NULL && record->size == 0U);
  CHECK(reflectsan_rt_shadow_record_count(&state) == 2U);
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1008U, 0U, REFLECTSAN_RT_REGION_HEAP, 1U, 4U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_OVERLAPPING_ALLOCATION);
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1010U, 0U, REFLECTSAN_RT_REGION_HEAP, 1U, 5U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_OVERLAPPING_ALLOCATION);
  CHECK(reflectsan_rt_shadow_record_count(&state) == 2U);

  reflectsan_rt_access_query query;
  memset(&query, 0, sizeof(query));
  query.address = 0x1000U;
  query.size = 16U;
  query.alignment = 8U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record != NULL && record->id == 1U);
  query.address = 0x100FU;
  query.size = 2U;
  query.alignment = 1U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_SHADOW_OUT_OF_BOUNDS,
             REFLECTSAN_RT_NO_VALUE, 0x100FU, 2U, 16U,
             "access range exceeds the allocation");
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 3U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_MISALIGNED_ACCESS);
  query.address = 0U;
  query.alignment = 1U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS);
  query.address = 0x5000U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_UNMAPPED_ACCESS);
  query.address = 0x1010U;
  query.size = 0U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record != NULL && record->id == 1U);
  query.address = 0x1011U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_UNMAPPED_ACCESS);

  record = reflectsan_rt_shadow_free(&state, 0U, 7U, 20U, &diag);
  CHECK(record == NULL && diag.code == REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS);
  record = reflectsan_rt_shadow_free(&state, 0x1004U, 7U, 20U, &diag);
  CHECK(record == NULL && diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_FREE);
  record = reflectsan_rt_shadow_free(&state, 0x1000U, 9U, 20U, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_MISMATCHED_FREE);
  CHECK(diag.limit == 7U);
  record = reflectsan_rt_shadow_free(&state, 0x1000U, 7U, 20U, &diag);
  CHECK(record != NULL);
  if (record != NULL) {
    CHECK(record->state == REFLECTSAN_RT_ALLOCATION_QUARANTINED);
    CHECK(record->free_site_id == 20U);
  }
  CHECK(reflectsan_rt_shadow_quarantine_count(&state) == 1U);
  CHECK(reflectsan_rt_shadow_quarantine_bytes(&state) == 16U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1000U, &value) == 1 &&
        value == REFLECTSAN_RT_SHADOW_QUARANTINED);
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 1U;
  record = reflectsan_rt_shadow_check_access(&state, &query, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_QUARANTINE_ACCESS);
  record = reflectsan_rt_shadow_free(&state, 0x1000U, 7U, 21U, &diag);
  CHECK(record == NULL &&
        diag.code == REFLECTSAN_RT_CODE_SHADOW_DOUBLE_FREE);
  CHECK(diag.length == 16U);
  CHECK(diag.limit == REFLECTSAN_RT_ALLOCATION_QUARANTINED);
  CHECK(reflectsan_rt_shadow_check_generation(&state, 0x1000U, 1U, &diag) ==
        1);
  CHECK(reflectsan_rt_shadow_check_generation(&state, 0x1000U, 2U, &diag) ==
        0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION);
  CHECK(diag.limit == 1U);
  CHECK(reflectsan_rt_shadow_check_generation(&state, 0x5000U, 1U, &diag) ==
        0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION);
  CHECK(diag.index == REFLECTSAN_RT_NO_VALUE);
}

static void test_shadow_scope_and_frame(void) {
  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  uint8_t value = 0;
  size_t changed = 99U;
  CHECK(reflectsan_rt_shadow_init(&state, 64U, 0x1000U) == 1);
  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1000U, 8U, REFLECTSAN_RT_REGION_STACK, 1U, 10U, -1,
            5U, 9U, 0U, 0U, &diag) != NULL);
  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1008U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 11U, -1,
            5U, 9U, 0U, 0U, &diag) != NULL);
  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1010U, 8U, REFLECTSAN_RT_REGION_RETURN_SLOT, 1U, 12U,
            -1, 0U, 11U, 0U, 0U, &diag) != NULL);
  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1018U, 8U, REFLECTSAN_RT_REGION_STACK, 1U, 13U, -1,
            0U, 11U, 0U, 0U, &diag) != NULL);
  CHECK(reflectsan_rt_shadow_free(&state, 0x1000U, 1U, 20U, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_INVALID_FREE);
  CHECK(diag.index == 0U);

  CHECK(reflectsan_rt_shadow_leave_scope(&state, 5U, &changed, &diag) == 1);
  CHECK(changed == 1U);
  CHECK(reflectsan_rt_shadow_leave_scope(&state, 5U, &changed, &diag) == 1);
  CHECK(changed == 0U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1000U, &value) == 1 &&
        value == REFLECTSAN_RT_SHADOW_SCOPE_LEFT);
  reflectsan_rt_access_query query;
  memset(&query, 0, sizeof(query));
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 1U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_SCOPE);
  query.address = 0x1008U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) != NULL);

  CHECK(reflectsan_rt_shadow_return_frame(&state, 11U, &changed, &diag) == 1);
  CHECK(changed == 2U);
  CHECK(reflectsan_rt_shadow_return_frame(&state, 11U, &changed, &diag) == 1);
  CHECK(changed == 0U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1010U, &value) == 1 &&
        value == REFLECTSAN_RT_SHADOW_FRAME_RETURNED);
  query.address = 0x1010U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_RETURN);
  query.address = 0x1018U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_RETURN);
  CHECK(reflectsan_rt_shadow_leave_scope(&state, 5U, &changed, &diag) == 1);
  CHECK(changed == 0U);
}

static void test_shadow_provenance_and_arena(void) {
  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  int32_t node = 99;
  CHECK(reflectsan_rt_shadow_init(&state, 64U, 0x1000U) == 1);
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_ALLOC, 100U, -1, &node,
            &diag) == 1);
  CHECK(node == 0);
  int32_t copy_node = -1;
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_COPY, 101U, 0, &copy_node,
            &diag) == 1);
  CHECK(copy_node == 1);
  int32_t other_node = -1;
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_ALLOC, 200U, -1, &other_node,
            &diag) == 1);
  CHECK(other_node == 2);
  CHECK(reflectsan_rt_shadow_provenance_count(&state) == 3U);
  CHECK(state.provenance[1].depth == 1U);
  CHECK(state.provenance[1].parent == 0);
  CHECK(state.provenance[1].kind == REFLECTSAN_RT_PROVENANCE_COPY);
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_COPY, 1U, 99, &node, &diag) ==
        0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);
  int32_t previous = 0;
  for (uint32_t depth = 1U; depth < 16U; ++depth) {
    int32_t next = -1;
    CHECK(reflectsan_rt_shadow_append_provenance(
              &state, REFLECTSAN_RT_PROVENANCE_COPY, depth, previous, &next,
              &diag) == 1);
    previous = next;
  }
  CHECK(reflectsan_rt_shadow_append_provenance(
            &state, REFLECTSAN_RT_PROVENANCE_COPY, 30U, previous, &node,
            &diag) == 0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);
  CHECK(diag.offset == (size_t)previous);
  CHECK(diag.limit == 16U);

  const reflectsan_rt_allocation_record* record =
      reflectsan_rt_shadow_allocate(
          &state, 0x1000U, 16U, REFLECTSAN_RT_REGION_HEAP, 1U, 10U, 0, 0U,
          0U, 0U, 0U, &diag);
  CHECK(record != NULL);
  reflectsan_rt_access_query query;
  memset(&query, 0, sizeof(query));
  query.address = 0x1000U;
  query.size = 8U;
  query.alignment = 1U;
  query.provenance = 1;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) != NULL);
  query.provenance = 2;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);
  query.provenance = 500;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);
  query.provenance = -1;
  query.expected_generation = 9U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION);

  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1020U, 8U, REFLECTSAN_RT_REGION_ARENA, 2U, 11U, 0,
            0U, 0U, 3U, 7U, &diag) != NULL);
  memset(&query, 0, sizeof(query));
  query.address = 0x1020U;
  query.size = 8U;
  query.alignment = 1U;
  query.arena_id = 3U;
  query.arena_epoch = 7U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) != NULL);
  query.arena_id = 4U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);
  query.arena_id = 3U;
  query.arena_epoch = 8U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_ARENA_EPOCH_MISMATCH);
  CHECK(diag.limit == 7U);
  CHECK(reflectsan_rt_shadow_allocate(
            &state, 0x1040U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 12U, 77,
            0U, 0U, 0U, 0U, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH);

  reflectsan_rt_shadow_state small;
  CHECK(reflectsan_rt_shadow_init(&small, 16U, 0x1000U) == 1);
  for (size_t index = 0; index < REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY;
       ++index) {
    int32_t appended = -1;
    CHECK(reflectsan_rt_shadow_append_provenance(
              &small, REFLECTSAN_RT_PROVENANCE_ALLOC, (uint32_t)index, -1,
              &appended, &diag) == 1);
    CHECK(appended == (int32_t)index);
  }
  int32_t overflow = -1;
  CHECK(reflectsan_rt_shadow_append_provenance(
            &small, REFLECTSAN_RT_PROVENANCE_ALLOC, 1U, -1, &overflow,
            &diag) == 0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_RUNTIME_PROVENANCE_OVERFLOW);
  CHECK(diag.index == REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY);
  CHECK(diag.limit == REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY);
  CHECK(overflow == -1);
}

static void test_shadow_quarantine_and_capacity(void) {
  reflectsan_rt_shadow_state state;
  reflectsan_rt_diagnostic diag;
  uint8_t value = 0;
  CHECK(reflectsan_rt_shadow_init(&state, 0U, 0x1000U) == 1);
  const reflectsan_rt_allocation_record* record =
      reflectsan_rt_shadow_allocate(
          &state, 0x1000U, 8U, REFLECTSAN_RT_REGION_HEAP, 2U, 1U, -1, 0U,
          0U, 0U, 0U, &diag);
  CHECK(record != NULL && record->state == REFLECTSAN_RT_ALLOCATION_LIVE);
  record = reflectsan_rt_shadow_free(&state, 0x1000U, 2U, 2U, &diag);
  CHECK(record != NULL && record->state == REFLECTSAN_RT_ALLOCATION_FREED);
  CHECK(reflectsan_rt_shadow_quarantine_count(&state) == 0U);
  CHECK(reflectsan_rt_shadow_quarantine_bytes(&state) == 0U);
  CHECK(reflectsan_rt_shadow_value(&state, 0x1000U, &value) == 1 &&
        value == REFLECTSAN_RT_SHADOW_REDZONE);
  reflectsan_rt_access_query query;
  memset(&query, 0, sizeof(query));
  query.address = 0x1000U;
  query.size = 1U;
  query.alignment = 1U;
  CHECK(reflectsan_rt_shadow_check_access(&state, &query, &diag) == NULL);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_FREE);

  CHECK(reflectsan_rt_shadow_init(&state, 8U, 0x1000U) == 1);
  for (size_t index = 0; index < REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY;
       ++index) {
    record = reflectsan_rt_shadow_allocate(
        &state, 0x1000U + index * 8U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U,
        (uint32_t)index, -1, 0U, 0U, 0U, 0U, &diag);
    CHECK(record != NULL);
    CHECK(record->id == index + 1U);
  }
  CHECK(reflectsan_rt_shadow_record_count(&state) ==
        REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY);
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1200U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 99U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record == NULL);
  check_diag(&diag, REFLECTSAN_RT_CODE_RUNTIME_ALLOCATION_TABLE_OVERFLOW,
             64U, 0x1200U, 8U, 64U,
             "allocation table capacity is exhausted");
  for (size_t index = 0; index < REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY;
       ++index) {
    CHECK(reflectsan_rt_shadow_free(&state, 0x1000U + index * 8U, 1U,
                                    (uint32_t)(100U + index), &diag) != NULL);
  }
  CHECK(reflectsan_rt_shadow_quarantine_count(&state) == 1U);
  CHECK(reflectsan_rt_shadow_quarantine_bytes(&state) == 8U);
  CHECK(state.records[0].state == REFLECTSAN_RT_ALLOCATION_RECYCLED);
  CHECK(state.records[0].generation == 2U);
  CHECK(state.records[63].state == REFLECTSAN_RT_ALLOCATION_QUARANTINED);
  record = reflectsan_rt_shadow_allocate(
      &state, 0x1200U, 8U, REFLECTSAN_RT_REGION_HEAP, 1U, 99U, -1, 0U, 0U,
      0U, 0U, &diag);
  CHECK(record != NULL);
  if (record != NULL) {
    CHECK(record->id == 65U);
    CHECK(record->generation == 3U);
    CHECK(record->base == 0x1200U);
  }
  CHECK(reflectsan_rt_shadow_record_count(&state) ==
        REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY);
  CHECK(reflectsan_rt_shadow_check_generation(&state, 0x1000U, 1U, &diag) ==
        0);
  CHECK(diag.code == REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION);
  CHECK(reflectsan_rt_shadow_check_generation(&state, 0x1200U, 3U, &diag) ==
        1);
}

struct report_stream_capture {
  char data[4096];
  size_t size;
  int reject_after;
};

static int capture_report_chunk(void* context, const char* data,
                                size_t size) {
  struct report_stream_capture* capture = context;
  if (capture->reject_after >= 0 &&
      capture->size + size > (size_t)capture->reject_after) {
    return 0;
  }
  if (capture->size + size > sizeof(capture->data)) {
    return 0;
  }
  memcpy(capture->data + capture->size, data, size);
  capture->size += size;
  return 1;
}

static void test_report_state(void) {
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_REFLECT),
               "reflect") == 0);
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_ADDRESS),
               "address") == 0);
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_TEMPORAL),
               "temporal") == 0);
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_ARITHMETIC),
               "arithmetic") == 0);
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_TYPE),
               "type") == 0);
  CHECK(strcmp(reflectsan_rt_category_name(REFLECTSAN_RT_CATEGORY_CONFIG),
               "config") == 0);
  CHECK(strcmp(reflectsan_rt_category_name((reflectsan_rt_category)99),
               "unknown") == 0);
  CHECK(reflectsan_rt_category_of(1000U) == REFLECTSAN_RT_CATEGORY_REFLECT);
  CHECK(reflectsan_rt_category_of(1999U) == REFLECTSAN_RT_CATEGORY_REFLECT);
  CHECK(reflectsan_rt_category_of(2000U) == REFLECTSAN_RT_CATEGORY_ADDRESS);
  CHECK(reflectsan_rt_category_of(3000U) == REFLECTSAN_RT_CATEGORY_TEMPORAL);
  CHECK(reflectsan_rt_category_of(4000U) == REFLECTSAN_RT_CATEGORY_ARITHMETIC);
  CHECK(reflectsan_rt_category_of(5000U) == REFLECTSAN_RT_CATEGORY_TYPE);
  CHECK(reflectsan_rt_category_of(6000U) == REFLECTSAN_RT_CATEGORY_CONFIG);
  CHECK(reflectsan_rt_category_of(65535U) == REFLECTSAN_RT_CATEGORY_CONFIG);
  CHECK(strcmp(reflectsan_rt_code_name(1001U), "text_range_out_of_bounds") ==
        0);
  CHECK(strcmp(reflectsan_rt_code_name(1027U), "unknown") != 0);
  CHECK(strcmp(reflectsan_rt_code_name(9999U), "unknown") == 0);

  reflectsan_rt_report_state state;
  memset(&state, 0xA5, sizeof(state));
  CHECK(reflectsan_rt_report_init(NULL, 8U) == 0);
  CHECK(reflectsan_rt_report_init(&state, 1000U) == 1);
  CHECK(reflectsan_rt_report_limit(&state) ==
        REFLECTSAN_RT_REPORT_ENTRY_CAPACITY);
  CHECK(reflectsan_rt_report_entry_count(&state) == 0U);
  CHECK(reflectsan_rt_report_dropped_count(&state) == 0U);
  CHECK(reflectsan_rt_report_entry_at(&state, 0U) == NULL);
  CHECK(reflectsan_rt_report_entry_at(NULL, 0U) == NULL);
  CHECK(reflectsan_rt_report_entry_count(NULL) == 0U);
  CHECK(reflectsan_rt_report_dropped_count(NULL) == 0U);
  CHECK(reflectsan_rt_report_limit(NULL) == 0U);

  reflectsan_rt_provenance_entry provenance[2];
  memset(provenance, 0, sizeof(provenance));
  provenance[0].kind = "alloc";
  provenance[0].site_id = 9U;
  provenance[0].detail = "root";
  provenance[1].kind = NULL;
  provenance[1].site_id = 10U;
  provenance[1].detail = NULL;
  reflectsan_rt_report_error error;
  memset(&error, 0, sizeof(error));
  error.code = 1001U;
  error.index = REFLECTSAN_RT_NO_VALUE;
  error.offset = 2U;
  error.length = 3U;
  error.limit = 5U;
  error.path = "p";
  error.detail = "d";
  error.provenance = provenance;
  error.provenance_count = 2U;
  reflectsan_rt_report_location location;
  location.file = "a.c";
  location.line = 4U;
  location.column = 5U;
  location.function = "f";

  CHECK(reflectsan_rt_report_add(NULL, 42U, 7U, &error, &location) == 0);
  CHECK(reflectsan_rt_report_add(&state, 42U, 7U, NULL, &location) == 0);
  CHECK(reflectsan_rt_report_init(&state, 2U) == 1);
  CHECK(reflectsan_rt_report_limit(&state) == 2U);
  CHECK(reflectsan_rt_report_add(&state, 42U, 7U, &error, &location) == 1);
  CHECK(reflectsan_rt_report_add(&state, 42U, 7U, &error, &location) == 0);
  CHECK(reflectsan_rt_report_dropped_count(&state) == 1U);
  const reflectsan_rt_report_entry* entry =
      reflectsan_rt_report_entry_at(&state, 0U);
  CHECK(entry != NULL);
  if (entry != NULL) {
    CHECK(entry->sequence == 0U);
    CHECK(entry->thread_id == 7U);
    CHECK(entry->site_id == 42U);
    CHECK(entry->code == 1001U);
    CHECK(entry->index == REFLECTSAN_RT_NO_VALUE);
    CHECK(entry->offset == 2U);
    CHECK(entry->length == 3U);
    CHECK(entry->limit == 5U);
    CHECK(strcmp(entry->file, "a.c") == 0);
    CHECK(entry->line == 4U);
    CHECK(entry->column == 5U);
    CHECK(strcmp(entry->function, "f") == 0);
    CHECK(strcmp(entry->path, "p") == 0);
    CHECK(strcmp(entry->detail, "d") == 0);
    CHECK(entry->provenance_count == 2U);
    CHECK(entry->provenance[0].site_id == 9U);
    CHECK(strcmp(entry->provenance[0].kind, "alloc") == 0);
    CHECK(strcmp(entry->provenance[0].detail, "root") == 0);
    CHECK(entry->provenance[1].site_id == 10U);
    CHECK(entry->provenance[1].kind[0] == '\0');
    CHECK(entry->provenance[1].detail[0] == '\0');
  }
  error.code = 1002U;
  error.provenance_count = 0U;
  CHECK(reflectsan_rt_report_add(&state, 43U, 7U, &error, NULL) == 1);
  error.code = 1003U;
  CHECK(reflectsan_rt_report_add(&state, 44U, 7U, &error, &location) == 0);
  CHECK(reflectsan_rt_report_dropped_count(&state) == 2U);
  CHECK(reflectsan_rt_report_entry_count(&state) == 2U);
  CHECK(reflectsan_rt_report_entry_at(&state, 1U) != NULL);
  CHECK(reflectsan_rt_report_entry_at(&state, 2U) == NULL);
  if (reflectsan_rt_report_entry_at(&state, 1U) != NULL) {
    CHECK(reflectsan_rt_report_entry_at(&state, 1U)->sequence == 1U);
    CHECK(reflectsan_rt_report_entry_at(&state, 1U)->file[0] == '\0');
    CHECK(reflectsan_rt_report_entry_at(&state, 1U)->function[0] == '\0');
  }
}

static void test_report_default_limit_capacity(void) {
  const size_t default_limit = reflectsan_rt_compiled_default_report_limit();
  const size_t capacity =
      (size_t)REFLECTSAN_RT_REPORT_ENTRY_CAPACITY;
  const size_t expected_limit =
      default_limit < capacity ? default_limit : capacity;
  CHECK(default_limit >= 1U);
  CHECK(expected_limit <= capacity);
  CHECK(capacity == 32U);

  reflectsan_rt_report_state state;
  memset(&state, 0x5A, sizeof(state));
  CHECK(reflectsan_rt_report_init(&state, default_limit) == 1);
  CHECK(reflectsan_rt_report_limit(&state) == expected_limit);

  const unsigned entry_total = 40U;
  for (unsigned index = 0U; index < entry_total; ++index) {
    reflectsan_rt_report_error error;
    memset(&error, 0, sizeof(error));
    error.code = (uint16_t)(1000U + index);
    error.index = index;
    error.offset = REFLECTSAN_RT_NO_VALUE;
    error.length = REFLECTSAN_RT_NO_VALUE;
    error.limit = REFLECTSAN_RT_NO_VALUE;
    error.detail = "probe";
    CHECK(reflectsan_rt_report_add(&state, 1U, 0U, &error, NULL) ==
          (index < expected_limit ? 1 : 0));
  }
  const size_t expected_entries =
      expected_limit < entry_total ? expected_limit : entry_total;
  CHECK(reflectsan_rt_report_entry_count(&state) == expected_entries);
  CHECK(reflectsan_rt_report_dropped_count(&state) ==
        (size_t)entry_total - expected_entries);
  CHECK(reflectsan_rt_report_limit(&state) <= capacity);
}

static void test_report_rendering(void) {
  reflectsan_rt_report_state state;
  const char* expected =
      "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
      "\"input_size\":10,\"error_count\":1,\"dropped_count\":0,"
      "\"errors\":[{\"sequence\":0,\"thread_id\":7,\"site_id\":42,"
      "\"category\":\"reflect\",\"code\":1001,"
      "\"name\":\"text_range_out_of_bounds\",\"index\":null,\"offset\":2,"
      "\"length\":3,\"limit\":5,\"file\":\"a.c\",\"line\":4,\"column\":5,"
      "\"function\":\"f\",\"path\":\"p\",\"detail\":\"d \\\"x\\\"\\n\","
      "\"provenance\":[{\"kind\":\"alloc\",\"site_id\":9,"
      "\"detail\":\"root\"}]}]}\n";
  CHECK(reflectsan_rt_report_init(&state, 1U) == 1);
  reflectsan_rt_provenance_entry provenance;
  provenance.kind = "alloc";
  provenance.site_id = 9U;
  provenance.detail = "root";
  reflectsan_rt_report_error error;
  memset(&error, 0, sizeof(error));
  error.code = 1001U;
  error.index = REFLECTSAN_RT_NO_VALUE;
  error.offset = 2U;
  error.length = 3U;
  error.limit = 5U;
  error.path = "p";
  error.detail = "d \"x\"\n";
  error.provenance = &provenance;
  error.provenance_count = 1U;
  reflectsan_rt_report_location location;
  location.file = "a.c";
  location.line = 4U;
  location.column = 5U;
  location.function = "f";
  CHECK(reflectsan_rt_report_add(&state, 42U, 7U, &error, &location) == 1);

  char buffer[512];
  int complete = -1;
  size_t length = reflectsan_rt_report_render_fixed(
      &state, buffer, sizeof(buffer), "full", 10U, &complete);
  CHECK(length == strlen(expected));
  CHECK(complete == 1);
  CHECK(memcmp(buffer, expected, length) == 0);

  char small[8];
  memset(small, 0xA5, sizeof(small));
  complete = -1;
  length = reflectsan_rt_report_render_fixed(&state, small, 5U, "full", 10U,
                                             &complete);
  CHECK(length == strlen(expected));
  CHECK(complete == 0);
  CHECK(memcmp(small, expected, 5U) == 0);
  CHECK(small[5] == (char)0xA5);
  complete = -1;
  CHECK(reflectsan_rt_report_render_fixed(&state, NULL, 0U, "full", 10U,
                                          &complete) == strlen(expected));
  CHECK(complete == 0);
  complete = -1;
  CHECK(reflectsan_rt_report_render_fixed(&state, buffer, sizeof(buffer),
                                          NULL, 10U, &complete) == 0U);
  CHECK(complete == 0);
  complete = -1;
  CHECK(reflectsan_rt_report_render_fixed(NULL, buffer, sizeof(buffer),
                                          "full", 10U, &complete) == 0U);

  struct report_stream_capture capture;
  memset(&capture, 0, sizeof(capture));
  capture.reject_after = -1;
  CHECK(reflectsan_rt_report_write_json(&state, "full", 10U,
                                        capture_report_chunk, &capture) == 1);
  CHECK(capture.size == strlen(expected));
  CHECK(memcmp(capture.data, expected, capture.size) == 0);
  memset(&capture, 0, sizeof(capture));
  capture.reject_after = 8;
  CHECK(reflectsan_rt_report_write_json(&state, "full", 10U,
                                        capture_report_chunk, &capture) == 0);
  CHECK(reflectsan_rt_report_write_json(&state, "full", 10U, NULL, NULL) ==
        0);
  CHECK(reflectsan_rt_report_write_json(NULL, "full", 10U,
                                        capture_report_chunk, &capture) == 0);
  CHECK(reflectsan_rt_report_write_json(&state, NULL, 10U,
                                        capture_report_chunk, &capture) == 0);

  CHECK(reflectsan_rt_report_init(&state, 4U) == 1);
  const char* empty_expected =
      "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"ci\","
      "\"input_size\":null,\"error_count\":0,\"dropped_count\":0,"
      "\"errors\":[]}\n";
  complete = -1;
  length = reflectsan_rt_report_render_fixed(
      &state, buffer, sizeof(buffer), "ci", REFLECTSAN_RT_NO_VALUE,
      &complete);
  CHECK(length == strlen(empty_expected));
  CHECK(complete == 1);
  CHECK(memcmp(buffer, empty_expected, length) == 0);
}

static void test_report_utf8_escaping(void) {
  reflectsan_rt_report_state state;
  CHECK(reflectsan_rt_report_init(&state, 1U) == 1);
  reflectsan_rt_report_error error;
  memset(&error, 0, sizeof(error));
  error.code = 1001U;
  error.index = REFLECTSAN_RT_NO_VALUE;
  error.offset = REFLECTSAN_RT_NO_VALUE;
  error.length = REFLECTSAN_RT_NO_VALUE;
  error.limit = REFLECTSAN_RT_NO_VALUE;
  error.detail = "caf\xC3\xA9 \x80";
  CHECK(reflectsan_rt_report_add(&state, 1U, 0U, &error, NULL) == 1);
  char buffer[512];
  int complete = -1;
  const size_t length = reflectsan_rt_report_render_fixed(
      &state, buffer, sizeof(buffer) - 1U, "full", REFLECTSAN_RT_NO_VALUE,
      &complete);
  CHECK(complete == 1);
  CHECK(length < sizeof(buffer));
  buffer[length] = '\0';
  CHECK(strstr(buffer, "\"detail\":\"caf\xC3\xA9 \\u0080\"") != NULL);
  CHECK(strstr(buffer, "\\u00c3\\u00a9") == NULL);
}

static void test_replay_helpers(void) {
  reflectsan_rt_options options;
  CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                       &options) == 1);
  char full_canonical[256];
  const int canonical_length = snprintf(
      full_canonical, sizeof(full_canonical),
      "continue_mode=false;exit_on_error=true;flush_each_report=false;"
      "mode=full;quarantine_bytes=%zu;report_limit=%zu;"
      "symbolize=false;unsigned_overflow=false;",
      expected_default_quarantine_bytes(), expected_default_report_limit());
  CHECK(canonical_length > 0);
  CHECK((size_t)canonical_length < sizeof(full_canonical));
  char buffer[512];
  int complete = -1;
  size_t length = reflectsan_rt_replay_canonical_options(
      &options, buffer, sizeof(buffer), &complete);
  CHECK(length == strlen(full_canonical));
  CHECK(complete == 1);
  CHECK(memcmp(buffer, full_canonical, length) == 0);

  char small[8];
  memset(small, 0xA5, sizeof(small));
  complete = -1;
  length = reflectsan_rt_replay_canonical_options(&options, small, 5U,
                                                   &complete);
  CHECK(length == strlen(full_canonical));
  CHECK(complete == 0);
  CHECK(memcmp(small, full_canonical, 5U) == 0);
  CHECK(small[5] == (char)0xA5);
  complete = -1;
  CHECK(reflectsan_rt_replay_canonical_options(&options, NULL, 0U,
                                               &complete) ==
        strlen(full_canonical));
  CHECK(complete == 0);
  complete = -1;
  CHECK(reflectsan_rt_replay_canonical_options(NULL, buffer,
                                               sizeof(buffer),
                                               &complete) == 0U);
  CHECK(complete == 0);

  char full_command[512];
  const int command_length = snprintf(
      full_command, sizeof(full_command),
      "reflectsan replay --mode full --options \"%s\" "
      "--input input.bin --report report.json",
      full_canonical);
  CHECK(command_length > 0);
  CHECK((size_t)command_length < sizeof(full_command));
  complete = -1;
  length = reflectsan_rt_replay_command(&options, buffer, sizeof(buffer),
                                        &complete);
  CHECK(length == strlen(full_command));
  CHECK(complete == 1);
  CHECK(memcmp(buffer, full_command, length) == 0);

  reflectsan_rt_option_error option_error;
  if (compiled_default_is_fast()) {
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_CI,
                                         &options) == 1);
    options.quarantine_bytes = 4096U;
    options.report_limit = 8U;
    options.continue_mode = 1U;
    options.exit_on_error = 0U;
    options.symbolize = 1U;
    options.flush_each_report = 1U;
    options.unsigned_overflow = 1U;
  } else {
    CHECK(reflectsan_rt_parse_options(
              "mode=ci quarantine_bytes=4096 report_limit=8 "
              "continue_mode=true exit_on_error=false symbolize=true "
              "flush_each_report=true unsigned_overflow=true "
              "artifact_dir=/tmp/artifacts",
              &options, &option_error) == 1);
  }
  const char* ci_canonical =
      "continue_mode=true;exit_on_error=false;flush_each_report=true;"
      "mode=ci;quarantine_bytes=4096;report_limit=8;symbolize=true;"
      "unsigned_overflow=true;";
  complete = -1;
  length = reflectsan_rt_replay_canonical_options(
      &options, buffer, sizeof(buffer), &complete);
  CHECK(length == strlen(ci_canonical));
  CHECK(complete == 1);
  CHECK(memcmp(buffer, ci_canonical, length) == 0);
  CHECK(strstr(buffer, "artifact_dir") == NULL);
  complete = -1;
  length = reflectsan_rt_replay_command(&options, buffer, sizeof(buffer),
                                        &complete);
  CHECK(complete == 1);
  buffer[length] = '\0';
  CHECK(strstr(buffer, "reflectsan replay --mode ci --options \"") != NULL);
  CHECK(strstr(buffer, "--input input.bin --report report.json") != NULL);

  reflectsan_rt_options hash_options;
  reflectsan_rt_option_error hash_error;
  if (compiled_default_is_fast()) {
    memset(&hash_options, 0, sizeof(hash_options));
    hash_options.mode = REFLECTSAN_RT_MODE_FULL;
    hash_options.quarantine_bytes = 1048576U;
    hash_options.report_limit = 256U;
    hash_options.exit_on_error = 1U;
  } else {
    CHECK(reflectsan_rt_parse_options(
              "mode=full quarantine_bytes=1048576 report_limit=256",
              &hash_options, &hash_error) == 1);
  }
  char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
  memset(sha, 0xA5, sizeof(sha));
  CHECK(reflectsan_rt_replay_sha256(&hash_options, "{\"bad\":1}", 9U, sha,
                                    sizeof(sha)) == 1);
  CHECK(strcmp(sha,
               "05acb699b1c5a71106ba73d91b051ac79256afc087af2c80df224b98"
               "6a4834af") == 0);
  char empty_sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
  CHECK(reflectsan_rt_replay_sha256(&hash_options, NULL, 0U, empty_sha,
                                    sizeof(empty_sha)) == 1);
  CHECK(strcmp(empty_sha,
               "09d55703e8386484aa8d87d2020396df8430d834e0df5c292f55c40d"
               "3dc4a230") == 0);
  CHECK(reflectsan_rt_replay_sha256(&hash_options, "", 0U, empty_sha,
                                    sizeof(empty_sha)) == 1);
  char unchanged[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
  memset(unchanged, 0x5A, sizeof(unchanged));
  CHECK(reflectsan_rt_replay_sha256(&hash_options, NULL, 1U, unchanged,
                                    sizeof(unchanged)) == 0);
  CHECK((unsigned char)unchanged[0] == 0x5AU);
  CHECK(reflectsan_rt_replay_sha256(NULL, "x", 1U, unchanged,
                                    sizeof(unchanged)) == 0);
  CHECK(reflectsan_rt_replay_sha256(&hash_options, "x", 1U, unchanged,
                                    64U) == 0);
  CHECK(reflectsan_rt_replay_sha256(&hash_options, "x", 1U, NULL,
                                    sizeof(unchanged)) == 0);

  reflectsan_rt_options moved_options = hash_options;
  strcpy(moved_options.artifact_dir, "/tmp/other");
  char moved_sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
  CHECK(reflectsan_rt_replay_sha256(&moved_options, "{\"bad\":1}", 9U,
                                    moved_sha, sizeof(moved_sha)) == 1);
  CHECK(strcmp(moved_sha, sha) == 0);
  moved_options.report_limit += 1U;
  CHECK(reflectsan_rt_replay_sha256(&moved_options, "{\"bad\":1}", 9U,
                                    moved_sha, sizeof(moved_sha)) == 1);
  CHECK(strcmp(moved_sha, sha) != 0);
}

static void test_replay_metadata(void) {
  reflectsan_rt_options options;
  reflectsan_rt_option_error option_error;
  if (compiled_default_is_fast()) {
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_CI,
                                         &options) == 1);
  } else {
    CHECK(reflectsan_rt_parse_options("mode=ci", &options, &option_error) ==
          1);
  }
  reflectsan_rt_report_state report;
  CHECK(reflectsan_rt_report_init(&report, 2U) == 1);

  struct report_stream_capture capture;
  memset(&capture, 0, sizeof(capture));
  capture.reject_after = -1;
  CHECK(reflectsan_rt_replay_write_meta_json(
            &options, &report, 9U, "abc", capture_report_chunk,
            &capture) == 1);
  CHECK(capture.size > 0U);
  const char* meta_text = capture.data;
  CHECK(strstr(meta_text, "\"schema\":\"reflectsan.replay.v1\"") != NULL);
  CHECK(strstr(meta_text, "\"tool_version\":\"0.1.0\"") != NULL);
  CHECK(strstr(meta_text, "\"abi_version\":2") != NULL);
  CHECK(strstr(meta_text, "\"mode\":\"ci\"") != NULL);
  CHECK(strstr(meta_text, "\"input_size\":9") != NULL);
  CHECK(strstr(meta_text, "\"sha256\":\"abc\"") != NULL);
  CHECK(strstr(meta_text, "\"first_error\":null") != NULL);
  CHECK(strstr(meta_text, "\"replay_command\":\"reflectsan replay "
                          "--mode ci --options \\\"continue_mode=false;") !=
        NULL);
  char expected_suffix[512];
  const int suffix_length = snprintf(
      expected_suffix, sizeof(expected_suffix),
      "\"first_error\":null,\"replay_command\":\"reflectsan replay "
      "--mode ci --options \\\"continue_mode=false;exit_on_error=true;"
      "flush_each_report=false;mode=ci;quarantine_bytes=%zu;"
      "report_limit=%zu;symbolize=false;unsigned_overflow=false;\\\" "
      "--input input.bin --report report.json\"}\n",
      expected_default_quarantine_bytes(), expected_default_report_limit());
  CHECK(suffix_length > 0);
  CHECK((size_t)suffix_length < sizeof(expected_suffix));
  CHECK(capture.size >= strlen(expected_suffix));
  CHECK(memcmp(capture.data + capture.size - strlen(expected_suffix),
               expected_suffix, strlen(expected_suffix)) == 0);

  char buffer[2048];
  int complete = -1;
  size_t length = reflectsan_rt_replay_render_meta_fixed(
      &options, &report, 9U, "abc", buffer, sizeof(buffer), &complete);
  CHECK(length == capture.size);
  CHECK(complete == 1);
  CHECK(memcmp(buffer, capture.data, length) == 0);
  char small[16];
  memset(small, 0xA5, sizeof(small));
  complete = -1;
  length = reflectsan_rt_replay_render_meta_fixed(
      &options, &report, 9U, "abc", small, 10U, &complete);
  CHECK(length == capture.size);
  CHECK(complete == 0);
  CHECK(memcmp(small, capture.data, 10U) == 0);
  CHECK(small[10] == (char)0xA5);
  complete = -1;
  CHECK(reflectsan_rt_replay_render_meta_fixed(
            &options, &report, 9U, "abc", NULL, 0U, &complete) ==
        capture.size);
  CHECK(complete == 0);
  complete = -1;
  CHECK(reflectsan_rt_replay_render_meta_fixed(
            NULL, &report, 9U, "abc", buffer, sizeof(buffer), &complete) ==
        0U);
  complete = -1;
  CHECK(reflectsan_rt_replay_render_meta_fixed(
            &options, NULL, 9U, "abc", buffer, sizeof(buffer), &complete) ==
        0U);
  complete = -1;
  CHECK(reflectsan_rt_replay_render_meta_fixed(
            &options, &report, 9U, NULL, buffer, sizeof(buffer),
            &complete) == 0U);
  CHECK(reflectsan_rt_replay_write_meta_json(
            &options, &report, 9U, "abc", NULL, NULL) == 0);
  CHECK(reflectsan_rt_replay_write_meta_json(
            NULL, &report, 9U, "abc", capture_report_chunk, &capture) == 0);
  CHECK(reflectsan_rt_replay_write_meta_json(
            &options, &report, 9U, NULL, capture_report_chunk, &capture) ==
        0);
  memset(&capture, 0, sizeof(capture));
  capture.reject_after = 8;
  CHECK(reflectsan_rt_replay_write_meta_json(
            &options, &report, 9U, "abc", capture_report_chunk,
            &capture) == 0);

  reflectsan_rt_provenance_entry provenance;
  provenance.kind = "alloc";
  provenance.site_id = 9U;
  provenance.detail = "root";
  reflectsan_rt_report_error error;
  memset(&error, 0, sizeof(error));
  error.code = 1001U;
  error.index = REFLECTSAN_RT_NO_VALUE;
  error.offset = 2U;
  error.length = 3U;
  error.limit = 5U;
  error.path = "p";
  error.detail = "d";
  error.provenance = &provenance;
  error.provenance_count = 1U;
  reflectsan_rt_report_location location;
  location.file = "a.c";
  location.line = 4U;
  location.column = 5U;
  location.function = "f";
  CHECK(reflectsan_rt_report_add(&report, 42U, 7U, &error, &location) == 1);
  complete = -1;
  length = reflectsan_rt_replay_render_meta_fixed(
      &options, &report, 9U, "abc", buffer, sizeof(buffer), &complete);
  CHECK(complete == 1);
  buffer[length] = '\0';
  CHECK(strstr(buffer, "\"first_error\":{\"sequence\":0,\"thread_id\":7,"
                       "\"site_id\":42,") != NULL);
  CHECK(strstr(buffer, "{\"kind\":\"alloc\",\"site_id\":9,"
                       "\"detail\":\"root\"}") != NULL);
}

static void test_replay_invalid_mode(void) {
  reflectsan_rt_report_state report;
  CHECK(reflectsan_rt_report_init(&report, 2U) == 1);
  const int invalid_modes[] = {-1, 4, 99};
  for (size_t mode_index = 0U;
       mode_index < sizeof(invalid_modes) / sizeof(invalid_modes[0]);
       ++mode_index) {
    reflectsan_rt_options options;
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                         &options) == 1);
    options.mode = invalid_modes[mode_index];
    char buffer[512];
    memset(buffer, 0xA5, sizeof(buffer));
    int complete = -1;
    CHECK(reflectsan_rt_replay_canonical_options(
              &options, buffer, sizeof(buffer), &complete) == 0U);
    CHECK(complete == 0);
    CHECK(buffer[0] == (char)0xA5 && buffer[sizeof(buffer) - 1U] ==
                                        (char)0xA5);
    memset(buffer, 0xA5, sizeof(buffer));
    complete = -1;
    CHECK(reflectsan_rt_replay_command(&options, buffer, sizeof(buffer),
                                       &complete) == 0U);
    CHECK(complete == 0);
    CHECK(buffer[0] == (char)0xA5 && buffer[sizeof(buffer) - 1U] ==
                                        (char)0xA5);
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    memset(sha, 0xA5, sizeof(sha));
    CHECK(reflectsan_rt_replay_sha256(&options, "x", 1U, sha,
                                      sizeof(sha)) == 0);
    CHECK(sha[0] == (char)0xA5 && sha[sizeof(sha) - 1U] == (char)0xA5);
    memset(buffer, 0xA5, sizeof(buffer));
    complete = -1;
    CHECK(reflectsan_rt_replay_render_meta_fixed(
              &options, &report, 1U, "abc", buffer, sizeof(buffer),
              &complete) == 0U);
    CHECK(complete == 0);
    CHECK(buffer[0] == (char)0xA5 && buffer[sizeof(buffer) - 1U] ==
                                        (char)0xA5);
    struct report_stream_capture capture;
    memset(&capture, 0, sizeof(capture));
    capture.reject_after = -1;
    CHECK(reflectsan_rt_replay_write_meta_json(
              &options, &report, 1U, "abc", capture_report_chunk,
              &capture) == 0);
    CHECK(capture.size == 0U);

    reflectsan_rt_options artifact_options = options;
    memset(artifact_options.artifact_dir, 0,
           sizeof(artifact_options.artifact_dir));
    strcpy(artifact_options.artifact_dir, "/tmp/x");
    reflectsan_rt_replay_artifact artifact;
    memset(&artifact, 0xA5, sizeof(artifact));
    reflectsan_rt_replay_error error;
    memset(&error, 0xA5, sizeof(error));
    CHECK(reflectsan_rt_replay_write_artifact(
              &artifact_options, &report, "x", 1U,
              REFLECTSAN_RT_NO_VALUE, &artifact, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);
    CHECK(strcmp(error.detail, "invalid mode") == 0);
    CHECK(artifact.sha256[0] == '\0');
    CHECK(artifact.directory[0] == '\0');
  }
}

static void test_replay_artifact_errors(void) {
  reflectsan_rt_options options;
  reflectsan_rt_option_error option_error;
  if (compiled_default_is_fast()) {
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FUZZ,
                                         &options) == 1);
    strcpy(options.artifact_dir, "/tmp/x");
  } else {
    CHECK(reflectsan_rt_parse_options("mode=fuzz artifact_dir=/tmp/x",
                                      &options, &option_error) == 1);
  }
  reflectsan_rt_report_state report;
  CHECK(reflectsan_rt_report_init(&report, 2U) == 1);
  reflectsan_rt_replay_artifact artifact;
  memset(&artifact, 0xA5, sizeof(artifact));
  reflectsan_rt_replay_error error;
  memset(&error, 0xA5, sizeof(error));
  CHECK(reflectsan_rt_replay_write_artifact(NULL, &report, "x", 1U,
                                            REFLECTSAN_RT_NO_VALUE,
                                            &artifact, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);
  CHECK(strcmp(error.detail, "invalid argument") == 0);
  CHECK(artifact.sha256[0] == '\0');
  CHECK(artifact.directory[0] == '\0');

  memset(&artifact, 0xA5, sizeof(artifact));
  CHECK(reflectsan_rt_replay_write_artifact(&options, NULL, "x", 1U,
                                            REFLECTSAN_RT_NO_VALUE,
                                            &artifact, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);
  CHECK(reflectsan_rt_replay_write_artifact(&options, &report, NULL, 1U,
                                            REFLECTSAN_RT_NO_VALUE,
                                            &artifact, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);
  CHECK(reflectsan_rt_replay_write_artifact(&options, &report, "x", 1U,
                                            REFLECTSAN_RT_NO_VALUE, NULL,
                                            &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);

  reflectsan_rt_options unterminated;
  memset(&unterminated, 0, sizeof(unterminated));
  unterminated.mode = REFLECTSAN_RT_MODE_FUZZ;
  memset(unterminated.artifact_dir, 'A', sizeof(unterminated.artifact_dir));
  memset(&artifact, 0xA5, sizeof(artifact));
  CHECK(reflectsan_rt_replay_write_artifact(&unterminated, &report, "x", 1U,
                                            REFLECTSAN_RT_NO_VALUE,
                                            &artifact, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT);
  CHECK(strcmp(error.detail, "artifact_dir is not NUL-terminated") == 0);
  CHECK(artifact.sha256[0] == '\0');
  CHECK(artifact.directory[0] == '\0');

  memset(&options.artifact_dir, 0, sizeof(options.artifact_dir));
  memset(&artifact, 0xA5, sizeof(artifact));
  CHECK(reflectsan_rt_replay_write_artifact(&options, &report, "x", 1U,
                                            REFLECTSAN_RT_NO_VALUE,
                                            &artifact, &error) == 0);
  CHECK(error.code == REFLECTSAN_RT_REPLAY_ARTIFACT_DIR_REQUIRED);
  CHECK(strcmp(error.detail, "artifact_dir is required") == 0);
  CHECK(artifact.sha256[0] == '\0');
  CHECK(artifact.directory[0] == '\0');
}

static void test_replay_artifact_filesystem_failures(void) {
#if !defined(_WIN32)
  const char* const artifact_files[4] = {
      "input.bin", "report.json", "meta.json", "command.txt"};
  size_t index;
  for (index = 0U; index < 4U; ++index) {
    char root[200];
    char directory[512];
    char blocked[512];
    char expected_detail[128];
    CHECK(make_replay_test_root(root, sizeof(root), "replay-hit") == 1);
    CHECK(strlen(root) < REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY);
    reflectsan_rt_options options;
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                         &options) == 1);
    strcpy(options.artifact_dir, root);
    reflectsan_rt_report_state report;
    CHECK(reflectsan_rt_report_init(&report, 2U) == 1);
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    CHECK(reflectsan_rt_replay_sha256(&options, "payload", 7U, sha,
                                      sizeof(sha)) == 1);
    CHECK(snprintf(directory, sizeof(directory), "%s/%s", root, sha) > 0);
    CHECK(mkdir(directory, 0700) == 0);
    CHECK(snprintf(blocked, sizeof(blocked), "%s/%s", directory,
                   artifact_files[index]) > 0);
    CHECK(mkdir(blocked, 0700) == 0);

    reflectsan_rt_replay_artifact artifact;
    memset(&artifact, 0xA5, sizeof(artifact));
    reflectsan_rt_replay_error error;
    memset(&error, 0xA5, sizeof(error));
    CHECK(reflectsan_rt_replay_write_artifact(
              &options, &report, "payload", 7U, REFLECTSAN_RT_NO_VALUE,
              &artifact, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR);
    CHECK(snprintf(expected_detail, sizeof(expected_detail),
                   "failed to write %s", artifact_files[index]) > 0);
    CHECK(strcmp(error.detail, expected_detail) == 0);
    CHECK(artifact.sha256[0] == '\0');
    CHECK(artifact.directory[0] == '\0');
    CHECK(replay_test_path_is_dir(blocked));
    CHECK(replay_test_directory_entries(directory) == 1U);
    CHECK(replay_test_directory_entries(root) == 1U);
    CHECK(rmdir(blocked) == 0);
    CHECK(rmdir(directory) == 0);
    CHECK(rmdir(root) == 0);
  }

  {
    char root[200];
    char final_path[512];
    CHECK(make_replay_test_root(root, sizeof(root), "replay-final") == 1);
    CHECK(strlen(root) < REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY);
    reflectsan_rt_options options;
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                         &options) == 1);
    strcpy(options.artifact_dir, root);
    reflectsan_rt_report_state report;
    CHECK(reflectsan_rt_report_init(&report, 2U) == 1);
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    CHECK(reflectsan_rt_replay_sha256(&options, "payload", 7U, sha,
                                      sizeof(sha)) == 1);
    CHECK(snprintf(final_path, sizeof(final_path), "%s/%s", root, sha) > 0);
    FILE* marker = fopen(final_path, "wb");
    CHECK(marker != NULL);
    if (marker != NULL) {
      CHECK(fputs("x", marker) >= 0);
      CHECK(fclose(marker) == 0);
    }
    reflectsan_rt_replay_artifact artifact;
    memset(&artifact, 0xA5, sizeof(artifact));
    reflectsan_rt_replay_error error;
    memset(&error, 0xA5, sizeof(error));
    CHECK(reflectsan_rt_replay_write_artifact(
              &options, &report, "payload", 7U, REFLECTSAN_RT_NO_VALUE,
              &artifact, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR);
    CHECK(strcmp(error.detail, "failed to create artifact directory") == 0);
    CHECK(artifact.sha256[0] == '\0');
    CHECK(artifact.directory[0] == '\0');
    CHECK(replay_test_path_is_regular(final_path));
    CHECK(replay_test_directory_entries(root) == 1U);
    CHECK(unlink(final_path) == 0);
    CHECK(rmdir(root) == 0);
  }

  if (access("/dev/full", F_OK) == 0) {
    char root[200];
    char directory[512];
    char link_path[512];
    char input_path[512];
    CHECK(make_replay_test_root(root, sizeof(root), "replay-symlink") == 1);
    CHECK(strlen(root) < REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY);
    reflectsan_rt_options options;
    CHECK(reflectsan_rt_options_defaults(REFLECTSAN_RT_MODE_FULL,
                                         &options) == 1);
    strcpy(options.artifact_dir, root);
    reflectsan_rt_report_state report;
    CHECK(reflectsan_rt_report_init(&report, 2U) == 1);
    char sha[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    CHECK(reflectsan_rt_replay_sha256(&options, "payload", 7U, sha,
                                      sizeof(sha)) == 1);
    CHECK(snprintf(directory, sizeof(directory), "%s/%s", root, sha) > 0);
    CHECK(mkdir(directory, 0700) == 0);
    CHECK(snprintf(link_path, sizeof(link_path), "%s/report.json",
                   directory) > 0);
    CHECK(snprintf(input_path, sizeof(input_path), "%s/input.bin",
                   directory) > 0);
    CHECK(symlink("/dev/full", link_path) == 0);
    reflectsan_rt_replay_artifact artifact;
    memset(&artifact, 0xA5, sizeof(artifact));
    reflectsan_rt_replay_error error;
    memset(&error, 0xA5, sizeof(error));
    CHECK(reflectsan_rt_replay_write_artifact(
              &options, &report, "payload", 7U, REFLECTSAN_RT_NO_VALUE,
              &artifact, &error) == 0);
    CHECK(error.code == REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR);
    CHECK(strcmp(error.detail, "failed to write report.json") == 0);
    CHECK(artifact.sha256[0] == '\0');
    CHECK(artifact.directory[0] == '\0');
    CHECK(!replay_test_path_exists(input_path));
    CHECK(replay_test_directory_entries(directory) == 1U);
    CHECK(replay_test_directory_entries(root) == 1U);
    CHECK(unlink(link_path) == 0);
    CHECK(rmdir(directory) == 0);
    CHECK(rmdir(root) == 0);
  }
#endif
}

static const reflectsan_rt_site_descriptor* find_site(const char* function,
                                                      const char* check_class) {
  const reflectsan_rt_site_descriptor* manifest =
      reflectsan_rt_site_manifest();
  size_t index;
  for (index = 0; index < REFLECTSAN_RT_SITE_MANIFEST_COUNT; ++index) {
    if (strcmp(manifest[index].function, function) == 0 &&
        strcmp(manifest[index].check_class, check_class) == 0) {
      return &manifest[index];
    }
  }
  return NULL;
}

static void test_witness(void) {
  reflectsan_rt_diagnostic diagnostic;
  CHECK(reflectsan_rt_witness_check_text_range(16U, 2U, 3U, &diagnostic) == 1);
  CHECK(diagnostic.code == 0U);
  CHECK(reflectsan_rt_witness_check_text_range(16U, 17U, 0U, &diagnostic) ==
        0);
  CHECK(diagnostic.code == 1000U);
  CHECK(diagnostic.offset == 17U);
  CHECK(diagnostic.limit == 16U);
  CHECK(strcmp(diagnostic.detail, "text offset exceeds arena size") == 0);

  reflectsan_rt_parser_witness parser = {4U, 5U, 0U, 0U, 0U, 0U, 1U};
  CHECK(reflectsan_rt_witness_check_parser(&parser, &diagnostic) == 0);
  CHECK(diagnostic.code == 1027U);
  CHECK(diagnostic.offset == 5U);
  CHECK(diagnostic.limit == 4U);
  parser.position = 4U;
  parser.source_base = UINT64_C(0xFFFFFFFF) - 1U;
  CHECK(reflectsan_rt_witness_check_parser(&parser, &diagnostic) == 0);
  CHECK(diagnostic.code == 1028U);
  parser.source_base = 0U;
  parser.depth = 2U;
  parser.max_depth = 1U;
  parser.require_empty_pending = 0U;
  CHECK(reflectsan_rt_witness_check_parser(&parser, &diagnostic) == 0);
  CHECK(diagnostic.code == 1030U);
  parser.depth = 0U;
  parser.pending_count = 2U;
  parser.require_empty_pending = 1U;
  CHECK(reflectsan_rt_witness_check_parser(&parser, &diagnostic) == 0);
  CHECK(diagnostic.code == 1029U);
  parser.pending_count = 0U;
  CHECK(reflectsan_rt_witness_check_parser(&parser, &diagnostic) == 1);
  CHECK(reflectsan_rt_witness_check_parser(NULL, &diagnostic) == 0);
  CHECK(diagnostic.code == 0U);

  CHECK(reflectsan_rt_witness_check_ondemand_token_pointer(3U, 3U,
                                                           &diagnostic) == 0);
  CHECK(diagnostic.code == 1031U);
  CHECK(reflectsan_rt_witness_check_ondemand_token_index(3U, 3U,
                                                         &diagnostic) == 0);
  CHECK(diagnostic.code == 1032U);
  CHECK(reflectsan_rt_witness_check_ondemand_depth_walk(3U, 2U, 3U,
                                                        &diagnostic) == 0);
  CHECK(diagnostic.code == 1034U);
  CHECK(diagnostic.length == 3U);

  reflectsan_rt_simd_block_witness simd = {10U, 6U, 4U, 0xFU, 0x10U};
  CHECK(reflectsan_rt_witness_check_simd_block(&simd, &diagnostic) == 0);
  CHECK(diagnostic.code == 1047U);
  CHECK(diagnostic.offset == 6U);
  CHECK(diagnostic.length == 1U);
  CHECK(diagnostic.limit == 4U);
  simd.observed_mask = 0xFU;
  CHECK(reflectsan_rt_witness_check_simd_block(&simd, &diagnostic) == 1);

  CHECK(reflectsan_rt_witness_check_stream_segment(10U, 8U, 12U,
                                                   &diagnostic) == 0);
  CHECK(diagnostic.code == 1039U);
  CHECK(reflectsan_rt_witness_check_stream_rebase(10U, 8U, 5U,
                                                  &diagnostic) == 0);
  CHECK(diagnostic.code == 1040U);
  CHECK(reflectsan_rt_witness_check_patch_path_token("\xC0\xAF", 2U,
                                                     &diagnostic) == 0);
  CHECK(diagnostic.code == 1035U);
  CHECK(diagnostic.index == 0U);
  CHECK(diagnostic.limit == 2U);
  CHECK(reflectsan_rt_witness_check_patch_frame_next(4U, 5U, &diagnostic) ==
        0);
  CHECK(diagnostic.code == 1036U);
  CHECK(reflectsan_rt_witness_check_patch_node(9U, &diagnostic) == 0);
  CHECK(diagnostic.code == 1038U);

  CHECK(reflectsan_rt_witness_check_builder_mark(5U, 4U, &diagnostic) == 0);
  CHECK(diagnostic.code == 1042U);
  CHECK(reflectsan_rt_witness_check_builder_mark_history(0U, 0U, 0U,
                                                         &diagnostic) == 1);
  CHECK(reflectsan_rt_witness_check_builder_mark_history(4U, 4U, 4U,
                                                         &diagnostic) == 1);
  CHECK(reflectsan_rt_witness_check_builder_mark_history(0U, 1U, 1U,
                                                         &diagnostic) == 0);
  CHECK(diagnostic.code == 1042U);
  CHECK(diagnostic.offset == 0U);
  CHECK(diagnostic.length == 1U);
  CHECK(diagnostic.limit == 1U);
  CHECK(strcmp(diagnostic.detail,
               "builder mark precedes previously closed range") == 0);
  CHECK(reflectsan_rt_witness_check_builder_mark_history(1U, 5U, 3U,
                                                         &diagnostic) == 0);
  CHECK(diagnostic.code == 1042U);
  CHECK(diagnostic.offset == 1U);
  CHECK(diagnostic.length == 3U);
  CHECK(diagnostic.limit == 5U);
  CHECK(strcmp(diagnostic.detail,
               "builder mark precedes previously closed range") == 0);
  CHECK(reflectsan_rt_witness_check_builder_mark_history(1U, 2U, 5U,
                                                         &diagnostic) == 0);
  CHECK(strcmp(diagnostic.detail,
               "builder mark history exceeds the current table size") == 0);
  CHECK(reflectsan_rt_witness_check_builder_node_index(8U, 8U,
                                                       &diagnostic) == 0);
  CHECK(diagnostic.code == 1043U);
  CHECK(reflectsan_rt_witness_check_builder_size(UINT64_C(4294967295), 1U,
                                                 &diagnostic) == 0);
  CHECK(diagnostic.code == 1045U);
  CHECK(reflectsan_rt_witness_check_builder_pool_class(17U, 0U, 16U, 19U,
                                                       &diagnostic) == 0);
  CHECK(diagnostic.code == 1044U);
  CHECK(diagnostic.limit == 16U);
  CHECK(reflectsan_rt_witness_check_builder_pool_class(16U, 0U, 16U, 19U,
                                                       &diagnostic) == 1);

  CHECK(reflectsan_rt_witness_check_escape_decode("caf\xC3\xA9", 5U,
                                                  &diagnostic) == 1);
  CHECK(reflectsan_rt_witness_check_escape_decode("\xC0\xAF", 2U,
                                                  &diagnostic) == 0);
  CHECK(diagnostic.code == 1049U);
  CHECK(diagnostic.index == 0U);
  CHECK(diagnostic.offset == 0U);
  CHECK(diagnostic.length == REFLECTSAN_RT_NO_VALUE);
  CHECK(diagnostic.limit == 2U);
  CHECK(strcmp(diagnostic.detail,
               "decoded string output is not valid UTF-8") == 0);
  CHECK(reflectsan_rt_witness_check_escape_decode(NULL, 9U, &diagnostic) == 1);
  CHECK(reflectsan_rt_witness_check_utf8("\xED\xA0\x80", 3U, &diagnostic) ==
        0);
  CHECK(diagnostic.code == 1025U);

  const reflectsan_rt_site_descriptor* array_mark = find_site(
      "reflect::engine::builder::make_array_since", "builder-mark");
  const reflectsan_rt_site_descriptor* decode_site = find_site(
      "reflect::json::scanner::decode_string", "escape-decode");
  CHECK(array_mark != NULL);
  CHECK(decode_site != NULL);
  if (array_mark == NULL || decode_site == NULL) {
    return;
  }

  reflectsan_rt_witness_state state;
  memset(&state, 0xA5, sizeof(state));
  CHECK(reflectsan_rt_witness_init(&state, 8U) == 1);
  CHECK(state.checks_checked == 0U);
  CHECK(state.violations_seen == 0U);
  CHECK(state.violation_seen == 0U);
  CHECK(state.report.limit == 8U);
  CHECK(state.report.entry_count == 0U);

  CHECK(reflectsan_rt_witness_builder_mark_history(
            &state, array_mark->site_id, 1U, 1U, 1U) == 1);
  CHECK(state.checks_checked == 1U);
  CHECK(state.violation_seen == 0U);
  CHECK(state.report.entry_count == 0U);

  CHECK(reflectsan_rt_witness_builder_mark_history(
            &state, array_mark->site_id, 1U, 1U, 1U) == 1);
  CHECK(reflectsan_rt_witness_builder_mark_history(
            &state, array_mark->site_id, 1U, 1U, 1U) == 1);
  CHECK(reflectsan_rt_witness_builder_mark_history(
            &state, array_mark->site_id, 1U, 1U, 1U) == 1);

  reflectsan_rt_diagnostic hook_diagnostic;
  CHECK(reflectsan_rt_witness_check_builder_mark_history(1U, 1U, 1U,
                                                         &hook_diagnostic) ==
        1);
  CHECK(reflectsan_rt_witness_builder_mark_history(
            &state, array_mark->site_id, 1U, 1U, 1U) == 1);

  CHECK(reflectsan_rt_witness_escape_decode(
            &state, decode_site->site_id, "\xC0\xAF", 2U) == 0);
  CHECK(state.checks_checked == 6U);
  CHECK(state.violation_seen == 1U);
  CHECK(state.violations_seen == 1U);
  CHECK(state.report.entry_count == 1U);
  CHECK(state.report.entries[0].sequence == 0U);
  CHECK(state.report.entries[0].site_id == decode_site->site_id);
  CHECK(state.report.entries[0].code == 1049U);
  CHECK(state.report.entries[0].index == 0U);
  CHECK(state.report.entries[0].offset == 0U);
  CHECK(state.report.entries[0].length == REFLECTSAN_RT_NO_VALUE);
  CHECK(state.report.entries[0].limit == 2U);
  CHECK(strcmp(state.report.entries[0].file,
               "src/formats/json/scanner.cppm") == 0);
  CHECK(strcmp(state.report.entries[0].function,
               "reflect::json::scanner::decode_string") == 0);
  CHECK(strcmp(state.report.entries[0].detail,
               "decoded string output is not valid UTF-8") == 0);

  CHECK(reflectsan_rt_witness_escape_decode(
            &state, decode_site->site_id, "\xC0\xAF", 2U) == 0);
  CHECK(state.report.entry_count == 1U);
  CHECK(state.report.dropped_count == 1U);
  CHECK(state.checks_checked == 7U);

  CHECK(reflectsan_rt_witness_parser(&state, array_mark->site_id, NULL) == 0);
  CHECK(state.checks_checked == 7U);
  CHECK(reflectsan_rt_witness_parser(&state, 0U, &parser) == 1);
  CHECK(state.checks_checked == 8U);

  char report[4096];
  int complete = -1;
  const size_t report_length = reflectsan_rt_report_render_fixed(
      &state.report, report, sizeof(report), "full",
      REFLECTSAN_RT_NO_VALUE, &complete);
  CHECK(complete == 1);
  CHECK(report_length < sizeof(report));
  report[report_length] = '\0';
  CHECK(strstr(report, "\"name\":\"escape_decode_invalid\"") != NULL);
  CHECK(strstr(report, "\"file\":\"src/formats/json/scanner.cppm\"") != NULL);
  CHECK(strstr(report, "\"dropped_count\":1") != NULL);

  CHECK(reflectsan_rt_witness_init(NULL, 8U) == 0);
  CHECK(reflectsan_rt_witness_builder_mark_history(NULL, 0U, 0U, 1U, 1U) ==
        0);
}

static void test_report_per_thread_sequences(void) {
  reflectsan_rt_report_state state;
  CHECK(reflectsan_rt_report_init(&state, 8U) == 1);
  for (unsigned index = 0U; index < 5U; ++index) {
    reflectsan_rt_report_error error;
    memset(&error, 0, sizeof(error));
    error.code = (uint16_t)(1001U + index);
    error.index = index;
    error.offset = REFLECTSAN_RT_NO_VALUE;
    error.length = REFLECTSAN_RT_NO_VALUE;
    error.limit = REFLECTSAN_RT_NO_VALUE;
    error.detail = "threaded";
    const uint32_t thread_id = (index == 1U || index == 3U) ? 1U : 0U;
    CHECK(reflectsan_rt_report_add(&state, (uint32_t)(index + 1U), thread_id,
                                   &error, NULL) == 1);
  }
  CHECK(reflectsan_rt_report_entry_count(&state) == 5U);
  const uint32_t expected_threads[5] = {0U, 1U, 0U, 1U, 0U};
  const uint64_t expected_sequences[5] = {0U, 0U, 1U, 1U, 2U};
  for (size_t index = 0U; index < 5U; ++index) {
    const reflectsan_rt_report_entry* entry =
        reflectsan_rt_report_entry_at(&state, index);
    CHECK(entry != NULL);
    if (entry != NULL) {
      CHECK(entry->thread_id == expected_threads[index]);
      CHECK(entry->sequence == expected_sequences[index]);
    }
  }
}

int main(void) {
  test_metadata();
  test_sites();
  test_options();
  test_shadow_names();
  test_shadow_invalid_enums();
  test_shadow_lifecycle();
  test_shadow_scope_and_frame();
  test_shadow_provenance_and_arena();
  test_shadow_quarantine_and_capacity();
  test_report_state();
  test_report_default_limit_capacity();
  test_report_rendering();
  test_report_utf8_escaping();
  test_replay_helpers();
  test_replay_metadata();
  test_replay_invalid_mode();
  test_replay_artifact_errors();
  test_replay_artifact_filesystem_failures();
  test_witness();
  test_report_per_thread_sequences();
  if (failures != 0) {
    fprintf(stderr, "%d C ABI check(s) failed\n", failures);
    return 1;
  }
  printf("reflectsan_rt C ABI checks passed\n");
  return 0;
}
