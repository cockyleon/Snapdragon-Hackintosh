---
id: T06
title: 上游 PR #29（iicto 原生深度睡眠 PSCI_SYSTEM_SUSPEND + RPMh DRV2 + PDC）移植评估与实测
status: todo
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

1. **XNU 补丁序列冲突**：
   - `dev` 已有早期 `0038-x1e-s2idle-system-sleep.patch`、`0043-x1e-enable-nullfs.patch`、`0044-x1e-dev-no-assertions.patch`；
   - PR #29 引入 `0045-x1e-deep-sleep-psci-rpmh-pdc.patch`（7,134 行），须先确认其与 `0038` 是替代关系还是增量关系，避免与 `0038` / `T05` 的 `mockfs` 补丁撞号或重复打补丁（需完整重编 XNU 内核）。
2. **GPU GMU Slumber（`X1EAdrenoCp.cpp` / `X1EAdrenoGmu.cpp`）**：
   - 必须完整保留 `dev` `9a8a522` 的开机 `hasUserActivity` 门控、`ensureGxMmioReady()` 与“严禁 GX 带电复位 CM3”修复，防止回归 11:41 卡 `X1EBacklight` 死锁；同时保留 `preempt=1` / `xring_sync=1` 零闪烁配置。
3. **Wi-Fi（`X1EWifi.cpp` + `Ath12kWifi-x1e-m3-sleep.patch`）**：
   - 必须保留 `dev` 已毕业的开机 `ENETDOWN` 修复（`34df2c3`）、定向快连（`66c2676`）、802.1X 企业网（`85e6406`/`217223b`）与 `awdl_dp_mode=0`（`4f9a05c`）。
4. **NVMe（`X1ENVMeBlock.cpp`）**：
   - 必须严守 **480 KiB klog 日志环** + 双 Bank NVMe NVRAM（`+960..+1023`）边界，防止 PR #29 恢复上游 512 KiB 日志环覆盖本机 NVRAM。
5. **EC / 电池 / 音频 / 蓝牙 / USB / 摄像头 / CDSP NPU**：
   - 保留 `dev` 的 `X1EBattery` 充电上限、EC 风扇 I2C5 自愈、GPIO 71 合盖防误触、`X1EBluetooth` BT 5.0 扩展广播、CDSP `apps_mem` ABI v2 + IPCC IRQ + `coherent=1`；
   - 额外留意 PR #29 在睡眠前/醒后是否影响 CDSP PAS / `x1e-npud` 会话（需实机测一次“合盖深睡 → 开盖唤醒 → `x1e-ane-stat` / `x1e_npu_bench`”回归）。
6. **BIOS 与启动参数检查**：
   - 上游注明测试时 BIOS 设为 `Flip to Boot = Disabled`；
   - `config/unixnu.toml` 新增 `x1e-sleep=1 x1e-gpu-slumber=1` 后须确保总长度仍远低于 **1023 字节**上限（当前 ~340 B，裕量充足）。

---

## 3. 关联生态小工具（待补充仓库地址）
- 用户提及 PR #29 作者 `iicto` 另开源了一款类似本机 `X1EHud` / `x1e-ane-stat` 的状态监控小工具；因本机直连 GitHub HTTPS 超时且 PR #29 刚发布搜索引擎尚未收录，待用户提供仓库名或 SSH 地址后拉取评估。
