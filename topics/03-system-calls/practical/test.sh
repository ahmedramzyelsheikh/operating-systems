#!/usr/bin/env bash
# If strace is available, prove that all four ways end in exactly one write(2) system call each.
set -euo pipefail
cd "$(dirname "$0")"
if ! command -v strace >/dev/null; then echo "  SKIP: strace not installed (sudo apt install strace)"; exit 0; fi
if ! strace -o /dev/null true 2>/dev/null; then echo "  SKIP: ptrace not permitted here"; exit 0; fi
out=$(mktemp)
strace -e trace=write -o "$out" ./bin/fourways >/dev/null
n=$(grep -c '^write(1,' "$out")
rm -f "$out"
if [ "$n" -eq 4 ]; then echo "  ok: strace saw 4 write(1, ...) calls"; else echo "  FAIL: expected 4 writes, strace saw $n"; exit 1; fi
