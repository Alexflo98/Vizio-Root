/* Host Linux boundary model; includes the real adapter and links real mute. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define __iomem
#define OWNER_APROC_MUTE_LINUX_TEST 1
#define EXPORT_SYMBOL_GPL(name) extern int test_export_##name
#define DEFINE_MUTEX(name) struct test_mutex name = { PTHREAD_MUTEX_INITIALIZER }
#include "aproc_mute_linux.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define TARGET ((1u << 5) | (1u << 11))
struct test_mutex { pthread_mutex_t native; };
typedef struct { pthread_mutex_t native; } spinlock_t;
struct module { unsigned int references; };
struct device_node { unsigned int references; };
struct resource { int present; };
static spinlock_t mt53xx_bim_lock = { PTHREAD_MUTEX_INITIALIZER };
static _Thread_local int atomic_context, irq_off, mutex_depth, spin_depth;
static struct module client;
static struct device_node chosen;
static struct resource resource;
static int identity, other_identity, node_present, property_present;
static int fail_pin, fail_region, fail_map, mapped;
static unsigned int online_cpus, pin_gets, pin_puts, requests, releases, maps, unmaps;
static unsigned int registers[19], reads, writes, time_calls, expire_time_call;
static unsigned int corrupt_read, corrupt_mask, input_stuck, ignore_write;
static unsigned long long now_ns, expiry_delta;
static char profile[64];
static int profile_len;
static int MUC_aPwrGpio[4], MUC_aPwrPolarity[4], MUC_aOCGpio[4];
static int MUC_aOCPolarity[4], MUC_aPortUsing[4];
static const int usb_expected[5][4] = {
	{-1, 213, -1, -1}, {-1, 1, -1, -1}, {-1, 404, -1, -1},
	{-1, 0, -1, -1}, {0, 1, 1, 0}
};
static int *const usb_fields[] = {
	MUC_aPwrGpio, MUC_aPwrPolarity, MUC_aOCGpio, MUC_aOCPolarity, MUC_aPortUsing
};
struct event { char kind; unsigned int offset, value, time_call; };
static struct event events[128];
static unsigned int event_count, cases;
static struct owner_aproc_mute_lease lease, lease_sentinel;
static struct owner_aproc_mute_linux_report report, report_sentinel;
static pthread_mutex_t gate_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_condition = PTHREAD_COND_INITIALIZER;
static unsigned int hold_read;
static int gate_entered, gate_continue;

static int in_atomic(void) { return atomic_context; }
static int irqs_disabled(void) { return irq_off; }
static unsigned int num_online_cpus(void) { assert(mutex_depth); return online_cpus; }
static int mutex_trylock(struct test_mutex *mutex)
{
	int rc;
	assert(!mutex_depth && !spin_depth);
	rc = pthread_mutex_trylock(&mutex->native);
	assert(rc == 0 || rc == EBUSY);
	if (!rc) mutex_depth = 1;
	return !rc;
}
static void mutex_unlock(struct test_mutex *mutex)
{
	assert(mutex_depth == 1 && !spin_depth);
	mutex_depth = 0;
	assert(!pthread_mutex_unlock(&mutex->native));
}
static int spin_try(spinlock_t *lock, unsigned long *flags)
{
	int rc;
	assert(lock == &mt53xx_bim_lock && mutex_depth && !spin_depth);
	*flags = (unsigned long)irq_off; irq_off = 1;
	rc = pthread_mutex_trylock(&lock->native);
	assert(rc == 0 || rc == EBUSY);
	if (rc) irq_off = (int)*flags;
	else spin_depth = 1;
	return !rc;
}
#define spin_trylock_irqsave(lock,flags) spin_try((lock), &(flags))
static void spin_unlock_irqrestore(spinlock_t *lock, unsigned long flags)
{
	assert(lock == &mt53xx_bim_lock && spin_depth == 1 && irq_off);
	spin_depth = 0;
	assert(!pthread_mutex_unlock(&lock->native));
	irq_off = (int)flags;
}
static struct device_node *of_find_node_by_path(const char *path)
{
	assert(mutex_depth && !spin_depth && !strcmp(path, "/chosen"));
	if (!node_present) return NULL;
	++chosen.references; return &chosen;
}
static const void *of_get_property(struct device_node *node, const char *name, int *len)
{
	assert(mutex_depth && node == &chosen && chosen.references == 1);
	assert(!strcmp(name, "owner,mute-profile"));
	*len = profile_len;
	return property_present ? profile : NULL;
}
static void of_node_put(struct device_node *node)
{
	assert(mutex_depth && node == &chosen && chosen.references == 1);
	--chosen.references;
}
static int try_module_get(struct module *module)
{
	assert(mutex_depth && !spin_depth && module == &client); ++pin_gets;
	if (fail_pin) return 0;
	++module->references; return 1;
}
static void module_put(struct module *module)
{
	assert(mutex_depth && !spin_depth && module == &client && module->references == 1);
	--module->references; ++pin_puts;
}
static struct resource *request_mem_region_exclusive(unsigned long physical,
	unsigned int bytes, const char *name)
{
	assert(mutex_depth && !spin_depth && physical == 0xf0028640ul && bytes == 76);
	assert(!strcmp(name, "owner-mute-diagnostic") && !resource.present);
	++requests;
	if (fail_region) return NULL;
	resource.present = 1; return &resource;
}
static void release_mem_region(unsigned long physical, unsigned int bytes)
{
	assert(mutex_depth && !spin_depth && physical == 0xf0028640ul && bytes == 76);
	assert(resource.present && !mapped);
	resource.present = 0; ++releases;
}
static void *ioremap(unsigned long physical, unsigned int bytes)
{
	assert(mutex_depth && !spin_depth && physical == 0xf0028640ul && bytes == 76);
	assert(resource.present && !mapped); ++maps;
	if (fail_map) return NULL;
	mapped = 1; return registers;
}
static void iounmap(void *pointer)
{
	assert(mutex_depth && !spin_depth && pointer == registers && mapped && resource.present);
	mapped = 0; ++unmaps;
}
static unsigned long long ktime_get_ns(void)
{
	assert(mutex_depth && !memcmp(&report, &report_sentinel, sizeof(report)));
	if (++time_calls == expire_time_call) now_ns += expiry_delta;
	return now_ns;
}
static unsigned int offset_of(const void *pointer, int write)
{
	uintptr_t first = (uintptr_t)registers, at = (uintptr_t)pointer;
	unsigned int offset;
	assert(mutex_depth && spin_depth && irq_off && mapped && resource.present);
	assert(at >= first && at < first + sizeof(registers) && !((at - first) & 3));
	offset = 0x28640u + (unsigned int)(at - first);
	assert(offset == 0x28640 || offset == 0x2864c || offset == 0x28684 ||
		offset == 0x28688 || (!write && offset == 0x28658));
	return offset;
}
static void note(char kind, unsigned int offset, unsigned int value)
{
	assert(!memcmp(&report, &report_sentinel, sizeof(report)));
	assert(event_count < COUNT(events));
	events[event_count++] = (struct event){kind, offset, value, time_calls};
}
static void wait_in_read(void)
{
	assert(!pthread_mutex_lock(&gate_mutex));
	if (hold_read == reads) {
		gate_entered = 1; assert(!pthread_cond_broadcast(&gate_condition));
		while (!gate_continue) assert(!pthread_cond_wait(&gate_condition, &gate_mutex));
	}
	assert(!pthread_mutex_unlock(&gate_mutex));
}
static unsigned int readl(const void *pointer)
{
	unsigned int offset = offset_of(pointer, 0), value = *(const unsigned int *)pointer;
	++reads; wait_in_read();
	/* Pad response is explicitly modeled, not evidence of physical mute. */
	if (offset == 0x28658) {
		unsigned int mask = 0;
		if ((registers[3] & (1u << 5)) && !(registers[17] & (7u << 15))) mask |= 1u << 5;
		if ((registers[3] & (1u << 11)) && !(registers[18] & (7u << 6))) mask |= 1u << 11;
		value = (value & ~mask) | (registers[0] & mask);
		value ^= input_stuck;
	}
	if (reads == corrupt_read) value ^= corrupt_mask;
	note('r', offset, value); return value;
}
static void writel(unsigned int value, void *pointer)
{
	unsigned int offset = offset_of(pointer, 1), mask, wanted;
	/* Stage-failure cases can skip some writes, so determine each requested
	 * target from the sole changed field and the observed previous reads. */
	assert(event_count && events[event_count - 1].kind == 'r');
	assert(events[event_count - 1].offset == offset);
	if (offset == 0x28684) { mask = 7u << 15; wanted = 0; }
	else if (offset == 0x28688) { mask = 7u << 6; wanted = 0; }
	else {
		/* Only GPIO205-low or GPIO211-high may be requested. */
		unsigned int before = events[event_count - 1].value;
		if (offset == 0x28640) {
			assert(value == (before & ~(1u << 5)) || value == (before | (1u << 11)));
		} else assert(value == (before | (1u << 5)) || value == (before | (1u << 11)));
		mask = TARGET; wanted = value & TARGET;
	}
	assert(value == ((events[event_count - 1].value & ~mask) | wanted));
	++writes; note('w', offset, value);
	if (writes != ignore_write) *(unsigned int *)pointer = value;
}

