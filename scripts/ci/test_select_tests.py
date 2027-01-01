#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/select_tests.py.

The tests derive the set of CTest labels directly from the ``// @test`` markers
in tests/**/test_*.cpp, so they stay in sync with the suite without needing a
configured build directory.
"""

from __future__ import annotations

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SELECTOR = Path(__file__).resolve().parent / "select_tests.py"

spec = importlib.util.spec_from_file_location("select_tests", SELECTOR)
assert spec is not None and spec.loader is not None
select_tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(select_tests)
GATE = Path(__file__).resolve().parent / "ci_gate.py"
gate_spec = importlib.util.spec_from_file_location("ci_gate_integration", GATE)
assert gate_spec is not None and gate_spec.loader is not None
ci_gate = importlib.util.module_from_spec(gate_spec)
gate_spec.loader.exec_module(ci_gate)
AUTO_LABEL = Path(__file__).resolve().parent / "auto_label.py"
auto_label_spec = importlib.util.spec_from_file_location(
    "auto_label_parity", AUTO_LABEL
)
assert auto_label_spec is not None and auto_label_spec.loader is not None
auto_label = importlib.util.module_from_spec(auto_label_spec)
auto_label_spec.loader.exec_module(auto_label)


def discovered_labels() -> set[str]:
    labels = {"unit", "examples"}
    for path in sorted((ROOT / "tests").rglob("test_*.cpp")):
        for line in path.read_text(encoding="utf-8").splitlines():
            if not line.startswith("// @test "):
                continue
            name = line[len("// @test ") :].strip()
            if not name:
                continue
            labels.add(name.split(".", 1)[0])
    return labels


def run_selector(
    changed: list[str] | None,
    use_stdin: bool = False,
    label_list: list[str] | None = None,
    label_mode: str = "file-json",
    env_labels: str | None = None,
    check: bool = True,
) -> dict[str, str] | subprocess.CompletedProcess[str]:
    args = [sys.executable, str(SELECTOR)]
    stdin = None
    env = os.environ.copy()
    env.pop("PR_LABELS", None)
    env.pop("CI_PR_LABELS", None)
    with tempfile.TemporaryDirectory() as directory:
        temp_dir = Path(directory)
        if use_stdin:
            stdin = "\n".join(changed or []) + "\n"
        else:
            changed_path = temp_dir / "changed.txt"
            changed_path.write_text(
                "\n".join(changed or []) + "\n", encoding="utf-8"
            )
            args.append(str(changed_path))
        if label_list is not None:
            if label_mode == "file-json":
                labels_path = temp_dir / "labels.json"
                labels_path.write_text(json.dumps(label_list), encoding="utf-8")
                args.extend(["--labels-file", str(labels_path)])
            elif label_mode == "file-newline":
                labels_path = temp_dir / "labels.txt"
                labels_path.write_text("\n".join(label_list) + "\n", encoding="utf-8")
                args.extend(["--labels-file", str(labels_path)])
            elif label_mode == "arg-json":
                args.extend(["--labels", json.dumps(label_list)])
            elif label_mode == "arg-newline":
                args.extend(["--labels", "\n".join(label_list)])
            elif label_mode == "repeat":
                for label in label_list:
                    args.extend(["--labels", label])
            elif label_mode == "env-json":
                env["PR_LABELS"] = json.dumps(label_list)
            elif label_mode == "env-newline":
                env["PR_LABELS"] = "\n".join(label_list)
            else:
                raise ValueError(f"unknown label mode: {label_mode}")
        if env_labels is not None:
            env["PR_LABELS"] = env_labels
        proc = subprocess.run(
            args,
            input=stdin,
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=check,
            env=env,
        )
    if not check:
        return proc
    result: dict[str, str] = {}
    for line in proc.stdout.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            result[key] = value
    return result


def main() -> int:
    failures: list[str] = []
    passed = 0
    labels = discovered_labels()

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    def selected(changed: list[str]) -> set[str]:
        result = run_selector(changed)
        check("labels" in result, f"{changed}: missing labels output")
        check("run_build" in result, f"{changed}: missing run_build output")
        check("summary" in result, f"{changed}: missing summary output")
        text = result.get("labels", "")
        return set(text.split("|")) if text else set()

    def expect_full(changed: list[str], why: str) -> None:
        result = run_selector(changed)
        check(result.get("labels") == "__all__", f"{why}: expected __all__, got {result.get('labels')!r}")
        check(result.get("run_build") == "true", f"{why}: expected run_build=true")

    def expect_doc_only(changed: list[str], why: str) -> None:
        result = run_selector(changed)
        check(result.get("labels") == "", f"{why}: expected empty labels, got {result.get('labels')!r}")
        check(result.get("run_build") == "false", f"{why}: expected run_build=false")

    def expect_labels(path: str, required: set[str]) -> None:
        build, raw_labels = select_tests.labels_for_file(path)
        check(build, f"{path}: expected build to be required")
        check(select_tests.FULL not in raw_labels, f"{path}: unexpectedly full suite")
        expanded = set(raw_labels)
        for label in raw_labels:
            expanded |= select_tests.dependencies(label)
        expanded |= {"style", "architecture"}
        unknown = expanded - labels
        check(not unknown, f"{path}: unknown CTest labels {sorted(unknown)}")
        missing = required - expanded
        check(not missing, f"{path}: missing required labels {sorted(missing)}")
        result = run_selector([path])
        check(result.get("run_build") == "true", f"{path}: expected run_build=true")
        output_labels = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        check(output_labels == expanded, f"{path}: CLI labels {sorted(output_labels)} != direct {sorted(expanded)}")

    # Empty or explicit full marker selects the complete suite.
    expect_full([], "empty changed list")
    expect_full(["__all__"], "explicit __all__ marker")

    # Build-system and shared harness changes force the complete suite.
    for path in (
        "CMakeLists.txt",
        "CMakePresets.json",
        "src/reflect.cppm",
        "tests/CMakeLists.txt",
        "tests/framework/test_harness.cpp",
        "tests/framework/test_harness.cppm",
        "tests/framework/test_main.cpp",
        "scripts/ci/select_tests.py",
        "scripts/ci/style_check.py",
        ".github/workflows/ci.yml",
    ):
        expect_full([path], path)

    # Documentation-only changes do not trigger a build.
    for path in (
        "docs/usage.md",
        "docs/usage/README.md",
        "assets/logo.png",
        "README.md",
        "LICENSE",
        "src/README.md",
        "src/engine/README.md",
        "src/formats/json/README.md",
        "src/simd/README.md",
        "benchmarks/README.md",
        "benchmarks/glaze_suite/ATTRIBUTION.md",
        "tests/README.md",
        "tests/framework/README.md",
        "examples/README.md",
    ):
        expect_doc_only([path], path)
    for path in (
        "benchmarks/README.md",
        "benchmarks/glaze_suite/ATTRIBUTION.md",
        "tests/README.md",
        "examples/README.md",
    ):
        build, raw_labels = select_tests.labels_for_file(path)
        check(not build, f"{path}: expected no build")
        check(
            raw_labels == set(),
            f"{path}: expected no raw labels, got {sorted(raw_labels)}",
        )
    expect_doc_only(
        [
            "benchmarks/README.md",
            "docs/api/json/builder.md",
            "docs/api/json/serializer.md",
            "docs/usage/patch.md",
        ],
        "benchmark markdown mixed with JSON docs",
    )
    expect_doc_only(
        ["tests/README.md", "examples/README.md", "docs/usage.md"],
        "tests and examples markdown mixed with docs",
    )
    tests_markdown_and_code = run_selector(
        ["tests/README.md", "tests/parser/test_parser.cpp"]
    )
    check(
        tests_markdown_and_code.get("run_build") == "true",
        "tests markdown + code must still build",
    )
    check(
        "parser" in tests_markdown_and_code.get("labels", "").split("|"),
        "tests markdown + code must keep test labels",
    )
    examples_markdown_and_code = run_selector(
        ["examples/README.md", "examples/basic/dom.cpp"]
    )
    check(
        examples_markdown_and_code.get("run_build") == "true",
        "examples markdown + code must still build",
    )
    check(
        "examples" in examples_markdown_and_code.get("labels", "").split("|"),
        "examples markdown + code must keep example labels",
    )
    doc_and_source = run_selector(["docs/usage.md", "src/formats/json/patch.cppm"])
    check(doc_and_source.get("run_build") == "true", "docs + source must still build")
    check("patch" in doc_and_source.get("labels", "").split("|"), "docs + source must keep source labels")

    # Source and test file mappings.
    expect_labels("src/formats/json/patch.cppm", {"patch", "parser", "reflection", "api"})
    expect_labels("tests/patch/test_patch.cpp", {"patch"})
    expect_labels("src/formats/json/pointer.cppm", {"api"})
    expect_labels("tests/pointer/test_pointer.cpp", {"api"})
    expect_labels("src/formats/json/dom.cppm", {"dom", "parser", "stream", "validate"})
    expect_labels("tests/dom/test_dom.cpp", {"dom"})
    expect_labels("tests/ondemand/test_dom_api.cpp", {"dom_api", "ondemand"})
    expect_labels("tests/ondemand/test_perf_typed.cpp", {"perf_typed"})
    expect_labels("tests/ondemand/test_lazy_scan.cpp", {"lazy_scan"})

    # Nested domain subfolders map to the same suites as the old flat layout.
    expect_labels("tests/engine/test_engine.cpp", {"engine"})
    expect_labels("tests/engine/test_format.cpp", {"format"})
    expect_labels("tests/engine/test_reflection.cpp", {"reflection"})
    expect_labels("tests/sanitize/test_sanitize.cpp", {"sanitize"})
    expect_labels("tests/sanitize/test_runtime.cpp", {"sanitize"})
    expect_labels("tests/sanitize/test_witness.cpp", {"sanitize"})
    expect_labels("tools/reflectsan/reflectsan.cpp", {"sanitize"})
    expect_labels(
        "tools/reflectsan_plugin/reflectsan_pass.cpp", {"sanitize"}
    )
    expect_labels(
        "tools/reflectsan_plugin/tests/check_plugin.py", {"sanitize"}
    )
    expect_labels("tools/CMakeLists.txt", {"sanitize"})
    expect_labels("tests/simd/test_simd.cpp", {"simd"})
    expect_labels("tests/simd/test_perf_simd.cpp", {"perf_simd"})
    expect_labels("tests/parser/test_parser.cpp", {"parser"})
    expect_labels("tests/parser/test_lexer.cpp", {"lexer"})
    expect_labels("tests/parser/test_serializer.cpp", {"serializer"})
    expect_labels("tests/parser/test_float_format_parity.cpp", {"parser", "serializer"})
    expect_labels("tests/parser/test_perf_dom.cpp", {"perf_dom"})
    expect_labels("tests/scanner/test_scanner.cpp", {"scanner"})
    expect_labels("tests/ondemand/test_ondemand.cpp", {"ondemand"})
    expect_labels("tests/ondemand/test_ondemand_gap.cpp", {"ondemand"})
    expect_labels("tests/clean/test_clean.cpp", {"clean"})
    expect_labels("tests/clean/test_clean_canonical_perf.cpp", {"clean"})
    expect_labels("tests/clean/test_clean_edge.cpp", {"clean"})
    expect_labels("tests/builder/test_builder.cpp", {"builder"})
    expect_labels("tests/builder/test_io.cpp", {"io"})
    expect_labels("tests/stream/test_stream.cpp", {"stream"})
    expect_labels("tests/stream/test_validate.cpp", {"validate"})
    expect_labels("tests/api/test_api_modern.cpp", {"api"})
    expect_labels("tests/api/test_api_edge.cpp", {"api"})
    expect_labels("tests/stability/test_stability.cpp", {"stability"})
    expect_labels("tests/stability/test_final_edge.cpp", {"final"})
    expect_labels("tests/architecture/test_architecture.cpp", {"style", "architecture"})

    # Unmapped nested test files still fall back to the full suite.
    expect_full(["tests/misc/test_unknown.cpp"], "unmapped nested test file")
    expect_full(["tests/test_legacy_flat.cpp"], "unmapped root test file")

    # New represented DOM helpers and typed tests must be selected for the
    # modules they exercise.
    expect_labels("src/formats/json/reflect.cppm", {"reflection", "dom_api", "patch", "perf_dom", "perf_typed"})
    expect_labels("src/engine/reflection.cppm", {"reflection", "dom_api", "patch", "perf_dom", "perf_typed"})
    expect_labels("src/engine/format.cppm", {"format", "dom_api", "patch", "perf_dom", "perf_typed"})
    expect_labels("src/formats/json/parser.cppm", {"parser", "dom_api", "patch", "perf_dom", "perf_typed"})
    expect_labels("src/formats/json/lexer.cppm", {"lexer", "dom_api", "patch", "perf_dom", "perf_typed"})
    expect_labels("src/simd/simd.cppm", {"simd", "dom_api", "patch", "perf_dom", "perf_typed", "perf_simd"})
    expect_labels("src/sanitize/sanitize.cppm", {"sanitize"})

    # perf_typed must run for ondemand/scanner/reflection/builder/io changes.
    for path in (
        "src/formats/json/ondemand.cppm",
        "src/formats/json/scanner.cppm",
        "src/engine/reflection.cppm",
        "src/formats/json/builder.cppm",
        "src/formats/json/io.cppm",
    ):
        build, raw_labels = select_tests.labels_for_file(path)
        check(build, f"{path}: expected build")
        labels_out = run_selector([path]).get("labels", "").split("|")
        check("perf_typed" in labels_out, f"{path}: perf_typed not selected")

    # Remaining source module mappings.
    expect_labels("src/formats/json/ondemand.cppm", {"ondemand", "perf_typed", "reflection"})
    expect_labels("src/formats/json/lazy_scan.cppm", {"lazy_scan", "ondemand", "scanner"})
    expect_labels("src/formats/json/scanner.cppm", {"scanner", "ondemand", "parser", "reflection", "perf_typed"})
    expect_labels("src/formats/json/stream.cppm", {"stream", "ondemand", "scanner", "validate"})
    expect_labels("src/formats/json/validate.cppm", {"validate", "stream", "clean", "scanner"})
    expect_labels("src/formats/json/float_format.cppm", {"serializer", "builder", "io", "reflection"})
    expect_labels("src/formats/json/float_format_tables.cpp", {"serializer", "builder", "io", "reflection"})
    expect_labels("src/formats/json/serializer.cppm", {"serializer", "builder", "io", "reflection"})
    expect_labels("src/formats/json/clean.cppm", {"clean", "parser", "scanner", "serializer"})
    expect_labels("src/formats/json/builder.cppm", {"builder", "perf_typed", "serializer"})
    expect_labels("src/formats/json/io.cppm", {"io", "perf_typed", "serializer"})
    expect_labels("src/formats/json/json.cppm", {"scanner", "ondemand", "lazy_scan", "stream", "validate", "parser", "serializer", "reflection", "clean", "builder", "io", "patch", "dom_api", "perf_typed"})

    # Format-only changes include the shared engine contract tests and stay
    # scoped to one format's suites.
    json_format_suites = set(select_tests.FORMAT_LABEL_TESTS["format: json"])
    beve_format_suites = set(select_tests.FORMAT_LABEL_TESTS["format: beve"])
    contract_suites = set(select_tests.FORMAT_CONTRACT_SUITES)
    all_format_suites = set(select_tests.ALL_FORMAT_SUITES)
    check(
        all_format_suites
        == json_format_suites | beve_format_suites | contract_suites,
        f"format registry mismatch: {sorted(all_format_suites)}",
    )
    for path in sorted((ROOT / "src" / "formats" / "json").glob("*.cppm")):
        rel = path.relative_to(ROOT).as_posix()
        build, raw_labels = select_tests.labels_for_file(rel)
        check(build, f"{rel}: format module must build")
        check(
            select_tests.FULL not in raw_labels,
            f"{rel}: format module must stay targeted",
        )
        check(
            contract_suites <= raw_labels,
            f"{rel}: missing engine contract suites {sorted(contract_suites - raw_labels)}",
        )
        outside = set(raw_labels) - contract_suites - json_format_suites
        check(
            not outside,
            f"{rel}: suites outside JSON format registry {sorted(outside)}",
        )
        result = run_selector([rel])
        out = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        check("format" in out, f"{rel}: engine contract suite missing from plan")
        unrelated = out & {"simd", "sanitize", "examples", "conformance"}
        check(
            not unrelated,
            f"{rel}: unexpected unrelated suites {sorted(unrelated)}",
        )

    # Engine contract changes select every registered format suite without
    # forcing the full suite.
    for path in sorted(select_tests.ENGINE_CONTRACT_PATHS):
        build, raw_labels = select_tests.labels_for_file(path)
        check(build, f"{path}: engine contract path must build")
        check(
            select_tests.FULL not in raw_labels,
            f"{path}: engine contract path must stay targeted",
        )
        check(
            set(raw_labels) == all_format_suites,
            f"{path}: engine contract suites {sorted(raw_labels)} "
            f"!= all format suites {sorted(all_format_suites)}",
        )
        result = run_selector([path])
        check(
            result.get("labels") != "__all__",
            f"{path}: engine contract change must not force full suite",
        )
        out = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        missing = all_format_suites - out
        check(
            not missing,
            f"{path}: selector plan misses format suites {sorted(missing)}",
        )

    # examples/ code changes build and run the example tests; benchmarks/
    # changes build but run only style/architecture.
    for path in (
        "examples/basic/dom.cpp",
        "examples/clean/clean.cpp",
        "examples/CMakeLists.txt",
    ):
        build, raw_labels = select_tests.labels_for_file(path)
        check(build, f"{path}: expected build")
        check(raw_labels == {"examples"}, f"{path}: expected examples label, got {sorted(raw_labels)}")
        result = run_selector([path])
        check(result.get("run_build") == "true", f"{path}: expected run_build=true")
        output_labels = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        check(
            output_labels == {"examples", "style", "architecture"},
            f"{path}: got {result.get('labels')!r}",
        )
    build, raw_labels = select_tests.labels_for_file("benchmarks/bench_parse.cpp")
    check(build, "benchmarks/bench_parse.cpp: expected build")
    check(raw_labels == set(), f"benchmarks/bench_parse.cpp: expected no raw labels, got {sorted(raw_labels)}")
    result = run_selector(["benchmarks/bench_parse.cpp"])
    check(result.get("run_build") == "true", "benchmarks/bench_parse.cpp: expected run_build=true")
    output_labels = set(result.get("labels", "").split("|")) if result.get("labels") else set()
    check(
        output_labels == {"style", "architecture"},
        f"benchmarks/bench_parse.cpp: got {result.get('labels')!r}",
    )
    benchmark_docs_and_code = run_selector(
        ["benchmarks/README.md", "benchmarks/bench_parse.cpp"]
    )
    check(
        benchmark_docs_and_code.get("run_build") == "true",
        "benchmarks markdown + code: expected run_build=true",
    )
    benchmark_docs_and_code_labels = (
        set(benchmark_docs_and_code.get("labels", "").split("|"))
        if benchmark_docs_and_code.get("labels")
        else set()
    )
    check(
        benchmark_docs_and_code_labels == {"style", "architecture"},
        f"benchmarks markdown + code: got {benchmark_docs_and_code.get('labels')!r}",
    )
    check(
        benchmark_docs_and_code.get("scope") == "benchmark-only",
        "benchmarks markdown + code: expected benchmark-only scope",
    )

    # Every existing focused test file must map to its own suite labels.
    for path in sorted((ROOT / "tests").rglob("test_*.cpp")):
        rel = path.relative_to(ROOT).as_posix()
        if rel in select_tests.FULL_TRIGGERS:
            expect_full([rel], rel)
            continue
        file_suites: set[str] = set()
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("// @test "):
                name = line[len("// @test ") :].strip()
                if name:
                    file_suites.add(name.split(".", 1)[0])
        build, raw_labels = select_tests.labels_for_file(rel)
        check(build, f"{rel}: expected build")
        check(select_tests.FULL not in raw_labels, f"{rel}: unmapped test file falls back to full")
        check(file_suites <= raw_labels, f"{rel}: mapping {sorted(raw_labels)} misses suites {sorted(file_suites)}")
        result = run_selector([rel])
        out = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        unknown = out - labels
        check(not unknown, f"{rel}: unknown labels {sorted(unknown)}")
        check(result.get("run_build") == "true", f"{rel}: expected run_build=true")

    # Every source module unit must be explicitly mapped (only the umbrella and
    # engine core may intentionally select the full suite).
    full_ok = {"src/reflect.cppm", "src/engine/engine.cppm"} | select_tests.FULL_TRIGGERS
    for path in sorted((ROOT / "src").rglob("*.cppm")):
        rel = path.relative_to(ROOT).as_posix()
        build, raw_labels = select_tests.labels_for_file(rel)
        check(build, f"{rel}: expected build")
        if rel not in full_ok:
            check(select_tests.FULL not in raw_labels, f"{rel}: unmapped source falls back to full")
        result = run_selector([rel])
        if rel in full_ok:
            check(result.get("labels") == "__all__", f"{rel}: expected full suite")
            continue
        out = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        check(bool(out), f"{rel}: no labels selected")
        unknown = out - labels
        check(not unknown, f"{rel}: unknown labels {sorted(unknown)}")

    # Every dependency target is a real CTest label, and every label is its own
    # dependency (so closures cannot drop the originating suite).
    for label in sorted(labels - {"unit"}):
        deps = select_tests.dependencies(label)
        unknown = deps - labels
        check(not unknown, f"dependencies({label!r}): unknown labels {sorted(unknown)}")
        check(label in deps, f"dependencies({label!r}): does not include itself")

    # stdin path produces the same output as a file argument.
    stdin_result = run_selector(["docs/usage.md"], use_stdin=True)
    check(stdin_result.get("run_build") == "false", "stdin docs-only should not build")
    check(stdin_result.get("labels") == "", "stdin docs-only should emit empty labels")

    required_keys = {
        "labels",
        "run_build",
        "summary",
        "run_benchmarks",
        "run_fuzzing",
        "docs_required",
        "tests_required",
        "run_codeql",
        "conformance_hint",
        "compilers",
        "platforms",
        "priority",
        "merge_policy",
        "hold_merge",
        "merge_when_green",
        "label_notes",
        "scope",
        "selection",
        "budget_row",
        "budget_normal",
        "budget_asan",
        "budget_ubsan",
        "budget_reflectsan",
        "budget_fuzz",
        "budget_stress",
        "budgets",
        "budget_reasons",
        "job_timeout_minutes",
        "job_timeout_test",
        "job_timeout_sanitize",
        "job_timeout_arm64",
        "job_timeout_reflectsan",
        "job_timeout_fuzz",
        "job_timeout_stress",
    }

    def output_labels(result: dict[str, str]) -> set[str]:
        text = result.get("labels", "")
        return set(text.split("|")) if text else set()

    def expect_label_build(
        changed: list[str],
        label_input: list[str],
        required: set[str],
        why: str,
        mode: str = "file-json",
    ) -> dict[str, str]:
        result = run_selector(changed, label_list=label_input, label_mode=mode)
        check("labels" in result, f"{why}: missing labels output")
        check(result.get("run_build") == "true", f"{why}: expected run_build=true")
        selected_out = output_labels(result)
        unknown = selected_out - labels
        check(not unknown, f"{why}: unknown CTest labels {sorted(unknown)}")
        missing = required - selected_out
        check(not missing, f"{why}: missing CTest labels {sorted(missing)}")
        check(select_tests.FULL not in selected_out, f"{why}: unexpectedly full suite")
        check("style" in selected_out, f"{why}: style label missing")
        check("architecture" in selected_out, f"{why}: architecture label missing")
        return result

    def expect_label_full(
        changed: list[str],
        label_input: list[str],
        why: str,
    ) -> dict[str, str]:
        result = run_selector(changed, label_list=label_input)
        check(
            result.get("labels") == "__all__",
            f"{why}: expected __all__, got {result.get('labels')!r}",
        )
        check(result.get("run_build") == "true", f"{why}: expected run_build=true")
        return result

    # Default plan outputs and metadata are stable for an unlabeled docs change.
    default_result = run_selector(["docs/usage.md"])
    check(required_keys <= set(default_result), f"missing plan outputs: {sorted(required_keys - set(default_result))}")
    for key, value in default_result.items():
        check("\n" not in value, f"{key}: output must be single line")
    check(default_result["run_benchmarks"] == "false", "default run_benchmarks")
    check(default_result["run_fuzzing"] == "false", "default run_fuzzing")
    check(default_result["docs_required"] == "false", "default docs_required")
    check(default_result["tests_required"] == "false", "default tests_required")
    check(default_result["run_codeql"] == "false", "default run_codeql")
    check(default_result["conformance_hint"] == "false", "default conformance_hint")
    check(default_result["compilers"] == "gcc,clang", "default compilers")
    check(default_result["platforms"] == "linux", "default platforms")
    check(default_result["priority"] == "", "default priority")
    check(default_result["merge_policy"] == "squash", "default merge policy")
    check(default_result["hold_merge"] == "false", "default hold merge")
    check(default_result["merge_when_green"] == "false", "default merge when green")
    check(default_result["label_notes"] == "", "default label notes")

    # Empty label inputs match no labels across every input mode.
    for mode, label_input in (
        ("file-json", []),
        ("file-newline", []),
        ("arg-json", []),
        ("arg-newline", []),
        ("env-json", []),
        ("env-newline", []),
    ):
        empty_result = run_selector(
            ["docs/usage.md"], label_list=label_input, label_mode=mode
        )
        check(
            empty_result == default_result,
            f"empty labels via {mode} differ: {empty_result}",
        )

    # Label-only changes on docs paths pull in the matching suites and a build.
    expect_label_build(
        ["docs/usage.md"],
        ["area: parser"],
        {"lexer", "parser"},
        "label-only area parser",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: lexer"],
        {"lexer"},
        "label-only area lexer",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: serializer"],
        {"serializer"},
        "label-only area serializer",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: json"],
        {
            "builder",
            "clean",
            "dom",
            "io",
            "lazy_scan",
            "ondemand",
            "parser",
            "patch",
            "reflection",
            "scanner",
            "serializer",
            "stream",
            "validate",
        },
        "label-only area json",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: simd"],
        {"simd"},
        "label-only area simd",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: diagnostics"],
        {"api", "lexer", "parser"},
        "label-only area diagnostics",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: unicode"],
        {"lexer", "parser", "scanner"},
        "label-only area unicode",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: numbers"],
        {"lexer", "ondemand", "parser"},
        "label-only area numbers",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["area: tests"],
        {"conformance"},
        "label-only area tests",
    )
    expect_label_build(
        ["docs/usage.md"],
        ["type: tests"],
        {"conformance"},
        "label-only type tests",
    )

    # Format-scoped labels select one format's suites plus the shared engine
    # contract tests without forcing unrelated formats.
    format_json = expect_label_build(
        ["docs/usage.md"],
        ["format: json"],
        json_format_suites | contract_suites,
        "label-only format json",
    )
    format_json_out = output_labels(format_json)
    check(
        contract_suites <= format_json_out,
        f"format: json missing engine contract tests {sorted(contract_suites - format_json_out)}",
    )
    check(
        json_format_suites <= format_json_out,
        f"format: json missing JSON suites {sorted(json_format_suites - format_json_out)}",
    )
    for unrelated in ("simd", "sanitize", "examples", "conformance"):
        check(
            unrelated not in format_json_out,
            f"format: json unexpectedly selected {unrelated}",
        )
    format_frontend = expect_label_build(
        ["docs/usage.md"],
        ["format: test-frontend"],
        contract_suites,
        "label-only format test-frontend",
    )
    check(
        contract_suites <= output_labels(format_frontend),
        "format: test-frontend must select engine contract tests",
    )
    plan_json = select_tests.compute_label_plan(["format: json"])
    plan_frontend = select_tests.compute_label_plan(["format: test-frontend"])
    check(
        set(plan_json["ctest_labels"]) == json_format_suites | contract_suites,
        f"format: json raw suites: {sorted(plan_json['ctest_labels'])}",
    )
    check(
        set(plan_frontend["ctest_labels"]) == contract_suites,
        f"format: test-frontend raw suites: {sorted(plan_frontend['ctest_labels'])}",
    )
    check(
        "parser" not in set(plan_frontend["ctest_labels"]),
        "format: test-frontend must not add JSON-specific suites",
    )
    combined_formats = run_selector(
        ["docs/usage.md"],
        label_list=["format: json", "format: test-frontend"],
    )
    check(
        combined_formats == format_json,
        f"format combination changed plan: {combined_formats} != {format_json}",
    )
    combined_area = expect_label_build(
        ["docs/usage.md"],
        ["format: json", "area: parser"],
        json_format_suites | contract_suites | {"lexer", "parser"},
        "format json plus area parser",
    )
    check(
        "lexer" in output_labels(combined_area),
        "combined format and area selection missing lexer",
    )
    combined_path = expect_label_build(
        ["src/formats/json/parser.cppm"],
        ["format: json", "format: test-frontend"],
        json_format_suites | contract_suites | {"parser", "reflection"},
        "JSON path plus format labels",
    )
    check(
        output_labels(combined_path) == output_labels(format_json),
        f"JSON path under format labels widened selection: "
        f"{combined_path.get('labels')!r} != {format_json.get('labels')!r}",
    )

    # Unknown and unsupported format labels are ignored deterministically.
    unknown_format = run_selector(["docs/usage.md"], label_list=["format: yaml"])
    check(
        unknown_format["run_build"] == "false",
        "unknown format label must not build docs-only",
    )
    check(
        unknown_format["labels"] == "",
        "unknown format label must not select suites",
    )
    check(
        "unknown labels ignored: format: yaml" in unknown_format["label_notes"],
        f"unknown format label note missing: {unknown_format['label_notes']!r}",
    )
    original_catalog = select_tests.CATALOG_PATH
    try:
        with tempfile.TemporaryDirectory() as directory:
            catalog_path = Path(directory) / "labels.json"
            catalog_entries = json.loads(
                (ROOT / ".github" / "labels.json").read_text(encoding="utf-8")
            )
            catalog_entries.append(
                {
                    "name": "format: yaml",
                    "color": "ededed",
                    "description": "Unsupported format label for selector tests.",
                }
            )
            catalog_path.write_text(json.dumps(catalog_entries), encoding="utf-8")
            select_tests.CATALOG_PATH = catalog_path
            unsupported_plan = select_tests.compute_label_plan(["format: yaml"])
            check(
                unsupported_plan["ctest_labels"] == set(),
                f"unsupported format label selected suites: "
                f"{sorted(unsupported_plan['ctest_labels'])}",
            )
            check(
                not unsupported_plan["full_reasons"],
                "unsupported format label must not force full suite",
            )
            check(
                "unsupported format label ignored: format: yaml"
                in unsupported_plan["notes"],
                f"unsupported format note missing: {unsupported_plan['notes']!r}",
            )
    finally:
        select_tests.CATALOG_PATH = original_catalog

    # Performance labels and needs benchmark select performance suites and a hint.
    for label_input, why in (
        (["area: performance"], "area performance"),
        (["type: performance"], "type performance"),
        (["needs benchmark"], "needs benchmark"),
    ):
        result = expect_label_build(
            ["docs/usage.md"],
            label_input,
            {"perf_dom", "perf_typed", "perf_simd"},
            why,
        )
        check(result["run_benchmarks"] == "true", f"{why}: benchmark hint")
    benchmark_result = run_selector(["docs/usage.md"], label_list=["needs benchmark"])
    check(
        "Benchmarks workflow manually" in benchmark_result["label_notes"],
        f"needs benchmark note missing: {benchmark_result['label_notes']!r}",
    )

    # needs reflectsan activates a sanitize build with a positive ReflectSan
    # budget even for documentation-only changes.
    reflectsan_result = expect_label_build(
        ["docs/usage.md"],
        ["needs reflectsan"],
        {"sanitize"},
        "needs reflectsan",
    )
    check(reflectsan_result["run_build"] == "true", "needs reflectsan must build")
    check(
        "ReflectSan workflow" in reflectsan_result["label_notes"],
        f"needs reflectsan note missing: {reflectsan_result['label_notes']!r}",
    )
    check(
        int(reflectsan_result["budget_reflectsan"]) > 0,
        f"needs reflectsan budget must be positive: {reflectsan_result['budget_reflectsan']!r}",
    )

    # Full-suite label triggers.
    for label_name in (
        "needs tests",
        "regression",
        "area: build",
        "type: breaking",
        "type: build",
        "type: revert",
        "type: security",
    ):
        full_result = expect_label_full(
            ["docs/usage.md"], [label_name], f"full trigger {label_name}"
        )
        check(
            required_keys <= set(full_result),
            f"{label_name}: full result missing plan outputs",
        )
    check(
        run_selector(["docs/usage.md"], label_list=["needs tests"])["tests_required"]
        == "true",
        "needs tests should set tests_required",
    )
    for label_name in ("area: build", "regression", "type: breaking", "type: build"):
        check(
            run_selector(["docs/usage.md"], label_list=[label_name])["conformance_hint"]
            == "true",
            f"{label_name}: expected conformance_hint",
        )

    # Docs, fuzzing, CodeQL, and metadata labels do not build docs-only changes.
    docs_required = run_selector(["docs/usage.md"], label_list=["needs docs"])
    check(docs_required["run_build"] == "false", "needs docs must not build docs-only")
    check(docs_required["docs_required"] == "true", "needs docs flag")
    fuzz_result = run_selector(["docs/usage.md"], label_list=["needs fuzzing"])
    check(fuzz_result["run_build"] == "false", "needs fuzzing must not build CI suite")
    check(fuzz_result["run_fuzzing"] == "true", "needs fuzzing flag")
    check(
        fuzz_result["label_notes"]
        == "needs fuzzing: pull requests run the Fuzz workflow with an adaptive per-target budget",
        f"needs fuzzing note missing adaptive budget: {fuzz_result['label_notes']!r}",
    )
    codeql_result = run_selector(["docs/usage.md"], label_list=["codeql"])
    check(codeql_result["run_build"] == "false", "codeql must not build docs-only")
    check(codeql_result["run_codeql"] == "true", "codeql flag")
    check(codeql_result["conformance_hint"] == "true", "codeql conformance hint")

    for label_name in (
        "area: ci",
        "area: repo",
        "area: tooling",
        "type: ci",
    ):
        result = run_selector(["docs/usage.md"], label_list=[label_name])
        check(result["run_build"] == "false", f"{label_name}: docs-only must not build")
        check(result["labels"] == "", f"{label_name}: docs-only must have no labels")
        check(result["conformance_hint"] == "true", f"{label_name}: conformance hint")
        check(result["label_notes"] == "", f"{label_name}: unexpected notes")

    for label_name in ("area: docs", "type: docs"):
        result = run_selector(["docs/usage.md"], label_list=[label_name])
        check(result["run_build"] == "false", f"{label_name}: docs-only must not build")
        check(result["docs_required"] == "false", f"{label_name}: not needs docs")
        check(result["labels"] == "", f"{label_name}: no labels")

    # Priority, merge, and review metadata labels do not change selection.
    metadata_result = run_selector(
        ["docs/usage.md"],
        label_list=[
            "priority: low",
            "merge: rebase",
            "review: approved",
            "status: ready",
            "c++26",
            "blocked upstream",
            "discussion",
        ],
    )
    check(metadata_result["run_build"] == "false", "metadata labels must not build")
    check(metadata_result["priority"] == "low", "metadata priority")
    check(metadata_result["merge_policy"] == "rebase", "metadata merge policy")
    check(metadata_result["label_notes"] == "", f"metadata notes: {metadata_result['label_notes']!r}")

    # Every catalog label is classified: known labels never report as unknown,
    # and suite-mapping labels only reference real CTest labels.
    catalog = json.loads((ROOT / ".github" / "labels.json").read_text(encoding="utf-8"))
    catalog_names = sorted(entry["name"].lower() for entry in catalog)
    for label_name in catalog_names:
        result = run_selector(["docs/usage.md"], label_list=[label_name])
        check(
            "unknown labels ignored:" not in result["label_notes"],
            f"catalog label {label_name} reported unknown: {result['label_notes']!r}",
        )
    for mapping_name, mapping in (
        ("AREA_LABEL_TESTS", select_tests.AREA_LABEL_TESTS),
        ("TYPE_LABEL_TESTS", select_tests.TYPE_LABEL_TESTS),
        ("FORMAT_LABEL_TESTS", select_tests.FORMAT_LABEL_TESTS),
    ):
        for label_name, mapped in mapping.items():
            check(
                label_name in catalog_names,
                f"{mapping_name} label {label_name} missing from catalog",
            )
            unknown = set(mapped) - labels
            check(
                not unknown,
                f"{mapping_name}[{label_name!r}] unknown CTest labels {sorted(unknown)}",
            )
    for label_name in select_tests.FULL_LABEL_REASONS:
        check(
            label_name in catalog_names,
            f"full trigger label {label_name} missing from catalog",
        )

    # Labels never suppress path-based coverage.
    docs_and_code = run_selector(
        ["src/formats/json/parser.cppm"],
        label_list=["type: docs", "area: docs"],
    )
    check(docs_and_code["run_build"] == "true", "type: docs must not suppress build")
    check("parser" in output_labels(docs_and_code), "type: docs must keep parser label")
    source_with_needs_docs = run_selector(
        ["src/formats/json/parser.cppm"], label_list=["needs docs"]
    )
    check(source_with_needs_docs["run_build"] == "true", "needs docs must not suppress build")
    check(source_with_needs_docs["docs_required"] == "true", "needs docs flag with source")

    # Documented label conflicts resolve deterministically.
    priority_conflict = run_selector(
        ["docs/usage.md"],
        label_list=["priority: low", "priority: critical", "priority: high"],
    )
    check(priority_conflict["priority"] == "critical", "priority conflict selection")
    check(
        "priority conflict" in priority_conflict["label_notes"],
        f"priority conflict note missing: {priority_conflict['label_notes']!r}",
    )
    check(priority_conflict["run_build"] == "false", "priority conflict must not build")

    merge_conflict = run_selector(
        ["docs/usage.md"],
        label_list=["merge: squash", "merge: rebase"],
    )
    check(merge_conflict["merge_policy"] == "conflict", "merge conflict policy")
    check(
        "merge label conflict" in merge_conflict["label_notes"],
        f"merge conflict note missing: {merge_conflict['label_notes']!r}",
    )
    merge_hold = run_selector(
        ["docs/usage.md"],
        label_list=["do not merge", "merge when green"],
    )
    check(merge_hold["hold_merge"] == "true", "do not merge hold flag")
    check(merge_hold["merge_when_green"] == "false", "hold suppresses merge when green")
    check(
        "do not merge overrides merge when green" in merge_hold["label_notes"],
        f"hold note missing: {merge_hold['label_notes']!r}",
    )
    hold_full = expect_label_full(
        ["docs/usage.md"],
        ["do not merge", "needs tests"],
        "do not merge plus needs tests",
    )
    check(hold_full["hold_merge"] == "true", "do not merge must not skip tests")
    merge_green = run_selector(["docs/usage.md"], label_list=["merge when green"])
    check(merge_green["merge_when_green"] == "true", "merge when green flag")
    check(merge_green["hold_merge"] == "false", "merge when green hold flag")
    for merge_label, expected_policy in (
        ("merge: squash", "squash"),
        ("merge: rebase", "rebase"),
        ("merge: merge commit", "merge_commit"),
    ):
        result = run_selector(["docs/usage.md"], label_list=[merge_label])
        check(
            result["merge_policy"] == expected_policy,
            f"{merge_label}: expected {expected_policy}, got {result['merge_policy']}",
        )

    # Compiler and platform labels produce matrix hints without narrowing.
    compiler_result = run_selector(
        ["docs/usage.md"], label_list=["compiler: gcc", "compiler: msvc"]
    )
    check(compiler_result["compilers"] == "gcc,clang,msvc", "compiler hints union")
    check(compiler_result["run_build"] == "false", "compiler hints must not build")
    check(
        "compiler: msvc has no configured CI runner" in compiler_result["label_notes"],
        f"msvc note missing: {compiler_result['label_notes']!r}",
    )
    platform_result = run_selector(
        ["docs/usage.md"],
        label_list=["platform: linux", "platform: macos", "platform: windows"],
    )
    check(
        platform_result["platforms"] == "linux,macos,windows",
        "platform hints union",
    )
    check(platform_result["run_build"] == "false", "platform hints must not build")
    check(
        "platform: macos has no configured CI runner" in platform_result["label_notes"],
        f"macos note missing: {platform_result['label_notes']!r}",
    )
    check(
        "platform: windows has no configured CI runner" in platform_result["label_notes"],
        f"windows note missing: {platform_result['label_notes']!r}",
    )
    combined_hints = expect_label_build(
        ["docs/usage.md"],
        ["area: parser", "compiler: msvc", "platform: windows"],
        {"parser"},
        "area plus matrix hints",
    )
    check(combined_hints["compilers"] == "gcc,clang,msvc", "combined compiler hints")
    check(combined_hints["platforms"] == "linux,windows", "combined platform hints")

    # Dependabot-style labels and paths.
    dependabot_workflow = run_selector(
        [".github/workflows/ci.yml"],
        label_list=["type: dependencies", "area: ci"],
    )
    check(dependabot_workflow["labels"] == "__all__", "dependabot workflow full")
    check(dependabot_workflow["run_build"] == "true", "dependabot workflow build")
    check(
        dependabot_workflow["conformance_hint"] == "true",
        "dependabot workflow conformance hint",
    )
    dependabot_requirements = run_selector(
        ["requirements.txt"],
        label_list=["type: dependencies", "area: ci"],
    )
    check(dependabot_requirements["labels"] == "__all__", "requirements full")
    check(dependabot_requirements["run_build"] == "true", "requirements build")
    dependabot_config = run_selector(
        [".github/dependabot.yml"],
        label_list=["type: dependencies", "area: ci"],
    )
    check(dependabot_config["run_build"] == "false", "dependabot config no build")
    check(dependabot_config["labels"] == "", "dependabot config no labels")
    check(
        dependabot_config["conformance_hint"] == "true",
        "dependabot config conformance hint",
    )
    dependabot_docs = run_selector(
        ["docs/usage.md"], label_list=["type: dependencies", "area: ci"]
    )
    check(dependabot_docs["run_build"] == "false", "dependabot labels on docs")
    dependabot_empty = run_selector(
        [], label_list=["type: dependencies", "area: ci"]
    )
    check(dependabot_empty["labels"] == "__all__", "empty diff fallback full")
    check(dependabot_empty["run_build"] == "true", "empty diff fallback build")

    # Label order, duplicates, whitespace, and case do not change the plan.
    labeled_docs = ["docs/usage.md"]
    label_combination = [
        "area: parser",
        "area: serializer",
        "area: simd",
        "needs benchmark",
        "compiler: msvc",
        "priority: high",
    ]
    forward = run_selector(labeled_docs, label_list=label_combination)
    reverse = run_selector(labeled_docs, label_list=list(reversed(label_combination)))
    check(forward == reverse, f"label order changed plan: {forward} != {reverse}")
    required_union = {"parser", "serializer", "simd", "perf_dom", "perf_typed", "perf_simd"}
    check(
        required_union <= output_labels(forward),
        f"combination missing labels: {required_union - output_labels(forward)}",
    )
    check(forward["run_benchmarks"] == "true", "combination benchmark hint")
    check(forward["compilers"] == "gcc,clang,msvc", "combination compiler hint")
    check(forward["priority"] == "high", "combination priority")
    duplicated = run_selector(
        labeled_docs,
        label_list=[" Area:  Parser ", "area: parser", "", "  "],
    )
    single = run_selector(labeled_docs, label_list=["area: parser"])
    check(duplicated == single, "duplicates and whitespace must collapse")

    # Every label input mode produces the same plan.
    mode_labels = ["area: parser", "needs benchmark", "compiler: msvc"]
    mode_results = []
    for mode in (
        "file-json",
        "file-newline",
        "arg-json",
        "arg-newline",
        "repeat",
        "env-json",
        "env-newline",
    ):
        mode_results.append(
            run_selector(labeled_docs, label_list=mode_labels, label_mode=mode)
        )
    check(
        all(item == mode_results[0] for item in mode_results[1:]),
        f"label input modes differ: {mode_results}",
    )

    # Unknown labels are ignored with deterministic notes and safe fallback.
    unknown_result = run_selector(
        ["docs/usage.md"],
        label_list=[
            "foo",
            "area: nonexistent",
            "type: nonexistent",
            "priority: urgent",
            "compiler: unknown",
            "platform: unknown",
        ],
    )
    check(unknown_result["run_build"] == "false", "unknown labels must not build")
    check(unknown_result["labels"] == "", "unknown labels must not select tests")
    check(unknown_result["priority"] == "", "unknown priority must be ignored")
    check(unknown_result["compilers"] == "gcc,clang", "unknown compiler ignored")
    check(unknown_result["platforms"] == "linux", "unknown platform ignored")
    check(
        "unknown labels ignored:" in unknown_result["label_notes"],
        f"unknown note missing: {unknown_result['label_notes']!r}",
    )
    for label_name in ("area: nonexistent", "foo", "priority: urgent"):
        check(
            label_name in unknown_result["label_notes"],
            f"unknown label {label_name} not listed: {unknown_result['label_notes']!r}",
        )
    unknown_source = run_selector(
        ["src/engine/engine.cppm"], label_list=["unknown-label"]
    )
    check(unknown_source["labels"] == "__all__", "unmapped label fallback keeps full")
    check("unknown labels ignored:" in unknown_source["label_notes"], "unknown note with full")

    # Full-suite metadata remains visible when paths force the full suite.
    full_metadata = run_selector(
        ["src/reflect.cppm"],
        label_list=["needs benchmark", "compiler: msvc"],
    )
    check(full_metadata["labels"] == "__all__", "path full with labels")
    check(full_metadata["run_benchmarks"] == "true", "path full benchmark hint")
    check(full_metadata["compilers"] == "gcc,clang,msvc", "path full compiler hint")
    full_with_trigger = run_selector(
        ["src/reflect.cppm"], label_list=["needs tests"]
    )
    check(full_with_trigger["labels"] == "__all__", "path full plus full label")
    check(
        "label triggers: needs tests" in full_with_trigger["summary"],
        f"full summary missing label trigger: {full_with_trigger['summary']!r}",
    )
    explicit_full_with_label = run_selector(
        ["__all__"], label_list=["area: parser"]
    )
    check(explicit_full_with_label["labels"] == "__all__", "explicit full marker")
    check(explicit_full_with_label["run_build"] == "true", "explicit full build")

    # Invalid label JSON exits with a clear failure instead of selecting tests.
    invalid = run_selector(
        ["docs/usage.md"], env_labels="[not json", check=False
    )
    assert isinstance(invalid, subprocess.CompletedProcess)
    check(invalid.returncode == 2, f"invalid labels env should exit 2, got {invalid.returncode}")
    check(invalid.stdout == "", f"invalid labels env produced output: {invalid.stdout!r}")

    # Adaptive budget model: documented rows, floors, ceilings, and bonuses.
    expected_rows = {
        "docs-only": {
            "normal": 0,
            "asan": 0,
            "ubsan": 0,
            "reflectsan": 0,
            "fuzz": 0,
            "stress": 0,
        },
        "benchmark-only": {
            "normal": 5,
            "asan": 5,
            "ubsan": 5,
            "reflectsan": 15,
            "fuzz": 2,
            "stress": 20,
        },
        "targeted": {
            "normal": 5,
            "asan": 10,
            "ubsan": 10,
            "reflectsan": 20,
            "fuzz": 2,
            "stress": 30,
        },
        "core-targeted": {
            "normal": 10,
            "asan": 15,
            "ubsan": 15,
            "reflectsan": 30,
            "fuzz": 5,
            "stress": 45,
        },
        "full-core-build": {
            "normal": 15,
            "asan": 15,
            "ubsan": 15,
            "reflectsan": 40,
            "fuzz": 5,
            "stress": 60,
        },
        "ci-tooling-full": {
            "normal": 10,
            "asan": 15,
            "ubsan": 15,
            "reflectsan": 40,
            "fuzz": 3,
            "stress": 30,
        },
    }
    expected_floors = {
        "normal": 5,
        "asan": 5,
        "ubsan": 5,
        "reflectsan": 10,
        "fuzz": 2,
        "stress": 15,
    }
    expected_ceilings = {
        "normal": 20,
        "asan": 20,
        "ubsan": 20,
        "reflectsan": 60,
        "fuzz": 10,
        "stress": 120,
    }
    expected_bonus = {
        "normal": 5,
        "asan": 5,
        "ubsan": 5,
        "reflectsan": 10,
        "fuzz": 3,
        "stress": 30,
    }
    check(select_tests.BUDGET_ROWS == expected_rows, "budget row table drift")
    check(select_tests.BUDGET_FLOORS == expected_floors, "budget floors drift")
    check(select_tests.BUDGET_CEILINGS == expected_ceilings, "budget ceilings drift")
    check(select_tests.PRIORITY_BUDGET_BONUS == expected_bonus, "priority bonus drift")
    check(select_tests.JOB_SETUP_MINUTES == 20, "job setup overhead drift")
    expected_timeout_phases = {
        "test": ["normal"],
        "arm64": ["normal"],
        "sanitize": [["asan", "ubsan"], ["reflectsan"]],
        "reflectsan": ["reflectsan"],
        "fuzz": ["fuzz"],
        "stress": ["stress"],
    }
    check(
        select_tests.JOB_TIMEOUT_PHASES == expected_timeout_phases,
        "job timeout phase table drift",
    )
    check(
        set(select_tests.BUDGET_KINDS)
        == {"normal", "asan", "ubsan", "reflectsan", "fuzz", "stress"},
        "budget kinds drift",
    )
    for kind in select_tests.BUDGET_KINDS:
        check(
            select_tests.BUDGET_FLOORS[kind] <= select_tests.BUDGET_CEILINGS[kind],
            f"{kind}: floor above ceiling",
        )
        for row_name, row_values in expected_rows.items():
            value = row_values[kind]
            if value == 0:
                check(row_name == "docs-only", f"{row_name}: unexpected zero {kind}")
            else:
                check(
                    select_tests.BUDGET_FLOORS[kind]
                    <= value
                    <= select_tests.BUDGET_CEILINGS[kind],
                    f"{row_name}: {kind}={value} outside bounds",
                )
            if row_name != "docs-only":
                check(
                    expected_rows[row_name][kind] + expected_bonus[kind]
                    <= expected_ceilings[kind],
                    f"{row_name}: priority bonus exceeds {kind} ceiling",
                )
    for kind, floor in expected_floors.items():
        ceiling = expected_ceilings[kind]
        check(select_tests.clamp_budget(kind, 0) == 0, f"{kind}: zero sentinel")
        check(select_tests.clamp_budget(kind, -5) == 0, f"{kind}: negative sentinel")
        check(
            select_tests.clamp_budget(kind, floor - 1) == floor,
            f"{kind}: below floor not clamped",
        )
        check(select_tests.clamp_budget(kind, floor) == floor, f"{kind}: exact floor")
        check(
            select_tests.clamp_budget(kind, ceiling) == ceiling,
            f"{kind}: exact ceiling",
        )
        check(
            select_tests.clamp_budget(kind, ceiling + 1) == ceiling,
            f"{kind}: above ceiling not clamped",
        )
        check(
            select_tests.clamp_budget(kind, 9999) == ceiling,
            f"{kind}: large value not clamped",
        )
    try:
        select_tests.clamp_budget("unknown", 10)
        check(False, "clamp_budget accepted unknown kind")
    except ValueError:
        check(True, "clamp_budget rejects unknown kind")

    # Path scope classification and precedence.
    scope_cases = {
        "docs/usage.md": "docs-only",
        "docs/usage/development.md": "docs-only",
        "README.md": "docs-only",
        "CHANGELOG.md": "docs-only",
        "NOTICE": "docs-only",
        "src/README.md": "docs-only",
        "src/engine/README.md": "docs-only",
        "src/formats/json/README.md": "docs-only",
        "src/simd/README.md": "docs-only",
        "benchmarks/README.md": "docs-only",
        "benchmarks/glaze_suite/ATTRIBUTION.md": "docs-only",
        "tests/README.md": "docs-only",
        "tests/framework/README.md": "docs-only",
        "examples/README.md": "docs-only",
        ".github/labels.json": "docs-only",
        ".github/dependabot.yml": "docs-only",
        ".github/ISSUE_TEMPLATE/bug.yml": "docs-only",
        ".github/workflows/ci.yml": "ci",
        "scripts/ci/select_tests.py": "ci",
        "scripts/ci/conformance_check.py": "ci",
        "scripts/tool.py": "tooling",
        "CMakeLists.txt": "build",
        "CMakePresets.json": "build",
        "requirements.txt": "build",
        "tests/CMakeLists.txt": "build",
        "tests/framework/test_harness.cpp": "build",
        "tests/framework/test_main.cpp": "build",
        "cmake/toolchains/aarch64-linux-gnu.cmake": "build",
        "benchmarks/bench_parse.cpp": "benchmark-only",
        "benchmarks/CMakeLists.txt": "benchmark-only",
        "tests/parser/test_parser.cpp": "tests",
        "tests/simd/test_simd.cpp": "tests",
        "examples/basic/dom.cpp": "examples",
        "src/reflect.cppm": "core",
        "src/engine/engine.cppm": "core",
        "src/engine/reflection.cppm": "core",
        "src/formats/json/scanner.cppm": "core",
        "src/formats/json/ondemand.cppm": "core",
        "src/formats/json/parser.cppm": "core",
        "src/formats/json/serializer.cppm": "core",
        "src/formats/json/stream.cppm": "core",
        "src/formats/json/patch.cppm": "core",
        "src/formats/json/clean.cppm": "core",
        "src/simd/simd.cppm": "core",
        "src/future_module.cppm": "core",
        "LICENSE.txt": "non-core",
        "unknown/file.txt": "non-core",
    }
    for path, expected_scope in sorted(scope_cases.items()):
        check(
            select_tests.scope_for_path(path) == expected_scope,
            f"scope_for_path({path!r}) != {expected_scope}",
        )
    check(select_tests.scope_for_path(select_tests.FULL) == "core", "full scope")
    scope_combinations = [
        (["docs/usage.md"], "docs-only"),
        (["docs/usage.md", "README.md"], "docs-only"),
        (["docs/usage.md", "benchmarks/README.md"], "docs-only"),
        (["tests/README.md"], "docs-only"),
        (["examples/README.md"], "docs-only"),
        (["tests/README.md", "docs/usage.md"], "docs-only"),
        (
            ["benchmarks/README.md", "docs/api/json/builder.md"],
            "docs-only",
        ),
        (
            ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
            "benchmark-only",
        ),
        (["docs/usage.md", "unknown/file.txt"], "non-core"),
        (["docs/usage.md", "benchmarks/bench_parse.cpp"], "benchmark-only"),
        (["docs/usage.md", "tests/parser/test_parser.cpp"], "tests"),
        (["docs/usage.md", "examples/basic/dom.cpp"], "examples"),
        (["tests/README.md", "tests/parser/test_parser.cpp"], "tests"),
        (["examples/README.md", "examples/basic/dom.cpp"], "examples"),
        (["docs/usage.md", ".github/workflows/ci.yml"], "ci"),
        (["docs/usage.md", "scripts/ci/select_tests.py"], "ci"),
        ([".github/workflows/ci.yml", "scripts/tool.py"], "tooling"),
        (["docs/usage.md", "CMakeLists.txt"], "build"),
        (["tests/parser/test_parser.cpp", "src/formats/json/parser.cppm"], "core"),
        ([".github/workflows/ci.yml", "src/engine/engine.cppm"], "core"),
        ([], "core"),
        (["__all__"], "core"),
    ]
    for paths, expected_scope in scope_combinations:
        check(
            select_tests.changed_scope(paths) == expected_scope,
            f"changed_scope({paths!r}) != {expected_scope}",
        )

    def parsed_budgets(result: dict[str, str]) -> dict[str, int]:
        return json.loads(result["budgets"])

    def parsed_timeouts(result: dict[str, str]) -> dict[str, int]:
        return json.loads(result["job_timeout_minutes"])

    def expected_timeouts(budgets: dict[str, int]) -> dict[str, int]:
        return {
            "test": budgets["normal"] + 20,
            "arm64": budgets["normal"] + 20,
            "sanitize": (
                max(budgets["asan"], budgets["ubsan"])
                + budgets["reflectsan"]
                + 40
            ),
            "reflectsan": budgets["reflectsan"] + 20,
            "fuzz": budgets["fuzz"] + 20,
            "stress": budgets["stress"] + 20,
        }

    def expect_budget_plan(
        changed: list[str],
        label_input: list[str] | None,
        scope: str,
        selection: str,
        row: str,
        expected_budget: dict[str, int],
        why: str,
    ) -> dict[str, str]:
        result = run_selector(changed, label_list=label_input)
        check(result.get("scope") == scope, f"{why}: scope {result.get('scope')!r}")
        check(result.get("selection") == selection, f"{why}: selection {result.get('selection')!r}")
        check(result.get("budget_row") == row, f"{why}: row {result.get('budget_row')!r}")
        check(parsed_budgets(result) == expected_budget, f"{why}: budgets {result.get('budgets')!r}")
        for kind in select_tests.BUDGET_KINDS:
            check(
                result.get(f"budget_{kind}") == str(expected_budget[kind]),
                f"{why}: budget_{kind} mismatch",
            )
            check(
                expected_budget[kind] == 0
                or select_tests.BUDGET_FLOORS[kind]
                <= expected_budget[kind]
                <= select_tests.BUDGET_CEILINGS[kind],
                f"{why}: {kind} budget out of bounds",
            )
        timeouts = parsed_timeouts(result)
        expected_job_timeouts = expected_timeouts(expected_budget)
        check(timeouts == expected_job_timeouts, f"{why}: job timeouts {timeouts!r}")
        for job, minutes in expected_job_timeouts.items():
            check(
                result.get(f"job_timeout_{job}") == str(minutes),
                f"{why}: job_timeout_{job} mismatch",
            )
        budget_bits = " ".join(
            f"{kind}={expected_budget[kind]}m" for kind in select_tests.BUDGET_KINDS
        )
        expected_summary = (
            f"budgets: {budget_bits} (scope={scope}, selection={selection}, row={row})"
        )
        check(
            expected_summary in result.get("summary", ""),
            f"{why}: summary missing {expected_summary!r}: {result.get('summary')!r}",
        )
        check(
            "scope=" + scope in result.get("budget_reasons", ""),
            f"{why}: reasons missing scope",
        )
        check(
            "selection=" + selection in result.get("budget_reasons", ""),
            f"{why}: reasons missing selection",
        )
        check("\n" not in result.get("budget_reasons", ""), f"{why}: multiline reasons")
        return result

    # Docs-only and docs-only with inactive or fuzz-only labels.
    docs_budget = expect_budget_plan(
        ["docs/usage.md"],
        None,
        "docs-only",
        "targeted",
        "docs-only",
        expected_rows["docs-only"],
        "docs-only budget",
    )
    check(
        "no build tests selected" in docs_budget["budget_reasons"],
        f"docs-only reason missing: {docs_budget['budget_reasons']!r}",
    )
    check(
        docs_budget["summary"].startswith("style and architecture check only (1 doc files)"),
        f"docs-only summary prefix changed: {docs_budget['summary']!r}",
    )
    check(
        docs_budget["budget_reasons"]
        == "scope=docs-only; selection=targeted; no build tests selected",
        f"docs-only reasons formatting: {docs_budget['budget_reasons']!r}",
    )
    benchmark_docs_budget = expect_budget_plan(
        ["benchmarks/README.md"],
        None,
        "docs-only",
        "targeted",
        "docs-only",
        expected_rows["docs-only"],
        "benchmark markdown docs budget",
    )
    check(
        benchmark_docs_budget["run_build"] == "false",
        "benchmark markdown must not build",
    )
    check(
        benchmark_docs_budget["labels"] == "",
        f"benchmark markdown labels: {benchmark_docs_budget['labels']!r}",
    )
    check(
        parsed_budgets(benchmark_docs_budget)["asan"] == 0
        and parsed_budgets(benchmark_docs_budget)["ubsan"] == 0,
        "benchmark markdown must not allocate sanitizer budget",
    )
    benchmark_docs_mixed_budget = expect_budget_plan(
        [
            "benchmarks/README.md",
            "docs/api/json/builder.md",
            "docs/api/json/serializer.md",
            "docs/usage/patch.md",
        ],
        None,
        "docs-only",
        "targeted",
        "docs-only",
        expected_rows["docs-only"],
        "benchmark markdown mixed with JSON docs budget",
    )
    check(
        benchmark_docs_mixed_budget["run_build"] == "false",
        "benchmark markdown mixed with JSON docs must not build",
    )
    check(
        benchmark_docs_mixed_budget["labels"] == "",
        f"benchmark markdown mixed labels: {benchmark_docs_mixed_budget['labels']!r}",
    )
    check(
        parsed_budgets(benchmark_docs_mixed_budget)["asan"] == 0
        and parsed_budgets(benchmark_docs_mixed_budget)["ubsan"] == 0,
        "benchmark markdown mixed with JSON docs must not allocate sanitizer budget",
    )
    docs_high = run_selector(["docs/usage.md"], label_list=["priority: critical"])
    check(parsed_budgets(docs_high) == expected_rows["docs-only"], "inactive docs priority must stay zero")
    check(
        "adds bonus minutes" not in docs_high["budget_reasons"],
        f"inactive docs priority got bonus: {docs_high['budget_reasons']!r}",
    )
    docs_fuzz = run_selector(["docs/usage.md"], label_list=["needs fuzzing"])
    check(docs_fuzz["run_build"] == "false", "docs needs fuzzing must not build")
    check(
        parsed_budgets(docs_fuzz)
        == {
            "normal": 0,
            "asan": 0,
            "ubsan": 0,
            "reflectsan": 0,
            "fuzz": 2,
            "stress": 0,
        },
        f"docs needs fuzzing budgets: {docs_fuzz['budgets']!r}",
    )
    check(
        "fuzzing label activates fuzz budget" in docs_fuzz["budget_reasons"],
        f"docs fuzz reason missing: {docs_fuzz['budget_reasons']!r}",
    )
    check(parsed_timeouts(docs_fuzz)["fuzz"] == 22, "docs fuzz timeout")
    docs_fuzz_high = run_selector(
        ["docs/usage.md"], label_list=["needs fuzzing", "priority: high"]
    )
    check(parsed_budgets(docs_fuzz_high)["fuzz"] == 5, "docs fuzz priority bonus")
    check(parsed_budgets(docs_fuzz_high)["normal"] == 0, "docs fuzz priority must not activate build")
    check(parsed_timeouts(docs_fuzz_high)["fuzz"] == 25, "docs fuzz priority timeout")
    check(
        "priority=high adds bonus minutes" in docs_fuzz_high["budget_reasons"],
        "docs fuzz priority reason missing",
    )

    # Benchmark-only, tests, examples, and narrow label-driven plans.
    bench_budget = expect_budget_plan(
        ["benchmarks/bench_parse.cpp"],
        None,
        "benchmark-only",
        "targeted",
        "benchmark-only",
        expected_rows["benchmark-only"],
        "benchmark-only budget",
    )
    check(
        "benchmark-only change" in bench_budget["budget_reasons"],
        "benchmark-only reason missing",
    )
    benchmark_docs_and_code_budget = expect_budget_plan(
        ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
        None,
        "benchmark-only",
        "targeted",
        "benchmark-only",
        expected_rows["benchmark-only"],
        "benchmark markdown plus code budget",
    )
    check(
        benchmark_docs_and_code_budget["run_build"] == "true",
        "benchmark markdown plus code must still build",
    )
    bench_labeled = expect_budget_plan(
        ["benchmarks/bench_parse.cpp"],
        ["needs benchmark"],
        "benchmark-only",
        "targeted",
        "benchmark-only",
        expected_rows["benchmark-only"],
        "benchmark-only with needs benchmark",
    )
    check(
        "label selections: perf_dom, perf_simd, perf_typed"
        in bench_labeled["budget_reasons"],
        f"benchmark label reason missing: {bench_labeled['budget_reasons']!r}",
    )
    tests_budget = expect_budget_plan(
        ["tests/parser/test_parser.cpp"],
        None,
        "tests",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "tests targeted budget",
    )
    check(
        "targeted tests change" in tests_budget["budget_reasons"],
        "tests targeted reason missing",
    )
    examples_budget = expect_budget_plan(
        ["examples/basic/dom.cpp"],
        None,
        "examples",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "examples targeted budget",
    )
    check(
        "targeted examples change" in examples_budget["budget_reasons"],
        "examples targeted reason missing",
    )
    narrow_budget = expect_budget_plan(
        ["docs/usage.md"],
        ["area: parser"],
        "docs-only",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "narrow area label budget",
    )
    check(
        "label-driven targeted build" in narrow_budget["budget_reasons"],
        "label-driven targeted reason missing",
    )
    check(
        "label selections: lexer, parser" in narrow_budget["budget_reasons"],
        "narrow area label selection reason missing",
    )
    tooling_labeled = expect_budget_plan(
        ["scripts/tool.py"],
        ["area: parser"],
        "tooling",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "tooling label targeted budget",
    )
    check(
        "targeted non-core change" in tooling_labeled["budget_reasons"],
        "tooling targeted reason missing",
    )
    perf_docs = run_selector(
        ["docs/usage.md"], label_list=["area: performance"]
    )
    check(perf_docs["run_benchmarks"] == "true", "area performance benchmark hint")
    check(parsed_budgets(perf_docs) == expected_rows["targeted"], "area performance docs budget")
    check(perf_docs["budget_row"] == "targeted", "area performance docs row")
    benchmark_docs = expect_budget_plan(
        ["docs/usage.md"],
        ["needs benchmark"],
        "docs-only",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "docs needs benchmark targeted budget",
    )
    check(benchmark_docs["run_benchmarks"] == "true", "needs benchmark docs hint")
    reflectsan_docs = expect_budget_plan(
        ["docs/usage.md"],
        ["needs reflectsan"],
        "docs-only",
        "targeted",
        "targeted",
        expected_rows["targeted"],
        "docs needs reflectsan targeted budget",
    )
    check(reflectsan_docs["run_build"] == "true", "needs reflectsan docs build")
    check(
        int(reflectsan_docs["budget_reflectsan"]) > 0,
        f"needs reflectsan docs budget: {reflectsan_docs['budget_reflectsan']!r}",
    )
    check(
        parsed_timeouts(reflectsan_docs)["reflectsan"] > 20,
        f"needs reflectsan docs timeout: {reflectsan_docs['job_timeout_reflectsan']!r}",
    )

    # Core targeted, core full, build full, and CI/tooling full budgets.
    for core_path in (
        "src/engine/reflection.cppm",
        "src/formats/json/scanner.cppm",
        "src/formats/json/ondemand.cppm",
        "src/formats/json/parser.cppm",
        "src/formats/json/serializer.cppm",
        "src/formats/json/stream.cppm",
        "src/formats/json/patch.cppm",
        "src/formats/json/clean.cppm",
        "src/simd/simd.cppm",
    ):
        expect_budget_plan(
            [core_path],
            None,
            "core",
            "targeted",
            "core-targeted",
            expected_rows["core-targeted"],
            f"core targeted {core_path}",
        )
    for core_full_path in (
        "src/reflect.cppm",
        "src/engine/engine.cppm",
        "src/future_module.cppm",
    ):
        full_core = expect_budget_plan(
            [core_full_path],
            None,
            "core",
            "full",
            "full-core-build",
            expected_rows["full-core-build"],
            f"core full {core_full_path}",
        )
        check(
            "full selection" in full_core["budget_reasons"],
            f"{core_full_path}: full selection reason missing",
        )
    for build_path in (
        "CMakeLists.txt",
        "CMakePresets.json",
        "requirements.txt",
        "tests/CMakeLists.txt",
        "tests/framework/test_harness.cpp",
    ):
        expect_budget_plan(
            [build_path],
            None,
            "build",
            "full",
            "full-core-build",
            expected_rows["full-core-build"],
            f"build full {build_path}",
        )
    for ci_path in (".github/workflows/ci.yml", "scripts/ci/select_tests.py"):
        ci_budget = expect_budget_plan(
            [ci_path],
            None,
            "ci",
            "full",
            "ci-tooling-full",
            expected_rows["ci-tooling-full"],
            f"ci full {ci_path}",
        )
        check(
            "full selection for CI or tooling change" in ci_budget["budget_reasons"],
            f"{ci_path}: ci full reason missing",
        )
        check(
            parsed_timeouts(ci_budget)["reflectsan"] == 60,
            f"{ci_path}: CI/tooling ReflectSan timeout must be 60 minutes: "
            f"{ci_budget.get('job_timeout_reflectsan')!r}",
        )
    tooling_full = expect_budget_plan(
        ["scripts/tool.py"],
        ["needs tests"],
        "tooling",
        "full",
        "ci-tooling-full",
        expected_rows["ci-tooling-full"],
        "tooling full via needs tests",
    )
    check(
        "label triggers: needs tests" in tooling_full["budget_reasons"],
        "tooling full label trigger reason missing",
    )
    docs_full = expect_budget_plan(
        ["docs/usage.md"],
        ["needs tests"],
        "docs-only",
        "full",
        "full-core-build",
        expected_rows["full-core-build"],
        "docs full via needs tests",
    )
    check(
        "label triggers: needs tests" in docs_full["budget_reasons"],
        "docs full label trigger reason missing",
    )
    for label_name in ("type: breaking", "type: build", "regression", "area: build"):
        labeled_full = run_selector(["docs/usage.md"], label_list=[label_name])
        check(labeled_full["budget_row"] == "full-core-build", f"{label_name}: full budget row")
        check(parsed_budgets(labeled_full) == expected_rows["full-core-build"], f"{label_name}: full budgets")
    unknown_test_path = run_selector(["tests/misc/test_unknown.cpp"])
    check(unknown_test_path["budget_row"] == "full-core-build", "unknown test full row")
    check(parsed_budgets(unknown_test_path) == expected_rows["full-core-build"], "unknown test full budgets")

    # Combined path precedence budgets.
    expect_budget_plan(
        ["docs/usage.md", "src/formats/json/patch.cppm"],
        None,
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "docs plus core path",
    )
    expect_budget_plan(
        ["docs/usage.md", "benchmarks/bench_parse.cpp"],
        None,
        "benchmark-only",
        "targeted",
        "benchmark-only",
        expected_rows["benchmark-only"],
        "docs plus benchmark path",
    )
    expect_budget_plan(
        ["docs/usage.md", ".github/workflows/ci.yml"],
        None,
        "ci",
        "full",
        "ci-tooling-full",
        expected_rows["ci-tooling-full"],
        "docs plus ci path",
    )

    # Priority bonuses and conflicts.
    def with_bonus(row_name: str) -> dict[str, int]:
        return {
            kind: expected_rows[row_name][kind] + expected_bonus[kind]
            for kind in select_tests.BUDGET_KINDS
        }

    for priority_label in ("priority: high", "priority: critical"):
        priority_name = priority_label.split(": ", 1)[1]
        result = expect_budget_plan(
            ["src/formats/json/patch.cppm"],
            [priority_label],
            "core",
            "targeted",
            "core-targeted",
            with_bonus("core-targeted"),
            f"core targeted {priority_label}",
        )
        check(result["priority"] == priority_name, f"{priority_label}: priority output")
        check(
            f"priority={priority_name} adds bonus minutes" in result["budget_reasons"],
            f"{priority_label}: budget reason missing",
        )
    expect_budget_plan(
        ["src/reflect.cppm"],
        ["priority: critical"],
        "core",
        "full",
        "full-core-build",
        with_bonus("full-core-build"),
        "core full critical priority",
    )
    expect_budget_plan(
        [".github/workflows/ci.yml"],
        ["priority: high"],
        "ci",
        "full",
        "ci-tooling-full",
        with_bonus("ci-tooling-full"),
        "ci full high priority",
    )
    expect_budget_plan(
        ["benchmarks/bench_parse.cpp"],
        ["priority: high"],
        "benchmark-only",
        "targeted",
        "benchmark-only",
        with_bonus("benchmark-only"),
        "benchmark high priority",
    )
    expect_budget_plan(
        ["tests/parser/test_parser.cpp"],
        ["priority: high"],
        "tests",
        "targeted",
        "targeted",
        with_bonus("targeted"),
        "tests high priority",
    )
    for priority_label in ("priority: medium", "priority: low", "priority: backlog"):
        result = run_selector(
            ["src/formats/json/patch.cppm"], label_list=[priority_label]
        )
        check(parsed_budgets(result) == expected_rows["core-targeted"], f"{priority_label}: no bonus")
        check("adds bonus minutes" not in result["budget_reasons"], f"{priority_label}: unexpected bonus reason")
    conflict = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["priority: low", "priority: critical", "priority: high"],
        "core",
        "targeted",
        "core-targeted",
        with_bonus("core-targeted"),
        "priority conflict highest wins",
    )
    check(conflict["priority"] == "critical", "priority conflict selected critical")
    check("priority conflict" in conflict["label_notes"], "priority conflict note missing")
    docs_conflict = run_selector(
        ["docs/usage.md"],
        label_list=["priority: low", "priority: critical", "priority: high"],
    )
    check(parsed_budgets(docs_conflict) == expected_rows["docs-only"], "docs priority conflict zero")
    check("priority conflict" in docs_conflict["label_notes"], "docs priority conflict note")

    # Compiler and platform hints are reported but do not change test budgets.
    hint_result = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["compiler: msvc", "platform: macos", "platform: windows"],
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "compiler and platform hints",
    )
    check(
        "compiler hints do not change budgets: gcc,clang,msvc"
        in hint_result["budget_reasons"],
        f"compiler hint reason missing: {hint_result['budget_reasons']!r}",
    )
    check(
        "platform hints do not change budgets: linux,macos,windows"
        in hint_result["budget_reasons"],
        f"platform hint reason missing: {hint_result['budget_reasons']!r}",
    )
    combined_hint_priority = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["compiler: msvc", "platform: macos", "priority: high"],
        "core",
        "targeted",
        "core-targeted",
        with_bonus("core-targeted"),
        "hints plus priority bonus",
    )
    check(
        "compiler hints do not change budgets: gcc,clang,msvc"
        in combined_hint_priority["budget_reasons"],
        "combined hint reason missing",
    )
    check(
        "priority=high adds bonus minutes" in combined_hint_priority["budget_reasons"],
        "combined priority reason missing",
    )

    # Fuzzing and hold-merge labels keep active budgets and selection.
    core_fuzz = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["needs fuzzing"],
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "core targeted needs fuzzing",
    )
    check(core_fuzz["run_fuzzing"] == "true", "needs fuzzing flag")
    check(
        "fuzzing label requested; fuzz budget from scope row"
        in core_fuzz["budget_reasons"],
        "fuzzing requested reason missing",
    )
    hold_core = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["do not merge", "merge when green"],
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "hold merge must not zero budgets",
    )
    check(hold_core["hold_merge"] == "true", "hold merge flag")
    check(hold_core["run_build"] == "true", "hold merge must not skip build")
    merge_conflict_core = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["merge: squash", "merge: rebase"],
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "merge conflict must not zero budgets",
    )
    check(merge_conflict_core["merge_policy"] == "conflict", "merge conflict policy")

    # Unknown labels are ignored without changing scope, selection, or budgets.
    unknown_budget = expect_budget_plan(
        ["src/formats/json/patch.cppm"],
        ["foo", "area: nonexistent", "priority: urgent", "compiler: unknown", "platform: unknown"],
        "core",
        "targeted",
        "core-targeted",
        expected_rows["core-targeted"],
        "unknown labels core budget",
    )
    check("unknown labels ignored:" in unknown_budget["label_notes"], "unknown label note missing")
    check("adds bonus minutes" not in unknown_budget["budget_reasons"], "unknown priority got bonus")
    check("compiler hints do not change budgets" not in unknown_budget["budget_reasons"], "unknown compiler hint applied")
    check("platform hints do not change budgets" not in unknown_budget["budget_reasons"], "unknown platform hint applied")
    unknown_docs = expect_budget_plan(
        ["docs/usage.md"],
        ["unknown-label"],
        "docs-only",
        "targeted",
        "docs-only",
        expected_rows["docs-only"],
        "unknown labels docs budget",
    )
    check(unknown_docs["run_build"] == "false", "unknown label docs must not build")

    # Output formatting and JSON shapes are stable across plans.
    check(
        set(parsed_budgets(docs_budget)) == set(select_tests.BUDGET_KINDS),
        "budgets JSON keys",
    )
    check(
        set(parsed_timeouts(docs_budget))
        == {"test", "arm64", "sanitize", "reflectsan", "fuzz", "stress"},
        "job_timeout_minutes JSON keys",
    )
    for kind in select_tests.BUDGET_KINDS:
        check(
            parsed_budgets(core_fuzz)[kind]
            == int(core_fuzz[f"budget_{kind}"]),
            f"{kind}: flat budget output mismatch",
        )
    for job, minutes in parsed_timeouts(core_fuzz).items():
        check(
            minutes == int(core_fuzz[f"job_timeout_{job}"]),
            f"{job}: flat timeout output mismatch",
        )
    check(
        "budgets: normal=10m asan=15m ubsan=15m reflectsan=30m fuzz=5m stress=45m"
        in core_fuzz["summary"],
        f"core summary budget formatting: {core_fuzz['summary']!r}",
    )
    check(
        "scope=core, selection=targeted, row=core-targeted"
        in core_fuzz["summary"],
        f"core summary scope formatting: {core_fuzz['summary']!r}",
    )

    # Combined selector, manifest, auto-label, and gate budget model parity.
    manifest = ci_gate.load_manifest(ROOT / ".github" / "ci_manifest.json")
    for mapping_name, selector_map, manifest_map in (
        (
            "area_suites",
            select_tests.AREA_LABEL_TESTS,
            manifest["labels"]["area_suites"],
        ),
        (
            "type_suites",
            select_tests.TYPE_LABEL_TESTS,
            manifest["labels"]["type_suites"],
        ),
        (
            "suite_labels",
            select_tests.SPECIAL_LABEL_TESTS,
            manifest["labels"].get("suite_labels", {}),
        ),
        (
            "format_suites",
            select_tests.FORMAT_LABEL_TESTS,
            manifest["labels"]["format_suites"],
        ),
    ):
        check(
            set(selector_map) == set(manifest_map),
            f"label parity {mapping_name}: selector labels {sorted(selector_map)} "
            f"!= manifest {sorted(manifest_map)}",
        )
        for label_name in sorted(set(selector_map) | set(manifest_map)):
            selector_suites = set(selector_map.get(label_name, ()))
            manifest_suites = set(manifest_map.get(label_name, ()))
            check(
                selector_suites == manifest_suites,
                f"label parity {mapping_name}[{label_name!r}]: selector "
                f"{sorted(selector_suites)} != manifest {sorted(manifest_suites)}",
            )
    check(
        set(select_tests.BENCHMARK_HINT_LABELS)
        == set(manifest["labels"]["performance_triggers"]),
        f"label parity benchmark hints: selector "
        f"{sorted(select_tests.BENCHMARK_HINT_LABELS)} != manifest "
        f"{sorted(manifest['labels']['performance_triggers'])}",
    )
    check(
        set(select_tests.FORMAT_CONTRACT_SUITES)
        == set(manifest["labels"]["engine_contract_suites"]),
        f"format contract suites parity: selector "
        f"{sorted(select_tests.FORMAT_CONTRACT_SUITES)} != manifest "
        f"{sorted(manifest['labels']['engine_contract_suites'])}",
    )
    check(
        set(select_tests.ENGINE_CONTRACT_PATHS)
        == set(manifest["labels"]["engine_contract_paths"]),
        f"engine contract paths parity: selector "
        f"{sorted(select_tests.ENGINE_CONTRACT_PATHS)} != manifest "
        f"{sorted(manifest['labels']['engine_contract_paths'])}",
    )
    parity_catalog = auto_label.load_catalog(ROOT / ".github" / "labels.json")
    for path in ("tests/README.md", "examples/README.md"):
        build, raw_labels = select_tests.labels_for_file(path)
        check(not build, f"{path}: markdown documentation must not build")
        check(raw_labels == set(), f"{path}: markdown documentation raw labels")
        plan = ci_gate.compute_plan(manifest, [path], [], event="pull_request")
        check(plan["run_build"] is False, f"{path}: manifest must not build")
        check(plan["full"] is False, f"{path}: manifest must not select full")
        check(plan["selection"] == "none", f"{path}: manifest selection is none")
        check(plan["scope"] == "docs-only", f"{path}: manifest docs-only scope")
        check(plan["suites"] == [], f"{path}: manifest docs-only suites")
        expected_budget = ci_gate.compute_expected_budget(manifest, plan)
        check(
            all(value == 0 for value in expected_budget["budgets"].values()),
            f"{path}: manifest docs-only budgets: {expected_budget['budgets']}",
        )
        check(
            auto_label.compute_labels([path], set(), parity_catalog)
            == ["area: docs", "type: docs"],
            f"{path}: auto-label docs parity",
        )
    gate_cases = [
        (["docs/usage.md"], [], "docs-only default"),
        (["README.md"], [], "README docs"),
        (["CHANGELOG.md"], [], "markdown suffix scope"),
        (["src/README.md"], [], "src markdown docs scope"),
        (["src/simd/README.md"], [], "src nested markdown docs scope"),
        (["NOTICE"], [], "NOTICE docs"),
        ([".github/labels.json"], [], "label catalog docs scope"),
        ([".github/dependabot.yml"], [], "dependabot docs scope"),
        ([".github/ISSUE_TEMPLATE/bug.yml"], [], "issue template docs"),
        ([".github/workflows/ci.yml"], [], "workflow full trigger"),
        (["scripts/ci/select_tests.py"], [], "CI script full trigger"),
        (["scripts/tool.py"], [], "tooling non-build scope"),
        ([".github/ci_manifest.json"], [], "manifest full trigger"),
        (["cmake/toolchains/aarch64-linux-gnu.cmake"], [], "cmake full trigger"),
        (["CMakeLists.txt"], [], "build full trigger"),
        (["tests/framework/new_helper.cpp"], [], "new framework build scope"),
        (["tests/framework/test_harness.cpp"], [], "framework build scope"),
        (["benchmarks/bench_parse.cpp"], [], "benchmark scope"),
        (["benchmarks/README.md"], [], "benchmark markdown scope"),
        (
            ["benchmarks/README.md", "docs/api/json/builder.md"],
            [],
            "benchmark markdown with JSON docs scope",
        ),
        (
            ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
            [],
            "benchmark markdown plus code scope",
        ),
        (["tests/parser/test_parser.cpp"], [], "tests targeted scope"),
        (["tests/README.md"], [], "tests markdown docs scope"),
        (["examples/basic/dom.cpp"], [], "examples targeted scope"),
        (["src/formats/json/json.cppm"], [], "json umbrella module"),
        (["examples/README.md"], [], "examples markdown docs scope"),
        (
            ["tests/README.md", "tests/parser/test_parser.cpp"],
            [],
            "tests markdown plus code scope",
        ),
        (
            ["examples/README.md", "examples/basic/dom.cpp"],
            [],
            "examples markdown plus code scope",
        ),
        (["src/formats/json/parser.cppm"], [], "core targeted scope"),
        (["src/formats/json/pointer.cppm"], [], "pointer module targeted core scope"),
        (["tests/pointer/test_pointer.cpp"], [], "pointer test targeted scope"),
        (["src/formats/json/dom.cppm"], [], "dom module targeted core scope"),
        (["tests/dom/test_dom.cpp"], [], "dom test targeted scope"),
        (["unknown/file.txt"], [], "unknown non-core scope"),
        (["docs/usage.md"], ["needs tests"], "docs label full"),
        (["docs/usage.md"], ["priority: high"], "docs inactive priority"),
        (["docs/usage.md"], ["needs fuzzing"], "docs fuzzing budget"),
        (
            ["docs/usage.md"],
            ["needs fuzzing", "priority: critical"],
            "docs fuzzing priority bonus",
        ),
        (["docs/usage.md"], ["area: parser"], "docs label-driven targeted build"),
        (["docs/usage.md"], ["format: json"], "docs format json label"),
        (
            ["docs/usage.md"],
            ["format: test-frontend"],
            "docs format test-frontend label",
        ),
        (
            ["docs/usage.md"],
            ["format: json", "format: test-frontend"],
            "docs format label combination",
        ),
        (["docs/usage.md"], ["needs benchmark"], "docs needs benchmark"),
        (["docs/usage.md"], ["area: performance"], "docs area performance"),
        (["docs/usage.md"], ["type: performance"], "docs type performance"),
        (["docs/usage.md"], ["needs reflectsan"], "docs needs reflectsan"),
        (["src/formats/json/parser.cppm"], ["priority: high"], "core priority bonus"),
        (["src/formats/json/parser.cppm"], ["priority: medium"], "core no priority bonus"),
        (
            ["src/formats/json/parser.cppm"],
            ["compiler: msvc", "platform: macos"],
            "compiler and platform hints",
        ),
        (
            ["src/engine/format.cppm"],
            [],
            "format module targeted core",
        ),
        (
            ["src/format/format.cppm"],
            [],
            "unified format contract all format suites",
        ),
        (["scripts/tool.py"], ["needs fuzzing"], "tooling fuzzing non-build"),
        (["src/formats/json/parser.cppm"], ["do not merge"], "hold merge keeps budget"),
    ]
    for changed_paths, label_list, why in gate_cases:
        result = run_selector(changed_paths, label_list=label_list)
        plan = ci_gate.compute_plan(
            manifest, changed_paths, label_list, event="pull_request"
        )
        expected = ci_gate.compute_expected_budget(manifest, plan)
        check(
            result.get("scope") == expected["scope"],
            f"{why}: selector scope {result.get('scope')!r} != {expected['scope']!r}",
        )
        check(
            result.get("selection") == expected["selection"],
            f"{why}: selector selection {result.get('selection')!r} != {expected['selection']!r}",
        )
        check(
            result.get("budget_row") == expected["budget_row"],
            f"{why}: selector row {result.get('budget_row')!r} != {expected['budget_row']!r}",
        )
        check(
            json.loads(result.get("budgets", "{}")) == expected["budgets"],
            f"{why}: selector budgets {result.get('budgets')!r} != {expected['budgets']!r}",
        )
        check(
            json.loads(result.get("job_timeout_minutes", "{}"))
            == expected["job_timeout_minutes"],
            f"{why}: selector timeouts {result.get('job_timeout_minutes')!r} != {expected['job_timeout_minutes']!r}",
        )
        check(
            result.get("run_build") == ("true" if plan["run_build"] else "false"),
            f"{why}: selector run_build {result.get('run_build')!r} != manifest {plan['run_build']!r}",
        )
        check(
            (result.get("run_benchmarks") == "true") == bool(plan.get("run_benchmarks")),
            f"{why}: selector run_benchmarks {result.get('run_benchmarks')!r} "
            f"!= manifest {plan.get('run_benchmarks')!r}",
        )
        if why in {"workflow full trigger", "manifest full trigger", "cmake full trigger"}:
            check(result.get("labels") == "__all__", f"{why}: expected full suite")

    benchmark_docs_plan = ci_gate.compute_plan(
        manifest,
        ["benchmarks/README.md", "docs/api/json/builder.md"],
        [],
        event="pull_request",
    )
    check(
        benchmark_docs_plan["run_build"] is False,
        "benchmark markdown gate plan must not build",
    )
    check(
        benchmark_docs_plan["full"] is False,
        "benchmark markdown gate plan must be targeted",
    )
    check(
        benchmark_docs_plan["scope"] == "docs-only",
        f"benchmark markdown gate scope: {benchmark_docs_plan['scope']!r}",
    )
    benchmark_docs_expected = ci_gate.compute_expected_budget(
        manifest, benchmark_docs_plan
    )
    check(
        benchmark_docs_expected["budget_row"] == "docs-only",
        "benchmark markdown gate budget row",
    )
    check(
        all(value == 0 for value in benchmark_docs_expected["budgets"].values()),
        f"benchmark markdown gate budgets: {benchmark_docs_expected['budgets']!r}",
    )
    benchmark_code_plan = ci_gate.compute_plan(
        manifest,
        ["benchmarks/README.md", "benchmarks/bench_parse.cpp"],
        [],
        event="pull_request",
    )
    check(benchmark_code_plan["run_build"] is True, "benchmark code gate plan builds")
    check(benchmark_code_plan["full"] is False, "benchmark code gate plan targeted")
    check(
        benchmark_code_plan["scope"] == "benchmark-only",
        f"benchmark code gate scope: {benchmark_code_plan['scope']!r}",
    )
    check(
        set(benchmark_code_plan["suites"]) == {"style", "architecture"},
        f"benchmark code gate suites: {sorted(benchmark_code_plan['suites'])}",
    )

    # Sanitize surfaces must stay targeted in both the selector and the
    # manifest planner; a full-suite mismatch makes the gate reject targeted
    # sanitize plans.
    sanitize_paths = {
        "src/sanitize/core.cppm": "core",
        "runtime/reflectsan_rt.cpp": "non-core",
        "runtime/reflectsan_rt.h": "non-core",
        "tools/reflectsan/reflectsan.cpp": "non-core",
        "tools/reflectsan/reflectsan.cppm": "non-core",
        "tools/reflectsan/test_reflectsan.cpp": "non-core",
        "tools/reflectsan_plugin/CMakeLists.txt": "non-core",
        "tools/reflectsan_plugin/reflectsan_pass.cpp": "non-core",
        "tools/reflectsan_plugin/runtime/reflectsan_plugin_rt.cpp": "non-core",
        "tools/reflectsan_plugin/tests/check_plugin.py": "non-core",
        "tools/reflectsan_plugin/tests/fixture.cpp": "non-core",
        "tools/CMakeLists.txt": "non-core",
        "tests/sanitize/test_sanitize.cpp": "tests",
        "tests/sanitize/test_report_limits.cpp": "tests",
        "tests/sanitize/test_runtime.cpp": "tests",
        "tests/sanitize/test_shadow.cpp": "tests",
        "tests/sanitize/test_witness.cpp": "tests",
        "tests/sanitize/reflectsan_rt_c_test.c": "tests",
        "tests/sanitize/reflectsan_rt_parity.cpp": "tests",
    }
    for path, expected_scope in sorted(sanitize_paths.items()):
        result = run_selector([path])
        plan = ci_gate.compute_plan(
            manifest,
            [path],
            [],
            event="pull_request",
        )
        check(result.get("run_build") == "true", f"{path}: expected run_build=true")
        check(result.get("labels") != "__all__", f"{path}: sanitize path must be targeted")
        check(plan["full"] is False, f"{path}: manifest plan must be targeted")
        check(plan["run_build"] is True, f"{path}: manifest plan must build")
        check(plan["scope"] == expected_scope, f"{path}: scope {plan['scope']!r}")
        output_labels = set(result.get("labels", "").split("|")) if result.get("labels") else set()
        check(
            set(plan["suites"]) == output_labels,
            f"{path}: manifest suites {sorted(plan['suites'])} != selector {sorted(output_labels)}",
        )
        expected_budget = ci_gate.compute_expected_budget(manifest, plan)
        check(
            result.get("scope") == expected_budget["scope"],
            f"{path}: selector scope {result.get('scope')!r}",
        )
        check(
            result.get("selection") == expected_budget["selection"],
            f"{path}: selector selection {result.get('selection')!r}",
        )
        check(
            result.get("budget_row") == expected_budget["budget_row"],
            f"{path}: selector row {result.get('budget_row')!r}",
        )
        check(
            json.loads(result.get("budgets", "{}")) == expected_budget["budgets"],
            f"{path}: selector budgets {result.get('budgets')!r}",
        )
        check(
            json.loads(result.get("job_timeout_minutes", "{}"))
            == expected_budget["job_timeout_minutes"],
            f"{path}: selector timeouts {result.get('job_timeout_minutes')!r}",
        )

    # Selector and manifest path rules must agree on build, full, and scope
    # plans for every tracked file and every manifest path rule.
    def selector_plan_for(path: str) -> dict[str, object]:
        build, raw_labels = select_tests.labels_for_file(path)
        full = select_tests.FULL in raw_labels
        run_build = build or full
        if full:
            suites: set[str] = set()
        elif run_build:
            selected = set(raw_labels) | {"style", "architecture"}
            suites = set()
            for label in selected:
                suites |= select_tests.dependencies(label)
        else:
            suites = set()
        return {
            "run_build": run_build,
            "full": full,
            "scope": select_tests.changed_scope([path]),
            "suites": suites,
        }

    tracked = subprocess.check_output(
        ["git", "-C", str(ROOT), "ls-files", "-z"], text=True
    ).split("\0")
    parity_probes = {path for path in tracked if path}
    for rule in manifest["paths"]:
        if "exact" in rule:
            parity_probes.add(rule["exact"])
            continue
        prefix = rule.get("prefix", "")
        for suffix in rule.get("suffixes") or [""]:
            parity_probes.add(f"{prefix}probe{suffix}")
    for prefix in select_tests.BUILD_SCOPE_PREFIXES:
        parity_probes.add(f"{prefix}new_probe.cpp")
    parity_probes.add("tests/framework/new_helper.cpp")
    parity_probes.add("unknown/path.probe")

    for path in sorted(parity_probes):
        selector_plan = selector_plan_for(path)
        manifest_plan = ci_gate.compute_plan(
            manifest, [path], [], event="pull_request"
        )
        check(
            selector_plan["run_build"] == manifest_plan["run_build"],
            f"parity {path}: selector run_build {selector_plan['run_build']} "
            f"!= manifest {manifest_plan['run_build']}",
        )
        check(
            selector_plan["full"] == manifest_plan["full"],
            f"parity {path}: selector full {selector_plan['full']} "
            f"!= manifest {manifest_plan['full']}",
        )
        check(
            selector_plan["scope"] == manifest_plan["scope"],
            f"parity {path}: selector scope {selector_plan['scope']!r} "
            f"!= manifest {manifest_plan['scope']!r}",
        )
        if not selector_plan["full"]:
            _, selector_raw_labels = select_tests.labels_for_file(path)
            selector_raw_suites = set(selector_raw_labels)
            manifest_rule = ci_gate.match_path_rule(manifest, path)
            manifest_rule_suites = set(manifest_rule.get("suites", []))
            check(
                selector_raw_suites == manifest_rule_suites,
                f"parity {path}: selector suites {sorted(selector_raw_suites)} "
                f"!= manifest rule suites {sorted(manifest_rule_suites)}",
            )
        missing_suites = set(manifest_plan["suites"]) - set(selector_plan["suites"])
        check(
            not missing_suites,
            f"parity {path}: manifest suites missing from selector "
            f"{sorted(missing_suites)}",
        )
        if selector_plan["full"]:
            executed = ci_gate.parse_executed_plan("__all__", "true")
        else:
            executed = ci_gate.parse_executed_plan(
                "|".join(sorted(selector_plan["suites"])),
                "true" if selector_plan["run_build"] else "false",
            )
        missing_coverage = ci_gate.coverage_missing(executed, manifest_plan)
        check(
            not missing_coverage,
            f"parity {path}: selector coverage misses {missing_coverage}",
        )

    for failure in failures:
        print(f"FAIL: {failure}")
    print(f"selector self-test: {passed} passed, {len(failures)} failed (labels: {len(labels)})")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
