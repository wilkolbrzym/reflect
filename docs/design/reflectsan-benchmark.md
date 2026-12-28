# ReflectSan benchmark protocol

Status: committed measurement protocol. No ReflectSan speed claim is made
until this protocol is run and raw logs, output checksums, and normalized
tables are committed alongside the implementation.

Compiler pass status: LLVM 23 development headers (`llvm-23-dev`,
`/usr/include/llvm-23`, `/usr/lib/llvm-23/lib/cmake/llvm`, and
`llvm/Plugins/PassPlugin.h`) are available on the host and the optional
Clang 23 pass prototype for scalar integer division/remainder, signed overflow,
and shift exponent checks builds and loads with `-fpass-plugin`. The prototype
covers only that arithmetic slice with fatal handlers and is not yet fused
with memory, lifetime, or witness instrumentation, and GCC 16 still has no
plugin headers. ReflectSan `fast` and `full` measurements in this protocol
therefore refer to witness builds; no automated instrumentation speed claim is
made.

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

Set `REFLECT_ISA` explicitly to an accepted lowercase name (`swar`, `sse2`,
`sse42` or its `sse4.2` alias, or `avx2`) where the driver supports it; the
override parser also accepts `avx512`/`avx512bw` and `neon` where available.
The parser is case-sensitive, and malformed, unsupported, or unavailable
values silently fall back to the best available ISA, so verify the selected
ISA before recording results. AVX-512 remains developer-only and is not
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

## Measurement attempt (2026-12-24, revision 6cdfb94)

No new overhead numbers were recorded for this revision. The planned matrix
was normal Release versus `REFLECTSAN_ENABLE=ON`, `REFLECTSAN_WITNESS=ON`,
`REFLECTSAN_MODE=full` Release, both with GCC 16, the repository warning and
`-fno-builtin-memcpy` flags, `-O3 -DNDEBUG -march=native`, and checksum-checked
`records` runs of `reflect_bench_parse`, `reflect_bench_ondemand`,
`reflect_bench_clean`, `reflect_bench_typed`, and `reflect_bench_workloads`.
Both build directories (`/var/tmp/reflect-build/refsan-core-gcc` and
`/var/tmp/reflect-build/refsan-witness-gcc`) were queued through the
repository build helper with `--parallel 2`, but the two shared build slots
remained occupied by unrelated long-running builds for more than 25 minutes
and the matrix builds did not start within the run window. No partial run or
borrowed build directory was used, so the historical tables below remain the
only committed witness-only measurements and must not be attributed to
`6cdfb94`. The Clang pass prototype self-test did complete on this host with
Clang 23.1.8 and LLVM 23 headers; pass-instrumented throughput and compile
time overhead were not measured because no benchmark drivers were built.

Host record for a future run on this machine: 4 vCPU Intel Xeon CPU @ 2.20GHz
(2 cores, 2 threads per core), 31 GiB RAM, Linux 6.18.67+ x86_64, GCC 16.0.1
20260315 (experimental), Clang 23.1.8, CMake 4.4.3, Ninja; build directories
and flags as listed above. Benchmarks must run serially under
`/var/tmp/reflect-night-bench.sh` with fixed `REFLECT_ISA=avx2` and identical
payloads and iterations for both configurations, and outputs must match.

## Witness-only overhead measurement (2026-12-25, revision cfda1b1)

Scope: this run measures the current `REFLECTSAN_ENABLE=ON`,
`REFLECTSAN_WITNESS=ON`, `REFLECTSAN_MODE=full` hook overhead against the
normal Release build of the same revision on this host, using the writer-priority
benchmark helper `/var/tmp/reflect-night-bench.sh`. The compiler pass is not
applied to either build, so this remains a witness-only measurement and is not
the full protocol comparison against ASan and UBSan. The source tree revision
for library and benchmark files is `cfda1b1`; the accompanying change only
adds plugin, test, and documentation files, so the built binaries match that
revision's `src/` and `benchmarks/` sources.

Host and toolchain: 4 vCPU Intel(R) Xeon(R) CPU @ 2.20GHz (2 cores, 2 threads
per core), 31 GiB RAM, Linux 6.18.67+ x86_64, GCC 16.0.1 20260315
(experimental), CMake 4.4.3, Ninja. Build directories:
`/var/tmp/reflect-w9-refsan/build/normal` and
`/var/tmp/reflect-w9-refsan/build/witness`. Both configurations were
configured and built with:

