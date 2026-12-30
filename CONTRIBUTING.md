# Contributing to Reflect

Reflect is a fully experimental C++26 project. The first MVP is implemented,
but the API and layout may still change.

## Issues and discussions

Issues and Discussions are open to everyone.

Use an issue for:

- A concrete bug or documentation problem.
- A feature request.
- An experiment proposal.

Use Discussions for early ideas, architecture questions, and C++26 module or
reflection observations.

## Pull requests

Pull requests are limited to the maintainer while the architecture is
unsettled. Pull requests from other accounts are closed automatically by
`.github/workflows/pr-guard.yml`; Dependabot pull requests are exempt so
scheduled dependency and CI updates can be reviewed.

If you want to propose code, open an issue first.

## Architecture rules

- C++26 only. No C++20 or C++23 compatibility path.
- C++ named modules only. No project headers.
- One format-agnostic engine: `reflect.engine`.
- Formats depend on the engine, engine reflection, format contract, and SIMD;
  the engine and SIMD layers never import a format.
- New formats implement the ADL contract in `reflect.engine.format`; see
  [docs/format-guide.md](docs/format-guide.md).
- JSON is a format module, not part of the engine.
- Stable reflection uses ADL `reflect_fields(const T&)`; see
  [README.md](README.md).
- No third-party runtime dependency without a design discussion.
- No emoji in source, documentation, commits, issues, or pull requests.

## Build and test

Requirements: CMake 4.0+, Ninja, GCC 16+ or Clang 23+.

```sh
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug
```

```sh
cmake --preset clang-debug
cmake --build --preset clang-debug
ctest --preset clang-debug
```

The presets use `g++-16` and `clang++-23` from `PATH`. Warnings are errors in
the presets.

## Tests

Tests are intentionally large and focused.

- Every behavior needs a named test with a `// @test <name>` marker.
- Test names use `<labelled-area>.<subject>.<case>`, for example
  `parser.string.escaped_quote`.
- Test code must stay at least 2x the library code LOC.
- Do not test only what cannot change. Test boundaries, errors, exact offsets,
  roundtrips, and regressions.
- CI selects tests by changed paths and pull request labels. Changed paths map
  to CTest suites such as `engine`, `simd`, `scanner`, `ondemand`, `lexer`,
  `parser`, `serializer`, `reflection`, `format`, `style`, and `architecture`;
  catalog labels such as `area: json`, `area: parser`, `area: simd`, and
  `area: reflection` add the matching suites. Format-only changes under
  `src/formats/<name>/` also select the shared engine format-contract tests,
  and `format:*` labels such as `format: json` select one format's suites
  without forcing unrelated formats.
- Changed paths establish the baseline selection. Labels can add suites or
  force the full suite, but never remove coverage selected by changed paths.
- The plan emits hints for benchmarks, fuzzing, documentation, CodeQL,
  conformance, compiler and platform labels. See
  [docs/usage/development.md](docs/usage/development.md) for the label rules.

The style and architecture checks live in `scripts/ci/style_check.py`; smart
test selection lives in `scripts/ci/select_tests.py`; deterministic path
auto-labeling lives in `scripts/ci/auto_label.py`.

## Labels

Every pull request, including closed and superseded history, must carry at
least one `type:` label and at least one `area:` label from
[.github/labels.json](.github/labels.json). The mandatory labels keep future
automation, changelog generation, and release notes from losing changes; the
`Pull request labels` workflow enforces this contract. Add additional labels
such as `compiler: gcc`, `compiler: clang`, `compiler: msvc`,
`platform: linux`, `platform: macos`, `platform: windows`, `needs tests`,
`needs benchmark`, `needs fuzzing`, `needs reflectsan`, `needs docs`, `codeql`,
or `merge when green` when applicable. Labels are mandatory even when a pull
request is closed without merging.

Label-driven CI rules:

- `area:*` labels add the matching CTest suites, for example `area: parser`,
  `area: simd`, `area: reflection`, or `area: json`.
- `format:*` labels select one format's suites plus the shared engine
  format-contract tests without forcing another format's suites. `format: json`
  selects the JSON format suites and engine contract tests;
  `format: test-frontend` selects the in-test second format frontend and shared
  contract tests. Changes under `src/formats/<name>/` always include the engine
  contract tests, and engine contract changes in `src/engine/format.cppm`,
  `src/engine/reflection.cppm`, and `src/format/format.cppm` select every
  format suite. Unknown or unsupported `format:*` labels are ignored with a
  plan note.
