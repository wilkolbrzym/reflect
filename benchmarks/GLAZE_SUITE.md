# Glaze benchmark suite comparison

This document records a head-to-head run of the Glaze `v9.1.0` benchmark
workloads adapted to Reflect. The executable lives in
`benchmarks/glaze_suite/glaze_suite_bench.cpp`; workload attribution is in
`benchmarks/glaze_suite/ATTRIBUTION.md`.

The comparison is built only when a pinned Glaze include directory is
provided, through `-DREFLECT_GLAZE_INCLUDE=<dir>` or
`-DREFLECT_COMPARE_DEPS_DIR=<dir containing glaze/>`. Both libraries are
compiled in the same translation unit with the same optimizer settings and
run through one timing/verification harness on identical input bytes.

## Coverage map

| Glaze benchmark family | Coverage | Reflect API used | Notes |
| --- | --- | --- | --- |
| `generic_benchmark` read_json/read_json (small, medium, large) | covered | `reflect::json::parse` DOM | Same payloads; checksum is root size, full DOM hash verified out of band. |
| `generic_benchmark` write_json (small, medium) and roundtrip | covered | `reflect::json::stringify(document)` | Outputs verified semantically as JSON. |
| `generic_benchmark` key lookup | covered | `engine::value::operator[]`, `as_double`, `as_bool` | Pre-parsed DOM outside timing, matching the upstream benchmark. |
| `generic_benchmark` `std::map` adapter variant | N/A | none | Reflect has one DOM representation; no custom map adapter. |
| `lazy_benchmark` field access (small, nested, multiple) | covered | `reflect::json::ondemand::parse`, `value::operator[]`, `as_*` | Reflect on-demand builds a validated structural tape; Glaze lazy binds a view and scans on demand. |
| `lazy_benchmark` array/large iteration and random access | covered | `ondemand::value::elements`, index access | Unindexed random access used for both; Reflect has no `index()` equivalent. |
| `lazy_benchmark` parse-only | adapted | `ondemand::parse` root count vs `glz::validate_json` + `lazy_json` | Both validate the full document, following the fairness rule in `COMPARISON.md`. |
| `lazy_benchmark` indexed access | N/A | none | Reflect exposes no persistent `index()` view. |
| `lazy_benchmark` `raw_json()`/`read_into` split | N/A | none | Reflect has no lazy raw-span/`read_into` split; typed extraction is covered by other benchmarks. |
| `skip_ws_benchmark` fixed/alternating/realistic/contiguous | covered (subset) | `reflect::simd::skip_whitespace` | Glaze uses its public `glz::skip_matching_ws` + `glz::skip_ws` current-library path; Reflect uses the AVX2 dispatcher. |
| `utf8_benchmark` whole-buffer WebSocket payloads | covered | `reflect::json::is_valid` | Reflect validates UTF-8 as part of full JSON validation; Glaze `glz::validate_utf8` validates raw bytes only. Not a pure raw-UTF-8 comparison. |
| `utf8_benchmark` fragmented streaming validator | N/A | none | Reflect exposes no standalone streaming UTF-8 validator API. |
| `string_write_benchmark` ASCII/escaped/UTF-8/high-byte/control cases | covered (subset) | `reflect::json::stringify(std::string)` | Glaze rows use `escape_control_characters = true` so both writers emit valid JSON for control bytes; Reflect always escapes controls. |
| `float_write_benchmark` float/double 100k | covered | `reflect::json::stringify_to` | Reflect formats `float` with binary32 shortest formatting and `double` with binary64 shortest formatting; both outputs are verified to parse back to the input value. |
| `simple_float_benchmark` float/double scalar parsing | adapted | `reflect::json::parse<T>` vs `glz::read_json` | Measures JSON scalar parsing, not Glaze's internal `from_chars` (Reflect has no public standalone `from_chars`). Inputs are the Glaze `to_chars` strings. |
| `ordered_map_benchmark` | N/A | none | Reflect has no public ordered map container or hash-index API. |
| `binary_search_benchmark` | N/A | none | Reflect has no hash-index/branchless lower-bound container API. |
| BEVE document parse/stringify/roundtrip | covered | `reflect::beve::parser::parse`, `reflect::beve::serializer::stringify` | `beve_parse_medium`, `beve_stringify_medium`, and `beve_roundtrip_medium` use identical Glaze-produced BEVE bytes with equal semantic and byte-output checksums. |
| `beve_variant_depth`, IP validation, HTTP benchmarks | N/A | none | Reflect provides an experimental BEVE document frontend without variant-depth benchmark coverage; validation and networking functionality is not provided. |

