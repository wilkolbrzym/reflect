# `reflect.json.stream` API reference

Module: `reflect.json.stream` (`import reflect.json.stream;`). Namespace:
`reflect::json::stream`. Experimental project API.

The stream module parses consecutive JSON texts from one input view. Framing
conventions cover common NDJSON/JSON Lines and RFC 7464 JSON text sequence
formats; the APIs themselves are project code.

## Formats and options

```cpp
enum class stream_format : std::uint8_t {
  whitespace_delimited,
  newline_delimited,
  comma_delimited,
  comma_delimited_array,
  json_sequence,
};

struct stream_options {
  stream_format format = stream_format::whitespace_delimited;
  engine::format::parse_options value_options{};
};
```

- `whitespace_delimited` (default): JSON texts separated by at least one JSON
  whitespace byte (`0x20`, `\t`, `\n`, `\r`); covers NDJSON/JSON Lines.
  Leading/trailing whitespace is allowed; empty input yields no documents.
- `newline_delimited`: one JSON text per line; blank lines are skipped; a
  document may not contain a raw LF byte; only space/tab/CR may follow a
  document before LF or end of input; leading whitespace on a line is skipped.
- `comma_delimited`: one comma between values with optional JSON whitespace;
  trailing and repeated commas are rejected. Leading/trailing whitespace and
  empty input are allowed.
- `comma_delimited_array`: a single JSON array whose elements are yielded as
  documents; trailing commas and trailing content after `]` are rejected;
  empty array yields no documents; input must start with `[` (after optional
  whitespace); empty or whitespace-only input fails with `unexpected_eof`.
- `json_sequence`: RFC 7464 style; each JSON text must be preceded by record
  separator `0x1E` and optional JSON whitespace; JSON whitespace (including
  LF) is skipped between records; trailing whitespace after the last record is
  allowed.

`value_options` is forwarded to each document's on-demand parse (depth clamped
to `hard_max_depth` 4096, `allow_trailing`, `validate_utf8`, `duplicates`).
Every stream document is validated by the scanner-backed on-demand parse; the
recursive DOM 1024 cap does not apply.

## `class stream_document`

Move-only parsed document within a stream.

```cpp
class stream_document {
 public:
  stream_document() = default;
  stream_document(stream_document&&) noexcept = default;
  stream_document& operator=(stream_document&&) noexcept = default;
  stream_document(const stream_document&) = delete;
  stream_document& operator=(const stream_document&) = delete;

  bool valid() const noexcept;
  explicit operator bool() const noexcept;
  std::size_t index() const noexcept;
  std::size_t offset() const noexcept;
  std::size_t absolute_offset(std::size_t relative) const noexcept;
  std::string_view source() const noexcept;
  const ondemand::document& document() const noexcept;
  ondemand::value root() const noexcept;
  engine::kind type() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;
};
```

- `index()` is the zero-based document position; `offset()` is the absolute
  byte offset of the document's first byte in the full stream input.
  `absolute_offset(relative)` maps a slice-relative offset to the full input
  and clamps values beyond the document slice:
  `absolute_offset(relative) = offset() + min(relative, source().size())`.
  Out-of-slice values therefore address the end of the document slice without
  wrapping.
- `source()` is the exact byte slice occupied by the document; `root()` and
  `get<T>()` views use slice-relative offsets/source. `document()` exposes the
  underlying on-demand document.
- `get<T>()`, `get<T>(key)`, `get_path<T>(pointer)`, and `to<T>()` delegate to
  the on-demand document/value. On failure the error is rebased to absolute
  stream offsets, line/column are located against the full stream input, and
  `path` is prefixed with `/<document-index>` (using a `/` separator even when
  the nested path/pointer has no leading `/`).
- String views in results refer into the full stream input and stay valid while
  the stream input and this document are alive. Documents yielded from an
  `owning_document_stream` retain a shared reference to that stream's input
  storage, so their views remain valid across moves and move-assignment
  overwrites of the owning stream and across destruction of the owning stream
  while the document is alive. Documents from a borrowing `document_stream`
  remain subject to the caller-owned input lifetime.
