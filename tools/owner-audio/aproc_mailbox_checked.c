#include "aproc_mailbox_checked.h"

struct owner_aproc_checked_result owner_aproc_queue_bank_checked(
	const struct owner_aproc_checked_io *io, unsigned int mixer,
	unsigned int bank, unsigned int polls)
{
	struct owner_aproc_checked_result r = {0};
	unsigned int attempt, value = ~0u, i;
	const unsigned int offsets[3] = {
		OWNER_APROC_COMMAND, OWNER_APROC_ARGUMENT, OWNER_APROC_VALUE
	};
	unsigned int values[3];

	r.status = OWNER_APROC_CHECKED_INVALID;
	if (!io || !io->read || !io->write || !io->barrier || !io->wait ||
	    mixer > 2 || bank > 2 || !polls || polls > OWNER_APROC_MAX_POLLS)
		return r;
	for (attempt = 0; attempt < polls; ++attempt) {
		r.stage = OWNER_APROC_CHECK_READ_BUSY;
		++r.reads;
		r.backend_rc = io->read(io->context, OWNER_APROC_BUSY, &value);
		if (r.backend_rc) {
			r.status = OWNER_APROC_CHECKED_IO_ERROR;
			return r;
		}
		if (!(value & 1u))
			break;
		if (attempt + 1 < polls) {
			r.stage = OWNER_APROC_CHECK_WAIT;
			++r.waits;
			r.backend_rc = io->wait(io->context);
			if (r.backend_rc) {
				r.status = r.backend_rc > 0 ? OWNER_APROC_CHECKED_CANCELLED :
					OWNER_APROC_CHECKED_IO_ERROR;
				return r;
			}
		}
	}
	if (attempt == polls) {
		r.status = OWNER_APROC_CHECKED_BUSY;
		return r;
	}
	values[0] = ((0xau + mixer) << 8) | 6u;
	values[1] = 2u;
	values[2] = bank;
	for (i = 0; i < 3; ++i) {
		r.stage = OWNER_APROC_CHECK_COMMAND + i;
		r.writes_attempted |= 1u << i;
		r.backend_rc = io->write(io->context, offsets[i], values[i]);
		if (r.backend_rc) goto failed_write;
		r.writes_completed |= 1u << i;
	}
	r.stage = OWNER_APROC_CHECK_PAYLOAD_BARRIER;
	r.barriers_attempted |= OWNER_APROC_BARRIER_PAYLOAD;
	r.backend_rc = io->barrier(io->context);
	if (r.backend_rc) goto failed_write;
	r.barriers_completed |= OWNER_APROC_BARRIER_PAYLOAD;
	r.stage = OWNER_APROC_CHECK_TRIGGER;
	r.writes_attempted |= OWNER_APROC_WRITE_TRIGGER;
	r.backend_rc = io->write(io->context, OWNER_APROC_BUSY, 1u);
	if (r.backend_rc) goto failed_write;
	r.writes_completed |= OWNER_APROC_WRITE_TRIGGER;
	r.stage = OWNER_APROC_CHECK_TRIGGER_BARRIER;
	r.barriers_attempted |= OWNER_APROC_BARRIER_TRIGGER;
	r.backend_rc = io->barrier(io->context);
	if (r.backend_rc) goto failed_write;
	r.barriers_completed |= OWNER_APROC_BARRIER_TRIGGER;
	r.stage = OWNER_APROC_CHECK_COMPLETE;
	r.status = OWNER_APROC_CHECKED_QUEUED;
	return r;

failed_write:
	r.status = r.writes_attempted & OWNER_APROC_WRITE_TRIGGER ?
		OWNER_APROC_CHECKED_POSSIBLY_QUEUED : OWNER_APROC_CHECKED_DIRTY;
	return r;
}
