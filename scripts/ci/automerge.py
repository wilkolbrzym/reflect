#!/usr/bin/env python3
"""Deterministic fail-closed automerge controller for Reflect.

The controller reconciles open pull requests labeled ``merge when green`` and
merges at most one eligible pull request per invocation. A pull request is
merged with the squash method only when every condition below holds on the
exact observed head commit:

- the pull request is open, targets ``main``, is not a draft, carries the
  required opt-in label, lacks ``do not merge``, and uses the squash merge
  policy with mandatory type/area labels;
- conflict preflight is clear (no ``CONFLICTING``/``DIRTY`` merge state);
- the branch is current with the resolved ``main`` SHA (``behind_by == 0``);
- the latest required check runs, including ``CI gate`` from the expected
  GitHub Actions app, are completed successfully on the exact head SHA;
- the latest CI workflow run for the pull request head is completed
  successfully and its ``CI gate`` job is completed successfully;
- GitHub reports ``mergeStateStatus`` as ``CLEAN``.

Stale heads, moved bases, and transient API failures are retried a bounded
number of times with deterministic exponential backoff. A stale or conflicting
branch is never merged: out-of-date candidates are updated with ``main`` and
the updated head must pass the complete CI gate on a later invocation before
it can merge. Merge requests pin the head SHA and never use admin bypass or
force options. Blocked, waiting, merged, and updated pull requests are
surfaced in the structured result, workflow annotations, and step summary.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_MANIFEST_PATH = ROOT / ".github" / "ci_manifest.json"
UPDATE_TOKEN_ENV = "AUTOMERGE_UPDATE_TOKEN"
VALID_MERGE_STATES = frozenset(
    {
        "BEHIND",
        "BLOCKED",
        "CLEAN",
        "DIRTY",
        "DRAFT",
        "HAS_HOOKS",
        "UNKNOWN",
        "UNSTABLE",
    }
)
CONFLICTING_MERGEABLE = frozenset({"CONFLICTING"})


def _load_ci_gate():
    path = Path(__file__).resolve().parent / "ci_gate.py"
    spec = importlib.util.spec_from_file_location("reflect_ci_gate_automerge", path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ci_gate = _load_ci_gate()


class AutomergeError(RuntimeError):
    """Raised when controller input or observed state is invalid."""


class ConfigError(AutomergeError):
    """Raised when the automerge manifest contract is invalid."""


class StaleRaceError(AutomergeError):
    """Raised when main or the pull request head changed under the controller."""


class UpdateTokenError(AutomergeError):
    """Raised when a branch update needs the dedicated update token."""


class GitHubError(AutomergeError):
    """Raised when the GitHub REST or GraphQL API fails."""

    def __init__(self, status: int, message: str) -> None:
        super().__init__(message)
        self.status = status


def is_retryable_github_error(error: GitHubError) -> bool:
    if error.status in {0, 408, 425, 429}:
        return True
    if error.status >= 500:
        return True
    if error.status == 403 and "rate limit" in str(error).lower():
        return True
    return False


@dataclass(frozen=True)
class RetryPolicy:
    max_attempts: int
    backoff_seconds: float
    max_backoff_seconds: float

    def delay(self, failed_attempt: int) -> float:
        exponent = max(0, failed_attempt - 1)
        delay = self.backoff_seconds * (2 ** exponent)
        return min(self.max_backoff_seconds, delay)


@dataclass(frozen=True)
class PullRequest:
    number: int
    title: str
    state: str
    draft: bool
    created_at: str
    head_sha: str
    head_ref: str
    head_repo: str
    base_ref: str
    labels: tuple[str, ...]
    html_url: str = ""

    @property
    def label_set(self) -> set[str]:
        return set(self.labels)


@dataclass(frozen=True)
class Decision:
    kind: str
    state: str
    reasons: tuple[str, ...]
    head_sha: str
    details: dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class CheckResult:
    status: str
    reasons: tuple[str, ...]

    @property
    def ok(self) -> bool:
        return self.status == "passed"


def load_config(manifest: dict) -> dict:
    raw = manifest.get("automerge")
    if not isinstance(raw, dict):
        raise ConfigError("manifest missing automerge config")
    return raw


def retry_policy(manifest: dict) -> RetryPolicy:
    retry = load_config(manifest)["retry"]
    return RetryPolicy(
        max_attempts=int(retry["max_attempts"]),
        backoff_seconds=float(retry["backoff_seconds"]),
        max_backoff_seconds=float(retry["max_backoff_seconds"]),
    )


def normalize_label(label: object) -> str:
    if not isinstance(label, str):
        return ""
    return " ".join(label.strip().split()).lower()


def normalize_labels(labels: object) -> set[str]:
    if labels is None:
        return set()
    result: set[str] = set()
    if isinstance(labels, str):
        entries: list[object] = labels.splitlines()
    elif isinstance(labels, dict):
        entries = [labels]
    else:
        entries = list(labels) if isinstance(labels, (list, tuple, set)) else []
    for entry in entries:
        if isinstance(entry, dict):
            name = entry.get("name")
        else:
            name = entry
        normalized = normalize_label(name)
        if normalized:
            result.add(normalized)
    return result


def _require_nonempty_str(value: object, context: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise AutomergeError(f"{context} must be a non-empty string")
    return value.strip()


def parse_pull(raw: object) -> PullRequest:
    if not isinstance(raw, dict):
        raise AutomergeError("pull request response must be an object")
    number = raw.get("number")
    if not isinstance(number, int) or isinstance(number, bool) or number <= 0:
        raise AutomergeError("pull request number must be a positive integer")
    title = raw.get("title") if isinstance(raw.get("title"), str) else ""
    state = str(raw.get("state") or "").strip().lower()
    draft = bool(raw.get("draft"))
    created_at = raw.get("created_at")
    created_text = created_at.strip() if isinstance(created_at, str) else ""
    head = raw.get("head")
    base = raw.get("base")
    if not isinstance(head, dict) or not isinstance(base, dict):
        raise AutomergeError(f"pull request #{number} missing head or base")
    head_sha = _require_nonempty_str(head.get("sha"), f"pull request #{number} head.sha")
    head_ref = _require_nonempty_str(
        head.get("ref"), f"pull request #{number} head.ref"
    )
    base_ref = _require_nonempty_str(
        base.get("ref"), f"pull request #{number} base.ref"
    )
    head_repo_data = head.get("repo")
    if isinstance(head_repo_data, dict) and isinstance(
        head_repo_data.get("full_name"), str
    ):
        head_repo = head_repo_data["full_name"].strip()
    else:
        head_repo = ""
    html_url = raw.get("html_url") if isinstance(raw.get("html_url"), str) else ""
    return PullRequest(
        number=number,
        title=title,
        state=state,
        draft=draft,
        created_at=created_text,
        head_sha=head_sha.lower(),
        head_ref=head_ref,
        head_repo=head_repo,
        base_ref=base_ref,
        labels=tuple(sorted(normalize_labels(raw.get("labels")))),
        html_url=html_url,
    )


def queue_sort_key(pr: PullRequest) -> tuple[str, int]:
    """Stable oldest-first ordering independent of API order or update recency."""
    return (pr.created_at, pr.number)


def normalize_merge_state(raw: object) -> dict:
    if not isinstance(raw, dict):
        raise AutomergeError("merge state response must be an object")
    status_raw = raw.get("merge_state_status")
    if status_raw is None:
        status_raw = raw.get("mergeStateStatus")
    if status_raw is None:
        status_raw = raw.get("mergeable_state")
    status = str(status_raw or "").strip().upper().replace(" ", "_")
    mergeable_raw = raw.get("mergeable")
    if isinstance(mergeable_raw, bool):
        mergeable = "MERGEABLE" if mergeable_raw else "CONFLICTING"
    else:
        mergeable = str(mergeable_raw or "").strip().upper()
    head_oid = raw.get("head_oid")
    if head_oid is None:
        head_oid = raw.get("headRefOid")
    if head_oid is None:
        head_oid = raw.get("head_sha")
    if head_oid is not None:
        head_oid = _require_nonempty_str(head_oid, "merge state head oid").lower()
    draft_raw = raw.get("draft")
    if draft_raw is None:
        draft_raw = raw.get("isDraft")
    draft = bool(draft_raw)
    state = str(raw.get("state") or "").strip().lower()
    return {
        "status": status,
        "mergeable": mergeable,
        "head_oid": head_oid,
        "draft": draft,
        "state": state,
    }


def parse_compare(raw: object) -> dict:
    if not isinstance(raw, dict):
        raise AutomergeError("compare response must be an object")
    status = str(raw.get("status") or "").strip().lower()
    ahead_by = raw.get("ahead_by")
    behind_by = raw.get("behind_by")
    if (
        not isinstance(ahead_by, int)
        or isinstance(ahead_by, bool)
        or ahead_by < 0
        or not isinstance(behind_by, int)
        or isinstance(behind_by, bool)
        or behind_by < 0
    ):
        raise AutomergeError("compare response missing ahead_by/behind_by")
    if status not in {"ahead", "behind", "diverged", "identical"}:
        raise AutomergeError(f"compare response has invalid status: {status!r}")
    behind = behind_by > 0 or status in {"behind", "diverged"}
    current = behind_by == 0 and status in {"ahead", "identical"}
    if behind:
        current = False
    return {
        "status": status,
        "ahead_by": ahead_by,
        "behind_by": behind_by,
        "behind": behind,
        "current": current,
    }


def _check_app_id(entry: dict) -> int | None:
    app = entry.get("app")
    if isinstance(app, dict):
        app_id = app.get("id")
    else:
        app_id = entry.get("app_id")
    if isinstance(app_id, int) and not isinstance(app_id, bool):
        return app_id
    return None


def _latest_entry(entries: list[dict], name: str) -> dict | None:
    matches: list[tuple[tuple[int, str, str, int], dict]] = []
    for index, entry in enumerate(entries):
        if entry.get("name") != name:
            continue
        raw_id = entry.get("id")
        numeric_id = raw_id if isinstance(raw_id, int) and not isinstance(raw_id, bool) else 0
        started = entry.get("started_at") if isinstance(entry.get("started_at"), str) else ""
        completed = (
            entry.get("completed_at")
            if isinstance(entry.get("completed_at"), str)
            else ""
        )
        matches.append(((numeric_id, started, completed, index), entry))
    if not matches:
        return None
    matches.sort(key=lambda item: item[0])
    return matches[-1][1]


def evaluate_check_runs(
    manifest: dict,
    pr_number: int,
    head_sha: str,
    check_runs: list[dict],
    workflow_runs: list[dict],
    jobs_for_run: Callable[[int], list[dict]],
) -> CheckResult:
    config = load_config(manifest)
    gate = manifest["gate"]
    required_checks = list(config["required_checks"])
    gate_context = gate["required_context"]
    gate_app_id = int(gate["app_id"])
    failed: list[str] = []
    pending: list[str] = []

    matching_checks: list[dict] = []
    for entry in check_runs:
        if not isinstance(entry, dict):
            continue
        name = entry.get("name")
        if not isinstance(name, str) or not name.strip():
            continue
        entry_head = entry.get("head_sha")
        if entry_head is not None and str(entry_head).lower() != head_sha:
            continue
        normalized = dict(entry)
        normalized["name"] = name.strip()
        matching_checks.append(normalized)

    for name in required_checks:
        latest = _latest_entry(matching_checks, name)
        if latest is None:
            pending.append(f"check:{name}:missing")
            continue
        if name == gate_context:
            app_id = _check_app_id(latest)
            if app_id is None:
                failed.append(f"check:{name}:app-missing")
                continue
            if app_id != gate_app_id:
                failed.append(f"check:{name}:app-mismatch:{app_id}")
                continue
        status = str(latest.get("status") or "").strip().lower()
        conclusion = str(latest.get("conclusion") or "").strip().lower()
        if status != "completed":
            pending.append(f"check:{name}:pending:{status or 'unknown'}")
            continue
        if conclusion != "success":
            failed.append(f"check:{name}:{conclusion or 'missing-conclusion'}")

    matching_runs: list[dict] = []
    for entry in workflow_runs:
        if not isinstance(entry, dict):
            continue
        if str(entry.get("head_sha") or "").lower() != head_sha:
            continue
        event = entry.get("event")
        if event is not None and str(event).strip().lower() != "pull_request":
            continue
        pull_requests = entry.get("pull_requests")
        if isinstance(pull_requests, list) and pull_requests:
            numbers: set[int] = set()
            for pull in pull_requests:
                if isinstance(pull, dict):
                    number = pull.get("number")
                    if isinstance(number, int) and not isinstance(number, bool):
                        numbers.add(number)
            if pr_number not in numbers:
                continue
        matching_runs.append(entry)

    valid_runs: list[tuple[int, dict]] = []
    for entry in matching_runs:
        run_id = entry.get("id")
        if isinstance(run_id, int) and not isinstance(run_id, bool):
            valid_runs.append((run_id, entry))
    if not valid_runs:
        pending.append("gate-run:missing")
    else:
        valid_runs.sort(key=lambda item: item[0])
        latest_run_id, latest_run = valid_runs[-1]
        run_status = str(latest_run.get("status") or "").strip().lower()
        run_conclusion = str(latest_run.get("conclusion") or "").strip().lower()
        if run_status != "completed":
            pending.append(f"gate-run:pending:{run_status or 'unknown'}")
        elif run_conclusion != "success":
            failed.append(f"gate-run:{run_conclusion or 'missing-conclusion'}")
        else:
            jobs = jobs_for_run(latest_run_id)
            gate_jobs = [
                job
                for job in jobs
                if isinstance(job, dict)
                and str(job.get("name") or "").strip() == gate["gate_job_name"]
            ]
            if not gate_jobs:
                pending.append("gate-job:missing")
            elif len(gate_jobs) > 1:
                failed.append("gate-job:duplicate")
            else:
                gate_job = gate_jobs[0]
                job_status = str(gate_job.get("status") or "").strip().lower()
                job_conclusion = str(gate_job.get("conclusion") or "").strip().lower()
                if job_status != "completed":
                    pending.append(f"gate-job:pending:{job_status or 'unknown'}")
                elif job_conclusion != "success":
                    failed.append(
                        f"gate-job:{job_conclusion or 'missing-conclusion'}"
                    )

    reasons = sorted(set(failed + pending))
    if failed:
        return CheckResult(status="failed", reasons=tuple(reasons))
    if pending:
        return CheckResult(status="pending", reasons=tuple(reasons))
    return CheckResult(status="passed", reasons=())


def evaluate_required_checks(
    api: Any,
    manifest: dict,
    pr_number: int,
    head_sha: str,
) -> CheckResult:
    gate = manifest["gate"]
    check_runs = api.list_check_runs(head_sha)
    if not isinstance(check_runs, list):
        raise AutomergeError("check runs response must be a list")
    workflow_runs = api.list_workflow_runs(gate["workflow"], event="pull_request")
    if not isinstance(workflow_runs, list):
        raise AutomergeError("workflow runs response must be a list")
    return evaluate_check_runs(
        manifest,
        pr_number,
        head_sha,
        check_runs,
        workflow_runs,
        api.get_run_jobs,
    )


def evaluate_candidate(
    api: Any,
    manifest: dict,
    pr: PullRequest,
    main_sha: str,
) -> Decision:
    config = load_config(manifest)
    branch = config["branch"]
    required_label = normalize_label(config["required_label"])
    hold_label = normalize_label(config["hold_label"])
    labels = pr.label_set

    if pr.number <= 0:
        raise AutomergeError("invalid pull request number")
    if pr.state and pr.state != "open":
        return Decision(
            kind="skip",
            state="skipped",
            reasons=(f"pr-state:{pr.state}",),
            head_sha=pr.head_sha,
        )
    if pr.base_ref != branch:
        return Decision(
            kind="skip",
            state="skipped",
            reasons=(f"base:{pr.base_ref}",),
            head_sha=pr.head_sha,
        )
    if required_label not in labels:
        return Decision(
            kind="skip",
            state="skipped",
            reasons=("missing-merge-label",),
            head_sha=pr.head_sha,
        )
    if hold_label in labels:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("hold-label",),
            head_sha=pr.head_sha,
        )
    if pr.draft:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("draft",),
            head_sha=pr.head_sha,
        )

    policy = ci_gate.compute_label_policy(manifest, list(pr.labels))
    if policy["missing_mandatory"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("missing-labels:" + ",".join(policy["missing_mandatory"]),),
            head_sha=pr.head_sha,
        )
    if policy["unsupported_merge_labels"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=(
                "unsupported-merge-label:"
                + ",".join(policy["unsupported_merge_labels"]),
            ),
            head_sha=pr.head_sha,
        )
    if policy["merge_policy"] == manifest["labels"]["merge_conflict"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("merge-label-conflict",),
            head_sha=pr.head_sha,
        )
    if policy["merge_policy"] != config["merge_method"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=(f"merge-policy:{policy['merge_policy']}",),
            head_sha=pr.head_sha,
        )

    merge_state = normalize_merge_state(api.get_merge_state(pr.number))
    observed_head = merge_state["head_oid"]
    if observed_head is not None and observed_head != pr.head_sha:
        raise StaleRaceError(
            f"head-moved:#{pr.number}:{pr.head_sha}->{observed_head}"
        )
    if merge_state["draft"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("draft",),
            head_sha=pr.head_sha,
        )
    if merge_state["state"] and merge_state["state"] != "open":
        return Decision(
            kind="skip",
            state="skipped",
            reasons=(f"pr-state:{merge_state['state']}",),
            head_sha=pr.head_sha,
        )
    status = merge_state["status"]
    if not status:
        status = "UNKNOWN"
    mergeable = merge_state["mergeable"]
    if mergeable in CONFLICTING_MERGEABLE or status == "DIRTY":
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("conflict",),
            head_sha=pr.head_sha,
        )
    if status == "DRAFT":
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=("draft",),
            head_sha=pr.head_sha,
        )

    compare = parse_compare(api.compare(main_sha, pr.head_sha))
    if compare["behind"]:
        return Decision(
            kind="behind",
            state="waiting",
            reasons=("behind-main",),
            head_sha=pr.head_sha,
            details={"behind_by": compare["behind_by"]},
        )
    if not compare["current"]:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=(f"base-state:{compare['status']}",),
            head_sha=pr.head_sha,
        )
    if status not in VALID_MERGE_STATES:
        return Decision(
            kind="waiting",
            state="waiting",
            reasons=(f"merge-state:{status}",),
            head_sha=pr.head_sha,
        )
    if status == "BEHIND":
        return Decision(
            kind="behind",
            state="waiting",
            reasons=("behind-main",),
            head_sha=pr.head_sha,
        )
    if status == "UNKNOWN" or mergeable == "UNKNOWN":
        reasons = []
        if status == "UNKNOWN":
            reasons.append("merge-state:UNKNOWN")
        if mergeable == "UNKNOWN":
            reasons.append("mergeable:UNKNOWN")
        return Decision(
            kind="waiting",
            state="waiting",
            reasons=tuple(sorted(reasons)),
            head_sha=pr.head_sha,
        )

    checks = evaluate_required_checks(api, manifest, pr.number, pr.head_sha)
    if checks.status == "failed":
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=checks.reasons,
            head_sha=pr.head_sha,
        )
    if checks.status != "passed":
        return Decision(
            kind="waiting",
            state="waiting",
            reasons=checks.reasons,
            head_sha=pr.head_sha,
        )

    if status == "CLEAN" and mergeable in {"", "MERGEABLE"}:
        return Decision(
            kind="ready",
            state="ready",
            reasons=(),
            head_sha=pr.head_sha,
        )
    if status == "CLEAN" and mergeable not in {"", "MERGEABLE"}:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=(f"mergeable:{mergeable}",),
            head_sha=pr.head_sha,
        )
    if status in {"BLOCKED", "UNSTABLE", "HAS_HOOKS"}:
        return Decision(
            kind="blocked",
            state="blocked",
            reasons=(f"merge-state:{status}",),
            head_sha=pr.head_sha,
        )
    return Decision(
        kind="blocked",
        state="blocked",
        reasons=(f"merge-state:{status}",),
        head_sha=pr.head_sha,
    )


def _delete_branch_with_retry(
    api: Any,
    manifest: dict,
    branch_ref: str,
    sleep_fn: Callable[[float], None],
    retries: list[dict],
) -> tuple[bool, str]:
    policy = retry_policy(manifest)
    for attempt in range(1, policy.max_attempts + 1):
        try:
            api.delete_branch(branch_ref)
            return True, ""
        except GitHubError as exc:
            if exc.status == 404:
                return True, ""
            if not is_retryable_github_error(exc):
                return False, f"branch-delete-failed:{exc}"
            if attempt >= policy.max_attempts:
                return False, f"branch-delete-retry-exhausted:{exc}"
            delay = policy.delay(attempt)
            retries.append(
                {
                    "attempt": attempt,
                    "reason": f"branch-delete:{exc}",
                    "delay_seconds": delay,
                }
            )
            sleep_fn(delay)
    return False, "branch-delete-retry-exhausted"


def perform_merge(
    api: Any,
    manifest: dict,
    repository: str,
    candidate: PullRequest,
    main_sha: str,
    *,
    dry_run: bool,
    sleep_fn: Callable[[float], None],
    retries: list[dict],
) -> tuple[Decision, dict]:
    config = load_config(manifest)
    final_main = api.get_main_sha(config["branch"])
    if final_main != main_sha:
        raise StaleRaceError(f"main-moved:{main_sha}->{final_main}")
    fresh_raw = api.get_pull(candidate.number)
    fresh_pr = parse_pull(fresh_raw)
    if fresh_pr.head_sha != candidate.head_sha:
        raise StaleRaceError(
            f"head-moved:#{candidate.number}:{candidate.head_sha}->{fresh_pr.head_sha}"
        )
    final_decision = evaluate_candidate(api, manifest, fresh_pr, final_main)
    if final_decision.kind != "ready":
        if final_decision.kind == "behind":
            raise StaleRaceError(f"base-moved:#{candidate.number}")
        return final_decision, {}
    if dry_run:
        return (
            Decision(
                kind="would-merge",
                state="would-merge",
                reasons=("dry-run",),
                head_sha=fresh_pr.head_sha,
            ),
            {},
        )
    merge_main = api.get_main_sha(config["branch"])
    if merge_main != final_main:
        raise StaleRaceError(f"main-moved:{final_main}->{merge_main}")
    try:
        response = api.merge_pull(
            candidate.number,
            fresh_pr.head_sha,
            config["merge_method"],
        )
    except GitHubError as exc:
        message = str(exc)
        if exc.status == 409:
            raise StaleRaceError(f"merge-stale-head:#{candidate.number}:{message}") from exc
        if exc.status == 422 and "head branch was modified" in message.lower():
            raise StaleRaceError(f"merge-stale-head:#{candidate.number}") from exc
        if exc.status in {405, 422}:
            return (
                Decision(
                    kind="blocked",
                    state="blocked",
                    reasons=(f"merge-rejected:{message}",),
                    head_sha=fresh_pr.head_sha,
                ),
                {},
            )
        raise
    if not isinstance(response, dict) or response.get("merged") is not True:
        return (
            Decision(
                kind="blocked",
                state="blocked",
                reasons=("merge-response-invalid",),
                head_sha=fresh_pr.head_sha,
            ),
            {},
        )

    detail: dict[str, Any] = {
        "number": candidate.number,
        "head_sha": fresh_pr.head_sha,
        "merge_method": config["merge_method"],
        "merge_commit_sha": response.get("sha") if isinstance(response.get("sha"), str) else "",
    }
    warnings: list[str] = []
    same_repo = fresh_pr.head_repo == repository if fresh_pr.head_repo else True
    if config["delete_branch"] and same_repo and fresh_pr.head_ref != config["branch"]:
        deleted, warning = _delete_branch_with_retry(
            api, manifest, fresh_pr.head_ref, sleep_fn, retries
        )
        detail["branch_deleted"] = deleted
        if warning:
            warnings.append(warning)
    elif config["delete_branch"] and not same_repo:
        detail["branch_deleted"] = False
        warnings.append(f"branch-delete-skipped-fork:{fresh_pr.head_repo}")
    else:
        detail["branch_deleted"] = False
    if warnings:
        detail["warnings"] = sorted(set(warnings))
    return (
        Decision(
            kind="merged",
            state="merged",
            reasons=("merged",),
            head_sha=fresh_pr.head_sha,
        ),
        detail,
    )


def perform_update(
    api: Any,
    manifest: dict,
    candidate: PullRequest,
    main_sha: str,
    *,
    dry_run: bool,
    sleep_fn: Callable[[float], None],
    update_api: Any | None = None,
) -> tuple[Decision, dict]:
    config = load_config(manifest)
    if not dry_run and update_api is None:
        update_env = str(config.get("update_token_env", UPDATE_TOKEN_ENV))
        raise UpdateTokenError(
            f"{update_env} is required to update pull request #{candidate.number}"
        )
    final_main = api.get_main_sha(config["branch"])
    if final_main != main_sha:
        raise StaleRaceError(f"main-moved:{main_sha}->{final_main}")
    if dry_run:
        return (
            Decision(
                kind="would-update",
                state="would-update",
                reasons=("dry-run", "behind-main"),
                head_sha=candidate.head_sha,
            ),
            {},
        )
    try:
        update_api.update_branch(candidate.number, candidate.head_sha)
    except GitHubError as exc:
        if exc.status == 409:
            raise StaleRaceError(
                f"update-stale-head:#{candidate.number}:{exc}"
            ) from exc
        if exc.status == 422:
            try:
                refreshed = parse_pull(api.get_pull(candidate.number))
            except GitHubError:
                refreshed = None
            if refreshed is not None and refreshed.head_sha != candidate.head_sha:
                raise StaleRaceError(
                    f"update-head-moved:#{candidate.number}"
                ) from exc
            return (
                Decision(
                    kind="blocked",
                    state="blocked",
                    reasons=(f"update-conflict:{exc}",),
                    head_sha=candidate.head_sha,
                ),
                {},
            )
        raise
    refreshed_head = candidate.head_sha
    try:
        refreshed = parse_pull(api.get_pull(candidate.number))
        refreshed_head = refreshed.head_sha
    except GitHubError:
        pass
    detail = {
        "number": candidate.number,
        "previous_head_sha": candidate.head_sha,
        "head_sha": refreshed_head,
        "revalidate_required": True,
    }
    return (
        Decision(
            kind="updated",
            state="updated",
            reasons=("branch-updated",),
            head_sha=refreshed_head,
        ),
        detail,
    )


def _queue_report(
    pr: PullRequest,
    decision: Decision,
    state: str | None = None,
    extra_reasons: tuple[str, ...] = (),
    details: dict[str, Any] | None = None,
) -> dict:
    reasons = list(decision.reasons)
    for reason in extra_reasons:
        if reason not in reasons:
            reasons.append(reason)
    report: dict[str, Any] = {
        "number": pr.number,
        "title": pr.title,
        "state": state or decision.state,
        "head_sha": decision.head_sha,
        "created_at": pr.created_at,
        "reasons": sorted(reasons),
        "html_url": pr.html_url,
    }
    if details:
        report["details"] = details
    elif decision.details:
        report["details"] = decision.details
    return report


def _error_result(
    repository: str,
    reason: str,
    attempts: int,
    retries: list[dict],
    *,
    branch: str = "main",
    main_sha: str = "",
    queue: list[dict] | None = None,
) -> dict:
    return {
        "schema_version": 1,
        "ok": False,
        "action": "error",
        "repository": repository,
        "branch": branch,
        "main_sha": main_sha,
        "selected_pr": None,
        "merged": None,
        "updated": None,
        "queue": queue or [],
        "blocked": [
            entry for entry in (queue or []) if entry.get("state") == "blocked"
        ],
        "reasons": [reason],
        "attempts": attempts,
        "retries": retries,
        "warnings": [],
    }


def reconcile_once(
    api: Any,
    manifest: dict,
    repository: str,
    *,
    dry_run: bool,
    sleep_fn: Callable[[float], None],
    retries: list[dict],
    update_api: Any | None = None,
) -> dict:
    config = load_config(manifest)
    branch = config["branch"]
    main_sha = api.get_main_sha(branch)
    if not isinstance(main_sha, str) or not main_sha.strip():
        raise AutomergeError("main SHA response is invalid")
    main_sha = main_sha.strip().lower()

    raw_pulls = api.list_open_pulls(branch)
    if not isinstance(raw_pulls, list):
        raise AutomergeError("open pulls response must be a list")

    listed: list[PullRequest] = []
    for raw in raw_pulls:
        if not isinstance(raw, dict):
            continue
        try:
            pr = parse_pull(raw)
        except AutomergeError:
            continue
        if pr.base_ref != branch:
            continue
        if pr.state and pr.state != "open":
            continue
        if normalize_label(config["required_label"]) not in pr.label_set:
            continue
        listed.append(pr)

    candidates: list[PullRequest] = []
    for pr in sorted(listed, key=queue_sort_key):
        try:
            fresh = parse_pull(api.get_pull(pr.number))
        except GitHubError as exc:
            if exc.status == 404:
                continue
            raise
        if fresh.base_ref != branch or (fresh.state and fresh.state != "open"):
            continue
        if normalize_label(config["required_label"]) not in fresh.label_set:
            continue
        candidates.append(fresh)
    candidates.sort(key=queue_sort_key)

    plans: list[tuple[PullRequest, Decision]] = []
    for pr in candidates:
        try:
            decision = evaluate_candidate(api, manifest, pr, main_sha)
        except GitHubError as exc:
            if exc.status == 404:
                continue
            raise
        if decision.kind == "skip":
            continue
        plans.append((pr, decision))

    if not plans:
        return {
            "schema_version": 1,
            "ok": True,
            "action": "idle",
            "repository": repository,
            "branch": branch,
            "main_sha": main_sha,
            "selected_pr": None,
            "merged": None,
            "updated": None,
            "queue": [],
            "blocked": [],
            "reasons": [],
            "attempts": 1,
            "retries": retries,
            "warnings": [],
        }

    action_index: int | None = None
    action_kind = ""
    for index, (_pr, decision) in enumerate(plans):
        if decision.kind in {"blocked"}:
            continue
        action_index = index
        action_kind = decision.kind
        break

    reports: list[dict] = []
    if action_index is None:
        for pr, decision in plans:
            reports.append(_queue_report(pr, decision))
        action = "blocked"
        selected_number = None
        queue_stop_reason = ""
    else:
        selected_pr, selected_decision = plans[action_index]
        selected_number = selected_pr.number
        if action_kind == "waiting":
            queue_stop_reason = f"queue-wait:#{selected_pr.number}"
        else:
            queue_stop_reason = f"serialized-after:#{selected_pr.number}"
        for index, (pr, decision) in enumerate(plans):
            if index < action_index:
                reports.append(_queue_report(pr, decision))
                continue
            if index > action_index:
                if decision.kind == "blocked":
                    reports.append(_queue_report(pr, decision))
                else:
                    reports.append(
                        _queue_report(
                            pr,
                            decision,
                            state="queued",
                            extra_reasons=(queue_stop_reason,),
                        )
                    )
                continue

        if action_kind in {"waiting"}:
            reports.append(_queue_report(selected_pr, selected_decision))
            action = "waiting"
        elif action_kind in {"behind"}:
            updated_decision, detail = perform_update(
                api,
                manifest,
                selected_pr,
                main_sha,
                dry_run=dry_run,
                sleep_fn=sleep_fn,
                update_api=update_api,
            )
            reports.append(
                _queue_report(selected_pr, updated_decision, details=detail)
            )
            if updated_decision.kind == "would-update":
                action = "would-update"
            elif updated_decision.kind == "updated":
                action = "updated"
            elif updated_decision.kind == "waiting":
                action = "waiting"
            else:
                action = "blocked"
        elif action_kind == "ready":
            merged_decision, detail = perform_merge(
                api,
                manifest,
                repository,
                selected_pr,
                main_sha,
                dry_run=dry_run,
                sleep_fn=sleep_fn,
                retries=retries,
            )
            reports.append(
                _queue_report(selected_pr, merged_decision, details=detail)
            )
            if merged_decision.kind == "would-merge":
                action = "would-merge"
            elif merged_decision.kind == "merged":
                action = "merged"
            elif merged_decision.kind == "waiting":
                action = "waiting"
            else:
                action = "blocked"
        else:
            reports.append(_queue_report(selected_pr, selected_decision))
            action = "blocked"

    reports.sort(key=lambda entry: (entry.get("created_at", ""), entry["number"]))
    merged_entry = next(
        (entry for entry in reports if entry["number"] == selected_number and entry["state"] == "merged"),
        None,
    )
    updated_entry = next(
        (entry for entry in reports if entry["number"] == selected_number and entry["state"] == "updated"),
        None,
    )
    merged_detail = merged_entry.get("details") if merged_entry else None
    updated_detail = updated_entry.get("details") if updated_entry else None
    if selected_number is None:
        selected_number = None
    warnings: list[str] = []
    if isinstance(merged_detail, dict):
        warnings.extend(str(item) for item in merged_detail.get("warnings", []))

    return {
        "schema_version": 1,
        "ok": True,
        "action": action,
        "repository": repository,
        "branch": branch,
        "main_sha": main_sha,
        "selected_pr": selected_number,
        "merged": (
            {
                "number": selected_number,
                "head_sha": merged_detail.get("head_sha", ""),
                "merge_commit_sha": merged_detail.get("merge_commit_sha", ""),
                "merge_method": merged_detail.get("merge_method", ""),
                "branch_deleted": bool(merged_detail.get("branch_deleted")),
            }
            if isinstance(merged_detail, dict)
            else None
        ),
        "updated": (
            {
                "number": selected_number,
                "previous_head_sha": updated_detail.get("previous_head_sha", ""),
                "head_sha": updated_detail.get("head_sha", ""),
                "revalidate_required": True,
            }
            if isinstance(updated_detail, dict)
            else None
        ),
        "queue": reports,
        "blocked": [
            entry for entry in reports if entry.get("state") == "blocked"
        ],
        "reasons": [],
        "attempts": 1,
        "retries": retries,
        "warnings": sorted(set(warnings)),
    }


def reconcile(
    api: Any,
    manifest: dict,
    repository: str,
    *,
    dry_run: bool = False,
    sleep_fn: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] | None = None,
    update_api: Any | None = None,
) -> dict:
    policy = retry_policy(manifest)
    retries: list[dict] = []
    attempts = 0
    last_main = ""
    while True:
        attempts += 1
        try:
            result = reconcile_once(
                api,
                manifest,
                repository,
                dry_run=dry_run,
                sleep_fn=sleep_fn,
                retries=retries,
                update_api=update_api,
            )
            result["attempts"] = attempts
            result["retries"] = retries
            return result
        except StaleRaceError as exc:
            reason = str(exc)
            if attempts >= policy.max_attempts:
                return _error_result(
                    repository,
                    f"retry-exhausted:{reason}",
                    attempts,
                    retries,
                    branch=load_config(manifest)["branch"],
                    main_sha=last_main,
                )
            delay = policy.delay(attempts)
            retries.append(
                {"attempt": attempts, "reason": reason, "delay_seconds": delay}
            )
            if log is not None:
                log(
                    f"retry {attempts}/{policy.max_attempts} after {reason}; "
                    f"backoff {delay:g}s"
                )
            sleep_fn(delay)
        except GitHubError as exc:
            if not is_retryable_github_error(exc):
                return _error_result(
                    repository,
                    f"api-error:{exc}",
                    attempts,
                    retries,
                    branch=load_config(manifest)["branch"],
                )
            if attempts >= policy.max_attempts:
                return _error_result(
                    repository,
                    f"retry-exhausted:{exc}",
                    attempts,
                    retries,
                    branch=load_config(manifest)["branch"],
                )
            delay = policy.delay(attempts)
            retries.append(
                {"attempt": attempts, "reason": str(exc), "delay_seconds": delay}
            )
            if log is not None:
                log(
                    f"retry {attempts}/{policy.max_attempts} after {exc}; "
                    f"backoff {delay:g}s"
                )
            sleep_fn(delay)
        except UpdateTokenError as exc:
            return _error_result(
                repository,
                f"config:missing:update-token:{exc}",
                attempts,
                retries,
                branch=load_config(manifest)["branch"],
            )
        except AutomergeError as exc:
            return _error_result(
                repository,
                f"controller-error:{exc}",
                attempts,
                retries,
                branch=load_config(manifest)["branch"],
            )


def format_summary(result: dict) -> str:
    lines = ["### Automerge", ""]
    action = result.get("action", "")
    lines.append(f"- Result: {'PASS' if result.get('ok') else 'FAIL'}")
    lines.append(f"- Action: {action}")
    lines.append(f"- Main: {result.get('main_sha', '')}")
    if result.get("selected_pr") is not None:
        lines.append(f"- Selected pull request: #{result['selected_pr']}")
    if result.get("merged"):
        merged = result["merged"]
        lines.append(
            f"- Merged #{merged.get('number')} at {merged.get('head_sha', '')} "
            f"({merged.get('merge_method', '')}, branch deleted: "
            f"{'yes' if merged.get('branch_deleted') else 'no'})"
        )
    if result.get("updated"):
        updated = result["updated"]
        lines.append(
            f"- Updated #{updated.get('number')} from "
            f"{updated.get('previous_head_sha', '')} to "
            f"{updated.get('head_sha', '')}; revalidation required"
        )
    reasons = result.get("reasons", [])
    if reasons:
        lines.append("- Reasons: " + ", ".join(f"`{item}`" for item in reasons))
    queue = result.get("queue", [])
    if queue:
        lines.append("")
        lines.append("| PR | State | Head | Reasons |")
        lines.append("| --- | --- | --- | --- |")
        for entry in queue:
            head = str(entry.get("head_sha", ""))
            reasons_text = ", ".join(entry.get("reasons", [])) or "-"
            reasons_text = reasons_text.replace("|", "\\|")
            lines.append(
                f"| #{entry.get('number')} | {entry.get('state')} | "
                f"`{head[:12]}` | {reasons_text} |"
            )
    else:
        lines.append("- Queue: empty")
    blocked = result.get("blocked", [])
    if blocked:
        lines.append("")
        lines.append(
            "- Blocked pull requests: "
            + ", ".join(f"#{entry['number']}" for entry in blocked)
        )
    warnings = result.get("warnings", [])
    if warnings:
        lines.append("- Warnings: " + "; ".join(str(item) for item in warnings))
    if result.get("attempts", 1) > 1:
        lines.append(f"- Attempts: {result.get('attempts')}")
    return "\n".join(lines) + "\n"


def format_annotations(result: dict) -> list[str]:
    annotations: list[str] = []
    action = result.get("action", "")
    if not result.get("ok"):
        reasons = ", ".join(str(item) for item in result.get("reasons", []))
        annotations.append(f"::error title=Automerge failed::{reasons}")
        return annotations
    selected = result.get("selected_pr")
    if action == "merged" and selected is not None:
        annotations.append(
            f"::notice title=Automerge merged #{selected}::"
            f"Merged {result['merged'].get('head_sha', '')} with squash"
        )
    elif action == "updated" and selected is not None:
        annotations.append(
            f"::notice title=Automerge updated #{selected}::"
            "Branch updated with main; full CI gate revalidation required"
        )
    elif action == "waiting" and selected is not None:
        entry = next(
            (item for item in result.get("queue", []) if item["number"] == selected),
            None,
        )
        reasons = ", ".join(entry.get("reasons", [])) if entry else ""
        annotations.append(
            f"::notice title=Automerge waiting #{selected}::{reasons}"
        )
    for entry in result.get("blocked", []):
        reasons = ", ".join(entry.get("reasons", []))
        annotations.append(
            f"::warning title=Automerge blocked #{entry['number']}::{reasons}"
        )
    return annotations


def derive_graphql_url(api_url: str) -> str:
    base = api_url.rstrip("/")
    if base.endswith("/api/v3"):
        return base[: -len("/api/v3")] + "/api/graphql"
    return base + "/graphql"


class GitHubAPI:
    """Minimal GitHub REST/GraphQL client with explicit mutation methods."""

    def __init__(
        self,
        repository: str,
        token: str,
        api_url: str = "https://api.github.com",
        graphql_url: str | None = None,
        timeout: int = 30,
    ) -> None:
        if "/" not in repository:
            raise ConfigError(f"invalid repository: {repository!r}")
        self.repository = repository
        self.owner, self.name = repository.split("/", 1)
        if not self.owner or not self.name:
            raise ConfigError(f"invalid repository: {repository!r}")
        self.token = token
        self.api_url = api_url.rstrip("/")
        self.graphql_url = (
            graphql_url if graphql_url else derive_graphql_url(self.api_url)
        )
        self.timeout = timeout

    def __repr__(self) -> str:
        return (
            f"GitHubAPI(repository={self.repository!r}, "
            f"api_url={self.api_url!r})"
        )

    def request(
        self,
        method: str,
        path: str,
        payload: Any = None,
        *,
        absolute_url: str | None = None,
    ) -> Any:
        url = absolute_url if absolute_url is not None else f"{self.api_url}{path}"
        data = None
        if payload is not None:
            data = json.dumps(payload).encode("utf-8")
        headers = {
            "Accept": "application/vnd.github+json",
            "Authorization": f"Bearer {self.token}",
            "User-Agent": "reflect-automerge",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        if data is not None:
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(
            url, data=data, method=method, headers=headers
        )
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as response:
                raw = response.read()
        except urllib.error.HTTPError as exc:
            raw = exc.read().decode("utf-8", errors="replace")
            message = raw
            try:
                parsed = json.loads(raw)
                if isinstance(parsed, dict) and parsed.get("message"):
                    message = str(parsed["message"])
            except json.JSONDecodeError:
                pass
            raise GitHubError(
                exc.code, f"{method} {path or url} failed with HTTP {exc.code}: {message}"
            ) from exc
        except (urllib.error.URLError, TimeoutError, OSError) as exc:
            reason = getattr(exc, "reason", exc)
            raise GitHubError(0, f"{method} {path or url} failed: {reason}") from exc
        if not raw:
            return None
        try:
            return json.loads(raw)
        except json.JSONDecodeError as exc:
            raise GitHubError(0, f"{method} {path or url} returned invalid JSON") from exc

    def paginate(
        self,
        path: str,
        key: str | None = None,
        per_page: int = 100,
    ) -> list:
        results: list = []
        page = 1
        while page <= 100:
            separator = "&" if "?" in path else "?"
            data = self.request(
                "GET", f"{path}{separator}per_page={per_page}&page={page}"
            )
            if isinstance(data, list):
                items = data
            elif key and isinstance(data, dict):
                items = data.get(key) or []
            else:
                items = []
            if not isinstance(items, list):
                raise GitHubError(0, f"GET {path}: expected list payload")
            results.extend(items)
            if len(items) < per_page:
                break
            page += 1
        return results

    def get_main_sha(self, branch: str = "main") -> str:
        quoted = urllib.parse.quote(branch, safe="/")
        data = self.request("GET", f"/repos/{self.repository}/git/ref/heads/{quoted}")
        if not isinstance(data, dict):
            raise GitHubError(0, "branch ref response is not an object")
        obj = data.get("object")
        if not isinstance(obj, dict) or not isinstance(obj.get("sha"), str):
            raise GitHubError(0, f"branch ref response for {branch} missing SHA")
        return obj["sha"]

    def list_open_pulls(self, branch: str = "main") -> list:
        query = urllib.parse.urlencode(
            {
                "state": "open",
                "base": branch,
                "sort": "created",
                "direction": "asc",
            }
        )
        return self.paginate(f"/repos/{self.repository}/pulls?{query}")

    def get_pull(self, number: int) -> dict:
        data = self.request("GET", f"/repos/{self.repository}/pulls/{number}")
        if not isinstance(data, dict):
            raise GitHubError(0, "pull response is not an object")
        return data

    def get_merge_state(self, number: int) -> dict:
        query = (
            "query($owner: String!, $name: String!, $number: Int!) { "
            "repository(owner: $owner, name: $name) { "
            "pullRequest(number: $number) { "
            "mergeStateStatus mergeable headRefOid baseRefOid isDraft state "
            "} } }"
        )
        payload = {
            "query": query,
            "variables": {
                "owner": self.owner,
                "name": self.name,
                "number": number,
            },
        }
        data = self.request(
            "POST",
            "/graphql",
            payload,
            absolute_url=self.graphql_url,
        )
        if not isinstance(data, dict):
            raise GitHubError(0, "GraphQL merge state response is not an object")
        errors = data.get("errors")
        if isinstance(errors, list) and errors:
            messages = "; ".join(
                str(error.get("message", error)) if isinstance(error, dict) else str(error)
                for error in errors
            )
            raise GitHubError(0, f"GraphQL merge state error: {messages}")
        data_obj = data.get("data")
        repo_obj = data_obj.get("repository") if isinstance(data_obj, dict) else None
        pull = repo_obj.get("pullRequest") if isinstance(repo_obj, dict) else None
        if not isinstance(pull, dict):
            raise GitHubError(0, f"GraphQL merge state missing pull request #{number}")
        return {
            "merge_state_status": pull.get("mergeStateStatus"),
            "mergeable": pull.get("mergeable"),
            "head_oid": pull.get("headRefOid"),
            "base_oid": pull.get("baseRefOid"),
            "draft": pull.get("isDraft"),
            "state": pull.get("state"),
        }

    def compare(self, base_sha: str, head_sha: str) -> dict:
        base = urllib.parse.quote(base_sha, safe="")
        head = urllib.parse.quote(head_sha, safe="")
        data = self.request(
            "GET", f"/repos/{self.repository}/compare/{base}...{head}"
        )
        if not isinstance(data, dict):
            raise GitHubError(0, "compare response is not an object")
        return data

    def list_check_runs(self, head_sha: str) -> list:
        return self.paginate(
            f"/repos/{self.repository}/commits/{head_sha}/check-runs",
            key="check_runs",
        )

    def list_workflow_runs(self, workflow: str, event: str | None = None) -> list:
        quoted = urllib.parse.quote(workflow, safe="")
        path = f"/repos/{self.repository}/actions/workflows/{quoted}/runs"
        if event:
            path += f"?event={urllib.parse.quote(event, safe='')}"
        return self.paginate(path, key="workflow_runs")

    def get_run_jobs(self, run_id: int) -> list:
        return self.paginate(
            f"/repos/{self.repository}/actions/runs/{run_id}/jobs",
            key="jobs",
        )

    def update_branch(self, number: int, expected_head_sha: str) -> dict:
        data = self.request(
            "PUT",
            f"/repos/{self.repository}/pulls/{number}/update-branch",
            {"expected_head_sha": expected_head_sha},
        )
        return data if isinstance(data, dict) else {}

    def merge_pull(self, number: int, sha: str, merge_method: str) -> dict:
        data = self.request(
            "PUT",
            f"/repos/{self.repository}/pulls/{number}/merge",
            {"sha": sha, "merge_method": merge_method},
        )
        if not isinstance(data, dict):
            raise GitHubError(0, "merge response is not an object")
        return data

    def delete_branch(self, ref: str) -> bool:
        quoted = urllib.parse.quote(ref, safe="/")
        self.request(
            "DELETE",
            f"/repos/{self.repository}/git/refs/heads/{quoted}",
        )
        return True


def load_manifest(path: Path | str | None = None) -> dict:
    target = DEFAULT_MANIFEST_PATH if path is None else Path(path)
    try:
        return ci_gate.load_manifest(target)
    except ci_gate.ManifestError as problem:
        raise ConfigError(str(problem)) from problem


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Deterministic fail-closed automerge controller"
    )
    parser.add_argument(
        "--repository",
        default=os.environ.get("GITHUB_REPOSITORY", ""),
        help="owner/repo; defaults to GITHUB_REPOSITORY",
    )
    parser.add_argument(
        "--token",
        default=os.environ.get("GITHUB_TOKEN", ""),
        help="GitHub token; defaults to GITHUB_TOKEN",
    )
    parser.add_argument(
        "--update-token",
        default=None,
        help=(
            "GitHub token used only for update-branch calls; defaults to "
            f"{UPDATE_TOKEN_ENV}"
        ),
    )
    parser.add_argument(
        "--api-url",
        default=os.environ.get("GITHUB_API_URL", "https://api.github.com"),
    )
    parser.add_argument(
        "--graphql-url",
        default=os.environ.get("GITHUB_GRAPHQL_URL", ""),
    )
    parser.add_argument(
        "--manifest",
        default=os.environ.get("AUTOMERGE_MANIFEST", str(DEFAULT_MANIFEST_PATH)),
    )
    parser.add_argument(
        "--summary-file",
        default=os.environ.get("GITHUB_STEP_SUMMARY", ""),
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="classify candidates without updating, merging, or deleting branches",
    )
    return parser


def log_line(message: str) -> None:
    print(message, file=sys.stderr)


def main(argv: list[str] | None = None) -> int:
    args = build_argument_parser().parse_args(argv)
    missing: list[str] = []
    if not args.repository:
        missing.append("repository")
    if not args.token:
        missing.append("token")
    if missing:
        result = _error_result(
            args.repository,
            "config:missing:" + ",".join(sorted(missing)),
            0,
            [],
        )
        print(json.dumps(result, sort_keys=True, indent=2))
        print(
            f"::error title=Automerge configuration::{result['reasons'][0]}",
            file=sys.stderr,
        )
        return 1
    try:
        manifest = load_manifest(args.manifest)
        config = load_config(manifest)
    except ConfigError as problem:
        result = _error_result(args.repository, f"manifest-invalid:{problem}", 0, [])
        print(json.dumps(result, sort_keys=True, indent=2))
        print(
            f"::error title=Automerge manifest::{result['reasons'][0]}",
            file=sys.stderr,
        )
        return 1
    update_env = str(config.get("update_token_env", UPDATE_TOKEN_ENV))
    update_token = (
        args.update_token
        if args.update_token is not None
        else os.environ.get(update_env, "")
    )
    update_token = update_token.strip()
    try:
        api = GitHubAPI(
            args.repository,
            args.token,
            api_url=args.api_url,
            graphql_url=args.graphql_url or None,
        )
        update_api = (
            GitHubAPI(
                args.repository,
                update_token,
                api_url=args.api_url,
                graphql_url=args.graphql_url or None,
            )
            if update_token
            else None
        )
    except ConfigError as problem:
        result = _error_result(args.repository, f"config:invalid:{problem}", 0, [])
        print(json.dumps(result, sort_keys=True, indent=2))
        print(
            f"::error title=Automerge configuration::{result['reasons'][0]}",
            file=sys.stderr,
        )
        return 1
    result = reconcile(
        api,
        manifest,
        args.repository,
        dry_run=args.dry_run,
        log=log_line,
        update_api=update_api,
    )
    print(json.dumps(result, sort_keys=True, indent=2))
    for annotation in format_annotations(result):
        print(annotation, file=sys.stderr)
    if args.summary_file:
        try:
            with open(args.summary_file, "a", encoding="utf-8") as handle:
                handle.write(format_summary(result))
        except OSError as problem:
            log_line(f"automerge: cannot write summary: {problem}")
            if result.get("ok"):
                return 1
    if not result.get("ok"):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
