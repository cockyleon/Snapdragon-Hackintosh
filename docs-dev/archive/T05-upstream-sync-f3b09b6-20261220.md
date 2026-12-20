---
id: T05
title: 上游 sqlsec/main 新提交（5057ceb..f3b09b6）精选合入与评估
status: in_progress
priority: P2
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - patches/xnu-x1e/series
  - patches/xnu-x1e/0045-x1e-mockfs-small-typenum.patch
  - tools/stage1-kc/native-audio/X1EAudioEngine.h
  - tools/stage1-kc/native-camera/X1ECamera.cpp
  - tools/stage1-kc/native-cdsp/X1ECdspSmmu.h
  - tools/stage1-kc/native-display/X1EFastRpcStd.h
  - tools/stage1-kc/native-usb/X1EUsbXhci.cpp
  - tools/stage1-kc/native-video/X1EVpu33Engine.h
  - tools/stage1-kc/native-input/SnapI2CHID*
  - tools/stage1-kc/native-input/hid-ptp/layout.c
updated: 2026-12-20
---

# T05：上游 `sqlsec/main`（`5057ceb..f3b09b6`）精选合入评估

> **前置背景**：截至 `2026-12-20`，`5057ceb` 及之前的核心功能（统一 `26C60` KC、NPU 全栈、实况文本、Metal NPU 分流等）已全部合入 `dev` 并完成实机闭环（详录见 [T03 归档](../archive/T03-upstream-sync-5057ceb-20261220.md)）。此后上游新增 **3 个提交**（`335271f`、`6ba03ad`、`f3b09b6`）。

---

## 1. 上游新增提交分级清单（实测 `git log 5057ceb..upstream/main`）

### A. 推荐合入（`6ba03ad`：社区缺陷修复 #21 / #22 / #23 / #24，低冲突高收益）
1. **#22（SMMU 全局 TLB 失效寄存器偏移修正）**：将 `audio`、`camera`、`CDSP`、`FastRPC`、`USB xHCI`、`VPU33` 共 6 处驱动的 GR0 全局 TLB 失效偏移由 `0x78`（`TLBIVAH`）修正为 `0x68`（`TLBIALLNSNH`），属于明确硬件寄存器缺陷修复。
2. **#21（`SnapI2CHID` 队列并发安全）**：新增 O(1) `SnapHIDReportQueue` 并由 `gGeniBusLock` 保护，补齐重入/唤醒竞态单测与 `fPendingReports` 空指针防护。
3. **#23（`SnapI2CHID` PTP 厂商特性报告兼容）**：提高 `MAX_FEATURE_BITS` 至 `4096*8` 并限定 `U_BLOB` 仅在 `touchpad_depth != 0` 时匹配，附带单测。
4. **#24（`mockfs` 文件系统类型号过大）**：将 `FT_MOCKFS` 由 `0x6D6F636B` 降至 `24`，把 `vfs.generic.maxtypenum` 由 `1836016492` 降至 `29`，加速 `lsvfs` / `getvfsbyname()`。
   - **编号注意**：本地 `patches/xnu-x1e/` 已占用 `0043-x1e-enable-nullfs.patch` 与 `0044-x1e-dev-no-assertions.patch`，合入时须将上游 `0044-x1e-mockfs-small-typenum.patch` 顺延编号为 **`0045-x1e-mockfs-small-typenum.patch`**（需重编 XNU 内核本体，不急时可先只合 1–3 项走 `KC_ONLY=1`）。

### B. 按需评估（不影响当前稳态日用）
5. **`f3b09b6`（Photos XR 零平面 554 缩略图修复 + NEON 554 编解码）**：面向 `v59` 前端且默认关闭（`X1E_PHOTOS_XR=1` 手动开启，仅针对 Color LCD 模式下「照片」App 所有照片/按月/按年缩略图）。若日常使用「照片」App 存在 Color LCD 缩略图异常再合入并重编 `NativeAdrenoMetalV2.bundle`。
6. **`335271f`（`tools/macos/compact_menubar.py`）**：将 26C60 菜单栏从 `45 pt` 缩至 `35 pt` 并保留 85% 缩小版灵动岛（改 `Assets.car`，无需重签可执行文件）。本机已启用 `dynamic_island.py` 彻底隐藏空闲黑胶囊，按个人审美决定是否引入。

