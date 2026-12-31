# Architecture

This document describes the implemented architecture and its boundaries.
Reflect is still experimental, but the engine, reflection layer, format
contract, SIMD layer, JSON format, and deterministic JSON clean toolkit exist.

## One engine, many formats

```mermaid
flowchart LR
  simd["reflect.simd"]
  engine["reflect.engine"]
  reflection["reflect.engine.reflection"]
  contract["reflect.engine.format"]
  facade["reflect.format"]
  json["reflect.json"]
  future["reflect.&lt;format&gt;"]

  reflection --> engine
  contract --> engine
  contract --> reflection
  facade --> contract
  json --> simd
  json --> engine
  future --> simd
  future --> engine
  future --> contract
```

- `reflect.engine` owns the format-neutral flat document model, value views,
  builder, and error values.
- `reflect.engine.reflection` owns stable ADL reflection descriptors and
  conversion between C++ types and engine documents.
- `reflect.engine.format` owns the small format frontend contract, shared
  `parse_options` / `duplicate_keys` policy types, and generic `parse` /
  `parse_typed` / `stringify` adapters.
- `reflect.format` owns the unified cross-format public API (`format_traits`,
  capability concepts, generic `parse` / `stringify` / `validate` / typed /
  on-demand / `parse_many` entry points, and format-neutral stream framing
  options) and is format-agnostic; the JSON adapter lives in
  `reflect.json.format` (`src/formats/json/format.cppm`).
- `reflect.simd` owns portable and ISA-specific structural scanning primitives
  plus runtime dispatch.
- JSON lives in `src/formats/json/` and depends on the engine and SIMD layer.
- The engine and SIMD layers never import a format module and contain no
  format-specific syntax or names.
- Future formats are added under `src/formats/<name>/` as new modules and
  register with the format contract without changing the engine. See
  [format-guide.md](format-guide.md).

## Modules only

All library sources under `src/` are C++26 named modules. There are no project headers (examples and test translation units are ordinary `.cpp` files).
Standard library headers appear only in the global module fragment.

| Module | File |
| --- | --- |
| `reflect.simd:common` | `src/simd/common.cppm` |
| `reflect.simd:swar` | `src/simd/swar.cppm` |
| `reflect.simd:sse2` | `src/simd/sse2.cppm` |
| `reflect.simd:sse42` | `src/simd/sse42.cppm` |
| `reflect.simd:avx2` | `src/simd/avx2.cppm` |
| `reflect.simd:avx512` | `src/simd/avx512.cppm` |
| `reflect.simd:neon` | `src/simd/neon.cppm` |
| `reflect.simd` | `src/simd/simd.cppm` |
| `reflect.engine` | `src/engine/engine.cppm` |
| `reflect.engine.reflection` | `src/engine/reflection.cppm` |
| `reflect.engine.format` | `src/engine/format.cppm` |
| `reflect.format` | `src/format/format.cppm` |
| `reflect.json.scanner` | `src/formats/json/scanner.cppm` |
| `reflect.json.clean` | `src/formats/json/clean.cppm` |
| `reflect.json.ondemand` | `src/formats/json/ondemand.cppm` |
| `reflect.json.stream` | `src/formats/json/stream.cppm` |
| `reflect.json.validate` | `src/formats/json/validate.cppm` |
| `reflect.json.lazy_scan` | `src/formats/json/lazy_scan.cppm` |
| `reflect.json.lexer` | `src/formats/json/lexer.cppm` |
| `reflect.json.parser` | `src/formats/json/parser.cppm` |
| `reflect.json.float_format` | `src/formats/json/float_format.cppm` |
| `reflect.json.serializer` | `src/formats/json/serializer.cppm` |
| `reflect.json.reflect` | `src/formats/json/reflect.cppm` |
| `reflect.json.builder` | `src/formats/json/builder.cppm` |
| `reflect.json.io` | `src/formats/json/io.cppm` |
| `reflect.json.patch` | `src/formats/json/patch.cppm` |
| `reflect.json.pointer` | `src/formats/json/pointer.cppm` |
| `reflect.json.dom` | `src/formats/json/dom.cppm` |
| `reflect.json.format` | `src/formats/json/format.cppm` |
| `reflect.json` | `src/formats/json/json.cppm` |
| `reflect` | `src/reflect.cppm` |

