#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/ci_gate.py."""

from __future__ import annotations

import contextlib
import copy
import importlib.util
import io
import json
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GATE = Path(__file__).resolve().parent / "ci_gate.py"

spec = importlib.util.spec_from_file_location("ci_gate", GATE)
assert spec is not None and spec.loader is not None
ci_gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ci_gate)

RUN_ID = 100
HEAD_SHA = "0123456789abcdef0123456789abcdef01234567"
BASE_SHA = "fedcba9876543210fedcba9876543210fedcba98"
PR_NUMBER = 108


def manifest() -> dict:
    return copy.deepcopy(ci_gate.load_manifest(ROOT / ".github" / "ci_manifest.json"))


def make_jobs(
    active_manifest: dict,
    build_required: bool,
    overrides: dict[str, tuple[str, str]] | None = None,
    omit: set[str] | None = None,
) -> list[dict]:
    overrides = overrides or {}
    omissions = omit or set()
    jobs: list[dict] = []

    def add(name: str, status: str = "completed", conclusion: str = "success") -> None:
        if name in omissions:
            return
        if name in overrides:
            status, conclusion = overrides[name]
        jobs.append(
            {
                "id": len(jobs) + 1,
                "name": name,
                "status": status,
                "conclusion": conclusion,
            }
        )

    for entry in active_manifest["jobs"]["always"]:
        add(entry["name"])
    for entry in active_manifest["jobs"]["conditional"]:
        add(entry["name"])
    if build_required:
        for entry in active_manifest["jobs"]["build"]:
            add(entry["name"])
    else:
        add("matrix.name", "completed", "skipped")
        add("matrix.name", "completed", "skipped")
        add("ARM64 NEON (GCC 16)", "completed", "skipped")
    add("CI gate", "in_progress", "")
    return jobs


def plan_for(active_manifest: dict, changed: list[str], labels: list[str]) -> dict:
    return ci_gate.compute_plan(active_manifest, changed, labels, event="pull_request")


def executed_for(plan: dict) -> dict:
    if plan["full"]:
        return ci_gate.parse_executed_plan("__all__", "true")
    suites = "|".join(plan["suites"])
    return ci_gate.parse_executed_plan(suites, "true" if plan["run_build"] else "false")


def evaluate(
    active_manifest: dict,
    *,
    changed: list[str],
    labels: list[str],
    live_labels: list[str] | None = None,
    executed: dict | None = None,
    jobs: list[dict] | None = None,
    run_info: dict | None = None,
    pr_info: dict | None = None,
    newer_runs: list[dict] | None = None,
    external_status: dict | None = None,
    extra_reasons: list[str] | None = None,
) -> dict:
    trusted = plan_for(active_manifest, changed, labels)
    live = plan_for(active_manifest, changed, labels if live_labels is None else live_labels)
    executed_plan = executed_for(trusted) if executed is None else executed
    run = {
        "id": RUN_ID,
        "head_sha": HEAD_SHA,
        "event": "pull_request",
        "path": ".github/workflows/ci.yml",
    }
    if run_info is not None:
        run = run_info
    pr = {"number": PR_NUMBER, "head": {"sha": HEAD_SHA}}
    if pr_info is not None:
        pr = pr_info
    build_required = bool(trusted["run_build"] or live["run_build"] or executed_plan["run_build"])
    job_list = make_jobs(active_manifest, build_required) if jobs is None else jobs
    return ci_gate.evaluate_gate(
        active_manifest,
        event="pull_request",
        run_id=RUN_ID,
        pr_number=PR_NUMBER,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        executed_plan=executed_plan,
        trusted_plan=trusted,
        live_plan=live,
        run_info=run,
        pr_info=pr,
        jobs=job_list,
        newer_runs=newer_runs,
        external_status=external_status,
        extra_reasons=extra_reasons,
    )


DOC_LABELS = ["type: docs", "area: docs"]
BUILD_LABELS = ["type: feature", "area: parser"]


