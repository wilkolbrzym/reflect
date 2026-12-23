#!/usr/bin/env python3
"""Select CTest labels for the changed files.

The output is written as GitHub Actions step outputs:
labels=...
run_build=true|false
summary=...
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

FULL = "__all__"

# Files whose change requires the complete suite.
FULL_TRIGGERS = {
    "CMakeLists.txt",
    "CMakePresets.json",
    "src/reflect.cppm",
    "tests/CMakeLists.txt",
    "tests/framework/test_harness.cpp",
    "tests/framework/test_harness.cppm",
    "tests/framework/test_main.cpp",
}

DOC_PREFIXES = (
    "docs/",
    "assets/",
    ".github/ISSUE_TEMPLATE/",
)
DOC_FILES = {
    "README.md",
    "LICENSE",
    "CODE_OF_CONDUCT.md",
    "CONTRIBUTING.md",
    "SECURITY.md",
    ".github/labels.json",
    ".github/pull_request_template.md",
    ".gitignore",
    ".gitattributes",
}


def read_changed(path: str | None) -> list[str]:
    if path is None:
        text = sys.stdin.read()
    else:
        text = Path(path).read_text(encoding="utf-8")
    return [line.strip() for line in text.splitlines() if line.strip()]


def dependencies(label: str) -> set[str]:
    graph = {
        "engine": {
            "api",
            "builder",
            "clean",
            "engine",
            "final",
            "format",
            "io",
            "lexer",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "simd",
            "stability",
            "stream",
            "validate",
        },
        "simd": {
            "api",
            "builder",
            "clean",
            "dom_api",
            "final",
            "format",
            "io",
            "lexer",
            "ondemand",
            "parser",
            "patch",
            "perf_dom",
            "perf_simd",
            "perf_typed",
            "reflection",
            "scanner",
            "serializer",
            "simd",
            "stability",
            "stream",
            "validate",
        },
        "format": {
            "api",
            "builder",
            "dom_api",
            "final",
            "format",
            "io",
            "parser",
            "patch",
            "perf_typed",
            "reflection",
            "scanner",
            "stability",
            "stream",
            "validate",
            "perf_dom",
        },
        "scanner": {
            "api",
            "builder",
            "clean",
            "final",
            "io",
            "ondemand",
            "parser",
            "reflection",
            "scanner",
            "stability",
            "stream",
            "validate",
            "perf_typed",
            "perf_dom",
        },
        "ondemand": {
            "api",
            "final",
            "ondemand",
            "reflection",
            "stability",
            "stream",
            "validate",
            "perf_typed",
            "inheritance",
        },
        "stream": {
            "api",
            "final",
            "ondemand",
            "parser",
            "reflection",
            "scanner",
            "stability",
            "stream",
            "validate",
            "inheritance",
        },
        "validate": {
            "api",
            "builder",
            "clean",
            "final",
            "ondemand",
            "parser",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
            "inheritance",
        },
        "lexer": {
            "api",
            "dom_api",
            "final",
            "lexer",
            "parser",
            "patch",
            "perf_typed",
            "reflection",
            "stability",
            "perf_dom",
        },
        "parser": {
            "api",
            "builder",
            "clean",
            "dom_api",
            "final",
            "io",
            "parser",
            "patch",
            "perf_typed",
            "reflection",
            "stability",
            "stream",
            "perf_dom",
        },
        "serializer": {
            "api",
            "builder",
            "final",
            "io",
            "reflection",
            "serializer",
            "stability",
            "validate",
        },
        "clean": {
            "api",
            "clean",
            "final",
            "parser",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "validate",
        },
        "builder": {
            "api",
            "builder",
            "final",
            "format",
            "io",
            "reflection",
            "serializer",
            "stability",
            "perf_typed",
            "inheritance",
        },
        "io": {
            "api",
            "builder",
            "final",
            "format",
            "io",
            "parser",
            "reflection",
            "serializer",
            "stability",
            "perf_typed",
            "inheritance",
        },
        "patch": {
            "api",
            "builder",
            "final",
            "io",
            "parser",
            "patch",
            "reflection",
            "serializer",
            "stability",
            "validate",
            "inheritance",
        },
        "api": {
            "api",
            "builder",
            "clean",
            "final",
            "io",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
            "inheritance",
        },
        "dom_api": {
            "api",
            "builder",
            "clean",
            "dom_api",
            "final",
            "io",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
        },
        "reflection": {
            "api",
            "builder",
            "clean",
            "dom_api",
            "final",
            "format",
            "io",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
            "perf_typed",
            "perf_dom",
            "inheritance",
        },
        "stability": {
            "api",
            "builder",
            "clean",
            "final",
            "format",
            "io",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
        },
        "final": {
            "api",
            "builder",
            "clean",
            "final",
            "format",
            "io",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stability",
            "stream",
            "validate",
        },
        "inheritance": {
            "inheritance",
        },
        "examples": {"examples"},
        "style": {"style"},
        "architecture": {"architecture"},
    }
    return set(graph.get(label, {label}))


# Test files grouped by domain directory; every focused test file must be
# listed explicitly so unknown tests fall back to the full suite.
TEST_LABEL_MAP = {
    "tests/engine/test_engine.cpp": {"engine"},
    "tests/simd/test_simd.cpp": {"simd"},
    "tests/simd/test_simd_avx512.cpp": {"simd"},
    "tests/scanner/test_scanner.cpp": {"scanner"},
    "tests/ondemand/test_ondemand.cpp": {"ondemand"},
    "tests/stream/test_stream.cpp": {"stream"},
    "tests/stream/test_validate.cpp": {"validate"},
    "tests/engine/test_format.cpp": {"format"},
    "tests/parser/test_lexer.cpp": {"lexer"},
    "tests/parser/test_parser.cpp": {"parser"},
    "tests/parser/test_serializer.cpp": {"serializer"},
    "tests/engine/test_reflection.cpp": {"reflection"},
    "tests/engine/test_reflection_inheritance.cpp": {"inheritance"},
    "tests/clean/test_clean.cpp": {"clean"},
    "tests/clean/test_clean_edge.cpp": {"clean"},
    "tests/builder/test_builder.cpp": {"builder"},
    "tests/builder/test_io.cpp": {"io"},
    "tests/api/test_api_modern.cpp": {"api"},
    "tests/api/test_api_edge.cpp": {"api"},
    "tests/ondemand/test_dom_api.cpp": {"dom_api"},
    "tests/patch/test_patch.cpp": {"patch"},
    "tests/stability/test_stability.cpp": {"stability"},
    "tests/stability/test_final_edge.cpp": {"final"},
    "tests/parser/test_perf_dom.cpp": {"perf_dom"},
    "tests/ondemand/test_perf_typed.cpp": {"perf_typed"},
    "tests/simd/test_perf_simd.cpp": {"perf_simd"},
    "tests/architecture/test_architecture.cpp": {"style", "architecture"},
    "tests/conformance/test_conformance.cpp": {"conformance"},
}


def labels_for_file(path: str) -> tuple[bool, set[str]]:
    """Return (needs_build, labels) for one changed path."""
    if path in FULL_TRIGGERS:
        return True, {FULL}
    if path.startswith("scripts/ci/") or path.startswith(".github/workflows/"):
        return True, {FULL}
    if path in DOC_FILES or path.startswith(DOC_PREFIXES):
        return False, set()
    if path.startswith("src/engine/engine.cppm"):
        return True, {FULL}
    if path.startswith("src/engine/format.cppm"):
        return True, {"format", "reflection"}
    if path.startswith("src/engine/reflection.cppm"):
        return True, {"format", "reflection", "serializer", "parser"}
    if path.startswith("src/simd/"):
        return True, {"simd"}
    if path.startswith("src/formats/json/scanner.cppm"):
        return True, {"scanner", "ondemand", "parser", "reflection"}
    if path.startswith("src/formats/json/ondemand.cppm"):
        return True, {"ondemand"}
    if path.startswith("src/formats/json/stream.cppm"):
        return True, {"stream"}
    if path.startswith("src/formats/json/validate.cppm"):
        return True, {"validate"}
    if path.startswith("src/formats/json/lexer.cppm"):
        return True, {"lexer", "parser", "reflection"}
    if path.startswith("src/formats/json/parser.cppm"):
        return True, {"parser", "reflection"}
    if path.startswith("src/formats/json/serializer.cppm"):
        return True, {"serializer", "reflection"}
    if path.startswith("src/formats/json/reflect.cppm"):
        return True, {"reflection"}
    if path.startswith("src/formats/json/clean.cppm"):
        return True, {"clean", "parser", "scanner", "serializer"}
    if path.startswith("src/formats/json/builder.cppm"):
        return True, {"builder"}
    if path.startswith("src/formats/json/io.cppm"):
        return True, {"io"}
    if path.startswith("src/formats/json/patch.cppm"):
        return True, {"patch"}
    if path.startswith("src/formats/json/json.cppm"):
        return True, {
            "scanner",
            "ondemand",
            "stream",
            "validate",
            "parser",
            "serializer",
            "reflection",
            "clean",
            "builder",
            "io",
            "patch",
        }
    test_labels = TEST_LABEL_MAP.get(path)
    if test_labels is not None:
        return True, set(test_labels)
    if path.startswith("tests/"):
        return True, {FULL}
    if path.startswith("examples/"):
        return True, {"examples"}
    if path.startswith("benchmarks/"):
        return True, set()
    if path.startswith("src/") and path.endswith((".cppm", ".cpp", ".hpp", ".h")):
        return True, {FULL}
    return False, set()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("changed_file", nargs="?")
    args = parser.parse_args()

    changed = read_changed(args.changed_file)
    if not changed or FULL in changed:
        print(f"labels={FULL}")
        print("run_build=true")
        print("summary=full suite (all changed paths)")
        return 0

    needs_build = False
    labels: set[str] = set()
    full = False

    for path in changed:
        build, file_labels = labels_for_file(path)
        needs_build = needs_build or build
        if FULL in file_labels:
            full = True
            break
        labels |= file_labels

    if full:
        print(f"labels={FULL}")
        print("run_build=true")
        print(f"summary=full suite ({len(changed)} changed files)")
        return 0

    if needs_build:
        # The lightweight style and architecture checks run for every build.
        labels |= {"style", "architecture"}
        expanded: set[str] = set()
        for label in labels:
            expanded |= dependencies(label)
        labels = expanded
        label_text = "|".join(sorted(labels)) if labels else "style|architecture"
        print("labels=" + label_text)
        print("run_build=true")
        print(f"summary=selected labels: {label_text} ({len(changed)} changed files)")
    else:
        print("labels=")
        print("run_build=false")
        print(f"summary=style and architecture check only ({len(changed)} doc files)")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
