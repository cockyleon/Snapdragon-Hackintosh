# 已毕业：显示 / GPU / Metal / 26C60 灵动岛

> **覆盖模块**：`X1EGopDisplay`、`X1EAdreno*`、`NativeAdrenoMetalV2`、`X1EHud`、`MenuBarAgent`（26C60 灵动岛）  
> **未完收尾项**：`NativeMetal 91d38c1` 分层渲染 GMEM 路由见 `../todo/01-native-metal-91d38c1-gmem-layers.md`；扩展坞 2-lane HDMI 见 `../backlog/02-typec-dock-hdmi-2lane-combo.md`。

---

## 1. GPU DCVS、GMU Slumber、DPU/eDP D3 与抢占稳定性
- **关键提交**：`c2f02f6`、`f8bad14`、`6b61047`、`c8a446a`、`b785c48`、`8cc560d`、`f368745`、`14362b0`
- **已落地机制**：
  - `GpuPtArena<8192>` 堆分配 O(1) 物理地址哈希表与 `pagePhys`（释放 64 KiB KC `__DATA` 静态 BSS，配合 `kc_build_x1e.py` Best-Fit 空洞分配）；轻载 `BoMap` 降至 `58–77 us`；
  - 4 档平滑 DCVS 阶梯 + 拆分 `ddr_bw_floor`（活跃保带宽，空载/息屏放行 GMU Slumber）；
  - 修复 `x1eGmuPowerDownToSlumber()` 断电顺序与 `hasUserActivity` 冷启门控，严禁在 `GX_GDSCR=ON` 时直接复位 GMU CM3；
  - **深度睡眠与息屏稳定性三修加固（2026-12-20）**：① `hfiSendAndWaitAck()` 正确跳过 GMU 3-dword ACK 尾随 `0x0` 填充字并加索引/迭代保护，`hfiLock` 消除 DCVS 投票与 Slumber 进/醒并发竞态；② `ensureGxMmioReady()` 对冷上电空闲 GX（`RBBM=0, AO=0`）增加 `CP_SCRATCH_REG2` 可逆回读校验，消除 10 ms 假超时误拆 GX；③ `readAlwaysOnRawLocked()` 增 64 次上限并暴露无锁 `lock=%u` 诊断字段，根治单核持 `gCp.lock` 死循环致 `WindowServer` 卡死；④ `X1EGpuSlumberPolicy.h` 为息屏态增加 `500 ms` 防抖窗口（彻底消除锁屏动画 3 秒 28 次通断电抖动）；
  - 接入 PR #29 DPU `INTF@0x39000` 暂停/恢复与 `X1EEdpLink.h` eDP DPCD D3/D0 链路重训（`5400M x4`）；
  - 吸收上游 Issue #15：`TimeoutDead` 复位 Ring 0，仅在 `SMMU CB0_FSR != 0` 或恢复失败时递增 `gCp.faults`，根治 `NativeMetal` `StaleGeneration` 锁死 `WindowServer`；
  - 日常默认固化零闪烁静音档：`preempt=1`、`slumber=1`、`target=35%`、`anim_opp=7`、`swap_opp=5`（按需可通过菜单栏 `X1EHud.app` 免密切换 5 档）。
