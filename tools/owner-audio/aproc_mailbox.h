/* MG186 audio-processor command transport. No device mapping is supplied here. */
#ifndef OWNER_APROC_MAILBOX_H
#define OWNER_APROC_MAILBOX_H

#define OWNER_APROC_COMMAND 0x880u
#define OWNER_APROC_ARGUMENT 0x884u
#define OWNER_APROC_VALUE 0x888u
#define OWNER_APROC_BUSY 0x920u
#define OWNER_APROC_MAX_POLLS 201u

struct owner_aproc_io {
	void *context;
	unsigned int (*read)(void *context, unsigned int offset);
	void (*write)(void *context, unsigned int offset, unsigned int value);
	void (*barrier)(void *context);
	/* One bounded, sleepable polling interval; nonzero cancels submission. */
	int (*wait)(void *context);
};

enum owner_aproc_result {
	OWNER_APROC_QUEUED = 0,
	OWNER_APROC_INVALID = -1,
	OWNER_APROC_STILL_BUSY = -2,
	OWNER_APROC_CANCELLED = -3
};

/*
 * Submit the known mixer-bank command for MG186 mixer 0..2 and bank 0..2.
 * polls is the maximum number of status reads (1..201); at most polls-1 waits
 * occur. Invalid inputs, a persistently busy processor or cancellation cause
 * no writes. QUEUED means the command was posted, NOT acknowledged or played.
 *
 * The caller must hold exclusive ownership of the processor mailbox throughout
 * this call and must retain that ownership appropriately across the wider
 * command protocol. IO callbacks must use ordered device reads/writes; barrier
 * must make the payload visible before the trigger. Offsets are relative to an
 * independently verified mapping, never physical addresses supplied here.
 *
 * This function does not initialize the processor, own or flush PCM buffers,
 * check consumer progress, establish volume, or decide which bank is ready.
 * Do not connect it to live hardware until those preconditions are established.
 */
int owner_aproc_queue_bank(const struct owner_aproc_io *io,
			   unsigned int mixer, unsigned int bank,
			   unsigned int polls);

#endif
