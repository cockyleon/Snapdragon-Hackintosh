#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
# x1e-airdrop-fix.sh: Upgrade-safe AirDrop `SameAccount` diagnostic, Everyone-mode
# keepalive, and non-destructive userspace `sharingd` runtime hook manager for
# Snapdragon-Hackintosh (macOS on Lenovo Yoga Slim 7x / X1E80100).
#
# Key guarantees:
#   - NEVER touches /System (SSV stays 100% sealed and OTA upgrade safe).
#   - NEVER modifies config/machine.env, SMBIOS, or Keychain.
#   - All state lives in ~/Library/Application Support/x1e-airdrop/ and
#     ~/Library/LaunchAgents/org.x1e.*.plist.
#   - One-command full rollback (`restore` / `uninstall`).
#
# Usage:
#   ./x1e-airdrop-fix.sh status
#   ./x1e-airdrop-fix.sh diagnose [--minutes 10]
#   ./x1e-airdrop-fix.sh everyone [--restart]
#   ./x1e-airdrop-fix.sh keepalive-on
#   ./x1e-airdrop-fix.sh keepalive-off
#   ./x1e-airdrop-fix.sh reset
#   ./x1e-airdrop-fix.sh hook-on [observe|bypass|custom]
#   ./x1e-airdrop-fix.sh hook-off
#   ./x1e-airdrop-fix.sh watch
#   ./x1e-airdrop-fix.sh restore
#   ./x1e-airdrop-fix.sh uninstall

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
HOOK_SRC="$SCRIPT_DIR/x1e-airdrop-hook.m"

APP_DIR="$HOME/Library/Application Support/x1e-airdrop"
LAUNCH_DIR="$HOME/Library/LaunchAgents"
CONF_FILE="$APP_DIR/hook.conf"
DYLIB_PATH="$APP_DIR/libx1e_airdrop_hook.dylib"
SHADOW_BIN="$APP_DIR/sharingd-shadow"
SHADOW_ENT="$APP_DIR/sharingd.entitlements"
HOOK_LOG="$APP_DIR/hook.log"
DUMP_FILE="$APP_DIR/discovered-selectors.txt"
DIAG_FILE="$APP_DIR/diagnose.txt"

STOCK_PLIST="/System/Library/LaunchAgents/com.apple.sharingd.plist"
STOCK_BIN="/usr/libexec/sharingd"
STOCK_LABEL="com.apple.sharingd"

WRAPPER_LABEL="org.x1e.sharingd-wrapper"
WRAPPER_PLIST="$LAUNCH_DIR/$WRAPPER_LABEL.plist"

KEEPALIVE_LABEL="org.x1e.airdrop-everyone"
KEEPALIVE_PLIST="$LAUNCH_DIR/$KEEPALIVE_LABEL.plist"
KEEPALIVE_SCRIPT="$APP_DIR/everyone-keepalive.sh"

UID_NUM="$(id -u)"
DOMAIN="gui/$UID_NUM"

need_macos() {
  if [ "$(uname -s)" != "Darwin" ]; then
    echo "ERROR: this command must be run inside macOS (current OS: $(uname -s))." >&2
    exit 1
  fi
}

ensure_dirs() {
  mkdir -p "$APP_DIR" "$LAUNCH_DIR"
}

load_conf() {
  X1E_AIRDROP_FORCE_NO=""
  X1E_AIRDROP_FORCE_YES=""
  if [ -f "$CONF_FILE" ]; then
    # shellcheck disable=SC1090
    . "$CONF_FILE"
  fi
}

write_default_conf_if_missing() {
  if [ ! -f "$CONF_FILE" ]; then
    cat > "$CONF_FILE" <<'EOF'
# Optional fine-grained ObjC selector overrides (no recompile needed).
# Format: comma-separated "ClassName:selector" or "*:selector" (0-arg BOOL getters only).
# Run `./x1e-airdrop-fix.sh hook-on observe` first and inspect:
#   ~/Library/Application Support/x1e-airdrop/discovered-selectors.txt
#   ~/Library/Application Support/x1e-airdrop/hook.log
X1E_AIRDROP_FORCE_NO=""
X1E_AIRDROP_FORCE_YES=""
EOF
  fi
}

