---
id: T02
title: 社区精选借鉴（dumike/yoga-83ed-macos-handoff + iicto/X1EAudio-MicNS & X1EControlBar）
status: deployed-pending-macos-verify
priority: P2
env: macos + linux
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - patches/drivers/ArmDTPlatform-zz-platform-name-iortc.patch
  - tools/stage1-kc/native-wifi/X1EWifi.cpp
  - tools/stage1-kc/native-wifi/X1EWifiAwdl.cpp
  - tools/stage1-kc/native-wifi/X1EApple80211.cpp
  - tools/stage1-kc/native-display/X1EFastRpcStd.h
  - tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp
  - tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp
  - config/unixnu.toml
updated: 2026-12-21
---

# T02：社区项目调研与精选借鉴（`iicto` + `dumike`）

## 1. 调研背景与覆盖仓库（2026-12-21）
已本地拉取并逐项与当前 `dev`（`26C60` / KC `3fd40792`）源码及实机状态比对：
1. **`iicto/X1EAudio-MicNS`**：基于与本仓库逐字节一致的 `X1EAudioAbi.h`（`实测` `diff -u` 无差异），在用户态 `X1EAudio.driver` 内嵌 RNNoise，采用单插件双设备（原设备 `Yoga Slim 7x Audio` + 独立降噪麦 `Yoga Slim 7x Mic (Noise Reduced)`）与分方向引用计数，零内核改动。
2. **`iicto/X1EControlBar`（v1.7.0）**：纯 SwiftUI + AppKit 菜单栏监控与调控工具（融合 `Kanepan/X1EControlBar`），支持三级功耗源（`debug.x1e_power` PLD / `debug.x1e_cpu_power_mw` / X1E-78-100 物理估算）、30 分钟曲线、PSCI/DDR 诊断、30 列 CSV 录制、PMIC 限充与 EC 协同，v1.6.0–v1.7.0 新增仿 SoundSource 四扬声器音效工坊（13 套预设 + 10 段 EQ）与 AI 降噪麦控制台（CoreAudio 一键切麦 / 全局闭麦 / 热调参数）（仓库内另附 `EC163-v3-port-quiet55-64KiB.bin` 修改版 EC 固件参考，**遵循固件红线严禁自动刷写**）。
3. **`dumike/yoga-83ed-macos-handoff`（及 `dumike/Snapdragon-Hackintosh` PR #31/#32/#33 分支）**：同款 Yoga Slim 7x 83ED（32 GiB）双机实测与补丁集合。完整逐项源码级审阅、diff 拆解与取舍矩阵详见独立专题文档 [../research/dumike-yoga-83ed-handoff-audit.md](../research/dumike-yoga-83ed-handoff-audit.md)。

---

## 2. 用户态即时可用项（无需重编 KC）

### 2.1 `iicto/X1EAudio-MicNS`（已通过本机单测、编译与探针构建，待本机 `sudo` 热部署，`实测`）
- **验证命令与结果**（`实测`）：
  - `diff -u tools/stage1-kc/native-audio/X1EAudioAbi.h ../X1EAudio-MicNS/X1EAudioAbi.h` → **ABI 完全一致**。
  - `bash build-x1e-audio-ns.sh` → 5/5 宿主机全链路单测全过（粉红噪声抑制 `34.2 dB`、`±200 ppm` 漂移 0 欠载、写指针跳变恢复、双设备分方向引用计数防误杀）；成功产出 `arm64 + arm64e` 通用胖包（`433,312 B`）及薄 `arm64e` 包（`203,936 B`）。
  - 已编译并自签实机探针 `out/x1e_audio_probe`（`34 KB`）及本机一键部署/回滚脚本 `install-local.sh`（因本机 `sudo` 需交互输密，待用户终端执行一键安装并自动跑探针）。
- **部署与回滚**：仅替换 `/Library/Audio/Plug-Ins/HAL/X1EAudio.driver` 并重启 `coreaudiod`（部署前备份至 `/Library/Audio/Plug-Ins/HAL_Backup/X1EAudio.driver.orig`），零内核改动、5 秒可回滚（`bash install-local.sh --rollback`）。

