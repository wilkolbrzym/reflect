# Benchmarks

Reflect ships deterministic, dependency-free benchmark executables for the DOM
parser, the on-demand reader, typed reflection parse/stringify, and the SIMD
kernel primitives. They report median and mean latency (ns/op) and throughput
(MiB/s) over repeated runs with warmup and a checksum to prevent dead-code
elimination.

The project makes no unmeasured performance claim. A fair head-to-head
comparison against pinned Glaze `v9.1.0` and simdjson `v5.5.0` (same payloads,
compiler, flags, iteration count, and identical checksums) is documented in
[COMPARISON.md](COMPARISON.md) and can be reproduced with:

```bash
COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  bash scripts/ci/run_external_compare.sh --iterations 10 --bytes 262144
# Multi-size JSON Lines:
COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  bash scripts/ci/run_external_compare.sh --iterations 10 \
  --sizes 65536,262144,1048576 --json
```

The comparison harness lives in `bench_against_libs.cpp` and is built only
when configured with `-DREFLECT_COMPARE_DEPS_DIR=<dir containing glaze/ and
simdjson/>`. It accepts `--iterations N`, `--warmup N`, `--bytes N`,
`--sizes N[,N...]`, and `--json`; default output is a Markdown table with
bytes, min/median/p95 MiB/s and ns/op, checksum, and checksum stability. JSON
Lines output includes the same fields plus `library`, `bytes`, `compiler`,
`build_type`, `iterations`, and `warmup`. The harness exits non-zero on a
failed operation, an unstable checksum, or a checksum mismatch between
libraries. Its on-demand rows cover parse/index, document iteration traversal,
positional indexing, and key lookup for Reflect `ondemand`, simdjson
`ondemand::parser`, and Glaze `lazy_json`, alongside the existing DOM, typed,
and stringify rows.

A separate adaptation of the Glaze `v9.1.0` benchmark suite (`generic`,
`lazy`, `skip_ws`, `utf8`, `string_write`, `float_write`, and
`simple_float` workloads, with the remaining Glaze benchmark families marked
N/A) is documented in [GLAZE_SUITE.md](GLAZE_SUITE.md). It builds the
`reflect_bench_glaze_suite` target when configured with
`-DREFLECT_GLAZE_INCLUDE=<glaze include dir>` or
`-DREFLECT_COMPARE_DEPS_DIR=<pinned dependency dir>` and runs both libraries on
identical inputs with semantic verification, wall and thread-CPU timing, and
GCC/Clang result tables.

## Executables

- `reflect_bench_parse`: DOM `reflect::json::parse` and `stringify`.
- `reflect_bench_ondemand`: `reflect::json::ondemand::parse`, lazy record
  traversal/extraction, and `to<T>()` typed extraction.
- `reflect_bench_typed`: compile-time reflected `parse<std::vector<T>>` and
  `stringify`.
- `reflect_bench_simd`: `classify_block`, `scan_plain_run`, `skip_whitespace`,
  and `parse_u64_digits` kernels from `reflect.simd`.

All benchmarks are compiled against `reflect::reflect` with `-O3` in Release
and warnings-as-errors when `REFLECT_WARNINGS_AS_ERRORS=ON`. No `-march=native`
or LTO flags are added; ISA selection happens at runtime through `reflect.simd`.

## Payloads and modes

Payload generators are deterministic and built in memory until the requested
size is reached (default 262144 bytes, approximately 256 KiB):

- `records`: JSON array of `{id,name,active,score}` objects.
- `strings`: array of objects with plain ASCII, escaped, raw UTF-8, and
  `\uXXXX` strings.
- `numbers`: array of mixed signed integers, fixed decimals, and exponents.
- `nested`: array of objects with nested arrays and objects.

Common CLI options:

- `--json`: emit one JSON object per result line (JSON Lines).
- `--isa <name|auto>`: force an ISA via `reflect::simd::set_isa_override`.
  Unsupported ISAs print an error and exit with code 2.
- `--list-isas`: print supported ISA names, one per line, and exit 0.
- `--iterations N`: measured iterations (defaults: 50 for parse/traverse,
  200 for SIMD kernels).
- `--warmup N`: warmup iterations (default 3).
- `--bytes N`: target payload or buffer size in bytes.
- `--sizes N[,N...]`: comparison harness only; run every payload at each
  target size in one invocation.
- `--payload <name|all>`: payload shape.
- `--mode <name>`: benchmark-specific mode (for example `parse`, `stringify`,
  `both`, `traverse`, `typed`, `classify`, `all`).

Each JSON line includes the benchmark name, label (from
`REFLECT_BENCH_LABEL`), mode, payload, resolved ISA, requested ISA, compiler,
build type, target architecture, byte count, iterations, warmup, median/mean
throughput and latency, and a checksum.

## Building and running locally

```bash
cmake -S . -B build/bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/bench --parallel
build/bench/benchmarks/reflect_bench_parse --list-isas
build/bench/benchmarks/reflect_bench_parse --isa avx2 --iterations 20
build/bench/benchmarks/reflect_bench_simd --mode all --json
```

Run the automated native matrix (auto plus every supported forced ISA) and
write JSON plus `summary.md` to an output directory:

```bash
RUN_LABEL=local_x86 \
PAYLOADS="records strings numbers nested" \
BENCH_ARGS="--iterations 20" \
bash scripts/ci/run_benchmarks.sh build/bench bench-results/local
```

