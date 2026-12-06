// SPDX-License-Identifier: MIT
/*
 * MG186 Mainline Linux 6.12 GPU Hub UI, Hardware Backlight PWM, Telemetry & IPC.
 * Renders Mode 3 (Hardware-Dimmed Bedroom Night Clock) and Mode 4 (Live Mainline
 * 6.12 System Telemetry HUD) directly into a 960x540 BGRA canvas (NEON 2x-scaled
 * to 1920x1080 /dev/fb0 with zero flicker) and handles /tmp/m612-cmd + JSON state.
 */
#ifndef M612_HUB_UI_H
#define M612_HUB_UI_H

#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define M612_BL_PATH      "/sys/module/mg186_earlycon/parameters/backlight"
#define M612_PINGS_PATH   "/sys/module/mg186_earlycon/parameters/pings"
#define M612_CMD_PATH     "/tmp/m612-cmd"
#define M612_STATE_PATH   "/tmp/m612-state.json"
#define M612_REBOOT_FLAG  "/tmp/m612-reboot"
#define M612_BL_MIN       25
#define M612_BL_MAX       1025
#define M612_BL_NIGHT     70

static const char *m612_mode_name(int mode)
{
	switch (mode) {
	case 0: return "Crystal Core 3D";
	case 1: return "Exoplanet Rings 3D";
	case 2: return "12-Cube Stress Lattice";
	case 3: return "Night Clock (Dimmed)";
	case 4: return "System Telemetry HUD";
	default: return "Unknown";
	}
}

/* ---------------- Hardware LED Backlight PWM (0xf0029100/0xf0029110) ---------------- */

static int m612_read_backlight(void)
{
	FILE *f = fopen(M612_BL_PATH, "r");
	if (!f)
		return 512;
	unsigned int duty = 512;
	if (fscanf(f, "%u", &duty) != 1)
		duty = 512;
	fclose(f);
	if (duty > M612_BL_MAX)
		duty = M612_BL_MAX;
	return (int)duty;
}

static int m612_write_backlight(int duty)
{
	if (duty < M612_BL_MIN)
		duty = M612_BL_MIN;
	if (duty > M612_BL_MAX)
		duty = M612_BL_MAX;
	FILE *f = fopen(M612_BL_PATH, "w");
	if (!f)
		return -1;
	fprintf(f, "%d\n", duty);
	fclose(f);
	return duty;
}

/* ---------------- System Telemetry Snapshot ---------------- */

struct m612_telemetry {
	double uptime_s;
	char loadavg[32];
	char cpu_online[16];
	char kernel[65];
	char ip[40];
	char eth_state[16];
	char clock_hms[16];
	char date_str[32];
	unsigned long mem_total_mb;
	unsigned long mem_used_mb;
	unsigned long usb_free_mb;
	unsigned long usb_total_mb;
	unsigned long mali_gp_irqs;
	unsigned long mali_pp_irqs;
	unsigned long wdt_pings;
	int backlight;
};

static void m612_read_line(const char *path, char *out, size_t sz, const char *fallback)
{
	FILE *f = fopen(path, "r");
	if (!f) {
		snprintf(out, sz, "%s", fallback);
		return;
	}
	if (!fgets(out, (int)sz, f)) {
		snprintf(out, sz, "%s", fallback);
		fclose(f);
		return;
	}
	fclose(f);
	size_t l = strlen(out);
	while (l > 0 && (out[l - 1] == '\n' || out[l - 1] == '\r'))
		out[--l] = '\0';
}