class FakeClient:
    def __init__(
        self,
        active_manifest: dict | None = None,
        *,
        base_manifest: str | None | object = "default",
        files: list[str] | None = None,
        label_sequence: list[list[str]] | None = None,
        jobs: list[dict] | None = None,
        runs: list[dict] | None = None,
        checks: list[dict] | None = None,
        compare_files: list[str] | None = None,
        run_event: str = "pull_request",
        run_error: bool = False,
    ) -> None:
        self.active_manifest = manifest() if active_manifest is None else active_manifest
        if base_manifest == "default":
            self.base_manifest = json.dumps(self.active_manifest)
        else:
            self.base_manifest = base_manifest
        self.files = files or ["docs/usage.md"]
        self.label_sequence = list(label_sequence or [["type: docs", "area: docs"]])
        self.jobs = jobs or make_jobs(self.active_manifest, False)
        self.runs = runs or []
        self.checks = checks or []
        self.compare_files = compare_files or []
        self.run_event = run_event
        self.run_error = run_error

    def get_file_content(self, path: str, ref: str) -> str | None:
        return self.base_manifest

    def get_pull(self, pr_number: int) -> dict:
        return {"number": pr_number, "head": {"sha": HEAD_SHA}}

    def get_pull_files(self, pr_number: int) -> list:
        return [{"filename": item} for item in self.files]

    def get_compare_files(self, base_sha: str, head_sha: str) -> list:
        return list(self.compare_files)

    def get_live_labels(self, pr_number: int) -> list:
        if not self.label_sequence:
            return ["type: docs", "area: docs"]
        if len(self.label_sequence) == 1:
            return list(self.label_sequence[0])
        return list(self.label_sequence.pop(0))

    def get_run(self, run_id: int) -> dict:
        if self.run_error:
            raise ci_gate.ApiError("simulated API failure")
        return {
            "id": run_id,
            "head_sha": HEAD_SHA,
            "event": self.run_event,
            "path": ".github/workflows/ci.yml",
        }

    def get_run_jobs(self, run_id: int) -> list:
        return self.jobs

    def get_workflow_runs(self, workflow: str, event: str | None = None) -> list:
        return self.runs

    def get_check_runs(self, head_sha: str) -> list:
        return self.checks


