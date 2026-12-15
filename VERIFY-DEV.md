# `dev` 分支（`226d5a9`）本次构建改动记录与六项特性逐项验收清单

> 构建时间：2026-12-15  
> 内核分支：`origin/dev` @ `226d5a9`  
> 启动菜单：单个 `macOS 27` 启动项（`config/unixnu.toml` `args` 长度 **307 / 1023 字节**）

---

## 零、本次在 Linux 侧完成的构建与配置改动记录

### 1. 本机保留与顺手修复
- 保留本机 `tools/stage1-kc/build-kc-x1e.sh`（`IONET_DIR` 与 `--display-gamut sRGB`）、`tools/build-unixnu-efi.sh` 与三系统 `config/unixnu.toml`、`tools/stage1-kc/native-display/X1EGopDisplay.cpp`（`&BGA` 修复）。
- 修复 `tools/stage1-kc/native-camera/X1ECameraEngine.h`（第 723、1237、1261 行）在 XNU Clang 下 `kIODirectionInOut | kIOMemory...` 触发 `-Werror,-Wdeprecated-anon-enum-enum-conversion` 的编译报错（补齐 `static_cast<IOOptionBits>(...)`）。
- 发现并记录 **DarwinBoot `args` 硬上限**：`DarwinBoot.c` 中 `CommandLine[1024]` 上限为 **1023 字节**，超长会直接 `EFI_BAD_BUFFER_SIZE` 拒绝启动（连跑码都进不去）。

### 2. 日常稳态开关已内置为 kext 默认值（`unixnu.toml` 从 1006 字节精简至 307 字节）
以下日常必开且已长期验证稳定的开关已写入原生 kext 默认值（**全部仍支持通过 boot-arg 临时覆盖**，如遇 bug 可单独传 `=0` 或指定值）：

| 模块 | 涉及文件 | 已内置为默认值的开关 |
| :--- | :--- | :--- |
| 显示与平台 | `native-display/X1EGopDisplay.cpp`<br>`native-display/X1ECpuMetal.cpp` | `x1e-native-metal=1`、`x1e-fb-bgra=1`、`x1e-dpu-irq=2`、`x1e-dpu-flip=2`、`x1e-dpu-90hz=2`、`x1e-scale=1`、`x1e-ext=2`、`x1e-dp-auto=3`、`x1e-typec-pan=3`、`x1e-backlight=1`、`x1e-dpu-pcc=1`、`x1e-batt=1`、`x1e-qrtr-probe=1`、`x1e-cpufreq=3`、`x1e-memlat=1` |
| GPU | `native-gpu/X1EAdrenoCp.cpp`<br>`native-gpu/X1EAdrenoGmu.cpp`<br>`native-gpu/X1EAdrenoService.cpp` | `x1e-gpu-irq=1`、`x1e-gpu-dcvs=1`、`x1e-gpu-preempt=3`、`x1e-gpu-cboost=11`、`x1e-gpu-va-gib=7`、`x1e-gpu-actlr=0x303` |
| Wi-Fi / AWDL / 蓝牙 | `native-wifi/X1EApple80211.cpp`<br>`native-wifi/X1EWifiAwdl.cpp`<br>`native-display/X1EEthernet.cpp`<br>`native-bt/X1EBluetooth.cpp` | `x1e-wifi-aj=0`、`x1e-awdl=1`、`x1e-awdl-dp=4`、`x1e-bt=4`（其余 `wifi-irq` / `bt-irq` / `bt-vsc-shim` / `bt-lemask` / `bt-coex` 原先默认即为 `1`） |
| 输入与 USB | `native-input/SnapI2CHID.cpp`<br>`native-input/SnapI2CHID/keyboard.cpp`<br>`native-input/SnapI2CHID/publish.cpp`<br>`native-usb/X1EUsbXhci.cpp` | `x1e-hid-irq=2`、`x1e-backlight=1`、`x1e-touch-native=2`、`x1e-ets=1` |

