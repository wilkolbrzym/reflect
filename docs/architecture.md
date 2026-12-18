# Architecture sketch

This is preliminary documentation. Nothing described here is implemented yet.

## One engine, many formats

Reflect has one engine and multiple format modules.

```mermaid
flowchart LR
  engine["reflect.engine"]
  json["reflect.json"]
  future["reflect.&lt;format&gt;"]

  json --> engine
  future --> engine
```

- The engine owns format-neutral concepts and orchestration.
- A format module owns syntax and conversion for one document format.
- JSON is the first format.
- Future formats are added as new modules, not as engine branches.
- The engine never imports a format module.

## Modules only

All future project C++ code is written as C++ named modules.

- Module interface files use the `.cppm` extension.
- There are no project headers and no header-based public API.
- The engine module is `reflect.engine`.
- The JSON format module is `reflect.json`.
- Additional formats follow the pattern `reflect.<format>`.
- A future umbrella module `reflect` may export the engine and enabled
  formats.

The exact build setup is intentionally not defined yet. It will be added only
after the first module boundaries are agreed on.

## Planned dependency direction

```text
src/formats/<format>  ->  src/engine
src/engine            ->  format-neutral code only
tests                 ->  engine or format modules
examples              ->  public modules
benchmarks            ->  public modules
```

A format module may use the engine. The engine must not know which formats
exist.

## Planned folders

| Path | Purpose | Current state |
| --- | --- | --- |
| `src/engine/` | One format-agnostic engine | Placeholder only |
| `src/formats/json/` | First format | Placeholder only |
| `src/formats/<format>/` | Future formats | Not created yet |
| `tests/` | Module tests | Placeholder only |
| `examples/` | Usage examples | Placeholder only |
| `benchmarks/` | Performance work | Placeholder only |

## Non-goals for now

- Parser implementation.
- Public API design beyond the engine/format boundary.
- Build system and CI.
- Compatibility with older C++ standards.
- A release process.

## Open questions

- Which format-neutral concepts belong to the engine?
- Does the engine expose a document model, a cursor, or both?
- How are formats registered without creating an engine dependency on them?
- Which parts of C++26 reflection are stable enough to use?
- When should the first build system be added?

These questions are answered before code is written.
