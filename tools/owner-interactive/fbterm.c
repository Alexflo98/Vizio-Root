/* SPDX-License-Identifier: MIT
 * Linux runtime for the MG186 owner-kernel interactive 1080p framebuffer console.
 *
 * - Validates and mirrors across /dev/fb0..2 (same strict checks as owner-display)
 * - Spawns /bin/sh on a PTY (/dev/ptmx) with TERM=vt100 and 116x31 window size
 * - Hotplug-scans /dev/input/event* for USB HID keyboards
 * - Enforces safety-first watchdog policy via /sys/module/owner_watchdog/parameters/action:
 *     unattended boots NEVER feed the watchdog (45s auto-recovery to stock);
 *     real keyboard input enables bounded 15s keepalives with a 120s idle cap;
 *     F10, Ctrl+Alt+Del, or exiting the shell returns cleanly to stock!
 */
#define _GNU_SOURCE
#include "fbterm_core.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_PLANES 3
#define MAX_KBDS   8
#define WDT_ACTION_PATH "/sys/module/owner_watchdog/parameters/action"
#define DUMP_FLAG_PATH  "/tmp/owner-dump-log"

struct fb_plane {
    int fd;
    uint32_t *mem;
    size_t len;
};

struct kbd_dev {
    int fd;
    char path[64];
};

static volatile sig_atomic_t child_exited;

static void on_sigchld(int sig)
{
    (void)sig;
    child_exited = 1;
}

static int64_t mono_seconds(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (int64_t)ts.tv_sec;
}

static int write_wdt_action(const char *action)
{
    int fd = open(WDT_ACTION_PATH, O_WRONLY | O_CLOEXEC);
    ssize_t n;
    if (fd < 0)
        return -1;
    n = write(fd, action, strlen(action));
    close(fd);
    return (n == (ssize_t)strlen(action)) ? 0 : -1;
}

static int open_validated_fb(int idx, struct fb_plane *out)
{
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    char path[32];
    int fd;
    void *p;

    snprintf(path, sizeof(path), "/dev/fb%d", idx);
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v)) {
        close(fd);
        return -1;
    }
    if (strcmp(f.id, "simple") || f.smem_len != FB_BYTES || f.line_length != 7680 ||
        f.smem_start < 0x471f5000UL || f.smem_start > 0x4eec0000UL - f.smem_len ||
        v.xres != FB_WIDTH || v.yres != FB_HEIGHT || v.xres_virtual != FB_WIDTH ||
        v.yres_virtual != FB_HEIGHT || v.xoffset || v.yoffset || v.bits_per_pixel != 32 ||
        v.red.offset != 16 || v.green.offset != 8 || v.blue.offset != 0 ||
        v.transp.offset != 24 || v.red.length != 8 || v.green.length != 8 ||
        v.blue.length != 8 || v.transp.length != 8) {
        close(fd);
        return -1;
    }
    p = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return -1;
    }
    out->fd = fd;
    out->mem = (uint32_t *)p;
    out->len = f.smem_len;
    return 0;
}

static bool has_keyboard_keys(int fd)
{
    unsigned long evbits[1] = {0};
    unsigned long keybits[(KEY_MAX / (8 * sizeof(unsigned long))) + 1];
    memset(keybits, 0, sizeof(keybits));
    if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0)
        return false;
    if (!(evbits[0] & (1UL << EV_KEY)))
        return false;
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) < 0)
        return false;
    /* Require standard Enter or letter A key to distinguish keyboards. */
    return ((keybits[KEY_ENTER / (8 * sizeof(unsigned long))] >>
             (KEY_ENTER % (8 * sizeof(unsigned long)))) & 1UL) != 0 ||
           ((keybits[KEY_A / (8 * sizeof(unsigned long))] >>
             (KEY_A % (8 * sizeof(unsigned long)))) & 1UL) != 0;
}

