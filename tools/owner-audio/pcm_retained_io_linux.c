#include "pcm_retained_io_linux.h"
#ifndef OWNER_PCM_RETAINED_IO_TEST
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#endif

struct pcm_retained_transfer {
	struct owner_pcm_retained_io_binding binding;
	unsigned int offset, view_offset, physical, bank, plane;
};

static int valid_range(const void *pointer, size_t bytes)
{
	return pointer && bytes <= ~0ul - (unsigned long)pointer;
}

/* Both complete ranges have already passed valid_range. */
static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return aa < bb + nb && bb < aa + na;
}

static unsigned int load_le32(const unsigned char *p)
{
	return (unsigned int)p[0] | (unsigned int)p[1] << 8 |
		(unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

static int sync_owned(const struct owner_aproc_retained_ram_view *live,
	void *context)
{
	struct pcm_retained_transfer *transfer = context;
	const struct owner_pcm_retained_io_binding *binding = &transfer->binding;
	const struct owner_aproc_retained_ram_view *expected = &binding->view;
	const unsigned char *source = binding->scratch;
	unsigned char __iomem *destination;
	unsigned int i;
	int rc, mismatch = 0;
	if (!live || live->cpu != expected->cpu ||
	    live->physical != expected->physical || live->bytes != expected->bytes ||
	    live->generation != expected->generation)
		return -ESTALE;
	if (in_interrupt() || irqs_disabled())
		return -EWOULDBLOCK;
	rc = binding->guard.verify(binding->guard.context, binding->mixer,
		transfer->bank, transfer->plane, transfer->physical,
		OWNER_PCM_BANK_BYTES);
	if (rc)
		return rc;
	source += transfer->offset;
	destination = (unsigned char __iomem *)live->cpu + transfer->view_offset;
	for (i = 0; i < OWNER_PCM_BANK_BYTES; i += 4)
		writel_relaxed(load_le32(source + i), destination + i);
	wmb();
	for (i = 0; i < OWNER_PCM_BANK_BYTES; i += 4)
		if (readl_relaxed(destination + i) != load_le32(source + i))
			mismatch = 1;
	rmb();
	rc = binding->guard.verify(binding->guard.context, binding->mixer,
		transfer->bank, transfer->plane, transfer->physical,
		OWNER_PCM_BANK_BYTES);
	return mismatch ? -EIO : rc;
}

int owner_pcm_retained_sync_linux(
	const struct owner_pcm_retained_io_binding *binding,
	unsigned int offset, unsigned int bytes)
{
	struct pcm_retained_transfer transfer;
	struct owner_pcm_retained_io_binding *copy = &transfer.binding;
	const struct owner_aproc_retained_ram_view *view = &copy->view;
	unsigned int base, view_offset;
	if (!valid_range(binding, sizeof(*binding)) ||
	    bytes != OWNER_PCM_BANK_BYTES || offset % OWNER_PCM_BANK_BYTES ||
	    offset > OWNER_PCM_BUFFER_BYTES - OWNER_PCM_BANK_BYTES)
		return -EINVAL;
	if (in_interrupt() || irqs_disabled())
		return -EWOULDBLOCK;
	*copy = *binding;
	if (!copy->dev || !copy->owner || !copy->guard.verify || copy->mixer > 2 ||
	    copy->scratch_bytes != OWNER_PCM_BUFFER_BYTES ||
	    !valid_range(copy->scratch, copy->scratch_bytes) ||
	    !valid_range((const void *)view->cpu, view->bytes) || !view->bytes ||
	    ((unsigned long)view->cpu & 3) || (view->physical & 3) ||
	    (view->bytes & 3) || view->bytes > ~0u - view->physical ||
	    !view->generation || copy->geometry.banks != OWNER_PCM_BANKS ||
	    copy->geometry.bank_bytes != OWNER_PCM_BANK_BYTES ||
	    copy->geometry.planes != 2 ||
	    (copy->geometry.component_physical & 3) ||
	    (copy->geometry.relative_offset & 3))
		return -EINVAL;
	if (overlaps(binding, sizeof(*binding), copy->scratch, copy->scratch_bytes) ||
	    overlaps(binding, sizeof(*binding), (const void *)view->cpu, view->bytes) ||
	    overlaps(copy->scratch, copy->scratch_bytes,
		(const void *)view->cpu, view->bytes))
		return -EINVAL;
	if (copy->geometry.relative_offset > ~0u - copy->geometry.component_physical)
		return -ERANGE;
	base = copy->geometry.component_physical + copy->geometry.relative_offset;
	if (OWNER_PCM_BUFFER_BYTES > ~0u - base || base < view->physical)
		return -ERANGE;
	view_offset = base - view->physical;
	if (view_offset > view->bytes || OWNER_PCM_BUFFER_BYTES > view->bytes - view_offset)
		return -ERANGE;
	transfer.offset = offset;
	transfer.view_offset = view_offset + offset;
	transfer.physical = base + offset;
	transfer.plane = offset / OWNER_PCM_PLANE_BYTES;
	transfer.bank = (offset % OWNER_PCM_PLANE_BYTES) / OWNER_PCM_BANK_BYTES;
	return owner_aproc_retained_ram_access(copy->dev, copy->owner, view,
		sync_owned, &transfer);
}
