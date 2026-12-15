#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
# check-als.sh: End-to-end diagnostic for Auto-Brightness & True Tone (AMS TCS3701)
# on Snapdragon-Hackintosh (macOS on Lenovo Yoga Slim 7x / X1E80100).
#
# Inspects all 6 stages of the pipeline without requiring sudo:
#   1. Boot-args & auto-bringup sysctl
#   2. Local sensor registry firmware (/private/var/firmware/.../sensors/)
#   3. ADSP PAS + QRTR QMI_SNS_CLIENT_SVC (service 0x190)
#   4. FastRPC reverse listener (fastrpcglink-apps-dsp / apps_std)
#   5. QMI_SNS sensor discovery & events (ambient_light + color)
#   6. X1EAmbientLight HID -> CoreBrightness -> X1EBacklight / DPU PCC
#
# Usage:
#   tools/macos/check-als.sh [--no-cb] [--watch <seconds>]

set -euo pipefail

FW_DIR="/private/var/firmware/qcom/x1e80100/LENOVO/83ED/sensors"
DO_CB=1
WATCH_SEC=0

while [ $# -gt 0 ]; do
  case "$1" in
    --no-cb) DO_CB=0; shift ;;
    --watch) WATCH_SEC="$2"; shift 2 ;;
    -h|--help)
      echo "Usage: tools/macos/check-als.sh [--no-cb] [--watch <seconds>]"
      exit 0
      ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
done

get_sysctl() {
  sysctl -n "$1" 2>/dev/null || echo "<unavailable>"
}

CB_BIN=""
build_cb_probe() {
  [ "$DO_CB" = 1 ] || return 0
  command -v clang >/dev/null 2>&1 || return 0
  local tmp_src="/tmp/x1e-cb-probe-$$.m"
  local tmp_bin="/tmp/x1e-cb-probe-$$"
  cat > "$tmp_src" <<'OBJC'
#import <Foundation/Foundation.h>
#import <dlfcn.h>

@interface BrightnessSystemClient : NSObject
- (id)copyPropertyForKey:(NSString *)key;
@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        void *h = dlopen("/System/Library/PrivateFrameworks/CoreBrightness.framework/CoreBrightness", RTLD_NOW);
        if (!h) {
            printf("CoreBrightness: dlopen failed\n");
            return 1;
        }
        Class cls = NSClassFromString(@"BrightnessSystemClient");
        if (!cls) {
            printf("CoreBrightness: BrightnessSystemClient unavailable\n");
            return 1;
        }
        id client = [[cls alloc] init];
        BOOL compact = (argc > 1 && strcmp(argv[1], "--compact") == 0);
        NSArray<NSString *> *keys = compact ? @[
            @"AggregatedLux",
            @"DisplayBrightness",
            @"DisplayNitsKey"
        ] : @[
            @"BLControlAlsSupported",
            @"CBAutoBrightnessAvailable",
            @"CBAutoBrightnessEnabled",
            @"DisplayBrightnessAuto",
            @"SupportsAmbientColorAdaptation",
            @"ColorAdaptationEnabled",
            @"AggregatedLux",
            @"DisplayNitsKey",
            @"DisplayBrightness"
        ];
        if (compact) {
            id lux = [client copyPropertyForKey:@"AggregatedLux"];
            id nits = [client copyPropertyForKey:@"DisplayNitsKey"];
            id brt = [client copyPropertyForKey:@"DisplayBrightness"];
            NSString *bStr = @"<nil>";
            if ([brt isKindOfClass:[NSDictionary class]]) {
                id b = [(NSDictionary *)brt objectForKey:@"Brightness"];
                if (b) bStr = [b description];
            } else if (brt) {
                bStr = [brt description];
            }
            printf("cbLux=%s cbNits=%s cbBrt=%s\n",
                   lux ? [[lux description] UTF8String] : "<nil>",
                   nits ? [[nits description] UTF8String] : "<nil>",
                   [bStr UTF8String]);
            return 0;
        }
        for (NSString *k in keys) {
            id v = [client copyPropertyForKey:k];
            NSString *s = v ? [[v description] stringByReplacingOccurrencesOfString:@"\n" withString:@" "] : @"<nil>";
            s = [s stringByReplacingOccurrencesOfString:@"    " withString:@" "];
            printf("  %-32s = %s\n", [k UTF8String], [s UTF8String]);
        }
    }
    return 0;
}
OBJC
  if clang -fobjc-arc -framework Foundation "$tmp_src" -o "$tmp_bin" 2>/dev/null; then
    CB_BIN="$tmp_bin"
  fi
  rm -f "$tmp_src"
}

