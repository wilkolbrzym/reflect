# `reflect.json.lazy_scan` API reference

Module: `reflect.json.lazy_scan` (`import reflect.json.lazy_scan;`).
Namespace: `reflect::json::lazy`. Experimental project API.

The lazy scan module keeps only the SIMD stage-1 structural index and validates
traversal items incrementally. It does not change the behavior of
`reflect.json.scanner`, `reflect.json.ondemand`, or `reflect.json.validate`.
Any incremental check that the fast path cannot prove falls back to the
canonical scanner over the complete input, preserving accepted output and exact
error diagnostics.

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
  lazy_document(lazy_document&&) noexcept = default;
  lazy_document& operator=(lazy_document&&) noexcept = default;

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
  `scanner::build` exactly.
- `stage1_only()` is true only for the lazy stage-1 representation.
  `stage1_events()`, `stage1_closes()`, and their counts expose the raw
  stage-1 arrays and are empty/zero for canonical-tape documents.
- `validate()` drains a cursor over the complete input and returns the
  canonical scanner error on failure.
- `walk()` returns an independent cursor over the document.

## `cursor`

```cpp
class cursor {
 public:
  explicit cursor(const lazy_document& document) noexcept;
  cursor(cursor&&) noexcept = default;
  cursor& operator=(cursor&&) noexcept = default;

  cursor_status next(event& out);
  const engine::error& error() const noexcept;
  bool has_error() const noexcept;
  std::size_t emitted() const noexcept;
  bool canonical_tape() const noexcept;
  bool fell_back() const noexcept;
};
```

- `next` emits the next traversal event. After `error`, every call returns
  `error` and `error()` stays valid until the cursor is destroyed.
- `emitted()` is the number of events emitted so far.
- `canonical_tape()` is true when events come from a canonical full-scan tape,
  either because the document was created eagerly or because incremental
  validation fell back.
- `fell_back()` is true if an incremental fast-path check failed and the
  cursor invoked the canonical scanner, regardless of whether that scan
  succeeded.
- A cursor that has switched to a local canonical fallback tape remains valid
  after being moved; copy construction and copy assignment are deleted.

## Exactness and fallback contract

1. `scan` decides only lexical stage-1 facts (quote/escape parity, control
   bytes outside strings, non-ASCII outside strings, unterminated strings).
   Grammatically invalid documents are reported when traversal reaches the
   offending item.
2. `next` applies the scanner's grammar action table, depth limit
   (`max_depth` clamped to `hard_max_depth`), string escape/UTF-8 validation
   (`validate_utf8`), duplicate-key handling, and scalar classification to each
   item in traversal order.
3. On the first item the incremental fast path declines, the cursor discards
   local state and runs `scanner::build` over the complete input. A canonical
   failure is returned verbatim; a canonical success is expanded into the same
   event stream and replayed from the current position.
4. Draining the cursor validates the complete input with the same acceptance
   and diagnostics as `scanner::build`.