- `stream_document` is move-only and embeds `ondemand::document`. Move
  construction transfers the document, its shared tape control, and any shared
  input ownership to the target; handles obtained from `document()`/`root()`
  before the move follow the transferred storage to the target, and the
  moved-from `stream_document` becomes invalid. Move assignment transfers
  source handles to the target and deterministically invalidates handles that
  referred to the overwritten target document (reachable handles report their
  invalid/empty defaults and `object_lookup` reports
  `type_mismatch`/`expected object`).

## `class document_stream`

Move-only, single-pass input range over consecutive documents.

```cpp
class document_stream {
 public:
  using next_type = engine::result<std::optional<stream_document>>;

  class iterator {
   public:
    using value_type = stream_document;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using pointer = const stream_document*;
    using reference = const stream_document&;

    iterator() = default;
    const stream_document& operator*() const noexcept;
    const stream_document* operator->() const noexcept;
    iterator& operator++();
    // postfix operator++ returns a proxy holding the previous stream_document
    bool operator==(const iterator&) const noexcept;
    bool operator!=(const iterator&) const noexcept;
  };

  document_stream() = default;
  document_stream(std::string_view input,
                  const stream_options& options = {});
  document_stream(document_stream&&) noexcept = default;
  document_stream& operator=(document_stream&&) noexcept;
  document_stream(const document_stream&) = delete;
  document_stream& operator=(const document_stream&) = delete;

  iterator begin();
  iterator end() const noexcept;
  next_type next();
  bool at_end() const noexcept;
  bool failed() const noexcept;
  const engine::error* error() const noexcept;
  const stream_options& options() const noexcept;
  std::string_view input() const noexcept;
  std::size_t position() const noexcept;
  void rebind_input(std::string_view input) noexcept;
};
```

- `next()` parses and returns the next document. Success with `std::nullopt`
  means clean end of stream. On an error, it returns the error, latches it for
  `failed()`/`error()`, and ends the stream; subsequent `next()` calls return
  the latched error copy. `at_end()` is true after clean completion or after an
  error.
- `error()` returns `nullptr` when no error is latched; the pointer remains
  valid while the stream is alive and not moved.
- `begin()`/`end()` support range-for. Range-for stops at the first error and
  exposes it through `failed()`/`error()`. The iterator is single-pass; the
  postfix increment proxy owns the previous `stream_document`.
- `position()` is the byte position after the last consumed document/framing.
- `rebind_input(new_input)` updates the borrowed stream view after relocating
  backing storage; it also rebinds the current document when present. The new
  input must preserve stream layout.
- Framing errors use path `/<next-document-index>` and located line/column in
  the full input. Document parse errors are offset-rebased to the full stream,
  located against the full input, and path-prefixed `/<document-index>...`.
  Framing messages include:
  - `expected whitespace between JSON values` (whitespace_delimited)
  - `expected newline after JSON value`, `unexpected newline inside
    newline_delimited document` (newline_delimited)
  - `expected ',' between JSON values`, `unexpected end of input after ','`
    (comma_delimited)
  - `'['` start errors, `expected ',' or ']' in comma_delimited_array stream`,
    `trailing comma in comma_delimited_array stream`, `trailing data after
    comma_delimited_array`
  - `expected record separator (0x1E) before JSON text`,
    `unexpected end of input after record separator`,
    `expected JSON value after record separator`
  - `expected JSON value`, `unknown stream format` (custom)

## `class owning_document_stream`

Owning counterpart of `document_stream`. The input string is kept in shared
move-stable heap storage, so views and stream documents remain valid across
moves of the owning stream. Yielded stream documents retain a shared reference
to the owning stream's input storage; they therefore survive move construction
and move-assignment overwrites of the owning stream, and remain valid if the
owning stream is destroyed while they are still alive.

