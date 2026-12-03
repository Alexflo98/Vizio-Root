/* SPDX-License-Identifier: MIT */
/* Independent host-core contract tests. All device/ownership services below
 * are explicit models; this does not establish any physical backend contract.
 * Build: cc -std=c99 -Wall -Wextra -Werror aproc_read.c test_aproc_read.c -o test-aproc-read
 */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_read.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define TARGET 0xf000d0ccu
#define DATA 0x13579bdfu
#define UNCHANGED 0xa5a55a5au
#define FAULT (-44)
#define EVENTS 16384u

enum reply_mode { IMMEDIATE, DELAYED, NEVER, THIRD, TORN };
struct event { char kind; unsigned int offset, value; };
struct fixture {
	struct owner_aproc_read_session session;
	struct owner_aproc_read_ops ops;
	const struct owner_aproc_read_session *bound_session;
	int lease_token, lease_valid, target_result, retiring;
	unsigned int admission_busy, retirement_busy;
	unsigned int stored_cookie, submitted_cookie, expected_target, data;
	unsigned int posted, frame, triggers, response_cookies, data_reads;
	unsigned int last_barrier, last_frame, fail_at, drop_at, reenter_at;
	unsigned int reentries, count;
	enum reply_mode mode;
	struct event events[EVENTS];
};

static unsigned int groups, injections, reentries;

static void reject_reentry(struct fixture *f)
{
	struct owner_aproc_read_session saved = f->session;
	struct owner_aproc_read_report report, before;
	unsigned int value = UNCHANGED, count = f->count;
	memset(&report, 0x5a, sizeof(report));
	before = report;
	assert(owner_aproc_read_init(&f->session, &f->ops,
		&f->lease_token, 99u) < 0);
	assert(owner_aproc_read_word(&f->session, TARGET, 1, 1,
		&value, &report) < 0);
	assert(owner_aproc_read_retire(&f->session, 1, &report) < 0);
	assert(!memcmp(&saved, &f->session, sizeof(saved)));
	assert(!memcmp(&before, &report, sizeof(report)));
	assert(value == UNCHANGED && f->count == count);
	f->reentries++;
}

static int enter(struct fixture *f, char kind, unsigned int offset,
	unsigned int value)
{
	assert(f && f->count < EVENTS);
	/* Every externally supplied operation has a fresh preceding guard. */
	if (kind != 'G')
		assert(f->count && f->events[f->count - 1].kind == 'G');
	f->events[f->count++] = (struct event){ kind, offset, value };
	if (f->reenter_at == f->count)
		reject_reentry(f);
	if (f->drop_at == f->count)
		f->lease_valid = 0;
	return f->fail_at == f->count ? FAULT : 0;
}

static int guard(void *context, const void *lease,
	const struct owner_aproc_read_session *session)
{
	struct fixture *f = context;
	int rc = enter(f, 'G', 0, 0);
	if (lease != &f->lease_token || session != f->bound_session ||
		!f->lease_valid)
		return FAULT;
	return rc;
}

static int verify_image(void *context, const void *lease, const char *digest)
{
	struct fixture *f = context;
	assert(lease == &f->lease_token);
	assert(!strcmp(digest, OWNER_READ_V1_IMAGE_SHA256));
	return enter(f, 'I', 0, 0);
}

static int allow_target(void *context, const void *lease, unsigned int address)
{
	struct fixture *f = context;
	int rc;
	assert(lease == &f->lease_token && address == f->expected_target);
	rc = enter(f, 'T', address, 0);
	return rc ? rc : f->target_result;
}

static int admit(void *context, const void *lease)
{
	struct fixture *f = context;
	unsigned int *busy = f->retiring ? &f->retirement_busy : &f->admission_busy;
	int rc;
	assert(lease == &f->lease_token);
	rc = enter(f, 'A', 0, 0);
	if (rc)
		return rc;
	if (*busy) {
		--*busy;
		return 1;
	}
	/* Retirement is an independently supplied proof, never inferred here
	 * merely because the reply model has published its cookie. */
	if (f->retiring) {
		f->posted = 0;
		f->frame = 0;
		f->response_cookies = 0;
	}
	return 0;
}

