/* Bounded APLL1 startup for the archived MG186 register layout. */
#ifndef OWNER_APROC_PLL_H
#define OWNER_APROC_PLL_H
#include "aproc_registers.h"

#define OWNER_APLL1_SOURCE 3u
#define OWNER_APLL1_MIN_HZ 147156000u
#define OWNER_APLL1_MAX_HZ 147756000u
#define OWNER_APLL1_MAX_ATTEMPTS 3u

struct owner_aproc_pll_ops {
	struct owner_aproc_register_io io;
	/* All callbacks use io.context and return zero on success. */
	int (*guard)(void *context);
	int (*delay_us)(void *context, unsigned int minimum_us);
	int (*measure_hz)(void *context, unsigned int source, unsigned int *hz);
};

enum owner_aproc_pll_result {
	OWNER_PLL_OK = 0, OWNER_PLL_INVALID = -1, OWNER_PLL_IO = -2,
	OWNER_PLL_GUARD = -3, OWNER_PLL_DELAY = -4, OWNER_PLL_MEASURE = -5,
	OWNER_PLL_RANGE = -6
};
enum owner_aproc_pll_phase {
	OWNER_PLL_SETUP = 1, OWNER_PLL_PROGRAM, OWNER_PLL_SETTLE,
	OWNER_PLL_OBSERVE, OWNER_PLL_DIVIDER, OWNER_PLL_DONE
};
struct owner_aproc_pll_report {
	unsigned int chip_version, phase, setup_step, attempts;
	unsigned int writes_attempted, observations, last_hz, hz_valid;
	unsigned int last_offset, divider_programmed;
	int callback_result;
};

/*
 * Implements only the factory's default APLL1 startup and divider path, not
 * APLL2/HDMI setup or the shared routing in AudPllInit. chip_version is the
 * actual full BSP_GetIcVersion/SW_ID word, not a guessed product/model value.
 * Exact 0x58900001 selects the archived special branch; all others select the
 * normal branch. The owner's observed MG186 word is 0x58860002.
 *
 * Caller exclusively owns the affected analog, CKGEN and audio registers and
 * the measurement path. Process context, IRQs enabled. Keep independent board
 * mute asserted and all affected audio consumers, DSP, DMA and IRQ writers
 * held/quiescent for the entire operation and later error recovery. guard must
 * check that real owned/held/muted state; a constant-success stub is not a
 * physical backend. The guard runs before every IO, delay or observation call.
 * No private helper/lock can by itself establish exclusion of other actors.
 *
 * IO offsets are relative to verified physical 0xf0000000. Accesses are only
 * aligned 32-bit operations at 0x6101c, 0xd3fc, 0x53d4, 0x53d8 and 0xd080.
 * Masked writes preserve the other bits in each fresh read, matching the
 * factory's full-word byte-mask helper. Direct/pulse writes are not assumed
 * readable, stable or reversible; no speculative readback or rollback occurs.
 *
 * Program the observed APLL1 setup, then make at most three attempts. Each
 * attempt programs the factory PCW/strobe sequence, waits at least 1000 us and
 * requests a validated fresh source-3 frequency. Only valid but out-of-band
 * observations retry. Any guard, IO, delay or measurement error aborts at once.
 * After an accepted inclusive factory band, set the observed divider (8 normal,
 * 16 special). Unlike the factory void wrapper, failed initialization never
 * proceeds to divider programming. Do not retry/release automatically on error.
 *
 * measure_hz must enforce meter ownership, valid completion, scaling and status
 * policy independently. A raw diagnostic trace returning zero is NOT a valid
 * implementation of this callback. Physical meter bit 31 remains unresolved;
 * this API neither ignores it nor supplies a replacement readiness policy.
 * All callbacks are bounded, non-reentrant and immutable. The adapter must
 * enforce an overall monotonic deadline, including delays and measurements.
 *
 * OK means writes returned success and the supplied validated observation was
 * within the factory band. It does not prove register readback, oscillator/PLL
 * lock, persistent stability, processor readiness or speaker playback. It does
 * not unmute, start a processor or release ownership. On any possibly effected
 * write failure, retain ownership and mute for deliberate recovery.
 *
 * ops, context and report are valid separate non-overlapping objects; callbacks
 * must not access report. Invalid arguments leave it unchanged. Every valid
 * attempt publishes partial/full evidence once at return. hz_valid describes
 * last_hz, not the overall result; a later failure preserves earlier evidence.
 * writes_attempted counts calls to write(), whose effects may be uncertain.
 */
int owner_aproc_initialize_apll1(const struct owner_aproc_pll_ops *ops,
	unsigned int chip_version, struct owner_aproc_pll_report *report);
#endif
