/* SPDX-License-Identifier: MIT */
#include "aproc_read.h"

typedef char owner_read_word_is_32_bits[sizeof(unsigned int) == 4 ? 1 : -1];

static int ops_valid(const struct owner_aproc_read_ops *o)
{
	return o && o->guard && o->verify_image && o->allow_target && o->admit &&
		o->read && o->write && o->barrier && o->wait;
}

int owner_aproc_read_init(struct owner_aproc_read_session *s,
	const struct owner_aproc_read_ops *o, const void *lease, unsigned int first)
{
	if (!s || !ops_valid(o) || !lease || !first || s->state || s->next_cookie ||
	    s->last_cookie || s->lease || s->ops.context || s->ops.guard ||
	    s->ops.verify_image || s->ops.allow_target || s->ops.admit ||
	    s->ops.read || s->ops.write || s->ops.barrier || s->ops.wait)
		return OWNER_READ_INVALID;
	s->ops = *o;
	s->lease = lease;
	s->next_cookie = first;
	s->state = OWNER_READ_READY;
	return OWNER_READ_OK;
}

static int guard(struct owner_aproc_read_session *s, struct owner_aproc_read_report *r)
{
	r->operation = OWNER_READ_OP_GUARD;
	++r->guard_checks;
	r->callback_result = s->ops.guard(s->ops.context, s->lease, s);
	return r->callback_result ? OWNER_READ_LEASE_LOST : OWNER_READ_OK;
}

static int bind(struct owner_aproc_read_session *s, struct owner_aproc_read_report *r)
{
	int rc = guard(s, r);
	if (rc) return rc;
	r->operation = OWNER_READ_OP_IMAGE;
	r->callback_result = s->ops.verify_image(s->ops.context, s->lease,
		OWNER_READ_V1_IMAGE_SHA256);
	return r->callback_result ? OWNER_READ_IMAGE_MISMATCH : OWNER_READ_OK;
}

static int read_word(struct owner_aproc_read_session *s,
	struct owner_aproc_read_report *r, unsigned int offset, unsigned int *value)
{
	unsigned int candidate;
	int rc = guard(s, r);
	if (rc) return rc;
	r->operation = OWNER_READ_OP_READ;
	r->last_offset = offset;
	++r->reads;
	r->callback_result = s->ops.read(s->ops.context, offset, &candidate);
	if (r->callback_result) return OWNER_READ_IO_ERROR;
	*value = candidate;
	return OWNER_READ_OK;
}

static int write_word(struct owner_aproc_read_session *s,
	struct owner_aproc_read_report *r, unsigned int offset, unsigned int value)
{
	int rc = guard(s, r);
	if (rc) return rc;
	r->operation = OWNER_READ_OP_WRITE;
	r->last_offset = offset;
	++r->writes_attempted;
	if (offset == OWNER_READ_TRIGGER) r->trigger_attempted = 1;
	r->callback_result = s->ops.write(s->ops.context, offset, value);
	return r->callback_result ? OWNER_READ_IO_ERROR : OWNER_READ_OK;
}

static int barrier(struct owner_aproc_read_session *s, struct owner_aproc_read_report *r)
{
	int rc = guard(s, r);
	if (rc) return rc;
	r->operation = OWNER_READ_OP_BARRIER;
	++r->barriers_attempted;
	r->callback_result = s->ops.barrier(s->ops.context);
	return r->callback_result ? OWNER_READ_IO_ERROR : OWNER_READ_OK;
}

static int wait_once(struct owner_aproc_read_session *s, struct owner_aproc_read_report *r)
{
	int rc = guard(s, r);
	if (rc) return rc;
	r->operation = OWNER_READ_OP_WAIT;
	++r->waits;
	r->callback_result = s->ops.wait(s->ops.context);
	return r->callback_result ? OWNER_READ_CANCELLED : OWNER_READ_OK;
}

static int admission(struct owner_aproc_read_session *s,
	struct owner_aproc_read_report *r, unsigned int polls)
{
	unsigned int i;
	int rc;
	for (i = 0; i < polls; ++i) {
		rc = guard(s, r);
		if (rc) return rc;
		r->operation = OWNER_READ_OP_ADMIT;
		++r->admission_polls;
		r->callback_result = s->ops.admit(s->ops.context, s->lease);
		if (!r->callback_result) return OWNER_READ_OK;
		if (r->callback_result != 1) return OWNER_READ_IO_ERROR;
		if (i+1 < polls) {
			rc = wait_once(s, r);
			if (rc) return rc;
		}
	}
	return OWNER_READ_BUSY;
}

static int finish(struct owner_aproc_read_session *s,
	struct owner_aproc_read_report *r, struct owner_aproc_read_report *out,
	int rc, unsigned int state)
{
	s->state = state;
	*out = *r;
	return rc;
}

static int ready_without_submission(struct owner_aproc_read_session *s,
	struct owner_aproc_read_report *r, struct owner_aproc_read_report *out, int cause)
{
	int rc = guard(s, r);
	return finish(s, r, out, rc ? rc : cause,
		rc ? OWNER_READ_POISONED : OWNER_READ_READY);
}