static int read_word(void *context, unsigned int offset, unsigned int *value)
{
	struct fixture *f = context;
	unsigned int result;
	assert(offset == OWNER_READ_REPLY_COOKIE || offset == OWNER_READ_REPLY_DATA);
	if (offset == OWNER_READ_REPLY_DATA) {
		assert(f->posted && f->response_cookies);
		f->data_reads++;
		result = f->data;
	} else if (!f->posted) {
		result = f->stored_cookie;
	} else {
		f->response_cookies++;
		result = f->submitted_cookie;
		if (f->mode == NEVER || (f->mode == DELAYED && f->response_cookies == 1))
			result = f->stored_cookie;
		else if (f->mode == DELAYED && f->response_cookies == 2)
			result = 0;
		else if (f->mode == THIRD)
			result = 99u;
		else if (f->mode == TORN && f->response_cookies == 2)
			result = 0;
		if (result == f->submitted_cookie)
			f->stored_cookie = result;
	}
	/* Deliberately return a plausible output even when the callback fails. */
	*value = result;
	return enter(f, 'R', offset, result);
}

static int write_word(void *context, unsigned int offset, unsigned int value)
{
	struct fixture *f = context;
	static const unsigned int offsets[] = {
		OWNER_READ_COMMAND, OWNER_READ_ADDRESS,
		OWNER_READ_COOKIE_ARGUMENT, OWNER_READ_TRIGGER
	};
	assert(f->frame < 4 && offset == offsets[f->frame]);
	if (f->frame == 0)
		assert(value == 0x101u);
	else if (f->frame == 1)
		assert(value == f->expected_target);
	else if (f->frame == 2) {
		assert(value != 0);
		f->submitted_cookie = value;
	} else {
		assert(value == 1u && f->last_barrier > f->last_frame);
		f->posted = 1;
		f->triggers++;
	}
	f->frame++;
	f->last_frame = f->count + 1;
	/* Hardware-visible effects precede the error return on purpose. */
	return enter(f, 'W', offset, value);
}

static int barrier(void *context)
{
	struct fixture *f = context;
	f->last_barrier = f->count + 1;
	return enter(f, 'B', 0, 0);
}

static int wait_once(void *context)
{
	return enter(context, 'Z', 0, 0);
}

static void fresh(struct fixture *f, unsigned int cookie)
{
	memset(f, 0, sizeof(*f));
	f->lease_valid = 1;
	f->bound_session = &f->session;
	f->stored_cookie = 7;
	f->expected_target = TARGET;
	f->data = DATA;
	f->ops.context = f;
	f->ops.guard = guard;
	f->ops.verify_image = verify_image;
	f->ops.allow_target = allow_target;
	f->ops.admit = admit;
	f->ops.read = read_word;
	f->ops.write = write_word;
	f->ops.barrier = barrier;
	f->ops.wait = wait_once;
	assert(owner_aproc_read_init(&f->session, &f->ops,
		&f->lease_token, cookie) == OWNER_READ_OK);
	assert(f->count == 0 && f->session.state == OWNER_READ_READY);
}

static int run_read(struct fixture *f, unsigned int ap, unsigned int rp,
	unsigned int *value, struct owner_aproc_read_report *report)
{
	return owner_aproc_read_word(&f->session, f->expected_target,
		ap, rp, value, report);
}

static void clear_trace(struct fixture *f)
{
	f->count = f->fail_at = f->drop_at = f->reenter_at = 0;
	f->reentries = 0;
}

static unsigned int find_event(const struct fixture *f, char kind,
	unsigned int occurrence)
{
	unsigned int i;
	for (i = 0; i < f->count; i++)
		if (f->events[i].kind == kind && --occurrence == 0)
			return i + 1;
	assert(!"missing event");
	return 0;
}

static void no_change(const struct fixture *f,
	const struct owner_aproc_read_session *session,
	const struct owner_aproc_read_report *report,
	const struct owner_aproc_read_report *saved_report,
	unsigned int value, unsigned int count)
{
	assert(!memcmp(&f->session, session, sizeof(*session)));
	assert(!memcmp(report, saved_report, sizeof(*report)));
	assert(value == UNCHANGED && f->count == count);
}

static void assert_sticky(struct fixture *f)
{
	struct owner_aproc_read_session saved = f->session;
	struct owner_aproc_read_report report, before;
	unsigned int value = UNCHANGED, count = f->count;
	memset(&report, 0x5a, sizeof(report));
	before = report;
	assert(owner_aproc_read_init(&f->session, &f->ops,
		&f->lease_token, 1) < 0);
	assert(run_read(f, 1, 1, &value, &report) == OWNER_READ_BAD_STATE);
	assert(owner_aproc_read_retire(&f->session, 1, &report) == OWNER_READ_BAD_STATE);
	no_change(f, &saved, &report, &before, value, count);
}

