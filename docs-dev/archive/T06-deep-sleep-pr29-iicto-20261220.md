---
id: T06
title: 上游 PR #29（iicto 原生深度睡眠 PSCI_SYSTEM_SUSPEND + RPMh DRV2 + PDC）移植评估与实测
status: in_progress
priority: P1
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - patches/xnu-x1e/0045-x1e-deep-sleep-psci-rpmh-pdc.patch
  - patches/drivers/ArmCpu-x1e-deep-sleep.patch
  - patches/drivers/Ath12kWifi-x1e-m3-sleep.patch
  - tools/stage1-kc/native-display/X1EBoardPower.h
  - tools/stage1-kc/native-display/X1EEdpLink.h
  - tools/stage1-kc/native-display/X1EPowerContract.h
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage1-kc/native-display/X1EYogaEC.h
  - tools/stage1-kc/native-gpu/X1EAdreno*
  - tools/stage1-kc/native-wifi/X1EWifi.cpp
  - tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp
  - tools/stage1-kc/native-usb/X1EUsbXhci.cpp
  - tools/stage1-kc/native-bt/X1EBluetooth.cpp
  - tools/stage1-kc/native-audio/X1EAudioEngine.h
  - tools/stage1-kc/native-input/SnapI2CHID*
updated: 2026-12-20
---

# T06：上游 PR #29（`iicto` 原生深度睡眠）移植评估与实测

> **上游来源（SSH 已拉取核对）**：`sqlsec/Snapdragon-Hackintosh` `refs/pull/29/head`（提交 `5828986`，作者 `iicto`，`2026-12-20`，基于 `upstream/main` `f3b09b6`，30 个文件 `+12,028 / -116` 行）。  
> **关系说明**：原长线任务 [B01](../backlog/01-s2idle-stage2-4-sleep.md)（早期 S2Idle 阶段 2 卡死于 `WillSleep`）可直接转向以 PR #29 为新架构基线评估移植。

---

## 1. 上游 PR #29 核心架构与实测数据（上游文档）

- **架构要点（上游 `docs/zh-CN/sleep.md`）**：
  1. **全驱动 `IOPower` 生命周期**：Wi-Fi（AWDL 静默 + WMI WoW + MHI M3，绝不拉低 `PERST#`）、GPU（GMU Slumber + GX/CX GDSC 关断）、显示（DPU 停扫描 + eDP DPCD D3/D0 重训）、NVMe（Flush + PS3/PS4 + ASPM L1）、USB（3 控制器停线程 + DWC3 门控）、BT / Audio / I2C-HID / ALS 全接入；
  2. **板级外设电源门控**：`X1EBoardPower.h` 管理 GCC Tier1/2/3 共 18 组 GDSC + PCIe ASPM L1/L1SS；
  3. **原生零跳板深度断电（`pd_mode=4`）**：11 个次核走 XNU 原生 `processor_sleep → PSCI_CPU_OFF`，主核武装 Lid PDC 138（`INTID 756`）+ 30 s 常电 QTMR 喂狗切片（`0x17801000`, `INTID 38`），编程 APPS RSC DRV2（`0x17520000`）`SLEEP/WAKE TCS`（`rpmh_mask=0x42`，11 条 BCM，不触碰 `MMCX` 与 `XO`），随后进入 `PSCI_SYSTEM_SUSPEND` 实现 APSS 整簇断电；
  4. **跨深睡 19.2 MHz → 24 MHz 时钟补偿**：`x1e_cntvct_delta_to_ns()` 消除长睡后时钟偏慢 20%。
- **同机型实测成绩（上游文档，Yoga Slim 7x Gen 9 / X1E-78-100 / 26C60，BIOS `Flip to Boot = Disabled`）**：
  - 离电合盖功耗：**毛 `0.81 W` / 纯深睡 `~0.53–0.62 W`**（对照原厂 Ubuntu 6.17 `deep` 为 `~3.05 W`）；
  - APSS 硬件断电占比：**`99.89%`**；
  - 整晚 **9h06m（1,092 切片）0 误醒 0 报错**，开盖 **`WakeTime = 0.225 s`**；
  - 支持免重启在线热降级（`sysctl -w debug.x1e_sleep_rpmh_mask=0` / `debug.x1e_sleep_pd_mode=0`）与启动参数开关（`x1e-sleep=1` / `x1e-sleep=0`）。

---

## 2. 合入 `dev` 前必须核对的冲突与红线清单

PR #29 基于上游 `f3b09b6`，与本机 `dev` 存在以下高冲突区，**严禁直接整文件覆盖**（建议先在 Linux 独立分支/worktree 合并验证，完整备份 `/boot/EFI/UniXNU` 后再上机）：

1. **XNU 补丁序列冲突（已精确比对）**：
   - PR #29 的 `0045-x1e-deep-sleep-psci-rpmh-pdc.patch`（7,134 行）建立在**上游版** `0038-x1e-s2idle-system-sleep.patch` + `0044-x1e-mockfs-small-typenum.patch` 之上；
   - 本地 `dev` 的 `0038` 含早期 S2Idle `stage/flags` 调试改动（与上游不同）；合入 PR #29 时须**先将 `0038` 恢复为上游 `f3b09b6` 版本**，并将 PR #29 补丁顺延编号为 **`0046-x1e-deep-sleep-psci-rpmh-pdc.patch`**（排在 `0043 nullfs`、`0044 dev-no-assertions`、`0045 mockfs` 之后），完整重编 XNU 内核。
2. **精确 17 个双端重叠文件清单（`upstream/main..dev` ∩ `f3b09b6..5828986`，须逐文件人工/三方合并，严禁覆盖）**：
   - 配置与补丁表：`config/unixnu.toml`、`patches/xnu-x1e/series`
   - GPU（**保 `9a8a522` 开机 `hasUserActivity` 门控 / `ensureGxMmioReady()` / 严禁 GX 带电复位 CM3 + `preempt=1`/`xring_sync=1`**）：`X1EAdrenoCp.cpp`、`X1EAdrenoGmu.cpp`、`X1EAdrenoGmu.h`、`X1EAdrenoService.cpp`
   - Wi-Fi（**保开机 `ENETDOWN` 修复 / 定向快连 / 802.1X / `awdl_dp_mode=0`**，并核查新增 `patches/drivers/Ath12kWifi-x1e-m3-sleep.patch` 与本地 `Ath12kWifi-*.patch` 的字母序打补丁兼容性）：`X1EWifi.cpp`
   - NVMe（**死守 480 KiB klog + 双 Bank NVRAM `+960..+1023`，严禁退回 512 KiB**）：`X1ENVMeBlock.cpp`
   - 显示 / EC / 电池 / 共享：`X1EFastRpcStd.h`、`X1EGopDisplay.cpp`、`X1EPlatformShared.h`、`X1EYogaEC.h`（保 EC 风扇 I2C5 自愈、GPIO 71 合盖、电池上限）
   - 其余外设：`X1EAudioEngine.h`、`X1EBluetooth.cpp`（保 BT 5.0 扩展广播）、`SnapI2CHID.cpp`、`SnapI2CHID/bus.cpp`、`X1EUsbXhci.cpp`（保 Hub 唤醒）
3. **CDSP NPU 睡醒联动核查**：
   - 保留 `dev` 的 CDSP `apps_mem` ABI v2 + IPCC IRQ + `coherent=1`；PR #29 未改 `native-cdsp/`，上机实测须重点验证“合盖深睡 → 开盖唤醒 → `x1e-ane-stat` / `x1e_npu_bench --w8a8-small`”是否仍正常（不丢 GLINK/User PD）。
4. **BIOS 与启动参数检查**：
   - 上游注明测试时 BIOS 设为 `Flip to Boot = Disabled`（中文 BIOS 译作「开盖开机」/「翻盖开机」；**2026-12-20 已实机确认为 `Disabled` / `false`**）；
   - `config/unixnu.toml` 新增 `x1e-sleep=1 x1e-gpu-slumber=1` 后须确保总长度仍远低于 **1023 字节**上限（当前 ~340 B，裕量充足）。

---

## 3. Linux 侧分阶段试合与安全验证步骤

### 3.1 离线移植、构建与回归验收记录（2026-12-20 实测，分支 `exp/deep-sleep-pr29`）
- **基线与补丁落地**：基于已完成 `T05` 的 `dev`（`7f74570`）创建分支 `exp/deep-sleep-pr29`，将 `0038-x1e-s2idle-system-sleep.patch` 恢复至上游 `f3b09b6` 基线，顺延新增 `0046-x1e-deep-sleep-psci-rpmh-pdc.patch`（46 个 XNU 补丁 + 5 个平台驱动补丁全量零错应用）。
- **逐文件冲突解决与关键适配**：
  1. 完整保留 `dev` 稳态修复：`9a8a522` GPU Slumber 门控/防带电复位 CM3、`480 KiB` iSC klog + 双 Bank NVRAM (`+960..+1023`) + `X1EEAN` (`+1024..+2047`)、Wi-Fi 防 `ENETDOWN`/802.1X/快连、`X1EYogaEC` 自愈（兼收 PR #29 6 路热敏电阻 + Smart Fan Mode 读写）、`X1EFastRpcStd` 双路径 + 无效配置兜底（兼收 `<= 4 MiB` 内存预读关闭 vnode）、`SnapI2CHID` `ReportQueue` + 醒后首拍 `resumeSlot` 解除 TLMM 挂起、`X1EPlatformShared` `lidClosed` 尾字段与 `kIOPMSetValue` 开盖同步；
  2. 将 `X1EBluetooth`、`X1ENVMeBlock`、`X1EWifi` 原早期 S2Idle `sleepNotifier` 统一迁移至 PR #29 `IOPower` 树 `setPowerState`，清理不再存在的旧 `0038` 符号（`x1e_sleep_get_stage`、`x1e_sleep_checkpoint`、`x1e_sleep_flush_fn`）；
  3. **Ath12k M3 补丁精炼**：PR #29 原始 `Ath12kWifi-x1e-m3-sleep.patch` 混含未叠加 `overlay` 的旧 diff；已精炼为针对 `overlay + 802.1X + fast-join` 的 179 行纯增量补丁并接入 `tools/stage5-wifi/build-ath12k-objs.py`（128/128 单元零错编译）；
  4. **KC `__DATA` 空间优化**：将 `X1EAdrenoCp.cpp` 中 `GpuPtArena<8192>::pagePhys`（64 KiB 静态 BSS）与 `hashIdx` 一并改为 `init()` 堆分配，并在 `tools/stage1-kc/kc_build_x1e.py` 将原生 kext 空洞分配升级为 Best-Fit，彻底解除 `26C60` KC `__DATA` 碎片拥堵。
- **全量构建与离线校验（2026-12-20 实测 PASS）**：
  - `X1E_KC_PROFILE=26C60 X1E_MACOS_BUILD=custom bash tools/stage1-kc/build-kc-x1e.sh`：
    - `kc-x1e.macho`：`85.22 MiB`（`108` fileset entries，`438,404` chained pointers，`444` 非重叠段，`94` Apple kext UUID 匹配，全部 13 个原生 kext `0 problem slots`），SHA-256 `fe9d493c4bb1190c56960fba56cf40657b9c01caecf9bcf48cea83ad62c21508`；
    - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `8257dca4fd59a5529b4dc080cbaff5337d9f6b5349116d3409d5bf04d72942da`；
    - `kc-x1e.macho.gpuaddon`：`9,990,144 B`，SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `kc-x1e.macho.trustcache`：`451,556 B`（4 v2 modules，`18,807` CDHashes），SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
  - `verify_26c60.py`、`verify_stage1.py`、`check-bootargs-len.py`（`1 entries, 340/1023 B`）全通过；已核对 `kc-x1e.macho` 含 `0045` (`vfs_conf.o`)、`0046` (`x1e_sleep_pd_mode`/`x1e_sleep_rpmh_mask`/`x1e_sleep_pdc_mode`/`x1e_pdc_arm_single_pin`) 与 `MHI M3 entered`；
  - 宿主机 ASan/UBSan 回归全绿：`test_sleep_board_power`、`test_yoga_ec`、`test_clamshell_policy`、`test_cpufreq_policy`、`test_display_pacing`、`test_apple_smc`、`test_fastrpc_sensors`、`test_adreno_abi`、`test_gpu_dcvs`、`test_gpu_slumber`、`test_scanout_fences`、`test_nvram_chrp`、`test_ean_store`、`test_hid_lock_order`（含 TSan）、`test_tlmm_hid_irq`、`test_trackpad`、`test_bt_h4_coex`（409 项）、`tools/cdsp-npu/tests/run-host.sh`（41 项）、`tools/macos`（11 项）、`test_check_bootargs_len.py`。

### 3.2 ESP 部署记录与两步上机验收清单（安全渐进）
1. **备份并部署 ESP（2026-12-20 14:37 实测已完成）**：
   - `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 执行通过（自动触发 PR #26 门禁：`OK: unixnu.toml: 1 entries checked, max 340/1023 bytes`）；
   - 原 ESP 完整备份至 `build/esp-backup/UniXNU-20261220-143704`；
   - `/boot/EFI/UniXNU/` 全部载荷与 `unixnu.toml`（`83b2d855...`）SHA-256 逐字节一致；`BootNext=0003` 已武装，`BootOrder`（`0003,0000,0001`）未改动。
2. **第一步（默认 `x1e-sleep=0` 零回归验收，2026-12-20 实测 PASS）**：
   - **冷启与内核身份**：冷启直达桌面（零卡 `X1EBacklight`），`kern.bootargs` 340 B 未含 `x1e-sleep=1`；`vfs.generic.maxtypenum=29`、`lsvfs` 耗时 `0.006 s`；
   - **`0046` 深睡底座与板级硬件探测就绪（实测）**：
     - `machdep.x1e_sleep`：`enable=0 psci=1/0x10001 feat=0x3 st=0x200c354 pd=4/0/0/0/0(0) err=0(0) rpmh=0x42/flushed(0/0) pdc=3/0x30000(0:0) lid=1 kbd=1 tpad=1`（PSCI 1.1 `SYSTEM_SUSPEND`、RPMh DRV2 `0x42` TCS 与 PDC mode 3 全部硬件探通且 `err=0`）；
     - `debug.x1e_sleep_quiesce`：`sleeping=0 mask=0x00 (disp=0 gpu=0 wifi=0 bt=0 usb=0 nvme=0 audio=0 hid=0)`；
     - 各外设睡眠模式均已就绪待命：`board_gdsc_mode=3`、`dpu_sleep_mode=1`、`edp_d3_mode=2`（`live ok=1 bw=0x14/5400M x4`）、`wifi_sleep_mode=2`（`ready=1`、`wifi_aspm_sleep=2`）、`nvme_sleep_mode=2`（`npss=4 sleep_ps=4`、`nvme_aspm_sleep=2`）、`usb_sleep_mode=2`、`bt_sleep_mode=1`（`irq_att=1`）、`audio_sleep_mode=1`；
   - **全栈零回归复核（实测）**：
     - 显示 / UI：90 Hz（`2944x1840` / `1472x920 @ 90.00Hz`），`NSScreen.main` 实测顶部菜单栏 `35.0 pt`（`335271f` 紧凑菜单栏生效），原版 `MenuBarAgent` 运行正常；
     - GPU / Slumber：`preempt=1`、`xring_sync=1`、`slumber=1`；冷启门控有效（`entries=0` 零卡 `X1EBacklight`）；16:01 实测 `pmset displaysleepnow`（~16 s）画面秒亮无死锁、**DPU 暂停/恢复与 eDP D3/D0 重训 100% 通过**（`pause_ok=1 resume_ok=1`、`d3=1 ok=1 fail=0`），但 `debug.x1e_gpu_slumber_stats` 出现 `entries=7 wakes=7 warm=5 cold=2 fail=6(pd=0,pu=4,ring=2,err=5)` 退化（靠 `9a8a522` 冷重载兜底恢复，详见 `§3.5`）；
     - Wi-Fi / 蓝牙：5 GHz 自动连网（`5745 MHz`、`RSSI -42`、`866.7 Mbps`、`err=0`、`awdl_dp_mode=0`）；蓝牙 `BCM_4355` 正常开启（`v252 c0`）；
     - 存储 / NVRAM / iCloud：`debug.x1e_nvram_status` `ready=1 banks=2 bank=1 errs=0 lastGen=84`（`nvram -p` 跨重启保留 `x1e-persist-test`），`debug.x1e_ean_status` `rw=1 loaded=2 slot=1 entries=2 fails=0`（480 KiB klog + 双 Bank NVRAM 零退化）；
     - 温控 / 电源 / 6 路 SMMU / CDSP NPU：`cpufreq_gov=4`、EC 风扇与温度正常（`3802–4186 RPM / 45–55 °C`、`tsens valid=1`）、电池 `Condition: Normal / 94%`、`batt_limit=10095`，`X1EBattery` 新增遥测核实正常（`Temperature=3033` 即 `30.33 °C`、`Voltage=7886 mV`、`6621/7874 mAh`、`BatteryHealth=3`、`UpdateTime`/`DeviceName` 齐备）；Camera 实测开流 103 帧零丢帧且 SMMU `cb66` 正常 `tlb synced`；FastRPC/CDSP/VPU33/USB 控制器均无错（手边暂缺 USB 外设，热插拔待补测；扬声器 4× WSA8845 无声见 `§3.4`）；`x1e-npud` + `x1e-aned` 自启在线（`calls=69 err=0`），`x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`；`machdep.x1e_cpuidle_level=0` 下亮屏持续运行暂未复现 `§3.3` 硬卡死；
     - macOS 侧 UBSan 宿主单测全绿：`test_sleep_board_power`、`test_hid_lock_order`、`test_trackpad`、`test_tlmm_hid_irq`、`test_gpu_slumber`、`test_yoga_ec`、`test_nvram_chrp`，以及 `test_check_bootargs_len.py`、`tools/macos`（修复 macOS `/var -> /private/var` 后 11/11）、`rounded-corners`（`test_geometry.swift` 15/15 + `build.sh` 签名通过）。
3. **第二步（BIOS `Flip to Boot = Disabled` 已确认，可免改 ESP 先热测深睡，通过后再固化至 `/boot`）**：
   - **前置确认（2026-12-20 实测）**：BIOS `Flip to Boot`（「开盖开机」）已确认为 `Disabled`（`false`）；当前 `fe9d493c` KC 启动后 `debug.x1e_gpu_slumber=1`、`machdep.x1e_sleep` 硬件探通完毕且 `debug.x1e_sleep_enable` 为 `CTLFLAG_RW | CTLFLAG_ANYBODY`。
   - **免改 ESP / 免重启安全热测流程**（优势：不改 `/boot`，若卡死强重启自动回到安全的 `x1e-sleep=0`）：
     1. 热开启深睡并记录睡前基线（建议拔电，可附加 `sysctl -w debug.x1e_sleep_max=180` 做 3 分钟兜底自动唤醒）：
        ```bash
        sysctl -w debug.x1e_sleep_enable=1
        sysctl machdep.x1e_sleep debug.x1e_batt debug.x1e_gpu_slumber_stats
        ```
     2. 合盖深睡 2–3 分钟后开盖唤醒；
     3. 醒后立刻复核全驱动睡眠统计、电池压降与 CDSP NPU：
        ```bash
        sysctl machdep.x1e_sleep debug.x1e_sleep_quiesce debug.x1e_batt \
               debug.x1e_board_gdsc_stats debug.x1e_dpu_sleep_stats debug.x1e_edp_d3_stats \
               debug.x1e_gpu_slumber_stats debug.x1e_wifi_sleep_stats debug.x1e_nvme_sleep_stats \
               debug.x1e_usb_sleep_stats debug.x1e_bt_sleep_stats debug.x1e_audio_sleep_stats
        x1e-ane-stat && x1e_npu_bench --w8a8-small
        ```
   - **Linux 侧固化说明**：待上述热测短睡唤醒（及结合下方 `3.3` 亮屏稳定性观察）全部稳定后，再在 Linux 侧往 `config/unixnu.toml` 追加 `x1e-sleep=1 x1e-gpu-slumber=1` 并重跑 `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60`（注意如排查 `3.3` 需屏蔽亮屏 CPUIdle，可同步评估追加 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`）。
   - **红线回退**：若发生黑屏/卡死，强关机后**下一次开机务必直接选 Omarchy Linux（不要先进 macOS 覆盖 iSC 日志环）**拉取 `/dev/nvme0n1p8` iSC 日志，并可从 `build/esp-backup/UniXNU-20261220-143704` 一键回滚 ESP。

