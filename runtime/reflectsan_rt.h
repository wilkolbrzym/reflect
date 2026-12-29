#ifndef REFLECTSAN_RT_H
#define REFLECTSAN_RT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * C ABI version. Incremented on any incompatible change to exported
 * prototypes, public types, manifest constants, or manifest contents. Callers
 * must compare this compile-time value with reflectsan_rt_abi_version() and
 * reject a mismatch.
 */
#define REFLECTSAN_RT_ABI_VERSION 2U
#define REFLECTSAN_RT_SITE_MANIFEST_COUNT 25U
#define REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY 256U
#define REFLECTSAN_RT_ERROR_KEY_CAPACITY 64U
#define REFLECTSAN_RT_ERROR_DETAIL_CAPACITY 192U
#define REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY 64U
#define REFLECTSAN_RT_SHADOW_QUARANTINE_CAPACITY 64U
#define REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY 128U
#define REFLECTSAN_RT_SHADOW_WINDOW_BYTES 32768U
#define REFLECTSAN_RT_SHADOW_ALIGN_GRANULE 8U
#define REFLECTSAN_RT_SHADOW_MAX_PROVENANCE_DEPTH 16U
#define REFLECTSAN_RT_SHADOW_DIAGNOSTIC_DETAIL_CAPACITY 96U
/*
 * Fixed retained-entry capacity of caller-owned reflectsan_rt_report_state.
 * This is independent of REFLECTSAN_REPORT_LIMIT and the compiled default
 * report limit; reflectsan_rt_report_init clamps the requested limit to this
 * value.
 */
#define REFLECTSAN_RT_REPORT_ENTRY_CAPACITY 32U
#define REFLECTSAN_RT_REPORT_PROVENANCE_DEPTH 8U
#define REFLECTSAN_RT_REPORT_FILE_CAPACITY 96U
#define REFLECTSAN_RT_REPORT_FUNCTION_CAPACITY 96U
#define REFLECTSAN_RT_REPORT_PATH_CAPACITY 64U
#define REFLECTSAN_RT_REPORT_DETAIL_CAPACITY 192U
#define REFLECTSAN_RT_REPORT_PROVENANCE_KIND_CAPACITY 24U
#define REFLECTSAN_RT_REPORT_PROVENANCE_DETAIL_CAPACITY 64U
#define REFLECTSAN_RT_REPLAY_SHA256_CAPACITY 65U
#define REFLECTSAN_RT_REPLAY_CANONICAL_OPTIONS_CAPACITY 256U
#define REFLECTSAN_RT_REPLAY_COMMAND_CAPACITY 384U
#define REFLECTSAN_RT_REPLAY_DIRECTORY_CAPACITY 384U
#define REFLECTSAN_RT_REPLAY_ERROR_DETAIL_CAPACITY 128U
#define REFLECTSAN_RT_NO_VALUE SIZE_MAX

#define REFLECTSAN_RT_SHADOW_REDZONE 0xF1U
#define REFLECTSAN_RT_SHADOW_SCOPE_LEFT 0xF2U
#define REFLECTSAN_RT_SHADOW_FRAME_RETURNED 0xF3U
#define REFLECTSAN_RT_SHADOW_QUARANTINED 0xF4U

typedef enum reflectsan_rt_mode {
  REFLECTSAN_RT_MODE_FAST = 0,
  REFLECTSAN_RT_MODE_FULL = 1,
  REFLECTSAN_RT_MODE_FUZZ = 2,
  REFLECTSAN_RT_MODE_CI = 3
} reflectsan_rt_mode;

typedef enum reflectsan_rt_config_error_code {
  REFLECTSAN_RT_CONFIG_OK = 0,
  REFLECTSAN_RT_CONFIG_UNKNOWN_KEY = 1,
  REFLECTSAN_RT_CONFIG_DUPLICATE_CONFLICTING_KEY = 2,
  REFLECTSAN_RT_CONFIG_INVALID_VALUE = 3,
  REFLECTSAN_RT_CONFIG_MISSING_VALUE = 4,
  REFLECTSAN_RT_CONFIG_SEED_NOT_SUPPORTED = 5,
  REFLECTSAN_RT_CONFIG_ARTIFACT_DIR_REQUIRED = 6,
  REFLECTSAN_RT_CONFIG_MODE_MISMATCH = 7
} reflectsan_rt_config_error_code;

