# 已毕业子系统总览（`dev` 日用稳态基线）

> **更新日期**：2026-12-20 · 机型：Lenovo Yoga Slim 7x 83ED · 系统：macOS 27.3（`26C60`）

本页汇总所有已通过实机验收、进入日常稳态的子系统；详细提交记录、实测证据与回归命令请按子系统点阅对应文档。

| 子系统 | 已毕业核心能力 | 关键实测结论 | 详细文档 |
| :--- | :--- | :--- | :--- |
| **显示 / GPU / Metal / UI** | 90 Hz OLED、GPU DCVS 轻载降频 & Slumber、抢占恢复防 `StaleGeneration`、`X1EHud` 切档、相册 XR10 & Live Photo 255 字符根治、26C60 灵动岛空闲隐藏 | `preempt=1` 零闪烁、`slumber fail=0`、`WindowServer` 稳定；`surface_order` & `submission_wait` 3/3 PASS；灵动岛空闲黑胶囊已目视确认消失 | [display-gpu-metal.md](display-gpu-metal.md) |
| **CPU / 温控 / 电源 / 传感器** | CPU `schedutil (gov=4)`、EC 风扇 I2C5 总线自愈、自动亮度/原彩（`tcs3408`）、GPIO 71 合盖息屏防误触、电池健康/充电上限控制、`AppleSMC type-0/1` | 空载降温 ~9°C / 降 ~1000 RPM；EC 稳定 2785–4211 RPM；自动亮度开机自启；`Condition: Normal / 94%`；`thermalmonitord` `type=0` 刷屏已消 | [cpu-thermal-ec-power.md](cpu-thermal-ec-power.md) |
| **Wi-Fi / 蓝牙 / AWDL / AirDrop** | Wi-Fi 开机自动连、802.1X 企业网、5 GHz 定向快连、醒后 Wi-Fi 保活与 `ath12k` 非阻塞通道表、AWDL `dp_mode=0`、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0` | 802.1X EAP-PEAP/4-way 跑通；开机定向连网 `0.354 s`；蓝牙零手动 `sysctl` 稳态零重启；AirDrop「所有人」双向可用 | [wifi-bt-airdrop.md](wifi-bt-airdrop.md) |
| **USB / 摄像头 / 存储 / NVRAM / iCloud** | USB 扩展坞 & 全 Hub 下游口唤醒（`RTL8153` 千兆网卡 + 鼠标）、上游独立 `X1ECamera` + `'usb '` CMIO、双 Bank NVMe NVRAM 跨重启持久化、iCloud (`FairPlayIOKit` + `X1EEAN` + `X1ESoftwareAES`)、`nullfs`、`test_x1e_s2idle.sh` macOS 兼容 | `RTL8153` 5 Gbps / 1.00 Gbps 0 丢包；摄像头 1080p 实拍零崩溃；NVRAM 跨重启及强断电保留；iCloud/照片跨重启正常；`lsvfs` 含 `nullfs` | [usb-camera-storage-nvram-icloud.md](usb-camera-storage-nvram-icloud.md) |
| **Hexagon CDSP NPU（全栈）** | 统一 `26C60` KC、冷启自动拉起（`irq=1/coherent=1`）、`apps_mem` ABI v2、ABI `0x00010019` 4 MiB VTCM 跨页修复、W8A8 / Method 8 保护、`x1e-npud` + `x1e-aned` 实况文本 + Metal 24 层分流 | `GEMM_FP16 1024³` **`2.057 TFLOPS`**、8 层 VTCM **`2.221 TFLOPS`**、W8A8 **`142.7 GOPS`**、`STRESS_HMX_500x` `fail=0`、`SIGKILL` & 15 s 空闲通过、实况文本 6/6 与 Metal 1.69–1.72× 全通 | [cdsp-npu-bringup-and-apps-mem.md](cdsp-npu-bringup-and-apps-mem.md) |

---

## 一键日用全子系统快速回归命令（macOS）
```bash
# 温控 / CPU / GPU / 电池 / 音频 / NVRAM / USB / Wi-Fi / 灵动岛一眼检查
sysctl debug.x1e_tsens debug.x1e_ec_fan debug.x1e_cpufreq_gov debug.x1e_cpufreq_clusters \
       debug.x1e_gpu_preempt debug.x1e_gpu_slumber_stats debug.x1e_als_status \
       debug.x1e_nvram_status debug.x1e_ean_status debug.x1e_batt_limit
sysctl -b debug.x1e_wifi_stats | tr -d '\0'
system_profiler SPPowerDataType | grep -E "Cycle Count|Condition|Maximum Capacity"
lsvfs | grep -E "nullfs|volfs"
pgrep -al MenuBarAgent
```