- **2026-12-21 `16:54` `fast-smmu-fault` 后硬复位排查与两项加固（✅ `0511cc3b` KC 已上线，macOS 单测与运行态初验 PASS）**：
  - **现场复盘（`实测`，iSC 日志环 `seq=445`）**：`4f0061c4` KC 运行 22 分钟后，在 `16:53:50` 因 `Dia` + `Antigravity` 并发触发 `CB0_FSR=0x80000402`（`FAR=0x36400944c0`, `FSYNR0=0xf0003`），3 条 `x1eGpuWaitFence` 线程并发无锁进入 `FAST HANG` 路径并直接无锁读取 `gpuRd(kRegRbbmStatus / kRegCpHwFault)`，同期 `recoverHungGpuLocked` 正在脉冲 `RBBM_SW_RESET_CMD`；`16:53:52` Antigravity GPU 进程异常退出，`16:54:35.4` 后无软件 `panic()` 硬冻结/硬复位。日志环另见 60+ 次 `HFI[DCVS_VOTE] corrupt rsp hdr=0x8 (r=723 w=724 rDwords=0 avail=1) -> resync`。
  - **已落地修复**：
    1. [X1EAdrenoCp.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp)：新增 `gCp.resetting` 原子标志阻断 `RBBM_SW_RESET_CMD` 期间 `gpuIrqHandler` 硬中断访问 GX MMIO；将 `x1eGpuWaitFence`（IRQ `FAST HANG` / IRQ `TIMEOUT` / poll `TIMEOUT`）所有 `gpuRd` 全部收口至 `cpLockAcquire(5u)` 锁内并校验 `!slumbering && x1eGmuIsGxPowered()`；`recoverHungGpuLocked()` 入口校验 GX 上电、在 GBIF halt 前先终止并清除已挂起 SMMU CB0 故障（`CB0_RESUME=1` + W1C `CB0_FSR`），并在 `wakeFromSlumberLocked()` 原地复位同步加 `gCp.resetting` 护栏；
    2. [X1EGpuSlumberPolicy.h](../../tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h) + [X1EAdrenoGmu.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp)：`initHfiQueues()` 启动清零 CMD/RSP/DBG 三环，抽出 `consumeHfiRspStep()` 对每条已消费/重同步的 F2H 响应槽清零，并对 16 B 对齐尾槽（`ridx % 4 == 3` 且 `rDwords == 0`）按 1 dword 跳过清零而不丢弃后续有效 ACK；
  - **验证（`实测` PASS）**：Linux ASan+UBSan 与 macOS UBSan（`2026-12-21 20:06`）`test_gpu_slumber`（含新增 HFI 响应环残留 `0x8` + 后继 ACK 不丢 + 绕环单测）、`test_gpu_dcvs`、`test_gpu_route2` 均全绿；纯净 `dev` 真 `26C60` KC **`0511cc3b`**（叠加本修复与 `d579ed6`）已部署开机并完成 `116.7 s` `pd_mode=4` 合盖深睡实测：`X1EAdrenoProbe` 正常拉起、DCVS 动态调频正常（`800–1250 MHz`），内核日志 `HFI[DCVS_VOTE] corrupt rsp`、`FAST HANG`/`HANG RECOVERY`/`CB0_FSR` 均出现 **0 次**，`debug.x1e_gpu_slumber_stats` `entries=3 wakes=3 warm=1 (4.29 ms) cold=2 (max 151 ms 自动兜底，fail=2 pu=2 err=5)`、`debug.x1e_dpu_sleep_stats` `pause_ok=1 resume_ok=1 edp_d3=1`，醒后全程零卡死。
- **2026-12-21 `20:20` macOS 桌面彻底卡死（`submits=0` 永久冻结）根因实锤与修复（✅ `1e81b49c` 真 `26C60` KC 已部署上线，macOS 单测与运行态初验 PASS）**：
  - **现场复盘（`实测`，iSC 日志环 `seq=299`）**：内核本身未 panic/未死锁（Wi-Fi/NVMe/BT/`perf(5s)` 持续存活），但出现 3 次连续可恢复 GPU SMMU 缺页（`CB0_FSR=0x80000402`，`FAR=0x1f9003f80eb00` / `0x1fffdfffe0040` / `0x1fffdfffdffc0`），每次 `recoverHungGpuLocked("fast-smmu-fault")` 均在 `10 us` 内恢复成功（`resets=1..3, epoch=1..3, RBBM_STATUS3=0`），所有客户端共享 `TTBR0` 页表与 BO 映射完好无损。但 [X1EAdrenoCp.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp) 4 处恢复路径（`preempt-switch-timeout`/`fence-timeout-irq`/`fast-smmu-fault`/`fence-timeout-poll`）仍以 `if (curFsr != 0u || !recOk)` 递增全局 `gCp.faults`；`NativeAdrenoMetalV2` (`backend-xnu-adreno/src/lib.rs:1650-1672`) 一旦观测到全局 `st.faults != self.last_faults` 即执行 `address_space_generation += 1` 判定全局上下文丢失，导致无辜的 `WindowServer` 既有纹理/BO 全部报 `StaleGeneration`、此后虽持续 `maps=173..280/5s` 却永远 **`submits=0 waits=0`**，整机 GUI 永久冻结直至强行重启。
  - **已落地修复**：
    1. [X1EAdrenoCp.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp) / [X1EAdrenoCp.h](../../tools/stage1-kc/native-gpu/X1EAdrenoCp.h) / [X1EAdrenoService.cpp](../../tools/stage1-kc/native-gpu/X1EAdrenoService.cpp)：对齐上游 `NativeAdrenoVm.h:318` 语义，仅在 GPU 复位失败（`!recOk`，即 `poisoned=true`）时递增全局 `gCp.faults`；可恢复 SMMU 缺页改为单独计入诊断计数 `gCp.smmuFaults`（导出 `X1EGpuSmmuFaults` IORegistry 属性并在恢复日志输出），由既有的 `gCp.suspends` + `gCp.recoveryEpoch` 通知 `NativeMetal` 安全清理 PM4/IB 池而不触发全局 `StaleGeneration`。
  - **验证（`实测` PASS）**：Linux ASan+UBSan 与 macOS UBSan（`2026-12-21 20:42`）`test_gpu_slumber` / `test_gpu_dcvs` / `test_gpu_route2` / `test_gpu_pt_2m` 全绿；真 `26C60` KC **`1e81b49c5df70ea4...`** 已部署开机并上线实测：`NativeAdrenoGpuPublished` 实时导出新属性 `X1EGpuSmmuFaults = 0`（`X1EGpuResets=0`、`X1EGpuRecoveryFailures=0`、`X1EGpuRecoveryEpoch=0`、`X1EGpuPoisoned=No`、`X1EGpuManifestFlexSubmits=22936`、`X1EGpuIrqTimeouts=0`、`X1EGpuDcvsFailedVotes=0`、`X1EGpuPreempt active=1 dead=0 tmo=0`），外接 `3440×1440@60` 双屏并发下 `WindowServer`（`mappedMiB=460, mapFails=0`）流畅运行，内核与 `WindowServer` 全程零 `HFI corrupt rsp` / `FAST HANG` / `CB0_FSR` / `StaleGeneration`。
