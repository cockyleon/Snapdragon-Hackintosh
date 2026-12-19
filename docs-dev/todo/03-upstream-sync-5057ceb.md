---
id: T03
title: 上游 sqlsec/main (b7eb8dd..5057ceb) 差距评估与精选合入
status: upstream-npu-baseline-macos-ready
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


## 5. 2026-12-19 直接复用上游 NPU 实测组合（当前执行方向）

用户希望减少 fork 独立修补与回归的轮次。先以 **`sqlsec/main` 的 `5057ceb07ad04c1c72740349e64fd7367c243d57` 原样源码组合**建立一次可回退实机基线，通过实况文本和可核验的 NPU graph 执行再决定是否迁回 `dev`。暂停将 T02 的 W8A8/SIGKILL 专项作为此基线的启动门槛。

- **上游实测**　`f1ea160` 完整 26C60 KC 与配套 runtime/Metal 插件已跑通同机 HMX、实况文本和 Metal 协同，热态中英文约 630 ms。`5057ceb` 相对该提交的 KC、DSP、RPC、Metal 源码无变化，增加延后启动和进程就绪守卫；上游报告连续 3/3 次自动引导与实况文本通过。见上游 `docs/zh-CN/npu.md`（`startup-retest`、`kernel-ab`）。上游未提供其私有 Apple KC/固件成品，仍须以本机合法材料构建。
- **本机实测**　目前运行的 fork KC 缺少 `debug.x1e_cdsp_irq` 和 `debug.x1e_cdsp_coherent`，不能直接满足上游运行条件。VPU `st=20 err=0` 就绪。当前 macOS 为 `26C60`，旧 fork GPU/运行库不作为上游组合的一部分。
- **Mac 侧已完成**　通过独立 Git worktree 从精确 `5057ceb` 编译 `libcdsprpc.dylib`、`x1e-npud`、`x1e-aned`、`x1e-ane-stat`、`live-text`（Apple Clang 21、CLT SDK 27.2），五项 ad-hoc 签名校验、ANE entitlement 检查均通过。上游宿主测试用 UBSan 运行，CDSP 2 项、比较器 30 项、Python 4+4 项通过。旧 fork 当前环境的 `live-text --sample` 等待 30 秒超时，未作上游硬件通过声明。
- **Mac 侧 Metal 插件也已构建**　采用上游锁定 NativeMetal `f884d7e` + 本提交 `v59` 补丁与 NPU frontend、Mesa `85fda3b` + 同一补丁，复用本机同源的 arm64e Mesa 静态产物和 Rust PAC archive（新旧 v59 补丁仅差 PM4 C++，Rust 源树逐文件一致）。在独立目录重新编译 C/C++/ObjC++ 并链接。PAC 检查 `565 blr / 72 br / 0 x30`，arm64e 签名验证通过。
- **Mac 本地已准备可搬运产物**（不进 Git）：当前 fork 的 `build/upstream-npu-5057ceb/`。其中 `cdsp-npu/` 含 5 个主机程序和 `SHA256.macos`；`NativeAdrenoMetalV2.bundle/` 含签名插件，`SHA256.metal` 核对整个可执行及签名资源。Linux 通过 Data 卷只读可获取，不需要再在 Mac 重编这些产物。源代码和机器配置保持分离。

### Linux 侧只完成余下的两个构建与配套部署

1. 在现有 Linux 仓库旁建立 **独立** worktree：`git fetch git@github.com:sqlsec/Snapdragon-Hackintosh.git main:refs/remotes/upstream/main`，`git worktree add --detach ../upstream-npu-5057ceb 5057ceb07ad04c1c72740349e64fd7367c243d57`。以此目录所有源码构建，不把本地 `dev` 的 CDSP/Metal 补丁拷进候选。可复用相同版本的只读 DVM、LLVM、KDK、固件及编译缓存；不得复用已打 fork 补丁的 XNU 源树或 KC。
2. 从本机既有配置中提供 `X1E_MACHINE_ENV`、同一 26C60 vma2 KC 原件（`build/26C60/kc-26C60-vma2.bin`）、同一系统盘的 trustcache（含现存已签名 MenuBarAgent 模块），只留本机。按上游安装说明准备 clean `build/xnu-x1e`、refs、ath12k 与 EFI，`X1E_KC_PROFILE=26C60 bash tools/stage1-kc/build-kc-x1e.sh`。该 profile 生成 Darwin `27.3.0`，必须使用其原版校验器 `verify_26c60.py` 核对。不要使用 fork 当前 Darwin 25.5.0 KC 代替。
3. 在同一候选目录用 Linux Hexagon Clang 执行 `bash tools/cdsp-npu/build.sh`，核对 ELF 两段 LOAD 和 SHA-256，再运行 `bash tools/cdsp-npu/tests/run-host.sh`、`bash tools/cdsp-npu/tests/run-dwconv3-qemu.sh`。将产物与 Mac 端 5 个文件放成一套。参考上游 `docs/zh-CN/npu.md` 的对应 SHA/工具链记录。
4. 部署前梳理现有 Data 侧 NPU 文件、GPU 插件、ANE/NPUD launchd 作业及固件目录。本机 `/usr/local/lib/dsp` 有现成 shell/依赖，但上游 `runtime.sh` 亦要求 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/dsp/`；从本机同源固件重新备齐，参照上游 `runtime.sh` 将同一个 DSP 模块安装到两个路径。完整备份现有六个 runtime 目标、GPU bundle、ANE/NPUD 启动配置、ESP 和 GPT；先确认是否需要替换启动配置和取得用户授权，遵守单卷串行写入、SHA-256 回读和 BootNext。使用同一候选的 KC、trustcache、ADT、GPU 插件、DSP 模块和 RPC 库一次部署，保留原 fork 回退包。禁止改 BootOrder、固件分区或盲目覆盖系统卷。

### 上游实机复现，先做一次功能闭环

- 开机至少等待 60 秒、WindowServer 运行、VPU `st=20 err=0 sysErr=0`，CDSP PAS 为 0。首次通过手动路径只拉起一次 `cdsp_fw=1`、`cdsp_pas=2`，等到 `stage=11 glinkUp=1 rootPdStage=5`，启用 `cdsp_irq=1`、`cdsp_coherent=1`，启动仅一个配套 `x1e-npud`；勿并发运行旧 fork 的 daemon。上游 `boot.sh` / `manage-boot.sh` 可在完全通过并核对本机现有 launchd 作业后启用自动启动。
- 先以 `/usr/local/bin/x1e-ane-stat` 核对 `npud online hmx=1 vtcm=8192`。按上游安装、回退 ANE 脚本和 `live-text` 样张/参考流程做端到端文字识别，比较识别结果并确认 `exec_graph` 增长和 `invErr` 无新增，即完成一次实际 NPU 路径验证。若安装前需要原 Apple 服务参考文本，先生成并人工复核。
- 随后按需用上游匹配的 Metal plugin 验证 `NM_V2_NPU_OFFLOAD=1` 协同及正确性；待实机基线完成再处理 fork 专属 T02 指标和其他改动。本轮目标是复现上游已成功的用户负载，优先以功能正确、实际 NPU graph 执行为准。
- 若候选无法启动或稳定，下一次直接进 Linux 取 iSC 日志，恢复当前 fork 的完整 ESP 与 Data runtime/Metal 备份。没有验证成功前不把候选合并到 `dev` 的驱动代码。
