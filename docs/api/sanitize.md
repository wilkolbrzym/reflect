# `reflect.sanitize` (core and runtime)

Status: experimental, opt-in ReflectSan layers. `reflect.sanitize.core` and
`reflect.sanitize.runtime` provide pure deterministic witness validators,
the complete `reflectsan.report.v1` JSON report writer, strict option
parsing, and thread-local runtime state. Reflect-aware witness hooks compile
only when `REFLECTSAN_WITNESS=ON`; normal builds do not import or run them.
The optional `reflectsan` CLI builds only when `REFLECT_BUILD_TOOLS=ON` and
provides deterministic `inspect` and `manifest` subcommands. The compiler
pass, shadow memory runtime, and quarantine ring described in
[../design/reflectsan.md](../design/reflectsan.md) remain proposed.

## Modules and exports

`reflect.sanitize.core` exports the std-only validators and report writer;
`reflect.sanitize.runtime` exports modes, option layers, site identities,
the runtime state, and hook entry points. `reflect.sanitize` keeps the
engine-kind `check_dom` wrapper and re-exports the core API.

| Export | Purpose |
| --- | --- |
| `category`, `category_name`, `category_of` | Range-based category (`reflect`, `address`, `temporal`, `arithmetic`, `type`, `config`) |
| `code`, `code_name` | Stable numeric diagnostic codes and snake_case names across reserved ranges |
| `diagnostic`, `provenance_entry`, `site_location`, `validation_result` | First-violation description with optional path, provenance, and site metadata |
| `parser_witness`, `check_parser` | Parser boundary witness: position, source offset overflow, pending member state |
| `check_stream_segment`, `check_stream_rebase` | Stream framing bounds and error rebase overflow witnesses |
| `check_patch_path_token`, `check_patch_frame_next`, `check_patch_node` | Patch path decode UTF-8, traversal frame bounds, and copied node kind witnesses |
| `check_text_range` | Validate a 32-bit text arena slice against an arena size |
| `check_dom` | Validate flat document node, element, member, and text invariants |
| `check_tape` | Validate preorder structural tape tokens against the source input |
| `check_utf8` | RFC 3629 UTF-8 validation with exact failure codes |
| `report_builder`, `render_report_json`, `append_report_entry_json` | Deduplicating report builder and complete fixed-field v1 JSON writer |
| `sha256_hex`, `sha256_hasher` | Deterministic SHA-256 used for replay artifact naming |

All validators return the first violation in a documented fixed order. None
consult the clock, random state, allocation addresses, or environment.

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

`check_text_range` checks offset first (`text_offset_out_of_range`), then
length using subtraction (`text_range_out_of_bounds`), so a full-width length
cannot wrap.

`check_dom` validates in this order: degenerate empty document, root index
(`dom_root_out_of_range`), node zero kind (`dom_node_zero_not_null`), nodes in
index order (kind, flag, slice bounds), elements in index order, then members
in index order (key offset, key length, value index). A node `flag` is valid
only for `boolean` and raw-token `floating` nodes. Text, array, and object
slices must satisfy `offset <= total && length <= total - offset`.

`check_tape` validates preorder tokens in this order: non-empty tape, token
kind, single root/trailing token, range order and input bounds, non-empty
range, kind-specific lexical shape (quoted strings, exact literals, number
prefix, container delimiters), container `subtree_end`, nesting depth, parent
subtree containment, object key/value alternation, and direct child/member
counts when a container subtree closes. `count` is the direct element count
for arrays and the member count for objects.

`check_parser` validates parser position against input size, source base plus
input size against uint32 offset capacity, and that no pending member indexes
remain at a value boundary.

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
`REFLECTSAN_OPTIONS`.

Build mode fixes the compiled check set: a `fast` build accepts only `fast`
runtime options while `full`, `fuzz`, and `ci` builds share full
instrumentation and accept every runtime mode. Normal builds without
ReflectSan definitions do not enforce a compiled restriction.

