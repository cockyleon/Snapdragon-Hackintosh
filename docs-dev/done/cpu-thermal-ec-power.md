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
- **2026-12-21 原彩色温偏紫与来回跳排查修复（✅ `428d4f5a` KC 实机验收全绿 PASS）**：
  - **现象与根因（`实测` + `源码核实`）**：
    1. **暗光偏紫/品红**：`tcs3408` 在暗光（`< 20 lux`，实测 `13.1 lux`）上报偏品红坐标 `xy=(0.3092, 0.3198)`（`y` 低于 D65 `-0.0092`），导致 `CoreBrightness` 下发偏冷偏紫 PCC 矩阵；
    2. **色温来回跳**：`tcs3408` 的 `ambient_light`（port 19）与 `color`（port 20）异步独立上报，单帧瞬态校准在 `15–60 lux` 过渡区（如人影、手部遮挡、黑白窗口切换反光导致照度小幅波动）会直接线性拉动 `(x, y)`，且无时间滤波与死区滞回，导致 `CoreBrightness` 反复反向重起色温渐变；
    3. **高频唤醒**：原始 `10 Hz` 流持续唤醒 `corebrightnessd`。
  - **已合入修复**（[X1ESensors.h](../../tools/stage1-kc/native-display/X1ESensors.h) + [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp) + [test_fastrpc_sensors.cpp](../../tools/stage1-kc/native-display/test_fastrpc_sensors.cpp)）：
    1. **`calibrateAlsColor()` 日光轨迹投影 + 低照度回 D65**：纯整数 CIE 日光轨迹 `daylightLocusY10k()` 将 `y` 钳制在 `y_D(x) ± 0.0025` 内、`x` 限制在 `[0.3050, 0.4450]`（`~2900–7000 K`）；照度 `<= 15 lux` 回 D65 `(0.3127, 3290) / 6500 K`，`15–60 lux` 线性过渡；
    2. **`AlsStabilizer` 时域抗抖与死区滞回（根治色温来回跳）**：先对 `lux` 做轻度 Q8 EMA（`τ=600 ms`）再送入 `calibrateAlsColor()`，再对校准后 `(x, y)` 做慢速 Q8 时间加权 EMA（`τ=6000 ms`，单步 `dt <= 2000 ms`），并设置色度死区（`|Δx| < 45` 且 `|Δy| < 35`，约 `100–130 K`）——死区内锁死已提交的 `(x, y, cct)`（即使亮度更新也不抖动白点），真正换光源时单调平滑收敛无过冲；
    3. **智能节流与热切开关**：照度突变 `>= 20%` 最快 `250 ms`、中等变化/色度提交 `1000 ms`、稳态心跳 `3000 ms`（削减 `96.7%` `corebrightnessd` 唤醒）；`debug.x1e_als_cal` 默认 `1`（切 `0` 可实时退回原始透传对比并重置滤波器）。
  - **宿主单测（`实测` PASS）**：Linux **ASan + UBSan** `test_fastrpc_sensors.cpp` 全绿通过（新增 `13 <-> 55 lux` 交替阴影/反光 10 s 零跳变 + 18 s 暖光单调无过冲收敛用例）。
  - **实机验收（`2026-12-21 13:13`，`实测` PASS）**：`debug.x1e_als_cal=1` 开机生效；原始 `tcs3408` `colEv=1217` 次事件（`cv=[19.90, 6670.00, 0.31, 0.32]`）经抗抖稳定器与节流后仅向 HID 投递 **`reports=81` 次（削减 `93.3%` 唤醒，2 s 稳态 `81 -> 81` 零无效上报）**；输出白点校准至 **`xy=(0.3173, 0.3323) / 6241 K`**（紧贴日光轨迹，零品红偏移），DPU PCC 矩阵由发紫的 `R=0.990/G=0.988/B=0.998` 修正为自然暖白 `R=0.989/G=0.981/B=0.966`（且对比 `upstream/main` `c0d3d98` 确认上游亦未做校准与抗抖，属硬件原始输出特性）。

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

---

