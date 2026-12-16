#!/usr/bin/env bash
# Install X1ECameraHost.app (containing com.x1e.camera.extension.systemextension)
# and x1e-cam-tool on macOS 27, removing the legacy standalone LaunchDaemon.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: run with sudo: sudo bash $0" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../../.." && pwd)"
BUILD_DIR="$ROOT/build/stage5-camera"

if [ ! -d "$BUILD_DIR/X1ECameraHost.app" ] || [ ! -x "$BUILD_DIR/x1e-cam-tool" ]; then
    echo "ERROR: missing build outputs in $BUILD_DIR (run build-camera-macos.sh first)" >&2
    exit 1
fi

# Remove legacy standalone LaunchDaemon that fails ras_VerifyDesignatedRequirement
launchctl bootout system/com.x1e.camera.extension 2>/dev/null || true
rm -f /Library/LaunchDaemons/com.x1e.camera.extension.plist
rm -rf /usr/local/libexec/X1ECamera.systemextension

mkdir -p /Applications /usr/local/bin
rm -rf /Applications/X1ECameraHost.app
cp -R "$BUILD_DIR/X1ECameraHost.app" /Applications/X1ECameraHost.app
chown -R root:wheel /Applications/X1ECameraHost.app

cp "$BUILD_DIR/x1e-cam-tool" /usr/local/bin/x1e-cam-tool
chmod 0755 /usr/local/bin/x1e-cam-tool
chown root:wheel /usr/local/bin/x1e-cam-tool

# Enable developer mode so sysextd accepts locally signed system extensions
if command -v systemextensionsctl >/dev/null 2>&1; then
    echo "==> Enabling systemextensionsctl developer mode..."
    systemextensionsctl developer on || true
fi

echo "==> Installed /Applications/X1ECameraHost.app and /usr/local/bin/x1e-cam-tool."
echo "    Next (run as your normal logged-in user, NOT sudo):"
echo "      /Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --activate"
echo "    Then verify:"
echo "      systemextensionsctl list"
echo "      x1e-cam-tool --list --probe"
