# Changelog

All notable changes to Reflect are recorded here. Dates are UTC.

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
  models, native ARM64 NEON (`ubuntu-24.04-arm`), experimental cross-compiled
  QEMU NEON, JSON artifacts, and aggregate summary.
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
- Test suite expanded from 508 to 621 tests; test/library LOC ratio 2.01x.

### Performance

Fair comparison on the 256 KiB `records` payload (GCC 16.2, `-O3 -DNDEBUG
-march=native`, median of 100 runs, identical verified checksums):

| Operation | Reflect | Glaze v9.1.0 | simdjson v5.5.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 140.8 MiB/s | 181.8 MiB/s | 767.1 MiB/s |
| DOM parse + full checksum | 115.2 MiB/s | 129.8 MiB/s | 325.9 MiB/s |
| Typed `vector<record>` parse + checksum | 81.9 MiB/s | 435.6 MiB/s | 501.1 MiB/s |

DOM parse improved from the 73.86 MiB/s baseline to 136.9 MiB/s in the
internal benchmark; on-demand mode and the fair comparison harness were added.
Reflect remains slower than Glaze and simdjson; see `docs/results.md` and
`benchmarks/COMPARISON.md` for full data and next optimization targets.

### Verification

- GCC 16 Debug/Release: 621/621 tests.
- Clang 23 Debug: 621/621 tests.
- AArch64 GCC 16 cross + `qemu-aarch64` (NEON): 621/621 tests.
- AVX-512 SIMD tests under Intel SDE `-spr`: pass.
- `scripts/ci/style_check.py`: pass (4682 library LOC / 9413 test LOC, 2.01x).
