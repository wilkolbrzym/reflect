#!/usr/bin/env python3
"""Fail-closed CI gate for Reflect.

The gate evaluates a trusted, manifest-driven test plan against the exact
pull request head, live labels, executed plan outputs, completed workflow job
results, and policy labels. It returns success only when every required
expectation is present and successful; skipped, cancelled, neutral, timed out,
missing, stale, or superseded results never count as green.
"""

from __future__ import annotations

import hashlib
import json
import sys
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

    if event != "pull_request":
        full = True
        run_build = True
        reasons.append(f"full-event:{event}")
    if not normalized_files and event == "pull_request":
        full = True
        run_build = True
        reasons.append("full-empty-diff")

    for path in normalized_files:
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

    if policy["hold_merge"]:
        reasons.append("hold-merge")
    if policy["merge_policy"] == manifest["labels"]["merge_conflict"]:
        reasons.append("merge-conflict")
    elif policy["merge_policy"] != manifest["labels"]["default_merge_policy"]:
        reasons.append(f"merge-policy:{policy['merge_policy']}")
    for prefix in policy["missing_mandatory"]:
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
        "missing_mandatory": policy["missing_mandatory"],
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
        return {
            "labels": [FULL],
            "run_build": True,
            "full": True,
            "suites": [],
        }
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
        if pr_number is not None and run_event != "pull_request":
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


def main() -> int:
    print("ci_gate: implementation incomplete", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
