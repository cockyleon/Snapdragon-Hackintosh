---
id: B01
title: S2Idle 阶段 2–4 深度睡眠（WillSleep 驱动协调器卡死排查）
status: backlog
priority: P3
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp
  - tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h
  - tools/stage1-kc/native-input/SnapI2CHID/bus.cpp
  - patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch
updated: 2026-12-19
---

# B01：S2Idle 阶段 2–4 深度睡眠（已停测 · 长线修复）

> **当前策略**：原早期 S2Idle 阶段 2 方案已停测；**2026-12-20 上游 PR #29（`iicto`）已发布同机型整晚实测 0.53–0.81 W 的原生深度睡眠实现**，后续睡眠工作已转由活跃任务 **[T06](../todo/06-deep-sleep-pr29-iicto.md)** 评估移植，不再推进旧版阶段 2–4 路径。不要重跑旧版 `S2Idle-*.command` 脚本。

---

## 1. 阶段进展总览
- **阶段 1（客户端睡前/醒后通知 + 醒后 Wi-Fi 保活）**：✅ **实机通过**（2026-12-19，KC `58cf901e337c`）
  - 已修复 arm64e PAC 下 `IOService::PMinit()` 漏设 `fPCDFunctionOverride`（`46af91d`）以及唤醒冗余 `power set 1` 拆断 Wi-Fi + `ath12k_regd_update_chan_list_work()` 单执行器 20 秒死锁（`6d4cf84`）。
  - 实测 `count=1 aborts=0 last_stage=1 last_reason=clients(7) missing=0`，GPU 零下电，醒后命中 `already on, state 6; keeping link`，`en0` IP 全程未变，全部外设正常。
- **阶段 2（TLMM GPIO 读取）**：❌ **实机卡死触发看门狗 Panic**（2026-12-19，KC `58cf901e337c`）
  - 未进入 `x1e_s2idle_enter(2)` 或 TLMM GPIO 读取，即卡死在 `WillSleep` 驱动协调器，随后触发 `panic(cpu 11 ...): Sleep/Wake hang detected @IOPMrootDomain.cpp:13536`。
- **阶段 3 / 4（副核暂停、定时唤醒、SPMI/GWDT、合盖待机功耗）**：⏸️ 未进入实测。

---

## 2. 阶段 2 卡死实测证据与嫌疑点
- **实测最后检查点（iSC 日志第 2542–2544 行）**：
  - `10:02:45.7` 出现 `PM response took 28011 ms (113, powerd)`（阶段 1 仅 ~1.5 s）；
  - 依次打印 `step=will-sleep-priority` → `[x1e-nvme] WillSleep flush rc=0` → `[x1e-sleep] Driver PreSleep coordinator entering`；
  - 此后再未出现 `[x1e-gpu] PrepareForSystemSleep`、`clients-down`、`tlmm` 或 `tlmm-only`，未返回 `acknowledgeSleepWakeNotification()`。
- **45 s 超时快照**：`count` 仍为 `1`；GPU `entries: 1 -> 4`（`slumber=0 gx=1`）；Wi-Fi `state=6` 但网关 ping 100% 丢包。
- **推断嫌疑点（无子检查点前无法 100% 二选一）**：
  1. **首要嫌疑：`x1eGpuPrepareForSystemSleep()`**（`X1EAdrenoCp.cpp:3033`）：`X1EGpuSlumberPolicy.h:48` 的 `holdGxForClientTest(enabled, stage)` 写死为 `enabled && stage == 1u`，阶段 2 是首次在 `WillSleep` 走 `x1eGpuFlushPendingTlb()` → `IOLockLock(gCp.lock)` → `enterSlumberLocked(true)`，若卡在置 `gCp.slumbering = true` 之前与快照完全吻合；
  2. **次要嫌疑：`SnapI2CHIDBus::preSleepAll()`**（`SnapI2CHID/bus.cpp:377`）：不能完全排除 `fGate->runAction(gatedPreSleep)` 或 `gGeniBusLock` 偶发阻塞。

---

## 3. 后续重启本项目时的第一步计划
1. 在 `X1EGopDisplay.cpp` `x1eSystemSleepWakeHandler()` 中为 `hidPreSleepFn` / `gpuPreSleepFn` / `x1eCpuFreqSetAllClustersKhz` 前后补齐 `x1e_sleep_checkpoint()`，并在 `x1eGpuPrepareForSystemSleep()` 内细化 `gCp.lock` / `enterSlumberLocked` / `x1eGmuPowerDownToSlumber` 检查点；
2. 扩展 `holdGxForClientTest()` 覆盖 `stage <= 2`，将 **TLMM GPIO 读取验收** 与 **GPU Sleep Slumber 坍缩验收** 解耦；
3. 同步排查 `PM response took 28011 ms (113, powerd)` 与阶段 2 超时窗口内 `ping` 丢包原因；
4. 修正诊断脚本读取 `debug.x1e_wifi_stats`（改为 `sysctl -b ... | tr -d '\0'`），再按阶段 2 → 3 → 4 逐级实测。
5. 详细历史时间线与各版 KC 检验值见归档 `docs-dev/archive/VERIFY-DEV-20261215-1219.md` 第 28–33 章。
