#!/usr/bin/env python3
"""Deterministic changelog entries from merged pull request metadata.

The tool reads a JSON object describing one merged pull request, derives a
Keep a Changelog style entry from labels, changed files, title, and body, and
updates ``CHANGELOG.md`` idempotently. It also exposes helpers used to build
Canary release notes from the same metadata.

The core helpers perform no network access; callers supply the pull request
metadata. The optional ``--reconcile`` CLI mode queries the GitHub API to
record all merged pull requests missing from the changelog so a cancelled
queued run cannot drop entries.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import urllib.error
import urllib.request
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Callable, Iterable

DEFAULT_CHANGELOG_HEADER = (
    "# Changelog\n"
    "\n"
    "All notable changes to Reflect are recorded here. Dates are UTC.\n"
)

CATEGORY_ORDER = ("Added", "Changed", "Deprecated", "Removed", "Fixed", "Security")

TYPE_LABELS = {
    "feature",
    "bug",
    "performance",
    "refactor",
    "docs",
    "tests",
    "ci",
    "build",
    "security",
    "dependencies",
    "breaking",
    "chore",
    "revert",
    "experiment",
}

CONVENTIONAL_TYPES = {
    "feat": "feature",
    "feature": "feature",
    "fix": "bug",
    "bug": "bug",
    "perf": "performance",
    "performance": "performance",
    "refactor": "refactor",
    "docs": "docs",
    "doc": "docs",
    "test": "tests",
    "tests": "tests",
    "ci": "ci",
    "build": "build",
    "security": "security",
    "deps": "dependencies",
    "dependencies": "dependencies",
    "chore": "chore",
    "revert": "revert",
    "experiment": "experiment",
    "style": "chore",
}

TYPE_PREFIXES = {
    "performance": "Performance",
    "revert": "Revert",
    "dependencies": "Dependencies",
    "build": "Build",
    "ci": "CI",
    "tests": "Tests",
    "refactor": "Refactor",
    "docs": "Docs",
    "chore": "Chore",
}

# Prefix selection order for changes that share the Changed section.
PREFIX_ORDER = (
    "performance",
    "revert",
    "dependencies",
    "build",
    "ci",
    "tests",
    "refactor",
    "docs",
    "chore",
)

GENERIC_TITLES = {
    "update",
    "updates",
    "fix",
    "fixes",
    "change",
    "changes",
    "misc",
    "wip",
    "cleanup",
    "update changelog",
    "docs",
    "doc",
    "ci",
    "build",
    "test",
    "tests",
    "refactor",
}

DOC_FILES = {
    "readme.md",
    "contributing.md",
    "security.md",
    "code_of_conduct.md",
    "notice",
    "license",
    "agents.md",
}

SKIP_LABELS = {
    "skip-changelog",
    "no-changelog",
    "no changelog",
    "changelog: skip",
    "changelog: none",
}

EMOJI = re.compile("[\U0001F000-\U0001FAFF\u2600-\u27BF\uFE0F\u200D]")
CONVENTIONAL = re.compile(
    r"^(?P<kind>[A-Za-z][A-Za-z0-9_-]*)(?:\((?P<scope>[^)]*)\))?(?P<bang>!)?:\s*(?P<rest>.*)$"
)
HTML_COMMENT = re.compile(r"<!--.*?-->", re.DOTALL)
SUMMARY_HEADING = re.compile(r"^##\s+summary\s*$", re.IGNORECASE | re.MULTILINE)
NEXT_SECTION = re.compile(r"^##\s+", re.MULTILINE)
CHECKBOX = re.compile(r"^\s*[-*]\s*\[[ xX]\]")
HEADING = re.compile(r"^\s*#{1,6}\s+")
UNRELEASED_HEADING = re.compile(r"^##\s+(?:\[Unreleased\]|Unreleased)\s*$")
BREAKING_FOOTER = re.compile(r"(?im)^\s*BREAKING[- ]CHANGE:\s*\S")


@dataclass(frozen=True)
class ChangelogEntry:
    number: int
    category: str
    text: str
    types: tuple[str, ...]
    areas: tuple[str, ...]
    line: str


@dataclass(frozen=True)
class EntryResult:
    skipped: bool
    reason: str
    entry: ChangelogEntry | None


@dataclass(frozen=True)
class UpdateResult:
    updated: bool
    reason: str
    entry: ChangelogEntry | None


@dataclass(frozen=True)
class BatchUpdateResult:
    updated: bool
    entries: tuple[ChangelogEntry, ...]
    skipped: tuple[tuple[int, str], ...]
    reason: str


class GitHubClientError(RuntimeError):
    """Raised when the GitHub REST API returns an error."""

    def __init__(self, status: int, message: str) -> None:
        super().__init__(message)
        self.status = status


def sanitize_text(value: Any, limit: int = 0) -> str:
    """Normalize text to one safe, deterministic line of changelog prose."""
    text = "" if value is None else str(value)
    text = EMOJI.sub("", text)
    text = text.replace("\u2014", "-").replace("\u2013", "-").replace("\u2212", "-")
    text = re.sub(r"\s+", " ", text).strip()
    if limit and len(text) > limit:
        if limit <= 3:
            text = text[:limit]
        else:
            cut = text[: limit - 3]
            space = cut.rfind(" ")
            if space > 0:
                cut = cut[:space]
            text = cut.rstrip(" ,;:") + "..."
    return text


def label_names(meta: dict[str, Any]) -> list[str]:
    raw = meta.get("labels") or []
    if isinstance(raw, str):
        raw = [raw]
    names: list[str] = []
    for item in raw:
        if isinstance(item, dict):
            name = item.get("name")
        else:
            name = item
        if isinstance(name, str) and name.strip():
            names.append(name.strip())
    return names


def normalize_path(value: Any) -> str:
    """Normalize a repository path without dropping leading dot directories."""
    text = "" if value is None else str(value).strip()
    while text.startswith("./"):
        text = text[2:]
    return text.lstrip("/")


def changed_files(meta: dict[str, Any]) -> list[str]:
    raw = meta.get("files")
    if raw is None:
        raw = meta.get("changed_files") or []
    if isinstance(raw, str):
        raw = [raw]
    files: list[str] = []
    for item in raw:
        if isinstance(item, dict):
            name = item.get("filename")
        else:
            name = item
        if isinstance(name, str) and name.strip():
            normalized = normalize_path(name)
            if normalized:
                files.append(normalized)
    return files


def author_login(meta: dict[str, Any]) -> str:
    author = meta.get("author")
    if author:
        return str(author)
    user = meta.get("user")
    if isinstance(user, dict):
        return str(user.get("login") or "")
    return ""


def branch_name(meta: dict[str, Any]) -> str:
    branch = meta.get("branch")
    if branch:
        return str(branch)
    head = meta.get("head")
    if isinstance(head, dict):
        return str(head.get("ref") or "")
    return ""


def is_dependabot(meta: dict[str, Any]) -> bool:
    author = author_login(meta).lower()
    branch = branch_name(meta).lower()
    return (
        author in {"dependabot[bot]", "dependabot", "dependabot-preview[bot]"}
        or author.endswith("[bot]") and author.startswith("dependabot")
        or branch.startswith("dependabot/")
    )


def is_changelog_branch(branch: Any) -> bool:
    return str(branch or "").lower().startswith("changelog/")


def is_changelog_only(files: Iterable[str]) -> bool:
    normalized = [normalize_path(path) for path in files]
    normalized = [path for path in normalized if path]
    return bool(normalized) and all(path == "CHANGELOG.md" for path in normalized)


def has_skip_label(labels: Iterable[str]) -> bool:
    return any(label.lower().strip() in SKIP_LABELS for label in labels)


def skip_reason(meta: dict[str, Any]) -> str | None:
    if is_changelog_branch(branch_name(meta)):
        return "changelog pull request"
    if is_changelog_only(changed_files(meta)):
        return "changelog-only change"
    if is_dependabot(meta):
        return "dependabot update"
    if has_skip_label(label_names(meta)):
        return "changelog skip label"
    return None


def body_has_breaking(body: Any) -> bool:
    return bool(BREAKING_FOOTER.search("" if body is None else str(body)))


def extract_body_summary(body: Any) -> str:
    """Read the first substantive text from the PR Summary section."""
    text = "" if body is None else str(body)
    if not text.strip():
        return ""
    text = HTML_COMMENT.sub(" ", text)
    match = SUMMARY_HEADING.search(text)
    if match:
        rest = text[match.end() :]
        next_heading = NEXT_SECTION.search(rest)
        if next_heading:
            rest = rest[: next_heading.start()]
        text = rest
    else:
        # No Summary heading: use paragraphs before the first Markdown heading.
        lines = []
        for line in text.splitlines():
            if line.lstrip().startswith("#") and lines:
                break
            if line.lstrip().startswith("#"):
                continue
            lines.append(line)
        text = "\n".join(lines)

    kept: list[str] = []
    in_fence = False
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence or not stripped:
            continue
        if CHECKBOX.match(stripped) or HEADING.match(stripped):
            continue
        stripped = re.sub(r"^[-*+]\s+", "", stripped)
        kept.append(stripped)
    summary = sanitize_text(" ".join(kept), limit=240)
    return summary


def parse_title(title: Any) -> tuple[str, str, bool, str]:
    text = sanitize_text(title)
    match = CONVENTIONAL.match(text)
    if not match:
        return "", "", False, text
    kind = match.group("kind").lower()
    if kind not in CONVENTIONAL_TYPES:
        return "", "", False, text
    scope = sanitize_text(match.group("scope") or "")
    rest = sanitize_text(match.group("rest") or "")
    return CONVENTIONAL_TYPES[kind], scope, bool(match.group("bang")), rest or text


def type_labels(labels: Iterable[str]) -> tuple[str, ...]:
    found = set()
    for label in labels:
        if label.lower().startswith("type:"):
            name = label.split(":", 1)[1].strip().lower()
            if name in TYPE_LABELS and name != "breaking":
                found.add(name)
            elif name in CONVENTIONAL_TYPES:
                mapped = CONVENTIONAL_TYPES[name]
                if mapped != "breaking":
                    found.add(mapped)
    return tuple(sorted(found))


def breaking_from_labels(labels: Iterable[str]) -> bool:
    for label in labels:
        text = label.lower().strip()
        if text.startswith("type:") and text.split(":", 1)[1].strip() == "breaking":
            return True
    return False


def area_labels(labels: Iterable[str]) -> tuple[str, ...]:
    found = set()
    for label in labels:
        if label.lower().startswith("area:"):
            name = label.split(":", 1)[1].strip().lower()
            if name:
                found.add(name)
    return tuple(sorted(found))


def classify_file_type(path: str) -> str:
    path = normalize_path(path)
    if not path:
        return "chore"
    lower = path.lower()
    suffix = Path(lower).suffix
    if lower == "changelog.md" or lower.startswith("docs/") or lower in DOC_FILES:
        return "docs"
    if suffix == ".md" or lower.startswith("examples/"):
        return "docs"
    if lower.startswith("tests/"):
        return "tests"
    if lower.startswith(".github/workflows/") or lower.startswith("scripts/ci/"):
        return "ci"
    if lower.startswith("benchmarks/"):
        return "performance"
    if lower in {"cmakelists.txt", "cmakepresets.json"} or lower.startswith("cmake/"):
        return "build"
    if lower in {"requirements.txt", ".github/dependabot.yml"}:
        return "dependencies"
    if lower.startswith(".github/"):
        return "ci"
    return "chore"


def infer_type_from_files(files: Iterable[str]) -> str | None:
    counts: dict[str, int] = {}
    for path in files:
        kind = classify_file_type(path)
        counts[kind] = counts.get(kind, 0) + 1
    if not counts:
        return None
    priority = ("dependencies", "ci", "build", "tests", "docs", "performance", "chore")
    best = max(counts.values())
    for kind in priority:
        if counts.get(kind) == best:
            return kind
    return "chore"


def path_areas(path: str) -> set[str]:
    path = normalize_path(path)
    lower = path.lower()
    suffix = Path(lower).suffix
    areas: set[str] = set()
    if not lower:
        return areas
    if lower == "changelog.md" or lower.startswith("docs/") or lower in DOC_FILES:
        areas.add("docs")
    if suffix == ".md" or lower.startswith("examples/"):
        areas.add("docs")
    if lower.startswith("tests/"):
        areas.add("tests")
    if lower.startswith(".github/workflows/"):
        areas.add("ci")
    elif lower.startswith("scripts/ci/"):
        areas.update({"ci", "tooling"})
    elif lower.startswith(".github/"):
        areas.update({"repo", "ci"})
    elif lower.startswith("scripts/"):
        areas.add("tooling")
    if lower.startswith("benchmarks/"):
        areas.add("performance")
    if lower in {"cmakelists.txt", "cmakepresets.json"} or lower.startswith("cmake/"):
        areas.add("build")
    if lower.startswith("src/simd/"):
        areas.add("simd")
    if lower.startswith("src/engine/"):
        if "reflection" in lower:
            areas.add("reflection")
        if "format" in lower:
            areas.update({"reflection", "api"})
        if not areas:
            areas.add("api")
    if lower == "src/reflect.cppm":
        areas.add("api")
    if lower.startswith("src/formats/json/"):
        areas.add("json")
        name = Path(lower).name
        if name in {"scanner.cppm", "lexer.cppm"}:
            areas.add("lexer")
        if name == "parser.cppm":
            areas.add("parser")
        if name == "serializer.cppm":
            areas.add("serializer")
        if name == "reflect.cppm":
            areas.add("reflection")
    if lower.startswith("src/") and not areas:
        areas.add("api")
    return areas


def infer_areas_from_files(files: Iterable[str]) -> tuple[str, ...]:
    areas: set[str] = set()
    for path in files:
        areas.update(path_areas(path))
    return tuple(sorted(areas))


def infer_areas_from_scope(scope: str) -> tuple[str, ...]:
    if not scope:
        return ()
    known = {
        "json",
        "lexer",
        "parser",
        "serializer",
        "diagnostics",
        "reflection",
        "api",
        "performance",
        "simd",
        "unicode",
        "numbers",
        "build",
        "docs",
        "tests",
        "ci",
        "tooling",
        "repo",
    }
    pieces = re.split(r"[,/ ]+", scope.lower())
    return tuple(sorted({piece for piece in pieces if piece in known}))


def infer_type_from_title(kind: str) -> tuple[str, ...]:
    return (kind,) if kind else ()


def pick_category(types: Iterable[str], breaking: bool) -> tuple[str, str | None]:
    type_set = set(types)
    if breaking or "breaking" in type_set:
        return "Changed", "Breaking"
    if "security" in type_set:
        return "Security", None
    if "bug" in type_set:
        return "Fixed", None
    if "feature" in type_set or "experiment" in type_set:
        return "Added", None
    for kind in PREFIX_ORDER:
        if kind in type_set:
            return "Changed", TYPE_PREFIXES[kind]
    return "Changed", None


def repository_name(meta: dict[str, Any], fallback: str | None = None) -> str:
    value: Any = fallback or meta.get("repository")
    if isinstance(value, dict):
        value = value.get("full_name") or ""
    if value:
        return sanitize_text(value)
    for key in ("base", "head"):
        section = meta.get(key)
        if isinstance(section, dict):
            repo = section.get("repo")
            if isinstance(repo, dict) and repo.get("full_name"):
                return sanitize_text(repo["full_name"])
    return ""


def format_entry(
    meta: dict[str, Any],
    category: str,
    text: str,
    types: tuple[str, ...],
    areas: tuple[str, ...],
    prefix: str | None,
    repository: str,
) -> ChangelogEntry:
    number = int(meta.get("number") or 0)
    scope = f"**{', '.join(areas)}:** " if areas else ""
    content = f"{prefix}: {text}" if prefix else text
    if number > 0:
        if repository:
            link = f"[#{number}](https://github.com/{repository}/pull/{number})"
        else:
            link = f"#{number}"
        line = f"- {scope}{content} ({link})."
    else:
        line = f"- {scope}{content}."
    return ChangelogEntry(
        number=number,
        category=category,
        text=text,
        types=types,
        areas=areas,
        line=line,
    )


def build_entry(meta: dict[str, Any], repository: str | None = None) -> EntryResult:
    reason = skip_reason(meta)
    if reason:
        return EntryResult(skipped=True, reason=reason, entry=None)

    labels = label_names(meta)
    files = changed_files(meta)
    title_kind, scope, title_bang, title_text = parse_title(meta.get("title"))
    body_summary = extract_body_summary(meta.get("body"))

    types = list(type_labels(labels))
    breaking = (
        breaking_from_labels(labels)
        or title_bang
        or body_has_breaking(meta.get("body"))
    )
    if not types:
        types = list(infer_type_from_title(title_kind))
    if not types:
        inferred = infer_type_from_files(files)
        if inferred:
            types.append(inferred)
    if breaking and "breaking" not in types:
        types.append("breaking")
    if not types:
        types.append("chore")

    areas = list(area_labels(labels))
    if not areas:
        areas = list(infer_areas_from_files(files))
    if not areas:
        areas = list(infer_areas_from_scope(scope))
    areas_tuple = tuple(sorted(set(areas)))
    types_tuple = tuple(sorted(set(types)))

    if not title_text and not body_summary:
        return EntryResult(skipped=True, reason="no title or summary", entry=None)
    generic = title_text.lower() in GENERIC_TITLES or len(title_text) < 4
    if generic:
        if not body_summary:
            return EntryResult(
                skipped=True, reason="generic title without summary", entry=None
            )
        text = body_summary
    elif title_text:
        text = title_text
    else:
        text = body_summary

    text = sanitize_text(text, limit=240)
    if not text.endswith("..."):
        text = text.rstrip(".")
    if not text:
        return EntryResult(skipped=True, reason="no title or summary", entry=None)
    text = text[0].upper() + text[1:]

    category, prefix = pick_category(types_tuple, breaking)
    repo = repository_name(meta, repository)
    entry = format_entry(
        meta, category, text, types_tuple, areas_tuple, prefix, repo
    )
    return EntryResult(skipped=False, reason="", entry=entry)


def pr_reference_pattern(number: int) -> re.Pattern[str]:
    return re.compile(
        rf"(?:\(#{number}\)|\[#{number}\]\([^)]*/pull/{number}\))"
    )


def changelog_contains_pr(text: str, number: int) -> bool:
    if number <= 0:
        return False
    return bool(pr_reference_pattern(number).search(text))


def recorded_pr_numbers(text: str) -> set[int]:
    numbers: set[int] = set()
    pattern = re.compile(r"\[#(\d+)\]\([^)]*/pull/(\d+)\)|\(#(\d+)\)")
    for match in pattern.finditer(text):
        if match.group(1) is not None:
            if match.group(1) == match.group(2):
                numbers.add(int(match.group(1)))
        elif match.group(3) is not None:
            numbers.add(int(match.group(3)))
    return numbers


def parse_merged_timestamp(value: Any) -> datetime | None:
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


def _insert_into_unreleased(lines: list[str], category: str, entry_line: str) -> list[str]:
    start = None
    for index, line in enumerate(lines):
        if UNRELEASED_HEADING.match(line):
            start = index
            break

    if start is None:
        insert_at = len(lines)
        for index, line in enumerate(lines):
            if line.startswith("## "):
                insert_at = index
                break
        block = [
            "## Unreleased",
            "",
            f"### {category}",
            "",
            entry_line,
        ]
        if insert_at < len(lines):
            block.append("")
        if insert_at > 0 and lines[insert_at - 1].strip():
            block.insert(0, "")
        result = lines[:insert_at] + block + lines[insert_at:]
        return result

    section_end = len(lines)
    for index in range(start + 1, len(lines)):
        if lines[index].startswith("## "):
            section_end = index
            break

    sub_start = None
    for index in range(start + 1, section_end):
        if re.match(rf"^###\s+{re.escape(category)}\s*$", lines[index]):
            sub_start = index
            break

    if sub_start is not None:
        sub_end = section_end
        for index in range(sub_start + 1, section_end):
            if lines[index].startswith("### "):
                sub_end = index
                break
        has_content = any(
            lines[index].strip() for index in range(sub_start + 1, sub_end)
        )
        if not has_content:
            block = ["", entry_line, ""]
            return lines[: sub_start + 1] + block + lines[sub_end:]
        insert_at = sub_end
        while insert_at > sub_start + 1 and not lines[insert_at - 1].strip():
            insert_at -= 1
        result = lines[:insert_at] + [entry_line] + lines[insert_at:]
        return result

    # Add the subsection in Keep a Changelog category order.
    category_index = CATEGORY_ORDER.index(category)
    existing_subsections = []
    for index in range(start + 1, section_end):
        match = re.match(r"^###\s+(\S.*?)\s*$", lines[index])
        if match:
            name = match.group(1)
            order = (
                CATEGORY_ORDER.index(name)
                if name in CATEGORY_ORDER
                else len(CATEGORY_ORDER)
            )
            existing_subsections.append((order, index))

    insert_at = section_end
    for order, index in existing_subsections:
        if order > category_index:
            insert_at = index
            break

    block = [f"### {category}", "", entry_line]
    if insert_at < len(lines):
        block.append("")
    if insert_at > 0 and lines[insert_at - 1].strip():
        block.insert(0, "")
    result = lines[:insert_at] + block + lines[insert_at:]
    return result


def insert_entry(changelog_text: str, entry: ChangelogEntry) -> str:
    lines = changelog_text.splitlines()
    updated = _insert_into_unreleased(lines, entry.category, entry.line)
    while updated and not updated[-1].strip():
        updated.pop()
    return "\n".join(updated) + "\n"


def update_changelog(
    changelog_path: Path,
    meta: dict[str, Any],
    repository: str | None = None,
    dry_run: bool = False,
) -> UpdateResult:
    result = build_entry(meta, repository=repository or meta.get("repository"))
    if result.skipped or result.entry is None:
        return UpdateResult(updated=False, reason=result.reason, entry=None)
    if changelog_path.exists():
        existing = changelog_path.read_text(encoding="utf-8")
    else:
        existing = DEFAULT_CHANGELOG_HEADER
    if not existing.strip():
        existing = DEFAULT_CHANGELOG_HEADER
    entry = result.entry
    already_recorded = (
        changelog_contains_pr(existing, entry.number)
        if entry.number > 0
        else entry.line in existing.splitlines()
    )
    if already_recorded:
        return UpdateResult(updated=False, reason="already recorded", entry=entry)
    updated_text = insert_entry(existing, entry)
    if not dry_run:
        changelog_path.write_text(updated_text, encoding="utf-8")
    return UpdateResult(updated=True, reason="recorded", entry=entry)


def update_changelog_batch(
    changelog_path: Path,
    prs: Iterable[dict[str, Any]],
    repository: str | None = None,
    dry_run: bool = False,
) -> BatchUpdateResult:
    if changelog_path.exists():
        existing = changelog_path.read_text(encoding="utf-8")
    else:
        existing = DEFAULT_CHANGELOG_HEADER
    if not existing.strip():
        existing = DEFAULT_CHANGELOG_HEADER
    entries, skipped = collect_entries(prs, repository=repository)
    skipped_list = list(skipped)
    recorded = recorded_pr_numbers(existing)
    added: list[ChangelogEntry] = []
    for entry in entries:
        if entry.number > 0:
            if entry.number in recorded:
                skipped_list.append((entry.number, "already recorded"))
                continue
        elif entry.line in existing.splitlines():
            skipped_list.append((entry.number, "already recorded"))
            continue
        existing = insert_entry(existing, entry)
        if entry.number > 0:
            recorded.add(entry.number)
        added.append(entry)
    if not added:
        return BatchUpdateResult(
            updated=False,
            entries=(),
            skipped=tuple(skipped_list),
            reason="no new entries",
        )
    if not dry_run:
        changelog_path.write_text(existing, encoding="utf-8")
    return BatchUpdateResult(
        updated=True,
        entries=tuple(added),
        skipped=tuple(skipped_list),
        reason="recorded",
    )


def raw_pr_metadata(
    pr: dict[str, Any],
    repository: str | None,
    files: list[Any] | None = None,
) -> dict[str, Any]:
    meta = dict(pr)
    meta["files"] = list(files) if files is not None else []
    if repository:
        meta["repository"] = repository
    return meta


def reconcile_merged_prs(
    changelog_path: Path,
    pulls: Iterable[dict[str, Any]],
    *,
    repository: str | None = None,
    since: datetime | None = None,
    fetch_files: Callable[[int], list[str]] | None = None,
    extra_prs: Iterable[dict[str, Any]] = (),
    dry_run: bool = False,
) -> BatchUpdateResult:
    if changelog_path.exists():
        existing = changelog_path.read_text(encoding="utf-8")
    else:
        existing = DEFAULT_CHANGELOG_HEADER
    if not existing.strip():
        existing = DEFAULT_CHANGELOG_HEADER
    recorded = recorded_pr_numbers(existing)

    merged_entries: list[tuple[int, datetime, dict[str, Any]]] = []
    for pr in pulls:
        if not isinstance(pr, dict):
            continue
        base = (pr.get("base") or {}).get("ref")
        if base not in (None, "main"):
            continue
        number = int(pr.get("number") or 0)
        if number <= 0:
            continue
        merged_at = parse_merged_timestamp(pr.get("merged_at"))
        if merged_at is None:
            continue
        merged_entries.append((number, merged_at, pr))

    cutoff = since
    if cutoff is None:
        recorded_times = [
            merged_at
            for number, merged_at, _pr in merged_entries
            if number in recorded
        ]
        if recorded_times:
            cutoff = min(recorded_times)
        elif merged_entries:
            cutoff = min(merged_at for _number, merged_at, _pr in merged_entries)

    extra_list: list[dict[str, Any]] = []
    for meta in extra_prs:
        if not isinstance(meta, dict):
            continue
        copy = dict(meta)
        if repository:
            copy.setdefault("repository", repository)
        if "files" not in copy:
            copy["files"] = []
        extra_list.append(copy)
    extra_numbers = {
        int(meta.get("number") or 0)
        for meta in extra_list
        if int(meta.get("number") or 0) > 0
    }

    metadata: list[dict[str, Any]] = []
    seen: set[int] = set()
    if cutoff is not None:
        for number, merged_at, pr in sorted(
            merged_entries, key=lambda item: (item[1], item[0])
        ):
            if number in recorded or number in extra_numbers or number in seen:
                continue
            if merged_at < cutoff:
                continue
            raw_files = pr.get("files")
            if isinstance(raw_files, list):
                files = list(raw_files)
            else:
                partial = raw_pr_metadata(pr, repository)
                if fetch_files is not None and skip_reason(partial) is None:
                    files = list(fetch_files(number))
                else:
                    files = []
            metadata.append(raw_pr_metadata(pr, repository, files))
            seen.add(number)
    metadata.extend(extra_list)
    return update_changelog_batch(
        changelog_path, metadata, repository=repository, dry_run=dry_run
    )


def collect_entries(
    prs: Iterable[dict[str, Any]], repository: str | None = None
) -> tuple[list[ChangelogEntry], list[tuple[int, str]]]:
    ordered = sorted(
        prs,
        key=lambda meta: (
            str(meta.get("merged_at") or ""),
            int(meta.get("number") or 0),
        ),
    )
    entries: list[ChangelogEntry] = []
    skipped: list[tuple[int, str]] = []
    seen: set[int] = set()
    for meta in ordered:
        number = int(meta.get("number") or 0)
        if number and number in seen:
            continue
        if number:
            seen.add(number)
        result = build_entry(meta, repository=repository or meta.get("repository"))
        if result.skipped or result.entry is None:
            skipped.append((number, result.reason))
            continue
        entries.append(result.entry)
    return entries, skipped


def render_sections(entries: Iterable[ChangelogEntry]) -> str:
    grouped: dict[str, list[str]] = {category: [] for category in CATEGORY_ORDER}
    for entry in entries:
        grouped.setdefault(entry.category, []).append(entry.line)
    blocks: list[str] = []
    for category in CATEGORY_ORDER:
        lines = grouped.get(category) or []
        if not lines:
            continue
        blocks.append(f"### {category}\n\n" + "\n".join(lines))
    return "\n\n".join(blocks)


def build_release_body(
    prs: Iterable[dict[str, Any]],
    previous_tag: str | None,
    next_tag: str,
    repository: str,
    verified_sha: str | None = None,
) -> str:
    entries, _ = collect_entries(prs, repository=repository)
    repo = sanitize_text(repository)
    warning = (
        "> **Canary prerelease.** Reflect is experimental and APIs may change. "
        "This build is cut from verified `main`"
    )
    if verified_sha:
        warning += f" at `{sanitize_text(verified_sha)}`"
    warning += " and is intended for testing only."
    if previous_tag:
        prev = sanitize_text(previous_tag)
        nxt = sanitize_text(next_tag)
        compare_url = f"https://github.com/{repo}/compare/{prev}...{nxt}"
        compare_line = (
            f"Changes since `{prev}`: "
            f"[`{prev}...{nxt}`]({compare_url})"
        )
    else:
        nxt = sanitize_text(next_tag)
        compare_line = (
            f"Changes: [`{nxt}`](https://github.com/{repo}/releases/tag/{nxt})"
        )
    sections = render_sections(entries)
    if not sections:
        sections = "No user-visible changes are recorded in this release."
    return f"{warning}\n\n{compare_line}\n\n{sections}\n"


class GitHubClient:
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

    def request(self, method: str, path: str) -> Any:
        url = f"{self.base_url}{path}"
        headers = {
            "Accept": "application/vnd.github+json",
            "Authorization": f"Bearer {self.token}",
            "User-Agent": "reflect-changelog",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        request = urllib.request.Request(url, method=method, headers=headers)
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
            raise GitHubClientError(
                exc.code,
                f"{method} {path} failed with HTTP {exc.code}: {message}",
            ) from exc
        except urllib.error.URLError as exc:
            raise GitHubClientError(
                0, f"{method} {path} failed: {exc.reason}"
            ) from exc
        if not raw:
            return {}
        try:
            return json.loads(raw)
        except json.JSONDecodeError as exc:
            raise GitHubClientError(
                0, f"{method} {path} returned invalid JSON"
            ) from exc

    def paginate(self, path: str, per_page: int = 100) -> list[Any]:
        separator = "&" if "?" in path else "?"
        results: list[Any] = []
        page = 1
        while page <= 100:
            data = self.request(
                "GET",
                f"{path}{separator}per_page={per_page}&page={page}",
            )
            items = data if isinstance(data, list) else []
            results.extend(items)
            if len(items) < per_page:
                break
            page += 1
        return results

    def list_closed_pulls(self) -> list[dict[str, Any]]:
        items = self.paginate(
            f"/repos/{self.repository}/pulls?state=closed&base=main"
            "&sort=updated&direction=desc"
        )
        return [item for item in items if isinstance(item, dict)]

    def list_pull_files(self, number: int) -> list[str]:
        items = self.paginate(f"/repos/{self.repository}/pulls/{number}/files")
        files: list[str] = []
        for item in items:
            if isinstance(item, dict) and item.get("filename"):
                files.append(str(item["filename"]))
            elif isinstance(item, str) and item:
                files.append(item)
        return files


def load_metadata(path: str) -> dict[str, Any]:
    if path == "-":
        data = json.load(sys.stdin)
    else:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError("PR metadata must be a JSON object")
    return data


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, help="PR metadata JSON file, or - for stdin")
    parser.add_argument(
        "--changelog",
        default="CHANGELOG.md",
        help="Path to CHANGELOG.md (default: CHANGELOG.md)",
    )
    parser.add_argument(
        "--repository",
        default="",
        help="owner/repo used for pull request links; defaults to metadata repository",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Compute the entry without writing the changelog",
    )
    parser.add_argument(
        "--reconcile",
        action="store_true",
        help=(
            "also record merged pull requests missing from the changelog "
            "through the GitHub API"
        ),
    )
    parser.add_argument(
        "--since",
        default="",
        help="optional ISO timestamp lower bound for --reconcile",
    )
    args = parser.parse_args(argv)
    try:
        meta = load_metadata(args.input)
        if args.reconcile:
            token = str(
                os.environ.get("GITHUB_TOKEN")
                or os.environ.get("GH_TOKEN")
                or ""
            )
            if not token:
                raise ValueError(
                    "GITHUB_TOKEN or GH_TOKEN is required for --reconcile"
                )
            repository = args.repository or repository_name(meta, None)
            if not repository:
                raise ValueError(
                    "--repository or metadata repository is required for --reconcile"
                )
            since = None
            if args.since:
                since = parse_merged_timestamp(args.since)
                if since is None:
                    raise ValueError(
                        f"invalid --since timestamp: {args.since}"
                    )
            client = GitHubClient(repository, token)
            pulls = client.list_closed_pulls()
            result = reconcile_merged_prs(
                Path(args.changelog),
                pulls,
                repository=repository,
                since=since,
                fetch_files=client.list_pull_files,
                extra_prs=[meta],
                dry_run=args.dry_run,
            )
            if not result.updated:
                print(f"unchanged: {result.reason}")
                return 0
            numbers = ", ".join(f"#{entry.number}" for entry in result.entries)
            action = "would update" if args.dry_run else "updated"
            print(f"{action} pull requests: {numbers}")
            return 0
        result = update_changelog(
            Path(args.changelog),
            meta,
            repository=args.repository or None,
            dry_run=args.dry_run,
        )
    except (
        OSError,
        ValueError,
        json.JSONDecodeError,
        GitHubClientError,
    ) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    number = int(meta.get("number") or 0)
    if result.entry is None:
        print(f"skipped PR #{number}: {result.reason}")
        return 0
    if not result.updated:
        print(f"unchanged PR #{number}: {result.reason}")
        return 0
    action = "would update" if args.dry_run else "updated"
    print(f"{action} PR #{number} [{result.entry.category}]: {result.entry.line}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
