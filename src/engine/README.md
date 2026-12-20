# Engine

`reflect.engine` is the single format-agnostic engine.

- `engine.cppm`: flat arena-backed `document`, lightweight `value` views, and
  bottom-up `builder`.
- `reflection.cppm`: ADL `reflect_fields` descriptors plus `to_document` and
  `from_document` for scalars, strings, vectors, optionals, and nested
  reflectable structs.

The engine contains no JSON code and imports no format module. Errors are
values with byte offsets; parsing and reflection never throw for malformed
input.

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
