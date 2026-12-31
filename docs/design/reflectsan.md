# ReflectSan design: fused, deterministic sanitizer for Reflect

Status: design proposal for issue #68 with implemented core, runtime, shadow,
report, replay, and standalone `reflectsan_rt` C ABI layers, the opt-in
`reflectsan` CLI, opt-in witness hooks, and an opt-in Clang 23 pass plugin
prototype for scalar integer division/remainder, signed overflow, and shift
exponent checks. This document
separates the implemented `reflect.sanitize.core`, `reflect.sanitize.runtime`,
`reflect.sanitize.shadow`, complete `reflectsan.report.v1` writer with
allocation-free fatal output, deterministic shadow/quarantine slice, replay
artifacts, standalone C ABI runtime library slice, CLI subcommands, opt-in
Reflect witness hooks, and the compiler pass prototype from the full compiler
check inventory, GCC plugin, automatic hook insertion, and full CI integration
that remain proposed. Unless a section is explicitly marked "Implemented", the
artifacts described here do not exist yet.

## 1. Summary

ReflectSan is an additional first-party sanitizer for Reflect: one compiler
instrumentation pass, one shadow/metadata model, one runtime, and one
deterministic JSON diagnostic model that together cover the ASan and UBSan
check classes used by the project plus Reflect-specific arena, tape, offset,
and boundary invariants. It does not replace standard ASan+UBSan builds.
Those builds, the Clang libFuzzer targets, and the sanitizer stress workflow
remain the independent ground truth and stay required in CI.

The design has three deliberately separate layers:

1. Pure, deterministic witness validators that check data-structure
   invariants from explicit values without relying on allocator state, timing,
   addresses, or randomness. The first slice is implemented in
   `reflect.sanitize.core`, re-exported through `reflect.sanitize`, and tested.
2. An opt-in instrumentation pass and runtime for memory, arithmetic, and
   lifetime checks, with proof-based check elision and a compact shadow model.
3. Reflect-aware hooks and modes that call the witness validators at engine,
   scanner, parser, on-demand, stream, patch, and builder boundaries in
   sanitizer builds.

## 2. Goals and non-goals

Goals:

- One instrumentation pass and one runtime that cover the ASan classes
  (stack, heap, and global bounds; use-after-free, use-after-scope, and
  use-after-return; double free and mismatched free; pointer overflow and
  null/dereference; container overflow) and the UBSan classes (signed and
  unsigned overflow, shift, division and remainder, null/alignment/object
  size, enum, vptr, float-cast, bounds, and nonnull returns) in one build
  configuration instead of two independent instrumentation stacks.
- Stronger Reflect diagnostics: exact arena, node, text-range, tape, offset,
  and patch-boundary witnesses that standard sanitizers cannot see because
  they are library-level `uint32_t` indices and slices, not raw pointers.
- Deterministic behavior and output: the same binary, input, and options
  produce the same checks, the same first failure, and byte-identical JSON
  reports. No timestamps, pointer addresses, allocator-dependent ordering,
  or timing thresholds appear in reports.
- Faster than running ASan and UBSan together on normal workloads through
  fused checks, compact metadata, a cheap inline fast path, and deterministic
  proof-based elision of redundant checks. Performance claims are gated on a
  committed benchmark protocol and published measurements.
- Opt-in isolation: default Reflect builds, ABI, public APIs, module layout,
  and outputs are unchanged unless a sanitizer build configuration is chosen.

Non-goals:

- Replacing or weakening standard ASan+UBSan CI, the fuzz workflow, or the
  sanitizer stress workflow. Those remain required evidence.
- Detecting every possible C++ undefined behavior, data race, or
  uninitialized read. For example, leak detection and thread-safety checks
  are not part of the first fused build; ASan/LSan and dedicated tooling
  remain the ground truth there.
- Repairing, guessing, or heuristically suppressing violations. A failed
  proof emits a runtime check; unknown inputs are not assumed safe.
- Making sanitizer instrumentation part of the default release artifact or
  changing Reflect's public JSON, error, checksum, or benchmark behavior.
- Supporting MSVC or non-x86/ARM targets in the initial milestones.

## 3. Vocabulary and status markers

- Site: one instrumented program point identified by a stable numeric
  `site_id` and source location.
- Witness: a value-level invariant check over library metadata (for example a
  `uint32_t` slice against an arena size), independent of shadow memory.
- Shadow: side metadata keyed by address or allocation identity.
- Proof rule: a named, deterministic analysis rule that can prove a check
  redundant or always failing. Rules have explicit preconditions and either
  succeed with a certificate or return unknown. Unknown always keeps the
  runtime check.
- Implemented: present in this tree (`reflect.sanitize`, its tests, and this
  document).
- Proposed: design only.

## 4. Threat model and deterministic guarantees

### 4.1 Threat model

ReflectSan targets memory-safety and invariant violations in first-party
Reflect code and in C++ code linked with it:

- Malformed, adversarial, or unexpectedly large JSON input reaching scanner,
  parser, lexer, on-demand, stream, validate, clean, patch, builder, or
  reflective conversion paths.
- Out-of-range `uint32_t` offsets/lengths and child indices in the flat
  document arena, where the underlying storage is valid but the logical range
  is not.
- Incorrect preorder tape metadata, token counts, subtree bounds, or depth
  accounting in the scanner/on-demand path.
- Caller misuse and implementation bugs in ordinary C++ memory and
  arithmetic: out-of-bounds accesses, lifetime violations, invalid frees,
  signed overflow, bad shifts, and invalid casts.
- Regression fixtures that intentionally inject one of the checked defects.

The model trusts the compiler, linker, sanitizer runtime, and test harness.
It does not attempt to defend against a compromised toolchain, hardware
faults, or an attacker who can already write arbitrary process memory.

### 4.2 Exact deterministic guarantees

For a fixed binary (including toolchain and build flags), fixed input, and
fixed option set:

1. Site assignment is deterministic. `site_id` is derived from the source
   path relative to the repository root, 1-based line and column, mangled
   function name, check class, and occurrence ordinal within that tuple using
   a fixed FNV-1a 64-bit hash reduced to 32 bits, with collision handling by
   sorted site tuples. Compiler temporary names and TU discovery order are
   not inputs. Inline and template duplicates with the same site tuple share
   an id.
2. Proof decisions are deterministic. Only deterministic analyses and fixed
   proof rules are used. There is no sampling, profile data, wall-clock
   timeout, randomization, or cost-model threshold. A fixed analysis budget
   may stop early, but stopping maps to "unknown" and keeps the runtime
   check.
3. Runtime check execution order is deterministic for single-threaded
   execution: checks execute in the instrumented program order. The first
   fatal violation aborts at a deterministic site. In non-fatal collection
   mode, `sequence` is assigned from a per-thread monotonic counter starting
   at zero; cross-thread merge orders by `(thread_id, sequence)` with
   `thread_id` assigned from a deterministic thread registry.
4. Report ordering is deterministic: entries are emitted in ascending
   `sequence` for a single thread and in `(thread_id, sequence)` order for a
   merged report; duplicate suppression keeps the first occurrence under the
   documented key; cap overflow is deterministic and recorded as
   `dropped_count`.
5. Error classification is deterministic: each violation maps to one stable
   `category`, numeric `code`, and `code_name`. The first failing check at a
   site wins; lower-priority checks at the same site are not evaluated after
   a fatal failure.
6. Report bytes are deterministic: fixed field order, no timestamps, no raw
   addresses, no allocator addresses, no pointer-value hashes, no
   environment-derived data except explicitly requested options echoed in a
   fixed field, and stable escaping.
7. Reflect witness checks are exact over the supplied witness values. A
   witness check depends only on its explicit inputs and returns the first
   violation in the documented check order. It never consults allocation
   state or the current time.
8. Quarantine is deterministic: a fixed-capacity FIFO ring configured at
   startup; eviction order is free order (oldest freed entry first), never
   time-based.

Standard sanitizer libraries may print symbolizer-dependent text or use
addresses in their own reports. ReflectSan reports keep addresses out of
ordered, hashed, or compared fields; symbolized frames, when enabled, are
informational fields excluded from deterministic ordering.

## 5. Architecture

```mermaid
flowchart LR
  src["C++26 modules and tests"] --> pass["ReflectSan pass (Clang 23 first)"]
  src --> witness["reflect.sanitize witness validators"]
  pass --> meta["static metadata and proof certificates"]
  pass --> ir["instrumented IR"]
  ir --> rt["ReflectSan runtime"]
  witness --> rt
  rt --> report["deterministic JSON report and replay artifact"]
```

Components, all proposed unless marked implemented:

- `src/sanitize/sanitize.cppm` (`reflect.sanitize`, implemented prototype):
  engine-kind `check_dom` witness wrapper and re-export layer over
  `reflect.sanitize.core`. It imports `reflect.engine`,
  `reflect.sanitize.core`, and standard library facilities.
