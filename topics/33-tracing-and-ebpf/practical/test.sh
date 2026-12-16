#!/usr/bin/env bash
# If bpftrace and passwordless sudo exist: start an eBPF program on the openat tracepoint in the background, wait until
# it's attached, open a file with cat, then stop bpftrace with SIGINT so it prints its map. The counts are aggregated
# in the kernel; only the summary crosses to user space.
set -uo pipefail
cd "$(dirname "$0")"
if ! command -v bpftrace >/dev/null; then echo "  SKIP: bpftrace not installed"; exit 0; fi
if ! sudo -n true 2>/dev/null; then echo "  SKIP: bpftrace needs root"; exit 0; fi
out=$(mktemp)
trap 'rm -f "$out"' EXIT
sudo -n bpftrace -e 'tracepoint:syscalls:sys_enter_openat /comm == "cat"/ { @opens[str(args.filename)] = count(); }' >"$out" 2>&1 &
bt=$!
for _ in $(seq 1 60); do grep -q "Attaching" "$out" && break; kill -0 $bt 2>/dev/null || break; sleep 0.5; done
sleep 1
for _ in 1 2 3; do cat /etc/hostname >/dev/null; done
sleep 1
sudo -n kill -INT $(pgrep -P $bt bpftrace || echo $bt) 2>/dev/null
wait $bt
rc=$?
if grep -q "@opens\[/etc/hostname\]: [1-9]" "$out"; then
    echo "  ok: an eBPF program on sys_enter_openat counted cat opening /etc/hostname: $(grep -m1 '@opens\[/etc/hostname\]' "$out")"
elif ! grep -q "Attaching" "$out"; then
    echo "  SKIP: bpftrace could not attach here (rc $rc): $(head -2 "$out")"
else
    echo "  FAIL: the map has no entry for /etc/hostname"; head -10 "$out"; exit 1
fi