post_discoverable_notification() {
  python3 - <<'PY' 2>/dev/null || true
import ctypes
cf = ctypes.CDLL('/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation')
cf.CFNotificationCenterGetDarwinNotifyCenter.restype = ctypes.c_void_p
cf.CFStringCreateWithCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32]
cf.CFStringCreateWithCString.restype = ctypes.c_void_p
cf.CFNotificationCenterPostNotification.argtypes = [
    ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_bool
]
center = cf.CFNotificationCenterGetDarwinNotifyCenter()
for name in (b'com.apple.sharingd.DiscoverableModeChanged', b'com.apple.sharingd.prefs'):
    s = cf.CFStringCreateWithCString(None, name, 0x08000100)
    cf.CFNotificationCenterPostNotification(center, s, None, None, True)
PY
}

cmd_everyone() {
  need_macos
  local do_restart=0
  while [ $# -gt 0 ]; do
    case "$1" in
      --restart) do_restart=1; shift ;;
      *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
  done

  defaults write com.apple.sharingd DiscoverableMode -string "Everyone"
  defaults write com.apple.sharingd DiscoverableModeBeforeShutdown -string "Everyone"
  post_discoverable_notification
  if [ "$do_restart" = 1 ]; then
    killall sharingd 2>/dev/null || true
    sleep 1
  fi
  echo "DiscoverableMode = $(defaults read com.apple.sharingd DiscoverableMode 2>/dev/null || echo '<unset>')"
}

cmd_keepalive_on() {
  need_macos
  ensure_dirs
  cat > "$KEEPALIVE_SCRIPT" <<'EOS'
#!/usr/bin/env bash
set -euo pipefail
CUR="$(defaults read com.apple.sharingd DiscoverableMode 2>/dev/null || echo "")"
# Respect explicit "Off"; only recover when macOS auto-reverts "Everyone" -> "Contacts Only".
if [ "$CUR" = "Contacts Only" ] || [ -z "$CUR" ]; then
  defaults write com.apple.sharingd DiscoverableMode -string "Everyone"
  defaults write com.apple.sharingd DiscoverableModeBeforeShutdown -string "Everyone"
  python3 - <<'PY' 2>/dev/null || true
import ctypes
cf = ctypes.CDLL('/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation')
cf.CFNotificationCenterGetDarwinNotifyCenter.restype = ctypes.c_void_p
cf.CFStringCreateWithCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32]
cf.CFStringCreateWithCString.restype = ctypes.c_void_p
cf.CFNotificationCenterPostNotification.argtypes = [
    ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_bool
]
center = cf.CFNotificationCenterGetDarwinNotifyCenter()
s = cf.CFStringCreateWithCString(None, b'com.apple.sharingd.DiscoverableModeChanged', 0x08000100)
cf.CFNotificationCenterPostNotification(center, s, None, None, True)
PY
fi
EOS
  chmod 755 "$KEEPALIVE_SCRIPT"

  cat > "$KEEPALIVE_PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key>
  <string>$KEEPALIVE_LABEL</string>
  <key>ProgramArguments</key>
  <array>
    <string>/bin/bash</string>
    <string>$KEEPALIVE_SCRIPT</string>
  </array>
  <key>RunAtLoad</key>
  <true/>
  <key>StartInterval</key>
  <integer>420</integer>
  <key>StandardErrorPath</key>
  <string>$APP_DIR/keepalive.err</string>
</dict>
</plist>
EOF

  launchctl bootout "$DOMAIN/$KEEPALIVE_LABEL" 2>/dev/null || true
  launchctl bootstrap "$DOMAIN" "$KEEPALIVE_PLIST"
  cmd_everyone
  echo "Keepalive installed ($KEEPALIVE_PLIST, interval=420s, respects 'Off')."
}

cmd_keepalive_off() {
  need_macos
  launchctl bootout "$DOMAIN/$KEEPALIVE_LABEL" 2>/dev/null || true
  rm -f "$KEEPALIVE_PLIST" "$KEEPALIVE_SCRIPT"
  echo "Keepalive removed."
}