The BEVE rows (`beve_parse_medium`, `beve_stringify_medium`,
`beve_roundtrip_medium`) run on Glaze-produced BEVE bytes (345 bytes) for the
medium generic payload; both libraries report identical semantic checksums for
parse and identical byte-output checksums for stringify and roundtrip. The
result tables below record the pre-BEVE run. The BEVE rows were smoke-verified
separately with the same harness using GCC 16.0.1, `-fno-builtin-memcpy -O3
-DNDEBUG -march=native`, AVX2, CPU 0 pinning, 1 warmup, 3 iterations, and 1
round (`RESULT: all checks passed`, all rows stable and verified):

| Benchmark | Bytes | Glaze MiB/s | Reflect MiB/s | Glaze ns/op | Reflect ns/op | Checksum (both) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `beve_parse_medium` | 345 | 61.87 | 25.42 | 5318.0 | 12943.0 | 9709710481105507069 |
| `beve_stringify_medium` | 345 | 223.82 | 88.90 | 1470.0 | 3701.0 | 1479826098308600447 |
| `beve_roundtrip_medium` | 345 | 55.70 | 24.38 | 5907.0 | 13494.0 | 1479826098308600447 |

These smoke numbers are single-round evidence that the paired rows, checksum
equality, and byte-output verification work; they are not part of the recorded
20-iteration/3-round result tables below.

## Methodology

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, Linux 6.8.0-1073-azure
  x86_64, AVX2 native (no AVX-512).
- Compilers: GCC 16.0.1 20260315 (experimental) and Clang 23.1.8.
- Build type: Release. Flags for every unit:
  `-O3 -DNDEBUG -march=native`. GCC builds additionally pass
  `-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy` to avoid a GCC 16 snapshot ICE;
  Clang builds do not.
- Glaze headers: pinned v9.1.0 checkout at
  `/tmp/bench-deps-pinned/glaze/include`, included as SYSTEM headers without
  `-Werror`; Reflect builds with `REFLECT_WARNINGS_AS_ERRORS=ON`.
- Reflect ISA was forced to AVX2 with
  `reflect::simd::set_isa_override(reflect::simd::isa::avx2)` before timing;
  both runs report `Reflect ISA: avx2`.
- Timing: each measured call wraps one complete operation in
  `std::chrono::steady_clock` (wall) and `CLOCK_THREAD_CPUTIME_ID` (thread CPU).
  Warmup: 5 calls; measured iterations: 20; rounds: 3; total 60 measured samples
  per library per row. The reported value is the median. Process/thread
  affinity is pinned to the current CPU with `sched_setaffinity` when
  available (GCC run: CPU 3, Clang run: CPU 2); otherwise the header reports
  `unavailable`.
- Results are consumed through a returned checksum XORed into a volatile sink.
  Every row is checked for stable checksums and semantic output equality or
  roundtrip verification. The harness exits non-zero on any failure.
- `Bytes` is the input payload size for parsing, traversal, string writing,
  scalar parsing, and whitespace skipping (the full skip buffer), and the
  validated payload bytes times repetitions for `utf8`. For float
  writing, `Bytes` is the total produced output size for that library; binary32
  shortest formatting leaves Reflect at 1,253,681 bytes for
  `float_write_100k` versus Glaze's 1,219,416 bytes.
- `MiB/s` is computed from wall-clock median ns/op and `Bytes`; `ns/op` is the
  median wall time of one full benchmark operation (for example 100,000 number
  conversions for the float rows).

## Reproduce

```bash
# GCC 16
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake -S . -B /tmp/reflect-build/glaze-bench-gcc -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned && \
  nice -n 10 cmake --build /tmp/reflect-build/glaze-bench-gcc \
  --target reflect_bench_glaze_suite --parallel 3'
flock /tmp/reflect-build.lock bash -c 'nice -n 10 \
  /tmp/reflect-build/glaze-bench-gcc/benchmarks/reflect_bench_glaze_suite \
  --iterations 20 --warmup 5 --rounds 3'

# Clang 23
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake -S . -B /tmp/reflect-build/glaze-bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-23 \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned && \
  nice -n 10 cmake --build /tmp/reflect-build/glaze-bench-clang \
  --target reflect_bench_glaze_suite --parallel 3'
flock /tmp/reflect-build.lock bash -c 'nice -n 10 \
  /tmp/reflect-build/glaze-bench-clang/benchmarks/reflect_bench_glaze_suite \
  --iterations 20 --warmup 5 --rounds 3'
```

## Checksum and verification results

