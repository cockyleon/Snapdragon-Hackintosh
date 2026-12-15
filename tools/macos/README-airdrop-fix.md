# X1E AirDrop `SameAccount` 无损测试与绕过脚本使用说明

本工具组用于排查并绕过 Snapdragon X1E（Yoga Slim 7x）运行 macOS 时，因缺少苹果硬件 SEP BAA（`FTErrorDomain 6001 / ServerRegistrationUnsupported`）导致本机 `sharingd` 在隔空投送（AirDrop）中卡在 `SameAccount` 识别/校验路径的问题（情况 A）。

## 核心安全保证（不影响后续 macOS 升级）

- **零修改 `/System` 系统卷**：不破坏 SSV 密封快照，macOS 小版本 / 大版本 OTA 升级不受影响。
- **零修改 `config/machine.env` / SMBIOS / 钥匙串 / Apple ID**。
- **全部文件隔离在用户目录**：
  - 数据与日志：`~/Library/Application Support/x1e-airdrop/`
  - LaunchAgent：`~/Library/LaunchAgents/org.x1e.sharingd-wrapper.plist` 与 `org.x1e.airdrop-everyone.plist`
- **内置防崩溃熔断器**：若 20 秒内 `sharingd` 异常重启 ≥ 4 次，Hook 自动进入只读安全模式不生效；随时可用一条命令还原为原版 `sharingd`。
- **自动升级适配**：wrapper LaunchAgent 在每次 `hook-on` 时动态读取当前系统的 `/System/Library/LaunchAgents/com.apple.sharingd.plist` 生成，macOS 升级后重新执行一次 `hook-on` 即可同步新版本配置。

## 文件清单

- `x1e-airdrop-fix.sh`：主控脚本（状态检查、日志诊断、「所有人」模式保活、Hook 编译注入与一键还原）
- `x1e-airdrop-hook.m`：轻量 Objective-C 运行时探测/Hook 动态库源码（在 macOS 本地按 `sharingd` 架构编译并 ad-hoc 签名）

## 推荐实机测试顺序（在 macOS 终端中执行）

先进入脚本所在目录：

```bash
cd "$HOME/Documents/yoga on mac/Snapdragon-Hackintosh/tools/macos"
chmod +x ./x1e-airdrop-fix.sh
```

### 第 1 步：检查基线状态并开启「所有人」保活（零代码注入）

```bash
./x1e-airdrop-fix.sh status
./x1e-airdrop-fix.sh keepalive-on
```

- `keepalive-on` 会安装用户级 LaunchAgent，每 7 分钟检测一次：当 macOS 超过 10 分钟自动把「所有人」退回「仅限联系人」时自动切回「所有人」；如果你手动把隔空投送设为「接收关闭（Off）」，脚本会尊重关闭状态不会强开。

### 第 2 步：以只读观察模式（`observe`）挂载 Hook，抓取真实 `SameAccount` 调用栈

> 需要已安装 Xcode Command Line Tools（`clang`）。若提示缺少 `clang`，先运行 `xcode-select --install`。

```bash
./x1e-airdrop-fix.sh hook-on observe
```

随后在另一个终端实时观察日志，并尝试用 AirDrop 互发一次文件：

```bash
./x1e-airdrop-fix.sh watch
```

或测试后一键导出完整诊断报告：

```bash
./x1e-airdrop-fix.sh diagnose --minutes 10
```

重点查看两个文件：
- `~/Library/Application Support/x1e-airdrop/discovered-selectors.txt`：自动扫描出的本机 macOS 27 `sharingd` 内部所有 `SameAccount` / `isMe` / `ValidationRecord` 相关类与 selector。
- `~/Library/Application Support/x1e-airdrop/hook.log`：实际触发了哪些 `BOOL` getter 以及原始返回值。

### 第 3 步：切换主动绕过模式（`bypass`）实测

```bash
./x1e-airdrop-fix.sh hook-on bypass
```

- `bypass` 会将 AirDrop/Sharing 相关类上经过严格签名校验（`args=2`，返回 `BOOL`）的 `isSameAccount` / `sameAccount` / `isMe` / `me` / `isSameAccountDevice` 等 getter 强制返回 `NO`，让本机 `sharingd` 跳过残缺的 IDS/SEP `SameAccount` 快速路径，改按常规可见节点完成发现与传输。
- 若发现只需针对某几个特定 selector（或某个方法反而需要返回 `YES`），无需改代码或重编，直接编辑：
  ```bash
  open -e "$HOME/Library/Application Support/x1e-airdrop/hook.conf"
  ```
  按 `ClassName:selector` 填写 `X1E_AIRDROP_FORCE_NO` / `X1E_AIRDROP_FORCE_YES`，然后执行：
  ```bash
  ./x1e-airdrop-fix.sh hook-on custom
  ```

### 第 4 步：升级 macOS 前 / 随时一键还原

仅关闭 Hook、立刻切回苹果原版 `com.apple.sharingd`：

```bash
./x1e-airdrop-fix.sh hook-off
```

彻底卸载全部 LaunchAgent 与用户目录文件（可加 `--keep-logs` 保留日志）：

```bash
./x1e-airdrop-fix.sh uninstall
```

## 已知边界说明

- 本脚本解决的是 **Yoga 本机端 `sharingd` 卡在 `SameAccount` 的问题**；
- 未越狱的 iPhone / 真 Mac 端在「仅限联系人」下仍会用苹果 CA 公钥验签对端 `ValidationRecord`，因此从真机端发现或接收本机文件时，真机侧仍需开启「所有人（10 分钟）」；
- **macOS 27.3（26C60）实测说明**：
  - 苹果在 macOS 27.3 中已将 AirDrop 核心发现与发送链路迁移至 Swift `AirDropNW` 框架，ObjC 运行时 `isSameAccount` / `isMe` swizzle 对 `AirDropNW` 路径不会触发；
  - shadow copy 以非 `com.apple.sharingd` 进程身份运行时会被 `contactsd` 沙盒拒绝（error 159）；
  - 因此在 macOS 27.3 上推荐使用本脚本的 `keepalive-on`（配合内核侧修复的 WCN7850 BLE 广播与 5 GHz AWDL）保持「所有人」稳定互传，`hook-on` 仅用于只读观测/研究。