def run_gate(
    client: FakeClient,
    *,
    executed_labels: str,
    executed_run_build: str,
    local_manifest_text: str | None = None,
) -> dict:
    return ci_gate.run_gate(
        client,
        repo="wilkolbrzym/reflect",
        run_id=RUN_ID,
        pr_number=PR_NUMBER,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        event="pull_request",
        executed_labels=executed_labels,
        executed_run_build=executed_run_build,
        local_manifest_text=local_manifest_text,
        include_external=True,
    )


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect_reason(label: str, summary: dict, expected: str) -> None:
        check(
            not summary.get("ok"),
            f"{label}: expected gate to fail, got {summary.get('reasons')!r}",
        )
        check(
            any(expected in reason for reason in summary.get("reasons", [])),
            f"{label}: expected reason containing {expected!r}, got {summary.get('reasons')!r}",
        )

    # Manifest validation and drift detection.
    base_manifest = manifest()
    check(ci_gate.validate_manifest(copy.deepcopy(base_manifest)) == base_manifest, "manifest validates")
    check(ci_gate.manifest_digest(base_manifest) == ci_gate.manifest_digest(copy.deepcopy(base_manifest)), "manifest digest stable")

    drift_cases = []
    bad = copy.deepcopy(base_manifest)
    bad["schema_version"] = 2
    drift_cases.append(("schema drift", bad, "schema_version"))
    bad = copy.deepcopy(base_manifest)
    bad["jobs"]["always"][1]["key"] = bad["jobs"]["always"][0]["key"]
    drift_cases.append(("duplicate job key", bad, "duplicate job key"))
    bad = copy.deepcopy(base_manifest)
    bad["jobs"]["gate"]["name"] = "Old gate"
    drift_cases.append(("gate context drift", bad, "jobs.gate.name"))
    bad = copy.deepcopy(base_manifest)
    bad["gate"]["rejected_conclusions"].remove("neutral")
    drift_cases.append(("rejected conclusion drift", bad, "rejected_conclusions missing: neutral"))
    bad = copy.deepcopy(base_manifest)
    bad["full_triggers"].append("missing/trigger.txt")
    drift_cases.append(("full trigger drift", bad, "full trigger has no full path rule"))
    bad = copy.deepcopy(base_manifest)
    bad["paths"][0]["scope"] = "unknown"
    drift_cases.append(("scope drift", bad, "unknown scope"))
    bad = copy.deepcopy(base_manifest)
    bad["labels"]["area_suites"]["area: parser"] = ["parser"]
    bad["labels"]["area_suites"]["Area: Parser"] = ["parser"]
    drift_cases.append(("label case drift", bad, "label must be normalized"))
    for label, candidate, expected in drift_cases:
        try:
            ci_gate.validate_manifest(candidate)
        except ci_gate.ManifestError as problem:
            check(expected in str(problem), f"{label}: expected {expected!r}, got {problem}")
        else:
            check(False, f"{label}: expected ManifestError")

    # Planner: docs, targeted build, full triggers, labels, scope, empty diff.
    docs_plan = plan_for(base_manifest, ["docs/usage.md"], DOC_LABELS)
    check(docs_plan["run_build"] is False, "docs plan must not build")
    check(docs_plan["selection"] == "none", "docs selection is none")
    check(docs_plan["scope"] == "docs", "docs scope")
    check(docs_plan["missing_mandatory"] == [], "docs labels complete")

    patch_plan = plan_for(base_manifest, ["src/formats/json/patch.cppm"], BUILD_LABELS)
    check(patch_plan["run_build"] is True, "source plan builds")
    check(patch_plan["full"] is False, "source plan targeted")
    check({"patch", "style", "architecture"} <= set(patch_plan["suites"]), "source suites")
    check(patch_plan["scope"] == "core", "source scope")
    check(patch_plan["selection"] == "targeted", "source selection")

    ci_plan = plan_for(base_manifest, ["scripts/ci/ci_gate.py"], ["type: ci", "area: ci"])
    check(ci_plan["full"] is True, "CI change full suite")
    check(ci_plan["scope"] == "ci", "CI change scope")
    check(ci_plan["run_build"] is True, "CI change builds")

    manifest_plan = plan_for(
        base_manifest,
        [".github/ci_manifest.json"],
        ["type: ci", "area: ci"],
    )
    check(manifest_plan["full"] is True, "manifest change full suite")

    docs_with_area = plan_for(base_manifest, ["docs/usage.md"], ["type: docs", "area: parser"])
    check(docs_with_area["run_build"] is True, "area label adds build")
    check({"lexer", "parser", "style", "architecture"} <= set(docs_with_area["suites"]), "area label suites")

    full_label = plan_for(base_manifest, ["docs/usage.md"], ["needs tests"])
    check(full_label["full"] is True, "needs tests full suite")
    check(full_label["scope"] == "docs", "label full keeps path scope")

    mixed_scope = plan_for(
        base_manifest,
        ["docs/usage.md", "tests/patch/test_patch.cpp"],
        DOC_LABELS,
    )
    check(mixed_scope["scope"] == "tests", "scope precedence picks tests over docs")

    empty_plan = plan_for(base_manifest, [], DOC_LABELS)
    check(empty_plan["full"] is True and empty_plan["run_build"] is True, "empty diff fails closed full")

    push_docs = ci_gate.compute_plan(
        base_manifest,
        ["docs/usage.md"],
        [],
        event="push",
    )
    check(push_docs["run_build"] is False and push_docs["full"] is False, "push docs plan targeted")
    check(push_docs["missing_mandatory"] == [], "push does not require PR labels")
    push_marker = ci_gate.compute_plan(
        base_manifest,
        ["__all__"],
        [],
        event="push",
    )
    check(push_marker["full"] is True and push_marker["run_build"] is True, "push full marker")

    conflict_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        ["type: docs", "area: docs", "do not merge", "merge: squash", "merge: rebase"],
    )
    check(conflict_plan["merge_policy"] == "conflict", "merge conflict policy")
    check(conflict_plan["hold_merge"] is True, "hold merge flag")
    check(conflict_plan["merge_when_green"] is False, "hold suppresses merge when green")

    missing_plan = plan_for(base_manifest, ["docs/usage.md"], [])
    check(missing_plan["missing_mandatory"] == ["type:", "area:"], "missing mandatory labels")

    external_plan = plan_for(base_manifest, ["docs/usage.md"], DOC_LABELS + ["codeql"])
    check(external_plan["external_requirements"] == ["codeql"], "external requirement recorded")

    # Executed plan parsing.
    parsed_full = ci_gate.parse_executed_plan("__all__", "true")
    check(parsed_full["full"] is True and parsed_full["run_build"] is True, "parse full plan")
    parsed_no_build = ci_gate.parse_executed_plan("", "false")
    check(parsed_no_build["run_build"] is False and parsed_no_build["suites"] == [], "parse no-build plan")
    for labels_text, build_text, expected in (
        ("", "true", "no suite labels"),
        ("parser", "false", "no-build plan has suite labels"),
        ("__all__", "false", "full plan must require build"),
        ("parser", "", "must be true or false"),
    ):
        try:
            ci_gate.parse_executed_plan(labels_text, build_text)
        except ci_gate.PlanError as problem:
            check(expected in str(problem), f"parse invalid {labels_text!r}/{build_text!r}: {problem}")
        else:
            check(False, f"parse invalid {labels_text!r}/{build_text!r}: expected PlanError")

    coverage = ci_gate.coverage_missing(
        {"full": False, "run_build": True, "suites": ["parser"]},
        {"full": False, "run_build": True, "suites": ["parser", "lexer", "style"]},
    )
    check(coverage == ["suite:lexer", "suite:style"], f"coverage missing suites: {coverage}")

    # Green docs-only run.
    green = evaluate(base_manifest, changed=["docs/usage.md"], labels=DOC_LABELS)
    check(green["ok"] is True and green["reasons"] == [], f"green docs gate: {green['reasons']!r}")
    check(green["jobs"]["build_required"] is False, "green docs expects no build")
    check(green["labels"]["merge_policy"] == "squash", "default merge policy")
    summary_text = ci_gate.format_summary(green)
    check("Result: PASS" in summary_text, "summary output includes PASS")

    # Green targeted build and full build runs.
    push_run = {
        "id": RUN_ID,
        "head_sha": HEAD_SHA,
        "event": "push",
        "path": ".github/workflows/ci.yml",
    }
    push_summary = ci_gate.evaluate_gate(
        base_manifest,
        event="push",
        run_id=RUN_ID,
        pr_number=None,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        executed_plan=ci_gate.parse_executed_plan("", "false"),
        trusted_plan=push_docs,
        live_plan=push_docs,
        run_info=push_run,
        pr_info=None,
        jobs=make_jobs(base_manifest, False),
        newer_runs=[],
    )
    check(push_summary["ok"] is True, f"green push gate: {push_summary['reasons']!r}")

    green_build = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
    )
    check(green_build["ok"] is True, f"green build gate: {green_build['reasons']!r}")
    check(green_build["jobs"]["build_required"] is True, "green build expects build")
    green_full = evaluate(
        base_manifest,
        changed=["scripts/ci/ci_gate.py"],
        labels=["type: ci", "area: ci"],
    )
    check(green_full["ok"] is True, f"green full gate: {green_full['reasons']!r}")

    # Failing and non-success job conclusions.
    failing_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"Clang 23": ("completed", "failure")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=failing_jobs,
    )
    expect_reason("failing job", expr, "job:test-clang-debug:failure")

    cancelled_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"GCC 16 ASan+UBSan": ("completed", "cancelled")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=cancelled_jobs,
    )
    expect_reason("cancelled job", expr, "job:sanitize-gcc-asan-ubsan:cancelled")

    skipped_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"GCC 16": ("completed", "skipped")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=skipped_jobs,
    )
    expect_reason("skipped required job", expr, "job:test-gcc-debug:skipped")

    neutral_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"ARM64 NEON (GCC 16)": ("completed", "neutral")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=neutral_jobs,
    )
    expect_reason("neutral job", expr, "job:arm64-gcc-debug:neutral")

    timed_out_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"Style and architecture": ("completed", "timed_out")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=timed_out_jobs,
    )
    expect_reason("timed out job", expr, "job:style:timed_out")

    missing_jobs = make_jobs(base_manifest, True, omit={"Style and architecture"})
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=missing_jobs,
    )
    expect_reason("missing job", expr, "job:style:missing")

    pending_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"Style and architecture": ("in_progress", "")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=pending_jobs,
    )
    expect_reason("pending job", expr, "job:style:pending")

    action_required_jobs = make_jobs(
        base_manifest,
        True,
        overrides={"Select relevant tests": ("completed", "action_required")},
    )
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        jobs=action_required_jobs,
    )
    expect_reason("action required job", expr, "job:plan:action_required")

    # Unexpected build job when no build was planned.
    unexpected_jobs = make_jobs(base_manifest, False) + [
        {
            "id": 99,
            "name": "GCC 16",
            "status": "completed",
            "conclusion": "success",
        }
    ]
    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        jobs=unexpected_jobs,
    )
    expect_reason("unexpected build job", expr, "unexpected-build-job:test-gcc-debug:success")

    # Unexpected workflow job not defined in the manifest.
    unexpected_name_jobs = make_jobs(base_manifest, False) + [
        {
            "id": 100,
            "name": "Mystery job",
            "status": "completed",
            "conclusion": "success",
        }
    ]
    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        jobs=unexpected_name_jobs,
    )
    expect_reason("unexpected job", expr, "unexpected-job:Mystery job")

    # PR narrowing: trusted full plan cannot be narrowed by the executed plan.
    narrowed_executed = ci_gate.parse_executed_plan("parser", "true")
    narrow_jobs = make_jobs(base_manifest, True)
    expr = evaluate(
        base_manifest,
        changed=["scripts/ci/ci_gate.py"],
        labels=["type: ci", "area: ci"],
        executed=narrowed_executed,
        jobs=narrow_jobs,
    )
    expect_reason("PR narrowing", expr, "coverage-regression:full-suite")

    narrow_no_build = ci_gate.parse_executed_plan("", "false")
    expr = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS,
        executed=narrow_no_build,
        jobs=make_jobs(base_manifest, True),
    )
    expect_reason("PR drops build", expr, "coverage-regression:run_build")
    expect_reason("PR drops suites", expr, "coverage-regression:suite:")

    # Stale plan: live labels require more coverage than was executed.
    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        live_labels=DOC_LABELS + ["area: parser"],
        jobs=make_jobs(base_manifest, True),
    )
    expect_reason("stale labels", expr, "stale-plan:run_build")
    expect_reason("stale suites", expr, "stale-plan:suite:lexer")

    # Policy labels: hold, merge conflict, missing mandatory labels.
    hold = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["do not merge"],
    )
    expect_reason("do not merge", hold, "policy:hold")

    hold_merge_green = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["do not merge", "merge when green"],
    )
    expect_reason("do not merge overrides merge when green", hold_merge_green, "policy:hold")

    merge_instruction = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["merge when green"],
    )
    check(merge_instruction["ok"] is True, "merge when green does not bypass or fail")

    merge_conflict = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["merge: squash", "merge: merge commit"],
    )
    expect_reason("merge conflict", merge_conflict, "policy:merge-conflict")

    unsupported_merge = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["merge: custom"],
    )
    expect_reason("unsupported merge label", unsupported_merge, "policy:merge-unsupported:merge: custom")

    missing_labels = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=["type: docs"],
    )
    expect_reason("missing area label", missing_labels, "policy:labels:area:")

    missing_type = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=["area: docs"],
    )
    expect_reason("missing type label", missing_type, "policy:labels:type:")

    # Exact head, run identity, and superseded run checks.
    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        pr_info={"number": PR_NUMBER, "head": {"sha": "otherownersha"}},
    )
    expect_reason("PR head mismatch", expr, "head-mismatch:pr-head")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        run_info={
            "id": RUN_ID,
            "head_sha": "differentrunsha",
            "event": "pull_request",
            "path": ".github/workflows/ci.yml",
        },
    )
    expect_reason("run head mismatch", expr, "run-mismatch:head-sha")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        run_info={
            "id": RUN_ID,
            "head_sha": HEAD_SHA,
            "event": "push",
            "path": ".github/workflows/ci.yml",
        },
    )
    expect_reason("run event mismatch", expr, "run-mismatch:event")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        run_info={
            "id": RUN_ID + 1,
            "head_sha": HEAD_SHA,
            "event": "pull_request",
            "path": ".github/workflows/ci.yml",
        },
    )
    expect_reason("run id mismatch", expr, "run-mismatch:id")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        newer_runs=[{"id": RUN_ID + 5, "head_sha": HEAD_SHA}],
    )
    expect_reason("superseded run", expr, "superseded-run:105")

    # External requirement gating.
    codeql_labels = DOC_LABELS + ["codeql"]
    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=codeql_labels,
        external_status={},
    )
    expect_reason("external missing", expr, "external:codeql:missing")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=codeql_labels,
        external_status={"codeql": {"ok": False, "reason": "Analyze (c-cpp):pending"}},
    )
    expect_reason("external pending", expr, "external:codeql:Analyze (c-cpp):pending")

    expr = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=codeql_labels,
        external_status={"codeql": {"ok": True, "reason": "ok"}},
    )
    check(expr["ok"] is True, f"external success gate: {expr['reasons']!r}")

    # External status resolution from mocked API responses.
    class ExternalClient:
        def __init__(self, checks: list[dict], runs: list[dict]) -> None:
            self._checks = checks
            self._runs = runs

        def get_check_runs(self, head_sha: str) -> list:
            return self._checks

        def get_workflow_runs(self, workflow: str, event: str | None = None) -> list:
            return self._runs

    checks = [
        {"id": 1, "name": "Analyze (actions)", "status": "completed", "conclusion": "success", "head_sha": HEAD_SHA},
        {"id": 2, "name": "Analyze (c-cpp)", "status": "completed", "conclusion": "success", "head_sha": HEAD_SHA},
        {"id": 3, "name": "Analyze (python)", "status": "completed", "conclusion": "success", "head_sha": HEAD_SHA},
    ]
    statuses = ci_gate.resolve_external_status(
        ExternalClient(checks, []),
        base_manifest,
        ["codeql"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(statuses["codeql"]["ok"] is True, f"codeql checks success: {statuses}")
    statuses = ci_gate.resolve_external_status(
        ExternalClient(checks[:2], []),
        base_manifest,
        ["codeql"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(not statuses["codeql"]["ok"] and "missing" in statuses["codeql"]["reason"], f"codeql missing check: {statuses}")
    pending_checks = copy.deepcopy(checks)
    pending_checks[0]["status"] = "in_progress"
    pending_checks[0]["conclusion"] = ""
    statuses = ci_gate.resolve_external_status(
        ExternalClient(pending_checks, []),
        base_manifest,
        ["codeql"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(not statuses["codeql"]["ok"] and "pending" in statuses["codeql"]["reason"], f"codeql pending check: {statuses}")

    fuzz_runs = [
        {
            "id": 10,
            "head_sha": HEAD_SHA,
            "status": "completed",
            "conclusion": "success",
            "pull_requests": [{"number": PR_NUMBER}],
        }
    ]
    statuses = ci_gate.resolve_external_status(
        ExternalClient([], fuzz_runs),
        base_manifest,
        ["needs fuzzing"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(statuses["needs fuzzing"]["ok"] is True, f"fuzz workflow success: {statuses}")
    failed_fuzz = copy.deepcopy(fuzz_runs)
    failed_fuzz[0]["conclusion"] = "cancelled"
    statuses = ci_gate.resolve_external_status(
        ExternalClient([], failed_fuzz),
        base_manifest,
        ["needs fuzzing"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(not statuses["needs fuzzing"]["ok"] and "cancelled" in statuses["needs fuzzing"]["reason"], f"fuzz cancelled: {statuses}")

    # Newer run filtering.
    newer = ci_gate.filter_newer_runs(
        [
            {"id": RUN_ID, "head_sha": HEAD_SHA, "pull_requests": [{"number": PR_NUMBER}]},
            {"id": RUN_ID + 1, "head_sha": HEAD_SHA, "pull_requests": [{"number": PR_NUMBER}]},
            {"id": RUN_ID + 2, "head_sha": HEAD_SHA, "pull_requests": [{"number": 999}]},
            {"id": RUN_ID + 3, "head_sha": "other", "pull_requests": [{"number": PR_NUMBER}]},
            {"id": RUN_ID - 1, "head_sha": HEAD_SHA, "pull_requests": [{"number": PR_NUMBER}]},
        ],
        RUN_ID,
        HEAD_SHA,
        PR_NUMBER,
    )
    check([run["id"] for run in newer] == [RUN_ID + 1], f"newer run filter: {newer}")

    # Mocked API orchestration: green, stale labels, narrowing, manifest drift,
    # bootstrap manifest, and API failure.
    green_client = FakeClient()
    result = run_gate(green_client, executed_labels="", executed_run_build="false")
    check(result["ok"] is True, f"run_gate green: {result.get('reasons')}")
    check(result.get("manifest", {}).get("source") == "base", f"run_gate manifest source: {result.get('manifest')}")

    stale_client = FakeClient(
        label_sequence=[DOC_LABELS, DOC_LABELS + ["area: parser"]],
        jobs=make_jobs(base_manifest, True),
    )
    result = run_gate(stale_client, executed_labels="", executed_run_build="false")
    expect_reason("run_gate stale labels", result, "stale-plan:")

    narrow_files = FakeClient(files=["scripts/ci/ci_gate.py"])
    narrow_jobs = make_jobs(base_manifest, True)
    narrow_client = FakeClient(
        files=["scripts/ci/ci_gate.py"],
        label_sequence=[["type: ci", "area: ci"]],
        jobs=narrow_jobs,
    )
    result = run_gate(narrow_client, executed_labels="parser", executed_run_build="true")
    expect_reason("run_gate PR narrowing", result, "coverage-regression:full-suite")

    drift_manifest = copy.deepcopy(base_manifest)
    drift_manifest["jobs"]["always"][0]["name"] = "Select old tests"
    drift_client = FakeClient(base_manifest=json.dumps(drift_manifest))
    result = run_gate(
        drift_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    expect_reason("run_gate manifest drift", result, "job:plan:missing")
    check(result.get("manifest", {}).get("source") == "base", "run_gate base manifest wins over local")

    bootstrap_client = FakeClient(base_manifest=None)
    result = run_gate(
        bootstrap_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    check(result["ok"] is True, f"run_gate bootstrap manifest: {result.get('reasons')}")
    check(result.get("manifest", {}).get("bootstrap") is True, "run_gate bootstrap flag")

    push_client = FakeClient(
        compare_files=["docs/usage.md"],
        jobs=make_jobs(base_manifest, False),
        run_event="push",
    )
    result = ci_gate.run_gate(
        push_client,
        repo="wilkolbrzym/reflect",
        run_id=RUN_ID,
        pr_number=None,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        event="push",
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    check(result["ok"] is True, f"run_gate push green: {result.get('reasons')}")

    error_client = FakeClient(run_error=True)
    result = run_gate(error_client, executed_labels="", executed_run_build="false")
    expect_reason("run_gate API failure", result, "api-error:")

    invalid_manifest_client = FakeClient(base_manifest='{"schema_version": 2}')
    result = run_gate(
        invalid_manifest_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    expect_reason("run_gate invalid base manifest", result, "manifest-invalid:")

    invalid_plan_client = FakeClient()
    result = run_gate(invalid_plan_client, executed_labels="", executed_run_build="true")
    expect_reason("run_gate invalid executed plan", result, "plan-invalid:")

    # External requirement through run_gate with mocked checks.
    external_client = FakeClient(
        label_sequence=[DOC_LABELS + ["codeql"]],
        checks=checks,
    )
    result = run_gate(external_client, executed_labels="", executed_run_build="false")
    check(result["ok"] is True, f"run_gate external codeql success: {result.get('reasons')}")

    # CLI missing configuration fails closed with machine-readable JSON.
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = ci_gate.main(
            [
                "--repo",
                "",
                "--token",
                "",
                "--run-id",
                "1",
                "--head-sha",
                HEAD_SHA,
                "--local-manifest",
                str(ROOT / ".github" / "ci_manifest.json"),
            ]
        )
    check(code == 1, f"CLI missing config exit code: {code}")
    payload = json.loads(stdout.getvalue())
    check(payload["ok"] is False and "config:missing:" in payload["reasons"][0], f"CLI missing config output: {payload}")

    # Summary formatting includes failure reasons.
    failure_text = ci_gate.format_summary(hold)
    check("Result: FAIL" in failure_text, "failure summary text")

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"ci_gate self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"ci_gate self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
