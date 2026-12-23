# `reflect.json.lexer` API reference

Module: `reflect.json.lexer` (`import reflect.json.lexer;`). Namespace:
`reflect::json::lexer`. Experimental project API.

The lexer module provides a low-level cursor API for scalar scanning. It is
kept for compatibility and differential tests; the parser and other JSON
frontends use it for fallback/error paths. It is not exported by the
`reflect.json` umbrella; import `reflect.json.lexer` directly.

## `token_kind`

```cpp
enum class token_kind : std::uint8_t {
  end_of_input,
  null_value,
  boolean,
  number,
  string,
  array_begin,
  array_end,
  object_begin,
  object_end,
};
```

Compatibility token classification enum exposed by the module. The cursor API
below does not return `token_kind` values; higher-level tokenizers map cursor
results to these kinds.

## `cursor`

```cpp
struct cursor {
  std::string_view input;
  std::size_t pos = 0;
  bool validate_utf8 = true;

  bool eof() const noexcept;
  char peek() const noexcept;
  void skip_whitespace() noexcept;
  bool consume_literal(std::string_view literal) noexcept;
  bool scan_string(std::string& out, engine::error& err);
  bool scan_number(std::string_view& raw, engine::error& err);
};
```

- `input` / `pos`: borrowed input view and current byte position.
- `validate_utf8` (default `true`): controls raw non-ASCII UTF-8 validation in
  `scan_string`. Escape and surrogate validation always remain strict.
- `eof()`: `pos >= input.size()`. `peek()`: returns the byte at `pos`, or
  `'\0'` at end of input (without advancing).
- `skip_whitespace()`: advances `pos` past JSON whitespace (`0x20`, `\t`,
  `\n`, `\r`); never fails, leaves `pos` at `input.size()` if all remaining
  bytes are whitespace.
- `consume_literal(literal)`: if the bytes at `pos` exactly match `literal`,
  advances by its length and returns true; otherwise leaves `pos` unchanged
  and returns false. It does not set an error.
- `scan_string(out, err)`: assumes `input[pos] == '"'`. Decodes the string
  (including escapes, surrogate pairs, and UTF-8 per `validate_utf8`) into
  `out` and advances past the closing quote on success. On failure it restores
  `out` to its original size, leaves `pos` unchanged, fills `err` with
  `offset`, `message`, `code`, and locates 1-based `line`/`column`. Error codes:
  - `invalid_escape`: invalid escape sequence, invalid/incomplete unicode
    escape, unpaired high/low surrogate.
  - `invalid_string`: unterminated string, control character in string.
  - `invalid_utf8`: invalid UTF-8 sequence.
  - `syntax`: `expected string` when the cursor is not at a quote.
- `scan_number(raw, err)`: scans a JSON number lexeme at `pos` into `raw` and
  advances past it on success. On failure leaves `pos` unchanged and fills
  `err` with `offset`, `message`, `code`, and located `line`/`column`.
  - `invalid_number`: `invalid number`, `leading zero in number`,
    `expected digit in fraction`, `expected digit in exponent`.
  - It validates number grammar only; it does not enforce `double`/`int64`
    range (overflow/underflow is handled by higher layers).
- Error helpers reset `line`/`column` before locating, so reusing an `error`
  object does not keep stale locations. `err.path` is not populated or cleared
  by lexer errors.

## Ownership, reuse, and thread safety

- `cursor` stores a borrowed `std::string_view`; the caller must keep the input
  alive and unmodified while using the cursor. A cursor is a mutable
  single-thread object; independent cursors do not share state.
- `scan_string` overwrites/decodes into `out`; on failure any pre-existing
  prefix is preserved and newly appended bytes are rolled back.
