# `reflect.sanitize` (core, runtime, and shadow)

Status: experimental, opt-in ReflectSan layers. `reflect.sanitize.core`,
`reflect.sanitize.runtime`, and `reflect.sanitize.shadow` provide pure
deterministic witness validators, the complete `reflectsan.report.v1` JSON
report writer with allocation-free fixed-buffer and streaming renderers, strict
option parsing, thread-local runtime state defined once in a compiled module
implementation unit, and a deterministic fixed-capacity shadow, allocation,
provenance, and quarantine slice. When `REFLECTSAN_ENABLE` or
`REFLECTSAN_WITNESS` is enabled, CMake also builds the standalone
`reflectsan_rt` C ABI static library target from `runtime/reflectsan_rt.h` and
`runtime/reflectsan_rt.cpp`; normal builds do not define or link it.
Reflect-aware witness hooks compile only
when `REFLECTSAN_WITNESS=ON`; normal builds do not import or run them. The
optional `reflectsan` CLI builds only when `REFLECT_BUILD_TOOLS=ON` and
provides deterministic `inspect`, `replay`, `manifest`, `compile`, `run`, and
`help` subcommands. The optional Clang compiler pass prototype builds only when
`REFLECTSAN_PLUGIN=clang` (default `OFF`), which requires LLVM 23 development
headers and `clang++-23`, and does not change the `reflect` target or enable
witness hooks. The required sanitize matrix builds and runs the ReflectSan
witness configuration for GCC 16 and Clang 23, and the opt-in
`.github/workflows/reflectsan.yml` workflow runs full, fuzz, and witness jobs.
The remaining proposed work described in
[../design/reflectsan.md](../design/reflectsan.md) includes the full Clang
check inventory beyond the implemented scalar integer arithmetic slice,
automatic hook insertion, the GCC plugin, pass-to-runtime report and replay
integration, and the full ASan/UBSan benchmark matrix.

## Modules and exports

`reflect.sanitize.core` exports the std-only validators and report writers;
`reflect.sanitize.runtime` exports modes, option layers, site identities, the
runtime state, and hook entry points; `reflect.sanitize.shadow` exports the
deterministic shadow and lifetime slice. `reflect.sanitize` keeps the
engine-kind `check_dom` wrapper and re-exports the core API.

| Export | Purpose |
| --- | --- |
| `category`, `category_name`, `category_of` | Range-based category (`reflect`, `address`, `temporal`, `arithmetic`, `type`, `config`) |
| `code`, `code_name` | Stable numeric diagnostic codes and snake_case names across reserved ranges |
| `diagnostic`, `provenance_entry`, `site_location`, `validation_result` | First-violation description with optional path, provenance, and site metadata |
| `parser_witness`, `check_parser` | Parser boundary witness: position, source offset overflow, depth maximum, pending member state |
| `check_ondemand_token_pointer`, `check_ondemand_token_index`, `check_ondemand_depth_walk` | On-demand token pointer, token index, and depth walk witnesses |
| `simd_block_witness`, `check_simd_block` | SIMD block bounds, valid-mask popcount, and observed-mask containment witness |
| `check_stream_segment`, `check_stream_rebase` | Stream framing bounds and error rebase overflow witnesses |
| `check_patch_path_token`, `check_patch_frame_next`, `check_patch_node` | Patch path decode UTF-8, traversal frame bounds, and copied node kind witnesses |
| `check_builder_mark` | Builder element or member mark does not exceed the current table size |
| `check_builder_mark_history` | Cross-call LIFO mark history: mark fits the table, history floor fits the table, and mark does not precede the last closed range |
| `check_builder_node_index` | Builder push index lies below the post-push node table and fits `uint32_t` |
| `check_builder_size` | Builder append start and end offsets fit the `uint32_t` range |
| `check_builder_pool_class` | Pool allocator size class covers the request and is in range |
| `check_escape_decode` | Decoded escaped or raw string output is valid UTF-8 |
| `check_text_range` | Validate a 32-bit text arena slice against an arena size |
| `check_dom` | Validate flat document node, element, member, and text invariants |
| `check_tape` | Validate preorder structural tape tokens against the source input |
| `check_utf8` | RFC 3629 UTF-8 validation with exact failure codes |
| `report_builder`, `render_report_json`, `render_report_json_fixed`, `write_report_json` | Deduplicating report builder and complete fixed-field v1 JSON writers into strings, fixed buffers, or streamed chunks without heap allocation |
| `sha256_hex`, `sha256_hasher` | Deterministic SHA-256 used for replay artifact naming |
| `shadow_runtime`, `allocation_record`, `provenance_node`, `quarantine_entry`, `access_query` | Fixed-capacity shadow, allocation state machine, provenance chains, and quarantine ring slice |