精简后当前 `config/unixnu.toml` 的单条 `macOS 27` 启动参数：
```toml
args = "-v vc-text=1 cpus=12 sheng-smp=1 rootauth=0 amfi_get_out_of_my_way=1 lp-sip0=2050 droidvm-display-hz=90 droidvm-timebase-hz=24000000 ca-free-wakeup=1 ca-triple-buffer=1 x1e-panic-wait=25 k27-deny-exec=/usr/libexec/mobileactivationd,/usr/libexec/ospredictiond,/usr/libexec/dasd,/usr/libexec/PerfPowerServices"
```

### 3. 未验证特性均未持久化（默认保持关闭/旧稳态）
- **CPU 调频**：保持默认 `x1e-cpufreq=3`（未持久化 `gov=4`）
- **GPU Slumber / 轻载地板**：保持默认 `x1e-gpu-slumber=0`、`x1e-ddr-bw-floor=1`、`x1e-gpu-dcvs-swap-opp=6`、`x1e-gpu-anim-opp=10`
- **自动亮度自动拉起**：默认改为 `x1e-als-auto=0`
- **内核原生合盖息屏**：默认改为 `x1e-clamshell=0`
- **内置摄像头**：`X1ECamera` 保持惰性初始化（不写 `debug.x1e_cam_ctrl` 不触碰任何硬件 MMIO）

### 4. 已预装的配套文件
- 已从 Windows 分区（`/dev/nvme0n1p3`）提取 `sns_reg_config` + 60 个传感器 JSON（含 `8380_crd_tcs3408_0.json`、`8380_idp_tcs3408_0.json`）与 `json.lst`，并直接安装到 macOS 固件目录：
  `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/`（`root:wheel`，`755`/`644`），进 macOS 后无需再手动拷贝。

---

## 一、进 macOS 后按风险从低到高逐项验收

> 重启进入 UniXNU 菜单选择 **`macOS 27`**（默认项）。

### ① EC 风扇读数 — GENI I2C5 总线自愈（`e61e2b9`）

```bash
sysctl debug.x1e_ec_fan debug.x1e_tsens
sleep 2 && sysctl debug.x1e_ec_fan debug.x1e_tsens
```

- **预期结果**：返回正常转速（RPM），不再卡死在 `-4`（`irq=0x20000002`），连续读取稳定。

---

### ② CPU `schedutil` 调频器 + 静止光标去误唤醒（`1579127`）

```bash
# 1. 记录旧策略 gov=3 空闲基线（手离开触控板/鼠标 5 秒）
sleep 5 && sysctl debug.x1e_cpufreq_gov debug.x1e_cpufreq_clusters debug.x1e_tsens debug.x1e_ec_fan

# 2. 切换至新策略 schedutil (gov=4) 对比
sudo sysctl -w debug.x1e_cpufreq_gov=4
sleep 5 && sysctl debug.x1e_cpufreq_gov debug.x1e_cpufreq_clusters debug.x1e_tsens debug.x1e_ec_fan
```

- **预期结果**：静止不动鼠标时三集群回落至低频，不再被静止光标反复顶起；打开网页/拖窗响应不卡顿。
- **在线回退**：`sudo sysctl -w debug.x1e_cpufreq_gov=3`

---

### ③ GPU 轻载 DCVS 降频 & GMU Slumber（`c2f02f6` + `4592f78`）

```bash
# 启用均衡功耗参数（解除 ddr-bw-floor 对 Slumber 的阻断）
sudo sysctl -w debug.x1e_ddr_bw_floor=0 debug.x1e_gpu_dcvs_swap_opp=3 debug.x1e_gpu_anim_opp=4 debug.x1e_gpu_slumber=1

# 空闲 5 秒观察 Slumber 计数与温度/风扇
sleep 5 && sysctl debug.x1e_gpu_slumber_stats debug.x1e_tsens debug.x1e_ec_fan
```

- **预期结果**：桌面空闲时 `x1e_gpu_slumber_stats` 休眠计数持续递增，温度与风扇转速明显回落；90 Hz 拖动 Safari/Finder 毛玻璃窗口无卡顿掉帧。
- **在线微调 / 回退**：
  - 90 Hz 动效想更充裕：`sudo sysctl -w debug.x1e_gpu_anim_opp=6 debug.x1e_gpu_dcvs_swap_opp=4`
  - 恢复原状：`sudo sysctl -w debug.x1e_gpu_slumber=0 debug.x1e_ddr_bw_floor=1 debug.x1e_gpu_dcvs_swap_opp=6 debug.x1e_gpu_anim_opp=10`