- `needs tests`, `regression`, `area: build`, and `type: breaking`, `type:
  build`, `type: revert`, or `type: security` select the full suite.
- `needs benchmark`, `type: performance`, and `area: performance` select the
  performance suites and set the benchmark hint. The benchmark matrix remains a
  manual or path-triggered workflow.
- `needs fuzzing` runs the Fuzz workflow for pull requests with an adaptive
  per-target budget: 2 minutes for non-build, benchmark-only, or targeted
  plans (including docs-only plans carrying the label), 3 for CI or tooling
  full plans, and 5 for core-targeted or full-core-build plans.
  `priority: high` or `priority: critical` adds 3 minutes, with a 10-minute
  ceiling. Manual dispatches keep the 60-minute default and accept up to 120
  minutes. See [docs/usage/development.md](docs/usage/development.md) for the
  budget table.
- `needs reflectsan` selects the sanitize suite and requires a build with a
  positive ReflectSan budget, so the opt-in ReflectSan workflow runs for any
  pull request, including documentation-only changes. Plans without the label
  keep their normal docs-only behavior.
- `needs docs`, `codeql`, `compiler:*`, `platform:*`, `priority:*`, and merge
  labels produce plan outputs and guidance. Higher priority wins when several
  `priority:*` labels are present; conflicting `merge:*` labels report a
  conflict; `do not merge` overrides `merge when green` without skipping CI.
- Labels never suppress path-based coverage. `compiler: msvc` and `platform:
  macos` or `platform: windows` are reported as hints because only Linux
  runners are configured.

The `Auto-label pull requests` workflow adds missing catalog labels from
changed paths without removing or replacing existing labels. It runs in the
base branch context and never executes pull request code.

The `Automerge` workflow reconciles pull requests labeled `merge when green`
and squash-merges at most one eligible pull request per run, deleting its
branch. It requires a current branch, `CLEAN` merge state, and the completed
successful `CI gate` check on the exact head commit; it never requires admin
bypass or merges stale heads. Documentation-only pull requests pass through the
same gate. The operating contract, queue ordering, retry behavior, and recovery
steps are documented in [docs/automerge.md](docs/automerge.md).

The label catalog is in [.github/labels.json](.github/labels.json). The catalog
is the source of truth for repository labels; maintainers apply catalog changes
to the repository label set so contributors can select every catalog label from
the pull request UI. Workflows and documentation may only reference labels in
the catalog, and `scripts/ci/conformance_check.py` enforces this. Important
labels:

| Label | Meaning |
| --- | --- |
| `type: bug`, `type: feature`, `type: experiment` | The kind of work. |
| `area: json`, `area: parser`, `area: reflection` | The affected part. |
| `area: simd`, `area: lexer`, `area: serializer`, `area: diagnostics` | Component areas. |
| `area: api`, `area: tooling`, `area: repo` | Public interfaces, developer tooling, and repository metadata. |
| `format: json`, `format: test-frontend` | Format-scoped suites plus engine contract tests. |
| `needs reflectsan` | Run the opt-in ReflectSan workflow for the pull request. |
| `skip-changelog` | Omit the pull request from `CHANGELOG.md` and release notes. |
| `todo` | Future work item or feature; pair with type and area labels. |
| `status: needs triage` | Not reviewed by a maintainer yet. |
| `status: needs design` | The approach is not settled. |
| `status: ready` | The work is scoped and can start. |
| `review: needs review`, `review: approved` | Review state. |
| `merge when green` | Merge after required checks pass and the branch is current. |
| `do not merge` | Hold the pull request even if checks pass. |
| `codeql` | Run CodeQL code scanning on the pull request. |

## Changelog and Canary releases