All validators return the first violation in a documented fixed order. None
consult the clock, random state, allocation addresses, or environment.
`check_tape` keeps validation frames inline for depths up to 512 and falls back
to a heap stack only when `max_depth` allows deeper containers; if the fallback
allocation fails it returns `runtime_internal_failure` with detail
`tape frame stack allocation failed`. The engine-kind
`reflect.sanitize::check_dom` wrapper validates the witness spans directly
without allocating.

## C ABI runtime library

`REFLECTSAN_ENABLE=ON` or `REFLECTSAN_WITNESS=ON` builds the static library
target `reflectsan_rt` (alias `reflect::reflectsan_rt`) from
`runtime/reflectsan_rt.cpp` with the public C header
`runtime/reflectsan_rt.h`. The target uses C++17 without C++ modules, does not
link or import `reflect`, and has no AVX2-only requirements. All exported
symbols and structs have C linkage and fixed-width fields.

`REFLECTSAN_RT_ABI_VERSION` is the compile-time ABI version and
`reflectsan_rt_abi_version()` returns the linked runtime version. The version
is incremented for any incompatible change to exported prototypes, public
types, manifest constants, or manifest contents; callers must compare the two
values and reject a mismatch deterministically. Version 2 supersedes the
incompatible version 1 surface, and replay hashes include the ABI version.

| Export | Purpose |
| --- | --- |
| `reflectsan_rt_abi_version`, `reflectsan_rt_tool_version`, `reflectsan_rt_report_schema`, `reflectsan_rt_replay_schema` | Stable ABI version 2, tool version `0.1.0`, and schema identifiers |
| `reflectsan_rt_mode_name`, `reflectsan_rt_parse_mode`, `reflectsan_rt_mode_compatible` | Mode names, strict mode parsing, and compiled/runtime compatibility |
| `reflectsan_rt_compiled_default_mode`, `reflectsan_rt_compiled_default_quarantine_bytes`, `reflectsan_rt_compiled_default_report_limit` | Build-time ReflectSan defaults matching the module runtime |
| `reflectsan_rt_site_key`, `reflectsan_rt_site_id`, `reflectsan_rt_site_manifest_count`, `reflectsan_rt_site_manifest`, `reflectsan_rt_site_manifest_valid`, `reflectsan_rt_site_find` | Deterministic 64-bit FNV-1a site key, folded 32-bit site id, and sorted 25-site manifest |
| `reflectsan_rt_options_defaults`, `reflectsan_rt_parse_options` | Deterministic mode defaults and strict `key=value` parsing with fixed `reflectsan_rt_options` and `reflectsan_rt_option_error` |
| `reflectsan_rt_region_name`, `reflectsan_rt_allocation_state_name`, `reflectsan_rt_provenance_kind_name` | Deterministic name helpers for shadow enums |
| `reflectsan_rt_shadow_init`, `reflectsan_rt_shadow_record_count`, `reflectsan_rt_shadow_quarantine_count`, `reflectsan_rt_shadow_quarantine_bytes`, `reflectsan_rt_shadow_provenance_count`, `reflectsan_rt_shadow_record_by_id`, `reflectsan_rt_shadow_value` | Fixed-capacity shadow state initialization, queries, and shadow cell lookup |
| `reflectsan_rt_shadow_append_provenance`, `reflectsan_rt_shadow_allocate`, `reflectsan_rt_shadow_free`, `reflectsan_rt_shadow_leave_scope`, `reflectsan_rt_shadow_return_frame`, `reflectsan_rt_shadow_check_access`, `reflectsan_rt_shadow_check_generation` | Deterministic allocation, free/quarantine, scope/frame, access, generation, and provenance operations with fixed `reflectsan_rt_diagnostic` output |
| `reflectsan_rt_category_of`, `reflectsan_rt_category_name`, `reflectsan_rt_code_name` | Frozen numeric range category mapping and deterministic code/category names |
| `reflectsan_rt_report_init`, `reflectsan_rt_report_add`, `reflectsan_rt_report_entry_count`, `reflectsan_rt_report_dropped_count`, `reflectsan_rt_report_limit`, `reflectsan_rt_report_entry_at` | Caller-owned fixed-capacity report state (32 retained entries) with dedup, cap, contiguous sequence assignment, and dropped accounting |
| `reflectsan_rt_report_render_fixed`, `reflectsan_rt_report_write_json` | Deterministic `reflectsan.report.v1` fixed-buffer and streaming renderers |
| `reflectsan_rt_replay_canonical_options`, `reflectsan_rt_replay_command`, `reflectsan_rt_replay_sha256`, `reflectsan_rt_replay_render_meta_fixed`, `reflectsan_rt_replay_write_meta_json`, `reflectsan_rt_replay_write_artifact` | Canonical replay options, command line, SHA-256, `reflectsan.replay.v1` metadata renderers, and deterministic replay artifact writer |
| `reflectsan_rt_witness_check_text_range`, `reflectsan_rt_witness_check_parser`, `reflectsan_rt_witness_check_ondemand_token_pointer`, `reflectsan_rt_witness_check_ondemand_token_index`, `reflectsan_rt_witness_check_ondemand_depth_walk`, `reflectsan_rt_witness_check_simd_block`, `reflectsan_rt_witness_check_stream_segment`, `reflectsan_rt_witness_check_stream_rebase`, `reflectsan_rt_witness_check_patch_path_token`, `reflectsan_rt_witness_check_patch_frame_next`, `reflectsan_rt_witness_check_patch_node`, `reflectsan_rt_witness_check_builder_mark`, `reflectsan_rt_witness_check_builder_mark_history`, `reflectsan_rt_witness_check_builder_node_index`, `reflectsan_rt_witness_check_builder_size`, `reflectsan_rt_witness_check_builder_pool_class`, `reflectsan_rt_witness_check_escape_decode`, `reflectsan_rt_witness_check_utf8` | Pure deterministic witness validators returning 1 on success or 0 with a fixed `reflectsan_rt_diagnostic` matching the module code, fields, and static detail |
| `reflectsan_rt_witness_init`, `reflectsan_rt_witness_text_range`, `reflectsan_rt_witness_parser`, `reflectsan_rt_witness_ondemand_token_pointer`, `reflectsan_rt_witness_ondemand_token_index`, `reflectsan_rt_witness_ondemand_depth_walk`, `reflectsan_rt_witness_simd_block`, `reflectsan_rt_witness_stream_segment`, `reflectsan_rt_witness_stream_rebase`, `reflectsan_rt_witness_patch_path_token`, `reflectsan_rt_witness_patch_frame_next`, `reflectsan_rt_witness_patch_node`, `reflectsan_rt_witness_builder_mark`, `reflectsan_rt_witness_builder_mark_history`, `reflectsan_rt_witness_builder_node_index`, `reflectsan_rt_witness_builder_size`, `reflectsan_rt_witness_builder_pool_class`, `reflectsan_rt_witness_escape_decode`, `reflectsan_rt_witness_utf8` | Caller-owned single-thread witness hook state with `checks_checked`, `violations_seen`, `violation_seen`, and fixed 32-entry report state; hooks record diagnostics with resolved site locations |

