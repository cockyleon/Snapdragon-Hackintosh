# `dumike/yoga-83ed-macos-handoff` 逐项源码级审阅与借鉴指南

> **审阅日期**：2026-12-21  
> **对照基线**：我方 `cockyleon/Snapdragon-Hackintosh` `dev` 分支（macOS 27.3 `26C60` / KC `3fd40792` / Lenovo Yoga Slim 7x 83ED 32 GiB）  
> **审阅对象**：
> - `dumike/yoga-83ed-macos-handoff`（主交接库，含 `docs/`、`patches/`、`macos/`、`tools/`、`evidence/`）
> - `dumike/Snapdragon-Hackintosh` 对应 PR 分支（`fix/fastrpc-sensor-ro-snapshot`、`fix/armdtplatform-platform-name`、`fix/armdtplatform-options-iortc`、`fix/wifi-role-matching`、`fix/wifi-cached-scan-empty`）
> - `dumike/x1e-metal-build`（Photos XR + XR10 合并构建思路）
>
> **编写原则**：所有结论均逐行核对双方源码与本机实测状态（标注 `实测` / `上游文档` / `推断`），严格区分“**解决真问题的极简代码**”与“**我方已有/不必要引入的冗余代码**”，便于按需逐项拍板。

---

## 一、一页决策总表（先看这张表即可决定取舍）

| 编号 | 项目 | 改动量 | 是否重编 KC | 是否重编 XNU | 本机真实收益 | 风险 | 建议 |
| :---: | :--- | :---: | :---: | :---: | :--- | :---: | :---: |
| **A1** | 根设备树补 `platform-name="x1e80100"`（#32） | ~6 行 | ✅ `KC_ONLY=1`（或改 ADT） | ❌ | **直接消除本机每日 `sirittsd` / `axassetsd` / `SiriPreferenceExtension` 崩溃**（`实测` 今天已崩 8 次） | 极低 | **强烈建议拿** |
| **A2** | `ArmDTPlatform` 发布 `"IORTC"` 资源（#32） | ~6 行 | ✅ `KC_ONLY=1` | ❌ | 消除 `IOKitInitializeTime()` 缺 `IORTC` 时最长 30 秒潜在等待（`实测` 本机 `IOResourceMatched` 确实无 `IORTC`） | 极低 | **强烈建议拿** |
| **A3** | Wi-Fi 角色匹配 + 空缓存扫描短路（#33） | ~10 行（3 文件） | ✅ `KC_ONLY=1` | ❌ | 防止插 USB 网卡导致 `en0`/`awdl0` 编号漂移失配；避免冷启空缓存触发阻塞全信道扫描 | 极低 | **建议顺手拿** |
| **A4** | `X1EFastRpcStd.h` `opsOpenDir` 泄漏与退出清理（#31 尾项） | ~12 行 | ✅ `KC_ONLY=1` | ❌ | 修复 `json.lst` 异常尺寸时泄漏 Data 卷 vnode 及 listener 退出残留内存 | 极低 | **建议顺手拿** |
| **A5** | XNU `0020` 关机 VFS 打点 + 干净 `RB_HALT`→`SYSTEM_OFF` | ~90 行（4 个 XNU 文件） | ✅ | ✅ **需重编 XNU** | 仅在关机偶发卡死变重启时有价值；当前未复现关机重启时改动面偏大 | 低–中 | **暂缓 / 遇到关机变重启再拿** |
| **A6** | `build-ath12k-objs.py` 未应用 `AWDL_FIX`/`AWDL_SESSION` | ~6 行 | 仅用 `dp_mode=4` 时 | ❌ | 我方日常 `x1e-awdl-dp=0`，当前完全不触发 | 极低 | **留档备忘，开 `dp_mode=4` 前再修** |
| **B 类** | 诊断脚本、分辨率工具、改密/CMIO/OTA 运维手册 | 0 内核改动 | ❌ | ❌ | 零风险、随用随查 | 零 | **按需直接参考** |
| **C 类** | 睡眠、NPU、冷启时钟、32G、GPU 抢占、#21–#24 等 | — | — | — | **我方 `dev` 已领先或已包含** | — | **明确跳过** |