The project umbrella `reflect` exports `reflect.simd`, `reflect.engine`,
`reflect.engine.reflection`, `reflect.engine.format`, `reflect.format`, and
`reflect.json`. The JSON umbrella exports scanner, clean, on-demand, lazy scan,
stream, validate, parser, float_format, serializer, reflection, builder, io,
patch, pointer, dom, and format adapter modules.

## Engine document model

`reflect.engine` uses a flat, arena-backed document:

- node `0` is always null
- nodes store kind and scalar payload or an offset/length pair
- array elements, object members, and string bytes live in flat vectors
- `value` is a small view into its document
- `builder` appends nodes bottom-up and returns node indices
- `document` is move-only and owns its storage
- node, element, member, and text arenas allocate through the fixed bounded
  process-wide `detail::pooled_allocator`; no public allocator customization
  is exposed. Capacity shaping is deterministic through `builder::reserve`,
  `adopt`, `parse_into*`, borrowed parses, and `stringify_to`; the complete
  contract, pool limits, failure behavior, and future extension constraints
  are in [design/allocator-contract.md](design/allocator-contract.md)

`value` accessors return the zero/empty value on a type mismatch. Missing keys
and out-of-range indices return the null view. Object members can be read by
key or by position; array elements are read by index. `document` exposes
convenience `size`, `empty`, `type`, `contains`, and key/index `operator[]`
delegating to its root; integral indexes (excluding `bool` and `char`) select
positional access unambiguously. Numeric classification uses
`engine::number_type` (`signed_integer`/`floating_point` for the DOM storage
model; `unsigned_integer` is reserved and never reported), and `value` exposes
`is_scalar`, `number_type`, `get_number_type`, `is_number_type`, and
`is_negative`. Checked access is layered above the DOM in `reflect.json.reflect`
(`get`, `get_path`, `find_path`, plus `get_array`/`get_object`/`get_bool`/
`get_int64`/`get_double`/`get_string`/`count_elements` parity helpers) using
`engine::from_value<T>`.

### Error model

Errors are `reflect::engine::error` values with:

- `offset`: byte offset in the source input
- `message`: human-readable text
- `code`: `error_code` enumerator (default `syntax`)
- `line`, `column`: 1-based position computed on the error path by
  `locate_error` (bytes from line start; 0 until located)
- `path`: pointer-like field/index path using `~0`/`~1` escapes

`error_code_name` maps codes to stable names. `error{offset, message}` remains
as a compatibility constructor; the full constructor accepts code, line,
column, and path. Parser, scanner, lexer, on-demand, clean, and reflection
layers populate codes; parse-style paths also locate line/column using the
input, while DOM conversion errors carry `offset == 0` with a populated path.
`format_error(input, error)` renders line/column/byte, message, optional path,
and a source-line caret. Parsing and the `from_document`/`from_value`
conversion entry points return `std::expected` error values for malformed input
and conversion failures. Serializing through `engine::to_document` throws the
documented conversion exceptions: `std::invalid_argument` for an enum value
absent from `reflect_enum`, and `std::length_error` with message
`maximum nesting depth exceeded` beyond `engine::reflection_max_depth`;
`json::stringify<T>`/`stringify_to<T>` propagate those exceptions through the
`to_document` fallback path. Allocation failures can also propagate as
`std::bad_alloc`.

### Parse options and duplicate policy

`reflect.engine.format` defines `parse_options` and `duplicate_keys`:

