/* SPDX-License-Identifier: MIT
 * MG186 owner-kernel interactive PID 1 with USB Live OS (ext4 loop rootfs).
 *
 * Sequence:
 *  1. Mount /dev, /proc, /sys, /dev/pts, /tmp.
 *  2. Parse owner_run=<32hex>, owner_trial=<32hex>, optional owner_ip=<cidr>.
 *  3. Load /simplefb.ko, /owner_scanout.ko, /owner_watchdog.ko.
 *  4. Open the proven USB boot logger (OWNER-<run>.LOG + DONE.TXT on MG186.ID).
 *  5. If /usb/owner-os/rootfs.ext4 exists, attach /dev/loop0, mount ext4 at
 *     /mnt/root, and bind-mount /dev, /dev/pts, /proc, /sys, /tmp, /usb.
 *  6. Configure optional Ethernet/USB-Ethernet link if present (non-blocking).
 *  7. Launch embedded owner_fbterm_main() (1080p console + USB HID + shell).
 *  8. On clean exit, unmount USB rootfs + loop0, flush/unmount USB log, and
 *     trigger controlled watchdog reset back to stock Vizio firmware.
 */
#define _GNU_SOURCE
#include "../owner-modules/usb_bootlog.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/loop.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define WDT_ACTION_PATH "/sys/module/owner_watchdog/parameters/action"
#define USB_ROOTFS_IMG  "/usb/owner-os/rootfs.ext4"
#define ROOTFS_MNT      "/mnt/root"
#define ROOTFS_FLAG     "/tmp/owner-rootfs-ready"

#ifdef FBTERM_EMBEDDED
extern int owner_fbterm_main(void);
#endif

static int logfd = -1;
static int loop_fd = -1;
static int img_fd = -1;
static int rootfs_mounted = 0;

static void logmsg(const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (logfd >= 0)
        dprintf(logfd, "<6>owner-interactive-init: %s\n", b);
    dprintf(1, "owner-interactive-init: %s\n", b);
}

static int load_module(const char *path)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC), rc;
    void *p;
    if (fd < 0 || fstat(fd, &st) || st.st_size <= 0 || st.st_size > 16777216) {
        if (fd >= 0) close(fd);
        logmsg("load %s: open/stat failed errno=%d", path, errno);
        return -1;
    }
    p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        return -1;
    rc = (int)syscall(SYS_init_module, p, (unsigned long)st.st_size, "");
    logmsg("load %s: rc=%d errno=%d", path, rc, rc ? errno : 0);
    munmap(p, (size_t)st.st_size);
    return rc;
}

static int parse_cmdline_param(const char *key, char *out, size_t out_sz)
{
    char buf[2048];
    size_t klen = strlen(key);
    int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    char *p;

    if (fd < 0)
        return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';

    p = buf;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n')
            ++p;
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *val = p + klen + 1;
            size_t len = 0;
            while (val[len] && val[len] != ' ' && val[len] != '\t' && val[len] != '\n')
                ++len;
            if (len > 0 && len < out_sz) {
                memcpy(out, val, len);
                out[len] = '\0';
                return 0;
            }
            return -1;
        }
        while (*p && *p != ' ' && *p != '\t' && *p != '\n')
            ++p;
    }
    return -1;
}

static void write_done_txt(const char *trial, const char *run, int has_rootfs)
{
    FILE *fp = fopen("/usb/DONE.TXT", "wb");
    if (!fp)
        return;
    fprintf(fp,
            "MG186 early userspace complete\nPID=1\ntrial=%s\nrun=%s\nmode=%s\n",
            trial, run, has_rootfs ? "usb-live-os" : "interactive");
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
}