### 2.2 `iicto/X1EControlBar` v1.7.0（已升级至 `1ab749d` 并完成 `gov=4` + CLT 原生适配编译安装运行，`实测`）
- **本机实测与已完成适配**（`实测`）：
  1. **上游升级（2026-12-21 `11f6acc` → `1ab749d`）**：同步合入 `v1.6.0`（`226dd54`，仿 SoundSource 四扬声器音效工坊）与 `v1.7.0`（`2b69ead`，AI 降噪麦控制台、CoreAudio 一键切麦与全局闭麦）。
  2. **CLT 原生编译修复**：保留 `build.sh` 在 macOS bash 3.2 `set -u` 下对空数组 `EXTRA_SWIFTC_ARGS` 的防报错写法；将全项目 8 处 `@State`（原 `DashboardView.swift` 3 处、`PowerCurveView.swift` 1 处 + v1.6/v1.7 新增 `AudioStudioView.swift` 4 处：`audioSelectedCategory` / `audioShowGeq` / `audioShowSavePrompt` / `audioNewPresetName`）统一迁至 `TelemetryStore`（`@Published`），绕过 macOS 27.3 CommandLineTools（Swift 6.4.2）缺失 `SwiftUIMacros` 的限制，实现本机零 Xcode 零告警原生编译。
  3. **`gov=4 (schedutil)` 适配**：在 `YogaPower.swift`、`DashboardView.swift`、`Models.swift`、`AutoGovernor.swift`、`AppController.swift` 中将 `gov=4` 纳入原生动态调频（恢复动态调频优先 `gov=4`、回退 `gov=3`，不再将本机 `schedutil` 降级回 `gov=3`）。
  4. **单测与实机启动验收**：`bash Tests/check.sh` 13/13 全过（`verify_estimator` 5/5、`verify_yoga` 7/7、`verify_audio` 1/1）；`bash build.sh` 原生编译并自签通过；已覆盖安装至 `/Applications/X1EControlBar.app`（`CFBundleShortVersionString = 1.7.0`）并重启常驻（`0.1% CPU / ~30 MB RSS`，零崩溃报告）；实测 `debug.x1e_cpufreq_gov=4` 保持不变。
  5. **配套组件备忘**：`/usr/local/bin/x1e-battery-set` 已就位；当前本机 `X1EAudio.driver` 仍为 `X1EAudio-MicNS v1.0.0`（`1555b24`），而 `v1.7.0` 音效工坊四扬声器 DSP 与 AI 降噪麦热调（`/Users/Shared/X1EAudio/dsp.json` & `mic_status.json`）依赖 `X1EAudio-MicNS v2.2.0`（`上游文档` + `实测` 上游已发布 `v2.2.0` tag `d00c1d1`，后续如需开启音效工坊可同步升级驱动）。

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

## 5. 执行进展与 2026-12-21 00:54 冻屏取证及合入编译记录

### 5.1 2026-12-21 00:54 冻屏强关机 iSC 内核日志取证（`实测` — 与 `platform-name` 缺失无关）
- **取证日志**：Linux 侧读取 iSC 环 `build/xnu-crash-20261221-latest.log`（`seq=1218`，`2937` 行）。
- **结论（排除 `platform-name` 嫌疑）**：
  - `platform-name` 缺失仅导致用户态 `SiriPreferenceExtension`（最近一次 `00:44:27`，早于死机 10 分钟）/ `sirittsd` / `axassetsd` 在 `CFStringCompare(NULL)` 崩溃，不会冻死内核或桌面。
  - **真实根因是 Adreno GPU CP 卡死 + 30 秒超时窗口过长**：
    1. 整段数小时运行日志（`745,484` 次 GPU IRQ）中，唯独第 `2891` 行（约 `00:54:09`）发生跳变：`tot-fence` 由常年恒定的 `2` 突增至 `4`（+2 次非 fence GPU 中断，含 `RBBM_HANG_DETECT` / 故障或抢占中断）、GPU `busy` 飙至 `99%`（`OPP 11 / 1250 MHz / BW 8`）、`slp-wake` 由恒定的 `14` 骤增至 `124`（+110 次 50 ms 未完成等待切片）；
    2. 其后 **24.02 秒**（tick `116547075362 -> 117123603610`）内，内核未 panic，CPU、Wi-Fi、蓝牙、NVMe/APFS、`git`/`zsh`/`seputil`/`scutil` 全部正常存活，但 `[x1e-gpu] perf(5s)` 与 `XnuDisplay: swap_wait` 完全停摆（桌面彻底冻屏）；
    3. **未能及时自愈的源码根因**：`NativeAdrenoMetalV2` 传入 `kNMV2FenceWaitTimeoutNs = 30 s`（`91d38c1` 更长至 `60 s`），`X1EAdrenoCp.cpp` 仅截断至 `60 s`，且 `gpuIrqHandler()` 捕获 `kIrqBitHang (RBBM_HANG_DETECT)` 后仅清中断并唤醒等待者（等待者随即继续 50 ms 切片睡满 30 秒），用户在约 `24 s`（距触发 `recoverHungGpuLocked()` 差 ~6 s）时强行重启。