static void m612_collect_telemetry(struct m612_telemetry *t)
{
	memset(t, 0, sizeof(*t));
	t->backlight = m612_read_backlight();

	struct utsname uts;
	if (uname(&uts) == 0)
		snprintf(t->kernel, sizeof(t->kernel), "%s", uts.release);
	else
		snprintf(t->kernel, sizeof(t->kernel), "6.12-lts");

	m612_read_line("/sys/devices/system/cpu/online", t->cpu_online, sizeof(t->cpu_online), "0-3");
	m612_read_line("/sys/class/net/eth0/operstate", t->eth_state, sizeof(t->eth_state), "down");

	FILE *f = fopen("/proc/uptime", "r");
	if (f) {
		if (fscanf(f, "%lf", &t->uptime_s) != 1)
			t->uptime_s = 0.0;
		fclose(f);
	}

	f = fopen("/proc/loadavg", "r");
	if (f) {
		float l1 = 0, l5 = 0, l15 = 0;
		if (fscanf(f, "%f %f %f", &l1, &l5, &l15) == 3)
			snprintf(t->loadavg, sizeof(t->loadavg), "%.2f %.2f %.2f", l1, l5, l15);
		else
			snprintf(t->loadavg, sizeof(t->loadavg), "0.00");
		fclose(f);
	} else {
		snprintf(t->loadavg, sizeof(t->loadavg), "n/a");
	}

	f = fopen("/proc/meminfo", "r");
	if (f) {
		unsigned long total_kb = 0, avail_kb = 0, free_kb = 0;
		char line[128];
		while (fgets(line, sizeof(line), f)) {
			unsigned long v = 0;
			if (sscanf(line, "MemTotal: %lu kB", &v) == 1) total_kb = v;
			else if (sscanf(line, "MemAvailable: %lu kB", &v) == 1) avail_kb = v;
			else if (sscanf(line, "MemFree: %lu kB", &v) == 1) free_kb = v;
		}
		fclose(f);
		if (avail_kb == 0)
			avail_kb = free_kb;
		t->mem_total_mb = total_kb / 1024UL;
		t->mem_used_mb = (total_kb > avail_kb) ? ((total_kb - avail_kb) / 1024UL) : 0;
	}

	f = fopen("/proc/interrupts", "r");
	if (f) {
		char line[256];
		while (fgets(line, sizeof(line), f)) {
			if (!strstr(line, "gp") && !strstr(line, "pp_bcast"))
				continue;
			char *colon = strchr(line, ':');
			if (!colon)
				continue;
			unsigned long sum = 0;
			const char *p = colon + 1;
			for (int c = 0; c < 4; ++c) {
				while (*p == ' ' || *p == '\t') ++p;
				if (!isdigit((unsigned char)*p)) break;
				sum += strtoul(p, (char **)&p, 10);
			}
			if (strstr(line, "pp_bcast"))
				t->mali_pp_irqs = sum;
			else if (strstr(line, "gp") && strstr(line, "lima") == NULL && strstr(line, "GIC"))
				t->mali_gp_irqs = sum;
			else if (strstr(line, " gp"))
				t->mali_gp_irqs = sum;
		}
		fclose(f);
	}

	f = fopen(M612_PINGS_PATH, "r");
	if (f) {
		if (fscanf(f, "%lu", &t->wdt_pings) != 1)
			t->wdt_pings = 0;
		fclose(f);
	}

	struct statvfs sv;
	if ((statvfs("/mnt/usb", &sv) == 0 || statvfs("/", &sv) == 0) && sv.f_blocks > 0) {
		unsigned long long bs = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
		t->usb_total_mb = (unsigned long)((sv.f_blocks * bs) / (1024ULL * 1024ULL));
		t->usb_free_mb = (unsigned long)((sv.f_bavail * bs) / (1024ULL * 1024ULL));
	}

	snprintf(t->ip, sizeof(t->ip), "offline");
	struct ifaddrs *ifa = NULL;
	if (getifaddrs(&ifa) == 0) {
		for (struct ifaddrs *p = ifa; p; p = p->ifa_next) {
			if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET)
				continue;
			if (strcmp(p->ifa_name, "lo") == 0)
				continue;
			struct sockaddr_in *sin = (struct sockaddr_in *)p->ifa_addr;
			inet_ntop(AF_INET, &sin->sin_addr, t->ip, sizeof(t->ip));
			if (strcmp(p->ifa_name, "wlan0") == 0)
				break;
		}
		freeifaddrs(ifa);
	}

	time_t now = time(NULL);
	struct tm tm_now;
	localtime_r(&now, &tm_now);
	strftime(t->clock_hms, sizeof(t->clock_hms), "%H:%M:%S", &tm_now);
	strftime(t->date_str, sizeof(t->date_str), "%a %b %d, %Y", &tm_now);
}

