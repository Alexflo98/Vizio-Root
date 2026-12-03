/* SPDX-License-Identifier: MIT
 * owner_dash.c — Multi-mode overscan-safe 1080p ARGB8888 framebuffer engine
 * for Vizio V505-G9 (MG186) Alpine Linux USB Live OS.
 *
 * Modes (live-switched via /tmp/owner-screen-mode, zero flicker):
 *   dashboard  - Midnight-Aurora 1080p Wall Dashboard (clock, telemetry, 5 GHz Wi-Fi,
 *                60s CPU/NET waveform, LAN uptime monitor, live weather/banner)
 *   night      - Dimmed OLED-style Bedroom Night Clock (warm amber / dark midnight)
 *   matrix     - 1080p Matrix Digital Rain (smooth cascading glowing code)
 *   starfield  - 1080p 3D Hyperspace Starfield Warp
 *   aurora     - Full-screen Ambient Midnight-Aurora Wall Art + corner clock
 *   photo      - 1080p Photo Frame / Live Phone & Mac Mirror (/tmp/owner-mirror.raw)
 *   terminal   - Yields /dev/fb0..2 cleanly back to owner-fbterm
 *
 * Host preview: ./owner-dash --preview [mode] <out.ppm>
 */
#define _GNU_SOURCE

#include "font8x16.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

#define FB_W          1920
#define FB_H          1080
#define FB_PIXELS     (FB_W * FB_H)
#define FB_BYTES      (FB_PIXELS * 4U)

/* TV overscan safe-area margins (~4.4% H, ~4.4% V). */
#define SAFE_X        84
#define SAFE_Y        48
#define SAFE_W        (FB_W - 2 * SAFE_X)   /* 1752 */
#define SAFE_H        (FB_H - 2 * SAFE_Y)   /* 984 */

#define MAX_PLANES    3
#define HIST_LEN      60
#define PAUSE_FLAG    "/tmp/owner-fb-pause"
#define MODE_FILE     "/tmp/owner-screen-mode"
#define MIRROR_RAW    "/tmp/owner-mirror.raw"
#define LAN_FILE      "/tmp/owner-lan-status.txt"
#define WEATHER_FILE  "/tmp/owner-dash-weather.txt"
#define SSID_FILE     "/tmp/owner-net-ssid"

enum screen_mode {
    MODE_DASHBOARD = 0,
    MODE_NIGHT,
    MODE_MATRIX,
    MODE_STARFIELD,
    MODE_AURORA,
    MODE_PHOTO,
    MODE_TERMINAL,
};

#ifdef __linux__
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}
#endif

static inline uint32_t argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint8_t clamp_u8(int v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline uint32_t blend_pixel(uint32_t dst, uint32_t src)
{
    uint32_t a = (src >> 24) & 0xffU;
    if (a == 255U) return src;
    if (a == 0U) return dst;
    uint32_t inv = 255U - a;
    uint32_t r = (((src >> 16) & 0xffU) * a + ((dst >> 16) & 0xffU) * inv) / 255U;
    uint32_t g = (((src >>  8) & 0xffU) * a + ((dst >>  8) & 0xffU) * inv) / 255U;
    uint32_t b = (( src        & 0xffU) * a + ( dst        & 0xffU) * inv) / 255U;
    return 0xff000000U | (r << 16) | (g << 8) | b;
}

static inline void put_px(uint32_t *fb, int x, int y, uint32_t color)
{
    if (x < 0 || x >= FB_W || y < 0 || y >= FB_H)
        return;
    fb[y * FB_W + x] = blend_pixel(fb[y * FB_W + x], color);
}

static void fill_rect(uint32_t *fb, int x, int y, int w, int h, uint32_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w;
    int y1 = y + h > FB_H ? FB_H : y + h;
    uint32_t a = (color >> 24) & 0xffU;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = fb + py * FB_W;
        if (a == 255U) {
            for (int px = x0; px < x1; ++px)
                row[px] = color;
        } else {
            for (int px = x0; px < x1; ++px)
                row[px] = blend_pixel(row[px], color);
        }
    }
}

static bool in_rounded_rect(int px, int py, int x, int y, int w, int h, int r)
{
    int rx = px - x;
    int ry = py - y;
    if (rx < 0 || rx >= w || ry < 0 || ry >= h)
        return false;
    if (r <= 0)
        return true;
    int dx = 0, dy = 0;
    if (rx < r) dx = r - rx;
    else if (rx >= w - r) dx = rx - (w - r - 1);
    if (ry < r) dy = r - ry;
    else if (ry >= h - r) dy = ry - (h - r - 1);
    if (dx == 0 || dy == 0)
        return true;
    return (dx * dx + dy * dy) <= (r * r);
}

static void fill_rounded_rect(uint32_t *fb, int x, int y, int w, int h, int r, uint32_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w;
    int y1 = y + h > FB_H ? FB_H : y + h;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = fb + py * FB_W;
        int ry = py - y;
        if (ry >= r && ry < h - r) {
            for (int px = x0; px < x1; ++px)
                row[px] = blend_pixel(row[px], color);
        } else {
            for (int px = x0; px < x1; ++px) {
                if (in_rounded_rect(px, py, x, y, w, h, r))
                    row[px] = blend_pixel(row[px], color);
            }
        }
    }
}

static void draw_glass_card(uint32_t *fb, int x, int y, int w, int h, int r, uint32_t accent)
{
    fill_rounded_rect(fb, x + 4, y + 6, w, h, r + 2, argb(72, 2, 6, 14));
    fill_rounded_rect(fb, x, y, w, h, r, argb(208, 12, 22, 38));
    fill_rounded_rect(fb, x + 2, y + 2, w - 4, 24, r > 2 ? r - 2 : 0, argb(24, 200, 230, 255));

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w;
    int y1 = y + h > FB_H ? FB_H : y + h;
    uint32_t border_dim = argb(120, (accent >> 16) & 0xff, (accent >> 8) & 0xff, accent & 0xff);
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = fb + py * FB_W;
        for (int px = x0; px < x1; ++px) {
            if (!in_rounded_rect(px, py, x, y, w, h, r)) continue;
            if (!in_rounded_rect(px, py, x + 2, y + 2, w - 4, h - 4, r > 2 ? r - 2 : 0)) {
                uint32_t c = (py < y + 4) ? accent : border_dim;
                row[px] = blend_pixel(row[px], c);
            }
        }
    }
}

