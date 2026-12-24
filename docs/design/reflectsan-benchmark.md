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
