# Validation (`reflect.json.validate`)

```cpp
#include <cstddef>
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input = R"({"name":"Alice","scores":[1,2,3]})";
  auto valid = reflect::json::validate(input);
  if (!valid) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, valid.error()));
    return 1;
  }
  bool ok = reflect::json::is_valid(input);

  const std::string ndjson = "{\"id\":1}\n{\"id\":2}\n";
  auto count = reflect::json::validate_many(
      ndjson, reflect::json::stream_options{});
  if (!count) {
    // error is absolute in stream input, path "/<index>..."
    return 1;
  }
  bool many_ok = reflect::json::is_valid_many(
      ndjson, reflect::json::stream_format::whitespace_delimited);
  std::println("ok={} many_ok={} count={}", ok, many_ok, *count);
  return 0;
}
```

`validate(input, parse_options)` validates one complete JSON text through the
scanner; `is_valid` is the boolean convenience wrapper; `validate_many`
returns the document count and reports the first error with stream-relative
document paths; `is_valid_many` is its boolean wrapper. Diagnostics are the
same scanner diagnostics, with byte offset and 1-based line/column.
`validate_many` has overloads taking `stream_options`, or a `stream_format`
plus optional `parse_options`; `is_valid_many` mirrors them.

`reflect::json` also exposes the clean toolkit types and top-level convenience
functions (`minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`,
`shape`) forwarding to `reflect.json.clean`; see [clean.md](clean.md).

See `examples/validate/validate.cpp` and [stream.md](stream.md).