static void draw_circle(uint32_t *fb, int cx, int cy, int r, uint32_t color)
{
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r2)
                put_px(fb, cx + dx, cy + dy, color);
        }
    }
}

static void draw_text_scaled(uint32_t *fb, int x, int y, const char *s,
                             int sx, int sy, uint32_t color)
{
    int cx = x;
    for (; *s; ++s) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 0x20 || ch > 0x7e) ch = ' ';
        const uint8_t *g = owner_font8x8[ch - 0x20];
        for (int gy = 0; gy < 8; ++gy) {
            uint8_t bits = g[gy];
            if (!bits) continue;
            for (int gx = 0; gx < 8; ++gx) {
                if ((bits >> (7 - gx)) & 1U)
                    fill_rect(fb, cx + gx * sx, y + gy * sy, sx, sy, color);
            }
        }
        cx += 8 * sx;
    }
}

static void draw_big_digit(uint32_t *fb, int x, int y, int w, int h, int t, int d,
                           uint32_t fg, uint32_t glow)
{
    static const uint8_t segs[10] = {
        0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f
    };
    if (d < 0 || d > 9) return;
    uint8_t mask = segs[d];
    int half = h / 2;
    int r = t / 2;
    int pad = 4;

    #define SEG(sx, sy, sw, sh) do { \
        fill_rounded_rect(fb, (sx) - 3, (sy) - 3, (sw) + 6, (sh) + 6, r + 3, glow); \
        fill_rounded_rect(fb, (sx), (sy), (sw), (sh), r, fg); \
    } while (0)

    if (mask & (1U << 0)) SEG(x + pad, y, w - 2 * pad, t);
    if (mask & (1U << 6)) SEG(x + pad, y + half - t / 2, w - 2 * pad, t);
    if (mask & (1U << 3)) SEG(x + pad, y + h - t, w - 2 * pad, t);
    if (mask & (1U << 5)) SEG(x, y + pad, t, half - pad);
    if (mask & (1U << 1)) SEG(x + w - t, y + pad, t, half - pad);
    if (mask & (1U << 4)) SEG(x, y + half, t, half - pad);
    if (mask & (1U << 2)) SEG(x + w - t, y + half, t, half - pad);

    #undef SEG
}

static void draw_progress_bar(uint32_t *fb, int x, int y, int w, int h, float pct, uint32_t fill_col)
{
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 1.0f) pct = 1.0f;
    fill_rounded_rect(fb, x, y, w, h, h / 2, argb(190, 26, 39, 60));
    int fw = (int)((float)w * pct);
    if (fw < h && fw > 0) fw = h;
    if (fw > w) fw = w;
    if (fw > 0)
        fill_rounded_rect(fb, x, y, fw, h, h / 2, fill_col);
}

static void render_aurora_bg(uint32_t *fb, float phase, bool vivid)
{
    static const int8_t bayer4[4][4] = {
        { -8,  0, -6,  2 },
        {  4, -4,  6, -2 },
        { -5,  3, -7,  1 },
        {  7, -1,  5, -3 },
    };
    float wave_x[FB_W / 4];
    float wave2_x[FB_W / 4];
    for (int i = 0; i < FB_W / 4; ++i) {
        float nx = (float)(i * 4) / (float)FB_W;
        wave_x[i]  = 0.5f + 0.5f * sinf(nx * 4.2f + phase) * cosf(nx * 2.1f - phase * 0.6f);
        wave2_x[i] = 0.5f + 0.5f * sinf(nx * 6.5f - phase * 1.3f);
    }

    float boost = vivid ? 1.75f : 1.0f;
    for (int y = 0; y < FB_H; ++y) {
        float ny = (float)y / (float)FB_H;
        float base_r = 6.0f + 10.0f * ny;
        float base_g = 12.0f + 16.0f * (1.0f - ny * 0.5f);
        float base_b = 26.0f + 26.0f * (1.0f - fabsf(ny - 0.35f));

        float band1 = expf(-((ny - (vivid ? 0.32f + 0.08f * sinf(phase * 0.7f) : 0.22f)) *
                             (ny - (vivid ? 0.32f + 0.08f * sinf(phase * 0.7f) : 0.22f))) / 0.065f);
        float band2 = expf(-((ny - 0.70f) * (ny - 0.70f)) / 0.095f);

        uint32_t *row = fb + y * FB_W;
        const int8_t *brow = bayer4[y & 3];

        for (int x = 0; x < FB_W; ++x) {
            float w = wave_x[x >> 2];
            float w2 = wave2_x[x >> 2];
            float d = (float)brow[x & 3] * 0.28f;
            float r = base_r + boost * (band1 * (8.0f + 18.0f * (1.0f - w)) + band2 * (28.0f * w2)) + d;
            float g = base_g + boost * (band1 * (36.0f + 42.0f * w)         + band2 * (14.0f * (1.0f - w))) + d;
            float b = base_b + boost * (band1 * (56.0f + 34.0f * w)         + band2 * (52.0f * (0.4f + 0.6f * w2))) + d;
            row[x] = argb(255, clamp_u8((int)r), clamp_u8((int)g), clamp_u8((int)b));
        }
    }
}

/* ---- Live system telemetry collectors ---- */
struct telemetry {
    float cpu_pct;
    unsigned long ram_used_mb;
    unsigned long ram_total_mb;
    unsigned long usb_free_mb;
    unsigned long usb_total_mb;
    unsigned long uptime_s;
    char ip_addr[48];
    char ssid[64];
    char wifi_info[64];
    char kernel_ver[64];
    int ssh_sessions;
    int wdt_pings;
    bool wdt_hold;
    float rx_kbps;
    float tx_kbps;
    char weather_line[128];
    char lan_line[128];
    float cpu_hist[HIST_LEN];
    float net_hist[HIST_LEN];
    int hist_idx;
};

static uint64_t g_prev_cpu_total = 0, g_prev_cpu_idle = 0;
static uint64_t g_prev_rx = 0, g_prev_tx = 0;
static struct timespec g_prev_net_ts = {0, 0};

static void read_first_line(const char *path, char *out, size_t sz, const char *fallback)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        snprintf(out, sz, "%s", fallback);
        return;
    }
    if (!fgets(out, (int)sz, fp))
        snprintf(out, sz, "%s", fallback);
    fclose(fp);
    out[strcspn(out, "\r\n")] = '\0';
    if (!out[0])
        snprintf(out, sz, "%s", fallback);
}

