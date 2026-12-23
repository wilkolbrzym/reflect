#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/conformance_check.py rules."""

from __future__ import annotations

import importlib.util
import shutil
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONFORMANCE = Path(__file__).resolve().parent / "conformance_check.py"

spec = importlib.util.spec_from_file_location("conformance_check", CONFORMANCE)
assert spec is not None and spec.loader is not None
conformance_check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(conformance_check)

IGNORE = shutil.ignore_patterns(
    ".git",
    "build",
    ".cmake-venv",
    "__pycache__",
    "artifacts",
    "corpus",
)


def copy_repository(destination: Path) -> None:
    shutil.copytree(ROOT, destination, ignore=IGNORE, dirs_exist_ok=True)


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect_error(label: str, mutate, expected: str) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            copy_repository(root)
            mutate(root)
            errors = conformance_check.collect_errors(root)
            check(
                any(expected in error for error in errors),
                f"{label}: expected substring {expected!r}, got {errors!r}",
            )

    errors = conformance_check.collect_errors(ROOT)
    check(not errors, f"repository conformance check must pass: {errors!r}")

    expect_error(
        "duplicate marker",
        lambda root: (root / "tests" / "conformance" / "test_conformance.cpp").write_text(
            (root / "tests" / "conformance" / "test_conformance.cpp").read_text(encoding="utf-8")
            + "\n// @test conformance.modules.cmake_manifest\n",
            encoding="utf-8",
        ),
        "duplicate test marker",
    )
    expect_error(
        "invalid marker",
        lambda root: (root / "tests" / "conformance" / "test_conformance.cpp").write_text(
            (root / "tests" / "conformance" / "test_conformance.cpp").read_text(encoding="utf-8")
            + "\n// @test Invalid.Marker\n",
            encoding="utf-8",
        ),
        "invalid test marker",
    )
    expect_error(
        "unregistered test",
        lambda root: (root / "tests" / "CMakeLists.txt").write_text(
            (root / "tests" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace("    builder/test_io.cpp\n", ""),
            encoding="utf-8",
        ),
        "test source not registered",
    )
    expect_error(
        "missing module in CMake",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace("  src/formats/json/patch.cppm\n", ""),
            encoding="utf-8",
        ),
        "module source not listed in CMakeLists.txt",
    )
    expect_error(
        "nondeterministic entropy API",
        lambda root: (root / "src" / "simd" / "common.cppm").write_text(
            (root / "src" / "simd" / "common.cppm").read_text(encoding="utf-8")
            + "\ninline int bad_entropy() { return std::rand(); }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API",
    )
    expect_error(
        "heuristic function",
        lambda root: (root / "src" / "formats" / "json" / "clean.cppm").write_text(
            (root / "src" / "formats" / "json" / "clean.cppm").read_text(
                encoding="utf-8"
            )
            + "\ninline int repair() { return 0; }\n",
            encoding="utf-8",
        ),
        "heuristic-style function",
    )
    expect_error(
        "undocumented module",
        lambda root: (root / "docs" / "api-reference.md").write_text(
            (root / "docs" / "api-reference.md")
            .read_text(encoding="utf-8")
            .replace("reflect.json.patch", "reflect.json.removed"),
            encoding="utf-8",
        ),
        "docs/api-reference.md does not document module",
    )
    expect_error(
        "missing fuzz source",
        lambda root: (root / "tests" / "fuzz" / "fuzz_json_ondemand.cpp").unlink(),
        "missing fuzzer source",
    )
    expect_error(
        "missing mandatory label",
        lambda root: (root / ".github" / "labels.json").write_text(
            (root / ".github" / "labels.json")
            .read_text(encoding="utf-8")
            .replace('"type: ci"', '"type: removed"'),
            encoding="utf-8",
        ),
        "missing required label: type: ci",
    )
    expect_error(
        "missing label guard",
        lambda root: (root / ".github" / "pull_request_template.md").write_text(
            (root / ".github" / "pull_request_template.md")
            .read_text(encoding="utf-8")
            .replace("Labels applied", "Labels ignored"),
            encoding="utf-8",
        ),
        "PR template missing mandatory labels checklist item",
    )
    expect_error(
        "cancelled gate failure",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("if: always() && !cancelled()", "if: always()"),
            encoding="utf-8",
        ),
        "ci.yml missing required coverage item: if: always() && !cancelled()",
    )
    expect_error(
        "auto-label checks out head",
        lambda root: (root / ".github" / "workflows" / "auto-label.yml").write_text(
            (root / ".github" / "workflows" / "auto-label.yml").read_text(
                encoding="utf-8"
            )
            .replace("persist-credentials: false", "persist-credentials: true")
            + "\n# github.event.pull_request.head\n",
            encoding="utf-8",
        ),
        "auto-label.yml must not check out pull request head code",
    )

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"conformance self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"conformance self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