---

### ④ 标准苹果合盖息屏与开盖亮屏（`0b98456`）

```bash
sudo sysctl -w debug.x1e_clamshell=1
ioreg -r -c IOPMrootDomain -d 1 | grep -E "AppleClamshell|SleepDisabled"
sysctl debug.x1e_clamshell debug.x1e_lid_open
```

- **预期结果**：
  1. `IOPMrootDomain` 出现 `"AppleClamshellState" = No`；
  2. 合盖后由 `powerd`/`WindowServer` 原生关闭内置 OLED（纯黑 0 nit），轻触键盘/触控板/触屏不再误唤醒；
  3. 掀盖立即恢复原亮度并亮屏（如之前装了用户态 `x1e-lidd`，检测到原生 `AppleClamshellState` 会自动让权）。
- **在线回退**：`sudo sysctl -w debug.x1e_clamshell=0`

---

### ⑤ 自动亮度与原彩显示 — AMS TCS3701 / FastRPC / QMI_SNS（`3985f14`）

> 传感器配置已预装在 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/`，可直接运行：

```bash
ls /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors | head -n 10
sudo sysctl -w debug.x1e_als_auto=1 debug.x1e_fastrpc_start=1
sleep 2 && sudo sysctl -w debug.x1e_sns_probe=1
sysctl debug.x1e_fastrpc_status debug.x1e_sns_status debug.x1e_als_status

# 遮挡或用手电筒照射屏幕顶部摄像头旁光线传感器，观察 15 秒
bash tools/macos/check-als.sh --watch 15
```

- **预期结果**：
  - `debug.x1e_fastrpc_status`：`st=5 run=1 open=1 reg=1 ok>0`
  - `debug.x1e_sns_status`：`als=1 color=1 alsEv>0`
  - `debug.x1e_als_status`：`src=tcs3701_hw reports>0`
  - 遮挡/强光照射时 `lux`、`CoreBrightness AggregatedLux` 与背光亮度联动变化。

---

### ⑥ 内置摄像头 — OV02C10 + CAMSS + SoftISP（`8314728`，建议最后测）

> 先确认机身右侧物理摄像头隐私开关处于**开启**状态。

#### 1. 逐级验证内核硬件链路（每步先看 status 再进下一步）
```bash
# Stage 9: 只读探查 cmd-db 供电轨 / GCC / TLMM（零写操作）
sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status

# Stage 1: RPMh 供电 + GCC/CAMCC PLL0 + TITAN_TOP_GDSC + TLMM
sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status

# Stage 2: CCI1 初始化 + 读 OV02C10 Chip ID（期望 0x560243）
sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status

# Stage 3: Apps SMMU + CSIPHY4 + CSID_LITE0 + VFE_LITE0 RDI0
sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status

# Stage 4/5: 启动实时取流（4=实拍，5=传感器硬件彩条），观察 frames/pkts 递增
sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 1 && sysctl debug.x1e_cam_status

