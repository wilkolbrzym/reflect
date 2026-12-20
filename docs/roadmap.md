# Roadmap

Reflect is fully experimental. The engine, reflection layer, format contract,
SIMD layer, JSON format, and benchmark scaffolding are now implemented. This
roadmap records what exists and what comes next.

## Phase 0: structure and documentation

- [x] Define the folder structure.
- [x] Define one engine and many formats.
- [x] Decide that all code uses C++26 named modules.
- [x] Add issue forms, labels, and pull request policy.

## Phase 1: engine

- [x] Flat arena document, value views, and builder.
- [x] Error values with byte offsets.
- [x] ADL reflection descriptors and generic `to_document` / `from_document`.
- [x] Move-only document ownership.
- [x] Format extension contract (`reflect.engine.format`) with ADL hooks and
      generic parse/stringify adapters.
- [ ] Allocator customization for large documents.
- [ ] Zero-copy string views for unescaped input.

## Phase 2: JSON format

- [x] SWAR/table lexer with UTF-8 validation.
- [x] SIMD structural scanner with per-ISA kernels and runtime dispatch.
- [x] On-demand lazy document/value access with key lookup and deferred
      decoding.
- [x] Recursive-descent DOM parser with depth limit.
- [x] Compact serializer.
- [x] Typed `parse<T>` and `stringify<T>`.
- [ ] Expanded conformance corpus.
- [ ] Fuzzing.
- [ ] Benchmark numbers against Glaze and simdjson.

## Phase 3: test and CI hardening

- [x] Named CTest tests for every component.
- [x] Test LOC at least 2x library LOC.
- [x] Style and architecture checks.
- [x] Smart path-based test selection in CI.
- [x] Benchmark harness with parse, typed, on-demand, and SIMD scenarios.
- [ ] GCC 17 snapshot job with P2996 reflection experimenting.
- [ ] MSVC CI job once the module build is verified on Windows.

## Phase 4: more formats

- [x] Define and test the format extension contract.
- [x] Prove the contract with an in-test second format frontend.
- [x] Document the format extension guide and checklist.
- [ ] Add a second production format module.
- [ ] Prove the engine stays format-agnostic with separate format CI labels.

## Phase 5: advanced experiments

- [ ] Evaluate P2996 compiler reflection as a GCC backend.
- [ ] Evaluate allocator and zero-copy input strategies.
- [ ] Add fuzzing for scanners, parsers, and format frontends.
- [ ] Publish reproducible benchmark methodology and comparisons.

## Rule

The engine boundary is agreed on before a format is added. The JSON format is
the reference implementation for future formats.
