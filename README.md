<p align="center">
  <a href="https://en.cppreference.com/w/cpp/26">
    <img src="assets/cpp-logo.png" alt="C++" height="96">
  </a>
</p>

<h1 align="center">reflect</h1>

<p align="center">
  <a href="https://en.cppreference.com/w/cpp/26"><img alt="C++26" src="https://img.shields.io/badge/C%2B%2B-26-00599C?style=for-the-badge&amp;logo=cplusplus&amp;logoColor=white"></a>
  <a href="https://en.cppreference.com/w/cpp/language/modules"><img alt="C++ modules" src="https://img.shields.io/badge/C%2B%2B-modules-00599C?style=for-the-badge"></a>
  <a href="https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2996r12.html"><img alt="Reflection" src="https://img.shields.io/badge/reflection-experimental-6f42c1?style=for-the-badge"></a>
  <a href="#status"><img alt="Status: experimental" src="https://img.shields.io/badge/status-experimental-orange?style=for-the-badge"></a>
</p>

> [!WARNING]
> Reflect is fully experimental. It is a research sketch, not a production
> library. The API, module layout, and performance claims may change without
> notice. There are no releases and no compatibility promises.

Reflect is an experimental C++26 project for one format-agnostic engine with
many format frontends. JSON is the first format. Future formats will be added
as separate modules on top of the same engine.

The first implementation milestone is available: a modules-only engine, a
strict JSON parser and compact serializer, and a reflection adapter.

## Status

| Area | State |
| --- | --- |
| `reflect.engine` flat document and value model | Implemented |
| Engine reflection (`reflect_fields` via ADL) | Implemented |
| JSON lexer with SWAR scanning and UTF-8 validation | Implemented |
| JSON recursive-descent parser | Implemented |
| JSON compact serializer | Implemented |
| Focused CTest suite | 508 tests, passing on GCC 16 and Clang 23 |
| Smart CI (path-selected tests) | Implemented |
| Additional formats | Planned |

## One engine, many formats

```mermaid
flowchart LR
  engine["reflect.engine<br/>format-agnostic engine"]
  json["reflect.json<br/>first format"]
  future["reflect.&lt;format&gt;<br/>future formats"]

  json --> engine
  future --> engine
```

The engine never imports a format module and contains no JSON code. JSON
lives in modules under `src/formats/json/` and depends only on
`reflect.engine` and `reflect.engine.reflection`.

## Module map

| Module | Responsibility |
| --- | --- |
| `reflect.engine` | Flat arena document, `value` views, `builder`, errors |
| `reflect.engine.reflection` | ADL `reflect_fields` descriptors and `to_document` / `from_document` |
| `reflect.json.lexer` | JSON scanning, escapes, UTF-8 validation, number grammar |
| `reflect.json.parser` | Recursive-descent JSON parser |
| `reflect.json.serializer` | Compact JSON output |
| `reflect.json.reflect` | Typed `parse<T>` and `stringify<T>` on top of reflection |
| `reflect.json` | JSON umbrella module |
| `reflect` | Project umbrella module |

All project C++ code is written as C++26 named modules. There are no project
headers.

## Usage

```cpp
import reflect;

int main() {
  auto doc = reflect::json::parse(R"({"name":"Alice","age":30})");
  if (!doc) {
    // doc.error().offset is a byte offset in the input
    // doc.error().message explains the failure
    return 1;
  }

  auto root = doc->root();
  auto name = root["name"].as_string();
  auto age = root["age"].as_int64();

  auto text = reflect::json::stringify(*doc);
  return name == "Alice" && age == 30 ? 0 : 1;
}
```

Value access is a lightweight view into the document: `is_null`, `is_bool`,
`is_int64`, `is_double`, `is_number`, `is_string`, `is_array`, `is_object`,
`as_bool`, `as_int64`, `as_double`, `as_string`, `size`, `empty`, `contains`,
`operator[]`, and `key_at`. A document is move-only and owns its storage.

Malformed JSON returns `std::expected` with a byte offset and message. The
parser does not throw on invalid input.

## Reflection

The stable reflection layer works across compilers through ADL customization:

```cpp
#include <string>
#include <tuple>
#include <vector>

import reflect;

struct person {
  std::string name;
  int age;
  std::vector<int> scores;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
      reflect::engine::field{"scores", &person::scores},
  };
}

// Serialize a struct:
auto text = reflect::json::stringify(person{"Alice", 30, {1, 2, 3}});

// Parse a struct:
auto parsed = reflect::json::parse<person>(text);
```

