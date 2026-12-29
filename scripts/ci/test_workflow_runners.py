#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/workflow_runners.py."""

from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNNERS = Path(__file__).resolve().parent / "workflow_runners.py"

spec = importlib.util.spec_from_file_location("workflow_runners", RUNNERS)
assert spec is not None and spec.loader is not None
workflow_runners = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow_runners)


def workflow(job_body: str) -> str:
    body = textwrap.indent(textwrap.dedent(job_body).strip("\n"), "    ")
    return f"name: Test\non: push\njobs:\n  build:\n{body}\n"


def check_text(files: dict[str, str]) -> list[str]:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True)
        for name, text in files.items():
            path = workflows / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        return workflow_runners.check_workflow_runners(root)


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect_ok(label: str, files: dict[str, str]) -> None:
        errors = check_text(files)
        check(not errors, f"{label}: expected no errors, got {errors!r}")

    def expect_error(
        label: str, files: dict[str, str], expected: str
    ) -> None:
        errors = check_text(files)
        check(
            any(expected in error for error in errors),
            f"{label}: expected substring {expected!r}, got {errors!r}",
        )

    def expect_job_error(label: str, body: str, expected: str) -> None:
        expect_error(label, {"test.yml": workflow(body)}, expected)

    # Repository workflows must satisfy the policy.
    repository_errors = workflow_runners.check_workflow_runners(ROOT)
    check(
        not repository_errors,
        f"repository workflows must pass the runner policy: {repository_errors!r}",
    )
    check(
        workflow_runners.ALLOWED_RUNNER_LABELS
        == frozenset(
            {
                "ubuntu-latest",
                "ubuntu-24.04",
                "ubuntu-22.04",
                "ubuntu-slim",
                "ubuntu-24.04-arm",
                "ubuntu-22.04-arm",
            }
        ),
        "allowed runner label allowlist",
    )

    # Every allowlisted label is accepted in scalar, flow-list, and block-list
    # form.
    for label in sorted(workflow_runners.ALLOWED_RUNNER_LABELS):
        expect_ok(
            f"scalar allowed label {label}",
            {"test.yml": workflow(f"runs-on: {label}\nsteps:\n  - run: true")},
        )
    expect_ok(
        "flow list allowed labels",
        {
            "test.yml": workflow(
                "runs-on: [ubuntu-latest, ubuntu-24.04]\nsteps:\n  - run: true"
            )
        },
    )
    expect_ok(
        "block list allowed labels",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    runs-on:
                      - ubuntu-24.04-arm
                      - ubuntu-22.04-arm
                    steps:
                      - run: true
                    """
                )
            )
        },
    )

    # Matrix resolution.
    expect_ok(
        "matrix axis flow list",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        os: [ubuntu-latest, ubuntu-24.04]
                    runs-on: ${{ matrix.os }}
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_ok(
        "matrix axis block list",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        os:
                          - ubuntu-22.04
                          - ubuntu-24.04-arm
                    runs-on: ${{ matrix.os }}
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_ok(
        "matrix include values",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        include:
                          - os: ubuntu-latest
                            compiler: gcc
                          - os: ubuntu-24.04-arm
                            compiler: clang
                    runs-on: ${{ matrix.os }}
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_ok(
        "matrix include correlated composite label",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        include:
                          - a: ubuntu
                            b: latest
                          - a: ubuntu-24.04
                            b: arm
                    runs-on: ${{ matrix.a }}-${{ matrix.b }}
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_ok(
        "matrix include axis correlation",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        arch: [arm, x64]
                        include:
                          - arch: arm
                            label: ubuntu-24.04-arm
                          - arch: x64
                            label: ubuntu-latest
                    runs-on: ${{ matrix.label }}
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_job_error(
        "matrix include conflict drops referenced key",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                os: [ubuntu-latest]
                compiler: [gcc]
                include:
                  - compiler: clang
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "leaves referenced matrix.os unset in a matrix combination",
    )
    expect_ok(
        "matrix composite label",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        version: [24.04, 22.04]
                    runs-on: ubuntu-${{ matrix.version }}-arm
                    steps:
                      - run: true
                    """
                )
            )
        },
    )
    expect_ok(
        "unreferenced matrix values",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    strategy:
                      matrix:
                        compiler: [gcc, clang]
                    runs-on: ubuntu-24.04
                    steps:
                      - run: true
                    """
                )
            )
        },
    )

    # Disallowed scalar labels.
    for label in (
        "macos-latest",
        "macos-14",
        "macos-15-intel",
        "windows-latest",
        "windows-2022",
        "windows-2025",
        "self-hosted",
        "ubuntu-latest-4-cores",
        "ubuntu-24.04-8cores",
        "ubuntu-24.04-16core",
        "ubuntu-latest-4-cores-arm64",
        "gpu-runner",
    ):
        expect_job_error(
            f"disallowed scalar {label}",
            f"runs-on: {label}\nsteps:\n  - run: true",
            f"disallowed runner label {label!r}",
        )
    expect_job_error(
        "disallowed label list",
        "runs-on: [self-hosted, linux]\nsteps:\n  - run: true",
        "disallowed runner label 'self-hosted'",
    )
    expect_job_error(
        "mixed allowed and disallowed list",
        "runs-on: [ubuntu-latest, macos-latest]\nsteps:\n  - run: true",
        "disallowed runner label 'macos-latest'",
    )
    expect_job_error(
        "runner group mapping",
        "runs-on: { group: large-runners, labels: ubuntu-latest }\nsteps:\n  - run: true",
        "runner-group mappings are not allowed",
    )
    expect_job_error(
        "empty runs-on list",
        "runs-on: []\nsteps:\n  - run: true",
        "runs-on list is empty",
    )
    expect_job_error(
        "missing runs-on",
        "steps:\n  - run: true",
        "job must set runs-on or call a reusable workflow",
    )

    # Dynamic expressions are rejected unless direct matrix references resolve
    # exclusively to allowed labels.
    for expression in (
        "${{ vars.RUNNER_LABEL }}",
        "${{ inputs.runner }}",
        "${{ github.event.inputs.runner }}",
        "${{ matrix.os || 'ubuntu-latest' }}",
        "${{ 'ubuntu-latest' }}",
        "${{ fromJSON(vars.RUNNERS) }}",
    ):
        expect_job_error(
            f"dynamic expression {expression}",
            f"runs-on: {expression}\nsteps:\n  - run: true",
            "does not resolve directly through matrix.<key>",
        )
    expect_job_error(
        "matrix expression without strategy",
        "runs-on: ${{ matrix.os }}\nsteps:\n  - run: true",
        "has no matrix mapping",
    )
    expect_job_error(
        "matrix key not declared",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                arch: [x64]
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "does not declare that key",
    )
    expect_job_error(
        "matrix axis dynamic expression",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                os: ${{ fromJSON(vars.OS) }}
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "matrix.os is a dynamic expression",
    )
    expect_job_error(
        "matrix axis item dynamic expression",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                os: ["${{ vars.OS }}", ubuntu-latest]
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "contains dynamic expression",
    )
    expect_job_error(
        "matrix include dynamic expression",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                include:
                  - os: ${{ vars.OS }}
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "is a dynamic expression",
    )
    expect_job_error(
        "matrix axis disallowed value",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                os: [ubuntu-latest, macos-latest]
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "resolves to disallowed label 'macos-latest'",
    )
    expect_job_error(
        "matrix include disallowed value",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                include:
                  - os: windows-latest
            runs-on: ${{ matrix.os }}
            steps:
              - run: true
            """
        ),
        "resolves to disallowed label 'windows-latest'",
    )
    expect_job_error(
        "matrix composite disallowed result",
        textwrap.dedent(
            """\
            strategy:
              matrix:
                version: [24.04, 20.04]
            runs-on: ubuntu-${{ matrix.version }}
            steps:
              - run: true
            """
        ),
        "resolves to disallowed label 'ubuntu-20.04'",
    )

    # Block scalars and comments that mention runner labels are not jobs.
    expect_ok(
        "block scalar decoy",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    runs-on: ubuntu-latest
                    steps:
                      - name: echo
                        run: |
                          echo "runs-on: macos-latest"
                          self-hosted
                    """
                )
            )
        },
    )
    expect_ok(
        "comment decoy",
        {
            "test.yml": workflow(
                textwrap.dedent(
                    """\
                    # runs-on: macos-latest
                    runs-on: ubuntu-latest
                    steps:
                      - run: true
                    """
                )
            )
        },
    )

    # Local reusable workflow calls are verified through their target file.
    reusable_target = textwrap.dedent(
        """\
        name: Reuse
        on: workflow_call
        jobs:
          reused:
            runs-on: ubuntu-latest
            steps:
              - run: true
        """
    )
    reusable_call = textwrap.dedent(
        """\
        name: Caller
        on: push
        jobs:
          call:
            uses: ./.github/workflows/reuse.yml
        """
    )
    expect_ok(
        "local reusable workflow",
        {"test.yml": reusable_call, "reuse.yml": reusable_target},
    )
    expect_error(
        "local reusable workflow disallowed target",
        {
            "test.yml": reusable_call,
            "reuse.yml": reusable_target.replace("ubuntu-latest", "macos-latest"),
        },
        "disallowed runner label 'macos-latest'",
    )
    expect_error(
        "missing local reusable workflow",
        {"test.yml": reusable_call},
        "does not exist",
    )
    expect_error(
        "external reusable workflow",
        {
            "test.yml": textwrap.dedent(
                """\
                name: Caller
                on: push
                jobs:
                  call:
                    uses: octo/repo/.github/workflows/reuse.yml@main
                """
            )
        },
        "external reusable workflow",
    )
    expect_error(
        "reusable workflow outside workflows directory",
        {
            "test.yml": textwrap.dedent(
                """\
                name: Caller
                on: push
                jobs:
                  call:
                    uses: ./scripts/ci/reuse.yml
                """
            )
        },
        "must be under .github/workflows/",
    )
    expect_error(
        "reusable workflow with runs-on",
        {
            "test.yml": textwrap.dedent(
                """\
                name: Caller
                on: push
                jobs:
                  call:
                    uses: ./.github/workflows/reuse.yml
                    runs-on: ubuntu-latest
                """
            ),
            "reuse.yml": reusable_target,
        },
        "reusable workflow job must not also set runs-on",
    )

    # Structural workflow failures fail closed.
    expect_error(
        "missing jobs",
        {"test.yml": "name: Empty\non: push\n"},
        "workflow must define jobs",
    )
    expect_error(
        "invalid workflow YAML",
        {
            "test.yml": "name: Broken\non: push\njobs:\n  build:\n    runs-on: [ubuntu-latest\n"
        },
        "invalid workflow YAML",
    )
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        errors = workflow_runners.check_workflow_runners(root)
        check(
            any("missing .github/workflows directory" in error for error in errors),
            f"missing workflows directory: {errors!r}",
        )
        (root / ".github" / "workflows").mkdir(parents=True)
        errors = workflow_runners.check_workflow_runners(root)
        check(
            any("no workflow files found" in error for error in errors),
            f"empty workflows directory: {errors!r}",
        )

    # CLI contract.
    proc = subprocess.run(
        [sys.executable, str(RUNNERS)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    check(proc.returncode == 0, f"CLI repository success: {proc.stderr}")
    check(
        "workflow runner policy check OK" in proc.stdout,
        f"CLI repository output: {proc.stdout}",
    )
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True)
        (workflows / "bad.yml").write_text(
            workflow("runs-on: macos-latest\nsteps:\n  - run: true"),
            encoding="utf-8",
        )
        proc = subprocess.run(
            [sys.executable, str(RUNNERS), "--root", str(root)],
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 1, f"CLI failure exit code: {proc.returncode}")
        check(
            "disallowed runner label 'macos-latest'" in proc.stdout,
            f"CLI failure output: {proc.stdout}",
        )
        check(
            "failed with 1 error(s)" in proc.stdout,
            f"CLI failure summary: {proc.stdout}",
        )

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"workflow runner self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"workflow runner self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
