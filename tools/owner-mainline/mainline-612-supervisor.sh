#!/bin/sh
# SPDX-License-Identifier: MIT
# MG186 Mainline Linux 6.12 LTS Stay-Awake GPU Hub Supervisor (runs inside Alpine 3.21).
#   - Syncs real wall-clock time via HTTP Date: header so HTTPS apk add & Night Clock work.
#   - Starts Web Remote HTTP daemon (mainline-webd on :8080).
#   - Runs 5-Mode Mali-450 GPU Hub (mali450_gles_demo --hub) on /dev/fb0 + /dev/input/event0.
#   - Exits cleanly when /tmp/m612-reboot is requested so host initramfs unmounts & reboots.
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
klog() { echo "<6>[hub-6x] $*" > /dev/kmsg 2>/dev/null || true; }

# 1. Sync wall-clock time asynchronously once Wi-Fi + DNS are ready (enables HTTPS apk add!)
sync_clock() {
    for attempt in 1 2 3 4 5 6; do
        if [ -s /etc/resolv.conf ] && command -v curl >/dev/null 2>&1; then
            HDR="$(curl -sI --max-time 5 http://dl-cdn.alpinelinux.org/ 2>/dev/null | grep -i '^Date:' | head -n 1 | sed 's/^[Dd][Aa][Tt][Ee]:[[:space:]]*//; s/\r//')"
            if [ -n "$HDR" ]; then
                # Parse RFC 7231 date ("Sat, 06 Dec 2026 06:30:00 GMT") using busybox/alpine date
                # Convert to "YYYY-MM-DD HH:MM:SS" via awk for 100% portable BusyBox date -u -s
                ISO="$(printf '%s\n' "$HDR" | awk '{
                    m["Jan"]="01"; m["Feb"]="02"; m["Mar"]="03"; m["Apr"]="04";
                    m["May"]="05"; m["Jun"]="06"; m["Jul"]="07"; m["Aug"]="08";
                    m["Sep"]="09"; m["Oct"]="10"; m["Nov"]="11"; m["Dec"]="12";
                    if (NF >= 5 && ($3 in m)) printf "%s-%s-%02d %s\n", $4, m[$3], $2+0, $5;
                }')"
                if [ -n "$ISO" ] && date -u -s "$ISO" >/dev/null 2>&1; then
                    klog "wall clock synced -> $(date -u) (HTTPS apk ready!)"
                    return 0
                fi
            fi
        fi
        sleep 2
    done
    klog "wall clock sync skipped (offline)"
}

touch /tmp/gpu-hub-active
sync_clock &

# 2. Launch Web Remote HTTP server on :8080
if [ -x /usr/bin/mainline-webd ]; then
    /usr/bin/mainline-webd 8080 >/tmp/webd.log 2>&1 &
    WEBD_PID=$!
    klog "mainline-webd started on :8080 (pid=$WEBD_PID)"
fi

# 3. Launch 5-Mode Interactive Mali-450 GPU Hub on /dev/fb0 + Vizio IR remote
if [ -x /usr/bin/mali450_gles_demo ]; then
    klog "starting 5-mode Mali-450 GPU Hub..."
    /usr/bin/mali450_gles_demo --hub --scene 0 >/tmp/gpu-hub.log 2>&1 || true
fi

# 4. Clean shutdown
[ -n "${WEBD_PID:-}" ] && kill "$WEBD_PID" 2>/dev/null || true
klog "GPU Hub exited cleanly"