- `max_depth = 512`
- `allow_trailing = false`
- `validate_utf8 = true` (raw string bytes only; escape validation stays
  strict)
- `duplicates = duplicate_keys::last_wins`, with `first_wins` and `reject`
- `hard_max_depth = 4096` and `effective_max_depth(options)` clamp safety bound

Options are forwarded by generic format adapters and accepted by JSON DOM
parse, typed parse, on-demand parse (`document::parse`, `parse`, the
two-argument `parse_owning` overload; one-argument `parse_owning` uses
defaults, `parse<T>`), `scanner::build`, stream parsing, `json::builder` (its
own `builder_options` defaults to `duplicates = reject`), and JSON Patch
textual overloads. DOM construction and on-demand lookup both
resolve duplicate keys according to the policy: `last_wins` returns the last
value at the first key position, `first_wins` returns the first, and `reject`
fails parsing with `duplicate_key` at the duplicate key token. Dominated
entries are still present in on-demand iteration in source order.

## Reflection

The stable reflection layer is an ADL customization point. A user defines a
function in the type's namespace:

```cpp
auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}
```

`reflect::engine::to_document` and `from_document` discover it through
argument-dependent lookup. This works across module boundaries, unlike an
explicit specialization of an exported class template.

Supported field types include bool, integral, floating, `std::string`,
`std::string_view`, `std::vector<T>`, `std::array<T, N>`, `std::pair<A, B>`,
`std::tuple<Ts...>`, `std::map`/`std::unordered_map` with string keys, enums,
`std::optional<T>`, and nested reflectable structs. Fixed-size sequences map to
exact-length JSON arrays; maps map to JSON objects, with unordered maps
serialized sorted by key bytes. Enums use underlying integers by default or
listed string names through an ADL `reflect_enum` table of
`engine::enum_entry<E>` descriptors. Missing non-optional fields, wrong types,
wrong fixed lengths, unknown enum names, and out-of-range integers return
errors when converting from documents; serializing an enum value absent from
its `reflect_enum` table throws `std::invalid_argument` through
`engine::to_document` as described in the error model above.
`engine::try_to_document` returns `type_mismatch` with the same field/index
path diagnostics as `from_document`.

Inheritance is opt-in through ADL `reflect_bases(const T&)` returning
`std::tuple` of `engine::base<Base>` descriptors. Listed bases are traversed
depth first before own fields and each base type is visited once per root
object, which deduplicates virtual and non-virtual diamonds; compile-time
duplicate field-name checks (for constexpr-inspectable hooks) and runtime
duplicate rejection on inherited parsing/builder paths match the flat
reflection diagnostics. This feature is experimental and opt-in.

GCC 16 and GCC 17 snapshots expose P2996 `std::meta` reflection with
`-freflection`. GCC 16/17 and Clang 23 are supported through the portable ADL
layer; a GCC compiler-reflection backend can be added without changing format
modules.

## Format contract

`reflect.engine.format` defines `duplicate_keys`, `parse_options`, and the
`format_frontend` concept. A format provides a default-constructible tag type
and three ADL hooks in the tag's namespace:

```cpp
std::string_view format_name(const FormatTag&);
engine::result<engine::document> format_parse(
    const FormatTag&, std::string_view, format::parse_options);
std::string format_stringify(const FormatTag&, const engine::document&);
```

Generic adapters call those hooks:

- `parse<Format>(input, options)`
- `parse_typed<Format, T>(input, options)`
- `stringify_document<Format>(document)`
- `stringify<Format, T>(value)`
- `format_name<Format>()`

The contract is format-agnostic: it imports only the engine and engine
reflection, and contains no concrete format code. New formats depend on the
contract and engine; engine modules never depend on a format.
`tests/engine/test_format.cpp` proves the path with an in-test key=value format
and checks concept rejection for missing or malformed hooks.

## SIMD layer

