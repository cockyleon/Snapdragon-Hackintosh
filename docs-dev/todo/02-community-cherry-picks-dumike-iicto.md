---
id: T02
title: 社区精选借鉴（dumike/yoga-83ed-macos-handoff + iicto/X1EAudio-MicNS & X1EControlBar）
status: audited-ready-to-cherry-pick
priority: P2
env: macos + linux
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - patches/drivers/ArmDTPlatform-z-nvram-options.patch
  - tools/stage1-kernel/build_x1e_adt.py
  - tools/stage1-kc/native-wifi/X1EWifi.cpp
  - tools/stage1-kc/native-wifi/X1EWifiAwdl.cpp
  - tools/stage1-kc/native-wifi/X1EApple80211.cpp
  - tools/stage1-kc/native-display/X1EFastRpcStd.h
  - patches/xnu-x1e/0020-x1e-reboot-trace-and-watchdog.patch
  - tools/stage5-wifi/build-ath12k-objs.py
updated: 2026-12-21
---

# T02：社区项目调研与精选借鉴（`iicto` + `dumike`）

## 1. 调研背景与覆盖仓库（2026-12-21）
已本地拉取并逐项与当前 `dev`（`26C60` / KC `3fd40792`）源码及实机状态比对：
1. **`iicto/X1EAudio-MicNS`**：基于与本仓库逐字节一致的 `X1EAudioAbi.h`（`实测` `diff -u` 无差异），在用户态 `X1EAudio.driver` 内嵌 RNNoise，采用单插件双设备（原设备 `Yoga Slim 7x Audio` + 独立降噪麦 `Yoga Slim 7x Mic (Noise Reduced)`）与分方向引用计数，零内核改动。
2. **`iicto/X1EControlBar`（v1.5.0）**：纯 SwiftUI + AppKit 菜单栏监控与调控工具（融合 `Kanepan/X1EControlBar`），支持三级功耗源（`debug.x1e_power` PLD / `debug.x1e_cpu_power_mw` / X1E-78-100 物理估算）、30 分钟曲线、PSCI/DDR 诊断、30 列 CSV 录制、PMIC 限充与 EC 协同（仓库内另附 `EC163-v3-port-quiet55-64KiB.bin` 修改版 EC 固件参考，**遵循固件红线严禁自动刷写**）。
3. **`dumike/yoga-83ed-macos-handoff`（及 `dumike/Snapdragon-Hackintosh` PR #31/#32/#33 分支）**：同款 Yoga Slim 7x 83ED（32 GiB）双机实测与补丁集合。

---

## 2. 用户态即时可用项（无需重编 KC）

### 2.1 `iicto/X1EAudio-MicNS`（已通过本机单测与编译，`实测`）
- **验证命令与结果**（`实测`）：
  - `diff -u tools/stage1-kc/native-audio/X1EAudioAbi.h ../X1EAudio-MicNS/X1EAudioAbi.h` → **ABI 完全一致**。
  - `bash build-x1e-audio-ns.sh` → 5/5 宿主机全链路单测全过（粉红噪声抑制 `34.2 dB`、`±200 ppm` 漂移 0 欠载、写指针跳变恢复、双设备分方向引用计数防误杀）；成功产出 `arm64 + arm64e` 通用胖包（`433,312 B`）及薄 `arm64e` 包（`203,936 B`）。
- **部署与回滚**：仅替换 `/Library/Audio/Plug-Ins/HAL/X1EAudio.driver` 并重启 `coreaudiod`（部署前备份至 `/Library/Audio/Plug-Ins/HAL_Backup/X1EAudio.driver.orig`），零内核改动、5 秒可回滚。

### 2.2 `iicto/X1EControlBar` v1.5.0（已测单测并获取官方预编译包，`实测`）
- **本机实测与适配注意点**（`实测`）：
  1. `bash Tests/check.sh` → 12/12 单测全过（`verify_estimator` 5/5 + `verify_yoga` 7/7）。
  2. **本机 CLT 编译限制**：macOS 27.3 CommandLineTools（Swift 6.4.2）不自带 `SwiftUIMacros`，源码直编会在仅有的 4 处 `@State`（`DashboardView.swift:11-13`、`PowerCurveView.swift:6`）报 `plugin for module 'SwiftUIMacros' not found`（且 `build.sh:51` 在 macOS bash 3.2 `set -u` 下对空数组 `EXTRA_SWIFTC_ARGS` 报错）。直接运行官方 Release 预编译包 `X1EControlBar-v1.5.0-arm64.zip` 可绕过，或将这 4 处 `@State` 迁至 `TelemetryStore` 即可本机原生编译。
  3. **`gov=4 (schedutil)` 兼容注意（关键）**：本机 `dev` 内核默认 `debug.x1e_cpufreq_gov=4`，而 `X1EControlBar v1.5.0` 的 `原生节能` 策略写死了 `gov == 3`（`YogaPower.swift:208`、`DashboardView.swift:264`、`AppController.swift:904/926`），点击“恢复原生调频”会将 `schedutil (4)` 降级为 `gov=3`。原版运行建议先切「仅监控」模式，若长期使用建议做轻量本地补丁放行 `gov == 4`。
  4. **可选配套**：本机目前未安装 `/usr/local/bin/x1e-battery-set`（源码已在 `tools/macos/x1e-battery-set.c`），需编译安装后方可在面板中一键切换 65%/85%/95% 硬件限充；本机内核未暴露 `debug.x1e_power` / `machdep.x1e_idle`，应用会自动降级至第三级 `X1E 估算` 模型。

