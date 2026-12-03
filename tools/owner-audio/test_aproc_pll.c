#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_pll.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define ANALOG 0x6101cu
#define SELECT 0xd3fcu
#define PCW 0x53d4u
#define STROBE 0x53d8u
#define DIVIDER 0xd080u
#define OBSERVED_CHIP 0x58860002u
#define SPECIAL_CHIP 0x58900001u
struct event { char kind; unsigned int offset, value; };
struct fixture {
	struct owner_aproc_pll_ops ops;
	struct owner_aproc_pll_report report, sentinel;
	struct event events[128];
	unsigned int analog, select, pcw, strobe, divider;
	unsigned int calls, fail_at, writes, delays, measures, guards, read_count;
	unsigned int frequencies[3], dynamic_unrelated;
	int failure;
};
static unsigned int cases;

static unsigned int *word(struct fixture *f, unsigned int offset)
{
	switch (offset) {
	case ANALOG: return &f->analog;
	case SELECT: return &f->select;
	case PCW: return &f->pcw;
	case STROBE: return &f->strobe;
	case DIVIDER: return &f->divider;
	default: assert(!"Unexpected PLL IO address"); return NULL;
	}
}
static int event(struct fixture *f, char kind, unsigned int offset, unsigned int value)
{
	assert(!memcmp(&f->report, &f->sentinel, sizeof(f->report)));
	assert(f->calls < sizeof(f->events) / sizeof(f->events[0]));
	if (kind != 'g') assert(f->calls && f->events[f->calls - 1].kind == 'g');
	else assert(!f->calls || f->events[f->calls - 1].kind != 'g');
	f->events[f->calls++] = (struct event){kind, offset, value};
	return f->calls == f->fail_at ? f->failure : 0;
}
static int guard(void *context)
{
	struct fixture *f = context; ++f->guards;
	return event(f, 'g', 0, 0);
}
static int read_io(void *context, unsigned int offset, unsigned int *value)
{
	struct fixture *f = context;
	unsigned int *p = word(f, offset);
	int rc;
	/* Factory never reads the two full-word programming destinations here. */
	assert(offset == ANALOG || offset == STROBE || offset == DIVIDER);
	++f->read_count;
	if (f->dynamic_unrelated) *p ^= offset == ANALOG ? 8u : offset == STROBE ? 32u : 0x40000000u;
	*value = *p; rc = event(f, 'r', offset, *value);
	if (rc) *value = 0xdeadbeefu;
	return rc;
}
static int write_io(void *context, unsigned int offset, unsigned int value)
{
	struct fixture *f = context;
	int rc;
	++f->writes; rc = event(f, 'w', offset, value);
	*word(f, offset) = value; /* Every write takes effect before any error return. */
	return rc;
}
static int delay_us(void *context, unsigned int us)
{
	struct fixture *f = context;
	assert(us == 1000); ++f->delays;
	return event(f, 'd', 0, us);
}
static int measure_hz(void *context, unsigned int source, unsigned int *hz)
{
	struct fixture *f = context;
	int rc;
	assert(source == 3 && f->measures < 3);
	*hz = f->frequencies[f->measures++];
	rc = event(f, 'm', source, *hz);
	if (rc) *hz = 0xffffffffu; /* Failed callback outputs must never be published. */
	return rc;
}
static void reset(struct fixture *f, unsigned int seed)
{
	unsigned int i;
	memset(f, 0, sizeof(*f));
	f->analog = seed; f->select = ~seed; f->pcw = seed;
	f->strobe = seed ^ 0x13579bdfu; f->divider = seed ^ 0x2468ace0u;
	f->failure = -73;
	for (i = 0; i < 3; ++i) f->frequencies[i] = 147456000u;
	f->ops.io.context = f; f->ops.io.read = read_io; f->ops.io.write = write_io;
	f->ops.guard = guard; f->ops.delay_us = delay_us; f->ops.measure_hz = measure_hz;
	memset(&f->report, 0xa5, sizeof(f->report)); f->sentinel = f->report;
}
static int run(struct fixture *f, unsigned int chip)
{
	return owner_aproc_initialize_apll1(&f->ops, chip, &f->report);
}

/* Independent replay of the archived _AudPllInitial/wrapper/divider trace.
 * Guards are owner additions; read/write values follow the actual factory masks. */