static void assert_reply_order(const struct fixture *f)
{
	struct event io[64];
	unsigned int n = 0, i, data_index = 0;
	for (i = 0; i < f->count; i++)
		if (f->events[i].kind == 'R' || f->events[i].kind == 'W' ||
			f->events[i].kind == 'B') {
			assert(n < sizeof(io) / sizeof(io[0]));
			io[n] = f->events[i];
			if (io[n].kind == 'R' && io[n].offset == OWNER_READ_REPLY_DATA)
				data_index = n;
			n++;
		}
	assert(data_index >= 2 && data_index + 2 < n);
	assert(io[data_index - 2].kind == 'R');
	assert(io[data_index - 2].offset == OWNER_READ_REPLY_COOKIE);
	assert(io[data_index - 2].value == f->submitted_cookie);
	assert(io[data_index - 1].kind == 'B');
	assert(io[data_index + 1].kind == 'B');
	assert(io[data_index + 2].kind == 'R');
	assert(io[data_index + 2].offset == OWNER_READ_REPLY_COOKIE);
	assert(io[data_index + 2].value == f->submitted_cookie);
}

static void test_initialization_and_arguments(void)
{
	struct fixture f;
	struct owner_aproc_read_session saved, unused = {0};
	struct owner_aproc_read_ops bad;
	struct owner_aproc_read_report report, before;
	unsigned int value = UNCHANGED, i;
	fresh(&f, 17);
	saved = f.session;
	assert(owner_aproc_read_init(NULL, &f.ops, &f.lease_token, 1) == OWNER_READ_INVALID);
	assert(owner_aproc_read_init(&unused, &f.ops, &f.lease_token, 0) == OWNER_READ_INVALID);
	assert(owner_aproc_read_init(&unused, NULL, &f.lease_token, 1) == OWNER_READ_INVALID);
	assert(owner_aproc_read_init(&unused, &f.ops, NULL, 1) == OWNER_READ_INVALID);
	for (i = 0; i < 8; i++) {
		bad = f.ops;
		switch (i) {
		case 0: bad.guard = NULL; break;
		case 1: bad.verify_image = NULL; break;
		case 2: bad.allow_target = NULL; break;
		case 3: bad.admit = NULL; break;
		case 4: bad.read = NULL; break;
		case 5: bad.write = NULL; break;
		case 6: bad.barrier = NULL; break;
		default: bad.wait = NULL; break;
		}
		assert(owner_aproc_read_init(&unused, &bad, &f.lease_token, 1) == OWNER_READ_INVALID);
		assert(unused.state == OWNER_READ_UNUSED && unused.next_cookie == 0);
	}
	assert(owner_aproc_read_init(&f.session, &f.ops, &f.lease_token, 22) < 0);
	memset(&report, 0x5a, sizeof(report)); before = report;
#define INVALID_CALL(call) do { assert((call) == OWNER_READ_INVALID); \
	no_change(&f, &saved, &report, &before, value, 0); } while (0)
	INVALID_CALL(owner_aproc_read_word(NULL, TARGET, 1, 1, &value, &report));
	INVALID_CALL(owner_aproc_read_word(&f.session, TARGET + 1, 1, 1, &value, &report));
	INVALID_CALL(run_read(&f, 0, 1, &value, &report));
	INVALID_CALL(run_read(&f, OWNER_READ_MAX_POLLS + 1, 1, &value, &report));
	INVALID_CALL(run_read(&f, 1, 0, &value, &report));
	INVALID_CALL(run_read(&f, 1, OWNER_READ_MAX_POLLS + 1, &value, &report));
	INVALID_CALL(run_read(&f, 1, 1, NULL, &report));
	INVALID_CALL(run_read(&f, 1, 1, &value, NULL));
	INVALID_CALL(owner_aproc_read_retire(NULL, 1, &report));
	INVALID_CALL(owner_aproc_read_retire(&f.session, 0, &report));
	INVALID_CALL(owner_aproc_read_retire(&f.session, OWNER_READ_MAX_POLLS + 1, &report));
	INVALID_CALL(owner_aproc_read_retire(&f.session, 1, NULL));
