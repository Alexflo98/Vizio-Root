#include "aproc_clock_linux.h"
#ifndef OWNER_APROC_CLOCK_LINUX_TEST
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/string.h>
#include <linux/timekeeping.h>
#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || \
    !defined(CONFIG_MACH_MT5886) || defined(CONFIG_MT53XX_EMI)
#error "Clock backend requires the pinned ARM32 MT5886 physical IO layout"
#endif
#endif

#define CLOCK_PHYSICAL 0xf000d0c0ul
#define CLOCK_BYTES 16u
#define CLOCK_CONTROL 0xd0c0u
#define CLOCK_COUNTER 0xd0ccu
#define CLOCK_FIELDS 0x77f03u
#define CLOCK_UNSETTLED 0xc0008000u

static DEFINE_MUTEX(clock_mutex);
static struct {
	const void *owner;
	struct module *client;
	void __iomem *io;
	unsigned int generation, expected;
	int changed, poisoned;
} clock_meter;

struct clock_operation {
	unsigned long long started;
	unsigned int writes;
	int expired;
};

static int clock_context_ok(void)
{
	return !in_atomic() && !irqs_disabled();
}

static int clock_profile_ok(void)
{
	struct device_node *chosen = of_find_node_by_path("/chosen");
	const char *value;
	int len, ok;
	if (!chosen)
		return 0;
	value = of_get_property(chosen, "owner,clock-meter-profile", &len);
	ok = value && len == (int)sizeof(OWNER_CLOCK_PROFILE) &&
		!memcmp(value, OWNER_CLOCK_PROFILE, sizeof(OWNER_CLOCK_PROFILE));
	of_node_put(chosen);
	return ok;
}

static int clock_lease_ok(const void *owner,
	const struct owner_aproc_clock_lease *lease)
{
	return clock_meter.io && clock_meter.owner == owner &&
		lease->generation && lease->generation == clock_meter.generation;
}

static int clock_deadline(struct clock_operation *op)
{
	if (ktime_get_ns() - op->started >= OWNER_CLOCK_DEADLINE_NS)
		op->expired = 1;
	return op->expired ? -ETIMEDOUT : 0;
}

static int clock_read(void *context, unsigned int offset, unsigned int *value)
{
	struct clock_operation *op = context;
	if ((offset != CLOCK_CONTROL && offset != CLOCK_COUNTER) || clock_deadline(op))
		return -EIO;
	*value = readl((unsigned char __iomem *)clock_meter.io + offset - CLOCK_CONTROL);
	return clock_deadline(op);
}

static int clock_write(void *context, unsigned int offset, unsigned int value)
{
	struct clock_operation *op = context;
	if (offset != CLOCK_CONTROL || clock_deadline(op))
		return -EIO;
	++op->writes;
	clock_meter.changed = 1;
	writel(value, clock_meter.io);
	return clock_deadline(op);
}

static int clock_delay(void *context, unsigned int us)
{
	struct clock_operation *op = context;
	if ((us != 1 && us != 10 && us != 20) || clock_deadline(op))
		return -EIO;
	udelay(us);
	return clock_deadline(op);
}

int owner_aproc_clock_claim_linux(const void *owner, struct module *client,
	struct owner_aproc_clock_lease *lease)
{
	int rc = 0;
	void __iomem *io;
	if (!owner || !lease)
		return -EINVAL;
	if (!clock_context_ok())
		return -EWOULDBLOCK;
	mutex_lock(&clock_mutex);
	if (clock_meter.io) { rc = -EBUSY; goto done; }
	if (clock_meter.generation == ~0u) { rc = -EOVERFLOW; goto done; }
	if (!clock_profile_ok()) { rc = -EPERM; goto done; }
	if (client && !try_module_get(client)) { rc = -ENODEV; goto done; }
	if (!request_mem_region_exclusive(CLOCK_PHYSICAL, CLOCK_BYTES, "owner-clock-meter")) {
		rc = -EBUSY; goto unpin;
	}
	io = ioremap(CLOCK_PHYSICAL, CLOCK_BYTES);
	if (!io) {
		release_mem_region(CLOCK_PHYSICAL, CLOCK_BYTES);
		rc = -ENOMEM; goto unpin;
	}
	clock_meter.io = io;
	clock_meter.owner = owner;
	clock_meter.client = client;
	clock_meter.changed = clock_meter.poisoned = 0;
	clock_meter.expected = 0;
	lease->generation = ++clock_meter.generation;
	goto done;
unpin:
	if (client)
		module_put(client);
done:
	mutex_unlock(&clock_mutex);
	return rc;
}

static int clock_arguments(const void *owner, const struct owner_aproc_clock_lease *lease,
	unsigned int source, unsigned int polls, const void *result)
{
	if (!owner || !lease || !result ||
	    (source != OWNER_APROC_CLOCK_APLL1 && source != OWNER_APROC_CLOCK_APLL2) ||
	    !polls || polls > OWNER_APROC_CLOCK_MAX_POLLS)
		return -EINVAL;
	return clock_context_ok() ? 0 : -EWOULDBLOCK;
}

