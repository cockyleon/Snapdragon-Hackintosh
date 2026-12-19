# Fork 开发记录与改动追踪（`cockyleon/Snapdragon-Hackintosh`）

本文件记录本 fork 相对上游 [`sqlsec/Snapdragon-Hackintosh`](https://github.com/sqlsec/Snapdragon-Hackintosh) 的所有本地改动、验证状态、在线调参方法与后续待办，方便后续同步上游（`rebase` / `merge`）或按模块单独回退与拆分 PR。

- **上游基线**：`upstream/main` @ `b7eb8dd`（2026-12-16）
- **分支约定**：
  - `main`：保持与 `upstream/main` 一致，不直接提交个人实验改动
  - `dev`：基于最新上游的日常开发与实验分支（按模块拆分独立 commit，支持单点 `git revert`）
  - `archive/dev-a28483e`：旧基线（`a28483e`）历史归档分支，完整保留此前的 Wi-Fi 802.1X（`78c1f54`）与电池 PMIC/OCV（`60bc472`）实验提交

---

## 一、当前 `dev` 已提交改动清单与验证状态

> 状态说明：✅ 已实机充分验证 · 🧪 仅宿主机单测通过（待重编 KC 上机验证） · ⏳ 尚未实机验证

| Commit | 模块 | 涉及文件 | 改动摘要 | 当前验证状态 | 独立回退 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `1579127` | CPU 调频（`schedutil`）& 光标去误唤醒 | `tools/stage1-kc/native-display/X1ECpuFreqPolicy.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_cpufreq_policy.cpp` | 新增 Linux 主线风格频率无关调频器 `gov=4`（`1.25 × f_cur × util/1024`、饱和 1 tick 直达 3.42 GHz、PELT 风格 EWMA 衰减、48 ms 降频防抖、120 ms 单集群 1.44 GHz 温和 HID 辅助），完整保留 `gov=3`；修复静止光标刷新误触发 `x1eNoteUserInteraction()` | ✅ **实机与 A/B 跑分通过**（2026-12-15）<br>空载三集群回落 `710.4 MHz`（降 9°C / 降 1000 RPM），12 核突刺 `t+183ms` 满频 `3.42 GHz`；同环境 Geekbench 7 CPU `2,045/13,775` vs `gov=3` `2,073/13,459`（单核 -1.35% / 多核 +2.35%） | `git revert 1579127` |
| `c2f02f6` | GPU DCVS 轻载降频与输入地板 | `tools/stage1-kc/native-gpu/X1EGpuDcvsPolicy.h`<br>`tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`<br>`tools/stage1-kc/native-gpu/test_gpu_dcvs.cpp` | `swapFloor` 仅在实际抬频时清零 `downCount`；`realComputeBurst` 收紧为 `computeDelta>=4 && busy>=25%` 或 `busy>=55%`；`inputActive` 窗口收敛至 250 ms，轻度输入/动画统一使用 `rtAnimOpp` 地板（负载 ≥30% 立即拉满 1250 MHz） | ✅ **DCVS 与微基准实机通过**（2026-12-15）<br>静止稳定 `687 MHz`、互动拉满 `1250 MHz`，同环境微基准与旧策略持平；注：同期实测发现 `x1e-gpu-preempt=3` 会导致 Electron 打字狂闪（`preempt=0` 根治，待回 Linux 调默认） | `git revert c2f02f6` |
| `4592f78` | UEFI 启动参数（均衡功耗/性能） | `config/unixnu.toml` | `macos` / `macos-dp` 默认启用 `x1e-cpufreq=4`、`x1e-gpu-slumber=1`，移除 `x1e-ddr-bw-floor=1`，设置 `x1e-gpu-dcvs-swap-opp=3`（550 MHz）、`x1e-gpu-anim-opp=4`（687 MHz）；全部启动项 `k27-deny-exec` 补充 `/usr/libexec/PerfPowerServices` | ✅ / ⏳ **DCVS/调频参数实机验证通过**，GMU Slumber `entries > 0` 待纯空载或合盖息屏修复后复测 | `git revert 4592f78` |
| `e61e2b9` | EC 风扇读数（I2C5 总线自愈） | `tools/stage1-kc/native-display/X1EYogaEC.h`<br>`tools/stage1-kc/native-display/test_yoga_ec.cpp` | 修正 GENI `kCtrlCancel`（bit 0→bit 2）与 `kIrqCmdCancel/Abort/BusProto/ArbLost/Overrun/FIFO` 位定义，新增 `I2C_STOP_ON_BUS`（opcode=7）释放被 `STOP_STRETCH` 锁住的 EC 总线 + 排空 RX FIFO + 瞬态出错自动重试 1 次，根治 `debug.x1e_ec_fan` 卡死在 `-4`（`irq=0x20000002`） | ✅ **实机通过**（2026-12-15）<br>全程稳定返回 `2785 ~ 4211 RPM`（`rc=0`），彻底消除 `-4` 卡死 | `git revert e61e2b9` |
| `3985f14` | 自动亮度与原彩显示（TCS3701 / FastRPC / QMI_SNS） | `tools/stage1-kc/native-display/X1EFastRpcCore.{h,c}`<br>`tools/stage1-kc/native-display/X1EFastRpcStd.h`<br>`tools/stage1-kc/native-display/X1ESensors.h`<br>`tools/stage1-kc/native-display/X1EAmbientLight.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_fastrpc_sensors.cpp`<br>`tools/extract-sensors-fw.sh`<br>`tools/macos/check-als.sh` | 修正 `apps_std_fgets` 4 字节偏移错位并补齐 `rewind/ferror/clearerr/fsync/rmdir/ftrunc`；双 1 MiB 槽位按 `ctx` 路由回包并修正 FastRPC 反向监听器握手顺序（`init2 → 并发 next2 → open+register` 持久句柄）；分离 ALS/Color QRTR 端口、`register_updates=true`、按 `STREAM_TYPE` 保留 `ON_CHANGE` 并纯整数融合 lux+CCT/xy；ADSP 上线自动拉起 FastRPC+QMI_SNS 且无锁异步投递 HID；新增提取与诊断工具 | ⚠️ **传输链路实机通过，配置格式待修**（2026-12-15）<br>FastRPC/SMMU CB=70（`st=5 calls=112 ok=10 err=0`）与 QMI_SNS（`req=192 respOk=192`）已通；因提取的 `sns_reg_config` 是 Windows JSON 缓存非文本指令型，导致 `registry:0/als=0`，待回 Linux 修正 | `git revert 3985f14` |
| `8314728` | 内置摄像头（CAMSS + OV02C10 + CMIOExtension） | `tools/stage1-kc/native-camera/*`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 净室实现 Lenovo Yoga Slim 7x 内置 MIPI CSI-2 摄像头完整驱动栈：内核侧 `X1ECamera` IOService（RPMh VRM PM8010/PMIC 供电、GCC/CAMCC Lucid OLE PLL0 + `TITAN_TOP_GDSC`、TLMM 引脚复用、CCI1 I2C 轮询驱动 OV02C10 1928×1092@30fps 2-lane RAW10、CSIPHY4 + CSID_LITE0 + VFE_LITE0 RDI0 + Apps SMMU 8-SID 上下文页表、4 槽共享环形缓冲、惰性启动不干扰引导）；用户态侧 ARM64 SoftISP（`-O3` 实测单核 **7.79 ms/帧 / 128.3 FPS**，含 OBC、GRBG 去马赛克、Grey-World AWB、AE/AGC、CCM、sRGB Gamma、NV12/BGRA）与 macOS `X1ECamera.systemextension`（universal `arm64+arm64e`）及 `x1e-cam-tool` | ⚠️ **Stage 9/1 实机通过，Stage 2 超时 `-203` 待修**（2026-12-15）<br>5 路 RPMh 供电（`0x1f/0x1f`）、CAMCC PLL0（`0xe0000005`）、`TITAN_TOP_GDSC`（`0xf822f800`）与 CCI1 复位均通过；Stage 2 I2C 读写报 `-203` 超时（拨动隐私开关两侧均复现），待回 Linux 核查 GPIO 235/236 `aon_cci` TLMM `func` 与超时寄存器 | `git revert 8314728` |
| `0b98456` | 合盖标准苹果息屏与开盖亮屏（Clamshell / `x1e-lidd`） | `tools/stage1-kc/native-display/X1EClamshellPolicy.h`<br>`tools/stage1-kc/native-display/X1EPlatformShared.h`<br>`tools/stage1-kc/native-display/X1EBacklight.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_clamshell_policy.cpp`<br>`tools/stage1-kc/native-display/x1e-lidd.c`<br>`tools/stage1-kc/native-display/org.x1e.lidd.plist`<br>`tools/stage1-kc/native-input/SnapI2CHID.cpp`<br>`tools/stage1-kc/native-input/SnapI2CHID/bus.cpp` | 将 `IOPMrootDomain` 合盖上报与实验性 S2Idle（`x1e-sleep`）解耦，新增 `x1e-clamshell` 启动参数与 `debug.x1e_clamshell` sysctl（默认 `1`），在不开启 S2Idle 时由 `powerd` + `WindowServer` 原生驱动标准苹果合盖息屏与外接屏合盖模式，开盖时触发 `kIOPMClamshellOpened\|kIOPMSetValue` + `requestUserActive()` 亮屏；新增 `gX1EDisplayPowerOff` 门控与 `X1EBacklight` 双重检查消除息屏背光竞态；息屏期间 `x1eCpuGovTick` 屏蔽提频并放宽至 100 ms；`SnapI2CHIDBus::deliver` 在 `shared->lidClosed` 时释放按键并屏蔽内置键鼠/触屏防误触唤醒；配套用户态守护进程 `x1e-lidd` 在旧 KC 上立即实现标准苹果合盖息屏/开盖亮屏，检测到原生 `AppleClamshellState` 后自动让权 | ❌ **内核合盖未触发（已定位根因）**（2026-12-15）<br>`AppleClamshellState` 已注册，但完全合盖全程 `debug.x1e_lid_open` 始终为 `1`。根因：主板 GPIO 71 与 GPIO 92 物理短接，UEFI 默认将 GPIO 71 设为 `output-high` 屏蔽了 GPIO 92；待回 Linux 补 GPIO 71 `output-disable + pull-up` 初始化（详见 `VERIFY-DEV.md`） | `git revert 0b98456` |
| `5299c16` | 三系统 EFI 补丁、kext 稳态默认值内置与构建修复 | `config/unixnu.toml`<br>`tools/build-unixnu-efi.sh`<br>`patches/efi/darwinboot-z-top-window.patch`<br>`patches/efi/unixnu-multiboot-and-ui.patch`<br>`tools/stage1-kc/build-kc-x1e.sh`<br>`tools/stage1-kc/native-camera/X1ECameraEngine.h`<br>`tools/stage1-kc/native-display/{X1EGopDisplay,X1ECpuMetal,X1EEthernet}.cpp`<br>`tools/stage1-kc/native-gpu/{X1EAdrenoCp,X1EAdrenoGmu,X1EAdrenoService}.cpp`<br>`tools/stage1-kc/native-bt/X1EBluetooth.cpp`<br>`tools/stage1-kc/native-input/SnapI2CHID{,/keyboard,/publish}.cpp`<br>`tools/stage1-kc/native-usb/X1EUsbXhci.cpp`<br>`tools/stage1-kc/native-wifi/{X1EApple80211,X1EWifiAwdl}.cpp` | 1) 新增三系统 UniXNU 跨卷 chainload + `oc-like` 卡片主题补丁与 DarwinBoot 高址窗口分配补丁；<br>2) 规避 DarwinBoot `CommandLine[1024]`（1023 字节）硬上限：将日常稳态 `x1e-*` 开关内置为原生 kext 默认值（全部保留 boot-arg 覆盖能力），`unixnu.toml` 精简为单条 `macOS 27`（307 字节）+ Omarchy Linux + Windows 11；<br>3) 修复 `X1ECameraEngine.h` 在 XNU Clang 下的 `-Wdeprecated-anon-enum-enum-conversion` 报错、`X1EGopDisplay.cpp` `&BGA` 平面翻页/拷贝兼容，及 `build-kc-x1e.sh` `--display-gamut sRGB` | ✅ **已实机上机验证**（2026-12-15）<br>基于该批改动构建的 KC 已顺利引导进入 macOS 27.3 并完成 `VERIFY-DEV.md` 全部验收基线测试 | `git revert 5299c16` |
| `1587e8a` | GPU 抢占跨环 IOSurface 栅栏同步 | `tools/stage1-kc/native-gpu/X1ESurfaceFence.h`<br>`tools/stage1-kc/native-gpu/X1EAdrenoCp.{h,cpp}`<br>`tools/stage1-kc/native-gpu/X1EAdrenoService.{h,cpp}`<br>`tools/stage1-kc/native-gpu/test_scanout_fences.cpp` | 新增 `CrossRingSurfaceSyncTable`（512 槽堆分配），在 `SubmitManifest/Flex` 中解析 `NativeAdrenoAccessRead` 与 `Write`（含 `basePage` + `offsetPage`），对跨环共享可写导入 IOSurface 等待对端环未退休 RAW/WAR/WAW 依赖 fence（50 ms 有界 + 触发 preempt），无关表面零等待；新增 `debug.x1e_gpu_xring_sync`（默认 `1`）与 `debug.x1e_gpu_xring_stats` | 🧪 **单测与 KC 构建通过，待实机验证**（2026-12-15）<br>`test_scanout_fences`（UBSan 含 20000 次驱逐压测）通过 | `git revert 1587e8a` |
| `821e43b` | 传感器 `sns_reg_config` 指令格式修正与兜底 | `tools/extract-sensors-fw.sh`<br>`tools/stage1-kc/native-display/X1EFastRpcStd.h` | 对照本机 `qcadsp8380.mbn` `sns_registry_parser.c` 反汇编，过滤以 `{` 开头的 Windows 持久化 JSON 缓存并生成标准 `version=/file=/dir=` 文本指令型 `sns_reg_config`；在 `X1EFastRpcStd.h` 增加 `opsOpenFile`/`opsStatPath` 自动兜底 | 🧪 **单测与 KC 构建通过，待实机验证**（2026-12-15）<br>已同步更新 macOS 固件目录 `sns_reg_config` | `git revert 821e43b` |
| `1698ca7` | 摄像头 Yoga Slim 7x 真实供电轨与 CCI1 诊断 | `tools/stage1-kc/native-camera/X1ECameraRegs.h`<br>`tools/stage1-kc/native-camera/X1ECameraEngine.h`<br>`tools/stage1-kc/native-camera/test_camera_engine.cpp`<br>`tools/stage1-kc/native-camera/README.md` | 对照本机 Linux 实时设备树将 OV02C10 供电轨由误用的 `ldom4/ldom7/ldom2` 修正为真实的 `ldom3`(1.8V DOVDD) / `ldob7`(2.8V AVDD) / `ldom1`(1.2V DVDD)，对齐 `CSIPHY4` 映射尺寸 `0x4000`，补充上电 10 ms 稳定延时与 `cciRunQueueLocked` 超时详细寄存器诊断 | 🧪 **单测与 KC 构建通过，待实机验证**（2026-12-15）<br>`test_camera_engine`（UBSan）通过 | `git revert 1698ca7` |
| `824e38f` | 2.4 GHz Wi-Fi 共存下 AWDL `dp_mode=4` 修复 | `tools/stage5-wifi/build-ath12k-objs.py`<br>`tools/stage1-kc/native-wifi/X1EWifiAwdl.cpp` | 将 `dp_mode=4` 按需 HWDP 严格限定于 5 GHz STA（`coex.home_freq_mhz >= 5180`），2.4 GHz STA 自动走 offchan ROC 且 `sync_vdev` 失败立即清零 `hwdp_coex_hold_until_ms` 防 16 ms 循环取消 ROC；`X1EWifiAwdl.cpp` 按频段自动同步 `awdl0` MTU（2.4 GHz 降 1452 B / 5 GHz 恢复 1500 B） | 🧪 **KC 构建通过，待实机验证**（2026-12-15） | `git revert 824e38f` |
| `4653942` | 合盖 GPIO71 修复、电池充电上限控制与 `gov=4` 爬频优化 | `tools/stage1-kc/native-display/X1EBattery.h`<br>`tools/stage1-kc/native-display/X1ECpuFreqPolicy.h`<br>`tools/stage1-kc/native-display/test_cpufreq_policy.cpp`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp` | 1) 合盖初始化解除 TLMM GPIO 71（`0x0F147000`）强拉高（`func=0, pull-up, OE=0`）并设 GPIO 92 输入无上下拉；<br>2) 新增 PMIC GLINK `owner=0x800a, opcode=0x48` 电池充电上限控制（`debug.x1e_batt_limit` sysctl：`0`=解除 / `55..100`=目标 SOC）；<br>3) `gov=4` 新增 710 MHz~1.44 GHz 上升沿低频逃逸（≥45% 跳 2.52 GHz、≥70% 直达 3.42 GHz，稳态轻载零锯齿）、6 ms 活跃轮询、180 ms 多簇 2.19 GHz HID 辅助；<br>4) 拆分 `ddr_bw_floor`（活跃保带宽 / 空载与息屏放行 Slumber），持久化 `x1e-cpufreq=4`、`x1e-gpu-slumber=1`、`swap_opp=3`、`anim_opp=4` 默认值 | 🧪 **单测与 KC 构建通过，待实机验证**（2026-12-15）<br>全部 9 套宿主机 UBSan 单测与 KC 增量构建 0 报错通过 | `git revert 4653942` |
| `37b5fb5` | AirDrop `SameAccount` 无损脚本与运行时 Hook | `tools/macos/x1e-airdrop-fix.sh`<br>`tools/macos/x1e-airdrop-hook.m`<br>`tools/macos/README-airdrop-fix.md` | 针对无 Apple SEP（`FTErrorDomain 6001`）导致的本机 `sharingd` 卡在 `SameAccount`（情况 A），提供零侵入 `/System`（SSV 升级无损）的一键工具：支持 `status` / `diagnose` / `everyone` / `keepalive-on`（7 分钟保活，尊重 `Off`）/ `reset` / `hook-on [observe\|bypass\|custom]`（ObjC 运行时 PAC 安全 swizzle + 20 s 防崩溃熔断 + 自动 shadow 副本回退）/ `hook-off` / `uninstall` | ⚠️ **注入机制实测通过，macOS 27.3 已迁至 Swift `AirDropNW`**（2026-12-15）<br>老 ObjC 4 个 getter 无法拦截 Swift 路径；已更新脚本与 README 注明限制 | `./x1e-airdrop-fix.sh uninstall` |
| `58eaff8` | 蓝牙 H4/VSC 与 BLE 广播兼容 | `tools/stage1-kc/native-bt/X1EBtH4.{h,c}`<br>`tools/stage5-wifi/test_bt_h4_coex.c` | `0xFC79` 默认芯片身份由 `0x49`（`BCM_20702B0`）切换为 `0x85`（`BCM4355`）并补齐 `0xFC5A`/`0x0C5A`/`0x0C5B`/`0xFC01`/`0xFC1C`/`0xFC1E`/`0xFC7E` 与 `0x1002[18]\|=0x0C`；按 `0x2003` 剥离 `0x2001` PAwR bit 40；补 `0x043D/0x043E` SCO PCM→HCI 归一化、`0x200C` 布尔钳位与 BT 5.0 扩展广播随机地址跟踪 | ❌ **实机未通（已定位更深根因）**（2026-12-16）<br>`Chip BCM_4355` 生效，但 `bluetoothd` 在发 `0xFC79` 前因读不到 IORegistry 芯片型号提前置 `enableBTSpecAdvertisingSets=0`，`Server.LE.Advertise` 仍卡 `stack:OFF` | `git revert 58eaff8` |
| `4f9a05c` | 5 GHz AWDL、`coex2g` 与 `wifip2pd` 竞态修复 | `tools/stage1-kc/native-wifi/X1EWifi{,Awdl}.cpp`<br>`tools/stage5-wifi/build-ath12k-objs.py` | 默认回退已实测 2.4/5 GHz 双通的 `x1e-awdl-dp=0`（MTU 1452，仍支持在线切 `1..4`）；将 5 GHz STA 下 `coex2g` 对所有 `dp_mode` 严格限定为仅 2.4 GHz ROC 驻留期置 `1`；`X1EWifi` 状态非 `OFF` 即触发 `x1e_a80211_driver_available()` 消除 `wifip2pd` 开机死锁 | ✅ **实机通过**（2026-12-16）<br>5 GHz CH 153 开机 0 重试拉起 `awdl0`（`services=7`），常态 `coex2g=0`，仅 2.4G ROC 20 ms 窗口短时置 `1` | `git revert 4f9a05c` |
| `d5a86c3` | 摄像头 Stage 2 TLMM eGPIO/AON 路由修复 | `tools/stage1-kc/native-camera/X1ECamera{Regs,Engine}.h`<br>`tools/stage1-kc/native-camera/test_camera_engine.cpp` | 对照主线 `pinctrl-x1e80100.c`/`pinctrl-msm.c` 新增 `tlmmApplyCfg()` RMW，对带 `EGPIO_PRESENT`（bit 11）的 GPIO 100/235/236/237 置位 `EGPIO_ENABLE`（bit 12，`0x807→0x1807`）路由至 Apps CCI1；修正 Stage 9 日志轨名 `l3m/l7b/l1m` | ✅ / ❌ **Stage 9/1/2 实机通过，Stage 3 触发硬卡死**（2026-12-16）<br>成功读到 `OV02C10 chipId=0x560243`（`cciVer=0x10070000`）；执行 `cam_ctrl=3` 刚出 OK 附近整机硬卡死，待回 Linux 拉 `fetch-xnu-log.sh` 查 `setupSmmuLocked()` 与 CAMSS 时钟/GDSC | `git revert d5a86c3` |
| `0365484` | 自动亮度 FastRPC `apps_std_fread` 与 `sns_reg_config` 修复 | `tools/stage1-kc/native-display/X1EFastRpc{Core.c,Std.h}`<br>`tools/stage1-kc/native-display/test_fastrpc_sensors.cpp`<br>`tools/extract-sensors-fw.sh` | 修复 `apps_std_fread` 尾随 `out_lens[1]` 解包与精确读满 `is_eof=0` 语义；内置与提取模板 `sns_reg_config` 升级为 `version=2` + `file=config=`/`file=output=`（VFS 自动拦截磁盘旧 `dir=` 配置）并更新 `soc0/revision=2.1` | ❌ **实机仍停 `calls=42 ok=10`**（2026-12-16）<br>`wr=0 ram=0`、`seen=[registry:0,ambient_light:0]` 未变，待回 Linux 给 `apps_std_fread` 补字节级日志对照 `qcadsp8380.mbn` 反汇编排查 | `git revert 0365484` |
| `6b61047` | GPU 抢占零闪烁默认、跨环只读表面追踪与 Slumber 计时修复 | `tools/stage1-kc/native-gpu/X1EAdreno{Cp,Service}.cpp` | 默认改为零闪烁 `x1e-gpu-preempt=1`；修复 `CrossRingSurfaceSyncTable` 跳过 WindowServer 只读导入表面（`!bo->readOnly \|\| isRead`）并加 `hit=` 统计；Slumber 计时改用 `mach_absolute_time` 微秒根治 `last_sleep_ms=960764350863` | ✅ **默认与计时实机通过**（2026-12-16）<br>默认 `preempt=1` 生效，`last_sleep_ms=12 / total_sleep_ms=20616` 恢复正常 | `git revert 6b61047` |
| `aa75a99` | 合盖 `clamshell=0` 清除属性、`x1e-lidd` 与 AirDrop 脚本小修 | `tools/stage1-kc/native-display/{X1EGopDisplay.cpp,x1e-lidd.c}`<br>`tools/macos/{x1e-airdrop-fix.sh,README-airdrop-fix.md}` | `gX1EClamshellEnable=0` 默认且 `1→0` 时移除 `IOPMrootDomain` `AppleClamshellState` 属性；`x1e-lidd` 优先读 `debug.x1e_clamshell`；修 `x1e-airdrop-fix.sh` 无日志时 `wc -l` stderr 并在 README 注明 macOS 27.3 `AirDropNW` Swift 迁移 | ✅ **新版 `x1e-lidd` 合盖黑屏/亮屏实机通过**（2026-12-16）<br>`1→0` 后 `AppleClamshellState` 仍残留但新版 `x1e-lidd` 按 sysctl 正确接管；合盖整机 S2Idle 睡眠（`x1e-sleep=1`）待后续单独评估 | `git revert aa75a99` |
| `0852def` | iCloud 重登根治（`X1EEAN` NVMe A/B 持久化 + UEFI RTC + `en0` 主网卡） | `tools/stage1-kc/native-aes/{X1EEanStore.h,test_ean_store.cpp,X1EEAN.cpp}`<br>`tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp`<br>`tools/stage1-kc/native-display/X1EEthernet.cpp`<br>`tools/stage1-kc/build-kc-x1e.sh`<br>`tools/stage1-kernel/build_x1e_adt.py`<br>`patches/efi/darwinboot-zz-utc-time.patch`<br>`patches/drivers/ArmDTPlatform-z-uefi-utc-seed.patch` | 1) 利用 iSC 尾部空闲的后 512 KiB（`kLogRingFirstLba+1024..+2047`）构建 CRC-32 + 单调 seq 保护的 2×256 KiB A/B 持久化槽（每次写入带 NVMe Flush），`X1ENVMeBlock` 提前发布 `X1ENVMeRaw` 供 `X1EEAN` 在 `AppleVPKeyStore` 前加载恢复并暴露 `debug.x1e_ean_status`；<br>2) `DarwinBoot` 调 `gRT->GetTime()` 写入 `/chosen/darwinboot-utc-time`，`ArmDTPlatform::configure()` 直接播种精确 UTC 墙钟（消除 `12-02` 跳变）；<br>3) `X1EWifiInterface::isPrimaryInterface()` 覆写使 `en0` 正确报告 `IOPrimaryInterface = Yes` | ⚠️ **`X1EEAN`/RTC/`en0` 生效，但 `adid` 仍无法落盘导致开机再弹无法连接 iCloud**（2026-12-16 第五轮复查修正）<br>`X1EEAN` 跨重启正常加载（`loaded=2 seq=75→91 fails=0`）、`keybagd` 不再清空 keybag（`user uuid is already set`）；但复查第四/五轮完整日志证实每次开机甚至同会话 `killall adid` 均复现 `ADIGetIDMSRouting -45061` → `ADIProvisioningEnd -43004`，`/var/db/fpsd/adi/adi.pb` 始终 `0` 字节、`/Users/Shared/adi` 无 `.pb` 写入，开机期 `cloudd` 仍吃 401（`CKInternalErrorDomain 2011`），待第六轮查清 `adid` 落盘/IOKit `-43004` 根因 | `git revert 0852def` |
| `b321971` | 相册 `Photos.app` XR10 崩溃修复与 `ca-free-wakeup=1` 移植（含本机 `'&RhA'`/`'&l1r'` 补丁） | `tools/stage4-native-metal/prepare-frontend.py`<br>`tools/stage4-native-metal/rebuild-frontend-local-mac.sh` | 1) 在非 `WindowServer` 进程安全 swizzle `CAMetalLayer.setPixelFormat:` 与 `MTKView.setColorPixelFormat[:atIndex:]`（兼 `newTexture`/`newRenderPSO` 兜底），透明将 XR10 线性格式（`552/554`）→ `RGBA16Float(115)`、XR10 sRGB（`553/555`）→ `BGRA8Unorm_sRGB(81)`；<br>2) 实机定位 `RGBA16Float(115)` / `BGR10A2Unorm(94)` 使用 Apple 无损压缩 `'&RhA'`/`'&l1r'`（`p0bpr=16×linear`）导致 `iosurface_p0_bounds_err` / `nextDrawable=nil`，本机已同步在 `prepare-frontend.py` 补全 `bpr/16` 线性化；<br>3) 移植 `ca-free-wakeup=1` 到 `NativeAdrenoMetalV2` 并新增本机 15 秒增量重编安装脚本 | ✅ **`Photos.app` 与 `WindowServer` 重启后全项通过**（2026-12-16）<br>补全 `'&RhA'`/`'&l1r'` 重编安装并重启后：`WindowServer` 输出 `x1e-free-wakeup: enabled at 90 Hz (11.11 ms)`，5 种格式全 `OK`，`Photos.app` 与 `WindowServer` 均零报错零崩溃 | `git revert b321971` |
| `78eafbd` | 蓝牙 BLE Advertising（`bt_pcie_srs=1` + BT 5.0 扩展广播） | `config/unixnu.toml`<br>`tools/stage1-kc/native-bt/X1EBtH4.{h,c}`<br>`tools/stage5-wifi/test_bt_h4_coex.c` | 1) `unixnu.toml` 新增 `bt_pcie_srs=1`（`args` 321/1023 B）试图置位 `enableBTSpecAdvertisingSets=1`；<br>2) 修复 `X1EBtH4` `0x2036` 不再误注 `0x2005`，改为在 `0x2039 Enable=1` 前按缺失 handle 链式注入 `0x2035`；<br>3) `ext_adv_used` 后自动将 Legacy Scan `0x200B/0x200C` 转译为 Extended Scan `0x2041/0x2042` 并保护 `0x2001` bit 12/17 | ❌ **致命回归（必须从 `unixnu.toml` 撤回 `bt_pcie_srs=1`）**（2026-12-16）<br>`bt_pcie_srs=1` 触发 `bluetoothd` 命中 `Found SRS` → `HCI Transport is set to PCIE SRS` → 找不到 `AppleSunriseBluetooth` → 每 20 秒无限重启循环（`reason=1214, ChipBootFailureUnableToFindService`），导致蓝牙完全不可用；需保留 `X1EBtH4` 修复但移除 `bt_pcie_srs=1` 并改走不劫持传输层的方案 | `git revert 78eafbd` |
| `4f2d4c1` | 摄像头 Stage 3 硬卡死与 Stage 1/4 CAMSS 修复（含本机 `userspace` 修复） | `tools/stage1-kc/native-camera/X1ECamera{Regs,Engine}.h`<br>`tools/stage1-kc/native-camera/test_camera_engine.cpp`<br>`tools/stage1-kc/native-camera/userspace/{x1e-cam-tool.mm,com.x1e.camera.extension.plist,build-camera-macos.sh,X1ECameraExtension.entitlements}` | 1) 将错误/自重叠的 8 组 SMR 修正为真机精确 2 组去重 SMR（`{0x0800, 0x0060}` + `{0x18A0, 0x0000}`），根治 EL2 Apps SMMU 同步死锁；<br>2) 修正 `kCsidLite0Id=2`、Stage 1 时钟/GDSC 与步进日志；<br>3) 本机修 `x1e-cam-tool.mm` `IOServiceClose` 后读 `ctl->` 段错误、移除 plist 无权写入的 `/var/log/x1e-camera.log` 并补 `X1ECameraExtension.entitlements` | ✅ **内核抓帧与 SoftISP 实拍 1080p 彩色照片通过 / ⚠️ Photo Booth 待宿主 App 打包注册**（2026-12-16）<br>Stage 9/1/2/3/4 全通无卡死，`SMMU CB[69]` 实采 `frames=61 pkts=66871 ecc=0 crc=0 viol=0 ovf=0`（30.5 fps），`x1e-cam-tool` 实拍 1080p 真实彩色图片；Photo Booth 黑屏原因为独立 LaunchDaemon 被 `registerassistantservice` `ras_VerifyDesignatedRequirement` 拒签，需打包进宿主 `.app` 走 `OSSystemExtensionManager` | `git revert 4f2d4c1` |
| `63bc865` | 自动亮度 FastRPC `sns_reg_config` 10 行上限与路径归一修复 | `tools/stage1-kc/native-display/X1EFastRpc{Std.h,Core.c}`<br>`tools/stage1-kc/native-display/test_fastrpc_sensors.cpp`<br>`tools/extract-sensors-fw.sh` | 反汇编 `qcadsp8380.mbn` 证实 `sns_secure_file_service_init` 硬限制仅扫描前 10 行查找 `output=`；将 `file=output=/config=/input=` 移至第 1..3 行并在 VFS 自动拦截磁盘旧配置；在 `isPersistPath()` 实现 `..`/`//` 规范化；扩大 RAM 文件上限至 256 KiB 并修 `apps_std_fread` 零长度尾随对齐 | ✅ **全链路实机通过（自动调光真实生效）**（2026-12-16）<br>FastRPC 冲破至 `calls=3210 ok=656 wr=533 ram=294 err=0`，`ams AG tcs3408` 上线（`seen=[registry:1,color:1] reports=31131`），`CoreBrightness` → `X1EBacklight (Applied=586)` 自动调光实测管用；建议回 Linux 将 `x1e-als-auto=1` 设为开机默认 | `git revert 63bc865` |
| `f8bad14` | GPU/CPU 性能释放与风扇静音平衡优化 | `tools/stage1-kc/native-gpu/X1EAdreno{Cp,Gmu}.cpp`<br>`tools/stage1-kc/native-gpu/{X1EGpuDcvsPolicy.h,test_gpu_dcvs.cpp}`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 1) `GpuPtArena<8192>` 引入堆分配 O(1) 物理地址哈希表，消除 `BoMap 387 us` O(N) 瓶颈；<br>2) GPU DCVS 改为 4 档平滑阶梯与解除轻中载 `minBwIdx=8`（`ACV=1<<3`）功耗锁；<br>3) CPU `gov=4` 收紧 HID 窗口至 `120 ms`、副簇降为 `1.44 GHz` | ✅ **带宽降档、映射提速与静音降温实机通过（2 项参数偏差已在 `36122d6` 对齐）**（2026-12-16）<br>轻中载 `bw=3..7 (ACV=0)`、频率 `550→1000 MHz` 阶梯平滑、`maps mean` 降至轻载 `58–77 us` / 突发 `162–240 us`，轻载温度 `50.2°C` / 风扇 `3417 RPM` | `git revert f8bad14` |
| `6fecef9` | 同步 macOS 本机第四轮实机修复与验收记录 | `tools/stage4-native-metal/prepare-frontend.py`<br>`tools/stage1-kc/native-camera/userspace/{x1e-cam-tool.mm,build-camera-macos.sh,com.x1e.camera.extension.plist,X1ECameraExtension.entitlements}`<br>`NOTES.md`、`VERIFY-DEV.md` | 同步 macOS 本机已验补丁：Metal 前端 `'&RhA'`/`'&l1r'` 线性化、`x1e-cam-tool` 收尾 SIGSEGV 修复、摄像头扩展 plist/entitlements 修复及第四轮终验记录 | ✅ **已同步入 Linux `dev` 分支**（2026-12-16） | `git revert 6fecef9` |
| `e97d317` | 蓝牙 `bt-transport-override=1` 恢复 UART H4 并启用 BT 5.0 扩展广播 | `config/unixnu.toml`<br>`tools/stage1-kc/native-bt/X1EBtH4.{h,c}`<br>`tools/stage5-wifi/test_bt_h4_coex.c` | 反汇编原版 macOS 27.3 `/usr/sbin/bluetoothd` 证实 `getTransport()` 按空格顺序解析 `kern.bootargs`：在 `bt_pcie_srs=1` 后紧跟 `bt-transport-override=1` 可将传输层覆写回 `1`（UART H4，不再寻 `AppleSunriseBluetooth`），同时 `LEHardwareModel` 保持 Model `5000`（`enableBTSpecAdvertisingSets=1`、`enableExtendedAdvertising=1`、`enableExtendedScanHCI=1`、`maxAdvHandles=8`、`enableAtomicScanEnable=0`）；`X1EBtH4` 新增按句柄缓存 `0x2035` 地址与 RX 校验，防止先发 `0x2035` 报 `0x42` 后漏注 | ⚠️ **前半段生效，精准卡在 Sunrise VSC `0xFDD0` 子操作码回显**（2026-12-16 第五轮实测）<br>`HCI Transport is set to H4` 与 `enableBTSpecAdvertisingSets=1/enableExtendedAdvertising=1/maxAdvHandles=8` 全部成功开启！因芯片被置为 Sunrise `0x1388`，`bluetoothd` 在 `0x0C03` 后发 `0xFDD0 [01 17]`；反汇编 `srs_vsc.c` 证实 `_SRS_SubOpcodeChecker` 要求 CC payload 前 2 字节回显 `[01 17]`，当前 `payload=0` 致 16s 超时（`STATUS 621 / reason=108`）循环，待第六轮在 `X1EBtH4.c` 补 `0xFDD0` 回显与 `[01 17]` 5 字节应答 | `git revert e97d317` |
| `36122d6` | 自动亮度开机默认开启与 GPU DCVS 参数对齐 | `tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp` | 1) 将 `x1e-als-auto` 启动默认局部变量由 `0` 改为 `1`（保留 `x1e-als-auto=0` 关闭开关），并在运行时 `0→1` 切换时自动补拉 FastRPC；<br>2) `X1EAdrenoGmu.cpp` 的 `targetPct`/`swapFloorOpp`/`animOppArg` 直接从全局默认值 `gX1EGpuDcvsTarget(35)` / `gX1EGpuDcvsSwapOpp(3)` / `gX1EGpuAnimOpp(5)` 读取，消除启动覆写偏差 | ✅ **全项实机通过！**（2026-12-16 第五轮实测）<br>开机零手动 `sysctl` 自动亮度直接上线（`x1e_als_auto=1`, `calls=3210 ok=656 wr=533 ram=294 err=0`, `tcs3408` `reports=4785`, `X1EBacklight Applied=113 Errors=0`）；GPU DCVS 开机默认精准对齐 `target=35 / anim_opp=5 / swap_opp=3 / preempt=1 / slumber=1` | `git revert 36122d6` |
| `1ee6338` | 摄像头系统扩展宿主应用 `X1ECameraHost.app` | `tools/stage1-kc/native-camera/userspace/{X1ECameraHost.mm,HostInfo.plist,X1ECameraHost.entitlements,X1ECameraExtension.entitlements,build-camera-macos.sh,install-camera-macos.sh}` | 新增最小宿主 App `X1ECameraHost.app`（Bundle ID `com.x1e.camera`，内嵌 `Contents/Library/SystemExtensions/com.x1e.camera.extension.systemextension`）经 `OSSystemExtensionManager` 正式激活扩展，替代被 `ras_VerifyDesignatedRequirement` 拒签的独立 LaunchDaemon；支持 `--activate`/`--deactivate`/`--status` 与自动替换升级 | ⚠️ **本机 universal 编译安装通过，仅差 `lp-sip0` bit 0 解锁 `sysextd`**（2026-12-16 第五轮实测）<br>`build-camera-macos.sh` 0 报错编出 `arm64+arm64e` 宿主与扩展并成功安装；激活报 `OSSystemExtensionErrorDomain code=8 (-67050)`，反汇编 `systemextensionsctl` 与 `sysextd` 全部 5 处 `_csr_check` 仅查 `0x1`（`CSR_ALLOW_UNTRUSTED_KEXTS`），当前 `lp-sip0=2050 (0x802)` 缺 bit 0，回 Linux 改为 `lp-sip0=2051 (0x803)` 即走 `requirement string is "always"` 放行 | `git revert 1ee6338` |
| `98999fd` | 放行 `/usr/libexec/dasd` 修复相册 iCloud 同步与 S2Idle 睡眠轮询暂停 | `config/unixnu.toml`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 1) 从 `k27-deny-exec` 移除 `/usr/libexec/dasd`（`args` 长度 `327 / 1023` 字节），解除 `cloudphotod` 提交同步任务报 `BGSystemTaskSchedulerErrorDomain Code=3` 无限退避；<br>2) 审计 `0038-x1e-s2idle-system-sleep.patch` 与各驱动睡眠钩子，在 `x1eBattTimerCb()` 睡眠期暂停 GLINK/电池轮询并于 `kIOMessageSystemWillPowerOn` 恢复，避免 ADSP IPCC 误唤醒（仍保持默认 `x1e-sleep=0` 供限时安全实测） | ✅ **`dasd` 调度实机通过（零开销、彻底消除 BGST Code=3）**（2026-12-16 第五轮实测）<br>`/usr/libexec/dasd` 稳定运行（`0.0% CPU / 21.7 MB RAM`），成功接管并运行 `com.apple.cloudphotod.sync.discretionary`（`CP Score: 0.993320`），彻底消除 `4097 / BGST Code=3`；实拉照片待 iCloud 鉴权恢复后复验；S2Idle 10s 实测延后 | `git revert 98999fd` |
| `f5eff89` | 蓝牙 Sunrise `0xFDD0` 子操作码回显与 `0xFC1A` 补齐（打通 BT 5.0 扩展广播） | `tools/stage1-kc/native-bt/X1EBtH4.c`<br>`tools/stage5-wifi/test_bt_h4_coex.c` | 反汇编原版 macOS 27.3 `/usr/sbin/bluetoothd` 完整 Sunrise VSC 虚表（365 槽 / 110 项）与 30 步 `OI_HCIAPI_Init`：`bt_pcie_srs=1 bt-transport-override=1` 下 H4 初始化仅会触发 `0xFC1A`（`_SRS_WriteBDAddr`）与 `0xFDD0 [01 17]`（`_SRS_ReadVerboseConfigVersionInfo`）。在 `X1EBtH4.c` 新增 `0xFC1A`（`status=0x00`）、`0xFDD0 [01 17]`（`status=0x00 + {0x01, 0x17, 0x23, 0x79, 0x01}`）、`0xFDD0 [07 04]`（HFP WBS）以及所有未单独匹配 `0xFDD0`（`plen>=2`）的 2 字节 `{frame[4], frame[5]}` 回显，满足 `_SRS_SubOpcodeChecker` 并保留 `debug.x1e_bt_vsc_rule` 运行时覆盖优先级 | 🧪 **311 项 ASan/UBSan 单测（clang+gcc）与 Claude Opus 5.5 审核通过，已入 KC，待实机验证**（2026-12-16） | `git revert f5eff89` |
| `c5b63b9` | 摄像头 `lp-sip0=2051` 解锁 `sysextd`、`application-groups` 权限补齐与宿主退出码修复 | `config/unixnu.toml`<br>`tools/stage1-kc/build-kc-x1e.sh`<br>`tools/stage1-kc/native-camera/userspace/{X1ECameraExtension.entitlements,X1ECameraHost.entitlements,X1ECameraHost.mm}` | 1) 将 `lp-sip0=2050 (0x802)` 升至 `lp-sip0=2051 (0x803)`（补 bit 0 `CSR_ALLOW_UNTRUSTED_KEXTS`，保持 bit 4 `CSR_ALLOW_APPLE_INTERNAL` 屏蔽，`args` 长度 `327/1023`）；<br>2) 反汇编 macOS 27.3 `com.apple.cmio.registerassistantservice` 提前抓出隐藏拦截点：`launchdPlistEntriesFromExtensionBundle:verifyMatchingAppGroup:YES` 强制校验 `com.apple.security.application-groups` 包含 `CMIOExtensionMachServiceName` 前缀（否则报 `OSSystemExtensionErrorValidationFailed code=9`），已向宿主与扩展补齐 `com.apple.security.application-groups = ["com.x1e.camera"]`；<br>3) 修复 `X1ECameraHost.mm` 用 `[NSApp terminate:nil]` 总是 `exit(0)` 吞掉失败码的问题 | 🧪 **语法校验、TOML/ADT 与 Claude Opus 5.5 审核通过，待 macOS 重编 `X1ECameraHost.app` 并实机激活验证**（2026-12-16） | `git revert c5b63b9` |
| `430d0cb` | iCloud `adid -43004` 三层根因修复：`FairPlayIOKit` + `X1ESoftwareAES` ECB/CTR + `fairplayd` | `tools/stage1-kc/kc-keep-x1e.txt`<br>`tools/stage1-kc/native-aes/{IOAESAcceleratorABI.h,X1ESoftwareAES.cpp}`<br>（以及 macOS 盘 `/private/var/db/com.apple.xpc.launchd/disabled.plist` 启用 `com.apple.fairplayd`） | 反汇编 `adid`、`FairPlayIOKit`、`AppleS8000AESAccelerator` 与 `AppleVirtualPlatformXART` 实锤三层叠压阻塞（同时证实 `X1EEAN` 100% 正常）：<br>1) `kc-keep-x1e.txt` 加入 `com.apple.driver.FairPlayIOKit`（0 非内核依赖，418/418 符号零冲突解析，0 分支重定向）；<br>2) `X1ESoftwareAES` 补齐 `FairPlayIOKit` 必调的 AES-ECB（`op=2/3`，7 处调用点）与 AES-CTR（`op=4/5`，含非 16B 尾块）、允许 `iv=NULL` 与硬件 selector `bits=0`、`getSupportedOptions()` 返回 `0x1d`（保留 bit 1 清零，原始 `rawSel` 派生保持既有 NVMe EAN 100% 兼容）并新增 `debug.x1e_aes_status` 计数 sysctl；<br>3) 在 macOS Data 卷 `disabled.plist` 将 `com.apple.fairplayd` 置为 `<false/>` 以在开机时注册 `HostSpecialPort 17`（`com.apple.unfreed`） | ✅ **第六/七轮实机通过**（2026-12-16）<br>`adi.pb`（670 B）持久化落盘、`X1ESoftwareAES` `hw=4445 errs=0`、iCloud/照片跨重启稳定 | `git revert 430d0cb` |
| `59fb773` | 第七轮实测基线（蓝牙 `0x85`、GPU Slumber 3s/DCVS、合盖防误触、S2Idle 三路静音、Sidecar UBWC `&BGA`） | `tools/stage1-kc/native-{bt,display,gpu,input,nvme,wifi}/*`<br>`tools/stage4-native-metal/prepare-frontend.py` | 蓝牙 `[01 17] -> 0x85 (BCM_4355)`；亮屏 Slumber 阈值 `3000 ms` + `anim_opp=7` / `swap_opp=5`；物理合盖与 `gX1EClamshellEnable` 解耦实现默认合盖防误触；S2Idle 三路中断静音（TLMM HID / BT UART14 / Wi-Fi iMSI）+ NVMe 睡前 FLUSH；Metal 前端 `&BGA` Sidecar UBWC 4.0 | ⚠️ **第七轮实机大部通过，遗留蓝牙 `[04 01]`、Slumber `fail=97` 与 `safeRel=0`（均已在第八轮修复）**（2026-12-16） | `git revert 59fb773` |
| `a05a538` | 合并上游 `b7eb8dd`（方案 A 摄像头 + 完整电池/AppleSMC + `0040`–`0042` + DarwinBoot `085c848`） | `config/unixnu.toml`<br>`patches/xnu-x1e/0040..0042`<br>`patches/efi/darwinboot-window-30gib.patch`<br>`tools/stage1-kc/{build-kc-x1e.sh,native-camera/*,native-display/X1EBattery.h,X1EAppleSmc.h,X1EGopDisplay.cpp}`<br>`tools/stage5-camera/*`、`tools/macos/x1e-*` | 按方案 A 切换为上游独立 `X1ECamera` kext + `'usb '` CMIO 扩展并清理旧自研 `X1ECameraAbi.h` 彻底消除 macOS APFS 大小写碰撞；采用上游完整电池/AppleSMC 替身并保留我们的 `shared->systemSleeping` 睡眠期停轮询守卫；移除重复的 `darwinboot-z-top-window.patch`；`unixnu.toml` 追加 `x1e-camera=3`（340/1023 B） | ✅ / ⚠️ **第八轮实机大部通过**（2026-12-17）<br>方案 A 摄像头 + `'usb '` CMIO 实拍拉流完全毕业（零 `CASecureIndicatorLayer` 崩溃）；`com.x1e.smc-enable` 开机自启生效，电池最大容量受限于 `IODTNVRAM` 不可写（`0xe00002ca`）；上游 `X1ECdspNpu` 源码已合并但仅在 `26C60` profile 下编入 KC | `git revert -m 1 a05a538` |
| `9de101a`<br>`126e16d` | 启用 XNU 内核 `nullfs` 补丁（`0043`）与方案 A 摄像头自动构建 | `patches/xnu-x1e/0043-x1e-enable-nullfs.patch`<br>`patches/xnu-x1e/series`<br>`tools/stage1-kernel/build-xnu-x1e.sh`<br>`tools/stage1-kc/build-kc-x1e.sh`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 在 `config/MASTER.arm64.bcm2837` 启用 `nullfs` 并补充 `-DNULLFS` 增量 `doconf` 检测；`build-kc-x1e.sh` 支持自动发现 `build/camera-linux`（SHA-256 精确匹配 Linux v7.3 寄存器表）；将 `x1e-batt-limit` boot-arg 对接至上游 `x1eBattSetDesiredLimitLocked` | ✅ **第八轮实机通过**（2026-12-17）<br>`lsvfs` 实测确认 `nullfs` 已编入并注册 | `git revert 126e16d 9de101a` |
| `02b79d1` | 蓝牙彻底毕业：补齐 `0xFDD0` 白名单与 `[04 01] <-> 0x2042` 双向扫描翻译 | `tools/stage1-kc/native-bt/X1EBtH4.{h,c}`<br>`tools/stage5-wifi/test_bt_h4_coex.c` | 保留 `default=01`，为 `[06 17]/[06 01]/[01 07]/[01 0c]/[04 13]/[04 16]` 返回 `status=0x00` + 2B 回显；将 `[04 01]`（`_SRS_LESetScanEnable`）原地翻译为标准 BT 5.0 HCI `0x2042` 下发给 WCN7851（含 BT 5.0 §7.8.65 `dur=0/per=0` 时 `filter_dup 2→1` 合规降级防 `0x12` 报错），RX 侧将 `0x2042` CC 改写回 `0xFDD0 [04 01]` 并联动 2.4G Coex 状态机 | ✅ **第八轮实机通过（协议与稳态全绿）**（2026-12-17）<br>零手动 `sysctl`，`BCM_4355` 稳态零重启，`0xfdd0 [04 01] -> 0x2042` 双向翻译与白名单零报错 | `git revert 02b79d1` |
| `c8a446a` | GPU Slumber 稳定性根治与 `X1ESwapWait` 细化诊断 | `tools/stage1-kc/native-gpu/X1EAdreno{Gmu,Cp}.{h,cpp}`<br>`tools/stage1-kc/native-gpu/X1EAdrenoService.cpp`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 1) 修正 `x1eGmuPowerDownToSlumber()` 顺序：先发 `PREPARE_SLUMBER (33)` 再释放 `OOB_GPU_SET`，并在置位 `kGmuCm3SysReset=1` 前等待 CM3 WFI / RSCC 空闲 / `GX_GDSCR` 掉电；<br>2) 拆分 `kEntered`/`kBusySkip`/`kFailed` 防止 GPU 瞬时繁忙误触发 `slumberFails` 熔断；<br>3) `wakeFromSlumberLocked()` 增加失败自动 1 次冷重载重试，回滚路径不污染 `wakes` 计数，并在 `debug.x1e_gpu_slumber_stats` 暴露 `fail(pd,pu,ring,err)` + `skip`；<br>4) 核清 `X1ESwapWait safeRel=0` 为基类已提前放行旧帧所致，补充 `latchHeld(eq,q)` 细分计数 | ✅ **第八轮实机通过（`fail` 归零）**（2026-12-17）<br>`entries=1 wakes=1 warm=1 fail=0(pd=0,pu=0,ring=0,err=0) skip=0 last_wake_us=4294`，彻底消除第七轮 `fail=97` | `git revert c8a446a` |
| `5ccb76b` | 相册 `Photos.app` 播放 Live Photo 后变白根治（解除 Metal 255 字符函数名截断） | `tools/stage4-native-metal/prepare-frontend.py` | 定位实锤：HDR Live Photo 播完 SDR `.mov` 切回 HDR 静态图时，CoreImage 拼接的 `headroomToneMap + hdr_volume_clip` Metal 内核名长 368–405 字符，被 `nm_air_metallib_list_functions` 的 `NmAirFunctionDesc::name[256]` 截断为 255 字符导致 `[lib newFunctionWithName:]` 返回 `nil`，CoreImage 静默跳过写入目标 `IOSurface` 致图层透明透出浅色模式纯白背景。在 `_newLibraryFromMetallibNSData:error:` 中直接调用 `nm::air::parse_mtlb` 保留完整 `std::string` 函数名（兼容回退 `#else` 保留 C ABI） | ✅ **本机重编安装与实机验收通过**（2026-12-17）<br>368 字符 `MTLFunction` 查找与 494 字符 CoreImage `CIToneMapHeadroom` `IOSurface` 渲染与 CPU 逐像素一致（`172.2, 174.9, 195.3`，`untouched=0`），「照片」App 播放 Live Photo 后显示完全正常 | `git revert 5ccb76b` |
| `6a75abb` | 电池健康 NVRAM `system` 分区补齐（根治最大容量 `—` / 建议维修） | `tools/stage1-kernel/build_x1e_adt.py`<br>`tools/stage1-kernel/verify_stage1.py` | 对照 XNU `IONVRAMCHRPHandler.cpp` 在 `empty_nvram_proxy()` 中追加 2048 B CHRP v1 `system` 分区（`common@0x30` 2048 B + `system@0x840` 2048 B + `free@0x1050` 4016 B，重算 CHRP 校验和与 Adler-32），使开机自动注册 `options-system` 并允许 `powerd` 写入 `40A0DDD2-...:battery-health`；在 `verify_stage1.py` 补全 CHRP 分区遍历与校验和断言 | 🧪 **ADT 重生成与 `verify_stage1.py` 通过，待第九轮实机验证**（2026-12-18） | `git revert 6a75abb` |
| `b785c48` | 吸收上游 Issue #15（GPU 抢占恢复 + 10-bit 模式 + clang 回退）与 PR #17（`SnapI2CHID` 锁序无环化） | `tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-input/{SnapI2CHID.cpp,SnapI2CHID/{bus,ptp,publish}.cpp,test_hid_lock_order.cpp}`<br>`tools/stage5-wifi/build-ath12k-objs.py` | 1) `X1EAdrenoCp.cpp`：`TimeoutDead` 在 `loadedRing != 0 \|\| (cntl & 1)` 时触发 `recoverHungGpuLocked("preempt-switch-timeout")` 复位回 Ring 0；所有超时恢复仅在 `SMMU CB0_FSR != 0` 或恢复失败时递增 `gCp.faults`，避免 `NativeMetal` 误报 `StaleGeneration` 锁死 `WindowServer`；<br>2) `X1EGopDisplay.cpp`：`set_digital_out_mode()` 在 `fDpu10BitEnabled` 时放行 `kColorID + 1u`；<br>3) `SnapI2CHID` 落地无环锁序 `WL_i -> L_hid -> gGeniBusLock`（`deliver()` 仅缓冲、`flushPendingReports()` 在叶锁外派发并保留合盖防误触、`request()` 直接持叶锁不进 `fGate->runAction()`），保留 TLMM IRQ 睡眠静音；<br>4) `build-ath12k-objs.py` 默认 `CLANG` 自动回退 `clang` | 🧪 **全套宿主单测（含新增 `test_hid_lock_order` ASan/UBSan + TSan）与 KC 重编零问题槽通过，待第九轮实机验证**（2026-12-18） | `git revert b785c48` |
| `142d970` | 放开 `legacy` Profile 编入 `X1ECdspNpu`（Hexagon CDSP 45 TOPS NPU） | `tools/stage1-kc/build-kc-x1e.sh`<br>（另已编出 `build/cdsp-npu/libx1e_npu_skel.so`） | 核实 `legacy` 内核已含 `0040`（`debug.x1e_ane_chipid`）且 `kc27.bin` 具备全部 `IOSurface`/`IOSurfaceSharedEvent` 符号，`build-kc-x1e.sh` 改为 `X1E_ENABLE_CDSP:-1` 默认编入 `X1ECdspNpu`（含 `X1ECdspNpu`/`H11ANEIn`/`ANEDriver`，开机零 MMIO 副作用、`fwMode` 默认 `1` 匹配 LENOVO 83ED 固件）；用本机 `clang` 23.1.5 Hexagon 后端编出 `libx1e_npu_skel.so`（130 KiB DSP6 ELF） | 🧪 **`test_cdsp_host` ASan/UBSan、KC 重编 0 问题槽与 Hexagon ELF 构建通过，待第九轮实机拉起验证**（2026-12-18） | `git revert 142d970` |

