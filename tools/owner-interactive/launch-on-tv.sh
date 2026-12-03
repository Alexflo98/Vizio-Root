#!/bin/sh
# SPDX-License-Identifier: MIT
# Standalone TV-side warm-handoff launcher for MG186 Owner Linux USB Live OS.
# Modes:
#   --dry-run : run steps 1..4 and clean up (zero reboot)
#   --prepare : run steps 1..4, leave staged image & held RAM log ready for --commit
#   --commit  : fire arm=1 warm handoff using the prepared stage (called by owner-bootd)
#   --launch  : prepare + commit in one shot
set -eu

MODE="${1:---dry-run}"
USB="/tmp/mnt/usb/sda1"
OS="$USB/owner-os"
STAGE="/tmp/owner-tv-launch"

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
    cp -f "$STAGE/last_launch.txt" "$OS/last_launch.txt" 2>/dev/null || true
    sync
    exec insmod "$STAGE/owner_handoff.ko" arm=1 image="$STAGE/zImage-bound" \
        bootlog_phys="$LOG_HEX" watchdog_reset=1 trace_reset=4
fi

if [ ! -f "$USB/MG186.ID" ] || [ ! -f "$OS/zImage-owner-interactive" ]; then
    echo "ERROR: USB Live OS files missing under $OS"
    exit 1
fi

TRIAL="$(tr -d '\r\n' < "$USB/MG186.ID")"
RUN_ID="$(dd if=/dev/urandom bs=16 count=1 2>/dev/null | hexdump -v -e '1/1 "%02x"')"
NONCE="$(dd if=/dev/urandom bs=16 count=1 2>/dev/null | hexdump -v -e '1/1 "%02x"')"

rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$OS/stock/owner_handoff.ko" "$STAGE/owner_handoff.ko"
cp "$OS/stock/ram_log_probe.ko" "$STAGE/ram_log_probe.ko"
cp "$OS/stock/read_kmeta" "$STAGE/read_kmeta"
cp "$OS/stock/read_registers" "$STAGE/read_registers"
cp "$OS/stock/owner-bind" "$STAGE/owner-bind"
chmod 755 "$STAGE/read_kmeta" "$STAGE/read_registers" "$STAGE/owner-bind"

echo "[1/5] Allocating fresh 64 KiB held RAM log (run=${RUN_ID})..."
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
printf 'run=%s\nlog_phys=%s\ntrial=%s\n' "$RUN_ID" "$LOG_HEX" "$TRIAL" > "$STAGE/last_launch.txt"
echo "      Held RAM log OK at $LOG_HEX"

echo "[2/5] Probing live OSD descriptor table & active 1080p planes..."
OSD_HEX="$("$STAGE/owner-bind" osd-probe "$STAGE/read_kmeta" "$STAGE/read_registers")" || {
    echo "ERROR: live OSD probe failed"
    cleanup
    exit 1
}
echo "      OSD table OK at $OSD_HEX"

echo "[3/5] Zero-compile OWNDCFG1 + zero-base FDT v17 bind..."
"$STAGE/owner-bind" bind \
    "$OS/zImage-owner-interactive" \
    "$OS/stock.dtb" \
    "$LOG_HEX" \
    "$OSD_HEX" \
    "/sys/firmware/devicetree/base/memory@0/reg" \
    "/proc/cmdline" \
    "$TRIAL" \
    "$RUN_ID" \
    "$STAGE/zImage-bound" || {
    echo "ERROR: owner-bind failed"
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
    echo "[5/5] Launching Owner Linux (arm=1 watchdog_reset=1 trace_reset=4)..."
    exec insmod "$STAGE/owner_handoff.ko" arm=1 image="$STAGE/zImage-bound" \
        bootlog_phys="$LOG_HEX" watchdog_reset=1 trace_reset=4
fi

echo "Unknown mode: $MODE"
cleanup
exit 2
