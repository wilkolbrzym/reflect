#!/usr/bin/env python3
"""Deterministic self-tests for the benchmark runner scripts.

The scripts are executed against a stub benchmark executable and a stub QEMU
wrapper so summary generation and GitHub step-summary appends can be verified
without configuring or building Reflect.
"""

from __future__ import annotations

import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUN_BENCHMARKS = Path(__file__).resolve().parent / "run_benchmarks.sh"
RUN_EMULATED = Path(__file__).resolve().parent / "run_emulated_benchmarks.sh"


def write_executable(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)


def make_stub(path: Path) -> None:
    write_executable(
        path,
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        "for arg in \"$@\"; do\n"
        "  if [[ \"$arg\" == \"--list-isas\" ]]; then\n"
        "    printf 'swar\\n'\n"
        "    exit 0\n"
        "  fi\n"
        "done\n"
        "printf '{\"benchmark\":\"stub_bench\",\"label\":\"%s\","
        "\"mode\":\"stub\",\"payload\":\"records\",\"bytes\":8,"
        "\"isa\":\"swar\",\"requested_isa\":\"auto\","
        "\"checksum_stable\":true,\"median_mib_per_s\":1.0,"
        "\"median_ns_per_op\":1.0}\\n' "
        "\"${REFLECT_BENCH_LABEL:-}\"\n",
    )


def run_script(
    command: list[str],
    env_updates: dict[str, str],
) -> subprocess.CompletedProcess[str]:
    env = os.environ.copy()
    for name in (
        "BENCH_ARGS",
        "PAYLOADS",
        "ALLOW_FAILURES",
        "EMULATOR",
        "RUN_LABEL",
        "SDE64",
    ):
        env.pop(name, None)
    env.update(env_updates)
    return subprocess.run(
        command,
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        env=env,
        timeout=60,
    )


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
        base = Path(directory)
        stub = base / "build" / "benchmarks" / "stub_bench"
        make_stub(stub)

        summary = base / "summary.md"
        proc = run_script(
            [
                "bash",
                str(RUN_BENCHMARKS),
                str(stub),
                str(base / "out"),
            ],
            {
                "GITHUB_STEP_SUMMARY": str(summary),
                "RUN_LABEL": "dedup",
                "BENCH_ARGS": "--iterations 1",
            },
        )
        check(
            proc.returncode == 0,
            f"run_benchmarks failed: rc={proc.returncode} "
            f"stderr={proc.stderr!r}",
        )
        summary_text = summary.read_text(encoding="utf-8")
        check(
            summary_text.count("## Benchmarks: dedup") == 1,
            "run_benchmarks must append one step summary section: "
            f"{summary_text!r}",
        )

        emulated_summary = base / "emulated-summary.md"
        fake_qemu = base / "fake-qemu"
        write_executable(
            fake_qemu,
            "#!/usr/bin/env bash\n"
            "set -euo pipefail\n"
            "if [[ \"${1:-}\" == \"-cpu\" ]]; then\n"
            "  shift 2\n"
            "fi\n"
            "exec \"$@\"\n",
        )
        proc = run_script(
            [
                "bash",
                str(RUN_EMULATED),
                str(base / "build"),
                str(base / "emulated-out"),
                "--no-sde",
                "--qemu-x86",
                str(fake_qemu),
                "--qemu-cpus",
                "qemu64",
                "--benches",
                "stub_bench",
            ],
            {
                "GITHUB_STEP_SUMMARY": str(emulated_summary),
                "BENCH_ARGS": "--iterations 1",
            },
        )
        check(
            proc.returncode == 0,
            f"run_emulated_benchmarks failed: rc={proc.returncode} "
            f"stderr={proc.stderr!r}",
        )
        emulated_text = emulated_summary.read_text(encoding="utf-8")
        check(
            emulated_text.count("## Emulated benchmark results") == 1,
            "run_emulated_benchmarks must append one final summary section: "
            f"{emulated_text!r}",
        )
        check(
            emulated_text.count("## Benchmarks: qemu_qemu64") == 1,
            "run_emulated_benchmarks must append one per-suite summary section: "
            f"{emulated_text!r}",
        )

    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(
            f"benchmark runner self-test: {passed} passed, {len(failures)} failed"
        )
        return 1
    print(f"benchmark runner self-test: {passed} passed, 0 failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