### 3.3 第一步首测期间硬卡死排查记录（2026-12-20 15:07，实测 + 代码审计）
- **实测时间线（默认 `x1e-sleep=0`，未触发任何睡眠）**：
  - `14:56:35`：`exp/deep-sleep-pr29`（KC `fe9d493c`）首次冷启进 macOS；`pmset -g log` 证实整次启动周期 `Sleep/Wakes since boot: 0`（无合盖、无睡眠，未执行 `PSCI_SYSTEM_SUSPEND` / `MHI M3` / `eDP D3` / `GDSC` 关断）。
  - `15:02:15`：`BambuStudio` (PID 1571) 发生独立用户态 `SIGABRT`（`wxWindowBase::DestroyChildren` 释放非法指针），随后重开（PID 1699）。
  - `15:06:44.420`：`/var/log/wifi.log` 记录 `airportd` 最后一次 30 s 心跳。
  - `15:07:03.643`：启动 `Antigravity` (PID 1908)，与 `BambuStudio` (1699)、`Dia` (1273) 并发运行；`15:07:06.459` `WindowServer` 仍有正常 `nmv2-pass-emit submits=28928`；`15:07:07.911` `/var/log/com.apple.xpc.launchd/launchd.log.1` 最后落盘（预约 `15:07:17` 重启 `prngseedd` 未发生）。
  - `15:07:14.790`：`~/Library/Logs/Antigravity/main.log` 写入 `[AutoUpdater] Up to date`，证实此时 CPU/Wi-Fi/NVMe 仍存活。
  - `15:07:22` / `15:07:24`：`/var/db/diagnostics/Persist/000000000000017e.tracev3` 与 `Special/000000000000011c.tracev3` 最后修改时间；**此后全机彻底僵死**，无 `panic-*.ips`、无 `shutdown_stall`。
  - `15:08:50`：强关机并直接重进 macOS（`disk0s8 reloading after unclean unmount`）。
- **取证受限说明（实测）**：
  - 无 `panic-*.ips`；Unified Log 中 `PID 0` 内核日志自 `14:57:33` 后未触发落盘 chunk 刷新；因强关机后直接重进 macOS，iSC 尾部 480 KiB 日志环（`X1ELOG01`）已被新开机覆盖，**缺乏直接内核现场栈**。
- **代码差异审计与嫌疑排序（实测状态 + 推断）**：
  1. **首要嫌疑（`推断`）— `0046` 在 `x1e-sleep=0` 下默认开启运行态 CPUIdle + PSCI OSI 模式**：
     - `实测`：即便未配 `x1e-sleep=1`，`0046` 仍在 `EARLY_BOOT` 强制切入 PSCI `OSI` 模式（`osi=1`）并默认启用 `machdep.x1e_cpuidle_level=1`（核心级 `PSCI_CPU_SUSPEND 0x00000004`）；本次开机 ~9 分钟内 `core_ok=7,581,383`（约 **1.3–1.4 万次/秒** `smc #0` 陷入 Gunyah EL2 / QTEE EL3），是相对旧稳态 `fa66157`（纯 `WFI`）在亮屏态变动最大、执行频次最高的内核路径。
     - 隔离建议：可先在线降级 `sudo sysctl -w machdep.x1e_cpuidle_level=0` 观察；彻底屏蔽（含禁止早启切 `OSI`）须在启动参数加 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`。
  2. **次要嫌疑（`推断`）— 并发重 GPU 负载与 Slumber / `GpuPtArena`**：
     - 僵死发生在 `BambuStudio` + `Dia` + 刚启动 `Antigravity` (Electron/Chromium GPU) 并发约 20 s 内；审计 `c534c38` 的 `GpuPtArena<8192>::pagePhys` 堆分配未见越界或 `sizeof` 缺陷，当前 `debug.x1e_gpu_slumber_stats` 为 `mode=1, fail=0`，但无 klog 无法完全排除瞬时 GPU 挂死。
  3. **低嫌疑 / 已排除项（实测 + 审计）**：
     - `SnapI2CHID` `ReportQueue` 重构与 6 路 SMMU `0x68` (`TLBIALLNSNH`) 经审计逻辑正确，当前触控板运行 `44,565` 步进 `0` 异常；
     - 排除过热（当前 `debug.x1e_ec_temp=43°C`、`debug.x1e_ec_fan=3374 RPM`）与 OOM（32 GB 内存充足、`swap=0`，`15:10:51` 的 `JetsamEvent` 发生在重启之后）。
- **下次如复现的强取证动作**：
  - 强关机后**先选 Omarchy Linux 启动**，立刻执行 `sudo bash ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh build/xnu-crash-$(date +%Y%m%d-%H%M%S).log` 拉取 iSC 环最后内核日志再定因。

### 3.4 扬声器无声音输出排查记录（2026-12-20 15:12–15:38，实测 + 代码审计）
- **故障现象与回环复现（`实测`）**：
  - 当前运行 `fe9d493c` KC（`exp/deep-sleep-pr29` `da944a7`，`x1e-sleep=0`，电池供电 `79% / 7792 mV`），默认输出/输入设备均为 `Yoga Slim 7x Audio`（48 kHz、未静音、音量 48%–79%），播放音频时物理扬声器完全无声。
  - `python3 tools/perf-suite/audio_route_check.py` **FAIL（`RC=1`）**：3 轮 997/1399/997 Hz 探针均出现 `writes=50..54`、`reads=51..54`、`nonzero_periods=39..45`，但 DMIC 回采信噪比仅 `ratio=0.6 / 1.11 / 1.04`（`detected=false`）。
  - 在线关闭运行态 CPUIdle（`sysctl -w machdep.x1e_cpuidle_level=0` 后复测 `audio_route_check.py`）仍 **FAIL**（`ratio=0.86 / 1.1 / 0.67`）；随后在 `cpuidle_level=0` 下执行内核直发 750 Hz 音调（`sudo sysctl -w debug.x1e_audio_ctrl=1`，完全绕过 CoreAudio 与 `X1EAudio.driver` HAL）同样**物理无声**（`wr=11555/11487`、`pcmNZ=9106`、`bsw=34/34`、`periodErr=0`、`diag` 保持锁存 `5020000/5020000/5020000/5020000`），**100% 排除 CoreAudio / HAL 故障**。
- **逐级链路排障与核心硬件异常（`实测`）**：
  - **功放上游链路全部正常**：播放 1 s 1 kHz 满幅正弦波（`afplay`）时抓取 `debug.x1e_audio_status`，确认 CoreAudio → `X1EAudio.driver`（`hal=1`）→ `outRing` → `submitPlayPeriod()` → `gEng.dmaVa`（`pcmNZ` 实增 `+101`）→ GLINK `x1e_ar_write` → ADSP `WRITE_DONE`（`wr` 递增、`periodErr=0`）全通；`prm=0x1fff(st=0x0)`、`rail=0x7`（`machdep.x1e_rpmh_tcs` 见 `t2c0:?(0x40504)=0x1`）、`swr0/2` 各枚举 2 颗 WSA8845（`rdTimeouts=0/0`、`bsw=26/26`）、同 SMMU CB 70 上的 DMIC 采集正常（`mic(ok=1, rd=10004/9952, pk=9020, mn=100)`）；睡眠路径均未触发（`sleep_ok=0`、`rails_off=0`）。
  - **4 颗 WSA8845 功放全部锁存硬件故障码（关键异常）**：
    - 本次开机 `15:09:28` 自检（`/var/log/x1e-audio-init.log` 第 54 行，500 ms 静音）：`amp=80000108/80000208/80000108/80000208`，**`diag=5000000/5000000/5000000/5000000`**（`err0(0x3438)=0x00`）。
    - 开机后每次播放（`spkHw=1`，`enableSpeakersHardware()` 写 `PA_FSM_EN=1` 后 5 ms 采样）：
      - `amp=8020010f/8020020f/8020010f/8020020f`（`DP1_EN=1`、`PA_FSM_EN(0x3430)=1`、`PDM_WD_CTL(0x348B)=1`、**`PA_FSM_STA(0x3435)=0x20`**）；
      - **`diag=5020000/5020000/5020000/5020000`**（`otp=5` WSA8845、**`err0(0x3438)=0x02`**、`err1(0x3439)=0x00`、**`paStatus0(0x3076)=0x00`** — PA 输出级未拉起）。
    - 历史日志核对：`/var/log/x1e-audio-init.log` 全部 54 次开机中，旧 KC 阶段已有 6 次（第 13、14、18、21［仅第 3 颗 `5020000`］、29、30 行）在开机自检即出现 `err0=0x02`，证明 `0x3438 bit 1` 为明确功放故障标志而非正常状态位。
- **代码差异审计与嫌疑排序（`实测` + `推断`）**：
  - `实测`：自 `T03` 闭环（`c67cd04`）至当前 `fe9d493c` KC 仅含 `be43233`（T05）与 `c534c38`（T06）；`tools/stage1-kc/native-audio/` 仅两处运行期路径变更（`X1EAudioEngine.h:850` SMMU `0x78 -> 0x68` 与 `setWsaRailsPower()` 加 `X1ERpmhLockGuard`），`X1EAudio.driver`（12-14）与 `qcadsp8380.mbn`（12-14）均未变；其他 5 路 SMMU 驱动无 SID 冲突。
  - **嫌疑 1（首要，`推断`）— WSA8845 `PA_FSM_ERR0 (0x3438)=0x02` 锁存且驱动无自愈复位**：`enableSpeakersHardware()` 仅写 `PA_FSM_EN=1`/`PDM_WD_CTL=1`，不清除 `0x3438` 也不拉低/恢复 LPI GPIO 12/13（`sd-n`）或重跑 `initWsa884xChip()`；一旦首次播放因 `0046` 默认开启运行态 CPUIdle（~1.3–1.4 万次/秒 `PSCI_CPU_SUSPEND`）导致 SoundWire/PDM 时序抖动或电池瞬态保护触发 `err0=0x02`，即使随后在线降级 `machdep.x1e_cpuidle_level=0` 也无法解除已锁存的硬件故障态。
  - **嫌疑 2（次要，`推断`）— `be43233`（6 路 SMMU `0x68`）或 `0046` 早启 PSCI `OSI` 在 `VPU33`/`CDSP` 初始化后的隐性影响**：需通过下方 A/B 隔离确认。
- **重启复测结果（2026-12-20 16:07–16:09，Boot #55，`实测`）**：
  - 本次离电冷启（电池 `44% / 7425 mV`、`ExternalConnected=No`），**在用户未播放任何音频前**，`/var/log/x1e-audio-init.log` 第 55 行开机自检（`wr=57/53`、`pcmNZ=0`、`bsw=2/2`）即直接报出 **`diag=5020000/5020000/5020000/5020000`**；手动设 `machdep.x1e_cpuidle_level=0` 后（此前开机阶段 `core_ok` 已执行 `1,695,955` 次 `PSCI_CPU_SUSPEND`），`audio_route_check.py` 仍 **FAIL**（`ratio=0.84 / 0.99 / 1.12`、`amp=8020010f`、`diag=5020000`）。
  - 结合社区 Yoga Slim 7x (83ED) Linux 同款故障特征（完全一致的 `PA_FSM_EN=0x01 / PA_FSM_STA0=0x20 / PA_FSM_ERR_COND0=0x02`）以及本机电压/电量序列（Boot #53 94% `5000000` → Boot #54 87% 开机 `5000000`、降至 79%/7792 mV 后 `5020000` → Boot #55 44%/7425 mV 开机直接 `5020000`，且旧 KC 历史上亦出现过 6 次开机 `5020000`），新增关键假设（`推断`）：**可能与离电低电压下 WSA8845 `VPHX / VBAT / BOP` 保护触发直接相关，或与开机阶段尚未关闭的 `0046` `cpuidle_level=1` 相关**。
- **下一步最小隔离验证（待执行）**：
  1. **优先做零编译 10 秒电源验证**：插上 USB-C 充电器（抬高 2S 电池/VPHX 电压）试播；若仍锁存则**插着电重启一次**，观察 `/var/log/x1e-audio-init.log` 与 `audio_route_check.py` 是否立即回到 `diag=5000000` 并恢复声音（直接区分是离电低电压 BOP 保护还是内核回归）。
  2. **若插电重启仍 `diag=5020000` 无声**：再切 Linux，在 `config/unixnu.toml` 追加 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`（彻底屏蔽开机阶段 CPUIdle）验证，或回滚 `build/esp-backup/UniXNU-20261220-143704` 做旧 KC vs `fe9d493c` A/B 对照，并在 `X1EAudioEngine.h` 补充 `PA_FSM_ERR_COND0 (0x3438)` 故障复位与 `BOP2_PROG (0x3004)` 核查。