---

## 二、A 类：逐项源码级拆解（我方当前 `dev` 确实缺失的补丁）

### A1. 根设备树缺失 `platform-name = "x1e80100"`（上游 #32）

- **来源文件**：`yoga-83ed-macos-handoff/patches/26c60-fixes/platform/ArmDTPlatform-x1e-zz-platform-name.patch`
- **根因机制**（`实测` + `上游文档`）：
  - macOS `MobileGestalt` 从 `IODeviceTree:/` 读取根属性 `platform-name`（`OSData`）作为 `HardwarePlatform`。
  - 当该属性缺失时，`SiriTTS` 内部 `NeuralTTSUtils::is_ane_available()` 获取到 `NULL`，未经判空直接传给 `CFStringCompare`，触发空指针解引用 `SIGSEGV (0x0)`。
- **本机实测证据**（`实测`，2026-12-20/21）：
  - 我方 `tools/stage1-kernel/build_x1e_adt.py`（L440–455）与 `patches/drivers/ArmDTPlatform-*.patch` 均未写入 `platform-name`；实机 `ioreg -p IODeviceTree -d 2 -l` 确认无此属性。
  - 本机 `~/Library/Logs/DiagnosticReports/` **仅 2026-12-20 当天就记录了 8 次对应崩溃**：
    - `SiriPreferenceExtension-2026-12-20-201540.ips`（1 次）
    - `sirittsd-2026-12-20-*.ips`（4 次，核查栈帧精确命中 `CFStringCompare` ← `NeuralTTSUtils::is_ane_available()` ← `NeuralTTSUtils::is_neural_tts_platform()`）
    - `axassetsd-2026-12-20-*.ips`（3 次）
- **核心补丁逻辑**（仅 6 行，若已有值则完全不覆盖）：
  ```cpp
  if (provider->getProperty ("platform-name") == nullptr) {
    char boardPlatform[] = "x1e80100";
    if (!provider->setProperty ("platform-name", boardPlatform, sizeof (boardPlatform))) {
      IOLog ("ArmDTPlatform: platform-name unavailable\n");
    }
  }
  ```
- **副作用评估**：零副作用，不动原有 `board-id` / `model` / `/arm-io`，且可选择放在 `ArmDTPlatform` 补丁里（所有 ADT 通用）或直接加进 `build_x1e_adt.py` 根节点。
- **验收标准**：重启后 `ioreg -p IODeviceTree -d 1 -l | grep platform-name` 显示 `"x1e80100"`；打开「系统设置 → Siri」不闪退，观察 24 小时无新增 `sirittsd` / `axassetsd` 崩溃日志。

---

### A2. `ArmDTPlatform` 发布 `"IORTC"` 资源（上游 #32）

- **来源文件**：`yoga-83ed-macos-handoff/patches/26c60-fixes/platform/ArmDTPlatform-x1e-z-options-iortc.patch`（仅第二 hunk；第一 hunk `excludeList() -> "('options')"` 我方已有）
- **根因机制**（`上游文档` + `实测`）：
  - 源自 `UniXNU/ArmDTPlatform@6efa85bb`：XNU 启动阶段 `IOKitInitializeTime()` 若在设备树下找不到 `arm-io/rtc`，会阻塞等待 `"IORTC"` 资源就绪，最长阻塞 **30 秒**。