---

## 二、风扇狂转根因与本次设计说明（2026-12-15）

### 实测根因（旧内核 `2026-12-14 03:06`，整机 CPU 空闲 ~90.5%）
- 实测现象：无高负载进程，但 `debug.x1e_ec_fan = 4211–4227 RPM`，`debug.x1e_tsens = 54.3–57.0°C`。
- 四个叠加诱因：
  1. **CPU `gov=3` 与频率无关的阶梯阈值**：未乘当前频率，低频下 40% 轻载即触发直冲 3.42 GHz，且 `inputBoost`/`animBoost` 会将双集群锁在 2.98 GHz + 第三集群 1.67 GHz 长达 550 ms，导致轻载剧烈锯齿跳频；
  2. **静止光标误刷新**：`set_parameter` / `updateCursor` 在光标未移动时仍调用 `x1eNoteUserInteraction()`，持续续期 `inputActive`；
  3. **GPU 轻载锁死 1250 MHz**：`inputActive` 直接砸满 `effMaxOpp`（1250 MHz），`swapActive` 无条件清零 `downCount`，Electron/浏览器 Ring 1 轻度提交误触发 `realComputeBurst`；
  4. **GMU Slumber 长期关闭/被阻断**：默认 `x1e-gpu-slumber=0` 且 `x1e-ddr-bw-floor=1` 在高频下持续投 `minBwIdx=8`（≥ `kDdrBwFloorBlockIdx=6`），阻断 GX 电源域休眠。

