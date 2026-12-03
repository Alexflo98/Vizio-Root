#include "aproc_mailbox.h"

int owner_aproc_queue_bank(const struct owner_aproc_io *io,
			   unsigned int mixer, unsigned int bank,
			   unsigned int polls)
{
	unsigned int attempt;

	if (!io || !io->read || !io->write || !io->barrier || !io->wait ||
	    mixer > 2 || bank > 2 || !polls || polls > OWNER_APROC_MAX_POLLS)
		return OWNER_APROC_INVALID;

	for (attempt = 0; attempt < polls; ++attempt) {
		if (!(io->read(io->context, OWNER_APROC_BUSY) & 1u)) {
			/* Native vAprocCmdSet(command, 2, bank) uses message type 6. */
			io->write(io->context, OWNER_APROC_COMMAND,
				  ((0xau + mixer) << 8) | 6u);
			io->write(io->context, OWNER_APROC_ARGUMENT, 2u);
			io->write(io->context, OWNER_APROC_VALUE, bank);
			io->barrier(io->context);
			io->write(io->context, OWNER_APROC_BUSY, 1u);
			return OWNER_APROC_QUEUED;
		}
		if (attempt + 1 < polls && io->wait(io->context))
			return OWNER_APROC_CANCELLED;
	}
	return OWNER_APROC_STILL_BUSY;
}
