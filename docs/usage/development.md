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
5. Register a `format: <name>` label in `.github/labels.json`,
   `scripts/ci/select_tests.py` (`FORMAT_LABEL_TESTS`), and
   `.github/ci_manifest.json` (`labels.format_suites`); the conformance check
   fails if a `src/formats/<name>/` directory has no matching label mapping.
6. Run `python3 scripts/ci/style_check.py` and the full test suite.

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

## Installed package

The build installs a CMake configuration package for external projects that
consume Reflect through `find_package(Reflect CONFIG REQUIRED)`. Build and
install with GCC 16:

```bash
cmake -S . -B build/gcc-install -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=gcc-16 \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/gcc-install --parallel
cmake --install build/gcc-install --prefix "$HOME/.local/reflect"
```

Clang 23 uses the same steps with `clang-23` and `clang++-23`:

```bash
cmake -S . -B build/clang-install -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang-23 \
  -DCMAKE_CXX_COMPILER=clang++-23 \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/clang-install --parallel
cmake --install build/clang-install --prefix "$HOME/.local/reflect"
```

`CMakeLists.txt` uses `GNUInstallDirs`; `--prefix` overrides
`CMAKE_INSTALL_PREFIX` for the install step (the default prefix is the
platform CMake default, usually `/usr/local`). The install tree places the
`reflect` library under `${CMAKE_INSTALL_LIBDIR}`, the CMake package files and
module interface units under `${CMAKE_INSTALL_LIBDIR}/cmake/Reflect`, and,
when ReflectSan is enabled (`-DREFLECTSAN_ENABLE=ON` or
`-DREFLECTSAN_WITNESS=ON`), `reflectsan_rt.h` under
`${CMAKE_INSTALL_INCLUDEDIR}` plus the `reflectsan_rt` static library under
`${CMAKE_INSTALL_LIBDIR}`.

An external project uses the installed package as follows (`main.cpp` uses
the umbrella module):

```cmake
cmake_minimum_required(VERSION 4.0)
project(reflect_consumer LANGUAGES CXX)

find_package(Reflect CONFIG REQUIRED)

add_executable(reflect_consumer main.cpp)
target_link_libraries(reflect_consumer PRIVATE reflect::reflect)
```

```cpp
#include <string>
import reflect;

int main() {
  const std::string input = R"({"name":"Alice","age":30})";
  auto doc = reflect::json::parse(input);
  return doc && doc->root()["name"].as_string() == "Alice" &&
                 doc->root()["age"].as_int64() == 30
             ? 0
             : 1;
}
```

Configure and build the consumer with GCC 16 or Clang 23:

```bash
cmake -S consumer -B consumer/build-gcc -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_PREFIX_PATH="$HOME/.local/reflect"
cmake --build consumer/build-gcc --parallel

cmake -S consumer -B consumer/build-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=clang++-23 \
  -DCMAKE_PREFIX_PATH="$HOME/.local/reflect"
cmake --build consumer/build-clang --parallel
```

`CMAKE_PREFIX_PATH` points `find_package` at the install prefix; passing
`-DReflect_DIR=<prefix>/lib/cmake/Reflect` selects the package directory
directly. The package exports two targets:

- `reflect::reflect` provides the library together with the installed C++26
  module file set and the public `cxx_std_26` compile feature. Consumers need
  CMake 4.0 or newer with C++ module scanning and a compiler that supports
  named modules. Warning flags and `-Werror` from
  `REFLECT_WARNINGS_AS_ERRORS` stay private to the Reflect build and are not
  usage requirements. Build-dependent public options are exported: GCC 16
  builds carry `-fno-builtin-memcpy`, `REFLECT_ENABLE_AVX2_MODULES=ON` carries
  `-mavx2`, and ReflectSan builds carry the matching `REFLECTSAN_*` compile
  definitions.