#include "aproc_mute_linux.c"

/* A model reboot is the only reset for retained written leases. It occurs
 * between independent cases after checking production release refusal. */
static void reboot_model(void)
{
	unsigned int i;
	assert(!mutex_depth && !spin_depth && !chosen.references);
	memset(&mute_device, 0, sizeof(mute_device));
	client.references = 0; resource.present = mapped = 0;
	atomic_context = irq_off = fail_pin = fail_region = fail_map = 0;
	pin_gets = pin_puts = requests = releases = maps = unmaps = 0;
	reads = writes = time_calls = expire_time_call = event_count = 0;
	corrupt_read = corrupt_mask = input_stuck = ignore_write = 0;
	now_ns = 1000000; expiry_delta = OWNER_MUTE_DEADLINE_NS; online_cpus = 1;
	for (i = 0; i < COUNT(registers); ++i) registers[i] = 0xa5a5a5a5u ^ (i * 0x13579bdu);
	registers[0] = (registers[0] & ~TARGET) | (1u << 5) | (1u << 13) | (1u << 26);
	registers[3] |= TARGET;
	registers[17] &= ~(7u << 15); registers[18] &= ~(7u << 6);
	node_present = property_present = 1;
	memset(profile, 0, sizeof(profile)); memcpy(profile, OWNER_MUTE_PROFILE, sizeof(OWNER_MUTE_PROFILE));
	profile_len = (int)sizeof(OWNER_MUTE_PROFILE);
	for (i = 0; i < COUNT(usb_fields); ++i) memcpy(usb_fields[i], usb_expected[i], sizeof(usb_expected[i]));
	memset(&lease, 0xa5, sizeof(lease)); lease_sentinel = lease;
	memset(&report, 0x5a, sizeof(report)); report_sentinel = report;
	assert(!pthread_mutex_lock(&gate_mutex));
	hold_read = 0; gate_entered = gate_continue = 0;
	assert(!pthread_mutex_unlock(&gate_mutex));
}
static void reset_report(void)
{
	memset(&report, 0x5a, sizeof(report)); report_sentinel = report;
}
static void claim(void)
{
	assert(!owner_aproc_mute_claim_linux(&identity, &client, &lease));
	assert(lease.generation && mapped && resource.present && client.references == 1);
	assert(!reads && !writes && !chosen.references && !time_calls);
}
static void retained(void)
{
	unsigned int before = event_count;
	assert(mute_device.io == registers && mapped && resource.present && client.references == 1);
	assert(owner_aproc_mute_release_linux(&identity, &lease) == -EBUSY);
	assert(event_count == before && !releases && !unmaps && !pin_puts);
}
static void check_pin(const struct owner_aproc_mute_pin_report *p, unsigned int value)
{
	assert(p->phase == OWNER_MUTE_CHECKED && !p->drive_result);
	assert(p->valid == 15 && !p->mismatched && !p->route && p->direction == 1);
	assert(p->output == value && p->input == value);
}
static void successful_assertion(void)
{
	unsigned int before[19], i;
	static const unsigned int sequence[] = {
		0x28640, 0x2864c, 0x28658, 0x28684, 0x28688,
		0x28640, 0x28640, 0x28640, 0x2864c, 0x2864c, 0x2864c,
		0x28684, 0x28684, 0x28684, 0x28684, 0x2864c, 0x28640, 0x28658,
		0x28640, 0x28640, 0x28640, 0x2864c, 0x2864c, 0x2864c,
		0x28688, 0x28688, 0x28688, 0x28688, 0x2864c, 0x28640, 0x28658
	};
	reboot_model(); claim(); memcpy(before, registers, sizeof(before));
	assert(!owner_aproc_mute_assert_linux(&identity, &lease, &report));
	assert(event_count == 31 && reads == 25 && writes == 6 && time_calls == 63);
	for (i = 0; i < COUNT(sequence); ++i) {
		unsigned int is_write = i == 6 || i == 9 || i == 12 || i == 19 || i == 22 || i == 25;
		assert(events[i].offset == sequence[i] && events[i].kind == (is_write ? 'w' : 'r'));
		assert(events[i].time_call == 2 + i * 2);
	}
	assert(report.preflight_valid == 31 && report.core_ran && !report.core_result);
	assert(report.writes_attempted == 6 && !report.deadline_expired);
	assert(report.preflight[0] == before[0] && report.preflight[1] == before[3]);
	assert(report.preflight[3] == before[17] && report.preflight[4] == before[18]);
	check_pin(&report.pins.amplifier, 0); check_pin(&report.pins.codec, 1);
	for (i = 1; i < COUNT(registers); ++i) assert(registers[i] == before[i]);
	assert(registers[0] == ((before[0] & ~(1u << 5)) | (1u << 11)));
	assert((registers[0] & ((1u << 13) | (1u << 26))) == ((1u << 13) | (1u << 26)));
	assert(!irq_off && !mutex_depth && !spin_depth);
	retained(); reset_report();
	assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -EALREADY);
	assert(event_count == 31 && !memcmp(&report, &report_sentinel, sizeof(report))); ++cases;
}

