# Development, tests, and CI

## Adding a format

1. Create `src/formats/<name>/` with `scanner.cppm`, `ondemand.cppm`,
   `parser.cppm`, `serializer.cppm`, `reflect.cppm`, and a `<name>.cppm`
   umbrella; add an optional `clean.cppm` only if the format has deterministic
   cleanup operations.
2. Implement a format tag with ADL hooks `format_name`, `format_parse`,
   `format_stringify` (see `reflect.engine.format`), forwarding
   `parse_options` consistently and returning structured error codes.
3. Reuse `reflect.simd` kernels and `reflect.engine` builder/reflection; the
   engine must never import a format or mention format names.
4. Add module files to the root `CMakeLists.txt`, export the umbrella through
   `src/reflect.cppm`, add tests under `tests/<domain>/` with
   `// @test <format>.*` markers, and add a benchmark registration.
5. Run `python3 scripts/ci/style_check.py` and the full test suite.

[../format-guide.md](../format-guide.md) contains a full worked example and
boundary rules.

## Benchmarks

Internal benchmarks cover DOM, on-demand, typed extraction, and SIMD kernels:

```bash
cmake -S . -B build/bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/bench --parallel
build/bench/benchmarks/reflect_bench_parse --iterations 20
build/bench/benchmarks/reflect_bench_parse --isa avx2 --json
build/bench/benchmarks/reflect_bench_ondemand --iterations 20
build/bench/benchmarks/reflect_bench_simd --mode all --json
```

The multi-ISA runner and comparison tools are documented in
`benchmarks/README.md`. The fair comparison against Glaze `v9.1.0` and
simdjson `v5.5.0` is reproducible with:

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

Results and methodology are in `benchmarks/COMPARISON.md` and summarized in
[../results.md](../results.md).

## Tests and CI

```bash
ctest --preset gcc-debug
ctest --test-dir build/gcc-debug -L 'parser|ondemand' --output-on-failure
ctest --test-dir build/gcc-debug -R '^simd\.' --output-on-failure
ctest --test-dir build/gcc-debug -L '^examples$' --output-on-failure
```

Focused test sources are organized by domain under `tests/<domain>/`
(`tests/engine/`, `tests/parser/`, `tests/ondemand/`, `tests/clean/`,
`tests/patch/`, `tests/builder/`, `tests/stream/`, `tests/architecture/`, and
so on). Tests are named with `// @test` markers and grouped by labels:
`engine`, `simd`, `lexer`, `scanner`, `ondemand`, `stream`, `validate`,
`parser`, `serializer`, `reflection`, `inheritance`, `format`, `clean`,
`builder`, `io`, `patch`, `dom_api`, `stability`, `final`, `perf_dom`,
`perf_typed`, `perf_simd`, `api`, `style`, and `architecture`.

Examples are registered with CTest as `examples.<name>` tests when both
`REFLECT_BUILD_TESTS` and `REFLECT_BUILD_EXAMPLES` are enabled. Each test
executes the example binary and checks its exit status and exact stdout against
the adjacent expected-output file. Example tests carry `examples` plus a
domain label (`basic`, `ondemand`, `typed`, `clean`, `stream`, `validate`,
`patch`, `builder`, `io`, `diagnostics`, `simd`). The CMake presets enable
tests and examples; example tests are built and run by presets and by any
configuration with `REFLECT_BUILD_EXAMPLES=ON`.

`scripts/ci/select_tests.py` maps changed paths to labels for smart CI.
Changes under `examples/` require a build and select the `examples` label
(plus the always-on `style` and `architecture` labels); changes under
`benchmarks/` require a build but select only `style` and `architecture`.
Documentation changes under `docs/`, including `docs/usage/`, do not trigger a
build. `scripts/ci/test_select_tests.py` verifies these mappings.

Pull request labels are part of the same plan and take precedence only by
adding coverage: changed files set the baseline, and labels can add suites or
force the full suite, but never remove path-selected tests. `area:*` labels add
the matching suites; `needs tests`, `regression`, `area: build`, and `type:
breaking`, `type: build`, `type: revert`, or `type: security` select the full
suite. `needs benchmark`, `type: performance`, and `area: performance` select the
performance suites and set the benchmark hint. `needs fuzzing` runs the Fuzz
workflow for 2 minutes per target on pull requests. `needs docs`, `codeql`,
`compiler:*`, `platform:*`, `priority:*`, and merge labels produce deterministic
plan outputs consumed by the `Label guidance` job; conflicting priorities select
the highest (`critical`, `high`, `medium`, `low`, `backlog`), conflicting
`merge:*` labels report `conflict`, and `do not merge` sets `hold_merge` and
`merge_when_green=false` without skipping CI. Unknown labels are ignored with a plan note.

`scripts/ci/auto_label.py` deterministically adds missing catalog labels from
changed paths and preserves existing labels. The `Auto-label pull requests`
workflow runs in the base branch context and never executes pull request code.
`scripts/ci/test_auto_label.py` verifies path mappings, Dependabot labels,
existing-label handling, and fallbacks.

`scripts/ci/style_check.py` enforces no emoji, no tabs/trailing whitespace,
modules-only library sources, format-agnostic engine/SIMD layers, umbrella
exports, and test LOC at least 2x library LOC. The `style.*` and
`architecture.*` tests enforce ASCII, line length, tabs, trailing whitespace,
and module/architecture rules.

CodeRabbit review configuration lives in
[.coderabbit.yaml](../../.coderabbit.yaml). It encodes the review policy, path
instructions, and label suggestions for custom labels from
[.github/labels.json](../../.github/labels.json). CodeRabbit is configured for
review comments and label suggestions only; it must not edit files, commit,
push, or apply fixes. Its comments, labels, and review status are advisory
only, and core or deep changes still require mandatory thorough verification
and tests.

CI workflows:

- `.github/workflows/ci.yml`: label-aware plan, label guidance, style and
  architecture checks, GCC 16 and Clang 23 builds, selected or full test suite,
  aggregate required gate.
- `.github/workflows/auto-label.yml`: deterministic path-based catalog labels
  in the base branch context without checking out pull request code.
- `.github/workflows/benchmarks.yml`: native x86 ISA matrix, AVX-512 under
  Intel SDE 10.17, QEMU x86 CPU models, native ARM64 NEON, and aggregate
  benchmark summary.
- `.github/workflows/fuzz.yml`: manual 60-minute libFuzzer runs and bounded
  2-minute runs per target on pull requests labeled `needs fuzzing`.

## Cross-compiling for AArch64 NEON

Requires a GCC 16 aarch64 cross toolchain such as
`g++-16-aarch64-linux-gnu` and `qemu-user`:

```bash
cmake -S . -B build/arm -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DREFLECT_BUILD_TESTS=OFF -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON
cmake --build build/arm --parallel
qemu-aarch64 -L /usr/aarch64-linux-gnu build/arm/benchmarks/reflect_bench_parse \
  --iterations 5
```