### C. 同期社区公开 PR 附带盘点（`refs/pull/25..30/head`，SSH 已拉取）
- **PR #29（`iicto` 原生深度睡眠，`5828986`）**：高价值大特性，已单独拆为 **[T06](06-deep-sleep-pr29-iicto.md)**；
- **PR #26（`dumike`，`74ed690`）**：`tools/check-bootargs-len.py`（部署前强制校验启动参数 `<= 1023 B`），零冲突低风险，可在合并 `6ba03ad` 时顺手带入；
- **PR #30（`PrestarLin`，`a614f51`）**：`tools/macos/rounded-corners`（`X1ERoundedCorners`，纯 Swift OLED 圆角屏幕遮罩，免改系统文件/内核、截屏自动隐藏），**已于 2026-12-20 合入 `dev` 及 `exp/deep-sleep-pr29`**，进 macOS 后运行 `tools/macos/rounded-corners/build.sh` / `install.sh` 即可编译启用；
- **PR #27 / #28（`Dr_Black`）**：`X1ESoftwareAES` ECB/CTR + `X1EHubResume` + `X1EEAN` SysCfg 与 `NativeMetal` 回移/跨环同步 opt-in（与本机 `dev` `X1EEAN`/`USB`/`xring_sync` 有重叠，待上游评审合入 `main` 后再按需比对）。

---

## 2. 建议执行顺序（Linux 侧实操清单）

> **推荐顺序**：`T05`（`6ba03ad` + PR #26）是 `T06`（PR #29）的前置基线，建议**先完成 `T05` 并提交至 `dev`，再基于它开分支试合 `T06`**。

1. **拉取同步（SSH）**：
   ```bash
   cd ~/Snapdragon-Hackintosh
   git fetch origin dev && git merge --ff-only origin/dev
   git fetch git@github.com:sqlsec/Snapdragon-Hackintosh.git \
     main:refs/remotes/upstream/main \
     refs/pull/26/head:refs/remotes/upstream/pr/26 \
     refs/pull/29/head:refs/remotes/upstream/pr/29 \
     refs/pull/30/head:refs/remotes/upstream/pr/30
   ```
2. **精准合入 `6ba03ad` + PR #26**：
   - `6ba03ad` 中与 `dev` 存在交集的驱动文件仅 **5 个**（其余文件均零冲突）：
     - `patches/xnu-x1e/series`（将上游 `0044-x1e-mockfs-small-typenum.patch` 改名为 **`0045-x1e-mockfs-small-typenum.patch`**，接在本地 `0043-x1e-enable-nullfs.patch` 与 `0044-x1e-dev-no-assertions.patch` 后）
     - `tools/stage1-kc/native-display/X1EFastRpcStd.h`（仅 1 行 `0x78 -> 0x68`）
     - `tools/stage1-kc/native-input/SnapI2CHID.cpp`、`SnapI2CHID/bus.cpp`、`SnapI2CHID/publish.cpp`（合入 O(1) `ReportQueue.h` 与锁保护，保留 `dev` 合盖/睡眠回调）
     - `tools/stage1-kc/native-usb/X1EUsbXhci.cpp`（仅 2 行 `0x78 -> 0x68`，保留 `dev` 扩展坞/Hub 唤醒修复）
   - PR #26（`74ed690`）：`tools/check-bootargs-len.py`、`tools/test_check_bootargs_len.py`、`tools/deploy-esp.sh`（启动参数 `<= 1023 B` 强制门禁，零冲突）。
3. **离线验证与部署**：
   - **离线验证（2026-12-20 实测，提交 `be43233`）**：
     - 已将 `335271f`（`compact_menubar.py` + 单测）、`6ba03ad`（6 路 SMMU `0x68`、`SnapI2CHID` O(1) `ReportQueue` + PTP、顺延 `0045-x1e-mockfs-small-typenum.patch`）与 PR #26（`check-bootargs-len.py` + `deploy-esp.sh` 门禁，适配单启动项 `count >= 1`）合入 `dev`；
     - 宿主机单测全绿：`check-bootargs-len.py` (`1 entries, max 340/1023 B`)、`test_check_bootargs_len.py`、`tools/macos` (11/11)、`test_hid_lock_order` (ASan+UBSan & TSan)、`test_trackpad` (ASan+UBSan)、`test_tlmm_hid_irq` (ASan+UBSan)；
     - 已在 `vol=0` 离线还原原版 `MenuBarAgent` 并部署 `335271f` 紧凑菜单栏 `Assets.car`（只读回读逐字节一致）；
     - `0045-x1e-mockfs-small-typenum.patch` 与全部驱动改动已随 `T06`（`exp/deep-sleep-pr29`）一并完成全量 XNU `27.3.0` + `26C60` KC 编译验证。
