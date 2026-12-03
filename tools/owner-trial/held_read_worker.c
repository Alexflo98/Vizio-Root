/* SPDX-License-Identifier: MIT
 * Persistent read transport for the owner trial. No module loading or handoff.
 * The ordinary keeper FD stays open in this process and every exec'd reader.
 * Caller-reviewed readers must not daemonize, close that FD or mutate hardware.
 * HELD_READ_SEALED builds bind four immutable private executable copies.
 * Legacy builds do not pin executable contents. Neither freezes driver/DMA.
 */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#ifdef __linux__
#include <sys/sysmacros.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef HELD_READ_SEALED
#include "sealed_readers.h"
static struct sealed_reader reader_copies[4];
static char reader_exec_paths[4][64];
static int hash_slot = -1;
#endif

#define BODY_MAX 8192u
#define OUTPUT_MAX 131072u
#define ERROR_MAX 4096u
#define ARGC_MAX 20u
#define COMMAND_MAX 54u
#define COMMAND_MS 10000u
#ifdef HELD_READ_REHEARSAL
#ifdef HELD_READ_SEALED
#define HELLO "MG186-HELD-READ-SEALED-REHEARSAL-2 "
#else
#define HELLO "MG186-HELD-READ-REHEARSAL-1 "
#endif
#ifndef HELD_READ_REHEARSAL_SESSION_MS
#define HELD_READ_REHEARSAL_SESSION_MS 60000
#endif
#if HELD_READ_REHEARSAL_SESSION_MS <= 0 || HELD_READ_REHEARSAL_SESSION_MS > 60000
#error "Rehearsal may only shorten the production session deadline"
#endif
#define SESSION_MS HELD_READ_REHEARSAL_SESSION_MS
#else
#ifdef HELD_READ_SEALED
#define HELLO "MG186-HELD-READ-SEALED-2 "
#else
#define HELLO "MG186-HELD-READ-1 "
#endif
#define SESSION_MS 60000
#endif
#ifndef HELD_READ_BUSYBOX
#define HELD_READ_BUSYBOX "/bin/busybox"
#endif

enum result { OK, REQUEST, CHILD, DEADLINE, LIMIT, SYSTEM };
static volatile sig_atomic_t stopping;
static void stop_signal(int value) { (void)value; stopping = 1; }

static int64_t now_ms(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) return -1;
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int remaining(int64_t deadline)
{
	int64_t now = now_ms(), left;
	if (stopping || now < 0) return -1;
	left = deadline - now;
	return left <= 0 ? 0 : left > INT_MAX ? INT_MAX : (int)left;
}

static int ready(int fd, short events, int64_t deadline)
{
	struct pollfd p = { fd, events, 0 };
	for (;;) {
		int left = remaining(deadline), rc;
		if (left <= 0) return left;
		rc = poll(&p, 1, left);
		if (rc < 0 && errno == EINTR) continue;
		if (rc < 0 || (rc && (p.revents & (POLLERR | POLLNVAL)))) return -1;
		if (rc) return 1; /* HUP is consumed as EOF by the following read. */
	}
}

/* 1 complete; 0 clean EOF before any byte; -1 error, partial EOF or timeout. */
static int read_exact(int fd, void *data, size_t bytes, int64_t deadline)
{
	unsigned char *p = data;
	size_t done = 0;
	while (done < bytes) {
		ssize_t n;
		if (ready(fd, POLLIN, deadline) <= 0) return -1;
		n = read(fd, p + done, bytes - done);
		if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
		if (n < 0) return -1;
		if (!n) return done ? -1 : 0;
		done += (size_t)n;
	}
	return 1;
}

static int write_exact(const void *data, size_t bytes, int64_t deadline)
{
	const unsigned char *p = data;
	size_t done = 0;
	while (done < bytes) {
		ssize_t n;
		if (ready(STDOUT_FILENO, POLLOUT, deadline) <= 0) return -1;
		n = write(STDOUT_FILENO, p + done, bytes - done);
		if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
		if (n <= 0) return -1;
		done += (size_t)n;
	}
	return 0;
}

static uint32_t get32(const unsigned char *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}
static void put32(unsigned char *p, uint32_t value)
{
	p[0] = value >> 24; p[1] = value >> 16; p[2] = value >> 8; p[3] = value;
}

static int response(unsigned int status, const unsigned char *out, size_t out_n,
	const unsigned char *err, size_t err_n, int64_t deadline)
{
	unsigned char header[12];
	put32(header, status); put32(header + 4, (uint32_t)out_n); put32(header + 8, (uint32_t)err_n);
	return write_exact(header, sizeof(header), deadline) ||
	       write_exact(out, out_n, deadline) || write_exact(err, err_n, deadline);
}

