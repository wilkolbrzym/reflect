# ReflectSan benchmark protocol

Status: committed measurement protocol. No ReflectSan speed claim is made
until this protocol is run and raw logs, output checksums, and normalized
tables are committed alongside the implementation.

Compiler pass status: the host currently provides Clang 23 without LLVM 23
development headers (`/usr/lib/llvm-23/include`, `LLVMConfig.cmake`, and
`PassBuilder.h` are absent) and GCC 16 without plugin headers
(`gcc-plugin.h` and `plugin/include` are absent). ReflectSan `fast` and `full`
measurements in this protocol therefore refer to witness builds until a
compiler pass plugin is buildable; no automated instrumentation speed claim
is made.

## Purpose and scope

This protocol measures ReflectSan `fast` and `full` modes against the existing
ground-truth configurations on the same host. ReflectSan is additional
evidence; ASan, UBSan, ASan+UBSan, fuzz, and stress jobs remain required and
are never replaced or weakened.

## Configurations

Build each configuration in a separate directory with the same source
revision, compiler versions, dependency pins, and build type:

1. Normal Release.
2. ASan only.
3. UBSan only.
4. ASan+UBSan.
5. ReflectSan `fast` witness build.
6. ReflectSan `full` witness build.

Sanitizer configurations use the fixed preset documented with the results,
for example `-O2 -g -fno-omit-frame-pointer`. Normal Release numbers stay
separate and are never mixed into sanitized comparisons.

## Host and toolchain record

For every published run, record:

- CPU model, core count, and memory size.
- OS kernel and CMake version.
- GCC and Clang versions.
- Dependency pins and build flags.
- Build directory path and git commit hash.

Commands on shared hosts use the repository lock convention:

```sh
flock /tmp/reflect-build.lock bash -c 'nice -n 10 cmake --build <build> --parallel 2'
flock /tmp/reflect-build.lock bash -c 'nice -n 10 <bench binary> --iterations 10 ...'
```

## Workloads and drivers

Use the existing drivers with fixed payloads:

- `reflect_bench_parse`
- `reflect_bench_ondemand`
- `reflect_bench_clean`
- `reflect_bench_typed`
- `reflect_bench_workloads`
- `reflect_bench_simd` for ISA dispatch coverage
- the fair comparison harness with its documented payloads and controls

Set `REFLECT_ISA` explicitly to `scalar`, `SSE2`, `SSE4.2`, or `AVX2` where
the driver supports it. AVX-512 remains developer-only and is not
auto-dispatched in published results.

## Measurement procedure

For each workload and configuration:

1. Warm up with the driver warmup settings.
2. Run at least 10 measured iterations.
3. Record median, minimum, maximum, and relative ratio against normal and
   ASan+UBSan.
4. Keep raw logs.
5. Hash every produced output and reject any run where normal and sanitized
   output checksums differ.
6. Repeat the sequence when host load changes or a run is rejected.

Measure compile time and binary size on three clean builds per configuration
and report the median wall time and median size.

## Determinism and acceptance gates

1. Correctness gate: zero false positives on the full Reflect test suite and
   fuzzer seed corpora under the supported compiler configurations; every
   injected fixture is detected with the expected code and deterministic first
   error.
2. Determinism gate: repeated runs produce byte-identical reports, artifact
   names, and replay artifacts for the same input and options.
3. Ground-truth gate: existing GCC 16 and Clang 23 ASan+UBSan jobs, fuzz
   targets, and stress workflows stay green and required.
4. Performance gate: `fast` median is not slower than ASan+UBSan on each
   workload in the primary set, with a target geometric mean improvement of at
   least 1.10x where fusion and proof-based elision apply. `full` has no speed
   target; its acceptance is correctness and bounded, published overhead.
5. Compatibility gate: normal tests, lint, architecture, conformance, and
   normal build output checksums remain identical to the baseline.

Publish all results, including slower workloads and `full` regressions.
Reject unmeasured claims.

## Witness-only overhead measurement (2026-12-24, revision d935e13)

Scope: this run measures the current `REFLECTSAN_ENABLE=ON`,
`REFLECTSAN_WITNESS=ON`, `REFLECTSAN_MODE=full` hook overhead against the
normal Release build of the same revision. The compiler pass is not buildable
on this host, so this is not the full protocol comparison against ASan and
UBSan and makes no speed claim for fused instrumentation. The standalone
`reflectsan_rt` C ABI target is not linked by the benchmark drivers or by
`reflect`, so it does not change either binary.

