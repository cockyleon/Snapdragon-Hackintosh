---
id: B02
title: USB-C 扩展坞 HDMI 输出（2-lane DP + USB 3.0 Combo + 通用 1080p 扩展桌面）
status: implemented_pending_kc
priority: P2
env: macos -> linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-display/X1ETypecDp.h
  - tools/stage1-kc/native-display/X1EExternalDisplay.h
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage1-kc/native-display/test_typec_dp.cpp
updated: 2026-12-21
---

# B02：USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo + 通用扩展桌面）

> **当前状态（2026-12-21）**：**代码改造与宿主 C++ UBSan 单元测试已全部完成并推送 `dev`**；待切至 Omarchy Linux 重链 `26C60` KC 并部署 ESP 后，回 macOS 实机验收 `1920×1080@60` 扩展桌面与同口 USB 3.0 并存。

---

## 1. 实测现象
- **2026-12-18 实测**：VIA Labs 扩展坞（`USB3.0 Hub 2109:0817` + `RTL8153` + 鼠标）接 HDMI 线，外屏无信号；`sysctl debug.x1e_typec_status` 显示 `p2(v=1,o=1,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`。
- **2026-12-21 实测**：同一扩展坞插在 Port 1 接 `1080p@60` HDMI 屏，`sysctl debug.x1e_typec_status` 确认 `p1(v=1,o=0,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`，`debug.x1e_dp_clocks` 三口 USB GDSC (`0xf822f800`)、PHY AUX/COM (`1,1`) 与复位 (`0,0`) 均已就绪，但 `debug.x1e_dp0_port=0`、`debug.x1e_dp0_status=unprobed`。

---

## 2. 源码根因定位（实测 + 源码审阅）
1. **PAN 与控制入口门禁**：`X1ETypecDp.h` 的 `desktopPort()`、`ctrlDp0AuxEdidLocked()`、`ctrlDp0LinkTrainLocked()` 硬性限定 `mux == 2`（仅 4-lane 纯 DP），`ctrlPs8830Impl()` 把 `mux == 3` 误按 `mux >= 3` 当 `usb4_busy` 拒绝；
2. **QMP Combo PHY 与 USB 3.0 冲突风险**：
   - `qmpComInitDp()` 无条件写 `kQmpComResetOvrdCtrl |= 0x3F`（含 `SW_USB3PHY_RESET[_MUX]` 位 `0x0C`）与 `kQmpComSwReset`，会重置同口正在工作的 USB 3.0；
   - `qmpDpPhyPowerOn()` 与 `qmpDpSetSwing()` 同时覆写 `TXA (0x0400)` 与 `TXB (0x0A00)`，在 2-lane Combo 模式下会破坏 USB 3.0 占用的半边 TX；
   - `releasePortLocked()` / `restorePortRouting()` 对 `mux >= 3` 直接跳过恢复；
3. **HDMI DDC I2C-over-AUX 慢速桥接**：原 `dpAuxTransfer()` 最多仅重试 7 次（总约 3.5 ms），部分 100 kHz DP-to-HDMI 桥接芯片读 16 B EDID 块可能返回超过 7 次 `I2C_DEFER`；
4. **通用 1080p / 非 16:10 扩展桌面被上游硬编码锁死**：
   - `X1EGopDisplay.cpp` 的 `dp0MirrorCtl()`、`dpuDirectFlip()` 与 `X1EExternalDisplay.h` 的 `externalLinkGated()`、`X1ETypecDp.h` 的 `dpuExternalGeometry()` 原先硬编码仅放行上游作者的 `CYS 0xbc5a (2560×1600)` 与严格 `16:10` 比例（`w * 5 == h * 8`），接 `1920×1080@60`（16:9）会直接被 `unsupported_mode` 或 `sizeValid` 拒绝。

---

## 3. 本轮代码改造清单（2026-12-21 已落地 `dev`）
1. **放行 2-lane Combo (`mux=3, pin=4/6`) 与 PS8830 无扰切换**（`X1ETypecDp.h`）：
   - 拆分 `isPureDpPort()` 与 `isComboPort()`，`desktopPort()` 同时放行 `mux=2, pin=3/5` 与 `mux=3, pin=4/6`；
   - `ctrlPs8830Impl()` 与 `releasePortLocked()` 仅对 `mux >= 4`（USB4 隧道）返回跳过/忙碌；PS8830 写入改为**按字节 diff 跳过未变化寄存器**（避免重刷 `reg 0` 抖动活动 USB 3.0），拔出 HDMI（`mux=1` 或 `mux=3,hpd=0`）时仅清 `reg 1` 回纯 USB3。
