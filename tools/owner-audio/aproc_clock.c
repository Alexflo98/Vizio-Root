#include "aproc_clock.h"

#define METER_CONTROL 0xd0c0u
#define METER_COUNTER 0xd0ccu
#define METER_START 0x8000u
#define METER_FIELDS 0x7ff03u
#define METER_FAILED 0x80000000u
#define METER_RESET 0x40000000u

static int control_status(unsigned int value)
{
	if (value & METER_FAILED) return OWNER_CLOCK_FAILED;
	if (value & METER_RESET) return OWNER_CLOCK_RESET_SET;
	return OWNER_CLOCK_OK;
}

static int configure(const struct owner_aproc_register_io *io,
	unsigned int mask, unsigned int value)
{
	unsigned int before, after, written;
	int rc;
	if (io->read(io->context, METER_CONTROL, &before)) return OWNER_CLOCK_IO;
	rc = control_status(before);
	if (rc) return rc;
	if (before & METER_START) return OWNER_CLOCK_BUSY;
	written = (before & ~mask) | value;
	if (io->write(io->context, METER_CONTROL, written) ||
	    io->read(io->context, METER_CONTROL, &after)) return OWNER_CLOCK_IO;
	rc = control_status(after);
	if (rc) return rc;
	return (after & METER_FIELDS) == (written & METER_FIELDS) ?
		OWNER_CLOCK_OK : OWNER_CLOCK_MISMATCH;
}

static int sample_control(const struct owner_aproc_register_io *io,
	unsigned int expected, unsigned int *busy)
{
	unsigned int value;
	int rc;
	if (io->read(io->context, METER_CONTROL, &value)) return OWNER_CLOCK_IO;
	rc = control_status(value);
	if (rc) return rc;
	if ((value & (METER_FIELDS & ~METER_START)) != expected)
		return OWNER_CLOCK_MISMATCH;
	*busy = value & METER_START;
	return OWNER_CLOCK_OK;
}

int owner_aproc_measure_audio_clock(const struct owner_aproc_register_io *io,
	int (*delay_us)(void *context, unsigned int us), unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_sample *result)
{
	struct owner_aproc_clock_sample sample;
	unsigned int value, busy, i, observed = 0, expected = source << 8;
	unsigned long long khz, hz;
	int rc;
	if (!io || !io->read || !io->write || !delay_us || !result ||
	    (source != OWNER_APROC_CLOCK_APLL1 && source != OWNER_APROC_CLOCK_APLL2) ||
	    !max_polls || max_polls > OWNER_APROC_CLOCK_MAX_POLLS)
		return OWNER_CLOCK_INVALID;
	rc = configure(io, 0x7f00u, 0);
	if (!rc) rc = configure(io, 3, 0);
	if (!rc) rc = configure(io, 0x70000u, 0);
	if (!rc) rc = configure(io, 0x7f00u, expected);
	if (rc) return rc;
	if (io->read(io->context, METER_CONTROL, &value)) return OWNER_CLOCK_IO;
	rc = control_status(value);
	if (rc) return rc;
	if (value & METER_START) return OWNER_CLOCK_BUSY;
	if ((value & METER_FIELDS) != expected) return OWNER_CLOCK_MISMATCH;
	if (io->write(io->context, METER_CONTROL, value | METER_START))
		return OWNER_CLOCK_IO;
	for (i = 0; i < max_polls; ++i) {
		rc = sample_control(io, expected, &busy);
		if (rc) return rc;
		if (!busy) {
			if (!observed) return OWNER_CLOCK_UNOBSERVED;
			break;
		}
		observed = 1;
		if (i + 1 < max_polls && delay_us(io->context, 1))
			return OWNER_CLOCK_CANCELLED;
	}
	if (i == max_polls) return OWNER_CLOCK_TIMEOUT;
	if (delay_us(io->context, 10)) return OWNER_CLOCK_CANCELLED;
	rc = sample_control(io, expected, &busy);
	if (rc) return rc;
	if (busy) return OWNER_CLOCK_BUSY;
	if (io->read(io->context, METER_COUNTER, &sample.counter)) return OWNER_CLOCK_IO;
	rc = sample_control(io, expected, &busy);
	if (rc) return rc;
	if (busy) return OWNER_CLOCK_BUSY;
	khz = ((unsigned long long)sample.counter * 24000u) >> 11;
	hz = khz * 1000u;
	if (hz > ~0u) return OWNER_CLOCK_RANGE;
	sample.source = source;
	sample.khz = (unsigned int)khz;
	sample.hz = (unsigned int)hz;
	sample.polls = i + 1;
	*result = sample;
	return OWNER_CLOCK_OK;
}