# 停止并安全断电
sudo sysctl -w debug.x1e_cam_ctrl=0
```

#### 2. 内核链路通过后，构建并验收用户态扩展与抓帧工具
```bash
bash tools/stage1-kc/native-camera/userspace/build-camera-macos.sh
sudo bash tools/stage1-kc/native-camera/userspace/install-camera-macos.sh
x1e-cam-tool --list --probe
x1e-cam-tool --capture /tmp/cam-live.ppm --frames 15
```

---

## 二、2026-12-15 实机验收结果与待回 Linux 修改清单

> 实机环境：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（25.5.0），接交流电源（80% 电量），90 Hz，`dev` @ `226d5a9`。

### 1. 六项验收结果总览

| 序号 | 特性 | 实机结论 | 关键实测证据 |
| :---: | :--- | :---: | :--- |
| ① | EC 风扇读数（`e61e2b9`） | **✅ 通过** | 连续多次读取及压测全程稳定返回 `2785 ~ 4211 RPM`（`rc=0`），无 `-4`（`irq=0x20000002`）卡死；`debug.x1e_tsens` 全程 `valid=1` |
| ② | CPU `schedutil`（`gov=4`，`1579127`） | **✅ 通过（含 A/B 性能测试）** | 空载三集群回落至 `710.4 MHz`（温度 `55.5°C → 46.4°C`，风扇 `3800 → 2785 RPM`）；单核突刺 `t+160ms` `c0` 达 `3417.6 MHz`，12 核突刺 `t+183ms` 三集群满频 `3417.6 MHz`（`thr=0`）。同环境 Geekbench 7 CPU A/B 实测无性能衰减（见下表） |
| ③ | GPU 轻载 DCVS & GMU Slumber（`c2f02f6` + `4592f78`） | **✅ DCVS 通过 / ⏳ Slumber 待息屏复测** | 静止桌面稳定在 `687 MHz`（`anim_opp=4`），操作/负载立即拉满 `1250 MHz`；同环境 GPU 微基准与旧策略持平。前台开着 Electron 动画时（~200 submits/s）`entries=0` 属正常，待无前台刷帧或合盖息屏修复后复测 `entries > 0` |
| ④ | 标准苹果合盖息屏（`0b98456`） | **❌ 未通过（已定位根因）** | `IOPMrootDomain` 已注册 `AppleClamshellState=No`，但完全合盖 10 秒全程 `debug.x1e_lid_open` 始终为 `1`，无 `Clamshell closed` 事件。根因：Yoga Slim 7x 主板 **GPIO 71 与 GPIO 92 物理短接**，UEFI 默认把 GPIO 71（`0x0F147000`）设为 `output-high` 强拉高，屏蔽了 GPIO 92 的霍尔信号 |
| ⑤ | 自动亮度与原彩显示（`3985f14`） | **⚠️ 传输链路通过，配置解析未起（已定位根因）** | FastRPC + APPS SMMU CB=70 + `apps_std` 全通（`st=5 run=1 open=1 reg=1 smmu=1 cb=70 tx=117 rx=116 calls=112 ok=10 err=0`），QMI_SNS 正常（`req=192 respOk=192 suidEv=192`）；但 ADSP 读完 `sns_reg_config` 后停止（`wr=0 ram=0`, `registry:0, als=0`）。根因：当前 `/private/var/firmware/.../sensors/sns_reg_config` 是 Windows 持久化 JSON 缓存，非 Qualcomm ADSP 所需的文本指令型 `sns_reg_config` |
| ⑥ | 内置摄像头（`8314728`） | **⚠️ Stage 9/1 通过，Stage 2 超时 `-203`** | Stage 9 只读探查全通过（`db=1 railsFound=0x1f mxc=0x300a0 mmcx=0x30080`）；Stage 1 上电与时钟全通过（`rails=0x1f/0x1f pll0=0xe0000005 gdsc=0xf822f800`）；Stage 2 CCI1 复位通过，但读写 OV02C10 报 `rc=-203`（100 ms 队列超时，非 NACK `-201`），且拨动右侧物理隐私开关两侧均复现 |
| ⑦ | 隔空投送 / AWDL（加测） | **⚠️ 驱动层通，`dp_mode=4` 在 2.4 GHz 共存失效** | `en0` 连 2.4 GHz（信道 11）时默认 `x1e-awdl-dp=4` 出现 `peers=0 / ud_ok=0 / TCP 8770 SYN 0/9` 搜不到人；在线切 `debug.x1e_wifi_awdl_dp_mode=0` 立刻恢复（`peers=16`, `ud_ok=1381`, `rx=12785`，`ping6` 真 MacBook 4/4 零丢包，且与周围设备成功建 TLS 1.3）。另实测确认：同 Apple ID 顶部“我的设备”因苹果服务端对 ARM64 SEP BAA 返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported` 导致 IDS 停用（非驱动问题） |

### 2. 同环境 A/B 性能实测记录（相同前台：Electron/Antigravity + WindowServer + X1EHud）