- Clang 23 LLVM new-pass-manager plugin prototype (`REFLECTSAN_PLUGIN=clang`,
  implemented opt-in): a pipeline-start extension for scalar integer
  division/remainder, signed overflow, and shift exponent checks. Fused
  memory/arithmetic checks, automatic witness calls, and the full check
  inventory remain proposed.
- GCC 16 plugin, proposed and optional: a GIMPLE pass using the same proof
  rules and metadata contract. If the plugin is unavailable or unsupported on
  a platform, ReflectSan still provides witness checks and the runtime
  contract, but full automatic instrumentation is not claimed.
- `src/sanitize/core.cppm`, `src/sanitize/runtime.cppm`,
  `src/sanitize/runtime_impl.cpp`, and `src/sanitize/shadow.cppm`
  (`reflect.sanitize.core`, `reflect.sanitize.runtime`, and
  `reflect.sanitize.shadow`, implemented): range-based category catalog,
  complete `reflectsan.report.v1` schema with site metadata and provenance,
  deduplication including limit/path/provenance, contiguous retained
  sequences, strict option parsing with `unsigned_overflow`, compiled/runtime
  mode compatibility, per-category policy, deterministic thread registry,
  site key/id helpers, a compiled module implementation unit that emits the
  runtime state and sorted site manifest once, and a fixed-capacity shadow,
  allocation state machine, provenance table, and quarantine slice.
- Runtime library `reflectsan_rt`, split into a standalone linked C ABI
  target (`runtime/reflectsan_rt.h`, `runtime/reflectsan_rt.cpp`) built when
  `REFLECTSAN_ENABLE` or `REFLECTSAN_WITNESS` is enabled: ABI version 2 and
  schema identifiers, mode helpers and compatibility, compiled defaults,
  strict option parsing, site key/id helpers, the sorted 25-site manifest,
  and the deterministic shadow, allocation state, provenance, and quarantine
  state with fixed-capacity C structs and diagnostic outputs are exported
  with C linkage without module imports or a `reflect` link dependency. The
  C ABI also exposes fixed-capacity report state (32 retained entries) and
  renderers, replay metadata and artifact writing, pure deterministic witness
  validators, and single-thread witness hook state/entry points for text
  range, parser, on-demand, SIMD block, stream, patch, builder, UTF-8, and
  escape decode witnesses. The
  library is compiled without ReflectSan instrumentation and without AVX2-only
  requirements.
- Reflect-aware hooks, partially implemented behind `REFLECTSAN_WITNESS=ON`:
  engine builder finish/text views, element/member marks, push bounds, pool
  class selection, and reserve/append size checks, scanner tape build, SIMD
  block classification, and string decode outputs, parser completion, value
  boundaries, serializer document stringify, on-demand decoded string
  insertion, typed token read, token pointer and depth walk, stream
  segment/rebase checks, and patch pointer/frame/node checks. Builder mark
  hooks also track the last closed range end per table and validate cross-call
  LIFO monotonicity. Automatic hook insertion and the compiler pass remain
  proposed; the scanner has no separate row-level helper because the 64-byte
  block classifier is the SIMD boundary. Witness calls never change return
  values or checksums when validation succeeds.

Build separation rule: a sanitizer configuration is a separate build tree
with consistent compile options for every module interface unit, module
implementation unit, test, and linked user target. Mixing ReflectSan and
non-ReflectSan objects that share module interfaces is unsupported because
BMI compatibility and inline-function bodies must agree. Standard ASan,
UBSan, and ReflectSan runtimes are never linked into the same binary.

## 6. Fused instrumentation and check inventory

### 6.1 Compiler checks

The pass instruments loads, stores, pointer arithmetic that feeds memory
access, calls to allocation/deallocation boundaries, and selected arithmetic
operations. A single fast path is used for all memory checks: compute the
address range, compare against the shadow cell or allocation record, and call
a cold runtime handler only on failure or on state transitions.

| Class | Checks | Code category | Metadata | Deterministic elision examples |
| --- | --- | --- | --- | --- |
| Stack bounds | stack object redzones, stack-buffer-overflow, stack-buffer-underflow | address | stack frame shadow, object size, frame id | constant index in bounds; loop index proven in `[0, N)`; object never address-taken |
| Heap bounds | heap-buffer-overflow, container-overflow | address | allocation record base/size/state, container size shadow | allocation size constant and access range proven inside; container validity established by dominating check |
| Global bounds | global-buffer-overflow | address | global record base/size, static section id | constant global access in bounds |
| Null and alignment | null dereference, misaligned access | address | shadow cell, alignment from type | nonnull attribute without intervening unknown call; known alignment from `alloca`/global/attribute |
| Use after free | heap-use-after-free | temporal | allocation id, live/freed/quarantined state, generation | object allocated in dominating block and no free or escape call on path |
| Use after scope | stack-use-after-scope | temporal | stack scope id and lifetime end | pointer provably not used after lifetime end; same-block non-escaping pointer |
| Use after return | stack-use-after-return | temporal | return-slot state table, frame id | address not escaping frame; function proven noreturn path or no return of address |
| Free validity | double-free, invalid-free, mismatched allocator | temporal | allocation record state, allocator tag, quarantine ring | straight-line single free with no intervening free/call; constant null free |
| Pointer overflow | pointer-overflow | address | address arithmetic check | constants; range bounded well inside address space |
| Provenance | pointer-provenance mismatch | address | provenance SSA value and pointer shadow | provenance identical by construction through dominating allocation; unknown provenance skips this class only |
| Signed overflow | `+`, `-`, `*`, unary `-` on signed integers | arithmetic | operand width, IR type | constants; `KnownBits` proves no overflow; dominating range check |
| Unsigned overflow | opt-in unsigned-integer-overflow | arithmetic | operand width, IR type | disabled by default in `fast`; configurable in `full`; constants proven non-wrapping |
| Division and remainder | division/remainder by zero, `INT_MIN / -1`, `INT_MIN % -1` | arithmetic | operand width, signedness | divisor known nonzero; divisor constant not `-1` when dividend can be `INT_MIN` |
| Shifts | negative or too-large shift count, negative left operand of signed left shift | arithmetic | operand width, signedness | constant count in range; knownbits proves nonnegative or in-range base |
| Conversions | float-cast-overflow, enum out of range, bool invalid value | type | source/target type, enum range metadata | constant conversion in range; enum range from declaration |
| Indirect calls and returns | bad vptr, nonnull return violation, unreachable | type | vtable pointer check or return attribute | direct call of known function; proven non-null return value |
| Object size and bounds | `-fsanitize=object-size`, array bounds | address | static type size, allocation size | object size constant and index proven in bounds |

All checks funnel through the same metadata lookup. A violation maps to one
stable code such as `asan_stack_buffer_overflow`, `asan_heap_use_after_free`,
`ubsan_signed_overflow`, or `ubsan_shift_exponent`, with a numeric value in
the report.

### 6.2 Reflect-specific witnesses

These checks are value-level invariants over Reflect's flat representation.
They are implemented as pure witness validators first (see section 10) and are
called from sanitizer builds at the listed boundaries when
`REFLECTSAN_WITNESS=ON`; remaining gaps are marked in the status column.