#undef INVALID_CALL
	assert(owner_aproc_read_retire(&f.session, 1, &report) == OWNER_READ_BAD_STATE);
	no_change(&f, &saved, &report, &before, value, 0);
	assert(owner_aproc_read_word(&unused, TARGET, 1, 1, &value, &report) == OWNER_READ_BAD_STATE);
	assert(!memcmp(&report, &before, sizeof(report)) && f.count == 0);
	groups++;
}

static void successful_read(struct fixture *f, struct owner_aproc_read_report *report)
{
	unsigned int value = UNCHANGED;
	assert(run_read(f, 4, 5, &value, report) == OWNER_READ_OK);
	assert(value == f->data && report->reply_valid && !report->request_retired);
	assert(report->sample_valid && report->sample_value == f->data);
	assert(report->cookie_before_valid && report->cookie_after_valid);
	assert(report->cookie_before == f->submitted_cookie);
	assert(report->cookie_after == f->submitted_cookie);
	assert(report->writes_attempted == 4 && report->trigger_attempted);
	assert(f->session.state == OWNER_READ_REPLIED && f->frame == 4);
	assert(f->data_reads && f->events[f->count - 1].kind == 'G');
	assert_reply_order(f);
}

static void test_success_retirement_and_capture(void)
{
	struct fixture f;
	struct owner_aproc_read_session saved;
	struct owner_aproc_read_report report, before;
	unsigned int value = UNCHANGED, count;
	fresh(&f, 17);
	f.admission_busy = 1; f.mode = DELAYED;
	/* The caller's ops object may change after init; the captured table/context
	 * must continue to address this fixture throughout read and retirement. */
	memset(&f.ops, 0, sizeof(f.ops));
	successful_read(&f, &report);
	assert(f.triggers == 1 && f.data_reads == 1);
	assert(report.baseline_valid && report.baseline_cookie == 7);
	assert(report.admission_polls == 2 && report.reply_polls == 3);
	assert(f.session.last_cookie == 17 && f.session.next_cookie == 18);
	saved = f.session; before = report; count = f.count;
	assert(run_read(&f, 1, 1, &value, &report) == OWNER_READ_BAD_STATE);
	no_change(&f, &saved, &report, &before, value, count);
	assert(owner_aproc_read_retire(&f.session, 0, &report) == OWNER_READ_INVALID);
	no_change(&f, &saved, &report, &before, value, count);
	clear_trace(&f); f.retiring = 1; f.retirement_busy = 2;
	assert(owner_aproc_read_retire(&f.session, 3, &report) == OWNER_READ_OK);
	assert(f.session.state == OWNER_READ_READY && report.request_retired);
	assert(!report.reads && !report.writes_attempted && !report.reply_valid);
	assert(f.session.last_cookie == 17 && f.session.next_cookie == 18);
	clear_trace(&f); f.retiring = 0; f.mode = IMMEDIATE; f.data = ~DATA;
	successful_read(&f, &report);
	assert(report.cookie == 18 && report.baseline_cookie == 17);
	assert(f.triggers == 2 && f.session.last_cookie == 18);
	groups++;
}

static void test_preflight_and_collision(void)
{
	struct fixture f, trace;
	struct owner_aproc_read_report report;
	unsigned int value, wait_index, target_index;
	fresh(&f, 17); f.target_result = 1; value = UNCHANGED;
	assert(run_read(&f, 1, 1, &value, &report) == OWNER_READ_TARGET_DENIED);
	assert(f.session.state == OWNER_READ_READY && f.session.next_cookie == 17);
	assert(!f.frame && value == UNCHANGED && !report.reply_valid);
	target_index = find_event(&f, 'T', 1);
	fresh(&f, 17); f.target_result = 1; f.drop_at = target_index;
	assert(run_read(&f, 1, 1, &value, &report) == OWNER_READ_LEASE_LOST);
	assert(f.session.state == OWNER_READ_POISONED && !f.frame);
	fresh(&f, 17); f.admission_busy = 10;
	assert(run_read(&f, 2, 1, &value, &report) == OWNER_READ_BUSY);
	assert(f.session.state == OWNER_READ_READY && f.session.next_cookie == 17);
	assert(report.admission_polls == 2 && !f.frame && value == UNCHANGED);
	fresh(&trace, 17); trace.admission_busy = 1;
	successful_read(&trace, &report); wait_index = find_event(&trace, 'Z', 1);
	fresh(&f, 17); f.admission_busy = 1; f.fail_at = wait_index;
	assert(run_read(&f, 4, 5, &value, &report) == OWNER_READ_CANCELLED);
	assert(f.session.state == OWNER_READ_READY && !f.frame);
	assert(f.session.next_cookie == 17 && value == UNCHANGED);
	fresh(&f, 17); f.admission_busy = 1; f.fail_at = wait_index; f.drop_at = wait_index;
	assert(run_read(&f, 4, 5, &value, &report) == OWNER_READ_LEASE_LOST);
	assert(f.session.state == OWNER_READ_POISONED && !f.frame);
	fresh(&f, 17); f.stored_cookie = 17;
	assert(run_read(&f, 1, 1, &value, &report) == OWNER_READ_STALE_COOKIE);
	assert(f.session.state == OWNER_READ_POISONED && !f.frame && !f.triggers);
	assert(value == UNCHANGED && !report.reply_valid);
	assert_sticky(&f);
	groups++;
}

