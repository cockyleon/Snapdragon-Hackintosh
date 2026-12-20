---
id: T03
title: 上游 sqlsec/main (b7eb8dd..5057ceb) 差距评估与精选合入
status: slumber-and-npu-1024-verified-awaiting-idle-soak
priority: P1
env: linux / macos
needs_kc_rebuild: conditional
needs_esp_update: conditional
apfs_volumes: [vol=1]
files_touched:
  - patches/xnu-x1e/series
  - tools/stage1-kc/native-display/X1ECpuMetal.cpp
  - tools/stage1-kc/native-gpu/NativeAdrenoABI.h
  - tools/cdsp-npu/*
  - tools/perf-suite/gpu_microbench.mm
updated: 2026-12-20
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

### Linux 侧原计划（启动前必须执行第 6 节的 iSC 保护）

1. 在现有 Linux 仓库旁建立 **独立** worktree：`git fetch git@github.com:sqlsec/Snapdragon-Hackintosh.git main:refs/remotes/upstream/main`，`git worktree add --detach ../upstream-npu-5057ceb 5057ceb07ad04c1c72740349e64fd7367c243d57`。以此目录所有源码构建，不把本地 `dev` 的 CDSP/Metal 补丁拷进候选。可复用相同版本的只读 DVM、LLVM、KDK、固件及编译缓存；不得复用已打 fork 补丁的 XNU 源树或 KC。
2. 从本机既有配置中提供 `X1E_MACHINE_ENV`、同一 26C60 vma2 KC 原件（`build/26C60/kc-26C60-vma2.bin`）、同一系统盘的 trustcache（含现存已签名 MenuBarAgent 模块），只留本机。按上游安装说明准备 clean `build/xnu-x1e`、refs、ath12k 与 EFI，`X1E_KC_PROFILE=26C60 bash tools/stage1-kc/build-kc-x1e.sh`。该 profile 生成 Darwin `27.3.0`，必须使用其原版校验器 `verify_26c60.py` 核对。不要使用 fork 当前 Darwin 25.5.0 KC 代替。
3. 在同一候选目录用 Linux Hexagon Clang 执行 `bash tools/cdsp-npu/build.sh`，核对 ELF 两段 LOAD 和 SHA-256，再运行 `bash tools/cdsp-npu/tests/run-host.sh`、`bash tools/cdsp-npu/tests/run-dwconv3-qemu.sh`。将产物与 Mac 端 5 个文件放成一套。参考上游 `docs/zh-CN/npu.md` 的对应 SHA/工具链记录。
4. 部署前梳理现有 Data 侧 NPU 文件、GPU 插件、ANE/NPUD launchd 作业及固件目录。本机 `/usr/local/lib/dsp` 有现成 shell/依赖，但上游 `runtime.sh` 亦要求 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/dsp/`；从本机同源固件重新备齐，参照上游 `runtime.sh` 将同一个 DSP 模块安装到两个路径。完整备份现有六个 runtime 目标、GPU bundle、ANE/NPUD 启动配置、ESP 和 GPT；先确认是否需要替换启动配置和取得用户授权，遵守单卷串行写入、SHA-256 回读和 BootNext。使用同一候选的 KC、trustcache、ADT、GPU 插件、DSP 模块和 RPC 库一次部署，保留原 fork 回退包。禁止改 BootOrder、固件分区或盲目覆盖系统卷。

### 上游实机复现，先做一次功能闭环

- 开机至少等待 60 秒、WindowServer 运行、VPU `st=20 err=0 sysErr=0`，CDSP PAS 为 0。首次通过手动路径只拉起一次 `cdsp_fw=1`、`cdsp_pas=2`，等到 `stage=11 glinkUp=1 rootPdStage=5`，启用 `cdsp_irq=1`、`cdsp_coherent=1`，启动仅一个配套 `x1e-npud`；勿并发运行旧 fork 的 daemon。上游 `boot.sh` / `manage-boot.sh` 可在完全通过并核对本机现有 launchd 作业后启用自动启动。
- 先以 `/usr/local/bin/x1e-ane-stat` 核对 `npud online hmx=1 vtcm=8192`。按上游安装、回退 ANE 脚本和 `live-text` 样张/参考流程做端到端文字识别，比较识别结果并确认 `exec_graph` 增长和 `invErr` 无新增，即完成一次实际 NPU 路径验证。若安装前需要原 Apple 服务参考文本，先生成并人工复核。
- 随后按需用上游匹配的 Metal plugin 验证 `NM_V2_NPU_OFFLOAD=1` 协同及正确性；待实机基线完成再处理 fork 专属 T02 指标和其他改动。本轮目标是复现上游已成功的用户负载，优先以功能正确、实际 NPU graph 执行为准。
- 若候选无法启动或稳定，下一次直接进 Linux 取 iSC 日志，恢复当前 fork 的完整 ESP 与 Data runtime/Metal 备份。没有验证成功前不把候选合并到 `dev` 的驱动代码。

## 6. 2026-12-19 第十九轮 Linux 离线构建与 iSC 布局核对

**不要在这台 Yoga 上启动未调整的上游 KC。** 上游 `X1ENVMeBlock.cpp` 在初始化时就会刷出整个 512 KiB 日志环。按本机 iSC 末尾 1 MiB 的起始扇区算，写入范围为 +0…+1023，和 fork 的两份 NVRAM 及保留空间（+960…+1023）重叠。已通过 Linux 块设备布局核对日志起点，未做破坏性写入试验。

- **构建实测**　独立检出 `5057ceb`，用 DVM `2681bf7` 的干净源码及上游 43 个补丁构建。解压本机 27.3 vma2 原件并通过构建脚本的 SHA-256 检查。沿用本机 26C60 桌面 trustcache，使用本机配置和通过哈希检查的相机表。重新准备 Ath12kWifi `61c3fac`，编译 128/128 个单元。独立构建上游 EFI（mu_basecore `20fa8d2`）。
- **唯一源码调整**　保留原版作为离线对照。独立检出目录中仅将 `tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp` 的 `kLogRingTotalBytes` 改为 `480 * 1024` 并静态断言 512 字节对齐且不超过 960 个扇区。在同一 `X1E_KC_PROFILE=26C60` 下用 `KC_ONLY=1` 重链。反汇编确认 `flush_klog` 使用 `0x78000` 字节。该保护只保留原有数据，不提供 fork 的 NVRAM 持久化功能。取日志沿用 dev 的 960 扇区读取脚本。
- **对照实测**　两版均通过原版 `verify_26c60.py`，Darwin/KPI 27.3.0，108 个 fileset 成员，444 个区段无重叠，94 个 Apple kext 与原件匹配，trustcache 含 4 个 v2 模块、18,807 项。对比 54 个原生对象，仅 `X1ENVMeBlock.o` 不同。ADT 仅 `/chosen/random-seed` 不同，trustcache 和 gpuaddon 逐字节相同。
- **DSP 实测**　Clang 23.1.5 构建 Hexagon v73 模块，两个 LOAD 区段不重叠。ASan/UBSan 宿主 CDSP 2 项、输出比较 30 项、Python 4+4 项及 QEMU 11.1.3 卷积 103 项通过。产物摘要与上游记录的 Clang 23.1.7 版本不同，尚未验证实机装载。
- **候选菜单**　保留本机三系统菜单和 Linux、Windows 回退项，唯一的 `macOS 27` 项使用上游默认原生 GPU 参数，979/1023 字节。不要直接覆盖为上游多项菜单。

| Linux 产物 | SHA-256 |
| --- | --- |
| 原始 KC，仅离线对照，禁止部署 | `2c309287014e420226098693c4e305496e1dd7d5013e0103a5834072d775dccf` |
| 480 KiB 日志环 KC | `7127c7bd54f30132c6a7b5e0c8dc45e984dc3e05dc9f196766b09af058d8c9bc` |
| DSP 模块 | `c7d72ca05562cdf4e67e3a8fc02bd5551c1805b13513d976c403dfa9e09fc66f` |

### 第十九轮部署与验收入口

- **部署实测**　Data 卷原有 5 个 Mac 产物和 Metal bundle 的 3 个文件与本机签名阶段清单一致。保留已用的 83ED 固件及其 shell、C++ 依赖，补齐 Data 卷固件目录下缺少的 `dsp/`。两份 DSP 模块、RPC 库、npud、aned、统计工具与整套 Metal bundle 已回读核对。未变更 launchd 作业、Apple ANE 服务或固件分区。
- **引导实测**　保留机器现有支持三系统的 UniXNU 菜单程序，使用上游 DarwinBoot、480 KiB 日志环 KC、同次 ADT、trustcache 与 gpuaddon。回读核对 979 字节的默认参数和原有 Linux、Windows 项。没有改动 BootOrder。
- **备份**　Linux 仓库 `build/esp-backup/pre-t03-5057ceb-*` 内有 GPT、ESP 整盘镜像、原 UniXNU 目录、Data 文件与缺失标记。Mac 原有运行库和插件另保留同路径的 `.before-t03` 备份。回退须同时恢复 ESP 与 Data，原先不存在的统计程序和新增固件目录需移出运行路径。不能只换 KC。
- **待实测**　首次启动后在 Mac 项目根目录执行下列命令，脚本会核对系统、签名和文件，等待 60 秒并二次检查 VPU。只在 PAS=0、无旧服务和无活动会话时执行上游启动脚本，最后在前台运行 npud。外层脚本只做过 9 个模拟场景测试。

```bash
cd build/upstream-npu-5057ceb/verify
sudo bash start.sh
```

另开终端执行 `/usr/local/bin/x1e-ane-stat`，确认 online、hmx=1、vtcm=8192KB。异常即停，保留统计，勿重复启动。如黑屏或复位，下次直接进入 Linux 取 iSC 日志。通过后在同一 verify 目录内按第 5 节及上游 npu.md 执行实况文本对照。该目录含原版样张工具、measure.py、ANE 安装及回退脚本。切换 ANE 会改变系统服务，须先取得可用的对照文本并确认服务状态，关闭 npud 或重启前恢复 Apple 服务。本轮没有上机启动、实况文本或 graph 增量结论。


## 7. 2026-12-19 第十九轮 macOS 实机验收（`1508ff7` / 5057ceb 候选）

**结论：候选 26C60 内核首启、桌面、VPU、Metal 专项及 CDSP 传输均通过。NPU 尚未通过，独立探针确认上游缺少本机固件加载器要求的 `apps_mem` 反向 RPC。**

### 实机结果

| 项目 | 结果 |
| --- | --- |
| 26C60 首启 | 19:20:42 启动，Darwin 27.3.0，KC 编译时间 18:57:18；截至 20:06 启动时间未改变。VPU `st=20 err=0 sysErr=0` |
| 文件完整性 | 12 项验收清单 SHA-256 全通过；4 个已安装 host 程序逐字节匹配且签名通过；两份 DSP 文件及已安装 Metal 可执行与候选产物匹配，Metal bundle 签名通过 |
| Metal 分层路由 | 两个 32 层目标各 32,768 个体素，均 0 错误体素 / 0 错误层 |
| Metal 提交 | `--require-submit` 8/8，`gate_timeouts=0 errors=0`，累计 0.632 ms |
| IOSurface 回调顺序 | `--require-visible` 90/90 scheduled + 90/90 completed，`stale=0 order_errors=0` |
| Metal 21 项像素 | 同一份图标输入两轮 21/21 逐字节一致，16 个图标内部逐字节匹配其输入。初轮对旧 fork 结果 19/21，差异分别为第 13 项图标输入（18 像素）及第 17 项新增明确的初始化底色。单独检查第 17 项左 8192 像素全部为 RGBA `(40,160,220,255)`、右 8192 像素全部为 `(64,128,191,255)`，与新版探针规定一致。本轮无 M1 golden 对照。 |
| CDSP PAS / IRQ / coherent | 上游延时启动守卫成功，`readyMs=55`，`stage=11 glinkUp=1 rootPdStage=5`；IRQ 和 coherent 均成功由 0 置 1，无 `invErr/invTo` 新增 |
| npud / HMX | **失败**。npud 打开 User PD 后加载 DSP skeleton 报 `mmap hdrs failed (0x1000 B) at 0x0`，`DSP init failed (-2)`；未生成服务套接字，未达到 HMX_READY。 |
| Live Text | 上游样张可正常生成；原 Apple 服务识别返回 `No text`，另用 Vision CPU-only 请求返回 `e5rt ... failed (13)`。因此没有可用的 Apple 参考文本。npud 失败后未切换 ANE 服务，未执行 NPU Live Text 或 Metal NPU 协同基准。 |

### 独立诊断（实测）

首次服务已退出，未再次启动 PAS 或重复启动 npud。确认 `activeNpu=0 cbMask=0x1` 后，用配套库、`X1E_NPU_DAEMON=0 X1E_NPU_DEBUG=1` 只打开一次 User PD 并进行 module_open：

```text
session_open rc=0
perf_vote rc=0
h=0 m=0 rc=0x0 path=apps_std
h=1 m=19 rc=0x0 path=libx1e_npu_skel.so
h=0 m=0 rc=0x5 path=apps_mem
module_open rc=-2147482618 (0x80000406) handle=0
error="mmap hdrs failed (0x1000 B) at 0x0"
next2 exit rc=0x8000040d running=0
session_closed
```

最终 `tx=24 rx=23 invOk=23 invErr=0 invTo=0 activeNpu=0 cbMask=0x1 rootPdStage=5`，PAS `class=OK crash=""`，VPU 仍 Ready；临时 IRQ/coherent 开关已恢复为 0，未残留 npud/x1e-aned，原 `com.apple.aned` 仍运行。系统仍使用该已启动的候选编译版本。

### 与历史修复的核对及下轮移植要求

- **实测**　本机两份 DSP 模块摘要均为 `c7d72ca05562cdf4e67e3a8fc02bd5551c1805b13513d976c403dfa9e09fc66f`。两个 LOAD 段为 `off/vaddr=0x0`、`0x26000`，实际 `p_align=0x10000`。旧 fork 已验收模块及本机同源 `fastrpc_shell_unsigned_3` 的 LOAD 对齐均为 `0x1000`；安装的两份 shell、libc++、libc++abi 摘要逐项一致。
- **源码核对**　`5057ceb` 中 `X1EFastRpcCore.c` 的 `remotectl_open` 只接受 `apps_std`，其 `X1E_FRPC_AEE_EUNSUPPORTED` 返回值为 `0x5`；对应 `X1EFastRpcCore.h`、`libcdsprpc.c` 及 `X1ECdspService.cpp` 缺少 `apps_mem` 回调与 MEM_MAP/MEM_UNMAP 分发。此次现场与 2026-12-18 第十一轮原始缺陷相同（见 `docs-dev/archive/VERIFY-DEV-20261215-1219.md`），fork 的 `74a2e60` 曾修通，`a1625f6` 又补充映射与清理的并发修复。
- **推断**　优先在上游候选的独立工作树移植 `74a2e60` 中的 CDSP/FastRPC `apps_mem` 子改动，并针对 `a1625f6` 的映射生命周期修改检查兼容性。保留上游 Metal、NPU graph、IRQ/coherent 及启动守卫，保留现有 480 KiB iSC 保护。不能整文件套用旧 fork 驱动；上游 `X1ECdspMethodSurfaceRW=10`，而 fork 的 `MemMap=10` / `MemUnmap=11`，应保留 `SurfaceRW=10`，将迁入的 MemMap/Unmap 分配至未占用的 11/12，并同步 kernel 与 userland 的 ABI/调用和测试。
- **下一轮构建**　在上游 `tools/cdsp-npu/build.sh` 的 Hexagon link 增加 `-Wl,-z,max-page-size=0x1000`，用 `llvm-readelf -lW` 明确断言两个 LOAD 的 Align 均为 `0x1000`，RX/RW 不重叠。此次取证已确认 `apps_mem` 缺失是直接阻塞，LOAD 对齐为另一项回归，待配套重建实测。KC、`libcdsprpc.dylib`（同一 selector ABI）和 DSP 模块必须成套更新；其他候选文件可在摘要相同情况下复用。运行 `test_apps_mem_reverse_rpc`（包括 32/64 位 map/unmap 及 unsupported 分支）、原版宿主和 QEMU 测试，随后回读核对。
- **下一轮验收顺序**　干净启动并通过 60 秒 VPU 守卫；独立 User PD 先确认 `apps_mem` open 返回 0、map/unmap 成功、`module_open` 返回非零 handle 并回收；启动唯一 npud，核对 HMX、8 MiB VTCM 和 graph 正确性，复测此前 0.5 s / 15 s 空闲恢复。通过后再进行 ANE 服务切换和 Live Text。Apple 服务独立参考本轮无法取得，可先按样张生成器明文逐行核对，再以通过的 transcript 作为重复性基准，记录参考方式差异。原 fork T02 SIGKILL / W8A8 仍待验。


### 追加实查：X1EHud 性能档位显示「自定」

- **实测**　当前候选仍运行 26C60 / 27.3.0。用户菜单栏 X1EHud 是原 fork 的 12 月 17 日构建，`lastProfile=smooth`（流畅均衡），未开启开机恢复上次档位。HUD 每次按实时 GPU sysctl 匹配五套固定档位，均不匹配即标记「自定」。
- **实测**　候选启动参数沿用 `5057ceb` 默认原生 GPU 菜单，显式 `preempt=3`、`cpufreq=3`、`slumber=0`、`swap=6`、`anim=10`；上游 `gpuDcvsThread` 初始化 `target=50`。当前值与之完全一致。旧 fork 默认及上次手选档位见下表。

| 参数 | fork 默认静音均衡 | HUD 上次选中流畅均衡 | 当前上游候选 |
| --- | ---: | ---: | ---: |
| GPU preempt | 1 | 1 | 3 |
| GPU slumber | 1 | 0 | 0 |
| GPU DCVS target (%) | 35 | 25 | 50 |
| GPU anim opp | 7 | 9 | 10 |
| GPU swap opp | 5 | 7 | 6 |
| GPU opp lock | 0 | 0 | 0 |
| CPU governor（独立设置） | 4 | — | 3 |

- **实测与源码核对**　候选缺少 `debug.x1e_gpu_xring_sync` sysctl，而 fork 中存在；候选 CPU gov setter 只接受 0…3，fork 的 4（schedutil+TSENS）未移植。HUD 档位匹配本身不依赖 CPU gov 或 xring_sync，但所有五个档位均要求 `preempt=1`，因此当前必显示「自定」；直接选档仅能写入当前驱动确有的 sysctl，旧 HUD 忽略 apply 的失败结果。旧 fork 已有 preempt=3 下 Electron 闪烁实测记录。
- **推断 / 下轮**　NPU 复验候选若需保持用户原先的日常性能/温控体验，需复核或移植原 fork 的 GPU/CPU 调频默认值、gov=4、跨环同步及相关驱动实现，并与上游 ABI 兼容；只重写启动参数无法恢复缺失的内核功能。本次为只读排查，实时参数、HUD 偏好及 ESP 均未修改。

- **用户决定（2026-12-19，已于 2026-12-20 变更为恢复）**　12 月 19 日曾暂时接受上游原生 GPU/CPU 默认性能配置（`preempt=3`）；**2026-12-20 实机复现 Antigravity（Electron 应用）再次闪烁**，用户明确要求恢复 `dev` 的零闪烁 GPU/CPU 调频配置（`preempt=1`、`debug.x1e_gpu_xring_sync`、静音均衡/流畅均衡默认档位、`gov=4` 及 `X1EHud` 档位完整匹配）。已更新至第 14 节 Linux 侧统一 `dev` KC 合并清单。


## 8. 2026-12-19 第二十轮 Linux 复核与独立候选（未部署）

**现场与停测范围**　从 macOS 的 dev 快进至 `ea32063`，保留第 7 节及 HUD 记录。只读复核原验收清单 12/12。上次 macOS 的 iSC 环已回卷，末尾为正常重启流程，当前保留片段中未找到 CDSP 故障现场。诊断依据为第 7 节实机反向 RPC 记录和本轮同请求对照。现场能打开 User PD 并读取 skel，随后 `apps_mem` open 报 0x5，加载 ELF 头失败，npud 返回 -2。没有进程被强杀的证据。未到 HMX、实况文本或 T02 强杀 / W8A8 验收。

**改动**　在 `t03/5057ceb-isc-480k` 分支的 `2ee9c93` 上移植 `74a2e60` 和 `a1625f6` 的相关部分（源码树 `dea44f69716f`）。保留上游 IRQ、coherent、Metal、启动守卫、性能参数和 480 KiB 日志环。dev 驱动保持原状。

- 内核和 libcdsprpc 共享 ABI v2。保留 SurfaceRW=10，新增 MemMap=11、MemUnmap=12。新库直连时在创建 User PD 前拒绝不匹配的内核。只为 User PD 加载器创建专属映射，串行化页表变更，按归属唤醒挂起的 RPC，解映射失败保留记录。超时退出时由尚在运行的监听线程回收会话。
- **离线实测**　对原版与候选发送相同 remotectl_open 请求，原版 `rc=0x5 handle=0 dlret=5`，候选注册模拟回调后 `rc=0 handle=2 dlret=0`。句柄 2 指 apps_mem，DSP 模块句柄仍待真机验证。ASan/UBSan 宿主 3 项通过，含 32/64 位映射与解映射、无回调、无效参数和短回复缓冲。另用抽取的关闭逻辑模拟 200 次正常退出和 1 次超过 3 秒的延迟退出，均只回收一次。输出比较 30 项、Python 4+4 项通过，Hexagon QEMU DWConv3 结果 PASS。
- **离线实测**　26C60 KC_ONLY 重链及原版校验通过，Darwin 27.3.0，108 成员，444 区段无重叠，94 Apple kext 匹配。对照上轮 54 个对象，5 个变化限于 CDSP 和共享 FastRPC 的 GopDisplay，NVMe 对象、trustcache、gpuaddon 及菜单不变。Hexagon 两个 LOAD 均为 0x1000，RX / RW 不重叠。此前 0x10000 对齐是否独立导致失败尚未验证。Linux 使用本机 macOS 26.1 SDK 与 ld64.lld 交叉链接 arm64 库，37 个导出符号与上机库一致，含 ad hoc 签名，未在 Mac 上做 codesign 或装载验证。
- **产物**　独立工作树的 `build/SHA256.linux` 10 项核对通过。上轮 9 项已保留在 `build/pre-apps-mem/` 并校验。候选 SHA-256 如下。

| 文件 | SHA-256 |
| --- | --- |
| kc-x1e.macho | `fad527c8a6de995524351569731212125b0b8dce4fc576b5efd0874d1004bb68` |
| libcdsprpc.dylib | `1e12422b1ee0d83908efa65fccb9b217c7bd132d785646a1e95a5ceba9cfb016` |
| libx1e_npu_skel.so | `fe477e3f237a7c1a31df681bf707f70e4b6e983829a00a09e5792b0352b06832` |

**待验证**　当前 ESP、运行库、两份 DSP、旧 verify 套件和 ANE 服务均保持第十九轮状态。后续取得部署确认、备份并核对签名后，需成套部署 KC 和配套文件、ABI v2 库及两份 DSP，更新独立验收清单。旧 start.sh 会直接启动 npud，不能代替首次独立模块检查。干净启动先过 60 秒 VPU 守卫，只启动一次 PAS，确认 apps_mem、map/unmap、非零 module_open 句柄和关闭回收，再启动单个 npud，核对 hmx=1、vtcm=8192、空闲恢复、graph 及实况文本。任一步失败即停，保留首错与统计。

## 9. 2026-12-19 第二十轮部署（候选 `69c2099`，dev 文档基线 `7e10d92`）

**Linux 实测**　先比对第十九轮启动文件、运行库、两份 skel、Metal 及两端记录。已在 Linux 仓库 `build/esp-backup/pre-t03-abi2-*` 留存 GPT、ESP 镜像、UniXNU、Data 原文件、三份文档和摘要。ESP 仅更换第 8 节的 KC 和同次 ADT，未改菜单、DarwinBoot、trustcache、gpuaddon、BootOrder 或 BootNext。唯一 macOS 27 条目为 979/1023 字节，保留 Linux 和 Windows 回退。Data 仅替换 libcdsprpc.dylib 和两处 libx1e_npu_skel.so，保留原件为同路径 .before-abi2。已核对两端安装文件并重新只读挂载 Data 回读。未切换 ANE 服务或新增自动启动作业。

**验收准备**　新入口 `verify-v2` 与旧 `verify` 分开保存。Linux 交叉构建的 module-check 和 ABI v2 库分别通过 9 页、22 页 ad hoc CodeDirectory 摘要检查。外层脚本 15 个模拟场景通过。Mac 上的 codesign、动态装载和 CDSP 硬件调用仍待实测。首次进入 macOS 后，在 Mac 项目根目录运行：

```bash
cd build/upstream-npu-5057ceb/verify-v2
sudo bash start.sh
```

脚本检查签名与内容，等待 60 秒并二次确认 VPU，就绪后只尝试一次 PAS。先用独立 User PD 打开并关闭模块，确认 apps_mem、映射、解映射和回收，要求 activeNpu=0、cbMask=0x1 且无调用错误、超时，随后才在前台启动唯一 npud。另开终端执行 `/usr/local/bin/x1e-ane-stat`，核对 online、hmx=1、vtcm=8192。失败保留首次报错、Module log 路径及 stats，本次启动不要重复写 PAS 或再跑旧脚本。如黑屏或复位，下一次直接进 Linux 取 iSC 日志。回退需配套恢复上轮 KC、ADT、库和两份 DSP，不得单换内核。此轮未重启，未验证 HMX、空闲恢复或实况文本。


## 10. 2026-12-19 第二十轮 macOS 实机验收（ABI v2 / `69c2099`）

**结论（实测）**　上轮 `apps_mem` 加载故障已消除，NPU HMX 和 graph 空闲恢复均通过。第 10 节记录初测。第 11 节复核发现原图缺失像素，完整样张识别通过；退出异常已在 macOS 管理员启动环境复现信号屏蔽，仍待受控退出实测。

| 项目 | 实机结果 |
| --- | --- |
| 26C60 启动 / VPU | 23:18:11 启动，Darwin 27.3.0，至 23:31 未重启；VPU 一直 `st=20 err=0 sysErr=0`。 |
| 完整性 / 签名 | verify-v2 8/8 SHA-256 通过，4 项安装的 host 可执行/库逐字节匹配且签名通过；两份 DSP 模块摘要匹配；module-check 与 Metal 签名通过。DSP 两个 LOAD 的 `p_align=0x1000`，RX/RW 不重叠。 |
| CDSP / IRQ / coherent | 单次 PAS 启动 `readyMs=53`，`stage=11 glinkUp=1 rootPdStage=5 class=OK`；IRQ、coherent 均成功。 |
| 独立 User PD | `get_info rc=0 abi=2 ready=1 glink=1`；`apps_mem` open 返回 0；2 次 map（0x1000 / 0x3f000）及 2 次 unmap 均 `kr=0 dsp=0`；`module_open rc=0 handle=32154416`，`module_close rc=0`、`session_closed`；回收后 `tx=31 rx=30 invOk=30 invErr=0 invTo=0 activeNpu=0 cbMask=0x1`。 |
| HMX / npud | 单一进程 READY，arch=0x73、HVX=1024、HMX flags=0x3、hmx=1、1400 MHz、VTCM=8192 KB。 |
| NPU graph | 强制 daemon 路径 64×64 FP16 GEMM，分别等待 0/500/1000/15000 ms 后执行，4 次均 rc=0、4096/4096 元素正确、max_err=0；主机端耗时 0.246/0.263/0.249/0.796 ms。daemon `exec_graph=4 err=0 activeBufs=0`。此前 500 ms 后超时在此候选此负载未复现。 |
| Live Text | **原图残缺，本次精度判定作废。** 首次切换 ANE 服务后返回 No text，mediaanalysisd 有 XPC 4099、E5RT compile 11；依上游手册一次 kickstart 后识别返回 rc=0、11957.108 ms，但六行明文仅输出两行残缺文本（`A103`、`才电脑和充电器`）。实际 `exec_graph` 4→10、prepack 0→20、x1e-aned invokes=26 errs=0、bridge compile_ok=7 eval_ok=5 eval_err=0。 |
| npud 正常退出 | **未通过。** 临时 ANE 服务退出后向同一 daemon 发送 SIGTERM，等待 25 秒未退出；再采样并发送 SIGINT，等待 15 秒仍在线。未强杀。 |

### Live Text 诊断及下一轮复现

- **实测**　首次 mediaanalysisd 沿用已失效旧 Apple ANE XPC 连接；重启 gui mediaanalysisd 后 x1e-aned 收到请求，NPU 确有 graph 增量，不能将识别缺字归为未调用 NPU。上游样张明文 6 行、Apple 原生独立基准上一轮不可用；本轮按同一个样张及明文判断准确性，未运行正式 30 次计时。
- **实测**　gate `x1e_fd27f07bc736f581` 为 `DEMOTED_CPU`，cos=0.9924220，mismatch out=5 idx=57883 max_abs=0.010826 rel_l2=0.149319 norm_ratio=0.9076。识别 Espresso `esp_38ca3eabefa0ecea#w250` 为 `PROBING`，pass_cnt=1，cos=0.9999996、max_abs=0.01172、rel_l2=0.00098、copyB=0；两个 `main_ane_384` gate 为 PROBING（pass_cnt=2/1，cos=0.9999999）。未观察到相应 `PROMOTED_NPU`。相关 gate 状态保存在本机 `/var/db/x1e-ane/gate_status.tsv`。
- **推断 / 待验**　先以同一图像核对检测组件、CPU 回退路径的正确性及各模型 gate，与上游对应模型的输入/输出约定做对照；再定位缺行与错字。不得仅凭 graph 增量或高余弦认定整图识别通过，勿降低精度门限掩盖问题。此前 Apple 原生服务也不能提供可信基准，因此尚未证明缺字直接由 ABI v2 或某个 gate 引发。

### 退出异常和最终系统状态

- **实测**　回退脚本第一次在 `bootout` 后立即 `print` 时 x1e-aned 尚在退出，二次核对已卸载后回退成功。Apple `com.apple.aned`、`com.apple.aneuserd` 均已恢复启用并运行，临时 `/Library/LaunchDaemons/com.x1e.aned.plist` 已删除；无 npud 自动启动作业。媒体分析服务已重新启动。gate/诊断记录留在本机。
- **实测**　npud 发送 SIGTERM 后仍在线，2 秒 sample 中主线程在 `poll`（1731/1732 样本），DSP worker 在 `__psynch_cvwait`，UserPD listener 在 `userpd_listener_main → invoke_direct_raw → IOConnectCallStructMethod → mach_msg2_trap`（1732/1732）。随后的 SIGINT 亦未退出；`ps -M` 显示 listener 线程 U。此时 `activeNpu=0 cbMask=0x3 activeBufs=0`，`invErr=0`，PAS 仍 OK；`invTo` 周期增加与上游 libcdsprpc 的 2500 ms listener idle poll 注释和当前计数速率相符，4 次 graph 无调用超时。未证实 SIGTERM/SIGINT 的具体投递障碍。投递诊断见第 11 节。
- **实测**　最终同一 npud 进程仍在线，为保护未退出的 listener，当前开机周期 IRQ / coherent 保持 1。未重复 PAS、未 SIGKILL、未强制重启。系统启动时间未变，VPU Ready，GPU preempt=3、CPU gov=3 符合此前用户决定。下一轮在干净启动验证 graceful shutdown。Metal NPU 协同及 T02 SIGKILL / W8A8 仍待测。


## 11. 2026-12-19 同次开机复核（更正第 10 节）

**实测结论**　同一 ABI v2 内核、DSP、npud 和识别程序下，补齐样张像素后六行均正确，38 次重复识别逐字节一致。旧样张漏行的直接原因是输入损坏。退出信号在本机测试启动环境会被屏蔽。优先在 macOS 修正测试启动方式并复验退出。

### 样张及识别结果

- **实测**　原 PNG（SHA-256 `cbf79e424593a793750a231ed4f697085d54043121e2755aa0c740441ee3fe44`）前四行每行抽样 17,000 个像素全部透明，末两行斜向缺损。用原 `live-text --sample` 的 NSImage.lockFocus 路径再生成三次，三份均有大片透明区域。具体图形管线故障点待查。
- **实测**　用不透明 sRGB 位图 CGContext 重绘，保持 2800×1520、相同明文、坐标、字号及比例，目视确认六行完整。新图 SHA-256 `e7d2878272fa8afb627ae5b5aac92d47e7d438c8028b681a8fd887a16bd4fbb1`。原 Apple 服务对完整图返回 No text。临时启用 x1e-aned 并刷新 mediaanalysisd 后，首份转录逐行去除空白与六行明文完全一致。参考转录 SHA-256 `d277133875187c202a0e352f7e09b1efce18ff823a424d24d977f65d739bdbb2`。之后同一服务再次依次读旧图和新图，分别逐字节复现原两段残文和完整六行。
- **实测**　上游 measure.py live 用复核后的转录作重复性参考。3 次预热、30 次热态、5 次新进程全部通过逐字节比较。热态中位 1167.28 ms、p95 1224.29 ms，新进程中位 1421.45 ms。期间同一 npud 的 exec_graph 从 14 增至 166，调用错误 0。4 条 gate 进入 PROMOTED_NPU，包括 Espresso w450；原先 DEMOTED_CPU 的模型仍有 CPU 回退。结果适用于本张图及混合执行路径，未采用 Apple 独立基准。

### 退出信号

- **实测**　同一信号探针在普通 shell 中 mask=0，SIGTERM 直接进入 handler。通过本次测试所用的 osascript 管理员方式启动 bash，再用后台子进程及 bash exec 两条路径，均继承 `mask=0xfbf6e027`，SIGINT、SIGTERM 被屏蔽。注册 handler 后发 SIGTERM 得 `handled=0 pending=0x4000`，只解除这两个信号的屏蔽后立即 `handled=15`。
- **源码及推断**　实际 npud 的 caught=0x4002，两个 handler 已注册。5057ceb 的 main 注册 handler 后直接创建工作线程，没有显式解除这两个信号的屏蔽。Darwin extern_proc.p_sigmask 已废弃，ps 显示 0 无法排除此因。启动环境可以解释主线程持续 poll，当前进程的实际线程掩码未直接测量。下一次从干净启动在普通终端按第 9 节启动，或在创建线程前用 pthread_sigmask(SIG_UNBLOCK) 只解除 SIGINT/SIGTERM，核对 TERM 后进程、socket 和 cbMask 的回收情况。
- **收尾实测**　仅复用原 npud，PAS 未重试。回退时等待临时服务真正卸载再恢复，两个 Apple 服务及 mediaanalysisd 均运行，临时 plist 已移除。npud 仍在线，activeBufs=0，IRQ/coherent 仍为 1。未强杀、未重启。

## 12. 2026-12-19 冷启动复验与 Metal 同步调用死锁（69c2099）

**实测**　macOS 27.3（26C60）干净启动，ABI v2 候选文件校验通过。PAS 仅启动一次，readyMs=54，stage=11，rootPdStage=5。VPU st=20、err=0、sysErr=0。apps_mem 映射和释放两次通过。HMX 1400 MHz，VTCM 8192 KiB。

- **退出**　在管理员启动器中于 Popen 前对 SIGINT、SIGTERM 执行 pthread_sigmask(SIG_UNBLOCK)，启动后还原父进程掩码。原 npud 二进制运行 250 秒，收到 SIGTERM 后 122.65 ms 以 0 退出。退出前 active_bufs=0，共 227 次调用，其中 207 次 graph、20 次 prepack，调用错误为 0。退出后 socket 消失，activeNpu=0，cbMask 从 0x3 回到 0x1。已把 IRQ 和 coherent 恢复为 0。此结果验证了启动器修正，未改动 Linux 内核或 DSP。
- **Live Text**　使用第 11 节完整六行样张与参考转录。3 次预热、30 次热态、5 次新进程合计 38/38 逐字节一致。热态中位 1126.27 ms、p95 1208.19 ms，新进程中位 1366.06 ms。增加 152 次 graph、20 次 prepack，仍有 CPU 回退。已恢复 Apple aned、aneuserd 和 mediaanalysisd，临时 plist 已移除，未设置自启。
- **Metal 原版**　仅在测试进程启用 NM_V2_NPU_OFFLOAD。默认和 4× MSAA 两组开关对照各 21/21 像素零差异，未使用独立 M1 参考图。32×32×64 六层 1×1 卷积在 GPU 上同步运行 8/8 通过，启用卸载后同步首轮卡住，npud 的 graph 计数未增加。直接调用异步接口并等待完成可运行，32×32×256 二十四层用例可选中 NPU。GPU reset=0。
- **定位**　原版插件 446/446 采样及隔离原版 445/445 采样均显示同步 hook 调用系统实现，系统在同一线程进入异步 hook 并阻塞于 mutex::lock。对照 5057ceb 的 X1EMpsGraphNpuCompiler.hpp，try_run_mpsgraph_npu 持有 rec->mu 时调用 origCall，重入后再次请求同一把锁。终止卡住的测试客户端后缓冲已回收。
- **隔离验证**　[补丁](03-metal-npu-reentry.patch)仅针对 5057ceb 的 X1ENpuOffload.hpp，用线程局部作用域保存同步图。相同线程、相同图重入异步入口时直接调用原始异步实现。隔离进程内关闭已安装插件的卸载，使用独立类名和开关加载测试代码。六层同步 8/8，验证后自动选 GPU。二十四层同步和异步各 3 个新进程，每进程 8 轮，共 48/48，每轮 262144 个元素与 CPU 期望逐一相等，全部六个进程自动选中 NPU。合计 56 轮，44 次 NPU graph。用例仅覆盖通道置换卷积及等待完成的异步调用。

### 下一步（macOS）

对独立 5057ceb 源码执行 git apply --check 已通过。复用同版 Rust 与 Mesa 静态库，本机已重建 arm64e 插件并通过 codesign --verify --strict。候选在 build/upstream-npu-5057ceb/metal-reentry/NativeAdrenoMetalV2.bundle，主程序 SHA-256 为 55652b94a8f0fd171aa0c118982756e5465c456db5f3953e8b88c414809d8dcb。系统仍使用原版。完整候选尚待实际装载验证，暂不全局启用卸载。

[回归程序](03-metal-npu-regression.m)使用 clang -O2 -fobjc-arc 并链接 Foundation、Metal、MetalPerformanceShadersGraph。候选装载后，在 npud 已就绪时，仅对测试进程设置 X1E_NPU_DAEMON=1、NM_V2_NPU_OFFLOAD=1、NM_V2_NPU_VERIFY=1、X1E_NPU_OFFLOAD_STATS=1。同步设 TEST_SYNC=1，异步须取消该变量。分别传入参数 32 64 6 和 32 256 24，限制单进程运行时间，核对每轮 errors=0、路由日志、实际 graph 增量和缓冲回收。T02 强制终止及 W8A8 仍未验证。

## 13. 2026-12-20 完整候选 Metal 插件真机回归（`55652b94` / 未替换系统文件）

**结论（实测）**　在未改动 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（原版 `130716d5...` 保持不变）的前提下，通过 `sandbox-exec` 屏蔽系统原版读取并由测试进程显式加载候选插件 `build/upstream-npu-5057ceb/metal-reentry/NativeAdrenoMetalV2.bundle`（主程序 SHA-256 `55652b94a8f0fd171aa0c118982756e5465c456db5f3953e8b88c414809d8dcb`，`codesign --verify --strict` 通过），复用同次开机（`23:42:11`）已就绪的 CDSP PAS（`stage=11`）启动唯一临时 `x1e-npud`，完成同步、异步、回调、交替调用与像素回归，全部通过；`npud` 正常退出并干净回收资源。

- **隔离加载校验（实测）**　全部 35 次测试进程（24 次主回归 + 7 次扩展边界 + 4 次像素回归）在入口与退出均校验 dyld 已加载镜像列表，确认仅加载候选插件（`imgs=2`、`queue image verified`、无 Objective-C 重名类警告）。
- **像素回归（实测）**　默认采样与 4× MSAA（`NATIVE_METAL_SINGLE_SAMPLE=0`）各在 `NM_V2_NPU_OFFLOAD=0/1` 下复跑 21 项像素测试，4 组均与原版基线 **21/21 逐字节一致**（共 84/84，未使用独立 M1 参考图）。
- **MPSGraph 主回归（实测，24 进程 × 8 轮 = 192 轮，0 死锁、0 误差）**：
  - `offload=0` 基线（sync/async × 6/24 层共 4 进程）：均 `rc=0`、8/8 `errors=0`、`exec_graph` 增量 `0`。
  - `offload=1` 6 层（32×32×64，sync 5 进程 + async 5 进程）：10 进程均 `rc=0`、8/8 `errors=0`、`VERIFY -> PASS`（`cos=1.000000 max_abs=0 nan=0`）；sync 1/5 路由 NPU、4/5 路由 GPU（`gpu_warm` 中位 `0.60 ms`、`npu_warm` `0.68 ms`）；async 0/5 路由 NPU、5/5 路由 GPU（`0.49 ms` vs `0.69 ms`）。
  - `offload=1` 24 层（32×32×256，sync 5 进程 + async 5 进程）：10 进程均 `rc=0`、8/8 `errors=0`、`VERIFY -> PASS`；sync **4/5 路由 NPU**（1.70×–1.75×，7 次 NPU graph/进程，`gpu_warm` 中位 `6.11 ms` vs `npu_warm` `3.51 ms`）、1/5 路由 GPU（0.98×，2 次 graph）；async **4/5 路由 NPU**（1.69×–3.32×，7 次 graph/进程，`6.08 ms` vs `3.47 ms`）、1/5 路由 GPU（0.95×，2 次 graph）。
- **MPSGraph 扩展边界（实测，7 进程 × 8 轮 = 56 轮，0 死锁、0 误差）**：
  - 异步回调（`waitUntilCompleted=NO` + `completionHandler`，6 层 `offload=1` 及 24 层 `offload=0/1`）：3 进程均 `rc=0`、8/8 回调触发、8/8 `errors=0`、`exec_graph` 增量 `0`（符合 `X1EMpsGraphNpuCompiler.hpp` 对非等待/回调描述符回退 GPU 的设计）。
  - 同图同步/异步交替（`ALTERNATE=1`，偶轮 sync / 奇轮 async）：6 层（`offload=1`）路由 GPU（0.77×，2 次 graph）；24 层（`offload=1`，2 进程）**2/2 路由 NPU**（1.72×–1.73×，各 7 次 graph，`gpu_warm` 中位 `5.94 ms` vs `npu_warm` `3.44 ms`），证明线程局部 `SyncGraphScope` 在连续交替调用间正确恢复。
  - `runWithMTLCommandQueue:feeds:targetTensors:targetOperations:`（24 层 `offload=1`）：`rc=0`、8/8 `errors=0`、无死锁（直通 hook，`mpsgraph_seen=16`、`exec_graph` 增量 `0`）。
- **守护进程计量与退出回收（实测）**　同一 `x1e-npud`（运行 `352 s`）累计处理 97 次客户端连接、**101 次 NPU `exec_graph`**（`graph` 85 次、`extra` 16 次），`total_invoke_errs=0`、`active_bufs=0`，延迟 `p50=1.878 ms / p95=3.187 ms / max=3.839 ms`。发送 `SIGTERM` 后 **`124.13 ms`** 以退出码 `0` 退出；`/var/run/x1e-npud.sock` 已清除，`debug.x1e_cdsp_stats` 回到 `activeNpu=0 cbMask=0x1 invErr=0`，`ioreg -r -c X1ECdspUserClient -l` 为空，`irq`/`coherent` 已复归 `0`，`com.apple.aned` 正常运行，VPU 保持 `st=20 err=0 sysErr=0`，全程未重启。

### 当前待决策项（供下一阶段选择）
1. **是否安装/部署候选 Metal 插件并开启 NPU 日常服务**：候选 ABI v2 内核、DSP、Live Text（38/38）、`npud` 正常退出与 Metal NPU 完整插件回归均已通过；目前系统仍保留原版 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`、原生 Apple ANE 服务且未启用 NPU 自启，待用户确认是否替换插件、启用 `boot.sh` / `manage-boot.sh` 自启或切换 ANE 服务。
2. **源码合并与 T02 专项**：待决定是否将 `t03/5057ceb-isc-480k` + `apps_mem` ABI v2 + `03-metal-npu-reentry.patch` 正式回迁 `dev`，以及是否继续在 ABI v2 基线上复测 T02 的 `SIGKILL` 与 `HMX_GEMM_W8A8` 精度/吞吐。

## 14. 2026-12-20 正式部署候选 Metal 插件、安装 NPU 开机守卫与 `dev` 渐进回迁

按用户确认（同时推进部署、T02 复测与源码回迁），本轮在 macOS 侧完成：

- **Metal 插件正式部署与原生装载验证（实测）**：
  - 将原 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（`130716d5...`）备份至 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle.before-metal-reentry`（原有 `.before-t03` 保留不变）；
  - 原子替换为候选 `55652b94a8f0fd171aa0c118982756e5465c456db5f3953e8b88c414809d8dcb`（`root:wheel`，`codesign --verify --strict` 通过，`NativeAdrenoMetal.publish` 已刷新）；
  - 不使用 `sandbox-exec` 或 `CANDIDATE` 直接运行原生回归：`dyld` 确认加载 `<78A6E86B-3097-3455-9DAE-D2D729490371> /Library/GPUBundles/NativeAdrenoMetalV2.bundle/Contents/MacOS/NativeAdrenoMetalV2`；`NM_V2_NPU_OFFLOAD=0` 同步 6 层 8/8 `errors=0`（热态 `0.342 ms`）；`NM_V2_NPU_OFFLOAD=1` 在 `x1e-npud` 离线时同步 24 层 8/8 `errors=0` 正常回退 GPU（热态 `5.699 ms`、无死锁）；默认与 4× MSAA 像素回归均 **21/21（合计 42/42）逐字节一致**。
- **NPU 开机延后守卫安装（实测，下次重启生效）**：
  - 从 `5057ceb` 安装 `/usr/local/libexec/x1e-cdsp-npu-boot.sh` 与 `/usr/local/libexec/x1e-npud-launch.sh`（`0:0:755`、`cmp` 逐字节校验）；
  - 创建 `/Library/LaunchDaemons/org.x1e.cdsp-npu.plist`（`RunAtLoad=true`，无 KeepAlive，等待 60 s + WindowServer + VPU 就绪并二次复查后仅触发一次 PAS 并开启 `irq=1/coherent=1`）与 `/Library/LaunchDaemons/com.x1e.npud.plist`（`RunAtLoad=true`，`KeepAlive` 受 `!/private/var/db/x1e-npu-disabled` 保护），两者均通过 `plutil -lint` 与上游 `manage-boot.sh` schema 核验；
  - 本次开机周期因 T02 压测阶段在 `coherent=0` 下耗尽了 GLINK RX intent，故未在当前周期加载上述两项任务，也暂未停用系统 `com.apple.aned`。**下次冷启动进入 macOS 约 65 秒后**：
    1. 核对 `/usr/local/bin/x1e-ane-stat`（期望 `npud online hmx=1 vtcm=8192KB`）与 `sysctl debug.x1e_cdsp_irq debug.x1e_cdsp_coherent debug.x1e_cdsp_stats`；
    2. 在 `x1e-npud` 在线后按需运行 `install-aned.sh` 正式切换系统级 `com.x1e.aned`（随时可用 `rollback-aned.sh` 或 `/private/var/db/x1e-ane-disabled` 停用），并用原生 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle` 复核 `NM_V2_NPU_OFFLOAD=1` 同步 24 层路由 NPU。
- **`dev` 源码回迁进度**：
  - **已在 macOS 合入 `dev`（零冲突）**：`tools/cdsp-npu/boot.sh`、`tools/cdsp-npu/manage-boot.sh`、`tools/cdsp-npu/tests/test_boot.py`（已在 `dev` 跑通 `test_boot.py` 4/4 通过）。
  - **待 Linux 侧完成原子合并并重链统一 `dev` KC（因已实测的 `t03/5057ceb-isc-480k` 提交 `69c2099` 位于 Linux 盘）**：
    1. 在 Linux 侧以 `t03/5057ceb-isc-480k`（`69c2099`，含 `5057ceb` + 480 KiB iSC 保护 + `apps_mem` ABI v2 + Hexagon 4 KiB LOAD 对齐）与 `dev` 合并，**务必保留 `dev` 已毕业的全部非冲突内核驱动修复**，包括：
       - **Wi-Fi / AWDL / 802.1X**：`34df2c3`（开机 `ENETDOWN (50)` 竞态修复：推迟首次 `nw_wifi_power(1)` 至 `st.channels > 0` 后 + `nw_mainline.c:ready()` 尊重 `radio.enabled` + `Ath12kWifi-control-toplevel.patch`）、`66c2676`（定向频点快连与 32×16 持久缓存）、`6d4cf84`（醒后幂等 `kPower` 与 W16 非阻塞通道表更新）、`4f9a05c`（默认 `awdl_dp_mode=0` 与 `wifip2pd` 开机竞态）、`85e6406`/`ba78bc0`/`217223b`（802.1X 企业网）；
       - **GPU / CPU 零闪烁与调频（2026-12-20 用户确认必须恢复）**：保留 `dev` 的 GPU 零闪烁默认配置与驱动实现（`preempt=1` 淘汰导致 Electron/Antigravity 闪烁的 `preempt=3`、`debug.x1e_gpu_xring_sync` 跨环同步、`slumber=1`、`target=35%`、`anim_opp=7`、`swap_opp=5`、4 档平滑 DCVS + GMU Slumber 修复 `c2f02f6`/`f8bad14`/`6b61047`/`c8a446a`/`b785c48`）、CPU `schedutil+TSENS (gov=4)`，使菜单栏 `X1EHud` 5 档重新正常匹配而非显示「自定」；
       - **其余已毕业模块**：`docs-dev/`、`X1EHud`、`dynamic_island.py`、`X1EEAN`/双 Bank NVRAM/iCloud、蓝牙 `X1EBtH4`、EC 风扇/电池/合盖、Audio/Camera 与 `91d38c1` 等；
    2. 将 [03-metal-npu-reentry.patch](03-metal-npu-reentry.patch) 正式合入 `tools/stage4-native-metal/X1ENpuOffload.hpp`；
    3. 同步合入 `dev` v10j 的 Method 8 长度校验（修复 `5057ceb` `npu_skel.c` `case 8u` 缺少 `pra[1..n_in].buf.nLen` 校验导致的越界读 `0x8000040d`）与 W8A8 修复（并按需评估叠加 `THREAD_ABORTSAFE` 毫秒级 SIGKILL 回收）；
    4. 在 Linux 跑通全套 ASan/UBSan 宿主单测、Hexagon QEMU DWConv3 及 `verify_26c60.py`，并基于合并后的 `dev` 重链一套统一 KC（同时兼具 NPU 全栈与 `dev` Wi-Fi 开机自动秒连等已毕业修复），**部署 ESP 时同步恢复 `dev` 的 `config/unixnu.toml` 启动项**（放行 `/usr/libexec/dasd`、恢复 `k27-deny-exec=/usr/libexec/mobileactivationd,/usr/libexec/ospredictiond,/usr/libexec/PerfPowerServices`、`x1e-camera=3`、`bt_pcie_srs=1 bt-transport-override=1` 等）后推回 `origin/dev`。

## 15. 2026-12-20 冷启动全自动拉起、正式插件 NPU 分流与全局 `x1e-aned` 验收

**结论（实测）**　无人工干预冷启动进入 macOS 后，开机守卫自动拉起 CDSP + `x1e-npud`（52 ms、`irq=1`、`coherent=1`、`hmx=1`、`vtcm=8192KB`）；已正式安装的 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（`55652b94`）原生跑通同步/异步 24 层 NPU 分流；系统级 `com.x1e.aned` 已正式启用并通过实况文本 6/6 逐字节验证（热态约 `1.00 s`）。

- **全自动冷启动（实测）**：`kern.boottime` `2026-12-20 00:37:12`，VPU `st=20 err=0 sysErr=0`；`/var/log/x1e-cdsp-npu-boot.log` 记录 `VPU ready, starting CDSP` → `transport ready`，CDSP `readyMs=52`、`stage=11 glinkUp=1 rootPdStage=5`、`irq=1`、`coherent=1`、`invErr=0`；`/var/log/x1e-npud.log` 记录 `[x1e-npud] READY pid=281 arch=0x73 hvx=1024 vtcm=8192KB hmx_flags=0x3 hmx_lock=0 mhz=1401`。
- **正式 Metal 插件原生 NPU 分流（实测，无 `sandbox-exec`）**：`dyld` 直接加载 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（`<78A6E86B-...>`）：
  - 同步 6 层：`VERIFY -> PASS`，`ROUTE -> GPU (0.97×)`，8/8 `errors=0`（2 次 NPU graph）；
  - 同步 24 层：`VERIFY -> PASS (cos=1.000000, max_abs=0)`，`ROUTE -> NPU (1.76×, 5.93 ms → 3.37 ms)`，8/8 `errors=0`（7 次 NPU graph）；
  - 异步 24 层：`VERIFY -> PASS`，`ROUTE -> NPU (1.68×, 5.86 ms → 3.49 ms)`，8/8 `errors=0`（7 次 NPU graph）；
  - 合计 16 次 NPU `exec_graph`，`total_invoke_errs=0`、`active_bufs=0`。
- **系统级 `com.x1e.aned` 启用与实况文本验收（实测）**：执行 `install-aned.sh` 切换 `com.x1e.aned` 并刷新 `mediaanalysisd`；使用完整 6 行样张（`e7d28782...`）对照参考文本（`d2771338...`）连测 5 次 + 复核 1 次共 **6/6 逐字节一致**（首轮 `2063.78 ms`，热态 **`996.52 / 1003.37 / 1037.41 / 990.23 ms`**，复核 `1262.81 ms`）；`x1e-aned` 累计 64 次调用零错误，`exec_graph` 16 → 40，`prepacks` 0 → 40，`ane_bridge` `eval_ok=24 eval_err=0`。
- **备注（本周期尾声）**：后续 T02 临时探针漏设 `A_U8` 标志触发 `5057ceb` Method 8 缺长度校验越界读（`0x8000040d`，见 T02），致本开机周期内 `x1e-npud` 无法再建 User PD；Linux 合并时须连同 `dev` v10j 的 Method 8 长度校验一并带入。下一次正常重启即可全自动恢复 `org.x1e.cdsp-npu` + `com.x1e.npud` + `com.x1e.aned` 全栈在线。
- **附记：当前临时 KC 下重启后 Wi-Fi 需开关一次才连（实测 + 源码对照）**：
  - **实测**：本次重启 `en0` 于 `3.935 s` 注册、`48.138 s` 获取信道表，但至 `89 s` 均未自动连接（`airportd` 持续报 `ENOENT`）；`89.144 s` 手动关闭 Wi-Fi（`power set 0`）、`92.649 s` 重新开启（`power set 1`）后，`92.660 s` 立即扫网成功并连上 5 GHz Wi-Fi；当前 `debug.x1e_wifi_awdl_dp_mode=4`（已退回上游默认值）。
  - **根因**：当前启动的 `69c2099` 是基于上游纯净 `5057ceb` 仅叠加 iSC 480 KiB 与 `apps_mem` ABI v2 的临时验证 KC，未包含 `dev` 已毕业的 Wi-Fi/AWDL/802.1X 补丁（`34df2c3` 开机 `ENETDOWN` 竞态修复、`66c2676` 定向快连、`6d4cf84` 醒后保活、`4f9a05c` `awdl_dp_mode=0`、`85e6406`/`217223b` 802.1X）。
  - **解决**：已列入第 14 节 Linux 侧统一 `dev` KC 合并与重链清单；合并重链部署后一并根治。
- **附记：当前临时启动项下「系统设置 → 软件更新」转圈刷不出来（实测 + 日志实锤）**：
  - **实测**：`/Library/Preferences/com.apple.SoftwareUpdate` 检出 `Command Line Tools for Xcode 27.3`（`142-28105`）及 `MSU_UPDATE_26C62_full_27.3_minor`（**严禁在 X1E 黑苹果上直接执行 macOS OTA 更新**）。打开「软件更新」时 `softwareupdated` 查到元数据后进入 `DeterminingPSUSAssets`（900 s 超时），通过 `mobileassetd` → `nsurlsessiond` 下载 `PSUSConfig` 资产并向 `com.apple.duetactivityscheduler`（`dasd`）提交后台任务，但被 PID 149 的 `x1e-absentd` 秒断（`xpc_connection_cancel()`），导致扫描永久卡死且后续请求报 `SUMacControllerError 7507`。
  - **根因**：当前上游临时 `kern.bootargs` 含 `k27-deny-exec=...,/usr/libexec/dasd`（而 `dev` 的 `config/unixnu.toml` 早已放行 `dasd` 改为屏蔽 `PerfPowerServices`）。
  - **解决**：已列入第 14 节 Linux 侧恢复 `dev` `config/unixnu.toml` 清单，随统一 `dev` KC 一并解决（同时避免影响 iCloud 照片后台同步）。
- **附记：当前临时 KC 下 Antigravity（Electron）再次闪烁（实测确认）**：
  - **实测与根因**：当前临时 KC 与上游启动项保持 `debug.x1e_gpu_preempt=3`（且缺少 `dev` 的 `debug.x1e_gpu_xring_sync` 跨环同步），与历史实测一致——`preempt=3` 的 Ring 1 Level-1 抢占切换/缓存失效会触发 Electron 应用（Antigravity 等）画面闪烁（详见 `docs-dev/done/display-gpu-metal.md` 第 1 节）。
  - **解决**：用户已确认必须修回；已列入第 14 节 Linux 侧统一 `dev` KC 合并清单（恢复 `preempt=1`、`x1e_gpu_xring_sync`、静音均衡/流畅均衡默认档位、`gov=4` 及 `X1EHud` 完整匹配）。临时缓解可在当前会话执行 `sysctl -w debug.x1e_gpu_preempt=1`（或在 `X1EHud` 点选档位）。

## 16. 2026-12-20 Linux 统一 `dev` 合并、重链 `26C60` KC 与双端部署（待 macOS 冷启复验）

**结论（Linux 实测）**：已将 macOS 侧 `dev` (`f72f615`)、`69c2099`（`5057ceb` + ABI v2 `apps_mem` + 4 KiB LOAD 对齐）、Metal 重入补丁与 `v10j` Method 8 边界校验 / W8A8 修复正式合回 `dev`，重编统一 `26C60`（Darwin `27.3.0`）XNU 内核、KC 与 DSP 载荷并通过全部离线验证，随后完成 ESP（`/boot`）与 macOS Data 卷（`vol=1`）部署、双端文档同步及只读回读校验，一次性收口第 14–15 节全部 4 项问题。

- **合并要点**：
  1. **保留全部 `dev` 已毕业内核修复**：Wi-Fi/AWDL/802.1X（开机 `ENETDOWN` 修复、定向快连、醒后保活、`awdl_dp_mode=0`、802.1X）、GPU 零闪烁与调频（`preempt=1`、`debug.x1e_gpu_xring_sync`、`slumber=1`、`target=35%`、`anim_opp=7`、`swap_opp=5`、GMU Slumber/DCVS）、CPU `schedutil+TSENS (gov=4)`、`X1ECpuMetal`（保持 `useNativeMetal=1` 并补齐 `device_type="sgx"` + `IOMobileFramebufferShim`）、`X1ENVMeBlock`（480 KiB klog + 双 Bank NVRAM）、`X1EEAN`、`X1EBluetooth`、`X1EUsbXhci`、`X1ECamera`、`SnapI2CHID`、`ArmDTPlatform` NVRAM/UTC 补丁与 XNU `0038` / `0043 nullfs`。
  2. **合入 `69c2099` / `5057ceb` 实测基线**：`native-cdsp/` 全套（IPCC IRQ、`coherent=1`、`SurfaceRW=10`、ABI v2 `MemMap=11`/`MemUnmap=12`）、`X1EFastRpcCore.{h,c}` 严格 `apps_mem` 校验（保留 `dev` 传感器扩展）、`NativeAdrenoABI.h`（`NativeAdrenoParamsScanoutUbwc=1024`，对齐 macOS 已安装 Metal 插件 `55652b94`）+ `test_adreno_abi.cpp`、XNU `0044-x1e-dev-no-assertions.patch`、`tools/cdsp-npu/` 完整 runtime/tests 与 `tools/perf-suite/gpu_microbench.mm`。
  3. **合入补丁与修复**：`03-metal-npu-reentry.patch` 合入 `tools/stage4-native-metal/X1ENpuOffload.hpp`；`tools/cdsp-npu/npu_skel.c` `case 8u` 补齐 `pra[1..n_in].buf.nLen` 校验（ABI `0x00010018`）并叠加 `v10j` W8A8 修复。
- **离线验证（全部实测通过）**：
  - 宿主机 ASan/UBSan 与 Python 单测：`run-host.sh`（CDSP 3 项 + 比较器 30 项 + `test_measure.py` 4 项 + `test_boot.py` 4 项）、`test_adreno_abi`、`test_gpu_dcvs`、`test_gpu_slumber`、`test_scanout_fences`、`test_fastrpc_sensors`、`test_apple_smc`、`test_cpufreq_policy`、`test_clamshell_policy`、`test_display_pacing`、`test_yoga_ec`、`test_nvram_chrp`、`test_ean_store`、`test_hid_lock_order`、`test_tlmm_hid_irq`、`test_bt_h4_coex`（409 项）、`test_x1e_s2idle.sh`（plain + sanitizers 28 项）、`test_dynamic_island.py`（6 项）、`test_w8a8_tiles.c`（4 组）、`t03/test_start.py`。
  - Hexagon QEMU：`run-dwconv3-qemu.sh`（103 项 PASS）与 `test_w8a8_store.c` 保护页测试 PASS。
  - `26C60` KC 校验：`verify_26c60.py`（85.19 MiB，108 成员，Darwin `27.3.0`，444 段无重叠，94 Apple kext UUID 匹配，8 组 kext vtable `0 problem slots`，trustcache 4 个 v2 模块 / 18,807 项）与 `verify_stage1.py` 全通过；`kc-x1e.macho` 包含 `x1e_gpu_xring_sync`、`x1e_cdsp_irq`、`x1e_cdsp_coherent`、`x1e_wifi_awdl_dp_mode`、`X1ENVRAMController`、`X1EEAN`、`X1ECamera`、`IOMobileFramebufferShim`、`nullfs_vfsops`。
  - `libcdsprpc.c` 与 `X1ECdspAbi.h` 与 `69c2099` 零差异，沿用 macOS 已安装且签名的 `libcdsprpc.dylib`（`1e12422b...`）、`x1e-npud`、`x1e-aned` 与 `NativeAdrenoMetalV2.bundle`（`55652b94...`）。

| 产物 | SHA-256 |
| --- | --- |
| `kc-x1e.macho`（统一 `dev` `26C60`） | `d2172117b869a2895b05e526cd55acced7b24375252b425d7e8b12939bea9201` |
| `kc-x1e.macho.adt`（`lp_sip0=0x803`） | `f71e1cc632576b598f48a964fb624b6dd21b34db7e91ec2b5cd796b7df6be807` |
| `kc-x1e.macho.gpuaddon` | `b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873` |
| `kc-x1e.macho.trustcache` | `d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f` |
| `DarwinBoot.efi`（`dev` NVRAM+UTC） | `31f7a822666e1f3363bf1da8516a02eb5b1c8ef542172b22158658a5167381fa` |
| `UniXNU.efi`（`dev` 三系统菜单） | `572a22c0a52088036ac7c4a84afe76554ecdfcb8fef78c82ea2ce2eede12cd09` |
| `libx1e_npu_skel.so`（ABI `0x00010018`，4 KiB LOAD） | `e83df2d5ed0cd3b3623de93b25cd6dbaab1a75adceb11b3e4b40d0d6ff73be74` |

- **部署与回读校验（实测）**：
  - 通过 `build/deploy-unified-26c60.sh` 备份 GPT 与原 `/boot/EFI/UniXNU` 至 `build/esp-backup/pre-dev-26c60-unified-*`，调用 `deploy-esp.sh --esp /boot --kc-profile 26C60` 写入全部产物与 `dev` `config/unixnu.toml`（单条 `macOS 27`，`340 / 1023` B，放行 `/usr/libexec/dasd`），保留 `BootOrder` 不变、仅设一次性 `BootNext` 并完成 SHA-256 校验；
  - 严格单卷读写挂载 macOS Data 卷（`vol=1`），备份并更新两处 `libx1e_npu_skel.so`（旧件 `.before-dev-unified`），同步 4 份文档至 macOS 仓库（`501:20`），`sync` / `umount` / `blockdev --flushbufs` 后重挂只读回读校验全部逐字节一致并安全卸载。
  - **部署并冷启进入 macOS 后核对项**：
    1. 重启后 Wi-Fi 无需开关自动秒连，且 `sysctl debug.x1e_wifi_awdl_dp_mode` 为 `0`；
    2. `sysctl debug.x1e_gpu_preempt debug.x1e_gpu_xring_sync debug.x1e_cpu_freq_gov` 恢复 `1 / 1 / 4`，`X1EHud` 正常匹配档位而非「自定」，Antigravity 无闪烁；
    3. 「系统设置 → 软件更新」不再卡死于 `DeterminingPSUSAssets`（注意：仅核对刷新，勿执行 OTA）；
    4. 开机约 65 s 后 `/usr/local/bin/x1e-ane-stat` 显示 `npud online hmx=1 vtcm=8192KB`，Live Text 与 Metal 24 层 NPU 分流继续正常，可按 T02 复验 W8A8 与 Method 8 短缓冲拒绝保护。

## 17. 2026-12-20 统一 `dev` `26C60` KC macOS 实机复验（4 项清单全部通过；记 2 项边缘发现）

**结论（实测）**：统一 `dev` `26C60` KC（`Darwin 27.3.0`，编译时间 `2026-12-20 01:17:40 CST`）及配套 DSP 载荷（`e83df2d5...`，ABI `0x00010018`）在两次冷启（`09:06:46`、`09:24:30`）中均稳定运行，**第 16 节 4 项验收目标全部通过**：Wi-Fi 免开关自动秒连、GPU 零闪烁与 CPU `gov=4` 恢复并与 `X1EHud` 匹配、`dasd` 放行后 `softwareupdate -l` 不再卡死、NPU（`x1e-npud` + `x1e-aned` 实况文本 6/6 + Metal 24 层同步/异步 1.71–1.73× 分流 + W8A8/Method 8/SIGKILL/15 s 空闲）全通。

| 验收项 | 实测结果 | 状态 |
| --- | --- | :---: |
| 内核 / 引导参数 / 完整性 | `Darwin 27.3.0`（`01:17:40 CST`）；`kern.bootargs` 恢复为 `dev` 340 B（放行 `/usr/libexec/dasd`，含 `x1e-camera=3 bt_pcie_srs=1 bt-transport-override=1`）；两处 `libx1e_npu_skel.so` 均为 `e83df2d5...`，`libcdsprpc.dylib` 为 `1e12422b...`，`NativeAdrenoMetalV2` 为 `55652b94...`；`ioreg` 确认 `X1ENVRAMController=1`、`X1EEAN=4`、`X1ECamera=1`、`X1EBluetooth=1`、`IOMobileFramebufferShim=1`、`X1ECdspNpu (AbiVersion=2)` 均在线 | ✅ |
| Wi-Fi 免开关自动秒连 & AWDL | 两次冷启均无需开关 Wi-Fi 自动关联 5 GHz（首启 `29.608 s power set 1 → 48.427 s cached freq 5765` 自动连接，次启 `29.270 s → 50.975 s` 自动连接，协商速率 `576.4 Mbps`）；`debug.x1e_wifi_awdl_dp_mode=0` | ✅ |
| GPU 零闪烁 / CPU `gov=4` / `X1EHud` | `debug.x1e_gpu_preempt=1`、`debug.x1e_gpu_xring_sync=1`、`debug.x1e_gpu_slumber=1`（`entries=1 wakes=1 warm=1 fail=0`）、`debug.x1e_gpu_dcvs_target=35`、`debug.x1e_gpu_anim_opp=7`、`debug.x1e_gpu_dcvs_swap_opp=5`、`debug.x1e_gpu_opp_lock=0`、`debug.x1e_cpufreq_gov=4`，与 `X1EHud`「静音均衡（默认）」逐项精确匹配 | ✅ |
| `dasd` 与软件更新（只读 `-l`） | `PID 149 /usr/libexec/dasd` 正常运行，未被 `x1e-absentd` 拦截；`softwareupdate -l` 约 40 s 干净返回列表（仅只读查询，未执行 OTA），不再卡死于 `DeterminingPSUSAssets` | ✅ |
| CDSP NPU / `x1e-npud` / `x1e-aned` | VPU 就绪（`st=20 err=0 sysErr=0`）后触发 `cdsp_fw=1` + `cdsp_pas=2` 经 `53 ms` 拉起，`irq=1`、`coherent=1`；`x1e-npud` 自动上线（`arch=0x73 hvx=1024 vtcm=8192KB hmx=1 1401–1402 MHz`） | ✅ |
| Metal 24 层 NPU 分流（正式插件） | 原生加载 `/Library/GPUBundles/NativeAdrenoMetalV2.bundle`（`55652b94`）：同步 24 层 `VERIFY -> PASS (cos=1.000000, max_abs=0)`、`ROUTE -> NPU (1.73x, 6.00 ms -> 3.47 ms)` 8/8 `errors=0`；异步 24 层 `VERIFY -> PASS`、`ROUTE -> NPU (1.71x, 5.80 ms -> 3.40 ms)` 8/8 `errors=0`；`exec_graph=14, errs=0` | ✅ |
| 全局 `com.x1e.aned` 实况文本 | 完整 6 行样张（`e7d28782...`）对照参考转录（`d2771338...`）**6/6 逐字节一致**（首轮 `2362.49 ms`，热态 `1431.78 / 1346.63 / 1084.05 / 1096.82 / 1107.24 ms`）；`exec_graph` 14 → 39（+25），`prepack` 0 → 20，`x1e-aned` `invokes=45 errs=0`，`bridge eval_ok=21 eval_err=0` | ✅ |
| T02 W8A8 / Method 8 / 空闲 / `SIGKILL` | 均通过（详见 `docs-dev/todo/02-cdsp-npu-sigkill-hang-and-w8a8.md`）：`W8A8 64×32×32` 标量/HVX 均 `max_err=0.000756`、`W8A8 1024³` `15.08 ms (142.4 GOPS)`、Method 8 短缓冲 3/3 返回 `-3` 且不崩会话、直连 15 s 空闲 `idle_rc=0`、`SIGKILL` `2051.00 ms` 干净回收 | ✅ |

- **本轮新发现的 2 项边缘问题（实测）**：
  1. **`org.x1e.cdsp-npu` 冷启等待 `video_ready` 的 90 s 超时窗口偏短**：两次冷启（`09:06:46 → 09:09:51` 间隔 `185 s`；`09:24:30 → 09:27:34` 间隔 `184 s`）中，因 VPU 在首次 VideoToolbox 解码（`dec=2`）前保持 `st=0`，若开机后 3 分钟内尚未登录或尚未触发视频解码，一次性任务 `x1e-cdsp-npu-boot.sh`（`sleep 60` + `wait_for video_ready 90`）会以 `x1e-npu: timed out waiting for video_ready` 退出且不再重试；之后 VPU 进入 `st=20` 时手动设置 `cdsp_fw=1` / `cdsp_pas=2` / `cdsp_irq=1` / `cdsp_coherent=1` 后 `53 ms` 即就绪并自动唤醒 `x1e-npud`。后续可在 `boot.sh` / `/usr/local/libexec/x1e-cdsp-npu-boot.sh` 延长或持续轮询 `video_ready`（仅在 `cdsp_pas==0` 时触发）。
  2. **上游 `5057ceb` `GEMM_FP16 1024×1024×1024(f=0/1)` 仍报 `0x8000040d`**（见 T02 详述），不影响 W8A8、FP16 256³、实况文本与 Metal 24 层 NPU 分流，留待 Linux 侧排查 `npu_hmx_ops.h` 大块 `M_blk/N_blk` 分块逻辑。
- **待同步项**：Linux 侧本轮统一合并的代码提交尚未推送至 `origin/dev`（仅将 4 份文档同步回 macOS 仓库），待下次在 Linux 侧 `git push` 或通过 bundle 同步至 `origin/dev` 后，即可正式闭环 T03。

## 18. 2026-12-20 双端 git 对齐、冷启守卫超时延长与 `GEMM_FP16 1024³` 修复部署

- **双端 git 历史对齐（实测）**：已在 Linux 侧 fetch 并合并 macOS `dev`（`eb845f9`、`8f91e09`）至统一 `dev`（合并提交 `6a01c0d`），补全此前 macOS 仓库与 `origin/dev` 缺失的 `909cf98`（66 文件核心合并代码）及 `f551ed2`（`t03/` 工具），并在本轮修复提交后将 Linux 与 macOS 本地 `dev` 对齐到完全一致的 `HEAD` 提交号。
- **冷启守卫加固（实测离线通过）**：将 `tools/cdsp-npu/boot.sh` 的 `wait_for video_ready` 从 `90 s` 延至 `300 s`（含 `sleep 60` 共 `360 s` 窗口，覆盖实测 `185 s` 冷启 VPU 就绪），`x1e-npud-launch.sh` 的 `wait_for npud_ready` 从 `180 s` 延至 `420 s`，同步更新 `tools/cdsp-npu/tests/test_boot.py`（4/4 通过，含 `ready=185` 成功与 `ready=361` 超时）。
- **DSP 载荷更新**：部署 ABI `0x00010019` `libx1e_npu_skel.so`（`b2615669...`，修复 `GEMM_FP16 1024³` 4 MiB VTCM 跨页故障，详见 T02）至 Data 卷两处路径并更新 `/usr/local/libexec/{x1e-cdsp-npu-boot.sh,x1e-npud-launch.sh}`（同时保持 `x1e-cdsp-boot.previous/installed` 一致以便 `manage-boot.sh restore`），只读回读校验通过；待 macOS 实机冷启复验与按需推送 `origin/dev`。

## 19. 2026-12-20 11:41 冷启卡 `X1EBacklight` 取证定位与 GPU GMU Slumber 唤醒死锁根治

- **故障现场与 iSC 取证（实测）**：部署 `60fe3e8` 后于 `11:41:45 CST` 冷启 macOS 时画面停在 `X1EBacklight` 无法进入登录界面，强关机切 Linux 拉取 iSC 日志（`build/xnu-crash-20261220-114739.log`，6,279 行，启动时间戳 `03:41:45 UTC`）：
  1. **排除 `60fe3e8` 嫌疑**：`/boot/EFI/UniXNU/` 文件时间仍为 `09:04`，且 GPU 在第 1926 行即永久失效；CDSP 直到第 5342 行才拉起并成功上线（`readyMs=53`），`x1e-npud` 也成功创建 User PD `cid=100`。
  2. **三层叠加根因（全部日志实锤）**：
     - **开机期提前进入 Slumber**：`09:04` 统一 `dev` KC 恢复默认 `slumber=1 (3000 ms)`，在 `WindowServer` 尚未提交首帧前，因开机早期 `displayOff=1` 且空闲超 3 s，第 1917 行已将 GPU 送入 Slumber（`submits=0, opp=0 0MHz bw=0`）；
     - **首次唤醒未放行 AHB Fence / 未等 GX MMIO 就绪**：第 1926 行 `WindowServer` 首次唤醒 GPU（`attempt=0`），`OOB GPU_SET` 虽拉高 `GX_GDSCR=0xf8222800`，但 `sendStartupHfiAndOobGx()` 未检查 `kGmuAhbFenceCtrl` / `RBBM_STATUS != 0` 即写 GX 寄存器，所有 GX 寄存器读出全为 `0`（`RBBM=0 INT0=0 CP_FLT=0`），导致 `CP[ME_INIT]` 超时失败；
     - **致命死循环（GX 带电复位 GMU CM3）**：`wakeFromSlumberLocked()` 在 `attempt=0` 失败后未先调用 `x1eGmuPowerDownToSlumber()` 给 GX 下电，直接进 `attempt=1 (forceCold=1)` 在 `GX_GDSCR=0xf8222800` 状态下强行复位 CM3，导致 GMU 固件报 `PwrI`（`0x49727750`）错误并触发 `HFI[CORE_FW_START] TIMEOUT`；此后 `gCp.slumbering` 一直为 `true`，连续失败 **595 次**（第 1938–6279 行）致 GPU 永久死亡，`WindowServer` 无法渲染登录界面，`-v vc-text=1` 屏幕停在 `X1EBacklight: apply raw=749..705/2047`（第 1993–2284 行）。
- **代码根治（Linux 已完成）**：
  1. `tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h` + `X1EAdrenoGmu.cpp`：新增 `hasUserActivity` 门控（首笔用户态 GPU 提交到达前禁止进入运行时 Slumber，即使开机期 `displayOff` 瞬态为 `1` 也不触发）；新增 `evaluateWakePrecondition()` 纯状态机判定及唤醒连续失败退避（`500 ms`）。
  2. `tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp`：新增 `ensureGxMmioReady()`，在 `OOB GPU_SET` 成功后显式写 `kGmuAhbFenceCtrl = 0`（ALLOW）并轮询确认 `AHB_FENCE_CTRL == 0` 且 `RBBM_STATUS != 0`（最长 10 ms，正常热态 0 us）；若未就绪则趁 HFI 仍存活先调用 `x1eGmuPowerDownToSlumber()` 干净下电 GX 再返回失败。同时在 `x1eGmuPowerUpFromSlumber()` 入口强制检查 `x1eGmuIsGxPowered()`，严禁在 GX 带电状态下复位 CM3（非 `forceCold` 且 `hfiReady` 时直接复用存活 GX，否则先干净下电 GX）。
  3. `tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp`：`wakeFromSlumberLocked()` 若 `CP/Ring init` 失败，在 GX 有响应时先尝试原位 `RBBM_SW_RESET` 重试 CP，若仍失败则在进入 `attempt=1 (forceCold=1)` 或返回前必须先调用 `x1eGmuPowerDownToSlumber()` 干净下电 GX。
  4. `tools/stage1-kc/native-gpu/test_gpu_slumber.cpp`：新增第 6、7 组单测覆盖开机 `hasUserActivity=false`（含 `displayOff=true`）拦截与 `evaluateWakePrecondition()` 全分支。
- **离线验证（实测全通过）**：
  - 宿主机 `clang++ -Wall -Wextra -Werror -fsanitize=address,undefined`：`test_gpu_slumber`、`test_gpu_dcvs`、`test_adreno_abi`、`test_scanout_fences`、`test_gpu_pt_2m`、`test_gpu_route2` 6/6 全通过；
  - `X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh` 增量重链成功；`verify_26c60.py`（85.19 MiB，108 成员，444 段无重叠，94 Apple kext UUID 匹配，TrustCache 4 模块 / 18,807 项）与 `verify_stage1.py` 全通过；`config/unixnu.toml` 单条启动参数 `340 / 1023` B；
  - 新产物 SHA-256：
    - `kc-x1e.macho`：`379e8e045e2cee831c0be4febf2196fe9eed047b0137e2864e525ce26fbbdcc5`
    - `kc-x1e.macho.adt`：`6213aea30f880a135e161ee638b6843a9b1479bcc9bf26fe8b11baaed7b2e23e`
    - `kc-x1e.macho.gpuaddon`：`b058bdf614b033748aa5bf62cac13b530fe42c8c80bfc34c3924db57bf86a873`
    - `kc-x1e.macho.trustcache`：`d752344c23b1633729075f81cee681f634d51891a2a47a067ddfbd4502a0ef0f`
- **待 macOS 实机复验**：
  1. 多次冷启直达登录界面与桌面，不再卡 `X1EBacklight`；开机后检查 `sysctl debug.x1e_gpu_slumber_stats`（首次进入桌面前 `entries=0`，空载 >3 s 后正常 `entries>=1, wakes>=1, fail=0`）；
  2. 同步复验 `60fe3e8` 项：`boot.sh` 冷启自动拉起 CDSP + `x1e-npud` 与 `GEMM_FP16 1024³`（ABI `0x00010019`）。

## 20. 2026-12-20 `9a8a522` + `60fe3e8` 冷启实机复验（GPU Slumber 开机门控、自动拉起 NPU 与 `GEMM_FP16 1024³` 全通）

**结论（实测）**：部署 `9a8a522`（`26C60` 增量重链 KC `379e8e04...` + ADT `6213aea3...`）与 `60fe3e8`（`boot.sh` 300 s/420 s 超时 + ABI `0x00010019` DSP `b2615669...`）后，于 `11:59:34 CST` **一次冷启直达登录界面与桌面，未复现卡 `X1EBacklight`**；开机守卫无人工干预自动拉起 CDSP + `x1e-npud` + `x1e-aned`；完整 NPU 基准（含 `GEMM_FP16 1024³`）、实况文本 6/6、Metal 24 层同步/异步分流、Wi-Fi 自动连网、`dasd` 及 GPU/CPU 零闪烁配置全部通过。

| 验收项 | 实测结果 | 状态 |
| --- | --- | :---: |
| 冷启直达桌面与 GPU Slumber 门控 | `kern.boottime=2026-12-20 11:59:34 CST`，未卡 `X1EBacklight`；进入桌面后 `debug.x1e_gpu_slumber_stats` 为 `mode=1 slumber=0 gx=1 entries=0 wakes=0 warm=0 cold=0 fail=0(pd=0,pu=0,ring=0,err=0)`，证实开机 `hasUserActivity` 门控有效阻断开机期提前进 Slumber（注：本轮全程有前台 GUI 动画刷新，尚未观察到桌面纯空载 >3 s 触发 `entries>=1, wakes>=1, fail=0`，待静置桌面与多次冷启补充观察） | ✅（首启通过，待静置/多次冷启观察） |
| GPU 零闪烁 / CPU `gov=4` / Wi-Fi / `dasd` | `preempt=1`、`xring_sync=1`、`slumber=1`、`target=35`、`anim_opp=7`、`swap_opp=5`、`opp_lock=0`、`cpufreq_gov=4`、`awdl_dp_mode=0`；Wi-Fi `en0` 免开关自动连接 5 GHz（`5765 MHz`, `RSSI -63`, `576.4 Mbps`）；`PID 149 /usr/libexec/dasd` 正常运行 | ✅ |
| `boot.sh` 冷启全自动拉起 NPU | 已安装脚本 `/usr/local/libexec/{x1e-cdsp-npu-boot.sh,x1e-npud-launch.sh}` 均核对为 `aa03ad43...`（`video_ready 300` / `npud_ready 420`）；开机 2 分钟内全自动完成 VPU `st=20 err=0 sysErr=0` → CDSP `stage=11 glinkUp=1 rootPdStage=5`、`irq=1`、`coherent=1` → `x1e-npud`（`pid=274`、`hmx=1`、`1401 MHz`、`vtcm=8192KB`）与 `x1e-aned` 上线（自启即已有 `calls=53 err=0`） | ✅ |
| ABI `0x00010019` 与 `GEMM_FP16 1024³` | 两处 `libx1e_npu_skel.so` 均核对为 `b2615669...`；完整 `/usr/local/bin/x1e_npu_bench --no-leak-test` `rc=0`（`1620` 次调用 `errs=0`）：**`GEMM_FP16 1024³(f=0)=1.04 ms (2056.98 GFLOPS)`、`(f=1)=1.54 ms (1396.28 GFLOPS)`**、`W8A8 1024³=15.05 ms (142.7 GOPS)`、`EXEC_GRAPH_8LAYER_VTCM=0.97 ms (2.221 TFLOPS)`、`STRESS_HMX_500x fail=0`；直连 `--idle-only` `rc=0`、`--kill-only` `2048.49 ms` `rc=0`（详见 T02） | ✅ |
| 实况文本 & Metal 24 层 NPU 分流 | 实况文本 6 行样张（`e7d28782` vs `d2771338`）**6/6 逐字节一致**（首轮 `2178.89 ms`，热态 `1055–1363 ms`，`exec_graph +25`）；原生 Metal 插件（`55652b94`）同步 24 层 `ROUTE -> NPU (1.69×)`、异步 24 层 `ROUTE -> NPU (1.72×)`，均 `cos=1.000000`、`8/8 errors=0` | ✅ |
| macOS 侧宿主机单测与 `x1e-npud` 构建 | UBSan 下 `test_gpu_slumber`（含新增第 6、7 组）与 `test_w8a8_tiles` 全通过；实测 `tools/cdsp-npu/tests/test_boot.py` 原 `timeout=5` 在 macOS `/bin/sh` 跑 `wait_for npud_ready 420` 时超时，已放宽至 `timeout=20` 后 4/4 全通过；本地已重编并 ad-hoc 签名 `build/cdsp-npu/x1e-npud`（`4a7f35c7...`），待按需 `sudo install` 替换 `/usr/local/bin/x1e-npud` | ✅ |

- **剩余收尾观测项**：
  1. 静置桌面 > 3 s 后查 `sysctl debug.x1e_gpu_slumber_stats` 确认正常 `entries>=1, wakes>=1, fail=0`，以及再经 1–2 次冷启确认零卡 `X1EBacklight` 后即可将 T03 正式闭环归档；
  2. 按需在终端执行 `sudo install -m 755 build/cdsp-npu/x1e-npud /usr/local/bin/x1e-npud` 部署 `0x8000040d` 失效退出加固版守护进程。
