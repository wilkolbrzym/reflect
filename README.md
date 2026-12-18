<p align="center">
  <a href="https://en.cppreference.com/w/cpp/26">
    <img src="https://isocpp.org/files/img/cpp_logo.png" alt="C++" height="96">
  </a>
</p>

<h1 align="center">reflect</h1>

<p align="center">
  <a href="https://en.cppreference.com/w/cpp/26"><img alt="C++26" src="https://img.shields.io/badge/C%2B%2B-26-00599C?style=for-the-badge&amp;logo=cplusplus&amp;logoColor=white"></a>
  <a href="https://en.cppreference.com/w/cpp/language/modules"><img alt="C++ modules" src="https://img.shields.io/badge/C%2B%2B-modules-00599C?style=for-the-badge"></a>
  <a href="https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2996r12.html"><img alt="Reflection" src="https://img.shields.io/badge/reflection-experimental-6f42c1?style=for-the-badge"></a>
  <a href="#status"><img alt="Status: experimental" src="https://img.shields.io/badge/status-experimental-orange?style=for-the-badge"></a>
</p>

> [!WARNING]
> Reflect is fully experimental. There is no code in this repository yet.
> It contains only the planned folder structure and preliminary documentation.
> There is no JSON parser, no engine implementation, no tests, and no build.

Reflect is a C++26 project sketch for one format-agnostic engine with many
format frontends. JSON will be the first format. More formats are planned
later. Every future C++ source file will be a C++ named module.

## Status

| Area | State |
| --- | --- |
| Repository structure | Defined |
| Preliminary documentation | Defined |
| Engine | Planned, no code |
| JSON format | Planned, no code |
| Additional formats | Planned, no code |
| Tests and benchmarks | Planned, no code |

This repository is a sketch, not a library. It exists to agree on the shape of
the project before implementation starts.

## One engine, many formats

```mermaid
flowchart LR
  engine["reflect.engine<br/>format-agnostic engine"]
  json["reflect.json<br/>first format"]
  future["reflect.&lt;format&gt;<br/>future formats"]

  json --> engine
  future --> engine
```

The engine must not depend on any format. Each format depends on the engine.
JSON is the first format, not the architecture.

## Rules for future code

- C++26 only. No compatibility layer for C++20 or C++23.
- C++ named modules only. No project headers and no header-only public API.
- One format-agnostic engine. Formats are modules under `src/formats/`.
- Formats depend on the engine. The engine never imports a format.
- Largest available stable GCC, Clang, and MSVC toolchains are the target.
- No third-party runtime dependency without a design discussion.
- No emoji in repository text.

These rules are documented now so the first implementation commit does not
invent a different architecture by accident.

## Planned structure

```text
.
├── .github/                issue forms, PR policy, labels
├── benchmarks/             future benchmark harnesses
├── docs/
│   ├── architecture.md     engine, formats, module boundaries
│   └── roadmap.md          planned milestones
├── examples/               future examples
├── src/
│   ├── engine/             the single format-agnostic engine
│   └── formats/
│       └── json/           the first format
├── tests/                  future tests
├── CONTRIBUTING.md
├── LICENSE
├── README.md
└── SECURITY.md
```

Empty directories contain a short `README.md` that explains their future
purpose. No source files, build files, or test files exist yet.

## What exists today

- Folder structure for the engine, formats, tests, examples, and benchmarks.
- Preliminary documentation for the engine and module boundaries.
- Issue forms, a pull request policy, and a label catalog.
- Project policies for contributions, security, and conduct.

## What does not exist

- A JSON parser or lexer.
- A JSON value model or public API.
- A compiled engine or any C++ source.
- Tests, benchmarks, or a build system.
- Releases or compatibility promises.

## Roadmap

- [x] Define the folder structure.
- [x] Define one engine and many formats as the architecture.
- [x] Decide that all future code uses C++26 modules.
- [ ] Write the engine API sketch.
- [ ] Add the JSON format sketch.
- [ ] Add the first modules and a build system.
- [ ] Add tests and benchmarks.
- [ ] Add more formats after JSON is complete.

See [docs/roadmap.md](docs/roadmap.md) for the longer version.

## Contributing

Issues and Discussions are open to everyone. Pull requests are limited to the
maintainer while the structure and API are unsettled. Read
[CONTRIBUTING.md](CONTRIBUTING.md) before proposing a change.

Security reports should follow [SECURITY.md](SECURITY.md) and must not be
opened as public issues.

## License

Reflect is available under the [MIT License](LICENSE).