static void scan_keyboards(struct kbd_dev kbds[MAX_KBDS], int *count)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *de;
    if (!dir)
        return;
    while ((de = readdir(dir)) != NULL && *count < MAX_KBDS) {
        char path[64];
        bool already = false;
        int fd, i;
        if (strncmp(de->d_name, "event", 5) != 0 || strlen(de->d_name) > 32)
            continue;
        snprintf(path, sizeof(path), "/dev/input/%.32s", de->d_name);
        for (i = 0; i < *count; ++i) {
            if (strcmp(kbds[i].path, path) == 0) {
                already = true;
                break;
            }
        }
        if (already)
            continue;
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (!has_keyboard_keys(fd)) {
            close(fd);
            continue;
        }
        kbds[*count].fd = fd;
        snprintf(kbds[*count].path, sizeof(kbds[*count].path), "%s", path);
        (*count)++;
    }
    closedir(dir);
}

static void read_net_status(char *buf, size_t sz)
{
    FILE *fp = fopen("/tmp/owner-net-ip", "r");
    if (!fp) {
        snprintf(buf, sz, "offline");
        return;
    }
    if (!fgets(buf, (int)sz, fp))
        snprintf(buf, sz, "offline");
    fclose(fp);
    buf[strcspn(buf, "\r\n")] = '\0';
    if (!buf[0])
        snprintf(buf, sz, "offline");
}

static bool has_usb_rootfs(void)
{
    return access("/tmp/owner-rootfs-ready", R_OK) == 0;
}

/* External fullscreen /dev/fb0 apps touch /tmp/owner-fb-pause to own scanout flicker-free. */
static bool fb_is_paused(void)
{
    return access("/tmp/owner-fb-pause", F_OK) == 0;
}

/* Count ESTABLISHED TCP connections on local port 22 (0x0016) via /proc/net/tcp. */
static int count_ssh_sessions(void)
{
    FILE *fp = fopen("/proc/net/tcp", "r");
    char line[256];
    int count = 0;
    if (!fp)
        return 0;
    while (fgets(line, sizeof(line), fp)) {
        unsigned int local_port = 0, st = 0;
        if (sscanf(line, " %*u: %*x:%x %*x:%*x %x", &local_port, &st) == 2) {
            if (local_port == 22U && st == 1U)
                count++;
        }
    }
    fclose(fp);
    return count;
}

static int spawn_shell_pty(pid_t *child_pid, bool use_usb_rootfs)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    char slave_name[64];
    struct winsize ws;
    pid_t pid;

    if (master < 0)
        return -1;
    if (grantpt(master) || unlockpt(master) ||
        ptsname_r(master, slave_name, sizeof(slave_name))) {
        close(master);
        return -1;
    }
    memset(&ws, 0, sizeof(ws));
    ws.ws_col = TERM_COLS;
    ws.ws_row = TERM_ROWS;
    ws.ws_xpixel = TERM_COLS * CELL_W;
    ws.ws_ypixel = TERM_ROWS * CELL_H;
    (void)ioctl(master, TIOCSWINSZ, &ws);

    pid = fork();
    if (pid < 0) {
        close(master);
        return -1;
    }
    if (pid == 0) {
        int slave;
        close(master);
        setsid();
        slave = open(slave_name, O_RDWR);
        if (slave < 0)
            _exit(126);
        (void)ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, 0);
        dup2(slave, 1);
        dup2(slave, 2);
        if (slave > 2)
            close(slave);
        setenv("TERM", "vt100", 1);
        if (use_usb_rootfs && chroot("/mnt/root") == 0 && chdir("/root") == 0) {
            setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);
            setenv("HOME", "/root", 1);
            setenv("PS1", "mg186-alpine:\\w# ", 1);
            execl("/bin/sh", "sh", "-l", (char *)NULL);
        }
        setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
        setenv("HOME", "/tmp", 1);
        setenv("PS1", "mg186-owner:\\w# ", 1);
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        _exit(127);
    }

    fcntl(master, F_SETFL, O_NONBLOCK);
    *child_pid = pid;
    return master;
}

static void trigger_usb_dump(struct owner_term *term)
{
    int fd = open(DUMP_FLAG_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0)
        close(fd);
    const char *msg = "\r\n\x1b[36m[owner-fbterm] dmesg snapshot requested (F2)\x1b[0m\r\n";
    owner_term_feed(term, msg, strlen(msg));
}