### 重编部署与实机验收流程

本次改动仅涉及原生 kext（`X1EGopDisplay`、`X1EAdreno*`）与 `config/unixnu.toml`，未改动 XNU 内核本体，可在 Linux 构建环境使用增量模式编译：

```bash
# 在 Linux 构建环境拉取最新 dev 分支
git fetch origin
git checkout dev
git pull --ff-only origin dev

# 增量重编 Kernel Collection 并部署到 ESP（注意：deploy-esp.sh 仅写 EFI/UniXNU，不改 BootOrder）
KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
bash tools/deploy-esp.sh
```

重启进入新 KC 后，用以下命令验收温度、风扇、CPU/GPU 频点与 Slumber 状态：

```bash
sysctl debug.x1e_cpufreq_gov debug.x1e_cpufreq_clusters debug.x1e_gpu_slumber_stats debug.x1e_tsens debug.x1e_ec_fan
```

### 在线微调（免重启 A/B 对比）

- 对比新旧 CPU 调频策略：`sudo sysctl -w debug.x1e_cpufreq_gov=4`（schedutil）vs `debug.x1e_cpufreq_gov=3`（原阶梯策略）
- 若 90 Hz 拖窗/动效希望更高冗余：`sudo sysctl -w debug.x1e_gpu_anim_opp=6 debug.x1e_gpu_dcvs_swap_opp=4`
- 若追求极致静音待机：`sudo sysctl -w debug.x1e_input_boost=0`