static int mount_usb_rootfs(void)
{
    struct stat st;
    struct loop_info64 li;
    static const char *const binds[] = { "dev", "dev/pts", "proc", "sys", "tmp", "usb" };
    size_t i;

    if (stat(USB_ROOTFS_IMG, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 4 * 1024 * 1024)
        return -1;

    mkdir("/mnt", 0755);
    mkdir(ROOTFS_MNT, 0755);

    img_fd = open(USB_ROOTFS_IMG, O_RDWR | O_CLOEXEC);
    if (img_fd < 0) {
        logmsg("usb-rootfs: open %s failed errno=%d", USB_ROOTFS_IMG, errno);
        return -1;
    }
    loop_fd = open("/dev/loop0", O_RDWR | O_CLOEXEC);
    if (loop_fd < 0) {
        logmsg("usb-rootfs: open /dev/loop0 failed errno=%d", errno);
        close(img_fd);
        img_fd = -1;
        return -1;
    }
    if (ioctl(loop_fd, LOOP_SET_FD, img_fd) < 0) {
        logmsg("usb-rootfs: LOOP_SET_FD failed errno=%d", errno);
        goto fail;
    }
    memset(&li, 0, sizeof(li));
    snprintf((char *)li.lo_file_name, sizeof(li.lo_file_name), "%s", USB_ROOTFS_IMG);
    (void)ioctl(loop_fd, LOOP_SET_STATUS64, &li);

    if (mount("/dev/loop0", ROOTFS_MNT, "ext4", MS_NOATIME, NULL) != 0) {
        logmsg("usb-rootfs: mount ext4 failed errno=%d", errno);
        (void)ioctl(loop_fd, LOOP_CLR_FD, 0);
        goto fail;
    }
    rootfs_mounted = 1;

    for (i = 0; i < sizeof(binds) / sizeof(binds[0]); ++i) {
        char src[64], dst[128];
        snprintf(src, sizeof(src), "/%s", binds[i]);
        snprintf(dst, sizeof(dst), "%s/%s", ROOTFS_MNT, binds[i]);
        mkdir(dst, 0755);
        if (mount(src, dst, NULL, MS_BIND, NULL) != 0)
            logmsg("usb-rootfs: bind %s -> %s errno=%d", src, dst, errno);
    }

    {
        int f = open(ROOTFS_FLAG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (f >= 0) {
            (void)write(f, ROOTFS_MNT "\n", strlen(ROOTFS_MNT) + 1);
            close(f);
        }
    }
    logmsg("usb-rootfs: READY mounted %s (%lld MiB) at %s",
           USB_ROOTFS_IMG, (long long)(st.st_size / (1024 * 1024)), ROOTFS_MNT);
    return 0;

fail:
    if (loop_fd >= 0) { close(loop_fd); loop_fd = -1; }
    if (img_fd >= 0) { close(img_fd); img_fd = -1; }
    return -1;
}

static void unmount_usb_rootfs(void)
{
    static const char *const binds[] = { "usb", "tmp", "sys", "proc", "dev/pts", "dev" };
    size_t i;

    if (!rootfs_mounted)
        return;
    unlink(ROOTFS_FLAG);
    sync();
    for (i = 0; i < sizeof(binds) / sizeof(binds[0]); ++i) {
        char dst[128];
        snprintf(dst, sizeof(dst), "%s/%s", ROOTFS_MNT, binds[i]);
        (void)umount2(dst, MNT_DETACH);
    }
    if (umount(ROOTFS_MNT) != 0)
        (void)umount2(ROOTFS_MNT, MNT_DETACH);
    rootfs_mounted = 0;
    if (loop_fd >= 0) {
        (void)ioctl(loop_fd, LOOP_CLR_FD, 0);
        close(loop_fd);
        loop_fd = -1;
    }
    if (img_fd >= 0) {
        close(img_fd);
        img_fd = -1;
    }
    logmsg("usb-rootfs: cleanly unmounted and loop0 detached");
}

static void copy_file_simple(const char *src, const char *dst, mode_t mode)
{
    int in_fd = open(src, O_RDONLY | O_CLOEXEC);
    int out_fd;
    char buf[8192];
    ssize_t n;
    if (in_fd < 0)
        return;
    out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (out_fd < 0) {
        close(in_fd);
        return;
    }
    while ((n = read(in_fd, buf, sizeof(buf))) > 0) {
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out_fd, buf + off, (size_t)(n - off));
            if (w <= 0)
                break;
            off += w;
        }
    }
    close(out_fd);
    close(in_fd);
}

static void copy_dir_files(const char *src_dir, const char *dst_dir, mode_t mode)
{
    DIR *d = opendir(src_dir);
    struct dirent *de;
    if (!d)
        return;
    mkdir(dst_dir, 0755);
    while ((de = readdir(d)) != NULL) {
        char sp[256], dp[256];
        struct stat st;
        if (de->d_name[0] == '.')
            continue;
        snprintf(sp, sizeof(sp), "%s/%.120s", src_dir, de->d_name);
        snprintf(dp, sizeof(dp), "%s/%.120s", dst_dir, de->d_name);
        if (stat(sp, &st) == 0 && S_ISREG(st.st_mode))
            copy_file_simple(sp, dp, mode);
    }
    closedir(d);
}

static void setup_optional_wifi_modules(void)
{
    struct stat st;
    if (stat("/usb/owner-os/wifi/mt7662u_sta.ko", &st) != 0)
        return;
    mkdir("/lib", 0755);
    mkdir("/lib/firmware", 0755);
    mkdir("/etc", 0755);
    mkdir("/etc/Wireless", 0755);
    mkdir("/etc/Wireless/RT2870STA", 0755);
    copy_dir_files("/usb/owner-os/wifi/firmware", "/lib/firmware", 0644);
    copy_dir_files("/usb/owner-os/wifi/RT2870STA", "/etc/Wireless/RT2870STA", 0644);
    if (stat("/usb/owner-os/wifi/mtprealloc.ko", &st) == 0)
        (void)load_module("/usb/owner-os/wifi/mtprealloc.ko");
    if (load_module("/usb/owner-os/wifi/mt7662u_sta.ko") == 0)
        logmsg("wifi: mt7662u_sta.ko READY (802.11ac WLAN)");
    else
        logmsg("wifi: mt7662u_sta.ko failed to load (continuing without Wi-Fi)");
}

