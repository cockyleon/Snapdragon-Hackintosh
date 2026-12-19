#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Run after CDSP bring-up on a fresh macOS boot. No reboot or PAS reset here.
set -euo pipefail
export X1E_NPU_DAEMON=0
bench=/usr/local/bin/x1e_npu_bench
check_released() {
    local stats clients i
    for ((i=0; i<20; i++)); do
        stats=$(sysctl -n debug.x1e_cdsp_stats) || return 1
        clients=$(ioreg -r -c X1ECdspUserClient) || return 1
        if [[ " $stats " == *" activeNpu=0 cbMask=0x1 "* && -z "$clients" ]]; then
            printf '%s\n' "$stats"
            return 0
        fi
        sleep 0.1
    done
    printf 'CDSP not idle. Stopping.\n%s\n%s\n' "$stats" "$clients" >&2
    return 1
}
check_released
for mode in --idle-only --kill-only --w8a8-scalar --w8a8-small --w8a8-only; do
    printf '\nRunning %s\n' "$mode"
    if "$bench" "$mode"; then
        check_released
    else
        rc=$?
        printf 'Stopped at %s (rc=%d)\n' "$mode" "$rc" >&2
        sysctl debug.x1e_cdsp_stats || true
        ioreg -r -c X1ECdspUserClient || true
        exit "$rc"
    fi
done
echo 'Isolated checks passed.'