- **本机实测证据**（`实测`）：
  - 我方仓库 `patches/drivers/ArmDTPlatform-z-nvram-options.patch` 仅排除了 `options`，`ArmDTPlatform-z-uefi-utc-seed.patch` 解决了 UEFI UTC 冷启授时，但全仓库 `grep -rn 'IORTC' patches/ tools/` 为空。
  - 实机 `ioreg -l -w0 -p IOService -n IOResources` 的 `IOResourceMatched` 包含 `"IONVRAM"`、`"IOTimeSyncTime"`，**不含 `"IORTC"`**（`IOKitDiagnostics` 类表中 `"IORTC"=0`）。
- **核心补丁逻辑**（仅 6 行，紧跟 `IODTPlatformExpert::configure(provider)`）：
  ```cpp
  IORegistryEntry *rtc = provider->childFromPath ("arm-io/rtc", gIODTPlane);
  if (rtc != nullptr) {
    rtc->release ();
  } else {
    publishResource ("IORTC");
  }
  ```
- **副作用评估**：与我方现有的 `ArmDTPlatform-z-uefi-utc-seed.patch` 零冲突、互补（前者提供真实冷启 UTC 时间，后者避免内核等待不存在的 `IORTC` 驱动）。
- **验收标准**：`ioreg -l -w0 -p IOService -n IOResources | grep IOResourceMatched` 出现 `"IORTC"`，冷启时间维持准确。

---

### A3. Wi-Fi 角色匹配 + 空缓存扫描立即返回（上游 #33）

- **来源文件**：
  - `yoga-83ed-macos-handoff/patches/X1EWifi-83ED.patch` → `tools/stage1-kc/native-wifi/X1EWifi.cpp`
  - `yoga-83ed-macos-handoff/patches/X1EWifiAwdl-83ED.patch` → `tools/stage1-kc/native-wifi/X1EWifiAwdl.cpp`
  - `yoga-83ed-macos-handoff/patches/26c60-fixes/board/03-X1EApple80211-cached-scan.patch` → `tools/stage1-kc/native-wifi/X1EApple80211.cpp`
- **源码逐行核对**（`实测`）：
  1. **角色匹配替代硬编码接口名**：
     - 我方 `X1EEthernet.cpp:709-711` **已经**在 BSD 分配 `en0`/`awdl0` 之前发布了 `IO80211InterfaceRole="Infrastructure"` 和 `IO80211VirtualInterfaceRole="AirLink"`。
     - 但我方 `X1EWifi.cpp:1226` 仍在查 `IOInterfaceName == "en0"`，`X1EWifiAwdl.cpp:605` 仍在查 `IOInterfaceName == "awdl0"`。如果开机插着 USB 网卡（如 `RTL8153`）或接口命名时序变化，硬编码名字有失配风险；改为匹配角色属性 + 保留 `ctl->metaCast("X1EEthernet")` 检查，逻辑更干净且完全消除时序依赖。
  2. **空缓存扫描不退化为主动全信道扫描**：
     - 我方 `X1EApple80211.cpp:898` 当前为：
       ```cpp
       if (scanType == kScanTypeCached && nw_wifi_bss_count() > 0) {
       ```
     - 当开机早期 BSS 缓存尚为空、上层 `airportd` 请求 `kScanTypeCached`（type 3）时，会漏过该分支退化成阻塞式全信道主动扫描，拖慢冷启自动连网。改为 `if (scanType == kScanTypeCached)` 立即返回当前缓存（即使 0 条），严格符合 Apple80211 契约。
- **副作用评估**：极低，三处总共改动 ~10 行；但合入后须做冷启 + 睡眠唤醒 Wi-Fi 自动重连 + AWDL/AirDrop 回归。

---

### A4. FastRPC `opsOpenDir` vnode 句柄泄漏与退出清理（上游 #31 尾项）

