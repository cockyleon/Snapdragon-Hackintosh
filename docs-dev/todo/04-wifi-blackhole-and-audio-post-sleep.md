---
id: T04
title: Wi-Fi 假连接断网黑洞 & 深睡醒后扬声器无声根治
status: in_progress
priority: P1
env: macos + linux
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-audio/X1EAudioEngine.h
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage5-wifi/build-ath12k-objs.py
updated: 2026-12-21
---

# T04：Wi-Fi 假连接断网黑洞 & 深睡醒后扬声器无声根治

> **触发场景**：2026-12-21 晚间实机日用连续上报两大高频痛点：① Wi-Fi 显示已连接但经常上不了网；② 扬声器再次无声。本任务记录本轮完整取证、源码定位、已合入修复与待 Linux 重编 `26C60` KC 的闭环清单。

---

## 一、问题 2：深睡醒后扬声器无声（已定位根因 + 完成内核源码修复，待重编 KC）

### 1.1 实测现场证据（`实测`）
- **冷启完全正常**：`/var/log/x1e-audio-init.log` 末条（当前启动 `mh=0xb086c4b8`）记录 `diag=5000000/5000000/5000000/5000000 vphx=3/3/3/3 paRec=0/0`；
- **经历 1 次深度睡眠后立刻复发**：`21:35:08` 进深睡 → `21:36:16` 唤醒，`debug.x1e_audio_sleep_stats` 为 `mode=1 susp=0 parked=0 rails_off=0 rail=0x7 sleep_ok=1 wake_ok=1 last_sleep_ms=28 last_wake_ms=27`；
- **醒后功放反复触发 1S UVLO 锁存且完全失声**：
  - `23:24` 停流态 `debug.x1e_audio_status`：`diag=5020000/5020000/5020000/5020000 vphx=3/3/3/3 paRec=11/0`（醒后 11 次 PA 故障恢复，停流后 4 颗功放全部锁存 `PA_FSM_ERR0 = 0x02`）；
  - `23:31` 实跑 `python3 tools/perf-suite/audio_route_check.py` 退出码 `1`：
    - 软件与 DSP 链路全部健康：`pcmNZ` 由 `2945 -> 3203`（`+258` 个非零 PCM 周期送入 ADSP DMA），`writes=51/50/53`、`reads=52/50/53`、`periodErr=0`、`amp=802f010f/802f020f/...`、`diag=50000b0/...`；
    - 物理扬声器完全无声：DMIC 回采 `ratio = 1.11 / 1.39 / 1.06`（底噪 `30–38`），3/3 轮 `detected = false`。

