/* CPU-side preparation for the archived MG186 primary-DSP layout. */
#ifndef OWNER_APROC_PREPARE_H
#define OWNER_APROC_PREPARE_H
#include "aproc_container.h"
#include "aproc_memory.h"

#define OWNER_APROC_BOOT_WORDS 8u
#define OWNER_APROC_PRIMARY_POOL_BYTES 0x1047c00u
#define OWNER_APROC_PRIMARY_RESERVATION_BYTES 0x1048000u
struct owner_aproc_boot_word { unsigned int word, value; };
struct owner_aproc_boot_plan {
	struct owner_aproc_memory_plan memory;
	struct owner_aproc_span shared, shared_sync, pts, fifo[3], info;
	struct owner_aproc_boot_word words[OWNER_APROC_BOOT_WORDS];
	unsigned int dram_bank;
	struct owner_aproc_span pool, software_mix[4];
};
struct owner_aproc_prepared {
	struct owner_aproc_payload payload;
	struct owner_aproc_boot_plan boot;
};
enum owner_aproc_prepare_result {
	OWNER_PREPARE_OK = 0, OWNER_PREPARE_INVALID = -1,
	OWNER_PREPARE_RANGE = -2, OWNER_PREPARE_OVERLAP = -3,
	OWNER_PREPARE_CONTAINER = -4, OWNER_PREPARE_IMAGE = -5
};

/*
 * Reproduce the eight shared boot words for vDspMemInit(0)'s archived layout.
 * Window ownership/mapping follows aproc_memory.h. No input is dereferenced
 * except the C metadata objects. The firmware must be the matching verified
 * image; this does not authenticate it or infer another firmware's layout.
 *
 * FIFO addresses are bank-relative 24-bit addresses, NOT full physical or CPU
 * pointers. The primary FIFO spans must stay in the bank selected by the pool
 * base. Banks above 0x7f are unsupported by this owner planner. The PTS table's
 * whole 64 KiB and the known FIFO extents are bounded; info is only an anchor.
 * The archived FBM pool-0x1c size is 0x1047c00, rounded to at least 0x1048000
 * for the page-aligned reservation. Four CPU software queues occupy its tail;
 * those are not 24-bit DSP FIFO pointers and may cross the selected DSP bank.
 * chip_version is the actual BSP_GetIcVersion value, never a guessed model ID.
 *
 * All output is unchanged on failure. Inputs/outputs must be valid, separate
 * objects. This does not prove the full firmware workspace size, allocate the
 * pool, stop DMA, select the hardware bank, synchronize caches or access MMIO.
 */
int owner_aproc_plan_boot(const struct owner_aproc_window *window,
	unsigned int image_bytes, unsigned int chip_version,
	struct owner_aproc_boot_plan *result);

/*
 * Validate the full archive and boot layout before any write. On success write
 * the prepared image, zero all 0xbe0 shared words, fill the eight boot words,
 * and publish the result. Every other arena byte, including cache padding,
 * remains unchanged. All inputs and result must be mutually nonoverlapping.
 * arena must map the whole window and capacity must cover it; the caller proves
 * that physical correspondence. Failure preserves the arena and result.
 *
 * Real use requires board mute, held/quiescent DSP and IRQ/DMA writers, an
 * owned and suitably initialized full reservation, and the matching firmware.
 * This is only CPU preparation. It omits clock/bank register writes, runtime
 * workspace initialization, the separate legacy DSP handshake and cache work.
 * Backend must synchronize all required spans and finish those prerequisites
 * before release. Preparation success is not processor readiness.
 */
int owner_aproc_prepare(void *arena, size_t capacity,
	const struct owner_aproc_window *window, const void *archive, size_t archive_bytes,
	unsigned int chip_version, struct owner_aproc_prepared *result);
#endif