`reflectsan_rt_options` carries mode, quarantine bytes, report limit, five
boolean flags, and a fixed 256-byte `artifact_dir`. Enum-valued C ABI inputs
are passed as `int` so out-of-range C enum values remain defined: name helpers
return `"unknown"` and mode checks return zero instead of loading an invalid
enum value. Operation inputs validate their enum ranges deterministically:
`reflectsan_rt_shadow_allocate` rejects a region outside the five documented
region kinds with `REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION` (2006) and detail
`"allocation region is out of range"` before other field validation;
`reflectsan_rt_shadow_append_provenance` rejects a kind outside the six
documented provenance kinds with
`REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND` (2007) and detail
`"provenance kind is out of range"` before capacity and parent validation;
replay helpers reject `options.mode` outside `fast`, `full`, `fuzz`, or `ci`
(fixed renderers and streaming helpers return zero without output, and
`reflectsan_rt_replay_write_artifact` returns zero with
`REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT` and detail `"invalid mode"`). Invalid
enum diagnostics set `index`, `offset`, and `length` to
`REFLECTSAN_RT_NO_VALUE` and `limit` to the number of documented enum values.
`reflectsan_rt_parse_options`
matches the module parser for keys, precedence, validation, and error codes;
values that exceed the fixed artifact directory capacity or error string
capacities are rejected or truncated deterministically. On failure the output
options struct is untouched. `reflectsan_rt_site_manifest_valid` recomputes
every descriptor and checks strict `site_id` ordering and unique keys.

`reflectsan_rt_shadow_state` is a caller-owned fixed-capacity struct matching
the default `shadow_runtime` capacities: 64 allocation records, 64 quarantine
entries, 128 provenance nodes, and a 32768-byte shadow window with 8-byte
granules. `reflectsan_rt_shadow_init` resets the state and fills the shadow
window with `0xF1`. The operation functions mirror the module state machine,
never dereference memory, clear the `reflectsan_rt_diagnostic` output on entry,
return `NULL` or `0` on failure while filling the diagnostic code and numeric
bounds, and return record pointers that stay valid until the next mutation.
`reflectsan_rt_code` provides the stable numeric shadow/arena/runtime code
constants used by those diagnostics.

