---
id: T01
title: NativeMetal 91d38c1 分层渲染 GMEM 路由缺陷修复
status: probes-passed-optional-upgrade
priority: P2
env: linux -> macos
needs_kc_rebuild: false
needs_esp_update: false
apfs_volumes: [vol=1]
files_touched:
  - build/stage4-native-metal-next/src/cpp/pm4-a740/src/emitter.cpp
  - tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch
updated: 2026-12-20
---

# T01：NativeMetal `91d38c1` 分层渲染 GMEM 路由缺陷

## 1. 任务目标与验收标准（Done Definition）
- 在**不设置任何环境变量**的默认配置下，macOS 27.3 (`26C60`) 连续 3 轮运行 NativeMetal 三组探针全部返回 `rc=0`：
  1. `/tmp/layers`（`sysmem_layer_chain`）：`target=0/1` 均 `bad_voxels=0/32768 bad_planes=0/32`；
  2. `/tmp/surface_order --require-visible`：`early=0 stale=0 order_errors=0`；
  3. `/tmp/submission_wait --require-submit`：`gate_timeouts=0 errors=0`。
- 普通单层渲染（`renderTargetArrayLength <= 1`）保持原有 GMEM 性能路径不受影响。
- 本任务**无需重编 KC、无需修改 ESP、无需挂载 `vol=0` System 卷**。

---

## 2. 现状与实测证据（2026-12-19 实测）
- **当前已部署产物**：
  - `/Library/GPUBundles/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2`
  - SHA-256：`d0edac19f46f14d7ae48932b4c7a89526efb1175859674cb6b9b3e08cfec02a2`（回退备份 `.NativeAdrenoMetalV2.bundle.v59.bak` 在位）
- **三探针回归现状（实测）**：
  - `surface_callback_order --require-visible`：✅ 3/3 PASS（`scheduled=90 early=0 stale=0 order_errors=0`，关闭开关 `NATIVE_METAL_SURFACE_CALLBACK=0` 复现 `early=90`）。
  - `submission_wait --require-submit`：✅ 3/3 PASS（`rounds=8 gate_timeouts=0 errors=0`, `submit_ms=0.76~1.22`）。
  - `sysmem_layer_chain`（`layers`）：❌ 默认路由 3/3 FAIL（`rp=32x32(mrt=1,lay=3)`，`target=0/1` 均 `bad_voxels=31744/32768 bad_planes=31/32`——仅 `z=0` 正确，`z=1..31` 全为 `0`）。
- **A/B 矩阵实测定位**：
  - `NATIVE_METAL_FORCE_SYSMEM=1 /tmp/layers`：✅ 3/3 PASS（`0/32768`）；
  - `NATIVE_METAL_PREFER_SYSMEM_1X=1 /tmp/layers`：✅ PASS（`0/32768`）；
  - 扩展尺寸/类型矩阵（`3D 32×32×32 Unknown->Store` / `Store`、`2DArray 32×32×32`、`3D 256×256×8`、`3D 512×512×8`）：默认全部仅 `z=0` 对（`512×512×8` 多 tile 时连 `z=0` 亦被覆盖），加 `NATIVE_METAL_FORCE_SYSMEM=1` 后 **5/5 全绿**。
  - 证实 PR #20 `3ac232e` 在 `sysmem_3d.cpp` `fc_bunch` 补写 `GRAS_CL_ARRAY_SIZE` 在 SYSMEM 路径上完全生效。

---

