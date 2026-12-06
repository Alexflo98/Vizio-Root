// SPDX-License-Identifier: MIT
/*
 * Minimal static PID 1 for MG186 Mainline Linux 6.12 LTS verification (M1/M2/M3).
 *
 * Pure integer ARMv7 (no VFP/NEON or stdio printf required) so the exact same
 * binary runs identically on both VFP-less Renode cortex-a15 and real MG186
 * Cortex-A53 hardware.
 *
 * 1. Mounts /proc, /sys, /dev (devtmpfs).
 * 2. Logs uname, cmdline, /dev/dri, /sys/class/graphics, /sys/bus/usb/devices,
 *    and /sys/class/net to /dev/kmsg (Renode UART0 & DRAM ownerlog).
 * 3. If /dev/fb0..2 exist (via simpledrm on real TV), draws a 1080p
 *    Midnight-Aurora dashboard with live kernel dmesg highlights (xhci, usb,
 *    mt76, simpledrm, lima, errors) + USB/net device lists in crisp 16x16 font.
 * 4. Re-renders after 3 seconds so async USB enumeration shows up live on screen.
 * 5. Never feeds the PDWNC hardware watchdog, guaranteeing clean 45s return to stock.
 */

#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "../owner-interactive/font8x16.h"

static int kmsg_fd = -1;
static char klog_buf[32768];
static char screen_lines[38][104];
static int screen_nlines = 0;

static void log_raw(const char *buf, size_t len)
{
	if (write(STDOUT_FILENO, buf, len) < 0) {
		/* best effort */
	}
	if (kmsg_fd >= 0 && write(kmsg_fd, buf, len) < 0) {
		/* best effort */
	}
}

static void log_str(const char *s)
{
	log_raw(s, strlen(s));
}

static void append_str(char *dst, size_t cap, size_t *pos, const char *s)
{
	while (*s && *pos + 1 < cap)
		dst[(*pos)++] = *s++;
	dst[*pos] = '\0';
}

static void append_u32(char *dst, size_t cap, size_t *pos, uint32_t v)
{
	char tmp[16];
	int n = 0;

	if (v == 0) {
		append_str(dst, cap, pos, "0");
		return;
	}
	while (v > 0 && n < 15) {
		tmp[n++] = (char)('0' + (v % 10U));
		v /= 10U;
	}
	while (n > 0 && *pos + 1 < cap)
		dst[(*pos)++] = tmp[--n];
	dst[*pos] = '\0';
}

static void add_screen_line(const char *s)
{
	size_t i = 0;
	if (screen_nlines >= 38)
		return;
	while (s[i] && s[i] != '\n' && s[i] != '\r' && i < 103) {
		char c = s[i];
		screen_lines[screen_nlines][i] = (c >= 32 && c <= 126) ? c : ' ';
		++i;
	}
	screen_lines[screen_nlines][i] = '\0';
	screen_nlines++;
}

static int has_substr_ci(const char *hay, const char *ndl)
{
	size_t i, j;
	for (i = 0; hay[i]; ++i) {
		for (j = 0; ndl[j]; ++j) {
			char a = hay[i + j];
			char b = ndl[j];
			if (!a)
				return 0;
			if (a >= 'A' && a <= 'Z') a += 32;
			if (b >= 'A' && b <= 'Z') b += 32;
			if (a != b)
				break;
		}
		if (!ndl[j])
			return 1;
	}
	return 0;
}

static void dump_file(const char *label, const char *path)
{
	char buf[512];
	char line[640];
	size_t pos = 0;
	int fd = open(path, O_RDONLY);
	ssize_t n;

	append_str(line, sizeof(line), &pos, "[init-6x] ");
	append_str(line, sizeof(line), &pos, label);
	if (fd < 0) {
		append_str(line, sizeof(line), &pos, ": unavailable\n");
		log_raw(line, pos);
		return;
	}
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n < 0)
		return;
	buf[n] = '\0';
	append_str(line, sizeof(line), &pos, ": ");
	append_str(line, sizeof(line), &pos, buf);
	if (pos == 0 || line[pos - 1] != '\n')
		append_str(line, sizeof(line), &pos, "\n");
	log_raw(line, pos);
}

