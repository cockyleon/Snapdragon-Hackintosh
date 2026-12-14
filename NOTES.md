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