| Area | Exact invariant | Boundary | Prototype status |
| --- | --- | --- | --- |
| Engine text arena | `offset <= text.size()` and `length <= text.size() - offset` for every string slice, raw floating token, and object key | `engine::value` string/key accessors, parser finish, builder `text_view` | Implemented as `check_text_range` |
| Engine DOM nodes | non-empty document has node 0 of kind null, `root_index < nodes.size()`, each kind is valid, `flag` is set only for boolean or floating raw-token nodes | `builder::finish`, DOM parse completion | Implemented as `check_dom` |
| DOM containers | array slice lies in `elements`; every element index is `< nodes.size()`; object slice lies in `members`; every member key range lies in text; every value index is `< nodes.size()` | DOM parse, serializer traversal, patch conversion, reflective conversion | Implemented as `check_dom` |
| Scanner tape | every token range satisfies `begin <= end <= input.size()`; container delimiters match kind; scalar lexemes are non-empty and match literal/quote shape; `subtree_end` is one past the subtree and lies in `(index, token_count]`; container `count` equals direct element count or member count; object children alternate key string and value; depth does not exceed configured limit | `scanner::structural_index::build`, on-demand document parse | Implemented as `check_tape` |
| On-demand views | token pointer lies in the document token array; token index used by decoded cache is in range; decoded result is valid UTF-8; `current_depth` walk stays inside the token array | on-demand value construction and decode cache lookup | Implemented as `check_utf8`, `check_ondemand_token_pointer`, `check_ondemand_token_index`, and `check_ondemand_depth_walk`; hooks at decode insertion, typed read, and depth walk |
| Parser offsets | `pos_ <= input.size()`, `source_base_ + offset` does not exceed `UINT32_MAX`, pending marks and member indexes are in range, depth never exceeds `max_depth` | parser value, member, and finish paths | Implemented as `check_parser`; position, source base overflow, depth, and pending-empty checks at value boundary and run completion |
| UTF-8 and escape decode | output bytes are valid UTF-8 for escaped and raw string paths; accepted escapes reject overlong forms, surrogates, and values above U+10FFFF | scanner decode, on-demand decode, parser decode | Implemented as `check_utf8` and `check_escape_decode`; hooks at on-demand decode insertion, scanner `decode_string` output, and parser escaped/raw string and key paths (both full and fast parser implementations) |
| Patch traversal | operation paths decode to valid pointers, frame `next <= source.size()`, array indices parse without overflow, copied node conversion indexes stay in range | `apply_patch`, `diff` conversion | Implemented as `check_patch_path_token`, `check_patch_frame_next`, and `check_patch_node`; hooks at pointer decode, frame traversal, and copy conversion |
| Stream framing | each document segment is within input capacity, rebased offsets do not overflow, document index paths are consistent | `document_stream` boundaries | Implemented as `check_stream_segment` and `check_stream_rebase`; hooks at segment bounds, document rebase, and error rebase |
| Builder and arena | LIFO marks monotonic across calls; pushed node indexes fit `uint32_t`; pool allocator size class is in range; reserved sizes and text appends do not truncate `uint32_t` | `engine::builder` push/mark/append | Implemented as `check_builder_mark`, `check_builder_mark_history`, `check_builder_node_index`, `check_builder_size`, and `check_builder_pool_class`; hooks at `finish` DOM, `text_view` range, marks with per-table cross-call history, `push`, pool allocation, `reserve`, and size/appending builder methods |
| SIMD scanning | block reads stay within size or guarded tail; mask popcounts match emitted indices; parser guarded AVX2 path reads only within `size - index >= 32` | SIMD kernels, parser fast paths | Implemented as `check_simd_block`: block bounds, valid-mask popcount, and observed-mask containment at scanner block classification |

These invariants are derived from the current implementation, including
`document::node` (kind, flag, offset/length payload), `document::member`,
`scanner::token`, on-demand's token-pointer views and decoded-string cache,
parser `source_base_`/`pending_` indexes, and patch's frame traversal. Where
the current code already defensively returns a fallback value, ReflectSan
reports the failed witness instead of silently masking the defect in
sanitizer builds.

## 7. Metadata, shadow, and provenance

### 7.1 Shadow layout

- One shadow byte per 8 application bytes, aligned to 8 bytes, covers the
  process address space range registered at init. Values 0..7 mean the
  number of addressable bytes in that 8-byte granule; `0xF1` marks a redzone,
  freed, or recycled cell; `0xF2` marks stack-use-after-scope (scope exit);
  `0xF3` marks stack-use-after-return (frame return); `0xF4` marks a
  quarantined record.
- A compact allocation table indexed by allocation id stores base, size,
  region kind (heap, stack, global, arena, return-slot), state, generation,
  allocator tag, and fixed-size provenance links. The shadow cell stores the
  id for records that need a pointer lookup rather than a full table scan.
- Shadow accesses use a direct address-to-shadow mapping with a single
  shift and add on the fast path. The fast path contains no locks; thread
  registration owns a thread-local metadata block, and records are
  immutable once published except for state transitions.
- Quarantine: a fixed-capacity FIFO ring of freed allocation records. The
  default size is configurable at startup; oldest entries are evicted in free
  order (FIFO) until a new entry fits, never by time. Allocations larger than
  the quarantine capacity bypass quarantine and are recycled immediately; a
  zero capacity leaves freed records in the `freed` state. Disabling
  quarantine is allowed for `fast` and must be recorded in the report options
  field because it changes which use-after-free cases are observed.

### 7.2 Allocation state machine

Each allocation record moves through deterministic states:

`allocated -> live -> freed -> quarantined -> recycled`

with stack frames adding `scope_entered -> scope_left` and
`frame_returned`. Every transition is idempotent and checked: a second free
in `freed` or `quarantined` reports `shadow_double_free`; freeing an address
not matching a live record base reports `shadow_invalid_free`; freeing with a
different allocator tag reports `shadow_mismatched_free`; access while state
is `freed` reports `shadow_use_after_free`, while access to a quarantined
record reports `shadow_quarantine_access`; access to a recycled record or
with a stale generation reports `shadow_stale_generation`; access after the
owning scope token ends reports `shadow_use_after_scope`; access to a
returned frame slot reports `shadow_use_after_return`.

### 7.3 Provenance

The compiler pass maintains a provenance value in parallel with instrumented
pointers:

- An allocation, stack object, global object, or Reflect arena segment
  creates a provenance id.
- GEP, bitcast, select, phi, and pointer arithmetic propagate provenance.
- Pointer stores write provenance into a pointer-provenance shadow slot
  keyed by the stored pointer location; loads read it back. If a pointer
  passes through external code, inline assembly, or an unknown call, its
  provenance becomes `unknown`.
- A memory access checks provenance only when the access has a concrete
  provenance id and the shadow record has a concrete id. A mismatch is
  `pointer_provenance_mismatch`. With `unknown` provenance the class is
  skipped, while bounds and state checks still run. This rule prevents false
  positives at library boundaries and is deterministic because unknown is a
  static property of the IR path, not a runtime guess.

Reflect's own DOM and tape use index/offset values instead of pointers, so
their provenance is represented by the witness fields: arena identity,
epoch, node/token index, range offset, and range length. Arena epoch
increments on document move or reuse and is checked by witness calls to
reject stale views.

### 7.4 Static metadata and site table

Each instrumented site emits a fixed record in a sorted side table:
`site_id`, source file/line/column, function name, check class, proof status
(`checked`, `elided`, `proven_violation`), proof rule id, and witness class.
The table is emitted with deterministic content and sorted by `site_id`.
`reflectsan-manifest.json` exports it for audit and for correlating JSON
reports with source. Proof certificates contain only rule id and the fact
that justified elision, never analysis timing or internal pointer values.

## 8. Proof-based check elision

Every check starts as `unknown`. The pass runs fixed rules in a fixed order.
If any rule proves the check cannot fail under the exact check contract, the
check is elided and a certificate is recorded. If a rule proves the check
always fails on a reachable path, the pass records `proven_violation` and
emits an unconditional deterministic trap with a compile-time note instead
of an ordinary branch; this avoids relying on downstream undefined-behavior
optimization. A rule that cannot decide returns unknown and the runtime
check stays.

Rules and exact preconditions:

- `const-range`: all operands are constants and the operation is evaluated
  with exact-width integer arithmetic; proves in-bounds or always-failing.
- `known-bits`: `KnownBits` on the offset/size operand proves nonnegative
  and the addition/multiplication cannot wrap for the object size; the
  object size itself must be concrete or prove an upper bound at most the
  lower bound.
- `dominating-bounds`: a dominating branch, `llvm.assume`, or comparison
  proves `0 <= index < count` and the count is proven `<= allocation_size /
  element_size`; the object base must dominate the access with no intervening
  reallocation, free, or unknown call.
- `dominating-lifetime`: allocation/scope entry dominates the access and no
  free, scope exit, return, or unknown call lies on any path between the
  definition and the access; for stack objects the access is inside the
  object's lexical lifetime.
- `nonnull`: an operand is a global, `alloca`, by-reference argument with
  `nonnull`, or the result of an allocation function, and no unknown call
  intervenes that could observe or replace it.
- `alignment`: pointer alignment is proven by an aligned global/allocation,
  by `align` attributes, or by `KnownBits` low bits on the address with no
  intervening unknown pointer mutation.
- `alias-not-lifetime`: alias analysis may refine which object a pointer may
  refer to, but may not by itself prove lifetime or bounds safety unless the
  object size and lifetime are also proven.
- `witness-static`: a witness invariant whose operands are compile-time
  constants can be decided directly; otherwise the witness call remains.

Explicitly forbidden as proof inputs: profile counts, branch probabilities,
sampling, wall-clock budgets, iteration count thresholds that turn into
"safe" on timeout, `noalias` attributes alone, and pointer equality guesses.
A fixed SSA walk cap or fixed recursion cap is allowed only if hitting the
cap returns unknown and emits the check. Rule order is fixed and documented;
a certificate names the single deciding rule.

### 8.1 Implemented prototype rule slice

The optional Clang 23 new-pass-manager plugin in `tools/reflectsan_plugin`
implements four scalar integer arithmetic check classes:

- `ubsan_division_by_zero` (`sdiv`, `udiv`, `srem`, `urem` divisor nonzero)
  and `ubsan_division_overflow` (signed `sdiv`/`srem` with
  `dividend == INT_MIN && divisor == -1`);
