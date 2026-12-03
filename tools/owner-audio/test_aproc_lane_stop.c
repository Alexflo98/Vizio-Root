#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_lane_stop.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct event { char kind; unsigned int address, value; };
struct fixture {
	struct owner_aproc_lane_stop_ops ops;
	struct owner_aproc_lane_stop_report report, sentinel;
	struct event events[8192];
	unsigned int calls, fail_at, reads, writes, guards;
	unsigned int irq, local, control[3][2], next_lane[3];
	unsigned int pending[3], pending_reads[3], clear_after[3][6];
	unsigned int dynamic, failed_write_address, failed_write_value;
	int failure;
};
static unsigned int cases;

static unsigned int *word(struct fixture *f, unsigned int address,
	unsigned int *bank)
{
	unsigned int b, offset;
	if (address == 0xf0008034u) return &f->irq;
	if (address == 0xf0000000u) return &f->local;
	assert(address >= 0xf0000c00u && address <= 0xf000100cu);
	b = (address - 0xf0000c00u) / 0x200u;
	offset = (address - 0xf0000c00u) % 0x200u;
	assert(b < 3 && (offset == 0 || offset == 12));
	*bank = b;
	return &f->control[b][offset == 12];
}

static int event(struct fixture *f, char kind, unsigned int address, unsigned int value)
{
	/* Test instrumentation verifies publication only after callbacks finish. */
	assert(!memcmp(&f->report, &f->sentinel, sizeof(f->report)));
	assert(f->calls < sizeof(f->events) / sizeof(f->events[0]));
	if (kind != 'g') assert(f->calls && f->events[f->calls - 1].kind == 'g');
	f->events[f->calls++] = (struct event){kind, address, value};
	return f->calls == f->fail_at ? f->failure : 0;
}
static int guard(void *context)
{
	struct fixture *f = context;
	++f->guards;
	return event(f, 'g', 0, 0);
}
static int read_io(void *context, unsigned int address, unsigned int *value)
{
	struct fixture *f = context;
	unsigned int bank = 3, *p = word(f, address, &bank);
	int rc;
	if (bank < 3) {
		if (f->dynamic) *p ^= 0x4005au; /* Unrelated raw bit18 and low-byte bits. */
		if (f->pending[bank]) {
			unsigned int n = f->next_lane[bank];
			++f->pending_reads[bank];
			if (f->clear_after[bank][n] &&
			    f->pending_reads[bank] >= f->clear_after[bank][n])
				*p &= ~f->pending[bank];
			if (!(*p & f->pending[bank])) {
				f->pending[bank] = 0;
				++f->next_lane[bank];
			}
		}
	}
	++f->reads;
	*value = *p;
	rc = event(f, 'r', address, *value);
	if (rc) *value = 0xdeadbeefu; /* Failed outputs must not become evidence. */
	return rc;
}
static int write_io(void *context, unsigned int address, unsigned int value)
{
	struct fixture *f = context;
	unsigned int bank = 3, *p = word(f, address, &bank);
	int rc;
	++f->writes;
	rc = event(f, 'w', address, value);
	*p = value; /* Every failed write may already have affected its destination. */
	if (bank < 3 && !f->pending[bank]) {
		unsigned int n = f->next_lane[bank];
		assert(n < 6);
		f->pending[bank] = 1u << (28u + (n < 4 ? n : n - 4));
		assert(value & f->pending[bank]);
		f->pending_reads[bank] = 0;
	}
	if (rc) { f->failed_write_address = address; f->failed_write_value = value; }
	return rc;
}
static void reset(struct fixture *f, unsigned int mode)
{
	unsigned int b, n;
	memset(f, 0, sizeof(*f));
	f->ops = (struct owner_aproc_lane_stop_ops){f, read_io, write_io, guard};
	f->failure = -73;
	f->irq = f->local = ~0u;
	for (b = 0; b < 3; ++b) {
		unsigned int external = mode == 1 || (mode == 2 && b != 0);
		f->control[b][0] = 0x0ff500a5u | (external ? 0x20000u : 0);
		f->control[b][1] = 0x0ff5005au | (external ? 0x20000u : 0);
		for (n = 0; n < 6; ++n) f->clear_after[b][n] = external ? 3 : 0;
	}
	memset(&f->report, 0xa5, sizeof(f->report));
	f->sentinel = f->report;
}
static int run(struct fixture *f, unsigned int polls)
{
	return owner_aproc_stop_lane_requests(&f->ops, polls, &f->report);
}
static struct event next(struct fixture *f, unsigned int *at, char kind,
	unsigned int address)
{
	struct event e;
	assert(*at + 1 < f->calls && f->events[*at].kind == 'g');
	e = f->events[*at + 1]; *at += 2;
	assert(e.kind == kind && e.address == address);
	return e;
}

