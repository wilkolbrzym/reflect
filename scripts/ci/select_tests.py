#!/usr/bin/env python3
"""Select CTest labels and CI hints for changed files and pull request labels.

The output is written as GitHub Actions step outputs:
labels=...
run_build=true|false
summary=...
run_benchmarks=...
run_fuzzing=...
docs_required=...
tests_required=...
run_codeql=...
conformance_hint=...
compilers=...
platforms=...
priority=...
merge_policy=...
hold_merge=...
merge_when_green=...
label_notes=...
scope=docs-only|ci|tooling|build|benchmark-only|tests|examples|non-core|core
selection=targeted|full
budget_row=...
budget_normal=...
budget_asan=...
budget_ubsan=...
budget_reflectsan=...
budget_fuzz=...
budget_stress=...
budgets={...}
budget_reasons=...
job_timeout_minutes={...}
job_timeout_test=...
job_timeout_sanitize=...
job_timeout_arm64=...
job_timeout_reflectsan=...
job_timeout_fuzz=...
job_timeout_stress=...

Changed files establish the baseline selection. Labels can add CTest labels,
force the full suite, or set workflow and matrix hints, but never remove
coverage selected by changed files. Budgets are deterministic caps derived
from changed paths, labels, and selection; a zero budget means no build or
test job runs, and a breached budget fails the job.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

FULL = "__all__"
CATALOG_PATH = Path(__file__).resolve().parents[2] / ".github" / "labels.json"

# Adaptive test budgets in minutes. A zero budget means that no build or test
# job runs for the plan; it is never used to skip a required check. Budgets are
# deterministic caps: a timeout is a failure and makes the CI gate red.
BUDGET_KINDS = ("normal", "asan", "ubsan", "reflectsan", "fuzz", "stress")
BUDGET_FLOORS = {
    "normal": 5,
    "asan": 5,
    "ubsan": 5,
    "reflectsan": 10,
    "fuzz": 2,
    "stress": 15,
}
BUDGET_CEILINGS = {
    "normal": 20,
    "asan": 20,
    "ubsan": 20,
    "reflectsan": 60,
    "fuzz": 10,
    "stress": 120,
}
BUDGET_ROWS = {
    "docs-only": {
        "normal": 0,
        "asan": 0,
        "ubsan": 0,
        "reflectsan": 0,
        "fuzz": 0,
        "stress": 0,
    },
    "benchmark-only": {
        "normal": 5,
        "asan": 5,
        "ubsan": 5,
        "reflectsan": 15,
        "fuzz": 2,
        "stress": 20,
    },
    "targeted": {
        "normal": 5,
        "asan": 10,
        "ubsan": 10,
        "reflectsan": 20,
        "fuzz": 2,
        "stress": 30,
    },
    "core-targeted": {
        "normal": 10,
        "asan": 15,
        "ubsan": 15,
        "reflectsan": 30,
        "fuzz": 5,
        "stress": 45,
    },
    "full-core-build": {
        "normal": 15,
        "asan": 15,
        "ubsan": 15,
        "reflectsan": 40,
        "fuzz": 5,
        "stress": 60,
    },
    "ci-tooling-full": {
        "normal": 10,
        "asan": 15,
        "ubsan": 15,
        "reflectsan": 40,
        "fuzz": 3,
        "stress": 30,
    },
}
PRIORITY_BUDGET_BONUS = {
    "normal": 5,
    "asan": 5,
    "ubsan": 5,
    "reflectsan": 10,
    "fuzz": 3,
    "stress": 30,
}
JOB_SETUP_MINUTES = 20
# Each build/test phase receives its test budget plus one setup/build
# allowance. The sanitize job builds and tests both sanitizer and ReflectSan
# configurations, so its ceiling sums both phases and both allowances.
JOB_TIMEOUT_PHASES = {
    "test": ["normal"],
    "arm64": ["normal"],
    "sanitize": [["asan", "ubsan"], ["reflectsan"]],
    "reflectsan": ["reflectsan"],
    "fuzz": ["fuzz"],
    "stress": ["stress"],
}

# Files whose change requires the complete suite.
FULL_TRIGGERS = {
    "CMakeLists.txt",
    "CMakePresets.json",
    "requirements.txt",
    "src/reflect.cppm",
    "tests/CMakeLists.txt",
    "tests/framework/test_harness.cpp",
    "tests/framework/test_harness.cppm",
    "tests/framework/test_main.cpp",
    ".github/ci_manifest.json",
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
    ".github/dependabot.yml",
    ".github/pull_request_template.md",
    ".gitignore",
    ".gitattributes",
}

# Path classes used for deterministic budget selection, ordered from the
# narrowest to the broadest impact. Combining paths selects the highest class.
SCOPE_ORDER = (
    "docs-only",
    "ci",
    "tooling",
    "build",
    "benchmark-only",
    "tests",
    "examples",
    "non-core",
    "core",
)
BUILD_SCOPE_FILES = {
    "CMakeLists.txt",
    "CMakePresets.json",
    "requirements.txt",
    "tests/CMakeLists.txt",
}
BUILD_SCOPE_PREFIXES = ("tests/framework/", "cmake/")


def is_doc_scope_path(path: str) -> bool:
    return (
        path in DOC_FILES
        or path in {"NOTICE"}
        or path.endswith(".md")
        or path.startswith(DOC_PREFIXES)
    )


def scope_for_path(path: str) -> str:
    """Classify one changed path into a deterministic budget scope."""
    if path == FULL:
        return "core"
    if (
        path.startswith(".github/workflows/")
        or path.startswith("scripts/ci/")
        or path == ".github/ci_manifest.json"
    ):
        return "ci"
    if path.endswith(".md") and path.startswith(
        ("src/", "benchmarks/", "tests/", "examples/")
    ):
        return "docs-only"
    if path in BUILD_SCOPE_FILES or path.startswith(BUILD_SCOPE_PREFIXES):
        return "build"
    if path.startswith("scripts/"):
        return "tooling"
    if path.startswith("benchmarks/"):
        return "benchmark-only"
    if path.startswith("tests/"):
        return "tests"
    if path.startswith("examples/"):
        return "examples"
    if path.startswith("src/"):
        return "core"
    if is_doc_scope_path(path):
        return "docs-only"
    return "non-core"


def changed_scope(changed: list[str]) -> str:
    """Combine per-path scopes using the documented precedence order."""
    if not changed or FULL in changed:
        return "core"
    return max((scope_for_path(path) for path in changed), key=SCOPE_ORDER.index)


def clamp_budget(kind: str, minutes: int) -> int:
    """Clamp an active budget to its documented floor and ceiling."""
    if kind not in BUDGET_FLOORS:
        raise ValueError(f"unknown budget kind: {kind}")
    if minutes <= 0:
        return 0
    return max(BUDGET_FLOORS[kind], min(BUDGET_CEILINGS[kind], minutes))


def compute_budgets(
    scope: str,
    selection: str,
    run_build: bool,
    plan: dict[str, object],
) -> dict[str, object]:
    """Compute deterministic test budgets, reasons, and job timeout ceilings."""
    reasons = [f"scope={scope}", f"selection={selection}"]
    if selection == "full":
        if scope in {"ci", "tooling"}:
            row = "ci-tooling-full"
            reasons.append("full selection for CI or tooling change")
        else:
            row = "full-core-build"
            reasons.append("full selection")
        full_reasons = set(plan.get("full_reasons", set()))
        if full_reasons:
            reasons.append("label triggers: " + ", ".join(sorted(full_reasons)))
    elif not run_build:
        row = "docs-only"
        reasons.append("no build tests selected")
    elif scope == "core":
        row = "core-targeted"
        reasons.append("targeted core change")
    elif scope == "benchmark-only":
        row = "benchmark-only"
        reasons.append("benchmark-only change")
    elif scope == "tests":
        row = "targeted"
        reasons.append("targeted tests change")
    elif scope == "examples":
        row = "targeted"
        reasons.append("targeted examples change")
    elif scope == "docs-only":
        row = "targeted"
        reasons.append("label-driven targeted build")
    else:
        row = "targeted"
        reasons.append("targeted non-core change")

    budgets = {kind: int(BUDGET_ROWS[row][kind]) for kind in BUDGET_KINDS}
    if plan.get("run_fuzzing"):
        if not run_build:
            budgets["fuzz"] = clamp_budget("fuzz", BUDGET_FLOORS["fuzz"])
            reasons.append("fuzzing label activates fuzz budget")
        else:
            reasons.append("fuzzing label requested; fuzz budget from scope row")

    priority = str(plan.get("priority", ""))
    if priority in {"critical", "high"}:
        applied = False
        for kind in BUDGET_KINDS:
            if budgets[kind] > 0:
                budgets[kind] += PRIORITY_BUDGET_BONUS[kind]
                applied = True
        if applied:
            reasons.append(f"priority={priority} adds bonus minutes")

    for kind in BUDGET_KINDS:
        budgets[kind] = clamp_budget(kind, budgets[kind])

    if plan.get("ctest_labels"):
        reasons.append(
            "label selections: " + ", ".join(sorted(plan["ctest_labels"]))
        )
    compilers = list(plan.get("compilers", []))
    if compilers and compilers != ["gcc", "clang"]:
        reasons.append(
            "compiler hints do not change budgets: " + ",".join(compilers)
        )
    platforms = list(plan.get("platforms", []))
    if platforms and platforms != ["linux"]:
        reasons.append(
            "platform hints do not change budgets: " + ",".join(platforms)
        )

    job_timeouts = {}
    for job, sources in JOB_TIMEOUT_PHASES.items():
        phases = (
            [sources]
            if sources and all(isinstance(item, str) for item in sources)
            else sources
        )
        job_timeouts[job] = sum(
            max(budgets[kind] for kind in phase) + JOB_SETUP_MINUTES
            for phase in phases
        )
    return {
        "scope": scope,
        "selection": selection,
        "row": row,
        "budgets": budgets,
        "budget_reasons": reasons,
        "job_timeout_minutes": job_timeouts,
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
            "lazy_scan",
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
            "lazy_scan",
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
    "tests/ondemand/test_ondemand_gap.cpp": {"ondemand"},
    "tests/ondemand/test_lazy_scan.cpp": {"lazy_scan"},
    "tests/stream/test_stream.cpp": {"stream"},
    "tests/stream/test_validate.cpp": {"validate"},
    "tests/engine/test_format.cpp": {"format"},
    "tests/beve/test_beve.cpp": {"beve"},
    "tests/sanitize/test_sanitize.cpp": {"sanitize"},
    "tests/sanitize/test_report_limits.cpp": {"sanitize"},
    "tests/sanitize/test_runtime.cpp": {"sanitize"},
    "tests/sanitize/test_shadow.cpp": {"sanitize"},
    "tests/sanitize/test_witness.cpp": {"sanitize"},
    "tests/sanitize/reflectsan_rt_c_test.c": {"sanitize"},
    "tests/sanitize/reflectsan_rt_parity.cpp": {"sanitize"},
    "tests/parser/test_lexer.cpp": {"lexer"},
    "tests/parser/test_parser.cpp": {"parser"},
    "tests/parser/test_serializer.cpp": {"serializer"},
    "tests/parser/test_portable_fallbacks.cpp": {"parser", "serializer"},
    "tests/parser/test_float_format_parity.cpp": {"parser", "serializer"},
    "tests/engine/test_reflection.cpp": {"reflection"},
    "tests/engine/test_reflection_inheritance.cpp": {"inheritance"},
    "tests/clean/test_clean.cpp": {"clean"},
    "tests/clean/test_clean_canonical_perf.cpp": {"clean"},
    "tests/clean/test_clean_edge.cpp": {"clean"},
    "tests/builder/test_builder.cpp": {"builder"},
    "tests/builder/test_io.cpp": {"io"},
    "tests/api/test_api_modern.cpp": {"api"},
    "tests/api/test_api_edge.cpp": {"api"},
    "tests/api/test_format_api.cpp": {"format"},
    "tests/ondemand/test_dom_api.cpp": {"dom_api", "ondemand"},
    "tests/patch/test_patch.cpp": {"patch"},
    "tests/pointer/test_pointer.cpp": {"api"},
    "tests/stability/test_stability.cpp": {"stability"},
    "tests/stability/test_final_edge.cpp": {"final"},
    "tests/parser/test_perf_dom.cpp": {"perf_dom"},
    "tests/dom/test_dom.cpp": {"dom"},
    "tests/ondemand/test_perf_typed.cpp": {"perf_typed"},
    "tests/simd/test_perf_simd.cpp": {"perf_simd"},
    "tests/architecture/test_architecture.cpp": {"style", "architecture"},
    "tests/conformance/test_conformance.cpp": {"conformance"},
    "tests/conformance/test_json_corpus.cpp": {"conformance"},
}

# Format-scoped labels select exactly one format's test suites plus the shared
# engine format-contract tests. Adding a format extends this registry and the
# matching catalog and manifest entries; it must not require engine changes.
FORMAT_PREFIX = "format: "
FORMAT_CONTRACT_SUITES = frozenset({"format"})
FORMAT_LABEL_TESTS = {
    "format: json": frozenset(
        {
            "api",
            "builder",
            "clean",
            "dom",
            "io",
            "lazy_scan",
            "lexer",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stream",
            "validate",
        }
    ),
    # The in-test second format frontend shares the engine contract suite and
    # has no production format-specific suites.
    "format: test-frontend": frozenset(),
    "format: beve": frozenset({"beve"}),
}
ALL_FORMAT_SUITES = FORMAT_CONTRACT_SUITES | frozenset(
    suite
    for suites in FORMAT_LABEL_TESTS.values()
    for suite in suites
)
ENGINE_CONTRACT_PATHS = frozenset(
    {
        "src/engine/format.cppm",
        "src/engine/reflection.cppm",
        "src/format/format.cppm",
    }
)


def format_label_tests(label: str) -> set[str]:
    """Return the complete test selection for a supported format label."""
    return set(FORMAT_LABEL_TESTS[label]) | set(FORMAT_CONTRACT_SUITES)


def _labels_for_file(path: str) -> tuple[bool, set[str]]:
    if path in FULL_TRIGGERS:
        return True, {FULL}
    if (
        path.startswith("scripts/ci/")
        or path.startswith(".github/workflows/")
        or path.startswith("cmake/")
    ):
        return True, {FULL}
    if (
        path in DOC_FILES
        or path.startswith(DOC_PREFIXES)
        or (
            path.startswith(("src/", "benchmarks/", "tests/", "examples/"))
            and path.endswith(".md")
        )
    ):
        return False, set()
    if path.startswith("src/engine/engine.cppm"):
        return True, {FULL}
    if path in ENGINE_CONTRACT_PATHS:
        return True, set(ALL_FORMAT_SUITES)
    if path.startswith("src/simd/"):
        return True, {"simd"}
    if path.startswith("src/sanitize/") or path.startswith("runtime/"):
        return True, {"sanitize"}
    if (
        path.startswith("tools/reflectsan/")
        or path.startswith("tools/reflectsan_plugin/")
        or path == "tools/CMakeLists.txt"
    ):
        return True, {"sanitize"}
    if path.startswith("src/formats/beve/"):
        return True, {"beve", "format"}
    if path.startswith("src/formats/json/scanner.cppm"):
        return True, {"scanner", "ondemand", "parser", "reflection"}
    if path.startswith("src/formats/json/ondemand.cppm"):
        return True, {"ondemand"}
    if path.startswith("src/formats/json/lazy_scan.cppm"):
        return True, {"lazy_scan", "ondemand", "scanner"}
    if path.startswith("src/formats/json/stream.cppm"):
        return True, {"stream"}
    if path.startswith("src/formats/json/validate.cppm"):
        return True, {"validate"}
    if path.startswith("src/formats/json/lexer.cppm"):
        return True, {"lexer", "parser", "reflection"}
    if path.startswith("src/formats/json/parser.cppm"):
        return True, {"parser", "reflection"}
    if path.startswith("src/formats/json/float_format"):
        return True, {"serializer", "reflection"}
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
    if path.startswith("src/formats/json/pointer.cppm"):
        return True, {"api"}
    if path.startswith("src/formats/json/dom.cppm"):
        return True, {"dom", "parser", "stream", "validate"}
    if path.startswith("src/formats/json/format.cppm"):
        return True, {"format", "reflection"}
    if path.startswith("src/formats/json/json.cppm"):
        return True, {
            "scanner",
            "ondemand",
            "lazy_scan",
            "stream",
            "validate",
            "parser",
            "serializer",
            "reflection",
            "clean",
            "builder",
            "io",
            "patch",
            "dom",
        }
    test_labels = TEST_LABEL_MAP.get(path)
    if test_labels is not None:
        return True, set(test_labels)
    if path.startswith("tests/conformance/json_corpus/"):
        return True, {"conformance"}
    if path.startswith("tests/"):
        return True, {FULL}
    if path.startswith("examples/"):
        return True, {"examples"}
    if path.startswith("benchmarks/"):
        return True, set()
    if path.startswith("src/"):
        return True, {FULL}
    return False, set()


def labels_for_file(path: str) -> tuple[bool, set[str]]:
    """Return (needs_build, labels) for one changed path."""
    build, labels = _labels_for_file(path)
    if build and FULL not in labels and path.startswith("src/formats/"):
        # Every format-only change also runs the shared engine contract tests.
        labels = set(labels) | set(FORMAT_CONTRACT_SUITES)
    return build, labels


# Labels that opt into the complete suite. Labels are monotonic: they can add
# coverage or plan hints, but never remove coverage selected by changed files.
FULL_LABEL_REASONS = frozenset(
    {
        "needs tests",
        "regression",
        "area: build",
        "type: breaking",
        "type: build",
        "type: revert",
        "type: security",
    }
)

PERFORMANCE_LABELS = frozenset({"perf_dom", "perf_typed", "perf_simd"})
BENCHMARK_HINT_LABELS = frozenset(
    {"area: performance", "type: performance", "needs benchmark"}
)
SPECIAL_LABEL_TESTS = {
    "needs benchmark": PERFORMANCE_LABELS,
    "needs reflectsan": frozenset({"sanitize"}),
}

# area:* labels select the CTest suites that cover the named area. Mapping a
# label to a suite label also requires a build for that suite.
AREA_LABEL_TESTS = {
    "area: json": {
        "builder",
        "clean",
        "dom",
        "io",
        "lazy_scan",
        "ondemand",
        "parser",
        "patch",
        "reflection",
        "scanner",
        "serializer",
        "stream",
        "validate",
    },
    "area: lexer": {"lexer"},
    "area: parser": {"lexer", "parser"},
    "area: serializer": {"serializer"},
    "area: diagnostics": {"api", "lexer", "parser"},
    "area: reflection": {"reflection"},
    "area: api": {"api"},
    "area: performance": PERFORMANCE_LABELS,
    "area: simd": {"simd"},
    "area: unicode": {"lexer", "parser", "scanner"},
    "area: numbers": {"lexer", "ondemand", "parser"},
    "area: tests": {"conformance"},
}

TYPE_LABEL_TESTS = {
    "type: performance": PERFORMANCE_LABELS,
    "type: tests": {"conformance"},
}

CONFORMANCE_HINT_LABELS = frozenset(
    {
        "area: build",
        "area: ci",
        "area: repo",
        "area: tests",
        "area: tooling",
        "codeql",
        "regression",
        "type: build",
        "type: ci",
        "type: breaking",
        "type: tests",
    }
)

COMPILER_ORDER = ("gcc", "clang", "msvc")
PLATFORM_ORDER = ("linux", "macos", "windows")
PRIORITY_ORDER = ("critical", "high", "medium", "low", "backlog")
DEFAULT_MERGE_POLICY = "squash"
MERGE_CONFLICT_POLICY = "conflict"
MERGE_INSTRUCTION_LABEL = "merge when green"
HOLD_MERGE_LABEL = "do not merge"
MERGE_LABELS = {
    "merge: squash": "squash",
    "merge: rebase": "rebase",
    "merge: merge commit": "merge_commit",
}


def load_catalog(path: Path | None = None) -> set[str]:
    target = CATALOG_PATH if path is None else path
    try:
        data = json.loads(target.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return set()
    if not isinstance(data, list):
        return set()
    return {
        entry["name"].strip().lower()
        for entry in data
        if isinstance(entry, dict) and isinstance(entry.get("name"), str)
    }


def parse_label_text(text: str) -> list[str]:
    """Parse labels from a JSON array or newline/comma-separated text."""
    stripped = text.strip()
    if not stripped:
        return []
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
            raw.extend(part for part in line.split(","))
    labels = []
    for item in raw:
        label = " ".join(item.strip().split()).lower()
        if label:
            labels.append(label)
    return sorted(set(labels))


def compute_label_plan(labels: list[str]) -> dict[str, object]:
    """Translate pull request labels into selection and workflow hints."""
    catalog = load_catalog()
    unknown: set[str] = set()
    full_reasons: set[str] = set()
    ctest_labels: set[str] = set()
    run_benchmarks = False
    run_fuzzing = False
    docs_required = False
    tests_required = False
    run_codeql = False
    conformance_hint = False
    compilers = {"gcc", "clang"}
    platforms = {"linux"}
    priorities: list[str] = []
    merge_labels: set[str] = set()
    hold_merge = False
    merge_when_green = False
    notes: set[str] = set()

    for label in labels:
        if catalog and label not in catalog:
            unknown.add(label)
            continue
        if label.startswith(FORMAT_PREFIX):
            if label in FORMAT_LABEL_TESTS:
                ctest_labels |= format_label_tests(label)
            else:
                notes.add("unsupported format label ignored: " + label)
            continue
        if label in FULL_LABEL_REASONS:
            full_reasons.add(label)
        if label in AREA_LABEL_TESTS:
            ctest_labels |= set(AREA_LABEL_TESTS[label])
        if label in TYPE_LABEL_TESTS:
            ctest_labels |= set(TYPE_LABEL_TESTS[label])
        if label in SPECIAL_LABEL_TESTS:
            ctest_labels |= set(SPECIAL_LABEL_TESTS[label])
        if label in BENCHMARK_HINT_LABELS:
            run_benchmarks = True
        if label in CONFORMANCE_HINT_LABELS:
            conformance_hint = True
        if label == "needs benchmark":
            notes.add("needs benchmark: run the Benchmarks workflow manually")
        elif label == "needs reflectsan":
            notes.add(
                "needs reflectsan: run the ReflectSan workflow with the selected sanitize tests"
            )
        elif label == "needs fuzzing":
            run_fuzzing = True
            notes.add(
                "needs fuzzing: pull requests run the Fuzz workflow with an adaptive per-target budget"
            )
        elif label == "needs docs":
            docs_required = True
        elif label == "needs tests":
            tests_required = True
        elif label == "codeql":
            run_codeql = True
        elif label in {"area: tests", "type: tests"}:
            tests_required = True
        elif label == HOLD_MERGE_LABEL:
            hold_merge = True
        elif label == MERGE_INSTRUCTION_LABEL:
            merge_when_green = True
        elif label in MERGE_LABELS:
            merge_labels.add(label)
        elif label.startswith("priority: "):
            priority = label[len("priority: ") :]
            if priority in PRIORITY_ORDER:
                priorities.append(priority)
        elif label.startswith("compiler: "):
            compiler = label[len("compiler: ") :]
            if compiler in COMPILER_ORDER:
                compilers.add(compiler)
        elif label.startswith("platform: "):
            platform = label[len("platform: ") :]
            if platform in PLATFORM_ORDER:
                platforms.add(platform)

    if unknown:
        notes.add("unknown labels ignored: " + ", ".join(sorted(unknown)))

    if priorities:
        selected_priority = min(priorities, key=PRIORITY_ORDER.index)
        if len(set(priorities)) > 1:
            notes.add(
                "priority conflict: "
                + ", ".join(sorted(set(priorities)))
                + f" (selected {selected_priority})"
            )
    else:
        selected_priority = ""

    if len(merge_labels) > 1:
        merge_policy = MERGE_CONFLICT_POLICY
        notes.add(
            "merge label conflict: "
            + ", ".join(sorted(merge_labels))
            + f" (selected {MERGE_CONFLICT_POLICY})"
        )
    elif merge_labels:
        merge_policy = MERGE_LABELS[next(iter(merge_labels))]
    else:
        merge_policy = DEFAULT_MERGE_POLICY

    if hold_merge and merge_when_green:
        notes.add("do not merge overrides merge when green")

    if "msvc" in compilers:
        notes.add("compiler: msvc has no configured CI runner")
    for platform in ("macos", "windows"):
        if platform in platforms:
            notes.add(f"platform: {platform} has no configured CI runner")

    return {
        "full_reasons": full_reasons,
        "ctest_labels": ctest_labels,
        "run_benchmarks": run_benchmarks,
        "run_fuzzing": run_fuzzing,
        "docs_required": docs_required,
        "tests_required": tests_required,
        "run_codeql": run_codeql,
        "conformance_hint": conformance_hint,
        "compilers": [item for item in COMPILER_ORDER if item in compilers],
        "platforms": [item for item in PLATFORM_ORDER if item in platforms],
        "priority": selected_priority,
        "merge_policy": merge_policy,
        "hold_merge": hold_merge,
        "merge_when_green": merge_when_green and not hold_merge,
        "notes": sorted(notes),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("changed_file", nargs="?")
    parser.add_argument(
        "--labels",
        action="append",
        default=[],
        help="Label list as JSON array or newline/comma-separated text; repeatable.",
    )
    parser.add_argument(
        "--labels-file",
        help="File containing a JSON array or newline/comma-separated labels.",
    )
    args = parser.parse_args()

    try:
        collected: list[str] = []
        if args.labels_file:
            collected.extend(
                parse_label_text(Path(args.labels_file).read_text(encoding="utf-8"))
            )
        for item in args.labels:
            collected.extend(parse_label_text(item))
        if not args.labels_file and not args.labels:
            env_labels = os.environ.get("PR_LABELS") or os.environ.get("CI_PR_LABELS") or ""
            if env_labels:
                collected.extend(parse_label_text(env_labels))
    except (OSError, ValueError) as problem:
        print(f"select_tests: {problem}", file=sys.stderr)
        return 2
    labels = sorted(set(collected))
    plan = compute_label_plan(labels)

    changed = read_changed(args.changed_file)
    output: dict[str, str] = {
        "run_benchmarks": "true" if plan["run_benchmarks"] else "false",
        "run_fuzzing": "true" if plan["run_fuzzing"] else "false",
        "docs_required": "true" if plan["docs_required"] else "false",
        "tests_required": "true" if plan["tests_required"] else "false",
        "run_codeql": "true" if plan["run_codeql"] else "false",
        "conformance_hint": "true" if plan["conformance_hint"] else "false",
        "compilers": ",".join(plan["compilers"]),
        "platforms": ",".join(plan["platforms"]),
        "priority": plan["priority"],
        "merge_policy": plan["merge_policy"],
        "hold_merge": "true" if plan["hold_merge"] else "false",
        "merge_when_green": "true" if plan["merge_when_green"] else "false",
        "label_notes": "; ".join(plan["notes"]),
    }

    def finish(label_text: str, run_build: bool, summary: str) -> int:
        selection = "full" if label_text == FULL else "targeted"
        scope = changed_scope(changed)
        budget_plan = compute_budgets(scope, selection, run_build, plan)
        budgets = budget_plan["budgets"]
        job_timeouts = budget_plan["job_timeout_minutes"]
        budget_bits = " ".join(
            f"{kind}={budgets[kind]}m" for kind in BUDGET_KINDS
        )
        summary = (
            f"{summary}; budgets: {budget_bits} "
            f"(scope={scope}, selection={selection}, row={budget_plan['row']})"
        )
        budget_output = {
            "scope": scope,
            "selection": selection,
            "budget_row": budget_plan["row"],
            "budgets": json.dumps(budgets, separators=(",", ":")),
            "budget_reasons": "; ".join(budget_plan["budget_reasons"]),
            "job_timeout_minutes": json.dumps(
                job_timeouts, separators=(",", ":")
            ),
        }
        for kind in BUDGET_KINDS:
            budget_output[f"budget_{kind}"] = str(budgets[kind])
        for job, minutes in job_timeouts.items():
            budget_output[f"job_timeout_{job}"] = str(minutes)
        print(f"labels={label_text}")
        print(f"run_build={'true' if run_build else 'false'}")
        print(f"summary={summary}")
        for key, value in output.items():
            print(f"{key}={value}")
        for key, value in budget_output.items():
            print(f"{key}={value}")
        return 0

    if not changed or FULL in changed:
        if not changed:
            summary = "full suite (all changed paths)"
        elif FULL in changed:
            summary = "full suite (explicit full marker)"
        else:
            summary = f"full suite ({len(changed)} changed files)"
        if plan["full_reasons"]:
            summary += "; label triggers: " + ", ".join(sorted(plan["full_reasons"]))
        return finish(FULL, True, summary)

    needs_build = False
    selected: set[str] = set()
    full = False

    for path in changed:
        build, file_labels = labels_for_file(path)
        needs_build = needs_build or build
        if FULL in file_labels:
            full = True
            break
        selected |= file_labels

    if full:
        summary = f"full suite ({len(changed)} changed files)"
        if plan["full_reasons"]:
            summary += "; label triggers: " + ", ".join(sorted(plan["full_reasons"]))
        return finish(FULL, True, summary)

    if plan["full_reasons"]:
        summary = "full suite (labels: " + ", ".join(sorted(plan["full_reasons"])) + ")"
        return finish(FULL, True, summary)

    if plan["ctest_labels"]:
        needs_build = True
        selected |= set(plan["ctest_labels"])

    if needs_build:
        # The lightweight style and architecture checks run for every build.
        selected |= {"style", "architecture"}
        expanded: set[str] = set()
        for label in selected:
            expanded |= dependencies(label)
        label_text = "|".join(sorted(expanded)) if expanded else "style|architecture"
        summary = f"selected labels: {label_text} ({len(changed)} changed files)"
        if plan["ctest_labels"]:
            summary += "; label selections: " + ", ".join(sorted(plan["ctest_labels"]))
        return finish(label_text, True, summary)

    return finish("", False, f"style and architecture check only ({len(changed)} doc files)")


if __name__ == "__main__":
    raise SystemExit(main())