- `ubsan_signed_overflow` for scalar `add`, `sub`, and `mul` instructions with
  the `nsw` flag, including unary negation lowered as `sub nsw 0, x`; unsigned
  wrapping operations without `nsw` are deliberate and are not candidates;
- `ubsan_shift_exponent` for scalar `shl`, `lshr`, and `ashr` when the
  unsigned exponent is not below the operand bit width, which rejects both
  negative and too-large counts with one unsigned comparison. Negative left
  operands of signed left shifts are not instrumented in this slice because
  scalar shift IR does not encode signedness; that check class remains open.

Every candidate site starts `checked`; the plugin evaluates the rules below in
this fixed order and stops at the first deciding rule. Only the three rules
applicable to these integer checks can decide in this slice;
`dominating-lifetime`, `nonnull`, `alignment`, `alias-not-lifetime`, and
`witness-static` keep their documented names and order and return unknown.

- `const-range`: for `ubsan_division_by_zero` the check operand is the
  divisor; a `ConstantInt` divisor decides directly (zero is
  `proven_violation`, nonzero is `elided`). For `ubsan_division_overflow`
  both dividend and divisor must be `ConstantInt`; `INT_MIN / -1` is
  `proven_violation`, every other constant pair is `elided`. For
  `ubsan_signed_overflow` both operands must be `ConstantInt`; the operation is
  evaluated at twice the operand width as a signed interval and is
  `proven_violation` when the exact result is outside the signed width, else
  `elided`. For `ubsan_shift_exponent` the exponent must be `ConstantInt`; a
  value at least the operand width is `proven_violation`, otherwise `elided`.
- `known-bits`: `llvm::computeKnownBits(value, DataLayout)` is evaluated with
  no assumption cache, profile data, or context instruction. For division by
  zero, any known-one divisor bit proves nonzero (`elided`). For signed
  overflow, the check is `elided` when the divisor is a constant other than
  `-1`, the dividend is a constant other than `INT_MIN`, the divisor has any
  known-zero bit (ruling out all-ones `-1`), or the dividend has its sign bit
  known zero or any non-sign bit known one (ruling out `INT_MIN`). The
  prototype `ubsan_signed_overflow` rule converts each operand's known bits
  into an exact signed interval: a known nonnegative or known negative value
  ranges from its known-one bits to the negation of its known-zero mask, and a
  value with unknown sign ranges from those known-one bits plus the sign bit
  to the inverse known-zero mask without the sign bit. The interval is
  propagated through `add`/`sub`/`mul` at twice the operand width and elides
  the check when both bounds fit the signed width. For `ubsan_shift_exponent`,
  the maximum unsigned value consistent with the known bits (`~Known.Zero`)
  must be below the operand width to elide the check.
- `dominating-bounds`: an `llvm.assume` operand or conditional branch
  condition must imply `v != bad` at the use for `bad` equal to `0` (divisor),
  `-1` (divisor), or `INT_MIN` (dividend). Exact supported patterns are
  `icmp ne v, bad` on the true path, `icmp eq v, bad` on the false path,
  `sgt`/`slt`/`ugt`/`ult` against zero on the true path when `bad` is zero,
  `and` on the true path, and `or` on the false path, with a fixed recursion
  depth cap of 8 that maps to unknown. Operand matching is exact SSA equality,
  or non-volatile non-atomic loads from the same pointer with no instruction
  that may write memory between the guard and the use along a unique
  single-successor chain. The guard block suffix after the guard load must not
  write, each intermediate block must be the single successor of the previous
  block that dominates the use with no writes, the chain is capped at 16
  blocks, and the use block prefix before the use must not write. A conditional
  branch guard is accepted only when the guarded target has that branch block
  as its single predecessor and dominates the use block. `llvm.assume` calls
  are treated as non-writing. For `ubsan_signed_overflow` and
  `ubsan_shift_exponent`, the same dominance and operand-matching rules collect
  signed range facts from `slt`/`sle`/`sgt`/`sge` on the true or false path and
  from unsigned `ult`/`ule`/`uge`/`ugt` when the constant threshold has a clear
  sign bit, with `and` on the true path and `or` on the false path intersecting
  facts and the dual paths intersecting only facts proven by both sides. Each
  dominated operand starts from its full signed type range (or its exact value
  when constant) and is narrowed by the collected facts; `ubsan_signed_overflow`
  is elided when the resulting interval operation fits the signed width, and
  `ubsan_shift_exponent` is elided when the exponent interval is inside
  `[0, width - 1]`.

`proven_violation` emits an unconditional trap before the operation and moves
the operation to an unreachable continuation; `checked` emits a guard in fixed
order (division by zero before signed overflow) that calls the fatal runtime
handler; `elided` emits no runtime call. Signed overflow guards call
`llvm.sadd.with.overflow`, `llvm.ssub.with.overflow`, or
`llvm.smul.with.overflow` and test the overflow result; shift exponent guards
test `exponent >= bitwidth` unsigned. The pass runs at the pipeline start
extension point so proof decisions see source-order IR before optimization;
the manifest records the resulting decisions. Site tuples are
`(file, line, column, function, check_class)` plus an ordinal assigned in
sorted tuple order and deterministic candidate order. The file, line, and
column come from the instruction debug location when present and otherwise
from the module source filename with line and column zero; the function is
the IR symbol name. The path is used exactly as emitted by the compiler, so
repository-relative site identities require a relative compile path or
`-fdebug-prefix-map`. A folded 32-bit `site_id` or 64-bit `site_key` collision
between distinct tuples is a fatal compile error that lists both tuples,
matching the manifest validation contract in section 4.2. The prototype does
not yet resolve cross-TU inlining to the original debug scope, does not cover
vector integer division, and does not allocate numeric `core::code` values;
the arithmetic code range and report-runtime handler integration remain
follow-up work.

## 9. Runtime, reporting, ordering, and error model

### 9.1 Modes

- `fast`: fused core address, lifetime, and arithmetic checks with minimal
  allocation metadata; no stack-use-after-return table; quarantine disabled
  unless requested. Intended for performance comparison and broad test runs.
- `full`: all listed ASan/UBSan classes plus provenance, stack-use-after-scope
  and use-after-return, and Reflect witnesses; quarantine enabled with fixed
  default capacity.
- `fuzz`: `full` plus deterministic artifact emission: on a fatal violation
  the runtime writes the raw input, option line, and report JSON to the
  configured artifact directory, then aborts with the same status as `full`.
  No random naming or timestamps are used; the artifact directory name is the
  SHA-256 of length-prefixed schema, tool version, ABI version, mode,
  canonical options, and input bytes.
- `ci`: `full` plus deterministic option normalization (`seed` is rejected
  in every mode; ordering is fixed), an aggregated JSON summary at process
  exit, and exit status 2 for any recorded violation.
- Build versus runtime mode (implemented in runtime): `fast` builds accept
  only `fast` runtime options; `full`, `fuzz`, and `ci` share full
  instrumentation and accept every runtime mode. Incompatible combinations
  are configuration errors with exit code 3. `unsigned_overflow=true` is
  accepted in `full`, `fuzz`, and `ci` and rejected in `fast`. The opt-in
  witness hook set is compiled identically for every mode; see section 12 for
  the complete implemented mode differences.

### 9.2 Options and initialization

Options come from the CLI wrapper, an environment variable, or a runtime
configuration call, in that precedence order. Keys are fixed and validated
strictly: `mode`, `quarantine_bytes`, `report_limit`, `continue_mode`,
`exit_on_error`, `artifact_dir`, `symbolize`, `flush_each_report`,
`unsigned_overflow`. Unknown keys, duplicate conflicting keys, `seed`, and
incompatible modes are configuration errors reported with a stable diagnostic
rather than ignored. Identical duplicate values are accepted. Initialization runs once before the
first instrumented check on a thread; initialization itself is not
instrumented with ReflectSan.

### 9.3 Error ordering, deduplication, and exit codes

- Fatal errors: the first violation in execution order is reported, then the
  process aborts or exits with code 2 according to mode. No later checks run
  on that thread.
- Non-fatal/non-mutating invariant reports (for example a witness report in
  diagnostic collection mode that is explicitly opted into) are appended
  with monotonic `sequence`. They never suppress abort behavior for memory
  and lifetime classes.
- Dedup key: `(site_id, thread_id, code, index, offset, length, limit, path,
  detail, provenance)` with `detail`, `path`, and `provenance` compared
  byte-for-byte. First occurrence wins. `dropped_count` counts duplicates, cap
  drops, and suppressed reports so totals remain accountable.
- Cap: `report_limit` defaults to 256 entries; once reached, further new
  entries increment `dropped_count` without changing retained entries. The
  caller-owned `reflectsan_rt_report_state` C ABI struct has a fixed capacity
  of `REFLECTSAN_RT_REPORT_ENTRY_CAPACITY` (32) retained entries; its init
  clamps the requested limit to that capacity while `dropped_count` accounts
  for entries beyond it.
