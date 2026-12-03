/* SPDX-License-Identifier: GPL-2.0-or-later
 * doomgeneric_mg186.c — Native 1080p ARGB8888 /dev/fb0..2 + USB keyboard + Vizio IR
 * platform backend for doomgeneric on Vizio V505-G9 (MG186) Alpine Linux USB OS.
 *
 * Scales doomgeneric's 640x400 framebuffer to 1600x1000 centered inside 1920x1080
 * (overscan-safe!) using precomputed LUTs and mirrors cleanly across /dev/fb0..2.
 */
#define _GNU_SOURCE

#include "doomgeneric.h"
#include "doomkeys.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define FB_W        1920
#define FB_H        1080
#define FB_PIXELS   (FB_W * FB_H)
#define FB_BYTES    (FB_PIXELS * 4U)
#define MAX_PLANES  3
#define MAX_KBDS    4
#define PAUSE_FLAG  "/tmp/owner-fb-pause"

/* 640x400 -> 1600x1000 (2.5x) centered inside 1920x1080 (overscan-safe!) */
#define DST_W       1600
#define DST_H       1000
#define OFF_X       ((FB_W - DST_W) / 2)   /* 160 */
#define OFF_Y       ((FB_H - DST_H) / 2)   /* 40 */

#define KEYQ_SIZE   64

struct fb_plane {
    int fd;
    uint32_t *mem;
};

static struct fb_plane g_fbs[MAX_PLANES];
static int g_nfb = 0;
static uint32_t *g_backbuf = NULL;
static int g_kbds[MAX_KBDS];
static int g_nkbd = 0;
static int g_xlut[DST_W];
static int g_ylut[DST_H];
static uint32_t g_start_ms = 0;

static uint16_t g_keyq[KEYQ_SIZE];
static unsigned int g_kq_head = 0, g_kq_tail = 0;

