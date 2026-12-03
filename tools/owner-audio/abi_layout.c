/* Build against the exact owner kernel; inspect this object offline only. */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/timer.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/compress_driver.h>

struct audio_abi_record { char name[64]; unsigned int value; };
#define OFF(type, field) { #type "." #field, offsetof(struct type, field) }
#define SIZE(type) { #type ".sizeof", sizeof(struct type) }
const struct audio_abi_record owner_audio_abi[] __used = {
    OFF(platform_device, id), OFF(platform_device, dev),
    OFF(device, driver_data), SIZE(timer_list), OFF(timer_list, expires),
    OFF(timer_list, function), OFF(timer_list, data),
    OFF(snd_card, private_data), OFF(snd_card, driver), OFF(snd_card, shortname),
    OFF(snd_card, longname), OFF(snd_card, dev),
    OFF(snd_pcm, private_data), OFF(snd_pcm, info_flags), OFF(snd_pcm, name),
    OFF(snd_pcm, device),
    OFF(snd_pcm_substream, pcm), OFF(snd_pcm_substream, number),
    OFF(snd_pcm_substream, runtime), OFF(snd_pcm_substream, dma_buffer),
    OFF(snd_pcm_runtime, private_data), OFF(snd_pcm_runtime, private_free),
    OFF(snd_pcm_runtime, hw), OFF(snd_pcm_runtime, buffer_size),
    OFF(snd_pcm_runtime, period_size), OFF(snd_pcm_runtime, channels),
    OFF(snd_pcm_runtime, rate), OFF(snd_pcm_runtime, format),
    OFF(snd_pcm_runtime, sample_bits), OFF(snd_pcm_runtime, frame_bits),
    OFF(snd_pcm_runtime, dma_area), OFF(snd_pcm_runtime, dma_addr),
    OFF(snd_pcm_runtime, dma_bytes), OFF(snd_pcm_runtime, status),
    OFF(snd_pcm_runtime, control), SIZE(snd_pcm_hardware),
    OFF(snd_pcm_runtime, boundary), OFF(snd_pcm_mmap_status, hw_ptr),
    OFF(snd_pcm_mmap_control, appl_ptr),
    OFF(snd_compr_stream, runtime), OFF(snd_compr_stream, private_data),
    OFF(snd_compr, private_data), SIZE(snd_compr_ops),
};
MODULE_LICENSE("GPL");
