#!/usr/bin/env python3
"""Create the next configured Reflect release from verified main.

The workflow runs on an hourly tick and reads ``.github/release-policy.json``
for the scheduled release window, cadence interval, and release kind sequence.
The script proceeds only when ``schedule_utc`` has been reached since the
previous release publication and ``interval_hours`` have elapsed, so a delayed
or missed tick catches up at the next tick. It waits for every check run on the
resolved ``main`` commit to finish successfully (including CI gate and all
CodeQL languages), restarts the bounded wait whenever ``main`` moves, builds
release notes from merged pull request metadata, and creates the next release
for the selected kind on the final verified SHA.
"""

from __future__ import annotations

import argparse
import base64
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

ROOT = Path(__file__).resolve().parents[2]
PROJECT_CMAKE = ROOT / "CMakeLists.txt"
DEFAULT_POLICY_PATH = ROOT / ".github" / "release-policy.json"
ALLOWED_KINDS = ("canary", "prerelease", "stable")
SCHEDULE_UTC_RE = re.compile(r"^(?:[01][0-9]|2[0-3]):[0-5][0-9]$")
PROJECT_VERSION_RE = re.compile(
    r"\bproject\s*\([^)]*?\bVERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\b",
    re.DOTALL,
)
RELEASE_TAG_PATTERNS = {
    "canary": re.compile(r"^v([0-9]+\.[0-9]+\.[0-9]+)-canary\.(\d+)$"),
    "prerelease": re.compile(r"^v([0-9]+\.[0-9]+\.[0-9]+)-rc\.(\d+)$"),
    "stable": re.compile(r"^v([0-9]+\.[0-9]+\.[0-9]+)$"),
}
REQUIRED_CHECKS = (
    "CI gate",
    "Analyze (actions)",
    "Analyze (c-cpp)",
    "Analyze (python)",
)
RELEASE_JOB_CHECK_NAME = "Create Canary release"


class ReleaseError(RuntimeError):
    """Raised when a release precondition or API operation fails."""


class GitHubError(RuntimeError):
    """Raised when the GitHub REST API returns an error."""

    def __init__(self, status: int, message: str) -> None:
        super().__init__(message)
        self.status = status


class MainMovedError(ReleaseError):
    """Raised when main moves during check verification."""

    def __init__(self, previous: str, current: str, context: str) -> None:
        super().__init__(
            f"main moved from {previous} to {current} {context}"
        )
        self.previous = previous
        self.current = current


@dataclass(frozen=True)
class ReleasePolicy:
    schema_version: int
    schedule_utc: str
    interval_hours: int
    sequence: tuple[str, ...]

    @property
    def interval(self) -> timedelta:
        return timedelta(hours=self.interval_hours)


def parse_release_policy(
    data: Any, source: str = "release policy"
) -> ReleasePolicy:
    if not isinstance(data, dict):
        raise ReleaseError(f"{source}: policy must be a JSON object")
    expected = ("schema_version", "schedule_utc", "interval_hours", "sequence")
    missing = [key for key in expected if key not in data]
    if missing:
        raise ReleaseError(
            f"{source}: missing required key(s): {', '.join(missing)}"
        )
    unknown = sorted(set(data) - set(expected))
    if unknown:
        raise ReleaseError(f"{source}: unknown key(s): {', '.join(unknown)}")
    schema_version = data["schema_version"]
    if isinstance(schema_version, bool) or not isinstance(schema_version, int):
        raise ReleaseError(f"{source}: schema_version must be an integer")
    if schema_version != 1:
        raise ReleaseError(
            f"{source}: unsupported schema_version {schema_version}"
        )
    schedule_utc = data["schedule_utc"]
    if (
        not isinstance(schedule_utc, str)
        or SCHEDULE_UTC_RE.fullmatch(schedule_utc) is None
    ):
        raise ReleaseError(
            f"{source}: schedule_utc must use HH:MM 24-hour UTC format"
        )
    interval_hours = data["interval_hours"]
    if isinstance(interval_hours, bool) or not isinstance(interval_hours, int):
        raise ReleaseError(
            f"{source}: interval_hours must be a positive integer"
        )
    if interval_hours <= 0:
        raise ReleaseError(
            f"{source}: interval_hours must be a positive integer"
        )
    sequence = data["sequence"]
    if not isinstance(sequence, list) or not sequence:
        raise ReleaseError(
            f"{source}: sequence must be a non-empty list of release kinds"
        )
    kinds: list[str] = []
    for entry in sequence:
        if not isinstance(entry, str) or entry not in ALLOWED_KINDS:
            raise ReleaseError(
                f"{source}: sequence entry {entry!r} must be one of "
                f"{', '.join(ALLOWED_KINDS)}"
            )
        kinds.append(entry)
    if len(set(kinds)) != len(kinds):
        raise ReleaseError(f"{source}: sequence must not contain duplicate kinds")
    return ReleasePolicy(
        schema_version=schema_version,
        schedule_utc=schedule_utc,
        interval_hours=interval_hours,
        sequence=tuple(kinds),
    )