cmd_reset() {
  need_macos
  ensure_dirs
  local ts bak
  ts="$(date +%Y%m%d-%H%M%S)"
  bak="$APP_DIR/cache-backup-$ts"
  mkdir -p "$bak"
  for p in "$HOME/Library/Sharing" "$HOME/Library/Caches/com.apple.sharingd"; do
    if [ -e "$p" ]; then
      cp -a "$p" "$bak/" 2>/dev/null || true
      rm -rf "$p"
      echo "Cleared (backed up to $bak): $p"
    fi
  done
  killall sharingd rapportd 2>/dev/null || true
  killall Finder 2>/dev/null || true
  sleep 1
  echo "Restarted sharingd, rapportd, Finder (Keychain & Apple ID untouched)."
}

build_hook_dylib() {
  [ -f "$HOOK_SRC" ] || { echo "ERROR: missing $HOOK_SRC" >&2; exit 1; }
  if ! command -v clang >/dev/null 2>&1; then
    echo "ERROR: clang not found. Run 'xcode-select --install' first." >&2
    exit 1
  fi

  local target_arch="arm64e"
  if ! file "$STOCK_BIN" 2>/dev/null | grep -q "arm64e"; then
    target_arch="arm64"
  fi

  echo "Compiling $HOOK_SRC (-arch $target_arch)..."
  if ! clang -arch "$target_arch" -dynamiclib -fobjc-arc -O2 -Wall -Wextra \
      -framework Foundation -framework CoreFoundation \
      -o "$DYLIB_PATH" "$HOOK_SRC" 2>"$APP_DIR/compile.err"; then
    if [ "$target_arch" = "arm64e" ]; then
      echo "arm64e compile failed, retrying with -arch arm64..."
      clang -arch arm64 -dynamiclib -fobjc-arc -O2 -Wall -Wextra \
        -framework Foundation -framework CoreFoundation \
        -o "$DYLIB_PATH" "$HOOK_SRC"
    else
      cat "$APP_DIR/compile.err" >&2
      exit 1
    fi
  fi
  codesign --force --sign - --pagesize 4096 "$DYLIB_PATH" >/dev/null 2>&1
  echo "Built & ad-hoc signed: $DYLIB_PATH"
}

prepare_shadow_binary() {
  echo "Preparing local shadow copy of $STOCK_BIN (outside /System)..."
  cp -f "$STOCK_BIN" "$SHADOW_BIN"
  chmod 755 "$SHADOW_BIN"
  codesign -d --entitlements - --xml "$STOCK_BIN" > "$SHADOW_ENT" 2>/dev/null || true
  if [ -s "$SHADOW_ENT" ] && plutil -lint "$SHADOW_ENT" >/dev/null 2>&1; then
    codesign --force --sign - --pagesize 4096 --entitlements "$SHADOW_ENT" "$SHADOW_BIN" >/dev/null 2>&1
  else
    rm -f "$SHADOW_ENT"
    codesign --force --sign - --pagesize 4096 "$SHADOW_BIN" >/dev/null 2>&1
  fi
  echo "Shadow binary signed: $SHADOW_BIN"
}

