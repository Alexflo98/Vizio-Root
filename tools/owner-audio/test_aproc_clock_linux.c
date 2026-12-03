/* Host-only Linux boundary model. Includes the real adapter, links real cores. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifndef EUCLEAN
#define EUCLEAN 117
#endif
#define __iomem
#define OWNER_APROC_CLOCK_LINUX_TEST 1
#define EXPORT_SYMBOL_GPL(name) extern int test_export_##name
#define DEFINE_MUTEX(name) struct test_mutex name = { PTHREAD_MUTEX_INITIALIZER }
#include "aproc_clock_linux.h"

struct test_mutex { pthread_mutex_t native; };
struct module { unsigned int references; };
struct device_node { unsigned int references; };
struct resource { int present; };
static _Thread_local int atomic_context, irq_off, lock_depth, worker_id;
static struct module client;
static struct device_node chosen;
static struct resource resource;
static int identity, other_identity, node_present, property_present;
static int fail_pin, fail_region, fail_map, mapped;
static unsigned int pin_gets, pin_puts, requests, releases, maps, unmaps;
static unsigned int reads, writes, delays, time_calls, expire_time_call;
static unsigned int registers[4], busy_per_start, pending, started;
static unsigned int clear_reset_on_delay, ignore_start, change_read, change_mask;
static unsigned int expire_delay, delay_calls;
static unsigned long long now_ns;
static char profile[64];
static int profile_len;
static unsigned int cases;
struct event { char kind; unsigned int value, time_call; int worker; };
static struct event events[8192];
static unsigned int event_count;
static pthread_mutex_t gate_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_condition = PTHREAD_COND_INITIALIZER;
static unsigned int lock_attempts, hold_read;
static int gate_entered, gate_continue;

static void note(char kind, unsigned int value)
{
	assert(lock_depth == 1 && event_count < sizeof(events) / sizeof(events[0]));
	events[event_count++] = (struct event){kind, value, time_calls, worker_id};
}
static int in_atomic(void) { return atomic_context; }
static int irqs_disabled(void) { return irq_off; }
static void mutex_lock(struct test_mutex *mutex)
{
	assert(!lock_depth);
	assert(!pthread_mutex_lock(&gate_mutex));
	++lock_attempts;
	assert(!pthread_cond_broadcast(&gate_condition));
	assert(!pthread_mutex_unlock(&gate_mutex));
	assert(!pthread_mutex_lock(&mutex->native));
	lock_depth = 1;
}
static void mutex_unlock(struct test_mutex *mutex)
{
	assert(lock_depth == 1);
	lock_depth = 0;
	assert(!pthread_mutex_unlock(&mutex->native));
}
static struct device_node *of_find_node_by_path(const char *path)
{
	assert(lock_depth && !strcmp(path, "/chosen"));
	if (!node_present) return NULL;
	++chosen.references;
	return &chosen;
}
static const void *of_get_property(struct device_node *node, const char *name, int *len)
{
	assert(lock_depth && node == &chosen && chosen.references == 1);
	assert(!strcmp(name, "owner,clock-meter-profile"));
	*len = profile_len;
	return property_present ? profile : NULL;
}
static void of_node_put(struct device_node *node)
{
	assert(lock_depth && node == &chosen && chosen.references == 1);
	--chosen.references;
}
static int try_module_get(struct module *module)
{
	assert(lock_depth && module == &client); ++pin_gets;
	if (fail_pin) return 0;
	++module->references;
	return 1;
}
static void module_put(struct module *module)
{
	assert(lock_depth && module == &client && module->references == 1);
	--module->references; ++pin_puts;
}
static struct resource *request_mem_region_exclusive(unsigned long physical,
	unsigned int bytes, const char *name)
{
	assert(lock_depth && physical == 0xf000d0c0ul && bytes == 16);
	assert(!strcmp(name, "owner-clock-meter") && !resource.present); ++requests;
	if (fail_region) return NULL;
	resource.present = 1; return &resource;
}
static void release_mem_region(unsigned long physical, unsigned int bytes)
{
	assert(lock_depth && physical == 0xf000d0c0ul && bytes == 16 && resource.present);
	assert(!mapped); resource.present = 0; ++releases;
}
static void *ioremap(unsigned long physical, unsigned int bytes)
{
	assert(lock_depth && physical == 0xf000d0c0ul && bytes == 16 && resource.present);
	assert(!mapped); ++maps;
	if (fail_map) return NULL;
	mapped = 1; return registers;
}
static void iounmap(void *pointer)
{
	assert(lock_depth && pointer == registers && mapped && resource.present);
	mapped = 0; ++unmaps;
}
static unsigned long long ktime_get_ns(void)
{
	assert(lock_depth); ++time_calls;
	if (time_calls == expire_time_call) now_ns += OWNER_CLOCK_DEADLINE_NS;
	return now_ns;
}
static unsigned int readl(const void *pointer)
{
	unsigned int result;
	assert(lock_depth && mapped && resource.present);
	assert(pointer == registers || pointer == registers + 3);
	++reads;
	assert(!pthread_mutex_lock(&gate_mutex));
	if (hold_read == reads) {
		gate_entered = 1;
		assert(!pthread_cond_broadcast(&gate_condition));
		while (!gate_continue) assert(!pthread_cond_wait(&gate_condition, &gate_mutex));
	}
	assert(!pthread_mutex_unlock(&gate_mutex));
	if (pointer == registers) {
		if (started && (registers[0] & OWNER_CLOCK_DIAG_BUSY_BIT)) {
			if (pending) --pending;
			else registers[0] &= ~OWNER_CLOCK_DIAG_BUSY_BIT;
		}
		if (reads == change_read) registers[0] ^= change_mask;
	}
	result = *(const unsigned int *)pointer;
	note('r', result); return result;
}
static void writel(unsigned int value, void *pointer)
{
	assert(lock_depth && mapped && resource.present && pointer == registers);
	++writes; registers[0] = value; note('w', value);
	if (value & OWNER_CLOCK_DIAG_BUSY_BIT) {
		started = 1; pending = busy_per_start;
		if (ignore_start) registers[0] &= ~OWNER_CLOCK_DIAG_BUSY_BIT;
	}
}
static void udelay(unsigned int us)
{
	assert(lock_depth && (us == 1 || us == 10 || us == 20));
	++delays; ++delay_calls; note('d', us); now_ns += (unsigned long long)us * 1000;
	if (us == 20 && clear_reset_on_delay)
		registers[0] &= ~(OWNER_CLOCK_DIAG_FAIL_BIT | OWNER_CLOCK_DIAG_RESET_BIT);
	if (delay_calls == expire_delay) now_ns += OWNER_CLOCK_DEADLINE_NS;
}

#include "aproc_clock_linux.c"

static struct owner_aproc_clock_lease lease, lease_sentinel;
static struct owner_aproc_clock_sample sample, sample_sentinel;
static struct owner_aproc_clock_diag report, report_sentinel;

/* Models a new boot between independent cases, including poisoned leases.
 * This deliberately bypasses production teardown only after retention checks. */
