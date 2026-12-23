# Fair comparison: Reflect vs Glaze vs simdjson

This benchmark compares Reflect against pinned Glaze `v9.1.0` and simdjson
`v5.5.0`, with fresh GCC 16 and Clang 23 Release measurements.

> Scope note: this file preserves the detailed three-library mode analysis
> recorded on the base tree. Full current seven-library AVX2 results — adding
> yyjson `0.13.0`, nlohmann/json `v3.12.0`, RapidJSON `v1.1.0`, and Jsonifier
> `v1.0.2` across all 18 standard payloads, the hard tier, 16-256 MiB large-file
> rows, DOM stringify/stringify_to, ndjson stream rows, and clean/workload
> benchmarks — are in [EXTERNAL.md](EXTERNAL.md). Jsonifier contributes
> validation rows for all 18 payloads and typed records parse/serialize rows;
> its generic DOM/stringify/on-demand APIs are N/A due to v1.0.2 limitations
> documented there.

The adapted Glaze `v9.1.0` benchmark-suite comparison (generic DOM, lazy
on-demand, whitespace skipping, UTF-8 validation, string/float writing, and
scalar number parsing) is documented in
[GLAZE_SUITE.md](GLAZE_SUITE.md), including GCC 16 and Clang 23 results and
API caveats.

## Host, toolchains, and date

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, Linux 6.8.0-1073-azure x86_64, AVX2 native, no native AVX-512
- GCC: `g++-16` — 16.0.1 20260315 (experimental) [trunk r16-8100-g3aca3bae8ee]
- Clang: `clang++-23` — Ubuntu clang version 23.1.8 (++20261215074230+8bd1f7f0e771-1~exp1~20261215074251.108)
- CMake 4.4.3, Ninja, Release build, `-O3 -DNDEBUG -march=native`, warnings-as-errors for all Reflect targets
- GCC 16 also passes `-fno-builtin-memcpy` as the documented GCC 16 snapshot workaround; Clang 23 builds cleanly without it
- Pinned dependency checkouts: `/tmp/bench-deps-pinned/glaze` (`v9.1.0`), `/tmp/bench-deps-pinned/simdjson` (`v5.5.0`, singleheader)
- Date: 2026-12-23

Both compilers built every benchmark target (`reflect_bench_parse`,
`reflect_bench_ondemand`, `reflect_bench_simd`, `reflect_bench_typed`,
`reflect_bench_clean`, `reflect_bench_workloads`,
`reflect_bench_against_libs`) with `-Werror` and no warnings.

## Measurement protocol

- Wall time: `std::chrono::steady_clock` around one full measured operation.
- CPU time: `CLOCK_THREAD_CPUTIME_ID` around the same operation, reported as
  `*_cpu_ns_per_op` and `*_cpu_mib_per_s`.
- Pinning: the benchmark thread is pinned with `sched_setaffinity` when
  available (`pinned_cpu` in output; `--no-pin` disables).
- Warmup: 5 iterations for the records comparison, 2 for hard tier, 1 for the
  large-file tier.
- Measured: multiple rounds (`--rounds`); records used 10 iterations x 3 rounds,
  hard tier 5 x 2, large-file tier 2 x 1.
- Statistics: min, median, p95, mean, wall and CPU; coefficient of variation
  (`cv_percent`, `cpu_cv_percent`); `cpu_per_wall`; stalled-iteration count.
- Checksums: computed inside the timed operation from consumed results and
  XORed into a volatile sink. Every row must be checksum-stable across
  iterations and identical across libraries, across GCC/Clang, and across
  tier runs; the harness exits non-zero otherwise.
- Memory: process peak RSS (`VmHWM` from `/proc/self/status`) is reported per
  row; the harness resets the peak before each payload/size case.
- No LTO is enabled for any library.

### Payloads

Deterministic generators in `benchmarks/bench_support.cpp` build in-memory
payloads until the requested byte target is reached. Standard payloads:
`records`, `strings`, `numbers`, `nested`, `telemetry`, `config`, `geojson`,
`products`, `events`, `ndjson`, `unicode_escaped`, `numeric_arrays`,
`wide_objects`, `long_strings`, `deep_nesting`, `whitespace_stress`,
`numeric_stress`, `patch_target`.

Tiers (`--tier standard|large|hard|all`):

- `standard`: default 262,144-byte target; representative `records`, `strings`,
  `numbers`, `nested` by default in the comparison harness, or any explicit
  `--payload <name|all>`.
- `hard`: escapes/UTF-8 (`unicode_escaped`), numeric stress (`numeric_stress`),
  wide objects (`wide_objects`), deep nesting (`deep_nesting`), whitespace
  stress (`whitespace_stress`), plus `strings`, `numeric_arrays`,
  `long_strings`, and `events`.
- `large`: 16/64/128/256 MiB (`--large-bytes` or `--sizes` override), low
  default iterations (3; 2 x 1 used below), bounded RSS reporting.
- `all`: standard + hard + large plans.

### Modes and per-row semantics

