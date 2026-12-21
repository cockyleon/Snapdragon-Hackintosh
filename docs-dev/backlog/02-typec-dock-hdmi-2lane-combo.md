---
id: B02
title: USB-C 扩展坞 HDMI 输出（2-lane DP + USB 3.0 Combo + 通用 1080p 扩展桌面）
status: live_verified_pending_sleep_replug_check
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

> **当前状态（2026-12-21）**：**真 `26C60` KC `1e81b49c`（`Darwin 27.3.0` + `pd_mode=4` 深睡 + GPU SMMU 缺页不碰全局 `gCp.faults` + 借用外部 GWDT/`PreSleep` 主动卸载 DP0 + `3440×1440` 原生/HiDPI 解锁）已成功部署上线并完成 macOS 首轮实机验收（`实测` PASS）**：① AOC **`CU34G2XP` 已原生点亮 `3440×1440@60.00Hz (UWQHD)`**（`pclk=319750 kHz`, `mvid=38370 nvid=64800`, `frames/s=59`, `und0=0`, `ls(0)=77.00.81`, `wide=1`, `X1EDpuFlips` 持续递增、`X1EExternalLatchTimeouts=0`），CoreGraphics/WindowServer 同步暴露 `1720×720@2x (3440×1440 px) HiDPI` 等缩放档；② 同口扩展坞 `VIA Labs USB3.0 Hub (2109:0817)` + `Realtek RTL8153 (0bda:8153)` 全程 `Device Speed = 3` 零掉线；③ `NativeAdrenoGpuPublished` 实时导出 `X1EGpuSmmuFaults = 0`（`Resets=0 / RecoveryFailures=0 / Poisoned=No / Submits=22936 / IrqTimeouts=0`），内核与 `WindowServer` 全程零 `HFI corrupt rsp`/`CB0_FSR`/`StaleGeneration`；④ 全部 6 组 macOS UBSan 单测全绿。**仅余最后一项实机闭环**：保持扩展坞插入状态下做 1 次合盖深睡 → 开盖唤醒，验证 `PreSleep` 主动卸载与醒后 180 s 窗口内借用外部 GWDT 自动恢复外屏（免拔插）。内置一键回滚开关：`x1e-dp-combo=0` / `debug.x1e_dp_combo=0`（默认 `1`）。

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

5. **Linux 侧复审与加固项（2026-12-21 对照本机 Linux 7.3.6 `phy-qcom-qmp-combo.ko` 与实机 `DELL E2417H` EDID 补齐）**：
   - 新增 `x1e-dp-combo` 启动参数与 `debug.x1e_dp_combo` 实时开关（默认 `1`，置 `0` 立即关闭 2-lane Combo 并释放端口）；
   - 修复 `restorePortRouting()` 在扩展坞整坞热拔出（PD 已提前切离 `PHY_MODE=3`）时原路径返回 `false` 导致 `st->route.saved` 永久卡住无法切口的问题（改为关闭 DP PHY `0x02` 并清 `route.saved`）；
   - `ctrlDp0AuxEdidLocked()` 增加 EDID 首次读取失败时写 `DPCD 0x600=1`（D0）唤醒再重试一次，兼容休眠在 D3 的 DP-to-HDMI 桥芯片；`ctrlPs8830Impl()` 在 `!p0.valid || p0.mux == 0` 恢复时清零为 `00.00.00`；
   - `X1EExternalDisplay.h` 在拔出与热插拔时同步复位 `fExternalWidth/Height`、`fDpuScaledW/H` 与 `fHwGlyphSrcW/H`（防止换屏后硬件光标缩放缓存残留）；`X1EGopDisplay.cpp` 为 `wideBus` 补齐奇数 `pclkKhz` 守卫。

---

## 4. 验证记录

### 4.1 宿主单测与 Linux 26C60 KC 重编校验（2026-12-21 实测 PASS）
- **macOS 侧 UBSan 单测**：`test_typec_dp` 与 `test_dp0d` 全绿；
- **Linux 侧 ASan+UBSan 单测**（`-std=c++17/-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined`）：
  - `test_typec_dp: ALL_PASSED`（含 `setAllowCombo` 开关切换、热拔出 `curMode != 3` 恢复、以及本机实采 `DELL E2417H` `1920×1080@60` EDID 选模验证）；
  - `test_dp0d: ALL_PASSED`。
