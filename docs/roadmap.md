# Roadmap

Reflect is fully experimental. The engine, reflection layer, format contract,
SIMD layer, JSON format, and benchmark scaffolding are now implemented. This
roadmap records what exists and what comes next.

## Phase 0: structure and documentation

- [x] Define the folder structure.
- [x] Define one engine and many formats.
- [x] Decide that all library code under `src/` uses C++26 named modules
      (examples and test translation units remain ordinary `.cpp` files).
- [x] Add issue forms, labels, and pull request policy.

## Phase 1: engine

- [x] Flat arena document, value views, and builder.
- [x] Error values with byte offsets, structured codes, located line/column,
      and pointer-like paths, plus `error_code_name`, `is_syntax_error`,
      `locate_error`, and `format_error`.
- [x] Parse options and shared duplicate-key policy (`last_wins`,
      `first_wins`, `reject`) across DOM, scanner, and on-demand parsing.
- [x] ADL reflection descriptors and generic `to_document` / `from_document` /
      `from_value`, plus fallible `try_to_document` / `try_stringify` for
      deterministic enum and depth errors ([#490](https://github.com/wilkolbrzym/reflect/issues/490)).
- [x] Reflection breadth: `std::array`, `std::pair`, `std::tuple`,
      string-keyed `std::map`/`std::unordered_map`, numeric enums, and named
      enums via ADL `reflect_enum`/`engine::enum_entry`.
- [x] DOM/on-demand parity helpers (`number_type`, `is_scalar`, `is_negative`,
      `count_elements`, checked scalar/container getters, `current_depth`).
- [x] Depth hard cap (`engine::format::hard_max_depth = 4096`) and
      `effective_max_depth`.
- [x] Move-only document ownership.
- [x] Engine DOM iteration views (`value::elements()` returning `array_view`,
      `value::members()`/`items()` returning `object_view` with `member_view`).
- [x] Format extension contract (`reflect.engine.format`) with ADL hooks and
      generic parse/stringify adapters.
- [x] Reflection inheritance/diamond support through ADL `reflect_bases`
      (`engine::base<Base>` descriptors): experimental, merged opt-in API;
      includes virtual/non-virtual diamonds, base-only derived types,
      duplicate-name diagnostics, and DOM/on-demand/builder parity.
- [x] Allocator contract for large documents: documented fixed bounded pooled
      allocator, deterministic capacity reuse, allocation-failure behavior,
      and why public customization is deferred
      ([#493](https://github.com/wilkolbrzym/reflect/issues/493),
      [design/allocator-contract.md](design/allocator-contract.md)).
- [x] Zero-copy string views for unescaped input in DOM storage: borrowed DOM
      parses (`reflect.json.dom::parser::parse_borrowed` and
      `parse_into_borrowed`) expose unescaped strings, keys, and raw floating
      tokens as views into the caller's padded buffer; owning `parse` still
      copies strings into the document arena (on-demand already returns
      zero-copy views for unescaped input).

## Phase 2: JSON format

- [x] SWAR/table lexer with UTF-8 validation.
- [x] SIMD structural scanner with per-ISA kernels and runtime dispatch.
- [x] On-demand lazy document/value access with key lookup and deferred
      decoding.
- [x] Recursive-descent DOM parser with configurable depth limit and options.
- [x] Compact and pretty serializer with key sorting, ASCII escaping,
      trailing-newline, and reusable output buffers (`write_options`,
      `stringify_to`).
- [x] Checked DOM/on-demand `get`, `get_path`, and `find_path` diagnostics.
- [x] Deterministic clean toolkit (`reflect.json.clean`): minify, pretty,
      canonical, prune, merge, fingerprint, shape. Heuristic repair is
      intentionally not provided.
- [x] Typed `parse<T>` and `stringify<T>` (with options and error paths).
- [x] Fluent JSON builder (`reflect.json.builder`) emitting directly into
      engine document storage with sticky errors and shared 32-bit limits.
- [x] Multi-document streams (`reflect.json.stream`: whitespace/NDJSON,
      newline, comma, comma-delimited array, RFC 7464-style sequence).
- [x] Validation APIs (`reflect.json.validate`: `validate`, `is_valid`,
      `validate_many`, `is_valid_many`, clean wrappers).
- [x] Binary-safe file helpers (`reflect.json.io`: read/write/parse_file/
      write_file).
- [x] JSON Patch (`reflect.json.patch`): RFC 6902 `apply_patch` with RFC 6901
      pointers and deterministic `diff`/`diff_json`.
- [x] DOM/on-demand parity and typed on-demand scalar accessors.
- [x] Additional public modules: `reflect.format` (unified cross-format API),
      `reflect.json.format` (JSON adapter for `reflect.format`),
      `reflect.json.float_format` (shortest round-trip float/double
      formatting), `reflect.json.lazy_scan` (experimental incremental stage-1
      scan), `reflect.json.pointer` (RFC 6901 token parse/format and lookup),
      and `reflect.json.dom` (`padded_string`/`padded_string_view` and
      stateful DOM parser facade, including borrowed parse paths).
- [x] On-demand JSON Pointer queries (`reflect.json.ondemand::resolve`, `find`,
      and `contains`) and decoded token-sequence setters
      (`reflect.json.pointer::set` pointer and `token_sequence` overloads).
- [x] Stability and final-edge regression suites.
- [x] Repository conformance suite and deterministic CI checker self-tests.
- [x] Expanded conformance corpus.
- [x] Four Clang libFuzzer targets for DOM/clean, on-demand, stream/patch, and
      typed/builder/inheritance surfaces.
- [x] Benchmark numbers against Glaze and simdjson in the current cycle
      (published in `benchmarks/COMPARISON.md` and `docs/results.md`).

## Phase 3: test and CI hardening

- [x] Named CTest tests for every component, grouped by domain under
      `tests/<domain>/` (1626 focused tests as of 2026-12-29).
- [x] Test LOC at least 2x library LOC (currently 2.19x, enforced by style
      checks).
- [x] Style, architecture, and repository conformance checks.
- [x] Smart path-based test selection in CI.
- [x] GCC 16 and Clang 23 Debug/Release CI, GCC/Clang ASan+UBSan, Clang
      ThreadSanitizer cache regression tests, and native ARM64 NEON tests.
- [x] Four Clang libFuzzer targets and long-running sanitizer stress loops.
- [x] Benchmark harness with parse, typed, on-demand, and SIMD scenarios;
      native x86 GCC 16/Clang 23, Intel SDE AVX-512, QEMU CPU models, and
      native ARM64 NEON CI matrix.
- [ ] GCC 17 snapshot job with P2996 reflection experimenting.
- [ ] MSVC support and Windows CI job once the module build, SIMD partition
      compilation flags, and runtime dispatch are verified on Windows.

## Phase 4: more formats

- [x] Define and test the format extension contract.
- [x] Prove the contract with an in-test second format frontend.
- [x] Document the format extension guide and checklist.
- [ ] Add a second production format module.
- [x] Prove the engine stays format-agnostic with separate format CI labels.

## Phase 5: advanced experiments

- [ ] Evaluate P2996 compiler reflection as a GCC backend.
- [x] Evaluate allocator customization and further zero-copy input
      strategies: fixed bounded pool contract documented, borrowed DOM parse
      paths implemented, and allocator customization deferred pending measured
      need.
- [x] Add fuzzing for scanners, parsers, and format frontends (five Clang
      libFuzzer targets under `tests/fuzz/`, including BEVE).
- [x] Publish reproducible benchmark methodology and comparisons
      (`benchmarks/COMPARISON.md`, `docs/results.md`).

## Rule

The engine boundary is agreed on before a format is added. The JSON format is
the reference implementation for future formats.
