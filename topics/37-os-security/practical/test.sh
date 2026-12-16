#!/usr/bin/env bash
# 1. A stack buffer overflow, with and without a canary. 2. The sandbox tool: allowed vs denied file access, no network.
set -u
cd "$(dirname "$0")"
fail=0
long=$(printf 'A%.0s' $(seq 1 64))

out=$(./bin/smash_canary world 2>&1); rc=$?
[ $rc -eq 0 ] && [ "$out" = "hello, world" ] || { echo "  FAIL: smash_canary with a short name: rc $rc, $out"; fail=1; }
out=$( (./bin/smash_canary "$long") 2>&1); rc=$?
if [ $rc -eq 134 ] && grep -q "stack smashing detected" <<<"$out"; then
    echo "  ok: with a canary, the overflow is caught before the return: SIGABRT, \"stack smashing detected\""
else echo "  FAIL: smash_canary: rc $rc, $out"; fail=1; fi
rc=$( (./bin/smash_nocanary "$long" >/dev/null 2>&1; echo $?) 2>/dev/null )
if [ $rc -ge 128 ] && [ $rc -ne 134 ]; then
    echo "  ok: without a canary, the function returns to the overwritten address: killed by signal $((rc - 128)) ($(kill -l $((rc - 128))))"
else echo "  FAIL: smash_nocanary should crash on return, rc $rc"; fail=1; fi

./bin/sandbox -r /usr -r /etc -- cat /etc/hostname >/dev/null 2>&1; rc=$?
if [ $rc -eq 3 ]; then echo "  SKIP: Landlock unavailable for the sandbox demo"
else
    [ $rc -eq 0 ] && echo "  ok: sandbox -r /usr -r /etc: cat /etc/hostname works" || { echo "  FAIL: allowed read failed ($rc)"; fail=1; }
    err=$(./bin/sandbox -r /usr -- cat /etc/hostname 2>&1); rc=$?
    if [ $rc -ne 0 ] && grep -q "Permission denied" <<<"$err"; then echo "  ok: sandbox -r /usr: $err"
    else echo "  FAIL: /etc should be denied: rc $rc, $err"; fail=1; fi
fi
err=$(./bin/sandbox -n -- bash -c 'exec 3<>/dev/tcp/127.0.0.1/9' 2>&1); rc=$?
if [ $rc -ne 0 ] && grep -qi "permission denied" <<<"$err"; then echo "  ok: sandbox -n: a TCP connect fails: socket() → EACCES"
else echo "  FAIL: sandbox -n should block sockets: rc $rc, $err"; fail=1; fi
exit $fail
