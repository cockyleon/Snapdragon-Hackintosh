# `dev` 分支（`226d5a9`）本次构建改动记录与六项特性逐项验收清单

> **睡眠阶段 1 醒后 Wi-Fi 修复实机通过；阶段 2 卡死并转入长线修复（2026-12-19）** KC `58cf901e337c` 阶段 1 复测通过（`count=1 aborts=0 last_reason=clients(7) missing=0`，GPU 零下电，醒后命中幂等短路 `already on, state 6; keeping link`，`en0` IP 全程未变、无 20 秒卡顿，外设人工确认全部正常）；随后阶段 2（TLMM GPIO）在进入 `x1e_s2idle_enter(2)` 之前即卡死在 `WillSleep` 驱动协调器并触发 `Sleep/Wake hang detected @IOPMrootDomain.cpp:13536` panic。**本项停测，列为长线修复项，暂不继续跟进。** 详见[第三十二节阶段 1 复测结果](#s2idle-58cf901e337c-result)与[第三十三节阶段 2 卡死分析与长线修复](#s2idle-58cf901e337c-stage2-result)。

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

---

## 五、2026-12-15 第二轮（`4653942`）实机验收结果与回 Linux 精确修复清单

> 实机环境：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（25.5.0 / 26C60），接交流电源，90 Hz，5 GHz Wi-Fi（信道 153 / `5765 MHz`, 80 MHz），`dev` @ `4653942`。

### 1. 九项验收结果总览

| 序号 | 特性 | 实机结论 | 关键实测证据与定位 |
| :---: | :--- | :---: | :--- |
| ① | GPU 抢占跨环同步（`1587e8a`） | **❌ 未止闪（`preempt=1` 可绕过）** | `preempt=3` 下累计 `r0=104843 r1=78246 trig=33740`，`debug.x1e_gpu_xring_stats` 记录 `rPages=1720932 wPages=152998`，但 **`raw=0 war=0 waw=0 unman=0 to=0 waitUs=0` 零命中**，Antigravity/Electron 打字仍闪；在线切 `debug.x1e_gpu_preempt=1` 后立刻不闪（前景 App 与 WindowServer 同跑 Ring 0，`r1` 不再增长） |
| ② | 合盖 GPIO 71 修复 & 原生 Clamshell（`4653942`） | **✅ 霍尔修复通过 / ⚠️ `clamshell=1` 待完善** | 1) GPIO 71 解除拉高**完全生效**：`debug.x1e_lid_open` 合盖准确 `1→0`、开盖 `0→1`；默认 `clamshell=0` 时 `x1e-lidd` 正常调用 `pmset displaysleepnow` 实现合盖纯黑息屏/开盖亮屏；<br>2) 开启 `debug.x1e_clamshell=1` 后，内核注册 `AppleClamshellState`，`x1e-lidd` 自动让权（`yielding`），但在接 AC 电源 + `displaysleep=0` + `powerd/timed/apsd` 持有睡眠阻止断言下，`IOPMrootDomain` 收到 `kIOPMClamshellClosed` 并未熄灭屏幕；<br>3) 切回 `debug.x1e_clamshell=0` 后，`IOPMrootDomain` 在本轮开机内仍持久保留 `AppleClamshellState=No`，导致 `x1e-lidd` 持续误判内核活跃而保持 `yielding` |
| ③ | 自动亮度与原彩（`821e43b`） | **⚠️ 传输全通，配置解析仍失败** | 已确认 `/private/var/firmware/.../sensors/sns_reg_config` 为 12 行文本指令格式（`version=1` / `file=hw_platform=...` / `file=input=json.lst` / `dir=config=...`），但 `dmesg` 实锤 ADSP 连续重试 **10 次**，每次仅执行 `m=31 stat` → `m=19 fopen_with_env` → **1 次 `fread`** → `fclose` 即放弃（`calls=42 ok=10 miss=1 wr=0 ram=0`），从未访问 `/sys/devices/soc0/*` 或 `json.lst`，`seen=[registry:0,ambient_light:0,color:0]` |
| ④ | 内置摄像头 OV02C10（`1698ca7`） | **⚠️ Stage 9/1 通过，Stage 2 根因已锁定** | Stage 9（`railsFound=0x1f`，注：日志标签仍打印旧名 `l4m/l7m/l2m`）与 Stage 1（`rails=0x1f/0x1f pll0=0xe0000005 gdsc=0xf822f800`）全部通过；Stage 2 新增诊断精确输出：**`cci1 q0 timeout ver=0x10070000 irq=0 wc=3->1 sda=0x807/1 scl=0x807/1 cbcr=0x1 rcg=0/0x21f`**（已安全 `cam_ctrl=0` 断电） |
| ⑤ | AWDL / 5 GHz AirDrop（`824e38f`）+ 蓝牙 BLE 广播 | **❌ 抓出 4 处阻塞（含蓝牙 BLE TX 瘫痪）** | 1) 开机早期 `wifip2pd[232]` 竞争卡死在 `Rejecting XPC connection from mDNSResponder because there is no Wi-Fi`（且忽略 `SIGTERM`，需 `kill -9` 重拉才能点亮 `awdl0`）；<br>2) 5 GHz CH 153 下默认 `dp_mode=4` 依然失效（`hwdp: active=1 freq=5745/80MHz`, `mif_rx=0 af_rx=0 peers=0`），切 `dp_mode=0` 立刻通（`ud_ok=214~411`，**`ping6` `音乐的iPhone` 3/3 零丢包 65 ms**）；<br>3) 5 GHz CH 153 切 `dp_mode=0` 后驱动误报 `coex2g=1` 且把 MTU 误降 `1452`，`psf_rx` 极低（`psf_tx=1483` vs `psf_rx=5`）；<br>4) **【重大新发现】蓝牙 `Server.LE.Advertise` 卡死在 `stack:OFF`，Yoga 一包 BLE AirDrop 唤醒广播都发不出去**（见下节详细 HCI 抓包） |
| ⑥ | 电池充电上限控制（`4653942`） | **✅ 完全通过** | `sudo sysctl -w debug.x1e_batt_limit=100` 数秒后成功解除 80% 锁定，实测 `IsCharging=Yes`、`+3086 ~ +3292 mA`、`8514 mV` 一路充至 `92%+` |
| ⑦ | `gov=4` 起手爬频优化（`4653942`） | **✅ 默认生效** | `debug.x1e_cpufreq_gov=4` + 2.19 GHz 多簇 HID 辅助已默认生效，EC 风扇 `3374 ~ 3390 RPM` 全程稳定 |
| ⑧ | 拆分 DDR 带宽 & GMU Slumber（`4653942`） | **✅ 完全通过** | 合盖息屏几秒内 `debug.x1e_gpu_slumber_stats` `entries` 从 `8` 暴涨至 **`50`**（`wakes=50 warm=50 cold=0 fail=0`）；附记小瑕疵：`last_sleep_ms=960764350863`、`total_sleep_ms=7686123027732` 时间单位/初值计算异常 |
| ⑨ | AirDrop `SameAccount` 无损脚本 & Hook | **✅ 注入机制通 / ⚠️ 仅适用旧 ObjC 路径** | `keepalive-on` 与直接注入 `arm64e` `/usr/libexec/sharingd` 一次成功；但实测发现：① 自定义 `Label`（`org.x1e.sharingd-wrapper`）触发 `com.apple.contactsd.persistence` `error 159 - Sandbox restriction`；② macOS 27 AirDrop 已全面迁至 Swift `AirDropNW`（`[AirDropNW.IDS] Pseudonym service does not have an active IDS account`），老 ObjC 4 个 getter 拦不到新路径；③ 首次运行无 `hook.log` 时第 327 行 `wc -l < "$HOOK_LOG"` 会报一次无害错误提示（已 `hook-off` 还原原版 `sharingd`） |

---

### 2. 回 Linux 精确修复清单（按优先级，附实机抓包证据）

1. **【最高优先级 · AirDrop「所有人」核心阻塞】修复蓝牙 BLE Advertising（`X1EBtH4.c` / `X1EBluetooth.cpp`）**
   - **实机铁证**：
     - `bluetoothd` 每次收到 `sharingd` 的 AirDrop BLE Type 5 广播请求（`[17 FF 4C 00 05 12 ...]`）全部丢弃，报错：
       `[Server.LE.Advertise] Stack is not ready, waiting for the stack to start` / `Stack is not started, updateAdvertisement returning`。
     - `bluetoothd` 启动日志与 `sysctl -b debug.x1e_bt_hci_log` 逐毫秒对齐结果：
       1. `0xfc79` 返回 `00:490001000100` 使 `bluetoothd` 将 WCN7850 识别为 Broadcom `BCM_20702B0`（禁用 BT 5.0 标准 Advertising Sets：`enableBTSpecAdvertisingSets=0 enableExtendedAdvertising=0`），进而启用 Broadcom 多实例广播。
       2. 在 `LeBroadcaster.mm::stackDidStart()` 中，`bluetoothd` 发出两条 VSC：
          - `TX VSC op=0xfd48 len=7 [01 b4 c3 56 ae 52 70]`（`BD_VSC_LE_CREATE_EXT_ADV_INSTANCE`）→ 被 `default=01` 拦成 `status=0x01`
          - `TX CMD op=0x2007 len=0 []`（`LE_Read_Advertising_Channel_Tx_Power`）
          - `TX VSC op=0xfd47 len=3 [00 00 01]` → 被 `default=01` 拦成 `status=0x01`（`STATUS 701`）
       3. 紧接着 `_initMultipleAdvertisingLocalCB` 报错，导致整个 `Server.LE.Advertise` 卡死在 `stack:OFF`，连主广播实例都无法启动。
       4. 实测热设 `fd48=00`（空 payload）会导致 `bluetoothd` 解析返回字节崩溃循环（需返回正确 payload 长度/实例号，且仅 fake 成功不会让 WCN7850 真正发射射频包）。
   - **Linux 修复方案**：
     - **方案 A（推荐 · 转译至标准 HCI）**：在 `X1EBtH4.c` 完整实现 Broadcom Multi-Adv VSC（`0xfd47` / `0xfd48` / `0xfd49` / `0xfd4a` / `0xfd4b` / `0xfd4c` 等）的状态机与正确响应 payload，并将实际广播参数/数据/使能转译为 WCN7850 原生支持的 **BT 5.4 标准 Extended Advertising（`0x2036~0x2039`）或 Legacy Advertising（`0x2005/0x2006/0x2008/0x200A`）** 发送至芯片射频；
     - **方案 B（同步核查）**：研究 `bluetoothd` 为何将 `enableBTSpecAdvertisingSets` 设为 `0`（是否可通过修改 `0xfc79` / 控制器信息或 IORegistry 属性直接让 `bluetoothd` 走标准 BT 5.0 Extended Advertising Sets `0x2036~0x2039`，免去 Broadcom VSC 转译）。

2. **【高优先级 · 5 GHz AWDL 回归】修复 `824e38f` 在 5 GHz 信道 153 下的三处异常（`build-ath12k-objs.py` / `X1EWifiAwdl.cpp`）**
   - **问题 1**：5 GHz 信道 153（`5765 MHz`, 80 MHz）下默认 `dp_mode=4`（`hwdp: active=1 freq=5745/80MHz`）仍完全收不到 AWDL Action Frame（`mif_rx=0 af_rx=0 peers=0`），切 `dp_mode=0` 立刻通（`ping6` 3/3 零丢包）。建议先将默认回退为 **`x1e-awdl-dp=0`**，同时排查 `hwdp` vdev 驻留 5745 MHz（CH 149）与 STA CH 153（5765 MHz）冲突导致丢 Action Frame 的根因。
   - **问题 2**：`en0` 在 5 GHz（`5765 MHz`）下切 `dp_mode=0` 后，驱动误置 **`coex2g=1`** 并将 `awdl0` MTU 误降为 `1452`，且同步帧收包率低（`psf_tx=1483` vs `psf_rx=5`），需核查 `coex2g` 判定逻辑（避免把 `ch6_active=1` 误当成 2.4 GHz STA 关联）。
   - **问题 3**：开机早期 `wifip2pd` 启动竞态导致其永久卡在 `there is no Wi-Fi` 拒连 `mDNSResponder`（且无视 `SIGTERM`），需查 `en0`/`awdl0` 就绪通知时序或在启动后置脚本/服务中确保 `wifip2pd` 能感知 Wi-Fi 就绪。

3. **【高优先级 · 摄像头 Stage 2】修复 CCI1 `aon_cci` 引脚路由（`X1ECameraRegs.h` / `X1ECameraEngine.h`）**
   - **实机铁证**：`cci1 q0 timeout ver=0x10070000 irq=0 wc=3->1 sda=0x807/1 scl=0x807/1 cbcr=0x1 rcg=0/0x21f`。
   - **分析**：`cbcr=0x1`（`CLK_OFF=0`）且 `wc=3→1` 证明 CCI1 时钟已起振并已执行完 `SET_PARAM` 进入 `WRITE`；在开启 `kCciMiscSclStretch` 时卡死且 `irq=0`（非 NACK `-201`）说明 **CCI1 Master 1 内部采样的 `SCL_IN` 恒为 0**，尽管外部 `sda/scl=0x807/1` 均为高电平。`0x807` 的 bit 11（`0x800`）表明 GPIO 235/236 为 eGPIO/AON 引脚。
   - **Linux 核查动作**：对照主线 `pinctrl-x1e80100.c` 及在 Linux 下摄像头正常工作时实机 dump 的 GPIO 235/236 `GPIO_CFG`、eGPIO/AON 路由寄存器（如 `AON_CAM_CTL` / `EGPIO_ENABLE` bit 11/12）及 `CCI1` master 编号（确认究竟是 `cci1` master 0/1 还是 `aon_cci`），顺手修正 Stage 9 日志中旧供电轨标签 `l4m/l7m/l2m` → `l3m/l7b/l1m`。

4. **【高优先级 · 自动亮度 FastRPC】排查 ADSP 10 次 `fread` 后拒绝 `sns_reg_config`（`X1EFastRpcCore.c` / `X1EFastRpcStd.h`）**
   - **实机铁证**：`dmesg` 显示 ADSP 对 `/vendor/etc/sensors/sns_reg_config` 精确重复 10 次：`m=31 stat (rc=0)` → `m=19 fopen_with_env (rc=0)` → 1 次 `fread` → `fclose`，随后停止（`calls=42 ok=10 wr=0 ram=0`），从未读取 `/sys/devices/soc0/*` 或 `json.lst`。
   - **Linux 核查动作**：对照 `qcadsp8380.mbn` 中 `sns_registry_parser.c` 反汇编，同时核查两点：① `apps_std_fread`（`case 4u`）的 wire 布局（`data_off=24u` / `OutBuf 0` 字段顺序）是否被 ADSP 正确解包（可打印 `m=4` 的 `in_wire` / `sc` / `want` / `got`）；② `qcadsp8380.mbn` 期望的 `sns_reg_config` 精确指令行/换行/字段要求。

5. **【中优先级 · GPU 抢占闪烁】查明 `x1e_gpu_xring_stats` 零命中原因或暂改默认 `preempt=1`（`X1EAdrenoService.cpp` / `X1EAdrenoCp.cpp`）**
   - **实机铁证**：`preempt=3` 下跑了 7.8 万次 Ring 1 提交、3.3 万次切换、`rPages=172万 / wPages=15万`，但 `raw=0 war=0 waw=0` 零命中且 Electron 打字仍闪；切 `debug.x1e_gpu_preempt=1` 立刻不闪。
   - **Linux 核查动作**：① 检查 `CrossRingSurfaceSyncTable` 为何从未命中（是否 WindowServer 侧 `bo->readOnly` 被过滤、或 `basePage`/`offsetPage` 不匹配、或 Electron↔WindowServer 根本不缺跨环 fence）；② 检查 `X1EAdrenoCp.cpp` `usePreempt` 路径与 Level-1 抢占切换（如 epilogue 在 `CACHE_CLEAN` 前先发 `CCU_INVALIDATE_COLOR(0x19)` 且缺 `CP_WAIT_MEM_WRITES`）是否导致 Ring 1 局部重绘丢数据；③ 若短期难根治，可先评估将默认改为 `x1e-gpu-preempt=1`（并做多 App 启动压测确认是否不掉帧）。

6. **【中优先级 · 合盖息屏】修 `x1e-lidd` 让权判定 & 内核 `clamshell=1` AC 息屏（`x1e-lidd.c` / `X1EGopDisplay.cpp`）**
   - 将 `x1e-lidd.c` 的 `kernelHasNativeClamshell()` 改为读取 `debug.x1e_clamshell` sysctl（而非仅查 `IOPMrootDomain` 残留的 `AppleClamshellState`），使切回 `clamshell=0` 时能立刻恢复息屏；
   - 若要让内核 `clamshell=1` 在接电源 + `displaysleep=0` 下也能独立熄屏，需补充内核侧主动触发显示电源关闭（或保留 `x1e-lidd` 负责 `pmset displaysleepnow`、内核仅负责 `shared->lidClosed` 屏蔽键鼠防误唤醒）。

7. **【低优先级 · 统计与脚本小修】**
   - 修复 `debug.x1e_gpu_slumber_stats` 中 `last_sleep_ms` / `total_sleep_ms` 时间单位/初值异常（当前打印 `960764350863`）；
   - 修复 `tools/macos/x1e-airdrop-fix.sh` 第 327 行首次运行无 `hook.log` 时 `wc -l < "$HOOK_LOG"` 的 stderr 报错（改为 `[ -f "$HOOK_LOG" ] && wc -l < "$HOOK_LOG" || echo 0`）。

---

## 六、2026-12-16 第三轮实机复测清单（全部 6 项修复已入 KC）

> 部署前请先在 Linux 侧运行单行命令把新构建的 `build/efi/kc-x1e.macho`（+ `.adt` + `.gpuaddon`）部署到 ESP（不改 `BootOrder`）：
> ```bash
> sudo bash ~/Snapdragon-Hackintosh/tools/deploy-esp.sh --esp /boot
> ```
> 进入 macOS 27.3 后，按以下顺序逐项粘贴验收即可。

### 测项 ①：蓝牙 BLE Advertising & AirDrop「所有人」（`X1EBtH4.{h,c}`）
- **改动摘要**：`0xFC79` 默认芯片身份由 `0x49`（`BCM_20702B0`）切换为 `0x85`（`BCM4355`，同步补齐 `0xFC5A`、`0x0C5A`/`0x0C5B`、`0xFC01`/`0xFC1C`/`0xFC1E`/`0xFC7E` 与 `0x1002[18]|=0x0C`）；根据 `0x2003` 实测特性自动剥离 `0x2001` 的 BT 5.4 PAwR bit 40；补齐 `0x043D/0x043E` SCO PCM→HCI 归一化、`0x200C` 布尔钳位与 BT 5.0 扩展广播（`0x2035/0x2036/0x203C/0x203D`）随机地址跟踪。
```bash
# 1. 检查 bluetoothd 是否无崩溃且 Server.LE.Advertise 已启动（stack:ON）
log show --last 3m --predicate 'process == "bluetoothd" && (eventMessage CONTAINS "Server.LE.Advertise" || eventMessage CONTAINS "enableBTSpecAdvertisingSets" || eventMessage CONTAINS "0xfc79" || eventMessage CONTAINS "0xfd48")' --style compact | tail -n 40

# 2. 检查 HCI 抓包中是否已发出标准 LE 广播命令（0x2006/0x2008/0x200A 或 0x2036~0x2039）且无 0xfd48 阻塞
sysctl -b debug.x1e_bt_hci_log | grep -E "0xfc79|0xfc5a|0xfd48|0x2001|0x2006|0x2008|0x200a|0x2036|0x2039" | tail -n 40

# 3. 实测 AirDrop：本机与 iPhone 均切「所有人」，分别测 Yoga→iPhone 与 iPhone→Yoga 互相发现和传文件
```
- **若 `0x85` 下仍出现 `0xfd48` 的单行热检备用命令**（供下轮精确转译用）：
```bash
# 仅在上面日志仍出现 0xfd48 且 Server.LE.Advertise 仍为 stack:OFF 时执行：
otool -tV /usr/sbin/bluetoothd 2>/dev/null | grep -A 35 -B 5 "1b56" | head -n 45
# 热测试返回 1 字节实例号（不需重启，若异常执行 sudo sysctl -w debug.x1e_bt_vsc_rule="reset" 还原）：
# sudo sysctl -w debug.x1e_bt_vsc_rule="fd48=00:01" && sudo killall -9 bluetoothd
```

### 测项 ②：5 GHz AWDL、BT 共存与 `wifip2pd` 开机竞态（`X1EWifiAwdl.cpp` / `X1EWifi.cpp` / `build-ath12k-objs.py`）
- **改动摘要**：默认回退至已实测 2.4/5 GHz 双通的 `x1e-awdl-dp=0`（MTU 1452，仍支持在线切 `1..4`）；将 5 GHz STA 下 `coex2g` 严格限定为“正在 2.4 GHz ROC 驻留时”才置 `1`（对所有 `dp_mode` 生效）；`X1EWifi.cpp` 在状态非 `OFF` 时立即拉起 `x1e_a80211_driver_available()` 消除 `wifip2pd` 开机早期 `there is no Wi-Fi` 死锁。
```bash
# 1. 开机后无需手动 kill -9 wifip2pd，直接验证 awdl0 与 mDNSResponder 状态
sysctl debug.x1e_wifi_awdl_dp_mode debug.x1e_wifi_awdl_mtu debug.x1e_wifi_awdl_stats
log show --last 3m --predicate 'process == "wifip2pd" && eventMessage CONTAINS "there is no Wi-Fi"' --style compact | tail -n 10

# 2. 验证 5 GHz CH 153 下非 2.4G ROC 期间 coex2g=0，且打开隔空投送时 peers>0、psf_rx 正常、ping6 零丢包
```

### 测项 ③：内置摄像头 OV02C10 Stage 2（`X1ECameraRegs.h` / `X1ECameraEngine.h`）
- **改动摘要**：对照 Linux 主线 `pinctrl-x1e80100.c` / `pinctrl-msm.c` 新增 `tlmmApplyCfg()` RMW，对带 `EGPIO_PRESENT`（bit 11）的 GPIO 100/235/236/237 置位 `EGPIO_ENABLE`（bit 12，`0x807 → 0x1807`），将 AON/eGPIO 引脚路由至 Apps CCI1；修正 Stage 9 日志供电轨标签为 `l3m/l7b/l1m`。
```bash
# 确认右侧物理摄像头隐私开关处于开启状态
sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status
# 预期：stage2 OK ... OV02C10 chipId=0x560243（若通过则继续测 Stage 3/4 抓帧）
sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 1 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=0
```

### 测项 ④：自动亮度与原彩显示 FastRPC（`X1EFastRpcCore.c` / `X1EFastRpcStd.h` / `extract-sensors-fw.sh`）
- **改动摘要**：修复 `apps_std_fread`（`case 4u`）解析 DSP 尾随 `out_lens[1]` 并在恰好读满 `want` 字节时严格遵循 POSIX/Qualcomm 语义返回 `is_eof=0`（避免 ADSP 在首次 `fread` 误判 EOF 提前放弃）；将 `kDefaultSnsRegConfig` 修正为 `version=2` + `file=config=` + `file=output=`（替换无效 `dir=`），`/sys/devices/soc0/revision` 对齐本机 `2.1`，并在内核 VFS 自动拦截磁盘上旧的 `dir=` 配置回退内置正确配置（无需重新提取固件）。
```bash
sudo sysctl -w debug.x1e_als_auto=1 debug.x1e_fastrpc_start=1
sleep 3 && sudo sysctl -w debug.x1e_sns_probe=1
sysctl debug.x1e_fastrpc_status debug.x1e_sns_status debug.x1e_als_status
bash "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/macos/check-als.sh" --watch 15
```
- **预期**：`x1e_fastrpc_status` 出现 `wr>0 ram>0`，`x1e_sns_status` 出现 `registry:1 als=1 color=1 alsEv>0`，`x1e_als_status` 显示 `src=tcs3701_hw reports>0` 且遮挡/打光时 `lux` 随环境实时变化。

### 测项 ⑤：GPU 抢占零闪烁、跨环只读表面追踪与 Slumber 计时修复（`X1EAdrenoCp.cpp` / `X1EAdrenoService.cpp`）
- **改动摘要**：默认改为已实测零闪烁的 `x1e-gpu-preempt=1`；修复 `CrossRingSurfaceSyncTable` 跳过 WindowServer 只读导入 IOSurface 导致 `raw/war` 零命中的问题（`(!bo->readOnly || isRead)`）并新增 `hit=` 统计；将 Slumber 计时从 `CNTVCT_EL0` 溢出路径切换为 `mach_absolute_time` 微秒（修复 `last_sleep_ms=960764350863` 异常）。
```bash
# 1. 确认默认 preempt=1 且 Electron/Antigravity 打字全程零闪烁
sysctl debug.x1e_gpu_preempt debug.x1e_gpu_xring_stats

# 2. 合盖息屏 5 秒再开盖，确认 Slumber entries 正常增长且 last_sleep_ms / total_sleep_ms 为合理毫秒值（非 960764350863）
sysctl debug.x1e_gpu_slumber_stats

# 3. 可选 A/B 复测 preempt=3 下跨环只读追踪是否已有 hit>0 / raw>0：
# sudo sysctl -w debug.x1e_gpu_preempt=3
# （打字 10 秒后查看）sysctl debug.x1e_gpu_xring_stats
# sudo sysctl -w debug.x1e_gpu_preempt=1
```

### 测项 ⑥：合盖开关切换恢复 `x1e-lidd` 与脚本小修（`X1EGopDisplay.cpp` / `x1e-lidd.c` / `x1e-airdrop-fix.sh`）
- **改动摘要**：`X1EGopDisplay.cpp` 默认 `gX1EClamshellEnable = 0`，并在 `debug.x1e_clamshell` 切 `1→0` 时显式调用 `rd->removeProperty("AppleClamshellState")`，使旧版 `x1e-lidd` 也能立刻恢复接管；`x1e-lidd.c` 优先读 `debug.x1e_clamshell` sysctl；修复 `x1e-airdrop-fix.sh` 无 `hook.log` 时 `wc -l` 报错。
```bash
# 1. 默认 debug.x1e_clamshell=0，合盖息屏/开盖亮屏正常；切换 1 -> 0 后验证 AppleClamshellState 已移除且 x1e-lidd 立刻恢复
sudo sysctl -w debug.x1e_clamshell=1
ioreg -r -c IOPMrootDomain -d 1 | grep AppleClamshellState
sudo sysctl -w debug.x1e_clamshell=0
ioreg -r -c IOPMrootDomain -d 1 | grep AppleClamshellState   # 预期无输出，合盖立刻恢复息屏
```

---

## 七、2026-12-16 第三轮实机验收进展与新增问题记录（回 Linux 修复清单）

> 实机环境：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（25.5.0 / 26C60），90 Hz，5 GHz Wi-Fi（信道 153 / 80 MHz），第三轮新 KC（含 `58eaff8` ~ `aa75a99`）。

### 1. 第三轮六项复测结果总览（全部 6 项已实机完成）

| 序号 | 特性 | 实机结论 | 实机测得证据与定位 |
| :---: | :--- | :---: | :--- |
| ① | 蓝牙 BLE Advertising（`58eaff8`） | **❌ 仍卡 `stack:OFF`（已锁定新根因）** | `0xFC79` 切 `0x85` 已生效（`Chip BCM_4355`），但 `Server.LE.Advertise` 仍未启动（`_initMultipleAdvertisingLocalCB` 报 `STATUS 701`，`Stack is not ready`）。反汇编 `/usr/sbin/bluetoothd` 实锤：`bluetoothd` 在发 `0xFC79` 前因读不到芯片平台型号，且 `LEHardwareModel` 未匹配 Apple Silicon 机型（工厂支持 `kern.bootargs` 的 `bt_pcie_srs=1/2` 或 `MGIsDeviceOneOfType`），提前把全局标志 `enableBTSpecAdvertisingSets` 设为 `0`；只有为 `1` 时 `LE_InitMultipleAdvertising`（`0x10022833c`）才会跳过 Broadcom `0xfd48`/`0xfd47` VSC 改走 WCN7850 原生 BT 5.0 Extended Advertising Sets（`0x2036~0x2039`） |
| ② | 5 GHz AWDL、`coex2g` 与 `wifip2pd`（`4f9a05c`） | **✅ 通过** | `en0` 在 5 GHz CH 153 下默认 `dp_mode=0` / `mtu=1452`；开机后无需 `kill -9 wifip2pd`，`enabled AWDL after 0 retries`（`services=7`，零 `there is no Wi-Fi`）；常态 `coex2g=0`，HCI 日志实锤 `COEX_2G` 仅在 2.4 GHz ROC ~20 ms 驻留期短时置 `1` 后立即回 `0` |
| ③ | 内置摄像头 OV02C10 Stage 2（`d5a86c3`） | **✅ Stage 9/1/2 全部通过 / ❌ Stage 3/4 硬卡死** | `d5a86c3` 的 `EGPIO_ENABLE` 路由修复 **100% 生效**：Stage 9（`railsFound=0x1f(l3m,l7b,l1m,l2c,l1c)`）、Stage 1（`rails=0x1f/0x1f pll0=0xe0000005 gdsc=0xf822f800`）与 Stage 2（**`stage2 OK cciVer=0x10070000 OV02C10 chipId=0x560243`**）一次通过！随后跑 `cam_ctrl=3`（刚出 OK 附近）触发整机快速硬卡死，需回 Linux 拉 `fetch-xnu-log.sh` 并排查 `setupSmmuLocked()` 与 Stage 3 CAMSS 时钟/GDSC |
| ④ | 自动亮度 FastRPC（`0365484`） | **❌ 仍未生效（`calls=42 ok=10` 未变）** | 实测 `debug.x1e_fastrpc_status` 仍精确停在 `st=5 run=1 open=1 reg=1 smmu=1 cb=70 tx=47 rx=46 calls=42 ok=10 miss=1 wr=0 ram=0 err=0 last="/vendor/etc/sensors/sns_reg_config" miss0="oemconfig.so"`，`debug.x1e_sns_status` 仍为 `seen=[registry:0,ambient_light:0,color:0,...,suid:1]`，`src=idle reports=0`。说明 ADSP 依然在首次 `fread` 后立刻关闭放弃，需回 Linux 在 `apps_std_fread` 补精确线协议字节打印并与 `qcadsp8380.mbn` 反汇编逐字节核对 |
| ⑤ | GPU 抢占零闪烁默认 & Slumber 计时（`6b61047`） | **✅ 默认与计时通过** | 默认 `debug.x1e_gpu_preempt=1` 生效，`x1e_gpu_xring_stats` 已带 `hit=`；`x1e_gpu_slumber_stats` 计时溢出彻底修复（实测 `entries=9 wakes=9 warm=9 cold=0 fail=0 last_sleep_ms=12 total_sleep_ms=20616`，不再出现 `960764350863`） |
| ⑥ | 合盖 `1→0` 恢复 `x1e-lidd`（`aa75a99`） | **✅ 实际合盖黑屏/开盖亮屏通过（附细节）** | 已在本机重编并重启新版 `x1e-lidd`（优先读 `debug.x1e_clamshell`）。实测 `debug.x1e_clamshell` 从 `1→0` 后，`IOPMrootDomain` 的 `"AppleClamshellState" = No` 虽未被内核 `removeProperty` 清掉，但新版 `x1e-lidd` 正确读取 `debug.x1e_clamshell=0` 立即接管，**合盖黑屏与开盖亮屏完全正常**。注：当前 `x1e-sleep=0` 仅走标准苹果息屏 + GPU Slumber，不进实验性整机 S2Idle 睡眠（用户反馈期待后续支持合盖整机睡眠） |

### 2. 新增记录的 3 个问题（2026-12-16 实机排查与回 Linux 修复方向）

1. **【高优先级 · 回 Linux 重点修复】每次重启登录后都要重新登录 iCloud**
   - **实机日志铁证**：
     - 每次重启登录后 `akd` 立刻报 `ADIGetIDMSRouting failed! Error: -45061`（`adid` 报 `A20: 2` / `A7: 2` `ENOENT`、`A4: -45052`、`A5: -45056`），触发重新 Anisette 配置（并发调用中一度报 `ADIProvisioningEnd failed. Error: -43004`，随后新 MID 才起效）；
     - 紧接着 `cloudd` 所有请求返回 **HTTP 401**（`CKInternalErrorDomain Code=2011`），`secd` 报 `CK account credentials are invalid`，`accountsd` 触发 `renewCredential`，`akd` 收到 `AKFollowUpManager command: 1200` 弹窗要求重新登录 iCloud；
     - `/private/var/db/fpsd/adi` 目录存在（`_fpsd:_fpsd`），`/private/var/db/keybags/persona.kb` 在每次重启开机阶段（甚至在 NTP 校时前、时间戳仍停在 `2026-12-02 16:27` 时）即被重建。
   - **已定位根因**：
     1. **核心根因**：`tools/stage1-kc/native-aes/X1EEAN.cpp` 为 `AppleVirtualPlatformXART` / `AppleVPKeyStore` 模拟 `AppleNVMeEAN` 时使用**纯内存数组 `Entry gEntries[16]`**，没有任何落盘持久化；每次重启 `gEntries` 归零导致 `AppleVPKeyStore` 丢失上次密封的 EAN/XART 密钥材料并重建 `persona.kb`，引发 ADI/CloudKit 凭据跨重启失效；
     2. **并行诱因**：① 开机早期墙钟停在旧时间（`2026-12-02 16:27`），连上网 NTP 后才跳变至当前时间，导致开机早期写入的 keybag/凭据带旧时间戳；② `en0` 当前 `"IOBuiltin" = Yes` 但 `"IOPrimaryInterface" = No`。
   - **回 Linux 修复方案**：
     - 为 `X1EEAN` 增加**跨重启持久化**（最多 16 个 ≤64 KiB blob）：启动早期由 UniXNU / DarwinBoot 从 ESP（如 `EFI/UniXNU/ean.bin`）或固定保留区加载 EAN 镜像交给 `X1EEAN` 恢复 `gEntries`，运行期 `x1e_ean_write` / `x1e_ean_swap` 变更时通过 sysctl + 守护进程或块存储写回同步持久化；
     - 同步核查启动早期 PMIC RTC 墙钟读取（消除 `12-02 → 当前时间` 跳变）与 `en0` 的 `IOPrimaryInterface = Yes`。

2. **【架构边界 + 同源问题 · 回 Linux 跟踪】电话 / FaceTime / 短信（iMessage）每次都要登录，且短信登录不上**
   - **实机日志铁证**：
     - `identityservicesd` 开机找不到已注册的 `container-message-protection-key`（`-25300`）；
     - 注册阶段 `Building Absinthe: NO`，全程报 `IDS BAA signing error: IDSBAASignerErrorDomain Code=4`（底层 `com.apple.MobileActivation.ErrorDomain Code=-1` / `NSCocoaErrorDomain 4097` 无法连 `com.apple.mobileactivationd`）；后续持续 `registrationError: 1`，最终 `com.apple.madrid`（iMessage）与 `com.apple.private.alloy.facetime.multi`（FaceTime/通话接力）均落入 `serviceAccountRegistrationStatus: Failed` 并被移除账号。
   - **根因拆分**：
     1. **「每次重启重复弹登录」**：与问题 1 同源（`X1EEAN` 纯内存清空 + iCloud 凭据掉线），待 `X1EEAN` 持久化后改善本地状态保存；
     2. **「短信登录不上 / 电话接力与 FaceTime 无法注册」**：macOS 27 ARM64 强依赖苹果硬件 SEP 签发的 BAA 证明（`mobileactivationd` 在 `k27-deny-exec` 中，且高通 X1E 无苹果原厂硬件 SEP 私钥，苹果服务端对 ARM64 BAA 校验直接拒绝并返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported`）。此项属无硬件 SEP 的平台硬边界，单靠 `gen-identity.py` 无法绕过，需先跟踪 `X1EEAN` 持久化后再复核 `mobileactivationd` / `IDS` 行为边界。

3. **【已闭环 · 非驱动/渲染 Bug】登录界面头像 icon 有一半是黑的**
   - **实机核查**：导出用户目录 `JPEGPhoto`（`3914×3914`）做逐带像素扫描，确认原图顶部约 26.5% 本身为纯黑 `(0,0,0)`；用户已确认「系统设置 → 用户与群组」内看到的原图同样为黑色。
   - **结论**：非 `loginwindow` / Metal / `NativeAdrenoMetalV2` 渲染问题，无需内核修改；在系统设置中重新更换头像即可。

4. **【高优先级 · 回 Linux / Metal 排查】相册（`Photos.app`）打开即崩溃**
   - **实机崩溃日志铁证**（`Photos-2026-12-16-013046.ips` & OSLog）：
     - 异常类型：`NSException 'CAMetalLayerInvalid'`，原因：**`'unsupported extended range format'`**
     - 完整调用栈：`Photos` → `PhotosUICore -[PXCuratedLibraryViewProvider initWithConfiguration:extendedTraitCollection:]` → `Tungsten -[PXGView initWithFrame:allowedPresentationTypes:displayConfiguration:]` → `-[PXGView setBackgroundColor:]` → `-[PXGView _updateMetalView]` → `MetalKit -[MTKView setColorPixelFormat:atIndex:]` → `QuartzCore -[CAMetalLayer setPixelFormat:]` → `objc_exception_throw`。
   - **定位与回 Linux 修复方向**：
     - `Photos` 的 `Tungsten` 引擎在初始化 `MTKView` 时选用了 Extended Range（广色域/高动态范围）像素格式（如 `MTLPixelFormatBGRA10_XR` / `BGR10_XR` / `RGBA16Float`），但 `QuartzCore -[CAMetalLayer setPixelFormat:]` 检查当前 `MTLDevice`（`NativeAdrenoMetalV2`）能力时拒绝了该扩展格式并直接抛异常崩溃。
     - 回 Linux 排查两条路径：① 核查 `NativeAdrenoMetalV2`（`tools/stage4-native-metal/`）对 `MTLPixelFormatBGRA10_XR` / `BGR10_XR` / `RGBA16Float` 与 `supportsFamily:` / `CAMetalLayer` 扩展格式能力的声明与管线支持；② 核查 `X1EGopDisplay` / `XnuDisplay` 是否向 AppKit/SkyLight 暴露了超出 Metal 支持范围的 EDR/10-bit 色彩空间属性（可反汇编 `-[CAMetalLayer setPixelFormat:]` 确认触发 `'unsupported extended range format'` 的精确条件）。

### 3. 回 Linux 第四轮优先修改清单（按优先级）
1. **【高优先级 · iCloud 重登】`X1EEAN` 跨重启持久化 + 早期 RTC 墙钟 + `en0` `IOPrimaryInterface`**：根治每次重启清空 `AppleVPKeyStore` 密钥材料导致 `persona.kb` 重建、ADI `-45061` 与 CloudKit 401 重登。
2. **【高优先级 · 相册打开崩溃】修复 `Photos.app` `CAMetalLayerInvalid: 'unsupported extended range format'`**：核查 `NativeAdrenoMetalV2`（`tools/stage4-native-metal/`）对 `BGRA10_XR` / `BGR10_XR` / `RGBA16Float` 等扩展范围 `CAMetalLayer` 像素格式的支持或显示 EDR 能力匹配。
3. **【高优先级 · AirDrop BLE TX】蓝牙 BLE Advertising（`X1EBluetooth.cpp` / `X1EBtH4.c` / `unixnu.toml`）**：检查 `bluetoothd` 的 `LEHardwareModel` 工厂（如测试 `bt_pcie_srs=1/2` 或 IORegistry `AppleOLYHAL`/`HWIdentifiers`），让 `enableBTSpecAdvertisingSets=1` 直接走 WCN7850 原生 BT 5.0 Extended Advertising Sets（`0x2036~0x2039`），或在 `X1EBtH4.c` 完整转译 Broadcom `0xfd48`/`0xfd47` 多实例广播 VSC。
4. **【高优先级 · 摄像头 Stage 3/4 死机】排查 `X1ECameraEngine.h` Stage 3 硬卡死**：先在 Linux 跑 `sudo ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh` 看卡死前内核最后输出；重点检查 `setupSmmuLocked()`（Apps SMMU 高编号 bank 是否与 TZ/HYP 或现有设备冲突、全局 `smmuTlbiAll()` 是否干扰在用通道）以及 `CSIPHY4` / `CSID_LITE0` / `VFE_LITE0` 的 CAMCC 时钟与 `IFE_LITE_GDSC` 门控。
5. **【高优先级 · 自动亮度 FastRPC】排查 `0365484` 仍停 `calls=42 ok=10`**：在 `apps_std_fread` 增加 `IOLog` 精确打印 DSP 传入的 `sc`/`in_lens`/`out_lens`/`want`/`got` 与返回缓冲区字节，对照 `qcadsp8380.mbn` 反汇编逐字节修复 `apps_std_fread` 或 `sns_reg_config` 解析路径。
6. **【中优先级 · 合盖整机睡眠】评估实验性 S2Idle（`x1e-sleep=1`）**：当前合盖黑屏/亮屏 + GPU Slumber 已稳定，后续单独排查并验证合盖进入整机睡眠与稳定唤醒。

---

## 八、2026-12-16 第四轮实机复测清单（全部 6 路修复 + 显卡性能/静音平衡已入 KC / DarwinBoot）

> **部署步骤**：
> 1. 在 Linux 侧执行单行命令部署新版 `DarwinBoot.efi` + `kc-x1e.macho` + `.adt` + `.gpuaddon` + `unixnu.toml` 到 ESP（不改 `BootOrder`，自动 Arm 一次性 `BootNext`）：
> ```bash
> sudo bash ~/Snapdragon-Hackintosh/tools/deploy-esp.sh --esp /boot
> ```
> 2. 重启进入 macOS 27.3 后，先用 **5 秒本机增量脚本**更新 Metal Bundle（使 `Photos.app` XR10 兼容与 `ca-free-wakeup=1` 生效）：
> ```bash
> bash "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/stage4-native-metal/rebuild-frontend-local-mac.sh" --install
> ```
> （注：安装完成后即可直接打开「照片」验证 XR10 修复；注销重登或再重启一次即可让 `WindowServer` 加载新版 `ca-free-wakeup=1`，同时正好顺便验证 iCloud 跨重启免重登！）

### 测项 ①：iCloud 跨重启保持、开机精确 UTC 墙钟与 `en0` 主网卡（`0852def`）
```bash
# 1. 验证 X1EEAN NVMe A/B 持久化已启用（首次开机 writes>0 persisted>0，第二次重启后 loaded>0 seq>0）
sysctl debug.x1e_ean_status

# 2. 验证开机早期墙钟已由 DarwinBoot UEFI RTC 播种（dmesg 有 "seeded wall clock from UEFI RTC"，无 2026-12-02 回退）
sudo dmesg | grep -E "seeded wall clock|x1e-ean" | tail -n 15

# 3. 验证 en0 IOPrimaryInterface = Yes（awdl0 为 No）
ioreg -rn X1EWifiInterface -d 1 | grep -E "BSD Name|IOBuiltin|IOPrimaryInterface"

# 4. 跨重启复测：登录一次 iCloud 后重启进入 macOS，检查不再弹出「更新 Apple 账户设置」/ 无 ADIGetIDMSRouting -45061 / 无 CloudKit 401
log show --last 3m --predicate '(process == "akd" || process == "cloudd") && (eventMessage CONTAINS "-45061" || eventMessage CONTAINS "401" || eventMessage CONTAINS "command: 1200")' --style compact | tail -n 20
```

### 测项 ②：相册（`Photos.app`）XR10 修复与 `ca-free-wakeup=1`（`b321971`）
```bash
# 1. 运行本机 5 秒重编安装脚本后直接打开「照片」应用，确认不再因 CAMetalLayerInvalid 崩溃、缩略图与照片正常显示
open -a Photos
sleep 3
log show --last 2m --predicate 'eventMessage CONTAINS "x1e-xr10" || eventMessage CONTAINS "x1e-free-wakeup"' --style compact | tail -n 20

# 2. 验证无新 Photos 崩溃报告
ls -lt ~/Library/Logs/DiagnosticReports/Photos-*.ips 2>/dev/null | head -n 5
```

### 测项 ③：蓝牙 BLE Advertising & AirDrop「所有人」（`78eafbd`）
```bash
# 1. 确认 bt_pcie_srs=1 已生效、enableBTSpecAdvertisingSets=1、Server.LE.Advertise 为 stack:ON 且无 0xfd48 STATUS 701
sysctl kern.bootargs
log show --last 3m --predicate 'process == "bluetoothd" && (eventMessage CONTAINS "Server.LE.Advertise" || eventMessage CONTAINS "enableBTSpecAdvertisingSets" || eventMessage CONTAINS "0xfd48")' --style compact | tail -n 40

# 2. 检查 HCI 抓包中已发出标准 BT 5.0 扩展广播（0x2036/0x2035/0x2037/0x2039）且无 0x0C Command Disallowed
sysctl -b debug.x1e_bt_hci_log | grep -E "0x2035|0x2036|0x2037|0x2039|0x2041|0x2042|0xfd48|st=0x0c" | tail -n 40

# 3. 实测 AirDrop：本机与 iPhone 均切「所有人」，分别测 Yoga→iPhone 与 iPhone→Yoga 互相发现和传文件
```

### 测项 ④：内置摄像头 OV02C10 Stage 1/2/3/4 完整链路（`4f2d4c1`）
```bash
# 确认右侧物理摄像头隐私开关开启；现在 Stage 3 使用真机精确 2 组去重 SMR（0x800/0x60 + 0x18A0/0x0），不再触发 SMMU 硬卡死
sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 2 && sysctl debug.x1e_cam_status
sudo sysctl -w debug.x1e_cam_ctrl=0
```
- **预期**：Stage 3 输出 `stage3 OK smmuCb=... sidMask=0x3 ... csidVer=...` 且不卡死，Stage 4 开始抓帧计数增长（`frames>0`）。

### 测项 ⑤：自动亮度与原彩显示 FastRPC（`63bc865`）
```bash
# 无需手动改磁盘 sns_reg_config，内核 VFS 会自动拦截并下发 file=output= 位于第 2 行的正确配置
sudo sysctl -w debug.x1e_als_auto=1 debug.x1e_fastrpc_start=1
sleep 4 && sudo sysctl -w debug.x1e_sns_probe=1
sysctl debug.x1e_fastrpc_status debug.x1e_sns_status debug.x1e_als_status
bash "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/macos/check-als.sh" --watch 15
```
- **预期**：`x1e_fastrpc_status` 冲破旧的 `calls=42 ok=10` 瓶颈（`calls>50 wr>0 ram>0`），`x1e_sns_status` 出现 `registry:1 ambient_light:1 color:1 alsEv>0`，遮挡/打光时 `lux` 与屏幕亮度实时变化。

### 测项 ⑥：显卡性能释放 & 动画流畅度 vs 风扇静音平衡（`f8bad14` + `b321971`）
```bash
# 1. 检查新默认值（target=35, anim_opp=5=744MHz, dcvs_swap_opp=3=550MHz, preempt=1, slumber=1）
sysctl debug.x1e_gpu_dcvs_target debug.x1e_gpu_anim_opp debug.x1e_gpu_dcvs_swap_opp debug.x1e_gpu_preempt debug.x1e_gpu_slumber

# 2. 在打开 Mission Control / 窗口缩放 / 浏览器平滑滚动 / Electron 动画场景时，观察：
#    - dmesg 中 [x1e-gpu] perf(5s) 的 maps mean 应从 387 us 暴降至 ~5-20 us
#    - 动画期间 GPU 顺滑工作在 744 -> 800 -> 1000 MHz（ACV=0），仅真重载冲 1250 MHz，停止后迅速回落 300 MHz
#    - 观察 EC 风扇转速与 SoC 温度是否显著低于旧版（不再动一下鼠标/动画就狂转 4000+ RPM）
sudo dmesg | grep "x1e-gpu] perf" | tail -n 10
sysctl debug.x1e_ec_fan debug.x1e_tsens debug.x1e_gpu_status debug.x1e_gpu_slumber_stats
```

---

## 九、2026-12-16 第四轮实机验收结果与第五轮回 Linux 待办

> 实机环境：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（25.5.0 / 26C60），90 Hz，第四轮新 KC & DarwinBoot（含 `0852def` ~ `f8bad14`）。

### 1. 第四轮六项实机验收总览

| 序号 | 特性 | 实机结论 | 实机证据与定位 |
| :---: | :--- | :---: | :--- |
| ① | iCloud 跨重启保持、UEFI RTC 与 `en0` 主网卡（`0852def`） | **✅ 跨重启终验彻底通过！** | 二次重启后实测 `debug.x1e_ean_status`: **`rw=1 loaded=2 slot=1 entries=2 seq=55 reads=1 writes=4 persisted=8 fails=0`**（成功从 NVMe A/B 槽 1 恢复 2 条密钥材料）；IODeviceTree `/chosen/darwinboot-utc-time = <2a03226b00000000>`（`2026-12-16 03:19:06 UTC`，精确匹配本次开机）；`en0 IOPrimaryInterface = Yes`、`awdl0 = No`；重启后 `cloudd` 请求直返 **`HTTP 200`（`err=F`，`Finishing with error (null)`）**，零 `-45061`、零 `401`、零 `command: 1200`，彻底根治每次重启重登 iCloud！ |
| ② | 相册 `Photos.app` XR10 修复与 `ca-free-wakeup=1`（`b321971` + 本机 `'&RhA'`/`'&l1r'` 补丁） | **✅ 全项实机通过（含重启后 `WindowServer`）** | 1) 初版 `b321971` 成功将 `MTKView` `554 → 115` 消除 `CAMetalLayerInvalid` 崩溃，但实测 `CAMetalLayer nextDrawable` 反复返回 `nil`（`iosurface_p0_bounds_err mtlFmt=115`）；<br>2) 实机探针实锤 macOS 27 为 `RGBA16Float (115)` 与 `BGR10A2Unorm (94)` 创建 Apple 无损压缩 IOSurface **`'&RhA'`（`0x26526841`，`p0bpr=307200=16×19200`）** 与 **`'&l1r'`（`0x266c3172`，`p0bpr=153600=16×9600`）**，原前端只对 `'&BGA'` 做了 `bpr/16` 线性化；<br>3) 已在 `tools/stage4-native-metal/prepare-frontend.py` 补全 `'&RhA'`（8 Bpp）与 `'&l1r'`（4 Bpp）线性化并重编安装，5 种格式全部 `drawable=OK`；重启后 `WindowServer` 实测输出 **`x1e-free-wakeup: enabled at 90 Hz (11.11 ms)`**，重开 `Photos.app` 与 `WindowServer` 均零报错零崩溃 |
| ③ | 蓝牙 BLE Advertising（`78eafbd`） | **❌ 致命回归（蓝牙彻底不可用，须立刻撤回 `bt_pcie_srs=1`）** | `kern.bootargs` 已带 `bt_pcie_srs=1`，实测 `bluetoothd` 日志铁证：<br>`DeviceTree transport = 0x00000001` → `Found SRS` → **`HCI Transport is set to PCIE SRS`** → 等待 20 秒超时报 `PCIe could not find AppleSunriseBluetooth service` → `ChipBootFailureUnableToFindService` → **`Bluetooth error - restarting { reason=1214, context="chip boot failure" }`**，陷入每 20 秒无限重启循环。`bt_pcie_srs=1` 不仅开广告标志，还会劫持整个 HCI 传输层至不存在的 `AppleSunriseBluetooth`，必须从 `config/unixnu.toml` 撤回 |
| ④ | 内置摄像头 OV02C10 Stage 1-4 与用户态出图（`4f2d4c1` + 本机 `userspace` 修复） | **✅ 内核 30 fps 抓帧与 SoftISP 实拍照片全通 / ⚠️ Photo Booth 需宿主 App 打包注册** | 1) **内核链路 100% 实机通过**：Stage 9/1/2/3/4 一次全通无卡死，`SMMU SID 0x800/0x60 -> slot[16] CB[69]`、`SID 0x18a0/0x0 -> slot[17] CB[69]`，`stage3 OK smmuCb=69 sidMask=0x3 settle=31 csidVer=0x30000003`，Stage 4 `STREAMING 1928x1092@30 RAW10` 2 秒实采 **`frames=61 pkts=66871 ecc=0 crc=0 viol=0 ovf=0 err=0`**（30.5 fps 零误码），收尾平滑下电；<br>2) **SoftISP 实拍出图通过**：修复 `x1e-cam-tool.mm` 在 `IOServiceClose` 后解引用已解映射 `ctl->` 的段错误，实拍 20 帧真实 OV02C10 1920×1080 彩色图片（`RGB 均值 R=109.9 G=112.0 B=111.5，min=0 max=206`，用户肉眼确认成片有效）；<br>3) **Photo Booth 黑屏定位**：已修 `com.x1e.camera.extension.plist` 无权写 `/var/log/x1e-camera.log`（`EX_CONFIG`）并补 `X1ECameraExtension.entitlements`，扩展已常驻并成功创建 `Yoga Slim 7x Camera` 设备与视频流，但独立 LaunchDaemon 路径在 `com.apple.cmio.registerassistantservice` 被 `RegisterAssistantService.m:322:ras_VerifyDesignatedRequirement Signature check failed` 拒绝（仅信任 Apple 签名）。第三方 CMIO Camera Extension 需打包进宿主 `.app` 的 `Contents/Library/SystemExtensions/` 经 `OSSystemExtensionManager`（`systemextensionsctl developer on`）正式注册 |
| ⑤ | 自动亮度 & 原彩显示 FastRPC（`63bc865`） | **✅ 全链路实机通过（自动调光真实管用）** | `sns_reg_config` 10 行上限修复 100% 生效：`debug.x1e_fastrpc_status` 冲破旧 `calls=42 ok=10` 达 **`calls=3210 ok=656 wr=533 ram=294 err=0`**；`debug.x1e_sns_status` 实测 `ams AG tcs3408` 上线（`seen=[registry:1,color:1]`、`respErr=0`、`colEv` 稳定递增至 `31,131+`）；`CoreBrightness`（`CBAutoBrightnessEnabled=1`、`ColorAdaptationEnabled=1`、`AggregatedLux=151`）→ `X1EBacklight`（`Applied=586`、`Errors=0`）全链路接通，背光随环境光自动平滑升降（用户实测确认自动亮度生效）。注：当前开机默认 `debug.x1e_als_auto=0` 仍需手动 sysctl 启动，建议回 Linux 切为默认 `1` |
| ⑥ | 显卡性能释放 & 风扇静音平衡（`f8bad14`） | **✅ 带宽降档、映射提速与静音降温实机通过（2 项参数偏差待核）** | `dmesg` `[x1e-gpu] perf(5s)` 实测：轻中载（busy `2%–13%`）下 `bw` 平滑落在 `3/4/5/7`（`ACV=0`，成功解除 `bw=8` 功耗锁），频率在 `550→687→744→800→1000 MHz` 顺滑阶梯工作（`fail=0`）；`maps mean` 从旧版 `387 us` 降至轻载 **`58–77 us`** / 大导入突发 `162–240 us`；风扇从此前 `3800–4200 RPM` 降至 **`3417 RPM`**、SoC `50.2°C` / GPU `45.9°C`。偏差项：开机默认 `debug.x1e_gpu_dcvs_target=50`、`debug.x1e_gpu_anim_opp=4`（预期 `35`/`5`；`debug.x1e_gpu_dcvs_swap_opp=3` 已生效，注 OID 名含 `dcvs_`），待回 Linux 核查 `X1EAdrenoGmu.cpp` 启动初始化 |

### 2. 本轮在 macOS 本机已完成并同步入仓的小修
1. `tools/stage4-native-metal/prepare-frontend.py`：在 `'&BGA'` 旁新增 `'&RhA'`（`0x26526841`, `RGBA16Float`, 8 Bpp）与 `'&l1r'`（`0x266c3172`, `BGR10A2Unorm`, 4 Bpp）的 `bpr / 16` 线性化兼容，根治 `Photos.app` 与所有 HDR/10-bit `CAMetalLayer` 的 `iosurface_p0_bounds_err` / `nextDrawable=nil`。
2. `tools/stage1-kc/native-camera/userspace/x1e-cam-tool.mm`：在 `IOServiceClose(conn)` 之前缓存 `ctl->csid_pkts/ecc/crc`，修复抓帧收尾段错误（SIGSEGV 139）。
3. `tools/stage1-kc/native-camera/userspace/{com.x1e.camera.extension.plist,build-camera-macos.sh,X1ECameraExtension.entitlements}`：移除 `_cmiodalassistants` 无权打开的 `/var/log/x1e-camera.log` 并补齐 `com.apple.private.cmio.extension.configuration` 等 entitlements。

### 3. 回 Linux 第五轮优先待办清单
1. **【P0 · 紧急回退与新方案 · 蓝牙】立刻从 `config/unixnu.toml` 撤回 `bt_pcie_srs=1`**：恢复本机 UART 蓝牙正常启动；保留 `78eafbd` 在 `X1EBtH4.{h,c}` 的 BT 5.0 扩展广播与扫描转译修复；另行评估不劫持 HCI 传输层的 BLE 多实例广播方案（在 `X1EBtH4.c` 完整转译 Broadcom `0xfd48`/`0xfd47` → WCN7850 `0x2035..0x2039`，或排查 `bluetoothd` 中仅开启 `enableBTSpecAdvertisingSets` 而不改传输层的路径）。
2. **【P1 · 自动亮度默认开启】**：`63bc865` 已全链路实机验证通过且零报错，将 `x1e-als-auto` 内核默认值改为 `1`（保留 `x1e-als-auto=0` 关停开关），实现开机自动亮度与原彩显示开箱即用。
3. **【P1 · GPU DCVS 默认参数对齐】**：核查 `tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`（如 `startDcvsThread()` 局部变量 `targetPct=50u` 与 `animOpp` 初始化）为何覆盖了 `f8bad14` 的 `target=35` / `animOpp=5`，并同步更新文档中的 OID 名称 `debug.x1e_gpu_dcvs_swap_opp`。
4. **【P1 · 摄像头系统集成】**：内核与 SoftISP 已完全实机跑通；为 `X1ECamera.systemextension` 补一个最小宿主 App 壳（`X1ECameraHost.app`，内嵌 `Contents/Library/SystemExtensions/` 并调用 `OSSystemExtensionManager`），解决 `ras_VerifyDesignatedRequirement` 拒签问题，使 Photo Booth / FaceTime / 浏览器直接枚举并使用内置摄像头。
5. **【P1 · iCloud 照片同步卡「正在与 iCloud 同步…」】**：实机日志实锤 `cloudphotod` 提交同步任务 `com.apple.cloudphotod.sync.discretionary` 依赖 `BGSystemTaskScheduler → com.apple.duetactivityscheduler`（`/usr/libexec/dasd`）；因当前 `config/unixnu.toml` 的 `k27-deny-exec` 屏蔽了 `/usr/libexec/dasd`（被 `x1e-absentd` 秒断 XPC），每次同步立即报 `NSCocoaErrorDomain 4097 / BGSystemTaskSchedulerErrorDomain Code=3` 并无限退避（`20s→40s→80s`）。回 Linux 改 `unixnu.toml` 撤 `bt_pcie_srs=1` 时同步测试放行 `/usr/libexec/dasd`（观察 CPU/功耗是否正常）或排查 `dasd` 最小依赖。
6. **【P2 · 合盖整机睡眠】**：后续单独排查并评估实验性 S2Idle（`x1e-sleep=1`）合盖睡眠与稳定唤醒。

---

## 十、2026-12-16 第五轮实机复测清单（全部 6 项修复与 S2Idle 审计已入 KC / `unixnu.toml`）

> **部署步骤**：
> 1. 在 Linux 侧执行单行命令部署新版 `kc-x1e.macho` + `.adt` + `.gpuaddon` + `unixnu.toml`（`args` 长度 **327 / 1023 字节**，单启动项 `macOS 27`，不改 `BootOrder`）：
> ```bash
> sudo bash ~/Snapdragon-Hackintosh/tools/deploy-esp.sh --esp /boot
> ```
> 2. 进 macOS 27.3 后，先同步一下 macOS 侧仓库（若未同步，也可直接从已部署的 Linux 仓同步或 `git pull`）再按以下顺序逐项验收：

### 测项 ①（P0）：蓝牙 UART H4 恢复 + 原生 BT 5.0 扩展广播 & AirDrop「所有人」（`e97d317`）
- **核心原理**：原版 macOS 27.3 `bluetoothd` 的 `getTransport()` 按空格顺序解析 `kern.bootargs`；`bt_pcie_srs=1 bt-transport-override=1` 让 `LEHardwareModel` 启用 Model `5000`（`enableBTSpecAdvertisingSets=1`、`enableExtendedAdvertising=1`、`enableExtendedScanHCI=1`、`maxAdvHandles=8`、`enableAtomicScanEnable=0`），紧随其后的 `bt-transport-override=1` 将 HCI 传输层覆写回 `1`（UART H4），彻底绕过 `AppleSunriseBluetooth` 寻服失败，同时跳过 Broadcom `0xFD48/0xFD47`！
```bash
# 1. 确认 boot-args 顺序正确且 bluetoothd 使用 H4 UART 无崩溃重启
sysctl kern.bootargs
log show --last 3m --predicate 'process == "bluetoothd" && (eventMessage CONTAINS "transport override" || eventMessage CONTAINS "HCI Transport" || eventMessage CONTAINS "enableBTSpecAdvertisingSets" || eventMessage CONTAINS "Server.LE.Advertise" || eventMessage CONTAINS "AppleSunriseBluetooth" || eventMessage CONTAINS "0xfd48")' --style compact | tail -n 50

# 2. 检查 HCI 抓包中已使用标准 BT 5.0 扩展广播（0x2035/0x2036/0x2037/0x2039）与扩展扫描（0x2041/0x2042），无 0x0C/0xFD48
sysctl -b debug.x1e_bt_hci_log | grep -E "0x2035|0x2036|0x2037|0x2039|0x2041|0x2042|0xfd48|st=0x0c" | tail -n 40

# 3. 实测 AirDrop：本机与 iPhone 均切「所有人」，双向测试互相发现与传输文件
```

### 测项 ②（P1）：自动亮度 & 原彩显示开箱即用（`36122d6`）
- **改动摘要**：`x1e-als-auto` 默认改为 `1`，开机 ADSP stage 12 完成后自动拉起 FastRPC + QMI_SNS，无需再手动写 `sysctl`。
```bash
# 开机后无需手动 sysctl，直接检查全链路是否已自动上线
sysctl debug.x1e_als_auto debug.x1e_fastrpc_status debug.x1e_sns_status debug.x1e_als_status
bash "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/macos/check-als.sh" --watch 10
```
- **预期**：`debug.x1e_als_auto: 1`，`x1e_fastrpc_status` 出现 `wr>0 ram>0 err=0`，`x1e_sns_status` 出现 `seen=[registry:1,color:1]`，`x1e_als_status` 出现 `reports>0` 且遮挡/打光屏幕自动调光。

### 测项 ③（P1）：GPU DCVS 默认参数对齐（`36122d6`）
```bash
sysctl debug.x1e_gpu_dcvs_target debug.x1e_gpu_anim_opp debug.x1e_gpu_dcvs_swap_opp debug.x1e_gpu_preempt debug.x1e_gpu_slumber
```
- **预期**：`dcvs_target=35`、`anim_opp=5`（744 MHz）、`dcvs_swap_opp=3`（550 MHz）、`preempt=1`、`slumber=1`。

### 测项 ④（P1）：内置摄像头 `X1ECameraHost.app` 系统扩展激活（`1ee6338`）
- **改动摘要**：将 `com.x1e.camera.extension.systemextension` 嵌入 `/Applications/X1ECameraHost.app/Contents/Library/SystemExtensions/`，经 `OSSystemExtensionManager` 正式激活（取代被 `ras_VerifyDesignatedRequirement` 拒签的独立 LaunchDaemon）。
```bash
# 1. 本机编译并安装 /Applications/X1ECameraHost.app（会自动清理旧 LaunchDaemon 并开 developer mode）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/stage1-kc/native-camera/userspace"
bash ./build-camera-macos.sh
sudo bash ./install-camera-macos.sh

# 2. 以当前普通登录用户身份激活系统扩展（不要加 sudo！）
/Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --activate
# 若提示需要用户批准，前往「系统设置 → 通用 → 登录项与扩展 → 相机扩展」允许 X1ECameraHost

# 3. 验收扩展状态与 AVFoundation 枚举，并打开 Photo Booth / FaceTime 实测
systemextensionsctl list
x1e-cam-tool --list --probe
open -a "Photo Booth"
```

### 测项 ⑤（P1）：相册 iCloud 照片同步（`98999fd` — 放行 `/usr/libexec/dasd`）
```bash
# 1. 确认 dasd 已正常拉起运行，且未出现异常高 CPU 占用
pgrep -fl dasd
ps -o pid,pcpu,rss,comm -p "$(pgrep -x dasd)" 2>/dev/null || true

# 2. 打开「照片」应用，观察底部状态是否走出「正在与 iCloud 同步…」并开始真实拉取/上传，检查无 BGST Code=3 报错
open -a Photos
sleep 5
log show --last 2m --predicate 'process == "cloudphotod" && (eventMessage CONTAINS "BGSystemTaskScheduler" || eventMessage CONTAINS "4097" || eventMessage CONTAINS "sync")' --style compact | tail -n 30
```

### 测项 ⑥（P2 · 可选实验性安全实测）：合盖整机睡眠 S2Idle（`98999fd` + `0038-x1e-s2idle-system-sleep.patch`）
> **安全说明**：开机默认保持 **`x1e-sleep=0`**（不影响前 5 项验收）。S2Idle 内核已内置 **ARM SBSA 45s/90s 硬件看门狗护航** 与 **`debug.x1e_sleep_max` 定时自唤醒**，本轮并已补齐睡眠期暂停 GLINK/电池轮询防 ADSP IPCC 误唤醒。建议全部主力功能验完后再按以下步骤由浅入深实测：
```bash
# 步骤 A：先做 10 秒限时自动唤醒测试（即使不碰按键也会在 10 秒后自动醒来）
sudo sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10
sysctl machdep.x1e_sleep
pmset sleepnow
# 等待 10 秒自动唤醒后，立即检查唤醒原因、显示、键鼠、Wi-Fi、蓝牙、音频是否正常：
sysctl machdep.x1e_sleep debug.x1e_gpu_slumber_stats debug.x1e_tsens debug.x1e_ec_fan
sudo dmesg | grep -E "x1e-sleep|x1e-clamshell|x1e-gpu" | tail -n 25

# 步骤 B：若 10 秒定时唤醒完全稳定，再测试合盖进 S2Idle + 开盖唤醒（先保留 60 秒安全上限）：
sudo sysctl -w debug.x1e_sleep_max=60
# 合盖等待 15 秒再掀盖，检查 machdep.x1e_sleep 的 last_reason 是否为 lid(3)

# 随时回退为纯息屏模式（免重启）：
sudo sysctl -w debug.x1e_sleep_enable=0 debug.x1e_sleep_max=0
```

---

## 十一、2026-12-16 第五轮实机验收结果与第六轮回 Linux 精准待办

> 实机环境：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（25.5.0 / 26C60），90 Hz，第五轮新 KC & `unixnu.toml`（含 `e97d317` ~ `98999fd`）。

### 1. 第五轮实机验收总览

| 序号 | 测项 | 实机结论 | 实机证据与精确定位 |
| :---: | :--- | :---: | :--- |
| ① | 蓝牙 `bt_pcie_srs=1 bt-transport-override=1` + BT 5.0 扩展广播（`e97d317`） | **⚠️ 前半段生效，精准卡在 `0xFDD0` 子操作码回显** | 1) **`bt-transport-override=1` 100% 生效**：`bluetoothd` 日志确认 `transport override from boot-arg: 1` → `HCI Transport is set to H4`，彻底绕过 `AppleSunriseBluetooth`；同时成功开启 `enableBTSpecAdvertisingSets=1 enableExtendedAdvertising=1 enableExtendedScanning=1 enableExtendedScanHCI=1 maxAdvHandles=8 enableAtomicScanEnable=0`；<br>2) **唯一卡点**：因 `bt_pcie_srs=1` 将芯片模型设为 Sunrise（`chipset 0x1388`），`bluetoothd` 在 `0x0C03 HCI_Reset` 后发送 Sunrise 多路复用 VSC **`0xFDD0 [01 17]`**（`VSC Read Verbose Config Version Info`）；当前 `X1EBtH4.c` 兜底返回 `SHIMMED -> status=0x01 payload=0`；<br>3) **反汇编本机 `/usr/sbin/bluetoothd`（`srs_vsc.c`）实锤**：`_SRS_SubOpcodeChecker`（`0x1000af07c`）强制要求 `0xFDD0` 的 Command Complete payload **前 2 字节必须回显 `[subopcode1, subopcode2]`（`[01 17]`）**，否则直接丢弃事件等待 16s 超时（`STATUS 621` → `reason=108, HCI initialization failed` 无限重启）。`_SRS_ReadVerboseConfigVersionInfoParser`（`0x1000ab2f8`）与 `initVSCmdReadChipConfigVersionInfoCB`（`0x100195a2c`）在 `[01 17]` 后继续读取 3 字节（`u16_le 0x7923` → Sunrise `0x1388` + `u8` 版本），故对 `0xFDD0 [01 17]` 返回 `status=0x00 + {0x01, 0x17, 0x23, 0x79, 0x01}`，且对所有未单独匹配的 `0xFDD0`（`plen>=2`）回显 `{frame[4], frame[5]}` 即可打通初始化 |
| ② | 自动亮度 & 原彩显示开箱即用（`36122d6`） | **✅ 100% 实机通过** | 开机零手动 `sysctl`：`debug.x1e_als_auto: 1`；FastRPC `calls=3210 ok=656 wr=533 ram=294 err=0`；QMI_SNS `ams AG tcs3408` 在线（`colEv=4788`）；`x1e_als_status`: `reports=4785 lux=118.20 cct=6676K`；`CoreBrightness (CBAutoBrightnessEnabled=1, AggregatedLux=125.2)` → `X1EBacklight (Applied=113, Errors=0)` 开箱自动调光生效 |
| ③ | GPU DCVS 默认参数对齐（`36122d6`） | **✅ 100% 实机通过** | 开机默认全部精准对齐：`dcvs_target=35`、`anim_opp=5`（744 MHz）、`dcvs_swap_opp=3`（550 MHz）、`preempt=1`、`slumber=1` |
| ④ | 摄像头 `X1ECameraHost.app` 系统扩展激活（`1ee6338`） | **⚠️ 编译安装 0 报错，差 `lp-sip0` bit 0 解锁 `sysextd`** | 1) 本机 `build-camera-macos.sh` 一次编出 universal（`arm64+arm64e`）`X1ECameraHost.app` 与 `x1e-cam-tool` 并由 `install-camera-macos.sh` 安装就位；<br>2) `systemextensionsctl developer on` 报 `cannot be used if System Integrity Protection is enabled`，`X1ECameraHost --activate` 被 `sysextd` 拒签（`OSSystemExtensionErrorDomain code=8`, `-67050`）；<br>3) **反汇编本机 `systemextensionsctl` 与 `sysextd` 实锤**：两处二进制全部 5 次 `_csr_check` **均只检查 bit 0（`0x1 = CSR_ALLOW_UNTRUSTED_KEXTS`）**，且 `sysextd` 在 `csr_check(0x1)==0` 时直接走 `code signing information: SIP is off, requirement string is "always"` 放行 ad-hoc 签名扩展！当前 `lp-sip0=2050`（`0x802`）刚好缺 bit 0，改为 **`lp-sip0=2051`（`0x803`）** 即可解锁 |
| ⑤ | 放行 `/usr/libexec/dasd` 修复相册同步（`98999fd`） | **✅ `dasd` 调度彻底打通（待 iCloud 鉴权恢复复验拉图）** | `/usr/libexec/dasd` 稳定运行（`PID 146, 0.0% CPU, 21.7 MB RAM`），已成功接管并启动 `501:com.apple.cloudphotod.initialdownload.fastpass`（`TaskID: com.apple.cloudphotod.sync.discretionary`, `CP Score: 0.993320`），彻底消除 `NSCocoaErrorDomain 4097` 与 `BGSystemTaskSchedulerErrorDomain Code=3` 无限退避；当前仅因下方 iCloud 开机 401 报 `CKInternalErrorDomain Code=2011` 待鉴权恢复后验实拉照片 |
| ⑥ | 合盖整机睡眠 S2Idle（`98999fd`） | **⏳ 本轮暂缓实测** | 留待主力问题（蓝牙/摄像头/iCloud）收口后执行 10 秒限时安全实测 |
| **附加** | **开机复现「无法连接 iCloud」深入复查（修正第四轮 `0852def` 验收结论）** | **🎯 抓到 `adid` 无法落盘真根因（`ADIProvisioningEnd -43004`）** | 1) 回查第四轮（`11:19:59`）与本轮（`12:18:10`）完整日志证实：**两轮开机均发生了相同的 `adid` 失败**（第四轮仅看 `tail -n 25` 命中了公开接口 `200`，漏看了前面报错）；<br>2) `X1EEAN` NVMe A/B 持久化（`loaded=2 seq=75→91 fails=0`）、UEFI RTC、`en0 IOPrimaryInterface=Yes` 与 `keybagd`（`user uuid is already set`，未清空 keybag）**本身均正常工作**；<br>3) **真正卡点在 `adid`（`_fpsd`）**：即使在**同一开机周期内**仅执行 `killall adid`（不重启），`adid` 也会再次报 `A4: -45053 / A7: 2 (ENOENT) / A4: -45052 → akd: ADIGetIDMSRouting -45061`，并在 `ADIProvisioningStart succeeded!` 后的 `ADIProvisioningEnd` 报 **`Error: -43004`**；随后 5 ms 内 `adid` 仅靠内存态返回 `Anisette succeeded`，但磁盘 `/var/db/fpsd/adi/adi.pb` 始终为 `0` 字节、`open(RWC____LF)` 后零 `write()` 直接 `close()`；本机补建 `/Users/Shared/adi`（`adid` 已自动改 `drwxrwxrwx@` 并写 xattr）仍无 `.pb` 写出；<br>4) **关键线索**：每次 `adid` 跑完 `ADIProvisioningStart → ADIProvisioningEnd`（含 `12:56:32.834–835` 锁 `adi-gb.lck` 的 1.44 ms 零文件 syscall 窗口），`debug.x1e_ean_status` 的 `writes` 精确增加 `+4`（`4→8→12`）、`seq` 增加 `+8`（`75→83→91`），而 `reads` 始终停在 `1`；需在 Linux 侧核查 `adid` 通过 `IOConnectCallStructMethod` 调用 `AppleKeyStore`/`AppleVPKeyStore`/`X1ESoftwareAES`/`X1EEAN` 哪一步导致 `ADIProvisioningEnd` 返回 `-43004` 且放弃写盘 |

### 2. 回 Linux 第六轮精准待办清单

1. **【P0 · 蓝牙 BT 5.0 扩展广播打通】`tools/stage1-kc/native-bt/X1EBtH4.c`**：
   - 保留 `config/unixnu.toml` 的 `bt_pcie_srs=1 bt-transport-override=1`（实测已成功切回 H4 UART 且全开 BT 5.0 标志）；
   - 在 `X1EBtH4.c` 中：
     - 显式处理 Sunrise VSC `0xFDD0` 子操作码 `[0x01, 0x17]`（`VSC Read Verbose Config Version Info`），返回 `status=0x00` + 5 字节 `{0x01, 0x17, 0x23, 0x79, 0x01}`（对应 `_SRS_ReadVerboseConfigVersionInfoParser` 与 `initVSCmdReadChipConfigVersionInfoCB` 的 `0x7923 → 0x1388`）；
     - 对所有其它未显式匹配的 `0xFDD0`（`plen >= 2`）在合成 Command Complete 事件中**自动回显前 2 字节 `{frame[4], frame[5]}`**（满足 `_SRS_SubOpcodeChecker`），并视初始化后续抓包按需补齐其它 Sunrise `0xFDD0` 子命令（同步补充 `test_bt_h4_coex.c` 单测）。
2. **【P0 · 摄像头 `X1ECameraHost.app` 一键解锁】`config/unixnu.toml` & `tools/stage1-kc/build-kc-x1e.sh`**：
   - 将 `lp-sip0=2050`（`0x802`）改为 **`lp-sip0=2051`（`0x803`，补上 bit 0 `CSR_ALLOW_UNTRUSTED_KEXTS`）**，`build-kc-x1e.sh` 同步 `--lp-sip0 0x803`；
   - 进 macOS 后只需执行 `sudo systemextensionsctl developer on` + `/Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --activate`，`sysextd` 即走 `requirement string is "always"` 放行扩展并接通 Photo Booth / FaceTime。
3. **【P0 · iCloud 跨重启真根因：`adid` `ADIProvisioningEnd -43004` 无法落盘】**：
   - 排查为何 `adid` 每次 `ADIProvisioningEnd` 均报 `-43004` 且不写 `/var/db/fpsd/adi/adi.pb`（始终 0 字节）或 `/Users/Shared/adi/adi-000001F5.pb`，甚至不重启仅 `killall adid` 即丢 Anisette；
   - 重点审计：`X1EEAN`（`eanGetSize`/`eanRead`/`eanWrite`/`eanSwap` 为何 `writes` 每次 `+4` 而 `reads` 始终 `1`）、`AppleVPKeyStore` / `AppleVirtualPlatformXART` / `X1ESoftwareAES`（`NativeAESSoftwareKeysOnly` / UID/GID key / `IOConnectCallStructMethod` 返回值）以及 `adid` 为什么先对 `adi.pb` 做 `getattrlist`/`setattrlist` + `open(RWC____LF)` 却零字节关闭。
4. **【P2 · 相册实拉复验与 S2Idle 10 秒安全实测】**：
   - iCloud `adid` 修复（或重登）后复验 `Photos.app` 完整拉取；
   - 最后执行测项 ⑥ S2Idle 10 秒自动唤醒安全实测。

### 3. Linux 侧接手速查与原始实机铁证摘要

> **Git 同步提示**：本轮验收记录仅从 macOS 提交了 `NOTES.md` 与 `VERIFY-DEV.md`（未打包同步过来的代码改动，保留 Linux 侧独立模块 commit）。若 Linux 本地仍有未 push 的 `e97d317..98999fd`，可直接用以下命令拉取两份文档避免 rebase 冲突：
> ```bash
> git fetch origin
> git checkout origin/dev -- NOTES.md VERIFY-DEV.md
> ```

1. **蓝牙 `0xFDD0` 原始抓包与本机 `/usr/sbin/bluetoothd` 反汇编铁证**：
   - `kern.bootargs`：`bt_pcie_srs=1 bt-transport-override=1` 已生效，`bluetoothd` 输出：
     - `transport override from boot-arg: 1` → `HCI Transport is set to H4`
     - `enableBTSpecAdvertisingSets=1 enableExtendedAdvertising=1 enableExtendedScanning=1 enableExtendedScanHCI=1 maxAdvHandles=8 enableAtomicScanEnable=0`
   - `debug.x1e_bt_hci_log` 每次重启循环：
     ```text
     TX CMD op=0x0c03 len=0 []
     RX EVT 0x0e (CC op=0x0c03 st=0x00) len=4 [01 03 0c 00]
     TX VSC op=0xfdd0 len=2 [01 17] SHIMMED -> status=0x01 payload=0
     ```
   - `bluetoothd` 报错：
     - `HCI expected event 14 with opcode OI_DHCI_VENDOR_OPCODE (0x0000FDD0) timedout, reason is STATUS 621. subopcode: 0x01 -- subopcode2: 0x17`
     - `VSC Read Verbose Config Version Info failed STATUS 621 (status=65535)` → `Bluetooth error - restarting { reason=108, context="HCI initialization failed" }`
   - 本机反汇编（`srs_vsc.c`）：
     - `_SRS_SubOpcodeChecker`（`0x1000af07c`）：要求 CC 事件在 `status` 后至少有 2 字节且等于 `[subopcode1, subopcode2]`，否则丢弃事件致 16s 超时；
     - `_SRS_ReadVerboseConfigVersionInfoParser`（`0x1000ab2f8`）：消费 `[01 17]` 后再读 3 字节（`w1=b[0], w3=b[0]|(b[1]<<8), w2=b[2]`）；
     - `initVSCmdReadChipConfigVersionInfoCB`（`0x100195a2c`）：`w3 == 0x7923` → `chipset = 0x1388`（5000 / Sunrise）。
2. **摄像头 `X1ECameraHost.app` `lp-sip0` 反汇编铁证**：
   - 本机 `/usr/bin/systemextensionsctl`（`0x10000132c`、`0x100002520`）与 `sysextd`（`0x10001f9b4`、`0x1000207c0`、`0x10004cafc`）全部 5 处均为 `mov w0, #0x1; bl _csr_check`；
   - `sysextd` 在 `csr_check(0x1) == 0` 时直接打印 `code signing information: SIP is off, requirement string is "always"` 放行 ad-hoc 签名扩展；当前 `lp-sip0=2050`（`0x802`）改为 **`lp-sip0=2051`（`0x803`）** 即可。
3. **iCloud `adid` `-43004` 落盘失败实机 `fs_usage` + `x1e_ean_status` 铁证**：
   - 同会话仅执行 `killall adid`（不重启）即可 100% 复现：
     - `adid` 启动 → `A4: -45053 / A7: 2 / A4: -45052` → `akd: ADIGetIDMSRouting failed! Error: -45061`
     - `ADIProvisioningStart succeeded!` → `12:56:32.834417–835854` 锁 `adi-gb.lck`（1.44 ms 零文件写入 syscall）→ `ADIProvisioningEnd failed. Error: -43004`
     - 4 ms 后 `adid` 对 `/var/db/fpsd/adi/adi.pb` 执行 `getattrlist → setattrlist → open(O_RDWR|O_CREAT|O_EXLOCK|O_NOFOLLOW) → close()`（零字节未写，`adi.pb` 仍为 `Dec 2 16:27` 的 0 字节），但内存态返回 `Anisette succeeded`；
   - 每次 `adid` 重跑配置，`debug.x1e_ean_status` 精确变化：
     - 开机：`rw=1 loaded=2 slot=1 entries=2 seq=75 reads=1 writes=4 persisted=8 fails=0`
     - 第 1 次 `killall adid` 后：`seq=83 reads=1 writes=8 persisted=16 fails=0`（`writes +4 / seq +8`）
     - 第 2 次 `killall adid` 后：`seq=91 reads=1 writes=12 persisted=24 fails=0`（`writes +4 / seq +8`，`reads` 始终为 `1`）
   - `keybagd` 开机日志显示 `user uuid is already set`（keybag 未清空）；`AppleNVMeEANUC` 持有者为 `suhelperd`，`adid`（`_fpsd`）仅链接 `IOKit`（`IOServiceMatching`/`IOServiceOpen`/`IOConnectCallStructMethod`）。

---

## 十二、2026-12-16 第六轮修复记录（Swarm 三路二进制深挖 + Claude Opus 5.5 关键审核）与实机复测清单

> 本轮由 Swarm 三路并行 worker 基于 `/mnt/macos-sys` 原版 macOS 27.3 系统二进制（`bluetoothd`、`com.apple.cmio.registerassistantservice`、`sysextd`、`adid`、`FairPlayIOKit`、`AppleS8000AESAccelerator`、`AppleVirtualPlatformXART`）完成二进制级定位与修复，并经 **Claude Opus 5.5** 重点审核（修掉 `X1ESoftwareAES` 合成密钥 bit-31 截断隐患并补齐 AES-CTR 非 16B 尾块）后重编 `kc-x1e.macho` + `kc-x1e.macho.adt`（`lp_sip0=0x803`）部署至 `/boot` ESP，并同步更新 macOS Data 卷上的 `disabled.plist`（启用 `com.apple.fairplayd`）与摄像头 userspace 源码。

### 测项 ①（P0）：蓝牙 Sunrise `0xFDD0` 打通与 BT 5.0 扩展广播 / AirDrop（`f5eff89`）
- **改动摘要**：补齐 `0xFC1A`、`0xFDD0 [01 17]`（`{01 17 23 79 01}`）、`0xFDD0 [07 04]`（HFP WBS）与所有未单独匹配 `0xFDD0`（`plen>=2`）的 2 字节 `{sub1, sub2}` 回显；311 项 ASan/UBSan 单测（clang + gcc）全过。
```bash
# 1. 确认 bluetoothd 已走 H4 UART、启用 BT 5.0 扩展广播，且彻底消除 STATUS 621 / reason=108 重启循环
log show --last 5m --predicate 'process == "bluetoothd" && (eventMessage CONTAINS "transport override" || eventMessage CONTAINS "HCI Transport" || eventMessage CONTAINS "enableBTSpecAdvertisingSets" || eventMessage CONTAINS "STATUS 621" || eventMessage CONTAINS "restarting" || eventMessage CONTAINS "Server.LE.Advertise")' --style compact | tail -n 50

# 2. 检查 HCI 抓包中 0xFDD0 [01 17] 返回 status=0x00 且后续已下发标准 BT 5.0 扩展广播（0x2035/0x2036/0x2037/0x2039）与扩展扫描（0x2041/0x2042）
sysctl -b debug.x1e_bt_hci_log | grep -E "0xfdd0|0xfc1a|0x2035|0x2036|0x2037|0x2039|0x2041|0x2042|st=0x0c" | tail -n 50

# 3. 实测蓝牙开关、设备配对连接（耳机/键鼠）与 AirDrop 双向发现和传输
```

### 测项 ②（P0）：摄像头 `X1ECameraHost.app` 解锁激活与 Photo Booth 出图（`c5b63b9`）
- **改动摘要**：
  1. `lp-sip0=2051`（`0x803`）解锁 `systemextensionsctl developer on` 与 `sysextd` SIP-off 放行路径；
  2. 新增 `com.apple.security.application-groups = ["com.x1e.camera"]`（修复 `registerassistantservice` `verifyMatchingAppGroup:YES` 否则会报 `OSSystemExtensionErrorValidationFailed code=9`）；
  3. 修复 `X1ECameraHost.mm` 失败时错误返回退出码 `0` 的问题。
> **重要**：由于 `X1ECameraExtension.entitlements` 已补齐 `application-groups`（源码已同步至 macOS 盘项目目录），本轮**务必先重新执行 `build-camera-macos.sh` 与 `install-camera-macos.sh`**，再激活扩展！
```bash
# 1. 确认 SIP 已带 bit 0 (0x803)
csrutil status
nvram -p | grep -i sip || true
sysctl kern.bootargs | grep -o 'lp-sip0=[0-9]*'

# 2. 开启系统扩展开发者模式
sudo systemextensionsctl developer on

# 3. 重新编译并安装含 application-groups 权限的新版 X1ECameraHost.app
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/stage1-kc/native-camera/userspace"
bash ./build-camera-macos.sh
sudo bash ./install-camera-macos.sh

# 4. 以当前普通登录用户身份激活扩展（不要加 sudo！）
/Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --activate
# 若提示需用户批准：前往「系统设置 → 通用 → 登录项与扩展 → 相机扩展」允许 X1ECameraHost

# 5. 验收扩展状态、AVFoundation 枚举与 Photo Booth / FaceTime 实拍画面
systemextensionsctl list
x1e-cam-tool --list --probe
open -a "Photo Booth"
```

### 测项 ③（P0）：iCloud 跨重启 `adid` 落盘与 `FairPlayIOKit` + `X1ESoftwareAES` + `fairplayd`（`430d0cb`）
- **改动摘要**：KC 引入 `com.apple.driver.FairPlayIOKit`（99 kexts、0 符号冲突）、`X1ESoftwareAES` 补齐 AES-ECB（`op=2/3`）/ AES-CTR（`op=4/5`）/ `getSupportedOptions()=0x1d` / `debug.x1e_aes_status`、且已预先在 macOS Data 卷 `disabled.plist` 启用 `com.apple.fairplayd`（注册 `HostSpecialPort 17`）。
```bash
# 1. 检查 FairPlayIOKit、X1ESoftwareAES（ECB/CTR/errs=0，XART selector 2000 正常）、X1EEAN 与 fairplayd 状态
ioreg -l -c com_apple_driver_FairPlayIOKit | head -n 30
sysctl debug.x1e_aes_status debug.x1e_ean_status
sudo launchctl print system/com.apple.fairplayd | head -n 35

# 2. 检查 adid 预配是否成功且 /var/db/fpsd/adi/adi.pb 已写入真实非零字节（彻底消除 -43004）
ls -la /var/db/fpsd/adi/ /Users/Shared/adi/
log show --last 5m --predicate '(process == "adid" || process == "akd" || process == "fairplayd") && (eventMessage CONTAINS "Provisioning" || eventMessage CONTAINS "43004" || eventMessage CONTAINS "45061" || eventMessage CONTAINS "Anisette" || eventMessage CONTAINS "FairPlay")' --style compact | tail -n 50

# 3. 验证杀掉 adid（同会话）及完整重启后均不再丢失 iCloud 登录态，且 Photos.app 真实拉取 iCloud 照片
sudo killall adid && sleep 3 && ls -la /var/db/fpsd/adi/
open -a Photos
# 若 fairplayd 出现异常刷日志可随时回退禁用：sudo launchctl disable system/com.apple.fairplayd
```

### 测项 ④（P2 · 全部主力通过后）：合盖整机睡眠 S2Idle 10 秒安全实测
沿用第十章测项 ⑥ 命令（`sudo sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10 && pmset sleepnow`），验完主力三项后单独执行。

---

### 2026-12-16 19:03 实机复测追加记录（测项 ② 摄像头触发 `WindowServer` 无限 respring 与紧急止血）
- **已验证通过项**：
  - `lp-sip0=2051 (0x803)` + `application-groups` 已成功解锁 `systemextensionsctl developer on` 与 `X1ECameraHost --activate`，`com.x1e.camera.extension` 已注册为 `activated_enabled`；
  - `x1e-cam-tool` 连续运行 4 次正常且未引发崩溃；
  - 打开 `Photo Booth` 后，内核摄像头驱动完整跑通：`[x1e-cam] stage1 OK` → `stage2 OK cciVer=0x10070000 OV02C10 chipId=0x560243` → `stage3 OK smmuCb=69` → `stage4 STREAMING 1928x1092@30 RAW10 pat=0 cb=69`。
- **新发现阻断项（P0：`WindowServer` 隐私指示灯 `CASecureIndicatorLayer` `SIGABRT`）**：
  - **现象**：`Photo Booth` 刚开启摄像头推流，`WindowServer` 立刻崩溃退出（`SIGABRT`）并踢回登录界面；此后每次重新登录约 10–12 秒后系统会话都会再次触发 `[x1e-cam] stage1..4 STREAMING`，导致 `WindowServer` 反复 `SIGABRT` 陷入无限 respring 死循环（`WindowServer-2026-12-16-190310/190334/190358/190421*.ips`）。
  - **崩溃栈**：`SkyLight system_status_indicator_enqueue_update_active_indicator_with_media_state(PKGMediaIndicatorState)` → `PKGSystemStatusIndicatorsRebuildIfNeeded` → `QuartzCore -[CASecureIndicatorLayer _copyRenderLayer:layerFlags:commitFlags:] +340` → `+[NSException raise:format:]` → `libswiftCore _swift_exceptionPersonality` → `swift::fatalError` → `abort()`。
  - **根因**：当前 ADT 将机型伪装为带 OLED/灵动岛的 `Mac17,11`（`proled_k114=True`），macOS 27 在摄像头激活时尝试通过 **ExclaveOS 硬件安全隐私灯（`SILManagerComponent` / `secureindicatorassets`）** 渲染 `CASecureIndicatorLayer`；骁龙平台缺少 ExclaveOS/SIL 硬件，`QuartzCore` 直接抛异常炸毁 `WindowServer`。
- **紧急止血（2026-12-16 19:52 已在 Linux 侧完成）**：
  - 读写挂载 macOS Data 卷，将 `/Library/SystemExtensions/db.plist` 中 `com.x1e.camera.extension`（`299D1DA4-F014-4E48-8A9F-A44848276989`）状态改为原生卸载态 `terminated_waiting_to_uninstall_on_reboot`，重启进 macOS 后 `sysextd` 自动卸载该扩展、恢复正常桌面。
  - **注意**：在解决 `CASecureIndicatorLayer`（Exclave SIL）问题前，**不要再次运行 `X1ECameraHost --activate`**；如需验证摄像头抓图，仅使用不走 CMIO 隐私灯的 `x1e-cam-tool`。

---

## 十三、2026-12-16 第七轮修复记录（Swarm 四路深挖 + Claude Opus 5.5 终审修复）与实机复测清单

> 本轮围绕蓝牙/AirDrop、盒盖深度睡眠（S2Idle Phase 0）、GPU 动画卡顿（衔接崩溃前 `53490007` 会话）与短信/FaceTime/电话四条主线并行排查与修复，并经 **Claude Opus 5.5 (High)** 终审（已全部合入终审提出的 **B1 Wi-Fi 醒后防丢 MSI**、**W1 `debug.x1e_lid_hid_suppress` 逃生开关**、**W3 BT park 超时防 GENI 并发 RMW**、**W5 WindowServer 重启重置 `fOnScreenSwapID`**），全量 6 组 ASan/UBSan 单测（325 项蓝牙 + Clamshell + DisplayPacing + TLMM HID IRQ + GPU Slumber + GPU DCVS）通过，`KC_ONLY=1` 零冲突重编 `kc-x1e.macho`（`First-Fit Decreasing` 重排 `--native` 消除 `__DATA` 空洞碎片）并已部署至 `/boot` ESP，同时同步 `prepare-frontend.py` / `VERIFY-DEV.md` / `NOTES.md` 至 macOS 盘项目目录。

### 测项 ①（P0）：蓝牙 `0xFDD0 [01 17]` `0x85 (BCM_4355)` 永久修复与 BT 5.0 扩展广播 / AirDrop「所有人」
- **改动摘要**：`tools/stage1-kc/native-bt/X1EBtH4.c` 将 `0xFDD0 [01 17]` 返回字节 `0x23u -> 0x85u`（对齐 `bluetoothd` `0x100195b08` 查表 `BCM_4355`），并经反汇编确认 `[06 17]`/`[06 01]` 走通用 2 字节回显即可（325 项单测通过）。
- **结论同步**：同账号 AirDrop（「仅限联系人 / 我的设备」）确受限于 Apple 服务端对无硬件 SEP 的 ARM64 设备返回 `FTErrorDomain 6001 / ServerRegistrationUnsupported` 导致 IDS 账户失活，与蓝牙/AWDL 驱动无关；蓝牙修通后可验证 **蓝牙 `State: On`、耳机/外设连接、本地 BLE 扩展广播与 AirDrop「所有人」双向发现**。
```bash
# 1. 确认蓝牙已自动拉起为 State: On、Chipset: BCM_4355，且无 STATUS 621/reason=108/3602 循环重启
system_profiler SPBluetoothDataType | head -n 25
sysctl -b debug.x1e_bt_hci_log | grep -E "0xfdd0|0x2035|0x2036|0x2037|0x2039|0x2041|0x2042|st=0x0c" | tail -n 30

# 2. 确认 LeBroadcaster 不再报 Stack is not ready
/usr/bin/log show --last 3m --predicate 'process == "bluetoothd" && (eventMessage CONTAINS "Server.LE.Advertise" || eventMessage CONTAINS "enableBTSpecAdvertisingSets" || eventMessage CONTAINS "setChipset" || eventMessage CONTAINS "reason=")' --style compact | tail -n 30
```

### 测项 ②（P0）：GPU 动画卡顿优化（Slumber 3000ms + DCVS OPP7/5 + 智能三缓冲释放 + Sidecar UBWC `'&BGA'`）
- **改动摘要**：
  1. **KC 内核已生效**：亮屏 Slumber 阈值 `500ms -> 3000ms`（息屏仍秒进 Slumber）+ 新增可写 `debug.x1e_gpu_slumber_ms`；唤醒轮询前 20 次改 `IODelay(10)` 渐进退避并静默 warm-wake `IOLog`；`wakeOpp=7` / `anim_opp=7` / `swap_opp=5`（均 `ACV=0`）；`inputActive` `250ms -> 450ms`、`swapHoldNs` `80ms -> 150ms`；`X1ESwapWait` 在 `release=0` 下新增 `canReleaseRetiredSwapDuringLatch`（仅安全放行已下屏旧三缓冲帧，带 WindowServer 重启防误放守卫）。
  2. **Metal 前端（5 秒增量重编）**：`tools/stage4-native-metal/prepare-frontend.py` 已补全 G4e Sidecar UBWC 4.0 对 macOS 27.3 主屏 FourCC `'&BGA'` (`0x26424741u`) 匹配，并给 `x1e_ws_async_commit` 加 64× `thread_local` 节流。
```bash
# 1. 验证新 KC 默认 GPU 参数与 X1ESwapWait safeRel 计数
sysctl debug.x1e_gpu_slumber debug.x1e_gpu_slumber_ms debug.x1e_gpu_anim_opp debug.x1e_gpu_dcvs_swap_opp
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EPresentLatch|X1ESwapWait|X1EDpuUbwc"

# 2. （5 秒增量重编 Metal 前端，解锁内置屏 Sidecar UBWC 4.0 扫描输出）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/stage4-native-metal"
bash ./rebuild-frontend-local-mac.sh --install
# 同步共享 AIR Shader 缓存（减少首次动画实时编译卡顿）
bash ./sync-shared-air-cache.sh || true
sudo mkdir -p /private/var/tmp/NativeAdrenoMetal.cache && sudo chown _windowserver:wheel /private/var/tmp/NativeAdrenoMetal.cache

# 3. 热测 Smart 异步提交（Mode 1：仅卸载非全屏重模糊/阴影，主屏仍 inline）与内置屏 Sidecar UBWC 4.0
echo 1 | sudo tee /Library/GPUBundles/x1e_ws_async_commit
# 仅在未接外接 DP 的内置屏下先热测（默认仍为 0；若出现花屏/冻屏立即切回 =0）：
sudo sysctl debug.x1e_dpu_ubwc=2
# 触发调度中心/缩放/窗口拖动动画后检查 ubwcFlips>0、hits>0、err0=0、err1=0、fb=0：
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EDpuUbwc|X1EPresentLatch|X1ESwapWait"
# 回退命令：sudo sysctl debug.x1e_dpu_ubwc=0 && sudo rm -f /Library/GPUBundles/x1e_ws_async_commit
```

### 测项 ③（P1）：盒盖防误触 + S2Idle Phase 0 三路中断静音（10s 安全实测）
- **改动摘要**：
  - `X1EClamshellPolicy.h` + `X1EGopDisplay.cpp` 解耦物理去抖合盖与 `gX1EClamshellEnable`，默认 `x1e-lidd` 模式下合盖立即屏蔽内置键鼠防误触（附 `debug.x1e_lid_hid_suppress=0` / `x1e-lid-hid=0` 逃生开关）；
  - 堵死 S2Idle 3 路误唤醒源：TLMM HID `INTID 240`（`SnapI2CHID`/`X1ETlmmHidIrq`）、BT UART14 `INTID 838`（`X1EBluetooth`）、Wi-Fi PCIe4 iMSI `INTID 173`（`X1EWifi`，仅写 `0x82C` 不关 `0x828` 且醒后强制重扫防丢包）+ `X1ENVMeBlock` 睡前 `FLUSH`。
```bash
# 1. 确认合盖键鼠屏蔽开关在线（若霍尔异常可立即设为 0 逃生）
sysctl debug.x1e_lid_open debug.x1e_clamshell debug.x1e_lid_hid_suppress

# 2. 10 秒安全 S2Idle 实测（SBSA 45s/90s 看门狗护航）
sudo sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10
pmset sleepnow
# 约 10 秒自动醒来后检查唤醒原因（预期 last_reason=timer(5)、last_ms≈10000、aborts=0）与 Wi-Fi/BT 睡眠遥测：
sysctl machdep.x1e_sleep
sysctl debug.x1e_wifi_stats debug.x1e_bt_stats | grep -i sleep
# 测试完恢复默认：sudo sysctl -w debug.x1e_sleep_enable=0
```

### 测项 ④（P1 · 2 分钟终裁）：第六轮 `FairPlayIOKit` + `fairplayd` + `adi.pb` 就绪后的 `identityservicesd` 首测
- **背景**：第六轮已彻底打通 `adi.pb` (670B) + `X1EEAN` 持久化 + `fairplayd`（iCloud 照片已跨重启稳定），且已确认 `/private/var/db/keybags/persona.kb` 仅是例行续写而非重建；但尚未在新环境下复测 `identityservicesd`。**切勿移出 `k27-deny-exec` 中的 `/usr/libexec/mobileactivationd`**（否则 10s 崩溃循环 + 登录挂死）。
```bash
# 1. 确认 fairplayd / fairplaydeviceidentityd / apsd / adid 均在线且 adi.pb 非零
ls -la /var/db/fpsd/adi/adi.pb
ps aux | grep -E "fairplayd|fairplaydeviceidentityd|apsd|adid|identityservicesd" | grep -v grep

# 2. 临时关闭代理（或将 *.apple.com,*.icloud.com,*.ess.apple.com,*.push.apple.com 加直连白名单），
#    记录前后 AES 计数，在「信息 / FaceTime」尝试登录一次，随后抓取终裁日志：
sysctl debug.x1e_aes_status
/usr/bin/log show --last 2m --predicate 'process IN {"identityservicesd","apsd","fairplayd","fairplaydeviceidentityd"}' --style compact | grep -E "6001|ServerRegistration|Absinthe|NAC|validation|BAA|25300|container-message-protection|Result status code|ServerErrorDetail" | tail -n 60
```
- **判读**：若 `container-message-protection-key (-25300)` 已消失但 Apple 服务端仍明确返回 `6001 ServerRegistrationUnsupported`，即可正式定性为 **ARM64 无硬件 SEP BAA 硬边界**（建议退出「信息」与「FaceTime」账号消除弹窗，不影响 iCloud/照片，如需短信收发可用真 MacBook 搭 BlueBubbles）。

---

## 十四、2026-12-16 第七轮实机验收结果与第八轮回 Linux 精准修复清单

> **实机环境**：macOS 27.3 (`26C60`) / Round 7 KC（`debug.x1e_gpu_slumber_ms=3000`、`debug.x1e_lid_hid_suppress=1`、`0xFDD0 [01 17] -> 0x85 (BCM_4355)` 均已实机确认生效）。
> **本轮核心突破**：通过 `sudo sysctl -w debug.x1e_bt_vsc_rule="default=00"` 热验证，**蓝牙首次实现 `State: On` + `Chipset: BCM_4355` + `LMPv 13 (5.4)` + BT 5.0 扩展广播（`0x2036`/`0x2037`/`0x2039` + `0x2035` 自动注入全 `st=0x00`）稳定在线**；同时记录下 **20:49 登录界面冻屏 + `slumber fail=97`** 与 **`X1ESwapWait safeRel=0`** 两项关键新线索供第八轮回 Linux 收尾。

### 1. 第七轮 4 项验收汇总

| 测项 | 实机结论 | 关键证据 |
|---|---|---|
| **① 蓝牙 (`0xFDD0` + `BCM_4355`)** | **根因彻底打通（热改 `default=00` 已 `State: On`），需回 Linux 固化 + 补 `[04 01] -> 0x2042` 翻译** | 默认 `default=01` 下：`Chipset changed to BCM_4355` 已生效，但 20 ms 后因 `0xFDD0 [04 01]`（`_SRS_LESetScanEnable`）收到 `status=0x01` 触发 `Reset scan in LE_Scan: STATUS 701` → `Bluetooth error - restarting { reason=701 }`（每 10 s `exit(1)`）。热改 `debug.x1e_bt_vsc_rule="default=00"` 后立稳：`State: On`、`Chipset: BCM_4355`、`LMPv 13 (5.4)`、`Firmware: v252 c0`、已配对 AirPods 加载、`LeBroadcaster.mm::stackDidStart() -- status = OI_OK`，且 `0x2036`/`0x2037`/`0x2039`（自动注入 `0x2035`）全部 `st=0x00`；但 `[04 01]` 被合成吞掉导致 `scan_active=0`、未向 WCN7851 下发 `0x2042`。 |
| **② GPU 动画 / Slumber / Metal 前端** | **基础链路稳，新发现 `slumber fail=97` 与 `safeRel=0`；Metal 前端已在 macOS 编好待 `--install`** | 2.5 小时连续运行：`debug.x1e_gpu_slumber=1`、`slumber_ms=3000`、`anim_opp=7`、`dcvs_swap_opp=5`、`dcvs_target=35`、`compute_boost=11`；`X1EPresentLatch`: `on=1 done=114620 t1=101647 t2=12896 t3+=77 max=7 timeouts=0 late=0`；`X1ESurfFence`: `on=1 hits=114617 misses=3 saved=114617`；`X1EDpuUnderrunCount=0`。**新异常**：① `debug.x1e_gpu_slumber_stats`: `entries=175 wakes=175 warm=175 cold=0 fail=97 last_sleep_ms=15213 total_sleep_ms=5356107 last_wake_us=5310 max_wake_us=5908`（Slumber 失败率 ~35%）；② `X1ESwapWait`: `release=0 calls=568 nonblock=437178 busy=435 released=85588 latchReleased=0 latchHeld=217433 relbuf=115994 safeRel=0`（11.4 万帧从未触发 `canReleaseRetiredSwapDuringLatch`）。Metal 前端已在 macOS 本地跑通 `rebuild-frontend-local-mac.sh`（14s，PAC 重写 `PASS`，签名通过），尚待执行 `--install`。 |
| **③ 合盖 HID 抑制 + S2Idle** | **驱动开关全部在线；10 s S2Idle 待蓝牙固化后补测** | `debug.x1e_lid_open=1`、`debug.x1e_clamshell=0`、`debug.x1e_lid_hid_suppress=1`、`debug.x1e_hid_irq=2`、`x1e-lidd --verbose` 正常在线；`machdep.x1e_sleep` 就绪（`enable=0 count=0`）。因蓝牙默认 10 s 重启死循环可能干扰 S2Idle，建议第八轮修完蓝牙后再跑 10 s `pmset sleepnow`。 |
| **④ `identityservicesd` / FairPlay / AES / EAN** | **底层全部健康在线（GUI 2 分钟登录终裁待实操）** | `debug.x1e_aes_status`: `calls=4445 cbc=4445 hw=4445 sw=0 errs=0`；`debug.x1e_ean_status`: `rw=1 loaded=2 slot=1 entries=2 seq=171 reads=1 writes=5 persisted=10 fails=0`；`adid`/`apsd`（Albert 证书已 `Provisioned`）/`fairplayd`/`fairplaydeviceidentityd`/`identityservicesd`（`iMessageSupported: YES`，密钥对已加载，未见 `6001`）持续在线 2.5 小时。 |

---

### 2. 新增问题记录：20:49–20:51 登录界面冻屏（强行重启，无 `.ips` / 无 panic）

> 注意区分较早的 **19:03–19:04** 8 次 `WindowServer` `SIGABRT`（`WindowServer-2026-12-16-1903/1904*.ips`，由 Photo Booth 激活 `com.x1e.camera.extension` 触发 `CASecureIndicatorLayer` 断言，当前 `systemextensionsctl list` 已为 `0 extension(s)`，不再复发）。

- **现场症状（用户确认）**：20:49 启动进到登录界面后，**画面完全卡住，键盘与触控板均无响应**，最终长按电源键于 `20:51:01` 强行断电重启。
- **精确日志证据（`launchd.log.1` + unified log）**：
  1. `20:49:36.988`：`WindowServer[167]` 正常启动（`x1e-free-wakeup: enabled at 90 Hz`）。
  2. `20:49:44.211`：`X1EI2CHID` 异常——先在 `20:49:39` 发布 multitouch（`stack 0x1`），随后打印 `rejected 44 errors 1250 nacks 0 reinits 1250; bus ok 0 timeouts 0 cancels 0 aborts 0` 且 `multitouch device not published, stack 0x0`，整次启动 `keyboard dispatched` 为 0。
  3. `20:49:45.545`：`SecurityAgent[353]` 进入登录界面（未登录）。
  4. `20:50:22..20:50:34`：`WindowServer[167:2b1]` `IOMFB: SwapSetGainMap` 帧间隔从 ~300 ms 持续恶化至 400 ms → 630 ms → 886 ms（最后一帧 `20:50:34.204`）。
  5. **`20:50:35.061`**：`WindowServer[167:2b1]` 打印 `Display 1 commitBrightness sdr: -1 ... ambient lux: 9.1` 后**主线程卡死不返回**（此前连续 14 次均在 2–12 ms 内输出 `Failed to set ambient brightness property` + `swap brightness`；此次之后到 `20:50:38.780` 日志落盘截断再无任何 `WindowServer` 输出）。
  6. `20:50:38..20:51:01.098`：`launchd.log.1` 持续活跃直至强行断电，**无 `WindowServer` 退出/信号记录、无 `.ips`、无 panic**。
- **高度关联嫌疑**：
  1. **GPU Slumber 默认开启且本轮实测 `fail=97`（35% 失败率）**：登录界面稀疏刷新恰在 Slumber 进/出临界态，若 `gCp.lock` / GMU 唤醒异常拖慢 GPU fence 或阻塞 `XnuDisplay` / `IOMobileFramebuffer` `IOWorkLoop`，`WindowServer` 调用 `commitBrightness` 进入 `IOMFB` gate 即会永久挂死。
  2. **`X1EI2CHID` 冷启偶发 bus `errors 1250 / reinits 1250` 未恢复**，叠加导致登录界面键鼠同步失灵。

---

### 3. 第八轮回 Linux 精准修复清单

#### 任务 A（P0 · 蓝牙彻底毕业）：`tools/stage1-kc/native-bt/X1EBtH4.c` 补齐 8 个 `0xFDD0` 子码 + `[04 01]` 翻译为标准 HCI `0x2042`

已直接反汇编 `/usr/sbin/bluetoothd` (`arm64e`) 验证全程实际出现的 **全部 8 个 `0xFDD0` 子码**（除 `[01 17]` 外均走 `_SRS_GenericEventParser`，期望 `status=0x00` + 2 字节 `[subop1, subop2]` 回显）：

| 子码 (`frame[4..5]`) | `bluetoothd` 地址与函数签名 | 实机行为与第八轮处理方案 |
|---|---|---|
| `[01 17]` | `0x1000bf2d0` `_SRS_ReadVerboseConfigVersionInfo` | **保持第七轮实现**：返回 `status=0x00` + `{0x01, 0x17, 0x85, 0x79, 0x01}`（`BCM_4355`）。 |
| `[07 04]` | `0x1000a6afc` `_SRS_WriteWBSEnable` | **保持第七轮实现**：返回 `status=0x00` + `{0x07, 0x04}`。 |
| **`[04 01]`** | `0x1000b3da4` `_SRS_LESetScanEnable(uint8_t enable, uint8_t filter_dup, uint8_t p2, uint8_t p3, uint8_t p4, uint16_t duration_le, uint16_t period_le, BT_VSC_COMPLETE_CB)` | **致命阻断（`reason=701` 元凶）+ BLE 扫描开关**。<br>实测 11 字节负载 `frame[4..14]` 布局：<br>`[0..1]=04 01`, `[2]=enable (0/1)`, `[3]=filter_dup (0/1/2)`, `[4..6]=SRS flags (01 02 01)`, `[7..8]=duration_le`, `[9..10]=period_le`。<br>**修复方案**：截获 `0xFDD0 [04 01]`（`plen >= 11`），**原地改写并下发标准 BT 5.0 HCI `0x2042`（`LE Set Extended Scan Enable`，6 字节参数：`[enable, min(filter_dup,2), dur_lo, dur_hi, per_lo, per_hi]`）给 WCN7851**，同时记录 pending 标记；在 RX 路径收到 `0x2042` 的 Command Complete 时，将其改写回 `op=0xFDD0`、`status=cc_status`、payload=`{0x04, 0x01}` 上报给 `bluetoothd`（既零 credit 错位，又真正开启 WCN7851 BLE 扫描并同步更新 `scan_active` / 2.4GHz Coex）。 |
| `[06 17]` | `0x1000a9a48` `_SRS_WriteLELocalSupportedFeatures` | 返回 `status=0x00` + `{0x06, 0x17}`。 |
| `[06 01]` | `0x1000b52e8` `_SRS_LEAddIrk` | 返回 `status=0x00` + `{0x06, 0x01}`。 |
| `[01 07]` | `0x1000b3580` `_SRS_SetMinAFHLeChannels` | 返回 `status=0x00` + `{0x01, 0x07}`。 |
| `[01 0c]` | `0x1000b2d24` `_SRS_WriteNumOfCompletedPackets` | 返回 `status=0x00` + `{0x01, 0x0c}`（消除 `MUC - failed to create RRA STATUS 103`）。 |
| `[04 13]` | `0x1000b5dd8` `_SRS_LeClearAdvancedMatchingRules` | 返回 `status=0x00` + `{0x04, 0x13}`。 |
| `[04 16]` | `0x1000b6828` `_SRS_LEClearDevicesFromMatchingAddressList` | 返回 `status=0x00` + `{0x04, 0x16}`。 |

- **保持 `default=01`**（对未白名单的 `Read*` SRS VSC 仍安全返回 `status=0x01` + 2 字节回显，避免长度不符解析错乱），并在主机单测中新增这 7 组子码与 `[04 01] <-> 0x2042` 双向改写单测。
- 顺带将最新 `tools/stage1-kc/native-bt/X1EBtH4.c` 等全部改动同步到 macOS 盘项目目录，避免双边源码漂移。

#### 任务 B（P0 · 稳定性）：排查 GPU Slumber `fail=97`（35% 失败率）与 20:49 登录界面冻屏
- 检查 `tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp`（`enterSlumberLocked` / `wakeFromSlumberLocked`）与 `X1EAdrenoGmu.cpp`（`x1eGmuPowerDownToSlumber` / `x1eGmuPowerUpFromSlumber`）：
  1. 在 `slumberFailures` 递增点补充细分计数（区分 `powerDown` 失败 / `powerUp` 失败 / `ringInit` 失败）与限频日志，定位为何 2.5 小时内出现 `fail=97`；
  2. 审计 `wakeFromSlumberLocked()` 与 `XnuDisplay` `commitBrightness` / `IOWorkLoop` 之间是否存在锁序或无限等待，确保 Slumber 失败时绝不卡死 `WindowServer`；
  3. 同步排查 `SnapI2CHID` 冷启偶发 `errors 1250 / reinits 1250` 后 `multitouch device not published, stack 0x0` 且键盘无响应的恢复路径。

#### 任务 C（P1 · 动画优化核查）：排查 `X1ESwapWait safeRel=0`
- 核查第七轮新增的 `canReleaseRetiredSwapDuringLatch` 触发条件为何在 2.5 小时 / 114,620 帧下 `safeRel` 始终为 `0`（是否条件过严或被其他分支短路）。

#### 任务 D（P1 · 回归测试）：第八轮 KC 上机后补跑
1. 不加任何 `sysctl` 覆盖，确认蓝牙直接 `State: On`、`Chipset: BCM_4355`、`0x2042 st=0x00`、`scan_active=1`，可扫描并连接周围 BLE/经典外设，实测 AirDrop「所有人」双向发现；
2. 确认 `debug.x1e_gpu_slumber_stats` `fail` 归零（或大幅下降），再执行 10 s S2Idle 实测（`debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10` + `pmset sleepnow`）；
3. 若尚未安装第七轮 Metal 前端，在 macOS 补跑 `rebuild-frontend-local-mac.sh --install` + `sync-shared-air-cache.sh` 并热测 `debug.x1e_dpu_ubwc=2`。

---

## 十五、2026-12-16 上游大更新（`085c848` / `bf82e68` / `b7eb8dd`）合并分析与 Linux 接手清单

> **Git 同步提示（仅从 macOS 推送 `NOTES.md` 与 `VERIFY-DEV.md`）**：
> 本次同样保留 macOS 侧未打包的零散代码改动不入 commit（避免把不完整子集提交进 `dev` 并触发 macOS APFS `X1ECameraAbi.h` / `X1ECameraABI.h` 大小写碰撞）。切回 Linux 后，直接用以下命令同步文档、备份第 5–7 轮本地提交并合并上游：
> ```bash
> # 1. 在 Linux 本地 dev 先拿回最新文档并留存一个同步提交（或合入当前文档）
> git fetch origin
> git fetch upstream
> git checkout origin/dev -- NOTES.md VERIFY-DEV.md
> git add NOTES.md VERIFY-DEV.md && git commit -m "【验收记录】【同步】拉回第七轮实测结论与上游 b7eb8dd 合并接手清单"
>
> # 2. 同步 main 并先把完整 dev 推送备份（避免双机再漂移）
> git branch -f main upstream/main
> git push origin main
> git push --force-with-lease origin dev   # 注意：仅确认 origin/dev 上新增的只有本轮两份已拉回的文档后再推
>
> # 3. 在 Linux（大小写敏感文件系统）上合并上游
> git merge upstream/main
> ```

### 1. 上游 3 个新提交核心变更（`3563c00..b7eb8dd`）

| 提交 | 内容摘要 | 对本仓库的影响 |
|---|---|---|
| `085c848` | DarwinBoot 8 GiB 窗口高端优先分配 + 低地址回退（#4，`patches/efi/darwinboot-window-30gib.patch`） | 需在 Linux 重编 `DarwinBoot.efi` 后部署。 |
| `bf82e68` | **+36,540 行 / 79 文件**：① XNU 补丁 `0040`（用户态 ANE `chip-id=0x8132`）、`0041`（26C60 launch constraints）、`0042`（`CONFIG_VOLFS`）；② 多配置 `legacy` / `26C60` / `26C60-control` 构建与验证脚本（`x1e-profile.sh` / `kc_layout_x1e.py` / `verify_26c60.py` / `deploy-esp.sh --kc-profile` / `X1E_IOMFB_26C60`）；③ 完整电池健康 + 80% 充电上限 + 最小 `AppleSMC` 替身（`X1EAppleSmc.h` / `X1EBattery.h` / `tools/macos/{x1e-smc-boot.sh,com.x1e.smc-enable.plist,x1e-battery-set.c,x1e-powerlog.sh}`）；④ 独立 `X1ECamera` kext（含物理隐私开关 GPIO 99 / 隐私灯 GPIO 110）+ `tools/stage5-camera/`（CMIO 使用 `'usb '` 彻底规避 `CASecureIndicatorLayer` 崩溃）；⑤ 实验性 Hexagon CDSP NPU + ANE Bridge（`native-cdsp/` + `tools/cdsp-npu/`）；⑥ Metal AIR 函数常量元数据缓存（`prepare-air-sources.py` `X1EFcCache`）；⑦ 修复 `build-kc-x1e.sh` `NET_SRC` → `NET_HEADERS`（#2）。 | 与我们 `dev` 在**电池/SMC、摄像头、`build-kc-x1e.sh`、`config/unixnu.toml`** 存在功能级重叠，合并时需按第 2 节逐项裁决。 |
| `b7eb8dd` | 更新三语文档与 12 月 16 日实测数据（Metal 20,999 / OpenCL 15,984），新增 `tools/board-info.py` 与 `tools/stage4-native-metal/probes/layer_formats.m`（#5、#7）。 | 仅 `docs/*/architecture.md` 与我们 `dev` 有文本冲突，合并双方条目即可。 |

### 2. Linux 侧 `git merge upstream/main` 五处关键裁决

1. **摄像头与 `X1ECameraAbi.h` / `X1ECameraABI.h` 大小写冲突（必处理，否则回 macOS 会撞车）**：
   - **推荐方案 A（采用上游独立 `X1ECamera` + `tools/stage5-camera/`）**：移除 `dev` 在 `X1EGopDisplay.cpp` 中的摄像头钩子及旧版 `tools/stage1-kc/native-camera/{X1ECameraAbi.h,X1ECameraEngine.h,X1ECameraRegs.h,userspace/}`，换取独立 kext、物理隐私开关断电/灭灯/黑帧与无 `CASecureIndicatorLayer` 崩溃的 CMIO；Linux 构建时需提供 Linux v7.3.8 源码路径 `X1E_CAMERA_LINUX`。
   - **备选方案 B（保留自研零外部源码依赖版）**：重命名我们的 `X1ECameraAbi.h` 避免与 `X1ECameraABI.h` 在 macOS APFS 冲突，并将 `X1ECameraExtension.mm` 第 403 行 `kAudioDeviceTransportTypeBuiltIn` 改为 `kAudioDeviceTransportTypeUSB`（`'usb '`）。
2. **电池与 `AppleSMC`（直接采用上游 + 保留我们的睡眠守卫）**：
   - 用上游完整的 `X1EBattery.h` + `X1EAppleSmc.h` + `X1EGopDisplay.cpp`（`AppleSmartBatteryPack`/`Bank`、`ShipChargeLimitData`、`AppleSMC` `CHLS`/`BSCL`、`powerd` 冷启与醒后自动重下发 80%/75%、PowerLog）**替换**我们第 5–7 轮简化的 `kOpChgCtrlLimitEn`；
   - **务必保留**我们 `dev` 在 `x1eBattTimerCb()` 中 `shared->systemSleeping` 睡眠期暂停轮询的守卫（上游未加）。
3. **`tools/stage1-kc/build-kc-x1e.sh` 与 `kc-keep-x1e.txt`**：
   - **保留我们 `dev`**：`--lp-sip0 0x803`、`--display-gamut`、`kc-keep-x1e.txt` 的 `com.apple.driver.FairPlayIOKit`、`X1EEAN` 的 `IOResourceMatch: "X1ENVMeRaw"`、第 7 轮 `First-Fit Decreasing` native 排序。
   - **合入上游**：`x1e-profile.sh`、`X1E_IOMFB_26C60`、`X1EGopDisplay.json` 的 `stands_in_for: ["com.apple.driver.AppleSMC"]`、`X1ECdspNpu` / `X1ECamera`、`verify_26c60.py`，并将 `IONET_DIR` 统一为上游的 `NET_HEADERS`。
4. **`config/unixnu.toml`**：保留 Omarchy Linux / Windows 11 启动项、`lp-sip0=2051`、放行 `dasd`、`bt_pcie_srs=1` 等参数，合入上游注释并按需追加 `x1e-camera=3`。
5. **`docs/*/architecture.md`**：保留双方新增模块表格与架构说明。

### 3. Linux 侧合并后必须执行的构建与修复（与第十四章第八轮任务合并推进）

1. **XNU 内核完整重编（非 `KC_ONLY=1`）**：
   - 备份本地源码改动后执行 `FORCE=1 tools/stage1-kernel/prepare-tree.sh` 打入 `0040` / `0041` / `0042`（如需顺手解决 `NOTES.md` #2 `nullfs`，可在此时评估补丁），完整重编 `legacy` 内核与 KC。
2. **重编 `DarwinBoot.efi`**：合入 `085c848` 的 8 GiB 高端优先分配补丁。
3. **完成第十四章第八轮 P0/P1 修复**：
   - **任务 A（P0 蓝牙）**：`X1EBtH4.c` 补齐 7 组 `0xFDD0` 子码 + `[04 01] <-> 0x2042` 双向翻译与单测；
   - **任务 B（P0 稳定性）**：给 `X1EAdrenoCp.cpp` / `X1EAdrenoGmu.cpp` 补 `slumberFailures` 细分计数并审计唤醒锁序；排查 `SnapI2CHID` 冷启 `errors 1250` 恢复；
   - **任务 C（P1 动画）**：核查 `X1ESwapWait safeRel=0`。
4. **按需启用上游新特性构建**：
   - **26C60 原生 27.3 套件 + CDSP NPU**：从 27.3 IPSW 解出 `build/26C60/kc-26C60-vma2.bin`（SHA-256 `96d4d0ca...`），生成 `build/xnu-x1e/26C60/efi/kc-x1e.macho.trustcache`，执行 `X1E_KC_PROFILE=26C60 tools/stage1-kc/build-kc-x1e.sh`，用 `sudo tools/deploy-esp.sh --kc-profile 26C60` 部署（保留 `legacy` 回退）。
   - **上游摄像头 kext**：导出 Linux v7.3.8 源码根目录 `X1E_CAMERA_LINUX=/path/to/linux-7.3.8`。
   - **Hexagon NPU 固件载荷**：在 Linux 安装带 Hexagon 后端的 LLVM/Clang 后执行 `bash tools/cdsp-npu/build.sh` 生成 `build/cdsp-npu/libx1e_npu_skel.so`。
5. **收尾同步与回 macOS 验证**：
   - Linux 侧完成验证与部署后，把最新 `main` 与 `dev` push 至 `origin`；
   - 切回 macOS 后先干净拉齐 `origin/dev`（消除半同步工作区），再按需安装 `x1e-smc-boot.sh` + `com.x1e.smc-enable.plist`、`x1e-powerlog.sh enable`、重编 Metal 前端（合入上游 AIR `X1EFcCache` + `&BGA` Sidecar UBWC）以及 `'usb '` CMIO 摄像头扩展。

---

## 十六、2026-12-17 上游 `b7eb8dd` 合并、XNU `0040`–`0043 (nullfs)` 与第八轮修复构建记录及回 macOS 实机验收清单

### 1. 本轮 Linux 侧已完成提交与验证汇总

| Commit | 内容 | 宿主机验证结论 |
|---|---|---|
| `59fb773` / `cc65472` | 固化第七轮完整代码基线，拉回 `origin/dev` 最新文档，快进 `main` 至 `b7eb8dd` | 零遗漏 |
| `a05a538` | 合并 `upstream/main`（`b7eb8dd`）：采用方案 A 独立 `X1ECamera` + `stage5-camera`（移除旧 `X1ECameraAbi.h` 彻底消除 APFS 大小写碰撞）、完整上游 `X1EBattery.h` + `X1EAppleSmc.h`（保留 `shared->systemSleeping` 睡眠期停轮询守卫）、移除重复 `darwinboot-z-top-window.patch`、`unixnu.toml` 追加 `x1e-camera=3`（`340 / 1023` B） | 0 冲突、0 APFS 大小写碰撞 |
| `9de101a` / `126e16d` | 新增 `patches/xnu-x1e/0043-x1e-enable-nullfs.patch` 启用 `nullfs` + `build-xnu-x1e.sh` `-DNULLFS` 增量检测；`build-kc-x1e.sh` 自动发现 `build/camera-linux`（SHA-256 精确校验通过）；`x1e-batt-limit` boot-arg 对接至上游 `x1eBattSetDesiredLimitLocked` | `llvm-nm` 实证 `_nullfs_init` / `_nullfs_mount` / `_mount_lookupby_volfsid` 已编入 `kernel-x1e-kc.macho` |
| `02b79d1` | **任务 A（P0 蓝牙）**：`X1EBtH4.{h,c}` 保持 `default=01`，放行 `[06 17]/[06 01]/[01 07]/[01 0c]/[04 13]/[04 16]`，并将 `[04 01]`（`_SRS_LESetScanEnable`）双向翻译为标准 BT 5.0 HCI `0x2042`（含 `dur=0/per=0` 时 `filter_dup 2→1` 规范降级防 `0x12` 报错，并联动 2.4G Coex 状态机） | `test_bt_h4_coex` **409 checks**（gcc + clang ASan/UBSan 均 PASS） |
| `c8a446a` | **任务 B/C（P0 GPU Slumber + P1 `X1ESwapWait`）**：修正 `x1eGmuPowerDownToSlumber()` 顺序（先 `PREPARE_SLUMBER (33)` 再清 `OOB_GPU_SET`，等 CM3 WFI / RSCC 空闲 / `GX_GDSCR` 掉电后再复位 CM3）；拆分 `kBusySkip` 防误触发熔断；`wakeFromSlumberLocked()` 补 1 次冷重载重试与细分遥测 `fail(pd,pu,ring,err)` + `skip`；核清 `safeRel=0` 为基类已提前放行旧帧所致并补 `latchHeld(eq,q)` 计数 | 全部 **12 套**宿主机 ASan/UBSan 单测（含上游 `test_camera_host` 30 passed）全绿 |

- **全量构建产物**：
  - `UniXNU.efi`（98K）与 `DarwinBoot.efi`（37K，含上游 `085c848` 8 GiB 高端优先分配 + `darwinboot-zz-utc-time.patch`）
  - `kernel-x1e-kc.macho`（43 个 XNU 补丁含 `0040`–`0043`）与 `kc-x1e.macho`（86M，含 94 kept kexts + `FairPlayIOKit` `0 branches retargeted` + `AppleSMC` stand-in + 独立 `X1ECamera` + 8 组 vtable 检查 **0 problem slots**）
  - `kc-x1e.macho.adt`（`lp_sip0=0x803`，`window=8 GiB`）与 `kc-x1e.macho.gpuaddon`（9.5M）

### 2. 回 macOS 后的第八轮实机验收清单

#### 步骤 0：先在 macOS 干净对齐 `origin/dev`（消除此前手工拷文件的半同步工作区）
```bash
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh"
git fetch origin
git checkout dev
git reset --hard origin/dev
git clean -fd tools/stage1-kc/native-camera/userspace
```

#### 测项 ①（P0）：蓝牙彻底毕业（零手动 `sysctl`，BLE 扫描 + 扩展广播 + AirPods + AirDrop）
```bash
# 不改任何 sysctl，开机直接检查蓝牙应稳在 State: On、Chipset: BCM_4355、无重启循环
system_profiler SPBluetoothDataType | head -n 25
sysctl -b debug.x1e_bt_hci_log | grep -E "0xfdd0|0x2041|0x2042|0x2036|0x2037|0x2039" | tail -n 30
# 预期：看到 0xfdd0 [04 01] TRANSLATED -> 0x2042 en=1 dup=1(raw=2) 且 RX CC op=0xfdd0 st=0x00 [01 d0 fd 00 04 01]
# 打开系统设置 -> 蓝牙，验证可主动扫描到周围新 BLE 设备、连接 AirPods，并测 AirDrop「所有人」双向发现
```

#### 测项 ②（P0）：GPU Slumber 稳定性（验证 `fail` 归零 / 细分计数 + 无登录冻屏）与 `X1ESwapWait`
```bash
sysctl debug.x1e_gpu_slumber debug.x1e_gpu_slumber_ms debug.x1e_gpu_slumber_stats
# 预期：entries > 0, wakes == entries, fail=0(pd=0,pu=0,ring=0,err=0)
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EPresentLatch|X1ESwapWait|X1EDpuUbwc"
# 预期：X1ESwapWait 展示 latchHeld=...(eq=...,q=...)，证实绝大部分为等待当前 latch 帧
```

#### 测项 ③（P0）：XNU `nullfs` + `volfs` 内核验收
```bash
lsvfs | grep -E "nullfs|volfs"
# 预期：同时出现 nullfs 与 volfs
```

#### 测项 ④（P1）：上游电池健康 / 80% 充电上限 / `AppleSMC` 守护部署
```bash
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh"
sudo install -d -o root -g wheel -m 755 /usr/local/libexec
sudo install -o root -g wheel -m 755 tools/macos/x1e-smc-boot.sh /usr/local/libexec/x1e-smc-boot.sh
sudo install -o root -g wheel -m 644 tools/macos/com.x1e.smc-enable.plist /Library/LaunchDaemons/com.x1e.smc-enable.plist
sudo launchctl bootstrap system /Library/LaunchDaemons/com.x1e.smc-enable.plist
# 检查系统电池健康度、最大容量与 AppleSMC：
system_profiler SPPowerDataType | head -n 35
sysctl debug.x1e_smc debug.x1e_batt_pack debug.x1e_batt_limit
```

#### 测项 ⑤（P1）：方案 A 上游独立 `X1ECamera` + `'usb '` CMIO 扩展验收（零 `CASecureIndicatorLayer` 崩溃）
```bash
# 1) 确认内核 X1ECamera 已随 x1e-camera=3 就绪，测抓帧与物理隐私开关
sudo sysctl -w debug.x1e_camera=3 && sysctl debug.x1e_camera_status
# 2) 编译上游本地预览与 'usb ' CMIO 扩展（替代旧版 'bltn' 扩展）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh"
bash tools/stage5-camera/build-macos.sh
bash tools/stage5-camera/cmio/build.sh
# 安装并在 Photo Booth / FaceTime 实测视频流与物理隐私开关（关闭后应停流/灭灯/黑帧，无 WindowServer 崩溃）
```

#### 测项 ⑥（P1）：10 秒安全 S2Idle 实测（蓝牙稳态后再跑）+ Metal 前端增量重编（合入上游 AIR `X1EFcCache`）
```bash
# 1) 10 秒安全 S2Idle 实测
sudo sysctl -w debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10
pmset sleepnow
# 约 10 秒自动醒来后检查：
sysctl machdep.x1e_sleep
sysctl debug.x1e_wifi_stats debug.x1e_bt_stats | grep -i sleep
sudo sysctl -w debug.x1e_sleep_enable=0

# 2) 增量重编 Metal 前端（同时吃上上游 prepare-air-sources.py 的 AIR X1EFcCache + 我们的 &BGA Sidecar UBWC）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/stage4-native-metal"
bash ./rebuild-frontend-local-mac.sh --install
bash ./sync-shared-air-cache.sh || true
```

#### 测项 ⑦（P1）：GPU 90 Hz 动画卡顿 vs Linux（Hyprland）差距排查与免重启 A/B 提速实测

> **背景定位（2026-12-17 审计结论）**：Adreno X1-85 裸跑分并不差（Metal 20,999 / OpenCL 15,984 / GPU 带宽 97 GB/s），但实际桌面动画体感不如 Omarchy Linux（Hyprland），主要由以下 4 点叠加：
> 1. **`dev` 为静音/防闪烁主动收紧了默认参数**：① `x1e-gpu-preempt=1`（上游为 `3`），导致普通前台 App 与 WindowServer 挤在同一条 Ring 0 排队；② DCVS 默认 `target=35% / anim_opp=7 (925 MHz) / swap_opp=5 (744 MHz)`（上游为 `20% / 10 (1175 MHz) / 9 (1000 MHz)`），起手前几帧仍在爬频爬带宽；③ 亮屏开启 `x1e-gpu-slumber=1`（上游为 `0`），停顿 3 s 后单次唤醒耗 `5.3–5.9 ms`，吃掉 90 Hz（11.11 ms）半帧预算（且第七轮存在 35% 失败率，第八轮 `c8a446a` 刚修完待验）；
> 2. **新版 Metal 前端与两项减负项尚未生效**：含 AIR `X1EFcCache` 与 `&BGA` Sidecar UBWC 的新版前端尚未 `--install`，且 `debug.x1e_dpu_ubwc`（内置屏压缩扫描输出）与 `/Library/GPUBundles/x1e_ws_async_commit`（智能异步提交）默认均为 `0`；
> 3. **底层算力利用率与系统负载差异**：FP32/FP16 ALU 实测 1.16/1.19 TFLOPS 仍远低于理论峰值（3.84/7.68 TFLOPS），且 macOS 27 Liquid Glass 多层实时毛玻璃+阴影负载远高于 Hyprland。

> **前置条件**：请先完成上方测项 ⑥ 第 2 步（`rebuild-frontend-local-mac.sh --install` + `sync-shared-air-cache.sh`），再按顺序逐档做免重启 A/B 体感与遥测对比：

```bash
# 0) 记录当前默认档基线（建议先测 30 秒 Mission Control / 拖毛玻璃窗 / 多 App 切换 + Electron 打字）
sysctl debug.x1e_gpu_preempt debug.x1e_gpu_xring_sync debug.x1e_gpu_xring_stats \
       debug.x1e_gpu_slumber debug.x1e_gpu_slumber_ms debug.x1e_gpu_slumber_stats \
       debug.x1e_gpu_dcvs_target debug.x1e_gpu_anim_opp debug.x1e_gpu_dcvs_swap_opp \
       debug.x1e_dpu_ubwc debug.x1e_ec_fan debug.x1e_tsens
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EPresentLatch|X1ESwapWait|X1EDpuUbwc"

# 1) A/B 档位 A（定位抢占与首帧唤醒）：仅启用 WindowServer 独占 Ring 0 + 跨环同步 + 关闭亮屏 Slumber
#    重点观察：① 多 App 并发/切窗动画是否立刻变丝滑；② Electron/Antigravity 连续打字 15 秒是否零闪烁且 xring_stats 有 hit/raw>0
sudo sysctl -w debug.x1e_gpu_preempt=3 debug.x1e_gpu_xring_sync=1 debug.x1e_gpu_slumber=0
sysctl debug.x1e_gpu_xring_stats

# 2) A/B 档位 B（完整对齐上游 90 FPS 流畅优先档）：在档位 A 基础上拉高 DCVS 地板与响应灵敏度
#    重点观察：调度中心 / 缩放 / 毛玻璃拖窗起手帧是否接近 Linux 顺滑度，同时记录风扇 RPM 与 SoC 温度代价
sudo sysctl -w debug.x1e_gpu_dcvs_target=20 debug.x1e_gpu_anim_opp=10 debug.x1e_gpu_dcvs_swap_opp=8

# 3) A/B 档位 C（可选，未接外接 DP 屏时热测）：开启 WS 智能异步提交 + 内置屏 Sidecar UBWC 4.0 扫描输出
#    注意：若出现花屏或冻屏，立即执行下方回退命令！
echo 1 | sudo tee /Library/GPUBundles/x1e_ws_async_commit
sudo sysctl -w debug.x1e_dpu_ubwc=2
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EDpuUbwc|X1EPresentLatch|X1ESwapWait"

# 4) 记录各档位下的风扇/温度/掉帧与可选量化帧率（t3+ 掉帧计数、xring 统计、6 层帧节拍）
sysctl debug.x1e_gpu_xring_stats debug.x1e_ec_fan debug.x1e_tsens
ioreg -r -c XnuDisplay -d 1 | grep -E "X1EPresentLatch|X1EDpuUbwc"
# （可选量化对比）python3 "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/perf-suite/ui_smoothness_6layer.py" --help

# 5) 随时一键恢复当前默认静音档（免重启回退）
sudo sysctl -w debug.x1e_gpu_slumber=1 \
               debug.x1e_gpu_dcvs_target=35 \
               debug.x1e_gpu_anim_opp=7 \
               debug.x1e_gpu_dcvs_swap_opp=5 \
               debug.x1e_gpu_preempt=1 \
               debug.x1e_dpu_ubwc=0
sudo rm -f /Library/GPUBundles/x1e_ws_async_commit
```

- **判读与后续固化决策**：
  - 若 **档位 A**（`preempt=3` + `slumber=0`）已基本消除卡顿且 Electron 打字零闪烁 → 确认卡顿主因是 Ring 0 排队与 5–6 ms Slumber 唤醒抖动，可回 Linux 将 `preempt=3` 恢复默认、或仅在息屏触发 Slumber；
  - 若 **档位 B** 比档位 A 明显更跟手 → 按实测风扇/温度接受度折中固化 `anim_opp`（如 8–10）/ `swap_opp`（如 6–8）/ `dcvs_target`（如 20–25）；
  - 若 **档位 C**（`x1e_ws_async_commit=1` + `x1e_dpu_ubwc=2`）稳定且 `ubwcFlips>0, err0=0, err1=0, fb=0` → 后续补齐回退保护后再评估默认开启。

---

## 十七、2026-12-17 第八轮实机验收结果与第九轮回 Linux 接手清单

> **实机环境**：Lenovo Yoga Slim 7x 83ED（X1E-78-100 / 32 GB），macOS 27.3（`26C60`），`dev` @ `a282a12`（`legacy` KC profile / `Darwin Kernel Version 25.5.0`），90 Hz。

### 1. 第八轮 7 项验收结果汇总

| 测项 | 实机结论 | 关键实测证据与定位 |
|---|---|---|
| **① 蓝牙彻底毕业（`02b79d1`）** | **✅ 通过（协议与稳态全绿）** | 零手动 `sysctl` 覆盖：`bluetoothd` 长期稳定运行零重启循环，`Chipset: BCM_4355`、`Transport: UART`、`State: On`，已配对 AirPods 正常识别；`debug.x1e_bt_hci_log` 零错误，实锤命中 `0xfdd0 [04 01] TRANSLATED -> 0x2042 en=1 dup=1(raw=2)`、`RX CC op=0xfdd0 st=0x00 [01 d0 fd 00 04 01]` 与 `0xFDD0` 白名单回显。 |
| **② GPU Slumber & `X1ESwapWait`（`c8a446a`）** | **✅ 通过（`fail` 归零）** | 连续多次开机实测 `debug.x1e_gpu_slumber_stats`: `mode=1 slumber=0 gx=1 entries=1 wakes=1 warm=1 cold=0 fail=0(pd=0,pu=0,ring=0,err=0) skip=0 last_wake_us=4294`；第七轮 35% 失败率（`fail=97`）已彻底清零。 |
| **③ XNU `nullfs` + `volfs`（`9de101a`/`126e16d`）** | **✅ 通过** | `lsvfs` 实机输出确认 `nullfs` 已编入内核并成功注册。 |
| **④ 上游电池与 `AppleSMC` 守护（`a05a538`）** | **⚠️ 守护生效，电池健康最大容量受限于不可写 NVRAM** | 已部署 `/usr/local/libexec/x1e-smc-boot.sh` 与 `/Library/LaunchDaemons/com.x1e.smc-enable.plist`，每次开机自动执行 `debug.x1e_smc: 0 -> 1`，`AppleSMC` / `AppleSmartBatteryPack` / `AppleSmartBatteryBank` 全部注册上线。但 `powerd` 报错 `[batteryHealthStoragePersistent] Failed to write raw data to NVRAM (status=0xe00002ca)`，因当前平台 `IODTNVRAM` 不可写（`kIOReturnIOError`），导致「最大容量」停在 `—`、`Condition` 报 `Service Recommended`。 |
| **⑤ 方案 A 上游独立 `X1ECamera` + `'usb '` CMIO（`a05a538`）** | **✅ 完全毕业** | `systemextensionsctl list` 显示 `com.x1e.camera.sysext.Extension (0.1/1) X1E Camera [activated enabled]`；`debug.x1e_camera_status` 实测抓帧 `chip id=0x5602, pll0 locked, c4 stopped after 13 frame(s), late 0, max gap 68 ms`；AVFoundation 发现 `X1E FaceTime HD Camera (AVCaptureDeviceTypeExternal)`，物理隐私开关切换无任何 `WindowServer` `CASecureIndicatorLayer` 崩溃。 |
| **⑥-1 10 秒安全 S2Idle 睡眠（`test-s2idle.sh`）** | **❌ 触发直接重启（已对照上游 Issue #1 确认阶段）** | 2026-12-17 02:56 执行 `pmset sleepnow`（`debug.x1e_sleep_enable=1 debug.x1e_sleep_max=10`）直接触发重启，`DiagnosticReports` 无 panic 报告。代码侧头号嫌疑为 `0038-x1e-s2idle-system-sleep.patch` 在首次进睡眠时才映射并直接读写 `SPMI 0x0C400000` / `SBSA GWDT 0x1C850000` 触发 EL2/TZ SError 硬复位。同步查阅上游 **Issue #1**（`sqlsec`，2026-12-16）确认：上游同样走 `0038` S2Idle 路线且目前仍保持 `sleep_enable=0` 默认关闭，连续三轮合盖/开盖与唤醒后各子系统恢复尚未跑通。 |
| **⑥-2 新版 Metal 前端 + 共享 AIR 缓存** | **✅ 通过** | 新版 `NativeAdrenoMetalV2.bundle`（含上游 `X1EFcCache` + `&BGA` Sidecar UBWC）已安装并经重启由 `WindowServer` 加载（`x1e-free-wakeup: enabled at 90 Hz`、`nmv2-air-cache q=192 writable=192 cold=0`），共享缓存 `/Library/GPUBundles/NativeAdrenoMetal.cache/air-v3` 同步 2,493 文件 / 17 MB。 |
| **⑥-3 相册 Live Photo 播完变白根治（`5ccb76b`）** | **✅ 完全修复** | **根因**：HDR Live Photo 播完 8-bit SDR `.mov` 切回全分辨率 HDR 静态图时，CoreImage 拼接的 `headroomToneMap + hdr_volume_clip` Metal kernel 名长达 368–405 字符，被 `nm_air_metallib_list_functions` 的 `NmAirFunctionDesc::name[256]` 截断为 255 字符，导致 `[lib newFunctionWithName:]` 返回 `nil`（`[com.apple.coreimage:compile] Metal function creation/specialization failed: (null)`），CoreImage 静默跳过写入 `IOSurface` 致图层透明、在浅色模式下透出纯白背景（同期排查到的 93 次 `VTMTSComputeFunction` `IR3 spill-matrix` 超限仅由竖拍 `VTPixelRotationSession 420f→420f` 触发，实测会干净回退 CPU 正确出图、仅增 ~155 ms 延迟，非变白原因）。<br>**修复与实测**：在 `tools/stage4-native-metal/prepare-frontend.py` 改由 `_newLibraryFromMetallibNSData:error:` 直调 `nm::air::parse_mtlb` 保留完整 `std::string` 函数名并本机重编安装；回归验证 368 字符 `MTLFunction` 查找与 494 字符 CoreImage `CIToneMapHeadroom` `IOSurface` 渲染与 CPU 逐像素一致（`avgRGB=(172.2, 174.9, 195.3)`，`untouched=0`），「照片」App 实测播放 Live Photo 后不再变白。 |
| **⑦ GPU 90 Hz A/B 实测 + 菜单栏档位切换器** | **✅ 根因定性（`preempt=3` 正式淘汰，日常保持 `preempt=1`）** | 1) 已将免密码实时档位切换（利用内核 `CTLFLAG_ANYBODY` sysctl）集成至菜单栏 `X1EHud.app`（`极凉省电 / 静音均衡 / 流畅均衡 / 90 FPS 上游地板 / 满血 1250M` + 高级微调子菜单）；<br>2) 实测档位 A（`preempt=3 + xring_sync=1 + slumber=0`）反重力/Electron 仍立刻复现闪烁，且同期抓到实锤遥测：**`debug.x1e_gpu_xring_stats: mode=1 hit=20778 raw=0 war=0 waw=0 waitUs=0`**——证明跨环表 100% 正常工作且 Ring 1 在 WindowServer 合成前均已退休，闪烁根因并非跨环缺 fence，而在 **Ring 1 自身 A7xx Level-1 抢占切换/缓存失效路径**；<br>3) 改用 `preempt=1` + 关 Slumber + 拉高 DCVS（`[流]`/`[90]`）确有流畅度提升且零闪烁，但在高并发前台（`WindowServer 44%` + `Antigravity 50%` + `Photos/VTDecoder 54%` + 18.3 W 快充）下会推满 `83.5°C / 4,200 RPM`；因此**日常默认继续固化 `[默]`（`preempt=1, slumber=1, target=35%, anim=7, swap=5`）**，按需通过 `X1EHud` 菜单栏手动切换。 |

---

### 2. 上游 Hexagon CDSP NPU 同步与未加载原因核实

- **源码已同步，无上游漏合提交**：2026-12-17 `git fetch upstream` 确认 `upstream/main` 仍在 `b7eb8dd`（已在 `a05a538` 完整合入 `dev`）。内核驱动 `tools/stage1-kc/native-cdsp/`（`X1ECdspNpu` + `H11ANEIn` + `ANEDriver`）、用户态与 Hexagon 载荷 `tools/cdsp-npu/` 以及本机固件 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/qccdsp8380.mbn` 均已就绪。
- **当前系统未加载 NPU（`debug.x1e_cdsp_*` 为 `unknown oid`）的原因**：
  1. `tools/stage1-kc/build-kc-x1e.sh`（第 123、868、989 行）将 `X1ECdspNpu` 严格门控在 `X1E_KC_PROFILE=26C60` / `26C60-control`（`DARWIN_VERSION=27.3.0`）；本轮构建使用默认 `legacy` profile（`DARWIN_VERSION=25.5.0`），故 KC 未编入该驱动；
  2. 配套 DSP 载荷 `build/cdsp-npu/libx1e_npu_skel.so`（需 Linux 带 Hexagon 后端的 Clang 编译）及 macOS 侧 `libcdsprpc.dylib` / `x1e-npud` / `x1e-aned`（`tools/cdsp-npu/build.sh` + `ane_system/install-aned.sh`）尚未构建部署。

---

### 3. 第九轮回 Linux 精准接手清单

1. **【P0 · S2Idle 深度睡眠排障（对照上游 Issue #1 路线）】**：
   - 先复现一次 S2Idle 重启并**重启后直接进 Linux（不要先回 macOS 覆盖日志环）**，执行 `sudo tools/fetch-xnu-log.sh` 拿到精确崩溃/复位现场；
   - 重点排查 `patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch` 中 `x1e_s2idle_hw_setup()` / `x1e_gwdt_arm_for_sleep()` 首次访问 `SPMI 0x0C400000` 与 `SBSA GWDT 0x1C850000` 是否触碰 EL2/TZ 保护区（建议拆分 `debug.x1e_sleep_stage` 分阶段干跑验证，先保单次 10 s 定时唤醒零重启）；
   - 单次 S2Idle 跑通后，按上游 Issue #1 验收路线连续跑 3 轮合盖/开盖，核对内屏、输入、环境光/自动亮度、80% 充电上限重下发与待机耗电。
2. **【P1 · GPU 抢占恢复与输入死锁修复（吸收上游 Issue #15 & PR #17）】**：
   - 核查上游 **Issue #15**：`X1EAdrenoCp.cpp` 抢占超时恢复前无条件递增 `gCp.faults`（`fault_epoch`）会触发 `NativeMetal` 持续报 `StaleGeneration` 永久卡死 `WindowServer`（应仅在 `SMMU CB0_FSR != 0` 或恢复失败时递增 `gCp.faults`，且 `TimeoutDead` 在 `loadedRing != 0` 时调用 `recoverHungGpuLocked()`）；
   - 同步关注上游 **PR #17**（`SnapI2CHID` Caps Lock LED ABBA 锁序死锁修复）；
   - 维持 `x1e-gpu-preempt=1` 默认值，后续若需彻底修复 `preempt=3` 下 Electron 闪烁，直接排查 `X1EAdrenoCp.cpp` Ring 1 Level-1 抢占 save/restore 与 `CCU_INVALIDATE_COLOR` 顺序（无需再怀疑跨环 IOSurface fence）。
3. **【P1 · 电池健康「最大容量」与「建议维修」根治（反汇编 `powerd` 实锤，改 3 行 ADT）】**：
   - 反汇编 macOS 27.3 `/System/Library/CoreServices/powerd.bundle/powerd`（`BHPersistentStorage::nvramRawDataWrite:` `0x100001e9c`）实锤：
     1. `powerd` 固定把电池健康字典写入 Apple System NVRAM GUID：`IORegistryEntrySetCFProperty(IODeviceTree:/options, "40A0DDD2-77F8-4392-B4A3-1E7304206516:battery-health", rawData)`，只要返回非零就直接报 `0xe00002ca`（`kIOReturnIOError`），并完全忽略随后的 `IONVRAM-SYNCNOW-PROPERTY` 返回值；
     2. 实机 `ioreg -r -c IODTNVRAM` 显示 `"SystemUsed" = 0`、仅有 `options-common` 而**缺少 `options-system`**；根因在 `tools/stage1-kernel/build_x1e_adt.py` 的 `empty_nvram_proxy()` 只建了 CHRP `common` 分区，漏建了 `system` 分区；
   - **Linux 修复**：对照 XNU 源码树 `iokit/Kernel/IODTNVRAM.cpp` 确认 CHRP v1 `system` 分区头格式（`0x70` + `"system"`），在 `build_x1e_adt.py` `empty_nvram_proxy()` 中为 `system` 分区分配 2048 字节（重算 Adler-32 并同步更新 `verify_stage1.py`），重生成 `.adt` 即可让 `powerd` 正常写入并显示 `Condition: Normal` 与真实最大容量（本机当前 `8476 / 9067 = 93%`）。
4. **【P2 · 按需切换 `26C60` Profile 并启用 Hexagon CDSP NPU 实验】**：
   - 准备 27.3 IPSW 的 `build/26C60/kc-26C60-vma2.bin`（SHA-256 `96d4d0ca...`）与 `build/xnu-x1e/26C60/efi/kc-x1e.macho.trustcache`；
   - 执行 `X1E_KC_PROFILE=26C60 tools/stage1-kc/build-kc-x1e.sh` 并用 `sudo tools/deploy-esp.sh --kc-profile 26C60` 部署（保留 `legacy` 回退）；
   - 在 Linux 用带 Hexagon 后端的 Clang 运行 `bash tools/cdsp-npu/build.sh` 生成 `libx1e_npu_skel.so`，回 macOS 运行 `bash tools/cdsp-npu/build.sh` 编出 `libcdsprpc.dylib` / `x1e-npud` / `x1e-aned` 后按需试用 `ane_system/install-aned.sh`（配套 `rollback-aned.sh`）。

---

## 十八、2026-12-18 第九轮 Linux 构建交付与回 macOS 验收清单

> **构建交付摘要（P0 S2Idle 暂缓等待上游，其余 P1/P2 全量完成）**：
> - `6a75abb`：**电池健康 NVRAM `system` 分区**（`build_x1e_adt.py` 补齐 CHRP v1 `system@0x840` 2048 B + `verify_stage1.py` CHRP 全分区遍历校验，`ALL STAGE 1 OFFLINE CHECKS PASSED`）；
> - `b785c48`：**上游 Issue #15 + PR #17**（`X1EAdrenoCp.cpp` 抢占超时复位 Ring 0 与条件递增 `gCp.faults` 防 `StaleGeneration` 锁死 `WindowServer`；`X1EGopDisplay.cpp` 放行 10-bit `kColorID + 1`；`SnapI2CHID` 无环锁序 `WL_i -> L_hid -> gGeniBusLock` + 保留合盖防误触与 TLMM IRQ 睡眠静音；`build-ath12k-objs.py` 自动回退 `clang`）；
> - `142d970`：**Hexagon CDSP 45 TOPS NPU 在 `legacy` Profile 启用**（`build-kc-x1e.sh` 放开 `X1E_ENABLE_CDSP=1` 默认编入 `X1ECdspNpu`/`H11ANEIn`/`ANEDriver`，0 问题槽；Linux 侧已用 `clang 23.1.5` Hexagon 后端编出 `build/cdsp-npu/libx1e_npu_skel.so` 130 KiB 并预置到 macOS `/usr/local/lib/dsp/libx1e_npu_skel.so`）；
> - **宿主全套单测全绿**：`test_hid_lock_order`（ASan/UBSan + TSan）、`test_tlmm_hid_irq`、`test_trackpad`、`test_cdsp_host`、`test_bt_h4_coex`（409 项）、`test_gpu_{dcvs,pt_2m,route2,slumber}`、`test_scanout_fences`、`test_audio_periods`；
> - **部署校验**：`config/unixnu.toml` 单项 `macOS 27`（`args` `340/1023` 字节），已通过 `sudo tools/deploy-esp.sh --esp /boot` SHA-256 校验落盘。

### 回 macOS 验收步骤（按顺序执行）

#### 测项 ①（P1）：电池健康 NVRAM `system` 分区与最大容量
```bash
# 1) 确认 IODTNVRAM 已激活 options-system 且 SystemUsed > 0
ioreg -r -c IODTNVRAM -d 2 | grep -E "options-system|options-common|SystemUsed|CommonUsed|battery-health"
# 2) 确认 powerd 不再报 Failed to write raw data to NVRAM (0xe00002ca)
log show --last 5m --predicate 'process == "powerd" AND eventMessage CONTAINS[c] "batteryHealth"' --style compact | tail -n 20
# 3) 查看系统电池状态（预期 Condition: Normal，系统设置 -> 电池 -> 电池健康显示约 93% 最大容量）
system_profiler SPPowerDataType | head -n 35
```

#### 测项 ②（P1）：`SnapI2CHID` 锁序无环化（Caps Lock LED）与 GPU 抢占恢复稳定性
```bash
# 1) 连续快速按 Caps Lock 20+ 次同时滑动触控板、打字，确认零输入卡死/内核挂起，合盖防误触正常
# 2) 检查 GPU 状态（默认仍保持 preempt=1 静音均衡档，fail=0）
sysctl debug.x1e_gpu_preempt debug.x1e_gpu_slumber_stats
```

#### 测项 ③（P2）：Hexagon CDSP 45 TOPS NPU 分步拉起与生效验收
```bash
# === 第 1 步：验证内核 X1ECdspNpu 已上线并拉起 CDSP 固件 ===
sysctl debug.x1e_cdsp_fw debug.x1e_cdsp_pas_status debug.x1e_cdsp_stats
# 预期 fw=1（对应 /private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn,cdsp_dtbs.elf}）
# 手动触发 PAS 拉起（1=仅探测，2=完整拉起 CDSP + GLINK + Root PD 监听器）：
sudo sysctl -w debug.x1e_cdsp_pas=2
sysctl debug.x1e_cdsp_pas_status debug.x1e_cdsp_stats
# 预期看到 stage=4 / glinkUp=1 / rootPdStage>0（若失败请记录 pas_status 原文）

# === 第 2 步：在 macOS 编译用户态 RPC / 守护进程并跑 NPU 基准测试 ===
# 注意：先确认 macOS 侧仓库与 Linux 同步，且 /usr/local/lib/dsp/libx1e_npu_skel.so 已存在（Linux 已预拷）
ls -lh /usr/local/lib/dsp/libx1e_npu_skel.so
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh"
bash tools/cdsp-npu/build.sh
sudo install -d -o root -g wheel -m 755 /usr/local/lib /usr/local/libexec
sudo install -o root -g wheel -m 755 build/cdsp-npu/libcdsprpc.dylib /usr/local/lib/libcdsprpc.dylib
sudo install -o root -g wheel -m 755 build/cdsp-npu/x1e-npud /usr/local/libexec/x1e-npud
sudo install -o root -g wheel -m 755 build/cdsp-npu/x1e-aned /usr/local/libexec/x1e-aned
sudo codesign --force --sign - --entitlements tools/cdsp-npu/ane_system/x1e-aned.entitlements /usr/local/libexec/x1e-aned

# 编译并跑独立 Hexagon HMX/HVX 基准（验证 DSP 载荷实际执行）：
clang -arch arm64 -O2 tools/cdsp-npu/x1e_npu_bench.c /usr/local/lib/libcdsprpc.dylib -o /tmp/x1e_npu_bench
/tmp/x1e_npu_bench
sysctl debug.x1e_cdsp_stats

# === 第 3 步（可选实验）：接入系统 CoreML / ANE（支持随时一键回退） ===
# 1) 打开 0040 的非桌面进程合成 Apple chip-id（让 CoreML / E5RT / Vision 识别 ANE）
sudo sysctl -w debug.x1e_ane_chipid=1
# 2) 安装并拉起 x1e-aned 替代系统 com.apple.aned / com.apple.aneuserd
bash tools/cdsp-npu/ane_system/install-aned.sh
# 3) 观察日志与调用计数（打开「照片」实况文本 / CoreML 任务）
tail -n 30 /var/log/x1e-aned.log
sysctl debug.x1e_ane_chipid_hits debug.x1e_ane_trace debug.x1e_cdsp_stats

# 若实验出现异常，随时一键回退到系统默认 CPU/GPU 推理：
# bash tools/cdsp-npu/ane_system/rollback-aned.sh
# sudo sysctl -w debug.x1e_ane_chipid=0
```

---

## 十九、2026-12-18 第九轮实机结果与第十轮 Linux 收尾交付（电池健康 + NPU 运行库）

### 1. 第九轮实机验收结果汇总（开机 36 分钟，零崩溃无退化）

- **GPU（Issue #15）& Metal & 90 Hz 显示**：✅ **通过** — `WindowServer` 满时长 35:30 零崩溃、零 `StaleGeneration`、`slumber fail=0`、`xring hit=46,741`（0 超时）、`X1EDpuUnderrunCount=0`；371 字符长名 Metal Compute 测试返回 `0xCAFEBABE`。
- **`SnapI2CHID`（PR #17）**：✅ **全线上线** — 键盘 / 触控板 / 触控屏 / ALS 均正常，`debug.x1e_hid_irq=2`（待人工顺手划触控板连按 10 次 `Caps Lock` 复核）。
- **全子系统回归**：✅ **全部正常** — 蓝牙（`BCM_4355` 35m20s 零重启）、Wi-Fi / AWDL（5 GHz `ch 149`）、摄像头（`X1E FaceTime HD Camera`）、音频 / ADSP（`st=12 readyMs=241`）、iCloud / `X1EEAN`（`fails=0`）、`AppleSMC`（`8452/9067`, `CycleCount=64`）。
- **Hexagon CDSP NPU**：⚠️ **90% 打通** — `debug.x1e_cdsp_pas=2` **56 ms 一次性拉起**（`st=11`, `glinkUp=1`, `rootPdStage=5`, `invOk=8`, `invErr=0`），macOS 侧已编译安装 `libcdsprpc.dylib` / `x1e-npud` / 签名版 `x1e-aned` / `x1e_npu_bench`；因 macOS 27 移除 `mount_ntfs` 缺本机同源 4 个高通 DSP 文件导致 `x1e_npu_bench` 报 `rc=-2`（`miss="libc++.so.1"`）。
- **电池健康 NVRAM**：❌ **`.adt` 生效，命中第二层根因** — `IODTNVRAM` 已建出 `options-system`（`SystemUsed=11`），但 `sudo nvram` 写任何键均返回 `kIOReturnUnsupported`（`0xe00002c7`），`powerd` 归并报 `0xe00002ca`。

### 2. 第十轮 Linux 根因修复与交付

1. **电池健康 1 行根治（`patches/drivers/ArmDTPlatform-z-nvram-options.patch`）**：
   - 核对 XNU `iokit/Kernel/IONVRAM.cpp` 与 `IOPlatformExpert.cpp` 实锤：`IODTNVRAM::setProperties()` 写内存字典不检查 `_nvramController` 也不返回 `kIOReturnUnsupported`；真正返回 `kIOReturnUnsupported` 的是基类 `IORegistryEntry::setProperties()`——因 `ArmDTPlatform::excludeList()` 返回 `"()"`，`IODTPlatformExpert::processTopLevel()` 在 `publishNVRAM()` 之后 12 行执行 `createNubs()` 时为 `/options` 新建了空壳 `IOPlatformDevice` nub 遮蔽了 `IODeviceTree:/options` 上的 `IODTNVRAM`。
   - 将 `ArmDTPlatform::excludeList()` 改为返回 **`"('options')"`**，全量重链 `kernel-x1e-kc.macho` 与 `kc-x1e.macho`（反汇编确认 `__ZN13ArmDTPlatform11excludeListEv` 返回 `"('options')"`，`ALL STAGE 1 OFFLINE CHECKS PASSED`，0 problem slots，含 `X1ECdspNpu` 与 `X1ECamera`），并经 `sudo tools/deploy-esp.sh --esp /boot` SHA-256 校验落盘（`BootNext=0003`，`BootOrder` 未改，`args` `340/1023` B）。
2. **NPU 同源 DSP 运行库补齐**：
   - 从本机 Windows 分区 `DriverStore/FileRepository/qcsubsys_ext_cdsp8380.inf_arm64_...` 提取并校验为 Hexagon ELF（`EM_HEXAGON=164`）的 4 个文件写入 macOS `/usr/local/lib/dsp/`（`root:wheel 0644`）：
     - `fastrpc_shell_unsigned_3`（1,196,432 B）
     - `fastrpc_shell_3`（1,196,268 B）
     - `libc++.so.1`（3,335,344 B）
     - `libc++abi.so.1`（820,792 B）

### 3. 回 macOS 终验清单

```bash
# 1) 电池健康与 NVRAM 写入验证（预期 IODeviceTree:/options 为 IODTNVRAM，Condition: Normal，Maximum Capacity ~93%）
ioreg -p IODeviceTree -n options -w0
log show --last 3m --predicate 'process == "powerd" AND eventMessage CONTAINS[c] "batteryHealth"' --style compact | tail -n 20
system_profiler SPPowerDataType | grep -E "Cycle Count|Condition|Maximum Capacity"

# 2) Hexagon CDSP 45 TOPS NPU 端到端基准测试（无需重编，直接拉起并跑分）
ls -lh /usr/local/lib/dsp/
sudo sysctl -w debug.x1e_cdsp_pas=2
"$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/build/cdsp-npu/x1e_npu_bench"
sysctl debug.x1e_cdsp_stats

# 3) （可选）bench 通过后启用系统 CoreML / ANE 桥接（随时可 rollback-aned.sh 回退）
sudo sysctl -w debug.x1e_ane_chipid=1
bash "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/cdsp-npu/ane_system/install-aned.sh"
```

---

## 二十、2026-12-18 第十轮 macOS 实机验收结果与第十一轮 Linux 接手清单

### 1. 第十轮实机验收结果汇总

- **电池健康 & NVRAM（`ArmDTPlatform::excludeList("('options')")`）**：✅ **完全通过并毕业**
  - `ioreg -p IODeviceTree -n options -w0`：`IODeviceTree:/options` 正确指向 `<class IODTNVRAM>`，不再被空壳 `IOPlatformDevice` 遮蔽，下挂 `options-system` 与 `options-common`；
  - `IODTNVRAM` 实测：`SystemUsed = 830`、`CommonUsed = 75`；`01:battery-health` 已写入（`Present=Yes, Write=42, Size=193`），`backlight-nits` / `current-network` / `preferred-networks` / `fmm-computer-name` 等系统 NVRAM 键亦同步恢复正常写入；
  - `powerd` 日志：开机以来零 `Failed to write` / `0xe00002c*` 错误；
  - `system_profiler SPPowerDataType`：`Cycle Count: 64`、**`Condition: Normal`**、**`Maximum Capacity: 94%`**。
- **全子系统回归**：✅ **全部正常无退化**
  - GPU（`preempt=1`, `slumber fail=0`, `xring to=0`, `WindowServer` 稳定）、HID（`debug.x1e_hid_irq=2`）、音频 ADSP（`st=12 readyMs=266`）、蓝牙（`BCM_4355` 开启）、摄像头（`X1E FaceTime HD Camera` 上线）、`X1EEAN` 上线。
- **Hexagon CDSP NPU**：⚠️ **CDSP 与 `libc++` 均已打通，User PD 命中固件/shell 版本错配**
  - `sudo sysctl -w debug.x1e_cdsp_pas=2` **56 ms 一次性拉起**（`st=11`, `glinkUp=1`, `rootPdStage=5`），Root PD 已成功加载 `/usr/local/lib/dsp/` 中的 `libc++.so.1` 与 `libc++abi.so.1`（`opensOk=2`, `last="libc++abi.so.1"`），上轮 `miss="libc++.so.1"` 已解决；
  - 运行 `x1e_npu_bench` 时，`x1e_npu_open(unsigned=1)` 触发 `INIT_CREATE_ATTR` 报错：
    - 用户态：`x1e_npu_open(unsigned=1) rc=-2147482289 in 29.85 ms`
    - 内核日志：`[x1e-cdsp] INIT_CREATE_ATTR failed cid=100 comm=x1e-npu-1331 rc=0 dsp=0x8000054f fsr=0x400`
  - GLINK 通信与 SMMU 均无错误（`invOk=15, invErr=0, invTo=0`；`fsr=0x400` 仅表示 AArch64 页表格式位 `FORMAT=2`，无 fault 位），是 CDSP QuRT 主动返回 **`0x8000054f`（`AEE_EQURTBADASID`）** 拒绝拉起 User PD。
  - **实测二进制版本串定位根因**（与上游版本一致，属 Windows `DriverStore` 分包更新 + 多版本目录残留导致的同机混搭）：
    - 当前加载的 CDSP 固件 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/qccdsp8380.mbn`：**`CDSP.HT.2.9.c1-00075-HAMOA-1`**（**2025-09-05** 编译，与上游 `X1ECdspPas.h` 默认 `fwMode=1` 指定的 `LENOVO 83ED 00075` 完全一致）；
    - 第十轮提取到 `/usr/local/lib/dsp/` 的 `fastrpc_shell_unsigned_3` / `fastrpc_shell_3`：**`CDSP.HT.2.9.c2-00033-HAMOA-1`**（**2024-04-12** 编译，出厂早期版本）；
    - 两者相差 17 个月且分属 `c1` / `c2` 不同分支，触发 QuRT 版本/ASID 校验失败（`0x8000054f`）。

### 2. 第十一轮回 Linux 精准接手清单（无需重编内核与 macOS 工具）

0. **【同步仓库】**：本轮已通过 `git push --force-with-lease origin dev` 清理了 12 月 16 日 rebase 到上游 `b7eb8dd` 前遗留的远端旧分叉（8 个旧提交内容已全部包含在当前 `dev` 中）。若 Linux 侧为独立克隆目录，切回 Linux 后请直接对齐远端（勿再 merge 旧分叉）：
   ```bash
   git fetch origin && git reset --hard origin/dev
   ```
1. **【P1 · 对齐同源 CDSP 固件与 `fastrpc_shell_unsigned_3`】**：
   - 挂载本机 Windows 分区，全局扫描全部 `fastrpc_shell_unsigned_3`、`fastrpc_shell_3`、`qccdsp8380.mbn`、`cdsp_dtbs.elf` 并核对版本串：
     ```bash
     find /mnt/win/Windows/System32 -iname "fastrpc_shell_unsigned_3" -o -iname "fastrpc_shell_3" -o -iname "qccdsp8380.mbn" | while read -r f; do
       echo "=== $f ==="
       strings "$f" | grep -m1 "CDSP\.HT\."
     done
     ```
   - 优先方案：若 Windows 分区中存在与 **`CDSP.HT.2.9.c1-00075-HAMOA-1`** 同源（或同 `c1` 分支 2025 年新版）的 `fastrpc_shell_unsigned_3` / `fastrpc_shell_3` / `libc++.so.1` / `libc++abi.so.1`，直接覆盖更新至 macOS `/usr/local/lib/dsp/`（`root:wheel 0644`）；
   - 备选方案：若 Windows 分区无 `c1-00075` 配套 shell，核查是否存在同源成套固件+shell（或从高通/联想同代驱动包获取与 `c1-00075` 匹配的 `fastrpc_shell_unsigned_3`，亦或确认 `fwMode=0` 对应 `generic CDSP.HT.2.9.c1-00094` 路线）。
2. **回 macOS 复测步骤**：
   ```bash
   sudo sysctl -w debug.x1e_cdsp_pas=2
   "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/build/cdsp-npu/x1e_npu_bench"
   sysctl debug.x1e_cdsp_stats
   ```
   - 确认 `x1e_npu_bench` 全程通过并出分后，再按需决定是否开启可选的 CoreML / ANE 系统桥接（`debug.x1e_ane_chipid=1` + `tools/cdsp-npu/ane_system/install-aned.sh`，随时可用 `rollback-aned.sh` 还原）。
3. **【后续待办 · P2】802.1X 企业网 Wi-Fi 修复**：
   - 当前 802.1X Wi-Fi 尚未修好；可参考归档分支 `archive/dev-a28483e` 中的旧实验提交 `78c1f54`，结合当前 `X1EApple80211` 源码与 macOS `eapolclient` 日志重新适配验证。
4. **【后续待办 · P2】USB 有线网卡 / 插入网线不识别排查**：
   - USB 插入网线后未识别出有线网卡；后续在接入网卡/扩展坞时采集 `ioreg -p IOUSB -w0 -l`、`system_profiler SPUSBDataType`、`networksetup -listallhardwareports` 及 `X1EUsbXhci` 内核日志，区分是 xHCI 枚举/配置问题还是 USB 网卡驱动（CDC-ECM/NCM / DriverKit Dext）未匹配。

---

## 二十一、2026-12-18 第十一轮 macOS 实机验收结果与第十二轮 Linux 精准修复清单

> **实测环境与 macOS 侧已落盘产物核对**：
> - 机型/系统：Lenovo Yoga Slim 7x 83ED，macOS 27.3（`26C60`）；电池健康（`Condition: Normal, Maximum Capacity: 94%, Cycle Count: 64`）、GPU（`preempt=1, slumber fail=0`）、ADSP 音频（`st=12 readyMs=251`）、HID（`debug.x1e_hid_irq=2`）、`X1EEAN`（`fails=0`）回归全部正常无退化。
> - 本轮实测确认已生效的 Linux 侧产物：
>   1. **新 KC（802.1X 内核支持）**：`debug.x1e_wifi_a80211_log` 已打印 `enterprise 1 flags 0x1` 与 `802.1X association complete; bringing en0 up for eapolclient`；
>   2. **`/usr/local/libexec/x1e-wpa_supplicant`**：`850,656 B`（`Dec 18 12:40`，`wpa_supplicant v2.12`，含 `WPA-EAP-SUITE-B` / `PMK from EAPOL state machines`；备份 `.pre-8021x.bak` 为 `812,064 B`）；
>   3. **CDSP 固件（已对齐 `c2-00033`）**：`/private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn (2,990,504 B), cdsp_dtbs.elf (24,376 B), cdspr.jsn (534 B)}`（`CDSP.HT.2.9.c2-00033-HAMOA-1_20240412_203645`，保留 `.00075.bak`），与 `/usr/local/lib/dsp/{fastrpc_shell_unsigned_3, fastrpc_shell_3}` 完全同源。

### 0. 第十一轮 Linux 侧代码与固件交付摘要
1. **【P1 · Hexagon CDSP NPU 同源固件对齐】**：将 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn,cdsp_dtbs.elf,cdspr.jsn}` 从 `c1-00075`（备份为 `*.00075.bak`）对齐为 Windows `DriverStore` 同源 `CDSP.HT.2.9.c2-00033-HAMOA-1`；
2. **【P2 · USB 有线网卡 CDC-ECM personality】**：在 `tools/stage1-kc/build-kc-x1e.sh` 中新增无 `IOMatchDefer` 的 `X1EGenericUSBECMControl` 与 `X1EGenericUSBCDCComposite`；
3. **【P2 · 802.1X 企业网 Wi-Fi】**：适配 `78c1f54` 至 `dev` 基线（`Ath12kWifi-8021x-enterprise.patch`、`X1EApple80211.cpp`、`X1EWifi.cpp`、`X1EEthernet.cpp`、新版 `x1e-wpa_supplicant` 850,656 B），并按 Claude 审查收敛非企业网 join 行为、kCipherKey 容错与 PMK 空转。

### 1. 第十一轮三项实测结论与完整实机证据

| 测项 | 实机进展 | 精确根因与关键日志证据 |
|---|---|---|
| **① 802.1X 企业网 Wi-Fi** | **🧪 95% 打通（EAP-PEAP 认证成功）** | `eapolclient`（User Mode `uid 501 gid 20`）完整跑通 5 GHz 关联、EAPOL 帧收发、服务器证书信任与 EAP-PEAP 认证成功；但认证后下发 PMK/MSK 的 `APPLE80211_IOC_CIPHER_KEY`（`type 3, len=148`）被 `X1EWifiUserClient` 连续 4 次拦截并返回 **`0xe00002c1`（`kIOReturnNotPrivileged`）**。 |
| **② Hexagon CDSP 45 TOPS NPU** | **🧪 User PD 首次拉起成功（30 ms）** | 固件对齐 `c2-00033` 后，`debug.x1e_cdsp_pas=2` 57 ms 拉起，**`x1e_npu_open(unsigned=1)` 首次成功（`rc=0 in 30.40–32.37 ms`，`cb=2, bank=68, sid=0xc02`）**，`0x8000054f` 彻底消失；但加载 `libx1e_npu_skel.so` 时 `rtld` 请求打开 `apps_mem` 被 `X1EFastRpcCore.c` 返回 `0x5`（`AEE_EUNSUPPORTED`），报 `mmap hdrs failed (0x1000 B) at 0x0`。 |
| **③ USB 扩展坞有线网卡** | **🧪 实锤卡在 USB 3.0 Hub 下游口枚举** | VIA Labs 扩展坞 `USB3.0 Hub`（`0x2109/0817`，5 Gbps）与 `USB2.0 Hub`（`0x2109/2817`，480 Mbps）均已正常枚举；但网卡所在的下游口 `AppleUSB30HubPort@02240000` 读设备描述符连续 8 次报 **`0xe00002ed (transaction error): 0 bytes transferred`** 后断开并循环重试。**已排除缺驱动**（连 VID/PID 都未读出）。 |
| **④ 无 panic 硬复位（`13:50:11`–`13:50:52`）** | **⚠️ 待复核** | `/Library/Logs/DiagnosticReports/` 无 panic 报告；时间线：`13:48:31` 拉起 `c2-00033` CDSP → `13:48:43` / `13:49:43` 两次 `x1e_npu_bench` 并均 `INIT_RELEASE rc=0` → `13:50:10.919` 最后一条落盘日志（`AppleUSB30HubPort@02240000` 报错循环中）→ `13:50:52` 系统重启完成。两个直接嫌疑：① 老版 `c2-00033` CDSP 固件异常硬复位；② USB 3.0 Hub 4 号口高频枚举失败/销毁死循环。 |

#### 关键实机日志摘录（脱敏，供 Linux 侧直接对照）

1. **802.1X Wi-Fi（`eapolclient` + `debug.x1e_wifi_a80211_log`）**：
   ```text
   # debug.x1e_wifi_a80211_log：
   200.050 a80211: join request: layout 656, ssid "<enterprise>", auth 0x1/0x4, key length 0, cipher 0, flags 0
   200.050 a80211: join from the menu: layout 656, ..., key length 0 cipher 0, enterprise 1 flags 0x1
   200.389 a80211: 802.1X association complete; bringing en0 up for eapolclient
   # （此后无任何 type 3 请求到达 x1e_a80211_request()）

   # unified log (eapolclient[927])：
   13:41:20.954 eapolclient[927] en0 START uid 501 gid 20
   13:41:20.955 eapolclient[927] Apple80211BindToInterfaceWithService: useIOUCWhenPossible TRUE
   13:41:20.966 eapolclient[927] en0: 802.1X User Mode
   13:41:26.278 eapolclient[927] IOUC type 3/'APPLE80211_IOC_CIPHER_KEY', len[148] return -536870207/0xe00002c1
   13:41:26.315 eapolclient[927] trust exception applied, trust settings applied
   13:41:26.334 eapolclient[927] IOUC type 3/'APPLE80211_IOC_CIPHER_KEY', len[148] return -536870207/0xe00002c1
   13:41:26.336 eapolclient[927] IOUC type 3/'APPLE80211_IOC_CIPHER_KEY', len[148] return -536870207/0xe00002c1
   13:41:26.398 eapolclient[927] en0 EAP-PEAP: successfully authenticated
   13:41:26.398 eapolclient[927] IOUC type 3/'APPLE80211_IOC_CIPHER_KEY', len[148] return -536870207/0xe00002c1
   ```
   - 核实 `/System/Library/SystemConfiguration/EAPOLController.bundle/Contents/Resources/eapolclient` 的签名 entitlements：包含 **`com.apple.wlan.authentication = true`**、`com.apple.wifi.events = true`、`com.apple.wifi.events.private = true`。

2. **Hexagon CDSP NPU（`X1E_NPU_DEBUG=1 x1e_npu_bench` + 内核日志）**：
   ```text
   [x1e-npu-lst] adsp_listener1_init2(h=7,m=5) rc=0x8000043e
   [x1e-npu-lst] adsp_listener_init2(h=3,m=3) rc=0x0
   x1e_npu_open(unsigned=1) rc=0 in 30.40 ms
   Session info: abi=1 ready=1 glink=1 cb=2 bank=68 sid=0xc02 clientId=101
   [x1e-npu-lst] h=0 m=0 sc=0xff rc=0x0 path=apps_std
   [x1e-npu-lst] rev rctx=0x79700 h=0 sc=0x20200 in=41 -> res=0x0 out=279
   [x1e-npu-lst] h=1 m=19 sc=0x13050100 rc=0x0 path=libx1e_npu_skel.so
   [x1e-npu-lst] rev rctx=0x79701 h=1 sc=0x13050100 in=95 -> res=0x0 out=12
   [x1e-npu-lst] h=0 m=0 sc=0xff rc=0x5 path=apps_mem
   [x1e-npu-lst] rev rctx=0x79702 h=0 sc=0x20200 in=41 -> res=0x5 out=279
   module_open(file:///libx1e_npu_skel.so?x1e_npu_skel_handle_invoke&_modver=1.0) rc=-2147482618 h=0 err="mmap hdrs failed (0x1000 B) at 0x0"
   ```
   - 从 `fastrpc_shell_unsigned_3` 提取到其调用的 `apps_mem` 符号：`apps_mem_request_map`、`apps_mem_request_unmap`、`apps_mem_request_map64`、`apps_mem_request_unmap64`（另有 `share_map`/`share_unmap`/`dma_handle_map`/`dma_handle_unmap`；失败日志模板为 `mem.c:382 Error 0x%x : %s: apps_mem_request_map64() failed. heap id: %d, size: 0x%zx, handle: 0x%llx, vapps: 0x%llx`）。
   - 同时观察到 `libx1e_npu_skel.so` 的 ELF `PT_LOAD` 对齐为 `align=0x10000`（`PH[1]: off=0x1f000 vaddr=0x1f000`），而系统同源 `libc++abi.so.1` 为 `align=0x1000`。

3. **USB 扩展坞有线网卡（`ioreg -p IOUSB` + `com.apple.usb` 内核日志）**：
   ```text
   X1EUsbXhci@02000000
     +-o AppleUSB20XHCIPort@02100000 -> USB2.0 Hub (0x2109/2817/03d3, VIA Labs, 480 Mbps) -> AppleUSB20HubPort@0211..0214
     +-o AppleUSB30XHCIPort@02200000 -> USB3.0 Hub (0x2109/0817/03d3, VIA Labs, 5 Gbps)   -> AppleUSB30HubPort@0221..0224

   AppleUSB20HubPort@02140000: AppleUSB20HubPort::resetAndCreateDevice: reset did not enable port
   AppleUSBXHCIRequest: AppleUSBIORequest::complete: device 3 (IOUSBHostDevice@02240000) endpoint 0x00: status 0xe00002ed (transaction error): 0 bytes transferred
   IOUSBHostDevice@02240000: IOUSBHostDevice::getDescriptorGated: type 0x01 index 0 length 18: completed with 0xe00002ed bytesTransferred 0 type 0x00
   AppleUSB30HubPort@02240000: AppleUSBHostPort::enumerateDeviceComplete_block_invoke: enumeration failed
   # 连续失败 8 次后：
   AppleUSB30HubPort@02240000: AppleUSBHostPort::disconnect: persistent enumeration failures
   ```

---

### 2. 第十二轮回 Linux 精准修复清单（按优先级执行）

0. **【同步仓库 · 严禁覆盖 Linux 未推送提交！】**：
   - 第十一轮 Linux 侧的 802.1X 源码改动尚未推送到 `origin/dev`（远端此前停在 `d488174`，本轮 macOS 仅提交了 `NOTES.md` / `VERIFY-DEV.md` 文档更新）。
   - 切回 Linux 后请先 `git status` 检查本地提交/修改，如有未提交代码先 `git commit` 或 `git stash`，再用 **`git pull --rebase origin dev`** 合并本文档（**严禁 `git reset --hard origin/dev`**）；修完后务必一并 `git push origin dev`。
   - 顺手第一时间执行 `sudo tools/fetch-xnu-log.sh` 检查是否留存到 `13:50` 硬复位或启动期 `[x1e-usb]` 原始日志。

1. **【P0 · 802.1X 企业网 Wi-Fi 最后 2 行根治（预计直接毕业）】**：
   - 修改 `tools/stage1-kc/native-display/X1EEthernet.cpp` 中的 `X1EWifiUserClient`：
     - 新增成员 `bool fWlanAuth = false;`；
     - 在 `initWithTask(task_t owningTask, void *securityID, UInt32 type)` 中补充 entitlement 校验：
       ```cpp
       if (OSObject *ent = copyClientEntitlement(owningTask, "com.apple.wlan.authentication")) {
           fWlanAuth = (ent == kOSBooleanTrue);
           ent->release();
       }
       ```
     - 在 `request()` 中先读出 `reqType`（`input + requestAt + 16`），将 `if (set && !fAdministrator)` 调整为允许 `fAdministrator || (fWlanAuth && (reqType == 3 /* kCipherKey */ || reqType == 12 /* kAuthType */))`（或确认 `eapolclient` 是否还下发其他 802.1X `SET` 类型，如需要可直接放行 `fAdministrator || fWlanAuth` 并补充单测）；
   - 同时核查 `X1EApple80211.cpp` 中 `case kCipherKey`（`type == 3`）对 `len=148` 的结构解析（确保 `key_cipher_type` / `key_len` / `key[]` / `key_ea[]` 偏移与 macOS 27 `eapolclient` 一致，打印一次 `cipher/len/flags/index` 方便验收）；
   - 将第十一轮未推的 802.1X 代码连同本修复一起提交、重编 KC 并部署 ESP。

2. **【P1 · Hexagon CDSP NPU 补齐 `apps_mem` 反向 RPC + 核查硬复位与 `c1-00075` shell】**：
   - 在 `tools/stage1-kc/native-display/X1EFastRpcCore.h/.c` 中扩展反向 RPC 分发器：
     - `remotectl_open` 新增识别 `"apps_mem"`（分配本地句柄 `FRPC_LOCAL_HANDLE_APPS_MEM = 2u`）；
     - 新增 `X1EAppsMemOps` 回调并实现 `apps_mem` 方法：`request_map`（method 0）、`request_unmap`（method 1）、`request_map64`（method 2）、`request_unmap64`（method 3）；
   - **关键实现细节（`INIT_MEM_MAP` 必须注意 `client_id`）**：
     - `X1ECdspUserClient::handleInvoke()` 始终以 User PD 的 `fClientId` 提交调用，而 Qualcomm FastRPC 的 `X1E_CDSP_HANDLE_INIT (1)` + `X1E_CDSP_RMID_INIT_MEM_MAP (10)` / `INIT_MEM_UNMAP (11)` 在 Linux `drivers/misc/fastrpc.c` 中需发给 **`client_id = 0`（Root PD / INIT 通道）** 并在请求载荷里携带目标 User PD 的 `pgid = fClientId`、`fd`、SMMU 映射页表（`iova, size`）、`vaddrin`、`flags`，返回 DSP 侧映射地址 `vaddrout`（`vadsp`）；
     - 因此建议直接在 `tools/stage1-kc/native-cdsp/X1ECdspService.cpp` 新增 `X1ECdspMethodMemMap` / `X1ECdspMethodMemUnmap` IOCTL（内核复用现有 `fSmmu` + `muxSubmitInvoke(..., cid=0, X1E_CDSP_HANDLE_INIT, INIT_MEM_MAP/UNMAP)` 并补宿主单测），再由 `tools/cdsp-npu/libcdsprpc.c` 的 `apps_mem` 回调调用，避免在用户态绕道；
   - 同步在 `tools/cdsp-npu/build.sh` 编译 `libx1e_npu_skel.so` 时加上 `-Wl,-z,max-page-size=0x1000`，将 `PT_LOAD` `p_align` 对齐为 `0x1000`（与 `libc++abi.so.1` 一致）；
   - 核查 13:50 无 panic 硬复位是否由老版 `c2-00033` 固件引发，如可获取到与 `c1-00075`（或上游 `c1-00094`）同源的 `fastrpc_shell_unsigned_3`，优先切回新版固件。

3. **【P1 · USB 扩展坞有线网卡（USB 3.0 Hub 下游口 `0xe00002ed` 枚举失败）排查与修复】**：
   - 先在 Linux 下插着同一款 VIA Labs 扩展坞（接上网线）采集拓扑与芯片基线：
     ```bash
     lsusb -tv
     lsusb -v -d 2109:0817 | head -n 60
     # 记录挂在 2109:0817 Port 4 下游网卡的精确 VID:PID、USB 速度、bMaxPacketSize0、LPM/U1/U2 能力及所用 Linux 驱动（r8152 / ax88179_178a / cdc_ncm）
     ```
   - 重点排查 `tools/stage1-kc/native-usb/X1EUsbXhci.cpp`（对照 Linux `dwc3` / `xhci-plat` 与 X1E80100 DT）：
     1. 通过 `fetch-xnu-log.sh` 核实启动期 `[x1e-usb] SMMU: map 0x15000000 failed` 是 unified log 格式化字符串偏移假象，还是 `setupUsbSmmuCoherency()` 在当前 KC 中实际失败；
     2. 排查 DWC3 控制器对 **SuperSpeed Hub 级联下游设备（Route String != 0）** 出现 EP0 `0xe00002ed`（Transaction Error）的常见 quirk：`GUCTL1`（`0xC11C`）、`GUSB3PIPECTL`（`0xC2C0` 中 LPM/U1/U2/LFPS/UX_EXIT_IN_PX）、`GFLADJ`（`0xC630`），以及 `X1EUsbXhci::regWrite32` 拦截 PORTSC 是否影响了 Hub 端口状态；
     3. 确认 `AppleUSBXHCI` 为 VIA USB 3.0 Hub 配置 `Hub` Slot Context / `Configure Endpoint` 及对下游设备发 `Address Device` 时是否存在 64-bit 寄存器顺序、DMA cache 一致性或 xHCI quirk 遗漏；
     4. 若确认是网卡芯片本身进入低功耗或需特定 USB 配置（如 Realtek RTL8153/RTL8156 的多配置 ECM/NCM 切换），待枚举出 VID/PID 后一并确认 macOS 原生 CDC-NCM/ECM 匹配情况。

### 3. 第十二轮 Linux 侧已完成交付摘要（2026-12-18）

- **仓库已安全合并并直写同步至 macOS 分区**：将第十一轮本地 2 笔提交变基至 `origin/dev`（保留全部 macOS 实测记录与 Linux 代码），连同本轮修复共 3 笔提交已通过 git bundle 无损 fast-forward 同步进 macOS 侧仓库的 `dev` 分支（领先 `origin/dev` 3 笔提交），macOS 端验证完毕后直接 `git push origin dev` 即可。
- **P0 · 802.1X 企业网 Wi-Fi**：`X1EEthernet.cpp` 新增 `fWlanAuth`（`copyClientEntitlement(owningTask, "com.apple.wlan.authentication")`），放行 `en0` 上 `kAuthType (2)` / `kCipherKey (3)` / `kRsnIe (46)` / `kClearPmkCache (89)` `SET`；逐字节核实 `len=148` 与 `cipher_key_req` 前 100 B（`key[64]@16`、`key_ea[6]@92`、`PMK=6/PMKSA=7/MSK=9`）完全对齐。
- **P1 · USB 3.0 Hub 下游口 `0xe00002ed`**：通过 `fetch-xnu-log.sh` 核实 APPS SMMU `CB[73]` 已正常工作、Linux `a600000.usb/regdump` 显示 `GSBUSCFG0=0x2222000e`、`GUCTL1=0x81001808`、`4-1.4=0bda:8153`；在 `X1EUsbXhci.cpp` 启用 `GUCTL1` `PARKMODE_DISABLE_SS | PARKMODE_DISABLE_HS`（可传 `x1e-usb-dwc3-quirks=0` 关闭）与 `GSBUSCFG0` AXI REQINFO 兜底、修正 `regWrite32` 4 KiB 对齐以清除 `USBCMD.EU3S`、打印完整 DWC3 寄存器并修复 32 GB 机型 `logUsbDiagnostics()`（`t+25s/t+60s` 导出 Slots 1..4 与 IR[0..1]）。
- **P1 · Hexagon CDSP NPU `apps_mem` 反向 RPC**：按 Qualcomm `apps_mem_skel.c` 与 Linux `fastrpc.c` 补齐 `X1EFastRpcCore.h/.c` `remotectl_open("apps_mem")`（handle `2`）与方法 `0..3`、`X1ECdspAbi.h` / `X1ECdspService.{h,cpp}` `X1ECdspMethodMemMap (10)` / `X1ECdspMethodMemUnmap (11)`（经 `cid=0` / `X1E_CDSP_HANDLE_INIT` 派发 `INIT_MMAP (4)` / `INIT_MEM_MAP (10)` 及对应 unmap）、`libcdsprpc.c` `lst_mem_map`/`lst_mem_unmap`；`tools/cdsp-npu/build.sh` 加入 `-Wl,-z,max-page-size=0x1000`，重编 `libx1e_npu_skel.so`（`Align=0x1000`，SHA-256 `8500cae3...`）并同步至 macOS `/usr/local/lib/dsp/libx1e_npu_skel.so`。
- **单测与部署**：`test_cdsp_host`（含 `apps_mem` 与 `INIT_MEM_MAP`）与 `test_fastrpc_sensors`（ASan/UBSan）全绿；KC（13/13 原生 kext，0 problem slots）+ `verify_stage1.py`（`ALL STAGE 1 OFFLINE CHECKS PASSED`）通过；`unixnu.toml` `args` `340/1023` B；已通过 `tools/deploy-esp.sh --esp /boot` SHA-256 校验落盘（`BootNext=0003`，`BootOrder` 未改）。

### 4. 第十二轮回 macOS 验收步骤
```bash
# 0) 确认本地仓库已包含 Linux 第十一/十二轮共 3 笔提交（无需先 pull；验收记录提交后再 git push origin dev）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh" && git status -sb && git log --oneline -n 4

# 1) P0：802.1X 企业网 Wi-Fi（连接企业网后检查 eapolclient 不再报 0xe00002c1，且 wpa_supplicant 完成 4-way handshake）
/usr/bin/log show --last 2m --predicate 'process == "eapolclient" OR process == "x1e-wpa_supplicant"' --style compact | tail -n 40
sysctl -b debug.x1e_wifi_a80211_log | grep -E "type 3|cipher key|enterprise|802\.1X" | tail -n 20
ifconfig en0

# 2) P1：USB 扩展坞有线网卡（确认 02240000 读出 0bda:8153 且不再报 0xe00002ed，networksetup 出现有线网口）
ioreg -p IOUSB -w0
networksetup -listallhardwareports
/usr/bin/log show --last 2m --predicate 'processID == 0 AND subsystem == "com.apple.usb"' --style compact | tail -n 25

# 3) P1：Hexagon CDSP NPU（必须先重编安装 libcdsprpc.dylib 以启用 apps_mem 回调，再跑完整 x1e_npu_bench）
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh"
bash tools/cdsp-npu/build.sh
sudo install -o root -g wheel -m 755 build/cdsp-npu/libcdsprpc.dylib /usr/local/lib/libcdsprpc.dylib
sudo sysctl -w debug.x1e_cdsp_pas=2
X1E_NPU_DEBUG=1 "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/build/cdsp-npu/x1e_npu_bench"
sysctl debug.x1e_cdsp_stats
```

---

## 二十二、2026-12-18 第十三轮 Wi-Fi & 802.1X 专项根治交付

### 1. 本轮修复汇总（全部代码行级实锤）
- **802.1X 企业网 4-way 握手阻塞（EAP 110 ms 死循环）**：
  - 实锤根因：`supplicant.config` 未定义 `CONFIG_IEEE8021X_EAPOL` 导致 `src/rsn_supp/pmksa_cache.c` 编译为空桩（`pmksa_cache_add/get` 仅 8 B 恒返 `NULL`），收到带 PMKID KDE 的 EAPOL-Key M1 后 `wpa_supplicant_get_pmk()` 无法清零 `abort_cached`，4.1 ms 内经控制口回发 `EAPOL-Start` 触发 AP 重启 `EAP-Request/Identity`。
  - 修复：`patches/drivers/Ath12kWifi-8021x-enterprise.patch` 在 `prepare-supplicant.py` 为 `CONFIG_DRIVER_SHENG` 启用真实 `pmksa_cache.c`（已校验 `_pmksa_cache_add` 476 B / `_pmksa_cache_get` 132 B / `_pmksa_cache_flush` 408 B），并在 `nw_supplicant_frontend.c` / `driver_sheng.c` 加入 PMKSA 清理与 `MSG_INFO` 日志；`X1EEthernet.cpp` + `X1EWifiEthernet.h` + `X1EWifi.cpp` + `X1EApple80211.cpp` 在 4-way 完成后补发 `IOMessage 0xe0000130`（`kIOMessageServicePropertyChange`）唤醒 `eapolclient`，并修正 `kAuthUpperWpa (0x1)` / `kAuthUpperWpa2 (0x4)` 位掩码。
- **开机无网、必须手动开关一次 Wi-Fi**：
  - 修复：`patches/drivers/Ath12kWifi-control-toplevel.patch` 让 `nw_mainline.c:ready()` 尊重 `radio.enabled` 不再误置 `NW_STA_IDLE`；`X1EWifi.cpp` 推迟首次 `nw_wifi_power(1)` 至 `st.channels > 0`（`ath12k` 注册完主网卡后）并移除阻塞 `airportd` 的开机全频段首扫。
- **重启/停用 `x1e-wpa_supplicant` 触发 `lx_rt.c:249` 内核 Wi-Fi 停机**：
  - 修复：`patches/drivers/Ath12kWifi-control-toplevel.patch` 在 `lx_os.h` / `lx_rt.c` 新增 `LX_WQ_TOPLEVEL`（`system_toplevel_wq`），`nw_control.c` 将 `control_work` 切至顶层队列，确保 `closed()` → `dev_close()` → `cancel_work_sync()` 永不嵌套在运行中的工作项里触发 `BUG_ON(is_running(work))`。
- **同步交付**：新版 `x1e-wpa_supplicant` 已直接写入 macOS `/usr/local/libexec/x1e-wpa_supplicant`（SHA-256 校验通过），无需在 macOS 端手动重装；新 KC + `.gpuaddon` + `.adt` 已部署至 `/boot`。

### 2. 第十三轮回 macOS 验收步骤（直接重启进入 macOS 即可，无需手动开关 Wi-Fi）
```bash
# 1) 验证开机无需手动开关 Wi-Fi 即自动扫网/连网（不再出现 scan -> 50 ENETDOWN）
sysctl -b debug.x1e_wifi_a80211_log | grep -E "scan request|power set|driver_available" | head -n 30

# 2) 连接企业 802.1X Wi-Fi，确认 4-way handshake 完成、拿到 IP 且不再 110ms 循环 EAP
/usr/bin/log show --last 2m --predicate 'process == "eapolclient" OR process == "x1e-wpa_supplicant"' --style compact | tail -n 50
sysctl -b debug.x1e_wifi_a80211_log | grep -E "cipher key|802\.1X|4-way|enterprise" | tail -n 25
ifconfig en0
```

### 5. 第十二轮补充：USB 扩展坞有线网卡（`2109:0817` → `0bda:8153`）精准采证与对照清单（2026-12-18）

> **阶段定性（已排除硬件/驱动不兼容）**：
> - **硬件与驱动链均正常**：同机 Linux 实测 `a600000.usb` → `4-1`（VIA Labs VL817 `2109:0817`，5 Gbps）→ `4-1.4`（Realtek RTL8153 `0bda:8153`，Rev `31.00`，5 Gbps，`carrier on`），芯片原生提供 **Config 2 = 标准 USB CDC-ECM**（`02/06/00` + `0a/00/00`）；当前 `kc-x1e.macho` 已完整内置 `com.apple.driver.usb.realtek8153patcher`（含 `0bda:8153`，无 `IOMatchDefer`）、`AppleUSBCDCCompositeDevice` 与 `AppleUSBECMControl`/`AppleUSBECMData`；反汇编确认 `AppleUSBXHCI` 的 Slot Context / Route String / EP0 MPS(512) 均符合 xHCI 规范。
> - **前两轮未生效原因**：① 第十一轮仅改了驱动层 CDC-ECM personality，但实机卡在更底层的 Hub 下游枚举（`02240000` 读 18 B 设备描述符报 `0xe00002ed`，连 VID/PID 都未读出）；② 第十二轮关闭的 DWC31 ParkMode 在 Linux 基线（`GUCTL1=0x81001808`）本就未关闭，且 1 小时运行后 512 KiB 内核日志环被 GPU 日志回绕覆盖，尚未拿到 `DWC3 pre` / `PORTPMSC` / `Slot1..4` / `IR[0..1]` 现场。
> - **待精准定位的 3 个真嫌疑**：① **USB 3.0 LPM（U1/U2）**：本机 Linux DT 明确设置了 `snps,dis-u1-entry-quirk` 与 `snps,dis-u2-entry-quirk`，需核查 macOS 是否向 `PORTPMSC` / Hub 下游口写入了 U1/U2 超时；② **DWC3 寄存器与 Linux 基线差异**（Linux 正常工作值：`GCTL=0x00101000`、`GUSB3PIPECTL=0x030e1002`、`GUCTL1=0x81001808`）；③ **SS/HS 回落竞争或 `usbU3GuardianThread` 干预**。

#### 下次进 macOS 的 1 分钟实测步骤（无需改代码，直接采证）

1. **插着当前 VIA Labs 扩展坞 + 网线进入 macOS 后，执行以下命令采集完整现场（自动存到 `~/Desktop/usb-round12-diag.txt` 并在终端预览）**：
```bash
{
  echo "=== 1. X1EUsbXhci boot & diag (DWC3 pre / PORTPMSC / Slot1..4 / IR[0..1]) ==="
  /usr/bin/log show --last boot --predicate 'processID == 0 AND eventMessage CONTAINS "[x1e-usb]"' --style compact | head -n 160

  echo ""
  echo "=== 2. IOUSB tree & network ports ==="
  ioreg -p IOUSB -w0
  networksetup -listallhardwareports

  echo ""
  echo "=== 3. com.apple.usb enumeration / error trace ==="
  /usr/bin/log show --last boot --predicate 'processID == 0 AND subsystem == "com.apple.usb"' --style compact \
    | grep -E "02240000|02140000|02200000|02100000|8153|0817|2817|02ed|enumerate|LPM|U1|U2|resetAndCreateDevice" | head -n 80
} | tee "$HOME/Desktop/usb-round12-diag.txt"
```

2. **顺手做 2 个 10 秒对照实验（记录结果即可）**：
   - **对照 A（区分「所有 Hub 下游口不通」还是「仅 RTL8153 异常」）**：在同一个 VIA Labs 扩展坞的**其他空闲 USB 口**插一个普通 USB 3.0 U 盘或 USB 2.0 鼠标/键盘，看 macOS 能否正常识别，并再跑一次 `ioreg -p IOUSB -w0`；
   - **对照 B（排除单口 PHY/Retimer 差异）**：把扩展坞换插到机身**另一侧的 Type-C 口**（`usb-host0` 或 `usb-host2`），看 `ioreg -p IOUSB -w0` 与 `networksetup -listallhardwareports` 是否有变化。

3. **采集完后**：
   - 若要顺手同步回仓库，可直接把 `$HOME/Desktop/usb-round12-diag.txt` 里的关键输出贴回对话，或切回 Linux 后从 `/mnt/macos/Users/music/Desktop/usb-round12-diag.txt` 直接读取分析。

---

## 二十三、2026-12-18 第十三轮 macOS 实机验收与根因破案（Linux 第十四轮交接清单）

### 1. Wi-Fi 开机自动连网、断连队列与 `eapolclient` 机制验收
- **开机无网 / `ENETDOWN (50)` 修复：✅ 实机通过**
  - 本机 `17:28:55` 冷启动后，29.201 s `power set 1 -> 0`，29.341 s 首次 `scan request 10 (42 channels)` 直接返回 `0`（全程零 `ENETDOWN`），46.841 s 扫出 `39 networks held`，61.571 s **未手动开关 Wi-Fi** 即自动连接 `AndroidAP_60216` 并拿到 `192.168.43.71`。
  - `sysctl -b debug.x1e_wifi_stats`：`station: stage=4 state=6 freq=2462 sig=-37 rate_100kbps=1300 scans=4 frames=6106 bss=40 err=0`。
- **`control_work` 顶层队列（`Ath12kWifi-control-toplevel.patch`）：✅ 代码逻辑确认无问题**
  - `LX_WQ_TOPLEVEL` 在 `work_runnable()` 中限制 `g_nrunning == 0` 才派发，能彻底隔离 `closed() -> dev_close() -> cancel_work_sync()` 嵌套；`ready()` 尊重 `radio.enabled` 与 `X1EWifi.cpp` `bootPowerSent` 匹配。
- **`IOMessage 0xe0000130` 与 `AUTH_UPPER`：✅ 反汇编本机 `eapolclient` 确认完全对口**
  - `/System/Library/SystemConfiguration/EAPOLController.bundle/Contents/Resources/eapolclient` 对 `IORegistryEntryGetParentEntry(en0)`（即 `X1EEthernet`）注册 `IOGeneralInterest`，回调 `0x10000fea4` 精准比对 `messageType == 0xe0000130` 后直接走 `"4-way handshake complete"`。
  - `eapolclient` 查询 `APPLE80211_IOC_AUTH_TYPE`（`AUTH_UPPER`）比对集合为 `0x1 / 0x4 / 0x80 / 0x800 / 0x8000`（`0x1`/`0x4` 已正确修正；顺注：`X1EApple80211.cpp` 中 `kAuthUpperFt8021x` 当前写的是 `0x200`，实际 Apple80211 FT-802.1X 为 `0x80`，可在后续顺手补齐）。

### 2. 🔴 802.1X 漏网根因（反汇编已部署 `/usr/local/libexec/x1e-wpa_supplicant` 实锤）
- 已部署二进制 SHA-256 为 `ce1bb91e9cfe411758178bfec690c0faba010a6b11f34c8e5634aa24e8fc7c0c`，`_pmksa_cache_add` / `_pmksa_cache_get` 确实已编入，但**两条写入 PMKSA cache 的路径全被跳过**：
  1. **路径 A（`NW_CONTROL_PMK_UPDATE`）**：`nw_supplicant_set_external_pmk()` 中 `(void)bssid;` 后写死 `wpa_sm_set_pmk(supplicant->wpa, external_pmk, use_len, NULL, NULL)`；反汇编 `_wpa_sm_set_pmk`（`0x10001dce8`）为 `cbz x20, 0x10001dd28`（`x20 = bssid`），只要 `bssid == NULL` 就直接跳过 `_pmksa_cache_add`，`sm->cur_pmksa` 保持 `NULL`。
  2. **路径 B（M1 到来时 `_wpa_supplicant_get_pmk` 兜底）**：因未定义 `CONFIG_IEEE8021X_EAPOL`，反汇编 `_wpa_supplicant_init_eapol`（`0x10006794c`）仅两行 `mov w0, #0; ret`，导致 `sm->eapol`（`[x19, #0x4a0]`）恒为 `NULL`；反汇编 `_wpa_supplicant_get_pmk`：
     - `0x1000202f0`：`bl _pmksa_cache_get` 查空表返回 `NULL` → 置 `abort_cached (w24) = 1`；
     - `0x100020350`：`ldr x9, [x19, #0x4a0]; cbz x9, 0x100020530` → 因 `sm->eapol == NULL` **直接跳过 `_nw_supplicant_get_pmk` 与 `_pmksa_cache_add`**；
     - `0x100020530`：`w24 == 1` → 打印 `"RSN: no PMKSA entry found - trigger full EAP authentication"` 并再次发 `EAPOL-Start` 返回 `-2`。
- **Linux 第十四轮修复（仅改 `patches/drivers/Ath12kWifi-8021x-enterprise.patch` 重编 `x1e-wpa_supplicant` 即可，无需重链 KC）**：
  1. `nw_supplicant_set_external_pmk()` 传入真实 BSSID（优先入参 `bssid`，为空/全零时回退 `supplicant->bssid`）给 `wpa_sm_set_pmk()`，使 `_pmksa_cache_add` 立即计算 PMKID 并写入 `sm->cur_pmksa`；
  2. 在 `prepare-supplicant.py` 中放宽 `src/rsn_supp/wpa.c` `wpa_supplicant_get_pmk()` 里的 `sm->eapol` 判空（`CONFIG_DRIVER_SHENG` 下不要求 `sm->eapol != NULL`），让 `_nw_supplicant_get_pmk` 与兜底 `_pmksa_cache_add` 真正可达。

### 3. 🔍 USB 扩展坞 / Hub 下游全灭破案（实机对照 A + B 铁证）
- **实测结果（完整日志已存 `~/Desktop/usb-round12-diag.txt`）**：
  - **原口 `usb-host1`（`02000000`）**：`USB3.0 Hub@02200000`（`2109:0817`）与 `USB2.0 Hub@02100000`（`2109:2817`）正常枚举，`X1EUsbXhci` 日志漏出寄存器值确认 `GUCTL1` 已改 `0x81601808 -> 0x81631808`，但下游 `AppleUSB30HubPort@02240000`（RTL8153）仍持续 `getDescriptorGated length 18 -> 0xe00002ed`（`port-status = 13313 (0x3401)`、`ConnectCount = 98`、`AddressFailureCount = 5`、`EnumerationFailureCount = 94`）。
  - **对照 A + B（换插另一侧 Type-C 口 `usb-host0` + 扩展坞空闲口插鼠标）**：
    - `USB2.0 Hub@01100000`（`2109:2817`，480 Mbps）直连枚举成功（注：`debug.x1e_typec_status` 显示 `p0(o=2, m=0)`，本次未建立 USB 3.0 链路，反而刚好验证了纯 USB 2.0 Hub 路径）；
    - 下游**鼠标**（`AppleUSB20HubPort@01110000`）无反应：`endpoint 0x00: status 0xe0005000 (pipe stalled): 0 bytes transferred` / `invalid wMaxPacketSize 0x0000`；
    - 下游 **RTL8153（USB 2.0 降级态）**（`AppleUSB20HubPort@01140000`）同样报 `getDescriptorGated length 18 -> 0xe00002ed (transaction error)`。
  - **定性**：彻底排除 RTL8153 芯片、USB 3.0 LPM（U1/U2）与单口 PHY 问题——**所有普通外置 USB Hub 下游口（USB 2.0/3.0、低速/全速/高速/超高速）全部失败**。
- **真根因（与 `X1EUsbXhci.cpp` 已有代码完美互证）**：
  - `ioreg` 显示所有端口电源状态几乎全程卡在挂起/睡眠态：
    - Root Port `AppleUSB20XHCIPort@01100000`：`kPowerStateSuspended = 99%`（`769854ms`）vs `kPowerStateOn = 0%`（`194ms`）；
    - Hub 下游口 `01110000`（鼠标）：`kPowerStateSleep = 98%`、`CurrentPowerState = 1`；
    - Hub 下游口 `01140000`（USB 2.0 RTL8153）：`kPowerStateSleep = 91%`、`CurrentPowerState = 1`；
    - Hub 下游口 `02240000`（USB 3.0 RTL8153）：`kPowerStateSleep = 91%`、`CurrentPowerState = 1`。
  - `AppleUSBHostPort` 在 `Address Device` 后、首条 `GET_DESCRIPTOR` 前会把端口切入挂起态且因缺 Apple PM 回调卡死不恢复：Root Port 靠 `usbU3GuardianThread` 轮询 `PORTSC` 踢回 `U0` 才存活；外接显示器内置 Hub（`1a86:8091` port 3）此前靠 `X1EUsbTouchDevice::resumePort()`（`X1EUsbXhci.cpp:863-911`）在 `GET_DESCRIPTOR(len=8)` 前清 `PORT_SUSPEND` 才存活，但硬编码限定了 `hasDisplayHub() && speed==1 && port==3 && wLength==8`，无法覆盖普通 USB 2.0/3.0 Hub 及 `wLength==18` 设备。
- **Linux 第十四轮修复清单（`tools/stage1-kc/native-usb/X1EUsbXhci.cpp` + 重链 KC）**：
  1. **通用落地修复**：在 `X1EUsbXhci::opaque299_226219` 对所有设备统一创建带 Hub 唤醒能力的 `IOUSBHostDevice` 子类（不再限制 `speed==1 && hasDisplayHub()`），在首条 `GET_DESCRIPTOR (0x80, 0x06, 0x0100, wLength==8 || 18)` 前检查父节点是否为 Hub Port（从 `usb-port-number`/`port` 取端口号）：
     - `AppleUSB20HubPort`：发 `GET_PORT_STATUS (0xa3, 0, 0, port, 4)`，若 `PORT_SUSPEND (bit 2)` 置位则发 `CLEAR_PORT_FEATURE (0x23, 1, 2, port, 0)` 并等 25 ms 确认清零；
     - `AppleUSB30HubPort`：发 `GET_PORT_STATUS (0xa3, 0, 0, port, 4)`，若 `PLS ((status >> 5) & 0xf) == 3 (U3)` 则发 `SET_PORT_FEATURE (0x23, 3, 5 /* PORT_LINK_STATE */, (0 << 8) | port, 0)` 切回 `U0` 并等待确认 `PLS == 0`。
  2. **治本排查**：顺手排查 `AppleUSBHostPort` / `AppleUSBHubPort` 在 `Address Device` 后卡在 `CurrentPowerState = 1` 的电源状态机根因（若能治本，Root Port 与 Hub Port 均可自然保持 `kPowerStateOn`）。
  3. **日志可观测性**：自定义 KC kext 在 `log show` 中出现 UUID 格式串错位（`<decode: mismatch>` / `<compose failure [UUID]>`），建议给 `X1EUsbXhci` 增加 `debug.x1e_usb_log` sysctl ring buffer（参考 `X1EApple80211.cpp`）以便非 root 直接读取干净日志。

---

## 二十四、2026-12-18 第十四轮 Linux 修复落地与回 macOS 验收清单

### 1. 本轮修改摘要（全部构建与校验通过）
1. **802.1X 企业网 Wi-Fi 双路径 PMKSA 修复 + FT-802.1X 位掩码修正**：
   - `patches/drivers/Ath12kWifi-8021x-enterprise.patch`：
     - `userspace/driver_sheng.c` + `userspace/nw_supplicant_frontend.c`：`nw_supplicant_set_external_pmk()` 按 `bssid -> driver->bssid -> supplicant->bssid -> supplicant->pending_bssid` 传入真实 BSSID 给 `wpa_sm_set_pmk()`，使 `_pmksa_cache_add` 立即计算 PMKID 并写入 `sm->cur_pmksa`，并输出 `sheng: external PMK installed len=... bssid=...` 日志（不打印密钥字节）；
     - `tools/prepare-supplicant.py`：在 `src/rsn_supp/wpa.c` `wpa_supplicant_get_pmk()` 中为 `CONFIG_DRIVER_SHENG` 放宽 `&& sm->eapol` 判空（审计全文件确认为唯一一处 `&& sm->eapol` 门禁），使 M1 兜底路径 `_nw_supplicant_get_pmk -> _pmksa_cache_add -> _pmksa_cache_get` 同样可达；
   - `tools/stage1-kc/native-wifi/X1EApple80211.cpp`：修正 `kAuthUpperFt8021x = 0x0080u`（对齐本机 `eapolclient` 反汇编集合 `0x1/0x4/0x80/0x800/0x8000`）；
   - **二进制反汇编实锤**：新编 `x1e-wpa_supplicant`（SHA-256 `509e391c32ace399fa7e870ca8feadd478a30173593ea4bcab95d166795184d3`）已确认 `_nw_supplicant_set_external_pmk` 携带真实 BSSID 调 `_wpa_sm_set_pmk`，且 `_wpa_supplicant_get_pmk` 已无 `sm->eapol` 判空、直达 `_nw_supplicant_get_pmk` 与 `_pmksa_cache_add`。已同步写入 macOS `/usr/local/libexec/x1e-wpa_supplicant`（`root:wheel 0755` + SHA-256 校验）与 `.gpuaddon`。
2. **USB 扩展坞 / 全 Hub 下游口通用唤醒 + `debug.x1e_usb_log` 日志环**：
   - `tools/stage1-kc/native-usb/X1EUsbXhci.cpp`：
     - 放开 `X1EUsbXhci::opaque299_226219` 对所有设备统一返回 `X1EUsbTouchDevice::create(this, speed & 0xffu, address)`（可通过 boot-arg `x1e-usb-hub-wake=0` 回退至仅显示器触摸屏模式）；
     - 在 `X1EUsbTouchDevice::deviceRequest` 拦截 Hub 下游设备的 `GET_DESCRIPTOR (0x80, 0x06, 0x0100, wLength==8 || 18)`，沿 IORegistry 收集最多 4 级 Hub 跳点并由外向内唤醒：`AppleUSB20HubPort` 清 `PORT_SUSPEND`（`0x23, 1, 2, port, 0` + 等 25 ms 轮询），`AppleUSB30HubPort` 置 `PORT_LINK_STATE = U0`（`0x23, 3, 5, (0<<8)|port, 0` + 等 15 ms 轮询）；每次均记录 `GET_PORT_STATUS` 与 `GET_DESCRIPTOR` 返回值；
     - 新增 64 KiB 中断安全环形日志 `debug.x1e_usb_log`（`SYSCTL_OID_MANUAL`，非 root 可直接 `sysctl -b debug.x1e_usb_log`），全量镜像 `[x1e-usb]` 与 `X1EUsbTouch` 日志；若热插拔出现 Hub 描述符失败，自动在后台补抓最多 4 次 `hub-err` 快照（含 `PORTPMSC`、`Slot1..4`、`DCI[1..6]`、`IR[0..1]`）。
3. **验证与部署**：
   - `test_usb_touch`（ASan/UBSan）通过；`KC_ONLY=1 build-kc-x1e.sh` 零报错重链完成；`verify_kc` 校验通过（`85.66 MiB`, `108 fileset entries`）；`config/unixnu.toml` `args` 长度 `340 <= 1023`；新 KC + `.gpuaddon` + `.adt` 已部署至 `/boot`。

### 2. 第十四轮回 macOS 验收步骤（直接重启进 macOS，无需手动重装 supplicant）
```bash
# 1) 802.1X 企业网 Wi-Fi 验收（连接企业网后执行，确认 PMK 安装、4-way 完成且拿到 IP）
shasum -a 256 /usr/local/libexec/x1e-wpa_supplicant
/usr/bin/log show --last 3m --predicate 'process == "eapolclient" OR process == "x1e-wpa_supplicant"' --style compact | tail -n 60
sysctl -b debug.x1e_wifi_a80211_log | grep -E "cipher key|802\.1X|4-way|enterprise" | tail -n 25
ifconfig en0

# 2) USB 扩展坞（RTL8153 有线网卡 + 外接鼠标/U盘）验收 + 完整 xHCI/Hub 日志采集
{
  echo "=== 1. debug.x1e_usb_log ==="
  sysctl -b debug.x1e_usb_log
  echo ""
  echo "=== 2. IOUSB tree & network ports ==="
  ioreg -p IOUSB -w0
  networksetup -listallhardwareports
} | tee "$HOME/Desktop/usb-round14-diag.txt"
```
- **若扩展坞网卡/鼠标直接出现**：`networksetup -listallhardwareports` 应出现 USB 10/100/1000 LAN（`en1`/`en2`）并可 DHCP 拿 IP，`debug.x1e_usb_log` 中可见 `hub-wake ... -> ...` 与 `hub-desc ... -> ret=0x0 xfer=18`。
- **若仍有 Hub 下游口失败**：`~/Desktop/usb-round14-diag.txt` 中的 `debug.x1e_usb_log` 将首次无损给出真实 `wPortStatus`/`PLS`、`DWC3 pre`、`PORTPMSC`、`Slot1..4`、`DCI[1..6]` 与 `IR[0..1]` 现场，切回 Linux 即可一击定音。

---

## 二十五、2026-12-18 第十四轮 macOS 实机验收（USB 扩展坞/有线千兆网卡/鼠标 & 802.1X 企业网双线毕业）

> **验收环境与产物核对**：
> - 机型/系统：Lenovo Yoga Slim 7x 83ED，macOS 27.3（`25.5.0`）。
> - 本轮生效产物：
>   1. **新 KC（`X1EUsbXhci` 通用 `x1e-usb-hub-wake=1` + `debug.x1e_usb_log`）**；
>   2. **新版 `/usr/local/libexec/x1e-wpa_supplicant`**（`851,072 B`，`Dec 18 18:03`，SHA-256 `509e391c32ace399fa7e870ca8feadd478a30173593ea4bcab95d166795184d3`）。

### 1. 验收结果总览

| 测项 | 实机结论 | 关键实测证据 |
| :--- | :---: | :--- |
| **① USB 扩展坞 + 有线千兆网卡 (`en1`) + 鼠标** | **✅ 全线毕业** | • `debug.x1e_usb_log` 干净输出：`hub-wake loc=0x1240000 USB3 port=4 PLS=3 0263.0000 -> 0203.0040 (PLS=0) res=0`（`len=18 -> ret=0 xfer=18`）及 `hub-wake loc=0x1110000 USB2 port=1 0107.0000 -> 0103.0004 res=0`（`len=8/18 -> ret=0`）；<br>• `AppleUSB30HubPort@01240000`：**5 Gbps 枚举 `0bda:8153`（RTL8153）**，`EnumerationFailureCount=0`、`AddressFailureCount=0`、`USB3LinkFailureCount=0`，零 `0xe00002ed`；<br>• `AppleUSBCDCCompositeDevice` + DriverKit `AppleUserECM` / `AppleUserECMData` 正常匹配生成 **`en1`**，插网线后协商 **`1000baseT <full-duplex>` / `1.00 Gbps`**、`link quality: 100 (good)`，跑通有线 802.1X EAP-PEAP 与 DHCP；实测 `Ipkts=1204/Ierrs=0`、`Opkts=452/Oerrs=0`，`en1` 直出 `ping 223.5.5.5` **4/4 零丢包（avg 6.58 ms，5.87–6.97 ms）**；<br>• `Razer Basilisk`（`1532:0064`）经 USB 2.0 Hub Port 1 正常枚举并匹配 `AppleUserUSBHostHIDDevice` / `AppleUserHIDEventDriver`，使用正常。 |
| **② 802.1X 企业网 Wi-Fi (`en0`)** | **✅ 毕业（UI 正常，首次切换偏慢待可选加速）** | • 反汇编确认 `_nw_supplicant_set_external_pmk` 已传真实 `bssid`（为空依次回退 `+0x140` / `+0x146`），`_wpa_supplicant_get_pmk` 已去除 `sm->eapol == NULL` 跳过分支；<br>• 实测完整链路：`en0: PMKSA-CACHE-ADDED` → `sheng: external PMK installed len=32` → `sheng: 802.1X PMK ready (64 bytes, buffered=0)` → `en0 EAP-PEAP: successfully authenticated` → `WPA: Key negotiation completed [PTK=CCMP GTK=CCMP]` → `CTRL-EVENT-CONNECTED` → `a80211: 802.1X 4-way handshake complete` → DHCP `BOUND`；<br>• 5 GHz CH 56（`5280 MHz`），`tx 400.0 Mbps`（MCS 9, NSS 2, RSSI -53），`en0` 直出 `ping 223.5.5.5` **4/4 零丢包（min 8.47 ms）**，菜单栏 UI 显示正常。 |
| **③ 全子系统回归** | **✅ 无退化** | 开机零手动开关自动连网（`wifip2pd` 零 `there is no Wi-Fi`）；电池健康 `Condition: Normal` / `Maximum Capacity: 94%` / `Cycle Count: 64`；GPU `preempt=1, slumber entries=1 wakes=1 fail=0`；ADSP 音频 `st=12 readyMs=238, audio st=70 err=0`；蓝牙 `status=2 err=0`；HID `hid_irq=2`；温控 `tsens max=55.0C valid=1, ec_fan=3836`；`X1EEAN fails=0`；摄像头 `allowed=3`。 |

### 2. 802.1X 切换偏慢（~42 s）实机时间线与后续可选优化（P2）
- **实测时间线（个人热点切至 5 GHz 企业 802.1X）**：
  1. `18:20:13.69`（`587.198 s`）首次点击企业网 → 3 s 后（`18:20:16.66`）`x1e-wpa_supplicant` 发生一次 `CTRL-EVENT-TERMINATING` 重启，新进程重新扫网未及完成，`eapolclient`/`airportd` 在 10 s 处（`597.306 s`）超时发 `leave request 22`；
  2. `18:20:24.2`（`597.717 s`）第 2 次尝试，关联耗时 **7.45 s**（`605.172 s` `802.1X association complete`），仅 **28 ms 后（`605.200 s`）** 即踩到 `airportd` join 超时收到 `leave request 22`，并触发 `wpa_supplicant` 将目标 BSSID 加入 **10 s ignore list**；
  3. `18:20:42.89`（`616.421 s`）第 3 次尝试，`623.797 s`（+7.38 s）关联完成 → `628.950 s`（+5.15 s）完成 EAP-PEAP + PMKSA + 4-way 握手 → `18:21:01` DHCP `BOUND`。
- **可选优化方向（后续回 Linux 顺手可做）**：
  1. **定向频点扫描加速**：`X1EApple80211.cpp` 在 `join` 阶段已通过 `find_bss_for_join()` 命中缓存 BSS 频点（如 `5280 MHz`），若将该频点（`freq_list`）传递给 `x1e-wpa_supplicant`，可省去每次关联前 ~7.3 s 的全频段扫描，直接避免踩到 `airportd` 7.5 s join 超时与 10 s ignore list，预计连接耗时可由 ~42 s 压至 **<3 s**；
  2. **避免切换网络时无谓重启 `x1e-wpa_supplicant`**（排查 `18:20:16.66` 触发重启的来源）；
  3. **附记**：`State:/Network/Interface/en0/AirPort` 中 `BusyUI` 仍留 `TRUE`（实测顶部菜单栏 UI 显示正常，暂不影响使用）；
  4. **待测遗留**：第十二轮补齐的 Hexagon CDSP NPU `apps_mem`（需先在 macOS `bash tools/cdsp-npu/build.sh` 并安装新版 `libcdsprpc.dylib` 后跑 `x1e_npu_bench`）尚未在本轮测试，可择机单测。

### 3. 附记：VIA Labs 扩展坞 HDMI 口无信号排查结论（暂缓 · 留待按需实现）
- **实机现象与采证（2026-12-18 18:30）**：在已正常跑通 `USB3.0 Hub` + `RTL8153` 有线网卡的 VIA Labs 扩展坞上接入 HDMI 线无画面输出；采集 `sysctl debug.x1e_typec_status` 确认 Port 2 已正常完成 DP Alt Mode 与 HPD 握手：`p2(v=1,o=1,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`，但 `debug.x1e_dp0_port=0`、`debug.x1e_dp0_changes=0`、`debug.x1e_dp0_status=unprobed`，`x1e-dp0d` 未触发建链。
- **定位结论**：`X1ETypecDp.h` 的 `desktopPort()`（`L218-L222`）及 AUX/链路训练入口（`L2456`、`L2638`）当前仅放行纯 4-lane DP（`mux=2, pin=3/5`），主动过滤了扩展坞协商的 **USB 3.0 + 2-lane DP Combo 模式（`mux=3, pin=4`）**；且 `qmpComInitDp()` 复位公共 PHY、`qmpDpPhyPowerOn()` 同时覆写 TXA/TXB 在 Combo 模式下会干扰同口 USB 3.0。
- **结论**：暂不改动内核，详记于 `NOTES.md` 第三章第 13 节；日常如需 HDMI 输出先用纯 Type-C 转 HDMI/DP 线（`mux=2`）直连空闲 C 口，后续有需要再补 2-lane Combo PHY 安全适配。

---

## 二十六、2026-12-18 第十五轮 Wi-Fi / 802.1X 切网提速与稳定性修复落地及回 macOS 验收清单

### 1. 本轮定位与修改摘要
1. **根治切网时 `x1e-wpa_supplicant` 3 s 重启（`CTRL-EVENT-TERMINATING` / `exit(0)`）**：
   - `tools/stage1-kc/native-wifi/X1EApple80211.cpp`：`associate()` 从已连接态切换网络时，不再调用 `drain_leave()` 额外排入一次 `NW_CONTROL_DISCONNECT_REQUEST`（原实现立即返回 0 ms 导致与 `nw_wifi_connect_ex()` 竞态触发连续两次 `nw_cfg80211_begin_attempt()`），改为清主机侧状态 + `post_link_down(false, 0)` 后直接进入 `nw_wifi_connect_ex()`（单次 `nw_cfg80211_begin_attempt()` + `REMOVE_NETWORK all`），同时在日志打印命中缓存频点；
   - `patches/drivers/Ath12kWifi-fast-join-scan.patch`（`userspace/driver_sheng.c`）：将 `nw_control_client_exchange` 超时由 `3000 ms` 提高至 `8000 ms`（高于 `ath12k` 内部 3–5 s WMI 超时），并在 `sheng_rpc` / `sheng_scan_results` / `sheng_drain` 调用 `eloop_terminate()` 前补充 `MSG_ERROR` 日志。
2. **根治每次切网 7.4 s 全频段扫网踩爆 `airportd` 7.5 s join 超时**：
   - `patches/drivers/Ath12kWifi-fast-join-scan.patch`：
     - `src/nw_mainline.c`：新增 `kcalloc` 堆分配持久 `ssid_freq_cache`（32 SSID × 16 频点，绕开 KC 固定 `__DATA` 间隙限制，在 `scan_snapshot` 与 `ASSOC_RESULT` 成功时更新，不受 `cfg80211_bss_expire` 30 s 过期影响）；`nw_wifi_connect_ex()` 收集目标 SSID 全部候选频点（精确 BSSID → 现网 BSS 按信号降序 → 历史缓存），经 `NW_CONTROL_JOIN_REQUEST` 的 `NW_CONTROL_ATTR_SCAN_FREQUENCIES` 下发；
     - `src/nw_cfg80211_control.c`：`NW_CONTROL_INFO` 回复附带全部启用的非 6 GHz（2.4+5 GHz）硬件信道列表（零新增 RPC、零 ABI 变更）；
     - `userspace/driver_sheng.c`：实现三级 join 扫网状态机——Stage 1 扫描缓存候选频点（1–4 信道，~0.15–0.4 s）→ Stage 2 扫描非 6 GHz（2.4+5 GHz，~2.2 s，仍远低于 7.5 s 超时）→ Stage 0 全频段（含 60 个 6 GHz 信道）；仅在 `sheng_rpc(NW_CONTROL_SCAN) == 0` 时推进阶段（`-EBUSY` 不丢频点提示）；`sheng_authenticate()` 时清零阶段；新增 `MSG_INFO` 频点与阶段日志。
   - `tools/stage5-wifi/build-ath12k-objs.py` + `tools/stage5-wifi/build-supplicant-macos.sh`：接入栈式补丁自动应用（`Ath12kWifi-8021x-enterprise.patch` → `Ath12kWifi-fast-join-scan.patch`）。
3. **验证与部署**：
   - 完整补丁栈从干净 `HEAD` 正向应用零 fuzz、零 reject、字节一致；
   - `test-mainline-runtime.py` 通过（`allocations=3749 frees=3749`）；
   - `build-supplicant-macos.sh` 编译通过（`851,072 B`，SHA-256 `81abee6a1fd9f7b3ca7d9c8921c2da8c07f1b26a793a628903a1d45679125440`），反汇编确认 `_sheng_rpc` 超时 `0x1f40`（8000 ms）与双路径 PMKSA 符号完整；
   - `build-ath12k-objs.py`（128/128）+ `KC_ONLY=1 build-kc-x1e.sh`（`verify_26c60`: `85.66 MiB`, `108 fileset entries`, 0 vtable problems）通过；`config/unixnu.toml` `args` 长度 `340 <= 1023`；
   - 已部署新 KC + `.gpuaddon` + `.adt` 至 `/boot`（`BootNext=0003`，未改 `BootOrder`），并已同步写入 macOS `/usr/local/libexec/x1e-wpa_supplicant`（`root:wheel 0755`，SHA-256 校验通过，APFS 已 `sync` 卸载刷新）。

### 2. 第十五轮回 macOS 验收步骤（直接重启进 macOS，从个人热点/普通 Wi-Fi 点击切换至 5 GHz 企业 802.1X Wi-Fi）
```bash
# 1) 核对新版 supplicant 已就位（应为 81abee6a...）
shasum -a 256 /usr/local/libexec/x1e-wpa_supplicant

# 2) 从普通 Wi-Fi 切换至 802.1X 企业网后，检查：
#    - 无 CTRL-EVENT-TERMINATING 重启
#    - 命中 sheng: join request ... stage=1 与 sheng: scan stage=1 freqs=... -> 0
#    - 一次关联成功，不再触发 leave request 22 与 10 s ignore list
/usr/bin/log show --last 2m --predicate 'process == "x1e-wpa_supplicant" OR process == "eapolclient"' --style compact | grep -E "sheng:|CTRL-EVENT|PMKSA|EAP-PEAP|Key negotiation|Trying to|Associated|ignore" | tail -n 50
sysctl -b debug.x1e_wifi_a80211_log | grep -E "switching network|join from|leave request|802\.1X|4-way" | tail -n 30
ifconfig en0
```

### 3. 2026-12-18 第十五轮 macOS 实机验收

> 本节合并自 macOS 侧的历史记录，使用 KC `9158032dd903`。该版阶段 1 黑屏后已停测。后续诊断版的结果见[第二十八节](#s2idle-92add15f0435)。

> **验收环境与产物核对**：
> - 机型/系统：Lenovo Yoga Slim 7x 83ED，macOS 27.3（`25.5.0`），KC `9158032dd903`（`S2Idle-待验证-Codex-9158032dd903.md` 同次构建，含 `X1ENVRAMController`、Wi-Fi `hint_freqs`、CDSP NPU `apps_mem` 与分阶段 S2Idle）。
> - 本轮生效用户态产物（2026-12-18 20:53–21:52 由 Linux 侧部署）：
>   1. `/usr/local/libexec/x1e-wpa_supplicant`（`851,072 B`，SHA-256 `81abee6a1fd9f7b3ca7d9c8921c2da8c07f1b26a793a628903a1d45679125440`）；
>   2. `/usr/local/lib/libcdsprpc.dylib`（`72,256 B`，SHA-256 `4c109047793299b1dcf1461bc7171f90770d4944806d28cc3902de1f5ca06349`）；
>   3. `/usr/local/bin/x1e_npu_bench`（`68,112 B`，SHA-256 `59419871cd594e05402ec8cd3f85377b88d276186fb4475981cc500165198619`）；
>   4. `/usr/local/bin/x1e-npud`（`71,328 B`，SHA-256 `a4f29766560eaad3a305ea6c864452a020e8e38bac816be616820dd429568137`）；
>   5. `/usr/local/lib/dsp/libx1e_npu_skel.so`（`133,112 B`，SHA-256 `8500cae334138fce19caaec003ec82765cc2b5bed5911642cc360e0b368a7965`）。

#### 重启前的四项实测

| 测项 | 当前结论 | 关键实测证据 |
| :--- | :---: | :--- |
| **① `X1ENVRAMController` 双 Bank NVMe NVRAM 持久化** | **✅ 写入、刷盘和重启读回通过** | • `ioreg`: `X1ENVRAMController` active，`nvram-bank-count=2`，`nvram-bank-size=0x2000`；`IODTNVRAM` `SystemUsed=825`，`01:battery-health`（`Present=Yes, Size=193, Write=157`），电池健康保持 `Condition: Normal / Maximum Capacity: 94% / Cycle Count: 64`；<br>• 写入前 `debug.x1e_nvram_status`: `ready=1 banks=2 bank=1 reads=2 writes=1 syncs=1 errs=0 lastGen=2 dirty=00 lba=1320272832`；<br>• 执行 `sudo nvram x1e-persist-test="ok-20261218"` 后立即读回正常，约 15 s 后 `IODTNVRAM` 自动刷盘切 Bank：`bank=0 writes=2 syncs=2 errs=0 lastGen=3 dirty=00`；<br>• 重启读回结果见下文。 |
| **② Wi-Fi 定向频点快连优化（`20:53` 新版 `x1e-wpa_supplicant`）** | **✅ 5 GHz 开机快连通过（802.1X 切网待有企业网环境补测）** | • 开机实测日志命中新路径：`sheng: loaded 40 non-6GHz fast-join fallback channels` → `sheng: join request enterprise=0 hint_freqs=2 first=5180 stage=1`；<br>• 从 `join request` 到 `CTRL-EVENT-CONNECTED` 仅耗时 **0.354 s**（`22:46:31.373 → 22:46:31.727`，5 GHz CH 36 / `5180 MHz`，`tx 576.4 Mbps`），`State:/Network/Interface/en0/AirPort` `BusyUI : FALSE`。 |
| **③ Hexagon CDSP NPU 全栈（`21:52` 新版）** | **🧪 核心算子历史首通；抓到 2 个实机 Bug** | • `debug.x1e_cdsp_pas=2` **56 ms 一次性拉起**（`st=11, glinkUp=1, rootPdStage=5, err=0`）；<br>• `x1e_npu_open(unsigned=1) rc=0 in 45.73 ms`（`cb=2, bank=68, sid=0xc02, clientId=100`）；**`module_open(libx1e_npu_skel.so) rc=0`（`apps_mem` 反向 RPC 彻底打通）**；<br>• `SYS_INFO`: Hexagon v73 (`arch=0x73`)、`hvx_units=1024`、`vtcm_kb=8192`、`hmx_flags=0x3`、`hmx_lock_rc=0`、`dsp_mhz=1401`；<br>• 实测成绩与两项异常见下文。 |
| **④ #2 S2Idle 睡眠与唤醒（KC `9158032dd903`）** | **✅ 第 1 步只读检查通过（重启后阶段 1 黑屏，已停测）** | • 开机只读检查全部符合预期：`debug.x1e_sleep_enable=0`、`stage=3`、`flags=0`、`max=0`，`machdep.x1e_sleep` `count=0 aborts=0 last_reason=none(0) missing=0`，无内核电源断言；<br>• 因当前测试完 NPU 后残留一个 `?E` 僵尸 `X1ECdspUserClient` 且未插电源，重启清理现场、验证 NVRAM 并接通电源后，仅测了阶段 1。 |

#### Hexagon CDSP NPU 跑分与两项异常
- **实测跑分明细（`invOk=1651, invErr=0, invTo=0`）**：
  - `ECHO 1000x`：`avg_rtt=0.155 ms`（`155.4 us/call`）
  - `GEMM_FP16 256×256×256`：`single=1.05 ms`, `avg=0.41 ms`（`82.65 GFLOPS`, `max_err=0.00777`）
  - `GEMM_Q4_0 4×256×512`：`0.39 ms`（`max_err=0.000007`）；`1×1024×2048`：`3.21 ms`（`1.31 GOPS`, `sample_err=0.000000`）；`64×1024×2048`：`33.59 ms`（`7.99 GOPS`, `sample_err=0.000001`）
  - `PACK_Q4_F16 1024×2048`：`11.96 ms`（`max_err=0.000244`）
  - `GEMM_FP16 1024×1024×1024`：`f=0` **`4.15 ms`（`517.09 GFLOPS`）** / `f=1` `4.48 ms`（`479.67 GFLOPS`），`sample_err=0.000030`
  - `GEMM_FP16 1×1024×2048(f=1)`：`2.25 ms`（`1.86 GFLOPS`, `diff_vs_q4=0.000000`）；`64×1024×2048(f=1)`：`9.84 ms`（`27.28 GFLOPS`, `diff_vs_q4=0.000724`）
  - `CONV2D_FP16 8→8 16×16`：`rc=0`（`corner=1.699 center=3.699`）；`DWCONV3_FP16 8ch 16×16`：`rc=0`（`corner=0.300 center=0.550`）
  - `HMX_GEMM_FP16_PREPACK 1024×1024×1024`：`prepack=2.89 ms`, `avg=3.85 ms`（**`0.558 TFLOPS`**, `max_err=0.000002`）
  - `HMX_GEMM_UNALIGNED_BIAS_SILU 77×95×65`：`rc=0`（`max_err=0.000229`）
  - `HMX_CONV3X3_NHWC 56×56×64→64`：`avg=1.47 ms`（**`157.51 GFLOPS`**, `sample_err=0.000061`）
  - `HVX_DWCONV3_NHWC 112×112×64`：`avg=3.17 ms`（`4.57 GFLOPS`）
  - `EXEC_GRAPH_6LAYER_CNN`：`2.83 ms`（`max_err=0.000005`）
  - `EXEC_GRAPH_8LAYER_VTCM 512×512×512`：`avg=1.48 ms`（**`1.448 TFLOPS`**, `row0_err=0.000384`）
  - `STRESS_HMX_500x 256×256×256`：`total=264.01 ms`（`0.528 ms/iter`, **`fail=0`**）
- **🔴 实机 Bug 1：`HMX_GEMM_W8A8` 数值精度错误且性能极低**：
  - `HMX_GEMM_W8A8_VERIFY 64×32×32` 输出多处 `W8A8_BAD`（如 `m=0 n=0 C=-0.6147 ref=-0.0550 err=0.5597`，`m=0 n=2 C=-0.1613 ref=0.1450 err=0.3063`），`max_err=0.799629`、`C[0..2]=[-0.615 -0.323 -0.161]`；
  - `HMX_GEMM_W8A8_1024 1024×1024×1024` 耗时 `118.82 ms`（仅 `18.1 GOPS`，`sample_err=0.098000`），需回 Linux 核查 W8A8 tile 排布/量化缩放与 HMX 指令路径。
- **🔴 实机 Bug 2：`--child-leak-test` 子进程异常退出在内核态永久卡死（`?E`）**：
  - `STRESS_HMX_500x` 结束后进入默认 `--child-leak-test`（子进程打开 NPU 后不调用 `close` 直接退出），父进程 PID `1491` 经 `sample` 确认永久阻塞在 `main+26708 -> __wait4`；
  - 子进程 PID `1498` 卡死在内核退出态 **`?E+`**（对父进程 `Ctrl+C` 后被 `PID 1` 领养仍持续处于 `?E`），`ioreg` 显示 `X1ECdspUserClient`（`id 0x100000512`）未释放，`debug.x1e_cdsp_stats` 停在 `activeNpu=1 cbMask=0x3 tx=1653 rx=1651`（存在 2 个未返回的 in-flight RPC）；
  - 根因方向：核查 `X1ECdspUserClient::clientClose()` / `clientDied()` 在用户态反向 `adsp_listener` 线程已终止且仍有挂起 RPC 时是否发生锁竞争或无超时等待（需保证 teardown 路径有界退出/取消阻塞中的 listener RPC）。

#### 重启后的实机验收（2026-12-18 23:13–23:24）

##### ① `X1ENVRAMController` 跨重启 NVRAM 持久化 — **✅ 彻底毕业**
- 重启后（`kern.boottime = 23:13:52`）实测：
  - `nvram x1e-persist-test` 完整读回 **`ok-20261218`**；
  - `debug.x1e_nvram_status`: `ready=1 banks=2 bank=0 reads=2 writes=1 syncs=1 errs=0 lastGen=6 dirty=00 lba=1320272832`；
  - `IODTNVRAM` `"01:battery-health"={"Write"=29,"Read"=1,"Init"=11,"Size"=193,"Present"=Yes}`（`Init=11` 实锤开机直接从持久 NVMe NVRAM 恢复），`system_profiler SPPowerDataType` 显示 `Condition: Normal / Maximum Capacity: 94% / Cycle Count: 64`；
  - 另附带实锤：随后在 S2Idle 阶段 1 黑屏强制断电重启后（`23:21:27`），`x1e-persist-test` 仍为 `ok-20261218`、`debug.x1e_nvram_status` 为 `bank=1 lastGen=8 errs=0`（此前 `sudo nvram -d` 发生在黑屏前 <15 s 的 debounce 窗口内尚未刷盘，且异常掉电未损坏双 Bank 镜像）。
- 顺带复测 **② Wi-Fi 定向频点快连**：重启开机再次命中 `sheng: join request enterprise=0 hint_freqs=2 first=5180 stage=1` → `sheng: scan stage=1 freqs=2 first=5180 -> 0`，`23:14:30.286 → 23:14:31.815`（**1.53 s**）自动连网，CDSP 归零干净（`activeNpu=0`）。

##### ④ #2 S2Idle 睡眠与唤醒（KC `9158032dd903`，阶段 1）— **❌ 黑屏卡死，已停止后续阶段**
- **测试条件**：接通交流电源（`Using AC (Charge: 74%)`）、保持开盖、开机只读基线全部通过（`enable=0, stage=3, flags=0, max=0, count=0, aborts=0`），严格按 `S2Idle-待验证-Codex-9158032dd903.md` 仅执行阶段 1：`x1e_s2_once 1 0`。
- **实机现象**：执行后直接黑屏，等待约 **2.5 分钟**既未唤醒也未触发自动重启（与第八轮立刻硬重启不同），用户长按电源键强制重启；无 panic 报告（`/Library/Logs/DiagnosticReports/*panic*` 为空），桌面记录 `S2Idle-1-0-58XLcu` 仅有睡前快照（`23:18:28`, `stage=1 flags=0 count=0`），**未写入睡后快照**（说明未从睡眠路径返回至用户态 45 s 轮询）。
- **精确时间线采证（`pmset -g log` + `/var/log/wifi.log` + Unified Logs）**：
  1. `23:18:28.183`：`PMRD` 降级至 DarkWake（`cap f -> 9`, `Display is turned off`），向 `Bluetooth` / `NVMeBlock` / `Wifi` / `IOHIDFamily` / `AppleTopCaseHIDEventDriver` / `GopDisplay` 下发 `kIOMessageSystemCapabilityChange`；
  2. `23:18:28.924 .. 23:18:30.155`（息屏后仅 0.7 s）：`X1EAdrenoProbe` 连续出现 **6 次 `wake HFI/OOB FAILED (GX_GDSCR=0xf8222800)`**，随后 Unified Log 停止落盘；
  3. `23:18:33`：`darkwakelinger`（5 s）结束，`powerd` 记录 `Entering Sleep state due to 'Software Sleep pid=1088':TCPKeepAlive=active Using AC (Charge:74%)`；`23:18:33.286` `airportd` 回复 `Acknowledging sleep event`；
  4. `23:18:34`：`PM Client Acks: Delays to Sleep notifications: [com.apple.bluetooth.sleep is slow(1523 ms)]`——用户态 PM 客户端全部完成确认；
  5. **`23:18:34` 之后完全静默**：从未出现 `Kernel Client Acks` 或 `Wake`，直至 `23:21:27` 强制重启后 `powerd process is started`。
- **当时的推断与排查方向（旧版未保留当次 iSC，停点未确认）**：
  - 相比第八轮（立刻硬复位），本次 `stage=1`（跳过 TLMM/副核/SPMI/GWDT）**不再触发立刻硬重启**，而是**怀疑卡在 `PM Client Acks` 之后的内核驱动下电/睡前通知阶段（`IOPMrootDomain` `setPowerState(0)` / `x1e-sleep` `clients-down` 或 `clients-up`）**，且息屏瞬间 `X1EAdrenoProbe` 已连续触发 `wake HFI/OOB FAILED (GX_GDSCR=0xf8222800)`；
  - 提示：本次强重启后先回了 macOS（iSC klog 可能已被 `23:21:27` 开机覆盖）；如在 Linux 排查需拿到 `[x1e-sleep]` 精确停点（`will-sleep` / `clients-down` / `clients-up`），下次复现黑屏卡死后强重启**务必直接进 Omarchy Linux** 执行 `sudo bash tools/fetch-xnu-log.sh` 再进 macOS。
- **状态确认**：当前 `debug.x1e_sleep_enable = 0`，已停止阶段 2/3 测试。

---

## 二十七、2026-12-18 第十六轮 NVRAM 跨重启持久化、Hexagon CDSP NPU 并发修复与 NativeMetal `91d38c1` 验收清单

### 1. 本轮产物与校验值
- **22:16 开机卡死修复附记（已重编并重新部署至 `/boot`）**：
  - **故障现场**：22:16 实机引导屏幕停在 `[x1e-bt] B0 TLMM gpio57 UART14_RTS`，但 iSC 日志环（`xnu-klog-hang-20261218.txt`）显示内核已运行至 `[x1e-nvme] X1ENVMeBlock ready` 后立即 panic（末尾 `NNNN`）。
  - **根因与修复**：`43c727e` 在 `tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp` 误用 `SYSCTL_PROC` 定义 `debug.x1e_nvram_status`（`XNU_KERNEL_PRIVATE` 下附加 `CTLFLAG_PERMANENT`），触发 `sysctl_register_oid()` 硬 Panic；已改为 `SYSCTL_OID_MANUAL`（`CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED`），并消除 `X1ENvramChrp.h` `BankControllerCore::read()` 的 8 KiB 内核栈缓冲（改为直读堆缓冲 `banks_[b]`，栈帧 96 B）。GCC/Clang ASan+UBSan 单测（含新增读失败恢复断言）与 S2Idle 单测全绿，含 `0b57dac` S2Idle 的内核与 KC 已重编并经 `verify_stage1.py` 校验通过。
- **EFI + KC + ADT**（已部署至 `/boot`，SHA-256 校验通过，未改 `BootOrder`）：
  - `DarwinBoot.efi`（`31f7a822...`）：合入 `patches/efi/darwinboot-zzz-nvram-load.patch`（启动期校验并载入 iSC 2×8 KiB A/B CHRP NVRAM 最高 generation 银行）；
  - `kc-x1e.macho`（`85.66 MiB`, SHA-256 `41345d090bb9a368fdbb8bad4f4963152f25d46051aed8c349f6857ff515012f`, 0 vtable problems）：含 `0b57dac` 分阶段 S2Idle 内核、修复后的 `X1ENVRAMController : public IONVRAMController`（`SYSCTL_OID_MANUAL` + 0 栈缓冲）与 `X1ECdspNpu` 6 项并发/RPC/缓存修复；
  - `kc-x1e.macho.adt`（`20,376 B`, SHA-256 `444d93fa0a2580a6bb633774671e441c10d9a00023b28ddb6db34201fd126561`, `verify_stage1.py` 全绿）：`nvram-bank-count=2`；
  - `kc-x1e.macho.gpuaddon`（SHA-256 `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`）。
- **macOS 盘 CDSP NPU 用户态二进制（已直接安装）**：
  - `/usr/local/lib/libcdsprpc.dylib`：SHA-256 `4c109047793299b1dcf1461bc7171f90770d4944806d28cc3902de1f5ca06349`
  - `/usr/local/bin/x1e-npud`：SHA-256 `a4f29766560eaad3a305ea6c864452a020e8e38bac816be616820dd429568137`
  - `/usr/local/bin/x1e_npu_bench`：SHA-256 `59419871cd594e05402ec8cd3f85377b88d276186fb4475981cc500165198619`
  - `/usr/local/lib/dsp/libx1e_npu_skel.so`：SHA-256 `8500cae334138fce19caaec003ec82765cc2b5bed5911642cc360e0b368a7965`
- **UniXNU/NativeMetal `91d38c1`（PR #69–#78）`arm64e` Bundle（已安全旁路暂存，未覆盖现役 `v59`）**：
  - 暂存路径：`/Library/GPUBundles/.NativeAdrenoMetalV2-91d38c1.bundle`
  - 二进制 SHA-256：`4a5bcb21b6b9a877ad1081377acd9aa5d80cf1a513049ea9d3505898660032a9`

### 2. 回 macOS 分项验收命令

#### ① NVRAM 跨重启持久化验收
```bash
# 1) 查看 X1ENVRAMController 已注册且在线
sysctl debug.x1e_nvram_status
ioreg -r -c X1ENVRAMController -d 1 | head -n 20

# 2) 写入测试键并强制刷盘（不等待 15 分钟节流），核对 syncs 递增与 lastGen > 0
sudo nvram x1e-persist-test="ok-20261218"
sudo nvram IONVRAM-FORCESYNCNOW-PROPERTY=1
sysctl debug.x1e_nvram_status

# 3) 重启一次进 macOS（观察 DarwinBoot 打印 DARWINBOOT: NVRAM loaded bank=... gen=...）
#    重启后验证变量与电池健康均自动保留：
nvram x1e-persist-test
sysctl debug.x1e_nvram_status
# 测完清理测试键：
sudo nvram -d x1e-persist-test && sudo nvram IONVRAM-FORCESYNCNOW-PROPERTY=1
```

#### ② Hexagon CDSP NPU（`x1e_npu_bench`）验收
```bash
# 1) 确认新版 libcdsprpc.dylib 已就位（应为 4c109047...）
shasum -a 256 /usr/local/lib/libcdsprpc.dylib /usr/local/bin/x1e_npu_bench /usr/local/lib/dsp/libx1e_npu_skel.so

# 2) 拉起 CDSP 并运行基准测试（含长会话 / 零拷贝输出校验）
sudo sysctl -w debug.x1e_cdsp_pas=2
sysctl debug.x1e_cdsp_status
/usr/local/bin/x1e_npu_bench
# 如需查看内核 MEM_MAP / listener 详细日志：
sysctl -b debug.x1e_cdsp_log 2>/dev/null | tail -n 40 || dmesg | grep -E "x1e-cdsp|MEM_MAP" | tail -n 30
```

#### ③ NativeMetal `91d38c1`（PR #69–#78）安全切换与一键回退
```bash
# （可选）先用现役 v59 跑一次基线（Geekbench 7 / 拖窗 FPS），再切换到 91d38c1：
sudo bash -euo pipefail -c '
  SRC="/Library/GPUBundles/.NativeAdrenoMetalV2-91d38c1.bundle"
  DST="/Library/GPUBundles/NativeAdrenoMetalV2.bundle"
  BAK="/Library/GPUBundles/.NativeAdrenoMetalV2.bundle.v59.bak"
  TMP="/Library/GPUBundles/.NativeAdrenoMetalV2.bundle.staging"
  rm -rf "$TMP" && cp -R "$SRC" "$TMP"
  chown -R root:wheel "$TMP" && chmod -R go-w "$TMP"
  codesign --force --sign - --pagesize 4096 --identifier org.x1e.NativeAdrenoMetalV2 "$TMP"
  codesign --verify --strict "$TMP"
  [ -d "$BAK" ] || cp -R "$DST" "$BAK"
  rm -rf "$DST" && mv "$TMP" "$DST"
  echo "Switched to NativeMetal 91d38c1 (v59 backup at $BAK). Reboot or killall WindowServer to activate."
'

# 激活后验收要点：
# 1) 确认设备名显示 Qualcomm Adreno X1-85 (NativeMetal V2)
# 2) 打开「照片」App（验证 XR10 + '&RhA'/'&l1r' + Live Photo >255 字符函数名）
# 3) 检查 WindowServer 日志确认 ca-free-wakeup on (11.11 ms, hz=90) 与 finishExternalUpdate Hook 生效
# 4) 对比 Geekbench 7 Metal / OpenCL 与 90 Hz 拖窗 CPU 占用

# 一键秒回退 v59（如需回退）：
# sudo bash -euo pipefail -c 'rm -rf /Library/GPUBundles/NativeAdrenoMetalV2.bundle && cp -R /Library/GPUBundles/.NativeAdrenoMetalV2.bundle.v59.bak /Library/GPUBundles/NativeAdrenoMetalV2.bundle && killall -HUP WindowServer'
```

---

<a id="s2idle-92add15f0435"></a>

## 二十八、2026-12-19 S2Idle 阶段 1 复测（KC `92add15f0435`，黑屏未通过）

**本版停测。** 开盖接电请求一次软件睡眠后，屏幕熄灭，未自行恢复。用户强制重启并直接进入 Omarchy Linux，已保存 iSC 日志。本轮没有进入后续阶段，未测合盖、定时唤醒和功耗。不要重跑本版或旧版睡眠脚本。

### 1. 实机结果（北京时间）

本轮使用提交 `e2bf850` 对应的诊断内核。桌面脚本 `S2Idle-92add15f0435.command` 通过运行内核检查，ESP 上的 KC 与本地构建 SHA-256 一致。

| 检查项 | 实测 |
|---|---|
| 基线 | 00:26:08 启动，00:30:27 脚本核对内核标识通过。开盖、交流供电、电量 100%。`enable=0 stage=3 flags=0 max_s=0 count=0 aborts=0`。 |
| 睡前 | 00:38:11 已设 `stage=1 flags=0 max_s=0`。脚本最后记录“已开启阶段 1，准备请求一次睡眠。”内核随后记录了 `Software Sleep`。 |
| GPU 与磁盘 | 睡前 `slumber=0 gx=1 entries=1 wakes=1 fail=0`。记录到 `gpu-skip-collapse` 和 `WillSleep flush rc=0`。无返回时计数，无法比较睡前睡后变化。 |
| 通知往返 | **失败**。缺少 `clients-down`、`clients-only`、`gpu-post`、`gpu-post-done`。没有脚本返回快照，无法确认 `count=1 last_reason=clients(7)`。 |
| 恢复 | 屏幕未自动点亮，黑屏时长未记录。强制重启前无法确认开关复原及输入、网络、蓝牙、音频、文件读写和电池状态。 |
| 现场 | 桌面记录 `S2Idle-stage1-20261219-003027-x37xLF`。iSC 环已回绕，`seq=246 pos=1137103 cap=491456`，保留 3,114 行。原始日志仅在本机保存。 |

### 2. 日志与内核核对

**实测**（行号对应本次解码的 `xnu.log`）

- 第 2992–2994 行显示 OLED 亮度降至 0。第 3045–3061 行依次记录 `will-sleep`、`will-sleep-priority`、NVMe 刷盘成功、`gpu-pre` 和 `gpu-skip-collapse`。本段未见上轮的 `CP[ME_INIT] TIMEOUT` 或 `panic(cpu`。
- 第 3070 行出现 `PMRD: tasks suspend`。第 3083、3085 行从 `ON_STATE->SLEEP_STATE` 完成直接转入 `SLEEP_STATE->ON_STATE, 0->9`，并显示 `msg 0, tag 440008`。能力位 `0x9` 仅含 CPU 和网络。第 3106 行仍为 `sys=1 api=0 fDisplayOn=0`。
- 第 3113 行为 `PM notification timeout (pid 113, powerd)`，末行为 `step=clients-up`。黑屏后内核仍在执行。`tellChangeUp()` 即使未通知到内核优先级客户端也能写出此标记，单独出现不能证明恢复成功。

**离线核对**　最终 KC 与带符号内核的七个相关函数逐字节一致。`iokit/Kernel/IOServicePM.cpp` 中 `PMinit()` 通过比较两个对象的成员函数指针判断是否重写了 `powerChangeDone()`。这版 arm64e 的两次转换使用同一个虚函数跳板，`_ptmf2ptf()` 仅重新签名，未读取对象的虚表。两次结果相等，跳过设置 `fPCDFunctionOverride`。实际虚表中基类与根电源域的实现不同。`all_done()` 在常规切换时检查该标志和 `fParentsKnowState`，前者未置位就跳过回调。

**推断**　跳过 `IOPMrootDomain::powerChangeDone()` 可以同时解释缺失的 `clients-down` 和 `clients-only`、用户任务未按预期恢复以及没有请求完整图形唤醒。`tag 440008` 的低 16 位为 8（一般电源调整），常规唤醒原因为 2。GPU 已暂停提交，未见负责解除暂停的 `Driver PostWake`。现有证据不足以把根因归于 `powerd`，也无法判定最后一次刷盘后内核是否完全停转。

**待验证**　优先检查 X1E 构建的 `IOService::PMinit()`，针对 `IS_ROOT_DOMAIN` 显式设置 `fPCDFunctionOverride`，保留其他设备和调用保护。补充根电源域回调与用户任务恢复检查点并核对最终 KC。本轮未修改内核。新版本先单测阶段 1，确认 `clients-down → clients-only → gpu-post → gpu-post-done → clients-up`、`count=1 aborts=0 last_stage=1 last_flags=0 last_reason=clients(7) missing=0`、GPU 的 `entries` 和 `fail` 不增加、`slumber=0 gx=1`、退出后 `enable=0`，并人工确认亮屏和外设恢复。

### 3. 黑屏或启动失败时保留现场

脚本的 45 秒轮询无法处理内核卡死。若约 90 秒仍无响应，记下时间和外设反应。只有确认卡死、无法正常重启时才长按电源关机，未保存的数据可能丢失。**下一次开机在 UniXNU 菜单直接选 Omarchy Linux，先别进 macOS，避免覆盖 iSC 日志。** 在 Linux 项目根目录先执行以下命令。

```bash
log="build/s2idle-stage1-$(date +%Y%m%d-%H%M%S).log"
sudo bash tools/fetch-xnu-log.sh "$log" && sudo grep -aE 'x1e-sleep|x1e-gpu|x1e-nvme|panic\(cpu' "$log" | tail -100
```

保留完整日志，记录最后出现的检查点。重点查 `gpu-pre`、`gpu-skip-collapse`、`clients-down`、`clients-only`、`gpu-post`、`gpu-post-done` 和 `clients-up`。若见 `gpu-already-asleep` 或 `gpu-wake-failed`，单独记录 GPU 状态。若本版无法启动，抓取日志后可在 Linux 项目根目录用 `sudo bash build/s2idle-92add15f0435/backup-20261219-001148/rollback.sh` 校验并恢复上版启动载荷。

---

<a id="s2idle-cb2d9c8d6af8"></a>

## 二十九、2026-12-19 S2Idle 阶段 1 修复构建（KC `cb2d9c8d6af8`，待实机单测）

### 1. 根因修复与改动摘要（`patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch`）
1. **修复根电源域 `powerChangeDone()` 漏调（`iokit/Kernel/IOServicePM.cpp`）**：
   - 在启用 `HAS_APPLE_PAC` 且缺少 Apple Clang `__builtin_load_member_function_pointer` 的 arm64e 构建下，`OSMetaClassBase::_ptmf2ptf(self, func)` 忽略 `self` 直接返回重新签名的虚函数跳板，导致 `IOService::PMinit()` 的 `OSMemberFunctionCast` 比较恒等、跳过设置 `fPCDFunctionOverride`。
   - 新增 `#if defined(__arm64__) && defined(BCM2837) && !__has_builtin(__builtin_load_member_function_pointer) && __has_feature(ptrauth_member_function_pointer_type_discrimination)` 保护分支，仅对 `IS_ROOT_DOMAIN` 显式置 `fPCDFunctionOverride = true`；完全保留其他设备原行为及 `all_done()` 中的 `fParentsKnowState` / `assertPMDriverCall` 保护。
2. **补充根电源域回调与用户任务恢复检查点（`iokit/Kernel/IOPMrootDomain.cpp`）**：
   - `IOPMrootDomain::powerChangeDone()`：`SLEEP_STATE` 唤醒请求前新增 `pmrd-wake-req`，`ON_STATE` 回调完成新增 `pmrd-on-done`；
   - `IOPMrootDomain::updateConsoleUsers()`：`updateTasksSuspend(kTasksSuspendUnsuspended, ...)` 实际解冻用户任务后新增 `tasks-resumed`（全部仅在 `x1e_sleep_enabled()` 为真时记录）。

### 2. 离线构建与校验结果
- **补丁与单测**：`0038-x1e-s2idle-system-sleep.patch` 对干净 `k27` 基线（`2681bf7`）`patch --fuzz=0` 零报错合入、与构建树逐字节一致；`tools/stage1-kernel/test_x1e_s2idle.sh` 在 Clang 与 GCC（plain + ASan/UBSan）四组全绿。
- **产物校验值**：
  - `kernel-x1e.macho`：`845cd058efd4e02071fec889799cd99a7f9d3238e8c95ba1d2bb8a53853f988c`
  - `kc-x1e.macho`：**`cb2d9c8d6af80c78db8388401017ad836c94f6aa098ecf3803105748df14965b`**（`108` fileset entries，8 项原生 kext 虚表检查 `0 problem slots`；内嵌 `com.apple.kernel` UUID **`03ECA561-36EC-3885-AC82-02319ED96B02`**）
  - `kc-x1e.macho.adt`：`7065c496174ee760748ad4cbab7b43049c24384793254d4d40358de1d3f9fca2`（`verify_stage1.py` 全部通过）
  - `kc-x1e.macho.gpuaddon`：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`
  - `kc-x1e.macho.trustcache`：`5fd12444fdaef8b61a58c8bea2424f8f686ce0c421bff6253bdc7aa5e990a1a5`（原样保留）
  - `config/unixnu.toml`：单个 `macOS 27` 启动项，`args` 长度 **`340 / 1023` 字节**，无睡眠 boot-arg 覆盖（默认 `enable=0, stage=3, flags=0, max=0`）。
- **反汇编实锤**：`__ZN9IOService6PMinitEv` 末尾已编译出 `bl __ZN9IOService15getPMRootDomainEv` → `cmp x0, x19` → `orr w9, w9, #0x400`；`__ZN9IOService6PMinitEv`、`__ZN14IOPMrootDomain15powerChangeDoneEm`、`__ZN14IOPMrootDomain18updateConsoleUsersEv`、`__ZN14IOPMrootDomain14tellChangeDownEm`、`__ZN14IOPMrootDomain12tellChangeUpEm`、`__ZN9IOService8all_doneEv` 六个函数在 `kc-x1e.macho` 与带符号 `kernel-x1e-kc.macho` 中逐字节一致；10 个睡眠检查点字符串完整嵌入最终 KC。

### 3. 回 macOS 单测阶段 1 步骤
- 已将新 KC + `.adt` + `.gpuaddon` 部署至 `/boot/EFI/UniXNU/`（已自动备份旧 ESP，未改 `BootOrder`），并在 macOS 桌面放置绑定新内核 UUID 的一次性验证脚本 **`~/Desktop/S2Idle-cb2d9c8d6af8.command`**。
- 重启进 `macOS 27`，确认**接通电源、保持开盖**，在终端运行（不要运行旧版 `S2Idle-92add15f0435.command`）：
  ```bash
  ~/Desktop/S2Idle-cb2d9c8d6af8.command
  ```
- **通过标准**：
  1. 屏幕熄灭后数秒内自动亮屏回到桌面，脚本自然退出并自动恢复 `debug.x1e_sleep_enable=0`；
  2. 桌面记录 `S2Idle-stage1-*` 中满足 `count=1 aborts=0 last_stage=1 last_flags=0 last_reason=clients(7) missing=0`，GPU 的 `entries` 与 `fail` 不增加且返回时 `slumber=0 gx=1`；
  3. 日志出现完整检查点链：`will-sleep → will-sleep-priority → gpu-pre → gpu-skip-collapse → clients-down → clients-only → pmrd-wake-req → tasks-resumed → gpu-post → gpu-post-done → clients-up → pmrd-on-done`；
  4. 人工确认屏幕亮度、键鼠、Wi-Fi、蓝牙、音频、文件读写和电池读数均正常。**到此停止，勿直接跳测阶段 2/3。**
- **若仍黑屏卡死（>90 秒无恢复）**：长按电源键强制关机，**下一次开机务必直接选 Omarchy Linux（先别进 macOS，避免覆盖 iSC 日志环）**，执行 `sudo bash ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh` 保留完整现场。

---

<a id="s2idle-cb2d9c8d6af8-result"></a>

## 三十、2026-12-19 S2Idle 阶段 1 实机通过（KC `cb2d9c8d6af8`）与醒后 Wi-Fi 断联根因

**阶段 1 睡眠往返通过，按计划停止（未测阶段 2/3）；发现并定位醒后 Wi-Fi 断联与 20 秒卡死问题，待回 Linux 修复后再推进。**

### 1. 实机结果（北京时间）

本轮于 `01:30:52` 启动 KC `cb2d9c8d6af8`（运行内核 `kern.uuid = 03ECA561-36EC-3885-AC82-02319ED96B02`），开盖接交流电（100%），运行桌面一次性脚本 `~/Desktop/S2Idle-cb2d9c8d6af8.command`。

| 检查项 | 实测 |
|---|---|
| 基线 | `01:36:41` 核对通过。`enable=0 stage=3 flags=0 max_s=0 count=0 aborts=0 missing=0`，`lid_open=1`，`AC Power 100%`。 |
| 睡眠往返 | **通过**。`01:36:54` 开启阶段 1 并触发 `pmset sleepnow`，`01:37:01` 自动亮屏回到桌面，`01:37:03` 脚本正常退出并恢复 `debug.x1e_sleep_enable=0`（`stage=3 flags=0 max=0`）。 |
| 核心计数 | `count=1 aborts=0 last_stage=1 last_flags=0 last_reason=clients(7) last_ms=0 missing=0`。 |
| GPU 与 NVMe | 睡前/返回/测试后均为 `slumber=0 gx=1 entries=1 wakes=1 fail=0`（零下电、零失败、无 `ME_INIT TIMEOUT`）；`[x1e-nvme] WillSleep flush rc=0`。 |
| PMRD 路径 | `log show` 确认 `ON_STATE->SLEEP_STATE (9->0)` → `SLEEP_STATE->ON_STATE (0->f, tag 410002)`（`fPCDFunctionOverride` 修复生效，相比上版 `0->9, tag 440008` 已触发完整图形唤醒），`kIOMessageSystemWillPowerOn` / `kIOMessageSystemHasPoweredOn` 正常派发至全部驱动与用户态客户端。 |
| 检查点链 | 脚本 `dmesg` 捕获 `[x1e-nvme] WillSleep flush rc=0`、`Driver PreSleep coordinator entering`、`#1 clients-only reason=clients ... missing=0`、`Driver PostWake coordinator resuming`；`kprintf` 侧完整 12 个检查点需回 Linux 经 `fetch-xnu-log.sh` 读取 iSC 环核对（本轮 macOS 持续运行 20 余分钟后 iSC 环已被 AWDL 周期日志回绕，`seq=712 wrapped=1`）。 |
| 外设复核 | 屏幕亮回、键鼠正常、蓝牙 `State: On`（`BCM_4355`）、音频 `Yoga Slim 7x Audio`（48 kHz）、电池 `AC 100%`、磁盘读写正常；**Wi-Fi 醒后断联并短暂卡死 20 秒**（手动开关 Wi-Fi 后恢复并稳定在线 15 分钟以上）。 |
| 现场日志 | 本机桌面保留 `S2Idle-stage1-20261219-013641-kjs8e0` 与 `S2Idle-stage1-20261219-013641-kernel.log`。 |

### 2. 醒后 Wi-Fi 断联与 20 秒阻塞根因分析

1. **实锤根因 1：唤醒后冗余 `power set 1` 未判重，主动拆除现有连接**
   - 唤醒瞬间（`a80211_log 371.205s` / `kernel.log 01:37:01.092`），`airportd` 下发 `APPLE80211_IOC_POWER = 1`（`a80211: power set 1`），尽管睡前 `gPower` 已为 `1` 且 STA 已连接 5 GHz AP。
   - `tools/stage1-kc/native-wifi/X1EApple80211.cpp`（`case kPower`，第 1114–1147 行）未对 `on && gPower` 做幂等短路，无条件再次调用 `nw_wifi_power(1)`。
   - `Ath12kWifi` 的 `nw_wifi_power(1)`（`nw_mainline.c`）无条件执行 `clear_connection(NW_STA_IDLE); epoch++;`（导致发包拒绝 `tx refused/down=456`），并置 `radio.pending = true` 向 `x1e-wpa_supplicant` 发送 `NW_CONTROL_POWER_REQUEST`。
   - `x1e-wpa_supplicant` 收到 `NW_CONTROL_POWER_REQUEST` 后固定执行 `DISCONNECT` + `REMOVE_NETWORK all`（`01:37:01.136 CTRL-EVENT-DISCONNECTED reason=3 locally_generated=1`），主动拆断原有连接。
2. **实锤根因 2：`ath12k_regd_update_chan_list_work()` 在单执行器下同步等待 `ATH12K_SCAN_TIMEOUT_HZ`（20 秒）导致工作线程死锁**
   - `X1EWifi` 自身的休眠协调计数正常（`debug.x1e_wifi_stats`: `sleep: req=0 parked=0 entries=1 wakes=1 timeouts=0`），但对照 `S2Idle-stage1-20261219-013641-kernel.log` 中 `0:109` 线程时间轴（`01:37:01.092` `radio on applied` → `01:37:01.094` `DEAUTHENTICATE` → `01:37:01.296` `monvdev awdl-only rc 0` → `01:37:01.316` `ctl <- request SCAN (0x2)` → **完整静默 20.033 秒** → `01:37:21.329` `monvdev 0` + `scan done: 25 networks`）：
   - STA 断联触发 `ath12k_mac_op_unassign_vif_chanctx()`（`ath12k/mac.c:12196`），执行 `reinit_completion(&ar->completed_11d_scan); ar->state_11d = ATH12K_11D_PREPARING;`（此时固件并未启动 11d 扫描，需等待后续 `hw_scan` 才启动）。
   - 上游 `ath12k_regd_update_chan_list_work()`（`ath12k/reg.c:822–845`）对 `ar->state_11d != ATH12K_11D_IDLE`（包含 `PREPARING`）及 `ar->scan.state == STARTING/RUNNING` 调用阻塞式 `wait_for_completion_timeout(..., ATH12K_SCAN_TIMEOUT_HZ)`（`20 * HZ` = 20.0 秒，超时仅打 `ath12k_dbg` 静默日志）。
   - 在 `Ath12kWifi` 单执行器模型（`lx_rt.c`）下，`ab->workqueue` 在唯一无线工作线程 `0:109` 的 `lx_pump()` 中执行；一旦进入 20 秒阻塞等待，`nw_wifi_control_poll()` 与 `nw_mainline_run()` 均被饿死，用户态 `NW_CONTROL_SCAN` 无法入栈启动 11d 扫描形成死锁，`x1e-wpa_supplicant` 连续两次 8 秒控制 RPC 超时退出（`01:37:09.317` `op=0x2`、`01:37:17.334` `op=0x1`，`errno=60`），直至满 20.0 秒超时后 `01:37:21.329` 才解卡。

---

<a id="s2idle-58cf901e337c"></a>

## 三十一、2026-12-19 S2Idle 阶段 1 醒后 Wi-Fi 修复构建（KC `58cf901e337c`，待实机复测）

### 1. 改动摘要
1. **修复 `X1EApple80211.cpp` `case kPower` 幂等性（`tools/stage1-kc/native-wifi/X1EApple80211.cpp`）**：
   - 当 `on && gPower` 时通过 `nw_wifi_status_get(&rawSt)` 检查原始驱动状态：若 `rawSt.state != NW_STA_OFF && rawSt.state != 0xffffffffu`（无线电已处于开启态），直接短路返回而不调用 `nw_wifi_power(1)`，避免 `clear_connection()` 与 `NW_CONTROL_POWER_REQUEST` 强拆已连接的 STA 链路；同时记录 `a80211: power set 1 (already on, state %u; keeping link)`、清除 `gLinkSuppressed`、同步 `x1e_wifi_awdl_radio_power(1)`、唤醒 worker 并上报 `kEvPowerChanged`。
   - 保留开机 `rawSt.state == NW_STA_OFF` 首次拉起及用户手动关开 Wi-Fi（`on == false` 或 `gPower == false`）的完整路径。
2. **修复 `ath12k_regd_update_chan_list_work()` 单执行器 20 秒阻塞死锁（`tools/stage5-wifi/build-ath12k-objs.py`）**：
   - 新增 `patch_reg_nonblocking_chan_list()`（W16）修补 `out/ath12k-src/reg.c`（并将脚本板级补丁摘要纳入 `8021x-enterprise.sha256` 使 `--incremental-awdl` 自动感知重编）：
     - 忽略未启动固件扫描的 `ATH12K_11D_PREPARING` 状态，仅在 `ar->state_11d == ATH12K_11D_RUNNING` 或 `ar->scan.state` 为 `ATH12K_SCAN_STARTING`/`ATH12K_SCAN_RUNNING` 时将待发列表插回队列头部并通过 `mod_delayed_work(..., msecs_to_jiffies(100))` 非阻塞延后重排（保留 20 秒总上限，超时后同上游复位 `ATH12K_11D_IDLE` 并继续下发 `WMI_SCAN_CHAN_LIST_CMDID`）；
     - 在 `ath12k_reg_free()` 中同步调用 `cancel_delayed_work_sync(&x1e_reg_chan_defer.dwork)`，防止驱动卸载或 `destroy_workqueue()` 残留武装定时器。

### 2. 离线构建与校验结果
- **宿主测试与校验**：
  - `python3 tools/stage5-wifi/test-awdl-host.py`：`PASS: check-wifi-awdl-host (1657 checks, sleep-ack=0 ms)`、`PASS: X1EWifiAwdl.cpp & X1EEthernet.cpp static invariants check`；
  - `python3 tools/stage1-kernel/verify_stage1.py`：`ALL STAGE 1 OFFLINE CHECKS PASSED`；
  - `Ath12kWifi` 128/128 编译零错误（`18 symbols left for board / XNU`），`X1EWifi` / `X1EApple80211` / `X1EWifiAwdl` 零错误。
- **反汇编与符号实锤**：
  - `ath12k_reg.o` 中 `_ath12k_regd_update_chan_list_work` 仅调用 `_lx_now_ms`、`___ath12k_dbg`、`_ath12k_wmi_send_scan_chan_list_cmd`、`_lx_free`、`_lx_mod_delayed_on`，**零调用 `_lx_pump` / `_lx_idle`**（彻底消除同步阻塞）；`_ath12k_reg_free` 在加锁释放前调用 `_lx_cancel_delayed_sync`。
  - `kc-x1e.macho` 已嵌入新日志串 `a80211: power set 1 (already on, state %u; keeping link)`。
- **产物校验值**：
  - `kc-x1e.macho`：**`58cf901e337c128542da037be38ec460dd62d4a4172beba6ba0e3aa753206d36`**（`108` fileset entries，8 项原生 kext 虚表检查 `0 problem slots`；`com.apple.kernel` UUID `03ECA561-36EC-3885-AC82-02319ED96B02`，`com.x1e.driver.Wifi` UUID **`85463FBA-FCF3-576A-991B-ECB5F3ADA30E`**）
  - `kc-x1e.macho.adt`：`6d804e1eaefea49b37dc88d11c05bc9936c2c23fff29dfe6855e4e23185505de`
  - `kc-x1e.macho.gpuaddon`：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`
  - `kc-x1e.macho.trustcache`：`5fd12444fdaef8b61a58c8bea2424f8f686ce0c421bff6253bdc7aa5e990a1a5`（原样保留）
  - `config/unixnu.toml`：单个 `macOS 27` 启动项，`args` 长度 **`340 / 1023` 字节**，无睡眠 boot-arg 覆盖。

### 3. 回 macOS 复测阶段 1 步骤
- 已通过 `deploy-esp.sh --esp /boot` 将新 KC + `.adt` + `.gpuaddon` 部署至 `/boot/EFI/UniXNU/`（自动备份旧 ESP，未改 `BootOrder`），并在 macOS 桌面放置新版一次性验证脚本 **`~/Desktop/S2Idle-58cf901e337c.command`**（追加睡前/醒后 `en0` IP、`debug.x1e_wifi_stats`、`debug.x1e_wifi_a80211_log` 与网关连通性自动记录）。
- 重启进 `macOS 27`，确认**接通电源、保持开盖、Wi-Fi 已连上网**，在终端运行：
  ```bash
  ~/Desktop/S2Idle-58cf901e337c.command
  ```
- **通过标准**：
  1. 阶段 1 计数与 GPU 基线同上轮通过（`count=1 aborts=0 last_stage=1 last_flags=0 last_reason=clients(7) missing=0`，GPU `entries`/`fail` 不变且 `slumber=0 gx=1`）；
  2. **醒后 Wi-Fi 全程不断联、不卡死**：`en0` 保持同一 IP 且醒后立即可 ping 通网关，无需手动开关 Wi-Fi；`debug.x1e_wifi_a80211_log` 出现 `a80211: power set 1 (already on, state 6; keeping link)`，`debug.x1e_wifi_stats` 中 `sleep: req=0 parked=0 entries=1 wakes=1 timeouts=0`，无 `x1e-wpa_supplicant` RPC 超时或 20 秒卡顿；
  3. 人工确认屏幕亮度、键鼠、Wi-Fi、蓝牙、音频、文件读写和电池读数均正常。**到此停止，确认通过后再推进阶段 2/3。**

---

<a id="s2idle-58cf901e337c-result"></a>

## 三十二、2026-12-19 S2Idle 阶段 1 复测通过（KC `58cf901e337c`，醒后 Wi-Fi 修复生效）

**阶段 1 复测全部通过，按计划停止（未测阶段 2/3）。** 醒后冗余 `power set 1` 已命中幂等短路，未再拆断连接或触发 20 秒阻塞，全部外设经人工确认正常。

### 1. 实机结果（北京时间）

本轮于 `09:42:24` 启动 KC `58cf901e337c`（运行内核 `kern.uuid = 03ECA561-36EC-3885-AC82-02319ED96B02`，`com.x1e.driver.Wifi` UUID `85463FBA-FCF3-576A-991B-ECB5F3ADA30E`），开盖接交流电（100%），运行桌面脚本 `~/Desktop/S2Idle-58cf901e337c.command`。

| 检查项 | 实测 |
|---|---|
| 基线 | `09:49:09` 核对通过。`enable=0 stage=3 flags=0 max_s=0 count=0 aborts=0 missing=0`，`lid_open=1`，`AC Power 100%`。 |
| 睡眠往返 | **通过**。`09:49:25` 睡前快照，`pmset` 记录 `09:49:32` 进入 `Software Sleep pid=1492`、`09:49:34` 唤醒（`due to x1e.clients/HID Activity`，`WakeTime: 0.006 sec`），`09:49:37` 脚本恢复 `enable=0 stage=3 flags=0 max=0` 并正常退出；`kern.boottime` 不变。 |
| 核心计数 | `count=1 aborts=0 last_stage=1 last_flags=0 last_reason=clients(7) last_ms=0 missing=0`。 |
| GPU 与 NVMe | 睡前 / 返回 / 测试后均为 `mode=1 slumber=0 gx=1 entries=1 wakes=1 warm=1 cold=0 fail=0`（零下电、零失败）；`[x1e-nvme] WillSleep flush rc=0`。 |
| 检查点链 | `dmesg` 捕获 `[x1e-nvme] WillSleep flush rc=0` → `[x1e-sleep] Driver PreSleep coordinator entering` → `#1 clients-only reason=clients ms=0 polls=0 irq=1023 missing=0` → `Driver PostWake coordinator resuming`。`log show` 未返回 `PMRD:` / `x1e-wpa` 行（本轮未单独核对 iSC 环）。 |
| Wi-Fi 幂等与恢复 | **通过**。`a80211_log` 与 `dmesg` 命中 `432.727570: [x1e-wifi] a80211: power set 1 (already on, state 6; keeping link)` 与 `event 1 (0 bytes) -> 0`；`432.822s` AWDL 同步恢复（`started=1 attached=1 power=1 sleep=0 sync=1 drv_en=1 is_master=1`）；`434.603s` 状态正常（`stage=4 sta=6 scans=4 freq=5765 fails=0 dropped=0`），全程无 20 秒卡顿。 |
| Wi-Fi 驱动统计 | `sysctl -b debug.x1e_wifi_stats`（注：该节点为 `CTLTYPE_OPAQUE`，脚本中 `sysctl -n` 输出为空，后续脚本应改为 `sysctl -b ... \| tr -d '\0'`）：醒后 `sleep: req=0 parked=0 entries=1 wakes=1 timeouts=0`，`station: stage=4 state=6 freq=5765 sig=-64 scans=4`（未触发多余扫描），`tx: refused=4`（与睡前一致，0 新增拒绝）。 |
| IP 与连通性 | `en0` IP 睡前/醒后保持同一私有地址（免重连直通）。`09:49:37` 醒后立即执行的 2 包 ping 默认网关第 1 包超时、第 2 包 `3.639 ms`（与 `432.8–433.8s` AWDL 重新拉起重合）；`09:50:06` 复测 3/3 正常（0% 丢包，3.27–4.41 ms）。 |
| 外设复核 | 蓝牙 `State: On`（`BCM_4355`，`pmset` 提示 `com.apple.bluetooth.sleep is slow(1529 ms)`），音频 `Yoga Slim 7x Audio` 48 kHz，电池 `AC 100%`，磁盘读写正常；用户人工确认内屏亮度、键鼠、声音、网络与外设**一切正常**。 |
| 现场日志 | 本机桌面保留 `S2Idle-stage1-wifi-20261219-094909-yX7h8m`。 |

### 2. 后续建议
- 阶段 1 已稳定闭环；下一步可按 [S2Idle-待验证-Codex-9158032dd903.md](S2Idle-待验证-Codex-9158032dd903.md) 计划推进阶段 2（`stage=2, max=0`，TLMM GPIO 读取）及阶段 3（`stage=3, max=3` / `max=10`，副核暂停恢复与定时唤醒），全程保持 `flags=0`（跳过 SPMI 和看门狗）。
- 后续诊断脚本读取 `debug.x1e_wifi_stats` 时需将 `sysctl -n` 改为 `sysctl -b ... | tr -d '\0'`。
---

<a id="s2idle-58cf901e337c-stage2-result"></a>

## 三十三、2026-12-19 S2Idle 阶段 2 实测卡死（KC `58cf901e337c`，转入长线修复并暂停跟进）

**本项停测，列为长线修复项。** 同次启动在阶段 1 通过后继续单测阶段 2（TLMM GPIO 读取），未进入 `x1e_s2idle_enter(2)` 即卡死在 `WillSleep` 驱动协调器并触发 `IOPMrootDomain` 看门狗 panic。当前决定暂不继续专门投入 S2Idle 实测与排障，后续需要时再按下方长线修复项推进。

### 1. 实机结果（北京时间）

**停测范围**：阶段 2 未通过；未进入 TLMM GPIO 读取，未测阶段 3/4、合盖、定时唤醒与功耗。桌面记录 `S2Idle-stage2-20261219-100156-i7OrO1`，iSC 日志环已回绕（`seq=420 cap=491456 wrapped=1`，保留 2,606 行；原始日志仅存本机 `build/`）。

| 检查项 | 实测 |
|---|---|
| 睡前基线 | `10:02:08` 核对通过：`count=1 aborts=0 missing=0 stage=2 flags=0 max_s=0`，GPU `slumber=0 gx=1 entries=1 wakes=1 fail=0 total_sleep_ms=28947 cur_mhz=925`，Wi-Fi 连通且网关 `ping OK`。 |
| 睡眠过程 | `10:02:12.7`（`1188.7s`）`ON_STATE->SLEEP_STATE, 9->0`、`step=will-sleep`、`wifi-awdl: synchronous sleep quiesce complete`；`10:02:17.8`（`1193.8s`）5 s `darkwakelinger` 结束；`10:02:45.7`（`1221.7s`）出现 **`PM response took 28011 ms (113, powerd)`**（阶段 1 仅约 1.5 s）。 |
| 最后检查点 | `10:02:45.76`（iSC 第 2542–2544 行）依次打印 `step=will-sleep-priority`、`[x1e-nvme] WillSleep flush rc=0`、`[x1e-sleep] Driver PreSleep coordinator entering`；此后从未出现 `[x1e-gpu] PrepareForSystemSleep`、`clients-down`、`tlmm` 或 `tlmm-only`。 |
| 脚本超时快照 | `10:03:02` 45 s 轮询超时退出并恢复 `enable=0`：`count` 仍为 `1`、`last_stage=1`、`last_reason=clients(7)`；GPU 变为 `slumber=0 gx=1 entries=4 wakes=4 warm=4 fail=0 last_sleep_ms=1 total_sleep_ms=28966 cur_mhz=744`（期间多了 3 次 slumber/wake，`+19 ms`）；Wi-Fi `state=6 freq=5765` 且 IRQ/收发计数仍递增，但网关 `ping` 2 发 0 收（100% 丢包）。 |
| 最终结果 | 其他 CPU 上的用户态进程（`thermalmonitord`、`xpcproxy`、`seputil`、`sysctl`、`scutil`）持续运行，随后触发看门狗 panic（iSC 第 2606 行）：`panic(cpu 11 caller 0xfffffff00a6fbe94): Sleep/Wake hang detected @IOPMrootDomain.cpp:13536`。 |

### 2. 推断与长线修复清单（待后续排期，本轮不改代码）

- **实测结论**：阶段 2 **未走到** `x1e_s2idle_enter(2)` / TLMM GPIO 读取，而是卡死在 `tools/stage1-kc/native-display/X1EGopDisplay.cpp` `x1eSystemSleepWakeHandler(kIOMessageSystemWillSleep)`（约第 4780–4795 行），在打印 `Driver PreSleep coordinator entering` 后未返回至 `acknowledgeSleepWakeNotification()`，最终被 `IOPMrootDomain` 看门狗判死 panic。
- **推断嫌疑点**（当前在 `holdGx == false` 时无子检查点，尚不能单凭日志 100% 区分两者）：
  1. **首要嫌疑：`x1eGpuPrepareForSystemSleep()`（`tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp:3033`）**：`tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h:48` 的 `holdGxForClientTest(enabled, stage)` 写死为 `enabled && stage == 1u`，因此阶段 2 是首次在 `WillSleep` 走 `x1eGpuFlushPendingTlb()` → `IOLockLock(gCp.lock)` → `enterSlumberLocked(true)`；测试窗口内 GPU `entries` 从 `1` 增至 `4` 也证实 `holdGx` 为 `false`。由于超时快照 `slumber=0`，若卡在此处，停点应在置 `gCp.slumbering = true`（第 1577 行）之前。
  2. **次要嫌疑：`SnapI2CHIDBus::preSleepAll()`（`tools/stage1-kc/native-input/SnapI2CHID/bus.cpp:377`）**：虽在阶段 1 通过过，但无子检查点前不能完全排除 `fGate->runAction(gatedPreSleep)` 或 `gGeniBusLock` 偶发阻塞；若卡在此处，GPU `systemSleeping` 尚未置位，同样可解释 `entries: 1 -> 4`。
- **长线修复待办**（暂不排期实测）：
  1. 在 `x1eSystemSleepWakeHandler` 中为 `hidPreSleepFn` / `gpuPreSleepFn` / `x1eCpuFreqSetAllClustersKhz` 前后补齐 `x1e_sleep_checkpoint()`，并在 `x1eGpuPrepareForSystemSleep()` 内细化 `gCp.lock` / `enterSlumberLocked` / `x1eGmuPowerDownToSlumber` 检查点；
  2. 扩展 `holdGxForClientTest()` 覆盖 `stage <= 2`，将 **TLMM GPIO 读取验收** 与 **GPU Sleep Slumber 坍缩验收** 解耦；
  3. 排查 `PM response took 28011 ms (113, powerd)` 与阶段 2 超时时 `ping` 100% 丢包的原因；
  4. 待上述定位与解耦完成后，再单独安排阶段 2 → 3 → 4 回归验收。

---

<a id="upstream-ff6354d-lowrisk"></a>

## 三十四、2026-12-19 上游 `upstream/main`（`ff6354d`）低风险精选合入（已恢复灵动岛隐藏工具并生成 `build/dynamic-island/` 产物）

**本轮仅合入无冲突、低风险的独立工具与协议修复（未重编/未部署 KC，当前启动载荷不变）；已纠正此前误删，恢复 26C60 灵动岛空闲隐藏工具并修复非 root `cp -RP` 复制，已在 `build/dynamic-island/` 生成并校验完整产物（待离线替换系统卷与 Linux 重建 trustcache 后生效）。** 其余高风险、需重编内核或与本地改动重叠的项已明确暂缓。

### 1. 本轮已合入并离线验证
- **AppleSMC `type-0/1` 协议拆分与宿主单测**（来自 `1fd0881`）：更新 `tools/stage1-kc/native-display/X1EAppleSmc.h`，新增 `X1EAppleSmcProto.h` 与 `test_apple_smc.cpp`，并同步 `X1EGopDisplay.cpp` 一行注册日志（`type-1 only` → `type-0/1`），消除 `thermalmonitord` `type=0` 被拒刷屏（下次重编 KC 时生效）。
  - Linux 侧验证：`clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined` 编译运行通过（`PASS: AppleSMC type-0/1, 80/168B struct, cmd 8->0xb8 enum, and CHLS/BSEC/BSCL/BSEI verified`）。
  - macOS 本机复验（`26C60`，导入 `f261072` 后再次实测通过）：`clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined` 编译运行通过（同上 PASS 输出）。注：本机 X1E 内核下 ASan 报 `ReserveShadowMemoryRange failed (errno: 12)`，macOS 端宿主单测需仅开 UBSan。
- **26C60 灵动岛空闲隐藏工具与单测**（来自 `ff6354d`，**已从 `cbbc2d7^` 恢复并修复复制命令**）：
  - **误删纠正**：本机 `hw.model=Mac17,11`、`macOS 27.3 (26C60)`，`MenuBarAgent.app`（`16,057,024` 字节）仍为原版未打补丁状态，用户诉求为**关闭/隐藏空闲黑色灵动岛胶囊**，而非删除仓库工具；Linux 侧 `cbbc2d7` 误删后已从 `cbbc2d7^` 恢复 `tools/macos/dynamic_island.py` 与 `tools/macos/test_dynamic_island.py`。
  - **非 root 复制修复**：实测 macOS 27.3 上 `/usr/bin/ditto` 即使加 `--nopersistRootless --norsrc --noextattr --noqtn --noacl` 仍因 `MenuBarAgent.app/Contents` 的 `SF_RESTRICTED` 标志报 `Operation not permitted`；改为 `/bin/cp -RP` 后逐文件 `diff -rq` 完全一致且不携带 `restricted` 标志。同步更新 `test_dynamic_island.py` 模拟匹配。
  - **macOS `26C60` 复测与产物生成（通过）**：
    - `python3 -m unittest discover -s tools/macos -p 'test_dynamic_island.py' -v`：**6/6 OK（0.342s）**。
    - `python3 tools/macos/dynamic_island.py --system /`：成功生成 `build/dynamic-island/MenuBarAgent.app` 与 `build/dynamic-island/MenuBarAgent.module`（未改动只读 `/`、ESP 或启动项）。
    - `codesign --verify --strict --all-architectures build/dynamic-island/MenuBarAgent.app` 通过；entitlements 与原版完全一致；`arm64e` 五处指令按预期修改（`16,057,024` → `16,006,208` 字节，ad-hoc 重签）。
    - `MenuBarAgent.module`（72 字节，`ver=2`, `count=2`, types `[2, 2]`）包含双架构 `Info.plist entries=26` SHA-256 CDHash：
      - `arm64e`: `37ed48e10105c2842cda0cdcce9259e41348626f`
      - `arm64e.x1`: `6b7bd6deec55557d176243db975a086b73f2e114`
    - 产物 SHA-256：
      - `MenuBarAgent`: `7570555c861d137ed41455c29987d9145d0fd1c8cb0730d5b86c92a889cd4e0a`
      - `CodeResources`: `7bc6b26cdbcbade44f571a7e78e2b9398d39c57b8a0829e7d5432a99cfc2785c`
      - `MenuBarAgent.module`: `18e2c5fa4fa364420c68ead38edc251d3af79d02a82d97e5fd403da0abdf98ff`
  - **生效条件**：本机当前 `/` 为只读 APFS 且 SIP `enabled`，**无法在运行中的 macOS 内在线关闭**。需在 Linux 侧（或离线挂载系统卷的另一台 Mac）完成：
    1. 将本次生成的 `build/dynamic-island/MenuBarAgent.module` 拷到 Linux，执行 `tools/build-trustcache.py --ipsw UniversalMac_27.3_26C60_Restore.ipsw --extra build/dynamic-island/MenuBarAgent.module --out <efi>/kc-x1e.macho.trustcache` 并部署（备份原 trustcache 以便回退）；
    2. 离线挂载 macOS **System** 卷（读写），备份原文件后替换 `System/Library/CoreServices/MenuBarAgent.app/Contents/MacOS/MenuBarAgent`（`0755 root:wheel`）与 `Contents/_CodeSignature/CodeResources`（`0644 root:wheel`），切勿只替换可执行文件。
- **NativeMetal 独立探针与 UBWC 补丁脚本**（来自 `PR #20` / `82c86c3`、`1fd0881`）：新增 `tools/stage4-native-metal/patch-scanout-ubwc.py` 及 `probes/{metal-output.md,submission_wait.mm,surface_callback_order.mm,sysmem_layer_chain.mm}`；`patch-scanout-ubwc.py` 通过 `py_compile`。

### 2. 同步与验证中发现的问题及 macOS 端实测结果
- **同步根因（已通过 `git bundle` 完成对齐）**：Linux 侧未配置 GitHub 凭据无法 `git push origin dev`，因此进入 macOS 时 `origin/dev` 仍停在 `5657d89`。macOS 端通过 `git bundle verify ../linux-dev-f261072.bundle` 并 `fetch` 到 `refs/remotes/linux-bundle/dev`（`f261072`），确认原本地临时提交 `7ee11ce` 除已取消的 `dynamic_island*` 与旧版 `VERIFY-DEV.md` 段落外与 `f261072` 完全一致后，将 `dev` 对齐至 `f261072`（领先 `origin/dev` 18 个提交，覆盖 `217223b` 至 `f261072`）。
- **`upstream` HTTPS 超时**：macOS 端访问 `https://github.com/sqlsec/Snapdragon-Hackintosh.git` 挂起超时；改走 SSH `git@github.com:sqlsec/Snapdragon-Hackintosh.git` 可正常拉取 `upstream/main`（`ff6354d`）。
- **macOS `27.3 (26C60)` 实测结果（全部于 `2026-12-19` 在 `f261072` 上执行，未修改 ESP/固件/只读 `/`）**：
  1. **灵动岛空闲隐藏工具（已恢复、修复并生成产物）**：见第 1 节，`unittest` 6/6 通过，已在 `build/dynamic-island/` 备妥 `MenuBarAgent.app` 与 `MenuBarAgent.module`（实机生效需离线替换系统卷 + Linux 重建 trustcache）。
  2. **AppleSMC `type-0/1` 宿主单测（通过）**：`clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined tools/stage1-kc/native-display/test_apple_smc.cpp -o /tmp/test_apple_smc && /tmp/test_apple_smc` → `PASS: AppleSMC type-0/1, 80/168B struct, cmd 8->0xb8 enum, and CHLS/BSEC/BSCL/BSEI verified`（注：`X1EAppleSmc.h` / `X1EGopDisplay.cpp` 的实机日志变化仍待**下次重编并部署 KC 后**复核）。
  3. **Bundle 内新增/改动脚本语法检查（通过）**：
     - `python3 -m py_compile`：`tools/stage4-native-metal/patch-scanout-ubwc.py`、`tools/stage1-kernel/build_x1e_adt.py`、`tools/stage5-wifi/build-ath12k-objs.py` 全部通过（未直接运行 `patch-scanout-ubwc.py`）。
     - `bash -n`：`tools/macos/test-s2idle-stage1.sh`、`tools/stage4-native-metal/build-bundle-91d38c1-linux.sh`、`tools/stage5-wifi/build-supplicant-macos.sh`、`tools/cdsp-npu/build.sh`、`tools/fetch-xnu-log.sh` 全部通过。
  4. **Bundle 内其余宿主单测（UBSan，实测通过）**：
     - `tools/stage1-kc/native-cdsp/test_cdsp_host.cpp`（链接 `X1ECdspCore.c` 与 `X1EFastRpcCore.c`，`-I native-cdsp -I native-display`）：`ALL CDSP HOST TESTS PASSED!`（`test_iova_and_pt` / `test_pack_invoke` / `test_apps_mem_reverse_rpc`）。
     - `tools/stage1-kc/native-gpu/test_gpu_slumber.cpp`：`test_gpu_slumber: ALL PASSED`。
     - `tools/stage1-kc/native-nvme/test_nvram_chrp.cpp`：`PASS: test_nvram_chrp (all CHRP validation, A/B selection, atomic sync, error recovery checks)`。
     - `tools/stage1-kernel/test_x1e_s2idle.c`（从 `0038-x1e-s2idle-system-sleep.patch` 提取 `x1e_s2idle.{c,h}`，UBSan）：**发现 macOS 移植性小问题** — `test_x1e_s2idle.c:32` 裸定义 `#define __unused __attribute__((unused))`，与 macOS SDK `<sys/cdefs.h>:172` 冲突，触发 `-Werror,-Wmacro-redefined`；且 `test_x1e_s2idle.sh` 硬编码 Linux 专用 `-fsanitize=address,undefined` 与 `timeout 30`。加 `-Wno-macro-redefined` 并仅开 UBSan 后，`#1`–`#28` 全部通过（`test_x1e_s2idle (UBSan, -Wno-macro-redefined): PASS`）。
  5. **NativeMetal 三个独立探针基线实测（当前未打补丁驱动，3 轮独立进程，未加 `--require-submit` / `--require-visible`）**：
     - `sysmem_layer_chain`（`layers`）：**3/3 基线复现已知 bug（`rc=1`）**，驱动日志均打印 `rp=32x32(mrt=1,lay=0)`：
       - 第 1 轮（`pid=1208`）：`target=0 bad_voxels=32768/32768 bad_planes=32/32`，`target=1 bad_voxels=32768/32768 bad_planes=32/32`
       - 第 2 轮（`pid=1211`）：`target=0 bad_voxels=32768/32768 bad_planes=32/32`，`target=1 bad_voxels=32768/32768 bad_planes=32/32`
       - 第 3 轮（`pid=1215`）：`target=0 bad_voxels=32768/32768 bad_planes=32/32`，`target=1 bad_voxels=32768/32768 bad_planes=32/32`
     - `surface_callback_order`（`surface_order`）：**3/3 `rc=0`，100% 出现 `early`，无 `stale` / 乱序**：
       - 第 1 轮（`pid=1209`）：`scheduled=90 early=90 completed=90 stale=0 order_errors=0`
       - 第 2 轮（`pid=1212`）：`scheduled=90 early=90 completed=90 stale=0 order_errors=0`
       - 第 3 轮（`pid=1216`）：`scheduled=90 early=90 completed=90 stale=0 order_errors=0`
     - `submission_wait`：**3/3 `rc=0`，每轮 8/8 触发 50ms gate 超时，无顺序/写入错误**：
       - 第 1 轮（`pid=1210`）：`rounds=8 gate_timeouts=8 errors=0 submit_ms=440.618`
       - 第 2 轮（`pid=1213`）：`rounds=8 gate_timeouts=8 errors=0 submit_ms=439.613`
       - 第 3 轮（`pid=1217`）：`rounds=8 gate_timeouts=8 errors=0 submit_ms=438.796`
     - 注：以上为当前未打补丁 NativeMetal 驱动的**基线对照数据**；后续合入/部署候选补丁版 NativeMetal 后，再分别运行 `layers`、`surface_order --require-visible`、`submission_wait --require-submit` 做回归对比。
- **环境限制与后续待办**：
  - 本地 `dev` 已推送至 `origin/dev`（后续默认自动 `git push origin dev`）；Linux 侧可直接 `git pull origin dev` 获取全部 20+ 提交与最新文档。
  - `tools/stage1-kernel/test_x1e_s2idle.c:32` 可后续补 `#ifndef __unused` 兼容 macOS SDK，避免 `-Werror,-Wmacro-redefined`。
  - `X1EAppleSmc.h` / `X1EGopDisplay.cpp` 日志变化、CDSP/NVRAM/Wi-Fi/USB/NativeMetal `91d38c1` 等改动均需在重编并部署对应 KC/bundle 后做实机验收。

### 3. 已确认 `HEAD` 已有或无需改动
- `PR #17`（`1c3b228` `SnapI2CHID` ABBA 死锁修复）：`HEAD` 已完整包含，且保留本地 `X1ETlmmHidIrq.h` 改动；
- `1fd0881` 中 `X1EAdrenoCp.cpp` 的 `TimeoutDead` 复位与 `fault_epoch` 逻辑、`X1EGopDisplay.cpp` 的 `&BGA` 与 `set_digital_out_mode` 校验、`build-ath12k-objs.py` 的 `shutil.which("clang-23")` 自动探测：`HEAD` 均已包含或更通用。

### 4. 暂缓合入项（待后续按需单独评估）
- `NativeAdrenoABI.h` + `test_adreno_abi.cpp`：`NativeAdrenoParamsScanoutUbwc` 从 `128` 迁到 `1024`，需与 `NativeAdrenoMetalV2.bundle` 和 `kc-x1e.macho` 同步重编对齐；
- `patches/xnu-x1e/0043-x1e-dev-no-assertions.patch`：与本地 `0043-x1e-enable-nullfs.patch` 编号冲突，且关闭 `DEVELOPMENT` 内核断言，需重编内核并实机验证；
- `X1ECpuMetal.cpp`（`device_type="sgx"`、`IOMobileFramebufferShim`）与 `kc-keep-x1e.txt`（`FairPlayIOKit`）：待下次 KC 重建窗口统一验证；
- `tools/stage4-native-metal/photos/` 与 `prepare-frontend.py` / `build-bundle-on-mac.sh`：面向 `v59` 前端树，本地已切换/暂存 `NativeMetal 91d38c1`（PR #69–#78），需单独核对；
- `README.en.md` 删除与英文默认 `README.md` 重构：纯文档重组，暂不引入冲突；
- `upstream/codex/npu-reproduction-26c60`（`5ccaedf` / `f1ea160` / `d4fdad6`）：+1.1 万行 NPU/Metal 路由改动，且上游末次提交备注了重建 26C60 内核在 Yoga 上存在未解启动复位，待专项排查时再评估。

---

<a id="round17-full-delivery"></a>

## 三十五、2026-12-19 全量构建交付（AppleSMC `type-0/1` KC + NativeMetal `91d38c1`/PR #20 + 灵动岛 trustcache + `s2idle` macOS 单测兼容）与回 macOS 验收清单

**本轮已完成四条主线的全部 Linux 侧构建、校验与 `/boot` ESP 部署（`BootNext=0003`，未改 `BootOrder`）；因 `linux-apfs-rw` 同时读写挂载同一容器的 `vol=1` 与 `vol=0` 触发内核 Oops，APFS 写入尚未落盘（CoW 保证分区零损坏），需先重启一次 Omarchy Linux 后执行单卷串行部署脚本 `build/deploy-macos-after-reboot.sh` 再进 macOS 验收。**

### 1. 本轮代码改动与 Linux 离线验证
1. **同步 macOS 侧提交**：从 macOS 仓库 fast-forward 对齐至 `096f424`（并入 `28f2847`、`d0468a9`、`096f424` 与 `build/dynamic-island/` 产物，SHA-256 校验与第三十四章逐字节一致；Linux 侧 `test_dynamic_island.py` 6/6 PASS，0.094s）。
2. **`tools/stage1-kernel/test_x1e_s2idle.c` & `test_x1e_s2idle.sh` macOS 兼容修复**：
   - `test_x1e_s2idle.c:32` 为 `#define __unused __attribute__((unused))` 补 `#ifndef __unused` 守卫，消除 macOS SDK `<sys/cdefs.h>:172` 的 `-Werror,-Wmacro-redefined` 冲突；
   - `test_x1e_s2idle.sh` 在 `Darwin` 下自动切换仅开 `-fsanitize=undefined`（规避 X1E macOS 内核 ASan `errno: 12`），并对 `timeout` 做存在性检测。
   - Linux 侧实测：`bash tools/stage1-kernel/test_x1e_s2idle.sh`（`plain` + `ASan/UBSan`）#1–#28 全绿；`test_apple_smc.cpp`（`ASan/UBSan`）PASS。
3. **NativeMetal `91d38c1` 合入上游 PR #20（`3ac232e` / `f22a67c` / `7a26f74`）并交叉编译**：
   - 核对确认 `91d38c1` 已原生包含 `7a26f74`（`commitAndWaitUntilSubmitted` 仅等待 `_submitDone`、与 `waitUntilScheduled` 解耦，且 `_scheduledHandlers` 延迟分配）；
   - 在 `build/stage4-native-metal-next/src` 上合入 `3ac232e`（`cpp/pm4-a740/src/sysmem_3d.cpp` `fc_bunch` 补写 `GRAS_CL_ARRAY_SIZE`，配合既有 `pl.reserved <= 1u` 守卫）与 `f22a67c` + `7a26f74` 精简条件（`objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm` 相邻 IOSurface 写入与空通知回调串行顺序保证，并适配 `coalescedFollowers` 合并路径传递 `_writesDirectSurface` 与末位 `_submitSeq`），已回写至 `tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch`；
   - 执行 `SKIP_RUST=1 bash tools/stage4-native-metal/build-bundle-91d38c1-linux.sh` 编译通过：
     - Rust PAC 重写：`PASS: 578 blr, 72 br, 44 jt skipped, 0 x30 left (15 objects)`；
     - 4K ad-hoc 签名：`code_limit=16101696 slots=3932 cdhash=0a5613895bdf0045e1bd651534e1e09328229fd1`；
     - 二进制 SHA-256：`d0edac19f46f14d7ae48932b4c7a89526efb1175859674cb6b9b3e08cfec02a2`。
4. **灵动岛 4-module trustcache 合并与 `KC_ONLY=1` 重编**：
   - 备份原 `build/efi/kc-x1e.macho.trustcache`（`5fd12444...`）至 `build/efi-old-backups/kc-x1e.macho.trustcache.bak-20261219-pre-island`；
   - 保留原 Apple `mod[1..3]` 逐字节不变（18,577 + 144 + 87 项，含原版 `MenuBarAgent` CDHash），仅将 `mod[0]`（72 B）替换为 macOS 侧生成的 `build/dynamic-island/MenuBarAgent.module`（`arm64e` `37ed48e1...` + `arm64e.x1` `6b7bd6de...`），合成 4 modules / 18,810 entries / `451,556` B；
   - 执行 `KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 重链新 KC（已确认 `strings` 含 `X1EAppleSmc: published minimal AppleSMC stand-in (type-0/1)`，全部 8 组 vtable 检查 `0 problem slots`，`verify_stage1.py` `ALL STAGE 1 OFFLINE CHECKS PASSED`，`X1E_MACOS_BUILD=custom desktop_payload.py` 校验通过）：
     - `kc-x1e.macho`（`85.66 MiB`）：`a5eed0dfb94590de86095999481eb8e88ce06a1ec9a2b1ac83355dfcfc46c1ad`
     - `kc-x1e.macho.adt`（`20,376 B`）：`b373c4eacfa6efc9477b15e89d2f881c35c3f39426de388d2226c33193b9cc70`
     - `kc-x1e.macho.gpuaddon`（`9,990,144 B`）：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`
     - `kc-x1e.macho.trustcache`（`451,556 B`）：`d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`
   - **ESP 部署已完成**：`config/unixnu.toml` 单启动项 `macOS 27`（`args` `340/1023` B），`sudo bash tools/deploy-esp.sh --esp /boot` 已备份原 `/boot/EFI/UniXNU` 至 `build/esp-backup/UniXNU-20261219-122018` 并通过全部 SHA-256 校验，`BootNext=0003`（`BootOrder` `0003,0000,0001` 未改）。

### 2. APFS 双卷同时读写触发内核 Oops 排查记录（实测 + 源码定位）
- **实测现象**：在 `/mnt/macos`（`vol=1` Data 卷）仍保持 `readwrite` 挂载且有未提交延迟事务期间，同时以 `readwrite` 挂载同一容器 `/dev/nvme0n1p4` 的 `vol=0`（System 卷，实测确认为原版 `26C60` 系统卷，原 `MenuBarAgent` SHA-256 `b0e2bce2...` 与 `CodeResources` `54c07b4c...` 已安全备份至 `build/dynamic-island/orig-backup/`），首次执行 `install` 覆盖 `MenuBarAgent` 时触发内核 Oops（`PID 44546`, `NULL pointer dereference at 0x40`, `apfs_unlink -> apfs_create_dentry_rec -> apfs_query_join_transaction -> apfs_omap_lookup_block_with_xid -> apfs_node_locate_key`）。
- **源码根因（已证实）**：`build/linux-apfs-rw/transaction.c:440-458` 仅在容器级 `nx_trans->t_starts_count == 0` 时调用 `apfs_map_volume_super` / `apfs_read_omap` / `apfs_read_catalog`；当 `vol=1` 的延迟事务（阈值 `APFS_TRANS_BUFFERS_MAX = 65536` ≈ 256 MiB）尚未提交时，对 `vol=0` 发起写操作跳过上述三个映射步骤，导致 omap 节点指针为空并永久锁死容器级 `nxi->nx_big_sem`。
- **盘面一致性评估**：APFS 为严格 Copy-on-Write，崩溃事务未执行 `apfs_checkpoint_end`，`vol=0` 与 `vol=1` 盘面均停留在挂载前的干净检查点（零损坏）；但在本次 Linux 启动周期内无法再卸载或挂载 `/dev/nvme0n1p4`。
- **硬规则备忘**：使用 `linux-apfs-rw` 操作同一 APFS 容器时，**严禁同时读写挂载两个卷**，必须先 `sync && umount` 并 `blockdev --flushbufs` 后再挂载另一个卷。

### 3. 重启后 Linux 侧补完 APFS 部署（一次性执行，约 10 秒）
重启时在 UniXNU 菜单选择 **Omarchy Linux**（若直接进 macOS，当前 `kc-x1e.macho.trustcache` 同时兼容原版与补丁版 `MenuBarAgent`，亦可正常启动但 NativeMetal 仍为旧版 `v59`、灵动岛未隐藏），进入 Linux 后执行：
```bash
sudo bash ~/Snapdragon-Hackintosh/build/deploy-macos-after-reboot.sh
```
该脚本严格按**单卷串行挂载 → `sync && umount` → `blockdev --flushbufs`** 顺序完成：
1. 单独挂载 `vol=1`（Data）：备份 `v59` 至 `.NativeAdrenoMetalV2.bundle.v59.bak`，安装新版 `NativeAdrenoMetalV2.bundle`（`91d38c1 + PR #20`，SHA-256 `d0edac19...`），同步本轮修改文件、最新 `VERIFY-DEV.md`（属主 `501:20`）与 `linux-dev-<hash>.bundle` 至 macOS 目录，卸载刷盘；
2. 单独挂载 `vol=0`（System）：预检通过后替换 `MenuBarAgent`（`0755 root:wheel`, `7570555c...`）与 `CodeResources`（`0644 root:wheel`, `7bc6b26c...`），校验 SHA-256，卸载刷盘；
3. 只读回读 `vol=1` 校验两端 `VERIFY-DEV.md` 一致后卸载，并重新 `efibootmgr --bootnext 0003`。

### 4. 回 macOS 端全项验收清单（完成第 3 节并重启进 macOS 后执行）
1. **同步 macOS 仓库**：
   ```bash
   cd ~/Documents/"yoga on mac"/Snapdragon-Hackintosh
   git bundle verify ../linux-dev-latest.bundle && git pull --ff-only ../linux-dev-latest.bundle dev
   ```
2. **验收 ① — AppleSMC `type-0/1` 新 KC 实机日志**：
   ```bash
   log show --last 5m --style compact --predicate 'eventMessage CONTAINS "X1EAppleSmc" OR process == "thermalmonitord"' | tail -n 40
   # 预期：出现 "X1EAppleSmc: published minimal AppleSMC stand-in (type-0/1)"，不再出现 thermalmonitord type=0 被拒刷屏
   ```
3. **验收 ② — `test_x1e_s2idle.sh` macOS 直接运行复验（无需手动加 `-Wno-macro-redefined`）**：
   ```bash
   bash tools/stage1-kernel/test_x1e_s2idle.sh
   # 预期：plain 与 sanitizers (UBSan) 两轮 #1–#28 全部 PASS
   ```
4. **验收 ③ — NativeMetal `91d38c1 + PR #20` 三个探针回归对照**：
   ```bash
   shasum -a 256 /Library/GPUBundles/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2
   # 预期：d0edac19f46f14d7ae48932b4c7a89526efb1175859674cb6b9b3e08cfec02a2
   cd tools/stage4-native-metal/probes
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation sysmem_layer_chain.mm -o /tmp/layers
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation -framework IOSurface surface_callback_order.mm -o /tmp/surface_order
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation submission_wait.mm -o /tmp/submission_wait
   for i in 1 2 3; do /tmp/layers; /tmp/surface_order --require-visible; /tmp/submission_wait --require-submit; done
   NATIVE_METAL_SURFACE_CALLBACK=0 /tmp/surface_order
   # 预期：
   # - layers：3/3 rc=0，target=0/1 均为 bad_voxels=0/32768 bad_planes=0/32
   # - surface_order --require-visible：3/3 rc=0，early=0 stale=0 order_errors=0（关闭开关对照仍应出现 early）
   # - submission_wait --require-submit：3/3 rc=0，gate_timeouts=0 errors=0
   # 一键回退 v59（若遇异常）：
   # sudo bash -euo pipefail -c 'rm -rf /Library/GPUBundles/NativeAdrenoMetalV2.bundle && cp -R /Library/GPUBundles/.NativeAdrenoMetalV2.bundle.v59.bak /Library/GPUBundles/NativeAdrenoMetalV2.bundle && killall -HUP WindowServer'
   ```
5. **验收 ④ — 灵动岛按需隐藏（26C60）**：
   ```bash
   sw_vers -buildVersion && sysctl -n hw.model && pgrep -x MenuBarAgent
   codesign --verify --strict --all-architectures /System/Library/CoreServices/MenuBarAgent.app
   # 预期：26C60、Mac17,11、MenuBarAgent 正常运行、codesign 通过；空闲时顶部无常驻黑色胶囊，发起屏幕共享/隔空投送时活动卡片正常弹出，断开 15 秒后隐藏。
   # 若需回退：在 Linux 单独挂载 vol=0 恢复 build/dynamic-island/orig-backup/{MenuBarAgent,CodeResources}，并恢复 build/efi-old-backups/kc-x1e.macho.trustcache.bak-20261219-pre-island。
   ```

### 5. macOS 端全项实机验收结果（2026-12-19 13:10，已重启进新 KC 与部署后的系统）

#### 5.1 仓库同步（实测 PASS）
- 校验工作区中由 Linux 部署脚本同步过来的 4 个改动文件与 `../linux-dev-latest.bundle`（`96b8969`）逐字节一致后，执行 `git pull --ff-only ../linux-dev-latest.bundle dev`，本地 `dev` 从 `096f424` 干净快进至 `96b8969`。

#### 5.2 验收 ① — AppleSMC `type-0/1` 新 KC（实测 PASS）
- 本次启动时间：`kern.boottime = Sat Dec 19 12:58:36 2026`（`Darwin 25.5.0`）。
- **`thermalmonitord` 刷屏已消除（实测）**：
  - 注：在 `zsh` 中 `log` 为 shell 内建命令，需使用 `/usr/bin/log`；`X1EAppleSmc` 的 `IOLog` 启动行未进入 `/usr/bin/log show` 默认/info 流，故通过 `thermalmonitord` 行为、`ioreg` 与直接用户态 IOKit 探针三路交叉实测确认：
  - `/usr/bin/log show --start "2026-12-19 12:58:35" --style compact --predicate 'process == "thermalmonitord"'` 共 48 行，均集中在开机初始化阶段（`12:58:55`–`12:59:04.920`），末段出现 `Write failed for key '<private>' (0x0, 0x84)`（`0x0=kIOReturnSuccess`、`0x84=kSmcKeyNotFound`，表明已成功连上 `AppleSMC` 而非被 `type=0` 拒绝）；**`12:59:05` 之后为 0 行**，无任何 `type=0` 被拒刷屏。
  - 实测前 `ioreg -r -c AppleSMC -l -d 2` 中未出现 `X1EAppleSmcRefusedClients` 属性，仅见正常 `AppleSMCClient`（`systemstats`、`spindump`、`Siri AI`）。
- **直接 IOKit `type=0/1/2` 实测（使用仓库 `X1EAppleSmcProto.h` `SmcParam80` 80B 结构）**：
  - `IOServiceOpen(type=0)` -> `kr=0x0`：`selector=2`（80B）`BSCL` `GetKeyInfo` 返回 `kr=0x0 outSize=80 smc=0x00 dataSize=1 dataType=0x75693820 ('ui8 ')`，`ReadKey` 返回 `kr=0x0 smc=0x00 val=0x00`，`cmd=8 (GetKeyFromIndex)` 返回 `kr=0x0 smc=0xb8`；
  - `IOServiceOpen(type=1)` -> `kr=0x0`：上述三项返回结果完全一致；
  - `IOServiceOpen(type=2)` -> `kr=0xe00002c7`（`kIOReturnUnsupported`，符合预期）。

#### 5.3 验收 ② — `test_x1e_s2idle.sh` macOS 直接运行（实测 PASS）
- 直接运行 `bash tools/stage1-kernel/test_x1e_s2idle.sh`（无需手动加 `-Wno-macro-redefined` 或改 sanitizer 参数）：
  - `test_x1e_s2idle (plain): PASS`（#1–#28 全绿）；
  - `test_x1e_s2idle (sanitizers): PASS`（#1–#28 全绿，Darwin 自动仅启 `-fsanitize=undefined`）。

#### 5.4 验收 ③ — NativeMetal `91d38c1 + PR #20` 三探针回归与 `layers` GMEM 路由缺陷定位（实测 2 PASS / 1 发现根因）
- **产物校验（实测 PASS）**：
  - `/Library/GPUBundles/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2` SHA-256 为 `d0edac19f46f14d7ae48932b4c7a89526efb1175859674cb6b9b3e08cfec02a2`，与第 1 节 Linux 交叉编译产物一致；`/Library/GPUBundles/.NativeAdrenoMetalV2.bundle.v59.bak` 回退备份完整在位。
- **探针 1：`surface_callback_order`（实测 3/3 PASS）**：
  - `/tmp/surface_order --require-visible` 连续 3 轮均为 `rc=0`：`scheduled=90 early=0 completed=90 stale=0 order_errors=0`。
  - 对照 `NATIVE_METAL_SURFACE_CALLBACK=0 /tmp/surface_order`：`scheduled=90 early=90 completed=90 stale=0 order_errors=0`，证实 PR #20 `f22a67c` 相邻 IOSurface 写入与空通知回调串行顺序修复生效。
- **探针 2：`submission_wait`（实测 3/3 PASS）**：
  - `/tmp/submission_wait --require-submit` 连续 3 轮均为 `rc=0`：`rounds=8 gate_timeouts=0 errors=0`（`submit_ms=0.762 / 0.832 / 1.224`），证实 `7a26f74` 提交等待与调度回调解耦生效。
- **探针 3：`sysmem_layer_chain`（实测：默认路由 3/3 FAIL，`SYSMEM` 路径 3/3 PASS — 定位到 `91d38c1` GMEM 分层路由缺陷）**：
  - **默认运行（无环境变量）**：3/3 `rc=1`，均输出 `rp=32x32(mrt=1,lay=3)`，结果均为：
    - `target=0 bad_voxels=31744/32768 bad_planes=31/32`
    - `target=1 bad_voxels=31744/32768 bad_planes=31/32`
    - 逐层采样实测：`z=0` 全部正确（如 `target=0 z=0: 0x0110cc07 == exp`），但 `z=1..31` 全为 `0x00000000`（对比旧 `v59` 基线为 `32768/32768`、`32/32` 全坏）。
  - **A/B 排查实测**：
    - `NATIVE_METAL_FORCE_SYSMEM=1 /tmp/layers`：**3/3 PASS（`rc=0`）**，`target=0/1` 均为 `bad_voxels=0/32768 bad_planes=0/32`；
    - `NATIVE_METAL_PREFER_SYSMEM_1X=1 /tmp/layers`：**PASS（`rc=0`）**，`target=0/1` 均为 `bad_voxels=0/32768 bad_planes=0/32`；
    - 单独关闭 `NATIVE_METAL_DISABLE_SYSMEM_FAST_CHAIN=1`、`NATIVE_METAL_DISABLE_3D_TILED=1`、`NATIVE_METAL_DISABLE_3D_UBWC=1`、`NATIVE_METAL_DISABLE_A740_3D_SYSMEM_1X=1`、`NATIVE_METAL_DISABLE_SINGLE_TILE_GMEM_OPT=1`、`NATIVE_METAL_DISABLE_HW_VSC=1`，或去掉前置 2D pass / 将 3 个 pass 拆成独立 CB，默认均仍复现 `bad_planes=31/32`（仅 `z=0` 正确）。
    - **扩展尺寸/类型矩阵实测**（默认 vs `NATIVE_METAL_FORCE_SYSMEM=1`）：
      - `3D 32x32x32 Unknown->Store`：默认 `31/32` 坏（`z=0` 对，`z>=1` 为 0）→ `FORCE_SYSMEM=1` `0/32` PASS；
      - `3D 32x32x32 Store`：默认 `31/32` 坏 → `FORCE_SYSMEM=1` `0/32` PASS；
      - `2DArray 32x32x32 Store`：默认 `31/32` 坏 → `FORCE_SYSMEM=1` `0/32` PASS；
      - `3D 256x256x8 Store`：默认 `7/8` 坏 → `FORCE_SYSMEM=1` `0/8` PASS；
      - `3D 512x512x8 Store`：默认 `8/8` 坏（`z=0` 亦被覆盖为 `0x640d20c4`，`z>=1` 为 0）→ `FORCE_SYSMEM=1` `0/8` PASS。
  - **结论与待办（实测 + 推断）**：
    - **已实测证实**：PR #20 `3ac232e` 在 `sysmem_3d.cpp` `fc_bunch` 中补写 `GRAS_CL_ARRAY_SIZE` 的修复**在 SYSMEM 路径上完全生效**（3/3 与 5/5 矩阵全绿）；
    - **根因推断**：`NativeMetal 91d38c1` 在 `cpp/pm4-a740/src/emitter.cpp` 的 GMEM-vs-SYSMEM 路由中未将分层渲染 pass（`renderTargetArrayLength > 1` / `rp.reserved > 1u`，含 `MTLTextureType3D` 与 `MTLTextureType2DArray`）强制降级至 SYSMEM，导致默认落入 GMEM 路径并在 GMEM tile resolve 时丢失 `z >= 1` 切片（多 tile 场景如 `512x512x8` 甚至连 `z=0` 也会被覆盖）。
    - **下一步待办（Linux 侧）**：检查 `build/stage4-native-metal-next/src/cpp/pm4-a740/src/emitter.cpp` 中 GMEM 资格判定，为 `rp.reserved > 1u`（分层渲染 pass）增加强制走 SYSMEM 守卫，回写 `tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch` 后重编并在 macOS 上复测默认 `/tmp/layers`（不带任何环境变量）。

#### 5.5 验收 ④ — 灵动岛按需隐藏（26C60）（实测 PASS）
- `sw_vers`：`macOS 27.3` / `BuildVersion 26C60`；`sysctl -n hw.model`：`Mac17,11`；
- `pgrep -al MenuBarAgent`：`657 MenuBarAgent` 正常运行，系统日志活跃无崩溃；
- 文件 SHA-256 逐字节匹配 `build/dynamic-island` 补丁产物：
  - `/System/Library/CoreServices/MenuBarAgent.app/Contents/MacOS/MenuBarAgent`：`7570555c861d137ed41455c29987d9145d0fd1c8cb0730d5b86c92a889cd4e0a`
  - `/System/Library/CoreServices/MenuBarAgent.app/Contents/_CodeSignature/CodeResources`：`7bc6b26cdbcbade44f571a7e78e2b9398d39c57b8a0829e7d5432a99cfc2785c`
- `codesign --verify --strict --all-architectures --verbose=2 /System/Library/CoreServices/MenuBarAgent.app`：`valid on disk`、`satisfies its Designated Requirement`（PASS）。
- **人工目视实测（2026-12-19 15:13）**：用户确认顶部菜单栏中央空闲灵动岛黑色胶囊已彻底隐藏（消失），本项验收闭环毕业（按需活动卡片弹出/15 秒自动隐藏可后续日常使用时顺带观察）。

### 6. 回 Linux 侧修复清单（NativeMetal `91d38c1` 分层渲染 GMEM 路由缺陷）

> 本轮其余三项（AppleSMC `type-0/1` KC、`test_x1e_s2idle.sh` macOS 兼容、灵动岛 `MenuBarAgent` 部署与 trustcache）均已验收通过，**本次回 Linux 仅需修复并重编 `NativeAdrenoMetalV2.bundle`**，无需重编 KC、无需修改 ESP，也无需挂载 `vol=0` System 卷。

1. **同步 `dev` 分支**：
   ```bash
   cd ~/Snapdragon-Hackintosh
   git fetch origin && git merge --ff-only origin/dev
   ```
2. **定位并修复分层渲染 GMEM 路由**：
   - 检查 `build/stage4-native-metal-next/src/cpp/pm4-a740/src/emitter.cpp` 中 `emit_command_batch_opts` 的 GMEM-vs-SYSMEM 判定路径（以及 `gmem_a740.cpp` / `NativeAdrenoMetalV2.mm` 中 `rp.reserved`、`renderTargetArrayLength`、`NM_RP_FLAG_*` 传递位置）：
     - 核查为何 `renderTargetArrayLength > 1`（`rp.reserved > 1u`，含 `MTLTextureType3D` 与 `MTLTextureType2DArray`、小至 `32x32x32` 大至 `512x512x8`）在默认路由下进入 GMEM 而非 SYSMEM；
     - 在 GMEM 资格判定入口增加分层 pass（`rp.reserved > 1u`）强制走 SYSMEM 的守卫（确保不依赖 `NATIVE_METAL_FORCE_SYSMEM=1` 或 `NATIVE_METAL_PREFER_SYSMEM_1X=1`，同时不影响普通单层 GMEM 性能）；
     - 顺便确认 `sysmem_3d.cpp` 中 `pl.reserved > 1u` 与 `fc_bunch` 的 `GRAS_CL_ARRAY_SIZE` 在默认 SYSMEM 降级路径上能正确触发。
3. **回写补丁并交叉编译**：
   ```bash
   # 将 src 改动回写至补丁文件（先确认无多余未跟踪改动）
   (cd build/stage4-native-metal-next/src && git diff) > tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch
   SKIP_RUST=1 bash tools/stage4-native-metal/build-bundle-91d38c1-linux.sh
   sha256sum build/stage4-native-metal-next/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2
   ```
4. **单卷 APFS 部署至 macOS Data 卷（`vol=1`）并推送**：
   - **严格遵守第 2 节硬规则**：仅单独读写挂载 `/dev/nvme0n1p4` 的 `vol=1`（Data 卷），切勿同时挂载 `vol=0`；
   - 替换 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（保留 `.NativeAdrenoMetalV2.bundle.v59.bak` 不动），校验 SHA-256；
   - 同步更新 `VERIFY-DEV.md`、提交并推送至 `origin/dev`（或同时导出 `linux-dev-latest.bundle` 到 macOS 目录），最后 `sync && umount` + `blockdev --flushbufs /dev/nvme0n1p4`。
5. **回 macOS 复测验收标准（不带任何环境变量）**：
   ```bash
   cd ~/Documents/"yoga on mac"/Snapdragon-Hackintosh
   git pull --ff-only origin dev
   cd tools/stage4-native-metal/probes
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation sysmem_layer_chain.mm -o /tmp/layers
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation -framework IOSurface surface_callback_order.mm -o /tmp/surface_order
   xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation submission_wait.mm -o /tmp/submission_wait
   for i in 1 2 3; do /tmp/layers; /tmp/surface_order --require-visible; /tmp/submission_wait --require-submit; done
   # 预期：三组探针 3/3 全部 rc=0，layers 默认即 target=0/1 均 bad_voxels=0/32768 bad_planes=0/32
   ```

---

<a id="cdsp-npu-round16-verify"></a>

## 三十六、2026-12-19 Hexagon CDSP NPU 第十六轮复测与 `kill -9` `?E+` 死锁根因定位

### 1. 产物核对与主基准实测（2026-12-19 15:15，macOS 27.3 `26C60` / 新 KC `a5eed0df...`）
- **产物校验（实测 PASS）**：已确认第十六轮交叉编译产物就位：
  - `/usr/local/lib/libcdsprpc.dylib`：`4c109047793299b1dcf1461bc7171f90770d4944806d28cc3902de1f5ca06349`
  - `/usr/local/bin/x1e_npu_bench`：`59419871cd594e05402ec8cd3f85377b88d276186fb4475981cc500165198619`
  - `/usr/local/bin/x1e-npud`：`a4f29766560eaad3a305ea6c864452a020e8e38bac816be616820dd429568137`
  - `/usr/local/lib/dsp/libx1e_npu_skel.so`：`8500cae334138fce19caaec003ec82765cc2b5bed5911642cc360e0b368a7965`
  - `/usr/local/lib/dsp/fastrpc_shell_unsigned_3`：`0cc56488dabbad3f79a2933755bf32e8835274a5947d22a54db1585b6c03f653`
- **CDSP 拉起与全套主基准（实测 PASS）**：
  - `sysctl -w debug.x1e_cdsp_pas=2`（`CTLFLAG_ANYBODY` 免 `sudo`）：`0 -> 11`，**56 ms** 拉起（`class=OK`, `glinkUp=1`, `rootPdStage=5`）。
  - `/usr/local/bin/x1e_npu_bench` 主链路全部通过（`invOk=1651, invErr=0, invTo=0`）：
    - `x1e_npu_open(unsigned=1)`：`30.66 ms`（`cb=2, bank=68, sid=0xc02, clientId=100`）；`module_open(libx1e_npu_skel.so)` `rc=0`；`SYS_INFO` Hexagon v73 / 8 MB VTCM / `hmx_flags=0x3` / `1402 MHz`；
    - `ECHO 1000x`：`0.169 ms`；`GEMM_FP16 1024³`：`4.48 ms`（`479.24 GFLOPS`）；`HMX_GEMM_FP16_PREPACK 1024³`：`4.41 ms`（`0.487 TFLOPS`, `max_err=0.000002`）；`HMX_GEMM_UNALIGNED_BIAS_SILU`：`max_err=0.000229`；`HMX_CONV3X3_NHWC`：`1.46 ms`（`158.09 GFLOPS`）；`HVX_DWCONV3_NHWC`：`3.66 ms`（`3.94 GFLOPS`）；`EXEC_GRAPH_6LAYER_CNN`：`2.87 ms`（`max_err=0.000005`）；`EXEC_GRAPH_8LAYER_VTCM 512³`：`1.55 ms`（**`1.388 TFLOPS`**）；`STRESS_HMX_500x`：`224.60 ms`（`0.449 ms/iter`, `fail=0`）。
  - **`HMX_GEMM_W8A8` 仍复现既有误差/低速（实测）**：`64×32×32 max_err=0.799629`，`1024³ avg=113.92 ms`（`18.9 GOPS`, `sample_err=0.098000`）。代码核对确认上游 `upstream/main`（`5057ceb`）未修改 `npu_hmx_ops.h` 的 W8A8 路径。

### 2. `kill -9` 泄漏回归测试复现 `?E+` 并锁定根因（实测 + 源码实锤）
- **实测现象**：`x1e_npu_bench` 第 6 步 `fork()` 子进程（`PID 4100`）执行 `x1e_npu_open` + `alloc` + `perf_vote` 后由父进程（`PID 4098`）发 `SIGKILL`，子进程立即永久卡死在 **`?E+`** 不可中断内核退出态，父进程阻塞于 `waitpid`；`ioreg -r -c X1ECdspUserClient -l` 显示 `X1ECdspUserClient`（`IOUserClientCreator = "pid 4100, x1e_npu_bench"`）未销毁，`debug.x1e_cdsp_stats` 停在 `activeNpu=1 cbMask=0x3 tx=1653 rx=1651`（2 个滞留在途 RPC：Root PD listener + 子进程 User PD `next2` listener）。
- **源码实锤根因（`a1625f6` 引入的鸡生蛋死锁）**：
  1. `tools/cdsp-npu/libcdsprpc.c:491-493` 与 `tools/stage1-kc/native-cdsp/X1ECdspService.cpp:1907` 在 `a1625f6` 中将反向 RPC `adsp_listener next2` 改为 `timeoutMs = 0` 无限等待，依赖 `X1ECdspUserClient::cleanupClient()` 唤醒返回 `-ECONNRESET`；
  2. 但 `tools/stage1-kc/native-cdsp/X1ECdspService.cpp:415-421` 的 `muxSubmitInvoke()` 等待循环写死了 **`assert_wait_deadline(..., THREAD_UNINT, dl)` 且未检查 `thread_block()` 返回值**；
  3. 进程收到 `SIGKILL` 时，XNU `task_terminate` 必须先等全部用户线程（含阻塞在 `next2` 内的 `userpd_listener_main`）离开内核退出，**之后**才会销毁任务 Mach IPC 端口并调用 `X1ECdspUserClient::clientDied()` → `cleanupClient()`；
  4. `userpd_listener_main` 处于 `THREAD_UNINT` + `timeoutMs == 0` 死循环无法被 `SIGKILL` 中断 → `task_terminate` 永不完成 → `clientDied()` / `cleanupClient()` 永不被调用 → `slot.done` 永不置 1，形成绝对死锁。（注：核对 `upstream/main` `5057ceb` 的 `muxSubmitInvoke()` 同样为 `THREAD_UNINT`，仅因上游 `libcdsprpc.c` 保留有限超时未暴露永久卡死。）
- **环境备注**：本次开机周期内残留 1 个 `?E+` 进程（`PID 4100`，占 `cb=2 / activeNpu=1`），不影响日常使用，下次重启自动清空；当前若需再次复测主基准请加 `--no-leak-test` 参数跳过 `kill -9` 段。

### 3. Linux 侧修复待办（归入下次 KC 重编窗口）
1. **根治 `X1ECdspService.cpp` `SIGKILL` `?E+` 死锁**：
   - 为 `muxSubmitInvoke()` 增加可中断参数（对用户态 `handleInvoke` 特别是 `isLst` / `timeoutMs == 0` 启用）：改用 **`THREAD_ABORTSAFE`**，检查 `wait_result_t wr = thread_block(THREAD_CONTINUE_NULL);`，若 `wr == THREAD_INTERRUPTED` 立即归还 `slot.used` 并返回 `-EINTR`；
   - 在 `handleInvoke()` 收到 `isLst && rc == -EINTR` 时，将该 `cslot` 记入独立的 `fAbortedCtrlSlotMask`（不归还 `fCtrlSlotMask` 空闲池，防止随后 `cleanupClient()` 的 `INIT_RELEASE` 复用 DSP 仍在引用的 `slotIova`），并在 `cleanupClient()` 排空循环改判 `(fCtrlSlotMask & ~fAbortedCtrlSlotMask) == 0u`，实现 `kill -9` 毫秒级安全退出且零 DMA 重叠。
2. **可选同步项**：同时可评估排查 `npu_hmx_ops.h` / `npu_graph.h` 的 `HMX_GEMM_W8A8` 精度与性能问题，以及按需参考上游 `upstream/main`（`5057ceb`）的 `tools/cdsp-npu/{boot.sh,manage-boot.sh}` 与 `5ccaedf..5057ceb` 的 NPU/ANE 路线。
