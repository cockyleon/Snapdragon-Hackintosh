#!/usr/bin/env python3
# Stage 5 W4: compile UniXNU Ath12kWifi (Linux ath12k + mac80211 + cfg80211 + MHI + QRTR; GPL-2.0, used as an
# independent component under its own license) into XNU arm64e kernel objects on the Linux host.
#
# Input : build/ath12k/src = copy of refs/UniXNU_Ath12kWifi after tools/fetch-sources.py + tools/prepare.sh
#         (kernel.org timed out here: the copy's source-lock.json points Linux at the GitHub stable mirror;
#          the locked commit is still verified).
# Output: build/ath12k/obj/*.o, objects.json, undefined.txt (symbols the board / XNU must still provide).
#
# Source prefixes follow upstream tools/test-mainline-runtime.py: mac80211/cfg80211/crypto -> out/<tree>/,
# generated -> out/, ath12k -> out/ath12k-src/, mhi -> out/mhi-src/, qmi -> out/os-src/.
import argparse
import fcntl
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "build/ath12k/src"
OBJ = ROOT / "build/ath12k/obj"
CLANG = os.environ.get("CLANG") or shutil.which("clang-23") or shutil.which("clang") or "clang-23"
AWDL_UNIT = "src/nw_awdl_bridge.c"
AWDL_FIX = ROOT / "patches/drivers/Ath12kWifi-awdl-ba-deadline.patch"
AWDL_SESSION = ROOT / "patches/drivers/Ath12kWifi-awdl-ba-session.patch"
ENTERPRISE_PATCH = ROOT / "patches/drivers/Ath12kWifi-8021x-enterprise.patch"
TOPLEVEL_PATCH = ROOT / "patches/drivers/Ath12kWifi-control-toplevel.patch"
FAST_JOIN_PATCH = ROOT / "patches/drivers/Ath12kWifi-fast-join-scan.patch"
M3_SLEEP_PATCH = ROOT / "patches/drivers/Ath12kWifi-x1e-m3-sleep.patch"

resource = subprocess.check_output([CLANG, "-print-resource-dir"], text=True).strip()
FLAGS = [
    "--target=arm64e-apple-ios26.0", "-mkernel", "-march=armv8.5a+crypto", "-O2",
    "-fno-builtin", "-fno-common", "-fno-strict-aliasing", "-fwrapv", "-ffunction-sections",
    "-fptrauth-function-pointer-type-discrimination",
    "-nostdinc", "-isystem", str(SRC / "shim/libc"), "-isystem", f"{resource}/include",
    "-std=gnu11", "-w", "-g0", "-Wno-incompatible-pointer-types", "-Wno-pointer-sign", "-Wno-macro-redefined",
    "-DCONFIG_CFG80211=1", "-DCONFIG_MAC80211=1", "-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0",
    '-DCONFIG_MAC80211_RC_DEFAULT=""', "-DCONFIG_ATH12K_DEBUG",
    "-include", "lx_pci.h",
]
for d in ("shim/include", "include", "src", "out/pinned", "out"):
    FLAGS += ["-I", str(SRC / d)]


