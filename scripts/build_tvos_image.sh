#!/usr/bin/env bash
# Builds a bootable image in build-appliance/, using Docker: build_tvos_image.sh [arm64|amd64]
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/build-appliance"
ARCH="${1:-arm64}"
case "${ARCH}" in arm64|amd64) ;; *) echo "Usage: $0 [arm64|amd64]"; exit 2 ;; esac

if ! command -v docker >/dev/null 2>&1; then
    echo "Docker was not found. On a Debian or Ubuntu machine you can do without it:"
    echo "  cmake -S . -B build-drm -DBTVOS_TARGET_DRM=ON && cmake --build build-drm -j"
    echo "  sudo ./scripts/make_rootfs.sh build-drm build-appliance"
    exit 1
fi
if [ ! -e "${ROOT_DIR}/deps/BriansSoftwareNet/src/bs_net.c" ]; then
    echo "Run this first: git submodule update --init"
    exit 1
fi

mkdir -p "${OUT_DIR}"
docker run --rm --platform "linux/${ARCH}" -v "${ROOT_DIR}:/src:ro" -v "${OUT_DIR}:/out" ubuntu:24.04 bash -c '
    set -euo pipefail
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq --no-install-recommends $(cat /src/scripts/image-packages.txt)
    cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBTVOS_TARGET_DRM=ON -DBTVOS_BUILD_TESTS=OFF
    cmake --build /tmp/build
    /src/scripts/make_rootfs.sh /tmp/build /out
'
echo "Try it: ${OUT_DIR}/run_qemu.sh"
