#!/usr/bin/env python3
"""Deterministic self-tests for the benchmark runner scripts.

The scripts are copied into a temporary directory with fake benchmark
executables and emulator shims so default target selection, help text, and
argument forwarding can be verified without building Reflect or running QEMU.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CI_DIR = Path(__file__).resolve().parent
EMULATED = CI_DIR / "run_emulated_benchmarks.sh"
BENCHMARKS = CI_DIR / "run_benchmarks.sh"

DEFAULT_BENCHES = [
    "reflect_bench_parse",
    "reflect_bench_ondemand",
    "reflect_bench_simd",
    "reflect_bench_typed",
    "reflect_bench_patch",
    "reflect_bench_dom",
]

FAKE_EMULATED_RUNNER = """#!/usr/bin/env bash
{
  printf 'CALL\\n'
  printf 'LABEL=%s\\n' "${RUN_LABEL:-}"
  printf 'EMULATOR=%s\\n' "${EMULATOR:-}"
  for arg in "$@"; do
    printf 'ARG=%s\\n' "$arg"
  done
} >> "$FAKE_BENCH_LOG"
exit 0
"""

FAKE_BENCHMARK = """#!/usr/bin/env bash
for arg in "$@"; do
  if [[ "$arg" == "--list-isas" ]]; then
    printf 'swar\\n'
    exit 0
  fi