static void reboot_model(void)
{
	assert(!lock_depth && !chosen.references);
	memset(&clock_meter, 0, sizeof(clock_meter));
	client.references = 0; resource.present = mapped = 0;
	atomic_context = irq_off = fail_pin = fail_region = fail_map = 0;
	pin_gets = pin_puts = requests = releases = maps = unmaps = 0;
	reads = writes = delays = time_calls = expire_time_call = 0;
	started = pending = clear_reset_on_delay = ignore_start = change_read = change_mask = 0;
	expire_delay = delay_calls = event_count = 0; now_ns = 0;
	registers[0] = 0; registers[3] = 12583; busy_per_start = 1;
	node_present = property_present = 1;
	memset(profile, 0, sizeof(profile)); memcpy(profile, OWNER_CLOCK_PROFILE, sizeof(OWNER_CLOCK_PROFILE));
	profile_len = (int)sizeof(OWNER_CLOCK_PROFILE);
	memset(&lease, 0xa5, sizeof(lease)); lease_sentinel = lease;
	memset(&sample, 0xa5, sizeof(sample)); sample_sentinel = sample;
	memset(&report, 0xa5, sizeof(report)); report_sentinel = report;
	assert(!pthread_mutex_lock(&gate_mutex));
	lock_attempts = hold_read = 0; gate_entered = gate_continue = 0;
	assert(!pthread_mutex_unlock(&gate_mutex)); worker_id = 0;
}
static void claim(void)
{
	assert(!owner_aproc_clock_claim_linux(&identity, &client, &lease));
	assert(lease.generation == 1 && client.references == 1 && mapped && resource.present);
	assert(!reads && !writes && !chosen.references); ++cases;
}
static int measure(unsigned int source)
{
	++cases; return owner_aproc_clock_measure_linux(&identity, &lease, source, 4, &sample);
}
static int trace(unsigned int source)
{
	++cases; return owner_aproc_clock_trace_linux(&identity, &lease, source, 4, &report);
}
static void retained(void)
{
	assert(clock_meter.io == registers && resource.present && mapped && client.references == 1);
	assert(!releases && !unmaps && !pin_puts);
}
static void poisoned(void)
{
	unsigned int old_reads = reads, old_writes = writes;
	retained(); assert(clock_meter.poisoned);
	assert(measure(3) == -EUCLEAN);
	assert(trace(3) == -EUCLEAN);
	assert(owner_aproc_clock_release_linux(&identity, &lease) == -EUCLEAN); ++cases;
	assert(reads == old_reads && writes == old_writes); retained();
}
static void released(void)
{
	assert(!owner_aproc_clock_release_linux(&identity, &lease)); ++cases;
	assert(!clock_meter.io && !resource.present && !mapped && !client.references);
	assert(unmaps == 1 && releases == 1 && pin_puts == 1);
}

