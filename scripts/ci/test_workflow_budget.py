#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/workflow_budget.py."""

from __future__ import annotations

import copy
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW_BUDGET = Path(__file__).resolve().parent / "workflow_budget.py"
SELECTOR = Path(__file__).resolve().parent / "select_tests.py"
GATE = Path(__file__).resolve().parent / "ci_gate.py"


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


workflow_budget = load_module("workflow_budget", WORKFLOW_BUDGET)
select_tests = load_module("select_tests_for_budget", SELECTOR)
ci_gate = load_module("ci_gate_for_budget", GATE)


def run_selector(changed: list[str] | None, label_list: list[str] | None) -> tuple[str, dict[str, str]]:
    args = [sys.executable, str(SELECTOR)]
    env = os.environ.copy()
    env.pop("PR_LABELS", None)
    env.pop("CI_PR_LABELS", None)
    with tempfile.TemporaryDirectory() as directory:
        temp_dir = Path(directory)
        changed_path = temp_dir / "changed.txt"
        changed_path.write_text("\n".join(changed or []) + "\n", encoding="utf-8")
        args.append(str(changed_path))
        labels_path = temp_dir / "labels.json"
        labels_path.write_text(json.dumps(label_list or []), encoding="utf-8")
        args.extend(["--labels-file", str(labels_path)])
        proc = subprocess.run(
            args,
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=True,
            env=env,
        )
    outputs: dict[str, str] = {}
    for line in proc.stdout.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            outputs[key] = value
    return proc.stdout, outputs


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect_error(label: str, expected: str, callback) -> None:
        try:
            callback()
        except workflow_budget.BudgetContractError as problem:
            check(expected in str(problem), f"{label}: expected {expected!r}, got {problem}")
        else:
            check(False, f"{label}: expected BudgetContractError")

    manifest = ci_gate.load_manifest(ROOT / ".github" / "ci_manifest.json")
    check(
        set(manifest["budgets"]["workflows"]) == {"fuzz", "stress"},
        "manifest workflow budget contracts",
    )
    fuzz_contract = manifest["budgets"]["workflows"]["fuzz"]
    stress_contract = manifest["budgets"]["workflows"]["stress"]
    check(fuzz_contract["budget_output"] == "budget_fuzz", "fuzz budget output contract")
    check(fuzz_contract["job_timeout_output"] == "job_timeout_fuzz", "fuzz timeout output contract")
    check(fuzz_contract["plan_mode"] == "pull_request", "fuzz plan mode")
    check(fuzz_contract["manual_default_minutes"] == 60, "fuzz manual default")
    check(stress_contract["budget_output"] == "budget_stress", "stress budget output contract")
    check(stress_contract["job_timeout_output"] == "job_timeout_stress", "stress timeout output contract")
    check(stress_contract["plan_mode"] == "full", "stress plan mode")
    check(stress_contract["manual_default_minutes"] == 60, "stress manual default")
    check(stress_contract["manual_max_minutes"] == 120, "stress manual maximum")

    drift_cases = []
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"].pop("fuzz")
    drift_cases.append(("missing fuzz contract", bad, "missing required workflow: fuzz"))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["fuzz"]["kind"] = "unknown"
    drift_cases.append(("unknown workflow kind", bad, "unknown kind: unknown"))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["fuzz"]["budget_output"] = "budget_stress"
    drift_cases.append(("workflow output drift", bad, "budget_output must be budget_fuzz"))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["stress"]["manual_max_minutes"] = 30
    drift_cases.append(("manual max drift", bad, "manual_max_minutes must be >="))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["stress"]["trigger"] = "schedule"
    drift_cases.append(("trigger drift", bad, "trigger is invalid"))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["stress"]["plan_mode"] = "guess"
    drift_cases.append(("plan mode drift", bad, "plan_mode is invalid"))
    bad = copy.deepcopy(manifest)
    bad["budgets"]["workflows"]["fuzz"]["extra"] = True
    drift_cases.append(("unknown workflow key", bad, "unknown keys: extra"))
    for label, candidate, expected in drift_cases:
        try:
            ci_gate.validate_manifest(candidate)
        except ci_gate.ManifestError as problem:
            check(expected in str(problem), f"{label}: expected {expected!r}, got {problem}")
        else:
            check(False, f"{label}: expected ManifestError")

    # Plan output parser fails closed on malformed or ambiguous output.
    parsed = workflow_budget.parse_plan_outputs("a=1\nb=x=y\n")
    check(parsed == {"a": "1", "b": "x=y"}, "parse plan outputs")
    for label, text, expected in (
        ("missing equals", "a=1\nbroken\n", "missing '='"),
        ("empty key", "=value\n", "empty key"),
        ("duplicate key", "a=1\na=2\n", "duplicate plan output key"),
        ("empty output", "\n \n", "plan outputs are empty"),
    ):
        expect_error(label, expected, lambda text=text: workflow_budget.parse_plan_outputs(text))

    # Pull request label-triggered Fuzz plan.
    fuzz_text, fuzz_outputs = run_selector(["docs/usage.md"], ["needs fuzzing"])
    fuzz_result = workflow_budget.validate_plan_budget(manifest, "fuzz", fuzz_outputs)
    check(fuzz_result["budget_minutes"] == 2, f"docs fuzz budget: {fuzz_result}")
    check(fuzz_result["job_timeout_minutes"] == 22, f"docs fuzz timeout: {fuzz_result}")
    check(fuzz_result["budget_source"] == "plan", "fuzz plan source")
    check("scope=docs-only" in fuzz_result["budget_reasons"], "fuzz budget reasons")

    core_text, core_outputs = run_selector(
        ["src/formats/json/parser.cppm"], ["needs fuzzing", "priority: high"]
    )
    core_result = workflow_budget.validate_plan_budget(manifest, "fuzz", core_outputs)
    check(core_result["budget_minutes"] == 8, f"core fuzz priority budget: {core_result}")
    check(core_result["job_timeout_minutes"] == 28, f"core fuzz priority timeout: {core_result}")

    no_label_text, no_label_outputs = run_selector(["src/formats/json/parser.cppm"], [])
    expect_error(
        "inactive fuzz plan",
        "run_fuzzing=",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", no_label_outputs),
    )
    inactive = workflow_budget.validate_plan_budget(
        manifest, "fuzz", no_label_outputs, require_active=False
    )
    check(inactive["budget_minutes"] == 5, f"inactive core plan budget: {inactive}")

    bad_outputs = dict(fuzz_outputs)
    bad_outputs.pop("budget_fuzz")
    expect_error(
        "missing budget output",
        "missing budget_fuzz",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["budget_fuzz"] = "abc"
    expect_error(
        "malformed budget output",
        "malformed budget_fuzz",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["budget_fuzz"] = "0"
    expect_error(
        "zero budget output",
        "must be positive",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["budget_fuzz"] = "999"
    bad_outputs["job_timeout_fuzz"] = "1019"
    expect_error(
        "out of bounds budget output",
        "outside manifest bounds",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["job_timeout_fuzz"] = "23"
    expect_error(
        "timeout mismatch",
        "does not match budget_fuzz+setup_minutes",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["budgets"] = '{"fuzz": 3}'
    expect_error(
        "budget json mismatch",
        "does not match budget_fuzz",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["job_timeout_minutes"] = "{not-json}"
    expect_error(
        "timeout json malformed",
        "malformed job_timeout_minutes",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )
    bad_outputs = dict(fuzz_outputs)
    bad_outputs["budget_reasons"] = ""
    expect_error(
        "missing reasons",
        "missing budget_reasons",
        lambda: workflow_budget.validate_plan_budget(manifest, "fuzz", bad_outputs),
    )

    # Full-suite stress dispatch plan.
    stress_text, stress_outputs = run_selector(["__all__"], [])
    stress_plan = workflow_budget.validate_plan_budget(
        manifest, "stress", stress_outputs, require_active=False
    )
    check(stress_plan["budget_minutes"] == 60, f"full stress budget: {stress_plan}")
    check(stress_plan["job_timeout_minutes"] == 80, f"full stress timeout: {stress_plan}")

    dispatch = workflow_budget.resolve_dispatch_budget(manifest, "stress", stress_outputs, "60")
    check(dispatch["budget_minutes"] == 60, f"stress dispatch default: {dispatch}")
    check(dispatch["job_timeout_minutes"] == 80, f"stress dispatch timeout: {dispatch}")
    check(dispatch["budget_source"] == "dispatch-input", "stress dispatch source")
    override = workflow_budget.resolve_dispatch_budget(manifest, "stress", stress_outputs, "30")
    check(override["budget_minutes"] == 30, f"stress override budget: {override}")
    check(override["job_timeout_minutes"] == 50, f"stress override timeout: {override}")
    max_override = workflow_budget.resolve_dispatch_budget(manifest, "stress", stress_outputs, "120")
    check(max_override["budget_minutes"] == 120, f"stress max budget: {max_override}")
    check(max_override["job_timeout_minutes"] == 140, f"stress max timeout: {max_override}")
    empty_override = workflow_budget.resolve_dispatch_budget(manifest, "stress", stress_outputs, "")
    check(empty_override["budget_minutes"] == 60, f"stress empty override: {empty_override}")
    check(empty_override["budget_source"] == "plan", "stress empty override source")
    for label, raw, expected in (
        ("stress over max", "121", "exceeds manual maximum 120"),
        ("stress malformed", "abc", "malformed duration_minutes"),
        ("stress zero", "0", "must be positive"),
        ("stress negative", "-5", "malformed duration_minutes"),
    ):
        expect_error(
            label,
            expected,
            lambda raw=raw: workflow_budget.resolve_dispatch_budget(
                manifest, "stress", stress_outputs, raw
            ),
        )

    fuzz_dispatch = workflow_budget.resolve_dispatch_budget(
        manifest, "fuzz", no_label_outputs, "60"
    )
    check(fuzz_dispatch["budget_minutes"] == 60, f"fuzz dispatch default: {fuzz_dispatch}")
    check(fuzz_dispatch["job_timeout_minutes"] == 80, f"fuzz dispatch timeout: {fuzz_dispatch}")
    fuzz_dispatch_plan = workflow_budget.resolve_dispatch_budget(
        manifest, "fuzz", no_label_outputs, ""
    )
    check(fuzz_dispatch_plan["budget_minutes"] == 5, "fuzz dispatch empty uses plan budget")
    expect_error(
        "fuzz over max",
        "exceeds manual maximum 120",
        lambda: workflow_budget.resolve_dispatch_budget(
            manifest, "fuzz", no_label_outputs, "121"
        ),
    )

    formatted = workflow_budget.format_outputs(fuzz_result)
    check("budget_fuzz=2" in formatted and "job_timeout_fuzz=22" in formatted, "format fuzz outputs")
    check("budget_source=plan" in formatted, "format source")
    check("plan_budget_minutes=2\n" in formatted, "format plan budget")

    # CLI path used by workflow plan jobs.
    with tempfile.TemporaryDirectory() as directory:
        temp_dir = Path(directory)
        fuzz_path = temp_dir / "fuzz.outputs"
        fuzz_path.write_text(fuzz_text, encoding="utf-8")
        proc = subprocess.run(
            [
                sys.executable,
                str(WORKFLOW_BUDGET),
                "--workflow",
                "fuzz",
                "--mode",
                "plan",
                "--plan-outputs",
                str(fuzz_path),
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 0, f"fuzz CLI success: {proc.stderr}")
        check("budget_fuzz=2" in proc.stdout, f"fuzz CLI budget: {proc.stdout}")
        check("job_timeout_fuzz=22" in proc.stdout, f"fuzz CLI timeout: {proc.stdout}")

        stress_path = temp_dir / "stress.outputs"
        stress_path.write_text(stress_text, encoding="utf-8")
        proc = subprocess.run(
            [
                sys.executable,
                str(WORKFLOW_BUDGET),
                "--workflow",
                "stress",
                "--mode",
                "dispatch",
                "--plan-outputs",
                str(stress_path),
                "--manual-minutes",
                "45",
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 0, f"stress CLI success: {proc.stderr}")
        check("budget_stress=45" in proc.stdout, f"stress CLI budget: {proc.stdout}")
        check("job_timeout_stress=65" in proc.stdout, f"stress CLI timeout: {proc.stdout}")
        check("budget_source=dispatch-input" in proc.stdout, f"stress CLI source: {proc.stdout}")

        no_label_path = temp_dir / "fuzz-inactive.outputs"
        no_label_path.write_text(no_label_text, encoding="utf-8")
        proc = subprocess.run(
            [
                sys.executable,
                str(WORKFLOW_BUDGET),
                "--workflow",
                "fuzz",
                "--mode",
                "plan",
                "--plan-outputs",
                str(no_label_path),
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 2, "fuzz CLI rejects inactive plan")
        check("run_fuzzing=" in proc.stderr, f"fuzz CLI inactive stderr: {proc.stderr}")

        legacy_manifest = copy.deepcopy(manifest)
        legacy_manifest["budgets"].pop("workflows")
        legacy_path = temp_dir / "legacy-manifest.json"
        legacy_path.write_text(json.dumps(legacy_manifest), encoding="utf-8")
        expect_error(
            "legacy manifest rejected",
            "invalid workflow budget manifest",
            lambda: workflow_budget.load_manifest(legacy_path),
        )

        missing_path = temp_dir / "missing.outputs"
        proc = subprocess.run(
            [
                sys.executable,
                str(WORKFLOW_BUDGET),
                "--workflow",
                "stress",
                "--mode",
                "dispatch",
                "--plan-outputs",
                str(missing_path),
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 2, "CLI rejects missing plan file")
        check("cannot read plan outputs" in proc.stderr, f"CLI missing stderr: {proc.stderr}")

        malformed_path = temp_dir / "malformed.outputs"
        malformed_path.write_text("not an output\n", encoding="utf-8")
        proc = subprocess.run(
            [
                sys.executable,
                str(WORKFLOW_BUDGET),
                "--workflow",
                "stress",
                "--mode",
                "dispatch",
                "--plan-outputs",
                str(malformed_path),
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        check(proc.returncode == 2, "CLI rejects malformed plan file")
        check("malformed plan output" in proc.stderr, f"CLI malformed stderr: {proc.stderr}")

    reflectsan_workflow = (ROOT / ".github" / "workflows" / "reflectsan.yml").read_text(
        encoding="utf-8"
    )
    check(
        "-runs=1" in reflectsan_workflow,
        "reflectsan fuzz smoke bounds libFuzzer runs",
    )
    check(
        '-max_total_time="${seed_timeout_seconds}"' in reflectsan_workflow,
        "reflectsan fuzz smoke bounds libFuzzer time",
    )
    check(
        "remaining_seconds=$((budget_seconds - SECONDS))" in reflectsan_workflow,
        "reflectsan fuzz smoke derives time from budget",
    )
    check(
        "-timeout=30" in reflectsan_workflow,
        "reflectsan fuzz smoke bounds per-input timeout",
    )

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"workflow budget self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"workflow budget self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
