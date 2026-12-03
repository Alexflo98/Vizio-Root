/* MG186 IRQ0 source/aggregate cleanup; explicit invocation, no auto-init. */
#ifndef OWNER_APROC_DRAIN_LINUX_H
#define OWNER_APROC_DRAIN_LINUX_H
#include "aproc_registers.h"

struct owner_aproc_quiescence {
	void *context;
	/* Called under the IRQ descriptor lock, local IRQs disabled. Bounded and
	 * non-sleeping; no genirq or adapter reentry, no lock-order inversion.
	 * Return zero only when actual producer/DMA stop and exclusive ownership
	 * have been established and remain enforced through release. Software idle
	 * flags or the APROC run-bit readback alone are insufficient. A missing or
	 * uncertain physical check must return an error, never a guessed success.
	 * This source component does NOT implement the board quiescence check. */
	int (*verify)(void *context);
};
struct owner_aproc_drain_linux {
	void *irq_dev_id;
	struct owner_aproc_register_io io;
	struct owner_aproc_quiescence quiescence;
};

/* Initialize once before sharing, no hardware access. irq_dev_id must be the
 * exact successfully registered owner_aproc_irq_linux object. io must use the
 * owned/ordered register mapping corresponding to physical 0xf0000000,
 * including BIM status/clear at 0x8080/0x8088. All IO must be non-sleeping and
 * bounded. Copied contexts must outlive adapter detach. No contexts may alias
 * this object; serialize its lifetime with the adapter and board owner.
 * Invalid arguments leave the destination unchanged. */
int owner_aproc_drain_linux_init(struct owner_aproc_drain_linux *drain,
	void *irq_dev_id, const struct owner_aproc_register_io *io,
	const struct owner_aproc_quiescence *quiescence);

/* Directly usable as owner_aproc_irq_board.drain. Requires the new kernel
 * owner_irq_drain/owner_gic_drain_pending APIs; absent from the old Image.
 * Process context: caller has closed delivery, disabled once, synchronized,
 * stopped every producer and retained exclusive resources. Sequence:
 * kernel ownership/replay exclusion and physical mask; quiescence/run-bit
 * checks; IRQ0 DSP ack; locked BIM clear/readback; GIC pending drain; locked
 * BIM recheck; fresh run-bit and quiescence checks; kernel software cleanup.
 * No mailbox message is published. There are no retries, waits, enables or
 * active clears. Any uncertainty returns an error; retain resources and hold.
 * Success establishes the observed boundary under these contracts, not
 * physical DMA safety or acoustic mute independently of the supplied guard. */
int owner_aproc_drain_linux_run(void *context);
#endif
