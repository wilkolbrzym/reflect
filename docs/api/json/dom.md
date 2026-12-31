# `reflect.json.dom` API reference

Module: `reflect.json.dom` (`import reflect.json.dom;` or via `reflect.json` /
`reflect`). Namespace: `reflect::json::dom`. Experimental project API.

This module provides simdjson-style padded input types and a stateful DOM
parser facade over the existing DOM parser, stream framing, and validation
modules. It adds no parsing rules of its own: syntax, document layout, error
codes, diagnostics, and options are exactly those of `reflect.json.parser`,
`reflect.json.stream`, and `reflect.json.validate`.

## Padded input types

```cpp
inline constexpr std::size_t padded_bytes = 64;

class padded_string {
 public:
  static constexpr std::size_t padding_bytes = padded_bytes;

  padded_string() noexcept;
  explicit padded_string(std::string_view bytes);
  padded_string(padded_string&&) noexcept;
  padded_string& operator=(padded_string&&) noexcept;
  static padded_string copy(std::string_view bytes);
  static padded_string take(std::string bytes);

  void assign(std::string_view bytes);
  void reserve(std::size_t bytes);
  void clear() noexcept;

  const char* data() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  std::size_t capacity() const noexcept;
  const char* padding() const noexcept;
  std::string_view view() const noexcept;
};

class padded_string_view {
 public:
  static constexpr std::size_t padding_bytes = padded_bytes;

  padded_string_view() noexcept;
  padded_string_view(const padded_string& input) noexcept;
  static padded_string_view borrow(const char* padded_data,
                                   std::size_t size) noexcept;

  const char* data() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  const char* padding() const noexcept;
  std::string_view view() const noexcept;
};
```

The aliases `reflect::json::padded_string` and
`reflect::json::padded_string_view` are also exported.

### Safety contract

- `padded_string` owns its bytes and guarantees that
  `data()[size() .. size() + padding_bytes - 1]` are readable and zero. The
  logical content is exactly `size()` bytes; the padding is not part of
  `view()`. A default-constructed or cleared `padded_string` has size 0 and
  still exposes 64 readable zero padding bytes from a static zero buffer.
- `padded_string::copy` and the non-empty `std::string_view` constructor
  allocate one buffer for content plus padding. An empty `std::string_view`
  performs no allocation and uses the static zero padding.
- `padded_string::take(std::string)` takes ownership of the string's buffer
  when its capacity already holds `size() + padding_bytes`, appending zero
  padding in place; otherwise it copies into a freshly padded allocation.
- `assign` replaces the content, reuses the existing allocation when the
  padded capacity is large enough, and zero-fills the trailing padding.
  Self-aliased views into the same buffer are staged through a temporary.
  Sizes above `max_size() - padding_bytes` throw `std::length_error` before
  any mutation. If an allocation fails, including while staging a self-aliased
  view, the previous `size()`, content, and zero padding are left unchanged
  (strong exception guarantee).
- `reserve(bytes)` ensures a later `assign()` of at most `bytes` bytes does
  not reallocate. `capacity()` reports the logical padded capacity excluding
  the 64 padding bytes. `clear()` keeps the allocation and restores zero
  padding.
- `padded_string` is move-only. Move construction and move assignment transfer
  the buffer and leave the source with size 0 and readable zero padding.
- `padded_string_view` is a borrowed pointer and size with no ownership.
  Constructing it from a live `padded_string` is safe for the lifetime of that
  buffer; constructing from a temporary `padded_string` is rejected at compile
  time. For `borrow(data, size)` the caller guarantees that at least
  `padding_bytes` (64) readable bytes follow the logical content:
  `data[size .. size + padding_bytes - 1]`. A plain `std::string_view` does not
  in general provide that guarantee. Passing a null pointer yields an empty
  view regardless of `size`.
- Padding bytes of a borrowed view are only guaranteed readable, not
  zero-valued. Padded consumers may load full 64-byte windows over the logical
  end and mask out every bit at or beyond `size()`; padding bytes never
  participate in parsing, validation, diagnostics, token bounds, or offsets.
  The built-in padded types always provide zero padding.
- Allocation and overflow failures from `padded_string` constructors,
  `copy`, `take`, `assign`, and `reserve` may propagate `std::bad_alloc` or
  `std::length_error`; a throwing `assign` leaves the previous value intact as
  described above. Input bytes are never inspected or validated by these
  types.

