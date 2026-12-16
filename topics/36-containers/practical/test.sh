#!/usr/bin/env bash
# The demo: a shell command inside minicontainer. Then, if we're not root but sudo works (as on CI), rerun the test as
# root to cover the cgroup checks and the rootfs path that doesn't need a user namespace.
set -u
cd "$(dirname "$0")"
run() { "$@" ./bin/minicontainer -- /bin/sh -c 'echo "  inside: hostname=$(hostname) uid=$(id -u) processes=$(ls -d /proc/[0-9]* | wc -l) root: $(ls / | tr "\n" " ")"'; }
if [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null && sudo -n true 2>/dev/null; then
    echo "  (rerunning test_container as root)"
    sudo -n ./bin/test_container || exit 1
    run sudo -n
else
    run || echo "  (minicontainer could not run here)"
fi
