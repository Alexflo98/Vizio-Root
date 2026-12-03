/* Ordered firmware preparation into a generation-checked owner IO arena. */
#ifndef OWNER_APROC_IO_LINUX_H
#define OWNER_APROC_IO_LINUX_H
#include "aproc_prepare.h"
#ifdef OWNER_APROC_IO_TEST
#include "tests/io_platform.h"
#else
#include <linux/owner_aproc_ram.h>
#endif

#define OWNER_APROC_IO_CHUNK_BYTES 0x10000u
#define OWNER_APROC_TERMINAL_BASE_BYTES 578048u
#define OWNER_APROC_TERMINAL_EXTENSION_BYTES 0x20000u
#define OWNER_APROC_TERMINAL_EXTENSION_OFFSET 0x1841000u
#define OWNER_APROC_TERMINAL_BASE_SHA256 "d1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de"
#define OWNER_APROC_TERMINAL_EXTENSION_SHA256 "7d6a730b0bb7af41255a51e1892dd89fcc9cf09b5b2d928b11a7b97031be5e9d"

struct owner_aproc_terminal_prepared {
	struct owner_aproc_prepared base;
	struct owner_aproc_span extension;
};

struct owner_aproc_io_guard {
	void *context;
	/* Process context with the RAM claim mutex held and IRQs enabled. Must
	 * verify/retain actual mute and producer/DMA stop without reentering RAM
	 * APIs. This is distinct from the IRQ-drain guard's IRQ-disabled context. */
	int (*verify)(void *context);
};

/* Process context, IRQs enabled. All inputs are valid, immutable, separate CPU
 * objects/ranges for this call; archive provenance/board compatibility and its
 * exact digest must already have been verified. chip_version is the actual
 * BSP value, not a model guess. Caller retains physical mute and exclusively
 * serializes board lifecycle and every CPU/IRQ/DMA user of the arena.
 *
 * Preflight the complete archive/layout and prepare image/shared bytes in
 * temporary CPU storage before any arena write. Validate the exact claim and
 * retain its mutex throughout IO. guard->verify is mandatory, non-reentrant,
 * bounded, and must establish/continuously enforce actual held/quiescent board
 * state. It runs before every chunk and once before success is published.
 * Software-only idle flags and a run-bit readback alone are not that proof.
 *
 * Clear the whole owned arena, then transfer image and shared words using
 * aligned relaxed 32-bit IO. Each <=64-KiB chunk has a write barrier, complete
 * readback comparison, read barrier and process-context scheduling point.
 * No cached CPU alias or byte-at-a-time bulk-IO helper is used. Actual mapping
 * attributes, interconnect/DSP visibility and physical stop remain board facts
 * that CPU readback alone does not prove.
 *
 * Success publishes result while ownership is locked. On error result stays
 * unchanged and resources remain claimed. Once writes begin, the arena may be
 * partially changed; keep mute/hold and do not start the DSP. No rollback,
 * unmute, clock/register change, release or automatic retry is performed. */
int owner_aproc_prepare_io_linux(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view, const void *archive, size_t bytes,
	unsigned int chip_version, const struct owner_aproc_io_guard *guard,
	struct owner_aproc_prepared *result);

/* Stage only the exact separately reviewed owner-terminal-v1 compound image.
 * Both inputs are already prepared bytes, NOT adspbin or encoded payloads.
 * Copy and hash both complete inputs in private CPU storage before entering
 * the RAM claim or writing any arena byte. No second image permutation occurs.
 * Sizes and SHA256 pins are fixed above; no caller-selected profile/digest is
 * accepted. The kernel's sha256-generic implementation must be available.
 *
 * Under the same claim/guard contract as prepare_io_linux: clear the entire
 * arena, copy base at WORK_OFFSET, copy extension at its separate fixed offset,
 * then copy the eight-word initialized shared area. Every chunk is guarded and
 * read back. Publish result only after the final guard, with base.payload.offset
 * zero (a prepared input, not an archive offset). Errors preserve result, free
 * CPU scratch and retain the reservation; partial arena writes are not undone.
 * All input/output ranges must be disjoint, valid and immutable during the call.
 *
 * This establishes copied byte identity, not executable visibility, APROC
 * address decode, first-install quiescence, a fresh reset, running firmware or
 * terminal-request readiness. Those remain independent board/backend facts.
 * No register, clock, IRQ, processor-release or unmute operation is performed. */
int owner_aproc_prepare_terminal_io_linux(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view, const void *base, size_t base_bytes,
	const void *extension, size_t extension_bytes, unsigned int chip_version,
	const struct owner_aproc_io_guard *guard,
	struct owner_aproc_terminal_prepared *result);
#endif