---

## 3. `dumike` 值得合入当前 `dev` 的内核/驱动补丁（按 ROI 排序）

### 3.1 [P1-高价值 · 实机每日崩溃已证实] 补齐 IODeviceTree 根属性 `platform-name = "x1e80100"`（上游 #32）
- **来源**：`dumike/yoga-83ed-macos-handoff` `patches/26c60-fixes/platform/ArmDTPlatform-x1e-zz-platform-name.patch`（`fix/armdtplatform-platform-name`）。
- **本机实测证据**（`实测`）：
  - 本机 `ioreg -p IODeviceTree -d 2 -l` 无 `platform-name` 属性（`tools/stage1-kernel/build_x1e_adt.py` 与 `patches/drivers/ArmDTPlatform-*.patch` 均未写入）。
  - 本机 `~/Library/Logs/DiagnosticReports/` 在 2026-12-20 当天即产生多次崩溃：`SiriPreferenceExtension`、4× `sirittsd`、3× `axassetsd`。`sirittsd` 崩溃栈实测命中 `CFStringCompare(NULL)` ← `NeuralTTSUtils::is_ane_available()` ← `NeuralTTSUtils::is_neural_tts_platform()`。
- **合入方案**：在 `ArmDTPlatform::configure()`（若缺失则写入 `"x1e80100\0"`）或 `build_x1e_adt.py` 根节点补齐 `platform-name`。

### 3.2 [P1-高价值 · 消除潜在 30s 启动等待] `ArmDTPlatform` 发布 `"IORTC"` 资源（上游 #32）
- **来源**：`patches/26c60-fixes/platform/ArmDTPlatform-x1e-z-options-iortc.patch` 第二 hunk（`fix/armdtplatform-options-iortc`，源自 `UniXNU/ArmDTPlatform@6efa85bb`）。
- **本机实测证据**（`实测`）：本机已有 `options` 排除（`ArmDTPlatform-z-nvram-options.patch`）与更优的 UEFI UTC 授时（`ArmDTPlatform-z-uefi-utc-seed.patch`），但 `grep -rn 'IORTC' patches/ tools/` 为空，`IOResources` 的 `IOResourceMatched` 仅含 `IONVRAM`、`IOTimeSyncTime`、不含 `IORTC`（`IOKitDiagnostics` 类表中 `IORTC=0`）。
- **合入方案**：在 `ArmDTPlatform::configure()` 无 `arm-io/rtc` 时补加 6 行 `publishResource("IORTC")`，避免 `IOKitInitializeTime()` 最长 30 秒阻塞。

### 3.3 [P2-中价值] Wi-Fi 角色匹配 + 空缓存扫描短路（上游 #33）
- **来源**：`patches/X1EWifi-83ED.patch`、`patches/X1EWifiAwdl-83ED.patch`、`patches/26c60-fixes/board/03-X1EApple80211-cached-scan.patch`。
- **源码核对**（`实测`）：
  1. 本仓库 `X1EEthernet.cpp:709-711` 已发布 `IO80211InterfaceRole="Infrastructure"` 与 `IO80211VirtualInterfaceRole="AirLink"`，但 `X1EWifi.cpp:1226` 与 `X1EWifiAwdl.cpp:605` 仍按 `IOInterfaceName == "en0"/"awdl0"` 匹配，插拔 USB 网卡引发接口编号漂移时存在风险。改为角色匹配 + `metaCast("X1EEthernet")` 更稳健。
  2. 本仓库 `X1EApple80211.cpp:898` 仍为 `if (scanType == kScanTypeCached && nw_wifi_bss_count() > 0)`，冷启缓存为空时会退化成全信道主动扫描阻塞早期联网；改为 `if (scanType == kScanTypeCached)` 立即返回空缓存更符合 Apple80211 契约。

