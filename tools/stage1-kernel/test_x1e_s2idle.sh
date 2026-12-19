#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the exact C implementation from 0038 without a prepared XNU tree.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
patch="$here/../../patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for ext in c h; do
    awk -v path="w/osfmk/arm64/x1e_s2idle.$ext" '
        /^diff --git / { target = ($4 == path); data = 0; next }
        target && /^@@ -0,0 / { data = 1; next }
        data && /^\+/ && !/^\+#include </ { print substr($0, 2) }
    ' "$patch" > "$tmp/x1e_s2idle.$ext"
    test -s "$tmp/x1e_s2idle.$ext"
done
for mode in plain sanitizers; do
    opts=(-O2)
    if [[ $mode == sanitizers ]]; then
        if [[ $(uname -s) == Darwin ]]; then
            opts=(-O1 -g -fsanitize=undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
        else
            opts=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
        fi
    fi
    "${CC:-clang}" -std=c11 -Wall -Wextra -Werror -pthread "${opts[@]}" -I "$tmp" \
        "$here/test_x1e_s2idle.c" -o "$tmp/test"
    if command -v timeout >/dev/null 2>&1; then
        timeout 30 "$tmp/test"
    else
        "$tmp/test"
    fi
    echo "test_x1e_s2idle ($mode): PASS"
done
