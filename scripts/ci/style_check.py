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
    ".h",
    ".hpp",
    ".c",
    ".cmake",
    ".expected",
    ".txt",
    ".yml",
    ".yaml",
    ".json",
    ".sh",
    ".py",
    ".in",
}
# Raw JSON corpus fixtures (.input) and tab-delimited manifests (.tsv) carry
# intentional bytes, tabs, and line endings and are excluded from hygiene
# checks.
BINARY_SUFFIXES = {".png", ".jpg", ".jpeg", ".gif", ".ico", ".webp", ".zst"}


def tracked_files(root: Path = ROOT) -> list[Path]:
    files: list[Path] = []
    for path in root.rglob("*"):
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


def check_repository(root: Path = ROOT) -> tuple[list[str], str]:
    errors: list[str] = []
    files = tracked_files(root)

    # 1. No emoji in repository text.
    for path in files:
        if path.suffix.lower() in BINARY_SUFFIXES:
            continue
        if path.suffix.lower() not in TEXT_SUFFIXES and path.name not in {
            "CMakeLists.txt",
            ".gitignore",
            ".gitattributes",
            ".editorconfig",
            "LICENSE",
            "NOTICE",
        }:
            continue
        try:
            text = path.read_bytes().decode("utf-8")
        except (UnicodeDecodeError, OSError):
            continue
        if text.startswith("\ufeff"):
            errors.append(f"UTF-8 BOM found: {path.relative_to(root)}")
        if "\r" in text:
            errors.append(f"CRLF line ending found: {path.relative_to(root)}")
        if "\t" in text:
            errors.append(f"tab character found: {path.relative_to(root)}")
        for line_number, line in enumerate(text.splitlines(), 1):
            if EMOJI.search(line):
                errors.append(
                    f"emoji found at {path.relative_to(root)}:{line_number}"
                )
            if line != line.rstrip():
                errors.append(
                    f"trailing whitespace at {path.relative_to(root)}:{line_number}"
                )

    # 2. Modules-only project source: no headers, no .cpp in src/.
    src = root / "src"
    for path in sorted(src.rglob("*")):
        if not path.is_file():
            continue
        if path.suffix in {".h", ".hpp", ".hxx", ".hh"}:
            errors.append(f"project header not allowed: {path.relative_to(root)}")
        if path.suffix == ".cpp":
            text = path.read_text(encoding="utf-8")
            is_implementation = bool(
                re.search(
                    r"(?m)^module\s+[A-Za-z_][A-Za-z0-9_.]*\s*;\s*$", text
                )
            )
            if not is_implementation:
                errors.append(f"cpp source outside module unit: {path.relative_to(root)}")
        if path.suffix == ".cppm":
            text = path.read_text(encoding="utf-8")
            if "export module" not in text:
                errors.append(
                    f"module unit without export module: {path.relative_to(root)}"
                )
            if '#include "' in text:
                errors.append(f"project header include in module: {path.relative_to(root)}")

    # 3. Engine and SIMD layers must not know any format.
    for layer in ("engine", "simd"):
        for module_file in sorted((root / "src" / layer).glob("*.cppm")):
            text = module_file.read_text(encoding="utf-8").lower()
            if "import reflect.json" in text or "reflect::json" in text or "json" in text:
                errors.append(
                    f"{layer} module mentions JSON: {module_file.relative_to(root)}"
                )

    # 4. Umbrella and format module boundaries.
    reflect_umbrella = (root / "src" / "reflect.cppm").read_text(encoding="utf-8")
    for required in (
        "export import reflect.simd;",
        "export import reflect.engine;",
        "export import reflect.engine.reflection;",
        "export import reflect.engine.format;",
        "export import reflect.json;",
    ):
        if required not in reflect_umbrella:
            errors.append(f"reflect umbrella missing: {required}")

    json_umbrella = (root / "src" / "formats" / "json" / "json.cppm").read_text(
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
        for path in (root / "tests").rglob("*")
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

    summary = (
        "style/architecture OK: "
        f"{len(files)} files, {library_loc} library LOC, "
        f"{test_loc} test LOC ({ratio:.2f}x)"
    )
    return errors, summary


def main() -> int:
    errors, summary = check_repository(ROOT)
    if errors:
        return fail(errors)
    print(summary)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
