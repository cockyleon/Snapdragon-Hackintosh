# Snapdragon-Hackintosh (`dev`) 任务看板与多 Agent 协作入口

> **机型 / 系统**：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB）· macOS 27.3（`26C60` / Darwin `27.3.0` / KC `1e81b49c`）  
> **当前分支**：`cockyleon/Snapdragon-Hackintosh` `dev`（已固化 `x1e-sleep=1 x1e-gpu-slumber=1`、恢复 CPUIdle/OSI 与均衡 GPU DCVS，`unixnu.toml` `370/1023 B`）  
> **上游参考**：`sqlsec/Snapdragon-Hackintosh` `main`（已合入至 `f3b09b6` 精选 + 社区 PR #26 / #29 / #30 全量闭环；最新 `c0d3d98` 三口 USB4/TB4 已完成源码级风险审计，见 `B04`）  
> **最后更新**：2026-12-21

本目录将所有**待办、长线暂缓、已完成模块与历史归档**按“一任务一文件”拆分，便于多 Agent 并行读取、独立认领和按任务回写，无需加载数百 KB 的单文件历史日志。

---

## 一、多 Agent 调用与协作协议（必读）

1. **最小上下文加载**：
   - 任意执行 Agent 启动时，**只读 2 个文件**即可开工：`docs-dev/ENV-AND-RULES.md`（全局红线与双端环境）+ **自己负责的单个任务文档**（`docs-dev/todo/<task>.md` 或 `docs-dev/backlog/<task>.md`）。
   - 仅当需要核对既有稳态基线或历史 SHA-256 时，再按需查阅 `docs-dev/done/<module>.md` 或 `docs-dev/archive/`。
2. **结果回写规则**：
   - 每次完成排查、实测、代码修改或上游合入后，**只更新对应任务文档**，按规范明确标注 `实测` / `上游文档` / `推断`。
   - 若某任务全部验收闭环，将关键结论汇总进 `docs-dev/done/` 对应子系统文档，删除或归档 `todo/` 对应文件，并同步刷新本页看板状态。
   - 更新后直接 `git add` 相关改动（勿提交未跟踪临时文件）、按 `【模块】【状态】...` 格式 `git commit` 到 `dev` 并 `git push origin dev`（涉及 `--force`、`main`/`upstream`、ESP/固件/启动项或只读 `/` 仍需先确认）。
3. **跨 Agent 并行边界**：
   - 允许多个 Agent 并行分析/修改互不重叠的子系统文件；
   - **禁止**两个 Agent 同时在 Linux 侧并发写同一 APFS 容器（`/dev/nvme0n1p4`）或并发跑 `build-kc-x1e.sh` / `deploy-esp.sh`。

---

## 二、活跃待办（`docs-dev/todo/`）

> **当前头号重点（P1）**：功能日用稳态（含 `T05`/`T06` 原生深度睡眠、802.1X 醒后自动重连、NPU、动态壁纸）已全部闭环，**现将「功耗与续航全链路优化」升格为 `T03`（P1）独立持续追踪**（亮屏已由 `16.3 W` 压至 `12.59 W`，目标 `< 7–8 W` 轻载办公与 `< 0.6 W` 深睡待机）。

