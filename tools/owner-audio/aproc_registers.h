/* Observed MG186 register operations; no mapping or physical backend supplied. */
#ifndef OWNER_APROC_REGISTERS_H
#define OWNER_APROC_REGISTERS_H
#include "aproc_boot.h"

struct owner_aproc_register_io {
	void *context;
	/* Ordered 32-bit device access. Offsets are relative to a separately
	 * verified mapping corresponding to stock physical 0xf0000000. No normal
	 * RAM pointer may be substituted on hardware. Nonzero means IO failed or
	 * its effect is uncertain. Callbacks used in IRQ capture must not sleep. */
	int (*read)(void *context, unsigned int offset, unsigned int *value);
	int (*write)(void *context, unsigned int offset, unsigned int value);
};
enum owner_aproc_register_result {
	OWNER_REGISTER_OK = 0, OWNER_REGISTER_INVALID = -1,
	OWNER_REGISTER_IO = -2, OWNER_REGISTER_MISMATCH = -3,
	OWNER_REGISTER_STATE = -4
};

/*
 * These are register primitives, not complete boot-controller callbacks.
 * Caller must own the peripheral and keep independent physical mute asserted.
 * Clock/power readiness, CPU/DMA/IRQ quiescence, mapping attributes and cache
 * ordering must be established separately. No helper allocates/maps anything,
 * configures pins/amps, waits for a DSP acknowledgement or retries on failure.
 * Failed operations can leave partial changes; keep resources owned and invoke
 * the boot controller's cleanup. Readback verifies selected register bits only.
 */

/* Set control bit 1, then clear bit 0, preserving other bits on each write.
 * This does NOT establish DMA/IRQ quiescence or prove that memory is safe. */
int owner_aproc_register_hold(const struct owner_aproc_register_io *io);

/* Reproduce vResetAndHoldDSP's selected legacy-DSP control write: clear bit 4
 * for DSP0 or bit 7 for DSP1 at 0x5080. Only selectors 0 and 1 are accepted.
 * Preserve the shared DRAM bank and every other bit; caller must serialize
 * ALL users of this shared register, including APROC bank binding.
 * Success verifies only that the selected bit reads clear. It does not prove
 * a reset edge, CPU halt, bus/DMA idle, IRQ exclusion or safe RAM reuse. The
 * other legacy control bit is preserved; APROC control is not accessed.
 * No release, retry or delay occurs.
 * A failed write may have taken effect; retain ownership and physical mute. */
int owner_aproc_register_legacy_hold(const struct owner_aproc_register_io *io,
	unsigned int dsp);

/* Separately configure the observed DRAM agent while the run bit is held.
 * Register 0x5250 is written as the factory does; no readability is assumed. */
int owner_aproc_register_agent(const struct owner_aproc_register_io *io);

/* Select bank 0..0x7f and bind an aligned physical image address in that bank.
 * Caller must supply the already validated boot plan's address and bank.
 * This does not validate the reservation or implement all clock setup. */
int owner_aproc_register_bind(const struct owner_aproc_register_io *io,
	unsigned int image_physical, unsigned int dram_bank);

/* Set run bit 0 only from the observed held state (bits 1:0 == 2).
 * Requires prepared/synchronized memory and IRQ capture already established.
 * Success is register readback, not a completed boot. No automatic toggle. */
int owner_aproc_register_release(const struct owner_aproc_register_io *io);

/*
 * Capture IRQ0's three mailbox words and acknowledge with 0x80 at 0x81b8.
 * Call only for the correct interrupt, after the backend's fresh-start boundary
 * and under serialization that keeps mailbox data stable until acknowledgement.
 * Epoch must identify that attempt; relabeling stale words does not make them
 * fresh. This helper does not dispatch/request/synchronize or enable IRQs.
 *
 * Acknowledge is attempted even after a read error to avoid an unhandled pending
 * interrupt. Any read/ack error leaves event unchanged and requires backend
 * fault handling/masking; an uncertain acknowledgement must not be retried by
 * blindly publishing a duplicate event. Success captures any message; the boot
 * decoder decides whether it is relevant. Input/output/context must not alias.
 */
int owner_aproc_capture_irq0(const struct owner_aproc_register_io *io,
	unsigned int epoch, struct owner_aproc_boot_event *event);
#endif
