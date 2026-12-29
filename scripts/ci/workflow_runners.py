#!/usr/bin/env python3
"""Enforce standard GitHub-hosted free public-repository runner labels.

The repository policy is deterministic:

- every job in .github/workflows/*.yml must either set ``runs-on`` or call a
  local reusable workflow under .github/workflows/;
- ``runs-on`` accepts only the standard GitHub-hosted labels that are free
  and unlimited for public repositories:

  ubuntu-latest, ubuntu-24.04, ubuntu-22.04, ubuntu-slim, ubuntu-24.04-arm,
  ubuntu-22.04-arm;

- ``runs-on`` may be a scalar label, a sequence containing only allowed labels,
  or a string whose ``${{ matrix.<key> }}`` expressions resolve exclusively to
  allowed labels. Matrix axis and include values declared for a referenced key
  must all be allowed literal labels, even if an exclude would remove one;
- dynamic expressions that do not resolve directly through ``matrix.<key>``,
  runner-group mappings, self-hosted labels, macOS and Windows labels, and
  larger runner labels are rejected;
- external reusable workflow calls are rejected because their runner labels
  cannot be verified from this repository.
"""

from __future__ import annotations

import argparse
import itertools
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = Path(".github") / "workflows"

ALLOWED_RUNNER_LABELS = frozenset(
    {
        "ubuntu-latest",
        "ubuntu-24.04",
        "ubuntu-22.04",
        "ubuntu-slim",
        "ubuntu-24.04-arm",
        "ubuntu-22.04-arm",
    }
)

EXPRESSION_RE = re.compile(r"\$\{\{(.*?)\}\}", re.DOTALL)
MATRIX_REFERENCE_RE = re.compile(r"matrix\.([A-Za-z_][A-Za-z0-9_-]*)")
BLOCK_SCALAR_RE = re.compile(r"^[|>](?:[+-]?[0-9]*|[0-9]*[+-]?)$")
MAX_MATRIX_TEMPLATE_VALUES = 1024


class WorkflowYamlError(ValueError):
    """Malformed or unsupported workflow YAML."""


class _YamlLine:
    __slots__ = ("indent", "text", "number")

    def __init__(self, indent: int, text: str, number: int) -> None:
        self.indent = indent
        self.text = text
        self.number = number


def _strip_comment(text: str) -> str:
    quote: str | None = None
    index = 0
    while index < len(text):
        char = text[index]
        if quote == '"':
            if char == "\\":
                index += 2
                continue
            if char == '"':
                quote = None
        elif quote == "'":
            if char == "'":
                if index + 1 < len(text) and text[index + 1] == "'":
                    index += 2
                    continue
                quote = None
        else:
            if char in ('"', "'"):
                quote = char
            elif char == "#" and (
                index == 0 or text[index - 1] in (" ", "\t")
            ):
                return text[:index]
        index += 1
    return text


def _split_key_value(text: str) -> tuple[str, str] | None:
    quote: str | None = None
    depth = 0
    index = 0
    while index < len(text):
        char = text[index]
        if quote == '"':
            if char == "\\":
                index += 2
                continue
            if char == '"':
                quote = None
        elif quote == "'":
            if char == "'":
                if index + 1 < len(text) and text[index + 1] == "'":
                    index += 2
                    continue
                quote = None
        else:
            if char in ('"', "'"):
                quote = char
            elif char in "[{(":
                depth += 1
            elif char in "]})":
                depth = max(0, depth - 1)
            elif (
                char == ":"
                and depth == 0
                and (index + 1 == len(text) or text[index + 1] in (" ", "\t"))
            ):
                key = text[:index].strip()
                if not key:
                    return None
                return _unquote_key(key), text[index + 1 :]
        index += 1
    return None


def _unquote_key(key: str) -> str:
    if len(key) >= 2 and key[0] == key[-1] and key[0] in ('"', "'"):
        if key[0] == "'":
            return key[1:-1].replace("''", "'")
        return _parse_double_quoted(key)
    return key


