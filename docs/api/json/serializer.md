# `reflect.json.serializer` API reference

Module: `reflect.json.serializer` (`import reflect.json.serializer;`).
Namespace: `reflect::json`. Experimental project API.

The serializer renders engine documents, engine values, and supported C++
values as JSON.

## `write_options`

```cpp
struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;
  bool escape_non_ascii = false;
  bool trailing_newline = false;
};

inline constexpr std::size_t max_pretty_indent = 65536U;
```

- `pretty`: when false, emit compact JSON. When true, emit newline-separated
  indented output: each member/element starts on a new line with
  `indent * depth` spaces; objects use `"key": value` (one space after the
  colon); empty containers stay `{}`/`[]`; a scalar root is emitted as-is.
- `indent`: spaces per pretty-printing depth level. `0` emits newlines with no
  indentation spaces. When `pretty` is true, `indent` must not exceed
  `max_pretty_indent` (65536); larger values throw `std::invalid_argument`
  with message `write_options::indent exceeds maximum supported value`.
  `stringify_to` validates options before clearing `out`. If indentation
  multiplication overflows `std::size_t`, the serializer throws
  `std::length_error` with message `indentation size overflow`. When `pretty`
  is false, `indent` is ignored.
- `sort_keys`: sort object keys recursively by decoded UTF-8 byte order
  (unsigned byte comparison); stable for duplicate keys.
- `escape_non_ascii`: emit non-ASCII code points as lowercase `\uXXXX`
  escapes, with surrogate pairs above `U+FFFF`. Invalid UTF-8 bytes are each
  escaped as `\u00XX` using the byte value. When false, valid non-ASCII UTF-8
  bytes are passed through raw. This field is the counterpart of
  `clean::canonical_options::ascii_only`; a future breaking rename of
  `ascii_only` to `escape_non_ascii` is planned with migration
  `.ascii_only = true` -> `.escape_non_ascii = true`, but the field is not
  renamed in this API.
- `trailing_newline`: append one `\n` at the end of the output.

## Functions

```cpp
engine::result<void> validate_write_options(const write_options& options);
std::string stringify(const engine::document& doc,
                      const write_options& options = {});
std::string stringify(const engine::value& root,
                      const write_options& options = {});
void stringify_to(std::string& out, const engine::document& doc,
                  const write_options& options = {});
void stringify_to(std::string& out, const engine::value& root,
                  const write_options& options = {});

template <class T>
std::string stringify(const T& input, const write_options& options = {});
template <class T>
void stringify_to(std::string& out, const T& input,
                  const write_options& options = {});
template <class T>
engine::result<std::string> try_stringify(
    const T& input, const write_options& options = {});
```

- `validate_write_options(options)` validates options without serializing.
  When `pretty` is true and `indent > max_pretty_indent`, it returns
  `out_of_range` at offset 0, line 0, and column 0 with an empty path and
  message `write_options::indent exceeds maximum supported value`, matching
  the error returned by `try_stringify` and the bound enforced by the throwing
  serializers. All other option values succeed; `indent` is ignored when
  `pretty` is false. `clean::pretty` validates its separate `pretty_options`
  with the same code, zero location, and bound, using message
  `indent exceeds maximum supported value`. Callers that need a fallible
  file-write path can call `validate_write_options(options)`, then either
  `try_stringify(value, options)` (for supported typed values) or
  `stringify(doc_or_value, options)` followed by `io::write_text_file`; the
  existing `io::write_file` signatures remain unchanged and continue to
  propagate the serializer exception.
- `stringify(document)` serializes the root; a default-constructed document
  serializes as `null`.
- `stringify(value)` serializes the value view; an invalid/default handle
  serializes as `null` (an invalid view reports `kind::null_value`).
- `stringify_to` clears `out`, reserves capacity for the expected output, and
  reuses the `std::string`'s allocation. On success `out` contains only the
  serialized document/value. It does not preserve any previous content.
  When `out` aliases any reachable `std::string` or `std::string_view` inside
  `input` (including container elements, reflected struct members, nested
  containers and maps), `stringify_to` serializes through a temporary buffer
  and assigns the result, producing the same bytes as `stringify(input)`
  without observing the cleared buffer in the input.
- `stringify(const T&)` and `stringify_to(out, const T&)` support the same
  value categories as engine reflection: `bool`, integrals, floating point,
  `std::string`/`std::string_view`, `std::optional`, `std::vector` (including
  `vector<bool>`), `std::array`, `std::pair`, `std::tuple`, string-keyed
  `std::map`/`std::unordered_map`, enums (numeric or `reflect_enum`), and
  `reflect_fields` types (optionally with `reflect_bases`).
