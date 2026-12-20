# VERIFY-DEV（已拆分为多 Agent 任务目录）

本文件原有 2,500+ 行单文件记录已于 **2026-12-19** 重构为按任务拆分的多文档结构，方便多 Agent 按需加载与并行协作，且历史内容零丢失：

- **2026-12-20 GPU Slumber 唤醒死锁修复**　针对 11:41 冷启卡死于 `X1EBacklight` 的 iSC 实机日志取证（`build/xnu-crash-20261220-114739.log`，6,279 行）证实 `60fe3e8`（DSP/NPU）无责，真正根因是统一 `dev` `26C60` KC 默认 `slumber=1 (3000 ms)` 在 `WindowServer` 首次提交前提前进入 Slumber，首次唤醒 `OOB GPU_SET` 后未放行 AHB Fence / 未等 `RBBM_STATUS != 0` 致 `CP[ME_INIT]` 超时，随后 `attempt=1 (forceCold=1)` 在 `GX_GDSCR=0xf8222800`（GX 仍带电）时直接复位 GMU CM3 触发永久 `PwrI` / `HFI[CORE_FW_START] TIMEOUT`（连续失败 595 次）。已在 `X1EGpuSlumberPolicy.h` / `X1EAdrenoGmu.cpp` / `X1EAdrenoCp.cpp` 落地三项根治修复并补齐单测（6 套 GPU 宿主机 ASan/UBSan 全绿），重链 `26C60` KC（`379e8e04...`）及 ADT（`6213aea3...`）通过 `verify_26c60.py` 与 `verify_stage1.py`，待部署 `/boot` 与双端对齐后进 macOS 实机复验。
- **2026-12-20 T02 / T03**　统一 `dev` `26C60` KC（`d2172117...`）+ ABI `0x00010018` 在 macOS 实机全量验收通过（Wi-Fi 秒连、GPU 零闪烁 + `gov=4`、`dasd` 放行、Metal 24 层 1.71–1.73×、实况文本 6/6、W8A8/Method 8/SIGKILL/15 s 空闲）；随后在 Linux 侧合入 macOS `eb845f9`/`8f91e09`，定位并修复 `GEMM_FP16 1024³` 跨 4 MiB VTCM 页触发 `0x8000040d`（及后续约 1 min 异常重启链路），在 `npu_hmx_ops.h` 增加 4 MiB 页内 scratch 上限与 `hmx_mpy_deep_f16_paged()` 跨页拆分（ABI 升至 `0x00010019`，`libx1e_npu_skel.so` `b2615669...`），同步加固 `x1e_npud.c`（`0x8000040d` 自动释放失效会话）与 `boot.sh`（`video_ready` 延长至 300 s / `npud_ready` 420 s），离线验证全绿，完成 Data 卷 DSP 载荷部署与 Linux/macOS 双端 git 对齐，待 macOS 实机复验 `GEMM_FP16 1024³` 与冷启守卫。
- **2026-12-19 T01 / T02**　T01 分层渲染专项通过。T02 第十七轮首次 W8A8 RPC 失败。Linux v10j 收紧 HVX 页尾写入；macOS 实测发现约 500 ms 空闲后 RPC 超时，正常会话回收通过，SIGKILL 与 W8A8 暂缓。T03 上游 5057ceb 的 Linux KC、DSP 已完成离线验证。原版 KC 会覆盖本机 NVRAM，已部署 480 KiB 日志环候选，配套 Data 与 ESP 已回读，macOS 首启、VPU、Metal 和 CDSP 延时初始化通过；npud 的模块加载失败，实机反向 RPC 确认上游缺少 apps_mem，第二十轮已在独立候选补齐 apps_mem，恢复 4 KiB 对齐。ABI v2 候选 69c2099 macOS 实机 apps_mem 模块加载/回收、HMX 和 FP16 graph（含 15 s 空闲）均通过；Live Text 更换受损样张后六行正确、38/38 重复验证通过。冷启动复验时解除信号屏蔽，npud 正常退出。Metal 同步入口重入死锁已复现，独立补丁测试 56/56 通过，完整插件已构建，待装载回归。
- **总控看板与协作入口**：[docs-dev/INDEX.md](docs-dev/INDEX.md)
- **双端环境与红线规则**：[docs-dev/ENV-AND-RULES.md](docs-dev/ENV-AND-RULES.md)
- **活跃待办（一任务一文件）**：`docs-dev/todo/`
  - [T01: NativeMetal `91d38c1` 分层渲染 GMEM 路由缺陷](docs-dev/todo/01-native-metal-91d38c1-gmem-layers.md)
  - [T02: Hexagon CDSP NPU `SIGKILL` `?E+` 死锁 + W8A8](docs-dev/todo/02-cdsp-npu-sigkill-hang-and-w8a8.md)
  - [T03: 上游 `sqlsec/main` (`5057ceb`) 同步评估](docs-dev/todo/03-upstream-sync-5057ceb.md)
  - [T04: 802.1X 定向快切补测与杂项清理](docs-dev/todo/04-wifi-8021x-fast-switch-retest.md)
- **长线 / 暂缓任务**：`docs-dev/backlog/`
- **已完成 / 已毕业模块**：[docs-dev/done/SUMMARY.md](docs-dev/done/SUMMARY.md)
- **原 36 章完整历史日志归档**：[docs-dev/archive/VERIFY-DEV-20261215-1219.md](docs-dev/archive/VERIFY-DEV-20261215-1219.md)

> **请勿继续向本文件追加正文**；新记录请直接写入对应 `docs-dev/todo/`、`docs-dev/backlog/` 或 `docs-dev/done/` 文档，并同步更新 `docs-dev/INDEX.md`。