def _parse_double_quoted(text: str) -> str:
    if not text.startswith('"'):
        raise WorkflowYamlError(f"expected double-quoted scalar: {text!r}")
    result: list[str] = []
    index = 1
    escapes = {
        '"': '"',
        "\\": "\\",
        "/": "/",
        "n": "\n",
        "r": "\r",
        "t": "\t",
        "b": "\b",
        "f": "\f",
        "0": "\0",
        " ": " ",
    }
    while index < len(text):
        char = text[index]
        if char == "\\":
            index += 1
            if index >= len(text):
                raise WorkflowYamlError("unterminated escape in quoted scalar")
            escaped = text[index]
            if escaped in escapes:
                result.append(escapes[escaped])
                index += 1
                continue
            if escaped == "x":
                digits = text[index + 1 : index + 3]
                if len(digits) != 2 or not re.fullmatch(r"[0-9A-Fa-f]{2}", digits):
                    raise WorkflowYamlError("invalid \\x escape in quoted scalar")
                result.append(chr(int(digits, 16)))
                index += 3
                continue
            if escaped == "u":
                digits = text[index + 1 : index + 5]
                if len(digits) != 4 or not re.fullmatch(r"[0-9A-Fa-f]{4}", digits):
                    raise WorkflowYamlError("invalid \\u escape in quoted scalar")
                result.append(chr(int(digits, 16)))
                index += 5
                continue
            raise WorkflowYamlError(f"unsupported escape \\{escaped} in quoted scalar")
        if char == '"':
            trailing = text[index + 1 :].strip()
            if trailing:
                raise WorkflowYamlError(
                    f"unexpected content after quoted scalar: {trailing!r}"
                )
            return "".join(result)
        result.append(char)
        index += 1
    raise WorkflowYamlError("unterminated double-quoted scalar")


def _parse_single_quoted(text: str) -> str:
    if not text.startswith("'"):
        raise WorkflowYamlError(f"expected single-quoted scalar: {text!r}")
    result: list[str] = []
    index = 1
    while index < len(text):
        char = text[index]
        if char == "'":
            if index + 1 < len(text) and text[index + 1] == "'":
                result.append("'")
                index += 2
                continue
            trailing = text[index + 1 :].strip()
            if trailing:
                raise WorkflowYamlError(
                    f"unexpected content after quoted scalar: {trailing!r}"
                )
            return "".join(result)
        result.append(char)
        index += 1
    raise WorkflowYamlError("unterminated single-quoted scalar")


def _split_flow_items(text: str) -> list[str]:
    items: list[str] = []
    quote: str | None = None
    depth = 0
    start = 0
    index = 0
    while index < len(text):
        char = text[index]
        if quote == '"':
            if char == "\\":
                index += 2
                continue
            if char == '"':
                quote = None
        elif quote == "'":
            if char == "'":
                if index + 1 < len(text) and text[index + 1] == "'":
                    index += 2
                    continue
                quote = None
        else:
            if char in ('"', "'"):
                quote = char
            elif char in "[{(":
                depth += 1
            elif char in "]})":
                depth -= 1
                if depth < 0:
                    raise WorkflowYamlError("unbalanced flow collection")
            elif char == "," and depth == 0:
                items.append(text[start:index])
                start = index + 1
        index += 1
    if quote is not None:
        raise WorkflowYamlError("unterminated quoted scalar in flow collection")
    if depth != 0:
        raise WorkflowYamlError("unbalanced flow collection")
    items.append(text[start:])
    return items


def _parse_quoted(text: str) -> str:
    if text.startswith('"'):
        return _parse_double_quoted(text)
    return _parse_single_quoted(text)