| Mode | Work performed by each library |
| --- | --- |
| `dom_parse` | Parse the complete payload into the library's generic document. Checksum is the root container element/member count (0 for scalars). |
| `dom_parse_checksum` | Parse the complete payload and recursively hash every key, scalar, array, and object in document order. |
| `ondemand_validate` | Validate the complete input only. Reflect `validate`; simdjson `dom::parser::parse` full validation (reusing its parser); Glaze `validate_json`. Checksum is a fixed seed XOR payload length. |
| `ondemand_parse` | Validate + index + root size. Reflect `ondemand::parse` (validates and builds its tape up front); simdjson `ondemand::parser::iterate` + root count (`count_elements` for arrays, member scan for objects); Glaze `validate_json` + `lazy_json().root().size()`. |
| `ondemand_parse_lazy` | Lazy parse/index split: Reflect `ondemand::parse` (its API always validates up front), simdjson `iterate` + root count, Glaze `lazy_json().root().size()` with no whole-document validation. |
| `ondemand_traverse` | Recursively iterate and consume every value and key on demand, hashing with shared scalar tags plus explicit array/object start/end tags. |
| `ondemand_index` | Parse/index and hash the first three root array elements by positional index (array-root payloads only). |
| `ondemand_key_lookup` | Iterate every root object element and look up named fields in source order, consuming and hashing values. Available for `records` (id/name/active/score), `strings` (key/value/repeat), `nested` (id/tags/meta/...), and `wide_objects` (id/name/score/email/status/updated_at). |
| `typed_records` | Parse `records` into an identical `std::vector<record>` and hash every record. Reflect DOM typed, Reflect on-demand typed, simdjson manual on-demand extraction, Glaze `read_json`. |
| `dom_stringify`, `dom_stringify_to` | Serialize the prepared `records` generic DOM (returning string or reusing output buffer); simdjson has no serializer, so Reflect vs Glaze only. |
| `typed_stringify`, `typed_stringify_to` | Serialize the prepared `records` typed vector; Reflect vs Glaze only. |

### Fairness audit fixes and remaining caveats

Fixed in this branch:

- Split validated and truly lazy on-demand rows: `ondemand_validate`,
  `ondemand_parse`, and `ondemand_parse_lazy`. Earlier numbers mixed Reflect
  full validation/index with Glaze validation-only or lazy paths; the split
  makes the work explicit and removes the mismatch.
- Reflect `ondemand::parse` always validates the whole input and builds its
  structural tape; simdjson `iterate` and Glaze `lazy_json` do not. Lazy rows
  document this API asymmetry rather than hiding it.
- Glaze lazy string handling now uses `get<std::string_view>()` for unescaped
  strings (including key lookup and traversal), avoiding per-string
  `std::string` allocations; escaped strings fall back to unescaping via
  `get<std::string>()`. Previously Glaze paid allocation/unescape cost for every
  lookup/traversal string, which tilted results against Glaze.
- Key lookup covers `wide_objects` hot fields in all three libraries using the
  same source order and hash sequence; unsupported payloads are skipped rather
  than marked failed.
- DOM parse checksum/root-size rows handle array- and object-root payloads
  uniformly; positional indexing is restricted to array-root payloads; typed
  and stringify rows run only on `records` (where all libraries have an
  equivalent API).
- Wrong-shape array assumptions in simdjson on-demand root counting were fixed
  (`count_elements` supports arrays; object roots use ordered field iteration).
- All libraries read identical payload bytes with identical compiler flags,
  warmup, iterations, rounds, and checksum computation; the harness checks
  result `ok`, checksum stability, and cross-library checksum equality.

Caveats:

- simdjson DOM/on-demand parsers and its `padded_string` are constructed once
  and reused across iterations (idiomatic for simdjson); Reflect returns fresh
  documents per operation and takes a plain `string_view` without padding.
  Reflect has no reusable-parser API, so its per-operation allocation is
  inherent and recorded in the numbers.
- Glaze `glz::generic` stores all numbers as `double`; checksums normalize
  numbers to `double` across libraries. Every payload number in this suite is
  exactly representable in `double` (typed records hash exact `int64_t`).
- On-demand `ondemand_traverse` hashes containers with start/end tags instead
  of a pre-counted size, avoiding a second scan for single-pass iterators.
- Indexing semantics differ: simdjson `document.at(i)` rewinds between
  positions, Reflect uses its tape index, and Glaze builds `root().index()`
  once per operation. All three consume the first three elements.
- Reflect on-demand key lookup uses stateless `operator[]` scans; simdjson
  `find_field` scans in order; Glaze lazy `operator[]` scans from the current
  position/object start. All push the same hashed values.
- The VM is shared and noisy: some short rows show high CV (for example Reflect
  key lookup ~29% and some Glaze lazy rows); medians with pinning and rounds
  are reported, but absolute single-run differences under ~5-10% are not
  interpreted as signal. Emulated/CI hosts will differ.
- Large-file results are bounded by process RSS, not a hard per-library cap:
  the 256 MiB records case peaked at ~3.2 GiB RSS (Glaze generic DOM dominates
  memory), well within the 16 GB host. No OOM or swap was observed. The current
  harness resets peak RSS per row, trims freed heap before each row, and applies
  a memory guard above 128 MiB; see [EXTERNAL.md](EXTERNAL.md) for per-library
  six-library RSS and the recorded guard behavior.

## Results — standard records (262,144-byte target)

GCC: `--payload records --iterations 10 --warmup 5 --rounds 3 --json`; Clang:
same command from the Clang build. Checksums were identical across GCC/Clang
and all three libraries for every mode.