static void list_dir(const char *label, const char *path, int to_screen)
{
	DIR *d = opendir(path);
	struct dirent *e;
	char line[384];
	size_t pos = 0;

	append_str(line, sizeof(line), &pos, "[init-6x] ");
	append_str(line, sizeof(line), &pos, label);
	if (!d) {
		append_str(line, sizeof(line), &pos, ": none\n");
		log_raw(line, pos);
		if (to_screen) add_screen_line(line);
		return;
	}
	append_str(line, sizeof(line), &pos, ":");
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.')
			continue;
		append_str(line, sizeof(line), &pos, " ");
		append_str(line, sizeof(line), &pos, e->d_name);
	}
	closedir(d);
	append_str(line, sizeof(line), &pos, "\n");
	log_raw(line, pos);
	if (to_screen) add_screen_line(line);
}

static void collect_dmesg_highlights(void)
{
	int n = klogctl(3 /* SYSLOG_ACTION_READ_ALL */, klog_buf, sizeof(klog_buf) - 1);
	char *p;
	if (n <= 0)
		return;
	klog_buf[n] = '\0';
	p = klog_buf;
	while (*p && screen_nlines < 36) {
		char *nl = strchr(p, '\n');
		if (nl)
			*nl = '\0';
		if (has_substr_ci(p, "linux version") ||
		    has_substr_ci(p, "arch_timer") ||
		    has_substr_ci(p, "simpledrm") ||
		    has_substr_ci(p, "simple-framebuffer") ||
		    has_substr_ci(p, "xhci") ||
		    has_substr_ci(p, "new high-speed") ||
		    has_substr_ci(p, "new super") ||
		    has_substr_ci(p, "0e8d") ||
		    has_substr_ci(p, "7612") ||
		    has_substr_ci(p, "mt76") ||
		    has_substr_ci(p, "wlan") ||
		    has_substr_ci(p, "lima") ||
		    has_substr_ci(p, "mg186_bootlog") ||
		    has_substr_ci(p, "failed") ||
		    has_substr_ci(p, "error")) {
			/* Strip leading <N> syslog prefix if present */
			const char *s = p;
			if (s[0] == '<') {
				const char *gt = strchr(s, '>');
				if (gt) s = gt + 1;
			}
			add_screen_line(s);
		}
		if (!nl)
			break;
		p = nl + 1;
	}
}

static void draw_text_2x(uint32_t *fb, uint32_t stride_px, uint32_t w, uint32_t h,
			 uint32_t x0, uint32_t y0, const char *s, uint32_t color)
{
	uint32_t cx = x0;
	while (*s && cx + 16 <= w) {
		unsigned char c = (unsigned char)*s++;
		if (c >= 32 && c <= 126) {
			const uint8_t *glyph = owner_font8x8[c - 32];
			uint32_t gy, gx;
			for (gy = 0; gy < 8; ++gy) {
				uint8_t rowbits = glyph[gy];
				uint32_t py = y0 + gy * 2;
				if (py + 1 >= h) break;
				for (gx = 0; gx < 8; ++gx) {
					if (rowbits & (0x80U >> gx)) {
						uint32_t px = cx + gx * 2;
						fb[py * stride_px + px] = color;
						fb[py * stride_px + px + 1] = color;
						fb[(py + 1) * stride_px + px] = color;
						fb[(py + 1) * stride_px + px + 1] = color;
					}
				}
			}
		}
		cx += 16;
	}
}