static void claim_unwind(void)
{
	unsigned int which;
	for (which = 0; which < 3; ++which) {
		reboot_model();
		fail_pin = which == 0; fail_region = which == 1; fail_map = which == 2;
		assert(owner_aproc_mute_claim_linux(&identity, &client, &lease) ==
			(which == 0 ? -ENODEV : which == 1 ? -EBUSY : -ENOMEM));
		assert(!reads && !writes && !mapped && !resource.present && !client.references);
		assert(!memcmp(&lease, &lease_sentinel, sizeof(lease)) && !mute_device.generation);
		assert(pin_gets == 1 && pin_puts == (which != 0));
		assert(requests == (which != 0) && maps == (which == 2));
		assert(releases == (which == 2) && !unmaps && !chosen.references); ++cases;
	}
	reboot_model();
	assert(!owner_aproc_mute_claim_linux(&identity, NULL, &lease));
	assert(!pin_gets && !client.references && !reads && !writes);
	assert(!owner_aproc_mute_release_linux(&identity, &lease));
	assert(unmaps == 1 && releases == 1 && !pin_puts); ++cases;
}

static void profile_refusals(void)
{
	unsigned int which, field, port, stage;
	for (which = 0; which < 6; ++which) {
		reboot_model();
		if (which == 0) node_present = 0;
		if (which == 1) property_present = 0;
		if (which == 2) --profile_len;
		if (which == 3) ++profile_len;
		if (which == 4) profile[0] ^= 1;
		if (which == 5) profile[sizeof(OWNER_MUTE_PROFILE) - 1] = 'x';
		assert(owner_aproc_mute_claim_linux(&identity, &client, &lease) == -EPERM);
		assert(!chosen.references && !pin_gets && !requests && !reads && !writes);
		assert(!memcmp(&lease, &lease_sentinel, sizeof(lease))); ++cases;
	}
	for (stage = 0; stage < 2; ++stage)
	for (field = 0; field < COUNT(usb_fields); ++field)
	for (port = 0; port < 4; ++port) {
		reboot_model(); if (stage) claim();
		usb_fields[field][port] ^= 1;
		assert((stage ? owner_aproc_mute_assert_linux(&identity, &lease, &report) :
			owner_aproc_mute_claim_linux(&identity, &client, &lease)) == -EPERM);
		assert(!reads && !writes && !mute_device.attempted && !chosen.references);
		assert(!memcmp(&report, &report_sentinel, sizeof(report)));
		usb_fields[field][port] ^= 1;
		if (stage) assert(!owner_aproc_mute_release_linux(&identity, &lease));
		else assert(!pin_gets && !memcmp(&lease, &lease_sentinel, sizeof(lease)));
		++cases;
	}
	for (stage = 0; stage < 2; ++stage)
	for (which = 0; which < 3; ++which) {
		reboot_model(); if (stage) claim(); online_cpus = which == 0 ? 0 : which + 1;
		assert((stage ? owner_aproc_mute_assert_linux(&identity, &lease, &report) :
			owner_aproc_mute_claim_linux(&identity, &client, &lease)) == -EPERM);
		assert(!reads && !writes && !mute_device.attempted);
		assert(!memcmp(&report, &report_sentinel, sizeof(report))); ++cases;
	}
}