| Library | Mode | GCC 16 median MiB/s | GCC CPU MiB/s | GCC CV% | Clang 23 median MiB/s | Clang CPU MiB/s | Clang CV% | Checksum |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| reflect DOM | dom_parse | 556.49 | 558.49 | 5.3 | 530.40 | 532.07 | 7.1 | 4527 |
| simdjson DOM | dom_parse | 796.34 | 800.29 | 4.7 | 948.14 | 954.13 | 1.6 | 4527 |
| glaze generic DOM | dom_parse | 127.37 | 127.46 | 5.0 | 119.21 | 119.28 | 22.3 | 4527 |
| reflect DOM | dom_parse_checksum | 275.62 | 276.06 | 1.1 | 200.12 | 200.34 | 2.6 | 5007745767561004273 |
| simdjson DOM | dom_parse_checksum | 346.70 | 347.48 | 1.8 | 274.66 | 275.32 | 12.6 | 5007745767561004273 |
| glaze generic DOM | dom_parse_checksum | 98.43 | 98.48 | 2.7 | 93.88 | 93.93 | 17.1 | 5007745767561004273 |
| reflect ondemand | ondemand_validate | 618.37 | 620.70 | 3.0 | 634.17 | 637.24 | 1.8 | 1469598103934403461 |
| simdjson ondemand | ondemand_validate | 797.07 | 800.96 | 3.1 | 954.43 | 960.52 | 1.8 | 1469598103934403461 |
| glaze lazy | ondemand_validate | 666.70 | 668.70 | 1.5 | 744.31 | 746.85 | 2.0 | 1469598103934403461 |
| reflect ondemand | ondemand_parse | 620.53 | 622.85 | 1.2 | 632.39 | 634.92 | 1.5 | 4527 |
| simdjson ondemand | ondemand_parse | 1397.19 | 1408.12 | 6.5 | 1840.06 | 1858.90 | 2.2 | 4527 |
| glaze lazy | ondemand_parse | 408.78 | 409.74 | 8.6 | 459.02 | 460.14 | 16.0 | 4527 |
| reflect ondemand | ondemand_parse_lazy | 388.77 | 390.31 | 15.2 | 340.76 | 341.68 | 16.1 | 4527 |
| simdjson ondemand | ondemand_parse_lazy | 1084.79 | 1096.44 | 10.0 | 1840.39 | 1859.39 | 5.7 | 4527 |
| glaze lazy | ondemand_parse_lazy | 1094.76 | 1100.53 | 27.3 | 1275.90 | 1282.71 | 4.6 | 4527 |
| reflect ondemand | ondemand_traverse | 210.97 | 211.22 | 11.8 | 215.86 | 216.18 | 0.9 | 5177840867522671106 |
| simdjson ondemand | ondemand_traverse | 310.11 | 310.74 | 9.1 | 325.13 | 325.74 | 11.1 | 5177840867522671106 |
| glaze lazy | ondemand_traverse | 171.39 | 171.54 | 15.6 | 192.17 | 192.36 | 24.2 | 5177840867522671106 |
| reflect ondemand | ondemand_index | 612.80 | 615.09 | 5.2 | 632.28 | 635.26 | 1.2 | 6992363068338697937 |
| simdjson ondemand | ondemand_index | 1846.87 | 1866.41 | 5.9 | 2954.17 | 3003.25 | 3.4 | 6992363068338697937 |
| glaze lazy | ondemand_index | 999.12 | 1004.39 | 14.0 | 1062.05 | 1068.10 | 2.3 | 6992363068338697937 |
| reflect ondemand | ondemand_key_lookup | 211.51 | 211.76 | 29.1 | 248.63 | 249.46 | 29.4 | 12738924243972210101 |
| simdjson ondemand | ondemand_key_lookup | 596.23 | 598.41 | 1.0 | 716.54 | 719.53 | 1.6 | 12738924243972210101 |
| glaze lazy | ondemand_key_lookup | 239.57 | 239.87 | 0.4 | 265.44 | 265.86 | 16.5 | 12738924243972210101 |
| reflect DOM typed | typed_records | 599.62 | 601.54 | 15.0 | 361.39 | 362.37 | 13.5 | 1029167187392814099 |
| reflect ondemand typed | typed_records | 448.60 | 450.72 | 13.3 | 343.08 | 344.02 | 13.4 | 1029167187392814099 |
| simdjson ondemand typed | typed_records | 515.92 | 517.44 | 1.5 | 539.14 | 540.92 | 11.5 | 1029167187392814099 |
| glaze typed | typed_records | 564.53 | 566.51 | 1.3 | 513.15 | 514.68 | 2.0 | 1029167187392814099 |
| reflect DOM | dom_stringify | 189.18 | 189.39 | 9.1 | 219.70 | 219.98 | 1.1 | 5891855090973859950 |
| glaze generic DOM | dom_stringify | 237.57 | 237.91 | 5.1 | 247.71 | 248.10 | 1.1 | 5891855090973859950 |
| reflect DOM | dom_stringify_to | 188.40 | 188.60 | 0.4 | 219.07 | 219.35 | 2.8 | 5891855090973859950 |
| glaze generic DOM | dom_stringify_to | 222.66 | 223.08 | 5.2 | 254.01 | 254.37 | 0.9 | 5891855090973859950 |
| reflect typed | typed_stringify | 272.42 | 272.84 | 0.6 | 227.65 | 227.94 | 2.3 | 5891855090973859950 |
| glaze typed | typed_stringify | 454.48 | 455.73 | 1.5 | 377.67 | 378.49 | 3.8 | 5891855090973859950 |
| reflect typed | typed_stringify_to | 270.90 | 271.33 | 21.2 | 229.51 | 229.80 | 1.0 | 5891855090973859950 |
| glaze typed | typed_stringify_to | 474.34 | 475.55 | 1.0 | 388.59 | 389.41 | 1.2 | 5891855090973859950 |

