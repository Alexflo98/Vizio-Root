/* One explicit MG186 clock-meter trace; no PLL programming or audio startup. */
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/module.h>
#include "aproc_clock_linux.h"

static bool arm;
static unsigned int source = OWNER_APROC_CLOCK_APLL1;
static unsigned int max_polls = 128;
module_param(arm, bool, 0);
module_param(source, uint, 0);
module_param(max_polls, uint, 0);
MODULE_PARM_DESC(arm, "Explicitly permit one bounded raw meter diagnostic");
MODULE_PARM_DESC(source, "APLL1=3 or APLL2=5; no PLL configuration");
MODULE_PARM_DESC(max_polls, "Maximum busy observations, 1..1024");

/* These objects must outlive init when the backend retains its module pin. */
static unsigned int clock_identity;
static struct owner_aproc_clock_lease lease;

static int __init owner_clock_diag_init(void)
{
	struct owner_aproc_clock_diag report = { 0 };
	unsigned int i;
	int trace_rc, release_rc, rc;

	if (!arm) {
		pr_info("owner-clock-diag: REFUSED arm=0; no register access\n");
		return -EPERM;
	}
	if ((source != OWNER_APROC_CLOCK_APLL1 && source != OWNER_APROC_CLOCK_APLL2) ||
	    !max_polls || max_polls > OWNER_CLOCK_DIAG_MAX_POLLS)
		return -EINVAL;
	pr_info("owner-clock-diag: BEGIN source=%u max_polls=%u deadline_ns=%llu; raw trace only\n",
		source, max_polls, OWNER_CLOCK_DEADLINE_NS);
	rc = owner_aproc_clock_claim_linux(&clock_identity, THIS_MODULE, &lease);
	pr_info("owner-clock-diag: CLAIM rc=%d generation=%u\n", rc, lease.generation);
	if (rc)
		return rc; /* Claim failures own no resources or retained module pin. */

	/* Exactly one attempt. A diagnostic failure never fails module init after
	 * claim: the loader must not free our identity while a lease is retained. */
	trace_rc = owner_aproc_clock_trace_linux(&clock_identity, &lease, source,
		max_polls, &report);
	pr_info("owner-clock-diag: TRACE rc=%d source=%u phase=%u valid=%08x attempts=%08x polls=%u flags=%08x observed=%08x last=%08x\n",
		trace_rc, report.source, report.terminal_phase, report.valid,
		report.write_attempt_mask, report.polls, report.flags_seen,
		report.observed, report.last_control);
	for (i = 0; i < OWNER_CLOCK_DIAG_WRITES; ++i)
		pr_info("owner-clock-diag: WRITE step=%u valid=%x before=%08x attempted=%08x after=%08x\n",
			i, report.writes[i].valid, report.writes[i].before,
			report.writes[i].attempted, report.writes[i].after);
	pr_info("owner-clock-diag: RAW post_reset=%08x first_poll=%08x last_poll=%08x before_count=%08x counter=%u after_count=%08x\n",
		report.post_reset_wait, report.first_poll, report.last_poll,
		report.before_count, report.counter, report.after_count);

	/* Release never writes registers. It refuses a poisoned/uncertain meter.
	 * On refusal, retain the module and all lease resources until watchdog. */
	release_rc = owner_aproc_clock_release_linux(&clock_identity, &lease);
	pr_info("owner-clock-diag: RELEASE rc=%d retained=%u\n",
		release_rc, release_rc != 0);
	pr_info("owner-clock-diag: END trace_rc=%d release_rc=%d; no reset-success, fresh-frequency or audio-readiness claim\n",
		trace_rc, release_rc);
	return 0;
}

/* No module_exit: this dedicated diagnostic remains loaded until watchdog,
 * including when clean release succeeds. Never force-unload a retained lease. */
module_init(owner_clock_diag_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner MG186 one-shot bounded raw clock-meter diagnostic");
