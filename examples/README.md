# Examples

Buildable examples of the public modules.

- `basic.cpp`: parse a JSON document, access values, and serialize it back.
- `reflective.cpp`: serialize and parse a struct through ADL `reflect_fields`.
- `ondemand.cpp`: lazy zero-copy parsing, iteration, and JSON Pointer lookup.

Examples link `reflect::reflect` and import `reflect`. The examples show the
basic compatibility API; modern error diagnostics, options, checked access,
DOM/on-demand parity helpers, the deterministic `reflect.json.clean` toolkit,
JSON Patch, builder, streams, validation, and file I/O are demonstrated in
`docs/usage.md` (for example `reflect::json::patch::apply_patch`/`diff_json`,
`reflect::json::builder`, `reflect::json::parse_many`,
`reflect::json::validate`, and `reflect::json::io`).
