#!/usr/bin/env bash
# Builds and tests every practical (topics/*/practical). Labs that need root or special kernel features skip
# themselves with a SKIP line when the machine can't run them; in CI they run with passwordless sudo.
# Usage: scripts/test-labs.sh [topic-number-prefix...]     e.g. scripts/test-labs.sh 05 24
# Each lab gets LAB_TIMEOUT seconds (default 300), so a hang fails fast instead of blocking.
set -uo pipefail
cd "$(dirname "$0")/.."
failed=() passed=0
for lab in topics/*/practical; do
  [ -f "$lab/Makefile" ] || continue
  topic=$(basename "$(dirname "$lab")")
  if [ $# -gt 0 ]; then
    match=0; for p in "$@"; do [[ "$topic" == "$p"* ]] && match=1; done
    [ $match = 1 ] || continue
  fi
  echo "### $topic"
  if timeout "${LAB_TIMEOUT:-300}" make -s -C "$lab" test; then passed=$((passed + 1)); else failed+=("$topic"); fi
done
echo
echo "practicals passed: $passed, failed: ${#failed[@]}"
for f in "${failed[@]}"; do echo "  FAILED: $f"; done
[ ${#failed[@]} -eq 0 ]
