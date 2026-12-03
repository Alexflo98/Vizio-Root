// SPDX-License-Identifier: MIT
/* Dedicated RAM-only PID 1. USB evidence must be ready before the one-shot
 * digital mute module load. usb-log-run.h is generated privately per trial. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#ifndef OWNER_MUTE_DIAG_INIT_TEST
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include "usb_bootlog.h"
#include "usb-log-run.h"
#endif

#define OWNER_MUTE_DIAG_MODULE "/owner_mute_diag.ko"
#define OWNER_MUTE_DIAG_PARAMETERS "arm=1"
#define OWNER_MUTE_DIAG_MODULE_LIMIT 1048576

static int logfd = -1;

static void logmsg(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (logfd >= 0)
		dprintf(logfd, "<6>owner-mute-diag-init: %s\n", line);
	dprintf(1, "owner-mute-diag-init: %s\n", line);
}

static int load_diagnostic(void)
{
	struct stat st;
	void *image;
	int fd, rc = -1, error, attempted = 0;
	fd = open(OWNER_MUTE_DIAG_MODULE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0) {
		error = errno;
		goto result;
	}
	if (fstat(fd, &st)) {
		error = errno;
		close(fd);
		goto result;
	}
	if (!S_ISREG(st.st_mode) || st.st_size <= 0 ||
	    st.st_size > OWNER_MUTE_DIAG_MODULE_LIMIT) {
		error = st.st_size > OWNER_MUTE_DIAG_MODULE_LIMIT ? EFBIG : EINVAL;
		close(fd);
		goto result;
	}
	image = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	error = errno;
	close(fd);
	if (image == MAP_FAILED)
		goto result;
	/* off_t can be 64-bit on ARM musl; the syscall size argument is one word. */
	attempted = 1;
	rc = (int)syscall(SYS_init_module, image, (unsigned long)st.st_size,
		OWNER_MUTE_DIAG_PARAMETERS);
	error = rc ? errno : 0;
	munmap(image, (size_t)st.st_size);
result:
	logmsg("init_module attempted=%d rc=%d errno=%d", attempted, rc, error);
	return attempted && rc == 0;
}

int main(void)
{
	int rc, error, usb_ready = 0, module_loaded = 0;
	if (getpid() != 1)
		return 1;
	if (mkdir("/dev", 0755) && errno != EEXIST) {
		logmsg("dev directory setup failed errno=%d", errno);
		goto finish;
	}
	if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, NULL)) {
		logmsg("devtmpfs setup failed errno=%d", errno);
		goto finish;
	}
	logfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (logfd < 0) {
		logmsg("kernel log setup failed errno=%d", errno);
		goto finish;
	}
	logmsg("BEGIN run=%s; bounded digital mute register diagnostic; watchdog remains armed", OWNER_LOG_RUN);
	if (mkdir("/sys", 0755) && errno != EEXIST) {
		logmsg("sys directory setup failed errno=%d", errno);
		goto finish;
	}
	rc = owner_usb_log_begin(OWNER_USB_TRIAL, OWNER_LOG_RUN);
	error = rc ? errno : 0;
	logmsg("USB log setup rc=%d errno=%d", rc, error);
	if (rc)
		goto finish;
	usb_ready = 1;
	module_loaded = load_diagnostic();
finish:
	logmsg("RESULT module_loaded=%d; register/pad checks do not prove electrical/acoustic mute", module_loaded);
	if (usb_ready) {
		rc = owner_usb_log_snapshot();
		error = rc ? errno : 0;
		logmsg("USB snapshot rc=%d errno=%d", rc, error);
	}
	logmsg("FINAL run=%s module_loaded=%d", OWNER_LOG_RUN, module_loaded);
	if (usb_ready) {
		rc = owner_usb_log_end();
		error = rc ? errno : 0;
		logmsg("USB log close rc=%d errno=%d", rc, error);
	}
	if (logfd >= 0) {
		close(logfd);
		logfd = -1;
	}
	/* Never unload the module, feed/disarm the watchdog, reboot, or exit PID 1.
	 * A loaded module may retain pin ownership until watchdog recovery. */
	for (;;)
		pause();
}
