#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Local WSL2 / Linux cross-builder for MG186 Mainline Linux 6.12 LTS (M1/M2).
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
MAINLINE_DIR="$REPO_DIR/tools/owner-mainline"
WORK_DIR="${WORK_DIR:-$HOME/mg186-mainline-build}"
KVER="${KVER:-6.12.21}"
KTAR="linux-${KVER}.tar.xz"
KURL="https://cdn.kernel.org/pub/linux/kernel/v6.x/${KTAR}"
CROSS="${CROSS_COMPILE:-arm-linux-gnueabihf-}"
JOBS="${JOBS:-$(nproc)}"

mkdir -p "$WORK_DIR/out"
cd "$WORK_DIR"

echo "==> [1/6] Checking required host tools"
for cmd in make gcc flex bison bc dtc xz cpio python3 "${CROSS}gcc"; do
    command -v "$cmd" >/dev/null || {
        echo "MISSING: $cmd"
        echo "Install on Ubuntu/WSL with:"
        echo "  sudo apt-get update && sudo apt-get install -y build-essential bc bison flex libssl-dev libelf-dev device-tree-compiler xz-utils cpio gcc-arm-linux-gnueabihf libc6-dev-armhf-cross qemu-system-arm"
        exit 1
    }
done

echo "==> [2/6] Running unit tests (bind_mainline.py)"
python3 "$MAINLINE_DIR/test_bind_mainline.py"

echo "==> [3/6] Fetching Linux ${KVER} LTS source"
if [ ! -f "$KTAR" ]; then
    curl -fSL --retry 3 -o "${KTAR}.part" "$KURL"
    mv "${KTAR}.part" "$KTAR"
fi
if [ ! -d "linux-${KVER}" ]; then
    tar -xf "$KTAR"
fi

echo "==> [4/6] Patching Linux ${KVER} for MG186 (ZRELADDR=0x01008000, OWNDCFG1, earlycon/bootlog)"
python3 "$MAINLINE_DIR/patch_linux_612.py" --tree "linux-${KVER}" --mainline-dir "$MAINLINE_DIR"

echo "==> [5/6] Building compact soft-float musl 1.2.5 + static init_m1 + initramfs"
MUSL_DIR="$WORK_DIR/musl-arm-soft"
if [ ! -f "$MUSL_DIR/lib/libc.a" ]; then
    if [ ! -f "$WORK_DIR/musl-1.2.5.tar.gz" ]; then
        curl -fSL --retry 3 -o "$WORK_DIR/musl-1.2.5.tar.gz" \
            "https://github.com/ifduyue/musl/archive/refs/tags/v1.2.5.tar.gz"
    fi
    rm -rf "$WORK_DIR/musl-1.2.5"
    tar -xzf "$WORK_DIR/musl-1.2.5.tar.gz" -C "$WORK_DIR"
    (
        cd "$WORK_DIR/musl-1.2.5"
        CC="${CROSS}gcc" \
        AR="${CROSS}ar" \
        RANLIB="${CROSS}ranlib" \
        CFLAGS="-Os -marm -mcpu=cortex-a15 -mfloat-abi=soft" \
        LDFLAGS="-nostdlib" \
        LIBCC="" \
        ./configure --prefix="$MUSL_DIR" --host=arm-linux-gnueabi --disable-shared
        make -j"$JOBS" AR="${CROSS}ar" RANLIB="${CROSS}ranlib" LIBCC=""
        make install AR="${CROSS}ar" RANLIB="${CROSS}ranlib" LIBCC=""
    )
    ln -sf /usr/arm-linux-gnueabihf/include/linux "$MUSL_DIR/include/linux"
    ln -sf /usr/arm-linux-gnueabihf/include/asm "$MUSL_DIR/include/asm"
    ln -sf /usr/arm-linux-gnueabihf/include/asm-generic "$MUSL_DIR/include/asm-generic"
fi
mkdir -p "$WORK_DIR/initramfs-root"/{proc,sys,dev}
"${CROSS}gcc" -Os -static -nostdinc -nostdlib -marm -mcpu=cortex-a15 -mfloat-abi=soft \
    -isystem "$MUSL_DIR/include" \
    -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    "$MUSL_DIR/lib/crt1.o" "$MUSL_DIR/lib/crti.o" \
    "$MAINLINE_DIR/init_m1.c" \
    "$MUSL_DIR/lib/libc.a" "$MUSL_DIR/lib/crtn.o" \
    -o "$WORK_DIR/initramfs-root/init"
"${CROSS}strip" --strip-all "$WORK_DIR/initramfs-root/init"
(cd "$WORK_DIR/initramfs-root" && find . | cpio -H newc -o --owner=0:0 2>/dev/null | xz --check=crc32 --lzma2=dict=1MiB > "$WORK_DIR/initramfs.cpio.xz")
ls -lh "$WORK_DIR/initramfs-root/init" "$WORK_DIR/initramfs.cpio.xz"

echo "==> [6/6] Cross-compiling Linux ${KVER} ARMv7 zImage + mg186-mainline.dtb"
cd "$WORK_DIR/linux-${KVER}"
cp "$MAINLINE_DIR/mg186-mainline-m1.config" .config
echo "CONFIG_INITRAMFS_SOURCE=\"$WORK_DIR/initramfs.cpio.xz\"" >> .config
make ARCH=arm CROSS_COMPILE="$CROSS" olddefconfig
# Hard safety invariant: internal eMMC/MMC must NEVER be enabled
if grep -q '^CONFIG_MMC=y\|^CONFIG_MMC=m' .config; then
    echo "FATAL: CONFIG_MMC was unexpectedly enabled!" >&2
    exit 1
fi
make -j"$JOBS" ARCH=arm CROSS_COMPILE="$CROSS" zImage

dtc -I dts -O dtb -o "$WORK_DIR/out/mg186-mainline.dtb" "$MAINLINE_DIR/mg186-mainline.dts"
cp arch/arm/boot/zImage "$WORK_DIR/out/zImage-mainline-6.12"
python3 "$MAINLINE_DIR/bind_mainline.py" \
    --zimage "$WORK_DIR/out/zImage-mainline-6.12" \
    --dtb "$WORK_DIR/out/mg186-mainline.dtb" \
    --mode renode \
    --out "$WORK_DIR/out/zImage-mainline-renode"

ls -lh "$WORK_DIR/out/"
echo "==> DONE! Artifacts in $WORK_DIR/out/"
