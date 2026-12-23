# Errors, options, and diagnostics

## Error handling model

Fallible operations return `reflect::engine::result<T>`, an alias for
`std::expected<T, reflect::engine::error>`. `error` contains:

- `offset`: byte offset in the original input
- `message`: human-readable diagnostic
- `code`: `reflect::engine::error_code` (default `syntax`), with
  `error_code_name(code)` returning its name
- `line`, `column`: 1-based location filled on the error path by
  `reflect::engine::locate_error` (0 when not located; columns count bytes)
- `path`: pointer-like field/index path such as `/address/zip` or `/scores/1`,
  with `~0` escaping `~` and `~1` escaping `/`

```cpp
#include <cstdio>
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input = R"({"name":})";
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, parsed.error()));
    return 1;
  }
  return 0;
}
```

`format_error(input, error)` renders `line L, column C (byte B): message`,
appends ` at <path>` when a path is known, and adds the source line with a
caret. If line/column were not located (for example a DOM conversion error
with `offset == 0`), it falls back to `byte B: message` and still shows the
path.

The error codes are `syntax`, `unexpected_eof`, `invalid_literal`,
`invalid_string`, `invalid_escape`, `invalid_utf8`, `invalid_number`,
`number_out_of_range`, `max_depth`, `trailing_data`, `type_mismatch`,
`missing_key`, `missing_field`, `unknown_field`, `duplicate_key`,
`out_of_range`, `invalid_pointer`, `conflict`, and `custom`. `unknown_field`
is reserved for schema extensions; current reflection ignores unknown object
fields. Parser, scanner, lexer, on-demand, clean, and reflection paths
populate codes; parser, scanner, on-demand, and clean errors locate line and
column against the input, while DOM reflection and DOM checked getters
populate paths with offset 0 and line/column 0 because DOM nodes do not retain
source offsets.

The legacy `error{offset, message}` constructor still works; it leaves `code`
as `syntax` and `path` empty. Malformed input never throws. Checked accessors
(`get<T>()`, `get<int64_t>()`, `get_path<T>()`, ...) return `result`; unchecked
convenience accessors (`as_int64()`, `as_string()`, ...) return zero/empty on
mismatch.

### Error location by layer

- Parser, scanner, on-demand, clean parse/serialization errors, patch textual
  parse, and stream errors locate byte offset, line, and column against the
  source input. Clean `merge` conflicts are semantic errors and carry offset
  0/line 0/column 0 with the conflict path.
- DOM checked getters, DOM reflection conversion, and JSON Patch semantic
  operation failures have offset/line/column 0 and carry a populated `path`;
  DOM parity free helpers (`get_array`, `get_object`, `get_bool`, `get_int64`,
  `get_double`, `get_string`, `count_elements`) always report an empty path.
- Stream document errors are offset-rebased to the full stream input and
  prefixed with the document index (`/<index>...`); framing errors use
  `/<next-document-index>`.
- File I/O helpers use `error_code::custom` with a descriptive message for
  filesystem failures; JSON parse errors from `parse_file` remain parser
  errors unchanged.

Diagnostics from parser, scanner, on-demand, and clean paths include
1-based line and column. `locate_error` only fills location when `line == 0`,
clamps offsets past the end of input to `input.size()`, and counts columns in
bytes from the start of the line; only `\n` starts a new line.

## Parse options and duplicate policies

`reflect::json::parse_options` is an alias for
`reflect::engine::format::parse_options`:

```cpp
struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  reflect::engine::format::duplicate_keys duplicates =
      reflect::engine::format::duplicate_keys::last_wins;
};
```

`max_depth` is clamped to `reflect::engine::format::hard_max_depth` (4096) by
all frontends and by `json::builder`, so a huge limit cannot exhaust the call
stack. The recursive DOM parser (used by `parser::parse` and by
reflection/on-demand typed fallbacks that materialize a DOM) additionally caps
container nesting at 1024 for stack safety and reports `max_depth` beyond that;
the scanner-backed on-demand `document::parse`/`parse`, scanner, stream,
builder, and direct typed reader paths enforce the 4096 clamp. The `clean`
functions (`minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`,
`shape`) take no `parse_options` and use the default limit of 512 nesting.
`parse_options` defaults to `duplicates = last_wins`; the fluent
`json::builder` has a separate `builder_options` whose default is `reject`.

`duplicate_keys` has three policies:

- `last_wins` (default): the last value wins and keeps the first key position.
- `first_wins`: the first value and position win.
- `reject`: parsing fails with `duplicate_key` at the duplicate key offset.

```cpp
#include <string>
import reflect;

int main() {
  const std::string input = R"({"a":1,"a":2})";
  reflect::json::parse_options options;
  options.duplicates = reflect::engine::format::duplicate_keys::reject;
  options.max_depth = 64;
  options.allow_trailing = false;
  options.validate_utf8 = true;

  auto strict = reflect::json::parse(input, options);
  if (strict) {
    return 1;
  }
  return strict.error().code == reflect::engine::error_code::duplicate_key
             ? 0
             : 1;
}
```

The same options are accepted by `reflect::json::parse`, `parse<T>`,
`reflect::json::ondemand::parse`, `ondemand::parse<T>`,
`ondemand::document::parse`, the `parse_owning(input, parse_options)`
overload, and `reflect::json::scanner::build`. DOM and on-demand lookups
resolve duplicates according to the selected policy; object iteration
on-demand still sees the original members in source order. Setting
`validate_utf8 = false` disables validation of raw bytes inside strings only;
`\u` escapes and surrogate pairs are still validated strictly.
`allow_trailing = true` accepts extra bytes after the first complete JSON
value.

## Exceptions, threads, and limits

- Normal APIs do not throw for malformed input; errors are returned in
  `std::expected`. One documented exception: serializing an enum value that is
  not listed in its `reflect_enum` table through `engine::to_document` /
  `reflect::json::stringify` throws `std::invalid_argument`; the fluent
  `json::builder::value` catches conversion exceptions and latches an error
  value instead.
- Benchmark comparison code may use third-party exceptions internally; that is
  outside the Reflect library.
- Default parser depth limit is 512 (`parse_options::max_depth`), clamped to
  `engine::format::hard_max_depth` (4096). Scanner input size is capped by
  32-bit byte offsets. Duplicate-key policy defaults to last-value-wins with
  first position and is configurable with `parse_options::duplicates`. Trailing
  data is rejected unless `allow_trailing = true`. Raw string bytes are UTF-8
  validated unless `validate_utf8 = false` (escape validation always remains
  strict).
- `reflect.simd` dispatch override is process-global; tests restore/clear it.
- Documents and tapes are move-only; values/views are lightweight handles, not
  owning values.
- `reflect.json.clean` intentionally provides no heuristic repair or lenient
  fix mode; every operation validates strict JSON and returns an error value on
  malformed input.