def load_release_policy(path: Path | str | None = None) -> ReleasePolicy:
    policy_path = Path(path) if path is not None else DEFAULT_POLICY_PATH
    try:
        raw = policy_path.read_text(encoding="utf-8")
    except OSError as exc:
        raise ReleaseError(
            f"cannot read release policy {policy_path}: {exc}"
        ) from exc
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise ReleaseError(
            f"invalid release policy JSON in {policy_path}: {exc}"
        ) from exc
    return parse_release_policy(data, source=str(policy_path))


def project_version(
    cmake_path: Path | None = None,
    *,
    text: str | None = None,
    source: str | None = None,
) -> str:
    path = cmake_path or PROJECT_CMAKE
    label = source or str(path)
    if text is None:
        try:
            text = path.read_text(encoding="utf-8")
        except OSError as exc:
            raise ReleaseError(
                f"cannot read project version from {label}: {exc}"
            ) from exc
    match = PROJECT_VERSION_RE.search(text)
    if match is None:
        raise ReleaseError(
            f"cannot determine project version from project(VERSION ...) in {label}"
        )
    return match.group(1)


def _read_repository_file(
    api: Any,
    path: str,
    ref: str,
    local_path: Path,
) -> str:
    getter = getattr(api, "get_file_text", None)
    if not callable(getter):
        try:
            return local_path.read_text(encoding="utf-8")
        except OSError as exc:
            raise ReleaseError(
                f"cannot read {path} at {ref}: {exc}"
            ) from exc
    try:
        return str(getter(path, ref))
    except GitHubError as exc:
        raise ReleaseError(
            f"cannot read {path} at {ref}: {exc}"
        ) from exc


def project_version_at(api: Any, ref: str) -> str:
    text = _read_repository_file(api, "CMakeLists.txt", ref, PROJECT_CMAKE)
    return project_version(
        text=text, source=f"CMakeLists.txt@{ref[:12]}"
    )


def load_release_policy_at(api: Any, ref: str) -> ReleasePolicy:
    source = f".github/release-policy.json@{ref[:12]}"
    raw = _read_repository_file(
        api, ".github/release-policy.json", ref, DEFAULT_POLICY_PATH
    )
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise ReleaseError(
            f"invalid release policy JSON in {source}: {exc}"
        ) from exc
    return parse_release_policy(data, source=source)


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

    def get_file_text(self, path: str, ref: str) -> str:
        data = self.request(
            "GET",
            f"/repos/{self.repository}/contents/{path}?ref={ref}",
        )
        if not isinstance(data, dict):
            raise GitHubError(0, f"could not read {path} at {ref}")
        content = data.get("content")
        encoding = data.get("encoding")
        if not isinstance(content, str):
            raise GitHubError(0, f"could not read {path} at {ref}")
        if encoding == "base64":
            try:
                raw = base64.b64decode(content)
            except (ValueError, TypeError) as exc:
                raise GitHubError(
                    0, f"could not decode {path} at {ref}: {exc}"
                ) from exc
            try:
                return raw.decode("utf-8")
            except UnicodeDecodeError as exc:
                raise GitHubError(
                    0, f"{path} at {ref} is not valid UTF-8: {exc}"
                ) from exc
        if encoding in (None, "none", ""):
            return content
        raise GitHubError(
            0, f"unsupported content encoding for {path} at {ref}: {encoding}"
        )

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