static void setup_optional_network(const char *owner_ip, int has_rootfs)
{
    pid_t pid;

    if (has_rootfs) {
        struct stat st;
        if (stat("/usb/owner-os/authorized_keys", &st) == 0 && st.st_size > 0) {
            mkdir(ROOTFS_MNT "/root", 0700);
            mkdir(ROOTFS_MNT "/root/.ssh", 0700);
            copy_file_simple("/usb/owner-os/authorized_keys",
                             ROOTFS_MNT "/root/.ssh/authorized_keys", 0600);
        }
    }

    pid = fork();
    if (pid != 0)
        return;

    if (has_rootfs && access(ROOTFS_MNT "/usr/local/bin/owner-net-up.sh", X_OK) == 0 &&
        chroot(ROOTFS_MNT) == 0 && chdir("/") == 0) {
        setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);
        execl("/bin/sh", "sh", "/usr/local/bin/owner-net-up.sh",
              owner_ip ? owner_ip : "", (char *)NULL);
        _exit(0);
    }

    execl("/bin/sh", "sh", "-c",
          "ip link set lo up 2>/dev/null || ifconfig lo 127.0.0.1 up 2>/dev/null; "
          "for iface in wlan0 usb0 eth0; do "
          "  if [ -d /sys/class/net/$iface ]; then "
          "    ip link set $iface up 2>/dev/null || ifconfig $iface up 2>/dev/null; "
          "    if [ -n \"$1\" ]; then "
          "      ip addr add \"$1\" dev $iface 2>/dev/null || true; "
          "      echo \"$1\" > /tmp/owner-net-ip; "
          "    fi; "
          "  fi; "
          "done",
          "sh", owner_ip ? owner_ip : "", (char *)NULL);
    _exit(0);
}

static void trigger_stock_reboot(void)
{
    int fd = open(WDT_ACTION_PATH, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)write(fd, "reboot\n", 7);
        close(fd);
    }
}

int main(void)
{
    char trial[64] = {0};
    char run[64] = {0};
    char owner_ip[64] = {0};
    int usb_ok = 0;
    int has_rootfs = 0;
    pid_t pid;
    int status = 0;

    if (getpid() != 1)
        return 1;

    mkdir("/dev", 0755);
    mkdir("/proc", 0555);
    mkdir("/sys", 0555);
    mkdir("/tmp", 01777);

    (void)mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, NULL);
    mkdir("/dev/pts", 0755);
    (void)mount("devpts", "/dev/pts", "devpts", MS_NOSUID | MS_NOEXEC, "gid=0,mode=0620");
    (void)mount("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL);
    (void)mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, "size=32m");

    logfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    logmsg("PID 1 entered; MG186 USB Live OS owner kernel (zero flash writes)");

    (void)parse_cmdline_param("owner_trial", trial, sizeof(trial));
    (void)parse_cmdline_param("owner_run", run, sizeof(run));
    (void)parse_cmdline_param("owner_ip", owner_ip, sizeof(owner_ip));
    logmsg("params: trial=%s run=%s ip=%s",
           trial[0] ? trial : "(none)",
           run[0] ? run : "(none)",
           owner_ip[0] ? owner_ip : "(none)");

    if (load_module("/simplefb.ko") == 0 && load_module("/owner_scanout.ko") == 0)
        logmsg("display modules READY");
    else
        logmsg("display modules FAILED; continuing with USB logging");

    (void)load_module("/owner_watchdog.ko");

    if (strlen(trial) == 32 && strlen(run) == 32) {
        if (owner_usb_log_begin(trial, run) == 0) {
            usb_ok = 1;
            /* usb_bootlog.h mounts /sys read-only; remount RW so owner_watchdog pings work. */
            (void)mount(NULL, "/sys", NULL, MS_REMOUNT | MS_NODEV | MS_NOSUID | MS_NOEXEC, NULL);
            has_rootfs = (mount_usb_rootfs() == 0);
            setup_optional_wifi_modules();
            write_done_txt(trial, run, has_rootfs);
            (void)owner_usb_log_snapshot();
            logmsg("USB boot log active: OWNER-%s.LOG (usb_rootfs=%d)", run, has_rootfs);
        } else {
            logmsg("USB boot log unavailable (errno=%d); RAM log still active", errno);
        }
    }

    setup_optional_network(owner_ip, has_rootfs);

    pid = fork();
    if (pid == 0) {
#ifdef FBTERM_EMBEDDED
        _exit(owner_fbterm_main());
#else
        execl("/bin/owner-fbterm", "owner-fbterm", (char *)NULL);
        _exit(127);
#endif
    }
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
        logmsg("owner-fbterm exited status=%d", status);
    }

    unmount_usb_rootfs();

    if (usb_ok) {
        (void)owner_usb_log_snapshot();
        (void)owner_usb_log_end();
        logmsg("USB boot log flushed and unmounted cleanly");
    }

    if (WIFEXITED(status) && WEXITSTATUS(status) == 42) {
        logmsg("controlled exit back to stock firmware");
        if (logfd >= 0) close(logfd);
        sync();
        trigger_stock_reboot();
    }

    for (;;)
        pause();
}