---

## 二点五、内置摄像头（OV02C10 + CAMSS）上机分步验收流程（未实机验证）

> [!WARNING]
> **本特性尚未在实机新 KC 上验证**：目前仅完成了宿主机 UBSan 单测、模拟 IOKit 严格编译检查、Oryon 用户态 SoftISP 基准实测（7.79 ms/帧，128.3 FPS）与 macOS universal 扩展构建。详细架构与文件说明见 `tools/stage1-kc/native-camera/README.md`。

联想 Yoga Slim 7x（83ED）内置摄像头并非 USB UVC，而是挂载在 Qualcomm CAMSS 上的 MIPI CSI-2 传感器（**OmniVision OV02C10**，`cci1_i2c1` 地址 `0x36`，`CSIPHY4` 2-lane 400 MHz，复位 `TLMM GPIO 237`，`MCLK4` 在 `GPIO 100`，电源由 PM8010 `ldom4/ldom7/ldom2` 与 PMIC `ldoc2/ldoc1` 通过 RPMh VRM 控制）。内核侧已设计为**惰性启动**（引导阶段不触碰任何 CAMCC/CAMSS MMIO，可通过 `x1e-cam=0` 完全禁用）。

1. **在 Linux 构建环境增量重编 KC 并部署 ESP**（不改内核本体、不改 BootOrder）：
   ```bash
   KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
   sudo bash tools/deploy-esp.sh
   ```
2. **重启进入新 KC 后，先确认机身右侧摄像头物理隐私开关处于开启位置，再逐级用 `sysctl` 验证硬件链路**：
   ```bash
   # 只读探查（cmd-db 供电轨地址、GCC/TLMM 状态，零写操作）
   sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status
   # Stage 1: RPMh 供电 + GCC/CAMCC PLL0 + TITAN_TOP_GDSC + TLMM
   sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status
   # Stage 2: CCI1 复位初始化 + OV02C10 读 Chip ID（期望 0x560243）
   sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status
   # Stage 3: Apps SMMU + CSIPHY4 + CSID_LITE0 + VFE_LITE0 RDI0
   sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status
   # Stage 4/5: 启动实时取流（4=实拍，5=传感器硬件彩条），观察 frames/pkts 递增
   sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 1 && sysctl debug.x1e_cam_status
   # 停止并安全断电（保留共享 mxc/mmcx/MM1，仅关闭专用摄像头 LDO）
   sudo sysctl -w debug.x1e_cam_ctrl=0
   ```
3. **在 macOS 下安装 CoreMediaIO Camera Extension 并用 Photo Booth / FaceTime / CLI 验收**：
   ```bash
   bash tools/stage1-kc/native-camera/userspace/build-camera-macos.sh
   sudo bash tools/stage1-kc/native-camera/userspace/install-camera-macos.sh
   x1e-cam-tool --list --probe
   x1e-cam-tool --capture /tmp/cam-live.ppm --frames 15
   ```

---

## 二点六、自动亮度与原彩显示（AMS TCS3701 / ADSP FastRPC / QMI_SNS）诊断与修复

### 实机端到端诊断（2026-12-15，macOS 27.3 `26C60`，旧内核 `2026-12-14 03:06`）

1. **macOS 上半段链路（已实测正常）**：
   - `X1EAmbientLightDevice`（VID `0x05AC` / PID `0x8262` / UsagePage `0x20` / Usage `0x41` / `Built-In=Yes` / `ColorSupport=Yes`）与 `X1EAmbientLightService`（挂载 `AppleHIDALS.plugin`）均已活跃；
   - `CoreBrightness`（`BrightnessSystemClient`）实测返回 `BLControlAlsSupported=1`、`CBAutoBrightnessAvailable=1`、`CBAutoBrightnessEnabled=1`、`DisplayBrightnessAuto=1`、`ColorAdaptationEnabled=1`、`AggregatedLux=200`（停在初始占位值）；
   - `X1EBacklight` 正常接收 CoreAnimation 亮度请求（`RequestsSwap=107, Applied=64, Errors=0`），说明只要传感器真实照度/色温送达 HID，自动亮度与 True Tone（DPU PCC）即可直接工作。