- Exit codes: 0 for no violation, 2 for a recorded violation in `ci`/report
  mode, 3 for configuration or runtime-internal failure, 134/SIGABRT style
  termination for abort-on-error modes as chosen by configuration. The CLI
  maps these to a single documented table.

### 9.4 JSON report schema

Schema identifier: `reflectsan.report.v1`. Top-level object with fixed field
order:

```json
{
  "schema": "reflectsan.report.v1",
  "mode": "full",
  "input_size": 128,
  "error_count": 1,
  "dropped_count": 0,
  "errors": [
    {
      "sequence": 0,
      "thread_id": 0,
      "site_id": 17,
      "category": "reflect",
      "code": 1007,
      "name": "dom_child_index_out_of_range",
      "index": 2,
      "offset": 3,
      "length": null,
      "limit": 5,
      "file": "src/engine/engine.cppm",
      "line": 742,
      "column": 5,
      "function": "reflect::engine::detail::value_access::array_child",
      "path": null,
      "detail": "element child index exceeds node table",
      "provenance": null
    }
  ]
}
```

Rules:

- All fields are always present; unavailable optional values are `null`.
- `category` is one of `address`, `temporal`, `arithmetic`, `type`, `reflect`,
  or `config`.
- `code` is a stable numeric code from one catalog; `name` is its stable
  snake_case name. Codes are never reused.
- `path` uses Reflect's existing `~0`/`~1` pointer-path escaping.
- `provenance`, when present, is an array of ordered objects with `kind`
  (`alloc`, `free`, `scope`, `arena`, `epoch`, `copy`), `site_id`, and
  `detail`; it contains no addresses.
- `file`, `line`, `column`, and `function` come from static site metadata;
  symbolization of runtime frames, when enabled, lives in a separate
  informational field excluded from ordering and dedup.
- JSON output uses fixed key order, no insignificant whitespace switching,
  lowercase hex escapes, and a trailing newline. The implemented writer in
  `reflect.sanitize.core` emits this complete schema, including mode,
  thread_id, source site metadata, path, and provenance. Unavailable optional
  values render as `null`; report text is copied into owned storage.

### 9.5 Replay corpus

A fatal violation in `fuzz` mode or via the CLI writes:

- `input.bin`: exact input bytes;
- `report.json`: complete `reflectsan.report.v1` bytes;
- `meta.json`: schema, mode, options, input length, SHA-256, first error
  entry, tool version, ABI version, and replay command;
- `command.txt`: replay command line with the same options.

The implemented `write_replay_artifact` emits these four files deterministically
and is called by the fatal handler in `fuzz` mode before aborting. Files are
staged in a temporary sibling directory and published by rename only after all
four writes succeed; failures remove the staging directory and leave no partial
artifact directory.

The artifact directory name is derived from the replay hash over
length-prefixed schema, tool version, ABI version, mode, canonical options,
and input bytes, so identical violations deduplicate deterministically.
Corpus promotion is manual: reduced inputs and their expected first error are
checked into tests or the fuzz seed list only after review.

## 10. Implemented status

Implemented in `src/sanitize/core.cppm`, `src/sanitize/runtime.cppm`,
`src/sanitize/runtime_impl.cpp`, `src/sanitize/shadow.cppm`, and
`src/sanitize/sanitize.cppm` (modules `reflect.sanitize.core`,
`reflect.sanitize.runtime`, `reflect.sanitize.shadow`, and
`reflect.sanitize`):

- Range-based category catalog and frozen numeric code ranges, including
  reflect witness codes 1027+, address codes 2000-2007, temporal codes
  3000-3007, and config/runtime codes 6000-6012.
- `category`, `code`, `code_name`, `category_name`, `category_of`, and
  `diagnostic` with optional path and provenance plus owned report copies.
- `check_text_range`, `check_dom`, `check_tape`, `check_utf8`, `check_parser`,
  `check_ondemand_token_pointer`, `check_ondemand_token_index`,
  `check_ondemand_depth_walk`, `check_simd_block`, `check_stream_segment`,
  `check_stream_rebase`, `check_patch_path_token`, `check_patch_frame_next`,
  `check_patch_node`, `check_builder_mark`, `check_builder_mark_history`,
  `check_builder_node_index`, `check_builder_size`,
  `check_builder_pool_class`, and `check_escape_decode` with fixed
  first-failure order.
- `report_builder` with contiguous retained sequences, deduplication over
  limit/path/provenance, cap and duplicate accounting, and the complete
  `reflectsan.report.v1` writer including mode, thread_id, site metadata,
  path, provenance, allocation-free fixed-buffer rendering, and allocation-free
  streaming rendering used by the fatal path.
- Runtime modes, strict `key=value` option layers, CLI/environment/config
  precedence, `unsigned_overflow` validation, compiled/runtime mode
  compatibility, per-category policy with exit 2/3/abort, deterministic thread
  registry, site key/id helpers, known site metadata, hook entry points, and a
  module implementation unit emitting shared state and manifest definitions
  once.
- Deterministic fixed-capacity shadow, allocation, provenance, and quarantine
  slice: 8-byte granule shadow cells, live/freed/quarantined/recycled and
  stack scope/frame states, generation recycling, byte-and-entry FIFO
  quarantine, bounded provenance chains with unknown handling, arena
  identity/epoch checks, and fail-closed table overflow diagnostics.
- Deterministic replay artifacts: `sha256_hex`/`sha256_hasher`,
  `replay_sha256` over length-prefixed schema/tool/ABI/mode/options/input,
  and `write_replay_artifact` writing `input.bin`, `report.json`, `meta.json`,
  and `command.txt` under `<artifact_dir>/<sha256>/`; `fuzz` fatal handling
  writes the artifact before aborting. The artifact directory is excluded from
  the canonical option string so names and contents are directory-independent.
- Opt-in `REFLECTSAN_WITNESS` hooks at engine `builder::finish`,
  `builder::text_view`, `builder::make_array_since`, `builder::make_object_since`,
  `builder::push`, `builder::reserve`, builder size and text append sites,
  and pooled allocator size class selection, scanner
  `structural_index::build`, SIMD block classification, and string decode
  output, parser `run` completion, per-value boundaries, and escaped/raw string
  and key decode outputs, serializer document stringify, on-demand decoded
  string insertion, typed token read, token pointer and depth walk, stream
  segment/rebase checks, and patch pointer/frame/node checks, plus the
  standalone C ABI witness validator and hook entry points for those checks.
  Normal builds compile hooks out.
- Sorted static site manifest export (`site_descriptor`, `site_manifest()`,
  `site_manifest_valid()`, 25 sites) and the opt-in `tools/reflectsan` CLI with
  deterministic `inspect` schema validation/canonicalization (including stdin
  through `inspect -`), `replay` artifact validation, `manifest` output, witness
  `compile`/`run` wrappers with explicit `--dry-run`, and `help`. The tool
  builds only with `REFLECT_BUILD_TOOLS=ON`.
- Standalone C ABI runtime library `reflectsan_rt`
  (`runtime/reflectsan_rt.h`, `runtime/reflectsan_rt.cpp`): C linkage exports
  for ABI version 2, tool, report, and replay identifiers, mode
  names/parsing/compatibility, compiled defaults, strict `key=value` option
  defaults/parsing with fixed capacity structs, FNV-1a site key/id helpers,
  the sorted 25-site manifest with validation and lookup, and a caller-owned
  fixed-capacity shadow state with allocation, free/quarantine, scope/frame
  exit, access, generation, and provenance operations plus fixed diagnostic
  outputs. It also exposes fixed-capacity report state (32 retained entries)
  with dedup/cap/sequence accounting and `reflectsan.report.v1`
  fixed/streaming renderers, plus canonical replay options, replay command
  text, length-prefixed SHA-256, `reflectsan.replay.v1` metadata
  fixed/streaming renderers, deterministic replay artifact writing via fixed
  artifact and error structs, pure witness validators returning
  fixed diagnostics, and single-thread witness hook state/entry points that
  resolve site locations and record diagnostics through the fixed report
  state. The target builds only with
  `REFLECTSAN_ENABLE` or `REFLECTSAN_WITNESS`, uses C++17 without modules, and
  does not link `reflect`. A C11 test links only `reflectsan_rt`; parity tests
  compare site identities, manifest rows, compiled defaults, mode
  compatibility, parsed options, configuration errors, shadow state
  transitions, diagnostics, shadow cells, report state/rendering, replay
  metadata/hashes, replay artifact bytes, witness validator diagnostics, and
  witness hook state/report bytes with `reflect.sanitize.runtime`,
  `reflect.sanitize.core`, and `reflect.sanitize.shadow`.

