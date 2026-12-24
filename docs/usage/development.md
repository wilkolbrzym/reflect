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

### Adaptive test and sanitizer budgets

`select_tests.py` derives deterministic budgets in minutes for normal build
tests, ASan, UBSan, planned ReflectSan, fuzz PR runs, and stress loops.
Budgets are caps, not test-selection cuts: a job timeout fails the step and
makes `CI gate` red; it never skips required tests or converts failure to
success. A zero budget means no build or test job runs. ReflectSan budgets are
emitted before its CI job exists so later wiring needs no planner change.

| Scope and selection | Normal | ASan | UBSan | ReflectSan | Fuzz PR per target | Stress |
| --- | --- | --- | --- | --- | --- | --- |
| docs-only | 0 | 0 | 0 | 0 | 0 | 0 |
| benchmark-only | 15 | 15 | 15 | 20 | 2 | 20 |
| tests, examples, or non-core targeted | 20 | 20 | 20 | 25 | 2 | 30 |
| core targeted | 30 | 30 | 30 | 40 | 5 | 45 |
| full selection for core or build | 40 | 40 | 40 | 50 | 5 | 60 |
| CI or tooling full | 30 | 25 | 25 | 35 | 3 | 30 |
| `priority: high` or `priority: critical` bonus | +10 | +10 | +10 | +10 | +3 | +30 |

Floors are 10 minutes for normal and sanitizer budgets, 15 for ReflectSan and
stress, and 2 for fuzz PR runs. Ceilings are 60 for normal and sanitizer, 70
for ReflectSan, 120 for stress, and 15 for fuzz. Clamping applies only to
active budgets; docs-only zero budgets stay zero. Priority bonuses also apply
only to active budgets, so a docs-only change with `priority: critical` still
schedules no build.

Precedence is deterministic:

1. Path scope uses this order, with the highest matching scope selected:
   `docs-only`, `ci`, `tooling`, `build`, `benchmark-only`, `tests`,
   `examples`, `non-core`, `core`. Unknown `src/` paths are `core`; unknown
   paths elsewhere are `non-core`. Empty or `__all__` diffs are `core` full.
2. Full selection from any path trigger or label uses the full selection row;
   `ci` and `tooling` full selections use the CI/tooling row.
3. Otherwise a build uses the core, benchmark-only, or targeted row;
   docs-only changes with label-driven suites use the targeted row.
4. `priority: high` or `priority: critical` adds the bonus after the row is
   chosen. Conflicting priority labels select the highest priority and add a
   `label_notes` entry. Medium, low, and backlog priorities add nothing.
5. Every active budget is clamped to its floor and ceiling.

`area:*` and `type:*` labels affect budgets only through selection (added
suites or full suite). `needs tests` selects full; `needs fuzzing` activates
the fuzz budget (2 minutes on docs-only or other non-build plans) and is
otherwise reflected by the scope row. `compiler:*` and `platform:*` labels are
matrix hints and explicitly do not change test budgets; they are reported in
`budget_reasons`. Unknown labels are ignored with a `label_notes` entry.

`select_tests.py` emits `scope`, `selection`, `budget_row`, `budgets` JSON,
flat `budget_*` keys, `budget_reasons`, `job_timeout_minutes` JSON, and flat
`job_timeout_*` keys. Job timeout ceilings are the selected test budget plus
20 minutes for setup, install, configure, and build. The `plan` job writes the
chosen budgets and reasons to the step summary; the test, sanitize, and arm64
jobs use the emitted timeouts, including a step-level `timeout` that annotates
and fails a budget breach. The fail-closed `CI gate` verifies the executed
scope, selection, budget row, per-kind budgets, and job timeout ceilings
against the trusted manifest budget model; missing, malformed, stale, or
mismatched metadata fails the gate.

Fuzz and Sanitizer stress consume the same manifest-derived budgets through
`scripts/ci/workflow_budget.py` and explicit plan contracts recorded under
`budgets.workflows` in `.github/ci_manifest.json`. Label-triggered Fuzz runs
compute a pull request plan with `select_tests.py`, require `run_fuzzing=true`,
and validate `budget_fuzz`, `job_timeout_fuzz`, and the JSON budget/timeout
outputs before running; a missing, malformed, inconsistent, or out-of-bounds
budget fails the plan job. Manual Fuzz keeps the 60-minute default per target
with a 120-minute maximum, computed through the same validator. The
dispatch-only Sanitizer stress workflow runs a full-suite selector plan and
validates `budget_stress` and `job_timeout_stress`; its `duration_minutes`
input defaults to 60 with a 120-minute maximum, and the job timeout ceiling is
always the selected budget plus the manifest setup allowance. Stress accepts
exit code 124 only when the loop reaches its own budget deadline; early timeout
signals and test failures are red. ReflectSan budget wiring remains pending
until a ReflectSan CI job exists. `scripts/ci/test_workflow_budget.py` covers
the parser, validation, dispatch overrides, manifest drift, and CLI paths.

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
  architecture checks, GCC 16 and Clang 23 builds, selected or full test suite
  with adaptive budgets and timeout ceilings, and the required `CI gate` job.
  The gate runs `scripts/ci/ci_gate.py`, which reads the trusted base-branch
  `.github/ci_manifest.json`, recomputes the required plan from live labels and
  changed files, verifies the exact pull request head, completed job results,
  and emitted budget/timeout metadata, and enforces mandatory type/area labels
  and merge policy labels. Skipped, cancelled, timed-out, neutral, missing,
  stale, or superseded expectations fail the gate.
  `scripts/ci/test_ci_gate.py` covers the gate and manifest rules.
- `.github/workflows/auto-label.yml`: deterministic path-based catalog labels
  in the base branch context without checking out pull request code.
- `.github/workflows/benchmarks.yml`: native x86 ISA matrix, AVX-512 under
  Intel SDE 10.17, QEMU x86 CPU models, native ARM64 NEON, and aggregate
  benchmark summary.
- `.github/workflows/fuzz.yml`: label-triggered libFuzzer runs with validated
  adaptive `budget_fuzz`/`job_timeout_fuzz` bounds and manual 60-minute
  dispatches validated through the same plan contract.
- `.github/workflows/stress.yml`: dispatch-only full-suite ASan+UBSan stress
  loops with validated `budget_stress`/`job_timeout_stress` bounds, a
  60-minute default, and a 120-minute maximum.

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
