# Snapdragon-Hackintosh (`dev`) 任务看板与多 Agent 协作入口

> **机型 / 系统**：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB）· macOS 27.3（`26C60` / Darwin `27.3.0`）  
> **当前分支**：`cockyleon/Snapdragon-Hackintosh` `dev`  
> **上游参考**：`sqlsec/Snapdragon-Hackintosh` `main`（已合入至 `5057ceb` 全量闭环；上游最新 `f3b09b6`，增量 3 提交见 `T05`）  
> **最后更新**：2026-12-20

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

> **日用稳态无阻塞项**：原 `T02`（NPU 全算子）与 `T03`（上游 `5057ceb` 统一 `26C60` KC / GPU Slumber / NPU 全栈）已于 2026-12-20 全部实机闭环并归档至 `docs-dev/archive/`。当前新重点为评估移植上游 PR #29 深度睡眠（`T06`）与合入上游 `6ba03ad` 硬件修复（`T05`）。

| 优先级 | 任务 ID | 任务名称 | 运行环境 | 涉及重编 KC / ESP | 当前状态 | 任务文档 |
| :---: | :--- | :--- | :---: | :---: | :--- | :--- |
| **P1** | `T06` | 上游 PR #29（`iicto` 原生深度睡眠 `PSCI_SYSTEM_SUSPEND` + RPMh + PDC）移植评估 | Linux → macOS | 🔧 `a67aca17` KC + `boot.sh` 防撞修复已部署待复测 | **`pd_mode=0 + rpmh_mask=0x42` 与醒后 Wi-Fi 全通，完成 `PAN` + SBSA GWDT + `pd_mode=4` 回退重编 `a67aca17` KC，并修复 21:59 解锁后 15 s CDSP/VPU 撞车硬重启**（分支 `exp/deep-sleep-pr29`，`unixnu.toml` `375/1023 B`）：① `4437ff81` 实测 `pd_mode=0/rpmh=0` 与 `pd_mode=0/rpmh=0x42` 全通；② `90d8045` + `efed29c` 补齐 `msr PAN, #1`/`AMAIR_EL1`、对调 SBSA GWDT 物理基址（`CTRL=0x1C840000` / `REFRESH=0x1C850000`）并收口 `pd_mode=4` 回退 Retention，重编 `a67aca17` KC 部署 `/boot`；③ 21:59 实测解锁后 15 s 硬重启经 iSC 环（`seq=30`）排除睡眠代码，定位为 `x1e-cdsp-npu-boot.sh` 开机 `sleep 60` 在 55 s 延迟解锁后撞上 `VPU33` `sid=0x107` 4K 会话；已升级 `tools/cdsp-npu/boot.sh` 为“等用户登录(`Dock`+`/dev/console`) → 静置 45 s → VPU 连续 10 s 零变化后再拉 PAS”（6/6 单测 PASS）并同步部署至 macOS `/usr/local/libexec/`。下一步：重启进 macOS 验证稳定进桌面并复测 `pd_mode=1..4` | [06-deep-sleep-pr29-iicto.md](todo/06-deep-sleep-pr29-iicto.md) |
| **P2** | `T05` | 上游 `sqlsec/main` 新提交（`5057ceb..f3b09b6`）及社区 PR 精选合入 | Linux → macOS | ✅ 已随 `T06` 实机通过 | **macOS 实机验收通过**（基于 `fe9d493c` KC）：`0045 mockfs`（`maxtypenum=29`、`lsvfs 0.006 s`）、6 路 SMMU `0x68`、`SnapI2CHID` 队列与 PTP、35 pt 紧凑菜单栏（`topInset=35.0`）+ 原版 `MenuBarAgent`、PR #26 门禁及 PR #30 `X1ERoundedCorners`（已安装 `/Applications/X1ERoundedCorners.app` 并实机运行通过）全绿；修复 `test_compact_menubar.py` macOS 软链路径后 `tools/macos` 11/11 PASS | [05-upstream-sync-f3b09b6.md](todo/05-upstream-sync-f3b09b6.md) |
| **P2** | `T01` | NativeMetal `91d38c1` 可选迁移与 golden / 性能对照 | Linux → macOS | ❌ 仅 `bundle` + `vol=1` | 分层路由缺陷已修通（9/9 + 5/5）；当前日用已切至含 NPU 分流的 `v59` (`55652b94`)，后续若升 `91d38c1` 需先移植 `X1ENpuOffload` 再做 golden / 性能对比 | [01-native-metal-91d38c1-gmem-layers.md](todo/01-native-metal-91d38c1-gmem-layers.md) |

---

## 三、明确暂缓 / 长线任务（`docs-dev/backlog/`）

