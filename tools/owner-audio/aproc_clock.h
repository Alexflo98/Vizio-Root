/* Bounded observation of the MG186 shared clock meter; no PLL programming. */
#ifndef OWNER_APROC_CLOCK_H
#define OWNER_APROC_CLOCK_H
#include "aproc_registers.h"

#define OWNER_APROC_CLOCK_APLL1 3u
#define OWNER_APROC_CLOCK_APLL2 5u
#define OWNER_APROC_CLOCK_MAX_POLLS 1024u
struct owner_aproc_clock_sample {
	unsigned int source, counter, khz, hz, polls;
};
enum owner_aproc_clock_result {
	OWNER_CLOCK_OK = 0, OWNER_CLOCK_INVALID = -1,
	OWNER_CLOCK_IO = -2, OWNER_CLOCK_MISMATCH = -3,
	OWNER_CLOCK_BUSY = -4, OWNER_CLOCK_TIMEOUT = -5,
	OWNER_CLOCK_CANCELLED = -6, OWNER_CLOCK_RANGE = -7,
	OWNER_CLOCK_UNOBSERVED = -8, OWNER_CLOCK_FAILED = -9,
	OWNER_CLOCK_RESET_SET = -10
};

/*
 * Measure only the archived APLL1/APLL2 selectors. Caller must exclusively own
 * the shared CKGEN meter and serialize every other reader/writer for this call
 * and subsequent error recovery. This includes factory code and other drivers;
 * a private lock alone cannot exclude them. IO mapping must cover 0xd0c0/d0cc
 * relative to the verified register mapping in aproc_registers.h.
 *
 * Process context with IRQs enabled. delay_us(io->context, us) must provide a
 * bounded wait of at least the requested duration or return nonzero to cancel.
 * It may sleep; no long IRQ-disabled polling is required. No callback reentry.
 * All arguments/context/result are valid separate objects throughout the call.
 *
 * Reject an already-busy meter before writing. Every control read checks the
 * MT5886 CALI_FAIL (bit 31) and SOFT_RST_CAL (bit 30) fields. A set failure
 * flag returns FAILED; a set reset-control bit returns RESET_SET. If both are
 * set, FAILED takes precedence. No write follows an initial flag rejection.
 * Reset polarity, self-clearing behavior and failure clearing are not assumed;
 * these conservative errors require verified recovery by the meter owner.
 * Reproduce the factory's five
 * masked control writes (source zero, window zero, divider zero, source, start),
 * preserving unrelated bits and verifying each setup write. Poll at most the
 * supplied budget, with 1-us waits between busy samples. Require an observed
 * busy-to-idle transition: immediate idle is UNOBSERVED, even if preemption
 * may have hidden a legitimate fast completion. Never accept a stale counter
 * after an ignored start. After observed completion wait
 * 10 us, recheck config/idle, read the counter and recheck config/idle again.
 * Convert using the observed 24-MHz reference and window 2048. khz truncates
 * before hz, matching the factory for ordinary audio counts; checked 64-bit
 * arithmetic rejects unrepresentable Hz instead of wrapping the product.
 * The physical reference frequency and counter behavior remain board facts.
 *
 * Success publishes one sample, not clock lock/stability, processor stop or
 * playback readiness. Zero is a valid observation, not a ready clock. Result
 * stays unchanged on all errors. The meter config is left as selected, as in
 * the factory path. On timeout, IO error, cancellation or drift the measurement
 * may remain active: retain ownership for verified recovery. No guessed reset,
 * restore, retry, PLL/routing change, DSP start or unmute is performed.
 */
int owner_aproc_measure_audio_clock(const struct owner_aproc_register_io *io,
	int (*delay_us)(void *context, unsigned int us), unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_sample *result);
#endif
