# VERIFY-DEV（已拆分为多 Agent 任务目录）

本文件原有 2,500+ 行单文件记录已于 **2026-12-19** 重构为按任务拆分的多文档结构，方便多 Agent 按需加载与并行协作，且历史内容零丢失：

- **总控看板与协作入口**：[docs-dev/INDEX.md](docs-dev/INDEX.md)
- **双端环境与红线规则**：[docs-dev/ENV-AND-RULES.md](docs-dev/ENV-AND-RULES.md)
- **当前活跃待办**：`docs-dev/todo/`
  - [T06: 上游 PR #29（`iicto` 原生深度睡眠 `PSCI_SYSTEM_SUSPEND` + RPMh + PDC）移植评估](docs-dev/todo/06-deep-sleep-pr29-iicto.md)
  - [T05: 上游 `sqlsec/main` 新提交（`5057ceb..f3b09b6`）及社区 PR 精选合入](docs-dev/todo/05-upstream-sync-f3b09b6.md)
  - [T04: 802.1X 企业网定向快切补测与杂项清理](docs-dev/todo/04-wifi-8021x-fast-switch-retest.md)
  - [T01: NativeMetal `91d38c1` 可选迁移与 golden / 性能对照](docs-dev/todo/01-native-metal-91d38c1-gmem-layers.md)
- **长线 / 暂缓任务**：`docs-dev/backlog/`（雷电 4/USB4 上游跟踪、旧 S2Idle、扩展坞 2-lane HDMI、同 Apple ID AirDrop 平台限制）
- **已完成 / 已毕业模块**：[docs-dev/done/SUMMARY.md](docs-dev/done/SUMMARY.md)
- **历史与闭环任务归档**：`docs-dev/archive/`（含 [36 章早期验收归档](docs-dev/archive/VERIFY-DEV-20261215-1219.md)、[T02 NPU 全算子闭环归档](docs-dev/archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md)、[T03 上游 5057ceb 与 GPU Slumber 闭环归档](docs-dev/archive/T03-upstream-sync-5057ceb-20261220.md)）

> **请勿继续向本文件追加正文**；新记录请直接写入对应 `docs-dev/todo/`、`docs-dev/backlog/` 或 `docs-dev/done/` 文档，并同步更新 `docs-dev/INDEX.md`。