static void m612_write_state_json(const struct m612_telemetry *t, int mode,
				  double fps, int paused, float speed,
				  const char *renderer)
{
	char tmp[128];
	snprintf(tmp, sizeof(tmp), "%s.tmp", M612_STATE_PATH);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;
	int pct = (t->backlight * 100 + M612_BL_MAX / 2) / M612_BL_MAX;
	fprintf(f,
		"{\n"
		"  \"mode\": %d,\n"
		"  \"mode_name\": \"%s\",\n"
		"  \"fps\": %.2f,\n"
		"  \"paused\": %s,\n"
		"  \"speed\": %.2f,\n"
		"  \"backlight\": %d,\n"
		"  \"backlight_pct\": %d,\n"
		"  \"uptime_s\": %.1f,\n"
		"  \"loadavg\": \"%s\",\n"
		"  \"cpu_online\": \"%s\",\n"
		"  \"kernel\": \"%s\",\n"
		"  \"renderer\": \"%s\",\n"
		"  \"mem_used_mb\": %lu,\n"
		"  \"mem_total_mb\": %lu,\n"
		"  \"usb_free_mb\": %lu,\n"
		"  \"usb_total_mb\": %lu,\n"
		"  \"mali_gp_irqs\": %lu,\n"
		"  \"mali_pp_irqs\": %lu,\n"
		"  \"wdt_pings\": %lu,\n"
		"  \"ip\": \"%s\",\n"
		"  \"eth_state\": \"%s\",\n"
		"  \"clock\": \"%s\",\n"
		"  \"date\": \"%s\"\n"
		"}\n",
		mode, m612_mode_name(mode), fps, paused ? "true" : "false", speed,
		t->backlight, pct, t->uptime_s, t->loadavg, t->cpu_online, t->kernel,
		renderer ? renderer : "Mali450",
		t->mem_used_mb, t->mem_total_mb, t->usb_free_mb, t->usb_total_mb,
		t->mali_gp_irqs, t->mali_pp_irqs, t->wdt_pings,
		t->ip, t->eth_state, t->clock_hms, t->date_str);
	fclose(f);
	rename(tmp, M612_STATE_PATH);
}

/* ---------------- Compact 5x7 Pixel Font + Canvas Drawing ---------------- */

static void m612_fill_rect(uint32_t *buf, int w, int h, int x, int y,
			   int rw, int rh, uint32_t bgra)
{
	int x0 = x < 0 ? 0 : x;
	int y0 = y < 0 ? 0 : y;
	int x1 = x + rw > w ? w : x + rw;
	int y1 = y + rh > h ? h : y + rh;
	for (int yy = y0; yy < y1; ++yy) {
		uint32_t *row = buf + (size_t)yy * (size_t)w;
		for (int xx = x0; xx < x1; ++xx)
			row[xx] = bgra;
	}
}

static void m612_draw_box(uint32_t *buf, int w, int h, int x, int y,
			  int rw, int rh, uint32_t fill, uint32_t border)
{
	m612_fill_rect(buf, w, h, x, y, rw, rh, fill);
	m612_fill_rect(buf, w, h, x, y, rw, 2, border);
	m612_fill_rect(buf, w, h, x, y + rh - 2, rw, 2, border);
	m612_fill_rect(buf, w, h, x, y, 2, rh, border);
	m612_fill_rect(buf, w, h, x + rw - 2, y, 2, rh, border);
}

