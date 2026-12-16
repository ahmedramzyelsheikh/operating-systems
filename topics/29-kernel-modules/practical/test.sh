#!/usr/bin/env bash
# Builds the module against the running kernel's headers, then (with passwordless sudo) loads it, reads /proc,
# checks the kernel log and parameters, refuses a bad parameter, and unloads it.
set -uo pipefail
cd "$(dirname "$0")"
KDIR=/lib/modules/$(uname -r)/build
if [ ! -f "$KDIR/include/generated/autoconf.h" ] && [ ! -f "$KDIR/include/config/auto.conf" ]; then
  echo "  SKIP: no usable kernel headers for $(uname -r) (install linux-headers-$(uname -r))"; exit 0
fi
if ! make -s module >/tmp/hello_lab_build.log 2>&1; then
  echo "  FAIL: module build"; tail -20 /tmp/hello_lab_build.log; exit 1
fi
echo "  ok: built hello_lab.ko with kbuild"
modinfo ./hello_lab.ko | grep -q "parm:.*name" && echo "  ok: modinfo lists the parameters" || { echo "  FAIL: modinfo"; exit 1; }
if ! sudo -n true 2>/dev/null; then echo "  SKIP: loading needs root (no passwordless sudo here)"; exit 0; fi

fail=0
sudo rmmod hello_lab 2>/dev/null
if sudo insmod ./hello_lab.ko times=0 2>/dev/null; then echo "  FAIL: times=0 should be refused"; fail=1; sudo rmmod hello_lab; else echo "  ok: init returned -EINVAL for times=0, load refused"; fi
if ! sudo insmod ./hello_lab.ko name=student times=2; then
  echo "  SKIP: insmod refused (module signing enforced / lockdown?)"; sudo dmesg | tail -3; exit 0
fi
out=$(cat /proc/hello_lab)
[ "$(grep -c 'hello, student' <<<"$out")" -eq 2 ] && echo "  ok: /proc/hello_lab greets twice" || { echo "  FAIL: /proc output: $out"; fail=1; }
cat /proc/hello_lab >/dev/null
grep -q "reads: 3" /proc/hello_lab && echo "  ok: state persists in the kernel between reads" || { echo "  FAIL: read counter"; fail=1; }
[ "$(cat /sys/module/hello_lab/parameters/name)" = student ] && echo "  ok: parameter visible in sysfs" || { echo "  FAIL: sysfs parameter"; fail=1; }
lsmod | grep -q '^hello_lab' && echo "  ok: listed by lsmod" || { echo "  FAIL: lsmod"; fail=1; }
sudo rmmod hello_lab
[ ! -e /proc/hello_lab ] && echo "  ok: unloaded, /proc entry removed" || { echo "  FAIL: /proc entry still there"; fail=1; }
sudo dmesg | grep -q "hello_lab: unloaded after 4 reads" && echo "  ok: exit function logged to the kernel log" || { echo "  FAIL: dmesg"; fail=1; }
exit $fail
