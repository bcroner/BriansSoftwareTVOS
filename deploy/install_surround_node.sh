#!/usr/bin/env bash
set -euo pipefail

ZONE_NAME="${1:-LivingRoom}"
PORT="${2:-9140}"
MCAST_GROUP="${3:-239.255.9.14}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [ "$(uname -s)" != "Linux" ]; then
    echo "This systemd installer is for Debian/Ubuntu Linux. On macOS, use ./deploy/install_macos_surround_node.sh or ./build/btvos_shell."
    exit 1
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "Run with sudo: sudo ./deploy/install_surround_node.sh <ZoneName> [Port] [MulticastGroup]"
    exit 1
fi

BIN_SRC=""
for candidate in \
    "${ROOT_DIR}/btvos-surround-receiver" \
    "${ROOT_DIR}/build-drm/btvos-surround-receiver" \
    "${ROOT_DIR}/build/btvos-surround-receiver"; do
    if [ -x "${candidate}" ]; then
        BIN_SRC="${candidate}"
        break
    fi
done

if [ -z "${BIN_SRC}" ]; then
    echo "btvos-surround-receiver binary not found. Building with CMake..."
    cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build-drm" -DCMAKE_BUILD_TYPE=Release -DBTVOS_TARGET_DRM=ON -DBTVOS_BUILD_TESTS=OFF
    cmake --build "${ROOT_DIR}/build-drm" --target btvos-surround-receiver -j
    BIN_SRC="${ROOT_DIR}/build-drm/btvos-surround-receiver"
fi

install -m 0755 "${BIN_SRC}" /usr/local/bin/btvos-surround-receiver
install -d -m 0755 /var/lib/btvos /var/lib/btvos/.config /var/lib/btvos/.config/btvos

cat << EOF > /etc/default/btvos-surround-receiver
BTVOS_PORT=${PORT}
BTVOS_MCAST_GROUP=${MCAST_GROUP}
BTVOS_ZONE_NAME="${ZONE_NAME}"
EOF

install -m 0644 "${SCRIPT_DIR}/btvos-surround-receiver.service" /etc/systemd/system/btvos-surround-receiver.service
systemctl daemon-reload
systemctl enable --now btvos-surround-receiver.service

echo "Installed and started btvos-surround-receiver for zone '${ZONE_NAME}' (${MCAST_GROUP}:${PORT})."
systemctl status btvos-surround-receiver.service --no-pager