write_wrapper_plist() {
  local prog_bin="$1"
  local mode="$2"
  load_conf

  python3 - "$STOCK_PLIST" "$WRAPPER_PLIST" "$WRAPPER_LABEL" "$prog_bin" \
            "$DYLIB_PATH" "$mode" "$APP_DIR" "$X1E_AIRDROP_FORCE_NO" "$X1E_AIRDROP_FORCE_YES" <<'PY'
import plistlib, sys

stock_path, out_path, label, prog_bin, dylib, mode, log_dir, force_no, force_yes = sys.argv[1:]
with open(stock_path, 'rb') as f:
    pl = plistlib.load(f)

pl['Label'] = label
if 'ProgramArguments' in pl and isinstance(pl['ProgramArguments'], list) and pl['ProgramArguments']:
    pl['ProgramArguments'] = [prog_bin] + list(pl['ProgramArguments'][1:])
else:
    pl['ProgramArguments'] = [prog_bin]
pl.pop('Program', None)

env = dict(pl.get('EnvironmentVariables') or {})
env['DYLD_INSERT_LIBRARIES'] = dylib
env['X1E_AIRDROP_HOOK_MODE'] = mode
env['X1E_AIRDROP_LOG_DIR'] = log_dir
if force_no:
    env['X1E_AIRDROP_FORCE_NO'] = force_no
if force_yes:
    env['X1E_AIRDROP_FORCE_YES'] = force_yes
pl['EnvironmentVariables'] = env
pl['StandardErrorPath'] = log_dir + '/sharingd-wrapper.err'

with open(out_path, 'wb') as f:
    plistlib.dump(pl, f, fmt=plistlib.FMT_XML)
PY
}

wait_for_hook_load() {
  local prev_lines="$1"
  local i cur_lines
  for i in 1 2 3 4 5 6; do
    sleep 0.5
    cur_lines="$( [ -f "$HOOK_LOG" ] && wc -l < "$HOOK_LOG" || echo 0 )"
    if [ "$cur_lines" -gt "$prev_lines" ] && tail -n +$((prev_lines + 1)) "$HOOK_LOG" | grep -q "LOADED into"; then
      return 0
    fi
  done
  return 1
}

cmd_hook_on() {
  need_macos
  ensure_dirs
  write_default_conf_if_missing

  local mode="${1:-observe}"
  case "$mode" in
    observe|bypass|custom) ;;
    *) echo "Usage: $0 hook-on [observe|bypass|custom]" >&2; exit 2 ;;
  esac

  [ -f "$STOCK_PLIST" ] || { echo "ERROR: missing $STOCK_PLIST" >&2; exit 1; }

  # Reset circuit breaker stamp on explicit manual enable.
  rm -f "$APP_DIR/hook-restarts.txt"
  build_hook_dylib

  # Disable stock sharingd FIRST in launchd override DB (never touches /System), then bootout.
  launchctl bootout "$DOMAIN/$WRAPPER_LABEL" 2>/dev/null || true
  launchctl disable "$DOMAIN/$STOCK_LABEL" 2>/dev/null || true
  launchctl bootout "$DOMAIN/$STOCK_LABEL" 2>/dev/null || true

  local prev_lines
  prev_lines="$( [ -f "$HOOK_LOG" ] && wc -l < "$HOOK_LOG" || echo 0 )"

  # Tier 1: try direct injection on Apple's untouched /usr/libexec/sharingd.
  write_wrapper_plist "$STOCK_BIN" "$mode"
  launchctl bootstrap "$DOMAIN" "$WRAPPER_PLIST"
  launchctl kickstart -k "$DOMAIN/$WRAPPER_LABEL" 2>/dev/null || true

  if wait_for_hook_load "$prev_lines"; then
    echo "SUCCESS: hook loaded directly into $STOCK_BIN (mode=$mode)."
    echo "Log:       $HOOK_LOG"
    echo "Selectors: $DUMP_FILE"
    return 0
  fi

  # Tier 2: dyld stripped DYLD_INSERT_LIBRARIES from hardened platform binary -> use local shadow copy.
  echo "Direct DYLD_INSERT_LIBRARIES was stripped by dyld on $STOCK_BIN; switching to local shadow copy..."
  launchctl bootout "$DOMAIN/$WRAPPER_LABEL" 2>/dev/null || true
  prepare_shadow_binary
  prev_lines="$( [ -f "$HOOK_LOG" ] && wc -l < "$HOOK_LOG" || echo 0 )"
  write_wrapper_plist "$SHADOW_BIN" "$mode"
  launchctl bootstrap "$DOMAIN" "$WRAPPER_PLIST"
  launchctl kickstart -k "$DOMAIN/$WRAPPER_LABEL" 2>/dev/null || true

  if wait_for_hook_load "$prev_lines"; then
    echo "SUCCESS: hook loaded via local shadow binary $SHADOW_BIN (mode=$mode, /System untouched)."
    echo "Log:       $HOOK_LOG"
    echo "Selectors: $DUMP_FILE"
    return 0
  fi

  echo "WARNING: hook did not confirm load within 3s; rolling back to stock sharingd for safety!" >&2
  echo "Check $APP_DIR/sharingd-wrapper.err for details." >&2
  cmd_hook_off
  exit 1
}

