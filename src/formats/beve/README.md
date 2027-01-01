# BEVE format (experimental, 0.x)

The BEVE binary format frontend lives in `src/formats/beve/` and builds on
`reflect.engine` and `reflect.engine.format`.

| Module | Role |
| --- | --- |
| `reflect.beve.parser` | Recursive BEVE value parser and typed-array decoding into engine documents |
| `reflect.beve.serializer` | Deterministic canonical BEVE document encoding |
| `reflect.beve.format` | BEVE tag, format name, and ADL `format_parse`/`format_stringify` hooks |
| `reflect.beve` | Umbrella exporting parser, serializer, and format modules |

The frontend is experimental (`0.x`): wire encoding is deterministic and
tested, while the module surface and canonical output choices may change until
the core API/ABI policy is frozen. See [docs/api/beve.md](../../docs/api/beve.md)
for the wire contract, parse options, error model, and canonical encoding
rules.

BEVE has no stream, on-demand, builder, clean, pointer, or patch modules. The
`reflect.format` `validate` entry point falls back to parsing because no
native `format_validate` hook is provided.
