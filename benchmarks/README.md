# Benchmarks

Reflect ships deterministic, dependency-free benchmark executables for the DOM
parser, the on-demand reader, typed reflection parse/stringify, the clean
toolkit, JSON Patch/validate/stream workloads, and the SIMD kernel primitives.
They report wall and thread CPU time, min/median/p95/mean latency (ns/op) and
throughput (MiB/s), CV, peak RSS, and a checksum over consumed results to
prevent dead-code elimination. Iterations are warmed up, optionally pinned with
`sched_setaffinity`, and may run in multiple rounds.

The project makes no unmeasured performance claim. A fair head-to-head
comparison against pinned Glaze `v9.1.0`, simdjson `v5.5.0`, yyjson `0.13.0`,
nlohmann/json `v3.12.0`, RapidJSON `v1.1.0`, and Jsonifier `v1.1.0` (same
payloads, compiler, flags, rounds, warmup, and identical checksums) is documented
in [COMPARISON.md](COMPARISON.md) for three-library details and
[EXTERNAL.md](EXTERNAL.md) for the full seven-library AVX2 coverage across all
standard/hard/large tiers and Reflect-only clean/workload benchmarks, with fresh
GCC 16 and Clang 23 Release results. It can be reproduced with:

```bash
COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
COMPARE_EXT_DEPS_DIR=/tmp/bench-deps-ext \
  bash scripts/ci/run_external_compare.sh --iterations 10 --warmup 5 --rounds 3 --json
# Multi-size / tiers:
build/bench-compare/benchmarks/reflect_bench_against_libs \
  --sizes 65536,262144,1048576 --iterations 10 --json
build/bench-compare/benchmarks/reflect_bench_against_libs \
  --tier hard --iterations 5 --warmup 2 --rounds 2 --json
build/bench-compare/benchmarks/reflect_bench_against_libs \
  --tier large --payload records --iterations 2 --warmup 1 --rounds 1 --json
build/bench-compare/benchmarks/reflect_bench_against_libs \
  --tier standard --payload all --iterations 10 --warmup 5 --rounds 3 --json
```

The comparison harness lives in `bench_against_libs.cpp` and is built when
configured with `-DREFLECT_COMPARE_DEPS_DIR=<dir containing glaze/ and
simdjson/>`. Adding `-DREFLECT_EXT_DEPS_DIR=<dir containing yyjson/src,
nlohmann_json/single_include, rapidjson/include, and optionally jsonifier/include>`
enables yyjson, nlohmann/json, and RapidJSON rows and enables Jsonifier rows when
`jsonifier/include/jsonifier` is present (the root project enables the C language
for `yyjson.c`; external headers use `SYSTEM` includes and GCC-only warning flags
stay on the comparison executable). RapidJSON v1.1.0 requires a build-tree copy
of its headers with the ill-formed `GenericStringRef` copy-assignment removed;
the pinned checkout is never modified. Jsonifier adds
`-fconstexpr-ops-limit=1000000000` (GCC) or `-fconstexpr-steps=100000000`
(Clang) for its compile-time reflection maps. The harness accepts
`--iterations N`, `--warmup N`, `--rounds N`, `--bytes N`, `--sizes N[,N...]`,
`--large-bytes N[,N...]`, `--tier standard|large|hard|all`,
`--payload <name|all>`, `--no-pin`, and `--json`; default output is a Markdown
table, JSON Lines output includes `library`, `tier`, `bytes`, `compiler`,
`build_type`, `arch`, `isa`, `requested_isa`, `iterations`, `warmup`, `rounds`,
`pinned_cpu`, `rss_peak_bytes`, wall/CPU statistics, CV, `checksum`,
`semantic_checksum`, `byte_identical`, and checksum stability. The harness
exits non-zero on a failed operation, an unstable checksum, or a checksum
mismatch between libraries.

