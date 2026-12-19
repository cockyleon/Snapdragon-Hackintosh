# 已毕业：CPU 调频 / EC 风扇 / 温控 / 自动亮度 / 合盖 / 电池与 AppleSMC

> **覆盖模块**：`X1ECpuFreqPolicy`、`X1EYogaEC`、`X1EFastRpc*`、`X1ESensors`、`X1EAmbientLight`、`X1EClamshellPolicy` / `x1e-lidd`、`X1EBattery`、`X1EAppleSmc`

---

## 1. CPU `schedutil (gov=4)` 与静止光标去误唤醒
- **关键提交**：`1579127`、`4653942`、`f8bad14`
- **已落地机制**：频率无关 `gov=4`（含 710 MHz–1.44 GHz 低频逃逸、6 ms 活跃轮询、120 ms 副簇 1.44 GHz 温和 HID 辅助），修复静止光标刷新误续期 `inputActive`。
- **实测结论**：空载三集群稳定回落 `710.4 MHz`（温度 `55.5°C → 44.8–46.4°C`，风扇 `3800 → 2785 RPM`），Geekbench 7 CPU 单/多核（`2,045 / 13,775`）与 `gov=3` 持平略优，已设为开机默认。

---

## 2. EC 风扇读数（GENI I2C5 总线自愈）
- **关键提交**：`e61e2b9`
- **已落地机制**：修正 GENI `kCtrlCancel` 与 IRQ 位定义，新增 `I2C_STOP_ON_BUS` 释放被 `STOP_STRETCH` 锁住的总线 + RX FIFO 排空 + 瞬态重试。
- **实测结论**：`debug.x1e_ec_fan` 长期稳定返回真实转速（`2785–4211 RPM`），彻底消除 `-4`（`irq=0x20000002`）卡死。

---

## 3. 自动亮度与原彩显示（FastRPC + QMI_SNS + `tcs3408`）
- **关键提交**：`3985f14`、`821e43b`、`0365484`、`63bc865`、`36122d6`
- **已落地机制**：
  - 修复 `apps_std_fread` 尾随 `out_lens[1]`、`is_eof=0` 语义与 `isPersistPath()` 路径归一，扩大 RAM 文件上限至 256 KiB；
  - 针对 `qcadsp8380.mbn` `sns_secure_file_service_init` 仅扫前 10 行查找 `output=` 的限制，将 `file=output=/config=/input=` 置顶至第 1–3 行并在 VFS 自动兜底拦截旧配置；
  - 默认 `x1e-als-auto=1` 开机自动拉起。
- **实测结论**：开机零手动 `sysctl` 即可 `calls=3210 ok=656 wr=533 ram=294 err=0`，`ams AG tcs3408` 上线并驱动 `CoreBrightness → X1EBacklight` 实时自动调光。

---

## 4. 合盖息屏、开盖亮屏与防误触
- **关键提交**：`0b98456`、`4653942`、`aa75a99`、`59fb773`、`b785c48`
- **已落地机制**：
  - 初始化解除主板与 GPIO 92 物理短接的 **TLMM GPIO 71**（`0x0F147000`）强拉高（`func=0, pull-up, OE=0`），`debug.x1e_lid_open` 准确响应合盖 `1↔0`；
  - 物理合盖防误触与 `gX1EClamshellEnable` 解耦，默认通过 `x1e-lidd`（优先读 `debug.x1e_clamshell`）实现纯黑息屏/开盖亮屏，同时内核屏蔽合盖期键鼠/触屏误唤醒；
  - 合入上游 `PR #17`（`SnapI2CHID` 无环锁序 `WL_i -> L_hid -> gGeniBusLock`），彻底消除 Caps Lock LED ABBA 死锁。

---

## 5. 电池健康、充电上限控制与 `AppleSMC type-0/1`
- **关键提交**：`4653942`、`a05a538`、`126e16d`、`6a75abb`、`7736c33`、`cd6a786`、`96b8969`、`a75de84`
- **已落地机制**：
  - 采用上游完整 `X1EBattery.h` + `X1EAppleSmc.h`（保留我们 `x1eBattTimerCb()` 的 `shared->systemSleeping` 睡眠期停轮询守卫），配合开机守护 `/Library/LaunchDaemons/com.x1e.smc-enable.plist`；
  - 补齐 `build_x1e_adt.py` CHRP `system` 分区（2048 B）+ `ArmDTPlatform::excludeList("('options')")` 解除空壳 `IOPlatformDevice` 对 `IODeviceTree:/options` 的遮蔽，使 `powerd` 正常写 `battery-health`；
  - 合入上游 `1fd0881` `AppleSMC type-0/1` 协议拆分（`X1EAppleSmcProto.h` + `test_apple_smc.cpp`），放行 `type=0` 客户端。
- **实测结论**：
  - `system_profiler SPPowerDataType`：`Condition: Normal`、`Maximum Capacity: 94%`、`Cycle Count: 64`；
  - `sudo sysctl -w debug.x1e_batt_limit=100`（或 `80`）可实时切换充电上限；
  - `IOServiceOpen(type=0/1)` 均返回 `kr=0x0`、`type=2` 返回 `0xe00002c7`，`thermalmonitord` 开机后 `type=0` 被拒刷屏彻底消失。
