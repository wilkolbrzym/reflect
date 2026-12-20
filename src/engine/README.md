# Engine

`reflect.engine` is the single format-agnostic engine.

- `engine.cppm`: flat arena-backed `document`, lightweight `value` views, and
  bottom-up `builder`.
- `reflection.cppm`: ADL `reflect_fields` descriptors plus `to_document` and
  `from_document` for scalars, strings, vectors, optionals, and nested
  reflectable structs.
- `format.cppm`: `reflect.engine.format`, the small format frontend contract.
  It defines `parse_options`, the `format_frontend` concept, and generic
  `parse`, `parse_typed`, `stringify_document`, `stringify`, and
  `format_name` adapters over ADL hooks.

A format frontend is a default-constructible tag type with ADL customization
functions in its namespace:

```cpp
std::string_view format_name(const FormatTag&);
reflect::engine::result<reflect::engine::document> format_parse(
    const FormatTag&, std::string_view, reflect::engine::format::parse_options);
std::string format_stringify(
    const FormatTag&, const reflect::engine::document&);
```

The engine contains no format-specific code and imports no format module.
Errors are values with byte offsets; parsing and reflection never throw for
malformed input.

The stable reflection customization is a function in the user's namespace:

```cpp
auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}
```

GCC 16 and GCC 17 implement P2996 `std::meta` with `-freflection`; Clang 23
does not yet. The ADL layer is the portable cross-compiler interface.