static void test_reply_failures_and_final_guard(void)
{
	struct fixture f, trace;
	struct owner_aproc_read_report report;
	unsigned int value = UNCHANGED, i, final_cookie = 0;
	const enum reply_mode modes[] = { NEVER, THIRD, TORN };
	const int results[] = { OWNER_READ_TIMEOUT, OWNER_READ_PROTOCOL_ERROR, OWNER_READ_PROTOCOL_ERROR };
	for (i = 0; i < 3; i++) {
		fresh(&f, 17); f.mode = modes[i];
		assert(run_read(&f, 1, 3, &value, &report) == results[i]);
		assert(f.session.state == OWNER_READ_POISONED && f.triggers == 1);
		assert(value == UNCHANGED && !report.reply_valid);
		assert(f.session.last_cookie == 17 && f.session.next_cookie == 18);
		assert(f.data_reads == (modes[i] == TORN ? 1u : 0u));
		assert_sticky(&f);
	}
	fresh(&trace, 17); successful_read(&trace, &report);
	for (i = 0; i < trace.count; i++)
		if (trace.events[i].kind == 'R' && trace.events[i].offset == OWNER_READ_REPLY_COOKIE)
			final_cookie = i + 1;
	assert(final_cookie);
	fresh(&f, 17); f.drop_at = final_cookie;
	assert(run_read(&f, 4, 5, &value, &report) == OWNER_READ_LEASE_LOST);
	assert(f.session.state == OWNER_READ_POISONED && value == UNCHANGED);
	assert(report.sample_valid && !report.reply_valid && f.triggers == 1);
	/* Callback output that happens to equal our cookie is unusable on error. */
	fresh(&f, 17); f.fail_at = final_cookie;
	assert(run_read(&f, 4, 5, &value, &report) == OWNER_READ_IO_ERROR);
	assert(!report.cookie_after_valid && !report.reply_valid && value == UNCHANGED);
	groups++;
}

static int expected_fault(char kind)
{
	if (kind == 'G') return OWNER_READ_LEASE_LOST;
	if (kind == 'I') return OWNER_READ_IMAGE_MISMATCH;
	if (kind == 'Z') return OWNER_READ_CANCELLED;
	return OWNER_READ_IO_ERROR;
}

static void test_each_read_boundary(void)
{
	struct fixture trace, f;
	struct owner_aproc_read_report report;
	unsigned int i, value;
	fresh(&trace, 17); trace.admission_busy = 1; trace.mode = DELAYED;
	successful_read(&trace, &report);
	for (i = 1; i <= trace.count; i++) {
		char kind = trace.events[i - 1].kind;
		fresh(&f, 17); f.admission_busy = 1; f.mode = DELAYED; f.fail_at = i;
		value = UNCHANGED;
		assert(run_read(&f, 4, 5, &value, &report) == expected_fault(kind));
		assert(value == UNCHANGED && !report.reply_valid);
		assert(f.triggers <= 1 && f.frame <= 4);
		assert(f.session.lease == &f.lease_token && f.session.ops.context == &f);
		assert(f.count == i || (kind == 'Z' && !f.frame && f.count == i + 1));
		if (f.count == i + 1)
			assert(f.events[i].kind == 'G');
		if (kind == 'Z' && !f.frame)
			assert(f.session.state == OWNER_READ_READY);
		else
			assert(f.session.state == OWNER_READ_POISONED);
		if (f.frame || report.phase == OWNER_READ_FRAME) {
			assert(f.session.last_cookie == 17 && f.session.next_cookie == 18);
			assert(report.writes_attempted == f.frame);
		} else {
			assert(f.session.next_cookie == 17);
		}
		assert(report.trigger_attempted == (f.triggers != 0));
		if (kind == 'R') {
			if (trace.events[i - 1].offset == OWNER_READ_REPLY_DATA)
				assert(!report.sample_valid);
			else if (!f.posted)
				assert(!report.baseline_valid);
		}
		if (f.session.state == OWNER_READ_POISONED)
			assert_sticky(&f);
		injections++;
	}
	groups++;
}