#ifdef __linux__
static enum screen_mode read_screen_mode(void)
{
    char buf[32];
    read_first_line(MODE_FILE, buf, sizeof(buf), "dashboard");
    if (strcmp(buf, "night") == 0)     return MODE_NIGHT;
    if (strcmp(buf, "matrix") == 0)    return MODE_MATRIX;
    if (strcmp(buf, "starfield") == 0) return MODE_STARFIELD;
    if (strcmp(buf, "aurora") == 0)    return MODE_AURORA;
    if (strcmp(buf, "photo") == 0 || strcmp(buf, "mirror") == 0) return MODE_PHOTO;
    if (strcmp(buf, "terminal") == 0)  return MODE_TERMINAL;
    return MODE_DASHBOARD;
}
#endif

static void collect_telemetry(struct telemetry *t, bool demo_mode)
{
    if (demo_mode) {
        t->cpu_pct = 14.5f;
        t->ram_used_mb = 42;
        t->ram_total_mb = 1037;
        t->usb_free_mb = 330;
        t->usb_total_mb = 487;
        t->uptime_s = 3742;
        snprintf(t->ip_addr, sizeof(t->ip_addr), "<TV_IP>");
        snprintf(t->ssid, sizeof(t->ssid), "5 GHz 802.11ac WLAN (5300 MHz)");
        snprintf(t->wifi_info, sizeof(t->wifi_info), "MediaTek MT7612U | wlan0 | WPA2-PSK");
        snprintf(t->kernel_ver, sizeof(t->kernel_ver), "Linux 3.18.25 ARMv7 | Alpine 3.20");
        t->ssh_sessions = 1;
        t->wdt_pings = 88;
        t->wdt_hold = true;
        t->rx_kbps = 128.4f;
        t->tx_kbps = 34.2f;
        snprintf(t->weather_line, sizeof(t->weather_line), "Clear +62F | Web Remote: http://<TV_IP>:8080");
        snprintf(t->lan_line, sizeof(t->lan_line), "LAN: GW 1.4ms | NET 15ms | WEB :8080");
        for (int i = 0; i < HIST_LEN; ++i) {
            t->cpu_hist[i] = 10.0f + 14.0f * (0.5f + 0.5f * sinf((float)i * 0.25f));
            t->net_hist[i] = 18.0f + 30.0f * (0.5f + 0.5f * cosf((float)i * 0.18f));
        }
        t->hist_idx = 0;
        return;
    }

    FILE *fp = fopen("/proc/stat", "r");
    if (fp) {
        unsigned long long u = 0, n = 0, s = 0, id = 0, iow = 0, irq = 0, sirq = 0;
        if (fscanf(fp, "cpu %llu %llu %llu %llu %llu %llu %llu",
                   &u, &n, &s, &id, &iow, &irq, &sirq) >= 4) {
            uint64_t total = (uint64_t)(u + n + s + id + iow + irq + sirq);
            uint64_t idle = (uint64_t)(id + iow);
            if (g_prev_cpu_total > 0 && total > g_prev_cpu_total) {
                uint64_t dt = total - g_prev_cpu_total;
                uint64_t di = idle - g_prev_cpu_idle;
                t->cpu_pct = 100.0f * (float)(dt - di) / (float)dt;
            }
            g_prev_cpu_total = total;
            g_prev_cpu_idle = idle;
        }
        fclose(fp);
    }

    fp = fopen("/proc/meminfo", "r");
    if (fp) {
        char line[128];
        unsigned long total_kb = 0, avail_kb = 0, free_kb = 0, buffers_kb = 0, cached_kb = 0;
        while (fgets(line, sizeof(line), fp)) {
            if (sscanf(line, "MemTotal: %lu kB", &total_kb) == 1) continue;
            if (sscanf(line, "MemAvailable: %lu kB", &avail_kb) == 1) continue;
            if (sscanf(line, "MemFree: %lu kB", &free_kb) == 1) continue;
            if (sscanf(line, "Buffers: %lu kB", &buffers_kb) == 1) continue;
            if (sscanf(line, "Cached: %lu kB", &cached_kb) == 1) continue;
        }
        fclose(fp);
        if (avail_kb == 0) avail_kb = free_kb + buffers_kb + cached_kb;
        t->ram_total_mb = total_kb / 1024UL;
        t->ram_used_mb = (total_kb > avail_kb) ? ((total_kb - avail_kb) / 1024UL) : 0;
    }

    struct statvfs vfs;
    if (statvfs("/", &vfs) == 0 && vfs.f_blocks > 0) {
        t->usb_total_mb = (unsigned long)((uint64_t)vfs.f_blocks * vfs.f_frsize / (1024ULL * 1024ULL));
        t->usb_free_mb  = (unsigned long)((uint64_t)vfs.f_bavail * vfs.f_frsize / (1024ULL * 1024ULL));
    }

    fp = fopen("/proc/uptime", "r");
    if (fp) {
        double up = 0;
        if (fscanf(fp, "%lf", &up) == 1)
            t->uptime_s = (unsigned long)up;
        fclose(fp);
    }

    read_first_line("/tmp/owner-net-ip", t->ip_addr, sizeof(t->ip_addr), "offline");
    read_first_line(SSID_FILE, t->ssid, sizeof(t->ssid), "5 GHz 802.11ac WLAN (wlan0)");
    snprintf(t->wifi_info, sizeof(t->wifi_info), "MediaTek MT7612U | wlan0 | WPA2-PSK");
    snprintf(t->kernel_ver, sizeof(t->kernel_ver), "Linux 3.18.25 ARMv7 | Alpine 3.20");

    t->ssh_sessions = 0;
    fp = fopen("/proc/net/tcp", "r");
    if (fp) {
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            unsigned int lport = 0, st = 0;
            if (sscanf(line, " %*u: %*x:%x %*x:%*x %x", &lport, &st) == 2) {
                if (lport == 22U && st == 1U)
                    t->ssh_sessions++;
            }
        }
        fclose(fp);
    }

    char pbuf[32];
    read_first_line("/sys/module/owner_watchdog/parameters/pings", pbuf, sizeof(pbuf), "0");
    t->wdt_pings = atoi(pbuf);
    t->wdt_hold = (t->ssh_sessions > 0) || (access("/tmp/owner-keepalive", F_OK) == 0);

    struct timespec now_ts;
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    fp = fopen("/proc/net/dev", "r");
    if (fp) {
        char line[256];
        uint64_t rx_sum = 0, tx_sum = 0;
        while (fgets(line, sizeof(line), fp)) {
            char *colon = strchr(line, ':');
            if (!colon) continue;
            *colon = '\0';
            char *iface = line;
            while (*iface == ' ') iface++;
            if (strcmp(iface, "lo") == 0) continue;
            unsigned long long rx = 0, tx = 0;
            if (sscanf(colon + 1, " %llu %*u %*u %*u %*u %*u %*u %*u %llu", &rx, &tx) == 2) {
                rx_sum += rx;
                tx_sum += tx;
            }
        }
        fclose(fp);
        if (g_prev_net_ts.tv_sec > 0) {
            double dt = (double)(now_ts.tv_sec - g_prev_net_ts.tv_sec) +
                        (double)(now_ts.tv_nsec - g_prev_net_ts.tv_nsec) * 1e-9;
            if (dt > 0.05) {
                t->rx_kbps = (rx_sum >= g_prev_rx) ? (float)((double)(rx_sum - g_prev_rx) / 1024.0 / dt) : 0.0f;
                t->tx_kbps = (tx_sum >= g_prev_tx) ? (float)((double)(tx_sum - g_prev_tx) / 1024.0 / dt) : 0.0f;
            }
        }
        g_prev_rx = rx_sum;
        g_prev_tx = tx_sum;
        g_prev_net_ts = now_ts;
    }

    read_first_line(WEATHER_FILE, t->weather_line, sizeof(t->weather_line),
                    "Zero-Flash Alpine USB OS | Web Remote on :8080");
    read_first_line(LAN_FILE, t->lan_line, sizeof(t->lan_line),
                    "LAN MONITOR: starting...  |  WEB :8080");

    t->cpu_hist[t->hist_idx] = t->cpu_pct;
    float net_norm = (t->rx_kbps + t->tx_kbps) * 0.25f;
    if (net_norm > 100.0f) net_norm = 100.0f;
    t->net_hist[t->hist_idx] = net_norm;
    t->hist_idx = (t->hist_idx + 1) % HIST_LEN;
}

