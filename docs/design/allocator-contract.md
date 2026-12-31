# DOM and builder allocation contract

Status: current contract for `reflect.engine` document storage and builder
output. Public allocator customization is intentionally not part of the
current API. This document records what the fixed pooled allocator does, the
guarantees and limits callers may rely on, why a public allocator is deferred,
and the constraints any future opt-in extension must preserve.

## Scope

This contract covers storage owned by:

- `reflect::engine::document` and the immutable `document::storage` shared by
  document handles and views;
- `reflect::engine::builder` (bottom-up construction, `adopt`,
  `release_document`, and `finish`);
- DOM documents produced by `reflect::json::parse`,
  `reflect::json::parser::parse*`, and `reflect::json::dom::parser`;
- `reflect::json::builder` output and its staged construction buffers.

`reflect::json::ondemand` owns a separate structural tape and decoded-string
cache allocated with the standard allocator; it is not part of the document
arena pool. Parser workspace scratch buffers and `reflect::json::builder`
staging buffers (container frames, key bytes, temporary entries) use the
standard allocator, while committed document storage uses the pool. Serializer
output is written into the caller-provided `std::string` for `stringify_to`
(or a standard returned `std::string`), not into the document pool.
`reflect::json::dom::padded_string` and `padded_string_view` own their padded
input buffer with the standard allocator; their reuse and failure semantics
are documented in [dom.md](../api/json/dom.md).

## Current implementation

### Storage layout

`document::storage` contains four vectors:

- `nodes_`: `document::node` entries (kind, flag, and payload; at most 16
  bytes);
- `elements_`: `std::uint32_t` node indices for arrays;
- `members_`: `document::member` entries (32-bit key offset, key length, and
  value index);
- `text_`: string and object-key bytes.

All four vectors use `detail::pooled_allocator<T>` in
`src/engine/engine.cppm`. It is a stateless allocator with
`is_always_equal = true` and
`propagate_on_container_move_assignment = std::true_type`, so allocation and
deallocation may happen on different threads and moved storage can be released
by any handle. `reflect::engine::detail` (pool storage, constants, numeric
helpers) is implementation support shared with sibling modules, not stable
public API; callers must not depend on its names, layout, or behavior.

### Pool configuration

The current constants in `src/engine/engine.cppm` are:

| Setting | Value | Effect |
| --- | --- | --- |
| `pool_min_bytes` | 16 bytes | Smallest size class |
| `pool_class_count` | 19 classes | Power-of-two classes from 16 bytes through 4 MiB |
| `pool_max_class_bytes` | 4,194,304 bytes | Requests above this use the large-block path |
| `pool_blocks_per_class` | 2 | Process-wide cached blocks per size class |
| `pool_thread_cache_classes` | 9 classes | Per-thread cache for classes from 16 bytes through 4 KiB |
| `pool_large_slots` | 8 | Maximum cached large blocks |
| `pool_large_budget_bytes` | 2 GiB (`std::size_t{2} << 30`) | Total recorded capacity of cached large blocks |
| metadata cache | 32 entries each | Cached empty `storage` and `control` objects |

Small requests (`bytes <= pool_max_class_bytes`) are rounded up to the next
power-of-two size class and allocated with `std::malloc(pool_class_bytes)`, so
a block may be larger than the requested size. The process-wide pool state is
created once on first use with `new (std::nothrow)`. If that allocation fails,
pooling is disabled for the remaining process lifetime and every allocation
falls back to direct `std::malloc` with the large-block header; documents still
work normally.

When pooling is enabled, a thread-local cache (at most 2 blocks per class,
classes 16 bytes through 4 KiB) is checked first without a lock, then the
process-wide free lists guarded by a short spinlock. At thread exit, cached
blocks move back to the process-wide pool or are freed when the pool is full.
The process-wide pool state is intentionally never destroyed so thread-local
destructors can safely flush blocks during thread teardown; the OS reclaims
the bounded cache at process exit.

Requests above 4 MiB carry an aligned `large_pool_header` that records the
block's allocated capacity. With pooling enabled, allocation reuses the
smallest cached large block whose capacity covers the request; if none fits,
all cached large blocks are detached and freed, then a fresh exact-size block
is allocated with `std::malloc(bytes + header)`. Deallocation returns a large
block to the cache only when a slot and the 2 GiB budget permit it; otherwise
it is freed immediately. A returned block keeps its recorded capacity.
Zero-size allocations return `nullptr`; `deallocate(nullptr, ...)` is a no-op;
count overflow and `malloc` failure throw `std::bad_alloc`.

Storage and control metadata are cached separately from the block pool
(`metadata_pool_limit = 32` empty `storage` and `control` entries). A published
document's `control` is reference-counted; `value`, `array_view`,
`object_view`, and `member_view` handles retain the control so published
storage stays alive and safe to inspect after the owning document is moved
from, overwritten, or destroyed. When the last reference drops,
`release_storage` returns the four buffers to the block pool and caches the
empty metadata object. Destroy and release paths are `noexcept` and do not
allocate.