- **实测结论**：`3fd40792` 冷启直达桌面零卡 `X1EBacklight`、Slumber 热唤醒 `4.19–4.61 ms`（`fail=0`），连续 5 轮 `pmset displaysleepnow` 与 13 轮强制 Slumber 压测及多轮 `pd_mode=4` 整簇断电深睡中 DPU/eDP D3 100% 零错（`ls=77.77.01`）、`WindowServer` 稳定零卡死；Geekbench 7 Metal ~19k–21k 零 GPU reset。

---

## 2. 相册 `Photos.app` XR10、Live Photo 变白与 `ca-free-wakeup=1`
- **关键提交**：`b321971`、`5ccb76b`、`3807184`、`96b8969`
- **已解决缺陷**：
  1. XR10 格式映射与 Apple 无损压缩 `'&RhA'`/`'&l1r'` 线性化（`bpr/16`），根治 `Photos.app` 崩溃与 `nextDrawable=nil`；
  2. 直调 `nm::air::parse_mtlb` 保留完整 `std::string` 函数名，解除 `NmAirFunctionDesc::name[256]` 255 字符截断，根治 HDR Live Photo 播完切静态图变白（CoreImage 拼接 368–405 字符 kernel 名）；
  3. 移植 `ca-free-wakeup=1`（90 Hz / 11.11 ms）至 `NativeAdrenoMetalV2`；
  4. 适配上游 `UniXNU/NativeMetal 91d38c1` + `PR #20`（`surface_callback_order` 与 `submission_wait` 3/3 PASS，仅余 `T01` `layers` 默认 GMEM 路由）。

---

## 3. 26C60 灵动岛（2026-12-19 隐藏方案毕业 → 2026-12-20 切回原版灵动岛 + 35 pt 紧凑菜单栏）
- **关键提交**：`cd6a786`、`d0468a9`、`96b8969`、`c20b23f`、`be43233`
- **2026-12-19 隐藏方案（已实测归档）**：
  - 恢复并修复 `tools/macos/dynamic_island.py`（改用 `/bin/cp -RP` 绕过 macOS 27.3 `SF_RESTRICTED`，`test_dynamic_island.py` 6/6 PASS）；
  - 合并 4-module `kc-x1e.macho.trustcache`（`d752344c...`，同时兼容原版与补丁版 `MenuBarAgent`）；
  - 实测隐藏空闲黑色胶囊正常。
- **2026-12-20 恢复原版灵动岛 + 上游 `335271f` 35 pt 紧凑菜单栏 + PR #30 `X1ERoundedCorners`（macOS 实机验收 PASS）**：
  - 合入上游 `335271f`（`tools/macos/compact_menubar.py` + `test_compact_menubar.py`，修复 macOS `/var -> /private/var` 软链路径后 `tools/macos` 11/11 PASS）；
  - 严格按 APFS 单卷串行规则在 `vol=0` 还原原版 `MenuBarAgent`（`b0e2bce2...`）并部署紧凑菜单栏 `Assets.car`（`84b77ba3...`）；macOS 实测 `NSScreen.main` 顶部菜单栏精确为 **`topInset=35.0 pt`**（原 `45 pt`），原版灵动岛运行正常；
  - 合入社区 PR #30（`tools/macos/rounded-corners`）：`test_geometry.swift` 15/15 PASS，已签名安装 `/Applications/X1ERoundedCorners.app`，实测四角 OLED 圆角遮罩生效且全屏截屏无黑边（`sharingType = .none`）；
  - **开机自启排错记录（2026-12-20 实测）**：`tools/macos/rounded-corners/install.sh --launch` 仅一次性启动 App，不会自动写入 `~/Library/LaunchAgents/com.x1e.roundedcorners.plist`，导致重启后圆角消失；已按 `main.swift` `installAutostart()` 规范写入 `~/Library/LaunchAgents/com.x1e.roundedcorners.plist`（`RunAtLoad=true`、`ProcessType=Interactive`）并 `launchctl bootstrap`，实测 `launchctl list` 托管正常且 `CGWindowListCopyWindowInfo` 确认 `圆角屏幕` 遮罩窗口在线（`1472×920`、`layer=1000`、`sharing=0`）；
  - **回退备份**：原版 `MenuBarAgent` 在 `build/dynamic-island/orig-backup/`，原版 `Assets.car` 在 `build/compact-menubar/original/Assets.car`，原 trustcache 在 `build/efi-old-backups/kc-x1e.macho.trustcache.bak-20261219-pre-island`。