static struct event next(struct fixture *f, unsigned int *at, char kind, unsigned int offset)
{
	struct event e;
	assert(*at + 1 < f->calls && f->events[*at].kind == 'g');
	e = f->events[*at + 1]; *at += 2;
	assert(e.kind == kind && e.offset == offset); return e;
}
static void masked(struct fixture *f, unsigned int *at, unsigned int offset,
	unsigned int mask, unsigned int value)
{
	struct event before = next(f, at, 'r', offset), after = next(f, at, 'w', offset);
	assert(after.value == ((before.value & ~mask) | value));
}
static void exact_sequence(struct fixture *f, unsigned int chip, unsigned int attempts, int accepted)
{
	unsigned int at = 0, i, special = chip == SPECIAL_CHIP;
	masked(f, &at, ANALOG, 0x00e00000u, 0x00e00000u);
	masked(f, &at, ANALOG, 0x02000000u, 0);
	masked(f, &at, ANALOG, 0x01000000u, 0);
	masked(f, &at, ANALOG, 0x0c000000u, special ? 0x04000000u : 0);
	masked(f, &at, ANALOG, 0x40000000u, 0x40000000u);
	if (special) masked(f, &at, ANALOG, 0x000f0000u, 0x00070000u);
	for (i = 0; i < attempts; ++i) {
		assert(next(f, &at, 'w', SELECT).value == 1);
		assert(next(f, &at, 'w', PCW).value == 0xc2328000u);
		masked(f, &at, ANALOG, 0x80000000u, 0x80000000u);
		masked(f, &at, STROBE, 1, 1);
		assert(next(f, &at, 'd', 0).value == 1000);
		assert(next(f, &at, 'm', 3).value == f->frequencies[i]);
	}
	if (accepted) {
		masked(f, &at, DIVIDER, 0x3f00u, special ? 0x800u : 0x400u);
		masked(f, &at, DIVIDER, 1, 1);
	}
	assert(at == f->calls && f->guards * 2 == f->calls);
	assert(f->writes == 5 + special + 4 * attempts + (accepted ? 2u : 0u));
	assert(f->report.writes_attempted == f->writes && f->delays == attempts && f->measures == attempts);
	assert(f->report.chip_version == chip && f->report.setup_step == 5 + special);
	assert(f->report.attempts == attempts && f->report.observations == attempts);
	assert(f->report.hz_valid && f->report.last_hz == f->frequencies[attempts - 1]);
	assert(!f->report.callback_result && f->report.divider_programmed == (unsigned int)accepted);
	assert(f->report.phase == (accepted ? OWNER_PLL_DONE : OWNER_PLL_OBSERVE));
	assert(f->report.last_offset == (accepted ? DIVIDER : STROBE));
}

static void frequencies_and_preservation(unsigned int chip)
{
	struct fixture f;
	unsigned int i, attempt, seed;
	static const unsigned int seeds[] = {0, ~0u, 0xa5a5a5a5u, 0x5a5a5a5au};
	static const unsigned int good[] = {OWNER_APLL1_MIN_HZ, 147456000u, OWNER_APLL1_MAX_HZ};
	static const unsigned int bad[] = {0, OWNER_APLL1_MIN_HZ - 1, OWNER_APLL1_MAX_HZ + 1, ~0u};
	for (seed = 0; seed < sizeof(seeds) / sizeof(seeds[0]); ++seed)
		for (attempt = 1; attempt <= 3; ++attempt)
			for (i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
				reset(&f, seeds[seed]); f.dynamic_unrelated = seed & 1u;
				f.frequencies[0] = 0; f.frequencies[1] = ~0u;
				f.frequencies[attempt - 1] = good[i];
				assert(run(&f, chip) == OWNER_PLL_OK);
				exact_sequence(&f, chip, attempt, 1); ++cases;
			}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
		reset(&f, 0x23abcdefu);
		for (attempt = 0; attempt < 3; ++attempt) f.frequencies[attempt] = bad[i];
		assert(run(&f, chip) == OWNER_PLL_RANGE);
		exact_sequence(&f, chip, 3, 0);
		assert(f.divider == (0x23abcdefu ^ 0x2468ace0u)); ++cases;
	}
}

