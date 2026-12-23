#!/usr/bin/env python3
"""Aggregate and compare Reflect benchmark JSON results as Markdown."""

import argparse
import json
import os
import sys
from pathlib import Path


def discover_files(paths):
    files = []
    for raw in paths:
        path = Path(raw)
        if path.is_dir():
            files.extend(sorted(p for p in path.rglob("*.json") if p.is_file()))
        elif path.is_file():
            files.append(path)
        else:
            raise SystemExit(f"bench_compare: path not found: {raw}")
    return files


def load_records(paths):
    records = []
    files = discover_files(paths)
    for path in files:
        with path.open("r", encoding="utf-8") as handle:
            for line_number, line in enumerate(handle, start=1):
                text = line.strip()
                if not text:
                    continue
                try:
                    item = json.loads(text)
                except json.JSONDecodeError as error:
                    raise SystemExit(
                        f"bench_compare: invalid JSON in {path}:{line_number}: {error}"
                    ) from error
                if not isinstance(item, dict):
                    continue
                if "benchmark" not in item or "mode" not in item:
                    continue
                item = dict(item)
                item["_origin"] = str(path)
                records.append(item)
    return records


def primary_key(record):
    return (
        str(record.get("benchmark", "")),
        str(record.get("library", "")),
        str(record.get("mode", "")),
        str(record.get("payload", "")),
        str(record.get("bytes", "")),
        str(record.get("isa", "")),
        str(record.get("requested_isa", "")),
    )


def record_label(record):
    label = str(record.get("label", "")).strip()
    if label:
        return label
    origin = record.get("_origin", "")
    if origin:
        parent = Path(origin).parent.name
        if parent:
            return parent
    return "default"


def escape_cell(value):
    text = str(value)
    return text.replace("|", "\\|").replace("\n", " ")


def format_float(value, digits=2):
    if value is None:
        return "-"
    try:
        return f"{float(value):.{digits}f}"
    except (TypeError, ValueError):
        return "-"


def format_int(value):
    if value is None:
        return "-"
    try:
        return str(int(value))
    except (TypeError, ValueError):
        return "-"


def build_summary(records, title):
    lines = []
    if title:
        lines.append(f"## {title}")
        lines.append("")
    lines.append(
        "| Benchmark | Library | Label | Mode | Payload | Bytes | ISA | Requested | "
        "Min MiB/s | Median MiB/s | P95 MiB/s | Mean MiB/s | Median ns/op | "
        "Checksum | Stable |"
    )
    lines.append(
        "| --- | --- | --- | --- | --- | ---: | --- | --- | ---: | ---: | ---: | "
        "---: | ---: | ---: | --- |"
    )
    ordered = sorted(
        records,
        key=lambda r: (
            str(r.get("benchmark", "")),
            str(r.get("library", "")),
            str(r.get("mode", "")),
            str(r.get("payload", "")),
            str(r.get("bytes", "")),
            str(r.get("isa", "")),
            str(r.get("requested_isa", "")),
            record_label(r),
            str(r.get("_origin", "")),
        ),
    )
    for record in ordered:
        lines.append(
            "| "
            + " | ".join(
                [
                    escape_cell(record.get("benchmark", "")),
                    escape_cell(record.get("library", "") or "-"),
                    escape_cell(record_label(record)),
                    escape_cell(record.get("mode", "")),
                    escape_cell(record.get("payload", "")),
                    format_int(record.get("bytes")),
                    escape_cell(record.get("isa", "")),
                    escape_cell(record.get("requested_isa", "")),
                    format_float(record.get("min_mib_per_s")),
                    format_float(record.get("median_mib_per_s")),
                    format_float(record.get("p95_mib_per_s")),
                    format_float(record.get("mean_mib_per_s")),
                    format_float(record.get("median_ns_per_op")),
                    format_int(record.get("checksum")),
                    "yes" if record.get("checksum_stable", True) else "no",
                ]
            )
            + " |"
        )
    return "\n".join(lines)


def index_records(records, side):
    indexed = {}
    for record in records:
        key = primary_key(record)
        if key in indexed:
            print(
                f"bench_compare: warning: duplicate {side} entry for {key} "
                f"({record.get('_origin')}); keeping the latest",
                file=sys.stderr,
            )
        indexed[key] = record
    return indexed


