# `reflect.json.parser` API reference

Module: `reflect.json.parser` (`import reflect.json.parser;`). Namespace:
`reflect::json::parser`. Experimental project API.

The parser materializes a validated JSON input into an owning
`reflect::engine::document`.

## Functions

```cpp
class workspace;  // move-only reusable parse scratch buffers

engine::result<engine::document> parse(
    std::string_view input,
    const engine::format::parse_options& options);
engine::result<engine::document> parse(
    std::string_view input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<engine::document> parse(std::string_view input);

engine::result<engine::document> parse_borrowed(
    std::string_view input,
    const engine::format::parse_options& options);
engine::result<engine::document> parse_borrowed(
    std::string_view input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<engine::document> parse_borrowed(std::string_view input);

engine::result<void> parse_into(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options);
engine::result<void> parse_into(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<void> parse_into(engine::document& out,
                                std::string_view input);

engine::result<void> parse_into_borrowed(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options);
engine::result<void> parse_into_borrowed(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<void> parse_into_borrowed(engine::document& out,
                                         std::string_view input);

engine::result<engine::document> parse_padded(
    std::string_view padded_input,
    const engine::format::parse_options& options);
engine::result<engine::document> parse_padded(
    std::string_view padded_input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<engine::document> parse_padded(std::string_view padded_input);

engine::result<engine::document> parse_borrowed_padded(
    std::string_view padded_input,
    const engine::format::parse_options& options);
engine::result<engine::document> parse_borrowed_padded(
    std::string_view padded_input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<engine::document> parse_borrowed_padded(
    std::string_view padded_input);

engine::result<void> parse_into_padded(
    engine::document& out, std::string_view padded_input,
    const engine::format::parse_options& options);
engine::result<void> parse_into_padded(
    engine::document& out, std::string_view padded_input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<void> parse_into_padded(engine::document& out,
                                       std::string_view padded_input);

engine::result<void> parse_into_borrowed_padded(
    engine::document& out, std::string_view padded_input,
    const engine::format::parse_options& options);
engine::result<void> parse_into_borrowed_padded(
    engine::document& out, std::string_view padded_input,
    const engine::format::parse_options& options, workspace& ws);
engine::result<void> parse_into_borrowed_padded(
    engine::document& out, std::string_view padded_input);
```

`parse(input)` uses default `parse_options`. The options overload applies all
options directly; the one-argument overload forwards a default options object.
The `workspace&` overloads reuse the workspace's pending-member, element,
key-decode, and string-decode capacities across calls; `workspace::reset()`
clears sizes without releasing capacity. A `workspace` is move-only and must
not be used by concurrent parses.

`parse_borrowed` builds the same document as `parse` but resolves unescaped
string bodies, object keys, and raw floating-point tokens directly against
`input` instead of copying them into the document text arena. Escaped and
decoded text still uses document-owned storage. The caller must keep `input`
alive and unmodified until the returned document is destroyed; modifying or
destroying it earlier invalidates borrowed values and views. Inputs of 2 GiB
or more fall back to owned copying with identical results.

`parse_into(out, input)` moves from `out` before parsing, reuses its existing
node, element, member, and text capacity when no live handle or view retains
the previous contents, and on success stores the new document in `out`. On
failure `out` is reset to a valid empty document (`node_count() == 0`,
`empty() == true`) and the exact parse error is returned. `parse_into_borrowed`
combines slot reuse with the borrowed lifetime contract. Reusing the slot
invalidates all `engine::value` handles, iteration views, and string/key views
that referred to the previous contents of `out`; those handles remain safe to
inspect as invalidated handles while they exist, and handles obtained after the
call refer to the new document. `input` must not reference storage owned by
`out`; copy such views before reusing their slot.

The `*_padded` entry points have an exact buffer precondition: for every input
size, including zero, the caller must provide at least `64` readable bytes
starting at `padded_input.data() + padded_input.size()`. Those 64 bytes may
contain any byte values and are not part of the document; padded tail loads
read them and mask every padding bit out of tokens, validation, diagnostics,
and offsets. With the precondition satisfied, each padded entry point returns
exactly the same document or error as its non-padded counterpart on the same
logical `padded_input` bytes, including error offset, code, message, line,
column, and path. `parse_padded` produces an owning document;
`parse_borrowed_padded` follows the borrowed lifetime contract above;
`parse_into_padded` and `parse_into_borrowed_padded` follow the slot-reuse and
failure-reset behavior above. The non-padded entry points never read past
`input.size()` and require no padding.