### 3.5 `pmset displaysleepnow`（DPU/eDP D3 + GPU Slumber）实测记录（2026-12-20 16:01，实测 + 代码定位）
- **实测数据（`16:01:37.965` 息屏 → `16:01:54.207` 亮屏，约 16.2 s，亮屏正常无卡死）**：
  - **DPU 暂停/恢复与 eDP D3/D0 重训（✅ 全绿）**：
    - `debug.x1e_dpu_sleep_stats`：`mode=1 paused=0 pause_ok=1 resume_ok=1 edp_d3=1`；
    - `debug.x1e_edp_d3_stats`：`mode=2 d3=1 ok=1 fail=0 live(ok=1 bw=0x14/5400M x4 cap=14.14.c4.01 ml=0x2000001 st=0x80 cfg=0x45f7 ls=77.77.01 tx0=0x19/0x15/0x91) last(rc=0 stg=6 cr=2 eq=2 tps=3 rdy=0x401)`；
  - **GPU Slumber 出现唤醒抖动退化（⚠️ 需跟进，相比 `c67cd04` `fail=0 / 4.86 ms`）**：
    - `debug.x1e_gpu_slumber_stats`：`mode=1 slumber=0 gx=1 entries=7 wakes=7 warm=5 cold=2 fail=6(pd=0,pu=4,ring=2,err=5) skip=0 last_sleep_ms=4441 total_sleep_ms=15559 last_wake_us=138769 max_wake_us=138769 cur_mhz=1250`；
    - 断电进 Slumber **7/7 零失败**（`pd=0`），7 次唤醒全部最终恢复（`warm=5, cold=2`），未锁死 `WindowServer`；但期间发生 **6 次唤醒重试失败**（`pu=4` 对应 `err=5 = kSlumberFailWakeHfiOob`，`ring=2` 对应 `kSlumberFailCpRing`），末次亮屏唤醒耗时 `138.8 ms`。
- **日志与源码精确定位（`实测` + `推断`）**：
  - Unified Log 时间戳（`16:01:38.786 -> 16:01:38.800` 及 `16:01:39.254 -> 16:01:39.268`，精确间隔 **14 ms**）证实：5 条启动 HFI（`PERF_TABLE`/`BW_TABLE`/`CORE_FW_START`/`START`/`GX_BW_PERF_VOTE`）与 `OOB GPU_SET` 均已收到 ACK，随后精确卡满 **`ensureGxMmioReady()` 10 ms 轮询超时** + ~4 ms `x1eGmuPowerDownToSlumber()` 回滚，返回 `kSlumberFailWakeHfiOob (5)`。
  - **代码分析（`推断`）**：
    1. `X1EAdrenoGmu.cpp:1134` 的 `ensureGxMmioReady()` 以 `rbbm != 0u && rbbm != 0xFFFFFFFFu` 判断 GX MMIO 就绪，但在 GX 刚上电、尚未执行 `programA740HwAndRingLocked()` 启动 CP/SQE 前，完全空闲的 A740 `RBBM_STATUS (0x0210)` 可能合法读为 `0x0`，或需通过可读恒非零寄存器（如 `RBBM_CHIP_ID` / `RBBM_HW_VERSION` 或 `AHB_FENCE_STATUS == 0`）判定，避免假超时误判触发无谓回滚；
    2. 本分支相对 `c67cd04` 新增了息屏期 DPU 暂停 + eDP D3 与早启 `PSCI OSI=1`，且 `16:01:38` 息屏瞬间后台仍有多次短促 GPU 唤醒（`entries=7`）；后续可在 Linux 侧先核查 `ensureGxMmioReady()` 判据（改用恒非零寄存器判 GX MMIO 可达），并复测对比 `pmset displaysleepnow` 是否恢复 `fail=0 / ~5 ms`。

### 3.6 合盖 4.5 分钟开盖卡死 iSC 取证与四项专项修复（2026-12-20 16:28–16:58，实测 + 修复已编译）
- **合盖再开卡死实机取证（Boot #55 `16:14:51–16:19:45`，`实测`，iSC 480 KiB 环完整保留）**：
  - 强关机后直进 Linux 拉取 `/dev/nvme0n1p8` 日志环（`seq=242`, 2,491 行，未覆盖），对照 `x1e-lidd.log`、`powermanagement/2026.12.20.asl` 与 `launchd.log` 还原完整现场：
    - `16:08` 已手动关闭运行态 CPUIdle（`[x1e-cpuidle] level -> 0 (psci=1 osi=1)`）；
    - `16:14:51` 合盖触发 `XnuDisplay: display off` → `DPU INTF@0x39000 timing engine paused` → `eDP D3 enter rc=0` 并锁屏；
    - `~16:19:20` 开盖触发 `X1E Lid Open` → `XnuDisplay: display on` → `DPU INTF resumed` → `eDP D0+Retrain rc=0 (ls=77.77.81 rdy=0x401)` → `OLED brightness pct=41 raw=845/2047`；
    - **关键实锤**：开盖后整整 **25 秒**（至 `16:19:45.184`）内核与外设全部存活（Wi-Fi 收包、NVMe/APFS 刷盘、`launchd` 调度、7 次键盘事件、触控板与触屏 40 份报告均正常），但 **`WindowServer` 彻底无响应**：`powermanagement` 停在 `TurnedOn` 始终未出现 `Display is turned on`、25 秒内 `0` 条 `[x1e-gpu]` 日志与 `0` 次 `XnuDisplay: swap`，连 `16:19:44` 再次合盖触发的 `pmset[2320] displaysleepnow` 都无法送达 `request_power_change powerstate 0`。
- **扬声器无声跨 OS 实锤（`实测`）**：
  - 同机 36% / `7.454 V` 离电切入 Omarchy Linux，Linux 主线 `snd-soc-wsa884x` 同样无声（且读取 regmap 证实 `BOP2_PROG (0x3004)=0x66`、`BOP_DEGLITCH_CTL (0x3461)=0x11` 与 macOS 一致），**100% 排除 `T05`/`T06` 回归**；对照社区 ARM64 Linux 补丁（`2154-ASoC-wsa884x-recover-PA-faults-and-apply-SP11-2S-4-o.patch`）定位根因：驱动硬编码 QRD8550 1S 默认表（缺少 2S `VPHX_SYS_EN_STATUS (0x3501)==2` 对应的 `ANA_WO_CTL_0 (0x3504)` `0xC0` / 2S UVLO / `TOP_CTRL1 (0x3040)` 低电 OCP 屏蔽），且 `PA_FSM_ERR_COND0 (0x3438)=0x02` 触发后锁存至 `PA_FSM_STA1 (0x3436)`，必须对 `PA_FSM_CTL0 (0x3431)` bit 4 打 `0→1→0` 脉冲才能解除。
- **本轮四项修复落盘（Linux `exp/deep-sleep-pr29` 已编译验收）**：
  1. **GPU Slumber HFI 环防死循环 + GX MMIO 判活修正**（`X1EAdrenoGmu.cpp`、`X1EAdrenoCp.cpp`）：
     - `hfiSendAndWaitAck()` 的响应环解析增加索引合法性校验、未读距离 `avail` 与最大迭代上界，防止错位/畸形包在持 `hfiLock`/`gCp.lock` 下静默死循环；
     - `ensureGxMmioReady()` 与 `wakeFromSlumberLocked()` 原地复位判据改用 `RBBM_STATUS != 0xFFFFFFFF && (RBBM_STATUS != 0 || CP_ALWAYS_ON_COUNTER 有效非零)`，消除刚上电空闲 `RBBM_STATUS == 0` 触发 10 ms 假超时；长睡（`>= 5 s`）或冷重载唤醒增加单行诊断日志；
  2. **WSA8845 2S 供电 UVLO/VPHX 与 PA FSM 自愈复位**（`X1EAudioEngine.h`）：
     - `initWsa884xChip()` 读取 `VPHX_SYS_EN_STATUS (0x3501)`，检测到 2S（`== 2`）时应用 Qualcomm 下游 `CONFIG_2S` 供电/UVLO/DAC VCM/低电 OCP 屏蔽与 `ANA_WO_CTL_0 |= 0xC0`（保留 Yoga 安全增益）；
     - 新增 `resetWsa884xPaFsm()`（`0x3431` bit 4 `0→1→0` + `0x3586=0x02`）与 `recoverWsa884xPa()`，在 `initWsa884xChip()` 与 `enableSpeakersHardware()` 开启前后自动检测/解除锁存故障，并在 `debug.x1e_audio_status` 暴露 `vphx=... paRec=...`；
  3. **`XnuDisplay` 亮屏交接退出打点**（`X1EGopDisplay.cpp`）：`do_power_state_change_gated()` 在 `powerstate_notify` 返回后输出 `XnuDisplay: display on/off done`，便于后续一锤定音区分 `XnuDisplay` vs `WindowServer`/GPU；
  4. **彻底隔离亮屏 CPUIdle / 早启 PSCI OSI**（`config/unixnu.toml`）：追加 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`（门禁校验 `375/1023 B`）。
- **重编产物与离线验证（2026-12-20 `KC_ONLY=1` `26C60` PASS）**：
  - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `9a11f8171d42517a2e0dfa190918ba2241a727edf62624b806309560ca75dff5`；
  - `kc-x1e.macho.adt`：SHA-256 `172268063b18cd6a0f931e68ab81500426863cf34d8f437d17617873f3f49d47`；
  - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
  - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
  - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
  - 宿主机回归全绿：`test_check_bootargs_len.py`、`tools/macos`（11/11）、`test_gpu_slumber`、`test_gpu_dcvs`、`test_sleep_board_power`（ASan+UBSan）。
- **下一轮 macOS 实机待验项（已于 17:09–17:30 实机验毕，见 `§3.7`）**：
  1. ✅ 确认 `kern.bootargs` 生效（`machdep.x1e_cpuidle` 显示 `level=0 osi=0 core_ok=0`）；
  2. ❌ 离电（`16–18% / 6955 mV`）复测 `audio_route_check.py` 仍无声，但定位到 `8cc560d` 两个精确代码缺陷（`VPHX_SYS_EN_STATUS (0x3501)` 实测为 `3` 而非 `2` 导致 `CONFIG_2S` 全段跳过；`recoverWsa884xPa` `1.5 ms` 等待过短致假阳性 `paRec=44/0`）；
  3. ❌ `pmset displaysleepnow` 18 s 实测现场捕获 `WindowServer` 卡死真相（彻底排除 CPUIdle/PSCI OSI 与 `XnuDisplay` 亮屏阶段，实锤为息屏后 400 ms 内 `X1EAdreno` 内核态单核 100% `sys` 死循环持锁导致全桌面进程 `STAT=U` 阻塞，详见 `§3.7`）。

### 3.7 `8cc560d`（KC `9a11f817`）macOS 实机复测与 `WindowServer` 挂死现场取证（2026-12-20 17:09–17:30，实测 + 代码审计）

1. **项 ① 启动参数与 CPUIdle / PSCI OSI 隔离（✅ `实测` PASS）**：
   - `kern.bootargs` 已含 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`；
   - `machdep.x1e_cpuidle`：`level=0 psci=1 osi=0 disarmed=0 core_ok=0 cl0_ok=0 cl1_ok=0 wfi_fb=0 denied=0 err=0(0) holds=0 limit_us=0`（开机至实测全程 `0` 次 `PSCI_CPU_SUSPEND`）。
   - **排除意义**：即便在 `cpuidle=0` 且 `osi=0` 下，`§3.6` 同款 `WindowServer` 挂死仍在下方 `§3.7.3` 完整复现，**100% 排除 CPUIdle / PSCI OSI 为息屏卡死根因**。

2. **项 ② WSA8845 2S 供电修复与音频回环（❌ `实测` FAIL，精确定位 2 处实现缺陷）**：
   - 实测环境：离电 `16–18%`、`Voltage=6955 mV`（`ExternalConnected=No`）。
   - `python3 tools/perf-suite/audio_route_check.py`：**FAIL（`RC=1`）**，3 轮 `997/1399/997 Hz` `writes=52, reads=51..52, nonzero_periods=44..46`，但 `ratio=0.97 / 1.07 / 0.39`（`detected=false`）。
   - `debug.x1e_audio_status` 关键实测遥测：
     - 开机自检（`/var/log/x1e-audio-init.log` 第 56 行）：`diag=5020000/5020000/5020000/5020000 vphx=3/3/3/3 paRec=4/0`；
     - 播放态（`spkHw=1`）：`amp=8020010f/8020020f/8020010f/8022020f diag=5020000/5020000/5020000/5000000 vphx=3/3/3/3 paRec=20/0`；
     - 复测后（`spkHw=0`）：`diag=5020000/5020000/5020000/5020000 vphx=3/3/3/3 paRec=44/0`。
   - **根因定位（`实测` + 代码核对）**：
     1. **主因 — `supplyCfg == 2u` 条件写死导致 `CONFIG_2S` 与 `ANA_WO_CTL_0 |= 0xC0` 全段未执行**：本机 4 颗 WSA8845 读取 `VPHX_SYS_EN_STATUS (0x3501)` 实测全部返回 **`0x03`**（`vphx=3/3/3/3`，即 `VPHX_SYS_EN` 两位 `0b11` 全置位，与 `ANA_WO_CTL_0[7:6] = 0xC0` 对应）；而 `X1EAudioEngine.h:1051` 与 `:1069` 写死 `if (supplyCfg == 2u)`，导致 2S UVLO / DAC_VCM / 低电 OCP 屏蔽以及 `0x3504 |= 0xC0` **全部跳过**，芯片仍跑在 1S 默认阈值下并于 `6.955 V` 持续触发 `err0=0x02`；须放宽为 `supplyCfg >= 2u`（或 `(supplyCfg & 0x03u) >= 2u`）。
     2. **次因 — `recoverWsa884xPa()` 1.5 ms 采样过短致假阳性 `paRec=44/0`**：`enableSpeakersHardware()` 复位重试循环仅 `IODelay(1500)` 即判 `err0 == 0` 计为恢复成功，而 PA FSM 实际在 2–5 ms 后才爬升至触发 UVLO（播放态采样正好抓到最后遍历的第 4 颗功放尚处于中间态 `sta0=0x22 / diag=5000000`，而前 3 颗已重锁 `sta0=0x20 / diag=5020000`）；须将重试等待拉长至 `IOSleep(5)`–`IOSleep(8)` 并核查 `PA_FSM_STA0` 已达稳态，同时 `reenable=false` 预清不应计入有效恢复成功次数。

3. **项 ③ `pmset displaysleepnow`（18 s）与 GPU Slumber / `WindowServer` 挂死现场取证（❌ `实测` 复现，锁定内核现场）**：
   - **精确时间线（`实测`）**：
     - `17:13:39.466`：执行 `pmset displaysleepnow`（PID 2486）；
     - `17:13:39.474`：`IOMFBDisplay` 完成 `display_id=1 current_state=off`，DPU 暂停（`paused=1 pause_ok=1`）、eDP 进入 D3（`d3=1`）；
     - `17:13:39.480`：DCVS 线程（`[0:12a]`）进入 Slumber #1（`HFI[PREPARE_SLUMBER]`）；
     - `17:13:39.496–631`：线程 `[0:2c50]` 触发 Slumber 唤醒 #1，**热唤醒仍失败**（`fail=1(pd=0,pu=1,ring=0,err=5)`，存在 `128 ms` HFI 超时 + 回滚间隔），靠冷重载兜底恢复（`cold=1, max_wake_us=138455`）；
       - 顺带发现 `8cc560d` 的 HFI 响应环校验小退化：GMU 每条 3-dword ACK 后固定带 1 个 `0x0` 填充字（`r=3 w=4`、`r=7 w=8`、`r=11 w=12`...），新增 `rDwords == 0u` 判错分支会在**每次** HFI 调用刷出 `corrupt rsp hdr=0x0 -> resync` 假告警（需将 `rh == 0u` 单独视作 1-dword 填充跳过，仍保留 `msgs < rsz` 防死循环上限）；
     - `17:13:39.699`：DCVS 线程（`[0:12a]`）进入 Slumber #2 并刷新 `NativeAdrenoGpuPublished`（停留在 `X1EGpuSlumberEntries=2, X1EGpuSlumberWakes=1, X1EGpuGxPowered=No, X1EGpuFreqMHz=0, X1EGpuDcvsFailedVotes=2`）；
     - `17:13:39.707–708`：`[0:2c50]` 完成 Slumber 唤醒 #2，**热唤醒通过**（`wakes=2, warm=1, last_wake_us=4208` = `4.2 ms`, `slumber=0, gx=1, cur_mhz=300`）；
     - `17:13:39.711`：DCVS 线程（`[0:12a]`）发 `HFI[DCVS_VOTE]`——**此后 15+ 分钟内 `X1EAdrenoProbe` 彻底静默（0 条内核日志）**；
     - `17:13:39.870`：`WindowServer[167:2bb]` 在构建锁屏 `space 19` 输出最后一条 `order window: 9a` 后**永久卡死**；
     - `17:13:42.510` 触控板唤醒（`powerd` 下发 `requestDisplayState: state 2, uuid 3`，`WindowServer[167:50c8]` 收到但主线程 `2bb` 无法调度）与 `17:13:57` `caffeinate -u -t 2` 均无法点亮屏幕（`paused=1 resume_ok=0`）；`17:14:05` 检测到合盖（`debug.x1e_lid_open=0`）。
   - **活跃系统现场取证（`实测`，Shell/Wi-Fi/NVMe 全存活，核心证据链完整）**：
     - **`ps -axo pid,stat,comm` & `ps -M 167`**：`WindowServer`（PID 167，仅主线程 `2bb`）、`loginwindow`（PID 170）与 `ControlCenter`（PID 1093）全部永久卡在 **`STAT = U`（不可中断内核睡眠）**；
     - **`sample 1093 1`（`ControlCenter` 实采调用栈）**：100% 阻塞在 **`RB::RenderFrame::~RenderFrame() -> NativeAdrenoMetalV2::nm_v2_batch_commit_with_seeds -> backend_xnu_adreno::transport::iokit::IoKitAdrenoTransport::call_tunnel -> IOConnectCallStructMethod -> mach_msg2_trap`**，直接坐实所有桌面图形进程全部堵死在 `NativeAdrenoUserClient` 内核入口；
     - **IORegistry vs `sysctl` 撕裂**：`NativeAdrenoGpuPublished` 15+ 分钟未再刷新（停留在 Slumber Entry #2 的 `Wakes=1 / GxPowered=No / FreqMHz=0`），而无锁原子读取 `debug.x1e_gpu_slumber_stats` 始终停在 `entries=2 wakes=2 slumber=0 gx=1 cur_mhz=300`（既未再进 Slumber #3，也未刷新 2 s 周期遥测），证明 **`gpuDcvsThread` (`0x12a`) 同样被卡死或正是持锁死循环线程**；
     - **`top` & Mach `host_processor_info` 分核采样**：`kernel_task` 持续占 **`102.0%` CPU**，精确为 **单核 `CPU 9` 持续 `100.0% sys`**（`ticks=[0, 152, 0, 0]`，100 Hz 时钟中断正常计数证明 **IRQs 处于开启状态**；其余 11 核 `98–100% idle`，直接排除 `CPU 0` 上的 SPI 300 硬中断风暴）。
   - **根因审计与下一步取证/修复动作（`推断`）**：
     - 完整审计 `tools/stage1-kc/native-gpu/` 全部锁与循环：`hfiSendAndWaitAck`、`wakeFromSlumberLocked`、`x1eGpuSubmitIbs`、`x1eGpuWaitFence`、`gCp.ptLock`、`gScanLock`、`gCp.statusLock` 均已有明确上界或为叶子锁；**在持 `gCp.lock` 且开中断状态下唯一未设迭代上限的忙等循环是 `X1EAdrenoCp.cpp:490` 的 `readAlwaysOnRawLocked()`（`do { hi1=...; lo=...; hi2=...; } while (hi1 != hi2);`）**——该函数恰好在 `enterSlumberLocked():1610`（设置 `slumbering=true` 与 `slumberEntries++` 之前，与 `entries=2, wakes=2, slumber=0, gx=1` 严丝合缝）以及 `x1eGpuReadTimestamp():2776` 中被调用；
     - **强关机前/后操作建议**：
       1. 若本机尚有免密/终端 `sudo` 权限，强关机前可先跑 `sudo spindump 0 2 -o /tmp/kernel-spin.txt` 直接抓取 `CPU 9` 内核态 PC，100% 坐实死循环函数；
       2. 强关机后**先选 Omarchy Linux** 拉取 iSC 日志（`sudo bash ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh build/xnu-crash-$(date +%Y%m%d-%H%M%S).log`），并一并修复：① `X1EAudioEngine.h` 放宽 `supplyCfg >= 2u` + 拉长 `recoverWsa884xPa` 等待至 8 ms；② `X1EAdrenoCp.cpp` 给 `readAlwaysOnRawLocked()` 增加有限次上界（如 64 次）并加超时告警日志；③ `X1EAdrenoGmu.cpp` 区分 `rh == 0u` 1-dword 填充字与真正畸形头、并继续排查 Slumber Wake #1 `err=5`（`128 ms` 超时）根因。

