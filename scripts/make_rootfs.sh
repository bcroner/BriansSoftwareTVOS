#!/usr/bin/env bash
# Packs btvos_shell, the libraries and drivers it needs, and a kernel into something that boots.
# Runs as root on Debian or Ubuntu: make_rootfs.sh <folder with btvos_shell> <output folder>
# build_tvos_image.sh runs it inside a container; you can also run it directly.
set -euo pipefail

BUILD_DIR="$(cd "$1" && pwd)"
mkdir -p "$2"
OUT_DIR="$(cd "$2" && pwd)"
LIB="/usr/lib/$(gcc -print-multiarch)"
KERNEL="$(find /lib/modules -mindepth 1 -maxdepth 1 -printf '%f\n' | sort -V | while read -r v; do
    if [ -e "/boot/vmlinuz-${v}" ] && [ -d "/lib/modules/${v}/kernel" ]; then echo "${v}"; fi; done | tail -n 1)"
[ -n "${KERNEL}" ] || { echo "No kernel found. Install linux-image-generic."; exit 1; }

ROOT="$(mktemp -d)"
trap 'rm -rf "${ROOT}"' EXIT
mkdir -p "${ROOT}"/{bin,dev,etc,proc,root,run,sys,tmp,usr/bin,usr/lib/modules,usr/sbin,usr/lib64,usr/share,var/lib/btvos}
ln -s usr/lib "${ROOT}/lib"
ln -s usr/lib64 "${ROOT}/lib64"
ln -s bin "${ROOT}/sbin" # the kernel itself runs /sbin/modprobe

# ---- Programs, and every library they load
add() { # add <file>...: copies each to the same place, following links
    local f
    for f in "$@"; do
        [ -e "${ROOT}${f}" ] || install -D "$(readlink -f "${f}")" "${ROOT}${f}"
    done
}
add_libs_of() {
    { ldd "$@" 2>/dev/null || true; } | awk '/=> \//{print $3} $1 ~ /^\//{print $1}' | grep -v ':$' | sort -u |
        while read -r lib; do add "${lib}"; done
}
cp /bin/busybox "${ROOT}/bin/busybox"
for c in $("${ROOT}/bin/busybox" --list); do [ "${c}" = busybox ] || ln -sf busybox "${ROOT}/bin/${c}"; done
install -m 0755 "${BUILD_DIR}/btvos_shell" "${BUILD_DIR}/btvos-surround-receiver" "${ROOT}/usr/bin/"
add_libs_of "${ROOT}/usr/bin/btvos_shell" "${ROOT}/usr/bin/btvos-surround-receiver"

add /usr/sbin/alsactl /usr/bin/amixer
add_libs_of /usr/sbin/alsactl /usr/bin/amixer