Coverage includes DOM `dom_parse` and `dom_parse_checksum` for the six generic
DOM libraries, `dom_stringify` for the five libraries with serializers and
`dom_stringify_to` for the four with a reusable output buffer, plus
line-delimited `ndjson` parse/checksum rows. `ondemand_validate` covers all 18
payloads for Reflect, simdjson, Glaze, and Jsonifier (`ndjson` uses stream
validation for Reflect/simdjson and per-line loops for Glaze/Jsonifier).
Stringify rows hash the serialized bytes inside the timed operation and
additionally verify a canonical semantic checksum by re-parsing every output;
`byte_identical` reports whether all libraries emitted exactly the same compact
bytes. nlohmann/json uses `nlohmann::ordered_json` to preserve source member
order; RapidJSON parses with full-precision and UTF-8 validation flags. On-demand
rows split validation from lazy parsing (`ondemand_validate`,
`ondemand_parse`, `ondemand_parse_lazy`) and cover traversal, positional
indexing, and key lookup (including `wide_objects`) for Reflect `ondemand`,
simdjson `ondemand::parser`, and Glaze `lazy_json`, alongside typed rows for
Reflect, simdjson, Glaze, and Jsonifier.

Jsonifier `v1.1.0` rows in this harness use the typed reflection API:
`typed_records`, `typed_stringify`, and `typed_stringify_to` compare
`jsonifier::core<record>` with the Reflect typed paths on `records`, and
`ondemand_validate` compares `validateJson` on all 18 payloads. Jsonifier
`v1.1.0` also provides a lazy `jsonifier::generic` interface, but it is not an
owning DOM and this harness does not add generic DOM, checksum, DOM stringify,
on-demand indexing/traversal, streaming, or clean rows for it; those remain
N/A rather than emulated unfairly.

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
- `reflect_bench_dom`: facade DOM `parse` (`baseline_parse`, `facade_parse`,
  `facade_padded_parse`), `parse_borrowed`, reusable `parse_into`, and
  `parse_many` modes with checksum and stringify parity checks.
- `reflect_bench_scanner`: `reflect::json::scanner::build` versus
  `scanner::build_padded` (`scanner_build`/`scanner_build_padded` rows), with
  checksum parity against zero-padded and non-zero garbage-padded buffers.
  `small` covers boundary payloads from 31 to 129 bytes, `large` covers the
  standard payload plan, and `all` runs both.
- `reflect_bench_ondemand`: `reflect::json::ondemand::parse`, lazy record
  traversal/extraction, and `to<T>()` typed extraction.
- `reflect_bench_typed`: compile-time reflected `parse<std::vector<T>>` and
  `stringify`.
- `reflect_bench_simd`: `classify_block`, `scan_plain_run`, `skip_whitespace`,
  and `parse_u64_digits` kernels from `reflect.simd`.
- `reflect_bench_clean`: `clean::minify`, `pretty`, `canonical`, `prune`,
  `merge`, `fingerprint`, and `shape`.
- `reflect_bench_workloads`: `validate`, `validate_many`, `stream` (NDJSON
  document stream), `stream_single` (61-byte single-record `parse_many`
  latency), stream-format variants `stream_ws`, `stream_comma`,
  `stream_array`, `stream_seq` (and matching `validate_many_*` modes), and
  `patch` (RFC 6902 JSON Patch apply) modes.
- `reflect_bench_patch`: deterministic `patch::apply_patch` and `patch::diff`
  document paths (`apply_patch`/`diff` modes on `patch_target`), plus deep
  document apply/diff paths (`deep` mode on `deep_nesting`), with stable
  payloads, round-trip verification, and order-preserving structural checksums.

All benchmarks are compiled against `reflect::reflect` with warnings-as-errors
when `REFLECT_WARNINGS_AS_ERRORS=ON`. The reproducible Release commands use
`-O3 -DNDEBUG -march=native` (GCC 16 additionally uses `-fno-builtin-memcpy`,
applied automatically by the Reflect target and benchmark harnesses for its
ealias snapshot workaround; Clang 23 does not). No LTO is enabled; `--isa`
still forces a specific SIMD path at runtime through `reflect.simd`.