- **来源文件**：`yoga-83ed-macos-handoff/patches/26c60-shutdown/sensor.patch`（对应 `tools/stage1-kc/native-display/X1EFastRpcStd.h`）
- **源码逐行核对**（`实测`）：
  - **主修复我方已有**：我方 `X1EFastRpcStd.h:650-663` 已实现 `kind=4u`（`roMem` 预读 `<= 4 MiB` 只读传感器文件并立刻 `x1e_adsp_fw_close(vh)`，以及 `X1EGopDisplay.cpp:7094` 调用 `closeAllOpenVfsHandles()`），所以**不需要照搬对方整个 `sensor.patch`**。
  - **我方仅剩 2 处极小边角缺口**：
    1. `X1EFastRpcStd.h:834-856` 的 `opsOpenDir()` 中，`x1e_adsp_fw_close(vh)` 写在 `if (vh && sz > 0 && sz < 32768u)` 内部；若 `json.lst` 为空或 `>= 32 KiB`，会泄漏一个 Data 卷 vnode 引用计数（关机卸载隐患）。只需把 `if (vh) x1e_adsp_fw_close(vh);` 挪出该 `if` 块即可（2 行改动）。
    2. `listenerThreadEntry` 退出路径（`X1EFastRpcStd.h:1188` / `1358`）未释放 ADSP 未显式 `close` 的 `kind=4u` `roMem` 内存块与 `dirs[]` 槽位；补一个 8 行 `closeSessionFiles()` 即可收口。
- **副作用评估**：纯资源回收收口，零功能行为变化。

---

### A5. XNU `0020` 关机 VFS 打点与干净 `RB_HALT`→`SYSTEM_OFF`（按需暂缓）

- **来源文件**：`yoga-83ed-macos-handoff/patches/26c60-shutdown/shutdown.patch`
- **改动范围**：直接打在 XNU 源码 4 个文件（`osfmk/arm/arm_init.c`、`bsd/kern/kern_shutdown.c`、`bsd/vfs/vfs_subr.c`、`bsd/vfs/vfs_syscalls.c`），共约 90 行。
- **核心原理**：
  - 我方当前 `patches/xnu-x1e/0020-x1e-reboot-trace-and-watchdog.patch` 的 15 秒关机看门狗超时后，无条件执行 `PE_halt_restart(X1E_PE_RESTART_CPU)`（即卡住就强制重启）。
  - `shutdown.patch` 做了两件事：
    1. 在 VFS 卸载关键点（`vflush`、`vnode-iocount`、`fs-unmount`、`mount-refdrain` 等）用原子静态字符串指针记录 `vfs=` 和 `wait=`，超时打印能一眼定位卡在哪一步；
    2. 仅当**全部条件严格满足**（`howto == RB_HALT && nbusy == 0 && vfs_unmountall_finished && mounts == 0 && u_errs == 0 && hostboot_option == HOST_REBOOT_HALT`）时，若后续 `host_reboot` 仍触发看门狗，则执行 `PSCI SYSTEM_OFF` 真正关机而不是异常重启。
- **为什么建议暂缓**：
  - 改动涉及 XNU 本体（必须跑完整 XNU 编译而非 `KC_ONLY=1`）；
  - 且我方已有 `roMem` 预读 + 深度睡眠 + 正常关机实测，目前没有“关机卡死变重启”的痛点；秉承“不轻易合入当前用不上的大块内核改动”，**保留文档索引，将来若真的遇到关机异常重启再启用即可**。

---

### A6. `build-ath12k-objs.py` 漏应用 `AWDL_FIX` / `AWDL_SESSION` 隐患

- **来源对照**：`yoga-83ed-macos-handoff/patches/26c60-fixes/board/05-WiFi-BA.patch` vs 我方 `tools/stage5-wifi/build-ath12k-objs.py`
- **源码实测发现**（`实测`）：
  - 我方 `build-ath12k-objs.py` 第 29–30 行定义了 `AWDL_FIX`（`Ath12kWifi-awdl-ba-deadline.patch`）和 `AWDL_SESSION`（`Ath12kWifi-awdl-ba-session.patch`），第 495 行也在缓存签名里计算了它们的哈希，但 `patched_bridge()`（L91–171）**漏了实际应用这两个补丁**。
  - 当前我方默认走 `x1e-awdl-dp=0`（绕开 HWDP/BA），日常零影响；仅留档提醒，以后若启用 `dp_mode=4` 时别忘了补齐。

