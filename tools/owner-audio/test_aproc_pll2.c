#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_pll2.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define OBSERVED_CHIP 0x58860002u
#define SPECIAL_CHIP 0x58900001u
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* An independent callback transcript of the archived default Fs5 paths.
 * Hardware is passive modeled memory, with optional unrelated-bit changes.
 * This establishes neither live register semantics nor measurement validity. */
struct operation {
	char kind;
	unsigned int offset, mask, value, masked;
	unsigned int group, phase, step, attempt;
};
struct observed { char kind; unsigned int offset, value; };
struct reg { unsigned int offset, value; };
struct fixture {
	struct owner_aproc_pll_ops ops, saved_ops;
	struct owner_aproc_apll2_config config, saved_config;
	struct owner_aproc_apll2_report single, single_sentinel;
	struct owner_aproc_audio_clocks_report combined, combined_sentinel;
	struct operation plan[512];
	struct observed events[512];
	struct reg regs[32];
	unsigned int planned, calls, nr_regs, group, phase, step, attempt;
	unsigned int chip, combine, frequencies[2][3], fail_at, write_effect;
	unsigned int dynamic_unrelated, route_flip, last_read, last_read_offset;
	unsigned int last_write_before;
	int failure, terminal_result;
};
static unsigned int cases;

static unsigned int *word(struct fixture *f, unsigned int offset)
{
	unsigned int i;
	for (i = 0; i < f->nr_regs; ++i)
		if (f->regs[i].offset == offset) return &f->regs[i].value;
	assert(!"Unexpected register address");
	return NULL;
}

static void append(struct fixture *f, char kind, unsigned int offset,
	unsigned int mask, unsigned int value, unsigned int masked)
{
	struct operation op = {kind, offset, mask, value, masked,
		f->group, f->phase, f->step, f->attempt};
	assert(f->planned + 2 <= ARRAY_COUNT(f->plan));
	f->plan[f->planned] = op;
	f->plan[f->planned++].kind = 'g';
	f->plan[f->planned - 1].offset = 0;
	f->plan[f->planned - 1].value = 0;
	f->plan[f->planned++] = op;
}
static void rmw(struct fixture *f, unsigned int offset, unsigned int mask,
	unsigned int value)
{
	append(f, 'r', offset, 0, 0, 0);
	append(f, 'w', offset, mask, value, 1);
}
static void delay_op(struct fixture *f, unsigned int us)
{
	append(f, 'd', 0, 0, us, 0);
}
static int in_band(unsigned int hz)
{
	return hz >= 147156000u && hz <= 147756000u;
}

static int plan_apll1(struct fixture *f)
{
	unsigned int i, special = f->chip == SPECIAL_CHIP;
	f->group = OWNER_AUDIO_CLOCKS_PLL1; f->phase = OWNER_PLL_SETUP;
	f->step = 1; rmw(f, 0x6101c, 0x00e00000, 0x00e00000);
	f->step = 2; rmw(f, 0x6101c, 0x02000000, 0);
	f->step = 3; rmw(f, 0x6101c, 0x01000000, 0);
	f->step = 4; rmw(f, 0x6101c, 0x0c000000, special ? 0x04000000 : 0);
	f->step = 5; rmw(f, 0x6101c, 0x40000000, 0x40000000);
	if (special) { f->step = 6; rmw(f, 0x6101c, 0x000f0000, 0x00070000); }
	for (i = 0; i < 3; ++i) {
		f->attempt = i + 1; f->phase = OWNER_PLL_PROGRAM;
		append(f, 'w', 0xd3fc, 0, 1, 0);
		append(f, 'w', 0x53d4, 0, 0xc2328000u, 0);
		rmw(f, 0x6101c, 0x80000000u, 0x80000000u);
		rmw(f, 0x53d8, 1, 1);
		f->phase = OWNER_PLL_SETTLE; delay_op(f, 1000);
		f->phase = OWNER_PLL_OBSERVE;
		append(f, 'm', 3, 0, f->frequencies[0][i], 0);
		if (in_band(f->frequencies[0][i])) break;
	}
	if (i == 3) return OWNER_PLL_RANGE;
	f->phase = OWNER_PLL_DIVIDER;
	rmw(f, 0xd080, 0x3f00, special ? 0x800 : 0x400);
	rmw(f, 0xd080, 1, 1);
	return OWNER_PLL_OK;
}

