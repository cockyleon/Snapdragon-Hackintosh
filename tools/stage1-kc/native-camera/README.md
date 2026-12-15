# `native-camera` — 内置摄像头驱动栈（OV02C10 + Qualcomm CAMSS + CoreMediaIO）

> [!WARNING]
> **当前状态：实验性实现 · 尚未实机验证（Unverified on real hardware）**
>
> - ✅ **已验证（宿主机/用户态实测）**：
>   - `test_camera_engine.cpp`（UBSan）：协议/寄存器编码、`cmd-db` + RPMh RSC TCS、CCI1 FIFO、OV02C10 199+23 寄存器表、CAMCC PLL0/GDSC 模拟测试通过；
>   - `X1ECameraEngine.h` 模拟 XNU/IOKit 头严格编译检查（`-std=c++20 -Wall -Wextra -Werror`）零告警通过；
>   - `test_soft_isp.cpp`（UBSan + 本机 Oryon `-O3` 实测）：1928×1092 MIPI RAW10 → 1920×1080 BT.709 NV12 单线程 **7.79 ms/帧（128.3 FPS）**，AWB/AE/色域转换验证通过；
>   - `X1ECamera.systemextension` 与 `x1e-cam-tool` universal（`arm64` + `arm64e`）编译及 `--test-pattern` 端到端出图通过。
> - ⏳ **未实机验证**：尚未在 Linux 构建环境重编 `kc-x1e.macho` 并重启至新内核完成实机 `CAMCC / CCI1 / OV02C10 / CSIPHY4 / CSID_LITE0 / VFE_LITE0 / Apps SMMU` 联调与实拍画面验证。

---

## 硬件架构（规格来源：上游 Linux `x1e80100-lenovo-yoga-slim7x` / `camss` / `camcc-x1e80100` / `ov02c10`）

联想 Yoga Slim 7x（83ED，Snapdragon X Elite `X1E80100`）内置摄像头并非 USB UVC，而是直连高通 CAMSS 的 MIPI CSI-2 传感器：

| 模块 | 规格（上游规格，待本机新 KC 实测确认） |
| --- | --- |
| 传感器 | OmniVision **OV02C10**，1928×1092 @ 30 fps，10-bit GRBG Bayer RAW10（MIPI DT `0x2B`），2-lane D-PHY @ 400 MHz |
| 控制总线 | `CCI1`（`0x0AC16000`）master 1（`cci1_i2c1`），7-bit I²C 地址 `0x36`，Chip ID `0x560243`（寄存器 `0x300A..0x300C`） |
| 供电（RPMh VRM） | 传感器：`ldom3`（1.8 V DOVDD / `vreg_l3m_1p8`）、`ldob7`（2.8 V AVDD / `vreg_l7b_2p8`）、`ldom1`（1.2 V DVDD / `vreg_l1m_1p2`）；CSIPHY4：`ldoc2`（0.88 V）、`ldoc1`（1.2 V）；共享域：`mxc.lvl`、`mmcx.lvl`、`MM1` |
| 时钟与电源域 | `GCC`（`0x00100000`）+ `CAMCC`（`0x0ADE0000`）：单颗 Lucid OLE `CAM_CC_PLL0`（1200 MHz）+ `CAM_CC_TITAN_TOP_GDSC` + `MCLK4`（19.2 MHz）等 |
| TLMM 引脚 | `gpio100`（`cam_aon` MCLK4，16 mA）、`gpio235`/`gpio236`（`aon_cci` SDA/SCL，pull-up）、`gpio237`（低有效复位） |
| 采集与 DMA | `CSIPHY4`（`0x0ACEC000`）→ `CSID_WRAPPER`（`0x0ACB6000`）+ `CSID_LITE0`（`0x0ACC6000`）RDI0 → `VFE_LITE0`（`0x0ACC7000`）WM0 → `Apps SMMU`（`0x15000000`，8 组 CAMSS SID） |

---

## 目录结构