### 5.2 本轮已合入代码与 `26C60` KC 重编部署记录（2026-12-21 01:18，`实测` 离线校验 + ESP 部署 PASS，待 macOS 实测）
1. **A1 + A2（`patches/drivers/ArmDTPlatform-zz-platform-name-iortc.patch`）**：
   - 在 `ArmDTPlatform::configure()` 根设备树补齐 `platform-name = "x1e80100"`（保留已有值不覆盖）并当无 `arm-io/rtc` 时 `publishResource("IORTC")`。已验证基于 `$DVM` 干净源码顺序打齐 4 份 `ArmDTPlatform-*.patch` 零冲突。
2. **A3（`X1EWifi.cpp` / `X1EWifiAwdl.cpp` / `X1EApple80211.cpp`）**：
   - 改按 `IO80211InterfaceRole="Infrastructure"` / `IO80211VirtualInterfaceRole="AirLink"` + `metaCast("X1EEthernet")` 匹配，消除插 USB 网卡致接口名漂移风险；`kScanTypeCached` 空缓存时直接返回，避免冷启退化为阻塞全信道扫描。
3. **A4（`X1EFastRpcStd.h`）**：
   - `opsOpenDir()` 将 `if (vh) x1e_adsp_fw_close(vh)` 移出尺寸判断块，修复空/超大 `json.lst` 泄漏 Data 卷 vnode；新增 `closeSessionFiles()` 于 `listenerThreadEntry()` 退出收尾释放未显式关闭的 `kind=1` VFS / `kind=4` `roMem` 与 `dirs[]`。
4. **GPU 快速卡死检测与自愈（`X1EAdrenoCp.cpp`）**：
   - `gpuIrqHandler()` 原子统计 `irqHang`（`kIrqBitHang`）与 `lastFaultIrqStatus`；
   - `x1eGpuWaitFence()` 监测双环 `done`/`rptr` 与 `irqFence` 进展，全环零进展时按梯度快速触发 `recoverHungGpuLocked()`（SMMU CB0 fault `>= 0.5 s`、`RBBM_HANG_DETECT` IRQ `>= 2.0 s`、无硬件报错兜底默认 `10.0 s`，可用 `x1e-gpu-hang-ms=<ms>` 调整或 `0` 关闭），并加 `recoveryEpoch` 校验防多线程并发重复复位，单环分支亦补齐 `memptrs[0].cpu[1] = curSeq` 推进。
5. **重编产物与离线校验（`X1E_KC_PROFILE=26C60`，全绿，`config/unixnu.toml` 保持 `405/1023 B` 不动）**：
   - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`kern.uuid=e8697a6e-f0db-3b5b-8404-59e58bfa82b4`，`verify_26c60.py` 全绿），SHA-256 `168470ceb03562f9c6c239ee98effe2050b39bb856dc930ea5c9980a5d4ef27d`；
   - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `4c85758e9dd27f140fab487771d03593acf60162908fd65b15e39a1102c26688`；
   - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
   - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
   - 二进制特征串全命中：`ArmDTPlatform: platform-name unavailable`、`IORTC`、`IO80211InterfaceRole`、`IO80211VirtualInterfaceRole`、`WaitFence(IRQ) FAST HANG`、`fast-rbbm-hang-irq`、`fast-fence-stall`、`x1e-gpu-hang-ms`；
   - 离线与宿主回归全绿：`verify_stage1.py`、`check-bootargs-len.py`（`405/1023 B`）、`test_check_bootargs_len.py`、ASan+UBSan `test_gpu_slumber` & `test_sleep_board_power`。

