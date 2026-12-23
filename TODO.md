# Reflect TODO

Living list of optimization, correctness, API, benchmark, and delivery work.
Agents append findings and completed items under the matching section. Keep
entries short and concrete; delete nothing without a reason.

## P0 - On-demand throughput (primary target)

- [ ] Profile `bench_ondemand` and `bench_against_libs` on every payload
      (`records`, `strings`, `numbers`, `nested`) and record hot functions.
- [ ] Stage-1/stage-2 scanner: single-pass fused structural scan, bit-index
      extraction, remove redundant quote/escape scans.
- [ ] Stage-2 tape building: unroll literal-key quote checks, avoid per-token
      scalar state-machine work, keep structural indexes in registers.
- [ ] On-demand document/value: cache scalar lookups, reduce iterator setup
      cost, avoid rebuilding spans for untouched members.
- [ ] Field lookup: compile-time field table or hash index instead of linear
      member scans; memoize last object and key for repeated reads.
- [ ] Typed on-demand `parse<T>`: direct schema extraction with zero DOM
      materialization, reserve vectors once, parse numbers/strings in place.
- [ ] String path: SIMD falls back scan for strings without escapes, escape
      detection mask, deferred decode, avoid copying unescaped spans.
- [ ] Number path: 8-digit SWAR/digit table fast path, exact int64/uint64,
      overflow-safe float fallback, no `strtod` per value.
