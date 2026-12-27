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
- `reserve(bytes)` ensures a later `assign()` of at most `bytes` bytes does
  not reallocate. `capacity()` reports the logical padded capacity excluding
  the 64 padding bytes. `clear()` keeps the allocation and restores zero
  padding.
- `padded_string` is move-only. Move construction and move assignment transfer
  the buffer and leave the source with size 0 and readable zero padding.
- `padded_string_view` is a borrowed pointer and size with no ownership.
  Constructing it from a live `padded_string` is safe for the lifetime of that
  buffer; constructing from a temporary `padded_string` is rejected at compile
  time. For `borrow(data, size)` the caller guarantees that
  `data[0 .. size + padding_bytes - 1]` are readable; a plain
  `std::string_view` does not in general provide that guarantee. Passing a
  null pointer yields an empty view regardless of `size`.
- Padding bytes of a borrowed view are only guaranteed readable, not
  zero-valued; consumers must only rely on readability. The built-in padded
  types always provide zeros.
- Allocation and overflow failures from `padded_string` constructors,
  `copy`, `take`, `assign`, and `reserve` may propagate `std::bad_alloc` or
  `std::length_error`; input bytes are never inspected or validated by these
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

  engine::result<void> validate(std::string_view input) const;
  engine::result<void> validate(std::string_view input,
                                const parse_options& options) const;
  engine::result<void> validate(const padded_string& input) const;
  engine::result<void> validate(padded_string_view input) const;
  bool is_valid(std::string_view input) const;
  bool is_valid(const padded_string& input) const;
  bool is_valid(padded_string_view input) const;

  engine::result<void> validate_dom(std::string_view input) const;
  engine::result<void> validate_dom(std::string_view input,
                                    const parse_options& options) const;
  engine::result<void> validate_dom(const padded_string& input) const;
  engine::result<void> validate_dom(padded_string_view input) const;

  stream::document_stream parse_many(std::string_view input) const;
  stream::document_stream parse_many(std::string_view input,
                                     stream::stream_format format) const;
  stream::document_stream parse_many(
      std::string_view input, const stream::stream_options& options) const;

  engine::result<std::size_t> validate_many(std::string_view input) const;
  engine::result<std::size_t> validate_many(std::string_view input,
                                            stream::stream_format format) const;
  engine::result<std::size_t> validate_many(
      std::string_view input, const stream::stream_options& options) const;
};
```

`parser` is move-only and stateful in its stored `parse_options` and in the
padded-input APIs it accepts. `parse(input)` delegates directly to
`reflect::json::parser::parse(input, options())`, so behavior, documents,
errors, offsets, and line/column diagnostics are identical to
`reflect::json::parse`. The explicit-options `parse` and `validate` overloads
apply the supplied options for that call only and do not modify the stored
options. `set_options` replaces the stored options for later calls.

### Contracts

- **Syntax and DOM model:** strict RFC 8259, identical to
  [parser.md](parser.md): no comments, trailing commas, single quotes,
  unquoted keys, or NaN/Infinity literals. Documents own all storage; values
  and string views refer to that document and are invalid once it is
  destroyed or moved from.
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
- **Padded inputs:** `parse` overloads accepting `padded_string` or
  `padded_string_view` forward their logical `view()` bytes to the same parser
  path. They perform no padding-dependent validation and produce the same
  result as `parse(view())`; callers are not required to pad inputs for the
  `std::string_view` overloads.
- **`validate`:** delegates to `reflect::json::validate`, a scanner-based
  grammar check with the stored options. It validates syntax, escapes, raw
  UTF-8, depth up to the clamped `hard_max_depth`, duplicate policy, and
  trailing policy, while number range is syntax-only (for example `1e999`
  validates). Failures carry the scanner diagnostic.
- **`validate_dom`:** runs the same DOM parser path as `parse` and discards
  the document. Success is exactly equivalent to a successful `parse` for the
  same options, including DOM number range checks and the 1024-container
  depth cap; failures carry the parse error exactly.
- **`parse_many`:** returns the existing lazy, move-only, single-pass
  `stream::document_stream` over consecutive JSON values. The
  `(input)` and `(input, format)` overloads apply the stored `parse_options`
  to each value and default to `stream_format::whitespace_delimited`, which
  covers concatenated JSON texts and NDJSON. Supported framing formats are
  `whitespace_delimited`, `newline_delimited`, `comma_delimited`,
  `comma_delimited_array`, and `json_sequence` (see [stream.md](stream.md)).
  The `(input, stream_options)` overload uses the supplied `stream_options`
  unchanged, so its `value_options` take precedence over the stored parser
  options. Streams borrow their input; keep it alive and unmoved while the
  stream and any `stream_document` are in use. Errors are latched and reported
  through `next()`/`error()`/`failed()` with absolute stream offsets, located
  line/column, and path `/<document-index>...` for a malformed document or
  `/<next-document-index>` for a framing error.
- **`validate_many`:** delegates to `reflect::json::validate_many` and returns
  the document count, or the first stream error with the same indexing and
  diagnostics as `parse_many`. Empty or whitespace-only input yields 0.
- **Equivalence:** `parser` intentionally adds no duplicate parser or state
  machine. All parsing goes through the existing engine parser/builder and
  stream framing, preserving existing API compatibility.

### Allocation reuse and lifetime

`parser` stores only its options. Returned documents own node, element,
member, and text storage; destroying a document returns its blocks to the
engine's bounded process-wide allocation pool, which reuses them for
subsequent parses (including repeated calls on one `parser`). Earlier
documents are unaffected by later parses and remain valid until moved from or
destroyed. For callers staging inputs, `padded_string::reserve` and
`assign` reuse the padded input allocation across iterations. The parser
facade itself performs no per-parse heap allocation beyond what the existing
parser allocates.

## Integration

- `reflect.json.parser` remains the authoritative DOM parser and provides
  `parse(std::string_view[, parse_options])`.
- `reflect.json.stream` remains the authoritative multi-document framing
  implementation.
- `reflect.json.validate` remains the authoritative scanner validation API.
- `reflect::json::parse`, `parse_many`, `validate`, and `validate_many`
  keep their existing signatures and behavior; this module is additive.
- Padded input is an optional API contract. The current engine scanners accept
  bounded unpadded views; guaranteeing 64 readable bytes beyond `size()` lets
  callers and future fast paths consume block-width SIMD loads without tail
  masking. Wiring a padded fast path into the parser/scanner is tracked
  separately; this module does not change parse throughput semantics.

## Thread safety

A `parser` instance is not synchronized; concurrent calls on one instance must
be externally synchronized if its options are mutated. Separate `parser`
instances, `padded_string` buffers, and validation calls are independent and
safe to use concurrently as long as each object is not concurrently modified.
The underlying document allocation pool uses short internal critical sections.
Malformed JSON does not throw; allocation failures can propagate as
`std::bad_alloc`.
