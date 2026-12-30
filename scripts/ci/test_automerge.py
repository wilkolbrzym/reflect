#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/automerge.py."""

from __future__ import annotations

import contextlib
import copy
import hashlib
import importlib.util
import io
import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT_DIR = Path(__file__).resolve().parent
AUTOMERGE = SCRIPT_DIR / "automerge.py"
SELECTOR = SCRIPT_DIR / "select_tests.py"


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


automerge = load_module("automerge", AUTOMERGE)
select_tests = load_module("select_tests_automerge_test", SELECTOR)

REPO = "wilkolbrzym/reflect"
PRIMARY_TOKEN = "primary-token-7c1f"
UPDATE_TOKEN = "update-token-3e9a"
_DEFAULT_UPDATE_API = object()


def sha_for(tag: str) -> str:
    return hashlib.sha256(tag.encode("utf-8")).hexdigest()[:40]


MAIN = sha_for("main")
DOC_LABELS = ["type: docs", "area: docs", "merge when green"]
PR_HEAD = sha_for("pr-head")


def manifest_copy() -> dict:
    return copy.deepcopy(automerge.load_manifest(ROOT / ".github" / "ci_manifest.json"))


def make_pr(
    number: int,
    *,
    labels: list[str] | None = None,
    created_at: str = "2026-01-01T00:00:00Z",
    head_sha: str | None = None,
    branch: str | None = None,
    draft: bool = False,
    base: str = "main",
    state: str = "open",
    repo: str = REPO,
    title: str | None = None,
) -> dict:
    return {
        "number": number,
        "title": title if title is not None else f"docs: change {number}",
        "state": state,
        "draft": draft,
        "created_at": created_at,
        "labels": [{"name": name} for name in (DOC_LABELS if labels is None else labels)],
        "head": {
            "sha": head_sha or sha_for(f"pr-{number}"),
            "ref": branch or f"feature/pr-{number}",
            "repo": {"full_name": repo},
        },
        "base": {"ref": base, "sha": MAIN},
        "html_url": f"https://github.com/{REPO}/pull/{number}",
    }


def make_check(
    name: str = "CI gate",
    *,
    check_id: int = 1,
    head_sha: str = PR_HEAD,
    status: str = "completed",
    conclusion: str = "success",
    app_id: int | None = 15368,
    include_app: bool = True,
) -> dict:
    entry: dict = {
        "id": check_id,
        "name": name,
        "status": status,
        "conclusion": conclusion,
        "head_sha": head_sha,
    }
    if include_app and app_id is not None:
        entry["app"] = {"id": app_id}
    return entry


def make_workflow_run(
    run_id: int,
    head_sha: str,
    pr_number: int,
    *,
    status: str = "completed",
    conclusion: str = "success",
    event: str = "pull_request",
) -> dict:
    return {
        "id": run_id,
        "head_sha": head_sha,
        "status": status,
        "conclusion": conclusion,
        "event": event,
        "pull_requests": [{"number": pr_number}],
        "path": ".github/workflows/ci.yml",
    }


def make_gate_jobs(
    *,
    status: str = "completed",
    conclusion: str = "success",
    include_gate: bool = True,
    duplicate_gate: bool = False,
) -> list[dict]:
    jobs = [
        {
            "id": 1,
            "name": "Select relevant tests",
            "status": "completed",
            "conclusion": "success",
        },
        {
            "id": 2,
            "name": "Style and architecture",
            "status": "completed",
            "conclusion": "success",
        },
    ]
    if include_gate:
        jobs.append(
            {
                "id": 3,
                "name": "CI gate",
                "status": status,
                "conclusion": conclusion,
            }
        )
    if duplicate_gate:
        jobs.append(
            {
                "id": 4,
                "name": "CI gate",
                "status": status,
                "conclusion": conclusion,
            }
        )
    return jobs


def _resolve_value(value, *args, sequence_dicts: bool = False):
    if callable(value):
        return value(*args)
    if isinstance(value, BaseException):
        raise value
    if isinstance(value, list) and value:
        first = value[0]
        if isinstance(first, BaseException) or (
            sequence_dicts and isinstance(first, dict)
        ) or (not sequence_dicts and isinstance(first, list)):
            current = value.pop(0) if len(value) > 1 else value[0]
            if isinstance(current, BaseException):
                raise current
            return current
    return value


def _copy(value):
    try:
        return copy.deepcopy(value)
    except Exception:
        return value


class FakeAPI:
    def __init__(self) -> None:
        self.main_shas: list[str] | object = [MAIN]
        self.pulls: dict[int, dict] = {}
        self.list_order: list[int] | None = None
        self.pull_sequences: dict[int, object] = {}
        self.merge_states: dict[int, object] = {}
        self.compares: dict[tuple[str, str], object] = {}
        self.check_runs: dict[str, object] = {}
        self.workflow_runs: object = []
        self.run_jobs: dict[int, object] = {}
        self.calls: list[tuple] = []
        self.main_calls = 0
        self.next_check_id = 10
        self.next_run_id = 500
        self.update_handler = None
        self.merge_handler = None
        self.delete_handler = None

    def add_pr(self, number: int, **overrides) -> dict:
        pr = make_pr(number, **overrides)
        self.pulls[number] = pr
        return pr

    def green(
        self,
        number: int,
        *,
        head_sha: str | None = None,
        app_id: int | None = 15368,
        include_app: bool = True,
        check_id: int | None = None,
        run_id: int | None = None,
        job_status: str = "completed",
        job_conclusion: str = "success",
    ) -> None:
        pr = self.pulls[number]
        sha = head_sha or pr["head"]["sha"]
        self.next_check_id += 1
        cid = check_id if check_id is not None else self.next_check_id
        check = make_check(
            check_id=cid,
            head_sha=sha,
            app_id=app_id,
            include_app=include_app,
        )
        existing = self.check_runs.get(sha)
        if callable(existing) or isinstance(existing, BaseException):
            raise AssertionError("cannot use green() with sequenced check runs")
        checks = list(existing) if isinstance(existing, list) else []
        checks.append(check)
        self.check_runs[sha] = checks
        if run_id is None:
            self.next_run_id += 1
            run_id = self.next_run_id
        if not isinstance(self.workflow_runs, list):
            raise AssertionError("cannot use green() with custom workflow_runs")
        self.workflow_runs.append(make_workflow_run(run_id, sha, number))
        self.run_jobs[run_id] = make_gate_jobs(
            status=job_status, conclusion=job_conclusion
        )

    def get_main_sha(self, branch: str = "main") -> str:
        assert branch == "main"
        self.main_calls += 1
        if callable(self.main_shas):
            value = self.main_shas(self)
        elif isinstance(self.main_shas, list):
            value = self.main_shas.pop(0) if len(self.main_shas) > 1 else self.main_shas[0]
        else:
            value = self.main_shas
        if isinstance(value, BaseException):
            raise value
        return str(value)

    def list_open_pulls(self, branch: str = "main") -> list:
        assert branch == "main"
        self.calls.append(("list_open_pulls",))
        numbers = self.list_order if self.list_order is not None else sorted(self.pulls)
        result = []
        for number in numbers:
            pr = self.pulls.get(number)
            if not isinstance(pr, dict):
                continue
            if pr.get("state", "open") != "open" or pr.get("merged"):
                continue
            result.append(copy.deepcopy(pr))
        return result

    def get_pull(self, number: int) -> dict:
        self.calls.append(("get_pull", number))
        if number in self.pull_sequences:
            value = _resolve_value(
                self.pull_sequences[number], sequence_dicts=True
            )
            if isinstance(value, BaseException):
                raise value
            return _copy(value)
        pr = self.pulls.get(number)
        if pr is None:
            raise automerge.GitHubError(404, f"pull request #{number} not found")
        return copy.deepcopy(pr)

    def get_merge_state(self, number: int) -> dict:
        self.calls.append(("get_merge_state", number))
        if number in self.merge_states:
            value = _resolve_value(self.merge_states[number], sequence_dicts=True)
            if isinstance(value, BaseException):
                raise value
            return _copy(value)
        pr = self.pulls.get(number)
        if pr is None:
            raise automerge.GitHubError(404, f"pull request #{number} not found")
        return {
            "merge_state_status": "CLEAN",
            "mergeable": "MERGEABLE",
            "head_oid": pr["head"]["sha"],
            "draft": pr.get("draft", False),
            "state": str(pr.get("state", "open")).upper(),
        }

    def compare(self, base: str, head: str) -> dict:
        self.calls.append(("compare", base, head))
        key = (base, head)
        if key in self.compares:
            value = _resolve_value(self.compares[key], sequence_dicts=True)
            if isinstance(value, BaseException):
                raise value
            return _copy(value)
        return {"status": "ahead", "ahead_by": 1, "behind_by": 0}

    def list_check_runs(self, head_sha: str) -> list:
        self.calls.append(("list_check_runs", head_sha))
        value = self.check_runs.get(head_sha, [])
        value = _resolve_value(value, self, head_sha)
        if isinstance(value, BaseException):
            raise value
        return _copy(value)

    def list_workflow_runs(self, workflow: str, event: str | None = None) -> list:
        self.calls.append(("list_workflow_runs", workflow, event))
        value = self.workflow_runs
        value = _resolve_value(value, self, workflow, event)
        if isinstance(value, BaseException):
            raise value
        return _copy(value)

    def get_run_jobs(self, run_id: int) -> list:
        self.calls.append(("get_run_jobs", run_id))
        value = self.run_jobs.get(run_id, [])
        value = _resolve_value(value, self, run_id)
        if isinstance(value, BaseException):
            raise value
        return _copy(value)

    def update_branch(self, number: int, expected_head_sha: str) -> dict:
        self.calls.append(("update_branch", number, expected_head_sha))
        if self.update_handler is not None:
            value = self.update_handler(self, number, expected_head_sha)
            if isinstance(value, BaseException):
                raise value
            return value if isinstance(value, dict) else {}
        return {"message": "Updating pull request branch."}

    def merge_pull(self, number: int, sha: str, merge_method: str) -> dict:
        self.calls.append(("merge_pull", number, sha, merge_method))
        if self.merge_handler is not None:
            value = self.merge_handler(self, number, sha, merge_method)
            if isinstance(value, BaseException):
                raise value
            return value if isinstance(value, dict) else {}
        pr = self.pulls.get(number)
        if pr is None or pr.get("state") != "open":
            raise automerge.GitHubError(405, "Pull Request is not mergeable")
        if pr["head"]["sha"] != sha:
            raise automerge.GitHubError(409, "Head branch was modified")
        pr["state"] = "closed"
        pr["merged"] = True
        return {"merged": True, "sha": sha_for(f"merge-{number}")}

    def delete_branch(self, ref: str) -> bool:
        self.calls.append(("delete_branch", ref))
        if self.delete_handler is not None:
            value = self.delete_handler(self, ref)
            if isinstance(value, BaseException):
                raise value
            return bool(value)
        return True

    def count(self, name: str) -> int:
        return len([call for call in self.calls if call[0] == name])

    def named(self, name: str) -> list[tuple]:
        return [call for call in self.calls if call[0] == name]


