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
column against the input, except clean `pretty` option-validation errors,
which are returned before input parsing with offset 0 and line/column 0. DOM
reflection and DOM checked getters populate paths with offset 0 and line/column
0 because DOM nodes do not retain source offsets. Reflection traversal reports
`max_depth` with message
`maximum nesting depth exceeded` beyond `reflect::engine::reflection_max_depth`
(4096), with offset 0, line/column 0, and a populated path.

The legacy `error{offset, message}` constructor still works; it leaves `code`
as `syntax` and `path` empty. Malformed input never throws. Checked accessors
(`get<T>()`, `get<int64_t>()`, `get_path<T>()`, ...) return `result`; unchecked
convenience accessors (`as_int64()`, `as_string()`, ...) return zero/empty on
mismatch.

### Error location by layer

- Parser, scanner, on-demand, clean parse/serialization errors, patch textual
  parse, and stream errors locate byte offset, line, and column against the
  source input. Clean `pretty` option-validation errors (`out_of_range`,
  `indent exceeds maximum supported value`) and `merge` conflicts are
  validation/semantic errors and carry offset 0/line 0/column 0; conflicts also
  carry the conflict path.
- DOM checked getters, DOM reflection conversion, and JSON Patch semantic
  operation failures have offset/line/column 0 and carry a populated `path`;
  DOM parity free helpers (`get_array`, `get_object`, `get_bool`, `get_int64`,
  `get_double`, `get_string`, `count_elements`) always report an empty path.
- Stream document errors are offset-rebased to the full stream input and
  prefixed with the document index (`/<index>...`); framing errors use
  `/<next-document-index>`.
- File I/O helpers use `error_code::custom` with a descriptive message for
  filesystem failures, non-regular read targets (`not a regular file:
  '<path>'`), read-size violations (`content too large for file '<path>'`,
  default limit `reflect::json::io::max_text_file_bytes` = 4294967295 with an
  optional `max_bytes` argument), and read allocation failures; JSON parse
  errors from `parse_file` remain parser errors unchanged.

Located diagnostics from parser, scanner, on-demand, and clean paths include
1-based line and column. `locate_error` only fills location when `line == 0`,
clamps offsets past the end of input to `input.size()`, and counts columns in
bytes from the start of the line; only `\n` starts a new line. Lines and
columns saturate at `std::uint32_t` max instead of wrapping, so a located
error never reports line 0. Repeated diagnostics over one input can reuse an
`error_location_cache`; the cached and plain overloads return identical line
and column values. The cached source buffer must stay immutable while the
cache is active; call `cache.reset()` after mutating it in place, including
same-size mutations.

### Cross-mode semantics and recommended error handling

- `line == 0` means "not located"; `offset == 0` is ambiguous because byte 0
  is also a real offset. Do not infer "no location" from `offset == 0`; check
  `line`/`column` or use `path` and `code` for DOM conversion and pointer
  errors. `format_error(input, error)` can draw a caret at byte 0 for an
  unlocated error.
- DOM and on-demand handle semantics differ: a DOM object lookup for a missing
  key yields the stored null node (`valid()` true, `is_null()` true), and
  default/invalid DOM handles also have `type() == kind::null_value` and
  `is_null()` true. On-demand missing-key and invalid handles have `valid()`
  false and `is_null()` false, while explicit JSON `null` has `is_null()` true.
  Use `contains`/`find`/checked getters for presence and check `valid()` before
  reading handles.
- `document::size()`/`empty()` for DOM are root arity/emptiness (a scalar root
  has size 0 and is empty); on-demand `document::size()`/`empty()` are input
  byte size/emptiness and `count_elements()` is root arity. DOM
  `value::size()` returns string byte length while on-demand `value::size()`
  returns 0 for strings. Use input views, container predicates, and
  `as_string().size()` instead of relying on `size()`/`empty()` across modes.
- `get<std::optional<T>>(key)` maps explicit `null` to `nullopt` but a missing
  key is still `missing_key`; reflected optional fields may be absent or null,
  while missing required fields are `missing_field`.
- Number range depends on the layer: scanner/`validate`/`clean::minify`/
  `clean::pretty` accept grammar-only overflow spellings such as `1e999`;
  DOM parse rejects overflow and nonzero underflow with `number_out_of_range`;
  on-demand parse accepts the lexical range and rejects overflow in checked
  `get_double`/typed conversion; `clean::canonical` rejects overflow and
  normalizes underflow to 0. Use `dom::parser::validate_dom` when acceptance
  must match DOM `parse`.