static void render_sparkline(uint32_t *fb, int x, int y, int w, int h,
                             const float *hist, int head, uint32_t line_col, uint32_t fill_col)
{
    for (int i = 1; i <= 3; ++i) {
        int gy = y + (h * i) / 4;
        fill_rect(fb, x, gy, w, 1, argb(40, 148, 163, 184));
    }

    int prev_x = -1, prev_y = -1;
    for (int i = 0; i < HIST_LEN; ++i) {
        int idx = (head + i) % HIST_LEN;
        float v = hist[idx];
        if (v < 0.0f) v = 0.0f;
        if (v > 100.0f) v = 100.0f;
        int px = x + (i * (w - 1)) / (HIST_LEN - 1);
        int py = y + h - 4 - (int)((v / 100.0f) * (float)(h - 10));

        if (prev_x >= 0) {
            int dx = px - prev_x;
            for (int sx = prev_x; sx <= px; ++sx) {
                float frac = (dx > 0) ? (float)(sx - prev_x) / (float)dx : 0.0f;
                int sy = prev_y + (int)(frac * (float)(py - prev_y));
                for (int fy = sy; fy < y + h; ++fy)
                    put_px(fb, sx, fy, fill_col);
                fill_rect(fb, sx, sy - 1, 2, 3, line_col);
            }
        }
        prev_x = px;
        prev_y = py;
    }
}