static int valid_run(const char *run)
{
	size_t i;
	if (!run || strlen(run) != 32) return 0;
	for (i = 0; i < 32; ++i)
		if (!((run[i] >= '0' && run[i] <= '9') || (run[i] >= 'a' && run[i] <= 'f'))) return 0;
	return 1;
}

static int complete_text(int fd, char *text, size_t capacity)
{
	size_t used = 0;
	for (;;) {
		ssize_t n = read(fd, text + used, capacity - used);
		if (n < 0 && errno == EINTR && !stopping) continue;
		if (n < 0) return -1;
		if (!n) return (int)used;
		used += (size_t)n;
		if (used == capacity) return -1;
	}
}

static int keeper(const char *run)
{
	struct stat st;
	char actual[161], expected[160];
	int fd, length, flags;
#ifdef HELD_READ_REHEARSAL
	const char *value = getenv("MG186_REHEARSAL_FD");
	char *end;
	long number;
	if (!value || !*value) return -1;
	errno = 0; number = strtol(value, &end, 10);
	if (errno || *end || number < 3 || number > INT_MAX) return -1;
	fd = (int)number;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode)) return -1;
#else
	char device[64];
	int sysfd, count;
	fd = open("/dev/owner_trial_lease", O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 3) { if (fd >= 0) close(fd); return -1; }
	if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || st.st_uid || st.st_gid ||
	    (st.st_mode & 07777) != 0600 || major(st.st_rdev) != 10) goto bad;
	sysfd = open("/sys/class/misc/owner_trial_lease/dev", O_RDONLY | O_NOFOLLOW);
	if (sysfd < 0) goto bad;
	count = complete_text(sysfd, device, sizeof(device)); close(sysfd);
	if (count <= 0) goto bad;
	/* Compare canonical device text directly; no integer parser overflow. */
	length = snprintf(expected, sizeof(expected), "10:%u\n", (unsigned int)minor(st.st_rdev));
	if (length != count || memcmp(expected, device, (size_t)count)) goto bad;
#endif
	flags = fcntl(fd, F_GETFL);
	if (flags < 0 || (flags & O_ACCMODE) != O_RDONLY) goto bad;
	length = complete_text(fd, actual, sizeof(actual));
	if (length < 0) goto bad;
	flags = snprintf(expected, sizeof(expected),
		"profile=mg186-mute-modules-v1\nrun=%s\ntargets=ram_log_probe,mtk_mod\n", run);
	if (length != flags || memcmp(actual, expected, (size_t)length)) goto bad;
	flags = fcntl(fd, F_GETFD);
	if (flags < 0 || fcntl(fd, F_SETFD, flags & ~FD_CLOEXEC)) goto bad;
	return fd;
bad:
	close(fd); return -1;
}

static int canonical_reader(const char *path)
{
	const char *part, *p;
	size_t size = strlen(path);
	if (size <= 5 || size > 192 || strncmp(path, "/tmp/", 5)) return 0;
	part = path + 5;
	for (p = part; ; ++p) {
		unsigned char c = (unsigned char)*p;
		if (c == '/' || !c) {
			size_t n = (size_t)(p - part);
			if (!n || (n == 1 && *part == '.') || (n == 2 && part[0] == '.' && part[1] == '.')) return 0;
			if (!c) return 1;
			part = p + 1;
		} else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
	}
}

static int arguments(char *body, size_t bytes, char **argv, char **executable)
{
	size_t i, count = 0, start = 0;
#ifdef HELD_READ_SEALED
	hash_slot = -1;
#endif
	if (!bytes || body[bytes - 1]) return -1;
	for (i = 0; i < bytes; ++i) {
		unsigned char c = (unsigned char)body[i];
		if (c && (c < 32 || c > 126)) return -1;
		if (!c) {
			if (i == start || count == ARGC_MAX) return -1;
			argv[count++] = body + start; start = i + 1;
		}
	}
	argv[count] = NULL;
#ifdef HELD_READ_SEALED
	if (!strcmp(argv[0], "sha256sum")) {
		if (count != 2) return -1;
		for (i = 0; i < 4; ++i) if (!strcmp(argv[1], reader_copies[i].path)) {
			hash_slot = (int)i; *executable = NULL; return 0;
		}
		return -1;
	}
#endif
	if (!strcmp(argv[0], "cat") || !strcmp(argv[0], "sha256sum") || !strcmp(argv[0], "readlink")) {
		for (i = count + 1; i; --i) argv[i] = argv[i - 1];
		argv[0] = HELD_READ_BUSYBOX; *executable = argv[0];
	} else {
		if (!canonical_reader(argv[0])) return -1;
#ifdef HELD_READ_SEALED
		for (i = 0; i < 4; ++i) if (!strcmp(argv[0], reader_copies[i].path)) {
			/* Explicit proc-fd execution works on stock3.18; no execveat. */
			*executable = reader_exec_paths[i]; return 0;
		}
		return -1;
#else
		*executable = argv[0];
#endif
	}
	return 0;
}

