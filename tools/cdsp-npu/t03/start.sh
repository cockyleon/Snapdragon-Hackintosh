#!/bin/bash
# Foreground check only. Does not switch ANE services or install launch jobs.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd "$(dirname "$0")"
fail() { echo "$*" >&2; exit 1; }
[[ $(uname -s) == Darwin && $(uname -r) == 27.3.0 && $(sw_vers -buildVersion) == 26C60 ]] || fail 'Expected 26C60 with the 27.3.0 kernel.'
[[ $EUID == 0 ]] || fail 'Run with sudo bash start.sh'
shasum -a 256 -c SHA256.check
for f in /usr/local/lib/libcdsprpc.dylib /usr/local/bin/x1e-npud /usr/local/bin/x1e-ane-stat /usr/local/libexec/x1e-aned; do
    codesign --verify --strict "$f"
    cmp "build/cdsp-npu/${f##*/}" "$f"
done
for f in /usr/local/lib/dsp /private/var/firmware/qcom/x1e80100/LENOVO/83ED/dsp; do
    cmp build/cdsp-npu/libx1e_npu_skel.so "$f/libx1e_npu_skel.so"
done
codesign --verify --strict /Library/GPUBundles/NativeAdrenoMetalV2.bundle
if pgrep -x x1e-npud >/dev/null || pgrep -x x1e-aned >/dev/null || [[ -e /Library/LaunchDaemons/com.x1e.aned.plist ]]; then fail 'Check existing NPU services first.'; fi
[[ $(sysctl -n debug.x1e_cdsp_pas) == 0 ]] || fail 'Not a fresh PAS. Do not retry.'
[[ " $(sysctl -n debug.x1e_cdsp_stats) " == *" activeNpu=0 "* ]] || fail 'CDSP busy.'
codesign --verify --strict ./module-check
unset X1E_NPU_SHELL DSP_LIBRARY_PATH
umask 077
log=$(mktemp /private/tmp/x1e-module.XXXXXXXX)
echo "Module log: $log"
echo 'Waiting 60 s, then checking WindowServer and VPU twice.'
/bin/sh ./x1e-cdsp-npu-boot.sh
ready() {
    local stats
    stats=$(sysctl -n debug.x1e_cdsp_stats) || return 1
    echo "$stats"
    local field
    for field in stage=11 glinkUp=1 rootPdStage=5 activeNpu=0 cbMask=0x1 invErr=0 invTo=0 coherent=1 irqEn=1; do
        [[ " $stats " == *" $field "* ]] || return 1
    done
    ! pgrep -x x1e-npud >/dev/null && ! pgrep -x x1e-aned >/dev/null
}
ready || fail 'CDSP not ready or busy. Do not repeat PAS.'
if ! ./module-check 2>&1 | tee "$log"; then
    sysctl -n debug.x1e_cdsp_stats
    fail 'Module probe failed. Do not retry on this boot.'
fi
sleep 1
ready || fail 'Check client cleanup and RPC counters. Do not retry.'
grep -q 'rc=0x0 path=apps_mem$' "$log" || fail 'Missing apps_mem open.'
for op in apps_mem_map apps_mem_unmap; do
    grep -q " $op .* -> kr=0x0 dsp=0x0" "$log" || fail "Missing successful $op."
done
if grep -E ' apps_mem_(map|unmap) ' "$log" | grep -v ' -> kr=0x0 dsp=0x0' ; then
    fail 'A loader mapping operation failed.'
fi
echo 'Module probe passed. Starting one foreground npud.'
exec /usr/local/bin/x1e-npud
