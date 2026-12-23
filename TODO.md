# Reflect TODO

Living list of optimization, correctness, API, benchmark, and delivery work.
Status: `[x]` done and verified on the integration branch, `[ ]` open or in
progress. Details and measurements are in the Progress log at the bottom.

## P0 - On-demand throughput (primary target)

- [x] Profile `bench_ondemand` and `bench_against_libs` on all payloads
      (`records`, `strings`, `numbers`, `nested`); baseline and fair
      Reflect/simdjson/Glaze rows recorded.
- [ ] Stage-1/stage-2 scanner further work: on-demand parse/index remain
      scanner-bound (~412 us Reflect vs ~176 us simdjson). Done so far:
      batched AVX2 classification, 4-at-a-time stage1 bit-index emission,
      batch capacity reservation, direct stage2 token append. Remaining:
      single-pass fused validation/tape, remove redundant quote/escape
      scans, better state-machine throughput.
- [ ] Stage-2 tape building: continued unrolling of literal-key quote checks,
      reduce per-token scalar work, keep indexes in registers.
- [x] On-demand document/value: pointer-backed handles, token-pointer
      iterators, direct spans instead of `string_view::substr` (pass 3/5).
- [ ] Field lookup: linear member scans still dominate `ondemand_key_lookup`;
      simple per-object caches tested and removed (cost more on 4-field
      records). Revisit hash/index or scanner-provided key index for wide
      objects.
- [x] Typed on-demand `parse<T>`: direct schema extraction, zero DOM
      materialization, fast paths for unescaped keys/strings and scalar
      compares; currently beats simdjson and Glaze on `typed_records`.
- [x] String path: unescaped spans zero-copy, SWAR/AVX2 scanning,
      escaped-string flat decode cache. [ ] Remaining: `read_plain_string`
      rejects bytes >= 0x80 (UTF-8 goes through slower canonical path);
      further deferred decode work.
- [x] Number path: SWAR/paired digits, fast signed int64, exact Eisel-Lemire
      128-bit power-of-five scaling for decimal exponents [-342,308] with
      `from_chars` fallback and 400-case differential tests.
- [x] Literal key matching: SWAR word-scan, exact/fixed-size byte compares,
      direct pointer-cursor scans. [ ] Check simdjson #3244 parity: reject
      shapes that silently drop fields.
