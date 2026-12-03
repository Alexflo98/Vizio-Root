#include "aproc_lane_stop.h"

static int guarded(const struct owner_aproc_lane_stop_ops *ops,
	struct owner_aproc_lane_stop_report *r)
{
	r->callback_result = ops->guard(ops->context);
	return r->callback_result ? OWNER_LANE_GUARD : OWNER_LANE_REQUESTS_CLEAR;
}

static int read_word(const struct owner_aproc_lane_stop_ops *ops,
	struct owner_aproc_lane_stop_report *r, unsigned int address,
	unsigned int *value)
{
	int rc = guarded(ops, r);
	if (rc) return rc;
	r->last_address = address;
	++r->reads_attempted;
	r->callback_result = ops->read(ops->context, address, value);
	return r->callback_result ? OWNER_LANE_IO : OWNER_LANE_REQUESTS_CLEAR;
}

static int write_word(const struct owner_aproc_lane_stop_ops *ops,
	struct owner_aproc_lane_stop_report *r, unsigned int address,
	unsigned int value)
{
	int rc = guarded(ops, r);
	if (rc) return rc;
	r->last_address = address;
	++r->writes_attempted;
	r->callback_result = ops->write(ops->context, address, value);
	if (r->callback_result) {
		r->write_failed = 1;
		return OWNER_LANE_IO;
	}
	++r->writes_accepted;
	return OWNER_LANE_REQUESTS_CLEAR;
}

static int masks(const struct owner_aproc_lane_stop_ops *ops,
	struct owner_aproc_lane_stop_report *r, unsigned int bank)
{
	static const unsigned int irq_bits[] = { 0x800u, 0x2000u, 0x4000u };
	struct owner_aproc_lane_bank_report *b = &r->bank[bank];
	unsigned int value;
	int rc;
	r->phase = OWNER_LANE_MASK_IRQ;
	rc = read_word(ops, r, 0xf0008034u, &value);
	if (rc) return rc;
	b->irq_before = value;
	b->masks_read |= OWNER_LANE_MASK_IRQ_BIT;
	rc = write_word(ops, r, 0xf0008034u, value & ~irq_bits[bank]);
	if (rc) return rc;
	b->masks_written |= OWNER_LANE_MASK_IRQ_BIT;
	r->phase = OWNER_LANE_MASK_LOCAL;
	rc = read_word(ops, r, 0xf0000000u, &value);
	if (rc) return rc;
	b->local_before = value;
	b->masks_read |= OWNER_LANE_MASK_LOCAL_BIT;
	rc = write_word(ops, r, 0xf0000000u, (value & 0xffu) & ~(0x20u << bank));
	if (rc) return rc;
	b->masks_written |= OWNER_LANE_MASK_LOCAL_BIT;
	return OWNER_LANE_REQUESTS_CLEAR;
}

static int lane(const struct owner_aproc_lane_stop_ops *ops,
	struct owner_aproc_lane_stop_report *r, unsigned int bank, unsigned int n)
{
	struct owner_aproc_lane_report *l = &r->bank[bank].lane[n];
	unsigned int address = 0xf0000c00u + bank * 0x200u + (n < 4 ? 0u : 12u);
	unsigned int shift = n < 4 ? n : n - 4;
	unsigned int enable = 1u << (12u + shift), request = 1u << (20u + shift);
	unsigned int value, poll;
	int rc;
	r->phase = OWNER_LANE_REQUEST;
	rc = read_word(ops, r, address, &value);
	if (rc) return rc;
	l->initial_control = value;
	l->valid |= OWNER_LANE_INITIAL_VALID;
	rc = write_word(ops, r, address, (((value >> 8) & ~enable) | request) << 8);
	if (rc) return rc;
	r->phase = OWNER_LANE_STATUS;
	rc = read_word(ops, r, address, &value);
	if (rc) return rc;
	l->status_control = value;
	l->valid |= OWNER_LANE_STATUS_VALID;
	if (!(value & 0x20000u)) {
		l->path = OWNER_LANE_CLEAR_SOFTWARE;
		r->phase = OWNER_LANE_SOFTWARE_CLEAR;
		rc = read_word(ops, r, address, &value);
		if (rc) return rc;
		l->software_control = value;
		l->valid |= OWNER_LANE_SOFTWARE_VALID;
		rc = write_word(ops, r, address, ((value >> 8) & ~request) << 8);
		if (rc) return rc;
	} else {
		l->path = OWNER_LANE_CLEAR_EXTERNAL;
	}
	r->phase = OWNER_LANE_POLL;
	for (poll = 0; poll < r->max_polls_per_lane; ++poll) {
		/* Count an IO attempt, not a guard refusal. */
		unsigned int before = r->reads_attempted;
		rc = read_word(ops, r, address, &value);
		l->polls_attempted += r->reads_attempted - before;
		if (rc) return rc;
		l->poll_control = value;
		l->valid |= OWNER_LANE_POLL_VALID;
		if (!(value & (request << 8))) {
			l->completed = 1;
			++r->lanes_completed;
			return OWNER_LANE_REQUESTS_CLEAR;
		}
	}
	return OWNER_LANE_TIMEOUT;
}

int owner_aproc_stop_lane_requests(const struct owner_aproc_lane_stop_ops *ops,
	unsigned int max_polls_per_lane, struct owner_aproc_lane_stop_report *report)
{
	struct owner_aproc_lane_stop_report r = { 0 };
	unsigned int bank, n;
	int rc;
	if (!ops || !ops->read || !ops->write || !ops->guard || !report ||
	    !max_polls_per_lane || max_polls_per_lane > OWNER_APROC_LANE_MAX_POLLS)
		return OWNER_LANE_INVALID;
	r.max_polls_per_lane = max_polls_per_lane;
	for (bank = 0; bank < OWNER_APROC_LANE_BANKS; ++bank) {
		r.current_bank = bank;
		r.current_lane = OWNER_APROC_LANES_PER_BANK;
		rc = masks(ops, &r, bank);
		if (rc) goto done;
		for (n = 0; n < OWNER_APROC_LANES_PER_BANK; ++n) {
			r.current_lane = n;
			rc = lane(ops, &r, bank, n);
			if (rc) goto done;
		}
	}
	r.current_bank = OWNER_APROC_LANE_BANKS;
	r.current_lane = OWNER_APROC_LANES_PER_BANK;
	r.phase = OWNER_LANE_FINAL_GUARD;
	rc = guarded(ops, &r);
	if (!rc) r.phase = OWNER_LANE_DONE;
done:
	*report = r;
	return rc;
}