def parse_release_tag_details(
    tag: Any,
) -> tuple[str, str, int] | None:
    if not isinstance(tag, str):
        return None
    text = tag.strip()
    for kind, pattern in RELEASE_TAG_PATTERNS.items():
        match = pattern.match(text)
        if match is None:
            continue
        tag_version = match.group(1)
        if kind == "stable":
            return kind, tag_version, 0
        number = int(match.group(2))
        if number <= 0:
            return None
        return kind, tag_version, number
    return None


def parse_release_tag(
    tag: Any, version: str | None = None
) -> tuple[str, int] | None:
    details = parse_release_tag_details(tag)
    if details is None:
        return None
    kind, tag_version, number = details
    expected_version = version or project_version()
    if tag_version != expected_version:
        return None
    return kind, number


def release_kind(tag: Any, version: str | None = None) -> str | None:
    parsed = parse_release_tag(tag, version)
    return parsed[0] if parsed is not None else None


def release_number(tag: Any, version: str | None = None) -> int | None:
    parsed = parse_release_tag(tag, version)
    return parsed[1] if parsed is not None else None


def canary_number(tag: Any) -> int | None:
    parsed = parse_release_tag(tag, project_version())
    if parsed is None or parsed[0] != "canary":
        return None
    return parsed[1]


def canary_releases(
    releases: list[dict[str, Any]], version: str | None = None
) -> list[tuple[int, dict[str, Any]]]:
    expected_version = version or project_version()
    found: list[tuple[int, dict[str, Any]]] = []
    for release in releases:
        parsed = parse_release_tag(release.get("tag_name"), expected_version)
        if parsed is None or parsed[0] != "canary":
            continue
        found.append((parsed[1], release))
    return sorted(found, key=lambda item: item[0])


def latest_canary_release(
    releases: list[dict[str, Any]], version: str | None = None
) -> tuple[int, dict[str, Any]] | None:
    found = canary_releases(releases, version)
    return found[-1] if found else None


def all_kind_numbers(
    releases: list[dict[str, Any]],
    tags: list[dict[str, Any]],
    kind: str,
    version: str | None = None,
) -> set[int]:
    expected_version = version or project_version()
    numbers: set[int] = set()
    for release in releases:
        if not isinstance(release, dict):
            continue
        parsed = parse_release_tag(release.get("tag_name"), expected_version)
        if parsed is not None and parsed[0] == kind and parsed[1] > 0:
            numbers.add(parsed[1])
    for tag in tags:
        name = tag.get("name") if isinstance(tag, dict) else tag
        parsed = parse_release_tag(name, expected_version)
        if parsed is not None and parsed[0] == kind and parsed[1] > 0:
            numbers.add(parsed[1])
    return numbers


def all_canary_numbers(
    releases: list[dict[str, Any]], tags: list[dict[str, Any]]
) -> set[int]:
    return all_kind_numbers(releases, tags, "canary")


def next_kind_number(
    releases: list[dict[str, Any]],
    tags: list[dict[str, Any]],
    kind: str,
    version: str | None = None,
) -> int:
    numbers = all_kind_numbers(releases, tags, kind, version)
    return (max(numbers) if numbers else 0) + 1


def next_canary_number(
    releases: list[dict[str, Any]], tags: list[dict[str, Any]]
) -> int:
    return next_kind_number(releases, tags, "canary")


def release_tag_for(kind: str, number: int, version: str) -> str:
    if kind == "canary":
        return f"v{version}-canary.{number}"
    if kind == "prerelease":
        return f"v{version}-rc.{number}"
    if kind == "stable":
        return f"v{version}"
    raise ReleaseError(f"unknown release kind: {kind}")


def release_name_for(kind: str, number: int, version: str) -> str:
    if kind == "canary":
        return f"Reflect v{version} Canary {number}"
    if kind == "prerelease":
        return f"Reflect v{version} RC {number}"
    if kind == "stable":
        return f"Reflect v{version}"
    raise ReleaseError(f"unknown release kind: {kind}")


def canary_tag(number: int, version: str | None = None) -> str:
    return release_tag_for("canary", number, version or project_version())


