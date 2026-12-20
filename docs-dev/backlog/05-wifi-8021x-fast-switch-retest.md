---
id: B05
title: 802.1X 企业网定向快切耗时补测与仓库杂项清理
status: backlog
priority: P4
env: macos
needs_kc_rebuild: false
needs_esp_update: false
apfs_volumes: []
files_touched: []
updated: 2026-12-20
---

# B05：802.1X 企业网定向快切耗时补测与杂项清理（最低优先级）

## 1. 任务目标与验收标准（Done Definition）
1. 在真实 5 GHz 802.1X 企业网环境下，从普通 Wi-Fi / 个人热点点击切换至企业网，实测验证第十五轮 `hint_freqs` 三级扫网 + `8000 ms` RPC 超时优化生效：
   - 不再出现 `CTRL-EVENT-TERMINATING` 重启、`leave request 22` 或 `10 s ignore list`；
   - 切换耗时由原 ~42 s 缩短至预期 **< 5 s** 档位。
2. 顺手清理仓库内遗留未跟踪临时文件，并按需决定是否将本地 `main` 分支对齐 `origin/main` / `upstream/main`（推送 `main` 前须先向用户确认）。

---

## 2. 现状与前置条件
- 第十五轮优化（`66c2676`）已在 5 GHz 普通 Wi-Fi 实测通过：`sheng: join request enterprise=0 hint_freqs=2 first=5180 stage=1`，开机连网仅 **`0.354 s`**，且 `BusyUI: FALSE`；
- 当前已部署 `/usr/local/libexec/x1e-wpa_supplicant`（SHA-256 `81abee6a1fd9f7b3ca7d9c8921c2da8c07f1b26a793a628903a1d45679125440`）已含双路径 PMKSA 与三级快连状态机；
- 仅缺企业网现场补测一次切换时间线。

---

## 3. macOS 侧补测命令（在企业网环境执行）
```bash
# 1. 核对 supplicant 版本
shasum -a 256 /usr/local/libexec/x1e-wpa_supplicant

# 2. 从普通 Wi-Fi 切换至 802.1X 企业网后采集时间线
/usr/bin/log show --last 2m --predicate 'process == "x1e-wpa_supplicant" OR process == "eapolclient"' --style compact \
  | grep -E "sheng:|CTRL-EVENT|PMKSA|EAP-PEAP|Key negotiation|Trying to|Associated|ignore" | tail -n 50
sysctl -b debug.x1e_wifi_a80211_log | grep -E "switching network|join from|leave request|802\.1X|4-way" | tail -n 30
ifconfig en0
```

---

## 4. 仓库杂项备忘（按需处理）
- `Snapdragon-Hackintosh/` 根目录目前存在两个早期未跟踪临时文件（暂未删，待用户确认后可删或移走）：
  - `S2Idle-92add15f0435.command`
  - `S2Idle-待验证-Codex-9158032dd903.md`
- 本地 `main`（`b7eb8dd`）当前领先 `origin/main`（`3563c00`）3 个提交、落后 `upstream/main`（`5057ceb`）15 个提交；如需同步 `main` 请先向用户确认。

---

## 5. 进展日志
- `2026-12-19`：从 `VERIFY-DEV.md` 拆分为独立低优任务文档，待有企业网环境时一键补测。
