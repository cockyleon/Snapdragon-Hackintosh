# 已毕业（主链路）：Hexagon CDSP 45 TOPS NPU 拉起、`apps_mem` 与核心算子首通

> **覆盖模块**：`X1ECdspNpu` / `H11ANEIn` / `ANEDriver`、`X1EFastRpcCore`（`apps_mem`）、`libcdsprpc.dylib`、`libx1e_npu_skel.so`  
> **未完缺陷**：无阻塞缺陷（`SIGKILL` `?E+`、`HMX_GEMM_W8A8`、Method 8 长度校验、`GEMM_FP16 1024³` 4 MiB VTCM 跨页故障、Live Text 6/6、Metal 24 层分流、SMMU `0x68` 修正、登录后 VPU 静默门禁与跨 `pd_mode=4` 深睡存活均已于 2026-12-20 验收闭环，过程归档见 `../archive/T02-cdsp-npu-sigkill-w8a8-fp16-20261220.md`、`../archive/T03-upstream-sync-5057ceb-20261220.md`、`../archive/T05-upstream-sync-f3b09b6-20261220.md` 与 `../archive/T06-deep-sleep-pr29-iicto-20261220.md`）。

---

## 1. 关键里程碑与提交
- `142d970`：放开 `legacy` profile 默认编入 `X1ECdspNpu`（`X1E_ENABLE_CDSP=1`，开机零 MMIO 副作用）；Linux Hexagon Clang 编译 `libx1e_npu_skel.so`。
- `85e6406`：从本机 Windows `DriverStore` 提取同源 4 个 Hexagon ELF 运行库，并将 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/{qccdsp8380.mbn,cdsp_dtbs.elf,cdspr.jsn}` 对齐为与 `fastrpc_shell_unsigned_3` 同源的 **`CDSP.HT.2.9.c2-00033-HAMOA-1`**（消除 QuRT `0x8000054f` 版本错配，旧 `c1-00075` 保留 `.00075.bak`）。
- `74a2e60`：在 `X1EFastRpcCore.{h,c}` 与 `X1ECdspService.{h,cpp}` / `libcdsprpc.c` 补齐反向 RPC `remotectl_open("apps_mem")` 与 `X1ECdspMethodMemMap (10)` / `MemUnmap (11)`，`libx1e_npu_skel.so` 增加 `-Wl,-z,max-page-size=0x1000`，彻底打通 `module_open(libx1e_npu_skel.so)`。
- `a1625f6`：加固 `fSmmu` 并发锁保护、零拷贝 `outBufs` 调用前清缓存、`INIT_MMAP vaddrin=0`、`x1e_cdsp_pt_unmap_range()` 越界修复，并交叉部署新版 macOS 用户态库。
- `909cf98` / `60fe3e8`（2026-12-20 统一 `dev` `26C60` + ABI `0x00010019`）：合入上游 `5057ceb` IPCC IRQ / `coherent=1` / `x1e-npud` / `x1e-aned` / `boot.sh` 与 Metal 重入死锁修复；补齐 `apps_mem` ABI v2（`MemMap=11`/`MemUnmap=12`）、Method 8 长度校验、`W8A8` `:cm` 64×32 分块与 `x1e_vstoreu_bytes` 越界防护，以及 `GEMM_FP16 1024³` 4 MiB VTCM 页边界拆分（`hmx_mpy_deep_f16_paged`）。
- `be43233` / `8ac4f1c`（2026-12-20 SMMU `0x68` + 登录后 VPU 静默门禁 + 跨深睡验证）：合入上游 `6ba03ad` `X1ECdspSmmu.h` 全局 TLB 失效 `0x78 -> 0x68`；加固 `tools/cdsp-npu/boot.sh`（等待真实桌面登录 → `sleep 45` → 要求 `debug.x1e_vpu_status` 连续 10 s 零变化再拉起 `cdsp_pas=2`，根治登录界面停留 45–60 s 解锁后与 VPU33 4K 会话撞车硬重启，单测 6/6 PASS）；实机验收跨 `pd_mode=4` 8 分 21 秒 APSS 整簇断电后 `x1e-npud`、`GLINK` 与 `HMX_GEMM_W8A8_VERIFY` 100% 存活零错误。

---

## 2. 实机基准成绩（2026-12-20 统一 `dev` `26C60` + ABI `0x00010019` 实测）
- **冷启全自动拉起**：`org.x1e.cdsp-npu` + `com.x1e.npud` + `com.x1e.aned` 随 VPU 就绪自动上线（`cdsp_pas=2` 52–53 ms，`irq=1, coherent=1`）；直连 `x1e_npu_open` `25.09 ms`，经 `x1e-npud` `0.65 ms`。
- **硬件规格回读**：Hexagon v73 (`arch=0x73`)、`hvx_units=1024`、`vtcm_kb=8192`、`hmx_flags=0x3`、`hmx_lock_rc=0`、`dsp_mhz=1401`。
- **完整 `/usr/local/bin/x1e_npu_bench --no-leak-test` 成绩（`rc=0`, `1620` 次调用 `invErr=0, invTo` 零新增）**：
  - `ECHO 1000x`：`0.195 ms (194.8 us/call)`
  - `GEMM_FP16 1024×1024×1024(f=0 / f=1)`：`1.04 ms`（**`2.057 TFLOPS`**）/ `1.54 ms`（**`1.396 TFLOPS`**），`sample_err=0.000030`
  - `HMX_GEMM_FP16_PREPACK 1024³`：`prepack=0.72 ms`, `avg=1.78 ms`（**`1.207 TFLOPS`**, `max_err=0.000002`）
  - `HMX_GEMM_UNALIGNED_BIAS_SILU 77×95×65`：`rc=0`（`max_err=0.000229`）
  - `HMX_GEMM_W8A8_VERIFY 64×32×32`：`rc=0`（`max_err=0.000756`）；`HMX_GEMM_W8A8_1024`：`15.05 ms`（**`142.7 GOPS`**, `sample_err=0.014000`）
  - `HMX_CONV3X3_NHWC 56×56×64→64`：`1.02 ms`（**`226.86 GFLOPS`**, `sample_err=0.000061`）
  - `EXEC_GRAPH_6LAYER_CNN`：`3.16 ms`（`max_err=0.000005`）
  - `EXEC_GRAPH_8LAYER_VTCM 512³`：`0.97 ms`（**`2.221 TFLOPS`**, `row0_err=0.000384`）
  - `STRESS_HMX_500x 256³`：`151.37 ms`（`0.303 ms/iter`, **`fail=0`**）
- **稳定性与真实负载**：
  - 直连 15 s 空闲（`--idle-only`）`rc=0`；直连 `SIGKILL`（`--kill-only`）`2048.49 ms` 干净回收，无 `?E+` 或 `X1ECdspUserClient` 泄漏；Method 8 短缓冲 3/3 返回 `-3` 不崩会话；
  - 全局 `com.x1e.aned` 实况文本 6/6 逐字节一致（热态 `1.05–1.36 s`）；正式 Metal 插件 24 层同步/异步 NPU 分流 `1.69×–1.72×`（`cos=1.000000`、`8/8 errors=0`）。
- **2026-12-21 `x1e-aned` `DualProbe` `einsum` 90 °C 烧核死循环根治（✅ 已热部署实机验收 PASS）**：
  - **根因（`实测`）**：插电后 `mediaanalysisd` 发起 `4,137` 次 ANE 推理，遇到含 `einsum` 算子的模型（`key=x1e_baa23295a6e85dcd`）时，NPU 已成功执行（`npuOk=1`），但 `X1EAneCpuRef.hpp` 缺 `einsum` 算子报 `cpu ref: unsupported MIL op einsum`，导致 `DualProbe` 既无法晋升 `NpuOnly` 又丢弃结果触发无限重试，单核 `3.42 GHz` 满载 `14m19s` 将 SoC 推上 `90 °C`；
  - **两层根治修复**（[X1EAneCpuRef.hpp](../../tools/cdsp-npu/ane_bridge/X1EAneCpuRef.hpp) + [x1e_aned.mm](../../tools/cdsp-npu/ane_system/x1e_aned.mm)）：
    1. 在 `X1EAneCpuRef.hpp` 补齐 2-input `einsum` CPU 参考实现（基于 `par_sgemm` 支持任意轴置换 + 批处理矩阵乘，UBSan 直乘 + `bhik,bhjk->bijh` 转置单测全过），使该模型正常通过 `DualProbe` 精度校验后晋升 `NpuOnly`；
    2. 在 `x1e_aned.mm` 为未来任意缺失 CPU 参考算子的模型新增 per-key **`cpuRefUnsupportedKeys` 熔断器**（首遇即缓存跳过慢速 CPU 解释器，永不再死循环烧核），并对重复 `compileModel failed` 日志限频（前 3 次 + 每 100 次打 1 条）；
  - **构建与实机热部署验收（`2026-12-21 13:47`，`实测` PASS）**：已替换 `/usr/local/libexec/x1e-aned`（原版备份 `.bak`，新版 SHA-256 `08427febd6ba52376e3e5b9442c89314a907754ee537a43685a6a49b228eb4b0`，`codesign --verify --strict` PASS），`launchctl kickstart` 后 PID `3356` 稳定运行在 **`0.0%` CPU**、XPC 监听与 `ANEDriver IOKit tunnel` 全通，`x1e-npud` 在线零错误，SoC 回落至 **`50.2 °C / ec_temp=42 °C / 2789 RPM`**。
- **2026-12-21 `boot.sh` 遇 VPU33 未启动（`st=0`）误超时修复（✅ 实机冷启验收 PASS）**：
  - **根因（`实测`）**：动态壁纸旁路（`33db468`）后，若开机阶段无任何硬件编码（`+enc`），`X1EVpu33Engine` 保持未初始化空闲态 `st=0 err=0 ... sysErr=0 [idle]`；但 [boot.sh](../../tools/cdsp-npu/boot.sh) `video_status()` 仅匹配 `st=20 err=0 ... sysErr=0`，导致 `16:39:28` 等满 300 s 报 `x1e-npu: timed out waiting for VPU idle`，整轮未拉起 CDSP 且 `x1e-npud-launch.sh` 持续每秒 fork `sysctl`/`sleep`。
  - **修复与单测（`实测` PASS）**：核实 `X1EVpu33Engine.h` `setupAppsSmmu()` 仅分配空闲 CB + `0x68` 全局 TLBI，与已运行的 CDSP 无冲突；放宽 `video_status()` 接受 `st=0` / `st=1` / `st=20`（均要求 `err=0`、`sysErr=0` 且登录 45 s 后连续 10 s 零变化，仍拒绝启动中 `st=9..11` 与失败态 `st<0`）；Linux 与 macOS 侧 `python3 -m unittest -v tools/cdsp-npu/tests/test_boot.py` 均 **6/6 PASS**（新增 `test_vpu_never_started_or_idle_off`）。
  - **macOS 实机冷启验收（`2026-12-21 20:04`，`0511cc3b` KC，`实测` PASS）**：`/usr/local/libexec/{x1e-cdsp-npu-boot.sh,x1e-npud-launch.sh}` 与仓库 `tools/cdsp-npu/boot.sh` SHA-256 完全一致（`fcf7706b...`）；冷启（`20:02:43`）全程 `debug.x1e_vpu_status` 处于未初始化态 `st=0 err=0 sysErr=0 [idle]`，`/var/log/x1e-cdsp-npu-boot.log` 于 `20:04:30` 自动打印 `VPU quiet after login, starting CDSP` → `transport ready`（无 300 s 超时），`debug.x1e_cdsp_pas = 11`（`readyMs=53`, `glinkUp=1`），`x1e-npud`（PID `277`, `1402 MHz`, `8192KB VTCM`, `hmx=1`）与 `x1e-aned`（`x1e-ane-stat`: `compile_ok=3 eval_ok=3 eval_err=0`）全自动就绪。
