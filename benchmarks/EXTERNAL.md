# External JSON libraries: yyjson, nlohmann/json, RapidJSON, Jsonifier, Glaze, simdjson, Reflect

Full AVX2 comparison of Reflect against pinned simdjson `v5.5.0`, Glaze `v9.1.0`,
yyjson `0.13.0`, nlohmann/json `v3.12.0`, RapidJSON `v1.1.0`, and Jsonifier
`v1.0.2` across every
deterministic payload, the standard/hard/large tiers, and the Reflect-only clean
and workload benchmarks. The three-library tables in [COMPARISON.md](COMPARISON.md)
remain valid for their recorded run; this file records the current tree after the
final scanner optimizations.

> Note: the measured tables below were recorded with Jsonifier `v1.0.2`. The
> pinned dependency in `scripts/ci/run_external_compare.sh` is now `v1.1.0`;
> the numbers and v1.0.2 limitation notes are retained as that measurement
> snapshot.

## Host, toolchains, dependencies, and flags

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, Linux 6.8.0-1073-azure x86_64, AVX2 native, no native AVX-512
- GCC: `g++-16` — 16.0.1 20260315 (experimental) [trunk r16-8100-g3aca3bae8ee]
- Clang: `clang++-23` — Ubuntu clang version 23.1.8 (++20261215074230+8bd1f7f0e771-1~exp1~20261215074251.108)
- CMake 4.4.3, Ninja, Release build, `-O3 -DNDEBUG -march=native`, `--isa avx2` on every row
- GCC 16 also passes `-fno-builtin-memcpy` as the documented GCC 16 snapshot workaround; Clang 23 builds without it
- Pinned dependency checkouts: `/tmp/bench-deps-pinned/glaze` (`v9.1.0`), `/tmp/bench-deps-pinned/simdjson` (`v5.5.0`, singleheader), `/tmp/bench-deps-ext/yyjson` (`0.13.0`), `/tmp/bench-deps-ext/nlohmann_json` (`v3.12.0`, single_include), `/tmp/bench-deps-ext/rapidjson` (`v1.1.0`), `/tmp/bench-deps-ext/jsonifier` (`v1.0.2`, header-only)
- Both compilers built every benchmark target with `-Werror`; third-party headers are included as `SYSTEM`, and GCC-only/GCC 16-specific warning options are confined to the comparison executable. RapidJSON v1.1.0 has an ill-formed `GenericStringRef` copy-assignment on const members (GCC 16 warns `-Wtemplate-body`, Clang 23 rejects it); CMake patches a build-tree copy of the headers without modifying the pinned checkout. Jsonifier is enabled automatically when `jsonifier/include/jsonifier` is present; the comparison executable adds `-fconstexpr-ops-limit=1000000000` (GCC) / `-fconstexpr-steps=100000000` (Clang) for its compile-time reflection maps.
- Date: 2026-12-23

Build and run commands:

```bash
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake -S . -B /tmp/reflect-build/ext-bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  -DREFLECT_EXT_DEPS_DIR=/tmp/bench-deps-ext && \
  nice -n 10 cmake --build /tmp/reflect-build/ext-bench --parallel 2'

# Clang 23: -DCMAKE_C_COMPILER=clang-23 -DCMAKE_CXX_COMPILER=clang++-23, no -fno-builtin-memcpy

H=/tmp/reflect-build/ext-bench/benchmarks/reflect_bench_against_libs
$H --isa avx2 --tier standard --payload all --iterations 10 --warmup 5 --rounds 3 --json
$H --isa avx2 --tier hard --iterations 5 --warmup 2 --rounds 2 --json
$H --isa avx2 --tier large --payload records --iterations 2 --warmup 1 --rounds 1 --json
```

`scripts/ci/run_external_compare.sh` also accepts `COMPARE_EXT_DEPS_DIR` and clones the pinned yyjson/nlohmann/RapidJSON/Jsonifier releases when missing.

## Coverage, modes, and checksum protocol

All 18 deterministic payloads are covered: `records`, `strings`, `numbers`, `nested`, `telemetry`, `config`, `geojson`, `products`, `events`, `ndjson`, `unicode_escaped`, `numeric_arrays`, `wide_objects`, `long_strings`, `deep_nesting`, `whitespace_stress`, `numeric_stress`, `patch_target`.

| Mode | Libraries | Notes |
| --- | --- | --- |
| `dom_parse` | Reflect, simdjson, Glaze, yyjson, nlohmann, RapidJSON (Jsonifier N/A) | Parse into the generic DOM and checksum root container size. For `ndjson`, parse every line-delimited document and checksum the document count. Jsonifier has no safe order-preserving generic DOM: v1.0.2 `raw_json_data` corrupts memory on several valid payloads and its object container is unordered_map. |
| `dom_parse_checksum` | Reflect, simdjson, Glaze, yyjson, nlohmann, RapidJSON (Jsonifier N/A) | Parse and recursively hash every key/scalar/container in document order. For `ndjson`, hash each document root in order into one stream hash. Omitted for Jsonifier (no ordered generic DOM traversal). |
| `dom_stringify` | Reflect, Glaze, yyjson, nlohmann, RapidJSON (Jsonifier N/A) | Compact serialization of a prepared generic DOM (simdjson/Jsonifier have no generic DOM serializer). Jsonifier typed records serialization is covered by `typed_stringify`/`typed_stringify_to`. |
| `dom_stringify_to` | Reflect, Glaze, yyjson, RapidJSON (Jsonifier N/A) | Serialization into a reused output buffer (nlohmann `dump()` only returns `std::string`; simdjson/Jsonifier have no generic DOM serializer). |
| `ondemand_validate` | Reflect, simdjson, Glaze, Jsonifier | Validation-only row for all 18 payloads (`ndjson` included as stream validation). Reflect uses `validate` / `validate_many`, simdjson DOM parse / `parse_many`, Glaze `validate_json` (per-line for `ndjson`), Jsonifier `validateJson` (per-line for `ndjson`). |
| `ondemand_parse` / `ondemand_parse_lazy` / `ondemand_traverse` / `ondemand_index` / `ondemand_key_lookup` | Reflect, simdjson, Glaze | Unchanged semantics from COMPARISON: validated+root index, lazy root index, recursive traversal, positional index, key lookup. Jsonifier has no on-demand API (N/A). |
| `typed_records`, `typed_stringify`, `typed_stringify_to` | Reflect variants, simdjson (typed records), Glaze, Jsonifier | `records` only, where equivalent typed APIs exist. Jsonifier uses `core<record>` reflection for parse and buffer serialization. |
| clean and workload executables | Reflect only | `reflect_bench_clean --mode all` and `reflect_bench_workloads` validate/validate_many/stream/patch. Jsonifier minify/prettify are unsafe on `deep_nesting` in v1.0.2 (fails/crashes), so no equivalent clean row is included. |

Fairness and API notes:

- nlohmann/json uses `nlohmann::ordered_json` (the insertion-order specialization of `nlohmann::json`) so its generic DOM preserves source member order like every other library; default `nlohmann::json` sorts object keys. Parsing, allocation, and serialization use the same nlohmann implementation.
- RapidJSON parses with `kParseFullPrecisionFlag | kParseValidateEncodingFlag` so floating-point conversion and UTF-8 validation match the other libraries; default RapidJSON parsing is deliberately approximate/faster. RapidJSON is DOM-only.
- yyjson parses with `YYJSON_READ_NOFLAG` and allocates a fresh `yyjson_doc` per operation. `dom_stringify` uses `yyjson_write`; `dom_stringify_to` uses the allocation-free `yyjson_write_buf` with a preallocated buffer sized for the documented temporary-space requirement.
- Glaze `glz::generic` stores all numbers as `double`; checksums normalize numbers to `double` across libraries. Every payload number in this suite is exactly representable in `double`.
- simdjson reuses its DOM/on-demand parser and `padded_string` across iterations (idiomatic for simdjson); Reflect takes a plain `string_view` with no padding and returns fresh documents. Reflect has no reusable-parser API. The 256 MiB RSS includes simdjson parser retention where noted.
- For `ndjson`, simdjson uses `dom::parser::parse_many` (its batch streaming DOM API); Reflect, Glaze, yyjson, nlohmann, and RapidJSON parse each newline-delimited slice with their single-document APIs. Reflect has no DOM stream parser, so this asymmetry is documented rather than hidden.
- Jsonifier v1.0.2 is a compile-time typed reflection library. `jsonifier::core<bench_cmp::record>` registers the four record fields; parsing uses `parseJson`, validation uses `validateJson`, serialization uses the destination-buffer `serializeJson` overload. The documented single-argument return-string overload is not present in v1.0.2, so `typed_stringify` uses a local `std::string` buffer and `typed_stringify_to` reuses one buffer. A single `jsonifier_core<>` instance is reused across rows (idiomatic for Jsonifier).
- Jsonifier generic/stream/on-demand modes are N/A: v1.0.2 `raw_json_data` heap-corrupts on `nested`, `telemetry`, `geojson`, `products`, `whitespace_stress`, and `patch_target`, traps on `numeric_arrays`, and stores objects in `unordered_map` (order not preserved); its `minifyJson`/`prettifyJson` fail or segfault on 48-level `deep_nesting`. No equivalent safe generic DOM, checksum, stringify, indexing, key lookup, or multi-document API exists for Jsonifier in this harness, so only validation and typed records rows are reported.
- Stringify rows measure output-byte hashing inside the timed operation (stable checksum). Because serializer number/escaping conventions can differ, every serialized output is additionally re-parsed with `nlohmann::json` (sorted keys, normalized numbers) and hashed; cross-library equality is enforced on that semantic checksum. The `byte_identical` column reports whether all libraries produced identical compact bytes for that payload/mode.
- Every operation is warmed up and measured with `--rounds`; wall time uses `steady_clock`, CPU time uses `CLOCK_THREAD_CPUTIME_ID`, and the thread is pinned. Peak RSS (`VmHWM`) is reset and freed heap is trimmed before each row so per-row RSS reflects that operation; the large-tier memory guard checks available memory before rows at 128 MiB and above (no rows were skipped).

Checksum verification: **all 653 standard rows, 333 hard rows, and 100 large rows per compiler were stable and identical across GCC 16 and Clang 23, and all semantic checksums matched across libraries within every mode/payload/size group** (158 standard, 81 hard, 24 large groups). Every command exited 0 with empty stderr.

## Results — standard tier (all 18 payloads, 262144-byte target)

GCC/Clang: `--tier standard --payload all --iterations 10 --warmup 5 --rounds 3 --json`. Cells are median MiB/s (GCC 16 / Clang 23).

### DOM parse

| Payload | reflect DOM GCC / Clang | simdjson DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| records | 561.10 / 505.25 | 791.36 / 610.87 | 124.53 / 79.50 | 837.23 / 1082.32 | 75.99 / 70.42 | 294.83 / 252.53 |
| strings | 754.02 / 750.68 | 1231.60 / 1397.83 | 297.52 / 279.75 | 1949.38 / 1918.58 | 96.35 / 95.44 | 358.37 / 251.39 |
| numbers | 542.18 / 559.58 | 574.44 / 633.60 | 279.33 / 244.69 | 662.86 / 1048.47 | 75.58 / 76.40 | 258.80 / 293.04 |
| nested | 456.38 / 452.90 | 684.29 / 525.15 | 153.09 / 142.12 | 632.52 / 927.48 | 55.72 / 49.89 | 278.97 / 233.37 |
| telemetry | 541.03 / 539.30 | 891.34 / 1059.10 | 173.86 / 164.56 | 939.80 / 1338.09 | 76.00 / 70.77 | 320.73 / 251.26 |
| config | 308.20 / 288.78 | 1528.69 / 1662.71 | 336.21 / 310.31 | 1398.51 / 1719.81 | 104.69 / 101.98 | 452.73 / 355.03 |
| geojson | 557.11 / 531.67 | 746.99 / 854.64 | 184.22 / 169.01 | 770.00 / 1237.47 | 58.95 / 53.98 | 298.91 / 269.85 |
| products | 592.71 / 590.04 | 924.76 / 1127.95 | 180.29 / 170.65 | 965.01 / 1298.86 | 74.81 / 71.85 | 323.42 / 243.98 |
| events | 765.67 / 742.17 | 1161.13 / 1388.38 | 259.67 / 239.66 | 1146.99 / 1560.74 | 84.43 / 81.79 | 328.52 / 249.35 |
| ndjson | 413.80 / 415.69 | 1192.10 / 1326.11 | 294.52 / 270.70 | 973.67 / 1227.64 | 87.00 / 82.41 | 313.61 / 236.50 |
| unicode_escaped | 615.46 / 578.31 | 1121.01 / 1219.55 | 262.96 / 259.65 | 1234.36 / 1673.19 | 96.97 / 92.23 | 337.35 / 251.16 |
| numeric_arrays | 496.13 / 450.52 | 535.34 / 562.91 | 230.52 / 201.01 | 786.18 / 905.40 | 57.31 / 52.26 | 317.45 / 353.75 |
| wide_objects | 90.28 / 91.90 | 1129.07 / 1249.36 | 134.35 / 147.32 | 888.43 / 1438.25 | 51.47 / 49.42 | 322.65 / 263.52 |
| long_strings | 727.17 / 773.03 | 1482.79 / 1420.77 | 1127.32 / 1130.37 | 1782.55 / 1952.87 | 209.75 / 183.24 | 485.67 / 251.80 |
| deep_nesting | 428.68 / 395.07 | 484.86 / 791.38 | 138.93 / 148.70 | 824.18 / 924.12 | 65.49 / 65.87 | 270.68 / 221.58 |
| whitespace_stress | 210.63 / 186.70 | 805.79 / 1264.62 | 254.39 / 234.02 | 826.87 / 960.69 | 103.92 / 93.81 | 388.01 / 353.01 |
| numeric_stress | 471.98 / 410.42 | 753.67 / 800.45 | 354.50 / 306.01 | 449.60 / 1069.80 | 76.48 / 72.96 | 313.96 / 326.93 |
| patch_target | 583.51 / 587.38 | 776.62 / 903.62 | 162.16 / 150.07 | 754.26 / 1311.63 | 67.38 / 61.41 | 283.16 / 231.74 |