## Behavior contract

- Strict RFC 8259 syntax, escapes, surrogate pairs, raw UTF-8 validation,
  duplicate policies, trailing data, and depth limits as defined by
  `reflect::engine::format::parse_options` (see
  [core/format.md](../core/format.md)).
- `max_depth` is clamped to `hard_max_depth` (`4096`) and additionally capped
  at `1024` container levels by the recursive DOM parser. Examples:
  - `max_depth = 0`: any root container fails with `max_depth`; a scalar root
    is accepted.
  - `max_depth = 1`: one top-level container is allowed; nested containers
    fail.
  - `max_depth = 4096`: up to 1024 nested containers are accepted; the 1025th
    fails with `max_depth`.
- `validate_utf8 = false` skips raw non-ASCII UTF-8 validation only; escapes
  and `\u` surrogate rules remain strict.
- `duplicates`:
  - `last_wins` (default) keeps the last value at the key's first position.
  - `first_wins` keeps the first value and ignores later duplicates.
  - `reject` fails with `duplicate_key` and message `duplicate object key` at
    the duplicate key.
  Duplicate detection uses decoded keys, so escaped spellings of the same key
  are duplicates.
- `allow_trailing = false` rejects bytes after the first complete value with
  `trailing_data` and message `unexpected trailing data`. With
  `allow_trailing = true`, trailing bytes after the first value are ignored
  and not validated.
- Numbers:
  - Integer lexemes within `int64_t` store as `kind::integer`; integer
    lexemes outside `int64_t` store as finite `double` (`kind::floating`).
    `-0` is stored as integer 0; `-0.0` stores as a floating negative zero.
  - Floating conversion must be finite; overflow/non-finite values fail with
    `number_out_of_range` and message `number out of range`.
  - Nonzero decimal lexemes that underflow to zero are rejected with
    `number_out_of_range`; this applies to the DOM parser and typed DOM paths.
  - String and key bytes are decoded into document-owned storage; strings with
    escapes or non-ASCII bytes are copied, and plain ASCII string segments may
    be shared into the document's bound source arena. All returned views are
    owned by the returned document.
- User-supplied keys and string values are decoded; `\/` becomes `/`; escaped
  keys are compared by decoded bytes for duplicates.
- Input larger than `std::uint32_t` offsets returns `error_code::custom`,
  message `"input too large"`.

## Errors and diagnostics

- All syntax/option/number failures return `engine::error` with a byte
  `offset`, `error_code`, `message`, and 1-based `line`/`column` filled by
  `locate_error`.
- Representative codes/messages:
  - Empty input: `unexpected_eof`, `unexpected end of input` at offset 0.
  - Short/invalid literal: `invalid_literal`, `invalid literal`.
  - Bad escape/UTF-8: `invalid_escape` / `invalid_utf8`, with exact messages
    such as `invalid escape sequence` and `invalid UTF-8`.
  - Invalid number syntax: `invalid_number` (`leading zero in number`,
    `expected digit in fraction`, `expected digit in exponent`, etc.).
  - Trailing content: `trailing_data`, `unexpected trailing data`.
  - Unknown/structural errors: `syntax` (for example `expected ':' after
    object key`, `expected ',' or ']'`, `expected value`, trailing comma).
- Internal fast-parser attempts abandon partial work on any failure and fall
  back to the full parser so diagnostics and error precedence are canonical.

## Ownership, lifetime, and thread safety

- The returned `engine::document` owns all node/element/member/text storage and
  is move-only (borrowed parses share caller text ranges under the lifetime
  contract above). `engine::value` views keep referring to that document and
  follow its storage across document moves. Move assignment and
  `parse_into`/`parse_into_borrowed` slot reuse invalidate views of overwritten
  storage as documented in [core/engine.md](../core/engine.md). Invalidated
  views remain safe to inspect while they exist, including after the owning
  document is destroyed, but raw key and string slices into a `parse_borrowed`
  input remain valid only while the caller-provided input buffer is alive.
- `parse` without a workspace uses only local state and a local
  `engine::builder`; concurrent calls are safe. The padded entry points only
  add the caller-buffer readability precondition above; they do not change
  thread-safety or lifetime rules. Calls sharing a `workspace` are
  not synchronized and require external synchronization. The returned document
  is immutable and safe for concurrent read-only access.
- Allocation failures can propagate as `std::bad_alloc`; malformed input does
  not throw.