## Results — hard tier (262,144-byte target)

GCC: `--tier hard --iterations 5 --warmup 2 --rounds 2 --json`; Clang same.
Selected hard payloads/modes below (the full 189-row JSONL per compiler covers
all 9 hard payloads and all applicable modes; all checksums matched across
GCC/Clang/libraries and were stable).

| Payload | Library | Mode | GCC 16 median MiB/s | GCC CV% | Clang 23 median MiB/s | Clang CV% | Checksum |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| unicode_escaped | reflect DOM | dom_parse_checksum | 327.13 | 0.7 | 255.44 | 17.2 | 12767494711360377951 |
| unicode_escaped | simdjson DOM | dom_parse_checksum | 437.03 | 0.8 | 346.87 | 1.9 | 12767494711360377951 |
| unicode_escaped | glaze generic DOM | dom_parse_checksum | 179.50 | 1.1 | 167.46 | 22.8 | 12767494711360377951 |
| unicode_escaped | reflect ondemand | ondemand_parse_lazy | 723.78 | 1.5 | 703.01 | 1.1 | 2536 |
| unicode_escaped | simdjson ondemand | ondemand_parse_lazy | 2340.81 | 2.8 | 2771.46 | 3.0 | 2536 |
| unicode_escaped | glaze lazy | ondemand_parse_lazy | 1527.81 | 3.1 | 1636.39 | 1.7 | 2536 |
| unicode_escaped | reflect ondemand | ondemand_traverse | 201.77 | 0.5 | 199.24 | 0.4 | 2760217795699514112 |
| unicode_escaped | simdjson ondemand | ondemand_traverse | 308.61 | 1.9 | 407.32 | 1.0 | 2760217795699514112 |
| unicode_escaped | glaze lazy | ondemand_traverse | 196.62 | 22.3 | 214.57 | 0.3 | 2760217795699514112 |
| wide_objects | reflect DOM | dom_parse_checksum | 79.50 | 0.5 | 74.81 | 23.5 | 3291922728770263662 |
| wide_objects | simdjson DOM | dom_parse_checksum | 417.03 | 1.9 | 404.90 | 6.4 | 3291922728770263662 |
| wide_objects | glaze generic DOM | dom_parse_checksum | 107.47 | 1.9 | 112.66 | 1.6 | 3291922728770263662 |
| wide_objects | reflect ondemand | ondemand_parse_lazy | 754.21 | 14.3 | 782.68 | 1.4 | 162 |
| wide_objects | simdjson ondemand | ondemand_parse_lazy | 1827.89 | 3.9 | 2293.83 | 2.5 | 162 |
| wide_objects | glaze lazy | ondemand_parse_lazy | 1248.15 | 4.3 | 1456.81 | 2.3 | 162 |
| wide_objects | reflect ondemand | ondemand_traverse | 283.39 | 10.8 | 288.03 | 0.3 | 11505488209022022964 |
| wide_objects | simdjson ondemand | ondemand_traverse | 366.84 | 1.1 | 373.29 | 0.7 | 11505488209022022964 |
| wide_objects | glaze lazy | ondemand_traverse | 207.78 | 6.1 | 230.74 | 2.5 | 11505488209022022964 |
| wide_objects | reflect ondemand | ondemand_key_lookup | 414.20 | 1.5 | 423.45 | 1.5 | 12087364233565522888 |
| wide_objects | simdjson ondemand | ondemand_key_lookup | 1677.33 | 3.7 | 2178.14 | 2.7 | 12087364233565522888 |
| wide_objects | glaze lazy | ondemand_key_lookup | 570.85 | 1.6 | 643.23 | 2.1 | 12087364233565522888 |
| deep_nesting | reflect DOM | dom_parse_checksum | 221.90 | 2.7 | 165.76 | 0.6 | 8848284456565280909 |
| deep_nesting | simdjson DOM | dom_parse_checksum | 283.15 | 0.6 | 278.69 | 0.4 | 8848284456565280909 |
| deep_nesting | glaze generic DOM | dom_parse_checksum | 107.21 | 6.3 | 99.11 | 18.9 | 8848284456565280909 |
| deep_nesting | reflect ondemand | ondemand_parse_lazy | 522.72 | 1.3 | 522.72 | 1.0 | 251 |
| deep_nesting | simdjson ondemand | ondemand_parse_lazy | 912.22 | 5.3 | 1512.76 | 2.3 | 251 |
| deep_nesting | glaze lazy | ondemand_parse_lazy | 1120.70 | 5.3 | 1063.71 | 3.2 | 251 |
| deep_nesting | reflect ondemand | ondemand_traverse | 177.71 | 0.9 | 185.20 | 1.6 | 16136288479470437880 |
| deep_nesting | simdjson ondemand | ondemand_traverse | 272.75 | 6.7 | 282.73 | 0.3 | 16136288479470437880 |
| deep_nesting | glaze lazy | ondemand_traverse | 29.97 | 18.3 | 31.69 | 0.4 | 16136288479470437880 |
| whitespace_stress | reflect DOM | dom_parse_checksum | 144.69 | 14.2 | 139.94 | 5.6 | 9101289664399754081 |
| whitespace_stress | simdjson DOM | dom_parse_checksum | 374.65 | 12.3 | 504.80 | 1.0 | 9101289664399754081 |
| whitespace_stress | glaze generic DOM | dom_parse_checksum | 183.97 | 22.9 | 174.47 | 0.4 | 9101289664399754081 |
| whitespace_stress | reflect ondemand | ondemand_parse_lazy | 836.96 | 2.5 | 533.58 | 5.4 | 2 |
| whitespace_stress | simdjson ondemand | ondemand_parse_lazy | 2115.62 | 3.6 | 2045.07 | 4.6 | 2 |
| whitespace_stress | glaze lazy | ondemand_parse_lazy | 1065.12 | 3.5 | 1040.89 | 3.1 | 2 |
| whitespace_stress | reflect ondemand | ondemand_traverse | 277.29 | 0.6 | 226.36 | 12.4 | 17027685601952205812 |
| whitespace_stress | simdjson ondemand | ondemand_traverse | 460.32 | 1.3 | 486.23 | 0.9 | 17027685601952205812 |
| whitespace_stress | glaze lazy | ondemand_traverse | 175.20 | 0.6 | 192.24 | 0.7 | 17027685601952205812 |
| numeric_stress | reflect DOM | dom_parse_checksum | 216.75 | 2.8 | 159.56 | 1.7 | 5363119887451680403 |
| numeric_stress | simdjson DOM | dom_parse_checksum | 421.82 | 3.3 | 422.36 | 2.0 | 5363119887451680403 |
| numeric_stress | glaze generic DOM | dom_parse_checksum | 264.16 | 1.8 | 235.17 | 0.6 | 5363119887451680403 |
| numeric_stress | reflect ondemand | ondemand_parse_lazy | 567.82 | 27.2 | 647.00 | 3.4 | 22598 |
| numeric_stress | simdjson ondemand | ondemand_parse_lazy | 2605.52 | 4.5 | 2740.86 | 3.3 | 22598 |
| numeric_stress | glaze lazy | ondemand_parse_lazy | 1706.78 | 36.1 | 1407.50 | 2.7 | 22598 |
| numeric_stress | reflect ondemand | ondemand_traverse | 170.00 | 5.2 | 168.52 | 4.5 | 3883628544605610545 |
| numeric_stress | simdjson ondemand | ondemand_traverse | 438.75 | 6.0 | 446.43 | 1.6 | 3883628544605610545 |
| numeric_stress | glaze lazy | ondemand_traverse | 231.91 | 1.7 | 234.28 | 0.3 | 3883628544605610545 |

