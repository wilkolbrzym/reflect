# `reflect.json.lazy_scan` API reference

Status: experimental project API. Module: `reflect.json.lazy_scan`
(`import reflect.json.lazy_scan;`). Namespace: `reflect::json::lazy`.

`reflect.json.lazy_scan` is an experimental, opt-in module and is not part of
the stable on-demand API. It keeps only the SIMD stage-1 structural index and
validates traversal items incrementally. It does not change the behavior of
`reflect.json.scanner`, `reflect.json.ondemand`, or `reflect.json.validate`.
Any incremental check that the fast path cannot prove falls back to the
canonical scanner over the complete input, preserving accepted output and exact
error diagnostics.

## Chosen experimental accessor contract

The return shapes and allocation-failure behavior chosen for issue
[#597](https://github.com/wilkolbrzym/reflect/issues/597) are fixed for this
experimental module:

- `view::find_field`, `view::find_field_unordered`, and `view::at_index`
  return `engine::result<std::optional<view>>`. A successful result holding
  `std::nullopt` reports a missing field/index or a non-matching container
  type; an error result carries the canonical scanner diagnostic.
- `view::count_elements()` is `noexcept` and returns
  `engine::result<std::size_t>`.
- `lazy_document::root()` returns `engine::result<view>` and consumes the root
  event from a fresh cursor on each call.
- `view::as_string()` is `noexcept` and returns an empty `std::string_view` for
  non-strings, decode allocation failure, or a defensive decode failure; it
  never throws. `view::get_string()` returns
  `engine::result<std::string_view>` with the checked diagnostics and
  propagates `std::bad_alloc` on escaped-string decode allocation failure
  instead of converting it to an empty view or error.
- Noexcept key lookup and iteration return `error_code::custom` with message
  `out of memory` on allocation failure; escaped-key decode failures are never
  compared or delivered as an empty key.

This contract keeps the module experimental; removing that status requires a
separate compatibility review.

## `event`

```cpp
struct event {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t depth = 0;
  std::uint32_t count = 0;
  scanner::token_kind kind = scanner::token_kind::null_value;
  bool container_end = false;
  bool is_key = false;
};
```

- Scalar and string events carry their lexeme span in `begin..end`.
- Containers emit `container_begin` (`container_end == false`, `end == 0`)
  before their children and `container_end` (`container_end == true`) after
  them. Both carry the opening offset in `begin`; the closing event carries
  the matching bracket end in `end` and the direct child count in `count`.
- `depth` is the value nesting depth (root value is `0`).
- `is_key` is true only for object member key strings.

## `cursor_status`

```cpp
enum class cursor_status : std::uint8_t {
  event,
  end,
  error,
};
```

## `lazy_document`

```cpp
class lazy_document {
 public:
  lazy_document() = default;
  lazy_document(lazy_document&&) noexcept;
  lazy_document& operator=(lazy_document&&) noexcept;

  static engine::result<lazy_document> scan(
      std::string_view input,
      const engine::format::parse_options& options = {});

  std::string_view input() const noexcept;
  std::size_t size() const noexcept;
  const engine::format::parse_options& options() const noexcept;
  bool stage1_only() const noexcept;
  std::span<const std::uint32_t> stage1_events() const noexcept;
  std::span<const std::uint32_t> stage1_closes() const noexcept;
  std::size_t stage1_event_count() const noexcept;
  std::size_t stage1_close_count() const noexcept;
  engine::result<void> validate() const;
  cursor walk() const noexcept;
};
```

- `scan` runs only `scanner::detail::stage1_indexer` when the scanner fast-path
  gates hold (`input.size() <= scanner::detail::kMaxFastInput`,
  `!allow_trailing`, `duplicates != reject`). It borrows `input`, which must
  outlive the document and every cursor built from it.
- When fast-path gates reject the input or stage 1 fails, `scan` validates and
  expands the canonical scanner tape up front. Success and diagnostics match
  `scanner::build` exactly. Stage-1 failure includes raw control bytes inside
  quoted strings, so those inputs report the canonical diagnostic from `scan`
  rather than deferring it to traversal.
- `stage1_only()` is true only for the lazy stage-1 representation.
  `stage1_events()`, `stage1_closes()`, and their counts expose the raw
  stage-1 arrays and are empty/zero for canonical-tape documents.
- `validate()` drains a cursor over the complete input and returns the
  canonical scanner error on failure.
- `walk()` returns an independent cursor over the document.
- Move construction transfers the tape, input view, options, and decoded cache
  to the destination. Move assignment overwrites the destination the same way.
  Both operations invalidate every `view` and `cursor` previously created for
  the moved-from document (and, for move assignment, for the overwritten
  destination): `view::valid()` becomes false, its source/location/raw/string
  accessors behave like a default view, and `cursor::next()` returns
  `cursor_status::end`. Views and cursors are not rebound to the destination;
  acquire new handles from the moved-to document.

## `cursor`

```cpp
class cursor {
 public:
  cursor() noexcept = default;
  explicit cursor(const lazy_document& document) noexcept;
  cursor(const cursor&) = default;
  cursor& operator=(const cursor&) = default;
  cursor(cursor&&) noexcept;
  cursor& operator=(cursor&&) noexcept;

  cursor_status next(event& out);
  const engine::error& error() const noexcept;
  bool has_error() const noexcept;
  std::size_t emitted() const noexcept;
  bool canonical_tape() const noexcept;
  bool fell_back() const noexcept;
};
```

- A default-constructed cursor is detached from every document. `next()`
  returns `cursor_status::end` without updating `out` or setting an error;
  `emitted()` is zero, `has_error()`/`canonical_tape()`/`fell_back()` are false,
  and `error()` is a default-constructed error.
- `next` emits the next traversal event. After `error`, every call returns
  `error` and `error()` stays valid until the cursor is destroyed.
- `emitted()` is the number of events emitted so far.
- `canonical_tape()` is true when events come from a canonical full-scan tape,
  either because the document was created eagerly or because incremental
  validation fell back.
- `fell_back()` is true if an incremental fast-path check failed and the
  cursor invoked the canonical scanner, regardless of whether that scan
  succeeded.
- Cursors are copyable value handles: copy construction and copy assignment
  copy the traversal position, inline/overflow frames, and any local fallback
  tape, so copies advance independently. Moving transfers all traversal state
  and resets the source cursor to the detached default state, including after
  deep nesting (more than eight frames); `next()` on a moved-from cursor
  returns `cursor_status::end` without touching moved-out frame storage. A
  cursor that has switched to a local canonical fallback tape remains valid
  after being moved.

## Exactness and fallback contract

1. When the fast-path gates hold, `scan` runs only lexical stage-1 checks:
   quote/escape parity, unterminated strings, non-ASCII bytes outside strings,
   and raw control bytes (`< 0x20`) anywhere except JSON whitespace outside
   strings. Raw control bytes inside quoted strings are therefore rejected by
   stage 1 as well. A stage-1 rejection is not deferred: `scan` falls back to
   `scanner::build` immediately, returns its canonical error when validation
   fails, and otherwise produces a canonical-tape document. Documents accepted
   by stage 1 may still be grammatically invalid (for example `{"a":}` or
   `[1,2,oops]`); those errors, and string escape/UTF-8 validation, are
   reported when traversal reaches the offending item.
2. `next` applies the scanner's grammar action table, depth limit
   (`max_depth` clamped to `hard_max_depth`), string escape/UTF-8 validation
   (`validate_utf8`), and scalar classification to each item in traversal
   order. It preserves every duplicate-key event in document order and does
   not apply the `duplicates` policy.
3. On the first item the incremental fast path declines, the cursor discards
   local state and runs `scanner::build` over the complete input. A canonical
   failure is returned verbatim; a canonical success is expanded into the same
   event stream and replayed from the current position.
4. Draining the cursor validates the complete input with the same acceptance
   and diagnostics as `scanner::build`.
5. `duplicates == reject` is applied eagerly by `scan` through the canonical
   scanner. Cursor events and `view` member/element iteration preserve every
   duplicate key in document order; `first_wins` / `last_wins` resolution is
   applied only by `view` key lookup (`find_field` / `find_field_unordered`).


## `view`

Module: `reflect.json.lazy_scan` (`import reflect.json.lazy_scan;`).
Namespace: `reflect::json::lazy`.

`view` is a lightweight on-demand handle over one value event produced by the
lazy cursor. It borrows the `lazy_document` and keeps an independent cursor
snapshot from the parent container so nested field lookup and iteration do not
rescan earlier siblings. Every access validates only the prefix it reaches:
unvisited input is not validated and cannot report an error. When an access
reaches malformed input, the document cursor falls back to the canonical
scanner and the operation returns that exact `engine::error` (offset, message,
code, line, column, path). Getters report the same `type_mismatch`,
`out_of_range`, and `number_out_of_range` diagnostics as on-demand values.
`as_string()` is the unchecked string accessor aligned with on-demand:
`noexcept`, returning an empty view for non-strings, decode allocation
failures, or defensive decode failures. `get_string()` is the checked string
accessor and propagates `std::bad_alloc` on escaped-string allocation failure.

```cpp
class view {
 public:
  view() noexcept = default;
  bool valid() const noexcept;
  std::string_view source() const noexcept;
  std::uint32_t offset() const noexcept;
  const char* current_location() const noexcept;
  std::size_t current_depth() const noexcept;
  scanner::token_kind kind() const noexcept;
  engine::kind type() const noexcept;

  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;

  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept;
  std::string_view raw_string() const noexcept;
  std::string_view as_string() const noexcept;
  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;

  engine::result<std::optional<view>> find_field(
      std::string_view key) const noexcept;
  engine::result<std::optional<view>> find_field_unordered(
      std::string_view key) const noexcept;
  template <std::size_t N>
  engine::result<std::optional<view>> find_field(
      const char (&key)[N]) const noexcept;
  template <std::size_t N>
  engine::result<std::optional<view>> find_field_unordered(
      const char (&key)[N]) const noexcept;
  engine::result<std::optional<view>> at_index(
      std::size_t index) const noexcept;

  engine::result<std::size_t> count_elements() const noexcept;
  template <class F>
  engine::result<void> for_each_member(F&& fn) const;
  template <class F>
  engine::result<void> for_each_element(F&& fn) const;
};

engine::result<view> lazy_document::root() const noexcept;
```

- `root()` starts a fresh cursor, consumes the root event, and returns a
  `view` over it; calling `root()` again repeats the read from another fresh
  cursor. Malformed root input returns the canonical scanner error, including
  the canonical `unexpected_eof` diagnostic for empty or whitespace-only input.
  The returned view must not outlive the document. Allocation failures on the
  canonical fallback/end-of-input branches return `error_code::custom` with
  message `out of memory` instead of terminating.
- `find_field` / `find_field_unordered` are order-insensitive aliases like the
  on-demand equivalents. They compare decoded key bytes (unescaped keys
  compare zero-copy; escaped keys decode through the document cache) and honor
  `duplicates`: `first_wins` returns the first match without validating the
  remaining suffix, while `last_wins` scans the complete object and returns the
  last match. Missing keys and non-object values return `nullopt`; malformed
  input reached during the scan returns the canonical scanner error.
- Container views share a bounded per-document child index (four slots, keyed
  by the container opening offset). It records each direct child's compact key
  span and value event offsets and, for container children, a compact resume
  point (stage-1 position or canonical tape ordinal) instead of a full cursor
  copy. `find_field`, `find_field_unordered`, `at_index`, and `count_elements`
  create or extend the slot for the container they operate on, so later
  operations on that container reuse its direct-child entries instead of
  rescanning earlier siblings. Streaming `for_each_member` and
  `for_each_element` do not create a slot for the container being iterated;
  they populate slots only for visited container-valued children, so a later
  lookup, `at_index`, `count_elements`, or iteration on the iterated container
  rescans it from its start. `first_wins` indexes incrementally and still stops
  at the first match, while `last_wins` completes the container before
  returning the last match. Folded errors are replayed verbatim for later
  operations on the same container; cached prefix entries remain available to
  `first_wins` lookups and `at_index` targets that precede the failing
  position.
- `at_index` scans an array up to the requested zero-based element, reusing
  the shared child index for repeated or ordered indexing. Missing indices and
  non-array values return `nullopt`; malformed input reached before the target
  returns the canonical scanner error.
- `for_each_member` calls `fn(std::string_view key, view value)` in source
  order; `for_each_element` calls `fn(view value)`. Unescaped keys and scalar
  strings are zero-copy views into the caller input; escaped strings are
  decoded once into a document cache with stable addresses. Fresh iteration
  streams through an independent cursor and validates and indexes each visited
  container child once before invoking its callback; the child handle carries
  only the compact resume point, so later lookups on that child reuse the
  validated entries without copying a cursor. If an existing index is present
  for the container, iteration replays it directly. Iteration stops at the
  first malformed item and returns the canonical scanner error. Non-object /
  non-array views iterate zero items and succeed. Exceptions thrown by `fn`
  are never caught or retried: they propagate unchanged from both the cached
  and streaming paths, so an already-delivered member/element is not replayed.
- `count_elements()` drains and validates the complete container subtree,
  filling its child index, and returns its arity (`0` for scalars). It returns
  the canonical scanner error on malformed input.
- Allocation failures inside the `noexcept` operations (`root()`, `find_field`,
  `find_field_unordered`, `at_index`, `count_elements`, `as_string`) follow
  the chosen contract: `root()`, lookup, indexing, counting, and iteration
  return `error_code::custom` with message `out of memory` and invalidate any
  partial child index instead of terminating; `as_string()` returns an empty
  `std::string_view` without throwing; and `get_string()` propagates
  `std::bad_alloc` on escaped-string decode allocation failure instead of
  returning empty or an error. Escaped key lookup/iteration returns an error
  on decode allocation failure instead of comparing or invoking callbacks
  with an empty key. Allocation failures during iteration return the same
  `out of memory` error before invoking the affected callback.
- `raw()` returns the full token lexeme for scalars and strings; container
  views do not retain a closing offset, so `raw()` is empty for arrays and
  objects. `raw_string()` returns the bytes between quotes with escapes
  intact.
- Concurrent const access is safe: each view owns its compact resume point,
  the child index is synchronized per document, and escaped-string decoding is
  synchronized per document. Views are copyable value handles like on-demand
  `value` handles; concurrent readers share index entries but never mutate
  another view's resume point, and each operation resumes an independent
  cursor from that point.

Example:

```cpp
auto doc = reflect::json::lazy::lazy_document::scan(input);
auto root = doc->root();
if (!root) return root.error();
auto record = (*root).at_index(0);
if (!record || !record->has_value()) return ...;
auto name = (**record).find_field("name");
if (!name) return name.error();  // canonical diagnostic when malformed
if (name->has_value()) {
  std::string_view text = (**name).as_string();  // zero-copy when unescaped
}
```
