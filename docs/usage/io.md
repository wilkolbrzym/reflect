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

- `read_text_file(path)` / `write_text_file(path, content)` read and write
  exact bytes in binary mode with no newline translation or trimming.
  `write_text_file` truncates an existing file.
- `parse_file(path, parse_options = {})` reads, parses, and returns an owning
  `engine::document`; parser errors are preserved unchanged.
- `write_file(path, doc_or_value, write_options = {})` serializes a document
  or value with `write_options` and writes the exact bytes.
- Filesystem failures return `engine::error_code::custom` with a descriptive
  message and zero location.

The module exports `reflect::json::io::parse_options` (alias of
`engine::format::parse_options`), `write_options` (alias of
`reflect::json::write_options`), and `owning_document` (alias of
`engine::document`).

See `examples/io/io.cpp`.
