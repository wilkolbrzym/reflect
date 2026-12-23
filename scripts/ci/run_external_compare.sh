#!/usr/bin/env bash
set -euo pipefail

# Reproducible fair comparison against pinned Glaze and simdjson releases.
#
# Clones the pinned releases into build/compare-deps (unless already present),
# configures Reflect with the same release flags used for the third-party
# headers, builds reflect_bench_against_libs, and runs it. Arguments after the
# script name are forwarded to the harness (for example --iterations 10
# --bytes 262144, --sizes 65536,262144,1048576, or --json).

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEPS_DIR="${COMPARE_DEPS_DIR:-$ROOT/build/compare-deps}"
BUILD_DIR="${COMPARE_BUILD_DIR:-$ROOT/build/bench-compare}"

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

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER="${CXX_COMPILER:-g++-16}" \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR="$DEPS_DIR"
cmake --build "$BUILD_DIR" --target reflect_bench_against_libs --parallel 2

exec "$BUILD_DIR/benchmarks/reflect_bench_against_libs" "$@"
