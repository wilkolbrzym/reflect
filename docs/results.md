# Results

All numbers are experimental and hardware/compiler dependent. This page
records the latest documented fair comparison, earlier measurement snapshots,
and verified test and CI facts. The authoritative full result table lives in
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md).

## Latest fair comparison (2026-12-23)

The latest published snapshot is in
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md), with 90 result rows
covering `records`, `strings`, `numbers`, and `nested` payloads across all
listed operations.

Environment and methodology:

- AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, Linux 6.8.0-1073-azure x86_64
- GCC 16.0.1 20260315 (experimental), Release, warnings as errors for Reflect,
  no LTO
- Same flags for every unit: `-O3 -DNDEBUG -std=c++26 -march=native`, plus
  `-fno-builtin-memcpy` for the GCC 16 snapshot workaround
- Pinned Glaze `v9.1.0` and simdjson `v5.5.0`
- Deterministic payloads targeting 262,144 bytes; warmup 5, measured
  iterations 10
- Checksums were verified stable and identical across all three libraries for
  every payload and mode

`records` summary (median MiB/s):

| Operation | Reflect | simdjson v5.5.0 | Glaze v9.1.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 502.97 | 556.66 | 75.61 |
| DOM parse + checksum | 281.68 | 348.30 | 96.91 |
| On-demand parse/index | 604.29 | 1419.45 | 421.36 |
| On-demand traverse | 212.16 | 316.49 | 162.87 |
| On-demand index `[0..2]` | 595.71 | 1895.26 | 914.68 |
| On-demand key lookup | 214.22 | 600.70 | 207.16 |
| Typed `vector<record>` parse (DOM) | 704.29 | 518.23 | 570.60 |
| Typed `vector<record>` parse (on-demand) | 710.40 | 518.23 | 570.60 |
| DOM stringify | 184.01 | n/a | 238.62 |
| Typed stringify | 270.36 | n/a | 461.87 |

Generic DOM parse on the other payloads (median MiB/s):

| Payload | Reflect | simdjson v5.5.0 | Glaze v9.1.0 |
| --- | ---: | ---: | ---: |
| `strings` | 693.28 | 1356.34 | 287.67 |
| `numbers` | 567.77 | 589.39 | 295.20 |
| `nested` | 462.99 | 684.21 | 150.55 |

Reflect DOM parsing is ahead of Glaze generic DOM on every generic parse and
checksum row, is close to simdjson on `numbers`, and remains behind simdjson on
`strings`/`nested` parsing and on-demand indexing/traversal. On-demand typed
extraction leads both libraries on `records`; DOM stringify and typed stringify
remain slower than Glaze. Full per-mode observations and fairness notes are in
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md).

Reproduce with:

```bash
COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  bash scripts/ci/run_external_compare.sh --iterations 10 --bytes 262144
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

Verified on 2026-12-23 in the current tree:

- The suite contains 1231 `// @test` markers, grouped by domain under
  `tests/<domain>/` and registered with CTest by `tests/CMakeLists.txt`.
- `scripts/ci/style_check.py` reports 2.21x test/library LOC (41,520 test LOC /
  18,775 library LOC) and enforces at least 2.0x.
- CI covers GCC 16 and Clang 23 Debug/Release builds with warnings as errors,
  GCC 16 and Clang 23 ASan+UBSan selected tests, native ARM64 NEON tests, and
  conformance/style/selector self-tests.
- Four Clang libFuzzer targets in `tests/fuzz/` are built with
  `REFLECT_BUILD_FUZZERS=ON`; the `Fuzz` workflow runs each for 60 minutes by
  default on all runner cores with ASan+UBSan. The `Sanitizer stress` workflow
  runs 60-minute full-suite ASan+UBSan loops for GCC 16 and Clang 23.
- The benchmark matrix covers native x86 GCC 16 and Clang 23, Intel SDE
  AVX-512, QEMU x86 CPU models (`qemu64`, `max`, `Skylake-Server`, `Nehalem`),
  and native ARM64 NEON.
- AVX-512 is developer-mode only: automatic dispatch selects AVX2/SSE/SWAR
  (or NEON on AArch64), and AVX-512 requires CPU support, the
  `REFLECT_ENABLE_AVX512=1` gate, and an explicit override. The
  `simd.avx512.*` tests cover both the default-off gate and differential
  behavior when opt-in is enabled.
