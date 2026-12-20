# Source layout

All project C++ code is written as C++26 named modules with the `.cppm`
extension. There are no project headers.

```text
src/
├── reflect.cppm              project umbrella module
├── engine/
│   ├── engine.cppm           reflect.engine: flat document, value, builder
│   └── reflection.cppm       reflect.engine.reflection: ADL descriptors
└── formats/
    └── json/
        ├── lexer.cppm        reflect.json.lexer
        ├── parser.cppm       reflect.json.parser
        ├── serializer.cppm   reflect.json.serializer
        ├── reflect.cppm      reflect.json.reflect
        └── json.cppm         reflect.json umbrella
```

Dependency rules:

- `engine/` contains no JSON code and imports no format.
- `formats/json/` may import the engine; the engine never imports a format.
- Future formats live under `src/formats/<format>/` and follow the same
  boundary.
