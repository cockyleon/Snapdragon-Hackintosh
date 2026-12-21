---
id: T03
title: 功耗与续航全链路专项优化（亮屏省电 + 深睡待机下探）
status: in_progress
priority: P1
env: macos + linux
needs_kc_rebuild: true
needs_esp_update: false
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-video/daemon/X1EVtDecoder.h
  - tools/stage1-kc/native-video/daemon/x1e_vt_encoderd.mm
  - tools/stage1-kc/native-video/X1EVpu33Engine.h
  - tools/stage1-kc/native-gpu/X1EAdrenoGmu.cpp
  - tools/stage1-kc/native-display/X1EFastRpcStd.h
  - tools/stage1-kc/native-display/X1ESensors.h
  - tools/stage1-kc/native-display/X1EGopDisplay.cpp
  - tools/stage1-kc/native-cdsp/X1ECdspService.cpp
  - tools/stage1-kc/native-usb/X1EUsbXhci.cpp
  - tools/stage1-kc/native-wifi/X1EWifi.cpp
  - tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp
  - patches/xnu-x1e/0046-x1e-deep-sleep-psci-rpmh-pdc.patch
  - config/unixnu.toml
updated: 2026-12-21
---

# T03：功耗与续航全链路专项优化（P1 重点持续关注）

> **定位**：由原 `B06` 升格为 **P1 独立重点任务**，统一追踪本机 Yoga Slim 7x（X1E-78-100 / 65.06 Wh 可用电池，`DesignCapacity = 70.00 Wh`）的**亮屏日常续航**与**合盖深睡待机功耗**，每一轮调优均以真实电池能量（`mWh`）前后 A/B 对照验证。  
> **目标**：
> - **亮屏轻载办公（浏览器 / 文档 / 编辑器，低中亮度）**：从当前 **`12.59 W`**（约 `5.2 h` 理论 / `3–4 h` 实际）逐步压降至 **`<= 7–8 W`**（`8–9 h`）；纯静置亮屏压降至 **`<= 4.5–5.5 W`**；
> - **合盖深度睡眠（无虚电稳态）**：第一阶段压至 **`0.5–0.6 W`**（`<= 0.9%/h`），长线冲刺 **`0.3–0.4 W`**（`CXSD / AOSD`）。

---

## 1. 功耗与续航演进看板（`实测` + `上游文档` 参考）

### 1.1 亮屏功耗实测记录

| 日期 / 时段 | 内核 / 状态 | 亮度 & 负载 | 电量 & 真实能量变化（`mWh`） | 平均功耗 | 折算满电续航（65.06 Wh） | 结论 / 关键变化 |
| :--- | :--- | :--- | :--- | :---: | :---: | :--- |
| `2026-12-21 00:18–00:32` (`14m16s`) | `3fd40792`，`cpuidle=0`，GPU `OPP 11 (1250MHz)`，动态壁纸 VPU33 卡死 | `113 nits`，桌面轻载 + 调试 | `75% -> 69%`（`46.69 -> 42.80 Wh`，`-3.89 Wh`） | **`16.3 W`** | `~3.8 h`（高载 `1.5–2 h`） | 抓出 3 大元凶：壁纸 VPU33 卡死锁 BW7、`cpuidle=0`、GPU 默认 boost 过激 |
| `2026-12-21 10:36–11:02` (`25m45s`) | `d9822857`（`f4fb74f`），`cpuidle=2`（`osi=1`），GPU `550 MHz (OPP 3)`，`x1e-vt-encoderd` 已修 | `52.5 nits`，桌面 + Antigravity (Electron) + 802.1X Wi-Fi | `81% -> 73%`（`52.57 -> 47.17 Wh`，`-5.40 Wh`） | **`12.59 W`** | `~5.2 h`（当前负载） | **已下降 `-3.7 W`（`-23%`）**，温度 `43 °C / 2767 RPM`；但仍偏高，见 §3 拆解 |
| `2026-12-21 11:02–11:23` (`20m31s`) | 同上（极低亮度 `debug.x1e_brightness=11`） | 桌面 + Antigravity (Electron) + `X1EControlBar` | `73% -> 66%`（`47.17 -> 43.03 Wh`，`-4.14 Wh`） | **`12.12 W`** | `~5.4 h`（当前负载） | 锁定核心唤醒源：`WindowServer` (`20.6%`) + `Antigravity` (`18.9%`) + `kernel_task` (`11.7%`, `374 万` 唤醒) + `X1EControlBar` (`37 万` 唤醒, `POWER=7.0`)，GPU 20 分钟 `0` 次进 Slumber |
| **阶段目标 A**（亮屏软件/参数调优） | 离电降频/封顶 + PCIe ASPM 运行时 + GPU Slumber 阈值 + 60Hz/DDR 调优 | `~60–100 nits`，轻载办公 | — | **`7–9 W`** | `7–9 h` | 优先在线 A/B 验证再固化 |
| **阶段目标 B**（驱动硬件门控补齐） | + `VPU33` 空闲断电 + `CDSP` 空闲降频/挂起 + 空闲 USB 门控 | `~60–100 nits`，轻载办公 | — | **`5–7 W`** | `9–13 h` | 逼近原厂 Windows ARM 轻载续航 |

