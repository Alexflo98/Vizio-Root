#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_clock_diag.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define CONTROL 0xd0c0u
#define COUNTER 0xd0ccu
#define START OWNER_CLOCK_DIAG_BUSY_BIT
#define RESET OWNER_CLOCK_DIAG_RESET_BIT
#define FAIL OWNER_CLOCK_DIAG_FAIL_BIT
#define CONFIG 0x77f03u
#define ALL_VALID 127u
struct event { char kind; unsigned int offset, value; };
static struct event events[4096], baseline[4096];
static unsigned int control, counter, pending, calls, writes, waits, counter_reads;
static unsigned int fail_at, change_at, change_mask, clear_on_delay, clear_on_start;
static unsigned int new_count, fresh_count, checks;
static int token, started, ignore_start, failure_w1c;
static struct owner_aproc_clock_diag result, sentinel;

static int operation(char kind, unsigned int offset, unsigned int value)
{
	assert(calls < sizeof(events) / sizeof(events[0]));
	assert(!memcmp(&result, &sentinel, sizeof(result)));
	events[calls].kind = kind;
	events[calls].offset = offset;
	events[calls].value = value;
	++calls;
	return calls == fail_at;
}

static int read_io(void *context, unsigned int offset, unsigned int *value)
{
	int fail;
	assert(context == &token && (offset == CONTROL || offset == COUNTER));
	fail = operation('r', offset, 0);
	if (offset == CONTROL) {
		if (started && (control & START)) {
			if (pending) --pending;
			else {
				control &= ~START;
				if (fresh_count) counter = new_count;
			}
		}
		if (calls == change_at) control ^= change_mask;
		*value = control;
	} else {
		++counter_reads;
		*value = counter;
	}
	events[calls - 1].value = *value;
	/* Failed callbacks can return arbitrary output; it must not become valid. */
	if (fail) *value = 0xdeadbeefu;
	return fail;
}

static int write_io(void *context, unsigned int offset, unsigned int value)
{
	int fail;
	assert(context == &token && offset == CONTROL);
	fail = operation('w', offset, value);
	++writes;
	control = value;
	if (failure_w1c && (value & FAIL)) control &= ~FAIL;
	if (value & START) {
		started = 1;
		control &= ~clear_on_start;
		if (ignore_start) control &= ~START;
	}
	return fail; /* The write takes effect even when the callback reports error. */
}

static int delay_io(void *context, unsigned int us)
{
	int fail;
	assert(context == &token && (us == 1 || us == 10 || us == 20));
	fail = operation('d', 0, us);
	++waits;
	if (us == 20) control &= ~clear_on_delay;
	return fail;
}

static const struct owner_aproc_register_io io = { &token, read_io, write_io };

static void reset_model(unsigned int initial, unsigned int busy_reads)
{
	control = initial;
	counter = 27648;
	pending = busy_reads;
	calls = writes = waits = counter_reads = 0;
	fail_at = change_at = change_mask = clear_on_delay = clear_on_start = 0;
	new_count = fresh_count = 0;
	started = ignore_start = failure_w1c = 0;
	memset(events, 0, sizeof(events));
	memset(&result, 0xa5, sizeof(result));
	sentinel = result;
}

static int measure(unsigned int source, unsigned int budget)
{
	int rc = owner_aproc_trace_audio_clock(&io, delay_io, source, budget, &result);
	++checks;
	return rc;
}

static unsigned int bits(unsigned int value)
{
	unsigned int n = 0;
	while (value) { n += value & 1u; value >>= 1; }
	return n;
}

static void check_attempts(void)
{
	unsigned int i, n = 0;
	assert(bits(result.write_attempt_mask) == writes);
	for (i = 0; i < calls; ++i) if (events[i].kind == 'w') {
		assert(result.write_attempt_mask & (1u << n));
		assert(result.writes[n].valid & OWNER_CLOCK_DIAG_WRITE_BEFORE);
		assert(result.writes[n].attempted == events[i].value);
		++n;
	}
}

static void check_complete(unsigned int source, unsigned int expected_count,
	unsigned int busy_reads)
{
	unsigned int i;
	assert(result.source == source && result.terminal_phase == OWNER_CLOCK_DIAG_DONE);
	assert(result.valid == ALL_VALID && result.write_attempt_mask == 31u);
	assert(result.polls == busy_reads + 1 && writes == 5 && counter_reads == 1);
	assert(result.observed == (OWNER_CLOCK_DIAG_BUSY_SEEN | OWNER_CLOCK_DIAG_IDLE_AFTER_BUSY));
	assert(result.counter == expected_count && !(result.after_count & START));
	assert((result.after_count & CONFIG) == source << 8);
	assert(result.first_poll == result.writes[4].after);
	assert(result.first_poll & START);
	assert(!(result.last_poll & START));
	for (i = 0; i < 5; ++i)
		assert(result.writes[i].valid == (OWNER_CLOCK_DIAG_WRITE_BEFORE | OWNER_CLOCK_DIAG_WRITE_AFTER));
	assert(!(result.writes[0].attempted & 0x70000u));
	assert(!(result.writes[1].attempted & 3u));
	assert((result.writes[2].attempted & 0x7f00u) == source << 8);
	assert(result.writes[3].attempted & RESET);
	assert(result.writes[4].attempted & START);
	check_attempts();
}