static const uint8_t *m612_glyph5x7(char c)
{
	static const uint8_t blank[7] = { 0, 0, 0, 0, 0, 0, 0 };
	static const uint8_t digits[10][7] = {
		{ 0x0e,0x11,0x13,0x15,0x19,0x11,0x0e }, /* 0 */
		{ 0x04,0x0c,0x04,0x04,0x04,0x04,0x0e }, /* 1 */
		{ 0x0e,0x11,0x01,0x02,0x04,0x08,0x1f }, /* 2 */
		{ 0x1f,0x02,0x04,0x02,0x01,0x11,0x0e }, /* 3 */
		{ 0x02,0x06,0x0a,0x12,0x1f,0x02,0x02 }, /* 4 */
		{ 0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e }, /* 5 */
		{ 0x06,0x08,0x10,0x1e,0x11,0x11,0x0e }, /* 6 */
		{ 0x1f,0x01,0x02,0x04,0x08,0x08,0x08 }, /* 7 */
		{ 0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e }, /* 8 */
		{ 0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c }, /* 9 */
	};
	static const uint8_t upper[26][7] = {
		{ 0x0e,0x11,0x11,0x1f,0x11,0x11,0x11 }, /* A */
		{ 0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e }, /* B */
		{ 0x0e,0x11,0x10,0x10,0x10,0x11,0x0e }, /* C */
		{ 0x1c,0x12,0x11,0x11,0x11,0x12,0x1c }, /* D */
		{ 0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f }, /* E */
		{ 0x1f,0x10,0x10,0x1e,0x10,0x10,0x10 }, /* F */
		{ 0x0e,0x11,0x10,0x17,0x11,0x11,0x0f }, /* G */
		{ 0x11,0x11,0x11,0x1f,0x11,0x11,0x11 }, /* H */
		{ 0x0e,0x04,0x04,0x04,0x04,0x04,0x0e }, /* I */
		{ 0x07,0x02,0x02,0x02,0x02,0x12,0x0c }, /* J */
		{ 0x11,0x12,0x14,0x18,0x14,0x12,0x11 }, /* K */
		{ 0x10,0x10,0x10,0x10,0x10,0x10,0x1f }, /* L */
		{ 0x11,0x1b,0x15,0x15,0x11,0x11,0x11 }, /* M */
		{ 0x11,0x19,0x15,0x13,0x11,0x11,0x11 }, /* N */
		{ 0x0e,0x11,0x11,0x11,0x11,0x11,0x0e }, /* O */
		{ 0x1e,0x11,0x11,0x1e,0x10,0x10,0x10 }, /* P */
		{ 0x0e,0x11,0x11,0x11,0x15,0x12,0x0d }, /* Q */
		{ 0x1e,0x11,0x11,0x1e,0x14,0x12,0x11 }, /* R */
		{ 0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e }, /* S */
		{ 0x1f,0x04,0x04,0x04,0x04,0x04,0x04 }, /* T */
		{ 0x11,0x11,0x11,0x11,0x11,0x11,0x0e }, /* U */
		{ 0x11,0x11,0x11,0x11,0x11,0x0a,0x04 }, /* V */
		{ 0x11,0x11,0x11,0x15,0x15,0x15,0x0a }, /* W */
		{ 0x11,0x11,0x0a,0x04,0x0a,0x11,0x11 }, /* X */
		{ 0x11,0x11,0x0a,0x04,0x04,0x04,0x04 }, /* Y */
		{ 0x1f,0x01,0x02,0x04,0x08,0x10,0x1f }, /* Z */
	};
	static const uint8_t colon[7] = { 0x00,0x04,0x04,0x00,0x04,0x04,0x00 };
	static const uint8_t dot[7]   = { 0x00,0x00,0x00,0x00,0x00,0x06,0x06 };
	static const uint8_t comma[7] = { 0x00,0x00,0x00,0x00,0x00,0x04,0x08 };
	static const uint8_t dash[7]  = { 0x00,0x00,0x00,0x1f,0x00,0x00,0x00 };
	static const uint8_t slash[7] = { 0x01,0x01,0x02,0x04,0x08,0x10,0x10 };
	static const uint8_t pct[7]   = { 0x18,0x19,0x02,0x04,0x08,0x13,0x03 };
	static const uint8_t lparen[7]= { 0x02,0x04,0x08,0x08,0x08,0x04,0x02 };
	static const uint8_t rparen[7]= { 0x08,0x04,0x02,0x02,0x02,0x04,0x08 };
	static const uint8_t lbrack[7]= { 0x0e,0x08,0x08,0x08,0x08,0x08,0x0e };
	static const uint8_t rbrack[7]= { 0x0e,0x02,0x02,0x02,0x02,0x02,0x0e };
	static const uint8_t pipe_c[7]= { 0x04,0x04,0x04,0x04,0x04,0x04,0x04 };
	static const uint8_t plus_c[7]= { 0x00,0x04,0x04,0x1f,0x04,0x04,0x00 };
	static const uint8_t eq_c[7]  = { 0x00,0x00,0x1f,0x00,0x1f,0x00,0x00 };
	static const uint8_t und_c[7] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x1f };
	static const uint8_t amp_c[7] = { 0x0c,0x12,0x14,0x08,0x15,0x12,0x0d };

	if (c >= '0' && c <= '9') return digits[c - '0'];
	if (c >= 'A' && c <= 'Z') return upper[c - 'A'];
	if (c >= 'a' && c <= 'z') return upper[c - 'a'];
	switch (c) {
	case ':': return colon;
	case '.': return dot;
	case ',': return comma;
	case '-': return dash;
	case '/': return slash;
	case '%': return pct;
	case '(': return lparen;
	case ')': return rparen;
	case '[': return lbrack;
	case ']': return rbrack;
	case '|': return pipe_c;
	case '+': return plus_c;
	case '=': return eq_c;
	case '_': return und_c;
	case '&': return amp_c;
	default: return blank;
	}
}

