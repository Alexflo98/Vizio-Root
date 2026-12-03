/* Explicit one-shot mute-register diagnostic for the pinned owner kernel. */
#ifndef OWNER_APROC_MUTE_LINUX_H
#define OWNER_APROC_MUTE_LINUX_H
#include "aproc_mute.h"

#define OWNER_MUTE_PROFILE "v505g9-mute-diagnostic-v1"
#define OWNER_MUTE_DEADLINE_NS 5000000ull
struct module;
struct owner_aproc_mute_lease { unsigned int generation; };
struct owner_aproc_mute_linux_report {
	/* Indices: OUTPUT, DIRECTION, INPUT, GPIO205 mux, GPIO211 mux.
	 * Only entries selected by preflight_valid are observations. */
	unsigned int preflight_valid, preflight[5];
	unsigned int core_ran, writes_attempted, deadline_expired;
	int core_result;
	struct owner_aproc_mute_report pins;
};

/*
 * Process context with IRQs enabled; opaque owner storage and caller code must
 * remain valid for the whole lease. A successful claim pins client (NULL only
 * for built-in owners), claims 76 bytes at 0xf0028640 and maps device IO. Claim
 * performs no MMIO. This is a cooperative resource claim, not whole-PDWNC or
 * GPIO-controller ownership and not revocation of existing static aliases.
 *
 * Require the exact /chosen owner,mute-profile value above and the pinned
 * four-port USB GPIO/polarity/use arrays. Those permit audited other-pin USB
 * users (power GPIO213 and overcurrent GPIO404); they do not grant target-pin
 * authority. The dedicated profile must establish V505-G9 identity, one CPU,
 * no hotplug/suspend/rebinding/vendor driver, no competing target-pin or pinmux
 * writer, and exclusion of unlocked GPIO output-query paths. The conditional
 * backlight timer must be absent in the exact build. Unknown MCU/firmware access
 * is not excluded by a property or Linux lock. Fresh trial bindings and an
 * external watchdog remain required. This API has no automatic initializer.
 */
int owner_aproc_mute_claim_linux(const void *owner, struct module *client,
	struct owner_aproc_mute_lease *lease);

/*
 * At most one admitted operation per lease. Mutex and common BIM spinlock
 * admission are nonblocking. Hold exported mt53xx_bim_lock with IRQs saved
 * across the entire preflight and pure mute operation, not individual RMWs.
 * Never call mtk_gpio_* from inside it: helpers can recurse or change direction.
 *
 * Read all five whitelisted words first. Refuse with -EPERM and no writes unless
 * both target mux fields already select GPIO and both direction bits are output.
 * This diagnostic does not route unfamiliar pads. Then run the existing
 * latch/direction/mux assertion for GPIO205 low and GPIO211 high. All callbacks
 * check a 5-ms monotonic deadline before/after MMIO. This bounds attempts, not
 * a stalled bus access or scheduling delay; the watchdog remains necessary.
 *
 * Valid admitted attempts publish partial evidence once, even after failure.
 * Invalid arguments, wrong context/lease/profile or busy admission preserve the
 * report. preflight_valid/core_ran distinguish refusal from executed assertion.
 * A zero return only means register/pad-sampler checks matched the requested
 * levels. It proves neither electrical/acoustic mute nor a production guard.
 * Any attempted write permanently retains the lease/pin until reboot. No
 * automatic retry, restore, release, unmute, PLL operation or DSP start exists.
 * Ops/report/context are valid separate objects. Returns Linux errno.
 */
int owner_aproc_mute_assert_linux(const void *owner,
	const struct owner_aproc_mute_lease *lease,
	struct owner_aproc_mute_linux_report *report);

/* Release only if no hardware write was attempted. Otherwise return -EBUSY
 * without MMIO or dropping ownership. A module retaining the lease must stay
 * loaded and must not fail init or destroy its owner storage; await watchdog
 * recovery in a diagnostic. Never infer that a successful assertion may unpin. */
int owner_aproc_mute_release_linux(const void *owner,
	const struct owner_aproc_mute_lease *lease);
#endif