`reflectsan_rt_report_state` is a caller-owned fixed-capacity report builder
matching the module report dedup, sequence, string, and provenance rules for
at most `REFLECTSAN_RT_REPORT_ENTRY_CAPACITY` (32) retained entries. This
fixed C ABI capacity is independent of `REFLECTSAN_REPORT_LIMIT`: the compiled
default report limit and configured `report_limit` option may be larger, and
`reflectsan_rt_report_init` clamps the effective limit to 32 while entries
beyond it increment `dropped_count`. `reflectsan_rt_witness_state` embeds this
report state and inherits the same 32-entry cap. Rendering functions match the
module field order, escaping, optional null fields, and trailing newline; the
fixed renderer returns the exact byte length, writes up to the supplied
capacity, leaves bytes past the written prefix untouched, and reports
completeness. The replay helpers mirror the module canonical options,
command line, length-prefixed SHA-256, and metadata JSON. Their fixed
renderers use the same buffer contract, and `reflectsan_rt_replay_sha256`
writes 64 lowercase hex digits plus a NUL terminator. Replay artifact writing
uses fixed `reflectsan_rt_replay_artifact` and `reflectsan_rt_replay_error`
outputs and writes the same four files under `<artifact_dir>/<sha256>/` as the
module writer with the same staging, publication, and cleanup contract; error
details are deterministic and exclude absolute paths.

C ABI tests are `tests/sanitize/reflectsan_rt_c_test.c`, a C11 executable
linked only against `reflectsan_rt` to prove independent use without the
module, and `tests/sanitize/reflectsan_rt_parity.cpp`, which compares ABI
metadata, site tuples, manifest rows, compiled defaults, mode compatibility,
parsed options, configuration errors, shadow state transitions, diagnostics,
shadow cells, report state and renderers, replay options, command text,
SHA-256, metadata, artifact file bytes, pure witness diagnostics, and witness
hook state/report bytes against `reflect.sanitize.runtime`,
`reflect.sanitize.core`, and `reflect.sanitize.shadow`. Module, runtime,
shadow, witness, report-limit, allocation-failure, and replay tests live
under `tests/sanitize`, and CLI tests live under `tools/reflectsan`. DOM
and tape span witnesses remain in-process because their fixed-capacity C ABI
representations are not yet defined.

`reflectsan_rt_witness_state` pairs the fixed report state with a monotonic
`checks_checked` counter, `violations_seen`, `violation_seen`, and thread id 0.
`reflectsan_rt_witness_init` clears the state and applies the fixed
`reflectsan_rt_report_init` limit rules. Each hook clears its local diagnostic,
increments `checks_checked`, returns 1 on success, and on failure sets the
violation counters, resolves the site location from the manifest, and records
the diagnostic through `reflectsan_rt_report_add`. Hooks return 0 without
recording when the state or a parser/SIMD block witness pointer is null; text
pointers that are null are treated as empty text. Pure validators clear their
diagnostic output on entry, return 1 when the witness holds, and return 0 with
the exact module diagnostic code, fields, and detail otherwise.

## Diagnostic fields and code ranges

`diagnostic` fields use `no_value` (`std::numeric_limits<std::size_t>::max`)
when not applicable:

- `index`: position of the offending table entry or byte.
- `offset` and `length`: offending byte range or scalar value.
- `limit`: actual bound that was exceeded.
- `detail`: static ASCII description used as part of deduplication.
- `path` and `provenance`: optional witness context, copied into report
  storage when added.

Numeric code ranges are frozen and never reused: 1000-1999 reflect witnesses,
2000-2999 address, 3000-3999 temporal, 4000-4999 arithmetic, 5000-5999 type,
6000-6999 config/runtime. `category_of` classifies by range.
`shadow_invalid_region` (2006) and `shadow_invalid_provenance_kind` (2007)
report out-of-range C ABI enum inputs in the address range.

`check_text_range` checks offset first (`text_offset_out_of_range`), then
length using subtraction (`text_range_out_of_bounds`), so a full-width length
cannot wrap.

`check_dom` validates in this order: degenerate empty document (node, element,
and member tables all empty with `root_index` zero), root index
(`dom_root_out_of_range`; with an empty node table only a zero root is
accepted), node zero kind (`dom_node_zero_not_null`, for non-empty node
tables), nodes in index order (kind, flag, slice bounds), elements in index
order, then members in index order (key offset, key length, value index). A
node `flag` is valid only for `boolean` and raw-token `floating` nodes. Text,
array, and object slices must satisfy `offset <= total && length <= total -
offset`. Empty node tables with non-empty element or member tables therefore
still validate those tables against a zero node count.

`check_tape` validates preorder tokens in this order: non-empty tape, token
kind, single root/trailing token, range order and input bounds, non-empty
range, kind-specific lexical shape (quoted strings, exact literals, number
prefix, container delimiters), container `subtree_end`, nesting depth, parent
subtree containment, object key/value alternation, and direct child/member
counts when a container subtree closes. `count` is the direct element count
for arrays and the member count for objects.