static int nonblock(int fd)
{
	int flags = fcntl(fd, F_GETFL);
	return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

/* Stop the reviewed process group; only the direct child can be reaped here.
 * An uninterruptible task or daemon that escapes its group is not certified
 * stopped. Cleanup itself is bounded; an inherited FD may remain in a child. */
static void stop_child(pid_t child, int *reaped, int *status)
{
	unsigned int i;
	(void)kill(-child, SIGKILL);
	(void)kill(child, SIGKILL);
	for (i = 0; !*reaped && i < 100; ++i) {
		pid_t rc = waitpid(child, status, WNOHANG);
		if (rc == child || (rc < 0 && errno == ECHILD)) { *reaped = 1; break; }
		(void)poll(NULL, 0, 1);
	}
}

static unsigned int execute(char **argv, char *executable, char **environment,
	size_t limit, int64_t deadline, unsigned char *out, size_t *out_n,
	unsigned char *err, size_t *err_n)
{
	int pipes[2][2] = { {-1,-1}, {-1,-1} }, status = 0, reaped = 0;
	unsigned int result = SYSTEM;
	pid_t child;
	struct pollfd fds[2];
	size_t used[2] = {0,0}, caps[2] = {limit,ERROR_MAX};
	unsigned char *buffers[2] = {out,err};
	unsigned int i;
	*out_n = *err_n = 0;
	if (pipe(pipes[0]) || pipe(pipes[1])) goto no_child;
	child = fork();
	if (child < 0) goto no_child;
	if (!child) {
		int nullfd;
		if (setpgid(0, 0)) _exit(126);
		signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL); signal(SIGPIPE, SIG_DFL);
		nullfd = open("/dev/null", O_RDONLY);
		if (nullfd < 0 || dup2(nullfd, STDIN_FILENO) < 0 ||
		    dup2(pipes[0][1], STDOUT_FILENO) < 0 || dup2(pipes[1][1], STDERR_FILENO) < 0) _exit(126);
		if (nullfd > STDERR_FILENO) close(nullfd);
		for (i = 0; i < 2; ++i) { close(pipes[i][0]); close(pipes[i][1]); }
		execve(executable, argv, environment); _exit(127);
	}
	(void)setpgid(child, child);
	for (i = 0; i < 2; ++i) {
		close(pipes[i][1]); pipes[i][1] = -1;
		fds[i].fd = pipes[i][0]; fds[i].events = POLLIN; fds[i].revents = 0;
		if (nonblock(fds[i].fd)) goto terminate;
	}
	for (;;) {
		int left = remaining(deadline), rc;
		if (left <= 0) { result = left ? SYSTEM : DEADLINE; goto terminate; }
		/* Keep the PID unreaped while pipe-owning descendants may remain.
		 * That prevents group cleanup from targeting a reused child PID. */
		if (!reaped && fds[0].fd < 0 && fds[1].fd < 0) {
			pid_t found = waitpid(child, &status, WNOHANG);
			if (found == child) reaped = 1;
			else if (found < 0 && errno != EINTR) goto terminate;
		}
		if (reaped && fds[0].fd < 0 && fds[1].fd < 0) {
			result = WIFEXITED(status) && WEXITSTATUS(status) == 0 && !used[1] ? OK : CHILD;
			break;
		}
		/* Recheck child state even when a child closed both pipes before exit. */
		rc = poll(fds, 2, left > 20 ? 20 : left);
		if (rc < 0 && errno == EINTR) continue;
		if (rc < 0) goto terminate;
		for (i = 0; i < 2; ++i) if (fds[i].fd >= 0 && fds[i].revents) {
			ssize_t n;
			if (fds[i].revents & (POLLERR | POLLNVAL)) goto terminate;
			n = read(fds[i].fd, buffers[i] + used[i], caps[i] + 1 - used[i]);
			if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
			if (n < 0) goto terminate;
			if (!n) { close(fds[i].fd); pipes[i][0] = fds[i].fd = -1; continue; }
			used[i] += (size_t)n;
			if (used[i] > caps[i]) { result = LIMIT; goto terminate; }
		}
	}
	goto finished;
terminate:
	stop_child(child, &reaped, &status);
finished:
	*out_n = used[0] > limit ? limit : used[0];
	*err_n = used[1] > ERROR_MAX ? ERROR_MAX : used[1];
no_child:
	for (i = 0; i < 2; ++i) {
		if (pipes[i][0] >= 0) close(pipes[i][0]);
		if (pipes[i][1] >= 0) close(pipes[i][1]);
	}
	return result;
}