typedef struct reflectsan_rt_options {
  int mode;
  size_t quarantine_bytes;
  size_t report_limit;
  uint8_t continue_mode;
  uint8_t exit_on_error;
  uint8_t symbolize;
  uint8_t flush_each_report;
  uint8_t unsigned_overflow;
  char artifact_dir[REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY];
} reflectsan_rt_options;

typedef struct reflectsan_rt_option_error {
  int code;
  char key[REFLECTSAN_RT_ERROR_KEY_CAPACITY];
  char detail[REFLECTSAN_RT_ERROR_DETAIL_CAPACITY];
} reflectsan_rt_option_error;

typedef struct reflectsan_rt_site_descriptor {
  uint32_t site_id;
  uint64_t site_key;
  const char* file;
  uint32_t line;
  uint32_t column;
  const char* function;
  const char* check_class;
  const char* proof_status;
  const char* proof_rule;
  const char* witness_class;
} reflectsan_rt_site_descriptor;

typedef enum reflectsan_rt_category {
  REFLECTSAN_RT_CATEGORY_ADDRESS = 0,
  REFLECTSAN_RT_CATEGORY_TEMPORAL = 1,
  REFLECTSAN_RT_CATEGORY_ARITHMETIC = 2,
  REFLECTSAN_RT_CATEGORY_TYPE = 3,
  REFLECTSAN_RT_CATEGORY_REFLECT = 4,
  REFLECTSAN_RT_CATEGORY_CONFIG = 5
} reflectsan_rt_category;

typedef enum reflectsan_rt_region_kind {
  REFLECTSAN_RT_REGION_HEAP = 0,
  REFLECTSAN_RT_REGION_STACK = 1,
  REFLECTSAN_RT_REGION_GLOBAL = 2,
  REFLECTSAN_RT_REGION_ARENA = 3,
  REFLECTSAN_RT_REGION_RETURN_SLOT = 4
} reflectsan_rt_region_kind;

typedef enum reflectsan_rt_allocation_state {
  REFLECTSAN_RT_ALLOCATION_LIVE = 0,
  REFLECTSAN_RT_ALLOCATION_FREED = 1,
  REFLECTSAN_RT_ALLOCATION_QUARANTINED = 2,
  REFLECTSAN_RT_ALLOCATION_RECYCLED = 3,
  REFLECTSAN_RT_ALLOCATION_SCOPE_LEFT = 4,
  REFLECTSAN_RT_ALLOCATION_FRAME_RETURNED = 5
} reflectsan_rt_allocation_state;

typedef enum reflectsan_rt_provenance_kind {
  REFLECTSAN_RT_PROVENANCE_ALLOC = 0,
  REFLECTSAN_RT_PROVENANCE_FREE = 1,
  REFLECTSAN_RT_PROVENANCE_SCOPE = 2,
  REFLECTSAN_RT_PROVENANCE_ARENA = 3,
  REFLECTSAN_RT_PROVENANCE_EPOCH = 4,
  REFLECTSAN_RT_PROVENANCE_COPY = 5
} reflectsan_rt_provenance_kind;

/* Stable numeric shadow/arena/runtime diagnostic codes. */
typedef enum reflectsan_rt_code {
  REFLECTSAN_RT_CODE_ARENA_EPOCH_MISMATCH = 1048,
  REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS = 2000,
  REFLECTSAN_RT_CODE_SHADOW_MISALIGNED_ACCESS = 2001,
  REFLECTSAN_RT_CODE_SHADOW_OUT_OF_BOUNDS = 2002,
  REFLECTSAN_RT_CODE_SHADOW_UNMAPPED_ACCESS = 2003,
  REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH = 2004,
  REFLECTSAN_RT_CODE_SHADOW_OVERLAPPING_ALLOCATION = 2005,
  REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION = 2006,
  REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND = 2007,
  REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_FREE = 3000,
  REFLECTSAN_RT_CODE_SHADOW_DOUBLE_FREE = 3001,
  REFLECTSAN_RT_CODE_SHADOW_INVALID_FREE = 3002,
  REFLECTSAN_RT_CODE_SHADOW_MISMATCHED_FREE = 3003,
  REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_SCOPE = 3004,
  REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_RETURN = 3005,
  REFLECTSAN_RT_CODE_SHADOW_QUARANTINE_ACCESS = 3006,
  REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION = 3007,
  REFLECTSAN_RT_CODE_RUNTIME_ALLOCATION_TABLE_OVERFLOW = 6009,
  REFLECTSAN_RT_CODE_RUNTIME_QUARANTINE_OVERFLOW = 6010,
  REFLECTSAN_RT_CODE_RUNTIME_PROVENANCE_OVERFLOW = 6011,
  REFLECTSAN_RT_CODE_RUNTIME_SHADOW_WINDOW_OVERFLOW = 6012
} reflectsan_rt_code;

