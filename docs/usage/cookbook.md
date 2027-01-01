# Cookbook

Task-oriented recipes showing where to start for each feature. Every recipe
links to a runnable example under `examples/`. For cross-mode semantics, error
surfaces, writer option defaults, and follow-up API work, see the
[API ergonomics review](../api/ergonomics-review.md).

## Choose an access mode

| Need | Use | Reference |
| --- | --- | --- |
| Random access, multiple lookups, conversion paths, mutation via Patch | DOM (`reflect::json::parse`) | [dom.md](dom.md) |
| Single-pass extraction with minimal allocation and zero-copy strings | On-demand (`reflect::json::ondemand::parse`) | [ondemand.md](ondemand.md) |
| Parse directly into C++ structs or serialize structs | Typed reflection (`reflect::json::parse<T>`, `stringify`) | [typed-reflection.md](typed-reflection.md) |
| Structural cleanup, canonical output, hashing, schema summary | Clean toolkit (`reflect::json.clean`) | [clean.md](clean.md) |
| Many JSON documents in one buffer | Streams (`parse_many`) | [stream.md](stream.md) |
| Validate without retaining a document | Validation (`validate` for grammar/bytes, `dom::parser::validate_dom` for DOM acceptance) | [validate.md](validate.md) |
| Construct JSON programmatically | Fluent builder (`reflect::json::builder`) | [builder.md](builder.md) |

## Parse, inspect, and serialize

Use checked accessors when a missing or mistyped field should be reported
rather than silently returning a null view. `examples/basic/dom.cpp` shows DOM
access, checked `get<T>`, missing-key diagnostics, compact output, and sorted
pretty output. A DOM object lookup for a missing key returns a stored null node,
so use `contains`/`find`/checked `get<T>` for presence instead of `is_null()`.

```cpp
auto doc = reflect::json::parse(input);
if (!doc) {
  return 1;
}
auto name = reflect::json::get<std::string>(*doc, "name");
auto score = reflect::json::get_path<double>(*doc, "/scores/1");
```

With `parse_options`, set `duplicates = duplicate_keys::reject` for strict
input, `max_depth` for explicit nesting limits, and `validate_utf8 = false`
only when raw string bytes are not UTF-8. See
[errors-and-options.md](errors-and-options.md).

## Lazy access with on-demand

```cpp
auto doc = reflect::json::ondemand::parse(text);
if (!doc) {
  return 1;
}
for (auto item : doc->root()["items"].elements()) {
  auto id = item["id"].get_int64();
  if (!id) {
    return 1;
  }
}
```

Keep the input buffer alive while the borrowed document is used, or call
`parse_owning(std::string)` to own it. See
`examples/ondemand/ondemand.cpp`.

## Work with C++ types

Define a `reflect_fields` overload returning `reflect::engine::field`
descriptors, then use `reflect::json::stringify` and
`reflect::json::parse<T>`. Add a `reflect_enum` overload for string-named
enums and `reflect_bases` for public base classes. See
`examples/typed/reflection.cpp` and
[typed-reflection.md](typed-reflection.md).

## Clean and compare documents

- `reflect::json::clean::minify` strips whitespace without changing lexemes.
- `canonical` produces a deterministic byte representation for hashing or
  comparison; `fingerprint` hashes that default canonical form.
- `pretty` preserves scalar and key lexemes, with optional key sorting.
- `prune` removes nulls and empty containers recursively.
- `merge` supports deep object merging with `prefer_left`/`prefer_right`/
  `reject` conflict policies and optional array concatenation.
- `shape` summarizes structure for a value or array of objects.

See `examples/clean/clean.cpp` and [clean.md](clean.md).

## Stream and validate batches

`parse_many` yields `stream_document` handles with `index()`, `offset()`,
`root()`, and typed `get<T>()`. Choose the framing with `stream_format`
(`whitespace_delimited`, `newline_delimited`, `comma_delimited`,
`comma_delimited_array`, `json_sequence`). `validate_many` validates every
document and returns the count with stream-relative error paths. See
`examples/stream/stream.cpp`, `examples/validate/validate.cpp`,
[stream.md](stream.md), and [validate.md](validate.md).