static void claim_failures(void)
{
	unsigned int i;
	for (i = 0; i < 10; ++i) {
		int expected = -EPERM;
		reboot_model();
		switch (i) {
		case 0: node_present = 0; break;
		case 1: property_present = 0; break;
		case 2: --profile_len; break;
		case 3: ++profile_len; break;
		case 4: profile[0] ^= 1; break;
		case 5: profile[profile_len - 1] = 'x'; break;
		case 6: fail_pin = 1; expected = -ENODEV; break;
		case 7: fail_region = 1; expected = -EBUSY; break;
		case 8: fail_map = 1; expected = -ENOMEM; break;
		default: clock_meter.generation = ~0u; expected = -EOVERFLOW; break;
		}
		assert(owner_aproc_clock_claim_linux(&identity, &client, &lease) == expected); ++cases;
		assert(!memcmp(&lease, &lease_sentinel, sizeof(lease)));
		assert(!chosen.references && !client.references && !resource.present && !mapped);
		assert(!reads && !writes && !unmaps);
		assert(pin_puts == (i == 7 || i == 8 ? 1u : 0u));
		assert(releases == (i == 8 ? 1u : 0u));
	}
	reboot_model(); claim();
	assert(owner_aproc_clock_claim_linux(&other_identity, &client, &lease_sentinel) == -EBUSY); ++cases;
	assert(pin_gets == 1 && requests == 1 && maps == 1); released();
	assert(!reads);
	reboot_model();
	assert(!owner_aproc_clock_claim_linux(&identity, NULL, &lease));
	assert(!pin_gets && !client.references);
	assert(!owner_aproc_clock_release_linux(&identity, &lease));
	assert(!pin_puts && unmaps == 1 && releases == 1); cases += 2;
}