int main(int argc, char **argv)
{
	unsigned char header[12], output[OUTPUT_MAX + 1], error[ERROR_MAX + 1];
	char body[BODY_MAX], *command[ARGC_MAX + 2], *executable;
	char hello[192], fd_env[64], run_env[64];
	char *environment[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", "LC_ALL=C", fd_env, run_env, NULL };
	unsigned int commands = 0;
	int fd, rc, exit_code = 0;
	int64_t start = now_ms(), deadline;
	struct sigaction action;
#ifdef HELD_READ_SEALED
	unsigned int copies = 0, i, j;
	char bundle[65];
	if (argc != 10 || !valid_run(argv[1]) || start < 0) return 2;
	for (i = 0; i < 4; ++i) {
		if (!canonical_reader(argv[2 + 2*i])) return 2;
		for (j = 0; j < i; ++j)
			if (!strcmp(argv[2 + 2*i], argv[2 + 2*j])) return 2;
	}
#else
	if (argc != 2 || !valid_run(argv[1]) || start < 0) return 2;
#endif
	deadline = start + SESSION_MS;
	memset(&action, 0, sizeof(action)); action.sa_handler = stop_signal; sigemptyset(&action.sa_mask);
	if (sigaction(SIGTERM, &action, NULL) || sigaction(SIGINT, &action, NULL) || sigaction(SIGHUP, &action, NULL)) return 2;
	signal(SIGPIPE, SIG_IGN);
	fd = keeper(argv[1]);
	if (fd < 0 || nonblock(STDOUT_FILENO)) { if (fd >= 0) close(fd); return 2; }
	snprintf(fd_env, sizeof(fd_env), "OWNER_TRIAL_LEASE_FD=%d", fd);
	snprintf(run_env, sizeof(run_env), "OWNER_TRIAL_LEASE_RUN=%s", argv[1]);
#ifdef HELD_READ_SEALED
	for (i = 0; i < 4; ++i) {
		if (remaining(deadline) <= 0 || sealed_reader_open(&reader_copies[i], argv[2 + 2*i], argv[3 + 2*i])) {
			exit_code = 2; goto done;
		}
		++copies;
		snprintf(reader_exec_paths[i], sizeof(reader_exec_paths[i]), "/proc/self/fd/%d", reader_copies[i].fd);
	}
	if (sealed_readers_bundle(reader_copies, bundle)) { exit_code = 2; goto done; }
	rc = snprintf(hello, sizeof(hello), HELLO "%s %s\n", argv[1], bundle);
#else
	rc = snprintf(hello, sizeof(hello), HELLO "%s\n", argv[1]);
#endif
	if (write_exact(hello, (size_t)rc, deadline)) { exit_code = 2; goto done; }
	for (;;) {
		uint32_t bytes, cap, timeout;
		unsigned int status;
		size_t out_n = 0, err_n = 0;
		int64_t command_deadline, now;
		rc = read_exact(STDIN_FILENO, header, sizeof(header), deadline);
		if (!rc) break;
		if (rc < 0) { exit_code = 1; break; }
		bytes = get32(header); cap = get32(header + 4); timeout = get32(header + 8);
		if (!timeout || timeout > COMMAND_MS || bytes > BODY_MAX || cap > OUTPUT_MAX ||
		    (!bytes && cap)) status = REQUEST;
		else if (!bytes) status = OK; /* Heartbeat does not consume a command. */
		else if (commands == COMMAND_MAX) status = REQUEST;
		else {
			now = now_ms();
			command_deadline = now + timeout;
			if (command_deadline > deadline) command_deadline = deadline;
			if (now < 0) status = SYSTEM;
			else if (read_exact(STDIN_FILENO, body, bytes, command_deadline) != 1)
				status = remaining(command_deadline) == 0 ? DEADLINE : REQUEST;
			else if (arguments(body, bytes, command, &executable)) status = REQUEST;
			else {
				++commands;
#ifdef HELD_READ_SEALED
				if (hash_slot >= 0) {
					/* These bytes name the sealed copy used for exec, not a
					 * fresh observation of its possibly replaced source path. */
					rc = snprintf((char *)output, sizeof(output), "%s  %s\n",
						reader_copies[hash_slot].sha256, reader_copies[hash_slot].path);
					if (rc < 0 || (unsigned int)rc > cap) status = LIMIT;
					else { out_n = (size_t)rc; status = remaining(command_deadline) > 0 ? OK : DEADLINE; }
				} else
#endif
				status = execute(command, executable, environment, cap, command_deadline, output, &out_n, error, &err_n);
			}
		}
		if (response(status, output, out_n, error, err_n, deadline) || status) { exit_code = 1; break; }
	}
done:
#ifdef HELD_READ_SEALED
	while (copies) sealed_reader_close(&reader_copies[--copies]);
#endif
	close(fd);
	return exit_code;
}