class FakeClock:
    def __init__(self) -> None:
        self.sleeps: list[float] = []

    def sleep(self, seconds: float) -> None:
        self.sleeps.append(seconds)


def run(
    api: FakeAPI,
    *,
    dry_run: bool = False,
    manifest: dict | None = None,
    clock: FakeClock | None = None,
    update_api: object = _DEFAULT_UPDATE_API,
) -> dict:
    clock = clock or FakeClock()
    if update_api is _DEFAULT_UPDATE_API:
        update_api = api
    return automerge.reconcile(
        api,
        manifest or manifest_copy(),
        REPO,
        dry_run=dry_run,
        sleep_fn=clock.sleep,
        update_api=update_api,
    )


@contextlib.contextmanager
def update_env(value: str | None):
    previous = os.environ.get("AUTOMERGE_UPDATE_TOKEN")
    if value is None:
        os.environ.pop("AUTOMERGE_UPDATE_TOKEN", None)
    else:
        os.environ["AUTOMERGE_UPDATE_TOKEN"] = value
    try:
        yield
    finally:
        if previous is None:
            os.environ.pop("AUTOMERGE_UPDATE_TOKEN", None)
        else:
            os.environ["AUTOMERGE_UPDATE_TOKEN"] = previous


def invoke_cli(argv: list[str]) -> tuple[int, str, str]:
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = automerge.main(argv)
    return code, stdout.getvalue(), stderr.getvalue()