static int plan_apll2(struct fixture *f)
{
	unsigned int i, b = 0x2e000u + f->config.hdmi_digital_base;
	unsigned int divisor;
	f->group = OWNER_AUDIO_CLOCKS_PLL2; f->phase = OWNER_PLL_SETUP; f->attempt = 0;
	f->step = 1; rmw(f, 0xd5e4, 3, 1);
	f->step = 2; delay_op(f, 100);
	f->step = 3; rmw(f, 0x6102c, 0x80000000u, 0x80000000u);
	f->step = 4; rmw(f, 0x61018, 0x80000000u, 0);
	f->step = 5; rmw(f, 0x61018, 0x70000000, 0x40000000);
	f->step = 6; rmw(f, 0x61018, 0x0c000000, 0);
	f->step = 7; rmw(f, 0x61018, 0xff, 0);
	f->step = 8; rmw(f, 0x61018, 0x00400000, 0x00400000);
	for (i = 0; i < (f->config.no_retry ? 1u : 3u); ++i) {
		f->attempt = i + 1; f->phase = OWNER_PLL_PROGRAM;
		f->step = 1; rmw(f, b + 0x9c, 7, 3);
		f->step = 2; rmw(f, b + 0x9c, 0x1000, 0);
		f->step = 3; rmw(f, b + 0xb4, 0x7fffffffu, 0x624dd2f1u);
		f->step = 4; rmw(f, b + 0xb8, 0x100, 0x100);
		f->step = 5; rmw(f, b + 0xb8, 0x80, 0x80);
		f->step = 6; rmw(f, b + 0xb8, 0x80, 0);
		f->step = 7; rmw(f, b + 0xb8, 0x100, 0x100);
		f->step = 8; rmw(f, b + 0xb8, 0x3000, 0x3000);
		f->phase = OWNER_PLL_SETTLE;
		f->step = 1; delay_op(f, 100);
		f->step = 2; delay_op(f, 900);
		f->step = 3; rmw(f, 0x61018, 0x80000000u, 0x80000000u);
		f->step = 4; delay_op(f, 100);
		f->phase = OWNER_PLL_OBSERVE; f->step = 1;
		append(f, 'm', 5, 0, f->frequencies[1][i], 0);
		if (in_band(f->frequencies[1][i])) break;
	}
	if (i == (f->config.no_retry ? 1u : 3u)) return OWNER_PLL_RANGE;
	if (f->config.mclk_fs != 5) {
		/* Fs5 table is specified as divisors, not copied register encodings. */
		switch (f->config.mclk_fs) {
		case 0: divisor = 16; break;
		case 1: case 2: case 3: divisor = 8; break;
		case 4: divisor = 4; break;
		default: assert(!"Invalid Mclk in successful plan"); return OWNER_PLL_INVALID;
		}
		f->phase = OWNER_PLL_DIVIDER;
		f->step = 1; rmw(f, 0xd084, 0x3f00, (divisor / 2) << 8);
		f->step = 2; rmw(f, 0xd084, 1, f->config.mclk_fs == 3 ? 0 : 1);
	}
	return OWNER_PLL_OK;
}

static int plan_route(struct fixture *f)
{
	f->group = OWNER_AUDIO_CLOCKS_ROUTE; f->attempt = 0; f->phase = 0;
	f->step = 1; rmw(f, 0xd21c, 7, 3);
	f->step = 2; rmw(f, 0xd21c, 0x00ff0000, 0x00470000);
	f->step = 3; append(f, 'r', 0xd21c, 0, 0, 0);
	if (f->route_flip & 0x00ff0007u) return OWNER_AUDIO_CLOCKS_ROUTE_MISMATCH;
	f->step = 4; rmw(f, 0xd438, 7, 3);
	f->step = 5; append(f, 'w', 0x524c, 0, 0x02220823, 0);
	f->step = 6; rmw(f, 0xd214, 15, 1);
	f->step = 7; rmw(f, 0xd218, 15, 2);
	f->step = 8; rmw(f, 0xd36c, 7, 5);
	return OWNER_PLL_OK;
}
static void make_plan(struct fixture *f)
{
	int rc = f->combine ? plan_apll1(f) : OWNER_PLL_OK;
	if (!rc) rc = plan_apll2(f);
	if (!rc && f->combine) rc = plan_route(f);
	f->terminal_result = rc;
}

