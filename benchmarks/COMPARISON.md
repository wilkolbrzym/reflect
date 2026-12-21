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
- Warmup: 5 iterations; measured iterations: 50; median reported
- Timing: `std::chrono::steady_clock` wrapped around one full operation
- Machine: Intel i5-6500T (4 cores, 2.5 GHz), Linux 7.3.0-15-generic x86_64
- Date: 2026-12-21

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

## Results (50 iterations, median)

| Library | Mode | Payload | Median MiB/s | Median ns/op | Checksum |
| --- | --- | --- | ---: | ---: | ---: |
| reflect DOM | dom_parse | records | 172.96 | 1445420.9 | 4527 |
| simdjson DOM | dom_parse | records | 792.01 | 315652.6 | 4527 |
| glaze generic DOM | dom_parse | records | 102.59 | 2436884.7 | 4527 |
| reflect DOM | dom_parse_checksum | records | 118.68 | 2106504.9 | 5007745767561004273 |
| simdjson DOM | dom_parse_checksum | records | 314.39 | 795190.7 | 5007745767561004273 |
| glaze generic DOM | dom_parse_checksum | records | 83.03 | 3010959.9 | 5007745767561004273 |
| reflect ondemand typed | typed_records | records | 251.30 | 994826.9 | 1029167187392814099 |
| simdjson ondemand typed | typed_records | records | 484.68 | 515804.2 | 1029167187392814099 |
| glaze typed | typed_records | records | 387.95 | 644412.9 | 1029167187392814099 |
| reflect DOM | dom_parse | strings | 347.47 | 719486.6 | 3017 |
| simdjson DOM | dom_parse | strings | 1223.52 | 204328.5 | 3017 |
| glaze generic DOM | dom_parse | strings | 192.11 | 1301337.8 | 3017 |
| reflect DOM | dom_parse_checksum | strings | 189.04 | 1322471.4 | 17879853826724474342 |
| simdjson DOM | dom_parse_checksum | strings | 431.94 | 578784.1 | 17879853826724474342 |
| glaze generic DOM | dom_parse_checksum | strings | 152.90 | 1635055.6 | 17879853826724474342 |
| reflect DOM | dom_parse | numbers | 252.53 | 989981.4 | 31360 |
| simdjson DOM | dom_parse | numbers | 412.96 | 605385.5 | 31360 |
| glaze generic DOM | dom_parse | numbers | 213.28 | 1172168.0 | 31360 |
| reflect DOM | dom_parse_checksum | numbers | 123.51 | 2024127.6 | 8208270015774997732 |
| simdjson DOM | dom_parse_checksum | numbers | 268.54 | 930960.0 | 8208270015774997732 |
| glaze generic DOM | dom_parse_checksum | numbers | 161.17 | 1551157.2 | 8208270015774997732 |
| reflect DOM | dom_parse | nested | 216.99 | 1152126.8 | 1994 |
| simdjson DOM | dom_parse | nested | 661.76 | 377780.5 | 1994 |
| glaze generic DOM | dom_parse | nested | 116.85 | 2139495.1 | 1994 |
| reflect DOM | dom_parse_checksum | nested | 118.78 | 2104731.4 | 2134034218392299113 |
| simdjson DOM | dom_parse_checksum | nested | 262.51 | 952344.7 | 2134034218392299113 |
| glaze generic DOM | dom_parse_checksum | nested | 86.54 | 2888837.5 | 2134034218392299113 |

Additional `records` modes (MiB/s, Reflect / Glaze; simdjson has no direct
stringify mode in this harness): stringify 188.09 / 228.03; stringify_to
182.10 / 240.24; typed stringify 140.09 / 414.42.

Clean toolkit throughput on the same `records` payload (MiB/s): minify 112.77,
pretty 113.71, canonical 63.22, prune 72.31, merge 48.61, fingerprint 62.79,
shape 48.06.

## Reproduce

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

The script clones the pinned tags into `build/compare-deps`, configures a
dedicated Release build with identical flags, builds
`reflect_bench_against_libs`, and runs it. The executable exits non-zero if
any library fails or if checksums differ between libraries.
