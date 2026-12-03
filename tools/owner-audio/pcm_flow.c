#include "pcm_flow.h"

static int valid_range(const void *p, size_t n)
{
	return p && n <= ~0ul - (unsigned long)p;
}

static int overlap(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return na && nb && aa < bb + nb && bb < aa + na;
}

int owner_pcm_flow_init(struct owner_pcm_flow *flow, unsigned int mixer,
			unsigned int first_bank)
{
	if (!flow || mixer > 2 || first_bank >= OWNER_PCM_BANKS)
		return OWNER_FLOW_INVALID;
	flow->mixer = mixer;
	flow->bank = first_bank;
	flow->frames = flow->pending = flow->fault = 0;
	return OWNER_FLOW_OK;
}

int owner_pcm_bank_available(unsigned int producer, unsigned int consumer)
{
	if (producer >= OWNER_PCM_BANKS || consumer >= OWNER_PCM_BANKS)
		return OWNER_FLOW_PROTOCOL_ERROR;
	return producer != consumer;
}

static int check_consumer(struct owner_pcm_flow *flow, const struct owner_pcm_io *io)
{
	unsigned int consumer = ~0u;
	int available;
	/* These are the vA2MMixSound{0,1,2}UpdateRp words used by the PCM worker.
	 * The separate public GetMixSndBank API reads different words. */
	if (io->read_shared(io->context, 0x7f0u + flow->mixer, &consumer))
		return OWNER_FLOW_IO_ERROR;
	available = owner_pcm_bank_available(flow->bank, consumer);
	if (available < 0 || (!available && flow->frames)) {
		flow->fault = OWNER_PCM_PROTOCOL_FAULT;
		return OWNER_FLOW_PROTOCOL_ERROR;
	}
	return available ? OWNER_FLOW_OK : OWNER_FLOW_AGAIN;
}

static int publish(struct owner_pcm_flow *flow, const struct owner_pcm_io *io,
		   unsigned int polls)
{
	unsigned int left = flow->bank * OWNER_PCM_BANK_BYTES;
	struct owner_aproc_checked_result queued;
	int rc = check_consumer(flow, io);
	if (rc)
		return rc;
	if (io->sync_pcm(io->context, left, OWNER_PCM_BANK_BYTES) ||
	    io->sync_pcm(io->context, left + OWNER_PCM_PLANE_BYTES,
			 OWNER_PCM_BANK_BYTES))
		return OWNER_FLOW_IO_ERROR;
	queued = owner_aproc_queue_bank_checked(&io->mailbox,
		flow->mixer, flow->bank, polls);
	if (queued.status == OWNER_APROC_CHECKED_BUSY)
		return OWNER_FLOW_AGAIN;
	if (queued.status == OWNER_APROC_CHECKED_CANCELLED)
		return OWNER_FLOW_CANCELLED;
	if (queued.status == OWNER_APROC_CHECKED_IO_ERROR)
		return OWNER_FLOW_IO_ERROR;
	if (queued.status == OWNER_APROC_CHECKED_DIRTY) {
		flow->fault = OWNER_PCM_MAILBOX_FAULT;
		return OWNER_FLOW_MAILBOX_FAULT;
	}
	if (queued.status == OWNER_APROC_CHECKED_POSSIBLY_QUEUED) {
		flow->fault = OWNER_PCM_SUBMISSION_UNCERTAIN;
		return OWNER_FLOW_SUBMISSION_UNCERTAIN;
	}
	if (queued.status != OWNER_APROC_CHECKED_QUEUED)
		return OWNER_FLOW_INVALID;
	if (++flow->bank == OWNER_PCM_BANKS)
		flow->bank = 0;
	flow->frames = flow->pending = 0;
	return OWNER_FLOW_OK;
}

struct owner_pcm_flow_result owner_pcm_flow_push(
	struct owner_pcm_flow *flow, void *arena, size_t arena_bytes,
	const void *source, size_t source_bytes, const struct owner_pcm_io *io,
	unsigned int polls)
{
	struct owner_pcm_flow_result result = { OWNER_FLOW_INVALID, 0 };
	const unsigned char *input = source;
	struct owner_pcm_plan plan;
	struct owner_pcm_cursor cursor;
	unsigned int bytes;
	int rc;

	if (!valid_range(flow, sizeof(*flow)) ||
	    !valid_range(io, sizeof(*io)) ||
	    !valid_range(arena, OWNER_PCM_BUFFER_BYTES) ||
	    !valid_range(input, source_bytes) ||
	    arena_bytes < OWNER_PCM_BUFFER_BYTES || (source_bytes & 3) ||
	    source_bytes > OWNER_PCM_BANK_BYTES || !polls ||
	    polls > OWNER_APROC_MAX_POLLS)
		return result;
	if (overlap(flow, sizeof(*flow), arena, OWNER_PCM_BUFFER_BYTES) ||
	    overlap(io, sizeof(*io), arena, OWNER_PCM_BUFFER_BYTES) ||
	    overlap(input, source_bytes, arena, OWNER_PCM_BUFFER_BYTES) ||
	    overlap(flow, sizeof(*flow), input, source_bytes) ||
	    overlap(io, sizeof(*io), input, source_bytes) ||
	    overlap(flow, sizeof(*flow), io, sizeof(*io)))
		return result;
	if (flow->mixer > 2 || flow->bank >= OWNER_PCM_BANKS ||
	    flow->frames > OWNER_PCM_BANK_FRAMES || flow->pending > 1 ||
	    flow->fault > OWNER_PCM_SUBMISSION_UNCERTAIN ||
	    flow->pending != (flow->frames == OWNER_PCM_BANK_FRAMES) ||
	    !io->read_shared || !io->sync_pcm || !io->mailbox.read ||
	    !io->mailbox.write || !io->mailbox.barrier || !io->mailbox.wait)
		return result;
	if (flow->fault) {
		result.status = flow->fault == OWNER_PCM_MAILBOX_FAULT ?
			OWNER_FLOW_MAILBOX_FAULT :
			flow->fault == OWNER_PCM_SUBMISSION_UNCERTAIN ?
			OWNER_FLOW_SUBMISSION_UNCERTAIN : OWNER_FLOW_PROTOCOL_ERROR;
		return result;
	}
	result.status = OWNER_FLOW_OK;
	while (result.accepted_bytes < source_bytes || flow->pending) {
		if (flow->pending) {
			rc = publish(flow, io, polls);
			if (rc) {
				result.status = rc;
				return result;
			}
			continue;
		}
		rc = check_consumer(flow, io);
		if (rc) {
			result.status = rc;
			return result;
		}
		bytes = (OWNER_PCM_BANK_FRAMES - flow->frames) * 4;
		if (bytes > source_bytes - result.accepted_bytes)
			bytes = (unsigned int)source_bytes - result.accepted_bytes;
		cursor.bank = flow->bank;
		cursor.frame = flow->frames;
		rc = owner_pcm_stage(arena, arena_bytes,
			input + result.accepted_bytes, bytes, cursor, &plan);
		if (rc) {
			result.status = OWNER_FLOW_INVALID;
			return result;
		}
		result.accepted_bytes += bytes;
		flow->frames += bytes / 4;
		flow->pending = flow->frames == OWNER_PCM_BANK_FRAMES;
	}
	return result;
}