### 5.3 进 macOS 实机验收结果（2026-12-21 01:21–01:28，`168470ce` / `kern.uuid=E8697A6E-F0DB-3B5B-8404-59E58BFA82B4`）
1. **平台与 Siri（A1 + A2，`实测` ✅ PASS）**：
   - `ioreg -p IODeviceTree -d 2 -l` 确认根节点 `K114cAP` 含 `"platform-name" = <"x1e80100">`；
   - `ioreg -r -d 1 -l -w0 -c IOResources` 确认 `"IOResourceMatched"` 含 `"IORTC"` 且 `"IORTC" = "IOService"`；
   - `SiriPreferenceExtension`、`axassetsd`、`assistantd` 均正常拉起，`01:21:37` 开机后 `~/Library/Logs/DiagnosticReports/` 与 `/Library/Logs/DiagnosticReports/` **零新增** `sirittsd` / `axassetsd` / `SiriPreferenceExtension` / `assistantd` 崩溃报告。
2. **FastRPC、AWDL 与其余基线模块（A4 + 回归，`实测` ✅ PASS）**：
   - `debug.x1e_fastrpc_status`：`st=5 run=1 open=1 reg=1 smmu=1 cb=71 tx=3215 rx=3214 calls=3210 ok=656 miss=3 wr=533 ram=294 err=0`，`X1ESensors` `act=1 req=202 respOk=202 respErr=0 cname="tcs3408"`；
   - AWDL（`findAwdlEthernet()` 角色匹配）：`debug.x1e_wifi_awdl_stats` `started=1 attached=1 power=1 sync=1 drv_en=1 services=7 coex2g=0`，`wifip2pd` 正常接管 `awdl0`；
   - 其余基线全绿：蓝牙 `BCM_4355` `State: On`、音频 `X1EAudioStatus st=70 err=0 paRec=0/0`、90 Hz 显示 `Underrun=0`、CPU `gov=4`、深睡配置 `x1e_sleep_enable=1 pd_mode=4`、GPU Slumber `mode=1 fail=0`、`x1e_gpu_xring_stats to=0`、`check-bootargs-len.py` `405/1023 B`。