| 指标 | 旧策略（`gov=3`, `ddr_bw_floor=1`, `swap=6`, `anim=10`, `slumber=0`） | 新策略（`gov=4`, `ddr_bw_floor=0`, `swap=3`, `anim=4`, `slumber=1`） | 对比结论 |
| :--- | ---: | ---: | :--- |
| Geekbench 7 CPU 单核 | 2,073 | 2,045 | -1.35%（误差内） |
| Geekbench 7 CPU 多核 | 13,459 | **13,775** | **+2.35%**（起跑温度更低，多核略优） |
| Geekbench 7 GPU Metal | — | 18,919 | 0 reset / 0 错误（前台 Electron 占用约 10% 底噪） |
| GPU `BENCH_BW_VEC4` | 66.4 ~ 72.6 GB/s | 63.4 ~ 71.7 GB/s | 持平 |
| GPU `BENCH_SGEMM_1024` | 95.1 ~ 95.7 GFLOPS | 94.1 ~ 95.3 GFLOPS | 持平（-0.7%） |
| GPU `BENCH_ALU_FP32 / FP16` | 1.06~1.12 / 1.15~1.19 TFLOPS | 1.09~1.15 / 1.15~1.20 TFLOPS | 持平略优 |
| GPU `BENCH_BLUR3K_6PASS` p50 | 1.16 ~ 1.18 ms | 1.17 ~ 1.19 ms | 一致 |
| `BENCH_SUBMIT_SYNC_100`（<16ms 短突发） | 5.5 ~ 7.8 ms | 10.2 ~ 14.8 ms（`ddr_bw_floor=1` 时 7.3 ~ 9.1 ms） | 16 ms 轮询内冷起跑微差 |
| 空载温度 / 风扇转速 | 55.5°C / 3,800 RPM | **44.8 ~ 46.4°C / 2,785 RPM** | **降 ~9°C / 降 ~1,000 RPM** |

### 3. 回 Linux 必改清单（按优先级）

1. **【新发现 Bug】`x1e-gpu-preempt=3` 导致 Electron/Antigravity 打字狂闪，但关闭 `preempt=0` 会导致多 App 启动严重卡顿**
   - **现象与实测对比**：
     - `preempt=3` 时桌面合成极顺滑（`X1EPresentLatch` >33 ms 掉帧 `t3+=9`, `gpuskip=3`），但 Electron/Antigravity 打字高频局部重绘时狂闪；
     - 在线改 `debug.x1e_gpu_preempt=0` 后打字闪烁**立刻消失**，但同时打开 4 个 App 时出现明显卡顿，遥测实锤 **`t3+` 从 `9` 暴涨至 `2,341`（260 倍），`gpuskip` 从 `3` 暴涨至 `356`（118 倍）**（4 个 App 初始化渲染与 WindowServer 堵在同一条 Ring 0）。
   - **根因**：`X1EAdrenoPreempt.h` 中 `mode=3` 将 WindowServer 单独放 Ring 0、普通 App 放 Ring 1，缺少跨环 IOSurface 栅栏同步导致提前合成未完成帧。
   - **Linux 修改建议**：**不要**永久关成 `preempt=0`；优先在 `X1EAdrenoCp.cpp` 排查并补齐跨环 IOSurface 同步（或先实测 `mode=1` / `mode=2` 折中方案），同时兼顾多 App 不卡顿与 Electron 不闪烁。
2. **【④ 合盖息屏修复】`X1EGopDisplay.cpp` 初始化霍尔传感器时解除 GPIO 71 拉高**
   - 参照上游 `x1e80100-lenovo-yoga-slim7x.dts` 的 `hall_int_n_default`：映射 **TLMM GPIO 71（`0x0F147000`）**，配置 `func=0`、`bias-pull-up`、`output-disable`（清零 `GPIO_OE` bit 9）；同时将 **TLMM GPIO 92（`0x0F15C000`）** 配置为 `func=0`、`bias-disable`、`output-disable`。
3. **【⑤ 自动亮度修复】修正 `sns_reg_config` 格式（`extract-sensors-fw.sh` / `X1EFastRpcStd.h`）**
   - 禁止把 Windows 持久化 JSON 缓存（以 `{` 开头）当作 `/vendor/etc/sensors/sns_reg_config`；提供标准文本指令型 `sns_reg_config` 指向 `/vendor/etc/sensors/config` 与 `/mnt/vendor/persist/sensors/registry/registry`，让 ADSP 扫描加载 60 个传感器 JSON 并拉起 `sns_registry` / `ambient_light` / `color`。