### 3.4 [P2-中价值] FastRPC `opsOpenDir` vnode 句柄泄漏修复 + 关机 VFS 诊断与干净 `RB_HALT`→`SYSTEM_OFF`（上游 #31）
- **来源**：`patches/26c60-shutdown/sensor.patch`、`patches/26c60-shutdown/shutdown.patch`。
- **源码核对**（`实测`）：
  1. 本仓库 `X1EFastRpcStd.h:650-663` 已具备 `roMem` 预读主修复，但 `opsOpenDir()`（`L834-856`）将 `x1e_adsp_fw_close(vh)` 写在 `if (vh && sz > 0 && sz < 32768u)` 分支内，遇到空或超长 `json.lst` 会泄漏 Data 卷 vnode；且 listener 退出路径（`L1188/1358`）未释放未关闭的 `roMem`/`dirs[]`。
  2. 本仓库 `0020-x1e-reboot-trace-and-watchdog.patch` 15 秒看门狗触发后无条件 `RESTART_CPU`。`shutdown.patch` 补了静态无分配的 `vfs=`/`wait=` 卸载阶段打点，并在严格满足 `RB_HALT && nbusy == 0 && vfs_unmountall_finished && mounts == 0 && u_errs == 0` 时改走 `PSCI SYSTEM_OFF` 避免关机变重启。

### 3.5 [P3-低优先级隐患] `build-ath12k-objs.py` 未实际应用 `AWDL_FIX` / `AWDL_SESSION`
- **源码核对**（`实测`）：`tools/stage5-wifi/build-ath12k-objs.py` 第 29–30 行定义并在第 495 行哈希了 `AWDL_FIX` / `AWDL_SESSION`，但 `patched_bridge()`（第 91–171 行）从未执行应用。当前日常使用 `x1e-awdl-dp=0` 暂不受影响，未来若启用 `dp_mode=4` 须先补齐应用。

### 3.6 实用工具与运维备忘参考
- **`tools/wifi-timeline.sh`**：基于 `/usr/bin/log show --last boot --style ndjson` 统计开机 Wi-Fi / AWDL 关联时序。
- **`macos/YogaDisplay-v3.1.js`**：JXA 分辨率切换 GUI，内置过滤 macOS 27.3 9 个安全区光标偏移模式并带 15 秒回滚。
- **`docs/26c60-login-password.md`**：无 SEP 机型改密报 `5103` 的一次性临时 `;DisabledTags;SecureToken` 绕过 SOP（改完立即撤销）。
- **`docs/second-camera-cmio.md`**：已激活的 ad-hoc CMIO 扩展在回退 `lp-sip0=2050` 后仍可跨重启持久生效；若需 `'bltn'` 绿点可参考 Preboot `SILManagerAssets` 软链方案。
- **运维防 OTA**：关闭 `com.apple.SoftwareUpdate.plist` 自动下载/安装，并将 `time.asia.apple.com` 等加入代理 `fake-ip-filter`。

---

## 4. 我方 `dev` 已领先或已解决项（无需再抄）
- **原生深度睡眠**：`dumike` 仍关闭睡眠（`x1e_sleep_enable=0`）；我方已全量毕业 PR #29（`pd_mode=4` APSS 99.90% 断电 / 0.203 s 秒醒 / Wi-Fi 自动重连 / WSA8845 自愈）。
- **Hexagon CDSP NPU**：`dumike` 因 W8A8 误差 `0.7996` 与退出后复位停用 NPU；我方已修通 W8A8（`0.000756`）、4 MiB VTCM（`2.221 TFLOPS`）、登录后 VPU 静默守卫与 Metal 1.69–1.72× 分流。
- **冷启动时钟与 NVRAM**：我方已有双 Bank NVMe NVRAM + UEFI UTC 授时（`dumike` 冷启仍落回 12 月 2 日待 NTP 校正）。
- **其余已包含**：32 GiB RAM、GPU 抢占恢复与 Slumber 三修加固、#21 环形队列、6 路 SMMU `0x68`、`0045 mockfs`、`check-bootargs-len.py`（我方 `405/1023 B` vs 对方 `1010/1024 B`）。

---

## 5. 下一步执行计划（待确认后推进）
1. **macOS 侧即时体验（零内核改动）**：按需安装 `X1EAudio-MicNS` 到 `/Library/Audio/Plug-Ins/HAL/X1EAudio.driver` 并用 `tests/x1e_audio_probe.c` 实机验收；按需安装 `X1EControlBar`（及可选 `gov=4` 适配补丁 + `/usr/local/bin/x1e-battery-set`）。
2. **下一次进 Linux 重编 KC 时打包合入**：`3.1`（`platform-name`）+ `3.2`（`IORTC`）+ `3.3`（Wi-Fi #33）+ `3.4`（FastRPC `opsOpenDir` + `0020` 关机诊断），一次 `build-kc-x1e.sh` 闭环验收（验收标准：`sirittsd`/`axassetsd` 零新增崩溃、`IOResourceMatched` 含 `IORTC`、`X1EWifi` 角色匹配冷启/唤醒联网正常）。
