# Tests

## Layout

Tests are grouped into domain subfolders under `tests/`. Test files keep the
`test_*.cpp` prefix, so the build discovers every test recursively.

```text
tests/
  CMakeLists.txt          # test executable, module set, recursive marker discovery
  README.md
  framework/              # dependency-free harness and test runner entry point
    test_harness.cpp
    test_harness.cppm
    test_main.cpp
  architecture/           # module boundaries, umbrella exports, style rules
    test_architecture.cpp
  engine/                 # engine core, neutral format contract, reflection
    test_engine.cpp
    test_format.cpp
    test_reflection.cpp
    test_reflection_inheritance.cpp
  simd/                   # SIMD kernels and performance checks
    test_simd.cpp
    test_perf_simd.cpp
  parser/                 # lexer, parser, serializer, DOM performance
    test_lexer.cpp
    test_parser.cpp
    test_serializer.cpp
    test_perf_dom.cpp
  scanner/                # scanner behavior
    test_scanner.cpp
  ondemand/               # on-demand parsing, typed perf, DOM helpers
    test_ondemand.cpp
    test_perf_typed.cpp
    test_dom_api.cpp
  clean/                  # deterministic cleanup and edges
    test_clean.cpp
    test_clean_edge.cpp
  builder/                # builder and file I/O
    test_builder.cpp
    test_io.cpp
  stream/                 # stream parsing and validation
    test_stream.cpp
    test_validate.cpp
  patch/                  # RFC 6902 patch and diff
    test_patch.cpp
  dom/                    # padded input types and stateful DOM parser facade
    test_dom.cpp
  api/                    # public API and edge cases
    test_api_modern.cpp
    test_api_edge.cpp
  stability/              # stability and final edge coverage
    test_stability.cpp
    test_final_edge.cpp
  conformance/            # repository and JSON conformance checks
    test_conformance.cpp
    test_json_corpus.cpp
    json_corpus/          # deterministic JSON input corpus and expectations
```

The test suite is intentionally large and focused.

- Every test is a named `// @test <name>` marker and is registered with CTest.
- Test names start with a suite label: `engine`, `simd`, `scanner`,
  `ondemand`, `stream`, `validate`, `lexer`, `parser`, `serializer`,
  `reflection`, `inheritance`, `format`, `clean`, `builder`, `io`, `patch`,
  `dom_api`, `dom`, `stability`, `final`, `perf_dom`, `perf_typed`,
  `perf_simd`, `api`, `style`, `architecture`, or `conformance`.
- Test code must remain at least 2x the library code LOC.
- A dependency-free harness lives in `framework/test_harness.cppm` and
  `framework/test_harness.cpp`; `framework/test_main.cpp` parses runner flags.
- Architecture tests check module files, umbrella exports, format-agnostic
  engine/SIMD boundaries, cross-format isolation, and source style rules.
- `test_format.cpp` defines a small in-test key=value format and verifies the
  format contract, generic adapters, typed roundtrips, options, and offsets.
- `test_clean.cpp` and `test_clean_edge.cpp` cover deterministic JSON cleanup
  (minify, pretty, canonical, prune, merge, fingerprint, shape).
- `test_dom.cpp` covers `reflect.json.dom` (`padded_string` owning/reuse
  semantics and padding contract, `padded_string_view` borrowing, stateful
  parser reuse/options/error parity, `parse_borrowed` zero-copy lifetime and
  error parity, `parse_into`/`parse_into_borrowed` slot reuse, `parse_many`,
  validation helpers, large inputs, and edge cases).
- `test_stream.cpp` covers `reflect.json.stream` (`parse_many`, stream formats,
  lazy range iteration, source offsets, per-document diagnostics, typed and
  owning streams).
- `test_validate.cpp` covers `reflect.json.validate` (`validate`, `is_valid`,
  stream validation, and the top-level clean convenience wrappers).
- `test_reflection.cpp` covers flat ADL reflection breadth, metadata dispatch,
  string_view lifetime, conversion errors, maps/fixed sequences, and enums.
- `test_reflection_inheritance.cpp` covers `reflect_bases` inheritance:
  single/multiple/multilevel/virtual/non-virtual/mixed-access/private/repeated
  base handling, hollow bases, diamonds, nested containers, compile-time
  duplicate traits/static_asserts and runtime duplicate rejection, string_view
  trait propagation, and DOM/on-demand/builder/get_path parity including
  containers and enums.