2. **ADSP 下半段硬件链路（已实测阻断点）**：
   - 分析本机 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/qcadsp8380.mbn` 确认：`sensor_pd` 中唯一的物理光学传感器驱动为 **`sns_tcs3408`**（对应 **AMS TCS3701**），注册 `ambient_light`（`amsTCS3701ALS___`）与 `color`（`amsTCS3701RGBX__`）两个 `ON_CHANGE` SUID，并在探测阶段依赖 `sns_registry` 读取 6 个注册表组（`tcs3408_platform.{config,coefficient,als.fac_cal,rgb.fac_cal}` 与 `tcs3408.{als,rgb}.config`）；
   - 实测本机 `debug.x1e_adsp_pas=12`、`sns190=1`，但存在 **5 个根因**导致 `debug.x1e_sns_status` 中 `registry:0 / ambient_light:0 / color:0`、`debug.x1e_als_status` 停在 `src=idle reports=0`：
     1. **FastRPC 反向监听器握手顺序颠倒且过早关闭句柄**：旧版 `X1EFastRpcStd.h` 先调用 `adsp_default_listener_register()` 并立即 `remotectl_close(regHandle)`，之后才调用 `adsp_listener_init2()`；而 Qualcomm `fastrpc_apps_user.c` / `sns_registry_sensor.c` 要求先 `INIT_ATTACH(SENSORS_PD)` → `adsp_listener_init2()` → 并发挂起 `adsp_listener_next2()` → 再打开并**持久保持** `adsp_default_listener` 句柄，才能安全触发 `SSCRPCD UP Signal` 而不死锁；
     2. **`apps_std_fgets` 线协议偏移错位 4 字节**：`X1EFastRpcCore.c` 在 `apps_std_fgets`（method 20）输出前多写了 4 字节 0（`data_off=20` 而非 `16`），导致 `sns_registry` 读取的每一行 `sns_reg_config` / `json.lst` 头部被插入 4 个 NUL 字节而解析失败，且缺少 `rewind`/`ferror`/`clearerr`/`fsync`/`rmdir`/`ftrunc`；
     3. **QMI_SNS 订阅、端口复用与数据融合缺陷**：`X1ESensors.h` 原先未对 SUID 查询置 `register_updates=true`，在单端口对同一 SUID 同时发 `ON_CHANGE_CFG(514)` 与 `STREAM_CFG(513)`，且将 ALS `[lux, raw_adc]` 与 Color 事件混用同一端口/解析逻辑，导致 `raw_adc` 可能被误判为色温或清零 xy；
     4. **开机未自动拉起 FastRPC + QMI_SNS，且回调在持锁态调用 HID**：`org.x1e.audio` 拉起全量 ADSP 后未自动启动 `x1e_frpc::startListener()` 与 `x1e_sns::runProbe()`；同时 `x1eSnsAlsSampleCb` 在持 `gX1EBattLock` 时直接调用 `deliverSample()`；
     5. **本机缺少传感器注册表 JSON 文件**：`/private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/` 尚不存在（需从 Windows 11 分区提取 `sns_reg_config` 与 `*.json` 并生成 `json.lst`）。

### 已完成的代码修复与验证

- **`tools/stage1-kc/native-display/X1EFastRpcCore.{h,c}`**：修正 `apps_std_fgets` `data_off=16u`；补齐 `rewind`/`ferror`/`clearerr`/`fsync`/`rmdir`/`ftrunc`（通过 `X1EAppsStdOps.trunc_file`）。
- **`tools/stage1-kc/native-display/X1EFastRpcStd.h`**：将 2 MiB DMA 拆分为双 1 MiB 独立槽位（Slot 0 `adsp_listener_next2` 反向循环线程 + Slot 1 控制调用）并按 `ctx` 路由回包；按 Qualcomm 顺序执行 `INIT_ATTACH → init2 → 并发 next2 → remotectl_open + register` 并持久保持 `defListenerHandle`（支持 `adsp_default_listener1` 回退）；同时兼容 `sensors/<rel>` 与 `sensors/config/<rel>` 两种目录结构；`formatStatus()` 新增 `reg=%d`。
- **`tools/stage1-kc/native-display/X1ESensors.h`**：拆分 ALS（端口 19）与 Color（端口 20）独立 QRTR 端口；SUID 请求置 `register_updates=true`；按 `SNS_STD_SENSOR_ATTRID_STREAM_TYPE`（attr 2）决定是否发 `STREAM_CFG(513)`，默认保留 `ON_CHANGE_CFG(514)`；按事件 `suid` 分别解析并融合 `lux` 与 `CCT/xy`（纯整数无浮点 CIE XYZ→xy→McCamy CCT，兼容 `-mgeneral-regs-only`）。
- **`tools/stage1-kc/native-display/X1EAmbientLight.h` & `X1EGopDisplay.cpp`**：`X1EAmbientLightDevice` 增加独立 `fSendLock` 串行化 `fReport` 发送；`X1EGopDisplay.cpp` 增加异步无锁投递（`gX1EAlsDeliverCall`）并在 ADSP PAS `reinit` 后自动拉起 FastRPC + QMI_SNS 探测（默认开启，可通过 `x1e-als-auto=0` / `debug.x1e_als_auto=0` 关闭），并在 `x1eAdspPauseGlinkCb` 中先停止旧监听器。
- **验证结果（已实测）**：
  - 主机 UBSan 单元测试 `test_fastrpc_sensors.cpp`（覆盖 `apps_std_fgets` 线对齐、`ftrunc`/`rewind`、SUID/attr/ON_CHANGE 解析、ALS+Color 融合与 McCamy CCT）全部通过；`test_cpufreq_policy` 与 `test_clamshell_policy` 保持全部通过；
  - 模拟 XNU 头文件严格编译审查（`-Wall -Wextra -Werror -mgeneral-regs-only -fno-exceptions -fno-rtti`）对 `X1EFastRpcStd.h`、`X1ESensors.h`、`X1EAmbientLight.h`、`X1EFastRpcCore.c`、`QcomQrtr.c` 均 0 warning / 0 error。

### 部署与实机验收步骤

1. **在 Linux 环境从 Windows 分区提取传感器配置（不提交到 git）**：
   ```bash
   sudo mkdir -p /mnt/win
   sudo mount -o ro /dev/nvme0n1p3 /mnt/win
   tools/extract-sensors-fw.sh --win /mnt/win --out build/sensors-fw
   ```
   确认脚本输出显示 `sns_reg_config` 与 6 个 `tcs3408*` 注册表组全部 `[OK]`。
2. **在 Linux 环境增量重编 KC 并部署 ESP**：
   ```bash
   KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
   sudo bash tools/deploy-esp.sh
   ```
3. **重启进入 macOS，安装传感器配置并运行端到端诊断**：
   ```bash
   # 将步骤 1 生成的 build/sensors-fw/* 拷贝到 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/
   sudo mkdir -p /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
   sudo cp /tmp/x1e-sensors-fw/* /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/
   sudo chown -R root:wheel /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
   sudo chmod 755 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors
   sudo chmod 644 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/*

   # 重启或重新触发 ADSP 后运行一键诊断（无需 sudo）
   tools/macos/check-als.sh
   # 遮挡/手电筒照射屏幕顶部摄像头旁光线传感器，观察实时照度、CoreBrightness AggregatedLux 与背光变化
   tools/macos/check-als.sh --watch 15
   ```
   - 预期通过标准：`debug.x1e_fastrpc_status` 显示 `st=5 run=1 open=1 reg=1 ok>0`；`debug.x1e_sns_status` 显示 `als=1 color=1 alsEv>0`；`debug.x1e_als_status` 显示 `src=tcs3701_hw reports>0` 且遮挡/强光下 `lux`、`AggregatedLux` 与 `X1EBacklight` `Level` 联动变化。

---

## 二点七、合盖标准苹果息屏与开盖亮屏（Clamshell / `x1e-lidd`）

### 实机诊断与根因（2026-12-15，macOS 27.3 `26C60`，旧内核 `2026-12-14 03:06`）

1. **为什么之前合盖无响应（已实测）**：
   - Lenovo Yoga Slim 7x 霍尔盖子开关位于 `TLMM GPIO 92`（`0x0F15C000`，低有效：`1=开盖，0=合盖`），内核已有只读 `debug.x1e_lid_open` 可实时读出状态；
   - 但原版 `X1EGopDisplay.cpp` 的 `x1eLidPollTick()` 将 `IOPMrootDomain::receivePowerNotification(kIOPMEnableClamshell | ...)` 限制在 `if (x1e_sleep_enabled())` 内部，而默认 `unixnu.toml` 未启用实验性 S2Idle（`x1e-sleep=0`），导致 `IOPMrootDomain` 缺失 `AppleClamshellState`，`powerd` / `WindowServer` 完全收不到合盖与开盖事件。
2. **标准苹果息屏链路确认（已实测）**：
   - 通过 `powerd` → `WindowServer`（`SkyLight`）→ `IOMobileFramebuffer` → `XnuDisplay::do_power_state_change_gated()` 实测：息屏耗时 **9 ms**，依次完成 `Broadcast: Will Sleep`、`Display 1 commitBrightness sdr: 0`、`Display 1 setEnabled:0`、`set power state 0`（OLED eDP DPCD `0x0722=0` 纯黑 0 nit、DPU VBL/IRQ 暂停、`shared->displayOff=1` 触发 GPU Slumber）、`powerd` 切入 `PerfMode: Restricted` 与 `AppleVPKeyStore` 锁屏宽限期；唤醒耗时 **57 ms**，恢复原亮度并触发 CoreBrightness 淡入及锁屏界面。
3. **两个配套隐患与修复**：
   - **背光 WorkLoop 并发竞态**：息屏瞬间 `X1EBacklight::apply()` 若正在执行可能把旧亮度写回 DPCD `0x0722` 导致复亮 → 新增 `gX1EDisplayPowerOff` 门控与 `X1EBacklight::apply()` 双重检查彻底阻断；
   - **合盖内置键鼠/触屏误触唤醒**：合盖后 Goodix 触摸屏或键盘误触会发送 `UserIsActive` 立刻唤醒屏幕 → `X1EPlatformShared` 新增零初始化 fail-open 字段 `lidClosed`，`SnapI2CHIDBus::deliver()` 在确认合盖后释放已按按键并丢弃内置 I2C-HID 上报（同时保持硬件 FIFO 排空不产生 IRQ 风暴，且不影响外接 USB/蓝牙外设）。

### 两层方案：旧 KC 立即生效 + 新 KC 原生接管

1. **当前旧 KC 立即使用（用户态守护进程 `x1e-lidd`，已实测）**：
   ```bash
   # 在 macOS 上编译（无需 sudo）
   mkdir -p build/stage1-lid
   clang -O2 -Wall -Wextra -Werror tools/stage1-kc/native-display/x1e-lidd.c \
       -framework CoreFoundation -framework IOKit -o build/stage1-lid/x1e-lidd

   # 查看当前状态（lid_open / kernel_clamshell / internal_display_on / brightness）
   ./build/stage1-lid/x1e-lidd --status

   # 单次测试标准苹果息屏与亮屏
   ./build/stage1-lid/x1e-lidd --once-sleep && sleep 2 && ./build/stage1-lid/x1e-lidd --once-wake
   ```
   - 后台常驻方式：可按用户级 LaunchAgent 安装到 `~/Library/Application Support/x1e/x1e-lidd` + `~/Library/LaunchAgents/org.x1e.lidd.plist`，或按系统级 LaunchDaemon 安装到 `/usr/local/libexec/x1e-lidd` + `/Library/LaunchDaemons/org.x1e.lidd.plist`（仓库内已提供模板 `tools/stage1-kc/native-display/org.x1e.lidd.plist`）。
   - `x1e-lidd` 默认在检测到外接显示器在线时跳过全局息屏（如需合盖同熄外屏可传 `--sleep-with-external`）；并在检测到新内核发布原生 `AppleClamshellState` 或开启 `debug.x1e_sleep_enable=1` 时**自动静默让权**，无需手动卸载。
2. **新 KC 内核原生方案（Linux 重编部署后自动生效，待实机验证）**：
   - 在 Linux 构建环境执行 `KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh && sudo bash tools/deploy-esp.sh` 并重启进入新 KC；
   - 默认 `x1e-clamshell=1`（可通过启动参数 `x1e-clamshell=0` 或在线 `sysctl -w debug.x1e_clamshell=0` 动态关闭）；
   - 验收命令：
     ```bash
     ioreg -r -c IOPMrootDomain -d 1 | grep -E "AppleClamshell|SleepDisabled"
     sysctl debug.x1e_clamshell debug.x1e_lid_open debug.x1e_brightness
     ```
   - 预期结果：`IOPMrootDomain` 出现 `"AppleClamshellState" = No`，合盖时切为 `Yes` 并由 `powerd`/`WindowServer` 原生关闭内置 OLED（外接 USB-C 显示器+供电时自动进入标准苹果合盖模式），内置键盘/触控板/触屏被 `SnapI2CHID` 屏蔽不再误唤醒，掀盖立即亮屏。

---

## 二点八、三系统 EFI 补丁、DarwinBoot 1023 字节上限与 kext 默认值内置（2026-12-15）

### 1. DarwinBoot `args` 硬上限与 kext 稳态默认值内置
- `DarwinBoot.c` 中启动参数缓冲区 `CommandLine[1024]` 上限为 **1023 字节**，超长会直接返回 `EFI_BAD_BUFFER_SIZE` 拒绝启动（甚至无法进入 XNU 跑码）。
- 将已长期验证稳定的日常 `x1e-*` 开关写入各原生 kext 默认值（仍**全部保留 `PE_parse_boot_argn` 覆盖能力**，排错时可随时传 `=0` 或指定值）：
  - **显示与平台**（`X1EGopDisplay.cpp`、`X1ECpuMetal.cpp`）：`x1e-native-metal=1`、`x1e-fb-bgra=1`、`x1e-dpu-irq=2`、`x1e-dpu-flip=2`、`x1e-dpu-90hz=2`、`x1e-scale=1`、`x1e-ext=2`、`x1e-dp-auto=3`、`x1e-typec-pan=3`、`x1e-backlight=1`、`x1e-dpu-pcc=1`、`x1e-batt=1`、`x1e-qrtr-probe=1`、`x1e-cpufreq=3`、`x1e-memlat=1`
  - **GPU**（`X1EAdrenoCp.cpp`、`X1EAdrenoGmu.cpp`、`X1EAdrenoService.cpp`）：`x1e-gpu-irq=1`、`x1e-gpu-dcvs=1`、`x1e-gpu-preempt=3`、`x1e-gpu-cboost=11`、`x1e-gpu-va-gib=7`、`x1e-gpu-actlr=0x303`
  - **网络与蓝牙**（`X1EApple80211.cpp`、`X1EWifiAwdl.cpp`、`X1EEthernet.cpp`、`X1EBluetooth.cpp`）：`x1e-wifi-aj=0`、`x1e-awdl=1`、`x1e-awdl-dp=4`、`x1e-bt=4`
  - **输入与 USB**（`SnapI2CHID.cpp`、`SnapI2CHID/keyboard.cpp`、`SnapI2CHID/publish.cpp`、`X1EUsbXhci.cpp`）：`x1e-hid-irq=2`、`x1e-backlight=1`、`x1e-touch-native=2`、`x1e-ets=1`
- 精简后 `config/unixnu.toml` 的单个 `macOS 27` 启动项 `args` 长度从 1006 字节降至 **307 字节**（距 1023 字节留足余量），并与 Omarchy Linux、Windows 11 组成三系统引导菜单。

### 2. EFI 补丁与构建修复
- **`patches/efi/unixnu-multiboot-and-ui.patch`**（经 `tools/build-unixnu-efi.sh` 应用）：支持跨卷扫描 `EFI_SIMPLE_FILE_SYSTEM_PROTOCOL` 链式加载位于其他 ESP 的 Linux / Windows 引导器，并提供区分系统的 `oc-like` 卡片主题。
- **`patches/efi/darwinboot-z-top-window.patch`**：优先从连续物理内存段顶部为 DarwinBoot 分配窗口，使 XNU 可采用 `gPhysBase` 以下的高址空闲 DRAM。
- **`tools/stage1-kc/build-kc-x1e.sh`**：统一 `IONET_DIR` 命名并为 `build_x1e_adt.py` 传入 `--display-gamut "${X1E_DISPLAY_GAMUT:-sRGB}"`。
- **`tools/stage1-kc/native-camera/X1ECameraEngine.h`**：为 `kIODirectionInOut | kIOMemory*` 补齐 `static_cast<IOOptionBits>(...)`，消除 XNU Clang `-Werror,-Wdeprecated-anon-enum-enum-conversion` 报错。
- **`tools/stage1-kc/native-display/X1EGopDisplay.cpp`**：放宽 `&BGA`（lossless linear BGRA）平面翻页与 `copySurface` 的 `bytesPerElement` 检查并补充首帧诊断日志。

---

## 二点九、AirDrop `SameAccount` 无损脚本与运行时 Hook（2026-12-15）

### 1. 根因与边界
- X1E 平台缺少苹果硬件 SEP，苹果服务端对 ARM64 BAA 返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported`，导致 `identityservicesd`（IDS）停用，本机缺少苹果签发的 `AppleIDValidationRecord` 与 `RPIdentity-sameaccount`。
- **本机端（情况 A）**：`sharingd` 在发现或连接同 Apple ID 设备时可能卡在 `SameAccount` 识别/校验路径，可通过用户态无损脚本与运行时 ObjC Hook 排查并绕过。
- **对端真机限制**：未越狱的 iPhone / 真 Mac 在「仅限联系人」下仍用苹果根证书验签对端 `ValidationRecord`，真机侧发现/接收 Yoga 时仍需开「所有人（10 分钟）」。

### 2. 无损设计（不影响后续 macOS 升级）
- 工具位于 `tools/macos/x1e-airdrop-fix.sh`、`tools/macos/x1e-airdrop-hook.m` 与使用手册 `tools/macos/README-airdrop-fix.md`。
- **零修改 `/System`（SSV 完全保留）**、**零修改 `config/machine.env` / 钥匙串**；全部生成物仅存放于 `~/Library/Application Support/x1e-airdrop/` 与 `~/Library/LaunchAgents/org.x1e.*.plist`。
- **分级测试**：
  1. `keepalive-on`：用户级 LaunchAgent 每 7 分钟将因 10 分钟超时自动退回「仅限联系人」的 `DiscoverableMode` 恢复为 `Everyone`（尊重手动 `Off`）；
  2. `hook-on observe`：动态扫描本机 `sharingd` / `Sharing.framework` 中所有 `SameAccount`/`isMe` 类与 selector（写入 `discovered-selectors.txt`），不改变返回值，记录真实调用栈；
  3. `hook-on bypass`（或通过 `hook.conf` 配置 `custom`）：对严格校验签名（`args=2`，返回 `BOOL`）的 `SameAccount`/`isMe` getter 通过 `imp_implementationWithBlock`（原生 `arm64e` PAC 安全）强制返回 `NO`，跳过残缺 IDS 快速路径；内置 20 秒内 ≥4 次重启自动熔断；若 `dyld` 拦截原版 `sharingd` 注入，脚本自动复制本地 `sharingd-shadow`（保留完整 entitlements 并 ad-hoc 重签）并仍不触碰 `/System`；
  4. `hook-off` / `uninstall`：1 秒恢复原版 `com.apple.sharingd` 并清理全部用户目录文件，系统升级前随时一键关闭。

---

## 三、历史已知问题与后续待办

### 1. GPU 性能释放偏低 & 90 Hz 动画流畅度（持续跟踪 · 2026-12-17 第八轮实测定论）

- **底层 ALU 理论 vs 实测（2026-12-14 基线，尚未根治）**：锁 1250 MHz（OPP=11）下 FP32 ALU Metal 1.16 TFLOPS / OpenCL 1.89 TFLOPS（理论 3.84 TFLOPS）；FP16 ALU 1.19 TFLOPS（理论 7.68 TFLOPS）；SGEMM 1024 约 80–97 GFLOPS，属 `air-to-nir`/`ir3` 后端与驱动调度层长期优化项。
- **2026-12-17 第八轮 A/B 实测结论**：
  1. Slumber 35% 失败率（`c8a446a`）已清零（`fail=0`），新版 Metal 前端（AIR `X1EFcCache` + `&BGA` Sidecar UBWC）已安装并被 `WindowServer` 加载；
  2. **`preempt=3` 正式淘汰**：开启 `preempt=3 + xring_sync=1` 后反重力/Electron 仍立刻闪烁，同时实测 `debug.x1e_gpu_xring_stats: mode=1 hit=20778 raw=0 war=0 waw=0 waitUs=0`——实锤跨环表正常命中且 100% 在合成前已退休，闪烁根因不在跨环缺 fence，而在 Ring 1 A7xx Level-1 抢占切换/缓存路径本身，日常必须保持 **`preempt=1`**；
  3. 保持 `preempt=1` 下关 Slumber + 拉高 DCVS 地板虽更跟手，但在多前台并发 + 快充下温度/风扇代价高（可达 `83.5°C / 4,200 RPM`）；日常默认继续保持静音均衡（`preempt=1, slumber=1, target=35%, anim=7, swap=5`），已集成免密码实时档位切换至菜单栏 `X1EHud.app`（`极凉省电 / 静音均衡 / 流畅均衡 / 90 FPS / 满血 1250M`）；
  4. 回 Linux 同步吸收上游 **Issue #15**（`X1EAdrenoCp.cpp` 抢占超时恢复前避免无条件递增 `gCp.faults` 导致 `StaleGeneration` 卡死 `WindowServer`）。
- **2026-12-18 第十六轮上游 `UniXNU/NativeMetal` `91d38c1`（PR #69–#78）升级（🧪 宿主全绿 + Linux 交叉编出 `arm64e PAC00` bundle，已旁路预置待 macOS A/B 验收）**：
  - 上游 `91d38c1`（含当天合入的 PR #78 `feat/snapdragon-hackintosh-opts` 及 PR #69–#76）已内置 WindowServer `PRI 79R` 异步提交卸载（`finishExternalUpdate` Hook，降 WS CPU 44–67%）、`<32K px` 小 `MTLHeap` RT `TILE6_3`、`PRI 48R` 提交执行器、GPU UBO staging BO、WB-IS 一致性 `ExternalIoSurface`（X1E80100 原生满足 `params.flags & 128`）、`air-to-nir` v115（`wave128`/LICM/CS-TPG-SPEC/BinningVS/imageblock/并行 `MTLCompiler`）以及 `pm4-a740` Turnip SYSMEM FastSync / ETC2+ASTC / 硬件 LRZ+VSC；
  - 精简 X1E 适配补丁 `tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch`（仅 6 文件 / 33 KiB，替代原 594 KiB `v59`）：放行 `0x43050c01` 两处白名单及 `emitter.cpp` 10 处 A740-gen2 优化、`ca-free-wakeup` 读 `droidvm-display-hz=` 校准 90 Hz、保留 `Photos.app` XR10 swizzle / `'&RhA'`+`'&l1r'` 线性化 / >255 字符 `parse_mtlb` 修复及可选 `X1ENpuOffload`；
  - 通过 `tools/stage4-native-metal/build-bundle-91d38c1-linux.sh` 在 Linux 直接交叉编出带 PAC trampoline 改写（`578 blr, 72 br, 0 x30 left`）与 4 KiB ad-hoc 签名的 `arm64e` bundle（SHA-256 `4a5bcb21...`），安全暂存于 macOS `/Library/GPUBundles/.NativeAdrenoMetalV2-91d38c1.bundle`（不覆盖现役 `v59`），进 macOS 可一键切换并随时秒回退。

### 2. XNU 内核 `nullfs` 支持（✅ 2026-12-17 第八轮实机验证通过）

- **已完成**：通过 `patches/xnu-x1e/0043-x1e-enable-nullfs.patch` 启用 `nullfs`（同步合入上游 `0042` `config_volfs`），第八轮进 macOS 实测 `lsvfs` 已确认 `nullfs` 正常注册。

### 3. 旧归档分支 `archive/dev-a28483e` 中的待移植实验项

- `78c1f54`（Wi-Fi 802.1X 企业网支持）与 `60bc472`（电池 PMIC 异步通知 + OCV 兜底）已完整保留在 `archive/dev-a28483e` 分支；待确认基于 `3563c00`（上游重构了 `X1EBattery.h` / `X1EUcsi.h` 与 Wi-Fi 源码）的新 KC 稳定后，按需单独 `cherry-pick` 并适配单测。

### 4. 每次重启需重新登录 iCloud（高优先级 · `X1EEAN` 持久化）

- **现状（2026-12-16 已实测）**：每次重启登录后 `akd` 报 `ADIGetIDMSRouting failed! Error: -45061`（并发重配阶段报 `ADIProvisioningEnd -43004`），`cloudd` 全线返回 HTTP 401（`CKInternalErrorDomain 2011`），`secd` 报 `CK account credentials are invalid`，`akd` 收到 `AKFollowUpManager command: 1200` 触发重登 iCloud；同时 `/private/var/db/keybags/persona.kb` 每次开机均被重建。
- **根因**：`tools/stage1-kc/native-aes/X1EEAN.cpp` 当前用纯内存 `Entry gEntries[16]` 模拟 `AppleNVMeEAN`，重启后清空导致 `AppleVPKeyStore` / `AppleVirtualPlatformXART` 丢失上次密钥材料；叠加 `en0` `IOPrimaryInterface = No` 与开机早期未同步墙钟（`2026-12-02` → NTP 校时）。
- **计划（回 Linux 实现）**：为 `X1EEAN` 增加跨重启持久化（引导早期由 UniXNU / DarwinBoot 载入持久化 EAN 镜像恢复 `gEntries`，运行期变更同步写回），并核查 `en0` `IOPrimaryInterface = Yes` 与早期 PMIC RTC 读数。

### 5. 电话 / FaceTime / 短信（iMessage）登录与 ARM64 SEP BAA 限制（已更新至第七轮）

- **现状（2026-12-16 第六/七轮审计）**：第六轮打通 `X1EEAN` NVMe 持久化 + `FairPlayIOKit` + `fairplayd` + `adi.pb`（670 B）后，iCloud/照片已彻底跨重启稳定，`/private/var/db/keybags/persona.kb` 仅例行续写（`user uuid is already set`）而非清空重建；但苹果 IDS 服务端对无硬件 SEP 的 ARM64 机型（`Mac17,11`）校验 BAA 返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported`，导致 `identityservicesd` 主动注销停用 `com.apple.madrid` / `facetime.multi`（与同账号 AirDrop `Pseudonym` 失效同源）。
- **边界与下一步**：切勿从 `k27-deny-exec` 移出 `/usr/libexec/mobileactivationd`（无 SEP 会导致 10s 崩溃循环并卡死登录）；请先在第六/七轮 `fairplayd` + `FairPlayIOKit` + 直连网络环境下按 `VERIFY-DEV.md` 第十三章测项 ④ 跑一次 2 分钟终裁复测，确认是否仍返回 `6001`；若确凿返回 `6001`，建议退出「信息」与「FaceTime」登录态消除弹窗（不影响 iCloud），收发短信可改由真 MacBook 搭 BlueBubbles 桥接。
- **附记**：同期排查的「登录界面头像有一半黑色」已确认为用户目录 `JPEGPhoto` 原图顶部 ~26.5% 本身为纯黑像素（系统设置内一致），非 `loginwindow`/Metal 渲染 bug，无需驱动修改。

### 6. 相册（`Photos.app`）打开即崩溃（高优先级 · `CAMetalLayerInvalid`）

- **现状（2026-12-16 已实测）**：打开系统「照片」应用立即崩溃，OSLog 与崩溃报告实锤为未捕获异常 `CAMetalLayerInvalid: 'unsupported extended range format'`（栈：`Tungsten -[PXGView _updateMetalView]` → `MetalKit -[MTKView setColorPixelFormat:atIndex:]` → `QuartzCore -[CAMetalLayer setPixelFormat:]`）。
- **计划（回 Linux / Metal 排查）**：对照 `QuartzCore -[CAMetalLayer setPixelFormat:]` 核查 `NativeAdrenoMetalV2`（`tools/stage4-native-metal/`）对 `BGRA10_XR` / `BGR10_XR` / `RGBA16Float` 扩展范围格式与 `supportsFamily:` 的能力声明，以及 `X1EGopDisplay` 暴露的 EDR/10-bit 显示属性是否与 Metal 驱动能力匹配。

### 7. 摄像头推流触发 `WindowServer` 隐私指示灯 `CASecureIndicatorLayer` 崩溃与无限 respring（高优先级 · Exclave SIL）

- **现状（2026-12-16 19:03 实测；23:40 上游 `bf82e68` 实锤解法）**：`X1ECameraHost --activate` 与内核 `OV02C10` 推流（`stage4 STREAMING 1928x1092@30 RAW10`）均已打通，但一旦通过 CMIO（`Photo Booth`）激活摄像头，`WindowServer` 立刻在 `SkyLight PKGSystemStatusIndicatorsRebuildIfNeeded` → `QuartzCore -[CASecureIndicatorLayer _copyRenderLayer:layerFlags:commitFlags:] +340` 抛出未捕获 `NSException`（被 Swift 异常人格转为 `swift::fatalError` → `SIGABRT`），并导致每次登录 10–12 秒后再次触发推流而陷入无限 respring。
- **根因**：`CMIOExtensionPropertyDeviceTransportType` 声明为内置摄像头 `'bltn'`（`kAudioDeviceTransportTypeBuiltIn`，见 `X1ECameraExtension.mm:403`）时，macOS 27 `WindowServer` 尝试走 ExclaveOS 的 `SILManagerComponent` / `secureindicatorassets` 硬件安全隐私灯渲染 `CASecureIndicatorLayer`，在无 ExclaveOS/SIL 硬件的 X1E 平台上直接抛异常。
- **临时止血（已实施）**：已在 `/Library/SystemExtensions/db.plist` 将 `com.x1e.camera.extension` 标记为 `terminated_waiting_to_uninstall_on_reboot` 恢复正常登录；修复前切勿再次激活旧版 `'bltn'` CMIO 扩展。
- **已确认解法（来自上游 `bf82e68` `tools/stage5-camera/cmio/X1ECameraExtension.m`）**：将 `CMIOExtensionPropertyDeviceTransportType` 改为 **`'usb '`（`kAudioDeviceTransportTypeUSB`）**，即可让 `WindowServer` 降级绘制普通软件隐私指示灯，彻底消除 `CASecureIndicatorLayer` 崩溃。**第八轮（2026-12-17）已按方案 A 切换为上游独立 `X1ECamera` + `'usb '` CMIO 并实机毕业**。

### 8. S2Idle 深度睡眠（❌ 2026-12-18 第十五轮 KC `9158032dd903` 阶段 1 `x1e_s2_once 1 0` 黑屏卡死，已停止后续阶段）

- **实测现状（2026-12-17 第八轮）**：执行 `debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10` + `pmset sleepnow` 直接触发重启（无 panic 报告）。
- **上游路线（`sqlsec/Snapdragon-Hackintosh#1`，2026-12-16）**：上游明确走 `0038-x1e-s2idle-system-sleep.patch` S2Idle 路线（含睡眠入口、唤醒原因记录、GPIO 92 盖子信号、CPU/GPU/输入恢复回调及 `bf82e68` 唤醒后重下发 80% 充电上限），但上游同样停留在 `sleep_enable=0` 默认关闭阶段。
- **第十五轮实测（2026-12-18，KC `9158032dd903`）**：修正 SBSA 看门狗控制/刷新页顺序并加入分阶段开关后，开机只读基线通过，但接通电源执行阶段 1（`x1e_s2_once 1 0`，仅驱动睡前/唤醒通知）仍**黑屏卡死约 2.5 分钟无唤醒、需强制重启**（不再像第八轮立刻硬重启，无 panic 报告，`S2Idle-1-0-58XLcu` 无睡后快照）。`pmset -g log` 与 Unified Logs 显示 `23:18:28` 息屏后 `X1EAdrenoProbe` 立刻连报 6 次 `wake HFI/OOB FAILED (GX_GDSCR=0xf8222800)`，`23:18:34` 用户态 `PM Client Acks` 完成后即永久卡死在内核驱动下电/通知阶段（无 `Kernel Client Acks` / `Wake`）。已停止阶段 2/3，保持 `debug.x1e_sleep_enable=0`。
- **后续进展（2026-12-19，KC `58cf901e337c`）**：阶段 1（含醒后 Wi-Fi 保持连接修复）已复测通过；阶段 2（TLMM GPIO）在进入 `x1e_s2idle_enter(2)` 前卡死于 `WillSleep` 驱动协调器并触发看门狗 panic，已停测并转入长线修复，详见 `VERIFY-DEV.md` 第三十二、三十三节。

### 9. 上游 Hexagon CDSP NPU（🧪 2026-12-18 第十五轮 `apps_mem` 与全套 FP16/HMX/HVX 算子首通，实测最高 1.448 TFLOPS；抓到 W8A8 精度与 `--child-leak-test` 内核 `?E` 卡死 2 个 Bug）

- **第九轮实测（2026-12-18）**：`X1ECdspNpu` / `H11ANEIn`（16 core）/ `ANEDriver` 全部上线；`debug.x1e_cdsp_pas=2` **56 ms 一次性拉起 CDSP**（`st=11`, `glinkUp=1`, `rootPdStage=5`, `invOk=8`, `invErr=0`）；macOS 侧已零报错编出并安装 `/usr/local/lib/libcdsprpc.dylib`、`/usr/local/bin/x1e-npud`、带 entitlements 签名版 `/usr/local/libexec/x1e-aned` 与 `x1e_npu_bench`。当时因缺少 4 个高通 DSP 文件导致 `x1e_npu_bench` 报 `rc=-2`（`miss="libc++.so.1"`）。
- **第十轮实测（2026-12-18）**：Linux 侧补齐 4 个 Hexagon ELF 至 `/usr/local/lib/dsp/` 后，macOS 实测 Root PD 已成功加载 `libc++.so.1` 与 `libc++abi.so.1`（`opensOk=2`, `last="libc++abi.so.1"`），但因固件 `c1-00075` 与 shell `c2-00033` 分支错配，`INIT_CREATE_ATTR` 报 `dsp=0x8000054f`（`AEE_EQURTBADASID`）。
- **第十一轮 Linux 修复与实测（2026-12-18）**：Linux 侧将 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn,cdsp_dtbs.elf,cdspr.jsn}` 统一对齐为本机 Windows `DriverStore` 同源 **`CDSP.HT.2.9.c2-00033-HAMOA-1`**（保留 `.00075.bak`）后，macOS 实测 `debug.x1e_cdsp_pas=2` 57 ms 拉起，**`x1e_npu_open(unsigned=1)` 首次成功（`rc=0 in 30.40–32.37 ms`，`cb=2, bank=68, sid=0xc02`）**，`0x8000054f` 彻底消失；但 `module_open(libx1e_npu_skel.so)` 在 `apps_std` 成功打开 `.so` 后，`rtld` 发起反向 RPC `remotectl_open("apps_mem")` 时被 `X1EFastRpcCore.c` 返回 `0x5`（`AEE_EUNSUPPORTED`），导致 `err="mmap hdrs failed (0x1000 B) at 0x0"`。
- **第十二轮 Linux 修复（2026-12-18）**：
  - 对照 Qualcomm `quic/fastrpc` `apps_mem_skel.c` / `apps_mem_imp.c` 与 Linux `drivers/misc/fastrpc.c`，在 `X1EFastRpcCore.h/.c` 扩展 `remotectl_open("apps_mem")`（handle `2`，未注册回调时保持 `AEE_EUNSUPPORTED` 不影响 ADSP）与 `apps_mem` 方法 `0..3`（`request_map`/`request_unmap`/`request_map64` 含 +12 4B 对齐/`request_unmap64`）；
  - 在 `X1ECdspAbi.h` / `X1ECdspService.h/.cpp` 新增 `X1ECdspMethodMemMap (10)` 与 `X1ECdspMethodMemUnmap (11)` IOCTL，内核复用 `fSmmu` 分配映射 DMA 页并通过 **`client_id=0` / `X1E_CDSP_HANDLE_INIT (1)`** 派发 `INIT_MMAP (4)` / `INIT_MEM_MAP (10)`（含自动回退）及 `INIT_MUNMAP (5)` / `INIT_MEM_UNMAP (11)`，并在 `libcdsprpc.c` 挂接 `lst_mem_map`/`lst_mem_unmap`；
  - 在 `tools/cdsp-npu/build.sh` 增加 `-Wl,-z,max-page-size=0x1000`，重编 `libx1e_npu_skel.so`（`PT_LOAD Align=0x1000`）并 SHA-256 校验同步至 macOS `/usr/local/lib/dsp/libx1e_npu_skel.so`；`test_cdsp_host` 与 `test_fastrpc_sensors`（ASan/UBSan）全绿。
- **第十五轮 macOS 实机验收（2026-12-18）**：
  - **✅ 主链路与 FP16/HMX/HVX 首通**：56 ms 拉起 CDSP，`x1e_npu_open` `45.73 ms`，**`module_open(libx1e_npu_skel.so) rc=0`**（`apps_mem` 反向 RPC 跑通），Hexagon v73 / 8 MB VTCM / HMX 解锁 / `1401 MHz`，`invOk=1651, invErr=0, invTo=0`；实测 `ECHO 1000x` `0.155 ms`、`GEMM_FP16 1024³` `517.09 GFLOPS`、`HMX_GEMM_FP16_PREPACK 1024³` **`0.558 TFLOPS`**（`max_err=0.000002`）、`HMX_CONV3X3_NHWC` `157.51 GFLOPS`、`EXEC_GRAPH_8LAYER_VTCM 512³` **`1.448 TFLOPS`**（`row0_err=0.000384`）、`STRESS_HMX_500x` `264.01 ms, fail=0`。
  - **🔴 实机抓到 2 个待修 Bug**：① `HMX_GEMM_W8A8_VERIFY 64×32×32` 数值错误（`W8A8_BAD, max_err=0.799629`），`W8A8_1024` 耗时 `118.82 ms`（仅 `18.1 GOPS`, `sample_err=0.098`）；② `--child-leak-test` 子进程不关闭直接退出时卡死在内核态 `?E`（`X1ECdspUserClient` 未释放、`activeNpu=1 cbMask=0x3 tx=1653 rx=1651`），父进程阻塞 `wait4`，需回 Linux 排查 `X1ECdspUserClient::clientClose()` 清理阻塞。

- **第十六轮深度审计、6 项深层修复与 Linux 交叉部署（2026-12-18，🧪 单测全绿 + macOS 二进制已同步，待实机跑 `x1e_npu_bench`）**：
  1. `X1ECdspService.cpp`：`handleBufAlloc`/`handleBufImport`/`handleMemMap` 的 `fSmmu.mapDescriptor()` 统一纳入 `fLock` 保护，消除 `userpd_listener_main` 与主线程并发操作 SMMU 页表/IOVA 槽竞态；
  2. `X1ECdspService.cpp` + `libcdsprpc.c`：反向 RPC 监听器 `next2` 改为 `timeout_ms=0` 无限等待（关闭时由 `cleanupClient()` 唤醒返回 `-ECONNRESET`），根治 2.5 s 空闲超时回收 `ctrlSlot` 导致 DSP DMA 踩踏活跃 RPC 与重发旧 `ret_rctx`；
  3. `X1ECdspService.cpp` + `libcdsprpc.c`：`muxSubmitInvoke()` 新增 `ownerClientId` 使 `cleanupClient()` 同步唤醒在途 `MEM_MAP/MEM_UNMAP` RPC，并将 `fCtrlSlotMask` 排空等待由 500 ms 放宽至 6 s；修复 `x1e_npu_close()` 先清 `s->conn` 与超时 `free(s)` UAF 竞态；
  4. `X1ECdspService.cpp`：`handleInvoke()` 调用 DSP 前对全部零拷贝 `inBufs + outBufs` 执行 `cleanMdCache`，避免 `memset(out, 0)` 脏缓存行在调用后被 `dc civac` 回写覆盖 DSP 输出；
  5. `X1ECdspService.cpp`：`INIT_MMAP` 固定传 `vaddrin=0` 匹配高通约束，`handleMemUnmap` 仅在 `rc==0 && dspRet==0` 时清除 `dspMapped` 追踪；
  6. `X1ECdspCore.c` + `test_cdsp_host.cpp`：修复 `x1e_cdsp_pt_unmap_range()` 跨未对齐空 1 GiB L1 间隙时的步进越界并补回归单测；在 Linux 交叉编出带 ad-hoc 签名的 macOS `libcdsprpc.dylib`（`4c109047...`）、`x1e-npud`（`a4f29766...`）、`x1e_npu_bench`（`59419871...`）并直接安装到 macOS 盘（无需进 macOS 重编）。

### 10. AppleSMC 电池健康与 NVRAM 跨重启持久化（✅ 2026-12-18 第十轮电池健康毕业；✅ 第十五轮 `X1ENVRAMController` 跨重启持久化彻底毕业）

- **根因（双层定位）**：① `build_x1e_adt.py` 的 `empty_nvram_proxy()` 原先缺少 2048 B CHRP v1 `system` 分区（`6a75abb` 补齐）；② `ArmDTPlatform::excludeList()` 原返回空表 `"()"`，导致 `IODTPlatformExpert::processTopLevel()` 在 `publishNVRAM()` 后新建空壳 `IOPlatformDevice` 遮蔽 `IODeviceTree:/options` 上的 `IODTNVRAM`，使所有 NVRAM 写入落入基类 `IORegistryEntry::setProperties()` 返回 `kIOReturnUnsupported`（`0xe00002c7`）。
- **修复与第十轮实机结果（`7736c33`）**：新增 `patches/drivers/ArmDTPlatform-z-nvram-options.patch` 将 `ArmDTPlatform::excludeList()` 改为 `"('options')"` 并重链部署。macOS 实测 `IODeviceTree:/options` 正确为 `<class IODTNVRAM>`，`SystemUsed=830`、`01:battery-health` 正常写入（`Present=Yes, Size=193`），`powerd` 零 `0xe00002c*` 报错，`system_profiler SPPowerDataType` 显示 **`Condition: Normal`**、**`Maximum Capacity: 94%`**、`Cycle Count: 64`。
- **跨重启持久化实现与 Panic 修复（`43c727e` / `8676ccb`）**：
  - **iSC 尾部零冲突布局**：将 klog 环由 512 KiB（`1024` LBAs）微调为 **480 KiB（`960` LBAs，同步更新 `fetch-xnu-log.sh`）**，不动 `X1EEAN`（`+1024..+2047`）与 GPT/`machine.env`，在 `+960..+1023`（`32 KiB`）划出 **2 × 8 KiB A/B CHRP 银行**（iSC 相对 `LastBlock - 1087` / `- 1071`）+ 16 KiB 预留；
  - **引导早期载入（Apple iBoot 同构）**：新增 `patches/efi/darwinboot-zzz-nvram-load.patch`（`DarwinBoot.efi`）按 iSC GPT GUID 扫描并校验 CHRP 头 + Adler-32 + 分区链，将最高 generation 有效银行写入 `/chosen/nvram-proxy-data` 与 `/chosen/nvram-current-bank`；`build_x1e_adt.py` 将 `nvram-bank-count` 升至 `2`；
  - **内核写入与原子刷盘**：新增 `tools/stage1-kc/native-nvme/X1ENvramChrp.h` 与 `test_nvram_chrp.cpp`（ASan/UBSan 全绿），在 `X1ENVMeBlock.cpp` 内挂接原生 `X1ENVRAMController : public IONVRAMController`（暴露 `debug.x1e_nvram_status`）；
  - **开机 Panic 修复（`8676ccb`）**：初版误用 `SYSCTL_PROC` 导致 `CTLFLAG_PERMANENT` 触发 `kern_newsysctl.c:262` 硬 Panic，已改为 `SYSCTL_OID_MANUAL` 并消除 `BankControllerCore::read()` 在 16 KiB 内核栈上的 8 KiB 临时数组 `tmp`（栈帧降至 96 B）。
- **第十五轮跨重启持久化终验（2026-12-18，✅ 毕业）**：`X1ENVRAMController` 双 Bank NVMe NVRAM 上线（`nvram-bank-count=2, nvram-bank-size=0x2000`）；写入 `x1e-persist-test="ok-20261218"` 后自动刷盘轮换 Bank（`bank: 1 → 0, writes: 1 → 2, syncs: 1 → 2, lastGen: 2 → 3, errs=0`），正常重启及异常强断电重启后均完整读回 `ok-20261218` 且 `01:battery-health` 由初始化阶段直接加载（`Init=11`），零报错。

### 11. 802.1X 企业网 Wi-Fi 与开机/断连稳定性（✅ 2026-12-18 第十四轮实机毕业；✅ 第十五轮 `hint_freqs` 定向快连 5 GHz 开机实测 0.354 s 通过，802.1X 切网待补测）

- **第十一轮 Linux 移植与实测（2026-12-18）**：将归档分支 `archive/dev-a28483e` 中的 `78c1f54` 适配至当前含 AWDL 的 `dev` 基线并更新 `/usr/local/libexec/x1e-wpa_supplicant` 后，macOS 实测连接企业 802.1X Wi-Fi（5 GHz）已完整跑通关联、EAPOL 帧收发、证书信任与 **EAP-PEAP 认证成功**；唯一卡点为普通用户态 `eapolclient`（`uid 501`，持有 `com.apple.wlan.authentication = true`）下发 `APPLE80211_IOC_CIPHER_KEY`（`len=148`）被 `X1EWifiUserClient::request()` 拦截返回 `0xe00002c1`（`kIOReturnNotPrivileged`）。
- **第十二轮实测与第十三轮三项根治（2026-12-18，`34df2c3`）**：
  1. **802.1X 4-way 握手阻塞（EAP 110 ms 死循环）**：`fWlanAuth` 已放行 `kCipherKey (len=148)` 返回 `0`，但因 `supplicant.config` 未启用 `CONFIG_IEEE8021X_EAPOL`，`src/rsn_supp/pmksa_cache.c:18` 被编译成空桩（`pmksa_cache_add/get` 恒返 `NULL`），导致 `wpa_supplicant_get_pmk()` 收到带 PMKID KDE 的 M1 后 `abort_cached` 无法清零、4.1 ms 内经控制口回发 `EAPOL-Start` 把 AP 拉回新一轮 `EAP-Request/Identity`。已在 `prepare-supplicant.py` 为 `CONFIG_DRIVER_SHENG` 启用真实 `pmksa_cache.c`（`_pmksa_cache_add/get/flush/init` 全部生效），并在 `nw_supplicant_frontend.c` / `driver_sheng.c` 加入 PMKSA 清理与 `MSG_INFO` 日志；同时在 `X1EEthernet` + `X1EApple80211` 的 4-way 完成路径补发 `eapolclient` 监听的 `kIOMessageServicePropertyChange`（`0xe0000130`），并修正 `kAuthUpperWpa (0x1)` / `kAuthUpperWpa2 (0x4)` 位掩码。
  2. **开机无网、必须手动开关一次 Wi-Fi**：`X1EWifi.cpp` 在 `ath12k` 注册 `primary` 前过早调用 `nw_wifi_power(1)` 触发 `-ENODEV` 把 `radio.enabled` 置 `false`，随后 `nw_mainline.c:ready()` 无条件把 `status.state` 设为 `NW_STA_IDLE` 使 `X1EWifi.cpp` 过早锁死 `radioOn = true`、开机扫描永久报 `ENETDOWN (50)`。已修复 `ready()` 尊重 `radio.enabled`，并将 `X1EWifi.cpp` 首次 `nw_wifi_power(1)` 推迟到 `st.channels > 0` 后，同时移除阻塞 `airportd` 的开机全频段首扫。
  3. **重启/停用 `x1e-wpa_supplicant` 触发内核 `lx_rt.c:249` 停机**：控制口 `control_work` 原挂在 `system_wq`，在 `lx_pump()` 嵌套时执行 `closed()` → `dev_close()` → `cancel_work_sync()` 命中 `BUG_ON(is_running(work))` 导致 `module halted (lx_bug); worker parked`。新增 `patches/drivers/Ath12kWifi-control-toplevel.patch` 引入 `LX_WQ_TOPLEVEL`（`system_toplevel_wq`），保证 `control_work` 仅在 `g_nrunning == 0` 顶层派发（ASan/UBSan 单测通过）。
- **第十三轮 macOS 实机验收与反汇编审计（2026-12-18）**：
  - **开机无网 ✅ 通过**：冷启动 29.2 s `power set 1 -> 0`、29.3 s 首扫 `42 channels -> 0`（零 `ENETDOWN`）、46.8 s 扫出 39 网、61.5 s 未手动开关 Wi-Fi 自动连上 `AndroidAP_60216`（`stage=4 state=6 bss=40 err=0`）。
  - **`0xe0000130` 与 `AUTH_UPPER` ✅ 实锤对口**：反汇编本机 `eapolclient` 确认 `IOGeneralInterest` 回调（`0x10000fea4`）精准比对 `0xe0000130` 触发 `"4-way handshake complete"`，`AUTH_UPPER` 比对 `0x1/0x4/0x80/0x800/0x8000`（顺注：`kAuthUpperFt8021x` 应为 `0x80` 而非 `0x200`）。
  - **🔴 `x1e-wpa_supplicant` 漏网根因与第十四轮修复（2026-12-18）**：反汇编旧版 `/usr/local/libexec/x1e-wpa_supplicant`（`ce1bb91e...`）证实两条写入 `_pmksa_cache_add` 的路径全被跳过：① `nw_supplicant_set_external_pmk()` 写死 `wpa_sm_set_pmk(..., NULL, NULL)`（`bssid == NULL`）；② 未定义 `CONFIG_IEEE8021X_EAPOL` 使 `sm->eapol == NULL`，`_wpa_supplicant_get_pmk` 直接跳过 `_nw_supplicant_get_pmk` 与 `_pmksa_cache_add`。第十四轮在 `patches/drivers/Ath12kWifi-8021x-enterprise.patch` 中修复两条路径（`driver_sheng.c` 与 `nw_supplicant_frontend.c` 传入真实 BSSID 回退链 `bssid -> driver->bssid -> supplicant->bssid -> supplicant->pending_bssid`，`prepare-supplicant.py` 放宽 `wpa.c:wpa_supplicant_get_pmk()` 的 `sm->eapol` 判空），同时将 `X1EApple80211.cpp` 中 `kAuthUpperFt8021x` 修正为 `0x0080u`。重编 `x1e-wpa_supplicant`（SHA-256 `509e391c...`）并反汇编实锤两条路径均直达 `_wpa_sm_set_pmk` / `_nw_supplicant_get_pmk` / `_pmksa_cache_add`，已同步写入 macOS `/usr/local/libexec/x1e-wpa_supplicant` 与 `.gpuaddon`。
- **第十四轮 macOS 实机验收（2026-12-18，✅ 毕业）**：
  - 部署新版 `/usr/local/libexec/x1e-wpa_supplicant`（`851,072 B`，SHA-256 `509e391c...`），反汇编确认两条路径均已生效；实测连接 5 GHz 企业 802.1X Wi-Fi 完整跑通 `PMKSA-CACHE-ADDED` → `sheng: external PMK installed len=32` → `en0 EAP-PEAP: successfully authenticated` → `WPA: Key negotiation completed [PTK=CCMP GTK=CCMP]` → `a80211: 802.1X 4-way handshake complete` → DHCP `BOUND`（`5280 MHz`, `400.0 Mbps`, `ping 223.5.5.5` 4/4 零丢包），菜单栏 UI 显示正常。
  - **已知小瑕疵（P2 加速，第十五轮已落地并初验通过）**：从其他网络首次点击切换企业 Wi-Fi 耗时偏慢（~42 s）：① `X1EApple80211.cpp:associate()` 切网前先调 `drain_leave()`（立刻返回 0 ms 但排入 `NW_CONTROL_DISCONNECT_REQUEST`）紧接 `nw_wifi_connect_ex()`，与 worker 竞态触发连续两次 `nw_cfg80211_begin_attempt()`，且 `driver_sheng.c` 控制口 RPC 超时硬编码 `3000 ms` 小于 `ath12k` 内部 `3–5 s` WMI 超时，导致 `18:20:16.66`（+3 s）静默 `eloop_terminate()` 重启；② `nw_mainline.c` 仅传递 1 个单频点且受 `cfg80211_bss_expire` 30 s 过期影响，`driver_sheng.c` 在 `sheng_rpc(SCAN)` 报 `-EBUSY` 前就清空 `join_frequency`，落入 100 信道全扫（含 60 个 6 GHz 信道 ≈ 7.4 s）踩爆 `airportd` 7.5 s join 超时。
- **第十五轮切网提速与稳定性修复（2026-12-18）**：
  - `tools/stage1-kc/native-wifi/X1EApple80211.cpp`：`associate()` 切网时不再额外排入 `NW_CONTROL_DISCONNECT_REQUEST`（仅清主机侧链路状态并 `post_link_down(false, 0)` 后直入 `nw_wifi_connect_ex()`），彻底消除双 `nw_cfg80211_begin_attempt()` 竞态。
  - 新增 `patches/drivers/Ath12kWifi-fast-join-scan.patch`（`nw_cfg80211_control.c` / `nw_mainline.c` / `driver_sheng.c`）：
    1. `nw_mainline.c` 增加堆分配（`kcalloc`，零 `__DATA` 增长）持久 `ssid_freq_cache`（32 SSID × 16 频点），在 `scan_snapshot()` 与 `ASSOC_RESULT` 成功时更新，在 `NW_CONTROL_JOIN_REQUEST` 通过既有 `NW_CONTROL_ATTR_SCAN_FREQUENCIES` 发送全部候选频点（精确 BSSID 优先 → 现网 BSS 按信号降序 → 历史缓存）；
    2. `nw_cfg80211_control.c` 在 `NW_CONTROL_INFO` 回复附带全部启用的非 6 GHz（2.4+5 GHz）硬件信道列表（零新增 RPC、零 ABI 变更）；
    3. `driver_sheng.c` 实现三级 join 扫网状态机（Stage 1 缓存候选频点 0.15–0.4 s → Stage 2 非 6 GHz 2.4/5 GHz 快速回退 ~2.2 s → Stage 0 全频段含 6 GHz），仅在 `sheng_rpc(SCAN) == 0` 时推进阶段避免 `-EBUSY` 丢提示；RPC 超时从 `3000 ms` 放宽至 `8000 ms` 并在 `eloop_terminate()` 前打印 `MSG_ERROR` 日志。
  - 已通过 `test-mainline-runtime.py`（`allocations=3749 frees=3749`）、`build-ath12k-objs.py`（128/128）、`build-supplicant-macos.sh`（SHA-256 `81abee6a...`）、`KC_ONLY=1 build-kc-x1e.sh`（`verify_26c60` 通过）并同步部署至 `/boot` 与 macOS `/usr/local/libexec/x1e-wpa_supplicant`。
  - **第十五轮快连优化初验（2026-12-18）**：部署 `20:53` 新版 `/usr/local/libexec/x1e-wpa_supplicant`（SHA-256 `81abee6a...`），开机实测命中 `loaded 40 non-6GHz fast-join fallback channels` → `join request enterprise=0 hint_freqs=2 first=5180 stage=1`，仅 **`0.354 s`** 完成 5 GHz 连接且 `BusyUI: FALSE`；802.1X 企业网定向快切耗时待在企业网环境补测。

### 12. USB 有线网卡 / 扩展坞不识别（✅ 2026-12-18 第十四轮实机全线毕业）

- **第十一轮实测（2026-12-18）**：接入 VIA Labs USB-C 扩展坞后，`USB3.0 Hub`（`0x2109/0817`，5 Gbps）与 `USB2.0 Hub`（`0x2109/2817`，480 Mbps）均正常枚举；但内置 Realtek RTL8153（`0bda:8153`）所在的 `AppleUSB30HubPort@02240000` 读设备描述符连续 8 次报 `0xe00002ed (transaction error): 0 bytes transferred`。
- **第十二轮 Linux 定位与修复（2026-12-18，`74a2e60`）**：
  - 确认 APPS SMMU `CB[73]` 与 SuperSpeed `Address Device (BSR=0)` 均成功，在 `X1EUsbXhci.cpp` 中修正 `regWrite32` 4 KiB 对齐以清除 `USBCMD.EU3S`、加入 DWC31 `GUCTL1` ParkMode 禁用与 `GSBUSCFG0` 补齐、放宽 32 GB Slot/ERDP 诊断范围。
- **第十三轮 macOS 实测与对照 A/B 破案（2026-12-18）**：
  - **对照实锤（已存 `~/Desktop/usb-round12-diag.txt`）**：① 原口 `usb-host1` 上 `GUCTL1` 已生效（`0x81601808 -> 0x81631808`），但 `AppleUSB30HubPort@02240000` 仍报 `0xe00002ed`；② 换插另一侧 Type-C 口 `usb-host0` 后，`USB2.0 Hub@01100000`（`2109:2817`，480 Mbps）直连枚举成功，但下游**鼠标**（`AppleUSB20HubPort@01110000`）报 `0xe0005000 (pipe stalled) / invalid wMaxPacketSize 0x0000`，**USB 2.0 降级态 RTL8153**（`AppleUSB20HubPort@01140000`）同样报 `0xe00002ed`。彻底排除 RTL8153 芯片、USB 3.0 LPM（U1/U2）与单口 PHY 问题，确认为**所有普通外置 Hub 下游口全灭**。
  - **真根因**：`ioreg` 显示 Root Port（`kPowerStateSuspended = 99%`）及全部 Hub 下游口（`01110000` 98%、`01140000` 91%、`02240000` 91%，`CurrentPowerState = 1`）在 `Address Device` 后全部卡死在挂起态。Root Port 靠 `usbU3GuardianThread` 轮询 `PORTSC` 强行踢回 `U0` 才可用；显示器内置 Hub（`1a86:8091` port 3）此前靠 `X1EUsbTouchDevice::resumePort()`（`X1EUsbXhci.cpp:863-911`）在 `GET_DESCRIPTOR(len=8)` 前清 `PORT_SUSPEND` 才可用，但硬编码限定了 `hasDisplayHub() && speed==1 && port==3 && wLength==8`，导致所有普通 USB 2.0/3.0 Hub 下游设备全部卡死在 `PORT_SUSPEND` / `U3`。
  - **第十四轮 Linux 修复与实机验收（2026-12-18，✅ 全线毕业）**：
    - **代码改动（`tools/stage1-kc/native-usb/X1EUsbXhci.cpp`）**：放开 `X1EUsbXhci::opaque299_226219` 对所有设备统一创建零附加字段的 `X1EUsbTouchDevice`（可通过 `x1e-usb-hub-wake=0` 回退旧行为），在 `GET_DESCRIPTOR (wLength==8 || 18)` 前沿 `IORegistry` 由外向内唤醒最多 4 级 Hub 跳点（USB 2.0 清 `PORT_SUSPEND`、USB 3.0 置 `PORT_LINK_STATE=U0`）；新增 64 KiB 非 root 可读 `debug.x1e_usb_log` sysctl 日志环与 `hub-err` 快照。
    - **实测日志**：`debug.x1e_usb_log` 记录 `hub-wake` 在 USB 3.0 Hub Port 4（`PLS=3 0263.0000 -> 0203.0040 (PLS=0) res=0`, `len=18 -> ret=0 xfer=18`）与 USB 2.0 Hub Port 1（`0107.0000 -> 0103.0004 res=0`, `len=8/18 -> ret=0`）均精准生效，全程零 `0xe00002ed`（`EnumerationFailureCount=0`）。
    - **Realtek RTL8153（`0bda:8153`）**：5 Gbps 枚举，`AppleUSBCDCCompositeDevice` + DriverKit `AppleUserECM` / `AppleUserECMData` 正常匹配生成 `en1`；插网线后自动协商 **`1000baseT <full-duplex>` / `1.00 Gbps`**、通过有线 802.1X EAP-PEAP 与 DHCP，实测 `Ipkts=1204/Ierrs=0`、`Opkts=452/Oerrs=0`、`ping 223.5.5.5` **4/4 零丢包（avg 6.58 ms）**。
    - **Razer Basilisk 鼠标（`1532:0064`）**：经同一扩展坞 USB 2.0 Hub 下游口正常枚举并挂载 `AppleUserUSBHostHIDDevice` / `AppleUserHIDEventDriver`，移动/点击正常。

### 13. USB-C 扩展坞 HDMI 口无信号（暂缓 · 仅放行 4-lane 纯 DP，未启用 2-lane Combo 模式）

- **实测现状（2026-12-18 第十四轮）**：在 VIA Labs USB-C 扩展坞（同时挂载 `USB3.0 Hub` `2109:0817`、`RTL8153` 有线网卡与鼠标）上接入 HDMI 线后外接显示器无反应；`sysctl debug.x1e_typec_status` 显示底层 PD / PMIC GLINK PAN 已正常握手并检测到显示器热插拔：
  - `p2(v=1,o=1,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`（`svid=0xff01` DP Alt Mode、`hpd=1`、`mux=3` USB3+DP 共享、`pin=4` Pin Assignment D / 2-lane DP + USB 3.0）；
  - 但 `debug.x1e_dp0_port = 0`、`debug.x1e_dp0_changes = 0`、`debug.x1e_dp0_status = unprobed`，后台 `x1e-dp0d` 未触发建链（`/var/log/x1e-dp0.log` 为空）。
- **根因（源码定位）**：
  1. `tools/stage1-kc/native-display/X1ETypecDp.h:218-222` 的 `desktopPort()` 硬性限定 `port.mux == 2u && (port.pinAssign == 3u || port.pinAssign == 5u)`（仅放行纯 4-lane DP Pin C/E），直接过滤掉扩展坞的 `mux=3, pin=4`；
  2. 后续 AUX/EDID（`X1ETypecDp.h:2456`）与链路训练（`X1ETypecDp.h:2638`）同样写死了 `p0.mux != 2u` 报错退出。
- **后续如需修复时的注意事项**：
  - `ps8830Encode`、`comboUsb3`、`pinLanes = 2` 等已预留部分 2-lane 逻辑，但不可直接放开 `mux == 3`，否则会干扰同口 USB 3.0（如 `RTL8153` 掉线）：
    1. `qmpComInitDp()`（`X1ETypecDp.h:1957-1989`）会写 `kQmpComResetOvrdCtrl |= 0x3F` 与 `kQmpComSwReset`，在 USB 3.0 活动时会重置公共 Combo PHY；
    2. `qmpDpPhyPowerOn()`（`X1ETypecDp.h:800-862`）同时覆写了 `TXA` 与 `TXB` 两组 lane，Combo 模式下需按正反插方向（`flipped`）仅配置 DP 对应的半边 TX lane；
    3. `releasePortLocked()`（`X1ETypecDp.h:2413-2417`）当前对 `mux >= 3` 跳过 PHY 路由恢复，需一并梳理清理路径；
    4. 2-lane HBR2 有效带宽上限约 8.64 Gbps（不支持 4-lane 专属高刷切换路径）。
- **当前绕行方案与策略（2026-12-18）**：暂不修改；有外接 HDMI/DP 需求时优先使用纯 Type-C 转 HDMI/DP 线或直连显示器（协商 `mux=2, pin=3/5`）插至空闲 Type-C 口，后续按需再补 2-lane Combo 支持。

---

## 四、后续与上游同步常用命令

```bash
# 1. 拉取上游最新代码并同步 main
git fetch upstream
git checkout main
git merge --ff-only upstream/main
git push origin main

# 2. 将 dev 变基到最新上游
git checkout dev
git rebase upstream/main
git push --force-with-lease origin dev
```
