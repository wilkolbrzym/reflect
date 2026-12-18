# Source layout

This directory is a placeholder. No source code exists yet.

All future project C++ code will be written as C++26 named modules with the
`.cppm` extension. There will be no project headers and no header-only public
API.

```text
src/
├── engine/          one format-agnostic engine
└── formats/
    └── json/        the first format
```

Future formats are added under `src/formats/<format>/`. Formats depend on the
engine; the engine never imports a format.
