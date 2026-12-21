# 已毕业子系统总览（`dev` 日用稳态基线）

> **更新日期**：2026-12-20 · 机型：Lenovo Yoga Slim 7x 83ED · 系统：macOS 27.3（`26C60` / KC `3fd40792` / `unixnu.toml` `405/1023 B`）

本页汇总所有已通过实机验收、进入日常稳态的子系统；详细提交记录、实测证据与回归命令请按子系统点阅对应文档。

| 子系统 | 已毕业核心能力 | 关键实测结论 | 详细文档 |
| :--- | :--- | :--- | :--- |
| **显示 / GPU / Metal / UI** | 90 Hz OLED、GPU DCVS & Slumber（500 ms 息屏防抖 / GX MMIO 判活 / HFI 加固）、DPU 暂停 + eDP D3/D0 重训、抢占恢复防 `StaleGeneration`、`X1EHud` 切档、相册 XR10 & Live Photo 255 字符根治、原版灵动岛 + 35 pt 紧凑菜单栏 + `X1ERoundedCorners` 圆角遮罩 | `preempt=1` 零闪烁、热唤醒 `4.2–4.6 ms`、eDP D3 重训 100% 零错、`WindowServer` 稳定；`topInset=35.0 pt`、截屏无黑边 | [display-gpu-metal.md](display-gpu-metal.md) |
| **CPU / 温控 / 电源 / 深睡 / 音频** | CPU `schedutil (gov=4)`、EC 风扇 I2C5 自愈、自动亮度/原彩（`tcs3408`）、GPIO 71 合盖防误触、电池健康/充电上限、`AppleSMC type-0/1`、**PR #29 原生深度睡眠（`x1e-sleep=1 / pd_mode=4` + RPMh DRV2 + PDC/QTMR + GWDT 修正）**、**WSA8845 2S UVLO + PA FSM 自愈** | 8m21s 离电合盖深睡 **APSS 整簇断电 `99.90%`**、17 轮 QTMR 零错、Lid PDC **`WakeTime=0.214 s`**、NTP 误差 `-0.033 s`；4 功放 `diag=5000000` 自动恢复正常发声 | [cpu-thermal-ec-power.md](cpu-thermal-ec-power.md) |
| **Wi-Fi / 蓝牙 / AWDL / AirDrop** | Wi-Fi 开机自动连、802.1X 企业网定向快切、5 GHz 定向快连、**深睡 MHI M3 / PCIe4 ASPM + `gWifiIrqMasked` 解耦 + `x1e_a80211_post_wake()` / `event 55` 醒后自动重连**、AWDL `dp_mode=0`、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0` | 802.1X 热点→企业网快切 **`0.249 s` 关联 / `5.405 s` 全程**（跨深睡 **`0.129 s` 关联 / `5.284 s` 零手点自动重连**）；普通 5 GHz 开机快连 `0.354 s`；蓝牙稳态零重启；AirDrop「所有人」双向可用 | [wifi-bt-airdrop.md](wifi-bt-airdrop.md) |
| **USB / 摄像头 / 存储 / NVRAM / iCloud / 基础** | USB 扩展坞 & 全 Hub 下游口唤醒（`RTL8153` 千兆网卡）、独立 `X1ECamera` + `'usb '` CMIO、双 Bank NVMe NVRAM、iCloud (`FairPlayIOKit` + `X1EEAN` + `X1ESoftwareAES`)、`nullfs` + `0045 mockfs`、6 路 SMMU `0x68`、`SnapI2CHID` 队列/PTP、`check-bootargs-len.py` 门禁 | `RTL8153` 1.00 Gbps 0 丢包；摄像头 103 帧零丢帧；NVRAM/EAN 跨重启保留；`maxtypenum=29`（`lsvfs 0.006 s`）；`unixnu.toml` `405/1023 B` 门禁全绿 | [usb-camera-storage-nvram-icloud.md](usb-camera-storage-nvram-icloud.md) |
| **Hexagon CDSP NPU（全栈）** | 统一 `26C60` KC、**登录后 VPU 静默门禁自启（`boot.sh`）**、`irq=1/coherent=1`、SMMU `0x68`、`apps_mem` ABI v2、ABI `0x00010019` 4 MiB VTCM 跨页、W8A8 / Method 8、`x1e-npud` + `x1e-aned` 实况文本 + Metal 24 层分流 | `GEMM_FP16 1024³` **`2.057 TFLOPS`**、8 层 VTCM **`2.221 TFLOPS`**、W8A8 **`142.7 GOPS`**、实况文本 6/6、Metal 1.69–1.72×；**跨 8m21s `pd_mode=4` 整簇断电完全存活** | [cdsp-npu-bringup-and-apps-mem.md](cdsp-npu-bringup-and-apps-mem.md) |

---

## 一键日用全子系统快速回归命令（macOS）
```bash
# 深睡 / 温控 / CPU / GPU / 音频 / 电池 / NVRAM / Wi-Fi / NPU 一眼检查
sysctl machdep.x1e_sleep debug.x1e_tsens debug.x1e_ec_fan debug.x1e_cpufreq_gov \
       debug.x1e_gpu_preempt debug.x1e_gpu_slumber_stats debug.x1e_audio_status \
       debug.x1e_wifi_sleep_stats debug.x1e_nvram_status debug.x1e_ean_status debug.x1e_batt_limit
sysctl -b debug.x1e_wifi_stats | tr -d '\0' | grep -E "station:|link:"
x1e-ane-stat | head -n 6
system_profiler SPPowerDataType | grep -E "Cycle Count|Condition|Maximum Capacity"
lsvfs | grep -E "nullfs|mockfs"
```