`reflect.simd` provides a small scanning toolkit shared by format frontends:

- `block_masks` holds 64-bit masks for whitespace, structural bytes, quotes,
  backslashes, control bytes, non-ASCII bytes, and digits.
- `classify_block` / `classify_tail` produce masks for a 64-byte block or a
  short tail.
- `scan_plain_run`, `skip_whitespace`, `parse_u64_digits`, and
  `parse_i64_fast` cover common structural and integer scanning.
- `active_isa`, `best_isa`, `is_isa_supported`, and `isa_name` expose runtime
  dispatch state; `set_isa_override` and `clear_isa_override` support tests and
  benchmarks, and `REFLECT_ISA` provides an environment override.

The portable SWAR partition is always available. x86 partitions cover SSE2,
SSE4.2, AVX2, and AVX-512BW; aarch64 provides a NEON partition. Runtime
dispatch automatically selects the best supported implementation from SWAR,
SSE2, SSE4.2, AVX2, or NEON; unsupported ISA names are rejected. AVX-512 is
developer-mode only: it is never auto-dispatched, and selecting it requires
CPU support for AVX-512F and AVX-512BW, the `REFLECT_ENABLE_AVX512=1`
environment gate, and an explicit override such as `REFLECT_ISA=avx512` or
`set_isa_override(isa::avx512)`. `src/simd/README.md` documents partition and
compiler strategy.

## JSON format

The JSON frontend is split into focused modules:

- `reflect.json.scanner`: SIMD-assisted structural scan, tape/token
  construction, UTF-8 validation, duplicate rejection, and diagnostic codes.
- `reflect.json.clean`: deterministic minify, pretty, canonical, prune, merge,
  fingerprint, and shape operations over validated JSON.
- `reflect.json.ondemand`: lazy document and value views, key lookup, string
  decoding, deferred number parsing, and RFC 6901 JSON Pointer `resolve`/`find`/
  `contains` queries over scanned tape; lookups honor the stored duplicate
  policy.
- `reflect.json.lazy_scan`: experimental SIMD stage-1 lazy cursor and on-demand
  views that validate incrementally and fall back to the canonical scanner for
  exact diagnostics.
- `reflect.json.lexer`: scalar cursor and lookup-table reference lexer used by
  differential tests and the DOM parser.
- `reflect.json.parser`: recursive descent and DOM materialization using the
  engine builder, with configurable depth/trailing/UTF-8/duplicate options and
  located errors.
- `reflect.json.float_format`: deterministic shortest round-trip binary32 and
  binary64 decimal formatting primitives imported by the serializer.
- `reflect.json.serializer`: compact, pretty, sorted, ASCII-escaped output with
  `write_options`, `stringify_to` buffer reuse, and custom shortest float/double
  formatting.
- `reflect.json.reflect`: JSON type aliases, checked DOM `get`/`get_path`/
  `find_path`, DOM parity helpers (`get_array`, `get_object`, `get_bool`,
  `get_int64`, `get_double`, `get_string`, `count_elements`), and typed
  `parse<T>` / `stringify<T>` wrappers.
- `reflect.json.builder`: fluent `json::builder` emitting directly into
  `engine::builder` document storage with container frames, temporary
  entry/element/key-byte staging, duplicate policy, depth limit, sticky
  misuse/conversion errors, reflection-backed `value<T>` insertion, and the
  shared 32-bit engine storage limits (allocation and limit failures are caught
  and latched as sticky custom errors with allocation-free messages, and
  `str()` returns them without consuming staged state).
- `reflect.json.stream`: multi-document framing (`document_stream`,
  `stream_document`, owning and typed variants) over the on-demand/scanner
  path, with stream-rebased errors and document-index paths.
- `reflect.json.validate`: one-stop `validate`/`is_valid` and
  `validate_many`/`is_valid_many` over the scanner and stream layers, plus
  top-level clean convenience wrappers.