static void identity_context_and_lifecycle(void)
{
	struct owner_aproc_mute_lease old, wrong;
	unsigned int context, operation;
	for (context = 0; context < 2; ++context)
	for (operation = 0; operation < 3; ++operation) {
		reboot_model(); if (operation) claim();
		atomic_context = context == 0; irq_off = context == 1;
		assert((operation == 0 ? owner_aproc_mute_claim_linux(&identity, &client, &lease) :
			operation == 1 ? owner_aproc_mute_assert_linux(&identity, &lease, &report) :
			owner_aproc_mute_release_linux(&identity, &lease)) == -EWOULDBLOCK);
		assert(!reads && !writes && !mute_device.attempted);
		assert(!memcmp(&report, &report_sentinel, sizeof(report)));
		if (!operation) assert(!memcmp(&lease, &lease_sentinel, sizeof(lease)));
		atomic_context = irq_off = 0; ++cases;
	}
	reboot_model(); claim(); old = lease;
	wrong.generation = 0;
	assert(owner_aproc_mute_assert_linux(&identity, &wrong, &report) == -EPERM);
	assert(owner_aproc_mute_release_linux(&identity, &wrong) == -EPERM);
	assert(owner_aproc_mute_assert_linux(&other_identity, &lease, &report) == -EPERM);
	assert(owner_aproc_mute_release_linux(&other_identity, &lease) == -EPERM);
	wrong = lease_sentinel;
	assert(owner_aproc_mute_claim_linux(&other_identity, &client, &wrong) == -EBUSY);
	assert(wrong.generation == lease_sentinel.generation && client.references == 1);
	assert(!owner_aproc_mute_release_linux(&identity, &lease));
	assert(!owner_aproc_mute_claim_linux(&identity, &client, &lease));
	assert(lease.generation == old.generation + 1);
	assert(owner_aproc_mute_assert_linux(&identity, &old, &report) == -EPERM);
	assert(owner_aproc_mute_release_linux(&identity, &old) == -EPERM);
	assert(!reads && !writes && !memcmp(&report, &report_sentinel, sizeof(report)));
	assert(!owner_aproc_mute_release_linux(&identity, &lease));
	assert(owner_aproc_mute_release_linux(&identity, &lease) == -EPERM); ++cases;
	reboot_model(); mute_device.generation = ~0u - 1u; claim();
	assert(lease.generation == ~0u);
	assert(!owner_aproc_mute_release_linux(&identity, &lease)); old = lease;
	assert(owner_aproc_mute_claim_linux(&identity, &client, &lease) == -EOVERFLOW);
	assert(lease.generation == old.generation && pin_gets == 1 && requests == 1); ++cases;
}