### 1.2 深睡待机功耗对照基准

| 参照对象 | 离电深睡功耗 | `APSS` 断电 | `CXSD / AOSD / DDR` | 说明 |
| :--- | :---: | :---: | :---: | :--- |
| Yoga Slim 7x 原厂 Ubuntu 6.17 `deep`（`上游文档`） | `~3.05 W` | 递增 | `0 / 0 / 0` | 官方主线基线 |
| PR #29 上游同机型（`上游文档`） | 毛 `0.81 W` / 纯深睡 `0.53–0.62 W` | `99.89%` | `0 / 0 / 0` | `12 min` 掉 `20 mAh`，无常驻 `x1e-npud`/`VPU33` |
| Yoga Slim 7x 原厂 Windows 11 现代待机（参考量级） | `~0.3–0.5 W` | 断电 | 进 `CXSD/AOSD` | 撤 `XO/CX/MX/MMCX` 投票，整晚 8 h 掉 `4–6%` |
| Apple Silicon MacBook（参考量级） | `~0.1–0.25 W` | 断电 | 全域停振 | 含 SEP/Touch ID/晶振重启，亮屏 `0.5–1.5 s` |
| **本机 `3fd40792` 18m14s 首测（`实测`）** | 表观 `79% -> 77%`（`1.58 Wh`） | **`99.89%`** | `0 / 0 / 0` | 睡前仅拔 65W 快充 20 s 存在虚压回落（`8143 -> 7986 mV`）；待补测无虚电 `>= 1–2 h` 稳态值 |

---

## 2. 标准化功耗采样与诊断命令（每次调优必跑）

> **电量换算说明（`实测` 核实）**：`X1EBattery` 用 EC 上报的 `mWh` 除以实时电压得到 `AppleRawCurrentCapacity`（`mAh`），因此真实剩余能量（`mWh`）必须用 **`AppleRawCurrentCapacity * Voltage / 1000`** 计算（实测 `AppleRawMaxCapacity * Voltage / 1000` 恒定在 `65,054–65,058 mWh`，不受负载压降干扰）。

### 2.1 一键采集电池能量快照（测试起止各跑一次）
```bash
python3 - <<'PY'
import re, subprocess, time
out = subprocess.check_output(["ioreg", "-rn", "AppleSmartBattery"], text=True)
def g(k):
    m = re.search(rf'"{k}"\s*=\s*(-?\d+)', out)
    return int(m.group(1)) if m else None
ts = int(time.time())
pct, v, cur, mx, inst_ma = g("CurrentCapacity"), g("Voltage"), g("AppleRawCurrentCapacity"), g("AppleRawMaxCapacity"), g("InstantAmperage")
cur_mwh = cur * v / 1000.0
mx_mwh = mx * v / 1000.0
print(f"ts={ts} ({time.strftime('%H:%M:%S')}) pct={pct}% V={v}mV raw={cur}/{mx}mAh E={cur_mwh:.0f}/{mx_mwh:.0f}mWh inst={inst_ma}mA")
PY
```

### 2.2 一键全链路省电状态体检
```bash
for k in machdep.x1e_cpuidle_level debug.x1e_cpufreq_gov debug.x1e_input_boost \
         debug.x1e_ddr_bw_floor debug.x1e_memlat debug.x1e_dpu_90hz debug.x1e_ec_mode \
         debug.x1e_gpu_slumber debug.x1e_gpu_slumber_ms debug.x1e_gpu_compute_boost \
         debug.x1e_gpu_anim_opp debug.x1e_gpu_dcvs_swap_opp debug.x1e_gpu_dcvs_target \
         debug.x1e_wifi_aspm_sleep debug.x1e_nvme_aspm_sleep debug.x1e_usb_idle_backoff \
         debug.x1e_ec_temp debug.x1e_ec_fan debug.x1e_tsens_max_mc; do
  printf "%-28s = %s\n" "$k" "$(sysctl -n "$k" 2>/dev/null || echo N/A)"
done
for k in machdep.x1e_cpuidle debug.x1e_cpufreq_clusters debug.x1e_memlat_status \
         debug.x1e_vpu_status debug.x1e_cdsp_pas_status debug.x1e_wifi_aspm_stats \
         debug.x1e_nvme_aspm_stats debug.x1e_usb_idle_stats; do
  printf "%-28s = %s\n" "$k" "$(sysctl -b "$k" 2>/dev/null | LC_ALL=C tr -d '\0' | tr '\n' ' ')"
done
ps -Ao pid,%cpu,time,comm -r | head -n 12
```

---

## 3. 2026-12-21 `12.59 W` 亮屏功耗实机拆解（为什么还费电）

在 `2026-12-21 10:36:49 -> 11:02:34`（`25m45s` 纯电池运行，OLED 亮度仅 **`52.5 nits`**，`cpuidle=2`，GPU `550 MHz`，`x1e-vt-encoderd` 与 `WallpaperAerialsExtension` 均 **`0.0%`** CPU）下，全链路实时快照抓出 **7 个明确仍在持续耗电的根因（全部 `实测`）**：