- `reflect.json.io`: binary-safe text file helpers plus `parse_file` and
  `write_file` adapters over the parser/serializer.
- `reflect.json.patch`: RFC 6902 JSON Patch (`apply_patch`) and deterministic
  `diff`/`diff_json` over a copied node representation, using the parser and
  engine builder; semantic errors carry zero location and operation/pointer
  paths.
- `reflect.json.pointer`: RFC 6901 token parse/format, DOM `resolve`/`find`/
  `contains` lookup, and `set` into a copied document with pointer or decoded
  token-sequence overloads.
- `reflect.json.dom`: padded input types (`padded_string`, `padded_string_view`)
  and a stateful DOM parser facade with owning and borrowed parse, validation,
  and stream entry points.
- `reflect.json.format`: `reflect.json` adapter tag and ADL hooks for the
  `reflect.format` facade.

Parser semantics include strict RFC 8259 syntax by default, UTF-8 validation
(disableable for raw bytes only), configurable duplicate policy (default
last-value-wins with first-position retention; `first_wins` and `reject` also
supported), and non-throwing error values. Errors carry code, byte offset,
1-based line/column, and paths where applicable. The scanner imports the engine,
format options, SIMD, and sanitize core/runtime (witness builds); the on-demand
module imports the engine, format options, engine reflection, scanner, pointer,
SIMD, and sanitize runtime (witness builds); neither imports the parser or
serializer. The parser builds on the lexer, SIMD, and sanitize core/runtime
layers, while scanner and on-demand form the separate tape path;
`reflect.json.lexer` imports the engine and SIMD and is not re-exported by the
JSON umbrella. `reflect.json.serializer` imports the engine, engine reflection,
SIMD, `reflect.json.float_format`, and sanitize runtime (witness builds).
`reflect.json.reflect` imports the engine, format options,
engine reflection, on-demand, and parser, and re-exports the serializer.
`reflect.json.clean` imports the engine and format policy types plus SIMD,
scanner, parser, and serializer; it is not imported by them and does not alter
engine boundaries. `reflect.json.patch` imports the engine, format options,
parser, and sanitize core/runtime (witness builds). `reflect.json.stream`
imports the engine, format options, engine reflection, on-demand, SIMD, and
sanitize core/runtime (witness builds). `reflect.json.validate` imports the
engine, format options, SIMD, clean, scanner, and stream.
`reflect.json.builder` imports the engine, format options, reflection, and
serializer. `reflect.json.io` imports the engine, format options, parser, and
serializer. `reflect.json.lazy_scan` imports the engine, format options,
on-demand, scanner, and SIMD. `reflect.json.pointer` imports only the engine;
`reflect.json.dom` imports the engine, format options, parser, stream, and
validate; `reflect.json.format` imports the engine, format contract,
`reflect.format`, on-demand, parser, serializer, stream, and validate;
`reflect.json.float_format` has no Reflect module imports and is imported by the
serializer. These format-level modules stay above the
parser/serializer/scanner layers and are exported by the JSON umbrella; no
engine module imports JSON.

### JSON clean toolkit

`reflect.json.clean` is a format-level utility module that exposes
deterministic transformations and inspection:

- `minify` and `pretty` validate via the scanner tape and preserve scalar/key
  lexemes; `pretty` supports indentation, stable decoded-key sorting, and a
  trailing newline.
- `canonical` produces a deterministic form with sorted, deduplicated keys
  (policy-driven), minimal escapes or ASCII escapes, and normalized numbers
  (exact int64 or shortest round-trip double; overflow is
  `number_out_of_range`).
- `prune` parses a DOM and recursively removes nulls and/or empty arrays and
  objects while preserving order; the root is never removed.
- `merge` deep-merges objects, optionally concatenates arrays, keeps deep-equal
  values, and resolves conflicts with `prefer_left`, `prefer_right`, or `reject`
  (`conflict` code with escaped path and `"merge conflict"` message).
