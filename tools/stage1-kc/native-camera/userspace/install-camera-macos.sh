#!/usr/bin/env bash
# Install X1ECamera.systemextension, x1e-cam-tool, and LaunchDaemon on macOS 27.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: run with sudo: sudo bash $0" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../../.." && pwd)"
BUILD_DIR="$ROOT/build/stage5-camera"

if [ ! -d "$BUILD_DIR/X1ECamera.systemextension" ] || [ ! -x "$BUILD_DIR/x1e-cam-tool" ]; then
    echo "ERROR: missing build outputs in $BUILD_DIR (run build-camera-macos.sh first)" >&2
    exit 1
fi

mkdir -p /usr/local/libexec /usr/local/bin
rm -rf /usr/local/libexec/X1ECamera.systemextension
cp -R "$BUILD_DIR/X1ECamera.systemextension" /usr/local/libexec/X1ECamera.systemextension
chown -R root:wheel /usr/local/libexec/X1ECamera.systemextension

cp "$BUILD_DIR/x1e-cam-tool" /usr/local/bin/x1e-cam-tool
chmod 0755 /usr/local/bin/x1e-cam-tool
chown root:wheel /usr/local/bin/x1e-cam-tool

cp "$SCRIPT_DIR/com.x1e.camera.extension.plist" /Library/LaunchDaemons/com.x1e.camera.extension.plist
chmod 0644 /Library/LaunchDaemons/com.x1e.camera.extension.plist
chown root:wheel /Library/LaunchDaemons/com.x1e.camera.extension.plist

launchctl bootout system/com.x1e.camera.extension 2>/dev/null || true
launchctl bootstrap system /Library/LaunchDaemons/com.x1e.camera.extension.plist

echo "==> Installed X1ECamera.systemextension and x1e-cam-tool."
echo "    Verify: x1e-cam-tool --list --probe"