Host and toolchain: AMD EPYC 7763 (4 vCPU), 16 GB RAM, Linux
6.8.0-1073-azure x86_64, GCC 16.0.1 20260315 (experimental), CMake 4.4.3,
Ninja, `Release` with `-O3 -DNDEBUG -march=native` and `-fno-builtin-memcpy`
for GCC. Source revision: `d935e13`. Build directories:
`/tmp/reflect-build/reflectsan-gcc-core` (normal) and
`/tmp/reflect-build/reflectsan-gcc-witness` (witness).

The drivers were rebuilt before measurement, then run serially under the
repository lock with `nice -n 10` and `REFLECT_ISA=avx2`. Each workload used
200 measured iterations and 20 warmup iterations in one round, exceeding the
10-iteration minimum to reduce variance on the shared host. The exact
commands were:

```sh
export REFLECT_ISA=avx2
/tmp/reflect-build/reflectsan-gcc-core/benchmarks/reflect_bench_ondemand \
  --json --payload records --mode ondemand_parse --bytes 65536 \
  --iterations 200 --warmup 20 --rounds 1 --isa avx2
/tmp/reflect-build/reflectsan-gcc-core/benchmarks/reflect_bench_ondemand \
  --json --payload records --mode ondemand_traverse --bytes 65536 \
  --iterations 200 --warmup 20 --rounds 1 --isa avx2
/tmp/reflect-build/reflectsan-gcc-core/benchmarks/reflect_bench_parse \
  --json --payload records --mode dom_parse --bytes 65536 \
  --iterations 200 --warmup 20 --rounds 1 --isa avx2
/tmp/reflect-build/reflectsan-gcc-core/benchmarks/reflect_bench_parse \
  --json --payload records --mode dom_stringify --bytes 65536 \
  --iterations 200 --warmup 20 --rounds 1 --isa avx2
```

The same four commands were run from the witness build directory. Results
(payload 65579 bytes, median over iterations; shared host, single run, so
ratios are indicative and not a CI gate):

| Driver | Workload | Normal median ns/op | Witness median ns/op | Witness / normal | Checksum (both) |
| --- | --- | ---: | ---: | ---: | ---: |
| `reflect_bench_ondemand` | `ondemand_parse` | 106218.0 | 155315.0 | 1.46x | 11611 |
| `reflect_bench_ondemand` | `ondemand_traverse` | 189463.0 | 242142.0 | 1.28x | 6368567 |
| `reflect_bench_parse` | `dom_parse` | 119102.5 | 136559.5 | 1.15x | 6968 |
| `reflect_bench_parse` | `dom_stringify` | 91140.0 | 111458.0 | 1.22x | 65477 |

All normal and witness checksums matched and reported
`"checksum_stable":true`; normal and witness outputs are byte-identical for
these payloads. Raw JSON lines were captured in
`/tmp/reflect-build/design-reflectsan-bench-d935e13-200.log` on the
measurement host. An earlier 20-iteration run of the same binaries at the same
revision produced the same checksums with wider host-load spread and median
ratios of 2.32x (`ondemand_parse`), 1.28x (`ondemand_traverse`), 1.19x
(`dom_parse`), and 1.23x (`dom_stringify`)
(`/tmp/reflect-build/design-reflectsan-bench-d935e13.log`). The witness build
enables every implemented Reflect hook, including the parser per-value
boundary, scanner SIMD block, and on-demand token/depth checks; a fused pass
is still required before comparing against ASan+UBSan combined.

## Initial witness-only overhead measurement (2026-12-24)

Scope: this earlier run measured the `06748ad` revision with the same four
workloads at 20 iterations and warmup 3. Its results were:

| Driver | Workload | Normal median ns/op | Witness median ns/op | Witness / normal | Checksum (both) |
| --- | --- | ---: | ---: | ---: | ---: |
| `reflect_bench_ondemand` | `ondemand_parse` | 105421.5 | 156797.5 | 1.49x | 11611 |
| `reflect_bench_ondemand` | `ondemand_traverse` | 189764.0 | 237793.0 | 1.25x | 6368567 |
| `reflect_bench_parse` | `dom_parse` | 106884.0 | 136183.5 | 1.27x | 6968 |
| `reflect_bench_parse` | `dom_stringify` | 91155.0 | 110951.5 | 1.22x | 65477 |

The earlier host/build record and raw log path remain
`/tmp/reflect-build/design-reflectsan-bench.log`.

