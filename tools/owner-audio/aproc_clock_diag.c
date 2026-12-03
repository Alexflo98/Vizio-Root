#include "aproc_clock_diag.h"

#define DIAG_CONTROL 0xd0c0u
#define DIAG_COUNTER 0xd0ccu
#define DIAG_FLAGS (OWNER_CLOCK_DIAG_FAIL_BIT | OWNER_CLOCK_DIAG_RESET_BIT)
#define DIAG_STABLE 0x77f03u

static int read_control(const struct owner_aproc_register_io *io,
	struct owner_aproc_clock_diag *trace, unsigned int *value)
{
	unsigned int raw;
	if (io->read(io->context, DIAG_CONTROL, &raw))
		return OWNER_CLOCK_DIAG_IO;
	*value = raw;
	trace->last_control = raw;
	trace->flags_seen |= raw & DIAG_FLAGS;
	trace->valid |= OWNER_CLOCK_DIAG_LAST_CONTROL_VALID;
	return OWNER_CLOCK_DIAG_COMPLETE;
}

static int check_control(unsigned int raw, unsigned int expected,
	int allow_busy, int allow_reset)
{
	if (!allow_busy && (raw & OWNER_CLOCK_DIAG_BUSY_BIT))
		return OWNER_CLOCK_DIAG_BUSY;
	if (!allow_reset && (raw & OWNER_CLOCK_DIAG_RESET_BIT))
		return OWNER_CLOCK_DIAG_RESET_SET;
	if ((raw & DIAG_STABLE) != expected)
		return OWNER_CLOCK_DIAG_DRIFT;
	return OWNER_CLOCK_DIAG_COMPLETE;
}