2. **QMP Combo PHY 无损并存初始化与安全拆链**（`X1ETypecDp.h`）：
   - `qmpComInitDp()` 检测到 `comboUsb3` 且 USB3 已在线（`pd & 1 && curMode & 1 && !(curSwRst & 1)`）时，仅脉冲 DP 侧复位位 `0x03` 并切 `PHY_MODE_CTRL = 0x03`，绝不触碰 USB3 复位位 `0x0C` 或 `SW_RESET`；
   - 新增 `dpTxBlockMask(lanes, flipped, comboUsb3)`：2-lane Combo 下正插仅操作 `TXB (0x0A00)`、反插仅操作 `TXA (0x0400)`，贯穿 `qmpDpPhyPowerOn()`、`qmpDpSetSwing()`、`dpLinkTrain()` 及 `savePortRouting()` / `restorePortRouting()`，全程不碰 USB3 半边 TX；
   - 拆链时 `restorePortRouting()` 在 Combo 模式下写 `DP_PHY_PD_CTL = 0x02`（PSR_PWRDN）、仅还原 DP 半边 TX 并将 `PHY_MODE_CTRL` 切回 `0x01`（纯 USB3）。
3. **HDMI AUX `I2C_DEFER` 容错与 2-lane 带宽选模**（`X1ETypecDp.h`）：
   - `dpAuxTransfer()` 将 `I2C_DEFER` / `NACK_DEFER` 上限提升至 32 次（`I2C_DEFER` 等待 `1000 us`，硬错误仍保持 7 次、`I2C_NACK` 保持 1 次快退）；
   - 新增 `selectEdidVideoMode()` / `modeFitsDpuLimits()`：1080p@60 在 2-lane HBR/HBR2 下直选首选 DTD；1440p@60 在 HBR 拒绝以促使 `x1e-dp0d` 升至 HBR2；4K@60 首选屏在 2-lane 扩展坞上自动从块 0 / CTA 块 1 回退到最高支持的 `50–65 Hz` 模式（如 `1920×1080@60`）。
4. **解锁通用 `1080p@60`（及任意 `640×480..2560×1840`）扩展桌面**（`X1ETypecDp.h`、`X1EExternalDisplay.h`、`X1EGopDisplay.cpp`）：
   - 新增 `dpuExternalSizeValid(w, h, targetW, targetH)`（支持原生 1:1、2× HiDPI 及 ≤1% 比例容差如 `1366×768`），通用化 `dpuExternalGeometry()` 与 `dpuDirectFlip()`；
   - `dp0MirrorCtl()` 与 `externalLinkGated()` 放开任意 `modeFitsDpuLimits()` 外屏进入扩展桌面，热插拔时动态刷新外屏 `fPanelWidth/fPanelHeight/fVideo`、真实 EDID 厂商/型号/物理尺寸/唯一序列号与点距（仍完整保留 `CYS 0xbc5a` 既有一致性）。

---

## 4. 验证记录

### 4.1 macOS 侧宿主单测（2026-12-21 实测 PASS）
```bash
cd tools/stage1-kc/native-display
clang++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-omit-frame-pointer test_typec_dp.cpp -o /tmp/test_typec_dp && /tmp/test_typec_dp
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-omit-frame-pointer test_dp0d.c -o /tmp/test_dp0d && /tmp/test_dp0d
```
- `test_typec_dp: ALL_PASSED`（新增覆盖：Combo PAN 选口与 HPD 拔出、USB3 运行态 `qmpComInitDp` 不碰 `0x0C`/`SW_RESET`、正反插 2-lane Combo `TXA/TXB` 逐字节隔离与拆链恢复、`12× I2C_DEFER` HDMI DDC 容错、`1080p/1440p/4K→1080p` 选模、`1920×1080` 原生与 `3840×2160` HiDPI 扩展桌面几何）
- `test_dp0d: ALL_PASSED`

### 4.2 待执行：Linux 重编 KC + macOS 实机验收
1. **切至 Omarchy Linux**：
   ```bash
   cd ~/Snapdragon-Hackintosh
   git pull origin dev
   KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
   python3 tools/stage1-kernel/verify_stage1.py
   sudo bash tools/deploy-esp.sh --esp /boot
   ```
2. **切回 macOS 实机核对**：
   ```bash
   sysctl debug.x1e_typec_status debug.x1e_dp0_port debug.x1e_dp0_changes debug.x1e_dp0_status
   system_profiler SPDisplaysDataType
   ifconfig en1   # 确认同口扩展坞 RTL8153 有线网/USB3 鼠标全程不断连
   ```
   - 验收标准：
     1. 扩展坞 HDMI 自动点亮为 `1920×1080@60` 独立扩展桌面（鼠标可跨屏平滑移动、无花屏/掉帧）；
     2. 同口 USB 3.0 扩展坞下游设备（鼠标、`RTL8153` 有线网卡等）在亮屏及热插拔 HDMI 全程不掉线；
     3. 热拔出 HDMI 线后 `debug.x1e_dp0_port` 归 `0`、扩展屏安全卸载且 USB 3.0 保持在线，重插 HDMI 可再次自动点亮。
