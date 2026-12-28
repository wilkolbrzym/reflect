# JSON format modules

The JSON frontend lives under `src/formats/json/` and is built on
`reflect.engine` and `reflect.simd`.

| Module | Documentation | Role |
| --- | --- | --- |
| `reflect.json` | this page | Umbrella |
| `reflect.json.scanner` | [scanner.md](scanner.md) | Strict syntax/tape scanner |
| `reflect.json.parser` | [parser.md](parser.md) | DOM materialization |
| `reflect.json.lexer` | [lexer.md](lexer.md) | Low-level cursor API |
| `reflect.json.float_format` | [float_format.md](float_format.md) | Shortest round-trip float/double formatting primitives |
| `reflect.json.serializer` | [serializer.md](serializer.md) | DOM/typed serialization |
| `reflect.json.reflect` | [reflect.md](reflect.md) | Typed parse, DOM access, parity helpers |
| `reflect.json.clean` | [clean.md](clean.md) | Deterministic cleanup/inspection |
| `reflect.json.ondemand` | [ondemand.md](ondemand.md) | Lazy tape-backed views and pointer queries |
| `reflect.json.lazy_scan` | [lazy_scan.md](lazy_scan.md) | Experimental stage-1 lazy scan |
| `reflect.json.stream` | [stream.md](stream.md) | Multi-document streams |
| `reflect.json.validate` | [validate.md](validate.md) | Validation and clean wrappers |
| `reflect.json.builder` | [builder.md](builder.md) | Fluent construction |
| `reflect.json.io` | [io.md](io.md) | File helpers |
| `reflect.json.patch` | [patch.md](patch.md) | RFC 6902 apply/diff |
| `reflect.json.pointer` | [pointer.md](pointer.md) | RFC 6901 token parse/format, lookup, and setter |
| `reflect.json.dom` | [dom.md](dom.md) | Padded input types and stateful DOM parser facade |
| `reflect.json.format` | [../format-api.md](../format-api.md) | JSON adapter for `reflect.format` |

## Umbrella module `reflect.json`

`export module reflect.json;` export-imports:

```cpp
export import reflect.json.scanner;
export import reflect.json.clean;
export import reflect.json.ondemand;
export import reflect.json.lazy_scan;
export import reflect.json.stream;
export import reflect.json.validate;
export import reflect.json.parser;
export import reflect.json.float_format;
export import reflect.json.serializer;
export import reflect.json.reflect;
export import reflect.json.builder;
export import reflect.json.io;
export import reflect.json.patch;
export import reflect.json.pointer;
export import reflect.json.dom;
export import reflect.json.format;
```

Notes:

- `reflect.json.lexer` is intentionally not exported by the umbrella; import
  `reflect.json.lexer` directly.
- `reflect.json.reflect` export-imports `reflect.json.serializer`, so
  `write_options`, `stringify`, and `stringify_to` in namespace
  `reflect::json` are available when importing either `reflect.json` or
  `reflect.json.reflect`.
- Importing `reflect` (top-level umbrella) exports `reflect.simd`,
  `reflect.engine`, `reflect.engine.reflection`, `reflect.engine.format`,
  `reflect.format`, and `reflect.json`.
- The `reflect.json.stream`, `reflect.json.validate`, and `reflect.json.dom`
  modules also add convenience aliases/wrappers in namespace `reflect::json`
  (see their pages). `reflect.json.io` exposes its helpers only in namespace
  `reflect::json::io`; it adds no `reflect::json` aliases.

## Namespace `reflect::json` surface

After `import reflect.json;` (or `import reflect;`), these names in namespace
`reflect::json` are directly available:

- From `reflect.json.reflect`: aliases `parse_options`, `document`, `value`;
  functions `parse` and `parse<T>`; `to_document`, `try_to_document`,
  `from_document`, `from_value`; checked `get`/`get_path`/`find_path`; DOM
  parity helpers `get_array`, `get_object`, `get_bool`, `get_int64`,
  `get_double`, `get_string`, and `count_elements`; pointer token helpers
  `escape_pointer_token`, `unescape_pointer_token`, `build_pointer`, and
  `parse_pointer_tokens`.
- From `reflect.json.serializer` (also export-imported by
  `reflect.json.reflect`): `write_options`, `stringify`, `stringify_to`, and
  `try_stringify`.
- From `reflect.json.float_format`: `write_float_decimal` and
  `write_double_decimal` in namespace `reflect::json::detail` (serializer
  primitives, not general JSON entry points).
- From `reflect.json.stream`: aliases `stream_format`, `stream_options`,
  `stream_document`, `document_stream`, `owning_document_stream`,
  `parse_many`, `parse_many_owning`, `parse_many_typed`.
- From `reflect.json.validate`: aliases `pretty_options`,
  `canonical_options`, `prune_options`, `merge_options`, `conflict_policy`,
  `digest`; validation functions `validate`, `is_valid`, `validate_many`,
  `is_valid_many`; clean wrappers `minify`, `pretty`, `canonical`, `prune`,
  `merge`, `fingerprint`, `shape`.
- From `reflect.json.builder`: `builder_options`, `builder`.
- From `reflect.json.pointer`: `token_sequence`, `parse`, `format`,
  `resolve`, `find`, `contains`, and `set` in namespace
  `reflect::json::pointer` (`set` returns a modified deep copy and leaves the
  source unchanged; see [pointer.md](pointer.md)).