3. **A3（`X1EWifi.cpp` 角色匹配）引发的 Wi-Fi 未第一时间自动连网回归（`实测` ❌ 复现并 100% 根因闭环，已落盘修复待 Linux 重编 KC）**：
   - **现象（`实测`）**：开机登录桌面后 Wi-Fi 未第一时间自动连接，延迟约 `74 s`（开机 `31.5 s` 网卡就绪，直至 `91.7 s` 触发 60 秒兜底后台扫网、`105.1 s` 才完成关联与 DHCP）。
   - **完整证据链（`debug.x1e_wifi_a80211_log` + `/usr/bin/log show --last boot` `airportd`）**：
     1. 改动前（`3fd40792`），`X1EWifi.cpp::findX1EEthernet()` 匹配 `IOInterfaceName == "en0"`，会在 `IOSleep(1000)` 中阻塞至 BSD 分配 `en0`（约 `t = 31.5 s`，此时 `airportd` 已于 `t = 28.2 s` 启动并就绪）；
     2. 改动后（`8078358`），`findX1EEthernet()` 改按 `IO80211InterfaceRole == "Infrastructure"` 匹配（`X1EEthernet::start()` 早在 BSD 分配 `en0` 前 27 秒即已发布），导致 `ethAttach()` 在 **`t = 4.163 s`** 立刻返回，`worker` 随即拉起射频并在 **`t = 4.418 s`** 调用 `x1e_a80211_driver_available()`：
        - `4.418 a80211: event 55 (248 bytes) -> 0` 发向空内核（早于 `airportd` 启动 `24 s`、早于 `en0` 挂入 BSD `27 s`）；
        - 同时把 **`gDriverAvailablePosted` 永久置为 `true`**；
     3. 至 `t = 31.487 s`（`01:22:05.256`）`airportd` 发现 `en0` 并首次查询 `kCardCaps`（`req 2 uc get type 12`）时，`X1EApple80211.cpp:1313` 见 `gDriverAvailablePosted == true` 直接跳过补发 `event 55`（`APPLE80211_M_DRIVER_AVAILABLE`），后续 `power set 1`（`31.654 s`）亦未补发；
     4. 整次开机期间 `airportd` 从未收到 `event 55`，`CWFAutoJoinManager` 永久停留在 `DriverUnavailable` 状态：`01:22:05.516`（开机）、`01:22:25.548`/`25.694`（用户登录）、`01:23:20.312`（连网后）乃至 `01:25:21.369`（开机 4 分钟后）**每一次 Auto-Join 全部被秒拒**：
        `AUTO-JOIN: Auto-join aborted (requeued=0, cancelled=0, error=(37 'driver not available'), reason=DriverUnavailable)`（若直接深睡唤醒同样会命中 `DriverUnavailable`）。
   - **已落盘修复（[X1EApple80211.cpp](../../tools/stage1-kc/native-wifi/X1EApple80211.cpp)，保留 A3 角色匹配抗漂移优势）**：
     1. 新增 `gClientSeen`（首次进入 `handle()` 置位）：`x1e_a80211_driver_available()` 在 `gClientSeen == false`（开机 `t = 4.4 s` 早于 `airportd`）时不再提前置位 `gDriverAvailablePosted`，避免毒化后续 `kCardCaps` 补发；
     2. 新增 `gDriverAvailableOnPowerOn`（`power set 0` 清零）：`case kPower` 打开射频（`on == true`，含幂等 `already on` 分支，此时 `airportd` 已 100% 完成 `interfaceAdded` 与 `keventMonitor` 注册）与 `x1e_a80211_post_wake()` 均确保随 `kEvPowerChanged` 一并发送 `kEvDriverAvailable`（`event 55`），同时覆盖冷启、`airportd` 重启与深睡唤醒三条路径。
   - **下一步（切 Linux 跑 `KC_ONLY=1` 一趟闭环）**：
     - `X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh && python3 tools/stage1-kernel/verify_stage1.py --macho build/xnu-x1e/26C60/efi/kernel-x1e.macho --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt && sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60`；
     - 回 macOS 复测冷启 Wi-Fi 秒级自动连网（确认 `airportd` 零 `DriverUnavailable`、`debug.x1e_wifi_a80211_log` 在 `31.x s` 出现 `event 55`）及一次短深睡唤醒自动重连，全绿后即可将 A1–A4 与 GPU 快速自愈汇入 `docs-dev/done/`。

### 5.4 Linux 侧同步 + Wi-Fi `event 55` 与亮屏省电修复重编（2026-12-21，`实测` 离线校验 PASS，待部署复测）
1. **同步 macOS 提交**：快进同步 `f9de0ea`（`X1EApple80211.cpp` `event 55` 修复）与 `7363ba0`/`33db468`（`x1e-vt-encoderd` 动态壁纸 VPU33 旁路与省电验收）至 Linux `dev`。
2. **随同合入两项亮屏省电修复（原 `B06 §4`，现升格归档至 [T03](03-power-battery-optimization.md)）**：
   - `config/unixnu.toml`：移除排查期残留的 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`，恢复默认 `osi=1 + cpuidle level=1`（同时解锁 macOS 侧免重启热测 `sysctl -w machdep.x1e_cpuidle_level=2`），`args` 缩至 **`370 / 1023 B`**；
   - `tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`：调整默认 GPU DCVS 档位为 `compute_boost=0`（原 `11`）、`dcvs_target=65`（原 `35`）、`dcvs_swap_opp=3`（原 `5`）、`anim_opp=3`（原 `7`，4 档阶梯仍随负载自动拉升至 `800/1000/1250 MHz` 且轻载不锁 `BW 7/8`）、`wakeOpp=5`（原 `7`），全部保留 boot-arg 与 `sysctl`/`X1EControlBar` 覆盖能力。
3. **重编产物与离线校验（`X1E_KC_PROFILE=26C60`，全绿）**：
   - `kc-x1e.macho`：`85.22 MiB`（`108` entries、`438,404` chained pointers、`444` 非重叠段、`94` Apple kext UUID 匹配，`kern.uuid=e8697a6e-f0db-3b5b-8404-59e58bfa82b4`），SHA-256 `d9822857ed05996bf4f34c1ea62fe678cf3a1fcf484f2bf293d340236cb682ae`；
   - `kc-x1e.macho.adt`：`20,552 B`，SHA-256 `e225ec711be651b738b5b89c267568d0cd08290303a05c1185ede81de79e7c2a`；
   - `kc-x1e.macho.gpuaddon`：SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`；
   - `kc-x1e.macho.trustcache`：SHA-256 `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`；
   - 二进制特征串全命中（含新增 `a80211: post_wake link_down + driver_available + power_changed posted` 及全部 A1–A4 / GPU 快速自愈特征串）；
   - 离线与宿主回归全绿：`verify_stage1.py`、`verify_26c60.py`、`check-bootargs-len.py`（`370/1023 B`）、`test_check_bootargs_len.py`、ASan+UBSan `test_gpu_dcvs` / `test_gpu_slumber` / `test_sleep_board_power`。

