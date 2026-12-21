# 双端环境备忘、硬性红线与排错手册

> **供所有 Agent 在执行构建、部署、实测前必读。**

---

## 一、硬性安全红线（不可违反）

1. **固件与引导保护**：
   - 严禁写入固件分区；严禁修改 UEFI `BootOrder`（仅允许使用一次性 `efibootmgr --bootnext 0003`）；保留 Omarchy Linux 与 Windows 11 启动项。
   - 修改 ESP（`/boot`）、固件、启动项或写入 macOS 只读系统卷 `/` 前，必须先获用户确认并做好备份。
2. **APFS 双卷读写禁令（`linux-apfs-rw` 内核 Oops 铁律）**：
   - 在 Linux 侧使用 `linux-apfs-rw` 挂载 `/dev/nvme0n1p4` 时，**严禁同时读写挂载同一 APFS 容器的两个卷（`vol=0` System 与 `vol=1` Data）**。
   - 根因（实测 + 源码证实）：`build/linux-apfs-rw/transaction.c:440-458` 仅在 `nx_trans->t_starts_count == 0` 时初始化卷 omap/catalog；延迟事务未提交时写第二卷会触发 `NULL pointer dereference at 0x40` 并永久锁死容器级 `nxi->nx_big_sem`（需重启 Linux 才能恢复，CoW 保证盘面零损坏）。
   - **正确做法**：严格单卷串行操作——挂载 1 个卷 → 写入并校验 SHA-256 → `sync && umount` → `blockdev --flushbufs /dev/nvme0n1p4` → 再挂载另一卷。
3. **DarwinBoot 启动参数硬上限**：
   - `DarwinBoot.c` 中 `CommandLine[1024]` 上限为 **1023 字节**，超长直接 `EFI_BAD_BUFFER_SIZE` 拒绝启动。
   - 当前 `config/unixnu.toml` 单条 `macOS 27` 启动项长度约 `405 / 1023` 字节（已固化 `x1e-sleep=1 x1e-gpu-slumber=1`；由 `tools/check-bootargs-len.py` 在部署前强制门禁校验）；日常稳态开关已内置为各原生 kext 默认值（保留 boot-arg 覆盖）。
4. **隐私与洁净室规范**：
   - 严禁提交 `config/machine.env`、序列号、UUID、密码、密钥、私网 IP、个人路径或 Apple/厂商专有二进制。
   - 结论严格标注 `实测` / `上游文档` / `推断`。

---

## 二、Git 与双端同步环境备忘

- **远端仓库**：
  - `origin`：`git@github.com:cockyleon/Snapdragon-Hackintosh.git`（个人 fork，日常推送 `dev`）
  - `upstream`：访问 `sqlsec/Snapdragon-Hackintosh` **优先用 SSH**（`git@github.com:sqlsec/Snapdragon-Hackintosh.git`）；本机 HTTPS 容易超时。
    ```bash
    git fetch git@github.com:sqlsec/Snapdragon-Hackintosh.git main:refs/remotes/upstream/main --tags
    ```
- **分支约定**：
  - `dev`：日常开发与实测主分支（禁止对 `dev` 未经确认 `--force` 强推）。
  - `main`：跟随上游，推送前需先确认。
  - `archive/dev-a28483e`：早期基线归档分支。
- **Linux 侧无 GitHub 凭据时的离线同步**：
  - 若 Linux 侧无法直推 GitHub，可导出 `git bundle create ../linux-dev-latest.bundle origin/dev..dev` 写入 macOS Data 卷（`vol=1`），进 macOS 后 `git pull --ff-only ../linux-dev-latest.bundle dev && git push origin dev`。

---

## 三、测试与编译环境差异

- **macOS 侧宿主 C++ 单测**：
  - 本机 X1E macOS 内核下 `-fsanitize=address` 会报 `ReserveShadowMemoryRange failed (errno: 12)`。
  - **macOS 侧仅启用 `-fsanitize=undefined`**；ASan 留给 Linux 侧执行。
- **macOS 侧 `zsh` 日志命令**：
  - `zsh` 中 `log` 为 shell 内建命令，读取 Unified Logs 必须使用完整路径 `/usr/bin/log show ...`。
- **macOS 侧不透明 `sysctl`（`CTLTYPE_OPAQUE`）**：
  - 如 `debug.x1e_wifi_stats`、`debug.x1e_usb_log`、`debug.x1e_bt_hci_log`、`debug.x1e_wifi_a80211_log`，须用 `sysctl -b <name> | tr -d '\0'`，不能用 `sysctl -n`。
- **macOS 侧复制受 `SF_RESTRICTED` 保护的系统 App**：
  - 实测 `/usr/bin/ditto` 会报 `Operation not permitted`，改用 `/bin/cp -RP`。

---

## 四、iSC 内核日志与 ESP 布局速查

- **iSC 分区尾部布局（零冲突）**：
  - klog 日志环：480 KiB（`960` LBAs）
  - 双 Bank NVMe NVRAM：`+960..+1023`（32 KiB：2 × 8 KiB A/B CHRP + 16 KiB 预留）
  - `X1EEAN` 持久化槽：`+1024..+2047`（512 KiB：2 × 256 KiB A/B）
- **发生黑屏/卡死/Panic 后的强制取证顺序**：
  - 强关机后**下一次开机务必直接选 Omarchy Linux（不要先进 macOS 覆盖 iSC 环）**，执行：
    ```bash
    sudo bash ~/Snapdragon-Hackintosh/tools/fetch-xnu-log.sh build/xnu-crash-$(date +%Y%m%d-%H%M%S).log
    ```
- **常用 Linux 构建与部署命令（务必显式指定 `26C60` Profile，否则会默认回落到旧版 `legacy` Darwin 25.5.0 内核！）**：
  - 仅重链 kext / KC（不改 XNU 内核本体）：
    ```bash
    X1E_KC_PROFILE=26C60 KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh
    python3 tools/stage1-kernel/verify_stage1.py --adt build/xnu-x1e/26C60/efi/kc-x1e.macho.adt
    sudo bash tools/deploy-esp.sh --esp /boot --kc-profile 26C60
    ```
  - 说明：`build-kc-x1e.sh` 未设 `X1E_KC_PROFILE` 时默认走 `legacy`（`build/xnu-x1e/kernel-x1e-kc.macho`，旧版无 PR #29 深睡的 `25.5.0` 内核），`deploy-esp.sh` 已加门禁校验（`unixnu.toml` 含 `x1e-sleep=1` 时拒绝部署缺少 `Darwin 27.3.0` / `x1e_sleep_pd_mode` 的 KC）。
  - 交叉编译 NativeMetal `91d38c1`：
    ```bash
    SKIP_RUST=1 bash tools/stage4-native-metal/build-bundle-91d38c1-linux.sh
    ```
