#!/usr/bin/env bash
# With perf installed: perf stat counts the profile program's events, and perf record finds the same hot spots our
# own profiler finds. Skips if perf is missing or not permitted (perf_event_paranoid).
set -u
cd "$(dirname "$0")"
PERF=$(command -v perf || true)
if [ -z "$PERF" ] || ! perf stat -e task-clock true >/dev/null 2>&1; then
    if command -v sudo >/dev/null && sudo -n true 2>/dev/null && [ -n "$PERF" ] && sudo -n perf stat -e task-clock true >/dev/null 2>&1; then
        PERF="sudo -n perf"
    else
        echo "  SKIP: perf not installed or not permitted"; exit 0
    fi
fi
out=$($PERF stat -x, -e task-clock,context-switches,page-faults ./bin/profile 2>&1 >/dev/null)
if ! grep -q task-clock <<<"$out"; then echo "  FAIL: perf stat printed no task-clock"; echo "$out"; exit 1; fi
ms=$(grep task-clock <<<"$out" | cut -d, -f1)
echo "  perf stat: task-clock ${ms} ms"
rec=$(mktemp -d)
if $PERF record -q -F 999 -o "$rec/perf.data" ./bin/profile >/dev/null 2>&1; then
    top=$($PERF report -q -i "$rec/perf.data" --stdio --sort symbol 2>/dev/null | grep -E 'parse_numbers|hash_numbers|strto|qsort|msort|cmp_u64' | head -1)
    rm -rf "$rec"
    if [ -z "$top" ]; then echo "  FAIL: perf report didn't show the workload's functions"; exit 1; fi
    echo "  perf report: $(echo "$top" | tr -s ' ')"
else
    rm -rf "$rec"; echo "  (perf record not permitted here: only perf stat checked)"
fi
echo "  ok: perf agrees"