GCC 16 and GCC 17 snapshots implement C++26 reflection (`std::meta`) with
`-std=c++26 -freflection`. Clang 23 does not implement P2996 yet, so the
portable ADL descriptor is the stable cross-compiler layer. Compiler
reflection remains available for GCC-only experiments.

## Design constraints

- C++26 only. No C++20 or C++23 compatibility layer.
- C++ named modules only. No project headers.
- One format-agnostic engine. Formats depend on the engine; the engine never
  imports a format.
- JSON is a format on the engine, not part of the engine.
- Parse errors are values, not exceptions.
- Standard library only in the core. No third-party runtime dependency.
- No emoji in repository text.

## Performance direction

The implementation is designed for throughput and low compile time:

- flat arena storage for document nodes, array elements, object members, and
  string bytes
- lightweight `value` views instead of per-value allocations
- SWAR scanning for plain ASCII string runs
- lookup tables for whitespace, digits, hex digits, and UTF-8
- `std::from_chars` for number conversion
- compact serializer with reserved output and `std::to_chars`

Benchmarks live in `benchmarks/` and report MB/s and ns/op. A preliminary GCC
16 release benchmark on a 262 KB generated payload measured 73.86 MiB/s
(3.39 ms per parse). This is a baseline for optimization, not a claim of
beating Glaze or simdjson; comparisons require measured runs against those
libraries.

## Build and test

Requirements: CMake 4.0 or newer, Ninja, GCC 16 or newer, or Clang 23 or
newer. MSVC latest is the Windows target.

```sh
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug
```

```sh
cmake --preset clang-debug
cmake --build --preset clang-debug
ctest --preset clang-debug
```

Release presets are `gcc-release` and `clang-release`. The presets use
`g++-16` and `clang++-23` from `PATH`.

## Tests and CI

The test suite is intentionally large and rigorous:

- currently 508 named tests, all passing on GCC 16 and Clang 23
- test code is 3.27x the library code LOC; at least 2x is enforced by the
  style check
- every behavior has a named focused test registered with CTest
- tests are labelled by area: `engine`, `lexer`, `parser`, `serializer`,
  `reflection`, `style`, `architecture`

CI is smart about what it runs:

- a style and architecture check runs on every pull request, including
  documentation-only changes
- code changes select only the affected test labels; a PR can run one check or
  hundreds of tests depending on its paths
- pushes to `main` run the full suite
- both GCC 16 and Clang 23 build the project with warnings as errors

The selection logic lives in `scripts/ci/select_tests.py`; the lightweight
style and architecture rules live in `scripts/ci/style_check.py`.

## Repository layout

```text
.
├── .github/                CI, issue forms, PR policy, labels
├── assets/                 C++ logo used in this README
├── benchmarks/             throughput benchmark harness
├── docs/                   architecture, roadmap, MVP contract
├── examples/               buildable usage examples
├── scripts/ci/             smart test selection and style checks
├── src/
│   ├── engine/             reflect.engine and reflect.engine.reflection
│   ├── formats/
│   │   └── json/           lexer, parser, serializer, reflection modules
│   └── reflect.cppm        project umbrella module
├── tests/                  focused CTest suite
├── CMakeLists.txt
├── CMakePresets.json
├── CONTRIBUTING.md
├── LICENSE
└── README.md
```

## Roadmap

- [x] One format-agnostic engine with a flat document model
- [x] C++26 modules-only layout
- [x] JSON lexer, parser, serializer, and reflection adapter
- [x] Focused test suite, style checks, and smart CI
- [ ] Published benchmark numbers against Glaze and simdjson
- [ ] P2996 compiler-reflection backend for GCC where available
- [ ] Second format module to prove the engine boundary
- [ ] Fuzzing and long-running conformance corpus

## Contributing

Issues and Discussions are open to everyone. Pull requests are limited to the
maintainer while the architecture is unsettled. Read
[CONTRIBUTING.md](CONTRIBUTING.md) before proposing a change.

Security reports should follow [SECURITY.md](SECURITY.md) and must not be
opened as public issues.

## License

Reflect is available under the [Apache License 2.0](LICENSE). See
[NOTICE](NOTICE) for copyright information.