## Apply and generate JSON Patch

```cpp
auto patched = reflect::json::patch::apply_patch(target_json, patch_json);
auto patch = reflect::json::patch::diff_json(left_json, right_json);
```

Textual and in-memory overloads never modify the target; semantic failures
return `conflict`, `invalid_pointer`, `missing_key`, `out_of_range`, or
`type_mismatch` with a path. See `examples/patch/patch.cpp` and
[patch.md](patch.md).

## Build JSON and write files

Use `reflect::json::builder` for fluent construction with `begin_object()`,
`key()`, `value<T>()`, `end_object()`, and `build()`/`str()`. Use
`reflect::json::io` for exact-byte file reads/writes (`read_text_file`,
`write_text_file`) and JSON file helpers (`parse_file`, `write_file`). See
`examples/builder/builder.cpp`, `examples/io/io.cpp`,
[builder.md](builder.md), and [io.md](io.md).

## Diagnose errors

Call `reflect::engine::format_error(input, error)` to render a line/column/byte
diagnostic with a path and source caret; inspect `error.code`,
`error.offset`, `error.line`, `error.column`, and `error.path` directly when
machine handling is needed. See `examples/diagnostics/errors.cpp` and
[errors-and-options.md](errors-and-options.md).

## Examples by feature

| Feature | Example source | CTest test | Labels |
| --- | --- | --- | --- |
| DOM parse/stringify | `examples/basic/dom.cpp` | `examples.dom` | `examples;basic` |
| On-demand access | `examples/ondemand/ondemand.cpp` | `examples.ondemand` | `examples;ondemand` |
| Typed reflection | `examples/typed/reflection.cpp` | `examples.reflection` | `examples;typed` |
| Clean toolkit | `examples/clean/clean.cpp` | `examples.clean` | `examples;clean` |
| Streams | `examples/stream/stream.cpp` | `examples.stream` | `examples;stream` |
| Validation | `examples/validate/validate.cpp` | `examples.validate` | `examples;validate` |
| JSON Patch | `examples/patch/patch.cpp` | `examples.patch` | `examples;patch` |
| Builders | `examples/builder/builder.cpp` | `examples.builder` | `examples;builder` |
| File I/O | `examples/io/io.cpp` | `examples.io` | `examples;io` |
| Diagnostics | `examples/diagnostics/errors.cpp` | `examples.errors` | `examples;diagnostics` |
| SIMD controls | `examples/simd/simd.cpp` | `examples.simd` | `examples;simd` |

Run them with:

```bash
ctest --test-dir build/gcc-debug -L '^examples$' --output-on-failure
```

## Migration notes

- Examples moved from flat files in `examples/` to domain subfolders
  (`examples/basic/`, `examples/ondemand/`, and so on); update scripts that
  referenced `examples/basic.cpp`, `examples/ondemand.cpp`, or
  `examples/reflective.cpp`.
- Focused test sources live under `tests/<domain>/`; test names and CTest
  selection labels are unchanged.
- The former single-page guide at `docs/usage.md` is now an index over
  `docs/usage/`; section content moved to the focused pages listed in
  [README.md](README.md).
- Experimental `reflect.json.lazy_scan` keeps the #597 accessor return shapes:
  `find_field`/`find_field_unordered`/`at_index` return
  `result<std::optional<view>>`, `count_elements()` is a `noexcept`
  `result<std::size_t>`, and `root()` returns `result<view>` consuming the
  root event. `view::as_string()` is now `noexcept` and returns empty on
  non-string, decode allocation failure, or defensive decode failure; migrate
  callers that caught `std::bad_alloc` (or `std::runtime_error`) from
  `as_string()` to `get_string()`, which returns checked diagnostics and
  propagates `std::bad_alloc` on allocation failure. See
  [lazy-scan.md](lazy-scan.md).