static void invalid_arguments_and_offsets(void)
{
	unsigned int i;
	struct mute_operation op = {0, 0, 0};
	static const unsigned int invalid_offsets[] = {
		0, 0x2863c, 0x28641, 0x28644, 0x28650, 0x2866c, 0x28680, 0x2868c, ~0u
	};
	reboot_model();
	assert(owner_aproc_mute_claim_linux(NULL, &client, &lease) == -EINVAL);
	assert(owner_aproc_mute_claim_linux(&identity, &client, NULL) == -EINVAL);
	assert(owner_aproc_mute_assert_linux(NULL, &lease, &report) == -EINVAL);
	assert(owner_aproc_mute_assert_linux(&identity, NULL, &report) == -EINVAL);
	assert(owner_aproc_mute_assert_linux(&identity, &lease, NULL) == -EINVAL);
	assert(owner_aproc_mute_release_linux(NULL, &lease) == -EINVAL);
	assert(owner_aproc_mute_release_linux(&identity, NULL) == -EINVAL);
	assert(!memcmp(&lease, &lease_sentinel, sizeof(lease)));
	assert(!memcmp(&report, &report_sentinel, sizeof(report)));
	assert(!pin_gets && !requests && !reads && !writes); ++cases;
	for (i = 0; i < COUNT(invalid_offsets); ++i) {
		unsigned int value = 0xfeedfaceu;
		assert(mute_read(&op, invalid_offsets[i], &value) == -EINVAL && value == 0xfeedfaceu);
		assert(mute_write(&op, invalid_offsets[i], ~0u) == -EINVAL);
		assert(!reads && !writes && !time_calls && !op.writes && !mute_device.changed); ++cases;
	}
	assert(mute_write(&op, 0x28658, 0) == -EINVAL && !writes); ++cases;
}