def release_label(number: int, version: str | None = None) -> str:
    return release_name_for("canary", number, version or project_version())


def release_timestamp(release: dict[str, Any]) -> datetime | None:
    return parse_timestamp(
        release.get("published_at") or release.get("created_at")
    )


def _release_sort_key_parts(
    release: dict[str, Any],
    index: int,
    sequence: tuple[str, ...],
    kind: str | None,
    number: int,
) -> tuple[bool, datetime, int, int, int]:
    timestamp = release_timestamp(release)
    sequence_index = sequence.index(kind) if kind in sequence else -1
    return (
        timestamp is not None,
        timestamp or datetime.min.replace(tzinfo=timezone.utc),
        sequence_index,
        number,
        index,
    )


def _release_sort_key(
    release: dict[str, Any],
    index: int,
    sequence: tuple[str, ...],
    version: str,
) -> tuple[bool, datetime, int, int, int]:
    parsed = parse_release_tag(release.get("tag_name"), version)
    kind = parsed[0] if parsed is not None else None
    number = parsed[1] if parsed is not None else 0
    return _release_sort_key_parts(release, index, sequence, kind, number)


def latest_published_release(
    releases: list[dict[str, Any]],
    version: str | None = None,
) -> dict[str, Any] | None:
    expected_version = version or project_version()
    candidates: list[
        tuple[tuple[bool, datetime, int, int, int], dict[str, Any]]
    ] = []
    for index, release in enumerate(releases):
        if not isinstance(release, dict) or release.get("draft") is True:
            continue
        tag = release.get("tag_name")
        if not isinstance(tag, str) or not tag.strip():
            continue
        key = _release_sort_key(release, index, ALLOWED_KINDS, expected_version)
        candidates.append((key, release))
    if not candidates:
        return None
    candidates.sort(key=lambda item: item[0])
    return candidates[-1][1]


def latest_sequence_release(
    releases: list[dict[str, Any]],
    sequence: tuple[str, ...],
    version: str | None = None,
) -> tuple[str, dict[str, Any]] | None:
    expected_version = version or project_version()
    candidates: list[
        tuple[tuple[bool, datetime, int, int, int], str, dict[str, Any]]
    ] = []
    for index, release in enumerate(releases):
        if not isinstance(release, dict) or release.get("draft") is True:
            continue
        parsed = parse_release_tag(release.get("tag_name"), expected_version)
        if parsed is None or parsed[0] not in sequence:
            continue
        key = _release_sort_key(release, index, sequence, expected_version)
        candidates.append((key, parsed[0], release))
    if not candidates:
        return None
    candidates.sort(key=lambda item: item[0])
    _, kind, release = candidates[-1]
    return kind, release


def latest_sequence_release_across_versions(
    releases: list[dict[str, Any]],
    sequence: tuple[str, ...],
) -> tuple[str, dict[str, Any]] | None:
    candidates: list[
        tuple[tuple[bool, datetime, int, int, int], str, dict[str, Any]]
    ] = []
    for index, release in enumerate(releases):
        if not isinstance(release, dict) or release.get("draft") is True:
            continue
        details = parse_release_tag_details(release.get("tag_name"))
        if details is None or details[0] not in sequence:
            continue
        kind, _tag_version, number = details
        key = _release_sort_key_parts(
            release, index, sequence, kind, number
        )
        candidates.append((key, kind, release))
    if not candidates:
        return None
    candidates.sort(key=lambda item: item[0])
    _, kind, release = candidates[-1]
    return kind, release


def next_release_kind(
    releases: list[dict[str, Any]],
    policy: ReleasePolicy,
    version: str | None = None,
) -> str:
    expected_version = version or project_version()
    latest = latest_published_release(releases, expected_version)
    kind = (
        release_kind(latest.get("tag_name"), expected_version)
        if latest is not None
        else None
    )
    if kind in policy.sequence:
        index = policy.sequence.index(kind)
        return policy.sequence[(index + 1) % len(policy.sequence)]
    return policy.sequence[0]


@dataclass(frozen=True)
class ReleasePlan:
    kind: str
    tag: str
    name: str
    prerelease: bool
    make_latest: str


