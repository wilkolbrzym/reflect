# Usage guide

This guide covers building Reflect and using every public mode: DOM, on-demand,
typed reflection, SIMD controls, format adapters, benchmarks, and CI. All
Reflect-specific APIs are experimental; see `docs/api-reference.md` for the
full function list and the original/standard classification.

## Requirements and build

- CMake 4.0 or newer
- Ninja
- GCC 16 or newer, or Clang 23 or newer (MSVC is the Windows target; SIMD
  runtime dispatch is fully exercised on Linux in CI)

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

Presets use `g++-16` / `clang++-23` from `PATH`. The library target is
`reflect::reflect`; consumers import the umbrella module:

```cpp
import reflect;
```

## Error handling model

Fallible operations return `reflect::engine::result<T>`, an alias for
`std::expected<T, reflect::engine::error>`. `error` contains:

- `offset`: byte offset in the original input
- `message`: human-readable diagnostic

```cpp
auto parsed = reflect::json::parse(input);
if (!parsed) {
  std::println(stderr, "error at byte {}: {}", parsed.error().offset,
               parsed.error().message);
  return 1;
}
```

Malformed input never throws. Checked accessors (`get<T>()`, `get_int64()`,
...) return `result`; unchecked convenience accessors (`as_int64()`,
`as_string()`, ...) return zero/empty on mismatch.

## DOM mode (`reflect::json`)

Parse the complete document into a compact arena and access values through
lightweight views.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  std::string input = R"({"name":"Alice","age":30,"tags":["c++","simd"]})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    return 1;
  }

  auto root = doc->root();
  std::string_view name = root["name"].as_string();
  std::int64_t age = root["age"].as_int64();
  std::string_view first_tag = root["tags"][0].as_string();

  // Checked lookup:
  auto maybe_age = root.find("age");
  bool has_age = maybe_age.has_value();

  // Serialize back to compact JSON:
  std::string student_json = reflect::json::stringify(*doc);
  return name == "Alice" && age == 30 && first_tag == "c++" && has_age &&
                 !student_json.empty()
             ? 0
             : 1;
}
```

### DOM value API

`document::root()` returns a `value`. Missing keys and out-of-range indices
return a null view, so chained lookups are safe.

- Type queries: `type()`, `is_null()`, `is_bool()`, `is_int64()`,
  `is_double()`, `is_number()`, `is_string()`, `is_array()`, `is_object()`.
- Unchecked reads: `as_bool()`, `as_int64()`, `as_double()`, `as_string()`.
- Structure: `size()`, `empty()`, `contains(key)`, `operator[](key)`,
  `operator[](index)`, `key_at(index)`, `find(key)`.
- Object member order is preserved; `key_at(i)` and `value[i]` address the
  same position.
- Strings and keys are views into document-owned arena storage; keep the
  `document` alive while using them.

### Builder API

```cpp
reflect::engine::builder b;
b.reserve(16, 64, 4, 4);
auto name = b.make_string("Alice");
auto age = b.make_int64(30);
auto tags = b.make_array({b.make_string("c++"), b.make_string("simd")});
auto root = b.make_object({{"name", name}, {"age", age}, {"tags", tags}});
reflect::engine::document doc = b.finish(root);
```

`make_array_from` and `make_object_from` append from contiguous arrays without
creating an intermediate `std::vector`, which is what the JSON parser uses.

### JSON policy

- RFC 8259 strict syntax, UTF-8 validation, surrogate-pair validation.
- Maximum nesting depth: 512.
- Duplicate object keys: last value wins, first key position is preserved.
- Integer tokens that fit `int64_t` become integers; larger or fractional
  tokens become finite doubles. Out-of-range/non-finite values are errors.
- Non-finite doubles serialize as `null`.
- Serializer output is compact and uses `std::to_chars`.

## Reflection and typed JSON

The stable reflection interface works across GCC 16 and Clang 23 through ADL.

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

person alice{"Alice", 30, {1, 2, 3}};
std::string text = reflect::json::stringify(alice);

auto parsed = reflect::json::parse<person>(text);
if (!parsed) {
  report(parsed.error());
} else {
  consume(*parsed);
}
```

