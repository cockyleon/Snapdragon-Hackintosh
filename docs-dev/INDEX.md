# Snapdragon-Hackintosh (`dev`) 任务看板与多 Agent 协作入口

> **机型 / 系统**：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB）· macOS 27.3（`26C60` / Darwin `27.3.0`）  
> **当前分支**：`cockyleon/Snapdragon-Hackintosh` `dev`  
> **上游参考**：`sqlsec/Snapdragon-Hackintosh` `main`（全量基线 `b7eb8dd`，截至 2026-12-19 上游最新 `5057ceb`）  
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

| 优先级 | 任务 ID | 任务名称 | 运行环境 | 涉及重编 KC / ESP | 当前状态 | 任务文档 |
| :---: | :--- | :--- | :---: | :---: | :--- | :--- |
| **P1** | `T01` | NativeMetal `91d38c1` 分层渲染 GMEM 路由缺陷 | Linux → macOS | ❌ 仅 `bundle` + `vol=1` | macOS 专项 9/9 + 扩展 5/5 通过，待 golden / 同条件性能比对 | [01-native-metal-91d38c1-gmem-layers.md](todo/01-native-metal-91d38c1-gmem-layers.md) |
| **P1** | `T02` | Hexagon CDSP NPU `SIGKILL` `?E+` 死锁 + W8A8 精度/性能 | Linux → macOS | ❌ 仅 Data 卷 | **已全项验收闭环**（汇总入 `done/cdsp-npu-bringup-and-apps-mem.md`）：ABI `0x00010019` 实测 `GEMM_FP16 1024³` `2.057/1.396 TFLOPS`、`8LAYER_VTCM` `2.221 TFLOPS`、`W8A8` `142.7 GOPS`、`STRESS_HMX_500x` `fail=0`、15 s 空闲 & `SIGKILL` 回收、实况文本 6/6 与 Metal 24 层 1.69–1.72× 全通；加固版 `/usr/local/bin/x1e-npud`（`4a7f35c7...`）已正式安装并上线验通 | [02-cdsp-npu-sigkill-hang-and-w8a8.md](todo/02-cdsp-npu-sigkill-hang-and-w8a8.md) |
| **P1** | `T03` | 上游 `sqlsec/main`（`b7eb8dd..5057ceb`）差距评估与精选合入 | Linux / macOS | ❌ 已部署验通 | **已全项验收闭环**：`9a8a522`（GPU Slumber 开机门控/GX 保护）冷启直达桌面零卡 `X1EBacklight` 且 `pmset displaysleepnow` 实测 `entries=3 wakes=3 warm=3 cold=0 fail=0`（`4.86 ms` 热唤醒）；`60fe3e8`（`boot.sh` 300 s/420 s + ABI `0x00010019` + 加固 `x1e-npud`）冷启全自动拉起 NPU，Wi-Fi/GPU/`dasd`/实况文本/Metal 24 层全通，已推送 `origin/dev` | [03-upstream-sync-5057ceb.md](todo/03-upstream-sync-5057ceb.md) |
| **P2** | `T04` | 802.1X 企业网定向快切耗时补测与杂项清理 | macOS | ❌ 无 | 待企业网环境实测 | [04-wifi-8021x-fast-switch-retest.md](todo/04-wifi-8021x-fast-switch-retest.md) |

---

## 三、明确暂缓 / 长线任务（`docs-dev/backlog/`）

| 优先级 | 任务 ID | 任务名称 | 暂缓原因 | 任务文档 |
| :---: | :--- | :--- | :--- | :--- |
| **P3** | `B01` | S2Idle 阶段 2–4 深度睡眠 | 阶段 1 已通；阶段 2 卡死于 `WillSleep` 协调器触发看门狗 panic，已停测转长线 | [01-s2idle-stage2-4-sleep.md](backlog/01-s2idle-stage2-4-sleep.md) |
| **P3** | `B02` | USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo） | 需防重置同口活动 USB 3.0；日常可用纯 C-to-HDMI/DP（`mux=2`）绕过 | [02-typec-dock-hdmi-2lane-combo.md](backlog/02-typec-dock-hdmi-2lane-combo.md) |
| **P3** | `B03` | 同 Apple ID AirDrop「我的设备」 | 苹果服务端对无 SEP 机型返回 `FTErrorDomain 6001` 且 macOS 27.3 迁至 Swift `AirDropNW` | [03-airdrop-same-account-limit.md](backlog/03-airdrop-same-account-limit.md) |

---

## 四、已完成 / 已毕业模块（`docs-dev/done/`）

- **[SUMMARY.md](done/SUMMARY.md)**：全部已毕业子系统一页速查表（日用稳态开关 + 回归核对命令）
- **[display-gpu-metal.md](done/display-gpu-metal.md)**：90 Hz 显示、GPU DCVS / Slumber / 抢占恢复、Metal 前端、Live Photo / XR10 修复、26C60 灵动岛空闲隐藏
- **[cpu-thermal-ec-power.md](done/cpu-thermal-ec-power.md)**：CPU `schedutil (gov=4)`、EC 风扇 I2C5 自愈、自动亮度/原彩、合盖息屏防误触、电池健康 / 充电上限 / `AppleSMC type-0/1`
- **[wifi-bt-airdrop.md](done/wifi-bt-airdrop.md)**：Wi-Fi 开机自动连 / 802.1X 企业网 / 定向快连 / 醒后保活、AWDL、蓝牙 `BCM_4355` + BT 5.0 扩展广播 / `0xFDD0`
- **[usb-camera-storage-nvram-icloud.md](done/usb-camera-storage-nvram-icloud.md)**：USB 扩展坞 / `RTL8153` 千兆有线网卡、内置摄像头 `X1ECamera` + `'usb '` CMIO、双 Bank NVMe NVRAM 跨重启持久化、iCloud / `FairPlayIOKit` / `X1EEAN`、`nullfs`、`test_x1e_s2idle.sh` macOS 兼容
- **[cdsp-npu-bringup-and-apps-mem.md](done/cdsp-npu-bringup-and-apps-mem.md)**：Hexagon CDSP PAS 56 ms 拉起、同源固件对齐、`apps_mem` 反向 RPC 与 FP16/HMX/HVX 1.448 TFLOPS 首通

---

## 五、通用参考与历史归档

- **[ENV-AND-RULES.md](ENV-AND-RULES.md)**：双端环境备忘、硬性红线（APFS 单卷规则、DarwinBoot 1023 B 限制、SSH 拉上游、macOS UBSan、iSC 日志拉取）
- **[archive/VERIFY-DEV-20261215-1219.md](archive/VERIFY-DEV-20261215-1219.md)**：2026-12-15 至 2026-12-19 完整 36 章原始验收日志归档（只读历史参考）
- **[archive/NOTES-legacy.md](archive/NOTES-legacy.md)**：旧版 Fork 开发记录与 commit 明细归档（只读历史参考）