cleanup() {
  [ -n "$CB_BIN" ] && rm -f "$CB_BIN"
}
trap cleanup EXIT

build_cb_probe

echo "=== 1. Boot Args & Auto-Bringup ==="
BOOTARGS="$(get_sysctl kern.bootargs)"
ALS_AUTO="$(get_sysctl debug.x1e_als_auto)"
echo "  kern.bootargs      : $BOOTARGS"
echo "  debug.x1e_als_auto : $ALS_AUTO"

echo ""
echo "=== 2. Sensor Registry Firmware ($FW_DIR) ==="
FW_OK=0
if [ -d "$FW_DIR" ]; then
  HAS_REG=0; [ -f "$FW_DIR/sns_reg_config" ] || [ -f "$FW_DIR/config/sns_reg_config" ] && HAS_REG=1
  HAS_LST=0; [ -f "$FW_DIR/json.lst" ] || [ -f "$FW_DIR/config/json.lst" ] && HAS_LST=1
  JSON_CNT="$(find "$FW_DIR" -maxdepth 2 -type f -name '*.json' 2>/dev/null | wc -l | tr -d ' ')"
  TCS_HITS="$(grep -rl "tcs3408" "$FW_DIR" 2>/dev/null | wc -l | tr -d ' ' || echo 0)"
  echo "  directory          : present"
  echo "  sns_reg_config     : $HAS_REG"
  echo "  json.lst           : $HAS_LST"
  echo "  *.json count       : $JSON_CNT (tcs3408 matches: $TCS_HITS)"
  if [ "$HAS_REG" = 1 ] && [ "$JSON_CNT" -gt 0 ]; then
    FW_OK=1
  fi
else
  echo "  directory          : MISSING ($FW_DIR)"
  echo "  action             : extract from Windows on Linux via tools/extract-sensors-fw.sh"
fi

echo ""
echo "=== 3. ADSP PAS & QRTR ==="
ADSP_ST="$(get_sysctl debug.x1e_adsp_pas)"
QRTR_SVC="$(get_sysctl debug.x1e_qrtr_services)"
echo "  debug.x1e_adsp_pas      : $ADSP_ST"
echo "  debug.x1e_qrtr_services : $QRTR_SVC"

echo ""
echo "=== 4. FastRPC Reverse Listener ==="
FRPC_ST="$(get_sysctl debug.x1e_fastrpc_status)"
echo "  debug.x1e_fastrpc_status: $FRPC_ST"

echo ""
echo "=== 5. QMI_SNS Sensors ==="
SNS_ST="$(get_sysctl debug.x1e_sns_status)"
echo "  debug.x1e_sns_status    : $SNS_ST"

echo ""
echo "=== 6. HID ALS -> CoreBrightness -> X1EBacklight ==="
ALS_ST="$(get_sysctl debug.x1e_als_status)"
echo "  debug.x1e_als_status    : $ALS_ST"

BL_INFO="$(ioreg -r -c X1EBacklight -l 2>/dev/null | grep -m1 'X1EBacklightDiag' | sed 's/^[[:space:]]*//' || true)"
echo "  X1EBacklight            : ${BL_INFO:-<not found>}"

