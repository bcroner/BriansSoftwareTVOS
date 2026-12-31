#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [ "$(uname -s)" != "Linux" ]; then
    echo "This systemd installer is for Debian/Ubuntu Linux. On macOS, use ./deploy/install_macos_surround_node.sh or ./build/btvos_shell."
    exit 1
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "Run with sudo: sudo ./deploy/install_tvos_kiosk.sh"
    exit 1
fi

BIN_SRC=""
for candidate in \
    "${ROOT_DIR}/btvos_shell" \
    "${ROOT_DIR}/build-drm/btvos_shell"; do
    if [ -x "${candidate}" ]; then
        BIN_SRC="${candidate}"
        break
    fi
done

if [ -z "${BIN_SRC}" ]; then
    echo "btvos_shell binary not found. Building bare-metal DRM/KMS target..."
    cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build-drm" -DCMAKE_BUILD_TYPE=Release -DBTVOS_TARGET_DRM=ON -DBTVOS_BUILD_TESTS=OFF
    cmake --build "${ROOT_DIR}/build-drm" --target btvos_shell -j
    BIN_SRC="${ROOT_DIR}/build-drm/btvos_shell"
fi

install -m 0755 "${BIN_SRC}" /usr/local/bin/btvos_shell
install -d -m 0755 /var/lib/btvos /var/lib/btvos/.config /var/lib/btvos/.config/btvos

install -m 0644 "${SCRIPT_DIR}/btvos-shell.service" /etc/systemd/system/btvos-shell.service
systemctl daemon-reload
systemctl disable getty@tty1.service 2>/dev/null || true
systemctl enable --now btvos-shell.service

echo "Installed and started btvos-shell.service on /dev/tty1 (DRM/KMS mode)."
echo "Settings: /var/lib/btvos/.config/btvos/settings.conf (stop the service before editing)"
echo "Undo: systemctl disable --now btvos-shell && systemctl enable --now getty@tty1"
systemctl status btvos-shell.service --no-pager
