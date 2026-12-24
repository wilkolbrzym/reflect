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

int main(void) {
  test_metadata();
  test_sites();
  test_options();
  test_shadow_names();
  test_shadow_lifecycle();
  test_shadow_scope_and_frame();
  test_shadow_provenance_and_arena();
  test_shadow_quarantine_and_capacity();
  if (failures != 0) {
    fprintf(stderr, "%d C ABI check(s) failed\n", failures);
    return 1;
  }
  printf("reflectsan_rt C ABI checks passed\n");
  return 0;
}
