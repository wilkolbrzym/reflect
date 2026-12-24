#!/usr/bin/env python3
"""Validate adaptive budgets for non-required workflow plans.

The Fuzz and Sanitizer stress workflows consume budget values produced by
select_tests.py. This script implements their explicit plan contract:

- label-triggered Fuzz runs validate budget_fuzz and job_timeout_fuzz from the
  selector output file, require the fuzzing activation output, and fail closed
  on missing, malformed, inconsistent, or out-of-bounds values;
- dispatch-only Sanitizer stress runs validate the full-suite plan outputs and
  then apply an optional manual duration override within manifest bounds;
- dispatch Fuzz runs use the same dispatch contract with the manifest default;
- job timeout ceilings are always derived as budget plus manifest setup minutes.

The script prints key=value lines suitable for appending to GITHUB_OUTPUT.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path

MANIFEST_PATH = Path(__file__).resolve().parents[2] / ".github" / "ci_manifest.json"


class BudgetContractError(ValueError):
    """Invalid or incomplete workflow budget input."""


def _load_ci_gate():
    path = Path(__file__).resolve().parent / "ci_gate.py"
    spec = importlib.util.spec_from_file_location("reflect_ci_gate_workflow_budget", path)
    if spec is None or spec.loader is None:
        raise BudgetContractError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_manifest(path: Path | str | None = None) -> dict:
    ci_gate = _load_ci_gate()
    try:
        return ci_gate.load_manifest(MANIFEST_PATH if path is None else Path(path))
    except ci_gate.ManifestError as problem:
        raise BudgetContractError(f"invalid workflow budget manifest: {problem}") from problem


def parse_plan_outputs(text: str) -> dict[str, str]:
    """Parse select_tests.py key=value output, failing closed on malformed data."""
    outputs: dict[str, str] = {}
    for line_number, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        if "=" not in line:
            raise BudgetContractError(
                f"malformed plan output line {line_number}: missing '='"
            )
        key, value = line.split("=", 1)
        key = key.strip()
        if not key:
            raise BudgetContractError(
                f"malformed plan output line {line_number}: empty key"
            )
        if key in outputs:
            raise BudgetContractError(f"duplicate plan output key: {key}")
        outputs[key] = value
    if not outputs:
        raise BudgetContractError("plan outputs are empty")
    return outputs


def parse_plan_outputs_file(path: Path | str) -> dict[str, str]:
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError as problem:
        raise BudgetContractError(f"cannot read plan outputs {path}: {problem}") from problem
    return parse_plan_outputs(text)


def parse_int(raw: object, context: str) -> int:
    text = "" if raw is None else str(raw).strip()
    if not text:
        raise BudgetContractError(f"missing {context}")
    if re.fullmatch(r"[0-9]+", text) is None:
        raise BudgetContractError(f"malformed {context}: {text!r}")
    value = int(text)
    if value <= 0:
        raise BudgetContractError(f"{context} must be positive: {value}")
    return value


def workflow_config(manifest: dict, workflow: str) -> tuple[str, dict]:
    workflows = manifest["budgets"]["workflows"]
    if workflow not in workflows:
        raise BudgetContractError(f"unknown workflow budget contract: {workflow}")
    return workflow, workflows[workflow]


def _validate_json_budget(
    outputs: dict[str, str],
    key: str,
    field: str,
    context: str,
    expected: int,
) -> None:
    raw = outputs.get(key)
    if raw is None:
        return
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as problem:
        raise BudgetContractError(f"malformed {key}: {problem}") from problem
    if not isinstance(data, dict):
        raise BudgetContractError(f"{key} must be a JSON object")
    if field not in data:
        raise BudgetContractError(f"{key} missing {field}")
    value = data[field]
    if not isinstance(value, int) or isinstance(value, bool):
        raise BudgetContractError(f"{key}.{field} must be an integer")
    if value != expected:
        raise BudgetContractError(
            f"{key}.{field}={value} does not match {context}={expected}"
        )


def validate_plan_budget(
    manifest: dict,
    workflow: str,
    outputs: dict[str, str],
    *,
    require_active: bool = True,
) -> dict:
    """Validate selector outputs for one workflow plan."""
    workflow, config = workflow_config(manifest, workflow)
    kind = config["kind"]
    budget_output = config["budget_output"]
    timeout_output = config["job_timeout_output"]
    budgets = manifest["budgets"]
    budget_minutes = parse_int(outputs.get(budget_output), budget_output)
    if not budgets["floors"][kind] <= budget_minutes <= budgets["ceilings"][kind]:
        raise BudgetContractError(
            f"{budget_output}={budget_minutes} outside manifest bounds "
            f"{budgets['floors'][kind]}..{budgets['ceilings'][kind]}"
        )
    job_timeout_minutes = parse_int(outputs.get(timeout_output), timeout_output)
    expected_timeout = budget_minutes + budgets["setup_minutes"]
    if job_timeout_minutes != expected_timeout:
        raise BudgetContractError(
            f"{timeout_output}={job_timeout_minutes} does not match "
            f"{budget_output}+setup_minutes={expected_timeout}"
        )
    _validate_json_budget(
        outputs, "budgets", kind, budget_output, budget_minutes
    )
    _validate_json_budget(
        outputs, "job_timeout_minutes", kind, timeout_output, job_timeout_minutes
    )
    reasons = outputs.get("budget_reasons", "").strip()
    if not reasons:
        raise BudgetContractError("missing budget_reasons")
    if "\n" in reasons:
        raise BudgetContractError("multiline budget_reasons")
    if require_active:
        requirement = config.get("require_plan_output")
        if requirement:
            name = requirement["name"]
            expected = requirement["value"]
            actual = outputs.get(name)
            if actual != expected:
                raise BudgetContractError(
                    f"plan output {name}={actual!r} does not match required {expected!r}"
                )
    return {
        "workflow": workflow,
        "kind": kind,
        "plan_budget_minutes": budget_minutes,
        "plan_job_timeout_minutes": job_timeout_minutes,
        "budget_minutes": budget_minutes,
        "job_timeout_minutes": job_timeout_minutes,
        "budget_source": "plan",
        "budget_reasons": reasons,
    }


def resolve_dispatch_budget(
    manifest: dict,
    workflow: str,
    outputs: dict[str, str],
    manual_minutes: object,
) -> dict:
    """Validate the plan and apply an optional dispatch duration override."""
    workflow, config = workflow_config(manifest, workflow)
    plan = validate_plan_budget(
        manifest, workflow, outputs, require_active=False
    )
    raw_manual = "" if manual_minutes is None else str(manual_minutes).strip()
    if raw_manual:
        budget_minutes = parse_int(raw_manual, config["manual_input"])
        manual_max = config["manual_max_minutes"]
        if budget_minutes > manual_max:
            raise BudgetContractError(
                f"{config['manual_input']}={budget_minutes} exceeds manual maximum "
                f"{manual_max}"
            )
        source = "dispatch-input"
        reasons = (
            f"{plan['budget_reasons']}; dispatch input {config['manual_input']}="
            f"{budget_minutes}m over plan {plan['plan_budget_minutes']}m"
        )
    else:
        budget_minutes = plan["plan_budget_minutes"]
        source = "plan"
        reasons = plan["budget_reasons"]
    job_timeout_minutes = budget_minutes + manifest["budgets"]["setup_minutes"]
    return {
        "workflow": workflow,
        "kind": plan["kind"],
        "plan_budget_minutes": plan["plan_budget_minutes"],
        "plan_job_timeout_minutes": plan["plan_job_timeout_minutes"],
        "budget_minutes": budget_minutes,
        "job_timeout_minutes": job_timeout_minutes,
        "budget_source": source,
        "budget_reasons": reasons,
    }


def format_outputs(result: dict) -> str:
    kind = result["kind"]
    lines = [
        f"budget_{kind}={result['budget_minutes']}",
        f"job_timeout_{kind}={result['job_timeout_minutes']}",
        f"budget_source={result['budget_source']}",
        f"budget_reasons={result['budget_reasons']}",
        f"plan_budget_minutes={result['plan_budget_minutes']}",
        f"plan_job_timeout_minutes={result['plan_job_timeout_minutes']}",
    ]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Validate workflow budget plans")
    parser.add_argument("--manifest", default=str(MANIFEST_PATH))
    parser.add_argument("--workflow", required=True)
    parser.add_argument("--mode", choices=("plan", "dispatch"), required=True)
    parser.add_argument("--plan-outputs", required=True)
    parser.add_argument("--manual-minutes", default="")
    args = parser.parse_args(argv)
    try:
        manifest = load_manifest(args.manifest)
        outputs = parse_plan_outputs_file(args.plan_outputs)
        if args.mode == "plan":
            result = validate_plan_budget(manifest, args.workflow, outputs)
        else:
            result = resolve_dispatch_budget(
                manifest, args.workflow, outputs, args.manual_minutes
            )
    except BudgetContractError as problem:
        print(f"workflow_budget: {problem}", file=sys.stderr)
        return 2
    print(format_outputs(result))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