static int record(struct fixture *f, char kind, unsigned int offset, unsigned int value)
{
	const struct operation *p;
	assert(!memcmp(&f->single, &f->single_sentinel, sizeof(f->single)));
	assert(!memcmp(&f->combined, &f->combined_sentinel, sizeof(f->combined)));
	assert(!memcmp(&f->ops, &f->saved_ops, sizeof(f->ops)));
	assert(!memcmp(&f->config, &f->saved_config, sizeof(f->config)));
	assert(f->calls < f->planned);
	p = &f->plan[f->calls];
	assert(p->kind == kind && p->offset == offset);
	if (kind == 'w') {
		unsigned int expected = p->value;
		if (p->masked) {
			assert(f->last_read_offset == offset);
			expected |= f->last_read & ~p->mask;
		}
		assert(expected == value);
	}
	if (kind == 'd' || kind == 'm') assert(p->value == value);
	f->events[f->calls++] = (struct observed){kind, offset, value};
	return f->calls == f->fail_at ? f->failure : 0;
}
static int guard_cb(void *context)
{
	return record(context, 'g', 0, 0);
}
static unsigned int unrelated_bit(unsigned int offset)
{
	if (offset == 0x6101c || offset == 0x61018 || offset == 0xd21c) return 0x100;
	if (offset == 0x6102c) return 0x200;
	return 0x80000000u;
}
static int read_cb(void *context, unsigned int offset, unsigned int *value)
{
	struct fixture *f = context;
	const struct operation *p = &f->plan[f->calls];
	unsigned int *w = word(f, offset);
	int rc;
	/* Direct full-word command destinations must not gain speculative reads. */
	assert(offset != 0xd3fc && offset != 0x53d4 && offset != 0x524c);
	if (f->dynamic_unrelated) *w ^= unrelated_bit(offset);
	if (p->group == OWNER_AUDIO_CLOCKS_ROUTE && p->step == 3) *w ^= f->route_flip;
	f->last_read = *value = *w; f->last_read_offset = offset;
	rc = record(f, 'r', offset, *value);
	if (rc) *value = 0xdeadbeefu;
	return rc;
}
static int write_cb(void *context, unsigned int offset, unsigned int value)
{
	struct fixture *f = context;
	unsigned int *w = word(f, offset);
	int rc;
	f->last_write_before = *w;
	rc = record(f, 'w', offset, value);
	if (!rc || f->write_effect) *w = value;
	return rc;
}
static int delay_cb(void *context, unsigned int us)
{
	return record(context, 'd', 0, us);
}
static int measure_cb(void *context, unsigned int source, unsigned int *hz)
{
	struct fixture *f = context;
	int rc;
	assert(source == 3 || source == 5);
	*hz = f->plan[f->calls].value;
	rc = record(f, 'm', source, *hz);
	if (rc) *hz = 0xdeadbeefu;
	return rc;
}

static void reset(struct fixture *f, unsigned int combine, unsigned int chip,
	unsigned int bank, unsigned int mclk, unsigned int no_retry, unsigned int seed)
{
	static const unsigned int offsets[] = {
		0x6101c, 0xd3fc, 0x53d4, 0x53d8, 0xd080,
		0xd5e4, 0x6102c, 0x61018, 0xd084,
		0x2e09c, 0x2e0b4, 0x2e0b8, 0x2f09c, 0x2f0b4, 0x2f0b8,
		0x3009c, 0x300b4, 0x300b8,
		0xd21c, 0xd438, 0x524c, 0xd214, 0xd218, 0xd36c
	};
	unsigned int i;
	memset(f, 0, sizeof(*f));
	f->combine = combine; f->chip = chip; f->failure = -73; f->write_effect = 1;
	f->config = (struct owner_aproc_apll2_config){bank, mclk, no_retry};
	f->ops.io.context = f; f->ops.io.read = read_cb; f->ops.io.write = write_cb;
	f->ops.guard = guard_cb; f->ops.delay_us = delay_cb; f->ops.measure_hz = measure_cb;
	f->saved_ops = f->ops; f->saved_config = f->config;
	memset(&f->single, 0xa5, sizeof(f->single)); f->single_sentinel = f->single;
	memset(&f->combined, 0x5a, sizeof(f->combined)); f->combined_sentinel = f->combined;
	for (i = 0; i < 3; ++i) f->frequencies[0][i] = f->frequencies[1][i] = 147456000u;
	f->nr_regs = (unsigned int)ARRAY_COUNT(offsets);
	for (i = 0; i < f->nr_regs; ++i) f->regs[i] = (struct reg){offsets[i], seed ^ (i * 0x13579bdu)};
}