Merged pull requests are recorded in `CHANGELOG.md` under `## Unreleased` by
the `Changelog` workflow. Each entry is grouped by Keep a Changelog category,
uses the `area:*` labels or areas inferred from changed files, and links the
pull request by number. Text comes only from labels, changed files, and the
pull request title and summary. Dependabot updates, changelog-only pull
requests, pull requests labeled `skip-changelog`, and generic titles without
a summary are omitted. Because `main` is protected, the workflow updates a
`changelog/pending` branch and opens or updates a pull request labeled
`type: docs`, `area: docs`, and `area: ci`. Maintainers review and merge that
pull request like any other change. While a changelog pull request is open,
the workflow merges `main` into `changelog/pending` so the branch stays
current under protected-branch rules; when no changelog pull request is open,
the branch is recreated from `main`. Each run also reconciles merged pull
requests missing from the pending changelog, so a replaced queued run or a
rebuild after a failed or closed changelog pull request does not drop entries.
The workflow needs the repository setting
"Allow GitHub Actions to create and approve pull requests" and dispatches
`CI` for the pending branch so the `CI gate` check runs.

The `Canary release` workflow runs on an hourly tick at the minute configured by
`schedule_utc` and creates the next release in the configured sequence only
when the scheduled window and cadence interval are both due. Release cadence
and kind are configured in `.github/release-policy.json`:

```json
{
  "schema_version": 1,
  "schedule_utc": "22:00",
  "interval_hours": 24,
  "sequence": ["canary"]
}
```

`interval_hours` is a positive integer number of hours between releases.
`sequence` is a non-empty list of release kinds without duplicates: `canary`,
`prerelease`, and `stable`. The next kind is selected deterministically from
the latest published release: if its kind is in the sequence, the following
entry is used, cycling to the start; otherwise the first entry is used. The
default sequence `["canary"]` always publishes the next `v0.1.0-canary.N`
prerelease. A sequence such as `["canary", "prerelease", "stable"]` rotates
through `v0.1.0-canary.N`, `v0.1.0-rc.N`, and the stable `v0.1.0` release
without code changes. The project version and release policy are read at the
resolved `main` SHA from `CMakeLists.txt` and `.github/release-policy.json` and
reloaded when `main` moves; a stable release fails deterministically if its tag
already exists.

`schedule_utc` in HH:MM 24-hour UTC format defines the daily release window. The
workflow cron is an hourly tick at the minute from `schedule_utc`, so `22:00`
uses `"0 * * * *"` and `22:30` uses `"30 * * * *"`. The conformance check
requires the cron to be exactly one hourly tick (`M * * * *`) whose minute
matches `schedule_utc`; changing the release time means updating both values
together and the conformance check rejects drift. On each tick the script
proceeds only when the most recent scheduled window is strictly after the
previous release publication and at least `interval_hours` have elapsed since
that publication. A delayed or missed tick therefore catches up on the next
hourly tick instead of skipping the release day. Invalid release policy files
are rejected with a deterministic error.

The workflow resolves `main`, waits for all check runs on that commit
(including `CI gate` and CodeQL `Analyze (actions)`, `Analyze (c-cpp)`, and
`Analyze (python)`) to complete successfully, and creates the next release as a
GitHub release with release notes built from the same merged pull request
metadata. Stable releases are marked as latest; canary and prerelease releases
are marked as prereleases and not latest. If `main` moves while checks are
pending, during the settle polls, while release notes are collected, or before
release creation, the script re-resolves the latest `main`, restarts the
bounded check wait on the new SHA within the overall wait timeout, verifies all
required checks again, and reloads the project version and release policy
before releasing. Checks cancelled or failed on a superseded `main` SHA do not
abort the run; only failures on the current resolved `main` SHA do. Release
notes compare from the latest published release in the configured sequence,
including the previous project version after a version bump, so history stays
bounded to the interval since that release. Releases are idempotent per SHA and
release kind, so a retried run never duplicates an already published release.
A manual `workflow_dispatch` run keeps the same gates and cadence unless
`force_cadence` is explicitly set to true; `force_cadence` skips the scheduled
window and interval checks but still requires every check gate. Use
`force_cadence` only for testing. The workflow uses `GITHUB_TOKEN` with
`contents: write`, `checks: read`, `actions: read`, and `pull-requests: read`.

## Commits

Commits should be small, focused, and follow
[Conventional Commits](https://www.conventionalcommits.org/):

```text
feat(json): add string escape decoder
fix(json): reject unpaired surrogates
docs: explain engine boundary
test(parser): cover trailing commas
ci: select tests by changed paths
```

No emoji in commit messages.

## Security

Do not open a public issue for a suspected vulnerability. Follow
[SECURITY.md](SECURITY.md).

## License

By contributing, you agree that your contribution is licensed under the
[Apache License 2.0](LICENSE).
