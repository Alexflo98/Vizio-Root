/* One explicitly armed GPIO mute assertion; no audio, DSP or PLL startup. */
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/module.h>
#include "aproc_mute_linux.h"

static bool arm;
module_param(arm, bool, 0);
MODULE_PARM_DESC(arm, "Permit one bounded digital mute-register diagnostic");

/* Permanent storage: a written lease retains our module pin until reboot. */
static unsigned int mute_identity;
static struct owner_aproc_mute_lease lease;

static int __init owner_mute_diag_init(void)
{
	struct owner_aproc_mute_linux_report report = { 0 };
	int assert_rc, release_rc, rc;

	if (!arm) {
		pr_info("owner-mute-diag: REFUSED arm=0; no register access\n");
		return -EPERM;
	}
	pr_info("owner-mute-diag: BEGIN deadline_ns=%llu; digital observations only, valid bits required\n",
		OWNER_MUTE_DEADLINE_NS);
	rc = owner_aproc_mute_claim_linux(&mute_identity, THIS_MODULE, &lease);
	pr_info("owner-mute-diag: CLAIM rc=%d generation=%u\n", rc, lease.generation);
	if (rc)
		return rc; /* No resources or module reference remain after failed claim. */

	/* Exactly one assertion. Once claim succeeds, every path returns init
	 * success so the old module loader cannot free a retained owner's storage. */
	assert_rc = owner_aproc_mute_assert_linux(&mute_identity, &lease, &report);
	pr_info("owner-mute-diag: ASSERT rc=%d core_ran=%u writes=%u deadline=%u core_rc=%d\n",
		assert_rc, report.core_ran, report.writes_attempted,
		report.deadline_expired, report.core_result);
	pr_info("owner-mute-diag: PREFLIGHT valid=%x output=%08x direction=%08x input=%08x mux205=%08x mux211=%08x\n",
		report.preflight_valid, report.preflight[0], report.preflight[1],
		report.preflight[2], report.preflight[3], report.preflight[4]);
	pr_info("owner-mute-diag: AMP gpio=205 requested=0 phase=%u drive_rc=%d valid=%x mismatched=%x route=%u direction=%u output=%u input=%u\n",
		(unsigned int)report.pins.amplifier.phase, report.pins.amplifier.drive_result,
		report.pins.amplifier.valid, report.pins.amplifier.mismatched,
		report.pins.amplifier.route, report.pins.amplifier.direction,
		report.pins.amplifier.output, report.pins.amplifier.input);
	pr_info("owner-mute-diag: CODEC gpio=211 requested=1 phase=%u drive_rc=%d valid=%x mismatched=%x route=%u direction=%u output=%u input=%u\n",
		(unsigned int)report.pins.codec.phase, report.pins.codec.drive_result,
		report.pins.codec.valid, report.pins.codec.mismatched,
		report.pins.codec.route, report.pins.codec.direction,
		report.pins.codec.output, report.pins.codec.input);

	/* Release has no MMIO. Any attempted write retains the lease until reboot,
	 * even when every digital check passed. Never retry, restore or unmute. */
	release_rc = owner_aproc_mute_release_linux(&mute_identity, &lease);
	pr_info("owner-mute-diag: RELEASE rc=%d retained=%u\n",
		release_rc, release_rc != 0);
	pr_info("owner-mute-diag: END assert_rc=%d release_rc=%d; digital checks only, electrical/acoustic mute and audio readiness unverified\n",
		assert_rc, release_rc);
	return 0;
}

/* No module_exit: stay loaded through watchdog recovery, including when the
 * never-written lease was released. Never force-unload a retained lease. */
module_init(owner_mute_diag_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner MG186 one-shot digital mute-register diagnostic");