## 6. 原生深度睡眠（PR #29：`PSCI_SYSTEM_SUSPEND` + RPMh DRV2 + PDC / QTMR）
- **关键提交**：`c534c38`、`90d8045`、`efed29c`、`b28714a`、`969a42f`（完整排查与阶梯实测归档见 [T06-deep-sleep-pr29-iicto-20261220.md](../archive/T06-deep-sleep-pr29-iicto-20261220.md)）
- **已落地机制**：
  - 移植上游 PR #29（`0046-x1e-deep-sleep-psci-rpmh-pdc.patch` + `ArmCpu-x1e-deep-sleep.patch` + `X1EBoardPower.h` + `X1EPowerContract.h` + `X1EEdpLink.h` + `x1e_nvme_pm_policy.h`），接入全驱动 `IOPower` 树（DPU 停扫描 + eDP D3/D0、GPU Slumber、GCC 18 组 GDSC 门控、NVMe PS4 + ASPM L1/L1SS、USB DWC3、Wi-Fi MHI M3、BT、Audio、HID）；
  - 本机实测补齐四项关键内核/跳板加固：① `_x1e_psci_pd_resume` 恢复 `AMAIR_EL1` 与 `FEAT_PAN`（`msr PAN, #1`，消除 `pd_mode=1` `pcb.c:507` Panic）；② 对调 SBSA GWDT 控制帧 `0x1C840000` 与刷新帧 `0x1C850000` 基址（核对本机 Linux DT，使 45 s WS0 / 90 s WS1 真实生效）；③ `pd_mode=4` 失败回退收口为纯 Retention s2idle；④ `_x1e_psci_pd_suspend` 栈 `dc cvac` 循环加 `at s1e1r + PAR_EL1` 合法性保护，根治 `pd_mode=2` 次核浅栈踩保护页 Data Abort；
  - `config/unixnu.toml` 已固化 `x1e-sleep=1 x1e-gpu-slumber=1`（保留 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`，总长 **`405 / 1023 B`**，KC `3fd40792`）；BIOS `Flip to Boot` 确认为 `Disabled`。
- **实测结论（2026-12-20 实机全通）**：
  - 阶梯开盖实测 `pd_mode=0 → 1 → 2 (111/111) → 3 (ss3=99/0, 221/221) → 4 (apss=19998/20029 ms)` 全绿零错；
  - **8 分 21.6 秒真实离电合盖深睡（`23:02:23 -> 23:10:46`）**：SMEM 实证 `apss` 整簇断电 **`501,125 / 501,629 ms`（`99.90%`）**、跑通 **17 轮 30 s QTMR 切片**（跨 45 s GWDT 零复位零误醒）、Lid PDC 138 硬中断 **`WakeTime = 0.214 s`**、跨长睡 NTP 误差仅 **`-0.033 s`**（19.2 → 24 MHz 补偿精准）；
  - **18 分 14 秒纯离电合盖深睡（`3fd40792` 固化版，`23:55:28 -> 00:13:44`）**：`apss` 断电 **`1,092,359 / 1,093,554 ms`（`99.89%`）**、37 轮 QTMR 切片零错、Lid PDC **`WakeTime = 0.203 s`**、NTP 误差 **`-4.8 ms`**、Wi-Fi **`1.77 s`** 全自动重连、机身冷却至 `41 °C / 0 RPM`（电池降温 `-0.41 °C`）、NPU 存活（电量表观 `79% -> 77%` 受拔 65W 快充 20 s 后虚电压 `8143 -> 7986 mV` 回落影响，精确稳态瓦数待拔电静置后长睡 1–2 小时复测）。

---

## 7. 扬声器 WSA8845 2S 供电 UVLO 与 PA FSM 自愈
- **关键提交**：`8cc560d`、`f368745`
- **已解决根因**：
  - 4 颗 WSA8845 功放在离电低电压下触发 `PA_FSM_ERR0 (0x3438)=0x02` 锁存无声（跨 macOS / Omarchy Linux 复现），根因为驱动硬编码 1S 默认表且 `VPHX_SYS_EN_STATUS (0x3501)` 在 Yoga Slim 7x 实测为 `0x03`；
  - 在 `X1EAudioEngine.h` 以 `((supplyCfg & 0x03u) >= 2u)` 命中 `CONFIG_2S` 供电/UVLO/低电 OCP 屏蔽与 `ANA_WO_CTL_0 |= 0xC0`，新增 `resetWsa884xPaFsm()`（`0x3431` bit 4 脉冲）与 `recoverWsa884xPa()`（8 ms 校验并核对 `PA_FSM_STA0 != 0x20`）。
- **实测结论**：冷启与跨深睡播放 4 颗功放稳定拉起（`PA_FSM_STA=0x2f`、`paStatus0=0xb0`、`diag=5000000`、`vphx=3/3/3/3`），`audio_route_check.py` 回采通过，且可从开机锁存 `5020000` 自动恢复至 `50000b0 -> 5000000`。
