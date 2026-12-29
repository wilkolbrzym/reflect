#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/update_changelog.py."""

from __future__ import annotations

import importlib.util
import io
import json
import sys
import tempfile
from contextlib import redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = Path(__file__).resolve().parent / "update_changelog.py"

spec = importlib.util.spec_from_file_location("update_changelog", SCRIPT)
assert spec is not None and spec.loader is not None
update_changelog = importlib.util.module_from_spec(spec)
sys.modules["update_changelog"] = update_changelog
spec.loader.exec_module(update_changelog)

REPO = "wilkolbrzym/reflect"
SEED = (
    "# Changelog\n"
    "\n"
    "All notable changes to Reflect are recorded here. Dates are UTC.\n"
    "\n"
    "## 2026-12-23 - Existing release\n"
    "\n"
    "### Added\n"
    "\n"
    "- Existing feature (#10).\n"
)


def base_meta(**overrides):
    meta = {
        "number": 71,
        "title": "feat(json): add string escape decoder",
        "body": "## Summary\n\nAdds a decoder for JSON string escapes.\n\n## Scope\n\n- [ ] CI\n",
        "labels": ["type: feature", "area: json"],
        "files": ["src/formats/json/parser.cppm", "src/formats/json/scanner.cppm"],
        "merged_at": "2026-12-24T01:02:03Z",
        "merge_commit_sha": "abc1234",
        "author": "wilkolbrzym",
        "branch": "feat/string-escapes",
        "repository": REPO,
    }
    meta.update(overrides)
    return meta


