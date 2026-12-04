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
step terminal-input make -C terminal -j 1 input-check
step terminal-layout make -C terminal -j 1 ui-check
step core-input make -C core -j 1 test-input
step cancellation cancel_check
step learning make -C core -j 1 test-learn
if [[ "$(uname -s)" == Darwin && -f macOS/Package.swift ]]; then
  CACHE="$ROOT/macOS/.build/cache"
  mkdir -p "$CACHE/modules" "$CACHE/packages"
  export CLANG_MODULE_CACHE_PATH="$CACHE/modules"
  export SWIFTPM_MODULECACHE_OVERRIDE="$CACHE/modules"
  step native swift test --package-path macOS --disable-sandbox --cache-path "$CACHE/packages" -j 1
fi
printf 'Report: %s\n' "$SUMMARY"
[[ "$FAILURES" == 0 ]]
