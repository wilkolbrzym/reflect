# `reflect.json.io` API reference

Module: `reflect.json.io` (`import reflect.json.io;`). Namespace:
`reflect::json::io`. Experimental project API.

File helpers built over the DOM parser and serializer. Filesystem failures and
read allocation failures are returned as values, never exceptions.

## Aliases

```cpp
using parse_options = engine::format::parse_options;
using write_options = reflect::json::write_options;
using owning_document = engine::document;
```

## Constants

```cpp
inline constexpr std::size_t max_text_file_bytes =
    std::numeric_limits<std::uint32_t>::max();
```

Default byte limit for `read_text_file` and `parse_file`, matching the 32-bit
byte offsets used by engine documents and scanner/parser inputs. Callers may
pass a smaller `max_bytes` limit.

## Functions

```cpp
engine::result<std::string> read_text_file(
    const std::filesystem::path& path,
    std::size_t max_bytes = max_text_file_bytes);

engine::result<void> write_text_file(
    const std::filesystem::path& path, std::string_view content);

engine::result<owning_document> parse_file(
    const std::filesystem::path& path,
    const parse_options& options = {},
    std::size_t max_bytes = max_text_file_bytes);

engine::result<void> write_file(
    const std::filesystem::path& path,
    const engine::document& doc,
    const write_options& options = {});
engine::result<void> write_file(
    const std::filesystem::path& path,
    const engine::value& root,
    const write_options& options = {});
```

- `read_text_file`: reads an entire regular file as exact binary bytes with no
  newline translation or trimming. Returns the bytes as `result<std::string>`.
  Empty files succeed with an empty string. Non-regular files and files larger
  than `max_bytes` are rejected; see
  [Read limits and regular files](#read-limits-and-regular-files).
- `write_text_file`: opens in binary+truncate mode and writes the exact bytes
  provided, then flushes and closes. Overwrites/truncates any existing file
  (subject to OS permissions). Empty content writes an empty file.
- `parse_file`: reads the regular file with
  `read_text_file(path, max_bytes)`, then parses the bytes with
  `reflect::json::parser::parse(content, options)`. File I/O errors keep
  `error_code::custom`; JSON syntax/option errors are exactly parser errors
  (offsets/line/column relative to the file content; no filename is added).
- `write_file(path, doc, options)` and `write_file(path, root, options)`:
  serialize with `reflect::json::stringify(..., options)` and write the exact
  resulting bytes through the text writer. A `value` overload serializes that
  view (an invalid value writes `null`, matching `stringify`).

## Read limits and regular files

- `read_text_file` and `parse_file` read regular files only. Symlinks are
  resolved by the filesystem status check; directories and special files
  (devices, pipes, sockets) are rejected before the file is opened.
- `max_text_file_bytes` is `std::numeric_limits<std::uint32_t>::max()`
  (4294967295), matching the 32-bit byte offsets used by engine documents and
  the parser/scanner. Both functions default to this limit and accept a
  smaller `max_bytes` as their last argument.
- A file of exactly `max_bytes` bytes succeeds; a larger file returns
  `content too large for file '<path>'`. A `max_bytes` of `0` accepts only an
  empty file. The limit is checked against the discovered file size before
  opening and again per read chunk, so a file that grows past the limit also
  fails.
- Read allocation failures never escape as exceptions: `std::bad_alloc` and
  `std::length_error` are converted to the `custom` errors listed below.
- `parse_file` forwards `max_bytes` to `read_text_file` unchanged before
  parsing.

## Filesystem and read error contract

All filesystem and read-limit failures return `engine::error` with
`code == custom`, a descriptive message, and zero offset/line/column/path:

- Read of an empty path or missing path: `file does not exist: '<path>'`.
- Read path containing a NUL byte: `cannot access file '<path>': path contains
  a NUL byte`.
- Read path is a directory: `path is a directory: '<path>'`.
- Read path is not a regular file (device, pipe, socket): `not a regular file:
  '<path>'`.
- Other status/size errors: `cannot access file '<path>': <system message>`.
- Read file larger than `max_bytes` (discovered size or read chunk):
  `content too large for file '<path>'`.
- Open for reading failure: `cannot open file '<path>' for reading`.
- Read failure: `failed while reading file '<path>'`.
- Read allocation failure (`std::bad_alloc`):
  `failed to allocate memory while reading file '<path>'`; a
  `std::length_error` while growing the buffer reports
  `content too large for file '<path>'`. If formatting that error message
  itself fails with `std::bad_alloc`, the returned custom error uses the
  allocation-free message `out of memory`.
- Write path containing a NUL byte: `cannot open file '<path>' for writing:
  path contains a NUL byte`.
- Write open failure (including empty path): `cannot open file '<path>' for
  writing`.
- Content larger than `std::streamsize` max on write: `content too large for
  file '<path>'`.
- Write/flush failure: `failed while writing file '<path>'`.
- Close failure: `failed while closing file '<path>'`.

Parse errors are propagated unchanged (parser diagnostics for `parse_file`).
`write_file` serializes with `reflect::json::stringify(doc_or_value, options)`
without catching option-validation failures: `write_options` with
`pretty = true` and `indent > reflect::json::max_pretty_indent` (65536) throws
`std::invalid_argument` with message
`write_options::indent exceeds maximum supported value`, and no file is opened.
Otherwise `stringify` is non-failing for valid DOM values except resource
exceptions such as `std::bad_alloc`.

Callers that want option and serialization failures as `result` values can use
the fallible pattern without changing `write_file` signatures:

```cpp
const auto validated = reflect::json::validate_write_options(options);
if (!validated) {
  return validated;
}
const auto text = reflect::json::try_stringify(value, options);
if (!text) {
  return text;
}
return reflect::json::io::write_text_file(path, *text);
```

`try_stringify` covers supported typed values and returns the same option,
conversion, and nesting errors as `result`; `validate_write_options` checks
options before calling `stringify` for documents or values. `write_file`
remains unchanged and still propagates serializer exceptions.

## Ownership and thread safety

Functions take/return ownership of strings or documents and hold no shared
state. Independent calls are safe concurrently; concurrent access to the same
path requires external synchronization. `write_file` builds the serialized
content in memory and then writes once, so the file is not opened until parsing
or serialization succeeds.
