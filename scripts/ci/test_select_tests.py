#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/select_tests.py.

The tests derive the set of CTest labels directly from the ``// @test`` markers
in tests/**/test_*.cpp, so they stay in sync with the suite without needing a
configured build directory.
"""

from __future__ import annotations

import importlib.util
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


def run_selector(changed: list[str] | None, use_stdin: bool = False) -> dict[str, str]:
    args = [sys.executable, str(SELECTOR)]
    stdin = None
    temp_path: Path | None = None
    if use_stdin:
        stdin = "\n".join(changed or []) + "\n"
    else:
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", suffix=".txt", delete=False
        ) as handle:
            handle.write("\n".join(changed or []) + "\n")
            temp_path = Path(handle.name)
        args.append(str(temp_path))
    try:
        proc = subprocess.run(
            args,
            input=stdin,
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=True,
        )
    finally:
        if temp_path is not None:
            temp_path.unlink(missing_ok=True)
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
    for path in ("docs/usage.md", "docs/usage/README.md", "assets/logo.png", "README.md", "LICENSE"):
        expect_doc_only([path], path)
    doc_and_source = run_selector(["docs/usage.md", "src/formats/json/patch.cppm"])
    check(doc_and_source.get("run_build") == "true", "docs + source must still build")
    check("patch" in doc_and_source.get("labels", "").split("|"), "docs + source must keep source labels")

    # Source and test file mappings.
    expect_labels("src/formats/json/patch.cppm", {"patch", "parser", "reflection", "api"})
    expect_labels("tests/patch/test_patch.cpp", {"patch"})
    expect_labels("tests/ondemand/test_dom_api.cpp", {"dom_api"})
    expect_labels("tests/ondemand/test_perf_typed.cpp", {"perf_typed"})

    # Nested domain subfolders map to the same suites as the old flat layout.
    expect_labels("tests/engine/test_engine.cpp", {"engine"})
    expect_labels("tests/engine/test_format.cpp", {"format"})
    expect_labels("tests/engine/test_reflection.cpp", {"reflection"})
    expect_labels("tests/simd/test_simd.cpp", {"simd"})
    expect_labels("tests/simd/test_perf_simd.cpp", {"perf_simd"})
    expect_labels("tests/parser/test_parser.cpp", {"parser"})
    expect_labels("tests/parser/test_lexer.cpp", {"lexer"})
    expect_labels("tests/parser/test_serializer.cpp", {"serializer"})
    expect_labels("tests/parser/test_perf_dom.cpp", {"perf_dom"})
    expect_labels("tests/scanner/test_scanner.cpp", {"scanner"})
    expect_labels("tests/ondemand/test_ondemand.cpp", {"ondemand"})
    expect_labels("tests/clean/test_clean.cpp", {"clean"})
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
    expect_labels("src/formats/json/scanner.cppm", {"scanner", "ondemand", "parser", "reflection", "perf_typed"})
    expect_labels("src/formats/json/stream.cppm", {"stream", "ondemand", "scanner", "validate"})
    expect_labels("src/formats/json/validate.cppm", {"validate", "stream", "clean", "scanner"})
    expect_labels("src/formats/json/serializer.cppm", {"serializer", "builder", "io", "reflection"})
    expect_labels("src/formats/json/clean.cppm", {"clean", "parser", "scanner", "serializer"})
    expect_labels("src/formats/json/builder.cppm", {"builder", "perf_typed", "serializer"})
    expect_labels("src/formats/json/io.cppm", {"io", "perf_typed", "serializer"})
    expect_labels("src/formats/json/json.cppm", {"scanner", "ondemand", "stream", "validate", "parser", "serializer", "reflection", "clean", "builder", "io", "patch", "dom_api", "perf_typed"})

    # examples/ changes build and run the example tests; benchmarks/ changes
    # build but run only style/architecture.
    for path in (
        "examples/basic/dom.cpp",
        "examples/clean/clean.cpp",
        "examples/CMakeLists.txt",
        "examples/README.md",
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

    for failure in failures:
        print(f"FAIL: {failure}")
    print(f"selector self-test: {passed} passed, {len(failures)} failed (labels: {len(labels)})")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