`check_parser` validates parser position against input size, source base plus
input size against uint32 offset capacity, depth against `max_depth`, and that
no pending member indexes remain at a completed value boundary when
`require_empty_pending` is set. `check_ondemand_token_pointer` requires the
token offset to be below the token count; `check_ondemand_token_index` requires
the token index to be below the token count; `check_ondemand_depth_walk`
requires a non-empty token array, a token index in range, and depth not above
the preceding token count. `check_simd_block` requires the block range inside
the input, `block_length <= 64`, the valid-mask popcount equal to
`block_length`, and observed mask bits inside the valid mask. A valid-mask
popcount mismatch reports the popcount in `offset`, `block_length` in `length`,
and `64` in `limit`; observed mask bits outside the valid mask report the block
offset in `offset`, the outside-bit popcount in `length`, and `block_length` in
`limit`, both with `simd_mask_count_mismatch`.

`check_stream_segment` validates ordered stream segment bounds inside the
input. `check_stream_rebase` validates that a stream error base plus relative
length stays inside the full source without overflow. `check_patch_path_token`
maps invalid UTF-8 in a decoded pointer token to
`patch_path_decode_invalid`. `check_patch_frame_next` validates traversal
frame next indexes against source size, and `check_patch_node` validates copied
node kinds.

`check_utf8` reports the sequence start in `offset`, the offending byte in
`index`, and input size in `limit`. It distinguishes truncated sequences,
invalid leads, invalid continuations, overlong forms, surrogates, and code
points above U+10FFFF.

`check_builder_mark` reports `builder_mark_nonmonotonic` when a builder element
or member mark exceeds the current table size; the builder keeps its existing
fallback behavior while the witness records the invalid mark.
`check_builder_mark_history` validates in this order: mark within the current
table, previous closed range end within the current table, and mark not before
the previous closed range end. It reports `builder_mark_nonmonotonic` with the
offending mark/value in `offset` and `length` and the current table size in
`limit`, keeping LIFO mark usage monotonic across builder calls.

`check_builder_node_index` validates in this order: non-empty post-push node
table, index below the table size, and index within the `uint32_t` range,
reporting `builder_node_index_overflow`. `check_builder_size` rejects an append
whose own size or end offset (`current_size + add_size`) exceeds `uint32_t`,
reporting `builder_size_truncated` with the start offset in `offset`, append
size in `length`, and `UINT32_MAX` in `limit`. `check_builder_pool_class`
requires a non-empty request, positive minimum block size and class count, a
class index in `[0, class_count]`, a pooled class that is the smallest class
covering the request, and the `class_count` sentinel only for requests above
the largest pooled class, reporting `builder_pool_class_invalid`.

`check_escape_decode` validates decoded escaped or raw string output as UTF-8
and reports `escape_decode_invalid` with the underlying UTF-8 failure's
`index`, `offset`, `length`, and `limit` preserved; overlong encodings,
surrogates, truncated sequences, invalid leads or continuations, and code
points above U+10FFFF are rejected.

## Runtime and options

`parse_option_layer` parses strict `key=value` tokens separated by commas or
ASCII whitespace. Supported keys are `mode`, `quarantine_bytes`,
`report_limit`, `continue_mode`, `exit_on_error`, `symbolize`,
`flush_each_report`, `unsigned_overflow`, and `artifact_dir`. Unknown keys,
empty values, invalid values, conflicting duplicates, `seed`, and a missing
`artifact_dir` in `fuzz` mode are stable configuration errors. Identical
duplicates are accepted. `unsigned_overflow=true` is available in `full`,
`fuzz`, and `ci` modes only. `resolve_option_layers` applies CLI, environment,
then runtime configuration precedence; `resolve_from_environment` reads
`REFLECTSAN_OPTIONS` and returns `invalid_value` with key `variable` when the
environment variable name is null or empty.

Build mode constrains runtime mode compatibility: a `fast` build accepts only
`fast` runtime options while `full`, `fuzz`, and `ci` builds accept every
runtime mode. The witness hook set is identical across modes: with
`REFLECTSAN_WITNESS=ON`, CMake compiles the same hooks for every
`REFLECTSAN_MODE` value, and hook entry points do not inspect the selected
mode. For the current witness surface, `fast` differs only in option
compatibility (`unsigned_overflow=true` is rejected), the default
`quarantine_bytes` of 0 for `fast` (versus the compiled default, normally
1048576), compiled/runtime mode constraints, and the mode name in reports.
Normal builds without ReflectSan definitions do not enforce a compiled
restriction.