The recorded run below passed all 43 benchmark rows on both compilers: every
row reported stable checksums across warmup and measured calls and
`Verified = yes`. Checksums were identical between Glaze and Reflect for 41 of
43 rows.

The two exceptions are `float_write_100k` and `double_write_100k`: their
checksum is the total output byte count. The recorded run used the earlier
serializer that promoted `float` to `double`, producing 1,992,727 bytes versus
Glaze's 1,219,416 bytes for `float_write_100k`, and `std::to_chars` produced
slightly different output sizes for `double_write_100k` (2,242,861 versus
2,196,394 bytes). Current Reflect emits binary32 shortest formatting for
`float` (1,253,681 bytes on the same corpus) and preserves every `double`
output byte from `std::to_chars` (2,242,861 bytes). Both libraries' outputs were
verified by parsing every generated number back with `std::from_chars` and
confirming it equals the original input value (floats compared as `float`,
doubles as `double`).

## Results (median wall throughput, MiB/s)

GCC 16.0.1 (`-fno-builtin-memcpy -O3 -DNDEBUG -march=native`) and Clang 23.1.8
(`-O3 -DNDEBUG -march=native`), 5 warmup, 20 iterations, 3 rounds, AVX2.

| Benchmark | Category | Bytes | GCC Glaze | GCC Reflect | Clang Glaze | Clang Reflect |
| --- | --- | ---: | ---: | ---: | ---: | ---: |

| generic_dom_parse_small | generic | 170 | 256.93 | 299.68 | 246.95 | 283.93 |
| generic_dom_parse_medium | generic | 523 | 257.90 | 409.67 | 242.83 | 404.52 |
| generic_dom_parse_large | generic | 8832 | 195.47 | 663.01 | 184.27 | 628.81 |
| generic_dom_write_small | generic | 170 | 505.06 | 359.48 | 538.62 | 600.46 |
| generic_dom_write_medium | generic | 523 | 578.62 | 701.51 | 614.25 | 858.47 |
| generic_key_lookup_small | generic | 170 | 3242.49 | 2026.56 | 2026.56 | 1473.86 |
| generic_roundtrip_medium | generic | 523 | 177.82 | 256.57 | 177.18 | 275.11 |
| ondemand_field_small | lazy | 61 | 727.18 | 165.74 | 727.18 | 152.69 |
| ondemand_field_nested | lazy | 278 | 1472.90 | 448.60 | 1325.61 | 426.93 |
| ondemand_multiple_fields_small | lazy | 61 | 290.15 | 128.99 | 306.18 | 120.94 |
| ondemand_array_iter_sum | lazy | 349 | 582.89 | 291.45 | 602.96 | 246.00 |
| ondemand_large_iter_sum | lazy | 92083 | 754.20 | 589.70 | 837.26 | 489.40 |
| ondemand_large_random10 | lazy | 92083 | 272.11 | 735.32 | 281.15 | 650.20 |
| ondemand_validate_parse_large | lazy | 92083 | 435.00 | 791.31 | 485.12 | 716.27 |
| ondemand_large_pretty_iter_sum | lazy | 110096 | 904.11 | 674.21 | 942.36 | 570.70 |
| skip_ws_indent_8sp | skip_ws | 5000000 | 2718.85 | 1450.72 | 2818.22 | 1193.17 |
| skip_ws_indent_4sp | skip_ws | 3000000 | 2043.71 | 871.03 | 1552.95 | 715.07 |
| skip_ws_alternating_2_4sp | skip_ws | 2500000 | 1518.23 | 726.05 | 1326.63 | 596.84 |
| skip_ws_realistic_80_10_10 | skip_ws | 3000000 | 1937.02 | 871.17 | 1500.57 | 716.19 |
| skip_ws_contiguous_4096 | skip_ws | 4097 | 2866.62 | 39072.04 | 1523.28 | 42936.30 |
| utf8_ws_subscribe_124b | utf8 | 31744 | 6442.53 | 664.19 | 6456.96 | 652.28 |
| utf8_ws_subscribe_ack_126b | utf8 | 32256 | 5632.98 | 624.07 | 5771.43 | 604.30 |
| utf8_ws_chat_512b | utf8 | 32768 | 19494.70 | 878.02 | 20122.34 | 810.91 |
| utf8_ws_presence_1k | utf8 | 16384 | 57870.37 | 2688.87 | 57656.83 | 2561.06 |
| utf8_ws_edit_4k | utf8 | 4096 | 12560.29 | 1010.15 | 12560.29 | 941.72 |
| utf8_ws_telemetry_16k | utf8 | 16384 | 77736.32 | 1019.98 | 70701.36 | 1016.00 |
| utf8_ws_state_64k | utf8 | 65537 | 76127.84 | 4048.25 | 71675.41 | 4085.56 |
| utf8_ws_history_256k | utf8 | 262144 | 14226.37 | 931.03 | 13315.58 | 596.62 |
| string_write_ascii_64 | string_write | 64 | 871.93 | 217.98 | 865.75 | 762.94 |
| string_write_ascii_1024 | string_write | 1024 | 6510.42 | 2073.38 | 6510.42 | 5744.49 |
| string_write_ascii_16384 | string_write | 16384 | 25762.57 | 1839.32 | 24001.54 | 2359.56 |
| string_write_escaped_64 | string_write | 64 | 504.42 | 169.07 | 504.42 | 379.10 |
| string_write_escaped_1024 | string_write | 1024 | 840.42 | 641.21 | 855.13 | 836.81 |
| string_write_escaped_16384 | string_write | 16384 | 933.90 | 345.00 | 938.10 | 360.85 |
| string_write_utf8_4096 | string_write | 4099 | 14977.44 | 3680.90 | 15574.15 | 8479.63 |
| string_write_high_bytes_4096 | string_write | 4096 | 16208.51 | 3643.89 | 15625.00 | 8473.43 |
| string_write_controls_512 | string_write | 512 | 133.16 | 110.51 | 144.16 | 174.70 |
| string_write_boundary_0x1f_1024 | string_write | 1024 | 819.26 | 563.51 | 902.55 | 855.13 |
| string_write_alt_0x1f_0x20_1024 | string_write | 1024 | 259.24 | 190.40 | 290.51 | 276.96 |
| float_write_100k | float_write | 1219416 | 547.40 | 70.04 | 496.08 | 245.84 |
| double_write_100k | float_write | 2196394 | 899.87 | 80.31 | 597.79 | 316.95 |
| float_parse_scalar_json_100k | simple_float | 1219416 | 310.32 | 255.79 | 320.36 | 270.50 |
| double_parse_scalar_json_100k | simple_float | 2196394 | 491.03 | 69.87 | 518.35 | 68.16 |