static void m612_draw_text(uint32_t *buf, int w, int h, int x, int y,
			   int scale, const char *s, uint32_t bgra)
{
	for (; *s; ++s, x += 6 * scale) {
		const uint8_t *g = m612_glyph5x7(*s);
		for (int row = 0; row < 7; ++row) {
			uint8_t bits = g[row];
			for (int col = 0; col < 5; ++col) {
				if (bits & (0x10U >> col))
					m612_fill_rect(buf, w, h,
						       x + col * scale,
						       y + row * scale,
						       scale, scale, bgra);
			}
		}
	}
}

/* Crisp vector 7-segment digit for the Bedroom Night Clock (Mode 3) */
static void m612_draw_7seg(uint32_t *buf, int w, int h, int x, int y,
			   int dw, int dh, int thick, int digit, uint32_t col, uint32_t dim)
{
	/* Segments: 0=top, 1=tr, 2=br, 3=bot, 4=bl, 5=tl, 6=mid */
	static const uint8_t mask[10] = {
		0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f
	};
	uint8_t m = (digit >= 0 && digit <= 9) ? mask[digit] : 0;
	int half = dh / 2;
	int pad = thick / 3 + 2;

	m612_fill_rect(buf, w, h, x + pad, y, dw - 2 * pad, thick, (m & 0x01) ? col : dim);
	m612_fill_rect(buf, w, h, x + dw - thick, y + pad, thick, half - pad - thick / 2, (m & 0x02) ? col : dim);
	m612_fill_rect(buf, w, h, x + dw - thick, y + half + thick / 2, thick, half - pad - thick / 2, (m & 0x04) ? col : dim);
	m612_fill_rect(buf, w, h, x + pad, y + dh - thick, dw - 2 * pad, thick, (m & 0x08) ? col : dim);
	m612_fill_rect(buf, w, h, x, y + half + thick / 2, thick, half - pad - thick / 2, (m & 0x10) ? col : dim);
	m612_fill_rect(buf, w, h, x, y + pad, thick, half - pad - thick / 2, (m & 0x20) ? col : dim);
	m612_fill_rect(buf, w, h, x + pad, y + half - thick / 2, dw - 2 * pad, thick, (m & 0x40) ? col : dim);
}

/* ---------------- Mode 3: Hardware-Dimmed Bedroom Night Clock ---------------- */