/* Raw operation sequence independently transcribed from the pinned factory
 * 0x1cf8/0xf08 prefix. A separate private comparison also replays every raw
 * read/write from the archived actual-ARM traces against this public core. */
static void sequence(struct fixture *f)
{
	static const unsigned int irq_bits[] = {0x800u, 0x2000u, 0x4000u};
	unsigned int at = 0, b, n, before, after, polls;
	for (b = 0; b < 3; ++b) {
		const struct owner_aproc_lane_bank_report *br = &f->report.bank[b];
		before = next(f, &at, 'r', 0xf0008034u).value;
		after = next(f, &at, 'w', 0xf0008034u).value;
		assert(after == (before & ~irq_bits[b]) && br->irq_before == before);
		before = next(f, &at, 'r', 0xf0000000u).value;
		after = next(f, &at, 'w', 0xf0000000u).value;
		assert(after == ((before & 0xffu) & ~(0x20u << b)) && br->local_before == before);
		assert(br->masks_read == 3 && br->masks_written == 3);
		for (n = 0; n < 6; ++n) {
			const struct owner_aproc_lane_report *lr = &br->lane[n];
			unsigned int a = 0xf0000c00u + b * 0x200u + (n < 4 ? 0u : 12u);
			unsigned int shift = n < 4 ? n : n - 4;
			unsigned int request = 1u << (28u + shift), enable = 1u << (20u + shift);
			before = next(f, &at, 'r', a).value;
			after = next(f, &at, 'w', a).value;
			assert(after == ((before & ~0xffu & ~enable) | request));
			assert(lr->initial_control == before);
			before = next(f, &at, 'r', a).value;
			assert(lr->status_control == before);
			if (!(before & 0x20000u)) {
				assert(lr->path == OWNER_LANE_CLEAR_SOFTWARE && lr->valid == 15);
				before = next(f, &at, 'r', a).value;
				after = next(f, &at, 'w', a).value;
				assert(lr->software_control == before);
				assert(after == (before & ~0xffu & ~request));
			} else {
				assert(lr->path == OWNER_LANE_CLEAR_EXTERNAL && lr->valid == 11);
				assert(lr->software_control == 0);
			}
			polls = 0;
			do { after = next(f, &at, 'r', a).value; ++polls; } while (after & request);
			assert(lr->poll_control == after && lr->polls_attempted == polls && lr->completed);
		}
	}
	assert(at + 1 == f->calls && f->events[at].kind == 'g');
	assert(f->report.phase == OWNER_LANE_DONE && f->report.current_bank == 3 && f->report.current_lane == 6);
	assert(f->report.reads_attempted == f->reads && f->report.writes_attempted == f->writes);
	assert(f->report.writes_accepted == f->writes && !f->report.write_failed);
	assert(!f->report.callback_result && f->report.lanes_completed == 18);
	assert(f->irq == (0xffffffffu & ~0x6800u) && f->local == 0x1f);
	for (b = 0; b < 3; ++b) {
		assert(!(f->control[b][0] & 0xf0f00000u)); /* requests and lanes0..3 clear */
		assert(!(f->control[b][1] & 0x30300000u)); /* requests and lanes4..5 clear */
		assert((f->control[b][1] & 0x00c00000u) == 0x00c00000u);
	}
}

