/* Explicit Linux ownership for the MG186 clock meter; no automatic action. */
#ifndef OWNER_APROC_CLOCK_LINUX_H
#define OWNER_APROC_CLOCK_LINUX_H
#include "aproc_clock.h"
#include "aproc_clock_diag.h"

#define OWNER_CLOCK_PROFILE "mg186-clock-diagnostic-v1"
#define OWNER_CLOCK_DEADLINE_NS 5000000ull

struct module;
struct owner_aproc_clock_lease { unsigned int generation; };

/* Process context, not atomic, IRQs enabled; arguments are live separate objects.
 * owner is a stable kernel identity. client is its module (NULL only for a
 * built-in owner); the caller already has normal code/lifetime protection for
 * each API call. A successful claim additionally pins client until release.
 * A module must not fail its init or tear down owner storage while a lease is
 * retained. In particular a diagnostic with a poisoned lease must remain
 * loaded and await the pre-armed watchdog, not return an init error.
 *
 * Requires the exact /chosen owner,clock-meter-profile string above. This is
 * an explicit boot-profile declaration, NOT proof that all hardware actors
 * are excluded. The caller must establish and preserve the audited dedicated
 * PID 1/initramfs, module set, Trusty blacklist, one-CPU/no-suspend execution
 * profile and exclusion of every other firmware/CPU meter user. Raw-memory
 * aliases are not revoked by the cooperative exclusive iomem reservation.
 *
 * Claims 0xf000d0c0..0xf000d0cf and maps it with standard device IO attributes.
 * No register access occurs during claim. Output stays unchanged on failure.
 * No PLL/audio/processor state is configured. */
int owner_aproc_clock_claim_linux(const void *owner, struct module *client,
	struct owner_aproc_clock_lease *lease);

/* Holds the lease mutex through the operation, using real readl/writel and
 * udelay. Both a poll cap and a 5-ms monotonic deadline apply. The deadline is
 * checked before/after callbacks; it cannot interrupt a stalled MMIO access or
 * prevent scheduling delays. The external watchdog remains necessary for a
 * hardware trial. There is no automatic retry, reset or restoration.
 *
 * Returns Linux errno (0 only for an accepted strict sample). The result stays
 * unchanged on failure. Initial CALI_FAIL still causes refusal without writes.
 * Any operation failure after an attempted write poisons the lease; subsequent
 * operations and release refuse. Ownership is retained until reboot or a future
 * independently verified recovery implementation. */
int owner_aproc_clock_measure_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease, unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_sample *result);

/* Explicit diagnostic, not a production readiness operation. A zero return
 * means the bounded raw trace completed, even if its recorded status bits are
 * set. Never turn this report into a ready clock/frequency. Partial evidence is
 * published after a valid attempted operation, including errors/deadlines;
 * rejected arguments or lease validation leave it unchanged. */
int owner_aproc_clock_trace_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease, unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_diag *report);

/* A never-written lease can be released without register access. Otherwise,
 * require two matching idle/flag-clear/config-consistent control observations.
 * Failed post-write release checks poison the lease and retain ownership and
 * pins. A poisoned lease cannot be released.
 * Successful release unmaps and drops the resource and module pin; it does not
 * restore the prior selector, modify registers or validate PLL stability. */
int owner_aproc_clock_release_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease);
#endif
