# Architecture

This document describes the implemented MVP and its boundaries. Reflect is
still an experimental sketch, but the first engine and JSON format exist.

## One engine, many formats

```mermaid
flowchart LR
  engine["reflect.engine"]
  json["reflect.json"]
  future["reflect.&lt;format&gt;"]

  json --> engine
  future --> engine
```

- `reflect.engine` owns the format-neutral document model.
- `reflect.engine.reflection` owns stable ADL reflection descriptors and
  conversion between C++ types and engine documents.
- JSON lives in `src/formats/json/` and depends on the engine.
- The engine never imports a format module and contains no JSON code.
- Future formats are added under `src/formats/<name>/` as new modules.

## Modules only

All project C++ code is a C++26 named module. There are no project headers.

| Module | File |
| --- | --- |
| `reflect.engine` | `src/engine/engine.cppm` |
| `reflect.engine.reflection` | `src/engine/reflection.cppm` |
| `reflect.json.lexer` | `src/formats/json/lexer.cppm` |
| `reflect.json.parser` | `src/formats/json/parser.cppm` |
| `reflect.json.serializer` | `src/formats/json/serializer.cppm` |
| `reflect.json.reflect` | `src/formats/json/reflect.cppm` |
| `reflect.json` | `src/formats/json/json.cppm` |
| `reflect` | `src/reflect.cppm` |

Standard library headers are included only in the global module fragment.

## Engine document model

`reflect.engine` uses a flat, arena-backed document:

- node `0` is always null
- nodes store kind and scalar payload or an offset/length pair
- array elements, object members, and string bytes live in flat vectors
- `value` is a small view into its document
- `builder` appends nodes bottom-up and returns node indices
- `document` is move-only and owns its storage

`value` accessors return the zero/empty value on a type mismatch. Missing keys
and out-of-range indices return the null view. Object members can be read by
key or by position; array elements are read by index.

Errors are `reflect::engine::error{offset, message}` values. Parsing and
reflection return `std::expected`, not exceptions.

## Reflection

The stable reflection layer is an ADL customization point. A user defines a
function in the type's namespace:

```cpp
auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}
```

`reflect::engine::to_document` and `from_document` discover it through
argument-dependent lookup. This works across module boundaries, unlike an
explicit specialization of an exported class template.

Supported field types include bool, integral, floating, `std::string`,
`std::string_view`, `std::vector<T>`, `std::optional<T>`, and nested
reflectable structs. Missing non-optional fields, wrong types, and
out-of-range integers return errors.

GCC 16 and GCC 17 implement P2996 `std::meta` reflection with `-freflection`.
Clang 23 does not. The ADL layer keeps the public API portable; a GCC
compiler-reflection backend can be added without changing JSON modules.

## JSON format

`reflect.json.lexer`:

- cursor over a `std::string_view`
- SWAR scan for plain ASCII string runs
- lookup tables for whitespace, digits, hex digits, and UTF-8
- validates escapes, surrogate pairs, control characters, UTF-8, and number
  grammar
- reports byte offsets

`reflect.json.parser`:

- recursive descent with a nesting depth limit of 512
- uses `std::from_chars`
- stores integers as `int64` when possible, otherwise as `double`
- duplicate object keys use last-value-wins and keep the first position
- rejects trailing data and malformed syntax with byte-offset errors

`reflect.json.serializer`:

- compact output
- escapes quotes, backslashes, and control characters
- preserves UTF-8
- uses `std::to_chars`
- writes non-finite doubles as `null`

`reflect.json.reflect` exposes `parse<T>` and `stringify<T>` on top of the
parser, serializer, and engine reflection.

## Performance and compile time

Design choices aimed at throughput:

- flat arena instead of per-value heap allocation
- value views instead of owning variant trees
- SWAR/lookup-based lexing
- `std::from_chars` / `std::to_chars`
- reserved serializer output

Design choices aimed at compile time:

- modules instead of textual headers
- shallow templates
- format logic isolated in small modules

Measured numbers and comparisons belong in `benchmarks/`. No unmeasured claim
of being faster than Glaze or simdjson is made.

## Tests and CI

- Each behavior has a named test registered with CTest.
- Test code must be at least 2x library code LOC; the style check enforces it.
- Test labels match areas such as `engine`, `lexer`, `parser`, `serializer`,
  `reflection`, `style`, and `architecture`.
- `scripts/ci/select_tests.py` maps changed paths to labels.
- `scripts/ci/style_check.py` runs the style and architecture checks.
- Documentation-only changes run the style check; code changes run only the
  affected labels plus style/architecture; pushes to `main` run everything.

## Open questions

- How should a second format connect without adding engine branches?
- Which parts of P2996 should become the GCC backend?
- Should strings become zero-copy views into an owned input buffer?
- What is the right allocator strategy for very large documents?
- How should benchmark comparisons against Glaze and simdjson be vendored?
