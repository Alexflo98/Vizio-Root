/* Default APLL2 and combined audio-clock startup; no physical backend. */
#ifndef OWNER_APROC_PLL2_H
#define OWNER_APROC_PLL2_H
#include "aproc_pll.h"

#define OWNER_APLL2_SOURCE 5u

struct owner_aproc_apll2_config {
	/* Resolved bank offset: exactly 0, 0x1000 or 0x2000. Not a port number. */
	unsigned int hdmi_digital_base;
	/* Exact factory AUD_GetMclkFs enum 0..5, not a frequency in Hz. */
	unsigned int mclk_fs;
	/* Exact boolean: zero allows three attempts, one allows only one. */
	unsigned int no_retry;
};

struct owner_aproc_clock_write_report {
	unsigned int step, writes_attempted, last_offset;
	int callback_result;
};

struct owner_aproc_apll2_report {
	struct owner_aproc_clock_write_report io;
	unsigned int phase, attempts, observations, last_hz, hz_valid;
	unsigned int divider_programmed, divider_skipped;
};

enum owner_aproc_audio_clocks_phase {
	OWNER_AUDIO_CLOCKS_PLL1 = 1, OWNER_AUDIO_CLOCKS_PLL2,
	OWNER_AUDIO_CLOCKS_ROUTE, OWNER_AUDIO_CLOCKS_DONE
};
enum owner_aproc_audio_clocks_result {
	/* Other results use enum owner_aproc_pll_result. */
	OWNER_AUDIO_CLOCKS_ROUTE_MISMATCH = -7
};
struct owner_aproc_audio_clocks_report {
	unsigned int phase;
	struct owner_aproc_pll_report apll1;
	struct owner_aproc_apll2_report apll2;
	struct owner_aproc_clock_write_report route;
};

/*
 * Implements only default factory _AudPllInitial(1,5) plus its Fs5 divider.
 * The alternate 135.4752 MHz paths and runtime sample-rate changes are outside
 * this API. The source-5 acceptance band is OWNER_APLL1_MIN_HZ..MAX_HZ inclusive.
 * No chip-version branch exists in this APLL2 path.
 *
 * Resolve the immutable HDMI bank and Mclk enum from the verified owner profile.
 * Factory bank initialization maps ports 1/2/3 to 0/0x1000/0x2000; the factory
 * current-switch-zero wrapper selects 0x1000. These facts do not identify the
 * live port/bank or establish ownership. Own the entire selected HDMI bank,
 * analog/CKGEN words, measurement path and affected audio/HDMI consumers under
 * the same guard contract as aproc_pll.h. All callbacks use io.context.
 *
 * After guarded setup and a 100-us wait, each attempt programs the observed
 * HDMI sigma-delta sequence, including the explicit bit-7 set/clear pulse.
 * It then waits 100 us and 900 us, sets the observed analog bit, waits 100 us,
 * and requests a validated fresh source-5 frequency. Only a successful numeric
 * out-of-band observation retries. All callback/guard errors abort immediately.
 * There is no speculative readback, extra pulse, rollback or retry on IO error.
 * A failure between pulse writes may leave the bit asserted: retain ownership
 * and mute for deliberate recovery, without attempting an unverified clear.
 *
 * Mclk enums 0..4 program the factory divider. Enum 5 is an explicit factory
 * NO-OP: standalone success reports divider_skipped, never divider_programmed.
 * This does not validate an inherited divider. The combined entry below rejects
 * enum 5 before any callback so its default startup never relies on that NO-OP.
 *
 * A raw diagnostic success cannot supply measure_hz; the physical status policy
 * remains unresolved. Require actual independent mute, quiescence, exclusive
 * ownership, bounded ordered callbacks and an overall adapter deadline.
 * Success is callback/sequence completion, not physical PLL lock or playback.
 * Invalid arguments leave report unchanged. Valid attempts publish partial or
 * full evidence once on return, preserving the last successful observation.
 * Ops, config, report and callback state are valid separate objects; callbacks
 * must not mutate ops/config or inspect/modify report. No automatic initializer.
 */
int owner_aproc_initialize_apll2(const struct owner_aproc_pll_ops *ops,
	const struct owner_aproc_apll2_config *config,
	struct owner_aproc_apll2_report *report);

/*
 * Validate all inputs first, then run APLL1, default APLL2 and the shared routing
 * from AudPllInit in that order. Routing is internal and requires both current-
 * call operations to succeed; there is no caller-supplied readiness flag/token.
 * The full actual chip word selects APLL1's branch as specified in aproc_pll.h.
 * Mclk enum 5 is unsupported here; no callbacks occur for invalid configuration.
 *
 * Routing writes d21c low fields and byte 2, checks those fields with a fresh
 * aligned word read, copies low bits into d438, directly writes 524c, then
 * updates d214/d218/d36c. All offsets are relative to physical 0xf0000000.
 * The aligned check replaces two factory byte loads from the already-readable
 * d21c word. A field mismatch stops before downstream routing (result -7).
 * Other failures return the underlying PLL error and retain partial evidence.
 * The guard must exclude all affected full words and every alias/consumer for
 * the whole call. Completed earlier PLL changes remain in effect after error;
 * no cleanup, resource release, processor start or unmute is attempted here.
 * All APLL1/APLL2 physical-backend requirements still apply. DONE is not proof
 * of stable clocks, DMA quiescence or readiness to release an audio processor.
 */
int owner_aproc_initialize_audio_clocks(const struct owner_aproc_pll_ops *ops,
	unsigned int chip_version, const struct owner_aproc_apll2_config *config,
	struct owner_aproc_audio_clocks_report *report);
#endif
