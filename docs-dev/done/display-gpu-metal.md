# 已毕业：显示 / GPU / Metal / 26C60 灵动岛

> **覆盖模块**：`X1EGopDisplay`、`X1EAdreno*`、`NativeAdrenoMetalV2`、`X1EHud`、`MenuBarAgent`（26C60 灵动岛）  
> **未完收尾项**：`NativeMetal 91d38c1` 分层渲染 GMEM 路由见 `../todo/01-native-metal-91d38c1-gmem-layers.md`；扩展坞 2-lane HDMI 见 `../backlog/02-typec-dock-hdmi-2lane-combo.md`。

---

## 1. GPU DCVS、GMU Slumber 与抢占稳定性
- **关键提交**：`c2f02f6`、`f8bad14`、`6b61047`、`c8a446a`、`b785c48`
- **已落地机制**：
  - `GpuPtArena<8192>` 堆分配 O(1) 物理地址哈希表，轻载 `BoMap` 降至 `58–77 us`；
  - 4 档平滑 DCVS 阶梯 + 拆分 `ddr_bw_floor`（活跃保带宽，空载/息屏放行 GMU Slumber）；
  - 修复 `x1eGmuPowerDownToSlumber()` 断电顺序（先 `PREPARE_SLUMBER (33)` 再清 `OOB_GPU_SET`，等 CM3 WFI / RSCC / `GX_GDSCR` 再复位 CM3），拆分 `kBusySkip` 并补冷重载重试；
  - **2026-12-20 开机卡 `X1EBacklight` / Slumber 唤醒死锁根治**：新增 `hasUserActivity` 门控禁止首笔用户态 GPU 提交前提前进 Slumber；`OOB GPU_SET` 后强制放行 `kGmuAhbFenceCtrl = 0` 并轮询确认 `RBBM_STATUS != 0`；严禁在 `GX_GDSCR=ON` 时直接复位 GMU CM3（避免 `PwrI` / `HFI[CORE_FW_START] TIMEOUT` 死循环），CP 初始化失败先尝试原位 `RBBM_SW_RESET` 再干净下电 GX 后冷重试；
  - 吸收上游 Issue #15：`TimeoutDead` 复位 Ring 0，仅在 `SMMU CB0_FSR != 0` 或恢复失败时递增 `gCp.faults`，根治 `NativeMetal` `StaleGeneration` 锁死 `WindowServer`；
  - 日常默认固化零闪烁静音档：`preempt=1`、`slumber=1`、`target=35%`、`anim_opp=7`、`swap_opp=5`（`preempt=3` 已定位为 Ring 1 Level-1 抢占切换/缓存失效导致 Electron 闪烁，已正式淘汰为非默认；按需可通过菜单栏 `X1EHud.app` 免密切换 5 档）。
- **实测结论**：`9a8a522` 实机冷启直达桌面零卡 `X1EBacklight`（开机阶段 `entries=0`）；`pmset displaysleepnow` 息屏唤醒实测 `debug.x1e_gpu_slumber_stats` `entries=3 wakes=3 warm=3 cold=0 fail=0(pd=0,pu=0,ring=0,err=0)`（`max_wake_us=4858`）；Geekbench 7 Metal ~19k–21k 零 GPU reset。

---

## 2. 相册 `Photos.app` XR10、Live Photo 变白与 `ca-free-wakeup=1`
- **关键提交**：`b321971`、`5ccb76b`、`3807184`、`96b8969`
- **已解决缺陷**：
  1. XR10 格式映射与 Apple 无损压缩 `'&RhA'`/`'&l1r'` 线性化（`bpr/16`），根治 `Photos.app` 崩溃与 `nextDrawable=nil`；
  2. 直调 `nm::air::parse_mtlb` 保留完整 `std::string` 函数名，解除 `NmAirFunctionDesc::name[256]` 255 字符截断，根治 HDR Live Photo 播完切静态图变白（CoreImage 拼接 368–405 字符 kernel 名）；
  3. 移植 `ca-free-wakeup=1`（90 Hz / 11.11 ms）至 `NativeAdrenoMetalV2`；
  4. 适配上游 `UniXNU/NativeMetal 91d38c1` + `PR #20`（`surface_callback_order` 与 `submission_wait` 3/3 PASS，仅余 `T01` `layers` 默认 GMEM 路由）。

---

## 3. 26C60 灵动岛空闲隐藏（2026-12-19 验收毕业）
- **关键提交**：`cd6a786`、`d0468a9`、`96b8969`、`c20b23f`
- **已落地产物与校验**：
  - 恢复并修复 `tools/macos/dynamic_island.py`（改用 `/bin/cp -RP` 绕过 macOS 27.3 `SF_RESTRICTED`，`test_dynamic_island.py` 6/6 PASS）；
  - 合并 4-module `kc-x1e.macho.trustcache`（`d752344c...`，同时兼容原版与补丁版 `MenuBarAgent`）；
  - 离线单卷替换 `vol=0` `/System/Library/CoreServices/MenuBarAgent.app` 的 `MenuBarAgent`（`7570555c...`）与 `CodeResources`（`7bc6b26c...`）；
  - **实测通过**：`codesign --verify --strict --all-architectures` PASS，`MenuBarAgent` 正常运行无崩溃，用户目视确认空闲黑色胶囊已彻底隐藏。
  - **回退备份**：原版文件备份在 Linux 侧 `build/dynamic-island/orig-backup/`，原 trustcache 备份在 `build/efi-old-backups/kc-x1e.macho.trustcache.bak-20261219-pre-island`。
