# VERIFY-DEV（已拆分为多 Agent 任务目录）

本文件原有 2,500+ 行单文件记录已于 **2026-12-19** 重构为按任务拆分的多文档结构，方便多 Agent 按需加载与并行协作，且历史内容零丢失：

- **2026-12-20 T02 / T03**　Linux 侧已完成 `dev` 与 `69c2099`（`5057ceb` + ABI v2 `apps_mem`）+ Metal 重入补丁 + `v10j` Method 8 长度校验/W8A8 修复的统一合并，构建并通过全部离线验证：统一 `26C60`（Darwin `27.3.0`）KC（`d2172117...`）与 DSP 载荷（`e83df2d5...`，ABI `0x00010018`，两段 4 KiB LOAD）。已完成 GPT/ESP 备份并部署至 `/boot`（恢复 `dev` `config/unixnu.toml` 340 B 放行 `dasd`、`dev` `DarwinBoot.efi` 及零闪烁 GPU/CPU/Wi-Fi 默认配置，仅设一次性 `BootNext`）与 Data 卷两处 `libx1e_npu_skel.so`，双端文档已同步并只读回读校验通过，待重启进 macOS 实机复验。
- **2026-12-19 T01 / T02**　T01 分层渲染专项通过。T02 第十七轮首次 W8A8 RPC 失败。Linux v10j 收紧 HVX 页尾写入；macOS 实测发现约 500 ms 空闲后 RPC 超时，正常会话回收通过，SIGKILL 与 W8A8 暂缓。T03 上游 5057ceb 的 Linux KC、DSP 已完成离线验证。原版 KC 会覆盖本机 NVRAM，已部署 480 KiB 日志环候选，配套 Data 与 ESP 已回读，macOS 首启、VPU、Metal 和 CDSP 延时初始化通过；npud 的模块加载失败，实机反向 RPC 确认上游缺少 apps_mem，第二十轮已在独立候选补齐 apps_mem，恢复 4 KiB 对齐。ABI v2 候选 69c2099 macOS 实机 apps_mem 模块加载/回收、HMX 和 FP16 graph（含 15 s 空闲）均通过；Live Text 更换受损样张后六行正确、38/38 重复验证通过。冷启动复验时解除信号屏蔽，npud 正常退出。Metal 同步入口重入死锁已复现，独立补丁测试 56/56 通过，完整插件已构建，待装载回归。
- **总控看板与协作入口**：[docs-dev/INDEX.md](docs-dev/INDEX.md)
- **双端环境与红线规则**：[docs-dev/ENV-AND-RULES.md](docs-dev/ENV-AND-RULES.md)
- **活跃待办（一任务一文件）**：`docs-dev/todo/`
  - [T01: NativeMetal `91d38c1` 分层渲染 GMEM 路由缺陷](docs-dev/todo/01-native-metal-91d38c1-gmem-layers.md)
  - [T02: Hexagon CDSP NPU `SIGKILL` `?E+` 死锁 + W8A8](docs-dev/todo/02-cdsp-npu-sigkill-hang-and-w8a8.md)
  - [T03: 上游 `sqlsec/main` (`5057ceb`) 同步评估](docs-dev/todo/03-upstream-sync-5057ceb.md)
  - [T04: 802.1X 定向快切补测与杂项清理](docs-dev/todo/04-wifi-8021x-fast-switch-retest.md)
- **长线 / 暂缓任务**：`docs-dev/backlog/`
- **已完成 / 已毕业模块**：[docs-dev/done/SUMMARY.md](docs-dev/done/SUMMARY.md)
- **原 36 章完整历史日志归档**：[docs-dev/archive/VERIFY-DEV-20261215-1219.md](docs-dev/archive/VERIFY-DEV-20261215-1219.md)

> **请勿继续向本文件追加正文**；新记录请直接写入对应 `docs-dev/todo/`、`docs-dev/backlog/` 或 `docs-dev/done/` 文档，并同步更新 `docs-dev/INDEX.md`。
