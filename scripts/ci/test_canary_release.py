#!/usr/bin/env python3
"""Unit tests for scripts/ci/canary_release.py with a mocked GitHub API."""

from __future__ import annotations

import importlib.util
import json
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
SCRIPT_DIR = Path(__file__).resolve().parent
RELEASE = SCRIPT_DIR / "canary_release.py"
CHANGELOG = SCRIPT_DIR / "update_changelog.py"

spec_changelog = importlib.util.spec_from_file_location("update_changelog", CHANGELOG)
assert spec_changelog is not None and spec_changelog.loader is not None
update_changelog = importlib.util.module_from_spec(spec_changelog)
sys.modules["update_changelog"] = update_changelog
spec_changelog.loader.exec_module(update_changelog)

spec_release = importlib.util.spec_from_file_location("canary_release", RELEASE)
assert spec_release is not None and spec_release.loader is not None
canary_release = importlib.util.module_from_spec(spec_release)
sys.modules["canary_release"] = canary_release
spec_release.loader.exec_module(canary_release)

REPO = "wilkolbrzym/reflect"
OLD_SHA = "1" * 40
MAIN_SHA = "2" * 40
MOVED_SHA = "3" * 40
NOW = datetime(2026, 12, 23, 0, 0, 0, tzinfo=timezone.utc)
OLD_RELEASE_TIME = "2026-12-20T00:00:00Z"


class FakeClock:
    def __init__(self) -> None:
        self.value = 0.0
        self.sleeps: list[float] = []

    def now(self) -> float:
        return self.value

    def sleep(self, seconds: float) -> None:
        self.sleeps.append(seconds)
        self.value += seconds


class FakeGitHubAPI:
    def __init__(self) -> None:
        self.releases: list[dict[str, Any]] = []
        self.tags: list[dict[str, Any]] = []
        self.main_shas: list[str] = [MAIN_SHA]
        self.main_calls = 0
        self.check_runs: dict[str, list[dict[str, Any]]] = {}
        self.check_run_sequences: dict[str, list[list[dict[str, Any]]]] = {}
        self.check_calls: list[str] = []
        self.pull_pages: dict[int, list[dict[str, Any]]] = {}
        self.pull_files: dict[int, list[str]] = {}
        self.file_calls: list[int] = []
        self.commit_shas: dict[str, str] = {}
        self.file_texts: dict[tuple[str, str], str] = {}
        self.created: list[dict[str, Any]] = []
        self.create_error: Exception | None = None
        self.main_sha_provider = None

    def list_releases(self) -> list[dict[str, Any]]:
        return list(self.releases)

    def list_tags(self) -> list[dict[str, Any]]:
        return list(self.tags)

    def get_main_sha(self) -> str:
        if self.main_sha_provider is not None:
            return self.main_sha_provider()
        index = min(self.main_calls, len(self.main_shas) - 1)
        self.main_calls += 1
        return self.main_shas[index]

    def list_check_runs(self, sha: str) -> list[dict[str, Any]]:
        self.check_calls.append(sha)
        sequence = self.check_run_sequences.get(sha)
        if sequence:
            if len(sequence) > 1:
                return list(sequence.pop(0))
            return list(sequence[0])
        return list(self.check_runs.get(sha, []))

    def list_closed_pulls_page(self, page: int) -> list[dict[str, Any]]:
        return list(self.pull_pages.get(page, []))

    def list_pull_files(self, number: int) -> list[str]:
        self.file_calls.append(number)
        return list(self.pull_files.get(number, []))

    def get_commit_sha(self, ref: str) -> str:
        if ref in self.commit_shas:
            return self.commit_shas[ref]
        raise canary_release.GitHubError(404, f"unknown ref {ref}")

    def get_file_text(self, path: str, ref: str) -> str:
        key = (path, ref)
        if key in self.file_texts:
            return self.file_texts[key]
        return (ROOT / path).read_text(encoding="utf-8")

    def create_release(self, payload: dict[str, Any]) -> dict[str, Any]:
        if self.create_error is not None:
            raise self.create_error
        self.created.append(payload)
        stored = {
            "tag_name": payload["tag_name"],
            "name": payload["name"],
            "target_commitish": payload["target_commitish"],
            "draft": payload["draft"],
            "prerelease": payload["prerelease"],
            "published_at": "2026-12-23T00:00:00Z",
            "created_at": "2026-12-23T00:00:00Z",
            "html_url": f"https://github.com/{REPO}/releases/tag/{payload['tag_name']}",
        }
        self.releases.append(stored)
        return stored


def check(name: str, status: str = "completed", conclusion: str = "success") -> dict[str, Any]:
    return {"name": name, "status": status, "conclusion": conclusion}


def green_checks() -> list[dict[str, Any]]:
    runs = [
        check(name)
        for name in canary_release.REQUIRED_CHECKS
        + (
            "Select relevant tests",
            "Style and architecture",
            "GCC 16",
            "Clang 23",
            "GCC 16 Release",
            "Clang 23 Release",
            "GCC 16 ASan+UBSan",
            "Clang 23 ASan+UBSan",
            "ARM64 NEON (GCC 16)",
            "Benchmark summary",
            "Dependabot",
        )
    ]
    return runs


def release(tag: str, sha: str, published: str = OLD_RELEASE_TIME) -> dict[str, Any]:
    number = tag.rsplit(".", 1)[-1]
    return {
        "tag_name": tag,
        "name": f"Reflect v0.1.0 Canary {number}",
        "target_commitish": sha,
        "draft": False,
        "prerelease": True,
        "published_at": published,
        "created_at": published,
    }


