// SPDX-License-Identifier: MIT
/* RAM-only PID 1: log one read-only clock probe, then await the armed watchdog.
 * usb-log-run.h is generated privately with fresh volume/run identifiers. */
#define _GNU_SOURCE
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include "usb_bootlog.h"
#include "usb-log-run.h"

static int logfd = -1;

static void logmsg(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (logfd >= 0)
		dprintf(logfd, "<6>owner-clock-init: %s\n", line);
	dprintf(1, "owner-clock-init: %s\n", line);
}

static int load_probe(void)
{
	struct stat st;
	void *image;
	int fd, rc, error;
	fd = open("/owner_clock_status.ko", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > 1048576) {
		close(fd);
		return -1;
	}
	image = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (image == MAP_FAILED)
		return -1;
	/* off_t is 64-bit on ARM musl; this variadic syscall needs one word. */
	rc = syscall(SYS_init_module, image, (unsigned long)st.st_size, "");
	error = rc ? errno : 0;
	munmap(image, st.st_size);
	logmsg("init_module rc=%d errno=%d", rc, error);
	return rc;
}

int main(void)
{
	int rc;
	if (getpid() != 1)
		return 1;
	mkdir("/dev", 0755);
	if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, NULL))
		goto wait;
	logfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	logmsg("BEGIN read-only meter snapshot run=%s; watchdog remains armed", OWNER_LOG_RUN);
	rc = owner_usb_log_begin(OWNER_USB_TRIAL, OWNER_LOG_RUN);
	logmsg("USB log setup rc=%d", rc);
	rc = load_probe();
	logmsg("RESULT module=%s; raw observations only", rc ? "FAILED" : "LOADED");
	owner_usb_log_snapshot();
	logmsg("FINAL run=%s", OWNER_LOG_RUN);
	rc = owner_usb_log_end();
	logmsg("USB log close rc=%d; awaiting watchdog recovery", rc);
	if (logfd >= 0)
		close(logfd);
wait:
	/* Never feed/disarm the watchdog, request software reboot or exit PID 1. */
	for (;;)
		pause();
}