static void cleanup_and_exit(int sig)
{
    (void)sig;
    unlink(PAUSE_FLAG);
    for (int i = 0; i < g_nfb; ++i) {
        if (g_fbs[i].mem)
            munmap(g_fbs[i].mem, FB_BYTES);
        if (g_fbs[i].fd >= 0)
            close(g_fbs[i].fd);
    }
    _exit(0);
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

static void keyq_push(int pressed, unsigned char doom_key)
{
    unsigned int next = (g_kq_head + 1) % KEYQ_SIZE;
    if (next == g_kq_tail)
        return;
    g_keyq[g_kq_head] = (uint16_t)(((pressed ? 1U : 0U) << 8) | doom_key);
    g_kq_head = next;
}

static unsigned char evdev_to_doom(uint16_t code)
{
    switch (code) {
    case KEY_ENTER:
    case KEY_KPENTER:   return KEY_ENTER;
    case KEY_ESC:       return KEY_ESCAPE;
    case KEY_LEFT:
    case KEY_A:         return KEY_LEFTARROW;
    case KEY_RIGHT:
    case KEY_D:         return KEY_RIGHTARROW;
    case KEY_UP:
    case KEY_W:         return KEY_UPARROW;
    case KEY_DOWN:
    case KEY_S:         return KEY_DOWNARROW;
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL:
    case KEY_F:         return KEY_FIRE;
    case KEY_SPACE:
    case KEY_E:         return KEY_USE;
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT:return KEY_RSHIFT;
    case KEY_TAB:       return KEY_TAB;
    case KEY_Y:         return 'y';
    case KEY_N:         return 'n';
    case KEY_1:         return '1';
    case KEY_2:         return '2';
    case KEY_3:         return '3';
    case KEY_4:         return '4';
    case KEY_5:         return '5';
    case KEY_6:         return '6';
    case KEY_7:         return '7';
    default:            return 0;
    }
}

static void poll_keyboards(void)
{
    for (int i = 0; i < g_nkbd; ++i) {
        struct input_event ev;
        while (read(g_kbds[i], &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            if (ev.type != EV_KEY)
                continue;
            if (ev.code == KEY_F10 && ev.value == 1)
                cleanup_and_exit(0);
            if (ev.value != 0 && ev.value != 1)
                continue;
            unsigned char dk = evdev_to_doom(ev.code);
            if (dk)
                keyq_push(ev.value == 1, dk);
        }
    }
}

void DG_Init(void)
{
    g_start_ms = now_ms();
    signal(SIGINT, cleanup_and_exit);
    signal(SIGTERM, cleanup_and_exit);

    /* Yield fbterm cleanly */
    int pf = open(PAUSE_FLAG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (pf >= 0) close(pf);

    g_backbuf = calloc(FB_PIXELS, sizeof(uint32_t));
    if (!g_backbuf) {
        fprintf(stderr, "doomgeneric_mg186: OOM\n");
        _exit(1);
    }
    for (int i = 0; i < FB_PIXELS; ++i)
        g_backbuf[i] = 0xff05080fU;

    for (int x = 0; x < DST_W; ++x)
        g_xlut[x] = (x * DOOMGENERIC_RESX) / DST_W;
    for (int y = 0; y < DST_H; ++y)
        g_ylut[y] = (y * DOOMGENERIC_RESY) / DST_H;

    for (int i = 0; i < MAX_PLANES; ++i) {
        char path[32];
        struct fb_fix_screeninfo f;
        struct fb_var_screeninfo v;
        snprintf(path, sizeof(path), "/dev/fb%d", i);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v) ||
            v.xres != FB_W || v.yres != FB_H || v.bits_per_pixel != 32 || f.smem_len < FB_BYTES) {
            close(fd);
            continue;
        }
        void *p = mmap(NULL, FB_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) {
            close(fd);
            continue;
        }
        g_fbs[g_nfb].fd = fd;
        g_fbs[g_nfb].mem = (uint32_t *)p;
        g_nfb++;
    }

    DIR *dir = opendir("/dev/input");
    if (dir) {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL && g_nkbd < MAX_KBDS) {
            if (strncmp(de->d_name, "event", 5) != 0)
                continue;
            char path[64];
            snprintf(path, sizeof(path), "/dev/input/%.32s", de->d_name);
            int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd >= 0)
                g_kbds[g_nkbd++] = fd;
        }
        closedir(dir);
    }
}

void DG_DrawFrame(void)
{
    poll_keyboards();
    if (!g_backbuf || g_nfb == 0)
        return;

    for (int y = 0; y < DST_H; ++y) {
        const uint32_t *src_row = DG_ScreenBuffer + g_ylut[y] * DOOMGENERIC_RESX;
        uint32_t *dst_row = g_backbuf + (OFF_Y + y) * FB_W + OFF_X;
        for (int x = 0; x < DST_W; ++x)
            dst_row[x] = 0xff000000U | src_row[g_xlut[x]];
    }

    for (int i = 0; i < g_nfb; ++i)
        memcpy(g_fbs[i].mem, g_backbuf, FB_BYTES);
}

void DG_SleepMs(uint32_t ms)
{
    usleep((useconds_t)ms * 1000U);
}

uint32_t DG_GetTicksMs(void)
{
    return now_ms() - g_start_ms;
}

int DG_GetKey(int *pressed, unsigned char *doomKey)
{
    poll_keyboards();
    if (g_kq_tail == g_kq_head)
        return 0;
    uint16_t item = g_keyq[g_kq_tail];
    g_kq_tail = (g_kq_tail + 1) % KEYQ_SIZE;
    *pressed = (item >> 8) & 1;
    *doomKey = (unsigned char)(item & 0xff);
    return 1;
}

void DG_SetWindowTitle(const char *title)
{
    (void)title;
}

int main(int argc, char **argv)
{
    doomgeneric_Create(argc, argv);
    for (;;)
        doomgeneric_Tick();
    return 0;
}