def existing_release_names(
    releases: list[dict[str, Any]], tags: list[dict[str, Any]]
) -> set[str]:
    names = {
        str(item.get("tag_name") or "")
        for item in releases
        if isinstance(item, dict) and item.get("tag_name")
    }
    names.update(
        str(item.get("name") or "")
        for item in tags
        if isinstance(item, dict) and item.get("name")
    )
    return names


def plan_release(
    kind: str,
    releases: list[dict[str, Any]],
    tags: list[dict[str, Any]],
    version: str | None = None,
) -> ReleasePlan:
    expected_version = version or project_version()
    if kind not in ALLOWED_KINDS:
        raise ReleaseError(f"unknown release kind: {kind}")
    existing = existing_release_names(releases, tags)
    number = 0
    if kind == "stable":
        tag = release_tag_for(kind, number, expected_version)
        if tag in existing:
            raise ReleaseError(f"refusing to reuse existing tag {tag}")
    else:
        number = next_kind_number(releases, tags, kind, expected_version)
        tag = release_tag_for(kind, number, expected_version)
        if tag in existing:
            raise ReleaseError(f"refusing to reuse existing tag {tag}")
    name = release_name_for(kind, number, expected_version)
    return ReleasePlan(
        kind=kind,
        tag=tag,
        name=name,
        prerelease=kind != "stable",
        make_latest="true" if kind == "stable" else "false",
    )


def latest_tag_for_sequence(
    tags: list[dict[str, Any]],
    sequence: tuple[str, ...],
    version: str | None = None,
) -> str | None:
    expected_version = version or project_version()
    candidates: list[tuple[tuple[int, int, int], str]] = []
    for index, tag in enumerate(tags):
        name = tag.get("name") if isinstance(tag, dict) else tag
        parsed = parse_release_tag(name, expected_version)
        if parsed is None or parsed[0] not in sequence:
            continue
        kind, number = parsed
        candidates.append(((sequence.index(kind), number, index), str(name)))
    if not candidates:
        return None
    return max(candidates)[1]


def scheduled_window(now: datetime, schedule_utc: str) -> datetime:
    """Return the latest scheduled release window at or before ``now``."""
    if now.tzinfo is None:
        now = now.replace(tzinfo=timezone.utc)
    now = now.astimezone(timezone.utc)
    hour_text, minute_text = schedule_utc.split(":")
    candidate = now.replace(
        hour=int(hour_text), minute=int(minute_text), second=0, microsecond=0
    )
    if candidate > now:
        candidate -= timedelta(days=1)
    return candidate


def next_scheduled_window(now: datetime, schedule_utc: str) -> datetime:
    """Return the first scheduled release window strictly after ``now``."""
    if now.tzinfo is None:
        now = now.replace(tzinfo=timezone.utc)
    now = now.astimezone(timezone.utc)
    hour_text, minute_text = schedule_utc.split(":")
    candidate = now.replace(
        hour=int(hour_text), minute=int(minute_text), second=0, microsecond=0
    )
    if candidate <= now:
        candidate += timedelta(days=1)
    return candidate


