#!/usr/bin/env python3
"""Self-test for the optional ReflectSan Clang pass plugin prototype."""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211
MASK64 = (1 << 64) - 1


def fnv_hash_bytes(current: int, data: bytes) -> int:
    for byte in data:
        current ^= byte
        current = (current * FNV_PRIME) & MASK64
    return current


def fnv_hash_u32(current: int, value: int) -> int:
    for shift in range(0, 32, 8):
        current ^= (value >> shift) & 0xFF
        current = (current * FNV_PRIME) & MASK64
    return current


def site_key(
    file: str,
    line: int,
    column: int,
    function: str,
    check_class: str,
    ordinal: int = 0,
) -> tuple[int, int]:
    current = FNV_OFFSET
    current = fnv_hash_bytes(current, file.encode())
    current = fnv_hash_u32(current, 0)
    current = fnv_hash_u32(current, line)
    current = fnv_hash_u32(current, column)
    current = fnv_hash_bytes(current, function.encode())
    current = fnv_hash_u32(current, 0)
    current = fnv_hash_bytes(current, check_class.encode())
    current = fnv_hash_u32(current, ordinal)
    folded = (current ^ (current >> 32)) & 0xFFFFFFFF
    return current, folded


def run(command: list[str], cwd: Path, env: dict[str, str] | None = None):
    process = subprocess.run(
        command,
        cwd=cwd,
        env=env,
        capture_output=True,
        text=True,
        check=False,
    )
    if process.returncode != 0:
        raise AssertionError(
            f"command failed ({process.returncode}): {' '.join(command)}\n"
            f"stdout:\n{process.stdout}\nstderr:\n{process.stderr}"
        )
    return process


def compile_ir(
    clang: str,
    plugin: Path,
    fixture: Path,
    output: Path,
    manifest: Path,
    work_dir: Path,
    debug: bool = True,
    opt: str = "-O0",
) -> str:
    command = [
        clang,
        "-std=c++17",
        opt,
        "-fpass-plugin=" + str(plugin),
        "-S",
        "-emit-llvm",
        str(fixture),
        "-o",
        str(output),
    ]
    if debug:
        command.insert(2, "-g")
    env = os.environ.copy()
    env["REFLECTSAN_PLUGIN_MANIFEST"] = str(manifest)
    run(command, work_dir, env)
    return output.read_text(encoding="utf-8")


