# Results

All numbers are experimental and hardware/compiler dependent. This page
records the measurements for the 2026-12-21 update and the methodology used.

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

`records` payload summary (median, 2026-12-21 run; 262,144 bytes, 50 measured
iterations, checksums verified identical):

| Operation | Reflect | Glaze v9.1.0 | simdjson v5.5.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 172.96 MiB/s | 102.59 MiB/s | 792.01 MiB/s |
| DOM parse + full checksum | 118.68 MiB/s | 83.03 MiB/s | 314.39 MiB/s |
| Typed `vector<record>` parse + checksum | 251.30 MiB/s (on-demand), 235.40 MiB/s (DOM) | 387.95 MiB/s | 484.68 MiB/s |
| Stringify | 188.09 MiB/s | 228.03 MiB/s | n/a |
| Stringify to reused buffer | 182.10 MiB/s | 240.24 MiB/s | n/a |
| Typed stringify | 140.09 MiB/s | 414.42 MiB/s | n/a |

Other payloads (DOM parse / DOM parse + checksum, MiB/s):

| Payload | Reflect parse | Glaze parse | simdjson parse | Reflect checksum | Glaze checksum | simdjson checksum |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `records` | 172.96 | 102.59 | 792.01 | 118.68 | 83.03 | 314.39 |
| `strings` | 347.47 | 192.11 | 1223.52 | 189.04 | 152.90 | 431.94 |
| `numbers` | 252.53 | 213.28 | 412.96 | 123.51 | 161.17 | 268.54 |
| `nested` | 216.99 | 116.85 | 661.76 | 118.78 | 86.54 | 262.51 |

Clean toolkit throughput on `records` (MiB/s): minify 112.77, pretty 113.71,
canonical 63.22, prune 72.31, merge 48.61, fingerprint 62.79, shape 48.06.

Interpretation: Reflect beats Glaze generic on DOM parse for all four payloads
(`records`, `strings`, `numbers`, `nested`) and on DOM parse plus checksum for
`records`, `strings`, and `nested`. It remains behind Glaze on typed extraction,
stringify, and `numbers` checksum, and behind simdjson on every parse metric.
The DOM checksum gap is smaller because checksum traversal is shared work.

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
NEON was verified on AArch64 under `qemu-aarch64` (all 896 tests) and is
benchmarked natively on the ARM64 GitHub Actions runner. Emulated throughput
is dominated by emulator overhead and is not a native performance claim.

## Test and CI facts

- 896 named tests pass on GCC 16, Clang 23, and AArch64 GCC 16 under
  `qemu-aarch64`.
- Test LOC is 2.21x library LOC (21572 / 9749 code lines); the style check
  enforces at least 2.0x.
- AVX-512 SIMD tests pass under Intel SDE (`-spr`).
- Benchmark matrix covers native x86 forced ISAs, SDE AVX-512, QEMU x86 CPU
  models, and native ARM64 NEON.
