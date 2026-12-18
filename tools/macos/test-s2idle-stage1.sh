#!/bin/bash
# SPDX-License-Identifier: MIT
# One client-only round on a known Stage 1 diagnostic kernel.
# Pass the expected Mach-O kernel UUID from the verified build, never the running value.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
umask 077
expected_kernel=${1:-}
fail() { echo "停止测试。$*" >&2; exit 1; }
[[ $(uname -s) == Darwin && $EUID -ne 0 ]] || fail '请在 Mac 普通用户的终端运行。'
[[ -n "$expected_kernel" ]] || fail '缺少诊断版内核标识，请使用配套的 .command 文件。'
[[ $(sysctl -n kern.uuid) == "$expected_kernel" ]] || fail '当前内核与本轮诊断版不符。请勿使用旧版脚本。'
log=$(mktemp "$HOME/Desktop/S2Idle-stage1-$(date +%Y%m%d-%H%M%S)-XXXXXX")
record() { printf '%s\n' "$*" | tee -a "$log"; }
get() { sysctl -n "$1"; }
field() {
    awk -v key="$1" '{for(i=1;i<=NF;i++) if(index($i,key "=")==1){print substr($i,length(key)+2);exit}}' <<<"$2"
}
snapshot() {
    record "$(date '+%F %T %Z')  $1"
    sysctl kern.boottime machdep.x1e_sleep debug.x1e_gpu_slumber_stats debug.x1e_lid_open | tee -a "$log"
    pmset -g batt | tee -a "$log"
}
check_ready() {
    [[ $(get debug.x1e_sleep_enable) == 0 ]] || fail '睡眠已开启，请先恢复默认状态。'
    [[ $(get debug.x1e_lid_open) == 1 ]] || fail '请保持开盖。'
    pmset -g batt | grep -F 'AC Power' >/dev/null || fail '请接上电源。'
    [[ $(field count "$(get machdep.x1e_sleep)") == 0 ]] || fail '本次开机已有睡眠记录，请保留现场。'
}
record "阶段 1 记录保存在 $log"
snapshot '只读检查'
check_ready
echo '请保存工作并保持开盖。测试可能黑屏或需要强制重启。只执行阶段 1。'
echo '如卡死，强制重启后直接选 Omarchy Linux，避免 macOS 覆盖日志。'
read -r -p '输入 1 并回车开始，直接回车退出。' answer
[[ "$answer" == 1 ]] || exit 0
sudo -v
check_ready
old_stage=$(get debug.x1e_sleep_stage)
old_flags=$(get debug.x1e_sleep_flags)
old_max=$(get debug.x1e_sleep_max)
[[ $old_stage == 3 && $old_flags == 0 && $old_max == 0 ]] || fail '阶段或标志已改动，请先核对基线。'
restore() {
    sudo sysctl -w debug.x1e_sleep_enable=0 >/dev/null || return 1
    [[ $(get debug.x1e_sleep_enable) == 0 ]] || return 1
    sudo sysctl -w debug.x1e_sleep_stage="$old_stage" debug.x1e_sleep_flags="$old_flags" debug.x1e_sleep_max="$old_max" >/dev/null
}
cleanup() {
    local result=$?
    trap - EXIT HUP INT TERM
    if ! restore; then
        record '恢复失败，请立即执行 sudo sysctl -w debug.x1e_sleep_enable=0'
        result=1
    fi
    sync
    exit "$result"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
sudo sysctl -w debug.x1e_sleep_flags=0 debug.x1e_sleep_stage=1 debug.x1e_sleep_max=0 >/dev/null
[[ $(get debug.x1e_sleep_stage) == 1 && $(get debug.x1e_sleep_flags) == 0 && $(get debug.x1e_sleep_max) == 0 ]] || fail '阶段设置失败。'
before=$(get machdep.x1e_sleep)
gpu0=$(get debug.x1e_gpu_slumber_stats)
[[ $(field slumber "$gpu0") == 0 && $(field gx "$gpu0") == 1 ]] || fail 'GPU 还未就绪。'
[[ $(field count "$before") == 0 && $(field aborts "$before") == 0 ]] || fail '已有测试记录，停止。'
boot=$(get kern.boottime)
snapshot '睡前'
record "GPU 基线 $gpu0"
sync
sudo sysctl -w debug.x1e_sleep_enable=1 >/dev/null
[[ $(get debug.x1e_sleep_enable) == 1 && $(get debug.x1e_sleep_stage) == 1 && $(get debug.x1e_lid_open) == 1 ]] || fail '未能安全开启阶段 1。'
gpu1=$(get debug.x1e_gpu_slumber_stats)
[[ $(field slumber "$gpu1") == 0 && $(field gx "$gpu1") == 1 && $(field fail "$gpu1") == "$(field fail "$gpu0")" && $(field entries "$gpu1") == "$(field entries "$gpu0")" ]] || fail 'GPU 状态发生变化，未请求睡眠。'
record '已开启阶段 1，准备请求一次睡眠。'
sync
sudo pmset sleepnow
for ((i=0; i<45; i++)); do
    sleep 1
    if [[ $(field count "$(get machdep.x1e_sleep)") != 0 ]]; then break; fi
done
sleep 2
after=$(get machdep.x1e_sleep)
gpu2=$(get debug.x1e_gpu_slumber_stats)
restore
trap - EXIT HUP INT TERM
record "返回时 $after"
record "GPU 返回时 $gpu2"
snapshot '测试后，睡眠已关闭'
{ sudo dmesg | grep -E '\[x1e-sleep\]|ME_INIT.*TIMEOUT|HFI.*(FAILED|TIMEOUT)|WillSleep flush' | tail -45; } >>"$log" 2>&1 || true
sync
[[ $(get kern.boottime) == "$boot" && $(field count "$after") == 1 && $(field aborts "$after") == 0 &&
   $(field last_stage "$after") == 1 && $(field last_flags "$after") == 0 &&
   $(field last_reason "$after") == 'clients(7)' && $(field missing "$after") =~ ^(0|0x0+)$ ]] || {
    record '阶段 1 未通过。请保留日志，停止后续测试。'; exit 1; }
for key in entries fail; do
    value=$(field "$key" "$gpu0")
    [[ -n $value && $(field "$key" "$gpu2") == "$value" ]] || {
        record "GPU $key 发生变化，未能隔离下电。请保留日志。"; exit 1; }
done
[[ $(field slumber "$gpu2") == 0 && $(field gx "$gpu2") == 1 ]] || {
    record 'GPU 尚未恢复，请保留日志。'; exit 1; }
record '阶段 1 计数及 GPU 检查通过。请检查屏幕亮度、键鼠、网络、蓝牙、声音、文件读写。到此停止。'
sync
