---
id: B04
title: USB4 / 雷电 4（Thunderbolt 隧道）上游合入风险评估与跟踪
status: backlog
priority: P3
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - config/unixnu.toml
  - tools/stage1-kc/build-kc-x1e.sh
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage1-kc/native-display/X1EPanPort.h
  - tools/stage1-kc/native-display/X1ETypecDp.h
  - tools/stage1-kc/native-display/test_typec_dp.cpp
  - tools/stage1-kc/native-usb/X1EUsbXhci.cpp
  - tools/stage1-kc/native-usb4/*
  - tools/stage1-kc/verify_26c60.py
  - tools/stage5-wifi/make-wifi-addon.py
  - tools/usb4/*
updated: 2026-12-21
---

# B04：USB4 / 雷电 4（Thunderbolt 隧道）上游合入风险评估与跟踪

> **当前策略**：上游已于 `c0d3d98`（`2026-12-20`）将三口 USB4 / 雷电 4 驱动正式开源合入 `main`（opt-in `X1E_USB4=1`，默认 `0`）。经对 `c0d3d98` 全量源码与本分支 `dev`（`8751fdf`）的交叉审计，结论为：**仅合入源码且保持 `X1E_USB4=0` 几乎零风险；但编译并运行期启用（`X1E_USB4=1` + `x1e-usb4=7`）对本机日用稳态（外接 Type-C 显示器/USB3、PR #29 原生深睡、`T03` 续航优化）存在中高风险，且当前功能尚不含 PCIe/USB3/DP 隧道，建议暂缓合入日用 KC，按需走独立实验启动项或待上游隧道与电源管理完善后再评估。**

---

## 1. 上游 `c0d3d98` 变更范围与功能现状（上游文档 + 源码实测）

- **提交**：`c0d3d9870e02ab16f64d8cd9a497426002b2ec89`（`feat(usb4): open-source 3-port USB4/Thunderbolt 4 driver (opt-in X1E_USB4=1)`），共 **56 个文件，+12,244 / -66 行**。
  - 新增：`tools/stage1-kc/native-usb4/`（36 个文件）、`tools/stage1-kc/native-display/X1EPanPort.h`、`tools/usb4/{firmware.py,extract-uc-fw.sh}`。
  - 修改既有核心文件：`build-kc-x1e.sh`、`X1EGopDisplay.cpp`、`X1ETypecDp.h`、`test_typec_dp.cpp`、`X1EUsbXhci.cpp`、`verify_26c60.py`、`make-wifi-addon.py`、`config/unixnu.toml` 及三语文档。
- **已实现能力（上游文档）**：
  - Port 0/1/2 三口 Host Router 冷启与待机雷电树发布（`SPThunderboltDataType` 枚举 `Bus 0/1/2`，`Qualcomm 0x05C6:0x0938`）；
  - 40 Gb/s CL0 建链、双向 XDomain 发现、非阻塞系统信息雷电面板；
  - `ThunderboltIP` 雷电网桥（独立 `X1EUsb4Net : IOEthernetController`，实测单向 Yoga→Mac `380.13 MiB/s / 3.189 Gbps`）；
  - 基础热插拔自动拉起/断链监控。
- **尚未实现（上游文档 + 源码实测）**：
  - **无 PCIe 隧道**（不支持雷电硬盘盒 / 外置 PCIe 扩展坞 / eGPU）；
  - **无 USB3 隧道**与 **DP 隧道**（不支持雷电扩展坞下的高速 USB3 / 显示器串联）；
  - 动态并发多口压测仍在推进中。

---

## 2. 合入风险逐项源码审计（相对 `dev` `8751fdf`）

### 2.1 编译/运行期隔离度（低风险，条件是 `X1E_USB4=0`）
- **实测（源码）**：`X1EGopDisplay.cpp`、`X1EUsbXhci.cpp`、`X1ETypecDp.h` 的改动均包裹在 `#if X1E_USB4_HANDOFF` 下；`build-kc-x1e.sh` 中 `X1E_USB4` 默认 `0`。
- **外部依赖检查（实测）**：`X1EUsb4` 仅复用既有 `QcomRpmh.c/h`、`X1EPlatformShared.h`（本分支仅在结构体尾部追加字段，偏移完全兼容）、`IONetworkingFamily` 的 `IOEthernetController`（不依赖 `X1EWifiEthernet.h`）以及 `x1e-typec-pan=3`（本分支 `X1EGopDisplay.cpp:5757` 已内置默认 `3`），**不强依赖上游未合入的其他 PR（#27/#28/#44/#45/#46）**。

### 2.2 Git 合并冲突面（低-中风险，手工可控）
- **实测命令**：`git merge-tree --write-tree --merge-base=c0d3d98^ HEAD c0d3d98`
- **实测结果**：
  - `build-kc-x1e.sh`、`X1ETypecDp.h`、`test_typec_dp.cpp`、`verify_26c60.py`、`make-wifi-addon.py` 及全部 36 个 `native-usb4/*` 文件**零冲突**；
  - 仅 3 个非文档文件有文本冲突：`tools/stage1-kc/native-display/X1EGopDisplay.cpp`、`tools/stage1-kc/native-usb/X1EUsbXhci.cpp`、`config/unixnu.toml`（外加 `docs/` 9 个文件）。冲突源头主要是本分支新增的 PR #29 深睡协调与 `T03` 省电改造，均为边界清晰的增量块，手工移植难度低。
- **启动参数门禁**：本分支日用 `unixnu.toml` 仅约 `370 / 1023 B`，追加 `x1e-usb4=7` 远低于 `1023 B` 红线（上游 `macos-usb4` 已达 `1020 / 1023 B`）。

### 2.3 Type-C DP 外接屏与 USB3 端口互斥 / 掩码不一致（高风险 · 运行期功能回归）
- **实测（源码）**：
  1. **开启 `x1e-usb4=7` 会屏蔽全部三个 Type-C 口的 DP Alt-Mode**：`X1EGopDisplay.cpp` 将 `gX1EDpConnectors.reservedMask` 设为 `portMask`（允许 `0x7`），`X1ETypecDp.h` 中 `DpConnectors::excludes(index)` 会丢弃这三个口的 PAN 更新并在 `dp0MirrorCtl`/`runCtrl` 直接返回 `EBUSY`。即启用 `x1e-usb4=7` 后，**三个口均无法使用现有 C-to-DP / C-to-HDMI 外接显示器**。
  2. **DWC3 xHCI 隔离掩码与 `X1EUsb4` 存在不一致**：`X1EUsbXhci.cpp` 中写的是 `gUsb4PortMask = ((portMask & ~0x5u) == 0u) ? portMask : 0u;`：
     - 设为 `x1e-usb4=1` / `4` / `5` 时，对应口的 DWC3 xHCI 从启动期**永久隔离**（整次启动内不再释放），对应口普通 USB-C 外设全部失效；
     - 设为 `x1e-usb4=7` 时，`7 & ~5 != 0` 导致 `gUsb4PortMask = 0` 且 `gExcludedBus = 0`，三个 DWC3 控制器全部保持上线，而 `X1EUsb4` 在检测到 `mux==4` 后会操作同口 QMP PHY、`usb30Gdscr`、`phyGdscr`、`usb3PhyBcr` 及 PS8830 Retimer，**与活跃的 DWC3 及本分支 `usbU3GuardianThread` / `usbPreSleepFn` 存在硬件争用风险（推断）**。

### 2.4 与 PR #29 原生深度睡眠（`pd_mode=4`）的兼容性隐患（高风险）
- **实测（源码） + 推断**：
  1. **无同步休眠排空钩子**：`X1EUsb4` 未注册 `kIOMessageSystemWillSleep` 或 `X1EPlatformShared` 的同步 `preSleepFn`/`postWakeFn`，仅靠 `keepaliveEntry` 后台线程异步轮询 `sh->systemSleeping` 触发 `handleHotplugDetach()`（内部含 `IOSleep(20) + IOSleep(40)`），与本分支 `x1eSystemSleepWakeHandler` 进入 `PSCI_SYSTEM_SUSPEND` 的时序存在竞态窗口。
  2. **睡眠时不下电且 RPMh 永不撤票**：`handleHotplugDetach()` 仅断 MCU / 停环，**不调用 `r1PowerOffPort()`**；且 `votePhyRails()`（`X1EUsb4R1Kernel.h:407-477`）对 `ldoj1`/`ldod2`、`ldoj2`、`xo.lvl=3` 与 6 个 BCM（`CN0/SH0/MC0/SN0/SB0/US0`）投永久活跃票（注释明确写“下电时绝不撤销”）。一旦触发过 USB4 冷启，**可能阻止 XO/域休眠或拉高 `pd_mode=4` 深睡待机功耗（推断）**。
  3. **跨 `pd_mode=4` 唤醒后 SMMU 上下文失配风险**：`setupSmmuForSid()` 仅首次配置一次（`if (smmuReady) return true;`），`handleHotplugDetach()` 既不关电也不清 `smmuReady`。若深睡整簇断电/域复位清除了 APPS SMMU-500 对应 Bank/SMR 配置，醒后 `attemptHotplugReconnect()` 直接重启 NHI DMA **可能触发 SMMU Fault 或 SError（推断）**。

### 2.5 与 `T03` 功耗/续航优化的冲突（中风险）
- **实测（源码）**：
  - 启用 `x1e-usb4=7` 后，即便**不插任何雷电设备**，常驻线程 `x1e-usb4-auto`（`X1EUsb4.cpp:277`）也会每 `250 ms`（`4 Hz`）轮询三口 PAN；
  - 插线拉起主机路由器后，`keepaliveEntry` 在活跃尾段采用 `2 µs` / `10 µs` 忙等退避，空闲期用 `20 ms` `assert_wait_timeout`（`50 Hz`），若中断未挂或风暴回退则退化为 `IOSleep(1)`（**`1,000 Hz` 轮询**）；外加前述永久 RPMh 投票与断链不关 GDSC，会直接抵消 `T03` 刚刚压降的唤醒与空载功耗成果。

### 2.6 固件提取强校验前置条件（中风险 · 部署前置）
- **实测（源码）**：`tools/usb4/firmware.py` 要求从只读挂载的 Windows 11 分区提取 `QcUsb4Filter8380.sys`（偏移 `0x4B9C0`、长度 `40,816 B`），并**硬编码校验 SHA-256**（`cd4f5929b51f2dbb0b583693ff8d024521c87f0d2e45c7adc142fed976650b99`，对应版本 `1.0.4458.2600`）。若本机 Windows 驱动版本不同，提取脚本会直接报错拒绝。
- `make-wifi-addon.py` 的 `gpuaddon` blob 上限为 `16` 个；本分支当前最多打包 `10` 个（3 Wi-Fi + 3 BT + 3 supplicant + 1 join.txt），加入 `x1e-usb4-uc.bin` 后为 `11 / 16`，容量充足。

---

## 3. 建议落地方案

1. **当前推荐（零风险）**：**暂不启用到日用 `macos` KC**，维持 `T03` 功耗优化与现有稳态为第一优先级；等待上游补齐 PCIe/USB3/DP 隧道及睡眠下电路径后再统一合入。
2. **若需提前尝鲜雷电网桥（隔离验证方案）**：
   - 先在 Linux 侧核对本机 Windows 分区 `QcUsb4Filter8380.sys` 是否通过 `firmware.py --check-only` SHA-256 校验；
   - 合入 `c0d3d98` 时保持默认 `X1E_USB4=0`，仅在实验构建时以 `X1E_USB4=1` 产出独立实验 KC，并在 `unixnu.toml` 新增独立 `macos-usb4` 启动项（建议先用单口如 `x1e-usb4=1` 保留另外两口给 DP/USB3）；
   - 若未来要转正进日用 KC，必须先补齐：① `X1EPlatformShared` 同步 `usb4PreSleepFn`/`usb4PostWakeFn` + 休眠真下电与醒后 SMMU 重建（验证 PR #29 `pd_mode=4` 100% 通过）；② 修复 `X1EUsbXhci.cpp` 的 `0x5u` vs `0x7u` 掩码与动态端口交接；③ 验证空口零唤醒与功耗回归。
