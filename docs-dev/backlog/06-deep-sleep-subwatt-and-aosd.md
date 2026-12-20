---
id: B06
title: 深度睡眠功耗继续下探（VPU33/CDSP/USB 睡眠门控与 CXSD/AOSD 探索）
status: backlog
priority: P3
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-video/X1EVpu33Engine.h
  - tools/stage1-kc/native-cdsp/X1ECdspService.cpp
  - tools/stage1-kc/native-usb/X1EUsbXhci.cpp
  - patches/xnu-x1e/0046-x1e-deep-sleep-psci-rpmh-pdc.patch
updated: 2026-12-21
---

# B06：深度睡眠功耗继续下探（`VPU33 / CDSP / USB` 与 `CXSD / AOSD`）

> **前置基线**：`T06`（PR #29 原生深度睡眠）已于 `2026-12-20` 验收闭环并合入 `dev`（KC `3fd40792`，`unixnu.toml` 已固化 `x1e-sleep=1 x1e-gpu-slumber=1`）。实机已稳定实现 **`99.89–99.90%` APSS 整簇硬件断电**、Lid PDC **`WakeTime = 0.203–0.214 s`**、Wi-Fi **`1.77 s` 全自动重连**、跨长睡 NTP 误差 **`-4.8 ms`**（详录见 [T06 归档](../archive/T06-deep-sleep-pr29-iicto-20261220.md)）。

---

## 1. 现状与对照基准（2026-12-20/21 `实测` + `上游文档`）

| 参照对象 | 离电深睡功耗 | `APSS` 断电 | `CXSD / AOSD / DDR` | 说明 |
| :--- | :---: | :---: | :---: | :--- |
| Yoga Slim 7x 原厂 Ubuntu 6.17 `deep`（`上游文档`） | `~3.05 W` | 递增 | `0 / 0 / 0` | 官方主线基线 |
| PR #29 上游同机型（`上游文档`） | 毛 `0.81 W` / 纯深睡 `0.53–0.62 W` | `99.89%` | `0 / 0 / 0` | `12 min` 掉 `20 mAh`，无常驻 `x1e-npud`/`VPU33` |
| Yoga Slim 7x 原厂 Windows 11 现代待机（参考量级） | `~0.3 – 0.5 W` | 断电 | 进 `CXSD/AOSD` | 撤 `XO/CX/MX/MMCX` 投票，整晚 8 h 掉 `4–6%` |
| Apple Silicon MacBook（参考量级） | `~0.1 – 0.25 W` | 断电 | 全域停振 | 含 SEP/Touch ID/晶振重启，亮屏 `0.5–1.5 s` |
| **本机 `3fd40792` 18m14s 首测（`实测`）** | 表观 `79% -> 77%`（`1.58 Wh`） | **`99.89%`** | `0 / 0 / 0` | 睡前仅拔 65W 快充 20 s 存在虚压回落（`8143 -> 7986 mV`）；机身降温 `-0.41 °C` 至 `41 °C / 0 RPM`；对照亮屏 4m19s 实测 `13.4 W` |

---

## 2. 下一步实测前置：获取无虚电稳态功耗基线

1. 拔掉电源正常亮屏使用 **≥ 10 分钟**（避开快充后电芯表面虚电压回落窗口）；
2. 记录睡前精确电量与时间戳（`date && ioreg -rn AppleSmartBattery | grep -E "\"Voltage\"|\"CurrentCapacity\"|\"AppleRawCurrentCapacity\"|\"AppleRawMaxCapacity\""`）；
3. 合盖深睡 **1–2 小时以上（或整晚）**，开盖后**不插电**立即读取同一组字段，计算真实稳态功耗：
   - 真实能量（`mWh`）= `AppleRawCurrentCapacity × Voltage / 1000`（注：`X1EBattery` 按 `DesignCapacity × V = 70.00 Wh` 换算 `mAh`）；
   - 真实深睡功率（`W`）≈ `ΔWh / 睡眠小时数`（目标对照：`<= 0.8 W`，即 `<= 1.1%/小时`）。