- [ ] Literal key matching: exact-length compare plus SIMD first-8-byte check;
      reject shapes that silently drop fields (simdjson #3244).
- [ ] Reflection metadata caching to reduce compile time (simdjson #3242);
      inherited/diamond support tracked separately (PR #19 stays unmerged
      without explicit approval).
- [ ] Verify all optimized paths report identical errors, codes, offsets,
      paths, duplicate policies, and depth limits as the generic path.

## P0 - DOM throughput

- [ ] Parser: direct tape/staging consumption, fused whitespace skipping,
      reduced bounds checks, single-pass scalar decoding.
- [ ] Strings: in-place unescape fast path, SIMD escape detection, exact
      length/arena reservation, avoid intermediate buffers.
- [ ] Numbers: integer fast path, exact float parser, grammar validation
      without double parsing.
- [ ] Engine: compact node layout, arena growth policy, reserve heuristics,
      avoid repeated reallocations on large arrays/objects.
- [ ] Typed DOM `parse<T>` and reflection: skip linear key scans, cache field
      descriptors, build typed values directly from arena nodes.
- [ ] Serializer: SIMD string escape scanning, fast integer/double formatting,
      pretty/sort_keys hot paths, buffer reuse via `stringify_to`.

## P0 - SIMD and dispatch

- [ ] AVX2 kernels: classification, whitespace, quote/escape, structural
      masks, digit checks; benchmark against scalar/SWAR baseline.
- [ ] AVX-512 kernels: implement/verify same kernels under Intel SDE 10.17
      (`-spr`); host is AMD EPYC 7763 (Zen 3, AVX2 native, no AVX-512).
- [ ] SSE2/SSE4.2/SWAR/NEON parity: no regression, clean fallbacks.
- [ ] Runtime dispatch: avoid indirect-call overhead in per-block loops,
      force-ISA override works in benchmarks and tests.
- [ ] Unit tests for every kernel/ISA including tail bytes and unaligned
      inputs; architecture tests keep format/engine boundaries clean.

## P1 - Fair benchmarks and measurements

- [ ] Audit benchmark fairness work equivalence (found in review):
      `ondemand_parse` does full validation for Reflect/Glaze but simdjson
      `iterate`+`count_elements` is lazy; `ondemand_traverse`/`index`/
      `key_lookup` validate only Reflect (Glaze `validate_json` only in
      parse, simdjson lazy); Glaze key lookup allocates `std::string` per
      field while Reflect/simdjson use string views; simdjson reuses parser
      and prebuilt `padded_string` while Reflect builds a fresh document each
      iteration. Split validated vs lazy modes or equalize work explicitly
      and document exact semantics per row.
- [ ] Reduce shared-host timing noise: measure thread CPU time
      (`clock_gettime(CLOCK_THREAD_CPUTIME_ID)`) alongside wall time, pin to
      a CPU (`sched_setaffinity`) when available, use more warmup/iterations,
      interleave libraries across rounds, report median-of-medians and
      coefficient of variation, reject/diagnose stalls; current single
      median of 10 shows large min/median spread.
- [ ] Add large-file tier (16/64/128/256 MB JSON) with bounded memory and
      RSS reporting; keep iterations low but stable; guard against OOM.
- [ ] Add 10-15 realistic hard workloads across tiers (telemetry/API
      records, pretty configs, GeoJSON-like nested coordinates, product
      catalogs, unicode/escaped text, wide objects with hot key lookup,
      numeric arrays, JSON Patch apply, clean/canonical/fingerprint,
      validate/stream, DOM/on-demand/typed parse, stringify) — useful real
      cases, not artificial micro-only tests.
- [ ] Audit `bench_against_libs`: identical payloads, flags, iteration
      counts, warmup, median, checksum verification across Reflect, Glaze
      v9.1.0, and simdjson v5.5.0.
- [ ] Expand coverage: DOM parse, DOM parse+checksum, DOM typed, on-demand
      parse/index, field traversal, typed on-demand, stringify, clean
      (`minify`/`pretty`/`canonical`/`fingerprint`), validate/stream,
      SIMD kernels, payload sizes (64 KiB, 256 KiB, 1 MiB, 4 MiB).
- [ ] Prevent noisy/optimized-away measurements (checksum output consumed,
      warmup, multiple rounds, min/median reporting, CPU pinning if usable).
- [ ] Store pinned dependency paths and reproducible script; document exact
      host/toolchain/date in `docs/results.md` and
      `benchmarks/COMPARISON.md`.
- [ ] Add a short results snapshot to `CHANGELOG.md` and README when numbers
      improve.

## P1 - Stability, correctness, and API

- [ ] Fix audit P1: on-demand `value::as_string()`, `raw_json_string::value()`,
      and `operator[]` are `noexcept` but escaped decoding allocates/inserts
      into `decoded_cache_`; make decoding allocation-safe or fallible so OOM
      cannot terminate.
- [ ] Fix audit P1: verify `fast_decimal_to_double` / typed `read_double`
      fast paths are exactly correctly rounded (1 ulp) vs `from_chars` for
      <=15-digit exponents outside [-22,22]; use exact Eisel-Lemire or fall
      back; add worst-case rounding/underflow tests.
- [ ] Fix audit P2 bounds: `match_key` `length + 2U` overflow on pathological
      descriptor names; validate child `subtree_end` bounds in
      `find_key_scan`.
- [ ] Fix audit P2 performance: `read_plain_string` rejects bytes >= 0x80
      (forces UTF-8 onto slower canonical path); `current_depth()` is O(tokens
      before); linear member scans dominate `ondemand_key_lookup`.
- [ ] API consistency: enum serialization throws `std::invalid_argument` for
      unlisted `reflect_enum` values while adjacent APIs return `result`
      errors; decide/document or add fallible variant.
- [ ] Audit every module for bounds checks, overflow/underflow, UTF-8 and
      escape validation, duplicate policies, max depth (hard clamp), trailing
      data, malformed numbers, and error-path consistency.
- [ ] Fix any dangling `string_view`, use-after-free, aliasing, or exception
      safety issue found; add regression tests.
- [ ] API ergonomics review: keep DOM/on-demand lookups consistent, clear
      error diagnostics with line/column/path, checked `get`/`get_path`,
      writer options, and one obvious way to do common tasks.
- [ ] Builder/io/stream/validate/clean: correct edge cases, reserve/aliasing
      issues, deterministic output, identical checksums.
- [ ] Compile-time hygiene: reduce unnecessary includes/imports, keep module
      boundaries, verify GCC 16 and Clang 23 warnings-as-errors.

## P2 - Tests, CI, and documentation

- [ ] Keep test/library LOC ratio near 2.0x (currently 2.21x on base
      `caad3de` with 1148 test markers); add focused
      regression tests for each optimization and bug fix.
- [ ] Fix Clang 23 build failure in `tests/test_reflection.cpp:1337`:
      `static_assert(unsupported_type_message<int*>().find("int*") != npos)`
      fails because Clang's `__PRETTY_FUNCTION__` omits the template argument
      in that context; make the diagnostic include the type portably.
- [ ] Run GCC 16 Debug/Release, Clang 23, ASan/UBSan, and AVX-512 under SDE;
      keep all named tests green.
- [ ] Update `scripts/ci/select_tests.py` mappings for new files.
- [ ] Keep CI workarounds documented: PPA GCC 16 snapshot ICE on benchmark
      TUs/scanner needs `-fno-builtin-memcpy`; Clang `-Werror` unused test
      helpers need `[[maybe_unused]]`.
- [ ] PR delivery: professional branch names, each PR <= 5000 LOC, thematic
      or stacked splits, green CI gate, complete docs/changelog.
- [ ] Keep `README.md`, `CHANGELOG.md`, `docs/results.md`,
      `docs/api-reference.md`, `docs/usage.md`, and module READMEs accurate.
- [ ] No new formats; no heuristic functions; no emoji in repository text.

## Measured baseline (2026-12-22, AMD EPYC 7763, GCC 16 Release)

`reflect_bench_against_libs --iterations 10 --bytes 262144`
(`-O3 -DNDEBUG -march=native -fno-builtin-memcpy`, checksums identical):

| Mode / payload | Reflect | simdjson v5.5.0 | Glaze v9.1.0 |
| --- | ---: | ---: | ---: |
| dom_parse records | 546.19 MiB/s | 562.94 | 105.22 |
| dom_parse_checksum records | 256.60 | 373.42 | 93.30 |
| dom_parse strings | 480.28 | 1289.91 | 208.15 |
| dom_parse numbers | 638.94 | 572.28 | 330.45 |
| dom_parse nested | 273.14 | 493.83 | 89.98 |
| dom_parse_checksum strings | 267.18 | 464.03 | 172.27 |
| dom_parse_checksum nested | 134.06 | 237.94 | 65.56 |
| dom_stringify records | 205.80 | - | 238.31 |
| dom_stringify_to records | 210.15 | - | 238.93 |
| typed DOM typed_records | 662.09 | 330.16 (ondemand) | 313.35 |
| ondemand typed typed_records | 623.94 | 330.16 | 313.35 |
| typed_stringify records | 176.10 | - | 454.02 |
| typed_stringify_to records | 137.83 | - | 460.48 |

Priorities from baseline: DOM strings/nested/checksum traversal, typed
stringify, remaining on-demand parse/traverse gaps, stringify buffer paths.

Internal on-demand baseline (same host, `reflect_bench_ondemand`, 10
iterations, 262144 bytes):
- `ondemand_parse` records: 333.26 MiB/s
- `ondemand_traverse` records: 250.94 MiB/s
- SIMD AVX2 kernels (`reflect_bench_simd`, 64 KiB, 20 iterations):
  classify 7527.95 MiB/s, scan_plain 32492.85 MiB/s, skip_whitespace
  42720.44 MiB/s, parse_u64_digits 3814.58 MiB/s.

## Progress log

- 2026-12-22 wave 1: scanner/SIMD optimization committed (`a5e7c28`):
  signed-compare plain masks for SSE2/AVX2, AVX-512 scan_plain and
  skip_whitespace wired into dispatch, stage1 capacity limit pointers,
  inline scalar classification in stage 2. Release build and 1100/1100
  tests pass. AVX-512 verified under Intel SDE 10.17 (`--isa avx512`,
  checksums identical to AVX2).
- 2026-12-23 wave 2: Clang 23 static_assert fix committed (`95b0f42`);
  benchmark timing stats min/p95/checksum_stable committed (`e1f87f2`).
- 2026-12-23 synced integration branch with desktop-session work (`caad3de`:
  JSON Patch, DOM parity helpers, hardening, 1148 tests, style 2.21x).
- 2026-12-23 wave 3 on-demand (`bc7dd93`, ex `ab2525c`): direct pointer/length
  spans instead of `string_view::substr`, pointer-cursor key scan and direct
  literal-key compare, inline fast decimal path (<=15 digits, exponent
  [-22,22]) + fast i64 path, leaner typed extraction and iterators.
  Reflect bench_ondemand: traverse records 162.8 -> 269.2 MiB/s, parse
  strings 480 -> 834, numbers 225 -> 400, nested 272 -> 346; typed on-demand
  698.0 vs simdjson 312.7 vs Glaze 331.4 MiB/s (checksums identical,
  1148/1148 tests pass).
- 2026-12-23 wave 3 DOM (`6c7d00b`, ex `914bfa8`): cached node pointer in
  engine value handles and SWAR word-scan for plain strings; checksums
  identical, dom_parse_checksum records 241 -> 288, strings 312 -> 341,
  nested 198 -> 212, numbers 240 -> 249 MiB/s. Fresh comparison on this host
  (Reflect / simdjson / Glaze MiB/s): dom_parse records 607.9 -> 613.1 /
  803.2 / 122.0; checksum records 241.5 -> 287.9 / 352.8 / 94.5; strings
  682.9 -> 692.2 / 1355.6 / 283.3; nested 465.6 -> 459.6 / 657.6 / 149.2;
  numbers 571.2 -> 564.7 / 602.5 / 294.8.
- 2026-12-23 wave 5 AVX-512 (`7f4d362`): implemented simdjson-style
  AVX-512BW kernels (nibble shuffle classifiers with curlify/control
  filtering, k-mask extraction, scan_plain/whitespace shuffle) behind a
  developer-only gate: `best_isa()` no longer auto-selects it;
  `is_isa_supported`/override/`REFLECT_ISA=avx512` require CPU support and
  `REFLECT_ENABLE_AVX512=1`; default runtime stays AVX2. 7 new differential
  tests (1162 total native pass); verified functionally under Intel SDE with
  opt-in and skipped without opt-in. No AVX-512 benchmarks by design.
- 2026-12-23 wave 6 Clang support (`b44d4d0`, ex `d630f59`): moved AVX2
  intrinsic-typed helpers/lambdas into non-exported internal target-attributed
  helpers so Clang 23 modules no longer fail `-WTU-local-entity-exposure`;
  exported wrappers stay intrinsic-free. GCC 16 and Clang 23 Release full
  ctest 1163/1163 pass; GCC AVX2 codegen preserved (classify identical,
  scan_plain one commutative operand swap). Clang 23 fair benchmark (records
  MiB/s Reflect/simdjson/Glaze): DOM parse 545.9/964.8/119.5; DOM checksum
  200.3/354.3/93.1; on-demand parse 637.4/1893.1/443.0; traverse
  210.3/327.2/185.5; typed DOM 521.0/556.8/515.7; typed stringify
  263.3/-/378.3; strings DOM parse 780.8/1411.6/277.7; numbers DOM parse
  540.2/644.3/247.5; nested DOM parse 443.6/784.1/141.7 (checksums
  identical). Clang classify microbench lower due to harness store-forwarding
  stall, not library kernel.
- 2026-12-23 wave 5 on-demand (`3084f98`, ex `e183ecc`): value and
  raw_json_string store resolved token pointers instead of indices,
  pointer-cursor `find_key_scan`, token-pointer array/object views and
  iterators; removes repeated bounds checks/index arithmetic. Records
  ondemand_key_lookup 211.6 -> 230.7 MiB/s (~+9%); parse/traverse/index
  neutral (~607/212/605); typed ondemand 616 vs simdjson 524/Glaze 583 in
  agent run; 1156 tests pass, checksums identical. Remaining parse/index gap
  is scanner-bound (~412us Reflect vs ~176us simdjson).
- [ ] Update public docs/README/CHANGELOG wording: AVX-512 is developer-mode
      only (`REFLECT_ENABLE_AVX512=1`), not a supported default ISA.
- 2026-12-23 wave 4 DOM (`0b761cd`, `70ce05b`): dedicated AVX2 event scan
  for long strings (quote/backslash/control/non-ASCII with UTF-8 validation)
  behind a SWAR prefix and noinline slow path, plus in-parser fast
  escaped-string decoder with full fallback for diagnostics; 1152/1152 tests
  green, checksums identical. DOM parse strings 694 -> 774-795 MiB/s
  (+12-15%), checksum strings 343 -> 358-363 (+4-6%), other payloads neutral.
- 2026-12-23 wave 3 SIMD/AVX2 (`d8ab7b5`, `22e9299`, `6cc6ea6`, `ac8cfe7`):
  batched hoisted AVX2 classifier with shuffle-table whitespace/structural/
  digit lookups, 4x-unrolled plain/whitespace scans, paired leading-digit
  parse, simdjson-style 4-at-a-time stage1 bit-index emission, batch capacity
  reservation, direct stage2 token append. AVX2 `reflect_bench_simd` medians
  (before -> after MiB/s): classify 5978 -> 8388; scan_plain 26394 -> 45662;
  skip_whitespace 27681 -> 62391; parse_u64_digits ~3244 -> 3218 (noise).
  On-demand records parse 350.9 -> 629.4 MiB/s, traverse 175.4 -> 263.9;
  all ISA/checksum checks identical.
- 2026-12-23 wave 4 on-demand (`5d1e059`, `40d3486`): SWAR word-scan key
  matching and overflow-safe `match_key`, inlined `find_key_scan`/fixed-size
  byte compares, exact Eisel-Lemire 128-bit power-of-five scaling for decimal
  exponents [-342,308] with from_chars fallback, flat deque+open-address
  decode cache with noexcept bad_alloc-safe decode, hardened subtree bounds.
  Traverse records 212.2 -> ~252.8 MiB/s (+19%); parse records 604 -> 611
  (scanner-bound); ondemand typed 613.8 vs simdjson 313.6 vs Glaze 333.6 in
  agent run; 1154/1154 tests pass. Remaining: ondemand_index/key_lookup and
  parse need scanner/stage1/stage2 improvements.
- 2026-12-23 wave 4 benchmark expansion (`4f50fb2`, `46720c9`): fair
  on-demand rows added for Reflect/simdjson/Glaze (`ondemand_parse`,
  `ondemand_traverse`, `ondemand_index`, `ondemand_key_lookup`), multi-size
  `--sizes`, `--warmup`, `--json`, min/median/p95 and checksum stability;
  81 rows all checksum-identical and stable. Records MiB/s (Reflect /
  simdjson / Glaze): ondemand_parse 604.3/1419.5/421.4; ondemand_traverse
  212.2/316.5/162.9; ondemand_index 595.7/1895.3/914.7; ondemand_key_lookup
  214.2/600.7/207.2; typed ondemand 710.4/518.2/570.6; DOM parse 503.0/
  556.7/75.6; DOM checksum 281.7/348.3/96.9; dom_stringify 184.0/-/238.6;
  typed_stringify 270.4/-/461.9. Remaining on-demand gaps: index/key
  lookup/traverse vs simdjson, parse/index/numbers vs Glaze.
- 2026-12-23 wave 3 serializer (`3123db3`, ex `0f1ac76`): direct
  typed-to-JSON fast path for default write options, falling back to the DOM
  path for non-default options/unsupported types; byte-identical outputs and
  checksums; typed_stringify 132.11 -> 251.12 MiB/s, typed_stringify_to
  187.61 -> 276.28; 1152/1152 tests pass (4 new equivalence tests).

## Environment notes (not TODO)

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, DDR4 platform, no native
  AVX-512 (AVX2 max).
- Toolchain: `g++-16` (PPA snapshot 16-20260315), `clang++-23`, CMake 4.4.3
  (`/usr/local/bin/cmake`), Intel SDE 10.17 at `/tmp/sde/.../sde64`, pinned
  Glaze v9.1.0 and simdjson v5.5.0 at `/tmp/bench-deps-pinned`.
- Builds live in `/tmp/reflect-build` to protect the 22 GB overlay; serialize
  builds/tests with `flock /tmp/reflect-build.lock` and `nice -n 10`,
  `--parallel 2` maximum.