## Stateful parser facade

```cpp
class parser {
 public:
  using parse_options = reflect::engine::format::parse_options;
  using document = reflect::engine::document;

  parser() noexcept;
  explicit parser(const parse_options& options) noexcept;
  parser(parser&&) noexcept;
  parser& operator=(parser&&) noexcept;

  const parse_options& options() const noexcept;
  void set_options(const parse_options& options) noexcept;

  engine::result<document> parse(std::string_view input) const;
  engine::result<document> parse(std::string_view input,
                                 const parse_options& options) const;
  engine::result<document> parse(const padded_string& input) const;
  engine::result<document> parse(padded_string_view input) const;
  engine::result<document> parse(const padded_string& input,
                                 const parse_options& options) const;
  engine::result<document> parse(padded_string_view input,
                                 const parse_options& options) const;

  engine::result<document> parse_borrowed(padded_string_view input) const;
  engine::result<document> parse_borrowed(
      padded_string_view input, const parse_options& options) const;

  engine::result<void> parse_into(document& out,
                                  std::string_view input) const;
  engine::result<void> parse_into(document& out, std::string_view input,
                                  const parse_options& options) const;
  engine::result<void> parse_into(document& out,
                                  const padded_string& input) const;
  engine::result<void> parse_into(document& out,
                                  padded_string_view input) const;
  engine::result<void> parse_into(document& out, const padded_string& input,
                                  const parse_options& options) const;
  engine::result<void> parse_into(document& out, padded_string_view input,
                                  const parse_options& options) const;
  engine::result<void> parse_into_borrowed(document& out,
                                           padded_string_view input) const;
  engine::result<void> parse_into_borrowed(
      document& out, padded_string_view input,
      const parse_options& options) const;

  engine::result<void> validate(std::string_view input) const;
  engine::result<void> validate(std::string_view input,
                                const parse_options& options) const;
  engine::result<void> validate(const padded_string& input) const;
  engine::result<void> validate(padded_string_view input) const;
  engine::result<void> validate(const padded_string& input,
                                const parse_options& options) const;
  engine::result<void> validate(padded_string_view input,
                                const parse_options& options) const;
  bool is_valid(std::string_view input) const;
  bool is_valid(std::string_view input,
                const parse_options& options) const;
  bool is_valid(const padded_string& input) const;
  bool is_valid(padded_string_view input) const;
  bool is_valid(const padded_string& input,
                const parse_options& options) const;
  bool is_valid(padded_string_view input,
                const parse_options& options) const;

  engine::result<void> validate_dom(std::string_view input) const;
  engine::result<void> validate_dom(std::string_view input,
                                    const parse_options& options) const;
  engine::result<void> validate_dom(const padded_string& input) const;
  engine::result<void> validate_dom(padded_string_view input) const;
  engine::result<void> validate_dom(const padded_string& input,
                                    const parse_options& options) const;
  engine::result<void> validate_dom(padded_string_view input,
                                    const parse_options& options) const;

  stream::document_stream parse_many(std::string_view input) const;
  stream::document_stream parse_many(const padded_string& input) const;
  stream::document_stream parse_many(padded_string_view input) const;
  stream::document_stream parse_many(std::string_view input,
                                     stream::stream_format format) const;
  stream::document_stream parse_many(const padded_string& input,
                                     stream::stream_format format) const;
  stream::document_stream parse_many(padded_string_view input,
                                     stream::stream_format format) const;
  stream::document_stream parse_many(
      std::string_view input, const stream::stream_options& options) const;
  stream::document_stream parse_many(
      const padded_string& input, const stream::stream_options& options) const;
  stream::document_stream parse_many(
      padded_string_view input, const stream::stream_options& options) const;

  engine::result<std::size_t> validate_many(std::string_view input) const;
  engine::result<std::size_t> validate_many(
      const padded_string& input) const;
  engine::result<std::size_t> validate_many(padded_string_view input) const;
  engine::result<std::size_t> validate_many(
      std::string_view input, stream::stream_format format) const;
  engine::result<std::size_t> validate_many(
      const padded_string& input, stream::stream_format format) const;
  engine::result<std::size_t> validate_many(
      padded_string_view input, stream::stream_format format) const;
  engine::result<std::size_t> validate_many(
      std::string_view input, const stream::stream_options& options) const;
  engine::result<std::size_t> validate_many(
      const padded_string& input, const stream::stream_options& options) const;
  engine::result<std::size_t> validate_many(
      padded_string_view input, const stream::stream_options& options) const;
};
```

