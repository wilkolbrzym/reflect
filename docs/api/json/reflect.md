# `reflect.json.reflect` API reference

Module: `reflect.json.reflect` (`import reflect.json.reflect;`). Namespace:
`reflect::json`. Experimental project API.

This module provides JSON aliases, typed `parse<T>`, checked DOM access,
pointer lookup, and DOM parity helpers. It also export-imports
`reflect.json.serializer`, so `write_options`, `stringify`, and `stringify_to`
are available through this module (see [serializer.md](serializer.md)).

## Aliases

```cpp
using parse_options = engine::format::parse_options;
using document = engine::document;
using value = engine::value;
```

## Parse entry points

```cpp
engine::result<engine::document> parse(std::string_view input);
engine::result<engine::document> parse(std::string_view input,
                                       const parse_options& options);

template <class T>
engine::result<T> parse(std::string_view input, const parse_options& options);
template <class T>
engine::result<T> parse(std::string_view input);
```

- Non-template `parse` forwards to `reflect.json.parser::parse`.
- `parse<T>` first attempts a direct typed read over the scanned tape, then
  falls back to `parser::parse` followed by `engine::from_document<T>`. Errors
  follow the parser/reflection contracts (byte offsets and located line/column
  for parse errors; conversion paths/codes for reflection errors). DOM numeric
  range policy applies (overflow and nonzero underflow rejection).
- `parse<T>` `static_assert`s that `T` does not contain `std::string_view`
  members (including inherited/nested members); use `std::string` or store
  views through a live document (`from_document<T>`/`get<T>`).
- `parse<T>(input)` uses default parse options.

## Typed conversion wrappers

```cpp
template <class T>
engine::document to_document(const T& input);
template <class T>
engine::result<engine::document> try_to_document(const T& input);
template <class T>
engine::result<T> from_document(const engine::document& doc);
template <class T>
engine::result<T> from_value(const engine::value& input);
```

These delegate to `reflect::engine`. See
[core/reflection.md](../core/reflection.md) for supported types, errors, and
the throwing `to_document` contract; use `try_to_document` when unlisted
`reflect_enum` values or depth failures must be returned as documented
`result` errors instead of exceptions.

## Checked DOM access

```cpp
template <class T>
engine::result<T> get(const engine::document& doc);
template <class T>
engine::result<T> get(const engine::value& input);
template <class T>
engine::result<T> get(const engine::value& input, std::string_view key);
template <class T>
engine::result<T> get(const engine::document& doc, std::string_view key);
```

- Root overloads delegate to `engine::from_document<T>` /
  `engine::from_value<T>`.
- Key overloads:
  - If the input is not an object: `type_mismatch`, message
    `expected object`, path `"/" + escaped_key`, offset/line/column 0.
  - If the key is absent: `missing_key`, message
    `missing key '<key>'`, path `"/" + escaped_key`, offset/line/column 0.
  - Conversion errors are prefixed with `"/" + escaped_key` (using `~0` for
    `~`, `~1` for `/`).
- DOM values do not retain token offsets, so these errors have zero location
  and a populated path.

## Pointer lookup

```cpp
engine::result<engine::value> find_path(const engine::value& root,
                                        std::string_view pointer);
engine::result<engine::value> find_path(const engine::document& doc,
                                        std::string_view pointer);

template <class T>
engine::result<T> get_path(const engine::value& root,
                           std::string_view pointer);
template <class T>
engine::result<T> get_path(const engine::document& doc,
                           std::string_view pointer);
```

Pointer rules (RFC 6901):

- An invalid root handle (default-constructed `engine::value`, default
  `engine::document` root, or failed unchecked lookup) fails before pointer
  validation and before the empty-pointer root shortcut with `missing_key`,
  message `invalid root value`, path = pointer, matching checked on-demand
  pointer lookup. `get_path<T>` surfaces this root error unchanged instead of
  a conversion error.
