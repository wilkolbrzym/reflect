#!/usr/bin/env python3
"""Create the next reflected Canary prerelease from verified main.

The workflow checks the cadence, waits for every check run on the resolved
``main`` commit to finish successfully (including CI gate and all CodeQL
languages), confirms that ``main`` did not move, builds release notes from
merged pull request metadata, and creates a prerelease tag with the next
``v0.1.0-canary.N`` number.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from pathlib import Path
from typing import Any, Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
import update_changelog  # noqa: E402

CANARY_TAG = re.compile(r"^v0\.1\.0-canary\.(\d+)$")
REQUIRED_CHECKS = (
    "CI gate",
    "Analyze (actions)",
    "Analyze (c-cpp)",
    "Analyze (python)",
)
MIN_CANARY_INTERVAL = timedelta(hours=24)


class ReleaseError(RuntimeError):
    """Raised when a release precondition or API operation fails."""


class GitHubError(RuntimeError):
    """Raised when the GitHub REST API returns an error."""

    def __init__(self, status: int, message: str) -> None:
        super().__init__(message)
        self.status = status


class GitHubAPI:
    def __init__(
        self,
        repository: str,
        token: str,
        base_url: str = "https://api.github.com",
        timeout: int = 30,
    ) -> None:
        self.repository = repository
        self.token = token
        self.base_url = base_url.rstrip("/")
        self.timeout = timeout

    def request(self, method: str, path: str, payload: Any = None) -> Any:
        url = f"{self.base_url}{path}"
        data = None
        if payload is not None:
            data = json.dumps(payload).encode("utf-8")
        headers = {
            "Accept": "application/vnd.github+json",
            "Authorization": f"Bearer {self.token}",
            "User-Agent": "reflect-canary-release",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        if data is not None:
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(url, data=data, method=method, headers=headers)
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
                exc.code, f"{method} {path} failed with HTTP {exc.code}: {message}"
            ) from exc
        except urllib.error.URLError as exc:
            raise GitHubError(0, f"{method} {path} failed: {exc.reason}") from exc
        if not raw:
            return {}
        try:
            return json.loads(raw)
        except json.JSONDecodeError as exc:
            raise GitHubError(0, f"{method} {path} returned invalid JSON") from exc

    def paginate(self, path: str, key: str | None = None, per_page: int = 100) -> list[Any]:
        separator = "&" if "?" in path else "?"
        results: list[Any] = []
        page = 1
        while page <= 100:
            data = self.request("GET", f"{path}{separator}per_page={per_page}&page={page}")
            if isinstance(data, list):
                items = data
            elif key and isinstance(data, dict):
                items = data.get(key) or []
            else:
                items = []
            results.extend(items)
            if len(items) < per_page:
                break
            page += 1
        return results

    def get_main_sha(self, branch: str = "main") -> str:
        data = self.request(
            "GET", f"/repos/{self.repository}/git/ref/heads/{branch}"
        )
        try:
            return str(data["object"]["sha"])
        except (KeyError, TypeError) as exc:
            raise GitHubError(0, f"could not resolve {branch} SHA") from exc

    def list_tags(self) -> list[dict[str, Any]]:
        return self.paginate(f"/repos/{self.repository}/tags")

    def list_releases(self) -> list[dict[str, Any]]:
        return self.paginate(f"/repos/{self.repository}/releases")

    def list_check_runs(self, sha: str) -> list[dict[str, Any]]:
        return self.paginate(
            f"/repos/{self.repository}/commits/{sha}/check-runs?filter=latest",
            key="check_runs",
        )

    def list_closed_pulls_page(self, page: int, per_page: int = 100) -> list[dict[str, Any]]:
        data = self.request(
            "GET",
            f"/repos/{self.repository}/pulls?state=closed&base=main"
            f"&sort=updated&direction=desc&per_page={per_page}&page={page}",
        )
        return data if isinstance(data, list) else []

    def list_pull_files(self, number: int) -> list[str]:
        items = self.paginate(f"/repos/{self.repository}/pulls/{number}/files")
        files: list[str] = []
        for item in items:
            if isinstance(item, dict) and item.get("filename"):
                files.append(str(item["filename"]))
            elif isinstance(item, str) and item:
                files.append(item)
        return files

    def get_commit_sha(self, ref: str) -> str:
        data = self.request("GET", f"/repos/{self.repository}/commits/{ref}")
        if isinstance(data, dict) and data.get("sha"):
            return str(data["sha"])
        raise GitHubError(0, f"could not resolve commit {ref}")

    def create_release(self, payload: dict[str, Any]) -> dict[str, Any]:
        data = self.request("POST", f"/repos/{self.repository}/releases", payload)
        return data if isinstance(data, dict) else {}


def parse_timestamp(value: Any) -> datetime | None:
    if value is None:
        return None
    text = str(value).strip()
    if not text:
        return None
    if text.endswith("Z"):
        text = text[:-1] + "+00:00"
    try:
        parsed = datetime.fromisoformat(text)
    except ValueError:
        return None
    if parsed.tzinfo is None:
        parsed = parsed.replace(tzinfo=timezone.utc)
    return parsed.astimezone(timezone.utc)


def canary_number(tag: Any) -> int | None:
    if not isinstance(tag, str):
        return None
    match = CANARY_TAG.match(tag.strip())
    if not match:
        return None
    number = int(match.group(1))
    return number if number > 0 else None


def canary_releases(releases: list[dict[str, Any]]) -> list[tuple[int, dict[str, Any]]]:
    found: list[tuple[int, dict[str, Any]]] = []
    for release in releases:
        number = canary_number(release.get("tag_name"))
        if number is not None:
            found.append((number, release))
    return sorted(found, key=lambda item: item[0])


def latest_canary_release(releases: list[dict[str, Any]]) -> tuple[int, dict[str, Any]] | None:
    found = canary_releases(releases)
    return found[-1] if found else None


def all_canary_numbers(
    releases: list[dict[str, Any]], tags: list[dict[str, Any]]
) -> set[int]:
    numbers: set[int] = set()
    for _, release in canary_releases(releases):
        number = canary_number(release.get("tag_name"))
        if number is not None:
            numbers.add(number)
    for tag in tags:
        name = tag.get("name") if isinstance(tag, dict) else tag
        number = canary_number(name)
        if number is not None:
            numbers.add(number)
    return numbers


def next_canary_number(
    releases: list[dict[str, Any]], tags: list[dict[str, Any]]
) -> int:
    numbers = all_canary_numbers(releases, tags)
    return (max(numbers) if numbers else 0) + 1


def canary_tag(number: int) -> str:
    return f"v0.1.0-canary.{number}"


def release_label(number: int) -> str:
    return f"Reflect v0.1.0 Canary {number}"


def cadence_decision(
    releases: list[dict[str, Any]],
    now: datetime,
    force_cadence: bool = False,
) -> tuple[bool, str]:
    latest = latest_canary_release(releases)
    if latest is None:
        return True, "no previous canary release"
    number, release = latest
    if force_cadence:
        return True, "cadence override requested by manual dispatch"
    published = parse_timestamp(
        release.get("published_at") or release.get("created_at")
    )
    if published is None:
        return True, "previous canary release has no timestamp"
    elapsed = now - published
    if elapsed < MIN_CANARY_INTERVAL:
        hours = elapsed.total_seconds() / 3600.0
        return (
            False,
            f"last canary v0.1.0-canary.{number} was {hours:.1f} hours ago; "
            "at least 24 hours are required",
        )
    hours = elapsed.total_seconds() / 3600.0
    return (
        True,
        f"last canary v0.1.0-canary.{number} was {hours:.1f} hours ago",
    )


def release_targets_sha(
    api: Any, release: dict[str, Any], sha: str
) -> bool:
    target = str(release.get("target_commitish") or "")
    if target == sha:
        return True
    if re.fullmatch(r"[0-9a-fA-F]{40}", target):
        return target.lower() == sha.lower()
    tag = release.get("tag_name")
    if not tag:
        return False
    try:
        return api.get_commit_sha(str(tag)) == sha
    except GitHubError:
        return False


def already_released(
    api: Any, releases: list[dict[str, Any]], sha: str
) -> str | None:
    for number, release in canary_releases(releases):
        if release_targets_sha(api, release, sha):
            return str(release.get("tag_name") or canary_tag(number))
    return None


@dataclass(frozen=True)
class CheckState:
    failed: tuple[str, ...]
    pending: tuple[str, ...]
    missing: tuple[str, ...]

    @property
    def ok(self) -> bool:
        return not self.failed and not self.pending and not self.missing

    def detail(self) -> str:
        parts: list[str] = []
        if self.failed:
            parts.append("failed: " + "; ".join(self.failed))
        if self.pending:
            parts.append("pending: " + ", ".join(sorted(set(self.pending))))
        if self.missing:
            parts.append("missing: " + ", ".join(self.missing))
        return "; ".join(parts)


def evaluate_check_runs(
    runs: list[dict[str, Any]],
    required_names: tuple[str, ...] = REQUIRED_CHECKS,
) -> CheckState:
    failed: list[str] = []
    pending: list[str] = []
    present: set[str] = set()
    successful: set[str] = set()
    required = set(required_names)
    for run in runs:
        name = str(run.get("name") or "")
        if not name:
            continue
        present.add(name)
        status = str(run.get("status") or "")
        conclusion = run.get("conclusion")
        if status != "completed":
            pending.append(name)
            continue
        if conclusion == "success":
            successful.add(name)
            continue
        if conclusion in {"neutral", "skipped"} and name not in required:
            continue
        if conclusion in {"neutral", "skipped"}:
            failed.append(f"required check '{name}' concluded {conclusion}")
        else:
            failed.append(f"check '{name}' concluded {conclusion or 'unknown'}")
    missing: list[str] = []
    for name in required_names:
        if name not in present:
            missing.append(name)
        elif name not in successful and not any(
            item.startswith(f"required check '{name}'") for item in failed
        ):
            # Present but only pending runs exist (or an unexpected state).
            if name not in pending:
                failed.append(f"required check '{name}' did not succeed")
    return CheckState(
        failed=tuple(failed),
        pending=tuple(pending),
        missing=tuple(missing),
    )


def wait_for_checks(
    api: Any,
    sha: str,
    required_names: tuple[str, ...] = REQUIRED_CHECKS,
    timeout_seconds: int = 5400,
    poll_seconds: int = 30,
    clock_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
    settle_polls: int = 2,
    log: Callable[[str], None] = print,
    expected_main_sha: str | None = None,
    main_sha_getter: Callable[[], str] | None = None,
) -> list[dict[str, Any]]:
    start = clock_fn()
    deadline = start + max(0, timeout_seconds)
    clean_polls = 0
    settle = max(1, settle_polls)

    def verify_main() -> None:
        if expected_main_sha is None or main_sha_getter is None:
            return
        current = main_sha_getter()
        if current != expected_main_sha:
            raise ReleaseError(
                f"main moved from {expected_main_sha} to {current} while waiting "
                "for checks; aborting without creating a release"
            )

    while True:
        verify_main()
        runs = api.list_check_runs(sha)
        state = evaluate_check_runs(runs, required_names)
        if state.failed:
            raise ReleaseError(
                f"check failure on {sha}: {'; '.join(state.failed)}"
            )
        if state.ok:
            clean_polls += 1
            log(
                f"all checks completed successfully on {sha} "
                f"({clean_polls}/{settle})"
            )
            # Reject a move that happened while the check runs were fetched.
            verify_main()
            if clean_polls >= settle:
                return runs
        else:
            clean_polls = 0
            log(f"waiting for checks on {sha}: {state.detail()}")
        now = clock_fn()
        remaining = deadline - now
        if remaining <= 0:
            raise ReleaseError(
                f"timed out waiting for checks on {sha}: {state.detail()}"
            )
        sleep_seconds = min(float(poll_seconds), remaining)
        if sleep_seconds < 0:
            sleep_seconds = 0.0
        sleep_fn(sleep_seconds)


def collect_merged_prs(
    api: Any,
    since: datetime | None,
    log: Callable[[str], None] = print,
) -> list[dict[str, Any]]:
    pulls: list[dict[str, Any]] = []
    page = 1
    while page <= 100:
        batch = api.list_closed_pulls_page(page)
        if not batch:
            break
        for pr in batch:
            base = (pr.get("base") or {}).get("ref")
            if base not in (None, "main"):
                continue
            merged_at = parse_timestamp(pr.get("merged_at"))
            if merged_at is None:
                continue
            if since is not None and merged_at <= since:
                continue
            pulls.append(pr)
        if since is not None:
            last_updated = parse_timestamp(batch[-1].get("updated_at"))
            if last_updated is not None and last_updated < since:
                break
        if len(batch) < 100:
            break
        page += 1
    log(f"found {len(pulls)} merged pull request(s) since previous canary")
    return pulls


def pr_metadata(
    api: Any,
    pr: dict[str, Any],
    repository: str,
) -> dict[str, Any]:
    number = int(pr.get("number") or 0)
    user = pr.get("user") or {}
    head = pr.get("head") or {}
    labels = []
    for label in pr.get("labels") or []:
        if isinstance(label, dict) and label.get("name"):
            labels.append(str(label["name"]))
        elif isinstance(label, str):
            labels.append(label)
    meta: dict[str, Any] = {
        "number": number,
        "title": pr.get("title") or "",
        "body": pr.get("body") or "",
        "labels": labels,
        "files": [],
        "merged_at": pr.get("merged_at"),
        "merge_commit_sha": pr.get("merge_commit_sha"),
        "author": user.get("login") or "",
        "branch": head.get("ref") or "",
        "repository": repository,
        "url": pr.get("html_url") or "",
    }
    # Do not spend an API call on updates that will be skipped anyway.
    if update_changelog.skip_reason(meta) is None:
        meta["files"] = api.list_pull_files(number)
    return meta


def gather_pr_metadata(
    api: Any,
    pulls: list[dict[str, Any]],
    repository: str,
) -> list[dict[str, Any]]:
    metadata = [pr_metadata(api, pr, repository) for pr in pulls]
    return metadata


def run_release(
    api: Any,
    repository: str,
    *,
    now: datetime | None = None,
    force_cadence: bool = False,
    wait_timeout_seconds: int = 5400,
    poll_seconds: int = 30,
    settle_polls: int = 2,
    clock_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> "ReleaseResult":
    if now is None:
        now = datetime.now(timezone.utc)
    log(f"canary release for {repository}")
    releases = api.list_releases()
    tags = api.list_tags()
    main_sha = api.get_main_sha()
    log(f"resolved main at {main_sha}")

    released_tag = already_released(api, releases, main_sha)
    if released_tag:
        reason = f"main {main_sha} is already released as {released_tag}"
        log(f"skip: {reason}")
        return ReleaseResult(created=False, reason=reason, sha=main_sha, tag=released_tag)

    allowed, cadence_reason = cadence_decision(releases, now, force_cadence)
    if not allowed:
        log(f"skip: {cadence_reason}")
        return ReleaseResult(created=False, reason=cadence_reason, sha=main_sha)
    log(cadence_reason)

    log(f"waiting for all check runs on {main_sha}")
    wait_for_checks(
        api,
        main_sha,
        REQUIRED_CHECKS,
        timeout_seconds=wait_timeout_seconds,
        poll_seconds=poll_seconds,
        clock_fn=clock_fn,
        sleep_fn=sleep_fn,
        settle_polls=settle_polls,
        log=log,
        expected_main_sha=main_sha,
        main_sha_getter=api.get_main_sha,
    )

    current_main = api.get_main_sha()
    if current_main != main_sha:
        raise ReleaseError(
            f"main moved from {main_sha} to {current_main} while waiting for checks; "
            "aborting without creating a release"
        )

    # Refresh release and tag state immediately before creation so a racing tag
    # cannot collide with the selected number.
    releases = api.list_releases()
    tags = api.list_tags()
    released_tag = already_released(api, releases, main_sha)
    if released_tag:
        reason = f"main {main_sha} became released as {released_tag} while waiting"
        log(f"skip: {reason}")
        return ReleaseResult(created=False, reason=reason, sha=main_sha, tag=released_tag)

    number = next_canary_number(releases, tags)
    tag = canary_tag(number)
    existing_names = {
        str(item.get("tag_name") or "")
        for item in releases
        if isinstance(item, dict)
    } | {
        str(item.get("name") or "")
        for item in tags
        if isinstance(item, dict)
    }
    if tag in existing_names:
        raise ReleaseError(f"refusing to reuse existing tag {tag}")

    latest = latest_canary_release(releases)
    previous_tag: str | None = None
    since: datetime | None = None
    if latest is not None:
        latest_number, latest_release = latest
        previous_tag = str(latest_release.get("tag_name") or canary_tag(latest_number))
        since = parse_timestamp(
            latest_release.get("published_at") or latest_release.get("created_at")
        )
    else:
        tag_numbers = sorted(
            value
            for value in (
                canary_number(item.get("name") if isinstance(item, dict) else item)
                for item in tags
            )
            if value is not None
        )
        if tag_numbers:
            previous_tag = canary_tag(tag_numbers[-1])

    pulls = collect_merged_prs(api, since, log=log)
    metadata = gather_pr_metadata(api, pulls, repository)
    body = update_changelog.build_release_body(
        metadata, previous_tag, tag, repository, verified_sha=main_sha
    )
    name = release_label(number)

    # Final verification after the metadata reads: never tag a SHA that is no
    # longer the tip of main.
    current_main = api.get_main_sha()
    if current_main != main_sha:
        raise ReleaseError(
            f"main moved from {main_sha} to {current_main} before creating "
            "the release; aborting without creating a release"
        )
    payload = {
        "tag_name": tag,
        "target_commitish": main_sha,
        "name": name,
        "body": body,
        "draft": False,
        "prerelease": True,
        "make_latest": "false",
    }
    log(f"creating {tag} ({name}) on {main_sha}")
    try:
        release = api.create_release(payload)
    except GitHubError as exc:
        raise ReleaseError(f"failed to create release {tag}: {exc}") from exc
    log(f"created {tag}: {release.get('html_url', '')}")
    return ReleaseResult(
        created=True,
        reason="created",
        tag=tag,
        name=name,
        sha=main_sha,
        body=body,
        release=release,
    )


@dataclass(frozen=True)
class ReleaseResult:
    created: bool
    reason: str
    tag: str | None = None
    name: str | None = None
    sha: str | None = None
    body: str | None = None
    release: dict[str, Any] | None = None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repository",
        default="",
        help="owner/repo; defaults to GITHUB_REPOSITORY",
    )
    parser.add_argument(
        "--wait-timeout-seconds",
        type=int,
        default=5400,
        help="maximum seconds to wait for check runs (default: 5400)",
    )
    parser.add_argument(
        "--poll-seconds",
        type=int,
        default=30,
        help="seconds between check-run polls (default: 30)",
    )
    parser.add_argument(
        "--settle-polls",
        type=int,
        default=2,
        help="consecutive green polls required before releasing (default: 2)",
    )
    parser.add_argument(
        "--force-cadence",
        action="store_true",
        help="skip the 24 hour cadence check; check gates still apply",
    )
    args = parser.parse_args(argv)
    repository = args.repository or str(os.environ.get("GITHUB_REPOSITORY", ""))
    token = str(os.environ.get("GITHUB_TOKEN") or "")
    force_cadence = args.force_cadence or str(
        os.environ.get("FORCE_CADENCE", "")
    ).lower() in {"1", "true", "yes"}
    if not repository:
        print("ERROR: --repository or GITHUB_REPOSITORY is required", file=sys.stderr)
        return 1
    if not token:
        print("ERROR: GITHUB_TOKEN or GH_TOKEN is required", file=sys.stderr)
        return 1
    api = GitHubAPI(repository, token)
    try:
        result = run_release(
            api,
            repository,
            force_cadence=force_cadence,
            wait_timeout_seconds=args.wait_timeout_seconds,
            poll_seconds=args.poll_seconds,
            settle_polls=args.settle_polls,
        )
    except (ReleaseError, GitHubError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    if not result.created:
        print(f"skipped: {result.reason}")
        return 0
    print(f"created {result.tag} ({result.name}) on {result.sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
