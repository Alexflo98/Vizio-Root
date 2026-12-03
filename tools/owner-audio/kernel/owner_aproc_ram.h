/* Explicit MG186 reserved-arena ownership. No DSP start or automatic mapping. */
#ifndef OWNER_APROC_RAM_H
#define OWNER_APROC_RAM_H
#ifndef OWNER_APROC_RAM_TEST
#include <linux/types.h>
#include <linux/compiler.h>
#endif

#define OWNER_APROC_RAM_COMPAT "owner,mg186-aproc-ram"
#define OWNER_APROC_RAM_BYTES 0x02000000u
#define OWNER_APROC_RAM_ALIGNMENT 0x01000000u

struct device;
struct owner_aproc_ram_view {
	void __iomem *cpu;
	unsigned int physical, bytes, generation;
};

/* Process context, IRQs enabled. The caller owns a live device reference and
 * serializes device binding, all CPU users and DSP lifecycle. owner is a stable
 * non-NULL identity, not an authorization supplied by userspace. The enabled
 * device must have the exact owner,mg186-aproc compatible and one memory-region
 * reference to our dedicated no-map pool. Generic shared-dma-pool is rejected.
 *
 * Validate the boot descriptor, full reservation coverage and EVERY page's
 * exclusion from ordinary RAM. Exclusively claim the iomem resource and create
 * a WC IO mapping. Pin the device; publish a generation-tagged view only after
 * success. Errors preserve output and unwind only resources acquired here.
 * Does not initialize bytes, attach DMA ops, turn on hardware, or release RAM
 * to the buddy allocator. The caller still excludes other hardware writers
 * and any pre-existing nonstandard mappings. A resource claim is cooperative,
 * not proof that firmware DMA or a direct ioremap caller cannot access RAM.
 *
 * Treat cpu as IO memory: no plain C dereferences or cached aliases. Use the
 * pinned ARM IO helpers and explicit ordering in the future staging backend.
 * This does not establish physical cache coherency or bus addressability. */
int owner_aproc_ram_claim(struct device *dev, const void *owner,
	struct owner_aproc_ram_view *result);

/* Validate this generation and retain the claim mutex throughout access.
 * The callback sees an immutable snapshot and cannot race successful release.
 * It runs in process context with IRQs enabled and may yield/sleep, but must
 * terminate and must not reenter any RAM API. The callback is responsible for
 * enforcing the board state required by its operation (held/muted for firmware
 * writes). It must use IO accesses and ordering; it may not retain the snapshot
 * pointer. Caller serialization still excludes all other CPU/IRQ/DMA users.
 * Failure never drops the mapping, device pin or resource; callback IO cannot
 * be rolled back. Return value is the callback result or a validation error. */
int owner_aproc_ram_access(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view,
	int (*access)(const struct owner_aproc_ram_view *live, void *context),
	void *context);

/* Same process/lifetime serialization requirements. Checks device, owner and
 * every view field, including generation, before invoking verify_stopped.
 * That callback runs with the claim mutex held and IRQs enabled; it may not
 * reenter these APIs. Zero must mean ALL CPU users, IRQ work and hardware DMA
 * have stopped and remain excluded through teardown. Missing/uncertain proof
 * must return an error. No software-only substitute is supplied here.
 *
 * Any check/guard failure retains mapping, device pin and resource ownership.
 * Success unmaps, releases iomem ownership and drops the device reference; the
 * physical arena stays boot-reserved. The old view is then invalid. Stale views
 * cannot release a later claim, even by the same device/owner identity. */
int owner_aproc_ram_release(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view,
	int (*verify_stopped)(void *context), void *context);
#endif