### 3.8 插电对照 + `slumber=0` A/B 隔离实测与二修代码落盘（2026-12-20 17:51–17:58，实测 + 代码已入库待 Linux 重编）

1. **插电高压音频对照实测（✅ `实测` 100% 坐实 `vphx=3` 跳过 2S UVLO 根因）**：
   - 本机因 16% 低电关机后接上 USB-C 电源冷启（`17:51:25`，`ExternalConnected=Yes`、`IsCharging=Yes`、`39% / 7882 mV`）：
     - `/var/log/x1e-audio-init.log` 开机自检立即回到 **`diag=5000000/5000000/5000000/5000000 vphx=3/3/3/3 paRec=0/0`**；
     - `python3 tools/perf-suite/audio_route_check.py` 第 3 轮静音背景窗口实测 **`detected=true`（`ratio=2.59`、`tone=89.5`、`mic pk=32767`）**，全程 4 颗功放维持 `diag=5000000`、`paRec=0/0`；
     - 与 17:10 离电 `6955 mV` 锁存 `5020000` 形成完美对照，**100% 实锤**根因为 `vphx=3` 未命中 `supplyCfg == 2u` 导致 1S 默认 UVLO 阈值在低电下触发。

2. **关闭 GPU Slumber 的息屏唤醒 A/B 隔离实测（✅ `实测` PASS，100% 锁定挂死在 GPU Slumber）**：
   - 在线关闭 Slumber（`sysctl -w debug.x1e_gpu_slumber=0`），执行 10 秒 `pmset displaysleepnow` → `caffeinate -u -t 2`（`17:53:53` → `17:54:07`）：
     - `debug.x1e_dpu_sleep_stats`：`mode=1 paused=0 pause_ok=1 resume_ok=1 edp_d3=1`（✅ DPU 暂停/恢复零异常）；
     - `debug.x1e_edp_d3_stats`：`mode=2 d3=1 ok=1 fail=0 live(ok=1 bw=0x14/5400M x4 ... ls=77.77.01) last(rc=0 stg=6 cr=2 eq=2 tps=3 rdy=0x401)`（✅ eDP D3/D0 重训零异常）；
     - `WindowServer`（PID 167）保持 `STAT=Ss` 秒亮无卡死。
   - **结论（`实测`）**：彻底洗清 DPU 暂停、eDP D3、`XnuDisplay` 与 `IOPower`，**100% 将 `WindowServer` 卡死隔离在 GPU Slumber 路径内**。

3. **二修补丁已入库（`exp/deep-sleep-pr29`，macOS UBSan 宿主回归全绿，待切 Linux 重编部署）**：
   - **[X1EAudioEngine.h](../../tools/stage1-kc/native-audio/X1EAudioEngine.h)**：
     - 将 `supplyCfg == 2u` 修正为 `const bool isMultiCell = ((supplyCfg & 0x03u) >= 2u)`（覆盖 Yoga Slim 7x 实测 `0x3501 == 0x03`），使 2S UVLO / DAC_VCM / 低电 OCP 屏蔽与 `ANA_WO_CTL_0 |= 0xC0` 真正生效；
     - `recoverWsa884xPa()` 预清（`!reenable`）不再虚增 `paRecoveries`，重启用校验等待由 `IODelay(1500)` 拉长至 `IOSleep(8)` 并核对 `(sta0 & 0x7Fu) != 0x20u`。
   - **[X1EAdrenoGmu.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp)**：
     - 修复 `8cc560d` 在 `hfiSendAndWaitAck()` 中遇 GMU 3-dword ACK 尾随 `0x0` 填充字（`r=3 w=4` 等）时直接 `qRsp->read_index = rwidx` 误吞后续有效 ACK 导致 100 ms `HFI TIMEOUT (err=5)` 的退化：新增 `if (rh == 0u)` 单字跳过（仍受 `msgs < rsz` 保护）；
     - 消除 `gpuDcvsThread`（`voteGpuOpp`）与 Slumber 进/醒路径（`bootGmuCm3AndHfi` / `initHfiQueues` / `x1eGmuPowerDownToSlumber` CM3 复位）的 HFI 并发竞态：`hfiLock` 保护 `hfiReady` 清零、CM3 复位与 `initHfiQueues()`，`voteGpuOpp` 持 `hfiLock` 后复核 `hfiReady`，`sendStartupHfiAndOobGx()` 延后至 `ensureGxMmioReady()` 通过后再置 `hfiReady=true`（严格维持 `gCp.lock -> gGmu.hfiLock` 锁序）。
   - **[X1EAdrenoCp.h](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.h) / [X1EAdrenoCp.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp) / [X1EAdrenoService.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoService.cpp)**：
     - 为 `readAlwaysOnRawLocked()` 增加 64 次上限与不稳定告警日志，杜绝持 `gCp.lock` 无限忙等；
     - `gpuIrqHandler()` 拦截 `status == 0xFFFFFFFFu` 坏读入风暴断路器；
     - 新增无锁诊断字段 `lock=%u`（暴露于 `debug.x1e_gpu_slumber_stats`：`1`=submit、`13`=submit-wake、`2`=enterSlumber、`3`=wakeSlumber、`4`=readTs、`5`=recover、`6`=preempt、`7`=misc、`8`=sysSleep），若再遇持锁卡死可免 `sudo` 一秒锁定持锁函数。
   - **macOS 侧回归（2026-12-20 实测 PASS）**：UBSan 下 `test_gpu_slumber`、`test_gpu_dcvs`、`test_sleep_board_power` 与 `check-bootargs-len.py`（`375/1023 B`）全绿。