static void success_and_boundaries(void)
{
	struct fixture f;
	unsigned int mode, dynamic, after;
	for (mode = 0; mode < 3; ++mode)
		for (dynamic = 0; dynamic < 2; ++dynamic) {
			reset(&f, mode); f.dynamic = dynamic;
			assert(run(&f, 2) == OWNER_LANE_REQUESTS_CLEAR);
			sequence(&f); ++cases;
		}
	/* Immediate external clear and clear on the last permitted poll both count
	 * only as request observations, without demanding a busy transition. */
	for (after = 1; after <= 5; ++after) {
		unsigned int b, n, polls = after > 1 ? after - 1 : 1;
		reset(&f, 1);
		for (b = 0; b < 3; ++b) for (n = 0; n < 6; ++n) f.clear_after[b][n] = after;
		assert(run(&f, polls) == OWNER_LANE_REQUESTS_CLEAR);
		sequence(&f); ++cases;
	}
	reset(&f, 0);
	assert(run(&f, OWNER_APROC_LANE_MAX_POLLS) == OWNER_LANE_REQUESTS_CLEAR);
	sequence(&f); ++cases;
}
static void timeouts(void)
{
	struct fixture f;
	unsigned int b, n, budget, i, j, completed;
	static const unsigned int budgets[] = {1, 2, 7};
	for (b = 0; b < 3; ++b) for (n = 0; n < 6; ++n)
		for (budget = 0; budget < sizeof(budgets) / sizeof(budgets[0]); ++budget) {
			reset(&f, 1);
			for (i = 0; i < 3; ++i) for (j = 0; j < 6; ++j) f.clear_after[i][j] = 1;
			f.clear_after[b][n] = 0;
			assert(run(&f, budgets[budget]) == OWNER_LANE_TIMEOUT);
			assert(f.report.current_bank == b && f.report.current_lane == n && f.report.phase == OWNER_LANE_POLL);
			assert(f.report.lanes_completed == b * 6 + n && !f.report.callback_result);
			assert(f.report.bank[b].lane[n].polls_attempted == budgets[budget]);
			assert(f.report.bank[b].lane[n].path == OWNER_LANE_CLEAR_EXTERNAL);
			completed = 0;
			for (i = 0; i < 3; ++i) for (j = 0; j < 6; ++j) completed += f.report.bank[i].lane[j].completed;
			assert(completed == b * 6 + n);
			assert(f.events[f.calls - 1].kind == 'r'); /* No cleanup or final guard. */
			++cases;
		}
	reset(&f, 1); f.clear_after[0][0] = 0;
	assert(run(&f, OWNER_APROC_LANE_MAX_POLLS) == OWNER_LANE_TIMEOUT);
	assert(f.report.bank[0].lane[0].polls_attempted == OWNER_APROC_LANE_MAX_POLLS);
	++cases;
}
static void every_failure(void)
{
	struct fixture f, good;
	unsigned int mode, at, positive;
	for (mode = 0; mode < 2; ++mode) {
		reset(&good, mode); assert(run(&good, 2) == OWNER_LANE_REQUESTS_CLEAR);
		for (at = 1; at <= good.calls; ++at) for (positive = 0; positive < 2; ++positive) {
			char kind = good.events[at - 1].kind;
			reset(&f, mode); f.fail_at = at; f.failure = positive ? 73 : -73;
			assert(run(&f, 2) == (kind == 'g' ? OWNER_LANE_GUARD : OWNER_LANE_IO));
			assert(f.calls == at && f.report.callback_result == f.failure);
			assert(!memcmp(f.events, good.events, at * sizeof(f.events[0])));
			assert(f.report.reads_attempted == f.reads && f.report.writes_attempted == f.writes);
			assert(f.report.write_failed == (unsigned int)(kind == 'w'));
			assert(f.report.writes_accepted + (kind == 'w') == f.writes);
			{
				unsigned int b, n;
				for (b = 0; b < 3; ++b) {
					assert(f.report.bank[b].irq_before != 0xdeadbeefu);
					assert(f.report.bank[b].local_before != 0xdeadbeefu);
					for (n = 0; n < 6; ++n) {
						const struct owner_aproc_lane_report *l = &f.report.bank[b].lane[n];
						assert(l->initial_control != 0xdeadbeefu && l->status_control != 0xdeadbeefu);
						assert(l->software_control != 0xdeadbeefu && l->poll_control != 0xdeadbeefu);
					}
				}
			}
			if (kind == 'w') {
				unsigned int bank = 3;
				assert(*word(&f, f.failed_write_address, &bank) == f.failed_write_value);
			}
			if (at == good.calls) {
				assert(f.report.phase == OWNER_LANE_FINAL_GUARD && f.report.lanes_completed == 18);
				assert(f.reads == good.reads && f.writes == good.writes);
			}
			++cases;
		}
	}
}
static void invalid(void)
{
	struct fixture f;
	unsigned int i;
	for (i = 0; i < 8; ++i) {
		int rc;
		reset(&f, 0);
		switch (i) {
		case 0: rc = owner_aproc_stop_lane_requests(NULL, 1, &f.report); break;
		case 1: f.ops.read = NULL; rc = run(&f, 1); break;
		case 2: f.ops.write = NULL; rc = run(&f, 1); break;
		case 3: f.ops.guard = NULL; rc = run(&f, 1); break;
		case 4: rc = owner_aproc_stop_lane_requests(&f.ops, 1, NULL); break;
		case 5: rc = run(&f, 0); break;
		case 6: rc = run(&f, OWNER_APROC_LANE_MAX_POLLS + 1); break;
		default: rc = run(&f, ~0u); break;
		}
		assert(rc == OWNER_LANE_INVALID && !f.calls);
		assert(!memcmp(&f.report, &f.sentinel, sizeof(f.report))); ++cases;
	}
}
int main(void)
{
	success_and_boundaries(); timeouts(); every_failure(); invalid();
	printf("PASS: %u lane request cases; synthetic APROC IO, no hardware quiescence claim\n", cases);
	return 0;
}
