# Examples

Runnable examples of the public modules, organized by feature domain. Every
example links `reflect::reflect`, imports `reflect`, and is registered as a
CTest test (`examples.<name>`) that runs the binary and verifies its exit
status and exact expected output against the adjacent `*.expected` file.

| Domain | Source | CTest test | Demonstrates |
| --- | --- | --- | --- |
| `basic/` | `basic/dom.cpp` | `examples.dom` | DOM parse, value access, checked lookup, compact and sorted pretty output |
| `ondemand/` | `ondemand/ondemand.cpp` | `examples.ondemand` | Lazy access, iteration, JSON Pointer, unsigned numbers, owning document |
| `typed/` | `typed/reflection.cpp` | `examples.reflection` | `reflect_fields`, `reflect_enum`, `reflect_bases`, parse and stringify |
| `clean/` | `clean/clean.cpp` | `examples.clean` | Minify, pretty, canonical, prune, merge, fingerprint, shape |
| `stream/` | `stream/stream.cpp` | `examples.stream` | NDJSON iteration, owning stream, typed stream |
| `validate/` | `validate/validate.cpp` | `examples.validate` | `validate`, `is_valid`, `validate_many`, `is_valid_many` |
| `patch/` | `patch/patch.cpp` | `examples.patch` | `apply_patch`, `diff_json`, semantic conflict error |
| `builder/` | `builder/builder.cpp` | `examples.builder` | Fluent `json::builder`, `value<T>`, `str()`, low-level `engine::builder` |
| `io/` | `io/io.cpp` | `examples.io` | `parse_file`, `write_file`, text file helpers, filesystem error |
| `diagnostics/` | `diagnostics/errors.cpp` | `examples.errors` | Error codes, line/column/byte diagnostics, paths, `format_error` |
| `simd/` | `simd/simd.cpp` | `examples.simd` | ISA override, block masks, scans, fast integer parsing |

## Build and run

The CMake presets enable examples and tests:

```bash
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug -L '^examples$' --output-on-failure
```

Run one domain label or one example test:

```bash
ctest --test-dir build/gcc-debug -L '^(examples|patch)$' --output-on-failure
ctest --test-dir build/gcc-debug -R '^examples\.clean$' --output-on-failure
```

Example tests are registered when `REFLECT_BUILD_TESTS` and
`REFLECT_BUILD_EXAMPLES` are both enabled. See
[../docs/usage/getting-started.md](../docs/usage/getting-started.md) and
[../docs/usage/cookbook.md](../docs/usage/cookbook.md) for the full guide, and
`docs/usage.md` for the compatibility index.
