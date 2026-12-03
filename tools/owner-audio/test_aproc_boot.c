#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_boot.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { MUTE = 1, HOLD, PREPARE, ARM, START, NEXT, WAIT };
struct model {
	unsigned int fail, cleanup_mask, cleaning, stopping, muted, held, prepared;
	unsigned int armed, started, epoch, mute_calls, next_calls, wait_calls;
	unsigned int accept_at, cancel_at, status, bad_next, stale_pending;
	unsigned int sequence_count, calls;
	struct owner_aproc_boot_event sequence[8];
	char log[2*OWNER_BOOT_MAX_POLLS+16];
};
static unsigned int cases;

static int visit(struct model *m, char c, unsigned int phase)
{
	assert(m->calls+1 < sizeof(m->log));
	m->log[m->calls++] = c; m->log[m->calls] = 0;
	return !m->cleaning && m->fail == phase;
}
static int mute(void *p)
{
	struct model *m = p;
	if (m->mute_calls++ || m->stopping) m->cleaning = 1;
	m->muted = 1;
	return visit(m, 'M', MUTE) || (m->cleaning && (m->cleanup_mask & 1));
}
static int hold(void *p)
{
	struct model *m = p;
	m->held = 1; m->started = 0;
	return visit(m, 'H', HOLD) || (m->cleaning && (m->cleanup_mask & 2));
}
static int prepare(void *p)
{
	struct model *m = p;
	assert(m->muted && m->held && !m->started);
	m->prepared = 1;
	return visit(m, 'P', PREPARE);
}
static int arm(void *p, unsigned int epoch)
{
	struct model *m = p;
	assert(m->held && m->prepared && !m->started && epoch);
	m->epoch = epoch; m->armed = 1; m->stale_pending = 0;
	return visit(m, 'A', ARM);
}
static int start(void *p, unsigned int epoch)
{
	struct model *m = p;
	assert(m->held && m->armed && m->epoch == epoch && !m->stale_pending);
	m->started = 1; m->held = 0;
	return visit(m, 'S', START);
}
static int next(void *p, struct owner_aproc_boot_event *event)
{
	struct model *m = p;
	assert(m->armed && m->started && !m->held && !m->cleaning);
	++m->next_calls;
	if (visit(m, 'N', NEXT)) return -1;
	if (m->bad_next) return 2;
	if (m->next_calls <= m->sequence_count) {
		*event = m->sequence[m->next_calls-1]; return 1;
	}
	if (m->accept_at && m->next_calls == m->accept_at) {
		event->epoch = m->epoch; event->header = 0x108;
		event->argument1 = 1; event->argument2 = m->status; return 1;
	}
	return 0;
}
static int wait(void *p)
{
	struct model *m = p;
	++m->wait_calls;
	return visit(m, 'W', WAIT) || m->wait_calls == m->cancel_at;
}
static int disarm(void *p)
{
	struct model *m = p;
	assert(m->cleaning);
	m->armed = 0;
	visit(m, 'D', 0);
	return !!(m->cleanup_mask & 4);
}
static struct owner_aproc_boot_ops ops(struct model *m)
{
	struct owner_aproc_boot_ops io = {m, mute, hold, prepare, arm, start, next, wait, disarm};
	return io;
}
static void reset(struct model *m)
{
	memset(m, 0, sizeof(*m));
	m->status = 0x12345678; m->stale_pending = 1;
}
static void cleaned(struct model *m, struct owner_aproc_boot_report *r, unsigned int mask)
{
	assert(m->calls >= 3 && !strcmp(m->log+m->calls-3, "MHD"));
	assert(r->cleanup_failed == mask && !m->started && !m->armed);
	assert(m->muted && m->held);
}