---

## 3. 三梯队功耗优化路线（按风险/收益排序）

### 第一梯队（低风险、最优先）：补齐本机 3 处未接入睡眠的驱动，稳压至 `~0.5 – 0.6 W`
1. **`VPU33` 接入 `IOPower` / 睡眠断电（`tools/stage1-kc/native-video/X1EVpu33Engine.h`）**：
   - `实测`：当前 `debug.x1e_vpu_status` 睡前醒后均保持 `[READY (SW_ON) pwr=0x2 gdsc=0xf8226800 mvs0=0x3 mvs0=481MHz]`，`native-video/` 尚无任何睡眠断电钩子；
   - 方案：在无活动会话时（或 `PreSleep` 期间）关闭 `mvs0` 时钟与 VPU GDSC，醒后按需重新拉起。
2. **`CDSP / NPU` 睡眠门控核查（`tools/stage1-kc/native-cdsp/` + `x1e-npud`）**：
   - `实测`：18m14s 深睡期间 `smem_now` 的 `cdsp(c=10, ms=1234)` 一次未增（`npud` 常驻持会话、`hmx=1 mhz=1400`）；
   - 方案：先做 A/B 对照（停用 `x1e-npud` vs 保持运行），若确认 CDSP 拖高睡眠功耗，再在 `X1ECdspService` 接入 `IOPower` 或空闲自动降频/释放 `hmx` 投票。
3. **修复 `X1EUsbXhci` 第 2 次及以后睡眠跳过 DWC3 门控（`tools/stage1-kc/native-usb/X1EUsbXhci.cpp`）**：
   - `实测`：冷启第 1 轮睡眠 `sleep_ok=1 wake_ok=1 c0(gctl=0x101005,...)`，第 2 轮起变 `sleep_ok=2 wake_ok=1 c0(gctl=0,p2=0,p3=0)`（`dwc3EnterSleep` 读 `capLen` 越界提前返回，虽 GDSC 仍被 `X1EBoardPower` 关断，但未走完整 DWC3 时钟门控与 xHCI 恢复）；
   - 方案：核查 `X1EBoardPower` GDSC 恢复后 xHCI MMIO 映射/寄存器状态，确保连睡多次后 `dwc3EnterSleep` / `dwc3ExitSleep` 均正确配对执行并验证热插拔。

### 第二梯队（高难度硬骨头，冲刺原厂 Windows 11 `~0.3 – 0.4 W`）：打通 `CXSD / AOSD`
- `实测`：当前 `machdep.x1e_rpmh_tcs` 为 `aop_now: aosd(cnt=0,ms=0) cxsd(cnt=0,ms=0) ddr(cnt=0,ms=0)`（因 `rpmh_mask=0x42` 刻意跳过 `MMCX`、`CX/MX` ARC 与 `XO`）；
- 方向（建议届时开独立实验分支 `exp/deep-sleep-aosd`）：
  1. 逐位放开 `debug.x1e_sleep_rpmh_mask`（先探 `MMCX`，再探 `CX/MX/DDR` ARC，最后探 `XO` 停振），结合 iSC 日志环修复每个外设在域断电后的冷恢复路径；
  2. 核查 ADSP/CDSP/PCIe4/NVMe 是否均已释放 `XO/CX` 投票，使 AOP 真实计入 `cxsd > 0` 与 `aosd > 0`。

### 第三梯队（低风险锦上添花，再省 `~0.05 – 0.1 W`）：延长 QTMR 切片或真停 SBSA GWDT
- 当前每 `30 s` 触发一次常电 QTMR 唤醒 CPU 0 喂 45 s SBSA GWDT（整晚 8 小时约 960 次短暂唤醒）；
- 在 `efed29c` 已修正 SBSA GWDT 控制帧基址（`0x1C840000`）的前提下，可评估睡前写 `WCS=0` 真正暂停看门狗（或将 `WOR` / QTMR 切片拉长至 3–5 分钟），进一步降低睡眠期唤醒次数。
