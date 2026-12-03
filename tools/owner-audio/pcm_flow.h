/* Integration of PCM staging, consumer progress, cache sync and submission. */
#ifndef OWNER_PCM_FLOW_H
#define OWNER_PCM_FLOW_H
#include "mix_transport.h"
#include "aproc_mailbox_checked.h"

enum owner_pcm_fault {
	OWNER_PCM_NO_FAULT = 0,
	OWNER_PCM_PROTOCOL_FAULT = 1,
	OWNER_PCM_MAILBOX_FAULT = 2,
	OWNER_PCM_SUBMISSION_UNCERTAIN = 3
};

struct owner_pcm_flow {
	unsigned int mixer, bank, frames, pending, fault;
};

struct owner_pcm_io {
	void *context;
	/* Read a FRESH shared word, including required cache invalidation/order. */
	int (*read_shared)(void *context, unsigned int word, unsigned int *value);
	/* Make this CPU-written PCM range visible to the processor; 0 = success. */
	int (*sync_pcm)(void *context, unsigned int offset, unsigned int bytes);
	/* Fallible callbacks; this is not the legacy owner_aproc_io ABI. */
	struct owner_aproc_checked_io mailbox;
};

enum owner_pcm_flow_status {
	OWNER_FLOW_OK = 0,
	OWNER_FLOW_AGAIN = 1,
	OWNER_FLOW_INVALID = -1,
	OWNER_FLOW_IO_ERROR = -2,
	OWNER_FLOW_PROTOCOL_ERROR = -3,
	OWNER_FLOW_CANCELLED = -4,
	OWNER_FLOW_MAILBOX_FAULT = -5,
	OWNER_FLOW_SUBMISSION_UNCERTAIN = -6
};

struct owner_pcm_flow_result {
	int status;
	unsigned int accepted_bytes;
};

/*
 * Initializes SOFTWARE STATE ONLY. first_bank must come from verified processor
 * initialization, never be guessed from an arbitrary consumer snapshot. All
 * three banks, processor setup and stream ownership must already be established.
 * Do not reinitialize a live stream or use this function to clear a protocol
 * fault without first stopping and resynchronizing the processor externally.
 * Mailbox faults likewise require external mailbox/stream recovery, not init.
 */
int owner_pcm_flow_init(struct owner_pcm_flow *flow, unsigned int mixer,
			unsigned int first_bank);

/* Validate the factory PCM worker's producer != consumer gate. */
int owner_pcm_bank_available(unsigned int producer, unsigned int consumer);

/*
 * Accept at most 768 S16_LE stereo frames at the processor's 48 kHz rate. No
 * resampling or channel conversion is performed. One full bank is synchronized
 * and queued at a time, after its final sample has been written. Partial banks
 * remain staged. A zero-byte call retries a pending full bank; it does not pad
 * or publish an incomplete one.
 *
 * ALWAYS honor accepted_bytes, including on AGAIN/error: those input bytes have
 * already been copied and must not be supplied again. A pending bank remains
 * intact on busy, cancellation or pre-write IO error, and is retried before new
 * input. A failed mailbox callback after a write attempt latches a fault: no
 * bank advancement, new staging or automatic retry is permitted. MAILBOX_FAULT
 * means payload writes may have happened but no trigger was attempted;
 * SUBMISSION_UNCERTAIN means a trigger was attempted and may have posted the
 * command. Subsequent valid pushes return the same fault without any IO.
 * accepted_bytes still includes samples staged before the failed submission.
 * Queue success does not establish acknowledgement or audible playback.
 *
 * Serialize the entire call against other producers and mailbox writers. The
 * processor must never consume an unpublished bank; if fresh metadata indicates
 * that it reached a partially filled/pending bank, latch a protocol fault and
 * stop further IO until external resynchronization. Input, arena, flow and IO
 * structures must not overlap. All pointers must be valid and non-null, even
 * for zero input. The IO structures/contexts must remain stable during callbacks.
 *
 * The arena must be ordinary CPU staging memory. A retained WC device mapping
 * must receive ordered copies through sync_pcm, not byte stores from the PCM
 * stager. No device backend is provided here. Cold initialization, physical mappings,
 * interrupt/acknowledgement handling, routing, volume and hardware stop remain
 * prerequisites for live integration. This API does not stop queued audio.
 */
struct owner_pcm_flow_result owner_pcm_flow_push(
	struct owner_pcm_flow *flow, void *arena, size_t arena_bytes,
	const void *source, size_t source_bytes, const struct owner_pcm_io *io,
	unsigned int polls);
#endif
