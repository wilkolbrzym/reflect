# Lazy stage-1 on-demand scan: feasibility and prototype

Status: experimental prototype (`reflect.json.lazy_scan`). The default
on-demand and scanner APIs keep their existing eager-validation contract.

## Problem

`ondemand::document::parse` calls `scanner::build`, which runs the SIMD
stage-1 structural indexer and then the complete fast stage 2 before traversal
starts. Stage 2 walks every token, checks grammar state, depth, string
escapes/UTF-8, and scalar syntax, and writes the full preorder token tape
(`begin`, `end`, `subtree_end`, `count`, `kind`). Traversal then reads that
tape. This is the main difference from simdjson's lazy on-demand tokenizer,
which exposes tokens incrementally and avoids touching unread tokens.

## What the prototype does

`reflect.json.lazy_scan` is a separate opt-in module and is exported by
`reflect.json` for experimental use:

- `lazy_document::scan(input, options)` runs only
  `scanner::detail::stage1_indexer` when the same gates as the scanner fast
  path hold (`input.size() <= scanner::detail::kMaxFastInput`,
  `!allow_trailing`, `duplicates != reject`). The document owns the stage-1
  event and closing-quote arrays; it does not build a token tape.
- `cursor::next(event&)` walks the stage-1 positions left to right and applies
  the same grammar action table, depth limit, string body validation, and
  scalar classification as `fast_stage2`. It emits `event` records:
  scalars/strings with their lexeme span, and container-begin/container-end
  events with depth and direct child count.
- The prototype also exposes `lazy::view` on-demand handles over cursor
  events: root access, field lookup (`find_field` /
  `find_field_unordered`), array indexing (`at_index`), object/array
  iteration (`for_each_member` / `for_each_element`), container field count
  (`count_elements`), and zero-copy/decoded scalar getters. Each container
  view retains an independent cursor snapshot so nested lookups do not rescan
  earlier siblings, while each operation validates only the prefix it reaches
  and surfaces exact canonical errors on the first malformed item.

## Exactness contract

The prototype keeps Reflect's deterministic guarantees without changing the
existing APIs:

1. **Stage-1 scope.** `scan` decides only lexical stage-1 facts: quote/escape
   parity, control bytes outside strings, non-ASCII bytes outside strings, and
   unterminated strings. It accepts grammatically invalid documents such as
   `{"a":}` or `[1,2,oops]`; those errors surface when traversal reaches them.
2. **Incremental validation.** `cursor::next` validates each item in traversal
   order: object/array grammar, trailing-comma rules, depth against
   `effective_max_depth(options)`, string escapes and UTF-8 (honoring
   `validate_utf8`), and number/literal syntax.
3. **Canonical fallback.** On the first item the incremental fast path
   declines, the cursor discards local state and runs `scanner::build` over the
   full input:
   - If the canonical build fails, `next` returns `cursor_status::error` with
     exactly the canonical `engine::error` (`offset`, `message`, `code`,
     `line`, `column`, `path`). No locally computed diagnostic is ever
     surfaced.
   - If the canonical build succeeds (an input the fast path declined but the
     legacy path accepts), the cursor expands the canonical tape into the same
     event stream and replays the remaining events. This keeps accepted output
     identical to the eager scanner.
4. **Lazy suffix.** Input not visited before the caller stops is not validated
   and cannot report an error. Draining the cursor to `cursor_status::end`
   validates the complete document; its acceptance and failure agree with
   `scanner::build` for every option set.
5. **Eager gates.** `allow_trailing`, `duplicates == reject`, and inputs above
   `kMaxFastInput` are validated eagerly by `scan` into the canonical event
   stream, preserving those policies and their error precedence. Stage-1
   failure likewise falls back to `scanner::build` immediately.
   `first_wins`/`last_wins` key resolution happens in the traversal layer;
   events preserve duplicate keys in document order. `reject` stays on the
   eager gate because its error must be known before any value access.
