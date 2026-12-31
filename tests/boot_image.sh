#!/usr/bin/env bash
# Boots build-appliance/ in QEMU without a window and waits for the shell to take the screen.
set -euo pipefail
dir="$1"
log="$(mktemp)"
timeout 600 "${dir}/run_qemu.sh" -display none < /dev/null > "${log}" 2>&1 &
vm=$!
trap 'kill "${vm}" 2>/dev/null || true; rm -f "${log}"' EXIT
for _ in $(seq 1 290); do
    if grep -aq "\[DrmBackend\] /dev/dri" "${log}"; then
        sleep 10
        if grep -aq "btvos_shell stopped" "${log}"; then break; fi
        grep -a "\[DrmBackend\]" "${log}"
        exit 0
    fi
    kill -0 "${vm}" 2>/dev/null || break
    sleep 2
done
echo "The shell did not start:"
tail -n 60 "${log}"
exit 1
