/* Fixed inherited RAM bookkeeping; no DSP initialization or hardware lease. */
#ifndef OWNER_APROC_RETAINED_RAM_H
#define OWNER_APROC_RETAINED_RAM_H
#ifndef OWNER_APROC_RETAINED_RAM_TEST
#include <linux/types.h>
#include <linux/compiler.h>
#endif

#define OWNER_APROC_RETAINED_RAM_COMPAT "owner,mg186-aproc-retained-ram-v1"
#define OWNER_APROC_RETAINED_DEVICE_COMPAT "owner,mg186-aproc-retained-v1"
#define OWNER_APROC_RETAINED_DEVICE_PATH "/owner-aproc-retained"
#define OWNER_APROC_RETAINED_RAM_MIN_BYTES 0x01047c00u

struct device;
struct owner_aproc_retained_ram_view {
	void __iomem *cpu;
	unsigned int physical, bytes, generation;
};

/* Process context, IRQs enabled. Caller owns a live device reference and
 * serializes binding and every CPU/IRQ/DSP user. owner is a stable non-NULL
 * identity. The enabled consumer at OWNER_APROC_RETAINED_DEVICE_PATH must have
 * the exact compatible and one reference to the separately registered fixed
 * no-map pool. expected_physical/expected_raw_bytes must come from independently
 * established backing provenance, not a historical fallback or a DT assertion.
 *
 * Match the live properties, reserved_mem descriptor and caller expectations
 * to the immutable boot tuple. Recheck full memblock reservation and exclusion
 * of EVERY page from ordinary RAM. Claim the page-cover iomem resource, map it
 * WC and pin the device. Publish only on success; errors preserve result and
 * unwind only acquired resources. No memory contents are read or initialized.
 *
 * bytes is the RAW extent. Page padding is reserved/mapped but is not part of
 * the access capability: callers must never access it. This is a software
 * bounds contract, not page-granular hardware enforcement. Use IO helpers and
 * explicit ordering, never cached aliases or plain C dereferences. Actual
 * backing, old-CPU/DSP lease, cache visibility and bus addressability remain
 * external prerequisites. request_mem_region does not exclude static aliases
 * or autonomous hardware. This view cannot be passed to the cold RAM APIs. */
int owner_aproc_retained_ram_claim(struct device *dev, const void *owner,
	unsigned int expected_physical, unsigned int expected_raw_bytes,
	struct owner_aproc_retained_ram_view *result);

/* Hold the claim mutex across a bounded callback on an immutable view copy.
 * Callback may sleep, must not reenter any retained RAM API or retain the view
 * pointer, and must enforce genuine lifetime/ownership and IO ordering. No
 * failure drops resources or rolls back callback effects. Request/view/result
 * storage is caller-owned, separate and serialized through each operation. */
int owner_aproc_retained_ram_access(struct device *dev, const void *owner,
	const struct owner_aproc_retained_ram_view *view,
	int (*access)(const struct owner_aproc_retained_ram_view *live, void *context),
	void *context);

/* A zero guard result must mean ALL CPU, IRQ and hardware users have stopped
 * and remain excluded through teardown. Uncertainty must fail. The guard runs
 * with the claim mutex held and cannot reenter these APIs. On any failure keep
 * mapping, device pin and resource claim. Success unmaps/releases bookkeeping;
 * the physical page cover remains boot reserved. Stale generations cannot
 * release a later claim. No software-only stopped substitute is supplied. */
int owner_aproc_retained_ram_release(struct device *dev, const void *owner,
	const struct owner_aproc_retained_ram_view *view,
	int (*verify_stopped)(void *context), void *context);
#endif