## Results (median wall latency, ns/op)

| Benchmark | GCC Glaze ns/op | GCC Reflect ns/op | Clang Glaze ns/op | Clang Reflect ns/op |
| --- | ---: | ---: | ---: | ---: |
| generic_dom_parse_small | 631.0 | 541.0 | 656.5 | 571.0 |
| generic_dom_parse_medium | 1934.0 | 1217.5 | 2054.0 | 1233.0 |
| generic_dom_parse_large | 43090.0 | 12704.0 | 45710.5 | 13395.0 |
| generic_dom_write_small | 321.0 | 451.0 | 301.0 | 270.0 |
| generic_dom_write_medium | 862.0 | 711.0 | 812.0 | 581.0 |
| generic_key_lookup_small | 50.0 | 80.0 | 80.0 | 110.0 |
| generic_roundtrip_medium | 2805.0 | 1944.0 | 2815.0 | 1813.0 |
| ondemand_field_small | 80.0 | 351.0 | 80.0 | 381.0 |
| ondemand_field_nested | 180.0 | 591.0 | 200.0 | 621.0 |
| ondemand_multiple_fields_small | 200.5 | 451.0 | 190.0 | 481.0 |
| ondemand_array_iter_sum | 571.0 | 1142.0 | 552.0 | 1353.0 |
| ondemand_large_iter_sum | 116437.0 | 148917.5 | 104886.0 | 179439.0 |
| ondemand_large_random10 | 322731.5 | 119427.0 | 312352.0 | 135062.0 |
| ondemand_validate_parse_large | 201876.5 | 110976.5 | 181023.0 | 122603.0 |
| ondemand_large_pretty_iter_sum | 116132.0 | 155730.5 | 111418.0 | 183977.5 |
| skip_ws_indent_8sp | 1753820.0 | 3286898.5 | 1691980.0 | 3996391.5 |
| skip_ws_indent_4sp | 1399915.0 | 3284654.5 | 1842315.0 | 4001019.5 |
| skip_ws_alternating_2_4sp | 1570373.5 | 3283757.5 | 1797171.0 | 3994688.5 |
| skip_ws_realistic_80_10_10 | 1477024.0 | 3284108.0 | 1906625.0 | 3994803.0 |
| skip_ws_contiguous_4096 | 1363.0 | 100.0 | 2565.0 | 91.0 |
| utf8_ws_subscribe_124b | 4699.0 | 45579.5 | 4688.5 | 46412.0 |
| utf8_ws_subscribe_ack_126b | 5461.0 | 49292.0 | 5330.0 | 50905.0 |
| utf8_ws_chat_512b | 1603.0 | 35591.5 | 1553.0 | 38537.0 |
| utf8_ws_presence_1k | 270.0 | 5811.0 | 271.0 | 6101.0 |
| utf8_ws_edit_4k | 311.0 | 3867.0 | 311.0 | 4148.0 |
| utf8_ws_telemetry_16k | 201.0 | 15319.0 | 221.0 | 15379.0 |
| utf8_ws_state_64k | 821.0 | 15439.0 | 872.0 | 15298.0 |
| utf8_ws_history_256k | 17573.0 | 268520.5 | 18775.0 | 419026.5 |
| string_write_ascii_64 | 70.0 | 280.0 | 70.5 | 80.0 |
| string_write_ascii_1024 | 150.0 | 471.0 | 150.0 | 170.0 |
| string_write_ascii_16384 | 606.5 | 8495.0 | 651.0 | 6622.0 |
| string_write_escaped_64 | 121.0 | 361.0 | 121.0 | 161.0 |
| string_write_escaped_1024 | 1162.0 | 1523.0 | 1142.0 | 1167.0 |
| string_write_escaped_16384 | 16731.0 | 45290.0 | 16656.0 | 43301.0 |
| string_write_utf8_4096 | 261.0 | 1062.0 | 251.0 | 461.0 |
| string_write_high_bytes_4096 | 241.0 | 1072.0 | 250.0 | 461.0 |
| string_write_controls_512 | 3667.0 | 4418.5 | 3387.0 | 2795.0 |
| string_write_boundary_0x1f_1024 | 1192.0 | 1733.0 | 1082.0 | 1142.0 |
| string_write_alt_0x1f_0x20_1024 | 3767.0 | 5129.0 | 3361.5 | 3526.0 |
| float_write_100k | 2124461.5 | 27132188.5 | 2344246.0 | 7730353.5 |
| double_write_100k | 2327730.0 | 26634891.0 | 3503957.5 | 6748587.5 |
| float_parse_scalar_json_100k | 3747457.0 | 4546442.0 | 3630028.0 | 4299221.5 |
| double_parse_scalar_json_100k | 4265813.5 | 29977323.0 | 4040969.5 | 30732456.0 |

