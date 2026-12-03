#include "aproc_events.h"

static int valid(const struct owner_aproc_events *q)
{
	return q && (unsigned int)q->state <= OWNER_EVENTS_FAULTED &&
		q->head < OWNER_EVENTS_CAPACITY && q->count <= OWNER_EVENTS_CAPACITY;
}
static int latch(struct owner_aproc_events *q, unsigned int faults)
{
	q->faults |= faults;
	q->head = q->count = 0;
	q->state = OWNER_EVENTS_FAULTED;
	return OWNER_EVENTS_FAULT;
}
int owner_aproc_events_init(struct owner_aproc_events *q)
{
	struct owner_aproc_events empty = { 0 };
	if (!q) return OWNER_EVENTS_INVALID;
	*q = empty;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_arm(struct owner_aproc_events *q, unsigned int epoch)
{
	if (!valid(q) || !epoch) return OWNER_EVENTS_INVALID;
	if (q->state != OWNER_EVENTS_CLOSED) return OWNER_EVENTS_STATE;
	if (epoch <= q->epoch) return OWNER_EVENTS_EPOCH;
	q->epoch = epoch;
	q->head = q->count = q->faults = q->discarded_before_start = 0;
	q->state = OWNER_EVENTS_ARMED;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_begin(struct owner_aproc_events *q, unsigned int epoch)
{
	if (!valid(q) || !epoch) return OWNER_EVENTS_INVALID;
	if (epoch != q->epoch) return OWNER_EVENTS_EPOCH;
	if (q->state == OWNER_EVENTS_FAULTED) return OWNER_EVENTS_FAULT;
	if (q->state != OWNER_EVENTS_ARMED) return OWNER_EVENTS_STATE;
	q->state = OWNER_EVENTS_STARTING;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_finish(struct owner_aproc_events *q,
	unsigned int epoch, int release_result)
{
	if (!valid(q) || !epoch) return OWNER_EVENTS_INVALID;
	if (epoch != q->epoch) return OWNER_EVENTS_EPOCH;
	if (q->state != OWNER_EVENTS_STARTING && q->state != OWNER_EVENTS_FAULTED)
		return OWNER_EVENTS_STATE;
	if (release_result) return latch(q, OWNER_EVENTS_RELEASE_FAILED);
	if (q->state == OWNER_EVENTS_FAULTED) return OWNER_EVENTS_FAULT;
	q->state = OWNER_EVENTS_LIVE;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_push(struct owner_aproc_events *q,
	const struct owner_aproc_boot_event *event)
{
	unsigned int tail;
	if (!valid(q) || !event || !event->epoch) return OWNER_EVENTS_INVALID;
	if (event->epoch != q->epoch) return OWNER_EVENTS_IGNORED;
	if (q->state == OWNER_EVENTS_FAULTED) return OWNER_EVENTS_FAULT;
	if (q->state == OWNER_EVENTS_CLOSED) return OWNER_EVENTS_STATE;
	if (q->state == OWNER_EVENTS_ARMED) {
		if (q->discarded_before_start != ~0u) ++q->discarded_before_start;
		return OWNER_EVENTS_IGNORED;
	}
	if (q->count == OWNER_EVENTS_CAPACITY) return latch(q, OWNER_EVENTS_OVERFLOW);
	tail = q->head + q->count;
	if (tail >= OWNER_EVENTS_CAPACITY) tail -= OWNER_EVENTS_CAPACITY;
	q->events[tail] = *event;
	++q->count;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_next(struct owner_aproc_events *q,
	struct owner_aproc_boot_event *event)
{
	if (!valid(q) || !event) return OWNER_EVENTS_INVALID;
	if (q->state == OWNER_EVENTS_FAULTED) return OWNER_EVENTS_FAULT;
	if (q->state != OWNER_EVENTS_LIVE) return OWNER_EVENTS_STATE;
	if (!q->count) return 0;
	*event = q->events[q->head];
	if (++q->head == OWNER_EVENTS_CAPACITY) q->head = 0;
	--q->count;
	return 1;
}
int owner_aproc_events_fail(struct owner_aproc_events *q,
	unsigned int epoch, unsigned int faults)
{
	if (!valid(q) || !epoch || !faults || (faults & ~15u)) return OWNER_EVENTS_INVALID;
	if (epoch != q->epoch) return OWNER_EVENTS_EPOCH;
	if (q->state == OWNER_EVENTS_CLOSED) return OWNER_EVENTS_STATE;
	return latch(q, faults);
}
int owner_aproc_events_close(struct owner_aproc_events *q)
{
	if (!valid(q)) return OWNER_EVENTS_INVALID;
	q->head = q->count = 0;
	q->state = OWNER_EVENTS_CLOSED;
	return OWNER_EVENTS_OK;
}
int owner_aproc_events_capture_irq0(struct owner_aproc_events *q,
	unsigned int epoch, const struct owner_aproc_register_io *io)
{
	struct owner_aproc_boot_event event;
	if (!valid(q) || !epoch || !io || !io->read || !io->write)
		return OWNER_EVENTS_INVALID;
	if (epoch != q->epoch) return OWNER_EVENTS_IGNORED;
	if (q->state == OWNER_EVENTS_FAULTED) return OWNER_EVENTS_FAULT;
	if (q->state == OWNER_EVENTS_CLOSED) return OWNER_EVENTS_STATE;
	if (owner_aproc_capture_irq0(io, epoch, &event))
		return latch(q, OWNER_EVENTS_CAPTURE_FAILED);
	return owner_aproc_events_push(q, &event);
}