```cpp
class owning_document_stream {
 public:
  owning_document_stream() = default;
  explicit owning_document_stream(std::string input,
                                  const stream_options& options = {});
  owning_document_stream(owning_document_stream&&) noexcept = default;
  owning_document_stream& operator=(owning_document_stream&&) noexcept;
  owning_document_stream(const owning_document_stream&) = delete;
  owning_document_stream& operator=(const owning_document_stream&) = delete;

  std::string_view input() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  document_stream& stream() noexcept;
  const document_stream& stream() const noexcept;
  document_stream::iterator begin();
  document_stream::iterator end() const noexcept;
  document_stream::next_type next();
  bool at_end() const noexcept;
  bool failed() const noexcept;
  const engine::error* error() const noexcept;
  const stream_options& options() const noexcept;
};
```

- Default-constructed owning stream has empty input and no error.
- `input()`/`size()`/`empty()` refer to the owned input. `stream()` exposes the
  underlying borrowing stream; `begin`/`end`/`next`/`at_end`/`failed`/
  `error`/`options` forward to it.
- Move assignment transfers both storage and stream state. Previously yielded
  documents from the overwritten target keep the target's old input storage
  alive through their shared reference, so their `source()`, `document()`, and
  views remain valid.

## Free functions

```cpp
document_stream parse_many(std::string_view input,
                           const stream_options& options = {});
document_stream parse_many(
    std::string_view input, stream_format format,
    const engine::format::parse_options& value_options = {});

owning_document_stream parse_many_owning(
    std::string input, const stream_options& options = {});
owning_document_stream parse_many_owning(
    std::string input, stream_format format,
    const engine::format::parse_options& value_options = {});

template <class T>
engine::result<std::vector<T>> parse_many_typed(
    std::string_view input, const stream_options& options = {});
template <class T>
engine::result<std::vector<T>> parse_many_typed(
    std::string_view input, stream_format format,
    const engine::format::parse_options& value_options = {});
```

- `parse_many` borrows input; `parse_many_owning` owns it. The
  `stream_format` overloads populate `stream_options` from the format and value
  options.
- `parse_many_typed<T>` collects all documents as `T` using each document's
  `get<T>()`. It `static_assert`s that `T` does not contain `std::string_view`
  members because sliced documents are temporary. The first framing, parse, or
  conversion error is returned with the same paths/offsets as stream access.

## Aliases in `reflect::json`

```cpp
using stream::document_stream;
using stream::owning_document_stream;
using stream::parse_many;
using stream::parse_many_owning;
using stream::parse_many_typed;
using stream::stream_document;
using stream::stream_format;
using stream::stream_options;
```

## Ownership and thread safety

- Borrowing streams require the input to stay alive and unmoved; use
  `rebind_input` only after relocating storage with identical contents/layout,
  or use `owning_document_stream`.
- A stream object is mutable single-pass state; do not call `next()`/advance
  iterators concurrently from multiple threads on the same stream. Separate
  streams and parsed documents are independent. For borrowing streams and
  `parse_many`, string views and documents refer to the caller-owned input;
  keep it alive and unmoved for their lifetime. For owning streams,
  `stream_document` objects and the owning stream share ownership of the input
  storage, so returned views stay valid while their document (or the owning
  stream) remains alive; string_views returned by value still must not outlive
  both the source `stream_document` and the owning stream's shared input.

## Module ABI and class layout

Stream classes embed on-demand document state, so they follow the project
[module ABI and layout policy](../../architecture.md#module-abi-and-layout-policy)
and are not binary-layout-stable:

- `stream_document` embeds `ondemand::document` and, for documents from an
  owning stream, a shared input ownership handle, so a layout change to
  `ondemand::document` (including its shared tape-control metadata) or the
  shared input ownership field changes `stream_document`; handles obtained
  from a stream document retain that shared control like other on-demand
  handles.
- `document_stream` stores `std::optional<stream_document>`, and
  `owning_document_stream` embeds `document_stream`; both inherit those layout
  changes transitively.

The positional-cache update (PR #311) changed `ondemand::document` and
therefore changed the layouts of all three stream classes; later internal cache
additions to `ondemand::document` change them again. Exact sizes and
alignments are intentionally not recorded because they are not contract.
Consumers must rebuild BMIs and object files against matching Reflect sources,
compiler, standard library, and build flags; do not mix prebuilt artifacts
across Reflect revisions or treat observed `sizeof` or `alignof` values as
compatibility promises.
