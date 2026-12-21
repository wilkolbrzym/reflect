# Changelog

All notable changes to Reflect are recorded here. Dates are UTC.

## 2026-12-21 - API modernization and clean toolkit

### Added

- Error model: `reflect::engine::error_code` with `syntax`, `unexpected_eof`,
  `invalid_literal`, `invalid_string`, `invalid_escape`, `invalid_utf8`,
  `invalid_number`, `number_out_of_range`, `max_depth`, `trailing_data`,
  `type_mismatch`, `missing_key`, `missing_field`, `unknown_field`,
  `duplicate_key`, `out_of_range`, `invalid_pointer`, `conflict`, and `custom`,
  plus `error_code_name()`.
- Diagnostics: `error` now carries `code` (default `syntax`), 1-based `line`
  and `column`, and an escaped pointer-like `path` (for example `/address/zip`,
  `/scores/1`); the legacy `error{offset, message}` constructor remains.
  `locate_error(input, error)` fills line/column from a byte offset, and
  `format_error(input, error)` renders line/column/byte, message, path, and a
  caret snippet. Parser, scanner, lexer, on-demand, DOM reflection, and clean
  errors populate codes and diagnostics.
- Options and conflict resolution: `reflect::engine::format::duplicate_keys`
  (`last_wins` default, `first_wins`, `reject`) and `parse_options`
  (`max_depth = 512`, `allow_trailing = false`, `validate_utf8 = true`,
  `duplicates = last_wins`). JSON `parse(input, options)`,
  `parse<T>(input, options)`, on-demand `parse`/`parse<T>`/`parse_owning`/
  `document::parse`, and `scanner::build(input, options)` accept options; DOM
  and on-demand lookup resolve duplicates per policy, and `reject` fails with
  `duplicate_key`. `allow_trailing` and `validate_utf8` are honored (disabling
  `validate_utf8` skips raw UTF-8 checks; `\u` escapes still validate).
- Ergonomic API: `engine::document` gained `size`, `empty`, `type`, `contains`,
  and key/index `operator[]`; integral positional `operator[]` (for example
  unambiguous `v[0]`) on engine and on-demand document/value/owning document;
  `reflect::json` aliases `document`, `value`, `parse_options`;
  `reflect::engine::from_value<T>`; checked DOM access
  `reflect::json::get<T>(doc/value)`, `get<T>(doc/value, key)`,
  `find_path(doc/value, pointer)`, and `get_path<T>(doc/value, pointer)`;
  on-demand `get<T>()`, `get<T>(key)`, and `get_path<T>(pointer)` diagnostics
  with codes and paths. `get<T>()` and `to<T>()` remain aliases.
- Serializer options: `reflect::json::write_options` (`pretty`, `indent`,
  `sort_keys`, `escape_non_ascii`, `trailing_newline`), `stringify` overloads
  for document/value/typed values with options, and `stringify_to` overloads
  that clear and reuse the target buffer. Key sorting uses decoded UTF-8 byte
  order recursively; `escape_non_ascii` emits `\uXXXX`/surrogate pairs and
  escapes invalid bytes as `\u00XX`.
- New module `reflect.json.clean` (`src/formats/json/clean.cppm`), exported by
  the `reflect.json` umbrella:
  - `minify(input)`: strict validation then whitespace removal outside
    strings, preserving all token lexemes, order, duplicates, escapes, and
    number spellings.
  - `pretty(input, pretty_options)`: validates and reformats from the scanner
    tape, preserving scalar/key lexemes; optional indentation, stable decoded
    key sorting, and trailing newline.
  - `canonical(input, canonical_options)`: deterministic form with no
    whitespace, sorted/deduplicated decoded keys per policy, minimal escapes
    (or ASCII `\uXXXX`/surrogate escapes), normalized numbers (exact int64 or
    shortest round-trip double; overflow is `number_out_of_range`).
  - `prune(input, prune_options)`: recursively removes nulls and empty
    arrays/objects while preserving order; root is never dropped.
  - `merge(left, right, merge_options)`: deep object merge, optional array
    concatenation, deep-equal values keep left, conflicts resolved with
    `prefer_left`/`prefer_right`/`reject` (`conflict` code and escaped path).
  - `fingerprint(input)`: non-cryptographic FNV-1a 64-bit digest over default
    canonical output, with 16-character lowercase `hex()`.
  - `shape(input)`: deterministic compact JSON structural summary with merged
    array item shapes, sorted object fields, and `required` intersections.
- Tests: new `tests/test_api_modern.cpp` (`api.*`) and `tests/test_clean.cpp`
  (`clean.*`) suites covering error codes/diagnostics, options and duplicate
  policies, ergonomic and checked access, serializer options, and all clean
  contracts.
- Documentation: updated `README.md`, `docs/api-reference.md`, `docs/usage.md`,
  `docs/architecture.md`, `docs/format-guide.md`, `docs/design/api-design.md`
  (implementation reconciliation), `docs/roadmap.md`, and module READMEs.