---

## 三、B 类：零内核侵入的实用脚本与运维参考（随取随用）

这些不改一行业务代码，直接放在 `yoga-83ed-macos-handoff` 本地目录里随时可查或借用：

1. **Wi-Fi 启动与关联时序分析**：`tools/wifi-timeline.sh`
   - 只读解析 `/usr/bin/log show --last boot --style ndjson`，打印开机到 `x1e-wpa_supplicant`、`airportd`、`configd`、DHCP、AWDL 各个时间点和超时计数，排查连网慢非常顺手。
2. **触控板状态一键体检**：`tools/trackpad83.sh`
   - 只读查看 `com.apple.mouse.tapBehavior`、系统触控板偏好、`ioreg -c SnapI2CHIDMultitouch` 运行时属性与桌面 Spaces 数量。
3. **带防光标偏移过滤的分辨率切换器**：`macos/YogaDisplay-v3.1.js`
   - 纯 JXA AppKit 弹窗，带 15 秒未确认自动回滚，并自动过滤 macOS 27.3 已知的 9 个安全区光标偏移分辨率（`1958×1224`..`3674×2296`）。
4. **系统设置改登录密码报 `5103` 一次性手册**：`docs/26c60-login-password.md`
   - 无 SEP 机型缺少 SecureToken 导致系统设置改密失败（`ODErrorCredentialsOperationFailed 5103`）时，可临时给用户 `AuthenticationAuthority` 追加 `;DisabledTags;SecureToken` 完成一次改密，改完**立即删回原样**（严禁写入常驻模板）。
5. **CMIO 摄像头 SIP 降权与隐私绿点参考**：`docs/second-camera-cmio.md`
   - 证实了 ad-hoc 签名的 CMIO 系统扩展只需在激活那一次用 `lp-sip0=2051`，激活写入 `db.plist` 后切回日常 `lp-sip0=2050` 仍可跨重启保持 `[activated enabled]`；
   - 若未来想把我们的 `'usb '` 摄像头改回 `'bltn'` 并保留 macOS 菜单栏隐私绿点，可参考其 Preboot 软链 `SILManagerAssets.framework` 避开 `WindowServer` `SIGABRT` 的方法。
6. **防手滑 OTA 与代理校时**：`docs/2026-12-19-status-and-known-issues.md`
   - 锁定 `/Library/Preferences/com.apple.SoftwareUpdate.plist`（关闭自动下载与自动安装 macOS 更新），防止系统自动 OTA 破坏 `26C60` 补丁；
   - 若开启 Clash Fake-IP，建议将 `time.asia.apple.com` / `time.apple.com` 加入 `fake-ip-filter` 避免 NTP 校时受影响。
7. **Photos `X1E_PHOTOS_XR=1` 与本地 `XR10` 兼容思路**：`docs/2026-12-20-dual-yoga.md#metal`（及 `dumike/x1e-metal-build` `tests/combine-photos.py`）
   - 如果后续我们要在自己的 `NativeAdrenoMetalV2` 同时开启上游 `X1E_PHOTOS_XR=1`（修相册 554 缩略图）和本地通用 `XR10` shim，其“按进程分流（`Photos` / `WindowServer` 走 `photos_policy::localXR()`，其余进程走原 `XR10`）”是已验证可行的解冲突模式。

---

## 四、C 类：我方 `dev` 已领先或已解决（明确不要合入）