## 3. 根因推断与精准修改范围
- **根因（推断）**：`NativeMetal 91d38c1` 在 `cpp/pm4-a740/src/emitter.cpp` 的 `emit_command_batch_opts` GMEM-vs-SYSMEM 资格判定中，未将分层渲染 pass（`renderTargetArrayLength > 1` / `rp.reserved > 1u`，覆盖 `MTLTextureType3D` 与 `MTLTextureType2DArray`）强制降级至 SYSMEM，导致默认落入 GMEM 路径并在 GMEM tile resolve 时丢失 `z >= 1` 切片。
- **重点检查文件**：
  1. `build/stage4-native-metal-next/src/cpp/pm4-a740/src/emitter.cpp`（GMEM 资格判定入口）
  2. `build/stage4-native-metal-next/src/cpp/pm4-a740/src/gmem_a740.cpp` 与 `objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm`（核查 `rp.reserved` / `renderTargetArrayLength` / `NM_RP_FLAG_*` 传递）
  3. `build/stage4-native-metal-next/src/cpp/pm4-a740/src/sysmem_3d.cpp`（确认默认降级 SYSMEM 时 `pl.reserved > 1u` 与 `fc_bunch` 的 `GRAS_CL_ARRAY_SIZE` 正确触发）

---

## 4. Linux 侧首次构建步骤（历史参考）
> **红线**：严禁同时挂载 `vol=0` 与 `vol=1`（见 `docs-dev/ENV-AND-RULES.md`）。本任务仅单独读写挂载 `vol=1`（Data 卷）。

```bash
# 1. 同步 dev 分支
cd ~/Snapdragon-Hackintosh
git fetch origin && git merge --ff-only origin/dev

# 2. 在 build/stage4-native-metal-next/src 修改 emitter.cpp 后回写补丁
(cd build/stage4-native-metal-next/src && git diff) > tools/stage4-native-metal/patches/NativeMetal-91d38c1-x1e.patch

# 3. 交叉编译并记录 SHA-256
SKIP_RUST=1 bash tools/stage4-native-metal/build-bundle-91d38c1-linux.sh
sha256sum build/stage4-native-metal-next/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2

# 4. 单卷挂载 vol=1 替换 /Library/GPUBundles/NativeAdrenoMetalV2.bundle（保留 .v59.bak 不动）
#    完成后校验 SHA-256，执行 sync && umount && blockdev --flushbufs /dev/nvme0n1p4
```

---

## 5. macOS 侧验收命令与回滚
```bash
cd ~/Documents/"yoga on mac"/Snapdragon-Hackintosh
git log -1 --oneline  # 先确认包含本轮修复
shasum -a 256 /Library/GPUBundles/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2

cd tools/stage4-native-metal/probes
xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation sysmem_layer_chain.mm -o /tmp/layers
xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation -framework IOSurface surface_callback_order.mm -o /tmp/surface_order
xcrun clang++ -O2 -std=c++17 -fobjc-arc -framework Metal -framework Foundation submission_wait.mm -o /tmp/submission_wait
for i in 1 2 3; do /tmp/layers; /tmp/surface_order --require-visible; /tmp/submission_wait --require-submit; done
```

- **一键回退 `v59`**：
  ```bash
  sudo bash -euo pipefail -c 'rm -rf /Library/GPUBundles/NativeAdrenoMetalV2.bundle && cp -R /Library/GPUBundles/.NativeAdrenoMetalV2.bundle.v59.bak /Library/GPUBundles/NativeAdrenoMetalV2.bundle && killall -HUP WindowServer'
  ```

---

## 6. 进展日志
- `2026-12-19`：macOS 26C60 实测完成三探针与 5 组尺寸/类型矩阵，确认 `FORCE_SYSMEM=1` 全绿、默认路径进 GMEM 丢 `z>=1`，已拆分独立任务待切回 Linux 修复。


### 2026-12-19 Linux 修复与回归

