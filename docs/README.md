# Documentation index

Reflect is an experimental C++26 project; all APIs and measurements may change
without notice. This page indexes the project documentation.

## User guides

- [usage/README.md](usage/README.md): structured usage guide for building
  Reflect and using DOM, on-demand, typed reflection, errors, options,
  serializer options, clean, patch, streams, validation, builder, I/O, SIMD
  controls, formats, benchmarks, and tests.
- [usage.md](usage.md): compatibility index for existing links to the focused
  pages under [usage/](usage/README.md).
- [api/README.md](api/README.md): structured API reference with
  original/experimental, derived, and standard classification and exact clean,
  patch, stream, builder, I/O, and validate contracts.
- [api/sanitize.md](api/sanitize.md): ReflectSan modules (`reflect.sanitize`,
  `reflect.sanitize.core`, `reflect.sanitize.runtime`, and
  `reflect.sanitize.shadow`), standalone `reflectsan_rt` C ABI library, and
  optional `reflectsan` CLI.
- [api-reference.md](api-reference.md): compatibility index and module
  coverage map that links every exported module to its domain page under
  [api/](api/README.md).
- [api/format-api.md](api/format-api.md): unified cross-format `reflect.format`
  API, traits, concepts, on-demand and stream framing adapters, JSON adapter,
  and format opt-in hooks.
- [format-guide.md](format-guide.md): step-by-step contract and checklist for
  adding a new format module.
- [automerge.md](automerge.md): fail-closed automerge queue contract, required
  checks, update credential split, serialization, retry/backoff, and failure
  recovery.
- [mvp-contract.md](mvp-contract.md): original MVP contract kept for history.

## Architecture and design

- [architecture.md](architecture.md): engine, reflection, format contract,
  SIMD, scanner, on-demand, clean toolkit, patch, stream, validation, builder,
  I/O, and format boundaries.
- [design/api-design.md](design/api-design.md): original public API design
  proposal and implementation reconciliation notes.
- [design/allocator-contract.md](design/allocator-contract.md): DOM and builder
  allocation contract, fixed bounded pooled allocator guarantees and limits,
  allocation-failure behavior, rationale for deferring public customization,
  and future extension constraints.
- [design/engine-simd-design.md](design/engine-simd-design.md): original SIMD
  and engine architecture design proposal.
- [design/reflectsan.md](design/reflectsan.md): ReflectSan fused sanitizer
  design, deterministic guarantees, prototype scope, and rollout plan.
- [design/reflectsan-benchmark.md](design/reflectsan-benchmark.md): ReflectSan
  benchmark protocol, configurations, checksums, and acceptance gates.
- [design/lazy-stage1-ondemand.md](design/lazy-stage1-ondemand.md): lazy
  stage-1 on-demand scan feasibility, contract, prototype, and tradeoffs.

## Project status and benchmarks

- [roadmap.md](roadmap.md): implemented phases and open work.
- [results.md](results.md): measured internal and fair comparison results,
  latest verified test counts, and CI coverage facts.
- [../benchmarks/README.md](../benchmarks/README.md): benchmark harnesses,
  payloads, ISA controls, emulation, and local reproduction.
- [../benchmarks/COMPARISON.md](../benchmarks/COMPARISON.md): full fair
  comparison methodology and result table against Glaze and simdjson.
- [../CHANGELOG.md](../CHANGELOG.md): chronological record of capabilities,
  fixes, and verification.
- [../README.md](../README.md): project overview, quick start, and status.
