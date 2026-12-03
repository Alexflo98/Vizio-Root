#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
int main(void) {
    char buffer[65536];
    int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
    if (fd < 0 || lseek(fd, 0, SEEK_END) < 0) { perror("kmsg open/seek"); return 1; }
    puts("RECORDER_READY"); fflush(stdout);
    time_t until = time(NULL) + 180;
    while (time(NULL) < until) {
        ssize_t length = read(fd, buffer, sizeof(buffer));
        if (length > 0) {
            if (fwrite(buffer, 1, length, stdout) != (size_t)length || fflush(stdout)) return 1;
        } else if (length < 0 && errno != EAGAIN && errno != EPIPE && errno != EINTR) {
            perror("kmsg read"); return 1;
        } else usleep(20000);
    }
    close(fd);
    return 0;
}