def queue_entry(result: dict, number: int) -> dict:
    for entry in result.get("queue", []):
        if entry.get("number") == number:
            return entry
    raise AssertionError(f"missing queue entry for #{number}: {result.get('queue')}")


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    manifest = manifest_copy()

    # Manifest contract validation and legacy trusted-base compatibility.
    check(
        automerge.ci_gate.validate_manifest(copy.deepcopy(manifest)) == manifest,
        "automerge manifest validates",
    )
    legacy = copy.deepcopy(manifest)
    legacy.pop("automerge")
    try:
        automerge.ci_gate.validate_manifest(copy.deepcopy(legacy))
    except automerge.ci_gate.ManifestError as problem:
        check("missing automerge config" in str(problem), f"local legacy manifest error: {problem}")
    else:
        check(False, "local manifest without automerge must fail")
    check(
        automerge.ci_gate.validate_manifest(
            copy.deepcopy(legacy), require_workflow_contracts=False
        )
        == legacy,
        "trusted legacy base manifest without automerge is tolerated",
    )
    legacy_token = copy.deepcopy(manifest)
    legacy_token["automerge"].pop("update_token_env")
    try:
        automerge.ci_gate.validate_manifest(copy.deepcopy(legacy_token))
    except automerge.ci_gate.ManifestError as problem:
        check(
            "automerge missing keys: update_token_env" in str(problem),
            f"local manifest without update token env: {problem}",
        )
    else:
        check(False, "local manifest without update token env must fail")
    check(
        automerge.ci_gate.validate_manifest(
            copy.deepcopy(legacy_token), require_workflow_contracts=False
        )
        == legacy_token,
        "trusted base manifest without update token env is tolerated",
    )
    malformed_token = copy.deepcopy(manifest)
    malformed_token["automerge"]["update_token_env"] = "OTHER_UPDATE_TOKEN"
    try:
        automerge.ci_gate.validate_manifest(
            copy.deepcopy(malformed_token), require_workflow_contracts=False
        )
    except automerge.ci_gate.ManifestError as problem:
        check(
            "automerge.update_token_env must be AUTOMERGE_UPDATE_TOKEN" in str(problem),
            f"malformed legacy update token env: {problem}",
        )
    else:
        check(False, "malformed legacy update token env must fail")
    mutations: list[tuple[str, object, str]] = []

    def mutate(label: str, fn, expected: str) -> None:
        candidate = copy.deepcopy(manifest)
        fn(candidate)
        mutations.append((label, candidate, expected))

    mutate(
        "branch drift",
        lambda data: data["automerge"].__setitem__("branch", "develop"),
        "automerge.branch must be main",
    )
    mutate(
        "required label drift",
        lambda data: data["automerge"].__setitem__("required_label", "merge now"),
        "automerge.required_label must match labels.merge_instruction",
    )
    mutate(
        "hold label drift",
        lambda data: data["automerge"].__setitem__("hold_label", "stop"),
        "automerge.hold_label must match labels.hold",
    )
    mutate(
        "rebase method",
        lambda data: data["automerge"].__setitem__("merge_method", "rebase"),
        "automerge.merge_method must be squash",
    )
    mutate(
        "delete branch false",
        lambda data: data["automerge"].__setitem__("delete_branch", False),
        "automerge.delete_branch must be true",
    )
    mutate(
        "update branch false",
        lambda data: data["automerge"].__setitem__("update_branch", False),
        "automerge.update_branch must be true",
    )
    mutate(
        "update token env drift",
        lambda data: data["automerge"].__setitem__(
            "update_token_env", "OTHER_UPDATE_TOKEN"
        ),
        "automerge.update_token_env must be AUTOMERGE_UPDATE_TOKEN",
    )
    mutate(
        "merge batch size",
        lambda data: data["automerge"].__setitem__("max_merges_per_run", 2),
        "automerge.max_merges_per_run must be 1",
    )
    mutate(
        "schedule not a divisor",
        lambda data: data["automerge"].__setitem__("schedule_minutes", 7),
        "automerge.schedule_minutes must divide 60",
    )
    mutate(
        "required checks missing gate",
        lambda data: data["automerge"].__setitem__("required_checks", ["Other"]),
        "automerge.required_checks must include gate.required_context",
    )
    mutate(
        "required checks duplicate",
        lambda data: data["automerge"].__setitem__(
            "required_checks", ["CI gate", "CI gate"]
        ),
        "automerge.required_checks entries must be unique",
    )
    mutate(
        "retry attempts zero",
        lambda data: data["automerge"]["retry"].__setitem__("max_attempts", 0),
        "automerge.retry.max_attempts must be an integer >= 1",
    )
    mutate(
        "retry attempts high",
        lambda data: data["automerge"]["retry"].__setitem__("max_attempts", 11),
        "automerge.retry.max_attempts must be at most 10",
    )
    mutate(
        "retry negative backoff",
        lambda data: data["automerge"]["retry"].__setitem__("backoff_seconds", -1),
        "automerge.retry.backoff_seconds must be an integer >= 0",
    )
    mutate(
        "retry max below base",
        lambda data: data["automerge"]["retry"].__setitem__(
            "max_backoff_seconds", 0
        ),
        "automerge.retry.max_backoff_seconds must be >= backoff_seconds",
    )
    mutate(
        "retry max high",
        lambda data: data["automerge"]["retry"].__setitem__(
            "max_backoff_seconds", 4000
        ),
        "automerge.retry.max_backoff_seconds must be at most 3600",
    )
    mutate(
        "retry unknown key",
        lambda data: data["automerge"]["retry"].__setitem__("jitter", 1),
        "automerge.retry has unknown keys",
    )
    mutate(
        "retry missing key",
        lambda data: data["automerge"]["retry"].pop("backoff_seconds"),
        "automerge.retry missing keys",
    )
    mutate(
        "automerge unknown key",
        lambda data: data["automerge"].__setitem__("force", True),
        "automerge has unknown keys",
    )
    mutate(
        "automerge missing key",
        lambda data: data["automerge"].pop("workflow"),
        "automerge missing keys",
    )
    for label, candidate, expected in mutations:
        try:
            automerge.ci_gate.validate_manifest(candidate)
        except automerge.ci_gate.ManifestError as problem:
            check(expected in str(problem), f"manifest {label}: expected {expected!r}, got {problem}")
        else:
            check(False, f"manifest {label}: expected ManifestError")

    # Selector parity constants.
    labels_config = manifest["labels"]
    automerge_config = manifest["automerge"]
    check(
        select_tests.MERGE_INSTRUCTION_LABEL == automerge_config["required_label"],
        "selector merge instruction parity",
    )
    check(
        select_tests.HOLD_MERGE_LABEL == automerge_config["hold_label"],
        "selector hold label parity",
    )
    check(
        select_tests.DEFAULT_MERGE_POLICY == labels_config["default_merge_policy"],
        "selector default merge policy parity",
    )
    check(
        select_tests.MERGE_CONFLICT_POLICY == labels_config["merge_conflict"],
        "selector merge conflict parity",
    )
    check(
        select_tests.MERGE_LABELS == labels_config["merge_choices"],
        "selector merge choices parity",
    )
    check(
        automerge.derive_graphql_url("https://api.github.com")
        == "https://api.github.com/graphql",
        "GraphQL URL default derivation",
    )
    check(
        automerge.derive_graphql_url("https://example.test/api/v3")
        == "https://example.test/api/graphql",
        "GraphQL URL enterprise derivation",
    )
    check(
        automerge.is_retryable_github_error(automerge.GitHubError(502, "bad gateway")),
        "5xx retryable",
    )
    check(
        not automerge.is_retryable_github_error(automerge.GitHubError(403, "forbidden")),
        "plain 403 not retryable",
    )
    check(
        automerge.is_retryable_github_error(
            automerge.GitHubError(403, "API rate limit exceeded")
        ),
        "rate limit 403 retryable",
    )
    check(
        automerge.RetryPolicy(3, 30.0, 300.0).delay(1) == 30.0
        and automerge.RetryPolicy(3, 30.0, 300.0).delay(2) == 60.0
        and automerge.RetryPolicy(3, 30.0, 300.0).delay(5) == 300.0,
        "exponential retry backoff is capped",
    )

    # Basic ready merge with squash, branch deletion, and exact SHA pinning.
    api = FakeAPI()
    api.add_pr(10)
    api.green(10)
    result = run(api)
    check(result["ok"] is True and result["action"] == "merged", f"basic merge: {result}")
    check(
        ("merge_pull", 10, sha_for("pr-10"), "squash") in api.named("merge_pull"),
        f"merge payload pins head and squash: {api.named('merge_pull')}",
    )
    check(
        api.named("delete_branch") == [("delete_branch", "feature/pr-10")],
        f"branch deleted after merge: {api.named('delete_branch')}",
    )
    check(result["merged"]["branch_deleted"] is True, "merged result records branch deletion")
    check(result["selected_pr"] == 10, "selected pull request recorded")
    check(queue_entry(result, 10)["state"] == "merged", "queue reports merged state")
    summary = automerge.format_summary(result)
    check("Result: PASS" in summary and "Merged #10" in summary, f"merge summary: {summary}")
    annotations = automerge.format_annotations(result)
    check(
        any("Automerge merged #10" in item for item in annotations),
        f"merge annotation: {annotations}",
    )

    # Dry run classifies without mutation.
    api = FakeAPI()
    api.add_pr(11)
    api.green(11)
    result = run(api, dry_run=True)
    check(result["action"] == "would-merge", f"dry-run ready: {result}")
    check(api.count("merge_pull") == 0 and api.count("delete_branch") == 0, "dry-run no merge")
    check(queue_entry(result, 11)["state"] == "would-merge", "dry-run queue state")

    # Static eligibility blocks.
    api = FakeAPI()
    api.add_pr(1, labels=["type: docs", "area: docs"])
    api.green(1)
    result = run(api)
    check(result["action"] == "idle" and api.count("merge_pull") == 0, "missing opt-in label ignored")

    api = FakeAPI()
    api.add_pr(2, labels=["type: docs", "area: docs", "merge when green", "do not merge"])
    api.green(2)
    result = run(api)
    check(
        result["action"] == "blocked"
        and queue_entry(result, 2)["state"] == "blocked"
        and "hold-label" in queue_entry(result, 2)["reasons"]
        and api.count("merge_pull") == 0,
        f"hold label blocks: {result}",
    )
    check(
        any("Automerge blocked #2" in item for item in automerge.format_annotations(result)),
        "blocked annotation surfaced",
    )

    api = FakeAPI()
    api.add_pr(3, draft=True)
    api.green(3)
    result = run(api)
    check(
        result["action"] == "blocked"
        and "draft" in queue_entry(result, 3)["reasons"]
        and api.count("merge_pull") == 0,
        f"draft blocks: {result}",
    )

    for label, policy, expected in (
        ("merge: rebase", "rebase", "merge-policy:rebase"),
        ("merge: merge commit", "merge_commit", "merge-policy:merge_commit"),
    ):
        api = FakeAPI()
        api.add_pr(4, labels=DOC_LABELS + [label])
        api.green(4)
        result = run(api)
        check(
            result["action"] == "blocked"
            and expected in queue_entry(result, 4)["reasons"]
            and api.count("merge_pull") == 0,
            f"{label} blocks with {expected}: {result}",
        )

    api = FakeAPI()
    api.add_pr(5, labels=DOC_LABELS + ["merge: squash", "merge: rebase"])
    api.green(5)
    result = run(api)
    check(
        "merge-label-conflict" in queue_entry(result, 5)["reasons"]
        and api.count("merge_pull") == 0,
        f"conflicting merge labels block: {result}",
    )

    api = FakeAPI()
    api.add_pr(6, labels=DOC_LABELS + ["merge: custom"])
    api.green(6)
    result = run(api)
    check(
        any("unsupported-merge-label" in reason for reason in queue_entry(result, 6)["reasons"]),
        f"unsupported merge label blocks: {result}",
    )

    api = FakeAPI()
    api.add_pr(7, labels=["type: docs", "merge when green"])
    api.green(7)
    result = run(api)
    check(
        any("missing-labels:area:" in reason for reason in queue_entry(result, 7)["reasons"]),
        f"missing mandatory area label blocks: {result}",
    )

    api = FakeAPI()
    api.add_pr(8, base="release")
    api.green(8)
    result = run(api)
    check(result["action"] == "idle" and api.count("merge_pull") == 0, "non-main base ignored")

    # Required check states and exact-head evidence.
    api = FakeAPI()
    api.add_pr(20)
    api.check_runs[api.pulls[20]["head"]["sha"]] = [
        make_check(check_id=1, head_sha=api.pulls[20]["head"]["sha"], status="in_progress", conclusion="")
    ]
    api.workflow_runs = [
        make_workflow_run(
            500,
            api.pulls[20]["head"]["sha"],
            20,
            status="in_progress",
            conclusion="",
        )
    ]
    result = run(api)
    check(
        result["action"] == "waiting"
        and api.count("merge_pull") == 0
        and any("check:CI gate:pending" in reason for reason in queue_entry(result, 20)["reasons"]),
        f"pending check waits: {result}",
    )

    for conclusion in ("failure", "cancelled", "skipped", "neutral", "timed_out"):
        api = FakeAPI()
        api.add_pr(21)
        sha = api.pulls[21]["head"]["sha"]
        api.check_runs[sha] = [
            make_check(check_id=1, head_sha=sha, conclusion=conclusion)
        ]
        api.workflow_runs = [
            make_workflow_run(
                500,
                sha,
                21,
                conclusion="success" if conclusion != "cancelled" else "cancelled",
            )
        ]
        api.run_jobs[500] = make_gate_jobs(
            conclusion="success" if conclusion != "cancelled" else "cancelled"
        )
        result = run(api)
        check(
            result["action"] == "blocked"
            and api.count("merge_pull") == 0
            and any(conclusion in reason for reason in queue_entry(result, 21)["reasons"]),
            f"{conclusion} check blocks: {result}",
        )

    api = FakeAPI()
    api.add_pr(22)
    sha = api.pulls[22]["head"]["sha"]
    api.check_runs[sha] = []
    api.workflow_runs = [make_workflow_run(500, sha, 22)]
    api.run_jobs[500] = make_gate_jobs()
    result = run(api)
    check(
        result["action"] == "waiting"
        and "check:CI gate:missing" in queue_entry(result, 22)["reasons"],
        f"missing check waits: {result}",
    )

    api = FakeAPI()
    api.add_pr(23)
    sha = api.pulls[23]["head"]["sha"]
    api.check_runs[sha] = [make_check(check_id=1, head_sha=sha, app_id=999)]
    api.workflow_runs = [make_workflow_run(500, sha, 23)]
    api.run_jobs[500] = make_gate_jobs()
    result = run(api)
    check(
        result["action"] == "blocked"
        and any("app-mismatch:999" in reason for reason in queue_entry(result, 23)["reasons"]),
        f"wrong check app blocks: {result}",
    )

    api = FakeAPI()
    api.add_pr(24)
    sha = api.pulls[24]["head"]["sha"]
    api.check_runs[sha] = [make_check(check_id=1, head_sha=sha, include_app=False)]
    api.workflow_runs = [make_workflow_run(500, sha, 24)]
    api.run_jobs[500] = make_gate_jobs()
    result = run(api)
    check(
        result["action"] == "blocked"
        and any("app-missing" in reason for reason in queue_entry(result, 24)["reasons"]),
        f"missing check app blocks: {result}",
    )

    # A stale successful check cannot satisfy a newer pending/failed CI run.
    for label, run_status, run_conclusion, expected_action, expected_reason in (
        ("newer pending run", "in_progress", "", "waiting", "gate-run:pending"),
        ("newer failed run", "completed", "failure", "blocked", "gate-run:failure"),
        ("newer cancelled run", "completed", "cancelled", "blocked", "gate-run:cancelled"),
    ):
        api = FakeAPI()
        api.add_pr(25)
        sha = api.pulls[25]["head"]["sha"]
        api.check_runs[sha] = [make_check(check_id=1, head_sha=sha)]
        api.workflow_runs = [
            make_workflow_run(500, sha, 25),
            make_workflow_run(
                600, sha, 25, status=run_status, conclusion=run_conclusion
            ),
        ]
        api.run_jobs[500] = make_gate_jobs()
        result = run(api)
        check(
            result["action"] == expected_action
            and api.count("merge_pull") == 0
            and any(expected_reason in reason for reason in queue_entry(result, 25)["reasons"]),
            f"{label}: {result}",
        )

    api = FakeAPI()
    api.add_pr(26)
    sha = api.pulls[26]["head"]["sha"]
    api.check_runs[sha] = [make_check(check_id=1, head_sha=sha)]
    api.workflow_runs = []
    result = run(api)
    check(
        result["action"] == "waiting"
        and "gate-run:missing" in queue_entry(result, 26)["reasons"],
        f"missing CI run waits: {result}",
    )

    for label, jobs, expected_action, expected_reason in (
        ("gate job missing", make_gate_jobs(include_gate=False), "waiting", "gate-job:missing"),
        ("gate job pending", make_gate_jobs(status="in_progress", conclusion=""), "waiting", "gate-job:pending"),
        ("gate job failed", make_gate_jobs(conclusion="failure"), "blocked", "gate-job:failure"),
        ("gate job cancelled", make_gate_jobs(conclusion="cancelled"), "blocked", "gate-job:cancelled"),
        ("gate job duplicate", make_gate_jobs(duplicate_gate=True), "blocked", "gate-job:duplicate"),
    ):
        api = FakeAPI()
        api.add_pr(27)
        sha = api.pulls[27]["head"]["sha"]
        api.check_runs[sha] = [make_check(check_id=1, head_sha=sha)]
        api.workflow_runs = [make_workflow_run(500, sha, 27)]
        api.run_jobs[500] = jobs
        result = run(api)
        check(
            result["action"] == expected_action
            and api.count("merge_pull") == 0
            and any(expected_reason in reason for reason in queue_entry(result, 27)["reasons"]),
            f"{label}: {result}",
        )

    # Latest rerun success supersedes older failures; stale-head checks ignored.
    api = FakeAPI()
    api.add_pr(28)
    sha = api.pulls[28]["head"]["sha"]
    api.check_runs[sha] = [
        make_check(check_id=1, head_sha=sha, conclusion="failure"),
        make_check(check_id=2, head_sha=sha, conclusion="success"),
    ]
    api.workflow_runs = [
        make_workflow_run(500, sha, 28, conclusion="failure"),
        make_workflow_run(600, sha, 28, conclusion="success"),
    ]
    api.run_jobs[600] = make_gate_jobs()
    result = run(api)
    check(result["action"] == "merged", f"latest rerun success merges: {result}")

    api = FakeAPI()
    api.add_pr(29)
    sha = api.pulls[29]["head"]["sha"]
    api.check_runs[sha] = [make_check(check_id=1, head_sha=sha_for("other"))]
    api.workflow_runs = [make_workflow_run(500, sha, 29)]
    api.run_jobs[500] = make_gate_jobs()
    result = run(api)
    check(
        result["action"] == "waiting"
        and "check:CI gate:missing" in queue_entry(result, 29)["reasons"],
        f"stale-head check ignored: {result}",
    )

    # Docs-only changes still require the exact same CI gate.
    api = FakeAPI()
    api.add_pr(30)
    result = run(api)
    check(
        result["action"] == "waiting"
        and api.count("merge_pull") == 0
        and any("gate-run:missing" in reason for reason in queue_entry(result, 30)["reasons"]),
        f"docs-only without gate waits: {result}",
    )
    api.green(30)
    result = run(api)
    check(result["action"] == "merged", f"docs-only with green gate merges: {result}")

    # mergeStateStatus must be CLEAN; conflicts win before behind updates.
    for status, expected_action, expected_reason in (
        ("BLOCKED", "blocked", "merge-state:BLOCKED"),
        ("UNSTABLE", "blocked", "merge-state:UNSTABLE"),
        ("HAS_HOOKS", "blocked", "merge-state:HAS_HOOKS"),
        ("UNKNOWN", "waiting", "merge-state:UNKNOWN"),
    ):
        api = FakeAPI()
        api.add_pr(31)
        api.green(31)
        api.merge_states[31] = {
            "merge_state_status": status,
            "mergeable": "MERGEABLE",
            "head_oid": api.pulls[31]["head"]["sha"],
        }
        result = run(api)
        check(
            result["action"] == expected_action
            and api.count("merge_pull") == 0
            and api.count("update_branch") == 0
            and any(expected_reason in reason for reason in queue_entry(result, 31)["reasons"]),
            f"merge state {status}: {result}",
        )

    api = FakeAPI()
    api.add_pr(32)
    api.green(32)
    api.merge_states[32] = {
        "merge_state_status": "DIRTY",
        "mergeable": "CONFLICTING",
        "head_oid": api.pulls[32]["head"]["sha"],
    }
    api.compares[(MAIN, api.pulls[32]["head"]["sha"])] = {
        "status": "diverged",
        "ahead_by": 1,
        "behind_by": 2,
    }
    result = run(api)
    check(
        result["action"] == "blocked"
        and "conflict" in queue_entry(result, 32)["reasons"]
        and api.count("update_branch") == 0
        and api.count("merge_pull") == 0,
        f"conflict preflight blocks before update: {result}",
    )

    api = FakeAPI()
    api.add_pr(33)
    api.green(33)
    api.merge_states[33] = {
        "merge_state_status": "CLEAN",
        "mergeable": "UNKNOWN",
        "head_oid": api.pulls[33]["head"]["sha"],
    }
    result = run(api)
    check(
        result["action"] == "waiting"
        and "mergeable:UNKNOWN" in queue_entry(result, 33)["reasons"]
        and api.count("merge_pull") == 0,
        f"unknown mergeable waits: {result}",
    )

    # Behind branches are updated with main and never merged stale.
    api = FakeAPI()
    api.add_pr(40)
    old_sha = api.pulls[40]["head"]["sha"]
    api.green(40, head_sha=old_sha)
    api.compares[(MAIN, old_sha)] = {
        "status": "diverged",
        "ahead_by": 1,
        "behind_by": 2,
    }
    result = run(api)
    check(
        result["action"] == "updated"
        and api.named("update_branch") == [("update_branch", 40, old_sha)]
        and api.count("merge_pull") == 0,
        f"behind branch updates without merge: {result}",
    )
    check(result["updated"]["revalidate_required"] is True, "update records revalidation")

    # Next run sees updated head; old-head green checks cannot merge it.
    new_sha = sha_for("updated-40")
    api.pulls[40]["head"]["sha"] = new_sha
    api.compares[(MAIN, new_sha)] = {"status": "ahead", "ahead_by": 2, "behind_by": 0}
    result = run(api)
    check(
        result["action"] == "waiting"
        and api.count("merge_pull") == 0
        and any("gate-run:missing" in reason for reason in queue_entry(result, 40)["reasons"]),
        f"updated head requires fresh gate: {result}",
    )
    api.green(40, head_sha=new_sha)
    result = run(api)
    check(
        result["action"] == "merged"
        and ("merge_pull", 40, new_sha, "squash") in api.named("merge_pull"),
        f"updated head merges only with fresh gate: {result}",
    )

    # Missing update token fails closed when an update is required and never
    # falls back to the primary client; dry-run still classifies.
    api = FakeAPI()
    api.add_pr(39)
    old_sha = api.pulls[39]["head"]["sha"]
    api.green(39, head_sha=old_sha)
    api.compares[(MAIN, old_sha)] = {
        "status": "diverged",
        "ahead_by": 1,
        "behind_by": 1,
    }
    result = run(api, update_api=None)
    check(
        result["ok"] is False
        and result["action"] == "error"
        and len(result["reasons"]) == 1
        and result["reasons"][0].startswith(
            "config:missing:update-token:AUTOMERGE_UPDATE_TOKEN"
        )
        and "#39" in result["reasons"][0]
        and api.count("update_branch") == 0
        and api.count("merge_pull") == 0,
        f"missing update token fails closed: {result}",
    )
    check(
        "config:missing:update-token" in automerge.format_summary(result),
        "missing update token summary includes diagnostic",
    )
    result = run(api, dry_run=True, update_api=None)
    check(
        result["ok"] is True
        and result["action"] == "would-update"
        and api.count("update_branch") == 0,
        f"dry-run behind does not require update token: {result}",
    )

    # Update conflicts block; update race re-evaluates on the retry.
    api = FakeAPI()
    api.add_pr(41)
    old_sha = api.pulls[41]["head"]["sha"]
    api.green(41, head_sha=old_sha)
    api.compares[(MAIN, old_sha)] = {"status": "diverged", "ahead_by": 1, "behind_by": 1}
    api.update_handler = lambda api, number, expected: automerge.GitHubError(422, "merge conflict")
    result = run(api)
    check(
        result["action"] == "blocked"
        and any("update-conflict" in reason for reason in queue_entry(result, 41)["reasons"])
        and api.count("merge_pull") == 0,
        f"update conflict blocks: {result}",
    )

    api = FakeAPI()
    api.add_pr(42)
    old_sha = api.pulls[42]["head"]["sha"]
    api.green(42, head_sha=old_sha)
    api.compares[(MAIN, old_sha)] = {"status": "diverged", "ahead_by": 1, "behind_by": 1}
    new_sha = sha_for("updated-42")

    def race_update(api, number, expected):
        api.pulls[number]["head"]["sha"] = new_sha
        return automerge.GitHubError(422, "Head branch was modified")

    api.update_handler = race_update
    api.compares[(MAIN, new_sha)] = {"status": "ahead", "ahead_by": 2, "behind_by": 0}
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["ok"] is True
        and result["action"] == "waiting"
        and result["attempts"] == 2
        and clock.sleeps == [30.0]
        and api.count("merge_pull") == 0,
        f"update race retries and revalidates: {result}, sleeps={clock.sleeps}",
    )

    # Update race that lands on a green updated head merges only that exact head.
    api = FakeAPI()
    api.add_pr(43)
    old_sha = api.pulls[43]["head"]["sha"]
    api.green(43, head_sha=old_sha)
    api.compares[(MAIN, old_sha)] = {"status": "diverged", "ahead_by": 1, "behind_by": 1}
    new_sha = sha_for("updated-43")
    api.green(43, head_sha=new_sha)

    def green_race_update(api, number, expected):
        api.pulls[number]["head"]["sha"] = new_sha
        return automerge.GitHubError(422, "Head branch was modified")

    api.update_handler = green_race_update
    api.compares[(MAIN, new_sha)] = {"status": "ahead", "ahead_by": 2, "behind_by": 0}
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "merged"
        and result["attempts"] == 2
        and clock.sleeps == [30.0]
        and ("merge_pull", 43, new_sha, "squash") in api.named("merge_pull"),
        f"update race revalidates updated green head: {result}",
    )

    # Main moving before merge aborts and re-evaluates against the new base.
    api = FakeAPI()
    api.add_pr(44)
    head_sha = api.pulls[44]["head"]["sha"]
    api.green(44, head_sha=head_sha)
    moved = sha_for("moved-main")
    api.main_shas = [MAIN, moved, moved, moved, moved]
    api.compares[(MAIN, head_sha)] = {"status": "ahead", "ahead_by": 1, "behind_by": 0}
    api.compares[(moved, head_sha)] = {"status": "diverged", "ahead_by": 1, "behind_by": 1}
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "updated"
        and result["attempts"] == 2
        and clock.sleeps == [30.0]
        and api.count("merge_pull") == 0
        and api.named("update_branch") == [("update_branch", 44, head_sha)],
        f"main move retries and updates: {result}, sleeps={clock.sleeps}",
    )

    # A second main check immediately before merge closes the evaluation window.
    api = FakeAPI()
    api.add_pr(441)
    head_sha = api.pulls[441]["head"]["sha"]
    api.green(441, head_sha=head_sha)
    moved = sha_for("late-moved-main")
    api.main_shas = [MAIN, MAIN, moved, moved, moved, moved]
    api.compares[(MAIN, head_sha)] = {"status": "ahead", "ahead_by": 1, "behind_by": 0}
    api.compares[(moved, head_sha)] = {"status": "diverged", "ahead_by": 1, "behind_by": 1}
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "updated"
        and result["attempts"] == 2
        and clock.sleeps == [30.0]
        and api.count("merge_pull") == 0
        and api.named("update_branch") == [("update_branch", 441, head_sha)],
        f"late main move retries and updates: {result}, sleeps={clock.sleeps}",
    )

    # Stale head observed in merge state is retried, then waits for new-head CI.
    api = FakeAPI()
    api.add_pr(45)
    old_sha = api.pulls[45]["head"]["sha"]
    api.green(45, head_sha=old_sha)
    new_sha = sha_for("moved-head-45")
    api.pulls[45]["head"]["sha"] = new_sha
    api.compares[(MAIN, new_sha)] = {"status": "ahead", "ahead_by": 1, "behind_by": 0}
    api.merge_states[45] = [
        {"merge_state_status": "CLEAN", "mergeable": "MERGEABLE", "head_oid": old_sha},
        {"merge_state_status": "CLEAN", "mergeable": "MERGEABLE", "head_oid": new_sha},
    ]
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "waiting"
        and result["attempts"] == 2
        and clock.sleeps == [30.0]
        and api.count("merge_pull") == 0,
        f"stale head race waits for new head: {result}, sleeps={clock.sleeps}",
    )

    # Merge 409 race is bounded and never deletes branches or merges stale.
    api = FakeAPI()
    api.add_pr(46)
    api.green(46)
    api.merge_handler = lambda api, number, sha, method: automerge.GitHubError(
        409, "Head branch was modified. Review and try the merge again."
    )
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["ok"] is False
        and result["action"] == "error"
        and result["attempts"] == 3
        and clock.sleeps == [30.0, 60.0]
        and api.count("merge_pull") == 3
        and api.count("delete_branch") == 0,
        f"bounded merge race retries: {result}, sleeps={clock.sleeps}",
    )
    check(
        any("retry-exhausted" in reason for reason in result["reasons"]),
        f"retry exhaustion reason: {result['reasons']}",
    )

    # Transient API failures retry with exponential backoff; nonretryable fail fast.
    api = FakeAPI()
    api.add_pr(47)
    api.green(47)
    list_state = {"calls": 0}
    original_list = api.list_open_pulls

    def flaky_list(branch="main"):
        list_state["calls"] += 1
        if list_state["calls"] <= 2:
            raise automerge.GitHubError(502, "bad gateway")
        return original_list(branch)

    api.list_open_pulls = flaky_list  # type: ignore[method-assign]
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "merged"
        and result["attempts"] == 3
        and clock.sleeps == [30.0, 60.0],
        f"transient retry succeeds: {result}, sleeps={clock.sleeps}",
    )

    api = FakeAPI()
    api.add_pr(48)
    api.green(48)
    api.merge_handler = lambda api, number, sha, method: automerge.GitHubError(
        405, "Pull Request is not mergeable"
    )
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "blocked"
        and result["attempts"] == 1
        and clock.sleeps == []
        and any("merge-rejected" in reason for reason in queue_entry(result, 48)["reasons"]),
        f"merge 405 blocks without retry: {result}",
    )

    api = FakeAPI()
    api.add_pr(49)
    api.green(49)

    def forbidden(branch="main"):
        raise automerge.GitHubError(403, "Resource not accessible")

    api.list_open_pulls = forbidden  # type: ignore[method-assign]
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["ok"] is False
        and result["attempts"] == 1
        and clock.sleeps == []
        and any("api-error" in reason for reason in result["reasons"]),
        f"nonretryable API error fails fast: {result}",
    )

    # Ordering, serialization, and surfacing blocked candidates.
    api = FakeAPI()
    api.add_pr(20, created_at="2026-01-01T00:00:00Z")
    api.add_pr(10, created_at="2026-01-02T00:00:00Z")
    api.green(20)
    api.green(10)
    api.list_order = [10, 20]
    result = run(api)
    check(
        result["action"] == "merged"
        and result["selected_pr"] == 20
        and api.count("merge_pull") == 1
        and [entry["number"] for entry in result["queue"]] == [20, 10]
        and queue_entry(result, 10)["state"] == "queued"
        and any("serialized-after:#20" in reason for reason in queue_entry(result, 10)["reasons"]),
        f"oldest first single merge: {result}",
    )

    api = FakeAPI()
    api.add_pr(5, created_at="2026-01-01T00:00:00Z")
    api.add_pr(3, created_at="2026-01-01T00:00:00Z")
    api.green(5)
    api.green(3)
    result = run(api)
    check(
        result["selected_pr"] == 3
        and [entry["number"] for entry in result["queue"]] == [3, 5],
        f"tie order uses PR number: {result}",
    )

    api = FakeAPI()
    api.add_pr(50, created_at="2026-01-01T00:00:00Z")
    api.add_pr(51, created_at="2026-01-02T00:00:00Z")
    sha50 = api.pulls[50]["head"]["sha"]
    api.check_runs[sha50] = [
        make_check(check_id=1, head_sha=sha50, status="in_progress", conclusion="")
    ]
    api.workflow_runs = [
        make_workflow_run(500, sha50, 50, status="in_progress", conclusion="")
    ]
    api.green(51)
    result = run(api)
    check(
        result["action"] == "waiting"
        and result["selected_pr"] == 50
        and api.count("merge_pull") == 0
        and queue_entry(result, 51)["state"] == "queued"
        and any("queue-wait:#50" in reason for reason in queue_entry(result, 51)["reasons"]),
        f"waiting head blocks queue merge: {result}",
    )

    api = FakeAPI()
    api.add_pr(52, created_at="2026-01-01T00:00:00Z")
    api.add_pr(53, created_at="2026-01-02T00:00:00Z")
    sha52 = api.pulls[52]["head"]["sha"]
    api.check_runs[sha52] = [
        make_check(check_id=1, head_sha=sha52, conclusion="failure")
    ]
    api.workflow_runs = [
        make_workflow_run(520, sha52, 52, conclusion="failure")
    ]
    api.run_jobs[520] = make_gate_jobs(conclusion="failure")
    api.green(53)
    result = run(api)
    check(
        result["action"] == "merged"
        and result["selected_pr"] == 53
        and queue_entry(result, 52)["state"] == "blocked"
        and any(entry["number"] == 52 for entry in result["blocked"])
        and api.count("merge_pull") == 1,
        f"blocked failed PR skipped, next merges: {result}",
    )

    api = FakeAPI()
    api.add_pr(54, created_at="2026-01-01T00:00:00Z")
    api.add_pr(55, created_at="2026-01-02T00:00:00Z")
    api.add_pr(56, created_at="2026-01-03T00:00:00Z")
    sha54 = api.pulls[54]["head"]["sha"]
    api.merge_states[54] = {
        "merge_state_status": "DIRTY",
        "mergeable": "CONFLICTING",
        "head_oid": sha54,
    }
    sha55 = api.pulls[55]["head"]["sha"]
    api.compares[(MAIN, sha55)] = {"status": "diverged", "ahead_by": 1, "behind_by": 2}
    api.green(56)
    result = run(api)
    check(
        result["action"] == "updated"
        and result["selected_pr"] == 55
        and api.named("update_branch") == [("update_branch", 55, sha55)]
        and api.count("merge_pull") == 0
        and queue_entry(result, 54)["state"] == "blocked"
        and queue_entry(result, 56)["state"] == "queued",
        f"conflict skipped before updating next candidate: {result}",
    )

    # Dry-run behind classification.
    api = FakeAPI()
    api.add_pr(57)
    api.compares[(MAIN, api.pulls[57]["head"]["sha"])] = {
        "status": "behind",
        "ahead_by": 0,
        "behind_by": 1,
    }
    result = run(api, dry_run=True)
    check(
        result["action"] == "would-update"
        and api.count("update_branch") == 0
        and api.count("merge_pull") == 0
        and queue_entry(result, 57)["state"] == "would-update",
        f"dry-run behind: {result}",
    )

    # Branch deletion cleanup behavior.
    api = FakeAPI()
    api.add_pr(60, repo="fork/reflect")
    api.green(60)
    result = run(api)
    check(
        result["action"] == "merged"
        and result["merged"]["branch_deleted"] is False
        and api.count("delete_branch") == 0
        and any("fork" in warning for warning in result["warnings"]),
        f"fork branch cleanup skipped: {result}",
    )

    api = FakeAPI()
    api.add_pr(61)
    api.green(61)
    api.delete_handler = lambda api, ref: automerge.GitHubError(403, "protected branch")
    result = run(api)
    check(
        result["action"] == "merged"
        and result["merged"]["branch_deleted"] is False
        and any("branch-delete-failed" in warning for warning in result["warnings"]),
        f"branch deletion failure is a warning after merge: {result}",
    )

    api = FakeAPI()
    api.add_pr(62)
    api.green(62)
    delete_state = {"calls": 0}

    def flaky_delete(api_obj, ref):
        delete_state["calls"] += 1
        if delete_state["calls"] == 1:
            raise automerge.GitHubError(500, "temporary failure")
        return True

    api.delete_handler = flaky_delete
    clock = FakeClock()
    result = run(api, clock=clock)
    check(
        result["action"] == "merged"
        and result["merged"]["branch_deleted"] is True
        and delete_state["calls"] == 2
        and clock.sleeps == [30.0],
        f"branch deletion retries transient failure: {result}, sleeps={clock.sleeps}",
    )

    api = FakeAPI()
    api.add_pr(63)
    api.green(63)
    api.merge_handler = lambda api, number, sha, method: {"merged": False}
    result = run(api)
    check(
        result["action"] == "blocked"
        and result["merged"] is None
        and api.count("delete_branch") == 0
        and "merge-response-invalid" in queue_entry(result, 63)["reasons"],
        f"invalid merge response never deletes branch: {result}",
    )

    # A hold label added before the final preflight stops the merge.
    api = FakeAPI()
    api.add_pr(65)
    sha65 = api.pulls[65]["head"]["sha"]
    api.green(65, head_sha=sha65)
    fresh_pr = copy.deepcopy(api.pulls[65])
    held_pr = copy.deepcopy(api.pulls[65])
    held_pr["labels"] = [
        {"name": "type: docs"},
        {"name": "area: docs"},
        {"name": "merge when green"},
        {"name": "do not merge"},
    ]
    api.pull_sequences[65] = [fresh_pr, held_pr]
    result = run(api)
    check(
        result["action"] == "blocked"
        and api.count("merge_pull") == 0
        and "hold-label" in queue_entry(result, 65)["reasons"],
        f"pre-merge hold label blocks: {result}",
    )

    # Malformed API evidence fails closed as a controller error.
    api = FakeAPI()
    api.add_pr(66)
    api.green(66)
    sha66 = api.pulls[66]["head"]["sha"]
    api.compares[(MAIN, sha66)] = {"status": "ahead"}
    result = run(api)
    check(
        result["ok"] is False
        and result["action"] == "error"
        and api.count("merge_pull") == 0
        and any("controller-error" in reason for reason in result["reasons"]),
        f"malformed compare fails closed: {result}",
    )
    try:
        automerge.parse_pull({"number": 1, "head": {}, "base": {"ref": "main"}})
    except automerge.AutomergeError as problem:
        check("head.sha" in str(problem), f"malformed pull rejected: {problem}")
    else:
        check(False, "malformed pull must raise AutomergeError")

    # Exact merge preflight revalidates changed checks between evaluation and merge.
    api = FakeAPI()
    api.add_pr(64)
    sha64 = api.pulls[64]["head"]["sha"]
    api.check_runs[sha64] = [
        [
            make_check(check_id=1, head_sha=sha64),
        ],
        [
            make_check(
                check_id=2,
                head_sha=sha64,
                status="in_progress",
                conclusion="",
            )
        ],
    ]
    api.workflow_runs = [make_workflow_run(640, sha64, 64)]
    api.run_jobs[640] = make_gate_jobs()
    result = run(api)
    check(
        result["action"] == "waiting"
        and api.count("merge_pull") == 0
        and any("pending" in reason for reason in queue_entry(result, 64)["reasons"]),
        f"pre-merge revalidation catches pending check: {result}",
    )

    # Dedicated update clients send only update-branch requests; checks and
    # merges stay on the primary token.
    captured = []
    response_body = json.dumps(
        {"check_runs": [], "merged": True, "sha": sha_for("cli-merge")}
    ).encode("utf-8")

    class FakeResponse:
        def __enter__(self):
            return self

        def __exit__(self, exc_type, exc, tb):
            return False

        def read(self):
            return response_body

    def fake_urlopen(request, timeout=30):
        captured.append(
            (
                request.get_method(),
                request.full_url,
                request.get_header("Authorization"),
                request.data,
            )
        )
        return FakeResponse()

    original_urlopen = automerge.urllib.request.urlopen
    automerge.urllib.request.urlopen = fake_urlopen
    try:
        primary_client = automerge.GitHubAPI(REPO, PRIMARY_TOKEN)
        update_client = automerge.GitHubAPI(REPO, UPDATE_TOKEN)
        update_client.update_branch(12, sha_for("head-12"))
        primary_client.list_check_runs(sha_for("head-12"))
        primary_client.merge_pull(12, sha_for("head-12"), "squash")
    finally:
        automerge.urllib.request.urlopen = original_urlopen
    check(
        len(captured) == 3
        and captured[0][0] == "PUT"
        and captured[0][1].endswith("/pulls/12/update-branch")
        and captured[0][2] == f"Bearer {UPDATE_TOKEN}"
        and captured[1][0] == "GET"
        and "/commits/" in captured[1][1]
        and "/check-runs" in captured[1][1]
        and captured[1][2] == f"Bearer {PRIMARY_TOKEN}"
        and captured[2][0] == "PUT"
        and captured[2][1].endswith("/pulls/12/merge")
        and captured[2][2] == f"Bearer {PRIMARY_TOKEN}",
        f"update and primary tokens route by operation: {captured}",
    )
    check(
        UPDATE_TOKEN not in repr(update_client)
        and PRIMARY_TOKEN not in repr(primary_client),
        "client repr excludes tokens",
    )

    # CLI fail-closed configuration errors and summary output.
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = automerge.main(["--repository", "", "--token", ""])
    check(code == 1, f"CLI missing config exit code: {code}")
    payload = json.loads(stdout.getvalue())
    check(
        payload["ok"] is False
        and payload["action"] == "error"
        and "config:missing:" in payload["reasons"][0],
        f"CLI missing config output: {payload}",
    )

    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = automerge.main(
            [
                "--repository",
                REPO,
                "--token",
                "test-token",
                "--manifest",
                "/nonexistent/ci_manifest.json",
            ]
        )
    check(code == 1, f"CLI invalid manifest exit code: {code}")
    payload = json.loads(stdout.getvalue())
    check(
        payload["ok"] is False and "manifest-invalid" in payload["reasons"][0],
        f"CLI invalid manifest output: {payload}",
    )

    stdout = io.StringIO()
    stderr = io.StringIO()
    with tempfile.TemporaryDirectory() as directory:
        summary_path = Path(directory) / "summary.md"
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = automerge.main(
                [
                    "--repository",
                    "not-a-repo",
                    "--token",
                    "test-token",
                    "--summary-file",
                    str(summary_path),
                ]
            )
        check(code == 1, f"CLI invalid repository exit code: {code}")
        payload = json.loads(stdout.getvalue())
        check(
            payload["ok"] is False and "config:invalid" in payload["reasons"][0],
            f"CLI invalid repository output: {payload}",
        )

    # CLI success path writes a clean JSON result and step summary in dry-run mode.
    api = FakeAPI()
    api.add_pr(80)
    api.green(80)
    original_api_class = automerge.GitHubAPI

    def fake_api_factory(*args, **kwargs):
        return api

    automerge.GitHubAPI = fake_api_factory  # type: ignore[assignment]
    stdout = io.StringIO()
    stderr = io.StringIO()
    try:
        with tempfile.TemporaryDirectory() as directory:
            summary_path = Path(directory) / "summary.md"
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = automerge.main(
                    [
                        "--repository",
                        REPO,
                        "--token",
                        "test-token",
                        "--summary-file",
                        str(summary_path),
                        "--dry-run",
                    ]
                )
            summary_written = summary_path.read_text(encoding="utf-8")
    finally:
        automerge.GitHubAPI = original_api_class  # type: ignore[assignment]
    check(code == 0, f"CLI success exit code: {code}, stderr={stderr.getvalue()}")
    payload = json.loads(stdout.getvalue())
    check(
        payload["action"] == "would-merge" and payload["selected_pr"] == 80,
        f"CLI dry-run output: {payload}",
    )
    check(
        "Result: PASS" in summary_written and "would-merge" in summary_written,
        f"CLI summary output: {summary_written}",
    )

    # CLI routes update-branch through AUTOMERGE_UPDATE_TOKEN and keeps reads
    # and mutations on the primary token; neither token appears in outputs.
    original_api_class = automerge.GitHubAPI

    def make_factory(created_list, mapping):
        def factory(repository, token, **kwargs):
            created_list.append((repository, token))
            if token not in mapping:
                raise AssertionError(f"unexpected token {token!r}")
            return mapping[token]

        return factory

    created: list[tuple[str, str]] = []
    primary = FakeAPI()
    primary.add_pr(81)
    old_81 = primary.pulls[81]["head"]["sha"]
    primary.green(81, head_sha=old_81)
    primary.compares[(MAIN, old_81)] = {
        "status": "diverged",
        "ahead_by": 1,
        "behind_by": 1,
    }
    update_client = FakeAPI()
    automerge.GitHubAPI = make_factory(  # type: ignore[assignment]
        created, {PRIMARY_TOKEN: primary, UPDATE_TOKEN: update_client}
    )
    stdout = io.StringIO()
    stderr = io.StringIO()
    try:
        with update_env(UPDATE_TOKEN), tempfile.TemporaryDirectory() as directory:
            summary_path = Path(directory) / "summary.md"
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = automerge.main(
                    [
                        "--repository",
                        REPO,
                        "--token",
                        PRIMARY_TOKEN,
                        "--summary-file",
                        str(summary_path),
                    ]
                )
            summary_written = summary_path.read_text(encoding="utf-8")
    finally:
        automerge.GitHubAPI = original_api_class  # type: ignore[assignment]
    output_text = stdout.getvalue()
    error_text = stderr.getvalue()
    payload = json.loads(output_text)
    check(
        code == 0
        and payload["ok"] is True
        and payload["action"] == "updated"
        and payload["selected_pr"] == 81
        and created == [(REPO, PRIMARY_TOKEN), (REPO, UPDATE_TOKEN)]
        and update_client.calls == [("update_branch", 81, old_81)]
        and primary.count("update_branch") == 0
        and primary.count("delete_branch") == 0,
        f"CLI update uses dedicated client: {payload}, created={created}, "
        f"primary={primary.calls}, update={update_client.calls}",
    )
    check(
        all(token not in output_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(token not in error_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(
            token not in summary_written
            for token in (PRIMARY_TOKEN, UPDATE_TOKEN)
        ),
        "CLI update output and summary never expose tokens",
    )

    created_merge: list[tuple[str, str]] = []
    primary_merge = FakeAPI()
    primary_merge.add_pr(82)
    primary_merge.green(82)
    update_merge = FakeAPI()
    automerge.GitHubAPI = make_factory(  # type: ignore[assignment]
        created_merge,
        {PRIMARY_TOKEN: primary_merge, UPDATE_TOKEN: update_merge},
    )
    stdout = io.StringIO()
    stderr = io.StringIO()
    try:
        with update_env(None), tempfile.TemporaryDirectory() as directory:
            summary_path = Path(directory) / "summary.md"
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = automerge.main(
                    [
                        "--repository",
                        REPO,
                        "--token",
                        PRIMARY_TOKEN,
                        "--update-token",
                        UPDATE_TOKEN,
                        "--summary-file",
                        str(summary_path),
                    ]
                )
            summary_written = summary_path.read_text(encoding="utf-8")
    finally:
        automerge.GitHubAPI = original_api_class  # type: ignore[assignment]
    output_text = stdout.getvalue()
    error_text = stderr.getvalue()
    payload = json.loads(output_text)
    check(
        code == 0
        and payload["ok"] is True
        and payload["action"] == "merged"
        and payload["selected_pr"] == 82
        and created_merge == [(REPO, PRIMARY_TOKEN), (REPO, UPDATE_TOKEN)]
        and primary_merge.count("list_check_runs") >= 1
        and primary_merge.named("merge_pull")
        == [("merge_pull", 82, sha_for("pr-82"), "squash")]
        and primary_merge.count("delete_branch") == 1
        and primary_merge.count("update_branch") == 0
        and update_merge.calls == [],
        f"CLI merge stays on primary token: {payload}, created={created_merge}, "
        f"primary={primary_merge.calls}, update={update_merge.calls}",
    )
    check(
        all(token not in output_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(token not in error_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(
            token not in summary_written
            for token in (PRIMARY_TOKEN, UPDATE_TOKEN)
        ),
        "CLI merge output and summary never expose tokens",
    )

    created_missing: list[tuple[str, str]] = []
    primary_missing = FakeAPI()
    primary_missing.add_pr(83)
    old_83 = primary_missing.pulls[83]["head"]["sha"]
    primary_missing.green(83, head_sha=old_83)
    primary_missing.compares[(MAIN, old_83)] = {
        "status": "diverged",
        "ahead_by": 1,
        "behind_by": 1,
    }
    automerge.GitHubAPI = make_factory(  # type: ignore[assignment]
        created_missing, {PRIMARY_TOKEN: primary_missing}
    )
    stdout = io.StringIO()
    stderr = io.StringIO()
    try:
        with update_env(""), tempfile.TemporaryDirectory() as directory:
            summary_path = Path(directory) / "summary.md"
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = automerge.main(
                    [
                        "--repository",
                        REPO,
                        "--token",
                        PRIMARY_TOKEN,
                        "--summary-file",
                        str(summary_path),
                    ]
                )
            summary_written = summary_path.read_text(encoding="utf-8")
    finally:
        automerge.GitHubAPI = original_api_class  # type: ignore[assignment]
    output_text = stdout.getvalue()
    error_text = stderr.getvalue()
    payload = json.loads(output_text)
    check(
        code == 1
        and payload["ok"] is False
        and payload["action"] == "error"
        and payload["reasons"]
        == [
            "config:missing:update-token:AUTOMERGE_UPDATE_TOKEN is required "
            "to update pull request #83"
        ]
        and created_missing == [(REPO, PRIMARY_TOKEN)]
        and primary_missing.count("update_branch") == 0
        and primary_missing.count("merge_pull") == 0
        and "Result: FAIL" in summary_written
        and "config:missing:update-token" in summary_written,
        f"CLI missing update token fails closed: {payload}, created={created_missing}, "
        f"summary={summary_written}",
    )
    check(
        all(token not in output_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(token not in error_text for token in (PRIMARY_TOKEN, UPDATE_TOKEN))
        and all(
            token not in summary_written
            for token in (PRIMARY_TOKEN, UPDATE_TOKEN)
        ),
        "CLI missing update token output never exposes tokens",
    )

    # Summary and annotation formatting surface blocked and waiting pull requests.
    api = FakeAPI()
    api.add_pr(70)
    api.add_pr(71, labels=DOC_LABELS + ["do not merge"])
    api.green(70)
    api.green(71)
    result = run(api, dry_run=True)
    text = automerge.format_summary(result)
    check("Blocked pull requests: #71" in text, f"summary blocked list: {text}")
    check("would-merge" in text, f"summary queue state: {text}")
    annotations = automerge.format_annotations(result)
    check(
        any("::warning title=Automerge blocked #71" in item for item in annotations),
        f"blocked annotation: {annotations}",
    )
    error_annotations = automerge.format_annotations(
        {
            "ok": False,
            "action": "error",
            "reasons": ["boom"],
            "blocked": [],
        }
    )
    check(
        error_annotations == ["::error title=Automerge failed::boom"],
        f"error annotation: {error_annotations}",
    )

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"automerge self-test: {passed} passed, {len(failures)} failed")
        return 1
    print(f"automerge self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
