# Source layout

All library C++ code under `src/` is written as C++26 named modules with the
`.cppm` extension. There are no project headers (examples and test translation
units are ordinary `.cpp` files).

```text
src/
├── reflect.cppm              project umbrella module
├── simd/
│   ├── common.cppm           reflect.simd:common
│   ├── swar.cppm             reflect.simd:swar
│   ├── sse2.cppm             reflect.simd:sse2
│   ├── sse42.cppm            reflect.simd:sse42
│   ├── avx2.cppm             reflect.simd:avx2
│   ├── avx512.cppm           reflect.simd:avx512
│   ├── neon.cppm             reflect.simd:neon
│   ├── simd.cppm             reflect.simd umbrella and runtime dispatch
│   └── README.md             ISA and compiler strategy
├── engine/
│   ├── engine.cppm           reflect.engine: flat document, value, builder, errors
│   ├── reflection.cppm       reflect.engine.reflection: ADL descriptors
│   ├── format.cppm           reflect.engine.format: format contract and options
│   └── README.md
├── format/
│   └── format.cppm           reflect.format: unified cross-format public API
├── sanitize/
│   ├── core.cppm             reflect.sanitize.core
│   ├── runtime.cppm          reflect.sanitize.runtime
│   ├── runtime_impl.cpp      ReflectSan runtime implementation unit
│   ├── shadow.cppm           reflect.sanitize.shadow
│   └── sanitize.cppm         reflect.sanitize umbrella
└── formats/
    └── json/
        ├── scanner.cppm      reflect.json.scanner
        ├── scanner_impl.cpp  Scanner implementation unit
        ├── clean.cppm        reflect.json.clean
        ├── ondemand.cppm     reflect.json.ondemand
        ├── lazy_scan.cppm    reflect.json.lazy_scan
        ├── stream.cppm       reflect.json.stream
        ├── validate.cppm     reflect.json.validate
        ├── lexer.cppm        reflect.json.lexer
        ├── parser.cppm       reflect.json.parser
        ├── float_format.cppm reflect.json.float_format
        ├── float_format_tables.cpp Float formatting tables implementation unit
        ├── serializer.cppm   reflect.json.serializer
        ├── reflect.cppm      reflect.json.reflect
        ├── builder.cppm      reflect.json.builder
        ├── io.cppm           reflect.json.io
        ├── patch.cppm        reflect.json.patch
        ├── pointer.cppm      reflect.json.pointer
        ├── dom.cppm          reflect.json.dom
        ├── format.cppm       reflect.json.format adapter for reflect.format
        ├── json.cppm         reflect.json umbrella
        └── README.md
```

Dependency rules:

- `engine/` and `simd/` contain no format-specific code and import no format.
- Formats may import the engine, engine reflection, format contract, SIMD
  modules, and sibling modules of the same format; the engine never imports a
  format.
- A format module must not import another format's modules.
- Format-level helper modules (builder, io, patch, stream, validate, clean)
  sit above the format's parser/scanner/serializer and are exported by the
  format umbrella; the low-level `reflect.json.lexer` module is not
  re-exported by `reflect.json`. These modules do not change engine boundaries.
- Future formats live under `src/formats/<format>/` and follow the same
  boundary; see `docs/format-guide.md`.