Supported field types: booleans, integrals (range checked), floating point,
`std::string`, `std::string_view`, `std::vector<T>`, `std::optional<T>`, and
nested reflectable structs. `std::optional` fields may be absent or `null`;
missing non-optional fields are errors with the field name in the message.

### Inherited and diamond members

Portable ADL cannot enumerate base classes or check access, so inheritance is
declared explicitly with `reflect_bases` returning `reflect::engine::base<T>`
descriptors. List every public base in base-clause order; a listed base is
visited depth first before the derived type's own fields and only once per
root object, so virtual and non-virtual diamonds emit the shared base fields
once through the first path. `constexpr` hooks also enable compile-time
duplicate field-name detection across the hierarchy.

```cpp
struct entity {
  int id = 0;
};

struct named : entity {
  std::string name;
};

auto reflect_fields(const entity&) {
  return std::tuple{reflect::engine::field{"id", &entity::id}};
}
auto reflect_fields(const named&) {
  return std::tuple{reflect::engine::field{"name", &named::name}};
}
constexpr auto reflect_bases(const named&) {
  return std::tuple{reflect::engine::base<entity>{}};
}

named value;
value.id = 7;
value.name = "Ada";
// {"id":7,"name":"Ada"}
std::string text = reflect::json::stringify(value);
auto parsed = reflect::json::parse<named>(text); // DOM or ondemand
```

## On-demand mode (`reflect::json.ondemand`)

On-demand validates the input and builds a compact structural tape but does
not materialize DOM nodes. Unescaped strings stay zero-copy views into the
caller's input; numbers are converted only when accessed.

```cpp
#include <string>
import reflect;

int main() {
  const std::string text =
      R"({"user":{"name":"Alice","tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }

  auto root = doc->root();
  std::string_view name = root["user"]["name"].as_string();
  std::string_view second_tag = root["user"]["tags"][1].as_string();

  std::size_t tag_count = 0;
  for (auto tag : root["user"]["tags"].elements()) {
    if (!tag.as_string().empty()) {
      ++tag_count;
    }
  }

  for (auto [key, value] : root["user"].items()) {
    // key is std::string_view; value is a lazy value
  }

  auto by_pointer = doc->at("/user/tags/0"); // RFC 6901 JSON Pointer
  return name == "Alice" && second_tag == "simd" && tag_count == 2 &&
                 by_pointer.as_string() == "c++"
             ? 0
             : 1;
}
```

### Lifetimes and ownership

- `document::parse(view)` borrows `view`; keep the input buffer alive while the
  document or any of its values are used.
- `parse_owning(std::string)` moves input into an `owning_document`; moving the
  owner keeps views pointing into the owned storage.
- A `value` is a small copyable handle into its document; it remains valid
  while the document is alive. Do not use values from a moved-from document.
- Escaped strings are decoded into a per-document scratch area; the returned
  `std::string_view` is stable while the document lives.
- `raw()` returns the exact input slice for a token; `raw_string()` returns
  the quoted raw string slice.

### Checked versus unchecked access

```cpp
auto name = root["user"]["name"].get<std::string_view>();
if (!name) {
  // wrong type or malformed request
}
auto age = root["user"]["age"].get_int64(); // result<int64_t>

// Wrong-type access through convenience accessors yields zero/empty.
```

### Typed extraction directly from on-demand

```cpp
auto people = reflect::json::ondemand::parse<std::vector<person>>(text);
if (!people) {
  // error.offset points into the input when available
}
```

This path reads values directly from the tape without constructing a DOM.

## SIMD controls