int main(void)
{
	struct model m;
	struct owner_aproc_boot_ops io, bad;
	struct owner_aproc_boot_report r, saved;
	unsigned int at, mask, failure, i;
	int rc;
	/* First/last/late completion and every possible poll-budget boundary. */
	for (i = 1; i <= OWNER_BOOT_MAX_POLLS; ++i) {
		reset(&m); io = ops(&m); m.accept_at = i;
		assert(owner_aproc_boot_run(&io, 7, i, &r) == 0);
		assert(r.phase == OWNER_BOOT_NOTIFIED && !r.cause && r.epoch == 7);
		assert(r.polls == i && r.boot_status == m.status && !r.cleanup_failed);
		assert(m.next_calls == i && m.wait_calls == i-1 && m.mute_calls == 1);
		assert(m.started && m.armed && m.muted && !m.held);
		assert(!strncmp(m.log, "MHPAS", 5)); ++cases;
		reset(&m); io = ops(&m); m.accept_at = i+1;
		assert(owner_aproc_boot_run(&io, 7, i, &r) == OWNER_BOOT_TIMEOUT);
		assert(r.phase == OWNER_BOOT_WAIT && r.cause == OWNER_BOOT_TIMEOUT);
		assert(r.polls == i && !r.boot_status && m.wait_calls == i-1);
		cleaned(&m, &r, 0); ++cases;
	}
	/* Stale epochs, other messages and a zero status cannot complete startup. */
	reset(&m); io = ops(&m);
	m.sequence[0] = (struct owner_aproc_boot_event){6, 0x108, 1, 99};
	m.sequence[1] = (struct owner_aproc_boot_event){7, 0x208, 1, 99};
	m.sequence[2] = (struct owner_aproc_boot_event){7, 0x108, 2, 99};
	m.sequence[3] = (struct owner_aproc_boot_event){7, 0x108, 1, 0};
	m.sequence_count = 4; m.accept_at = 5;
	assert(owner_aproc_boot_run(&io, 7, 5, &r) == 0 && r.polls == 5);
	assert(r.boot_status == m.status); ++cases;
	reset(&m); io = ops(&m); m.accept_at = 1; m.status = 0;
	assert(owner_aproc_boot_run(&io, 7, 2, &r) == OWNER_BOOT_TIMEOUT);
	assert(!r.boot_status); cleaned(&m, &r, 0); ++cases;
	reset(&m); io = ops(&m); m.accept_at = 1; m.status = ~0u;
	assert(owner_aproc_boot_run(&io, ~0u, 1, &r) == 0 && r.boot_status == ~0u);
	assert(r.epoch == ~0u); ++cases;
	/* Inject every normal callback failure and all cleanup-failure combinations.
	 * The model changes hardware state BEFORE returning an error. */
	for (failure = MUTE; failure <= WAIT; ++failure) for (mask = 0; mask < 8; ++mask) {
		reset(&m); io = ops(&m); m.fail = failure; m.cleanup_mask = mask;
		rc = owner_aproc_boot_run(&io, 7, 3, &r);
		assert(r.cause == (failure == WAIT ? OWNER_BOOT_CANCELLED : OWNER_BOOT_IO_ERROR));
		assert(rc == (mask ? OWNER_BOOT_CLEANUP_FAILED : r.cause));
		assert(r.phase == (failure <= START ? (enum owner_aproc_boot_phase)(failure-1) : OWNER_BOOT_WAIT));
		cleaned(&m, &r, mask);
		assert(m.calls == failure+3); ++cases;
	}
	for (mask = 0; mask < 8; ++mask) {
		reset(&m); io = ops(&m); m.cleanup_mask = mask;
		rc = owner_aproc_boot_run(&io, 7, 1, &r);
		assert(r.cause == OWNER_BOOT_TIMEOUT && r.polls == 1);
		assert(rc == (mask ? OWNER_BOOT_CLEANUP_FAILED : OWNER_BOOT_TIMEOUT));
		cleaned(&m, &r, mask); ++cases;
		/* Retry cleanup, without starting the processor again. */
		m.cleanup_mask = 0;
		assert(owner_aproc_boot_stop(&io, &r) == 0);
		assert(r.phase == OWNER_BOOT_STOP && !r.cause && !r.epoch);
		cleaned(&m, &r, 0); ++cases;
		reset(&m); io = ops(&m); m.stopping = 1; m.cleanup_mask = mask;
		rc = owner_aproc_boot_stop(&io, &r);
		assert(rc == (mask ? OWNER_BOOT_CLEANUP_FAILED : 0));
		assert(!strcmp(m.log, "MHD") && !r.cause && r.phase == OWNER_BOOT_STOP);
		cleaned(&m, &r, mask); ++cases;
	}
	for (at = 1; at < 16; ++at) {
		reset(&m); io = ops(&m); m.cancel_at = at;
		assert(owner_aproc_boot_run(&io, 7, 16, &r) == OWNER_BOOT_CANCELLED);
		assert(r.polls == at && m.wait_calls == at); cleaned(&m, &r, 0); ++cases;
	}
	reset(&m); io = ops(&m); m.bad_next = 1;
	assert(owner_aproc_boot_run(&io, 7, 2, &r) == OWNER_BOOT_IO_ERROR);
	assert(r.polls == 1); cleaned(&m, &r, 0); ++cases;
	/* Invalid configuration leaves both the output and backend untouched. */
	reset(&m); io = ops(&m); memset(&r, 0x5a, sizeof(r)); saved = r;
	assert(owner_aproc_boot_run(&io, 0, 1, &r) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_run(&io, 7, 0, &r) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_run(&io, 7, OWNER_BOOT_MAX_POLLS+1, &r) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_run(NULL, 7, 1, &r) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_run(&io, 7, 1, NULL) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_stop(NULL, &r) == OWNER_BOOT_INVALID);
	assert(owner_aproc_boot_stop(&io, NULL) == OWNER_BOOT_INVALID);
	for (i = 0; i < 8; ++i) {
		bad = io;
		switch (i) {
		case 0: bad.mute = NULL; break; case 1: bad.hold = NULL; break;
		case 2: bad.prepare = NULL; break; case 3: bad.arm = NULL; break;
		case 4: bad.start = NULL; break; case 5: bad.next = NULL; break;
		case 6: bad.wait = NULL; break; case 7: bad.disarm = NULL; break;
		}
		assert(owner_aproc_boot_run(&bad, 7, 1, &r) == OWNER_BOOT_INVALID);
		assert(owner_aproc_boot_stop(&bad, &r) == OWNER_BOOT_INVALID);
	}
	assert(!m.calls && !memcmp(&r, &saved, sizeof(r))); ++cases;
	printf("PASS: %u boot scenarios; all poll boundaries, freshness/status filtering, callback faults, cleanup combinations and cancellation\n", cases);
	return 0;
}