def build_comparison(baseline_records, current_records, title, threshold,
                     fail_on_checksum):
    baseline = index_records(baseline_records, "baseline")
    current = index_records(current_records, "current")
    keys = sorted(set(baseline) | set(current))

    lines = []
    if title:
        lines.append(f"## {title}")
        lines.append("")
    lines.append(
        "| Benchmark | Library | Mode | Payload | Bytes | ISA | Requested | Label | "
        "Baseline MiB/s | Current MiB/s | Delta | Baseline ns/op | "
        "Current ns/op | Checksum | Stable | Notes |"
    )
    lines.append(
        "| --- | --- | --- | --- | ---: | --- | --- | --- | ---: | ---: | ---: | "
        "---: | ---: | ---: | --- | --- |"
    )

    regression_failures = []
    checksum_failures = []
    for key in keys:
        base = baseline.get(key)
        curr = current.get(key)
        benchmark, library, mode, payload, bytes_value, isa, requested = key
        label = record_label(curr if curr is not None else base)
        notes = []
        delta_text = "-"

        base_mib = base.get("median_mib_per_s") if base is not None else None
        curr_mib = curr.get("median_mib_per_s") if curr is not None else None
        if base is not None and curr is not None:
            try:
                base_value = float(base_mib)
                curr_value = float(curr_mib)
            except (TypeError, ValueError):
                base_value = 0.0
                curr_value = 0.0
            if base_value > 0.0:
                delta = (curr_value / base_value - 1.0) * 100.0
                delta_text = f"{delta:+.2f}%"
                regression = (base_value - curr_value) / base_value * 100.0
                if threshold is not None and regression > threshold:
                    notes.append(f"REGRESSION>{threshold:g}%")
                    regression_failures.append((key, regression, delta))
            elif curr_value > 0.0:
                delta_text = "+inf%"
            if base.get("checksum") != curr.get("checksum"):
                notes.append("checksum mismatch")
                if fail_on_checksum:
                    checksum_failures.append(key)
        elif base is None:
            notes.append("missing baseline")
        else:
            notes.append("missing current")

        base_ns = base.get("median_ns_per_op") if base is not None else None
        curr_ns = curr.get("median_ns_per_op") if curr is not None else None
        checksum = (curr if curr is not None else base).get("checksum")

        lines.append(
            "| "
            + " | ".join(
                [
                    escape_cell(benchmark),
                    escape_cell(library or "-"),
                    escape_cell(mode),
                    escape_cell(payload),
                    format_int(bytes_value),
                    escape_cell(isa),
                    escape_cell(requested),
                    escape_cell(label),
                    format_float(base_mib),
                    format_float(curr_mib),
                    delta_text,
                    format_float(base_ns),
                    format_float(curr_ns),
                    format_int(checksum),
                    "yes"
                    if (curr if curr is not None else base).get(
                        "checksum_stable", True
                    )
                    else "no",
                    escape_cell(", ".join(notes) if notes else "ok"),
                ]
            )
            + " |"
        )

    return "\n".join(lines), regression_failures, checksum_failures


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Summarize or compare Reflect benchmark JSON results."
    )
    parser.add_argument("--baseline", nargs="+", default=[], help="baseline JSON files or directories")
    parser.add_argument("--current", nargs="+", default=[], help="current JSON files or directories")
    parser.add_argument("--title", default="", help="Markdown heading")
    parser.add_argument("--output", default="", help="write Markdown to this file")
    parser.add_argument(
        "--fail-regression-percent",
        type=float,
        default=None,
        help="exit non-zero when throughput drops by more than this percent",
    )
    parser.add_argument(
        "--fail-on-checksum-mismatch",
        action="store_true",
        help="exit non-zero when baseline and current checksums differ",
    )
    args = parser.parse_args(argv)

    if not args.baseline and not args.current:
        parser.error("at least one of --baseline or --current is required")

    baseline_records = load_records(args.baseline) if args.baseline else []
    current_records = load_records(args.current) if args.current else []

    regression_failures = []
    checksum_failures = []
    if args.baseline and args.current:
        markdown, regression_failures, checksum_failures = build_comparison(
            baseline_records,
            current_records,
            args.title or "Benchmark comparison",
            args.fail_regression_percent,
            args.fail_on_checksum_mismatch,
        )
    else:
        records = current_records if args.current else baseline_records
        markdown = build_summary(records, args.title or "Benchmark results")

    print(markdown)
    if args.output:
        output_path = Path(args.output)
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(markdown + "\n", encoding="utf-8")
    summary_env = os.environ.get("GITHUB_STEP_SUMMARY", "")
    if summary_env:
        with open(summary_env, "a", encoding="utf-8") as handle:
            handle.write(markdown + "\n\n")

    if regression_failures:
        print(
            "bench_compare: throughput regression threshold exceeded:",
            file=sys.stderr,
        )
        for key, regression, delta in regression_failures:
            print(f"  {key}: regression={regression:.2f}% delta={delta:+.2f}%", file=sys.stderr)
    if checksum_failures:
        print("bench_compare: checksum mismatches:", file=sys.stderr)
        for key in checksum_failures:
            print(f"  {key}", file=sys.stderr)

    if regression_failures or checksum_failures:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
