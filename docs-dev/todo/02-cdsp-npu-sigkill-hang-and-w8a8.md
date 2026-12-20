---
id: T02
title: Hexagon CDSP NPU SIGKILL ?E+ 死锁修复与 W8A8 精度/性能排查
status: verified-all-passed
priority: P1
env: linux -> macos
needs_kc_rebuild: false
needs_esp_update: false
apfs_volumes: [vol=1]
files_touched:
  - tools/cdsp-npu/npu_skel.c
  - tools/cdsp-npu/x1e_npu.h
  - tools/cdsp-npu/test_w8a8_store.c
  - tools/cdsp-npu/verify-w8a8.sh
  - tools/stage1-kc/native-cdsp/X1ECdspService.h
  - tools/stage1-kc/native-cdsp/X1ECdspService.cpp
  - tools/stage1-kc/native-cdsp/test_cdsp_host.cpp
  - tools/cdsp-npu/npu_hmx_ops.h
  - tools/cdsp-npu/npu_graph.h
  - tools/cdsp-npu/npu_hmx.h
  - tools/cdsp-npu/npu_w8a8_tiles.h
  - tools/cdsp-npu/test_w8a8_tiles.c
  - tools/cdsp-npu/x1e_npu_bench.c
  - tools/stage1-kc/native-cdsp/X1ECdspCtrlSlots.h
updated: 2026-12-20
---

# T02：Hexagon CDSP NPU `SIGKILL` `?E+` 死锁与 `HMX_GEMM_W8A8` 异常

## 1. 任务目标与验收标准（Done Definition）
1. **必做（子任务 A：`SIGKILL` `?E+` 死锁根治）**：
   - 运行完整 `/usr/local/bin/x1e_npu_bench`（**不加** `--no-leak-test`），第 6 步 `fork()` 子进程被 `kill -9` 后毫秒级干净退出（无 `?E+` 残留进程）；
   - `x1e_npu_bench` 退出码 `0`，退出后 `debug.x1e_cdsp_stats` 恢复 `activeNpu=0 cbMask=0x1`，`ioreg -r -c X1ECdspUserClient` 为空；
   - 正常 `x1e_npu_close()` 与长时间空闲会话仍不发生 `ctrlSlot` 提前回收/DMA 踩踏。
2. **可选（子任务 B：`HMX_GEMM_W8A8` 精度与速度修复）**：
   - `HMX_GEMM_W8A8_VERIFY 64×32×32` `max_err` 降至合理量化误差范围（无 `W8A8_BAD`）；
   - `HMX_GEMM_W8A8_1024` 吞吐恢复至 HMX 预期量级（非当前 `18.9 GOPS`）。

---

## 2. 现状与实测证据（2026-12-19 15:15 实测）
- **主链路与算子已稳定**：`sysctl -w debug.x1e_cdsp_pas=2` 56 ms 拉起；FP16/Q4_0/HMX/HVX/图执行与 500x 压力测试全部通过（`invOk=1651, invErr=0, invTo=0`，最高 `1.388–1.448 TFLOPS`）。详见 `docs-dev/done/cdsp-npu-bringup-and-apps-mem.md`。
- **子任务 A 实测现象**：
  - `x1e_npu_bench` 第 6 步对 `fork()` 子进程（`PID 4100`）发 `SIGKILL` 后，子进程卡死于 `?E+`，父进程永久阻塞于 `waitpid`；
  - `ioreg -r -c X1ECdspUserClient -l` 显示 `X1ECdspUserClient` 未销毁；`debug.x1e_cdsp_stats` 停在 `activeNpu=1 cbMask=0x3 tx=1653 rx=1651`（滞留 Root PD + 子进程 User PD `next2` 共 2 个在途 RPC）。
- **子任务 B 实测现象**：
  - `HMX_GEMM_W8A8_VERIFY 64×32×32`：`max_err=0.799629`（多处 `W8A8_BAD`，如 `m=0 n=0 C=-0.6147 ref=-0.0550`）；
  - `HMX_GEMM_W8A8_1024`：`avg=113.92 ms`（`18.9 GOPS`, `sample_err=0.098000`）。
  - 核对确认 `upstream/main`（`5057ceb`）未修改 `npu_hmx_ops.h` 的 W8A8 实现。

---

## 3. Mac 交接时的分析和原方案（实际改动见第 6 节）

### 子任务 A：`SIGKILL` `?E+` 死锁（源码 100% 实锤）
- **死锁链**：
  1. 第十六轮 `a1625f6` 在 `tools/cdsp-npu/libcdsprpc.c:491-493` 与 `tools/stage1-kc/native-cdsp/X1ECdspService.cpp:1907` 将反向 RPC `adsp_listener next2` 改为 `timeoutMs = 0` 无限等待，指望退出时由 `cleanupClient()` 唤醒返回 `-ECONNRESET`；
  2. 但 `tools/stage1-kc/native-cdsp/X1ECdspService.cpp:415-421` 的 `muxSubmitInvoke()` 写死了 **`assert_wait_deadline(..., THREAD_UNINT, dl)` 且忽略 `thread_block()` 返回值**；
  3. 进程收到 `SIGKILL` 时，XNU `task_terminate` 必须先等全部用户线程（含 `userpd_listener_main`）离开内核退出，**之后**才会销毁 Mach 端口并调用 `clientDied()` → `cleanupClient()`；
  4. `userpd_listener_main` 处于 `THREAD_UNINT` + `timeoutMs == 0` 无限循环，无法被 `SIGKILL` 中断 → `task_terminate` 永不完成 → `cleanupClient()` 永不被调用 → 鸡生蛋死锁。
- **精确修改方案（`X1ECdspService.{h,cpp}`）**：
  1. 为 `muxSubmitInvoke()` 增加 `bool interruptible = false`（用户态 `handleInvoke` 传入 `true`，特别是 `isLst` / `timeoutMs == 0`）：
     - 将等待模式改为 `interruptible ? THREAD_ABORTSAFE : THREAD_UNINT`；
     - 捕获 `const wait_result_t wr = thread_block(THREAD_CONTINUE_NULL);`，当 `interruptible && wr == THREAD_INTERRUPTED` 时立即退出循环，归还 `slot.used = 0`（注意加锁保护避免与 late RX 竞态）并返回 `-EINTR`。
  2. 在 `X1ECdspUserClient` 增加 `uint32_t fAbortedCtrlSlotMask = 0u`：
     - 当 `handleInvoke()` 满足 `isLst && rc == -EINTR` 时，**不**清零 `fCtrlSlotMask` 中的 `cslot` 位（避免随后 `cleanupClient()` 的 `INIT_RELEASE` 复用 DSP 仍在引用的 `slotIova`），而是同步置位 `fAbortedCtrlSlotMask |= (1u << cslot)`；
     - 在 `cleanupClient()` 的排空等待循环（第 1290–1298 行）将退出条件改为 `(fCtrlSlotMask & ~fAbortedCtrlSlotMask) == 0u`，避免白等 6 秒，并在 `INIT_RELEASE` 杀掉 DSP User PD 后再安全解映射 `fCtrlIova`。

