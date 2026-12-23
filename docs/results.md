# Results

All numbers are experimental and hardware/compiler dependent. This page
records the measurements for the 2026-12-20 update, the methodology used, and
the later 2026-12-22 baseline recorded in `TODO.md`. No new measurements were
taken for this documentation update.

## Fair comparison: Reflect vs Glaze vs simdjson

Full methodology and all 27 table rows are in
[benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md).

Environment:

- Intel i5-6500T (4 cores, 2.5 GHz), Linux 7.3.0-15-generic x86_64
- GCC 16.2.0
- Same flags for every unit: `-O3 -DNDEBUG -std=c++26 -march=native`
- Release build, no LTO
- Payload generators: `records`, `strings`, `numbers`, `nested`; target
  262,144 bytes
- Warmup 5, measured iterations 100, median of `std::chrono::steady_clock`
- Checksum scheme FNV-1a over all keys, values, and bytes; checksums were
  verified identical across all three libraries for every payload/mode

`records` payload summary (median):

| Operation | Reflect | Glaze v9.1.0 | simdjson v5.5.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 140.8 MiB/s | 181.8 MiB/s | 767.1 MiB/s |
| DOM parse + full checksum | 115.2 MiB/s | 129.8 MiB/s | 325.9 MiB/s |
| Typed `vector<record>` parse + checksum | 81.9 MiB/s | 435.6 MiB/s | 501.1 MiB/s |

Other payloads (`dom_parse` MiB/s, Reflect / Glaze generic / simdjson):

| Payload | Reflect | Glaze generic | simdjson |
| --- | ---: | ---: | ---: |
| `strings` | 231.0 | 253.6 | 1353.6 |
| `numbers` | 133.3 | 219.2 | 467.3 |
| `nested` | 126.8 | 119.0 | 645.0 |

Interpretation: Reflect is currently behind both mature libraries, most
clearly in typed extraction (~5.3x slower than Glaze, ~6.1x slower than
simdjson on `records`). DOM parse is ~1.3x slower than Glaze generic and
~5.4x slower than simdjson. The DOM-plus-checksum gap is smaller because the
checksum traversal is shared work.

Main optimization targets identified by the comparison:

1. Per-token scalar state-machine work in the SIMD scanner/tape builder.
2. Linear field lookup and per-record allocations in on-demand typed parsing.
3. Integration of the SIMD scanner/tape with the optimized DOM parser instead
   of a separate recursive pass.
4. Faster number parsing and string handling in hot loops.

Reproduce with:

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

## Internal ISA and mode numbers

Earlier internal benchmark run on the same class of host (GCC 16.2 Release,
262,150-byte `records` payload, median of 20 runs, without pinned third-party
libraries):

| Benchmark | ISA | Throughput |
| --- | --- | --- |
| DOM parse | SWAR | 85.5 MiB/s |
| DOM parse | SSE2 | 123.5 MiB/s |
| DOM parse | SSE4.2 | 127.8 MiB/s |
| DOM parse | AVX2 | 134.6 MiB/s |
| DOM parse | auto (AVX2) | 136.9 MiB/s |
| On-demand parse (index) | SWAR | 111.1 MiB/s |
| On-demand parse (index) | AVX2 | 149.1 MiB/s |
| On-demand field traversal | AVX2 | 96.0 MiB/s |
| Typed `parse<T>` | AVX2 | 105.0 MiB/s |
| SIMD classify kernel | AVX2 | 2730 MiB/s |

AVX-512 was verified functionally under Intel SDE 10.17 (`sde64 -spr --`);
NEON was verified on AArch64 under `qemu-aarch64` and is benchmarked natively
on the ARM64 GitHub Actions runner. Emulated throughput
is dominated by emulator overhead and is not a native performance claim.

## Later baseline (2026-12-22, recorded in TODO.md)

Measured on AMD EPYC 7763 with GCC 16 Release (`reflect_bench_against_libs
--iterations 10 --bytes 262144`, `-O3 -DNDEBUG -march=native
-fno-builtin-memcpy`, checksums identical), MiB/s:

| Mode / payload | Reflect | simdjson v5.5.0 | Glaze v9.1.0 |
| --- | ---: | ---: | ---: |
| dom_parse records | 546.19 | 562.94 | 105.22 |
| dom_parse_checksum records | 256.60 | 373.42 | 93.30 |
| dom_parse strings | 480.28 | 1289.91 | 208.15 |
| dom_parse numbers | 638.94 | 572.28 | 330.45 |
| dom_parse nested | 273.14 | 493.83 | 89.98 |
| dom_parse_checksum strings | 267.18 | 464.03 | 172.27 |
| dom_parse_checksum nested | 134.06 | 237.94 | 65.56 |
| dom_stringify records | 205.80 | - | 238.31 |
| dom_stringify_to records | 210.15 | - | 238.93 |
| typed DOM typed_records | 662.09 | 330.16 (ondemand) | 313.35 |
| ondemand typed typed_records | 623.94 | 330.16 | 313.35 |
| typed_stringify records | 176.10 | - | 454.02 |
| typed_stringify_to records | 137.83 | - | 460.48 |

Internal on-demand baseline (same host, `reflect_bench_ondemand`, 10
iterations, 262144 bytes): `ondemand_parse` records 333.26 MiB/s,
`ondemand_traverse` records 250.94 MiB/s. SIMD AVX2 kernels
(`reflect_bench_simd`, 64 KiB, 20 iterations): classify 7527.95 MiB/s,
scan_plain 32492.85 MiB/s, skip_whitespace 42720.44 MiB/s,
parse_u64_digits 3814.58 MiB/s.

## Test and CI facts

- CMake configure registered 1231 focused tests at the time of this
  documentation update (verified on 2026-12-23); full-suite pass status on each
  toolchain is tracked by CI and `TODO.md`.
- The style check reported 2.21x test/library LOC (41520 / 18775 code lines)
  at the time of this update; it enforces at least 2.0x.
- CI covers GCC 16 and Clang 23 in Debug and Release, GCC/Clang ASan+UBSan,
  ARM64 NEON tests on native runners, and conformance/style/selector self-tests.
- Four Clang libFuzzer targets run in the `Fuzz` workflow for 60 minutes on all
  runner cores with ASan+UBSan; the `Sanitizer stress` workflow runs two
  60-minute full-suite ASan+UBSan loops (GCC 16 and Clang 23).
- AVX-512 SIMD tests are verified under Intel SDE (`-spr`) as recorded in
  `TODO.md`.
- Benchmark matrix covers native x86 forced ISAs, SDE AVX-512, QEMU x86 CPU
  models, and native ARM64 NEON.