static void test_poll_limits_and_preflight_final_guard(void)
{
	struct fixture trace, f;
	struct owner_aproc_read_report report;
	unsigned int value = UNCHANGED, mode, final_guard;
	int expected;
	fresh(&f, 17); f.admission_busy = OWNER_READ_MAX_POLLS + 1;
	assert(run_read(&f, OWNER_READ_MAX_POLLS, OWNER_READ_MAX_POLLS,
		&value, &report) == OWNER_READ_BUSY);
	assert(report.admission_polls == OWNER_READ_MAX_POLLS);
	assert(report.waits == OWNER_READ_MAX_POLLS - 1 && !f.frame);
	assert(f.session.state == OWNER_READ_READY && value == UNCHANGED);
	fresh(&f, 17); f.mode = NEVER;
	assert(run_read(&f, 1, OWNER_READ_MAX_POLLS, &value, &report) == OWNER_READ_TIMEOUT);
	assert(report.reply_polls == OWNER_READ_MAX_POLLS);
	assert(report.waits == OWNER_READ_MAX_POLLS - 1 && f.triggers == 1);
	assert(!f.data_reads && f.session.state == OWNER_READ_POISONED);
	assert(value == UNCHANGED && !report.reply_valid);
	/* Each pre-submission refusal has a final guard while reentry is still
	 * blocked. Deadline/lease loss there must prevent READY publication. */
	for (mode = 0; mode < 3; mode++) {
		fresh(&trace, 17);
		if (mode == 0) trace.target_result = 1;
		else trace.admission_busy = 10;
		if (mode == 2) {
			assert(run_read(&trace, 2, 1, &value, &report) == OWNER_READ_BUSY);
			final_guard = find_event(&trace, 'Z', 1);
			fresh(&trace, 17); trace.admission_busy = 10;
			trace.fail_at = final_guard;
		}
		expected = mode == 0 ? OWNER_READ_TARGET_DENIED :
			(mode == 1 ? OWNER_READ_BUSY : OWNER_READ_CANCELLED);
		assert(run_read(&trace, 2, 1, &value, &report) == expected);
		final_guard = trace.count;
		assert(trace.events[final_guard - 1].kind == 'G');
		fresh(&f, 17); f.target_result = trace.target_result;
		f.admission_busy = mode ? 10u : 0u; f.fail_at = trace.fail_at;
		f.reenter_at = final_guard;
		assert(run_read(&f, 2, 1, &value, &report) == expected);
		assert(f.reentries == 1 && f.session.state == OWNER_READ_READY);
		assert(!f.frame && value == UNCHANGED); reentries++;
		fresh(&f, 17); f.target_result = trace.target_result;
		f.admission_busy = mode ? 10u : 0u; f.fail_at = trace.fail_at;
		f.drop_at = final_guard;
		assert(run_read(&f, 2, 1, &value, &report) == OWNER_READ_LEASE_LOST);
		assert(f.session.state == OWNER_READ_POISONED && !f.frame);
		assert(value == UNCHANGED && !report.reply_valid);
	}
	groups++;
}

