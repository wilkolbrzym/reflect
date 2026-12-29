# Results

All numbers are experimental and hardware/compiler dependent. This page
records the latest documented fair comparison, earlier measurement snapshots,
and verified test and CI facts. The authoritative full result table lives in
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md).

## Latest fair comparison (2026-12-23)

Full AVX2 benchmark run on `main` (`111d4fc`): AMD EPYC 7763 (Zen 3, 4 vCPU,
16 GB RAM), GCC 16.0.1 and Clang 23.1.8, Release
`-O3 -DNDEBUG -march=native`, pinned CPU, 10 iterations x 3 rounds.
Reflect, simdjson `v5.5.0`, Glaze `v9.1.0`, yyjson `0.13.0`, nlohmann/json
`v3.12.0`, RapidJSON `v1.1.0`, and Jsonifier `v1.0.2` were compared on all 18
deterministic payloads; 653 standard, 333 hard, and 100 large-tier rows per
compiler were checksum-stable and identical across compilers and libraries.

`records` summary (median wall MiB/s, GCC 16 / Clang 23):

| Operation | Reflect | simdjson | Glaze | yyjson | nlohmann | RapidJSON | Jsonifier |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| DOM parse | 572.3 / 558.3 | 798.8 / 943.2 | 126.0 / 119.3 | 897.1 / 1122.6 | 75.4 / 71.6 | 297.1 / 225.9 | n/a |
| DOM parse + checksum | 279.7 / 203.4 | 351.2 / 352.5 | 149.7 / 139.3 | 315.8 / 325.6 | 64.1 / 60.2 | 200.6 / 171.5 | n/a |
| DOM stringify | 350.9 / 250.1 | n/a | 244.9 / 247.1 | 460.2 / 427.7 | 178.3 / 156.1 | 232.7 / 227.0 | n/a |
| Typed records (DOM / on-demand) | 608.0 / 515.2, 609.6 / 525.1 | 525.4 / 541.3 | 576.0 / 519.1 | n/a | n/a | n/a | 456.6 / 512.8 |
| Typed stringify | 457.6 / 549.2 | n/a | 454.5 / 378.3 | n/a | n/a | n/a | 518.2 / 466.1 |
| On-demand parse | 729.1 / 657.0 | 1401.8 / 1925.8 | 395.6 / 440.8 | n/a | n/a | n/a | n/a |
| On-demand traverse | 227.7 / 219.9 | 315.1 / 329.7 | 168.2 / 194.0 | n/a | n/a | n/a | n/a |
| On-demand key lookup | 301.5 / 287.6 | 597.7 / 720.5 | 233.4 / 275.2 | n/a | n/a | n/a | n/a |

Large-file 256 MiB `records` DOM parse (GCC / Clang MiB/s): Reflect 279.8 /
214.3, simdjson 818.5 / 774.2, yyjson 302.7 / 347.4, RapidJSON 297.5 / 233.1,
Glaze 129.0 / 121.0, nlohmann 72.4 / 69.9. Peak RSS across the suite was
3.7 GiB with no OOM.

Glaze `v9.1.0` benchmark-suite comparison (43 rows, GCC / Clang MiB/s):
generic DOM parse large 665.7 / 639.8 vs 202.1 / 185.7; lazy large random
access 714.4 / 651.0 vs 271.5 / 308.2; contiguous whitespace 39.1 / 42.9 GiB/s
vs 2.8 / 2.8. Glaze leads indented whitespace, string/float writing, and
scalar double parsing; full tables are in
[benchmarks/GLAZE_SUITE.md](../benchmarks/GLAZE_SUITE.md). Clean and workload
numbers (GCC / Clang MiB/s): minify 184.9 / 201.4, pretty 163.1 / 173.4,
canonical 94.2 / 94.7, validate 721.1 / 658.2, stream 178.5 / 151.4, patch
apply 67.9 / 65.4.

Full results and methodology live in
[benchmarks/EXTERNAL.md](../benchmarks/EXTERNAL.md),
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md), and
[benchmarks/GLAZE_SUITE.md](../benchmarks/GLAZE_SUITE.md). Reproduce with the
commands in [benchmarks/README.md](../benchmarks/README.md) or:

```bash
bash scripts/ci/run_external_compare.sh --isa avx2 --tier standard \
  --payload all --iterations 10 --warmup 5 --rounds 3 --json
```

## Historical snapshots

Earlier documentation recorded a 2026-12-20 fair comparison on an Intel
i5-6500T (GCC 16.2, 100 iterations, 262,144-byte target payload) with
`dom_parse` records at 140.8 MiB/s for Reflect, 181.8 MiB/s for Glaze, and
767.1 MiB/s for simdjson; those numbers were superseded by the snapshot above.
A later internal ISA/mode run on that host (median of 20) reported DOM parse at
85.5 MiB/s (SWAR), 123.5 (SSE2), 127.8 (SSE4.2), 134.6 (AVX2), and 136.9
MiB/s (auto AVX2), on-demand parse/index at 111.1 (SWAR) and 149.1 (AVX2),
on-demand field traversal at 96.0 (AVX2), typed `parse<T>` at 105.0 (AVX2),
and SIMD classify at 2730 MiB/s (AVX2).

A 2026-12-22 baseline on AMD EPYC 7763 with GCC 16 Release
(`reflect_bench_against_libs --iterations 10 --bytes 262144`, identical
checksums) recorded `dom_parse` records at 546.19 MiB/s for Reflect, 562.94
for simdjson, and 105.22 for Glaze; those measurements are also superseded by
the latest snapshot above.

AVX-512 results are not part of the default measurements: the kernels are
developer-mode only and never auto-dispatched. Emulated SDE/QEMU throughput is
useful for functional and relative ISA checks, not as a native performance
claim.

## Test and CI facts

Verified on 2026-12-29 in the current tree:

- CMake configure registers 1626 focused Reflect tests with CTest. The suite
  contains 1626 `// @test` markers, grouped by domain under `tests/<domain>/`
  and registered with CTest by `tests/CMakeLists.txt`.
- `scripts/ci/style_check.py` reports 2.19x test/library LOC (79,852 test LOC /
  36,391 library LOC) and enforces at least 2.0x.
- CI covers GCC 16 and Clang 23 Debug/Release builds with warnings as errors,
  GCC 16 and Clang 23 ASan+UBSan selected tests, Clang 23 ThreadSanitizer
  coverage for the on-demand cache regression tests, native ARM64 NEON tests,
  and conformance/style/selector self-tests.
- Four Clang libFuzzer targets in `tests/fuzz/` are built with
  `REFLECT_BUILD_FUZZERS=ON`; the `Fuzz` workflow uses the manifest-validated
  adaptive `budget_fuzz` for label-triggered runs and keeps a 60-minute manual
  default. The dispatch-only `Sanitizer stress` workflow validates
  `budget_stress` from the full-suite plan, defaults to 60 minutes, and allows
  up to 120 minutes for full-suite ASan+UBSan loops for GCC 16 and Clang 23.
- The benchmark matrix covers native x86 GCC 16 and Clang 23, Intel SDE
  AVX-512, QEMU x86 CPU models (`qemu64`, `max`, `Skylake-Server`, `Nehalem`),
  and native ARM64 NEON.
- AVX-512 is developer-mode only: automatic dispatch selects AVX2/SSE/SWAR
  (or NEON on AArch64), and AVX-512 requires CPU support, the
  `REFLECT_ENABLE_AVX512=1` gate, and an explicit override. The
  `simd.avx512.*` tests cover both the default-off gate and differential
  behavior when opt-in is enabled.
