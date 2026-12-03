/* USB boot evidence for owner PID 1; requires a unique, preselected MG186.ID. */
#ifndef OWNER_USB_BOOTLOG_H
#define OWNER_USB_BOOTLOG_H
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static const unsigned long owner_usb_mount_flags = MS_NODEV | MS_NOSUID | MS_NOEXEC;

/* Partitions have a block disk as their parent. Walk to the USB device. */
static int owner_is_usb_block_device(const char *name)
{
    char entry[sizeof("/sys/class/block/") + NAME_MAX], path[PATH_MAX];
    snprintf(entry, sizeof(entry), "/sys/class/block/%s", name);
    if (!realpath(entry, path))
        return 0;
    char *slash;
    while ((slash = strrchr(path, '/')) && slash != path) {
        int dir = open(path, O_RDONLY | O_DIRECTORY);
        if (dir >= 0) {
            char subsystem[PATH_MAX];
            ssize_t n = readlinkat(dir, "subsystem", subsystem, sizeof(subsystem) - 1);
            int usb = 0;
            if (n > 0 && faccessat(dir, "idVendor", F_OK, 0) == 0) {
                subsystem[n] = 0;
                const char *last = strrchr(subsystem, '/');
                usb = last && strcmp(last, "/usb") == 0;
            }
            close(dir);
            if (usb)
                return 1;
        }
        *slash = 0;
    }
    return 0;
}

/* Require the exact trial ID plus newline, including end of file. */
static int owner_matches_trial(const char *trial)
{
    char data[34];
    FILE *fp = fopen("/usb/MG186.ID", "rb");
    if (!fp)
        return 0;
    size_t size = fread(data, 1, sizeof(data), fp);
    int match = !ferror(fp) && size == 33 && data[32] == '\n' &&
                memcmp(data, trial, 32) == 0;
    fclose(fp);
    return match;
}

/* Returns one match, zero while devices enumerate, or -1 on a fatal error. */
static int owner_find_volume(char *selected, const char *trial)
{
    DIR *blocks = opendir("/sys/class/block");
    if (!blocks)
        return -1;
    struct dirent *entry;
    int found = 0;
    while ((entry = readdir(blocks)) != NULL) {
        if (entry->d_name[0] == '.' || !owner_is_usb_block_device(entry->d_name))
            continue;
        char device[sizeof("/dev/") + NAME_MAX];
        snprintf(device, sizeof(device), "/dev/%s", entry->d_name);
        if (mount(device, "/usb", "vfat", owner_usb_mount_flags | MS_RDONLY, NULL) < 0)
            continue;
        int match = owner_matches_trial(trial);
        if (umount("/usb") < 0) {
            perror("unmount USB discovery volume");
            found = -1;
            break;
        }
        if (match) {
            if (found) {
                fputs("Multiple USB volumes have the same trial ID.\n", stderr);
                found = -1;
                break;
            }
            strcpy(selected, device);
            found = 1;
        }
    }
    closedir(blocks);
    return found;
}

static int owner_usb_fd = -1, owner_kmsg_fd = -1;
static int owner_usb_mounted, owner_sys_mounted;

static int owner_write_all(int fd, const char *p, size_t n)
{
    while (n) {
        ssize_t wrote = write(fd, p, n);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) return -1;
        p += wrote;
        n -= (size_t)wrote;
    }
    return 0;
}

/* The same nonblocking reader advances across snapshots without duplicates. */
static int owner_usb_log_snapshot(void)
{
    char data[8192];
    if (owner_usb_fd < 0 || owner_kmsg_fd < 0) return -1;
    size_t total = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        ssize_t n = read(owner_kmsg_fd, data, sizeof(data));
        if (n < 0 && errno == EINTR) { --i; continue; }
        if (n < 0 && errno == EAGAIN) return fsync(owner_usb_fd);
        if (n <= 0 || (total += (size_t)n) > 262144 ||
            owner_write_all(owner_usb_fd, data, (size_t)n)) return -1;
    }
    /* A bounded diagnostic must not spend the entire watchdog window logging. */
    errno = EOVERFLOW;
    return -1;
}

static int owner_usb_log_end(void)
{
    int bad = 0;
    if (owner_usb_fd >= 0) {
        if (owner_usb_log_snapshot() || fsync(owner_usb_fd)) bad = 1;
        if (close(owner_usb_fd)) bad = 1;
        owner_usb_fd = -1;
    }
    if (owner_kmsg_fd >= 0) { close(owner_kmsg_fd); owner_kmsg_fd = -1; }
    if (owner_usb_mounted) {
        if (umount("/usb")) bad = 1;
        else owner_usb_mounted = 0;
    }
    if (owner_sys_mounted) {
        if (umount("/sys")) bad = 1;
        else owner_sys_mounted = 0;
    }
    return bad ? -1 : 0;
}

static int owner_usb_log_begin(const char *trial, const char *run)
{
    char selected[sizeof("/dev/") + NAME_MAX], file[80], header[160];
    struct statvfs fs;
    if (strlen(trial) != 32 || strspn(trial, "0123456789abcdef") != 32 ||
        strlen(run) != 32 || strspn(run, "0123456789abcdef") != 32) return -1;
    if (mount("sysfs", "/sys", "sysfs", MS_RDONLY | MS_NODEV | MS_NOSUID | MS_NOEXEC, NULL))
        return -1;
    owner_sys_mounted = 1;
    if (mkdir("/usb", 0700) && errno != EEXIST) goto fail;
    int found = 0;
    for (unsigned attempt = 0; attempt < 60; ++attempt) {
        found = owner_find_volume(selected, trial);
        if (found != 0) break;
        usleep(250000);
    }
    if (found != 1 || mount(selected, "/usb", "vfat", owner_usb_mount_flags | MS_RDONLY, NULL))
        goto fail;
    owner_usb_mounted = 1;
    if (statvfs("/usb", &fs) || !(fs.f_flag & ST_RDONLY) || !owner_matches_trial(trial)) goto fail;
    owner_kmsg_fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (owner_kmsg_fd < 0) goto fail;
    if (mount(NULL, "/usb", NULL, owner_usb_mount_flags | MS_REMOUNT, NULL)) goto fail;
    snprintf(file, sizeof(file), "/usb/OWNER-%s.LOG", run);
    owner_usb_fd = open(file, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (owner_usb_fd < 0) goto fail;
    int n = snprintf(header, sizeof(header), "OWNER USB BOOT LOG\nrun=%s\nusb_trial=%s\n", run, trial);
    if (n <= 0 || n >= (int)sizeof(header) || owner_write_all(owner_usb_fd, header, (size_t)n) ||
        owner_usb_log_snapshot()) goto fail;
    return 0;
fail:
    owner_usb_log_end();
    return -1;
}

#endif