static void test_retire_boundaries(void)
{
	struct fixture trace, f;
	struct owner_aproc_read_report report;
	unsigned int i, admit_last = 0;
	fresh(&trace, 17); successful_read(&trace, &report);
	clear_trace(&trace); trace.retiring = 1; trace.retirement_busy = 1;
	assert(owner_aproc_read_retire(&trace.session, 2, &report) == OWNER_READ_OK);
	for (i = 1; i <= trace.count; i++) {
		if (trace.events[i - 1].kind == 'A') admit_last = i;
		fresh(&f, 17); successful_read(&f, &report);
		clear_trace(&f); f.retiring = 1; f.retirement_busy = 1; f.fail_at = i;
		assert(owner_aproc_read_retire(&f.session, 2, &report) == expected_fault(trace.events[i - 1].kind));
		assert(f.session.state == OWNER_READ_POISONED && !report.request_retired);
		assert(!report.reads && !report.writes_attempted && f.triggers == 1);
		assert(f.session.last_cookie == 17 && f.session.next_cookie == 18);
		assert_sticky(&f); injections++;
	}
	fresh(&f, 17); successful_read(&f, &report);
	clear_trace(&f); f.retiring = 1; f.retirement_busy = 1; f.drop_at = admit_last;
	assert(owner_aproc_read_retire(&f.session, 2, &report) == OWNER_READ_LEASE_LOST);
	assert(f.session.state == OWNER_READ_POISONED && !report.request_retired);
	fresh(&f, 17); successful_read(&f, &report);
	clear_trace(&f); f.retiring = 1; f.retirement_busy = 10;
	assert(owner_aproc_read_retire(&f.session, 2, &report) == OWNER_READ_TIMEOUT);
	assert(f.session.state == OWNER_READ_POISONED && !report.request_retired);
	assert(!report.reads && !report.writes_attempted);
	groups++;
}

static void test_binding_and_exhaustion(void)
{
	struct fixture f;
	struct owner_aproc_read_session second = {0};
	struct owner_aproc_read_report report;
	unsigned int value = UNCHANGED;
	fresh(&f, 17);
	assert(owner_aproc_read_init(&second, &f.ops, &f.lease_token, 1) == OWNER_READ_OK);
	assert(f.count == 0);
	assert(owner_aproc_read_word(&second, TARGET, 1, 1, &value, &report) == OWNER_READ_LEASE_LOST);
	assert(second.state == OWNER_READ_POISONED && !f.frame && value == UNCHANGED);
	assert(f.session.state == OWNER_READ_READY && f.session.next_cookie == 17);
	clear_trace(&f); successful_read(&f, &report);
	fresh(&f, UINT_MAX); successful_read(&f, &report);
	assert(f.submitted_cookie == UINT_MAX && f.session.last_cookie == UINT_MAX);
	assert(f.session.next_cookie == 0 && f.session.state == OWNER_READ_REPLIED);
	clear_trace(&f); f.retiring = 1;
	assert(owner_aproc_read_retire(&f.session, 1, &report) == OWNER_READ_OK);
	assert(f.session.state == OWNER_READ_EXHAUSTED && report.request_retired);
	assert_sticky(&f);
	groups++;
}

static void test_reentry_at_each_callback(void)
{
	struct fixture trace, f;
	struct owner_aproc_read_report report;
	unsigned int i;
	fresh(&trace, 17); trace.admission_busy = 1; trace.mode = DELAYED;
	successful_read(&trace, &report);
	for (i = 1; i <= trace.count; i++) {
		fresh(&f, 17); f.admission_busy = 1; f.mode = DELAYED; f.reenter_at = i;
		successful_read(&f, &report);
		assert(f.reentries == 1 && f.triggers == 1);
		reentries++;
	}
	clear_trace(&trace); trace.retiring = 1; trace.retirement_busy = 1;
	assert(owner_aproc_read_retire(&trace.session, 2, &report) == OWNER_READ_OK);
	for (i = 1; i <= trace.count; i++) {
		fresh(&f, 17); successful_read(&f, &report);
		clear_trace(&f); f.retiring = 1; f.retirement_busy = 1; f.reenter_at = i;
		assert(owner_aproc_read_retire(&f.session, 2, &report) == OWNER_READ_OK);
		assert(f.reentries == 1 && f.session.state == OWNER_READ_READY);
		reentries++;
	}
	groups++;
}

int main(void)
{
	test_initialization_and_arguments();
	test_success_retirement_and_capture();
	test_preflight_and_collision();
	test_reply_failures_and_final_guard();
	test_each_read_boundary();
	test_retire_boundaries();
	test_binding_and_exhaustion();
	test_reentry_at_each_callback();
	test_poll_limits_and_preflight_final_guard();
	printf("owner APROC read: %u groups, %u callback fault injections, %u reentry boundaries passed (modeled backend only)\n",
		groups, injections, reentries);
	return 0;
}