cmd_hook_off() {
  need_macos
  launchctl bootout "$DOMAIN/$WRAPPER_LABEL" 2>/dev/null || true
  rm -f "$WRAPPER_PLIST"
  launchctl enable "$DOMAIN/$STOCK_LABEL" 2>/dev/null || true
  launchctl bootstrap "$DOMAIN" "$STOCK_PLIST" 2>/dev/null || true
  launchctl kickstart -k "$DOMAIN/$STOCK_LABEL" 2>/dev/null || true
  sleep 1
  echo "Restored stock $STOCK_LABEL (PID: $(pgrep -x sharingd | tr '\n' ' ' || echo 'starting...'))."
}

cmd_status() {
  need_macos
  echo "=== X1E AirDrop Status ==="
  echo "DiscoverableMode : $(defaults read com.apple.sharingd DiscoverableMode 2>/dev/null || echo '<unset>')"
  echo "awdl_dp_mode     : $(sysctl -n debug.x1e_wifi_awdl_dp_mode 2>/dev/null || echo '<n/a>')"
  echo "awdl0            : $(ifconfig awdl0 2>/dev/null | awk '/status:|mtu|inet6 fe80/ {printf "%s ", $0} END {print ""}')"
  echo "sharingd PIDs    : $(pgrep -l 'sharingd' 2>/dev/null | tr '\n' '; ' || echo 'none')"

  if launchctl print "$DOMAIN/$WRAPPER_LABEL" >/dev/null 2>&1; then
    echo "LaunchAgent      : WRAPPER active ($WRAPPER_LABEL)"
  else
    echo "LaunchAgent      : STOCK ($STOCK_LABEL)"
  fi

  if [ -f "$KEEPALIVE_PLIST" ]; then
    echo "Everyone keepalive: INSTALLED ($KEEPALIVE_PLIST)"
  else
    echo "Everyone keepalive: off"
  fi

  if [ -f "$HOOK_LOG" ]; then
    echo "--- Latest hook.log (tail -n 6) ---"
    tail -n 6 "$HOOK_LOG"
  fi
}

cmd_diagnose() {
  need_macos
  ensure_dirs
  local mins=10
  while [ $# -gt 0 ]; do
    case "$1" in
      --minutes) mins="$2"; shift 2 ;;
      *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
  done

  {
    echo "=== X1E AirDrop SameAccount Diagnostics ($(date)) ==="
    sw_vers || true
    echo ""
    cmd_status
    echo ""
    echo "=== com.apple.sharingd defaults ==="
    defaults read com.apple.sharingd 2>/dev/null | grep -iE "Discoverable|AirDrop|Account|Contact|Me" || true
    echo ""
    echo "=== Unified Logs (last ${mins}m: sharingd / rapportd / identityservicesd) ==="
    log show --last "${mins}m" --style compact --predicate \
      'process IN {"sharingd","rapportd","identityservicesd"} AND (eventMessage CONTAINS[c] "sameaccount" OR eventMessage CONTAINS[c] "SameAccount" OR eventMessage CONTAINS[c] "isMe" OR eventMessage CONTAINS[c] "ValidationRecord" OR eventMessage CONTAINS[c] "FTErrorDomain" OR eventMessage CONTAINS[c] "6001" OR eventMessage CONTAINS[c] "Discover" OR eventMessage CONTAINS[c] "Ask" OR eventMessage CONTAINS[c] "AirDrop")' \
      2>/dev/null | tail -n 160 || true
    echo ""
    if [ -f "$DUMP_FILE" ]; then
      echo "=== Discovered ObjC Selectors ($DUMP_FILE) ==="
      cat "$DUMP_FILE"
    fi
    if [ -f "$HOOK_LOG" ]; then
      echo ""
      echo "=== hook.log (last 60 lines) ==="
      tail -n 60 "$HOOK_LOG"
    fi
  } > "$DIAG_FILE"

  echo "Diagnostics written to: $DIAG_FILE"
  echo "--- Quick summary (SameAccount/isMe/6001 hits) ---"
  grep -iE "sameaccount|isMe|ValidationRecord|6001|FORCE_|OBSERVE|LOADED" "$DIAG_FILE" | tail -n 30 || true
}