int owner_aproc_read_word(struct owner_aproc_read_session *s,
	unsigned int address, unsigned int admission_polls, unsigned int reply_polls,
	unsigned int *value, struct owner_aproc_read_report *report)
{
	struct owner_aproc_read_report r = {0};
	unsigned int before, after, candidate, i;
	int rc;
	if (!s || !value || !report || (address & 3u) ||
	    !admission_polls || admission_polls > OWNER_READ_MAX_POLLS ||
	    !reply_polls || reply_polls > OWNER_READ_MAX_POLLS)
		return OWNER_READ_INVALID;
	if (s->state != OWNER_READ_READY || !s->next_cookie || !s->lease || !ops_valid(&s->ops))
		return OWNER_READ_BAD_STATE;
	r.phase = OWNER_READ_BIND;
	r.cookie = s->next_cookie;
	s->state = OWNER_READ_ACTIVE;
	rc = bind(s, &r);
	if (rc) goto poison;
	r.phase = OWNER_READ_TARGET;
	rc = guard(s, &r);
	if (rc) goto poison;
	r.operation = OWNER_READ_OP_TARGET;
	r.callback_result = s->ops.allow_target(s->ops.context, s->lease, address);
	if (r.callback_result == 1)
		return ready_without_submission(s, &r, report, OWNER_READ_TARGET_DENIED);
	if (r.callback_result) { rc = OWNER_READ_IO_ERROR; goto poison; }
	r.phase = OWNER_READ_ADMISSION;
	rc = admission(s, &r, admission_polls);
	if (rc == OWNER_READ_BUSY || rc == OWNER_READ_CANCELLED)
		return ready_without_submission(s, &r, report, rc);
	if (rc) goto poison;
	r.phase = OWNER_READ_BASELINE;
	rc = read_word(s, &r, OWNER_READ_REPLY_COOKIE, &before);
	if (rc) goto poison;
	r.baseline_cookie = before;
	r.baseline_valid = 1;
	if (before == r.cookie) { rc = OWNER_READ_STALE_COOKIE; goto poison; }
	/* Consume identity before any potentially effective frame mutation. */
	s->last_cookie = r.cookie;
	s->next_cookie = r.cookie == ~0u ? 0u : r.cookie+1u;
	r.phase = OWNER_READ_FRAME;
	rc = write_word(s, &r, OWNER_READ_COMMAND, 0x101u);
	if (rc) goto poison;
	rc = write_word(s, &r, OWNER_READ_ADDRESS, address);
	if (rc) goto poison;
	rc = write_word(s, &r, OWNER_READ_COOKIE_ARGUMENT, r.cookie);
	if (rc) goto poison;
	rc = barrier(s, &r);
	if (rc) goto poison;
	r.phase = OWNER_READ_POST;
	rc = write_word(s, &r, OWNER_READ_TRIGGER, 1u);
	if (rc) goto poison;
	r.phase = OWNER_READ_RESPONSE;
	for (i = 0; i < reply_polls; ++i) {
		++r.reply_polls;
		rc = read_word(s, &r, OWNER_READ_REPLY_COOKIE, &before);
		if (rc) goto poison;
		r.cookie_before = before;
		r.cookie_before_valid = 1;
		if (before == r.cookie) {
			rc = barrier(s, &r);
			if (rc) goto poison;
			rc = read_word(s, &r, OWNER_READ_REPLY_DATA, &candidate);
			if (rc) goto poison;
			r.sample_value = candidate;
			r.sample_valid = 1;
			rc = barrier(s, &r);
			if (rc) goto poison;
			rc = read_word(s, &r, OWNER_READ_REPLY_COOKIE, &after);
			if (rc) goto poison;
			r.cookie_after = after;
			r.cookie_after_valid = 1;
			if (after != r.cookie) { rc = OWNER_READ_PROTOCOL_ERROR; goto poison; }
			rc = guard(s, &r);
			if (rc) goto poison;
			r.reply_valid = 1;
			r.phase = OWNER_READ_DONE;
			*value = candidate;
			return finish(s, &r, report, OWNER_READ_OK, OWNER_READ_REPLIED);
		}
		if (before && before != r.baseline_cookie) {
			rc = OWNER_READ_PROTOCOL_ERROR;
			goto poison;
		}
		if (i+1 < reply_polls) {
			rc = wait_once(s, &r);
			if (rc) goto poison;
		}
	}
	rc = OWNER_READ_TIMEOUT;
poison:
	return finish(s, &r, report, rc, OWNER_READ_POISONED);
}

int owner_aproc_read_retire(struct owner_aproc_read_session *s,
	unsigned int polls, struct owner_aproc_read_report *report)
{
	struct owner_aproc_read_report r = {0};
	int rc;
	if (!s || !report || !polls || polls > OWNER_READ_MAX_POLLS)
		return OWNER_READ_INVALID;
	if (s->state != OWNER_READ_REPLIED || !s->last_cookie || !s->lease || !ops_valid(&s->ops))
		return OWNER_READ_BAD_STATE;
	s->state = OWNER_READ_ACTIVE;
	r.phase = OWNER_READ_BIND;
	r.cookie = s->last_cookie;
	rc = bind(s, &r);
	if (rc) goto poison;
	r.phase = OWNER_READ_RETIRE;
	rc = admission(s, &r, polls);
	if (rc == OWNER_READ_BUSY) rc = OWNER_READ_TIMEOUT;
	if (rc) goto poison;
	rc = guard(s, &r);
	if (rc) goto poison;
	r.request_retired = 1;
	r.phase = OWNER_READ_DONE;
	return finish(s, &r, report, OWNER_READ_OK,
		s->next_cookie ? OWNER_READ_READY : OWNER_READ_EXHAUSTED);
poison:
	return finish(s, &r, report, rc, OWNER_READ_POISONED);
}