static void draw_mainline_banner_fb(const char *devpath)
{
	struct fb_var_screeninfo vinfo;
	struct fb_fix_screeninfo finfo;
	char line[256];
	size_t pos = 0;
	int fd = open(devpath, O_RDWR);
	uint32_t *fb;
	size_t map_len;
	uint32_t x, y, w, h, stride_px;
	int i;
	static const uint32_t bars[8] = {
		0xff00e5ffU, 0xff22c55eU, 0xfffacc15U, 0xfff97316U,
		0xffef4444U, 0xffec4899U, 0xff8b5cf6U, 0xffffffffU,
	};

	if (fd < 0)
		return;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) != 0 ||
	    ioctl(fd, FBIOGET_FSCREENINFO, &finfo) != 0) {
		close(fd);
		return;
	}

	append_str(line, sizeof(line), &pos, "[init-6x] ");
	append_str(line, sizeof(line), &pos, devpath);
	append_str(line, sizeof(line), &pos, " active: ");
	append_u32(line, sizeof(line), &pos, vinfo.xres);
	append_str(line, sizeof(line), &pos, "x");
	append_u32(line, sizeof(line), &pos, vinfo.yres);
	append_str(line, sizeof(line), &pos, " bpp=");
	append_u32(line, sizeof(line), &pos, vinfo.bits_per_pixel);
	append_str(line, sizeof(line), &pos, " stride=");
	append_u32(line, sizeof(line), &pos, finfo.line_length);
	append_str(line, sizeof(line), &pos, "\n");
	log_raw(line, pos);

	if (vinfo.bits_per_pixel != 32 || finfo.smem_len < 1920U * 1080U * 4U) {
		close(fd);
		return;
	}

	map_len = finfo.smem_len;
	fb = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb == MAP_FAILED) {
		close(fd);
		return;
	}

	w = vinfo.xres;
	h = vinfo.yres;
	stride_px = finfo.line_length / 4U;

	/* Midnight-Aurora vertical gradient backdrop */
	for (y = 0; y < h; ++y) {
		uint32_t r = 6U + (y * 16U) / h;
		uint32_t g = 14U + (y * 34U) / h;
		uint32_t b = 32U + (y * 56U) / h;
		uint32_t px = 0xff000000U | (r << 16) | (g << 8) | b;
		uint32_t *row = fb + y * stride_px;
		for (x = 0; x < w; ++x)
			row[x] = px;
	}

	/* Overscan-safe neon border (80px sides, 52px top/bottom) */
	for (y = 52; y < h - 52; ++y) {
		uint32_t *row = fb + y * stride_px;
		for (x = 80; x < w - 80; ++x) {
			if (y < 58 || y >= h - 58 || x < 86 || x >= w - 86)
				row[x] = 0xff38bdf8U;
		}
	}

	/* Vivid 8-bar accent strip under header */
	for (y = 112; y < 124; ++y) {
		uint32_t *row = fb + y * stride_px;
		for (x = 104; x < w - 104; ++x) {
			uint32_t idx = ((x - 104U) * 8U) / (w - 208U);
			if (idx > 7U) idx = 7U;
			row[x] = bars[idx];
		}
	}

	/* Title + live dmesg / USB / Wi-Fi lines in crisp 16x16 text */
	draw_text_2x(fb, stride_px, w, h, 104, 78,
		     "MAINLINE LINUX 6.12 LTS  |  VIZIO V505-G9 (MG186)  |  SIMPLEDRM",
		     0xff38bdf8U);
	for (i = 0; i < screen_nlines; ++i) {
		uint32_t col = 0xffe2e8f0U;
		if (has_substr_ci(screen_lines[i], "xhci") ||
		    has_substr_ci(screen_lines[i], "mt76") ||
		    has_substr_ci(screen_lines[i], "0e8d"))
			col = 0xff4ade80U;
		else if (has_substr_ci(screen_lines[i], "err") ||
			 has_substr_ci(screen_lines[i], "fail"))
			col = 0xfff87171U;
		draw_text_2x(fb, stride_px, w, h, 104, 144U + (uint32_t)i * 22U,
			     screen_lines[i], col);
	}

	msync(fb, map_len, MS_SYNC);
	munmap(fb, map_len);
	close(fd);
	log_str("[init-6x] Drew 1080p Mainline 6.x simpledrm dashboard on fb!\n");
}