- From `reflect.json.ondemand`: pointer queries `resolve`, `find`, and
  `contains` over on-demand `value`, `document`, and `owning_document` handles
  in namespace `reflect::json::ondemand` (see [ondemand.md](ondemand.md)).
- From `reflect.json.lazy_scan`: `event`, `cursor_status`, `lazy_document`,
  `cursor`, and `view` in namespace `reflect::json::lazy`.
- From `reflect.json.format`: `tag`, `frontend`, and the `reflect.format` ADL
  hooks in namespace `reflect::json`; see [../format-api.md](../format-api.md).
- From `reflect.json.dom`: aliases `padded_string` and `padded_string_view`;
  the stateful parser facade lives in `reflect::json::dom::parser`.
- From `reflect.json.lazy_scan`: experimental lazy stage-1 cursor and on-demand
  views in namespace `reflect::json::lazy`.

Module-specific namespaces stay authoritative: `reflect::json::scanner`,
`reflect::json::parser`, `reflect::json::lexer`, `reflect::json::clean`,
`reflect::json::ondemand`, `reflect::json::lazy`, and
`reflect::json::io`/`patch`/`pointer`/`dom` (with `io::`, `patch::`, `pointer::`,
and `dom::` holding their own functions and aliases). `reflect.json.clean` also
exposes the clean functions in `reflect::json::clean`; the top-level wrappers
forward to them.

## Shared JSON behavior

- Syntax follows strict RFC 8259 JSON: no comments, no trailing commas, no
  single quotes, no unquoted keys, no NaN/Infinity literals. Input is read
  without requiring SIMD padding beyond `input.size()`.
- Default options (`reflect::engine::format::parse_options`):
  `max_depth = 512`, `allow_trailing = false`, `validate_utf8 = true`,
  `duplicates = duplicate_keys::last_wins`. The effective depth limit is
  clamped to `hard_max_depth = 4096`. The recursive DOM parser additionally
  caps container nesting at `1024`; scanner/on-demand/stream/builder paths
  accept up to the clamped `4096` limit. Depth `0` permits a scalar root only;
  `N` permits `N` levels of container nesting. Reflection conversion and
  serialization bound container nesting at `engine::reflection_max_depth`
  (4096).
- UTF-8 validation applies to raw bytes in strings. `\u` escapes, surrogate
  pairs, and other escape syntax are always validated strictly even when
  `validate_utf8` is false.
- Duplicate object keys: `last_wins` (default) keeps the last value at the
  first key position; `first_wins` keeps the first value and position;
  `reject` fails with `error_code::duplicate_key` at the duplicate key.
  Scanner/parser/on-demand/stream/builder honor the configured policy. On-demand
  iteration still visits duplicate members in source order.
- Trailing data: rejected with `trailing_data` unless `allow_trailing = true`;
  when accepted, bytes after the first complete value are not validated.
- Numeric range policies differ by layer:
  - The scanner and `validate` check number grammar only and accept arbitrary
    finite-syntax exponent spellings such as `1e999` or `1e-400`.
  - The DOM parser rejects overflow/non-finite conversion and nonzero
    underflow-to-zero as `number_out_of_range`.
  - On-demand parse accepts the full lexical range; checked `get_double` and
    typed parsing reject non-finite/overflow results with
    `number_out_of_range`, while nonzero underflow converts to signed zero.
  - `clean::minify` and `clean::pretty` preserve number lexemes and accept
    overflow spellings; `clean::canonical` normalizes numbers and rejects
    overflow/non-finite with `number_out_of_range`.
- Input larger than `std::uint32_t` offsets is rejected with
  `error_code::custom` and message `"input too large"` by scanner/DOM/on-demand
  parse paths backed by 32-bit tape/document offsets.
- File reads through `reflect.json.io` accept regular files only, default to
  `max_text_file_bytes` (`std::numeric_limits<std::uint32_t>::max()`), and
  accept an optional `max_bytes` limit; read allocation failures are returned
  as `custom` errors. See [io.md](io.md).
- Errors carry `code`, byte `offset`, and 1-based `line`/`column` when located;
  pointer/conversion paths use `/`-separated segments with `~0`/`~1` escaping.

## Import dependencies

- Scanner imports engine, format, SIMD, and sanitize core/runtime (witness
  builds).
- Parser imports engine, format, lexer, SIMD, and sanitize core/runtime
  (witness builds).
- Lexer imports engine and SIMD.
- Float format has no Reflect module imports and is imported by the serializer.
- Serializer imports engine, engine reflection, SIMD, float format, and
  sanitize runtime (witness builds).
- Reflect imports engine, format, reflection, on-demand, parser, and exports
  serializer.
- Clean imports engine, format, parser, scanner, serializer, and SIMD.
- On-demand imports engine, format, reflection, scanner, pointer, SIMD, and
  sanitize runtime (witness builds).
- Lazy scan imports engine, format, on-demand, scanner, and SIMD.
- Stream imports engine, format, reflection, on-demand, SIMD, and sanitize
  core/runtime (witness builds).
- Validate imports engine, format, SIMD, clean, scanner, and stream.
- Builder imports engine, format, reflection, and serializer.
- I/O imports engine, format, parser, and serializer.
- Patch imports engine, format, parser, and sanitize core/runtime (witness
  builds).
- Pointer imports engine only.
- Dom imports engine, format, parser, stream, and validate.
- Format adapter imports engine, format contract, `reflect.format`, on-demand,
  parser, serializer, stream, and validate.