- `try_stringify(const T&, options)` is the additive fallible counterpart to
  `stringify<T>`. It produces the same bytes as `stringify<T>` on valid input,
  and returns `engine::result<std::string>` errors instead of throwing for
  unlisted `reflect_enum` values (`type_mismatch`,
  `enum value is not listed in reflect_enum`), container nesting beyond
  `engine::reflection_max_depth` (`max_depth`, `maximum nesting depth
  exceeded`), and oversized pretty indentation (`out_of_range`,
  `write_options::indent exceeds maximum supported value`). Conversion errors
  preserve the field/index message prefixes and paths of
  `engine::try_to_document`; allocation failures can still propagate as
  `std::bad_alloc`. Error selection follows the same deterministic traversal
  order as serialization, including sorted keys for `std::unordered_map`.
- Every call uses local buffers; the serializer has no shared mutable state.

## Encoding rules

- Strings: `"` and `\` are escaped; `\b`, `\f`, `\n`, `\r`, `\t` use short
  escapes; other bytes below `0x20` use lowercase `\u00xx`. `/` is not escaped.
  UTF-8 bytes are passed through unless `escape_non_ascii` is true.
- Numbers:
  - Integers are emitted in decimal. A parsed integer `-0` stored as integer
    zero emits `0`.
  - Floating values are emitted with the deterministic shortest round-trip
    formatter (`reflect.json.float_format`). Floating negative zero emits `-0`;
    non-finite doubles emit `null`. Integral double values emit their shortest
    spell (for example `1.0` parses as double 1 and emits `1`).
  - The serializer normalizes spellings; it does not preserve source lexemes
    such as `1.0`, `1e+2`, or `\u00e9`. Use `clean::minify` or `clean::pretty`
    for lexeme-preserving formatting.
- Object member order is preserved unless `sort_keys` is true. Duplicate
  members in a low-level document are emitted in order unless the document was
  produced by a duplicate-resolving parser.
- Non-finite floating values from low-level documents serialize as `null`.

## Typed fast path and fallbacks

For `stringify(const T&)` and `stringify_to(out, const T&)`:

- When `T` is supported by the flat typed serializer, the serializer writes
  directly from the C++ value without creating an intermediate
  `engine::document` in two cases: all `write_options` are at their defaults
  (`pretty == false`, `indent == 2`, `sort_keys == false`,
  `escape_non_ascii == false`, `trailing_newline == false`), or `pretty` is
  true with `sort_keys` false (the direct typed pretty writer honors
  non-default `indent`, `trailing_newline`, and `escape_non_ascii`). The flat
  typed serializer supports `bool`, integrals, floating point, `std::string`/
  `std::string_view`, `std::optional`, `std::vector`/`std::array`/`std::pair`/
  `std::tuple`, string-keyed `std::map`/`std::unordered_map`, enums, and flat
  `reflect_fields` types whose members are supported. Types with
  `reflect_bases` are deliberately excluded from the flat path and use the DOM
  path, preserving inherited field order.
- All typed paths validate `write_options` before writing. When `pretty` is
  true and `indent` exceeds `max_pretty_indent`, `stringify` and `stringify_to`
  throw `std::invalid_argument` with message
  `write_options::indent exceeds maximum supported value`, and `stringify_to`
  leaves `out` unchanged.
- Other non-default `write_options` combinations (compact output with any
  non-default option, or `sort_keys == true`), unsupported direct types, and
  `reflect_bases` types use `engine::to_document(input)` followed by DOM
  serialization. This preserves the same value encoding (non-finite floating
  values become `null`, unsigned integers above `INT64_MAX` become finite
  doubles converted to JSON numbers, unordered maps are sorted by key bytes,
  and map order is preserved).
- Enum values with a `reflect_enum` table must be listed. An unlisted enum
  value throws `std::invalid_argument` with message
  `enum value is not listed in reflect_enum` in both the direct typed path and
  the DOM conversion path.
- A reflected value whose container nesting exceeds
  `engine::reflection_max_depth` (4096) throws `std::length_error` with
  message `maximum nesting depth exceeded` when serialization uses the
  `to_document` conversion path. The same exception propagates from
  `stringify_to`.
- `stringify_to` validates `write_options` and enum tables before clearing
  `out` on the direct paths and builds the document before clearing `out` on
  the DOM path, so `out` is not partially overwritten when an option, enum, or
  depth exception is thrown.
- Allocation failures can propagate as `std::bad_alloc`.

## Ownership and threading

`stringify` returns a new string. `stringify_to` owns only the output buffer
provided by the caller and may retain its capacity after clearing. Inputs are
read-only; concurrent serialization of immutable documents or separate values
is safe. Typed enum table caches are function-local statics initialized in a
thread-safe manner.

## Number formatting

Finite numbers are emitted as shortest round-trip JSON numbers without
allocations or locale dependence. Typed `float` values use binary32 shortest
formatting rather than being promoted to `double`, so `float{0.1}` emits `0.1`
while a DOM number (`double`) emits `0.1` from binary64 rules. Negative zero
keeps its sign (`-0`), and non-finite `float`/`double`/`long double` values
serialize as `null`. The `reflect.json.float_format` module exposes the
underlying fixed-buffer primitives.