### Changed

- DOM parser, on-demand parser/lookup, scanner, and lexer propagate structured
  error codes and duplicate-key policies; parser/scanner/on-demand paths locate
  line and column on the error path.
- Serializer supports pretty printing, recursive key sorting, ASCII escaping,
  trailing newline, and buffer reuse while keeping compact output as default.
- `reflect.json` exports the new clean module; `reflect` umbrella unchanged in
  module list because `reflect.json` is already exported.

### Intentionally not included

- No heuristic JSON repair or lenient fixing function was added. `clean`
  operations are deterministic transforms over strictly validated JSON and
  return errors for malformed input. `parse_options::validate_utf8 = false`
  only disables raw UTF-8 validation; it does not repair malformed escapes,
  structure, or trailing commas.
- No benchmark throughput claims are made for the new APIs or clean toolkit.

## 2026-12-20

### Added

- `reflect.simd`: runtime-dispatched SIMD/SWAR layer with SWAR, SSE2, SSE4.2,
  AVX2, AVX-512BW, and NEON classifiers; plain-run scan, whitespace skip,
  SWAR integer parsing; `REFLECT_ISA` and programmatic ISA overrides.
- `reflect.json.scanner`: SIMD structural pass, full syntax/UTF-8/escape/number
  validation, and compact preorder tape.
- `reflect.json.ondemand`: lazy zero-copy document/value API, array/object
  views with structured bindings, JSON Pointer `at()`, owning documents,
  direct typed `ondemand::parse<T>` without DOM materialization.
- `reflect.engine.format`: format frontend concept, ADL hooks
  (`format_name`, `format_parse`, `format_stringify`), and generic
  `parse`, `parse_typed`, `stringify_document`, `stringify` adapters.
- Benchmarks: `reflect_bench_ondemand`, `reflect_bench_simd`,
  `reflect_bench_typed`, shared payload/support harness, and optional fair
  comparison executable `reflect_bench_against_libs` against pinned Glaze
  `v9.1.0` and simdjson `v5.5.0`.
- Multi-ISA benchmark CI workflow `.github/workflows/benchmarks.yml`:
  native x86 forced ISA matrix, AVX-512 via Intel SDE 10.17, QEMU x86 CPU
  models, native ARM64 NEON (`ubuntu-24.04-arm`), JSON artifacts, and
  aggregate summary.
- Documentation: `docs/usage.md`, `docs/api-reference.md`, `docs/results.md`,
  `docs/format-guide.md`, design proposals in `docs/design/`, architecture
  and roadmap updates.
- Example `examples/ondemand.cpp`.

### Changed

- `reflect.engine`: compact 16-byte nodes, reserved builder arenas,
  `make_array_from`/`make_object_from` zero-copy append helpers, faster lookup.
- JSON DOM parser: pointer-based fast paths for strings, numbers, and
  whitespace; reusable scratch buffers; builder reservation; SIMD/SWAR
  scanning hooks; exact legacy error offsets/messages preserved.
- JSON serializer: chunked escape scanning and reserved output.
- Reflection: allocation reductions and preserved error messages.
- Smart CI: labels `simd`, `scanner`, `ondemand`, `format`; updated path
  selection and architecture/style rules for the new modules.
- Test suite expanded from 508 to 896 tests; test/library LOC ratio 2.21x.

### Performance

Fair comparison on the 256 KiB `records` payload (GCC 16.2, `-O3 -DNDEBUG
-march=native`, median of 50 runs, identical verified checksums):

| Operation | Reflect | Glaze v9.1.0 | simdjson v5.5.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 172.96 MiB/s | 102.59 MiB/s | 792.01 MiB/s |
| DOM parse + full checksum | 118.68 MiB/s | 83.03 MiB/s | 314.39 MiB/s |
| Typed `vector<record>` parse + checksum | 251.30 MiB/s (on-demand), 235.40 MiB/s (DOM) | 387.95 MiB/s | 484.68 MiB/s |
| Stringify / stringify_to / typed stringify | 188.09 / 182.10 / 140.09 MiB/s | 228.03 / 240.24 / 414.42 MiB/s | n/a |

DOM parse improved from the 73.86 MiB/s baseline to 172.96 MiB/s on the
comparison payload. Reflect beats Glaze generic on DOM parse for all four
payloads and on DOM parse plus checksum for records, strings, and nested; it
remains behind Glaze on typed extraction, stringify, and numbers checksum, and
behind simdjson on all parse metrics. See `docs/results.md` and
`benchmarks/COMPARISON.md` for full data.

### Verification

- GCC 16 Debug/Release: 896/896 tests.
- Clang 23 Debug: 896/896 tests.
- AArch64 GCC 16 cross + `qemu-aarch64` (NEON): 896/896 tests.
- AVX-512 SIMD tests under Intel SDE `-spr`: pass.
- `scripts/ci/style_check.py`: pass (9749 library LOC / 21572 test LOC, 2.21x).