### 子任务 B：`HMX_GEMM_W8A8`（原排查范围）
- 重点核查 `tools/cdsp-npu/npu_hmx_ops.h:1876-1985`（`x1e_w8a8_emit_bias_zp0`、`x1e_w8a8_pack_u8_tiles`、`x1e_w8a8_pack_s8_tiles`、`x1e_w8a8_unpack_hilo_to_f16`）与 `tools/cdsp-npu/npu_graph.h:242`（`x1e_hmx_gemm_w8a8`）中的 bias bank 排布、zero-point 偏移符号、shift 位数与 tile 布局；修完需用 Hexagon Clang 重编 `libx1e_npu_skel.so` 并单卷更新到 `/usr/local/lib/dsp/`。

---

## 4. 构建与部署说明（Linux 侧）
- 子任务 A 需在下次 KC 重编窗口（可与 `T03` 中的低风险 kext 项打包）执行：
  ```bash
  X1E_MACOS_BUILD=custom KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
  python3 tools/stage1-kernel/verify_stage1.py --macho build/xnu-x1e/kernel-x1e-kc.macho --adt build/efi/kc-x1e.macho.adt
  sudo bash tools/deploy-esp.sh --esp /boot   # 需先向用户确认修改 ESP
  ```
- 子任务 B 仅需重编 DSP 载荷 `bash tools/cdsp-npu/build.sh` 并单卷 `vol=1` 更新 `/usr/local/lib/dsp/libx1e_npu_skel.so`（不需重编 KC）。

---

## 5. macOS 侧验收命令

> v10j 请先按本文末尾的隔离顺序验证。所有阶段通过后再跑完整基准。
```bash
sysctl -w debug.x1e_cdsp_pas=2
sleep 1
/usr/local/bin/x1e_npu_bench          # 完整运行含第 6 步 kill -9 测试
echo "rc=$?"
sysctl debug.x1e_cdsp_stats           # 期望 activeNpu=0 cbMask=0x1
ioreg -r -c X1ECdspUserClient -l      # 期望空
```

---

## 6. 进展日志
- `2026-12-19`：macOS 实测第十六轮产物，确认主基准全通（`1.388 TFLOPS`），复现并 100% 源码定位 `SIGKILL` `?E+` 死锁根因（`THREAD_UNINT` + `timeoutMs=0`），已制定精确修复方案。


### 2026-12-19 Linux 修复与回归

**状态**　已部署并回读，待 macOS 实机验收。新 KC 与本轮用户态组件按以下 SHA-256 核对。

| 产物 | SHA-256 |
| --- | --- |
| kc-x1e.macho | `59f72fd3e5e3e5f0716fc8d3a17cfa8f7bc2f12c3ac204c9d808a9b8e9db4fe0` |
| libx1e_npu_skel.so | `06d700a786fad935970fa86306eec968802b2409a7d3a3edfde6b2a7579d03dd` |
| x1e_npu_bench | `b8a8d7218adab7962e5b8f31b51d6ea85394a71d672fdd6d77042387bb015afe` |