typedef struct reflectsan_rt_diagnostic {
  uint16_t code;
  size_t index;
  size_t offset;
  size_t length;
  size_t limit;
  char detail[REFLECTSAN_RT_SHADOW_DIAGNOSTIC_DETAIL_CAPACITY];
} reflectsan_rt_diagnostic;

typedef struct reflectsan_rt_allocation_record {
  uint64_t id;
  uintptr_t base;
  size_t size;
  uint8_t region;
  uint8_t state;
  uint64_t generation;
  uint32_t allocator_tag;
  uint32_t alloc_site_id;
  uint32_t free_site_id;
  uint32_t scope_id;
  uint32_t frame_id;
  uint32_t arena_id;
  uint64_t arena_epoch;
  int32_t provenance;
} reflectsan_rt_allocation_record;

typedef struct reflectsan_rt_provenance_node {
  uint8_t kind;
  uint32_t site_id;
  int32_t parent;
  uint32_t depth;
} reflectsan_rt_provenance_node;

typedef struct reflectsan_rt_quarantine_entry {
  uint64_t id;
  uintptr_t base;
  size_t size;
  uint64_t generation;
  uint32_t free_site_id;
} reflectsan_rt_quarantine_entry;

typedef struct reflectsan_rt_access_query {
  uintptr_t address;
  size_t size;
  size_t alignment;
  uint64_t expected_generation;
  int32_t provenance;
  uint32_t arena_id;
  uint64_t arena_epoch;
} reflectsan_rt_access_query;

/*
 * Caller-owned fixed-capacity shadow state. Mirrors the default
 * reflect.sanitize.shadow::shadow_runtime capacities and never dereferences
 * memory. Initialize with reflectsan_rt_shadow_init before use.
 */
typedef struct reflectsan_rt_shadow_state {
  uintptr_t window_base;
  size_t quarantine_capacity_bytes;
  size_t quarantine_used_bytes;
  size_t quarantine_count;
  size_t quarantine_head;
  size_t quarantine_tail;
  size_t record_count;
  size_t provenance_count;
  uint64_t next_id;
  reflectsan_rt_allocation_record
      records[REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY];
  reflectsan_rt_quarantine_entry
      quarantine[REFLECTSAN_RT_SHADOW_QUARANTINE_CAPACITY];
  reflectsan_rt_provenance_node
      provenance[REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY];
  uint8_t
      shadow[REFLECTSAN_RT_SHADOW_WINDOW_BYTES /
             REFLECTSAN_RT_SHADOW_ALIGN_GRANULE];
} reflectsan_rt_shadow_state;

/* Report provenance item as provided by the caller. Null strings are empty. */
typedef struct reflectsan_rt_provenance_entry {
  const char* kind;
  uint32_t site_id;
  const char* detail;
} reflectsan_rt_provenance_entry;

/*
 * Report diagnostic input matching the module diagnostic fields. SIZE_MAX
 * (REFLECTSAN_RT_NO_VALUE) marks an absent optional field. Null strings are
 * empty; null provenance is treated as a zero-length chain.
 */
typedef struct reflectsan_rt_report_error {
  uint16_t code;
  size_t index;
  size_t offset;
  size_t length;
  size_t limit;
  const char* path;
  const char* detail;
  const reflectsan_rt_provenance_entry* provenance;
  size_t provenance_count;
} reflectsan_rt_report_error;

typedef struct reflectsan_rt_report_location {
  const char* file;
  uint32_t line;
  uint32_t column;
  const char* function;
} reflectsan_rt_report_location;