int owner_aproc_trace_audio_clock(const struct owner_aproc_register_io *io,
	int (*delay_us)(void *context, unsigned int us), unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_diag *report)
{
	struct owner_aproc_clock_diag trace = {0};
	static const unsigned int masks[4] = {0x70000u, 3u, 0x7f00u,
		OWNER_CLOCK_DIAG_RESET_BIT};
	unsigned int value, expected = 0, i;
	int rc;
	if (!io || !io->read || !io->write || !delay_us || !report ||
	    (source != 3u && source != 5u) || !max_polls ||
	    max_polls > OWNER_CLOCK_DIAG_MAX_POLLS)
		return OWNER_CLOCK_DIAG_INVALID;
	trace.source = source;
	for (i = 0; i < 4; ++i) {
		struct owner_aproc_clock_diag_write *step = &trace.writes[i];
		unsigned int set = i == 2 ? source << 8 : i == 3 ?
			OWNER_CLOCK_DIAG_RESET_BIT : 0;
		trace.terminal_phase = OWNER_CLOCK_DIAG_DIVIDER + i;
		rc = read_control(io, &trace, &step->before);
		if (rc) goto done;
		step->valid |= OWNER_CLOCK_DIAG_WRITE_BEFORE;
		if (!i) expected = step->before & DIAG_STABLE;
		rc = check_control(step->before, expected, 0, 0);
		if (rc) goto done;
		step->attempted = (step->before & ~masks[i]) | set;
		trace.write_attempt_mask |= 1u << i;
		if (io->write(io->context, DIAG_CONTROL, step->attempted)) {
			rc = OWNER_CLOCK_DIAG_IO;
			goto done;
		}
		expected = step->attempted & DIAG_STABLE;
		rc = read_control(io, &trace, &step->after);
		if (rc) goto done;
		step->valid |= OWNER_CLOCK_DIAG_WRITE_AFTER;
		rc = check_control(step->after, expected, 0, i == 3);
		if (rc) goto done;
	}
	trace.terminal_phase = OWNER_CLOCK_DIAG_RESET_WAIT;
	if (delay_us(io->context, 20)) {
		rc = OWNER_CLOCK_DIAG_CANCELLED;
		goto done;
	}
	rc = read_control(io, &trace, &trace.post_reset_wait);
	if (rc) goto done;
	trace.valid |= OWNER_CLOCK_DIAG_POST_RESET_VALID;
	rc = check_control(trace.post_reset_wait, expected, 0, 1);
	if (rc) goto done;
	trace.terminal_phase = OWNER_CLOCK_DIAG_START;
	rc = read_control(io, &trace, &trace.writes[4].before);
	if (rc) goto done;
	trace.writes[4].valid |= OWNER_CLOCK_DIAG_WRITE_BEFORE;
	rc = check_control(trace.writes[4].before, expected, 0, 1);
	if (rc) goto done;
	trace.writes[4].attempted = trace.writes[4].before |
		OWNER_CLOCK_DIAG_BUSY_BIT;
	trace.write_attempt_mask |= 1u << 4;
	if (io->write(io->context, DIAG_CONTROL, trace.writes[4].attempted)) {
		rc = OWNER_CLOCK_DIAG_IO;
		goto done;
	}
	trace.terminal_phase = OWNER_CLOCK_DIAG_POLL;
	for (i = 0; i < max_polls; ++i) {
		++trace.polls;
		rc = read_control(io, &trace, &value);
		if (rc) goto done;
		if (!i) {
			trace.writes[4].after = value;
			trace.writes[4].valid |= OWNER_CLOCK_DIAG_WRITE_AFTER;
			trace.first_poll = value;
			trace.valid |= OWNER_CLOCK_DIAG_FIRST_POLL_VALID;
		}
		trace.last_poll = value;
		trace.valid |= OWNER_CLOCK_DIAG_LAST_POLL_VALID;
		rc = check_control(value, expected, 1, 1);
		if (rc) goto done;
		if (!(value & OWNER_CLOCK_DIAG_BUSY_BIT)) {
			if (!(trace.observed & OWNER_CLOCK_DIAG_BUSY_SEEN)) {
				rc = OWNER_CLOCK_DIAG_UNOBSERVED;
				goto done;
			}
			trace.observed |= OWNER_CLOCK_DIAG_IDLE_AFTER_BUSY;
			break;
		}
		trace.observed |= OWNER_CLOCK_DIAG_BUSY_SEEN;
		if (i + 1 < max_polls && delay_us(io->context, 1)) {
			rc = OWNER_CLOCK_DIAG_CANCELLED;
			goto done;
		}
	}
	if (i == max_polls) {
		rc = OWNER_CLOCK_DIAG_TIMEOUT;
		goto done;
	}
	trace.terminal_phase = OWNER_CLOCK_DIAG_SETTLE;
	if (delay_us(io->context, 10)) {
		rc = OWNER_CLOCK_DIAG_CANCELLED;
		goto done;
	}
	trace.terminal_phase = OWNER_CLOCK_DIAG_BEFORE_COUNT;
	rc = read_control(io, &trace, &trace.before_count);
	if (rc) goto done;
	trace.valid |= OWNER_CLOCK_DIAG_BEFORE_COUNT_VALID;
	rc = check_control(trace.before_count, expected, 0, 1);
	if (rc) goto done;
	trace.terminal_phase = OWNER_CLOCK_DIAG_COUNT;
	if (io->read(io->context, DIAG_COUNTER, &value)) {
		rc = OWNER_CLOCK_DIAG_IO;
		goto done;
	}
	trace.counter = value;
	trace.valid |= OWNER_CLOCK_DIAG_COUNTER_VALID;
	trace.terminal_phase = OWNER_CLOCK_DIAG_AFTER_COUNT;
	rc = read_control(io, &trace, &trace.after_count);
	if (rc) goto done;
	trace.valid |= OWNER_CLOCK_DIAG_AFTER_COUNT_VALID;
	rc = check_control(trace.after_count, expected, 0, 1);
	if (!rc) trace.terminal_phase = OWNER_CLOCK_DIAG_DONE;
done:
	*report = trace;
	return rc;
}
