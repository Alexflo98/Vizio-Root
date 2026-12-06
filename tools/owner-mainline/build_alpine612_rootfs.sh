#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# Reproducible, rootless builder for a standalone Alpine Linux 3.21 ARMv7 ext4
# USB rootfs with upstream Mesa 24.2.8 (lima ARM Mali-450 MP4 OpenGL ES 2.0),
# GBM/EGL, WireGuard, ALSA USB audio utils, evtest, and mali450_gles_demo.
#
# Output: <work_dir>/rootfs.ext4 (256 MiB, zero credentials, zero blobs), ready
# to copy to /mainline-612/rootfs.ext4 on a FAT32 side USB stick without
# modifying any stock or 3.18 owner-os files.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:-$HOME/mg186-mainline-build/m6-alpine}"
MIRROR="${ALPINE_MIRROR:-https://dl-cdn.alpinelinux.org/alpine/v3.21}"
CROSS_CC="${CROSS_CC:-arm-linux-gnueabihf-gcc}"
CROSS_STRIP="${CROSS_STRIP:-arm-linux-gnueabihf-strip}"
SIZE_MB="${ROOTFS_SIZE_MB:-512}"

mkdir -p "$WORK"

# 1. Fetch native x86_64 apk.static (allows rootless ARMv7 package extraction)
if [ ! -x "$WORK/apk.static" ]; then
  APK_PKG=$(curl -fsSL "$MIRROR/main/x86_64/" | grep -oE 'apk-tools-static-[0-9][^"]+\.apk' | head -n 1)
  curl -fsSL "$MIRROR/main/x86_64/$APK_PKG" -o "$WORK/apk-tools-static.apk"
  tar -xzf "$WORK/apk-tools-static.apk" -C "$WORK" sbin/apk.static
  mv "$WORK/sbin/apk.static" "$WORK/apk.static"
  rmdir "$WORK/sbin" 2>/dev/null || true
  chmod +x "$WORK/apk.static"
fi

# 2. Fetch Alpine 3.21 armv7 minirootfs
if [ ! -f "$WORK/minirootfs-armv7.tar.gz" ]; then
  MINI=$(curl -fsSL "$MIRROR/releases/armv7/latest-releases.yaml" | grep -oE 'alpine-minirootfs-3\.21\.[0-9]+-armv7\.tar\.gz' | head -n 1)
  curl -fsSL "$MIRROR/releases/armv7/$MINI" -o "$WORK/minirootfs-armv7.tar.gz"
fi

# 3. Temporary sysroot with Mesa/musl headers to cross-compile mali450_gles_demo
SYSROOT="$WORK/sysroot-dev"
rm -rf "$SYSROOT"
mkdir -p "$SYSROOT"
tar -xzf "$WORK/minirootfs-armv7.tar.gz" -C "$SYSROOT"
printf "%s/main\n%s/community\n" "$MIRROR" "$MIRROR" > "$SYSROOT/etc/apk/repositories"
echo "armv7" > "$SYSROOT/etc/apk/arch"
"$WORK/apk.static" -X "$MIRROR/main" -X "$MIRROR/community" \
  -U --root "$SYSROOT" --arch armv7 --no-scripts \
  add musl-dev mesa-egl mesa-gles mesa-gbm mesa-dev libdrm-dev >/dev/null

"$CROSS_CC" -O3 -Wall -Wextra -Werror \
  -marm -march=armv7-a -mfpu=neon -mfloat-abi=hard \
  -nostdinc -nostdlib \
  -isystem "$SYSROOT/usr/include" \
  -isystem "$("$CROSS_CC" -print-file-name=include)" \
  -I"$SCRIPT_DIR" \
  -Wl,--dynamic-linker=/lib/ld-musl-armhf.so.1 \
  -L"$SYSROOT/lib" -L"$SYSROOT/usr/lib" \
  -Wl,-rpath-link,"$SYSROOT/lib:$SYSROOT/usr/lib" \
  "$SYSROOT/usr/lib/Scrt1.o" "$SYSROOT/usr/lib/crti.o" \
  "$SCRIPT_DIR/mali450_gles_demo.c" \
  -lEGL -lGLESv2 -lgbm -lm -lc -lgcc \
  "$SYSROOT/usr/lib/crtn.o" \
  -o "$WORK/mali450_gles_demo"
"$CROSS_STRIP" "$WORK/mali450_gles_demo"

"$CROSS_CC" -Os -Wall -Wextra -Werror \
  -marm -march=armv7-a -mfpu=neon -mfloat-abi=hard \
  -nostdinc -nostdlib \
  -isystem "$SYSROOT/usr/include" \
  -isystem "$("$CROSS_CC" -print-file-name=include)" \
  -Wl,--dynamic-linker=/lib/ld-musl-armhf.so.1 \
  -L"$SYSROOT/lib" -L"$SYSROOT/usr/lib" \
  "$SYSROOT/usr/lib/Scrt1.o" "$SYSROOT/usr/lib/crti.o" \
  "$SCRIPT_DIR/mainline_webd.c" \
  -lc -lgcc \
  "$SYSROOT/usr/lib/crtn.o" \
  -o "$WORK/mainline-webd"
"$CROSS_STRIP" "$WORK/mainline-webd"

# 4. Build lean runtime Alpine 3.21 armv7 rootfs (no -dev/clang bloat)
ROOTFS="$WORK/rootfs-lean"
IMG="$WORK/rootfs.ext4"
rm -rf "$ROOTFS" "$IMG"
mkdir -p "$ROOTFS"
tar -xzf "$WORK/minirootfs-armv7.tar.gz" -C "$ROOTFS"
printf "%s/main\n%s/community\n" "$MIRROR" "$MIRROR" > "$ROOTFS/etc/apk/repositories"
echo "armv7" > "$ROOTFS/etc/apk/arch"

"$WORK/apk.static" -X "$MIRROR/main" -X "$MIRROR/community" \
  -U --root "$ROOTFS" --arch armv7 --no-scripts \
  add \
  alpine-base busybox \
  mesa-dri-gallium mesa-egl mesa-gles mesa-gbm libdrm \
  dropbear iproute2 wireguard-tools alsa-utils evtest htop curl ca-certificates

install -m 0755 "$WORK/mali450_gles_demo" "$ROOTFS/usr/bin/mali450_gles_demo"
install -m 0755 "$WORK/mainline-webd" "$ROOTFS/usr/bin/mainline-webd"
install -m 0755 "$SCRIPT_DIR/mainline-612-supervisor.sh" "$ROOTFS/sbin/mainline-612-supervisor.sh"
echo "mg186-alpine612" > "$ROOTFS/etc/hostname"
printf "127.0.0.1\tlocalhost mg186-alpine612\n" > "$ROOTFS/etc/hosts"
printf "nameserver 1.1.1.1\nnameserver 8.8.8.8\n" > "$ROOTFS/etc/resolv.conf"
mkdir -p "$ROOTFS/dev" "$ROOTFS/proc" "$ROOTFS/sys" "$ROOTFS/tmp" "$ROOTFS/run" "$ROOTFS/mnt/usb"

chmod -R u+rX "$ROOTFS"
truncate -s "${SIZE_MB}M" "$IMG"
/usr/sbin/mkfs.ext4 -q -F -L "MG186-ALPINE612" -E root_owner=0:0 -d "$ROOTFS" "$IMG"

echo "Built $IMG (${SIZE_MB} MiB) with Mesa lima OpenGL ES 2.0 + mali450_gles_demo"
