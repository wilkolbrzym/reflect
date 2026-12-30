#!/usr/bin/env python3
"""Deterministically derive pull request labels from changed paths.

The script reads changed file paths from stdin or a file and writes labels
that are not already present, one per line, sorted. It only adds labels from
the repository catalog and never removes or replaces existing labels.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CATALOG_PATH = ROOT / ".github" / "labels.json"

DOC_PREFIXES = (
    "docs/",
    "assets/",
    ".github/ISSUE_TEMPLATE/",
)
DOC_FILES = {
    "CODE_OF_CONDUCT.md",
    "CONTRIBUTING.md",
    "LICENSE",
    "NOTICE",
    "README.md",
    "SECURITY.md",
}
BUILD_PREFIXES = ("cmake/",)
BUILD_FILES = {
    "CMakeLists.txt",
    "CMakePresets.json",
    "requirements.txt",
    "tests/CMakeLists.txt",
}
CI_PREFIXES = (
    ".github/workflows/",
    "scripts/ci/",
)
CI_FILES = {
    ".github/ci_manifest.json",
    ".github/dependabot.yml",
    ".github/labels.json",
    ".github/release-policy.json",
}
REPO_FILES = {
    ".github/pull_request_template.md",
    ".gitattributes",
    ".gitignore",
}


def read_lines(path: str | None) -> list[str]:
    if path is None:
        text = sys.stdin.read()
    else:
        text = Path(path).read_text(encoding="utf-8")
    return [line.strip() for line in text.splitlines() if line.strip()]


def parse_labels(text: str) -> set[str]:
    stripped = text.strip()
    if not stripped:
        return set()
    if stripped.startswith("["):
        try:
            data = json.loads(stripped)
        except json.JSONDecodeError as problem:
            raise ValueError(f"invalid JSON label list: {problem}") from problem
        if not isinstance(data, list) or not all(isinstance(item, str) for item in data):
            raise ValueError("JSON label list must be an array of strings")
        raw = data
    else:
        raw = []
        for line in stripped.splitlines():
            raw.extend(line.split(","))
    return {" ".join(item.strip().split()).lower() for item in raw if item.strip()}


def load_catalog(path: Path | None = None) -> set[str]:
    target = CATALOG_PATH if path is None else path
    try:
        data = json.loads(target.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as problem:
        raise ValueError(f"cannot read label catalog {target}: {problem}") from problem
    if not isinstance(data, list):
        raise ValueError(f"label catalog {target} must be a JSON array")
    return {
        entry["name"].strip()
        for entry in data
        if isinstance(entry, dict) and isinstance(entry.get("name"), str)
    }


def is_doc(path: str) -> bool:
    return (
        path in DOC_FILES
        or path.startswith(DOC_PREFIXES)
        or path.endswith(".md")
    )


def is_ci_path(path: str) -> bool:
    return path in CI_FILES or path.startswith(CI_PREFIXES)


def is_build_path(path: str) -> bool:
    return path in BUILD_FILES or path.startswith(BUILD_PREFIXES)


def is_repo_path(path: str) -> bool:
    return path in REPO_FILES or path.startswith(".github/ISSUE_TEMPLATE/")


def labels_for_path(path: str) -> set[str]:
    labels: set[str] = set()
    if path.endswith(".md") and path.startswith(
        ("src/", "benchmarks/", "tests/", "examples/")
    ):
        return {"area: docs"}
    if path.startswith("src/formats/json/"):
        name = Path(path).name
        if name == "lexer.cppm":
            labels.add("area: lexer")
        elif name == "parser.cppm":
            labels.add("area: parser")
        elif name == "serializer.cppm":
            labels.add("area: serializer")
        elif name in {"reflect.cppm", "reflection.cppm"}:
            labels.add("area: reflection")
        else:
            labels.add("area: json")
    elif path.startswith("src/engine/reflection"):
        labels.add("area: reflection")
    elif path.startswith("src/engine/"):
        labels.add("area: api")
    elif path == "src/reflect.cppm":
        labels.add("area: api")
    elif path.startswith(("src/format/", "src/sanitize/")):
        labels.add("area: api")
    elif path.startswith("runtime/"):
        labels.add("area: api")
    elif path.startswith("tools/"):
        labels.add("area: tooling")
    elif path.startswith("src/simd/"):
        labels.add("area: simd")
    elif path.startswith("tests/"):
        labels.add("area: tests")
        if path == "tests/CMakeLists.txt":
            labels.add("area: build")
        elif path == "tests/parser/test_lexer.cpp":
            labels.add("area: lexer")
        elif path == "tests/parser/test_serializer.cpp":
            labels.add("area: serializer")
        elif path.startswith("tests/parser/"):
            labels.add("area: parser")
        elif path.startswith("tests/simd/"):
            labels.add("area: simd")
        elif path.startswith("tests/api/"):
            labels.add("area: api")
        elif path.startswith("tests/engine/test_reflection"):
            labels.add("area: reflection")
        elif path.startswith("tests/engine/test_format"):
            labels.add("area: api")
        elif path.startswith(
            (
                "tests/builder/",
                "tests/clean/",
                "tests/engine/",
                "tests/ondemand/",
                "tests/patch/",
                "tests/scanner/",
                "tests/stability/",
                "tests/stream/",
            )
        ):
            labels.add("area: json")
    elif path.startswith("benchmarks/"):
        labels.add("area: performance")
    elif path.startswith("examples/"):
        labels.add("area: docs")
    elif path.startswith("scripts/ci/"):
        labels.add("area: ci")
        labels.add("area: tooling")
    elif path.startswith(".github/workflows/") or path in CI_FILES:
        labels.add("area: ci")
    elif is_repo_path(path):
        labels.add("area: repo")
    elif is_build_path(path):
        labels.add("area: build")
        if path == "requirements.txt":
            labels.add("area: ci")
    elif is_doc(path):
        labels.add("area: docs")
    return labels


def inferred_type(paths: list[str], existing: set[str]) -> str | None:
    if not paths or any(label.startswith("type:") for label in existing):
        return None
    if all(is_doc(path) or path.startswith("examples/") for path in paths):
        return "type: docs"
    if all(path.startswith("tests/") for path in paths):
        return "type: tests"
    if all(is_ci_path(path) for path in paths):
        return "type: ci"
    if all(is_build_path(path) for path in paths):
        return "type: build"
    if all(path.startswith("benchmarks/") for path in paths):
        return "type: performance"
    if all(is_repo_path(path) for path in paths):
        return "type: chore"
    return None


def compute_labels(paths: list[str], existing: set[str], catalog: set[str]) -> list[str]:
    wanted: set[str] = set()
    for path in paths:
        wanted |= labels_for_path(path)
    inferred = inferred_type(paths, existing)
    if inferred is not None:
        wanted.add(inferred)
    existing_normalized = {" ".join(item.strip().split()).lower() for item in existing}
    additions = sorted(
        label
        for label in wanted
        if label in {item.lower() for item in catalog}
        and label.lower() not in existing_normalized
    )
    return additions


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("changed_file", nargs="?")
    parser.add_argument("--existing", action="append", default=[])
    parser.add_argument("--existing-file")
    parser.add_argument("--catalog")
    args = parser.parse_args()

    try:
        paths = read_lines(args.changed_file)
        existing: set[str] = set()
        if args.existing_file:
            existing |= parse_labels(
                Path(args.existing_file).read_text(encoding="utf-8")
            )
        for item in args.existing:
            existing |= parse_labels(item)
        catalog = load_catalog(Path(args.catalog) if args.catalog else None)
        additions = compute_labels(paths, existing, catalog)
    except (OSError, ValueError) as problem:
        print(f"auto_label: {problem}", file=sys.stderr)
        return 2

    for label in additions:
        print(label)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