`parser` is move-only and stateful in its stored `parse_options` and reusable
parse scratch buffers. `parse(input)` delegates directly to
`reflect::json::parser::parse(input, options(), workspace)`, so behavior,
documents, errors, offsets, and line/column diagnostics are identical to
`reflect::json::parse`. Every input form (`std::string_view`, `padded_string`,
`padded_string_view`) is accepted by `parse`, `parse_into`, `validate`,
`is_valid`, `validate_dom`, `parse_many`, and `validate_many`. The
explicit-options `parse`, `parse_into`, `validate`, `is_valid`, and
`validate_dom` overloads apply the supplied `parse_options` for that call only
and do not modify the stored options. `set_options` replaces the stored options
for later calls. `parse_borrowed` and `parse_into`/`parse_into_borrowed` use the
same parser front end and diagnostics; only text storage ownership and document
capacity reuse differ.

### Contracts

- **Syntax and DOM model:** strict RFC 8259, identical to
  [parser.md](parser.md): no comments, trailing commas, single quotes,
  unquoted keys, or NaN/Infinity literals. Documents own all storage; handles
  and views follow storage across document moves, and move assignment or slot
  reuse invalidates handles and views into overwritten contents as described
  in [core/engine.md](../core/engine.md). Invalidated handles and views
  remain safe to inspect while they exist (reading them reports their invalid
  defaults); raw key and string slices into a `parse_borrowed` input remain
  subject to the caller-provided buffer lifetime.
- **Options and defaults:** `parse_options` defaults are `max_depth = 512`,
  `allow_trailing = false`, `validate_utf8 = true`, and
  `duplicates = duplicate_keys::last_wins`.
- **Depth:** `max_depth` is clamped to `hard_max_depth` (4096) and the
  recursive DOM parser additionally caps container nesting at 1024 levels:
  `max_depth = 0` accepts only scalar roots; `N` allows `N` nested
  containers; the 1025th nested container fails with `max_depth`.
- **Duplicates:** `last_wins` keeps the last value at the first key position;
  `first_wins` keeps the first value; `reject` fails with
  `error_code::duplicate_key` at the duplicate key.
- **UTF-8:** `validate_utf8 = false` skips only raw non-ASCII validation in
  strings; escape and surrogate-pair rules remain strict.
- **Trailing data:** rejected with `trailing_data` unless
  `allow_trailing = true`; accepted trailing bytes are not validated.
- **Numbers:** DOM parse rejects overflow/non-finite conversion and nonzero
  underflow-to-zero with `number_out_of_range`, matching the parser module.
- **Errors:** every parse/validation failure returns `engine::error` with
  byte `offset`, `error_code`, `message`, and located 1-based `line`/`column`;
  pointer paths use `/` segments with `~0`/`~1` escaping. Inputs larger than
  32-bit offset capacity fail with `error_code::custom` and message
  `"input too large"` exactly as the existing DOM parser.
- **Padded inputs:** `parse`, `parse_borrowed`, `parse_into`, and
  `parse_into_borrowed` overloads accepting `padded_string` or
  `padded_string_view` route their logical `view()` bytes through
  `reflect.json.parser`'s padded entry points (`parse_padded`,
  `parse_borrowed_padded`, `parse_into_padded`, and
  `parse_into_borrowed_padded`). They require the padded buffer precondition:
  at least `64` readable bytes immediately after the logical content, for
  every input size including zero. Padding contents are arbitrary; the parser
  may consume full 64-byte tail loads and masks padding bits out of every
  token, string decision, diagnostic, and offset. Results are exactly identical
  to the non-padded parser on the same logical bytes. Padding is actually
  consumed only by these padded parser paths (including borrowed parse, which
  depends on the readable tail for zero-copy scanning). `validate`, `is_valid`,
  `validate_dom`, `parse_many`, and `validate_many` also accept
  `padded_string` and `padded_string_view`, but forward only the logical
  `view()` bytes to the scanner or stream modules, so they never read past
  `size()` and ignore padding contents. The `std::string_view` overloads and
  `reflect::json::scanner::build` never read past `size()` and do not require
  padding.