static void arguments_and_stale(void)
{
	unsigned int i;
	for (i = 0; i < 2; ++i) {
		reboot_model(); atomic_context = !i; irq_off = (int)i;
		assert(owner_aproc_clock_claim_linux(&identity, &client, &lease) == -EWOULDBLOCK);
		assert(measure(3) == -EWOULDBLOCK && trace(3) == -EWOULDBLOCK);
		assert(owner_aproc_clock_release_linux(&identity, &lease) == -EWOULDBLOCK);
		assert(!lock_attempts && !requests && !reads && !writes); cases += 2;
	}
	reboot_model();
	assert(owner_aproc_clock_claim_linux(NULL, &client, &lease) == -EINVAL);
	assert(owner_aproc_clock_claim_linux(&identity, &client, NULL) == -EINVAL);
	assert(!lock_attempts); cases += 2; claim();
	for (i = 0; i < 6; ++i) {
		const void *owner = i == 0 ? NULL : &identity;
		const struct owner_aproc_clock_lease *candidate = i == 1 ? NULL : &lease;
		unsigned int source = i == 2 ? 2 : 3;
		unsigned int budget = i == 3 ? 0 : i == 4 ? 1025 : 4;
		assert(owner_aproc_clock_measure_linux(owner, candidate, source, budget, i == 5 ? NULL : &sample) == -EINVAL);
		assert(owner_aproc_clock_trace_linux(owner, candidate, source, budget, i == 5 ? NULL : &report) == -EINVAL);
		assert(!memcmp(&sample, &sample_sentinel, sizeof(sample)));
		assert(!memcmp(&report, &report_sentinel, sizeof(report))); cases += 2;
	}
	for (i = 0; i < 3; ++i) {
		struct owner_aproc_clock_lease stale = lease;
		const void *owner = i == 2 ? &other_identity : &identity;
		if (i != 2) stale.generation = i ? lease.generation + 1 : 0;
		assert(owner_aproc_clock_measure_linux(owner, &stale, 3, 4, &sample) == -ESTALE);
		assert(owner_aproc_clock_trace_linux(owner, &stale, 3, 4, &report) == -ESTALE);
		assert(owner_aproc_clock_release_linux(owner, &stale) == -ESTALE); cases += 3;
	}
	assert(!reads && !writes); lease_sentinel = lease; released();
	assert(!owner_aproc_clock_claim_linux(&identity, &client, &lease));
	assert(lease.generation == 2);
	assert(owner_aproc_clock_release_linux(&identity, &lease_sentinel) == -ESTALE);
	assert(owner_aproc_clock_measure_linux(&identity, &lease_sentinel, 3, 4, &sample) == -ESTALE);
	assert(!owner_aproc_clock_release_linux(&identity, &lease)); cases += 4;
}

static void observations_and_release(void)
{
	unsigned int i;
	reboot_model(); claim(); registers[0] = 0x80000200u;
	assert(measure(3) == -EIO && reads == 1 && !writes && !clock_meter.poisoned);
	assert(!memcmp(&sample, &sample_sentinel, sizeof(sample))); released(); assert(reads == 1);
	for (i = 0; i < 2; ++i) {
		reboot_model(); claim(); registers[0] = 0x80000200u; clear_reset_on_delay = i;
		assert(!trace(5));
		assert(report.counter == 12583 && report.write_attempt_mask == 31 && report.polls == 2);
		assert(report.flags_seen == 0xc0000000u && report.terminal_phase == OWNER_CLOCK_DIAG_DONE);
		assert((report.after_count & 0xc0000000u) == (i ? 0 : 0xc0000000u));
		assert(!clock_meter.poisoned && writes == 5);
		if (i) released();
		else {
			assert(owner_aproc_clock_release_linux(&identity, &lease) == -EBUSY); ++cases;
			registers[0] &= ~0xc0000000u; /* Even later model clearing cannot revive the lease. */
			poisoned();
		}
	}
	for (i = 0; i < 5; ++i) {
		reboot_model(); claim(); assert(!measure(3));
		assert(sample.source == 3 && sample.counter == 12583 && sample.hz == 147457000u);
		started = 0; /* A newly busy shared meter is not our completed operation. */
		if (i < 3) registers[0] |= i == 0 ? 0x8000u : i == 1 ? 0x80000000u : 0x40000000u;
		else { change_read = reads + (i == 3 ? 1 : 2); change_mask = 1u << 8; }
		assert(owner_aproc_clock_release_linux(&identity, &lease) == (i < 3 ? -EBUSY : -EIO)); ++cases;
		poisoned();
	}
	reboot_model(); claim(); assert(!measure(5)); released();
	reboot_model(); claim(); ignore_start = 1;
	assert(measure(3) == -ENODATA); assert(!memcmp(&sample, &sample_sentinel, sizeof(sample))); poisoned();
	reboot_model(); claim(); ignore_start = 1;
	assert(trace(3) == -ENODATA && report.polls == 1 && !report.observed); poisoned();
}

