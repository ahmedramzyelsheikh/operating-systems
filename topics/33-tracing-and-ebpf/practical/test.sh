#!/usr/bin/env bash
# If bpftrace and passwordless sudo exist: start an eBPF program on the openat tracepoint in the background, wait until
# its BEGIN probe reports READY (BEGIN fires only after every probe is attached), then keep opening a file with cat
# until bpftrace has counted three opens and exits by itself; `timeout` bounds it in any case. The counts are
# aggregated in the kernel; only the summary map crosses to user space.
set -uo pipefail
cd "$(dirname "$0")"
if ! command -v bpftrace >/dev/null; then echo "  SKIP: bpftrace not installed"; exit 0; fi
if ! sudo -n true 2>/dev/null; then echo "  SKIP: bpftrace needs root"; exit 0; fi
out=$(mktemp)
trap 'rm -f "$out"' EXIT
sudo -n timeout -s INT 60 bpftrace -B line -e '
BEGIN { printf("READY\n"); }
tracepoint:syscalls:sys_enter_openat /comm == "cat"/ {
    @opens[str(args.filename)] = count();
    if (str(args.filename) == "/etc/hostname") { @seen++; }
}
interval:ms:200 { if (@seen >= 3) { exit(); } }' >"$out" 2>&1 &
bt=$!
for _ in $(seq 1 90); do grep -q "READY" "$out" && break; [ -n "$(jobs -rp)" ] || break; sleep 0.5; done
for _ in $(seq 1 100); do                      # until bpftrace exits (at most ~50 s)
    [ -n "$(jobs -rp)" ] || break
    cat /etc/hostname >/dev/null
    sleep 0.5
done
wait $bt
rc=$?
if grep -q "@opens\[/etc/hostname\]: [1-9]" "$out"; then
    echo "  ok: an eBPF program on sys_enter_openat counted cat opening /etc/hostname: $(grep -m1 '@opens\[/etc/hostname\]' "$out")"
elif ! grep -q "READY" "$out"; then
    echo "  SKIP: bpftrace could not attach here (rc $rc): $(head -2 "$out")"
else
    echo "  FAIL: the map has no entry for /etc/hostname"; head -10 "$out"; exit 1
fi
