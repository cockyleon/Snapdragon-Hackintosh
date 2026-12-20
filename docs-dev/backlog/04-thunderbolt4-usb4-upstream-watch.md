---
id: B04
title: USB4 / 雷电 4（Thunderbolt 隧道）上游进展跟踪
status: backlog
priority: P3
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched: []
updated: 2026-12-20
---

# B04：USB4 / 雷电 4（Thunderbolt 隧道）上游进展跟踪

> **当前策略**：等待上游开源合入后第一时间拉取评估。截至 `2026-12-20`（上游 `main` `f3b09b6` 及公开 PR `#10–#30`），雷电 4 / USB4 驱动代码**尚未推送到公开仓库或合入日用 KC**。

---

## 1. 上游最新公开里程碑（上游文档，`f3b09b6` `docs/zh-CN/benchmarks.md`）
- **已完成（实验性独立构建）**：
  - Port 0/1/2 三口 Host Router 冷启（10,000 次控制读 0 错，系统信息显示 `Qualcomm 0x05C6:0x0938`）；
  - 根治 CL0 硬复位；
  - 与 M1 Max MacBook Pro 双向 XDomain 发现（枚举 `Qualcomm / Yoga Slim 7x` 与 `Internet Protocol`）；
  - `ThunderboltIP` 雷电网桥 `en5`：双向 `ping` 10/10 0% 丢包，64 MiB TCP Yoga→Mac 实测 **`380.13 MiB/s`（`3.189 Gbps`）**。
- **尚未完成（上游开发中）**：
  - Mac→Yoga 方向 RX 4096 B TSO 分片截断；
  - x2 20 Gb/s Bonding；
  - PCIe / USB3 / DP 隧道；
  - 动态热插拔。

---

## 2. 触发评估条件
- 当 `sqlsec/Snapdragon-Hackintosh` 将 USB4 / Thunderbolt Host Router 驱动推送到 `main` 或公开 PR/分支时，升级为 `docs-dev/todo/` 活跃任务，评估与本机 Type-C PD / DP (`X1ETypecDp`)、USB xHCI 与深度睡眠（`T06`）的兼容性后再合入测试。
