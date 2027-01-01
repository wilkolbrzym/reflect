#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/auto_label.py."""

from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AUTO_LABEL = Path(__file__).resolve().parent / "auto_label.py"

spec = importlib.util.spec_from_file_location("auto_label", AUTO_LABEL)
assert spec is not None and spec.loader is not None
auto_label = importlib.util.module_from_spec(spec)
spec.loader.exec_module(auto_label)

CATALOG = auto_label.load_catalog()


def run_auto(
    changed: list[str],
    existing: list[str] | None = None,
    existing_mode: str = "json",
) -> tuple[int, list[str], str]:
    args = [sys.executable, str(AUTO_LABEL)]
    with tempfile.TemporaryDirectory() as directory:
        changed_path = Path(directory) / "changed.txt"
        changed_path.write_text("\n".join(changed) + "\n", encoding="utf-8")
        args.append(str(changed_path))
        if existing is not None:
            existing_path = Path(directory) / "existing.txt"
            if existing_mode == "json":
                existing_path.write_text(json.dumps(existing), encoding="utf-8")
            else:
                existing_path.write_text("\n".join(existing) + "\n", encoding="utf-8")
            args.extend(["--existing-file", str(existing_path)])
        proc = subprocess.run(
            args,
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
    return proc.returncode, proc.stdout.splitlines(), proc.stderr


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect(changed: list[str], expected: set[str], why: str) -> None:
        code, labels, stderr = run_auto(changed)
        check(code == 0, f"{why}: exit code {code}, stderr {stderr!r}")
        check(set(labels) == expected, f"{why}: expected {sorted(expected)}, got {labels}")
        unknown = set(labels) - CATALOG
        check(not unknown, f"{why}: emitted labels outside catalog {sorted(unknown)}")

    # Empty input and ordinary files add nothing.
    expect([], set(), "empty change set")
    check(run_auto(["unknown/path.bin"])[1] == [], "unknown path should not add labels")

    # Documentation-only changes select docs area and docs type.
    expect(["docs/usage.md"], {"area: docs", "type: docs"}, "docs markdown")
    expect(["README.md", "assets/logo.png"], {"area: docs", "type: docs"}, "docs files")
    expect(["src/README.md"], {"area: docs", "type: docs"}, "src markdown")
    expect(
        ["src/formats/json/README.md"],
        {"area: docs", "type: docs"},
        "src JSON markdown",
    )
    expect(
        ["benchmarks/README.md"],
        {"area: docs", "type: docs"},
        "benchmark markdown",
    )
    expect(
        ["benchmarks/glaze_suite/ATTRIBUTION.md"],
        {"area: docs", "type: docs"},
        "nested benchmark markdown",
    )
    expect(
        ["benchmarks/README.md", "docs/api/json/builder.md"],
        {"area: docs", "type: docs"},
        "benchmark markdown plus JSON docs",
    )
    expect(["tests/README.md"], {"area: docs", "type: docs"}, "tests markdown")
    expect(
        ["tests/framework/README.md"],
        {"area: docs", "type: docs"},
        "nested tests markdown",
    )
    expect(
        ["examples/README.md"],
        {"area: docs", "type: docs"},
        "examples markdown",
    )
    expect(
        ["examples/basic/dom.cpp"],
        {"area: docs", "type: docs"},
        "example source",
    )
    expect(
        ["examples/basic/dom.expected"],
        {"area: docs", "type: docs"},
        "example expected output",
    )
    expect(
        ["examples/CMakeLists.txt"],
        {"area: docs", "type: docs"},
        "example build file",
    )
    expect(
        ["examples/check_example.cmake"],
        {"area: docs", "type: docs"},
        "example check script",
    )
    expect(["NOTICE"], {"area: docs", "type: docs"}, "notice file")

    # Source mappings.
    expect(["src/formats/json/parser.cppm"], {"area: parser"}, "json parser")
    expect(["src/formats/json/lexer.cppm"], {"area: lexer"}, "json lexer")
    expect(["src/formats/json/serializer.cppm"], {"area: serializer"}, "json serializer")
    expect(["src/formats/json/reflect.cppm"], {"area: reflection"}, "json reflect")
    expect(["src/formats/json/json.cppm"], {"area: json"}, "json umbrella")
    expect(["src/formats/json/patch.cppm"], {"area: json"}, "json patch")
    expect(["src/simd/common.cppm"], {"area: simd"}, "simd")
    expect(["src/engine/engine.cppm"], {"area: api"}, "engine core")
    expect(["src/reflect.cppm"], {"area: api"}, "reflect umbrella")
    expect(["src/engine/reflection.cppm"], {"area: reflection"}, "engine reflection")
    expect(["src/format/format.cppm"], {"area: api"}, "format contract module")
    expect(["src/sanitize/core.cppm"], {"area: api"}, "sanitize core module")
    expect(["src/sanitize/runtime_impl.cpp"], {"area: api"}, "sanitize runtime impl")
    expect(["runtime/reflectsan_rt.h"], {"area: api"}, "reflectsan runtime header")
    expect(["runtime/reflectsan_rt.cpp"], {"area: api"}, "reflectsan runtime source")
    expect(
        ["tools/reflectsan/reflectsan.cpp"],
        {"area: tooling"},
        "reflectsan CLI source",
    )
    expect(
        ["tools/reflectsan/reflectsan.cppm"],
        {"area: tooling"},
        "reflectsan CLI module",
    )
    expect(["tools/CMakeLists.txt"], {"area: tooling"}, "tools CMake file")
    expect(
        ["tools/reflectsan_plugin/reflectsan_pass.cpp"],
        {"area: tooling"},
        "reflectsan plugin pass",
    )
    expect(
        ["tools/reflectsan_plugin/runtime/reflectsan_plugin_rt.cpp"],
        {"area: tooling"},
        "reflectsan plugin runtime",
    )
    expect(
        ["tools/reflectsan_plugin/tests/check_plugin.py"],
        {"area: tooling"},
        "reflectsan plugin test script",
    )
    expect(
        ["tools/reflectsan_plugin/tests/fixture.cpp"],
        {"area: tooling"},
        "reflectsan plugin fixture",
    )

    # Test mappings also carry area: tests.
    expect(
        ["tests/parser/test_parser.cpp"],
        {"area: parser", "area: tests", "type: tests"},
        "parser test",
    )
    expect(
        ["tests/parser/test_lexer.cpp"],
        {"area: lexer", "area: tests", "type: tests"},
        "lexer test",
    )
    expect(
        ["tests/simd/test_simd.cpp"],
        {"area: simd", "area: tests", "type: tests"},
        "simd test",
    )
    expect(
        ["tests/ondemand/test_ondemand.cpp"],
        {"area: json", "area: tests", "type: tests"},
        "ondemand test",
    )
    expect(
        ["tests/CMakeLists.txt"],
        {"area: build", "area: tests", "type: tests"},
        "test CMake file",
    )

    # CI, tooling, repository, build, and benchmark mappings.
    expect(
        [".github/workflows/ci.yml"],
        {"area: ci", "type: ci"},
        "workflow file",
    )
    expect(
        ["scripts/ci/select_tests.py"],
        {"area: ci", "area: tooling", "type: ci"},
        "CI script",
    )
    expect([".github/dependabot.yml"], {"area: ci", "type: ci"}, "dependabot config")
    expect(
        [".github/ci_manifest.json"],
        {"area: ci", "type: ci"},
        "CI manifest",
    )
    expect(
        [".github/release-policy.json"],
        {"area: ci", "type: ci"},
        "release policy",
    )
    expect(
        [".github/pull_request_template.md"],
        {"area: repo", "type: docs"},
        "pull request template",
    )
    expect([".gitignore"], {"area: repo", "type: chore"}, "gitignore")
    expect([".gitattributes"], {"area: repo", "type: chore"}, "gitattributes")
    expect(["CMakeLists.txt"], {"area: build", "type: build"}, "root CMake")
    expect(
        ["requirements.txt"],
        {"area: build", "area: ci", "type: build"},
        "requirements file",
    )
    expect(
        ["benchmarks/bench_parse.cpp"],
        {"area: performance", "type: performance"},
        "benchmark file",
    )
    expect(
        ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
        {"area: docs", "area: performance", "type: performance"},
        "benchmark markdown plus code",
    )
    expect(
        ["tools/reflectsan_plugin/reflectsan_pass.cpp"],
        {"area: tooling"},
        "plugin source",
    )
    expect(
        ["tools/reflectsan_plugin/tests/check_plugin.py"],
        {"area: tooling"},
        "plugin self-test script",
    )

    # Mixed changes add their structural areas but do not infer a type.
    expect(
        ["docs/usage.md", "src/formats/json/parser.cppm"],
        {"area: docs", "area: parser"},
        "docs plus parser",
    )
    expect(
        ["docs/usage.md", ".github/workflows/ci.yml"],
        {"area: docs", "area: ci"},
        "docs plus workflow",
    )
    expect(
        ["src/format/format.cppm", "tools/reflectsan/reflectsan.cpp"],
        {"area: api", "area: tooling"},
        "format source plus tool",
    )
    expect(
        ["examples/basic/dom.cpp", "examples/README.md"],
        {"area: docs", "type: docs"},
        "example source plus markdown",
    )
    expect(
        ["examples/basic/dom.cpp", "src/sanitize/core.cppm"],
        {"area: api", "area: docs"},
        "example source plus sanitize source",
    )

    # Every tracked path has a deterministic mapping to catalog labels so new
    # trees and files cannot silently fall through the path mapper.
    tracked = subprocess.check_output(
        ["git", "-C", str(ROOT), "ls-files", "-z"], text=True
    ).split("\0")
    for path in sorted(item for item in tracked if item):
        raw_labels = auto_label.labels_for_path(path)
        check(bool(raw_labels), f"tracked path has no auto-label mapping: {path}")
        check(
            any(
                label.startswith(("area:", "type:"))
                for label in raw_labels
            ),
            f"tracked path has no area/type label: {path}",
        )
        check(
            raw_labels <= CATALOG,
            f"tracked path emits labels outside catalog: {path}: "
            f"{sorted(raw_labels - CATALOG)}",
        )
        emitted = auto_label.compute_labels([path], set(), CATALOG)
        check(
            bool(emitted),
            f"tracked path computes no labels: {path}",
        )

    # Existing labels are preserved and never duplicated or replaced.
    code, labels, _ = run_auto(
        [".github/workflows/ci.yml"],
        existing=["type: dependencies", "area: ci"],
    )
    check(code == 0 and labels == [], f"dependabot workflow labels: got {labels}")
    code, labels, _ = run_auto(
        ["requirements.txt"],
        existing=["type: dependencies", "area: ci"],
    )
    check(
        code == 0 and labels == ["area: build"],
        f"dependabot requirements labels: got {labels}",
    )
    code, labels, _ = run_auto(
        [".github/workflows/ci.yml"],
        existing=["type: bug"],
    )
    check(
        code == 0 and labels == ["area: ci"],
        f"existing type must not get a second type: got {labels}",
    )
    code, labels, _ = run_auto(
        ["src/formats/json/parser.cppm"],
        existing=["Area: Parser", "area: docs"],
        existing_mode="newline",
    )
    check(
        code == 0 and labels == [],
        f"case-insensitive existing area: got {labels}",
    )
    code, labels, _ = run_auto(
        ["src/formats/json/parser.cppm"],
        existing=["area: docs", "Type: Bug"],
        existing_mode="newline",
    )
    check(
        code == 0 and labels == ["area: parser"],
        f"existing labels in text file: got {labels}",
    )

    # Order of changed paths does not affect output, and duplicates collapse.
    first = run_auto(["tests/simd/test_simd.cpp", "src/simd/common.cppm"])[1]
    second = run_auto(["src/simd/common.cppm", "tests/simd/test_simd.cpp"])[1]
    third = run_auto(["src/simd/common.cppm", "src/simd/common.cppm"])[1]
    check(first == second, f"order dependence: {first} != {second}")
    check(set(first) == {"area: simd", "area: tests"}, f"mixed simd: {first}")
    check(third == ["area: simd"], f"duplicates collapse: {third}")

    # Manual and workflow-only labels stay in the catalog but are never
    # derived from changed paths.
    manual_labels = {
        "skip-changelog",
        "needs reflectsan",
        "todo",
        "accessibility",
        "merge: later",
    }
    check(
        manual_labels <= CATALOG,
        f"catalog missing manual labels: {sorted(manual_labels - CATALOG)}",
    )
    for changed_path in (
        "docs/usage.md",
        "src/formats/json/parser.cppm",
        "tests/parser/test_parser.cpp",
        ".github/workflows/ci.yml",
        "CHANGELOG.md",
    ):
        _, emitted, _ = run_auto([changed_path])
        applied = manual_labels & set(emitted)
        check(
            not applied,
            f"manual labels must not be auto-applied to {changed_path}: {sorted(applied)}",
        )

    # Invalid label files and missing catalogs fail explicitly.
    with tempfile.TemporaryDirectory() as directory:
        bad = Path(directory) / "bad.json"
        bad.write_text("[not json", encoding="utf-8")
        proc = subprocess.run(
            [sys.executable, str(AUTO_LABEL), "--existing-file", str(bad)],
            input="docs/usage.md\n",
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 2, f"invalid JSON should exit 2, got {proc.returncode}")
        missing = Path(directory) / "missing.json"
        proc = subprocess.run(
            [sys.executable, str(AUTO_LABEL), "--catalog", str(missing)],
            input="docs/usage.md\n",
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 2, f"missing catalog should exit 2, got {proc.returncode}")

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
    print(f"auto-label self-test: {passed} passed, {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
