#include "aproc_controls.h"

static const unsigned int descriptor_words[] = { 0x140u, 0x148u, 0x6a0u };

static int valid_io(const struct owner_aproc_controls *io)
{
	return io && io->read && io->write;
}

int owner_aproc_boot_notice(unsigned int header, unsigned int argument1,
			   unsigned int argument2, unsigned int *status)
{
	if (!status || ((header >> 8) & 0xffffu) != 1 ||
	    (header & 0xffu) != 8 || argument1 != 1)
		return 0;
	*status = argument2;
	return 1;
}

static int write_checked(const struct owner_aproc_controls *io,
			 unsigned int word, unsigned int value)
{
	unsigned int readback = ~value;
	if (io->write(io->context, word, value) ||
	    io->read(io->context, word, &readback))
		return OWNER_CONTROL_IO_ERROR;
	return readback == value ? OWNER_CONTROL_OK : OWNER_CONTROL_MISMATCH;
}

int owner_aproc_disable_mixer(const struct owner_aproc_controls *io,
			      unsigned int mixer)
{
	if (!valid_io(io) || mixer > 2)
		return OWNER_CONTROL_INVALID;
	return write_checked(io, descriptor_words[mixer] + 4, 0);
}

int owner_aproc_set_main_gain(const struct owner_aproc_controls *io,
			      unsigned int gain_units)
{
	unsigned int encoded;
	int rc;
	if (!valid_io(io) || gain_units > 0x02000000u)
		return OWNER_CONTROL_INVALID;
	encoded = gain_units ? (gain_units << 6) - 1 : 0;
	rc = write_checked(io, 0x211u, encoded);
	if (rc)
		return rc;
	return write_checked(io, 0x214u, encoded);
}

int owner_aproc_get_layout(const struct owner_aproc_controls *io,
	unsigned int mixer, unsigned int dsp_base, unsigned int dsp_bytes,
	struct owner_aproc_layout *result)
{
	struct owner_aproc_layout layout;
	unsigned int first[4], second[4], enable, word, i;
	if (!valid_io(io) || !result || mixer > 2 || (dsp_base & 3) ||
	    dsp_bytes < OWNER_PCM_BUFFER_BYTES || dsp_bytes > ~0u - dsp_base)
		return OWNER_CONTROL_INVALID;
	word = descriptor_words[mixer];
	if (io->read(io->context, word + 4, &enable))
		return OWNER_CONTROL_IO_ERROR;
	if (enable)
		return OWNER_CONTROL_ACTIVE;
	for (i = 0; i < 4; ++i)
		if (io->read(io->context, word + i, &first[i]))
			return OWNER_CONTROL_IO_ERROR;
	for (i = 0; i < 4; ++i)
		if (io->read(io->context, word + i, &second[i]))
			return OWNER_CONTROL_IO_ERROR;
	if (io->read(io->context, word + 4, &enable))
		return OWNER_CONTROL_IO_ERROR;
	if (enable)
		return OWNER_CONTROL_ACTIVE;
	for (i = 0; i < 4; ++i)
		if (first[i] != second[i])
			return OWNER_CONTROL_UNSTABLE;
	if ((first[0] & 3) || first[1] != OWNER_PCM_BANKS ||
	    first[2] != OWNER_PCM_BANK_BYTES || first[3] != 2 ||
	    first[0] > dsp_bytes - OWNER_PCM_BUFFER_BYTES)
		return OWNER_CONTROL_BAD_LAYOUT;
	layout.buffer_base = dsp_base + first[0];
	layout.buffer_bytes = OWNER_PCM_BUFFER_BYTES;
	layout.banks = first[1];
	layout.bank_bytes = first[2];
	layout.channels = first[3];
	*result = layout;
	return OWNER_CONTROL_OK;
}