static void success_and_flag_models(unsigned int source)
{
	unsigned int mask, initial, i;
	for (initial = 0; initial < 2; ++initial) for (mask = 0; mask < 4; ++mask) {
		reset_model((initial ? FAIL : 0) | 0x1234567u, 2);
		/* Baseline may contain arbitrary unrelated and configured bits. */
		control &= ~(RESET | START);
		clear_on_delay = mask << 30;
		assert(measure(source, 3) == OWNER_CLOCK_DIAG_COMPLETE);
		check_complete(source, 27648, 2);
		assert((result.after_count & (RESET | FAIL)) ==
			(((initial ? FAIL : 0) | RESET) & ~clear_on_delay));
		assert(result.flags_seen == ((initial ? FAIL : 0) | RESET));
		assert(result.post_reset_wait == result.writes[4].before);
	}
	/* A modeled W1C bit clears on the first setup write, not on reset. */
	reset_model(FAIL | 0x200u, 1); failure_w1c = 1;
	assert(measure(source, 2) == OWNER_CLOCK_DIAG_COMPLETE);
	check_complete(source, 27648, 1);
	assert(result.writes[0].before & FAIL);
	assert(result.writes[0].attempted & FAIL);
	assert(!(result.writes[0].after & FAIL));
	assert((result.after_count & (FAIL | RESET)) == RESET);
	/* Clearing only on start is a different trace; no reset claim is derived. */
	reset_model(FAIL | 0x200u, 1); clear_on_start = FAIL | RESET;
	assert(measure(source, 2) == OWNER_CLOCK_DIAG_COMPLETE);
	check_complete(source, 27648, 1);
	assert(result.post_reset_wait & FAIL);
	assert(!(result.first_poll & (FAIL | RESET)));
	/* Different or equal fresh counts, zero, and all ones are raw observations. */
	for (i = 0; i < 4; ++i) {
		static const unsigned int counts[] = {27648u, 12583u, 0, ~0u};
		reset_model(0, 1); fresh_count = 1; new_count = counts[i];
		assert(measure(source, 2) == OWNER_CLOCK_DIAG_COMPLETE);
		check_complete(source, counts[i], 1);
	}
	/* A deliberately stale modeled counter also illustrates the physical limit. */
	reset_model(0, 1);
	assert(measure(source, 2) == OWNER_CLOCK_DIAG_COMPLETE);
	check_complete(source, 27648, 1);
}

static void failure_boundaries(unsigned int source)
{
	unsigned int i, n, j, last, attempted;
	reset_model(FAIL | 0x200u, 2);
	assert(measure(source, 3) == OWNER_CLOCK_DIAG_COMPLETE);
	n = calls; memcpy(baseline, events, sizeof(events));
	for (i = 1; i <= n; ++i) {
		reset_model(FAIL | 0x200u, 2); fail_at = i;
		assert(measure(source, 3) == (baseline[i - 1].kind == 'd' ?
			OWNER_CLOCK_DIAG_CANCELLED : OWNER_CLOCK_DIAG_IO));
		assert(calls == i);
		check_attempts();
		last = 0; attempted = 0;
		for (j = 0; j + 1 < i; ++j) {
			if (baseline[j].kind == 'r' && baseline[j].offset == CONTROL)
				last = baseline[j].value;
		}
		assert(result.last_control == last);
		assert((result.valid & OWNER_CLOCK_DIAG_LAST_CONTROL_VALID) == (i > 1 ? 1u : 0u));
		for (j = 0; j < i; ++j) if (baseline[j].kind == 'w') ++attempted;
		assert(bits(result.write_attempt_mask) == attempted);
		if (baseline[i - 1].kind == 'r' && baseline[i - 1].offset == COUNTER)
			assert(!(result.valid & OWNER_CLOCK_DIAG_COUNTER_VALID));
		if (baseline[i - 1].kind == 'w') {
			assert(!(result.writes[attempted - 1].valid & OWNER_CLOCK_DIAG_WRITE_AFTER));
			assert(control == baseline[i - 1].value); /* Write actually took effect. */
		}
	}
}