| 项目 | `dumike` 现状 | 我方 `dev` 当前状态 | 结论 |
| :--- | :--- | :--- | :---: |
| **原生深度睡眠** | 全部关闭（`x1e_sleep_enable=0`） | PR #29 毕业：`pd_mode=4` APSS 99.90% 断电、0.203 s 秒醒、Wi-Fi M3 醒后自动重连、WSA8845 自愈 | **我方大幅领先，忽略** |
| **Hexagon CDSP NPU** | 因 W8A8 误差 `0.7996` 及退出后重启已停用 | W8A8 `0.000756`、4 MiB VTCM `2.221 TFLOPS`、登录后 VPU 静默守卫、实况文本 6/6、Metal 1.7× 分流 | **我方大幅领先，忽略** |
| **冷启时间与 NVRAM** | 冷启回落 12 月 2 日待联网 NTP 校正 | 双 Bank NVMe NVRAM + `ArmDTPlatform-z-uefi-utc-seed.patch` 真实冷启时间 | **我方领先，忽略** |
| **GPU 抢占恢复与 Slumber** | `04-X1EAdrenoCp-recovery.patch`（且关闭 slumber） | `X1EAdrenoCp.cpp` 已含同逻辑 + GMU Slumber 三修加固已日常启用 | **我方已包含并超越，忽略** |
| **上游 #21/#22/#23/#24 & `0036`** | 双机手工同步 | 全部已在 `dev` 合入并验收（`SnapHIDReportQueue`、6 路 SMMU `0x68`、`0045 mockfs`、`0036` SHA-256 逐字节一致） | **已包含，忽略** |
| **启动参数门禁** | 菜单已达 `1010/1024 B` 非常吃紧 | 已合入 PR #26 `check-bootargs-len.py`，当前仅 `405/1023 B` 裕量充足 | **已包含且更优，忽略** |
| **32 GiB RAM / `IONetworkingFamily` / 旧 CPU Metal** | 历史遗留补丁 `y83-high.patch`、`ionet-source.patch`、`XnuCpuMetal-*` | 全部已在上游或被 `NativeAdrenoMetalV2` 淘汰 | **已过时，忽略** |
| **音频/传感器/AWDL 开机脚本** | `macos/yoga83ed-audio-awdl`（强校验 `kern.bootargs` SHA-256） | 我方内核原生自启音频、ALS、AWDL，无脆性白名单脚本 | **我方更优，忽略** |

---

## 五、D 类：纯设计取舍差异（无对错，按个人喜好）

1. **顶部面板布局**：`dumike` 选择 `y83-panel=2`（`artwork-device-subtype=0`，30 pt 全高菜单栏、无灵动岛、零 `/System` 文件修改）；我方选择 35 pt 紧凑菜单栏 + 原版灵动岛 + `X1ERoundedCorners` 圆角。
2. **摄像头传输类型**：`dumike` 用 `'bltn'` + Preboot `SILManagerAssets` 软链（保留系统绿点）；我方用 `'usb '`（零 Preboot 改动）。
3. **`PerfPowerServices`**：`dumike` 开启并设 `SMCMonitorCadence=0`（~0.17% CPU，保留电池 24 小时用量图）；我方通过 `k27-deny-exec` 禁用换取零后台开销。
4. **AWDL 数据通路**：`dumike` 用 `x1e-awdl-dp=4`（HWDP）；我方用 `x1e-awdl-dp=0`（规避 2.4 GHz STA 与 5 GHz VHT80 冲突，AirDrop 正常可用）。

---

## 六、如果你准备下手，推荐的两档极简合入策略

- **保守档（只修你机器上确定在崩的 Bug，12 行代码、`KC_ONLY=1`、零 XNU 改动）**：
  - 只拿 **A1（`platform-name="x1e80100"`）+ A2（`publishResource("IORTC")`）**。
- **完整高 ROI 档（依然只需 `KC_ONLY=1`、不碰 XNU 本体，总计 ~34 行代码）**：
  - 一次打包 **A1 + A2 + A3（Wi-Fi #33）+ A4（FastRPC `opsOpenDir` 泄漏与退出收尾）**，全部低风险、可独立验证，**不合入 A5/A6 和任何 C 类代码**。