```sh
cmake -S /var/tmp/reflect-w9-refsan -B <build> -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc-16 \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_TOOLS=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON
```

The witness build added `-DREFLECTSAN_ENABLE=ON -DREFLECTSAN_WITNESS=ON
-DREFLECTSAN_MODE=full`. Both builds ran under the repository build helper
with `cmake --build <build> --target reflect_bench_parse
reflect_bench_ondemand reflect_bench_patch reflect_bench_workloads --parallel 2`.
Measurements ran serially under the exclusive repository benchmark helper with
`REFLECT_ISA=avx2` and `nice -n 10`. A Python driver invoked each workload three
times per configuration in alternating order (`normal,witness`, then
`witness,normal`, then `normal,witness`), with the same arguments for both
configurations:

```sh
python3 /var/tmp/reflect-w9-refsan-bench.py
# invoked through the exclusive benchmark helper:
/var/tmp/reflect-night-bench.sh 'python3 /var/tmp/reflect-w9-refsan-bench.py'
```

Each invocation used `--json --iterations 200 --warmup 20 --rounds 1
--isa avx2` and one of these workload argument sets:

```sh
reflect_bench_parse --payload records --mode dom_parse --bytes 65536
reflect_bench_parse --payload records --mode dom_stringify --bytes 65536
reflect_bench_ondemand --payload records --mode ondemand_parse --bytes 65536
reflect_bench_ondemand --payload records --mode ondemand_traverse --bytes 65536
reflect_bench_patch --payload patch_target --mode apply_patch --bytes 65536
reflect_bench_workloads --payload records --mode validate --bytes 65536
```

All normal and witness checksums matched within each workload and every run
reported `"checksum_stable":true`. Results are medians of the three per-run
medians (shared host with concurrent builds, so latency dispersion was
visible and ratios are indicative, not a CI gate):

| Driver | Workload | Normal median ns/op | Witness median ns/op | Witness / normal | Checksum (both) |
| --- | --- | ---: | ---: | ---: | ---: |
| `reflect_bench_parse` | `dom_parse` | 176433.0 | 380615.0 | 2.16x | 6968 |
| `reflect_bench_parse` | `dom_stringify` | 168618.0 | 206676.0 | 1.23x | 65477 |
| `reflect_bench_ondemand` | `ondemand_parse` | 169184.5 | 302532.5 | 1.79x | 11611 |
| `reflect_bench_ondemand` | `ondemand_traverse` | 321102.5 | 438420.5 | 1.37x | 6368567 |
| `reflect_bench_patch` | `apply_patch` | 1031864.0 | 1338754.5 | 1.30x | 11434452400113878149 |
| `reflect_bench_workloads` | `validate` | 208245.5 | 224473.5 | 1.08x | 65579 |

Per-run medians in ns/op (normal reps then witness reps): `dom_parse`
176050 / 176615.5 / 176433 and 383360 / 380615 / 378963; `dom_stringify`
166947 / 168618 / 169232 and 206643 / 208800 / 206676; `ondemand_parse`
169947.5 / 169184.5 / 168842.5 and 306805 / 302532.5 / 293509;
`ondemand_traverse` 319027 / 321102.5 / 365460.5 and 438330 / 438972.5 /
438420.5; `apply_patch` 959817.5 / 1547659.5 / 1031864 and 1338754.5 /
1157951.5 / 1758470; `validate` 249526 / 208245.5 / 150081 and 224473.5 /
244120.5 / 147629. Raw JSON lines are in
`/var/tmp/reflect-w9-refsan-bench-raw.jsonl` on the measurement host and the
normalized summary is in `/var/tmp/reflect-w9-refsan-bench-summary.json`.
These numbers measure the witness hook build only; the fused pass remains an
arithmetic prototype and does not participate in these binaries.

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
`/tmp/reflect-build/design-reflectsan-bench.log`. These historical sections
remain at revision `d935e13` on the Azure host recorded there; they are not
remeasured at `6cdfb94` because the shared build slots were unavailable in
this run.

