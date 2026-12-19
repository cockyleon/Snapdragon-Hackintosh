---
id: B02
title: USB-C 扩展坞 HDMI 输出（2-lane DP + USB 3.0 Combo 模式）
status: backlog
priority: P3
env: linux -> macos
needs_kc_rebuild: true
needs_esp_update: true
apfs_volumes: []
files_touched:
  - tools/stage1-kc/native-display/X1ETypecDp.h
updated: 2026-12-19
---

# B02：USB-C 扩展坞 HDMI（2-lane DP + USB 3.0 Combo 模式）

> **当前策略**：按需暂缓。日常外接 HDMI/DP 显示器请使用**纯 Type-C 转 HDMI/DP 线或直连显示器**（协商 `mux=2, pin=3/5` 4-lane 纯 DP）接入空闲 Type-C 口。

---

## 1. 实测现象（2026-12-18 实测）
- 在已正常跑通 `USB3.0 Hub`（`2109:0817`）+ `RTL8153` 千兆网卡 + 鼠标的 VIA Labs USB-C 扩展坞上接入 HDMI 线，外接屏幕无信号；
- `sysctl debug.x1e_typec_status` 确认底层 PD / PMIC GLINK PAN 已正常握手并检测到热插拔：
  - `p2(v=1,o=1,m=3,pin=4,hpd=1,svid=0xff01,ext=0x44)`（`mux=3` USB3+DP Combo、`pin=4` Pin Assignment D 2-lane DP）；
- 但 `debug.x1e_dp0_port=0`、`debug.x1e_dp0_changes=0`、`debug.x1e_dp0_status=unprobed`，`x1e-dp0d` 未触发建链。

---

## 2. 源码根因定位
1. `tools/stage1-kc/native-display/X1ETypecDp.h:218-222` 的 `desktopPort()` 硬性限定 `port.mux == 2u && (port.pinAssign == 3u || port.pinAssign == 5u)`，主动过滤了 `mux=3, pin=4`；
2. 后续 AUX/EDID（`L2456`）与链路训练入口（`L2638`）同样对 `p0.mux != 2u` 直接报错返回。

---

## 3. 后续实现注意事项（不可直接放行 `mux==3`）
直接放开 `mux == 3` 会打断同口正在工作的 USB 3.0 设备（如 `RTL8153` 掉线），后续实现必须同步完成以下 4 点：
1. `qmpComInitDp()`（`X1ETypecDp.h:1957-1989`）会写 `kQmpComResetOvrdCtrl |= 0x3F` 与 `kQmpComSwReset`，在 Combo 模式下须避免重置公共 Combo PHY；
2. `qmpDpPhyPowerOn()`（`X1ETypecDp.h:800-862`）同时覆写了 `TXA` 与 `TXB` 两组 lane，Combo 模式下须按正反插方向（`flipped`）仅配置 DP 对应的半边 TX lane；
3. `releasePortLocked()`（`X1ETypecDp.h:2413-2417`）当前对 `mux >= 3` 跳过 PHY 路由恢复，须补齐清理路径；
4. 2-lane HBR2 有效带宽上限约 8.64 Gbps，须避开 4-lane 专属高刷切换路径。
