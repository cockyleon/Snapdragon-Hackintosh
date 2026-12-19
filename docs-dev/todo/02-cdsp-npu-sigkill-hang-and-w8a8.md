---
id: T02
title: Hexagon CDSP NPU SIGKILL ?E+ 死锁修复与 W8A8 精度/性能排查
status: todo
priority: P1
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: [vol=1]
files_touched:
  - tools/stage1-kc/native-cdsp/X1ECdspService.h
  - tools/stage1-kc/native-cdsp/X1ECdspService.cpp
  - tools/stage1-kc/native-cdsp/test_cdsp_host.cpp
  - tools/cdsp-npu/npu_hmx_ops.h
  - tools/cdsp-npu/npu_graph.h
updated: 2026-12-19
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

## 3. 根因实锤与精确改法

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

### 子任务 B：`HMX_GEMM_W8A8`（待 Linux 侧排查）
- 重点核查 `tools/cdsp-npu/npu_hmx_ops.h:1876-1985`（`x1e_w8a8_emit_bias_zp0`、`x1e_w8a8_pack_u8_tiles`、`x1e_w8a8_pack_s8_tiles`、`x1e_w8a8_unpack_hilo_to_f16`）与 `tools/cdsp-npu/npu_graph.h:242`（`x1e_hmx_gemm_w8a8`）中的 bias bank 排布、zero-point 偏移符号、shift 位数与 tile 布局；修完需用 Hexagon Clang 重编 `libx1e_npu_skel.so` 并单卷更新到 `/usr/local/lib/dsp/`。

---

## 4. 构建与部署说明（Linux 侧）
- 子任务 A 需在下次 KC 重编窗口（可与 `T03` 中的低风险 kext 项打包）执行：
  ```bash
  KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
  python3 tools/stage1-kernel/verify_stage1.py
  sudo bash tools/deploy-esp.sh --esp /boot   # 需先向用户确认修改 ESP
  ```
- 子任务 B 仅需重编 DSP 载荷 `bash tools/cdsp-npu/build.sh` 并单卷 `vol=1` 更新 `/usr/local/lib/dsp/libx1e_npu_skel.so`（不需重编 KC）。

---

## 5. macOS 侧验收命令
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