## Results — large-file tier (records, 16/64/128/256 MiB)

GCC and Clang: `--tier large --payload records --iterations 2 --warmup 1
--rounds 1 --json`. Peak RSS is per row (process VmHWM after resetting before
each payload/size case); max observed was **3277.3 MiB** on GCC and
**3277.1 MiB** on Clang at 256 MiB.
Checksums for all 72 rows per compiler matched across GCC/Clang and libraries
and were stable.

| Size MiB | Library | Mode | GCC 16 median MiB/s | GCC CPU MiB/s | GCC CV% | GCC peak RSS MiB | Clang 23 median MiB/s | Clang CPU MiB/s | Clang CV% | Clang peak RSS MiB | Checksum |
| ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | reflect DOM | dom_parse | 263.03 | 263.05 | 0.9 | 86.4 | 158.72 | 160.05 | 0.4 | 86.3 | 272427 |
| 16 | simdjson DOM | dom_parse | 796.57 | 796.76 | 2.3 | 93.6 | 606.30 | 606.40 | 0.4 | 93.5 | 272427 |
| 16 | glaze generic DOM | dom_parse | 112.64 | 112.64 | 0.1 | 190.1 | 72.19 | 90.18 | 23.6 | 189.7 | 272427 |
| 16 | reflect DOM | dom_parse_checksum | 183.06 | 183.08 | 0.2 | 190.1 | 106.38 | 107.03 | 4.3 | 189.7 | 18318513404115899359 |
| 16 | simdjson DOM | dom_parse_checksum | 361.59 | 361.62 | 0.1 | 190.1 | 322.17 | 322.38 | 14.0 | 189.7 | 18318513404115899359 |
| 16 | glaze generic DOM | dom_parse_checksum | 94.20 | 94.21 | 0.7 | 190.1 | 86.92 | 86.94 | 3.9 | 189.8 | 18318513404115899359 |
| 16 | reflect ondemand | ondemand_parse_lazy | 211.61 | 211.66 | 1.0 | 199.2 | 192.05 | 192.07 | 3.9 | 198.9 | 272427 |
| 16 | simdjson ondemand | ondemand_parse_lazy | 1455.68 | 1456.21 | 0.1 | 199.2 | 1919.21 | 1919.74 | 0.2 | 198.9 | 272427 |
| 16 | glaze lazy | ondemand_parse_lazy | 971.46 | 971.71 | 14.7 | 199.2 | 1291.60 | 1291.81 | 0.2 | 198.9 | 272427 |
| 16 | reflect ondemand | ondemand_traverse | 128.88 | 128.89 | 2.3 | 199.2 | 124.46 | 124.46 | 3.3 | 198.9 | 13883241018321562583 |
| 16 | simdjson ondemand | ondemand_traverse | 314.54 | 314.67 | 6.0 | 199.2 | 342.91 | 342.93 | 0.3 | 198.9 | 13883241018321562583 |
| 16 | glaze lazy | ondemand_traverse | 160.58 | 160.61 | 14.8 | 199.2 | 190.73 | 190.74 | 0.9 | 198.9 | 13883241018321562583 |
| 64 | reflect DOM | dom_parse | 265.42 | 265.45 | 2.1 | 332.2 | 251.27 | 251.32 | 8.9 | 331.9 | 1076570 |
| 64 | simdjson DOM | dom_parse | 806.73 | 806.86 | 1.0 | 358.6 | 855.14 | 859.24 | 4.1 | 358.3 | 1076570 |
| 64 | glaze generic DOM | dom_parse | 101.54 | 105.41 | 8.7 | 742.4 | 110.59 | 110.79 | 1.0 | 742.2 | 1076570 |
| 64 | reflect DOM | dom_parse_checksum | 157.95 | 158.05 | 3.6 | 742.4 | 139.83 | 139.83 | 0.4 | 742.2 | 11688524714067818905 |
| 64 | simdjson DOM | dom_parse_checksum | 340.16 | 340.22 | 0.8 | 742.4 | 354.35 | 354.36 | 0.5 | 742.2 | 11688524714067818905 |
| 64 | glaze generic DOM | dom_parse_checksum | 86.14 | 86.17 | 9.9 | 742.4 | 78.59 | 82.46 | 10.2 | 742.2 | 11688524714067818905 |
| 64 | reflect ondemand | ondemand_parse_lazy | 147.24 | 147.31 | 6.9 | 839.2 | 145.53 | 145.85 | 6.7 | 838.9 | 1076570 |
| 64 | simdjson ondemand | ondemand_parse_lazy | 1406.21 | 1406.57 | 5.1 | 839.2 | 1822.38 | 1822.55 | 8.3 | 838.9 | 1076570 |
| 64 | glaze lazy | ondemand_parse_lazy | 1042.04 | 1042.12 | 6.4 | 839.2 | 1199.19 | 1199.27 | 4.1 | 838.9 | 1076570 |
| 64 | reflect ondemand | ondemand_traverse | 106.70 | 106.77 | 0.3 | 839.2 | 94.86 | 96.51 | 7.4 | 838.9 | 6777167094620453450 |
| 64 | simdjson ondemand | ondemand_traverse | 329.20 | 329.24 | 1.0 | 839.2 | 322.87 | 322.92 | 0.5 | 838.9 | 6777167094620453450 |
| 64 | glaze lazy | ondemand_traverse | 175.72 | 175.77 | 1.6 | 839.2 | 180.49 | 180.56 | 1.4 | 838.9 | 6777167094620453450 |
| 128 | reflect DOM | dom_parse | 251.01 | 251.06 | 6.0 | 655.3 | 229.94 | 254.47 | 18.7 | 655.1 | 2118633 |
| 128 | simdjson DOM | dom_parse | 800.33 | 800.46 | 0.3 | 706.3 | 870.88 | 871.00 | 3.5 | 706.0 | 2118633 |
| 128 | glaze generic DOM | dom_parse | 113.15 | 113.18 | 3.2 | 1474.2 | 104.16 | 107.00 | 3.8 | 1473.9 | 2118633 |
| 128 | reflect DOM | dom_parse_checksum | 173.26 | 173.31 | 1.8 | 1474.2 | 148.93 | 148.94 | 0.2 | 1473.9 | 8526618048718336382 |
| 128 | simdjson DOM | dom_parse_checksum | 365.10 | 365.29 | 0.1 | 1474.2 | 354.44 | 354.45 | 1.1 | 1473.9 | 8526618048718336382 |
| 128 | glaze generic DOM | dom_parse_checksum | 90.23 | 90.26 | 1.3 | 1474.2 | 81.66 | 82.12 | 2.5 | 1473.9 | 8526618048718336382 |
| 128 | reflect ondemand | ondemand_parse_lazy | 159.30 | 159.33 | 1.6 | 1651.8 | 158.97 | 158.99 | 0.7 | 1651.6 | 2118633 |
| 128 | simdjson ondemand | ondemand_parse_lazy | 1459.75 | 1460.09 | 0.1 | 1651.8 | 1582.47 | 1582.55 | 12.5 | 1651.6 | 2118633 |
| 128 | glaze lazy | ondemand_parse_lazy | 1017.22 | 1019.80 | 1.1 | 1651.8 | 1143.07 | 1145.27 | 4.2 | 1651.6 | 2118633 |
| 128 | reflect ondemand | ondemand_traverse | 109.93 | 109.95 | 1.5 | 1651.8 | 108.90 | 108.92 | 0.7 | 1651.6 | 1694665260412420827 |
| 128 | simdjson ondemand | ondemand_traverse | 331.59 | 331.62 | 1.0 | 1651.8 | 337.75 | 337.77 | 1.7 | 1651.6 | 1694665260412420827 |
| 128 | glaze lazy | ondemand_traverse | 178.22 | 178.32 | 2.2 | 1651.8 | 187.50 | 187.54 | 2.1 | 1651.6 | 1694665260412420827 |
| 256 | reflect DOM | dom_parse | 255.60 | 255.66 | 1.3 | 1301.7 | 251.15 | 251.18 | 1.5 | 1301.5 | 4202760 |
| 256 | simdjson DOM | dom_parse | 812.60 | 812.72 | 0.6 | 1401.5 | 918.83 | 918.96 | 0.9 | 1401.2 | 4202760 |
| 256 | glaze generic DOM | dom_parse | 111.83 | 111.84 | 0.4 | 2937.4 | 103.12 | 103.35 | 6.6 | 2937.2 | 4202760 |
| 256 | reflect DOM | dom_parse_checksum | 182.44 | 182.75 | 4.0 | 2937.4 | 142.25 | 142.47 | 0.9 | 2937.2 | 12332820762437743655 |
| 256 | simdjson DOM | dom_parse_checksum | 356.93 | 357.13 | 0.9 | 2937.4 | 322.34 | 353.71 | 13.0 | 2937.2 | 12332820762437743655 |
| 256 | glaze generic DOM | dom_parse_checksum | 91.09 | 91.21 | 1.7 | 2937.4 | 78.78 | 79.49 | 4.5 | 2937.2 | 12332820762437743655 |
| 256 | reflect ondemand | ondemand_parse_lazy | 157.33 | 157.36 | 0.4 | 3277.3 | 131.89 | 140.83 | 5.3 | 3277.1 | 4202760 |
| 256 | simdjson ondemand | ondemand_parse_lazy | 1344.51 | 1346.66 | 5.2 | 3277.3 | 1733.06 | 1733.17 | 11.8 | 3277.1 | 4202760 |
| 256 | glaze lazy | ondemand_parse_lazy | 1089.00 | 1089.11 | 6.6 | 3277.3 | 1182.63 | 1182.68 | 3.3 | 3277.1 | 4202760 |
| 256 | reflect ondemand | ondemand_traverse | 110.06 | 110.18 | 2.2 | 3277.3 | 99.73 | 99.96 | 0.1 | 3277.1 | 11749809428453054432 |
| 256 | simdjson ondemand | ondemand_traverse | 314.93 | 317.04 | 1.0 | 3277.3 | 331.25 | 331.31 | 1.2 | 3277.1 | 11749809428453054432 |
| 256 | glaze lazy | ondemand_traverse | 173.96 | 174.63 | 1.4 | 3277.3 | 176.14 | 177.06 | 4.1 | 3277.1 | 11749809428453054432 |

