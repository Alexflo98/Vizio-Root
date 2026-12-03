// SPDX-License-Identifier: MIT
/* PID 1 diagnostic. Load owner-only modules, paint verified simplefb apertures,
 * then exec the previously proven USB diagnostic. No reboot or watchdog feed. */
#define _GNU_SOURCE
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>

static int logfd = -1;
static void logmsg(const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (logfd >= 0) dprintf(logfd, "<6>owner-display-init: %s\n", b);
    dprintf(1, "owner-display-init: %s\n", b);
}

static int load(const char *path)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC), rc;
    void *p;
    if (fd < 0 || fstat(fd, &st) || st.st_size <= 0 || st.st_size > 1048576) {
        if (fd >= 0) close(fd);
        return -1;
    }
    p = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return -1;
    /* ARM syscall arguments are machine words. off_t is 64-bit in musl;
     * passing it directly shifts the following pointer in this variadic call. */
    rc = syscall(SYS_init_module, p, (unsigned long)st.st_size, "");
    logmsg("load %s: rc=%d errno=%d", path, rc, rc ? errno : 0);
    munmap(p, st.st_size);
    return rc;
}

struct glyph { char c; uint8_t row[7]; };
static const struct glyph font[] = {
    {'A',{14,17,17,31,17,17,17}}, {'B',{30,17,17,30,17,17,30}},
    {'D',{30,17,17,17,17,17,30}}, {'E',{31,16,16,30,16,16,31}},
    {'I',{31,4,4,4,4,4,31}}, {'K',{17,18,20,24,20,18,17}},
    {'L',{16,16,16,16,16,16,31}}, {'M',{17,27,21,21,17,17,17}},
    {'N',{17,25,21,19,17,17,17}}, {'O',{14,17,17,17,17,17,14}},
    {'P',{30,17,17,30,16,16,16}}, {'R',{30,17,17,30,20,18,17}},
    {'S',{15,16,16,14,1,1,30}}, {'T',{31,4,4,4,4,4,4}},
    {'W',{17,17,17,21,21,21,10}}, {'Y',{17,17,10,4,4,4,4}}
};
static void text(volatile uint32_t *p, const char *s, int y, int scale)
{
    int x = (1920 - ((int)strlen(s) * 6 - 1) * scale) / 2;
    for (; *s; ++s, x += 6 * scale)
        for (unsigned g = 0; g < sizeof(font)/sizeof(font[0]); ++g)
            if (font[g].c == *s)
                for (int r = 0; r < 7; ++r)
                    for (int c = 0; c < 5; ++c)
                        if (font[g].row[r] & (1 << (4-c)))
                            for (int dy = 0; dy < scale; ++dy)
                                for (int dx = 0; dx < scale; ++dx)
                                    p[(y+r*scale+dy)*1920+x+c*scale+dx] = 0xffffffff;
}

static int paint(int i)
{
    static const uint32_t bars[8] = {0xffffffff,0xffffff00,0xff00ffff,
        0xff00ff00,0xffff00ff,0xffff0000,0xff0000ff,0xff404040};
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    volatile uint32_t *p;
    char path[32];
    int fd, rc = -1;
    snprintf(path, sizeof(path), "/dev/fb%d", i);
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) { logmsg("%s open failed errno=%d", path, errno); return -1; }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v))
        goto done;
    if (strcmp(f.id, "simple") || f.smem_len != 8294400 || f.line_length != 7680 ||
        f.smem_start < 0x471f5000 || f.smem_start > 0x4eec0000UL - f.smem_len ||
        v.xres != 1920 || v.yres != 1080 || v.xres_virtual != 1920 ||
        v.yres_virtual != 1080 || v.xoffset || v.yoffset || v.bits_per_pixel != 32 ||
        v.red.offset != 16 || v.green.offset != 8 || v.blue.offset != 0 ||
        v.transp.offset != 24 || v.red.length != 8 || v.green.length != 8 ||
        v.blue.length != 8 || v.transp.length != 8)
        goto done;
    p = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) goto done;
    logmsg("painting fb%d base=0x%lx size=%u 1920x1080 stride=7680", i,
        f.smem_start, f.smem_len);
    for (int y = 0; y < 1080; ++y)
        for (int x = 0; x < 1920; ++x)
            p[y*1920+x] = (y < 180 || y >= 900) ? bars[x/240] : 0xff101c28;
    text(p, "OWNER KERNEL", 300, 20);
    text(p, "RAM BOOT", 520, 14);
    text(p, "DISPLAY TEST", 690, 12);
    __sync_synchronize();
    rc = 0;
    for (int j = 0; j < 8; ++j)
        if (p[37*1920+j*240+31] != bars[j] ||
            p[1037*1920+j*240+31] != bars[j]) rc = -1;
    if (p[200*1920+23] != 0xff101c28) rc = -1;
    logmsg("fb%d pixel readback %s (17 samples); panel appearance unverified", i,
        rc ? "FAILED" : "PASS");
    munmap((void *)p, f.smem_len);
done:
    close(fd);
    return rc;
}

int main(void)
{
    int mounted = 0, good = 0;
    if (getpid() != 1) return 1;
    mkdir("/dev", 0755);
    if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, NULL)) goto usb;
    mounted = 1;
    logfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    logmsg("PID 1 entered; display trial v1; watchdog remains armed");
    if (load("/simplefb.ko") || load("/owner_scanout.ko")) goto usb;
    for (int i = 0; i < 3; ++i)
        if (paint(i) == 0) ++good;
    logmsg("RESULT %d/3 framebuffer writes verified; no visual confirmation", good);
usb:
    logmsg("continuing the proven USB diagnostic");
    if (logfd >= 0) close(logfd);
    if (mounted) umount("/dev");
    execl("/usb-init", "/init", (char *)NULL);
    for (;;) pause();
}