### DOM parse + checksum

| Payload | reflect DOM GCC / Clang | simdjson DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| records | 205.37 / 201.28 | 315.41 / 351.29 | 145.35 / 139.41 | 318.57 / 324.40 | 65.25 / 59.94 | 200.25 / 170.90 |
| strings | 342.82 / 286.43 | 442.02 / 443.13 | 189.71 / 179.34 | 419.50 / 399.58 | 81.04 / 78.55 | 235.27 / 179.26 |
| numbers | 245.80 / 163.49 | 321.81 / 274.35 | 207.30 / 181.99 | 344.47 / 414.38 | 69.58 / 66.53 | 188.28 / 207.32 |
| nested | 210.54 / 166.15 | 296.89 / 303.33 | 108.75 / 101.61 | 246.40 / 280.54 | 47.67 / 42.53 | 179.88 / 155.42 |
| telemetry | 249.20 / 205.26 | 348.15 / 365.93 | 124.37 / 120.16 | 320.58 / 345.15 | 64.02 / 59.69 | 199.14 / 173.31 |
| config | 217.28 / 189.15 | 557.03 / 555.17 | 222.42 / 209.91 | 473.97 / 480.95 | 89.20 / 85.29 | 298.45 / 247.29 |
| geojson | 231.19 / 178.91 | 363.34 / 372.48 | 133.44 / 122.15 | 312.57 / 350.82 | 52.08 / 43.71 | 203.60 / 186.43 |
| products | 260.15 / 214.48 | 361.41 / 378.79 | 126.12 / 123.17 | 312.87 / 343.49 | 63.52 / 60.50 | 208.19 / 170.27 |
| events | 295.55 / 258.60 | 407.30 / 414.52 | 167.71 / 158.91 | 354.30 / 369.86 | 70.24 / 68.43 | 221.78 / 174.12 |
| ndjson | 227.26 / 208.38 | 415.52 / 417.82 | 183.39 / 170.53 | 325.02 / 351.97 | 72.36 / 69.40 | 206.88 / 164.41 |
| unicode_escaped | 312.75 / 258.89 | 424.73 / 422.17 | 175.29 / 170.58 | 383.91 / 408.82 | 81.81 / 77.44 | 226.25 / 179.76 |
| numeric_arrays | 194.00 / 127.83 | 291.98 / 298.95 | 168.48 / 153.36 | 333.92 / 373.76 | 51.58 / 46.89 | 209.20 / 231.72 |
| wide_objects | 73.79 / 71.11 | 415.20 / 407.03 | 105.10 / 110.84 | 375.35 / 370.40 | 44.79 / 45.40 | 215.95 / 184.78 |
| long_strings | 393.73 / 403.53 | 548.30 / 530.70 | 483.43 / 432.18 | 568.94 / 557.04 | 167.32 / 153.20 | 298.91 / 196.90 |
| deep_nesting | 208.54 / 165.23 | 286.15 / 275.83 | 103.96 / 101.56 | 259.85 / 251.86 | 59.68 / 53.67 | 169.97 / 138.53 |
| whitespace_stress | 157.52 / 138.07 | 497.05 / 502.40 | 181.23 / 170.64 | 373.79 / 405.22 | 86.71 / 81.30 | 266.20 / 240.45 |
| numeric_stress | 224.52 / 160.54 | 421.31 / 422.17 | 261.26 / 230.13 | 380.73 / 497.24 | 70.04 / 66.13 | 237.37 / 240.99 |
| patch_target | 233.53 / 178.31 | 318.31 / 320.37 | 113.10 / 108.12 | 280.14 / 289.61 | 56.73 / 51.84 | 184.76 / 157.92 |

### DOM stringify

`Bytes` is `exact` when all five serializers produced identical compact JSON bytes, `semantic` when bytes differed but re-parsed semantic checksums matched.

| Payload | reflect DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang | Bytes |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| records | 354.14 / 342.87 | 245.58 / 247.85 | 460.81 / 432.25 | 180.67 / 159.36 | 231.86 / 228.47 | semantic |
| strings | 454.23 / 468.48 | 368.76 / 411.94 | 588.87 / 526.58 | 217.43 / 197.85 | 308.38 / 296.35 | exact |
| numbers | 212.90 / 201.70 | 208.05 / 215.04 | 372.41 / 376.34 | 202.31 / 178.42 | 238.63 / 235.51 | semantic |
| nested | 309.88 / 287.29 | 221.51 / 231.41 | 435.12 / 407.25 | 173.23 / 154.22 | 231.43 / 215.03 | exact |
| telemetry | 355.34 / 342.53 | 274.85 / 277.84 | 455.27 / 444.22 | 181.76 / 159.16 | 241.36 / 231.53 | semantic |
| config | 585.70 / 573.57 | 428.62 / 440.78 | 837.22 / 762.70 | 325.35 / 281.05 | 409.05 / 387.68 | semantic |
| geojson | 189.37 / 179.03 | 260.96 / 266.04 | 387.98 / 373.43 | 180.53 / 147.88 | 197.15 / 201.56 | semantic |
| products | 351.49 / 345.01 | 294.64 / 298.45 | 452.18 / 439.45 | 183.41 / 155.39 | 245.68 / 235.41 | semantic |
| events | 410.91 / 418.19 | 322.85 / 291.50 | 522.07 / 491.11 | 205.57 / 178.91 | 285.71 / 271.46 | semantic |
| unicode_escaped | 442.05 / 442.54 | 360.30 / 374.55 | 567.15 / 502.74 | 229.68 / 202.06 | 295.76 / 250.05 | exact |
| numeric_arrays | 143.37 / 138.69 | 201.40 / 200.01 | 283.22 / 274.63 | 153.45 / 125.68 | 165.18 / 160.01 | semantic |
| wide_objects | 437.96 / 410.68 | 281.44 / 269.95 | 538.19 / 514.56 | 211.24 / 116.46 | 286.76 / 283.67 | semantic |
| long_strings | 472.31 / 475.50 | 546.86 / 554.17 | 452.18 / 491.04 | 261.13 / 246.22 | 267.10 / 322.91 | exact |
| deep_nesting | 343.08 / 367.55 | 207.33 / 239.13 | 489.45 / 479.21 | 192.59 / 168.94 | 318.82 / 304.30 | exact |
| whitespace_stress | 536.50 / 510.53 | 353.54 / 367.09 | 788.70 / 771.14 | 324.61 / 298.94 | 385.28 / 383.21 | exact |
| numeric_stress | 174.62 / 168.41 | 275.61 / 285.00 | 395.23 / 385.57 | 214.59 / 189.88 | 242.44 / 225.41 | semantic |
| patch_target | 348.93 / 298.24 | 236.85 / 239.08 | 476.76 / 420.28 | 185.98 / 164.66 | 234.28 / 228.56 | semantic |

