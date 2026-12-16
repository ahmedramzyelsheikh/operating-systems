#!/usr/bin/env bash
# Checks every relative Markdown link in the repository points at a file or folder that exists.
# Usage: scripts/check-links.sh   (exit code 1 if any link is broken)
set -uo pipefail
cd "$(dirname "$0")/.."
broken=0
while IFS= read -r -d '' file; do
  dir=$(dirname "$file")
  # [text](target) where target is relative (not http, mailto or a pure #anchor)
  grep -oE '\]\([^)#][^)]*\)' "$file" | sed -E 's/^\]\(//; s/\)$//; s/#.*$//; s/[[:space:]].*$//' | while read -r target; do
    case "$target" in http://*|https://*|mailto:*|"") continue ;; esac
    if [ ! -e "$dir/$target" ]; then echo "BROKEN $file -> $target"; fi
  done
done < <(find . -name '*.md' -not -path './.git/*' -not -path '*/bin/*' -print0) | tee /tmp/os-broken-links.txt
[ -s /tmp/os-broken-links.txt ] && broken=1
rm -f /tmp/os-broken-links.txt
exit $broken