#ifdef FBTERM_EMBEDDED
int owner_fbterm_main(void)
#else
int main(void)
#endif
{
    struct fb_plane fbs[MAX_PLANES];
    uint32_t *plane_ptrs[MAX_PLANES];
    size_t plane_count = 0;
    struct kbd_dev kbds[MAX_KBDS];
    int kbd_count = 0;
    struct owner_term term;
    struct owner_kbd_state kbd_state;
    struct owner_wdt_policy wdt;
    pid_t shell_pid = -1;
    int pty_fd = -1;
    int64_t last_scan = 0;
    int64_t last_bar = -1;
    bool reboot_requested = false;
    bool was_fb_paused = false;
    char status[160];
    char net_ip[48];
    char announced_ip[48] = "";
    int ssh_count = 0;
    int i;

    signal(SIGCHLD, on_sigchld);
    signal(SIGPIPE, SIG_IGN);

    for (i = 0; i < MAX_PLANES; ++i) {
        if (open_validated_fb(i, &fbs[plane_count]) == 0) {
            plane_ptrs[plane_count] = fbs[plane_count].mem;
            plane_count++;
        }
    }
    if (plane_count == 0)
        return 1;

    bool usb_os = has_usb_rootfs();
    owner_term_init(&term);
    owner_kbd_init(&kbd_state);
    owner_wdt_init(&wdt, mono_seconds());

    const char *banner = usb_os
        ? "\x1b[96m=== Vizio V505-G9 (MG186) Owner Linux — Alpine ARMv7 USB Live OS ===\x1b[0m\r\n"
          "Rootfs: \x1b[32m/usb/owner-os/rootfs.ext4 (writable)\x1b[0m | Internal TV flash: \x1b[32mOFF (zero writes)\x1b[0m\r\n"
          "SSH (key-only) & USB keyboard keep watchdog alive; unattended boots auto-recover in 45s.\r\n"
          "Commands: \x1b[32mowner-info\x1b[0m | \x1b[32mstay-awake\x1b[0m | \x1b[32mreboot-stock\x1b[0m (or \x1b[32mF10\x1b[0m -> Vizio Home)\r\n\r\n"
        : "\x1b[96m=== Vizio V505-G9 (MG186) Owner Linux 3.18.25 Interactive Console ===\x1b[0m\r\n"
          "RAM-only boot (zero flash/eMMC writes). Hardware watchdog armed (45s).\r\n"
          "Plug a USB keyboard to enter interactive mode; unattended boots auto-recover.\r\n"
          "Commands: \x1b[32mreboot-stock\x1b[0m (or \x1b[32mexit\x1b[0m / \x1b[32mF10\x1b[0m / \x1b[32mCtrl+Alt+Del\x1b[0m) to return to stock TV.\r\n\r\n";
    owner_term_feed(&term, banner, strlen(banner));

    pty_fd = spawn_shell_pty(&shell_pid, usb_os);
    if (pty_fd < 0) {
        const char *err = "\x1b[31m[owner-fbterm] failed to spawn /bin/sh PTY\x1b[0m\r\n";
        owner_term_feed(&term, err, strlen(err));
    }

    scan_keyboards(kbds, &kbd_count);
    last_scan = mono_seconds();

    while (!child_exited && !reboot_requested) {
        struct pollfd pfds[1 + MAX_KBDS];
        int nfds = 0;
        int pty_idx = -1;
        int64_t now = mono_seconds();
        int rc;

        if (now - last_scan >= 1) {
            scan_keyboards(kbds, &kbd_count);
            ssh_count = count_ssh_sessions();
            if (ssh_count > 0 || access("/tmp/owner-keepalive", F_OK) == 0) {
                if (owner_wdt_on_input(&wdt, now))
                    (void)write_wdt_action("ping");
            }
            last_scan = now;
        }
        if (owner_wdt_tick(&wdt, now))
            (void)write_wdt_action("ping");

        bool paused = fb_is_paused();
        if (was_fb_paused && !paused)
            term.dirty_all = true;
        was_fb_paused = paused;

        if (now != last_bar || term.dirty_all) {
            read_net_status(net_ip, sizeof(net_ip));
            if (strcmp(net_ip, "offline") != 0 && strcmp(net_ip, announced_ip) != 0) {
                char msg[192];
                snprintf(announced_ip, sizeof(announced_ip), "%s", net_ip);
                snprintf(msg, sizeof(msg),
                         "\r\n\x1b[32m[net] Ready! SSH: ssh root@%s (watchdog auto-held while connected)\x1b[0m\r\n",
                         net_ip);
                owner_term_feed(&term, msg, strlen(msg));
            }
            snprintf(status, sizeof(status),
                     "MG186 %s | %s | WDT:%2ds | SSH:%d | NET:%s | F10:Stock",
                     usb_os ? "ALPINE USB OS" : "OWNER KERNEL",
                     ssh_count > 0 ? "SSH ACTIVE" :
                     (wdt.interactive_active ? "INTERACTIVE" : "AUTO-RECOVER"),
                     owner_wdt_remaining_s(&wdt, now),
                     ssh_count, net_ip);
            if (!paused)
                owner_term_render(&term, plane_ptrs, plane_count, status);
            last_bar = now;
        }

        if (pty_fd >= 0) {
            pty_idx = nfds++;
            pfds[pty_idx].fd = pty_fd;
            pfds[pty_idx].events = POLLIN;
        }
        for (i = 0; i < kbd_count; ++i) {
            pfds[nfds].fd = kbds[i].fd;
            pfds[nfds].events = POLLIN;
            nfds++;
        }

        rc = poll(pfds, (nfds_t)nfds, 250);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        if (pty_idx >= 0 && (pfds[pty_idx].revents & (POLLIN | POLLHUP))) {
            char buf[2048];
            ssize_t n = read(pty_fd, buf, sizeof(buf));
            if (n > 0) {
                owner_term_feed(&term, buf, (size_t)n);
                if (!fb_is_paused())
                    owner_term_render(&term, plane_ptrs, plane_count, status);
            } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                break;
            }
        }

        for (i = 0; i < kbd_count; ++i) {
            int p_i = (pty_idx >= 0 ? 1 : 0) + i;
            if (pfds[p_i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                close(kbds[i].fd);
                kbds[i] = kbds[--kbd_count];
                --i;
                continue;
            }
            if (!(pfds[p_i].revents & POLLIN))
                continue;

            struct input_event ev;
            while (read(kbds[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                char out[16];
                size_t out_len = 0;
                enum owner_key_action act;
                if (ev.type != EV_KEY)
                    continue;
                now = mono_seconds();
                if (ev.value == 1 && owner_wdt_on_input(&wdt, now))
                    (void)write_wdt_action("ping");
                act = owner_kbd_translate(&kbd_state, ev.code, ev.value, out, &out_len);
                if (act == OWNER_ACT_REBOOT_STOCK) {
                    reboot_requested = true;
                    break;
                } else if (act == OWNER_ACT_DUMP_LOG) {
                    trigger_usb_dump(&term);
                } else if (act == OWNER_ACT_BYTES && pty_fd >= 0 && out_len > 0) {
                    (void)write(pty_fd, out, out_len);
                }
            }
        }
    }

    if (pty_fd >= 0)
        close(pty_fd);
    if (shell_pid > 0)
        (void)waitpid(shell_pid, NULL, WNOHANG);
    for (i = 0; i < kbd_count; ++i)
        close(kbds[i].fd);

    owner_term_feed(&term,
                    "\r\n\x1b[33m[owner-fbterm] Session ended. Flushing logs & returning to stock TV...\x1b[0m\r\n",
                    85);
    snprintf(status, sizeof(status),
             "MG186 OWNER KERNEL | RETURNING TO STOCK FIRMWARE...");
    owner_term_render(&term, plane_ptrs, plane_count, status);

    for (i = 0; i < (int)plane_count; ++i) {
        munmap(fbs[i].mem, fbs[i].len);
        close(fbs[i].fd);
    }

    /* Exit code 42 tells PID 1 to trigger immediate controlled reboot to stock. */
    return reboot_requested || child_exited ? 42 : 0;
}