def _parse_flow_value(text: str) -> object:
    stripped = text.strip()
    if not stripped:
        return None
    if stripped.startswith("["):
        if not stripped.endswith("]"):
            raise WorkflowYamlError("unterminated flow sequence")
        inner = stripped[1:-1].strip()
        if not inner:
            return []
        return [_parse_flow_value(item) for item in _split_flow_items(inner)]
    if stripped.startswith("{"):
        if not stripped.endswith("}"):
            raise WorkflowYamlError("unterminated flow mapping")
        inner = stripped[1:-1].strip()
        if not inner:
            return {}
        result: dict[str, object] = {}
        for item in _split_flow_items(inner):
            pair = _split_key_value(item.strip())
            if pair is None:
                raise WorkflowYamlError(
                    f"malformed flow mapping entry: {item.strip()!r}"
                )
            key, value = pair
            result[key] = _parse_flow_value(value)
        return result
    if stripped.startswith('"'):
        return _parse_quoted(stripped)
    if stripped.startswith("'"):
        return _parse_quoted(stripped)
    return stripped


def _parse_inline(text: str) -> object:
    stripped = text.strip()
    if not stripped:
        return None
    if stripped[0] in "[{":
        if stripped[0] == "[" and not stripped.endswith("]"):
            raise WorkflowYamlError("unterminated flow sequence")
        if stripped[0] == "{" and not stripped.endswith("}"):
            raise WorkflowYamlError("unterminated flow mapping")
        value = _parse_flow_value(stripped)
        return value
    if stripped.startswith('"'):
        return _parse_quoted(stripped)
    if stripped.startswith("'"):
        return _parse_quoted(stripped)
    return stripped