- **Borrowed parse:** `parse_borrowed(padded_string_view)` avoids copying the
  input into the document text arena. Unescaped string bodies, object keys,
  and raw floating-point tokens reference the caller's bytes directly; escaped
  or decoded strings and keys are decoded into document-owned storage exactly
  as in `parse`. The returned document has the same nodes, members, values,
  serialized output, and errors as `parse`, but carries a lifetime contract:
  the backing buffer must outlive the document and must not be modified while
  the document is alive. Modifying the buffer invalidates all borrowed values
  and views; destroying it before the document invalidates them (reading them
  is undefined behavior, matching `std::string_view`). Decoded values remain
  valid when the buffer is destroyed, but a document may also contain borrowed
  ranges, so the safe rule is: buffer destroyed last. Because the parameter is
  `padded_string_view` with an rvalue constructor deleted from `padded_string`,
  passing a temporary buffer is rejected at compile time. Inputs of 2 GiB or
  more fall back to owned copying with identical results. `validate_dom`
  discards its document immediately and therefore uses the borrowed path
  internally with no externally visible lifetime change.
- **Document slot reuse:** `parse_into(out, input)` reuses `out`'s existing
  node, element, member, and text capacity (clearing it first) for the new
  document when no live handle or view retains its previous contents. `out` is
  moved from before parsing: on success it holds the new owning document, and
  on failure it is reset to a valid empty document (`node_count() == 0`,
  `empty() == true`) while the exact parse error is returned.
  `parse_into_borrowed(out, padded_string_view)` combines slot reuse with the
  borrowed lifetime contract. Reusing the slot invalidates all
  `engine::value` handles, iteration views, and string/key views of `out`'s
  previous document; those handles remain safe to inspect as invalidated
  handles while they exist, and handles obtained after the call refer to the
  new document. Earlier documents are never affected; reuse applies only to the
  explicit `out` slot. `input` must not reference storage owned by `out` (for
  example a string view obtained from `out`'s previous document); copy such
  views into independent storage before parsing into the same slot.
- **`validate` and `is_valid`:** `validate` delegates to
  `reflect::json::validate`, a scanner-based grammar check with the stored
  options or the explicit per-call `parse_options`. It validates syntax,
  escapes, raw UTF-8, depth up to the clamped `hard_max_depth`, duplicate
  policy, and trailing policy, while number range is syntax-only (for example
  `1e999` validates). Failures carry the scanner diagnostic. Every input form
  (`std::string_view`, `padded_string`, `padded_string_view`) supports stored
  and explicit options. `is_valid` is the boolean wrapper over `validate` for
  every input form and the same stored/explicit options; it is true exactly
  when the corresponding `validate` call succeeds.
- **`validate_dom`:** runs the same DOM parser path as `parse` and discards
  the document. Success is exactly equivalent to a successful `parse` for the
  same options, including DOM number range checks and the 1024-container
  depth cap; failures carry the parse error exactly. Every input form supports
  stored and explicit `parse_options`.
- **`parse_many`:** returns the existing lazy, move-only, single-pass
  `stream::document_stream` over consecutive JSON values. The `(input)` and
  `(input, format)` overloads apply the stored `parse_options` to each value
  and default to `stream_format::whitespace_delimited`, which covers
  concatenated JSON texts and NDJSON. Supported framing formats are
  `whitespace_delimited`, `newline_delimited`, `comma_delimited`,
  `comma_delimited_array`, and `json_sequence` (see [stream.md](stream.md)).
  The `(input, stream_options)` overload uses the supplied `stream_options`
  unchanged, so its `value_options` take precedence over the stored parser
  options. All three overloads accept `std::string_view`, `padded_string`, and
  `padded_string_view`; padded forms forward only the logical `view()` bytes.
  Streams borrow their input; keep it alive and unmoved while the stream and
  any `stream_document` are in use. Errors are latched and reported through
  `next()`/`error()`/`failed()` with absolute stream offsets, located
  line/column, and path `/<document-index>...` for a malformed document or
  `/<next-document-index>` for a framing error.
- **`validate_many`:** delegates to `reflect::json::validate_many` and returns
  the document count, or the first stream error with the same indexing and
  diagnostics as `parse_many`. Every input form (`std::string_view`,
  `padded_string`, `padded_string_view`) accepts the stored options, an
  explicit `stream_format`, or explicit `stream_options` (whose `value_options`
  take precedence over stored parser options). Empty or whitespace-only input
  yields 0.
- **Equivalence:** `parser` intentionally adds no duplicate parser or state
  machine. All parsing goes through the existing engine parser/builder and
  stream framing, preserving existing API compatibility.

### Allocation reuse and lifetime

`parser` stores its options and reusable scratch buffers (pending members,
element staging, decoded-key staging, and decoded-string staging). The scratch
capacities persist across `parse`, `parse_borrowed`, `parse_into`, and
`validate_dom` calls on the same instance, so repeated or iterative parses do
not reallocate them; failures clear sizes without poisoning later calls.

`parse` returns documents owning node, element, member, text, and source
storage. Destroying a document returns its blocks to the engine's bounded
process-wide allocation pool, which reuses them for subsequent parses
(including repeated calls on one `parser`). Earlier documents are unaffected by
later parses and remain valid until overwritten or destroyed. Handles and
views follow storage across document moves and are invalidated
deterministically when move assignment or slot reuse overwrites their
contents, as described in [core/engine.md](../core/engine.md); invalidated
handles and views remain safe to inspect, and borrowed-input slices remain
subject to the input buffer lifetime. `parse_into`
additionally reuses the caller-provided document's existing structural and
text capacity across parses, avoiding allocations for same-shaped workloads;
the returned document still owns its storage. The full allocator contract,
pool bounds, capacity-growth policy, failure semantics, and the rationale for
deferring public allocator customization are in
[design/allocator-contract.md](../../design/allocator-contract.md).

`parse_borrowed` does not copy the whole input into the document text arena:
only structural tables and decoded/escaped segments are allocated, and
unescaped strings, keys, and raw double tokens are views into the caller's
padded buffer. This removes the full-source copy for large inputs (for example
the 256 MiB payload cases). Callers staging inputs can combine this with
`padded_string::reserve`/`assign`, which reuse the padded input allocation
across iterations, and with `parse_into_borrowed` to reuse the output slot's
structural capacity as well. The parser facade itself performs no per-parse
heap allocation beyond what the existing parser and document storage require.

## Integration

- `reflect.json.parser` remains the authoritative DOM parser and provides
  `parse(std::string_view[, parse_options])`, plus the new
  `parse_borrowed`, `parse_into`, and `parse_into_borrowed` entry points with
  the same parser front end.
- `reflect.json.stream` remains the authoritative multi-document framing
  implementation.
- `reflect.json.validate` remains the authoritative scanner validation API.
- `reflect::json::parse`, `parse_many`, `validate`, and `validate_many`
  keep their existing signatures and behavior; this module is additive.
- Padded input is an explicit API contract. The engine scanners expose both
  bounded unpadded entry points (`reflect::json::scanner::build`) with
  fixed-width tail masking and padded entry points
  (`reflect::json::scanner::build_padded`) that require 64 readable bytes past
  the logical size and mask padding bits out of every decision. The parser
  module exposes matching `parse_padded`, `parse_borrowed_padded`,
  `parse_into_padded`, and `parse_into_borrowed_padded` functions, and the DOM
  facade's padded `parse`, `parse_into`, `parse_borrowed`, and
  `parse_into_borrowed` overloads route to them; validation and stream
  overloads forward only the logical `view()` bytes to their non-padded
  modules. `parse_borrowed` uses the padded-input lifetime contract to avoid
  copying unescaped source ranges while preserving exact acceptance and
  diagnostics for both padded and unpadded views. Plain unpadded views keep the
  bounded paths that never read past `size()`.

## Thread safety

A `parser` instance is not synchronized. Its parse methods reuse the stored
scratch workspace, so concurrent calls on one instance (including const calls)
require external synchronization. Separate `parser` instances, `padded_string`
buffers, documents, and validation calls are independent and safe to use
concurrently as long as each object is not concurrently modified. Borrowed
documents must be destroyed before their backing buffer is modified or
destroyed. The underlying document allocation pool uses short internal
critical sections. Malformed JSON does not throw; allocation failures can
propagate as `std::bad_alloc`.
