#!/usr/bin/env bash
# Builds the driver; with root, loads it, runs the user-space tests against /dev/ringbuf_lab, and unloads it.
set -uo pipefail
cd "$(dirname "$0")"
KDIR=/lib/modules/$(uname -r)/build
if [ ! -f "$KDIR/include/generated/autoconf.h" ] && [ ! -f "$KDIR/include/config/auto.conf" ]; then
  echo "  SKIP: no usable kernel headers for $(uname -r)"; exit 0
fi
make -s module >/tmp/ringbuf_build.log 2>&1 || { echo "  FAIL: module build"; tail -20 /tmp/ringbuf_build.log; exit 1; }
echo "  ok: built ringbuf_lab.ko"
if ! sudo -n true 2>/dev/null; then echo "  SKIP: loading needs root"; exit 0; fi
sudo rmmod ringbuf_lab 2>/dev/null
sudo insmod ./ringbuf_lab.ko || { echo "  SKIP: insmod refused (signing/lockdown?)"; exit 0; }
for _ in 1 2 3 4 5 6 7 8 9 10; do [ -e /dev/ringbuf_lab ] && break; sleep 0.2; done   # udev/devtmpfs creates the node
ls -l /dev/ringbuf_lab
./bin/test_ringbuf; rc=$?
sudo rmmod ringbuf_lab
exit $rc