def pr(
    number: int,
    title: str,
    labels: list[str],
    merged_at: str,
    *,
    author: str = "wilkolbrzym",
    branch: str = "feature/test",
    body: str = "",
) -> dict[str, Any]:
    return {
        "number": number,
        "title": title,
        "body": body,
        "labels": [{"name": name} for name in labels],
        "merged_at": merged_at,
        "updated_at": merged_at,
        "merge_commit_sha": f"{number:040x}",
        "user": {"login": author},
        "head": {"ref": branch},
        "base": {"ref": "main"},
        "html_url": f"https://github.com/{REPO}/pull/{number}",
    }


def configured_api() -> FakeGitHubAPI:
    api = FakeGitHubAPI()
    api.tags = [{"name": "v0.1.0-canary.1"}]
    api.releases = [release("v0.1.0-canary.1", OLD_SHA)]
    api.main_shas = [MAIN_SHA]
    api.check_runs[MAIN_SHA] = green_checks()
    api.pull_pages[1] = [
        pr(
            91,
            "feat(json): add streaming parser",
            ["type: feature", "area: json"],
            "2026-12-21T10:00:00Z",
        ),
        pr(
            92,
            "fix(parser): reject trailing commas",
            ["type: bug", "area: parser"],
            "2026-12-22T10:00:00Z",
        ),
        pr(
            93,
            "docs(changelog): update CHANGELOG.md",
            ["type: docs", "area: docs"],
            "2026-12-22T11:00:00Z",
            branch="changelog/pending",
        ),
        pr(
            94,
            "Bump actions/checkout from 6 to 7",
            ["type: dependencies", "area: ci"],
            "2026-12-22T12:00:00Z",
            author="dependabot[bot]",
            branch="dependabot/github_actions/actions/checkout-7",
        ),
        pr(
            95,
            "refactor(api): remove dead helper",
            ["type: refactor", "area: api"],
            "2026-12-19T10:00:00Z",
        ),
    ]
    api.pull_files[91] = ["src/formats/json/stream.cppm"]
    api.pull_files[92] = ["src/formats/json/parser.cppm"]
    api.pull_files[95] = ["src/reflect.cppm"]
    return api


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check_result(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def expect_error(func, needle: str, message: str) -> None:
        nonlocal passed
        try:
            func()
        except canary_release.ReleaseError as exc:
            if needle in str(exc):
                passed += 1
            else:
                failures.append(f"{message}: error text {exc!r} missing {needle!r}")
            return
        failures.append(f"{message}: expected ReleaseError")

    # Version increment and tag collision handling.
    check_result(canary_release.next_canary_number([], []) == 1, "first canary number")
    check_result(
        canary_release.next_canary_number(
            [release("v0.1.0-canary.1", OLD_SHA)], [{"name": "v0.1.0-canary.1"}]
        )
        == 2,
        "increment from canary.1 to canary.2",
    )
    check_result(
        canary_release.next_canary_number(
            [release("v0.1.0-canary.1", OLD_SHA)],
            [
                {"name": "v0.1.0-canary.1"},
                {"name": "v0.1.0-canary.2"},
                {"name": "v0.1.0-canary.4"},
                {"name": "v0.1.0-canary.bad"},
            ],
        )
        == 5,
        "existing tag collision uses max plus one",
    )
    api = configured_api()
    api.tags.append({"name": "v0.1.0-canary.2"})
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(result.created, "tag collision release created")
    check_result(result.tag == "v0.1.0-canary.3", "tag collision skips to canary.3")
    check_result(result.name == "Reflect v0.1.0 Canary 3", "release name")

    # Cadence skip and run.
    allowed, reason = canary_release.cadence_decision(
        [release("v0.1.0-canary.1", OLD_SHA)],
        datetime(2026, 12, 20, 23, 59, 59, tzinfo=timezone.utc),
    )
    check_result(not allowed and "24 hours" in reason, "cadence skips before 24 hours")
    allowed, reason = canary_release.cadence_decision(
        [{"tag_name": "v0.1.0-canary.1", "target_commitish": OLD_SHA}],
        NOW,
    )
    check_result(allowed and "timestamp" in reason, "cadence allows release without timestamp")
    allowed, _ = canary_release.cadence_decision(
        [
            release("v0.1.0-canary.1", OLD_SHA),
            {"tag_name": "v0.1.1-canary.9", "published_at": "2026-12-22T00:00:00Z"},
        ],
        NOW,
    )
    check_result(allowed, "other canary versions do not affect cadence")
    api = configured_api()
    result = canary_release.run_release(
        api,
        REPO,
        now=datetime(2026, 12, 20, 23, 0, 0, tzinfo=timezone.utc),
        settle_polls=1,
        log=lambda _msg: None,
    )
    check_result(not result.created and "24 hours" in result.reason, "run skips cadence")
    check_result(not api.check_calls, "cadence skip avoids checks")
    check_result(not api.created, "cadence skip avoids release")

    allowed, _ = canary_release.cadence_decision(
        [release("v0.1.0-canary.1", OLD_SHA)],
        datetime(2026, 12, 21, 0, 0, 0, tzinfo=timezone.utc),
    )
    check_result(allowed, "cadence allows exactly 24 hours")
    api = configured_api()
    result = canary_release.run_release(
        api,
        REPO,
        now=datetime(2026, 12, 21, 0, 0, 0, tzinfo=timezone.utc),
        settle_polls=1,
        log=lambda _msg: None,
    )
    check_result(result.created and result.tag == "v0.1.0-canary.2", "cadence run creates canary.2")

    api = configured_api()
    result = canary_release.run_release(
        api,
        REPO,
        now=datetime(2026, 12, 20, 1, 0, 0, tzinfo=timezone.utc),
        force_cadence=True,
        settle_polls=1,
        log=lambda _msg: None,
    )
    check_result(result.created, "explicit force cadence still runs gates and creates")

    # All-green release properties and body.
    api = configured_api()
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(result.created, "all green creates release")
    check_result(len(api.created) == 1, "exactly one release created")
    payload = api.created[0]
    check_result(payload["tag_name"] == "v0.1.0-canary.2", "created tag is canary.2")
    check_result(payload["target_commitish"] == MAIN_SHA, "release targets verified main SHA")
    check_result(payload["prerelease"] is True, "release is prerelease")
    check_result(payload["draft"] is False, "release is not draft")
    check_result(payload["make_latest"] == "false", "release is not latest")
    check_result(payload["name"] == "Reflect v0.1.0 Canary 2", "release display name")
    body = payload["body"]
    check_result("Canary prerelease" in body, "body has canary warning")
    check_result(f"verified `main` at `{MAIN_SHA}`" in body, "body records verified SHA")
    check_result(
        "https://github.com/wilkolbrzym/reflect/compare/"
        "v0.1.0-canary.1...v0.1.0-canary.2" in body,
        "body has compare link",
    )
    check_result("### Added" in body and "### Fixed" in body, "body has categorized entries")
    check_result("Add streaming parser" in body, "body includes feature PR")
    check_result("Reject trailing commas" in body, "body includes bug PR")
    check_result("remove dead helper" not in body.lower(), "old PR before previous release excluded")
    check_result("docs(changelog)" not in body, "changelog PR excluded")
    check_result("actions/checkout" not in body, "dependabot PR excluded")
    check_result(94 not in api.file_calls and 93 not in api.file_calls, "skipped PRs avoid file API calls")
    check_result(api.main_calls >= 4, "main resolved before and after wait and before release")

    # Failed, missing, pending, and cancelled checks block release.
    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("CI gate"),
        check("Analyze (actions)"),
        check("Analyze (c-cpp)", conclusion="failure"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        ),
        "Analyze (c-cpp)",
        "failed CodeQL blocks release",
    )
    check_result(not api.created, "failed CodeQL creates nothing")

    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("CI gate", conclusion="cancelled"),
        check("Analyze (actions)"),
        check("Analyze (c-cpp)"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        ),
        "CI gate",
        "cancelled CI gate blocks release",
    )
    check_result(not api.created, "cancelled CI gate creates nothing")

    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("CI gate"),
        check("Analyze (actions)"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            wait_timeout_seconds=0,
            settle_polls=1,
            log=lambda _msg: None,
        ),
        "missing: Analyze (c-cpp)",
        "missing CodeQL blocks release",
    )
    check_result(not api.created, "missing CodeQL creates nothing")

    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("CI gate"),
        check("Analyze (actions)", status="in_progress", conclusion=None),
        check("Analyze (c-cpp)"),
        check("Analyze (python)"),
    ]
    clock = FakeClock()
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            wait_timeout_seconds=10,
            poll_seconds=5,
            settle_polls=1,
            clock_fn=clock.now,
            sleep_fn=clock.sleep,
            log=lambda _msg: None,
        ),
        "timed out waiting for checks",
        "pending CodeQL times out",
    )
    check_result(clock.value >= 10, "pending poll reaches timeout")
    check_result(bool(clock.sleeps), "pending poll sleeps")
    check_result(not api.created, "pending CodeQL creates nothing")

    # Pending checks that become green within the timeout proceed to release.
    api = configured_api()
    pending_then_green = [
        check("CI gate"),
        check("Analyze (actions)", status="in_progress", conclusion=None),
        check("Analyze (c-cpp)"),
        check("Analyze (python)"),
    ]
    api.check_run_sequences[MAIN_SHA] = [pending_then_green, green_checks()]
    clock = FakeClock()
    result = canary_release.run_release(
        api,
        REPO,
        now=NOW,
        wait_timeout_seconds=100,
        poll_seconds=10,
        settle_polls=1,
        clock_fn=clock.now,
        sleep_fn=clock.sleep,
        log=lambda _msg: None,
    )
    check_result(result.created and result.tag == "v0.1.0-canary.2", "pending then green creates")
    check_result(clock.value >= 10, "pending then green waits once")
    check_result(len(api.check_calls) >= 2, "pending then green polls again")

    # Timeout still applies when consecutive green polls are not reached.
    api = configured_api()
    clock = FakeClock()
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            wait_timeout_seconds=5,
            poll_seconds=10,
            settle_polls=3,
            clock_fn=clock.now,
            sleep_fn=clock.sleep,
            log=lambda _msg: None,
        ),
        "timed out waiting for checks",
        "green checks need the requested settle polls within the timeout",
    )
    check_result(not api.created, "unsettled green checks create nothing")

    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("Analyze (actions)"),
        check("Analyze (c-cpp)"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            wait_timeout_seconds=0,
            settle_polls=1,
            log=lambda _msg: None,
        ),
        "missing: CI gate",
        "missing CI gate blocks release",
    )
    check_result(not api.created, "missing CI gate creates nothing")

    api = configured_api()
    api.create_error = canary_release.GitHubError(422, "tag already exists")
    expect_error(
        lambda: canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        ),
        "failed to create release v0.1.0-canary.2",
        "release creation API failure is explicit",
    )

    # A concurrent creation of the same SHA is treated as idempotent, not failed.
    api = configured_api()
    raced_error = canary_release.GitHubError(422, "already_exists")

    def raced_create(payload: dict[str, Any]) -> dict[str, Any]:
        api.releases.append(release("v0.1.0-canary.2", MAIN_SHA))
        raise raced_error

    api.create_release = raced_create
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        not result.created and result.tag == "v0.1.0-canary.2",
        "concurrent creation race is idempotent",
    )
    check_result(not api.created, "concurrent creation race does not duplicate")

    api = configured_api()
    api.check_runs[MAIN_SHA] = green_checks() + [
        check("Style and architecture", conclusion="action_required")
    ]
    expect_error(
        lambda: canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        ),
        "Style and architecture",
        "failed main check blocks release",
    )
    check_result(not api.created, "failed main check creates nothing")

    # A cancelled or failed check on an old SHA after main advances is not a
    # release failure: restart the bounded wait on the new main.
    for conclusion in ("cancelled", "failure"):
        api = configured_api()
        api.main_shas = [MAIN_SHA, MAIN_SHA, MOVED_SHA]
        api.check_runs[MAIN_SHA] = [
            check("CI gate"),
            check("Analyze (actions)"),
            check("Analyze (c-cpp)", conclusion=conclusion),
            check("Analyze (python)"),
        ]
        api.check_runs[MOVED_SHA] = green_checks()
        result = canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        )
        check_result(
            result.created and result.sha == MOVED_SHA,
            f"old main {conclusion} check restarts and releases new main",
        )
        check_result(
            api.check_calls == [MAIN_SHA, MOVED_SHA],
            f"old main {conclusion} check fetches old then new main",
        )
        check_result(
            len(api.created) == 1
            and api.created[0]["target_commitish"] == MOVED_SHA,
            f"old main {conclusion} check targets new main once",
        )

    # Main moves during polling: restart the wait on the latest main.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MOVED_SHA]
    api.check_runs[MOVED_SHA] = green_checks()
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.sha == MOVED_SHA,
        "main moving during wait restarts and releases new main",
    )
    check_result(
        len(api.created) == 1
        and api.created[0]["target_commitish"] == MOVED_SHA,
        "moved main release targets latest main once",
    )
    check_result(
        api.check_calls == [MOVED_SHA],
        "checks fetched on the restarted main",
    )

    # Main moving while checks are pending restarts and finishes within timeout.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MAIN_SHA, MOVED_SHA]
    api.check_runs[MAIN_SHA] = [
        check("CI gate"),
        check("Analyze (actions)"),
        check("Analyze (c-cpp)", status="in_progress", conclusion=None),
        check("Analyze (python)"),
    ]
    api.check_runs[MOVED_SHA] = green_checks()
    clock = FakeClock()
    result = canary_release.run_release(
        api,
        REPO,
        now=NOW,
        wait_timeout_seconds=100,
        poll_seconds=10,
        settle_polls=1,
        clock_fn=clock.now,
        sleep_fn=clock.sleep,
        log=lambda _msg: None,
    )
    check_result(
        result.created and result.sha == MOVED_SHA,
        "main moving during pending poll restarts on new main",
    )
    check_result(clock.value < 100, "pending main move finishes before timeout")
    check_result(
        api.check_calls == [MAIN_SHA, MOVED_SHA],
        "pending moved main polls old then new main",
    )
    check_result(
        len(api.created) == 1
        and api.created[0]["target_commitish"] == MOVED_SHA,
        "pending moved main targets new main once",
    )

    # Main moving during multi-poll settle resets the settle count on the new SHA.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MAIN_SHA, MAIN_SHA, MOVED_SHA]
    api.check_runs[MOVED_SHA] = green_checks()
    clock = FakeClock()
    result = canary_release.run_release(
        api,
        REPO,
        now=NOW,
        wait_timeout_seconds=100,
        poll_seconds=10,
        settle_polls=3,
        clock_fn=clock.now,
        sleep_fn=clock.sleep,
        log=lambda _msg: None,
    )
    check_result(
        result.created and result.sha == MOVED_SHA,
        "main moving during settle restarts and releases new main",
    )
    check_result(clock.value < 100, "settle move finishes within overall timeout")
    check_result(
        api.check_calls.count(MAIN_SHA) == 1
        and api.check_calls.count(MOVED_SHA) == 3,
        "settle polls restart on moved main",
    )
    check_result(
        len(api.created) == 1
        and api.created[0]["target_commitish"] == MOVED_SHA,
        "settle moved main targets new main once",
    )

    # Main moving while pull request metadata is collected restarts before create.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MAIN_SHA, MAIN_SHA, MOVED_SHA]
    api.check_runs[MOVED_SHA] = green_checks()
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.sha == MOVED_SHA,
        "main moving before release creation restarts and releases new main",
    )
    check_result(
        api.check_calls == [MAIN_SHA, MOVED_SHA],
        "metadata move waits for checks on both mains",
    )
    check_result(
        len(api.created) == 1
        and api.created[0]["target_commitish"] == MOVED_SHA,
        "metadata moved main targets new main once",
    )

    # A moved main with a failed required check still blocks release.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MOVED_SHA]
    api.check_runs[MOVED_SHA] = [
        check("CI gate"),
        check("Analyze (actions)"),
        check("Analyze (c-cpp)", conclusion="failure"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
        ),
        "Analyze (c-cpp)",
        "moved main failure still blocks release",
    )
    check_result(not api.created, "moved main failure creates nothing")

    # Main moving to a commit with a different project version reloads the
    # version and policy from that commit before planning the release.
    api = configured_api()
    api.main_shas = [MAIN_SHA, MAIN_SHA, MOVED_SHA]
    api.check_runs[MOVED_SHA] = green_checks()
    api.file_texts[("CMakeLists.txt", MOVED_SHA)] = (
        "cmake_minimum_required(VERSION 3.28)\n"
        "project(Reflect VERSION 0.2.0 LANGUAGES CXX)\n"
    )
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.tag == "v0.2.0-canary.1",
        "moved main version bump plans new version tag",
    )
    check_result(
        result.name == "Reflect v0.2.0 Canary 1",
        "moved main version bump plans new version name",
    )
    check_result(
        len(api.created) == 1
        and api.created[0]["target_commitish"] == MOVED_SHA,
        "moved main version bump targets new main",
    )
    check_result(
        "v0.1.0-canary.1...v0.2.0-canary.1" in api.created[0]["body"],
        "moved main version bump compares across versions",
    )

    api = configured_api()
    api.main_shas = [MAIN_SHA, MAIN_SHA, MOVED_SHA]
    api.file_texts[(".github/release-policy.json", MOVED_SHA)] = json.dumps(
        {
            "schema_version": 1,
            "schedule_utc": "22:00",
            "interval_hours": 96,
            "sequence": ["canary"],
        }
    )
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        not result.created and "96 hours" in result.reason,
        "moved main policy change reloads cadence policy",
    )
    check_result(not api.created, "moved main policy skip creates nothing")

    # Main moving to an already released SHA skips without duplicating.
    api = configured_api()
    api.releases.append(
        release("v0.1.0-canary.2", MOVED_SHA, "2026-12-22T00:00:00Z")
    )
    api.main_shas = [MAIN_SHA, MOVED_SHA]
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        not result.created and result.tag == "v0.1.0-canary.2",
        "moved main already released is idempotent",
    )
    check_result(not api.created, "idempotent moved main creates nothing")
    check_result(not api.check_calls, "idempotent moved main avoids checks")

    # A permanently moving main exhausts the overall wait timeout.
    api = configured_api()
    api.check_runs[MAIN_SHA] = green_checks()
    api.check_runs[MOVED_SHA] = green_checks()
    clock = FakeClock()
    main_counter = {"calls": 0}

    def moving_main() -> str:
        main_counter["calls"] += 1
        clock.value += 10
        return MAIN_SHA if main_counter["calls"] % 2 else MOVED_SHA

    api.main_sha_provider = moving_main
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            wait_timeout_seconds=30,
            poll_seconds=5,
            settle_polls=1,
            clock_fn=clock.now,
            sleep_fn=clock.sleep,
            log=lambda _msg: None,
        ),
        "timed out waiting for checks",
        "moving main exhausts overall timeout",
    )
    check_result(not api.created, "timed out moving main creates nothing")

    # Forced cadence still enforces the check gates.
    api = configured_api()
    api.check_runs[MAIN_SHA] = [
        check("CI gate"),
        check("Analyze (actions)"),
        check("Analyze (c-cpp)", conclusion="failure"),
        check("Analyze (python)"),
    ]
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            now=NOW,
            force_cadence=True,
            settle_polls=1,
            log=lambda _msg: None,
        ),
        "Analyze (c-cpp)",
        "forced cadence still requires green checks",
    )
    check_result(not api.created, "forced cadence failure creates nothing")

    # Tag-target release checks and optional conclusions.
    api = FakeGitHubAPI()
    api.commit_shas["v0.1.0-canary.1"] = MAIN_SHA
    tagged = {
        "tag_name": "v0.1.0-canary.1",
        "target_commitish": "main",
    }
    check_result(
        canary_release.release_targets_sha(api, tagged, MAIN_SHA),
        "branch target resolves through tag commit",
    )
    state = canary_release.evaluate_check_runs(
        green_checks() + [check("Optional job", conclusion="skipped")]
    )
    check_result(state.ok, "optional skipped check does not block")
    state = canary_release.evaluate_check_runs(
        green_checks() + [check("Analyze (python)", conclusion="skipped")]
    )
    check_result(not state.ok, "required skipped check blocks")
    state = canary_release.evaluate_check_runs(
        green_checks()
        + [
            check(
                canary_release.RELEASE_JOB_CHECK_NAME,
                status="in_progress",
                conclusion=None,
            )
        ]
    )
    check_result(state.ok, "pending release job check run does not block")
    state = canary_release.evaluate_check_runs(
        green_checks()
        + [check(canary_release.RELEASE_JOB_CHECK_NAME, conclusion="cancelled")]
    )
    check_result(state.ok, "cancelled release job check run does not block")

    # Idempotency: a second run for the same main SHA does not create again.
    api = configured_api()
    first = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    second = canary_release.run_release(
        api, REPO, now=datetime(2026, 12, 30, 0, 0, 0, tzinfo=timezone.utc),
        settle_polls=1,
        log=lambda _msg: None,
    )
    check_result(first.created and not second.created, "second run is idempotent")
    check_result("already released" in second.reason, "idempotency reason")
    check_result(len(api.created) == 1, "idempotency creates one release")

    # Already released SHA skips before cadence and checks.
    api = configured_api()
    api.releases.append(release("v0.1.0-canary.2", MAIN_SHA, "2026-12-22T00:00:00Z"))
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(not result.created and result.tag == "v0.1.0-canary.2", "same SHA skip")
    check_result(not api.check_calls, "same SHA skip avoids checks")

    # First release with no previous tag.
    api = FakeGitHubAPI()
    api.main_shas = [MAIN_SHA]
    api.check_runs[MAIN_SHA] = green_checks()
    api.pull_pages[1] = [
        pr(
            101,
            "feat(json): initial canary feature",
            ["type: feature", "area: json"],
            "2026-12-22T10:00:00Z",
        )
    ]
    api.pull_files[101] = ["src/formats/json/parser.cppm"]
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(result.created and result.tag == "v0.1.0-canary.1", "first release canary.1")
    check_result("releases/tag/v0.1.0-canary.1" in api.created[0]["body"], "first release link")
    check_result("Initial canary feature" in api.created[0]["body"], "first release includes PR")

    # First release after a project version bump uses the previous sequence
    # release across versions to bound history and compare links.
    api = configured_api()
    api.file_texts[("CMakeLists.txt", MAIN_SHA)] = (
        "project(Reflect VERSION 0.2.0 LANGUAGES CXX)\n"
    )
    result = canary_release.run_release(
        api, REPO, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.tag == "v0.2.0-canary.1",
        "version bump first release uses new version",
    )
    payload = api.created[0]
    check_result(
        "v0.1.0-canary.1...v0.2.0-canary.1" in payload["body"],
        "version bump first release compares from previous version",
    )
    check_result(
        "Add streaming parser" in payload["body"],
        "version bump release includes PRs after previous release",
    )
    check_result(
        "remove dead helper" not in payload["body"].lower(),
        "version bump release excludes PRs before previous release",
    )
    check_result(
        "releases/tag/v0.2.0-canary.1" not in payload["body"],
        "version bump release does not self-link",
    )

    allowed, reason = canary_release.cadence_decision(
        [release("v0.1.0-canary.1", OLD_SHA, "2026-12-22T23:00:00Z")],
        datetime(2026, 12, 23, 0, 0, 0, tzinfo=timezone.utc),
        version="0.2.0",
    )
    check_result(
        not allowed and "24 hours" in reason,
        "version bump cadence still respects previous release across versions",
    )

    # Release policy defaults, loading, and strict validation.
    default_policy = canary_release.load_release_policy()
    check_result(default_policy.schema_version == 1, "policy schema version")
    check_result(default_policy.schedule_utc == "22:00", "policy schedule 22:00 UTC")
    check_result(default_policy.interval_hours == 24, "policy interval 24 hours")
    check_result(default_policy.sequence == ("canary",), "policy default sequence")

    def policy_data(**overrides: Any) -> dict[str, Any]:
        data: dict[str, Any] = {
            "schema_version": 1,
            "schedule_utc": "06:30",
            "interval_hours": 12,
            "sequence": ["canary", "prerelease", "stable"],
        }
        data.update(overrides)
        return data

    custom_policy = canary_release.parse_release_policy(policy_data())
    check_result(
        custom_policy.schedule_utc == "06:30"
        and custom_policy.interval_hours == 12,
        "policy custom values",
    )
    check_result(
        custom_policy.sequence == ("canary", "prerelease", "stable"),
        "policy custom sequence",
    )
    with tempfile.TemporaryDirectory() as directory:
        policy_path = Path(directory) / "release-policy.json"
        policy_path.write_text(
            json.dumps(policy_data(interval_hours=6)), encoding="utf-8"
        )
        loaded_policy = canary_release.load_release_policy(policy_path)
        check_result(
            loaded_policy.interval_hours == 6, "policy loads from file"
        )
        policy_path.write_text("{not json", encoding="utf-8")
        expect_error(
            lambda: canary_release.load_release_policy(policy_path),
            "invalid release policy JSON",
            "invalid policy JSON rejected",
        )
    for label, data, needle in (
        ("policy not object", [], "must be a JSON object"),
        (
            "policy missing key",
            {k: v for k, v in policy_data().items() if k != "sequence"},
            "missing required key",
        ),
        ("policy unknown key", policy_data(extra=True), "unknown key"),
        (
            "policy schema version",
            policy_data(schema_version=2),
            "unsupported schema_version",
        ),
        (
            "policy schema bool",
            policy_data(schema_version=True),
            "schema_version must be an integer",
        ),
        (
            "policy schedule hour",
            policy_data(schedule_utc="24:00"),
            "schedule_utc",
        ),
        (
            "policy schedule minute",
            policy_data(schedule_utc="22:60"),
            "schedule_utc",
        ),
        (
            "policy schedule short",
            policy_data(schedule_utc="9:00"),
            "schedule_utc",
        ),
        (
            "policy interval zero",
            policy_data(interval_hours=0),
            "interval_hours must be a positive integer",
        ),
        (
            "policy interval negative",
            policy_data(interval_hours=-12),
            "interval_hours must be a positive integer",
        ),
        (
            "policy interval bool",
            policy_data(interval_hours=True),
            "interval_hours must be a positive integer",
        ),
        (
            "policy interval float",
            policy_data(interval_hours=1.5),
            "interval_hours must be a positive integer",
        ),
        (
            "policy sequence empty",
            policy_data(sequence=[]),
            "sequence must be a non-empty list",
        ),
        (
            "policy sequence string",
            policy_data(sequence="canary"),
            "sequence must be a non-empty list",
        ),
        (
            "policy sequence unknown",
            policy_data(sequence=["canary", "nightly"]),
            "must be one of canary, prerelease, stable",
        ),
        (
            "policy sequence duplicate",
            policy_data(sequence=["canary", "canary"]),
            "must not contain duplicate kinds",
        ),
    ):
        expect_error(
            lambda data=data: canary_release.parse_release_policy(data),
            needle,
            label,
        )

    rc_release = {
        "tag_name": "v0.1.0-rc.1",
        "name": "Reflect v0.1.0 RC 1",
        "target_commitish": OLD_SHA,
        "draft": False,
        "prerelease": True,
        "published_at": "2026-12-22T00:00:00Z",
        "created_at": "2026-12-22T00:00:00Z",
    }
    stable_release = {
        "tag_name": "v0.1.0",
        "name": "Reflect v0.1.0",
        "target_commitish": OLD_SHA,
        "draft": False,
        "prerelease": False,
        "published_at": "2026-12-22T00:00:00Z",
        "created_at": "2026-12-22T00:00:00Z",
    }

    # Next-kind selection for single and rotating sequences.
    check_result(
        canary_release.next_release_kind([], default_policy) == "canary",
        "empty releases select canary",
    )
    check_result(
        canary_release.next_release_kind(
            [release("v0.1.0-canary.1", OLD_SHA)], default_policy
        )
        == "canary",
        "canary sequence repeats canary",
    )
    check_result(
        canary_release.next_release_kind([], custom_policy) == "canary",
        "rotation starts at canary",
    )
    check_result(
        canary_release.next_release_kind(
            [release("v0.1.0-canary.1", OLD_SHA)], custom_policy
        )
        == "prerelease",
        "rotation canary to prerelease",
    )
    check_result(
        canary_release.next_release_kind(
            [
                release("v0.1.0-canary.1", OLD_SHA, "2026-12-20T00:00:00Z"),
                rc_release,
            ],
            custom_policy,
        )
        == "stable",
        "rotation prerelease to stable",
    )
    check_result(
        canary_release.next_release_kind(
            [
                rc_release,
                dict(stable_release, published_at="2026-12-23T00:00:00Z", created_at="2026-12-23T00:00:00Z"),
            ],
            custom_policy,
        )
        == "canary",
        "rotation stable cycles to canary",
    )
    check_result(
        canary_release.next_release_kind([rc_release], default_policy)
        == "canary",
        "kind outside sequence starts at first entry",
    )
    check_result(
        canary_release.next_release_kind(
            [
                {
                    "tag_name": "v0.1.1-canary.9",
                    "draft": False,
                    "published_at": "2026-12-23T00:00:00Z",
                }
            ],
            default_policy,
        )
        == "canary",
        "other project version release starts at first entry",
    )

    # Interval from configuration gates cadence and messages.
    policy_6h = canary_release.parse_release_policy(policy_data(interval_hours=6))
    six_hour_release = release(
        "v0.1.0-canary.1", OLD_SHA, "2026-12-19T06:00:00Z"
    )
    allowed, reason = canary_release.cadence_decision(
        [six_hour_release],
        datetime(2026, 12, 19, 11, 59, 0, tzinfo=timezone.utc),
        policy=policy_6h,
    )
    check_result(
        not allowed and "6 hours" in reason, "configured interval blocks early"
    )
    allowed, reason = canary_release.cadence_decision(
        [six_hour_release],
        datetime(2026, 12, 19, 12, 0, 0, tzinfo=timezone.utc),
        policy=policy_6h,
    )
    check_result(allowed, "configured interval allows at boundary")

    # Scheduled window helper and hourly tick catch-up semantics.
    check_result(
        canary_release.scheduled_window(
            datetime(2026, 12, 23, 21, 59, 59, tzinfo=timezone.utc), "22:00"
        )
        == datetime(2026, 12, 22, 22, 0, 0, tzinfo=timezone.utc),
        "window before schedule time uses previous day",
    )
    check_result(
        canary_release.scheduled_window(
            datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc), "22:00"
        )
        == datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc),
        "exact schedule time is current window",
    )
    check_result(
        canary_release.scheduled_window(
            datetime(2026, 12, 23, 22, 0, 1, tzinfo=timezone.utc), "22:00"
        )
        == datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc),
        "after schedule time is current window",
    )
    check_result(
        canary_release.next_scheduled_window(
            datetime(2026, 12, 23, 21, 59, 59, tzinfo=timezone.utc), "22:00"
        )
        == datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc),
        "next window before schedule time is same day",
    )
    check_result(
        canary_release.next_scheduled_window(
            datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc), "22:00"
        )
        == datetime(2026, 12, 24, 22, 0, 0, tzinfo=timezone.utc),
        "next window at schedule time is following day",
    )

    schedule_1h = canary_release.parse_release_policy(
        policy_data(interval_hours=1, schedule_utc="22:00")
    )
    midday = release("v0.1.0-canary.1", OLD_SHA, "2026-12-23T12:00:00Z")
    allowed, reason = canary_release.cadence_decision(
        [midday],
        datetime(2026, 12, 23, 13, 0, 0, tzinfo=timezone.utc),
        policy=schedule_1h,
    )
    check_result(
        not allowed
        and "scheduled window" in reason
        and "next window is 2026-12-23T22:00:00+00:00 UTC" in reason,
        "interval elapsed but scheduled window not yet reached",
    )
    allowed, reason = canary_release.cadence_decision(
        [midday],
        datetime(2026, 12, 23, 22, 0, 0, tzinfo=timezone.utc),
        policy=schedule_1h,
    )
    check_result(
        allowed and "scheduled window" in reason,
        "scheduled window allows release",
    )
    allowed, _ = canary_release.cadence_decision(
        [midday],
        datetime(2026, 12, 23, 23, 0, 0, tzinfo=timezone.utc),
        policy=schedule_1h,
    )
    check_result(allowed, "delayed tick catches up after schedule window")

    late_window = release("v0.1.0-canary.1", OLD_SHA, "2026-12-23T22:05:00Z")
    allowed, reason = canary_release.cadence_decision(
        [late_window],
        datetime(2026, 12, 23, 23, 30, 0, tzinfo=timezone.utc),
        policy=schedule_1h,
    )
    check_result(
        not allowed and "scheduled window" in reason,
        "same scheduled window releases only once",
    )
    allowed, _ = canary_release.cadence_decision(
        [late_window],
        datetime(2026, 12, 24, 22, 0, 0, tzinfo=timezone.utc),
        policy=schedule_1h,
    )
    check_result(allowed, "next day scheduled window releases again")

    schedule_2230 = canary_release.parse_release_policy(
        policy_data(interval_hours=1, schedule_utc="22:30")
    )
    early_evening = release("v0.1.0-canary.1", OLD_SHA, "2026-12-23T21:20:00Z")
    allowed, reason = canary_release.cadence_decision(
        [early_evening],
        datetime(2026, 12, 23, 22, 29, 0, tzinfo=timezone.utc),
        policy=schedule_2230,
    )
    check_result(
        not allowed and "scheduled window" in reason,
        "non-zero schedule minute waits for its window",
    )
    allowed, _ = canary_release.cadence_decision(
        [early_evening],
        datetime(2026, 12, 23, 22, 30, 0, tzinfo=timezone.utc),
        policy=schedule_2230,
    )
    check_result(allowed, "non-zero schedule minute releases at window")

    old_canary = release("v0.1.0-canary.1", OLD_SHA, "2026-12-22T22:00:30Z")
    allowed, _ = canary_release.cadence_decision(
        [old_canary],
        datetime(2026, 12, 24, 23, 15, 0, tzinfo=timezone.utc),
        policy=default_policy,
    )
    check_result(allowed, "missed daily ticks catch up at next tick")

    api = configured_api()
    api.releases = [release("v0.1.0-canary.1", OLD_SHA, "2026-12-22T23:00:00Z")]
    api.tags = [{"name": "v0.1.0-canary.1"}]
    result = canary_release.run_release(
        api,
        REPO,
        policy=schedule_1h,
        now=datetime(2026, 12, 23, 0, 0, 0, tzinfo=timezone.utc),
        settle_polls=1,
        log=lambda _msg: None,
    )
    check_result(
        not result.created and "scheduled window" in result.reason,
        "run skips before scheduled window",
    )
    check_result(
        not api.check_calls and not api.created,
        "scheduled window skip avoids checks and release",
    )

    # Rotating sequence creates prerelease then stable releases.
    api = configured_api()
    result = canary_release.run_release(
        api, REPO, policy=custom_policy, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.tag == "v0.1.0-rc.1",
        "rotation creates rc.1",
    )
    check_result(result.name == "Reflect v0.1.0 RC 1", "rc release name")
    payload = api.created[0]
    check_result(payload["prerelease"] is True, "rc release is prerelease")
    check_result(payload["make_latest"] == "false", "rc release is not latest")
    check_result(
        "v0.1.0-canary.1...v0.1.0-rc.1" in payload["body"],
        "rc compare link",
    )
    check_result(
        "Add streaming parser" in payload["body"], "rc body includes merged PRs"
    )

    api = configured_api()
    api.tags.append({"name": "v0.1.0-rc.1"})
    api.releases.append(rc_release)
    result = canary_release.run_release(
        api, REPO, policy=custom_policy, now=NOW, settle_polls=1, log=lambda _msg: None
    )
    check_result(
        result.created and result.tag == "v0.1.0", "rotation creates stable v0.1.0"
    )
    check_result(result.name == "Reflect v0.1.0", "stable release name")
    payload = api.created[0]
    check_result(payload["prerelease"] is False, "stable release is not prerelease")
    check_result(payload["make_latest"] == "true", "stable release is latest")
    check_result("v0.1.0-rc.1...v0.1.0" in payload["body"], "stable compare link")
    check_result(
        "Reject trailing commas" in payload["body"],
        "stable body includes merged PRs",
    )

    # Stable tag collision fails deterministically before checks or creation.
    api = configured_api()
    api.tags.append({"name": "v0.1.0"})
    api.releases.append(rc_release)
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            policy=custom_policy,
            now=NOW,
            settle_polls=1,
            log=lambda _msg: None,
        ),
        "refusing to reuse existing tag v0.1.0",
        "stable tag collision is explicit",
    )
    check_result(not api.created and not api.check_calls, "stable tag collision creates nothing")

    api = configured_api()
    api.releases.extend(
        [
            dict(
                stable_release,
                published_at="2026-12-01T00:00:00Z",
                created_at="2026-12-01T00:00:00Z",
            ),
            rc_release,
        ]
    )
    expect_error(
        lambda: canary_release.run_release(
            api,
            REPO,
            policy=custom_policy,
            now=NOW,
            settle_polls=1,
            log=lambda _msg: None,
        ),
        "refusing to reuse existing tag v0.1.0",
        "existing stable release tag collision is explicit",
    )
    check_result(not api.created, "existing stable release creates nothing")

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"canary_release tests failed: {len(failures)} failure(s), {passed} passed")
        return 1
    print(f"canary_release tests OK: {passed} checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