class _WorkflowYamlParser:
    def __init__(self, text: str) -> None:
        self.lines: list[_YamlLine] = []
        for number, raw in enumerate(text.splitlines(), 1):
            if not raw.strip():
                continue
            leading = len(raw) - len(raw.lstrip(" "))
            if "\t" in raw[:leading] or raw.startswith("\t"):
                raise WorkflowYamlError(
                    f"line {number}: tab indentation is not allowed"
                )
            content = raw[leading:].rstrip()
            if leading == 0 and content in {"---", "..."}:
                continue
            if content.startswith("#"):
                continue
            self.lines.append(_YamlLine(leading, content, number))
        self.index = 0

    def _current(self) -> _YamlLine | None:
        if self.index >= len(self.lines):
            return None
        return self.lines[self.index]

    def _is_sequence_line(self, text: str) -> bool:
        return text == "-" or text.startswith("- ")

    def parse(self) -> object:
        if not self.lines:
            raise WorkflowYamlError("empty workflow")
        if self.lines[0].indent != 0:
            raise WorkflowYamlError(
                f"line {self.lines[0].number}: unexpected leading indentation"
            )
        value = self._parse_block(0)
        if self._current() is not None:
            line = self._current()
            assert line is not None
            raise WorkflowYamlError(
                f"line {line.number}: unexpected trailing content: {line.text!r}"
            )
        return value

    def _parse_block(self, indent: int) -> object:
        line = self._current()
        if line is None:
            raise WorkflowYamlError("unexpected end of workflow")
        if line.indent != indent:
            raise WorkflowYamlError(
                f"line {line.number}: expected indentation {indent}, "
                f"got {line.indent}"
            )
        if self._is_sequence_line(line.text):
            return self._parse_sequence(indent)
        return self._parse_mapping(indent)

    def _parse_mapping(self, indent: int) -> dict[str, object]:
        result: dict[str, object] = {}
        while self.index < len(self.lines):
            line = self.lines[self.index]
            if line.indent < indent:
                break
            if line.indent > indent:
                raise WorkflowYamlError(
                    f"line {line.number}: unexpected indentation {line.indent}"
                )
            if self._is_sequence_line(line.text):
                raise WorkflowYamlError(
                    f"line {line.number}: unexpected sequence item in mapping"
                )
            pair = _split_key_value(line.text)
            if pair is None:
                raise WorkflowYamlError(
                    f"line {line.number}: expected 'key: value': {line.text!r}"
                )
            key, rest = pair
            self.index += 1
            result[key] = self._parse_value(rest, indent, line.number)
        return result

    def _skip_block_scalar(self, parent_indent: int) -> None:
        while self.index < len(self.lines):
            line = self.lines[self.index]
            if line.indent <= parent_indent:
                break
            self.index += 1

    def _parse_value(self, rest: str, parent_indent: int, line_number: int) -> object:
        value_text = _strip_comment(rest).strip()
        if BLOCK_SCALAR_RE.fullmatch(value_text):
            self._skip_block_scalar(parent_indent)
            return ""
        if not value_text:
            next_line = self._current()
            if next_line is not None and next_line.indent > parent_indent:
                return self._parse_block(next_line.indent)
            return None
        try:
            return _parse_inline(value_text)
        except WorkflowYamlError as problem:
            raise WorkflowYamlError(f"line {line_number}: {problem}") from problem

    def _parse_sequence(self, indent: int) -> list[object]:
        result: list[object] = []
        while self.index < len(self.lines):
            line = self.lines[self.index]
            if line.indent < indent:
                break
            if line.indent > indent:
                raise WorkflowYamlError(
                    f"line {line.number}: unexpected indentation {line.indent}"
                )
            if not self._is_sequence_line(line.text):
                raise WorkflowYamlError(
                    f"line {line.number}: expected sequence item: {line.text!r}"
                )
            after_dash = line.text[1:]
            if not after_dash:
                self.index += 1
                next_line = self._current()
                if next_line is not None and next_line.indent > indent:
                    result.append(self._parse_block(next_line.indent))
                else:
                    result.append(None)
                continue
            if after_dash[0] not in (" ", "\t"):
                raise WorkflowYamlError(
                    f"line {line.number}: sequence indicator must be followed by space"
                )
            spaces = len(after_dash) - len(after_dash.lstrip(" "))
            content_indent = indent + 1 + spaces
            content = _strip_comment(after_dash).strip()
            self.index += 1
            if not content:
                next_line = self._current()
                if next_line is not None and next_line.indent > indent:
                    result.append(self._parse_block(next_line.indent))
                else:
                    result.append(None)
                continue
            if BLOCK_SCALAR_RE.fullmatch(content):
                self._skip_block_scalar(indent)
                result.append("")
                continue
            pair = _split_key_value(content)
            if pair is None:
                try:
                    result.append(_parse_inline(content))
                except WorkflowYamlError as problem:
                    raise WorkflowYamlError(
                        f"line {line.number}: {problem}"
                    ) from problem
                continue
            key, rest = pair
            mapping: dict[str, object] = {}
            mapping[key] = self._parse_value(rest, content_indent, line.number)
            while self.index < len(self.lines):
                next_line = self.lines[self.index]
                if next_line.indent < content_indent:
                    break
                if next_line.indent > content_indent:
                    raise WorkflowYamlError(
                        f"line {next_line.number}: unexpected indentation "
                        f"{next_line.indent}"
                    )
                if self._is_sequence_line(next_line.text):
                    raise WorkflowYamlError(
                        f"line {next_line.number}: unexpected sequence item"
                    )
                next_pair = _split_key_value(next_line.text)
                if next_pair is None:
                    raise WorkflowYamlError(
                        f"line {next_line.number}: expected 'key: value': "
                        f"{next_line.text!r}"
                    )
                next_key, next_rest = next_pair
                self.index += 1
                mapping[next_key] = self._parse_value(
                    next_rest, content_indent, next_line.number
                )
            result.append(mapping)
        return result


def parse_workflow(text: str) -> dict[str, object]:
    """Parse the workflow YAML subset used by repository workflows."""
    parsed = _WorkflowYamlParser(text).parse()
    if not isinstance(parsed, dict):
        raise WorkflowYamlError("workflow root must be a mapping")
    return parsed