static void preflight_refusals(void)
{
	unsigned int i;
	for (i = 0; i < 8; ++i) {
		reboot_model(); claim();
		if (i < 2) registers[3] &= ~(1u << (i ? 11 : 5));
		else if (i < 5) registers[17] |= 1u << (15 + i - 2);
		else registers[18] |= 1u << (6 + i - 5);
		assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -EPERM);
		assert(reads == 5 && !writes && report.preflight_valid == 31 && !report.core_ran);
		assert(!report.deadline_expired && !report.writes_attempted && mute_device.attempted);
		reset_report();
		assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -EALREADY);
		assert(reads == 5 && !memcmp(&report, &report_sentinel, sizeof(report)));
		assert(!owner_aproc_mute_release_linux(&identity, &lease));
		assert(!mapped && !resource.present && !client.references); ++cases;
	}
}

static void deadline_boundaries(void)
{
	struct event baseline[31];
	unsigned int expiry, i, expected_events, valid, expected_writes;
	reboot_model(); claim(); assert(!owner_aproc_mute_assert_linux(&identity, &lease, &report));
	memcpy(baseline, events, sizeof(baseline));
	for (expiry = 2; expiry <= 63; ++expiry) {
		reboot_model(); claim(); expire_time_call = expiry;
		assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -ETIMEDOUT);
		expected_events = (expiry - 1) / 2;
		assert(event_count == expected_events && report.deadline_expired);
		assert(!irq_off && !mutex_depth && !spin_depth);
		expected_writes = 0;
		for (i = 0; i < expected_events; ++i) {
			assert(events[i].kind == baseline[i].kind && events[i].offset == baseline[i].offset);
			assert(events[i].value == baseline[i].value);
			if (events[i].kind == 'w') ++expected_writes;
		}
		valid = (expiry - 2) / 2;
		if (valid > 5) valid = 5;
		assert(report.preflight_valid == ((1u << valid) - 1));
		assert(report.core_ran == (expiry >= 12));
		assert(report.writes_attempted == expected_writes && writes == expected_writes);
		assert(mute_device.changed == (expected_writes != 0));
		if (report.core_ran) assert(report.core_result == OWNER_MUTE_IO);
		if (expected_writes) retained();
		else assert(!owner_aproc_mute_release_linux(&identity, &lease));
		/* A late write still changed hardware, even though its callback failed. */
		if (expected_events && baseline[expected_events - 1].kind == 'w') {
			const struct event *e = &baseline[expected_events - 1];
			assert(registers[(e->offset - 0x28640) / 4] == e->value);
		}
		++cases;
	}
	reboot_model(); claim(); expire_time_call = 15; expiry_delta = OWNER_MUTE_DEADLINE_NS - 1;
	assert(!owner_aproc_mute_assert_linux(&identity, &lease, &report));
	assert(!report.deadline_expired && report.writes_attempted == 6); retained(); ++cases;
}

static void pure_partial_reports(void)
{
	unsigned int i;
	for (i = 0; i < 3; ++i) {
		reboot_model(); claim();
		if (i == 0) { corrupt_read = 7; corrupt_mask = 1u << 5; }
		if (i == 1) ignore_write = 1;
		if (i == 2) input_stuck = TARGET;
		assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -EIO);
		assert(report.preflight_valid == 31 && report.core_ran && !report.deadline_expired);
		assert(report.core_result == OWNER_MUTE_MISMATCH && report.writes_attempted == writes);
		if (i < 2) {
			assert(report.pins.amplifier.phase == OWNER_MUTE_OUTPUT);
			assert(report.pins.amplifier.drive_result == OWNER_MUTE_MISMATCH);
			assert(report.pins.amplifier.valid == 15 && writes == 4);
			check_pin(&report.pins.codec, 1);
			assert(report.pins.amplifier.mismatched == (i == 1 ? 12u : 0u));
		} else {
			assert(writes == 6 && report.pins.amplifier.valid == 15 && report.pins.codec.valid == 15);
			assert(report.pins.amplifier.mismatched == OWNER_MUTE_INPUT_VALID);
			assert(report.pins.codec.mismatched == OWNER_MUTE_INPUT_VALID);
		}
		retained(); ++cases;
	}
}

