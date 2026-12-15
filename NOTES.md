# Fork 开发记录与改动追踪（`cockyleon/Snapdragon-Hackintosh`）

本文件记录本 fork 相对上游 [`sqlsec/Snapdragon-Hackintosh`](https://github.com/sqlsec/Snapdragon-Hackintosh) 的所有本地改动、验证状态、在线调参方法与后续待办，方便后续同步上游（`rebase` / `merge`）或按模块单独回退与拆分 PR。

- **上游基线**：`upstream/main` @ `3563c00`（2026-12-15）
- **分支约定**：
  - `main`：保持与 `upstream/main` 一致，不直接提交个人实验改动
  - `dev`：基于最新上游的日常开发与实验分支（按模块拆分独立 commit，支持单点 `git revert`）
  - `archive/dev-a28483e`：旧基线（`a28483e`）历史归档分支，完整保留此前的 Wi-Fi 802.1X（`78c1f54`）与电池 PMIC/OCV（`60bc472`）实验提交

---

## 一、当前 `dev` 已提交改动清单与验证状态

> 状态说明：✅ 已实机充分验证 · 🧪 仅宿主机单测通过（待重编 KC 上机验证） · ⏳ 尚未实机验证

| Commit | 模块 | 涉及文件 | 改动摘要 | 当前验证状态 | 独立回退 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `1579127` | CPU 调频（`schedutil`）& 光标去误唤醒 | `tools/stage1-kc/native-display/X1ECpuFreqPolicy.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_cpufreq_policy.cpp` | 新增 Linux 主线风格频率无关调频器 `gov=4`（`1.25 × f_cur × util/1024`、饱和 1 tick 直达 3.42 GHz、PELT 风格 EWMA 衰减、48 ms 降频防抖、120 ms 单集群 1.44 GHz 温和 HID 辅助），完整保留 `gov=3`；修复静止光标刷新误触发 `x1eNoteUserInteraction()` | 🧪 **待重编上机**<br>`test_cpufreq_policy.cpp`（UBSan）`ALL PASSED`；尚未重编 KC 部署实机 | `git revert 1579127` |
| `c2f02f6` | GPU DCVS 轻载降频与输入地板 | `tools/stage1-kc/native-gpu/X1EGpuDcvsPolicy.h`<br>`tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`<br>`tools/stage1-kc/native-gpu/test_gpu_dcvs.cpp` | `swapFloor` 仅在实际抬频时清零 `downCount`；`realComputeBurst` 收紧为 `computeDelta>=4 && busy>=25%` 或 `busy>=55%`；`inputActive` 窗口收敛至 250 ms，轻度输入/动画统一使用 `rtAnimOpp` 地板（负载 ≥30% 立即拉满 1250 MHz） | 🧪 **待重编上机**<br>`test_gpu_dcvs.cpp` / `test_gpu_slumber.cpp` / `test_gpu_route2.cpp`（UBSan）`ALL PASSED`；尚未重编 KC 部署实机 | `git revert c2f02f6` |
| `4592f78` | UEFI 启动参数（均衡功耗/性能） | `config/unixnu.toml` | `macos` / `macos-dp` 默认启用 `x1e-cpufreq=4`、`x1e-gpu-slumber=1`，移除 `x1e-ddr-bw-floor=1`，设置 `x1e-gpu-dcvs-swap-opp=3`（550 MHz）、`x1e-gpu-anim-opp=4`（687 MHz）；全部启动项 `k27-deny-exec` 补充 `/usr/libexec/PerfPowerServices` | ⏳ **待实机验证**<br>独立配置提交，可先通过 `sysctl` 在线微调再决定是否调整默认值 | `git revert 4592f78` |
| `e61e2b9` | EC 风扇读数（I2C5 总线自愈） | `tools/stage1-kc/native-display/X1EYogaEC.h`<br>`tools/stage1-kc/native-display/test_yoga_ec.cpp` | 修正 GENI `kCtrlCancel`（bit 0→bit 2）与 `kIrqCmdCancel/Abort/BusProto/ArbLost/Overrun/FIFO` 位定义，新增 `I2C_STOP_ON_BUS`（opcode=7）释放被 `STOP_STRETCH` 锁住的 EC 总线 + 排空 RX FIFO + 瞬态出错自动重试 1 次，根治 `debug.x1e_ec_fan` 卡死在 `-4`（`irq=0x20000002`） | 🧪 **待重编上机**<br>`test_yoga_ec.cpp`（UBSan）`ALL PASSED`；尚未重编 KC 部署实机 | `git revert e61e2b9` |
| `3985f14` | 自动亮度与原彩显示（TCS3701 / FastRPC / QMI_SNS） | `tools/stage1-kc/native-display/X1EFastRpcCore.{h,c}`<br>`tools/stage1-kc/native-display/X1EFastRpcStd.h`<br>`tools/stage1-kc/native-display/X1ESensors.h`<br>`tools/stage1-kc/native-display/X1EAmbientLight.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_fastrpc_sensors.cpp`<br>`tools/extract-sensors-fw.sh`<br>`tools/macos/check-als.sh` | 修正 `apps_std_fgets` 4 字节偏移错位并补齐 `rewind/ferror/clearerr/fsync/rmdir/ftrunc`；双 1 MiB 槽位按 `ctx` 路由回包并修正 FastRPC 反向监听器握手顺序（`init2 → 并发 next2 → open+register` 持久句柄）；分离 ALS/Color QRTR 端口、`register_updates=true`、按 `STREAM_TYPE` 保留 `ON_CHANGE` 并纯整数融合 lux+CCT/xy；ADSP 上线自动拉起 FastRPC+QMI_SNS 且无锁异步投递 HID；新增提取与诊断工具 | 🧪 **待重编上机**<br>`test_fastrpc_sensors.cpp`（UBSan）与模拟 XNU 严格编译检查均通过；待 Linux 重编 KC 并提取 Windows 传感器 JSON 后上机实测 | `git revert 3985f14` |
| `8314728` | 内置摄像头（CAMSS + OV02C10 + CMIOExtension） | `tools/stage1-kc/native-camera/*`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | 净室实现 Lenovo Yoga Slim 7x 内置 MIPI CSI-2 摄像头完整驱动栈：内核侧 `X1ECamera` IOService（RPMh VRM PM8010/PMIC 供电、GCC/CAMCC Lucid OLE PLL0 + `TITAN_TOP_GDSC`、TLMM 引脚复用、CCI1 I2C 轮询驱动 OV02C10 1928×1092@30fps 2-lane RAW10、CSIPHY4 + CSID_LITE0 + VFE_LITE0 RDI0 + Apps SMMU 8-SID 上下文页表、4 槽共享环形缓冲、惰性启动不干扰引导）；用户态侧 ARM64 SoftISP（`-O3` 实测单核 **7.79 ms/帧 / 128.3 FPS**，含 OBC、GRBG 去马赛克、Grey-World AWB、AE/AGC、CCM、sRGB Gamma、NV12/BGRA）与 macOS `X1ECamera.systemextension`（universal `arm64+arm64e`）及 `x1e-cam-tool` | 🧪 **未实机验证（待重编 KC 上机）**<br>`test_camera_engine.cpp`（UBSan）、`X1ECameraEngine.h` 模拟 IOKit `-Wall -Wextra -Werror` 语法检查、`test_soft_isp.cpp`（UBSan + Oryon 实测）与 macOS universal 构建全部通过；尚未上机实测 | `git revert 8314728` |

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

## 三、历史已知问题与后续待办

### 1. GPU 性能释放偏低 & 90 Hz 动画周期性卡顿（高优先级）

2026-12-14 本机实测基线（macOS 27.3 `26C60`，2944×1840 @ 90 Hz，`NativeAdrenoMetalV2.bundle`，旧内核 `2026-12-14 03:06`）：
- **锁 1250 MHz（OPP=11）理论 vs 实测**：FP32 ALU Metal 1.16 TFLOPS / OpenCL 1.89 TFLOPS（理论 3.84 TFLOPS）；FP16 ALU 1.19 TFLOPS（理论 7.68 TFLOPS）；SGEMM 1024 约 80–97 GFLOPS；
- **90 Hz 拖窗冻结**：即使锁 1250 MHz（单帧 `gpu_wait_us` 中位数 1.9 ms），仍偶发 246–372 ms 整屏冻结，伴随高频 `TLBIALL` 与 Ring 抢占。
- **后续方向**：升级至上游 `506ebee`（GPU v59）+ 本次新 KC 后复测 `tools/perf-suite/ui_smoothness_6layer.py` 与 `sudo sample WindowServer 5 1`，对比是否已缓解。

### 2. XNU 内核缺少 `nullfs`（中优先级）

- **现状（已实测）**：本机 `lsvfs` 仅含 `devfs / routefs / bindfs / lifs / hfs / apfs`，缺少内置 `nullfs`（`config/MASTER.arm64.bcm2837` 源自 iPhoneOS 配置），影响 Gatekeeper App Translocation。
- **计划**：下次完整重编内核（非 `KC_ONLY=1`）时在 `patches/xnu-x1e/` 加入 `options NULLFS` 补丁并重算 `segaddrs.json`。

### 3. 旧归档分支 `archive/dev-a28483e` 中的待移植实验项

- `78c1f54`（Wi-Fi 802.1X 企业网支持）与 `60bc472`（电池 PMIC 异步通知 + OCV 兜底）已完整保留在 `archive/dev-a28483e` 分支；待确认基于 `3563c00`（上游重构了 `X1EBattery.h` / `X1EUcsi.h` 与 Wi-Fi 源码）的新 KC 稳定后，按需单独 `cherry-pick` 并适配单测。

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
