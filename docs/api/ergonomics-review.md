# Public API ergonomics review

Status: review and documentation update for
[issue #499](https://github.com/wilkolbrzym/reflect/issues/499). This document
records findings and recommended patterns; it does not change library behavior.
Follow-up work is tracked in #593, #594, #595, #596, and #597.

Scope reviewed:

- API and usage pages: [api-reference.md](../api-reference.md),
  [api/README.md](README.md), [api/json/*](json/README.md),
  [api/core/*](core/engine.md), [api/format-api.md](format-api.md), and
  [usage/*](../usage/README.md).
- Public modules: `src/engine/engine.cppm`, `src/engine/format.cppm`,
  `src/engine/reflection.cppm`, and the JSON modules under
  `src/formats/json/` (`scanner`, `parser`, `ondemand`, `reflect`,
  `serializer`, `builder`, `clean`, `stream`, `validate`, `patch`, `pointer`,
  `io`, `dom`, `lazy_scan`, `lexer`, `float_format`, `format`).
- Behavior was checked against the current source and tests; no heuristic
  behavior or content-based dispatch is proposed. Existing signatures and
  contracts remain unchanged.

## Workflow inventory

| Workflow | Primary entry points | Result and ownership | References |
| --- | --- | --- | --- |
| DOM parse and access | `reflect::json::parse(input[, options])`; `doc->root()`, `operator[]`, `find`, `elements()`/`members()`/`items()`; checked `reflect::json::get<T>`/`get_path<T>`/`find_path` and parity helpers | Owning `engine::document`; `engine::value` views follow document moves and are invalidated by move assignment or slot reuse | [json/dom.md](json/dom.md), [json/reflect.md](json/reflect.md), [usage/dom.md](../usage/dom.md) |
| DOM parse with reuse or borrowed text | `reflect::json::parser::parse`/`parse_borrowed`/`parse_into`/`parse_into_borrowed` plus `*_padded` variants; `dom::parser`; `dom::padded_string`/`padded_string_view` | Owning or borrowed document; `workspace` reuses scratch; `parse_into` reuses an output slot; padded entry points require 64 readable bytes past the logical input | [json/parser.md](json/parser.md), [json/dom.md](json/dom.md), [usage/dom.md](../usage/dom.md) |
| On-demand | `reflect::json::ondemand::parse`/`parse_owning`/`parse<T>`; `document`/`value`/`owning_document`; `get<T>`, `get<T>(key)`, `get_path<T>`, `operator[]`, `find`, `lookup()`, `at`/`at_pointer`; `resolve`/`find`/`contains` | Borrowed document plus owned tape, or owning input; lazy string decode cache; views are lightweight handles | [json/ondemand.md](json/ondemand.md), [usage/ondemand.md](../usage/ondemand.md) |
| Typed parse and stringify | `reflect::json::parse<T>`; `ondemand::parse<T>`; `engine::to_document`/`try_to_document`/`from_document`/`from_value`; `json::to_document`/`try_to_document`/`from_document`/`from_value`; `stringify<T>`, `stringify_to<T>`, `try_stringify<T>` | `result<T>` for parse/conversion; `stringify` returns bytes; documented conversion exceptions remain for `to_document`/`stringify<T>` | [json/reflect.md](json/reflect.md), [core/reflection.md](core/reflection.md), [usage/typed-reflection.md](../usage/typed-reflection.md), [usage/serialization.md](../usage/serialization.md) |
| Construction | `reflect::json::builder` (fluent, sticky errors, duplicate policy, depth limit); `engine::builder` (bottom-up indices, storage limits) | `builder::build()` returns `result<document>`, `builder::str()` returns `result<string>`; engine builder returns indices and `finish()` documents | [json/builder.md](json/builder.md), [core/engine.md](core/engine.md), [usage/builder.md](../usage/builder.md) |
| Deterministic transforms | `reflect::json::clean::minify`/`pretty`/`canonical`/`prune`/`merge`/`fingerprint`/`shape`; top-level `reflect::json::*` wrappers from `reflect.json.validate` | New strings or `digest`; errors carry codes, offsets, and location when available | [json/clean.md](json/clean.md), [json/validate.md](json/validate.md), [usage/clean.md](../usage/clean.md) |
| Multi-document streams | `stream::parse_many`/`parse_many_owning`/`parse_many_typed`; `document_stream`, `owning_document_stream`, `stream_document` | Lazy single-pass input range; errors are latched and rebased to absolute stream offsets with `/<index>` paths | [json/stream.md](json/stream.md), [usage/stream.md](../usage/stream.md) |
| Validation | `json::validate`/`is_valid`/`validate_many`/`is_valid_many`/`validate_utf8`/`is_valid_utf8`; `dom::parser::validate`/`validate_dom` | `result<void>`, `result<size_t>`, or `bool`; scanner diagnostics | [json/validate.md](json/validate.md), [json/dom.md](json/dom.md), [usage/validate.md](../usage/validate.md) |
| Patch and pointer | `patch::apply_patch`/`diff`/`diff_json`; `pointer::parse`/`format`/`resolve`/`find`/`contains`/`set`; `json::escape_pointer_token`/`unescape_pointer_token`/`build_pointer`/`parse_pointer_tokens`; on-demand `resolve`/`find`/`contains` | New documents or views; pointer token helpers return owning strings/tokens; semantic patch/pointer errors have zero location and a path | [json/patch.md](json/patch.md), [json/pointer.md](json/pointer.md), [usage/patch.md](../usage/patch.md) |
| File I/O | `io::read_text_file`/`write_text_file`/`parse_file`/`write_file` | `result<string>`, `result<void>`, or `result<document>`; filesystem/read failures use `custom` errors | [json/io.md](json/io.md), [usage/io.md](../usage/io.md) |
| Diagnostics | `engine::error`, `locate_error`, `error_location_cache`, `format_error`, `error_code_name`, `is_syntax_error` | Error values or formatted strings | [core/engine.md](core/engine.md), [usage/errors-and-options.md](../usage/errors-and-options.md) |

## Accessor comparison

### Checked, optional, and unchecked access

| Need | DOM (`reflect::json` / `engine`) | On-demand (`ondemand`) | Lazy scan (`lazy`) |
| --- | --- | --- | --- |
| Convert a value with diagnostics | `json::get<T>(doc)`, `json::get<T>(value)`, `json::get<T>(doc_or_value, key)`, `json::get_path<T>(...)` | `document`/`value`/`owning_document` members: `get<T>()`, `get<T>(key)`, `get_path<T>(pointer)` | No generic `get<T>`; scalar getters and `find_field`/`at_index` |
| Optional key lookup | `value::find(key)` -> `std::optional<value>`; `document::find` (root); missing key on `operator[]` returns a stored null node | `value::find`/`find_field`/`find_field_unordered` -> `std::optional<value>`; missing key on `operator[]` returns an invalid handle; `document::find_field*` root aliases | `view::find_field` -> `result<std::optional<view>>`; `result` can carry a canonical scanner error |
| Stateful ordered lookup | None (stateless only) | `object_lookup::find_field`/`find_field_unordered` -> `result<value>`; ordered/streaming duplicate behavior | None |
| Unchecked pointer | `pointer::resolve`/`find`/`contains`; `json::find_path` is checked (`result<value>`) | `value::at`/`at_pointer` -> invalid handle; `ondemand::resolve`/`find`/`contains` -> `result`/optional/bool | None |
| Checked pointer with diagnostics | `json::find_path` and `json::get_path<T>` (zero location, path populated) | `value::get_path<T>` (located); `ondemand::resolve` (zero location, pointer path) | None |
| Checked scalar | `engine::value`/`document` members `get_bool`/`get_int64`/`get_double`/`get_string`; `json` free parity helpers | Members `get_bool`, `get_string`, `get_double`, `get_raw_json_string`, `get_array`, `get_object`, narrow `get_int8..64`/`get_uint8..64` | Scalar `get_int*`/`get_uint*`/`get_double`/`get_bool`/`get_string` |
| Unchecked scalar | `as_bool`/`as_int64`/`as_double`/`as_string` (no allocation, views into doc) | Same names; `as_string` is `noexcept` and returns empty on decode allocation failure | Same names; `as_string` is `noexcept` and returns empty on decode allocation failure |
| Container views | `value::elements()`/`members()`/`items()`; `get_array`/`get_object` free helpers | `get_array`/`get_object` checked; `as_array`/`as_object` unchecked; `elements`/`members`/`items` | `for_each_member`/`for_each_element` returning `result<void>`; `count_elements` returning `result<size_t>` |
| Document state | `document` has no `valid()`; use `root().valid()`, `node_count()`, `size()`, `empty()` | `document::valid()` checks tape tokens; `size()`/`empty()` are input byte size; `count_elements()` is root arity | `lazy_document::scan` result; `stage1_only()`, `walk()`, `validate()` |

### Naming collisions and return-shape drift

- `parse` exists in `reflect::json` (DOM), `reflect::json::parser`,
  `reflect::json::ondemand`, and `reflect::json::pointer` (reference tokens).
  Qualify calls; `reflect::json::parse` is the DOM entry point.
- `size()`/`empty()` mean different things on DOM and on-demand documents and
  values; see §3.2.
- `valid()`/`is_null()` handle semantics differ between DOM and on-demand; see
  §3.1.
- `number_type`/`is_negative`/`is_integer` answer differently on DOM and
  on-demand; see §3.3.
- `find_path`, `at`/`at_pointer`, and `resolve` are three pointer lookup names
  with different error-location contracts; see §3.5.
- `owning_document` names two different things: `reflect::json::io::owning_document`
  aliases `engine::document`, while `ondemand::owning_document` is a separate
  lazy owning document; see §3.15.
- `write_options::escape_non_ascii` and `clean::canonical_options::ascii_only`
  express the same escape choice with different names; see §3.14.
- `pretty_options` and `write_options` are separate types with overlapping
  fields and different validation error channels; see §3.7 and §3.14.
- `lazy::view::find_field` returns `result<optional<view>>`, on-demand
  `value::find_field` returns `optional<value>`, and
  `object_lookup::find_field` returns `result<value>`; see §3.10 and §3.19.

## Error surfaces and location

| Surface | Return channel | Location and path |
| --- | --- | --- |
| Scanner, DOM parser, on-demand parse, `validate`, `stream`, `clean` syntax, textual `patch` parse | `result<T>` | Byte offset, code, message, located 1-based line/column; paths use pointer escaping |
| DOM checked access (`json::get`, `get_path`, `find_path`) and DOM conversion | `result<T>` | Offset/line/column zero, populated path; DOM nodes do not retain token offsets |
| DOM parity helpers (`get_array`, `get_object`, `get_bool`, `get_int64`, `get_double`, `get_string`, `count_elements`) | `result<T>` / `size_t` | `type_mismatch` with empty path; zero location; scalars return `type_mismatch` |
| On-demand checked access and `get_path<T>` | `result<T>` | Located against input; paths assembled from keys/indices; pointer errors use the raw pointer in `path` |
| On-demand `resolve`/`find`/`contains` and `pointer::resolve` | `result<value>` / optional / bool | Zero offset/line/column and raw pointer bytes in `path`, matching DOM pointer helpers; `at`/`at_pointer` return invalid handles |
| `stream_document::get<T>`/`get_path<T>` | `result<T>` | Offset rebased to full stream, line/column located in full input, path prefixed `/<document-index>` |
| `json::builder` | `result<document>`/`result<string>` plus sticky state | Latched construction errors have zero location and empty path; `str()` can throw `std::invalid_argument` for oversized pretty indent |
| `engine::builder` | Indices and `document`; throws on 32-bit storage limits | `std::length_error` at bulk/finalization checks; allocation failure can propagate |
| `stringify`/`stringify_to<T>`/`serializer` | String/void; throws documented conversion/option exceptions | `std::invalid_argument` for pretty indent over `max_pretty_indent`; `std::length_error` for indentation overflow, reflection depth, and enum conversion through `to_document` |
| `try_to_document`/`try_stringify` | `result<T>` / `result<string>` | Same conversion failures as `type_mismatch`/`max_depth`/`out_of_range` with paths; `std::bad_alloc` still propagates |
| `clean` | `result<T>` | `pretty` indent validation returns `out_of_range` at zero location before parsing; `canonical` number/duplicate failures are located; `merge` conflict has zero location and path |
| `patch` | `result<document>` | Textual parse errors are located; semantic operation failures have zero location and operation/target path |
| `io` | `result<T>` | Filesystem/read failures use `code == custom`, zero location; `parse_file` keeps parser errors; `write_file` propagates serializer option exceptions |
| `lexer::cursor::scan_string`/`scan_number` | `bool` plus `error&` | Locates line/column; `scanner::decode_string`/`validate_string` fill offset/message/code only and do not call `locate_error` |
| `lazy` | `result<T>` or `result<optional<view>>` | Canonical scanner error on fallback; `as_string` is `noexcept` and returns empty on allocation failure; `get_string` propagates `std::bad_alloc` |

`line == 0` is the unlocated sentinel (`locate_error` fills only when
`line == 0`); `offset == 0` can be a real location at byte 0 or the zero
fallback for unlocated errors. `format_error(input, error)` prints `byte B`
when `line == 0` and can draw a caret at byte 0 for an unlocated error; use
`error.path` and `error.code` for DOM conversion errors and avoid treating
`offset == 0` as "no location".

## Options and writer defaults

| Options type | Defaults | Differences and error surface |
| --- | --- | --- |
| `parse_options` | `max_depth = 512`, `allow_trailing = false`, `validate_utf8 = true`, `duplicates = last_wins` | Depth clamped to `hard_max_depth = 4096`; recursive DOM parser additionally caps at 1024 containers. |
| `builder_options` | `duplicates = reject`, `max_depth = 512` | Duplicate default differs from `parse_options`; depth clamped to 4096; counts open containers. |
| `stream_options` | `format = whitespace_delimited`, default `value_options` | Per-document options are `value_options`. |
| `write_options` | `pretty = false`, `indent = 2`, `sort_keys = false`, `escape_non_ascii = false`, `trailing_newline = false` | `pretty = true` requires `indent <= max_pretty_indent` (65536); violations throw `std::invalid_argument`. `indent` is ignored when `pretty = false`. |
| `pretty_options` | `indent = 2`, `sort_keys = false`, `trailing_newline = false` | Lexeme-preserving reformat; oversized `indent` returns `out_of_range` with zero location before parsing. |
| `canonical_options` | `duplicates = last_wins`, `ascii_only = false` | `ascii_only` has the same escape direction as `write_options::escape_non_ascii`, with a different name. |
| `prune_options` | `remove_nulls/remove_empty_arrays/remove_empty_objects = true` | Uses default DOM parse options; root is never dropped. |
| `merge_options` | `policy = prefer_right`, `concat_arrays = false` | Conflicts return `conflict` at zero location with a path. |
| `clean` functions | Fixed: depth 512, strict UTF-8, trailing rejected | No `parse_options` parameter; `minify`/`pretty` preserve lexemes, `prune`/`merge`/`shape` use DOM values, `canonical` normalizes numbers/keys. |
| `io` | `max_text_file_bytes = uint32_t max` | Optional `max_bytes` lowers the limit; `parse_file(path, options, max_bytes)` puts `max_bytes` after options. |
| `engine::reflection_max_depth` | 4096 | Reflection conversion/serialization bound, independent of `parse_options::max_depth`. |

## Sharp edges and duplicated paths

### 3.1 DOM and on-demand handle validity differ

DOM `engine::value::operator[](key)` on a valid object with a missing key
returns the stored null node (`valid() == true`, `is_null() == true`), while a
default, failed, or invalidated DOM handle reports `type() == kind::null_value`
and `is_null() == true` too (`src/engine/engine.cppm`: `value::operator[]`,
`value::find_key_fixed`, `value::is_null`; covered by
`tests/engine/test_engine.cpp` around the missing-key checks). On-demand
missing keys and invalid handles return `valid() == false`,
`failed() == true`, and `is_null() == false`, so invalid and explicit JSON null
remain distinguishable (`src/formats/json/ondemand.cppm`: `value::is_null`,
comment near `value::type`; covered by `tests/ondemand/test_ondemand.cpp`).
On-demand explicit `null` has `is_null() == true` and `is_scalar() == true`,
while an invalid on-demand handle is not scalar.

Consequences:

- `if (value.is_null())` does not mean "absent" in either mode and cannot
  distinguish missing from invalid. Prefer `contains(key)`, `find(key)`, or
  checked `get<T>(key)`/`get_path<T>` when presence matters.
- DOM `operator[](key)` on a non-object returns an invalid handle; on an object
  with a missing key it returns a valid null node. `operator[](size_t)` out of
  range returns an invalid handle in both DOM and on-demand.
- On-demand `is_null()` is the reliable test for explicit JSON `null`; check
  `valid()`/`failed()` first on both modes before calling unchecked accessors.

### 3.2 `size()` and `empty()` mean different things

DOM `engine::value::size()` returns array element count, object member count,
or string byte length; scalars other than strings return 0
(`src/engine/engine.cppm`: `value::size`). DOM `document::size()` is
`root().size()` and `document::empty()` is `size() == 0`, so a numeric or
boolean root has `size() == 0` and `empty() == true` (for example
`parse("42")->empty()` is true), and a string root reports its byte length.

On-demand `document::size()` and `empty()` report the input byte size and
whether the input is empty; `document::count_elements()` reports root arity
(`src/formats/json/ondemand.cppm`: `document` class and
`document::count_elements`). `owning_document::size()`/`empty()` also report
the owned input size. On-demand `value::size()` returns container arity only
and 0 for scalars including strings (`src/formats/json/ondemand.cppm`:
`value::size`); `value::empty()` is therefore true for every scalar string.
The DOM free helper `reflect::json::count_elements` returns array/object arity
and 0 for scalars including strings (`src/formats/json/reflect.cppm`), which
matches on-demand `value::size()` but not DOM `value::size()` for strings.

Guidance:

- Do not use `doc.size()`/`doc.empty()` to test whether a document has input or
  content across modes. Use `doc.input().size()`/`empty()` for on-demand input,
  `doc.node_count()`/`doc.root().valid()` for DOM presence, and
  `count_elements(doc)`/`doc.count_elements()` for root arity.
- Use `value.size()` for arity only after `is_array()`/`is_object()`; obtain
  string length from `as_string().size()` or `get_string()->size()`.
- Follow-up #593 covers breaking unification and migration notes.

### 3.3 Numeric classification and negative zero drift

DOM `engine::number_type` reports `signed_integer` for `kind::integer` and
`floating_point` for `kind::floating`; `unsigned_integer` is reserved and never
produced because the document model stores out-of-`int64_t` integers as
`double` (`src/engine/engine.cppm`: `number_type` comment and
`value::number_type`). On-demand `ondemand::number_type` classifies the lexical
range: `signed_integer` in `[-2^63, 2^63 - 1]`, `unsigned_integer` in
`[2^63, 2^64 - 1]`, and `floating_point` for fraction/exponent or outside both
ranges (`src/formats/json/ondemand.cppm`: `value::number_type`). DOM
`is_negative()` uses the stored value, so integer `-0` is stored as 0 and is
not negative while `-0.0` keeps its sign bit; on-demand `is_negative()` tests
the leading `-` in the lexeme, so both `-0` and `-0.0` are negative. DOM
`is_integer()` is an alias for `is_int64()`; on-demand `is_integer()` accepts
signed and unsigned integer classifications.

Guidance: use checked getters (`get_int64`, `get_uint64`, `get_double`) or
typed conversion for range and sign decisions; do not rely on
`number_type`/`is_negative` for portability between DOM and on-demand.
Follow-up #593 tracks semantic alignment.

### 3.4 Numeric range policy depends on the layer

- Scanner, `validate`, and `clean::minify`/`clean::pretty` check number grammar
  only; `1e999` and `1e-400` are accepted as valid tokens.
- The DOM parser rejects overflow/non-finite conversion and nonzero
  underflow-to-zero with `number_out_of_range`.
- On-demand parse accepts the full lexical range; checked `get_double` and
  typed floating conversion reject overflow/non-finite with
  `number_out_of_range`; nonzero underflow converts to signed zero.
- `json::builder::number` rejects non-finite values; reflected non-finite
  numbers are rejected during conversion; the serializer emits non-finite
  low-level values as `null`.
- `clean::canonical` normalizes numbers and rejects overflow/non-finite; it
  turns underflow-to-zero into `0`.

Guidance: validating with `validate` does not guarantee DOM parse acceptance;
use `dom::parser::validate_dom` (or `parse` and inspect the error) when DOM
acceptance is the requirement. Pick lexeme-preserving `minify`/`pretty` versus
normalizing `prune`/`merge`/`canonical` deliberately.

### 3.5 Pointer lookup names and location contracts

- `reflect::json::pointer::parse`/`format` operate on decoded token sequences;
  `resolve`/`find`/`contains`/`set` operate on DOM documents/values.
  `pointer::resolve` errors have zero location and the raw pointer in `path`;
  `pointer::set` deep-copies the root and requires the target to exist.
- DOM `reflect::json::find_path` returns `result<value>` with zero location and
  path; `get_path<T>` resolves and converts, appending nested conversion paths.
- On-demand `at`/`at_pointer` are `noexcept` and return invalid handles;
  `value::get_path<T>`/`document::get_path<T>` are located against input;
  `ondemand::resolve`/`find`/`contains` match `pointer::resolve` exactly (zero
  location, raw pointer path). Invalid root handles report `missing_key` with
  message `invalid root value` before syntax checks.
- `stream_document::get<T>`/`get_path<T>` rebase offsets to the full stream,
  locate line/column in the full input, and prefix `path` with
  `/<document-index>`.
- `pointer::set` and `patch::apply_patch` are the only DOM-mutating helpers;
  both return new documents and leave sources unchanged.

Guidance: use `get_path<T>` when a located diagnostic matters,
`pointer::resolve` or `ondemand::resolve` when a uniform zero-location error
object with raw pointer path is needed, and `at`/`operator[]` only after type
checks for unchecked access.

### 3.6 Duplicate-key provenance and policy defaults

`parse_options::duplicates` defaults to `last_wins` (last value at the first key
position), `builder_options::duplicates` defaults to `reject`, and
`canonical_options::duplicates` defaults to `last_wins`. `engine::builder` has
no duplicate policy and can store duplicate members; `json::builder` enforces
its policy. Parsed DOM documents already resolved duplicates; low-level
documents built with `engine::builder` keep all members, and
`engine::value::find`/`operator[]` and `pointer::resolve` return the first
stored member. On-demand lookups honor the document policy while iteration
still visits duplicate members in source order; `object_lookup` streams
duplicates in source order. `patch` canonicalizes low-level duplicates with
last-member-wins semantics before applying operations; textual patch/target
overloads resolve duplicates according to `parse_options` first.

Guidance: pass `duplicates = duplicate_keys::reject` for strict input
pipelines; do not build duplicate-key documents with `engine::builder` and then
expect parsed-document lookup semantics; use `object_lookup` when duplicate
members must be inspected in order; expect `json::builder` to reject duplicate
keys unless `builder_options::duplicates` is changed explicitly.

### 3.7 Error channel mismatch: result, throw, and sticky latch

Most parse, access, validation, clean, patch, and I/O functions return
`result<T>` and never throw on malformed input. Documented exceptions and
latches coexist:

- `stringify`/`stringify_to` (DOM and typed fast paths) throw
  `std::invalid_argument` when `pretty == true` and `indent >
  max_pretty_indent`; `stringify_to` validates before clearing `out`.
  `io::write_file` and `json::builder::str` propagate that exception.
- `engine::to_document`/`stringify<T>` throw `std::invalid_argument` for an
  unlisted `reflect_enum` value and `std::length_error` for reflection nesting
  beyond `reflection_max_depth`; the generic `reflect.format` `stringify_typed`
  has the same conversion behavior.
- `try_to_document`/`try_stringify` return those failures as `result` errors
  (`type_mismatch`, `max_depth`, `out_of_range`) with field/index paths;
  allocation failures can still propagate as `std::bad_alloc`.
- `clean::pretty` returns `out_of_range` at zero location before parsing for an
  oversized indent instead of throwing.
- `json::builder::build()`/`str()` return sticky errors for construction
  misuse and allocation/storage failures (`custom` with allocation-free
  messages `out of memory`/`storage limit exceeded`); `build()`/`str()` consume
  a successful value and reset the builder, while incomplete-input `syntax`
  errors do not latch.
- `engine::builder` throws `std::length_error` on 32-bit storage-limit checks
  at bulk operations and `finish()`; individual append operations rely on
  finalization checks.
- `io::read_text_file` converts read allocation/length failures to `custom`
  errors; `parse_file` propagates parser errors unchanged; `write_file`
  serializes first and can propagate serializer option exceptions.

Guidance: use `try_stringify`/`try_to_document`/checked getters when conversion
failures must be values; validate options before calling throwing serializers
or opening files; use `json::builder::build()` and inspect the error rather than
mixing success and error state; handle the documented exceptions at API
boundaries. Follow-up #594 proposes a shared write-option validator and an
`error::has_location()` helper.

### 3.8 Zero-location sentinel ambiguity

Errors created from DOM nodes, pointer helpers, parity helpers, `clean`
validation/conflict errors, and `io` filesystem failures use
`offset = 0`, `line = 0`, `column = 0`. `line == 0` is the documented
unlocated sentinel; `offset == 0` is ambiguous because byte 0 is also a real
location. `format_error(input, error)` renders `byte 0: ...` for an unlocated
error and may draw a caret at the first byte of a nonempty input. Prefer
checking `error.line != 0` or using `error.path`/`error.code` for DOM
conversion and pointer errors; do not infer "unknown location" from
`offset == 0` alone. Follow-up #594 proposes `error::has_location()`.

### 3.9 `std::optional` is not an optional key

In both DOM and on-demand checked access, `get<std::optional<T>>(key)` treats
an explicit JSON `null` as `nullopt`, but a missing key is still
`missing_key` (not `nullopt`). Reflected `std::optional` fields may be absent
or `null` and become `nullopt`; missing non-optional reflected fields are
`missing_field`. Use `contains`/`find` or handle `missing_key` explicitly when
a key may be absent; `find` returns an engaged optional for an explicit JSON
`null`.

### 3.10 Checked-access and handle surface asymmetry

- DOM checked conversion lives in free functions in `reflect.json.reflect`
  (`json::get<T>`, `json::get_path<T>`, `json::find_path`, parity helpers)
  because `reflect.engine` does not import `reflect.engine.reflection`.
  `engine::value` has scalar `get_bool/get_int64/get_double/get_string`
  members and `find`, but no `get<T>`, `get_array`, `get_object`, narrow, or
  unsigned getters. `engine::document` forwards root indexing and
  `elements/members/items` and four scalar getters but lacks the `is_*`/`as_*`
  predicates and `raw`/`get_array`/`get_object` helpers.
- On-demand `document`/`value`/`owning_document` expose the full member set
  (`get<T>`, narrow and unsigned getters, `get_array`/`get_object`,
  `get_raw_json_string`, `as_*`, `is_*`, `number_type`, `current_depth`,
  `current_location`). `owning_document` does not forward `valid()`,
  `token_count()`, `duplicate_policy()`, `index()`, or the character-array
  `find_field*` overloads available on `document`.
- `lazy::view` returns `result<optional<view>>` from `find_field`/`at_index`,
  `result<size_t>` from `count_elements`, and `result<void>` from iteration;
  on-demand returns `optional<value>`/`size_t`/views and `object_lookup`
  returns `result<value>`.
- `stream_document` exposes `get<T>`, `get<T>(key)`, `get_path<T>`, `to<T>`,
  `root()`, and `document()`, but not `find`/`operator[]`; use `root()` or
  `document()` for indexing.

Guidance: use `json::get<T>`/parity helpers for DOM, member getters for
on-demand, and `pointer::resolve`/`get_path` for pointers; do not write generic
templates that assume identical member names across DOM, on-demand, and lazy
handle types. Follow-up #595 adds additive forwarding parity.

### 3.11 Allocation-failure contracts differ

- On-demand `as_string`, `raw_json_string::value()`/`unescape()`, and
  `value::key_at()` are `noexcept`; escaped decode allocation failure returns
  an empty view. `get_string()` and checked `get<T>()` propagate
  `std::bad_alloc`; noexcept lookups treat an undecodable escaped key as a
  miss, and `object_lookup` returns a deterministic `missing_key` fallback with
  message `missing key` (or `expected object`) without allocating. Pointer
  queries `resolve`/`find`/`contains` may propagate `std::bad_alloc`, while
  `at`/`at_pointer` return invalid handles.
- DOM strings and keys are arena views; malformed input never throws;
  allocation failures can propagate as `std::bad_alloc`.
- `lazy::view` mirrors on-demand string behavior: `as_string()` is
  `noexcept` and returns empty on non-string, decode allocation failure, or
  defensive decode failure; `get_string()` propagates `std::bad_alloc`.
  Noexcept lazy operations (`find_field*`, `at_index`, `count_elements`,
  `root()`, iteration) return `custom`/`out of memory` errors on allocation
  failure.
- `json::builder` catches allocation and 32-bit storage-limit failures and
  latches stable `out of memory`/`storage limit exceeded` errors; `io` read
  failures become `custom` errors; `try_stringify` and many other APIs still
  propagate `std::bad_alloc`.

Guidance: use `get_string()`/checked getters when an empty string must be
distinguished from an allocation failure; use `json::builder::build()` and
check the sticky error; treat `std::bad_alloc` as possible unless a specific
API documents conversion to an error. Issue #597 fixed the experimental lazy
contract in [json/lazy_scan.md](json/lazy_scan.md).

### 3.12 Validation surfaces are split

`validate(input, options)` is scanner-based: it validates syntax, escapes,
raw UTF-8, depth up to the clamped 4096 limit, duplicate rejection, and
trailing policy, but number range is grammar-only. `dom::parser::validate_dom`
runs the DOM parse path and therefore applies DOM number range checks and the
1024-container depth cap. `is_valid` is a boolean wrapper that discards
diagnostics; `validate_many` returns the document count and stream-relative
diagnostics; `validate_utf8`/`is_valid_utf8` check raw UTF-8 only.
`lazy_document::validate()` drains the lazy cursor and returns the canonical
scanner error.

Guidance: use `validate` for grammar and byte checks, `validate_dom` when
acceptance must match `parse`, and `validate_many` for stream framing; keep
`validate`/`validate_many` results when diagnostics matter. See #594/#596 for
related helper and overload follow-ups.

### 3.13 Builders have different contracts

`reflect::json::builder` is the fluent application builder: `begin_object`/
`begin_array`/`key`/scalar methods/`value<T>`/`value(engine::value/document)`,
sticky structural and conversion errors, `builder_options` copied at
construction, default `duplicates = reject`, depth counted by open containers,
`build()`/`str()` consuming a successful value and resetting state, `clear()`
recovering from errors while keeping options. `engine::builder` builds
bottom-up node indices, copies text/key bytes into document storage, has no
duplicate policy, and throws `std::length_error` at documented storage-limit
checks. Both are move-only and not thread-safe per instance.

Guidance: use `reflect::json::builder` for application construction and
`engine::builder` only for low-level/document-building paths; pass
`builder_options` explicitly when duplicate/depth policy must be visible;
choose either `build()` or `str()` on a completed value and inspect the result.

### 3.14 Clean wrappers, lexeme preservation, and option naming

`reflect::json::clean` is authoritative; `reflect.json.validate` also exports
top-level aliases/wrappers (`reflect::json::minify`, `pretty`, `canonical`,
`prune`, `merge`, `fingerprint`, `shape`, option aliases) that forward to
`clean::`. `minify` and `pretty` preserve every scalar/key lexeme and number
spelling; `prune` and `merge` parse DOM values and normalize strings and
numbers; `canonical` decodes keys, resolves duplicates, normalizes numbers and
escapes, and sorts keys; `fingerprint` hashes default canonical output;
`shape` summarizes structural kinds. Clean functions take no `parse_options`
and use default depth 512, strict UTF-8, and trailing rejection. `pretty_options`
returns `out_of_range` at zero location for oversized indent, whereas
`write_options` throws `std::invalid_argument`; `canonical_options::ascii_only`
and `write_options::escape_non_ascii` express the same ASCII-escaping choice
with different names.

Guidance: qualify `clean::` in code that uses multiple modules; pick
lexeme-preserving formatting versus normalized transforms based on whether
spelling/duplicate preservation is required; validate pretty indent explicitly.
Follow-up #594 covers option validation helpers and the canonical naming plan.

### 3.15 I/O helper aliases and argument ordering

`reflect::json::io::owning_document` aliases `engine::document`, while
`ondemand::owning_document` is the lazy owning document type; qualify the
alias when both are in scope. `parse_file(path, options, max_bytes)` puts the
limit after `parse_options`, whereas `read_text_file(path, max_bytes)` puts it
second. Regular files only; files larger than `max_bytes` or `max_text_file_bytes`
fail with `content too large for file '<path>'`; read allocation failures are
converted to `custom` errors. `parse_file` keeps parser diagnostics relative to
file content with no filename added. `write_file` serializes first (so an
invalid pretty indent throws `std::invalid_argument` before opening the file)
and writes exact bytes; an invalid `engine::value` serializes as `null`.

Guidance: qualify `io::owning_document`; pass `max_bytes` explicitly when
needed; use `try_stringify` plus `write_text_file` when serialization option
failures should stay in the result channel. Follow-up #594 covers a fallible
write path.

### 3.16 `dom::parser` overload symmetry and padding

`dom::parser::parse`, `parse_borrowed`, `parse_into`, and
`parse_into_borrowed` accept `padded_string_view`/`padded_string` where
documented and route padded input through `reflect.json.parser`'s
`parse_padded`, `parse_borrowed_padded`, `parse_into_padded`, and
`parse_into_borrowed_padded` entry points; `scanner::structural_index::build_padded`
is the matching scanner entry point. Padded consumers require 64 readable bytes
after the logical input and mask padding bits out of every decision; plain
`std::string_view` overloads and `scanner::build` never read past `size()` and
need no padding. Inside `dom::parser`, every input form (`std::string_view`, `padded_string`,
`padded_string_view`) has stored-options and explicit-options overloads for
`parse`, `parse_into`, `validate`, `is_valid`, `validate_dom`, `parse_many`,
and `validate_many`; validation and stream padded overloads forward only the
logical `view()` bytes and never read padding. The `(input, stream_options)`
`parse_many` overload uses `stream_options` unchanged, so its `value_options`
take precedence over stored parser options.
`dom::parser` reuses scratch buffers and is not safe for concurrent calls on
one instance. The free `reflect::json::parser::parse_borrowed` overloads accept
plain `std::string_view` inputs, while `dom::parser::parse_borrowed` requires
`padded_string_view`.

Guidance: use `reflect::json::parse` for one-off parses, `parser::parse` for
reusable workspaces, and `dom::parser` for stored options/padded inputs;
convert padded input through `.view()` only when calling a non-padded overload
and keep borrowed buffers alive. Follow-up #596 completed the overload matrix.

### 3.17 Stream error latching, offsets, and paths

`document_stream` is a lazy, move-only, single-pass range. `next()` returns
`result<optional<stream_document>>`; an error is latched and ends the stream,
and subsequent `next()` calls return the latched error copy. Range-for stops at
the first error and exposes it via `failed()`/`error()`; typed streams collect
all documents into `std::vector<T>` and return the first framing, parse, or
conversion error. `stream_document::source()`, `root().offset()`, and
`document().root()` use slice-relative coordinates; `offset()` is the absolute
start byte; `absolute_offset(relative)` clamps values beyond the slice to the
slice end. Errors from `stream_document::get<T>`/`get_path<T>` are rebased to
absolute stream offsets, located against the full input, and path-prefixed
with `/<document-index>`; framing errors use `/<next-document-index>`.
`parse_many_owning` stores input in move-stable heap storage; borrowing streams
require the input to stay alive and unmoved.

Guidance: use range-for plus `failed()`/`error()` or explicit `next()` and
check `at_end()`; parse documents with `stream_document::get<T>`/`get_path<T>`
when rebased diagnostics matter; do not mix slice-relative and absolute offsets
without `absolute_offset()`.

### 3.18 Patch and pointer contracts

`apply_patch` runs operations on a deep copy and never modifies the target;
any failure returns an error with no partial document. Semantic operation
failures have zero offset/line/column and a path; textual overload parse errors
keep parser locations. `apply_patch(target_doc, patch_json, options)` parses
the patch first and applies it to the in-memory target; `apply_patch(target_json,
patch_json, options)` parses target first, then patch. `diff(left, right)`
returns `result<document>` even though valid in-memory documents cannot fail;
`diff_json` parses left then right with the same `parse_options`. Low-level
duplicate object keys are canonicalized last-member-wins before patching/diffing.
`pointer::set` deep-copies and replaces only an existing target; root replacement
with `""` works, removing `""` is `invalid_pointer`, and pointer/array token
validation follows RFC 6901.

Guidance: parse target and patch separately when each needs its own diagnostic
text; pass explicit options to textual overloads and `diff_json`; check `path`
and `code` for semantic failures and use `parse_options` consistently.

### 3.19 `lazy_scan` remains experimental

`reflect.json.lazy_scan` keeps only the stage-1 index and validates traversal
items incrementally, falling back to the canonical scanner on an unprovable
check. It remains experimental. The #597 chosen contract keeps its return
shapes: `view::find_field`/`find_field_unordered`/`at_index` return
`result<optional<view>>`, `count_elements()` is a `noexcept` `result<size_t>`,
iteration returns `result<void>`, and `lazy_document::root()` returns
`result<view>` consuming the root event. String allocation behavior matches
stable on-demand: `as_string()` is `noexcept` and returns empty on decode
allocation failure; `get_string()` propagates `std::bad_alloc`. Move
construction/assignment invalidate previously created views and cursors
(`view::valid()` false, `cursor::next()` returns `end`), and they are not
rebound to the destination.

Guidance: keep `lazy_scan` isolated from stable on-demand code and reacquire
handles from the moved-to document after moves. Use `get_string()` when an
allocation failure must be distinguished from an empty string; see
[json/lazy_scan.md](json/lazy_scan.md) and [usage/lazy-scan.md](../usage/lazy-scan.md).

## Recommended patterns

1. Choose the layer first: DOM for random access and checked conversion;
   on-demand for single-pass/lazy extraction and zero-copy strings; typed
   `parse<T>` for direct structs; `json::builder` for construction; `clean` for
   deterministic transforms; `parse_many` for multiple documents; `validate` or
   `validate_dom` for validation only; `patch` for RFC 6902 edits; `io` for
   files.
2. Prefer checked access over unchecked composition: `json::get<T>(doc, key)`,
   `json::get_path<T>`, `ondemand` `get<T>`/`get_path<T>`, `contains`/`find`
   before `operator[]`, and `valid()`/`failed()` before unchecked getters.
3. Do not infer presence from `is_null()` or `size()`/`empty()`; use
   `contains`/`find`/checked getters and container predicates. Check `valid()`
   before `is_null()` on DOM handles; on-demand `is_null()` is false for
   invalid handles.
4. Pass explicit `parse_options`/`builder_options`/`stream_options` whenever
   duplicate policy, depth, UTF-8, or trailing behavior matters. Use
   `duplicates = reject` for strict inputs and remember `json::builder`
   defaults to `reject` while parsers default to `last_wins`.
5. Keep conversion failures in `result`: use `try_to_document`,
   `try_stringify`, checked getters, and `builder::build()` where failures must
   be handled as values; validate `write_options` before calling throwing
   serializers or `io::write_file`. Remember `std::bad_alloc` may still
   propagate from APIs that do not document conversion to an error.
6. Use `get_path<T>` for located pointer diagnostics, `pointer::resolve` or
   `ondemand::resolve` for uniform zero-location error objects, `at`/`operator[]`
   only after type checks, and `stream_document::get_path<T>` for stream-rebased
   paths.
7. Preserve lifetime contracts: keep borrowed on-demand, stream, and borrowed
   DOM inputs alive and unmoved; treat `parse_into`/move assignment slot reuse
   as invalidating handles; use `owning_document`/`parse_many_owning`/
   `owning_document_stream` when ownership is needed.
8. Preserve determinism: use `clean::canonical`/`fingerprint` for canonical
   bytes/hashes, `clean::pretty`/`minify` when lexemes must be kept, and avoid
   relying on low-level duplicate-member documents where parsed-document lookup
   semantics are expected.

## Follow-ups

The review proposed the following tracked work; follow-up status and
migration notes are updated per row. The original review update changed
documentation only.

| Issue | Kind | Scope and migration note |
| --- | --- | --- |
| [#593](https://github.com/wilkolbrzym/reflect/issues/593) | Breaking | Unify DOM/on-demand validity, missing-key, `size`/`empty`, string-size, `number_type`, and negative-zero semantics. Migration: use `find`/`contains`/checked getters for presence, check `valid()` before `is_null()`, use container predicates before arity, use string views for string length, use input views for on-demand input size, and use typed getters for numeric decisions. |
| [#594](https://github.com/wilkolbrzym/reflect/issues/594) | Additive, later rename | Add `error::has_location()`, a fallible `write_options` validator, and a fallible file-write pattern; plan `canonical_options::ascii_only` -> `escape_non_ascii` rename with `.ascii_only = true` -> `.escape_non_ascii = true` migration. |
| [#595](https://github.com/wilkolbrzym/reflect/issues/595) | Additive | Add engine-local DOM checked getters/forwarding (`engine::value` narrow/unsigned/container getters, `engine::document` root predicates/`as_*`/`raw`) and `ondemand::owning_document` forwarding (`valid`, `token_count`, `duplicate_policy`, `index`, character-array lookups). Keep `value::get<T>` in `reflect.json` for module layering. |
| [#596](https://github.com/wilkolbrzym/reflect/issues/596) | Additive | Complete `dom::parser` overload symmetry for padded inputs/options across `parse`, `parse_into`, `validate`, `is_valid`, `parse_many`, and `validate_many`; document padded-entry-point 64-byte readability and masking contracts. |
| [#597](https://github.com/wilkolbrzym/reflect/issues/597) | Experimental | Decided chosen `lazy_scan` contract: keep `find_field`/`find_field_unordered`/`at_index` as `result<optional<view>>`, `count_elements()` as `noexcept result<size_t>`, and `root()` as `result<view>` consuming the root event; align strings with on-demand (`as_string()` is `noexcept` and returns empty on allocation/decode failure, `get_string()` propagates `std::bad_alloc`). Migration: replace callers catching allocation/decode exceptions from `as_string()` with `get_string()`; module remains experimental. See [json/lazy_scan.md](json/lazy_scan.md) and [usage/lazy-scan.md](../usage/lazy-scan.md). |

## Verification

The original review update changed documentation only; its verification was:

- Checking every behavior statement against the current source and focused
  tests (`tests/engine/test_engine.cpp`, `tests/ondemand/test_ondemand.cpp`,
  `tests/ondemand/test_lazy_scan.cpp`, `tests/api/`, `tests/conformance/`).
- `python3 scripts/ci/style_check.py` and
  `python3 scripts/ci/conformance_check.py` (documentation coverage, module
  map, and repository style).
- Relative-link validation for every Markdown link touched by this change.

No library code, signatures, or runtime behavior changed in this update; the
existing C++ test suite is unaffected.