def job(line):
    tree, _, name = line.partition(":") if ":" in line else ("", "", line)
    extra = []
    if tree in ("mac80211", "cfg80211", "crypto"):
        source = SRC / "out" / tree / name
    elif tree == "generated":
        source = SRC / "out" / name
    elif tree == "ath12k":
        source = SRC / "out/ath12k-src" / name
        extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    elif tree == "mhi":
        source = SRC / "out/mhi-src" / name
        extra += ["-I", str(SRC / "out/mhi-src")]
    elif tree == "qmi":
        source = SRC / "out/os-src" / name
    else:
        source = SRC / name
    if tree in ("mac80211", "cfg80211"):
        extra += ["-I", str(SRC / "out" / tree)]
    if tree == "crypto" or name == "src/nw_crypto_mac80211.c":
        extra += ["-I", str(SRC / "shim/crypto"), "-I", str(SRC / "out/crypto")]
    if name in ("src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        extra += ["-I", str(SRC / "out/mac80211")]
    if name.startswith("src/nw_cfg80211_") or name == "src/nw_awdl_bridge.c":
        extra += ["-I", str(SRC / "out/cfg80211")]
    if name.startswith("src/nw_mhi") or name == "shim/src/mhi_hook.c" or name.startswith("src/nw_qrtr"):
        extra += ["-I", str(SRC / "out/mhi-src")]
    if name == "src/nw_wifi.c":
        # nw_wifi_start() zeroes ath12k_debug_mask; send that store to a board-owned sink so X1EWifi can
        # enable BOOT/QMI/PCI/HTC/MAC debug lines during bring-up (x1e-wifi-debug).
        extra += ["-Dath12k_debug_mask=nw_board_debug_mask_sink"]
    if name.startswith("src/") and not name.startswith("src/nw_cfg80211_") and name not in ("src/nw_awdl_bridge.c", "src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    if tree == "crypto" and name == "aes-siv.c":
        extra += ["-Daes_siv_encrypt=nw_aes_siv_encrypt", "-Daes_siv_decrypt=nw_aes_siv_decrypt"]
    stem = name.replace("/", "_").removesuffix(".c")
    dest = OBJ / ((tree + "_" if tree else "") + stem + ".o")
    return source, dest, extra


def patched_bridge(source):
    text = source.read_text()
    # Fix 2.4 GHz STA + dp_mode=4 coexistence: WCN7850 cannot run concurrent 2.4 GHz STA +
    # 5 GHz VHT80 HWDP vdev; previously hwdp_want stayed true for 8 s and cancelled ROC every
    # 16 ms before sync_vdev failed, dropping all unicast AirDrop TCP 8770 SYNs (ud_ok=0).
    old_coex = (
        "  bool hwdp_coex_active = false;\n"
        "  if (dp_mode == 4u && coex.connected) {\n"
        "    lx_shared_spin_lock(&g_awdl_lock);\n"
        "    if (rt->proto.xfer_lock_until_ms > now_ms) {\n"
        "      rt->hwdp_coex_hold_until_ms = now_ms + 8000ULL;\n"
        "    }\n"
        "    hwdp_coex_active = (now_ms < rt->hwdp_coex_hold_until_ms);\n"
        "    lx_shared_spin_unlock(&g_awdl_lock);\n"
        "  }\n"
        "  /* STA+AWDL 共存模式（dp_mode=4）：仅在真实单播会话期间按需拉起硬件数据面，静默 8 秒后自动释放 vdev，\n"
        "   * 既保证 AirDrop 发现/传输瞬时满血，又避免空闲或后台控制包触发异频 MCC 拖垮 en0。 */\n"
        "  bool hwdp_coex_ok = (dp_mode == 4u) && proto_enabled &&\n"
        "                      coex.radio_enabled && !coex.sleeping && coex.connected &&\n"
        "                      !sta_busy_any && hwdp_coex_active;"
    )
    new_coex = (
        "  bool sta_5g = coex.connected && coex.home_freq_mhz >= 5180u;\n"
        "  bool hwdp_coex_active = false;\n"
        "  if (dp_mode == 4u && sta_5g) {\n"
        "    lx_shared_spin_lock(&g_awdl_lock);\n"
        "    if (rt->proto.xfer_lock_until_ms > now_ms) {\n"
        "      rt->hwdp_coex_hold_until_ms = now_ms + 8000ULL;\n"
        "    }\n"
        "    hwdp_coex_active = (now_ms < rt->hwdp_coex_hold_until_ms);\n"
        "    lx_shared_spin_unlock(&g_awdl_lock);\n"
        "  }\n"
        "  /* STA+AWDL 共存模式（dp_mode=4）：仅在 5 GHz STA 且真实单播会话期间按需拉起硬件数据面，\n"
        "   * 2.4 GHz STA 自动回退 offchan ROC，避免跨频 sync_vdev 失败反复取消 ROC 导致 AirDrop 失联。 */\n"
        "  bool hwdp_coex_ok = (dp_mode == 4u) && proto_enabled &&\n"
        "                      coex.radio_enabled && !coex.sleeping && sta_5g &&\n"
        "                      !sta_busy_any && hwdp_coex_active;"
    )
    if old_coex not in text:
        raise ValueError("nw_awdl_bridge.c: expected dp_mode=4 coex block not found")
    text = text.replace(old_coex, new_coex, 1)

    old_fail = (
        '    } else {\n'
        '      lx_log(4, "awdl: hwdp sync_vdev freq=%u failed rc=%d, fallback roc", dp_freq, dp_rc);\n'
        '    }'
    )
    new_fail = (
        '    } else {\n'
        '      lx_log(4, "awdl: hwdp sync_vdev freq=%u failed rc=%d, fallback roc", dp_freq, dp_rc);\n'
        '      if (dp_mode == 4u && coex.connected) {\n'
        '        lx_shared_spin_lock(&g_awdl_lock);\n'
        '        rt->hwdp_coex_hold_until_ms = 0u;\n'
        '        lx_shared_spin_unlock(&g_awdl_lock);\n'
        '      }\n'
        '    }'
    )
    if old_fail not in text:
        raise ValueError("nw_awdl_bridge.c: expected hwdp sync_vdev fail block not found")
    text = text.replace(old_fail, new_fail, 1)

    # Fix 5 GHz false-positive coex2g=1 under dp_mode=0 (and any other dp_mode):
    # When en0 is associated on 5 GHz (>= 5180 MHz), only assert 2.4 GHz BT coex while
    # the hardware ROC is actively dwelling on a 2.4 GHz channel (< 4000 MHz), never just
    # because the AWDL idle channel sequence mentions ch 6.
    old_bt_coex = (
        "  int bt_coex_flag = ch6_active;\n"
        "  if (dp_mode == 4u && coex.connected && coex.home_freq_mhz >= 5180u) {\n"
        "    bt_coex_flag = (rt->hw_roc_active && rt->hw_roc_freq_mhz > 0u && rt->hw_roc_freq_mhz < 4000u) ? 1 : 0;\n"
        "  }"
    )
    new_bt_coex = (
        "  int bt_coex_flag = ch6_active;\n"
        "  if (coex.connected && coex.home_freq_mhz >= 5180u) {\n"
        "    bt_coex_flag = (rt->hw_roc_active && rt->hw_roc_freq_mhz > 0u && rt->hw_roc_freq_mhz < 4000u) ? 1 : 0;\n"
        "  }"
    )
    if old_bt_coex not in text:
        raise ValueError("nw_awdl_bridge.c: expected bt_coex_flag block not found")
    text = text.replace(old_bt_coex, new_bt_coex, 1)
    return text


def compile_one(j):
    source, dest, extra = j
    unit = [str(source)]
    contents = None
    if source == SRC / AWDL_UNIT:
        try:
            contents = patched_bridge(source)
        except ValueError as error:
            return str(error)
        unit = ["-x", "c", "-"]
    cmd = [CLANG, "-c", *extra, *FLAGS, *unit, "-o", str(dest)]
    r = subprocess.run(cmd, input=contents, capture_output=True, text=True, cwd=SRC)
    if r.returncode:
        return f"{source.relative_to(SRC)}:\n" + "\n".join(l for l in r.stderr.splitlines() if "error" in l)[:1500]
    return None


def patch_bhie_hooks():
    # W4e: board hooks around the BHIe doorbell in the generated copy of MHI boot.c (GPL component copy under
    # build/, regenerated by prepare.sh): log the vector table, then let the board hold off all BAR access.
    p = SRC / "out/mhi-src/boot.c"
    s = p.read_text()
    if "nw_board_bhie" in s:
        return
    old = "\tret = mhi_write_reg_field(mhi_cntrl, base, BHIE_TXVECDB_OFFS,"
    assert s.count(old) == 1, "bhie doorbell mark"
    s = s.replace(old, "\t{ extern void nw_board_bhie(const void *, unsigned long long, unsigned long); "
                       "nw_board_bhie(mhi_buf->buf, mhi_buf->dma_addr, mhi_buf->len); }\n" + old, 1)
    old = "\tread_unlock_bh(pm_lock);\n\n\tif (ret)\n\t\treturn ret;\n\n\t/* Wait for the image download to complete */"
    assert s.count(old) == 1, "bhie quiet mark"
    s = s.replace(old, old.replace("/* Wait for", "{ extern void nw_board_bhie_quiet(void); nw_board_bhie_quiet(); }\n\t/* Wait for"), 1)
    p.write_text(s)


def patch_reg_freq_range():
    # W4m: after a regulatory update ath12k recomputes ar->freq_range and filters the WMI scan channel list with it
    # (ath12k_reg_update_chan_list). A pdev with supports_6ghz skips the 5 GHz branch and takes 5 GHz from the
    # 6 GHz rules only; for a country without 6 GHz rules (11d -> CN, 4.31l) the range shrinks to 2402-2482 MHz and
    # the firmware never scans 5 GHz again. WCN7850 is single_pdev_only (2/5/6 GHz on one pdev): add the 5 GHz range
    # for it too (update_freq_range takes the union). Edits only the generated copy under build/ (the out/ symlink is
    # replaced by a patched file; prepare.sh recreates the link).
    p = SRC / "out/ath12k-src/reg.c"
    s = p.read_text()
    if "W4m" in s:
        return
    old = "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP && !ar->supports_6ghz) {"
    assert s.count(old) == 1, "reg 5 GHz branch mark"
    s = s.replace(old, "\t/* W4m (X1E board build): single-pdev chips also need the 5 GHz range */\n"
                       "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP &&\n"
                       "\t    (!ar->supports_6ghz || ab->hw_params->single_pdev_only)) {", 1)
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def patch_reg_nonblocking_chan_list():
    # W16 (X1E board build): on single-executor lx_rt, ath12k_regd_update_chan_list_work() runs inside
    # lx_pump() on the sole wireless worker thread. Blocking inside wait_for_completion_timeout(..., 20 * HZ)
    # starves nw_wifi_control_poll() (8 s x1e-wpa_supplicant RPC timeout) and deadlocks for the full 20 s
    # whenever STA disconnect leaves ar->state_11d == ATH12K_11D_PREPARING (waiting for a future hw_scan
    # that cannot be dispatched while lx_pump() is blocked). Defer non-blockingly via a 100 ms delayed
    # requeue only while a 11d scan or hw scan is genuinely running in firmware, preserving the 20 s cap.
    p = SRC / "out/ath12k-src/reg.c"
    s = p.read_text()
    if "W16 (X1E board build)" in s:
        return
    old_work = (
        "void ath12k_regd_update_chan_list_work(struct work_struct *work)\n"
        "{\n"
        "\tstruct ath12k *ar = container_of(work, struct ath12k,\n"
        "\t\t\t\t\t regd_channel_update_work);\n"
        "\tstruct ath12k_wmi_scan_chan_list_arg *arg;\n"
        "\tstruct list_head local_update_list;\n"
        "\tint left;\n"
        "\n"
        "\tINIT_LIST_HEAD(&local_update_list);\n"
        "\n"
        "\tspin_lock_bh(&ar->data_lock);\n"
        "\tlist_splice_tail_init(&ar->regd_channel_update_queue, &local_update_list);\n"
        "\tspin_unlock_bh(&ar->data_lock);\n"
        "\n"
        "\twhile ((arg = list_first_entry_or_null(&local_update_list,\n"
        "\t\t\t\t\t       struct ath12k_wmi_scan_chan_list_arg,\n"
        "\t\t\t\t\t       list))) {\n"
        "\t\tif (ar->state_11d != ATH12K_11D_IDLE) {\n"
        "\t\t\tleft = wait_for_completion_timeout(&ar->completed_11d_scan,\n"
        "\t\t\t\t\t\t\t   ATH12K_SCAN_TIMEOUT_HZ);\n"
        "\t\t\tif (!left) {\n"
        "\t\t\t\tath12k_dbg(ar->ab, ATH12K_DBG_REG,\n"
        "\t\t\t\t\t   \"failed to receive 11d scan complete: timed out\\n\");\n"
        "\t\t\t\tar->state_11d = ATH12K_11D_IDLE;\n"
        "\t\t\t}\n"
        "\n"
        "\t\t\tath12k_dbg(ar->ab, ATH12K_DBG_REG,\n"
        "\t\t\t\t   \"reg 11d scan wait left time %d\\n\", left);\n"
        "\t\t}\n"
        "\n"
        "\t\tif ((ar->scan.state == ATH12K_SCAN_STARTING ||\n"
        "\t\t     ar->scan.state == ATH12K_SCAN_RUNNING)) {\n"
        "\t\t\tleft = wait_for_completion_timeout(&ar->scan.completed,\n"
        "\t\t\t\t\t\t\t   ATH12K_SCAN_TIMEOUT_HZ);\n"
        "\t\t\tif (!left)\n"
        "\t\t\t\tath12k_dbg(ar->ab, ATH12K_DBG_REG,\n"
        "\t\t\t\t\t   \"failed to receive hw scan complete: timed out\\n\");\n"
        "\n"
        "\t\t\tath12k_dbg(ar->ab, ATH12K_DBG_REG,\n"
        "\t\t\t\t   \"reg hw scan wait left time %d\\n\", left);\n"
        "\t\t}\n"
        "\n"
        "\t\tath12k_wmi_send_scan_chan_list_cmd(ar, arg);\n"
        "\t\tlist_del(&arg->list);\n"
        "\t\tkfree(arg);\n"
        "\t}\n"
        "}"
    )
    new_work = (
        "/* W16 (X1E board build): non-blocking channel-list update for single-executor lx_rt */\n"
        "static struct {\n"
        "\tstruct delayed_work dwork;\n"
        "\tstruct ath12k *ar;\n"
        "\tu64 deadline_ms;\n"
        "\tbool initialized;\n"
        "} x1e_reg_chan_defer;\n"
        "\n"
        "static void x1e_reg_chan_defer_cb(struct work_struct *work)\n"
        "{\n"
        "\tstruct ath12k *ar = x1e_reg_chan_defer.ar;\n"
        "\tbool pending;\n"
        "\n"
        "\t(void)work;\n"
        "\tif (!ar || !ar->ab)\n"
        "\t\treturn;\n"
        "\tspin_lock_bh(&ar->data_lock);\n"
        "\tpending = !list_empty(&ar->regd_channel_update_queue);\n"
        "\tspin_unlock_bh(&ar->data_lock);\n"
        "\tif (pending)\n"
        "\t\tqueue_work(ar->ab->workqueue, &ar->regd_channel_update_work);\n"
        "\telse\n"
        "\t\tx1e_reg_chan_defer.deadline_ms = 0;\n"
        "}\n"
        "\n"
        "void ath12k_regd_update_chan_list_work(struct work_struct *work)\n"
        "{\n"
        "\tstruct ath12k *ar = container_of(work, struct ath12k,\n"
        "\t\t\t\t\t regd_channel_update_work);\n"
        "\tstruct ath12k_wmi_scan_chan_list_arg *arg;\n"
        "\tstruct list_head local_update_list;\n"
        "\tbool busy_11d, busy_scan;\n"
        "\tu64 now_ms;\n"
        "\n"
        "\tINIT_LIST_HEAD(&local_update_list);\n"
        "\n"
        "\tspin_lock_bh(&ar->data_lock);\n"
        "\tlist_splice_tail_init(&ar->regd_channel_update_queue, &local_update_list);\n"
        "\tbusy_scan = (ar->scan.state == ATH12K_SCAN_STARTING ||\n"
        "\t\t     ar->scan.state == ATH12K_SCAN_RUNNING);\n"
        "\tspin_unlock_bh(&ar->data_lock);\n"
        "\n"
        "\tif (list_empty(&local_update_list)) {\n"
        "\t\tif (x1e_reg_chan_defer.ar == ar)\n"
        "\t\t\tx1e_reg_chan_defer.deadline_ms = 0;\n"
        "\t\treturn;\n"
        "\t}\n"
        "\n"
        "\t/* ATH12K_11D_PREPARING has no firmware scan in flight; only defer for RUNNING. */\n"
        "\tbusy_11d = (ar->state_11d == ATH12K_11D_RUNNING);\n"
        "\tif (busy_11d || busy_scan) {\n"
        "\t\tnow_ms = lx_now_ms();\n"
        "\t\tif (!x1e_reg_chan_defer.initialized) {\n"
        "\t\t\tINIT_DELAYED_WORK(&x1e_reg_chan_defer.dwork,\n"
        "\t\t\t\t\t  x1e_reg_chan_defer_cb);\n"
        "\t\t\tx1e_reg_chan_defer.initialized = true;\n"
        "\t\t}\n"
        "\t\tif (x1e_reg_chan_defer.ar != ar || !x1e_reg_chan_defer.deadline_ms) {\n"
        "\t\t\tx1e_reg_chan_defer.ar = ar;\n"
        "\t\t\tx1e_reg_chan_defer.deadline_ms = now_ms + 20000ULL;\n"
        "\t\t}\n"
        "\t\tif (now_ms < x1e_reg_chan_defer.deadline_ms) {\n"
        "\t\t\tspin_lock_bh(&ar->data_lock);\n"
        "\t\t\tlist_splice_init(&local_update_list,\n"
        "\t\t\t\t\t &ar->regd_channel_update_queue);\n"
        "\t\t\tspin_unlock_bh(&ar->data_lock);\n"
        "\t\t\tmod_delayed_work(ar->ab->workqueue,\n"
        "\t\t\t\t\t &x1e_reg_chan_defer.dwork,\n"
        "\t\t\t\t\t msecs_to_jiffies(100));\n"
        "\t\t\treturn;\n"
        "\t\t}\n"
        "\t\tif (busy_11d)\n"
        "\t\t\tar->state_11d = ATH12K_11D_IDLE;\n"
        "\t\tath12k_dbg(ar->ab, ATH12K_DBG_REG,\n"
        "\t\t\t   \"reg chan list defer timed out (11d=%d scan=%d)\\n\",\n"
        "\t\t\t   busy_11d, busy_scan);\n"
        "\t}\n"
        "\tif (x1e_reg_chan_defer.ar == ar)\n"
        "\t\tx1e_reg_chan_defer.deadline_ms = 0;\n"
        "\n"
        "\twhile ((arg = list_first_entry_or_null(&local_update_list,\n"
        "\t\t\t\t\t       struct ath12k_wmi_scan_chan_list_arg,\n"
        "\t\t\t\t\t       list))) {\n"
        "\t\tath12k_wmi_send_scan_chan_list_cmd(ar, arg);\n"
        "\t\tlist_del(&arg->list);\n"
        "\t\tkfree(arg);\n"
        "\t}\n"
        "}"
    )
    assert s.count(old_work) == 1, "regd_update_chan_list_work mark"
    s = s.replace(old_work, new_work, 1)

    old_free = "void ath12k_reg_free(struct ath12k_base *ab)\n{\n\tint i;\n\n\tmutex_lock(&ab->core_lock);"
    new_free = (
        "void ath12k_reg_free(struct ath12k_base *ab)\n"
        "{\n"
        "\tint i;\n"
        "\n"
        "\tif (x1e_reg_chan_defer.initialized &&\n"
        "\t    (!x1e_reg_chan_defer.ar || x1e_reg_chan_defer.ar->ab == ab)) {\n"
        "\t\tcancel_delayed_work_sync(&x1e_reg_chan_defer.dwork);\n"
        "\t\tx1e_reg_chan_defer.ar = NULL;\n"
        "\t\tx1e_reg_chan_defer.deadline_ms = 0;\n"
        "\t}\n"
        "\n"
        "\tmutex_lock(&ab->core_lock);"
    )
    assert s.count(old_free) == 1, "ath12k_reg_free mark"
    s = s.replace(old_free, new_free, 1)

    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def patch_dp_peer_id_zero():
    # W11: WCN7850 firmware validly assigns peer_id 0 on radio power/reconnect rotation;
    # ath12k_dp_peer_find_by_peerid() mistakenly rejected !peer_id as invalid, dropping all RX/TX data-plane frames.
    p = SRC / "out/ath12k-src/dp_peer.c"
    s = p.read_text()
    if "W11 (X1E board build)" in s:
        return
    old = "\tif (!peer_id || peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;"
    if old not in s and "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;" in s:
        return
    assert s.count(old) == 1, "dp_peer_find_by_peerid !peer_id mark"
    s = s.replace(
        old,
        "\t/* W11 (X1E board build): peer_id 0 is valid on WCN7850 firmware */\n"
        "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n"
        "\t\treturn NULL;",
        1,
    )
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def apply_src_patch(patch_path):
    if not patch_path.is_file():
        return ""
    patch_bytes = patch_path.read_bytes()
    digest = hashlib.sha256(patch_bytes).hexdigest()
    forward = subprocess.run(
        ["patch", "-p1", "--forward", "--batch", "--dry-run", "-i", str(patch_path)],
        cwd=SRC, capture_output=True, text=True,
    )
    if forward.returncode == 0:
        apply_res = subprocess.run(
            ["patch", "-p1", "--forward", "--batch", "-i", str(patch_path)],
            cwd=SRC, capture_output=True, text=True,
        )
        if apply_res.returncode != 0:
            raise RuntimeError(f"failed to apply {patch_path.name}:\n{apply_res.stdout}\n{apply_res.stderr}")
        print(f"applied {patch_path.name} to {SRC}")
        return digest
    reverse = subprocess.run(
        ["patch", "-p1", "--reverse", "--batch", "--dry-run", "-i", str(patch_path)],
        cwd=SRC, capture_output=True, text=True,
    )
    if reverse.returncode == 0:
        return digest
    raise RuntimeError(
        f"{patch_path.name} neither applies cleanly nor appears already applied to {SRC}:\n"
        f"{forward.stdout}\n{forward.stderr}"
    )


def apply_src_patch_stack(patch_paths):
    """Apply an ordered stack of potentially dependent patches idempotently."""
    existing = [p for p in patch_paths if p.is_file()]
    if not existing:
        return ""
    # Find the highest patch already applied (top-down reverse dry-run) so stacked
    # hunks modifying the same lines as an earlier patch are recognized cleanly.
    applied_idx = -1
    for idx in range(len(existing) - 1, -1, -1):
        rev = subprocess.run(
            ["patch", "-p1", "--reverse", "--batch", "--dry-run", "-i", str(existing[idx])],
            cwd=SRC, capture_output=True, text=True,
        )
        if rev.returncode == 0:
            applied_idx = idx
            break
    for patch_path in existing[applied_idx + 1:]:
        apply_src_patch(patch_path)
    digests = [hashlib.sha256(p.read_bytes()).hexdigest() for p in existing]
    return hashlib.sha256(":".join(digests).encode()).hexdigest()


def patch_8021x_enterprise():
    # W12: enable 802.1X Enterprise (WPA/WPA2/WPA3-Enterprise) AKMs, split EAPOL 0x888e RX/TX,
    # external PMK handoff (nw_wifi_set_pmk / NW_CONTROL_PMK_UPDATE), and M1 buffering.
    # W13: keep control_work (disconnect -> dev_close) top-level only so cancel_work_sync never nests.
    # W15: persistent SSID->freq cache, multi-channel join hints, non-6GHz fast fallback, and 8 s RPC timeout.
    d_stack = apply_src_patch_stack([ENTERPRISE_PATCH, FAST_JOIN_PATCH])
    d_top = apply_src_patch(TOPLEVEL_PATCH)
    d_m3 = apply_src_patch(M3_SLEEP_PATCH)
    return hashlib.sha256(f"{d_stack}:{d_top}:{d_m3}".encode()).hexdigest() if (d_stack or d_top or d_m3) else ""


def bridge_signature(source, extra):
    digest = hashlib.sha256()
    digest.update(json.dumps([CLANG, *extra, *FLAGS]).encode())
    digest.update(subprocess.check_output([CLANG, "--version"]))
    for path in (source, AWDL_FIX, AWDL_SESSION, Path(__file__)):
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def refresh_bridge():
    source, dest, extra = job(AWDL_UNIT)
    signature = bridge_signature(source, extra)
    stamp = dest.with_suffix(".sha256")
    if dest.is_file() and stamp.is_file():
        if stamp.read_text().split() == [signature, hashlib.sha256(dest.read_bytes()).hexdigest()]:
            return 0
    with tempfile.TemporaryDirectory(dir=OBJ) as directory:
        candidate = Path(directory) / dest.name
        error = compile_one((source, candidate, extra))
        if error:
            print(error, file=sys.stderr)
            return 1
        if signature != bridge_signature(source, extra):
            raise RuntimeError("编译期间 AWDL 输入改变，保留旧对象")
        updated = Path(directory) / stamp.name
        updated.write_text(f"{signature} {hashlib.sha256(candidate.read_bytes()).hexdigest()}\n")
        candidate.replace(dest)
        updated.replace(stamp)
    print(f"AWDL rebuilt {dest.name}")
    return 0


def build(incremental):
    enterprise_digest = patch_8021x_enterprise()
    board_patch_digest = hashlib.sha256(
        f"{enterprise_digest}:{Path(__file__).read_bytes().hex()}".encode()
    ).hexdigest()
    enterprise_stamp = OBJ / "8021x-enterprise.sha256"
    enterprise_current = (
        enterprise_stamp.is_file() and enterprise_stamp.read_text().strip() == board_patch_digest
    )
    lines = [line.strip() for line in (SRC / "tools/sources.txt").read_text().splitlines()]
    jobs = [job(line) for line in lines if line and not line.startswith("#")]
    manifest = OBJ / "objects.json"
    objects = [str(dest) for _, dest, _ in jobs]
    if incremental and enterprise_current and manifest.is_file() and json.loads(manifest.read_text()) == objects:
        if all(dest.is_file() or source == SRC / AWDL_UNIT for source, dest, _ in jobs):
            return refresh_bridge()
    patch_bhie_hooks()
    patch_reg_freq_range()
    patch_reg_nonblocking_chan_list()
    patch_dp_peer_id_zero()
    with tempfile.TemporaryDirectory(dir=OBJ) as directory:
        staging = Path(directory)
        staged = [(source, staging / dest.name, extra) for source, dest, extra in jobs]
        with ThreadPoolExecutor(os.cpu_count() or 8) as pool:
            errors = [error for error in pool.map(compile_one, staged) if error]
        for error in errors:
            print(error, file=sys.stderr)
        print(f"compiled {len(jobs) - len(errors)}/{len(jobs)} units, {len(errors)} failed")
        if errors:
            return 1
        missing = missing_symbols([dest for _, dest, _ in staged])
        (staging / "undefined.txt").write_text("\n".join(missing) + "\n")
        (staging / "objects.json").write_text(json.dumps(objects, indent=2) + "\n")
        for _, dest, _ in jobs:
            (staging / dest.name).replace(dest)
        (staging / "undefined.txt").replace(OBJ / "undefined.txt")
        (staging / "objects.json").replace(manifest)
        enterprise_stamp.write_text(board_patch_digest + "\n")
    print(f"{len(missing)} symbols left for board / XNU -> {OBJ / 'undefined.txt'}")
    return 0


def missing_symbols(objs):
    nm = os.environ.get("NM", "llvm-nm")
    defined, undefined = set(), set()
    for o in objs:
        for l in subprocess.check_output([nm, "-g", o], text=True).splitlines():
            p = l.split()
            if len(p) >= 2 and p[-2] == "U":
                undefined.add(p[-1])
            elif len(p) >= 3:
                defined.add(p[-1])
    return sorted(undefined - defined)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--incremental-awdl", action="store_true")
    args = parser.parse_args()
    OBJ.mkdir(parents=True, exist_ok=True)
    with (OBJ / ".build.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return build(args.incremental_awdl)


if __name__ == "__main__":
    sys.exit(main())