6. **No heuristics.** The fast path is the scanner's existing stage-1 data and
   action tables; it never guesses or repairs input. Every disagreement falls
   back to the canonical scanner deterministically.

The explicit tradeoff is error timing: the existing parse API rejects the
whole document before value access, while the lazy API reports an error only
when the cursor reaches the offending item. Callers that need the existing
"validate everything first" contract must keep using `scanner::build`,
`ondemand::parse`, or `validate`, or call `lazy_document::validate()` before
traversing.

## Tradeoffs

- **Full traversal** still pays one SIMD stage-1 pass and one stage-2-style
  validation pass, but avoids the full token tape allocation and writes
  (`20` bytes per token plus container close backfill). It does keep the
  stage-1 event array and closing-quote array alive for the traversal.
- **Prefix traversal** can skip stage-2 validation and tape construction for
  the unread suffix, while stage 1 still scans the whole input. This is the
  main expected win for selective field access and early-exit iteration.
- **Error path** is slower than the fast path because it runs the canonical
  scanner over the full input. Error paths are expected to be rare, and this
  is what makes diagnostics exact without duplicating the legacy message and
  offset logic.
- **Integration cost.** Moving `ondemand::document` and its views to a lazy
  cursor requires reworking random access, subtree skipping, element counts,
  key lookup, positional access, caches, and typed extraction, which currently
  rely on `subtree_end` and `count` in the prebuilt tape. A bridge design is to
  populate tokens on demand and force completion (or canonical fallback) only
  when an accessor needs information beyond the current cursor position; the
  alternative is a cursor-only streaming API like the prototype.

## Measurements

Paired benchmark harness: `benchmarks/bench_lazy_scan.cpp`. Payloads are the
standard `records`, `strings`, `numbers`, `nested`, and `wide_objects`
generators. Checksums over eager tape tokens and lazy events are compared
before timing. Release build uses the documented benchmark flags
(`-O3 -DNDEBUG -march=native`, GCC 16 `-fno-builtin-memcpy`).

Thread-CPU median latency (`median_cpu_ns_per_op`, microseconds) over 7
alternating paired reps pinned to one CPU; checksums were identical across
reps and across builds for shared modes. Payload targets are 256 KiB except
the large `records` case (1 MiB).

| Payload | `eager_scan` | `lazy_open` | `eager_walk` | `lazy_walk` | `lazy_prefix` | `ondemand_parse` | `ondemand_traverse` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `records` | 960.8 | 278.0 | 1165.7 | 1633.5 | 283.7 | 967.5 | 1764.8 |
| `strings` | 662.7 | 301.7 | 759.4 | 1124.5 | 312.9 | 668.8 | - |
| `numbers` | 1058.0 | 199.6 | 1169.1 | 1382.6 | 203.9 | 1036.9 | - |
| `nested` | 1101.5 | 288.8 | 1327.9 | 1893.5 | 288.9 | 1096.1 | - |
| `wide_objects` | 762.8 | 300.2 | 900.9 | 1243.2 | 303.2 | 731.9 | - |
| `numeric_arrays` | 1202.5 | 202.1 | 1298.3 | 1515.7 | 204.9 | 1153.2 | - |
| `records` (1 MiB) | 4680.3 | 1450.0 | 5470.9 | 6900.3 | 1451.8 | 4542.3 | 7542.3 |

`lazy_open` and `lazy_prefix` are 2.2x-6.0x faster than `eager_scan`
(`lazy_prefix` stays within 4% of `lazy_open` on these payloads),
while full `lazy_walk` is 1.17x-1.48x slower than `eager_walk` because it
validates incrementally instead of using the prebuilt tape. Compared with a
baseline main build using the identical harness, the untouched
`eager_scan`, `eager_walk`, `ondemand_parse`, and `ondemand_traverse` modes
stayed within 0.96x-1.07x (median 1.00x) across 23 payload/mode cases, so no
systematic regression was observed.

