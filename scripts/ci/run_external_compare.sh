#!/usr/bin/env bash
set -euo pipefail

# Reproducible fair comparison against pinned Glaze, simdjson, yyjson,
# nlohmann/json, RapidJSON, and Jsonifier releases.
#
# Uses existing pinned dependency checkouts when COMPARE_DEPS_DIR /
# COMPARE_EXT_DEPS_DIR are set, or /tmp/bench-deps-pinned and
# /tmp/bench-deps-ext when present; otherwise clones the pinned releases into
# build/compare-deps and build/compare-deps-ext. Configures Reflect with the
# same release flags used for the third-party headers, builds
# reflect_bench_against_libs, and runs it. Arguments after the script name are
# forwarded to the harness (for example --iterations 10 --bytes 262144,
# --sizes 65536,262144,1048576, or --json).
#
# Environment:
#   CXX_COMPILER          compiler to use (default: g++-16; clang++-23 supported)
#   C_COMPILER            C compiler for yyjson.c (derived from CXX_COMPILER)
#   COMPARE_DEPS_DIR      directory containing pinned simdjson/ and glaze/ checkouts
#   COMPARE_EXT_DEPS_DIR  directory containing yyjson/, nlohmann_json/,
#                         rapidjson/, and jsonifier/ checkouts
#   COMPARE_BUILD_DIR     build directory (default: build/bench-compare)
#   BUILD_PARALLEL        build parallelism passed to cmake --build (default: 2)

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CXX_COMPILER="${CXX_COMPILER:-g++-16}"
BUILD_PARALLEL="${BUILD_PARALLEL:-2}"
BUILD_DIR="${COMPARE_BUILD_DIR:-$ROOT/build/bench-compare}"

if [[ -n "${COMPARE_DEPS_DIR:-}" ]]; then
  DEPS_DIR="$COMPARE_DEPS_DIR"
elif [[ -f /tmp/bench-deps-pinned/simdjson/singleheader/simdjson.h &&
        -f /tmp/bench-deps-pinned/glaze/include/glaze/glaze.hpp ]]; then
  DEPS_DIR="/tmp/bench-deps-pinned"
else
  DEPS_DIR="$ROOT/build/compare-deps"
fi

if [[ -n "${COMPARE_EXT_DEPS_DIR:-}" ]]; then
  EXT_DEPS_DIR="$COMPARE_EXT_DEPS_DIR"
elif [[ -f /tmp/bench-deps-ext/yyjson/src/yyjson.h &&
        -f /tmp/bench-deps-ext/nlohmann_json/single_include/nlohmann/json.hpp &&
        -f /tmp/bench-deps-ext/rapidjson/include/rapidjson/document.h ]]; then
  EXT_DEPS_DIR="/tmp/bench-deps-ext"
else
  EXT_DEPS_DIR="$ROOT/build/compare-deps-ext"
fi

SIMDJSON_TAG="${SIMDJSON_TAG:-v5.5.0}"
GLAZE_TAG="${GLAZE_TAG:-v9.1.0}"
YYJSON_TAG="${YYJSON_TAG:-0.13.0}"
NLOHMANN_TAG="${NLOHMANN_TAG:-v3.12.0}"
RAPIDJSON_TAG="${RAPIDJSON_TAG:-v1.1.0}"
JSONIFIER_TAG="${JSONIFIER_TAG:-v1.0.2}"

mkdir -p "$DEPS_DIR"
if [[ ! -f "$DEPS_DIR/simdjson/singleheader/simdjson.h" ]]; then
  git clone --quiet --depth 1 --branch "$SIMDJSON_TAG" \
    https://github.com/simdjson/simdjson.git "$DEPS_DIR/simdjson"
fi
if [[ ! -f "$DEPS_DIR/glaze/include/glaze/glaze.hpp" ]]; then
  git clone --quiet --depth 1 --branch "$GLAZE_TAG" \
    https://github.com/stephenberry/glaze.git "$DEPS_DIR/glaze"
fi

mkdir -p "$EXT_DEPS_DIR"
if [[ ! -f "$EXT_DEPS_DIR/yyjson/src/yyjson.h" ]]; then
  git clone --quiet --depth 1 --branch "$YYJSON_TAG" \
    https://github.com/ibireme/yyjson.git "$EXT_DEPS_DIR/yyjson"