static void m612_render_night_clock(uint32_t *canvas, int w, int h,
				    const struct m612_telemetry *t, double phase)
{
	/* Deep midnight background with ultra-subtle radial warmth to prevent burn-in */
	for (int y = 0; y < h; ++y) {
		uint32_t *row = canvas + (size_t)y * (size_t)w;
		uint32_t bg = (y < 60 || y > h - 60) ? 0xff03050aU : 0xff050912U;
		for (int x = 0; x < w; ++x)
			row[x] = bg;
	}

	/* Gentle anti-burn-in slow drift (+/- 8 px) */
	int drift_x = (int)(8.0 * sin(phase * 0.08));
	int drift_y = (int)(5.0 * cos(phase * 0.06));

	/* Subtle overscan-safe top badge */
	m612_draw_text(canvas, w, h, 64 + drift_x, 42 + drift_y, 2,
		       "MAINLINE LINUX 6.12 LTS  |  NIGHT CLOCK", 0xff385e78U);

	int bl_pct = (t->backlight * 100 + M612_BL_MAX / 2) / M612_BL_MAX;
	char bl_str[48];
	snprintf(bl_str, sizeof(bl_str), "HW BACKLIGHT %d%% (PWM %d)", bl_pct, t->backlight);
	m612_draw_text(canvas, w, h, 560 + drift_x, 42 + drift_y, 2, bl_str, 0xff2d7d9aU);

	/* Huge 7-segment HH:MM + crisp seconds */
	int hh = 0, mm = 0, ss = 0;
	sscanf(t->clock_hms, "%d:%d:%d", &hh, &mm, &ss);

	uint32_t glow = 0xff38bdf8U; /* calm sky cyan */
	uint32_t dim  = 0xff0c1624U;
	int dw = 92, dh = 166, thick = 16;
	int bx = 110 + drift_x;
	int by = 158 + drift_y;

	m612_draw_7seg(canvas, w, h, bx, by, dw, dh, thick, hh / 10, glow, dim);
	m612_draw_7seg(canvas, w, h, bx + 114, by, dw, dh, thick, hh % 10, glow, dim);

	/* Breathing colon */
	uint32_t ccol = (ss & 1) ? 0xff22d3eeU : 0xff164e63U;
	m612_fill_rect(canvas, w, h, bx + 226, by + 44, 16, 16, ccol);
	m612_fill_rect(canvas, w, h, bx + 226, by + 106, 16, 16, ccol);

	m612_draw_7seg(canvas, w, h, bx + 264, by, dw, dh, thick, mm / 10, glow, dim);
	m612_draw_7seg(canvas, w, h, bx + 378, by, dw, dh, thick, mm % 10, glow, dim);

	/* Seconds in warm soft amber */
	int sdw = 56, sdh = 98, sth = 10;
	m612_draw_7seg(canvas, w, h, bx + 516, by + 68, sdw, sdh, sth, ss / 10, 0xfff59e0bU, dim);
	m612_draw_7seg(canvas, w, h, bx + 586, by + 68, sdw, sdh, sth, ss % 10, 0xfff59e0bU, dim);

	/* Date + ambient progress bar across the minute */
	m612_draw_text(canvas, w, h, 114 + drift_x, 362 + drift_y, 3, t->date_str, 0xff94a3b8U);

	int bar_w = 640;
	int fill_w = (bar_w * ss) / 59;
	m612_fill_rect(canvas, w, h, 114 + drift_x, 408 + drift_y, bar_w, 6, 0xff111c2dU);
	m612_fill_rect(canvas, w, h, 114 + drift_x, 408 + drift_y, fill_w, 6, 0xff0ea5e9U);

	char foot[128];
	snprintf(foot, sizeof(foot), "WEB: HTTP://%s:8080 | VOL+/- DIM | UP/DN MODE | EXIT STOCK",
		 t->ip);
	m612_draw_text(canvas, w, h, 48, 476, 2, foot, 0xff475569U);
}

/* ---------------- Mode 4: Mainline 6.12 Live System Telemetry HUD ---------------- */

