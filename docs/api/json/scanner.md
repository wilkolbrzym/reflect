# `reflect.json.scanner` API reference

Module: `reflect.json.scanner` (`import reflect.json.scanner;`). Namespace:
`reflect::json::scanner`. Experimental project API.

The scanner performs strict syntax validation and builds a compact preorder
token tape. It is the validation core for the on-demand reader and the
`validate` layer, and is used by `clean::pretty`/`minify`/`canonical`.

## Constants and types

```cpp
inline constexpr std::size_t max_depth = 512;

enum class token_kind : std::uint8_t {
  null_value,
  false_value,
  true_value,
  number,
  string,
  string_escaped,
  array,
  object,
};

struct token {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t subtree_end = 0;
  std::uint32_t count = 0;
  token_kind kind = token_kind::null_value;

  bool is_container() const noexcept; // array or object
  bool is_string() const noexcept;    // string or string_escaped
};
```

- `max_depth` is the default nesting limit (`512`), matching
  `format::parse_options::max_depth`. Calls with explicit options use the
  passed options (clamped by `effective_max_depth`).
- Tape entries are in preorder. For scalars and strings, `begin..end` is the
  full lexeme (strings include the surrounding quotes). For containers,
  `begin..end` spans the matching brackets, `subtree_end` is one past the last
  token of the subtree, and `count` is the number of array elements or object
  members.

## `structural_index`

Move-only validated tape; default constructible.

```cpp
class structural_index {
 public:
  structural_index() = default;
  structural_index(const structural_index&) = delete;
  structural_index& operator=(const structural_index&) = delete;
  structural_index(structural_index&&) noexcept = default;
  structural_index& operator=(structural_index&&) noexcept = default;

  static engine::result<structural_index> build(
      std::string_view input,
      const engine::format::parse_options& options = {});
  static engine::result<structural_index> build_padded(
      std::string_view input,
      const engine::format::parse_options& options = {});

  const std::vector<token>& tokens() const noexcept;
  const token& at(std::size_t index) const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
};
```

- `build` validates one complete JSON text and returns its tape. It never reads
  past `input.size()` and requires no padding. The result owns the token
  vector; the input is not retained.
- `build_padded` validates the same JSON text but requires at least `64`
  readable bytes immediately after `input.size()` (at
  `input.data() + input.size()`). The padding contents may be any bytes and are
  ignored: full 64-byte tail loads may read them, but padding bits never
  participate in tokens, escapes, string/UTF-8/control validation, token
  bounds, nesting, duplicate checks, or diagnostics. With that precondition
  the result is identical to `build` on the same logical bytes, including token
  spans and error offset, message, code, line, column, and path. Inputs whose
  backing buffer does not provide the 64 readable bytes must use `build`.
- `at(index)` indexes `tokens()` without a bounds check; callers must keep
  `index < size()`. `empty()` means no tokens (for example a default-constructed
  index).
- `structural_index` is immutable after `build`; concurrent read access is
  safe.

## Free functions

```cpp
engine::result<structural_index> build(
    std::string_view input,
    const engine::format::parse_options& options = {});

engine::result<structural_index> build_padded(
    std::string_view input,
    const engine::format::parse_options& options = {});

engine::result<structural_index> scan_only(std::string_view input);
```

- `build` forwards to `structural_index::build`.
- `build_padded` forwards to `structural_index::build_padded` and has the same
  64-readable-byte padding precondition and identical observable results.
- `scan_only` is a compatibility alias for `build(input)` with default
  options; it never reads past `input.size()`.

## String helpers

```cpp
bool decode_string(std::string_view raw_body, std::size_t content_offset,
                   std::string& out, engine::error& error,
                   bool validate_utf8);
bool decode_string(std::string_view raw_body, std::size_t content_offset,
                   std::string& out, engine::error& error);

bool validate_string(std::string_view raw_body, std::size_t content_offset,
                     engine::error& error, bool validate_utf8);
bool validate_string(std::string_view raw_body, std::size_t content_offset,
                     engine::error& error);
```

- `raw_body` is the bytes between the quotes (without the quotes).
  `content_offset` is the absolute byte offset of the first body byte in the
  original input; error offsets are reported relative to that base.
- `decode_string` decodes escapes, surrogate pairs, and UTF-8 into `out`,
  appending to any existing content. On failure it rolls `out` back to its
  original size and returns false. The overload without `validate_utf8`
  defaults to `true`.
- `validate_string` performs the same validation without producing output.
  The overload without `validate_utf8` defaults to `true`.
- `validate_utf8` controls raw non-ASCII bytes only. `\u` escapes, surrogate
  pairs, and control-character rules remain strict. `\/` decodes to `/`.
- On failure, both set `error.offset`, `error.message`, and `error.code`
  (`invalid_escape`, `invalid_string`, `invalid_utf8`, or `syntax`). They do
  **not** call `engine::locate_error` and do not modify `error.line`,
  `error.column`, or `error.path`; use `error.offset` with `locate_error` or
  `format_error` over the full input if line/column are needed. On success,
  `error` is left unchanged.

## Validation contract

`structural_index::build` and `structural_index::build_padded` validate the
same contract; `build_padded` masks the 64 readable padding bytes out of every
decision and reports identical tokens and diagnostics:

`structural_index::build` validates:

- Strict RFC 8259 structure, separators, literals, and number grammar
  (leading zeros, fraction digits, exponent digits, no `+`/`.` start, no
  literals followed directly by identifier bytes).
- String escapes, `\uXXXX` hex digits, paired high/low surrogate handling,
  raw control-byte rejection, and raw UTF-8 when `validate_utf8` is true
  (overlong, surrogate, truncated, and out-of-range sequences rejected).
- Nesting depth against `effective_max_depth(options)`; exceeding it returns
  `max_depth` with message `maximum nesting depth exceeded`.
- Trailing data unless `options.allow_trailing` is true; with
  `allow_trailing`, the tape describes the first value and remaining bytes are
  ignored.
- Duplicate decoded object keys when `options.duplicates == reject` (the
  second key token is the error offset, message `duplicate object key`);
  `last_wins`/`first_wins` are accepted and the tape keeps all source tokens.
- Input larger than `std::uint32_t` offsets: `error_code::custom`, message
  `"input too large"`, offset 0, located line/column.

Errors are located with 1-based `line`/`column` and carry `code`. Number range
(overflow/non-finite/underflow) is **not** validated here: numbers are checked
for grammar only, so inputs such as `1e999` produce a valid number token.
Range checks belong to the DOM parser, checked on-demand accessors, typed
on-demand parsing, and canonicalization.

The scanner uses a fast SIMD/stage-2 path when possible (disabled for
`allow_trailing` and duplicate `reject`, and for very large inputs) and falls
back to the legacy tokenizer so errors keep exact offsets, messages, and error
precedence. The observable contract is identical.

`build` and `scan_only` use bounded tail classification and never read beyond
`input.size()`. `build_padded` uses full 64-byte window loads for the final
block and masks bits at or beyond the logical size before emitting events or
reporting errors. A truncated string, escape, literal, or UTF-8 sequence at the
logical end therefore fails exactly as in `build`, even when the padding bytes
look like quotes, backslashes, controls, or continuation bytes.

## Thread safety

`build`/`scan_only` use per-call state plus thread-local fast-path scratch
buffers, so concurrent calls are safe. `decode_string` and `validate_string`
operate only on caller-provided buffers and are reentrant. Returned
`structural_index` objects are immutable and safe for concurrent reading.