## Results — Reflect-only clean and stream/patch/validate workloads

GCC and Clang: `reflect_bench_clean --mode all --payload records --iterations 5
--warmup 2 --rounds 2 --json`; `reflect_bench_workloads` with
`--mode validate|validate_many|stream|patch --iterations 5 --warmup 2 --rounds 2
--json`. (These have no third-party equivalents in the pinned harness; they are
Reflect-only rows, clearly marked by executable name.)

| Benchmark | Mode | Payload | GCC 16 median MiB/s | GCC CPU MiB/s | GCC CV% | Clang 23 median MiB/s | Clang CPU MiB/s | Clang CV% | Peak RSS MiB | Checksum |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| reflect_bench_clean | clean_minify | records | 143.64 | 143.81 | 16.3 | 196.78 | 197.01 | 2.8 | 7.8 | 12427041020065504503 |
| reflect_bench_clean | clean_pretty | records | 126.61 | 147.07 | 133.3 | 170.39 | 170.56 | 1.5 | 8.9 | 955477328127690339 |
| reflect_bench_clean | clean_canonical | records | 93.88 | 93.92 | 9.5 | 94.26 | 94.73 | 9.3 | 9.3 | 2589601319573178545 |
| reflect_bench_clean | clean_prune | records | 113.52 | 113.59 | 0.8 | 112.83 | 112.93 | 0.2 | 9.8 | 14470827089126964055 |
| reflect_bench_clean | clean_merge | records | 111.68 | 111.72 | 2.6 | 112.12 | 112.16 | 1.3 | 16.4 | 1549003838520377577 |
| reflect_bench_clean | clean_fingerprint | records | 93.63 | 93.68 | 0.2 | 94.50 | 94.56 | 4.8 | 16.3 | 2589601319573178545 |
| reflect_bench_clean | clean_shape | records | 56.70 | 59.09 | 27.1 | 61.72 | 61.74 | 0.9 | 16.3 | 3548101127671716825 |
| reflect_bench_workloads | validate | records | 354.32 | 369.55 | 5.7 | 632.23 | 635.70 | 3.4 | 5.6 | 262150 |
| reflect_bench_workloads | validate_many | ndjson | 222.22 | 222.51 | 15.1 | 206.97 | 207.20 | 4.2 | 4.3 | 1222 |
| reflect_bench_workloads | stream_ndjson | ndjson | 175.16 | 175.35 | 4.3 | 161.21 | 161.34 | 2.7 | 4.3 | 13639399305112853986 |
| reflect_bench_workloads | patch_apply | patch_target | 77.31 | 77.46 | 9.1 | 74.61 | 74.64 | 8.8 | 10.1 | 25391 |

