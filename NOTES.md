# Fork 开发记录与改动追踪（`cockyleon/Snapdragon-Hackintosh`）

本文件记录本 fork 相对上游 [`sqlsec/Snapdragon-Hackintosh`](https://github.com/sqlsec/Snapdragon-Hackintosh) 的所有本地改动、验证状态、已知问题与后续待办，方便日后同步上游代码（`rebase` / `merge`）或按模块回退与拆分 PR。

- **上游基线**：`upstream/main` @ `a28483e`（2026-12-14）
- **分支约定**：
  - `main`：保持与 `upstream/main` 一致，不直接提交个人实验改动
  - `dev`：日常开发与实验提交分支（每个主题独立 commit，方便单点 `git revert` 或 `cherry-pick`）

---

## 一、已提交改动清单与验证状态

> 状态说明：✅ 已实机充分验证 · 🧪 仅宿主机单测/部分验证 · ⏳ 尚未实机验证 · ⚠️ 实验性开关（影响待确认）

| Commit | 模块 | 涉及文件 | 改动摘要 | 当前验证状态 | 备注 / 独立回退 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `78c1f54` | Wi-Fi 802.1X 企业网 | `patches/drivers/Ath12kWifi-8021x-enterprise.patch`<br>`tools/stage1-kc/native-wifi/X1EApple80211.cpp`<br>`tools/stage1-kc/native-wifi/X1EWifi.cpp`<br>`tools/stage1-kc/native-display/X1EEthernet.cpp`<br>`tools/stage5-wifi/build-ath12k-objs.py`<br>`tools/stage5-wifi/build-supplicant-macos.sh` | 新增 WPA/WPA2/WPA3-Enterprise 及 Suite-B 192-bit AKM 解析、EAPOL `0x888e` 收发分流、外部 PMK/MSK 下发与 M1 帧缓冲、`eapolclient` 沙盒白名单、`assoc_done` 回调及构建脚本自动打补丁 | ⏳ **未验证**<br>尚未在真实 802.1X 企业网环境下实测 | `git revert 78c1f54` |
| `60bc472` | 电池电量解析与自愈 | `tools/stage1-kc/native-display/X1EBattery.h`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp`<br>`tools/stage1-kc/native-display/test_battery.cpp` | 抽离 `applyBattInfo/applyBattStatus` 纯逻辑；支持有符号充放电电流、内阻补偿单节 OCV 估算与高压 Li-Po 曲线、电量计失步（`voltageFallback`）自动兜底；接入 PMIC `kOpNotif` 异步刷新；新增宿主机单测 | 🧪 **待确认精度**<br>`test_battery.cpp`（UBSan）ALL PASS；实机电量已能正常显示，但长期充放电准确度仍需观察 | `git revert 60bc472` |
| `0a249d9` | 空闲功耗 / GPU DCVS / 光标去误唤醒 | `tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`<br>`tools/stage1-kc/native-gpu/X1EGpuDcvsPolicy.h`<br>`tools/stage1-kc/native-gpu/test_gpu_dcvs.cpp`<br>`tools/stage1-kc/native-display/X1EGopDisplay.cpp` | `realComputeBurst` 收紧为 `computeDelta>=4 && busy>=25%` 或 `busy>=55%`（防止轻度桌面/Electron 动画把 GPU 钉在 1250 MHz）；仅当 `swapFloor` 实际抬频时清零 `downCount`；静止光标不再误触发 `x1eNoteUserInteraction()`；新增 DCVS 单测 | 🧪 **待确认影响**<br>`test_gpu_dcvs.cpp`（UBSan）ALL PASS；尚未重编 KC 部署到实机，对桌面流畅度与功耗的实际影响待测 | `git revert 0a249d9` |
| `5b0021f` | UEFI 启动参数（省电实验） | `config/unixnu.toml` | `k27-deny-exec` 新增 `/usr/libexec/PerfPowerServices`；默认启动项移除 `x1e-ddr-bw-floor=1` 并将 `x1e-gpu-slumber=0` 改为 `x1e-gpu-slumber=1` | ⚠️ **待确认影响**<br>属于激进省电开关，实测运行时开 `slumber=1` + 关提频会拉低拖窗 1% low 帧率；已单独拆 commit，如影响 GPU 流畅度可直接回退或改回仅保留 `PerfPowerServices` | `git revert 5b0021f` |

---

## 二、已知问题与后续待办（2026-12-14 本机实测记录）

### 1. GPU 性能释放偏低 & 90 Hz 动画卡顿（高优先级）

本机实测（macOS 27.3 `26C60`，2944×1840 @ 90 Hz，电池供电 56–59%，`NativeAdrenoMetalV2.bundle` 运行中，内核编译时间 `2026-12-14 03:06`）：

- **硬件理论 vs 锁 1250 MHz（OPP=11）实测**：
  - FP32 ALU：Metal **1.16 TFLOPS**（30%）/ OpenCL **1.89 TFLOPS**（49%）vs 硬件理论 **3.84 TFLOPS**
  - FP16 ALU：Metal **1.19 TFLOPS**（15.5%，未体现 2× 半精度吞吐）vs 硬件理论 **7.68 TFLOPS**
  - SGEMM 1024：Metal **85–97 GFLOPS** / OpenCL **80.5 GFLOPS**（仅约理论峰值的 2.5%）
  - 显存带宽 `BENCH_BW_VEC4`：当前电池态 **60–81 GB/s**（项目插电基线 **97.05 GB/s**，LPDDR5X-8448 理论 **135 GB/s**）
  - 12 层 3K 半透明合成：`PRIVATE_UBWC` **3.84 ms（260 FPS）** vs `SHARED_LINEAR` **7.81 ms（128 FPS，慢 2.03×）**；当前 `debug.x1e_dpu_ubwc=0`，WindowServer 扫描输出走线性路径
- **90 Hz 动画卡顿现象（`native_window_drag` + `X1EFrameTrace`）**：
  - 当前省电 sysctl 状态（`slumber=1, swap_opp=0, cboost=0, input_boost=0`）：65.5% 帧掉到 390–744 MHz，拖窗平均 **71.6–76.3 FPS**（丢帧 15%–18.5%），稳态 1% low **44.6 FPS**
  - 恢复默认参数并锁 1250 MHz 后：单帧 GPU 渲染 `gpu_wait_us` 中位数仅 **1.9 ms**，但仍周期性出现 **246–372 ms 整屏冻结**（`WindowServer` IPC 阻塞），同期后台 23 个 GPU 客户端下每分钟触发 2,600+ 次全量 `TLBIALL` 与 6,200+ 次 Ring 抢占
- **后续排查方向**：
  1. 在拖窗复现 250–372 ms 冻结时用 `sudo sample WindowServer 5 1` 或 `tools/perf-suite/ui_smoothness_6layer.py` 抓取 WindowServer 热点栈（确认卡在 `NativeAdrenoMetalV2` 内部锁/编译、`TLBIALL` 还是 Ring 抢占）；
  2. 对比插电 vs 电池下的 `memlat` DDR 频点与 GPU 带宽恢复情况，评估是否开启 Scanout UBWC；
  3. 排查 `NativeAdrenoMetalV2`（AIR → NIR → ir3 → PM4）对 FP16 双倍吞吐、ALU 占用率及 SGEMM 性能的限制。

### 2. XNU 内核缺少 `nullfs`（中优先级）

- **现状（已实测）**：本机 `lsvfs` 仅含 `devfs / routefs / bindfs / lifs / hfs / apfs`，无 `nullfs`；`/System/Library/Extensions/` 无 `nullfs.kext`。
- **根因**：`nullfs` 是 XNU 内核内置 VFS（`options NULLFS`、`bsd/miscfs/nullfs/`、`bsd/vfs/vfs_conf.c`、`bsd/vfs/kpi_vfs.c`），并非 kext。项目使用的 `config/MASTER.arm64.bcm2837` 源自 `MASTER.arm64.iPhoneOS`，漏掉了 `MASTER.arm64.MacOSX` 中的 `nullfs`。
- **影响**：macOS App Translocation（Gatekeeper 路径随机化）依赖 `mount("nullfs", ...)`，`vnode_getbackingvnode()` 也依赖 `#if NULLFS`。
- **修复计划（下次重建内核/KC 时一并落地）**：
  1. 在 `patches/xnu-x1e/` 新增补丁并加入 `series`，将 `nullfs`（可顺带评估 `fdesc / config_union_mounts / config_volfs / config_appledouble`）加入 `config/MASTER.arm64.bcm2837` 的 `FILESYS_BASE`；
  2. 在 `tools/stage1-kernel/build-xnu-x1e.sh` 补充 `nullfs.h` 增量重配检测（仿照 `mockfs.h`），并将 `bsd/${KCONF}/kpi_vfs.o` 加入清理列表；
  3. 完整运行 `tools/stage1-kc/build-kc-x1e.sh`（勿设 `KC_ONLY=1`）重算 `segaddrs.json`，用 `llvm-nm` 检查 `nullfs_vfsops` 并上机用 `lsvfs | grep nullfs` 验证。

---

## 三、后续与上游合代码常用命令

```bash
# 1. 拉取上游最新代码并更新本地 main
git fetch upstream
git checkout main
git merge --ff-only upstream/main
git push origin main

# 2. 将 dev 分支变基到最新上游（冲突按单个 commit 粒度解决，最干净）
git checkout dev
git rebase upstream/main
git push --force-with-lease origin dev

# 3. 如果某个实验改动（例如 unixnu.toml 省电参数）确认有副作用，单独回退：
git revert 5b0021f
```
