#include "aproc_mute.h"

#define PDWNC_OUTPUT 0x28640u
#define PDWNC_DIRECTION 0x2864cu
#define PDWNC_INPUT 0x28658u

static int update(const struct owner_aproc_register_io *io,
	unsigned int offset, unsigned int mask, unsigned int wanted)
{
	unsigned int value;
	if (io->read(io->context, offset, &value) ||
	    io->write(io->context, offset, (value & ~mask) | wanted) ||
	    io->read(io->context, offset, &value))
		return OWNER_MUTE_IO;
	return (value & mask) == wanted ? OWNER_MUTE_OK : OWNER_MUTE_MISMATCH;
}

static void sample(const struct owner_aproc_register_io *io,
	struct owner_aproc_mute_pin_report *r, unsigned int offset,
	unsigned int shift, unsigned int mask, unsigned int expected,
	unsigned int flag, unsigned int *field)
{
	unsigned int value;
	if (!io->read(io->context, offset, &value)) {
		*field = (value >> shift) & mask;
		r->valid |= flag;
		if (*field != expected)
			r->mismatched |= flag;
	}
}

static void pin(const struct owner_aproc_register_io *io,
	unsigned int bit, unsigned int level, unsigned int route_offset,
	unsigned int route_shift, struct owner_aproc_mute_pin_report *r)
{
	unsigned int mask = 1u << bit;
	r->phase = OWNER_MUTE_OUTPUT;
	r->drive_result = update(io, PDWNC_OUTPUT, mask, level << bit);
	if (!r->drive_result) {
		r->phase = OWNER_MUTE_DIRECTION;
		r->drive_result = update(io, PDWNC_DIRECTION, mask, mask);
	}
	if (!r->drive_result) {
		r->phase = OWNER_MUTE_ROUTE;
		r->drive_result = update(io, route_offset, 7u << route_shift, 0);
	}
	if (!r->drive_result)
		r->phase = OWNER_MUTE_CHECKED;
	sample(io, r, route_offset, route_shift, 7, 0,
		OWNER_MUTE_ROUTE_VALID, &r->route);
	sample(io, r, PDWNC_DIRECTION, bit, 1, 1,
		OWNER_MUTE_DIRECTION_VALID, &r->direction);
	sample(io, r, PDWNC_OUTPUT, bit, 1, level,
		OWNER_MUTE_OUTPUT_VALID, &r->output);
	sample(io, r, PDWNC_INPUT, bit, 1, level,
		OWNER_MUTE_INPUT_VALID, &r->input);
}

int owner_aproc_assert_mute(const struct owner_aproc_register_io *io,
	struct owner_aproc_mute_report *report)
{
	struct owner_aproc_mute_report r = { { 0 }, { 0 } };
	if (!io || !io->read || !io->write || !report)
		return OWNER_MUTE_INVALID;
	pin(io, 5, 0, 0x28684, 15, &r.amplifier);
	pin(io, 11, 1, 0x28688, 6, &r.codec);
	*report = r;
	if (r.amplifier.drive_result == OWNER_MUTE_IO ||
	    r.codec.drive_result == OWNER_MUTE_IO ||
	    r.amplifier.valid != 15 || r.codec.valid != 15)
		return OWNER_MUTE_IO;
	if (r.amplifier.drive_result || r.codec.drive_result ||
	    r.amplifier.mismatched || r.codec.mismatched)
		return OWNER_MUTE_MISMATCH;
	return OWNER_MUTE_OK;
}