def _matrix_values(
    matrix: object,
    key: str,
    context: str,
    errors: list[str],
) -> list[str] | None:
    if not isinstance(matrix, dict):
        errors.append(
            f"{context}: runs-on references matrix.{key} but the job has no "
            "matrix mapping"
        )
        return None
    if not matrix:
        errors.append(f"{context}: matrix is empty")
        return None
    values: list[str] = []
    found = False
    if key in matrix and key not in {"include", "exclude"}:
        raw_axis = matrix[key]
        if isinstance(raw_axis, str):
            if "${{" in raw_axis:
                errors.append(
                    f"{context}: matrix.{key} is a dynamic expression that "
                    "cannot be resolved to allowed runner labels"
                )
                return None
            errors.append(
                f"{context}: matrix.{key} must be a list of allowed runner labels"
            )
            return None
        if not isinstance(raw_axis, list) or not raw_axis:
            errors.append(
                f"{context}: matrix.{key} must be a non-empty list of allowed "
                "runner labels"
            )
            return None
        found = True
        for item in raw_axis:
            if not isinstance(item, str):
                errors.append(
                    f"{context}: matrix.{key} contains a non-scalar runner label"
                )
                return None
            if "${{" in item or "$}}" in item:
                errors.append(
                    f"{context}: matrix.{key} contains dynamic expression {item!r} "
                    "that cannot be resolved to allowed runner labels"
                )
                return None
            values.append(item)
    if "include" in matrix:
        include = matrix["include"]
        if isinstance(include, str):
            errors.append(
                f"{context}: matrix.include is a dynamic expression that cannot "
                "be resolved to allowed runner labels"
            )
            return None
        if not isinstance(include, list):
            errors.append(f"{context}: matrix.include must be a list of mappings")
            return None
        for entry_index, entry in enumerate(include):
            if not isinstance(entry, dict):
                errors.append(
                    f"{context}: matrix.include[{entry_index}] must be a mapping"
                )
                return None
            if key not in entry:
                continue
            found = True
            item = entry[key]
            if not isinstance(item, str):
                errors.append(
                    f"{context}: matrix.include[{entry_index}].{key} must be a "
                    "scalar runner label"
                )
                return None
            if "${{" in item or "$}}" in item:
                errors.append(
                    f"{context}: matrix.include[{entry_index}].{key} is a dynamic "
                    "expression that cannot be resolved to allowed runner labels"
                )
                return None
            values.append(item)
    if not found:
        errors.append(
            f"{context}: runs-on references matrix.{key} but the matrix does "
            "not declare that key"
        )
        return None
    deduplicated: list[str] = []
    for value in values:
        if value not in deduplicated:
            deduplicated.append(value)
    if not deduplicated:
        errors.append(f"{context}: matrix.{key} has no runner label values")
        return None
    return deduplicated


def _expand_matrix_combinations(
    matrix: object,
    context: str,
    errors: list[str],
) -> list[dict[str, object]] | None:
    """Expand a matrix with GitHub Actions axis/include combination rules.

    Include entries merge into axis combinations when every axis key they
    mention matches the combination. Entries that conflict with all axis
    combinations become standalone combinations instead of pairing with
    unrelated axis values.
    """
    if not isinstance(matrix, dict) or not matrix:
        return None
    axes: dict[str, list[str]] = {}
    unresolved_axes: set[str] = set()
    for key, raw in matrix.items():
        if key in {"include", "exclude"}:
            continue
        if (
            isinstance(raw, list)
            and raw
            and all(
                isinstance(item, str)
                and "${{" not in item
                and "$}}" not in item
                for item in raw
            )
        ):
            axes[key] = list(raw)
        else:
            unresolved_axes.add(key)
    include = matrix.get("include", [])
    if not isinstance(include, list):
        return None
    entries: list[dict[str, object]] = []
    for entry in include:
        if not isinstance(entry, dict):
            return None
        overlap = [key for key in entry if key in unresolved_axes]
        if overlap:
            errors.append(
                f"{context}: matrix.{overlap[0]} is a dynamic expression or "
                "malformed axis that cannot resolve matrix include combinations"
            )
            return None
        entries.append(entry)
    axis_keys = list(axes)
    base_count = 1
    for key in axis_keys:
        base_count *= len(axes[key])
        if base_count > MAX_MATRIX_TEMPLATE_VALUES:
            errors.append(
                f"{context}: runner expression expands beyond "
                f"{MAX_MATRIX_TEMPLATE_VALUES} matrix combinations"
            )
            return None
    if axis_keys:
        base_combinations = [
            dict(zip(axis_keys, values))
            for values in itertools.product(
                *(axes[key] for key in axis_keys)
            )
        ]
    else:
        base_combinations = []
    combinations = [dict(combination) for combination in base_combinations]
    for entry in entries:
        entry_axis_keys = [key for key in entry if key in axes]
        matched = False
        for index, base in enumerate(base_combinations):
            if all(entry[key] == base[key] for key in entry_axis_keys):
                matched = True
                combinations[index].update(entry)
        if not matched:
            combinations.append(dict(entry))
        if len(combinations) > MAX_MATRIX_TEMPLATE_VALUES:
            errors.append(
                f"{context}: runner expression expands beyond "
                f"{MAX_MATRIX_TEMPLATE_VALUES} matrix combinations"
            )
            return None
    return combinations