4. **Linux 侧 iSC 复核、编译修复、KC 重编与 ESP 部署（2026-12-20 18:08–18:16，实测 PASS）**：
   - **iSC 现场印证**：只读拉取 `/dev/nvme0n1p8` 日志环（`seq=15`, 3,126 行），清晰复现 `8cc560d` 中 `HFI[DCVS_VOTE] corrupt rsp hdr=0 (r=51 w=56 rDwords=0 avail=5) -> resync` 随后紧接 `HFI[DCVS_VOTE] TIMEOUT (seq=7)`，直接坐实 `rh==0` 填充字误吞有效 ACK 的缺陷。
   - **交叉编译作用域修复**：修复 `f368745` 在 [X1EAdrenoGmu.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp) 中 `powerDownToSlumberImpl()` 前向声明位于匿名 `namespace` 内而定义在 `namespace` 外导致的 `call is ambiguous` 编译错误（将其定义移入匿名 `namespace` 内）。
   - **重编产物与离线校验（`26C60` `KC_ONLY=1`，PASS）**：
     - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `36a5cd541692f2990a3a5c99368e9efd3ab50f658be1a2309d5bf87eca7955b5`（已确认内含 `readAlwaysOnRawLocked unstable`、`lock=%u`、`PA FSM recovered after %u attempt(s) (sta0=0x%02x)`）；
     - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `54db9fb0ec4fb31e2874ab4d672f82d012ddc62c08e4aad21f57fb1c2ac1be86`；
     - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
     - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
     - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
     - 离线与宿主回归全绿：`verify_stage1.py --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt`、`test_check_bootargs_len.py`、`tools/macos`（11/11）、ASan+UBSan（`test_gpu_slumber`、`test_gpu_dcvs`、`test_adreno_abi`、`test_sleep_board_power`）。
   - **ESP 部署验收（2026-12-20 18:16 实测 PASS）**：
     - `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 执行通过（门禁 `375/1023 bytes`、ESP 需求 `95 MiB` / 空余 `1776 MiB`）；
     - 原 ESP 已完整备份至 `build/esp-backup/UniXNU-20261220-181639`；
     - 全部载荷写入 `/boot/EFI/UniXNU/` 并通过 `SHA-256 verified`；`BootNext=0003` 已武装，`BootOrder`（`0003,0000,0001`）未改动。
   - **下一轮 macOS 实机待验项（已于 18:55–19:03 实测验毕，见 `§3.9`）**：
     1. ⏳ 插电下（`97% AC Power`）已确认 4 颗 WSA8845 播放态 `PA_FSM_STA=0x2f / paStatus0=0xb0 / err0=0x00 / vphx=3/3/3/3 / paRec=0/0` 物理发声正常；**离电低电压复测待拔电执行**；
     2. ⚠️ 默认 `slumber=1` 下连续 `pmset displaysleepnow`（6 s + 18 s + 2×10 s）`WindowServer` 均不再卡死且 DPU/eDP D3 零失败，但实测在 `18:59:05`（18 s 息屏唤醒后 14 s）出现一次无 `.ips` 直接重启，且通过 `/usr/bin/log stream` 100% 实锤了 `err=5`（`ensureGxMmioReady` 假超时）与息屏 0 ms 阈值高频抖动（3 秒 28 次 Slumber）两处根因并已落盘三修补丁（见 `§3.9`）。

### 3.9 `107cb36`（KC `36a5cd54`）复测、`log stream` 坐实 `err=5` 假超时与三修（KC `206c783e`）全链路验收（2026-12-20 18:55–19:45，实测 PASS）

1. **内核身份与全栈零回归（✅ `实测` PASS）**：
   - 确认运行 `36a5cd54` KC：`debug.x1e_gpu_slumber_stats` 已带 `lock=0` 字段，`machdep.x1e_cpuidle` 为 `level=0 osi=0 core_ok=0`；开机后首次 Slumber 热唤醒实测 `entries=1 wakes=1 warm=1 cold=0 fail=0 last_wake_us=4220`（`4.22 ms`）；
   - NPU / Wi-Fi / NVRAM / EAN 全绿：`x1e-ane-stat` `stage=11 glinkUp=1 invOk=93 invErr=0 calls=67 err=0`、`x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`；Wi-Fi 5 GHz (`5765 MHz, err=0`)；NVRAM `ready=1 banks=2 errs=0 lastGen=103`；EAN `rw=1 loaded=2 fails=0`。
2. **音频 2S 修复初检（✅ 插电态 `实测` PASS；⏳ 离电低电压待拔电复测）**：
   - 插电（`AC Power, 97%`）下 4 颗 WSA8845 开机自检与播放后均保持 `diag=5000000/5000000/5000000/5000000 vphx=3/3/3/3 paRec=0/0`；
   - 1 kHz 音调播放期间（`spkHw=1`）抓到 `amp=802f010f/802f020f/802f010f/802f020f`（`PA_FSM_STA=0x2f` 正常输出态）、`diag=50000b0/50000b0/50000b0/50000b0`（`paStatus0=0xb0` 输出级全拉起）、DMIC `mn` 由 `43` 跳至 `128`；95% 音量下 `audio_route_check.py` 1399 Hz 实测 `detected=true (ratio=3.53, tone=129)`（997 Hz 受 3800+ RPM 风扇底噪 ~38–42 影响为 `1.84`）；
   - 因本机当前 `97–99% AC Power`，真正验证 `CONFIG_2S` 低电 UVLO 门限的**离电复测**须待拔掉充电器后补测。
3. **默认 `debug.x1e_gpu_slumber=1` 息屏唤醒实测与 `18:59:05` 直接重启记录（`实测`）**：
   - **第 1 轮（6 s，18:58:05–18:58:15）**：秒亮，`pause_ok=1 resume_ok=1`、`d3=1 ok=1 fail=0`，`WindowServer` `Ss` 正常；
   - **第 2 轮（18 s，18:58:28–18:58:51）**：`WindowServer` 不再挂死（彻底验证二修解除持锁死循环），经历 **30 次 Slumber 进出**（`entries=31 wakes=31 warm=18 cold=13 total_sleep_ms=15102`、`pause_ok=2 resume_ok=2`、`d3=2 ok=2 fail=0`），末次亮屏热唤醒 **`4.192 ms`**（`lock=0`）；但息屏前 6 秒内疯狂进出 **28 次**（`last_sleep_ms=17 ms / 21 ms`），且发生 **`fail=23(pd=0,pu=20,ring=3,err=5)`** 与 `13` 次冷重载；
   - **意外直接重启（`18:59:05 -> 18:59:53`）**：第 2 轮唤醒 14 s 后（`launchd.log.1` 最后落盘 `18:59:05.353`，当时系统仅在亮屏态跑只读 `log show`，无 `panic-*.ips` 落盘）机器直接重启并于 `18:59:53`（间隔 ~48 s，吻合 `x1e-panic-wait=25` + 重启耗时）重进 macOS；因直接回到 macOS 覆盖了 iSC 480 KiB 环，暂缺本次崩溃内核栈（`推断` 高度关联此前 18 秒内 28 次 Slumber 高频通断电与 20 次假超时强拆 GX / 13 次 CM3 冷重载；**下次若再遇意外重启务必第一时间切 Omarchy Linux 抓 iSC 日志**）；
   - **重启后第 3–4 轮（2×10 s + `/usr/bin/log stream`，19:02:08–19:02:36）**：2 轮全部正常点亮无卡死（`entries=13 wakes=13 warm=11 cold=2 fail=8(pd=0,pu=6,ring=2,err=5) last_sleep_ms=7135 last_wake_us=23364 lock=0`、`d3=2 ok=2 fail=0`、`WindowServer` `Rs`）。
4. **`/usr/bin/log stream` 100% 实锤两处 GPU Slumber 缺陷与三修补丁落盘（`实测` + 代码已入库待 Linux 重编）**：
   - **实锤缺陷 ① — `ensureGxMmioReady()` 将刚上电空闲 GX 误判为 `NOT READY`（`err=5` 元凶）**：
     - `19:02:09.656 -> 19:02:09.670`、`19:02:09.953 -> 19:02:09.967`、`19:02:10.146 -> 19:02:10.160` 实时流日志精确捕获：5 条启动 HFI 与 `OOB GPU_SET` 均在 `20–140 us` 内 ACK、AHB fence 已全开（`fenceCtrl=0, fenceStat=0`），但刚冷上电尚未启动 CP/SQE 的 A740 同时读取 **`RBBM_STATUS=0x0` 且 `CP_ALWAYS_ON_COUNTER=0x0:0x0`**，导致 `ensureGxMmioReady()` 空转满 `10000 us` 报 `NOT READY` 并强行调用 `powerDownToSlumberImpl()` 拆掉正常上电的 GX（`GX_GDSCR=0x222801`）；
     - **修复（[X1EAdrenoGmu.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp)、[X1EAdrenoCp.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp)）**：在 `fenceCtrl == 0 && fenceStat == 0 && GX_GDSCR bit 31 == 1 && RBBM != 0xFFFFFFFF/0xDEADBEEF` 成立、且 `RBBM/AO` 均为 `0` 时，对 `CP_SCRATCH_REG2 (0x0885)` 执行可逆读写回读校验（写 `0x5A5A1234` → 读回确认 → 恢复原值），100% 硬件实锤 GX AHB MMIO 通路畅通且零副作用；同步更新 `wakeFromSlumberLocked()` 原地复位前的 `gxResponding` 判据。
   - **实锤缺陷 ② — 息屏态 `displayOff == true` 零空闲阈值导致 3 秒 28 次 Slumber 抖动**：
     - `X1EGpuSlumberPolicy.h:113` 原逻辑 `if (in.displayOff || in.idleDurationMs >= thresholdMs)` 在息屏时直接绕过空闲门槛，导致锁屏合成帧间 10–20 ms 间隙疯狂触发断电/冷重载；
     - **修复（[X1EGpuSlumberPolicy.h](../../tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h)、[test_gpu_slumber.cpp](../../tools/stage1-kc/native-gpu/test_gpu_slumber.cpp)）**：引入 `kDisplayOffIdleThresholdMs = 500u` 防抖窗口（取 `min(thresholdMs, 500 ms)`，而 `systemSleeping` 仍 0 ms 立即进 Slumber），彻底消除锁屏合成期高频通断电抖动。
   - **macOS 侧回归（2026-12-20 实测 PASS）**：UBSan 下 `test_gpu_slumber`、`test_gpu_dcvs`、`test_sleep_board_power` 与 `check-bootargs-len.py`（`375/1023 B`）全绿。
   - **下一轮 Linux 重编与 macOS 复测步骤**：
     1. ✅ Linux 侧已拉取 `14362b0` 并完成重编验收与 ESP 部署（见下方第 5 节）；
     2. ✅ 回 macOS 复测已于 `19:37–19:45` 全部通过（见下方第 6 节）：离电 `94% / 8208 mV` 下 4 颗 WSA8845 全拉起无锁存故障，5 轮息屏唤醒零抖动（`entries=0` 拦截 112 submits/s 动画帧间抖动）、DPU/eDP D3 5/5 全绿，13 次强制 GPU Slumber 压测 12/13 热唤醒（`4.19–5.54 ms`、`ring=0`、`lock=0`，其中息屏 D3 叠加态 2/2 热唤醒 0 失败）、NPU/Wi-Fi/NVRAM/EAN 全绿且醒后稳定无重启；**现已满足进入 `x1e-sleep=1` 免改 ESP 热测深睡的前置条件**。
5. **Linux 侧三修 KC 重编、离线/ASan+UBSan 验收与 ESP 部署（2026-12-20 19:28–19:30，实测 PASS）**：
   - **重编产物与离线校验（`X1E_KC_PROFILE=26C60 KC_ONLY=1`，28 s，PASS）**：
     - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `206c783ef3f7bc5127d7e1c6655616d2f0de6e9c41c16a6c79946a1aa9682a1b`（已确认内含 `[x1e-gpu] GX MMIO %s (%u us): RBBM=%#x AO=%#x:%#x scr=%#x fenceCtrl=%#x->%#x fenceStat=%#x GX_GDSCR=%#x`）；
     - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `c6b0c8980b26dbc2822a5b566c9d15c9b55885904b974120b489de77fe1b7b7f`；
     - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
     - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
     - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
     - 离线与宿主回归全绿：`verify_stage1.py --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt`、`check-bootargs-len.py`（`375/1023 B`）、`test_check_bootargs_len.py`、`tools/macos`（11/11）、ASan+UBSan（`test_gpu_slumber`、`test_gpu_dcvs`、`test_adreno_abi`、`test_sleep_board_power`）。
   - **ESP 部署验收（2026-12-20 19:29 实测 PASS）**：
     - `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 执行通过（门禁 `375/1023 bytes`、ESP 需求 `95 MiB` / 空余 `1776 MiB`）；
     - 原 ESP 已完整备份至 `build/esp-backup/UniXNU-20261220-192940`；
     - 全部载荷写入 `/boot/EFI/UniXNU/` 并通过 `SHA-256 verified`；`BootNext=0003` 已武装，`BootOrder`（`0003,0000,0001`）未改动。
6. **macOS 侧 `206c783e`（`1cea051`）三修实机复测验收（2026-12-20 19:37–19:45，实测 PASS，已达 `x1e-sleep=1` 热测门槛）**：
   - **基线与内核身份（✅ `实测` PASS）**：冷启于 `19:35:02`（离电 `Battery Power`、`94% -> 91%`、`8208 -> 8172 mV`、`ExternalConnected=No`）；`machdep.x1e_cpuidle` `level=0 psci=1 osi=0 core_ok=0`；`machdep.x1e_sleep` `enable=0 psci=1/0x10001 feat=0x3 pd=4/0/0/0/0(0) err=0(0) rpmh=0x42/flushed(0/0) pdc=3/0(0:0)`；开机冷启门控有效（`entries=0`）。
   - **离电 WSA8845 音频复测（✅ `94% / 8208 mV` 离电 `实测` PASS；⏳ `<45% / <7.5 V` 极低电压待自然耗电后顺手复核）**：
     - 离电冷启自检与全部播放周期后 4 颗功放均维持 `diag=5000000/5000000/5000000/5000000 vphx=3/3/3/3 paRec=0/0`；
     - 播放态（`spkHw=1`）抓到 `amp=802f010f/802f020f/802f010f/802f020f`（`PA_FSM_STA=0x2f`）与 `diag=50000b0/50000b0/50000b0/50000b0`（`paStatus0=0xb0, err0=0x00`），输出级全拉起且无故障锁存；
     - 85% 音量下 `audio_route_check.py` 1399 Hz 实测 `detected=true`（`ratio=2.7, tone=147.0`，`mic pk=7875`；997 Hz 受 3428 RPM 风扇底噪影响未达 2.0 门限）。
   - **默认 `slumber=1` 多轮息屏唤醒 + 13 次强制 GPU Slumber 压测（✅ `实测` PASS）**：
     - **DPU / eDP D3（5/5 全绿）**：连续 5 轮 `pmset displaysleepnow`（6 s / 18 s / 10 s / 12 s / 8 s）全部秒亮无挂死，`debug.x1e_dpu_sleep_stats` `pause_ok=5 resume_ok=5`，`debug.x1e_edp_d3_stats` `d3=5 ok=5 fail=0`（`bw=0x14/5400M x4, ls=77.77.01`）；
     - **息屏 `500 ms` 防抖窗口坐实生效**：前 4 轮息屏期间前台 Electron 动画持续以 ~112 submits/s 提交 Metal 帧（`X1EGpuManifestSubmits` 持续递增），新 `kDisplayOffIdleThresholdMs = 500u` 彻底拦截帧间抖动（由上轮 `36a5cd54` 的 **6 秒 28 次 Slumber 降至 0 次**）；
     - **13 轮强制 Slumber（`sysctl -w debug.x1e_gpu_slumber=2`：11 轮亮屏 0.5 s 连击 + 2 轮息屏 `paused=1`/eDP D3 叠加态）**：最终 `entries=13 wakes=13 warm=12 cold=1 fail=1(pd=0,pu=1,ring=0,err=5) skip=0 last_sleep_ms=18 total_sleep_ms=86 last_wake_us=5337 max_wake_us=135285 cur_mhz=1250 lock=0`——**13/13 断电零失败（`pd=0`）、12/13（92.3%）热唤醒（`4.188–5.539 ms`）、`ring=0`、`lock=0`**，其中**息屏 D3 叠加态 2/2 热唤醒 0 失败**（`5.539 ms / 5.337 ms`）；仅亮屏 112 submits/s 极短连击（`last_sleep_ms=1 ms`）出现 1 次 `err=5`（`135.3 ms`）并经冷重载平稳自愈（相比 `36a5cd54` 的 20/28 = 71% 假超时实现质变）；
     - **醒后稳定性与全栈复核（✅ `实测` PASS）**：第 5 轮唤醒后亮屏持续观察 >20 s 零重启、零卡死（`WindowServer` `Ss`、`47 °C / 3428 RPM`、无 `panic-*.ips`）；压测后 `x1e-ane-stat`（`stage=11 glinkUp=1 invOk=35 invErr=0 calls=9 err=0`）、`x1e_npu_bench --w8a8-small`（`rc=0 max_err=0.000756`）、Wi-Fi 5 GHz（`5765 MHz, RSSI -46, err=0`）、NVRAM（`ready=1 banks=2 errs=0 lastGen=109`）、EAN（`rw=1 loaded=2 fails=0`）全绿。
   - **下一步动作**：执行 `§3.2` 第二步——免改 ESP 安全热测原生深睡（`sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=180` 后离电合盖 2–3 分钟开盖复核全驱动睡眠统计与 NPU）。

### 3.10 首次 `x1e-sleep=1` 热测深睡重启记录与分层隔离方案（2026-12-20 19:49–19:56，实测）
- **热测前置与硬件探通（`19:49:13`，`实测` PASS）**：
  - 执行 `sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=180`（未改 `/boot` ESP），随后读取 `machdep.x1e_rpmh_tcs` 触发 `x1e_s2idle_hw_setup()`；
  - 确认睡前基线与全部硬件探通：`machdep.x1e_sleep` 由冷启态 `lid=-1 pdc=3/0` 切为 `enable=1 max_s=180 lid=1 pwrkey=0 kbd=1 tpad=1 psci=1/0x10001 pd=4 rpmh=0x42/flushed pdc=3/0x30000`；`drv2 ok=1`、`cmddb parsed=1`、`pdc mapped=1 attached=1`、`qtmr m=1 att=1`、`psci_pd ready=1 mode=4`、`smem found=4`；`x1e-lidd.log` 记录 `kernel native clamshell/sleep active -> yielding`；睡前离电 `89% / 6816 mAh / 8122 mV`。
- **实测结果（❌ 发生重启，未完成正常唤醒）**：
  - 唤醒回到桌面后实测 `kern.boottime = 2026-12-20 19:54:33`，`machdep.x1e_sleep` 已重置为 `enable=0 count=0`、各驱动 `sleep_ok=0 wake_ok=0`；无 `panic-*.ips`；
  - **精确日志时间线（`实测`）**：
    - `19:49:15–19:53:01`：`WindowServer` 持续采样实时变化环境光（`ambient lux=18.6 -> 33.2 -> 31.2`，确认该时段盖子仍处于打开状态），`wifi.log` 每 30 s、`launchd.log.1` 每 10 s 均持续活跃，`powermanagement/2026.12.20.asl` 在此期间无 `Display is turned off` / `Entering Sleep`；
    - `19:53:53.333`：`launchd.log.1` 最后一条记录，此后系统中断；
    - `19:54:33.668`（精确间隔 **`40.3 s`** ≈ `x1e-panic-wait=25 s` + ~15 s UEFI/DarwinBoot 冷启）：自动重启并按默认 `BootOrder`（`0003`）直接回进安全的 `x1e-sleep=0` macOS，导致 iSC 480 KiB 环被本次新开机覆盖（缺少崩溃内核栈）。
- **根因假设与下一步分层隔离方案（`推断` + 待实测）**：
  - 疑似触发点包括：① `WillSleep` 驱动协调器/某外设 `IOPower` 挂起或恢复路径；② 当前 `config/unixnu.toml` 含 `x1e-sleep-psci-osi=0` 时直接进入 `pd_mode=4`（`PSCI_CPU_OFF + PSCI_SYSTEM_SUSPEND`）或 `RPMh DRV2` TCS 刷写冲突。
  - **下一步低风险分层隔离（开盖可视 `pmset sleepnow` + `max_s=30`）**：
    1. 先降级为纯 Retention 零 RPMh 模式：`sysctl -w debug.x1e_sleep_pd_mode=0 debug.x1e_sleep_rpmh_mask=0 debug.x1e_sleep_max=30 debug.x1e_sleep_enable=1`，读取 `machdep.x1e_rpmh_tcs` 后执行**开盖 `pmset sleepnow`**（30 s 自动醒；若发生 Panic 则 `x1e-panic-wait=25` 会在亮屏直接显示完整白字 Panic 栈，且重启时可按 F12 进 Omarchy Linux 抓 iSC 日志）；
    2. 若 `pd_mode=0 / rpmh_mask=0` 顺利唤醒，再逐级递增 `rpmh_mask=0x42` → `pd_mode=1..4`（并评估是否需移除 `x1e-sleep-psci-osi=0`）。

### 3.11 `pd_mode=0 / rpmh_mask=0` 分层隔离实测通过与 `X1EWifi` 醒后 Wi-Fi 锁死修复（2026-12-20 20:00–20:30，实测 + 已重编待复测）
- **分层隔离实测（`206c783e` KC，`debug.x1e_sleep_pd_mode=0 debug.x1e_sleep_rpmh_mask=0 max_s=30`，`实测`）**：
  - **好消息 — 整机 30 s 睡眠与全外设唤醒链路首次打通**：iSC 日志实测 `PreSleep`（HID 3 总线、GPU `slumber=1 gxPowered=0`、USB DWC3 `halted_mask=0x7`、GCC GDSC `mode=3 collapsed=0x3ff03 to=0`、Audio `parked=1 rails_off=1`、NVMe ASPM `cur_ps=4`、BT `parked=1`、Wi-Fi `radio_off=1 m3=1 parked=1`）全部成功进入 `IOCPUSleepKernel (x1e s2idle)`，`30.090 s` 后由定时器干净唤醒（`polls=149`）；`PostWake` 全外设（GDSC `restored=0x3ff00 to=0`、USB `restored_mask=0x7`、GPU `ResumeFromSystemSleep wake=1` 且全程 `fail=0/tmo=0`、eDP `D0+Retrain rc=0`、HID、Audio `rail=0x7`、BT、NVMe ASPM）全部正常恢复，无卡死、无重启，**证明 `19:53` 重启并非驱动 `IOPower` 协调器所致，问题隔离至 `RPMh / pd_mode=4` 层**。
  - **暴露缺陷 — 醒后 Wi-Fi 自动关闭且无法重新开启（`实测` 100% 定位）**：
    - iSC 日志显示 Wi-Fi 进退 MHI M3 与 PCIe4 ASPM 均正常（`MHI M3 entered -> MHI M3 exited to M0`, `ASPM exit restored`, `mhi ee=2 state=2`），硬件 WCN7850 仍在运行（CE3 `hp=108 tp=108` 已消费 WMI 命令，CE2 status ring `hp=104` 已写回 17 条响应），但驱动 `cached-hp=36` 停滞、`irq=1/36821 msi=33899` 永久冻结，WMI credits 归零导致每次 `WMI_PDEV_SET_PARAM (16387)` 超时 `-11`（`wmi_stuck()` 继而触发 `mhi_force_rddm_mode()`、`radio request failed: -11`）。
    - **代码根因（[X1EWifi.cpp](../../tools/stage1-kc/native-wifi/X1EWifi.cpp) 三处联动缺陷）**：
      1. `msiIrq()` 在检测到 `gWifiParkRequested != 0 || gWifiSuspended != 0` 时写入 `gDbi.w32(0x82C, 0xffffffffu)` 屏蔽全部 32 路 DWC PCIe iMSI Group 0 中断，但 `setPowerState(kOn)` **从未将 `0x82C` 清回 `0`**；
      2. `setPowerState(kOn)` 先重新开启了 GIC SPI 141（INTID 173）、退 M3 并开射频，直到函数末尾才将 `gWifiSuspended` 清为 `0`，导致唤醒后第一条 MSI 冲进 `msiIrq()` 即命中 `gWifiSuspended == 1` 并当场把 `0x82C` 永久锁死为 `0xffffffffu`；
      3. `setPowerState(kOff/kOn)` 仅检查 `st.state == NW_STA_OFF` / `!= NW_STA_OFF` 等待射频切换，而 `nw_wifi_power()` 会同步改写 `status.state`（真正异步执行看 `nw_wifi_teardown_pending()`），导致循环 0 ms 假退出。
- **修复落盘与新 KC 重编验收（2026-12-20 20:27，实测 PASS）**：
  - **代码修改（[X1EWifi.cpp](../../tools/stage1-kc/native-wifi/X1EWifi.cpp)）**：① 引入独立原子标志 `gWifiIrqMasked` 与 `gWifiSuspended` 解耦，`msiIrq()` 仅以 `gWifiIrqMasked` 判断是否抑制中断；② `setPowerState(kOff)` 停放 worker 后显式置 `gWifiIrqMasked=1`、写 `0x82C=0xffffffffu` 并关 SPI 141；③ `setPowerState(kOn)` 在开 SPI 141 之前先清 `gWifiIrqMasked=0`、完整恢复 DWC iMSI `0x820/0x824/0x828/0x82C=0` 并读回冲刷，再清 `0x830` 残留与开中断，并在解除停放前排队退 M3；④ 进睡/醒后射频等待改为结合 `!nw_wifi_teardown_pending()`；⑤ 在 `debug.x1e_wifi_sleep_stats` 与 `setPowerState(kOn)` 日志新增 `irq_masked` / `imsi_mask` 遥测。
  - **Linux 重编与离线/单测验收（`X1E_KC_PROFILE=26C60 KC_ONLY=1`，28 s，PASS）**：
    - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `4437ff814863997f87683681ef09c038d5e8465be65788afc8ec8a97a8929b0d`（已确认内含 `imsi_mask=` 新遥测字符串）；
    - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `22b354336401cad83e262865d286c66877ee8d2a96c92d5d46dae3d4f938dda4`；
    - 离线与宿主回归全绿：`verify_stage1.py`、`check-bootargs-len.py`（`375/1023 B`）、`test_check_bootargs_len.py`、`tools/macos`（11/11）、ASan+UBSan（`test_sleep_board_power`、`test_gpu_slumber`、`test_gpu_dcvs`）。
  - **下一步回 macOS 复测（已于 20:32–20:43 实测完成，见 `§3.12`）**：
    1. ✅ `pd_mode=0 / rpmh_mask=0` 与 `pd_mode=0 / rpmh_mask=0x42` 两轮 30 s 睡眠唤醒均 100% 通过，Wi-Fi 醒后 22 ms 恢复（`imsi_mask=0`）并自动连网；
    2. ❌ 推进至 `pd_mode=1 / rpmh_mask=0x42` 时触发 `context switch with PAN disabled @pcb.c:507`（已由 iSC 环 100% 坐实并落盘修复，见 `§3.12`）。

### 3.12 `4437ff81` 三轮分层实测验收、`pd_mode=1` 缺 `PAN` 崩溃定位与跳板修复（2026-12-20 20:32–20:55，实测 + 已重编部署待复测）
- **iSC 内核日志环（`seq=166`, 3,078 行，`4437ff81` KC，`实测`）完整复现三轮睡眠**：
  1. **第 1 轮（`pd_mode=0, rpmh_mask=0, max_s=30`）— ✅ PASS（Wi-Fi 修复验收通过）**：
     - 睡眠 `28.272 s` 后经键盘按键干净唤醒（`reason=keyboard, polls=140`），`[x1e-wifi] setPowerState(kOn): done in 22 ms (was_m3=1 radio_on=1 imsi_mask=0)` -> `connect done: 0 (port authorized, en0 link up)`，彻底验证 `ba31f56` 根治醒后 Wi-Fi 锁死；
  2. **第 2 轮（`pd_mode=0, rpmh_mask=0x42, max_s=30`）— ✅ PASS（RPMh DRV2 TCS 隔离通过）**：
     - `[x1e-rpmh] suspend 2: flushed mask=0x42 s=11 w=11 wakers=0 disarm=1`，`30.079 s` 定时器干净唤醒（`polls=149`），全部驱动与 Wi-Fi（`22 ms, imsi_mask=0, en0 link up`）正常恢复，**正式排除 RPMh `0x42` 刷写异常**；
  3. **第 3 轮（`pd_mode=1, rpmh_mask=0x42, max_s=20`）— ❌ 睡死/重启（iSC 100% 捕获 Panic 原文）**：
     - 进入 `IOCPUSleepKernel enter (x1e s2idle)` -> `[x1e-sleep] suspend 3 enter (lid=1 kbd=1 tpad=1 max_s=20 poll=200 ms)` 后，直接落盘：
       `panic(cpu 0 caller 0xfffffff00a0f3780): context switch with PAN disabled @pcb.c:507`（符号化确认 caller 为 `_machine_switch_context+0x17c`）；
     - **关键正面验证**：该 Panic 发生在 `x1e_s2idle_loop()` 结束并执行 `thread_bind(prev); thread_block(THREAD_CONTINUE_NULL);` 时（早于 `[x1e-sleep] suspend 3 woke` 打印，且此时屏幕仍关闭导致表现如"睡死"），**实证 CPU 0 在 `pd_mode=1`（`PSCI_CPU_SUSPEND 0x40000004`）下已真实经历了 EL3 断电并通过 `_x1e_psci_pd_resume` 冷唤醒跳板（MMU=OFF → V=P idmap → 高地址 KVA → 恢复寄存器与 GICR → 跑满 20 s 轮询并唤醒 11 次核）全链路走通**。
- **代码根因（[0046-x1e-deep-sleep-psci-rpmh-pdc.patch](../../patches/xnu-x1e/0046-x1e-deep-sleep-psci-rpmh-pdc.patch) 内 `osfmk/arm64/x1e_psci_pd.s`）**：
  1. ARMv8.1+ CPU 经 PSCI PowerDown 复位冷唤醒后，硬件会将 `PSTATE.PAN` 清零；XNU 原生 `arm_init_cpu()` / `arm_init_idle_cpu()` 在入口首行均显式执行 `__builtin_arm_wsr("pan", 1)`（`msr PAN, #1`），而自研跳板 `_x1e_psci_pd_resume` 恢复 `SCTLR_EL1`（`SPAN=0` 仅在异常入口自动置位 PAN，写 `SCTLR_EL1` 本身不置位 `PSTATE.PAN`）后从未执行 `msr PAN, #1`，导致返回 C 层并首次上下文切换时必然命中 `pcb.c:507` 断言；
  2. 顺带排查发现 `_x1e_psci_pd_suspend` 保存了 `AMAIR_EL1`（`X1E_CTX_AMAIR`），但 `_x1e_psci_pd_resume` 仅恢复了 `MAIR_EL1` 遗漏了 `AMAIR_EL1`。
