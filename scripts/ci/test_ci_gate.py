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


def budget_for_plan(active_manifest: dict, plan: dict) -> dict:
    expected = ci_gate.compute_expected_budget(active_manifest, plan)
    reasons = (
        f"scope={expected['scope']}; selection={expected['selection']}"
    )
    return {
        "scope": expected["scope"],
        "selection": expected["selection"],
        "budget_row": expected["budget_row"],
        "budgets": expected["budgets"],
        "budget_reasons": reasons,
        "job_timeout_minutes": expected["job_timeout_minutes"],
    }


def evaluate(
    active_manifest: dict,
    *,
    changed: list[str],
    labels: list[str],
    live_labels: list[str] | None = None,
    executed: dict | None = None,
    executed_budget: dict | None = None,
    omit_budget: bool = False,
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
    if omit_budget:
        budget = None
    elif executed_budget is None:
        budget = budget_for_plan(active_manifest, live)
    else:
        budget = executed_budget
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
        executed_budget=budget,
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
    executed_budget: dict | None = None,
) -> dict:
    if executed_budget is None:
        initial_labels = (
            list(client.label_sequence[0])
            if client.label_sequence
            else ["type: docs", "area: docs"]
        )
        event = client.run_event
        files = client.files if event == "pull_request" else client.compare_files
        plan = ci_gate.compute_plan(
            client.active_manifest, files, initial_labels, event=event
        )
        executed_budget = budget_for_plan(client.active_manifest, plan)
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
        executed_scope=executed_budget["scope"],
        executed_selection=executed_budget["selection"],
        executed_budget_row=executed_budget["budget_row"],
        executed_budgets=json.dumps(executed_budget["budgets"], separators=(",", ":")),
        executed_budget_reasons=executed_budget["budget_reasons"],
        executed_job_timeouts=json.dumps(
            executed_budget["job_timeout_minutes"], separators=(",", ":")
        ),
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

    legacy_token_manifest = copy.deepcopy(base_manifest)
    legacy_token_manifest["automerge"].pop("update_token_env")
    try:
        ci_gate.validate_manifest(copy.deepcopy(legacy_token_manifest))
    except ci_gate.ManifestError as problem:
        check(
            "automerge missing keys: update_token_env" in str(problem),
            f"local manifest missing update token env fails strict validation: {problem}",
        )
    else:
        check(False, "local manifest missing update token env must fail strict validation")
    check(
        ci_gate.validate_manifest(
            copy.deepcopy(legacy_token_manifest),
            require_workflow_contracts=False,
        )
        == legacy_token_manifest,
        "legacy trusted base manifest without update token env validates",
    )
    bad_token_manifest = copy.deepcopy(base_manifest)
    bad_token_manifest["automerge"]["update_token_env"] = "OTHER_UPDATE_TOKEN"
    try:
        ci_gate.validate_manifest(
            copy.deepcopy(bad_token_manifest),
            require_workflow_contracts=False,
        )
    except ci_gate.ManifestError as problem:
        check(
            "automerge.update_token_env must be AUTOMERGE_UPDATE_TOKEN" in str(problem),
            f"malformed legacy update token env fails: {problem}",
        )
    else:
        check(False, "malformed legacy update token env must fail")

    trusted_manifest, trusted_info = ci_gate.load_trusted_manifest(
        FakeClient(base_manifest=json.dumps(legacy_token_manifest)),
        BASE_SHA,
        local_manifest_text=json.dumps(base_manifest),
    )
    check(
        trusted_info.get("source") == "base" and trusted_info.get("bootstrap") is False,
        f"trusted base manifest metadata: {trusted_info}",
    )
    check(
        "update_token_env" not in trusted_manifest["automerge"],
        "trusted base manifest remains unchanged",
    )

    old_budget_manifest = copy.deepcopy(base_manifest)
    old_budget_manifest["budgets"]["rows"]["core-targeted"]["normal"] = 30
    merged_budget, budget_source = ci_gate.load_budget_override(
        old_budget_manifest, json.dumps(base_manifest), None
    )
    check(budget_source == "local", "budget calibration uses checked-out manifest")
    check(
        merged_budget["budgets"]["rows"]["core-targeted"]["normal"] == 10,
        "budget calibration keeps checked-out row values",
    )
    fallback_budget, fallback_source = ci_gate.load_budget_override(
        old_budget_manifest, "{bad", None
    )
    check(fallback_source == "base", "malformed local manifest falls back to base budget")
    check(
        fallback_budget["budgets"]["rows"]["core-targeted"]["normal"] == 30,
        "base budget fallback keeps trusted values",
    )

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
    bad = copy.deepcopy(base_manifest)
    bad["labels"]["suite_labels"]["Needs Reflectsan"] = ["sanitize"]
    drift_cases.append(
        ("suite label case drift", bad, "labels.suite_labels label must be normalized")
    )
    bad = copy.deepcopy(base_manifest)
    bad["labels"]["format_suites"]["Format: Json"] = ["parser"]
    drift_cases.append(
        ("format label case drift", bad, "labels.format_suites label must be normalized")
    )
    bad = copy.deepcopy(base_manifest)
    bad["labels"]["engine_contract_suites"] = "format"
    drift_cases.append(
        ("engine contract suites shape", bad, "labels.engine_contract_suites must be a list")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"].pop("workflows")
    drift_cases.append(
        ("missing workflow contracts", bad, "budgets.workflows must be an object")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["workflows"]["stress"]["manual_max_minutes"] = 30
    drift_cases.append(
        ("workflow manual max drift", bad, "manual_max_minutes must be >=")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["floors"]["normal"] = 70
    drift_cases.append(("budget floor ceiling drift", bad, "floor exceeds ceiling"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["rows"]["targeted"].pop("fuzz")
    drift_cases.append(("budget row kind drift", bad, "missing kinds: fuzz"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["rows"]["targeted"]["normal"] = 4
    drift_cases.append(("budget row bounds drift", bad, "outside bounds"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["priority_bonus"].pop("stress")
    drift_cases.append(("budget bonus drift", bad, "missing kinds: stress"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["bonus_priorities"].append("urgent")
    drift_cases.append(("budget priority drift", bad, "unknown priorities"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["setup_minutes"] = -1
    drift_cases.append(("budget setup drift", bad, "integer >= 0"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["job_timeouts"]["sanitize"] = [["asan"], ["asan"]]
    drift_cases.append(
        ("budget timeout phase duplicate", bad, "repeats kinds across phases")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["job_timeouts"]["sanitize"] = [["asan", "missing"]]
    drift_cases.append(
        ("budget timeout phase kind", bad, "budgets.job_timeouts[sanitize] has unknown kinds")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["job_timeouts"]["sanitize"] = [["asan"], "reflectsan"]
    drift_cases.append(
        ("budget timeout phase shape", bad, "list of kinds or a list of kind lists")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["outputs"].remove("budgets")
    drift_cases.append(("budget output drift", bad, "missing required output: budgets"))
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["gate_outputs"].remove("budget_row")
    drift_cases.append(
        ("budget gate output drift", bad, "gate_outputs missing required output: budget_row")
    )
    bad = copy.deepcopy(base_manifest)
    bad["budgets"]["gate_outputs"].append("missing_output")
    drift_cases.append(("budget gate subset drift", bad, "subset of budgets.outputs"))
    bad = copy.deepcopy(base_manifest)
    bad["automerge"].pop("update_token_env")
    drift_cases.append(
        ("automerge missing update token env", bad, "automerge missing keys: update_token_env")
    )
    bad = copy.deepcopy(base_manifest)
    bad["automerge"]["update_token_env"] = "OTHER_UPDATE_TOKEN"
    drift_cases.append(
        (
            "automerge update token env drift",
            bad,
            "automerge.update_token_env must be AUTOMERGE_UPDATE_TOKEN",
        )
    )
    bad = copy.deepcopy(base_manifest)
    bad["scope_order"].remove("docs-only")
    drift_cases.append(("budget scope drift", bad, "missing budget scope: docs-only"))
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
    check(docs_plan["scope"] == "docs-only", "docs scope")
    check(docs_plan["missing_mandatory"] == [], "docs labels complete")

    patch_plan = plan_for(base_manifest, ["src/formats/json/patch.cppm"], BUILD_LABELS)
    check(patch_plan["run_build"] is True, "source plan builds")
    check(patch_plan["full"] is False, "source plan targeted")
    check({"patch", "style", "architecture"} <= set(patch_plan["suites"]), "source suites")
    check(patch_plan["scope"] == "core", "source scope")
    check(patch_plan["selection"] == "targeted", "source selection")

    pointer_plan = plan_for(
        base_manifest,
        ["src/formats/json/pointer.cppm", "tests/pointer/test_pointer.cpp"],
        [],
    )
    check(pointer_plan["run_build"] is True, "pointer plan builds")
    check(pointer_plan["full"] is False, "pointer plan targeted")
    check(
        {"api", "style", "architecture"} <= set(pointer_plan["suites"]),
        "pointer suites",
    )
    check(pointer_plan["scope"] == "core", "pointer scope")

    dom_plan = plan_for(
        base_manifest,
        ["src/formats/json/dom.cppm", "tests/dom/test_dom.cpp"],
        [],
    )
    check(dom_plan["run_build"] is True, "dom plan builds")
    check(dom_plan["full"] is False, "dom plan targeted")
    check(
        {"dom", "parser", "stream", "validate", "style", "architecture"}
        <= set(dom_plan["suites"]),
        "dom suites",
    )
    check(dom_plan["scope"] == "core", "dom scope")

    src_docs_plan = plan_for(
        base_manifest,
        ["src/README.md", "src/simd/README.md"],
        [],
    )
    check(src_docs_plan["run_build"] is False, "src markdown plan must not build")
    check(src_docs_plan["full"] is False, "src markdown plan is targeted")
    check(src_docs_plan["scope"] == "docs-only", "src markdown plan scope")

    for docs_path, label in (
        ("tests/README.md", "tests markdown"),
        ("examples/README.md", "examples markdown"),
    ):
        docs_path_plan = plan_for(base_manifest, [docs_path], [])
        check(docs_path_plan["run_build"] is False, f"{label} plan must not build")
        check(docs_path_plan["full"] is False, f"{label} plan is targeted")
        check(docs_path_plan["selection"] == "none", f"{label} selection is none")
        check(docs_path_plan["scope"] == "docs-only", f"{label} plan scope")
        docs_path_budget = budget_for_plan(base_manifest, docs_path_plan)
        check(
            docs_path_budget["budget_row"] == "docs-only",
            f"{label} budget row",
        )
        check(
            all(value == 0 for value in docs_path_budget["budgets"].values()),
            f"{label} budgets: {docs_path_budget['budgets']}",
        )

    benchmark_docs_plan = plan_for(
        base_manifest,
        ["benchmarks/README.md", "docs/api/json/builder.md"],
        [],
    )
    check(
        benchmark_docs_plan["run_build"] is False,
        "benchmark markdown plan must not build",
    )
    check(
        benchmark_docs_plan["full"] is False,
        "benchmark markdown plan is targeted",
    )
    check(
        benchmark_docs_plan["scope"] == "docs-only",
        "benchmark markdown plan scope",
    )
    benchmark_docs_budget = budget_for_plan(base_manifest, benchmark_docs_plan)
    check(
        benchmark_docs_budget["budget_row"] == "docs-only",
        "benchmark markdown budget row",
    )
    check(
        all(value == 0 for value in benchmark_docs_budget["budgets"].values()),
        f"benchmark markdown budgets: {benchmark_docs_budget['budgets']}",
    )

    benchmark_code_plan = plan_for(
        base_manifest,
        ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
        [],
    )
    check(benchmark_code_plan["run_build"] is True, "benchmark code plan builds")
    check(benchmark_code_plan["full"] is False, "benchmark code plan targeted")
    check(
        benchmark_code_plan["scope"] == "benchmark-only",
        "benchmark code plan scope",
    )
    check(
        set(benchmark_code_plan["suites"]) == {"style", "architecture"},
        f"benchmark code suites: {sorted(benchmark_code_plan['suites'])}",
    )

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

    sanitize_plan = plan_for(
        base_manifest,
        ["src/sanitize/core.cppm", "tests/sanitize/test_sanitize.cpp"],
        ["type: ci", "area: ci"],
    )
    check(sanitize_plan["full"] is False, "sanitize path plan is targeted")
    check(sanitize_plan["run_build"] is True, "sanitize path plan builds")
    check({"sanitize", "style", "architecture"} <= set(sanitize_plan["suites"]), "sanitize suites")
    check(sanitize_plan["scope"] == "core", "sanitize target scope")
    sanitize_budget = budget_for_plan(base_manifest, sanitize_plan)
    check(sanitize_budget["budget_row"] == "core-targeted", "sanitize budget row")
    sanitize_gate = evaluate(
        base_manifest,
        changed=["src/sanitize/core.cppm", "tests/sanitize/test_sanitize.cpp"],
        labels=["type: ci", "area: ci"],
    )
    check(sanitize_gate["ok"] is True, f"sanitize targeted gate: {sanitize_gate['reasons']!r}")

    docs_with_area = plan_for(base_manifest, ["docs/usage.md"], ["type: docs", "area: parser"])
    check(docs_with_area["run_build"] is True, "area label adds build")
    check({"lexer", "parser", "style", "architecture"} <= set(docs_with_area["suites"]), "area label suites")

    area_json_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["area: json"],
    )
    check(area_json_plan["run_build"] is True, "area json label adds build")
    check(area_json_plan["full"] is False, "area json label stays targeted")
    check("lazy_scan" in area_json_plan["suites"], "area json label includes lazy_scan")

    json_umbrella_plan = plan_for(
        base_manifest,
        ["src/formats/json/json.cppm"],
        DOC_LABELS,
    )
    check(json_umbrella_plan["run_build"] is True, "json umbrella builds")
    check("lazy_scan" in json_umbrella_plan["suites"], "json umbrella includes lazy_scan")

    format_json_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["format: json"],
    )
    check(format_json_plan["run_build"] is True, "format json label builds")
    check(format_json_plan["full"] is False, "format json label stays targeted")
    check(
        {"format", "parser", "scanner", "style", "architecture"}
        <= set(format_json_plan["suites"]),
        f"format json suites: {sorted(format_json_plan['suites'])}",
    )
    check(
        "simd" not in format_json_plan["suites"],
        "format json label must not force unrelated suites",
    )
    format_frontend_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["format: test-frontend"],
    )
    check(format_frontend_plan["run_build"] is True, "format test-frontend builds")
    check(format_frontend_plan["full"] is False, "format test-frontend targeted")
    check(
        {"format", "style", "architecture"}
        <= set(format_frontend_plan["suites"]),
        f"format test-frontend suites: {sorted(format_frontend_plan['suites'])}",
    )
    check(
        "parser" not in format_frontend_plan["suites"],
        "format test-frontend must not force JSON suites",
    )

    benchmark_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["needs benchmark"],
    )
    check(benchmark_plan["run_build"] is True, "needs benchmark requires build")
    check(benchmark_plan["full"] is False, "needs benchmark stays targeted")
    check(benchmark_plan["scope"] == "docs-only", "needs benchmark keeps docs scope")
    check(benchmark_plan["selection"] == "targeted", "needs benchmark selection")
    check(benchmark_plan["run_benchmarks"] is True, "needs benchmark records hint")
    check(
        {"perf_dom", "perf_typed", "perf_simd", "style", "architecture"}
        <= set(benchmark_plan["suites"]),
        f"needs benchmark suites: {benchmark_plan['suites']}",
    )
    benchmark_budget = budget_for_plan(base_manifest, benchmark_plan)
    check(benchmark_budget["budget_row"] == "targeted", "needs benchmark docs budget row")
    check(
        benchmark_budget["budgets"]
        == {
            "normal": 5,
            "asan": 10,
            "ubsan": 10,
            "reflectsan": 20,
            "fuzz": 2,
            "stress": 30,
        },
        f"needs benchmark docs budgets: {benchmark_budget['budgets']}",
    )
    benchmark_gate = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["needs benchmark"],
        external_status={"needs benchmark": {"ok": True, "reason": "ok"}},
    )
    check(
        benchmark_gate["ok"] is True,
        f"needs benchmark docs gate: {benchmark_gate['reasons']!r}",
    )

    reflectsan_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["needs reflectsan"],
    )
    check(reflectsan_plan["run_build"] is True, "needs reflectsan requires build")
    check(reflectsan_plan["full"] is False, "needs reflectsan stays targeted")
    check(reflectsan_plan["scope"] == "docs-only", "needs reflectsan keeps docs scope")
    check(reflectsan_plan["selection"] == "targeted", "needs reflectsan selection")
    check(
        {"sanitize", "style", "architecture"} <= set(reflectsan_plan["suites"]),
        f"needs reflectsan suites: {reflectsan_plan['suites']}",
    )
    reflectsan_budget = budget_for_plan(base_manifest, reflectsan_plan)
    check(reflectsan_budget["budget_row"] == "targeted", "needs reflectsan docs budget row")
    check(
        reflectsan_budget["budgets"]["reflectsan"] > 0,
        f"needs reflectsan budget must be positive: {reflectsan_budget['budgets']}",
    )
    check(
        reflectsan_budget["job_timeout_minutes"]["reflectsan"] > 20,
        f"needs reflectsan timeout: {reflectsan_budget['job_timeout_minutes']}",
    )
    reflectsan_gate = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["needs reflectsan"],
    )
    check(
        reflectsan_gate["ok"] is True,
        f"needs reflectsan docs gate: {reflectsan_gate['reasons']!r}",
    )

    framework_plan = plan_for(
        base_manifest,
        ["tests/framework/new_helper.cpp"],
        DOC_LABELS,
    )
    check(framework_plan["run_build"] is True, "new framework path builds")
    check(framework_plan["full"] is True, "new framework path is full")
    check(framework_plan["scope"] == "build", "new framework path build scope")
    check(framework_plan["selection"] == "full", "new framework path full selection")
    framework_budget = budget_for_plan(base_manifest, framework_plan)
    check(framework_budget["budget_row"] == "full-core-build", "framework budget row")
    framework_gate = evaluate(
        base_manifest,
        changed=["tests/framework/new_helper.cpp"],
        labels=DOC_LABELS,
    )
    check(
        framework_gate["ok"] is True,
        f"new framework path gate: {framework_gate['reasons']!r}",
    )

    full_label = plan_for(base_manifest, ["docs/usage.md"], ["needs tests"])
    check(full_label["full"] is True, "needs tests full suite")
    check(full_label["scope"] == "docs-only", "label full keeps path scope")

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

    # Executed budget parsing and adaptive budget model.
    docs_budget = budget_for_plan(base_manifest, docs_plan)
    parsed_budget = ci_gate.parse_executed_budget(
        base_manifest,
        scope=docs_budget["scope"],
        selection=docs_budget["selection"],
        budget_row=docs_budget["budget_row"],
        budgets=json.dumps(docs_budget["budgets"], separators=(",", ":")),
        budget_reasons=docs_budget["budget_reasons"],
        job_timeouts=json.dumps(
            docs_budget["job_timeout_minutes"], separators=(",", ":")
        ),
    )
    check(parsed_budget == docs_budget, "parse executed budget")
    targeted_plan = plan_for(
        base_manifest, ["src/formats/json/patch.cppm"], BUILD_LABELS
    )
    targeted_budget = budget_for_plan(base_manifest, targeted_plan)
    check(
        targeted_budget["budgets"]
        == {
            "normal": 10,
            "asan": 15,
            "ubsan": 15,
            "reflectsan": 30,
            "fuzz": 5,
            "stress": 45,
        },
        f"core targeted budgets: {targeted_budget['budgets']}",
    )
    check(
        targeted_budget["job_timeout_minutes"]
        == {
            "test": 30,
            "arm64": 30,
            "sanitize": 85,
            "reflectsan": 50,
            "fuzz": 25,
            "stress": 65,
        },
        f"core targeted timeouts: {targeted_budget['job_timeout_minutes']}",
    )
    high_plan = plan_for(
        base_manifest,
        ["src/formats/json/patch.cppm"],
        BUILD_LABELS + ["priority: high"],
    )
    high_budget = budget_for_plan(base_manifest, high_plan)
    check(high_budget["budgets"]["normal"] == 15, "priority high adds original bonus")
    check(high_budget["job_timeout_minutes"]["test"] == 35, "priority high timeout")
    check(
        high_budget["job_timeout_minutes"]["sanitize"] == 100,
        f"priority high sanitize timeout: {high_budget['job_timeout_minutes']}",
    )
    full_ci_plan = plan_for(
        base_manifest,
        ["scripts/ci/select_tests.py"],
        BUILD_LABELS,
    )
    full_ci_budget = budget_for_plan(base_manifest, full_ci_plan)
    check(
        full_ci_budget["budget_row"] == "ci-tooling-full",
        f"ci full budget row: {full_ci_budget['budget_row']}",
    )
    check(
        full_ci_budget["job_timeout_minutes"]["sanitize"] == 95,
        f"ci full sanitize timeout: {full_ci_budget['job_timeout_minutes']}",
    )
    full_core_high_plan = plan_for(
        base_manifest,
        ["src/reflect.cppm"],
        BUILD_LABELS + ["priority: critical"],
    )
    full_core_high_budget = budget_for_plan(base_manifest, full_core_high_plan)
    check(
        full_core_high_budget["budget_row"] == "full-core-build",
        f"full core budget row: {full_core_high_budget['budget_row']}",
    )
    check(
        full_core_high_budget["job_timeout_minutes"]["sanitize"] == 110,
        f"priority critical full sanitize timeout: "
        f"{full_core_high_budget['job_timeout_minutes']}",
    )
    docs_high_plan = plan_for(
        base_manifest, ["docs/usage.md"], DOC_LABELS + ["priority: high"]
    )
    docs_high_budget = budget_for_plan(base_manifest, docs_high_plan)
    check(
        all(minutes == 0 for minutes in docs_high_budget["budgets"].values()),
        "inactive docs priority stays zero",
    )
    fuzz_plan = plan_for(
        base_manifest, ["docs/usage.md"], DOC_LABELS + ["needs fuzzing"]
    )
    fuzz_budget = budget_for_plan(base_manifest, fuzz_plan)
    check(fuzz_budget["budgets"]["fuzz"] == 2, "docs fuzzing activates fuzz floor")
    check(fuzz_budget["budgets"]["normal"] == 0, "docs fuzzing keeps build zero")
    fuzz_high_plan = plan_for(
        base_manifest,
        ["docs/usage.md"],
        DOC_LABELS + ["needs fuzzing", "priority: critical"],
    )
    fuzz_high_budget = budget_for_plan(base_manifest, fuzz_high_plan)
    check(fuzz_high_budget["budgets"]["fuzz"] == 5, "docs fuzzing priority bonus")
    check(fuzz_high_budget["budgets"]["normal"] == 0, "docs fuzzing priority build zero")

    budget_mutations = [
        ("scope", {"scope": "docs-only"}, "budget-mismatch:scope:docs-only"),
        ("selection", {"selection": "full"}, "budget-mismatch:selection:full"),
        ("row", {"budget_row": "docs-only"}, "budget-mismatch:row:docs-only"),
        ("budget", {"budgets": {**targeted_budget["budgets"], "normal": 31}}, "budget-mismatch:normal:31"),
        (
            "timeout",
            {
                "job_timeout_minutes": {
                    **targeted_budget["job_timeout_minutes"],
                    "test": 51,
                }
            },
            "budget-mismatch:timeout:test:51",
        ),
        (
            "reasons",
            {"budget_reasons": "scope=core"},
            "budget-reasons:selection",
        ),
        (
            "positive",
            {"budgets": {**targeted_budget["budgets"], "asan": 0}},
            "budget-invalid:asan:nonpositive",
        ),
    ]
    for label, mutation, expected in budget_mutations:
        mutated = copy.deepcopy(targeted_budget)
        mutated.update(mutation)
        result = evaluate(
            base_manifest,
            changed=["src/formats/json/patch.cppm"],
            labels=BUILD_LABELS,
            executed_budget=mutated,
        )
        expect_reason(f"budget mutation {label}", result, expected)
    for label, override, expected in (
        ("unknown scope", {"scope": "unknown"}, "unknown executed scope"),
        ("invalid selection", {"selection": "none"}, "invalid executed selection"),
        ("missing row", {"budget_row": ""}, "missing executed budget row"),
        ("multiline reasons", {"budget_reasons": "scope=core\nselection=targeted"}, "multiline"),
        ("bad budgets json", {"budgets": "{bad"}, "invalid JSON"),
        (
            "missing budget key",
            {"budgets": json.dumps({"normal": 0})},
            "budget keys do not match",
        ),
        (
            "negative budget",
            {"budgets": json.dumps({**targeted_budget["budgets"], "normal": -1})},
            "non-negative integer",
        ),
        (
            "budget bounds",
            {"budgets": json.dumps({**targeted_budget["budgets"], "normal": 4})},
            "outside bounds",
        ),
        (
            "missing timeout job",
            {"job_timeouts": json.dumps({"test": 20})},
            "job timeout keys do not match",
        ),
        (
            "short timeout",
            {
                "job_timeouts": json.dumps(
                    {**targeted_budget["job_timeout_minutes"], "test": 5}
                )
            },
            "job timeout test must be an integer >= 20",
        ),
    ):
        fields = {
            "scope": targeted_budget["scope"],
            "selection": targeted_budget["selection"],
            "budget_row": targeted_budget["budget_row"],
            "budgets": json.dumps(targeted_budget["budgets"], separators=(",", ":")),
            "budget_reasons": targeted_budget["budget_reasons"],
            "job_timeouts": json.dumps(
                targeted_budget["job_timeout_minutes"], separators=(",", ":")
            ),
        }
        fields.update(override)
        try:
            ci_gate.parse_executed_budget(
                base_manifest,
                scope=fields["scope"],
                selection=fields["selection"],
                budget_row=fields["budget_row"],
                budgets=fields["budgets"],
                budget_reasons=fields["budget_reasons"],
                job_timeouts=fields["job_timeouts"],
            )
        except ci_gate.BudgetError as problem:
            check(expected in str(problem), f"budget parse {label}: {problem}")
        else:
            check(False, f"budget parse {label}: expected BudgetError")
    missing_budget = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS,
        omit_budget=True,
    )
    expect_reason("missing executed budget", missing_budget, "plan-budget:missing")
    valid_high = evaluate(
        base_manifest,
        changed=["src/formats/json/patch.cppm"],
        labels=BUILD_LABELS + ["priority: high"],
    )
    check(
        valid_high["ok"] is True,
        f"priority high budget gate: {valid_high.get('reasons')!r}",
    )
    check(
        "row=core-targeted" in ci_gate.format_summary(valid_high),
        "summary includes budget row",
    )
    valid_fuzz = evaluate(
        base_manifest,
        changed=["docs/usage.md"],
        labels=DOC_LABELS + ["needs fuzzing"],
        external_status={"needs fuzzing": {"ok": True, "reason": "ok"}},
    )
    check(
        valid_fuzz["ok"] is True,
        f"docs fuzzing budget gate: {valid_fuzz.get('reasons')!r}",
    )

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
        executed_budget=budget_for_plan(base_manifest, push_docs),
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

    dispatch_runs = [
        {
            "id": 12,
            "head_sha": HEAD_SHA,
            "event": "workflow_dispatch",
            "status": "completed",
            "conclusion": "success",
            "pull_requests": [],
        }
    ]
    statuses = ci_gate.resolve_external_status(
        ExternalClient([], dispatch_runs),
        base_manifest,
        ["needs benchmark"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(
        statuses["needs benchmark"]["ok"] is True,
        f"benchmark manual dispatch success: {statuses}",
    )
    push_runs = [
        {
            "id": 13,
            "head_sha": HEAD_SHA,
            "event": "push",
            "status": "completed",
            "conclusion": "success",
            "pull_requests": [],
        }
    ]
    statuses = ci_gate.resolve_external_status(
        ExternalClient([], push_runs),
        base_manifest,
        ["needs benchmark"],
        HEAD_SHA,
        PR_NUMBER,
    )
    check(
        not statuses["needs benchmark"]["ok"]
        and "missing" in statuses["needs benchmark"]["reason"],
        f"benchmark unassociated push run rejected: {statuses}",
    )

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

    missing_budget_client = FakeClient()
    result = ci_gate.run_gate(
        missing_budget_client,
        repo="wilkolbrzym/reflect",
        run_id=RUN_ID,
        pr_number=PR_NUMBER,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        event="pull_request",
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
        include_external=True,
    )
    expect_reason("run_gate missing budget", result, "plan-budget-invalid")
    expect_reason("run_gate missing budget status", result, "plan-budget:missing")

    malformed_budget_client = FakeClient()
    result = ci_gate.run_gate(
        malformed_budget_client,
        repo="wilkolbrzym/reflect",
        run_id=RUN_ID,
        pr_number=PR_NUMBER,
        head_sha=HEAD_SHA,
        base_sha=BASE_SHA,
        event="pull_request",
        executed_labels="",
        executed_run_build="false",
        executed_scope=docs_budget["scope"],
        executed_selection=docs_budget["selection"],
        executed_budget_row=docs_budget["budget_row"],
        executed_budgets="{bad",
        executed_budget_reasons=docs_budget["budget_reasons"],
        executed_job_timeouts=json.dumps(
            docs_budget["job_timeout_minutes"], separators=(",", ":")
        ),
        local_manifest_text=json.dumps(base_manifest),
        include_external=True,
    )
    expect_reason("run_gate malformed budget", result, "plan-budget-invalid")

    mismatch_budget_client = FakeClient()
    mismatch_plan = ci_gate.compute_plan(
        base_manifest, mismatch_budget_client.files, DOC_LABELS, event="pull_request"
    )
    mismatch_budget = budget_for_plan(base_manifest, mismatch_plan)
    mismatch_budget["budgets"]["normal"] = 10
    result = run_gate(
        mismatch_budget_client,
        executed_labels="",
        executed_run_build="false",
        executed_budget=mismatch_budget,
    )
    expect_reason("run_gate budget mismatch", result, "budget-mismatch:normal:10")

    stale_client = FakeClient(
        label_sequence=[DOC_LABELS, DOC_LABELS + ["area: parser"]],
        jobs=make_jobs(base_manifest, True),
    )
    result = run_gate(stale_client, executed_labels="", executed_run_build="false")
    expect_reason("run_gate stale labels", result, "stale-plan:")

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

    legacy_manifest = copy.deepcopy(base_manifest)
    legacy_manifest["budgets"].pop("workflows")
    legacy_client = FakeClient(active_manifest=legacy_manifest)
    result = run_gate(
        legacy_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(legacy_manifest),
    )
    check(
        result["ok"] is True,
        f"run_gate legacy trusted base manifest: {result.get('reasons')}",
    )
    check(
        result.get("manifest", {}).get("source") == "base",
        "run_gate legacy base manifest source",
    )

    legacy_token_client = FakeClient(base_manifest=json.dumps(legacy_token_manifest))
    result = run_gate(
        legacy_token_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    check(
        result["ok"] is True,
        f"run_gate trusted base manifest without update token env: {result.get('reasons')}",
    )
    check(
        result.get("manifest", {}).get("source") == "base",
        "run_gate trusted base manifest without update token env source",
    )

    bad_token_base_client = FakeClient(base_manifest=json.dumps(bad_token_manifest))
    result = run_gate(
        bad_token_base_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    expect_reason(
        "run_gate malformed base update token env",
        result,
        "manifest-invalid:automerge.update_token_env must be AUTOMERGE_UPDATE_TOKEN",
    )

    legacy_bootstrap_client = FakeClient(base_manifest=None)
    result = run_gate(
        legacy_bootstrap_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(legacy_manifest),
    )
    expect_reason(
        "run_gate legacy local manifest",
        result,
        "manifest-invalid:budgets.workflows must be an object",
    )

    legacy_token_bootstrap_client = FakeClient(base_manifest=None)
    result = run_gate(
        legacy_token_bootstrap_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(legacy_token_manifest),
    )
    expect_reason(
        "run_gate local manifest missing update token env",
        result,
        "manifest-invalid:automerge missing keys: update_token_env",
    )

    bad_workflows_manifest = copy.deepcopy(base_manifest)
    bad_workflows_manifest["budgets"]["workflows"]["stress"]["manual_max_minutes"] = 30
    bad_workflows_client = FakeClient(active_manifest=bad_workflows_manifest)
    result = run_gate(
        bad_workflows_client,
        executed_labels="",
        executed_run_build="false",
        local_manifest_text=json.dumps(base_manifest),
    )
    expect_reason(
        "run_gate malformed base workflow contract",
        result,
        "manifest-invalid:budgets.workflows[stress].manual_max_minutes must be >=",
    )

    push_client = FakeClient(
        compare_files=["docs/usage.md"],
        jobs=make_jobs(base_manifest, False),
        run_event="push",
    )
    push_plan = ci_gate.compute_plan(
        base_manifest, push_client.compare_files, [], event="push"
    )
    push_budget = budget_for_plan(base_manifest, push_plan)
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
        executed_scope=push_budget["scope"],
        executed_selection=push_budget["selection"],
        executed_budget_row=push_budget["budget_row"],
        executed_budgets=json.dumps(push_budget["budgets"], separators=(",", ":")),
        executed_budget_reasons=push_budget["budget_reasons"],
        executed_job_timeouts=json.dumps(
            push_budget["job_timeout_minutes"], separators=(",", ":")
        ),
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
