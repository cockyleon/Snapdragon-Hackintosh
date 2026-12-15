#!/usr/bin/env bash
# Fast local macOS rebuild of NativeAdrenoMetalV2.bundle frontend (ObjC++ only, ~5 seconds).
# Reuses prebuilt air_*.o, pm4_*.o, RustPacBoundary.o, libnative_metal_v2_ffi_pac.a, and Mesa archives
# under ~/x1e-native-metal/ on the Yoga Slim 7x macOS install, installs to /Library/GPUBundles/,
# and keeps a timestamped backup of the previous bundle.
#
# Usage (on macOS):
#   bash tools/stage4-native-metal/rebuild-frontend-local-mac.sh [--install]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="${X1E_METAL_WORK:-$HOME/x1e-native-metal}"
SRC="$WORK/src"
MESA_BLD="$WORK/build-mesa-arm64e"
OBJ="$WORK/build-bundle/obj"
BUNDLE="$WORK/build-bundle/NativeAdrenoMetalV2.bundle"
EXE="$BUNDLE/Contents/MacOS/NativeAdrenoMetalV2"
MAP="$WORK/build-bundle/NativeAdrenoMetalV2.map"
DO_INSTALL=0

for arg in "$@"; do
  case "$arg" in
    --install) DO_INSTALL=1 ;;
    *) echo "Usage: $0 [--install]" >&2; exit 2 ;;
  esac
done

for req in \
  "$SRC/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm" \
  "$OBJ/RustPacBoundary.o" \
  "$OBJ/libnative_metal_v2_ffi_pac.a" \
  "$MESA_BLD/src/freedreno/ir3/libfreedreno_ir3.a"; do
  [ -f "$req" ] || { echo "ERROR: missing prebuilt input: $req" >&2; exit 1; }
done

SDK="$(xcrun --sdk macosx --show-sdk-path)"
echo "==> [1/4] Generating patched NativeAdrenoMetalV2.mm (XR10 shim + ca-free-wakeup=1 + video lease)..."
cp -f "$ROOT/tools/stage4-native-metal/prepare-frontend.py" "$WORK/prepare-frontend.py"
cp -f "$ROOT/tools/stage4-native-metal/X1ENpuOffload.hpp" "$WORK/X1ENpuOffload.hpp"
cp -f "$ROOT/tools/stage4-native-metal/X1ENpuOffload.hpp" "$OBJ/X1ENpuOffload.hpp"
cp -f "$ROOT/tools/stage4-native-metal/rust-pac-rewrite.py" "$WORK/rust-pac-rewrite.py"
python3 "$WORK/prepare-frontend.py" \
  "$SRC/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm" \
  "$OBJ/NativeAdrenoMetalV2.mm"

echo "==> [2/4] Compiling NativeAdrenoMetalV2.mm (arm64e)..."
COMMON_FLAGS=(
  -target arm64e-apple-macos27.0
  -isysroot "$SDK"
  -O2 -g -fPIC -fstack-protector-strong
)
xcrun clang++ "${COMMON_FLAGS[@]}" -std=c++20 -fobjc-arc -Wno-deprecated-declarations \
  -I"$SRC/objc/NativeAdrenoMetalV2" \
  -I"$SRC/schema/include" \
  -I"$SRC/cpp/pm4-a740/include" \
  -I"$SRC/cpp/air-to-nir/include" \
  -I"$OBJ" \
  -c -x objective-c++ "$OBJ/NativeAdrenoMetalV2.mm" -o "$OBJ/NativeAdrenoMetalV2.o"

echo "==> [3/4] Linking & PAC-rewriting NativeAdrenoMetalV2.bundle..."
mkdir -p "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources"
xcrun clang++ "${COMMON_FLAGS[@]}" -bundle \
  "$OBJ/NativeAdrenoMetalV2.o" \
  "$OBJ/RustPacBoundary.o" \
  "$OBJ"/air_*.o \
  "$OBJ"/pm4_*.o \
  "$OBJ/libnative_metal_v2_ffi_pac.a" \
  "$MESA_BLD/src/freedreno/ir3/libfreedreno_ir3.a" \
  "$MESA_BLD/src/freedreno/isa/libir3encode.a" \
  "$MESA_BLD/src/freedreno/isa/libir3decode.a" \
  "$MESA_BLD/src/compiler/isaspec/libisaspec.a" \
  "$MESA_BLD/src/freedreno/common/libfreedreno_common.a" \
  "$MESA_BLD/src/compiler/nir/libnir.a" \
  "$MESA_BLD/src/compiler/libcompiler.a" \
  "$MESA_BLD/src/util/libmesa_util.a" \
  "$MESA_BLD/src/c11/impl/libmesa_util_c11.a" \
  "$MESA_BLD/src/util/libmesa_util_simd.a" \
  "$MESA_BLD/src/util/blake3/libblake3.a" \
  -Wl,-map,"$MAP" \
  -Wl,-dead_strip \
  -lz -lobjc \
  -framework Foundation -framework Metal -framework IOSurface -framework IOKit \
  -F"$SDK/System/Library/PrivateFrameworks" -framework IOGPU \
  -o "$EXE"

python3 "$WORK/rust-pac-rewrite.py" "$EXE" "$MAP" libnative_metal_v2_ffi_pac.a
strip -x "$EXE"

echo "==> [4/4] Ad-hoc signing & verifying..."
codesign --force --sign - --pagesize 4096 --identifier org.x1e.NativeAdrenoMetalV2 "$BUNDLE"
codesign --verify --strict "$BUNDLE"
ls -lh "$EXE"

if [ "$DO_INSTALL" = 1 ]; then
  DST="/Library/GPUBundles/NativeAdrenoMetalV2.bundle"
  BK="/Library/GPUBundles/NativeAdrenoMetalV2.bundle.bak-$(date +%Y%m%d-%H%M%S)"
  if [ -d "$DST" ]; then
    sudo cp -a "$DST" "$BK"
    echo "Backed up previous bundle -> $BK"
  fi
  sudo rm -rf "$DST"
  sudo cp -a "$BUNDLE" "$DST"
  sudo chown -R root:wheel "$DST"
  echo "Installed $DST (reopen Photos.app to test XR10 fix; log out/reboot for WindowServer ca-free-wakeup=1)."
else
  echo "Built OK: $BUNDLE"
  echo "Re-run with --install to deploy to /Library/GPUBundles/NativeAdrenoMetalV2.bundle"
fi
