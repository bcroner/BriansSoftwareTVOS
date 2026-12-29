#!/usr/bin/env bash
set -euo pipefail

PLIST_PATH="${HOME}/Library/LaunchAgents/com.bcroner.btvos-surround-receiver.plist"
launchctl bootout "gui/$(id -u)" "${PLIST_PATH}" 2>/dev/null || true
rm -f "${PLIST_PATH}"
echo "Unloaded and removed com.bcroner.btvos-surround-receiver."