4. **macOS 实机验收（2026-12-20 实测 PASS，基于已部署 `fe9d493c` `26C60` KC）**：
   - **`0045 mockfs`**：`sysctl vfs.generic.maxtypenum` 降至 **`29`**（原 `1836016492`），`lsvfs` 耗时 **`0.006 s`**，同时含 `nullfs` 与 `mockfs`；
   - **6 路 SMMU（`0x68 TLBIALLNSNH`）全通零报错**：
     - Audio：`debug.x1e_audio_status` `st=70 err=0 smmu=0x3(cb=70) spk(ok=1) mic(ok=1) gpr(rx=13798)`（注：SMMU `cb=70` / DMIC / ADSP `WRITE_DONE` 链路正常，但实测扬声器 4× WSA8845 锁存 `err0=0x02` 无声，专项排查见 [06-deep-sleep-pr29-iicto.md §3.4](06-deep-sleep-pr29-iicto.md)）；
     - FastRPC / 传感器：`debug.x1e_fastrpc_status` `st=5 run=1 smmu=1 cb=71 tx=3215 rx=3214 err=0`，`als_status` `up=1 src=tcs3701_hw reports=2266`；
     - CDSP NPU：`debug.x1e_cdsp_stats` `stage=11 glinkUp=1 invOk=99 invErr=0 cbMask=0x7 coherent=1 irqEn=1`，`x1e-npud` 在线（`calls=69 err=0`），`x1e_npu_bench --w8a8-small` `rc=0 max_err=0.000756`；
     - VPU33：`debug.x1e_vpu_status` `st=20 err=0 cb=69 mvs0=481MHz sysErr=0 enc=4 dec=2 [READY (SW_ON)]`；
     - Camera：`debug.x1e_camera_status` `allowed=3 result=1`，`com.x1e.camera.sysext.Extension [activated enabled]`，`x1e-cam-tool` 检出 `CMIO count=1` / `AVCaptureDevice count=1 (OV02C10)`；**实测开流预览通过**（`103 frame(s), late 0, re-armed 0, max gap 69 ms, ae max 1 ms: undo left 0`，SMMU `cb66` 正常释放且 `tlb synced`）；
     - USB xHCI：3 路控制器（`X1EUsbXhci@01000000/@02000000/@03000000`）全部注册就绪，`backoff=1`（`cur=50ms`、`halted_mask=0`；手边暂缺 USB 外设，热插拔传输待后续顺手补测）；
   - **`SnapI2CHID`（队列并发与 PTP）**：3 路 `SnapI2CHIDBus` 下键盘、触控板（`SnapI2CHIDMultitouch` / `Pointer`）与触屏均正常注册打开；macOS 侧 UBSan 单测 `test_hid_lock_order`、`test_trackpad`、`test_tlmm_hid_irq` 全 PASS；
   - **35 pt 紧凑菜单栏（`335271f`）与原版灵动岛**：`NSScreen.main` 实测 `screen=(1472.0, 920.0)`、`visible=(0.0, 76.0, 1472.0, 809.0)`、顶部菜单栏高度精确为 **`topInset=35.0 pt`**（原 `45 pt`）；`MenuBarAgent`（`PID 622`，SHA-256 `b0e2bce2...`）与已补丁 `Assets.car`（`84b77ba3...`，`compact_menubar.py --system / --check` 确认已打补丁）运行正常；
   - **PR #26 门禁与 macOS 侧工具单测**：`check-bootargs-len.py`（`1 entries, max 340/1023 bytes`）与 `test_check_bootargs_len.py` PASS；实测发现 `test_compact_menubar.py` 在 macOS 下因 `tempfile.TemporaryDirectory()` 落在 `/var/folders`（`/var -> /private/var` 软链）触发 symlink 检查失败，已将测试目录改为 `Path(tmp).resolve()` 后 `tools/macos` 11/11 全 PASS；
   - **PR #30 `X1ERoundedCorners`**：在 macOS 27.3（Swift `6.4.2`）下实测 `test_geometry.swift` 15/15 PASS，并已执行 `bash tools/macos/rounded-corners/install.sh --launch` 正式安装至 `/Applications/X1ERoundedCorners.app`（`codesign --verify --strict` 通过），目视确认四角 OLED 圆角遮罩运行完美，且**实测全屏截屏四角无黑边（`sharingType = .none` 生效）**。
