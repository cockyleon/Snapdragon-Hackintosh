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
updated: 2026-12-21
---

# T02：社区项目调研与精选借鉴（`iicto` + `dumike`）

## 1. 调研背景与覆盖仓库（2026-12-21）
已本地拉取并逐项与当前 `dev`（`26C60` / KC `3fd40792`）源码及实机状态比对：
1. **`iicto/X1EAudio-MicNS`**：基于与本仓库逐字节一致的 `X1EAudioAbi.h`（`实测` `diff -u` 无差异），在用户态 `X1EAudio.driver` 内嵌 RNNoise，采用单插件双设备（原设备 `Yoga Slim 7x Audio` + 独立降噪麦 `Yoga Slim 7x Mic (Noise Reduced)`）与分方向引用计数，零内核改动。
2. **`iicto/X1EControlBar`（v1.5.0）**：纯 SwiftUI + AppKit 菜单栏监控与调控工具（融合 `Kanepan/X1EControlBar`），支持三级功耗源（`debug.x1e_power` PLD / `debug.x1e_cpu_power_mw` / X1E-78-100 物理估算）、30 分钟曲线、PSCI/DDR 诊断、30 列 CSV 录制、PMIC 限充与 EC 协同（仓库内另附 `EC163-v3-port-quiet55-64KiB.bin` 修改版 EC 固件参考，**遵循固件红线严禁自动刷写**）。
3. **`dumike/yoga-83ed-macos-handoff`（及 `dumike/Snapdragon-Hackintosh` PR #31/#32/#33 分支）**：同款 Yoga Slim 7x 83ED（32 GiB）双机实测与补丁集合。完整逐项源码级审阅、diff 拆解与取舍矩阵详见独立专题文档 [../research/dumike-yoga-83ed-handoff-audit.md](../research/dumike-yoga-83ed-handoff-audit.md)。

---

## 2. 用户态即时可用项（无需重编 KC）

### 2.1 `iicto/X1EAudio-MicNS`（已通过本机单测、编译与探针构建，待本机 `sudo` 热部署，`实测`）
- **验证命令与结果**（`实测`）：
  - `diff -u tools/stage1-kc/native-audio/X1EAudioAbi.h ../X1EAudio-MicNS/X1EAudioAbi.h` → **ABI 完全一致**。
  - `bash build-x1e-audio-ns.sh` → 5/5 宿主机全链路单测全过（粉红噪声抑制 `34.2 dB`、`±200 ppm` 漂移 0 欠载、写指针跳变恢复、双设备分方向引用计数防误杀）；成功产出 `arm64 + arm64e` 通用胖包（`433,312 B`）及薄 `arm64e` 包（`203,936 B`）。
  - 已编译并自签实机探针 `out/x1e_audio_probe`（`34 KB`）及本机一键部署/回滚脚本 `install-local.sh`（因本机 `sudo` 需交互输密，待用户终端执行一键安装并自动跑探针）。
- **部署与回滚**：仅替换 `/Library/Audio/Plug-Ins/HAL/X1EAudio.driver` 并重启 `coreaudiod`（部署前备份至 `/Library/Audio/Plug-Ins/HAL_Backup/X1EAudio.driver.orig`），零内核改动、5 秒可回滚（`bash install-local.sh --rollback`）。

### 2.2 `iicto/X1EControlBar` v1.5.0（已完成 `gov=4` + CLT 原生适配编译并安装运行，`实测`）
- **本机实测与已完成适配**（`实测`）：
  1. **CLT 原生编译修复**：修复 `build.sh` 在 macOS bash 3.2 `set -u` 下对空数组 `EXTRA_SWIFTC_ARGS` 报错；将全项目 4 处 `@State`（`DashboardView.swift` 3 处、`PowerCurveView.swift` 1 处）迁至 `TelemetryStore`（`@Published`），绕过 macOS 27.3 CommandLineTools（Swift 6.4.2）缺失 `SwiftUIMacros` 的限制，实现本机零 Xcode 零告警原生编译。
  2. **`gov=4 (schedutil)` 适配**：在 `YogaPower.swift`、`DashboardView.swift`、`Models.swift`、`AutoGovernor.swift`、`AppController.swift` 中将 `gov=4` 纳入原生动态调频（恢复动态调频优先 `gov=4`、回退 `gov=3`，不再将本机 `schedutil` 降级回 `gov=3`）。
  3. **单测与实机启动验收**：`bash Tests/check.sh` 12/12 全过；`bash build.sh` 原生编译签名通过；已安装至 `/Applications/X1EControlBar.app` 并启动常驻（零崩溃报告）；实测 `debug.x1e_cpufreq_gov=4` 保持不变，且离电自动 GPU 节能（`BatteryGPU`：`anim_opp=0 / dcvs_target=75`）在 `gov=4` 下正常生效。
  4. **电池限充工具**：已从 `tools/macos/x1e-battery-set.c` 原生编译并自签 `x1e-battery-set`（`34 KB`），待用户随 `sudo` 一并装入 `/usr/local/bin/x1e-battery-set` 后即可在控制栏内切换 65%/85%/95% 硬件限充。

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

### 5.3 进 macOS 后验收清单
1. **平台与 Siri（A1 + A2）**：核对 `ioreg -p IODeviceTree -d 1 -l | grep platform-name`（应为 `"x1e80100"`）、`ioreg -l -w0 -p IOService -n IOResources | grep IOResourceMatched` 含 `"IORTC"`；打开「系统设置 → Siri」不闪退，观察 `~/Library/Logs/DiagnosticReports/` 无新增 `sirittsd` / `axassetsd` / `SiriPreferenceExtension` 崩溃；
2. **Wi-Fi 与 FastRPC（A3 + A4）**：验证冷启自动连网、深睡唤醒自动重连与 AWDL 正常挂载，传感器 `debug.x1e_fastrpc_status` 保持 `st=5 run=1 err=0`；
3. **GPU 与用户态项**：正常日用观察 GPU 稳定性（若偶发卡死，确认 0.5–10 s 内自动软复位恢复并记录 `WaitFence(IRQ) FAST HANG` 故障寄存器）；按需在 macOS 终端安装已编好的 `X1EAudio-MicNS` / `x1e-battery-set` / `x1e-vt-encoderd`。