Tests live in `tests/sanitize/test_sanitize.cpp`,
`tests/sanitize/test_report_limits.cpp`, `tests/sanitize/test_runtime.cpp`,
`tests/sanitize/test_shadow.cpp`, `tests/sanitize/test_witness.cpp`,
`tests/sanitize/reflectsan_rt_c_test.c`,
`tests/sanitize/reflectsan_rt_parity.cpp`, `tests/sanitize/artifact_probe.cpp`,
and the allocation/replay probes under `tests/sanitize`, plus the tool tests
under `tools/reflectsan`; they cover validators, ordering, ranges, schema bytes,
fixed/stream writer byte identity, metadata/provenance copies,
dedup/cap/sequence behavior, option parsing, mode compatibility, policy
precedence, site identities, manifest ordering, shadow/lifetime/quarantine/
provenance transitions, standalone C ABI use without the module, ABI/module
identity parity including shadow state, report state/rendering, replay
metadata and artifacts, and diagnostics, and hook fixtures with unchanged
outputs.

Implemented compiler pass prototype (optional, `REFLECTSAN_PLUGIN=clang`,
default `OFF`): `tools/reflectsan_plugin/reflectsan_pass.cpp` builds a Clang 23
new-pass-manager module plugin and `tools/reflectsan_plugin/runtime` provides
the fatal handler stub. The plugin emits a sorted
`reflectsan.manifest.v1` site/certificate table matching the existing
manifest fields, embeds the canonical JSON in an internal constant global
`__reflectsan_plugin_manifest` referenced from `llvm.used` so it survives
optimization and object emission, and can write the same bytes to a path
through `-mllvm -reflectsan-manifest=<path>` or
`REFLECTSAN_PLUGIN_MANIFEST=<path>`.
Checked sites call `__reflectsan_division_by_zero`,
`__reflectsan_division_overflow`, `__reflectsan_signed_overflow`, or
`__reflectsan_shift_exponent` with the `site_id`; the prototype runtime
writes deterministic
`{"schema":"reflectsan.plugin.report.v1","check_class":"...","site_id":N}` to
stderr and exits with code 2. Self-test `sanitize.plugin.check` runs only when
`REFLECTSAN_PLUGIN=clang` and `REFLECT_BUILD_TESTS=ON`; it verifies proof
statuses and rules for division, signed overflow, and shift exponent sites,
mismatched-width and mismatched-type load proofs stay checked, IR call counts,
byte-identical repeated IR and manifest output, no-debug location fallback,
runtime reports, deterministic checksums for normal and optimized builds,
optimized IR and object manifest retention, optimized runtime behavior, and
site-key recomputation. See section 8.1 for the exact prototype contract.

Remaining proposed: full Clang check inventory beyond scalar integer
arithmetic, signed shift-base checks, vector integer checks, automatic witness
hook insertion, DOM/tape C ABI witness spans, GCC 16 plugin, runtime report or
replay integration for pass-emitted sites, arithmetic `core::code` numeric
assignment, and the full benchmark matrix against ASan, UBSan, and ASan+UBSan.
No normal build target depends on ReflectSan instrumentation or changes
behavior.

Host feasibility check: `llvm-23-dev` from the configured apt.llvm.org
repository installs LLVM 23 headers at `/usr/include/llvm-23`, CMake package
configuration at `/usr/lib/llvm-23/lib/cmake/llvm`, and the new-pass-manager
plugin header at `llvm/Plugins/PassPlugin.h` (moved from
`llvm/Passes/PassPlugin.h` in LLVM 23). The plugin prototype builds as a
`MODULE` linked against the LLVM shared library and loads into `clang++-23`
with `-fpass-plugin=<path>`; `-fpass-plugin` also works at `-O0` because the
pass is registered as a pipeline-start extension. GCC 16 still has no
`plugin/include` or `gcc-plugin.h` headers, so GCC builds remain witness-only.

## 11. CLI and build modes

Implemented build options (separate build directory, never mixed with ASan or
UBSan in the same target):

| Option | Values | Effect |
| --- | --- | --- |
| `REFLECTSAN_ENABLE` | `OFF` (default), `ON` | Build `reflectsan_rt` and define runtime defaults for instrumented targets |
| `REFLECTSAN_MODE` | `fast`, `full`, `fuzz`, `ci` (default `full`) | Selects compiled default mode and validates runtime mode compatibility |
| `REFLECTSAN_WITNESS` | `OFF` (default), `ON` | Adds Reflect-aware witness calls and builds `reflectsan_rt` |
| `REFLECTSAN_QUARANTINE_BYTES` | size, default `1048576` | Compiled default FIFO quarantine capacity |
| `REFLECTSAN_REPORT_LIMIT` | count, default `256` | Compiled default deterministic report entry cap |
| `REFLECTSAN_PLUGIN` | `OFF` (default), `clang` | Build the optional Clang 23 pass plugin prototype (`reflectsan_plugin`) and its prototype runtime (`reflectsan_plugin_rt`) |

`REFLECTSAN_PLUGIN=clang` requires LLVM 23 development headers and
`clang++-23`; CMake locates LLVM through `find_package(LLVM 23 CONFIG REQUIRED)`
and fails with a clear message if the compiler is missing. It does not enable
witness hooks or change the `reflect` target. Build and test from a separate
build directory:

```sh
cmake -S . -B build/reflectsan-plugin -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-23 \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=ON \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_BUILD_TOOLS=OFF -DREFLECTSAN_PLUGIN=clang
cmake --build build/reflectsan-plugin --target reflectsan_plugin reflectsan_plugin_rt
ctest --test-dir build/reflectsan-plugin -R sanitize.plugin.check --output-on-failure
```

A translation unit is compiled with
`-fpass-plugin=<build>/tools/reflectsan_plugin/libreflectsan_plugin.so` (the
pass is added at the pipeline start extension point), and linked against the
prototype runtime library; the runtime is built without the plugin. The
prototype only instruments scalar integer arithmetic checks with
fatal handlers and a deterministic site manifest; it does not replace ASan or
UBSan and is not enabled by any default target. `reflectsan compile` still
does not inject plugin flags.

`reflectsan inspect`, `replay`, `manifest`, `compile`, `run`, and `help`
subcommands are implemented in `tools/reflectsan` and build with
`REFLECT_BUILD_TOOLS=ON` (default `OFF`):

- `reflectsan compile [--mode <mode>] [--dry-run] -- <compiler command>`:
  injects the witness compile definitions (`REFLECTSAN_ENABLED`,
  `REFLECTSAN_WITNESS`, `REFLECTSAN_DEFAULT_MODE`) and runs the compiler;
  `--dry-run` prints the exact shell-quoted command without executing it.
  `reflectsan compile` does not inject plugin flags yet; the Clang pass plugin
  is built separately with `REFLECTSAN_PLUGIN=clang` and loaded with
  `-fpass-plugin`. Flags are never hidden from build logs.
- `reflectsan run [--mode <mode>] [--options <key=value>] [--dry-run] -- <binary> [args...]`:
  validates runtime options, sets `REFLECTSAN_OPTIONS` for the child, and
  returns the child exit code (128 plus signal for a terminated child);
  `--dry-run` prints the environment prefix and shell-quoted command.
- `reflectsan inspect <report.json>` (or `-` for stdin): validates schema and
  re-prints entries in canonical order.
- `reflectsan replay --mode <mode> --options <canonical-options> --input <input.bin> --report <report.json>`:
  validates the recorded mode and options, then canonicalizes the recorded
  report through the inspector.
- `reflectsan manifest`: prints the sorted static site and proof table for a
  build.
- `reflectsan help`: prints the usage line and exits zero.

Compiler constraints:

- Clang 23: build the plugin out of tree against LLVM 23 headers; apply
  `-fpass-plugin=<path>` to every C++ module interface unit, implementation
  unit, test, and example TU in the sanitizer build. The runtime is built
  with the plugin disabled. Clang rejects intrinsic-typed inline helpers in
  module interface units, so pass-emitted helpers must be ordinary runtime
  calls or target-attributed out-of-line functions, not inline intrinsics in
  exported interfaces.
- GCC 16: the GCC 16 snapshot can ICE on `scanner.cppm` without
  `-fno-builtin-memcpy`; sanitizer build documentation keeps that workaround
  separate from ReflectSan flags and does not change normal build files. The
  GCC plugin is optional; until it exists, GCC ReflectSan builds provide
  witness checks and runtime APIs only.
- Host feasibility check: LLVM 23 development headers are installable from
  the configured apt.llvm.org repository (`llvm-23-dev`); the prototype pass
  builds against `/usr/lib/llvm-23/lib/cmake/llvm` and `llvm/Plugins/PassPlugin.h`.
  GCC 16 still has no plugin headers (`plugin/include` or `gcc-plugin.h`), so
  GCC builds remain witness-only. The full check inventory and automatic hook
  insertion remain proposed; the prototype slice is documented in section 8.1.
