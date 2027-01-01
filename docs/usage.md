# Usage guide (compatibility index)

The Reflect usage guide has moved to focused pages under
[`docs/usage/`](usage/README.md). This file remains as a stable compatibility
index for existing links.

Start with the guide index: [usage/README.md](usage/README.md).

## Pages

- [usage/getting-started.md](usage/getting-started.md): requirements, CMake
  presets, build and test commands, runnable examples, quick tour.
- [usage/errors-and-options.md](usage/errors-and-options.md): error model,
  codes, diagnostics, parse options, duplicate policies, limits.
- [usage/dom.md](usage/dom.md): DOM parsing, value API, checked access,
  JSON Pointer, parity helpers, JSON policy.
- [usage/ondemand.md](usage/ondemand.md): lazy on-demand parsing, lifetimes,
  lookups, checked getters, typed extraction.
- [usage/lazy-scan.md](usage/lazy-scan.md): experimental stage-1 lazy scan,
  chosen accessor/allocation contract, differences from on-demand.
- [usage/typed-reflection.md](usage/typed-reflection.md): `reflect_fields`,
  `reflect_enum`, `reflect_bases`, typed parse/stringify.
- [usage/serialization.md](usage/serialization.md): `write_options`,
  `stringify`, `stringify_to`.
- [usage/clean.md](usage/clean.md): deterministic minify, pretty, canonical,
  prune, merge, fingerprint, and shape.
- [usage/stream.md](usage/stream.md): multi-document streams and framing
  formats.
- [usage/validate.md](usage/validate.md): single and multi-document
  validation.
- [usage/patch.md](usage/patch.md): RFC 6902 JSON Patch and deterministic
  diffs.
- [usage/builder.md](usage/builder.md): low-level and fluent builders.
- [usage/io.md](usage/io.md): binary-safe text and JSON file helpers.
- [usage/simd.md](usage/simd.md): ISA dispatch, overrides, kernels.
- [usage/cookbook.md](usage/cookbook.md): task recipes and migration notes.
- [usage/development.md](usage/development.md): adding formats, benchmarks,
  tests, CI, and cross-compilation.

## Other references

- [api-reference.md](api-reference.md): compatibility index and module map
  with original/derived/standard classification; see
  [api/README.md](api/README.md) for per-module signatures and contracts.
- [architecture.md](architecture.md): engine, SIMD, scanner, on-demand,
  clean, patch, stream, validation, builder, io, reflection, and format
  boundaries.
- [format-guide.md](format-guide.md): adding a format.
- [../examples/README.md](../examples/README.md): runnable examples by domain.
