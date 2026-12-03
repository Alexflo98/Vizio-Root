/* SPDX-License-Identifier: MIT
 * Host-only PID 1 control-flow test; no mounts, syscalls, USB or watchdog IO.
 * Build: cc -std=c11 -Wall -Wextra -Werror -pedantic -O1 -g
 *   -fsanitize=address,undefined -fno-omit-frame-pointer
 *   tools/owner-modules/test_mute_diag_init.c -o /tmp/test-mute-diag-init
 * Run: /tmp/test-mute-diag-init
 * Fixed hexadecimal strings below are synthetic fixtures, not device bindings.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define OWNER_MUTE_DIAG_INIT_TEST 1
#define OWNER_LOG_RUN "0123456789abcdef0123456789abcdef"
#define OWNER_USB_TRIAL "fedcba9876543210fedcba9876543210"
#define MS_NOSUID 2
#define SYS_init_module 128

static jmp_buf finish;
static int pid, failure, module_opened, mapping_live, usb_ready;
static unsigned int calls, setup_calls, begin_calls, snapshot_calls, end_calls;
static unsigned int syscall_calls, pause_calls, closes, module_closes, unmapped, cases;
static char logs[16384], sequence[128];
static unsigned int sequence_count;
static unsigned char module_image[100];
enum { DEV_DIRECTORY = 1, DEV_MOUNT, KMSG_OPEN, SYS_DIRECTORY, USB_BEGIN,
       MODULE_OPEN, MODULE_STAT, MODULE_EMPTY, MODULE_BIG, MODULE_NOT_REGULAR,
       MODULE_MAP, MODULE_SYSCALL, SNAPSHOT, USB_END, EXISTING_DIRECTORIES };
static void note(char kind)
{ assert(sequence_count < sizeof(sequence)); sequence[sequence_count++] = kind; ++calls; }
static int test_getpid(void) { note('p'); return pid; }
static int test_mkdir(const char *path, mode_t mode)
{
    int dev = !strcmp(path, "/dev");
    assert((dev || !strcmp(path, "/sys")) && mode == 0755);
    note(dev ? 'd' : 's'); ++setup_calls;
    if (failure == (dev ? DEV_DIRECTORY : SYS_DIRECTORY) || failure == EXISTING_DIRECTORIES) {
        errno = failure == EXISTING_DIRECTORIES ? EEXIST : EACCES; return -1;
    }
    return 0;
}
static int test_mount(const char *from, const char *to, const char *type, unsigned long flags, const void *data)
{
    assert(!strcmp(from, "devtmpfs") && !strcmp(to, "/dev") && !strcmp(type, "devtmpfs"));
    assert(flags == MS_NOSUID && !data); note('m'); ++setup_calls;
    if (failure == DEV_MOUNT) { errno = ENODEV; return -1; } return 0;
}
static int test_open(const char *path, int flags, ...)
{
    if (!strcmp(path, "/dev/kmsg")) {
        assert(flags == (O_WRONLY | O_CLOEXEC)); note('k');
        if (failure == KMSG_OPEN) { errno = EACCES; return -1; } return 10;
    }
    assert(!strcmp(path, "/owner_mute_diag.ko") && usb_ready);
    assert(flags == (O_RDONLY | O_CLOEXEC | O_NOFOLLOW)); note('o');
    if (failure == MODULE_OPEN) { errno = ENOENT; return -1; }
    module_opened = 1; return 11;
}
static int test_fstat(int fd, struct stat *st)
{
    assert(fd == 11 && module_opened && usb_ready); note('f');
    if (failure == MODULE_STAT) { errno = EIO; return -1; }
    memset(st, 0, sizeof(*st)); st->st_mode = S_IFREG | 0644; st->st_size = sizeof(module_image);
    if (failure == MODULE_EMPTY) st->st_size = 0;
    if (failure == MODULE_BIG) st->st_size = 1048577;
    if (failure == MODULE_NOT_REGULAR) st->st_mode = S_IFDIR | 0755;
    return 0;
}
static void *test_mmap(void *address, size_t bytes, int prot, int flags, int fd, off_t offset)
{
    assert(!address && bytes == sizeof(module_image) && prot == PROT_READ && flags == MAP_PRIVATE);
    assert(fd == 11 && !offset && module_opened && usb_ready); note('a');
    if (failure == MODULE_MAP) { errno = ENOMEM; return MAP_FAILED; }
    mapping_live = 1; return module_image;
}
static int test_munmap(void *address, size_t bytes)
{
    assert(address == module_image && bytes == sizeof(module_image) && mapping_live);
    mapping_live = 0; ++unmapped; note('u'); errno = EBUSY; return 0;
}
static int test_close(int fd)
{
    assert(fd == 10 || fd == 11); ++closes; note('c'); errno = EBADF;
    if (fd == 11) { assert(module_opened); module_opened = 0; ++module_closes; }
    return 0;
}
static long test_syscall(long number, ...)
{
    va_list ap; const void *image; unsigned long bytes; const char *parameters;
    assert(number == SYS_init_module && usb_ready && begin_calls == 1 && mapping_live && !module_opened);
    va_start(ap, number); image = va_arg(ap, const void *); bytes = va_arg(ap, unsigned long);
    parameters = va_arg(ap, const char *); va_end(ap);
    assert(image == module_image && bytes == sizeof(module_image));
    assert(!strcmp(parameters, "arm=1"));
    assert(!syscall_calls); ++syscall_calls; note('i');
    if (failure == MODULE_SYSCALL) { errno = EIO; return -1; } return 0;
}
static int test_dprintf(int fd, const char *format, ...)
{
    va_list ap; int n; size_t used = strlen(logs);
    assert(fd == 1 || fd == 10);
    va_start(ap, format); n = vsnprintf(logs + used, sizeof(logs) - used, format, ap); va_end(ap);
    assert(n >= 0 && (size_t)n < sizeof(logs) - used); return n;
}
static int owner_usb_log_begin(const char *trial, const char *run)
{
    assert(!strcmp(trial, OWNER_USB_TRIAL) && !strcmp(run, OWNER_LOG_RUN));
    assert(strstr(logs, "BEGIN") && !syscall_calls); ++begin_calls; note('b');
    if (failure == USB_BEGIN) { errno = EIO; return -1; }
    usb_ready = 1; return 0;
}
static int owner_usb_log_snapshot(void)
{
    assert(usb_ready && begin_calls == 1); ++snapshot_calls; note('n');
    assert(strstr(logs, "RESULT module_loaded="));
    if (failure == SNAPSHOT) { errno = EIO; return -1; } return 0;
}
static int owner_usb_log_end(void)
{
    assert(usb_ready && strstr(logs, "FINAL run=")); ++end_calls; note('e'); usb_ready = 0;
    if (failure == USB_END) { errno = EIO; return -1; } return 0;
}
static int test_pause(void)
{
    assert(!module_opened && !mapping_live && !usb_ready); ++pause_calls;
    if (pause_calls == 3) longjmp(finish, 1);
    errno = EINTR; return -1;
}
#define getpid test_getpid
#define mkdir test_mkdir
#define mount test_mount
#define open test_open
#define fstat test_fstat
#define mmap test_mmap
#define munmap test_munmap
#define close test_close
#define syscall test_syscall
#define dprintf test_dprintf
#define pause test_pause
#define main diagnostic_init_main
#include "mute_diag_init.c"
#undef main

static void reset(int fail)
{
    pid = 1; failure = fail; module_opened = mapping_live = usb_ready = 0;
    calls = setup_calls = begin_calls = snapshot_calls = end_calls = syscall_calls = 0;
    pause_calls = closes = module_closes = unmapped = sequence_count = 0;
    memset(logs, 0, sizeof(logs)); memset(sequence, 0, sizeof(sequence)); logfd = -1;
}
int main(void)
{
    unsigned int fail;
    reset(0); pid = 2; assert(diagnostic_init_main() == 1);
    assert(calls == 1 && !setup_calls && !begin_calls && !syscall_calls && !pause_calls); ++cases;
    for (fail = 0; fail <= EXISTING_DIRECTORIES; ++fail) {
        int expect_load = fail == 0 || fail >= SNAPSHOT;
        int expect_attempt = expect_load || fail == MODULE_SYSCALL;
        reset((int)fail);
        if (!setjmp(finish)) { diagnostic_init_main(); assert(!"PID 1 returned"); }
        assert(pause_calls == 3 && !module_opened && !mapping_live && !usb_ready);
        assert(syscall_calls == (unsigned int)expect_attempt && unmapped == syscall_calls);
        assert(strstr(logs, expect_load ? "RESULT module_loaded=1" : "RESULT module_loaded=0"));
        assert(strstr(logs, "register/pad checks do not prove electrical/acoustic mute"));
        assert(strstr(logs, "FINAL run="));
        if (begin_calls) assert(strstr(logs, "bounded digital mute register diagnostic; watchdog remains armed"));
        assert(!strstr(logs, "calibration") && !strstr(logs, "source=3") && !strstr(logs, "max_polls"));
        assert(begin_calls == (fail >= DEV_DIRECTORY && fail <= SYS_DIRECTORY ? 0u : 1u));
        assert(snapshot_calls == (fail >= DEV_DIRECTORY && fail <= USB_BEGIN ? 0u : 1u));
        assert(end_calls == snapshot_calls);
        if (fail == MODULE_SYSCALL) assert(strstr(logs, "init_module attempted=1 rc=-1 errno=5"));
        if (fail == MODULE_MAP) assert(strstr(logs, "init_module attempted=0 rc=-1 errno=12"));
        if (fail == MODULE_STAT) assert(strstr(logs, "init_module attempted=0 rc=-1 errno=5"));
        if (fail == MODULE_BIG) assert(strstr(logs, "init_module attempted=0 rc=-1 errno=27"));
        if (fail == MODULE_EMPTY || fail == MODULE_NOT_REGULAR)
            assert(strstr(logs, "init_module attempted=0 rc=-1 errno=22"));
        if (expect_load) assert(strstr(logs, "init_module attempted=1 rc=0 errno=0"));
        ++cases;
    }
    printf("PASS: %u PID1 logging/load/failure cases; all syscalls modeled\n", cases);
    return 0;
}
