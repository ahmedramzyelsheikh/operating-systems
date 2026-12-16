#!/usr/bin/env bash
# Real-time priorities need privilege: if we're not root but sudo works (as on CI), rerun test_rt as root.
set -u
cd "$(dirname "$0")"
if [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null && sudo -n true 2>/dev/null; then
    echo "  (rerunning test_rt as root for SCHED_FIFO)"
    sudo -n ./bin/test_rt || exit 1
    sudo -n ./bin/cyclic -l 2000 -p 80 -m | head -3
else
    ./bin/cyclic -l 1000 | head -3
fi
