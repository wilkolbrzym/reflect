#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/style_check.py rules."""

from __future__ import annotations

import importlib.util
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STYLE = Path(__file__).resolve().parent / "style_check.py"

spec = importlib.util.spec_from_file_location("style_check", STYLE)
assert spec is not None and spec.loader is not None
style_check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(style_check)


def write(root: Path, relative: str, text: str) -> None:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def write_bytes(root: Path, relative: str, data: bytes) -> None:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def make_fixture(root: Path) -> None:
    write(
        root,
        "src/reflect.cppm",
        "\n".join(
            [
                "export module reflect;",
                "export import reflect.simd;",
                "export import reflect.engine;",
                "export import reflect.engine.reflection;",
                "export import reflect.engine.format;",
                "export import reflect.json;",
                "",
            ]
        ),
    )
    write(
        root,
        "src/formats/json/json.cppm",
        "\n".join(
            [
                "export module reflect.json;",
                "export import reflect.json.scanner;",
                "export import reflect.json.ondemand;",
                "export import reflect.json.parser;",
                "export import reflect.json.serializer;",
                "export import reflect.json.reflect;",
                "",
            ]
        ),
    )
    write(
        root,
        "src/engine/core.cppm",
        "\n".join(
            [
                "export module reflect.engine.core;",
                "export int engine_value() { return 1; }",
                "export int engine_other() { return 2; }",
                "export int engine_third() { return 3; }",
                "",
            ]
        ),
    )
    write(
        root,
        "src/simd/core.cppm",
        "\n".join(
            [
                "export module reflect.simd.core;",
                "export int simd_value() { return 1; }",
                "export int simd_other() { return 2; }",
                "export int simd_third() { return 3; }",
                "",
            ]
        ),
    )
    write(
        root,
        "src/formats/json/core.cppm",
        "\n".join(
            [
                "export module reflect.json.core;",
                "export int json_value() { return 1; }",
                "export int json_other() { return 2; }",
                "export int json_third() { return 3; }",
                "",
            ]
        ),
    )
    lines = ["export module test.core;", ""]
    lines.extend(f"int test_value_{index} = {index};" for index in range(80))
    lines.append("")
    write(root, "tests/test_core.cpp", "\n".join(lines))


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
            root = Path(directory)
            make_fixture(root)
            mutate(root)
            errors, _summary = style_check.check_repository(root)
            check(
                any(expected in error for error in errors),
                f"{label}: expected substring {expected!r}, got {errors!r}",
            )

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        make_fixture(root)
        errors, summary = style_check.check_repository(root)
        check(not errors, f"valid fixture must pass: {errors!r}")
        check("style/architecture OK" in summary, "summary reports OK")

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        make_fixture(root)
        write(
            root,
            "src/sanitize/runtime_impl.cpp",
            "module reflect.sanitize.runtime;\n\nint impl_value = 1;\n",
        )
        errors, _summary = style_check.check_repository(root)
        check(
            not errors,
            f"module implementation unit must pass: {errors!r}",
        )

    expect_error(
        "emoji",
        lambda root: write(root, "README.md", "mark \U0001F600\n"),
        "emoji found",
    )
    expect_error(
        "trailing whitespace",
        lambda root: write(root, "README.md", "line with space \n"),
        "trailing whitespace",
    )
    expect_error(
        "tab character",
        lambda root: write(root, "README.md", "line\twith tab\n"),
        "tab character found",
    )
    expect_error(
        "CRLF",
        lambda root: (root / "README.md").write_bytes(b"line\r\n"),
        "CRLF line ending found",
    )
    expect_error(
        "UTF-8 BOM",
        lambda root: (root / "README.md").write_bytes(b"\xef\xbb\xbfline\n"),
        "UTF-8 BOM found",
    )

    text_hygiene_cases = (
        ("tests/sanitize/style_probe.c", "C source"),
        ("runtime/style_probe.h", "C header"),
        ("cmake/style_probe.cmake", "CMake script"),
        ("examples/style_probe.expected", "expected output"),
        ("LICENSE", "license file"),
        ("NOTICE", "notice file"),
    )
    for relative, label in text_hygiene_cases:
        expect_error(
            f"emoji in {label}",
            lambda root, relative=relative: write(
                root, relative, "mark \U0001F600\n"
            ),
            f"emoji found at {relative}:1",
        )
        expect_error(
            f"trailing whitespace in {label}",
            lambda root, relative=relative: write(
                root, relative, "line with space \n"
            ),
            f"trailing whitespace at {relative}:1",
        )
        expect_error(
            f"tab character in {label}",
            lambda root, relative=relative: write(
                root, relative, "line\twith tab\n"
            ),
            f"tab character found: {relative}",
        )
        expect_error(
            f"CRLF in {label}",
            lambda root, relative=relative: write_bytes(
                root, relative, b"line\r\n"
            ),
            f"CRLF line ending found: {relative}",
        )
        expect_error(
            f"UTF-8 BOM in {label}",
            lambda root, relative=relative: write_bytes(
                root, relative, b"\xef\xbb\xbfline\n"
            ),
            f"UTF-8 BOM found: {relative}",
        )

    expect_error(
        "header",
        lambda root: write(root, "src/include.hpp", "int value = 1;\n"),
        "project header not allowed",
    )
    expect_error(
        "cpp source",
        lambda root: write(root, "src/core.cpp", "int value = 1;\n"),
        "cpp source outside module unit",
    )
    expect_error(
        "module declaration",
        lambda root: write(root, "src/simd/bad.cppm", "int value = 1;\n"),
        "module unit without export module",
    )
    expect_error(
        "project include",
        lambda root: write(
            root,
            "src/simd/include.cppm",
            'export module reflect.simd.include;\n#include "local.hpp"\n',
        ),
        "project header include in module",
    )
    expect_error(
        "engine format knowledge",
        lambda root: write(
            root,
            "src/engine/leak.cppm",
            "export module reflect.engine.leak;\n// json\nint value = 1;\n",
        ),
        "engine module mentions JSON",
    )
    expect_error(
        "reflect umbrella",
        lambda root: write(
            root,
            "src/reflect.cppm",
            "export module reflect;\nexport import reflect.engine;\n",
        ),
        "reflect umbrella missing",
    )
    expect_error(
        "json umbrella",
        lambda root: write(
            root,
            "src/formats/json/json.cppm",
            "export module reflect.json;\nexport import reflect.json.parser;\n",
        ),
        "json umbrella missing",
    )
    expect_error(
        "test LOC ratio",
        lambda root: write(root, "tests/test_core.cpp", "int value = 1;\n"),
        "test LOC ratio",
    )

    errors, _summary = style_check.check_repository(ROOT)
    check(not errors, f"repository style check must pass: {errors!r}")

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"style check self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"style check self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