# ---- Mesa opens its drivers by name at run time, so ldd does not see them
shopt -s nullglob
plugins=("${LIB}"/libEGL_mesa.so.0 "${LIB}"/libGLX_mesa.so.0 "${LIB}"/libgallium*.so "${LIB}"/dri/*_dri.so "${LIB}"/dri/libdril_dri.so
         "${LIB}"/gbm/*.so "${LIB}"/dri/*_drv_video.so "${LIB}"/libnss_dns.so.2 "${LIB}"/libnss_files.so.2)
add "${plugins[@]}"
add_libs_of "${plugins[@]}"
for share in /usr/share/glvnd/egl_vendor.d /usr/share/drirc.d /usr/share/libdrm /usr/share/alsa; do
    if [ -d "${share}" ]; then mkdir -p "${ROOT}$(dirname "${share}")"; cp -rL "${share}" "${ROOT}${share}"; fi
done
cp -r /etc/ld.so.conf /etc/ld.so.conf.d "${ROOT}/etc/"
ldconfig -r "${ROOT}" # so that libraries are found wherever this system keeps them
mkdir -p "${ROOT}/etc/ssl/certs"
cp -L /etc/ssl/certs/ca-certificates.crt "${ROOT}/etc/ssl/certs/" 2>/dev/null || true

# ---- Kernel modules for screens, input, sound, wired networks and disks, with what they depend on
wanted="$(cd "/lib/modules/${KERNEL}/kernel" && find drivers/gpu/drm drivers/hid drivers/input drivers/usb/host \
    drivers/virtio drivers/net/ethernet drivers/net/virtio_net* drivers/net/phy drivers/net/usb drivers/ata drivers/nvme drivers/mmc drivers/usb/storage \
    drivers/block/virtio_blk* drivers/scsi/virtio_scsi* drivers/scsi/sd_mod* fs/fat fs/nls sound \
    -name '*.ko*' ! -path '*/tests/*' 2>/dev/null | sed 's/\.ko.*//; s!.*/!!')"
# shellcheck disable=SC2086
{ xargs -n 50 modprobe -S "${KERNEL}" --show-depends --all <<< "${wanted}" 2>/dev/null || true; } |
    awk '$1 == "insmod" {print $2}' | sort -u |
    grep -vE '/snd[-_](pcsp|dummy|aloop|virmidi|seq.dummy)\.ko' | # the PC beeper and pretend cards would become the default
    while read -r ko; do
        to="${ROOT}${ko}"
        mkdir -p "$(dirname "${to}")"
        case "${ko}" in # busybox cannot unpack zstd
            *.zst) zstd -dqc "${ko}" > "${to%.zst}" ;;
            *.xz) xz -dc "${ko}" > "${to%.xz}" ;;
            *) cp "${ko}" "${to}" ;;
        esac
    done
cp "/lib/modules/${KERNEL}"/modules.{builtin,order}* "${ROOT}/lib/modules/${KERNEL}/" 2>/dev/null || true
depmod -b "${ROOT}" "${KERNEL}"

# ---- First program: sets up the machine, then keeps the shell running
printf 'root:x:0:0:root:/root:/bin/sh\n' > "${ROOT}/etc/passwd"
printf 'root:x:0:\nvideo:x:44:\naudio:x:29:\n' > "${ROOT}/etc/group"
printf 'hosts: files dns\n' > "${ROOT}/etc/nsswitch.conf"
printf '127.0.0.1 localhost\n' > "${ROOT}/etc/hosts"
cat > "${ROOT}/etc/udhcpc.script" << 'SCRIPT'
#!/bin/sh
case "$1" in
    deconfig) ip addr flush dev "$interface"; ip link set "$interface" up ;;
    bound|renew)
        ip addr replace "$ip/${mask:-24}" dev "$interface"
        for r in $router; do ip route replace default via "$r" dev "$interface"; break; done
        : > /etc/resolv.conf
        for d in $dns; do echo "nameserver $d" >> /etc/resolv.conf; done ;;
esac
SCRIPT
cat > "${ROOT}/init" << 'INIT'
#!/bin/sh
export PATH=/bin:/usr/bin:/usr/sbin HOME=/var/lib/btvos
mount -t proc none /proc
mount -t sysfs none /sys
mount -t devtmpfs none /dev
mkdir -p /dev/pts /dev/shm
mount -t devpts none /dev/pts
mount -t tmpfs none /dev/shm
mount -t tmpfs none /run
echo "BriansSoftwareTVOS is starting"

# Load a driver for each device present, and again for devices plugged in later.
find /sys/devices -name modalias -exec cat {} + | sort -u | xargs -n 1 modprobe -q -b 2>/dev/null
modprobe -q -a evdev hid_generic usbhid snd_hda_codec_generic snd_hda_codec_hdmi 2>/dev/null
( cards=
while :; do
    now="$(cat /proc/asound/cards 2>/dev/null)" # sound cards wake up muted
    [ "$now" = "$cards" ] || { cards="$now"; alsactl init >/dev/null 2>&1; }
    sleep 3
    find /sys/devices -name modalias -newer /run/scanned -exec cat {} + 2>/dev/null | sort -u | xargs -r -n 1 modprobe -q -b 2>/dev/null
    touch /run/scanned
done ) &
touch /run/scanned