- `reflect::reflectsan_rt` is installed only when `REFLECTSAN_ENABLE=ON` or
  `REFLECTSAN_WITNESS=ON`. It is the standalone C ABI static library built as
  C++17 without modules and without linking `reflect`; linking the target adds
  the installed include directory that provides `reflectsan_rt.h`. A C
  consumer project should enable both C and C++ (`project(... LANGUAGES C CXX)`)
  so CMake selects the C++ linker for the static runtime.

`conformance.cmake.install_package` verifies the installed package in CTest:
it installs the current build tree into a temporary prefix, configures and
builds a consumer that imports `reflect` from the installed package, builds
the C ABI consumer when `reflectsan_rt` is installed, runs both executables,
and checks that exported warning flags stay private.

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
`builder`, `io`, `patch`, `dom`, `dom_api`, `stability`, `final`, `perf_dom`,
`perf_typed`, `perf_simd`, `api`, `style`, and `architecture`.

Examples are registered with CTest as `examples.<name>` tests when both
`REFLECT_BUILD_TESTS` and `REFLECT_BUILD_EXAMPLES` are enabled. Each test
executes the example binary and checks its exit status and exact stdout against
the adjacent expected-output file. Example tests carry `examples` plus a
domain label (`basic`, `ondemand`, `typed`, `clean`, `stream`, `validate`,
`patch`, `builder`, `io`, `diagnostics`, `simd`). The CMake presets enable
tests and examples; example tests are built and run by presets and by any
configuration with `REFLECT_BUILD_EXAMPLES=ON`.

The default build keeps the scanner `__AVX2__` fast-path blocks disabled so
x86 binaries remain portable. Configure with
`-DREFLECT_ENABLE_AVX2_MODULES=ON` on an AVX2 x86 host to compile the reflect
target (including `src/formats/json/scanner.cppm` and
`src/formats/json/parser.cppm`) and its dependents with `-mavx2`; the
`GCC 16` Debug CI job builds a second configuration with this option and runs
the `scanner` and `parser` CTest suites to exercise the AVX2 event writer and
number validator.

`scripts/ci/select_tests.py` maps changed paths to labels for smart CI.
Code changes under `examples/` require a build and select the `examples` label
(plus the always-on `style` and `architecture` labels); code changes under
`benchmarks/` require a build but select only `style` and `architecture`.
Markdown documentation files under `src/`, `benchmarks/`, `tests/`, and
`examples/` are docs-only and do not trigger a build. Changes under
`tests/framework/` require a full build with `build` scope. Documentation
changes under `docs/`, including `docs/usage/`, do not trigger a build.
`scripts/ci/test_select_tests.py` verifies these mappings.

Pull request labels are part of the same plan and take precedence only by
adding coverage: changed files set the baseline, and labels can add suites or
force the full suite, but never remove path-selected tests. `area:*` labels add
the matching suites; `needs tests`, `regression`, `area: build`, and `type:
breaking`, `type: build`, `type: revert`, or `type: security` select the full
suite. `needs benchmark`, `type: performance`, and `area: performance` select the
performance suites and set the benchmark hint. `needs fuzzing` runs the Fuzz
workflow for pull requests with the adaptive per-target budget described below
(2 minutes for non-build, benchmark-only, or targeted plans, 3 for CI or
tooling full plans, and 5 for core-targeted or full-core-build plans;
`priority: high` or `priority: critical` adds 3 minutes, with a 10-minute
ceiling). `needs reflectsan` selects the sanitize suite and requires a build
with a positive ReflectSan budget, so the opt-in ReflectSan workflow runs even
for documentation-only pull requests; without the label, docs-only changes
keep their docs-only plan. `needs docs`, `codeql`, `compiler:*`, `platform:*`,
`priority:*`, and merge labels produce deterministic plan outputs consumed by
the `Label guidance` job; conflicting priorities select the highest
(`critical`, `high`, `medium`, `low`, `backlog`), conflicting `merge:*` labels
report `conflict`, and `do not merge` sets `hold_merge` and
`merge_when_green=false` without skipping CI. Unknown labels are ignored with
a plan note.

