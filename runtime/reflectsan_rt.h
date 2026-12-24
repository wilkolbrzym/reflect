#ifndef REFLECTSAN_RT_H
#define REFLECTSAN_RT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REFLECTSAN_RT_ABI_VERSION 1U
#define REFLECTSAN_RT_SITE_MANIFEST_COUNT 20U
#define REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY 256U
#define REFLECTSAN_RT_ERROR_KEY_CAPACITY 64U
#define REFLECTSAN_RT_ERROR_DETAIL_CAPACITY 192U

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

/* Runtime ABI and schema identifiers. */
uint32_t reflectsan_rt_abi_version(void);
const char* reflectsan_rt_tool_version(void);
const char* reflectsan_rt_report_schema(void);
const char* reflectsan_rt_replay_schema(void);

/* Mode helpers. parse_mode returns 1 on success and 0 on invalid input. */
const char* reflectsan_rt_mode_name(reflectsan_rt_mode value);
int reflectsan_rt_parse_mode(const char* text, reflectsan_rt_mode* out);
int reflectsan_rt_mode_compatible(reflectsan_rt_mode compiled,
                                  reflectsan_rt_mode selected);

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
 * runtime. On failure *out is untouched, error is filled when non-null, and 0
 * is returned. The C ABI bounds artifact_dir to a fixed capacity and rejects
 * longer values with invalid_value. Error key and detail strings are
 * NUL-terminated and truncated deterministically to their fixed capacities.
 */
int reflectsan_rt_options_defaults(reflectsan_rt_mode mode,
                                   reflectsan_rt_options* out);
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

#ifdef __cplusplus
}
#endif

#endif
