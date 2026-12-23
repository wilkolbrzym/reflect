#!/usr/bin/env bash
set -euo pipefail

# Reproducible fair comparison against pinned Glaze and simdjson releases.
#
# Uses an existing pinned dependency checkout when COMPARE_DEPS_DIR is set, or
# /tmp/bench-deps-pinned when it already contains both checkouts; otherwise
# clones the pinned releases into build/compare-deps. Configures Reflect with
# the same release flags used for the third-party headers, builds
# reflect_bench_against_libs, and runs it. Arguments after the script name are
# forwarded to the harness (for example --iterations 10 --bytes 262144,
# --sizes 65536,262144,1048576, or --json).
#
# Environment:
#   CXX_COMPILER      compiler to use (default: g++-16; clang++-23 supported)
#   COMPARE_DEPS_DIR  directory containing pinned simdjson/ and glaze/ checkouts
#   COMPARE_BUILD_DIR build directory (default: build/bench-compare)
#   BUILD_PARALLEL    build parallelism passed to cmake --build (default: 2)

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

SIMDJSON_TAG="${SIMDJSON_TAG:-v5.5.0}"
GLAZE_TAG="${GLAZE_TAG:-v9.1.0}"

mkdir -p "$DEPS_DIR"
if [[ ! -f "$DEPS_DIR/simdjson/singleheader/simdjson.h" ]]; then
  git clone --quiet --depth 1 --branch "$SIMDJSON_TAG" \
    https://github.com/simdjson/simdjson.git "$DEPS_DIR/simdjson"
fi
if [[ ! -f "$DEPS_DIR/glaze/include/glaze/glaze.hpp" ]]; then
  git clone --quiet --depth 1 --branch "$GLAZE_TAG" \
    https://github.com/stephenberry/glaze.git "$DEPS_DIR/glaze"
fi

# The GCC 16 snapshot from ppa:ubuntu-toolchain-r/test can ICE while lowering
# synthesized memcpy calls in benchmark TUs/scanner.cppm. This workaround is
# GCC-specific and must not be passed to Clang.
COMPILER_NAME="$(basename "$CXX_COMPILER")"
COMPILER_FLAGS=()
case "$COMPILER_NAME" in
  *g++) COMPILER_FLAGS=(-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy) ;;
  *) ;;
esac

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER="$CXX_COMPILER" \
  "${COMPILER_FLAGS[@]}" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR="$DEPS_DIR" >&2
cmake --build "$BUILD_DIR" --target reflect_bench_against_libs \
  --parallel "$BUILD_PARALLEL" >&2

exec "$BUILD_DIR/benchmarks/reflect_bench_against_libs" "$@"