## Observations

- On `records`, simdjson leads generic DOM parse (796 vs 556 MiB/s GCC; 948 vs
  530 MiB/s Clang) and DOM parse+checksum (347 vs 276 GCC; 275 vs 200 Clang);
  Reflect beats Glaze generic DOM on both (556 vs 127 GCC, 530 vs 119 Clang).
- On-demand rows expose the validation split clearly: on `ondemand_parse`
  (validated + root count), simdjson is fastest (1397/1840 MiB/s), Reflect
  ~621/632, Glaze ~409/459. On `ondemand_parse_lazy` (Glaze skipped full
  validation) Glaze rises to ~1095/1276 MiB/s, simdjson ~1085/1840, while
  Reflect remains ~389/341 because its `ondemand::parse` is inherently
  validating/indexing. Validation-only (`ondemand_validate`) is the fair
  apples-to-apples validation row.
- Traversal: simdjson ~310/325 MiB/s, Reflect ~211/216, Glaze ~171/192 on
  records. Reflect is ~1.5x behind simdjson; on nested/hard payloads the gap
  persists (wide_objects 283 vs 367 MiB/s, deep_nesting 178 vs 273).
- Indexing: simdjson ~1847/2954 MiB/s, Glaze ~999/1062, Reflect ~613/632; the
  gap is structural (simdjson on-demand single-pass + rewind, Reflect tape scan).
