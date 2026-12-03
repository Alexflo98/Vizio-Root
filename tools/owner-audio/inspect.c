/* Enumerate ALSA controls and PCM metadata without opening a PCM stream. */
#include <errno.h>
#include <fcntl.h>
#include <sound/asound.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void)
{
    unsigned cards = 0, playback = 0, capture = 0;
    for (unsigned card = 0; card < 8; ++card) {
        char path[64];
        struct snd_ctl_card_info ci;
        int device = -1, version = 0;
        snprintf(path, sizeof(path), "/dev/snd/controlC%u", card);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            if (errno == ENOENT || errno == ENODEV) continue;
            perror(path); return 1;
        }
        memset(&ci, 0, sizeof(ci));
        if (ioctl(fd, SNDRV_CTL_IOCTL_PVERSION, &version) ||
            ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci)) {
            perror("ALSA card metadata"); close(fd); return 1;
        }
        printf("card=%u protocol=0x%x driver=%.16s id=%.16s name=%.32s\n",
               card, version, ci.driver, ci.id, ci.name);
        ++cards;
        for (unsigned count = 0; count < 32; ++count) {
            if (ioctl(fd, SNDRV_CTL_IOCTL_PCM_NEXT_DEVICE, &device)) {
                perror("ALSA PCM enumeration"); close(fd); return 1;
            }
            if (device < 0) break;
            for (unsigned stream = 0; stream < 2; ++stream) {
                struct snd_pcm_info pi;
                memset(&pi, 0, sizeof(pi));
                pi.device = device; pi.stream = stream;
                if (ioctl(fd, SNDRV_CTL_IOCTL_PCM_INFO, &pi)) {
                    if (errno == ENOENT || errno == ENODEV) continue;
                    perror("ALSA PCM metadata"); close(fd); return 1;
                }
                printf("pcm=C%uD%d%s name=%.80s substreams=%u available=%u\n",
                       card, device, stream ? "c" : "p", pi.name,
                       pi.subdevices_count, pi.subdevices_avail);
                if (stream) ++capture; else ++playback;
            }
        }
        close(fd);
    }
    printf("RESULT cards=%u playback_devices=%u capture_devices=%u; no PCM stream opened\n",
           cards, playback, capture);
    return cards ? 0 : 2;
}
