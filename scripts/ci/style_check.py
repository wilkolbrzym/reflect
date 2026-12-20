#!/usr/bin/env python3
"""Lightweight style and architecture checks for Reflect.

The checks are intentionally fast and run on every pull request, including
documentation-only changes.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EMOJI = re.compile("[\U0001F000-\U0001FAFF\u2600-\u27BF\uFE0F\u200D]")
TEXT_SUFFIXES = {
    ".md",
    ".cppm",
    ".cpp",
    ".hpp",
    ".txt",
    ".yml",
    ".yaml",
    ".json",
    ".sh",
    ".py",
    ".in",
}
BINARY_SUFFIXES = {".png", ".jpg", ".jpeg", ".gif", ".ico", ".webp", ".zst"}


def tracked_files() -> list[Path]:
    files: list[Path] = []
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        if any(part in {".git", "build", ".cmake-venv"} for part in path.parts):
            continue
        files.append(path)
    return sorted(files)


def is_code_line(line: str) -> bool:
    stripped = line.strip()
    return bool(stripped) and not stripped.startswith("//")


def code_lines(paths: list[Path]) -> int:
    total = 0
    for path in paths:
        try:
            text = path.read_text(encoding="utf-8")
        except (UnicodeDecodeError, OSError):
            continue
        total += sum(1 for line in text.splitlines() if is_code_line(line))
    return total


def fail(errors: list[str]) -> int:
    for error in errors:
        print(f"ERROR: {error}")
    print(f"style check failed with {len(errors)} error(s)")
    return 1


def main() -> int:
    errors: list[str] = []
    files = tracked_files()

    # 1. No emoji in repository text.
    for path in files:
        if path.suffix.lower() in BINARY_SUFFIXES:
            continue
        if path.suffix.lower() not in TEXT_SUFFIXES and path.name not in {
            "CMakeLists.txt",
            ".gitignore",
            ".gitattributes",
            ".editorconfig",
        }:
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (UnicodeDecodeError, OSError):
            continue
        for line_number, line in enumerate(text.splitlines(), 1):
            if EMOJI.search(line):
                errors.append(
                    f"emoji found at {path.relative_to(ROOT)}:{line_number}"
                )

    # 2. Modules-only project source: no headers, no .cpp in src/.
    src = ROOT / "src"
    for path in sorted(src.rglob("*")):
        if not path.is_file():
            continue
        if path.suffix in {".h", ".hpp", ".hxx", ".hh"}:
            errors.append(f"project header not allowed: {path.relative_to(ROOT)}")
        if path.suffix == ".cpp":
            errors.append(f"cpp source outside module unit: {path.relative_to(ROOT)}")
        if path.suffix == ".cppm":
            text = path.read_text(encoding="utf-8")
            if "export module" not in text:
                errors.append(f"module unit without export module: {path.relative_to(ROOT)}")
            if '#include "' in text:
                errors.append(f"project header include in module: {path.relative_to(ROOT)}")

    # 3. Engine and SIMD layers must not know any format.
    for layer in ("engine", "simd"):
        for module_file in sorted((ROOT / "src" / layer).glob("*.cppm")):
            text = module_file.read_text(encoding="utf-8").lower()
            if "import reflect.json" in text or "reflect::json" in text or "json" in text:
                errors.append(
                    f"{layer} module mentions JSON: {module_file.relative_to(ROOT)}"
                )

    # 4. Umbrella and format module boundaries.
    reflect_umbrella = (ROOT / "src" / "reflect.cppm").read_text(encoding="utf-8")
    for required in (
        "export import reflect.simd;",
        "export import reflect.engine;",
        "export import reflect.engine.reflection;",
        "export import reflect.engine.format;",
        "export import reflect.json;",
    ):
        if required not in reflect_umbrella:
            errors.append(f"reflect umbrella missing: {required}")

    json_umbrella = (ROOT / "src" / "formats" / "json" / "json.cppm").read_text(
        encoding="utf-8"
    )
    for required in (
        "export import reflect.json.scanner;",
        "export import reflect.json.ondemand;",
        "export import reflect.json.parser;",
        "export import reflect.json.serializer;",
        "export import reflect.json.reflect;",
    ):
        if required not in json_umbrella:
            errors.append(f"json umbrella missing: {required}")

    # 5. Test LOC must be at least 2x library LOC.
    library_files = sorted(src.rglob("*.cppm"))
    test_files = sorted(
        path
        for path in (ROOT / "tests").rglob("*")
        if path.is_file() and path.suffix in {".cpp", ".cppm"}
    )
    library_loc = code_lines(library_files)
    test_loc = code_lines(test_files)
    ratio = (test_loc / library_loc) if library_loc else 0.0
    if ratio < 2.0:
        errors.append(
            f"test LOC ratio {ratio:.2f}x is below 2.0x "
            f"({test_loc} tests / {library_loc} library)"
        )

    if errors:
        return fail(errors)

    print(
        "style/architecture OK: "
        f"{len(files)} files, {library_loc} library LOC, "
        f"{test_loc} test LOC ({ratio:.2f}x)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