### DOM stringify_to

| Payload | reflect DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | rapidjson DOM GCC / Clang | Bytes |
| --- | ---: | ---: | ---: | ---: | --- |
| records | 353.06 / 346.94 | 250.66 / 252.11 | 459.15 / 427.82 | 232.38 / 229.96 | semantic |
| strings | 457.46 / 442.56 | 387.21 / 426.11 | 578.70 / 538.78 | 313.40 / 302.91 | exact |
| numbers | 214.03 / 201.12 | 213.03 / 219.25 | 371.80 / 375.24 | 244.99 / 239.19 | semantic |
| nested | 309.98 / 287.39 | 226.75 / 236.12 | 435.38 / 407.36 | 233.46 / 219.06 | exact |
| telemetry | 360.46 / 346.70 | 282.14 / 285.34 | 455.38 / 443.65 | 245.68 / 237.21 | semantic |
| config | 587.14 / 580.58 | 443.19 / 451.61 | 836.34 / 761.86 | 418.93 / 396.60 | semantic |
| geojson | 188.43 / 180.70 | 266.37 / 273.44 | 390.76 / 372.37 | 199.35 / 198.28 | semantic |
| products | 359.72 / 348.37 | 306.15 / 309.18 | 456.34 / 444.87 | 252.92 / 241.85 | semantic |
| events | 415.05 / 422.25 | 329.34 / 354.02 | 522.90 / 493.71 | 291.72 / 274.28 | semantic |
| unicode_escaped | 442.90 / 347.41 | 370.18 / 316.57 | 559.12 / 524.55 | 299.77 / 287.96 | exact |
| numeric_arrays | 141.94 / 138.10 | 204.90 / 207.68 | 282.51 / 275.11 | 168.20 / 161.96 | semantic |
| wide_objects | 440.88 / 454.07 | 291.05 / 304.16 | 540.03 / 512.53 | 298.62 / 291.92 | semantic |
| long_strings | 501.77 / 521.90 | 569.00 / 577.01 | 487.63 / 501.92 | 276.70 / 336.23 | exact |
| deep_nesting | 347.42 / 369.84 | 215.52 / 247.18 | 499.52 / 470.64 | 312.86 / 250.67 | exact |
| whitespace_stress | 526.85 / 512.97 | 359.72 / 376.61 | 784.41 / 768.60 | 395.03 / 394.43 | exact |
| numeric_stress | 174.67 / 166.67 | 280.01 / 290.60 | 396.12 / 386.09 | 246.26 / 226.93 | semantic |
| patch_target | 348.60 / 313.82 | 243.57 / 244.81 | 474.11 / 410.14 | 239.78 / 222.57 | semantic |

On payloads where bytes differ (`records`, `numbers`, `telemetry`, `config`, `geojson`, `products`, `events`, `numeric_arrays`, `wide_objects`, `numeric_stress`, `patch_target`), all serializers produce semantically identical JSON; the byte split is number formatting (for example `records` score `0.00` is emitted as `0` by Reflect/Glaze and `0.0` by yyjson/nlohmann/RapidJSON, and exponent spellings differ on `numbers`/`numeric_stress`/`numeric_arrays`). `strings`, `nested`, `unicode_escaped`, `long_strings`, `deep_nesting`, and `whitespace_stress` are byte-identical across all serializers.

### Validation: Jsonifier vs Reflect (all 18 payloads)

Validation-only medians (MiB/s) and Jsonifier/Reflect ratio; `ndjson` validates every line-delimited document (Reflect `validate_many`, simdjson `parse_many`, Glaze/Jsonifier per-line loops).

| Payload | Reflect GCC | Jsonifier GCC | Ratio GCC | Reflect Clang | Jsonifier Clang | Ratio Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| records | 726.58 | 548.37 | 0.75x | 670.68 | 875.18 | 1.30x |
| strings | 838.31 | 557.43 | 0.66x | 822.33 | 1333.37 | 1.62x |
| numbers | 611.87 | 816.44 | 1.33x | 619.33 | 1200.81 | 1.94x |
| nested | 657.86 | 471.09 | 0.72x | 590.51 | 747.83 | 1.27x |
| telemetry | 815.22 | 451.60 | 0.55x | 786.01 | 996.30 | 1.27x |
| config | 1097.29 | 1020.21 | 0.93x | 1080.87 | 1538.25 | 1.42x |
| geojson | 684.00 | 636.93 | 0.93x | 644.23 | 931.12 | 1.45x |
| products | 856.53 | 651.27 | 0.76x | 811.55 | 1020.37 | 1.26x |
| events | 965.76 | 750.54 | 0.78x | 537.04 | 1159.86 | 2.16x |
| ndjson | 235.21 | 681.16 | 2.90x | 207.88 | 973.15 | 4.68x |
| unicode_escaped | 722.19 | 843.30 | 1.17x | 734.10 | 1289.35 | 1.76x |
| numeric_arrays | 558.54 | 769.40 | 1.38x | 564.45 | 1066.66 | 1.89x |
| wide_objects | 852.95 | 666.82 | 0.78x | 798.28 | 1040.22 | 1.30x |
| long_strings | 962.04 | 8734.47 | 9.08x | 914.73 | 8035.27 | 8.78x |
| deep_nesting | 630.03 | 449.39 | 0.71x | 541.54 | 722.66 | 1.33x |
| whitespace_stress | 899.61 | 816.04 | 0.91x | 886.29 | 1286.76 | 1.45x |
| numeric_stress | 680.42 | 988.30 | 1.45x | 684.28 | 1380.06 | 2.02x |
| patch_target | 733.90 | 510.85 | 0.70x | 667.81 | 828.25 | 1.24x |

### On-demand traversal (Reflect, simdjson, Glaze)

| Payload | reflect ondemand GCC / Clang | simdjson ondemand GCC / Clang | glaze lazy GCC / Clang |
| --- | ---: | ---: | ---: |
| records | 228.22 / 220.16 | 314.26 / 328.20 | 171.66 / 194.24 |
| strings | 235.75 / 233.52 | 423.77 / 431.04 | 238.27 / 247.46 |
| numbers | 151.79 / 145.27 | 346.69 / 346.78 | 173.10 / 171.27 |
| nested | 181.46 / 173.22 | 280.23 / 297.67 | 130.98 / 134.09 |
| telemetry | 256.71 / 245.87 | 337.25 / 342.28 | 192.64 / 199.73 |
| config | 367.59 / 362.72 | 526.75 / 518.55 | 205.96 / 224.96 |
| geojson | 181.44 / 179.31 | 351.15 / 368.31 | 137.38 / 128.95 |
| products | 257.12 / 242.63 | 349.09 / 350.02 | 195.65 / 199.89 |
| events | 279.78 / 276.31 | 378.46 / 387.63 | 226.18 / 228.96 |
| unicode_escaped | 193.96 / 198.12 | 396.94 / 406.24 | 199.25 / 214.24 |
| numeric_arrays | 137.10 / 127.52 | 311.85 / 320.42 | 146.12 / 142.13 |
| wide_objects | 294.83 / 288.75 | 363.75 / 372.48 | 212.41 / 232.69 |
| long_strings | 242.91 / 220.97 | 540.42 / 540.88 | 337.58 / 339.68 |
| deep_nesting | 198.76 / 192.85 | 275.10 / 286.78 | 34.19 / 31.85 |
| whitespace_stress | 289.49 / 286.76 | 463.67 / 478.63 | 174.56 / 184.96 |
| numeric_stress | 179.38 / 170.44 | 450.95 / 448.88 | 233.15 / 228.83 |
| patch_target | 209.00 / 193.61 | 288.62 / 301.28 | 141.39 / 141.68 |