static void drift_and_busy(unsigned int source)
{
	unsigned int i, j, n, baseline_writes, prestart_end;
	static const unsigned int drift[] = {1u, 1u << 8, 1u << 16};
	reset_model(FAIL | 0x200u, 2);
	assert(measure(source, 3) == OWNER_CLOCK_DIAG_COMPLETE);
	n = calls; memcpy(baseline, events, sizeof(events));
	prestart_end = 0;
	for (i = 0; i < n; ++i)
		if (baseline[i].kind == 'w' && (baseline[i].value & START)) prestart_end = i;
	for (i = 2; i <= n; ++i) if (baseline[i - 1].kind == 'r' && baseline[i - 1].offset == CONTROL) {
		baseline_writes = 0;
		for (j = 0; j < i; ++j) if (baseline[j].kind == 'w') ++baseline_writes;
		for (j = 0; j < sizeof(drift) / sizeof(drift[0]); ++j) {
			reset_model(FAIL | 0x200u, 2); change_at = i; change_mask = drift[j];
			assert(measure(source, 3) == OWNER_CLOCK_DIAG_DRIFT);
			assert(calls == i && writes == baseline_writes);
			check_attempts();
		}
		/* Unspecified bits can change; subsequent writes preserve current values. */
		reset_model(FAIL | 0x200u, 2); change_at = i; change_mask = 1u << 20;
		assert(measure(source, 3) == OWNER_CLOCK_DIAG_COMPLETE);
		assert(result.after_count & (1u << 20));
		check_complete(source, 27648, 2);
		if (i <= prestart_end || i >= n - 2) {
			reset_model(FAIL | 0x200u, 2); change_at = i; change_mask = START;
			assert(measure(source, 3) == OWNER_CLOCK_DIAG_BUSY);
			assert(calls == i && writes == baseline_writes);
		}
	}
	/* A reset bit appearing before the reset write prevents a fresh reset edge. */
	for (i = 1; i <= 10; ++i) if (baseline[i - 1].kind == 'r') {
		reset_model(0x200u, 2); change_at = i; change_mask = RESET;
		assert(measure(source, 3) == OWNER_CLOCK_DIAG_RESET_SET);
		assert(calls == i && !(result.write_attempt_mask & (1u << 3)));
	}
}

static void rejection_and_bounds(unsigned int source)
{
	unsigned int i;
	for (i = 1; i <= 3; ++i) {
		reset_model((i & 1u ? START : 0) | (i & 2u ? RESET : 0) | FAIL, 1);
		assert(measure(source, 2) == (i & 1u ? OWNER_CLOCK_DIAG_BUSY : OWNER_CLOCK_DIAG_RESET_SET));
		assert(calls == 1 && !writes && !waits && !counter_reads);
		assert(result.writes[0].valid == OWNER_CLOCK_DIAG_WRITE_BEFORE);
	}
	for (i = 0; i < 2; ++i) {
		reset_model(FAIL | 0x200u, i); ignore_start = (int)i;
		assert(measure(source, 2) == OWNER_CLOCK_DIAG_UNOBSERVED);
		assert(writes == 5 && result.polls == 1 && waits == 1 && !counter_reads);
		assert(result.observed == 0 && !(result.valid & OWNER_CLOCK_DIAG_COUNTER_VALID));
	}
	for (i = 1; i <= 3; ++i) {
		unsigned int budget = i == 3 ? OWNER_CLOCK_DIAG_MAX_POLLS : i;
		reset_model(0, budget);
		assert(measure(source, budget) == OWNER_CLOCK_DIAG_TIMEOUT);
		assert(result.polls == budget && waits == budget && writes == 5 && !counter_reads);
		assert(result.observed == OWNER_CLOCK_DIAG_BUSY_SEEN);
	}
	reset_model(0, OWNER_CLOCK_DIAG_MAX_POLLS - 1);
	assert(measure(source, OWNER_CLOCK_DIAG_MAX_POLLS) == OWNER_CLOCK_DIAG_COMPLETE);
	check_complete(source, 27648, OWNER_CLOCK_DIAG_MAX_POLLS - 1);
}

int main(void)
{
	unsigned int source, i;
	for (source = 3; source <= 5; source += 2) {
		success_and_flag_models(source);
		failure_boundaries(source);
		drift_and_busy(source);
		rejection_and_bounds(source);
	}
	for (i = 0; i < 8; ++i) {
		struct owner_aproc_register_io bad = io;
		reset_model(0, 1);
		if (i == 1) bad.read = NULL;
		if (i == 2) bad.write = NULL;
		assert(owner_aproc_trace_audio_clock(i == 0 ? NULL : &bad,
			i == 3 ? NULL : delay_io, i == 4 ? 2 : 3,
			i == 5 ? 0 : i == 6 ? OWNER_CLOCK_DIAG_MAX_POLLS + 1 : 2,
			i == 7 ? NULL : &result) == OWNER_CLOCK_DIAG_INVALID);
		assert(!calls && !memcmp(&result, &sentinel, sizeof(result)));
		++checks;
	}
	printf("PASS: %u bounded factory clock diagnostic cases; modeled IO only\n", checks);
	return 0;
}
