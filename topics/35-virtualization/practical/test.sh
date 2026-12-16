#!/usr/bin/env bash
# test_kvm skips without /dev/kvm access. If /dev/kvm exists but needs root (as on CI runners), rerun it with sudo.
set -u
cd "$(dirname "$0")"
if [ -e /dev/kvm ] && ! [ -r /dev/kvm -a -w /dev/kvm ]; then
    if command -v sudo >/dev/null && sudo -n true 2>/dev/null; then
        echo "  (rerunning test_kvm as root for /dev/kvm access)"
        sudo -n ./bin/test_kvm && sudo -n ./bin/tinykvm
        exit $?
    fi
    echo "  SKIP: /dev/kvm needs root and sudo isn't available"
elif [ -e /dev/kvm ]; then
    ./bin/tinykvm
else
    echo "  SKIP: no /dev/kvm"
fi