`reflect.simd` supports `swar`, `sse2`, `sse42`, `avx2`, `avx512` (F+BW), and
`neon` (AArch64). Dispatch selects the best supported runtime ISA; the
benchmark harness and tests can force a path:

```cpp
import reflect;

if (reflect::simd::set_isa_override(reflect::simd::isa::avx2)) {
  // AVX2 kernels are now used by classify/scan functions.
}
reflect::simd::clear_isa_override();
```

Environment override for processes/tests/benchmarks:

```bash
REFLECT_ISA=avx2 ./build/benchmarks/reflect_bench_parse --iterations 20
REFLECT_ISA=swar ./build/benchmarks/reflect_bench_parse --iterations 20
```

If the requested ISA is unavailable on the CPU, `set_isa_override` returns
false and the environment value is ignored in favor of `best_isa()`.

Low-level kernels are exported for format authors:

```cpp
auto masks = reflect::simd::classify_block(bytes); // 64 readable bytes
std::size_t stop = reflect::simd::scan_plain_run(text, start);
std::size_t after_space = reflect::simd::skip_whitespace(text, pos);
std::int64_t value = 0;
bool ok = reflect::simd::parse_i64_fast(token.data(), token.size(), value);
```

`classify_block` requires 64 readable bytes; use `classify_tail(data, size)`
for tails of `0..64` bytes.

## Adding a format

1. Create `src/formats/<name>/` with `scanner.cppm`, `ondemand.cppm`,
   `parser.cppm`, `serializer.cppm`, `reflect.cppm`, and a `<name>.cppm`
   umbrella.
2. Implement a format tag with ADL hooks `format_name`, `format_parse`,
   `format_stringify` (see `reflect.engine.format`).
3. Reuse `reflect.simd` kernels and `reflect.engine` builder/reflection; the
   engine must never import a format or mention format names.
4. Add module files to the root `CMakeLists.txt`, export the umbrella through
   `src/reflect.cppm`, add tests with `// @test <format>.*` markers, and add a
   benchmark registration.
5. Run `python3 scripts/ci/style_check.py` and the full test suite.

`docs/format-guide.md` contains a full worked example and boundary rules.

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
`docs/results.md`.

## Tests and CI

```bash
ctest --preset gcc-debug
ctest --test-dir build/gcc-debug -L 'parser|ondemand' --output-on-failure
ctest --test-dir build/gcc-debug -R '^simd\.' --output-on-failure
```

The test suite has 621 focused tests. Tests are named with `// @test`
markers and grouped by labels: `engine`, `simd`, `lexer`, `scanner`,
`ondemand`, `parser`, `serializer`, `reflection`, `format`, `style`,
`architecture`. `scripts/ci/select_tests.py` maps changed paths to labels for
smart CI; `scripts/ci/style_check.py` enforces modules-only sources, ASCII,
line-length, engine format-agnosticism, and test LOC at least 2x library LOC.

CI workflows:

- `.github/workflows/ci.yml`: style/architecture, GCC 16 and Clang 23 builds,
  selected or full 621-test suite, aggregate required gate.
- `.github/workflows/benchmarks.yml`: native x86 ISA matrix, AVX-512 under
  Intel SDE 10.17, QEMU x86 CPU models, native ARM64 NEON, and aggregate
  benchmark summary.

Cross-compiling for AArch64 NEON locally (requires a GCC 16 aarch64 cross
toolchain such as `g++-16-aarch64-linux-gnu` and `qemu-user`):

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

## Exceptions, threads, and limits

- Normal APIs do not throw for malformed input; errors are returned in
  `std::expected`.
- Benchmark comparison code may use third-party exceptions internally; that is
  outside the Reflect library.
- Parser depth limit is 512. Scanner input size is capped by 32-bit byte
  offsets. Duplicate-key policy is last-value-wins with first position.
- `reflect.simd` dispatch override is process-global; tests restore/clear it.
- Documents and tapes are move-only; values/views are lightweight handles, not
  owning values.