- `""` selects the whole document/value.
- A nonempty pointer must start with `/`; otherwise `invalid_pointer`, message
  `pointer must start with '/'`, path = pointer.
- All `~` escapes are pre-validated across the entire pointer before
  traversal; invalid escapes report `invalid_pointer`, message
  `invalid pointer escape`, path = pointer, even if an earlier step would fail.
  `~0` decodes to `~`, `~1` decodes to `/`; decode order is left to right.
- Array indices are decimal without leading zeros (`"0"` or nonzero digit
  followed by digits); leading zeros, signs, `-`, non-digits, and overflow
  report `invalid_pointer` with message `invalid array index in pointer`.
- Errors during traversal:
  - Missing object key: `missing_key`, message `missing key '<key>'`, path =
    pointer.
  - Array index beyond size: `out_of_range`, message `array index out of
    range`, path = pointer.
  - Stepping into a scalar: `type_mismatch`, message
    `pointer step into scalar value`, path = pointer.
- `get_path<T>` resolves the pointer, then converts; conversion failures keep
  the resolved error code/message and use `path = pointer + nested_path`
  (for example `/a/1`).
- All pointer/typed lookup errors created from DOM values have offset 0,
  line 0, column 0, and the pointer string in `path`.

## Pointer token helpers

```cpp
[[nodiscard]] inline std::string escape_pointer_token(std::string_view token);
[[nodiscard]] inline std::optional<std::string> unescape_pointer_token(
    std::string_view token);

template <class Tokens>
  requires std::ranges::contiguous_range<Tokens> &&
           std::convertible_to<std::ranges::range_value_t<Tokens>,
                               std::string_view>
[[nodiscard]] inline std::string build_pointer(const Tokens& tokens);
[[nodiscard]] inline std::string build_pointer(
    std::initializer_list<std::string_view> tokens);

[[nodiscard]] inline engine::result<std::vector<std::string>>
parse_pointer_tokens(std::string_view pointer);
```

- `escape_pointer_token` escapes one RFC 6901 reference token: `~` becomes
  `~0` and `/` becomes `~1`; all other bytes are copied unchanged. The empty
  token returns an empty string. Embedded NUL bytes and UTF-8 byte sequences
  are preserved without validation. Output is deterministic and allocation may
  throw `std::bad_alloc`.
- `unescape_pointer_token` decodes `~1` to `/` and `~0` to `~` left to right,
  so `~01` decodes to `~1`. A `~` followed by any byte other than `0` or `1`,
  including a trailing `~`, returns `std::nullopt`. Other bytes, including
  embedded NUL and UTF-8, are copied unchanged, and the empty token returns an
  empty string.
- `escape_pointer_token` and `unescape_pointer_token` are exact inverses for
  every byte string: `unescape_pointer_token(escape_pointer_token(token))`
  always equals `token`.
- `build_pointer` joins a sequence of reference tokens. It accepts any
  contiguous range whose elements convert to `std::string_view` (including
  `std::vector<std::string>`, `std::vector<std::string_view>`, `std::span`,
  and arrays) or an initializer list of `std::string_view`. Each token is
  escaped with `escape_pointer_token` and prefixed with `/`. An empty token
  sequence produces `""`; every nonempty token sequence produces a nonempty
  pointer starting with `/`. A single empty token produces `"/"`. Tokens may
  contain embedded NUL and UTF-8 bytes; all other bytes are preserved.
- `parse_pointer_tokens` splits a valid RFC 6901 pointer into decoded reference
  tokens. `""` yields an empty token vector. A nonempty pointer must start with
  `/`; otherwise the call returns `invalid_pointer`, message
  `pointer must start with '/'`, with the raw pointer in `path`. All `~`
  escapes are pre-validated across the whole pointer before splitting; a
  trailing `~` or `~` followed by any byte other than `0` or `1` returns
  `invalid_pointer`, message `invalid pointer escape`, with the raw pointer in
  `path`. Errors have offset/line/column 0.
