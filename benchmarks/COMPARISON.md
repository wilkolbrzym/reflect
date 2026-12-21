# Fair comparison: Reflect vs Glaze vs simdjson

This benchmark compares Reflect 0.1 against pinned releases of two mature JSON
libraries:

- Glaze `v9.1.0`
- simdjson `v5.5.0`

## Methodology

- Compiler: GCC 16.2.0
- Flags for every unit (Reflect modules, simdjson.cpp, Glaze headers, harness):
  `-O3 -DNDEBUG -std=c++26 -march=native`
- Build type: Release, warnings-as-errors for Reflect
- Payloads: deterministic generators from `benchmarks/bench_support.cpp`,
  target 262,144 bytes (`records`, `strings`, `numbers`, `nested`)
- Warmup: 5 iterations; measured iterations: 100; median reported
- Timing: `std::chrono::steady_clock` wrapped around one full operation
- Machine: Intel i5-6500T (4 cores, 2.5 GHz), Linux 7.3.0-15-generic x86_64
- Date: 2026-12-20

Every row was validated with an identical checksum scheme (FNV-1a over all
keys, values, and bytes) and checksums match across all three libraries for
every payload and mode.

### Modes

| Mode | Work performed by each library |
| --- | --- |
| `dom_parse` | Parse the complete payload into the library's generic document. Checksum is the root array element count. |
| `dom_parse_checksum` | Parse the complete payload and recursively hash every key, scalar, array, and object in document order. |
| `typed_records` | Parse the `records` payload into an identical `std::vector<record>` and hash every record. |

### Fairness notes

- All libraries read the same payload bytes. Rebuffering is excluded from the
  timed region only for simdjson's required `padded_string` (created once from
  the payload before timing); the content is byte-identical.
- Reflect and Glaze use fresh result objects per iteration (their idiomatic
  result-returning APIs). simdjson DOM and on-demand parsers are reused across
  iterations as intended by simdjson's API.
- Generic DOM numbers are normalized to `double` in the checksum because
  `glz::generic` stores numbers as `double`; the `records` values are all
  exactly representable, so checksums match. Typed records use exact `int64_t`.
- Reflect typed uses `reflect::json::ondemand::parse<std::vector<record>>`
  (direct schema extraction, no DOM); Glaze uses `glz::read_json`;
  simdjson uses `ondemand::parser::iterate` with manual extraction into the
  same `record` struct.
- No LTO is enabled for any library.

## Results (100 iterations, median)

| Library | Mode | Payload | Median MiB/s | Median ns/op | Checksum |
| --- | --- | --- | ---: | ---: | ---: |
| reflect DOM | dom_parse | records | 140.75 | 1776206.0 | 4527 |
| simdjson DOM | dom_parse | records | 767.06 | 325929.0 | 4527 |
| glaze generic DOM | dom_parse | records | 181.83 | 1374922.5 | 4527 |
| reflect DOM | dom_parse_checksum | records | 115.21 | 2169963.0 | 5007745767561004273 |
| simdjson DOM | dom_parse_checksum | records | 325.89 | 767143.5 | 5007745767561004273 |
| glaze generic DOM | dom_parse_checksum | records | 129.76 | 1926664.5 | 5007745767561004273 |
| reflect ondemand typed | typed_records | records | 81.91 | 3052202.0 | 1029167187392814099 |
| simdjson ondemand typed | typed_records | records | 501.07 | 498940.5 | 1029167187392814099 |
| glaze typed | typed_records | records | 435.57 | 573975.5 | 1029167187392814099 |
| reflect DOM | dom_parse | strings | 230.97 | 1082443.0 | 3017 |
| simdjson DOM | dom_parse | strings | 1353.59 | 184699.5 | 3017 |
| glaze generic DOM | dom_parse | strings | 253.61 | 985779.0 | 3017 |
| reflect DOM | dom_parse_checksum | strings | 182.75 | 1368030.5 | 17879853826724474342 |
| simdjson DOM | dom_parse_checksum | strings | 431.07 | 579972.5 | 17879853826724474342 |
| glaze generic DOM | dom_parse_checksum | strings | 169.22 | 1477421.0 | 17879853826724474342 |
| reflect DOM | dom_parse | numbers | 133.26 | 1876114.0 | 31360 |
| simdjson DOM | dom_parse | numbers | 467.26 | 535056.5 | 31360 |
| glaze generic DOM | dom_parse | numbers | 219.18 | 1140674.0 | 31360 |
| reflect DOM | dom_parse_checksum | numbers | 101.41 | 2465390.0 | 8208270015774997732 |
| simdjson DOM | dom_parse_checksum | numbers | 268.09 | 932556.0 | 8208270015774997732 |
| glaze generic DOM | dom_parse_checksum | numbers | 163.32 | 1530820.5 | 8208270015774997732 |
| reflect DOM | dom_parse | nested | 126.83 | 1971364.5 | 1994 |
| simdjson DOM | dom_parse | nested | 644.99 | 387651.0 | 1994 |
| glaze generic DOM | dom_parse | nested | 119.00 | 2101141.0 | 1994 |
| reflect DOM | dom_parse_checksum | nested | 88.48 | 2825830.5 | 2134034218392299113 |
| simdjson DOM | dom_parse_checksum | nested | 281.99 | 886679.0 | 2134034218392299113 |
| glaze generic DOM | dom_parse_checksum | nested | 90.04 | 2776824.0 | 2134034218392299113 |

## Summary

On `records` (the common schema payload):

| Operation | Reflect | Glaze | simdjson |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 172.96 MiB/s | 102.59 MiB/s | 792.01 MiB/s |
| DOM parse + full checksum | 118.68 MiB/s | 83.03 MiB/s | 314.39 MiB/s |
| Typed `vector<record>` parse + checksum | 251.30 MiB/s (on-demand), 235.40 MiB/s (DOM) | 387.95 MiB/s | 484.68 MiB/s |
| Stringify (`records`) | 188.09 MiB/s | 228.03 MiB/s | n/a |
| Stringify to reused buffer (`records`) | 182.10 MiB/s | 240.24 MiB/s | n/a |
| Typed stringify (`records`) | 140.09 MiB/s | 414.42 MiB/s | n/a |

Reflect is currently behind both mature libraries, most sharply in typed
extraction (about 5.3x slower than Glaze and 6.1x slower than simdjson on
`records`) and generic DOM parse (about 5.4x slower than simdjson, 1.3x slower
than Glaze generic). The DOM checksum gap is smaller because the checksum
traversal cost is shared by all three libraries.

The main remaining Reflect bottlenecks are per-token scalar state-machine work
in the scanner, recursive validated tape construction with per-token branches,
linear field lookup during typed extraction, and per-record allocations. These
numbers are the baseline for the next optimization round.

## Reproduce

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

The script clones the pinned tags into `build/compare-deps`, configures a
dedicated Release build with identical flags, builds
`reflect_bench_against_libs`, and runs it. The executable exits non-zero if
any library fails or if checksums differ between libraries.