def _validate_label(
    template: object,
    matrix: object,
    context: str,
    errors: list[str],
) -> None:
    if not isinstance(template, str):
        errors.append(f"{context}: runner label must be a string")
        return
    stripped = template.strip()
    if not stripped:
        errors.append(f"{context}: runner label is empty")
        return
    matches = list(EXPRESSION_RE.finditer(stripped))
    opening = stripped.count("${{")
    closing = stripped.count("}}")
    if opening != len(matches) or closing != len(matches):
        errors.append(f"{context}: malformed runner expression {stripped!r}")
        return
    if not matches:
        if stripped not in ALLOWED_RUNNER_LABELS:
            errors.append(
                f"{context}: disallowed runner label {stripped!r}; only standard "
                "GitHub-hosted free labels are allowed"
            )
        return
    keys: list[str] = []
    for match in matches:
        expression = match.group(1).strip()
        reference = MATRIX_REFERENCE_RE.fullmatch(expression)
        if reference is None:
            errors.append(
                f"{context}: dynamic runner expression '{{{{ {expression} }}}}' "
                "does not resolve directly through matrix.<key> to allowed labels"
            )
            return
        keys.append(reference.group(1))
    for key in dict.fromkeys(keys):
        values = _matrix_values(matrix, key, context, errors)
        if values is None:
            return
    combinations = _expand_matrix_combinations(matrix, context, errors)
    if combinations is None:
        return
    validated: set[str] = set()
    for combination in combinations:
        pieces: list[str] = []
        position = 0
        for match, key in zip(matches, keys):
            if key not in combination:
                errors.append(
                    f"{context}: runner expression {stripped!r} leaves "
                    f"referenced matrix.{key} unset in a matrix combination"
                )
                return
            value = combination[key]
            if not isinstance(value, str):
                errors.append(
                    f"{context}: matrix.{key} has a non-scalar runner label in "
                    "a matrix combination"
                )
                return
            pieces.append(stripped[position : match.start()])
            pieces.append(value)
            position = match.end()
        pieces.append(stripped[position:])
        resolved = "".join(pieces)
        if resolved in validated:
            continue
        validated.add(resolved)
        if resolved not in ALLOWED_RUNNER_LABELS:
            errors.append(
                f"{context}: matrix runner expression {stripped!r} resolves to "
                f"disallowed label {resolved!r}; only standard GitHub-hosted "
                "free labels are allowed"
            )
            return


def _validate_runs_on(
    value: object,
    matrix: object,
    context: str,
    errors: list[str],
) -> None:
    if isinstance(value, str):
        _validate_label(value, matrix, context, errors)
        return
    if isinstance(value, list):
        if not value:
            errors.append(f"{context}: runs-on list is empty")
            return
        for index, item in enumerate(value):
            if isinstance(item, str):
                _validate_label(
                    item, matrix, f"{context}: runs-on[{index}]", errors
                )
            else:
                errors.append(
                    f"{context}: runs-on[{index}] runner label must be a string"
                )
        return
    if isinstance(value, dict):
        errors.append(
            f"{context}: runner-group mappings are not allowed; only standard "
            "GitHub-hosted free labels are allowed"
        )
        return
    errors.append(f"{context}: runs-on must be a label or label list")


