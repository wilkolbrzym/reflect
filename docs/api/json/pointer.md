# `reflect.json.pointer` API reference

Module: `reflect.json.pointer` (`import reflect.json.pointer;`). Namespace:
`reflect::json::pointer`. Experimental project API.

Deterministic JSON Pointer (RFC 6901) token and lookup API for
`engine::document` and `engine::value`. It parses and formats reference-token
sequences and resolves pointers with exact, documented errors. The module
imports only `reflect.engine`; it does not parse JSON text.

## Types and functions

```cpp
using token_sequence = std::vector<std::string>;

engine::result<token_sequence> parse(std::string_view pointer);
std::string format(const token_sequence& tokens);

engine::result<engine::value> resolve(const engine::value& root,
                                      std::string_view pointer);
engine::result<engine::value> resolve(const engine::document& doc,
                                      std::string_view pointer);

std::optional<engine::value> find(const engine::value& root,
                                  std::string_view pointer);
std::optional<engine::value> find(const engine::document& doc,
                                  std::string_view pointer);

bool contains(const engine::value& root, std::string_view pointer);
bool contains(const engine::document& doc, std::string_view pointer);

engine::result<engine::document> set(const engine::value& root,
                                     std::string_view pointer,
                                     const engine::value& replacement);
engine::result<engine::document> set(const engine::document& doc,
                                     std::string_view pointer,
                                     const engine::value& replacement);
engine::result<engine::document> set(const engine::value& root,
                                     const token_sequence& tokens,
                                     const engine::value& replacement);
engine::result<engine::document> set(const engine::document& doc,
                                     const token_sequence& tokens,
                                     const engine::value& replacement);
```

`format` accepts a `token_sequence` (including an initializer list of
`std::string` values). The document overloads forward to the document root.

## Pointer syntax (`parse`)

- `parse` validates pointer syntax and splits the pointer into decoded
  reference tokens.
- `""` is the whole document and yields an empty token sequence.
- A nonempty pointer must start with `/`; otherwise `invalid_pointer` with
  message `pointer must start with '/'` and the raw pointer bytes in `path`.
- Tokens are separated by unescaped `/`. Empty tokens are preserved: `/`
  yields one empty token, `//` yields two empty tokens, and `/a/` yields `"a"`
  followed by an empty token.
- Escapes decode left to right within each token: `~1` becomes `/`, `~0`
  becomes `~`, and `~01` becomes `~1` (not `/`). A trailing `~` or `~`
  followed by any byte other than `0` or `1` reports `invalid_pointer` with
  message `invalid pointer escape` and the raw pointer bytes in `path`.
- Pointer strings are byte sequences. UTF-8 bytes and embedded NUL bytes are
  copied unchanged and are not validated or rejected. All other bytes are also
  preserved, including bytes inside object keys and messages.
- `parse` does not classify numeric-looking tokens as array indices or object
  keys and performs no numeric parsing or range checks.
- `parse` errors have `offset = 0`, `line = 0`, `column = 0`, and `path` equal
  to the raw pointer string (including embedded NUL bytes with their full
  length).

Invalid escapes are validated across the pointer syntax before any traversal
during `resolve`. Syntax validation order is: root validity, then leading `/`,
then `~` escapes, then traversal.

## Pointer formatting (`format`)

- Each token is prefixed with `/`; `~` is escaped as `~0` and `/` is escaped
  as `~1`. All other bytes, including UTF-8 and embedded NUL, are copied
  unchanged.
- An empty token sequence formats to `""`. One empty token formats to `/`;
  `{"a", ""}` formats to `/a/`; `{"a/b", "m~n"}` formats to `/a~1b/m~0n`.
- Round-trip properties: for every token sequence,
  `parse(format(tokens))` returns the same tokens; for every valid pointer,
  `format(parse(pointer))` returns the same pointer bytes. Formatting is
  deterministic and allocates only its output string.

## Resolution contract (`resolve`)

- An invalid root handle (default-constructed `engine::value` or default
  `engine::document`, or a failed handle) fails before pointer syntax
  validation and before the empty-pointer shortcut with `missing_key`, message
  `invalid root value`, and the raw pointer in `path`.
- On a valid root, `""` returns the root itself. A root scalar is only
  reachable with the empty pointer; any nonempty pointer fails when the first
  token is traversed.
- Pointer syntax is validated by `parse` before traversal, so an invalid
  escape anywhere in the pointer reports `invalid_pointer` with message
  `invalid pointer escape` even when an earlier token would fail resolution.
- Object tokens are matched as exact decoded byte keys against
  `engine::value::find`. Numeric-looking tokens remain exact object keys when
  the current value is an object: `/0`, `/01`, `/-`, `/+1`, `/1e2`, `/` and
  arbitrarily large digit strings all select object members with those exact
  keys.
- Array tokens use the RFC 6901 index grammar: `0` or a nonzero ASCII digit
  followed by ASCII digits. Leading zeros (`01`, `00`), signs (`+1`, `-1`),
  `-`, empty tokens, non-digit bytes, and values that overflow `std::size_t`
  report `invalid_pointer` with message `invalid array index in pointer`.
  A syntactically valid index greater than or equal to the array size reports
  `out_of_range` with message `array index out of range`.