typedef struct reflectsan_rt_report_provenance {
  uint32_t site_id;
  char kind[REFLECTSAN_RT_REPORT_PROVENANCE_KIND_CAPACITY];
  char detail[REFLECTSAN_RT_REPORT_PROVENANCE_DETAIL_CAPACITY];
} reflectsan_rt_report_provenance;

typedef struct reflectsan_rt_report_entry {
  uint64_t sequence;
  uint32_t thread_id;
  uint32_t site_id;
  uint16_t code;
  size_t index;
  size_t offset;
  size_t length;
  size_t limit;
  uint32_t line;
  uint32_t column;
  char file[REFLECTSAN_RT_REPORT_FILE_CAPACITY];
  char function[REFLECTSAN_RT_REPORT_FUNCTION_CAPACITY];
  char path[REFLECTSAN_RT_REPORT_PATH_CAPACITY];
  char detail[REFLECTSAN_RT_REPORT_DETAIL_CAPACITY];
  size_t provenance_count;
  reflectsan_rt_report_provenance
      provenance[REFLECTSAN_RT_REPORT_PROVENANCE_DEPTH];
} reflectsan_rt_report_entry;

/*
 * Caller-owned fixed-capacity report builder matching the module
 * reflect.sanitize.core report_builder dedup, sequencing, string, and
 * provenance behavior for at most REFLECTSAN_RT_REPORT_ENTRY_CAPACITY (32)
 * retained entries. The compiled default report limit and configured
 * report_limit option may be larger; reflectsan_rt_report_init clamps the
 * effective limit to this fixed capacity, and entries beyond it increment
 * dropped_count. Witness states embed this report state and inherit the same
 * 32-entry cap. Initialize with reflectsan_rt_report_init before use.
 * Best-effort report strings are NUL-terminated and clipped to their capacity
 * minus one byte; provenance beyond the per-entry depth is dropped
 * deterministically.
 */
typedef struct reflectsan_rt_report_state {
  size_t limit;
  size_t entry_count;
  size_t dropped_count;
  uint64_t next_sequence;
  reflectsan_rt_report_entry
      entries[REFLECTSAN_RT_REPORT_ENTRY_CAPACITY];
} reflectsan_rt_report_state;

/*
 * Report entry sequences are assigned per thread_id starting at zero over
 * retained entries; next_sequence stays in the fixed layout as the total
 * retained-entry counter.
 */

typedef int (*reflectsan_rt_report_write_function)(void* context,
                                                    const char* data,
                                                    size_t size);

/*
 * Parser and SIMD block witness inputs matching reflect.sanitize.core.
 * require_empty_pending is interpreted as false when zero and true otherwise.
 */
typedef struct reflectsan_rt_parser_witness {
  size_t input_size;
  size_t position;
  uint64_t source_base;
  size_t pending_count;
  size_t depth;
  size_t max_depth;
  uint8_t require_empty_pending;
} reflectsan_rt_parser_witness;

typedef struct reflectsan_rt_simd_block_witness {
  size_t input_size;
  size_t block_offset;
  size_t block_length;
  uint64_t valid_mask;
  uint64_t observed_mask;
} reflectsan_rt_simd_block_witness;

/*
 * Caller-owned witness hook state matching the in-process runtime hook
 * entry points for a single thread. Initialize with
 * reflectsan_rt_witness_init before use. Each hook increments checks_checked
 * and, on violation, records the diagnostic through report with the resolved
 * site location, setting violation_seen and incrementing violations_seen.
 */
typedef struct reflectsan_rt_witness_state {
  reflectsan_rt_report_state report;
  uint32_t thread_id;
  uint64_t checks_checked;
  uint64_t violations_seen;
  uint8_t violation_seen;
} reflectsan_rt_witness_state;

typedef enum reflectsan_rt_replay_error_code {
  REFLECTSAN_RT_REPLAY_OK = 0,
  REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT = 1,
  REFLECTSAN_RT_REPLAY_ARTIFACT_DIR_REQUIRED = 2,
  REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR = 3,
  REFLECTSAN_RT_REPLAY_ALLOCATION_FAILURE = 4
} reflectsan_rt_replay_error_code;