## Caveats and API differences

- Reflect's on-demand `parse` validates the complete input and builds a compact
  structural tape, while Glaze `glz::lazy_json` initially binds a view and scans
  on demand. Field-access and iteration rows compare those real APIs; the
  adapted parse row adds `glz::validate_json` to Glaze so both validate the full
  input.
- Reflect has no public standalone raw-buffer UTF-8 validator. The `utf8` rows
  run Reflect's full JSON validation (`reflect::json::is_valid`), which checks
  JSON syntax and strings including UTF-8, against Glaze's raw
  `glz::validate_utf8`. The Reflect cost therefore includes JSON structural
  validation and is not a pure UTF-8 speed comparison.
- Glaze's default string writer leaves some control bytes unescaped (invalid
  JSON). To compare valid JSON serialization semantics, the Glaze string rows
  use `glz::opts{.escape_control_characters = true}` through a small derived
  options type; Reflect always escapes control characters. The upstream default
  would be faster on the control-heavy inputs but does not produce valid JSON
  for all of them.
- Reflect formats `float` with its own binary32 shortest formatting and `double`
  with binary64 shortest formatting; Glaze uses its `zmij` formatter. The
  `float_write_100k` row therefore measures different output volumes and
  number-magnitude precision semantics while both round-trip to the original
  `float`.
- Reflect's number serializer uses its own shortest round-trip formatter;
  Glaze uses its `zmij` formatter. The recorded run below predates the Reflect
  formatter and used `std::to_chars` on GCC/Clang libstdc++.
- The scalar parsing rows compare `glz::read_json` with `reflect::json::parse<T>`
  rather than Glaze's internal `from_chars`, because Reflect does not expose a
  standalone `from_chars` entry point. They still consume the exact Glaze
  `to_chars` textual inputs.
- Whitespace skipping compares Reflect's AVX2 `skip_whitespace` dispatcher with
  Glaze's current scalar `skip_matching_ws` + `skip_ws` library path. The
  upstream benchmark also benchmarks an alternative scalar-only path; this
  suite reports the head-to-head library path only.
- No LTO is enabled for either library. External Glaze headers are included as
  SYSTEM headers and are not compiled with `-Werror`.
