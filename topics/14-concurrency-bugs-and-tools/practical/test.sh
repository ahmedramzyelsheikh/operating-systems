#!/usr/bin/env bash
# Runs each buggy program and expects a ThreadSanitizer report; runs each fixed one and expects silence.
# TSan needs predictable mappings: newer kernels randomise mmap with more bits than TSan expects, so ASLR is
# disabled for these runs with setarch -R.
set -uo pipefail
cd "$(dirname "$0")"
run() { if setarch "$(uname -m)" -R true 2>/dev/null; then setarch "$(uname -m)" -R "$@"; else "$@"; fi; }
export TSAN_OPTIONS="halt_on_error=0 exitcode=66"
fail=0
check() {
  local prog=$1 expect=$2 out rc
  out=$(run "./bin/${prog}_bug" 2>&1); rc=$?
  if [ $rc -eq 66 ] && grep -q "ThreadSanitizer: $expect" <<<"$out"; then echo "  ok: $prog — TSan reports '$expect'"
  else echo "  FAIL: ${prog}_bug: expected '$expect' (exit $rc)"; echo "$out" | head -5; fail=1; fi
  out=$(run "./bin/${prog}_ok" 2>&1); rc=$?
  if [ $rc -eq 0 ] && ! grep -q "ThreadSanitizer" <<<"$out"; then echo "  ok: $prog (fixed) — clean"
  else echo "  FAIL: ${prog}_ok should be clean (exit $rc)"; echo "$out" | head -5; fail=1; fi
}
check race_counter "data race"
check atomicity "data race"
check order_violation "data race"
check lock_order "lock-order-inversion"
exit $fail