### 1.2 源码级根因（`源码核实`）
1. [X1EAudioEngine.h:1836-1838](../../tools/stage1-kc/native-audio/X1EAudioEngine.h#L1836-L1838) `prepareForSystemSleep()` 调用 `setWsaRailsPower(false)` 切断了 4 颗 WSA8845 的 **`ldob15`（`vdd-1p8`）与 `ldob12`（`vdd-io`）**（以及 `ldob1` DMIC）；
2. 断电导致 4 颗 WSA8845 易失寄存器全部掉电复归 POR 默认值——冷启由 `initWsa884xChip()` 写入的 **`kInitTable[]`（35 项，含 18 个 DSM 调制器系数与 15 档 Class-H 升压阈值）、`CONFIG_2S` 多串电池 UVLO/OCP 覆写、关键只写寄存器 `ANA_WO_CTL_0 (0x3504)`（`VPHX_SYS_EN | DAC_CM_CLAMP_EN | PA_AUX_GAIN`）、`GAIN_RAMPING_MIN` 与 `PORTCTRL` 全部丢失**；
3. [X1EAudioEngine.h:1857-1859](../../tools/stage1-kc/native-audio/X1EAudioEngine.h#L1857-L1859) `resumeFromSystemSleep()` 仅重新打开 `setWsaRailsPower(true)`，**漏掉了重新执行 `initWsa884xChip()`**（此前 `T06` 验收仅在深睡前跑过 `audio_route_check.py`，深睡后只核对了 `rail=0x7`，未能暴露此遗漏）。

### 1.3 已合入修复（macOS 侧 UBSan 单测全绿，待 Linux 重编 KC）
- **[X1EAudioEngine.h](../../tools/stage1-kc/native-audio/X1EAudioEngine.h)**：
  1. 新增 `reinitWsa884xAmps()`：检查 `swr0`/`swr2` 从设备枚举（最多等 50 ms 确认 `(devStatus & 0x3C) == 0x14`，若失联则先拉 `sd-n` GPIO 12/13 脉冲并重跑 `swr.bringUp()`），随后对全部 4 颗在线 WSA8845 重新执行 `initWsa884xChip()` + `sampleAmplifiers()`，递增 `wakeAmpReinits`（在 `debug.x1e_audio_sleep_stats` 输出 `reinit=...`）；
  2. 在 `resumeFromSystemSleep()` `setWsaRailsPower(true)` 后 `IOSleep(15)` 立即调用 `reinitWsa884xAmps()`（此时 `workerThread` 仍停放，零竞态）；
  3. 新增 `debug.x1e_audio_ctrl=62` 在线应急重初始化通道（`stage==70` 亦允许安全停流 → 重配 4 颗 WSA8845 → 恢复播放，无需重启）；同步更新 [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp) sysctl 描述。
- **macOS 宿主单测（`实测` PASS）**：
  - `test_audio_periods.cpp`（`-fsanitize=undefined`）→ `PASS`；
  - `test_audioreach_host.c`（`-fsanitize=undefined`）→ `ALL X1E AUDIOREACH HOST TESTS PASSED!`。
- **重编 KC 前临时规避**：
  - 当前已失声的会话需重启 macOS 恢复冷启初始化；重启后在部署新 KC 前可执行 `sudo sysctl -w debug.x1e_audio_sleep_mode=0` 避免深睡切断 `ldob15`/`ldob12` 再次失声。

---

## 二、问题 1：Wi-Fi 连着但经常上不了网（已定位两层根因）

### 2.1 主因：L2 Wi-Fi 僵尸连接黑洞（`实测` + `源码核实`）
- **实测日志时间线（`21:31–23:25` 同一开机周期内发生 3 次）**：
  - `21:36:19`：连接至同 SSID 5 GHz Mesh 子节点（`5180 MHz`, ch36）；
  - `22:17:00–22:17:45`：首次严重丢包（`en0` 累计 `410` 次 `SYN in/out: 0/N` 重传，持续 ~45 s）；
  - `22:32:00–22:32:19`：二次严重丢包（`en0` 累计 `257` 次 SYN 重传，持续 ~20 s）；
  - **`23:18:10–23:22:09`：连续 4 分钟 100% 黑洞**：
    - `en0` 上新 TCP 连接 **`conn=0`**，累计 **`2,732` 次 SYN 重传**，**国内直连公共 IP**（`223.5.5.5`、`1.12.12.12`、`120.53.53.53` 等）与远端出口节点**全部 0 SYN-ACK**；
    - `airportd` 的 `CWFBrokenBackhaulMonitor`（`CWFPinger`）于 `23:18:21` 和 `23:19:41` 两次直 ping 本地默认网关，均报 **`loss=100.000000%`（`Operation timed out`）**；
    - 与此同时，AP 未加密 Beacon 仍以 `-48 dBm`（`age=51 ms`）到达，`en0` 维持 `state=6` 已连接假象，**`x1e-wpa_supplicant` 4 分钟内零日志、零断链**；
    - `debug.x1e_wifi_stats` 抓到 **`tqm[4] = 5,415`（`HAL_WBM_TQM_REL_REASON_CMD_REMOVE_AGED_FRAMES`，5,415 帧 TX 在固件队列中无人 ACK 老化丢弃）**、`tqm[1] = 792`、`tqm[2] = 51`、`fw[1] = 106`；
    - `23:22:09` 用户手动关开 Wi-Fi 切换关联至主路由同 SSID 节点（`5765 MHz`, `-58 dBm`）后，0.7 秒内全网秒恢复（代理探测延迟由 `0` 变 `109 ms / 124 ms`），随后 10 分钟内 **`tqm[4]` 增量为 `+0`**，直 ping 默认网关稳在 `2.7–3.2 ms` 零丢包。
- **源码级根因（`源码核实`）**：
  1. WCN7850 固件在连续 TX 失败/老化或 AP 单侧踢出时上报 `WMI_PEER_STA_KICKOUT_EVENTID`，主线 `ath12k`（`wmi.c:ath12k_peer_sta_kickout_event`）仅调用 `ieee80211_report_low_ack(sta, 10)` → `mac80211` 发 `cfg80211_cqm_pktloss_notify()`（`NL80211_CMD_NOTIFY_CQM` + `NL80211_ATTR_CQM_PKT_LOSS_EVENT`），**并不会触发 STA 侧主动探活断链**；
  2. 且 [nw_wireless_event.c:57-69](../../refs/UniXNU_Ath12kWifi/userspace/nw_wireless_event.c#L57-L69) 未解析 `NL80211_ATTR_CQM_PKT_LOSS_EVENT`（直接 `return` 丢弃）；即便上报 `EVENT_STATION_LOW_ACK`，`wpa_supplicant` 仅在 AP/TDLS 模式处理它，STA 模式不会断链；
  3. 当未加密 Beacon 仍在到达（`age=51 ms`）但加密数据面已与 AP 失同步（单侧踢出 / Mesh 引导 / 密钥或 BA 异常）时，`BEACON_LOSS_EVENT` 不触发，`airportd` 的 `CWFBrokenBackhaulMonitor` 也仅尝试切个人热点而不重连 `en0`，导致僵尸连接无限卡死。

### 2.2 次因 / 放大器：本机写死海外 DNS + Clash Verge 双模式叠加（`实测`）
- `networksetup -getdnsservers Wi-Fi` 被写死为 **`1.1.1.1` / `8.8.8.8`**（覆盖了路由器 DHCP 下发的本地网关 DNS）；
- Clash Verge 同时开启 **`TUN 模式`（`utun0`, `strict-route: true`, `enhanced-mode: redir-host`, `dns-hijack: any:53`）** 与 **`系统代理`（`127.0.0.1:7897`）**；
- `mDNSResponder` 日志（`23:22:16`、`23:23:35`、`23:24:51`）**实测**证实：macOS 自动将 `1.1.1.1` 升级为 **DoH（TCP/443）** 并经 `127.0.0.1:7897` → 海外节点解析，**完全绕过 Clash TUN `any:53` 劫持和 `geosite:cn -> doh.pub` 国内 DNS 分流**；一旦代理节点抖动、Clash 重启或触发 `unset system dns` 退回写死的 `1.1.1.1/8.8.8.8`，即使 Wi-Fi 正常也会全机 DNS 超时。

---

## 三、待 Linux 侧完成项与验收清单

- [ ] **W-1（Linux 侧核对 `build/ath12k/src/out/ath12k-src/wmi.c` 后落补丁）**：在 `build-ath12k-objs.py` 新增 `ath12k_peer_sta_kickout_event` STA 自愈补丁——当 `arvif->ahvif->vif->type == NL80211_IFTYPE_STATION` 收到 `WMI_PEER_STA_KICKOUT_EVENTID` 时，调用 `ieee80211_beacon_loss(arvif->ahvif->vif)` 触发 `mac80211` 立即发 Null-Data/Probe-Req 探活（约 500 ms 无 ACK 即自动断开并由 `airportd` 秒级重连至最强节点；若链路仍活则零断线），并打 `ath12k_warn` 记录以便取证。
- [ ] **A-1（Linux 侧重编 `26C60` KC 并部署 `/boot`）**：编入本轮已合入的 `X1EAudioEngine.h` 醒后 WSA8845 重初始化修复（`reinitWsa884xAmps()` + `sreq=62`）以及 `W-1` Wi-Fi STA kickout 自愈补丁。
- [ ] **实机闭环验收**：
  1. 深睡 1 轮唤醒后核对 `debug.x1e_audio_sleep_stats` 出现 `wake_ok=1 reinit=1`、`debug.x1e_audio_status` 维持 `diag=5000000/... paRec=0/0`；
  2. 醒后立即跑 `python3 tools/perf-suite/audio_route_check.py` 验收 `detected=true`；
  3. 跑 `sudo sysctl -w debug.x1e_audio_ctrl=62` 验收无重启在线重初始化功放正常；
  4. 连续使用 2–4 小时复核 `en0` 零多分钟僵尸黑洞（若触发 `STA_KICKOUT` 可在 1–2 秒内自动探活/重连恢复）。
