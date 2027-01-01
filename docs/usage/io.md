# File I/O (`reflect.json.io`)

Binary-safe helpers for reading, writing, and parsing files:

```cpp
#include <filesystem>
#include <print>
#include <string>
import reflect;

int main() {
  const std::filesystem::path base =
      std::filesystem::temp_directory_path() / "reflect_io_doc_example";
  std::filesystem::create_directories(base);
  const std::filesystem::path input_path = base / "input.json";
  const std::filesystem::path output_path = base / "output.json";

  auto written = reflect::json::io::write_text_file(
      input_path, R"({"name":"Alice","tags":["c++"]})");
  if (!written) {
    return 1;
  }

  reflect::json::parse_options options;
  options.max_depth = 128;
  auto doc = reflect::json::io::parse_file(input_path, options);
  if (!doc) {
    std::println(stderr, "{}", doc.error().message);
    return 1;
  }

  reflect::json::write_options write;
  write.pretty = true;
  auto saved = reflect::json::io::write_file(output_path, *doc, write);

  auto raw = reflect::json::io::read_text_file(output_path);
  auto text = reflect::json::io::write_text_file(base / "copy.txt",
                                                 raw.value_or(""));
  if (!saved || !raw || !text) {
    return 1;
  }
  std::println("bytes={}", raw->size());
  std::filesystem::remove_all(base);
  return 0;
}
```

- `read_text_file(path, max_bytes = max_text_file_bytes)` reads regular files
  only as exact binary bytes in binary mode with no newline translation or
  trimming. Directories and special files fail with `error_code::custom`
  (`path is a directory: '<path>'` / `not a regular file: '<path>'`).
  `max_text_file_bytes` is `std::numeric_limits<std::uint32_t>::max()`
  (4294967295), matching 32-bit engine/parser offsets. Files larger than
  `max_bytes` fail with `content too large for file '<path>'`; exactly
  `max_bytes` is accepted and `0` permits only empty files. Read allocation
  failures are returned as `custom` errors, never exceptions.
- `write_text_file(path, content)` writes exact bytes in binary mode with no
  newline translation or trimming and truncates an existing file.
- `parse_file(path, parse_options = {}, max_bytes = max_text_file_bytes)`
  reads with the same regular-file and size contract (forwarding `max_bytes`),
  parses, and returns an owning `engine::document`; parser errors are
  preserved unchanged.
- `write_file(path, doc_or_value, write_options = {})` serializes a document
  or value with `write_options` and writes the exact bytes. With `pretty = true`
  and `indent > reflect::json::max_pretty_indent` (65536), serialization throws
  `std::invalid_argument` with message
  `write_options::indent exceeds maximum supported value` before the file is
  opened. For a fallible path, call `reflect::json::validate_write_options`
  first and use `reflect::json::try_stringify` plus
  `reflect::json::io::write_text_file` for supported typed values.
- Filesystem and read-limit failures return `engine::error_code::custom` with
  a descriptive message and zero location.

The module exports `reflect::json::io::parse_options` (alias of
`engine::format::parse_options`), `write_options` (alias of
`reflect::json::write_options`), `owning_document` (alias of
`engine::document`), and `max_text_file_bytes`.

See `examples/io/io.cpp`.
