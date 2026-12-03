/* MG186 stereo PCM staging. This interface never accesses hardware. */
#ifndef OWNER_MIX_TRANSPORT_H
#define OWNER_MIX_TRANSPORT_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#endif

#define OWNER_PCM_BANKS 3u
#define OWNER_PCM_BANK_BYTES 3072u
#define OWNER_PCM_BANK_FRAMES (OWNER_PCM_BANK_BYTES / 4u)
#define OWNER_PCM_PLANE_BYTES (OWNER_PCM_BANKS * OWNER_PCM_BANK_BYTES)
#define OWNER_PCM_BUFFER_BYTES (2u * OWNER_PCM_PLANE_BYTES)

struct owner_pcm_cursor {
	unsigned int bank;
	unsigned int frame;
};

struct owner_pcm_segment {
	unsigned int source_offset;
	unsigned int left_offset;
	unsigned int right_offset;
	unsigned int bytes; /* Per output plane; also interleaved input bytes. */
	unsigned int bank;
	unsigned int completes_bank;
};

struct owner_pcm_plan {
	struct owner_pcm_cursor next;
	unsigned int segment_count;
	struct owner_pcm_segment segments[2];
};

enum owner_pcm_result {
	OWNER_PCM_OK = 0,
	OWNER_PCM_INVALID = -1,
	OWNER_PCM_TOO_SMALL = -2,
	OWNER_PCM_OVERLAP = -3
};

/*
 * Stage at most 768 interleaved S16_LE stereo frames into an OWNED, CPU-mapped
 * 18,432-byte arena: three left banks followed by three right banks. Each output
 * sample is little-endian 32-bit with the input sample in the high 16 bits.
 * The request may cross one bank boundary; next wraps bank 2 back to bank 0.
 *
 * All pointers must be non-null. The arena, input byte range and result must
 * not overlap. source_bytes must be a
 * multiple of four and <= 3072. A zero-byte request returns an empty plan. On
 * any error, destination and result remain unchanged. The cursor is by value.
 *
 * The caller must own every destination bank involved. This function does NOT
 * check DSP consumption, reserve banks, flush caches, publish pointers, send
 * processor commands, start workers, or establish an audio-device mapping.
 * Returned segments describe modified CPU memory, not completed DSP handoffs.
 */
int owner_pcm_stage(void *destination, size_t destination_bytes,
		    const void *source, size_t source_bytes,
		    struct owner_pcm_cursor cursor,
		    struct owner_pcm_plan *result);

#endif