static void m612_render_telemetry_hud(uint32_t *canvas, int w, int h,
				      const struct m612_telemetry *t,
				      const char *renderer)
{
	/* Deep navy gradient backdrop */
	for (int y = 0; y < h; ++y) {
		uint32_t *row = canvas + (size_t)y * (size_t)w;
		uint8_t r = (uint8_t)(8 + (y * 10) / h);
		uint8_t g = (uint8_t)(16 + (y * 16) / h);
		uint8_t b = (uint8_t)(34 + (y * 28) / h);
		uint32_t px = 0xff000000U | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
		for (int x = 0; x < w; ++x)
			row[x] = px;
	}

	/* Overscan-safe neon header (margins >= 44px on 960x540 -> >= 88px on 1080p) */
	m612_draw_box(canvas, w, h, 44, 28, w - 88, 52, 0xff0f1e36U, 0xff38bdf8U);
	m612_draw_text(canvas, w, h, 60, 42, 2,
		       "MAINLINE LINUX 6.12 LTS  |  VIZIO V505-G9 TELEMETRY HUD",
		       0xff38bdf8U);
	m612_draw_text(canvas, w, h, 772, 42, 2, t->clock_hms, 0xff4ade80U);

	char l1[96], l2[96], l3[96];

	/* Card 1: CPU & Kernel */
	m612_draw_box(canvas, w, h, 44, 96, 424, 118, 0xff0d1b30U, 0xff1e3a5fU);
	m612_draw_text(canvas, w, h, 60, 108, 2, "CPU & KERNEL", 0xff38bdf8U);
	snprintf(l1, sizeof(l1), "KERNEL : %s", t->kernel);
	snprintf(l2, sizeof(l2), "CPUS   : 4X CORTEX-A53 (%s)", t->cpu_online);
	int up = (int)t->uptime_s;
	snprintf(l3, sizeof(l3), "UPTIME : %02d:%02d:%02d  LOAD %.2f", up / 3600, (up / 60) % 60, up % 60, atof(t->loadavg));
	m612_draw_text(canvas, w, h, 60, 134, 2, l1, 0xffe2e8f0U);
	m612_draw_text(canvas, w, h, 60, 158, 2, l2, 0xff4ade80U);
	m612_draw_text(canvas, w, h, 60, 182, 2, l3, 0xffcbd5e1U);

	/* Card 2: ARM Mali-450 MP4 GPU */
	m612_draw_box(canvas, w, h, 492, 96, 424, 118, 0xff0d1b30U, 0xff1e3a5fU);
	m612_draw_text(canvas, w, h, 508, 108, 2, "ARM MALI-450 MP4 GPU", 0xfff59e0bU);
	snprintf(l1, sizeof(l1), "DRIVER : MESA LIMA (%s)", renderer ? renderer : "MALI450");
	snprintf(l2, sizeof(l2), "GP IRQ : %lu   PP_BCAST : %lu", t->mali_gp_irqs, t->mali_pp_irqs);
	snprintf(l3, sizeof(l3), "SCANOUT: LINEAR GBM + 4X NEON");
	m612_draw_text(canvas, w, h, 508, 134, 2, l1, 0xffe2e8f0U);
	m612_draw_text(canvas, w, h, 508, 158, 2, l2, 0xff4ade80U);
	m612_draw_text(canvas, w, h, 508, 182, 2, l3, 0xff38bdf8U);

	/* Card 3: RAM & USB Storage */
	m612_draw_box(canvas, w, h, 44, 230, 424, 118, 0xff0d1b30U, 0xff1e3a5fU);
	m612_draw_text(canvas, w, h, 60, 242, 2, "MEMORY & USB STORAGE", 0xffa78bfaU);
	snprintf(l1, sizeof(l1), "RAM    : %lu / %lu MB USED", t->mem_used_mb, t->mem_total_mb);
	snprintf(l2, sizeof(l2), "USB    : %lu / %lu MB FREE", t->usb_free_mb, t->usb_total_mb);
	snprintf(l3, sizeof(l3), "EMMC   : ISOLATED (CONFIG_MMC=N)");
	m612_draw_text(canvas, w, h, 60, 268, 2, l1, 0xffe2e8f0U);
	m612_draw_text(canvas, w, h, 60, 292, 2, l2, 0xffcbd5e1U);
	m612_draw_text(canvas, w, h, 60, 316, 2, l3, 0xff4ade80U);

	/* Card 4: Network & Web Remote */
	m612_draw_box(canvas, w, h, 492, 230, 424, 118, 0xff0d1b30U, 0xff1e3a5fU);
	m612_draw_text(canvas, w, h, 508, 242, 2, "NETWORK & WEB REMOTE", 0xff2dd4bfU);
	snprintf(l1, sizeof(l1), "WIFI   : %s (5GHZ)", t->ip);
	snprintf(l2, sizeof(l2), "WEB UI : HTTP://%s:8080", t->ip);
	snprintf(l3, sizeof(l3), "ETH0   : %s | SSH KEY-ONLY", t->eth_state);
	m612_draw_text(canvas, w, h, 508, 268, 2, l1, 0xff4ade80U);
	m612_draw_text(canvas, w, h, 508, 292, 2, l2, 0xff38bdf8U);
	m612_draw_text(canvas, w, h, 508, 316, 2, l3, 0xffcbd5e1U);

	/* Card 5: Hardware Backlight PWM & PDWNC Watchdog */
	m612_draw_box(canvas, w, h, 44, 364, w - 88, 92, 0xff0d1b30U, 0xff1e3a5fU);
	int bl_pct = (t->backlight * 100 + M612_BL_MAX / 2) / M612_BL_MAX;
	snprintf(l1, sizeof(l1), "HW BACKLIGHT PWM: %d%% (%d/1025)  |  WDT PINGS: %lu (45S)",
		 bl_pct, t->backlight, t->wdt_pings);
	m612_draw_text(canvas, w, h, 60, 378, 2, l1, 0xfffbbf24U);

	/* Live Backlight Progress Bar */
	int bw = w - 120;
	int bf = (bw * t->backlight) / M612_BL_MAX;
	m612_fill_rect(canvas, w, h, 60, 412, bw, 22, 0xff16263fU);
	m612_fill_rect(canvas, w, h, 60, 412, bf, 22, 0xff38bdf8U);

	/* Footer Controls */
	m612_draw_text(canvas, w, h, 44, 478, 2,
		       "IR: [UP/DN] MODE [L/R] SPEED [VOL+/-] DIM [MUTE] NIGHT [EXIT] STOCK",
		       0xff94a3b8U);
}

#endif /* M612_HUB_UI_H */
