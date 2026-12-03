/* Actual native bodies; only kernel/DT/resource services below are modeled. */
#define OWNER_APROC_RETAINED_RAM_TEST 1
#define OWNER_APROC_RAM_TEST 1
#include "tests/retained_ram_platform.h"
#include "kernel/owner_aproc_retained_ram.h"
#include "kernel/owner_aproc_ram.h"
#include "kernel/aproc_retained_ram_owner.inc"
#include "kernel/aproc_ram_owner.inc"
#include <stdio.h>

static struct device_node consumer, pool;
static struct device device;
static unsigned char reg_be[8], raw_be[4], handle_be[4], empty;
static unsigned int base, raw, cover, pfn_calls, ram_page, cases;
static int irq_off, interrupt_context, fail_request, fail_map, stop_error;
static int live_resource, live_map, requests, maps, unmaps, releases, guards, accesses;
static unsigned long mapped;
static int identity;
static struct owner_aproc_retained_ram_view racing_view;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int entered, may_exit, release_started, released;

static int in_interrupt(void) { return interrupt_context; }
static int irqs_disabled(void) { return irq_off; }
static const void *of_get_property(const struct device_node *n, const char *name, int *length)
{
	unsigned int i;
	for (i = 0; i < n->count; ++i)
		if (!strcmp(name, n->props[i].name)) {
			if (length) *length = n->props[i].length;
			return n->props[i].value;
		}
	if (length) *length = -1;
	return NULL;
}
static const void *of_get_flat_dt_prop(unsigned long n, const char *name, int *length)
{ return of_get_property((struct device_node *)n, name, length); }
static int of_device_is_available(struct device_node *n) { return n->available; }
static struct device_node *of_parse_phandle(struct device_node *n, const char *name, int index)
{
	assert(n == device.of_node && !strcmp(name, "memory-region") && index == 0);
	if (device.region) __sync_add_and_fetch(&device.region->refs, 1);
	return device.region;
}
static void of_node_put(struct device_node *n)
{ assert(__sync_sub_and_fetch(&n->refs, 1) >= 0); }
static struct reserved_mem *__find_rmem(struct device_node *n)
{
	unsigned int i;
	for (i = 0; i < reserved_mem_count; ++i)
		if (reserved_mem[i].phandle == n->phandle) return &reserved_mem[i];
	return NULL;
}
static int pfn_valid(unsigned long pfn) { ++pfn_calls; return pfn == ram_page; }
static void *request_mem_region_exclusive(phys_addr_t b, phys_addr_t n, const char *name)
{
	assert(ram_lock_depth == 1 && !irq_off && b == base && n == cover);
	assert(!strcmp(name, "owner-aproc-retained-ram")); ++requests;
	if (fail_request) return NULL;
	assert(!live_resource); live_resource = 1; return &live_resource;
}
static void release_mem_region(phys_addr_t b, phys_addr_t n)
{
	assert(ram_lock_depth == 1 && live_resource && !live_map && b == base && n == cover);
	live_resource = 0; ++releases;
}
static void *ioremap_wc(phys_addr_t b, phys_addr_t n)
{
	assert(ram_lock_depth == 1 && live_resource && !live_map && b == base && n == cover);
	++maps; if (fail_map) return NULL;
	live_map = 1; return (void *)mapped;
}
static void iounmap(void *p)
{
	assert(ram_lock_depth == 1 && live_resource && live_map && p == (void *)mapped);
	live_map = 0; ++unmaps;
}
static struct device *get_device(struct device *d)
{ assert(ram_lock_depth == 1); __sync_add_and_fetch(&d->refs, 1); return d; }
static void put_device(struct device *d)
{ assert(!ram_lock_depth); assert(__sync_sub_and_fetch(&d->refs, 1) >= 1); }
static int stopped(void *context)
{
	assert(context == &identity && ram_lock_depth == 1 && live_resource && live_map);
	++guards; return stop_error;
}
static int inspect(const struct owner_aproc_retained_ram_view *v, void *context)
{
	assert(context == &identity && ram_lock_depth == 1 && live_resource && live_map);
	assert(v->physical == base && v->bytes == raw && v->cpu == (void *)mapped);
	++accesses; return -ECANCELED;
}
static void be(unsigned char *p, unsigned int v)
{ p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void geometry(unsigned int b, unsigned int n)
{
	base = b; raw = n; cover = (n + 4095u) & ~4095u;
	be(reg_be, base); be(reg_be + 4, cover); be(raw_be, raw);
	reserved_mem[0].base = base; reserved_mem[0].size = cover;
	reserved_regions[0] = (struct memblock_region){base, cover};
}
static void reset(void)
{
	assert(!live_resource && !live_map && !ram_lock_depth);
	memset(&consumer, 0, sizeof(consumer)); memset(&pool, 0, sizeof(pool));
	memset(&device, 0, sizeof(device)); memset(reserved_mem, 0, sizeof(reserved_mem));
	memset(owner_retained_boots, 0, sizeof(owner_retained_boots));
	memset(owner_retained_claims, 0, sizeof(owner_retained_claims));
	memset(owner_aproc_ram_claims, 0, sizeof(owner_aproc_ram_claims));
	pool.available = consumer.available = 1; pool.phandle = 4;
	consumer.full_name = OWNER_APROC_RETAINED_DEVICE_PATH;
	pool.props[0] = (struct property){"compatible", OWNER_APROC_RETAINED_RAM_COMPAT,
		sizeof(OWNER_APROC_RETAINED_RAM_COMPAT)};
	pool.props[1] = (struct property){"no-map", &empty, 0};
	pool.props[2] = (struct property){"reg", reg_be, 8};
	pool.props[3] = (struct property){"owner,raw-bytes", raw_be, 4}; pool.count = 4;
	consumer.props[0] = (struct property){"compatible", OWNER_APROC_RETAINED_DEVICE_COMPAT,
		sizeof(OWNER_APROC_RETAINED_DEVICE_COMPAT)};
	be(handle_be, 4);
	consumer.props[1] = (struct property){"memory-region", handle_be, 4}; consumer.count = 2;
	device.of_node = &consumer; device.region = &pool; device.refs = 1;
	reserved_mem_count = reserved_count = 1;
	reserved_mem[0].phandle = 4; reserved_mem[0].fdt_node = (unsigned long)&pool;
	geometry(0x65000000u, 0x01047c00u); /* synthetic range, not live provenance */
	irq_off = interrupt_context = fail_request = fail_map = stop_error = 0;
	requests = maps = unmaps = releases = guards = accesses = 0;
	pfn_calls = ram_page = owner_retained_generation = 0; mapped = 0xd8000000u;
}
static void setup(void)
{
	assert(!owner_aproc_retained_ram_setup(&reserved_mem[0]));
	assert(pfn_calls == cover / PAGE_SIZE && !requests && !maps);
	assert(!reserved_mem[0].ops->device_init && !reserved_mem[0].ops->device_release);
	pfn_calls = 0;
}
static void reject(int expected)
{
	struct owner_aproc_retained_ram_view v, old;
	memset(&v, 0xa5, sizeof(v)); old = v;
	assert(owner_aproc_retained_ram_claim(&device, &identity, base, raw, &v) == expected);
	assert(!memcmp(&v, &old, sizeof(v)) && !live_resource && !live_map && !pool.refs && device.refs == 1);
	++cases;
}
static void close_view(const struct owner_aproc_retained_ram_view *v)
{
	assert(!owner_aproc_retained_ram_release(&device, &identity, v, stopped, &identity));
	assert(!live_resource && !live_map && !reserved_mem[0].priv && device.refs == 1 && !pool.refs);
}
static int wait_access(const struct owner_aproc_retained_ram_view *v, void *context)
{
	assert(inspect(v, context) == -ECANCELED);
	assert(!pthread_mutex_lock(&gate)); entered = 1; assert(!pthread_cond_broadcast(&changed));
	while (!may_exit) assert(!pthread_cond_wait(&changed, &gate));
	assert(!released && live_map); assert(!pthread_mutex_unlock(&gate)); return -EIO;
}
static void *access_thread(void *p)
{
	(void)p;
	assert(owner_aproc_retained_ram_access(&device, &identity, &racing_view, wait_access, &identity) == -EIO);
	return NULL;
}
static void *release_thread(void *p)
{
	(void)p;
	assert(!pthread_mutex_lock(&gate)); release_started = 1;
	assert(!pthread_cond_broadcast(&changed)); assert(!pthread_mutex_unlock(&gate));
	close_view(&racing_view);
	assert(!pthread_mutex_lock(&gate)); released = 1; assert(!pthread_mutex_unlock(&gate)); return NULL;
}
struct race { int rc; struct owner_aproc_retained_ram_view view; };
static void *claim_thread(void *p)
{
	struct race *r = p;
	r->rc = owner_aproc_retained_ram_claim(&device, &identity, base, raw, &r->view); return NULL;
}
int main(void)
{
	struct owner_aproc_retained_ram_view v, old, bad;
	struct owner_aproc_ram_view cold, cold_before;
	unsigned int i, winner;
	pthread_t threads[16]; struct race racers[16];
	reset(); setup();
	assert(!owner_aproc_retained_ram_claim(&device, &identity, base, raw, &v));
	assert(v.bytes == 0x1047c00 && cover == 0x1048000 && v.generation == 1);
	assert(pfn_calls == cover / PAGE_SIZE && device.refs == 2 && requests == 1 && maps == 1);
	assert(owner_aproc_retained_ram_claim(&device, &identity, base, raw, &bad) == -EBUSY);
	assert(owner_aproc_retained_ram_access(&device, &identity, &v, inspect, &identity) == -ECANCELED);
	stop_error = -EAGAIN;
	assert(owner_aproc_retained_ram_release(&device, &identity, &v, stopped, &identity) == -EAGAIN);
	assert(live_map && live_resource && !unmaps && !releases && device.refs == 2);
	stop_error = 0; old = v; close_view(&v); ++cases;
	assert(!owner_aproc_retained_ram_claim(&device, &identity, base, raw, &v) && v.generation == 2);
	assert(owner_aproc_retained_ram_access(&device, &identity, &old, inspect, &identity) == -ESTALE);
	assert(owner_aproc_retained_ram_release(&device, &identity, &old, stopped, &identity) == -ESTALE);
	close_view(&v); ++cases;
	assert(owner_aproc_retained_ram_release(&device, &identity, &v, stopped, &identity) == -ENOENT); ++cases;
	/* Geometry accepts non-cold sizes/alignment and the exact upper boundary. */
	for (i = 0; i < 3; ++i) {
		reset(); geometry(i == 0 ? 0x12345000 : i == 1 ? 0x01000000 : 0x7efb8000,
			i == 0 ? 0x1047c04 : i == 1 ? 0x1048000 : 0x1048000);
		setup(); assert(!owner_aproc_retained_ram_claim(&device, &identity, base, raw, &v));
		assert(v.bytes == raw); close_view(&v); ++cases;
	}
	/* Setup rejection never publishes ops or an immutable boot tuple. */
	for (i = 0; i < 26; ++i) {
		reset();
		switch (i) {
		case 0: pool.props[0].length--; break;
		case 1: pool.props[0].value = OWNER_APROC_RAM_COMPAT; pool.props[0].length = sizeof(OWNER_APROC_RAM_COMPAT); break;
		case 2: pool.props[1].length = 1; break;
		case 3: pool.props[1].name = "missing"; break;
		case 4: pool.props[2].length = 16; break;
		case 5: pool.props[3].length = 8; break;
		case 6: geometry(0x00fff000, raw); break;
		case 7: geometry(0x65000004, raw); break;
		case 8: geometry(base, raw - 4); break;
		case 9: geometry(base, raw + 1); break;
		case 10: geometry(0x80000000, raw); break;
		case 11: geometry(0x7efb9000, raw); break;
		case 12: geometry(base, 0xffffffff); break;
		case 13: be(reg_be + 4, raw); break;
		case 14: be(reg_be + 4, cover + 4096); break;
		case 15: reserved_mem[0].base += 4096; break;
		case 16: reserved_mem[0].size -= 4096; break;
		case 17: reserved_mem[0].phandle = 0; break;
		case 18: reserved_mem[0].phandle = ~0u; break;
		case 19: reserved_count = 0; break;
		case 20: reserved_regions[0].size -= 4096; break;
		case 21: ram_page = base >> 12; break;
		case 22: ram_page = (base + 0x800000) >> 12; break;
		case 23: ram_page = (base + cover - 4096) >> 12; break;
		case 24: reserved_regions[0].base += 4096; break;
		case 25: pool.props[3].name = "missing"; break;
		}
		assert(owner_aproc_retained_ram_setup(&reserved_mem[0]) == -EINVAL);
		assert(!reserved_mem[0].ops && !owner_retained_boots[0].phandle && !requests && !maps); ++cases;
	}
	for (i = 0; i < 4; ++i) {
		const char *forbidden[] = {"size", "alignment", "alloc-ranges", "reusable"};
		reset(); pool.props[4] = (struct property){forbidden[i], &empty, 0}; pool.count = 5;
		assert(owner_aproc_retained_ram_setup(&reserved_mem[0]) == -EINVAL && !reserved_mem[0].ops); ++cases;
	}
	reset(); setup(); assert(owner_aproc_retained_ram_setup(&reserved_mem[0]) == -EBUSY); ++cases;
	/* Mutating both live DT and rmem consistently still cannot replace boot identity. */
	for (i = 0; i < 29; ++i) {
		reset(); setup();
		switch (i) {
		case 0: device.of_node = NULL; break;
		case 1: consumer.available = 0; break;
		case 2: consumer.props[0].length--; break;
		case 3: consumer.full_name = "/other"; break;
		case 4: consumer.full_name = NULL; break;
		case 5: consumer.props[1].length = 8; break;
		case 6: device.dma_mem = &identity; break;
		case 7: device.region = NULL; break;
		case 8: pool.available = 0; break;
		case 9: pool.phandle = 9; break;
		case 10: reserved_mem[0].ops = NULL; break;
		case 11: reserved_mem[0].priv = &identity; break;
		case 12: pool.props[1].length = 1; break;
		case 13: pool.props[3].length = 8; break;
		case 14: be(raw_be, raw + 4); break; /* same page cover */
		case 15: geometry(base + 4096, raw); break;
		case 16: geometry(base, raw + 4096); break;
		case 17: pool.phandle = reserved_mem[0].phandle = 7; break;
		case 18: reserved_mem[0].base += 4096; break;
		case 19: reserved_mem[0].size -= 4096; break;
		case 20: reserved_count = 0; break;
		case 21: reserved_regions[0].size -= 4096; break;
		case 22: ram_page = base >> 12; break;
		case 23: ram_page = (base + cover - 4096) >> 12; break;
		case 24: memset(owner_retained_boots, 0, sizeof(owner_retained_boots)); break;
		case 25: irq_off = 1; break;
		case 26: interrupt_context = 1; break;
		case 27: pool.props[0].value = "shared-dma-pool"; pool.props[0].length = sizeof("shared-dma-pool"); break;
		case 28: pool.props[4] = (struct property){"reusable", &empty, 0}; pool.count = 5; break;
		}
		reject(i == 7 ? -ENODEV : i == 11 ? -EBUSY : i == 25 || i == 26 ? -EWOULDBLOCK : -EINVAL);
		assert(!requests && !maps);
	}
	reset(); setup(); memset(&v, 0xa5, sizeof(v)); old = v;
	assert(owner_aproc_retained_ram_claim(&device, &identity, base + 4096, raw, &v) == -EINVAL);
	assert(owner_aproc_retained_ram_claim(&device, &identity, base, cover, &v) == -EINVAL);
	assert(!memcmp(&v, &old, sizeof(v)) && !requests); cases += 2;
	reset(); setup(); fail_request = 1; reject(-EBUSY); assert(!maps && !releases);
	reset(); setup(); fail_map = 1; reject(-ENOMEM); assert(releases == 1 && !unmaps);
	reset(); setup(); mapped++; reject(-ERANGE); assert(unmaps == 1 && releases == 1);
	reset(); setup(); mapped = 0xff000000u; reject(-ERANGE); assert(unmaps == 1 && releases == 1);
	reset(); setup(); owner_retained_generation = ~0u; reject(-EOVERFLOW); assert(!requests);
	reset(); setup(); assert(!owner_aproc_retained_ram_claim(&device, &identity, base, raw, &v));
	for (i = 0; i < 9; ++i) {
		bad = v;
		if (i == 0) bad.cpu = (void *)(mapped + 4096);
		if (i == 1) bad.physical += 4096;
		if (i == 2) bad.bytes = cover;
		if (i == 3) bad.generation++;
		if (i == 4) reserved_mem[0].priv = NULL;
		if (i == 5) reserved_mem[0].ops = NULL;
		if (i == 6) reserved_mem[0].base += 4096;
		if (i == 7) reserved_mem[0].size -= 4096;
		if (i == 8) reserved_mem[0].phandle++;
		assert(owner_aproc_retained_ram_release(&device, &identity, &bad, stopped, &identity) == -ESTALE);
		assert(owner_aproc_retained_ram_access(&device, &identity, &bad, inspect, &identity) == -ESTALE);
		assert(!guards && !accesses && live_map && device.refs == 2);
		reserved_mem[0].priv = &owner_retained_claims[0]; reserved_mem[0].ops = &owner_aproc_retained_ram_ops;
		reserved_mem[0].base = base; reserved_mem[0].size = cover; reserved_mem[0].phandle = 4; ++cases;
	}
	assert(owner_aproc_retained_ram_release(&device, &old, &v, stopped, &identity) == -ENOENT); ++cases;
	assert(owner_aproc_retained_ram_release(&device, &identity, &v, NULL, &identity) == -EINVAL); ++cases;
	irq_off = 1;
	assert(owner_aproc_retained_ram_release(&device, &identity, &v, stopped, &identity) == -EWOULDBLOCK);
	assert(owner_aproc_retained_ram_access(&device, &identity, &v, inspect, &identity) == -EWOULDBLOCK);
	irq_off = 0; ++cases; close_view(&v);
	/* Neither cold API can initialize/use this pool even if consumer compatible
	 * is changed to cold: the dedicated registration ops remain disjoint. */
	reset(); setup(); memset(&cold, 0xa5, sizeof(cold)); cold_before = cold;
	assert(owner_aproc_ram_claim(&device, &identity, &cold) == -EINVAL);
	consumer.props[0] = (struct property){"compatible", "owner,mg186-aproc", sizeof("owner,mg186-aproc")};
	assert(owner_aproc_ram_claim(&device, &identity, &cold) == -EINVAL);
	assert(!memcmp(&cold, &cold_before, sizeof(cold)) && !requests && !maps); cases += 2;
	reset(); assert(owner_aproc_ram_setup(&reserved_mem[0]) == -EINVAL && !reserved_mem[0].ops); ++cases;
	reset(); setup(); memset(racers, 0, sizeof(racers)); winner = 16;
	for (i = 0; i < 16; ++i) assert(!pthread_create(&threads[i], NULL, claim_thread, &racers[i]));
	for (i = 0; i < 16; ++i) {
		assert(!pthread_join(threads[i], NULL));
		if (!racers[i].rc) { assert(winner == 16); winner = i; }
		else assert(racers[i].rc == -EBUSY);
	}
	assert(winner < 16 && requests == 1 && maps == 1 && device.refs == 2);
	close_view(&racers[winner].view); ++cases;
	reset(); setup(); assert(!owner_aproc_retained_ram_claim(&device, &identity, base, raw, &racing_view));
	assert(!pthread_create(&threads[0], NULL, access_thread, NULL));
	assert(!pthread_mutex_lock(&gate)); while (!entered) assert(!pthread_cond_wait(&changed, &gate));
	assert(!pthread_mutex_unlock(&gate)); assert(!pthread_create(&threads[1], NULL, release_thread, NULL));
	assert(!pthread_mutex_lock(&gate)); while (!release_started) assert(!pthread_cond_wait(&changed, &gate));
	assert(!released && live_map); may_exit = 1; assert(!pthread_cond_broadcast(&changed));
	assert(!pthread_mutex_unlock(&gate));
	assert(!pthread_join(threads[0], NULL) && !pthread_join(threads[1], NULL));
	assert(released && !live_map && !live_resource && device.refs == 1); ++cases;
	printf("PASS: %u retained RAM cases (native bodies; kernel services modeled)\n", cases);
	return 0;
}