| 优先级 | 任务 ID | 任务名称 | 运行环境 | 涉及重编 KC / ESP | 当前状态 | 任务文档 |
| :---: | :--- | :--- | :---: | :---: | :--- | :--- |
| **P1** | `T04` | **Wi-Fi 假连接断网黑洞 & 深睡醒后扬声器无声根治** | macOS + Linux | ✅ 待 Linux 重编 `26C60` KC | **双根因 100% 实锤定位**：① **扬声器无声**：`prepareForSystemSleep()` 断 `ldob15/ldob12` 清空 4 颗 WSA8845 易失寄存器（`kInitTable` / `CONFIG_2S` / `ANA_WO_CTL_0`），`resumeFromSystemSleep()` 未重调 `initWsa884xChip()`，实测 `audio_route_check.py` `detected=false` 且 `paRec=11/0`、`diag=5020000`；**已合入 `X1EAudioEngine.h` 醒后重初始化 + `sreq=62` 修复（UBSan 单测全绿）**；② **Wi-Fi 假连接黑洞**：`en0` 2h 内 3 次断流（`23:18–23:22` 4 分钟 `conn=0`、`2,732` SYN 重传、网关 ping `100%` 丢包、`tqm[4]=5415` 帧老化，同时 Beacon `-48 dBm` 仍达），因 `ath12k` STA kickout 仅报 `low_ack` 且被 `nw_wireless_event.c` 吞掉致死锁，叠加写死 `1.1.1.1/8.8.8.8` DNS 绕过 Clash TUN `any:53`；待 Linux 侧补 `ath12k` `wmi.c` STA 探活自愈并重编 KC | [04-wifi-blackhole-and-audio-post-sleep.md](todo/04-wifi-blackhole-and-audio-post-sleep.md) |
| **P1** | `T03` | **功耗与续航全链路专项优化（亮屏省电 + 深睡待机下探）** | macOS + Linux | ✅ `428d4f5a` KC 实机全绿验收通过 | **持续重点推进中（零性能损失 · 空闲硬件释放 + 内核唤醒源根治）**：**`428d4f5a` KC 五项核心改造已全部实机验收全绿**：① **`L2-6` `kernel_task` 唤醒大降 `~80%`（CPU `11.7% -> 5.2%`、`1,175 -> ~230 次/秒`）**，USB 3 路空口退避至 `200 ms`；② **`L2-3/S1-1` `VPU33` 空闲/睡眠自动断电**（冷启自动 `0 MHz [IDLE_OFF]` → HEVC 5/5 帧秒醒 `481 MHz` → 3 s 自动回关 `0 MHz`）；③ **`L2-2` NVMe `L1+L1SS`（`532/823 MiB/s` SHA256 PASS）+ Wi-Fi `L1`（`5/5` 零丢包）运行态热测全绿**；④ **原彩抗抖稳定器全绿**（`colEv=1217 -> reports=81` 砍 `93.3%` 唤醒，白点无偏紫/零跳变）；⑤ **`L2-1` CPUFreq `batt_eco` + 满血不限速上线**。下一步：拔电测真实亮屏功率降幅 | [03-power-battery-optimization.md](todo/03-power-battery-optimization.md) |
| **P2** | `T02` | 社区精选借鉴（`dumike/yoga-83ed-macos-handoff` + `iicto` 音频降噪/控制栏） | macOS + Linux | ✅ `d9822857` KC 全绿验收通过 | **`d9822857` 实机复测全绿**：A1(`platform-name`)/A2(`IORTC`)/A3(Wi-Fi 角色 + `event 55` 修复)/A4(FastRPC)/AWDL/GPU 快速自愈与省电 DCVS 全通；冷启 `28.2 s` 补发 `event 55` 自动连网，**首次在 `osi=1 + cpuidle=1` 下完成 `pd_mode=4` 深睡（`apss 99.88%`），802.1X 企业网醒后零手点全自动重连、GPU Slumber `warm=2 fail=0 (4.34 ms)`、NPU 与动态壁纸均全绿** | [02-community-cherry-picks-dumike-iicto.md](todo/02-community-cherry-picks-dumike-iicto.md) |
| **P2** | `T01` | NativeMetal `91d38c1` 可选迁移与 golden / 性能对照 | Linux → macOS | ❌ 仅 `bundle` + `vol=1` | 分层路由缺陷已修通（9/9 + 5/5）；当前日用已切至含 NPU 分流的 `v59` (`55652b94`)，后续若升 `91d38c1` 需先移植 `X1ENpuOffload` 再做 golden / 性能对比 | [01-native-metal-91d38c1-gmem-layers.md](todo/01-native-metal-91d38c1-gmem-layers.md) |

