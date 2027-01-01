#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/conformance_check.py rules."""

from __future__ import annotations

import importlib.util
import json
import os
import re
import shutil
import subprocess
import tempfile
import textwrap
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

    def expect_ok(label: str, mutate) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            copy_repository(root)
            mutate(root)
            errors = conformance_check.collect_errors(root)
            check(not errors, f"{label}: expected no errors, got {errors!r}")

    errors = conformance_check.collect_errors(ROOT)
    check(not errors, f"repository conformance check must pass: {errors!r}")

    expect_error(
        "release policy cron drift",
        lambda root: (root / ".github" / "workflows" / "canary-release.yml").write_text(
            (root / ".github" / "workflows" / "canary-release.yml")
            .read_text(encoding="utf-8")
            .replace('cron: "0 * * * *"', 'cron: "15 * * * *"'),
            encoding="utf-8",
        ),
        "does not match release policy schedule_utc minute",
    )
    expect_error(
        "release policy cron not hourly",
        lambda root: (root / ".github" / "workflows" / "canary-release.yml").write_text(
            (root / ".github" / "workflows" / "canary-release.yml")
            .read_text(encoding="utf-8")
            .replace('cron: "0 * * * *"', 'cron: "0 22 * * *"'),
            encoding="utf-8",
        ),
        "hourly tick at the schedule minute",
    )
    expect_ok(
        "release policy non-zero schedule minute",
        lambda root: (
            (root / ".github" / "release-policy.json").write_text(
                (root / ".github" / "release-policy.json")
                .read_text(encoding="utf-8")
                .replace('"schedule_utc": "22:00"', '"schedule_utc": "22:30"'),
                encoding="utf-8",
            ),
            (root / ".github" / "workflows" / "canary-release.yml").write_text(
                (root / ".github" / "workflows" / "canary-release.yml")
                .read_text(encoding="utf-8")
                .replace('cron: "0 * * * *"', 'cron: "30 * * * *"'),
                encoding="utf-8",
            ),
        ),
    )
    expect_error(
        "release policy interval invalid",
        lambda root: (root / ".github" / "release-policy.json").write_text(
            (root / ".github" / "release-policy.json")
            .read_text(encoding="utf-8")
            .replace('"interval_hours": 24', '"interval_hours": 0'),
            encoding="utf-8",
        ),
        "interval_hours must be a positive integer",
    )

    expect_error(
        "automerge workflow missing",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").unlink(),
        "missing .github/workflows/automerge.yml",
    )
    expect_error(
        "automerge workflow pull request target",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace("on:\n  workflow_run:", "on:\n  pull_request_target:\n  workflow_run:"),
            encoding="utf-8",
        ),
        "must not run on pull_request or pull_request_target",
    )
    expect_error(
        "automerge workflow schedule drift",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace('cron: "*/15 * * * *"', 'cron: "*/10 * * * *"'),
            encoding="utf-8",
        ),
        "automerge.yml schedule must match manifest schedule_minutes",
    )
    def mutate_automerge_workflow_name(root) -> None:
        path = root / ".github" / "ci_manifest.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["automerge"]["workflow"] = "other.yml"
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    expect_error(
        "automerge manifest workflow drift",
        mutate_automerge_workflow_name,
        "automerge manifest workflow must be automerge.yml",
    )
    expect_error(
        "automerge workflow serialization disabled",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace("cancel-in-progress: false", "cancel-in-progress: true"),
            encoding="utf-8",
        ),
        "automerge.yml missing required item: cancel-in-progress: false",
    )
    expect_error(
        "automerge workflow persistent credentials",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace("persist-credentials: false", "persist-credentials: true"),
            encoding="utf-8",
        ),
        "automerge.yml missing required item: persist-credentials: false",
    )
    expect_error(
        "automerge workflow update token missing",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace(
                "          AUTOMERGE_UPDATE_TOKEN: ${{ secrets.AUTOMERGE_UPDATE_TOKEN }}\n",
                "",
            ),
            encoding="utf-8",
        ),
        "automerge.yml missing required item: AUTOMERGE_UPDATE_TOKEN",
    )
    expect_error(
        "automerge workflow primary token drifted",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace(
                "          GITHUB_TOKEN: ${{ github.token }}\n",
                "          GITHUB_TOKEN: ${{ secrets.AUTOMERGE_UPDATE_TOKEN }}\n",
            ),
            encoding="utf-8",
        ),
        "automerge.yml missing required item: GITHUB_TOKEN: ${{ github.token }}",
    )
    def mutate_automerge_update_token_env(root) -> None:
        path = root / ".github" / "ci_manifest.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["automerge"]["update_token_env"] = "OTHER_UPDATE_TOKEN"
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    expect_error(
        "automerge update token env drift",
        mutate_automerge_update_token_env,
        "automerge manifest update_token_env must be AUTOMERGE_UPDATE_TOKEN",
    )
    def mutate_automerge_update_token_env_missing(root) -> None:
        path = root / ".github" / "ci_manifest.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["automerge"].pop("update_token_env")
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    expect_error(
        "automerge update token env missing",
        mutate_automerge_update_token_env_missing,
        "automerge missing keys: update_token_env",
    )
    expect_error(
        "automerge workflow admin action",
        lambda root: (root / ".github" / "workflows" / "automerge.yml").write_text(
            (root / ".github" / "workflows" / "automerge.yml")
            .read_text(encoding="utf-8")
            .replace(
                "python3 scripts/ci/automerge.py",
                "python3 scripts/ci/automerge.py --admin",
            ),
            encoding="utf-8",
        ),
        "must not request force or admin actions",
    )
    def mutate_automerge_instruction(root) -> None:
        path = root / ".github" / "ci_manifest.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["labels"]["merge_instruction"] = "merge now"
        data["automerge"]["required_label"] = "merge now"
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    expect_error(
        "automerge selector parity drift",
        mutate_automerge_instruction,
        "ci manifest selector parity drift: required_label",
    )
    expect_error(
        "automerge self-test missing from CI",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("python3 scripts/ci/test_automerge.py", "echo skipped"),
            encoding="utf-8",
        ),
        "ci.yml missing required self-test: scripts/ci/test_automerge.py",
    )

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
        "fuzzer coverage instruments shared library",
        lambda root: (root / "tests" / "fuzz" / "CMakeLists.txt").write_text(
            (root / "tests" / "fuzz" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "target_compile_options(reflect_fuzz PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})",
                "target_compile_options(reflect PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})",
            ),
            encoding="utf-8",
        ),
        "must not instrument the shared reflect target",
    )
    expect_error(
        "fuzz compile options miss address undefined",
        lambda root: (root / "tests" / "fuzz" / "CMakeLists.txt").write_text(
            (root / "tests" / "fuzz" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "-fsanitize=fuzzer-no-link,address,undefined",
                "-fsanitize=fuzzer-no-link",
            ),
            encoding="utf-8",
        ),
        "fuzz compile options must include -fsanitize=fuzzer-no-link,address,undefined",
    )
    expect_error(
        "fuzz workflow injects sanitizers globally",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                '-DCMAKE_CXX_FLAGS="-fno-omit-frame-pointer -O1 -g"',
                '-DCMAKE_CXX_FLAGS="-fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer -O1 -g"',
            ),
            encoding="utf-8",
        ),
        "fuzz workflow must not inject sanitizer flags through CMAKE_CXX_FLAGS",
    )
    expect_error(
        "warning flags exposed publicly",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            + "\ntarget_compile_options(reflect PUBLIC -Wall)\n",
            encoding="utf-8",
        ),
        "CMakeLists.txt must not expose warning flags through PUBLIC or INTERFACE compile options",
    )
    expect_error(
        "missing warning helper application",
        lambda root: (root / "tests" / "CMakeLists.txt").write_text(
            (root / "tests" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "reflect_enable_project_warnings(reflect_tests)",
                "",
            ),
            encoding="utf-8",
        ),
        "tests/CMakeLists.txt must apply reflect_enable_project_warnings",
    )
    expect_error(
        "reflectsan runtime module scanning enabled",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "CXX_SCAN_FOR_MODULES OFF",
                "CXX_SCAN_FOR_MODULES ON",
            ),
            encoding="utf-8",
        ),
        "reflectsan_rt must set target property: CXX_SCAN_FOR_MODULES OFF",
    )
    expect_error(
        "reflectsan runtime standard not fixed",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "CXX_STANDARD 17",
                "CXX_STANDARD 26",
            ),
            encoding="utf-8",
        ),
        "reflectsan_rt must set target property: CXX_STANDARD 17",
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
        "missing skip-changelog label",
        lambda root: (root / ".github" / "labels.json").write_text(
            (root / ".github" / "labels.json")
            .read_text(encoding="utf-8")
            .replace(
                '"name": "skip-changelog"',
                '"name": "skip-changelog-removed"',
            ),
            encoding="utf-8",
        ),
        "missing required label: skip-changelog",
    )
    expect_error(
        "duplicate catalog label",
        lambda root: (root / ".github" / "labels.json").write_text(
            (root / ".github" / "labels.json")
            .read_text(encoding="utf-8")
            .replace('"name": "todo"', '"name": "priority: low"', 1),
            encoding="utf-8",
        ),
        "duplicate label: priority: low",
    )
    expect_error(
        "invalid catalog label color",
        lambda root: (root / ".github" / "labels.json").write_text(
            (root / ".github" / "labels.json")
            .read_text(encoding="utf-8")
            .replace('"color": "ededed"', '"color": "zzz"', 1),
            encoding="utf-8",
        ),
        "has invalid color",
    )
    expect_error(
        "CONTRIBUTING documents missing catalog label",
        lambda root: (root / "CONTRIBUTING.md").write_text(
            (root / "CONTRIBUTING.md")
            .read_text(encoding="utf-8")
            .replace(
                "| `area: simd`, `area: lexer`, `area: serializer`, `area: diagnostics` | Component areas. |",
                "| `area: simd`, `area: scanner` | Component areas. |",
            ),
            encoding="utf-8",
        ),
        "CONTRIBUTING.md documents label missing from catalog: area: scanner",
    )
    expect_error(
        "workflow references missing catalog label",
        lambda root: (root / ".github" / "workflows" / "codeql.yml").write_text(
            (root / ".github" / "workflows" / "codeql.yml")
            .read_text(encoding="utf-8")
            .replace("'codeql'", "'missing-workflow-label'"),
            encoding="utf-8",
        ),
        "workflow codeql.yml references label missing from catalog: "
        "missing-workflow-label",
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
        "gate cancellation suppression",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("if: always()", "if: always() && !cancelled()"),
            encoding="utf-8",
        ),
        "ci.yml must not suppress the gate after cancellation",
    )
    expect_error(
        "gate missing always",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("if: always()", "if: success()"),
            encoding="utf-8",
        ),
        "ci.yml gate job must use if: always()",
    )
    expect_error(
        "gate script missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("scripts/ci/ci_gate.py", "scripts/ci/old_gate.sh"),
            encoding="utf-8",
        ),
        "missing required coverage item: scripts/ci/ci_gate.py",
    )
    expect_error(
        "gate self-test missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("python3 scripts/ci/test_ci_gate.py", "echo skipped"),
            encoding="utf-8",
        ),
        "ci.yml missing required self-test: scripts/ci/test_ci_gate.py",
    )
    expect_error(
        "continue on error forbidden",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
            + "      continue-on-error: true\n",
            encoding="utf-8",
        ),
        "ci.yml must not use continue-on-error",
    )
    expect_error(
        "cancel in progress forbidden",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("cancel-in-progress: false", "cancel-in-progress: true"),
            encoding="utf-8",
        ),
        "ci.yml must not cancel required runs",
    )
    expect_error(
        "disallowed workflow runner label",
        lambda root: (root / ".github" / "workflows" / "benchmarks.yml").write_text(
            (root / ".github" / "workflows" / "benchmarks.yml")
            .read_text(encoding="utf-8")
            .replace("runs-on: ubuntu-24.04", "runs-on: macos-latest", 1),
            encoding="utf-8",
        ),
        "disallowed runner label 'macos-latest'",
    )
    expect_error(
        "workflow runner self-test missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "python3 scripts/ci/test_workflow_runners.py",
                "echo skipped",
            ),
            encoding="utf-8",
        ),
        "ci.yml missing required self-test: scripts/ci/test_workflow_runners.py",
    )

    def mutate_manifest(root, mutate) -> None:
        path = root / ".github" / "ci_manifest.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        mutate(data)
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    def mutate_labels(root, mutate) -> None:
        path = root / ".github" / "labels.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        mutate(data)
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")

    expect_error(
        "manifest job name drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["jobs"]["always"][0].__setitem__("name", "Select old tests"),
        ),
        "ci.yml missing manifest job name: Select old tests",
    )
    expect_error(
        "manifest path missing",
        lambda root: mutate_manifest(
            root,
            lambda data: data["paths"].append(
                {
                    "exact": "missing/file.txt",
                    "build": False,
                    "suites": [],
                    "scope": "docs-only",
                }
            ),
        ),
        "ci manifest path does not exist: missing/file.txt",
    )
    expect_error(
        "manifest budget model drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["budgets"]["floors"].__setitem__("normal", 4),
        ),
        "ci manifest budget model drift: floors",
    )
    expect_error(
        "manifest flat budget output missing",
        lambda root: mutate_manifest(
            root,
            lambda data: data["budgets"]["outputs"].remove("budget_normal"),
        ),
        "ci manifest budgets.outputs missing flat output: budget_normal",
    )
    expect_error(
        "manifest budget output missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "budget_normal: ${{ steps.select.outputs.budget_normal }}",
                "budget_normal: old",
            ),
            encoding="utf-8",
        ),
        "ci.yml missing select output: budget_normal",
    )
    expect_error(
        "gate budget env missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "EXECUTED_BUDGETS: ${{ needs.plan.outputs.budgets }}",
                "EXECUTED_BUDGETS: old",
            ),
            encoding="utf-8",
        ),
        "ci.yml missing plan output: budgets",
    )
    expect_error(
        "adaptive timeout wiring missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_sanitize) }}",
                "timeout-minutes: 40",
            ),
            encoding="utf-8",
        ),
        "ci.yml missing adaptive timeout wiring: fromJSON(needs.plan.outputs.job_timeout_sanitize)",
    )
    expect_error(
        "ci fuzz guidance fixed budget",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("adaptive per-target budget", "fixed per-target budget"),
            encoding="utf-8",
        ),
        "ci.yml fuzz guidance must describe the adaptive per-target budget",
    )
    expect_error(
        "pr guard exemption missing",
        lambda root: (root / ".github" / "workflows" / "pr-guard.yml").write_text(
            (root / ".github" / "workflows" / "pr-guard.yml")
            .read_text(encoding="utf-8")
            .replace(
                "Dependabot pull requests are exempt",
                "Dependabot pull requests follow the same policy",
            ),
            encoding="utf-8",
        ),
        "pr-guard.yml comment must mention the Dependabot pull request exemption",
    )
    expect_error(
        "manifest self-test missing",
        lambda root: mutate_manifest(
            root,
            lambda data: data["tool_self_tests"].append(
                {
                    "path": "scripts/ci/test_missing.py",
                    "workflow": "ci.yml",
                    "job": "plan",
                }
            ),
        ),
        "ci manifest self-test missing: scripts/ci/test_missing.py",
    )
    expect_error(
        "manifest label drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["labels"]["area_suites"].__setitem__(
                "area: missing", ["parser"]
            ),
        ),
        "ci manifest label missing from catalog: area: missing",
    )
    expect_error(
        "manifest app id drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["gate"].__setitem__("app_id", 123),
        ),
        "ci manifest gate.app_id must be 15368",
    )
    expect_error(
        "manifest suite drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["labels"]["area_suites"]["area: parser"].append(
                "missing_suite"
            ),
        ),
        "ci manifest suite has no CTest label: missing_suite",
    )
    expect_error(
        "format label missing from catalog",
        lambda root: mutate_labels(
            root,
            lambda data: data.remove(
                next(entry for entry in data if entry["name"] == "format: json")
            ),
        ),
        "labels.json missing format-scoped label: format: json",
    )
    expect_error(
        "unsupported format label in catalog",
        lambda root: mutate_labels(
            root,
            lambda data: data.append(
                {
                    "name": "format: yaml",
                    "color": "ededed",
                    "description": "Unsupported format label for tests.",
                }
            ),
        ),
        "format label has no selector mapping: format: yaml",
    )
    expect_error(
        "format label missing from manifest",
        lambda root: mutate_manifest(
            root,
            lambda data: data["labels"]["format_suites"].pop("format: test-frontend"),
        ),
        "ci manifest format_suites drift from selector FORMAT_LABEL_TESTS",
    )
    expect_error(
        "engine contract suites drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["labels"].__setitem__(
                "engine_contract_suites", ["engine"]
            ),
        ),
        "ci manifest engine_contract_suites drift from selector",
    )
    expect_error(
        "engine contract path misses format suites",
        lambda root: mutate_manifest(
            root,
            lambda data: next(
                rule
                for rule in data["paths"]
                if rule.get("exact") == "src/engine/format.cppm"
            ).__setitem__("suites", ["format", "reflection"]),
        ),
        "engine contract path src/engine/format.cppm missing format suites",
    )
    expect_error(
        "format path misses engine contract suites",
        lambda root: mutate_manifest(
            root,
            lambda data: next(
                rule
                for rule in data["paths"]
                if rule.get("exact") == "src/formats/json/parser.cppm"
            )["suites"].remove("format"),
        ),
        "format path src/formats/json/parser.cppm missing engine contract suites: format",
    )
    expect_error(
        "format suite shared across labels",
        lambda root: mutate_manifest(
            root,
            lambda data: data["labels"]["format_suites"].__setitem__(
                "format: test-frontend", ["parser"]
            ),
        ),
        "format suite parser shared by format: json and format: test-frontend",
    )
    expect_error(
        "production format directory without label",
        lambda root: (root / "src" / "formats" / "ini").mkdir(),
        "production format directory has no catalog label: format: ini",
    )
    expect_error(
        "format label policy missing from contributing",
        lambda root: (root / "CONTRIBUTING.md").write_text(
            (root / "CONTRIBUTING.md")
            .read_text(encoding="utf-8")
            .replace("format: json", "format: unknown"),
            encoding="utf-8",
        ),
        "CONTRIBUTING.md missing format label policy: format: json",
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

    expect_error(
        "fuzz adaptive timeout wiring",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_fuzz || 80) }}",
                "timeout-minutes: 90",
            ),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring missing: fromJSON(needs.plan.outputs.job_timeout_fuzz",
    )
    expect_error(
        "fuzz budget validator missing",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace("scripts/ci/workflow_budget.py", "echo skip"),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring missing: scripts/ci/workflow_budget.py",
    )
    expect_error(
        "fuzz budget output missing",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace("steps.validate.outputs.budget_fuzz", "old"),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring missing: steps.validate.outputs.budget_fuzz",
    )
    expect_error(
        "stress adaptive timeout wiring",
        lambda root: (root / ".github" / "workflows" / "stress.yml").write_text(
            (root / ".github" / "workflows" / "stress.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_stress || 80) }}",
                "timeout-minutes: 90",
            ),
            encoding="utf-8",
        ),
        "stress.yml workflow budget wiring missing: fromJSON(needs.plan.outputs.job_timeout_stress",
    )
    expect_error(
        "fuzz newline framing seed escaping",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "b'{\"a\":1}\\n{\"b\":2}\\n',",
                "b'{\"a\":1}\\\\n{\"b\":2}\\\\n',",
            ),
            encoding="utf-8",
        ),
        "fuzz workflow missing newline framing seed",
    )
    expect_error(
        "fuzz record separator seed escaping",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "b'\\x1e{\"a\":1}\\x1e[2,3]',",
                "b'\\\\x1e{\"a\":1}\\\\x1e[2,3]',",
            ),
            encoding="utf-8",
        ),
        "fuzz workflow missing record-separator seed",
    )
    expect_error(
        "reflectsan newline framing seed escaping",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                "b'{\"a\":1}\\n{\"b\":2}\\n',",
                "b'{\"a\":1}\\\\n{\"b\":2}\\\\n',",
            ),
            encoding="utf-8",
        ),
        "reflectsan workflow missing newline framing seed",
    )
    expect_error(
        "reflectsan record separator seed escaping",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                "b'\\x1e{\"a\":1}\\x1e[2,3]',",
                "b'\\\\x1e{\"a\":1}\\\\x1e[2,3]',",
            ),
            encoding="utf-8",
        ),
        "reflectsan workflow missing record-separator seed",
    )
    expect_error(
        "stress dispatch only",
        lambda root: (root / ".github" / "workflows" / "stress.yml").write_text(
            (root / ".github" / "workflows" / "stress.yml").read_text(encoding="utf-8")
            + "\npull_request:\n",
            encoding="utf-8",
        ),
        "stress workflow must remain dispatch-only",
    )
    expect_error(
        "manifest workflow contract drift",
        lambda root: mutate_manifest(
            root,
            lambda data: data["budgets"]["workflows"]["stress"].__setitem__(
                "manual_max_minutes", 30
            ),
        ),
        "manual_max_minutes must be >=",
    )

    def guard_benchmark_helper(root: Path, marker: str) -> None:
        path = root / "benchmarks" / "bench_against_libs.cpp"
        text = path.read_text(encoding="utf-8")
        start = text.index(marker)
        end = text.index("\n}\n", start) + len("\n}\n")
        path.write_text(
            text[:start]
            + "#ifdef REFLECT_BENCH_EXT_LIBS\n"
            + text[start:end]
            + "#endif\n"
            + text[end:],
            encoding="utf-8",
        )

    expect_error(
        "benchmark semantic hash helper guarded",
        lambda root: guard_benchmark_helper(
            root, "std::optional<std::uint64_t> semantic_hash_json("
        ),
        "must define semantic_hash_json outside REFLECT_BENCH_EXT_LIBS",
    )
    expect_error(
        "benchmark ndjson helper guarded",
        lambda root: guard_benchmark_helper(root, "bool for_each_ndjson_line("),
        "must define for_each_ndjson_line outside REFLECT_BENCH_EXT_LIBS",
    )
    expect_error(
        "ci job timeout ceiling wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_sanitize) }}",
                "timeout-minutes: 90",
            ),
            encoding="utf-8",
        ),
        "ci.yml job sanitize timeout ceiling mismatch: "
        "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_sanitize) }}",
    )
    expect_error(
        "sanitize step timeout ceiling wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_sanitize) }}",
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_reflectsan) }}",
            ),
            encoding="utf-8",
        ),
        "ci.yml job sanitize timeout ceiling mismatch: "
        "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_sanitize) }}",
    )
    expect_error(
        "reflectsan step budget wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
                "REFLECTSAN_BUDGET_MINUTES: 5",
            ),
            encoding="utf-8",
        ),
        "ci.yml sanitize job ReflectSan wiring missing: "
        "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
    )
    expect_error(
        "reflectsan step test command wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                'ctest --test-dir build/reflectsan -L "^(${labels}|sanitize)$" --output-on-failure',
                "ctest --test-dir build/reflectsan --output-on-failure",
            ),
            encoding="utf-8",
        ),
        "ci.yml sanitize job ReflectSan wiring missing: "
        'ctest --test-dir build/reflectsan -L "^(${labels}|sanitize)$" --output-on-failure',
    )
    expect_error(
        "ci job step budget wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "ASAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_asan }}",
                "ASAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_normal }}",
            ),
            encoding="utf-8",
        ),
        "ci.yml job sanitize step budget wiring mismatch",
    )
    expect_error(
        "ci job step timeout expression",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
                "timeout --signal=TERM --kill-after=10 3600",
            ),
            encoding="utf-8",
        ),
        "ci.yml job test step timeout wiring missing: "
        'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
    )
    expect_error(
        "fuzz timeout fallback wiring",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace("job_timeout_fuzz || 80", "job_timeout_fuzz || 90"),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring target job timeout ceiling mismatch: "
        "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_fuzz || 80) }}",
    )
    expect_error(
        "fuzz step budget env wiring",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "BUDGET_MINUTES: ${{ needs.plan.outputs.budget_fuzz }}",
                "BUDGET_MINUTES: 60",
            ),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring step budget wiring mismatch",
    )
    expect_error(
        "fuzz hang guard wiring",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "hang_guard_seconds=$((budget_seconds + 60))",
                "hang_guard_seconds=$((budget_seconds + 30))",
            ),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring fuzz step timeout wiring missing: "
        "hang_guard_seconds=$((budget_seconds + 60))",
    )
    expect_error(
        "stress kill-after timeout wiring",
        lambda root: (root / ".github" / "workflows" / "stress.yml").write_text(
            (root / ".github" / "workflows" / "stress.yml")
            .read_text(encoding="utf-8")
            .replace(
                'if [[ "${status}" -eq 124 || "${status}" -eq 137 ]]; then',
                'if [[ "${status}" -eq 124 ]]; then',
            ),
            encoding="utf-8",
        ),
        "stress workflow must handle timeout exit code 137",
    )
    expect_error(
        "stress deadline wiring",
        lambda root: (root / ".github" / "workflows" / "stress.yml").write_text(
            (root / ".github" / "workflows" / "stress.yml")
            .read_text(encoding="utf-8")
            .replace(
                "elapsed_seconds < budget_seconds",
                "elapsed_seconds <= budget_seconds",
            ),
            encoding="utf-8",
        ),
        "stress.yml workflow budget wiring stress step timeout wiring missing: "
        "elapsed_seconds < budget_seconds",
    )
    expect_error(
        "fuzz manual maximum wiring",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace("maximum 120", "max 120"),
            encoding="utf-8",
        ),
        "fuzz.yml workflow budget wiring missing manual maximum: maximum 120",
    )

    expect_error(
        "reflectsan job budget wiring",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
            + "\n  reflectsan:\n    runs-on: ubuntu-24.04\n",
            encoding="utf-8",
        ),
        "ci.yml reflectsan job missing budget wiring: needs.plan.outputs.budget_reflectsan",
    )
    expect_error(
        "avx2 module option missing",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace("REFLECT_ENABLE_AVX2_MODULES", "REFLECT_DISABLED_AVX2_MODULES"),
            encoding="utf-8",
        ),
        "CMakeLists.txt missing REFLECT_ENABLE_AVX2_MODULES option",
    )
    expect_error(
        "avx2 module flag missing",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "target_compile_options(reflect PUBLIC -mavx2)",
                "target_compile_options(reflect PUBLIC -msse4.2)",
            ),
            encoding="utf-8",
        ),
        "CMakeLists.txt REFLECT_ENABLE_AVX2_MODULES block missing "
        "target_compile_options(reflect PUBLIC -mavx2)",
    )
    expect_error(
        "avx2 ci build flag missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("-DREFLECT_ENABLE_AVX2_MODULES=ON", "-DREFLECT_ENABLE_AVX2_MODULES=OFF"),
            encoding="utf-8",
        ),
        "ci.yml missing AVX2 module fast-path build flag: -DREFLECT_ENABLE_AVX2_MODULES=ON",
    )
    expect_error(
        "avx2 ci step missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("Build and test AVX2 fast paths", "Build scanner and parser"),
            encoding="utf-8",
        ),
        "ci.yml missing AVX2 fast-path build step: "
        "Build and test AVX2 fast paths",
    )
    expect_error(
        "avx2 ci step condition missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace("if: matrix.preset == 'gcc-debug'", "if: matrix.preset == 'clang-debug'"),
            encoding="utf-8",
        ),
        "ci.yml AVX2 fast-path step must run in the GCC Debug job",
    )
    expect_error(
        "avx2 ci test suites missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                'ctest --test-dir build/gcc-avx2 -L "^(scanner|parser)$" --output-on-failure',
                "ctest --test-dir build/gcc-avx2 --output-on-failure",
            ),
            encoding="utf-8",
        ),
        "ci.yml AVX2 fast-path step must run scanner and parser test suites",
    )
    expect_error(
        "reflectsan workflow timeout ceiling wiring",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_reflectsan) }}",
                "timeout-minutes: 90",
            ),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: "
        "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_reflectsan) }}",
    )
    expect_error(
        "reflectsan workflow step budget env",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
                "REFLECTSAN_BUDGET_MINUTES: 60",
            ),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: "
        "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
    )
    expect_error(
        "reflectsan workflow step timeout expression",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
                "timeout --signal=TERM --kill-after=10 3600",
            ),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: "
        'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
    )
    expect_error(
        "reflectsan workflow fuzzer mode",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace("-DREFLECT_BUILD_FUZZERS=ON", "-DREFLECT_BUILD_FUZZERS=OFF"),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: REFLECT_BUILD_FUZZERS=ON",
    )
    expect_error(
        "reflectsan workflow artifact upload",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace("actions/upload-artifact@v7", "actions/upload-artifact@v0"),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: actions/upload-artifact@v7",
    )
    expect_error(
        "reflectsan fuzz smoke unbounded runs",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace("-runs=1", "-runs=unbounded"),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: -runs=1",
    )
    expect_error(
        "reflectsan fuzz smoke unbounded time",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                '-max_total_time="${seed_timeout_seconds}"',
                "-max_total_time=0",
            ),
            encoding="utf-8",
        ),
        "reflectsan.yml target job missing required item: "
        '-max_total_time="${seed_timeout_seconds}"',
    )
    expect_error(
        "fuzz unrelated label trigger",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "github.event.label.name == 'needs fuzzing'",
                "true",
                1,
            ),
            encoding="utf-8",
        ),
        "fuzz.yml job plan trigger safety missing: "
        "github.event.label.name == 'needs fuzzing'",
    )
    expect_error(
        "fuzz unrelated label concurrency",
        lambda root: (root / ".github" / "workflows" / "fuzz.yml").write_text(
            (root / ".github" / "workflows" / "fuzz.yml")
            .read_text(encoding="utf-8")
            .replace(
                "github.event.action == 'labeled' && "
                "github.event.label.name != 'needs fuzzing' && github.run_id "
                "|| 'active'",
                "active",
            ),
            encoding="utf-8",
        ),
        "fuzz.yml concurrency must isolate unrelated labeled events",
    )
    expect_error(
        "reflectsan unrelated label trigger",
        lambda root: (root / ".github" / "workflows" / "reflectsan.yml").write_text(
            (root / ".github" / "workflows" / "reflectsan.yml")
            .read_text(encoding="utf-8")
            .replace(
                "github.event.label.name == 'needs reflectsan'",
                "true",
                1,
            ),
            encoding="utf-8",
        ),
        "reflectsan.yml job plan trigger safety missing: "
        "github.event.label.name == 'needs reflectsan'",
    )
    expect_error(
        "codeql unrelated label trigger",
        lambda root: (root / ".github" / "workflows" / "codeql.yml").write_text(
            (root / ".github" / "workflows" / "codeql.yml")
            .read_text(encoding="utf-8")
            .replace(
                "github.event.label.name == 'codeql'",
                "true",
            ),
            encoding="utf-8",
        ),
        "codeql.yml job analyze trigger safety missing: "
        "github.event.label.name == 'codeql'",
    )
    expect_error(
        "codeql event concurrency separation",
        lambda root: (root / ".github" / "workflows" / "codeql.yml").write_text(
            (root / ".github" / "workflows" / "codeql.yml")
            .read_text(encoding="utf-8")
            .replace(
                "${{ github.event_name }}-",
                "",
            ),
            encoding="utf-8",
        ),
        "codeql.yml concurrency must isolate unrelated labeled events",
    )
    expect_error(
        "cmake embedded module source path",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                '"${CMAKE_CURRENT_SOURCE_DIR}/${source}"',
                '"${CMAKE_SOURCE_DIR}/${source}"',
            ),
            encoding="utf-8",
        ),
        "CMakeLists.txt must not use CMAKE_SOURCE_DIR",
    )
    expect_error(
        "cmake embedded test source path",
        lambda root: (root / "tests" / "CMakeLists.txt").write_text(
            (root / "tests" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                'REFLECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"',
                'REFLECT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"',
            ),
            encoding="utf-8",
        ),
        "tests/CMakeLists.txt must not use CMAKE_SOURCE_DIR",
    )
    expect_error(
        "reflectsan workflow gate isolation",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
            + "\n  reflectsan:\n    runs-on: ubuntu-24.04\n",
            encoding="utf-8",
        ),
        "ci.yml must keep ReflectSan jobs in the opt-in workflow",
    )
    expect_error(
        "benchmark workflow missing markdown exclusion",
        lambda root: (root / ".github" / "workflows" / "benchmarks.yml").write_text(
            (root / ".github" / "workflows" / "benchmarks.yml")
            .read_text(encoding="utf-8")
            .replace('      - "!src/**/*.md"\n', ""),
            encoding="utf-8",
        ),
        "benchmarks.yml push path filters missing markdown exclusion: "
        "!src/**/*.md",
    )
    expect_error(
        "benchmark workflow positive path after negation",
        lambda root: (root / ".github" / "workflows" / "benchmarks.yml").write_text(
            (root / ".github" / "workflows" / "benchmarks.yml")
            .read_text(encoding="utf-8")
            .replace(
                '      - "src/**"\n      - "benchmarks/**"\n',
                '      - "!src/**/*.md"\n'
                '      - "src/**"\n'
                '      - "benchmarks/**"\n',
                1,
            ),
            encoding="utf-8",
        ),
        "benchmarks.yml push path filter has positive pattern after "
        "negation: src/**",
    )
    expect_error(
        "preset missing C compiler",
        lambda root: (root / "CMakePresets.json").write_text(
            (root / "CMakePresets.json")
            .read_text(encoding="utf-8")
            .replace('        "CMAKE_C_COMPILER": "gcc-16",\n', "", 1),
            encoding="utf-8",
        ),
        "CMakePresets.json preset gcc-debug must set CMAKE_C_COMPILER to gcc-16",
    )
    expect_error(
        "preset mismatched C compiler",
        lambda root: (root / "CMakePresets.json").write_text(
            (root / "CMakePresets.json")
            .read_text(encoding="utf-8")
            .replace(
                '        "CMAKE_C_COMPILER": "clang-23",\n'
                '        "CMAKE_CXX_COMPILER": "clang++-23"',
                '        "CMAKE_C_COMPILER": "gcc-16",\n'
                '        "CMAKE_CXX_COMPILER": "clang++-23"',
                1,
            ),
            encoding="utf-8",
        ),
        "CMakePresets.json preset clang-debug must set CMAKE_C_COMPILER to clang-23",
    )
    expect_error(
        "missing GCC 16 library workaround",
        lambda root: (root / "CMakeLists.txt").write_text(
            (root / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .replace(
                "target_compile_options(${target} PUBLIC -fno-builtin-memcpy)",
                "target_compile_options(${target} PUBLIC -O2)",
                1,
            ),
            encoding="utf-8",
        ),
        "CMakeLists.txt GCC 16 ealias workaround must apply "
        "-fno-builtin-memcpy to the reflect library target",
    )
    expect_error(
        "aarch64 C compiler set to C++ driver",
        lambda root: (
            root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        ).write_text(
            (root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
            .read_text(encoding="utf-8")
            .replace(
                'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CC}")',
                'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CXX}")',
            ),
            encoding="utf-8",
        ),
        "aarch64 toolchain must not set CMAKE_C_COMPILER to the C++ cross driver",
    )
    expect_error(
        "aarch64 GCC 14 fallback",
        lambda root: (
            root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        ).write_text(
            (root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
            .read_text(encoding="utf-8")
            + "\nfind_program(X NAMES aarch64-linux-gnu-g++-14)\n",
            encoding="utf-8",
        ),
        "aarch64 toolchain must not fall back to GCC 14 driver",
    )
    expect_error(
        "aarch64 GCC version guard",
        lambda root: (
            root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        ).write_text(
            (root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
            .read_text(encoding="utf-8")
            .replace("if(major LESS 16)", "if(major LESS 14)"),
            encoding="utf-8",
        ),
        "aarch64 toolchain must reject GCC 14 and older and require GCC 16",
    )
    expect_error(
        "aarch64 mismatched C and C++ compilers",
        lambda root: (
            root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        ).write_text(
            (root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
            .read_text(encoding="utf-8")
            .replace(
                'if(NOT "${REFLECT_AARCH64_CC_VERSION_MAJOR}" STREQUAL',
                'if(NOT "${REFLECT_AARCH64_CC_MAJOR}" STREQUAL',
            ),
            encoding="utf-8",
        ),
        "aarch64 toolchain must reject mismatched C and C++ GCC major versions",
    )

    cmake = shutil.which("cmake")
    check(cmake is not None, "cmake executable is required for toolchain self-test")
    if cmake is not None:
        toolchain_path = (
            ROOT / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        )

        def run_toolchain(
            drivers: dict[str, str], extra_env: dict[str, str] | None = None
        ) -> subprocess.CompletedProcess[str]:
            with tempfile.TemporaryDirectory() as directory:
                base = Path(directory)
                bindir = base / "bin"
                bindir.mkdir()
                for name, version in drivers.items():
                    driver = bindir / name
                    driver.write_text(
                        "#!/bin/sh\n"
                        'if [ "$1" = "-dumpversion" ]; then\n'
                        f"  echo {version}\n"
                        "  exit 0\n"
                        "fi\n"
                        "exit 1\n",
                        encoding="utf-8",
                    )
                    driver.chmod(0o755)
                script = base / "check.cmake"
                script.write_text(
                    f'include("{toolchain_path}")\n'
                    'message(STATUS "C=${CMAKE_C_COMPILER}")\n'
                    'message(STATUS "CXX=${CMAKE_CXX_COMPILER}")\n',
                    encoding="utf-8",
                )
                env = os.environ.copy()
                env["PATH"] = str(bindir)
                env.pop("AARCH64_CC", None)
                env.pop("AARCH64_CXX", None)
                if extra_env:
                    env.update(extra_env)
                return subprocess.run(
                    [cmake, "-P", str(script)],
                    env=env,
                    text=True,
                    capture_output=True,
                    check=False,
                )

        result = run_toolchain(
            {
                "aarch64-linux-gnu-gcc-16": "16.0.1",
                "aarch64-linux-gnu-g++-16": "16.0.1",
            }
        )
        check(
            result.returncode == 0
            and "C=" in result.stdout
            and "aarch64-linux-gnu-gcc-16" in result.stdout
            and "CXX=" in result.stdout
            and "aarch64-linux-gnu-g++-16" in result.stdout,
            "aarch64 toolchain must select separate GCC 16 C and C++ drivers: "
            f"{result.stdout!r} {result.stderr!r}",
        )
        result = run_toolchain(
            {
                "aarch64-linux-gnu-gcc": "14.2.0",
                "aarch64-linux-gnu-g++": "14.2.0",
            }
        )
        check(
            result.returncode != 0
            and "GCC 16 or newer is required" in (result.stdout + result.stderr),
            "aarch64 toolchain must reject an unversioned GCC 14 driver: "
            f"{result.stdout!r} {result.stderr!r}",
        )
        result = run_toolchain({"aarch64-linux-gnu-g++-16": "16.0.1"})
        check(
            result.returncode != 0
            and "No aarch64 GCC 16 C cross compiler found"
            in (result.stdout + result.stderr),
            "aarch64 toolchain must require a separate C cross compiler: "
            f"{result.stdout!r} {result.stderr!r}",
        )
        result = run_toolchain(
            {"custom-gcc": "16.0.1", "custom-g++": "16.0.1"},
            {"AARCH64_CC": "custom-gcc", "AARCH64_CXX": "custom-g++"},
        )
        check(
            result.returncode == 0
            and "custom-gcc" in result.stdout
            and "custom-g++" in result.stdout,
            "aarch64 toolchain must honor AARCH64_CC and AARCH64_CXX overrides: "
            f"{result.stdout!r} {result.stderr!r}",
        )
        result = run_toolchain(
            {
                "aarch64-linux-gnu-gcc-16": "16.0.1",
                "aarch64-linux-gnu-g++-16": "17.0.0",
            }
        )
        check(
            result.returncode != 0
            and "same GCC major version" in (result.stdout + result.stderr),
            "aarch64 toolchain must reject mismatched C and C++ GCC versions: "
            f"{result.stdout!r} {result.stderr!r}",
        )

    expect_error(
        "unguarded GNU attribute",
        lambda root: (root / "src" / "simd" / "swar.cppm").write_text(
            (root / "src" / "simd" / "swar.cppm").read_text(encoding="utf-8")
            + "\n[[gnu::noinline]] int unguarded_helper();\n",
            encoding="utf-8",
        ),
        "unguarded GNU/compiler extension '[[gnu::'",
    )
    expect_error(
        "unguarded __int128",
        lambda root: (root / "src" / "engine" / "engine.cppm").write_text(
            (root / "src" / "engine" / "engine.cppm").read_text(encoding="utf-8")
            + "\nunsigned __int128 unguarded_wide;\n",
            encoding="utf-8",
        ),
        "unguarded GNU/compiler extension 'unsigned __int128'",
    )
    expect_error(
        "POSIX header in plugin runtime",
        lambda root: (
            root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
        ).write_text(
            (
                root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
            ).read_text(encoding="utf-8")
            + "\n#include <unistd.h>\n",
            encoding="utf-8",
        ),
        "POSIX-only header <unistd.h>",
    )
    expect_error(
        "aarch64 toolchain C compiler",
        lambda root: (
            root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
        ).write_text(
            (
                root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake"
            )
            .read_text(encoding="utf-8")
            .replace(
                'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CC}")',
                'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CXX}")',
            ),
            encoding="utf-8",
        ),
        "aarch64 toolchain must configure CMAKE_C_COMPILER",
    )
    expect_ok(
        "guarded GNU extension",
        lambda root: (root / "src" / "simd" / "swar.cppm").write_text(
            (root / "src" / "simd" / "swar.cppm").read_text(encoding="utf-8")
            + "\n#if defined(__GNUC__)\n[[gnu::noinline]] int guarded_helper();\n#endif\n",
            encoding="utf-8",
        ),
    )

    expect_error(
        "GNU guard else branch extension",
        lambda root: (root / "src" / "simd" / "swar.cppm").write_text(
            (root / "src" / "simd" / "swar.cppm").read_text(encoding="utf-8")
            + "\n#if defined(__GNUC__)\nint on_gnu();\n#else\n"
            + "[[gnu::noinline]] int on_other_compilers();\n#endif\n",
            encoding="utf-8",
        ),
        "unguarded GNU/compiler extension '[[gnu::'",
    )
    expect_ok(
        "block comments ignored by portability checks",
        lambda root: (root / "src" / "engine" / "engine.cppm").write_text(
            (root / "src" / "engine" / "engine.cppm").read_text(encoding="utf-8")
            + "\n/* [[gnu::noinline]] unsigned __int128 comment_only;\n"
            + "#include <unistd.h> */\n",
            encoding="utf-8",
        ),
    )
    expect_error(
        "POSIX header in GNU guard else branch",
        lambda root: (
            root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
        ).write_text(
            (
                root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
            ).read_text(encoding="utf-8")
            + "\n#if defined(__GNUC__)\nint gnu_path();\n#else\n"
            + "#include <unistd.h>\n#endif\n",
            encoding="utf-8",
        ),
        "POSIX-only header <unistd.h>",
    )
    expect_ok(
        "POSIX header guarded by _WIN32 else branch",
        lambda root: (
            root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
        ).write_text(
            (
                root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
            ).read_text(encoding="utf-8")
            + "\n#if defined(_WIN32)\nint win_path();\n#else\n"
            + "#include <unistd.h>\n#endif\n",
            encoding="utf-8",
        ),
    )
    expect_ok(
        "POSIX header guarded by __unix__",
        lambda root: (
            root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
        ).write_text(
            (
                root / "tools" / "reflectsan_plugin" / "runtime" / "reflectsan_plugin_rt.cpp"
            ).read_text(encoding="utf-8")
            + "\n#if defined(__unix__)\n#include <unistd.h>\n#endif\n",
            encoding="utf-8",
        ),
    )
    expect_error(
        "benchmark workflow paths and paths-ignore",
        lambda root: (root / ".github" / "workflows" / "benchmarks.yml").write_text(
            (root / ".github" / "workflows" / "benchmarks.yml")
            .read_text(encoding="utf-8")
            .replace(
                "  pull_request:\n    paths:\n",
                "  pull_request:\n    paths-ignore:\n      - \"docs/**\"\n    paths:\n",
                1,
            ),
            encoding="utf-8",
        ),
        "benchmarks.yml pull_request must not define both paths and paths-ignore",
    )

    expect_error(
        "GCC 16 post-install verification missing",
        lambda root: (root / ".github" / "workflows" / "ci.yml").write_text(
            (root / ".github" / "workflows" / "ci.yml")
            .read_text(encoding="utf-8")
            .replace(
                "if ! command -v g++-16 >/dev/null; then",
                "if false; then",
            ),
            encoding="utf-8",
        ),
        "ci.yml Install GCC 16 step 1 missing "
        "g++-16 post-install verification",
    )

    def expect_gcc_guard_error(
        label: str, old: str, new: str, expected: str
    ) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            workflows = root / ".github" / "workflows"
            workflows.mkdir(parents=True)
            source = (ROOT / ".github" / "workflows" / "ci.yml").read_text(
                encoding="utf-8"
            )
            check(old in source, f"{label}: mutation target must exist")
            (workflows / "ci.yml").write_text(
                source.replace(old, new), encoding="utf-8"
            )
            errors: list[str] = []
            conformance_check.check_gcc16_install(root, errors)
            check(
                any(expected in error for error in errors),
                f"{label}: expected substring {expected!r}, got {errors!r}",
            )

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True)
        (workflows / "ci.yml").write_text("name: CI\n", encoding="utf-8")
        errors = []
        conformance_check.check_gcc16_install(root, errors)
        check(
            any(
                "must define hardened Install GCC 16 steps" in error
                for error in errors
            ),
            f"GCC 16 install step count guard: got {errors!r}",
        )

    expect_gcc_guard_error(
        "GCC 16 update error handling removed",
        "sudo apt-get update --error-on=any",
        "sudo apt-get update",
        "missing apt-get update error handling",
    )
    expect_gcc_guard_error(
        "GCC 16 exact apt package guard removed",
        'if [[ "${policy}" != "${package}:"$\'\\n\'* ]]; then',
        "if false; then",
        "missing exact apt package entry guard",
    )
    expect_gcc_guard_error(
        "GCC 16 candidate availability guard removed",
        'if [[ -z "${candidate}" || "${candidate}" == "(none)" ]]; then',
        "if false; then",
        "missing apt candidate availability guard",
    )
    expect_gcc_guard_error(
        "GCC 16 install falls back to C++ package only",
        "sudo apt-get install -y --no-install-recommends gcc-16 g++-16",
        "sudo apt-get install -y --no-install-recommends g++-16",
        "missing exact compiler package installation",
    )
    expect_gcc_guard_error(
        "GCC 16 C compiler verification removed",
        "if ! command -v gcc-16 >/dev/null; then",
        "if false; then",
        "missing gcc-16 post-install verification",
    )
    expect_gcc_guard_error(
        "GCC 16 retry loop unbounded",
        "for attempt in 1 2 3; do",
        "for attempt in 1 2 3 4; do",
        "missing bounded retry loop",
    )
    expect_gcc_guard_error(
        "GCC 16 PPA add failure handling removed",
        "sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test || return 1",
        "sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test",
        "missing PPA source update with failure handling",
    )
    expect_gcc_guard_error(
        "GCC 16 PPA add outside retry function",
        "          install_gcc16() {\n"
        "            sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test || return 1\n",
        "          sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test || return 1\n"
        "          install_gcc16() {\n",
        "must run PPA add, apt-get update, and install inside the "
        "three-attempt retry loop",
    )

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True)
        source = (ROOT / ".github" / "workflows" / "ci.yml").read_text(
            encoding="utf-8"
        )
        check(
            "sleep 15" in source,
            "GCC 16 script equality mutation target must exist",
        )
        (workflows / "ci.yml").write_text(
            source.replace("sleep 15", "sleep 10", 1), encoding="utf-8"
        )
        errors = []
        conformance_check.check_gcc16_install(root, errors)
        check(
            any("identical install scripts" in error for error in errors),
            f"GCC 16 install script equality guard: got {errors!r}",
        )

    ci_text = (ROOT / ".github" / "workflows" / "ci.yml").read_text(
        encoding="utf-8"
    )
    gcc_scripts: list[str] = []
    for step_match in conformance_check.GCC_INSTALL_STEP_RE.finditer(ci_text):
        run_match = re.search(
            r"(?ms)^        run: \|\n(.*)", step_match.group(1)
        )
        if run_match is not None:
            gcc_scripts.append(textwrap.dedent(run_match.group(1)))
    check(
        len(gcc_scripts) == 3,
        f"expected three GCC 16 install scripts, got {len(gcc_scripts)}",
    )

    bash = shutil.which("bash")
    awk = shutil.which("awk")
    chmod = shutil.which("chmod")
    check(bash is not None, "bash is required for GCC 16 install self-test")
    check(awk is not None, "awk is required for GCC 16 install self-test")
    check(chmod is not None, "chmod is required for GCC 16 install self-test")

    apt_get_stub = """#!/bin/sh
printf 'apt-get %s\\n' "$*" >> "$LOG"
if [ "$1" = update ]; then
  exit "${UPDATE_STATUS:-0}"
fi
if [ "$1" = install ]; then
  case "${MAKE_BINARIES:-both}" in
    both)
      printf '#!/bin/sh\\nexit 0\\n' > "$BIN/gcc-16"
      printf '#!/bin/sh\\nexit 0\\n' > "$BIN/g++-16"
      @CHMOD@ +x "$BIN/gcc-16" "$BIN/g++-16"
      ;;
    cc)
      printf '#!/bin/sh\\nexit 0\\n' > "$BIN/gcc-16"
      @CHMOD@ +x "$BIN/gcc-16"
      ;;
    cxx)
      printf '#!/bin/sh\\nexit 0\\n' > "$BIN/g++-16"
      @CHMOD@ +x "$BIN/g++-16"
      ;;
  esac
  exit 0
fi
exit 0
"""
    apt_cache_stub = """#!/bin/sh
case "${CACHE_MODE:-exact}" in
  exact)
    printf '%s:\\n  Installed: (none)\\n  Candidate: 16-1\\n' "$2"
    ;;
  unrelated)
    printf 'clang-16-doc:\\n  Installed: (none)\\n  Candidate: 1.0\\n'
    ;;
  none)
    printf '%s:\\n  Installed: (none)\\n  Candidate: (none)\\n' "$2"
    ;;
  missing-cxx)
    if [ "$2" = "g++-16" ]; then
      printf '%s:\\n  Installed: (none)\\n  Candidate: (none)\\n' "$2"
    else
      printf '%s:\\n  Installed: (none)\\n  Candidate: 16-1\\n' "$2"
    fi
    ;;
esac
exit 0
"""

    def write_stub(path: Path, text: str) -> None:
        path.write_text(text, encoding="utf-8")
        path.chmod(0o755)

    def run_gcc_install(
        script: str,
        *,
        cache_mode: str = "exact",
        binaries: str = "both",
        update_status: int = 0,
        ppa_status: int = 0,
    ) -> tuple[subprocess.CompletedProcess[str], str]:
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            bindir = base / "bin"
            bindir.mkdir()
            write_stub(bindir / "sudo", '#!/bin/sh\nexec "$@"\n')
            write_stub(
                bindir / "add-apt-repository",
                '#!/bin/sh\nprintf \'add-apt-repository %s\\n\' "$*" >> "$LOG"\n'
                'exit "${PPA_STATUS:-0}"\n',
            )
            write_stub(bindir / "sleep", "#!/bin/sh\nexit 0\n")
            write_stub(
                bindir / "apt-get",
                apt_get_stub.replace("@CHMOD@", chmod or "chmod"),
            )
            write_stub(bindir / "apt-cache", apt_cache_stub)
            os.symlink(awk, bindir / "awk")
            log = base / "apt.log"
            env = {
                "PATH": str(bindir),
                "HOME": str(base),
                "LOG": str(log),
                "BIN": str(bindir),
                "CACHE_MODE": cache_mode,
                "MAKE_BINARIES": binaries,
                "UPDATE_STATUS": str(update_status),
                "PPA_STATUS": str(ppa_status),
            }
            proc = subprocess.run(
                [bash, "-eo", "pipefail", "-c", script],
                env=env,
                text=True,
                capture_output=True,
                check=False,
            )
            return (
                proc,
                log.read_text(encoding="utf-8") if log.exists() else "",
            )

    if gcc_scripts and bash and awk and chmod:
        for index, script in enumerate(gcc_scripts, 1):
            proc, log = run_gcc_install(script)
            check(
                proc.returncode == 0
                and log.startswith(
                    "add-apt-repository -y ppa:ubuntu-toolchain-r/test\n"
                )
                and "apt-get install -y --no-install-recommends gcc-16 g++-16"
                in log,
                f"GCC 16 install script {index} happy path: "
                f"rc={proc.returncode} stderr={proc.stderr!r} log={log!r}",
            )

        script = gcc_scripts[0]
        proc, log = run_gcc_install(script, ppa_status=1)
        check(
            proc.returncode != 0
            and log.count("add-apt-repository -y ppa:ubuntu-toolchain-r/test")
            == 3
            and "apt-get update" not in log
            and "apt-get install" not in log
            and "retrying (3/3)" in proc.stdout
            and "ERROR: could not install GCC 16." in proc.stderr,
            "GCC 16 install must retry failed PPA add three times: "
            f"rc={proc.returncode} stdout={proc.stdout!r} "
            f"stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(
            script, cache_mode="unrelated", binaries="none"
        )
        check(
            proc.returncode != 0
            and "refusing regex fallback" in proc.stderr
            and "retrying (3/3)" in proc.stdout
            and "apt-get install" not in log,
            "GCC 16 install must reject unrelated regex fallback "
            f"candidates: rc={proc.returncode} stdout={proc.stdout!r} "
            f"stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(
            script, cache_mode="none", binaries="none"
        )
        check(
            proc.returncode != 0
            and "no apt install candidate for gcc-16" in proc.stderr
            and "apt-get install" not in log,
            "GCC 16 install must reject missing GCC candidate: "
            f"rc={proc.returncode} stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(
            script, cache_mode="missing-cxx", binaries="both"
        )
        check(
            proc.returncode != 0
            and "no apt install candidate for g++-16" in proc.stderr
            and "retrying (3/3)" in proc.stdout
            and "apt-get install" not in log,
            "GCC 16 install must reject missing G++ candidate: "
            f"rc={proc.returncode} stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(script, binaries="none")
        check(
            proc.returncode != 0
            and "gcc-16 is unavailable after installation." in proc.stderr
            and "retrying (3/3)" in proc.stdout
            and log.count("apt-get install") == 3,
            "GCC 16 install must fail when apt install succeeds without "
            f"compilers: rc={proc.returncode} stdout={proc.stdout!r} "
            f"stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(script, binaries="cxx")
        check(
            proc.returncode != 0
            and "gcc-16 is unavailable after installation." in proc.stderr
            and log.count("apt-get install") == 3,
            "GCC 16 install must verify gcc-16 after installation: "
            f"rc={proc.returncode} stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(script, binaries="cc")
        check(
            proc.returncode != 0
            and "g++-16 is unavailable after installation." in proc.stderr
            and log.count("apt-get install") == 3,
            "GCC 16 install must verify g++-16 after installation: "
            f"rc={proc.returncode} stderr={proc.stderr!r} log={log!r}",
        )

        proc, log = run_gcc_install(script, update_status=1)
        check(
            proc.returncode != 0
            and log.count("apt-get update --error-on=any") == 3
            and log.count("add-apt-repository -y ppa:ubuntu-toolchain-r/test")
            == 3
            and "apt-get install" not in log
            and "retrying (3/3)" in proc.stdout,
            "GCC 16 install must retry failed apt-get update three times: "
            f"rc={proc.returncode} stdout={proc.stdout!r} log={log!r}",
        )

    expect_error(
        "random_device in module interface unit",
        lambda root: (root / "src" / "engine" / "engine.cppm").write_text(
            (root / "src" / "engine" / "engine.cppm").read_text(encoding="utf-8")
            + "\nvoid seed() { std::random_device device; }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'random_device' in src/engine/engine.cppm",
    )
    expect_error(
        "random_device in src C++ implementation unit",
        lambda root: (root / "src" / "impl.cpp").write_text(
            "#include <random>\n"
            "int draw() { std::random_device device; return device(); }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'random_device' in src/impl.cpp",
    )
    expect_error(
        "std::rand in runtime C++ implementation unit",
        lambda root: (root / "runtime" / "rt.cpp").write_text(
            "#include <cstdlib>\n"
            "int pick() { return std::rand(); }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'std::rand' in runtime/rt.cpp",
    )
    expect_error(
        "steady_clock in tools C++ implementation unit",
        lambda root: (root / "tools" / "reflectsan" / "clock_impl.cpp").write_text(
            "#include <chrono>\n"
            "long long stamp() {\n"
            "  return std::chrono::steady_clock::now().time_since_epoch().count();\n"
            "}\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'steady_clock' in "
        "tools/reflectsan/clock_impl.cpp",
    )
    expect_error(
        "heuristic-style function in src C++ implementation unit",
        lambda root: (root / "src" / "guess_impl.cpp").write_text(
            "int guess_answer(int value) { return value; }\n",
            encoding="utf-8",
        ),
        "heuristic-style function 'guess_answer(' in src/guess_impl.cpp",
    )
    expect_error(
        "comment marker inside string does not hide later token",
        lambda root: (root / "src" / "url_impl.cpp").write_text(
            'const char* url = "https://example.com/path"; '
            "int pick() { return std::rand(); }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'std::rand' in src/url_impl.cpp",
    )
    expect_error(
        "comment marker inside character literal does not hide later token",
        lambda root: (root / "src" / "char_impl.cpp").write_text(
            "char slash = '//'; "
            "long long tick() { return std::system_clock::now().time_since_epoch().count(); }\n",
            encoding="utf-8",
        ),
        "nondeterministic entropy/time API 'system_clock' in src/char_impl.cpp",
    )
    expect_ok(
        "comments and URL string in clean C++ implementation unit",
        lambda root: (root / "src" / "clean_impl.cpp").write_text(
            "/*\n"
            "std::random_device device;\n"
            "int heuristic_value();\n"
            "*/\n"
            "// std::rand and guess_answer(\n"
            'const char* url = "https://example.com/path";\n'
            "char slash = '/';\n"
            "int answer() { return 42; }\n",
            encoding="utf-8",
        ),
    )
    code = conformance_check.code_text(
        'const char* url = "https://example.com/path"; std::random_device device;'
    )
    check(
        "random_device" in code,
        "code_text must keep tokens after // inside a string literal",
    )
    code = conformance_check.code_text(
        "char slash = '//'; std::rand();"
    )
    check(
        "std::rand" in code,
        "code_text must keep tokens after // inside a character literal",
    )
    code = conformance_check.code_text(
        "/* random_device */ // srand\nint answer;"
    )
    check(
        "random_device" not in code and "srand" not in code,
        "code_text must strip line and block comments",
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