- AVX2 and target attributes: checks around vector accesses cover the whole
  vector byte range or are split per element, and checks must not force
  scalarization or change codegen output. Runtime code is compiled for the
  baseline ISA and contains no AVX2 intrinsics. Per-ISA SIMD partitions keep
  their existing target attributes; the pass must preserve function
  attributes and must not add calls inside vector-typed helper boundaries
  that break target feature rules. Reflect San builds must produce identical
  Reflect outputs and checksums to normal builds.
- C++26 modules: all module TUs in a sanitizer build share one option set
  and one BMI set. Conditional witness imports, if used, are selected by one
  build-wide definition applied uniformly; there is no per-TU mix of module
  interfaces. Pass instrumentation must handle linkonce_odr and inline
  functions deterministically using the site tuple rules in section 4.2.

## 12. Reflect-aware hooks

Implemented hook placement keeps normal builds untouched:

- Engine: call `check_dom`-equivalent witness validation after parser/builder
  finish in sanitizer builds and before serializer traversal in `full`.
- Scanner/on-demand: check token table invariants after structural index
  construction and at decoded-cache insertion; on each tape-based view that
  exposes token pointers, verify the pointer offset lies in the token array.
- Parser: check `pos_`, `source_base_ + offset`, pending member indexes, and
  depth around value/member completion.
- Stream, patch, builder: check framing offsets, frame `next` bounds, copy
  conversion indexes, and cross-call LIFO mark monotonicity at operation
  boundaries.

Hook calls are deterministic library calls with fixed argument order. They
report through the same runtime and JSON schema; they never alter returned
values or error objects when the witness holds. Implemented hooks cover
engine builder finish/text views and element/member marks with per-table
cross-call LIFO mark history, scanner tape build
and SIMD block classification, parser completion and value boundaries,
serializer document stringify, on-demand decoded string insertion, typed token
read, token pointer and depth walk, stream segment/rebase checks, and patch
pointer/frame/node checks. The scanner has no separate row-level helper; the
64-byte block classifier is the SIMD boundary. Hook site constants use
repository-relative source paths and 1-based source lines;
site location lookup attaches file, line, column, and function to report
entries. Witness hooks are not gated by mode: `REFLECTSAN_WITNESS=ON`
compiles the same documented hook set for every `REFLECTSAN_MODE` value, and
every hook entry point increments `checks_checked` and reports through
`active_runtime()` without inspecting `options.selected_mode`. For the current
witness surface, `fast` differs from `full` only in option compatibility
(`unsigned_overflow=true` is rejected), the default `quarantine_bytes` of 0
(versus the compiled default, normally 1048576), compiled/runtime mode
constraints (`fast` builds accept only `fast` runtime options), and the mode
name recorded in reports.

## 13. CI matrix and ground truth

The required job set is unchanged; the sanitize matrix job keeps ASan+UBSan as
ground truth and also configures and runs a Release ReflectSan witness build
for both compilers:

| Job | Status | Purpose |
| --- | --- | --- |
| GCC 16 and Clang 23 Debug/Release tests | required | normal behavior, style, architecture, conformance |
| GCC 16 and Clang 23 ASan+UBSan selected tests | required | independent ASan+UBSan ground truth; also runs ReflectSan witness tests under `budget_reflectsan` |
| Four Clang libFuzzer targets with ASan+UBSan | required on labels/manual | corpus and crash evidence |
| Clang 23 and GCC 16 sanitizer stress loops | required manual workflow | long-running ASan+UBSan ground truth |

The sanitize matrix job builds the witness configuration with
`REFLECTSAN_ENABLE=ON`, `REFLECTSAN_WITNESS=ON`, and `REFLECTSAN_MODE=full` for
each compiler, then runs the selected suite plus the sanitize suite under
`budget_reflectsan`; this adds no job keys to the fail-closed gate contract and
never replaces the ASan+UBSan run.

Implemented opt-in workflow additions, separate from the required rows above:

- `.github/workflows/reflectsan.yml` runs Clang 23 `full` and `fuzz` jobs on
  selected and full test suites with report JSON and replay artifact uploads,
  plus a GCC 16 witness-only build with `reflect.sanitize` tests, triggered by
  the `needs reflectsan` pull request label or manual dispatch
  (`suite=full|selected`). The label selects the sanitize suite and a positive
  `budget_reflectsan` with a targeted build even for documentation-only pull
  requests; pull requests without it keep their normal docs-only plan.

Still proposed, all optional and separate from the rows above:

- Clang 23 ReflectSan `fast` job for benchmark and overhead measurement.
- GCC plugin job only if the plugin is built in CI and marked non-blocking
  until proven stable.
- A differential fixture job that runs injected defect fixtures under
  ASan+UBSan and ReflectSan and records which tool reports each class. A
  class supported by both must be reported by both; Reflect-only fixtures
  must be documented and stable across repeated runs.

Optional local workflow-equivalent command examples:

```sh
# GCC 16 witness build and sanitize tests
cmake -S . -B build/reflectsan-gcc -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=ON \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_BUILD_TOOLS=ON -DREFLECTSAN_ENABLE=ON -DREFLECTSAN_WITNESS=ON \
  -DREFLECTSAN_MODE=full
cmake --build build/reflectsan-gcc --target reflect_tests reflectsan --parallel 2
ctest --test-dir build/reflectsan-gcc -L sanitize --output-on-failure

# Clang 23 witness build and sanitize tests (same options, clang++-23, no
# -fno-builtin-memcpy workaround)
cmake -S . -B build/reflectsan-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-23 \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON -DREFLECT_BUILD_TESTS=ON \
  -DREFLECT_BUILD_EXAMPLES=OFF -DREFLECT_BUILD_BENCHMARKS=OFF \
  -DREFLECT_BUILD_TOOLS=ON -DREFLECTSAN_ENABLE=ON -DREFLECTSAN_WITNESS=ON \
  -DREFLECTSAN_MODE=full
cmake --build build/reflectsan-clang --target reflect_tests reflectsan --parallel 2
ctest --test-dir build/reflectsan-clang -L sanitize --output-on-failure

# Optional stress loop (bounded manual run)
ctest --test-dir build/reflectsan-clang -L sanitize \
  --repeat until-fail:100 --output-on-failure
```

Fuzz integration prototype: configure a separate Clang 23 build with
`-DREFLECT_BUILD_FUZZERS=ON -DREFLECTSAN_ENABLE=ON -DREFLECTSAN_WITNESS=ON
-DREFLECTSAN_MODE=fuzz`, then run single inputs with
`REFLECTSAN_OPTIONS=mode=fuzz,artifact_dir=<dir>` and upload the deterministic
`<artifact_dir>/<sha256>/` replay directory on failure. The existing ASan+UBSan
fuzz workflow stays required and unchanged.

CI never treats ReflectSan success as a substitute for ASan+UBSan success,
and CI never removes or weakens the existing sanitizer, fuzz, or stress
jobs.

## 14. Performance measurement methodology and acceptance criteria

The committed protocol is in
[reflectsan-benchmark.md](reflectsan-benchmark.md). Summary:

Methodology (committed before any speed claim):

- Same host, toolchain, dependency pins, optimization flags, and build type
  for compared configurations; separate build directories. Sanitizer builds
  use a fixed optimization preset documented with the results (for example
  `-O2 -g -fno-omit-frame-pointer`), while normal release numbers are kept
  separately and never mixed.
- Compare: normal, ASan only, UBSan only, ASan+UBSan, ReflectSan `fast`, and
  ReflectSan `full`.
- Use existing benchmark drivers (`bench_parse`, `bench_typed`,
  `bench_ondemand`, `bench_workloads`, `bench_clean`, and the fair
  comparison harness) with fixed payloads; run with fixed `REFLECT_ISA`
  where applicable using accepted lowercase names (`swar`, `sse2`, `sse42`
  or `sse4.2`, `avx2`). The parser is case-sensitive and silently falls back
  to the best available ISA for malformed or unsupported values; AVX-512
  stays developer-only and is not auto-dispatched.
- For each workload and configuration: warm up, run at least 10 measured
  iterations, report median, minimum, maximum, and relative ratio. Keep raw
  logs and a checksum of every produced output; reject a run if normal and
  sanitized output checksums differ.
- Measure compile time and binary size on clean builds in three runs, report
  median wall time and size, and note the host CPU and compiler versions.
- Benchmark scripts must be serialized with the repository lock convention
  when run on shared hosts and must not use timing as a test assertion.

Honest acceptance criteria:

1. Correctness gate: zero false positives on the full Reflect test suite and
   fuzzer seed corpora under the supported compiler configurations; all
   intentionally injected fixtures for implemented check classes are
   detected with the expected code and deterministic first error; repeated
   runs produce byte-identical reports and replay artifact names.
