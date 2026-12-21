# 已毕业：Wi-Fi / 802.1X 企业网 / AWDL / 蓝牙 / AirDrop

> **覆盖模块**：`Ath12kWifi`、`X1EWifi`、`X1EApple80211`、`X1EWifiAwdl`、`X1EEthernet`、`x1e-wpa_supplicant`、`X1EBluetooth`、`X1EBtH4`  
> **平台限制项**：同 Apple ID AirDrop 平台限制见 `../backlog/03-airdrop-same-account-limit.md`（802.1X 企业网定向快切与深睡醒后自动重连已于 2026-12-21 实机验收毕业）。

---

## 1. Wi-Fi 开机自动连网、断连稳定性与醒后保活
- **关键提交**：`34df2c3`、`66c2676`、`6d4cf84`
- **已解决根因**：
  1. **开机无网 / `ENETDOWN (50)`**：推迟 `X1EWifi.cpp` 首次 `nw_wifi_power(1)` 至 `st.channels > 0` 后，修正 `nw_mainline.c:ready()` 尊重 `radio.enabled`；冷启动零手动开关自动连网。
  2. **停用/重启 supplicant 触发 `lx_rt.c:249` 停机**：新增 `patches/drivers/Ath12kWifi-control-toplevel.patch` 引入 `LX_WQ_TOPLEVEL`，隔离 `control_work` 嵌套调用 `cancel_work_sync()`。
  3. **醒后 Wi-Fi 断联 + 20 秒卡死**：`X1EApple80211.cpp` `case kPower` 对 `on && gPower && state != OFF` 做幂等短路（保留现有连接不重走 `clear_connection()`）；`build-ath12k-objs.py` 新增 `patch_reg_nonblocking_chan_list()`（W16）消除 `ath12k_regd_update_chan_list_work()` 在单执行器下的 20 秒同步阻塞死锁。
  4. **定向频点快连**：`patches/drivers/Ath12kWifi-fast-join-scan.patch` 新增堆分配 32×16 持久 `ssid_freq_cache`、三级扫网状态机（缓存频点 → 40 个非 6 GHz 信道 → 全频段）与 `8000 ms` 控制 RPC 超时；5 GHz 开机连网实测 **`0.354 s`**，`BusyUI: FALSE`。
  5. **深度睡眠 MHI M3 / PCIe4 ASPM 与醒后秒级自动重连**（`c534c38`、`ba31f56`、`5c9ba72`、`969a42f`）：
     - 精炼 `patches/drivers/Ath12kWifi-x1e-m3-sleep.patch` 叠加于 `802.1X + fast-join` 之上（睡眠期进 MHI M3 + PCIe4 ASPM L1/L1SS，绝不拉低 `PERST#`）；
     - `X1EWifi.cpp` 引入独立原子标志 `gWifiIrqMasked` 与 `gWifiSuspended` 解耦，唤醒时先清 `gWifiIrqMasked=0` 并恢复 DWC iMSI `0x820..0x82C=0`，彻底根治醒后首条 MSI 触发 `0x82C=0xffffffff` 永久锁死；
     - `X1EApple80211.cpp` 新增 `x1e_a80211_post_wake()`（清理残留关联/扫描/AWDL 节流态并补发 `post_link_down(true, 1)` + `kEvPowerChanged`），且 `setPowerState(kOn)` 先发 `en0` `post_wake` 再拉起 `awdl0`，根治长睡早醒 `airportd` 误判 `WiFiOff (82)` 退避 481 s 不重连；`3fd40792` 实测跨 `pd_mode=4` APSS 整簇断电后 **`32 ms` 退 M3、`3.33 s` 全自动重连并获 IPv4**（`imsi_mask=0`）。

---

## 2. 802.1X 企业网 Wi-Fi
- **关键提交**：`85e6406`、`ba78bc0`、`74a2e60`、`34df2c3`、`217223b`
- **已解决四层阻塞**：
  1. `X1EWifiUserClient` 校验 `com.apple.wlan.authentication` 放行普通用户态 `eapolclient` 下发 `APPLE80211_IOC_CIPHER_KEY`（消除 `0xe00002c1`）；
  2. `prepare-supplicant.py` 为 `CONFIG_DRIVER_SHENG` 启用真实 `pmksa_cache.c` 并放宽 `wpa.c:wpa_supplicant_get_pmk()` 的 `sm->eapol` 判空；`nw_supplicant_set_external_pmk()` 传入真实 BSSID 回退链；
  3. 4-way 完成后在 `X1EEthernet` 补发 `eapolclient` 监听的 `kIOMessageServicePropertyChange`（`0xe0000130`），对齐 `AUTH_UPPER` 位掩码（`0x1`/`0x4`/`0x80`）。
- **实测结论**：
  - 5 GHz 802.1X 企业网跑通 EAP-PEAP → PMKSA → 4-way → DHCP `BOUND`（`400.0 Mbps`，`ping 223.5.5.5` 4/4 零丢包），当前 `/usr/local/libexec/x1e-wpa_supplicant` SHA-256 为 `81abee6a1fd9f7b3ca7d9c8921c2da8c07f1b26a793a628903a1d45679125440`；
  - **定向快切验收毕业（2026-12-21 `d9822857` KC `实测`）**：从 2.4 GHz 个人热点切换至 5 GHz 802.1X 企业网（`5280 MHz, auth 0x1/0x4`），`+19 ms` 命中 `sheng: join request enterprise=1 hint_freqs=6 first=5280 stage=1` 并立即清除 ignore list（零 `CTRL-EVENT-TERMINATING` 重启、零 10 s ignore list 阻塞），**`0.249 s`** 完成 802.11 关联，含 RADIUS/EAP-PEAP 交互与 4-way 握手全程 **`5.405 s`**（较早期 ~42 s 缩短约 87%）；
  - **跨 `pd_mode=4` 深睡自动重连 802.1X 验收（2026-12-21 `d9822857` KC `实测`）**：醒后零手点同样命中 `hint_freqs=6 first=5280 stage=1`，**`0.129 s`** 完成 802.11 关联，全程 **`5.284 s`** 完成 EAP-PEAP + 4-way 自动重连。

---

## 3. AWDL 与蓝牙（BT 5.0 扩展广播 & AirDrop「所有人」）
- **关键提交**：`4f9a05c`、`e97d317`、`f5eff89`、`59fb773`、`02b79d1`
- **已落地机制**：
  - 默认 `x1e-awdl-dp=0`（2.4/5 GHz 双通），严格限定 `coex2g=1` 仅在 2.4 GHz ROC 驻留期生效；`X1EWifi` 非 `OFF` 即触发 `x1e_a80211_driver_available()` 消除 `wifip2pd` 开机早期 `there is no Wi-Fi` 死锁；
  - `unixnu.toml` 组合 `bt_pcie_srs=1 bt-transport-override=1` 走 UART H4 + Sunrise Model 5000（开启 `enableBTSpecAdvertisingSets=1` / `maxAdvHandles=8`）；
  - `X1EBtH4.c` 补齐 `0xFC1A`、`0xFDD0` 白名单（`[01 17] -> 0x85 (BCM_4355)` 等）并将 `[04 01]`（`_SRS_LESetScanEnable`）双向翻译为标准 BT 5.0 HCI `0x2042`（含规范降级防 `0x12` 报错，409 项宿主 ASan/UBSan 单测全绿）。
- **实测结论**：零手动 `sysctl` 覆盖，蓝牙稳态 `State: On / BCM_4355` 零重启循环，AirPods、BLE 扫描与 AirDrop「所有人」双向收发均通过。
