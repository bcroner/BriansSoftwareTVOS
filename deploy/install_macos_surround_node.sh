#!/usr/bin/env bash
set -euo pipefail

ZONE_NAME="${1:-LivingRoom}"
PORT="${2:-9140}"
MCAST_GROUP="${3:-239.255.9.14}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

BIN_SRC=""
for candidate in \
    "${ROOT_DIR}/btvos-surround-receiver" \
    "${ROOT_DIR}/build/btvos-surround-receiver"; do
    if [ -x "${candidate}" ]; then
        BIN_SRC="${candidate}"
        break
    fi
done

if [ -z "${BIN_SRC}" ]; then
    echo "btvos-surround-receiver binary not found. Building with CMake..."
    cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build" -DCMAKE_BUILD_TYPE=Release -DBTVOS_BUILD_TESTS=OFF
    cmake --build "${ROOT_DIR}/build" --target btvos-surround-receiver -j
    BIN_SRC="${ROOT_DIR}/build/btvos-surround-receiver"
fi

INSTALL_BIN_DIR="${HOME}/.local/bin"
AGENTS_DIR="${HOME}/Library/LaunchAgents"
LOGS_DIR="${HOME}/Library/Logs/BriansSoftwareTVOS"
PLIST_PATH="${AGENTS_DIR}/com.bcroner.btvos-surround-receiver.plist"

mkdir -p "${INSTALL_BIN_DIR}" "${AGENTS_DIR}" "${LOGS_DIR}" "${HOME}/.config/btvos"
install -m 0755 "${BIN_SRC}" "${INSTALL_BIN_DIR}/btvos-surround-receiver"

# A room called "Kids & Co" must still make a valid file.
xml() { printf '%s' "$1" | sed 's/&/\&amp;/g; s/</\&lt;/g; s/>/\&gt;/g'; }

cat << EOF > "${PLIST_PATH}"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>com.bcroner.btvos-surround-receiver</string>
    <key>ProgramArguments</key>
    <array>
        <string>${INSTALL_BIN_DIR}/btvos-surround-receiver</string>
        <string>${PORT}</string>
        <string>${MCAST_GROUP}</string>
        <string>$(xml "${ZONE_NAME}")</string>
    </array>
    <key>EnvironmentVariables</key>
    <dict>
        <key>HOME</key>
        <string>${HOME}</string>
    </dict>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <true/>
    <key>StandardOutPath</key>
    <string>${LOGS_DIR}/surround-receiver.log</string>
    <key>StandardErrorPath</key>
    <string>${LOGS_DIR}/surround-receiver.err.log</string>
</dict>
</plist>
EOF

launchctl bootout "gui/$(id -u)" "${PLIST_PATH}" 2>/dev/null || true
# The old agent may take a moment to go.
for attempt in 1 2 3 4 5; do
    launchctl bootstrap "gui/$(id -u)" "${PLIST_PATH}" 2>/dev/null && break
    [ "${attempt}" = 5 ] && launchctl bootstrap "gui/$(id -u)" "${PLIST_PATH}"
    sleep 1
done

echo "Installed and started macOS launchd agent for zone '${ZONE_NAME}' (${MCAST_GROUP}:${PORT})."
echo "Logs: ${LOGS_DIR}/surround-receiver.log"