---

## 三、明确暂缓 / 长线任务（`docs-dev/backlog/`）

| 优先级 | 任务 ID | 任务名称 | 暂缓原因 | 任务文档 |
| :---: | :--- | :--- | :--- | :--- |
| **P3** | `B04` | USB4 / 雷电 4（Thunderbolt 隧道） | 上游已于 `c0d3d98` 开源（默认 `X1E_USB4=0`），但仅含 Host Router/XDomain/雷电网桥（缺 PCIe/USB3/DP 隧道）；运行期启用与 DP/USB3 端口独占、PR #29 深睡（无同步休眠钩子/RPMh 不撤票/SMMU 未重建）及 `T03` 续航存在中高风险，暂缓合入日用 KC | [04-thunderbolt4-usb4-upstream-watch.md](backlog/04-thunderbolt4-usb4-upstream-watch.md) |
| **P2** | `B02` | USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo + 通用/带鱼屏扩展桌面） | 🔧 **已修复 `1e81b49c` 带坞合盖深睡竞态崩溃（iSC `seq=142`）并重编真 `26C60` KC `2167d809` 待确认部署 `/boot` ESP**：① `1e81b49c` 已验收 `CU34G2XP` 原生 `3440×1440@60` + `1720×720@2x` HiDPI 与 `X1EGpuSmmuFaults=0` 全绿；② 实测带坞合盖触发 `PreSleep` 摘 DP0 后 `x1e-dp0d` 反扑重连与残留 `hb/hw_wdog` 致崩；③ 已改为 `PreSleep` 先置 `systemSleeping=1` 再摘 DP0 并强制撤防活跃看门狗，睡眠期隐藏 `x1e_dp0_port` 并拒绝 `x1e_dp0_ctrl`/看门狗/切刷新率重入。ASan+UBSan 全绿 | [02-typec-dock-hdmi-2lane-combo.md](backlog/02-typec-dock-hdmi-2lane-combo.md) |
| **P3** | `B03` | 同 Apple ID AirDrop「我的设备」 | 苹果服务端对无 SEP 机型返回 `FTErrorDomain 6001` 且 macOS 27.3 迁至 Swift `AirDropNW` | [03-airdrop-same-account-limit.md](backlog/03-airdrop-same-account-limit.md) |

---

## 四、已完成 / 已毕业模块（`docs-dev/done/`）

