# Serialization options

`reflect::json::write_options` controls JSON output for both DOM values and
typed values:

```cpp
struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;
  bool escape_non_ascii = false;
  bool trailing_newline = false;
};
```

```cpp
#include <print>
#include <string>
#include <tuple>
#include <vector>
import reflect;

struct person {
  std::string name;
  int age = 0;
  std::vector<int> scores;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
      reflect::engine::field{"scores", &person::scores},
  };
}

int main() {
  auto doc = reflect::json::parse(R"({"name":"Alice","age":30})");
  if (!doc) {
    return 1;
  }
  reflect::json::write_options options;
  options.pretty = true;
  options.sort_keys = true;
  options.escape_non_ascii = true;

  const std::string text = reflect::json::stringify(*doc, options);
  std::string buffer;
  reflect::json::stringify_to(buffer, person{"Alice", 30, {1, 2}}, options);
  std::println("{}", text);
  std::println("{}", buffer);
  return 0;
}
```

- `pretty` indents objects and arrays with `indent` spaces per level and uses
  `": "` after keys; empty containers stay `[]` and `{}`; scalar roots print
  without added newlines unless `trailing_newline` is true. When `pretty` is
  true, `indent` must not exceed `reflect::json::max_pretty_indent` (65536);
  larger values throw `std::invalid_argument` with message
  `write_options::indent exceeds maximum supported value`.
- `sort_keys` sorts object keys recursively by decoded UTF-8 byte order.
- `escape_non_ascii` encodes non-ASCII code points as `\uXXXX` (with surrogate
  pairs above `U+FFFF`); invalid bytes are escaped as `\u00XX` so output stays
  valid JSON.
- `trailing_newline` appends one `\n`.
- `stringify_to` validates options before clearing the target string, then
  clears it and reuses its capacity; an invalid pretty indent leaves `out`
  unchanged and throws `std::invalid_argument` on document/value inputs.
- The serializer works from DOM values with its shortest round-trip float and
  double formatter; it normalizes number and string spellings. Use `reflect.json.clean` when lexeme or token
  preservation is required.
- `stringify<T>` and `stringify_to<T>` accept the same options. Supported flat
  typed values use a direct typed writer with default options or with `pretty`
  enabled and `sort_keys` false; other non-default option combinations,
  unsupported direct types, and `reflect_bases` types go through
  `engine::to_document` and the document serializer. Options are validated
  before output, so an `indent` above `max_pretty_indent` throws
  `std::invalid_argument` and `stringify_to` leaves the target unchanged.
  Unlisted `reflect_enum` values and reflection depth overflow throw from
  `stringify<T>`;
  `reflect::json::try_stringify<T>` returns the same failures as
  `engine::result<std::string>` errors with field/index paths.
- `stringify` accepts `engine::document`, `engine::value`, and typed values.
  Non-finite doubles serialize as `null`.

See `examples/basic/dom.cpp` for compact/pretty output and
[clean.md](clean.md) for lexeme-preserving formatting.