/* Fixed-capacity result of writing a replay artifact directory. */
typedef struct reflectsan_rt_replay_artifact {
  char sha256[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
  char directory[REFLECTSAN_RT_REPLAY_DIRECTORY_CAPACITY];
} reflectsan_rt_replay_artifact;

typedef struct reflectsan_rt_replay_error {
  int code;
  char detail[REFLECTSAN_RT_REPLAY_ERROR_DETAIL_CAPACITY];
} reflectsan_rt_replay_error;

/* Runtime ABI and schema identifiers. */
uint32_t reflectsan_rt_abi_version(void);
const char* reflectsan_rt_tool_version(void);
const char* reflectsan_rt_report_schema(void);
const char* reflectsan_rt_replay_schema(void);

/* Mode helpers. parse_mode returns 1 on success and 0 on invalid input. */
const char* reflectsan_rt_mode_name(int value);
int reflectsan_rt_parse_mode(const char* text, reflectsan_rt_mode* out);
int reflectsan_rt_mode_compatible(int compiled, int selected);

/*
 * Compiled configuration defaults. These are fixed when the runtime library is
 * built and match the reflect.sanitize.runtime compiled defaults.
 */
int reflectsan_rt_compiled_default_mode(void);
size_t reflectsan_rt_compiled_default_quarantine_bytes(void);
size_t reflectsan_rt_compiled_default_report_limit(void);

/*
 * Deterministic option handling. options_defaults writes the mode defaults
 * and returns 1 on success. parse_options parses strict key=value syntax with
 * the same keys, validation, precedence, and error codes as the module
 * runtime. On failure, including null text or out arguments, *out is untouched,
 * error is filled when non-null with a non-OK configuration error, and 0 is
 * returned. The C ABI bounds artifact_dir to a fixed capacity and rejects
 * longer values with invalid_value. Error key and detail strings are
 * NUL-terminated and truncated deterministically to their fixed capacities.
 */
int reflectsan_rt_options_defaults(int mode, reflectsan_rt_options* out);
int reflectsan_rt_parse_options(const char* text, reflectsan_rt_options* out,
                                reflectsan_rt_option_error* error);

/*
 * Deterministic site identities. A null string argument is treated as an
 * empty string. site_key is the 64-bit FNV-1a tuple hash; site_id is the
 * folded 32-bit identifier used in reports.
 */
uint64_t reflectsan_rt_site_key(const char* path, uint32_t line,
                                uint32_t column, const char* function,
                                const char* check_class, uint32_t ordinal);
uint32_t reflectsan_rt_site_id(const char* path, uint32_t line,
                               uint32_t column, const char* function,
                               const char* check_class, uint32_t ordinal);

/* Sorted static site manifest shared with reflect.sanitize.runtime. */
size_t reflectsan_rt_site_manifest_count(void);
const reflectsan_rt_site_descriptor* reflectsan_rt_site_manifest(void);
int reflectsan_rt_site_manifest_valid(void);
const reflectsan_rt_site_descriptor* reflectsan_rt_site_find(uint32_t site_id);

/*
 * Deterministic category and code name helpers matching
 * reflect.sanitize.core category_of and code_name. Unknown numeric codes use
 * the frozen numeric range rule for category and return "unknown" for code
 * name; invalid category enum values return "unknown".
 */
reflectsan_rt_category reflectsan_rt_category_of(uint16_t code);
const char* reflectsan_rt_category_name(int value);
const char* reflectsan_rt_code_name(uint16_t code);

/*
 * Deterministic report builder operations mirroring the module report_builder.
 * init clamps limit to REFLECTSAN_RT_REPORT_ENTRY_CAPACITY and clears state;
 * the effective limit is independent of the compiled default report limit and
 * configured report_limit option, which may be larger. add copies the
 * diagnostic, provenance, and resolved location, assigning a contiguous
 * sequence only when the entry is retained. Duplicates over the rendered
 * fields (site_id, thread_id, code, index, offset, length, limit, path,
 * detail, provenance) and entries beyond the effective limit increment
 * dropped_count. add returns 1 when retained, 0 when dropped or when state or
 * error is null. Query functions accept null state and return zero or null.
 */
int reflectsan_rt_report_init(reflectsan_rt_report_state* state,
                              size_t limit);
int reflectsan_rt_report_add(reflectsan_rt_report_state* state,
                             uint32_t site_id, uint32_t thread_id,
                             const reflectsan_rt_report_error* error,
                             const reflectsan_rt_report_location* location);
size_t reflectsan_rt_report_entry_count(
    const reflectsan_rt_report_state* state);
size_t reflectsan_rt_report_dropped_count(
    const reflectsan_rt_report_state* state);
size_t reflectsan_rt_report_limit(const reflectsan_rt_report_state* state);
const reflectsan_rt_report_entry* reflectsan_rt_report_entry_at(
    const reflectsan_rt_report_state* state, size_t index);

/*
 * Deterministic reflectsan.report.v1 renderers with the same field order,
 * escaping, null rules, and trailing newline as the module renderers. A null
 * mode is invalid and produces no output. input_size uses
 * REFLECTSAN_RT_NO_VALUE for null. The fixed renderer returns the exact byte
 * length, writes up to capacity bytes, leaves bytes past the written prefix
 * untouched, and sets *complete (when non-null) to 1 only when the report
 * fit. A null buffer is treated as zero capacity. The streaming renderer
 * emits chunks to write and returns 1 when all chunks are accepted, 0 when
 * invalid or the callback rejects a chunk.
 */
size_t reflectsan_rt_report_render_fixed(
    const reflectsan_rt_report_state* state, char* buffer, size_t capacity,
    const char* mode, size_t input_size, int* complete);
int reflectsan_rt_report_write_json(
    const reflectsan_rt_report_state* state, const char* mode,
    size_t input_size, reflectsan_rt_report_write_function write,
    void* context);

/*
 * Pure deterministic witness validators mirroring reflect.sanitize.core.
 * Each clears diagnostic on entry (when non-null), returns 1 when the witness
 * holds, and returns 0 after filling diagnostic with the same numeric code,
 * fields, and static detail as the module validator. Null text pointers are
 * treated as empty text. builder_mark_history additionally checks that mark
 * is not below previous_end and that previous_end fits current_size.
 */
int reflectsan_rt_witness_check_text_range(
    size_t arena_size, uint32_t offset, uint32_t length,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_parser(
    const reflectsan_rt_parser_witness* witness,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_ondemand_token_pointer(
    size_t token_count, size_t token_offset,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_ondemand_token_index(
    size_t token_count, size_t token_index,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_ondemand_depth_walk(
    size_t token_count, size_t self_index, size_t depth,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_simd_block(
    const reflectsan_rt_simd_block_witness* witness,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_stream_segment(
    size_t input_size, size_t begin, size_t end,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_stream_rebase(
    size_t source_size, size_t base, size_t length,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_patch_path_token(
    const char* token, size_t length, reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_patch_frame_next(
    size_t source_size, size_t next, reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_patch_node(
    uint8_t kind_value, reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_builder_mark(
    size_t mark, size_t current_size,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_builder_mark_history(
    size_t mark, size_t current_size, size_t previous_end,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_builder_node_index(
    size_t node_count, size_t index, reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_builder_size(
    size_t current_size, size_t add_size,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_builder_pool_class(
    size_t requested_bytes, size_t size_class, size_t min_bytes,
    size_t class_count, reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_escape_decode(
    const char* decoded, size_t length,
    reflectsan_rt_diagnostic* diagnostic);
int reflectsan_rt_witness_check_utf8(
    const char* text, size_t length, reflectsan_rt_diagnostic* diagnostic);

/*
 * Witness hook entry points mirroring the in-process runtime check_*_witness
 * functions for one-thread collection. init clears state and clamps the
 * report limit to the fixed 32-entry capacity using the
 * reflectsan_rt_report_init rules. Hooks return 1 when the witness holds, 0
 * when the witness fails or state is null, and 0 without recording when a
 * parser or SIMD block witness pointer is null.
 */
int reflectsan_rt_witness_init(reflectsan_rt_witness_state* state,
                               size_t report_limit);
int reflectsan_rt_witness_text_range(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t arena_size, uint32_t offset, uint32_t length);
int reflectsan_rt_witness_parser(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const reflectsan_rt_parser_witness* witness);
int reflectsan_rt_witness_ondemand_token_pointer(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t token_offset);
int reflectsan_rt_witness_ondemand_token_index(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t token_index);
int reflectsan_rt_witness_ondemand_depth_walk(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t self_index, size_t depth);
int reflectsan_rt_witness_simd_block(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const reflectsan_rt_simd_block_witness* witness);
int reflectsan_rt_witness_stream_segment(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t input_size, size_t begin, size_t end);
int reflectsan_rt_witness_stream_rebase(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t source_size, size_t base, size_t length);
int reflectsan_rt_witness_patch_path_token(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* token, size_t length);
int reflectsan_rt_witness_patch_frame_next(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t source_size, size_t next);
int reflectsan_rt_witness_patch_node(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    uint8_t kind_value);
int reflectsan_rt_witness_builder_mark(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t mark, size_t current_size);
int reflectsan_rt_witness_builder_mark_history(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t mark, size_t current_size, size_t previous_end);
int reflectsan_rt_witness_builder_node_index(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t node_count, size_t index);
int reflectsan_rt_witness_builder_size(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t current_size, size_t add_size);
int reflectsan_rt_witness_builder_pool_class(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t requested_bytes, size_t size_class, size_t min_bytes,
    size_t class_count);
int reflectsan_rt_witness_escape_decode(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* decoded, size_t length);
int reflectsan_rt_witness_utf8(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* text, size_t length);

/*
 * Deterministic replay helpers mirroring the module replay contracts.
 * canonical_options renders the sorted option string excluding artifact_dir,
 * and command renders the replay command line without a trailing newline.
 * Both fixed renderers return the exact byte length, write up to capacity
 * bytes, leave bytes past the written prefix untouched, and set *complete
 * (when non-null) to 1 only when the text fit. Null options and options whose
 * mode is outside fast, full, fuzz, or ci produce no output and return 0.
 */
size_t reflectsan_rt_replay_canonical_options(
    const reflectsan_rt_options* options, char* buffer, size_t capacity,
    int* complete);
size_t reflectsan_rt_replay_command(const reflectsan_rt_options* options,
                                    char* buffer, size_t capacity,
                                    int* complete);

/*
 * Computes the canonical replay SHA-256 over length-prefixed schema, tool
 * version, ABI version, mode, canonical options, and input bytes. Returns 1
 * and writes 64 lowercase hex digits plus a NUL terminator on success. Returns
 * 0 without writing output when options, out_sha256, or capacity is invalid,
 * when options->mode is out of range, or when input is null with nonzero
 * input_size.
 */
int reflectsan_rt_replay_sha256(const reflectsan_rt_options* options,
                               const void* input, size_t input_size,
                               char* out_sha256, size_t out_capacity);

/*
 * Deterministic reflectsan.replay.v1 metadata renderer matching the module
 * field order, escaping, and trailing newline. report may be an empty state;
 * sha256 is echoed as supplied. The fixed renderer follows the same buffer
 * and *complete contract as the report renderer. The streaming renderer
 * returns 1 when all chunks are accepted and 0 on invalid input or rejection.
 * Null inputs and an out-of-range options->mode produce no output and return
 * 0 without calling the callback.
 */
size_t reflectsan_rt_replay_render_meta_fixed(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, size_t input_size,
    const char* sha256, char* buffer, size_t capacity, int* complete);
int reflectsan_rt_replay_write_meta_json(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, size_t input_size,
    const char* sha256, reflectsan_rt_report_write_function write,
    void* context);

/*
 * Writes input.bin, report.json, meta.json, and command.txt under
 * <artifact_dir>/<sha256>/ and fills artifact with the hash and directory.
 * declared_input_size uses REFLECTSAN_RT_NO_VALUE to select input_size for the
 * report input_size field; meta.json always records the actual input_size.
 * options->artifact_dir must contain a NUL terminator within its fixed array;
 * an unterminated value is an invalid argument. options->mode must be fast,
 * full, fuzz, or ci. The artifact and error outputs are cleared on entry.
 * All four files are staged in a temporary sibling directory and published
 * by renaming the completed directory into place. A failed call removes the
 * staging directory and leaves no partial artifact directory. When the target
 * directory already exists, its entries at the four artifact paths must be
 * regular files; directories and symlinks fail with detail "failed to write
 * <name>" before any staged file is published. Directory creation or
 * publication failures use detail "failed to create artifact directory" or
 * "failed to publish artifact directory". Returns 1 on success and 0 on
 * invalid arguments (including an out-of-range mode, reported with
 * INVALID_ARGUMENT and detail "invalid mode"), an empty artifact_dir,
 * filesystem failure, or allocation failure (reported with ALLOCATION_FAILURE
 * and detail "failed to allocate replay artifact memory"), filling error with
 * a stable code and detail. No C++ exception escapes this C ABI entry point.
 */
int reflectsan_rt_replay_write_artifact(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, const void* input,
    size_t input_size, size_t declared_input_size,
    reflectsan_rt_replay_artifact* artifact,
    reflectsan_rt_replay_error* error);

/*
 * Deterministic shadow name helpers. Enum-valued C ABI parameters are passed
 * as int so out-of-range C enum values remain defined and return "unknown".
 */
const char* reflectsan_rt_region_name(int value);
const char* reflectsan_rt_allocation_state_name(int value);
const char* reflectsan_rt_provenance_kind_name(int value);

/*
 * Deterministic shadow, allocation state, provenance, and quarantine API
 * mirroring reflect.sanitize.shadow::shadow_runtime default capacities.
 * Zero-size allocations are points and overlap a record when the point falls
 * inside or on that record's boundary.
 * Diagnostic outputs are cleared on entry; on failure the diagnostic is filled
 * and the result is NULL or 0. Returned record pointers reference state
 * storage and remain valid until the next mutation. Detail strings are static
 * and truncated deterministically to the fixed diagnostic capacity.
 * allocate rejects a region outside the five documented region kinds with
 * SHADOW_INVALID_REGION ("allocation region is out of range") before other
 * field validation. append_provenance rejects a kind outside the six
 * documented provenance kinds with SHADOW_INVALID_PROVENANCE_KIND
 * ("provenance kind is out of range") before capacity and parent validation.
 */
int reflectsan_rt_shadow_init(reflectsan_rt_shadow_state* state,
                              size_t quarantine_bytes,
                              uintptr_t window_base);
size_t reflectsan_rt_shadow_record_count(
    const reflectsan_rt_shadow_state* state);
size_t reflectsan_rt_shadow_quarantine_count(
    const reflectsan_rt_shadow_state* state);
size_t reflectsan_rt_shadow_quarantine_bytes(
    const reflectsan_rt_shadow_state* state);
size_t reflectsan_rt_shadow_provenance_count(
    const reflectsan_rt_shadow_state* state);
const reflectsan_rt_allocation_record* reflectsan_rt_shadow_record_by_id(
    const reflectsan_rt_shadow_state* state, uint64_t id);
int reflectsan_rt_shadow_value(const reflectsan_rt_shadow_state* state,
                               uintptr_t address, uint8_t* out_value);
int reflectsan_rt_shadow_append_provenance(
    reflectsan_rt_shadow_state* state, int kind, uint32_t site_id,
    int32_t parent, int32_t* out_node, reflectsan_rt_diagnostic* error);
const reflectsan_rt_allocation_record* reflectsan_rt_shadow_allocate(
    reflectsan_rt_shadow_state* state, uintptr_t base, size_t size,
    int region, uint32_t allocator_tag,
    uint32_t alloc_site_id, int32_t provenance, uint32_t scope_id,
    uint32_t frame_id, uint32_t arena_id, uint64_t arena_epoch,
    reflectsan_rt_diagnostic* error);
const reflectsan_rt_allocation_record* reflectsan_rt_shadow_free(
    reflectsan_rt_shadow_state* state, uintptr_t base, uint32_t allocator_tag,
    uint32_t free_site_id, reflectsan_rt_diagnostic* error);
int reflectsan_rt_shadow_leave_scope(reflectsan_rt_shadow_state* state,
                                     uint32_t scope_id, size_t* out_changed,
                                     reflectsan_rt_diagnostic* error);
int reflectsan_rt_shadow_return_frame(reflectsan_rt_shadow_state* state,
                                      uint32_t frame_id,
                                      size_t* out_changed,
                                      reflectsan_rt_diagnostic* error);
const reflectsan_rt_allocation_record* reflectsan_rt_shadow_check_access(
    const reflectsan_rt_shadow_state* state,
    const reflectsan_rt_access_query* query, reflectsan_rt_diagnostic* error);
int reflectsan_rt_shadow_check_generation(
    const reflectsan_rt_shadow_state* state, uintptr_t base,
    uint64_t expected_generation, reflectsan_rt_diagnostic* error);

#ifdef __cplusplus
}
#endif

#endif