ip link set lo up
for dev in /sys/class/net/*; do
    dev="${dev##*/}"
    [ "$dev" = lo ] && continue
    ip link set "$dev" up
    udhcpc -b -S -i "$dev" -s /etc/udhcpc.script >/dev/null 2>&1 &
done
for _ in 1 2 3 4 5 6 7 8 9 10; do ls /dev/dri/card* >/dev/null 2>&1 && break; sleep 1; done

# Settings last on any disk or USB stick with a partition named BTVOS. Without one, they last until power-off.
modprobe -q -a vfat nls_cp437 nls_iso8859-1 nls_utf8 2>/dev/null
disk="$(findfs LABEL=BTVOS 2>/dev/null)"
if [ -n "$disk" ] && mount -o noatime "$disk" /var/lib/btvos; then
    echo "Settings are kept on $disk"
    # Easier to find on another computer than .config/btvos
    mkdir -p /var/lib/btvos/btvos /var/lib/btvos/.config/btvos
    mount -o bind /var/lib/btvos/btvos /var/lib/btvos/.config/btvos
fi

# Options on the kernel command line: btvos.open=URI, btvos.tz=PST8PDT,M3.2.0,M11.1.0
for arg in $(cat /proc/cmdline); do
    case "$arg" in
        btvos.open=*) set -- --open "${arg#btvos.open=}" ;;
        btvos.tz=*) export TZ="${arg#btvos.tz=}" ;;
    esac
done
while :; do
    /usr/bin/btvos_shell "$@" && break # it leaves cleanly only when asked to turn off
    echo "btvos_shell stopped; starting it again"
    sleep 2
done
umount /var/lib/btvos/.config/btvos /var/lib/btvos 2>/dev/null
sync
poweroff -f
INIT
chmod 0755 "${ROOT}/init" "${ROOT}/etc/udhcpc.script"

(cd "${ROOT}" && find . -print0 | sort -z | cpio --null --quiet -o --format=newc -R 0:0 | gzip -6) > "${OUT_DIR}/btvos-initramfs.cpio.gz"
install -m 0644 "/boot/vmlinuz-${KERNEL}" "${OUT_DIR}/vmlinuz"

# ---- Try it in a virtual machine
cat > "${OUT_DIR}/run_qemu.sh" << RUN
#!/usr/bin/env bash
# Boots the image in a window. More arguments go to QEMU, for example: -m 4096
set -euo pipefail
DIR="\$(cd "\$(dirname "\${BASH_SOURCE[0]}")" && pwd)"
GUEST="$(uname -m)"
RUN
cat >> "${OUT_DIR}/run_qemu.sh" << 'RUN'
HOST="$(uname -m)"; [ "${HOST}" = arm64 ] && HOST=aarch64
case "${GUEST}" in
    aarch64) QEMU=qemu-system-aarch64; MACHINE=virt; CONSOLE=ttyAMA0 ;;
    *) QEMU=qemu-system-x86_64; MACHINE=q35; CONSOLE=ttyS0 ;;
esac
ACCEL=(-accel tcg -cpu max)
if [ "${HOST}" = "${GUEST}" ]; then
    if [ "$(uname -s)" = Darwin ]; then ACCEL=(-accel hvf -cpu host)
    elif [ -w /dev/kvm ]; then ACCEL=(-accel kvm -cpu host); fi
fi
exec "${QEMU}" -M "${MACHINE}" "${ACCEL[@]}" -smp 4 -m 3072 \
    -kernel "${DIR}/vmlinuz" -initrd "${DIR}/btvos-initramfs.cpio.gz" \
    -append "console=${CONSOLE} quiet loglevel=3 ${BTVOS_APPEND:-}" \
    -vga none -device virtio-gpu-pci,xres=1920,yres=1080 -device virtio-keyboard-pci \
    -nic user,model=virtio-net-pci -serial mon:stdio "$@"
RUN
chmod 0755 "${OUT_DIR}/run_qemu.sh"
echo "Written to ${OUT_DIR}: vmlinuz, btvos-initramfs.cpio.gz ($(du -h "${OUT_DIR}/btvos-initramfs.cpio.gz" | cut -f1)), run_qemu.sh"
