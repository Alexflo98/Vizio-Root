#include "aproc_registers.h"

static int valid(const struct owner_aproc_register_io *io)
{
	return io && io->read && io->write;
}

static int update(const struct owner_aproc_register_io *io, unsigned int offset,
	unsigned int clear, unsigned int set, unsigned int check)
{
	unsigned int value, after;
	if (io->read(io->context, offset, &value)) return OWNER_REGISTER_IO;
	value = (value & ~clear) | set;
	if (io->write(io->context, offset, value) ||
	    io->read(io->context, offset, &after)) return OWNER_REGISTER_IO;
	return (after & check) == (value & check) ? OWNER_REGISTER_OK : OWNER_REGISTER_MISMATCH;
}

static int held(const struct owner_aproc_register_io *io)
{
	unsigned int value;
	if (io->read(io->context, 0x8908, &value)) return OWNER_REGISTER_IO;
	return (value & 3u) == 2u ? OWNER_REGISTER_OK : OWNER_REGISTER_STATE;
}

int owner_aproc_register_hold(const struct owner_aproc_register_io *io)
{
	unsigned int value;
	if (!valid(io)) return OWNER_REGISTER_INVALID;
	if (io->read(io->context, 0x8908, &value) ||
	    io->write(io->context, 0x8908, value | 2u) ||
	    io->read(io->context, 0x8908, &value)) return OWNER_REGISTER_IO;
	if (!(value & 2u)) return OWNER_REGISTER_MISMATCH;
	if (io->write(io->context, 0x8908, value & ~1u) ||
	    io->read(io->context, 0x8908, &value)) return OWNER_REGISTER_IO;
	return (value & 3u) == 2u ? OWNER_REGISTER_OK : OWNER_REGISTER_MISMATCH;
}

int owner_aproc_register_legacy_hold(const struct owner_aproc_register_io *io,
	unsigned int dsp)
{
	unsigned int bit;
	if (!valid(io) || dsp > 1u) return OWNER_REGISTER_INVALID;
	bit = dsp ? 0x80u : 0x10u;
	return update(io, 0x5080, bit, 0, bit);
}

int owner_aproc_register_agent(const struct owner_aproc_register_io *io)
{
	int rc;
	if (!valid(io)) return OWNER_REGISTER_INVALID;
	rc = held(io);
	if (rc) return rc;
	rc = update(io, 0x6000, 0, 0x20000000u, 0x20000000u);
	if (rc) return rc;
	return io->write(io->context, 0x5250, 0) ? OWNER_REGISTER_IO : OWNER_REGISTER_OK;
}

int owner_aproc_register_bind(const struct owner_aproc_register_io *io,
	unsigned int image_physical, unsigned int dram_bank)
{
	int rc;
	if (!valid(io) || (image_physical & 0x3ffu) || dram_bank > 0x7fu ||
	    (image_physical >> 24) != dram_bank) return OWNER_REGISTER_INVALID;
	rc = held(io);
	if (rc) return rc;
	rc = update(io, 0x5080, 0x07f00000u, dram_bank << 20, 0x07f00000u);
	if (rc) return rc;
	rc = update(io, 0x8904, 0, 1, 1);
	return rc ? rc : update(io, 0x8904, ~0x3ffu, image_physical, ~0u);
}

int owner_aproc_register_release(const struct owner_aproc_register_io *io)
{
	unsigned int value;
	if (!valid(io)) return OWNER_REGISTER_INVALID;
	if (io->read(io->context, 0x8908, &value)) return OWNER_REGISTER_IO;
	if ((value & 3u) != 2u) return OWNER_REGISTER_STATE;
	if (io->write(io->context, 0x8908, value | 1u) ||
	    io->read(io->context, 0x8908, &value)) return OWNER_REGISTER_IO;
	return (value & 3u) == 3u ? OWNER_REGISTER_OK : OWNER_REGISTER_MISMATCH;
}

int owner_aproc_capture_irq0(const struct owner_aproc_register_io *io,
	unsigned int epoch, struct owner_aproc_boot_event *event)
{
	struct owner_aproc_boot_event captured;
	int rc = 0;
	if (!valid(io) || !event || !epoch) return OWNER_REGISTER_INVALID;
	captured.epoch = epoch;
	if (io->read(io->context, 0x8800, &captured.header) ||
	    io->read(io->context, 0x8804, &captured.argument1) ||
	    io->read(io->context, 0x8808, &captured.argument2)) rc = OWNER_REGISTER_IO;
	if (io->write(io->context, 0x81b8, 0x80)) rc = OWNER_REGISTER_IO;
	if (!rc) *event = captured;
	return rc;
}