static int clock_observer_errno(int rc)
{
	switch (rc) {
	case OWNER_CLOCK_OK: return 0;
	case OWNER_CLOCK_INVALID: return -EINVAL;
	case OWNER_CLOCK_BUSY: case OWNER_CLOCK_RESET_SET: return -EBUSY;
	case OWNER_CLOCK_TIMEOUT: return -ETIMEDOUT;
	case OWNER_CLOCK_CANCELLED: return -ECANCELED;
	case OWNER_CLOCK_RANGE: return -ERANGE;
	case OWNER_CLOCK_UNOBSERVED: return -ENODATA;
	default: return -EIO;
	}
}

int owner_aproc_clock_measure_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease, unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_sample *result)
{
	struct owner_aproc_clock_sample sample;
	struct clock_operation op = { 0, 0, 0 };
	struct owner_aproc_register_io io = { &op, clock_read, clock_write };
	int rc = clock_arguments(owner, lease, source, max_polls, result);
	if (rc) return rc;
	mutex_lock(&clock_mutex);
	if (!clock_lease_ok(owner, lease)) { rc = -ESTALE; goto done; }
	if (clock_meter.poisoned) { rc = -EUCLEAN; goto done; }
	op.started = ktime_get_ns();
	rc = clock_observer_errno(owner_aproc_measure_audio_clock(&io, clock_delay,
		source, max_polls, &sample));
	if (clock_deadline(&op)) rc = -ETIMEDOUT;
	if (rc && op.writes) clock_meter.poisoned = 1;
	if (!rc) {
		clock_meter.expected = source << 8;
		*result = sample;
	}
done:
	mutex_unlock(&clock_mutex);
	return rc;
}

static int clock_diagnostic_errno(int rc)
{
	switch (rc) {
	case OWNER_CLOCK_DIAG_COMPLETE: return 0;
	case OWNER_CLOCK_DIAG_INVALID: return -EINVAL;
	case OWNER_CLOCK_DIAG_BUSY: case OWNER_CLOCK_DIAG_RESET_SET: return -EBUSY;
	case OWNER_CLOCK_DIAG_TIMEOUT: return -ETIMEDOUT;
	case OWNER_CLOCK_DIAG_CANCELLED: return -ECANCELED;
	case OWNER_CLOCK_DIAG_UNOBSERVED: return -ENODATA;
	default: return -EIO;
	}
}

int owner_aproc_clock_trace_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease, unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_diag *report)
{
	struct owner_aproc_clock_diag trace;
	struct clock_operation op = { 0, 0, 0 };
	struct owner_aproc_register_io io = { &op, clock_read, clock_write };
	int rc = clock_arguments(owner, lease, source, max_polls, report);
	if (rc) return rc;
	mutex_lock(&clock_mutex);
	if (!clock_lease_ok(owner, lease)) { rc = -ESTALE; goto done; }
	if (clock_meter.poisoned) { rc = -EUCLEAN; goto done; }
	op.started = ktime_get_ns();
	rc = owner_aproc_trace_audio_clock(&io, clock_delay, source, max_polls, &trace);
	if (rc != OWNER_CLOCK_DIAG_INVALID) *report = trace;
	rc = clock_diagnostic_errno(rc);
	if (clock_deadline(&op)) rc = -ETIMEDOUT;
	if (rc && op.writes) clock_meter.poisoned = 1;
	if (!rc) clock_meter.expected = source << 8;
done:
	mutex_unlock(&clock_mutex);
	return rc;
}

int owner_aproc_clock_release_linux(const void *owner,
	const struct owner_aproc_clock_lease *lease)
{
	struct clock_operation op = { 0, 0, 0 };
	unsigned int before, after;
	struct module *client;
	int rc = 0;
	if (!owner || !lease) return -EINVAL;
	if (!clock_context_ok()) return -EWOULDBLOCK;
	mutex_lock(&clock_mutex);
	if (!clock_lease_ok(owner, lease)) { rc = -ESTALE; goto done; }
	if (clock_meter.poisoned) { rc = -EUCLEAN; goto done; }
	if (clock_meter.changed) {
		op.started = ktime_get_ns();
		if (clock_read(&op, CLOCK_CONTROL, &before) || clock_read(&op, CLOCK_CONTROL, &after)) {
			rc = op.expired ? -ETIMEDOUT : -EIO; goto poison;
		}
		if ((before | after) & CLOCK_UNSETTLED) { rc = -EBUSY; goto poison; }
		if ((before & CLOCK_FIELDS) != clock_meter.expected ||
		    (after & CLOCK_FIELDS) != clock_meter.expected) { rc = -EIO; goto poison; }
	}
	client = clock_meter.client;
	iounmap(clock_meter.io);
	release_mem_region(CLOCK_PHYSICAL, CLOCK_BYTES);
	clock_meter.io = NULL;
	clock_meter.owner = NULL;
	clock_meter.client = NULL;
	if (client) module_put(client);
	goto done;
poison:
	clock_meter.poisoned = 1;
done:
	mutex_unlock(&clock_mutex);
	return rc;
}

EXPORT_SYMBOL_GPL(owner_aproc_clock_claim_linux);
EXPORT_SYMBOL_GPL(owner_aproc_clock_measure_linux);
EXPORT_SYMBOL_GPL(owner_aproc_clock_trace_linux);
EXPORT_SYMBOL_GPL(owner_aproc_clock_release_linux);