## Payloads and modes

Payload generators are deterministic and built in memory until the requested
size is reached (default 262144 bytes, approximately 256 KiB):

- `records`: JSON array of `{id,name,active,score}` objects.
- `strings`: array of objects with plain ASCII, escaped, raw UTF-8, and
  `\uXXXX` strings.
- `numbers`: array of mixed signed integers, fixed decimals, and exponents.
- `nested`: array of objects with nested arrays and objects.
- `telemetry`: realistic API/telemetry records with timestamps, services,
  regions, metrics, and status codes.
- `config`: pretty-printed indented configuration with services and features.
- `geojson`: GeoJSON FeatureCollection with Polygon coordinates and properties.
- `products`: product catalog records with UTF-8/escaped names, prices, tags,
  dimensions, and descriptions.
- `events`: log/event records with levels, trace ids, escaped messages, and
  nested attributes.
- `ndjson`: JSON Lines stream of `events` records (stream/validate_many and
  comparison-harness stream DOM parse/checksum and validation modes).
- `unicode_escaped`: escaped quotes/backslashes/control chars, raw UTF-8, and
  `\uXXXX`/surrogate-pair text.
- `numeric_arrays`: large integer, fixed-decimal, scientific, and matrix arrays.
- `wide_objects`: 95-field objects with hot key lookup fields at varied offsets.
- `long_strings`: arrays of objects containing long mixed escaped/raw strings.
- `deep_nesting`: 48-level nested objects.
- `whitespace_stress`: heavily indented/spaced pretty JSON.
- `numeric_stress`: edge numeric tokens (zero/negative zero, exponents,
  min/max double, large integers).
- `patch_target`: inventory document used by JSON Patch apply workloads.

Tiers select payload/size plans (`--tier standard|large|hard|all`):

- `standard`: 262,144-byte target (or `--bytes`/`--sizes`), default payloads
  per executable (comparison harness: `records`, `strings`, `numbers`,
  `nested`).
- `hard`: `strings`, `unicode_escaped`, `numeric_arrays`, `numeric_stress`,
  `wide_objects`, `long_strings`, `deep_nesting`, `whitespace_stress`, `events`.
- `large`: 16/64/128/256 MiB by default (`--large-bytes` or `--sizes`),
  low default iterations (3), per-row peak RSS reporting.
- `all`: combines standard + hard + large plans.

Common CLI options:

- `--json`: emit one JSON object per result line (JSON Lines).
- `--isa <name|auto>`: force an ISA via `reflect::simd::set_isa_override`.
  Unsupported ISAs print an error and exit with code 2.
- `--list-isas`: print supported ISA names, one per line, and exit 0.
- `--iterations N`: measured iterations per round (defaults: 50 for
  parse/traverse/clean/workloads, 200 for SIMD kernels, 3 for large tier).
- `--warmup N`: warmup iterations (default 3).
- `--rounds N`: interleaved measurement rounds (default 1; each round runs the
  measured iterations and samples are aggregated into min/median/p95/mean/CV).
- `--bytes N`: target payload or buffer size in bytes.
- `--sizes N[,N...]`: run every payload at each target size in one invocation.
- `--large-bytes N[,N...]`: override the large-tier sizes.
- `--tier <standard|large|hard|all>`: select payload/size plan (default
  `standard`).
- `--payload <name|all>`: payload shape.
- `--mode <name>`: benchmark-specific mode (for example `parse`, `borrowed`,
  `reuse`, `small`, `large`, `stringify`, `both`, `traverse`, `typed`,
  `classify`, `clean`, `validate`, `validate_many`, `stream`, `patch`,
  `apply_patch`, `diff`, `deep`, `all`).
- `--no-pin`: disable thread CPU pinning.

