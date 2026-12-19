---
id: B03
title: 同 Apple ID AirDrop「我的设备」平台限制说明
status: backlog
priority: P3
env: macos
needs_kc_rebuild: false
needs_esp_update: false
apfs_volumes: []
files_touched:
  - tools/macos/x1e-airdrop-fix.sh
  - tools/macos/x1e-airdrop-hook.m
  - tools/macos/README-airdrop-fix.md
updated: 2026-12-19
---

# B03：同 Apple ID AirDrop「我的设备」（平台限制 · 暂缓）

> **当前可用替代方案**：将 AirDrop 设为「所有人」，并配合 `tools/macos/x1e-airdrop-fix.sh keepalive-on`（7 分钟自动保活，零侵入 `/System`，尊重 `Off` 状态），实测 Yoga ↔ iPhone / MacBook 双向发现与传输完全可用。

---

## 1. 实测限制与根因（2026-12-15 实测）
1. **苹果服务端限制（非驱动问题）**：因无真实 Apple Silicon SEP 硬件证书，苹果服务端对 ARM64 SEP BAA 校验返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported`，导致本机 IDS 停用（`[AirDropNW.IDS] Pseudonym service does not have an active IDS account`），顶部“我的设备”列表不可用。
2. **macOS 27.3 运行时架构迁移**：`tools/macos/x1e-airdrop-hook.m` 的 `arm64e` 注入机制本身实测可用，但 macOS 27.3 AirDrop 已全面迁至 Swift `AirDropNW`，旧版 ObjC 4 个 `SameAccount` / `isMe` getter 拦不到新路径；且自定义 LaunchAgent Label（`org.x1e.sharingd-wrapper`）会触发 `com.apple.contactsd.persistence` `error 159 - Sandbox restriction`。

---

## 2. 后续如需深入的方向（极低优先级）
- 逆向分析 macOS 27.3 `AirDropNW`（Swift）中无活跃 IDS 账户时的默认发现策略，并确保不改变 `sharingd` 原始 LaunchAgent 沙盒身份；目前无迫切需求，维持现状即可。