- **修复落盘与新 KC 重编验收（2026-12-20 20:52–20:54，实测 PASS）**：
  - **代码修改（`osfmk/arm64/x1e_psci_pd.s` 同步回写 `0046-x1e-deep-sleep-psci-rpmh-pdc.patch`）**：
    1. 在 `_x1e_psci_pd_resume` 恢复 `MAIR_EL1` 处同步以 `ldp` 恢复 `AMAIR_EL1`；
    2. 在 `L_x1e_pd_virt_resume` 完成 `TTBR0`/`SCTLR`/`tlbi vmalle1` 后、返回 C 层前，按 `ID_AA64MMFR1_EL1[23:20]` 运行时探测 `FEAT_PAN` 并执行 `msr PAN, #1; isb`（零 ABI/结构体变动，同时覆盖 `pd_mode=1/2/3` 主次核、`pd_mode=4` 回退路径及 `pd_test=1/2`）。
  - **重编产物与机器码/离线校验（`X1E_KC_PROFILE=26C60` 完整内核+KC 重编，PASS）**：
    - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `5a8ea384eadd7f2bf630e97e808cd4acfc4d10af244065f9a1f953ee528306e4`；反汇编 `kernel-x1e-kc.macho` 及字节码检索最终 `kc-x1e.macho`（offset `0x3102398`）均确认包含 `d518a30a (msr AMAIR_EL1, x10)` 与 `d5380729 / d3545d29 / b4000069 / d500419f (msr PAN, #0x1) / d5033fdf (isb)`；
    - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `fc0c031a98cc6604a94e8ab86f5be747ea273afd9873e6e69184247ffa48e8f0`；
    - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
    - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
    - 离线与宿主回归全绿：`verify_stage1.py`、`check-bootargs-len.py`（`375/1023 B`）、`test_check_bootargs_len.py`、ASan+UBSan `test_sleep_board_power`、`0046` 补丁 hunk 零差异校验。
  - **下一步回 macOS 复测（已先补齐 `§3.13` 两处代码审查高危修复再实测）**：
    1. 直接复测 `pd_mode=1 / rpmh_mask=0x42 / max_s=20` 开盖 `pmset sleepnow`，确认顺利唤醒且 `machdep.x1e_sleep` 中 `pd=1/<pd_ok>/>0`；
    2. 依次推进 `pd_mode=2`（全 12 核簇级 PowerDown）→ `pd_mode=3`（系统级 `0x4200c354`）→ `pd_mode=4`（原生 `PSCI_CPU_OFF + PSCI_SYSTEM_SUSPEND`，若再遇异常务必在 UniXNU 8 s 菜单内进 Omarchy Linux 抓 iSC 环）。

### 3.13 代码审查两处高危精准修复与 26C60 KC 重编（2026-12-20 21:44–21:56，离线验证通过待实测）
- **背景**：对 `90d8045` 睡眠链路做全面红队代码审查（对照本机 Linux DT 与 `seq=166` iSC 环），检出两处高危缺陷并按最小改动原则合入 [0046-x1e-deep-sleep-psci-rpmh-pdc.patch](../../patches/xnu-x1e/0046-x1e-deep-sleep-psci-rpmh-pdc.patch)（不引入冗余重构，保留 `90d8045` 全部 `PAN` + `AMAIR_EL1` 修复）：
  1. **SBSA GWDT 控制帧与刷新帧基址对调（`实测` DT 核实）**：
     - 本机 Linux 设备树 `/sys/firmware/devicetree/base/soc@0/watchdog@1c840000`（`compatible="arm,sbsa-gwdt"`）实测 `reg = <0x1c840000 0x1000>, <0x1c850000 0x1000>`，按 ARM SBSA 绑定 `reg[0]` 为 Control Frame（WCS/WOR）、`reg[1]` 为 Refresh Frame（WRR）；上游 `0038` 起两宏写反，导致 `x1e_gwdt_ping()` 误写 `WCS=1` 启用看门狗且 `45 s WOR` 与唤醒关闭均写到刷新帧未生效；
     - **修复**：在 `osfmk/arm64/x1e_s2idle.c` 将 `X1E_GWDT_CTRL_PHYS` 修正为 `0x1C840000ULL`、`X1E_GWDT_REFRESH_PHYS` 修正为 `0x1C850000ULL`（同步修正头部注释）。注意：修复后 45 s WS0 / 90 s WS1 硬复位守卫将首次真实生效。
  2. **`pd_mode=4` 原生深睡失败回退收口为纯 Retention**：
     - 原代码中 `x1e_s2idle_enter_native_deep()` 返回 `X1E_WAKE_NONE` 后，因 `x1e_sleep_pd_mode` 仍为 `4`，执行流会跌入未经实机验证的旧手工 `CPU_OFF` + 跳板 `SYSTEM_SUSPEND` 分支；且若跳过旧分支进入 `x1e_s2idle_loop()`，`x1e_pd_pick_boot_state(4, ...)` 仍会返回 `X1E_PSCI_PD_SYS_SUSPEND`；
     - **修复**：在 `x1e_s2idle_enter()` 记录 `native_deep_tried` 并打印回退日志，屏蔽旧 `DEEP_OFF` 手工分支；同步在 `x1e_s2idle_loop()` 补齐 `(pd_mode == X1E_PD_MODE_DEEP_OFF) ? 0u : ...` 保护（与 `x1e_park_here()` 对齐），确保原生 `pd_mode=4` 不可用/失败时 100% 安全回落至 Retention s2idle。
- **重编产物与机器码/离线校验（`X1E_KC_PROFILE=26C60` 完整内核+KC 重编，PASS）**：
  - `0046` 补丁经 `patch -F0` 零模糊复放至 `0038` 原文与构建树 `x1e_s2idle.c` 逐字节一致；
  - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`verify_26c60.py` 全绿），SHA-256 `a67aca17edd4787372d599a83cce43c726c245f2be4ead66ca496c2b88af150a`；反汇编 `x1e_s2idle.o` 确认 `_x1e_s2idle_hw_setup` 按 `0x1c850000 -> refresh`、`0x1c840000 -> ctrl` 映射，最终 `kc-x1e.macho` 字节码确认同时含 `msr PAN, #0x1`（offset `0x3102398`）与 `native pd_mode=4 unavailable/failed -> fallback to retention s2idle`（offset `0x37e058c`）；
  - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `25f7ccebb949b739f828d34364c9a2cd48c10a8e825b824382550684a1ee05dc`；
  - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
  - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
  - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
  - 离线与宿主回归全绿：`verify_stage1.py`、`check-bootargs-len.py`（`375/1023 B`）、`test_check_bootargs_len.py`、ASan+UBSan `test_sleep_board_power`。
- **低优先级延后项（待 `pd_mode=1..4` 全通后再处理）**：`_x1e_psci_pd_resume` 返回时恢复调用前 `DAIF`（避免长期屏蔽 SError/Debug）；`x1e_gicr_wake_current_cpu()` 断电唤醒路径去掉 `ICPENDR0=~0` 以保留唤醒源统计。

### 3.14 21:59 实机解锁后 15 秒硬重启取证与 `boot.sh` 登录后 VPU 静默门禁修复（2026-12-20 22:02–22:20，离线测试 6/6 通过并已部署至 macOS Data 卷）
- **实测现场（`a67aca17` KC，iSC 环 `seq=30` 共 3,428 行 + `/private/var/log/system.log`）**：
  - `21:59:23` 冷启、`21:59:45` `launchd` 启动（`[x1e-sleep] init: enable=0`，全程未调用 `x1e_s2idle_hw_setup()`，新改 SBSA GWDT 基址与 `_x1e_psci_pd_resume` 一行未执行；无任何 XNU panic 与 DiagnosticReports 崩溃报告）；
  - `22:00:40`（开机第 55 秒）用户输入密码解锁（`loginwindow[173]: USER_PROCESS: 173 console` / `Got first unlock`），桌面自启项随即拉起 `VPU33` 4K 硬解/硬编会话（`sid=0x105` → `sid=0x106` → `sid=0x107`）；
  - `22:00:53–22:00:55`（解锁后约 13–15 秒）：`org.x1e.cdsp-npu`（`/usr/local/libexec/x1e-cdsp-npu-boot.sh`）从开机起算的 `sleep 60` 到期（iSC 第 3405–3411 行可见 `sysctl[1195..1200]` + `sleep[1198]`），下发 `debug.x1e_cdsp_fw=1` / `debug.x1e_cdsp_pas=2`；iSC 最后 17 行定格在 `[x1e-cdsp] GLINK poller thread started` + `SCM cmd=7 pas=18/37` 与 `[x1e-vpu33] mapDMA (12638 segs) / Session opened sid=0x107 3840x2160 AVC` 并发碰撞瞬间，紧接着 CDSP PAS 触碰应用侧 SMMU / PAS 触发 SoC 无 panic 硬重启（`/var/log/x1e-cdsp-npu-boot.log` 仍停留在 `20:33`；且 `21:24:28 → 21:25:26` 同为开机 58 秒解锁触发同一时间窗）。
- **根因定位（`实测` 确认，与 `efed29c` 睡眠补丁无关）**：
  - 原 [tools/cdsp-npu/boot.sh](../../tools/cdsp-npu/boot.sh) 将 `sleep 60` 放在系统未登录阶段，且未校验 `VPU33` 是否处于空闲静默期；当用户在登录界面停留约 45–60 秒后解锁，桌面应用集中打开 `VPU33` 会话时 `sleep 60` 恰好到期拉起 CDSP PAS，导致应用侧 SMMU / PAS 并发冲突硬重启。
- **修复与验证（免重编 KC）**：
  - 加固 [tools/cdsp-npu/boot.sh](../../tools/cdsp-npu/boot.sh)（SHA-256 `e138bc17c45228627d7144ee553e30e6141e708802e04203be8098942ddee62a`）：
    1. 新增 `desktop_ready()`：必须先等到 `WindowServer`、`Dock` 均运行且 `/dev/console` 属主为真实登录用户（非空/`root`/`loginwindow`/`_windowserver`），最多等待 600 s（超时不启动 PAS）；
    2. 登录后再固定 `sleep 45` 避开解锁后 15–20 s 的桌面自启与 `VPU33` 集中拉起高峰；
    3. 新增 `wait_vpu_quiet 300 10`：要求 `debug.x1e_vpu_status` 满足 `st=20 err=0 ... sysErr=0` **且连续 10 秒整串快照（含 `enc=`/`dec=` 计数）零变化**，并复核 `desktop_ready` 与 `cdsp_pas == 0` 后才下发 `cdsp_pas=2`；`x1e-npud-launch.sh` 同步放宽等待至 600 s。
  - 更新 [tools/cdsp-npu/tests/test_boot.py](../../tools/cdsp-npu/tests/test_boot.py) 覆盖延迟 55 s 登录、登录后 VPU 活跃计数跳动阻塞、未登录/退出登录拒启等用例；`sh -n` 与 `unittest` 6/6 PASS（含 `t03/test_start.py`）。
  - 同步写入 macOS Data 卷 `/usr/local/libexec/x1e-cdsp-npu-boot.sh` 与 `/usr/local/libexec/x1e-npud-launch.sh`（`0:0 0755`），`a67aca17` KC 与 `/boot` ESP 保持不变。下一步：重启进 macOS，验证解锁后稳定进入桌面并按 `§3.12` 复测 `pd_mode=1..4`（已于 `22:21–22:25` 实测验收，见 `§3.15`）。

