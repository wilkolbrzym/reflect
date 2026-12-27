#!/usr/bin/env python3
"""Deterministic self-tests for scripts/ci/run_external_compare.sh.

The script is executed with fake dependency checkouts, fake compilers, and a
fake cmake executable so flag selection can be verified without configuring or
building Reflect.
"""

from __future__ import annotations

import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = Path(__file__).resolve().parent / "run_external_compare.sh"

MARKER_FILES = (
    "deps/simdjson/singleheader/simdjson.h",
    "deps/glaze/include/glaze/glaze.hpp",
    "ext/yyjson/src/yyjson.h",
    "ext/nlohmann_json/single_include/nlohmann/json.hpp",
    "ext/rapidjson/include/rapidjson/document.h",
    "ext/jsonifier/include/jsonifier",
)

CANDIDATE_COMPILERS = (
    "g++",
    "g++-16",
    "g++-14",
    "gcc",
    "gcc-16",
    "gcc-14",
    "x86_64-linux-gnu-g++-16",
    "x86_64-linux-gnu-gcc-16",
    "clang",
    "clang-23",
    "clang++-23",
    "x86_64-linux-gnu-clang-23",
)


def write_executable(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)


def make_fixture(base: Path) -> dict[str, Path]:
    for relative in MARKER_FILES:
        marker = base / relative
        marker.parent.mkdir(parents=True, exist_ok=True)
        marker.write_text("", encoding="utf-8")

    bin_dir = base / "bin"
    for name in CANDIDATE_COMPILERS:
        write_executable(bin_dir / name, "#!/usr/bin/env bash\nexit 0\n")
    cmake_log = base / "cmake.log"
    write_executable(
        bin_dir / "cmake",
        "#!/usr/bin/env bash\n"
        "{\n"
        "  printf 'CALL\\n'\n"
        "  for arg in \"$@\"; do\n"
        "    printf '%s\\n' \"$arg\"\n"
        "  done\n"
        "} >> \"$FAKE_CMAKE_LOG\"\n"
        "exit 0\n",
    )

    build_dir = base / "build"
    bench_log = base / "bench.log"
    write_executable(
        build_dir / "benchmarks" / "reflect_bench_against_libs",
        "#!/usr/bin/env bash\n"
        "printf '%s\\n' \"$*\" >> \"$FAKE_BENCH_LOG\"\n"
        "exit 0\n",
    )
    return {
        "bin": bin_dir,
        "deps": base / "deps",
        "ext": base / "ext",
        "build": build_dir,
        "cmake_log": cmake_log,
        "bench_log": bench_log,
    }


def parse_calls(log_text: str) -> list[list[str]]:
    calls: list[list[str]] = []
    current: list[str] | None = None
    for line in log_text.splitlines():
        if line == "CALL":
            current = []
            calls.append(current)
        elif current is not None:
            current.append(line)
    return calls