- Writer and conversion errors are split between `result` and exceptions:
  `stringify`/`stringify_to` and `builder::str` throw `std::invalid_argument`
  for `write_options` pretty indent over `max_pretty_indent` (65536), while
  `clean::pretty` returns `out_of_range` at zero location. `to_document` and
  `stringify<T>` throw for unlisted `reflect_enum` values and reflection depth
  overflow; `try_to_document`/`try_stringify` return documented `result`
  errors instead (`type_mismatch`, `max_depth`, `out_of_range`). `std::bad_alloc`
  can still propagate from APIs that do not convert allocation failures.
- Prefer `try_to_document`, `try_stringify`, checked getters, and
  `json::builder::build()` when failures must remain values; keep documented
  exceptions at API boundaries. See the
  [API ergonomics review](../api/ergonomics-review.md) for the complete matrix
  and follow-ups.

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
builder, and direct typed reader paths enforce the 4096 clamp. Reflection
conversion has a separate hard bound, `reflect::engine::reflection_max_depth`
(4096, equal to `hard_max_depth`): `from_document`/`from_value` return
`max_depth` with message `maximum nesting depth exceeded` beyond it, while
`to_document`/`stringify` throw `std::length_error` with that message. This
bound applies to DOM/value conversion regardless of how the document was
built. The `clean` functions (`minify`, `pretty`, `canonical`, `prune`,
`merge`, `fingerprint`, `shape`) take no `parse_options` and use the default
limit of 512 nesting.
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
  `std::expected`. Pretty-printing options are bounded by
  `reflect::json::max_pretty_indent` (65536): `write_options` with
  `pretty = true` throws `std::invalid_argument` with message
  `write_options::indent exceeds maximum supported value` when `indent` is
  larger, and `clean::pretty` returns `out_of_range` with message
  `indent exceeds maximum supported value` at offset 0, line 0, and column 0
  before reading input. The DOM serializer's `stringify_to` validates options
  before clearing `out`, and callers such as `json::io::write_file` and
  `json::builder::str` propagate the serializer exception. Use
  `reflect::json::validate_write_options` to check `write_options` before a
  throwing serializer or file write, and `engine::error::has_location()` to
  distinguish located diagnostics from the `line == 0` unlocated sentinel.
  Documented
  reflection exceptions: serializing an enum value that is not listed in its
  `reflect_enum` table through `engine::to_document`
  / `reflect::json::stringify` throws `std::invalid_argument`; a reflected
  value whose container nesting exceeds `engine::reflection_max_depth` (4096)
  throws `std::length_error` with message `maximum nesting depth exceeded`
  through `engine::to_document` / `reflect::json::stringify`. The additive
  `engine::try_to_document`, `reflect::json::try_to_document`, and
  `reflect::json::try_stringify` helpers return the same failures as `result`
  errors (`type_mismatch` for unlisted enum values, `max_depth` for depth,
  `out_of_range` for oversized pretty indentation in `try_stringify`) with
  field/index paths instead of throwing. The fluent
  `json::builder` latches structural/scalar misuse, conversion failures, and
  allocation failures as sticky errors, emits directly into `engine::builder`
  storage and shares its 32-bit node, text, element, and member limits:
  container finalization and `build()`/`str()` latch `custom` with the
  allocation-free `storage limit exceeded` or `out of memory` message, and
  `str()` returns those errors without consuming staged state; serializer
  option validation still throws `std::invalid_argument` for an oversized
  pretty indent. Raw
  `engine::builder` bulk operations (`reserve`, array/object container makers,
  since-finalizers, and `finish()`) throw `std::length_error` when a requested
  capacity, count, or final store size exceeds the 32-bit document storage
  limit; individual append paths do not all check each call, and growth past
  the limit is rejected at container finalization or `finish()`. See
  [api/core/engine.md](../api/core/engine.md) for the exact enforcement points.
- Benchmark comparison code may use third-party exceptions internally; that is
  outside the Reflect library.
- Default parser depth limit is 512 (`parse_options::max_depth`), clamped to
  `engine::format::hard_max_depth` (4096). Scanner input size is capped by
  32-bit byte offsets. `reflect::json::io::read_text_file` and `parse_file`
  read regular files only, default to `max_text_file_bytes` (`uint32_t` max),
  accept an optional `max_bytes` limit, and convert read allocation failures
  to `custom` errors. Duplicate-key policy defaults to last-value-wins with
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