/* Derive partial report expectations from the actual accepted transcript,
 * excluding failed callback outputs but including every attempted write. */
struct summary {
	unsigned int phase, step, attempts, writes, observations, hz, offset, setup;
};
static void verify_report(struct fixture *f, int rc)
{
	struct summary s[4] = {{0}};
	const struct owner_aproc_apll2_report *p = f->combine ? &f->combined.apll2 : &f->single;
	unsigned int i, current = f->plan[f->calls - 1].group;
	unsigned int first_done = f->combine && (current > 1 || !rc);
	unsigned int second_done = current > 2 || !rc;
	for (i = 0; i < f->calls; ++i) {
		const struct operation *op = &f->plan[i];
		const struct observed *e = &f->events[i];
		struct summary *v = &s[op->group];
		v->phase = op->phase; v->step = op->step; v->attempts = op->attempt;
		if (op->phase == OWNER_PLL_SETUP) v->setup = op->step;
		if (e->kind == 'r' || e->kind == 'w') v->offset = e->offset;
		if (e->kind == 'w') ++v->writes;
		if (e->kind == 'm' && i + 1 != f->fail_at) { ++v->observations; v->hz = e->value; }
	}
	if (f->combine) {
		const struct owner_aproc_pll_report *a = &f->combined.apll1;
		assert(f->combined.phase == (rc ? current : OWNER_AUDIO_CLOCKS_DONE));
		assert(a->chip_version == f->chip && a->setup_step == s[1].setup);
		assert(a->phase == (first_done ? OWNER_PLL_DONE : s[1].phase));
		assert(a->attempts == s[1].attempts && a->writes_attempted == s[1].writes);
		assert(a->observations == s[1].observations && a->last_hz == s[1].hz);
		assert(a->hz_valid == (s[1].observations != 0) && a->last_offset == s[1].offset);
		assert(a->divider_programmed == first_done);
		assert(a->callback_result == (f->fail_at && current == 1 ? f->failure : 0));
		assert(f->combined.route.step == s[3].step);
		assert(f->combined.route.writes_attempted == s[3].writes);
		assert(f->combined.route.last_offset == s[3].offset);
		assert(f->combined.route.callback_result == (f->fail_at && current == 3 ? f->failure : 0));
		assert(!memcmp(&f->single, &f->single_sentinel, sizeof(f->single)));
	} else assert(!memcmp(&f->combined, &f->combined_sentinel, sizeof(f->combined)));
	assert(p->phase == (second_done ? OWNER_PLL_DONE : s[2].phase));
	assert(p->io.step == s[2].step && p->io.last_offset == s[2].offset);
	assert(p->io.writes_attempted == s[2].writes && p->attempts == s[2].attempts);
	assert(p->observations == s[2].observations && p->last_hz == s[2].hz);
	assert(p->hz_valid == (s[2].observations != 0));
	assert(p->divider_programmed == (second_done && f->config.mclk_fs != 5));
	assert(p->divider_skipped == (second_done && f->config.mclk_fs == 5));
	assert(p->io.callback_result == (f->fail_at && current == 2 ? f->failure : 0));
}
static void execute(struct fixture *f)
{
	int expected = f->terminal_result;
	int rc;
	if (f->fail_at) {
		char kind = f->plan[f->fail_at - 1].kind;
		expected = kind == 'g' ? OWNER_PLL_GUARD : kind == 'd' ? OWNER_PLL_DELAY :
			kind == 'm' ? OWNER_PLL_MEASURE : OWNER_PLL_IO;
	}
	rc = f->combine ? owner_aproc_initialize_audio_clocks(&f->ops, f->chip, &f->config, &f->combined) :
		owner_aproc_initialize_apll2(&f->ops, &f->config, &f->single);
	assert(rc == expected && f->calls == (f->fail_at ? f->fail_at : f->planned));
	verify_report(f, rc);
	if (f->fail_at && f->events[f->calls - 1].kind == 'w') {
		const struct observed *e = &f->events[f->calls - 1];
		assert(*word(f, e->offset) == (f->write_effect ? e->value : f->last_write_before));
	}
}

