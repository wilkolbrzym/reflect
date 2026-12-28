# Reflect TODO

Open optimization, correctness, API, and repository work is tracked in GitHub
issues. This file summarizes active tracked items; the linked issues are
authoritative for scope, verification, and status. Completed work and current
measurements are recorded in [CHANGELOG.md](CHANGELOG.md),
[docs/results.md](docs/results.md), and
[benchmarks/COMPARISON.md](benchmarks/COMPARISON.md).

## On-demand, scanner, and DOM performance

- On-demand lazy scanning and scanner/stage-1/stage-2 reuse parity with
  simdjson:
  [#86](https://github.com/wilkolbrzym/reflect/issues/86),
  [#89](https://github.com/wilkolbrzym/reflect/issues/89).
- DOM parse and validation gap, including padded-input tail loads:
  [#87](https://github.com/wilkolbrzym/reflect/issues/87),
  [#234](https://github.com/wilkolbrzym/reflect/issues/234).
- On-demand field access, key lookup, iteration, and positional indexing gaps:
  [#200](https://github.com/wilkolbrzym/reflect/issues/200),
  [#201](https://github.com/wilkolbrzym/reflect/issues/201),
  [#223](https://github.com/wilkolbrzym/reflect/issues/223),
  [#89](https://github.com/wilkolbrzym/reflect/issues/89).
- Lexer number, whitespace, and UTF-8 scan hot paths:
  [#252](https://github.com/wilkolbrzym/reflect/issues/252).
- Nested DOM object member staging and orphaned member writes:
  [#122](https://github.com/wilkolbrzym/reflect/issues/122).
- Typed DOM `parse<T>` key matching and direct value construction:
  [#520](https://github.com/wilkolbrzym/reflect/issues/520).
- Float and double shortest formatting and stringify number paths:
  [#196](https://github.com/wilkolbrzym/reflect/issues/196),
  [#263](https://github.com/wilkolbrzym/reflect/issues/263).
- Canonical clean string decode and escape normalization:
  [#319](https://github.com/wilkolbrzym/reflect/issues/319).
- Arena growth, reserve heuristics, and allocator customization for large
  documents: [#493](https://github.com/wilkolbrzym/reflect/issues/493).

## Correctness and stability

- Module audit for bounds, overflow/underflow, UTF-8 and escape validation,
  duplicate-key policies, depth clamping, trailing data, malformed numbers, and
  generic/optimized error-path parity:
  [#498](https://github.com/wilkolbrzym/reflect/issues/498).
- Lifetime, aliasing, move, and exception-safety audit across public APIs:
  [#521](https://github.com/wilkolbrzym/reflect/issues/521).
- Deterministic JSON conformance corpus:
  [#494](https://github.com/wilkolbrzym/reflect/issues/494).
- Enum serialization contract for unlisted `reflect_enum` values:
  [#490](https://github.com/wilkolbrzym/reflect/issues/490).

## API, compile time, and tests

- API ergonomics review across DOM, on-demand, writers, and diagnostics:
  [#499](https://github.com/wilkolbrzym/reflect/issues/499).
- Reflection metadata caching for compile time:
  [#497](https://github.com/wilkolbrzym/reflect/issues/497).
- Compile-time include and import overhead:
  [#500](https://github.com/wilkolbrzym/reflect/issues/500).
- Selector, CI manifest, and new test mapping parity:
  [#441](https://github.com/wilkolbrzym/reflect/issues/441),
  [#484](https://github.com/wilkolbrzym/reflect/issues/484).
- Keep the test-to-library LOC ratio at or above 2.0x:
  [#325](https://github.com/wilkolbrzym/reflect/issues/325).

## CI and documentation

- Format-specific CI labels for verifying format-agnostic engine boundaries:
  [#496](https://github.com/wilkolbrzym/reflect/issues/496).
- Current test count and LOC ratio documentation claims:
  [#347](https://github.com/wilkolbrzym/reflect/issues/347).
- Roadmap updates for implemented modules and features:
  [#478](https://github.com/wilkolbrzym/reflect/issues/478).
