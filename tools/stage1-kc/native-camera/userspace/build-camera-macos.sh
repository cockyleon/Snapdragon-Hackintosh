#!/usr/bin/env bash
# Build universal (arm64 + arm64e) X1ECamera.systemextension and x1e-cam-tool on macOS.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../../.." && pwd)"
OUT_DIR="$ROOT/build/stage5-camera"
EXT_DIR="$OUT_DIR/X1ECamera.systemextension"

mkdir -p "$EXT_DIR/Contents/MacOS"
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
codesign --force --sign - --entitlements "$SCRIPT_DIR/X1ECameraExtension.entitlements" --timestamp=none "$EXT_DIR"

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
codesign --force --sign - --timestamp=none "$OUT_DIR/x1e-cam-tool"

file "$EXT_DIR/Contents/MacOS/X1ECameraExtension" "$OUT_DIR/x1e-cam-tool"
echo "==> Built: $EXT_DIR and $OUT_DIR/x1e-cam-tool"