`runtime_state::policy(code)` is per category. Configuration codes fail closed
with exit code 3. In `continue_mode` or with `exit_on_error=false`, only
Reflect witness codes are collected (`record_only`); address, temporal,
arithmetic, and type categories stay fatal. In `ci` mode fatal categories
return `exit_two`, otherwise `abort_process`. The process-wide thread registry
assigns thread id 0 to the first thread touching the runtime and later ids in
registration order.

The active runtime state, thread registry, and sorted site manifest are
defined once in the compiled module implementation unit
`src/sanitize/runtime_impl.cpp` (module `reflect.sanitize.runtime`) instead of
as inline function-local statics in the interface. Importers share one state
instance and one manifest table per linked runtime.

## Report writer

`report_builder` retains an entry only after duplicate and cap checks, so
sequence numbers are contiguous per `thread_id` over retained entries,
starting at zero for each thread. A diagnostic is a
duplicate when `(site_id, thread_id, code, index, offset, length, limit, path,
detail, provenance)` matches an existing entry; the first occurrence wins and
increments `dropped_count`. Entries past the configured cap are also counted
in `dropped_count`. Detail, path, file, function, and provenance strings are
copied into report storage as owned `std::string` and `owned_provenance`
values, so temporary caller strings remain safe. `report_entry::error` keeps
only the scalar diagnostic fields; its `detail`, `path`, and `provenance`
views are cleared when copied, so `report_entry` never exposes non-owning
views into caller storage. Read the owning `report_entry` fields for text.

`render_report_json(report, mode, input_size)` returns compact JSON with fixed
field order and a trailing newline:

```json
{"schema":"reflectsan.report.v1","mode":"full","input_size":null,"error_count":0,"dropped_count":0,"errors":[]}
```

Each error entry contains `sequence`, `thread_id`, `site_id`, `category`,
`code`, `name`, `index`, `offset`, `length`, `limit`, `file`, `line`,
`column`, `function`, `path`, `detail`, and `provenance` in that order.
Unavailable optional fields are `null`. String fields are valid RFC 8259 JSON
strings with a deterministic UTF-8 contract: printable ASCII bytes from
`0x20` through `0x7E` other than quote and backslash are emitted unchanged;
quote, backslash, newline, carriage return, and tab use short escapes;
remaining ASCII control bytes below `0x20` and `0x7F` use lowercase `\u00xx`;
valid UTF-8 sequences are emitted byte-for-byte; and bytes that are not part
of a valid UTF-8 sequence (invalid lead, bad continuation, truncated sequence,
overlong form, surrogate, or code point above U+10FFFF) are escaped
individually as lowercase `\u00xx`. Valid UTF-8 input therefore keeps its JSON
string value (for example `"é"` remains U+00E9 rather than mojibake), while
invalid input bytes stay deterministic ASCII escapes that standard JSON
consumers decode as U+00XX. Provenance is an ordered array of
`{\"kind\",\"site_id\",\"detail\"}` objects or `null`.
`append_report_entry_json` writes one entry with the same fixed field order.

`render_report_json_fixed(report, buffer, capacity, mode, input_size)` renders
into a caller-owned buffer without heap allocation, returns the exact required
byte length and a completeness flag, treats a null buffer as zero capacity,
and leaves bytes past the buffer capacity untouched. `write_report_json(callback, context, report, mode, input_size)`
streams identical bytes in 4096-byte stack chunks without heap allocation and
returns false when the callback is null or rejects a chunk. The fatal runtime
path uses the streaming writer for stderr, so fatal reporting does not depend
on general heap allocation; `write_active_report_json` exposes that path
directly. `report_builder` accepts any entry limit without preallocating the
full limit, so extreme configured limits do not fail at construction.

## Shadow, allocation, provenance, and quarantine slice

`reflect.sanitize.shadow::shadow_runtime` is a deterministic, allocation-free,
fixed-capacity slice over caller-supplied numeric addresses. It never
dereferences memory. Template parameters bound allocation records, quarantine
entries, provenance nodes, and shadow window bytes. The default-capacity
variant is also exposed through the standalone `reflectsan_rt` C ABI.

- `allocate` validates non-null, 8-byte-aligned bases, range overflow, shadow
  window containment, provenance indexes, and overlap with occupied records.
  Zero-size allocations are points and overlap a record when the point falls
  inside or on that record's boundary, keeping zero-size access lookup
  unambiguous. Freed and recycled records do not reserve their range; a new
  allocation overlapping one replaces the first matching reusable slot with a
  new id and incremented generation. Records are created directly in the
  `live` state with monotonic ids.
- `free_block` requires an exact heap or arena base, matching allocator tag,
  and a live state. Interior, stack, global, return-slot, and recycled bases
  report `shadow_invalid_free`; tag mismatches report
  `shadow_mismatched_free`; repeated frees report `shadow_double_free`.