### 3.15 `a67aca17` + `boot.sh` 实机验收（`pd_mode=1` PASS）与 `pd_mode=2` 次核栈顶 `dc cvac` 越界保护页修复（2026-12-20 22:21–22:35，实测 + 已重编部署待复测）
- **实测现场（`a67aca17` KC，iSC 环 `seq=60` 共 3,639 行 + `/private/var/log/x1e-cdsp-npu-boot.log`）**：
  1. **`8ac4f1c` CDSP 开机守卫实机验收通过（✅ `实测` PASS）**：`22:21:21` 冷启、`22:21:59` 解锁后 `x1e-cdsp-npu-boot.sh` 正常等待登录及 VPU 静默（`x1e-npu: VPU quiet after login, starting CDSP`），拉起 CDSP 耗时 `55 ms`（`*** CDSP BRINGUP COMPLETE: cdsp_up mode=1 readyMs=55 ***` / `*** ROOT PD LISTENER LOOP ACTIVE ***` / `x1e-npu: transport ready`），无任何解锁撞车重启；
  2. **`pd_mode=1 / rpmh_mask=0x42 / max_s=20`（`suspend 1`）首次实机全通（✅ `实测` PASS）**：
     - 完整验证 `90d8045`（`msr PAN, #1` + `AMAIR_EL1`）与 `efed29c`（SBSA GWDT 控制/刷新基址对调）双修生效；
     - `suspend 1 enter -> suspend 1 woke after 20.019 s (reason=timer, polls=100)`，`[x1e-rpmh] suspend 1: flushed mask=0x42 s=11 w=11 wakers=0 disarm=1`，全外设干净恢复（`GDSC restored=0x3ff00 to=0`、`USB restored_mask=0x7`、`GPU ResumeFromSystemSleep wake=1`、`HID`、`Audio rail=0x7`、`BT 0 ms`、`NVMe ASPM 1 ms`、`Wi-Fi 23 ms (was_m3=1 radio_on=1 imsi_mask=0)`），零 Panic、零卡死；
  3. **`pd_mode=2 / rpmh_mask=0x42 / max_s=20`（`suspend 2`）卡死重启定位（❌ 停测 `pd_mode=2..3` 待新 KC 复测；iSC 100% 捕获 Panic 原文）**：
     - 进入 `suspend 2 enter (lid=1 kbd=1 tpad=1 max_s=20 poll=200 ms)` 后，次核 CPU 1 立即触发：
       `panic(cpu 1 caller 0xfffffff00a7aa7e8): Kernel data abort. at pc 0xfffffff00a105164, lr 0xfffffff00a0fe960`
       `x0=0x40000004 (X1E_PSCI_PD_CORE), sp=0xfffffffa7f058e60, x9=0xfffffffa7f059000, x10=0xfffffffa7f059040, esr=0x96000147 (CM=1, WnR=1, DFSC=0x07 L3 translation fault), far=0xfffffffa7f059000`；
     - 因 CPU 0 已处于冻结关中断与黑屏态，CPU 1 无法 halt 其余核（`error -5`），等待 `x1e-panic-wait=25` s 后重启（表现即睡眠卡死后自动重启）。
- **代码根因（[0046-x1e-deep-sleep-psci-rpmh-pdc.patch](../../patches/xnu-x1e/0046-x1e-deep-sleep-psci-rpmh-pdc.patch) 内 `osfmk/arm64/x1e_psci_pd.s`）**：
  - `_x1e_psci_pd_suspend`（`pc=0xfffffff00a105164` = `_x1e_psci_pd_suspend+0x164`，由 `_x1e_pd_idle_wait` 调用）在 `dc civac` 刷完 `ctx` 后，无条件对 `[sp & ~63, (sp & ~63) + 0x200)` 逐行执行 `dc cvac, x9`；
  - CPU 0 调用链较深，栈顶剩余空间 > `0x200` 字节因此 `pd_mode=1` 未暴露；而次核停放线程 `x1e-sleep-park`（`x1e_park_main -> x1e_park_here -> x1e_pd_idle_wait -> x1e_psci_pd_suspend`）调用栈极浅，`sp=0xfffffffa7f058e60` 距栈顶页界 `0xfffffffa7f059000` 仅 `0x1a0`（416）字节，`+0x200` 直接踩入未映射栈保护页触发 L3 翻译故障。
- **修复落盘、26C60 KC 重编验收与 ESP 部署（2026-12-20 22:31–22:35，实测 PASS）**：
  - **代码修改（`osfmk/arm64/x1e_psci_pd.s` 同步回写 `0046-x1e-deep-sleep-psci-rpmh-pdc.patch`）**：
    - 在 `_x1e_psci_pd_suspend` 栈 `dc cvac` 循环内，每次刷行前以 `at s1e1r, x9; isb; mrs x11, PAR_EL1; tbnz x11, #0, L_x1e_stack_flush_done` 校验 VA 映射有效性（与 XNU `mmu_kvtop` 同款原语，调用期 `DAIF=0xF` 关中断安全），遇栈顶未映射保护页立即止步，彻底杜绝次核/浅栈 Data Abort，同时保留跨已映射栈页的完整清理。
  - **重编产物与机器码/离线校验（`X1E_KC_PROFILE=26C60` 完整内核+KC 重编，PASS）**：
    - `0046` 补丁 `x1e_psci_pd.s` hunk（`486` 行）与构建树源码逐字节一致；
    - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`kern.uuid=6dc300de-dc82-31de-a948-19b9b5a01f2b`，`verify_26c60.py` 全绿），SHA-256 `c62ed45e26a904dd883c35df59d6cff7576a7a575dc9d0e971935183771062e2`；反汇编 `kernel-x1e-kc.macho`（`0xfffffff00a105164..0x184`）及最终 `kc-x1e.macho` 字节码确认同时包含 `at s1e1r / isb / mrs PAR_EL1 / tbnz / dc cvac`（offset `0x3101164`）、`msr PAN, #0x1`（offset `0x3102398`）及 `native pd_mode=4 unavailable/failed -> fallback to retention s2idle`（offset `0x37e058c`）；
    - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `299b93b742aa9c873a2e1b71a870f063e7b4f2e8f96e5bb6a3eaddd54a9ab1b1`；
    - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
    - `config/unixnu.toml`：`375/1023 B`，SHA-256 `9ffbdea34743758605dc2d9ff8c3ae14b4f030c85dfb8269eb8cf2de2588bbbd`；
    - 离线与宿主回归全绿：`verify_stage1.py`、`check-bootargs-len.py`（`375/1023 B`）、`test_check_bootargs_len.py`、ASan+UBSan `test_sleep_board_power`。
  - **ESP 部署验收（2026-12-20 22:34 实测 PASS）**：
    - `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 通过（备份至 `build/esp-backup/UniXNU-20261220-223422`，`SHA-256 verified`，`BootNext=0003`，`BootOrder=0003,0000,0001` 未改动）。
  - **下一步回 macOS 复测（已于 `22:40–22:55` 全阶实机验收通过，见 `§3.16`）**：直接按阶梯开盖复测 `pd_mode=2`（`rpmh_mask=0x42, max_s=20`）→ `pd_mode=3` → `pd_mode=4`（原生 `PSCI_CPU_OFF + PSCI_SYSTEM_SUSPEND`）。

### 3.16 `c62ed45e` KC `pd_mode=2 → 3 → 4` 原生深度睡眠全阶实机通关验收（2026-12-20 22:39–22:56，实测 PASS）
- **内核身份与开机基线（✅ `实测` PASS）**：
  - `kern.uuid=6DC300DE-DC82-31DE-A948-19B9B5A01F2B`（与 `c62ed45e` KC 逐字节一致），`kern.boottime=2026-12-20 22:37:34`，AC 供电 `33% -> 37%`；
  - `x1e-cdsp-npu-boot.sh` 再次稳定完成 `VPU quiet after login, starting CDSP -> transport ready`（`npud online`, `stage=11 glinkUp=1 invOk=26 invErr=0`），NVRAM（`lastGen=123 errs=0`）、EAN（`fails=0`）、Wi-Fi 5 GHz（`5180 MHz, 1729.6 Mbps, err=0`）全绿；
  - 实测前置技巧：未配 `x1e-sleep=1` 时须先读取 `machdep.x1e_rpmh_tcs` 触发 `x1e_s2idle_hw_setup()`（`psci_pd: ready=1`），再写 `sysctl -w debug.x1e_sleep_pd_mode=<N>`，否则首次直接写会返回 `value is not available`。
- **三阶连续开盖 `pmset sleepnow`（`rpmh_mask=0x42 / max_s=20`）实机结果（✅ 全阶 PASS）**：
  1. **`pd_mode=2`（22:40:29 → 22:41:15，全 12 核 `PSCI_CPU_SUSPEND` PowerDown，✅ PASS）**：
     - `machdep.x1e_sleep`：`count=1 aborts=0 last_reason=timer(5) last_ms=20201 ok=111 pd=2/111/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11)`，`psci_pd: ok=111 inl=0 den=0 err=0(0)`（100% 坐实 `b28714a` 的 `at s1e1r + PAR_EL1` 栈顶保护彻底修复次核 Data Abort）；
     - 全外设零错恢复：GPU Slumber `warm=1 fail=0 (4.464 ms)`、Wi-Fi `m3_ent=1 m3_exit=1 imsi_mask=0 (34 ms)`（醒后 `5765 MHz / 960.7 Mbps / err=0`）、DPU/eDP D3 `1/1`、GDSC `coll=0x3ff03 rest=0x3ff00 to=0`、NVMe/USB/BT/Audio 均 `1/1`；醒后 NPU 回归 `x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`。
  2. **`pd_mode=3`（22:42:05 → 22:42:50，系统级 `sys_st=0x4200c354`，✅ PASS）**：
     - `machdep.x1e_sleep`：`count=2 aborts=0 last_reason=timer(5) last_ms=20000 total_ms=40201 ok=221 ss3=99/0 pd=3/221/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11)`，`psci_pd: ok=221 inl=0 den=0 err=0(0)`（99 次系统级 PowerDown 0 失败）；
     - 全外设恢复：GPU Slumber `warm=2 fail=0 (4.610 ms)`、Wi-Fi `2/2 (32 ms, imsi_mask=0, 5180 MHz / 1297.1 Mbps)`、DPU/eDP D3 `2/2`、GDSC `2/2 to=0`、NVMe/BT/Audio `2/2`；醒后 NPU `calls=356 err=0`、`x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`（期间短时风扇 `3816 RPM / 46 °C` 实查为后台 `ReportCrashService 69%` 处理常规 `sirittsd`/`axassetsd` 日志所致，非内核异常）。
  3. **`pd_mode=4`（22:52:31 → 22:53:16，原生 `PSCI_CPU_OFF` + `PSCI_SYSTEM_SUSPEND` + PDC + QTMR，✅ PASS）**：
     - **`machdep.x1e_sleep`**：`count=3 aborts=0 last_reason=timer(5) last_ms=20029 total_ms=60230 ok=222 ss3=99/0 pd=4/222/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11) pdc=3/0x30000(0:0)`；
     - **核心硬件断电实锤（`machdep.x1e_rpmh_tcs`）**：
       - **`smem_now`：`apss(c=1,ms=19998)`**（`20,029 ms` 睡眠窗口内 **APSS 整簇硬件真实断电 `19,998 ms`，占比 `99.85%`**！）；
       - **`pdc`**：`arms=1 last_mask=0x4 wakes(lid=0,spmi=0,qtmr=1) qtmr(m=1,att=1,slices=1)`（PDC 武装与常电 QTMR 定时唤醒首次实机闭环）；
       - **`x1e-rpmh`**：`flushes=3 last=flushed(s=11,w=11,disarm=1,busy=0,amc=0,foreign=0,wakers=0)`；
     - **全栈醒后零回归验证（✅ PASS）**：
       - Wi-Fi：`sleep_ok=3 wake_ok=3 m3_ent=3 m3_exit=3 m3_fail=0 imsi_mask=0 last_wake_ms=33`，自动重连 `5765 MHz / RSSI -46 / 864.8 Mbps / err=0`；
       - CDSP / NPU：**跨整簇 APSS 断电后完全存活**——`x1e-ane-stat` `stage=11 glinkUp=1 invOk=386 invErr=0`、`npud online hmx=1 mhz=1401 vtcm=8192KB`、`calls=360 err=0`、`x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`；
       - 显示 / GPU / 外设 / 存储：DPU `pause_ok=3 resume_ok=3`、eDP D3 `d3=3 ok=3 fail=0`、Board GDSC `sleeps=3 coll=0x3ff00 rest=0x3ff00 to=0`、GPU Slumber `entries=3 wakes=3`（整簇断电后 1 次 `err=5` 冷重载 `140.9 ms` 自愈，`lock=0, gx=1`）、NVMe/BT/Audio `3/3`、NVRAM `lastGen=124 errs=0`、EAN `fails=0`、VPU33 `st=20 err=0`、EC `42 °C / 3406 RPM`。
- **附带观察到的 2 处低危细节（待后续顺手复核，不阻塞合盖长睡实测）**：
  1. `debug.x1e_usb_sleep_stats` 在第 2、3 轮睡眠后显示 `sleep_ok=3 wake_ok=1 halted_mask=0 c0(gctl=0,p2=0,p3=0)`（第 1 轮正常恢复 `wake_ok=1` 后，后两轮 `gDwc3SleepSave[i].saved` 未置位导致 `x1eUsbPostWake()` 未自增 `wake_ok`；待插 U 盘/扩展坞复核连睡 2 次后 USB 热插拔是否正常）；
  2. 33% 刚插电冷启时 `debug.x1e_audio_status` 初始自检仍带 `diag=5020000`（`paRec=0/0`，未触发播放态复位）；待离电低电压时单独播音验证 `recoverWsa884xPa()` 与 `CONFIG_2S` 恢复路径。
- **下一步动作**：
  - 当前已将 `debug.x1e_sleep_max` 复归 `0`（保持 `enable=1 / pd_mode=4 / rpmh_mask=0x42` 免改 ESP 热态），可直接做**离电真实合盖深睡（5–15 分钟或更长）→ 开盖唤醒**验证 Lid PDC 138 唤醒耗时、整机功耗压降与长时间跨深睡时钟精度（已于 `23:02–23:10` 实测完成，见 `§3.17`）；
  - 若离电合盖长睡实测通过，即可将 `x1e-sleep=1 x1e-gpu-slumber=1` 固化至 `config/unixnu.toml`（并决定是否保留 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`），合并 `exp/deep-sleep-pr29` 回 `dev` 闭环 `T06`。

### 3.17 8 分 21 秒真实离电合盖深睡验收与醒后 Wi-Fi 自动重连修复（2026-12-20 22:59–23:15，实测 PASS + Wi-Fi 补丁已入库待 Linux 重编）
- **音频自愈顺带验证（22:58，`实测` PASS）**：针对 `§3.16` 33% 刚插电冷启时 `diag=5020000` 播放 1 s 1 kHz 正弦波实测，播放态 4 颗 WSA8845 立即自清故障并全拉起输出（`amp=802f010f/802f020f`、`diag=50000b0/50000b0/50000b0/50000b0`、DMIC `mn=18 -> 149`），播毕归零 `diag=5000000`。
- **8 分 21.6 秒真实离电合盖深睡 → 开盖唤醒实机数据（`23:02:23 -> 23:10:46`，`实测` PASS）**：
  - **`pmset -g log` 精准时间线**：
    - `23:02:23`：`Entering Sleep state due to 'Clamshell Sleep': Using Batt (Charge:39%) 503 secs`；
    - `23:10:46`：`Wake from Invalid [CDNVA] : due to x1e.lid/User Using BATT (Charge:38%)`，**`WakeTime: 0.214 sec`**（214 ms 瞬亮，略快于上游同机型文档 `0.225 s`）；
    - 注：唤醒后 `23:11:13` 接入 AC 充电（`3002 mAh / 38%`），因此本次仅记录到整机掉电 `<= 1%`；如需精确计算亚瓦级纯离电深睡功耗（mWh / W），下次长睡开盖后**先不插电**读取 `ioreg -rn AppleSmartBattery` 再插电。
  - **Qualcomm 硬件断电与 PDC/QTMR 多切片实锤（`machdep.x1e_sleep` & `machdep.x1e_rpmh_tcs`）**：
    - `machdep.x1e_sleep`：`count=4 aborts=0 last_reason=lid(3) last_ms=501629 total_ms=561859 ok=239 pd=4/239/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11) pdc=3/0x30000(1:0)`；
    - **`smem_now`**：`apss` 由睡前 `(c=1, ms=19998)` 增至 **`(c=18, ms=521123)`**（增量 **`Δc=17` 次、`Δms=501,125 ms`**），**APSS 整簇硬件真实断电占比 = `501,125 / 501,629 = 99.90%`**；
    - **`pdc`**：`arms=2 last_mask=0x7 wakes(lid=1,spmi=0,qtmr=17) last_lid(arm=0x4,dis=0xc,bk=0x400,tlmm=0x72,pend=0) qtmr(m=1,att=1,slices=17)`——完整跑通 **17 轮 30 s 常电 QTMR 喂狗切片**（跨 45 s SBSA GWDT 阈值零复位、零误醒）与 **Lid PDC 138 开盖硬中断秒醒**；
    - **跨长睡时钟精度**：`sntp time.apple.com` 实测偏移 **`-0.032810 +/- 0.395323 s`**（误差 ~33 ms，验证 `19.2 MHz -> 24 MHz` 补偿精准无 20% 偏慢）；
    - **全栈醒后零回归**：CDSP NPU 跨 8 分 21 秒整簇断电后完全存活（`npud online`、`invOk=390 invErr=0`、`calls=364 err=0`、`HMX_GEMM_W8A8_VERIFY rc=0 max_err=0.000756`）；DPU/eDP D3 `4/4`、Board GDSC `4/4 to=0`、NVMe/BT/Audio `4/4` 全绿；GPU Slumber `entries=6 wakes=6 lock=0`（注：本次含 `fail=17(pu=16,ring=1)` 冷重载兜底恢复，待后续顺手核查是否与整簇断电后初次唤醒有关）。
