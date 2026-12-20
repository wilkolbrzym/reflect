# Results

All numbers are experimental and hardware/compiler dependent. This page
records the measurements for the 2026-12-20 update and the methodology used.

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
NEON was verified on AArch64 under `qemu-aarch64` (all 621 tests) and is
benchmarked natively on the ARM64 GitHub Actions runner. Emulated throughput
is dominated by emulator overhead and is not a native performance claim.

## Test and CI facts

- 621 named tests pass on GCC 16, Clang 23, and AArch64 GCC 16 under
  `qemu-aarch64`.
- Test LOC is 2.01x library LOC (9413 / 4682 code lines); the style check
  enforces at least 2.0x.
- AVX-512 SIMD tests pass under Intel SDE (`-spr`).
- Benchmark matrix covers native x86 forced ISAs, SDE AVX-512, QEMU x86 CPU
  models, native ARM64 NEON, and experimental cross-compiled QEMU NEON.