### Records mode matrix (Reflect, simdjson, Glaze, Jsonifier)

| Mode | reflect ondemand GCC / Clang | simdjson GCC / Clang | glaze GCC / Clang | jsonifier GCC / Clang |
| --- | ---: | ---: | ---: | ---: |
| `ondemand_validate` | 726.58 / 670.68 | 790.67 / 947.74 | 382.43 / 717.82 | 548.37 / 875.18 |
| `ondemand_parse` | 732.72 / 652.43 | 1401.32 / 1440.76 | 396.57 / 445.73 | - |
| `ondemand_parse_lazy` | 735.62 / 663.48 | 1401.48 / 1916.66 | 1102.87 / 1205.79 | - |
| `ondemand_traverse` | 228.22 / 220.16 | 314.26 / 328.20 | 171.66 / 194.24 | - |
| `ondemand_index` | 734.45 / 669.28 | 1855.31 / 2965.07 | 1048.38 / 1154.71 | - |
| `ondemand_key_lookup` | 302.64 / 289.22 | 595.95 / 720.14 | 235.12 / 274.44 | - |

| Mode | reflect DOM typed GCC / Clang | reflect ondemand typed GCC / Clang | simdjson ondemand typed GCC / Clang | glaze typed GCC / Clang | jsonifier typed GCC / Clang |
| --- | ---: | ---: | ---: | ---: | ---: |
| `typed_records` | 606.20 / 516.73 | 597.47 / 519.14 | 514.28 / 546.45 | 573.30 / 512.75 | 462.29 / 503.63 |

| Mode | reflect typed GCC / Clang | glaze typed GCC / Clang | jsonifier typed GCC / Clang |
| --- | ---: | ---: | ---: |
| `typed_stringify` | 457.90 / 525.15 | 455.90 / 375.86 | 516.46 / 477.06 |
| `typed_stringify_to` | 465.87 / 500.61 | 463.76 / 385.92 | 510.86 / 480.01 |
Typed records and typed stringify consume identical values and produce identical output bytes/checksums across Reflect, Glaze, simdjson, and Jsonifier (checksums `1029167187392814099` and `5891855090973859950`); see `JSONL` for min/median pairs.

## Results — hard tier (9 payloads, 262144-byte target)

GCC/Clang: `--tier hard --iterations 5 --warmup 2 --rounds 2 --json`.

### DOM parse

| Payload | reflect DOM GCC / Clang | simdjson DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| strings | 685.24 / 401.27 | 989.08 / 1145.68 | 101.53 / 118.31 | 947.69 / 935.52 | 54.45 / 96.12 | 357.55 / 249.90 |
| unicode_escaped | 610.50 / 575.23 | 1171.80 / 1218.30 | 267.37 / 263.25 | 1246.40 / 1662.72 | 100.29 / 96.93 | 338.68 / 250.84 |
| numeric_arrays | 492.37 / 369.03 | 532.47 / 345.01 | 235.22 / 204.13 | 803.11 / 941.93 | 57.37 / 52.79 | 322.66 / 359.53 |
| numeric_stress | 476.26 / 408.60 | 750.97 / 798.38 | 354.24 / 309.23 | 638.30 / 1075.86 | 76.66 / 71.10 | 315.23 / 329.61 |
| wide_objects | 90.47 / 91.89 | 1138.36 / 1262.62 | 136.65 / 146.49 | 1201.57 / 1437.38 | 51.16 / 50.95 | 322.00 / 263.21 |
| long_strings | 745.20 / 749.51 | 1480.25 / 1418.47 | 1127.26 / 1125.79 | 1795.04 / 2006.72 | 211.26 / 186.96 | 502.88 / 252.25 |
| deep_nesting | 439.88 / 396.37 | 686.88 / 796.14 | 152.52 / 152.90 | 852.15 / 1004.12 | 66.59 / 67.15 | 267.38 / 220.94 |
| whitespace_stress | 211.35 / 194.12 | 1214.76 / 1267.77 | 257.67 / 244.36 | 814.01 / 1099.74 | 106.60 / 99.31 | 383.92 / 353.79 |
| events | 774.13 / 773.12 | 1236.28 / 1385.79 | 263.67 / 245.55 | 1167.87 / 1578.41 | 84.05 / 83.90 | 344.16 / 247.02 |

### DOM parse + checksum

| Payload | reflect DOM GCC / Clang | simdjson DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| strings | 354.60 / 213.52 | 402.88 / 375.38 | 189.76 / 118.11 | 437.83 / 325.96 | 81.76 / 42.69 | 235.63 / 141.96 |
| unicode_escaped | 321.32 / 256.27 | 435.39 / 422.66 | 176.77 / 173.35 | 391.71 / 403.49 | 84.05 / 80.29 | 228.25 / 179.59 |
| numeric_arrays | 194.62 / 133.43 | 296.31 / 304.73 | 170.78 / 154.81 | 348.96 / 382.00 | 51.65 / 46.83 | 213.20 / 228.79 |
| numeric_stress | 225.37 / 160.81 | 420.98 / 422.25 | 261.40 / 235.79 | 381.84 / 509.84 | 69.97 / 65.54 | 237.60 / 248.52 |
| wide_objects | 79.63 / 75.51 | 418.12 / 407.90 | 105.59 / 112.57 | 366.68 / 371.79 | 45.12 / 45.22 | 217.82 / 184.65 |
| long_strings | 397.30 / 399.75 | 543.51 / 539.76 | 482.53 / 476.96 | 575.68 / 593.37 | 169.21 / 161.65 | 314.79 / 196.33 |
| deep_nesting | 223.66 / 166.57 | 285.38 / 276.48 | 108.72 / 103.71 | 257.66 / 254.65 | 59.12 / 54.77 | 172.48 / 139.07 |
| whitespace_stress | 166.21 / 139.36 | 495.38 / 495.63 | 183.77 / 174.88 | 371.33 / 415.00 | 89.72 / 83.54 | 266.35 / 240.80 |
| events | 339.36 / 269.57 | 414.83 / 414.01 | 166.81 / 160.76 | 357.36 / 380.21 | 70.61 / 69.68 | 222.57 / 173.90 |

