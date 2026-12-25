#!/usr/bin/env bash
set -euo pipefail

# Run Reflect benchmark executables once per supported ISA (plus auto) and
# capture machine-readable JSON results.
#
# Usage:
#   run_benchmarks.sh <build-dir-or-executable> <output-dir> [bench-name ...]
#
# Environment:
#   RUN_LABEL        label embedded in JSON and output file names (default: run)
#   EMULATOR         optional command prefix, e.g. "qemu-x86_64 -cpu max" or
#                    "/path/to/sde64 -spr"
#   PAYLOADS         space-separated payloads for JSON parse benches
#                    (default: records)
#   BENCH_ARGS       extra arguments appended to every benchmark invocation
#   ALLOW_FAILURES   set to 1 to report failures without a non-zero exit code
#   REFLECT_ENABLE_AVX512  inherited by benchmark processes; set to 1 to opt
#                    into AVX-512 ISA runs under Intel SDE

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BENCH_COMPARE="$SCRIPT_DIR/bench_compare.py"

if [[ $# -lt 2 ]]; then
  echo "usage: $0 <build-dir-or-executable> <output-dir> [bench-name ...]" >&2
  exit 1
fi

TARGET="$1"
OUT_DIR="$2"
shift 2

DEFAULT_BENCHES=(
  reflect_bench_parse
  reflect_bench_ondemand
  reflect_bench_simd
  reflect_bench_typed
  reflect_bench_patch
  reflect_bench_dom
)

EXPLICIT_NAMES=0
BENCH_NAMES=()
if [[ $# -gt 0 ]]; then
  BENCH_NAMES=("$@")
  EXPLICIT_NAMES=1
else
  BENCH_NAMES=("${DEFAULT_BENCHES[@]}")
fi

mkdir -p "$OUT_DIR"

if [[ -f "$TARGET" && -x "$TARGET" ]]; then
  BENCH_NAMES=("$(basename "$TARGET")")
  EXPLICIT_NAMES=0
fi

RUN_LABEL="${RUN_LABEL:-run}"
RUN_LABEL="${RUN_LABEL//[^A-Za-z0-9_.-]/_}"
PAYLOADS="${PAYLOADS:-records}"
ALLOW_FAILURES="${ALLOW_FAILURES:-0}"

EMU=()
if [[ -n "${EMULATOR:-}" ]]; then
  read -r -a EMU <<< "$EMULATOR"
fi
EXTRA=()
if [[ -n "${BENCH_ARGS:-}" ]]; then
  read -r -a EXTRA <<< "$BENCH_ARGS"
fi

log() {
  echo "run_benchmarks[$RUN_LABEL]: $*" >&2
}

FAILURES=0
PASSED=0
SKIPPED=0

find_executable() {
  local bench="$1"
  if [[ -f "$TARGET" && -x "$TARGET" ]]; then
    echo "$TARGET"
    return 0
  fi
  if [[ -f "$TARGET/$bench" && -x "$TARGET/$bench" ]]; then
    echo "$TARGET/$bench"
    return 0
  fi
  if [[ -f "$TARGET/benchmarks/$bench" && -x "$TARGET/benchmarks/$bench" ]]; then
    echo "$TARGET/benchmarks/$bench"
    return 0
  fi
  return 1
}

for bench in "${BENCH_NAMES[@]}"; do
  exe=""
  if [[ -f "$TARGET" && -x "$TARGET" ]]; then
    exe="$TARGET"
    bench="$(basename "$TARGET")"
  elif ! exe="$(find_executable "$bench")"; then
    if [[ "$EXPLICIT_NAMES" -eq 1 ]]; then
      log "FAIL missing executable for $bench"
      FAILURES=$((FAILURES + 1))
    else
      log "SKIP missing executable for $bench"
      SKIPPED=$((SKIPPED + 1))
    fi
    continue
  fi

  list_err="$OUT_DIR/${RUN_LABEL}_${bench}_list_isas.err"
  set +e
  list_out="$("${EMU[@]}" "$exe" --list-isas 2> "$list_err")"
  list_rc=$?
  set -e
  if [[ "$list_rc" -ne 0 ]]; then
    log "FAIL $bench --list-isas exited with $list_rc"
    cat "$list_err" >&2 || true
    FAILURES=$((FAILURES + 1))
    continue
  fi
  rm -f "$list_err"

  ISAS=()
  while IFS= read -r line; do
    line="${line//$'\r'/}"
    [[ -n "$line" ]] && ISAS+=("$line")
  done <<< "$list_out"
  if [[ "${#ISAS[@]}" -eq 0 ]]; then
    log "FAIL $bench reported no supported ISAs"
    FAILURES=$((FAILURES + 1))
    continue
  fi
  log "$bench supported ISAs: ${ISAS[*]}"

  ISA_RUNS=("auto" "${ISAS[@]}")
  BENCH_PAYLOADS=()
  if [[ "$bench" == "reflect_bench_simd" || "$bench" == "reflect_bench_typed" ]]; then
    BENCH_PAYLOADS=("records")
  elif [[ "$bench" == "reflect_bench_patch" ]]; then
    BENCH_PAYLOADS=("all")
  else
    read -r -a BENCH_PAYLOADS <<< "$PAYLOADS"
  fi

  for isa in "${ISA_RUNS[@]}"; do
    for payload in "${BENCH_PAYLOADS[@]}"; do
      args=(--json --payload "$payload")
      if [[ "$isa" != "auto" ]]; then
        args+=(--isa "$isa")
      fi
      if [[ "${#EXTRA[@]}" -gt 0 ]]; then
        args+=("${EXTRA[@]}")
      fi
      json_out="$OUT_DIR/${RUN_LABEL}_${bench}_${payload}_${isa}.json"
      err_out="$OUT_DIR/${RUN_LABEL}_${bench}_${payload}_${isa}.err"
      set +e
      REFLECT_BENCH_LABEL="$RUN_LABEL" "${EMU[@]}" "$exe" "${args[@]}" \
        > "$json_out" 2> "$err_out"
      rc=$?
      set -e
      if [[ "$rc" -eq 0 ]]; then
        if [[ ! -s "$json_out" ]]; then
          log "FAIL $bench isa=$isa payload=$payload produced empty JSON"
          rm -f "$json_out"
          FAILURES=$((FAILURES + 1))
        else
          PASSED=$((PASSED + 1))
          log "OK $bench isa=$isa payload=$payload"
          rm -f "$err_out"
        fi
      elif [[ "$rc" -eq 2 ]]; then
        log "SKIP $bench isa=$isa payload=$payload unsupported: $(tr '\n' ' ' < "$err_out")"
        rm -f "$json_out" "$err_out"
        SKIPPED=$((SKIPPED + 1))
      else
        log "FAIL $bench isa=$isa payload=$payload exited with $rc"
        cat "$err_out" >&2 || true
        if [[ "$ALLOW_FAILURES" == "1" ]]; then
          log "WARN continuing after failure (ALLOW_FAILURES=1)"
        else
          FAILURES=$((FAILURES + 1))
        fi
      fi
    done
  done
done

if command -v python3 >/dev/null 2>&1 && [[ -f "$BENCH_COMPARE" ]]; then
  if python3 "$BENCH_COMPARE" --current "$OUT_DIR" \
      --title "Benchmarks: $RUN_LABEL" \
      --output "$OUT_DIR/summary.md" > "$OUT_DIR/summary.stdout.tmp" 2> "$OUT_DIR/summary.stderr.tmp"; then
    cat "$OUT_DIR/summary.md"
    if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
      cat "$OUT_DIR/summary.md" >> "$GITHUB_STEP_SUMMARY"
    fi
  else
    log "WARN could not generate summary"
    cat "$OUT_DIR/summary.stderr.tmp" >&2 || true
  fi
  rm -f "$OUT_DIR/summary.stdout.tmp" "$OUT_DIR/summary.stderr.tmp"
fi

log "completed: passed=$PASSED skipped=$SKIPPED failures=$FAILURES"
if [[ "$FAILURES" -ne 0 && "$ALLOW_FAILURES" != "1" ]]; then
  exit 1
fi
exit 0