cmd_watch() {
  need_macos
  ensure_dirs
  touch "$HOOK_LOG"
  echo "Streaming hook.log + macOS sharingd/rapportd SameAccount logs (Ctrl+C to stop)..."
  tail -n 10 -f "$HOOK_LOG" &
  local tpid=$!
  trap 'kill "$tpid" 2>/dev/null || true' EXIT INT TERM
  log stream --style compact --predicate \
    'process IN {"sharingd","rapportd","identityservicesd"} AND (eventMessage CONTAINS[c] "sameaccount" OR eventMessage CONTAINS[c] "SameAccount" OR eventMessage CONTAINS[c] "isMe" OR eventMessage CONTAINS[c] "ValidationRecord" OR eventMessage CONTAINS[c] "Discover" OR eventMessage CONTAINS[c] "Ask")'
}

cmd_uninstall() {
  need_macos
  local keep_logs=0
  while [ $# -gt 0 ]; do
    case "$1" in
      --keep-logs) keep_logs=1; shift ;;
      *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
  done
  cmd_hook_off
  cmd_keepalive_off
  if [ "$keep_logs" = 1 ]; then
    rm -f "$DYLIB_PATH" "$SHADOW_BIN" "$SHADOW_ENT" "$APP_DIR/hook-restarts.txt"
    echo "Uninstalled binaries/agents (kept logs in $APP_DIR)."
  else
    rm -rf "$APP_DIR"
    echo "Completely uninstalled $APP_DIR and all LaunchAgents (/System was never modified)."
  fi
}

usage() {
  cat <<'EOF'
Usage: x1e-airdrop-fix.sh <command> [options]

Upgrade-safe AirDrop SameAccount toolkit (never touches /System or SMBIOS):
  status                      Show DiscoverableMode, awdl0, sharingd & hook status
  diagnose [--minutes 10]     Capture SameAccount/IDS/AirDrop logs + discovered selectors
  everyone [--restart]        Switch AirDrop DiscoverableMode to "Everyone" now
  keepalive-on                Install user LaunchAgent to keep "Everyone" past 10-min timeout
  keepalive-off               Remove the Everyone keepalive LaunchAgent
  reset                       Backup & clear stale sharingd cache, restart sharingd/Finder
  hook-on [observe|bypass|custom]
                              Compile & inject non-destructive sharingd ObjC hook:
                                observe : log real SameAccount/isMe calls (zero behavior change)
                                bypass  : force SameAccount/isMe BOOL getters -> NO (Case-A fix)
                                custom  : apply only rules in hook.conf
  hook-off | restore          Unload wrapper and immediately restore stock Apple sharingd
  watch                       Live-stream hook.log + sharingd SameAccount logs
  uninstall [--keep-logs]     Remove hook, keepalive, shadow copy & local files
EOF
}

CMD="${1:-help}"
shift || true
case "$CMD" in
  status)        cmd_status "$@" ;;
  diagnose)      cmd_diagnose "$@" ;;
  everyone)      cmd_everyone "$@" ;;
  keepalive-on)  cmd_keepalive_on "$@" ;;
  keepalive-off) cmd_keepalive_off "$@" ;;
  reset)         cmd_reset "$@" ;;
  hook-on)       cmd_hook_on "$@" ;;
  hook-off|restore) cmd_hook_off "$@" ;;
  watch)         cmd_watch "$@" ;;
  uninstall)     cmd_uninstall "$@" ;;
  -h|--help|help) usage ;;
  *) echo "Unknown command: $CMD" >&2; usage; exit 2 ;;
esac