- [ ] Reflection metadata caching to reduce compile time (simdjson #3242);
      inherited/diamond support stays separate (PR #19/#34 unmerged without
      explicit approval).
- [ ] Verify all optimized paths report identical errors, codes, offsets,
      paths, duplicate policies, and depth limits as the generic path
      (checksum/error tests pass; keep extending as new fast paths land).

## P0 - DOM throughput

- [x] Engine `value` caches node pointer, traversal getters `always_inline`;
      removed repeated bounds checks (pass 3/4).
- [x] String scan path: SWAR plain-string scan, AVX2 long-string event scan
      with UTF-8 validation, in-parser escaped-string decoder with full
      diagnostics fallback (pass 3/4); DOM parse strings +12-15% (GCC).
- [ ] Further parser work: staging/mask-driven parsing, fused whitespace,
      fewer bounds checks/builder calls; nested objects still pay `pending_`
      fallback copies and orphaned members.
- [ ] Numbers: integer fast path, exact float parsing, grammar validation
      without double parsing (numeric parse already close to simdjson).
- [ ] Engine: arena growth policy, reserve heuristics, avoid reallocations on
      large arrays/objects.
- [ ] Typed DOM `parse<T>` and reflection: skip linear key scans, cache field
      descriptors, build typed values directly from arena nodes.
- [x] Serializer: direct typed-to-JSON fast path for default write options
      (pass 3, +47-90% typed stringify); [ ] remaining: SIMD string escape
      scanning, fast integer/double formatting, pretty/sort_keys hot paths,
      DOM stringify still trails Glaze (~184 vs 238 MiB/s GCC).

## P0 - SIMD and dispatch

- [x] AVX2 kernels: batched hoisted classifier with shuffle-table
      whitespace/structural/digit lookups, 4x-unrolled plain/whitespace
      scans, paired leading-digit parsing. AVX2 medians: classify
      5978 -> 8388, scan_plain 26394 -> 45662, skip_whitespace
      27681 -> 62391 MiB/s.
- [x] AVX-512 kernels: simdjson-style AVX-512BW nibble-shuffle classifier,
      k-mask extraction, scan_plain/whitespace shuffle; functional tests and
      SDE verification. Developer-mode only (`REFLECT_ENABLE_AVX512=1`), not
      auto-dispatched or supported by default; no AVX-512 benchmarks.
- [ ] SSE2/SSE4.2/SWAR/NEON parity: keep checksums/behavior identical and
      verify ARM NEON under QEMU when available.
- [x] Runtime dispatch: AVX2 default; AVX-512 requires CPU support and
      developer gate; force-ISA override covered by tests/benchmarks.
- [ ] Further AVX2 opportunities: `parse_u64_digits` flat; scanner parse/index
      gap vs simdjson remains; runtime dispatch hot-path overhead.
- [x] Unit tests for kernels/ISA including tails, unaligned/page-guard
      inputs, differential checks vs AVX2/SWAR; architecture tests clean.

## P1 - Fair benchmarks and measurements

- [x] Added fair on-demand rows for Reflect/simdjson/Glaze
      (`ondemand_parse`, `ondemand_traverse`, `ondemand_index`,
      `ondemand_key_lookup`), multi-size `--sizes`, `--warmup`, `--json`,
      min/median/p95, checksum stability (81 rows verified).
- [x] Clang 23 build fixed and benchmarked (GCC 1163/1163, Clang 1163/1163
      tests; Clang fair benchmark recorded in Progress log).
- [ ] (in progress `perf/pass 6-bench`, separate branch) Audit fairness work
      equivalence: Reflect full validation vs simdjson lazy iterate vs Glaze
      validate only in parse; Glaze key lookup allocates `std::string` per
      field; simdjson parser/padded_string reuse vs fresh Reflect document.
      Split validated/lazy modes or equalize work and document per-row
      semantics.
- [ ] (in progress `perf/pass 6-bench`) Reduce shared-host timing noise:
      thread CPU time (`CLOCK_THREAD_CPUTIME_ID`) alongside wall time, CPU
      pinning when available, more warmup/iterations, interleaved rounds,
      median-of-medians/CV, diagnose stalls; single median of 10 currently
      shows large min/median spread.
- [ ] (in progress `perf/pass 6-bench`) Add large-file tier 16/64/128/256 MB
      JSON with bounded memory and RSS reporting; low stable iterations; OOM
      guard.
- [ ] (in progress `perf/pass 6-bench`) Add 10-15 realistic hard workloads
      (telemetry/API records, pretty configs, GeoJSON-like nested, product
      catalogs, logs, unicode/escaped text, wide objects with hot key lookup,
      numeric arrays, JSON Patch apply, clean/canonical/fingerprint,
      validate/stream, DOM/on-demand/typed parse, stringify) - useful real
      cases, not artificial micro-only tests.
- [ ] (in progress `perf/pass 6-bench`) Add Clang 23 to benchmark scripts
      (`run_external_compare.sh`) and `.github/workflows/benchmarks.yml`
      matrix; document GCC 16 + Clang 23 results in
      `benchmarks/COMPARISON.md` / `README.md`.
- [x] Checksums verified identical across Reflect, Glaze v9.1.0, simdjson
      v5.5.0 for all 81 rows (`checksum_stable=yes`).
- [x] Document host/toolchain/date and results in `benchmarks/COMPARISON.md` / `README.md` (GCC 16 + Clang 23).

## P1 - Stability, correctness, and API

- [x] `noexcept` escaped-string decoding made allocation-safe: flat deque
      entries + open-address vector index, `decode_token` catches
      `bad_alloc` and returns empty (pass 4).
- [x] Fast decimal paths verified/extended: exact Eisel-Lemire scaling with
      differential tests (pass 4).
- [x] Bounds hardening: `match_key` overflow-free scan, child `subtree_end`
      validation in `find_key_scan`, value/key/iterator bounds checks (pass 4/5).
- [ ] `read_plain_string` UTF-8 fast path; `current_depth()` O(tokens before)
      performance; linear member scans in key lookup (see P0 on-demand).
- [ ] API consistency: enum serialization throws `std::invalid_argument` for
      unlisted `reflect_enum` values while adjacent APIs return `result`
      errors; decide/document or add fallible variant.
- [ ] Audit every module for bounds, overflow/underflow, UTF-8 and escape
      validation, duplicate policies, max_depth clamp, trailing data,
      malformed numbers, and error-path consistency.
- [ ] Fix any dangling `string_view`, use-after-free, aliasing, or exception
      safety issue found; add regression tests.
- [ ] API ergonomics review: consistent DOM/on-demand lookups, clear
      line/column/path diagnostics, checked `get`/`get_path`, writer options,
      one obvious way to do common tasks.
- [ ] Builder/io/stream/validate/clean: edge cases, reserve/aliasing issues,
      deterministic output, identical checksums.
- [ ] Compile-time hygiene: reduce unnecessary includes/imports, keep module
      boundaries, GCC 16 and Clang 23 warnings-as-errors clean.
- [ ] Update remaining public docs/README/CHANGELOG wording: AVX-512 is
      developer-mode only (`REFLECT_ENABLE_AVX512=1`); Clang 23 build notes
      are in benchmarks/README and COMPARISON.

## P2 - Tests, CI, and documentation

- [x] Clang 23 `test_reflection.cpp` static_assert failure fixed (`95b0f42`).
- [x] GCC 16 Release + Clang 23 Release full test suites pass (1163/1163 on
      pass 6-clang base; integration rebuild after pass 5/6 merges pending).
- [x] AVX-512 functional verification under Intel SDE 10.17 (`-spr`), both
      opt-in execution and default skip verified.
- [ ] Re-run GCC 16 Debug/Release, Clang 23, ASan/UBSan on the latest
      integration branch after all merges.
- [x] Test layout organized into domain subfolders (PR #42, merged).
- [ ] Keep test/library LOC ratio near 2.0x: currently 2.28x on main
      (1205 test markers after inheritance tests) and 2.10x on the feature
      branch before rebase; keep adding regression tests.
- [ ] Update `scripts/ci/select_tests.py` mappings for new files
      (`test_simd_avx512.cpp` uses existing `simd` glob; verify selector).
- [ ] Keep CI workarounds documented: PPA GCC 16 snapshot ICE on benchmark
      TUs/scanner needs `-fno-builtin-memcpy`; Clang `-Werror` unused test
      helpers need `[[maybe_unused]]`; Clang module intrinsics must stay
      internal.
- [ ] PR delivery: professional branch names, each PR <= 5000 LOC, thematic
      or stacked splits, green CI gate, complete docs/changelog. Current
      desktop stack #16-#38 covers earlier work; new pass 3-6 commits live on
      `feat/ondemand-simdjson-parity` and need PR coverage/merge.
- [ ] Keep `README.md`, `CHANGELOG.md`, `docs/results.md`,
      `docs/api-reference.md`, `docs/usage.md`, and module READMEs accurate.
- [ ] No new formats; no heuristic functions; no emoji in repository text.

## Initial measured baseline (2026-12-22, AMD EPYC 7763, GCC 16 Release)

`reflect_bench_against_libs --iterations 10 --bytes 262144`
(`-O3 -DNDEBUG -march=native -fno-builtin-memcpy`, checksums identical).
Latest measurements are in the Progress log; pass 6 benchmark branch will
refresh `benchmarks/COMPARISON.md` and `docs/results.md`.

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

## Progress log

- 2026-12-22 pass 1: scanner/SIMD optimization (`a5e7c28`): signed-compare
  plain masks for SSE2/AVX2, AVX-512 scan_plain/skip_whitespace wiring,
  stage1 capacity limit pointers, inline scalar classification in stage 2.
  Release build and 1100/1100 tests. AVX-512 verified under Intel SDE 10.17
  (`--isa avx512`, checksums identical to AVX2).
- 2026-12-23 pass 2: Clang 23 static_assert fix (`95b0f42`); benchmark timing
  stats min/p95/checksum_stable (`e1f87f2`).
- 2026-12-23 synced integration branch with desktop-session work (`caad3de`):
  JSON Patch, DOM parity helpers, hardening, 1148 tests, style 2.21x.
- 2026-12-23 pass 3 on-demand (`bc7dd93`, ex `ab2525c`): direct pointer/length
  spans, pointer-cursor key scan and literal-key compare, inline fast decimal
  path (<=15 digits, exponent [-22,22]) + fast i64, leaner typed extraction
  and iterators. bench_ondemand: traverse records 162.8 -> 269.2 MiB/s, parse
  strings 480 -> 834, numbers 225 -> 400, nested 272 -> 346; typed on-demand
  698.0 vs simdjson 312.7 vs Glaze 331.4 MiB/s; 1148/1148 tests.
- 2026-12-23 pass 3 DOM (`6c7d00b`, ex `914bfa8`): cached node pointer in
  engine value handles and SWAR word-scan for plain strings. Fresh comparison
  on this host (Reflect / simdjson / Glaze MiB/s): dom_parse records 607.9 ->
  613.1 / 803.2 / 122.0; checksum records 241.5 -> 287.9 / 352.8 / 94.5;
  strings 682.9 -> 692.2 / 1355.6 / 283.3; nested 465.6 -> 459.6 / 657.6 /
  149.2; numbers 571.2 -> 564.7 / 602.5 / 294.8.
- 2026-12-23 pass 3 SIMD/AVX2 (`d8ab7b5`, `22e9299`, `6cc6ea6`, `ac8cfe7`):
  batched hoisted AVX2 classifier with shuffle-table lookups, 4x-unrolled
  plain/whitespace scans, paired leading digits, simdjson-style 4-at-a-time
  stage1 bit-index emission, batch capacity reservation, direct stage2 token
  append. AVX2 medians (before -> after MiB/s): classify 5978 -> 8388;
  scan_plain 26394 -> 45662; skip_whitespace 27681 -> 62391;
  parse_u64_digits ~3244 -> 3218 (noise). On-demand records parse
  350.9 -> 629.4, traverse 175.4 -> 263.9; all checksums identical.
- 2026-12-23 pass 3 serializer (`3123db3`, ex `0f1ac76`): direct typed-to-JSON
  fast path for default write options, DOM fallback otherwise; byte-identical
  outputs/checksums; typed_stringify 132.11 -> 251.12 MiB/s,
  typed_stringify_to 187.61 -> 276.28; 1152/1152 tests (4 new equivalence
  tests).
- 2026-12-23 pass 4 on-demand (`5d1e059`, `40d3486`): SWAR word-scan key
  matching, overflow-safe `match_key`, inlined `find_key_scan`/fixed byte
  compares, exact Eisel-Lemire 128-bit scaling for decimal exponents
  [-342,308] with from_chars fallback, flat deque+open-address decode cache
  with noexcept bad_alloc-safe decode, hardened subtree bounds. Traverse
  records 212.2 -> ~252.8 MiB/s (+19%); parse 604 -> 611 (scanner-bound);
  ondemand typed 613.8 vs simdjson 313.6 vs Glaze 333.6 in local run;
  1154/1154 tests.
- 2026-12-23 pass 4 DOM (`0b761cd`, `70ce05b`): dedicated AVX2 event scan for
  long strings with UTF-8 validation behind SWAR prefix + noinline slow path,
  in-parser fast escaped-string decoder with full diagnostics fallback; 1152
  tests green. DOM parse strings 694 -> 774-795 MiB/s (+12-15%), checksum
  strings 343 -> 358-363 (+4-6%), other payloads neutral.
- 2026-12-23 pass 4 benchmark expansion (`4f50fb2`, `46720c9`): fair
  on-demand rows for Reflect/simdjson/Glaze, multi-size `--sizes`, `--warmup`,
  `--json`, min/median/p95/checksum stability; 81 rows checksum-identical and
  stable. Records MiB/s (Reflect / simdjson / Glaze): ondemand_parse
  604.3/1419.5/421.4; ondemand_traverse 212.2/316.5/162.9; ondemand_index
  595.7/1895.3/914.7; ondemand_key_lookup 214.2/600.7/207.2; typed ondemand
  710.4/518.2/570.6; DOM parse 503.0/556.7/75.6; DOM checksum 281.7/348.3/
  96.9; dom_stringify 184.0/-/238.6; typed_stringify 270.4/-/461.9.
- 2026-12-23 pass 5 AVX-512 (`7f4d362`): simdjson-style AVX-512BW kernels
  (nibble shuffle classifiers with curlify/control filtering, k-mask
  extraction, scan_plain/whitespace shuffle) behind developer-only gate:
  `best_isa()` no longer auto-selects; `is_isa_supported`/override/
  `REFLECT_ISA=avx512` require CPU support and `REFLECT_ENABLE_AVX512=1`;
  default stays AVX2. 7 differential tests; native 1162 tests pass; verified
  under Intel SDE with opt-in and skipped without opt-in; no AVX-512
  benchmarks by design.
- 2026-12-23 pass 5 on-demand (`3084f98`, ex `e183ecc`): value and
  raw_json_string store resolved token pointers instead of indices,
  pointer-cursor `find_key_scan`, token-pointer array/object views and
  iterators. ondemand_key_lookup 211.6 -> 230.7 MiB/s (~+9%); parse/traverse/
  index neutral (~607/212/605); typed ondemand 616 vs simdjson 524/Glaze 583;
  1156 tests, checksums identical. Parse/index gap remains scanner-bound.
- 2026-12-23 pass 6 Clang support (`b44d4d0`, ex `d630f59`): moved AVX2
  intrinsic helpers/lambdas into non-exported internal target-attributed
  helpers; exported wrappers intrinsic-free; fixed Clang 23
  `-Werror,-WTU-local-entity-exposure`. GCC 16 + Clang 23 Release full ctest
  1163/1163 pass; GCC AVX2 codegen preserved. Clang 23 fair benchmark
  (records MiB/s Reflect/simdjson/Glaze): DOM parse 545.9/964.8/119.5; DOM
  checksum 200.3/354.3/93.1; on-demand parse 637.4/1893.1/443.0; traverse
  210.3/327.2/185.5; typed DOM 521.0/556.8/515.7; typed stringify
  263.3/-/378.3; strings DOM parse 780.8/1411.6/277.7; numbers DOM parse
  540.2/644.3/247.5; nested DOM parse 443.6/784.1/141.7. Clang classify
  microbench lower due to harness store-forwarding stall, not library kernel.
- 2026-12-23 pass 6 benchmarks (in progress on separate branch
  `perf/pass 6-bench`): fairness audit/fixes, CPU-time + pinning + multi-round
  measurement, large-file 16-256 MB tier, 10-15 realistic hard workloads,
  Clang 23 CI matrix and docs; not yet merged.

- 2026-12-23 pass 7 on-demand (`1a9bb9d`, ex `6b4ad82`): UTF-8 plain-string
  fast path in direct_reader (strict UTF-8 validation matching scanner rules),
  inlined tape token checks, cached document tape view, current_depth()
  caching/documentation, UTF-8 keys/map/escape regression tests. Records
  key_lookup 235 -> 283 MiB/s, nested key_lookup 212 -> 235, traverse
  210.7 -> 217.2; checksums identical; tests 1163/1163 (new UTF-8 test).
- 2026-12-23 pass 7 serializer/engine (`a7a5b86`, ex `ab80e47`): direct
  typed/DOM serialization fast paths, always-inline field reflection helpers,
  two-digit int formatter, verified small-double formatter, SWAR short-string
  escape checks, 16-byte chunk string scan, combined key writes, compile-time
  commas, validated container snapshots in engine value access. typed_stringify
  277.9 -> 474.4 MiB/s (Glaze ~457), typed_stringify_to 282.4 -> 474.8
  (Glaze ~472), dom_stringify 190.2 -> 353.4 (Glaze ~229-245),
  dom_stringify_to 190.4 -> 344.3; GCC 16 + Clang 23 tests 1163/1163.
- 2026-12-23 pass 7 scanner (`ef76f74`, `217d615`, ex `964d15e`, `7a7770f`):
  inline AVX2 byte-table bit indexer (GCC-only guard for Clang module safety),
  fast_stage2 hoisted locals/fused validation mask/reserved tape, no-vector
  short digit scans, string validation helper. ondemand_parse 404 -> 339 us
  (~1.19x), ondemand_index 400 -> 344 us (~1.16x), traverse 1.16 -> 1.10 ms;
  checksums identical across avx2/swar/sse42; GCC 16 tests 1163/1163; Clang
  23 benchmark build passes with portable bit indexer.
- 2026-12-23 pass 7 benchmarks (`f52a9d3`, `fa7be02`, `b938700`) and Clang CI
  (`c3d4b05`): 18 deterministic payloads (records/strings/numbers/nested plus
  telemetry, config, geojson, products, events, ndjson, unicode_escaped,
  numeric_arrays, wide_objects, long_strings, deep_nesting, whitespace_stress,
  numeric_stress, patch_target), standard/hard/large/all tiers (16-256 MiB),
  wall+thread-CPU min/median/p95/CV/cpu_per_wall, CPU pinning, rounds, RSS,
  checksum stability; fairness fixes for on-demand validated/lazy split,
  zero-allocation Glaze string_view lookup, wide-object key lookup, array/object
  root handling; 616 rows verified identical across GCC 16, Clang 23, and
  libraries. Final fresh results in benchmarks/COMPARISON.md.
- 2026-12-23 test suite layout (`98551fd`, PR #42): 27 test sources moved via
  git mv into tests/{framework,architecture,engine,simd,parser,scanner,
  ondemand,clean,builder,stream,patch,api,stability}, inheritance test added
  under engine; recursive marker discovery, selector mappings/self-tests
  updated, tests/README documents layout. 1205/1205 tests on main, style 2.28x.
- 2026-12-23 external benchmark coverage (in progress on separate branch
  `perf/external-benchmark-coverage`): yyjson 0.13.0, nlohmann/json v3.12.0,
  RapidJSON v1.1.0 integrated alongside simdjson v5.5.0 and Glaze v9.1.0;
  full AVX2 run planned on all custom workloads/tiers with GCC 16 and Clang 23,
  checksum equality and RSS/OOM guards.

## Environment notes (not TODO)

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, DDR4 platform, no native
  AVX-512 (AVX2 max).
- Toolchain: `g++-16` (PPA snapshot 16-20260315), `clang++-23`, CMake 4.4.3
  (`/usr/local/bin/cmake`, persistent `/opt/reflect-cmake-4.4.3`), Intel SDE
  10.17 at `/tmp/sde/.../sde64`, pinned Glaze v9.1.0 and simdjson v5.5.0 at
  `/tmp/bench-deps-pinned`.
- Builds live in `/tmp/reflect-build` to protect the 22 GB overlay; serialize
  builds/tests with `flock /tmp/reflect-build.lock` and `nice -n 10`,
  `--parallel 2-3` maximum (avoid OOM on 15 GB RAM).
