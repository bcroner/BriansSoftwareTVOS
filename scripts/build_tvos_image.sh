#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/build-appliance"
mkdir -p "${OUT_DIR}"

echo "[TVOS Appliance Builder] Building ARM64 DRM/KMS rootfs & initramfs in ${OUT_DIR}..."

if command -v docker >/dev/null 2>&1; then
    docker run --rm --platform linux/arm64 \
        -v "${ROOT_DIR}:/src" \
        -v "${OUT_DIR}:/out" \
        ubuntu:24.04 bash -c '
            set -e
            export DEBIAN_FRONTEND=noninteractive
            apt-get update
            apt-get install -y --no-install-recommends \
                build-essential cmake ninja-build pkg-config \
                libdrm-dev libgbm-dev libegl-dev libgl1-mesa-dev \
                libgl1-mesa-dri mesa-vulkan-drivers \
                libavformat-dev libavcodec-dev libavutil-dev libswscale-dev \
                busybox-static cpio gzip linux-image-generic

            cmake -S /src -B /tmp/btvos-drm -G Ninja \
                -DCMAKE_BUILD_TYPE=Release \
                -DBTVOS_TARGET_DRM=ON
            cmake --build /tmp/btvos-drm -j

            rm -rf /tmp/rootfs
            mkdir -p /tmp/rootfs/{bin,sbin,etc,proc,sys,dev,run,tmp,usr/bin,usr/lib,lib}
            cp /bin/busybox /tmp/rootfs/bin/busybox
            for cmd in sh mount mkdir echo sleep ls cat ps dmesg poweroff reboot; do
                ln -sf /bin/busybox /tmp/rootfs/bin/$cmd
            done

            cp /tmp/btvos-drm/btvos_shell /tmp/rootfs/usr/bin/btvos_shell
            ldd /tmp/btvos-drm/btvos_shell | awk "/=> \// {print \$3}" | sort -u | while read -r lib; do
                mkdir -p "/tmp/rootfs$(dirname "$lib")"
                cp -L "$lib" "/tmp/rootfs$lib"
            done
            if [ -f /lib/ld-linux-aarch64.so.1 ]; then
                cp -L /lib/ld-linux-aarch64.so.1 /tmp/rootfs/lib/
            fi
            cp -r /usr/lib/aarch64-linux-gnu/dri /tmp/rootfs/usr/lib/aarch64-linux-gnu/ 2>/dev/null || true

            cat << "INITEOF" > /tmp/rootfs/init
#!/bin/sh
mount -t proc none /proc
mount -t sysfs none /sys
mount -t devtmpfs none /dev
mkdir -p /dev/pts /dev/dri /dev/input
mount -t devpts none /dev/pts
export MESA_LOADER_DRIVER_OVERRIDE=llvmpipe
export LIBGL_ALWAYS_SOFTWARE=0
echo "Booting BriansSoftwareTVOS DRM/KMS Appliance Shell..."
/usr/bin/btvos_shell
exec /bin/sh
INITEOF
            chmod +x /tmp/rootfs/init

            (cd /tmp/rootfs && find . -print0 | cpio --null -ov --format=newc | gzip -9 > /out/btvos-arm64-initramfs.cpio.gz)
            cp /boot/vmlinuz-* /out/vmlinuz-arm64
            echo "[TVOS Appliance Builder] Image artifacts written to /out"
        '
else
    echo "[TVOS Appliance Builder] Docker not found. On ARM64 Ubuntu/Debian, run:"
    echo "  cmake -S . -B build-drm -DBTVOS_TARGET_DRM=ON && cmake --build build-drm -j"
    exit 1
fi

cat << 'EOF' > "${OUT_DIR}/run_qemu_arm64.sh"
#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
qemu-system-aarch64 \
    -M virt \
    -cpu cortex-a76 \
    -smp 4 \
    -m 2048 \
    -kernel "${DIR}/vmlinuz-arm64" \
    -initrd "${DIR}/btvos-arm64-initramfs.cpio.gz" \
    -device virtio-gpu-pci \
    -device virtio-keyboard-pci \
    -device virtio-mouse-pci \
    -display cocoa,show-cursor=on \
    -serial mon:stdio \
    -append "console=ttyAMA0 quiet loglevel=3 drm.edid_firmware=edid/1920x1080.bin"
