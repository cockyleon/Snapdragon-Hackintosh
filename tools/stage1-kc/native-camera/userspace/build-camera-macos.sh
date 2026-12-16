#!/usr/bin/env bash
# Build universal (arm64 + arm64e) X1ECameraHost.app (embedding
# com.x1e.camera.extension.systemextension) and x1e-cam-tool on macOS.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../../.." && pwd)"
OUT_DIR="$ROOT/build/stage5-camera"
APP_DIR="$OUT_DIR/X1ECameraHost.app"
EXT_DIR="$APP_DIR/Contents/Library/SystemExtensions/com.x1e.camera.extension.systemextension"
SIGN_ID="${X1E_CODESIGN_ID:--}"

rm -rf "$APP_DIR" "$OUT_DIR/X1ECamera.systemextension"
mkdir -p "$APP_DIR/Contents/MacOS" "$EXT_DIR/Contents/MacOS"
cp "$SCRIPT_DIR/HostInfo.plist" "$APP_DIR/Contents/Info.plist"
cp "$SCRIPT_DIR/Info.plist" "$EXT_DIR/Contents/Info.plist"

COMMON_EXT_FLAGS=(
    -std=c++20 -fobjc-arc -O3 -Wall -Wextra -Werror
    -mmacosx-version-min=14.0
    -I"$SCRIPT_DIR/.." -I"$SCRIPT_DIR"
    -framework Foundation -framework CoreMedia -framework CoreMediaIO
    -framework CoreVideo -framework IOKit
)

echo "==> Compiling X1ECameraExtension (arm64 + arm64e)..."
clang++ -arch arm64  "${COMMON_EXT_FLAGS[@]}" "$SCRIPT_DIR/X1ECameraExtension.mm" -o "$OUT_DIR/X1ECameraExtension.arm64"
clang++ -arch arm64e "${COMMON_EXT_FLAGS[@]}" "$SCRIPT_DIR/X1ECameraExtension.mm" -o "$OUT_DIR/X1ECameraExtension.arm64e"
lipo -create "$OUT_DIR/X1ECameraExtension.arm64" "$OUT_DIR/X1ECameraExtension.arm64e" \
    -output "$EXT_DIR/Contents/MacOS/X1ECameraExtension"
rm -f "$OUT_DIR/X1ECameraExtension.arm64" "$OUT_DIR/X1ECameraExtension.arm64e"

COMMON_HOST_FLAGS=(
    -std=c++20 -fobjc-arc -O3 -Wall -Wextra -Werror
    -mmacosx-version-min=14.0
    -framework Foundation -framework AppKit -framework AVFoundation
    -framework CoreMediaIO -framework SystemExtensions
)

echo "==> Compiling X1ECameraHost (arm64 + arm64e)..."
clang++ -arch arm64  "${COMMON_HOST_FLAGS[@]}" "$SCRIPT_DIR/X1ECameraHost.mm" -o "$OUT_DIR/X1ECameraHost.arm64"
clang++ -arch arm64e "${COMMON_HOST_FLAGS[@]}" "$SCRIPT_DIR/X1ECameraHost.mm" -o "$OUT_DIR/X1ECameraHost.arm64e"
lipo -create "$OUT_DIR/X1ECameraHost.arm64" "$OUT_DIR/X1ECameraHost.arm64e" \
    -output "$APP_DIR/Contents/MacOS/X1ECameraHost"
rm -f "$OUT_DIR/X1ECameraHost.arm64" "$OUT_DIR/X1ECameraHost.arm64e"

echo "==> Signing embedded system extension first, then host app (identity: $SIGN_ID)..."
codesign --force --sign "$SIGN_ID" \
    --entitlements "$SCRIPT_DIR/X1ECameraExtension.entitlements" \
    --timestamp=none "$EXT_DIR"
codesign --force --sign "$SIGN_ID" \
    --entitlements "$SCRIPT_DIR/X1ECameraHost.entitlements" \
    --timestamp=none "$APP_DIR"

COMMON_TOOL_FLAGS=(
    -std=c++20 -fobjc-arc -O3 -Wall -Wextra -Werror
    -mmacosx-version-min=14.0
    -I"$SCRIPT_DIR/.." -I"$SCRIPT_DIR"
    -framework Foundation -framework AVFoundation -framework CoreMediaIO -framework IOKit
)

echo "==> Compiling x1e-cam-tool (arm64 + arm64e)..."
clang++ -arch arm64  "${COMMON_TOOL_FLAGS[@]}" "$SCRIPT_DIR/x1e-cam-tool.mm" -o "$OUT_DIR/x1e-cam-tool.arm64"
clang++ -arch arm64e "${COMMON_TOOL_FLAGS[@]}" "$SCRIPT_DIR/x1e-cam-tool.mm" -o "$OUT_DIR/x1e-cam-tool.arm64e"
lipo -create "$OUT_DIR/x1e-cam-tool.arm64" "$OUT_DIR/x1e-cam-tool.arm64e" -output "$OUT_DIR/x1e-cam-tool"
rm -f "$OUT_DIR/x1e-cam-tool.arm64" "$OUT_DIR/x1e-cam-tool.arm64e"
codesign --force --sign "$SIGN_ID" --timestamp=none "$OUT_DIR/x1e-cam-tool"

file "$APP_DIR/Contents/MacOS/X1ECameraHost" \
     "$EXT_DIR/Contents/MacOS/X1ECameraExtension" \
     "$OUT_DIR/x1e-cam-tool"
echo "==> Built: $APP_DIR and $OUT_DIR/x1e-cam-tool"
