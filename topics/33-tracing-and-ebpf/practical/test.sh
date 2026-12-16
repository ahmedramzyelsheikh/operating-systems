#!/usr/bin/env bash
# If bpftrace and passwordless sudo exist, attach an eBPF program to a tracepoint and check it sees cat opening a file.
# The program counts opens in a map (aggregated in the kernel, printed when bpftrace exits) rather than printing per
# event: per-event output can be lost when the traced command exits before bpftrace drains its buffer.
set -uo pipefail
cd "$(dirname "$0")"
if ! command -v bpftrace >/dev/null; then echo "  SKIP: bpftrace not installed"; exit 0; fi
if ! sudo -n true 2>/dev/null; then echo "  SKIP: bpftrace needs root"; exit 0; fi
out=$(sudo timeout 60 bpftrace -e 'tracepoint:syscalls:sys_enter_openat /comm == "cat"/ { @opens[str(args.filename)] = count(); }' -c "cat /etc/hostname" 2>&1)
rc=$?
if grep -q "@opens\[/etc/hostname\]: [1-9]" <<<"$out"; then echo "  ok: an eBPF program on sys_enter_openat saw cat open /etc/hostname"
elif [ $rc -ne 0 ]; then echo "  SKIP: bpftrace could not run here (rc $rc): $(head -2 <<<"$out")"
else echo "  FAIL: the map has no entry for /etc/hostname"; echo "$out" | head -5; exit 1; fi