Format-only changes under `src/formats/<name>/` select that format's suites
plus the shared engine contract tests (`format`), while engine contract
changes in `src/engine/format.cppm`, `src/engine/reflection.cppm`, and
`src/format/format.cppm` select every format suite. The `format: json` label
selects the JSON format suites and engine contract tests;
`format: test-frontend` selects the in-test second format frontend and shared
contract tests. Each format-scoped label stays isolated from unrelated format
suites, combinations union deterministically, and unknown or unsupported
`format:*` labels are ignored with a plan note. `scripts/ci/test_select_tests.py`
and `scripts/ci/conformance_check.py` enforce the catalog, manifest, selector
parity, and engine-boundary contract.

The `Automerge` workflow consumes the same `CI gate` result for eligible pull
requests labeled `merge when green`. It serializes merges, requires the branch
to be current and conflict-free with a `CLEAN` merge state, and requires the
latest `CI gate` check and job to be completed successfully on the exact head
commit before squash-merging and deleting the branch. Branches behind `main`
are updated with the dedicated `AUTOMERGE_UPDATE_TOKEN` credential and must
pass the full gate again on the new head; docs-only pull requests use the same
gate. See [../automerge.md](../automerge.md) for the contract, queue ordering,
update credential split, retry/backoff rules, and recovery steps.

### Adaptive test and sanitizer budgets

`select_tests.py` derives deterministic budgets in minutes for normal build
tests, ASan, UBSan, ReflectSan, fuzz PR runs, and stress loops. Budgets are
caps, not test-selection cuts: a job timeout fails the step and makes `CI gate`
red; it never skips required tests or converts failure to success. A zero
budget means no build or test job runs.

| Scope and selection | Normal | ASan | UBSan | ReflectSan | Fuzz PR per target | Stress |
| --- | --- | --- | --- | --- | --- | --- |
| docs-only | 0 | 0 | 0 | 0 | 0 | 0 |
| benchmark-only | 5 | 5 | 5 | 15 | 2 | 20 |
| tests, examples, or non-core targeted | 5 | 10 | 10 | 20 | 2 | 30 |
| core targeted | 10 | 15 | 15 | 30 | 5 | 45 |
| full selection for core or build | 15 | 15 | 15 | 40 | 5 | 60 |
| CI or tooling full | 10 | 15 | 15 | 40 | 3 | 30 |
| `priority: high` or `priority: critical` bonus | +5 | +5 | +5 | +10 | +3 | +30 |

The docs-only row above is unlabelled; a docs-only plan carrying
`needs fuzzing` uses the 2-minute fuzz floor.

