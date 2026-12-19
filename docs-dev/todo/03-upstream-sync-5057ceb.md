---
id: T03
title: 上游 sqlsec/main (b7eb8dd..5057ceb) 差距评估与精选合入
status: todo
priority: P2
env: linux / macos
needs_kc_rebuild: conditional
needs_esp_update: conditional
apfs_volumes: []
files_touched:
  - patches/xnu-x1e/series
  - tools/stage1-kc/native-display/X1ECpuMetal.cpp
  - tools/stage1-kc/native-gpu/NativeAdrenoABI.h
  - tools/cdsp-npu/*
  - tools/perf-suite/gpu_microbench.mm
updated: 2026-12-19
---

# T03：上游 `sqlsec/Snapdragon-Hackintosh`（`b7eb8dd..5057ceb`）同步评估与合入计划

> **上游拉取备忘（本机优先 SSH）**：
> ```bash
> git fetch git@github.com:sqlsec/Snapdragon-Hackintosh.git main:refs/remotes/upstream/main --tags
> ```

---

## 1. 上游进度快照（2026-12-19 实测拉取）
- 本地 `dev` 上次全量合并上游停在 **`b7eb8dd`**（`a05a538`）。
- 截至 `2026-12-19`，`upstream/main` 已推进至 **`5057ceb`**（在 `b7eb8dd` 之后共 **15 个提交**，原独立分支 `codex/npu-reproduction-26c60` 已正式合入 `main`）。

---

## 2. 已吸收 / 已有等效实现（无需重复合入）
- `PR #17`（`1c3b228`）：`SnapI2CHID` 无环锁序防 Caps Lock LED ABBA 死锁 → ✅ 已在 `b785c48` 合入。
- `PR #20`（`3ac232e` / `f22a67c` / `7a26f74`）：三组 Metal 探针及对应修复 → ✅ 已移植进 `91d38c1`（仅剩 `T01` 的 GMEM 分层路由守卫）。
- `1fd0881` 已合部分：`AppleSMC type-0/1` 拆分与单测（已验收）、`X1EAdrenoCp.cpp` `TimeoutDead`/`fault_epoch`、`X1EGopDisplay.cpp` `&BGA`/10-bit、`build-ath12k-objs.py` clang 探测、`kc-keep-x1e.txt` `FairPlayIOKit`、`patch-scanout-ubwc.py`。
- `ff6354d`：26C60 灵动岛空闲隐藏工具 `dynamic_island.py` 与单测 → ✅ 已合入并完成部署验收。

---

## 3. 上游尚未合入清单与分级决策

### A. 下次 KC / 内核重建窗口建议顺手合入（低风险、高收益）
1. **`1fd0881` — `X1ECpuMetal.cpp`**（+16 行）：补充 `device_type="sgx"` 与 `IOMobileFramebufferShim`（`KC_ONLY=1` 窗口可与 `T02` 一并带入）。
2. **`1fd0881` — `NativeAdrenoABI.h` + `test_adreno_abi.cpp`**：`NativeAdrenoParamsScanoutUbwc` 参数号由 `128 → 1024`。**注意**：必须与 `NativeAdrenoMetalV2.bundle` 和 `kc-x1e.macho` 同步重编对齐，不可单边更新。
3. **`1fd0881` — `0043-x1e-dev-no-assertions.patch`**：关闭 `DEVELOPMENT` 内核的 `MACH_ASSERT`/`IOASSERT`（保留 `debug.*` sysctl），可降低内核运行开销。**注意**：与本地 `0043-x1e-enable-nullfs.patch` 编号冲突，合入时须改名为 **`0044-x1e-dev-no-assertions.patch`** 并在需要完整重编 XNU 内核时一并启用。
4. **`5057ceb` — `tools/perf-suite/gpu_microbench.mm` 与 `tools/cdsp-npu/{boot.sh,manage-boot.sh,tests/test_boot.py}`**：零冲突独立工具（Metal dispatch 分阶段计时压测 + Yoga CDSP 开机延迟 60 s/等 WindowServer+VPU 就绪守卫），可随时低风险精选合入（注意 `manage-boot.sh` 依赖 `debug.x1e_vpu_status`，启用前先核实本机是否有 VPU 驱动）。

### B. 需独立专题评估的高冲突大改动（暂不盲合）
5. **`5ccaedf` / `f1ea160` / `d4fdad6` — Hexagon NPU + K1B Live Text + Metal NPU 分流（+11,456 行）**：
   - 包含 `npu_graph.h`、`npu_hmx_ops.h`、`X1EAneCore`、`X1EAneEspressoCompiler`、`x1e_aned.mm`、`x1e_npud.c`、`X1ECdspService.cpp`（含 IPCC IRQ 与 `ANE_SLOT_PREPARING/ABANDONED`）及 `X1EMpsGraphNpuCompiler.hpp` / `X1ENpuOffload.hpp`。
   - **暂缓原因（上游文档 + 代码核对）**：
     - 与本地 `X1ECdspService.cpp` / `libcdsprpc.c` 的 `apps_mem` 与并发修复大面积冲突；
     - `d4fdad6` 明确记录重建 26C60 内核在 Yoga 上仍有未解启动复位；
     - `X1ENpuOffload` 对接 `v59` 构建脚本，本地已转向 `91d38c1`。
   - **触发条件**：当用户明确需要启用 **CoreML Live Text / Metal MPSGraph NPU 分流** 时，再单开专题分支逐模块移植。

### C. 明确跳过 / 按需项
6. **`PR #10`（`687880c` / `91e4f4a`）**：`tools/stage4-native-metal/photos/` 面向 `v59` 前端；本地 `91d38c1` 若「照片」App 无 EDR/侧边栏回归则跳过。
7. **`1fd0881` — 英文默认 `README.md` 重构**（删 `README.en.md`、建 `README.zh-CN.md`）：纯文档重组，易引发合并冲突，暂不引入。

---

## 4. 进展日志
- `2026-12-19`：通过 SSH 拉取 `upstream/main` 至 `5057ceb`，完成全部 15 个提交的逐项差距盘点与风险分级。
