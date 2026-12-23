# `reflect.json.io` API reference

Module: `reflect.json.io` (`import reflect.json.io;`). Namespace:
`reflect::json::io`. Experimental project API.

File helpers built over the DOM parser and serializer. Filesystem failures are
returned as values, never exceptions.

## Aliases

```cpp
using parse_options = engine::format::parse_options;
using write_options = reflect::json::write_options;
using owning_document = engine::document;
```

## Functions

```cpp
engine::result<std::string> read_text_file(
    const std::filesystem::path& path);

engine::result<void> write_text_file(
    const std::filesystem::path& path, std::string_view content);

engine::result<owning_document> parse_file(
    const std::filesystem::path& path,
    const parse_options& options = {});

engine::result<void> write_file(
    const std::filesystem::path& path,
    const engine::document& doc,
    const write_options& options = {});
engine::result<void> write_file(
    const std::filesystem::path& path,
    const engine::value& root,
    const write_options& options = {});
```

- `read_text_file`: reads the entire file as exact binary bytes with no
  newline translation or trimming. Returns the bytes as `result<std::string>`.
  Empty files succeed with an empty string.
- `write_text_file`: opens in binary+truncate mode and writes the exact bytes
  provided, then flushes and closes. Overwrites/truncates any existing file
  (subject to OS permissions). Empty content writes an empty file.
- `parse_file`: reads the file, then parses the bytes with
  `reflect::json::parser::parse(content, options)`. File I/O errors keep
  `error_code::custom`; JSON syntax/option errors are exactly parser errors
  (offsets/line/column relative to the file content; no filename is added).
- `write_file(path, doc, options)` and `write_file(path, root, options)`:
  serialize with `reflect::json::stringify(..., options)` and write the exact
  resulting bytes through the text writer. A `value` overload serializes that
  view (an invalid value writes `null`, matching `stringify`).

## Filesystem error contract

All filesystem failures return `engine::error` with `code == custom`, a
descriptive message, and zero offset/line/column/path:

- Read of an empty path or missing path: `file does not exist: '<path>'`.
- Read path is a directory: `path is a directory: '<path>'`.
- Other status errors: `cannot access file '<path>': <system message>`.
- Open for reading failure: `cannot open file '<path>' for reading`.
- Read failure: `failed while reading file '<path>'`.
- Write open failure (including empty path): `cannot open file '<path>' for
  writing`.
- Content larger than `std::streamsize` max: `content too large for file
  '<path>'`.
- Write/flush failure: `failed while writing file '<path>'`.
- Close failure: `failed while closing file '<path>'`.

Parse/serialize errors are propagated unchanged (parser diagnostics for
`parse_file`; `stringify` is non-failing for valid DOM values except resource
exceptions such as `std::bad_alloc`).

## Ownership and thread safety

Functions take/return ownership of strings or documents and hold no shared
state. Independent calls are safe concurrently; concurrent access to the same
path requires external synchronization. `write_file` builds the serialized
content in memory and then writes once, so the file is not opened until parsing
or serialization succeeds.