Floors are 5 minutes for normal and sanitizer budgets, 10 for ReflectSan, 15
for stress, and 2 for fuzz PR runs. Ceilings are 20 for normal and sanitizer,
60 for ReflectSan, 120 for stress, and 10 for fuzz. Clamping applies only to
active budgets; docs-only zero budgets stay zero unless `needs fuzzing`
activates the 2-minute fuzz floor. Priority bonuses also apply only to active
budgets, so a docs-only change with `priority: critical` alone still schedules
no build. Measurements and the rules used to calibrate these values
are recorded under [Budget calibration](#budget-calibration).

Precedence is deterministic:

1. Path scope uses this order, with the highest matching scope selected:
   `docs-only`, `ci`, `tooling`, `build`, `benchmark-only`, `tests`,
   `examples`, `non-core`, `core`. Unknown `src/` paths are `core`; unknown
   paths elsewhere are `non-core`. Empty or `__all__` diffs are `core` full.
2. Full selection from any path trigger or label uses the full selection row;
   `ci` and `tooling` full selections use the CI/tooling row.
3. Otherwise a build uses the core, benchmark-only, or targeted row;
   docs-only changes with label-driven suites use the targeted row, and
   non-build plans use the docs-only row.
4. `priority: high` or `priority: critical` adds the bonus after the row is
   chosen. Conflicting priority labels select the highest priority and add a
   `label_notes` entry. Medium, low, and backlog priorities add nothing.
5. Every active budget is clamped to its floor and ceiling.

`area:*` and `type:*` labels affect budgets only through selection (added
suites or full suite). `needs tests` selects full; `needs fuzzing` activates
the fuzz budget (2 minutes on docs-only or other non-build plans) and is
otherwise reflected by the scope row. `needs benchmark` selects the performance
suites and the benchmark hint through the same label-driven targeted build row.
`needs reflectsan` selects the sanitize suite and requires a build, so its
docs-only plans use the targeted row with a positive `budget_reflectsan`.
`compiler:*` and `platform:*` labels are
matrix hints and explicitly do not change test budgets; they are reported in
`budget_reasons`. Unknown labels are ignored with a `label_notes` entry.

`select_tests.py` emits `scope`, `selection`, `budget_row`, `budgets` JSON,
flat `budget_*` keys, `budget_reasons`, `job_timeout_minutes` JSON, and flat
`job_timeout_*` keys. Job timeout ceilings are computed per build/test phase:
each phase contributes its selected test budget (the largest budget when
multiple kinds share a test run) plus 20 minutes for setup, install,
configure, and build. Single-phase jobs use that formula directly; the
sanitize job builds and tests both the ASan+UBSan and ReflectSan
configurations, so its ceiling is
`max(budget_asan, budget_ubsan) + budget_reflectsan + 2 * 20` minutes. The
manifest records phases as a flat kind list for single-phase jobs and a list
of phase lists for `sanitize`. The `plan` job writes the chosen budgets and
reasons to the step summary; the test, sanitize, and arm64 jobs use the
emitted timeouts, including a step-level `timeout` that annotates and fails a
budget breach. The sanitize job configures and builds a Release ReflectSan
witness configuration for each compiler and runs the selected suite plus the
sanitize suite under `budget_reflectsan`; its job timeout ceiling uses
`job_timeout_sanitize`, which covers both test budgets and both setup/build
allowances. The opt-in ReflectSan workflow keeps using
`job_timeout_reflectsan` for its single-phase jobs. The fail-closed `CI gate`
verifies the executed scope, selection, budget row, per-kind budgets, and job
timeout ceilings against the trusted manifest budget model; missing,
malformed, stale, or mismatched metadata fails the gate.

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
signals and test failures are red. The opt-in ReflectSan workflow validates the
selected budget as a positive plan output, sets the job timeout ceiling from
`job_timeout_reflectsan`, and enforces the same step-level timeout. Its jobs
live in a separate workflow so the fail-closed `CI gate` job contract stays
unchanged. `scripts/ci/test_workflow_budget.py` covers the parser, validation,
dispatch overrides, manifest drift, and CLI paths.

#### Budget calibration

The budget tables were calibrated on 2026-12-24 from measured repository
baseline timings. Measurements combine successful GitHub Actions CI runs on
Ubuntu 24.04 runners (4 vCPU) with one clean local GCC 16 Debug build and full
CTest run on the same tree:

| Measurement | Baseline |
| --- | --- |
| Full suite, 1294 focused tests, GCC 16 Debug (CI run 51522427733, commit 758b346) | 16.8 s |
| Full suite, 1294 focused tests, Clang 23 Debug (same run) | 24.5 s |
| Full suite, 1294 focused tests, GCC 16 Release (same run) | 8.9 s |
| Full suite, 1294 focused tests, Clang 23 Release (same run) | 9.9 s |
| Full suite, 1294 focused tests, GCC 16 ARM64 Debug (same run) | 26.9 s |
| Full suite, 1294 focused tests, Clang 23 ASan+UBSan (same run) | 106.6 s |
| Full suite, 1294 focused tests, GCC 16 ASan+UBSan (same run) | 300.0 s |
| Full suite, 1651 focused tests, GCC 16 ASan+UBSan (run 52526758665) | 484.0 s |
| Full suite, 1343 focused tests, GCC 16 Debug (local clean configure/build/ctest; build 179 s, CTest 85.7 s) | 85.7 s |
| Recent main CI targeted test steps (8 push runs) | 6-32 s normal, 72-300 s sanitizer |
| Recent main CI build and install overhead per job | 1.5-5.2 min |
| Label-triggered Fuzz run, 4 targets at 2 min each (run 51579196934) | 121-122 s per target; build 26-46 s |
| Manual Sanitizer stress runs, 60 min budget (runs 51369046365, 51343336701, 51323265322) | 61-65 min job time, success at deadline |
| ReflectSan `full` witness Release build, GCC 16, all tests and tools (local shared 4 vCPU host, 2026-12-24) | 1675.9 s (27.9 min) build; reflect core library 2.0 min |
| ReflectSan witness overhead over normal Release, 2026-12-25 matrix (revision cfda1b1; docs/design/reflectsan-benchmark.md) | 1.08-2.16x overall; 1.23-2.16x on parse/ondemand workloads |

Calibration rules:

- Normal budgets: the slowest measured full-suite run is 85.7 s locally with
  1343 tests and 26.9 s on CI. The 5-minute floor is at least 3.5x the slowest
  full-suite measurement and bounds every targeted selection; targeted and
  benchmark-only rows use the floor, core-targeted uses 10 minutes,
  full-core-build uses 15 minutes, CI/tooling full uses 10 minutes, and the
  high/critical priority bonus adds 5 minutes within the 20-minute ceiling
  (about 14x the local baseline).
- Sanitizer budgets: the slowest measured full-suite run is 484.0 s (GCC 16
  ASan+UBSan, 8.1 minutes), and a slower runner exceeded the 10-minute cap
  after 1633/1651 tests in run 52508740337. Targeted rows use 10 minutes,
  core-targeted, full, and CI/tooling full rows use 15 minutes (about 1.9x
  the slowest measured full-suite run), benchmark-only uses the 5-minute floor
  (one measured full-suite pass), the priority bonus adds 5 minutes, and the
  20-minute ceiling caps boosted plans at about 2.5x.
- Fuzz PR budgets: a 2-minute target run measured 121-122 s wall time with a
  26-46 s build. The floor is 2 minutes, matching that run; non-build plans use
  the floor when `needs fuzzing` is present, benchmark-only and targeted rows
  use 2 minutes, CI/tooling full uses 3 minutes, core/full rows use 5 minutes,
  the high/critical bonus adds 3 minutes, and the 10-minute ceiling bounds PR
  plans. Manual dispatches keep the 60-minute default and 120-minute maximum.
- Stress budgets: measured 60-minute dispatch runs completed successfully at
  their deadline in 61-65 minute jobs. Rows are 20/30/45/60 minutes
  (4x/6x/9x/12x the measured 5-minute full sanitizer pass), the floor is 15
  minutes (3x a pass), the ceiling is 120 minutes matching the manual maximum,
  the priority bonus adds 30 minutes within the ceiling, and manual dispatches
  keep the 60-minute default and 120-minute maximum.
- ReflectSan witness builds run in the sanitize matrix under
  `budget_reflectsan`; the sanitize job ceiling uses `job_timeout_sanitize`
  and sums the sanitizer test budget, the ReflectSan test budget, and a
  20-minute setup/build allowance for each of the two phases. The measured
  full witness Release build took 27.9 min on the shared 4 vCPU host, while
  the existing normal full-suite CTest baselines are 85.7 s locally and
  8.9-24.5 s on CI; witness overhead is 1.08-2.16x overall and 1.23-2.16x on
  parse/ondemand workloads (docs/design/reflectsan-benchmark.md, revision
  cfda1b1). The 10-minute floor is about 7x the slowest normal full-suite
  local baseline and bounds targeted selections; rows are 15/20/30/40/40
  minutes (benchmark-only, targeted, core-targeted, full, CI/tooling full).
  The resulting sanitize ceilings are 60/70/85/95/95 minutes; both full rows
  are 15 + 40 + 40 = 95 minutes and the priority bonus raises the ceiling to
  110 minutes, giving both builds and both test suites independent headroom.
  Slow GCC runners measured 28.7-38.8 minute sanitizer builds followed by
  8.7-10.3 minute sanitizer tests before entering the ReflectSan build, so
  the single-phase ceiling previously used for the sanitize job (45-60
  minutes) cancelled jobs inside the second build. The two-phase ceiling
  keeps the per-step test budgets unchanged and only extends the job hang
  guard. The maximum PR job timeout ceiling is 110 minutes.

`scripts/ci/auto_label.py` deterministically adds missing catalog labels from
changed paths and preserves existing labels. Markdown files under `src/`,
`benchmarks/`, `tests/`, and `examples/` receive `area: docs` labels instead of
source, benchmark, test, or example labels. Example sources, expected outputs,
and CMake helpers under `examples/` also map to `area: docs` and infer
`type: docs`; `NOTICE` maps to `area: docs` with `type: docs`.
`src/format/`, `src/sanitize/`, and `runtime/` map to `area: api`, while
`tools/` maps to `area: tooling`. `.github/ci_manifest.json` and
`.github/release-policy.json` map to `area: ci` with `type: ci`;
`.gitignore` and `.gitattributes` map to `area: repo` with `type: chore`. The
`Auto-label pull requests` workflow runs in the base branch context and never
executes pull request code. `scripts/ci/test_auto_label.py` verifies path
mappings, Dependabot labels, existing-label handling, fallbacks, and that every
tracked path maps to at least one catalog area or type label.

`scripts/ci/style_check.py` enforces no emoji, no tabs/trailing whitespace,
modules-only library sources, format-agnostic engine/SIMD layers, umbrella
exports, and test LOC at least 2x library LOC. The `style.*` and
`architecture.*` tests enforce ASCII, line length, tabs, trailing whitespace,
and module/architecture rules.

CI workflows:

- `.github/workflows/ci.yml`: label-aware plan, label guidance, style and
  architecture checks, GCC 16 and Clang 23 builds, selected or full test suite
  with adaptive budgets and timeout ceilings, ReflectSan witness builds and
  sanitize tests in the sanitize matrix, and the required `CI gate` job.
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
  benchmark summary; path filters exclude markdown documentation under `src/`
  and `benchmarks/`.
- `.github/workflows/fuzz.yml`: label-triggered libFuzzer runs with validated
  adaptive `budget_fuzz`/`job_timeout_fuzz` bounds and manual 60-minute
  dispatches validated through the same plan contract.
- `.github/workflows/stress.yml`: dispatch-only full-suite ASan+UBSan stress
  loops with validated `budget_stress`/`job_timeout_stress` bounds, a
  60-minute default, and a 120-minute maximum.
- `.github/workflows/reflectsan.yml`: opt-in ReflectSan evidence, triggered by
  the `needs reflectsan` pull request label or manual dispatch (`suite=full`
  or `suite=selected`). It runs Clang 23 `full`, Clang 23 `fuzz` with
  `REFLECT_BUILD_FUZZERS=ON` and deterministic seed smoke runs, and a GCC 16
  witness-only sanitize job, all under `budget_reflectsan` and
  `job_timeout_reflectsan`, and uploads `reflectsan.report.v1` JSON, replay
  artifacts, and the sorted site manifest. Documentation-only pull requests
  carrying `needs reflectsan` still select a sanitize build with a positive
  ReflectSan budget so this workflow runs. Keeping these jobs out of `ci.yml`
  preserves the fail-closed gate's trusted base-manifest job set.

## Cross-compiling for AArch64 NEON

Requires a GCC 16 aarch64 cross toolchain such as
`aarch64-linux-gnu-gcc-16` and `aarch64-linux-gnu-g++-16` (or
`gcc-16-aarch64-linux-gnu`/`g++-16-aarch64-linux-gnu`), plus `qemu-user`.
The toolchain selects matching C and C++ drivers, honors `AARCH64_CC` and
`AARCH64_CXX`, and rejects GCC 14 and older with a configure error:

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
