#!/usr/bin/env python3
"""Fail-closed CI gate for Reflect.

The gate evaluates a trusted, manifest-driven test plan against the exact
pull request head, live labels, executed plan outputs, completed workflow job
results, and policy labels. It returns success only when every required
expectation is present and successful; skipped, cancelled, neutral, timed out,
missing, stale, or superseded results never count as green.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

MANIFEST_PATH = Path(__file__).resolve().parents[2] / ".github" / "ci_manifest.json"
FULL = "__all__"
REQUIRED_REJECTED = frozenset(
    {
        "failure",
        "cancelled",
        "timed_out",
        "action_required",
        "stale",
        "neutral",
        "skipped",
    }
)
ALLOWED_CONDITIONAL = frozenset({"success", "skipped"})
MERGE_PREFIX = "merge:"


class GateError(Exception):
    """Base error for deterministic gate failures."""


class ManifestError(GateError):
    """Manifest schema or invariant violation."""


class PlanError(GateError):
    """Executed plan input violation."""


class ApiError(GateError):
    """GitHub API failure."""


class ApiNotFound(ApiError):
    """GitHub API resource not found."""


def canonical_json(value: object) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True)


def digest(value: object) -> str:
    return hashlib.sha256(canonical_json(value).encode("utf-8")).hexdigest()


def normalize_label(label: object) -> str:
    if not isinstance(label, str):
        return ""
    return " ".join(label.strip().split()).lower()


def normalize_labels(labels: object) -> list[str]:
    if labels is None:
        return []
    if isinstance(labels, str):
        raw = labels.splitlines()
    elif isinstance(labels, (list, tuple, set)):
        raw = list(labels)
    else:
        return []
    normalized = {normalize_label(item) for item in raw}
    normalized.discard("")
    return sorted(normalized)


def _require_mapping(value: object, context: str) -> dict:
    if not isinstance(value, dict):
        raise ManifestError(f"{context} must be an object")
    return value


def _require_list(value: object, context: str, allow_empty: bool = False) -> list:
    if not isinstance(value, list):
        raise ManifestError(f"{context} must be a list")
    if not allow_empty and not value:
        raise ManifestError(f"{context} must not be empty")
    return value


def _require_str(value: object, context: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ManifestError(f"{context} must be a non-empty string")
    return value


def _require_bool(value: object, context: str) -> bool:
    if not isinstance(value, bool):
        raise ManifestError(f"{context} must be a boolean")
    return value


def _require_str_list(value: object, context: str, allow_empty: bool = False) -> list[str]:
    items = _require_list(value, context, allow_empty=allow_empty)
    for index, item in enumerate(items):
        _require_str(item, f"{context}[{index}]")
    return items


def _validate_label_map(value: object, context: str) -> dict[str, list[str]]:
    mapping = _require_mapping(value, context)
    result: dict[str, list[str]] = {}
    for label, suites in mapping.items():
        normalized = normalize_label(label)
        if normalized != label:
            raise ManifestError(f"{context} label must be normalized: {label!r}")
        if normalized in result:
            raise ManifestError(f"{context} duplicate label: {normalized}")
        result[normalized] = _require_str_list(suites, f"{context}[{label!r}]", allow_empty=True)
    return result


def validate_manifest(data: object) -> dict:
    manifest = _require_mapping(data, "manifest")
    if manifest.get("schema_version") != 1:
        raise ManifestError("manifest schema_version must be 1")
    scope_order = _require_str_list(manifest.get("scope_order"), "scope_order")
    if len(set(scope_order)) != len(scope_order):
        raise ManifestError("scope_order entries must be unique")

    gate = _require_mapping(manifest.get("gate"), "gate")
    _require_str(gate.get("required_context"), "gate.required_context")
    app_id = gate.get("app_id")
    if not isinstance(app_id, int) or isinstance(app_id, bool):
        raise ManifestError("gate.app_id must be an integer")
    _require_str(gate.get("workflow"), "gate.workflow")
    _require_str(gate.get("gate_job_key"), "gate.gate_job_key")
    _require_str(gate.get("gate_job_name"), "gate.gate_job_name")
    allowed = _require_str_list(gate.get("allowed_conclusions"), "gate.allowed_conclusions")
    if set(allowed) != {"success"}:
        raise ManifestError("gate.allowed_conclusions must be exactly ['success']")
    rejected = set(_require_str_list(gate.get("rejected_conclusions"), "gate.rejected_conclusions"))
    missing_rejected = sorted(REQUIRED_REJECTED - rejected)
    if missing_rejected:
        raise ManifestError(
            "gate.rejected_conclusions missing: " + ", ".join(missing_rejected)
        )
    _require_bool(gate.get("stale_on_newer_run", True), "gate.stale_on_newer_run")

    labels = _require_mapping(manifest.get("labels"), "labels")
    _require_str(labels.get("catalog"), "labels.catalog")
    _require_str_list(labels.get("mandatory_prefixes"), "labels.mandatory_prefixes")
    _require_str(labels.get("hold"), "labels.hold")
    _require_str(labels.get("merge_instruction"), "labels.merge_instruction")
    _require_str(labels.get("merge_conflict"), "labels.merge_conflict")
    _require_str(labels.get("default_merge_policy"), "labels.default_merge_policy")
    _require_str(labels.get("unsupported_merge_prefix"), "labels.unsupported_merge_prefix")
    _require_str_list(labels.get("full"), "labels.full")
    _validate_label_map(labels.get("area_suites"), "labels.area_suites")
    _validate_label_map(labels.get("type_suites"), "labels.type_suites")
    _require_str_list(
        labels.get("performance_triggers"),
        "labels.performance_triggers",
        allow_empty=True,
    )
    external = _require_mapping(labels.get("external"), "labels.external")
    for label, spec in external.items():
        normalized = normalize_label(label)
        if normalized != label:
            raise ManifestError(f"labels.external label must be normalized: {label!r}")
        entry = _require_mapping(spec, f"labels.external[{label!r}]")
        kind = _require_str(entry.get("kind"), f"labels.external[{label!r}].kind")
        if kind == "check":
            _require_str_list(entry.get("checks"), f"labels.external[{label!r}].checks")
        elif kind == "workflow":
            _require_str(entry.get("workflow"), f"labels.external[{label!r}].workflow")
        else:
            raise ManifestError(f"labels.external[{label!r}].kind is invalid: {kind}")

    build_always = _require_str_list(
        manifest.get("build_always_suites"),
        "build_always_suites",
        allow_empty=True,
    )
    if len(set(build_always)) != len(build_always):
        raise ManifestError("build_always_suites entries must be unique")

    def validate_path_rule(rule: object, context: str, default: bool = False) -> dict:
        entry = _require_mapping(rule, context)
        allowed_keys = {"exact", "prefix", "suffixes", "build", "full", "suites", "scope"}
        unknown = set(entry) - allowed_keys
        if unknown:
            raise ManifestError(f"{context} has unknown keys: {', '.join(sorted(unknown))}")
        has_exact = "exact" in entry
        has_prefix = "prefix" in entry
        if default:
            if "exact" in entry:
                raise ManifestError("default_path must not define exact")
            if "prefix" in entry and entry["prefix"] != "":
                raise ManifestError("default_path prefix must be empty")
        elif has_exact == has_prefix:
            raise ManifestError(f"{context} must define exactly one of exact or prefix")
        if has_exact:
            _require_str(entry.get("exact"), f"{context}.exact")
        if has_prefix and (not default or entry.get("prefix")):
            _require_str(entry.get("prefix"), f"{context}.prefix")
        build = _require_bool(entry.get("build"), f"{context}.build")
        full = _require_bool(entry.get("full", False), f"{context}.full")
        if full and not build:
            raise ManifestError(f"{context} full rule must require build")
        suites = _require_str_list(entry.get("suites", []), f"{context}.suites", allow_empty=True)
        if len(set(suites)) != len(suites):
            raise ManifestError(f"{context} suites must be unique")
        scope = _require_str(entry.get("scope"), f"{context}.scope")
        if scope not in scope_order:
            raise ManifestError(f"{context} has unknown scope: {scope}")
        if "suffixes" in entry:
            _require_str_list(entry.get("suffixes"), f"{context}.suffixes")
        return entry

    paths = _require_list(manifest.get("paths"), "paths")
    for index, rule in enumerate(paths):
        validate_path_rule(rule, f"paths[{index}]")
    default_path = validate_path_rule(manifest.get("default_path"), "default_path", default=True)
    if "exact" in default_path:
        raise ManifestError("default_path must use prefix, not exact")

    full_triggers = _require_str_list(manifest.get("full_triggers"), "full_triggers")
    for trigger in full_triggers:
        probe = trigger + "probe" if trigger.endswith("/") else trigger
        rule = match_path_rule(manifest, probe)
        if not rule.get("full", False):
            raise ManifestError(f"full trigger has no full path rule: {trigger}")

    jobs = _require_mapping(manifest.get("jobs"), "jobs")
    seen_keys: set[str] = set()
    seen_names: set[str] = set()

    def validate_job(entry: object, context: str, extra: tuple[str, ...] = ()) -> dict:
        job = _require_mapping(entry, context)
        allowed_keys = {"key", "name", "workflow_job", "group", "allowed_conclusions"}
        unknown = set(job) - allowed_keys
        if unknown:
            raise ManifestError(f"{context} has unknown keys: {', '.join(sorted(unknown))}")
        key = _require_str(job.get("key"), f"{context}.key")
        name = _require_str(job.get("name"), f"{context}.name")
        if key in seen_keys:
            raise ManifestError(f"duplicate job key: {key}")
        seen_keys.add(key)
        if name in seen_names:
            raise ManifestError(f"duplicate job name: {name}")
        seen_names.add(name)
        for field in extra:
            _require_str(job.get(field), f"{context}.{field}")
        if "allowed_conclusions" in job:
            conclusions = set(
                _require_str_list(
                    job.get("allowed_conclusions"),
                    f"{context}.allowed_conclusions",
                )
            )
            if not conclusions or not conclusions <= ALLOWED_CONDITIONAL:
                raise ManifestError(
                    f"{context}.allowed_conclusions must be a non-empty subset of "
                    "success and skipped"
                )
        return job

    always = _require_list(jobs.get("always"), "jobs.always")
    for index, entry in enumerate(always):
        validate_job(entry, f"jobs.always[{index}]")
    conditional = _require_list(jobs.get("conditional"), "jobs.conditional")
    for index, entry in enumerate(conditional):
        job = validate_job(entry, f"jobs.conditional[{index}]")
        if "allowed_conclusions" not in job:
            raise ManifestError(f"jobs.conditional[{index}] must define allowed_conclusions")
    build = _require_list(jobs.get("build"), "jobs.build")
    for index, entry in enumerate(build):
        validate_job(entry, f"jobs.build[{index}]", extra=("workflow_job", "group"))
    gate_job = validate_job(jobs.get("gate"), "jobs.gate", extra=("workflow_job",))
    if gate_job["key"] != gate["gate_job_key"]:
        raise ManifestError("jobs.gate.key must match gate.gate_job_key")
    if gate_job["name"] != gate["gate_job_name"]:
        raise ManifestError("jobs.gate.name must match gate.gate_job_name")
    if gate_job["name"] != gate["required_context"]:
        raise ManifestError("jobs.gate.name must match gate.required_context")

    required_tools = _require_str_list(manifest.get("required_tools"), "required_tools")
    if len(set(required_tools)) != len(required_tools):
        raise ManifestError("required_tools entries must be unique")
    self_tests = _require_list(manifest.get("tool_self_tests"), "tool_self_tests")
    seen_tests: set[str] = set()
    for index, entry in enumerate(self_tests):
        item = _require_mapping(entry, f"tool_self_tests[{index}]")
        path = _require_str(item.get("path"), f"tool_self_tests[{index}].path")
        _require_str(item.get("workflow"), f"tool_self_tests[{index}].workflow")
        _require_str(item.get("job"), f"tool_self_tests[{index}].job")
        if path in seen_tests:
            raise ManifestError(f"duplicate tool self-test path: {path}")
        seen_tests.add(path)

    return manifest


def load_manifest(path: Path | str | None = None) -> dict:
    target = MANIFEST_PATH if path is None else Path(path)
    try:
        text = target.read_text(encoding="utf-8")
    except OSError as problem:
        raise ManifestError(f"cannot read manifest {target}: {problem}") from problem
    try:
        data = json.loads(text)
    except json.JSONDecodeError as problem:
        raise ManifestError(f"invalid manifest JSON: {problem}") from problem
    return validate_manifest(data)


def manifest_digest(manifest: dict) -> str:
    return digest(manifest)


def match_path_rule(manifest: dict, path: str) -> dict:
    for rule in manifest["paths"]:
        if "exact" in rule:
            if path == rule["exact"]:
                return rule
            continue
        if not path.startswith(rule["prefix"]):
            continue
        suffixes = rule.get("suffixes")
        if suffixes and not any(path.endswith(suffix) for suffix in suffixes):
            continue
        return rule
    return manifest["default_path"]


def is_full_trigger(manifest: dict, path: str) -> bool:
    for trigger in manifest["full_triggers"]:
        if trigger.endswith("/"):
            if path.startswith(trigger):
                return True
        elif path == trigger:
            return True
    return False


def path_requirement(manifest: dict, path: str) -> dict:
    rule = match_path_rule(manifest, path)
    full = bool(rule.get("full", False)) or is_full_trigger(manifest, path)
    build = bool(rule.get("build", False)) or full
    return {
        "build": build,
        "full": full,
        "suites": set() if full else set(rule.get("suites", [])),
        "scope": rule["scope"],
    }


def compute_label_policy(manifest: dict, labels: object) -> dict:
    present = set(normalize_labels(labels))
    label_config = manifest["labels"]
    mandatory = list(label_config["mandatory_prefixes"])
    missing_mandatory = [
        prefix for prefix in mandatory if not any(label.startswith(prefix) for label in present)
    ]
    full_reasons = sorted(present & set(normalize_labels(label_config["full"])))
    suites: set[str] = set()
    for label in sorted(present):
        suites.update(label_config["area_suites"].get(label, []))
        suites.update(label_config["type_suites"].get(label, []))
    merge_choices = label_config["merge_choices"]
    merge_labels = sorted(label for label in present if label in merge_choices)
    merge_prefix = label_config["unsupported_merge_prefix"]
    unsupported_merge = sorted(
        label for label in present if label.startswith(merge_prefix) and label not in merge_choices
    )
    if len(merge_labels) > 1:
        merge_policy = label_config["merge_conflict"]
    elif merge_labels:
        merge_policy = merge_choices[merge_labels[0]]
    else:
        merge_policy = label_config["default_merge_policy"]
    hold = label_config["hold"] in present
    merge_when_green = label_config["merge_instruction"] in present and not hold
    external_requirements = sorted(
        label for label in label_config["external"] if label in present
    )
    performance_triggers = set(normalize_labels(label_config["performance_triggers"]))
    return {
        "labels": sorted(present),
        "mandatory_prefixes": mandatory,
        "missing_mandatory": missing_mandatory,
        "full_reasons": full_reasons,
        "suites": sorted(suites),
        "merge_labels": merge_labels,
        "unsupported_merge_labels": unsupported_merge,
        "merge_policy": merge_policy,
        "hold_merge": hold,
        "merge_when_green": merge_when_green,
        "external_requirements": external_requirements,
        "run_benchmarks": bool(present & performance_triggers),
    }


def compute_plan(
    manifest: dict,
    changed_files: list[str] | None,
    labels: object,
    event: str = "pull_request",
) -> dict:
    normalized_files = sorted({item.strip() for item in (changed_files or []) if item.strip()})
    policy = compute_label_policy(manifest, labels)
    reasons: list[str] = [f"event:{event}"]
    full = False
    run_build = False
    suites: set[str] = set()
    scopes: list[str] = []

    if event not in {"pull_request", "push"}:
        full = True
        run_build = True
        reasons.append(f"full-event:{event}")
    if FULL in normalized_files:
        full = True
        run_build = True
        reasons.append("full-marker")
    changed_paths = [path for path in normalized_files if path != FULL]
    if not normalized_files:
        full = True
        run_build = True
        reasons.append("full-empty-diff")

    for path in changed_paths:
        requirement = path_requirement(manifest, path)
        if requirement["build"]:
            run_build = True
        if requirement["full"]:
            full = True
            reasons.append(f"full-path:{path}")
        suites.update(requirement["suites"])
        scopes.append(requirement["scope"])

    if policy["full_reasons"]:
        full = True
        run_build = True
        for label in policy["full_reasons"]:
            reasons.append(f"full-label:{label}")
    if policy["suites"]:
        run_build = True
        suites.update(policy["suites"])
        suite_labels = sorted(
            label
            for label in policy["labels"]
            if manifest["labels"]["area_suites"].get(label)
            or manifest["labels"]["type_suites"].get(label)
        )
        for label in suite_labels:
            reasons.append(f"label-suite:{label}")
    if full:
        run_build = True
    if run_build and not full:
        suites.update(manifest["build_always_suites"])

    if event != "pull_request" or not scopes:
        scope = "core"
    else:
        order = manifest["scope_order"]
        scope = max(scopes, key=lambda item: order.index(item))

    missing_mandatory = (
        list(policy["missing_mandatory"]) if event == "pull_request" else []
    )
    if policy["hold_merge"]:
        reasons.append("hold-merge")
    if policy["merge_policy"] == manifest["labels"]["merge_conflict"]:
        reasons.append("merge-conflict")
    elif policy["merge_policy"] != manifest["labels"]["default_merge_policy"]:
        reasons.append(f"merge-policy:{policy['merge_policy']}")
    for prefix in missing_mandatory:
        reasons.append(f"missing-label:{prefix}")
    for label in policy["external_requirements"]:
        reasons.append(f"external:{label}")
    reasons.append(f"scope:{scope}")

    plan = {
        "schema_version": 1,
        "event": event,
        "changed_files": normalized_files,
        "changed_files_digest": digest(normalized_files),
        "labels": policy["labels"],
        "run_build": run_build,
        "full": full,
        "suites": sorted(suites) if not full else [],
        "scope": scope,
        "selection": "full" if full else ("targeted" if run_build else "none"),
        "merge_policy": policy["merge_policy"],
        "hold_merge": policy["hold_merge"],
        "merge_when_green": policy["merge_when_green"],
        "unsupported_merge_labels": policy["unsupported_merge_labels"],
        "missing_mandatory": missing_mandatory,
        "external_requirements": policy["external_requirements"],
        "reasons": reasons,
    }
    plan["plan_digest"] = digest(plan)
    return plan


def parse_executed_plan(labels_text: object, run_build_text: object) -> dict:
    raw_labels = "" if labels_text is None else str(labels_text).strip()
    raw_build = "" if run_build_text is None else str(run_build_text).strip().lower()
    if raw_build not in {"true", "false"}:
        raise PlanError("executed run_build must be true or false")
    run_build = raw_build == "true"
    if raw_labels == FULL:
        if not run_build:
            raise PlanError("executed full plan must require build")
        plan = {
            "labels": [FULL],
            "run_build": True,
            "full": True,
            "suites": [],
        }
        plan["plan_digest"] = digest(plan)
        return plan
    parts = sorted({part.strip() for part in raw_labels.split("|") if part.strip()})
    if run_build and not parts:
        raise PlanError("executed build plan has no suite labels")
    if not run_build and parts:
        raise PlanError("executed no-build plan has suite labels")
    plan = {
        "labels": parts,
        "run_build": run_build,
        "full": False,
        "suites": parts,
    }
    plan["plan_digest"] = digest(plan)
    return plan


def coverage_missing(executed: dict, required: dict) -> list[str]:
    missing: list[str] = []
    if required.get("full"):
        if not executed.get("full"):
            missing.append("full-suite")
        return missing
    if required.get("run_build") and not executed.get("run_build"):
        missing.append("run_build")
    if not executed.get("full"):
        executed_suites = set(executed.get("suites", []))
        for suite in sorted(required.get("suites", [])):
            if suite not in executed_suites:
                missing.append(f"suite:{suite}")
    return missing


def normalize_jobs(jobs: object) -> list[dict]:
    if not isinstance(jobs, list):
        return []
    normalized: list[dict] = []
    for job in jobs:
        if not isinstance(job, dict):
            continue
        name = job.get("name")
        if not isinstance(name, str):
            continue
        normalized.append(
            {
                "id": job.get("id"),
                "name": name.strip(),
                "status": str(job.get("status") or "").strip().lower(),
                "conclusion": str(job.get("conclusion") or "").strip().lower(),
            }
        )
    return normalized


def evaluate_jobs(manifest: dict, jobs: object, build_required: bool) -> tuple[list[str], dict, list[str]]:
    reasons: list[str] = []
    normalized = normalize_jobs(jobs)
    gate_name = manifest["gate"]["gate_job_name"]
    active = [job for job in normalized if job["name"] != gate_name]

    by_name: dict[str, list[dict]] = {}
    for job in active:
        by_name.setdefault(job["name"], []).append(job)

    for name, entries in sorted(by_name.items()):
        if len(entries) > 1:
            only_skipped = all(entry["conclusion"] == "skipped" for entry in entries)
            if build_required or not only_skipped:
                reasons.append(f"job-duplicate:{name}")

    def single_job(name: str) -> dict | None:
        entries = by_name.get(name, [])
        return entries[0] if entries else None

    results: dict[str, dict] = {}

    def check_always(entry: dict) -> None:
        key = entry["key"]
        job = single_job(entry["name"])
        if job is None:
            results[key] = {"name": entry["name"], "present": False}
            reasons.append(f"job:{key}:missing")
            return
        results[key] = {
            "name": entry["name"],
            "present": True,
            "status": job["status"],
            "conclusion": job["conclusion"],
        }
        if job["status"] != "completed":
            reasons.append(f"job:{key}:pending")
        elif job["conclusion"] != "success":
            reasons.append(f"job:{key}:{job['conclusion'] or 'missing-conclusion'}")

    for entry in manifest["jobs"]["always"]:
        check_always(entry)

    for entry in manifest["jobs"]["conditional"]:
        key = entry["key"]
        allowed = set(entry["allowed_conclusions"])
        job = single_job(entry["name"])
        if job is None:
            results[key] = {"name": entry["name"], "present": False}
            reasons.append(f"job:{key}:missing")
            continue
        results[key] = {
            "name": entry["name"],
            "present": True,
            "status": job["status"],
            "conclusion": job["conclusion"],
        }
        if job["status"] != "completed":
            reasons.append(f"job:{key}:pending")
        elif job["conclusion"] not in allowed:
            reasons.append(f"job:{key}:{job['conclusion'] or 'missing-conclusion'}")

    build_entries = manifest["jobs"]["build"]
    build_names = {entry["name"] for entry in build_entries}
    build_aliases = {entry["workflow_job"] for entry in build_entries}
    for entry in build_entries:
        key = entry["key"]
        job = single_job(entry["name"])
        if build_required:
            if job is None:
                results[key] = {"name": entry["name"], "present": False}
                reasons.append(f"job:{key}:missing")
                continue
            results[key] = {
                "name": entry["name"],
                "present": True,
                "status": job["status"],
                "conclusion": job["conclusion"],
            }
            if job["status"] != "completed":
                reasons.append(f"job:{key}:pending")
            elif job["conclusion"] != "success":
                reasons.append(f"job:{key}:{job['conclusion'] or 'missing-conclusion'}")
            continue
        results[key] = {
            "name": entry["name"],
            "present": job is not None,
            "status": job["status"] if job else "",
            "conclusion": job["conclusion"] if job else "",
        }
        if job is not None and job["conclusion"] not in {"skipped", ""}:
            reasons.append(
                f"unexpected-build-job:{key}:{job['conclusion'] or job['status'] or 'unknown'}"
            )

    known_names = {entry["name"] for entry in manifest["jobs"]["always"]}
    known_names.update(entry["name"] for entry in manifest["jobs"]["conditional"])
    known_names.update(build_names)
    known_names.update(build_aliases)
    known_names.add(gate_name)
    if build_required:
        known_names.update(build_names)
    else:
        known_names.add("matrix.name")
    unexpected: list[str] = []
    for job in active:
        if job["name"] not in known_names:
            if not build_required and job["conclusion"] == "skipped":
                continue
            unexpected.append(job["name"])
            reasons.append(f"unexpected-job:{job['name']}")
    return reasons, results, sorted(unexpected)


def evaluate_gate(
    manifest: dict,
    *,
    event: str,
    run_id: int,
    pr_number: int | None,
    head_sha: str,
    base_sha: str,
    executed_plan: dict,
    trusted_plan: dict,
    live_plan: dict,
    run_info: object,
    pr_info: object,
    jobs: object,
    newer_runs: list[dict] | None = None,
    external_status: dict[str, dict] | None = None,
    extra_reasons: list[str] | None = None,
) -> dict:
    reasons: list[str] = list(extra_reasons or [])

    def add(reason: str) -> None:
        reasons.append(reason)

    if not isinstance(run_info, dict):
        add("run-missing")
    else:
        if run_info.get("id") != run_id:
            add("run-mismatch:id")
        if run_info.get("head_sha") != head_sha:
            add("run-mismatch:head-sha")
        run_event = run_info.get("event")
        if run_event != event:
            add("run-mismatch:event")
        run_path = run_info.get("path")
        if isinstance(run_path, str) and run_path:
            expected_suffix = "/" + manifest["gate"]["workflow"]
            if not run_path.endswith(expected_suffix) and run_path != manifest["gate"]["workflow"]:
                add("run-mismatch:workflow")

    if pr_number is not None:
        if not isinstance(pr_info, dict):
            add("head-mismatch:pr-missing")
        else:
            if pr_info.get("number") not in (None, pr_number):
                add("head-mismatch:pr-number")
            pr_head = pr_info.get("head_sha")
            if pr_head is None and isinstance(pr_info.get("head"), dict):
                pr_head = pr_info["head"].get("sha")
            if pr_head != head_sha:
                add("head-mismatch:pr-head")

    for missing in coverage_missing(executed_plan, trusted_plan):
        add(f"coverage-regression:{missing}")
    for missing in coverage_missing(executed_plan, live_plan):
        add(f"stale-plan:{missing}")

    missing_mandatory = live_plan.get("missing_mandatory") or []
    if pr_number is not None:
        if missing_mandatory:
            add("policy:labels:" + ",".join(missing_mandatory))
        if live_plan.get("hold_merge"):
            add("policy:hold")
        if live_plan.get("merge_policy") == manifest["labels"]["merge_conflict"]:
            add("policy:merge-conflict")
        unsupported_merge = live_plan.get("unsupported_merge_labels") or []
        if unsupported_merge:
            add("policy:merge-unsupported:" + ",".join(unsupported_merge))

    statuses = external_status or {}
    for requirement in live_plan.get("external_requirements") or []:
        status = statuses.get(requirement)
        if not isinstance(status, dict):
            add(f"external:{requirement}:missing")
        elif not status.get("ok"):
            add(f"external:{requirement}:{status.get('reason', 'failed')}")

    if manifest["gate"].get("stale_on_newer_run", True):
        for run in newer_runs or []:
            if not isinstance(run, dict):
                continue
            newer_id = run.get("id")
            if isinstance(newer_id, int) and newer_id > run_id:
                add(f"superseded-run:{newer_id}")

    build_required = bool(
        trusted_plan.get("run_build")
        or live_plan.get("run_build")
        or executed_plan.get("run_build")
    )
    job_reasons, job_results, unexpected = evaluate_jobs(manifest, jobs, build_required)
    reasons.extend(job_reasons)

    unique_reasons = sorted(set(reasons))
    summary = {
        "schema_version": 1,
        "ok": not unique_reasons,
        "reasons": unique_reasons,
        "gate": {
            "required_context": manifest["gate"]["required_context"],
            "app_id": manifest["gate"]["app_id"],
            "run_id": run_id,
            "event": event,
            "pr_number": pr_number,
            "head_sha": head_sha,
            "base_sha": base_sha,
        },
        "plans": {
            "executed": executed_plan,
            "trusted": trusted_plan,
            "live": live_plan,
        },
        "plan_digests": {
            "executed": executed_plan.get("plan_digest", ""),
            "trusted": trusted_plan.get("plan_digest", ""),
            "live": live_plan.get("plan_digest", ""),
            "manifest": manifest_digest(manifest),
        },
        "labels": {
            "live": live_plan.get("labels", []),
            "missing_mandatory": missing_mandatory,
            "merge_policy": live_plan.get("merge_policy", ""),
            "hold_merge": bool(live_plan.get("hold_merge")),
            "external_requirements": live_plan.get("external_requirements", []),
        },
        "jobs": {
            "build_required": build_required,
            "results": job_results,
            "unexpected": unexpected,
        },
    }
    return summary


def format_summary(summary: dict) -> str:
    lines = ["### CI gate", ""]
    result = "PASS" if summary.get("ok") else "FAIL"
    lines.append(f"- Result: {result}")
    gate = summary.get("gate", {})
    lines.append(
        "- Run: "
        f"{gate.get('run_id')} event={gate.get('event')} "
        f"pr={gate.get('pr_number')} head={gate.get('head_sha')}"
    )
    digests = summary.get("plan_digests", {})
    lines.append(
        "- Plan digests: "
        f"executed={digests.get('executed', '')} "
        f"trusted={digests.get('trusted', '')} "
        f"live={digests.get('live', '')} "
        f"manifest={digests.get('manifest', '')}"
    )
    labels = summary.get("labels", {})
    lines.append(
        "- Labels: "
        f"merge_policy={labels.get('merge_policy')} "
        f"hold_merge={labels.get('hold_merge')} "
        f"missing_mandatory={','.join(labels.get('missing_mandatory', [])) or 'none'} "
        f"external={','.join(labels.get('external_requirements', [])) or 'none'}"
    )
    reasons = summary.get("reasons", [])
    if reasons:
        lines.append("- Reasons:")
        for reason in reasons:
            lines.append(f"  - `{reason}`")
    jobs = summary.get("jobs", {}).get("results", {})
    if jobs:
        lines.append("")
        lines.append("| Job | Name | Status | Conclusion |")
        lines.append("| --- | --- | --- | --- |")
        for key in sorted(jobs):
            entry = jobs[key]
            status = entry.get("status", "missing") if entry.get("present") else "missing"
            conclusion = entry.get("conclusion", "") or "-"
            lines.append(
                f"| {key} | {entry.get('name', '')} | {status} | {conclusion} |"
            )
    return "\n".join(lines) + "\n"


class GitHubClient:
    """Minimal read-only GitHub REST client used by the gate."""

    def __init__(
        self,
        repo: str,
        token: str,
        api_url: str = "https://api.github.com",
        timeout: int = 30,
    ) -> None:
        if "/" not in repo:
            raise ApiError(f"invalid repository: {repo!r}")
        self.repo = repo
        self.token = token
        self.api_url = api_url.rstrip("/")
        self.timeout = timeout

    def _url(self, path: str) -> str:
        if path.startswith("http://") or path.startswith("https://"):
            return path
        return f"{self.api_url}/{path.lstrip('/')}"

    def request(self, path: str, method: str = "GET") -> object:
        headers = {
            "Authorization": f"Bearer {self.token}",
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
            "User-Agent": "reflect-ci-gate",
        }
        request = urllib.request.Request(
            self._url(path),
            method=method,
            headers=headers,
        )
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as response:
                raw = response.read().decode("utf-8")
        except urllib.error.HTTPError as problem:
            if problem.code == 404:
                raise ApiNotFound(f"GitHub API {method} {path}: HTTP 404") from problem
            raise ApiError(f"GitHub API {method} {path}: HTTP {problem.code}") from problem
        except (urllib.error.URLError, TimeoutError, OSError) as problem:
            raise ApiError(f"GitHub API {method} {path}: {problem}") from problem
        if not raw:
            return None
        try:
            return json.loads(raw)
        except json.JSONDecodeError as problem:
            raise ApiError(f"GitHub API {method} {path}: invalid JSON: {problem}") from problem

    def get_paginated(self, path: str) -> list:
        results: list = []
        page = 1
        while True:
            separator = "&" if "?" in path else "?"
            batch = self.request(f"{path}{separator}per_page=100&page={page}")
            if not isinstance(batch, list):
                raise ApiError(f"GitHub API {path}: expected a list")
            results.extend(batch)
            if len(batch) < 100:
                break
            page += 1
            if page > 50:
                raise ApiError(f"GitHub API {path}: pagination limit reached")
        return results

    def get_paginated_dict(self, path: str, key: str) -> list:
        results: list = []
        page = 1
        while True:
            separator = "&" if "?" in path else "?"
            data = self.request(f"{path}{separator}per_page=100&page={page}")
            if not isinstance(data, dict):
                raise ApiError(f"GitHub API {path}: expected an object")
            items = data.get(key)
            if not isinstance(items, list):
                raise ApiError(f"GitHub API {path}: missing list key {key}")
            results.extend(items)
            if len(items) < 100:
                break
            page += 1
            if page > 50:
                raise ApiError(f"GitHub API {path}: pagination limit reached")
        return results

    def get_file_content(self, path: str, ref: str) -> str | None:
        quoted = urllib.parse.quote(path, safe="/")
        query = f"?ref={urllib.parse.quote(ref, safe='')}" if ref else ""
        endpoint = f"repos/{self.repo}/contents/{quoted}{query}"
        try:
            data = self.request(endpoint)
        except ApiNotFound:
            return None
        if not isinstance(data, dict):
            raise ApiError(f"GitHub API {endpoint}: expected an object")
        if data.get("type") != "file":
            raise ApiError(f"GitHub API {endpoint}: not a file")
        content = data.get("content")
        if not isinstance(content, str) or data.get("encoding") != "base64":
            raise ApiError(f"GitHub API {endpoint}: missing base64 content")
        try:
            return base64.b64decode(content).decode("utf-8")
        except (ValueError, UnicodeDecodeError) as problem:
            raise ApiError(f"GitHub API {endpoint}: invalid file content: {problem}") from problem

    def get_run(self, run_id: int) -> dict:
        data = self.request(f"repos/{self.repo}/actions/runs/{run_id}")
        if not isinstance(data, dict):
            raise ApiError("GitHub API run response is not an object")
        return data

    def get_run_jobs(self, run_id: int) -> list:
        return self.get_paginated_dict(f"repos/{self.repo}/actions/runs/{run_id}/jobs", "jobs")

    def get_pull(self, pr_number: int) -> dict:
        data = self.request(f"repos/{self.repo}/pulls/{pr_number}")
        if not isinstance(data, dict):
            raise ApiError("GitHub API pull response is not an object")
        return data

    def get_pull_files(self, pr_number: int) -> list:
        return self.get_paginated(f"repos/{self.repo}/pulls/{pr_number}/files")

    def get_compare_files(self, base_sha: str, head_sha: str) -> list:
        data = self.request(
            f"repos/{self.repo}/compare/{urllib.parse.quote(base_sha, safe='')}"
            f"...{urllib.parse.quote(head_sha, safe='')}"
        )
        if not isinstance(data, dict):
            raise ApiError("GitHub API compare response is not an object")
        files = data.get("files")
        if not isinstance(files, list):
            raise ApiError("GitHub API compare response is missing files")
        names = sorted(
            {
                entry["filename"]
                for entry in files
                if isinstance(entry, dict)
                and isinstance(entry.get("filename"), str)
                and entry["filename"].strip()
            }
        )
        if len(files) >= 300:
            return [FULL]
        return names

    def get_live_labels(self, pr_number: int) -> list:
        entries = self.get_paginated(f"repos/{self.repo}/issues/{pr_number}/labels")
        names: list[str] = []
        for entry in entries:
            if isinstance(entry, dict) and isinstance(entry.get("name"), str):
                names.append(entry["name"])
        return names

    def get_workflow_runs(self, workflow: str, event: str | None = None) -> list:
        quoted = urllib.parse.quote(workflow, safe="")
        path = f"repos/{self.repo}/actions/workflows/{quoted}/runs"
        if event:
            path += f"?event={urllib.parse.quote(event, safe='')}"
        return self.get_paginated_dict(path, "workflow_runs")

    def get_check_runs(self, head_sha: str) -> list:
        return self.get_paginated_dict(
            f"repos/{self.repo}/commits/{head_sha}/check-runs",
            "check_runs",
        )


def filter_newer_runs(
    runs: list,
    current_run_id: int,
    head_sha: str,
    pr_number: int | None,
) -> list[dict]:
    newer: list[dict] = []
    for run in runs:
        if not isinstance(run, dict):
            continue
        run_id = run.get("id")
        if run_id == current_run_id or not isinstance(run_id, int):
            continue
        if run_id <= current_run_id:
            continue
        if run.get("head_sha") != head_sha:
            continue
        if pr_number is not None:
            pull_requests = run.get("pull_requests")
            numbers: set[int] = set()
            if isinstance(pull_requests, list):
                for pull in pull_requests:
                    if isinstance(pull, dict) and isinstance(pull.get("number"), int):
                        numbers.add(pull["number"])
            if pr_number not in numbers:
                continue
        newer.append(run)
    newer.sort(key=lambda item: item.get("id", 0))
    return newer


def resolve_external_status(
    client: GitHubClient,
    manifest: dict,
    requirements: list[str],
    head_sha: str,
    pr_number: int | None,
) -> dict[str, dict]:
    statuses: dict[str, dict] = {}
    external = manifest["labels"]["external"]
    for requirement in requirements:
        spec = external.get(requirement)
        if not isinstance(spec, dict):
            statuses[requirement] = {"ok": False, "reason": "unknown-requirement"}
            continue
        kind = spec.get("kind")
        if kind == "check":
            try:
                checks = client.get_check_runs(head_sha)
            except ApiError:
                statuses[requirement] = {"ok": False, "reason": "api-error"}
                continue
            failures: list[str] = []
            for check_name in spec["checks"]:
                matches = [
                    check
                    for check in checks
                    if isinstance(check, dict)
                    and check.get("name") == check_name
                    and (check.get("head_sha") in (None, head_sha))
                ]
                if not matches:
                    failures.append(f"{check_name}:missing")
                    continue
                matches.sort(
                    key=lambda item: (
                        item.get("id") if isinstance(item.get("id"), int) else 0,
                        str(item.get("started_at") or ""),
                    )
                )
                latest = matches[-1]
                if latest.get("status") != "completed":
                    failures.append(f"{check_name}:pending")
                elif latest.get("conclusion") != "success":
                    failures.append(
                        f"{check_name}:{latest.get('conclusion') or 'failed'}"
                    )
            statuses[requirement] = {
                "ok": not failures,
                "reason": "ok" if not failures else ";".join(failures),
            }
            continue
        if kind == "workflow":
            event = "pull_request" if pr_number is not None else None
            try:
                runs = client.get_workflow_runs(spec["workflow"], event=event)
            except ApiError:
                statuses[requirement] = {"ok": False, "reason": "api-error"}
                continue
            matches = []
            for run in runs:
                if not isinstance(run, dict) or run.get("head_sha") != head_sha:
                    continue
                if pr_number is not None:
                    pull_requests = run.get("pull_requests")
                    numbers = {
                        pull.get("number")
                        for pull in (pull_requests or [])
                        if isinstance(pull, dict)
                    }
                    if pr_number not in numbers:
                        continue
                matches.append(run)
            if not matches:
                statuses[requirement] = {"ok": False, "reason": "missing"}
                continue
            matches.sort(key=lambda item: item.get("id") or 0)
            latest = matches[-1]
            if latest.get("status") != "completed":
                statuses[requirement] = {"ok": False, "reason": "pending"}
            elif latest.get("conclusion") != "success":
                statuses[requirement] = {
                    "ok": False,
                    "reason": str(latest.get("conclusion") or "failed"),
                }
            else:
                statuses[requirement] = {"ok": True, "reason": "ok"}
            continue
        statuses[requirement] = {"ok": False, "reason": "unsupported-kind"}
    return statuses


def load_trusted_manifest(
    client: GitHubClient | None,
    base_sha: str,
    local_manifest_text: str | None = None,
    local_manifest_path: Path | str | None = None,
) -> tuple[dict, dict]:
    base_text: str | None = None
    if client is not None and base_sha:
        base_text = client.get_file_content(".github/ci_manifest.json", base_sha)
    if base_text is not None:
        try:
            data = json.loads(base_text)
        except json.JSONDecodeError as problem:
            raise ManifestError(f"invalid trusted base manifest JSON: {problem}") from problem
        return validate_manifest(data), {"source": "base", "ref": base_sha, "bootstrap": False}
    if local_manifest_text is None:
        path = MANIFEST_PATH if local_manifest_path is None else Path(local_manifest_path)
        try:
            local_manifest_text = path.read_text(encoding="utf-8")
        except OSError as problem:
            raise ManifestError(f"trusted manifest unavailable and no local manifest: {problem}") from problem
    try:
        data = json.loads(local_manifest_text)
    except json.JSONDecodeError as problem:
        raise ManifestError(f"invalid local manifest JSON: {problem}") from problem
    return validate_manifest(data), {"source": "local", "ref": base_sha, "bootstrap": True}


def minimal_summary(reason: str, gate_fields: dict | None = None) -> dict:
    return {
        "schema_version": 1,
        "ok": False,
        "reasons": [reason],
        "gate": gate_fields or {},
        "plans": {},
        "plan_digests": {},
        "labels": {},
        "jobs": {},
    }


def run_gate(
    client: GitHubClient | None,
    *,
    repo: str,
    run_id: int,
    pr_number: int | None,
    head_sha: str,
    base_sha: str,
    event: str,
    executed_labels: object,
    executed_run_build: object,
    local_manifest_text: str | None = None,
    local_manifest_path: Path | str | None = None,
    include_external: bool = True,
) -> dict:
    gate_fields = {
        "run_id": run_id,
        "event": event,
        "pr_number": pr_number,
        "head_sha": head_sha,
        "base_sha": base_sha,
    }
    try:
        manifest, manifest_info = load_trusted_manifest(
            client,
            base_sha,
            local_manifest_text=local_manifest_text,
            local_manifest_path=local_manifest_path,
        )
        gate_fields["required_context"] = manifest["gate"]["required_context"]
        gate_fields["app_id"] = manifest["gate"]["app_id"]
    except ManifestError as problem:
        return minimal_summary(f"manifest-invalid:{problem}", gate_fields)
    except ApiError as problem:
        return minimal_summary(f"api-error:{problem}", gate_fields)

    if client is None:
        return minimal_summary("api-error:missing-client", gate_fields)

    try:
        if pr_number is not None:
            pr_info = client.get_pull(pr_number)
            file_entries = client.get_pull_files(pr_number)
            changed_files = sorted(
                {
                    entry["filename"]
                    for entry in file_entries
                    if isinstance(entry, dict)
                    and isinstance(entry.get("filename"), str)
                    and entry["filename"].strip()
                }
            )
            initial_labels = client.get_live_labels(pr_number)
            trusted_plan = compute_plan(
                manifest,
                changed_files,
                initial_labels,
                event="pull_request",
            )
        else:
            pr_info = None
            changed_files = []
            if event == "push" and base_sha and set(base_sha) != {"0"}:
                changed_files = client.get_compare_files(base_sha, head_sha)
            initial_labels = []
            trusted_plan = compute_plan(manifest, changed_files, [], event=event)

        extra_reasons: list[str] = []
        try:
            executed_plan = parse_executed_plan(executed_labels, executed_run_build)
        except PlanError as problem:
            extra_reasons.append(f"plan-invalid:{problem}")
            executed_plan = {
                "labels": [],
                "run_build": False,
                "full": False,
                "suites": [],
                "plan_digest": digest({"error": "invalid-executed-plan"}),
            }

        run_info = client.get_run(run_id)
        jobs = client.get_run_jobs(run_id)

        if pr_number is not None:
            live_labels = client.get_live_labels(pr_number)
            live_plan = compute_plan(manifest, changed_files, live_labels, event="pull_request")
            workflow = manifest["gate"]["workflow"]
            runs = client.get_workflow_runs(workflow, event="pull_request")
            newer_runs = filter_newer_runs(runs, run_id, head_sha, pr_number)
        else:
            live_plan = compute_plan(manifest, changed_files, [], event=event)
            newer_runs = []

        external_status: dict[str, dict] = {}
        requirements = live_plan.get("external_requirements") or []
        if include_external and requirements:
            external_status = resolve_external_status(
                client,
                manifest,
                requirements,
                head_sha,
                pr_number,
            )

        summary = evaluate_gate(
            manifest,
            event=event,
            run_id=run_id,
            pr_number=pr_number,
            head_sha=head_sha,
            base_sha=base_sha,
            executed_plan=executed_plan,
            trusted_plan=trusted_plan,
            live_plan=live_plan,
            run_info=run_info,
            pr_info=pr_info,
            jobs=jobs,
            newer_runs=newer_runs,
            external_status=external_status,
            extra_reasons=extra_reasons,
        )
        summary["manifest"] = manifest_info
        summary["repo"] = repo
        return summary
    except ApiError as problem:
        return minimal_summary(f"api-error:{problem}", gate_fields)
    except GateError as problem:
        return minimal_summary(f"gate-error:{problem}", gate_fields)


def env_int(name: str) -> int | None:
    value = os.environ.get(name, "").strip()
    if not value:
        return None
    try:
        return int(value)
    except ValueError:
        return None


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Fail-closed CI gate for Reflect")
    parser.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", ""))
    parser.add_argument("--token", default=os.environ.get("GITHUB_TOKEN", ""))
    parser.add_argument(
        "--api-url",
        default=os.environ.get("GITHUB_API_URL", "https://api.github.com"),
    )
    parser.add_argument(
        "--run-id",
        type=int,
        default=env_int("GITHUB_RUN_ID") or env_int("RUN_ID"),
    )
    parser.add_argument("--pr-number", type=int, default=env_int("PR_NUMBER"))
    parser.add_argument(
        "--head-sha",
        default=os.environ.get("HEAD_SHA", os.environ.get("GITHUB_SHA", "")),
    )
    parser.add_argument("--base-sha", default=os.environ.get("BASE_SHA", ""))
    parser.add_argument(
        "--event",
        default=os.environ.get("EVENT_NAME", os.environ.get("EVENT", "pull_request")),
    )
    parser.add_argument("--executed-labels", default=os.environ.get("EXECUTED_LABELS", ""))
    parser.add_argument(
        "--executed-run-build",
        default=os.environ.get("EXECUTED_RUN_BUILD", ""),
    )
    parser.add_argument(
        "--local-manifest",
        default=os.environ.get("LOCAL_MANIFEST", str(MANIFEST_PATH)),
    )
    parser.add_argument("--summary-file", default=os.environ.get("GITHUB_STEP_SUMMARY", ""))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_argument_parser().parse_args(argv)
    missing: list[str] = []
    if not args.repo:
        missing.append("repo")
    if not args.token:
        missing.append("token")
    if args.run_id is None:
        missing.append("run-id")
    if not args.head_sha:
        missing.append("head-sha")
    if missing:
        summary = minimal_summary(
            "config:missing:" + ",".join(sorted(missing)),
            {"run_id": args.run_id, "event": args.event, "head_sha": args.head_sha},
        )
        print(json.dumps(summary, sort_keys=True, indent=2))
        print("CI gate: FAIL", file=sys.stderr)
        return 1

    client = GitHubClient(args.repo, args.token, api_url=args.api_url)
    summary = run_gate(
        client,
        repo=args.repo,
        run_id=args.run_id,
        pr_number=args.pr_number,
        head_sha=args.head_sha,
        base_sha=args.base_sha,
        event=args.event,
        executed_labels=args.executed_labels,
        executed_run_build=args.executed_run_build,
        local_manifest_path=args.local_manifest,
    )
    print(json.dumps(summary, sort_keys=True, indent=2))
    if args.summary_file:
        try:
            with open(args.summary_file, "a", encoding="utf-8") as handle:
                handle.write(format_summary(summary))
        except OSError as problem:
            print(f"ci_gate: cannot write summary: {problem}", file=sys.stderr)
    for reason in summary.get("reasons", []):
        print(f"::error::CI gate: {reason}", file=sys.stderr)
    print(f"CI gate: {'PASS' if summary.get('ok') else 'FAIL'}", file=sys.stderr)
    return 0 if summary.get("ok") else 1


if __name__ == "__main__":
    raise SystemExit(main())