### DOM stringify

| Payload | reflect DOM GCC / Clang | glaze generic DOM GCC / Clang | yyjson DOM GCC / Clang | nlohmann ordered_json GCC / Clang | rapidjson DOM GCC / Clang | Bytes |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| strings | 457.30 / 474.69 | 364.02 / 421.08 | 590.95 / 562.97 | 206.13 / 190.12 | 311.44 / 300.38 | exact |
| unicode_escaped | 441.92 / 447.96 | 364.27 / 368.03 | 573.31 / 523.08 | 218.16 / 198.86 | 298.95 / 285.56 | exact |
| numeric_arrays | 143.55 / 137.55 | 203.31 / 205.48 | 280.65 / 275.50 | 154.59 / 124.80 | 167.27 / 159.10 | semantic |
| numeric_stress | 173.29 / 168.39 | 277.75 / 285.62 | 333.40 / 383.05 | 214.69 / 193.40 | 240.73 / 232.65 | semantic |
| wide_objects | 445.44 / 452.49 | 284.25 / 291.84 | 563.68 / 526.21 | 194.03 / 180.10 | 292.56 / 287.56 | semantic |
| long_strings | 499.90 / 511.19 | 552.28 / 550.64 | 500.33 / 524.84 | 263.39 / 248.04 | 267.62 / 327.50 | exact |
| deep_nesting | 353.27 / 367.85 | 216.61 / 238.54 | 504.61 / 482.62 | 194.10 / 175.17 | 318.82 / 315.61 | exact |
| whitespace_stress | 541.84 / 511.11 | 352.46 / 368.69 | 820.71 / 751.90 | 325.26 / 298.31 | 387.12 / 386.26 | exact |
| events | 410.31 / 418.81 | 320.02 / 340.74 | 540.56 / 500.11 | 206.44 / 180.01 | 284.67 / 269.79 | semantic |

### On-demand traversal

| Payload | reflect ondemand GCC / Clang | simdjson ondemand GCC / Clang | glaze lazy GCC / Clang |
| --- | ---: | ---: | ---: |
| strings | 235.08 / 233.95 | 423.55 / 431.87 | 239.74 / 248.84 |
| unicode_escaped | 200.06 / 200.52 | 399.33 / 408.29 | 168.89 / 215.97 |
| numeric_arrays | 137.41 / 130.38 | 312.08 / 322.10 | 146.42 / 142.10 |
| numeric_stress | 180.07 / 172.11 | 446.99 / 448.53 | 231.63 / 229.77 |
| wide_objects | 256.01 / 291.21 | 362.50 / 373.32 | 213.11 / 232.59 |
| long_strings | 243.54 / 225.68 | 542.43 / 541.90 | 337.01 / 339.96 |
| deep_nesting | 202.01 / 192.45 | 272.27 / 287.97 | 34.71 / 31.73 |
| whitespace_stress | 288.93 / 285.56 | 465.79 / 483.44 | 175.78 / 190.21 |
| events | 280.24 / 276.23 | 378.78 / 387.55 | 227.00 / 231.20 |

### Validation: Jsonifier vs Reflect (hard tier)

| Payload | Reflect GCC | Jsonifier GCC | Ratio GCC | Reflect Clang | Jsonifier Clang | Ratio Clang |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| strings | 825.11 | 876.09 | 1.06x | 462.41 | 737.16 | 1.59x |
| unicode_escaped | 730.12 | 845.27 | 1.16x | 734.22 | 1282.49 | 1.75x |
| numeric_arrays | 564.89 | 767.94 | 1.36x | 553.41 | 1086.84 | 1.96x |
| numeric_stress | 677.60 | 989.70 | 1.46x | 688.61 | 1380.56 | 2.00x |
| wide_objects | 837.66 | 639.71 | 0.76x | 800.07 | 1033.84 | 1.29x |
| long_strings | 946.43 | 8742.09 | 9.24x | 925.27 | 7961.07 | 8.60x |
| deep_nesting | 634.91 | 453.05 | 0.71x | 538.83 | 722.56 | 1.34x |
| whitespace_stress | 902.59 | 822.84 | 0.91x | 875.64 | 1275.42 | 1.46x |
| events | 953.75 | 759.83 | 0.80x | 888.01 | 626.92 | 0.71x |

## Results — large-file tier (records, 16/64/128/256 MiB)

GCC/Clang: `--tier large --payload records --iterations 2 --warmup 1 --rounds 1 --json`. Peak RSS is reset per row. All six libraries and Jsonifier validation completed 16/64/128/256 MiB with no memory-guard skips; the maximum observed process peak was 3277.9 MiB (GCC) / 3277.7 MiB (Clang) in the later Reflect on-demand rows, while the heaviest new DOM peak was nlohmann at 2810 MiB GCC / 2874 MiB Clang and Glaze at 2938 MiB at 256 MiB; Jsonifier validation peaked at 1823 MiB.