4. **【⑥ 摄像头 Stage 2 修复】排查 CCI1 `rc=-203` 超时（`X1ECameraRegs.h` / `X1ECameraEngine.h`）**
   - 对照 Linux 主线 `pinctrl-x1e80100.c` 核实 GPIO 100（`cam_aon`）与 GPIO 235/236（`aon_cci_i2c_sda3/scl3`）的精确 TLMM `func` 编号与 AON CCI 路由/时钟；
   - 在 `cciRunQueueLocked` 超时分支补充输出 `cciHwVer`、`irqStatus0`、`curWordCnt`、`tlmmSda/Scl` cfg/in 电平及 `camccCci1Cbcr` 便于下轮一针见血。
5. **【新发现 Bug】2.4 GHz Wi-Fi 共存下 `x1e-awdl-dp=4` 导致 AirDrop 搜不到人（`Ath12kWifi-x1e-overlay.patch` / `X1EWifiAwdl.cpp`）**
   - **现象**：`en0` 处于 2.4 GHz 信道 11（`coex2g=1`, `ch6_active=1`）时，内置默认 `x1e-awdl-dp=4` 下 `awdl0` 虽然 mDNS 能发现设备，但 `hwdp: active=0 peers=0`，单播 `TCP 8770 SYN` 全部无回包（`ud_ok=0`, `tx_drop=389`）；在线切 `sudo sysctl -w debug.x1e_wifi_awdl_dp_mode=0` 后立刻恢复满血（`peers=16`, `ud_ok=1381`, `ping6` 真 MacBook 4/4 零丢包，多路 TLS 1.3 握手成功）。
   - **Linux 修改建议**：在 `Ath12kWifi-x1e-overlay.patch` 排查 `dp_mode=4` 在 `coex2g=1`（2.4 GHz STA 关联）时为何未回退 offchan / `peers=0`，或在检测到 `en0` 关联 2.4 GHz 时自动回退 `dp_mode=0`（5 GHz STA 再启用 `dp_mode=4`）。
6. **【新需求】电池充电上限软件控制（解除 80% 锁定，`X1EBattery.h` / `X1EGopDisplay.cpp`）**
   - **背景**：Yoga Slim 7x 无 BIOS/Lenovo Vantage 养护开关，Windows 智能充电或 Linux `qcom_battmgr` 写入 ADSP/PMIC 的 80% 上限会跨三系统持久化保留（实测 `X1EBattery` 停在 `pct=80% ext=1 chg=0 mA=0`）。
   - **Linux 侧立即可查**：`ls /sys/class/power_supply/qcom-battmgr-bat/charge_*`，若存在 `charge_control_end_threshold` 可直接写 `100` 解除。
   - **macOS 驱动实现**：对照 Linux 主线 `drivers/power/supply/qcom_battmgr.c` 的 `qcom_battmgr_set_charge_control()`（PMIC GLINK `owner=0x800a`, `opcode=0x48` `BATTMGR_CHG_CTRL_LIMIT_REQ`，字段 `enable / target_soc / delta_soc`），在 `X1EBattery.h` 补发充电控制消息并暴露 `debug.x1e_batt_limit` sysctl（`100`/`0` 解除限制充满，`80` 开启养护模式）。
7. **【性能释放优化】解决 `gov=4` 起手爬频慢（710 MHz 低频泥潭）与多 App 冷启动发沉（`X1ECpuFreqPolicy.h` / `X1EGopDisplay.cpp` / `X1EAdrenoGmu.cpp`）**
   - **实测痛点**：虽然 `gov=4` 长时 Geekbench 跑分与 `gov=3` 持平，但毫秒级短突发慢一倍（`BENCH_SUBMIT_SYNC_100` `5.5~7.8 ms` → `10.2~14.8 ms`），同时打开多个 App 时空簇（如 `c2=710 MHz`）起手发沉。
   - **根因**：① kext 16 ms 事后轮询天生慢于真 Linux/Windows/Apple CLPC 的调度器事前唤醒；② 710 MHz 低频下周期中途进来的 50% 负载按 `1.25 * 710 * 0.5 = 443 MHz` 原地不动，`nearSaturate` 仅 1.5x；③ `inputFloor` 仅给 `c0` 单簇 1.44 GHz，`c1/c2` 吃不到；④ `ddr_bw_floor=0` 放掉了短突发 DDR 带宽预拉升。
   - **Linux 修改建议**：
     - 破掉 710 MHz 低频泥潭：`curKhz <= 1.44 GHz` 时单核占空比 `>= 45%` 直接跳 `>= 2.4 GHz`，`saturateJumpUtil` 由 `90%` 降至 `70%`，`nearSaturate` 倍率由 `1.5x` 提至 `2.0x`；
     - 活跃期 `x1eCpuGovTick` 轮询由 `16 ms` 缩至 `4~8 ms`（全空载再放宽至 `16~32 ms`）；
     - `inputFloor` 提升至 `2.1~2.4 GHz` 且覆盖当前有负载的簇（不止 `c0`）；
     - 拆分 `ddr_bw_floor`：重负载/交互期间保持 DDR 高带宽投票，仅真正空载时释放 `minBwIdx=0` 以允许 GMU Slumber；
     - 远期终极方案：在 `patches/xnu-x1e/` 调度器唤醒路径挂接轻量回调，实现真事件驱动 `schedutil`（<0.5 ms 响应）。