### Capacity, growth, and reuse

Allocation strategy controls are deterministic capacity hints and reuse paths,
not behavioral knobs:

- `builder::reserve(nodes, text_bytes, elements, members)` only grows a store
  when the requested capacity is non-zero and larger than the current
  capacity; it never shrinks. Each request above
  `std::numeric_limits<std::uint32_t>::max()` throws `std::length_error` before
  any store is mutated. `std::vector::reserve` may provide capacity greater
  than requested; `document::capacity()` reports only the node arena capacity.
- Batch element and member helpers use `detail::reserve_for_append`: it keeps
  the existing capacity when enough is available, otherwise reserves
  `max(capacity * 2, needed)`. Individual `push_element`/`push_member*` calls
  and text appends rely on `std::vector` growth. Text appends that alias the
  builder's own arena are staged into a temporary `std::string` before
  insertion so growth cannot invalidate the source bytes.
- The DOM parser requests capacity proportional to input size before parsing:
  nodes `size / 6 + 16` for a container root, elements `size / 8 + 16` when an
  array is present, and members `size / 12 + 16` when an object is present.
  Owning text reserves `size + size / 2 + 64` when source text is bound;
  borrowed text reserves 64 bytes. The fast path probes at most 4096 bytes of
  large inputs to avoid reserving unused container stores for number-only
  payloads. These ratios are current capacity hints; stores always grow on
  demand and the hints may change without changing acceptance, diagnostics,
  or output.
- `builder::adopt(document&&)`, `reflect::json::parser::parse_into`, and
  `parse_into_borrowed` reuse an existing document's node, element, member,
  and text capacity when no live handle retains its previous contents;
  otherwise they preserve the old storage for the handles and allocate fresh
  storage. `parse_into*` resets `out` to a valid empty document on failure.
- `parse_borrowed`/`parse_into_borrowed` keep unescaped string, key, and raw
  floating-point ranges as views into the caller's padded buffer and copy
  only structural tables plus decoded/escaped text, avoiding the whole-input
  text copy. Sources at or above the 2 GiB external-offset threshold fall back
  to owned copying with identical results.
- `reflect::json::dom::parser` retains its scratch buffers across calls;
  `padded_string::reserve`/`assign` retain the padded input allocation across
  iterations; `stringify_to` writes into a caller-owned output buffer.

## Guarantees and limits

- No public allocation customization: `document`, `builder`, JSON parsers,
  and `json::builder` expose no allocator template parameter, allocation
  hook, pool-size tuning, or per-document memory limit. The pool constants
  and `detail::pooled_allocator` are implementation details.
- Ownership and lifetimes: `document` is move-only, immutable after
  publication, and owns its four arenas through reference-counted storage.
  Moves transfer storage; handles follow storage across moves and are
  invalidated deterministically when overwritten slot reuse occurs. See
  [engine.md](../api/core/engine.md) for the exact handle lifetime rules.