HID_DEV="$(ioreg -r -c X1EAmbientLightDevice -d 1 2>/dev/null | grep -m1 'X1EAmbientLightDevice' || true)"
HID_SVC="$(ioreg -r -c X1EAmbientLightService -d 1 2>/dev/null | grep -m1 'X1EAmbientLightService' || true)"
echo "  X1EAmbientLightDevice   : $([ -n "$HID_DEV" ] && echo present || echo MISSING)"
echo "  X1EAmbientLightService  : $([ -n "$HID_SVC" ] && echo present || echo MISSING)"

if [ -n "$CB_BIN" ]; then
  echo "  CoreBrightness:"
  "$CB_BIN" || true
elif [ "$DO_CB" = 1 ]; then
  echo "  CoreBrightness          : skipped (clang unavailable)"
fi

echo ""
echo "=== Diagnosis Summary ==="
if [[ "$ALS_ST" == *"src=tcs3701_hw"* ]]; then
  echo "  [PASS] Live TCS3701 hardware ALS samples are reaching X1EAmbientLight."
  echo "         Cover the sensor or shine a flashlight and run: $0 --watch 10"
else
  if [ "$ALS_AUTO" = "<unavailable>" ]; then
    echo "  [ACTION] Running older kernel without automatic ALS bring-up (debug.x1e_als_auto missing)."
    echo "           Rebuild KC on Linux (KC_ONLY=1 bash tools/stage1-kc/build-kc-x1e.sh) & deploy."
  fi
  if [ "$FW_OK" = 0 ]; then
    echo "  [ACTION] Missing sensor registry files under $FW_DIR."
    echo "           Run tools/extract-sensors-fw.sh --win /mnt/win on Linux and copy them into place."
  fi
  if [[ "$ADSP_ST" != "12" && "$ADSP_ST" != *"stage=12"* ]]; then
    echo "  [WARN]   ADSP PAS is not at stage 12 (got '$ADSP_ST'; run org.x1e.audio or sudo sysctl -w debug.x1e_adsp_pas=2)."
  elif [[ "$QRTR_SVC" != *"sns190=1"* ]]; then
    echo "  [WARN]   QRTR service 0x190 (QMI_SNS_CLIENT_SVC) is not online."
  elif [[ "$FRPC_ST" != *"reg=1"* ]] && [ "$ALS_AUTO" != "<unavailable>" ]; then
    echo "  [WARN]   FastRPC default listener is not registered (reg=1 absent in debug.x1e_fastrpc_status)."
  elif [[ "$SNS_ST" != *"als=1"* ]]; then
    echo "  [WARN]   QMI_SNS has not discovered ambient_light SUID yet (check sns_reg_config & json.lst)."
  elif [[ "$SNS_ST" == *"alsEv=0"* ]]; then
    echo "  [WARN]   ambient_light SUID found, but 0 events received yet (try varying ambient light)."
  fi
fi

if [ "$WATCH_SEC" -gt 0 ]; then
  echo ""
  echo "=== Live Watch (${WATCH_SEC}s — cover/illuminate the webcam-bar ALS sensor) ==="
  for ((i = 1; i <= WATCH_SEC; i++)); do
    a="$(get_sysctl debug.x1e_als_status)"
    b="$(ioreg -r -c X1EBacklight -l 2>/dev/null | awk '
      /X1EBacklightDiag/ {
        lv="?"; ap="?";
        if (match($0, /"Level"=[0-9]+/)) { lv=substr($0, RSTART+8, RLENGTH-8); }
        if (match($0, /"Applied"=[0-9]+/)) { ap=substr($0, RSTART+10, RLENGTH-10); }
        printf "blLevel=%s blApplied=%s", lv, ap;
        found=1; exit;
      }
      END { if (!found) printf "blLevel=? blApplied=?"; }')"
    c=""
    if [ -n "$CB_BIN" ]; then
      c="$("$CB_BIN" --compact 2>/dev/null || true)"
    fi
    printf "[%2ds] %s | %s | %s\n" "$i" "$a" "$b" "$c"
    sleep 1
  done
fi