`scripts/ci/bench_compare.py` prints a Markdown table (and appends to
`GITHUB_STEP_SUMMARY` when set). Use `--baseline` and `--current` to compare
two result directories and `--fail-regression-percent` to fail on throughput
drops:

```bash
python3 scripts/ci/bench_compare.py \
  --baseline bench-results/baseline --current bench-results/local \
  --fail-regression-percent 5
```

## ISA forcing and emulators

The host CPU only needs SSE2; ISA-specific code lives in separate modules
compiled with the required flags (`-msse4.2`, `-mavx2`, `-mavx512f
-mavx512bw` on x86, NEON on aarch64) and is dispatched at runtime. Forcing an
unsupported ISA is rejected at startup.

### Intel SDE (AVX-512)

QEMU TCG does not implement AVX-512, so AVX-512 runs use Intel SDE 10.17:

- URL (pinned): `https://downloadmirror.intel.com/934942/sde-external-10.17.0-2026-12-02-lin.tar.xz`
- SHA-256: `3e09681a4580a9385fb9446b949797ac2a36478aa0af6486ccab96481361035c`

```bash
SDE64=$(bash scripts/ci/install_sde.sh)
"$SDE64" -spr -- build/bench/benchmarks/reflect_bench_parse \
  --isa avx512 --iterations 5 --json
RUN_LABEL=sde_spr EMULATOR="$SDE64 -spr --" BENCH_ARGS="--iterations 5" \
  bash scripts/ci/run_benchmarks.sh build/bench bench-results/sde
```

`install_sde.sh` caches under `/tmp/sde`, verifies the checksum when
`sha256sum` is available, and writes `SDE64` to `$GITHUB_ENV` in Actions.

### QEMU x86 CPU models

QEMU user-mode (`apt-get install -y qemu-user`) is used to exercise different
emulated CPUID feature sets (for example SSE2-only, SSE4.2, AVX2):

```bash
qemu-x86_64 -cpu max build/bench/benchmarks/reflect_bench_parse --list-isas
BENCH_ARGS="--iterations 5" \
  bash scripts/ci/run_emulated_benchmarks.sh \
  build/bench bench-results/qemu --no-sde \
  --qemu-cpus "qemu64 max Skylake-Server Nehalem"
```

QEMU x86 TCG supports SSE2/SSE4.2/AVX2 and does not expose AVX-512, so the
ISA discovery list under QEMU excludes AVX-512 automatically.

### aarch64 NEON

Native ARM64 runs use the `ubuntu-24.04-arm` GitHub runner with GCC 16
(`arm64-neon-native` job). For a local emulated cross build, install
`qemu-user` and the GCC 16 aarch64 cross toolchain
(`g++-16-aarch64-linux-gnu`, `libstdc++-16-dev-arm64-cross`,
`libc6-dev-arm64-cross`), then configure with the provided toolchain:

```bash
cmake -S . -B build/bench-arm-cross -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DREFLECT_BUILD_TESTS=OFF -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/bench-arm-cross --parallel
RUN_LABEL=arm64_qemu \
EMULATOR="qemu-aarch64 -L /usr/aarch64-linux-gnu" \
BENCH_ARGS="--iterations 5" \
bash scripts/ci/run_benchmarks.sh build/bench-arm-cross bench-results/arm-qemu
```

Use a GCC 16 cross compiler for module cross-builds. The GCC 14 cross compiler
available in the ubuntu-24.04 archive has a named-module TLS guard linking bug
on this codebase, so the Actions workflow benchmarks NEON natively on the
ARM64 runner instead.

## CI matrix

`.github/workflows/benchmarks.yml` runs:

- `x86-native`: GCC 16 Release on ubuntu-24.04, forced swar/sse2/sse42/avx2
  plus auto, across all payload shapes.
- `x86-avx512-sde`: same build under Intel SDE 10.17 `-spr --`, including a direct
  `--isa avx512` check and the full emulated ISA matrix.
- `x86-qemu-cpu-models`: QEMU user-mode with `qemu64`, `max`, `Skylake-Server`,
  and `Nehalem` CPU models.
- `arm64-neon-native`: native ubuntu-24.04-arm runner, GCC 16, neon plus auto.
- `aggregate`: downloads artifacts and prints a combined Markdown table to the
  workflow summary, then checks that required jobs passed.

Artifacts are uploaded as JSON results plus `summary.md` per job.

## Methodology and caveats

- Each operation is warmed up (`warmup`, default 3) and timed over the
  configured iterations with `std::chrono::steady_clock`. The median is
  reported alongside the mean; outliers still show up in the mean.
- A checksum derived from parsed node counts, extracted values, or kernel
  outputs is XORed into a volatile sink and reported so dead-code elimination
  does not distort results. Deterministic payloads let comparisons detect
  checksum changes across ISAs.
- Throughput is MiB/s (1024 * 1024 bytes) based on the payload or processed
  buffer size per operation; latency is nanoseconds per operation.
- Emulated runs (QEMU, Intel SDE) measure functional correctness and relative
  ISA behavior only. Their absolute throughput is dominated by simulation
  overhead and is not comparable to native hardware numbers.
- QEMU x86 TCG has no AVX-512; use Intel SDE for AVX-512 coverage.
- Results depend on compiler version, optimization flags, CPU frequency,
  turbo/noisy-neighbor effects, and VM scheduling. Compare runs from the same
  workflow run or controlled hardware, and do not treat emulated throughput as
  a performance claim.
