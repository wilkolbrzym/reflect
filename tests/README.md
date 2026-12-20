# Tests

The test suite is intentionally large and focused.

- Every test is a named `// @test <name>` marker and is registered with CTest.
- Test names start with a label: `engine`, `lexer`, `parser`, `serializer`,
  `reflection`, `style`, or `architecture`.
- Test code must remain at least 2x the library code LOC.
- A dependency-free harness lives in `test_harness.cppm` and `test_harness.cpp`.

Run everything:

```sh
ctest --preset gcc-debug
```

Run only one area:

```sh
ctest --test-dir build/gcc-debug -L parser --output-on-failure
```

CI selects labels based on changed paths; see `scripts/ci/select_tests.py`.