- **状态**　已部署并回读，待 macOS 实机验收。基线为 `d257f33`，NativeMetal 基线为 `91d38c1`。
- 在 GMEM 分块前对 `rp.reserved > 1` 检查 SYSMEM 资格。有效的多层任务切到 SYSMEM，不具备必要存储的任务返回不支持。后续多层任务也不能被前一个单层 GMEM 任务合并。单层任务原有选择逻辑保留。
- **实测**　新用例比较 2 层及 32 层的单独任务和前置同目标单层任务。在旧版上命令流一致性断言失败，修复后通过，完整 `pm4_a740_test` 在 Clang ASan/UBSan 下通过。补丁从干净源码重放后 8 个文件均逐字节相同。Linux 交叉编译并核对 3932 个签名页，SHA-256 为 `66275237fd9e9d6a7e1a9024f8f8376152cc72491016748a2113b6001b2da9b8`。
- **待验**　回 Mac 使用第 5 节命令，不设渲染覆盖变量，跑三轮三探针，检查桌面、应用与单层性能。离线命令流对照不能验证真机像素。保留原 v59 备份。
- **回退**　已回读新版可执行文件。原 `d0edac19` 版副本在同目录 `NativeAdrenoMetalV2.before-t01-t02`，可在 Linux 单独挂载 Data 卷时恢复。使用上文 v59 回退前应先保存当前任务。


### 2026-12-19 macOS 专项验收（`685bcc6`）

- **实测**　Yoga Slim 7x 83ED / 32 GiB，macOS 27.3 `26C60`，接交流电源 100%，开盖。启动后的 GPU 可执行文件 SHA-256 与本轮 Linux 交接值 `66275237fd9e9d6a7e1a9024f8f8376152cc72491016748a2113b6001b2da9b8` 一致。
- **实测：三探针全部通过（9/9）**。没有 `NATIVE_METAL_*` 环境变量。`layers` 三轮两个目标均为 `bad_voxels=0/32768 bad_planes=0/32`（原版两个目标均 `31744/32768`，`31/32`）。`surface_order --require-visible` 三轮各 `scheduled=90 completed=90 early=0 stale=0 order_errors=0`。`submission_wait --require-submit` 三轮各 `rounds=8 gate_timeouts=0 errors=0`，`submit_ms=1.207/1.352/1.210`，全部 `rc=0`。
- **实测：扩展矩阵 5/5 通过**。临时从 `sysmem_layer_chain.mm` 派生尺寸与纹理类型变体，继续按原公式检查每像素。3D 32×32×32（Unknown→Store / 直接 Store）、2DArray 32×32×32 各目标 `0/32768`；3D 256×256×8、512×512×8 各目标分别 `0/524288`、`0/2097152`，所有平面均零错误。
- **实测：21 项像素输出重复性通过**。`pixel_regression` 两次均正常生成 21 个 `.rgba8`，逐像素比较零差异。当前本机未找到历史 Apple M1 Max golden，因此尚未完成与 golden 的 21/21 正确性比对。
- **实测：普通单层微基准**。三次 `BENCH_BLUR3K_6PASS` p50 为 `1.22/1.24/1.19 ms`（中位数 `1.22 ms`），`BENCH_BW_VEC4` 为 `70.13/67.15/80.30 GB/s`（中位数 `70.13 GB/s`），`BENCH_SGEMM_1024` 中位数 `88.29 GFLOPS`。WindowServer 同一进程持续运行，GPU Slumber `fail=0`。此轮没有在相同条件下重新部署旧版，故无法给出严格的性能 A/B 结论。
- **结论**　T01 默认分层路由修复的专项验收通过，原问题已消失。正式完成全部通用 GPU 验收仍需 golden 与同条件性能对照；无需为专项问题回退新版 GPU。
- **2026-12-20 状态更新**：在 T03 合入上游 NPU 全栈后，当前系统已切换运行 **`v59`（`f884d7e`）+ Metal NPU 分流 + 重入死锁修复版** `NativeAdrenoMetalV2.bundle`（SHA-256 `55652b94a8f0fd171aa0c118982756e5465c456db5f3953e8b88c414809d8dcb`），该版本同样通过三探针（`layers` 0/32768、`surface_order` 90/90、`submission_wait` 8/8）与 21/21 像素重复性，且原生支持 24 层 MPSGraph NPU 分流（1.69×–1.72×）。故本任务降级为 **P2 可选升级项**：后续若计划将日用 Metal 插件从 `v59` 前迁至 `91d38c1`，需先将 `X1ENpuOffload` 移植到 `91d38c1` 前端，再补做 Apple M1 golden 与同条件性能 A/B 对比。
