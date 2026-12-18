# Contributing to Reflect

Reflect is a fully experimental C++26 project sketch. There is no code in the
repository yet: only the planned folder structure, preliminary documentation,
and GitHub project policy.

## Issues and discussions

Issues and Discussions are open to everyone.

Use an issue for:

- A concrete documentation or structure problem.
- A feature request for the project skeleton.
- An experiment proposal.

Use Discussions for early ideas, architecture questions, and C++26 module
observations.

## Pull requests

Pull requests are limited to the maintainer while the structure and engine API
are unsettled. Pull requests from other accounts are closed automatically by
`.github/workflows/pr-guard.yml`.

If you want to propose code, open an issue first. Do not implement a large
change before the design is accepted.

## Current scope

The current phase is documentation and structure only.

Not in scope yet:

- JSON parser or lexer.
- Engine implementation.
- C++ modules and build files.
- Tests, examples, or benchmarks.
- Releases or compatibility promises.

## Architecture rules

These rules apply to future code:

- C++26 only. No C++20 or C++23 compatibility path.
- C++ named modules only. No project headers and no header-only public API.
- One format-agnostic engine.
- Formats depend on the engine; the engine never imports a format.
- JSON is the first format, not the architecture.
- Target the latest stable GCC, Clang, and MSVC toolchains.
- No third-party runtime dependency without a design discussion.
- No emoji in source, documentation, commits, issues, or pull requests.

The engine and format boundary is documented in
[docs/architecture.md](docs/architecture.md).

## Labels

The label catalog is in [.github/labels.json](.github/labels.json). Important
labels:

| Label | Meaning |
| --- | --- |
| `type: experiment` | A C++26 or architecture experiment. |
| `area: json`, `area: reflection` | The affected area. |
| `status: needs design` | The approach is not settled. |
| `status: ready` | The work is scoped and can start. |
| `review: needs review`, `review: approved` | Review state. |
| `merge when green` | Merge after required checks pass. |
| `do not merge` | Hold the pull request even if checks pass. |

## Commits

When code starts, commits should be small and follow
[Conventional Commits](https://www.conventionalcommits.org/):

```text
docs: clarify the engine boundary
docs: add JSON format scope
chore: add folder placeholders
```

No emoji in commit messages.

## Security

Do not open a public issue for a suspected vulnerability. Follow
[SECURITY.md](SECURITY.md).

## License

By contributing, you agree that your contribution is licensed under the
[MIT License](LICENSE).