- **暴露缺陷与 100% 根因定位 — 醒后 Wi-Fi 不自动重连（`实测` + 日志实锤 + 代码修复已入库）**：
  - **现象**：`23:10:46` 开盖醒来后 22 秒内 Wi-Fi 未自动连回，直到 `23:11:08.387` 用户手动点击菜单后才在 `5 ms` 内连上（`115 ms` 拿 DHCP）。
  - **Unified Log + `debug.x1e_wifi_a80211_log` 证据链**：
    1. `23:10:45.795`（早醒瞬间、`X1EWifi::setPowerState(kOn)` 尚未完成 `nw_wifi_power(1)`）：`airportd` 查询 `GET POWER` 命中 `X1EApple80211.cpp:1260`（`st.state == NW_STA_OFF` 返回 `0`），以 `error=(82 'WiFi interface is OFF'), reason=WiFiOff` 终止本次 Auto-Join；
    2. `33 ms` 后 `setPowerState(kOn)` 恢复 MHI M3 → M0 并调用 `nw_wifi_power(1)`，但**未向 `X1EApple80211` / `airportd` 发送任何 `kEvLinkChanged(down)` 或 `kEvPowerChanged` 事件**（`debug.x1e_wifi_a80211_log` 在 `1432.931` 唤醒至 `1455.291` 手动点击期间 0 条事件）；
    3. `23:10:46.393` `airportd` 仅收到 `awdl0` 上线并因 `Request exceeds configured throttle interval` 退避至 **`481402 ms`（8 分钟后）重试**。
  - **修复落盘（[X1EApple80211.cpp](../../tools/stage1-kc/native-wifi/X1EApple80211.cpp)、[X1EWifi.cpp](../../tools/stage1-kc/native-wifi/X1EWifi.cpp)）**：
    1. `X1EWifi::setPowerState(kOn)` 射频就绪等待收严为 `!nw_wifi_teardown_pending() && st.state != NW_STA_OFF && st.state != 0xffffffffu`（消除提前跳出竞态）；
    2. 新增 `x1e_a80211_post_wake()` 并在 `setPowerState(kOn)` 完成 `gWifiSuspended=0` 且 `radioStarted` 后调用：重置残留关联状态并发送 `post_link_down(true, 1)` + `post_event(kEvPowerChanged, nullptr, 0)`，立刻清除早醒 `WiFiOff` 状态并触发 `airportd` 秒级 Auto-Join。
- **下一步动作（切 Linux 一趟闭环 — 已于 `23:25–23:28` 完成重编、固化与 ESP 部署，见 `§3.18`）**：
  1. Linux 侧拉取 `6769330` / `5c9ba72`，加固 Wi-Fi 醒后自动重连路径并执行 `KC_ONLY=1` 重编 `26C60` KC；
  2. 在 `config/unixnu.toml` 固化 `x1e-sleep=1 x1e-gpu-slumber=1` 并部署 `/boot` ESP；
  3. 回 macOS 复测“冷启默认深睡 → 合盖深睡 → 开盖 0.2 s 秒亮 → Wi-Fi 自动重连 + 纯离电功耗精确读数”，通过后合并 `exp/deep-sleep-pr29` 回 `dev` 闭环 `T06`。

### 3.18 Wi-Fi 醒后自动重连加固、`x1e-sleep=1` 固化重编与 ESP 部署（2026-12-20 23:25–23:28，离线+ESP 部署 PASS，待 macOS 复测）
- **Wi-Fi 醒后自动重连补丁审查与两处边界加固（基于 `5c9ba72`，`实测` 编译与离线验收 PASS）**：
  1. [X1EApple80211.cpp](../../tools/stage1-kc/native-wifi/X1EApple80211.cpp) `x1e_a80211_post_wake()`：在重置关联状态并发送 `post_link_down(true, 1)` + `post_event(kEvPowerChanged, nullptr, 0)` 的基础上，补齐清零跨睡可能残留的 `gJoinPending`（若睡前存在在途关联则补发 `post_association_result()` 防 `airportd` 挂等）、`gScanning`、`gScanCursor`、`gBoardJoin` 以及 `gLastUnassocAirScanMs`（消除短睡醒来后被 AWDL 后台扫描时间戳节流的风险）；
  2. [X1EWifi.cpp](../../tools/stage1-kc/native-wifi/X1EWifi.cpp) `X1EWifi::setPowerState(kOn)`：调整唤醒事件顺序为先清 `gWifiSuspended=0` 并触发 `en0` 的 `x1e_a80211_post_wake()`，再调用 `x1e_wifi_awdl_radio_power(1)` 拉起 `awdl0`，避免 `awdl0` 先发 `POWER_CHANGED` 导致 `airportd` 提前命中 `Request exceeds configured throttle interval`。
- **深度睡眠启动参数固化（[config/unixnu.toml](../../config/unixnu.toml)）**：
  - 在唯一 `macOS 27` 启动项中固化 `x1e-sleep=1 x1e-gpu-slumber=1`（继续保留 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`，紧急回退仍可通过 `x1e-sleep=0` 或 `x1e-sleep-pd=0 x1e-sleep-rpmh-mask=0 x1e-sleep-pdc=0` 接管）；
  - `check-bootargs-len.py` 实测 **`405 / 1023 B`**（远低于 DarwinBoot `1023 B` 硬上限）。
- **26C60 KC 重编产物与离线校验（`X1E_KC_PROFILE=26C60 KC_ONLY=1`，29 s，PASS）**：
  - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`kern.uuid=6dc300de-dc82-31de-a948-19b9b5a01f2b`，`verify_26c60.py` 全绿），SHA-256 `3fd40792c4309c3286fe3b6d61360344783212e4ebe09b92ca3c75b382dbed16`；二进制扫描确认 `a80211: post_wake link_down + power_changed posted`（offset `0x369a29`）与 `native pd_mode=4 unavailable/failed -> fallback to retention s2idle`（offset `0x37e058c`）均完整落盘；
  - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `c6a836a720c32d0bf4894e45449fb580442f09573fcee7d694e3a3dfa5444fd1`；
  - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
  - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
  - `config/unixnu.toml`：`405 / 1023 B`，SHA-256 `c3aaa207ed290c53a65cbe926675618b35c4559fc3aed589801b7c2e5f40d645`；
  - 离线与宿主回归全绿：`verify_stage1.py --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt`、`check-bootargs-len.py`（`405/1023 B`）、`test_check_bootargs_len.py`、`tools/macos`（11/11）、ASan+UBSan `test_sleep_board_power`。
- **ESP 部署验收（2026-12-20 23:27 实测 PASS）**：
  - `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 通过（门禁 `405/1023 bytes`，ESP 需求 `95 MiB` / 空余 `1776 MiB`，备份至 `build/esp-backup/UniXNU-20261220-232736`，`SHA-256 verified`，`BootNext=0003`，`BootOrder=0003,0000,0001` 未改动）。
- **下一步回 macOS 复测（已于 `23:39–23:41` 实机验收通过，见 `§3.19`）**：
  1. ✅ 重启自动走 `BootNext=0003` 进 macOS，核对 `machdep.x1e_sleep` 冷启默认即 `enable=1 pd=4/... rpmh=0x42 pdc=3`；
  2. ✅ 免手点实测固化 `pd_mode=4` 深睡唤醒，确认 `debug.x1e_wifi_a80211_log` 出现 `a80211: post_wake link_down + power_changed posted` 且 Wi-Fi 在 **`3.33 s`** 内自动连回并获 IPv4；
  3. ⏳ （可选）如需精确纯离电亚瓦级功耗数值，可补做一次离电合盖长睡（醒后先不插电读 `ioreg -rn AppleSmartBattery`）；功能侧已全部达标，可随时将 `exp/deep-sleep-pr29` 合并回 `dev` 闭环 `T06`。

### 3.19 `3fd40792`（`969a42f`）固化 `x1e-sleep=1` 冷启与 Wi-Fi 醒后秒级自动重连实机验收（2026-12-20 23:39–23:41，实测 PASS）
- **固化启动参数与冷启零回归（✅ `实测` PASS）**：
  - `kern.boottime=2026-12-20 23:33:13`、`kern.uuid=6DC300DE-DC82-31DE-A948-19B9B5A01F2B`；
  - `kern.bootargs` 已默认含 `x1e-sleep=1 x1e-gpu-slumber=1`（`405/1023 B`），冷启无需任何手动 `sysctl` 即完成硬件探通并武装 `machdep.x1e_sleep: enable=1 pd=4/0/0/0/0(0) err=0(0) rpmh=0x42/flushed(0/0) pdc=3/0x30000(0:0)`；
  - 全子系统冷启绿灯：GPU Slumber `entries=1 wakes=1 warm=1 fail=0 (4.216 ms)`、Audio 4× WSA8845 `diag=5000000/5000000/5000000/5000000 vphx=3/3/3/3 paRec=0/0`、CDSP NPU `stage=11 glinkUp=1 npud online calls=5 err=0`、Wi-Fi 5 GHz `5765 MHz err=0`、NVRAM `lastGen=128 errs=0`、EAN `fails=0`、VPU33 `st=20 err=0`。
- **免手点 `pd_mode=4` 深睡唤醒与 Wi-Fi 自动重连实机验收（`23:39:46 -> 23:40:13`，`max_s=20` 后复归 `0`，✅ `实测` PASS）**：
  - **硬件断电与唤醒**：`machdep.x1e_sleep` `count=1 aborts=0 last_reason=timer(5) last_ms=20021 ok=1 pd=4/1/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11)`；`smem_now` **`apss(c=1,ms=19998)`**（`99.89%` APSS 整簇断电）；`pdc` `arms=1 wakes(qtmr=1) qtmr(slices=1)`；`WakeTime: 0.358 sec`；
  - **Wi-Fi 醒后自动重连实锤（零手动点击）**：
    - `debug.x1e_wifi_sleep_stats`：`sleep_ok=1 wake_ok=1 m3_ent=1 m3_exit=1 imsi_mask=0 last_wake_ms=32`；
    - `debug.x1e_wifi_a80211_log` 精确时间线：
      - `403.897`：`event 4 (32 B)` + `event 1 (0 B)` + **`a80211: post_wake link_down + power_changed posted`**；
      - `405.854`（`+1.96 s`）：`airportd` 自动发起 `join request`；
      - `407.226`（`+3.33 s`）：关联完成并拉起 `en0` 链路与 IPv4 DHCP（`T+1s` 探针直接命中 `station: stage=4 state=6 freq=5765 err=0` 且 `cloudd` 于 `23:40:17` 自动恢复云同步）；
  - **全外设与 NPU 醒后全绿**：DPU/eDP D3 `1/1`、Board GDSC `1/1 (coll=0x3ff03 rest=0x3ff00 to=0)`、NVMe/USB/BT/Audio 全部 `1/1`（USB `c0(gctl=0x101005,p2=0x102400,p3=0xb081402)` 正常恢复）、GPU Slumber `2/2`、`x1e_npu_bench --w8a8-small` `HMX_GEMM_W8A8_VERIFY 64x32x32 rc=0 max_err=0.000756`。
- **闭环结论**：`T06`（PR #29 原生深度睡眠移植 + 固化 ESP + 醒后 Wi-Fi 秒级自动重连）**功能验收已全部达标**，随时可合并 `exp/deep-sleep-pr29` 回 `dev` 并归档闭环。

### 3.20 `3fd40792` 固化版 18 分 14 秒纯离电合盖深睡实测（2026-12-20 23:54 – 2026-12-21 00:14，实测 PASS）
- **睡前基线（`23:54:47`，拔掉 65W 快充后约 20 s 采样，`实测`）**：
  - `Battery Power`、`79%`、`AppleRawCurrentCapacity=6046 / 7626 mAh`、`Voltage=8143 mV`（换算真实 EC 电量 `6046 × 8.143 ≈ 49,233 mWh` / `49.23 Wh`，按 `DesignCapacity × V = 70.00 Wh` 标定）、电池温度 `30.83 °C`、`apss(c=1, ms=19998)`、`pdc(wakes lid=0 / qtmr=1, slices=1)`。
- **真实深睡与开盖唤醒（`23:55:28 -> 00:13:44`，`实测` PASS）**：
  - `pmset -g log`：`Clamshell Sleep Using Batt (Charge:79%) 1096 secs` → `Wake due to x1e.lid/User Using BATT (Charge:77%)`，**`WakeTime: 0.203 sec`**（203 ms 开盖瞬亮）；
  - `machdep.x1e_sleep`：`count=2 aborts=0 last_reason=lid(3) last_ms=1093554 (18m13.55s) ok=38 pd=4/38/0/0/0(0) err=0(0) rpmh=0x42/flushed(11/11)`；
  - **`smem_now`**：`apss` 由 `(c=1, ms=19998)` 增至 **`(c=38, ms=1112357)`**（增量 `Δc=37` 次、`Δms=1,092,359 ms`），**APSS 整簇硬件真实断电占比 = `99.89%`**；
  - **`pdc`**：`wakes(lid=1, spmi=0, qtmr=37)`、`qtmr(slices=37)`（36 轮完整 30 s QTMR 切片 + Lid PDC 138 唤醒，零误醒零报错）；
  - **醒后 Wi-Fi 免手点自动重连**：`21 ms` 退 MHI M3，`debug.x1e_wifi_a80211_log` 显示 `1321.392 post_wake -> 1322.875 join request -> 1323.164 en0 link UP`（**`1.772 s` 全自动连回 `648.5 Mbps`**）；
  - **跨长睡时钟精度与热力学**：`sntp time.apple.com` 偏差仅 **`-0.004808 s`**（**-4.8 ms**）；机身冷却至 **`41 °C / 0 RPM`**（风扇停转），电池降温 **`30.83 °C -> 30.42 °C`（`-0.41 °C`）**；CDSP NPU（`W8A8 rc=0`）与全部外设零回归。
- **纯离电电量读数与分析（`实测` + `推断`）**：
  - `00:14:05` 未插电采样：`77%`、`5967 / 7776 mAh`、`Voltage=7986 mV`（真实 EC 电量 `5967 × 7.986 ≈ 47,652 mWh` / `47.65 Wh`），全程 `19m18s`（含睡前 41 s + 醒后 21 s 约 `62 s` 亮屏）表观掉电 **`79 mAh` / `1,580 mWh`（`-2%`）**；
  - 表观均值高于上游 `~0.6–0.8 W`，主要两项混杂因素（`推断`）：① 睡前采样仅在拔掉 65W 快充 **20 s 后**抓取，表面虚电压（`8143 mV -> 7986 mV`，降 `-157 mV`）回落会导致 EC 电量计在静置前 10–15 分钟自校准扣减约 `1–1.5%`（佐证：电池反而降温 `-0.41 °C`、SoC 降至 `41 °C / 0 RPM`）；② 本机常驻 `x1e-npud` 使 `cdsp(c=10, ms=1234)` 睡眠期间未递增，若后续整晚/≥2 小时离电长睡（拔电静置 ≥10 分钟后再合盖）功耗仍偏高，可重点对比停用/睡眠 CDSP 前后的纯深睡瓦数。

---

## 4. 关联生态小工具（待补充仓库地址）
- 用户提及 PR #29 作者 `iicto` 另开源了一款类似本机 `X1EHud` / `x1e-ane-stat` 的状态监控小工具；因本机直连 GitHub HTTPS 超时且 PR #29 刚发布搜索引擎尚未收录，待用户提供仓库名或 SSH 地址后拉取评估。