8. **【稳态持久化建议】**
   - ① EC 风扇（已生效）、② `x1e-cpufreq=4`（待完成第 7 项起手爬频优化后持久化）、③ GPU DCVS（`swap_opp=3`, `anim_opp=4`, `slumber=1`）已实机确认降温降噪显著。

---

## 三、排错拉取内核日志

- 如后续测试触发卡死或异常，长按电源键回 Linux 后拉取内核环形日志：
  ```bash
  sudo ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh
  ```

---

## 四、2026-12-15 第二轮全量修复完成（`4653942`）— 进 macOS 逐项验收清单

> 本轮新 KC 已集成全部 8 项修复（提交 `1587e8a`、`821e43b`、`1698ca7`、`824e38f`、`4653942`），并默认开启 `x1e-cpufreq=4`、`x1e-gpu-slumber=1`、`x1e-gpu-dcvs-swap-opp=3`、`x1e-gpu-anim-opp=4`、`x1e-ddr-bw-floor=1`（活跃保带宽/空载放行 Slumber）、`x1e-gpu-xring-sync=1`；`x1e-clamshell` 与 `x1e-als-auto` 默认保持 `0` 以便逐项安全测试。

### 测项 ①：GPU 抢占跨环同步（`1587e8a`）— 既不闪也不卡
```bash
# 1. 确认默认 preempt=3 且跨环同步已开
sysctl debug.x1e_gpu_preempt debug.x1e_gpu_xring_sync debug.x1e_gpu_xring_stats

# 2. 在 Electron / Antigravity 中快速连续打字 15 秒，确认画面无闪烁，同时观察统计计数增长
sysctl debug.x1e_gpu_xring_stats

# 3. 同时冷启动 4 个 App，确认 WindowServer 依然顺滑无卡顿
# （可选 A/B 对比：sudo sysctl -w debug.x1e_gpu_xring_sync=0 看是否立刻复现闪烁，再改回 1）
```

### 测项 ②：合盖息屏与开盖亮屏（`4653942`）— GPIO 71 解除拉高
```bash
# 1. 先不开 clamshell，仅检查 GPIO 71/92 读数是否已响应合盖（合盖 3 秒再掀开看是否出现 0）
for i in $(seq 1 10); do sysctl -n debug.x1e_lid_open; sleep 1; done

# 2. 确认合盖会变成 0 后，开启原生标准苹果合盖息屏测试
sudo sysctl -w debug.x1e_clamshell=1
ioreg -r -c IOPMrootDomain -d 1 | grep -E "AppleClamshell|SleepDisabled"
# 合盖应立即黑屏（0 nit）且轻触键鼠/触屏不误唤醒，开盖立即亮屏
# （若想回退：sudo sysctl -w debug.x1e_clamshell=0）
```

### 测项 ③：自动亮度与原彩显示（`821e43b`）— 指令型 `sns_reg_config`
```bash
# 1. 确认 sns_reg_config 已是文本指令格式（非 '{' 开头）
head -n 5 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors/sns_reg_config

# 2. 拉起 FastRPC + QMI_SNS 并验收
sudo sysctl -w debug.x1e_als_auto=1 debug.x1e_fastrpc_start=1
sleep 3 && sudo sysctl -w debug.x1e_sns_probe=1
sysctl debug.x1e_fastrpc_status debug.x1e_sns_status debug.x1e_als_status
bash tools/macos/check-als.sh --watch 15
```
- **预期**：`x1e_fastrpc_status` 出现 `wr>0 ram>0`，`x1e_sns_status` 出现 `registry:1 als=1 color=1 alsEv>0`，`x1e_als_status` 显示 `src=tcs3701_hw reports>0` 且遮挡/强光照射时 `lux` 与背光联动。