/* ---- MODE 1: Full Wall Dashboard ---- */
static void render_dashboard(uint32_t *fb, const struct telemetry *t, float phase)
{
    render_aurora_bg(fb, phase, false);

    const uint32_t col_cyan    = argb(255,  56, 189, 248);
    const uint32_t col_emerald = argb(255,  52, 211, 153);
    const uint32_t col_violet  = argb(255, 167, 139, 250);
    const uint32_t col_amber   = argb(255, 251, 191,  36);
    const uint32_t col_white   = argb(255, 241, 245, 249);
    const uint32_t col_muted   = argb(255, 148, 163, 184);
    const uint32_t col_glow    = argb( 64,  56, 189, 248);

    draw_glass_card(fb, SAFE_X, SAFE_Y, SAFE_W, 74, 18, col_cyan);
    draw_circle(fb, SAFE_X + 34, SAFE_Y + 37, 9, t->wdt_hold ? col_emerald : col_amber);
    draw_text_scaled(fb, SAFE_X + 60, SAFE_Y + 25,
                     "VIZIO V505-G9  |  ALPINE LINUX 1080p WALL DASHBOARD", 2, 3, col_white);
    char badge[80];
    snprintf(badge, sizeof(badge), "WEB %s:8080  |  SSH:%d", t->ip_addr, t->ssh_sessions);
    int badge_w = (int)strlen(badge) * 16;
    draw_text_scaled(fb, SAFE_X + SAFE_W - badge_w - 28, SAFE_Y + 25, badge, 2, 3, col_cyan);

    int row1_y = SAFE_Y + 98;
    int row1_h = 370;
    int left_w = 960;
    int gap = 28;
    int right_x = SAFE_X + left_w + gap;
    int right_w = SAFE_W - left_w - gap;

    /* Clock Card */
    draw_glass_card(fb, SAFE_X, row1_y, left_w, row1_h, 24, col_cyan);
    time_t now_t = time(NULL);
    struct tm lt;
    localtime_r(&now_t, &lt);

    int hr12 = lt.tm_hour % 12;
    if (hr12 == 0) hr12 = 12;
    const char *ampm = (lt.tm_hour >= 12) ? "PM" : "AM";

    int cx = SAFE_X + (hr12 >= 10 ? 64 : 16);
    int cy = row1_y + 72;
    int dw = 104, dh = 186, dt = 20;

    if (hr12 >= 10)
        draw_big_digit(fb, cx, cy, dw, dh, dt, hr12 / 10, col_white, col_glow);
    int h2_x = (hr12 >= 10) ? (cx + 132) : (cx + 68);
    draw_big_digit(fb, h2_x, cy, dw, dh, dt, hr12 % 10, col_white, col_glow);

    uint32_t colon_c = (lt.tm_sec & 1) ? col_cyan : argb(110, 56, 189, 248);
    draw_circle(fb, h2_x + 140, cy + 58, 11, colon_c);
    draw_circle(fb, h2_x + 140, cy + 128, 11, colon_c);

    draw_big_digit(fb, h2_x + 180, cy, dw, dh, dt, lt.tm_min / 10, col_white, col_glow);
    draw_big_digit(fb, h2_x + 312, cy, dw, dh, dt, lt.tm_min % 10, col_white, col_glow);

    char sec_str[8];
    snprintf(sec_str, sizeof(sec_str), ":%02d", lt.tm_sec);
    draw_text_scaled(fb, h2_x + 454, cy + 18, ampm, 4, 5, col_cyan);
    draw_text_scaled(fb, h2_x + 448, cy + 104, sec_str, 4, 5, col_muted);

    char date_str[96];
    strftime(date_str, sizeof(date_str), "%A, %B %d, %Y", &lt);
    draw_text_scaled(fb, SAFE_X + 64, row1_y + 290, date_str, 3, 4, col_cyan);

    /* System Telemetry Card */
    draw_glass_card(fb, right_x, row1_y, right_w, row1_h, 24, col_emerald);
    draw_text_scaled(fb, right_x + 32, row1_y + 28, "SYSTEM TELEMETRY", 2, 3, col_emerald);
    draw_text_scaled(fb, right_x + 32, row1_y + 62, t->kernel_ver, 2, 2, col_muted);

    char line[160];
    snprintf(line, sizeof(line), "CPU LOAD        %5.1f%%", t->cpu_pct);
    draw_text_scaled(fb, right_x + 32, row1_y + 106, line, 2, 3, col_white);
    draw_progress_bar(fb, right_x + 32, row1_y + 138, right_w - 64, 18, t->cpu_pct / 100.0f, col_cyan);

    float ram_pct = t->ram_total_mb ? (float)t->ram_used_mb / (float)t->ram_total_mb : 0.0f;
    snprintf(line, sizeof(line), "MEMORY      %4lu / %lu MiB", t->ram_used_mb, t->ram_total_mb);
    draw_text_scaled(fb, right_x + 32, row1_y + 178, line, 2, 3, col_white);
    draw_progress_bar(fb, right_x + 32, row1_y + 210, right_w - 64, 18, ram_pct, col_emerald);

    unsigned long usb_used = (t->usb_total_mb > t->usb_free_mb) ? (t->usb_total_mb - t->usb_free_mb) : 0;
    float usb_pct = t->usb_total_mb ? (float)usb_used / (float)t->usb_total_mb : 0.0f;
    snprintf(line, sizeof(line), "USB ROOTFS  %4lu / %lu MiB", usb_used, t->usb_total_mb);
    draw_text_scaled(fb, right_x + 32, row1_y + 250, line, 2, 3, col_white);
    draw_progress_bar(fb, right_x + 32, row1_y + 282, right_w - 64, 18, usb_pct, col_violet);

    unsigned long uh = t->uptime_s / 3600UL;
    unsigned long um = (t->uptime_s % 3600UL) / 60UL;
    unsigned long us = t->uptime_s % 60UL;
    snprintf(line, sizeof(line), "UPTIME  %02lu:%02lu:%02lu  |  FLASH: READ-ONLY OFF", uh, um, us);
    draw_text_scaled(fb, right_x + 32, row1_y + 322, line, 2, 2, col_muted);

    /* Row 2 */
    int row2_y = row1_y + row1_h + 28;
    int row2_h = 398;
    int bleft_w = 780;
    int bright_x = SAFE_X + bleft_w + gap;
    int bright_w = SAFE_W - bleft_w - gap;

    /* Network & Watchdog Card */
    draw_glass_card(fb, SAFE_X, row2_y, bleft_w, row2_h, 24, col_violet);
    draw_text_scaled(fb, SAFE_X + 32, row2_y + 28, "NETWORK, LAN MONITOR & REMOTE", 2, 3, col_violet);

    snprintf(line, sizeof(line), "LINK    %.36s", t->ssid);
    draw_text_scaled(fb, SAFE_X + 32, row2_y + 74, line, 2, 3, col_white);
    snprintf(line, sizeof(line), "IPv4    %s  (web :8080)", t->ip_addr);
    draw_text_scaled(fb, SAFE_X + 32, row2_y + 114, line, 2, 3, col_cyan);
    snprintf(line, sizeof(line), "TRAFFIC RX %6.1f KB/s   TX %6.1f KB/s", t->rx_kbps, t->tx_kbps);
    draw_text_scaled(fb, SAFE_X + 32, row2_y + 154, line, 2, 3, col_emerald);
    snprintf(line, sizeof(line), "%.44s", t->lan_line);
    draw_text_scaled(fb, SAFE_X + 32, row2_y + 198, line, 2, 2, col_white);

    fill_rounded_rect(fb, SAFE_X + 28, row2_y + 246, bleft_w - 56, 120, 16, argb(180, 18, 32, 54));
    draw_circle(fb, SAFE_X + 56, row2_y + 278, 8, t->wdt_hold ? col_emerald : col_amber);
    snprintf(line, sizeof(line), "WATCHDOG: %s  (pings=%d)",
             t->wdt_hold ? "HOLD ACTIVE" : "AUTO-RECOVER 45s", t->wdt_pings);
    draw_text_scaled(fb, SAFE_X + 76, row2_y + 266, line, 2, 3, t->wdt_hold ? col_emerald : col_amber);
    snprintf(line, sizeof(line), "SSH:%d  |  IR REMOTE ACTIVE  |  KEY-ONLY", t->ssh_sessions);
    draw_text_scaled(fb, SAFE_X + 52, row2_y + 314, line, 2, 2, col_muted);

    /* Waveform + Weather Card */
    draw_glass_card(fb, bright_x, row2_y, bright_w, row2_h, 24, col_cyan);
    draw_text_scaled(fb, bright_x + 32, row2_y + 28, "LIVE TELEMETRY WAVEFORM (60s)", 2, 3, col_cyan);
    draw_text_scaled(fb, bright_x + bright_w - 310, row2_y + 30, "CYAN:CPU  GREEN:NET", 2, 2, col_muted);

    int gx = bright_x + 32;
    int gy = row2_y + 74;
    int gw = bright_w - 64;
    int gh = 224;
    fill_rounded_rect(fb, gx, gy, gw, gh, 14, argb(175, 8, 15, 28));
    render_sparkline(fb, gx + 8, gy + 8, gw - 16, gh - 16,
                     t->net_hist, t->hist_idx, col_emerald, argb(34, 52, 211, 153));
    render_sparkline(fb, gx + 8, gy + 8, gw - 16, gh - 16,
                     t->cpu_hist, t->hist_idx, col_cyan, argb(46, 56, 189, 248));

    fill_rounded_rect(fb, gx, row2_y + 314, gw, 54, 14, argb(175, 16, 29, 48));
    char banner[60];
    snprintf(banner, sizeof(banner), "%.52s", t->weather_line);
    draw_text_scaled(fb, gx + 18, row2_y + 332, banner, 2, 2, col_white);

    /* Footer */
    int foot_y = row2_y + row2_h + 24;
    draw_glass_card(fb, SAFE_X, foot_y, SAFE_W, 58, 16, argb(180, 100, 116, 139));
    snprintf(line, sizeof(line),
             "WEB REMOTE: http://%s:8080  |  IR D-PAD: Switch Modes  |  Zero eMMC Writes",
             t->ip_addr);
    draw_text_scaled(fb, SAFE_X + 28, foot_y + 20, line, 2, 2, col_muted);
}

