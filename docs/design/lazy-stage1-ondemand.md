# Lazy stage-1 on-demand scan: feasibility and prototype

Status: experimental prototype on branch `experiment/ondemand-lazy-stage1`
(`reflect.json.lazy_scan`). The default on-demand and scanner APIs keep their
existing eager-validation contract.

## Problem

`ondemand::document::parse` calls `scanner::build`, which runs the SIMD
stage-1 structural indexer and then the complete fast stage 2 before traversal
starts. Stage 2 walks every token, checks grammar state, depth, string
escapes/UTF-8, and scalar syntax, and writes the full preorder token tape
(`begin`, `end`, `subtree_end`, `count`, `kind`). Traversal then reads that
tape. This is the main difference from simdjson's lazy on-demand tokenizer,
which exposes tokens incrementally and avoids touching unread tokens.

## What the prototype does

`reflect.json.lazy_scan` is a separate opt-in module, not exported by
`reflect.json`:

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
- The prototype covers traversal events only; it does not yet expose the full
  `ondemand::document` / `value` / `array_view` / `object_view` surface.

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

<!-- MEASUREMENTS -->

## Remaining work

- Decide the public shape of an opt-in lazy on-demand API and whether to
  expose it through `reflect.json` once stable.
- Adapt the prototype to on-demand field lookup and array/object iteration
  without forcing full tape construction, or implement on-demand tape filling
  with explicit completion points.
- Add lazy duplicate-key rejection semantics if `duplicates == reject` should
  support early exit; otherwise keep it on the eager fallback gate.
- Differential/fuzz coverage across the full conformance corpus and all ISAs,
  plus sanitizer runs.
- Measure against simdjson's lazy on-demand APIs on the same payloads.