def _validate_reusable_uses(
    uses: object,
    root: Path,
    workflows_dir: Path,
    context: str,
    errors: list[str],
) -> None:
    if not isinstance(uses, str) or not uses.strip():
        errors.append(f"{context}: reusable workflow 'uses' must be a string")
        return
    target = uses.strip()
    if "@" in target:
        errors.append(
            f"{context}: external reusable workflow {target!r} runner labels "
            "cannot be verified; only local workflows are allowed"
        )
        return
    if not target.startswith("./"):
        errors.append(
            f"{context}: external reusable workflow {target!r} runner labels "
            "cannot be verified; only local workflows are allowed"
        )
        return
    candidate = (root / target[2:]).resolve()
    try:
        relative = candidate.relative_to(workflows_dir.resolve())
    except ValueError:
        errors.append(
            f"{context}: local reusable workflow {target!r} must be under "
            ".github/workflows/"
        )
        return
    if len(relative.parts) != 1 or candidate.suffix not in {".yml", ".yaml"}:
        errors.append(
            f"{context}: local reusable workflow {target!r} must be a workflow "
            "file directly under .github/workflows/"
        )
        return
    if not candidate.is_file():
        errors.append(
            f"{context}: local reusable workflow {target!r} does not exist"
        )


def check_workflow_runners(root: Path = ROOT) -> list[str]:
    """Return deterministic runner policy errors for all workflows."""
    errors: list[str] = []
    workflows_dir = root / WORKFLOWS_DIR
    if not workflows_dir.is_dir():
        return ["missing .github/workflows directory"]
    paths = sorted(
        list(workflows_dir.glob("*.yml")) + list(workflows_dir.glob("*.yaml"))
    )
    if not paths:
        return ["no workflow files found in .github/workflows"]
    for path in paths:
        relative_path = path.relative_to(root).as_posix()
        try:
            text = path.read_text(encoding="utf-8")
        except OSError as problem:
            errors.append(f"{relative_path}: cannot read workflow: {problem}")
            continue
        try:
            workflow = parse_workflow(text)
        except WorkflowYamlError as problem:
            errors.append(f"{relative_path}: invalid workflow YAML: {problem}")
            continue
        jobs = workflow.get("jobs")
        if not isinstance(jobs, dict) or not jobs:
            errors.append(f"{relative_path}: workflow must define jobs")
            continue
        for job_name, job in jobs.items():
            context = f"{relative_path}: job {job_name!r}"
            if not isinstance(job, dict):
                errors.append(f"{context}: job must be a mapping")
                continue
            uses = job.get("uses")
            if uses is not None:
                if "runs-on" in job:
                    errors.append(
                        f"{context}: reusable workflow job must not also set runs-on"
                    )
                _validate_reusable_uses(
                    uses, root, workflows_dir, context, errors
                )
                continue
            if "runs-on" not in job:
                errors.append(
                    f"{context}: job must set runs-on or call a reusable workflow"
                )
                continue
            strategy = job.get("strategy")
            matrix = strategy.get("matrix") if isinstance(strategy, dict) else None
            _validate_runs_on(job.get("runs-on"), matrix, context, errors)
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Validate workflow runner labels against the free runner allowlist"
    )
    parser.add_argument(
        "--root",
        type=Path,
        default=ROOT,
        help="repository root containing .github/workflows",
    )
    args = parser.parse_args(argv)
    errors = check_workflow_runners(args.root)
    if errors:
        for error in errors:
            print(f"ERROR: {error}")
        print(f"workflow runner policy check failed with {len(errors)} error(s)")
        return 1
    print("workflow runner policy check OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