- Frees enter a FIFO quarantine ring measured in bytes and entries. Oldest
  entries are evicted in free order until the new entry fits. Allocations
  larger than the quarantine byte capacity bypass quarantine and are recycled
  immediately; a zero capacity leaves freed records in the `freed` state.
  Eviction transitions `quarantined -> recycled` and increments the
  generation.
- `leave_scope` transitions live stack records in a scope to `scope_left`;
  `return_frame` transitions live stack and return-slot records in a frame to
  `frame_returned`. Heap and global records are unaffected.
- `check_access` evaluates in fixed order: null, alignment, record bounds,
  temporal state, expected generation, provenance, arena identity, and arena
  epoch. State failures map to `shadow_use_after_free`,
  `shadow_quarantine_access`, `shadow_use_after_scope`,
  `shadow_use_after_return`, or `shadow_stale_generation`. Unknown provenance
  (`-1`) skips only the provenance comparison; concrete mismatches report
  `shadow_provenance_mismatch`. Stale arena epochs report
  `arena_epoch_mismatch`.
- `append_provenance` appends `alloc`, `free`, `scope`, `arena`, `epoch`, or
  `copy` nodes with monotonic parent indexes and a bounded chain depth.
  `check_generation` compares a recorded pointer generation against a base.
- Shadow cells cover an 8-byte-granule window initialized to `0xF1` (redzone).
  Live allocations store 0..7 addressable bytes per granule; freed and
  recycled records store `0xF1`, scope exits `0xF2`, frame returns `0xF3`, and
  quarantined records `0xF4`.
- Table overflow fails closed with `runtime_allocation_table_overflow`,
  `runtime_provenance_overflow`, or `runtime_shadow_window_overflow` in the
  config/runtime code range. Freed and recycled allocation slots are reused in
  slot order with a new id and incremented generation.

## Replay artifacts

`replay_sha256` hashes length-prefixed schema, tool version, ABI version, mode,
canonical sorted options, and input bytes. The canonical option string excludes
`artifact_dir`, so identical violations produce the same directory name
regardless of where artifacts are written. `write_replay_artifact` writes
`input.bin`, `report.json`, `meta.json`, and `command.txt` under
`<artifact_dir>/<sha256>/`. `meta.json` contains schema
`reflectsan.replay.v1`, tool version, ABI version, mode, canonical options,
input size, SHA-256, the first error entry or `null`, and a deterministic
replay command. No timestamps, hostnames, or absolute paths are included.
The emitted `command.txt` / `replay_command` invokes `reflectsan replay`,
which revalidates the recorded options, input file, and report from the
artifact directory. A fatal violation in `fuzz` mode writes the artifact
before aborting.

Both writers stage all four files in a temporary sibling directory
`<artifact_dir>/.<sha256>.tmp/` and publish the completed directory by renaming
it to `<artifact_dir>/<sha256>/`. If any write, validation, or rename fails,
the staging directory is removed and no partial artifact directory is left
behind; an existing artifact directory is unchanged when validation fails
before publication. Before publishing over an existing artifact directory, an
existing entry at any of the four artifact file paths is accepted only when it
is a regular file; directories and symlinks fail with detail
`failed to write <name>` without publishing staged files. On success an
existing artifact directory for the same hash is replaced as a whole.
Directory creation or publication failures report
`REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR` with detail
`failed to create artifact directory` or
`failed to publish artifact directory`; the module writer returns an empty
result on any filesystem failure.

The same deterministic replay contracts are exposed by `reflectsan_rt`:
`reflectsan_rt_replay_canonical_options`, `reflectsan_rt_replay_command`,
`reflectsan_rt_replay_sha256`, `reflectsan_rt_replay_render_meta_fixed`,
`reflectsan_rt_replay_write_meta_json`, and
`reflectsan_rt_replay_write_artifact`. The C ABI writer accepts fixed
`reflectsan_rt_options` and `reflectsan_rt_report_state` inputs, clears its
fixed artifact and error outputs on entry, rejects an out-of-range
`options.mode` as an invalid argument with detail `"invalid mode"`, and maps
invalid arguments, an empty `artifact_dir`, filesystem failures, and allocation
failures (reported as `REFLECTSAN_RT_REPLAY_ALLOCATION_FAILURE` with detail
`"failed to allocate replay artifact memory"`) to stable replay error codes. No
C++ exception escapes the C ABI writer. The other replay helpers validate
`options.mode` the same way and produce no output when it is outside the four
documented modes.

## CLI tool

A failure to write command output to stdout returns exit code 3; stderr write
failures do not change the returned status.

`REFLECT_BUILD_TOOLS=ON` builds the opt-in `reflectsan` executable from
`tools/reflectsan`; normal builds do not build or link it. Subcommands are
deterministic and emit no timestamps, hostnames, or absolute paths:

- `reflectsan inspect <report.json>` (or `-` for stdin) validates the
  `reflectsan.report.v1` schema, code/name/category consistency, per-thread
  contiguous sequences, and duplicate-entry suppression, then reprints the
  report with canonical field and `(thread_id, sequence)` entry order. String
  decoding follows RFC 8259: raw UTF-8 and `\uXXXX` escapes (including
  surrogate pairs and the full U+0000..U+10FFFF range) decode to Unicode
  scalar values, and the canonical reprint emits valid UTF-8 bytes.
- `reflectsan replay --mode <mode> --options <canonical-options> --input <input.bin> --report <report.json>`:
  validates the recorded mode and canonical options, reads the recorded input
  and report files, and validates/canonicalizes the report through the same
  inspector as `inspect`. It exits zero and writes the canonical report to
  stdout on success, exits two for an invalid report, and exits three for
  usage, option, or unreadable-input errors.
- `reflectsan compile [--mode <mode>] [--dry-run] -- <compiler command>`:
  validates the mode, prepends the witness compile definitions, and executes
  the command. `--dry-run` prints the exact shell-quoted command line without
  executing it. `reflectsan compile` does not inject compiler pass flags; the
  optional Clang plugin is built with `REFLECTSAN_PLUGIN=clang` and loaded
  explicitly with `-fpass-plugin`.
- `reflectsan run [--mode <mode>] [--options <key=value>] [--dry-run] -- <binary> [args...]`:
  validates runtime options with the runtime parser, composes
  `REFLECTSAN_OPTIONS` from the mode and options, and runs the child; it
  returns the child exit code, or 128 plus the signal for a terminated child.
  `--dry-run` prints the environment prefix and shell-quoted command line.
- `reflectsan help`: prints the usage line and exits zero.
- `reflectsan manifest` validates the static site table for folded id and key
  collisions and prints the sorted `reflectsan.manifest.v1` site and proof
  table. Each site descriptor contains `site_id`, `site_key`, `file`, `line`,
  `column`, `function`, `check_class`, `proof_status`, `proof_rule`, and
  `witness_class`.

Exit codes are 0 for success, 2 for an invalid report, and 3 for usage,
unreadable input, or manifest validation failures. `reflectsan inspect` only
reads regular files up to 64 MiB (`max_report_file_bytes`); directories,
FIFOs, and larger paths are rejected through the unreadable-input path with
exit code 3. `reflect.sanitize.runtime` exports `site_descriptor`,
`site_manifest()`, and `site_manifest_valid()` for direct use by tooling and
tests.

## Opt-in witness hooks

With `REFLECTSAN_WITNESS=ON`, hooks call the runtime at deterministic site
identities for engine builder finish, text views, element/member marks, push
bounds, pool class selection, and reserve/append size checks, scanner tape
build, SIMD block classification, and string decode outputs, parser run
completion, per-value boundaries, and escaped/raw string and key decode
outputs, serializer document stringify, on-demand decoded string insertion,
typed token read, token pointer and depth walk, stream segment/rebase checks,
and patch pointer/frame/node checks. Builder mark hooks validate cross-call
LIFO monotonicity through per-table closed-range history and report
`builder_mark_nonmonotonic` at the updated site descriptors without changing
the builder fallback result. Hook failures report the first witness diagnostic
without changing library return values; valid inputs keep identical
serialization and checksums. Normal builds compile the hooks out. The same
scalar, parser, SIMD block, stream, patch, builder, UTF-8, and escape decode
witness validators and hook entry points are exported by `reflectsan_rt`.

## Compiler pass prototype

`REFLECTSAN_PLUGIN=clang` (default `OFF`) enables the optional Clang 23
new-pass-manager plugin prototype in `tools/reflectsan_plugin` and requires
LLVM 23 development headers and `clang++-23`; CMake fails with a clear message
when either is missing. The option builds the `reflectsan_plugin` module and
the `reflectsan_plugin_rt` prototype runtime without enabling witness hooks or
changing the `reflect` target. The prototype instruments scalar integer
division-by-zero, division-overflow, signed-overflow, and shift-exponent
checks, emits the deterministic `reflectsan.manifest.v1` site table (embedded
as `__reflectsan_plugin_manifest` and optionally written to a path through
`-mllvm -reflectsan-manifest=<path>` or
`REFLECTSAN_PLUGIN_MANIFEST=<path>`), and reports failures through the
prototype runtime. Build it in a separate build directory, load it with
`-fpass-plugin=<path>`, and run the opt-in `sanitize.plugin.check` self-test
when `REFLECT_BUILD_TESTS=ON`; see section 8.1 of
[../design/reflectsan.md](../design/reflectsan.md) for the rule slice, manifest
format, and workflow. `reflectsan compile` does not inject plugin flags.