`runtime_state::policy(code)` is per category. Configuration codes fail closed
with exit code 3. In `continue_mode` or with `exit_on_error=false`, only
Reflect witness codes are collected (`record_only`); address, temporal,
arithmetic, and type categories stay fatal. In `ci` mode fatal categories
return `exit_two`, otherwise `abort_process`. The process-wide thread registry
assigns thread id 0 to the first thread touching the runtime and later ids in
registration order.

## Report writer

`report_builder` retains an entry only after duplicate and cap checks, so
sequence numbers are contiguous over retained entries. A diagnostic is a
duplicate when `(site_id, thread_id, code, index, offset, length, limit, path,
detail, provenance)` matches an existing entry; the first occurrence wins and
increments `dropped_count`. Entries past the configured cap are also counted
in `dropped_count`. Detail, path, file, function, and provenance strings are
copied into report storage, so temporary caller strings remain safe.

`render_report_json(report, mode, input_size)` returns compact JSON with fixed
field order and a trailing newline:

```json
{"schema":"reflectsan.report.v1","mode":"full","input_size":null,"error_count":0,"dropped_count":0,"errors":[]}
```

Each error entry contains `sequence`, `thread_id`, `site_id`, `category`,
`code`, `name`, `index`, `offset`, `length`, `limit`, `file`, `line`,
`column`, `function`, `path`, `detail`, and `provenance` in that order.
Unavailable optional fields are `null`; string fields use deterministic
escapes with lowercase hex for control and non-ASCII bytes. Provenance is an
ordered array of `{\"kind\",\"site_id\",\"detail\"}` objects or `null`.

## Replay artifacts

`replay_sha256` hashes length-prefixed schema, tool version, ABI version, mode,
canonical sorted options, and input bytes. The canonical option string excludes
`artifact_dir`, so identical violations produce the same directory name
regardless of where artifacts are written. `write_replay_artifact` writes
`input.bin`, `report.json`, `meta.json`, and `command.txt` under
`<artifact_dir>/<sha256>/`. `meta.json` contains schema
`reflectsan.replay.v1`, tool version, ABI version, mode, canonical options,
input size, SHA-256, the first error entry or `null`, and a deterministic
replay command. No timestamps, hostnames, or absolute paths are included. A
fatal violation in `fuzz` mode writes the artifact before aborting.

## CLI tool

`REFLECT_BUILD_TOOLS=ON` builds the opt-in `reflectsan` executable from
`tools/reflectsan`; normal builds do not build or link it. Subcommands are
deterministic and emit no timestamps, hostnames, or absolute paths:

- `reflectsan inspect <report.json>` (or `-` for stdin) validates the
  `reflectsan.report.v1` schema, code/name/category consistency, per-thread
  contiguous sequences, and duplicate-entry suppression, then reprints the
  report with canonical field and `(thread_id, sequence)` entry order.
- `reflectsan manifest` validates the static site table for folded id and key
  collisions and prints the sorted `reflectsan.manifest.v1` site and proof
  table. Each site descriptor contains `site_id`, `site_key`, `file`, `line`,
  `column`, `function`, `check_class`, `proof_status`, `proof_rule`, and
  `witness_class`.

Exit codes are 0 for success, 2 for an invalid report, and 3 for usage,
unreadable input, or manifest validation failures. `reflect.sanitize.runtime`
exports `site_descriptor`, `site_manifest()`, and `site_manifest_valid()` for
direct use by tooling and tests.

## Opt-in witness hooks

With `REFLECTSAN_WITNESS=ON`, hooks call the runtime at deterministic site
identities for engine builder finish and text views, scanner tape build,
parser run completion, serializer document stringify, on-demand decoded
string insertion, stream segment/rebase checks, and patch pointer/frame/node
checks. Hook failures report the first witness diagnostic without changing
library return values; valid inputs keep identical serialization and
checksums. Normal builds compile the hooks out.