static void exact_matrix(void)
{
	struct fixture f;
	unsigned int combined, chip, bank, mclk, no_retry, pattern;
	static const unsigned int chips[] = {OBSERVED_CHIP, SPECIAL_CHIP};
	static const unsigned int seeds[] = {0, ~0u, 0xa5a5a5a5u};
	for (combined = 0; combined < 2; ++combined)
	for (chip = 0; chip < ARRAY_COUNT(chips); ++chip)
	for (bank = 0; bank < 3; ++bank)
	for (mclk = 0; mclk < (combined ? 5u : 6u); ++mclk)
	for (no_retry = 0; no_retry < 2; ++no_retry)
	for (pattern = 0; pattern < ARRAY_COUNT(seeds); ++pattern) {
		reset(&f, combined, chips[chip], bank * 0x1000, mclk, no_retry, seeds[pattern]);
		f.dynamic_unrelated = pattern != 0; make_plan(&f); execute(&f); ++cases;
	}
}

static void frequency_boundaries(void)
{
	struct fixture f;
	unsigned int combined, failed_pll, value, no_retry, attempt, i;
	static const unsigned int good[] = {147156000u, 147456000u, 147756000u};
	static const unsigned int bad[] = {0, 147155999u, 147756001u, ~0u};
	for (combined = 0; combined < 2; ++combined)
	for (no_retry = 0; no_retry < 2; ++no_retry)
	for (attempt = 1; attempt <= 3; ++attempt)
	for (value = 0; value < ARRAY_COUNT(good); ++value) {
		reset(&f, combined, SPECIAL_CHIP, 0x1000, 3, no_retry, 0x2468ace0u);
		f.frequencies[1][0] = 0; f.frequencies[1][1] = ~0u;
		f.frequencies[1][attempt - 1] = good[value];
		f.frequencies[0][0] = 0; f.frequencies[0][1] = ~0u;
		f.frequencies[0][attempt - 1] = good[value];
		make_plan(&f); execute(&f); ++cases;
	}
	for (combined = 0; combined < 2; ++combined)
	for (failed_pll = combined ? 0u : 1u; failed_pll < 2; ++failed_pll)
	for (no_retry = 0; no_retry < 2; ++no_retry)
	for (value = 0; value < ARRAY_COUNT(bad); ++value) {
		reset(&f, combined, OBSERVED_CHIP, 0x2000, 0, no_retry, 0xabcdef01u);
		for (i = 0; i < 3; ++i) f.frequencies[failed_pll][i] = bad[value];
		make_plan(&f); assert(f.terminal_result == OWNER_PLL_RANGE); execute(&f);
		if (combined) assert(!f.combined.route.writes_attempted);
		++cases;
	}
}

static void every_callback_failure(void)
{
	struct fixture f;
	unsigned int combined, chip, boundary, count, error, effect;
	static const unsigned int chips[] = {OBSERVED_CHIP, SPECIAL_CHIP};
	static const int errors[] = {-73, 1};
	for (combined = 0; combined < 2; ++combined)
	for (chip = 0; chip < (combined ? 2u : 1u); ++chip) {
		reset(&f, combined, chips[chip], combined ? 0x2000 : 0, 3, 0, 0x13579bdfu);
		f.frequencies[0][0] = f.frequencies[1][0] = 0;
		f.frequencies[0][1] = f.frequencies[1][1] = ~0u;
		make_plan(&f); count = f.planned;
		for (error = 0; error < ARRAY_COUNT(errors); ++error)
		for (effect = 0; effect < 2; ++effect)
		for (boundary = 1; boundary <= count; ++boundary) {
			reset(&f, combined, chips[chip], combined ? 0x2000 : 0, 3, 0, 0x13579bdfu);
			f.frequencies[0][0] = f.frequencies[1][0] = 0;
			f.frequencies[0][1] = f.frequencies[1][1] = ~0u;
			f.dynamic_unrelated = 1; f.failure = errors[error]; f.write_effect = effect;
			make_plan(&f); f.fail_at = boundary; execute(&f); ++cases;
		}
	}
}

