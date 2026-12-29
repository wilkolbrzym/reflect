# Getting started

## Requirements and build

- CMake 4.0 or newer
- Ninja
- GCC 16 or newer, or Clang 23 or newer (MSVC is not yet supported or
  verified; SIMD runtime dispatch is fully exercised on Linux in CI)

```bash
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug
```

Release and Clang presets:

```bash
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release

cmake --preset clang-debug
cmake --build --preset clang-debug
ctest --preset clang-debug
```

Presets use matching `gcc-16`/`g++-16` and `clang-23`/`clang++-23` compilers
from `PATH`. They enable tests, examples, benchmarks, and warnings-as-errors
by default. The library target is
`reflect::reflect`; consumers import the umbrella module:

```cpp
import reflect;
```

The umbrella exports `reflect.simd`, `reflect.engine`,
`reflect.engine.reflection`, `reflect.engine.format`, and `reflect.json`.

## Quick tour

### Parse and serialize a DOM document

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input = R"({"name":"Alice","age":30})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, doc.error()));
    return 1;
  }
  std::println("name={} age={}", doc->root()["name"].as_string(),
               doc->root()["age"].as_int64());
  std::println("compact={}", reflect::json::stringify(*doc));
  return 0;
}
```

### Lazy access

```cpp
#include <string>
import reflect;

int main() {
  const std::string text = R"({"user":{"name":"Alice","tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }
  auto root = doc->root();
  return root["user"]["name"].as_string() == "Alice" &&
                 doc->at("/user/tags/1").as_string() == "simd"
             ? 0
             : 1;
}
```

### Typed reflection

```cpp
#include <string>
#include <tuple>
import reflect;

struct person {
  std::string name;
  int age = 0;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}

int main() {
  const person alice{"Alice", 30};
  const std::string text = reflect::json::stringify(alice);
  auto parsed = reflect::json::parse<person>(text);
  return parsed && parsed->name == "Alice" && parsed->age == 30 ? 0 : 1;
}
```

### Deterministic cleanup

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string raw = R"({ "b" : 2 , "a" : 1 })";
  auto minified = reflect::json::clean::minify(raw);
  auto canonical = reflect::json::clean::canonical(raw);
  if (!minified || !canonical) {
    return 1;
  }
  std::println("minify={}", *minified);
  std::println("canonical={}", *canonical);
  return 0;
}
```

## Examples and tests

Examples live in domain subfolders and are built by default when
`REFLECT_BUILD_EXAMPLES=ON`:

| Path | Demonstrates | CTest test |
| --- | --- | --- |
| `examples/basic/dom.cpp` | DOM parse, checked lookup, compact and pretty output | `examples.dom` |
| `examples/ondemand/ondemand.cpp` | Lazy access, iteration, pointer lookup, unsigned numbers, owning document | `examples.ondemand` |
| `examples/typed/reflection.cpp` | Struct reflection, named enum, inheritance, parse and stringify | `examples.reflection` |
| `examples/clean/clean.cpp` | Minify, pretty, canonical, prune, merge, fingerprint, shape | `examples.clean` |
| `examples/stream/stream.cpp` | NDJSON iteration, owning stream, typed stream | `examples.stream` |
| `examples/validate/validate.cpp` | Single and multi-document validation | `examples.validate` |
| `examples/patch/patch.cpp` | Patch application, diff, semantic failure | `examples.patch` |
| `examples/builder/builder.cpp` | Fluent builder, `value<T>`, low-level builder | `examples.builder` |
| `examples/io/io.cpp` | File read/write/parse and filesystem errors | `examples.io` |
| `examples/diagnostics/errors.cpp` | Error codes, line/column/byte diagnostics, paths | `examples.errors` |
| `examples/simd/simd.cpp` | ISA dispatch override, masks, scans, integer parsing | `examples.simd` |

Each example is registered as a CTest test that executes the binary and
compares stdout exactly against the adjacent `*.expected` file. Example tests
carry the `examples` label plus a domain label (`basic`, `ondemand`, `typed`,
`clean`, `stream`, `validate`, `patch`, `builder`, `io`, `diagnostics`,
`simd`):

```bash
ctest --test-dir build/gcc-debug -L '^examples$' --output-on-failure
ctest --test-dir build/gcc-debug -R '^examples\.' --output-on-failure
ctest --test-dir build/gcc-debug -L '^(examples|patch)$' --output-on-failure
```

To build and run only example targets in a custom build directory:

```bash
cmake -S . -B build/examples -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DREFLECT_BUILD_TESTS=ON \
  -DREFLECT_BUILD_EXAMPLES=ON \
  -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/examples --parallel
ctest --test-dir build/examples -L '^examples$' --output-on-failure
```

Focused test sources live under `tests/<domain>/`, for example
`tests/parser/test_parser.cpp`, `tests/ondemand/test_ondemand.cpp`,
`tests/clean/test_clean.cpp`, `tests/patch/test_patch.cpp`, and
`tests/architecture/test_architecture.cpp`. Test names are declared with
`// @test <suite>.<name>` markers, and each marker becomes one CTest test
labelled `unit;<suite>`. Scripts and CI map changed paths to those labels; see
[development.md](development.md#tests-and-ci).

## Next steps

- [errors-and-options.md](errors-and-options.md) explains `result<T>`,
  diagnostics, and parse options.
- [cookbook.md](cookbook.md) maps common tasks to the API and an example.
- [../api-reference.md](../api-reference.md) is the compatibility index and
  module map; see [../api/README.md](../api/README.md) for module signatures
  and contracts.
