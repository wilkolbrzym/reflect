# Examples

Buildable examples of the public modules.

- `basic.cpp`: parse a JSON document, access values, and serialize it back.
- `reflective.cpp`: serialize and parse a struct through ADL `reflect_fields`.
- `ondemand.cpp`: lazy zero-copy parsing, iteration, and JSON Pointer lookup.

Examples link `reflect::reflect` and import `reflect`. The examples show the
basic compatibility API; modern error diagnostics, options, checked access,
and the deterministic `reflect.json.clean` toolkit are demonstrated in
`docs/usage.md`.
