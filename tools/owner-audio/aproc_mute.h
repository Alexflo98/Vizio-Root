/* Mute-only GPIO operations for the archived V505-G9/MG186 board profile. */
#ifndef OWNER_APROC_MUTE_H
#define OWNER_APROC_MUTE_H
#include "aproc_registers.h"

enum owner_aproc_mute_result {
	OWNER_MUTE_OK = 0, OWNER_MUTE_INVALID = -1,
	OWNER_MUTE_IO = -2, OWNER_MUTE_MISMATCH = -3
};
enum owner_aproc_mute_phase {
	OWNER_MUTE_OUTPUT, OWNER_MUTE_DIRECTION, OWNER_MUTE_ROUTE, OWNER_MUTE_CHECKED
};
#define OWNER_MUTE_ROUTE_VALID 1u
#define OWNER_MUTE_DIRECTION_VALID 2u
#define OWNER_MUTE_OUTPUT_VALID 4u
#define OWNER_MUTE_INPUT_VALID 8u

struct owner_aproc_mute_pin_report {
	/* First failed drive stage, or CHECKED with drive_result == 0. */
	enum owner_aproc_mute_phase phase;
	int drive_result;
	/* Four independent readbacks are attempted even after a drive error.
	 * valid says which values were read; mismatched uses the same bit flags.
	 * Unread fields are zero, never evidence of a valid low state. */
	unsigned int valid, mismatched;
	unsigned int route, direction, output, input;
};
struct owner_aproc_mute_report {
	struct owner_aproc_mute_pin_report amplifier, codec;
};

/*
 * Fixed archived profile: amp-enable GPIO205 low, codec-mute GPIO211 high.
 * PDWNC indices 5/11; route fields are 3-bit selectors with GPIO value zero.
 * Ordered IO uses offsets relative to a verified physical 0xf0000000 mapping.
 * This does not map IO, acquire pins/locks, power hardware, or deploy itself.
 *
 * Caller must establish the exact board identity and own both pins, pinmux and
 * PDWNC register access. Hold exclusion shared with ALL other writers of these
 * register words for the whole operation; separate callback locks cannot make
 * a read/modify/write atomic. Stop conflicting firmware/MCU/pin users first.
 * Reads must be fresh device reads, writes ordered and callbacks bounded.
 * Inputs/report/context must be valid, nonoverlapping objects.
 *
 * For each pin, preload the output latch, enable output, then select GPIO;
 * verify each stage before proceeding. This prevents selecting GPIO with an
 * unverified latch/direction. Do not change routing after an earlier IO error.
 * Always attempt the codec after the amplifier, independently of failures.
 * Always reassert; no cached "already muted" state. No unmute or input-mode
 * operation exists. There is no retry, rollback or automatic release of pins.
 *
 * A successful return means only the register and input-sampler checks passed.
 * It does not prove electrical/acoustic mute, settling time or amplifier health.
 * Partial writes may have occurred on failure; retain ownership and report the
 * fault to the boot controller. IO/uncertain effects take precedence over any
 * mismatch, even when later readback looks correct. Invalid arguments perform
 * no IO and preserve report. This primitive is not a complete hardware backend.
 */
int owner_aproc_assert_mute(const struct owner_aproc_register_io *io,
	struct owner_aproc_mute_report *report);
#endif