- `test_builder.cpp` covers `reflect.json.builder` (fluent objects, arrays,
  scalars, generic reflection values, duplicate-key policies, sticky misuse
  errors, depth limits, serialization options, and deterministic large builds).
- `test_io.cpp` covers `reflect.json.io` (binary-safe text file helpers,
  `parse_file` with parse options and parser error parity, `write_file` for
  documents and values, deterministic overwrite, and filesystem failures).
- `test_api_modern.cpp` and `test_api_edge.cpp` cover error codes, parse and
  write options, pointer lookup, reflection paths, and on-demand lookups.
- `test_patch.cpp` covers `reflect.json.patch` (all RFC 6902 operations,
  pointer syntax/validation order, error codes/messages/paths, atomicity,
  deterministic `diff`/`diff_json`, RFC 6902 examples, and diff roundtrip
  properties).
- `test_dom_api.cpp` covers DOM parity helpers (`is_scalar`, `number_type`,
  `is_negative`, `get_array`/`get_object`, checked scalar getters, and
  `count_elements` composition with path lookup).
- `test_stability.cpp` and `test_final_edge.cpp` cover audit and stability
  regressions across scanner/parser/reflection/serializer/clean/ondemand,
  lenient UTF-8 and duplicate-policy interactions, depth hard caps, direct
  typed fallback, compact buffers, and builder/io/stream/validate edges.
- `test_final_edge.cpp` also exercises boundary parity, tape invariants, SIMD
  tails/forced ISA differentials, and large-document roundtrips.

Run everything:

```sh
ctest --preset gcc-debug
```

Run only one area:

```sh
ctest --test-dir build/gcc-debug -L 'parser|scanner' --output-on-failure
```

Run a specific test with the harness:

```sh
build/gcc-debug/tests/reflect_tests --filter format.
```

Run only a focused suite by label:

```sh
ctest --test-dir build/gcc-debug -L format --output-on-failure
```

CI selects labels based on changed paths; see `scripts/ci/select_tests.py`.
Label dependencies expand related areas, for example SIMD changes select
SIMD, scanner, on-demand, parser, serializer, reflection, and format tests.


## Fuzzing and long-running stress

Fuzz targets live in `tests/fuzz/` and are built with `REFLECT_BUILD_FUZZERS=ON`
under Clang libFuzzer. The 60-minute `Fuzz` workflow runs all five targets
(`fuzz_beve`, `fuzz_json_dom_clean`, `fuzz_json_ondemand`,
`fuzz_json_stream_patch`, `fuzz_json_typed_builder`) with ASan+UBSan on all
runner cores; `stress.yml`
runs two 60-minute full-suite ASan+UBSan loops (Clang 23 and GCC 16).

## Repository conformance

- `tests/conformance/test_conformance.cpp` checks repository conformance:
  CMake module/test manifests, unique `@test` markers, fuzz targets and
  workflows, mandatory PR labels, module documentation coverage, CMake build
  presets, deterministic library sources (no entropy/time APIs or heuristic
  functions), and the CI compiler/sanitizer matrix.
- `tests/conformance/test_json_corpus.cpp` and
  `tests/conformance/json_corpus/` run the deterministic JSON conformance
  corpus across DOM, DOM facade, on-demand, scanner/validation, clean/stream,
  typed, and builder surfaces with exact accept/reject outcomes, diagnostic
  codes, and byte offsets. The corpus README documents provenance and the
  Apache-2.0 license; `manifest.tsv` and `policies.tsv` hold default and option
  expectations.
- Python self-tests in `scripts/ci/test_select_tests.py`,
  `scripts/ci/test_style_check.py`, and
  `scripts/ci/test_conformance_check.py` exercise the CI selector, style, and
  conformance rules deterministically; `scripts/ci/conformance_check.py` runs
  repository invariants locally and on every pull request.

Run local repository conformance checks:

```sh
python3 scripts/ci/style_check.py
python3 scripts/ci/conformance_check.py
python3 scripts/ci/test_style_check.py
python3 scripts/ci/test_conformance_check.py
python3 scripts/ci/test_select_tests.py
```