def load_manifest(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def validate_manifest(manifest: dict) -> dict[tuple[str, str], dict]:
    assert manifest.get("schema") == "reflectsan.manifest.v1", manifest
    sites = manifest.get("sites")
    assert isinstance(sites, list), manifest
    previous_id = -1
    seen_ids: set[int] = set()
    seen_keys: set[int] = set()
    by_tuple: dict[tuple[str, str], dict] = {}
    for site in sites:
        assert set(site.keys()) == {
            "site_id",
            "site_key",
            "file",
            "line",
            "column",
            "function",
            "check_class",
            "proof_status",
            "proof_rule",
            "witness_class",
        }, site
        assert site["site_id"] > previous_id, "site table is not sorted"
        previous_id = site["site_id"]
        assert site["site_id"] not in seen_ids
        assert site["site_key"] not in seen_keys
        seen_ids.add(site["site_id"])
        seen_keys.add(site["site_key"])
        expected_key, expected_id = site_key(
            site["file"],
            site["line"],
            site["column"],
            site["function"],
            site["check_class"],
        )
        assert site["site_key"] == expected_key, site
        assert site["site_id"] == expected_id, site
        assert site["proof_status"] in {
            "checked",
            "elided",
            "proven_violation",
        }, site
        if site["proof_status"] == "checked":
            assert site["proof_rule"] is None, site
        else:
            assert site["proof_rule"] in {
                "const-range",
                "known-bits",
                "dominating-bounds",
            }, site
        assert site["witness_class"] == "", site
        key = (site["function"], site["check_class"])
        assert key not in by_tuple, key
        by_tuple[key] = site
    return by_tuple


def function_body(ir: str, name: str) -> str:
    marker = f"@{name}("
    definition = None
    for match in ir.splitlines():
        if match.startswith("define ") and marker in match:
            definition = match
            break
    assert definition is not None, f"definition for {name} not found"
    start = ir.index(definition)
    end = ir.find("\n}", start)
    assert end != -1, f"end of {name} not found"
    return ir[start : end + 2]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--clang", required=True)
    parser.add_argument("--plugin", required=True)
    parser.add_argument("--runtime", required=True)
    parser.add_argument("--fixture", required=True)
    parser.add_argument("--work-dir", required=True)
    args = parser.parse_args()

    clang = args.clang
    plugin = Path(args.plugin)
    runtime = Path(args.runtime)
    fixture = Path(args.fixture).resolve()
    work_dir = Path(args.work_dir)
    work_dir.mkdir(parents=True, exist_ok=True)

    manifest_path = work_dir / "manifest.json"
    ir = compile_ir(
        clang, plugin, fixture, work_dir / "fixture.ll", manifest_path, work_dir
    )
    manifest = load_manifest(manifest_path)
    sites = validate_manifest(manifest)

    expected = {
        ("divide_unknown", "ubsan_division_by_zero"): ("checked", None),
        ("divide_unknown", "ubsan_division_overflow"): ("checked", None),
        ("divide_rem_unknown", "ubsan_division_by_zero"): ("checked", None),
        ("divide_rem_unknown", "ubsan_division_overflow"): ("checked", None),
        ("divide_volatile", "ubsan_division_by_zero"): ("checked", None),
        ("divide_volatile", "ubsan_division_overflow"): ("checked", None),
        ("guarded_divide", "ubsan_division_by_zero"): (
            "elided",
            "dominating-bounds",
        ),
        ("guarded_divide", "ubsan_division_overflow"): ("checked", None),
        ("assumed_divide", "ubsan_division_by_zero"): (
            "elided",
            "dominating-bounds",
        ),
        ("assumed_divide", "ubsan_division_overflow"): ("checked", None),
        ("union_width_div", "ubsan_division_by_zero"): ("checked", None),
        ("union_width_div", "ubsan_division_overflow"): ("checked", None),
        ("union_narrow_guard_div", "ubsan_division_by_zero"): (
            "checked",
            None,
        ),
        ("union_narrow_guard_div", "ubsan_division_overflow"): (
            "checked",
            None,
        ),
        ("union_pointer_type_div", "ubsan_division_by_zero"): (
            "checked",
            None,
        ),
        ("union_pointer_type_div", "ubsan_division_overflow"): (
            "checked",
            None,
        ),
        ("divide_by_minus_one", "ubsan_division_by_zero"): ("checked", None),
        ("divide_by_minus_one", "ubsan_division_overflow"): ("checked", None),
        ("signed_add_unknown", "ubsan_signed_overflow"): ("checked", None),
        ("signed_mul_unknown", "ubsan_signed_overflow"): ("checked", None),
        ("signed_neg_unknown", "ubsan_signed_overflow"): ("checked", None),
        ("signed_add_masked", "ubsan_signed_overflow"): (
            "elided",
            "known-bits",
        ),
        ("signed_mul_masked", "ubsan_signed_overflow"): (
            "elided",
            "known-bits",
        ),
        ("signed_add_guarded", "ubsan_signed_overflow"): (
            "elided",
            "dominating-bounds",
        ),
        ("signed_neg_guarded", "ubsan_signed_overflow"): (
            "elided",
            "dominating-bounds",
        ),
        ("shift_unknown", "ubsan_shift_exponent"): ("checked", None),
        ("shift_right_unknown", "ubsan_shift_exponent"): ("checked", None),
        ("shift_volatile", "ubsan_shift_exponent"): ("checked", None),
        ("shift_const", "ubsan_shift_exponent"): ("elided", "const-range"),
        ("shift_right_const", "ubsan_shift_exponent"): (
            "elided",
            "const-range",
        ),
        ("shift_unsigned_const", "ubsan_shift_exponent"): (
            "elided",
            "const-range",
        ),
        ("shift_const_bad", "ubsan_shift_exponent"): (
            "proven_violation",
            "const-range",
        ),
        ("shift_masked", "ubsan_shift_exponent"): ("elided", "known-bits"),
        ("shift_guarded", "ubsan_shift_exponent"): (
            "elided",
            "dominating-bounds",
        ),
        ("shift_unsigned_guarded", "ubsan_shift_exponent"): (
            "elided",
            "dominating-bounds",
        ),
    }
    for tuple_key, (status, rule) in expected.items():
        assert tuple_key in sites, f"missing site {tuple_key}"
        site = sites[tuple_key]
        assert site["proof_status"] == status, (tuple_key, site)
        assert site["proof_rule"] == rule, (tuple_key, site)
    for function in ("divide_const", "divide_one"):
        for check_class in (
            "ubsan_division_by_zero",
            "ubsan_division_overflow",
        ):
            tuple_key = (function, check_class)
            if tuple_key in sites:
                site = sites[tuple_key]
                assert site["proof_status"] == "elided", (tuple_key, site)
                assert site["proof_rule"] in {"const-range", "known-bits"}, site

    checked_zero = sum(
        1
        for (_, check_class), site in sites.items()
        if check_class == "ubsan_division_by_zero"
        and site["proof_status"] == "checked"
    )
    checked_overflow = sum(
        1
        for (_, check_class), site in sites.items()
        if check_class == "ubsan_division_overflow"
        and site["proof_status"] == "checked"
    )
    assert ir.count("call void @__reflectsan_division_by_zero(") == checked_zero
    assert (
        ir.count("call void @__reflectsan_division_overflow(")
        == checked_overflow
    )
    checked_signed = sum(
        1
        for (_, check_class), site in sites.items()
        if check_class == "ubsan_signed_overflow"
        and site["proof_status"] == "checked"
    )
    checked_shift = sum(
        1
        for (_, check_class), site in sites.items()
        if check_class == "ubsan_shift_exponent"
        and site["proof_status"] == "checked"
    )
    proven_shift = sum(
        1
        for (_, check_class), site in sites.items()
        if check_class == "ubsan_shift_exponent"
        and site["proof_status"] == "proven_violation"
    )
    assert (
        ir.count("call void @__reflectsan_signed_overflow(") == checked_signed
    )
    assert (
        ir.count("call void @__reflectsan_shift_exponent(")
        == checked_shift + proven_shift
    )
    for function in ("divide_const", "guarded_divide", "assumed_divide"):
        body = function_body(ir, function)
        assert "__reflectsan_division_by_zero" not in body, function
    for function in (
        "union_width_div",
        "union_narrow_guard_div",
        "union_pointer_type_div",
    ):
        body = function_body(ir, function)
        assert "__reflectsan_division_by_zero" in body, function
    for function in (
        "signed_add_masked",
        "signed_mul_masked",
        "signed_add_guarded",
        "signed_neg_guarded",
    ):
        body = function_body(ir, function)
        assert "__reflectsan_signed_overflow" not in body, function
    for function in (
        "shift_const",
        "shift_right_const",
        "shift_unsigned_const",
        "shift_masked",
        "shift_guarded",
        "shift_unsigned_guarded",
    ):
        body = function_body(ir, function)
        assert "__reflectsan_shift_exponent" not in body, function
    assert (
        "__reflectsan_shift_exponent"
        in function_body(ir, "shift_const_bad")
    )

    # Determinism: identical inputs and work directory produce identical IR and
    # manifest bytes.
    manifest_repeat = work_dir / "manifest-repeat.json"
    ir_repeat = compile_ir(
        clang,
        plugin,
        fixture,
        work_dir / "fixture-repeat.ll",
        manifest_repeat,
        work_dir,
    )
    assert ir == ir_repeat, "IR output is not deterministic"
    assert manifest_path.read_bytes() == manifest_repeat.read_bytes(), (
        "manifest output is not deterministic"
    )

    # Debug-location fallback is deterministic and explicit without debug info.
    manifest_nodebug = work_dir / "manifest-nodebug.json"
    compile_ir(
        clang,
        plugin,
        fixture,
        work_dir / "fixture-nodebug.ll",
        manifest_nodebug,
        work_dir,
        debug=False,
    )
    nodebug_sites = validate_manifest(load_manifest(manifest_nodebug))
    for site in nodebug_sites.values():
        assert site["line"] == 0, site
        assert site["column"] == 0, site

    # Build and run the instrumented fixture with the prototype runtime.
    binary = work_dir / "fixture"
    env = os.environ.copy()
    env["REFLECTSAN_PLUGIN_MANIFEST"] = str(work_dir / "manifest-link.json")
    run(
        [
            clang,
            "-std=c++17",
            "-O0",
            "-g",
            "-fpass-plugin=" + str(plugin),
            str(fixture),
            str(runtime),
            "-o",
            str(binary),
        ],
        work_dir,
        env,
    )

    normal = subprocess.run(
        [str(binary)], capture_output=True, text=True, check=False
    )
    assert normal.returncode == 0, (normal.returncode, normal.stderr)
    assert normal.stderr == "", normal.stderr

    guarded = subprocess.run(
        [str(binary), "guard_divzero"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert guarded.returncode == 0, (guarded.returncode, guarded.stderr)
    assert guarded.stderr == "", guarded.stderr

    divzero = subprocess.run(
        [str(binary), "divzero"], capture_output=True, text=True, check=False
    )
    assert divzero.returncode == 2, (divzero.returncode, divzero.stderr)
    report = json.loads(divzero.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_division_by_zero",
        "site_id": sites[("divide_volatile", "ubsan_division_by_zero")][
            "site_id"
        ],
    }, report

    overflow = subprocess.run(
        [str(binary), "overflow"], capture_output=True, text=True, check=False
    )
    assert overflow.returncode == 2, (overflow.returncode, overflow.stderr)
    report = json.loads(overflow.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_division_overflow",
        "site_id": sites[("divide_unknown", "ubsan_division_overflow")][
            "site_id"
        ],
    }, report

    add_overflow = subprocess.run(
        [str(binary), "add_overflow"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert add_overflow.returncode == 2, (
        add_overflow.returncode,
        add_overflow.stderr,
    )
    report = json.loads(add_overflow.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_signed_overflow",
        "site_id": sites[("signed_add_unknown", "ubsan_signed_overflow")][
            "site_id"
        ],
    }, report

    shift_exponent = subprocess.run(
        [str(binary), "shift_exponent"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert shift_exponent.returncode == 2, (
        shift_exponent.returncode,
        shift_exponent.stderr,
    )
    report = json.loads(shift_exponent.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_shift_exponent",
        "site_id": sites[("shift_unknown", "ubsan_shift_exponent")][
            "site_id"
        ],
    }, report

    shift_const_bad = subprocess.run(
        [str(binary), "shift_const_bad"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert shift_const_bad.returncode == 2, (
        shift_const_bad.returncode,
        shift_const_bad.stderr,
    )
    report = json.loads(shift_const_bad.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_shift_exponent",
        "site_id": sites[("shift_const_bad", "ubsan_shift_exponent")][
            "site_id"
        ],
    }, report

    # Optimized builds retain the embedded manifest in IR and object code while
    # preserving plugin checks and runtime behavior.
    env["REFLECTSAN_PLUGIN_MANIFEST"] = str(work_dir / "manifest-opt-ir.json")
    optimized_ir_path = work_dir / "fixture-opt.ll"
    run(
        [
            clang,
            "-std=c++17",
            "-O2",
            "-g",
            "-fpass-plugin=" + str(plugin),
            "-S",
            "-emit-llvm",
            str(fixture),
            "-o",
            str(optimized_ir_path),
        ],
        work_dir,
        env,
    )
    optimized_ir = optimized_ir_path.read_text(encoding="utf-8")
    assert "@__reflectsan_plugin_manifest =" in optimized_ir
    assert "reflectsan.manifest.v1" in optimized_ir

    optimized_object = work_dir / "fixture-opt.o"
    env["REFLECTSAN_PLUGIN_MANIFEST"] = str(work_dir / "manifest-opt-obj.json")
    run(
        [
            clang,
            "-std=c++17",
            "-O2",
            "-g",
            "-fpass-plugin=" + str(plugin),
            "-c",
            str(fixture),
            "-o",
            str(optimized_object),
        ],
        work_dir,
        env,
    )
    optimized_object_bytes = optimized_object.read_bytes()
    assert b"__reflectsan_plugin_manifest" in optimized_object_bytes
    assert b"reflectsan.manifest.v1" in optimized_object_bytes

    optimized_binary = work_dir / "fixture-opt"
    env["REFLECTSAN_PLUGIN_MANIFEST"] = str(work_dir / "manifest-opt.json")
    run(
        [
            clang,
            "-std=c++17",
            "-O2",
            "-fpass-plugin=" + str(plugin),
            str(fixture),
            str(runtime),
            "-o",
            str(optimized_binary),
        ],
        work_dir,
        env,
    )
    optimized = subprocess.run(
        [str(optimized_binary)], capture_output=True, text=True, check=False
    )
    assert optimized.returncode == 0, (optimized.returncode, optimized.stderr)
    optimized_sites = validate_manifest(
        load_manifest(work_dir / "manifest-opt.json")
    )
    for function in (
        "union_width_div",
        "union_narrow_guard_div",
        "union_pointer_type_div",
    ):
        site = optimized_sites[(function, "ubsan_division_by_zero")]
        assert site["proof_status"] == "checked", (function, site)
    optimized_divzero = subprocess.run(
        [str(optimized_binary), "divzero"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert optimized_divzero.returncode == 2, (
        optimized_divzero.returncode,
        optimized_divzero.stderr,
    )
    report = json.loads(optimized_divzero.stderr.strip())
    assert report == {
        "schema": "reflectsan.plugin.report.v1",
        "check_class": "ubsan_division_by_zero",
        "site_id": optimized_sites[
            ("divide_volatile", "ubsan_division_by_zero")
        ]["site_id"],
    }, report

    print("reflectsan plugin checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