### 5.5 `d9822857`（`f4fb74f`）macOS 实机复测验收（2026-12-21 10:28–10:33，`实测` 全部 PASS）
1. **内核身份与省电默认值（✅ `实测` PASS）**：
   - `kern.uuid=E8697A6E-F0DB-3B5B-8404-59E58BFA82B4`、`kern.boottime=2026-12-21 10:28:56`；`kern.bootargs` 已无 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`（`370/1023 B`），保留 `x1e-sleep=1 x1e-gpu-slumber=1`；
   - `machdep.x1e_cpuidle`：`level=1 psci=1 osi=1 core_ok=2,746,390 err=0(0)`（核心级断电与 PSCI OSI 开机默认生效零报错）；
   - GPU 默认 DCVS 生效：`compute_boost=0 / anim_opp=3 / dcvs_swap_opp=3 / dcvs_target=65`，开机 17% 负载稳在 `800 MHz (OPP 6 / BW 6)`，不再锁死 `1250 MHz / BW 8`。
2. **Wi-Fi `event 55` 修复（冷启 + 802.1X 企业网深睡醒后免手点自动重连，✅ `实测` PASS）**：
   - 冷启 `debug.x1e_wifi_a80211_log`：`4.471 s` → **`28.193 s event 55 (248 B) -> 0`**（`kCardCaps` 精准补发）→ **`29.334 s power set 1 + event 55 -> 0`**，冷启自动连网；
   - 免手点 `pd_mode=4` 深睡（`20.023 s`，`apss=19998 ms` = `99.88%`，首次叠加 `osi=1 + cpuidle=1` 全通）：
     - `201.214 s` 精准打出 **`event 55 (248 B) -> 0`** 与 **`a80211: post_wake link_down + driver_available + power_changed posted`**；
     - `209.623 s` `airportd` 全自动发起 802.1X 企业网（`5280 MHz, auth 0x1/0x4`）关联，**`154 ms`** 完成 802.11 关联并走完 EAP-PEAP/4-way 与 DHCP 获取 IPv4（`debug.x1e_wifi_sleep_stats` `33 ms, imsi_mask=0, m3_fail=0`），零手动点击。
3. **跨深睡全子系统零回归（✅ `实测` PASS）**：
   - GPU Slumber 跨 `pd_mode=4` 整簇断电实测 **`entries=2 wakes=2 warm=2 cold=0 fail=0 (last_wake_us=4339, max=4956)`**（零冷重载、零失败！）；
   - DPU/eDP D3、Board GDSC（`to=0`）、NVMe、USB（`wake_ok=1`）、BT、Audio（4 功放 `5000000`）全部 `1/1`；
   - CDSP NPU 存活：`HMX_GEMM_W8A8_VERIFY 64x32x32 rc=0 max_err=0.000756`；
   - 动态壁纸与解码守护进程零空转：`x1e-vt-encoderd` `0.0%`、`WallpaperAerialsExtension` `0.0%`；机身冷却至 `tsens max=47.4 °C / ec_temp=43 °C / 3401 RPM`。