| 优先级 | 任务 ID | 任务名称 | 暂缓原因 | 任务文档 |
| :---: | :--- | :--- | :--- | :--- |
| **P3** | `B04` | USB4 / 雷电 4（Thunderbolt 隧道） | 上游处于实验性独立构建（已通三口冷启/CL0/XDomain/雷电网桥 3.189 Gbps），代码尚未合入公开仓库或日用 KC，待开源后第一时间评估 | [04-thunderbolt4-usb4-upstream-watch.md](backlog/04-thunderbolt4-usb4-upstream-watch.md) |
| **P3** | `B01` | 早期 S2Idle 阶段 2–4 深度睡眠（已转 `T06`） | 阶段 1 已通，阶段 2 卡死于 `WillSleep`；现已转向评估上游 PR #29 完整方案（见 `T06`） | [01-s2idle-stage2-4-sleep.md](backlog/01-s2idle-stage2-4-sleep.md) |
| **P3** | `B02` | USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo） | 需防重置同口活动 USB 3.0；日常可用纯 C-to-HDMI/DP（`mux=2`）绕过 | [02-typec-dock-hdmi-2lane-combo.md](backlog/02-typec-dock-hdmi-2lane-combo.md) |
| **P3** | `B03` | 同 Apple ID AirDrop「我的设备」 | 苹果服务端对无 SEP 机型返回 `FTErrorDomain 6001` 且 macOS 27.3 迁至 Swift `AirDropNW` | [03-airdrop-same-account-limit.md](backlog/03-airdrop-same-account-limit.md) |
| **P4** | `B05` | 802.1X 企业网定向快切耗时补测与杂项清理 | 最低优先级；802.1X 主功能已通，待偶遇企业网环境顺手补测即可 | [05-wifi-8021x-fast-switch-retest.md](backlog/05-wifi-8021x-fast-switch-retest.md) |

---

## 四、已完成 / 已毕业模块（`docs-dev/done/`）

- **[SUMMARY.md](done/SUMMARY.md)**：全部已毕业子系统一页速查表（日用稳态开关 + 回归核对命令）
- **[display-gpu-metal.md](done/display-gpu-metal.md)**：90 Hz 显示、GPU DCVS / Slumber / 抢占恢复、Metal 前端、Live Photo / XR10 修复、26C60 灵动岛空闲隐藏
- **[cpu-thermal-ec-power.md](done/cpu-thermal-ec-power.md)**：CPU `schedutil (gov=4)`、EC 风扇 I2C5 自愈、自动亮度/原彩、合盖息屏防误触、电池健康 / 充电上限 / `AppleSMC type-0/1`
- **[wifi-bt-airdrop.md](done/wifi-bt-airdrop.md)**：Wi-Fi 开机自动连 / 802.1X 企业网 / 定向快连 / 醒后保活、AWDL、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0`
- **[usb-camera-storage-nvram-icloud.md](done/usb-camera-storage-nvram-icloud.md)**：USB 扩展坞 / `RTL8153` 千兆有线网卡、内置摄像头 `X1ECamera` + `'usb '` CMIO、双 Bank NVMe NVRAM 跨重启持久化、iCloud / `FairPlayIOKit` / `X1EEAN`、`nullfs`、`test_x1e_s2idle.sh` macOS 兼容
- **[cdsp-npu-bringup-and-apps-mem.md](done/cdsp-npu-bringup-and-apps-mem.md)**：Hexagon CDSP 全栈（冷启自动拉起、`irq=1/coherent=1`、`apps_mem` ABI v2、ABI `0x00010019` `2.057 TFLOPS` FP16 / `2.221 TFLOPS` 8 层 VTCM / `142.7 GOPS` W8A8、实况文本 6/6 与 Metal 24 层 1.69–1.72× 分流、`SIGKILL` & 15 s 空闲）

---

## 五、通用参考与历史归档

- **[ENV-AND-RULES.md](ENV-AND-RULES.md)**：双端环境备忘、硬性红线（APFS 单卷规则、DarwinBoot 1023 B 限制、SSH 拉上游、macOS UBSan、iSC 日志拉取）
- **[archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md](archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md)**：已闭环归档 — NPU `SIGKILL` `?E+`、W8A8、Method 8 校验与 `GEMM_FP16 1024³` 4 MiB VTCM 跨页修复全过程记录
- **[archive/T03-upstream-sync-5057ceb-20261220.md](archive/T03-upstream-sync-5057ceb-20261220.md)**：已闭环归档 — 上游 `5057ceb` 统一 `26C60` KC 合并、Metal 重入死锁修复（含 [补丁](archive/T03-metal-npu-reentry.patch) 与 [回归程序](archive/T03-metal-npu-regression.m)）、GPU Slumber 唤醒死锁根治全过程记录
- **[archive/VERIFY-DEV-20261215-1219.md](archive/VERIFY-DEV-20261215-1219.md)**：2026-12-15 至 2026-12-19 完整 36 章原始验收日志归档（只读历史参考）
- **[archive/NOTES-legacy.md](archive/NOTES-legacy.md)**：旧版 Fork 开发记录与 commit 明细归档（只读历史参考）