def cadence_decision(
    releases: list[dict[str, Any]],
    now: datetime,
    force_cadence: bool = False,
    *,
    policy: ReleasePolicy | None = None,
    version: str | None = None,
) -> tuple[bool, str]:
    policy = policy or load_release_policy()
    expected_version = version or project_version()
    if now.tzinfo is None:
        now = now.replace(tzinfo=timezone.utc)
    now = now.astimezone(timezone.utc)
    latest = latest_sequence_release(releases, policy.sequence, expected_version)
    if latest is None:
        latest = latest_sequence_release_across_versions(
            releases, policy.sequence
        )
    single_canary = policy.sequence == ("canary",)
    noun = "canary release" if single_canary else "release"
    if latest is None:
        return True, f"no previous {noun}"
    kind, release = latest
    if force_cadence:
        return True, "cadence override requested by manual dispatch"
    published = release_timestamp(release)
    if published is None:
        return True, f"previous {noun} has no timestamp"
    elapsed = now - published
    tag = str(release.get("tag_name") or "")
    label = "canary" if kind == "canary" else "release"
    hours = elapsed.total_seconds() / 3600.0
    if elapsed < policy.interval:
        return (
            False,
            f"last {label} {tag} was {hours:.1f} hours ago; "
            f"at least {policy.interval_hours} hours are required",
        )
    window = scheduled_window(now, policy.schedule_utc)
    if published >= window:
        following = next_scheduled_window(now, policy.schedule_utc)
        return (
            False,
            f"no scheduled window at {policy.schedule_utc} UTC has been reached "
            f"since last {label} {tag} was published at "
            f"{published.isoformat()}; next window is {following.isoformat()} UTC",
        )
    return (
        True,
        f"last {label} {tag} was {hours:.1f} hours ago; "
        f"scheduled window {window.isoformat()} UTC reached",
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
    api: Any,
    releases: list[dict[str, Any]],
    sha: str,
    *,
    kind: str = "canary",
    version: str | None = None,
) -> str | None:
    expected_version = version or project_version()
    for release in releases:
        if not isinstance(release, dict) or release.get("draft") is True:
            continue
        tag = release.get("tag_name")
        parsed = parse_release_tag(tag, expected_version)
        if parsed is None or parsed[0] != kind:
            continue
        if release_targets_sha(api, release, sha):
            return str(tag)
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
        if name == RELEASE_JOB_CHECK_NAME:
            # The release job's own check run is associated with the resolved
            # main commit and never completes while this process is polling.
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
            raise MainMovedError(
                expected_main_sha, current, "while waiting for checks"
            )

    while True:
        verify_main()
        runs = api.list_check_runs(sha)
        state = evaluate_check_runs(runs, required_names)
        if state.failed:
            # A new push to main can cancel an in-flight check run on the
            # previous SHA. Only failures on the current tip of main abort;
            # otherwise let run_release restart the bounded wait on new main.
            verify_main()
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
    policy: ReleasePolicy | None = None,
    now: datetime | None = None,
    force_cadence: bool = False,
    wait_timeout_seconds: int = 5400,
    poll_seconds: int = 30,
    settle_polls: int = 2,
    clock_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> "ReleaseResult":
    policy_override = policy
    if now is None:
        now = datetime.now(timezone.utc)
    main_sha = api.get_main_sha()
    version = ""
    policy: ReleasePolicy | None = policy_override

    def refresh_context(sha: str) -> None:
        nonlocal version, policy
        version = project_version_at(api, sha)
        if policy_override is None:
            policy = load_release_policy_at(api, sha)
        assert policy is not None
        log(
            f"resolved project version {version} at {sha} with policy "
            f"{policy.interval_hours}h/{policy.schedule_utc} UTC/"
            f"{'/'.join(policy.sequence)}"
        )

    refresh_context(main_sha)
    log(
        f"release run for {repository}: every {policy.interval_hours}h, "
        f"sequence {'/'.join(policy.sequence)}, schedule {policy.schedule_utc} UTC"
    )
    log(f"resolved main at {main_sha}")
    start = clock_fn()
    deadline = start + max(0, wait_timeout_seconds)
    releases: list[dict[str, Any]] = []
    tags: list[dict[str, Any]] = []
    kind = ""

    def refresh_state() -> "ReleaseResult | None":
        nonlocal releases, tags, kind
        assert policy is not None
        releases = api.list_releases()
        tags = api.list_tags()
        kind = next_release_kind(releases, policy, version)
        if kind == "stable":
            stable_tag_value = release_tag_for("stable", 0, version)
            if stable_tag_value in existing_release_names(releases, tags):
                raise ReleaseError(
                    f"refusing to reuse existing tag {stable_tag_value}"
                )
        released_tag = already_released(
            api, releases, main_sha, kind=kind, version=version
        )
        if released_tag:
            reason = f"main {main_sha} is already released as {released_tag}"
            log(f"skip: {reason}")
            return ReleaseResult(
                created=False, reason=reason, sha=main_sha, tag=released_tag
            )
        allowed, cadence_reason = cadence_decision(
            releases, now, force_cadence, policy=policy, version=version
        )
        if not allowed:
            log(f"skip: {cadence_reason}")
            return ReleaseResult(
                created=False, reason=cadence_reason, sha=main_sha
            )
        log(cadence_reason)
        return None

    skipped = refresh_state()
    if skipped is not None:
        return skipped

    while True:
        remaining = deadline - clock_fn()
        log(f"waiting for all check runs on {main_sha}")
        try:
            wait_for_checks(
                api,
                main_sha,
                REQUIRED_CHECKS,
                timeout_seconds=max(0, remaining),
                poll_seconds=poll_seconds,
                clock_fn=clock_fn,
                sleep_fn=sleep_fn,
                settle_polls=settle_polls,
                log=log,
                expected_main_sha=main_sha,
                main_sha_getter=api.get_main_sha,
            )
        except MainMovedError as exc:
            if clock_fn() >= deadline:
                raise ReleaseError(f"timed out waiting for checks: {exc}") from exc
            log(f"{exc}; restarting check wait on {exc.current}")
            main_sha = exc.current
            refresh_context(main_sha)
            skipped = refresh_state()
            if skipped is not None:
                return skipped
            continue

        # Refresh release and tag state immediately before creation so a racing tag
        # cannot collide with the selected number.
        skipped = refresh_state()
        if skipped is not None:
            return skipped

        assert policy is not None
        plan = plan_release(kind, releases, tags, version)
        latest = latest_sequence_release(releases, policy.sequence, version)
        previous_tag: str | None = None
        since: datetime | None = None
        if latest is None:
            latest = latest_sequence_release_across_versions(
                releases, policy.sequence
            )
        if latest is not None:
            _, latest_release = latest
            previous_tag = str(latest_release.get("tag_name") or "") or None
            since = release_timestamp(latest_release)
        else:
            previous_tag = latest_tag_for_sequence(tags, policy.sequence, version)

        pulls = collect_merged_prs(api, since, log=log)
        metadata = gather_pr_metadata(api, pulls, repository)
        body = update_changelog.build_release_body(
            metadata, previous_tag, plan.tag, repository, verified_sha=main_sha
        )
        name = plan.name

        # Final verification after the metadata reads: never tag a SHA that is no
        # longer the tip of main; restart the bounded wait on the new tip.
        current_main = api.get_main_sha()
        if current_main != main_sha:
            moved = MainMovedError(
                main_sha, current_main, "before creating the release"
            )
            if clock_fn() >= deadline:
                raise ReleaseError(f"timed out waiting for checks: {moved}") from moved
            log(f"{moved}; restarting check wait on {current_main}")
            main_sha = current_main
            refresh_context(main_sha)
            skipped = refresh_state()
            if skipped is not None:
                return skipped
            continue

        payload = {
            "tag_name": plan.tag,
            "target_commitish": main_sha,
            "name": name,
            "body": body,
            "draft": False,
            "prerelease": plan.prerelease,
            "make_latest": plan.make_latest,
        }
        log(f"creating {plan.tag} ({name}) on {main_sha}")
        try:
            release = api.create_release(payload)
        except GitHubError as exc:
            if exc.status == 422:
                refreshed = api.list_releases()
                raced_tag = already_released(
                    api, refreshed, main_sha, kind=kind, version=version
                )
                if raced_tag:
                    reason = (
                        f"main {main_sha} became released as {raced_tag} "
                        "while creating the release"
                    )
                    log(f"skip: {reason}")
                    return ReleaseResult(
                        created=False,
                        reason=reason,
                        sha=main_sha,
                        tag=raced_tag,
                    )
            raise ReleaseError(
                f"failed to create release {plan.tag}: {exc}"
            ) from exc
        log(f"created {plan.tag}: {release.get('html_url', '')}")
        return ReleaseResult(
            created=True,
            reason="created",
            tag=plan.tag,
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
        help=(
            "maximum total seconds to wait for green checks across main "
            "restarts (default: 5400)"
        ),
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
        help=(
            "consecutive green polls required on a stable main before "
            "releasing (default: 2)"
        ),
    )
    parser.add_argument(
        "--force-cadence",
        action="store_true",
        help=(
            "skip the scheduled window and interval cadence checks; check "
            "gates still apply"
        ),
    )
    parser.add_argument(
        "--policy",
        default="",
        help="path to release policy JSON (default: .github/release-policy.json)",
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
        policy = (
            load_release_policy(args.policy) if args.policy else None
        )
        result = run_release(
            api,
            repository,
            policy=policy,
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