| Target MiB | Library | Mode | GCC median MiB/s | GCC RSS MiB | Clang median MiB/s | Clang RSS MiB | Checksum |
| ---: | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 16 | reflect DOM | `dom_parse` | 272.56 | 88.7 | 258.80 | 88.3 | 272427 |
| 16 | reflect DOM | `dom_parse_checksum` | 225.95 | 147.1 | 175.69 | 146.3 | 18318513404115899359 |
| 16 | simdjson DOM | `dom_parse` | 812.49 | 95.9 | 948.74 | 95.8 | 272427 |
| 16 | simdjson DOM | `dom_parse_checksum` | 358.17 | 96.8 | 363.33 | 96.2 | 18318513404115899359 |
| 16 | glaze generic DOM | `dom_parse` | 102.01 | 192.5 | 111.68 | 192.0 | 272427 |
| 16 | glaze generic DOM | `dom_parse_checksum` | 112.42 | 193.1 | 94.54 | 192.4 | 18318513404115899359 |
| 16 | yyjson DOM | `dom_parse` | 386.40 | 149.7 | 409.34 | 149.1 | 272427 |
| 16 | yyjson DOM | `dom_parse_checksum` | 201.16 | 150.2 | 212.27 | 149.4 | 18318513404115899359 |
| 16 | nlohmann ordered_json | `dom_parse` | 65.46 | 185.1 | 62.30 | 188.5 | 272427 |
| 16 | nlohmann ordered_json | `dom_parse_checksum` | 56.85 | 185.2 | 53.48 | 188.5 | 18318513404115899359 |
| 16 | rapidjson DOM | `dom_parse` | 285.49 | 138.8 | 195.14 | 138.2 | 272427 |
| 16 | rapidjson DOM | `dom_parse_checksum` | 193.90 | 138.8 | 171.78 | 138.3 | 18318513404115899359 |
| 64 | reflect DOM | `dom_parse` | 268.44 | 335.4 | 259.53 | 334.6 | 1076570 |
| 64 | reflect DOM | `dom_parse_checksum` | 182.85 | 561.2 | 158.51 | 560.5 | 11688524714067818905 |
| 64 | simdjson DOM | `dom_parse` | 808.34 | 361.8 | 932.37 | 361.2 | 1076570 |
| 64 | simdjson DOM | `dom_parse_checksum` | 360.17 | 361.8 | 362.21 | 361.2 | 11688524714067818905 |
| 64 | glaze generic DOM | `dom_parse` | 123.25 | 745.6 | 111.99 | 744.9 | 1076570 |
| 64 | glaze generic DOM | `dom_parse_checksum` | 109.01 | 745.6 | 104.11 | 744.9 | 11688524714067818905 |
| 64 | yyjson DOM | `dom_parse` | 315.00 | 573.5 | 332.64 | 572.7 | 1076570 |
| 64 | yyjson DOM | `dom_parse_checksum` | 222.54 | 573.5 | 222.24 | 572.7 | 11688524714067818905 |
| 64 | nlohmann ordered_json | `dom_parse` | 64.54 | 714.9 | 61.20 | 730.2 | 1076570 |
| 64 | nlohmann ordered_json | `dom_parse_checksum` | 56.82 | 714.9 | 52.06 | 730.1 | 11688524714067818905 |
| 64 | rapidjson DOM | `dom_parse` | 255.00 | 526.6 | 242.82 | 526.0 | 1076570 |
| 64 | rapidjson DOM | `dom_parse_checksum` | 196.09 | 526.7 | 170.36 | 526.0 | 11688524714067818905 |
| 128 | reflect DOM | `dom_parse` | 274.54 | 658.6 | 242.64 | 657.9 | 2118633 |
| 128 | reflect DOM | `dom_parse_checksum` | 228.33 | 1104.1 | 160.30 | 1103.3 | 8526618048718336382 |
| 128 | simdjson DOM | `dom_parse` | 807.05 | 709.4 | 957.58 | 708.9 | 2118633 |
| 128 | simdjson DOM | `dom_parse_checksum` | 359.76 | 709.4 | 360.59 | 708.9 | 8526618048718336382 |
| 128 | glaze generic DOM | `dom_parse` | 123.19 | 1477.3 | 114.09 | 1476.6 | 2118633 |
| 128 | glaze generic DOM | `dom_parse_checksum` | 132.79 | 1478.1 | 107.41 | 1476.5 | 8526618048718336382 |
| 128 | yyjson DOM | `dom_parse` | 295.21 | 1128.3 | 276.92 | 1127.5 | 2118633 |
| 128 | yyjson DOM | `dom_parse_checksum` | 215.84 | 1128.3 | 187.72 | 1127.5 | 8526618048718336382 |
| 128 | nlohmann ordered_json | `dom_parse` | 73.03 | 1414.2 | 61.53 | 1445.5 | 2118633 |
| 128 | nlohmann ordered_json | `dom_parse_checksum` | 62.03 | 1414.3 | 59.20 | 1445.5 | 8526618048718336382 |
| 128 | rapidjson DOM | `dom_parse` | 279.62 | 1033.4 | 216.28 | 1032.8 | 2118633 |
| 128 | rapidjson DOM | `dom_parse_checksum` | 198.87 | 1033.5 | 168.11 | 1032.8 | 8526618048718336382 |
| 256 | reflect DOM | `dom_parse` | 261.85 | 1305.0 | 252.79 | 1304.2 | 4202760 |
| 256 | reflect DOM | `dom_parse_checksum` | 218.62 | 2189.7 | 158.38 | 2189.0 | 12332820762437743655 |
| 256 | simdjson DOM | `dom_parse` | 774.09 | 1404.7 | 949.36 | 1404.1 | 4202760 |
| 256 | simdjson DOM | `dom_parse_checksum` | 365.60 | 1404.8 | 367.08 | 1404.2 | 12332820762437743655 |
| 256 | glaze generic DOM | `dom_parse` | 125.22 | 2940.6 | 112.19 | 2939.8 | 4202760 |
| 256 | glaze generic DOM | `dom_parse_checksum` | 133.12 | 2940.9 | 106.13 | 2939.8 | 12332820762437743655 |
| 256 | yyjson DOM | `dom_parse` | 298.48 | 2237.8 | 334.38 | 2237.0 | 4202760 |
| 256 | yyjson DOM | `dom_parse_checksum` | 216.70 | 2237.8 | 229.80 | 2237.0 | 12332820762437743655 |
| 256 | nlohmann ordered_json | `dom_parse` | 70.83 | 2812.9 | 65.33 | 2876.2 | 4202760 |
| 256 | nlohmann ordered_json | `dom_parse_checksum` | 60.33 | 2812.9 | 59.63 | 2876.2 | 12332820762437743655 |
| 256 | rapidjson DOM | `dom_parse` | 287.23 | 2061.8 | 224.12 | 2046.1 | 4202760 |
| 256 | rapidjson DOM | `dom_parse_checksum` | 191.46 | 2068.7 | 165.73 | 2046.1 | 12332820762437743655 |

At 256 MiB records, DOM parse and parse+checksum medians for all six DOM libraries are in the table above; all on-demand rows matched the DOM checksums and remained stable. Jsonifier validation also matched the stream/validation checksum at every size:

| Target MiB | Reflect GCC | Jsonifier GCC | Reflect Clang | Jsonifier Clang | Jsonifier RSS GCC / Clang MiB |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | 219.81 | 567.45 | 203.27 | 904.50 | 124.9 / 124.4 |
| 64 | 135.72 | 568.50 | 148.38 | 885.88 | 467.8 / 467.2 |
| 128 | 152.06 | 564.54 | 140.97 | 888.37 | 919.4 / 918.9 |
| 256 | 150.36 | 586.43 | 159.51 | 908.98 | 1822.7 / 1822.2 |

## Results — Reflect-only clean and workload benchmarks

GCC/Clang: `reflect_bench_clean --mode all --payload records --iterations 5 --warmup 2 --rounds 2 --json`; `reflect_bench_workloads --mode validate|validate_many|stream|patch --iterations 5 --warmup 2 --rounds 2 --json`. Checksums matched across compilers for every row.