| 文件 | 作用 |
| --- | --- |
| `X1ECameraAbi.h` | 内核 `X1ECamera` IOService 与用户态共享控制页 + 4 槽 RAW10 环形缓冲（10.55 MiB）ABI |
| `X1ECameraRegs.h` | 净室寄存器常量、引脚/时钟/CCI FIFO/CSIPHY/CSID680/VFE680/SMMU 编码器与 OV02C10 寄存器表 |
| `X1ECameraEngine.h` | IOKit 内核驱动引擎（编入 `X1EGopDisplay.cpp`，惰性启动不干扰引导），暴露 `X1ECamera` IOService、`X1ECameraUserClient` 与 `debug.x1e_cam_*` sysctl |
| `test_camera_engine.cpp` | 宿主机 UBSan 单元测试与硬件 MMIO 模拟测试 |
| `userspace/X1ESoftIsp.h` | ARM64 SoftISP（MIPI RAW10 解包 → OBC → GRBG 去马赛克 → 1920×1080 裁切 → Grey-World AWB → AE/AGC → CCM + sRGB Gamma → NV12/BGRA） |
| `userspace/test_soft_isp.cpp` | SoftISP 色彩/AWB/AE 单元测试与 1080p 吞吐量基准测试 |
| `userspace/X1ECameraExtension.mm` | macOS CoreMediaIO Camera Extension（`CMIOExtensionProvider`，发布 `"Yoga Slim 7x Camera"` 1920×1080 @ 30 fps NV12） |
| `userspace/x1e-cam-tool.mm` | 诊断与抓帧 CLI 工具（`--list` / `--probe` / `--capture` / `--test-pattern`） |
| `userspace/build-camera-macos.sh` | 在 macOS 下编译 universal（`arm64` + `arm64e`）`X1ECamera.systemextension` 与 `x1e-cam-tool` |
| `userspace/install-camera-macos.sh` | 安装扩展、CLI 工具及 LaunchDaemon（`com.x1e.camera.extension.plist`） |

---

## 宿主机测试与编译（无需新内核即可运行）

```bash
# 1. 内核协议与硬件状态机模拟测试（UBSan）
clang -c -O2 -Wall -Wextra -Werror tools/stage1-kc/native-display/QcomRpmh.c -o /tmp/QcomRpmh.o
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=undefined \
  tools/stage1-kc/native-camera/test_camera_engine.cpp /tmp/QcomRpmh.o -o /tmp/test_camera_engine
/tmp/test_camera_engine

# 2. SoftISP 单测与本机 1080p 性能基准
clang++ -std=c++20 -O3 -mcpu=native -Wall -Wextra -Werror \
  tools/stage1-kc/native-camera/userspace/test_soft_isp.cpp -o /tmp/test_soft_isp
/tmp/test_soft_isp

# 3. 编译 universal (arm64 + arm64e) macOS Camera Extension 与 CLI
bash tools/stage1-kc/native-camera/userspace/build-camera-macos.sh
build/stage5-camera/x1e-cam-tool --list --probe --capture /tmp/cam-test.ppm --test-pattern --frames 10
```

---

## 上机部署与分步验收（待实机验证）

内核驱动采用**惰性启动**设计：引导时仅注册 `X1ECamera` 服务，不访问任何摄像头 MMIO；如需完全禁用可传启动参数 `x1e-cam=0`。

1. **在 Linux 环境增量重编 KC 并部署 ESP**（不改内核本体、不改 `BootOrder`）：
   ```bash
   KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
   sudo bash tools/deploy-esp.sh
   ```
2. **重启进入新 KC 后，确认机身右侧物理摄像头隐私开关已开启，再逐级验证硬件**：
   ```bash
   # 只读探查 cmd-db 供电轨地址与 GCC/TLMM 初始状态（零硬件写入）
   sudo sysctl -w debug.x1e_cam_ctrl=9 && sysctl debug.x1e_cam_status
   # Stage 1: RPMh 供电 + GCC/CAMCC PLL0 + TITAN_TOP_GDSC + TLMM
   sudo sysctl -w debug.x1e_cam_ctrl=1 && sysctl debug.x1e_cam_status
   # Stage 2: CCI1 初始化 + OV02C10 读 Chip ID（期望 chip=0x560243）
   sudo sysctl -w debug.x1e_cam_ctrl=2 && sysctl debug.x1e_cam_status
   # Stage 3: Apps SMMU + CSIPHY4 + CSID_LITE0 + VFE_LITE0 RDI0
   sudo sysctl -w debug.x1e_cam_ctrl=3 && sysctl debug.x1e_cam_status
   # Stage 4/5: 启动实拍取流（4）或传感器彩条（5），观察 frames / pkts 递增
   sudo sysctl -w debug.x1e_cam_ctrl=4 && sleep 1 && sysctl debug.x1e_cam_status
   # 停止并安全断电（仅关闭专用摄像头 LDO，绝不撤共享 mxc/mmcx/MM1 票）
   sudo sysctl -w debug.x1e_cam_ctrl=0
   ```
3. **在 macOS 下安装并验证 CoreMediaIO Camera Extension**：
   ```bash
   sudo bash tools/stage1-kc/native-camera/userspace/install-camera-macos.sh
   x1e-cam-tool --list --probe
   x1e-cam-tool --capture /tmp/cam-live.ppm --frames 15
   ```
