# 已毕业：USB 扩展坞 / 内置摄像头 / 双 Bank NVRAM / iCloud / `nullfs` / 单测兼容

> **覆盖模块**：`X1EUsbXhci`、`X1ECamera` + CMIO、`X1ENVMeBlock` + `X1ENVRAMController` + `DarwinBoot`、`X1EEAN` + `X1ESoftwareAES` + `FairPlayIOKit`、XNU `0043 nullfs`、`test_x1e_s2idle.sh`

---

## 1. USB 扩展坞 / 全 Hub 下游口通用唤醒（千兆有线网卡 + 鼠标）
- **关键提交**：`85e6406`、`74a2e60`、`217223b`
- **根因与修复**：
  - 对照 A/B 实测破案：普通外置 USB 2.0/3.0 Hub 下游口在 `Address Device` 后全部卡死在挂起态（`PORT_SUSPEND` / `U3`，`CurrentPowerState=1`），导致 `GET_DESCRIPTOR` 报 `0xe00002ed`；
  - 在 `X1EUsbXhci.cpp` 对所有设备泛化 `X1EUsbTouchDevice`（可通过 `x1e-usb-hub-wake=0` 回退），在首条 `GET_DESCRIPTOR (len=8 || 18)` 前沿 IORegistry 由外向内唤醒最多 4 级 Hub 跳点（USB 2.0 清 `PORT_SUSPEND`、USB 3.0 切 `PORT_LINK_STATE=U0`）；新增非 root 可读 64 KiB 环形日志 `debug.x1e_usb_log`；
  - `build-kc-x1e.sh` 解除 CDC-ECM `IOMatchDefer`。
- **实测结论**：VIA Labs 扩展坞下游 Realtek `RTL8153`（`0bda:8153`）5 Gbps 枚举生成 `en1`（`1000baseT <full-duplex>`、跑通有线 802.1X EAP-PEAP 与 DHCP，`ping 223.5.5.5` 4/4 零丢包 avg 6.58 ms），外接鼠标正常使用，`EnumerationFailureCount=0`。

---

## 2. 内置摄像头（上游独立 `X1ECamera` + `'usb '` CMIO 扩展）
- **关键提交**：`a05a538`、`126e16d`
- **已落地机制**：采用上游方案 A 独立 `X1ECamera` kext（`build-kc-x1e.sh` 自动发现 `build/camera-linux`）+ `tools/stage5-camera/cmio/` `'usb '` 传输类型（彻底规避内置 `'bltn'` 触发 ExclaveOS `CASecureIndicatorLayer` `WindowServer` 崩溃），`lp-sip0=2051 (0x803)` 放行 `sysextd`。
- **实测结论**：`com.x1e.camera.sysext.Extension [activated enabled]`，`OV02C10` 1080p 实拍流畅、物理隐私开关停流/灭灯/黑帧无崩溃。

---

## 3. 双 Bank NVMe NVRAM 跨重启持久化
- **关键提交**：`6a75abb`、`7736c33`、`43c727e`、`8676ccb`
- **已落地机制**：
  - iSC 尾部划出零冲突 `+960..+1023`（2 × 8 KiB A/B CHRP 银行，klog 环调至 480 KiB）；
  - `DarwinBoot.efi`（`darwinboot-zzz-nvram-load.patch`）启动期校验 Adler-32 并载入最高 generation 银行至 `/chosen/nvram-proxy-data`；
  - `X1ENVMeBlock.cpp` 注册 `X1ENVRAMController : public IONVRAMController`（`SYSCTL_OID_MANUAL` 消除开机 Panic，零 8 KiB 内核栈缓冲），`test_nvram_chrp.cpp` 全绿。
- **实测结论**：`nvram` 写入自动刷盘轮换 Bank，正常重启与异常强断电重启后变量与 `01:battery-health` 完整读回（`errs=0`）。

---

## 4. iCloud / 照片同步（`X1EEAN` + `FairPlayIOKit` + `X1ESoftwareAES` + `dasd`）
- **关键提交**：`0852def`、`98999fd`、`430d0cb`
- **已落地机制**：
  - `X1EEAN` 利用 iSC 尾部后 512 KiB（2×256 KiB A/B + CRC32 + NVMe Flush）持久化；`DarwinBoot` 播种 UEFI UTC 墙钟；`en0` 标记 `IOPrimaryInterface=Yes`；
  - 保留 `com.apple.driver.FairPlayIOKit`、`X1ESoftwareAES` 补齐 ECB/CTR 与 `getSupportedOptions()=0x1d`、启用 `com.apple.fairplayd` 解决 `adid -43004`；
  - 从 `k27-deny-exec` 放行 `/usr/libexec/dasd` 解决相册同步 `BGST Code=3`。
- **实测结论**：`adi.pb`（670 B）持久化落盘、`X1EEAN fails=0`、`X1ESoftwareAES errs=0`，iCloud 登录与照片同步跨重启稳定。

---

## 5. XNU `nullfs`、`0045 mockfs`、6 路 SMMU `0x68` 与构建门禁
- **关键提交**：`9de101a`、`126e16d`、`96b8969`、`a75de84`、`be43233`
- **实测结论**：
  - `patches/xnu-x1e/0043-x1e-enable-nullfs.patch` 与 `0045-x1e-mockfs-small-typenum.patch`（上游 `6ba03ad` #24）编入内核，`vfs.generic.maxtypenum` 降至 **`29`**，`lsvfs` 耗时 **`0.006 s`** 且含 `nullfs`/`mockfs`；
  - 合入上游 `6ba03ad` #21/#22/#23：6 路驱动（Audio / Camera / CDSP / FastRPC / USB xHCI / VPU33）SMMU GR0 失效偏移统一修正为 `0x68`（`TLBIALLNSNH`），`SnapI2CHID` 升级 O(1) `SnapHIDReportQueue` 与 PTP 兼容（Camera 开流 103 帧零丢帧、HID 单测全绿）；
  - 合入 PR #26 `tools/check-bootargs-len.py` 并接入 `deploy-esp.sh` 强制校验 `unixnu.toml <= 1023 B`（当前 `405 / 1023 B`）；
  - `test_x1e_s2idle.c` 补 `#ifndef __unused`、`test_x1e_s2idle.sh` 在 Darwin 自动切换 UBSan-only，macOS 本机直接运行 `plain` 与 `sanitizers` #1–#28 全绿。