### On-demand view slice

The `lazy::view` integration adds paired benchmark modes to
`benchmarks/bench_lazy_scan.cpp`: `lazy_lookup` / `ondemand_lookup`,
`lazy_iterate` / `ondemand_iterate`, and `lazy_view_traverse` /
`ondemand_traverse`. Each mode now compares the two checksums up front and
aborts on any mismatch; all reported modes produced identical checksums across
all reps. Medians and p95 below are thread-CPU nanoseconds per operation over
5 alternating paired reps pinned to CPU 1 (GCC 16 Release, 256 KiB standard
payloads, 25 timed iterations per rep):

| Payload | Mode | `ondemand` median / p95 | `lazy::view` median / p95 | Speedup |
| --- | --- | ---: | ---: | ---: |
| `wide_objects` | lookup (`status`, `updated_at`) | 687274 / 809567 | 285302 / 348677 | 2.41x |
| `wide_objects` | iterate first object fields | 696821 / 850246 | 294844 / 362863 | 2.36x |
| `records` | full traverse all records | 1727991 / 1840865 | 5051173 / 5160479 | 0.34x |

Checksums were identical across all reps and between paired modes:
`32820243` for `records` traverse, `1766002410` for `wide_objects` lookup, and
`1326` for `wide_objects` iterate.

Container views now share a bounded four-slot per-document child index that
caches direct child event offsets and container cursor snapshots. Repeated
lookups, `at_index`, `count_elements`, and iteration reuse the indexed entries;
`first_wins` indexes incrementally and still returns before the remaining
suffix, while `last_wins` completes the container. Fresh iteration streams
through an independent cursor and fills each visited container child's index
before its callback, so the first `find_field` on that child reuses the
validated entries. This reduced the full-traversal slowdown from 7.22x in the
previous build to 2.92x (a 2.47x reduction in the relative slowdown) and
improved lookup/iteration speedups from 2.25x/2.13x to 2.41x/2.36x while
preserving all prefix and error semantics. The remaining full-traversal gap is
dominated by per-view cursor snapshot copies and per-record lookup entry
overhead; the next step is compacting or eliminating those snapshots and
batching bound lookups before full lazy traversal can match the eager tape.

Untouched modes were also measured on the same 5-rep run. Compared with the
documented prior medians, `eager_scan` scaled 1.56x, `ondemand_parse` 1.61x,
`ondemand_traverse` 1.76x, `ondemand_lookup` 1.60x, and `ondemand_iterate`
1.62x, while `lazy_open` scaled 1.46x and `lazy_prefix` 1.48x; the host was
noticeably slower and noisier than the earlier run, but no untouched mode
regressed relative to that environment factor.

## Remaining work

- Refine the public shape of the experimental lazy API exposed through
  `reflect.json` before stabilizing it.
- Extend `lazy::view` to the remaining `ondemand::value` surface (JSON
  pointer traversal and typed struct/map/vector extraction) without forcing
  full tape construction.
- Decide whether the existing eager `ondemand::document::parse` API should
  gain an explicit lazy mode or remain eager-validation while callers opt in
  through `lazy_scan`.
- Add lazy duplicate-key rejection semantics if `duplicates == reject` should
  support early exit; otherwise keep it on the eager fallback gate.
- Reduce the remaining `lazy::view` full-traversal gap (2.92x slower than
  `ondemand_traverse`) by compacting or removing per-view cursor snapshot
  copies on the iteration path and batching ordered lookups over one indexed
  container. Verification: rerun the paired `records`
  `lazy_view_traverse`/`ondemand_traverse` benchmark with identical checksums
  and confirm the ratio approaches parity without changing prefix/error
  semantics.
- Differential/fuzz coverage across the full conformance corpus and all ISAs,
  plus sanitizer runs.
- Measure against simdjson's lazy on-demand APIs on the same payloads.