- Traversing from a non-container (`null`, boolean, number, or string) reports
  `type_mismatch` with message `pointer step into scalar value`.
- Duplicate object keys follow the engine representation. `engine::value::find`
  returns the first stored member with the key, so a low-level builder
  document with duplicate members resolves to the first stored member's value.
  DOM documents parsed with the default `last_wins` policy retain one member
  at the key's first position holding the last value, so resolution returns
  that value; `first_wins` retains the first value. Pointer resolution adds no
  duplicate policy of its own.

Resolution error table (all errors have `offset = 0`, `line = 0`,
`column = 0`, and `path` equal to the raw pointer bytes):

| Condition | `code` | `message` |
| --- | --- | --- |
| Invalid root handle (checked first) | `missing_key` | `invalid root value` |
| Nonempty pointer does not start with `/` | `invalid_pointer` | `pointer must start with '/'` |
| Invalid `~` escape anywhere in pointer | `invalid_pointer` | `invalid pointer escape` |
| Object member absent | `missing_key` | `missing key '<decoded key>'` |
| Invalid or overflowing array index token | `invalid_pointer` | `invalid array index in pointer` |
| Array index at or beyond array size | `out_of_range` | `array index out of range` |
| Token traversed through a scalar | `type_mismatch` | `pointer step into scalar value` |

The decoded key in a missing-key message is inserted verbatim, including empty
keys, `/`, `~`, UTF-8 bytes, and embedded NUL bytes; the path remains the raw
pointer. Resolution is iterative over the decoded token sequence, so deeply
nested documents and long pointers do not grow the call stack.

## `find` and `contains`

- `find` returns the resolved `engine::value` view or `std::nullopt`. It
  returns `nullopt` for every failure covered by `resolve`: invalid root,
  invalid pointer syntax, missing member, invalid/out-of-range array index,
  and scalar traversal. A JSON `null` target is a valid value handle and
  returns an engaged optional; callers distinguish it with `value::is_null()`.
- `contains` returns `true` exactly when `resolve` succeeds (`find` returns an
  engaged optional) and `false` otherwise. Neither helper exposes error
  details; use `resolve` when diagnostics are needed.
- The `engine::document` overloads forward to `doc.root()`, so a
  default-constructed document behaves like an invalid value handle.

## Setter (`set`)

- `set` deep-copies the root value into a new `engine::document` and replaces
  the value addressed by the pointer or decoded token sequence. The source
  document and value are never modified.
- Root handling matches resolution: the empty pointer or empty token sequence
  replaces the whole document root (including a scalar root). A nonempty
  pointer on a scalar root reports `type_mismatch` with message
  `pointer step into scalar value` after syntax validation.
- The target must already exist. Missing object keys, invalid or
  out-of-range array indices, scalar traversal, invalid escapes, and malformed
  leading-token syntax report the same codes, messages, and zero-location
  diagnostics as `resolve`. The document/value pointer overloads put the raw
  pointer bytes in `path`; token-sequence overloads put `format(tokens)` in
  `path`.
- Validation order is root validity, pointer syntax (for the pointer
  overload), traversal, then replacement validity. An invalid replacement
  handle reports `type_mismatch` with message `invalid replacement value` and
  `path` equal to the pointer or formatted token sequence.
- Object lookup matches resolution: the first stored member with the decoded
  key is replaced. Duplicate members after it and member order are preserved,
  so a low-level duplicate-key document keeps all stored members while
  `resolve` observes the updated first match; parsed documents keep their
  configured duplicate policy.
- Array tokens use the RFC 6901 grammar and update existing elements only;
  index `size` is `out_of_range` and `-` is invalid.
- Setter errors use `offset = line = column = 0` and do not include located
  source positions.

## Ownership, lifetime, and thread safety

- Pointer strings and token sequences are read-only inputs. `parse` and
  `format` return owning results. `resolve` and `find` return lightweight
  `engine::value` views valid while the owning `engine::document` stays alive
  and unmodified; `contains` performs a lookup without retaining state.
- Functions use local state only and are safe to call concurrently on separate
  inputs and on the same immutable document.
- Malformed pointers and failed lookups return errors or `nullopt`/`false`;
  allocation failures can propagate as `std::bad_alloc`.

## Relationship to other pointer APIs

`reflect.json.reflect` exposes checked pointer lookup (`find_path`/`get_path`)
with the same RFC 6901 pointer syntax and the same error codes and messages.
This module adds explicit token-sequence parse/format functions plus
`find`/`contains` helpers in the dedicated `reflect::json::pointer` namespace.
`reflect.json.patch` uses the same pointer grammar for RFC 6902 `path` and
`from` fields.

`reflect.json.ondemand` imports this module and reuses its token validation and
decoding walker, token escaping, array index parsing, and error constructors
for its own `resolve`/`find`/`contains` overloads over on-demand values and
documents. Those queries return the same codes, messages, raw-pointer `path`,
and zero-location diagnostics without materializing a DOM while leaving
on-demand `at`/`get_path` located diagnostics unchanged.
