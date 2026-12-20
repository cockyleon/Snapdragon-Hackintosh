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

## 3. 26C60 灵动岛（2026-12-19 隐藏方案毕业 → 2026-12-20 切回原版灵动岛 + 35 pt 紧凑菜单栏）
- **关键提交**：`cd6a786`、`d0468a9`、`96b8969`、`c20b23f`、`be43233`
- **2026-12-19 隐藏方案（已实测归档）**：
  - 恢复并修复 `tools/macos/dynamic_island.py`（改用 `/bin/cp -RP` 绕过 macOS 27.3 `SF_RESTRICTED`，`test_dynamic_island.py` 6/6 PASS）；
  - 合并 4-module `kc-x1e.macho.trustcache`（`d752344c...`，同时兼容原版与补丁版 `MenuBarAgent`）；
  - 实测隐藏空闲黑色胶囊正常。
- **2026-12-20 恢复原版灵动岛 + 上游 `335271f` 紧凑菜单栏（离线写盘校验通过，待进 macOS 目视实测）**：
  - 合入上游 `335271f`（`tools/macos/compact_menubar.py` + `test_compact_menubar.py`，`tools/macos` 11/11 PASS）；
  - 严格按 APFS 单卷串行规则读写挂载 `vol=0` System 卷：
    - 还原原版 `MenuBarAgent`（`0:0 755`，`16,057,024` B，SHA-256 `b0e2bce2aae482499172e7ee46261b22a021ff7fb4c39db9bd6acd06dda7b22f`）与 `CodeResources`（`0:0 644`，`747` B，SHA-256 `54c07b4c0c0587dc53fa4b37dec98526993eb4eae392938164f42157b4e90378`）；
    - 备份原版 `SystemAppearance.bundle/Contents/Resources/Assets.car`（SHA-256 `7f9889e7bca7e153a2f8661ec7d2b6dc9a752717472bd0d6ab3e835b65cdea2e`）至 Linux 侧 `build/compact-menubar/original/Assets.car`；
    - 以 `compact_menubar.py`（BOM block `#1238`，`1927 -> 1848 B`，文件大小保持 `3,386,040` B 不变）生成并写入紧凑菜单栏 `Assets.car`（`0:0 644`，SHA-256 `84b77ba368a7a31ac42005f5b69cd66df9ed46d139f973c0e79ebf0e3d8c4aa3`，35 pt 菜单栏 + 85% 灵动岛）；
    - `sync && umount && blockdev --flushbufs` 后只读重挂 `vol=0` 逐字节 `cmp` 与 SHA-256 校验全部一致。
  - **回退备份**：原版 `MenuBarAgent` 在 `build/dynamic-island/orig-backup/`，原版 `Assets.car` 在 `build/compact-menubar/original/Assets.car`，原 trustcache 在 `build/efi-old-backups/kc-x1e.macho.trustcache.bak-20261219-pre-island`。
