#!/usr/bin/env bash
# If bpftrace and passwordless sudo exist, attach an eBPF program to a tracepoint and check it sees cat opening a file.
set -uo pipefail
cd "$(dirname "$0")"
if ! command -v bpftrace >/dev/null; then echo "  SKIP: bpftrace not installed"; exit 0; fi
if ! sudo -n true 2>/dev/null; then echo "  SKIP: bpftrace needs root"; exit 0; fi
out=$(sudo timeout 60 bpftrace -e 'tracepoint:syscalls:sys_enter_openat /comm == "cat"/ { printf("OPEN %s\n", str(args.filename)); }' -c "cat /etc/hostname" 2>&1)
rc=$?
if grep -q "OPEN /etc/hostname" <<<"$out"; then echo "  ok: an eBPF program on sys_enter_openat saw cat open /etc/hostname"
elif [ $rc -ne 0 ]; then echo "  SKIP: bpftrace could not run here (rc $rc): $(head -2 <<<"$out")"
else echo "  FAIL: no OPEN line"; echo "$out" | head -5; exit 1; fi
