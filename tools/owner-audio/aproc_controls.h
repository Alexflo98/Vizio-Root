/* Observed MG186 shared-word controls. No hardware backend is installed. */
#ifndef OWNER_APROC_CONTROLS_H
#define OWNER_APROC_CONTROLS_H
#include "mix_transport.h"

struct owner_aproc_controls {
	void *context;
	/* Fresh ordered read, including required shared-memory cache maintenance. */
	int (*read)(void *context, unsigned int word, unsigned int *value);
	/* Ordered, cache-coherent write. Nonzero means the result is uncertain. */
	int (*write)(void *context, unsigned int word, unsigned int value);
};

struct owner_aproc_layout {
	unsigned int buffer_base, buffer_bytes, banks, bank_bytes, channels;
};

enum owner_aproc_control_result {
	OWNER_CONTROL_OK = 0,
	OWNER_CONTROL_INVALID = -1,
	OWNER_CONTROL_IO_ERROR = -2,
	OWNER_CONTROL_MISMATCH = -3,
	OWNER_CONTROL_ACTIVE = -4,
	OWNER_CONTROL_UNSTABLE = -5,
	OWNER_CONTROL_BAD_LAYOUT = -6
};

/*
 * Require exclusive control ownership and an independently muted physical
 * output. These helpers do not initialize/reset the processor or manage amps,
 * pins, routing or audible level. A successful readback confirms shared memory,
 * NOT processor acknowledgement or acoustic mute. A failed write/readback can
 * leave a partial change; keep the external mute asserted on every failure.
 */
int owner_aproc_disable_mixer(const struct owner_aproc_controls *io,
			      unsigned int mixer);

/*
 * Match _VolumeCtrl's main-stream/channel-17 encoding and its two actual shared
 * word writes. gain_units is the native pre-shift integer (0..0x02000000), not
 * the TV's 0..100 volume setting. Zero requests zero digital gain. Nonzero
 * acoustic levels and the full output route remain unverified.
 */
int owner_aproc_set_main_gain(const struct owner_aproc_controls *io,
			      unsigned int gain_units);

/*
 * Decode the factory boot notification: command 1, type 8, argument 1 == 1.
 * On a match, copy argument 2 exactly as the native IRQ handler copies its
 * boot-status flag. The native startup loop waits for this value to be nonzero.
 * A match alone is NOT firmware health or startup success. Only dispatch fresh
 * IRQ events after reset/clear/registration; stale mailbox words cannot prove
 * a new boot. Returns 1 for a match, 0 otherwise (output unchanged).
 */
int owner_aproc_boot_notice(unsigned int header, unsigned int argument1,
			   unsigned int argument2, unsigned int *status);

/*
 * Read descriptor words twice, requiring mixer enable==0 before and after.
 * Accept only the observed 3-bank, 3072-byte/channel, stereo layout wholly
 * inside the caller's verified DSP reservation. Output remains unchanged on
 * failure; it must not alias IO/context storage. No sample memory is accessed.
 * Stability/readback does not establish that DMA has stopped. The reservation,
 * processor readiness and initial bank ownership need separate verification.
 */
int owner_aproc_get_layout(const struct owner_aproc_controls *io,
	unsigned int mixer, unsigned int dsp_base, unsigned int dsp_bytes,
	struct owner_aproc_layout *result);
#endif