static void every_failure_boundary(unsigned int chip)
{
	struct fixture baseline, f;
	unsigned int i, j, n, error, observed, last_hz, writes, divider_writes;
	static const int errors[] = {-73, 1};
	reset(&baseline, 0x10203040u);
	baseline.frequencies[0] = 0; baseline.frequencies[1] = ~0u;
	assert(run(&baseline, chip) == OWNER_PLL_OK);
	exact_sequence(&baseline, chip, 3, 1); n = baseline.calls;
	for (error = 0; error < sizeof(errors) / sizeof(errors[0]); ++error)
		for (i = 1; i <= n; ++i) {
			char kind = baseline.events[i - 1].kind;
			int expected = kind == 'g' ? OWNER_PLL_GUARD : kind == 'd' ? OWNER_PLL_DELAY :
				kind == 'm' ? OWNER_PLL_MEASURE : OWNER_PLL_IO;
			reset(&f, 0x10203040u); f.frequencies[0] = 0; f.frequencies[1] = ~0u;
			f.fail_at = i; f.failure = errors[error];
			assert(run(&f, chip) == expected && f.calls == i);
			for (j = 0; j < i; ++j) {
				assert(f.events[j].kind == baseline.events[j].kind);
				assert(f.events[j].offset == baseline.events[j].offset);
				assert(f.events[j].value == baseline.events[j].value);
			}
			observed = last_hz = writes = divider_writes = 0;
			for (j = 0; j < i; ++j) {
				if (f.events[j].kind == 'w') { ++writes; if (f.events[j].offset == DIVIDER) ++divider_writes; }
				if (f.events[j].kind == 'm' && j + 1 != i) { ++observed; last_hz = f.events[j].value; }
			}
			assert(f.report.writes_attempted == writes && f.writes == writes);
			assert(f.report.observations == observed && f.report.hz_valid == (observed != 0));
			assert(f.report.last_hz == last_hz && f.report.callback_result == errors[error]);
			assert(!f.report.divider_programmed);
			if (!divider_writes) assert(f.divider == (0x10203040u ^ 0x2468ace0u));
			else assert(observed == 3 && last_hz == 147456000u);
			if (kind == 'w') assert(*word(&f, f.events[i - 1].offset) == f.events[i - 1].value);
			/* Exact prefix plus calls==i proves no rollback, retry, or continuation. */
			++cases;
		}
}

static void invalid_arguments(void)
{
	struct fixture f;
	unsigned int i;
	for (i = 0; i < 7; ++i) {
		reset(&f, 0);
		if (i == 1) f.ops.io.read = NULL;
		if (i == 2) f.ops.io.write = NULL;
		if (i == 3) f.ops.guard = NULL;
		if (i == 4) f.ops.delay_us = NULL;
		if (i == 5) f.ops.measure_hz = NULL;
		assert(owner_aproc_initialize_apll1(i == 0 ? NULL : &f.ops, OBSERVED_CHIP,
			i == 6 ? NULL : &f.report) == OWNER_PLL_INVALID);
		assert(!f.calls && !memcmp(&f.report, &f.sentinel, sizeof(f.report))); ++cases;
	}
}

struct worker { unsigned int id, completed; };
static void *concurrent_worker(void *context)
{
	struct worker *w = context;
	struct fixture f;
	unsigned int i, attempts, chip = w->id & 1u ? SPECIAL_CHIP : OBSERVED_CHIP;
	for (i = 0; i < 100; ++i) {
		reset(&f, (w->id + 1) * 0x1234567u + i); f.dynamic_unrelated = 1;
		attempts = i % 3 + 1;
		f.frequencies[0] = 0; f.frequencies[1] = ~0u;
		f.frequencies[attempts - 1] = 147456000u;
		assert(run(&f, chip) == OWNER_PLL_OK);
		exact_sequence(&f, chip, attempts, 1); ++w->completed;
	}
	return NULL;
}
static void concurrency(void)
{
	pthread_t threads[4];
	struct worker workers[4] = {{0, 0}, {1, 0}, {2, 0}, {3, 0}};
	unsigned int i;
	for (i = 0; i < 4; ++i) assert(!pthread_create(&threads[i], NULL, concurrent_worker, &workers[i]));
	for (i = 0; i < 4; ++i) {
		assert(!pthread_join(threads[i], NULL) && workers[i].completed == 100);
		cases += workers[i].completed;
	}
}

int main(void)
{
	frequencies_and_preservation(OBSERVED_CHIP);
	frequencies_and_preservation(SPECIAL_CHIP);
	every_failure_boundary(OBSERVED_CHIP);
	every_failure_boundary(SPECIAL_CHIP);
	invalid_arguments(); concurrency();
	printf("PASS: %u bounded APLL1 cases; exact factory writes, guarded faults and concurrent independent contexts\n", cases);
	return 0;
}
