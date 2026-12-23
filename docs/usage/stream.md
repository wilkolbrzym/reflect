# Document streams (`reflect.json.stream`)

Multi-document parsing supports several framing conventions without
materializing a DOM per document:

```cpp
#include <cstddef>
#include <cstdint>
#include <print>
#include <string>
#include <tuple>
import reflect;

struct record {
  int id = 0;
  std::string name;
};

auto reflect_fields(const record&) {
  return std::tuple{
      reflect::engine::field{"id", &record::id},
      reflect::engine::field{"name", &record::name},
  };
}

int main() {
  const std::string ndjson =
      "{\"id\":1,\"name\":\"one\"}\n"
      "{\"id\":2,\"name\":\"two\"}\n"
      "{\"id\":3,\"name\":\"three\"}\n";

  auto stream = reflect::json::parse_many(ndjson);
  for (const auto& doc : stream) {
    auto id = doc.get<int>("id");
    if (!id) {
      return 1;
    }
    std::size_t position = doc.index();
    std::size_t offset = doc.offset();
    std::println("index={} offset={} id={}", position, offset, *id);
  }

  if (stream.failed()) {
    const reflect::engine::error& problem = *stream.error();
    std::println(stderr, "{}",
                 reflect::engine::format_error(ndjson, problem));
    return 1;
  }

  // Explicit format and parse options:
  reflect::json::stream_options options;
  options.format = reflect::json::stream_format::newline_delimited;
  options.value_options.duplicates =
      reflect::engine::format::duplicate_keys::reject;
  auto strict = reflect::json::parse_many(ndjson, options);
  std::size_t count = 0;
  for (const auto& doc : strict) {
    if (!doc.valid()) {
      return 1;
    }
    ++count;
  }
  if (strict.failed()) {
    return 1;
  }

  // Owning stream and typed collection:
  auto owned = reflect::json::parse_many_owning(
      ndjson, reflect::json::stream_format::whitespace_delimited);
  auto records = reflect::json::parse_many_typed<record>(ndjson);
  if (!records) {
    return 1;
  }
  std::println("count={} owned_size={} typed={} first={}", count, owned.size(),
               records->size(), records->front().name);
  return 0;
}
```

`stream_format` values: `whitespace_delimited` (default; NDJSON/JSON Lines),
`newline_delimited` (one document per line, blank lines skipped, no raw LF
inside a document), `comma_delimited` (single comma separators, no trailing or
repeated commas), `comma_delimited_array` (a single array whose elements are
yielded as documents, no trailing comma or trailing content), and
`json_sequence` (RFC 7464 style `0x1E` record separators with optional JSON
whitespace). `parse_many_typed<T>` rejects `T` with `string_view` members at
compile time.

Framing errors use path `/<next-document-index>`; document errors use
`/<document-index>...`, are offset-rebased to the full stream, and carry
line/column. `parse_many` borrows input; keep it alive and unmoved.
`parse_many_owning` stores input in move-stable heap storage. Range-for stops
at the first error; inspect `failed()`/`error()`. `stream_document` exposes
`index()`, `offset()`, `source()`, `document()`, `root()`, `type()`,
`get<T>()`, `get<T>(key)`, `get_path<T>(pointer)`, and `to<T>()` (alias of
`get<T>`).

`reflect::json` re-exports `document_stream`, `owning_document_stream`,
`parse_many`, `parse_many_owning`, `parse_many_typed`, `stream_document`,
`stream_format`, and `stream_options`.

See `examples/stream/stream.cpp` and [validate.md](validate.md) for
multi-document validation.
