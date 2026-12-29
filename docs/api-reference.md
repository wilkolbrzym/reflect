# API reference (compatibility index)

Reflect is experimental. The Reflect-specific symbols documented through this
entry point are experimental project API and may change without notice.

The API reference is now organized as an index plus domain pages under
[docs/api/](api/README.md). This file remains the stable entry point for
existing links and as a module coverage map.

## Where to find each contract

- [API index and shared conventions](api/README.md): error model, policy
  defaults, ownership, lifetimes, thread safety, and the full module map.
- Core engine:
  - [core/engine.md](api/core/engine.md) - `reflect.engine`
  - [core/reflection.md](api/core/reflection.md) - `reflect.engine.reflection`
  - [core/format.md](api/core/format.md) - `reflect.engine.format`
  - [format-api.md](api/format-api.md) - `reflect.format` unified format API
  - [core/simd.md](api/core/simd.md) - `reflect.simd`
- JSON format:
  - [json/README.md](api/json/README.md) - JSON overview and umbrella notes
  - [json/scanner.md](api/json/scanner.md) - `reflect.json.scanner`
  - [json/parser.md](api/json/parser.md) - `reflect.json.parser`
  - [json/lexer.md](api/json/lexer.md) - `reflect.json.lexer`
  - [json/serializer.md](api/json/serializer.md) - `reflect.json.serializer`
  - [json/float_format.md](api/json/float_format.md) - `reflect.json.float_format`
  - [json/reflect.md](api/json/reflect.md) - `reflect.json.reflect`
  - [json/clean.md](api/json/clean.md) - `reflect.json.clean`
  - [json/ondemand.md](api/json/ondemand.md) - `reflect.json.ondemand`
  - [json/lazy_scan.md](api/json/lazy_scan.md) - `reflect.json.lazy_scan`
  - [json/stream.md](api/json/stream.md) - `reflect.json.stream`
  - [json/validate.md](api/json/validate.md) - `reflect.json.validate`
  - [json/builder.md](api/json/builder.md) - `reflect.json.builder`
  - [json/io.md](api/json/io.md) - `reflect.json.io`
  - [json/patch.md](api/json/patch.md) - `reflect.json.patch`
  - [json/pointer.md](api/json/pointer.md) - `reflect.json.pointer`
  - [json/dom.md](api/json/dom.md) - `reflect.json.dom`

## Module map

The umbrella module is `reflect` (`import reflect;`), which exports
`reflect.simd`, `reflect.engine`, `reflect.engine.reflection`,
`reflect.engine.format`, `reflect.format`, and `reflect.json`. The
`reflect.json` umbrella exports scanner, clean, on-demand, lazy scan, stream,
validate, parser, float_format, serializer, reflection, builder, io, patch,
pointer, dom, and format; `reflect.json.lexer` is imported directly.

| Module | Documentation |
| --- | --- |
| `reflect` | [API index](api/README.md) |
| `reflect.simd` | [core/simd.md](api/core/simd.md) |
| `reflect.engine` | [core/engine.md](api/core/engine.md) |
| `reflect.engine.reflection` | [core/reflection.md](api/core/reflection.md) |
| `reflect.engine.format` | [core/format.md](api/core/format.md) |
| `reflect.format` | [format-api.md](api/format-api.md) |
| `reflect.sanitize` | [sanitize.md](api/sanitize.md) |
| `reflect.sanitize.core` | [sanitize.md](api/sanitize.md) |
| `reflect.sanitize.runtime` | [sanitize.md](api/sanitize.md) |
| `reflect.sanitize.shadow` | [sanitize.md](api/sanitize.md) |
| `reflect.json` | [json/README.md](api/json/README.md) |
| `reflect.json.scanner` | [json/scanner.md](api/json/scanner.md) |
| `reflect.json.clean` | [json/clean.md](api/json/clean.md) |
| `reflect.json.ondemand` | [json/ondemand.md](api/json/ondemand.md) |
| `reflect.json.lazy_scan` | [json/lazy_scan.md](api/json/lazy_scan.md) |
| `reflect.json.lexer` | [json/lexer.md](api/json/lexer.md) |
| `reflect.json.parser` | [json/parser.md](api/json/parser.md) |
| `reflect.json.serializer` | [json/serializer.md](api/json/serializer.md) |
| `reflect.json.float_format` | [json/float_format.md](api/json/float_format.md) |
| `reflect.json.reflect` | [json/reflect.md](api/json/reflect.md) |
| `reflect.json.builder` | [json/builder.md](api/json/builder.md) |
| `reflect.json.io` | [json/io.md](api/json/io.md) |
| `reflect.json.patch` | [json/patch.md](api/json/patch.md) |
| `reflect.json.pointer` | [json/pointer.md](api/json/pointer.md) |
| `reflect.json.dom` | [json/dom.md](api/json/dom.md) |
| `reflect.json.stream` | [json/stream.md](api/json/stream.md) |
| `reflect.json.validate` | [json/validate.md](api/json/validate.md) |
| `reflect.json.format` | [format-api.md](api/format-api.md) |

The opt-in standalone ReflectSan C ABI static library target `reflectsan_rt`
is documented in [api/sanitize.md](api/sanitize.md) under "C ABI runtime
library"; it has no C++ module name and is built only when
`REFLECTSAN_ENABLE` or `REFLECTSAN_WITNESS` is enabled.

## Corrections from the previous single-page reference

The domain pages are authoritative. The following previously stated details
were stale or incomplete and are corrected there:

- AVX-512 dispatch is developer-gated: `best_isa()` never selects AVX-512,
  and `is_isa_supported(isa::avx512)` / `set_isa_override(isa::avx512)`
  require both CPU support (AVX-512F and AVX-512BW) and
  `REFLECT_ENABLE_AVX512=1`. See [core/simd.md](api/core/simd.md).
- Typed serialization uses a direct typed writer for types supported by the
  flat typed serializer when `write_options` are at their defaults or when
  `pretty` is enabled without `sort_keys`; other non-default option
  combinations, unsupported direct types, and types with `reflect_bases` fall
  back to DOM serialization. See [json/serializer.md](api/json/serializer.md).
- On-demand `current_depth()` computes nesting from the compact tape in
  O(ancestors and preceding siblings), skipping complete sibling subtrees, and
  `value::find_field`/`find_field_unordered` are aliases of `find()`.
  See [json/ondemand.md](api/json/ondemand.md).
- The lexer `cursor` exposes a public `validate_utf8` field, and
  `scanner::decode_string`/`validate_string` populate `offset`, `message`,
  and `code` on failure without calling `locate_error`.
  See [json/lexer.md](api/json/lexer.md) and
  [json/scanner.md](api/json/scanner.md).

## Classification

- **Experimental project API**: Reflect names and behavior documented in the
  domain pages.
- **Derived conventions**: JSON syntax and values follow RFC 8259, JSON
  Pointer follows RFC 6901, JSON Patch follows RFC 6902, JSON text sequences
  follow the RFC 7464 record-separator convention, and UTF-8 follows RFC
  3629. Stream framing covers common NDJSON/JSON Lines conventions.
- **Standard elements**: C++ standard library types and mechanisms, including
  `std::expected`, `std::string_view`, `std::optional`,
  `std::filesystem::path`, `std::from_chars`, `std::to_chars`, concepts, and
  C++26 modules. FNV-1a is used unchanged by `fingerprint`. Glaze, simdjson,
  Intel SDE, QEMU, CMake, Ninja, and CTest are benchmark or CI tools only and
  are not linked into the library.