static void deadlines(void)
{
	unsigned int kind, i, first_write_time, final_time;
	for (kind = 0; kind < 2; ++kind) {
		reboot_model(); claim(); clear_reset_on_delay = 1;
		assert(!(kind ? trace(3) : measure(3)));
		first_write_time = 0;
		for (i = 0; i < event_count; ++i) if (events[i].kind == 'w') { first_write_time = events[i].time_call; break; }
		assert(first_write_time); final_time = time_calls;
		for (i = 0; i < 4; ++i) {
			reboot_model(); claim(); clear_reset_on_delay = 1;
			expire_time_call = i == 0 ? 2 : i == 1 ? first_write_time : i == 2 ? first_write_time + 1 : final_time;
			assert((kind ? trace(3) : measure(3)) == -ETIMEDOUT);
			if (!kind) assert(!memcmp(&sample, &sample_sentinel, sizeof(sample)));
			else if (i == 0) assert(report.valid == 0 && !report.write_attempt_mask);
			else if (i == 1) assert(report.write_attempt_mask == 1 && !(report.writes[0].valid & OWNER_CLOCK_DIAG_WRITE_AFTER));
			else if (i == 2) assert(report.write_attempt_mask == 1 && report.terminal_phase == OWNER_CLOCK_DIAG_DIVIDER);
			else assert(report.terminal_phase == OWNER_CLOCK_DIAG_DONE && report.valid & OWNER_CLOCK_DIAG_COUNTER_VALID);
			if (i < 2) { assert(!writes && !clock_meter.poisoned); released(); }
			else { assert(writes == (i == 2 ? 1u : 5u)); poisoned(); }
		}
		reboot_model(); claim(); clear_reset_on_delay = 1; expire_delay = 1;
		assert((kind ? trace(3) : measure(3)) == -ETIMEDOUT); poisoned();
	}
	/* Release timeout after either raw read is terminal and retains resources. */
	for (i = 0; i < 2; ++i) {
		reboot_model(); claim(); assert(!measure(3));
		expire_time_call = time_calls + (i ? 5 : 3);
		assert(owner_aproc_clock_release_linux(&identity, &lease) == -ETIMEDOUT); ++cases;
		poisoned();
	}
}

struct worker { unsigned int source; int id, result; struct owner_aproc_clock_sample sample; };
static void *worker_measure(void *argument)
{
	struct worker *worker = argument;
	worker_id = worker->id;
	worker->result = owner_aproc_clock_measure_linux(&identity, &lease, worker->source, 4, &worker->sample);
	return NULL;
}
static void gate_wait(void)
{
	struct timespec deadline;
	assert(timespec_get(&deadline, TIME_UTC) == TIME_UTC); deadline.tv_sec += 5;
	assert(!pthread_cond_timedwait(&gate_condition, &gate_mutex, &deadline));
}
static void concurrency(void)
{
	pthread_t first, second;
	struct worker a = {3, 1, -1, {0}}, b = {5, 2, -1, {0}};
	unsigned int i, attempts;
	int seen_second = 0;
	reboot_model(); claim();
	assert(!pthread_mutex_lock(&gate_mutex)); hold_read = 1; attempts = lock_attempts;
	assert(!pthread_mutex_unlock(&gate_mutex));
	assert(!pthread_create(&first, NULL, worker_measure, &a));
	assert(!pthread_mutex_lock(&gate_mutex));
	while (!gate_entered) gate_wait();
	assert(!pthread_mutex_unlock(&gate_mutex));
	assert(!pthread_create(&second, NULL, worker_measure, &b));
	assert(!pthread_mutex_lock(&gate_mutex));
	while (lock_attempts < attempts + 2) gate_wait();
	/* The second caller has reached the adapter lock while the first owns it. */
	assert(reads == 1 && !writes && !event_count);
	gate_continue = 1; assert(!pthread_cond_broadcast(&gate_condition));
	assert(!pthread_mutex_unlock(&gate_mutex));
	assert(!pthread_join(first, NULL)); assert(!pthread_join(second, NULL));
	assert(!a.result && !b.result && a.sample.source == 3 && b.sample.source == 5);
	assert(writes == 10 && client.references == 1 && requests == 1 && maps == 1);
	for (i = 0; i < event_count; ++i) {
		assert(events[i].worker == 1 || events[i].worker == 2);
		if (events[i].worker == 2) seen_second = 1;
		else assert(!seen_second);
	}
	assert(seen_second); cases += 2; released();
}

int main(void)
{
	claim_failures(); arguments_and_stale(); observations_and_release(); deadlines(); concurrency();
	assert(!pthread_mutex_destroy(&clock_mutex.native));
	assert(!pthread_mutex_destroy(&gate_mutex)); assert(!pthread_cond_destroy(&gate_condition));
	printf("PASS: %u Linux clock ownership/IO cases; real observer and diagnostic, modeled Linux/MMIO\n", cases);
	return 0;
}