Each JSON line includes the benchmark name, label (from
`REFLECT_BENCH_LABEL`), mode, payload, resolved ISA, requested ISA, compiler,
build type, target architecture, tier, byte count, iterations, warmup, rounds,
pinned CPU, peak RSS, wall and thread-CPU min/median/p95/mean throughput and
latency, CV, `cpu_per_wall`, stalled iterations, sample count, and checksum
stability.

## Building and running locally

```bash
# GCC 16 (add -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" for the GCC 16 snapshot)
cmake -S . -B build/bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=gcc-16 \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/bench --parallel
build/bench/benchmarks/reflect_bench_parse --list-isas
build/bench/benchmarks/reflect_bench_parse --isa avx2 --iterations 20 --rounds 3 --json
build/bench/benchmarks/reflect_bench_simd --mode all --json
build/bench/benchmarks/reflect_bench_workloads --mode patch --iterations 5 --json
build/bench/benchmarks/reflect_bench_patch --mode all --json

# Clang 23 (no -fno-builtin-memcpy needed; clean -Werror build)
cmake -S . -B build/bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang-23 \
  -DCMAKE_CXX_COMPILER=clang++-23 \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_WARNINGS_AS_ERRORS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  -DREFLECT_EXT_DEPS_DIR=/tmp/bench-deps-ext
cmake --build build/bench-clang --parallel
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

The emulated runner defaults to the six benchmark targets in
`run_benchmarks.sh`, including `reflect_bench_patch` (its full payload and
mode matrix); pass `--benches` to select a subset locally.

QEMU x86 TCG supports SSE2/SSE4.2/AVX2 and does not expose AVX-512, so the
ISA discovery list under QEMU excludes AVX-512 automatically.

### aarch64 NEON

Native ARM64 runs use the `ubuntu-24.04-arm` GitHub runner with GCC 16
(`arm64-neon-native` job). For a local emulated cross build, install
`qemu-user` and the GCC 16 aarch64 cross toolchain
(`gcc-16-aarch64-linux-gnu`, `g++-16-aarch64-linux-gnu`,
`libstdc++-16-dev-arm64-cross`, `libc6-dev-arm64-cross`), then configure with
the provided toolchain:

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

Use a GCC 16 cross compiler for module cross-builds. The toolchain selects
matching C and C++ cross drivers (overridable with `AARCH64_CC` and
`AARCH64_CXX`) and fails at configure time for GCC 14 and older. The GCC 14
cross compiler available in the ubuntu-24.04 archive has a named-module TLS
guard linking bug on this codebase, so the Actions workflow benchmarks NEON
natively on the ARM64 runner instead.

## CI matrix

`.github/workflows/benchmarks.yml` runs:

- `x86-native`: GCC 16 Release on ubuntu-24.04, forced swar/sse2/sse42/avx2
  plus auto, on the standard payloads (`records`, `strings`, `numbers`,
  `nested`).
- `x86-clang-native`: Clang 23 Release on ubuntu-24.04 on the standard payloads
  (`records`, `strings`, `numbers`, `nested`), plus the Clang 23 external
  comparison.
- `x86-avx512-sde`: same GCC 16 build under Intel SDE 10.17 `-spr --`,
  including a direct `--isa avx512` check and the emulated ISA matrix on the
  `records` payload.
- `x86-qemu-cpu-models`: QEMU user-mode with `qemu64`, `max`, `Skylake-Server`,
  and `Nehalem` CPU models on the `records` payload, plus
  `reflect_bench_patch` coverage from the emulated runner default target list.
- `arm64-neon-native`: native ubuntu-24.04-arm runner, GCC 16, neon plus auto,
  on the standard payloads (`records`, `strings`, `numbers`, `nested`).
- `aggregate`: downloads artifacts and prints a combined Markdown table to the
  workflow summary, then checks that required jobs passed (including
  `x86-clang-native`).

Artifacts are uploaded as JSON results plus `summary.md` per job.

Clang 23 parity is verified by configuring the same benchmark targets with
`-DCMAKE_CXX_COMPILER=clang++-23` and Release `-O3 -DNDEBUG -march=native`
(no GCC-specific `-fno-builtin-memcpy` workaround); all benchmark targets build
with `-Werror`, and every GCC/Clang checksum matches in
[COMPARISON.md](COMPARISON.md). The dedicated Clang benchmark CI matrix is
maintained alongside the GCC 16 jobs.

## Methodology and caveats

- Each operation is warmed up (`warmup`, default 3) and timed over the
  configured iterations and rounds. Wall time uses `std::chrono::steady_clock`
  and thread CPU time uses `CLOCK_THREAD_CPUTIME_ID`; min, median, p95, mean,
  and CV are reported for both. The benchmark thread is pinned with
  `sched_setaffinity` when available (`--no-pin` disables); `cpu_per_wall`
  exposes descheduling or borrowing, and `stalled_iterations` counts samples
  over 2x median wall time.
- A checksum derived from parsed node counts, extracted values, or kernel
  outputs is XORed into a volatile sink and reported so dead-code elimination
  does not distort results. Deterministic payloads let comparisons detect
  checksum changes across ISAs, rounds, and GCC/Clang; the harness verifies
  stability and cross-library equality.
- Throughput is MiB/s (1024 * 1024 bytes) based on the payload or processed
  buffer size per operation; latency is nanoseconds per operation. Peak RSS
  (`VmHWM`) is reported per row (reset and freed heap trimmed before each row in
  the comparison harness), which makes the large-file tier's memory bound
  visible. Large-tier rows at 128 MiB and above use a memory guard based on
  available system memory; skipped rows are reported on stderr rather than
  failing.
- Fresh 2026-12-23 results on the EPYC 7763 host: see
  [EXTERNAL.md](EXTERNAL.md) for the full seven-library GCC 16 and Clang 23 tables
  (all 18 standard payloads, hard tier, 16-256 MiB large-file rows, and
  Reflect-only clean/validate/stream/patch rows) and [COMPARISON.md](COMPARISON.md)
  for detailed three-library mode analysis. Recorded records medians (GCC /
  Clang MiB/s) include Reflect DOM parse 561/505 vs simdjson 791/611 (full run
  medians vary with VM noise) vs Glaze 125/80 vs yyjson 837/1082 vs nlohmann
  76/70 vs RapidJSON 295/253; typed records 606/517 (Reflect DOM typed),
  598/519 Reflect on-demand typed, 514/547 simdjson, 573/513 Glaze, 462/504
  Jsonifier; typed stringify Reflect 458/525, Glaze 456/376, Jsonifier 517/477.
  Jsonifier validation is faster than Reflect on all 18 Clang payloads and 6 of
  18 GCC payloads, with the largest margins on `long_strings` and `ndjson` (see
  EXTERNAL for the head-to-head table). All checksums matched across compilers
  and libraries; 256 MiB records peaked at ~3.28 GiB RSS for the shared process
  (nlohmann DOM ~2.81 GiB, Glaze ~2.94 GiB, yyjson ~2.24 GiB, RapidJSON ~2.06
  GiB, Reflect ~1.30 GiB, simdjson ~1.40 GiB, Jsonifier validation ~1.82 GiB
  per row).
- Emulated runs (QEMU, Intel SDE) measure functional correctness and relative
  ISA behavior only. Their absolute throughput is dominated by simulation
  overhead and is not comparable to native hardware numbers.
- QEMU x86 TCG has no AVX-512; use Intel SDE for AVX-512 coverage.
- Results depend on compiler version, optimization flags, CPU frequency,
  turbo/noisy-neighbor effects, and VM scheduling. Compare runs from the same
  workflow run or controlled hardware, and do not treat emulated throughput as
  a performance claim.
