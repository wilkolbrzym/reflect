# JSON format

The JSON format is built on top of `reflect.engine` and `reflect.simd`.

| Module | Role |
| --- | --- |
| `reflect.json.scanner` | SIMD structural scan, mask/tape construction, UTF-8 checks |
| `reflect.json.ondemand` | Lazy document/value view, key lookup, deferred decode |
| `reflect.json.lexer` | Scalar cursor, SWAR ASCII scanning, escapes, number grammar |
| `reflect.json.parser` | Recursive descent DOM parser, depth limit 512, byte offsets |
| `reflect.json.serializer` | Compact output, escaping, `std::to_chars` |
| `reflect.json.reflect` | Typed `parse<T>` and `stringify<T>` |
| `reflect.json` | Umbrella exporting the JSON modules |

The DOM parser is the eager path: it scans and materializes a flat engine
document for general access and typed conversion. The on-demand path keeps a
lazy view over the scanner output so selective key reads avoid decoding the
whole document. Both paths report byte offsets in `reflect::engine::error`
values instead of throwing.

Public entry points live in `reflect.json`: `parse`, `parse<T>`, `stringify`,
and `stringify<T>`.

Current policies: strict RFC 8259 syntax, UTF-8 validation, duplicate keys use
last-value-wins with first-position retention, and malformed input returns an
error value. The scanner imports the engine and SIMD layers; the on-demand
module imports the scanner and engine reflection; neither imports the parser
or serializer.
