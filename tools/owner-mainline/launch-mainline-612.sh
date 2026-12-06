#!/bin/sh
# SPDX-License-Identifier: MIT
# Standalone TV-side warm-handoff launcher for Mainline Linux 6.12 LTS + Alpine 3.21 GPU Hub.
# Zero PC required! Reuses stock-side handoff helpers read-only from /owner-os/stock/
# without touching or modifying the existing 3.18 Alpine OS.
#
# Modes:
#   --dry-run : run steps 1..4 and clean up (zero reboot)
#   --prepare : run steps 1..4, leave staged image & held RAM log ready for --commit
#   --commit  : fire arm=1 warm handoff using the prepared stage (called by owner-bootd)
#   --launch  : prepare + commit in one shot
set -eu

MODE="${1:---dry-run}"
USB="/tmp/mnt/usb/sda1"
STOCK="$USB/owner-os/stock"
M612="$USB/mainline-612"
STAGE="/tmp/owner-mainline-tv-launch"

cleanup() {
    rmmod ram_log_probe 2>/dev/null || true
    rm -rf "$STAGE"
}

if [ "$MODE" = "--commit" ]; then
    if [ ! -f "$STAGE/log_hex" ] || [ ! -f "$STAGE/zImage-bound" ]; then
        echo "ERROR: --commit called without --prepare"
        exit 1
    fi
    LOG_HEX="$(cat "$STAGE/log_hex")"
    cp -f "$STAGE/last_launch.txt" "$M612/last_launch.txt" 2>/dev/null || true
    sync
    exec insmod "$STAGE/owner_handoff.ko" arm=1 image="$STAGE/zImage-bound" \
        bootlog_phys="$LOG_HEX" watchdog_reset=1 trace_reset=4
fi

if [ ! -f "$M612/zImage-mainline-6.12" ] || [ ! -f "$M612/mg186-mainline.dtb" ] || \
   [ ! -f "$M612/mainline-bind" ]; then
    echo "ERROR: Mainline 6.12 boot files missing under $M612"
    exit 1
fi
if [ ! -f "$STOCK/owner_handoff.ko" ] || [ ! -f "$STOCK/ram_log_probe.ko" ]; then
    echo "ERROR: Stock warm-handoff helpers missing under $STOCK"
    exit 1
fi

NONCE="$(dd if=/dev/urandom bs=16 count=1 2>/dev/null | hexdump -v -e '1/1 "%02x"')"

rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$STOCK/owner_handoff.ko" "$STAGE/owner_handoff.ko"
cp "$STOCK/ram_log_probe.ko" "$STAGE/ram_log_probe.ko"
cp "$STOCK/read_kmeta" "$STAGE/read_kmeta"
cp "$STOCK/read_registers" "$STAGE/read_registers"
cp "$M612/mainline-bind" "$STAGE/mainline-bind"
chmod 755 "$STAGE/read_kmeta" "$STAGE/read_registers" "$STAGE/mainline-bind"

echo "[1/5] Allocating fresh 64 KiB held DRAM boot-log buffer..."
rmmod ram_log_probe 2>/dev/null || true
if ! insmod "$STAGE/ram_log_probe.ko" arm=1 profile=mg186-stock-low-log-v1 tag="$NONCE" 2>/dev/null; then
    sync
    echo 3 > /proc/sys/vm/drop_caches
    sleep 1
    insmod "$STAGE/ram_log_probe.ko" arm=1 profile=mg186-stock-low-log-v1 tag="$NONCE"
fi

RETAINED="$(cat /sys/module/ram_log_probe/parameters/retained)"
LOG_DEC="$(cat /sys/module/ram_log_probe/parameters/physical)"
if [ "$RETAINED" != "Y" ]; then
    echo "ERROR: ram_log_probe not retained"
    cleanup
    exit 1
fi
LOG_HEX="$(printf '0x%08x' "$LOG_DEC")"
printf '%s\n' "$LOG_HEX" > "$STAGE/log_hex"
printf 'kernel=6.12-lts\nlog_phys=%s\n' "$LOG_HEX" > "$STAGE/last_launch.txt"
echo "      Held DRAM log OK at $LOG_HEX"

echo "[2/5] Probing live OSD descriptor table & active 1080p ARGB8888 planes..."
PROBE_OUT="$("$STAGE/mainline-bind" osd-probe "$STAGE/read_kmeta" "$STAGE/read_registers")" || {
    echo "ERROR: live OSD probe failed"
    cleanup
    exit 1
}
OSD_HEX="$(printf '%s\n' "$PROBE_OUT" | sed -n 's/^OSD_HEX=//p')"
FB_CSV="$(printf '%s\n' "$PROBE_OUT" | sed -n 's/^FB_CSV=//p')"
if [ -z "$OSD_HEX" ] || [ -z "$FB_CSV" ]; then
    echo "ERROR: could not parse OSD probe output"
    cleanup
    exit 1
fi
echo "      OSD=$OSD_HEX FB=$FB_CSV"

echo "[3/5] Zero-compile Mainline 6.12 OWNDCFG1 + FDT v17 bind (xHCI+Mali+MUSB+ETH+IR)..."
"$STAGE/mainline-bind" bind \
    "$M612/zImage-mainline-6.12" \
    "$M612/mg186-mainline.dtb" \
    "$LOG_HEX" \
    "$OSD_HEX" \
    "$FB_CSV" \
    "/sys/firmware/devicetree/base/memory@0/reg" \
    "$STAGE/zImage-bound" \
    "mainline_hub=1" || {
    echo "ERROR: mainline-bind failed"
    cleanup
    exit 1
}

echo "[4/5] Reclaiming cache & running arm=0 dry run..."
sync
echo 3 > /proc/sys/vm/drop_caches
sleep 1
insmod "$STAGE/owner_handoff.ko" arm=0 image="$STAGE/zImage-bound" \
    bootlog_phys="$LOG_HEX" watchdog_reset=1 trace_reset=4 2>/dev/null || true
if ! dmesg | tail -n 25 | grep -q "DRY RUN ok"; then
    echo "ERROR: arm=0 dry run failed (DMA order-10 fragmented — try Reclaim Cache or quick TV reboot)"
    dmesg | grep owner_handoff | tail -n 5
    cleanup
    exit 1
fi
echo "      arm=0 DRY RUN PASS!"

if [ "$MODE" = "--dry-run" ]; then
    echo "[5/5] Dry run complete — TV untouched, ram_log_probe unloaded."
    cleanup
    exit 0
fi

if [ "$MODE" = "--prepare" ]; then
    echo "[5/5] Prepared and verified! Ready for immediate arm=1 commit."
    exit 0
fi

if [ "$MODE" = "--launch" ]; then
    echo "[5/5] Launching Mainline Linux 6.12 LTS GPU OS (arm=1 watchdog_reset=1 trace_reset=4)..."
    cp -f "$STAGE/last_launch.txt" "$M612/last_launch.txt" 2>/dev/null || true
    sync
    exec insmod "$STAGE/owner_handoff.ko" arm=1 image="$STAGE/zImage-bound" \
        bootlog_phys="$LOG_HEX" watchdog_reset=1 trace_reset=4
fi

echo "Unknown mode: $MODE"
cleanup
exit 2
