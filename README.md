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
  <a href="#status"><img alt="Status: Canary" src="https://img.shields.io/badge/status-Canary-f2c744?style=for-the-badge"></a>
</p>

> [!NOTE]
> Reflect is currently in **Canary** status: an early pre-release preview.
> The API, module layout, module binary layouts, and performance claims may
> still change without notice. There are no stability or compatibility
> guarantees yet; see the
> [module ABI and layout policy](docs/architecture.md#module-abi-and-layout-policy).

Reflect is a Canary-stage C++26 project for one format-agnostic engine with
many format frontends. JSON is the first format, with both a DOM mode and an
on-demand mode. The engine provides a shared SIMD/SWAR layer, a compact arena
document, typed reflection, and a small format extension contract. Future
formats are added as modules on top of the same engine.

## Performance snapshot

Full AVX2 benchmark snapshot at commit `1df15d5` (2026-12-24): Intel Xeon
@2.20GHz (4 vCPU, AVX2 native, no AVX-512), 31 GiB RAM; GCC 16.0.1 and Clang
23.1.8, Release `-O3 -DNDEBUG -march=native` (GCC also
`-fno-builtin-memcpy`), pinned CPU. Median wall MiB/s (GCC / Clang).

- External comparison (`run_external_compare.sh --iterations 10 --bytes
  262144 --json`; 5 warmup, 1 round, 168 rows per compiler, standard tier,
  AVX2 path, records/strings/numbers/nested): all rows checksum-stable;
  semantic checksums identical across compilers and libraries (serialized
  bytes differ only where libraries format output differently).
- Native matrix (`--iterations 20` on records/strings/numbers/nested;
  auto/avx2/sse42/sse2/swar): 55/55 runs per compiler, 90 summary rows, all
  checksum-stable. Full CTest suite: 1366/1366 passed on both compilers.
- Glaze suite (5 warmup, 20 iterations, 3 rounds, Reflect ISA forced to AVX2):
  43 rows per compiler, all checks verified.
- Clean and workload spot checks (`--isa avx2 --iterations 10 --warmup 3
  --rounds 2`): clean on `records`; validate on `records`; validate_many and
  stream on `ndjson`; patch apply on `patch_target`.
- The 256 MiB large-tier external comparison was not re-run for this
  snapshot.

`records` payload (262,150 bytes):

| Mode | Reflect | simdjson 5.5.0 | Glaze 9.1.0 | yyjson 0.13.0 | nlohmann 3.12.0 | RapidJSON 1.1.0 | Jsonifier 1.0.2 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| DOM parse | 332.1 / 306.3 | 601.6 / 590.9 | 87.9 / 85.3 | 663.3 / 674.4 | 33.6 / 39.9 | 177.1 / 163.2 | N/A |
| DOM parse + checksum | 170.1 / 144.6 | 267.3 / 270.2 | 100.4 / 90.3 | 236.3 / 238.6 | 31.4 / 36.1 | 129.5 / 119.1 | N/A |
| DOM stringify | 244.3 / 241.5 | N/A | 197.3 / 202.0 | 334.8 / 327.4 | 104.6 / 109.6 | 175.7 / 177.4 | N/A |
| Typed records | 265.1 / 341.6 (DOM), 267.9 / 350.5 (on-demand) | 276.2 / 352.9 (on-demand) | 323.3 / 339.9 | N/A | N/A | N/A | 236.7 / 310.5 |
| Typed stringify | 403.5 / 403.0 | N/A | 350.9 / 334.5 | N/A | N/A | N/A | 402.1 / 339.1 |
| Typed stringify_to | 410.7 / 405.8 | N/A | 363.8 / 346.0 | N/A | N/A | N/A | 406.3 / 337.9 |

On-demand `records`, Reflect / simdjson / Glaze (GCC / Clang):

| Mode | Reflect | simdjson | Glaze |
| --- | ---: | ---: | ---: |
| Validate | 418.6 / 471.0 | 554.4 / 625.4 | 261.7 / 324.5 |
| Parse | 351.1 / 409.3 | 1282.0 / 1421.6 | 195.3 / 240.1 |
| Traverse | 154.2 / 161.3 | 256.3 / 251.4 | 121.0 / 125.3 |
| Key lookup | 145.7 / 106.8 | 495.1 / 343.3 | 107.5 / 142.2 |
| Index | 358.1 / 305.8 | 2510.3 / 1642.5 | 497.5 / 613.7 |

- **Glaze benchmark suite (GCC / Clang MiB/s):** generic DOM parse large
  376.1 / 368.7 vs Glaze 128.6 / 120.6; lazy large random access 395.3 / 403.3
  vs 139.4 / 142.5; validate+parse large 403.0 / 418.2 vs 222.7 / 238.7;
  contiguous whitespace (4 KiB) 34.4 / 33.8 GiB/s vs 1.64 / 0.70 GiB/s. Glaze
  leads indented whitespace (8-space, 1057.2 / 916.2 vs 1365.7 / 1712.9),
  float writing (81.5 / 164.2 vs 327.0 / 329.9), and scalar double parsing
  (35.1 / 35.2 vs 313.2 / 310.8).
- **Clean toolkit spot check (`records`, GCC / Clang MiB/s):** minify
  209.3 / 213.1, pretty 117.0 / 123.1, canonical 55.6 / 62.4, prune
  121.7 / 116.4, merge 135.0 / 126.1, fingerprint 55.9 / 59.4, shape
  90.0 / 94.5.
- **Workload spot check (GCC / Clang MiB/s):** validate 466.8 / 362.4,
  validate_many 255.5 / 287.4, stream 108.7 / 107.7, patch apply 46.4 / 45.2.
- **AVX2 SIMD kernels (`records`, ~256 KiB, GCC / Clang MiB/s):** classify
  5099 / 3722, scan_plain 20579 / 19701, skip_whitespace 35466 / 32772,
  parse_u64_digits 2620 / 1941.

Full tables and methodology: [benchmarks/EXTERNAL.md](benchmarks/EXTERNAL.md)
(7 libraries, 18 payloads, standard/hard/large tiers),
[benchmarks/GLAZE_SUITE.md](benchmarks/GLAZE_SUITE.md),
[benchmarks/COMPARISON.md](benchmarks/COMPARISON.md), and
[docs/results.md](docs/results.md). Jsonifier v1.0.2 rows cover validation for
all 18 payloads and typed records parse/serialize; its generic DOM/stream APIs
are unavailable/unsafe and marked N/A.

## Status

| Area | State |
| --- | --- |
| `reflect.simd` runtime dispatch | SWAR, SSE2, SSE4.2, AVX2, NEON (AVX-512BW developer-only opt-in) |
| `reflect.simd` kernels | Classification, plain scan, whitespace, SWAR numbers |
| `reflect.engine` compact DOM | 16-byte nodes, reserved builder, typed views |
| Engine error model | `error_code`, `locate_error`, `format_error`, path diagnostics |
| Parse/serializer options | Configurable depth, trailing, UTF-8, duplicate policy, pretty/sort/escape |
| Engine reflection (`reflect_fields` via ADL) | Implemented |
| Format extension contract (`reflect.engine.format`) | Implemented |
| JSON DOM lexer, parser, serializer | Implemented and optimized |
| JSON SIMD scanner and structural tape | Implemented |
| JSON on-demand API and typed on-demand parser | Implemented, including DOM/on-demand parity helpers |
| JSON clean toolkit (`reflect.json.clean`) | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| JSON Patch (`reflect.json.patch`) | RFC 6902 `apply_patch` (RFC 6901 pointers) and deterministic `diff`/`diff_json` |
| JSON builder, I/O, streams, validation | `json::builder`, `json::io`, `json::stream`, `json::validate` modules |
| Reflection breadth | `vector`, `array`, `pair`, `tuple`, string-keyed maps, enums via `reflect_enum` |
| Reflection inheritance | Experimental opt-in `reflect_bases` support |
| Focused CTest suite | Named per-behavior tests, including modern API, clean, patch, parity, stream, builder, io, stability, inheritance, and conformance suites |
| CI matrix and test selection | GCC 16 and Clang 23 (Debug/Release), x86_64 and ARM64, path-selected tests, conformance checks, ASan+UBSan |
| Focused test metrics | 1626 focused CTest tests; 2.19x test/library LOC (79,852 / 36,391 code lines) |
| Multi-ISA benchmark CI | Native x86 GCC 16 and Clang 23, AVX-512 under Intel SDE, QEMU x86 CPU models, ARM64 NEON |
| Additional formats | Planned (see `docs/format-guide.md`) |

## One engine, many formats

```mermaid
flowchart LR
  simd["reflect.simd<br/>SWAR/SSE2/SSE4.2/AVX2/NEON"]
  engine["reflect.engine<br/>format-agnostic DOM + format contract"]
  json["reflect.json<br/>DOM + on-demand + scanner + clean"]
  future["reflect.&lt;format&gt;<br/>future formats"]

  json --> engine
  json --> simd
  future --> engine
  future --> simd
```

The engine never imports a format or mentions JSON. JSON lives under
`src/formats/json/` and depends on the engine (including its reflection and
format contract modules) and `reflect.simd`.
`docs/format-guide.md` documents the extension checklist.

## Module map

| Module | Responsibility |
| --- | --- |
| `reflect.simd` | ISA detection, runtime dispatch, override, SIMD/SWAR kernels |
| `reflect.engine` | Flat arena document, compact nodes, `value`, `builder`, errors |
| `reflect.engine.reflection` | ADL `reflect_fields` descriptors and `to_document` / `try_to_document` / `from_document` |
| `reflect.engine.format` | Format frontend concept, ADL hooks, generic parse/stringify adapters |
| `reflect.format` | Unified format-independent parse, stringify, validation, and stream API |
| `reflect.sanitize` | Engine-kind `check_dom` wrapper and re-export layer over `reflect.sanitize.core` |
| `reflect.sanitize.core` | Std-only witness validators, diagnostic codes, and deterministic JSON report writer |
| `reflect.sanitize.runtime` | Modes, option layers, runtime state, and witness hook entry points |
| `reflect.sanitize.shadow` | Deterministic fixed-capacity shadow, allocation, provenance, and quarantine slice |
| `reflect.json.scanner` | SIMD structural pass, validation, compact token tape |
| `reflect.json.clean` | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| `reflect.json.ondemand` | Lazy zero-copy document/value, paths, iteration, typed parse |
| `reflect.json.lazy_scan` | Experimental SIMD stage-1 lazy scan cursor and views |
| `reflect.json.lexer` | JSON scanning, escapes, UTF-8 validation, number grammar |
| `reflect.json.parser` | Fast recursive-descent DOM parser |
| `reflect.json.serializer` | Compact/pretty JSON output with `write_options` |
| `reflect.json.float_format` | Shortest round-trip float/double decimal formatting |
| `reflect.json.reflect` | JSON aliases, checked DOM access, DOM parity helpers, typed `parse<T>` / `stringify<T>` |
| `reflect.json.builder` | Fluent `json::builder` emitting directly into engine document storage with frame/key staging, sticky errors, and shared 32-bit limits |
| `reflect.json.io` | Binary-safe text file and JSON file helpers |
| `reflect.json.patch` | RFC 6902 `apply_patch` and deterministic `diff`/`diff_json` |
| `reflect.json.pointer` | RFC 6901 token parsing, formatting, and DOM lookup |
| `reflect.json.dom` | Padded input types and stateful DOM parser facade |
| `reflect.json.stream` | Multi-document streams (`parse_many`, `parse_many_owning`, `parse_many_typed`) |
| `reflect.json.validate` | `validate`, `is_valid`, `validate_many`, and top-level clean wrappers |
| `reflect.json` | JSON umbrella module |
| `reflect.json.format` | JSON format tag and adapters for the `reflect.format` frontend |
| `reflect` | Project umbrella module |

The `reflect.sanitize.*` modules are opt-in ReflectSan layers and are not
exported by the `reflect` umbrella.

All library sources under `src/` are written as C++26 named modules; there are
no project headers. Examples and test translation units are ordinary `.cpp`
files. SIMD intrinsic headers stay in module global module fragments and never
appear in exported interfaces; the JSON parser also has a guarded AVX2 fast
path when compiled with AVX2 enabled.

## Usage

### DOM mode

```cpp
#include <string_view>

import reflect;

int main() {
  auto doc = reflect::json::parse(R"({"name":"Alice","age":30})");
  if (!doc) {
    // doc.error() has offset, message, code, line/column, and path;
    // format_error renders a diagnostic with a caret snippet.
    return 1;
  }

  auto root = doc->root();
  auto name = root["name"].as_string();
  auto age = root["age"].as_int64();

  auto text = reflect::json::stringify(*doc);
  return name == "Alice" && age == 30 ? 0 : 1;
}
```

### On-demand mode

No padding is required and unescaped strings are zero-copy views into the
input. `parse` validates the full document and builds a compact structural
tape without materializing DOM nodes.

```cpp
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string text = R"({"user":{"name":"Alice","tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }

  auto name = doc->root()["user"]["name"].as_string();
  auto tag = doc->root()["user"]["tags"][1].as_string();

  for (auto item : doc->root()["user"]["tags"].elements()) {
    // iterate lazily
  }
  auto value = doc->at("/user/tags/0");
  return name == "Alice" && tag == "simd" && value.is_string() ? 0 : 1;
}
```

On-demand supports object/array iteration (including structured bindings via
`items()`), JSON Pointer lookup with `at`, raw token access with `raw()`,
owning documents via `parse_owning`, options via `parse_options`, checked
`get<T>()`/`get<T>(key)`/`get_path<T>()` diagnostics, and direct typed
conversion:

```cpp
reflect::json::parse_options options;
auto user = reflect::json::ondemand::parse<person>(text, options);
auto age = doc->get<int>("age");
auto tag = doc->get_path<std::string>("/tags/1");
```

### Modern errors, options, and checked access

Every fallible call returns `result<T>`, and `error` carries a structured
`code`, byte `offset`, 1-based `line`/`column` (computed on the error path),
and an escaped pointer-like `path` such as `/address/zip` or `/scores/1`:

```cpp
#include <print>
#include <string>

import reflect;

auto doc = reflect::json::parse(input);
if (!doc) {
  std::println(stderr, "{}",
               reflect::engine::format_error(input, doc.error()));
  return 1;
}

auto score = reflect::json::get_path<int>(*doc, "/scores/1");
if (!score) {
  // score.error().code: missing_key, out_of_range, invalid_pointer,
  // type_mismatch, or a conversion code; path is "/scores/1".
  return 2;
}

reflect::json::parse_options options;
options.duplicates = reflect::engine::format::duplicate_keys::reject;
options.max_depth = 128;
auto strict = reflect::json::parse(input, options);

reflect::json::write_options write;
write.pretty = true;
write.sort_keys = true;
write.escape_non_ascii = true;
const std::string formatted = reflect::json::stringify(*doc, write);
```

`parse_options` supports `max_depth`, `allow_trailing`, `validate_utf8`, and
`duplicates` (`last_wins` default, `first_wins`, `reject`), and is accepted by
DOM, on-demand (`parse`, `parse<T>`, `document::parse`, and the two-argument
`parse_owning` overload; one-argument `parse_owning` uses defaults), and
scanner entry points. `stringify_to` reuses an output buffer.

### JSON clean toolkit

`reflect.json.clean` provides deterministic transforms over strictly validated
JSON. It intentionally provides no heuristic repair mode: malformed input is
rejected with the normal error model. Clean functions take no `parse_options`;
they use the default 512 nesting limit and always require valid UTF-8.

```cpp
const std::string raw =
    R"({ "b" : [ 1.0 , null ] , "a" : { "y" : 2 , "x" : 1 } , "z" : [] })";

auto compact = reflect::json::clean::minify(raw);
auto canonical = reflect::json::clean::canonical(raw);
auto pruned = reflect::json::clean::prune(raw);
auto formatted = reflect::json::clean::pretty(raw);
auto merged = reflect::json::clean::merge(R"({"a":{"x":1}})",
                                          R"({"a":{"y":2}})");
auto digest = reflect::json::clean::fingerprint(raw);
auto summary = reflect::json::clean::shape(raw);
```

`canonical` sorts keys by UTF-8 bytes, decodes/deduplicates keys per policy,
and normalizes numbers; `merge` supports conflict policies and optional array
concatenation; `fingerprint` is FNV-1a 64-bit over canonical output; `shape`
emits a deterministic structural JSON summary. See
[docs/api/json/clean.md](docs/api/json/clean.md) for exact contracts.

### DOM parity helpers, JSON Patch, streams, validation, builder, and I/O

Checked DOM helpers mirror the on-demand scalar and container names, and
`value` exposes numeric classification:

```cpp
auto root = doc->root();
auto items = reflect::json::get_array(root["items"]);   // result<value>
auto count = reflect::json::count_elements(*doc);       // array/object arity
auto label = reflect::json::get_string(root["label"]);
auto score = reflect::json::get_double(root["score"]);  // integer or float
auto kind = root["count"].number_type();                // optional<number_type>
bool scalar = root["label"].is_scalar();
bool negative = root["score"].is_negative();
```

`reflect::json.patch` implements RFC 6902 JSON Patch with RFC 6901 pointers
and a deterministic diff:

```cpp
auto patched = reflect::json::patch::apply_patch(
    R"({"a":1})", R"([{"op":"add","path":"/b","value":2}])");
auto patch = reflect::json::patch::diff_json(R"({"a":1})", R"({"a":2})");
// patch: [{"op":"replace","path":"/a","value":2}]
```

`reflect::json.stream` parses consecutive documents; `reflect::json.validate`
checks one or many inputs; `reflect::json.io` handles files:

```cpp
auto docs = reflect::json::parse_many("{\"id\":1}\n{\"id\":2}\n");
for (const auto& item : docs) {
  auto id = item.get<int>("id");
  // item.index(), item.offset(), item.source(), item.get_path<T>(pointer)
}

auto ok = reflect::json::validate(input);
auto count = reflect::json::validate_many(ndjson);
auto parsed_file = reflect::json::io::parse_file("input.json");
auto saved = reflect::json::io::write_file("output.json", *doc);
```

`reflect::json.builder` is a fluent construction API that emits values directly
into `engine::builder` document storage while open-container frames and
temporary key/entry/element buffers track pending state. Structural/scalar
misuse and conversion failures in `value<T>` or embedded DOM values latch a
sticky error; allocation and shared engine 32-bit storage-limit failures are
caught and latched as sticky custom errors (`out of memory` or `storage limit
exceeded`), and `str()` returns those errors without consuming staged state.
Serializer option validation still throws `std::invalid_argument` for an
oversized pretty indent.

```cpp
reflect::json::builder b;
b.begin_object()
    .key("name").string("Alice")
    .key("age").integer(30)
    .key("tags").begin_array().string("c++").end_array()
    .end_object();
auto built = b.build();
if (built) {
  auto text = reflect::json::stringify(*built);
}
```

See [docs/usage/README.md](docs/usage/README.md) for full contracts, the
patch error table, stream framing rules, and examples.

### Reflection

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

// Serialize and parse a struct:
auto text = reflect::json::stringify(person{"Alice", 30, {1, 2, 3}});
auto parsed = reflect::json::parse<person>(text);
```

Reflection also supports `std::array`, `std::pair`, `std::tuple`, string-keyed
`std::map`/`std::unordered_map`, numeric enums, and named enums through an ADL
`reflect_enum` table returning `engine::enum_entry<E>` values. Fixed-size
sequences map to exact-length arrays; unordered maps serialize sorted by key
bytes. Typed `parse<T>` rejects `string_view` members at compile time.
Unlisted `reflect_enum` values throw from `to_document`/`stringify`; use
`engine::try_to_document`, `json::try_to_document`, or `json::try_stringify`
to receive deterministic `result` errors instead.

```cpp
enum class color { red = 1, green = 2 };

auto reflect_enum(const color&) {
  return std::tuple{
      reflect::engine::enum_entry<color>{color::red, "red"},
      reflect::engine::enum_entry<color>{color::green, "green"},
  };
}
```

GCC 16 and GCC 17 snapshots implement P2996 C++26 reflection (`std::meta`)
with `-std=c++26 -freflection`; Clang 23 is supported through the portable
ADL descriptor layer, which remains the stable cross-compiler interface.
Compiler-specific reflection backends can be added later without changing
format modules. Inherited and diamond members are supported experimentally
through the opt-in ADL `reflect_bases` hook returning
`reflect::engine::base<Base>` descriptors (experimental, opt-in API; see
[docs/usage/typed-reflection.md](docs/usage/typed-reflection.md)).

## SIMD and ISA dispatch

`reflect.simd` compiles per-ISA classifier partitions:

- x86-64: SSE2 baseline, SSE4.2, AVX2, and AVX-512BW (developer-only)
- AArch64: NEON
- portable fallback: SWAR word-at-a-time kernels

Automatic dispatch selects the best supported ISA at runtime: AVX2, SSE4.2,
SSE2, or SWAR on x86-64, NEON on AArch64, and SWAR elsewhere. It can be forced
with `REFLECT_ISA=swar|sse2|sse42|avx2|neon` or `set_isa_override`. On GCC,
ISA partitions are compiled with per-source flags; on Clang they use function
target attributes.

AVX-512 is developer-mode only: `best_isa()` never selects it automatically,
and AVX-512 kernels are compiled and testable but require both CPU support
(AVX-512F and AVX-512BW) and the `REFLECT_ENABLE_AVX512=1` environment gate,
after which `REFLECT_ISA=avx512` or `set_isa_override(isa::avx512)` can select
them explicitly. The benchmark workflow includes an Intel SDE AVX-512 job;
NEON is verified on a native ARM64 runner.

## Performance direction and measurements

The implementation is designed for throughput:

- 64-byte SIMD block classification with mask-to-tape structural scanning
- flat arena storage and 16-byte document nodes
- reserved builder arenas and reusable parser scratch buffers
- SWAR number parsing and `std::from_chars` fallback
- zero-copy unescaped strings in on-demand mode
- compact serializer with reserved output and custom shortest float/double formatting

Earlier internal ISA and mode measurements are archived in
[docs/results.md](docs/results.md). Emulated SDE/QEMU throughput is useful for
functional and relative ISA checks, not as a native performance claim.

### Fair comparison with Glaze and simdjson

A reproducible head-to-head benchmark against pinned Glaze `v9.1.0` and
simdjson `v5.5.0` uses identical payloads, compiler, flags
(`-O3 -DNDEBUG -march=native`), iteration count, and a checksum scheme verified
to produce identical results across all three libraries. The three-library
snapshot in `benchmarks/COMPARISON.md` (tree commit `111d4fc`, 2026-12-23,
AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, AVX2 native, GCC 16.0.1 and Clang
23.1.8, Release `-O3 -DNDEBUG -march=native`, 10 iterations x 3 rounds, median
wall MiB/s, 262,144-byte target payloads; GCC / Clang) reports:

| Operation (`records`) | Reflect | Glaze | simdjson |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 556.49 / 530.40 | 127.37 / 119.21 | 796.34 / 948.14 |
| DOM parse + full checksum | 275.62 / 200.12 | 98.43 / 93.88 | 346.70 / 274.66 |
| On-demand parse | 620.53 / 632.39 | 408.78 / 459.02 | 1397.19 / 1840.06 |
| On-demand key lookup | 211.51 / 248.63 | 239.57 / 265.44 | 596.23 / 716.54 |
| Typed `records` parse (DOM) | 599.62 / 361.39 | 564.53 / 513.15 | n/a |
| Typed `records` parse (on-demand) | 448.60 / 343.08 | 564.53 / 513.15 | 515.92 / 539.14 |
| DOM stringify | 189.18 / 219.70 | 237.57 / 247.71 | n/a |
| Typed stringify | 272.42 / 227.65 | 454.48 / 377.67 | n/a |

Glaze reports a single typed API row, and simdjson provides on-demand typed
extraction only. This 2026-12-23 snapshot is separate from the newer
2026-12-24 `1df15d5` performance snapshot above.

Full methodology, all payload shapes (`records`, `strings`, `numbers`,
`nested`), every mode, and reproduction instructions are in
[benchmarks/COMPARISON.md](benchmarks/COMPARISON.md) and
[docs/results.md](docs/results.md):

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

Benchmarks live in `benchmarks/` and emit machine-readable JSON. The
`Benchmarks` GitHub Actions workflow runs native x86 forced-ISA benchmarks
with GCC 16 and Clang 23 (plus the external Glaze/simdjson comparison with
Clang 23), AVX-512 under Intel SDE, x86 QEMU CPU-model comparisons (`qemu64`,
`max`, `Skylake-Server`, `Nehalem`), and native ARM64 NEON benchmarks.

## Documentation

- [docs/README.md](docs/README.md): documentation index covering API, usage,
  design, architecture, benchmarks, roadmap, and changelog.
- [docs/usage/README.md](docs/usage/README.md): structured usage guide for DOM,
  on-demand, typed reflection, error diagnostics, options, serializer options,
  clean toolkit, SIMD controls, formats, benchmarks, and tests. The
  [docs/usage.md](docs/usage.md) file is a compatibility index for existing
  links to the focused pages under [docs/usage/](docs/usage/README.md).
- [docs/api/README.md](docs/api/README.md): structured API reference with
  original/experimental, derived, and standard classification and exact clean,
  patch, stream, builder, io, and validate contracts. The compatibility
  index [docs/api-reference.md](docs/api-reference.md) maps each exported
  module to its domain page under [docs/api/](docs/api/README.md).
- [docs/architecture.md](docs/architecture.md): engine, SIMD, scanner,
  on-demand, clean toolkit, reflection, and format boundaries.
- [docs/format-guide.md](docs/format-guide.md): how to add a new format.
- [docs/usage/development.md](docs/usage/development.md#installed-package):
  installing Reflect and consuming the exported CMake package with
  `find_package(Reflect CONFIG REQUIRED)`, plus format additions, benchmarks,
  tests, CI, and cross-compilation.
- [docs/results.md](docs/results.md) and
  [benchmarks/COMPARISON.md](benchmarks/COMPARISON.md): measured results and
  fair comparison against Glaze and simdjson.
- [docs/design/](docs/design/): historical API and SIMD/engine design notes.
- [CHANGELOG.md](CHANGELOG.md): release notes and current capability history.

## Build and test

Requirements: CMake 4.0 or newer, Ninja, GCC 16 or newer, or Clang 23 or
newer. MSVC is not yet supported or verified: the default library has
guarded GNU attribute and 128-bit arithmetic fallbacks, but the Windows module
build, MSVC SIMD partition compilation (SSE4.2/AVX2/AVX-512), and a Windows CI
job are still outstanding.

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
matching `gcc-16`/`g++-16` and `clang-23`/`clang++-23` compilers from `PATH`.
Installing the library, `find_package(Reflect CONFIG REQUIRED)` consumer
examples, install prefixes, and exported target usage requirements are
documented in
[docs/usage/development.md](docs/usage/development.md#installed-package).

## Tests and CI

- 1626 named per-behavior CTest tests (verified in the current tree on
  2026-12-29), grouped by domain under `tests/<domain>/`, including `api.*`,
  `clean.*`, `patch.*`, `dom.*`, `dom_api.*`, `stability.*`, `stream.*`,
  `validate.*`, `builder.*`, `io.*`, `inheritance.*`, and `conformance.*`
  suites
- AArch64 NEON tests and benchmarks run natively on ARM64 CI runners
- test code must stay at least 2x library code LOC; the style check currently
  reports 2.19x (79,852 test LOC / 36,391 library LOC)
- every behavior has a named focused test registered with CTest
- labels include `engine`, `simd`, `lexer`, `scanner`, `ondemand`, `stream`,
  `validate`, `parser`, `serializer`, `reflection`, `inheritance`, `format`,
  `builder`, `io`, `patch`, `dom`, `dom_api`, `stability`, `conformance`,
  `final`, `perf_dom`, `perf_typed`, `perf_simd`, `api`, `clean`, `style`,
  and `architecture`

CI is smart about what it runs:

- style, architecture, and repository conformance checks run on every pull
  request; selector and checker self-tests validate the CI rules themselves
- code changes select only the affected test labels
- pushes to `main` run the full suite
- GCC 16 and Clang 23 build Debug and Release with warnings as errors
- GCC 16 and Clang 23 run ASan+UBSan sanitizers on selected tests
- Clang 23 runs the on-demand cache regression tests under ThreadSanitizer
- ARM64 NEON builds and runs selected tests natively on `ubuntu-24.04-arm`
- four Clang libFuzzer targets cover DOM/clean, on-demand, stream/patch, and
  typed/builder/inheritance surfaces; the `Fuzz` workflow runs each target for
  60 minutes on all available cores with ASan+UBSan
- the `Sanitizer stress` workflow runs two 60-minute full-suite ASan+UBSan
  loops (Clang 23 and GCC 16) on all available cores
- pull requests require at least one `type:*` and one `area:*` label, enforced
  by the label guard workflow; labels also drive test selection, full-suite
  triggers, and benchmark, fuzzing, docs, CodeQL, compiler, and platform plan
  hints without removing path-selected coverage
- Auto-label applies missing catalog labels from changed paths in the base
  branch context without executing pull request code; label changes rerun the
  CI plan
- CodeQL scans actions, C/C++, and Python on pushes to `main`, weekly on Sunday,
  and on pull requests labeled `codeql`
- pull requests labeled `needs fuzzing` run the Fuzz workflow with the
  manifest-derived, validated adaptive budget; manual dispatches keep the
  60-minute default with a 120-minute maximum, and the dispatch-only Sanitizer
  stress workflow validates its `budget_stress` plan with a 60-minute default
  and 120-minute maximum
- Dependabot checks GitHub Actions and the CI CMake requirement daily;
  vulnerability alerts, security updates, secret scanning, push protection, and
  private vulnerability reporting are enabled
- benchmark workflow runs the ISA/emulation matrix separately

The selection logic lives in `scripts/ci/select_tests.py`; path auto-labeling
lives in `scripts/ci/auto_label.py`; repository-level style and LOC rules live
in `scripts/ci/style_check.py`; repository conformance invariants live in
`scripts/ci/conformance_check.py` and the `conformance.*` CTest suite. The `style.*`/`architecture.*` CTest tests enforce
source formatting and module boundaries.

## Repository layout

```text
.
├── .github/                CI, benchmark matrix, issue forms, PR policy
├── assets/                 C++ logo used in this README
├── benchmarks/             JSON, clean, on-demand, typed, SIMD benchmark harnesses
├── cmake/toolchains/       aarch64 cross-compilation toolchain file
├── docs/                   architecture, roadmap, format guide, design docs
├── examples/               buildable usage examples
├── runtime/                ReflectSan standalone C ABI runtime library
├── scripts/ci/             test selection, style checks, benchmark runners
├── src/
│   ├── simd/               reflect.simd and ISA partitions
│   ├── engine/             DOM engine, reflection, format contract
│   ├── format/             format.cppm (reflect.format unified format API)
│   ├── sanitize/           reflect.sanitize core, runtime, shadow, and wrapper
│   ├── formats/json/       lexer.cppm, scanner.cppm, clean.cppm,
│   │                       ondemand.cppm, lazy_scan.cppm, stream.cppm,
│   │                       validate.cppm, parser.cppm, serializer.cppm,
│   │                       reflect.cppm, builder.cppm, io.cppm, patch.cppm,
│   │                       pointer.cppm, dom.cppm, format.cppm,
│   │                       float_format.cppm, json.cppm
│   └── reflect.cppm        project umbrella module
├── tests/                  focused CTest suite, grouped by domain
│   ├── engine/ parser/ scanner/ ondemand/ clean/ builder/ stream/
│   ├── patch/ api/ dom/ stability/ simd/ architecture/ conformance/
│   ├── sanitize/
│   └── framework/ fuzz/
├── tools/                  optional reflectsan CLI and Clang pass prototype
├── CMakeLists.txt
├── CMakePresets.json
├── CONTRIBUTING.md
├── LICENSE
└── README.md
```

## Roadmap

- [x] One format-agnostic engine with a compact flat document model
- [x] C++26 modules-only layout
- [x] JSON DOM lexer, parser, serializer, and reflection adapter
- [x] SIMD/SWAR layer with SSE2, SSE4.2, AVX2, and NEON; AVX-512BW developer-only opt-in
- [x] JSON SIMD scanner and on-demand mode with typed extraction
- [x] Structured error codes, located diagnostics, paths, parse options, and serializer options
- [x] Deterministic JSON clean toolkit (no heuristic repair)
- [x] JSON Patch (RFC 6902/6901) and deterministic diff
- [x] DOM/on-demand parity helpers and expanded reflection types/enums
- [x] Fluent JSON builder, file I/O, streams, and validation APIs
- [x] Format extension contract and guide
- [x] Multi-ISA benchmark CI with SDE, QEMU, and ARM64 NEON
- [x] Focused test suite, style checks, and smart CI
- [ ] Second format module to exercise the format guide end to end
- [ ] Further DOM/on-demand throughput work against Glaze and simdjson baselines
- [ ] P2996 compiler-reflection backend for GCC where available
- [x] Fuzzing and long-running sanitizer stress testing

## Contributing

Issues and Discussions are open to everyone. Pull requests are limited to the
maintainer while the architecture is unsettled. Read
[CONTRIBUTING.md](CONTRIBUTING.md) before proposing a change.

Security reports should follow [SECURITY.md](SECURITY.md) and must not be
opened as public issues.

## License

Reflect is available under the [Apache License 2.0](LICENSE). See
[NOTICE](NOTICE) for copyright information.