def run_compare(
    fixture: dict[str, Path],
    compiler: str | None,
    c_compiler: str | None = None,
):
    fixture["cmake_log"].write_text("", encoding="utf-8")
    fixture["bench_log"].write_text("", encoding="utf-8")
    env = os.environ.copy()
    for name in ("C_COMPILER", "CXXFLAGS", "CC", "CFLAGS"):
        env.pop(name, None)
    env["COMPARE_DEPS_DIR"] = str(fixture["deps"])
    env["COMPARE_EXT_DEPS_DIR"] = str(fixture["ext"])
    env["COMPARE_BUILD_DIR"] = str(fixture["build"])
    env["BUILD_PARALLEL"] = "2"
    env["FAKE_CMAKE_LOG"] = str(fixture["cmake_log"])
    env["FAKE_BENCH_LOG"] = str(fixture["bench_log"])
    env["PATH"] = f"{fixture['bin']}{os.pathsep}{env.get('PATH', '')}"
    if compiler is None:
        env.pop("CXX_COMPILER", None)
    else:
        env["CXX_COMPILER"] = compiler
    if c_compiler is not None:
        env["C_COMPILER"] = c_compiler
    proc = subprocess.run(
        ["bash", str(SCRIPT), "--iterations", "1"],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        env=env,
        timeout=30,
    )
    calls = parse_calls(fixture["cmake_log"].read_text(encoding="utf-8"))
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
        fixture = make_fixture(Path(directory))

        cases = (
            (None, "g++-16", True, "gcc-16"),
            ("g++", "g++", True, "gcc"),
            ("g++-14", "g++-14", True, "gcc-14"),
            ("g++-16", "g++-16", True, "gcc-16"),
            ("/usr/bin/g++-16", "/usr/bin/g++-16", True, "gcc-16"),
            (
                "x86_64-linux-gnu-g++-16",
                "x86_64-linux-gnu-g++-16",
                True,
                "x86_64-linux-gnu-gcc-16",
            ),
            ("gcc", "gcc", True, "g++"),
            ("gcc-16", "gcc-16", True, "g++-16"),
            (
                "x86_64-linux-gnu-gcc-16",
                "x86_64-linux-gnu-gcc-16",
                True,
                "x86_64-linux-gnu-g++-16",
            ),
            ("g++-99", "g++-99", True, None),
            ("clang++", "clang++", False, "clang"),
            ("clang++-23", "clang++-23", False, "clang-23"),
            ("clang-23", "clang-23", False, "clang++-23"),
            (
                "x86_64-linux-gnu-clang++-23",
                "x86_64-linux-gnu-clang++-23",
                False,
                "x86_64-linux-gnu-clang-23",
            ),
            ("cc", "cc", False, None),
        )

        for compiler, expected_cxx, gcc_expected, expected_c in cases:
            label = "default" if compiler is None else compiler
            proc, calls = run_compare(fixture, compiler)
            check(
                proc.returncode == 0,
                f"{label}: script failed with exit {proc.returncode}: "
                f"{proc.stderr.strip()}",
            )
            configure = [call for call in calls if "-S" in call and "-B" in call]
            check(len(configure) == 1, f"{label}: expected one configure call")
            if len(configure) != 1:
                continue
            args = configure[0]
            check(
                f"-DCMAKE_CXX_COMPILER={expected_cxx}" in args,
                f"{label}: missing CXX compiler selection in {args!r}",
            )
            has_workaround = "-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy" in args
            check(
                has_workaround == gcc_expected,
                f"{label}: expected GCC workaround={gcc_expected}, got {has_workaround}",
            )
            c_flags = [
                arg for arg in args if arg.startswith("-DCMAKE_C_COMPILER=")
            ]
            expected_c_flags = (
                [] if expected_c is None else [f"-DCMAKE_C_COMPILER={expected_c}"]
            )
            check(
                c_flags == expected_c_flags,
                f"{label}: expected C compiler flags {expected_c_flags!r}, "
                f"got {c_flags!r}",
            )
            benchmark_args = fixture["bench_log"].read_text(
                encoding="utf-8"
            ).strip()
            check(
                benchmark_args == "--iterations 1",
                f"{label}: harness args {benchmark_args!r} were not forwarded",
            )

        proc, calls = run_compare(fixture, "g++-16", c_compiler="custom-cc")
        check(proc.returncode == 0, "explicit C_COMPILER: script failed")
        configure = [call for call in calls if "-S" in call and "-B" in call]
        check(len(configure) == 1, "explicit C_COMPILER: expected configure call")
        if configure:
            args = configure[0]
            check(
                "-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy" in args,
                "explicit C_COMPILER: GCC workaround missing",
            )
            check(
                "-DCMAKE_C_COMPILER=custom-cc" in args,
                "explicit C_COMPILER: override missing",
            )

    for failure in failures:
        print(f"FAIL: {failure}")
    print(
        f"external compare self-test: {passed} passed, {len(failures)} failed"
    )
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
