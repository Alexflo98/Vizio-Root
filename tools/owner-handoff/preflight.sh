#!/bin/sh
# preflight.sh — read-only go/no-go check for the warm handoff (MG186 / V505-G9).
#
# Runs ON THE TV. Reads only: /proc, /sys, module metadata. Writes nothing, loads
# nothing, changes nothing. Answers the open questions in
# docs/mg186-path-a-warm-handoff-design.md without building or loading owner_handoff.ko.
#
# Usage, from the Mac (TV up, owner SSH):
#   ssh -i ~/.ssh/owner_tv root@<TV_IP> 'sh -s' < tools/owner-handoff/preflight.sh
# or copy it over and run `sh preflight.sh`.

say() { printf '%s\n' "$*"; }
hr()  { say "------------------------------------------------------------"; }

hr; say "KERNEL"; hr
uname -a
say "cmdline: $(cat /proc/cmdline 2>/dev/null)"

hr; say "MMU-OFF PRIMITIVES (need soft_restart, OR setup_mm_for_reboot + cpu_reset)"; hr
for s in soft_restart __soft_restart setup_mm_for_reboot cpu_reset flush_cache_all \
         disable_nonboot_cpus cpu_down kallsyms_lookup_name __cpu_disable; do
	if grep -qwE "$s" /proc/kallsyms 2>/dev/null; then
		say "  present : $s"
	else
		say "  MISSING : $s"
	fi
done
say "(route = soft_restart if present, else setup_mm_for_reboot+cpu_reset; kallsyms_lookup_name needed to resolve)"

hr; say "CPUS (all secondaries must be offline-able)"; hr
say "online cpus : $(cat /sys/devices/system/cpu/online 2>/dev/null)"
say "count       : $(grep -c ^processor /proc/cpuinfo 2>/dev/null)"
for c in /sys/devices/system/cpu/cpu[1-9]*/online; do
	[ -f "$c" ] && say "  $c = $(cat "$c") (hotpluggable)"
done

hr; say "MEMORY (need ~4 MB contiguous: alloc_pages order-10)"; hr
grep -E "MemTotal|MemFree|CmaTotal|CmaFree" /proc/meminfo 2>/dev/null
say "largest free block (order list, right-most columns = high order):"
head -1 /proc/buddyinfo 2>/dev/null
cat /proc/buddyinfo 2>/dev/null

hr; say "MODULE LOADING"; hr
say "modules_disabled : $(cat /proc/sys/kernel/modules_disabled 2>/dev/null)"
say "module sig enforce: $(cat /sys/module/module/parameters/sig_enforce 2>/dev/null || echo 'n/a')"
say "kptr_restrict    : $(cat /proc/sys/kernel/kptr_restrict 2>/dev/null)"
M=$(find /lib/modules -name '*.ko' 2>/dev/null | head -1)
if [ -n "$M" ]; then
	say "sample module    : $M"
	say "vermagic         : $(strings "$M" 2>/dev/null | grep -m1 vermagic)"
fi
[ -d "/lib/modules/$(uname -r)/build" ] && say "native build tree: present" || say "native build tree: absent (cross-build the .ko)"

hr; say "OWNER IMAGE (zImage with appended DTB, sha256 ea3f2d6c...)"; hr
for p in /lib/owner/zImage-with-stock-dtb /data/owner/zImage-with-stock-dtb ./zImage-with-stock-dtb; do
	[ -f "$p" ] && { say "  found: $p ($(wc -c < "$p") bytes)"; HAVE_IMG=1; }
done
[ -z "$HAVE_IMG" ] && say "  not staged yet — copy the owner zImage to the TV before arm=1"

hr; say "SUMMARY"; hr
HAVE_SR=$(grep -qwE soft_restart /proc/kallsyms 2>/dev/null && echo yes || echo no)
HAVE_CR=$(grep -qwE cpu_reset /proc/kallsyms 2>/dev/null && grep -qwE setup_mm_for_reboot /proc/kallsyms 2>/dev/null && echo yes || echo no)
HAVE_KL=$(grep -qwE kallsyms_lookup_name /proc/kallsyms 2>/dev/null && echo yes || echo no)
say "MMU-off route available : soft_restart=$HAVE_SR  cpu_reset-path=$HAVE_CR  resolver(kallsyms_lookup_name)=$HAVE_KL"
say "If a route and the resolver are present, memory shows an order-10 block free, and"
say "modules load unsigned, the arm=0 dry run is the next step. Nothing above wrote anything."