- `fingerprint` computes FNV-1a 64-bit over default canonical output.
- `shape` emits a deterministic compact JSON structural summary with merged
  array items and object fields plus required-key intersection.

No heuristic repair or lenient fixing operation is provided. All clean
operations validate strict JSON and return error values; `validate_utf8 = false`
on parse options only disables raw UTF-8 checks and does not repair content.

## Performance and compile time

Design choices aimed at throughput:

- flat arena instead of per-value heap allocation
- value views instead of owning variant trees
- SWAR and per-ISA SIMD structural scanning with runtime dispatch
- lazy on-demand access for selective key reads and deferred decoding
- `std::from_chars` / `std::to_chars`
- reserved serializer output

Design choices aimed at compile time:

- modules instead of textual headers
- shallow templates and a tag-based format contract
- format logic isolated in small modules
- SIMD intrinsics confined to module implementation/global fragments (SIMD
  partitions and guarded parser fast paths), never exported interfaces

Measured numbers and comparisons belong in `benchmarks/` and the benchmark
workflow matrix. No unmeasured claim of being faster than Glaze or simdjson is
made.

## Tests and CI

- Tests are grouped by domain under `tests/<domain>/` (`engine`, `parser`,
  `scanner`, `ondemand`, `clean`, `builder`, `stream`, `patch`, `api`, `dom`,
  `stability`, `simd`, `architecture`, `conformance`, plus `framework` and
  `fuzz` harness directories).
- Each behavior has a named test registered with CTest via a `// @test` marker;
  the current tree registers 1626 focused tests (verified 2026-12-29).
- Test code must be at least 2x library code LOC; the style check enforces it
  and currently reports 2.19x (79,852 test LOC / 36,391 library LOC).
- Test labels match suite names such as `engine`, `simd`, `scanner`,
  `ondemand`, `stream`, `validate`, `lexer`, `parser`, `serializer`,
  `reflection`, `inheritance`, `format`, `builder`, `io`, `patch`, `dom`,
  `dom_api`, `stability`, `final`, `perf_dom`, `perf_typed`, `perf_simd`,
  `api`, `clean`, `style`, and `architecture`.
- `scripts/ci/select_tests.py` maps changed paths to labels and expands
  dependencies (for example, SIMD changes select scanner/on-demand/parser
  tests; format contract changes select every format suite plus the engine
  contract tests). Pull request labels are fed through `--labels` or
  `--labels-file` and processed by the same deterministic plan: `area:*` labels
  add suites, `format:*` labels add one format's suites and the shared engine
  contract tests without forcing unrelated formats, full-suite labels such as
  `needs tests`, `regression`, `area: build`, and `type: breaking`, `type:
  build`, `type: revert`, or `type: security` select `__all__`, and labels
  never remove path-selected coverage. The plan also emits benchmark, fuzzing,
  docs, CodeQL, conformance, compiler, platform, priority, and merge hints.
- `scripts/ci/auto_label.py` is a deterministic path-to-label mapper for
  missing catalog labels. The `Auto-label pull requests` workflow runs in the
  base branch context, reads changed file names through the GitHub API, never
  checks out or executes pull request code, and never removes or replaces
  existing labels. Label events rerun the CI plan.
- `scripts/ci/style_check.py` enforces no emoji, modules-only library source,
  format-agnostic engine/SIMD layers, umbrella exports, repository text
  hygiene (BOM/CRLF/tabs/trailing whitespace), and the test LOC ratio; the
  `style.*` and `architecture.*` tests enforce ASCII, tabs, line length,
  trailing whitespace, and module/architecture rules.
- `scripts/ci/conformance_check.py` and the `conformance.*` suite check module
  manifests, test registration and marker hygiene, fuzzing infrastructure,
  mandatory PR labels, module documentation coverage, build presets,
  deterministic library sources, and CI coverage.