2. Determinism gate: same input, binary, and options produce identical check
   sites, proof certificates, error order, and report JSON across repeated
   runs, regardless of working directory or environment except explicit
   options.
3. Ground-truth gate: existing GCC 16 and Clang 23 ASan+UBSan jobs, fuzz
   targets, and stress workflows stay green and required.
4. Performance gate: the target is for `fast` mode to be faster than
   ASan+UBSan combined, measured as median wall time on the documented JSON
   parse/on-demand/clean/typed workloads. No speedup is claimed until the
   protocol is run and results are committed with checksums. Every result,
   including slower workloads and `full` mode regressions, is published;
   `full` may be slower than ASan+UBSan and that trade-off is documented
   rather than hidden.
5. Compatibility gate: normal (non-sanitizer) tests, lint, architecture,
   and conformance checks remain green and normal build outputs remain
   byte-for-byte identical to the baseline checksums.

Provisional performance thresholds, to be revisited after the first
measurement milestone: require `fast` median not slower than ASan+UBSan on
each workload in the primary set, and target a geometric mean improvement of
at least 1.10x where fusion and elision are active. `full` has no speed
target; its acceptance is correctness and bounded, reported overhead.

## 15. Staged milestones

Status: Phase 0 is complete. Phase 1 has an opt-in Clang 23 pass prototype
slice for scalar integer division/remainder, signed overflow, and shift
exponent checks with deterministic proof rules, site manifest, and
self-tests; the full check inventory remains open.
Phase 2's opt-in witness hooks, replay artifacts, and CLI (`inspect`, `replay`,
`compile`, `run`, `manifest`, `help`), the sanitize matrix witness run, and part
of Phase 4 (witness-overhead measurements and the benchmark protocol) are
implemented as opt-in slices; the full Phase 1 check inventory and automatic
hook insertion, Phase 3 plugin/fuzz integration (including the GCC plugin), and
the full Phase 4 ASan/UBSan comparison matrix remain open.

Phase 0 (this change): design specification, threat model, deterministic
guarantee contract, prototype witness validators, deterministic report
writer, unit tests, and documentation index updates. Exit: style,
conformance, GCC 16, and Clang 23 builds pass; prototype tests pass.

Phase 1: Clang 23 pass MVP for fused address, lifetime, and arithmetic checks
with site metadata and proof rules; runtime shadow/ownership/core report;
fixture suite covering each implemented class; `fast` and `full` modes.
Exit: full Reflect test suite passes under ReflectSan with no false
positives; fixtures report exact codes and deterministic reports; standard
ASan+UBSan CI remains green.

Phase 2: Reflect-aware hooks for engine, scanner, on-demand, parser, stream,
patch, and builder; JSON report integration; replay corpus; witness
regression tests. Exit: Reflect fixture violations detected with arena/tape
witness fields; outputs and checksums unchanged on valid inputs.

Phase 3: GCC 16 plugin evaluation and optional implementation; portability
checks for ARM64 NEON and non-AVX2 hosts; fuzz workflow integration with
`fuzz` mode and artifact upload. Exit: documented supported compiler and
platform matrix; fuzz corpus runs clean under both ReflectSan and ASan+UBSan.

Phase 4: Benchmarks against ASan, UBSan, and ASan+UBSan with checksums;
optional CI jobs; publish honest results and decide whether ReflectSan jobs
become recommended or default for specific labels. Exit: results and
methodology committed, no unmeasured claims, standard sanitizer jobs still
required.

## 16. Risks and mitigations

- Compiler pass maintenance: LLVM and GCC internal APIs change frequently.
  Mitigation: keep the pass isolated, pin toolchain versions, keep all
  non-pass functionality usable as witness checks, and treat plugin support
  as optional per compiler.
- C++26 modules and BMI interactions: conditional imports, inline function
  bodies, and module interface units can cause mismatch or excessive
  duplication. Mitigation: uniform build-wide options, separate build trees,
  deterministic site tuples, and tests that build every module TU with the
  same configuration.
- False positives from conservative analysis or external code: unknown
  provenance and unsupported proof cases keep checks or skip only the
  provenance class; external boundaries are explicitly classified; a broad
  test suite and fuzzer corpus gate acceptance.
- Performance overhead and code size: shadow lookups and witness calls can
  cost throughput. Mitigation: single metadata lookup, cold handlers,
  proof-based elision, fixed 8:1 shadow, optional `fast` mode, and measured
  results before claims.
- ABI and behavior drift: sanitizer builds must not change normal outputs.
  Mitigation: witness hooks return nothing on success, checksums are
  compared, and normal builds do not link the runtime.
- Determinism leaks from addresses, threads, or symbolization: reports
  exclude addresses and ordering uses explicit sequence keys. Mitigation:
  byte-identity tests and review of every field added to the schema.
- GCC plugin and development header availability in CI: mitigation: witness
  mode works with plain GCC 16, plugin jobs stay optional, and standard
  GCC ASan+UBSan remains required.
- Maintenance burden of a new sanitizer: mitigation: phased delivery,
  narrow first check set, reuse of existing fuzz/stress/benchmark
  infrastructure, and no removal of standard sanitizer evidence.

## 17. Open questions

- Should leak detection be added as a deterministic allocation summary, or
  remain delegated to LSan and standard ASan jobs?
- How should multi-threaded report ordering be defined if Reflect gains
  concurrent document access in the future, beyond the deterministic
  `(thread_id, sequence)` merge?
- How much pointer provenance should be supported for pointers that cross
  third-party libraries or are stored in opaque byte buffers, and should
  unknown provenance be counted/reported separately?
- Should GCC plugin support be a release requirement or remain best-effort
  with witness-only GCC builds as the supported fallback?
- What is the exact supported platform matrix for ARM64 and non-AVX2 hosts,
  and does the pass need target-specific shadow alignment there?
- Should unsigned overflow remain opt-in in all modes, given that C++ defines
  unsigned wraparound, and what is the report category for it?
- How should site ids remain stable across compiler upgrades and LTO, and
  should an explicit site manifest be versioned alongside the report schema?
- Given that `fast` currently runs the same witness hook set as `full`, what
  is the acceptable witness-call overhead budget, and should a future
  mode-specific hook subset be introduced?
- How should the report schema evolve when new check classes or provenance
  fields are added without breaking replay tooling?

## 18. Related files

- `src/engine/engine.cppm`: flat document node, slice, member, builder, and
  error model invariants.
- `src/formats/json/scanner.cppm`: structural tape tokens and scan errors.
- `src/formats/json/ondemand.cppm`: token-pointer views, decoded cache,
  current-depth walk, and boundary checks.
- `src/formats/json/parser.cppm`: source offsets, pending member indexes,
  depth, and builder integration.
- `src/formats/json/patch.cppm`: pointer paths and frame traversal.
- `src/formats/json/stream.cppm`: framing and rebased document offsets.
- `src/sanitize/core.cppm`: std-only implemented prototype validators,
  diagnostic code catalog, and deterministic JSON report writer.
- `src/sanitize/runtime.cppm`, `src/sanitize/runtime_impl.cpp`: runtime options,
  mode/policy state, site manifest, replay artifacts, and witness hook entry
  points.
- `src/sanitize/shadow.cppm`: deterministic shadow, allocation, provenance,
  and quarantine state machine.
- `src/sanitize/sanitize.cppm`: engine-kind `check_dom` wrapper and re-export
  layer over `reflect.sanitize.core`.
- `runtime/reflectsan_rt.h`, `runtime/reflectsan_rt.cpp`: standalone C ABI
  runtime library.
- `tests/sanitize/test_sanitize.cpp`: prototype tests.
- `tools/reflectsan/reflectsan.cppm`: `inspect`, `replay`, `manifest`,
  `compile`, `run`, and `help` CLI implementation.
- `tools/reflectsan_plugin/reflectsan_pass.cpp`: optional Clang 23
  new-pass-manager prototype for scalar integer division/remainder, signed
  overflow, and shift exponent checks, deterministic proof rules, site
  certificates, and manifest embedding.
- `tools/reflectsan_plugin/runtime/reflectsan_plugin_rt.cpp`: fatal prototype
  handlers for pass-emitted sites.
- `tools/reflectsan_plugin/tests/check_plugin.py`: optional plugin self-test
  (proof statuses, IR, determinism, runtime reports, site hashes).
- `scripts/ci/style_check.py`, `scripts/ci/conformance_check.py`: repository
  style and conformance gates.
- `.github/workflows/ci.yml`, `.github/workflows/fuzz.yml`,
  `.github/workflows/stress.yml`: current sanitizer, fuzz, and stress ground
  truth, including the sanitize matrix ReflectSan witness run.
- `.github/workflows/reflectsan.yml`: opt-in ReflectSan full/fuzz/witness jobs.
- `docs/design/reflectsan-benchmark.md`: committed benchmark protocol and
  witness-only overhead measurements.
