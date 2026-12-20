# 已毕业：Wi-Fi / 802.1X 企业网 / AWDL / 蓝牙 / AirDrop

> **覆盖模块**：`Ath12kWifi`、`X1EWifi`、`X1EApple80211`、`X1EWifiAwdl`、`X1EEthernet`、`x1e-wpa_supplicant`、`X1EBluetooth`、`X1EBtH4`  
> **低优补测项**：802.1X 切换耗时复测见 `../backlog/05-wifi-8021x-fast-switch-retest.md`（最低优先级）；同 Apple ID AirDrop 平台限制见 `../backlog/03-airdrop-same-account-limit.md`。

---

## 1. Wi-Fi 开机自动连网、断连稳定性与醒后保活
- **关键提交**：`34df2c3`、`66c2676`、`6d4cf84`
- **已解决根因**：
  1. **开机无网 / `ENETDOWN (50)`**：推迟 `X1EWifi.cpp` 首次 `nw_wifi_power(1)` 至 `st.channels > 0` 后，修正 `nw_mainline.c:ready()` 尊重 `radio.enabled`；冷启动零手动开关自动连网。
  2. **停用/重启 supplicant 触发 `lx_rt.c:249` 停机**：新增 `patches/drivers/Ath12kWifi-control-toplevel.patch` 引入 `LX_WQ_TOPLEVEL`，隔离 `control_work` 嵌套调用 `cancel_work_sync()`。
  3. **醒后 Wi-Fi 断联 + 20 秒卡死**：`X1EApple80211.cpp` `case kPower` 对 `on && gPower && state != OFF` 做幂等短路（保留现有连接不重走 `clear_connection()`）；`build-ath12k-objs.py` 新增 `patch_reg_nonblocking_chan_list()`（W16）消除 `ath12k_regd_update_chan_list_work()` 在单执行器下的 20 秒同步阻塞死锁。
  4. **定向频点快连**：`patches/drivers/Ath12kWifi-fast-join-scan.patch` 新增堆分配 32×16 持久 `ssid_freq_cache`、三级扫网状态机（缓存频点 → 40 个非 6 GHz 信道 → 全频段）与 `8000 ms` 控制 RPC 超时；5 GHz 开机连网实测 **`0.354 s`**，`BusyUI: FALSE`。

---

## 2. 802.1X 企业网 Wi-Fi
- **关键提交**：`85e6406`、`ba78bc0`、`74a2e60`、`34df2c3`、`217223b`
- **已解决四层阻塞**：
  1. `X1EWifiUserClient` 校验 `com.apple.wlan.authentication` 放行普通用户态 `eapolclient` 下发 `APPLE80211_IOC_CIPHER_KEY`（消除 `0xe00002c1`）；
  2. `prepare-supplicant.py` 为 `CONFIG_DRIVER_SHENG` 启用真实 `pmksa_cache.c` 并放宽 `wpa.c:wpa_supplicant_get_pmk()` 的 `sm->eapol` 判空；`nw_supplicant_set_external_pmk()` 传入真实 BSSID 回退链；
  3. 4-way 完成后在 `X1EEthernet` 补发 `eapolclient` 监听的 `kIOMessageServicePropertyChange`（`0xe0000130`），对齐 `AUTH_UPPER` 位掩码（`0x1`/`0x4`/`0x80`）。
- **实测结论**：5 GHz 802.1X 企业网跑通 EAP-PEAP → PMKSA → 4-way → DHCP `BOUND`（`400.0 Mbps`，`ping 223.5.5.5` 4/4 零丢包），当前 `/usr/local/libexec/x1e-wpa_supplicant` SHA-256 为 `81abee6a...`。

---

## 3. AWDL 与蓝牙（BT 5.0 扩展广播 & AirDrop「所有人」）
- **关键提交**：`4f9a05c`、`e97d317`、`f5eff89`、`59fb773`、`02b79d1`
- **已落地机制**：
  - 默认 `x1e-awdl-dp=0`（2.4/5 GHz 双通），严格限定 `coex2g=1` 仅在 2.4 GHz ROC 驻留期生效；`X1EWifi` 非 `OFF` 即触发 `x1e_a80211_driver_available()` 消除 `wifip2pd` 开机早期 `there is no Wi-Fi` 死锁；
  - `unixnu.toml` 组合 `bt_pcie_srs=1 bt-transport-override=1` 走 UART H4 + Sunrise Model 5000（开启 `enableBTSpecAdvertisingSets=1` / `maxAdvHandles=8`）；
  - `X1EBtH4.c` 补齐 `0xFC1A`、`0xFDD0` 白名单（`[01 17] -> 0x85 (BCM_4355)` 等）并将 `[04 01]`（`_SRS_LESetScanEnable`）双向翻译为标准 BT 5.0 HCI `0x2042`（含规范降级防 `0x12` 报错，409 项宿主 ASan/UBSan 单测全绿）。
- **实测结论**：零手动 `sysctl` 覆盖，蓝牙稳态 `State: On / BCM_4355` 零重启循环，AirPods、BLE 扫描与 AirDrop「所有人」双向收发均通过。
