# JSON format

The first format is built on top of `reflect.engine`.

| Module | Role |
| --- | --- |
| `reflect.json.lexer` | Cursor, SWAR ASCII scanning, escapes, UTF-8, number grammar |
| `reflect.json.parser` | Recursive descent, depth limit 512, byte-offset errors |
| `reflect.json.serializer` | Compact output, escaping, `std::to_chars` |
| `reflect.json.reflect` | Typed `parse<T>` and `stringify<T>` |
| `reflect.json` | Umbrella exporting the JSON modules |

Public entry points live in `reflect.json`: `parse`, `parse<T>`, `stringify`,
and `stringify<T>`.

Current policies: strict RFC 8259 syntax, UTF-8 validation, duplicate keys use
last-value-wins, and malformed input returns an error value instead of
throwing.