/* ---- MODE 2: Dimmed Bedroom Night Clock ---- */
static void render_night_clock(uint32_t *fb, const struct telemetry *t)
{
    fill_rect(fb, 0, 0, FB_W, FB_H, argb(255, 4, 5, 9));

    time_t now_t = time(NULL);
    struct tm lt;
    localtime_r(&now_t, &lt);

    int hr12 = lt.tm_hour % 12;
    if (hr12 == 0) hr12 = 12;
    const char *ampm = (lt.tm_hour >= 12) ? "PM" : "AM";

    uint32_t warm_fg   = argb(255, 224, 152, 68);
    uint32_t warm_glow = argb( 32, 224, 136, 48);
    uint32_t warm_dim  = argb(255, 112,  82, 48);

    int dw = 180, dh = 320, dt = 32;
    int total_w = (hr12 >= 10) ? (180 + 48 + 180 + 88 + 180 + 48 + 180) : (180 + 88 + 180 + 48 + 180);
    int x = (FB_W - total_w) / 2 - 40;
    int y = (FB_H - dh) / 2 - 60;

    if (hr12 >= 10) {
        draw_big_digit(fb, x, y, dw, dh, dt, hr12 / 10, warm_fg, warm_glow);
        x += dw + 48;
    }
    draw_big_digit(fb, x, y, dw, dh, dt, hr12 % 10, warm_fg, warm_glow);
    x += dw + 44;

    uint32_t colon_c = (lt.tm_sec & 1) ? warm_fg : argb(70, 224, 152, 68);
    draw_circle(fb, x, y + 105, 16, colon_c);
    draw_circle(fb, x, y + 215, 16, colon_c);
    x += 44;

    draw_big_digit(fb, x, y, dw, dh, dt, lt.tm_min / 10, warm_fg, warm_glow);
    x += dw + 48;
    draw_big_digit(fb, x, y, dw, dh, dt, lt.tm_min % 10, warm_fg, warm_glow);
    x += dw + 40;

    draw_text_scaled(fb, x, y + 36, ampm, 5, 6, warm_dim);

    char date_str[96];
    strftime(date_str, sizeof(date_str), "%A, %B %d", &lt);
    int dw_px = (int)strlen(date_str) * 8 * 4;
    draw_text_scaled(fb, (FB_W - dw_px) / 2, y + dh + 76, date_str, 4, 5, warm_dim);

    char sub[96];
    snprintf(sub, sizeof(sub), "%.56s", t->weather_line);
    int sw_px = (int)strlen(sub) * 8 * 2;
    draw_text_scaled(fb, (FB_W - sw_px) / 2, FB_H - SAFE_Y - 40, sub, 2, 2, argb(255, 68, 56, 44));
}

/* ---- MODE 3: 1080p Matrix Digital Rain ---- */
#define M_COLS 120
#define M_ROWS 45
struct matrix_state {
    bool init;
    float y[M_COLS];
    float speed[M_COLS];
    int len[M_COLS];
    char grid[M_ROWS][M_COLS];
    uint32_t rng;
};
static struct matrix_state g_mat;

static inline uint32_t xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static char rand_matrix_ch(uint32_t *rng)
{
    static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ#$%&*+-/<>=@";
    return alphabet[xorshift32(rng) % (sizeof(alphabet) - 1)];
}

static void render_matrix(uint32_t *fb)
{
    if (!g_mat.init) {
        g_mat.rng = 0x1337c0deU;
        for (int c = 0; c < M_COLS; ++c) {
            g_mat.y[c] = -(float)(xorshift32(&g_mat.rng) % M_ROWS);
            g_mat.speed[c] = 0.45f + (float)(xorshift32(&g_mat.rng) % 100) * 0.011f;
            g_mat.len[c] = 8 + (int)(xorshift32(&g_mat.rng) % 22);
            for (int r = 0; r < M_ROWS; ++r)
                g_mat.grid[r][c] = rand_matrix_ch(&g_mat.rng);
        }
        g_mat.init = true;
    }

    fill_rect(fb, 0, 0, FB_W, FB_H, argb(255, 2, 8, 5));

    for (int c = 0; c < M_COLS; ++c) {
        g_mat.y[c] += g_mat.speed[c];
        int head = (int)g_mat.y[c];
        if (head - g_mat.len[c] > M_ROWS) {
            g_mat.y[c] = -(float)(xorshift32(&g_mat.rng) % 18);
            g_mat.speed[c] = 0.45f + (float)(xorshift32(&g_mat.rng) % 100) * 0.011f;
            g_mat.len[c] = 8 + (int)(xorshift32(&g_mat.rng) % 22);
        }
        /* Occasionally mutate a glyph in the trail */
        if ((xorshift32(&g_mat.rng) & 7U) == 0U) {
            int rr = (int)(xorshift32(&g_mat.rng) % M_ROWS);
            g_mat.grid[rr][c] = rand_matrix_ch(&g_mat.rng);
        }

        int px = c * 16;
        for (int k = 0; k < g_mat.len[c]; ++k) {
            int r = head - k;
            if (r < 0 || r >= M_ROWS) continue;
            uint32_t col;
            if (k == 0) {
                col = argb(255, 215, 255, 225);
            } else {
                float fade = 1.0f - (float)k / (float)g_mat.len[c];
                uint8_t g = clamp_u8((int)(40.0f + 205.0f * fade));
                uint8_t b = clamp_u8((int)(12.0f + 70.0f * fade * fade));
                col = argb(255, 10, g, b);
            }
            char s[2] = { g_mat.grid[r][c], '\0' };
            draw_text_scaled(fb, px, r * 24, s, 2, 3, col);
        }
    }

    /* Subtle floating clock badge bottom-right inside overscan safe zone */
    time_t now_t = time(NULL);
    struct tm lt;
    localtime_r(&now_t, &lt);
    char clk[32];
    strftime(clk, sizeof(clk), "%I:%M %p", &lt);
    draw_glass_card(fb, FB_W - SAFE_X - 240, FB_H - SAFE_Y - 72, 240, 62, 16, argb(255, 52, 211, 153));
    draw_text_scaled(fb, FB_W - SAFE_X - 208, FB_H - SAFE_Y - 53, clk, 3, 3, argb(255, 167, 243, 208));
}