- **[SUMMARY.md](done/SUMMARY.md)**：全部已毕业子系统一页速查表（日用稳态开关 + 回归核对命令）
- **[display-gpu-metal.md](done/display-gpu-metal.md)**：90 Hz 显示、GPU DCVS / Slumber 三修加固 / 抢占恢复、DPU 暂停 + eDP D3/D0、Metal 前端、Live Photo / XR10、35 pt 紧凑菜单栏 + 原版灵动岛 + `X1ERoundedCorners`
- **[cpu-thermal-ec-power.md](done/cpu-thermal-ec-power.md)**：CPU `schedutil (gov=4)`、EC 风扇 I2C5 自愈、自动亮度/原彩、合盖防误触、电池健康 / 充电上限 / `AppleSMC type-0/1`、**PR #29 原生深度睡眠（99.90% APSS 整簇断电 / 0.214 s 秒醒）**、**WSA8845 2S UVLO + PA FSM 自愈**
- **[wifi-bt-airdrop.md](done/wifi-bt-airdrop.md)**：Wi-Fi 开机自动连 / 802.1X 企业网定向快切（`0.249 s` 关联 / `5.405 s` 全程）/ 定向快连 / **深睡 MHI M3 + 醒后全自动重连（含 802.1X `0.129 s` 关联 / `5.284 s` 零手点恢复）**、AWDL、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0`
- **[usb-camera-storage-nvram-icloud.md](done/usb-camera-storage-nvram-icloud.md)**：USB 扩展坞 / `RTL8153` 千兆网卡、内置摄像头 `X1ECamera` + `'usb '` CMIO、双 Bank NVMe NVRAM、iCloud / `FairPlayIOKit` / `X1EEAN`、`nullfs` + `0045 mockfs`、6 路 SMMU `0x68`、`SnapI2CHID` 队列/PTP、`check-bootargs-len.py` 门禁
- **[cdsp-npu-bringup-and-apps-mem.md](done/cdsp-npu-bringup-and-apps-mem.md)**：Hexagon CDSP 全栈（登录后 VPU 静默门禁自启、`irq=1/coherent=1`、SMMU `0x68`、`apps_mem` ABI v2、ABI `0x00010019` `2.057 TFLOPS` FP16 / `2.221 TFLOPS` 8 层 VTCM / `142.7 GOPS` W8A8、实况文本 6/6 与 Metal 24 层 1.69–1.72× 分流、跨 `pd_mode=4` 整簇断电存活）

---

## 五、通用参考与历史归档

- **[ENV-AND-RULES.md](ENV-AND-RULES.md)**：双端环境备忘、硬性红线（APFS 单卷规则、DarwinBoot 1023 B 限制、SSH 拉上游、macOS UBSan、iSC 日志拉取）
- **[research/dumike-yoga-83ed-handoff-audit.md](research/dumike-yoga-83ed-handoff-audit.md)**：`dumike/yoga-83ed-macos-handoff` 逐项源码级审阅与取舍指南（一页决策矩阵、A 类可拿补丁源码拆解、B 类工具手册、C 类已领先跳过项与 D 类设计取舍）
- **[archive/T06-deep-sleep-pr29-iicto-20261220.md](archive/T06-deep-sleep-pr29-iicto-20261220.md)**：已闭环归档 — PR #29 原生深度睡眠移植、GPU Slumber/WSA8845/PAN/GWDT/浅栈保护/CDSP 登录后守卫/Wi-Fi 醒后自动重连与 `3fd40792` 固化实机全过程记录
- **[archive/T05-upstream-sync-f3b09b6-20261220.md](archive/T05-upstream-sync-f3b09b6-20261220.md)**：已闭环归档 — 上游 `6ba03ad`（6 路 SMMU `0x68` / `SnapI2CHID` / `0045 mockfs`）、`335271f`（35 pt 菜单栏）、PR #26 门禁与 PR #30 `X1ERoundedCorners` 精选合入实机验收记录
- **[archive/B01-s2idle-stage2-4-sleep-superseded-20261220.md](archive/B01-s2idle-stage2-4-sleep-superseded-20261220.md)**：已取代归档 — 早期 S2Idle 阶段 2–4 调研记录（已被 `T06` PR #29 原生深度睡眠完整取代）
- **[archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md](archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md)**：已闭环归档 — NPU `SIGKILL` `?E+`、W8A8、Method 8 校验与 `GEMM_FP16 1024³` 4 MiB VTCM 跨页修复全过程记录
- **[archive/T03-upstream-sync-5057ceb-20261220.md](archive/T03-upstream-sync-5057ceb-20261220.md)**：已闭环归档 — 上游 `5057ceb` 统一 `26C60` KC 合并、Metal 重入死锁修复（含 [补丁](archive/T03-metal-npu-reentry.patch) 与 [回归程序](archive/T03-metal-npu-regression.m)）、GPU Slumber 唤醒死锁根治全过程记录
- **[archive/VERIFY-DEV-20261215-1219.md](archive/VERIFY-DEV-20261215-1219.md)**：2026-12-15 至 2026-12-19 完整 36 章原始验收日志归档（只读历史参考）
- **[archive/NOTES-legacy.md](archive/NOTES-legacy.md)**：旧版 Fork 开发记录与 commit 明细归档（只读历史参考）