def raw_pull(
    number,
    title,
    labels,
    merged_at,
    *,
    branch="feat/raw-test",
    author="wilkolbrzym",
):
    pull = {
        "number": number,
        "title": title,
        "body": f"## Summary\n\n{title}.\n",
        "labels": [{"name": label} for label in labels],
        "merged_at": merged_at,
        "updated_at": merged_at,
        "merge_commit_sha": f"{number:040x}",
        "user": {"login": author},
        "head": {"ref": branch},
        "base": {"ref": "main"},
        "html_url": f"https://github.com/{REPO}/pull/{number}",
    }
    return pull


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)

        def fresh(name: str, seed: str = SEED) -> Path:
            path = tmp_path / name
            path.write_text(seed, encoding="utf-8")
            return path

        # Normal pull request.
        path = fresh("normal.md")
        result = update_changelog.update_changelog(path, base_meta(), repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.updated and result.entry is not None, "normal PR must update")
        check(result.entry.category == "Added", "feature must map to Added")
        check(
            "- **json:** Add string escape decoder "
            "([#71](https://github.com/wilkolbrzym/reflect/pull/71))." in text,
            "normal entry format",
        )
        check(text.index("## Unreleased") < text.index("## 2026-12-23"), "Unreleased before history")
        check("- Existing feature (#10)." in text, "existing history preserved")
        check("\n\n\n" not in text, "single blank line between blocks")

        # Idempotency.
        second = update_changelog.update_changelog(path, base_meta(), repository=REPO)
        once = text
        twice = path.read_text(encoding="utf-8")
        check(not second.updated, "second run must not update")
        check(second.reason == "already recorded", "second run reason")
        check(once == twice, "second run must not modify file")

        # Idempotency without a pull request number still matches the exact line.
        path = fresh("numberless.md")
        numberless = base_meta(number=0)
        first = update_changelog.update_changelog(path, numberless, repository=REPO)
        second = update_changelog.update_changelog(path, numberless, repository=REPO)
        check(first.updated, "numberless first run updates")
        check(not second.updated and second.reason == "already recorded", "numberless idempotency")

        # Dry run computes the entry without writing.
        path = fresh("dry.md")
        before = path.read_text(encoding="utf-8")
        result = update_changelog.update_changelog(
            path, base_meta(number=95), repository=REPO, dry_run=True
        )
        check(result.updated and result.entry is not None, "dry run reports would update")
        check(path.read_text(encoding="utf-8") == before, "dry run leaves file unchanged")

        # Breaking change with feature label.
        path = fresh("breaking.md")
        breaking = base_meta(
            number=72,
            title="feat(api): remove legacy parser entrypoint",
            labels=["type: feature", "type: breaking", "area: api"],
            files=["src/reflect.cppm"],
        )
        result = update_changelog.update_changelog(path, breaking, repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.entry is not None and result.entry.category == "Changed", "breaking category")
        check("### Changed" in text, "breaking subsection")
        check(
            "- **api:** Breaking: Remove legacy parser entrypoint "
            "([#72](https://github.com/wilkolbrzym/reflect/pull/72))." in text,
            "breaking entry text",
        )

        # Bug, performance, and docs labels.
        path = fresh("typed.md")
        for number, title, labels, category, needle in (
            (
                73,
                "fix(parser): reject unpaired surrogates",
                ["type: bug", "area: parser"],
                "Fixed",
                "- **parser:** Reject unpaired surrogates "
                "([#73](https://github.com/wilkolbrzym/reflect/pull/73)).",
            ),
            (
                74,
                "perf(json): speed up scalar parsing",
                ["type: performance", "area: json", "area: performance"],
                "Changed",
                "- **json, performance:** Performance: Speed up scalar parsing "
                "([#74](https://github.com/wilkolbrzym/reflect/pull/74)).",
            ),
            (
                75,
                "docs: explain engine boundary",
                ["type: docs", "area: docs"],
                "Changed",
                "- **docs:** Docs: Explain engine boundary "
                "([#75](https://github.com/wilkolbrzym/reflect/pull/75)).",
            ),
        ):
            meta = base_meta(
                number=number,
                title=title,
                labels=labels,
                files=["src/formats/json/parser.cppm"],
            )
            result = update_changelog.update_changelog(path, meta, repository=REPO)
            text = path.read_text(encoding="utf-8")
            check(result.entry is not None and result.entry.category == category, f"PR {number} category")
            check(f"### {category}" in text, f"PR {number} section")
            check(needle in text, f"PR {number} entry text")

        # Fallback inference from changed files when labels are absent.
        path = fresh("fallback.md")
        docs_meta = base_meta(
            number=76,
            title="Improve usage notes",
            body="",
            labels=[],
            files=["docs/usage.md"],
            branch="docs/usage",
        )
        result = update_changelog.update_changelog(path, docs_meta, repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.entry is not None and result.entry.category == "Changed", "docs fallback category")
        check(
            "- **docs:** Docs: Improve usage notes "
            "([#76](https://github.com/wilkolbrzym/reflect/pull/76))." in text,
            "docs fallback entry",
        )

        ci_meta = base_meta(
            number=77,
            title="Refresh workflow",
            body="",
            labels=[],
            files=[".github/workflows/ci.yml", "scripts/ci/select_tests.py"],
            branch="ci/refresh",
        )
        result = update_changelog.update_changelog(path, ci_meta, repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.entry is not None and result.entry.category == "Changed", "ci fallback category")
        check(
            "- **ci, tooling:** CI: Refresh workflow "
            "([#77](https://github.com/wilkolbrzym/reflect/pull/77))." in text,
            "ci fallback entry",
        )

        parser_meta = base_meta(
            number=78,
            title="Tighten parser checks",
            body="",
            labels=[],
            files=["src/formats/json/parser.cppm"],
            branch="parser/checks",
        )
        result = update_changelog.update_changelog(path, parser_meta, repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.entry is not None, "source fallback must produce an entry")
        check(result.entry.category == "Changed", "source fallback category")
        check(
            "- **json, parser:** Chore: Tighten parser checks "
            "([#78](https://github.com/wilkolbrzym/reflect/pull/78))." in text,
            "source fallback entry",
        )

        # Empty body uses the title; empty title uses the body summary.
        path = fresh("empty.md")
        empty_body = base_meta(
            number=79,
            title="fix(json): handle empty arrays",
            body="",
            labels=["type: bug", "area: json"],
        )
        result = update_changelog.update_changelog(path, empty_body, repository=REPO)
        check(result.updated and result.entry is not None, "empty body still records")
        check("Handle empty arrays" in result.entry.line, "empty body entry text")

        empty_title = base_meta(
            number=80,
            title="",
            body="## Summary\n\nAdd fast path for ASCII strings.\n",
            labels=["type: feature", "area: json"],
        )
        result = update_changelog.update_changelog(path, empty_title, repository=REPO)
        check(result.updated and result.entry is not None, "empty title uses summary")
        check("Add fast path for ASCII strings" in result.entry.line, "body summary entry")

        nothing = update_changelog.update_changelog(
            path,
            base_meta(number=81, title="", body="", labels=["type: feature"]),
            repository=REPO,
        )
        check(not nothing.updated and nothing.reason == "no title or summary", "empty metadata skipped")

        # Generic noise titles without a summary are skipped.
        path = fresh("noise.md")
        before = path.read_text(encoding="utf-8")
        noise = update_changelog.update_changelog(
            path,
            base_meta(number=96, title="Update", body="", labels=["type: chore", "area: repo"]),
            repository=REPO,
        )
        check(
            not noise.updated and noise.reason == "generic title without summary",
            "generic title noise skipped",
        )
        check(path.read_text(encoding="utf-8") == before, "noise leaves changelog")

        # Explicit skip labels omit a pull request.
        skip_labeled = update_changelog.update_changelog(
            path,
            base_meta(
                number=97,
                title="feat(api): internal experiment",
                labels=["type: feature", "area: api", "skip-changelog"],
            ),
            repository=REPO,
        )
        check(
            not skip_labeled.updated and skip_labeled.reason == "changelog skip label",
            "skip label skips pull request",
        )
        catalog_names = {
            entry["name"]
            for entry in json.loads(
                (ROOT / ".github" / "labels.json").read_text(encoding="utf-8")
            )
        }
        check(
            "skip-changelog" in catalog_names,
            "skip-changelog label must exist in the catalog",
        )
        check(
            "skip-changelog" in update_changelog.SKIP_LABELS,
            "skip-changelog must remain a changelog skip label",
        )

        # Body text without a Summary heading uses the leading paragraphs.
        path = fresh("no-summary-heading.md")
        plain_body = base_meta(
            number=98,
            title="Update",
            body=(
                "Adds a focused parser fix.\n\n"
                "## Scope\n\n"
                "- [ ] CI\n"
            ),
            labels=["type: feature", "area: parser"],
        )
        result = update_changelog.update_changelog(path, plain_body, repository=REPO)
        check(result.entry is not None, "body without heading creates entry")
        check(
            result.entry is not None
            and "Adds a focused parser fix" in result.entry.line
            and "CI" not in result.entry.line,
            "body without heading uses leading paragraph",
        )

        # Untagged doc files are recognized case-insensitively.
        check(update_changelog.classify_file_type("LICENSE") == "docs", "LICENSE classified as docs")
        check(update_changelog.path_areas("LICENSE") == {"docs"}, "LICENSE area is docs")
        check(update_changelog.path_areas("NOTICE") == {"docs"}, "NOTICE area is docs")

        # Common type label aliases map to the catalog types.
        check(
            update_changelog.type_labels(["type: feat", "type: fix", "type: deps"])
            == ("bug", "dependencies", "feature"),
            "type label aliases normalize",
        )
        check(
            update_changelog.breaking_from_labels(["type:breaking"]),
            "breaking label tolerates missing space",
        )

        # Text sanitization.
        path = fresh("sanitize.md")
        odd = base_meta(
            number=82,
            title="fix(json): handle \u2014 edge \U0001f600 value",
            labels=["type: bug", "area: json"],
        )
        result = update_changelog.update_changelog(path, odd, repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.entry is not None, "odd title entry")
        check("\u2014" not in text and "\U0001f600" not in text, "em dash and emoji removed")
        check("Handle - edge value" in text, "dash normalized")

        long_title = "fix(json): " + "long descriptive token " * 20
        path = fresh("truncate.md")
        result = update_changelog.update_changelog(
            path,
            base_meta(number=87, title=long_title, labels=["type: bug", "area: json"]),
            repository=REPO,
        )
        check(result.entry is not None, "long title entry")
        if result.entry is not None:
            check(len(result.entry.text) <= 240, "entry text is limited to 240 characters")
            check(result.entry.text.endswith("..."), "truncated entry keeps ellipsis")

        # HTML comments and checklists are ignored in body summaries.
        path = fresh("body.md")
        body_meta = base_meta(
            number=88,
            title="Update",
            body=(
                "<!-- internal note -->\n"
                "## Summary\n\n"
                "Record the deterministic summary line.\n\n"
                "## Scope\n\n"
                "- [ ] CI\n"
            ),
            labels=["type: feature", "area: json"],
        )
        result = update_changelog.update_changelog(path, body_meta, repository=REPO)
        check(result.updated and result.entry is not None, "summary body entry")
        check(
            "Record the deterministic summary line" in result.entry.line,
            "body summary used for generic title",
        )
        check("internal note" not in result.entry.line, "HTML comment omitted")

        # Conventional breaking marker and footer are honored.
        path = fresh("bang.md")
        bang = base_meta(
            number=89,
            title="feat(api)!: replace engine hooks",
            labels=["type: feature", "area: api"],
            files=["src/reflect.cppm"],
        )
        result = update_changelog.update_changelog(path, bang, repository=REPO)
        check(result.entry is not None and result.entry.category == "Changed", "bang breaking category")
        check(
            result.entry is not None
            and "Breaking: Replace engine hooks" in result.entry.line,
            "bang breaking text",
        )
        footer = base_meta(
            number=90,
            title="feat(api): rename configuration entrypoints",
            body=(
                "## Summary\n\nRename configuration entrypoints.\n\n"
                "BREAKING CHANGE: old names are removed.\n"
            ),
            labels=["type: feature", "area: api"],
            files=["src/reflect.cppm"],
        )
        result = update_changelog.update_changelog(path, footer, repository=REPO)
        check(result.entry is not None and result.entry.category == "Changed", "footer breaking category")
        check(
            result.entry is not None
            and "Breaking: Rename configuration entrypoints" in result.entry.line,
            "footer breaking text",
        )

        # Dependabot update.
        path = fresh("dependabot.md")
        before = path.read_text(encoding="utf-8")
        dependabot = base_meta(
            number=83,
            title="Bump actions/checkout from 6 to 7",
            body="Bumps actions/checkout.",
            labels=["type: dependencies", "area: ci"],
            files=[".github/workflows/ci.yml"],
            author="dependabot[bot]",
            branch="dependabot/github_actions/actions/checkout-7",
        )
        result = update_changelog.update_changelog(path, dependabot, repository=REPO)
        check(not result.updated and result.reason == "dependabot update", "dependabot skipped")
        check(path.read_text(encoding="utf-8") == before, "dependabot leaves changelog")

        # Raw GitHub pull request metadata shapes are supported.
        raw_dependabot = {
            "number": 91,
            "title": "Bump actions/cache from 5 to 6",
            "labels": [{"name": "type: dependencies"}, {"name": "area: ci"}],
            "files": [{"filename": ".github/workflows/ci.yml"}],
            "user": {"login": "dependabot[bot]"},
            "head": {"ref": "dependabot/github_actions/actions/cache-6"},
        }
        result = update_changelog.update_changelog(
            path, raw_dependabot, repository=REPO
        )
        check(not result.updated and result.reason == "dependabot update", "raw dependabot skipped")
        raw_changelog_pr = {
            "number": 92,
            "title": "docs(changelog): update CHANGELOG.md",
            "labels": [{"name": "type: docs"}, {"name": "area: docs"}],
            "files": [{"filename": "CHANGELOG.md"}],
            "user": {"login": "wilkolbrzym"},
            "head": {"ref": "changelog/pending"},
            "repository": {"full_name": REPO},
        }
        result = update_changelog.update_changelog(
            path, raw_changelog_pr, repository=REPO
        )
        check(
            not result.updated and result.reason == "changelog pull request",
            "raw changelog branch skipped",
        )

        # Leading dot directories must be preserved during inference.
        path = fresh("workflow.md")
        workflow_only = base_meta(
            number=93,
            title="Refresh repository automation",
            body="",
            labels=[],
            files=[".github/workflows/ci.yml"],
            branch="ci/refresh",
        )
        result = update_changelog.update_changelog(path, workflow_only, repository=REPO)
        check(result.entry is not None, "workflow-only entry")
        check(
            result.entry is not None
            and result.entry.line
            == f"- **ci:** CI: Refresh repository automation ([#93](https://github.com/{REPO}/pull/93)).",
            "workflow-only type and area inference",
        )
        check(
            update_changelog.path_areas(".github/workflows/ci.yml") == {"ci"},
            "workflow path area",
        )
        check(
            update_changelog.path_areas(".github/dependabot.yml") == {"ci", "repo"},
            "dependabot path areas",
        )

        # Changelog pull request loop guards.
        path = fresh("loop.md")
        before = path.read_text(encoding="utf-8")
        branch_guard = base_meta(
            number=84,
            title="docs(changelog): update CHANGELOG.md",
            labels=["type: docs", "area: docs"],
            files=["CHANGELOG.md"],
            branch="changelog/pending",
        )
        result = update_changelog.update_changelog(path, branch_guard, repository=REPO)
        check(not result.updated and result.reason == "changelog pull request", "branch loop guard")
        files_guard = base_meta(
            number=85,
            title="docs(changelog): update CHANGELOG.md",
            labels=["type: docs", "area: docs"],
            files=["CHANGELOG.md"],
            branch="docs/changelog-update",
        )
        result = update_changelog.update_changelog(path, files_guard, repository=REPO)
        check(not result.updated and result.reason == "changelog-only change", "files loop guard")
        check(path.read_text(encoding="utf-8") == before, "loop guards leave changelog")

        # Existing Unreleased section is reused and subsection ordering is stable.
        unreleased_seed = (
            "# Changelog\n"
            "\n"
            "Intro.\n"
            "\n"
            "## Unreleased\n"
            "\n"
            "### Added\n"
            "\n"
            "- Existing entry (#1).\n"
            "\n"
            "## 2026-12-20 - Older\n"
            "\n"
            "### Fixed\n"
            "\n"
            "- Older fix (#2).\n"
        )
        path = fresh("unreleased.md", seed=unreleased_seed)
        result = update_changelog.update_changelog(path, base_meta(), repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(text.count("## Unreleased") == 1, "single Unreleased section")
        check("- Existing entry (#1)." in text, "existing Unreleased entry kept")
        check(
            text.index("- Existing entry (#1).")
            < text.index("- **json:** Add string escape decoder")
            < text.index("## 2026-12-20"),
            "Unreleased append position",
        )
        result = update_changelog.update_changelog(
            path,
            base_meta(
                number=86,
                title="fix(json): escape backslashes",
                labels=["type: bug", "area: json"],
                files=["src/formats/json/serializer.cppm"],
            ),
            repository=REPO,
        )
        text = path.read_text(encoding="utf-8")
        check(text.index("### Added") < text.index("### Fixed") < text.index("## 2026-12-20"), "subsection order")

        # Duplicate detection against existing released history.
        path = fresh("duplicate.md")
        before = path.read_text(encoding="utf-8")
        result = update_changelog.update_changelog(
            path,
            base_meta(number=10, title="feat(json): duplicate old entry"),
            repository=REPO,
        )
        check(not result.updated and result.reason == "already recorded", "existing PR number skipped")
        check(path.read_text(encoding="utf-8") == before, "duplicate leaves file unchanged")

        # Bracketed Keep a Changelog Unreleased headings are reused.
        bracket_seed = (
            "# Changelog\n"
            "\n"
            "## [Unreleased]\n"
            "\n"
            "### Added\n"
            "\n"
            "- Existing unreleased (#1).\n"
            "\n"
            "## [0.1.0] - 2026-12-20\n"
            "\n"
            "### Fixed\n"
            "\n"
            "- Older fix (#2).\n"
        )
        path = fresh("bracket.md", seed=bracket_seed)
        result = update_changelog.update_changelog(path, base_meta(), repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(text.count("Unreleased") == 1, "bracketed Unreleased reused")
        check(
            text.index("- Existing unreleased (#1).")
            < text.index("- **json:** Add string escape decoder")
            < text.index("## [0.1.0]"),
            "bracketed Unreleased append position",
        )

        # Empty subsections keep a blank line before the new entry.
        empty_sub_seed = (
            "# Changelog\n"
            "\n"
            "## Unreleased\n"
            "\n"
            "### Added\n"
            "\n"
            "### Fixed\n"
            "\n"
            "- Existing fix (#3).\n"
        )
        path = fresh("empty-subsection.md", seed=empty_sub_seed)
        result = update_changelog.update_changelog(path, base_meta(), repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(
            "### Added\n\n- **json:** Add string escape decoder" in text,
            "empty subsection spacing",
        )
        check("- Existing fix (#3)." in text, "existing subsection entry preserved")

        # An empty existing file receives the default header.
        path = tmp_path / "empty-file.md"
        path.write_text("", encoding="utf-8")
        result = update_changelog.update_changelog(path, base_meta(number=94), repository=REPO)
        text = path.read_text(encoding="utf-8")
        check(result.updated and text.startswith("# Changelog\n"), "empty file gets header")
        check("## Unreleased" in text, "empty file gets Unreleased section")

        # Release body generation reuses the same formatting and skips noise.
        prs = [
            base_meta(number=71, merged_at="2026-12-24T01:00:00Z", title="feat(json): add string escape decoder"),
            base_meta(
                number=72,
                merged_at="2026-12-24T02:00:00Z",
                title="fix(parser): reject unpaired surrogates",
                labels=["type: bug", "area: parser"],
                files=["src/formats/json/parser.cppm"],
            ),
            base_meta(
                number=72,
                merged_at="2026-12-24T02:00:00Z",
                title="duplicate metadata for same PR",
            ),
            base_meta(
                number=84,
                merged_at="2026-12-24T03:00:00Z",
                title="docs(changelog): update CHANGELOG.md",
                labels=["type: docs", "area: docs"],
                files=["CHANGELOG.md"],
                branch="changelog/pending",
            ),
            base_meta(
                number=83,
                merged_at="2026-12-24T04:00:00Z",
                title="Bump actions/checkout from 6 to 7",
                labels=["type: dependencies", "area: ci"],
                author="dependabot[bot]",
                branch="dependabot/github_actions/actions/checkout-7",
            ),
            base_meta(
                number=86,
                merged_at="2026-12-24T05:00:00Z",
                title="feat(api): internal experiment",
                labels=["type: feature", "area: api", "skip-changelog"],
            ),
            base_meta(
                number=85,
                merged_at="2026-12-24T03:30:00Z",
                title="feat(api)!: remove legacy parser entrypoint",
                labels=["type: feature", "type: breaking", "area: api"],
                files=["src/reflect.cppm"],
            ),
        ]
        body = update_changelog.build_release_body(
            prs,
            "v0.1.0-canary.1",
            "v0.1.0-canary.2",
            REPO,
            "abc1234",
        )
        check("Canary prerelease" in body, "release warning")
        check("verified `main` at `abc1234`" in body, "verified SHA in warning")
        check(
            "https://github.com/wilkolbrzym/reflect/compare/"
            "v0.1.0-canary.1...v0.1.0-canary.2" in body,
            "compare link",
        )
        check("### Added" in body and "### Fixed" in body, "release sections")
        check("### Changed" in body, "release Changed section")
        check("Breaking: Remove legacy parser entrypoint" in body, "release breaking entry")
        check("add string escape decoder" in body.lower(), "release added entry")
        check("reject unpaired surrogates" in body.lower(), "release fixed entry")
        check("Bump actions/checkout" not in body, "dependabot excluded from release notes")
        check("docs(changelog)" not in body, "changelog PR excluded from release notes")
        check("internal experiment" not in body, "skip label PR excluded from release notes")
        check(body.count("Add string escape decoder") == 1, "duplicate PR deduplicated")

        empty_body = update_changelog.build_release_body([], None, "v0.1.0-canary.1", REPO)
        check("No user-visible changes" in empty_body, "empty release body")
        check("releases/tag/v0.1.0-canary.1" in empty_body, "first release link")

        # Three rapid merges are all recorded even if GitHub replaces a
        # queued changelog run.
        check(
            update_changelog.recorded_pr_numbers(SEED) == {10},
            "recorded PR numbers parsed",
        )
        rapid_path = fresh("rapid.md")
        rapid_prs = [
            base_meta(
                number=201,
                title="feat(json): first rapid merge",
                merged_at="2026-12-24T01:00:00Z",
            ),
            base_meta(
                number=202,
                title="fix(parser): second rapid merge",
                labels=["type: bug", "area: parser"],
                files=["src/formats/json/parser.cppm"],
                merged_at="2026-12-24T02:00:00Z",
            ),
            base_meta(
                number=203,
                title="docs: third rapid merge",
                labels=["type: docs", "area: docs"],
                files=["docs/usage.md"],
                merged_at="2026-12-24T03:00:00Z",
            ),
        ]
        batch = update_changelog.update_changelog_batch(
            rapid_path, rapid_prs, repository=REPO
        )
        rapid_text = rapid_path.read_text(encoding="utf-8")
        check(
            batch.updated
            and [entry.number for entry in batch.entries] == [201, 202, 203],
            "three rapid merges batch records all entries",
        )
        check(
            all(
                update_changelog.changelog_contains_pr(rapid_text, number)
                for number in (201, 202, 203)
            ),
            "three rapid merges appear in changelog",
        )
        repeat = update_changelog.update_changelog_batch(
            rapid_path, rapid_prs, repository=REPO
        )
        check(
            not repeat.updated and not repeat.entries,
            "rapid batch rerun is idempotent",
        )
        check(
            rapid_path.read_text(encoding="utf-8") == rapid_text,
            "rapid batch rerun leaves changelog unchanged",
        )

        # Recovery after a failed changelog PR creation or a closed unmerged
        # changelog PR: rebuilding from main reconciles every missing merged
        # PR bounded by the oldest recorded PR reference.
        recovery_path = fresh("recovery.md")
        fetched = []

        def fetch_files(number):
            fetched.append(number)
            return ["src/formats/json/parser.cppm"]

        raw_pulls = [
            raw_pull(
                10,
                "Existing feature",
                ["type: feature", "area: json"],
                "2026-12-23T10:00:00Z",
            ),
            raw_pull(
                199,
                "fix(json): before recorded history",
                ["type: bug", "area: json"],
                "2026-12-23T05:00:00Z",
            ),
            raw_pull(
                201,
                "feat(json): first rapid merge",
                ["type: feature", "area: json"],
                "2026-12-24T01:00:00Z",
            ),
            raw_pull(
                202,
                "fix(parser): second rapid merge",
                ["type: bug", "area: parser"],
                "2026-12-24T02:00:00Z",
            ),
            raw_pull(
                204,
                "Bump actions/cache from 4 to 6",
                ["type: dependencies", "area: ci"],
                "2026-12-24T02:30:00Z",
                branch="dependabot/github_actions/actions/cache-6",
                author="dependabot[bot]",
            ),
        ]
        result = update_changelog.reconcile_merged_prs(
            recovery_path,
            raw_pulls,
            repository=REPO,
            fetch_files=fetch_files,
            extra_prs=[
                base_meta(
                    number=203,
                    title="docs: third rapid merge",
                    labels=["type: docs", "area: docs"],
                    files=["docs/usage.md"],
                    merged_at="2026-12-24T03:00:00Z",
                )
            ],
        )
        recovery_text = recovery_path.read_text(encoding="utf-8")
        check(
            result.updated
            and [entry.number for entry in result.entries] == [201, 202, 203],
            "reconcile restores missed and current merges",
        )
        check(
            all(
                update_changelog.changelog_contains_pr(recovery_text, number)
                for number in (201, 202, 203)
            ),
            "reconciled entries present after rebuild",
        )
        check(
            not update_changelog.changelog_contains_pr(recovery_text, 199),
            "reconcile excludes PRs before recorded history",
        )
        check(fetched == [201, 202], "reconcile fetches files only for missing PRs")
        check(
            "- Existing feature (#10)." in recovery_text,
            "reconcile preserves existing changelog history",
        )
        repeat_fetched = []
        repeat_reconcile = update_changelog.reconcile_merged_prs(
            recovery_path,
            raw_pulls,
            repository=REPO,
            fetch_files=lambda number: repeat_fetched.append(number) or [],
            extra_prs=[
                base_meta(
                    number=203,
                    title="docs: third rapid merge",
                    labels=["type: docs", "area: docs"],
                    files=["docs/usage.md"],
                    merged_at="2026-12-24T03:00:00Z",
                )
            ],
        )
        check(
            not repeat_reconcile.updated and not repeat_fetched,
            "reconcile rerun is idempotent without file fetches",
        )

        # CLI path.
        cli_path = fresh("cli.md")
        input_path = tmp_path / "pr.json"
        input_path.write_text(json.dumps(base_meta(number=90)), encoding="utf-8")
        out = io.StringIO()
        with redirect_stdout(out):
            code = update_changelog.main(
                ["--input", str(input_path), "--changelog", str(cli_path)]
            )
        check(code == 0, "CLI returns success")
        check("updated PR #90 [Added]" in out.getvalue(), "CLI output")
        check("Add string escape decoder" in cli_path.read_text(encoding="utf-8"), "CLI writes entry")

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"update_changelog tests failed: {len(failures)} failure(s), {passed} passed")
        return 1
    print(f"update_changelog tests OK: {passed} checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