| Benchmark | Mode | Payload | GCC median MiB/s | GCC CPU MiB/s | GCC CV% | Clang median MiB/s | Clang CPU MiB/s | Clang CV% | Peak RSS MiB | Checksum |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| reflect_bench_clean | `clean_minify` | records | 185.16 | 185.35 | 1.6 | 201.80 | 202.03 | 3.3 | 7.8 | 12427041020065504503 |
| reflect_bench_clean | `clean_pretty` | records | 159.57 | 159.71 | 0.6 | 174.38 | 174.56 | 0.5 | 9.1 | 955477328127690339 |
| reflect_bench_clean | `clean_canonical` | records | 94.50 | 94.56 | 0.3 | 94.93 | 94.98 | 0.9 | 9.7 | 2589601319573178545 |
| reflect_bench_clean | `clean_prune` | records | 151.95 | 152.10 | 2.3 | 136.74 | 136.85 | 0.4 | 10.0 | 14470827089126964055 |
| reflect_bench_clean | `clean_merge` | records | 154.89 | 154.97 | 5.9 | 137.17 | 137.23 | 4.0 | 17.3 | 1549003838520377577 |
| reflect_bench_clean | `clean_fingerprint` | records | 94.04 | 94.14 | 5.0 | 94.63 | 94.68 | 0.2 | 17.3 | 2589601319573178545 |
| reflect_bench_clean | `clean_shape` | records | 62.05 | 62.08 | 0.5 | 62.02 | 62.05 | 0.4 | 17.3 | 3548101127671716825 |
| reflect_bench_workloads | `validate` | records | 730.45 | 733.76 | 18.1 | 657.69 | 662.04 | 16.2 | 5.6 | 262150 |
| reflect_bench_workloads | `validate_many` | ndjson | 228.67 | 229.21 | 1.7 | 206.28 | 206.49 | 1.8 | 4.3 | 1222 |
| reflect_bench_workloads | `stream_ndjson` | ndjson | 177.96 | 178.14 | 2.4 | 163.88 | 164.02 | 4.6 | 4.2 | 13639399305112853986 |
| reflect_bench_workloads | `patch_apply` | patch_target | 79.68 | 79.72 | 7.6 | 69.29 | 69.34 | 16.0 | 10.1 | 25391 |

## Observations

- Generic DOM parsing is dominated by yyjson and simdjson, with a clear payload-dependent split: yyjson is fastest on 11 of 18 GCC payloads and 16 of 18 Clang payloads (especially strings, deep nesting, wide objects, numeric stress), while simdjson leads on `nested`, `config`, `events`, `ndjson`, `whitespace_stress`, `numeric_stress`, and `patch_target` on GCC and on `ndjson`/`whitespace_stress` on Clang. Across the 18 payloads, average median DOM parse MiB/s (GCC/Clang) are Reflect 506/492, simdjson 934/1044, Glaze 275/258, yyjson 990/1311, nlohmann 84/79, RapidJSON 330/272.
- DOM parse+checksum averages (GCC/Clang): Reflect 238/199, simdjson 391/392, Glaze 178/166, yyjson 355/379, nlohmann 72/67, RapidJSON 220/189. Reflect and RapidJSON are close on checksummed parsing, while yyjson/simdjson stay ahead; Glaze and nlohmann are the slowest generic DOMs.
- Compact DOM stringify averages (GCC/Clang): Reflect 360/351, Glaze 299/307, yyjson 500/476, nlohmann 213/184, RapidJSON 270/262. `stringify_to` buffer reuse is roughly neutral to modestly faster for Reflect/Glaze/yyjson/RapidJSON depending on payload; yyjson remains fastest overall, with Reflect and Glaze close to each other.
- On-demand traversal on `records` and the records validation/index/key-lookup matrix are reported above; Jsonifier appears in `ondemand_validate` (all payloads) and typed records rows only. Indexing and key lookup results match the earlier three-library profile.
- Jsonifier vs Reflect validation: Jsonifier is faster than Reflect on 6 of 18 GCC payloads and all 18 Clang payloads. The largest margins are `long_strings` (9.08x GCC / 8.78x Clang) and `ndjson` (2.90x / 4.68x; Reflect uses native `validate_many` while Jsonifier loops `validateJson` per line); excluding those two, GCC ranges 0.55x-1.45x and Clang 1.24x-2.16x. Both libraries agree on every validation checksum and on the hard-tier and 256 MiB validation rows; Jsonifier validation peaks at 1.82 GiB RSS on 256 MiB records.
- Typed `records`: Reflect DOM typed 606/517 MiB/s and on-demand typed 598/519, simdjson typed 514/547, Glaze typed 573/513, Jsonifier typed 462/504 (GCC/Clang). Typed stringify: Reflect 458/525, Glaze 456/376, Jsonifier 517/477; stringify_to: Reflect 466/501, Glaze 464/386, Jsonifier 511/480. All four libraries emit identical typed bytes and the same checksums (`1029167187392814099` for parse, `5891855090973859950` for stringify).
- Large-file scaling is flat for all six DOM implementations from 16 to 256 MiB. Memory scales with DOM representation: at 256 MiB, Reflect ~1.30 GiB, simdjson ~1.40 GiB, RapidJSON ~2.06 GiB, yyjson ~2.24 GiB, nlohmann ~2.81-2.87 GiB, Glaze ~2.94 GiB; the overall process peak (3.28 GiB) is set by the shared on-demand/simdjson parser retention in later rows, not by a single new DOM. No row required the memory guard.
- Reflect-only results remain consistent with COMPARISON.md; checksums are identical across GCC/Clang and all rows completed without warnings.

## Caveats and remaining gaps

- The host VM is shared and noisy; a few rows retain high CV or stalled samples (for example GCC `records` Glaze lazy validation CV 30.7% and Clang `patch_target` Glaze lazy validation CV 32.6%). Medians with pinning and rounds are reported; single-run differences under ~5-10% are not treated as signal.
- Reflect `ondemand::parse` always validates and builds its structural tape up front, whereas simdjson `iterate` and Glaze `lazy_json` are lazy; the rows keep those API asymmetries explicit as documented in COMPARISON.md.
- No reusable-parser API exists for Reflect, so its per-operation document/tape allocation is included; simdjson reuses parser capacity, Jsonifier reuses one `jsonifier_core<>` instance, and Glaze/nlohmann/RapidJSON/yyjson allocate fresh DOMs per operation. Glaze generic numbers are stored as `double`.
- RapidJSON v1.1.0 needed a build-tree header patch for C++26 compatibility; no pinned dependency checkout was edited. RapidJSON also disables its default approximate float mode via flags to match semantic checksums.
- Jsonifier v1.0.2 limitations: it is typed/reflection-only with no generic order-preserving DOM; `raw_json_data` corrupts the heap on `nested`, `telemetry`, `geojson`, `products`, `whitespace_stress`, and `patch_target`, traps on `numeric_arrays`, and uses `unordered_map` objects; `minifyJson`/`prettifyJson` fail or crash on 48-level `deep_nesting`; the documented single-argument `serializeJson` returning a string is absent (only destination-buffer overload exists); and there is no multi-document/stream API (`ndjson` validation loops `validateJson` per line). Therefore Jsonifier has rows only for validation (all 18 payloads) and typed records parse/serialize; generic DOM, DOM checksum, DOM stringify/stringify_to, on-demand, streaming, and clean rows are N/A and excluded rather than emulated unfairly.
- `dom_stringify_to` is absent for nlohmann (no output-buffer API) and simdjson (no serializer); `typed_records`/typed stringify remain limited to the libraries with equivalent typed APIs. `ndjson` has no single-document stringify row.
- Results depend on compiler version, flags, CPU frequency, and VM scheduling; compare runs on the same host and flags. Full machine-readable JSONL results are kept outside the repository in `/tmp/reflect-build/ext-bench-results` for reproducible inspection, and the commands above regenerate them.

