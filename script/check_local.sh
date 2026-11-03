#!/usr/bin/env bash
# Lightweight checks only: one compiler job, small 5-cell fixtures, no training/full benchmarks.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
OUT="$ROOT/reports/verification/$(date '+%Y%m%d-%H%M%S')"
mkdir -p "$OUT"
SUMMARY="$OUT/summary.txt"
FAILURES=0
step() {
  local name="$1"; shift
  if "$@" > "$OUT/$name.log" 2>&1; then
    printf 'PASS %s\n' "$name" | tee -a "$SUMMARY"
  else
    printf 'FAIL %s (see %s)\n' "$name" "$OUT/$name.log" | tee -a "$SUMMARY"
    FAILURES=$((FAILURES+1))
  fi
}
cancel_check() {
  "${CC:-cc}" -O2 -std=c11 -D_GNU_SOURCE -Icore/include core/tests/test_cancel.c core/src/*.c -lm -lpthread -o "$OUT/cancel-check" && "$OUT/cancel-check"
}
step terminal make -C terminal -j 1
step cancellation cancel_check
if [[ "$(uname -s)" == Darwin && -f macOS/Package.swift ]]; then
  step native swift test --package-path macOS --disable-sandbox -j 1 --filter CriticalFlowTests
fi
printf 'Report: %s\n' "$SUMMARY"
[[ "$FAILURES" == 0 ]]
