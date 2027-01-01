#!/usr/bin/env python3
"""Repository conformance checks for Reflect.

These checks complement style_check.py with repository-wide invariants:
module manifests, CMake source/test registration, test marker hygiene,
fuzzing infrastructure, mandatory PR labels, deterministic library sources,
documentation coverage, and CI compiler/sanitizer coverage.
"""

from __future__ import annotations

import importlib.util
import json
import re
import sys
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def load_module(name: str, filename: str):
    path = Path(__file__).resolve().parent / filename
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_ci_gate():
    return load_module("reflect_ci_gate", "ci_gate.py")


def load_select_tests():
    return load_module("reflect_select_tests", "select_tests.py")


def load_workflow_runners():
    return load_module("reflect_workflow_runners", "workflow_runners.py")


MARKER_RE = re.compile(r"^// @test ([a-z][a-z0-9_]*(?:\.[a-z0-9_]+)+)$")
MODULE_RE = re.compile(r"^export module\s+([A-Za-z0-9_.:]+);", re.MULTILINE)
CMAKE_SRC_RE = re.compile(r"src/[A-Za-z0-9_./-]+\.cppm")
TEST_FILE_RE = re.compile(r"test_[A-Za-z0-9_]+\.cpp")

FORBIDDEN_ENTROPY_RE = re.compile(
    r"\b(random_device|mt19937|ranlux\w*|default_random_engine|srand|std::rand|"
    r"random_shuffle|system_clock|steady_clock|high_resolution_clock)\b"
)
FORBIDDEN_HEURISTIC_RE = re.compile(
    r"\b(heuristic\w*|repair\w*|guess\w*|autocorrect\w*|fuzzy\w*)\s*\(",
    re.IGNORECASE,
)


