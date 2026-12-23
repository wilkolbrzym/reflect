# Tests

The test suite is intentionally large and focused.

- Every test is a named `// @test <name>` marker and is registered with CTest.
- Test names start with a suite label: `engine`, `simd`, `scanner`,
  `ondemand`, `stream`, `validate`, `lexer`, `parser`, `serializer`,
  `reflection`, `inheritance`, `format`, `clean`, `builder`, `io`, `patch`,
  `dom_api`, `stability`, `final`, `perf_dom`, `perf_typed`, `perf_simd`,
  `api`, `style`, or `architecture`.
- Test code must remain at least 2x the library code LOC.
- A dependency-free harness lives in `test_harness.cppm` and `test_harness.cpp`.
- Architecture tests check module files, umbrella exports, format-agnostic
  engine/SIMD boundaries, cross-format isolation, and source style rules.
- `test_format.cpp` defines a small in-test key=value format and verifies the
  format contract, generic adapters, typed roundtrips, options, and offsets.
- `test_clean.cpp` and `test_clean_edge.cpp` cover deterministic JSON cleanup
  (minify, pretty, canonical, prune, merge, fingerprint, shape).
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