- **Linux 侧 `26C60` KC 重编与离线校验（2026-12-21 实测 PASS）**：
  - `KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 编出 `build/efi/kc-x1e.macho`（`86 MiB`，SHA-256 `587c0e363ef7a21f2cf5e1655fc9d57e73734816c8cd06bf68e62f9d19fe066a`）；
  - `build/efi/kc-x1e.macho.adt` SHA-256：`d3d5765fef2fa608bab8ae4c4f3881d7a530ad82b420ded14f9ec0c2a685820d`；保留合并版 4-module `kc-x1e.macho.trustcache`（`d752344c...`）；
  - `python3 tools/stage1-kernel/verify_stage1.py --adt build/efi/kc-x1e.macho.adt` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；
  - `python3 tools/check-bootargs-len.py config/unixnu.toml` -> `OK: unixnu.toml: 1 entries checked, max 370/1023 bytes`。

### 4.2 macOS 实机首次验证结果（`587c0e36` KC，2026-12-21 实测）
- **已验证通过项（`实测`）**：
  - `debug.x1e_dp_combo = 1`、`debug.x1e_dp0_port = 3`、`debug.x1e_dp0_changes = 3`、`debug.x1e_typec_status` 识别 `p1(v=1,o=0,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`；
  - `ctrl=2` PS8830 无扰切换 PASS：`before=21.85.00 target=21.87.00 after=21.87.00`；同口 `VIA Labs USB3.0 Hub (2109:0817)` 与 `Realtek RTL8153 (0bda:8153)` 历经 3 轮重试与 `ctrl=19` 释放全程保持 `Device Speed = 3` **零掉线**；
  - `ctrl=3` QMP Combo COM + DP AUX + DPCD + 256 B EDID 读取全通：`dpcdRc=0(intr=0x8) dpcd=12.14.c2.01 edidRc=0(intr=0x8,pos=0,phyAux=0x0) ext=1/0 ok=1 mfg=DEL prod=0xa0e1 name='DELL E2417H' 1920x1080@60.000Hz pclk=148500kHz`；
  - `ctrl=4` (`5.4x2`) / `ctrl=5` (`2.7x2`) 前半程全通：Sink D0 唤醒 `pwr=0`、DPCD caps `12.14.c2.01.04`、QMP DP PHY 锁相就绪 `phy(cr=0x1010101 cmn=0xa3a3a3a3 st=0x7070707)`、`DISP_CC` 链路/像素时钟锁定 `rcg(l=1 p=1 m=11 n=100 div=0x3) cbcr(l=0x1 i=0x1 p=0x1)`、主链路与 TPS1 就绪（`ml=0x2000001 cfg=0x4057 rdy=0x0`）。
- **卡点实测现象（`实测`）**：
  - `/var/log/x1e-dp0.log` 全部 18 次尝试（`5.4x2` 与 `2.7x2`）均稳定卡在 CR 第 1 轮：
    `lt 5.4x2 rc=-5 stage=1 cr=1 eq=0 tps0 v=0 p=0 st=00.00.00.00.00.00 rdy=0x0`；
  - 3 轮失败后 `x1e-dp0d` 自动 `ctrl=14` + `ctrl=19` 安全释放端口，`system_profiler SPDisplaysDataType` 仅见内屏 `Color LCD`。
- **根因定位与修复（`实测` + `上游文档` Linux `drivers/gpu/drm/msm/dp/dp_ctrl.c` / `dp_aux.c`）**：
  1. `dpApplyVxPx()` 在 `lanes == 2` 时仍把 `DP_TRAINING_PATTERN_SET (0x102)` 与 4 条通道 `0x103..0x106` 打包为 5 B 单次写入，后续调整又写 4 B `0x103..0x106`，越界写入 2-lane Sink（`caps[2]=0xc2`）不存在的 `LANE2/LANE3 (0x105/0x106)`；Linux `msm_dp_ctrl_train_pattern_set()` + `msm_dp_ctrl_update_phy_vx_px()` 始终分两次写：`0x102`（1 B）与 `0x103`（仅 `lanes` B，2-lane 仅写 2 B）；
  2. `dpAuxTransfer()` 对 native DPCD 传输误将 `kDpIntrI2cNack | kDpIntrI2cDefer` 计入错误掩码（Linux `msm_dp_aux_isr()` 仅在 `!aux->native` 时检查 I2C 位）；
  3. 原 `LinkTrainResult` 将所有 AUX 失败统一折叠为 `rc=-5`，缺失具体失败步骤、错误码与硬件中断位；本轮新增 `aux(op=%u rc=%d intr=0x%x)` 输出（`op`: `1=bw 2=enc 3=cr_pat 4=cr_vx0 5=cr_rd 6=cr_vx 7=eq_pat 8=eq_vx0 9=eq_rd 10=eq_vx 11=clr`）。
- **macOS 宿主单测验证（2026-12-21 实测 PASS）**：
  - `test_typec_dp`（新增严格 2-lane Sink 拒绝合并写/越界写 `0x105/0x106` 用例 + `0x202` AUX 诊断字段用例）与 `test_dp0d` 在 `-O2 -Wall -Wextra -Werror -fsanitize=undefined` 下全部 `ALL_PASSED`。

### 4.3 Linux 复核、ASan+UBSan 单测与新版 `26C60` KC 重编（2026-12-21 实测 PASS）
- **驱动对照核验（`实测`，本机 Linux 7.3.6-47-omarchy，Port 1 实机 `DELL E2417H` `card1-DP-2` 实时在线）**：
  - `ps883x.ko` (`ps883x_retimer_set`)：确认 Pin D/F 2-lane Combo 寄存器编码为 `21.87.00`（与 `ps8830Encode` 一致）；
  - `phy-qcom-qmp-combo.ko`（`qmp_combo_dp_lane_blocks` / `qmp_combo_configure_dp_mode` / `qmp_v4_configure_dp_tx` / `qmp_v4_configure_dp_phy` / `qmp_v6_n4_dp_*` 表）：确认 SerDes/TX 表、2-lane Combo TXB（正插）/TXA（反插）隔离、PD_CTL (`0x75`/`0x6D`)、PHY_MODE (`0x5C`/`0x4C`) 与 `X1ETypecDp.h` 一致；
  - `msm.ko`（`msm_dp_ctrl_link_train_1_2` / `msm_dp_ctrl_train_pattern_set` / `msm_dp_ctrl_update_phy_vx_px` / `msm_dp_aux_isr`）：确认 `4bed712` 的 `0x102` 1 B + `0x103` `lanes` B 拆分写与 native AUX 掩码与上游一致；
  - `dispcc-x1e80100.ko`：确认 `DPTX1`（Port 1）`linkSource=2`、`pixelSource=4` 与 `kDpPorts[1]` 一致。
- **Linux 侧 ASan+UBSan 单测（`-O2 -Wall -Wextra -Werror -fsanitize=address,undefined`）**：
  - `test_typec_dp: ALL_PASSED`；
  - `test_dp0d: ALL_PASSED`。
- **Linux 侧新版 `26C60` KC 重编与离线校验（2026-12-21 实测 PASS）**：
  - `KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 编出 `build/efi/kc-x1e.macho`（`86 MiB`，SHA-256 `4f0061c44dc5697c00675a46d59e72e3ef59f265481315ae25e2b19b07c483af`）；
  - `build/efi/kc-x1e.macho.adt` SHA-256：`8801c4fe54e368bbc87bbac96c8ceefdc6b290345d17c1917157eee0fa72df42`；
  - `build/efi/kc-x1e.macho.gpuaddon` SHA-256：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
  - 保留合并版 4-module `build/efi/kc-x1e.macho.trustcache`（SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`）；
  - `python3 tools/stage1-kernel/verify_stage1.py --adt build/efi/kc-x1e.macho.adt` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；
  - `python3 tools/check-bootargs-len.py config/unixnu.toml` -> `OK: unixnu.toml: 1 entries checked, max 370/1023 bytes`。

### 4.4 `4f0061c4` 实测诊断 + 本机 Linux 实时 DPCD/LTTPR 实证 + TPS4 修正与新版 KC 重编（2026-12-21 实测 PASS）
- **`4f0061c4` macOS 实测现场（`实测`）**：
  - `/var/log/x1e-dp0.log`：`op=1..4`（写 `0x100..0x104`）全部成功，唯独 `op=5 (cr_rd 0x202)` 稳定返回 `aux(op=5 rc=-11 intr=0x1000)`（`kDpIntrNackDefer`）。
- **本机 Omarchy Linux 7.3.6 实时 `/dev/drm_dp_aux1`（`ae98000` / Port 1 `DELL E2417H` 实时点亮）DPCD 实测（`实测`）**：
  - `0x00000 (16 B)`：`12 14 c2 01 01 15 01 81 00 01 04 01 0f 00 04 00`
  - `0x00100 (16 B)`：`14 82 00 00 00 00 00 10 01 08 ...`（`5.4G x2` 增强帧 + `0x107=0x10` + `0x108=0x01`）
  - `0x00200 (16 B)`：`01 00 77 00 01 01 ...`（DPRX 2-lane CR+EQ+SYM+ALIGN 全锁）
  - **`0xF0000 (8 B)`：`20 1e 80 aa 04 00 01 07`**（DP 2.0 LTTPR rev=`0x20`，**`0xF0002=0x80` -> 1-LTTPR**，**`0xF0003=0xAA` -> Non-Transparent 模式**）
  - **`0xF0030 (8 B)`：`77 04 01 00 00 00 00 00`**（LTTPR1 2-lane CR+EQ+SYM+ALIGN 全锁）
- **合入与 `msm.ko` 反汇编纠偏（`实测`）**：
  - 合入 macOS 侧未提交的 LTTPR 逐段训练与 `outReply` 诊断实现（`X1ETypecDp.h` / `test_typec_dp.cpp`）；
  - 反汇编本机 `msm.ko` `msm_dp_ctrl_set_pattern_state_bit` 确认 `stateBit = 1 << (pattern - 1)`、`readyBit = stateBit << 3`，当场修正 macOS 草稿中的致命位错误：**`kDpStateTps4` 由 `0x10` 修正为 `0x08`、`MAINLINK_READY` 位由 `1<<7` 修正为 `1<<6`（`0x40`）**（原草稿会导致 LTTPR1 EQ 阶段 100% 报 `rc=-110` 超时）；
  - Linux ASan+UBSan 单测（`-O2 -Wall -Wextra -Werror -fsanitize=address,undefined`）：`test_typec_dp: ALL_PASSED`（含 `static_assert(kDpStateTps4 == 0x08u)`、实采 `0x20.1e.80.aa` DP 2.0 LTTPR 解码、1/2-LTTPR 逐段训练与回退用例）、`test_dp0d: ALL_PASSED`；
  - 纯净 `dev` 重编新版 `26C60` KC（叠加 `0646c29` GPU 复位/HFI/`boot.sh` 修复，排除 `feat/adaptive-power`）：
    - `build/efi/kc-x1e.macho` SHA-256：**`ba0fb8662a6dec35e757a0bf079d98eb1ea50e7f4591852f19ac546e49c03798`**；
    - `build/efi/kc-x1e.macho.adt` SHA-256：`9cbd4996502db049cb12ca130a191e3058987862c78bb88f80a4bbb1017acab7`；
    - `build/efi/kc-x1e.macho.gpuaddon` SHA-256：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - 保留合并版 4-module `build/efi/kc-x1e.macho.trustcache`（`d752344c...`）；
    - `verify_stage1.py` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；`check-bootargs-len.py` -> `370/1023 bytes`。

### 4.8 `1e81b49c` 真 `26C60` KC macOS 实机上线验收（2026-12-21 `20:40–20:43` `实测` PASS，待补 1 次带坞合盖深睡复测）
- **内核与基础稳态核验（`实测` PASS）**：
  - `boottime`: `2026-12-21 20:40:16`，`Darwin Kernel Version 27.3.0 ... 26C60`（`kern.uuid=E8697A6E-F0DB-3B5B-8404-59E58BFA82B4`）；
  - `debug.x1e_sleep_pd_mode: 4`、`machdep.x1e_sleep: enable=1 psci=1/0x10001 feat=0x3 rpmh=0x42/flushed pdc=3/0x30000`、`debug.x1e_dpu_sleep_stats: mode=1 edp_d3=1`、`debug.x1e_dp_combo: 1`、`debug.x1e_vpu_status: st=0 mvs0=0MHz [idle]`；
  - `en0` Wi-Fi 正常在线（`ping 223.5.5.5` 3/3 零丢包 `11.5–12.8 ms`），`x1e-npud`（`pid=275`, `READY mhz=1402`）与 `x1e-aned`（`pid=278`, `ANEDriver IOKit tunnel connected`）正常拉起。
- **AOC `CU34G2XP` 原生 `3440×1440@60` + HiDPI + 同口 USB3 共存实测（`实测` PASS）**：
  - `/var/log/x1e-dp0.log` 与 `debug.x1e_dp0_status`（Port 0 反插 `o=1, m=3, pin=4, hpd=1`）：
    - `dp0 ctrl=2 ps8830 port=0 ... before=23.85.00 target=23.87.00 after=23.87.00`；
    - `dp0 ctrl=3 ... dpcd=12.14.c2.01 lttpr(0)=20.1e.80.55 ... mfg=AOC prod=0xb206 name='CU34G2XP' 3440x1440@59.973Hz pclk=319750kHz`；
    - `dp0 ctrl=4 lt 5.4x2F rc=0 stage=3 cr=1 eq=1 tps3 st=77.00.81 ... lttpr(c=1 m=55->55 s=0 nt=-73/1/0)`；
    - `dp0 ctrl=16 desktop prepared 3440x1440 pclk=319750 mvid=38370 nvid=64800`；
    - `dp0 ctrl=13 extend on port=0 intf=0 opt=0x6fd300 te=1 frames/s=59 line=76->1408 und0=0 intr=0x2000500 flush=0x40004 fsr=0x400 undInt=0 ... dp(rdy=0x8001 st=0x80 p0te=0 ls(0)=77.00.81) pix(m=1279 n=10800 ok=1 wide=1)`；
  - `system_profiler SPDisplaysDataType` 与 CoreGraphics/WindowServer 实证：
    - `CU34G2XP: Resolution: 3440 x 1440 (UWQHD - Ultra-Wide Quad HD), UI Looks like: 3440 x 1440 @ 60.00Hz, Mirror: Off, Online: Yes`；
    - CoreGraphics 枚举含原生 `3440×1440 1x @ 60Hz (default)` 及 `1720×720 (3440×1440 px) 2x HiDPI @ 60Hz` 等缩放模式；
    - IORegistry `AppleParavirtDisplay (X1EExternalDisplay)`：`X1EExternalOnline=Yes`、`X1EExternalFetch=Yes`、`X1EExternalHz=60`、`X1EExternalLatchTimeouts=0`、`X1EDpuFlips` 持续递增（`1840 -> 1920`）、`X1EExternalSwaps`（`1841 -> 1921`）、`X1EExternalCursor=263`；
  - 同口 USB 3.0 共存：`VIA Labs USB3.0 Hub (2109:0817, Speed=3)`、`USB2.0 Hub (2109:2817, Speed=2)`、`Realtek RTL8153 (0bda:8153, en1, Speed=3)` 全程在线零掉线。
- **GPU SMMU 缺页修复与稳定态核验（`实测` PASS）**：
  - `NativeAdrenoGpuPublished` 实时导出新属性 **`X1EGpuSmmuFaults = 0`**（证实已运行 `1e81b49c` KC），`X1EGpuResets=0`、`X1EGpuRecoveryFailures=0`、`X1EGpuRecoveryEpoch=0`、`X1EGpuPoisoned=No`、`X1EGpuManifestFlexSubmits=22936`、`X1EGpuIrqFence=22402`、`X1EGpuIrqTimeouts=0`、`X1EGpuDcvsFailedVotes=0`、`X1EGpuPreempt: mode=1 active=1 dead=0 trig=2 comp=2 tmo=0`；
  - `WindowServer` `NativeAdrenoUserClient` 正常映射运行（`mappedMiB=460, mapFails=0, mappedBos=305`），开机以来内核与 `WindowServer` 日志零 `HFI corrupt rsp` / `FAST HANG` / `CB0_FSR` / `StaleGeneration`。
- **macOS 宿主 UBSan 全套单测复核（`实测` PASS）**：
  - `test_typec_dp`、`test_dp0d`、`test_gpu_slumber`、`test_gpu_dcvs`、`test_gpu_route2`、`test_gpu_pt_2m` 全部 `ALL PASSED`（`-O2 -Wall -Wextra -Werror -fsanitize=undefined`），`check-bootargs-len.py` `370/1023 bytes`。
- **仅余待现场执行验证项（1 项）**：
  - 当前 `machdep.x1e_sleep` `count=0`（尚未在 `1e81b49c` 上做合盖深睡），且 `/usr/local/libexec/x1e-dp0d` 仍为 `Dec 15` 旧版二进制（正好可直测内核 `X1EGopDisplay.cpp` `gX1EHwWdogBorrowed` 借用外部 GWDT 兜底是否生效）：待保持扩展坞插着执行 1 次**合盖深睡 → 开盖唤醒**，核对内核日志出现 `PreSleep detached external DP0` / `borrowed active external GWDT` 且外屏 `CU34G2XP` 在醒后 180 s 内**无需拔插自动重亮 `3440×1440@60`**。

### 4.5 `ba0fb866` 合盖硬重启复盘与真 `26C60` KC（`0511cc3b`）重编部署（2026-12-21 实测定位 + 已部署待复测）
- **实测现象（`实测`）**：`17:59` 部署 `ba0fb866` 后进 macOS（`~18:00–18:07`），合盖睡眠等风扇停转后不久风扇重新起转，开盖已进入跑码重启画面（`18:07:53` 自动经 UniXNU 默认项重进 macOS，APFS 日志显示 `disk0s4 reloading after unclean unmount, checkpoint xid 185740, superblock xid 184331`）。
- **根因实锤（`实测`）**：
  - iSC 日志环显示 `ba0fb866` 实际运行的是 `[x1e-sleep] init: enable=1 poll=50 ms max_s=0 kbd=1 stage=3 flags=0` 与 `[x1e-reboot] armed shutdown watchdog (15 s)`；
  - 核查二进制确认 `17:57` 构建 `build/efi/kc-x1e.macho` (`ba0fb866`) 时漏传 `X1E_KC_PROFILE=26C60`，导致 `build-kc-x1e.sh` 默认走 `legacy` 链接了 `12-19 01:13` 的旧 `Darwin Kernel Version 25.5.0` 内核（`2bf12655`，不含 `0046` PR #29 深度睡眠与 GWDT 修复），且 `deploy-esp.sh` 亦未传 `--kc-profile 26C60` 将该旧核 KC 刷入 `/boot`。
- **修复与重新构建部署（`实测` PASS）**：
  - 为 `tools/deploy-esp.sh` 增加门禁：`unixnu.toml` 启用 `x1e-sleep=1` 时强制校验目标 KC 必含 `Darwin Kernel Version 27.3.0:` 与 `x1e_sleep_pd_mode`，否则拒绝部署；同步更正 `docs-dev/ENV-AND-RULES.md` 构建/部署命令；
  - 执行 `X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 重编真 `26C60` KC（基于 `12-21 01:05` `8ef63540` `Darwin 27.3.0` PR #29 内核）：
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho` SHA-256：**`0511cc3b2f2de9f530aeca97a26642f4ff7771bdd9b5ac9aa0f51e8c5938b6b3`**（确认含 `Darwin Kernel Version 27.3.0:`、`x1e_sleep_pd_mode`、`[x1e-sleep] psci probe:`、`HANG RECOVERY skipped`、`lttpr`）；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.adt` SHA-256：`41f8f120a046e8a8715cc0b41cc135725b20ff8f672f28762c186761dc72c457`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.gpuaddon` SHA-256：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.trustcache` SHA-256：`d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
    - `verify_stage1.py --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；`check-bootargs-len.py` -> `370/1023 bytes`；
  - 执行 `sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60` 完成 ESP 备份、写入与 SHA-256 校验（`BootOrder` 不变）。

### 4.6 macOS 实机首次点亮记录（`ba0fb866`）与真 `26C60` (`0511cc3b`) 启动核验（2026-12-21 `实测`）
- **外接扩展屏首次点亮实测（`实测`，`ba0fb866` `/var/log/x1e-dp0.log`）**：
  - `ctrl=2`：`ps8830 port=1 ... before=21.85.00 target=21.87.00 after=21.87.00 pan=(o=0,m=3,pin=4)`；
  - `ctrl=3`：`dp1 ver=0x10040001 com=0x3030303->0x3030303 dpcdRc=0(intr=0x8) dpcd=12.14.c2.01 lttpr(0)=20.1e.80.55 edidRc=0 ext=1/0 ok=1 mfg=DEL prod=0xa0e1 name='DELL E2417H' 1920x1080@60.000Hz pclk=148500kHz`；
  - `ctrl=4` (`5.4x2`) 与 `ctrl=5` (`2.7x2`)：`rc=0 stage=3 cr=1 eq=1 tps3 v=0 p=0 st=77.00.81.00.00.00 aux(op=0 rc=0 intr=0x0 rep=0xff clr=0) lttpr(c=1 m=55->55 s=0 nt=-73/1/0)`——**LTTPR 复位 `0x55 -> 0xAA` 试训 LTTPR1 EQ 返回 `-73` 后，自动切回 Transparent (`0x55`) 并在第 1 轮即完成 2-lane CR+EQ 全锁（`st=77.00.81`）**；
  - `ctrl=16`：`desktop prepared 1920x1080 pclk=148500 mvid=17985 nvid=32700`；
  - `ctrl=13`：`extend on port=1 intf=4 opt=0x6fd300 te=1 frames/s=59 line=54->1055 und0=0 intr=0x200500 flush=0x40004 fsr=0x400 undInt=0 ... dp(rdy=0x8001 st=0x80 p0te=0 ls(0)=77.00.01) pix(m=11 n=200 ok=1 wide=1)`（**零 underrun、59/60 fps、视频流就绪且链路稳锁 `77.00.01`**）；
  - `system_profiler SPDisplaysDataType`：双屏在线，外屏 `DELL E2417H: 1920 x 1080 (1080p FHD), UI Looks like: 1920 x 1080 @ 60.00Hz, Mirror: Off, Online: Yes`；
  - 热拔出后自动执行 `ctrl=14 mirror off` + `ctrl=19 mirror off, port released port=1`，端口干净释放。
- **当前真 `26C60` (`0511cc3b`) 内核上线与合盖深睡回归核验（`实测` PASS）**：
  - `uname -a`：`Darwin Kernel Version 27.3.0: 2026年 12月 20日 ... xnu-12377.121.6-X1E-compat-26C60`（`kern.uuid=E8697A6E-F0DB-3B5B-8404-59E58BFA82B4`）；
  - `sysctl debug.x1e_sleep_pd_mode machdep.x1e_sleep`：`debug.x1e_sleep_pd_mode: 4`，`enable=1 psci=1/0x10001 feat=0x3 rpmh=0x42/flushed(11/11) pdc=3/0x30000(1:0)`；
  - **合盖深睡实测回归全绿（`2026-12-21 20:14`，`实测` PASS）**：合盖深睡 **`116.7 s`**（`count=1 aborts=0 last_reason=lid(3) last_ms=116693 ok=4 pd=4/4/0/0/0(0) err=0`），开盖秒醒零重启（`boottime` 保持 `20:02:43`），`x1e_sleep_quiesce` `mask=0x00` 8 路全恢复，`x1e_dpu_sleep_stats` `pause_ok=1 resume_ok=1 edp_d3=1`，`en0` Wi-Fi 自动重连（`ping 223.5.5.5` 3/3 零丢包 `11.7–23.4 ms`），CDSP/NPU/ANE 跨深睡存活（`cdsp_pas=11 glinkUp=1`、`x1e-npud` `calls=50 err=0`、`x1e-aned` `eval_ok=10 eval_err=0`），GPU Slumber `entries=3 wakes=3 warm=1 (4.29 ms) cold=2 (151 ms 自动兜底，fail=2 pu=2 err=5)` 零卡死；
  - `debug.x1e_dp_combo: 1`，当前无外接屏 `hpd=0`；
  - **macOS 宿主单测与门禁复核（`实测` PASS）**：`bash -n tools/deploy-esp.sh` 与 `check-bootargs-len.py`（`370/1023 bytes`）全绿；macOS `-fsanitize=undefined` 下 `test_typec_dp: ALL_PASSED`、`test_dp0d: ALL_PASSED`。
- **实测接入 AOC `CU34G2XP`（`3440×1440` 带鱼屏）+ 深睡后 180 s GWDT 护航冲突根治（`2026-12-21 20:15–20:19`，`0511cc3b` 真 `26C60` KC，`实测`）**：
  1. **首次插入未触发探测根因（`实测`）**：合盖深睡醒后 180 s 内，`0038` `x1e_gwdt_start_wake_escort()` 保持硬件 SBSA GWDT 武装；`X1EGopDisplay.cpp` 对 `debug.x1e_hw_wdog=1` 返回 `EBUSY (Resource busy)`，导致 `x1e-dp0d` 40 s 内连败 3 次达到 `failures == 3` 放弃探测。
  2. **180 s 窗口过后重新拔插，Port 0 反插（`o=1`, `5.4x2F` TXA 隔离）首次即点亮（`实测` PASS）**：
     - `ctrl=2`：`ps8830 port=0 ... before=21.85.00 target=23.87.00 after=23.87.00 pan=(o=1,m=3,pin=4)`；
     - `ctrl=3`：`dp0 ... dpcd=12.14.c2.01 lttpr(0)=20.1e.80.55 ... mfg=AOC prod=0xb206 name='CU34G2XP' 3440x1440@59.973Hz pclk=319750kHz`；
     - `ctrl=4 (5.4x2F)`：LTTPR 自动回退 Transparent (`m=55->55`) 并第 1 轮锁链（`rc=0 stage=3 cr=1 eq=1 tps3 st=77.00.81`）；
     - `selectEdidVideoMode()` 因 `modeFitsDpuLimits()` 当前单 LM 宽度上限 `<= 2560`，自动从 CTA DTD 回退至 `1720×1440@59.94Hz (pclk=209750kHz)`，`ctrl=16` → **`ctrl=13 extend on port=0 intf=0 frames/s=59 und0=0 dp(rdy=0x8001 st=0x80 ls(0)=77.00.01) pix(m=839 n=10800 ok=1 wide=1)`**；`system_profiler SPDisplaysDataType` 确认 `CU34G2XP: 1720 x 1440 @ 60.00Hz, Mirror: Off, Online: Yes`（注：EDID CTA VIC 含 `VIC 90=2560×1080@60` 与 `VIC 16=1920×1080@60`，且 `3440×1440@60` `pclk=319.75 MHz` 实际在 2-lane HBR2 带宽内；后续若需宽屏正常比例可补 CTA VIC 选模或研究双 LM 宽度上限）。
  3. **已修 `x1e-dp0d` 深睡后 `EBUSY` 阻塞（`tools/stage1-kc/native-display/x1e-dp0d.c` + `test_dp0d.c`）**：
     - `guardedChange()` 在 `debug.x1e_hw_wdog=1` 返回 `EBUSY`（表明内核外部已有 GWDT 护航）时，保留 `debug.x1e_hb_wdog=20` 保护并直接放行探测，退出时不误关外部 GWDT；
     - 新增 `postWakeGwdtBusy` 单测，macOS `-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined` 下 `test_dp0d: ALL_PASSED` 且 `x1e-dp0d` 编译通过（待 `sudo` 替换 `/usr/local/libexec/x1e-dp0d` 并重载 `org.x1e.dp0` 后实机生效）。
- **待继续核验 / 后续增强**：
  1. 确认 `CU34G2XP` 当前 `1720×1440@60` 目视显示情况（是否因半宽 PBP 模式被拉宽/黑边），若需正常 `2560×1080@60`（21:9）或 `1920×1080@60`（16:9）需在 `selectEdidVideoMode()` 补齐 CTA VIC 选模（以及 `4K` 屏若只有 VIC 无 1080p DTD 时同样需要）；
  2. 替换 `/usr/local/libexec/x1e-dp0d` 后验证深睡唤醒 180 s 内直插即亮；
  3. 复核同口扩展坞 `USB3.0 Hub` + `RTL8153` 有线网不断连与热插拔二次点亮。

### 4.7 深睡醒后需插拔扩展坞 + AOC `CU34G2XP` `3440×1440` 带鱼屏误落 `1720×1440` 模糊根因与修复（2026-12-21 已单测+重编真 `26C60` KC `1e81b49c` 待确认部署）
- **实测现象与根因（`实测`，`/var/log/x1e-dp0.log` + iSC `seq=299` + 本机 Linux 7.3.6 `card1-DP-1` 实采 EDID/DPU 寄存器）**：
  1. **深睡醒后必须插拔扩展坞才能识别外屏**：
     - `x1e-sleep` 醒后 `post-wake GWDT escort` 持硬件看门狗 **180 s**（`0038-x1e-s2idle-system-sleep.patch:581`）；`X1EGopDisplay.cpp` 的 `x1eSetHardwareWatchdogLocked()` 发现 `(before & 1) && !owned` 直接返回 `EBUSY`；
     - `/var/log/x1e-dp0.log` 实测醒后连续 3 次 `debug.x1e_hw_wdog=1 failed (Resource busy)`，40 s 内撞满 `failures == 3` 永久放弃重连，直到物理插拔递增 `changes` 才重置；此外 `x1eSystemSleepWakeHandler` 在 `kIOMessageSystemWillSleep` 前未卸载活动 DP0 管线，短睡未掉 HPD 时 `portActive` 会残留失效状态。
  2. **AOC `CU34G2XP` 34 寸带鱼屏（原生 `3440×1440@59.973Hz`, `pclk=319750 kHz`）极其模糊**：
     - `2-lane HBR2 (5.4G x2)` 有效带宽 `360 MHz` 足以承载 `3440×1440@60`（`319.75 MHz`，88.8%），且本机 Linux `dri/128/kms` 实证该屏正由与 `X1ETypecDp.h` 相同的 `CTL_1 + LM_2/LM_3 (0x05a006b8) + MERGE_3D_1 + INTF_0 wide-bus (0x07080010 / 0x0028ad48)` 管线点亮；
     - 但 `modeFitsDpuLimits()` 硬编码 `hdisplay <= 2560` 且 `dp0MirrorCtl()` 额外限制 `hdisplay <= fVideo.v_width (2944)`，导致 3 条 `3440×1440` DTD 全部被拒、被迫回退到 EDID 里的 PbP 半屏模式 **`1720×1440@60`** 横向拉伸 2× 显示。
- **已落地修复**：
  1. **深睡自动重连外屏**：
     - [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp)：① `x1eSetHardwareWatchdogLocked()` 新增 `gX1EHwWdogBorrowed` 借用外部活动 GWDT（`value=1` 时刷新并借用而不返 `EBUSY`，`value=0` 时仅清借用标志而不关闭 `x1e-sleep` 护航，**无需重编 macOS 用户态 `/usr/local/libexec/x1e-dp0d` 即可立刻生效**，并同步惠及 `switchExternalRate()`）；② `x1eSystemSleepWakeHandler()` 在 `kIOMessageSystemWillSleep` 入口主动 `dp0MirrorCtl(14)` + `runCtrl(19)` 卸载活动 DP0，确保醒后无论扩展坞是否掉 HPD 均干净重建；
     - [x1e-dp0d.c](../../tools/stage1-kc/native-display/x1e-dp0d.c) + [test_dp0d.c](../../tools/stage1-kc/native-display/test_dp0d.c)：合入 macOS 侧 `postWakeGwdtBusy` (`EBUSY` 视为已有硬件看门狗保护) 改动。
  2. **解锁原生 `3440×1440@60`（及 4-lane `3840×2160`）与 HiDPI 硬件缩放**：
     - [X1ETypecDp.h](../../tools/stage1-kc/native-display/X1ETypecDp.h)：放宽 `modeFitsDpuLimits()` 至 `3840×2160`（`>2560` 要求 4 像素对齐）；放宽 `dpuExternalSizeValid()` 至输入 `5120×2560`（每 VIG 管线 `<=2560` QSEED4 上限，支持 `3440×1440` 原生、`1720×720 HiDPI` 及最高 `2560×1072@2x = 5120×2144` `41.9 MiB <= 48 MiB` 槽位）、输出 `3840×2160`；`dpuMirrorEnable()` 在 `split && dual` 下改用 `part * mixerWidth` 消除首帧镜像 `VIG_3` 跨越 `LM_2/LM_3` 分界；
     - [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp)：`dp0MirrorCtl()` 解除 `hdisplay <= fVideo.v_width` 限制并对 `>2560` 强制校验 `Split | DualFetch | WideBus`。
- **验证与新版真 `26C60` KC 产物（2026-12-21 `实测` PASS，待用户确认部署 `/boot` ESP）**：
  - Linux ASan+UBSan（`-O2 -Wall -Wextra -Werror -fsanitize=address,undefined`）：`test_typec_dp: ALL_PASSED`（新增实采 AOC `CU34G2XP` `3440×1440@60` 选模、`intf_0` `0x07080010/0x0028ad48/0x00004650/0x07070050` 与 `dp_link` `MVID=0x95e2/NVID=0xfd20` 逐位比对、以及 `5120×2144` HiDPI + `LM_2/LM_3` 校验）、`test_dp0d: ALL_PASSED`；
  - `X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 产物：
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho` SHA-256：**`1e81b49c5df70ea49f08343ded0ef940eb54cbab412cc69a15323c47aeb1c313`**（`Darwin 27.3.0` / `x1e_sleep_pd_mode` / `X1EGpuSmmuFaults` / `borrowed active external GWDT` / `PreSleep detached external DP0` 全含）；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.adt` SHA-256：`434945d771762ed64a97a399d9f2c9cd7f59c96f8230edbb6f918b388fb345f6`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.gpuaddon` SHA-256：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.trustcache` SHA-256：`d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
    - `verify_stage1.py` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；`check-bootargs-len.py` -> `370/1023 bytes`。

### 4.8 `1e81b49c` 真 `26C60` KC macOS 实机上线验收（2026-12-21 `20:40–20:43` `实测` PASS，待补 1 次带坞合盖深睡复测）
- **内核与基础稳态核验（`实测` PASS）**：
  - `boottime`: `2026-12-21 20:40:16`，`Darwin Kernel Version 27.3.0 ... 26C60`（`kern.uuid=E8697A6E-F0DB-3B5B-8404-59E58BFA82B4`）；
  - `debug.x1e_sleep_pd_mode: 4`、`machdep.x1e_sleep: enable=1 psci=1/0x10001 feat=0x3 rpmh=0x42/flushed pdc=3/0x30000`、`debug.x1e_dpu_sleep_stats: mode=1 edp_d3=1`、`debug.x1e_dp_combo: 1`、`debug.x1e_vpu_status: st=0 mvs0=0MHz [idle]`；
  - `en0` Wi-Fi 正常在线（`ping 223.5.5.5` 3/3 零丢包 `11.5–12.8 ms`），`x1e-npud`（`pid=275`, `READY mhz=1402`）与 `x1e-aned`（`pid=278`, `ANEDriver IOKit tunnel connected`）正常拉起。
- **AOC `CU34G2XP` 原生 `3440×1440@60` + HiDPI + 同口 USB3 共存实测（`实测` PASS）**：
  - `/var/log/x1e-dp0.log` 与 `debug.x1e_dp0_status`（Port 0 反插 `o=1, m=3, pin=4, hpd=1`）：
    - `dp0 ctrl=2 ps8830 port=0 ... before=23.85.00 target=23.87.00 after=23.87.00`；
    - `dp0 ctrl=3 ... dpcd=12.14.c2.01 lttpr(0)=20.1e.80.55 ... mfg=AOC prod=0xb206 name='CU34G2XP' 3440x1440@59.973Hz pclk=319750kHz`；
    - `dp0 ctrl=4 lt 5.4x2F rc=0 stage=3 cr=1 eq=1 tps3 st=77.00.81 ... lttpr(c=1 m=55->55 s=0 nt=-73/1/0)`；
    - `dp0 ctrl=16 desktop prepared 3440x1440 pclk=319750 mvid=38370 nvid=64800`；
    - `dp0 ctrl=13 extend on port=0 intf=0 opt=0x6fd300 te=1 frames/s=59 line=76->1408 und0=0 intr=0x2000500 flush=0x40004 fsr=0x400 undInt=0 ... dp(rdy=0x8001 st=0x80 p0te=0 ls(0)=77.00.81) pix(m=1279 n=10800 ok=1 wide=1)`；
  - `system_profiler SPDisplaysDataType` 与 CoreGraphics/WindowServer 实证：
    - `CU34G2XP: Resolution: 3440 x 1440 (UWQHD - Ultra-Wide Quad HD), UI Looks like: 3440 x 1440 @ 60.00Hz, Mirror: Off, Online: Yes`；
    - CoreGraphics 枚举含原生 `3440×1440 1x @ 60Hz (default)` 及 `1720×720 (3440×1440 px) 2x HiDPI @ 60Hz` 等缩放模式；
    - IORegistry `AppleParavirtDisplay (X1EExternalDisplay)`：`X1EExternalOnline=Yes`、`X1EExternalFetch=Yes`、`X1EExternalHz=60`、`X1EExternalLatchTimeouts=0`、`X1EDpuFlips` 持续递增（`1840 -> 1920`）、`X1EExternalSwaps`（`1841 -> 1921`）、`X1EExternalCursor=263`；
  - 同口 USB 3.0 共存：`VIA Labs USB3.0 Hub (2109:0817, Speed=3)`、`USB2.0 Hub (2109:2817, Speed=2)`、`Realtek RTL8153 (0bda:8153, en1, Speed=3)` 全程在线零掉线。
- **GPU SMMU 缺页修复与稳定态核验（`实测` PASS）**：
  - `NativeAdrenoGpuPublished` 实时导出新属性 **`X1EGpuSmmuFaults = 0`**（证实已运行 `1e81b49c` KC），`X1EGpuResets=0`、`X1EGpuRecoveryFailures=0`、`X1EGpuRecoveryEpoch=0`、`X1EGpuPoisoned=No`、`X1EGpuManifestFlexSubmits=22936`、`X1EGpuIrqFence=22402`、`X1EGpuIrqTimeouts=0`、`X1EGpuDcvsFailedVotes=0`、`X1EGpuPreempt: mode=1 active=1 dead=0 trig=2 comp=2 tmo=0`；
  - `WindowServer` `NativeAdrenoUserClient` 正常映射运行（`mappedMiB=460, mapFails=0, mappedBos=305`），开机以来内核与 `WindowServer` 日志零 `HFI corrupt rsp` / `FAST HANG` / `CB0_FSR` / `StaleGeneration`。
- **macOS 宿主 UBSan 全套单测复核（`实测` PASS）**：
  - `test_typec_dp`、`test_dp0d`、`test_gpu_slumber`、`test_gpu_dcvs`、`test_gpu_route2`、`test_gpu_pt_2m` 全部 `ALL PASSED`（`-O2 -Wall -Wextra -Werror -fsanitize=undefined`），`check-bootargs-len.py` `370/1023 bytes`。
- **仅余待现场执行验证项（1 项）**：
  - 当前 `machdep.x1e_sleep` `count=0`（尚未在 `1e81b49c` 上做合盖深睡），且 `/usr/local/libexec/x1e-dp0d` 仍为 `Dec 15` 旧版二进制（正好可直测内核 `X1EGopDisplay.cpp` `gX1EHwWdogBorrowed` 借用外部 GWDT 兜底是否生效）：待保持扩展坞插着执行 1 次**合盖深睡 → 开盖唤醒**，核对内核日志出现 `PreSleep detached external DP0` / `borrowed active external GWDT` 且外屏 `CU34G2XP` 在醒后 180 s 内**无需拔插自动重亮 `3440×1440@60`**。

### 4.9 `1e81b49c` 插外屏合盖睡眠崩溃（iSC `seq=142`）根因定位与修复（2026-12-21 已单测+重编真 `26C60` KC `2167d809` 待确认部署）
- **实测现象与根因（`实测`，`/dev/nvme0n1p8` iSC `X1ELOG01` `seq=142` L3425–L3655；停测范围：`1e81b49c` 下插外接显示器合盖睡眠，待升级 `2167d809` 后复测）**：
  - 紧接 4.8 实测执行带坞合盖深睡时发生崩溃/硬复位：
  - `x1eSystemSleepWakeHandler(kIOMessageSystemWillSleep)` 先执行 `dp0MirrorCtl(14)`（在 `IOSleep(32)+IOSleep(40)` 前就将 `gX1EDp0Mirror` 清零）再设置 `shared->systemSleeping = 1`，且 `x1eDp0PortSysctl` / `x1eDp0CtrlSysctl` / `x1eHbWdogSysctl` / `x1eHwWdogSysctl` 均未对 `systemSleeping` 加门禁；
  - iSC 日志完整记录到竞态时序：`PreSleep` 刚清零 `gX1EDp0Mirror`（L3512→L3514 间隙），尚未被冻结的 `x1e-dp0d` 读到 `portActive=0` 但 port 0 仍在线，当场在 **L3513** 武装 `debug.x1e_hb_wdog=20` 与 `debug.x1e_hw_wdog=1`（`WCS=0x0->0x3`），随后在 `PreSleep` 完成、GDSC 已 `collapsed=0x3`（L3519）后继续并发执行 5 轮 DP0 PS8830/AUX/EDID/Link Training，于 **L3638** 重新拉活外接 DP0（`desktop prepared 3440x1440 (rc=0)`）；
  - 紧接着 **L3642** `PMRD: tasks suspend` 冻结用户态，`x1e-dp0d` 未完成 `ctrl=13` 及看门狗撤防即被冻结，日志止于 `X1ENVMeBlock::setPowerState(kOff)` 睡前最后一次刷盘（L3655 `DK: allowPowerChange(2)`）：残留 20 s 心跳看门狗（`x1eHbWdogCb` 到期直调 `PE_halt_restart`）+ 100 s GWDT（抢走 `x1e_s2idle` 所有权）+ 已重新上电的 DP0 PHY/时钟共同导致睡眠崩溃。
- **已落地修复（无需替换 macOS 用户态 `/usr/local/libexec/x1e-dp0d` 即可生效）**：
  - [X1ETypecDp.h](../../tools/stage1-kc/native-display/X1ETypecDp.h)：新增可单测纯函数 `dpCtrlAllowedWhileSleeping()`（仅放行 `8/14/15/19` 卸载/只读快照，拒绝全部激活/训练命令）与 `dpPortSysctlValue()`（睡眠态返回 `0` 隐藏端口）；
  - [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp)：
    1. `kIOMessageSystemWillSleep` 改为**先**设 `shared->systemSleeping = 1` 与 `sleepQuiesceMask |= (1<<0)`，**再**卸载 DP0（覆盖 `pipeActive || linkTrained || desktopPrepared || route.saved || retimerSaved`），**紧接着**调用 `x1eDisarmWatchdogsForSleep()` 强制撤防任何已武装的 `hb_wdog` 与驱动自有 `hw_wdog`；补齐 `kIOMessageSystemWillNotSleep` 防御清零；
    2. `x1eDp0PortSysctl` 睡眠态返回 `0`；`x1eDp0CtrlSysctl` / `dp0MirrorCtl(13)` / `x1eDpUsbSysctl` / `x1eHbWdogSysctl` / `x1eHwWdogSysctl` 在 `systemSleeping=1` 时拒绝所有新激活与新武装（返 `EBUSY`，允许写 `0` 撤防）；`x1eHbWdogCb` 睡眠态忽略不重启；
  - [X1EExternalDisplay.h](../../tools/stage1-kc/native-display/X1EExternalDisplay.h)：`switchExternalRate()` 入口在 `systemSleeping=1` 时返 `kIOReturnNotReady`；
  - [test_typec_dp.cpp](../../tools/stage1-kc/native-display/test_typec_dp.cpp) + [test_dp0d.c](../../tools/stage1-kc/native-display/test_dp0d.c)：新增睡眠门禁与 `sleepDetachAndWake` / `sleepRaceMidConnect` 回归场景。
- **验证与新版真 `26C60` KC 产物（2026-12-21 `实测` PASS，待用户确认部署 `/boot` ESP 后复测带坞合盖深睡）**：
  - Linux ASan+UBSan（`-O2 -Wall -Wextra -Werror -fsanitize=address,undefined`）：`test_typec_dp: ALL_PASSED`、`test_dp0d: ALL_PASSED`、`test_clamshell_policy: ALL PASS`、`test_sleep_board_power: ALL X1E SLEEP HOST TESTS PASSED (ASan+UBSan)`；
  - `X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 产物：
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho` SHA-256：**`2167d809033c898498e717ea6cfb8611802666cacea6e502ab83ca0d7acd725e`**（含 `Darwin 27.3.0` / `x1e_sleep_pd_mode` / `PreSleep detached external DP0` / `PreSleep disarmed active watchdogs` / `[X1E-HB-WDOG] ignored while systemSleeping=1`）；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.adt` SHA-256：`1687ede49ec022d52c67635e75ee5bd2978bc189a132c58cc95605c1fda21924`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.gpuaddon` SHA-256：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
    - `build/xnu-x1e/26C60/efi/kc-x1e.macho.trustcache` SHA-256：`d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
    - `verify_stage1.py` -> `ALL STAGE 1 OFFLINE CHECKS PASSED.`；`check-bootargs-len.py` -> `370/1023 bytes`。