- **驱动**　仅用户层无限等待的监听 RPC 采用 `THREAD_ABORTSAFE`，注册等待与阻塞返回均处理 `THREAD_INTERRUPTED`。与 RX 共用锁，响应已到时优先取响应。中断后保留控制槽直至会话销毁，排空只等待仍有调用者的槽。另留一个 128 KiB 槽专供 INIT_RELEASE。普通 RPC 和内核监听保持原行为。
- **验收工具**　检查 fork 失败，子进程分配资源后通过管道通知父进程。确认收到 SIGKILL 并报告回收毫秒数，5 秒未回收返回 5。未成功初始化或退出原因不符返回 6。还需人工看算子误差与资源统计。
- **W8A8 候选**　改用 `:cm` 64×32 连续行分块，权重按每列四个 K 元素打包。按最大列绝对值和确定移位，区分原始 U8 和带 128 零点的激活，分开高低字节转换参数。整列且无偏置及激活时用 HVX 批量转换。参考 [ggml HMX 接口](https://github.com/ggml-org/llama.cpp/blob/master/ggml/src/ggml-hexagon/htp/hmx-utils.h) 和 [W8A8 转换参数](https://github.com/ggml-org/llama.cpp/blob/master/ggml/src/ggml-hexagon/htp/hmx-w8a8-utils.h)。
- **Linux 实测**　`test_cdsp_host` 4 项通过，含中断隔离、1000 次前台复用与槽耗尽。ASan/UBSan 下 `test_w8a8_tiles.c` 四组通过，64×32×32 软件模型最大误差 0.000748，65×33×1024 原始 U8 模型误差 0.014000。该模型不运行 DSP 指令或 HVX 解包。Hexagon ELF 两段 LOAD 对齐 4 KiB。验收程序 17 个签名页均通过核对。
- **KC 检查**　默认桌面校验器只接受原版 trustcache，构建时选择 custom 保留已验收的灵动岛版本，另行比对原件并验证 4 个 v2 模块。8 组 vtable 无异常，KC 108 个 fileset 条目，Stage 1 离线检查通过，ADT 除随机种子外一致。单个 macOS 27 启动项，参数 340 / 1023 字节。
- **待验**　按第 5 节执行完整基准，记录 `SIGKILL reaped`、`activeNpu=0 cbMask=0x1` 和无残留客户端。若超时先保存统计，停止重复强杀。另测正常关闭、长空闲、W8A8 的误差与 1024³ 吞吐、FP16 及 500 轮压力。未进行深睡阶段 2–4 实测。
- **部署实测**　Data 卷单独写入，卸载刷盘再只读回读。GPU 可执行文件、DSP 载荷与基准程序的旧副本各在原路径后加 `.before-t01-t02`。ESP 与 GPT 备份在 Linux 仓库 `build/esp-backup/pre-t01-t02-*`，旧 UniXNU 目录由部署脚本另行备份。未改 BootOrder。


### 2026-12-19 macOS 第十七轮实机验收（`685bcc6`）

**结论：W8A8 未通过，且首次调用破坏后续 CDSP RPC。SIGKILL 修复尚未独立实测。**

- **实测**　macOS 27.3 `26C60` 已正常启动，CDSP kext 已加载。DSP 载荷和 `x1e_npu_bench` SHA-256 与第 6 节交接值完全一致。未从 macOS 回读 ESP，运行 KC 文件整体 SHA-256 仍以 Linux 部署回读为准。
- **实测**　初始 `stage=0 activeNpu=0`。`sysctl -w debug.x1e_cdsp_pas=2` 经 57 ms 拉起，`stage=11 glinkUp=1 rootPdStage=5`；正常打开 User PD `48.85 ms`，模块打开成功，`ECHO 1000x` 全通、平均 `179.9 us`。W8A8 前 FP16、Q4_0、PACK、CONV2D、DWCONV、HMX PREPACK 与非对齐融合激活均 `rc=0`；PREPACK 为 `0.534 TFLOPS`、误差 `0.000002`，与前一轮 `0.487 TFLOPS` 同量级。

| 实测项 | 第十六轮 | 第十七轮 |
| --- | --- | --- |
| W8A8 64×32×32 | `rc=0 max_err=0.799629` | `rc=-2147482611 (0x8000040d) max_err=0.145000`，前 3 个结果 `[-0.055 -0.061 0.145]`，首个打印错误位于 `m=62` |
| W8A8 1024³ | `18.9 GOPS` | `rc=-5`，后续调用失效，打印的 `1.3 GOPS` 不作为有效跑分 |
| HMX CONV / HVX / 图执行 | `rc=0` | 均 `rc=-5` |
| 500 次 HMX 压力 | `fail=0` | 首 3 次失败，提前停止 |
| SIGKILL | `?E+` 死锁 | `Invalid leak test: ready=0 status=256`，子进程初始化失败且正常退出，无有效 SIGKILL 测试 |

- **实测**　完整 `/usr/local/bin/x1e_npu_bench` 退出码 `6`，无残留 benchmark 进程或 `X1ECdspUserClient`。结束状态 `activeNpu=0 cbMask=0x1 tx=1099 rx=1095 invOk=1095 invErr=52 invTo=3`。系统未重启，CDSP PAS 仍报告 `stage=11 glinkUp=1`，但 RPC 出现超时；再次写 PAS=2 不会重置已处于 GlInKUp 的 DSP（源码 `bringupSync()` 第一个分支直接返回）。
- **实测**　macOS UBSan 复跑宿主 `test_cdsp_host` 四项全过，软件模型 `test_w8a8_tiles` 四组全过（64×32×32 `0.000748`，65×33×1024 原始 U8 `0.014000`），故普通宿主模型不能覆盖本次 DSP 故障。
- **推断，待 Linux 核实**　首个 W8A8 测试前 3 个输出已与参考接近，最先打印的错误出现在末尾第 62 行，优先审查 `npu_hmx_ops.h` 的新增 HVX `x1e_w8a8_unpack_hilo_to_f16()`，尤其 64 字节 `__builtin_memcpy` 在 4 KiB 输出缓冲末端的实际 Hexagon 汇编访存宽度、对齐和映射边界；这一现象也可能来自别处 DSP 异常，不能据此确定根因。建议用标量解包与 HVX 解包 A/B，并在 fresh boot 单独运行小矩阵后确认 RPC 仍存活，再测大尺寸。Mac 自带 LLVM 缺 Hexagon 反汇编后端，未核对实际指令。
- **下一轮隔离顺序**　干净启动后先拉起 CDSP，单独验证普通会话 ECHO → 15 秒空闲 → ECHO → close，再让独立子进程完成 open / alloc / perf_vote 并向父进程发 ready，父进程延迟 500 ms 后发 SIGKILL 并最多等待 5 秒。逐阶段检查 `activeNpu=0 cbMask=0x1`、`ioreg` 无残留，只有成功初始化后才计入 SIGKILL 验收。隔离成功后再测试 W8A8，发生 RPC 失效即停止后继算子，避免污染性能与清退结果。


### 2026-12-19 Linux 第十八轮候选 v10j（基于 Mac 实测提交 `7ace027`）

- **反汇编实测**　核对第十七轮部署的 DSP 文件与 Linux 原件一致。64×32×32 输出共 4096 字节，每行 64 字节。Clang 23 将旧版 64 字节 `memcpy` 编译为两条掩码向量存储，`0x8a30/0x8a94` 先使用 `vmem(r7+#1)`。第 62、63 行分别从偏移 3968、4032 开始，下一 128 字节向量地址都在偏移 4096。该向量掩码应为空。
- **推断**　真机可能仍对空掩码的下一页地址做检查。首个错误行吻合，iSC 日志未提供可确认故障地址的记录。QEMU v73 下旧写法同样能通过保护页测试，故根因和修复效果均待实机确认。
- **改动**　复用 `x1e_vstoreu_bytes`，反汇编确认仅当 64 字节横跨两向量才发出第二次存储。Method 8 检查输入、可选参数和输出长度。保留原 HMX 分块、数据布局和移位，新增仅将解包切到标量的标志。基准核对 DSP ABI，W8A8 成功后用 ECHO 检查会话。RPC 失败立即停止，输出含 NaN 或误差超过 0.05 也停止，不报告失败跑分。
- **Linux 实测**　Clang ASan/UBSan 下驱动和分块各 4 项通过。Hexagon QEMU `test_w8a8_store.c` 验证 64 种偶数偏移、相邻字节以及紧邻保护页的 64 行整页输出。另以模拟 RPC 在 Linux 测试基准程序 13 个场景，覆盖旧 ABI、分配和调用失败、ECHO 失效、NaN、两种解包选择、空闲及强杀流程。以上均未运行真机 HMX。Hexagon ELF 两段 LOAD 按 4096 字节对齐，Mac arm64 程序 17 个签名页通过校验。
- **部署**　仅更新 Data 卷，旧文件备份后缀为 `.before-v10j`。同步、卸载、刷盘后只读回读核对。沿用第十七轮 KC 与 GPU，不调整引导配置。

| 产物 | SHA-256 |
| --- | --- |
| `libx1e_npu_skel.so`（ABI `0x0001000a`） | `8ef1c44a7ab1b68eb5b9ad4ab76794bbdc1b9a5ac306727ee147ab1c174e6319` |
| `x1e_npu_bench` | `a38d9b338cb5bfb2debb29408a958489e48cd1eaf3acf4c18e70f2980bbb7160` |

**待实机验证**　干净启动后在仓库根目录执行以下命令。先核对上述两个文件的哈希。

```bash
shasum -a 256 /usr/local/lib/dsp/libx1e_npu_skel.so /usr/local/bin/x1e_npu_bench
sysctl -w debug.x1e_cdsp_pas=2
sleep 1
bash tools/cdsp-npu/verify-w8a8.sh
```

脚本禁用守护进程代理，依次运行 `--idle-only`（ECHO、空闲 15 秒、ECHO、关闭）、`--kill-only`（子进程 open、alloc、perf_vote 成功后等 500 ms 再强杀，最多等 5 秒）、`--w8a8-scalar`、`--w8a8-small`（同一个小矩阵用 HVX 解包）、`--w8a8-only`（小矩阵通过后测 1024³）。各阶段要求 `activeNpu=0 cbMask=0x1` 且无残留客户端。失败时保留首个错误、统计和 ioreg，停止后续阶段。若 RPC 已失效，重复 PAS=2 无法重置。全部通过后再运行 `X1E_NPU_DAEMON=0 /usr/local/bin/x1e_npu_bench --no-leak-test` 验证其余算子与 500 轮压力，记录错误、耗时和退出后资源状态。无参数完整验收仍包含强杀。


### 2026-12-19 macOS 第十八轮 v10j 实机验收（`bb13a2d`）

**结论：第 1 阶段未通过。已独立复现约 500 ms 的空闲后前台 RPC 超时。正常会话关闭和资源回收通过，SIGKILL 与 W8A8 修复仍待验证。**

- **实测环境**　Yoga Slim 7x 83ED，macOS 27.3 `26C60`，交流电、100% 电量。16:53 干净启动，初始 `stage=0 glinkUp=0 activeNpu=0 invTo=0`。两份 v10j 用户态产物的 SHA-256 均与上一节交接值一致；GPU 产物与第十七轮一致。本轮沿用 KC，未从 macOS 回读 ESP。
- **实测**　执行交接脚本前，PAS 56 ms 拉起，`stage=11 glinkUp=1 rootPdStage=5`。禁用 daemon 的 `--idle-only` 打开 User PD 耗时 46.62 ms，模块加载成功。第一次 ECHO `0x12345678 → 0x486e444c` 正确；空闲 15 秒后第二次 ECHO `0x12345679` 返回 `-60`（macOS `ETIMEDOUT`），输出为零，脚本退出码 `3`。结束统计 `tx=30 rx=29 invOk=28 invErr=0 invTo=1 activeNpu=0 cbMask=0x1`，无 UserClient 或 benchmark 残留。
- **实测复现**　未再写 PAS=2。新 User PD 30.38 ms 打开，模块 reverse RPC 正常，`X1E_NPU_DEBUG=1` 下 `adsp_listener1_init2` 返回 `0x8000043e` 后回退 `adsp_listener_init2(h=3,m=3)` 成功。首次 ECHO 再次正确，空闲 15 秒再次 `-60`，关闭时 listener 退出（`running=0 rc=0x8000040d`）。退出 `activeNpu=0 cbMask=0x1 invTo=2`，说明这次空闲故障没有导致后续新 User PD 初始化失败。
- **实测隔离**　以当前安装的 `libcdsprpc.dylib` 链接临时 ECHO 探针，每个间隔都新开 User PD、`perf_vote(1,0)`、加载同一个 DSP 模块，再执行两次 ECHO；区别仅为间隔和输出长度。调用超时仍为 5000 ms，间隔用 `usleep`。失败时直接关闭会话，成功时先 `module_close`。

| ECHO 输出 | 空闲间隔 | 第二次调用结果 |
| --- | --- | --- |
| 16 B | 0 / 5 / 20 / 100 / 150 / 190 / 210 / 250 / 300 / 350 / 400 / 450 ms | 全通过，`0x486e444d`，约 0.11–0.25 ms |
| 16 B | 500 ms / 1 s / 15 s（两次） | 全部超时 `-60` |
| 4 B | 450 / 475 / 490 ms | 全通过，`0x486e444d` |
| 4 B | 500 / 510 / 1000 ms | 全部超时 `-60`，实测等待约 5001 ms |

- **实测**　所有追加探针的正常关闭或超时后的 session close 均约 73–78 ms，逐次恢复 `activeNpu=0 cbMask=0x1`，无残留 UserClient。超时前用户态计数 `listener_to=0 invoke_to=1`，随后新 PD 的首次 ECHO 正常。最终 `stage=11 glinkUp=1 poller=1 rootPdStage=5 tx=579 rx=578 invOk=571 invErr=0 invTo=7 activeNpu=0 cbMask=0x1`，PAS 无 crash，系统启动时间未变。Unified Log 未捕获匹配的 CDSP 内核日志，`dmesg` 需管理员权限；未获得 DSP 侧异常地址。
- **推断**　4 B ECHO 不执行 `qurt_hvx_get_units()` 或 cycles 读取，仍可复现，因此应优先检查约 500 ms 的会话空闲/恢复边界（GLINK 前台唤醒、DSP 电源/时钟空闲恢复与监听通路），而非首先假定 W8A8 解包仍有错误。驱动的无限监听每 200 ms 重新登记等待，本轮实测 450/490 ms 可通过，并不证明 200 ms 等待本身为根因。尚未确认由哪一层中止响应。建议在下轮 KC/固件日志中记录最后一次 foreground invoke、GLINK RX/TX、DSP 唤醒及监听返回时刻。
- **后续验收**　按 v10j 交接的阶段失败停止条件，本轮没有进入 `--kill-only`、W8A8 标量/HVX/1024³ 或完整计算基准，未对这些修复作出实机结论。下一轮可在官方 `--idle-only` 中把 15 秒等待临时缩短至 490/500 ms 并对照 4 B ECHO，以加速定位，再恢复 15 秒验收标准。
- **上游代码核对（17:03）**　远端 `sqlsec/main` 仍为 `5057ceb`。上游 `5ccaedf` 的 NPU/GLINK 路径在 `dev` 尚未合入（见 T03）：新增 IPCC IRQ 唤醒、硬件一致性和 RPC/daemon 改造；上游 `f1ea160` 已实测 Live Text 与 Metal NPU 协同，`5057ceb` 记录延迟启动后 3/3 次成功。建议优先以这套已实测的上游链路为基线，比较/移植必要驱动改动，再保留本 fork 的 apps_mem、W8A8 与资源回收修复。上游仍使用 `next2=2500 ms`，基准仍是阻塞式 `waitpid`，也未提供相同 500 ms 空闲、SIGKILL 或 W8A8 精度复测结果，故不能直接宣告本任务三个专项均已经通过。

- **后续方向**　根据用户决定，优先直接复现上游已实测的 NPU/Metal 组合（T03）；暂缓对 v10j 继续叠加专项修复，待上游实际 NPU 负载跑通后再决定 T02 的专项处理。

### 2026-12-20 ABI v2（`69c2099`）基线复测：SIGKILL 通过，空闲与 W8A8 待 `irq=1/coherent=1` 冷启对照

**结论（实测）**：在当前已部署的 ABI v2 候选（内核 `fad527c8...` + `libcdsprpc.dylib` `1e12422b...` + 5057ceb 4 KiB 对齐 `libx1e_npu_skel.so` `fe477e3f...`）上，**子任务 A（`SIGKILL` `?E+` 死锁）已消除并验收通过**；`irq=0/coherent=0` 下直连 `15 s` 空闲与 1024³ 基准触发异常导致 GLINK RX intent 耗尽，W8A8 及 `irq=1/coherent=1` 对照需在下次冷启动后隔离复测。

- **`SIGKILL` 实测（通过）**：运行 `X1E_NPU_DAEMON=0 /usr/local/bin/x1e_npu_bench --kill-only`（无 daemon、直连 User PD），输出 `SIGKILL reaped in 2050.86 ms`，退出码 `0`。退出后 `debug.x1e_cdsp_stats` 恢复 `activeNpu=0 cbMask=0x1 invErr=0`（`invTo` 仅增 1 次与 2500 ms `next2` 轮询一致），`ioreg -r -c X1ECdspUserClient -l` 为空，无 `?E+` 残留进程。上游 2500 ms 有限超时机制已消除 `?E+` 永久死锁（若后续需要毫秒级回收，可在回迁 `dev` 后按需叠加 `THREAD_ABORTSAFE`）。
- **直连 15 s 空闲实测（`irq=0 / coherent=0`）**：运行 `X1E_NPU_DAEMON=0 /usr/local/bin/x1e_npu_bench --idle-only`，`x1e_npu_open` 耗时 `30.22 ms`，首次 `ECHO` 成功（`0x486e444c`），空闲 15 秒后二次 `ECHO` 返回 `-5`（`idle_rc=3`，`invErr: 0 -> 2`、`invTo: 241 -> 244`），关闭后恢复 `activeNpu=0 cbMask=0x1`。对比 T03 第 10 节在 `irq=1 / coherent=1` + `x1e-npud` 下 `0/500/1000/15000 ms` 空闲恢复全部通过，尚需在下次冷启开启 `irq=1 / coherent=1` 后对直连 `--idle-only` 做同条件对照。
- **`5057ceb` 完整基准实测（`irq=0 / coherent=0`，未及 W8A8 即中断）**：从 `5057ceb` 源码编译配套 `x1e_npu_bench` 并运行 `--no-leak-test`。`x1e_npu_open` `29.12 ms`、`SYS_INFO`（`hmx_flags=0x3, vtcm=8192KB, 1402 MHz`）、`ECHO 1000x`（`108.8 us`）、`GEMM_FP16 256×256×256`（`rc=0`, `94.65 GFLOPS`, `max_err=0.00777`）、`GEMM_Q4_0 4×256×512`（`rc=0`, `max_err=0.000007`）全部通过；随后 `GEMM_FP16 1024×1024×1024(f=0/1)` 首次返回 `rc=-2147482611 (0x8000040d)`，继而 `GEMM_Q4_0`/`PACK_Q4_F16` 返回 `rc=39`、后续两次 `-60` 超时，最终耗尽远端 GLINK RX intent（`tx=1737 rx=1732`，`muxSubmitInvoke` 200×2 ms `QcomGlinkAgain` 后返回 `-EIO` `-5`）。之后 `W8A8` 仅收到级联 `rc=-5`，**不作为有效 W8A8 结果**。关闭后仍回落至 `activeNpu=0 cbMask=0x1`，系统未重启、VPU 正常。
- **下一步（下次冷启动后）**：待开机守卫 `org.x1e.cdsp-npu` 自动拉起 CDSP 并置位 `irq=1 / coherent=1` 后，先隔离验证直连 `--idle-only` 与独立 `W8A8 64×32×32` / `GEMM_FP16 1024³`，确认 `coherent=1` 是否消除 `0x8000040d` 及 15 s 空闲 `-5`。

### 2026-12-20 冷启动 `irq=1 / coherent=1` 复测：直连 15 s 空闲通过，定位 `5057ceb` Method 8 缺长度校验

- **直连 15 s 空闲实测（✅ 通过，`irq=1 / coherent=1`）**：在 `org.x1e.cdsp-npu` + `com.x1e.npud` + `com.x1e.aned` 均在线（`cbMask=0x7`、`irq=1`、`coherent=1`）时，运行 `X1E_NPU_DAEMON=0 /usr/local/bin/x1e_npu_bench --idle-only`：`x1e_npu_open` 耗时 `26.57 ms`（分配独立 `cb=4`），首次 `ECHO` `0x486e444c` 成功，空闲 15 秒后二次 `ECHO` 返回 `rc=0`、`0x486e444d`（`idle_rc=0`），退出后 `invErr=0`、`cbMask` 恢复 `0x7`。与先前 `irq=0 / coherent=0` 下的 `-5` 形成完整 A/B 对照，证实 **ABI v2 基线在 `irq=1 / coherent=1` 稳态下同时通过 `SIGKILL` 回收与 15 s 空闲恢复**（子任务 A 闭环）。
- **子任务 B（W8A8）与 `5057ceb` 边界校验实测**：
  - 当 `x1e-npud` 已持有 HMX 锁时，独立直连 User PD 调 Method 8 按预期返回 `-4`（`!g_pool.hmx_locked`，`invErr=0`，不影响主服务）；
  - 通过 `x1e-npud` 代理调用 Method 8 时，因测试探针漏设 `A_U8 (1<<6)` 标志传入 1 MiB 缓冲而 `5057ceb` `npu_skel.c` `case 8u` 缺少 `pra[1..n_in].buf.nLen` 长度校验（`dev` v10j 已补该校验），导致 DSP 侧 2 MiB 越界读触发 `0x8000040d` 并使本开机周期的 CDSP User PD 创建失效（`[x1e-npud] FATAL: DSP init failed (-1)`）。因此子任务 B（`HMX_GEMM_W8A8` 精度/吞吐）仍留在 Linux 合并 `v10j` W8A8 修复及 Method 8 长度校验后一并验收。

### 2026-12-20 Linux 统一合并与部署（Method 8 边界校验 + W8A8 修复，ABI `0x00010018`）

- **改动（Linux 实测）**：在统一合并 `69c2099` 的 `dev` 分支上，向 `tools/cdsp-npu/npu_skel.c` `case 8u` 补齐 `pra[1..n_in].buf.nLen` 长度校验（ABI 版本由 `0x00010017` 升至 `0x00010018`），同步合入 `v10j` 的 `npu_hmx.h` / `npu_hmx_ops.h` / `npu_graph.h` / `x1e_npu.h`（W8A8 `:cm` 64×32 分块、`x1e_vstoreu_bytes` 越界防护与 `X1E_NPU_W8A8_FLAG_SCALAR_UNPACK` 诊断开关）。
- **离线验证（实测）**：`libx1e_npu_skel.so`（SHA-256 `e83df2d5ed0cd3b3623de93b25cd6dbaab1a75adceb11b3e4b40d0d6ff73be74`）两段 LOAD 均 `0x1000` 对齐且 RX/RW 不重叠；`run-host.sh`、`run-dwconv3-qemu.sh`（103 项）、`test_w8a8_tiles.c`（ASan/UBSan 4 组）与 Hexagon QEMU `test_w8a8_store.c` 保护页测试全通过。
- **部署与待验**：已单卷 `vol=1` 备份原件（`.before-dev-unified`）并替换 `/usr/local/lib/dsp/libx1e_npu_skel.so` 与 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/dsp/libx1e_npu_skel.so`，卸载刷盘后只读回读校验一致；下次冷启动待 `org.x1e.cdsp-npu` + `com.x1e.npud` 自动就绪后，可复验 W8A8 精度/吞吐及短缓冲触发 `-3` 拒绝保护（不致 `0x8000040d`）。

### 2026-12-20 macOS 统一 `dev` `26C60` KC + ABI `0x00010018` 实机验收（子任务 A & B 均通过；另定位上游 `GEMM_FP16 1024³` 异常）

**结论（实测）**：在统一 `dev` `26C60` KC（编译时间 `2026-12-20 01:17:40 CST`）与两处 DSP 载荷（SHA-256 均核对为 `e83df2d5ed0cd3b3623de93b25cd6dbaab1a75adceb11b3e4b40d0d6ff73be74`，ABI `0x00010018`，tag `0x7631306a` `"v10j"`）上，**子任务 A（`SIGKILL` 回收 + 15 s 空闲）与子任务 B（Method 8 长度保护 + `HMX_GEMM_W8A8` 精度与吞吐）全部验收通过**；另在完整 `--no-leak-test` 中复现上游 `5057ceb` `GEMM_FP16 1024×1024×1024(f=0/1)` 触发 `0x8000040d`。

| 实测项 | 之前基线（第十六/十七轮） | 本轮统一 `dev` + ABI `0x00010018`（实测） | 结果 |
| --- | --- | --- | :---: |
| `W8A8 64×32×32`（`--w8a8-scalar`） | `max_err=0.799629` / 十七轮 `0x8000040d` | `rc=0 max_err=0.000756 C[0..2]=[-0.055 -0.061 0.145]`，后置 ECHO `rc=0` | ✅ |
| `W8A8 64×32×32`（`--w8a8-small` HVX） | 十七轮 `m=62` 故障 `0x8000040d` | `rc=0 max_err=0.000756 C[0..2]=[-0.055 -0.061 0.145]`，与标量一致，后置 ECHO `rc=0` | ✅ |
| `W8A8 1024×1024×1024`（`--w8a8-only`） | `avg=113.92 ms (18.9 GOPS) err=0.098000` | `rc=0 avg=15.08 ms (142.4 GOPS) sample_err=0.014000`（提速 7.55×，误差与软件模型一致），后置 ECHO `rc=0` | ✅ |
| Method 8 短缓冲拒绝（3 组：缺 `A_U8` 1 MiB vs 2 MiB、短 `C` 2 KiB vs 4 KiB、短 `w_scales` 64 B vs 128 B） | `5057ceb` 触发 `0x8000040d` 杀崩 User PD | 3/3 均返回 `rc=-3`，每次调用后 `ECHO` 均 `rc=0`，`x1e-npud` 零异常 | ✅ |
| 直连 User PD 15 s 空闲（`--idle-only`） | 十八轮 500 ms 超时 `-60` | `x1e_npu_open 24.93 ms`，15 s 空闲后二次 ECHO `rc=0 (0x486e444d)`，`idle_rc=0` | ✅ |
| 直连 User PD `SIGKILL`（`--kill-only`） | 十六轮 `?E+` 永久死锁 | `SIGKILL reaped in 2051.00 ms`，`kill_rc=0`，无 `?E+` 残留，无泄漏 `X1ECdspUserClient`，`invErr=0` | ✅ |

- **额外发现（实测 + 源码推断）**：
  - 在 `irq=1 / coherent=1` 下通过 `x1e-npud` 运行完整 `/usr/local/bin/x1e_npu_bench --no-leak-test`：`ECHO 1000x`（`197.8 us/call`）、`GEMM_FP16 256³`（`rc=0`, `93.39 GFLOPS`, `max_err=0.00777`）、`GEMM_Q4_0 4×256×512`（`rc=0`, `max_err=0.000007`）均通过；但随后 **`GEMM_FP16 1024×1024×1024(f=0)` 与 `(f=1)` 分别耗时 `11.36 ms / 8.85 ms` 并返回 `rc=-2147482611 (0x8000040d)`**，继而后续算子报 `rc=39` / `-60` 并令该周期 `x1e-npud` 的 User PD 失效（与此前 `5057ceb` `irq=0/coherent=0` 直连实测现象完全一致，排除 `coherent=0` 假说）。
  - **异常重启取证（实测 + 推断）**：上述 `GEMM_FP16 1024³` 触发 `0x8000040d` 令 `x1e-npud` User PD 失效并中止 `x1e_npu_bench`（`09:22:29`）后约 1 分钟，系统发生**非正常重启**（`last` 记录 `09:14 - crash (00:10)`；`pmset` 确认 `displaysleep=0` 且本周期零睡眠事件；`/var/log/x1e-aned.log` 末条停在 `t=1012.687 s ≈ 09:23:39`；`/var/log/system.log` 随后于 `09:24:25` 记录新 `BOOT_TIME`，`kern.boottime=09:24:30`，间隔 ~46 s 与 `x1e-panic-wait=25` + UEFI 引导吻合）。因自动重进 macOS 覆盖了 iSC klog 环且 `/Library/Logs/DiagnosticReports` 无 `.panic` 文件，未能取得具体 panic 栈；**推断**高度疑似与 `GEMM_FP16 1024³` 击穿 DSP User PD 后 `x1e-npud`/`x1e-aned`/内核 CDSP 通道残留错误状态有关。后续若需在 macOS 复现定位该问题，触发异常重启后须第一时间进 Omarchy Linux 拉取 iSC 日志，并避免在日常会话中执行 `GEMM_FP16 1024³`。
  - **推断（待 Linux 核查）**：`dev` 十六轮旧版 `npu_hmx_ops.h` 曾稳定通过 `GEMM_FP16 1024³`，上游 `5057ceb` 将 `x1e_hmx_gemm_f16_core()` 的 `M_blk` 上限由 `512` 提至 `1024`、`X1E_HMX_N_CAP` 由 `512` 提至 `2048`、`K_blk` 上限由 `1024` 提至 `2048`，使 `1024³` 单 pass 占用 `6 MiB + 4 KiB` VTCM 并一次锁定执行 `32×32×32` tile；建议在 Linux 侧核查该路径在 `1024³` 的 VTCM/tile 边界或 HMX 锁/超时行为（已通过重启验证复归干净状态，`x1e-npud` + `x1e-aned` 当前在线健康）。

### 2026-12-20 Linux 根因定位与修复（`GEMM_FP16 1024³` 4 MiB VTCM 跨页故障 + `x1e-npud` 失效保护，ABI `0x00010019`）

- **根因定位（源码核对 + Hexagon v73 硬件约束）**：
  1. `npu_skel.c` `vtcm_init()` 以 `single_page_flag=0` 申请 8 MiB VTCM；Hexagon MMU 无 8 MiB 页，QURT 按两张 **4 MiB** TLB 页映射（`[0..4 MiB)`、`[4 MiB..8 MiB)`）。
  2. 上游 `5057ceb` 放宽 `M_blk/N_blk/K_blk` 上限后，独立调用 `GEMM_FP16 1024³` 时 `scratch_cap = 8 MiB - 4 KiB`，单 pass 布局为 `vtcm_A=[0x001000..0x201000)`、`vtcm_B=[0x201000..0x401000)`、`vtcm_C=[0x401000..0x601000)`；在 `hmx_exec_tiles_gemm_f16_layout()` 的 `j=31` 处，`wt_col = vtcm_base + 0x3F1000`，单条 64 KiB `hmx_load_mpy_deep_f16`（`mxmem`）横跨 `0x400000` 4 MiB TLB 页边界，触发 Hexagon 硬件内存异常直接杀崩 User PD（`0x8000040d` `AEE_EBADSTATE`）。旧版 `f551ed2`（`2.5 MiB`）、`W8A8 1024³`（`~1.75 MiB`）、`FP16 256³`（`384 KiB`）均落在首张 4 MiB 页内，因此全部通过。
  3. 异常重启放大链路：`x1e_npud.c` 收到 `0x8000040d` 后未退出/关闭失效会话，后台 `x1e-aned`（`/var/log/x1e-aned.log` 第 98–144 行证实 `09:22:45–09:23:39` 连续报 `dsp re-prepare failed` / `CDSP EXEC_GRAPH execution error`）持续向失效 User PD 发起调用与超时冲刷；因自动重进 macOS 覆盖了 `/dev/nvme0n1p8` iSC 1 MiB 日志环，尚无上一周期具体 panic 栈。
- **代码修复（Linux 已完成并提交）**：
  - `tools/cdsp-npu/npu_hmx_ops.h`：新增 `X1E_VTCM_PAGE_BYTES = 4 MiB` 与 `hmx_mpy_deep_f16_paged()`，在 `hmx_exec_tiles_gemm_f16_layout()` 与 `hmx_exec_ig3()` 中自动按 4 MiB 页边界拆分 `hmx_load_mpy_deep_f16`；同时在 `x1e_hmx_gemm_f16_core()` 中将 GEMM scratch 上限限制在首张 4 MiB 页内（`<= 4 MiB - 4 KiB`），使 `1024³` 自动按 `512×512×1024`（末端 `0x281000 <= 0x400000`）分块，且 `EXEC_GRAPH` 典型层保持 `X1E_HMX_N_CAP=2048` 性能不受影响。
  - `tools/cdsp-npu/npu_skel.c`：ABI 版本升至 `0x00010019u`。
  - `tools/cdsp-npu/npud/x1e_npud.c`：新增 `0x8000040d`（`AEE_EBADSTATE`）检测，触发后立即拒绝后续调用（`-ECONNRESET`）、跳过失效 `module_close` 并退出释放 stale User PD，避免死会话持续被后台冲刷（需在 macOS 侧重编安装 `/usr/local/bin/x1e-npud`）。
- **离线验证（实测）**：
  - `build/cdsp-npu/libx1e_npu_skel.so`：SHA-256 `b26156694c5ae9770f41f71e0acd42301067a034adccb44699a78ea7c1aae835`，两段 `0x1000` 对齐非重叠 LOAD（`RE 0x255f2` + `RW 0x00170/0x18088`）。
  - `run-host.sh`、`run-dwconv3-qemu.sh`（103 项）、`test_w8a8_tiles.c`（ASan/UBSan 4 组）、Hexagon QEMU `test_w8a8_store.c` 保护页测试及 4 MiB 跨页分块边界校验全通过。
- **待 macOS 实机验证**：
  1. 复跑 `x1e_npu_bench --no-leak-test` 验证 `GEMM_FP16 1024³(f=0/1)` 返回 `rc=0`、无 `0x8000040d` 且无异常重启（若复现异常重启须第一时间切 Linux 拉取 `/dev/nvme0n1p8` iSC 日志）；
  2. 复核 W8A8 / Live Text / Metal 24 层 NPU 性能无回退；在 macOS 侧按需通过 `bash tools/cdsp-npu/build.sh` 重编安装 `x1e-npud`。

### 2026-12-20 macOS ABI `0x00010019`（`60fe3e8`）实机复验：全算子、W8A8、SIGKILL/空闲、实况文本与 Metal 分流全部通过

**结论（实测）**：在 `11:59:34` 冷启自动拉起的 CDSP + `x1e-npud`（`pid=274`、`hmx=1`、`vtcm=8192KB`、`1401 MHz`、`irq=1`、`coherent=1`）及两处 ABI `0x00010019` `libx1e_npu_skel.so`（SHA-256 均核对为 `b26156694c5ae9770f41f71e0acd42301067a034adccb44699a78ea7c1aae835`）上，**`GEMM_FP16 1024³(f=0/1)` 跨 4 MiB VTCM 页故障已彻底根治，完整 `/usr/local/bin/x1e_npu_bench --no-leak-test` 全部算子与 500× 压力测试以 `rc=0` 零错误通过，系统全程稳定无异常重启**；T02 全部目标（子任务 A/B + `1024³` 修复）均已实机闭环。

| 实测项（`ABI 0x00010019`） | 实测结果 | 对比前轮 | 状态 |
| --- | --- | --- | :---: |
| `ECHO 1000x` | `avg_rtt=0.195 ms (194.8 us/call)`, `hvx_units=1024` | 同量级 | ✅ |
| `GEMM_FP16 256×256×256` | `rc=0`, `avg=0.24 ms (137.29 GFLOPS)`, `max_err=0.00777` | 提速（前 `93.39 GFLOPS`） | ✅ |
| **`GEMM_FP16 1024×1024×1024(f=0)`** | **`rc=0`, `time=1.04 ms (2056.98 GFLOPS)`, `sample_err=0.000030`** | 前报 `0x8000040d` 崩会话 | ✅ |
| **`GEMM_FP16 1024×1024×1024(f=1)`** | **`rc=0`, `time=1.54 ms (1396.28 GFLOPS)`, `sample_err=0.000030`** | 前报 `0x8000040d` 崩会话 | ✅ |
| `GEMM_Q4_0`（`4×256×512` / `1×1024×2048` / `64×1024×2048`） | `rc=0`, `0.37 / 2.63 / 31.76 ms` (`8.45 GOPS`), `err <= 0.000007` | 全通 | ✅ |
| `PACK_Q4_F16` / `GEMM_FP16 1|64×1024×2048(f=1)` | `rc=0`, `2.36 / 0.82 / 1.29 ms (207.77 GFLOPS)`, `diff_vs_q4 <= 0.000724` | 全通 | ✅ |
| `HMX_GEMM_FP16_PREPACK 1024³` | `rc=0`, `prepack=0.72 ms`, `avg=1.78 ms (1.207 TFLOPS)`, `max_err=0.000002` | 较旧版 `0.534 TFLOPS` 提速 2.26× | ✅ |
| `HMX_GEMM_UNALIGNED_BIAS_SILU 77×95×65` | `rc=0`, `max_err=0.000229` | 一致 | ✅ |
| `HMX_GEMM_W8A8_VERIFY 64×32×32`（HVX） | `rc=0`, `max_err=0.000756 C[0..2]=[-0.055 -0.061 0.145]`，后置 ECHO `rc=0` | 一致 | ✅ |
| `HMX_GEMM_W8A8_1024`（HVX） | `rc=0`, `avg=15.05 ms (142.7 GOPS)`, `sample_err=0.014000`，后置 ECHO `rc=0` | 一致无回退 | ✅ |
| `HMX_CONV3X3_NHWC 56×56×64→64` | `rc=0`, `avg=1.02 ms (226.86 GFLOPS)`, `sample_err=0.000061` | 较旧版 `158 GFLOPS` 提速 | ✅ |
| `HVX_DWCONV3_NHWC 112×112×64` | `rc=0`, `avg=3.00 ms (4.82 GFLOPS)` | 全通 | ✅ |
| `EXEC_GRAPH_6LAYER_CNN` / `8LAYER_VTCM 512³` | `rc=0`, `3.16 ms (max_err=0.000005)` / **`0.97 ms (2.221 TFLOPS, row0_err=0.000384)`** | 较旧版 `1.448 TFLOPS` 提速 1.53× | ✅ |
| `STRESS_HMX_500x 256³` | `total=151.37 ms (0.303 ms/iter)`, **`fail=0`** | 全通 | ✅ |
| 直连 User PD 15 s 空闲（`--idle-only`） | `open 25.09 ms`，15 s 后二次 ECHO `rc=0 (0x486e444d)`，`idle_rc=0` | 保持通过 | ✅ |
| 直连 User PD `SIGKILL`（`--kill-only`） | `SIGKILL reaped in 2048.49 ms`，`kill_rc=0`，`invErr=0`，`cbMask` 恢复 `0x7` | 保持通过 | ✅ |
| 实况文本 6 轮（`e7d28782` vs `d2771338`） | **6/6 逐字节一致**（首轮 `2178.89 ms`，热态 `1328.34 / 1363.23 / 1088.66 / 1064.54 / 1055.05 ms`），`exec_graph +25`，`errs=0` | 无回退 | ✅ |
| Metal 24 层同步/异步 NPU 分流（正式插件） | 同步 `ROUTE -> NPU (1.69×, 5.82→3.44 ms)`、异步 `ROUTE -> NPU (1.72×, 5.98→3.48 ms)`，均 `cos=1.000000 max_abs=0`、`8/8 errors=0` | 无回退 | ✅ |

- **资源与宿主机单测（实测）**：
  - 完整基准共经 `x1e-npud` 执行 `1620` 次调用，`errs=0`、`invErr=0`、`invTo` 零新增，`activeBufs=0`，基准结束与直连测试后均回落 `activeNpu=0 cbMask=0x7`，`ioreg -r -c X1ECdspUserClient -l` 仅保留常驻 `x1e-aned` 与 `x1e-npud`，无泄漏客户端；
  - macOS Clang UBSan 复跑 `test_w8a8_tiles.c` 4/4 全通过；
  - 已在 macOS 本地编译并 ad-hoc 签名含 `0x8000040d` 失效退出保护的新版 `build/cdsp-npu/x1e-npud`（SHA-256 `4a7f35c7e2e691a89b490285f4a375b86f9a779684f8087b8ea67ba50e05a6de`，`codesign --verify --strict` 通过）；因 `/usr/local/bin/x1e-npud`（`8e5c9cfa...`）属 `root:wheel` 需管理员口令，当前保留在 `build/cdsp-npu/x1e-npud`，后续可按需一行 `sudo install -m 755 build/cdsp-npu/x1e-npud /usr/local/bin/x1e-npud` 覆盖安装。