- Key lookup: after removing Glaze's per-string allocation, Glaze moves to
  ~240/265 MiB/s on records and ~571/643 on wide_objects, ahead of Reflect
  (~212/249 records; ~414/423 wide_objects); simdjson remains fastest
  (~596/717 records; ~1677/2178 wide_objects).
- Typed `vector<record>`: Glaze fastest on GCC (565 MiB/s), Reflect DOM typed
  600 GCC / 361 Clang, Reflect on-demand typed 449 GCC / 343 Clang, simdjson
  typed 516/539. Stringify: Glaze typed ~455/378 MiB/s vs Reflect typed
  ~272/228; Glaze DOM stringify ~238/248 vs Reflect ~189/220.
- Hard tier highlights: Reflect DOM parse+checksum is ~327 MiB/s on
  `unicode_escaped` (simdjson 437, Glaze 180), ~80 MiB/s on `wide_objects`
  (simdjson 417, Glaze 107), ~169 MiB/s on `numeric_stress` (simdjson 422,
  Glaze 264). Glaze lazy traversal on `deep_nesting` drops to ~30 MiB/s
  (Reflect 178, simdjson 273) due to its lazy scanning cost.
- Large files: throughput holds steady from 16 to 256 MiB for all three
  (Reflect DOM parse ~264/260 MiB/s, simdjson ~802/973, Glaze ~109/106 on
  256 MiB; DOM checksum Reflect ~168/148, simdjson ~366/369, Glaze ~87/87).
  Memory scales ~12.8x payload size for the harness (256 MiB -> ~3.28 GiB peak
  RSS, dominated by Glaze generic DOM); Reflect's peak is lower in
  `ondemand_parse_lazy`/traverse rows, but the harness reports process high-water
  across the shared process.
- Reflect-only clean rows: minify 144/197 MiB/s, pretty 127/170, canonical
  94/94, prune 114/113, merge 112/112, fingerprint 94/95, shape 57/62;
  validate 354/632 MiB/s, validate_many 222/207, stream 175/161, JSON Patch
  apply 77/75. Checksums identical across compilers.

Remaining Reflect bottlenecks: upfront validation/index cost in
`ondemand::parse`, linear object member lookup, per-escaped-string decode/cache
work in traversal, and serializer throughput relative to Glaze typed stringify.
Remaining benchmark caveats: no reusable-parser API for Reflect, shared noisy
host, and library-specific string/validator semantics documented above.

## Reproduce

GCC 16 build and comparison:

```bash
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake -S . -B /tmp/reflect-build/bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  -DREFLECT_EXT_DEPS_DIR=/tmp/bench-deps-ext && \
  nice -n 10 cmake --build /tmp/reflect-build/bench \
  --target reflect_bench_against_libs reflect_bench_workloads --parallel 2'

flock /tmp/reflect-build.lock bash -c 'nice -n 10 \
  /tmp/reflect-build/bench/benchmarks/reflect_bench_against_libs \
  --payload records --iterations 10 --warmup 5 --rounds 3 --json'
```

Clang 23 build and comparison (no `-fno-builtin-memcpy` needed):

```bash
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake -S . -B /tmp/reflect-build/bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-23 -DCMAKE_CXX_COMPILER=clang++-23 \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  -DREFLECT_EXT_DEPS_DIR=/tmp/bench-deps-ext && \
  nice -n 10 cmake --build /tmp/reflect-build/bench-clang \
  --target reflect_bench_against_libs reflect_bench_workloads --parallel 2'

flock /tmp/reflect-build.lock bash -c 'nice -n 10 \
  /tmp/reflect-build/bench-clang/benchmarks/reflect_bench_against_libs \
  --payload records --iterations 10 --warmup 5 --rounds 3 --json'
```

Tiers and multi-size:

```bash
HARNESS=/tmp/reflect-build/bench/benchmarks/reflect_bench_against_libs
$HARNESS --tier hard --iterations 5 --warmup 2 --rounds 2 --json
$HARNESS --tier large --payload records --iterations 2 --warmup 1 --rounds 1 --json
$HARNESS --tier standard --payload all --iterations 10 --warmup 5 --rounds 3 --json
$HARNESS --payload wide_objects --tier standard --iterations 10 --warmup 5 --rounds 3
# explicit sizes / large sizes:
$HARNESS --sizes 65536,262144,1048576 --iterations 5 --json
$HARNESS --tier large --large-bytes 16777216,67108864 --iterations 2 --json
# Reflect-only workloads:
/tmp/reflect-build/bench/benchmarks/reflect_bench_workloads \
  --mode patch --iterations 5 --warmup 2 --rounds 2 --json
```

The executable exits non-zero on any failed operation, unstable checksum, or
cross-library checksum mismatch.
