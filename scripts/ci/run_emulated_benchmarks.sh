#!/usr/bin/env bash
set -euo pipefail

# Orchestrate emulated benchmark runs: x86 QEMU CPU models, Intel SDE
# (AVX-512), and optionally an aarch64 cross build under qemu-aarch64.
#
# Usage:
#   run_emulated_benchmarks.sh <build-dir> <output-dir> [options]
#
# Options:
#   --sde <path>            path to sde64 (default: $SDE64 or sde64 on PATH)
#   --qemu-x86 <path>       path to qemu-x86_64 (default: PATH)
#   --qemu-arm <path>       path to qemu-aarch64 (default: PATH)
#   --arm-build-dir <dir>   optional aarch64 cross build directory
#   --arm-sysroot <dir>     aarch64 sysroot (default: /usr/aarch64-linux-gnu)
#   --qemu-cpus "<list>"    space-separated CPU models
#                           (default: qemu64 max Skylake-Server Nehalem)
#   --benches "<list>"      benchmark targets (default: all four)
#   --no-sde                skip Intel SDE
#   --no-qemu               skip QEMU x86 CPU models
#   --help                  show this help
#
# Environment passed to run_benchmarks.sh: RUN_LABEL is set per suite,
# BENCH_ARGS, PAYLOADS, ALLOW_FAILURES. The Intel SDE suite additionally sets
# REFLECT_ENABLE_AVX512=1 because AVX-512 is developer opt-in at runtime.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RUN_BENCHMARKS="$SCRIPT_DIR/run_benchmarks.sh"
BENCH_COMPARE="$SCRIPT_DIR/bench_compare.py"

if [[ $# -lt 2 ]]; then
  echo "usage: $0 <build-dir> <output-dir> [options]" >&2
  exit 1
fi

BUILD_DIR="$1"
OUT_DIR="$2"
shift 2

QEMU_CPUS="${QEMU_CPUS:-qemu64 max Skylake-Server Nehalem}"
RUN_SDE=1
RUN_QEMU=1
SDE="${SDE64:-}"
QEMU_X86="${QEMU_X86:-}"
QEMU_ARM="${QEMU_ARM:-}"
ARM_BUILD_DIR="${ARM_BUILD_DIR:-}"
ARM_SYSROOT="${ARM_SYSROOT:-/usr/aarch64-linux-gnu}"
BENCH_NAMES=()
if [[ -n "${BENCHES:-}" ]]; then
  read -r -a BENCH_NAMES <<< "$BENCHES"
else
  BENCH_NAMES=(reflect_bench_parse reflect_bench_ondemand reflect_bench_simd reflect_bench_typed reflect_bench_dom)
fi

while [[ $# -gt 0 ]]; do
  case "$1" in
    --sde)
      SDE="$2"
      shift 2
      ;;
    --qemu-x86)
      QEMU_X86="$2"
      shift 2
      ;;
    --qemu-arm)
      QEMU_ARM="$2"
      shift 2
      ;;
    --arm-build-dir)
      ARM_BUILD_DIR="$2"
      shift 2
      ;;
    --arm-sysroot)
      ARM_SYSROOT="$2"
      shift 2
      ;;
    --qemu-cpus)
      QEMU_CPUS="$2"
      shift 2
      ;;
    --benches)
      read -r -a BENCH_NAMES <<< "$2"
      shift 2
      ;;
    --no-sde)
      RUN_SDE=0
      shift
      ;;
    --no-qemu)
      RUN_QEMU=0
      shift
      ;;
    --help|-h)
      sed -n '2,30p' "$0"
      exit 0
      ;;
    *)
      echo "error: unknown option '$1'" >&2
      exit 1
      ;;
  esac
done

if [[ ! -d "$BUILD_DIR" ]]; then
  echo "error: build directory not found: $BUILD_DIR" >&2
  exit 1
fi
mkdir -p "$OUT_DIR"

log() {
  echo "run_emulated[$1]: ${*:2}" >&2
}

if [[ -z "$QEMU_X86" ]]; then
  QEMU_X86="$(command -v qemu-x86_64 || true)"
fi
if [[ -z "$QEMU_ARM" ]]; then
  QEMU_ARM="$(command -v qemu-aarch64 || true)"
fi
if [[ -z "$SDE" ]]; then
  SDE="$(command -v sde64 || true)"
fi

FAILURES=0

run_suite() {
  local label="$1"
  local emulator="$2"
  local build_dir="$3"
  local opt_in_avx512="$4"
  shift 4
  local -a benches=("$@")
  local -a env_vars=(RUN_LABEL="$label" EMULATOR="$emulator")
  if [[ "$opt_in_avx512" == "1" ]]; then
    env_vars+=(REFLECT_ENABLE_AVX512=1)
  fi
  log "$label" "running benches: ${benches[*]}"
  set +e
  env "${env_vars[@]}" \
    "$RUN_BENCHMARKS" "$build_dir" "$OUT_DIR" "${benches[@]}"
  local rc=$?
  set -e
  if [[ "$rc" -ne 0 ]]; then
    log "$label" "FAILED with exit code $rc"
    FAILURES=$((FAILURES + 1))
  fi
}

if [[ "$RUN_QEMU" -eq 1 && -n "$QEMU_X86" && -x "$QEMU_X86" ]]; then
  read -r -a CPU_LIST <<< "$QEMU_CPUS"
  for cpu in "${CPU_LIST[@]}"; do
    label="qemu_${cpu}"
    log "$label" "using $QEMU_X86 -cpu $cpu"
    run_suite "$label" "$QEMU_X86 -cpu $cpu" "$BUILD_DIR" 0 "${BENCH_NAMES[@]}"
  done
elif [[ "$RUN_QEMU" -eq 1 ]]; then
  log "qemu-x86" "SKIP qemu-x86_64 not found"
fi

if [[ "$RUN_SDE" -eq 1 && -n "$SDE" && -x "$SDE" ]]; then
  log "sde" "using $SDE -spr --"
  run_suite "sde_spr" "$SDE -spr --" "$BUILD_DIR" 1 "${BENCH_NAMES[@]}"
elif [[ "$RUN_SDE" -eq 1 ]]; then
  log "sde" "SKIP sde64 not found (run scripts/ci/install_sde.sh)"
fi

if [[ -n "$ARM_BUILD_DIR" ]]; then
  if [[ -n "$QEMU_ARM" && -x "$QEMU_ARM" && -d "$ARM_BUILD_DIR" ]]; then
    log "qemu_aarch64" "using $QEMU_ARM -L $ARM_SYSROOT"
    run_suite "qemu_aarch64" "$QEMU_ARM -L $ARM_SYSROOT" "$ARM_BUILD_DIR" 0 "${BENCH_NAMES[@]}"
  else
    log "qemu_aarch64" "SKIP missing qemu-aarch64 or arm build dir $ARM_BUILD_DIR"
  fi
else
  log "qemu_aarch64" "SKIP no --arm-build-dir provided"
fi

if command -v python3 >/dev/null 2>&1 && [[ -f "$BENCH_COMPARE" ]]; then
  python3 "$BENCH_COMPARE" --current "$OUT_DIR" \
    --title "Emulated benchmark results" \
    --output "$OUT_DIR/summary.md" > /dev/null
  cat "$OUT_DIR/summary.md"
  if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
    cat "$OUT_DIR/summary.md" >> "$GITHUB_STEP_SUMMARY"
  fi
fi

if [[ "$FAILURES" -ne 0 && "${ALLOW_FAILURES:-0}" != "1" ]]; then
  exit 1
fi
exit 0