/* ---- MODE 4: 1080p 3D Starfield Warp ---- */
#define N_STARS 420
struct star {
    float x, y, z, pz;
};
static struct star g_stars[N_STARS];
static bool g_stars_init = false;
static uint32_t g_star_rng = 0x9e3779b9U;

static void reset_star(struct star *s, bool random_z)
{
    s->x = ((float)(int)(xorshift32(&g_star_rng) % 2000) - 1000.0f);
    s->y = ((float)(int)(xorshift32(&g_star_rng) % 1200) - 600.0f);
    s->z = random_z ? (40.0f + (float)(xorshift32(&g_star_rng) % 960)) : 1000.0f;
    s->pz = s->z;
}

static void draw_line(uint32_t *fb, int x0, int y0, int x1, int y1, int thick, uint32_t col)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        fill_rect(fb, x0, y0, thick, thick, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void render_starfield(uint32_t *fb)
{
    if (!g_stars_init) {
        for (int i = 0; i < N_STARS; ++i)
            reset_star(&g_stars[i], true);
        g_stars_init = true;
    }

    fill_rect(fb, 0, 0, FB_W, FB_H, argb(255, 3, 6, 14));

    int cx = FB_W / 2;
    int cy = FB_H / 2;
    for (int i = 0; i < N_STARS; ++i) {
        struct star *s = &g_stars[i];
        s->pz = s->z;
        s->z -= 22.0f;
        if (s->z <= 12.0f) {
            reset_star(s, false);
            continue;
        }
        int sx = cx + (int)((s->x / s->z) * 520.0f);
        int sy = cy + (int)((s->y / s->z) * 520.0f);
        int px = cx + (int)((s->x / s->pz) * 520.0f);
        int py = cy + (int)((s->y / s->pz) * 520.0f);
        if (sx < 0 || sx >= FB_W || sy < 0 || sy >= FB_H) {
            reset_star(s, false);
            continue;
        }
        float bright = 1.0f - (s->z / 1000.0f);
        uint8_t r = clamp_u8((int)(120.0f + 135.0f * bright));
        uint8_t g = clamp_u8((int)(170.0f +  85.0f * bright));
        uint8_t b = 255;
        int sz = (bright > 0.72f) ? 3 : ((bright > 0.40f) ? 2 : 1);
        draw_line(fb, px, py, sx, sy, sz, argb(255, r, g, b));
    }
}

/* ---- MODE 5: Ambient Aurora + Floating Minimal Clock ---- */
static void render_ambient_aurora(uint32_t *fb, float phase)
{
    render_aurora_bg(fb, phase, true);

    time_t now_t = time(NULL);
    struct tm lt;
    localtime_r(&now_t, &lt);
    char clk[32], dstr[64];
    strftime(clk, sizeof(clk), "%I:%M %p", &lt);
    strftime(dstr, sizeof(dstr), "%A, %B %d", &lt);

    draw_glass_card(fb, SAFE_X, FB_H - SAFE_Y - 146, 520, 140, 22, argb(255, 56, 189, 248));
    draw_text_scaled(fb, SAFE_X + 34, FB_H - SAFE_Y - 122, clk, 5, 6, argb(255, 241, 245, 249));
    draw_text_scaled(fb, SAFE_X + 38, FB_H - SAFE_Y - 52, dstr, 2, 3, argb(255, 125, 211, 252));
}

/* ---- MODE 6: Photo Frame / Live Phone & Mac Screen Mirror ---- */
static bool render_mirror_photo(uint32_t *fb, const struct telemetry *t)
{
    int fd = open(MIRROR_RAW, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        render_aurora_bg(fb, 0.5f, false);
        draw_glass_card(fb, SAFE_X + 220, 360, SAFE_W - 440, 320, 24, argb(255, 56, 189, 248));
        draw_text_scaled(fb, SAFE_X + 300, 420, "1080p PHOTO FRAME & SCREEN MIRROR", 3, 4, argb(255, 241, 245, 249));
        char url[96];
        snprintf(url, sizeof(url), "Open http://%s:8080 on your Phone or Mac", t->ip_addr);
        draw_text_scaled(fb, SAFE_X + 300, 500, url, 2, 3, argb(255, 56, 189, 248));
        draw_text_scaled(fb, SAFE_X + 300, 560, "Push any photo or start live screen mirroring!", 2, 3, argb(255, 148, 163, 184));
        return false;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t)st.st_size < FB_BYTES) {
        close(fd);
        return false;
    }
    size_t got = 0;
    uint8_t *dst = (uint8_t *)fb;
    while (got < FB_BYTES) {
        ssize_t n = read(fd, dst + got, FB_BYTES - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    return (got == FB_BYTES);
}

static int save_ppm(const char *path, const uint32_t *fb)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    fprintf(fp, "P6\n%d %d\n255\n", FB_W, FB_H);
    uint8_t *row = malloc((size_t)FB_W * 3);
    if (!row) { fclose(fp); return -1; }
    for (int y = 0; y < FB_H; ++y) {
        const uint32_t *src = fb + y * FB_W;
        for (int x = 0; x < FB_W; ++x) {
            uint32_t p = src[x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xffU);
            row[x * 3 + 1] = (uint8_t)((p >>  8) & 0xffU);
            row[x * 3 + 2] = (uint8_t)( p        & 0xffU);
        }
        fwrite(row, 1, (size_t)FB_W * 3, fp);
    }
    free(row);
    fclose(fp);
    return 0;
}

#ifdef __linux__
struct fb_plane {
    int fd;
    uint32_t *mem;
    size_t len;
};

static int open_fb(int idx, struct fb_plane *out)
{
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    char path[32];
    snprintf(path, sizeof(path), "/dev/fb%d", idx);
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v) ||
        v.xres != FB_W || v.yres != FB_H || v.bits_per_pixel != 32 || f.smem_len < FB_BYTES) {
        close(fd);
        return -1;
    }
    void *p = mmap(NULL, FB_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return -1;
    }
    out->fd = fd;
    out->mem = (uint32_t *)p;
    out->len = FB_BYTES;
    return 0;
}