done
{
  printf 'CALL\\n'
  printf 'BENCH=%s\\n' "$(basename "$0")"
  for arg in "$@"; do
    printf 'ARG=%s\\n' "$arg"
  done
} >> "$FAKE_BENCH_LOG"
printf '{"benchmark":"%s","mode":"fake"}\\n' "$(basename "$0")"
"""


def write_executable(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)


def copy_script(source: Path, directory: Path) -> Path:
    destination = directory / source.name
    shutil.copy2(source, destination)
    destination.chmod(0o755)
    return destination


def parse_keyed_calls(log_text: str) -> list[dict[str, object]]:
    calls: list[dict[str, object]] = []
    current: dict[str, object] | None = None
    for line in log_text.splitlines():
        if line == "CALL":
            current = {"args": []}
            calls.append(current)
        elif current is not None and line.startswith("ARG="):
            current["args"].append(line[len("ARG=") :])
        elif current is not None and "=" in line:
            key, value = line.split("=", 1)
            current[key.lower()] = value
    return calls


def run_emulated(
    directory: Path,
    extra_args: list[str] | None = None,
    extra_env: dict[str, str] | None = None,
) -> tuple[subprocess.CompletedProcess[str], list[dict[str, object]]]:
    ci_dir = directory / "ci"
    ci_dir.mkdir()
    script = copy_script(EMULATED, ci_dir)
    write_executable(ci_dir / "run_benchmarks.sh", FAKE_EMULATED_RUNNER)
    build_dir = directory / "build"
    build_dir.mkdir()
    out_dir = directory / "out"
    qemu = directory / "qemu-x86_64"
    write_executable(qemu, "#!/usr/bin/env bash\nexit 0\n")
    log = directory / "bench.log"
    env = os.environ.copy()
    for name in (
        "BENCHES",
        "BENCH_ARGS",
        "PAYLOADS",
        "ALLOW_FAILURES",
        "GITHUB_STEP_SUMMARY",
    ):
        env.pop(name, None)
    env["FAKE_BENCH_LOG"] = str(log)
    if extra_env:
        env.update(extra_env)
    proc = subprocess.run(
        [
            "bash",
            str(script),
            str(build_dir),
            str(out_dir),
            "--no-sde",
            "--qemu-x86",
            str(qemu),
            "--qemu-cpus",
            "qemu64",
            *(extra_args or []),
        ],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        env=env,
        timeout=30,
    )
    calls = (
        parse_keyed_calls(log.read_text(encoding="utf-8"))
        if log.exists()
        else []
    )
    return proc, calls


def run_benchmark_defaults(
    directory: Path,
) -> tuple[subprocess.CompletedProcess[str], list[dict[str, object]]]:
    ci_dir = directory / "ci"
    ci_dir.mkdir()
    script = copy_script(BENCHMARKS, ci_dir)
    build_dir = directory / "build"
    benchmark_dir = build_dir / "benchmarks"
    benchmark_dir.mkdir(parents=True)
    for bench in DEFAULT_BENCHES:
        write_executable(benchmark_dir / bench, FAKE_BENCHMARK)
    out_dir = directory / "out"
    log = directory / "bench.log"
    env = os.environ.copy()
    for name in (
        "BENCH_ARGS",
        "PAYLOADS",
        "EMULATOR",
        "ALLOW_FAILURES",
        "GITHUB_STEP_SUMMARY",
    ):
        env.pop(name, None)
    env["FAKE_BENCH_LOG"] = str(log)
    proc = subprocess.run(
        ["bash", str(script), str(build_dir), str(out_dir)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        env=env,
        timeout=30,
    )
    calls = (
        parse_keyed_calls(log.read_text(encoding="utf-8"))
        if log.exists()
        else []
    )
    return proc, calls


def main() -> int:
    failures: list[str] = []
    passed = 0

    def check(condition: bool, message: str) -> None:
        nonlocal passed
        if condition:
            passed += 1
        else:
            failures.append(message)

    with tempfile.TemporaryDirectory() as directory:
        proc, calls = run_emulated(Path(directory))
        check(
            proc.returncode == 0,
            f"emulated default run failed: {proc.stderr.strip()}",
        )
        check(len(calls) == 1, f"expected one emulated suite call, got {calls!r}")
        if len(calls) == 1:
            args = calls[0]["args"]
            check(
                args[2:] == DEFAULT_BENCHES,
                f"emulated default benches: expected {DEFAULT_BENCHES!r}, "
                f"got {args[2:]!r}",
            )
            check(
                calls[0].get("label") == "qemu_qemu64",
                f"emulated suite label: {calls[0].get('label')!r}",
            )

    with tempfile.TemporaryDirectory() as directory:
        proc, calls = run_emulated(
            Path(directory),
            ["--benches", "reflect_bench_patch reflect_bench_parse"],
        )
        check(
            proc.returncode == 0,
            f"emulated explicit benches failed: {proc.stderr.strip()}",
        )
        check(len(calls) == 1, f"expected one explicit suite call, got {calls!r}")
        if len(calls) == 1:
            args = calls[0]["args"]
            check(
                args[2:] == ["reflect_bench_patch", "reflect_bench_parse"],
                f"emulated explicit benches not forwarded: {args[2:]!r}",
            )

    with tempfile.TemporaryDirectory() as directory:
        proc, calls = run_emulated(
            Path(directory),
            extra_env={"BENCHES": "reflect_bench_patch reflect_bench_dom"},
        )
        check(
            proc.returncode == 0,
            f"emulated BENCHES env failed: {proc.stderr.strip()}",
        )
        check(len(calls) == 1, f"expected one env suite call, got {calls!r}")
        if len(calls) == 1:
            args = calls[0]["args"]
            check(
                args[2:] == ["reflect_bench_patch", "reflect_bench_dom"],
                f"emulated BENCHES env not forwarded: {args[2:]!r}",
            )

    with tempfile.TemporaryDirectory() as directory:
        proc, calls = run_emulated(Path(directory), ["--help"])
        check(proc.returncode == 0, f"emulated help failed: {proc.stderr.strip()}")
        check(not calls, "emulated help must not run benchmarks")
        check(
            "default: all six" in proc.stdout,
            f"emulated help must document six default targets: {proc.stdout!r}",
        )
        check(
            "all four" not in proc.stdout,
            f"emulated help still mentions four targets: {proc.stdout!r}",
        )

    with tempfile.TemporaryDirectory() as directory:
        proc, calls = run_benchmark_defaults(Path(directory))
        check(
            proc.returncode == 0,
            f"run_benchmarks default run failed: {proc.stderr.strip()}",
        )
        seen: list[str] = []
        for call in calls:
            bench = str(call.get("bench", ""))
            if bench and bench not in seen:
                seen.append(bench)
        check(
            seen == DEFAULT_BENCHES,
            f"run_benchmarks default targets: expected {DEFAULT_BENCHES!r}, "
            f"got {seen!r}",
        )
        patch_calls = [
            call for call in calls if call.get("bench") == "reflect_bench_patch"
        ]
        check(len(patch_calls) == 2, f"expected two patch calls, got {len(patch_calls)}")
        for call in patch_calls:
            args = call["args"]
            payload = (
                args[args.index("--payload") + 1]
                if "--payload" in args and args.index("--payload") + 1 < len(args)
                else None
            )
            check(
                payload == "all",
                f"patch benchmark payload default: expected 'all', got {payload!r}",
            )

    for failure in failures:
        print(f"FAIL: {failure}")
    print(f"benchmark scripts self-test: {passed} passed, {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