- Failure behavior: malformed input and conversion failures are returned as
  `result` errors, never thrown as allocations. Allocation failures can
  propagate as `std::bad_alloc` from document creation, builder construction
  and publication, parsing, serialization, and reflection conversion paths.
  Low-level `engine::builder` operations do not promise strong exception
  safety on `std::bad_alloc`: partially appended arena state may remain after
  an exception, while a previously published document or handle is never left
  with dangling storage. 32-bit storage-limit violations throw
  `std::length_error` as documented in
  [engine.md](../api/core/engine.md#class-builder). `reflect::json::builder`
  catches allocation and storage-limit failures and latches sticky `custom`
  errors with allocation-free messages `out of memory` and
  `storage limit exceeded`, as documented in
  [builder.md](../api/json/builder.md).
- Bounded retention: after documents are destroyed, small-class blocks are
  bounded by the fixed class table (about 16 MiB total), each thread cache by
  about 16 KiB, the large-block cache by 8 slots and 2 GiB of recorded
  capacity, and metadata by 32 empty objects. Live documents, handles, and
  borrowed input buffers are outside these bounds. Allocation failures during
  pool-state or thread-cache setup only disable caching; they do not change
  document semantics.
- Determinism: pool reuse and capacity hints never change logical document
  content, member insertion order, serialized bytes, error codes, offsets,
  messages, line/column values, paths, or result checksums. Reuse decisions
  depend only on request size and cache state, never on document content,
  time, or randomness; no growth or repair heuristic is applied. The
  benchmark harness verifies stable output and semantic checksums across
  iterations, compilers, ISAs, and the large tier (16/64/128/256 MiB); see
  [benchmarks/README.md](../../benchmarks/README.md).
- Thread safety: the process-wide free lists use short critical sections and
  the per-thread cache is thread-local, so allocation and deallocation from
  independent threads are safe, including cross-thread deallocation.
  `document` supports concurrent read-only access after publication; each
  `engine::builder`, `json::builder`, and parser workspace remains
  single-threaded.

## Why no public custom allocator

A public allocator or allocation-strategy contract is deferred for four
reasons:

1. **Move-only ownership and shared storage.** Published storage is retained
   by document handles through a reference-counted control, may move across
   objects, and may be released on another thread. A public allocator would
   have to travel with every storage/control and handle (or be type-erased),
   adding per-object state, lifetime coupling, and layout surface. The current
   stateless always-equal pooled allocator is safe to release from any handle
   or thread without allocator propagation rules leaking into the API.
2. **Deterministic outputs and the no-heuristic rule.** Allocation policy must
   remain observationally neutral: only capacity, memory reuse, timing, and
   `std::bad_alloc` occurrence may differ. Existing deterministic capacity
   hints (`reserve`, `adopt`, `parse_into*`, borrowed parses) already cover
   large-document shaping without letting caller-supplied policy affect
   content, ordering, diagnostics, or checksums. Custom allocators would need
   the same proof and tests before becoming a supported contract.
3. **API/ABI stabilization direction.** The project keeps the public module
   surface small and experimental while contracts settle; module class layouts
   are explicitly outside ABI compatibility guarantees
   ([architecture.md](../architecture.md#module-abi-and-layout-policy)).
   Threading an allocator parameter through `document`, `builder`, parser
   facades, format contract, reflection, and `json::builder` would expand the
   source and layout surface before a measured need exists.
4. **No benchmark justification.** Large-document coverage already measures
   16/64/128/256 MiB payloads with checksum stability, peak RSS, and timing,
   and allocation tests cover reuse and failure paths. No measurement currently
   demonstrates a benefit from custom allocators over the fixed pool combined
   with capacity reuse and borrowed parsing, so the API cost is not justified.

## Supported controls today

Callers that need to shape large-document allocation use the public APIs:

- reserve exact arena counts with `engine::builder::reserve` or let parser
  capacity hints grow stores on demand;
- reuse structural capacity with `builder::adopt`, `parser::parse_into`, and
  `dom::parser::parse_into*`;
- reuse parser scratch and padded input buffers with a persistent
  `dom::parser`, `padded_string::reserve`, and `padded_string::assign`;
- avoid whole-input copies with `parse_borrowed`/`parse_into_borrowed`;
- reuse output memory with `stringify_to` and caller-owned buffers;
- use `reflect::json::builder` for fluent construction with sticky
  allocation-limit errors, or `engine::builder` for low-level bottom-up
  construction with `std::bad_alloc` propagation.

## Future extension constraints

If allocator customization is added later, it must be additive and preserve
every contract above:

- existing `document`, `builder`, parser, and `json::builder` signatures and
  default behavior stay unchanged; any allocator-aware entry point is a new
  opt-in API rather than an allocator template parameter on existing exported
  classes, and its lifetime/ownership rules are documented explicitly;
- allocation policy is owned by the storage/control so handles, moves, slot
  reuse, and cross-thread release remain safe without dangling allocator
  references;
- the 32-bit storage limits, depth limits, error codes/messages, move-only
  ownership, sticky `json::builder` failure behavior, and no-heuristic rule
  remain intact; allocation failures keep propagating as `std::bad_alloc` or
  the documented sticky errors, never as partial documents;
- deterministic tests sweep every allocation index for the new paths, verify
  identical serialized output and checksums across allocators, and record
  large-document benchmark results before the default changes. The fixed
  bounded pool remains the default unless a measured benchmark case justifies
  otherwise.

## Verification map

The contract is exercised by the existing deterministic suites and benchmark
harness:

- pool reuse, disabled-pool fallback, thread teardown, and large-block churn:
  `engine.pool.*` tests in `tests/engine/test_engine.cpp`,
  `engine.pooled_allocator.disabled_pool_roundtrip`;
- document and builder allocation failures:
  `engine.allocation_failure`, `builder.allocation_failure`,
  `builder.allocation_safety`, `builder.conversion_allocation_failure`,
  `parser.parse_into_allocation_failure`, `parser.scalar_allocation_failure`,
  `dom.padded_string_allocation_failure`;
- capacity reuse and large-document behavior:
  `engine.builder.reserve_*`, `engine.builder.arena_growth_boundaries`,
  `engine.builder.growth_boundaries_large_flat`,
  `engine.pool.large_reserve_reuse_and_flush`, and
  `dom.parser.edge_large`;
- large-tier parse/serialize benchmark checksum stability:
  `benchmarks/README.md` and `benchmarks/bench_parse.cpp`.