### 测项 ④：内置摄像头 OV02C10（`1698ca7`）— 真实供电轨 `ldom3/ldob7/ldom1`
```bash
# 先确认机身右侧物理摄像头隐私开关处于开启位置
sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status
# 期望 stage2 OK cciVer=... OV02C10 chipId=0x560243（若仍失败，detail 会直接打印 SDA/SCL 电平与 CCI 寄存器）
sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 1 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=0
```

### 测项 ⑤：2.4 GHz Wi-Fi 共存下 AirDrop / AWDL（`824e38f`）
```bash
# 在 en0 连接 2.4 GHz Wi-Fi 时保持默认 dp_mode=4（无需手动切 0）
sysctl debug.x1e_wifi_awdl_dp_mode debug.x1e_wifi_awdl_mtu debug.x1e_wifi_awdl_stats
# 预期：awdl0 MTU 自动切至 1452，打开隔空投送（所有人）能直接搜到周边 Mac/iPhone 且单播正常
```

### 测项 ⑥：电池充电上限软件控制（`4653942`）
```bash
# 查看当前电池状态与上限
ioreg -r -c XnuDisplay -d 1 | grep X1EBattery
sysctl debug.x1e_batt_limit

# 解除 80% 限制充至 100%（先试 100，若不充再试 0）
sudo sysctl -w debug.x1e_batt_limit=100
sleep 3 && ioreg -r -c XnuDisplay -d 1 | grep X1EBattery

# 如需重新开启 80% 养护模式：
# sudo sysctl -w debug.x1e_batt_limit=80
```

### 测项 ⑦ & ⑧：`gov=4` 起手爬频、拆分 DDR 带宽与 GMU Slumber（`4653942`）
```bash
# 1. 确认默认参数已生效
sysctl debug.x1e_cpufreq_gov debug.x1e_gpu_slumber debug.x1e_ddr_bw_floor debug.x1e_gpu_dcvs_swap_opp debug.x1e_gpu_anim_opp

# 2. 空载温度/频率检查（静止 5 秒应回落 710.4 MHz，合盖息屏或关闭前台动画窗口后观察 Slumber entries > 0）
sleep 5 && sysctl debug.x1e_cpufreq_clusters debug.x1e_gpu_slumber_stats debug.x1e_tsens debug.x1e_ec_fan

# 3. 体感与短突发复测：同时打开多个 App 检查冷启动顺滑度，并复测 BENCH_SUBMIT_SYNC_100（预期回到 ~5.5-8 ms 档位）
```

### 测项 ⑨：AirDrop `SameAccount` 无损脚本与运行时 Hook（情况 A）
> 详细说明见 `tools/macos/README-airdrop-fix.md`（全程不碰 `/System`，不影响 macOS 升级，随时 `hook-off` / `uninstall` 一键还原）。
```bash
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/macos"

# 1. 基线状态 + 开启「所有人」7 分钟保活（零注入）
./x1e-airdrop-fix.sh status
./x1e-airdrop-fix.sh keepalive-on

# 2. 只读观察模式：自动扫描 macOS 27 sharingd 的 SameAccount/isMe selector 并记录实测调用
./x1e-airdrop-fix.sh hook-on observe
# 尝试互发 AirDrop 后导出诊断报告（含 discovered-selectors.txt 与 hook.log）
./x1e-airdrop-fix.sh diagnose --minutes 10

# 3. 切换主动绕过模式实测（若需单点微调，编辑 ~/Library/Application Support/x1e-airdrop/hook.conf 后跑 hook-on custom）
./x1e-airdrop-fix.sh hook-on bypass

# 4. 升级前或还原原版 sharingd：
# ./x1e-airdrop-fix.sh hook-off
# ./x1e-airdrop-fix.sh uninstall
```