- Documentation-only changes run style and conformance checks; code changes
  run selected labels plus style/architecture; label-selected suites and full
  triggers expand that baseline; pushes to `main` run everything.
- The `Fuzz` workflow runs with adaptive per-target budgets on pull requests
  labeled `needs fuzzing` (2 minutes for non-build, benchmark-only, or
  targeted plans, 3 for CI or tooling full plans, and 5 for core-targeted or
  full-core-build plans, plus a priority bonus capped at 10 minutes), or 60
  minutes per target on manual dispatch. Four Clang libFuzzer targets under
  `tests/fuzz/` and two long-running ASan+UBSan stress workflows are configured
  as described in the repository workflows.
- CodeQL scans `actions`, `c-cpp`, and `python` on pushes to `main`, in a full
  repository run every Sunday (03:23 UTC), and on pull requests carrying the
  `codeql` label; Dependabot checks GitHub Actions and the CI CMake requirement
  daily with alerts and security updates enabled.
- Benchmark builds and ISA configurations are covered by the benchmark matrix
  (native x86 GCC 16/Clang 23, Intel SDE AVX-512, QEMU x86 CPU models, native
  ARM64 NEON) and recorded in `benchmarks/`; see the repository workflow and
  benchmark README for the current command matrix.

## Module ABI and layout policy

Reflect's public C++ surface is delivered as C++26 named modules. The project
does not currently provide a stable C++ module ABI, and the layout of exported
C++ classes is explicitly outside release compatibility guarantees and freeze
scope:

- Source-level API changes are tracked in `CHANGELOG.md` and release notes.
  Reflect is Canary/pre-1.0 and does not yet promise a source-compatibility
  contract; additive changes are preferred, and breaking source changes are
  documented when they land.
- C++ module binary compatibility is not promised. The size, alignment, and
  member offsets of exported classes, their mangled names, and their aggregate
  or calling-convention ABI are implementation details of the exact Reflect
  source, compiler, standard library, and build configuration. They may change
  between releases without an ABI version bump.
- There is no `reflect` module ABI version. The only versioned binary
  interface is the separate opt-in ReflectSan C ABI (`reflectsan_rt`, ABI
  version 2, documented in [api/sanitize.md](api/sanitize.md)); C++ module
  types are never part of that C ABI.
- Consumers must rebuild every C++ module interface unit (BMI), object file,
  and binary that uses Reflect against matching Reflect sources and version,
  compiler, standard library, and compile definitions or flags (including
  sanitizer and AVX2-module options). Mixing BMIs or objects built against
  different Reflect revisions is unsupported even when source-level signatures
  are unchanged.
- If a future release adds a stable module ABI, it will be an explicit,
  versioned contract with documented supported toolchains and rebuild rules.
  Until then, `sizeof`, `alignof`, offsets, and binary layout must not be
  treated as API.

The on-demand positional-cache update (PR #311) is a concrete example. It
changed private storage in exported classes: `ondemand::document` grew its
inline positional cache from 8 to 16 seqlock-published atomic slots and
removed `position_cache_next_`, and `ondemand::array_view` gained a private
`array_token_` member. `ondemand::owning_document` embeds `document`, and
`stream::stream_document`, `stream::document_stream`, and
`stream::owning_document_stream` embed the affected classes transitively, so
their layouts changed as well. The change is source-level additive but not
layout-compatible; consumers must rebuild. Class-specific notes are in
[api/json/ondemand.md](api/json/ondemand.md#module-abi-and-class-layout) and
[api/json/stream.md](api/json/stream.md#module-abi-and-class-layout).

## Open questions

- How should a second production format connect and share the format contract
  beyond the in-test toy format?
- Which parts of P2996 should become the GCC backend?
- Should strings become zero-copy views into an owned input buffer?
- How should fuzzing corpora and benchmark baselines be versioned and
  refreshed as the comparison suite evolves?