static void route_field_checks(void)
{
	struct fixture f;
	unsigned int i;
	static const unsigned int flips[] = {1, 2, 4, 0x10000, 0x800000,
		0x00ff0007, 8, 0x100, 0x80000000u, 0xff00fff8u};
	for (i = 0; i < ARRAY_COUNT(flips); ++i) {
		reset(&f, 1, OBSERVED_CHIP, 0, 0, 0, 0xa5a5a5a5u);
		f.route_flip = flips[i]; make_plan(&f); execute(&f);
		assert(f.combined.route.writes_attempted == (flips[i] & 0x00ff0007u ? 2u : 7u));
		assert(f.combined.apll1.divider_programmed && f.combined.apll2.divider_programmed);
		++cases;
	}
}

static void invalid_arguments(void)
{
	struct fixture f;
	unsigned int combined, which;
	for (combined = 0; combined < 2; ++combined)
	for (which = 0; which < (combined ? 19u : 18u); ++which) {
		const struct owner_aproc_pll_ops *ops;
		const struct owner_aproc_apll2_config *config;
		int rc;
		reset(&f, combined, OBSERVED_CHIP, 0x1000, 0, 0, 0);
		ops = &f.ops; config = &f.config;
		switch (which) {
		case 0: ops = NULL; break;
		case 1: f.ops.io.read = NULL; break;
		case 2: f.ops.io.write = NULL; break;
		case 3: f.ops.guard = NULL; break;
		case 4: f.ops.delay_us = NULL; break;
		case 5: f.ops.measure_hz = NULL; break;
		case 6: config = NULL; break;
		case 7: break; /* Null report. */
		case 8: f.config.hdmi_digital_base = 1; break;
		case 9: f.config.hdmi_digital_base = 0x3000; break;
		case 10: f.config.hdmi_digital_base = 0xf002e000u; break;
		case 11: f.config.hdmi_digital_base = ~0u; break;
		case 12: f.config.hdmi_digital_base = 0x1001; break;
		case 13: f.config.mclk_fs = 6; break;
		case 14: f.config.mclk_fs = ~0u; break;
		case 15: f.config.no_retry = 2; break;
		case 16: f.config.no_retry = ~0u; break;
		case 17: f.config.no_retry = 255; break;
		case 18: f.config.mclk_fs = 5; break;
		default: assert(0);
		}
		rc = combined ? owner_aproc_initialize_audio_clocks(ops, f.chip, config,
			which == 7 ? NULL : &f.combined) : owner_aproc_initialize_apll2(ops, config,
			which == 7 ? NULL : &f.single);
		assert(rc == OWNER_PLL_INVALID && !f.calls);
		assert(!memcmp(&f.single, &f.single_sentinel, sizeof(f.single)));
		assert(!memcmp(&f.combined, &f.combined_sentinel, sizeof(f.combined))); ++cases;
	}
}

struct worker { unsigned int id, completed; };
static void *concurrent_worker(void *context)
{
	struct worker *w = context;
	struct fixture f;
	unsigned int i, attempt, combined;
	for (i = 0; i < 100; ++i) {
		combined = i & 1u; attempt = i % 3 + 1;
		reset(&f, combined, w->id & 1u ? SPECIAL_CHIP : OBSERVED_CHIP,
			(i % 3) * 0x1000, i % (combined ? 5u : 6u), 0,
			(w->id + 1) * 0x1234567u + i);
		f.dynamic_unrelated = 1;
		f.frequencies[0][0] = f.frequencies[1][0] = 0;
		f.frequencies[0][1] = f.frequencies[1][1] = ~0u;
		f.frequencies[0][attempt - 1] = f.frequencies[1][attempt - 1] = 147456000;
		make_plan(&f); execute(&f); ++w->completed;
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
	exact_matrix(); frequency_boundaries(); every_callback_failure();
	route_field_checks(); invalid_arguments(); concurrency();
	printf("PASS: %u default APLL2/shared-routing cases; exact guarded transcripts, uncertain writes and 400 concurrent independent calls\n", cases);
	return 0;
}
