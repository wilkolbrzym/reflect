# Reflect usage guide

This guide covers building Reflect and using every public mode: DOM,
on-demand, typed reflection, diagnostics and parse options, checked access,
serialization options, the deterministic `reflect.json.clean` toolkit, JSON
Patch, streams, validation, the fluent builder, file I/O, and SIMD controls.
All Reflect-specific APIs are experimental; see
[../api-reference.md](../api-reference.md) for the compatibility index and
module map, the [API reference](../api/README.md) domain pages for
signatures, exact clean/patch/stream contracts, and the
original/derived/standard classification, and the
[API ergonomics review](../api/ergonomics-review.md) for cross-mode
semantics, error surfaces, writer option defaults, and recommended patterns.

The single-page [../usage.md](../usage.md) is kept as a compatibility index
that points to the pages below.

## Guide map

| Page | Contents |
| --- | --- |
| [getting-started.md](getting-started.md) | Requirements, CMake presets, examples, tests, and a quick tour |
| [errors-and-options.md](errors-and-options.md) | `result<T>`, error codes, diagnostics, parse options, duplicate policies, limits |
| [dom.md](dom.md) | DOM parsing, value access, checked access, JSON Pointer, parity helpers, padded input and `dom::parser` facade |
| [ondemand.md](ondemand.md) | Lazy on-demand parsing, views, lifetimes, checked getters, typed extraction |
| [lazy-scan.md](lazy-scan.md) | Experimental stage-1 lazy scan, chosen accessor/allocation contract, differences from on-demand |
| [typed-reflection.md](typed-reflection.md) | `reflect_fields`, `reflect_enum`, `reflect_bases`, typed parse/stringify |
| [serialization.md](serialization.md) | `write_options`, `stringify`, `stringify_to` |
| [clean.md](clean.md) | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| [stream.md](stream.md) | `parse_many`, owning streams, typed streams, framing formats |
| [validate.md](validate.md) | `validate`, `is_valid`, `validate_many`, top-level clean wrappers |
| [patch.md](patch.md) | RFC 6902 JSON Patch and deterministic `diff`/`diff_json` |
| [builder.md](builder.md) | Low-level `engine::builder` and fluent `json::builder` |
| [io.md](io.md) | Binary-safe text and JSON file helpers |
| [simd.md](simd.md) | ISA dispatch, overrides, block masks, scans, number parsing |
| [cookbook.md](cookbook.md) | Task-oriented recipes mapped to runnable examples |
| [development.md](development.md) | Installed package usage, format additions, benchmarks, tests, CI, cross-compilation |

## Runnable examples

Every major feature area has a runnable example under `examples/<domain>/`.
The examples are registered with CTest under the `examples` label and domain
labels, and each test checks the exit status and exact expected output. See
[getting-started.md](getting-started.md#examples-and-tests) and
[cookbook.md](cookbook.md#examples-by-feature).

## Documentation history

Earlier releases kept the full guide in `docs/usage.md`. That path remains a
compatibility index; new documentation lives in this directory.
