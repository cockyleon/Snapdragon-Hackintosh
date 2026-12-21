# Snapdragon-Hackintosh (`dev`) 任务看板与多 Agent 协作入口

> **机型 / 系统**：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB）· macOS 27.3（`26C60` / Darwin `27.3.0` / KC `d9822857`）  
> **当前分支**：`cockyleon/Snapdragon-Hackintosh` `dev`（已固化 `x1e-sleep=1 x1e-gpu-slumber=1`、恢复 CPUIdle/OSI 与均衡 GPU DCVS，`unixnu.toml` `370/1023 B`）  
> **上游参考**：`sqlsec/Snapdragon-Hackintosh` `main`（已合入至 `f3b09b6` 精选 + 社区 PR #26 / #29 / #30 全量闭环）  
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

> **日用稳态全面毕业（无 P1 阻塞项）**：`T05`（上游 `6ba03ad` / `335271f` / PR #26 / PR #30）与 `T06`（上游 PR #29 原生深度睡眠 `PSCI_SYSTEM_SUSPEND` + RPMh + PDC + Wi-Fi 醒后自动重连 + WSA8845 2S 自愈 + CDSP 登录后静默守卫）已于 2026-12-20 合并回 `dev` 并全量实机闭环归档至 `docs-dev/archive/`。当前 `todo/` 保留 2 项可选升级与社区精选任务。

| 优先级 | 任务 ID | 任务名称 | 运行环境 | 涉及重编 KC / ESP | 当前状态 | 任务文档 |
| :---: | :--- | :--- | :---: | :---: | :--- | :--- |
| **P2** | `T02` | 社区精选借鉴（`dumike/yoga-83ed-macos-handoff` + `iicto` 音频降噪/控制栏） | macOS + Linux | 🔧 `d9822857` KC 已重编（合入 Wi-Fi `event 55` 与省电修复）待复测 | `168470ce` 实机验收：**A1(`platform-name`)/A2(`IORTC`)/A4(FastRPC)/AWDL/GPU 基线全绿**（零 Siri 崩溃）；已将 `f9de0ea` Wi-Fi `event 55` 修复（消除 `DriverUnavailable(37)`）与 `B06 §4` 省电修复（`unixnu.toml` 恢复 CPUIdle/OSI + GPU 默认均衡 DCVS）一并重编进 `26C60` KC (`d9822857`)，待进 macOS 复测冷启秒连与续航 | [02-community-cherry-picks-dumike-iicto.md](todo/02-community-cherry-picks-dumike-iicto.md) |
| **P2** | `T01` | NativeMetal `91d38c1` 可选迁移与 golden / 性能对照 | Linux → macOS | ❌ 仅 `bundle` + `vol=1` | 分层路由缺陷已修通（9/9 + 5/5）；当前日用已切至含 NPU 分流的 `v59` (`55652b94`)，后续若升 `91d38c1` 需先移植 `X1ENpuOffload` 再做 golden / 性能对比 | [01-native-metal-91d38c1-gmem-layers.md](todo/01-native-metal-91d38c1-gmem-layers.md) |

---

## 三、明确暂缓 / 长线任务（`docs-dev/backlog/`）

| 优先级 | 任务 ID | 任务名称 | 暂缓原因 | 任务文档 |
| :---: | :--- | :--- | :--- | :--- |
| **P3** | `B06` | 深度睡眠功耗继续下探（`VPU33`/`CDSP`/`USB` 睡眠门控与 `CXSD`/`AOSD` 探索） | 亮屏耗电三大元凶已全部落盘修复（动态壁纸 VPU33 旁路已实机验收 `-20.5 °C`、`unixnu.toml` CPUIdle/OSI 与 GPU 默认均衡 DCVS 已编入 `d9822857` KC 待复测）；深睡待补测无虚电 1–2 h 稳态基线后依次推进 `VPU33`/`CDSP`/`USB` 门控与 `CXSD`/`AOSD` | [06-deep-sleep-subwatt-and-aosd.md](backlog/06-deep-sleep-subwatt-and-aosd.md) |
| **P3** | `B04` | USB4 / 雷电 4（Thunderbolt 隧道） | 上游处于实验性独立构建（已通三口冷启/CL0/XDomain/雷电网桥 3.189 Gbps），代码尚未合入公开仓库或日用 KC，待开源后第一时间评估 | [04-thunderbolt4-usb4-upstream-watch.md](backlog/04-thunderbolt4-usb4-upstream-watch.md) |
| **P3** | `B02` | USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo） | 需防重置同口活动 USB 3.0；日常可用纯 C-to-HDMI/DP（`mux=2`）绕过 | [02-typec-dock-hdmi-2lane-combo.md](backlog/02-typec-dock-hdmi-2lane-combo.md) |
| **P3** | `B03` | 同 Apple ID AirDrop「我的设备」 | 苹果服务端对无 SEP 机型返回 `FTErrorDomain 6001` 且 macOS 27.3 迁至 Swift `AirDropNW` | [03-airdrop-same-account-limit.md](backlog/03-airdrop-same-account-limit.md) |
| **P4** | `B05` | 802.1X 企业网定向快切耗时补测与杂项清理 | 最低优先级；802.1X 主功能已通，待偶遇企业网环境顺手补测即可 | [05-wifi-8021x-fast-switch-retest.md](backlog/05-wifi-8021x-fast-switch-retest.md) |

---

## 四、已完成 / 已毕业模块（`docs-dev/done/`）

- **[SUMMARY.md](done/SUMMARY.md)**：全部已毕业子系统一页速查表（日用稳态开关 + 回归核对命令）
- **[display-gpu-metal.md](done/display-gpu-metal.md)**：90 Hz 显示、GPU DCVS / Slumber 三修加固 / 抢占恢复、DPU 暂停 + eDP D3/D0、Metal 前端、Live Photo / XR10、35 pt 紧凑菜单栏 + 原版灵动岛 + `X1ERoundedCorners`
- **[cpu-thermal-ec-power.md](done/cpu-thermal-ec-power.md)**：CPU `schedutil (gov=4)`、EC 风扇 I2C5 自愈、自动亮度/原彩、合盖防误触、电池健康 / 充电上限 / `AppleSMC type-0/1`、**PR #29 原生深度睡眠（99.90% APSS 整簇断电 / 0.214 s 秒醒）**、**WSA8845 2S UVLO + PA FSM 自愈**
- **[wifi-bt-airdrop.md](done/wifi-bt-airdrop.md)**：Wi-Fi 开机自动连 / 802.1X 企业网 / 定向快连 / **深睡 MHI M3 + 醒后 3.33 s 全自动重连**、AWDL、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0`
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