static void wait_entered(void)
{
	struct timespec until;
	assert(!clock_gettime(CLOCK_REALTIME, &until)); until.tv_sec += 5;
	assert(!pthread_mutex_lock(&gate_mutex));
	while (!gate_entered) assert(!pthread_cond_timedwait(&gate_condition, &gate_mutex, &until));
	assert(!pthread_mutex_unlock(&gate_mutex));
}
static void let_continue(void)
{
	assert(!pthread_mutex_lock(&gate_mutex));
	gate_continue = 1; assert(!pthread_cond_broadcast(&gate_condition));
	assert(!pthread_mutex_unlock(&gate_mutex));
}
struct worker { int rc, mode; };
static void *worker_run(void *context)
{
	struct worker *w = context;
	if (w->mode == 0) {
		w->rc = owner_aproc_mute_assert_linux(&identity, &lease, &report);
		assert(!mutex_depth && !spin_depth && !irq_off);
	} else {
		pthread_mutex_t *lock = w->mode == 1 ? &mt53xx_bim_lock.native : &mute_mutex.native;
		assert(!pthread_mutex_lock(lock));
		assert(!pthread_mutex_lock(&gate_mutex));
		gate_entered = 1; assert(!pthread_cond_broadcast(&gate_condition));
		while (!gate_continue) assert(!pthread_cond_wait(&gate_condition, &gate_mutex));
		assert(!pthread_mutex_unlock(&gate_mutex));
		assert(!pthread_mutex_unlock(lock)); w->rc = 0;
	}
	return NULL;
}
static void concurrent_exclusion(void)
{
	pthread_t thread;
	struct worker w;
	struct owner_aproc_mute_linux_report other, sentinel;
	struct owner_aproc_mute_lease other_lease;
	unsigned int mode;
	for (mode = 1; mode <= 2; ++mode) {
		reboot_model(); claim(); w = (struct worker){-1, (int)mode};
		assert(!pthread_create(&thread, NULL, worker_run, &w)); wait_entered();
		assert(owner_aproc_mute_assert_linux(&identity, &lease, &report) == -EBUSY);
		assert(!reads && !writes && !mute_device.attempted && !irq_off);
		assert(!memcmp(&report, &report_sentinel, sizeof(report)));
		if (mode == 2) {
			other_lease = lease_sentinel;
			assert(owner_aproc_mute_claim_linux(&other_identity, &client, &other_lease) == -EBUSY);
			assert(other_lease.generation == lease_sentinel.generation);
			assert(owner_aproc_mute_release_linux(&identity, &lease) == -EBUSY);
		}
		let_continue(); assert(!pthread_join(thread, NULL) && !w.rc);
		assert(!owner_aproc_mute_assert_linux(&identity, &lease, &report)); retained(); ++cases;
	}
	reboot_model(); claim(); hold_read = 1; w = (struct worker){-1, 0};
	assert(!pthread_create(&thread, NULL, worker_run, &w)); wait_entered();
	memset(&other, 0x35, sizeof(other)); sentinel = other; other_lease = lease_sentinel;
	assert(owner_aproc_mute_assert_linux(&identity, &lease, &other) == -EBUSY);
	assert(!memcmp(&other, &sentinel, sizeof(other)));
	assert(owner_aproc_mute_release_linux(&identity, &lease) == -EBUSY);
	assert(owner_aproc_mute_claim_linux(&other_identity, &client, &other_lease) == -EBUSY);
	assert(other_lease.generation == lease_sentinel.generation);
	/* Both the owner mutex and shared GPIO lock cover preflight and every IO. */
	assert(pthread_mutex_trylock(&mt53xx_bim_lock.native) == EBUSY);
	let_continue(); assert(!pthread_join(thread, NULL) && !w.rc);
	check_pin(&report.pins.amplifier, 0); check_pin(&report.pins.codec, 1); retained(); ++cases;
}

int main(void)
{
	successful_assertion(); claim_unwind(); profile_refusals();
	identity_context_and_lifecycle(); invalid_arguments_and_offsets();
	preflight_refusals(); deadline_boundaries(); pure_partial_reports(); concurrent_exclusion();
	printf("PASS: %u mute Linux boundary cases; retained leases, 62 MMIO deadline boundaries and pthread lock exclusion\n", cases);
	return 0;
}