fi
if [[ ! -f "$EXT_DEPS_DIR/nlohmann_json/single_include/nlohmann/json.hpp" ]]; then
  git clone --quiet --depth 1 --branch "$NLOHMANN_TAG" \
    https://github.com/nlohmann/json.git "$EXT_DEPS_DIR/nlohmann_json"
fi
if [[ ! -f "$EXT_DEPS_DIR/rapidjson/include/rapidjson/document.h" ]]; then
  git clone --quiet --depth 1 --branch "$RAPIDJSON_TAG" \
    https://github.com/Tencent/rapidjson.git "$EXT_DEPS_DIR/rapidjson"
fi
if [[ ! -f "$EXT_DEPS_DIR/jsonifier/include/jsonifier" ]]; then
  git clone --quiet --depth 1 --branch "$JSONIFIER_TAG" \
    https://github.com/RealTimeChris/Jsonifier.git "$EXT_DEPS_DIR/jsonifier"
fi

# The GCC 16 snapshot from ppa:ubuntu-toolchain-r/test can ICE while lowering
# synthesized memcpy calls in benchmark TUs/scanner.cppm. This workaround is
# GCC-specific and must not be passed to Clang. Match plain, versioned, and
# target-prefixed GCC driver names such as g++, g++-16, and
# x86_64-linux-gnu-g++-16 without matching clang++ or clang++-23.
is_gcc_compiler_name() {
  local name="$1"
  [[ "$name" =~ ^(.+-)?(g\+\+|gcc)(-[0-9]+(\.[0-9]+)*)?$ ]]
}

default_c_compiler_name() {
  local name="$1"
  local prefix=""
  local driver=""
  local suffix=""
  if [[ "$name" =~ ^(.*-)?(g\+\+|gcc)(-[0-9]+(\.[0-9]+)*)?$ ]]; then
    prefix="${BASH_REMATCH[1]:-}"
    driver="${BASH_REMATCH[2]}"
    suffix="${BASH_REMATCH[3]:-}"
    if [[ "$driver" == "g++" ]]; then
      printf '%sgcc%s\n' "$prefix" "$suffix"
    else
      printf '%sg++%s\n' "$prefix" "$suffix"
    fi
    return 0
  fi
  if [[ "$name" =~ ^(.*-)?(clang\+\+|clang)(-[0-9]+(\.[0-9]+)*)?$ ]]; then
    prefix="${BASH_REMATCH[1]:-}"
    driver="${BASH_REMATCH[2]}"
    suffix="${BASH_REMATCH[3]:-}"
    if [[ "$driver" == "clang++" ]]; then
      printf '%sclang%s\n' "$prefix" "$suffix"
    else
      printf '%sclang++%s\n' "$prefix" "$suffix"
    fi
    return 0
  fi
  return 1
}

COMPILER_NAME="$(basename "$CXX_COMPILER")"
COMPILER_FLAGS=()
C_COMPILER_FLAGS=()
if is_gcc_compiler_name "$COMPILER_NAME"; then
  COMPILER_FLAGS=(-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy)
fi
if [[ -n "${C_COMPILER:-}" ]]; then
  C_COMPILER_FLAGS=(-DCMAKE_C_COMPILER="$C_COMPILER")
else
  C_COMPILER_CANDIDATE=""
  if C_COMPILER_CANDIDATE="$(default_c_compiler_name "$COMPILER_NAME")"; then
    :
  else
    C_COMPILER_CANDIDATE=""
  fi
  if [[ -n "$C_COMPILER_CANDIDATE" ]] &&
     command -v "$C_COMPILER_CANDIDATE" >/dev/null 2>&1; then
    C_COMPILER_FLAGS=(-DCMAKE_C_COMPILER="$C_COMPILER_CANDIDATE")
  fi
fi

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER="$CXX_COMPILER" \
  "${C_COMPILER_FLAGS[@]}" \
  "${COMPILER_FLAGS[@]}" \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR="$DEPS_DIR" \
  -DREFLECT_EXT_DEPS_DIR="$EXT_DEPS_DIR" >&2
cmake --build "$BUILD_DIR" --target reflect_bench_against_libs \
  --parallel "$BUILD_PARALLEL" >&2

exec "$BUILD_DIR/benchmarks/reflect_bench_against_libs" "$@"