- Splitting preserves empty tokens: `"/"` yields one empty token, `"/a/"`
  yields `"a"` and an empty token, and `"//"` yields two empty tokens. Escapes
  decode left to right (`~1` to `/`, `~0` to `~`, `~01` to `~1`), and other
  bytes, including embedded NUL and UTF-8, are copied unchanged.
- `parse_pointer_tokens` validates pointer syntax only. It does not classify
  numeric-looking tokens as array indices or object keys and performs no
  numeric parsing or range checks; token meaning is resolved only during
  lookup (`find_path`/`get_path`).
- Round-trip properties: for every token sequence, `parse_pointer_tokens` of
  `build_pointer(tokens)` returns the same token sequence; for every valid
  pointer, `build_pointer` of `parse_pointer_tokens(pointer)` returns the same
  pointer bytes.

## DOM parity helpers

Project-original helpers with simdjson-like accessor naming. Each checked
getter has a `(const engine::value&)` overload and a
`(const engine::document&)` overload that forwards to the document root.

```cpp
engine::result<engine::value> get_array(const engine::value&);
engine::result<engine::value> get_array(const engine::document&);

engine::result<engine::value> get_object(const engine::value&);
engine::result<engine::value> get_object(const engine::document&);

engine::result<bool> get_bool(const engine::value&);
engine::result<bool> get_bool(const engine::document&);

engine::result<std::int64_t> get_int64(const engine::value&);
engine::result<std::int64_t> get_int64(const engine::document&);

engine::result<double> get_double(const engine::value&);
engine::result<double> get_double(const engine::document&);

engine::result<std::string_view> get_string(const engine::value&);
engine::result<std::string_view> get_string(const engine::document&);

std::size_t count_elements(const engine::value&) noexcept;
std::size_t count_elements(const engine::document&) noexcept;
```

- Failures return `type_mismatch` with an empty path and messages:
  `expected array`, `expected object`, `expected boolean`, `expected integer`,
  `expected number`, `expected string`. Default/missing/out-of-range handles
  are null, so checked container helpers report `type_mismatch` on them.
- The container helpers `get_array` and `get_object` delegate to
  `engine::value::get_array`/`get_object`; their document overloads delegate to
  `engine::document::get_array`/`get_object` and return the checked
  `engine::value` handle.
- The scalar helpers `get_bool`, `get_int64`, `get_double`, and `get_string`
  delegate to `engine::value::get_bool`, `get_int64`, `get_double`, and
  `get_string`; their document overloads delegate to the matching
  `engine::document` forwarding accessors. `engine::value` and
  `engine::document` also provide reflection-independent narrow signed getters
  (`get_int32/16/8`), unsigned getters (`get_uint64/32/16/8`), and the
  predicates/`as_*` forwarding surface documented in
  [core/engine.md](../core/engine.md#class-value). Generic `get<T>()`,
  `get_path<T>()`, and typed conversion remain in this module because
  `reflect.engine` does not import `reflect.engine.reflection`.
- DOM nodes do not retain per-node source lexeme views, so there is no
  `get_raw_json_string`/`raw` equivalent in this layer; use `get_string`/
  `as_string` for decoded string content and the serializer for JSON text.
- `get_int64` requires `kind::integer`; integers stored as double are
  `type_mismatch`.
- `get_double` accepts any number (integer or floating) and returns its double
  value; non-finite values in low-level documents fail with
  `number_out_of_range`, message `number out of range`.
- `get_string` returns a view into live document storage; it remains valid
  while the owning document is alive.
- `count_elements` returns array/object arity and 0 for scalars (including
  strings).
- Errors created from DOM values have offset/line/column 0 and empty path.

## Ownership, lifetime, and thread safety

- Parsed documents own all storage. `get_string` and string_view conversion
  results borrow the live document and must not outlive it.
- `parse` and conversion calls use local state; concurrent read-only access to
  the same immutable document is safe when user reflection hooks are
  thread-safe. `parse<T>` direct extraction reads immutable input and writes
  only the returned value.
