# MVP contract: engine and JSON format

> [!NOTE]
> Historical MVP contract, kept for reference. Its signatures predate the
> current API; use `docs/api-reference.md` for current signatures and behavior.

This is the historical implementation contract for the first working
skeleton. The contract was deliberately small so independent module
workstreams could proceed without inventing incompatible APIs.

## Non-negotiables

- C++26 only.
- C++ named modules only. No project headers.
- One format-agnostic engine: `reflect.engine`.
- JSON is a format built on top of the engine, not part of the engine.
- Formats depend on the engine; the engine never imports a format.
- Parse failures are values (`std::expected`), not exceptions.
- No third-party runtime dependencies.
- No emoji.
- Latest stable GCC and Clang must build the tree with modules.

## Module and file map

| Module | File | Initial responsibility |
| --- | --- | --- |
| `reflect.engine` | `src/engine/engine.cppm` | engine and build |
| `reflect.engine.reflection` | `src/engine/reflection.cppm` | reflection and serialization |
| `reflect.json.lexer` | `src/formats/json/lexer.cppm` | lexer |
| `reflect.json.parser` | `src/formats/json/parser.cppm` | parser |
| `reflect.json.serializer` | `src/formats/json/serializer.cppm` | reflection and serialization |
| `reflect.json.reflect` | `src/formats/json/reflect.cppm` | reflection and serialization |
| `reflect.json` | `src/formats/json/json.cppm` | parser |
| `reflect` | `src/reflect.cppm` | engine and build |

The umbrella module `reflect` exports the engine, reflection, and JSON modules.

## Engine API

`reflect.engine` owns a flat, arena-backed document. Values are lightweight
views into a document. A document is move-only.

```cpp
export module reflect.engine;

export namespace reflect::engine {

enum class kind : std::uint8_t {
  null_value, boolean, integer, floating, string, array, object
};

struct error {
  std::size_t offset = 0;
  std::string message;
};

template <class T>
using result = std::expected<T, error>;

class document;

class value {
 public:
  value() noexcept = default;

  kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t index) const noexcept;
  std::string_view key_at(std::size_t index) const noexcept;
};

class builder {
 public:
  builder();

  std::uint32_t make_null();
  std::uint32_t make_bool(bool value);
  std::uint32_t make_int64(std::int64_t value);
  std::uint32_t make_double(double value);
  std::uint32_t make_string(std::string_view value);

  struct object_entry {
    std::string_view key;
    std::uint32_t value;
  };

  std::uint32_t make_array(std::vector<std::uint32_t> elements);
  std::uint32_t make_object(std::vector<object_entry> members);

  document finish(std::uint32_t root_index);
};

class document {
 public:
  document() = default;
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  value root() const noexcept;
  std::size_t node_count() const noexcept;
};

}  // namespace reflect::engine
```

Semantics:

- Node `0` is always a null node. Missing keys and out-of-range indices return
  the null view.
- `as_*` on the wrong type returns the zero/empty value; callers check `is_*`.
- `make_string` and `make_object` copy string bytes into the document.
- `value` views remain valid while their document is alive.
- `document` is move-only.

## Engine reflection API

GCC 16 and GCC 17 snapshots expose P2996 `std::meta` reflection with
`-freflection`. The stable cross-compiler layer is an ADL customization point:
an explicit template specialization such as `reflect<T>::fields` is not
visible across module boundaries, so GCC 16/17 and Clang 23 use the portable
ADL layer.

The user defines a function in the type's namespace:

```cpp
struct person {
  std::string name;
  int age;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}
```

`reflect.engine.reflection` exports:

```cpp
template <class T>
struct field {
  std::string_view name;
  T member;
};

template <class T>
document to_document(const T& value);

template <class T>
result<T> from_document(const document& doc);
```

Inside the module the descriptor is discovered by unqualified
`reflect_fields(value)`, which enables argument-dependent lookup at
instantiation time.

Supported types: bool, integral, floating, `std::string`, `std::string_view`,
`std::vector<T>`, `std::optional<T>`, and types with an ADL `reflect_fields`
descriptor.

## JSON lexer API

`reflect.json.lexer` exports a cursor over a byte buffer:

```cpp
enum class token_kind { ... };

struct cursor {
  std::string_view input;
  std::size_t pos = 0;

  bool eof() const noexcept;
  char peek() const noexcept;
  void skip_whitespace() noexcept;

  bool consume_literal(std::string_view literal) noexcept;

  // Assumes input[pos] == '"'. Decodes the string into out and advances past
  // the closing quote. On failure fills err and returns false.
  bool scan_string(std::string& out, engine::error& err);

  // Scans a JSON number lexeme. On failure fills err and returns false.
  bool scan_number(std::string_view& raw, engine::error& err);
};
```

The lexer owns JSON syntax validation: escape sequences, control characters,
UTF-8, and number grammar. Error offsets are byte offsets in the original
input.

## JSON parser API

`reflect.json.parser` exports `parse(std::string_view)` in namespace
`reflect::json::parser`. The `reflect.json.reflect` module adds the public
`reflect::json::parse(std::string_view)` wrapper alongside `parse<T>`:

```cpp
engine::result<engine::document> parse(std::string_view input);
```

Parser rules:

- Recursive descent, with an explicit nesting depth limit.
- Builds the engine document with `engine::builder`.
- Uses `std::from_chars` for number conversion.
- Surface syntax errors with byte offsets.
- No exceptions for malformed JSON.

`reflect.json` umbrella exports parser, serializer, and reflection modules.

## JSON serializer API

`reflect.json.serializer` exports:

```cpp
std::string stringify(const engine::document& doc);
std::string stringify(const engine::value& value);
```

The output is compact JSON. Strings are escaped correctly; numbers use
`std::to_chars`.

## JSON reflection API

`reflect.json.reflect` exports:

```cpp
template <class T>
engine::result<T> parse(std::string_view input);

template <class T>
std::string stringify(const T& value);
```

`parse<T>` parses a document and converts it with `engine::from_document<T>`.
`stringify<T>` converts with `engine::to_document(value)` and serializes the
result.

## Build

- CMake 4.0 or newer, Ninja generator.
- `FILE_SET CXX_MODULES`; no headers in the library.
- Presets: `gcc-debug`, `gcc-release` (`gcc-16`/`g++-16`), `clang-debug`,
  `clang-release` (`clang-23`/`clang++-23`).
- Warnings are errors in presets.
- Tests, examples, and benchmarks are separate targets linking `reflect::reflect`.

## Performance rules

- Reserve output buffers when the size is known.
- Avoid per-value heap allocation in parser hot paths.
- Use lookup tables or SWAR for whitespace, string scanning, and escapes.
- Use `std::from_chars` for numbers.
- Keep templates shallow and modules small for compile time.
- Benchmark before making SIMD or reflection claims.