def read(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except OSError:
        return ""


def relative(root: Path, path: Path) -> str:
    return path.relative_to(root).as_posix()


def code_text(text: str) -> str:
    """Return source text with comments removed without treating literals as comments."""
    return strip_cpp_comments(text)


def check_modules(root: Path, errors: list[str]) -> None:
    cmake_text = read(root / "CMakeLists.txt")
    listed = set(CMAKE_SRC_RE.findall(cmake_text))
    actual = {
        relative(root, path)
        for path in (root / "src").rglob("*.cppm")
        if path.is_file()
    }
    for missing in sorted(actual - listed):
        errors.append(f"module source not listed in CMakeLists.txt: {missing}")
    for stale in sorted(listed - actual):
        errors.append(f"CMakeLists.txt lists missing module source: {stale}")
    reflect_umbrella = read(root / "src" / "reflect.cppm")
    json_umbrella = read(root / "src" / "formats" / "json" / "json.cppm")
    for path in sorted((root / "src").rglob("*.cppm")):
        if not path.is_file():
            continue
        match = MODULE_RE.search(read(path))
        if match is None:
            errors.append(
                f"module unit missing export module declaration: "
                f"{relative(root, path)}"
            )
            continue
        module = match.group(1)
        if ":" in module or module in {"reflect.json", "reflect.json.lexer"}:
            continue
        rel = relative(root, path)
        if rel.startswith("src/engine/"):
            if f"export import {module};" not in reflect_umbrella:
                errors.append(f"reflect umbrella does not export {module}")
        elif rel.startswith("src/formats/json/"):
            if f"export import {module};" not in json_umbrella:
                errors.append(f"json umbrella does not export {module}")
    if "export import reflect.simd;" not in reflect_umbrella:
        errors.append("reflect umbrella does not export reflect.simd")
    if "export import reflect.json;" not in reflect_umbrella:
        errors.append("reflect umbrella does not export reflect.json")
    presets = read(root / "CMakePresets.json")
    for preset in ("gcc-debug", "gcc-release", "clang-debug", "clang-release"):
        if f'"{preset}"' not in presets:
            errors.append(f"CMakePresets.json missing preset: {preset}")


def check_build_toolchains(root: Path, errors: list[str]) -> None:
    """Verify compiler pairing, GCC 16 workaround, and aarch64 toolchain."""
    presets_text = read(root / "CMakePresets.json")
    try:
        presets_document = json.loads(presets_text)
    except json.JSONDecodeError as problem:
        errors.append(f"CMakePresets.json invalid: {problem}")
        presets_document = {}
    configure_presets: dict[str, dict] = {}
    if isinstance(presets_document, dict):
        raw_presets = presets_document.get("configurePresets", [])
        if isinstance(raw_presets, list):
            for preset in raw_presets:
                if isinstance(preset, dict) and isinstance(preset.get("name"), str):
                    configure_presets[preset["name"]] = preset

    def resolved_cache(name: str, active: frozenset[str] | None = None) -> dict:
        if active is None:
            active = frozenset()
        if name in active:
            return {}
        preset = configure_presets.get(name)
        if not isinstance(preset, dict):
            return {}
        merged: dict = {}
        inherited = preset.get("inherits", [])
        if isinstance(inherited, str):
            inherited = [inherited]
        if isinstance(inherited, list):
            for parent in inherited:
                if isinstance(parent, str):
                    merged.update(resolved_cache(parent, active | {name}))
        variables = preset.get("cacheVariables", {})
        if isinstance(variables, dict):
            merged.update(variables)
        return merged

    expected_compilers = {
        "gcc-debug": ("gcc-16", "g++-16"),
        "gcc-release": ("gcc-16", "g++-16"),
        "clang-debug": ("clang-23", "clang++-23"),
        "clang-release": ("clang-23", "clang++-23"),
    }
    for preset_name, (expected_c, expected_cxx) in expected_compilers.items():
        if preset_name not in configure_presets:
            continue
        cache = resolved_cache(preset_name)
        actual_c = cache.get("CMAKE_C_COMPILER")
        actual_cxx = cache.get("CMAKE_CXX_COMPILER")
        if actual_c != expected_c:
            errors.append(
                f"CMakePresets.json preset {preset_name} must set "
                f"CMAKE_C_COMPILER to {expected_c} (got {actual_c!r})"
            )
        if actual_cxx != expected_cxx:
            errors.append(
                f"CMakePresets.json preset {preset_name} must set "
                f"CMAKE_CXX_COMPILER to {expected_cxx} (got {actual_cxx!r})"
            )

    cmake = read(root / "CMakeLists.txt")
    function_match = re.search(
        r"function\(\s*reflect_configure_library\s+\w+\s*\)(.*?)endfunction\(\)",
        cmake,
        re.DOTALL,
    )
    library_body = function_match.group(1) if function_match is not None else ""
    workaround_match = re.search(
        r'if\s*\(\s*CMAKE_CXX_COMPILER_ID STREQUAL "GNU"\s+AND\s+'
        r"CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16\s*\)"
        r"(.*?)endif\(\)",
        library_body,
        re.DOTALL,
    )
    if (
        function_match is None
        or "reflect_configure_library(reflect)" not in cmake
        or workaround_match is None
        or "target_compile_options(${target} PUBLIC -fno-builtin-memcpy)"
        not in workaround_match.group(1)
    ):
        errors.append(
            "CMakeLists.txt GCC 16 ealias workaround must apply "
            "-fno-builtin-memcpy to the reflect library target"
        )

    toolchain = read(root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
    if not toolchain:
        errors.append("missing cmake/toolchains/aarch64-linux-gnu.cmake")
        return
    if 'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CXX}")' in toolchain:
        errors.append(
            "aarch64 toolchain must not set CMAKE_C_COMPILER to the C++ cross driver"
        )
    if 'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CC}")' not in toolchain:
        errors.append(
            "aarch64 toolchain must set CMAKE_C_COMPILER to the C cross compiler"
        )
    if 'set(CMAKE_CXX_COMPILER "${REFLECT_AARCH64_CXX}")' not in toolchain:
        errors.append(
            "aarch64 toolchain must set CMAKE_CXX_COMPILER to the C++ cross compiler"
        )
    for forbidden in ("aarch64-linux-gnu-g++-14", "aarch64-linux-gnu-gcc-14"):
        if forbidden in toolchain:
            errors.append(
                f"aarch64 toolchain must not fall back to GCC 14 driver: {forbidden}"
            )
    if (
        "aarch64-linux-gnu-gcc-16" not in toolchain
        or "aarch64-linux-gnu-g++-16" not in toolchain
    ):
        errors.append("aarch64 toolchain must prefer GCC 16 cross drivers")
    if (
        "$ENV{AARCH64_CC}" not in toolchain
        or "$ENV{AARCH64_CXX}" not in toolchain
    ):
        errors.append(
            "aarch64 toolchain must honor AARCH64_CC and AARCH64_CXX overrides"
        )
    if "major LESS 16" not in toolchain or "GCC 16 or newer" not in toolchain:
        errors.append(
            "aarch64 toolchain must reject GCC 14 and older and require GCC 16"
        )
    if (
        re.search(
            r'if\s*\(\s*NOT\s+"\$\{REFLECT_AARCH64_CC_VERSION_MAJOR\}"\s+'
            r'STREQUAL\s+"\$\{REFLECT_AARCH64_CXX_VERSION_MAJOR\}"\s*\)',
            toolchain,
        )
        is None
    ):
        errors.append(
            "aarch64 toolchain must reject mismatched C and C++ GCC major versions"
        )


def check_tests(root: Path, errors: list[str]) -> None:
    tests_dir = root / "tests"
    actual = {
        path.name
        for path in tests_dir.rglob("test_*.cpp")
        if path.is_file()
    }
    listed = set(TEST_FILE_RE.findall(read(tests_dir / "CMakeLists.txt")))
    for missing in sorted(actual - listed):
        errors.append(f"test source not registered in tests/CMakeLists.txt: {missing}")
    for stale in sorted(listed - actual):
        errors.append(f"tests/CMakeLists.txt lists missing test source: {stale}")

    seen: dict[str, str] = {}
    for path in sorted(tests_dir.rglob("test_*.cpp")):
        if path.name in {"test_harness.cpp", "test_main.cpp"}:
            continue
        markers = 0
        for line_number, line in enumerate(read(path).splitlines(), 1):
            if not line.startswith("// @test "):
                continue
            markers += 1
            match = MARKER_RE.match(line)
            if match is None:
                errors.append(
                    f"invalid test marker at {relative(root, path)}:{line_number}: "
                    f"{line}"
                )
                continue
            name = match.group(1)
            if name in seen:
                errors.append(
                    f"duplicate test marker '{name}' in {relative(root, path)} "
                    f"and {seen[name]}"
                )
            else:
                seen[name] = relative(root, path)
        if markers == 0:
            errors.append(f"test source has no // @test marker: {relative(root, path)}")


def strip_conditional_block(text: str, macro: str) -> str:
    kept: list[str] = []
    depth = 0
    skip_depth: int | None = None
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith(("#if ", "#ifdef ", "#ifndef ")):
            depth += 1
            if skip_depth is None and stripped in (
                f"#ifdef {macro}",
                f"#if defined({macro})",
            ):
                skip_depth = depth
            if skip_depth is None:
                kept.append(line)
            continue
        if stripped.startswith("#endif"):
            if skip_depth is None:
                kept.append(line)
            elif depth == skip_depth:
                skip_depth = None
            depth -= 1
            continue
        if skip_depth is None:
            kept.append(line)
    return "\n".join(kept)


def check_benchmarks(root: Path, errors: list[str]) -> None:
    path = root / "benchmarks" / "bench_against_libs.cpp"
    source = read(path)
    if not source:
        errors.append("missing benchmarks/bench_against_libs.cpp")
        return
    unguarded = strip_conditional_block(source, "REFLECT_BENCH_EXT_LIBS")
    for definition, name in (
        ("bool for_each_ndjson_line(", "for_each_ndjson_line"),
        ("std::optional<std::uint64_t> semantic_hash_json(", "semantic_hash_json"),
    ):
        if definition not in unguarded:
            errors.append(
                "benchmarks/bench_against_libs.cpp must define "
                f"{name} outside REFLECT_BENCH_EXT_LIBS"
            )


def check_cmake_build_contract(root: Path, errors: list[str]) -> None:
    cmake = read(root / "CMakeLists.txt")
    warning_function = re.search(
        r"function\(\s*reflect_enable_project_warnings\b(.*?)\nendfunction\(\)",
        cmake,
        re.DOTALL,
    )
    if warning_function is None:
        errors.append("CMakeLists.txt missing reflect_enable_project_warnings helper")
    else:
        body = warning_function.group(1)
        if "target_compile_options" not in body:
            errors.append(
                "reflect_enable_project_warnings must set target compile options"
            )
        for visibility in re.finditer(
            r"target_compile_options\s*\(\s*\$\{target\}\s+(PUBLIC|PRIVATE|INTERFACE)",
            body,
        ):
            if visibility.group(1) != "PRIVATE":
                errors.append(
                    "reflect_enable_project_warnings must apply warning flags PRIVATE"
                )
    library_function = re.search(
        r"function\(\s*reflect_configure_library\b(.*?)\nendfunction\(\)",
        cmake,
        re.DOTALL,
    )
    if library_function is None or (
        "reflect_enable_project_warnings(${target})"
        not in library_function.group(1)
    ):
        errors.append(
            "reflect_configure_library must apply "
            "reflect_enable_project_warnings(${target})"
        )
    warning_tokens = (
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        "-Werror",
        "/W4",
        "/WX",
        "/permissive-",
    )
    for block in re.finditer(r"target_compile_options\s*\(([^)]*)\)", cmake, re.DOTALL):
        contents = block.group(1)
        if re.search(r"\b(PUBLIC|INTERFACE)\b", contents) and any(
            token in contents for token in warning_tokens
        ):
            errors.append(
                "CMakeLists.txt must not expose warning flags through PUBLIC or "
                "INTERFACE compile options"
            )
    for path, required in (
        (
            "tests/CMakeLists.txt",
            "reflect_enable_project_warnings(reflect_tests)",
        ),
        (
            "examples/CMakeLists.txt",
            "reflect_enable_project_warnings(${target})",
        ),
        (
            "benchmarks/CMakeLists.txt",
            "reflect_enable_project_warnings(${name})",
        ),
        (
            "tools/CMakeLists.txt",
            "reflect_enable_project_warnings(reflectsan_tool)",
        ),
        (
            "tests/fuzz/CMakeLists.txt",
            "reflect_enable_project_warnings(${target})",
        ),
    ):
        if required not in read(root / path):
            errors.append(
                f"{path} must apply reflect_enable_project_warnings: {required}"
            )

    runtime_properties = re.search(
        r"set_target_properties\s*\(\s*reflectsan_rt\b(.*?)\n\s*\)",
        cmake,
        re.DOTALL,
    )
    if runtime_properties is None:
        errors.append("CMakeLists.txt missing set_target_properties for reflectsan_rt")
    else:
        properties = runtime_properties.group(1)
        for property_text in (
            "CXX_STANDARD 17",
            "CXX_STANDARD_REQUIRED ON",
            "CXX_EXTENSIONS OFF",
            "CXX_SCAN_FOR_MODULES OFF",
        ):
            if property_text not in properties:
                errors.append(
                    f"reflectsan_rt must set target property: {property_text}"
                )
    if "target_compile_features(reflectsan_rt" in cmake:
        errors.append(
            "reflectsan_rt must not rely on target_compile_features for its "
            "C++17 standard"
        )


def check_fuzzing(root: Path, errors: list[str]) -> None:
    expected = {
        "fuzz_beve",
        "fuzz_json_dom_clean",
        "fuzz_json_ondemand",
        "fuzz_json_stream_patch",
        "fuzz_json_typed_builder",
    }
    fuzz_cmake = read(root / "tests" / "fuzz" / "CMakeLists.txt")
    project_cmake = read(root / "CMakeLists.txt")
    for token, message in (
        (
            "-fsanitize=fuzzer-no-link,address,undefined",
            "fuzz compile options must include -fsanitize=fuzzer-no-link,address,undefined",
        ),
        (
            "-fsanitize=fuzzer,address,undefined",
            "fuzz link options must include -fsanitize=fuzzer,address,undefined",
        ),
        (
            "target_compile_options(reflect_fuzz PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})",
            "reflect_fuzz must use shared fuzz compile sanitizer options",
        ),
        (
            "target_compile_options(${target} PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})",
            "fuzzer targets must use shared fuzz compile sanitizer options",
        ),
        (
            "target_link_options(${target} PRIVATE ${REFLECT_FUZZ_LINK_OPTIONS})",
            "fuzzer targets must use shared fuzz link sanitizer options",
        ),
        (
            "target_link_libraries(${target} PRIVATE reflect_fuzz)",
            "fuzzer targets must link reflect_fuzz",
        ),
    ):
        if token not in fuzz_cmake:
            errors.append(message)
    if re.search(
        r"target_(?:compile|link)_options\s*\(\s*reflect\s+"
        r"(PUBLIC|PRIVATE|INTERFACE)\b[^)]*(?:-fsanitize=|REFLECT_FUZZ_)",
        fuzz_cmake,
        re.DOTALL,
    ):
        errors.append(
            "tests/fuzz/CMakeLists.txt must not instrument the shared reflect target"
        )
    for token in ("add_library(reflect_fuzz)", "reflect_configure_library(reflect_fuzz)"):
        if token not in project_cmake:
            errors.append(f"CMakeLists.txt missing fuzzer library target setup: {token}")
    for target in sorted(expected):
        if not (root / "tests" / "fuzz" / f"{target}.cpp").is_file():
            errors.append(f"missing fuzzer source: tests/fuzz/{target}.cpp")
        if target not in fuzz_cmake:
            errors.append(f"fuzzer target missing from tests/fuzz/CMakeLists.txt: {target}")
    workflow = read(root / ".github" / "workflows" / "fuzz.yml")
    if "workflow_dispatch:" not in workflow:
        errors.append("fuzz workflow must support workflow_dispatch")
    if '-DCMAKE_CXX_FLAGS="-fsanitize=' in workflow:
        errors.append(
            "fuzz workflow must not inject sanitizer flags through CMAKE_CXX_FLAGS"
        )
    for target in sorted(expected):
        if target not in workflow:
            errors.append(f"fuzz workflow does not mention fuzzer target: {target}")
    stress = read(root / ".github" / "workflows" / "stress.yml")
    if "sanitize" not in stress or "ASan" not in stress:
        errors.append("stress workflow must run ASan+UBSan jobs")
    if stress.count("compiler: clang") < 1 or stress.count("compiler: gcc") < 1:
        errors.append("stress workflow must cover Clang and GCC sanitizers")


LABEL_TOKEN_RE = re.compile(
    r"^(?:"
    r"(?:type|area|status|priority|review|compiler|platform|merge): "
    r"[A-Za-z0-9][A-Za-z0-9 -]*"
    r"|needs [A-Za-z][A-Za-z0-9 -]*"
    r"|do not merge"
    r"|merge when green"
    r"|codeql"
    r"|skip-changelog"
    r"|todo"
    r"|accessibility"
    r"|regression"
    r"|good first issue"
    r"|help wanted"
    r"|discussion"
    r"|question"
    r"|RFC"
    r"|design"
    r"|idea"
    r"|c\+\+26"
    r"|blocked upstream"
    r")$"
)
WORKFLOW_LABEL_CONDITION_RE = re.compile(
    r"contains\(\s*github\.event\.pull_request\.labels\.\*\.name\s*,\s*"
    r"['\"]([^'\"]+)['\"]\s*\)"
)
WORKFLOW_CLI_LABEL_RE = re.compile(r"--(?:add-)?label\s+['\"]([^'\"]+)['\"]")


def check_labels(root: Path, errors: list[str]) -> None:
    labels_path = root / ".github" / "labels.json"
    try:
        labels = json.loads(read(labels_path))
    except json.JSONDecodeError as problem:
        errors.append(f".github/labels.json is not valid JSON: {problem}")
        return
    if not isinstance(labels, list):
        errors.append(".github/labels.json must be a JSON array")
        return
    names: set[str] = set()
    for index, entry in enumerate(labels):
        if not isinstance(entry, dict):
            errors.append(f".github/labels.json entry {index} must be an object")
            continue
        name = entry.get("name")
        if not isinstance(name, str) or not name.strip():
            errors.append(f".github/labels.json entry {index} missing name")
            continue
        if name != name.strip():
            errors.append(
                f".github/labels.json label name has surrounding whitespace: {name!r}"
            )
        if name in names:
            errors.append(f".github/labels.json duplicate label: {name}")
        names.add(name)
        color = entry.get("color")
        if not isinstance(color, str) or re.fullmatch(r"[0-9a-fA-F]{6}", color) is None:
            errors.append(
                f".github/labels.json label {name} has invalid color: {color!r}"
            )
        description = entry.get("description")
        if not isinstance(description, str) or not description.strip():
            errors.append(
                f".github/labels.json label {name} missing description"
            )
    for required in (
        "type: bug",
        "type: feature",
        "type: tests",
        "type: ci",
        "area: json",
        "area: api",
        "area: tests",
        "area: docs",
        "area: reflection",
        "area: ci",
        "skip-changelog",
        "needs reflectsan",
        "needs fuzzing",
        "needs benchmark",
        "codeql",
        "do not merge",
        "merge when green",
        "todo",
    ):
        if required not in names:
            errors.append(f".github/labels.json missing required label: {required}")
    if not any(name.startswith("type:") for name in names):
        errors.append(".github/labels.json has no type:* labels")
    if not any(name.startswith("area:") for name in names):
        errors.append(".github/labels.json has no area:* labels")
    contributing_text = read(root / "CONTRIBUTING.md")
    contributing = " ".join(contributing_text.split())
    for phrase in (
        "must carry at least one `type:` label and at least one `area:` label",
    ):
        if phrase not in contributing:
            errors.append(f"CONTRIBUTING.md missing label policy phrase: {phrase}")
    labels_section = re.search(
        r"(?ms)^## Labels\s*$(.*?)^## ", contributing_text
    )
    if labels_section is None:
        errors.append("CONTRIBUTING.md missing Labels section")
    else:
        for raw_token in re.findall(r"`([^`]+)`", labels_section.group(1)):
            token = " ".join(raw_token.split())
            if "*" in token or token in {"type:", "area:"}:
                continue
            if LABEL_TOKEN_RE.match(token) and token not in names:
                errors.append(
                    f"CONTRIBUTING.md documents label missing from catalog: {token}"
                )
    for path in sorted((root / ".github" / "workflows").glob("*.yml")):
        workflow_text = read(path)
        referenced = set(WORKFLOW_LABEL_CONDITION_RE.findall(workflow_text))
        referenced.update(WORKFLOW_CLI_LABEL_RE.findall(workflow_text))
        for label in sorted(referenced):
            if label and label not in names:
                errors.append(
                    f"workflow {path.name} references label missing from catalog: "
                    f"{label}"
                )
    if "skip-changelog" not in read(root / "scripts" / "ci" / "update_changelog.py"):
        errors.append(
            "scripts/ci/update_changelog.py must honor the skip-changelog label"
        )
    template = read(root / ".github" / "pull_request_template.md")
    if "Labels applied" not in template:
        errors.append("PR template missing mandatory labels checklist item")
    guard = read(root / ".github" / "workflows" / "label-guard.yml")
    if "pull_request_target:" not in guard:
        errors.append("label-guard workflow must use pull_request_target")
    if "type:" not in guard or "area:" not in guard:
        errors.append("label-guard workflow must enforce type: and area: labels")


DETERMINISM_SOURCE_ROOTS = ("src", "runtime", "tools")
DETERMINISM_SOURCE_SUFFIXES = (".cppm", ".cpp")


def check_determinism(root: Path, errors: list[str]) -> None:
    sources: set[Path] = set()
    for directory in DETERMINISM_SOURCE_ROOTS:
        base = root / directory
        if not base.is_dir():
            continue
        for suffix in DETERMINISM_SOURCE_SUFFIXES:
            for path in base.rglob(f"*{suffix}"):
                if path.is_file():
                    sources.add(path)
    for path in sorted(sources, key=lambda item: relative(root, item)):
        code = code_text(read(path))
        for pattern, description in (
            (FORBIDDEN_ENTROPY_RE, "nondeterministic entropy/time API"),
            (FORBIDDEN_HEURISTIC_RE, "heuristic-style function"),
        ):
            match = pattern.search(code)
            if match is not None:
                errors.append(
                    f"{description} '{match.group(0).strip()}' in "
                    f"{relative(root, path)}"
                )


def check_docs(root: Path, errors: list[str]) -> None:
    api_reference = read(root / "docs" / "api-reference.md")
    for path in sorted((root / "src").rglob("*.cppm")):
        if not path.is_file():
            continue
        match = MODULE_RE.search(read(path))
        if match is None:
            continue
        module = match.group(1)
        if ":" in module:
            continue
        if module not in api_reference:
            errors.append(f"docs/api-reference.md does not document module: {module}")
    readme = read(root / "README.md")
    for target in ("docs/api-reference.md", "docs/usage.md", "CONTRIBUTING.md"):
        if target not in readme:
            errors.append(f"README.md missing link to {target}")


def check_ci_manifest(root: Path, errors: list[str]) -> None:
    manifest_path = root / ".github" / "ci_manifest.json"
    if not manifest_path.is_file():
        errors.append("missing .github/ci_manifest.json")
        return
    try:
        ci_gate = load_ci_gate()
        manifest = ci_gate.load_manifest(manifest_path)
    except Exception as problem:
        errors.append(f".github/ci_manifest.json invalid: {problem}")
        return

    gate = manifest["gate"]
    if gate["required_context"] != "CI gate":
        errors.append("ci manifest gate.required_context must be CI gate")
    if gate["app_id"] != 15368:
        errors.append("ci manifest gate.app_id must be 15368")

    manifest_ci = read(root / ".github" / "workflows" / "ci.yml")
    manifest_blocks = job_blocks(manifest_ci)
    manifest_plan_block = manifest_blocks.get("plan", "")
    gate_job_name = manifest["jobs"]["gate"]["workflow_job"]
    manifest_gate_block = manifest_blocks.get(gate_job_name, "")
    budgets = manifest["budgets"]
    for kind in budgets["kinds"]:
        flat = f"budget_{kind}"
        if flat not in budgets["outputs"]:
            errors.append(f"ci manifest budgets.outputs missing flat output: {flat}")
    for job in budgets["job_timeouts"]:
        flat = f"job_timeout_{job}"
        if flat not in budgets["outputs"]:
            errors.append(f"ci manifest budgets.outputs missing flat output: {flat}")
    for output in budgets["outputs"]:
        token = f"${{{{ steps.select.outputs.{output} }}}}"
        if token not in manifest_plan_block:
            errors.append(f"ci.yml missing select output: {output}")
    for output in budgets["gate_outputs"]:
        token = f"${{{{ needs.plan.outputs.{output} }}}}"
        if token not in manifest_gate_block:
            errors.append(f"ci.yml missing plan output: {output}")
    for wiring in (
        "fromJSON(needs.plan.outputs.job_timeout_test)",
        "fromJSON(needs.plan.outputs.job_timeout_arm64)",
        "fromJSON(needs.plan.outputs.job_timeout_sanitize)",
        "needs.plan.outputs.budget_reflectsan",
        "timeout --signal=TERM --kill-after=10",
    ):
        if wiring not in manifest_ci:
            errors.append(f"ci.yml missing adaptive timeout wiring: {wiring}")
    try:
        select_tests = load_select_tests()
        expected_parity = [
            ("kinds", budgets["kinds"], list(select_tests.BUDGET_KINDS)),
            ("floors", budgets["floors"], select_tests.BUDGET_FLOORS),
            ("ceilings", budgets["ceilings"], select_tests.BUDGET_CEILINGS),
            ("rows", budgets["rows"], select_tests.BUDGET_ROWS),
            ("priority_order", budgets["priority_order"], list(select_tests.PRIORITY_ORDER)),
            ("priority_bonus", budgets["priority_bonus"], select_tests.PRIORITY_BUDGET_BONUS),
            ("setup_minutes", budgets["setup_minutes"], select_tests.JOB_SETUP_MINUTES),
            ("job_timeouts", budgets["job_timeouts"], select_tests.JOB_TIMEOUT_PHASES),
        ]
        for name, manifest_value, selector_value in expected_parity:
            if manifest_value != selector_value:
                errors.append(f"ci manifest budget model drift: {name}")
        if set(budgets["bonus_priorities"]) != {"critical", "high"}:
            errors.append("ci manifest budget model drift: bonus_priorities")
        for row_name, row_values in budgets["rows"].items():
            if row_values["reflectsan"] < max(
                row_values["asan"], row_values["ubsan"]
            ):
                errors.append(
                    f"ci manifest budget model drift: reflectsan below sanitizer in row {row_name}"
                )
        if budgets["priority_bonus"]["reflectsan"] < max(
            budgets["priority_bonus"]["asan"], budgets["priority_bonus"]["ubsan"]
        ):
            errors.append(
                "ci manifest budget model drift: reflectsan priority bonus below sanitizer"
            )
        expected_timeouts = {
            "test": ["normal"],
            "arm64": ["normal"],
            "sanitize": [["asan", "ubsan"], ["reflectsan"]],
            "reflectsan": ["reflectsan"],
            "fuzz": ["fuzz"],
            "stress": ["stress"],
        }
        if budgets["job_timeouts"] != expected_timeouts:
            errors.append("ci manifest budget model drift: job_timeouts")
        automerge_config = manifest.get("automerge", {})
        manifest_labels = manifest["labels"]
        selector_parity = [
            ("default_merge_policy", manifest_labels["default_merge_policy"], select_tests.DEFAULT_MERGE_POLICY),
            ("merge_conflict", manifest_labels["merge_conflict"], select_tests.MERGE_CONFLICT_POLICY),
            ("required_label", automerge_config.get("required_label"), select_tests.MERGE_INSTRUCTION_LABEL),
            ("hold_label", automerge_config.get("hold_label"), select_tests.HOLD_MERGE_LABEL),
            ("merge_method", automerge_config.get("merge_method"), select_tests.DEFAULT_MERGE_POLICY),
            ("merge_choices", manifest_labels["merge_choices"], select_tests.MERGE_LABELS),
        ]
        for name, manifest_value, selector_value in selector_parity:
            if manifest_value != selector_value:
                errors.append(f"ci manifest selector parity drift: {name}")
    except Exception as problem:
        errors.append(f"cannot verify budget model parity: {problem}")

    ci = read(root / ".github" / "workflows" / "ci.yml")
    for entry in manifest["jobs"]["always"]:
        if entry["name"] not in ci:
            errors.append(f"ci.yml missing manifest job name: {entry['name']}")
    for entry in manifest["jobs"]["conditional"]:
        if entry["name"] not in ci:
            errors.append(f"ci.yml missing manifest job name: {entry['name']}")
    for entry in manifest["jobs"]["build"]:
        if entry["name"] not in ci:
            errors.append(f"ci.yml missing manifest job name: {entry['name']}")
        if f"  {entry['workflow_job']}:" not in ci:
            errors.append(
                f"ci.yml missing manifest workflow job: {entry['workflow_job']}"
            )
    gate_job = manifest["jobs"]["gate"]
    if gate_job["name"] not in ci:
        errors.append(f"ci.yml missing manifest gate job name: {gate_job['name']}")
    if f"  {gate_job['workflow_job']}:" not in ci:
        errors.append(
            f"ci.yml missing manifest gate workflow job: {gate_job['workflow_job']}"
        )

    gate_start = ci.find(f"\n  {gate_job['workflow_job']}:\n")
    gate_block = ci[gate_start:] if gate_start >= 0 else ""
    needs_match = re.search(r"^\s+needs:\s*\[([^\]]+)\]", gate_block, re.MULTILINE)
    if needs_match is None:
        errors.append("ci.yml gate job must define needs list")
    else:
        needs = {item.strip() for item in needs_match.group(1).split(",") if item.strip()}
        expected_needs = {entry["key"] for entry in manifest["jobs"]["always"]}
        expected_needs.update(entry["key"] for entry in manifest["jobs"]["conditional"])
        expected_needs.update(entry["workflow_job"] for entry in manifest["jobs"]["build"])
        missing_needs = sorted(expected_needs - needs)
        if missing_needs:
            errors.append("ci.yml gate job missing needs: " + ", ".join(missing_needs))
    if "if: always()" not in gate_block:
        errors.append("ci.yml gate job must use if: always()")

    catalog = read(root / manifest["labels"]["catalog"])
    try:
        catalog_entries = json.loads(catalog)
    except json.JSONDecodeError as problem:
        errors.append(f"label catalog is not valid JSON: {problem}")
        catalog_names: set[str] = set()
    else:
        catalog_names = {
            entry.get("name")
            for entry in catalog_entries
            if isinstance(entry, dict) and isinstance(entry.get("name"), str)
        }
    labels = manifest["labels"]
    mapped_labels = set(labels["full"])
    mapped_labels.update(labels["area_suites"])
    mapped_labels.update(labels["type_suites"])
    mapped_labels.update(labels.get("suite_labels", {}))
    mapped_labels.update(labels["merge_choices"])
    mapped_labels.update(labels["external"])
    mapped_labels.add(labels["hold"])
    mapped_labels.add(labels["merge_instruction"])
    for label in sorted(mapped_labels):
        if label not in catalog_names:
            errors.append(f"ci manifest label missing from catalog: {label}")

    known_suites = {"unit", "examples"}
    for path in sorted((root / "tests").rglob("test_*.cpp")):
        for line in read(path).splitlines():
            if not line.startswith("// @test "):
                continue
            name = line[len("// @test ") :].strip()
            if name:
                known_suites.add(name.split(".", 1)[0])
    suite_names = set(manifest["build_always_suites"])
    for rule in manifest["paths"]:
        suite_names.update(rule.get("suites", []))
        if "exact" in rule:
            if not (root / rule["exact"]).is_file():
                errors.append(
                    f"ci manifest path does not exist: {rule['exact']}"
                )
        else:
            prefix = rule["prefix"]
            target = root / prefix.rstrip("/") if prefix else root
            if prefix and not target.exists():
                errors.append(
                    f"ci manifest path does not exist: {prefix}"
                )
    for label, suites in labels["area_suites"].items():
        suite_names.update(suites)
    for label, suites in labels["type_suites"].items():
        suite_names.update(suites)
    for label, suites in labels.get("suite_labels", {}).items():
        suite_names.update(suites)
    for suite in sorted(suite_names):
        if suite not in known_suites:
            errors.append(f"ci manifest suite has no CTest label: {suite}")

    job_keys = {
        entry["key"]
        for group in ("always", "conditional", "build")
        for entry in manifest["jobs"][group]
    }
    job_keys.add(manifest["jobs"]["gate"]["key"])
    for entry in manifest["tool_self_tests"]:
        test_path = root / entry["path"]
        if not test_path.is_file():
            errors.append(f"ci manifest self-test missing: {entry['path']}")
        filename = Path(entry["path"]).name
        if filename not in ci:
            errors.append(f"ci.yml missing required self-test: {entry['path']}")
        if entry["job"] not in job_keys:
            errors.append(
                f"ci manifest self-test job is unknown: {entry['path']} -> {entry['job']}"
            )


def job_blocks(workflow_text: str) -> dict[str, str]:
    """Split a workflow into job-name to job-block sections."""
    blocks: dict[str, str] = {}
    current: str | None = None
    lines: list[str] = []
    for line in workflow_text.splitlines(keepends=True):
        header = re.match(r"^  ([A-Za-z0-9_-]+):\s*$", line)
        if header is not None:
            if current is not None:
                blocks[current] = "".join(lines)
            current = header.group(1)
            lines = [line]
        elif current is not None:
            lines.append(line)
    if current is not None:
        blocks[current] = "".join(lines)
    return blocks


def budget_env_references(block: str, kinds: list[str]) -> set[str]:
    """Return plan budget outputs wired into env variables in a job block."""
    allowed = {f"budget_{kind}" for kind in kinds}
    refs = set(
        re.findall(
            r"^[ \t]+[A-Z0-9_]*BUDGET[A-Z0-9_]*:[ \t]*"
            r"\$\{\{[ \t]*needs\.plan\.outputs\.(budget_[a-z]+)[ \t]*\}\}",
            block,
            re.MULTILINE,
        )
    )
    return refs & allowed


def check_workflow_budgets(root: Path, errors: list[str]) -> None:
    """Verify CI, Fuzz, and stress consume validated manifest-derived budgets."""
    manifest_path = root / ".github" / "ci_manifest.json"
    try:
        manifest = json.loads(read(manifest_path))
        workflows = manifest["budgets"]["workflows"]
        budgets = manifest["budgets"]
    except (KeyError, TypeError, json.JSONDecodeError):
        return
    if not isinstance(workflows, dict) or not isinstance(budgets, dict):
        return
    kinds = budgets.get("kinds")
    if not isinstance(kinds, list) or not all(isinstance(kind, str) for kind in kinds):
        return
    for key in ("fuzz", "stress"):
        entry = workflows.get(key)
        if not isinstance(entry, dict):
            errors.append(f"ci manifest missing workflow budget contract: {key}")
            continue
        workflow_name = entry.get("workflow")
        plan_job = entry.get("plan_job")
        target_job = entry.get("target_job")
        kind = entry.get("kind")
        if not all(
            isinstance(value, str) and value
            for value in (workflow_name, plan_job, target_job, kind)
        ):
            errors.append(f"ci manifest workflow budget contract incomplete: {key}")
            continue
        workflow_path = root / ".github" / "workflows" / workflow_name
        workflow_text = read(workflow_path)
        if not workflow_text:
            errors.append(
                f"missing workflow budget file: .github/workflows/{workflow_name}"
            )
            continue
        prefix = f"{workflow_name} workflow budget wiring"
        required_items = (
            "scripts/ci/select_tests.py",
            "scripts/ci/workflow_budget.py",
            f"--workflow {key}",
            "--plan-outputs plan.outputs",
            f"steps.validate.outputs.budget_{kind}",
            f"steps.validate.outputs.job_timeout_{kind}",
            f"needs.plan.outputs.budget_{kind}",
            f"fromJSON(needs.plan.outputs.job_timeout_{kind}",
            f"missing or malformed {key} budget",
            "timeout --signal=TERM --kill-after=10",
            f"  {plan_job}:",
            f"  {target_job}:",
            f"needs: {plan_job}",
            str(entry.get("manual_input", "")),
        )
        for required in required_items:
            if required not in workflow_text:
                errors.append(f"{prefix} missing: {required}")
        trigger = entry.get("trigger")
        if trigger == "pull_request" and "pull_request:" not in workflow_text:
            errors.append(f"{prefix} must support pull_request triggers")
        if trigger == "workflow_dispatch" and "workflow_dispatch:" not in workflow_text:
            errors.append(f"{prefix} must support workflow_dispatch")
        plan_mode = entry.get("plan_mode")
        if plan_mode == "full" and "__all__" not in workflow_text:
            errors.append(f"{prefix} must plan from __all__ full-suite input")
        if plan_mode == "pull_request" and "git diff --name-only" not in workflow_text:
            errors.append(f"{prefix} must plan from pull request changed files")
        manual_default = entry.get("manual_default_minutes")
        manual_max = entry.get("manual_max_minutes")
        if isinstance(manual_default, int):
            default_token = f'default: "{manual_default}"'
            if default_token not in workflow_text:
                errors.append(
                    f"{prefix} missing manual default: {default_token}"
                )
        if isinstance(manual_max, int):
            maximum_token = f"maximum {manual_max}"
            if maximum_token not in workflow_text:
                errors.append(
                    f"{prefix} missing manual maximum: {maximum_token}"
                )
        blocks = job_blocks(workflow_text)
        plan_block = blocks.get(plan_job, "")
        target_block = blocks.get(target_job, "")
        if not plan_block:
            errors.append(f"{prefix} missing plan job block: {plan_job}")
        if not target_block:
            errors.append(f"{prefix} missing target job block: {target_job}")
        for output in (f"budget_{kind}", f"job_timeout_{kind}"):
            declaration = f"{output}: ${{{{ steps.validate.outputs.{output} }}}}"
            if declaration not in plan_block:
                errors.append(f"{prefix} missing plan output: {declaration}")
        if plan_mode == "full":
            if "--mode dispatch" not in plan_block:
                errors.append(f"{prefix} plan job must validate in dispatch mode")
        elif plan_mode == "pull_request":
            for token in ('mode="plan"', 'mode="dispatch"', '--mode "${mode}"'):
                if token not in plan_block:
                    errors.append(f"{prefix} plan job missing mode wiring: {token}")
        if isinstance(manual_default, int):
            setup_minutes = budgets.get("setup_minutes")
            if isinstance(setup_minutes, int):
                fallback = manual_default + setup_minutes
                timeout_line = (
                    f"timeout-minutes: ${{{{ fromJSON("
                    f"needs.plan.outputs.job_timeout_{kind} || {fallback}) }}}}"
                )
                if timeout_line not in target_block:
                    errors.append(
                        f"{prefix} target job timeout ceiling mismatch: {timeout_line}"
                    )
        expected_refs = {f"budget_{kind}"}
        actual_refs = budget_env_references(target_block, kinds)
        if actual_refs != expected_refs:
            errors.append(
                f"{prefix} step budget wiring mismatch: expected "
                f"{sorted(expected_refs)}, got {sorted(actual_refs)}"
            )
        common_step_wiring = (
            "budget_seconds=$((budget_minutes * 60))",
            "timeout --signal=TERM --kill-after=10",
        )
        for token in common_step_wiring:
            if token not in target_block:
                errors.append(f"{prefix} step timeout wiring missing: {token}")
        if key == "fuzz":
            for token in (
                "hang_guard_seconds=$((budget_seconds + 60))",
                'timeout --signal=TERM --kill-after=10 "${hang_guard_seconds}"',
                '-max_total_time="${budget_seconds}"',
            ):
                if token not in target_block:
                    errors.append(f"{prefix} fuzz step timeout wiring missing: {token}")
        elif key == "stress":
            for token in (
                'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
                "elapsed_seconds < budget_seconds",
                "exit 0",
            ):
                if token not in target_block:
                    errors.append(
                        f"{prefix} stress step timeout wiring missing: {token}"
                    )
    stress_text = read(root / ".github" / "workflows" / "stress.yml")
    if "pull_request:" in stress_text:
        errors.append("stress workflow must remain dispatch-only")
    if "status" in stress_text and "124" not in stress_text:
        errors.append("stress workflow must handle timeout exit code 124")
    if "status" in stress_text and "137" not in stress_text:
        errors.append("stress workflow must handle timeout exit code 137")
    ci = read(root / ".github" / "workflows" / "ci.yml")
    ci_blocks = job_blocks(ci)
    plan_block = ci_blocks.get("plan", "")
    plan_job_timeouts = budgets.get("job_timeouts")
    if isinstance(plan_job_timeouts, dict):
        for job, sources in plan_job_timeouts.items():
            if job in {"fuzz", "stress"}:
                continue
            block = ci_blocks.get(job)
            if block is None:
                if job == "reflectsan":
                    continue
                errors.append(f"ci.yml missing budget job block: {job}")
                continue
            timeout_line = (
                f"timeout-minutes: ${{{{ fromJSON("
                f"needs.plan.outputs.job_timeout_{job}) }}}}"
            )
            if timeout_line not in block:
                errors.append(
                    f"ci.yml job {job} timeout ceiling mismatch: {timeout_line}"
                )
            output_line = (
                f"job_timeout_{job}: ${{{{ "
                f"steps.select.outputs.job_timeout_{job} }}}}"
            )
            if output_line not in plan_block:
                errors.append(f"ci.yml plan job missing output: {output_line}")
            phases = (
                [sources]
                if sources and all(isinstance(item, str) for item in sources)
                else sources
            )
            expected_refs = {
                f"budget_{source}"
                for phase in phases
                for source in phase
            }
            actual_refs = budget_env_references(block, kinds)
            if actual_refs != expected_refs:
                errors.append(
                    f"ci.yml job {job} step budget wiring mismatch: expected "
                    f"{sorted(expected_refs)}, got {sorted(actual_refs)}"
                )
            for token in (
                "budget_seconds=$((budget_minutes * 60))",
                'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
            ):
                if token not in block:
                    errors.append(
                        f"ci.yml job {job} step timeout wiring missing: {token}"
                    )
            if (
                max(len(phase) for phase in phases) > 1
                and '-gt "${budget_minutes}"' not in block
            ):
                errors.append(
                    f"ci.yml job {job} step timeout must use the largest budget"
                )
            if job == "sanitize":
                for token in (
                    "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
                    "missing positive ReflectSan budget for a build job",
                    'ctest --test-dir build/reflectsan -L "^(${labels}|sanitize)$" --output-on-failure',
                    "ReflectSan test budget of ${budget_minutes} minutes was exceeded",
                    "REFLECTSAN_ENABLE=ON",
                    "REFLECTSAN_WITNESS=ON",
                    "REFLECTSAN_MODE=full",
                    "REFLECT_BUILD_TOOLS=ON",
                    "REFLECT_WARNINGS_AS_ERRORS=ON",
                    "-fno-builtin-memcpy",
                ):
                    if token not in block:
                        errors.append(
                            f"ci.yml sanitize job ReflectSan wiring missing: {token}"
                        )
    if "\n  reflectsan:\n" in ci:
        reflectsan_block = ci_blocks.get("reflectsan", "")
        for required in (
            "needs.plan.outputs.budget_reflectsan",
            "fromJSON(needs.plan.outputs.job_timeout_reflectsan)",
        ):
            if required not in reflectsan_block:
                errors.append(f"ci.yml reflectsan job missing budget wiring: {required}")


def check_reflectsan_workflow(root: Path, errors: list[str]) -> None:
    """Verify the opt-in ReflectSan workflow stays separate from the gate."""
    path = root / ".github" / "workflows" / "reflectsan.yml"
    workflow = read(path)
    if not workflow:
        errors.append("missing .github/workflows/reflectsan.yml")
        return
    blocks = job_blocks(workflow)
    plan_block = blocks.get("plan", "")
    target_block = blocks.get("reflectsan", "")
    if not plan_block:
        errors.append("reflectsan.yml missing plan job block: plan")
    if not target_block:
        errors.append("reflectsan.yml missing target job block: reflectsan")
    for required in (
        "needs reflectsan",
        "workflow_dispatch:",
        "pull_request:",
        "fetch-depth: 0",
        "scripts/ci/select_tests.py",
        "--labels-file pr-labels.json",
        "__all__",
        "budget_reflectsan: ${{ steps.select.outputs.budget_reflectsan }}",
        "job_timeout_reflectsan: ${{ steps.select.outputs.job_timeout_reflectsan }}",
    ):
        if required not in workflow:
            errors.append(f"reflectsan.yml missing required item: {required}")
    for required in (
        "budget_reflectsan: ${{ steps.select.outputs.budget_reflectsan }}",
        "job_timeout_reflectsan: ${{ steps.select.outputs.job_timeout_reflectsan }}",
    ):
        if required not in plan_block:
            errors.append(f"reflectsan.yml plan job missing output: {required}")
    for required in (
        "if: needs.plan.outputs.run_build == 'true'",
        "timeout-minutes: ${{ fromJSON(needs.plan.outputs.job_timeout_reflectsan) }}",
        "REFLECTSAN_BUDGET_MINUTES: ${{ needs.plan.outputs.budget_reflectsan }}",
        "missing or malformed ReflectSan budget",
        "budget_seconds=$((budget_minutes * 60))",
        'timeout --signal=TERM --kill-after=10 "${budget_seconds}"',
        "ReflectSan budget of ${budget_minutes} minutes was exceeded",
        "REFLECTSAN_ENABLE=ON",
        "REFLECTSAN_WITNESS=ON",
        "REFLECTSAN_MODE=\"${MODE}\"",
        "REFLECT_BUILD_FUZZERS=ON",
        "mode=fuzz,artifact_dir=",
        "-runs=1",
        '-max_total_time="${seed_timeout_seconds}"',
        "-timeout=30",
        "remaining_seconds=$((budget_seconds - SECONDS))",
        "seed_timeout_seconds=$((remaining_seconds < 60 ? remaining_seconds : 60))",
        "Clang 23 ReflectSan full",
        "Clang 23 ReflectSan fuzz",
        "GCC 16 ReflectSan witness",
        "reflectsan_artifact_probe",
        "actions/upload-artifact@v7",
        "if: always()",
        "artifacts/",
        "build/reflectsan/reflectsan-artifacts/",
    ):
        if required not in target_block:
            errors.append(f"reflectsan.yml target job missing required item: {required}")
    ci = read(root / ".github" / "workflows" / "ci.yml")
    if "\n  reflectsan:\n" in ci:
        errors.append(
            "ci.yml must keep ReflectSan jobs in the opt-in workflow to preserve "
            "trusted gate job expectations"
        )


def load_canary_release():
    path = Path(__file__).resolve().parent / "canary_release.py"
    spec = importlib.util.spec_from_file_location("reflect_canary_release", path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules["reflect_canary_release"] = module
    spec.loader.exec_module(module)
    return module


def check_release_policy(root: Path, errors: list[str]) -> None:
    """Validate the release policy and its workflow schedule wiring."""
    policy_path = root / ".github" / "release-policy.json"
    try:
        canary_release = load_canary_release()
        policy = canary_release.load_release_policy(policy_path)
    except Exception as problem:
        errors.append(f".github/release-policy.json invalid: {problem}")
        return
    try:
        canary_release.project_version(text=read(root / "CMakeLists.txt"))
    except Exception as problem:
        errors.append(f"project version invalid for release policy: {problem}")
    workflow = read(root / ".github" / "workflows" / "canary-release.yml")
    if not workflow:
        errors.append("missing .github/workflows/canary-release.yml")
        return
    crons: list[str] = []
    for match in re.finditer(
        r"""(?m)^\s*-\s*cron:\s*(?:"([^"]*)"|'([^']*)'|([^#\s]+))""",
        workflow,
    ):
        value = next(
            group for group in match.groups() if group is not None
        )
        crons.append(value)
    if not crons:
        errors.append("canary-release.yml missing schedule cron")
        return
    if len(crons) != 1:
        errors.append("canary-release.yml must define exactly one schedule cron")
        return
    fields = crons[0].split()
    if len(fields) != 5:
        errors.append(
            f"canary-release.yml cron must have five fields: {crons[0]}"
        )
        return
    minute, hour, day, month, weekday = fields
    if (
        not minute.isdigit()
        or hour != "*"
        or (day, month, weekday) != ("*", "*", "*")
    ):
        errors.append(
            "canary-release.yml cron must be an hourly tick at the schedule "
            f"minute (M * * * *): {crons[0]}"
        )
        return
    minute_value = int(minute)
    if not 0 <= minute_value <= 59:
        errors.append(
            f"canary-release.yml cron has an invalid minute: {crons[0]}"
        )
        return
    policy_minute = int(policy.schedule_utc.split(":", 1)[1])
    if minute_value != policy_minute:
        errors.append(
            "canary-release.yml cron minute "
            f"{minute_value:02d} does not match release policy schedule_utc "
            f"minute {policy_minute:02d} (schedule_utc {policy.schedule_utc})"
        )


def check_workflow_runners(root: Path, errors: list[str]) -> None:
    """Reject runners outside the standard free GitHub-hosted allowlist."""
    try:
        workflow_runners = load_workflow_runners()
    except Exception as problem:
        errors.append(f"cannot load workflow runner policy check: {problem}")
        return
    errors.extend(workflow_runners.check_workflow_runners(root))


def check_automerge_workflow(root: Path, errors: list[str]) -> None:
    """Verify the automerge workflow is safe, serialized, and manifest-wired."""
    workflow_path = root / ".github" / "workflows" / "automerge.yml"
    workflow = read(workflow_path)
    if not workflow:
        errors.append("missing .github/workflows/automerge.yml")
        return
    manifest_path = root / ".github" / "ci_manifest.json"
    try:
        manifest = json.loads(read(manifest_path))
    except json.JSONDecodeError:
        return
    config = manifest.get("automerge")
    if not isinstance(config, dict):
        return
    trigger_workflow = config.get("trigger_workflow")
    schedule_minutes = config.get("schedule_minutes")
    if config.get("workflow") != "automerge.yml":
        errors.append("automerge manifest workflow must be automerge.yml")
    if config.get("update_token_env") != "AUTOMERGE_UPDATE_TOKEN":
        errors.append(
            "automerge manifest update_token_env must be AUTOMERGE_UPDATE_TOKEN"
        )
    ci_name_match = re.search(
        r"(?m)^name:\s*(.+?)\s*$", read(root / ".github" / "workflows" / "ci.yml")
    )
    if ci_name_match is None or ci_name_match.group(1).strip() != str(trigger_workflow):
        errors.append(
            "automerge trigger_workflow must match ci.yml workflow name"
        )
    required_items = (
        "workflow_run:",
        f'workflows: ["{trigger_workflow}"]',
        "types: [completed]",
        "schedule:",
        "workflow_dispatch:",
        "--dry-run",
        "scripts/ci/test_automerge.py",
        "scripts/ci/automerge.py",
        "ref: main",
        "persist-credentials: false",
        "group: automerge",
        "cancel-in-progress: false",
        "contents: write",
        "pull-requests: write",
        "actions: read",
        "checks: read",
        "statuses: read",
        "GITHUB_TOKEN: ${{ github.token }}",
        "AUTOMERGE_UPDATE_TOKEN: ${{ secrets.AUTOMERGE_UPDATE_TOKEN }}",
        "--repository",
        "--summary-file",
    )
    for required in required_items:
        if required not in workflow:
            errors.append(f"automerge.yml missing required item: {required}")
    if "pull_request_target:" in workflow or re.search(
        r"(?m)^  pull_request:", workflow
    ):
        errors.append("automerge.yml must not run on pull_request or pull_request_target")
    if "github.event.pull_request" in workflow or "github.head_ref" in workflow:
        errors.append("automerge.yml must not use pull request event context")
    if "write-all" in workflow or "administration:" in workflow:
        errors.append("automerge.yml must use least-privilege permissions")
    if "force" in workflow or "--admin" in workflow:
        errors.append("automerge.yml must not request force or admin actions")
    if isinstance(schedule_minutes, int):
        if schedule_minutes == 60:
            cron = "0 * * * *"
        elif schedule_minutes == 1:
            cron = "* * * * *"
        else:
            cron = f"*/{schedule_minutes} * * * *"
        if f'cron: "{cron}"' not in workflow:
            errors.append(
                f"automerge.yml schedule must match manifest schedule_minutes: {cron}"
            )


def check_workflow_event_contracts(root: Path, errors: list[str]) -> None:
    """Verify opt-in label triggers and concurrency isolate unrelated events."""
    contracts = (
        (
            "fuzz.yml",
            ("plan", "fuzz"),
            "needs fuzzing",
            "group: fuzz-${{ github.ref }}-${{ github.event.action == 'labeled' "
            "&& github.event.label.name != 'needs fuzzing' && github.run_id "
            "|| 'active' }}",
        ),
        (
            "reflectsan.yml",
            ("plan",),
            "needs reflectsan",
            "group: reflectsan-${{ github.event.pull_request.number || github.ref }}-"
            "${{ github.event.pull_request.head.sha || github.sha }}-"
            "${{ github.event.action == 'labeled' && "
            "github.event.label.name != 'needs reflectsan' && github.run_id "
            "|| 'active' }}",
        ),
        (
            "codeql.yml",
            ("analyze",),
            "codeql",
            "group: codeql-${{ github.workflow }}-${{ github.ref }}-"
            "${{ github.event_name }}-"
            "${{ github.event.action == 'labeled' && "
            "github.event.label.name != 'codeql' && github.run_id "
            "|| 'active' }}",
        ),
    )
    for filename, jobs, label, concurrency_line in contracts:
        text = read(root / ".github" / "workflows" / filename)
        if not text:
            continue
        if concurrency_line not in text:
            errors.append(
                f"{filename} concurrency must isolate unrelated labeled events: "
                f"{concurrency_line}"
            )
        blocks = job_blocks(text)
        for job in jobs:
            block = blocks.get(job, "")
            if not block:
                continue
            for token in (
                f"contains(github.event.pull_request.labels.*.name, '{label}') &&",
                "(github.event.action != 'labeled' ||",
                f"github.event.label.name == '{label}'",
            ):
                if token not in block:
                    errors.append(
                        f"{filename} job {job} trigger safety missing: {token}"
                    )


def check_ci(root: Path, errors: list[str]) -> None:
    ci = read(root / ".github" / "workflows" / "ci.yml")
    for required in (
        "g++-16",
        "clang-23",
        "ubuntu-24.04-arm",
        "clang-release",
        "gcc-release",
        "test_select_tests.py",
        "test_auto_label.py",
        "test_style_check.py",
        "test_conformance_check.py",
        "test_workflow_budget.py",
        "test_workflow_runners.py",
        "test_ci_gate.py",
        "test_automerge.py",
        "conformance_check.py",
        "scripts/ci/ci_gate.py",
        "--labels-file",
        "Label guidance",
        "if: always()",
        "cancel-in-progress: false",
        "actions: read",
        "checks: read",
        "pull-requests: read",
        "EXECUTED_SCOPE",
        "EXECUTED_SELECTION",
        "EXECUTED_BUDGET_ROW",
        "EXECUTED_BUDGETS",
        "EXECUTED_BUDGET_REASONS",
        "EXECUTED_JOB_TIMEOUTS",
        "timeout --signal=TERM --kill-after=10",
    ):
        if required not in ci:
            errors.append(f"ci.yml missing required coverage item: {required}")
    if "adaptive per-target budget" not in ci:
        errors.append(
            "ci.yml fuzz guidance must describe the adaptive per-target budget"
        )
    if "!cancelled()" in ci:
        errors.append("ci.yml must not suppress the gate after cancellation")
    if "continue-on-error" in ci:
        errors.append("ci.yml must not use continue-on-error")
    if "cancel-in-progress: true" in ci:
        errors.append("ci.yml must not cancel required runs")
    if "github.event.pull_request.head.sha" not in ci:
        errors.append("ci.yml concurrency must key on the pull request head SHA")
    if "github.event.pull_request.number" not in ci:
        errors.append("ci.yml concurrency must key on the pull request number")
    if "ASan+UBSan" not in ci:
        errors.append("ci.yml missing ASan+UBSan coverage")
    if ci.count("compiler: clang") < 2:
        errors.append("ci.yml must cover Clang in test and sanitizer jobs")
    fuzz = read(root / ".github" / "workflows" / "fuzz.yml")
    if "pull_request:" not in fuzz or "needs fuzzing" not in fuzz:
        errors.append("fuzz workflow must support the needs fuzzing label")
    seed_tokens = (
        ("b'{\"a\":1}\\n{\"b\":2}\\n',", "newline framing seed"),
        ("b'\\x1e{\"a\":1}\\x1e[2,3]',", "record-separator seed"),
    )
    for workflow_name, label in (
        ("fuzz.yml", "fuzz"),
        ("reflectsan.yml", "reflectsan"),
    ):
        workflow = read(root / ".github" / "workflows" / workflow_name)
        for token, description in seed_tokens:
            if token not in workflow:
                errors.append(f"{label} workflow missing {description}")
    auto_label = read(root / ".github" / "workflows" / "auto-label.yml")
    for required in (
        "pull_request_target:",
        "persist-credentials: false",
        "auto_label.py",
        "--existing-file",
    ):
        if required not in auto_label:
            errors.append(f"auto-label.yml missing required item: {required}")
    if "pull_request.head" in auto_label:
        errors.append("auto-label.yml must not check out pull request head code")


GCC_INSTALL_STEP_RE = re.compile(
    r"(?ms)^      - name: Install GCC 16\s*$\n(.*?)"
    r"(?=^      - |^  [A-Za-z0-9_-]+:\s*$|\Z)"
)
GCC_INSTALL_RUN_RE = re.compile(r"(?ms)^        run: \|\n(.*)")


def check_gcc16_install(root: Path, errors: list[str]) -> None:
    """Require retried PPA/apt setup and exact compiler verification for GCC 16."""
    ci = read(root / ".github" / "workflows" / "ci.yml")
    steps = [match.group(1) for match in GCC_INSTALL_STEP_RE.finditer(ci)]
    if len(steps) < 3:
        errors.append(
            "ci.yml must define hardened Install GCC 16 steps in the test, "
            "sanitize, and arm64 jobs"
        )
    required = (
        (
            "PPA source update with failure handling",
            "sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test || return 1",
        ),
        (
            "apt-get update error handling",
            "sudo apt-get update --error-on=any",
        ),
        (
            "exact apt candidate lookup",
            'policy="$(apt-cache policy "${package}")"',
        ),
        (
            "exact apt package entry guard",
            'if [[ "${policy}" != "${package}:"$\'\\n\'* ]]; then',
        ),
        ("regex fallback refusal", "refusing regex fallback"),
        (
            "candidate policy parsing",
            "awk '/^  Candidate:/ {print $2; exit}'",
        ),
        (
            "apt candidate availability guard",
            'if [[ -z "${candidate}" || "${candidate}" == "(none)" ]]; then',
        ),
        (
            "exact compiler package installation",
            "sudo apt-get install -y --no-install-recommends gcc-16 g++-16",
        ),
        (
            "gcc-16 post-install verification",
            "if ! command -v gcc-16 >/dev/null; then",
        ),
        (
            "g++-16 post-install verification",
            "if ! command -v g++-16 >/dev/null; then",
        ),
        ("bounded retry loop", "for attempt in 1 2 3; do"),
        ("retry wrapper", "if install_gcc16; then"),
        ("success exit", "exit 0"),
        ("final failure message", "ERROR: could not install GCC 16."),
        ("final failure exit", "exit 1"),
    )
    scripts: list[str] = []
    for index, step in enumerate(steps, 1):
        for label, token in required:
            if token not in step:
                errors.append(
                    f"ci.yml Install GCC 16 step {index} missing {label}: {token}"
                )
        function = step.find("install_gcc16() {")
        ppa = step.find("sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test")
        update = step.find("sudo apt-get update --error-on=any")
        install = step.find(
            "sudo apt-get install -y --no-install-recommends gcc-16 g++-16"
        )
        loop = step.find("for attempt in 1 2 3; do")
        invoke = step.find("if install_gcc16; then")
        done = step.find("done", loop) if loop != -1 else -1
        if (
            function == -1
            or ppa == -1
            or update == -1
            or install == -1
            or loop == -1
            or invoke == -1
            or done == -1
            or not (function < ppa < update < install < loop < invoke < done)
        ):
            errors.append(
                f"ci.yml Install GCC 16 step {index} must run PPA add, "
                "apt-get update, and install inside the three-attempt retry loop"
            )
        run_match = GCC_INSTALL_RUN_RE.search(step)
        if run_match is None:
            errors.append(
                f"ci.yml Install GCC 16 step {index} missing install script"
            )
        else:
            scripts.append(textwrap.dedent(run_match.group(1)).strip())
    if len(scripts) == len(steps) and len(set(scripts)) > 1:
        errors.append(
            "ci.yml Install GCC 16 steps must use identical install scripts"
        )


def check_pr_policy(root: Path, errors: list[str]) -> None:
    """Keep the PR guard comment aligned with documented exemptions."""
    guard = read(root / ".github" / "workflows" / "pr-guard.yml")
    if not guard:
        errors.append("missing .github/workflows/pr-guard.yml")
        return
    if "Dependabot pull requests are exempt" not in guard:
        errors.append(
            "pr-guard.yml comment must mention the Dependabot pull request exemption"
        )


def check_avx2_fastpaths(root: Path, errors: list[str]) -> None:
    cmake = read(root / "CMakeLists.txt")
    if re.search(r"option\(\s*REFLECT_ENABLE_AVX2_MODULES\b", cmake) is None:
        errors.append("CMakeLists.txt missing REFLECT_ENABLE_AVX2_MODULES option")
    block_match = re.search(
        r"if\(REFLECT_ENABLE_AVX2_MODULES\)\s*\n(.*?)\n\s*endif\(\)",
        cmake,
        re.DOTALL,
    )
    if block_match is None:
        errors.append(
            "CMakeLists.txt must apply -mavx2 to the reflect target when "
            "REFLECT_ENABLE_AVX2_MODULES is enabled"
        )
    elif "target_compile_options(reflect PUBLIC -mavx2)" not in block_match.group(1):
        errors.append(
            "CMakeLists.txt REFLECT_ENABLE_AVX2_MODULES block missing "
            "target_compile_options(reflect PUBLIC -mavx2)"
        )

    ci = read(root / ".github" / "workflows" / "ci.yml")
    for required, message in (
        (
            "-DREFLECT_ENABLE_AVX2_MODULES=ON",
            "ci.yml missing AVX2 module fast-path build flag: "
            "-DREFLECT_ENABLE_AVX2_MODULES=ON",
        ),
        (
            "Build and test AVX2 fast paths",
            "ci.yml missing AVX2 fast-path build step: "
            "Build and test AVX2 fast paths",
        ),
        (
            "if: matrix.preset == 'gcc-debug'",
            "ci.yml AVX2 fast-path step must run in the GCC Debug job",
        ),
        (
            'ctest --test-dir build/gcc-avx2 -L "^(scanner|parser)$" --output-on-failure',
            "ci.yml AVX2 fast-path step must run scanner and parser test suites",
        ),
    ):
        if required not in ci:
            errors.append(message)


def check_embedded_cmake_paths(root: Path, errors: list[str]) -> None:
    """Keep project-owned CMake paths valid for add_subdirectory consumers."""
    if "${CMAKE_SOURCE_DIR}" in read(root / "CMakeLists.txt"):
        errors.append(
            "CMakeLists.txt must not use CMAKE_SOURCE_DIR; use "
            "CMAKE_CURRENT_SOURCE_DIR or PROJECT_SOURCE_DIR so embedded "
            "add_subdirectory and FetchContent builds resolve Reflect sources"
        )
    if "${CMAKE_SOURCE_DIR}" in read(root / "tests" / "CMakeLists.txt"):
        errors.append(
            "tests/CMakeLists.txt must not use CMAKE_SOURCE_DIR; use "
            "PROJECT_SOURCE_DIR so embedded builds resolve Reflect tests"
        )


def workflow_event_path_filters(
    workflow_text: str,
) -> dict[str, dict[str, list[str]]]:
    """Extract ``on.<event>.paths`` and ``paths-ignore`` patterns."""
    filters: dict[str, dict[str, list[str]]] = {}
    in_on = False
    event: str | None = None
    filter_key: str | None = None
    for raw_line in workflow_text.splitlines():
        line = raw_line.rstrip()
        stripped = line.lstrip()
        if not stripped or stripped.startswith("#"):
            continue
        indent = len(line) - len(stripped)
        if indent == 0:
            in_on = stripped == "on:"
            event = None
            filter_key = None
            continue
        if not in_on:
            continue
        if indent == 2 and stripped.endswith(":"):
            event = stripped[:-1].strip()
            filter_key = None
            continue
        if indent == 4:
            filter_key = None
            if event is not None and stripped in {"paths:", "paths-ignore:"}:
                filter_key = stripped[:-1]
                filters.setdefault(event, {})[filter_key] = []
            continue
        if (
            event is not None
            and filter_key is not None
            and indent == 6
            and stripped.startswith("- ")
        ):
            value = stripped[2:].strip()
            if (
                len(value) >= 2
                and value[0] == value[-1]
                and value[0] in {"'", '"'}
            ):
                value = value[1:-1]
            filters[event][filter_key].append(value)
    return filters


def check_benchmark_workflow_paths(root: Path, errors: list[str]) -> None:
    """Keep markdown documentation out of the Benchmarks workflow triggers."""
    workflow_name = "benchmarks.yml"
    workflow = read(root / ".github" / "workflows" / workflow_name)
    if not workflow:
        errors.append(f"missing workflow file: .github/workflows/{workflow_name}")
        return
    filters = workflow_event_path_filters(workflow)
    required_positive = ("src/**", "benchmarks/**")
    required_negative = ("!src/**/*.md", "!benchmarks/**/*.md")
    for event in ("push", "pull_request"):
        event_filters = filters.get(event, {})
        if "paths" in event_filters and "paths-ignore" in event_filters:
            errors.append(
                f"{workflow_name} {event} must not define both paths and paths-ignore"
            )
        paths = event_filters.get("paths")
        if not paths:
            errors.append(
                f"{workflow_name} {event} path filters missing"
            )
            continue
        seen_negative = False
        for pattern in paths:
            if pattern.startswith("!"):
                seen_negative = True
            elif seen_negative:
                errors.append(
                    f"{workflow_name} {event} path filter has positive "
                    f"pattern after negation: {pattern}"
                )
        for pattern in required_positive:
            if pattern not in paths:
                errors.append(
                    f"{workflow_name} {event} path filters missing required "
                    f"pattern: {pattern}"
                )
        for pattern in required_negative:
            if pattern not in paths:
                errors.append(
                    f"{workflow_name} {event} path filters missing markdown "
                    f"exclusion: {pattern}"
                )


GNU_EXTENSION_RE = re.compile(
    r"(\[\[gnu::|__attribute__\(\(|__builtin_[A-Za-z0-9_]+|__extension__|"
    r"\bunsigned\s+__int128\b)"
)
POSIX_HEADER_RE = re.compile(
    r"#\s*include\s*[<\"](unistd\.h|sys/[^>\"]+|pthread\.h|dlfcn\.h|"
    r"poll\.h|dirent\.h)[>\"]"
)

# Evaluate preprocessor conditions as if targeting MSVC so extensions and
# POSIX headers that only compile on GNU/Unix toolchains are accepted, while
# code active on MSVC (including #else branches of GNU/Clang guards) is
# rejected. Unknown feature macros are treated as enabled conservatively.
MSVC_DEFINED_SYMBOLS = {
    "_MSC_VER": "1930",
    "_WIN32": "1",
    "_WIN64": "1",
    "_M_X64": "1",
}
MSVC_UNDEFINED_SYMBOLS = {
    "__GNUC__",
    "__clang__",
    "__SIZEOF_INT128__",
    "__unix__",
    "__APPLE__",
    "__linux__",
    "__SSE2__",
    "__SSE4_2__",
    "__AVX2__",
    "__AVX512F__",
    "__AVX512BW__",
    "__aarch64__",
    "_M_IX86",
    "_M_ARM64",
}


def strip_cpp_comments(text: str) -> str:
    """Replace // and /* */ comments with spaces while preserving lines."""
    result: list[str] = []
    index = 0
    state = "code"
    size = len(text)
    while index < size:
        character = text[index]
        if state == "code":
            if character == "/" and index + 1 < size and text[index + 1] == "/":
                result.append("  ")
                index += 2
                state = "line"
                continue
            if character == "/" and index + 1 < size and text[index + 1] == "*":
                result.append("  ")
                index += 2
                state = "block"
                continue
            if character == '"':
                result.append(character)
                index += 1
                state = "string"
                continue
            if character == "'":
                result.append(character)
                index += 1
                state = "char"
                continue
            result.append(character)
            index += 1
            continue
        if state == "line":
            if character == "\n":
                result.append(character)
                state = "code"
            else:
                result.append(" ")
            index += 1
            continue
        if state == "block":
            if character == "*" and index + 1 < size and text[index + 1] == "/":
                result.append("  ")
                index += 2
                state = "code"
                continue
            result.append(character if character == "\n" else " ")
            index += 1
            continue
        quote = '"' if state == "string" else "'"
        result.append(character)
        index += 1
        if character == "\\" and index < size:
            result.append(text[index])
            index += 1
        elif character == quote:
            state = "code"
    return "".join(result)


def _defined_value(name: str) -> str:
    if name in MSVC_DEFINED_SYMBOLS:
        return MSVC_DEFINED_SYMBOLS[name]
    if name in MSVC_UNDEFINED_SYMBOLS:
        return "0"
    return "1"


def _evaluate_preprocessor_condition(condition: str) -> bool:
    """Evaluate a preprocessor condition under an MSVC-like environment."""
    expression = condition.strip()
    if not expression:
        return True

    def replace_defined(match: re.Match[str]) -> str:
        name = match.group(1) or match.group(2)
        return "1" if _defined_value(name) != "0" else "0"

    expression = re.sub(
        r"defined\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)|"
        r"defined\s+([A-Za-z_][A-Za-z0-9_]*)",
        replace_defined,
        expression,
    )
    expression = expression.replace("&&", " and ").replace("||", " or ")
    expression = re.sub(r"!(?!=)", " not ", expression)
    expression = re.sub(
        r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expression
    )

    def replace_identifier(match: re.Match[str]) -> str:
        word = match.group(0)
        if word in {"and", "or", "not"}:
            return word
        return _defined_value(word)

    expression = re.sub(r"\b[A-Za-z_][A-Za-z0-9_]*\b", replace_identifier,
                        expression)
    if re.search(r"[^0-9\s()<>=!+\-*/%]", re.sub(
        r"\b(and|or|not)\b", "", expression
    )):
        return True
    try:
        return bool(eval(expression, {"__builtins__": {}}, {}))
    except Exception:
        return True


def _branch_active(stack: list[tuple[list[str], str]]) -> bool:
    for previous_conditions, current_condition in stack:
        if any(
            _evaluate_preprocessor_condition(previous)
            for previous in previous_conditions
        ):
            return False
        if not _evaluate_preprocessor_condition(current_condition):
            return False
    return True


def _parse_condition_directive(stripped: str) -> tuple[str | None, str]:
    if stripped.startswith("#ifdef "):
        return "if", f"defined({stripped[7:].strip()})"
    if stripped.startswith("#ifndef "):
        return "if", f"!defined({stripped[8:].strip()})"
    if stripped.startswith("#if "):
        return "if", stripped[4:].strip()
    if stripped.startswith("#if("):
        return "if", stripped[3:].strip()
    if stripped.startswith("#elif "):
        return "elif", stripped[6:].strip()
    if stripped == "#else" or stripped.startswith("#else "):
        return "else", ""
    if stripped.startswith("#endif"):
        return "endif", ""
    return None, ""


def _scan_portability_text(
    text: str,
) -> tuple[list[tuple[int, str]], list[tuple[int, str]]]:
    """Return extension and POSIX-header violations active on MSVC."""
    extensions: list[tuple[int, str]] = []
    posix_headers: list[tuple[int, str]] = []
    stack: list[tuple[list[str], str]] = []
    lines = strip_cpp_comments(text).splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        line_number = index + 1
        stripped = line.strip()
        if stripped.startswith("#"):
            directive = line.rstrip()
            while directive.rstrip().endswith("\\") and index + 1 < len(lines):
                index += 1
                directive = directive.rstrip()[:-1] + " " + lines[index].strip()
            stripped = directive.strip()
            kind, condition = _parse_condition_directive(stripped)
            if kind == "if":
                stack.append(([], condition))
            elif kind == "elif":
                if stack:
                    previous, current = stack[-1]
                    previous.append(current)
                    stack[-1] = (previous, condition)
            elif kind == "else":
                if stack:
                    previous, current = stack[-1]
                    previous.append(current)
                    stack[-1] = (previous, "1")
            elif kind == "endif":
                if stack:
                    stack.pop()
            elif _branch_active(stack):
                header = POSIX_HEADER_RE.search(stripped)
                if header is not None:
                    posix_headers.append((line_number, header.group(1)))
                elif not stripped.startswith("#include"):
                    match = GNU_EXTENSION_RE.search(stripped)
                    if match is not None:
                        extensions.append((line_number, match.group(0)))
            index += 1
            continue
        if _branch_active(stack):
            match = GNU_EXTENSION_RE.search(line)
            if match is not None:
                extensions.append((line_number, match.group(0)))
        index += 1
    return extensions, posix_headers


def portability_violations(text: str) -> list[tuple[int, str]]:
    """Find compiler-extension uses compiled when targeting MSVC."""
    return _scan_portability_text(text)[0]


def posix_header_violations(text: str) -> list[tuple[int, str]]:
    """Find POSIX-only includes compiled when targeting MSVC."""
    return _scan_portability_text(text)[1]

def check_portability(root: Path, errors: list[str]) -> None:
    """Keep portable library/runtime sources free of unguarded extensions."""
    portable_roots = (
        root / "src",
        root / "runtime",
        root / "tools" / "reflectsan_plugin" / "runtime",
    )
    for base in portable_roots:
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if not path.is_file() or path.suffix not in {
                ".cppm",
                ".cpp",
                ".h",
                ".hpp",
            }:
                continue
            text = read(path)
            rel = relative(root, path)
            for line_number, token in portability_violations(text):
                errors.append(
                    f"unguarded GNU/compiler extension '{token}' at "
                    f"{rel}:{line_number}; use a guarded portability macro or "
                    "standard fallback"
                )
            for line_number, header in posix_header_violations(text):
                errors.append(
                    f"POSIX-only header <{header}> in portable "
                    f"source {rel}:{line_number}"
                )

    toolchain = read(root / "cmake" / "toolchains" / "aarch64-linux-gnu.cmake")
    if 'set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CC}")' not in toolchain:
        errors.append(
            "aarch64 toolchain must configure CMAKE_C_COMPILER from a C "
            "compiler so .c inputs are not compiled as C++"
        )
    if 'set(CMAKE_CXX_COMPILER "${REFLECT_AARCH64_CXX}")' not in toolchain:
        errors.append(
            "aarch64 toolchain must configure CMAKE_CXX_COMPILER from a C++ "
            "compiler"
        )


def check_format_boundaries(root: Path, errors: list[str]) -> None:
    """Verify format-scoped labels and format-agnostic engine selection rules."""
    catalog_path = root / ".github" / "labels.json"
    manifest_path = root / ".github" / "ci_manifest.json"
    try:
        catalog = json.loads(read(catalog_path))
    except json.JSONDecodeError:
        return
    if not isinstance(catalog, list):
        return
    catalog_names = {
        entry.get("name")
        for entry in catalog
        if isinstance(entry, dict) and isinstance(entry.get("name"), str)
    }
    try:
        manifest = json.loads(read(manifest_path))
        manifest_labels = manifest["labels"]
    except (json.JSONDecodeError, KeyError, TypeError):
        return
    format_suites = manifest_labels.get("format_suites")
    contract_suites = manifest_labels.get("engine_contract_suites")
    contract_paths = manifest_labels.get("engine_contract_paths")
    if not isinstance(format_suites, dict) or not format_suites:
        errors.append("ci manifest labels.format_suites must define format labels")
        return
    if not isinstance(contract_suites, list) or not contract_suites:
        errors.append("ci manifest labels.engine_contract_suites must not be empty")
        contract_suites = []
    if not isinstance(contract_paths, list) or not contract_paths:
        errors.append("ci manifest labels.engine_contract_paths must not be empty")
        contract_paths = []
    if "format: json" not in catalog_names:
        errors.append("labels.json missing format-scoped label: format: json")
    if "format: json" not in format_suites:
        errors.append("ci manifest format_suites missing format label: format: json")
    try:
        select_tests = load_select_tests()
    except Exception as problem:
        errors.append(f"cannot load format selector rules: {problem}")
        return
    selector_format_suites = {
        label: set(suites)
        for label, suites in select_tests.FORMAT_LABEL_TESTS.items()
    }
    manifest_format_suites = {
        label: set(suites)
        for label, suites in format_suites.items()
        if isinstance(suites, list)
    }
    if selector_format_suites != manifest_format_suites:
        errors.append(
            "ci manifest format_suites drift from selector FORMAT_LABEL_TESTS"
        )
    if set(contract_suites) != set(select_tests.FORMAT_CONTRACT_SUITES):
        errors.append(
            "ci manifest engine_contract_suites drift from selector "
            "FORMAT_CONTRACT_SUITES"
        )
    if set(contract_paths) != set(select_tests.ENGINE_CONTRACT_PATHS):
        errors.append(
            "ci manifest engine_contract_paths drift from selector "
            "ENGINE_CONTRACT_PATHS"
        )
    catalog_format_labels = sorted(
        name for name in catalog_names if name.startswith(select_tests.FORMAT_PREFIX)
    )
    for label in catalog_format_labels:
        if label not in manifest_format_suites:
            errors.append(f"format label has no selector mapping: {label}")
        if label not in selector_format_suites:
            errors.append(f"format label missing from selector mapping: {label}")
    for label in sorted(manifest_format_suites):
        if label not in catalog_names:
            errors.append(f"format label missing from catalog: {label}")
        if label not in selector_format_suites:
            errors.append(f"format label missing from selector mapping: {label}")
    seen_suites: dict[str, str] = {}
    for label, suites in sorted(manifest_format_suites.items()):
        for suite in sorted(suites):
            if suite in seen_suites:
                errors.append(
                    f"format suite {suite} shared by {seen_suites[suite]} and {label}"
                )
            else:
                seen_suites[suite] = label
    all_format_suites = set(contract_suites)
    for suites in manifest_format_suites.values():
        all_format_suites |= suites
    formats_dir = root / "src" / "formats"
    if formats_dir.is_dir():
        for directory in sorted(
            path for path in formats_dir.iterdir() if path.is_dir()
        ):
            label = f"format: {directory.name}"
            if label not in catalog_names:
                errors.append(
                    f"production format directory has no catalog label: {label}"
                )
            if label not in manifest_format_suites:
                errors.append(
                    f"production format directory has no format_suites mapping: "
                    f"{label}"
                )
    known_suites = {"unit", "examples"}
    for path in sorted((root / "tests").rglob("test_*.cpp")):
        for line in read(path).splitlines():
            if not line.startswith("// @test "):
                continue
            name = line[len("// @test ") :].strip()
            if name:
                known_suites.add(name.split(".", 1)[0])
    for suite in sorted(all_format_suites):
        if suite not in known_suites:
            errors.append(f"format suite has no CTest label: {suite}")
    rules = manifest.get("paths", [])
    if not isinstance(rules, list):
        return
    rules_by_exact = {
        rule.get("exact"): rule
        for rule in rules
        if isinstance(rule, dict) and isinstance(rule.get("exact"), str)
    }
    for rule in rules:
        if not isinstance(rule, dict):
            continue
        target = rule.get("exact") or rule.get("prefix") or ""
        if not str(target).startswith("src/formats/") or rule.get("full"):
            continue
        rule_suites = set(rule.get("suites", []))
        missing_contract = set(contract_suites) - rule_suites
        if missing_contract:
            errors.append(
                f"format path {target} missing engine contract suites: "
                + ", ".join(sorted(missing_contract))
            )
        unknown_suites = rule_suites - all_format_suites
        if unknown_suites:
            errors.append(
                f"format path {target} has suites outside the format registry: "
                + ", ".join(sorted(unknown_suites))
            )
    for path in sorted(contract_paths):
        rule = rules_by_exact.get(path)
        if rule is None:
            errors.append(f"engine contract path has no manifest rule: {path}")
        else:
            missing = all_format_suites - set(rule.get("suites", []))
            if missing:
                errors.append(
                    f"engine contract path {path} missing format suites: "
                    + ", ".join(sorted(missing))
                )
        try:
            build, raw_labels = select_tests.labels_for_file(path)
        except Exception as problem:
            errors.append(f"selector failed for engine contract path {path}: {problem}")
            continue
        if not build or select_tests.FULL in raw_labels:
            errors.append(f"engine contract path must be a targeted build: {path}")
            continue
        missing_selector = all_format_suites - set(raw_labels)
        if missing_selector:
            errors.append(
                f"selector engine contract path {path} missing format suites: "
                + ", ".join(sorted(missing_selector))
            )
    contributing = " ".join(read(root / "CONTRIBUTING.md").split())
    for phrase in ("format: json", "format: test-frontend"):
        if phrase not in contributing:
            errors.append(f"CONTRIBUTING.md missing format label policy: {phrase}")
    development = " ".join(
        read(root / "docs" / "usage" / "development.md").split()
    )
    for phrase in ("format: json", "engine contract"):
        if phrase not in development:
            errors.append(
                f"docs/usage/development.md missing format label policy: {phrase}"
            )


def collect_errors(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    check_modules(root, errors)
    check_build_toolchains(root, errors)
    check_tests(root, errors)
    check_benchmarks(root, errors)
    check_cmake_build_contract(root, errors)
    check_fuzzing(root, errors)
    check_labels(root, errors)
    check_format_boundaries(root, errors)
    check_determinism(root, errors)
    check_docs(root, errors)
    check_ci_manifest(root, errors)
    check_workflow_budgets(root, errors)
    check_workflow_runners(root, errors)
    check_reflectsan_workflow(root, errors)
    check_workflow_event_contracts(root, errors)
    check_release_policy(root, errors)
    check_automerge_workflow(root, errors)
    check_avx2_fastpaths(root, errors)
    check_embedded_cmake_paths(root, errors)
    check_benchmark_workflow_paths(root, errors)
    check_portability(root, errors)
    check_ci(root, errors)
    check_gcc16_install(root, errors)
    check_pr_policy(root, errors)
    return errors


def main() -> int:
    errors = collect_errors(ROOT)
    if errors:
        for error in errors:
            print(f"ERROR: {error}")
        print(f"conformance check failed with {len(errors)} error(s)")
        return 1
    print("conformance check OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
