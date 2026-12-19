# 已毕业（主链路）：Hexagon CDSP 45 TOPS NPU 拉起、`apps_mem` 与核心算子首通

> **覆盖模块**：`X1ECdspNpu` / `H11ANEIn` / `ANEDriver`、`X1EFastRpcCore`（`apps_mem`）、`libcdsprpc.dylib`、`libx1e_npu_skel.so`  
> **未完缺陷**：`SIGKILL` `?E+` 死锁修复与 `HMX_GEMM_W8A8` 排查见 `../todo/02-cdsp-npu-sigkill-hang-and-w8a8.md`；上游 `5ccaedf..5057ceb` Live Text / Metal 分流评估见 `../todo/03-upstream-sync-5057ceb.md`。

---

## 1. 关键里程碑与提交
- `142d970`：放开 `legacy` profile 默认编入 `X1ECdspNpu`（`X1E_ENABLE_CDSP=1`，开机零 MMIO 副作用）；Linux Hexagon Clang 编译 `libx1e_npu_skel.so`。
- `85e6406`：从本机 Windows `DriverStore` 提取同源 4 个 Hexagon ELF 运行库，并将 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn,cdsp_dtbs.elf,cdspr.jsn}` 对齐为与 `fastrpc_shell_unsigned_3` 同源的 **`CDSP.HT.2.9.c2-00033-HAMOA-1`**（消除 QuRT `0x8000054f` 版本错配，旧 `c1-00075` 保留 `.00075.bak`）。
- `74a2e60`：在 `X1EFastRpcCore.{h,c}` 与 `X1ECdspService.{h,cpp}` / `libcdsprpc.c` 补齐反向 RPC `remotectl_open("apps_mem")` 与 `X1ECdspMethodMemMap (10)` / `MemUnmap (11)`，`libx1e_npu_skel.so` 增加 `-Wl,-z,max-page-size=0x1000`，彻底打通 `module_open(libx1e_npu_skel.so)`。
- `a1625f6`：加固 `fSmmu` 并发锁保护、零拷贝 `outBufs` 调用前清缓存、`INIT_MMAP vaddrin=0`、`x1e_cdsp_pt_unmap_range()` 越界修复，并交叉部署新版 macOS 用户态库。

---

## 2. 实机基准成绩（2026-12-18 & 2026-12-19 实测）
- **拉起耗时**：`sysctl -w debug.x1e_cdsp_pas=2`（免 `sudo`）**56 ms**（`st=11, glinkUp=1, rootPdStage=5`）；`x1e_npu_open(unsigned=1)` `30.66–45.73 ms`；`module_open` `rc=0`。
- **硬件规格回读**：Hexagon v73 (`arch=0x73`)、`hvx_units=1024`、`vtcm_kb=8192`、`hmx_flags=0x3`、`hmx_lock_rc=0`、`dsp_mhz=1401–1402`。
- **核心算子成绩（`invOk=1651, invErr=0, invTo=0`）**：
  - `ECHO 1000x`：`0.155–0.169 ms`
  - `GEMM_FP16 1024×1024×1024`：`4.15–4.48 ms`（**`479–517 GFLOPS`**, `sample_err=0.000030`）
  - `HMX_GEMM_FP16_PREPACK 1024³`：`3.85–4.41 ms`（**`0.487–0.558 TFLOPS`**, `max_err=0.000002`）
  - `HMX_GEMM_UNALIGNED_BIAS_SILU 77×95×65`：`rc=0`（`max_err=0.000229`）
  - `HMX_CONV3X3_NHWC 56×56×64→64`：`1.46–1.47 ms`（**`158 GFLOPS`**, `sample_err=0.000061`）
  - `EXEC_GRAPH_6LAYER_CNN`：`2.83–2.87 ms`（`max_err=0.000005`）
  - `EXEC_GRAPH_8LAYER_VTCM 512³`：`1.48–1.55 ms`（**`1.388–1.448 TFLOPS`**, `row0_err=0.000384`）
  - `STRESS_HMX_500x 256³`：`224.6–264.0 ms`（`0.449–0.528 ms/iter`, **`fail=0`**）

> **当前单测备忘**：在 `T02` 修复 `SIGKILL` `?E+` 死锁前，若仅需复测主算子请运行 `/usr/local/bin/x1e_npu_bench --no-leak-test`。