1. **CPU `c0` 频繁冲顶 `3.42 GHz` 满睿频 + Electron / `WindowServer` 持续吃 CPU（最大头）**：
   - `debug.x1e_cpufreq_clusters` 5 次连续抽样显示：即使 `c0` 仅 `15%–34%` 负载也会反复冲上 **`3417.6 MHz`**（甚至 `c0=49% / c1=27% / c2=17%` 时三簇同时满频 `3.42 GHz`）；
   - `top` 实测：`WindowServer`（`20.6%` CPU，累计 `10m02s`，`44.5 万` 空闲唤醒，`POWER=26.2`）+ `Antigravity Helper` 两进程（合计 `18.9%` CPU，累计 `12m15s`，`48 万` 空闲唤醒，`POWER=24.7`）是用户态绝对第一耗电大户，动态功耗 $\propto C V^2 f$ 叠加同步拉高 `LPDDR5X 4224 MHz / LLCC 1066 MHz`。
8. **高频内核与状态栏唤醒打断 CPU 深度空闲（`11:23` 新抓出，`实测` + `源码核实`）**：
   - `kernel_task` 占 **`11.7%` CPU**、53 分钟累计 **`3,738,382` 次空闲唤醒（约 `1,175 次/秒`）**：源码核实 [X1EGopDisplay.cpp:2410-2416](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp#L2410-L2416) 中 `gov=4` 只要任意一簇高于 `710 MHz` 就以 **`6 ms` 周期（`167 Hz`）** 唤醒 `x1eCpuGovTick`；
   - `X1EControlBar`（PID 2350）虽仅 `0.8%` CPU，但 53 分钟产生 **`370,791` 次空闲唤醒（约 `116 次/秒`、`POWER=7.0`）**，几乎追平单个 Electron 进程，需检查其定时器/轮询间隔并降频至 `2–5 s`。
2. **`memlat` 把 `c0` 侧 LPDDR5X / LLCC 顶在最高频（`4224 MHz` / `1066 MHz`）且 `ddr_bw_floor=1`**：
   - `debug.x1e_memlat_status`: `ddr=[4224000,200000,547000,2092000]kHz llcc=[1066000,300000,300000]kHz ddrMin=200000`；
   - `debug.x1e_ddr_bw_floor = 1`。
3. **亮屏态 PCIe ASPM L1/L1SS（Wi-Fi WCN7850 + NVMe SSD）完全关闭**：
   - `debug.x1e_wifi_aspm_stats`: `mode=2 ok=1 active=0 applied=0 rp(... lctl=0x48) ep(... lctl=0x40)`；
   - `debug.x1e_nvme_aspm_stats`: `mode=2 ok=1 active=0 applied=0 rp(... lctl=0x48) ep(... lctl=0x40)`；
   - 两条 PCIe 链路硬件均已声明支持 ASPM L1 & L1SS，但当前仅在**系统睡眠期**才启用，亮屏全程停留在全功率 `L0`（`推断` 合计常驻 `~1.0–1.8 W`）。
4. **亮屏 GPU Slumber 几乎从未触发（`entries=2` / 33 分钟）**：
   - `debug.x1e_gpu_slumber_ms = 3000`（需连续 **3 秒零提交** 才进 Slumber）；
   - 而 Electron + `WindowServer` 33 分钟内提交 `269,295` 次（约 `136 次/秒`），只要有光标闪烁或页面微动画就永远卡不到 3 秒，GPU 长期停在 `550 MHz` 活跃态（实测热唤醒仅 **`4.34 ms`**，阈值有很大压缩空间）。
5. **`VPU33` 硬件视频引擎在完全空闲时仍常电常频（`481 MHz`）**：
   - `debug.x1e_vpu_status`: `mvs0=481MHz [READY (SW_ON) pwr=0x2 gdsc=0xf8226800 mvs0=0x3]`（`dec=1 decOk=0 enc=4`，无任何活动解码/编码会话仍常亮）。
6. **`CDSP / NPU` 常驻高投票（`CX/MX/NSP/XO` 均在线，`1401 MHz`）**：
   - `debug.x1e_cdsp_pas_status`: `st=11 xo=0x300e0 cx=0x30000/8 mx=0x300a0/9 nsp=0x30090/8 voteOk=1`（`x1e-npud` 常驻持会话）。
7. **三路 USB xHCI 控制器 + 10 路 USB GDSC 亮屏常电，且 `dpu_90hz=2` 全程 90 Hz**：
   - `debug.x1e_usb_idle_stats`: `bus0/1/2` 均 `ev=3 cur=50ms`（空口仍合计每分钟 `3,600` 次轮询唤醒），10 路 USB GDSC（`0x3ff00`）仅在睡眠期关闭；
   - 显示屏全程运行 90 Hz（`debug.x1e_dpu_90hz=2`），在轻载办公/离电时未提供 60 Hz 省电挡位。

---

## 4. 亮屏续航优化清单（按“立即可测 → 低风险驱动 → 中高风险门控”排序）

### 已完成项
- [x] **L0-1 动态航拍壁纸 `VPU33` 死锁与 `78%` CPU 拒帧风暴根治**（`7363ba0` / `33db468`，已安装 `/usr/local/libexec/x1e-vt-encoderd`）：动态壁纸流畅播放，稳态 `0.0%` CPU、零锁 DDR BW7，整机降 `-20.5 °C`（详录见 §6）。
- [x] **L0-2 恢复 `osi=1 + cpuidle=1` 默认值与解锁 `level=2` 簇留存**（`f4fb74f` / `d9822857`）：`unixnu.toml` 去掉 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`，已验证 `level=2` 与 `pd_mode=4` 深睡零冲突。
- [x] **L0-3 下调 GPU 默认 DCVS 档位**（`f4fb74f` / `d9822857`）：默认 `compute_boost=0 / dcvs_target=65 / dcvs_swap_opp=3 / anim_opp=3 / wakeOpp=5`，轻载不再锁 `1250 MHz / BW 8`。
- [x] **L0-4 根治 `x1e-aned` `DualProbe` 缺 `einsum` 引发 `mediaanalysisd` 90 °C / 99.4% CPU 烧核死循环（✅ `2026-12-21 13:47` 已热部署验收 PASS）**：[X1EAneCpuRef.hpp](../../tools/cdsp-npu/ane_bridge/X1EAneCpuRef.hpp) 补齐 `einsum` 参考算子（UBSan PASS）使模型正常晋升 `NpuOnly` + [x1e_aned.mm](../../tools/cdsp-npu/ane_system/x1e_aned.mm) 新增 `cpuRefUnsupportedKeys` 熔断与 `compileModel failed` 日志限频；已热替换 `/usr/local/libexec/x1e-aned`（SHA-256 `08427feb...`，`.bak` 已留存），PID `3356` 稳在 `0.0%` CPU、SoC 回落 `50.2 °C / 42 °C EC`。

### 待推进项（P1 优先队列）

#### 第一批：免改内核、可在 macOS 直接 A/B 实测量化收益（单次 10–15 分钟纯电池对照）
- [ ] **L1-1 在线参数排查（`2026-12-21 11:30–11:32` 首轮踩雷已复盘，禁止再压低 `gpu_slumber_ms`）**：
  - **踩雷复盘（`实测` FAIL → 硬重启）**：`11:30:44` 同时施加 `input_boost=0`、`ddr_bw_floor=0`、`gpu_slumber_ms=300`、`dpu_90hz=60` 后：
    - `11:30:45.228` `60 Hz` 切换成功，随后 43 秒内 `WindowServer` 稳定以 `16.6 ms/帧`（60.0 fps）正常合成；
    - **`11:31:20.602` 后 `X1EAdrenoProbe` DCVS 线程（原每 `6.0 s` 固定打点）率先卡死失联**；
    - `11:31:28.434` 全机日志断流冻结，约 `55 s` 后（`45 s` SBSA GWDT 硬看门狗 + `10 s` UEFI）于 `11:32:23` 硬重启（APFS 出现 `apfs_trim_to_prev_fsize`）；
    - **根因定位（`实测` + `推断`）**：`debug.x1e_gpu_slumber_ms=300` + `ddr_bw_floor=0` 首次在**亮屏活跃桌面（`dispOff=false`）**触发高频运行态 GMU Slumber 进出抖动，大概率与活跃提交/SMMU/DCVS 并发撞上 GX 断电窗口引发 NoC 总线挂死；**红线：`debug.x1e_gpu_slumber_ms` 保持默认 `3000 ms`（仅锁屏/深睡进 Slumber），后续必须单变量逐项测试，严禁再把多个电源参数打包同改**。
  - **两项关键架构发现（`实测` + `源码核实`）**：
    1. **`gov=4` 的 `6 ms` 短采样窗口 + `lowFreqSatUtil=70%` 存在“低频瞬爆误跳 `3.42 GHz`”根因**：[X1ECpuFreqPolicy.h:135-138](../../tools/stage1-kc/native-display/X1ECpuFreqPolicy.h#L135-L138) 中，在 `<= 1.44 GHz` 时单核在单个 `6 ms` 切片内只要忙 `>= 4.2 ms`（`70%`）即直接跳满 **`3,417.6 MHz`**（即便 `input_boost=0` 且 1 秒平均负载仅 `3%–18%`，三簇仍频繁冲顶 `3.42 GHz` 并连带拉高 `DDR 4224 MHz / LLCC 1066 MHz`）；
    2. **`X1EControlBar`（v1.5.0）高频重绘菜单栏**：`sample 2350` 实证主线程 `CFRunLoopDoTimer` 高频触发 `-[NSStatusItem _updateReplicants] -> _redrawReplicantSnapshot`，产生 **`~116 次/秒`** 空闲唤醒（53 分钟 `37.1 万` 次、`POWER=7.0`）。
- [ ] **L1-2 停/启 `x1e-npud`（CDSP）A/B 功耗对照**：
  - 测量停用 `x1e-npud` 并确认 CDSP 退投票（或空闲降频）前后亮屏功耗差，量化 CDSP 常驻实际吃掉多少瓦（同结果亦直接指导深睡 `S1-2`）。
- [ ] **L1-3 显示 `60 Hz` vs `90 Hz`（`debug.x1e_dpu_90hz`）离电功耗 A/B 对照**：
  - 实测切 60 Hz 对 DPU + OLED 面板 + `WindowServer` 合成功耗的真实降幅，并确认是否无撕裂/闪烁。
- [ ] **L1-4 纯静置桌面 vs Electron（Antigravity）重负载对照基线**：
  - 测一次“关掉 Electron 等高 GPU/CPU 活跃应用、仅开 Safari/终端”的 15 分钟纯电池功耗，把**平台驱动底噪功耗**和**应用层负载功耗**彻底剥离，避免优化打偏。

#### 第二批：内核 / 控制栏省电能力增强（需源码修改 + Linux 重编 KC）
- [ ] **L2-1 CPUFreq 误冲修复 + 离电不降峰值性能（Race to Sleep，源码 + 15/15 UBSan 单测已合入 `dev`，待 Linux `KC_ONLY=1` 编入 KC 实机验证）**：
  - **设计原则校准（对标原生 Mac）**：原生 Apple Silicon Mac 默认离电**不砍峰值性能**，靠的是“轻活别误飙、干完立刻退回空闲、不干活的外设真断电”；因此 `debug.x1e_cpufreq_batt_max_opp` 默认恢复为 **`12 = 3.42 GHz`（离电满血不限速）**，仅保留为类似 macOS「低电量模式」的可选手动开关。
  - **已实现改动**（[X1ECpuFreqPolicy.h](../../tools/stage1-kc/native-display/X1ECpuFreqPolicy.h) + [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp) + [test_cpufreq_policy.cpp](../../tools/stage1-kc/native-display/test_cpufreq_policy.cpp)）：
    1. **修复 `6 ms` 切片在 `710 MHz` 误冲 `3.42 GHz`（不砍真重载峰值）**：离电启用 `batterySchedutilParams()`（`debug.x1e_cpufreq_batt_eco=1`），低频跳出需连续 **`2` 拍持续高载**（`lowFreqBurstHoldTicks=2`），过滤后台 4–5 ms 短定时器误飙；真正持续重载或多线程满载仍照常冲满 **`3.42 GHz`**（Race to Sleep），干完活加速退回 `710 MHz`（`decay=2/3, downRateLimitTicks=3`）；
    2. **离电放宽调频器内核唤醒周期**：`govTickIntervalMs()` 将 `gov=4` 周期由 `6/16 ms`（`167 Hz`）放宽至 **`16/32 ms`（`62.5/31 Hz`）**，减少 `62–81%` 调频唤醒；
    3. **保留可选低电量封顶接口**：`debug.x1e_cpufreq_batt_max_opp`（默认 `12` 不限速，手动降为 `8/7` 即低电量模式）、`debug.x1e_cpufreq_max_opp`（默认 `12`），`debug.x1e_cpufreq_clusters` 追加 `cap=... batt=... eco=...`。
  - **宿主单测（`实测` PASS）**：`clang++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=undefined tools/stage1-kc/native-display/test_cpufreq_policy.cpp` → **`test_cpufreq_policy: ALL PASSED (15/15)`**。
  - **实机状态（`2026-12-21 13:13`，`实测` 新 KC 已上线）**：`debug.x1e_cpufreq_max_opp=12`、`debug.x1e_cpufreq_batt_max_opp=12`、`debug.x1e_cpufreq_batt_eco=1` 已生效，`debug.x1e_cpufreq_clusters` 正确输出 `cap=12(3417600kHz) batt=0 eco=0`（当前插电 `ext=Yes`）；待拔电实测 `batt=1 eco=1` 下的稳态亮屏功耗（与 `12.1–12.6 W` 基线对照）。
- [ ] **L2-2 亮屏运行时 PCIe ASPM L1 / L1SS（NVMe + Wi-Fi WCN7850，潜在收益 `~1–1.8 W`，零性能损失；✅ `2026-12-21` 单变量实机热测全绿 PASS，待离电长测稳态后可改默认开启）**：
  - **已实现改动**（[X1EBoardPower.h](../../tools/stage1-kc/native-display/X1EBoardPower.h) + [X1ENVMeBlock.cpp](../../tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp) + [X1EWifi.cpp](../../tools/stage1-kc/native-wifi/X1EWifi.cpp) + [test_sleep_board_power.cpp](../../tools/stage1-kc/native-display/test_sleep_board_power.cpp)）：
    1. 新增 `x1e_board_pwr::pcieAspmSetMode()` 与免 `sudo` 热切 `debug.x1e_nvme_aspm_runtime` / `debug.x1e_wifi_aspm_runtime`（默认 `0` 安全启动，支持 `1=L1`、`2=L1+L1SS` 及 boot-arg），与睡眠/唤醒无缝衔接；
    2. **单变量实机验收（`2026-12-21 13:14–13:15`，`实测` 全绿 PASS）**：
       - **NVMe `rt=1`（L1）**：`rp lctl=0x4a` / `ep lctl=0x142`（L1+ClockPM 生效），32 MiB 写入+fsync+回读 SHA-256 全匹配（写 **`564.1 MiB/s`** / 读 **`1143.5 MiB/s`**）；
       - **NVMe `rt=2`（L1+L1SS）**：`applied=2`，空闲 `1.5 s` 落入 L1.2 后唤醒回读 32 MiB SHA-256 全匹配（写 **`531.6 MiB/s`** / 读 **`822.9 MiB/s`**）；
       - **Wi-Fi `rt=1`（L1）**：`rp lctl=0x4a` / `ep lctl=0x42`（且 UEFI 既置 L1SS `ctl=0x40a0460f/0x40a0000f`），`ping 223.5.5.5` **`5/5` 零丢包**（min `8.999 ms`）；
       - **下一步**：拔电长跑实测亮屏功率降幅并做一次合盖深睡/唤醒闭环，确认零回归后可把默认 `runtime` 改为开机直开。
- [x] **L2-3 `VPU33` 空闲自动断电 + 睡眠断电（亮屏 + 深睡双收益，零性能损失；✅ `2026-12-21` 实机验收全绿 PASS）**：
  - **已实现改动**（[X1EVpu33Engine.h](../../tools/stage1-kc/native-video/X1EVpu33Engine.h) + [X1EVpu33Decoder.h](../../tools/stage1-kc/native-video/X1EVpu33Decoder.h) + [X1EGopDisplay.cpp](../../tools/stage1-kc/native-display/X1EGopDisplay.cpp)）：
    1. **空闲 `10 s` 自动断电**：任意编码/解码会话关闭或自检结束后，若无活动/隔离会话，延迟 `10 s`（免 `sudo` 可调 `debug.x1e_vpu_idle_sec`，`0=关闭`，支持 boot-arg `x1e-vpu-idle-sec`）自动执行 `powerOffVpuLocked()`（关断 `MVS0 + MVS0C` 双 GDSC、停 PLL0、切 XO）+ `QCOM_SCM_PAS_SHUTDOWN(9)`，保留 SMMU 页表与 4 MiB HFI UC 映射（不触碰共享 `mxc/mmcx/MM1` 轨）；
    2. **按需无感唤醒（零性能损失）**：`isReady()` 在 `idleSuspended=true` 时仍对 `x1e-vt-encoderd` 返回就绪；下次开视频编/解码时 `ensureReadyLocked()` 自动拉起时钟与固件恢复满速 `481 MHz`；
    3. **接入系统睡眠协调器**：`x1eSystemSleepWakeHandler(kIOMessageSystemWillSleep)` 直接调用 `x1e_vpu33::prepareForSystemSleep()`（同步完成深睡 `S1-1`）。
  - **实机验收（`2026-12-21 13:13–13:16`，`实测` 全绿 PASS）**：
    - 冷启即自动进入 `mvs0=0MHz ctrl=0 sysErr=0 rst=0 enc=4 idleOff=1 wake=0 [IDLE_OFF (MVS0/MVS0C collapsed, n=1)]`；
    - 通过 VideoToolbox 发起 720p HEVC 硬件编码（5 帧），从 `IDLE_OFF` 无感唤醒至 `mvs0=481MHz [READY (SW_ON)]`，**`5/5` 帧硬件编码通过**（`enc 4 -> 9`, `lastUs=1196`, `wake=1`, `err=0`）；
    - 关闭会话后 `3 s`（临时设为 `3 s` 实测后复归 `10 s`）再次自动断电回 **`mvs0=0MHz idleOff=2 wake=1 [IDLE_OFF (MVS0/MVS0C collapsed, n=2)]`**。
- [ ] **L2-4 `CDSP / NPU` 空闲降频/自动挂起与睡眠门控**：
  - 依赖 `L1-2` 的实测瓦数决定优先级；若实测贡献 `>= 0.3 W`，在 `X1ECdspService` / `x1e-npud` 实现空闲撤销 `hmx` / 高频投票或按需拉起。
- [x] **L2-5 空闲 USB 控制器动态降轮询 & ALS 抗抖节流（✅ `2026-12-21` `428d4f5a` KC 实机验收全绿 PASS）**：
  - **ALS 抗抖稳定器 + 节流（`实测` PASS）**：[X1ESensors.h](../../tools/stage1-kc/native-display/X1ESensors.h) `AlsStabilizer` + `debug.x1e_als_cal=1` 实机生效：原始 `tcs3408` `colEv=1217` 次事件经稳定器过滤后仅向 HID 投递 **`reports=81` 次（削减 `93.3%` 唤醒，2 s 稳态 `81 -> 81` 零增量）**，白点稳在 `xy=(0.3173, 0.3323) / 6241 K`（零偏紫/零跳变，详见 [cpu-thermal-ec-power.md](../done/cpu-thermal-ec-power.md) §3）；
  - **USB 空口总线降轮询（`实测` PASS）**：`debug.x1e_usb_idle_stats` 实测 `backoff=1 bus0(w=2333 ev=3 cur=200ms) bus1(w=2333 ev=3 cur=200ms) bus2(w=2334 ev=3 cur=200ms)`，3 条空口总线已自动由 `50 ms`（`60 Hz`）降频至 **`200 ms`（`15 Hz`，`-75%`）**；后续再评估空口 PHY/GDSC 门控。
- [x] **L2-6 根治 `kernel_task` 1,175 次/秒空闲唤醒源（✅ `2026-12-21` `428d4f5a` KC 实机验收全绿 PASS）**：
  - **实机对比（`d9822857` -> `428d4f5a`，`实测` PASS）**：
    - `kernel_task` CPU 占用由 **`11.7%` 腰斩至 `5.2%`（`-55.6%`）**；
    - `kernel_task` 空闲唤醒率由 **`1,175 次/秒`** 骤降至 **`~230 次/秒`（含冷启期，削减约 `80%`）**；
    - 功能零回归：`debug.x1e_fastrpc_status` `calls=3210 ok=656 err=0`，`debug.x1e_cdsp_stats` `stage=11 invOk=31 invErr=0 aneCalls=28 irqEn=1 irqOk=132`。
  - **根因定位（`源码核实`，直接解释 §3.8 `kernel_task` 53 分钟 `373.8 万` 唤醒 / `11.7%` CPU）**：
    1. **[X1EFastRpcStd.h](../../tools/stage1-kc/native-display/X1EFastRpcStd.h) ADSP `sensor_pd` `reverseLoopThreadEntry` 空闲死循环 `1,000 Hz`（绝对头号元凶，占 `~998 次/秒`）**：`X1E_FRPC_LISTENER_NEXT2` 以 `timeoutMs=0` 无限等待时，原 `invokeSyncSlot()` 每 **`1 ms`** 唤醒一次、抢 `gX1EBattLock` 并轮询非缓存 SMEM GLINK，持续阻止 CPUIdle `level=2` 簇留存与 DDR 降频；
    2. **[X1ECdspService.cpp](../../tools/stage1-kc/native-cdsp/X1ECdspService.cpp) `glinkPollerThread` 空闲唤醒 `200 Hz`**：`activeForeground==0` 时即使硬件 CDSP IRQ（`irq=1`）已正常挂接并会调用 `kickPoller()`，仍每 **`5 ms`** 固定唤醒一次；
    3. **叠加 `L2-1`（`gov=4` `167 -> 31/62.5 Hz`）与 `L2-5`（USB 空口 `60 -> 15 Hz`）**：开机稳态内核主动唤醒预计由 **`~1,400 次/秒` 断崖压降至 `< 80 次/秒`（`-94%`）**（`推断`，待实机 `top` 复测确认）。
  - **已实现改动**：
    1. `X1EFastRpcStd.h`：`glinkRecvCb()` / `glinkStateCb()` / `stopListener()` 收到响应或断开时立即 `thread_wakeup(&slot.rspReady)`；`invokeSyncSlot()` 对 `timeoutMs==0` 长驻监听采用 `1 -> 4 -> 20 -> 500 ms` 渐进 `assert_wait_deadline` 退避（开机文件突发期保持 `<1 ms` 零延迟，`x1eBattTimerCb` 仍每 `200 ms` 泵 GLINK 并零延迟唤醒，空闲唤醒 `1000 Hz -> 2 Hz`）；
    2. `X1ECdspService.cpp`：`activeForeground==0` 且 CDSP IRQ 在线时将空闲等待由 `5 ms` 放宽至 **`200 ms`**（无 IRQ 回退 `25 ms`），并增加 `seenIdle` 序列核对防丢唤醒；
    3. 顺手加固：`X1EVpu33Engine.h` / `X1EVpu33Decoder.h` 在 `ensureReadyLocked()` 唤醒后早退路径补挂 `scheduleIdlePowerOffLocked()`；`X1ENVMeBlock.cpp` / `X1EWifi.cpp` 提前预分配 `gNvmeAspmLock` / `gWifiAspmLock`。
  - **Linux 构建与离线校验（`实测` PASS）**：
    - 4 套宿主单测（`test_cpufreq_policy` 15/15、`test_sleep_board_power`、`test_fastrpc_sensors` 含抗抖稳定器、`test_vpu33_hfi_host`）Linux **ASan + UBSan** 全绿；
    - `26C60` KC 已编译装配完成：`kc-x1e.macho` SHA-256 **`428d4f5aa91998b185f0d323975ddcfe6dc97badc01761153f004c5b1104a883`**、`kc-x1e.macho.adt` **`51cc3d5a346448e726c9bed4e01bc5ee1930a805e48f86339713def4a50f4d15`**；`verify_stage1.py` 与 `check-bootargs-len.py`（`370/1023 B`）全绿，待确认写入 `/boot` 实机验收。

---

## 5. 深睡待机功耗优化清单（原 `B06` 完整保留）

> **前置基线**：`T06`（PR #29 原生深度睡眠）已闭环并合入 `dev`（`99.89–99.90%` APSS 整簇硬件断电、Lid PDC `0.203–0.214 s` 秒醒、Wi-Fi 含 802.1X 全自动重连、NTP 漂移 `-4.8 ms`）。

### 5.1 前置实测：获取无虚电稳态深睡基线
- [ ] **S0 无虚电 `>= 1–2 h`（或整晚）合盖深睡实测**：
  1. 拔掉电源正常亮屏使用 **>= 10 分钟**（避开快充后电芯表面虚压回落窗口）；
  2. 运行 §2.1 记录睡前 `mWh` 与时间戳；
  3. 合盖深睡 `1–2 h` 以上，开盖后**不插电**立即运行 §2.1 计算 `ΔWh / 小时`（目标基线 `<= 0.8 W`，即 `<= 1.2%/h`）。

### 5.2 三梯队深睡下探路线
- [ ] **S1 第一梯队（低风险、最优先，目标 `0.5–0.6 W`）**：
  1. **`VPU33` 接入 `IOPower` / 睡眠断电**（同 `L2-3`，亮屏/深睡一并闭环）；
  2. **`CDSP / NPU` 睡眠门控**（`18m14s` 深睡期 `smem_now` 的 `cdsp(c=10, ms=1234)` 一次未增，结合 `L1-2` 实测决定是否在 `X1ECdspService` 接入 `IOPower`）；
  3. **修复 `X1EUsbXhci` 第 2 次及以后睡眠跳过 DWC3 门控**（`tools/stage1-kc/native-usb/X1EUsbXhci.cpp`：`实测` 冷启第 1 轮 `sleep_ok=1 wake_ok=1 c0(gctl=0x101005,...)`，第 2 轮起 `dwc3EnterSleep` 读 `capLen` 越界提前返回致 `c0(gctl=0,p2=0,p3=0)`，需核查 GDSC 恢复后 MMIO 映射与配对恢复）。
- [ ] **S2 第二梯队（高难度硬骨头，冲刺原厂 Windows 11 `0.3–0.4 W`）：打通 `CXSD / AOSD`**：
  - 当前 `rpmh_mask=0x42` 刻意跳过 `MMCX`、`CX/MX` ARC 与 `XO`，`aop_now: aosd=0 cxsd=0 ddr=0`；
  - 建议开独立实验分支 `exp/deep-sleep-aosd`，逐位放开 `debug.x1e_sleep_rpmh_mask`（`MMCX -> CX/MX/DDR ARC -> XO`），结合 iSC 日志环修复各外设域断电冷恢复路径，并确认 ADSP/CDSP/PCIe4/NVMe 均释放 `XO/CX` 投票。
- [ ] **S3 第三梯队（低风险锦上添花，再省 `0.05–0.1 W`）：延长 QTMR 切片或真停 SBSA GWDT**：
  - 当前每 `30 s` 唤醒 CPU 0 喂 45 s SBSA GWDT（8 小时约 960 次短暂唤醒）；在 `efed29c` 已修正 GWDT 控制帧基址（`0x1C840000`）的前提下，可评估睡前写 `WCS=0` 暂停看门狗或将切片拉长至 `3–5 min`。

---

## 6. 已完成修复与历史排查流水账（归档留证）

### 6.1 `2026-12-21 00:32–01:45`：动态航拍壁纸 `VPU33` 死锁根治（`实测` PASS）
- **根因**：`WallpaperAerialsExtension` 以同步单帧模式（`decodeFlags=0x0`）解码 4K HEVC B 帧金字塔，每发 1 帧阻塞等输出，而 VPU33 硬件解码器收到 `sub=1` 单帧不吐首帧形成死锁（壁纸静止不动 + 2 条内核线程占 `8.3%` CPU + `vpuActiveCount > 0` 锁死 `DDR BW 7`）；中途 `fault=1` 返 `-12903` 时 `VideoToolbox` 不切软解反以 `72,000 次/分` 狂发 `dfrm` 烧掉 `78%` CPU。
- **修复**：在 [X1EVtDecoder.h](../../tools/stage1-kc/native-video/daemon/X1EVtDecoder.h) + [x1e_vt_encoderd.mm](../../tools/stage1-kc/native-video/daemon/x1e_vt_encoderd.mm) 实现四项改进：（1）`dsta` 阶段识别 `WallpaperAerialsExtension` / `WallpaperVideoExtension` / `NeptuneOneExtension` 直返 `-12900` 回退 Apple 原生 NEON 解码；（2）空闲零 `decPoll()`；（3）10 秒空闲自动 `decClose()` 释放 `VPU33` 与 DDR 带宽锁并按需重连；（4）2.5 秒 VPU 卡死看门狗 + `faulted` 返 `-12911`。
- **验收**：通用二进制（`arm64 + arm64e`，SHA-256 `4f97ad9bcd7c5e889f0d434b147a6d120b97418333409c52f04da44269dda894`）部署至 `/usr/local/libexec/x1e-vt-encoderd`（原版 `.bak`）；动态壁纸正常播放，`0` 条 `dfrm reject`，双进程稳态 `0.0%` CPU，整机温度 `73.5 -> 53.0 °C`（`-20.5 °C`）。

### 6.2 `2026-12-21 10:28–10:33`：`d9822857` 恢复 CPUIdle/OSI + 均衡 GPU DCVS（`实测` PASS）
- `config/unixnu.toml` 移除 `x1e-cpuidle=0 x1e-sleep-psci-osi=0`（缩至 `370/1023 B`），冷启默认 `level=1 psci=1 osi=1`（`core_ok=2,746,390 err=0`），并支持热升 `level=2`（`cl0_ok=157,212 cl1_ok=76,473 err=0`），叠加 `pd_mode=4` 深睡零冲突。
- `X1EAdrenoGmu.cpp` 固化默认 `compute_boost=0 / dcvs_target=65 / dcvs_swap_opp=3 / anim_opp=3 / wakeOpp=5`，跨深睡 GPU Slumber `warm=2 cold=0 fail=0 (4.34 ms)`。