static void set_fb_paused(bool paused)
{
    if (paused) {
        int pf = open(PAUSE_FLAG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (pf >= 0) close(pf);
    } else {
        unlink(PAUSE_FLAG);
    }
}
#endif

int main(int argc, char **argv)
{
    if (!getenv("TZ")) {
        setenv("TZ", "PST8PDT,M3.2.0,M11.1.0", 0);
        tzset();
    }

    uint32_t *backbuf = calloc(FB_PIXELS, sizeof(uint32_t));
    if (!backbuf) {
        fprintf(stderr, "owner-dash: out of memory\n");
        return 1;
    }

    if (argc >= 3 && strcmp(argv[1], "--preview") == 0) {
        const char *mode_s = (argc >= 4) ? argv[2] : "dashboard";
        const char *out_p  = (argc >= 4) ? argv[3] : argv[2];
        struct telemetry t;
        memset(&t, 0, sizeof(t));
        collect_telemetry(&t, true);
        if (strcmp(mode_s, "night") == 0)          render_night_clock(backbuf, &t);
        else if (strcmp(mode_s, "matrix") == 0)    { for (int k = 0; k < 25; ++k) render_matrix(backbuf); }
        else if (strcmp(mode_s, "starfield") == 0) { for (int k = 0; k < 20; ++k) render_starfield(backbuf); }
        else if (strcmp(mode_s, "aurora") == 0)    render_ambient_aurora(backbuf, 1.1f);
        else if (strcmp(mode_s, "photo") == 0)     (void)render_mirror_photo(backbuf, &t);
        else                                       render_dashboard(backbuf, &t, 0.7f);
        int rc = save_ppm(out_p, backbuf);
        free(backbuf);
        if (rc != 0) {
            fprintf(stderr, "owner-dash: failed writing %s\n", out_p);
            return 1;
        }
        printf("owner-dash: rendered 1920x1080 (%s) preview to %s\n", mode_s, out_p);
        return 0;
    }

#ifdef __linux__
    struct fb_plane fbs[MAX_PLANES];
    int n_fb = 0;
    for (int i = 0; i < MAX_PLANES; ++i) {
        if (open_fb(i, &fbs[n_fb]) == 0)
            n_fb++;
    }
    if (n_fb == 0) {
        fprintf(stderr, "owner-dash: no 1920x1080 32bpp /dev/fb* planes found\n");
        free(backbuf);
        return 1;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);

    struct telemetry t;
    memset(&t, 0, sizeof(t));
    float phase = 0.0f;
    bool paused_fbterm = false;
    time_t last_tel_s = 0;
    struct timespec last_mirror_mt = {0, 0};
    enum screen_mode prev_mode = (enum screen_mode)-1;

    while (!g_stop) {
        enum screen_mode mode = read_screen_mode();
        bool mode_changed = (mode != prev_mode);
        prev_mode = mode;

        if (mode == MODE_TERMINAL) {
            if (paused_fbterm) {
                set_fb_paused(false);
                paused_fbterm = false;
            }
            usleep(150000);
            continue;
        }

        if (!paused_fbterm) {
            set_fb_paused(true);
            paused_fbterm = true;
        }

        time_t now_s = time(NULL);
        if (now_s != last_tel_s) {
            collect_telemetry(&t, false);
            last_tel_s = now_s;
        }

        bool need_blit = true;
        int sleep_ms = 1000;

        switch (mode) {
        case MODE_DASHBOARD:
            render_dashboard(backbuf, &t, phase);
            phase += 0.14f;
            sleep_ms = 1000;
            break;
        case MODE_NIGHT:
            render_night_clock(backbuf, &t);
            sleep_ms = 1000;
            break;
        case MODE_MATRIX:
            render_matrix(backbuf);
            sleep_ms = 65;
            break;
        case MODE_STARFIELD:
            render_starfield(backbuf);
            sleep_ms = 45;
            break;
        case MODE_AURORA:
            render_ambient_aurora(backbuf, phase);
            phase += 0.09f;
            sleep_ms = 120;
            break;
        case MODE_PHOTO: {
            struct stat st;
            if (stat(MIRROR_RAW, &st) == 0 && (size_t)st.st_size >= FB_BYTES) {
                if (mode_changed ||
                    st.st_mtim.tv_sec != last_mirror_mt.tv_sec ||
                    st.st_mtim.tv_nsec != last_mirror_mt.tv_nsec) {
                    if (render_mirror_photo(backbuf, &t)) {
                        last_mirror_mt = st.st_mtim;
                    } else {
                        need_blit = false;
                    }
                } else {
                    need_blit = false;
                }
            } else if (mode_changed) {
                render_mirror_photo(backbuf, &t);
            } else {
                need_blit = false;
            }
            sleep_ms = 40;
            break;
        }
        case MODE_TERMINAL:
        default:
            need_blit = false;
            break;
        }

        if (phase > 62.8318f) phase -= 62.8318f;

        if (need_blit) {
            for (int i = 0; i < n_fb; ++i)
                memcpy(fbs[i].mem, backbuf, FB_BYTES);
        }

        /* Responsive sleep so mode changes & Ctrl+C happen immediately. */
        int slept = 0;
        while (slept < sleep_ms && !g_stop) {
            int chunk = (sleep_ms - slept > 50) ? 50 : (sleep_ms - slept);
            usleep((useconds_t)(chunk * 1000));
            slept += chunk;
            if (sleep_ms > 100 && read_screen_mode() != mode)
                break;
        }
    }

    set_fb_paused(false);
    for (int i = 0; i < n_fb; ++i) {
        munmap(fbs[i].mem, fbs[i].len);
        close(fbs[i].fd);
    }
    free(backbuf);
    return 0;
#else
    fprintf(stderr, "Usage on non-Linux host: %s --preview [dashboard|night|matrix|starfield|aurora] <out.ppm>\n", argv[0]);
    free(backbuf);
    return 1;
#endif
}
