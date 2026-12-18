# Roadmap

Reflect is a fully experimental project sketch. The current repository contains
no code. This roadmap describes the order in which the project may grow.

## Phase 0: structure and documentation

- [x] Define the folder structure.
- [x] Define one engine and many formats.
- [x] Decide that all future code uses C++26 named modules.
- [x] Add preliminary architecture documentation.
- [x] Add issue forms, labels, and the pull request policy.

## Phase 1: engine sketch

- [ ] Define the format-neutral engine boundary.
- [ ] Decide how formats are connected to the engine.
- [ ] Write the engine module interface sketch.
- [ ] Document what the engine does not own.

No parser work starts in this phase.

## Phase 2: JSON format sketch

- [ ] Define the first format module boundary.
- [ ] Document JSON scope and non-goals.
- [ ] Decide where format-specific types live.
- [ ] Add the first module skeleton and build system.

The parser itself remains a later milestone.

## Phase 3: first implementation

- [ ] Add the JSON lexer.
- [ ] Add the parser.
- [ ] Add a value model.
- [ ] Add diagnostics.
- [ ] Add conformance and regression tests.

## Phase 4: more formats

- [ ] Add a second format module.
- [ ] Prove that the engine stays format-agnostic.
- [ ] Document the format extension points.

## Phase 5: quality work

- [ ] Add fuzzing.
- [ ] Add benchmarks.
- [ ] Publish a scalar baseline.
- [ ] Evaluate SIMD only if measurements justify it.
- [ ] Evaluate reflection-based mapping.

## Rule

No phase is skipped because the architecture looks obvious. The engine and
format boundary is agreed on before implementation starts.