static void refresh_screen(const struct utsname *uts)
{
	char line[256];
	size_t pos = 0;

	if (access("/tmp/gpu-hub-active", F_OK) == 0)
		return;

	screen_nlines = 0;
	append_str(line, sizeof(line), &pos, "UNAME: ");
	append_str(line, sizeof(line), &pos, uts->sysname);
	append_str(line, sizeof(line), &pos, " ");
	append_str(line, sizeof(line), &pos, uts->release);
	append_str(line, sizeof(line), &pos, " ");
	append_str(line, sizeof(line), &pos, uts->machine);
	add_screen_line(line);

	list_dir("/dev/dri", "/dev/dri", 1);
	list_dir("/sys/bus/usb/devices", "/sys/bus/usb/devices", 1);
	list_dir("/sys/class/net", "/sys/class/net", 1);
	add_screen_line("--- KERNEL DMESG HIGHLIGHTS ---");
	collect_dmesg_highlights();

	draw_mainline_banner_fb("/dev/fb0");
	draw_mainline_banner_fb("/dev/fb1");
	draw_mainline_banner_fb("/dev/fb2");
}

int main(void)
{
	struct utsname uts;
	char line[320];
	size_t pos = 0;

	mkdir("/proc", 0755);
	mkdir("/sys", 0755);
	mkdir("/dev", 0755);
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);

	kmsg_fd = open("/dev/kmsg", O_WRONLY);

	/* Switch tty0 to KD_GRAPHICS so fbcon doesn't paint over the 1080p dashboard */
	{
		int ttyfd = open("/dev/tty0", O_RDWR);
		if (ttyfd >= 0) {
			ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
			close(ttyfd);
		}
	}

	if (uname(&uts) == 0) {
		append_str(line, sizeof(line), &pos, "[init-6x] uname: ");
		append_str(line, sizeof(line), &pos, uts.sysname);
		append_str(line, sizeof(line), &pos, " ");
		append_str(line, sizeof(line), &pos, uts.release);
		append_str(line, sizeof(line), &pos, " ");
		append_str(line, sizeof(line), &pos, uts.machine);
		append_str(line, sizeof(line), &pos, "\n");
		log_raw(line, pos);
	}

	dump_file("cmdline", "/proc/cmdline");
	dump_file("cpus_online", "/sys/devices/system/cpu/online");
	dump_file("backlight_pwm", "/sys/module/mg186_earlycon/parameters/backlight");
	dump_file("clockevent0", "/sys/devices/system/clockevents/clockevent0/current_device");
	list_dir("/sys/class/graphics", "/sys/class/graphics", 0);

	refresh_screen(&uts);
	log_str("MG186_MAINLINE_6X_CHECK: PASS (PID 1 reached)\n");
	sync();

	/* Optional live network + key-only SSH bring-up script (present only in
	 * owner-local live-SSH initramfs; omitted from Renode CI builds). Launch
	 * immediately so Wi-Fi/Dropbear come up in parallel with screen refresh. */
	if (access("/etc/mainline-net.sh", X_OK) == 0) {
		pid_t pid = fork();
		if (pid == 0) {
			char *argv[] = { "/bin/sh", "/etc/mainline-net.sh", NULL };
			char *envp[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", "HOME=/root", "TERM=linux", NULL };
			execve("/bin/sh", argv, envp);
			_exit(127);
		}
	}

	/* Re-capture after 3s so async USB/Wi-Fi enumeration appears live on screen! */
	sleep(3);
	dump_file("interrupts_3s", "/proc/interrupts");
	refresh_screen(&uts);

	sleep(8);
	refresh_screen(&uts);

	/* Never feed WDT during unattended verification; 45s auto-recovery. */
	for (;;)
		sleep(60);

	return 0;
}
