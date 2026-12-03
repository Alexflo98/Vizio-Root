#include "aproc_io_linux.h"
#include "aproc_image.h"
#ifndef OWNER_APROC_IO_TEST
#include <crypto/hash.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/vmalloc.h>
#endif

struct owner_io_transfer {
	struct owner_aproc_prepared prepared;
	struct owner_aproc_prepared *result;
	struct owner_aproc_terminal_prepared terminal;
	struct owner_aproc_terminal_prepared *terminal_result;
	struct owner_aproc_io_guard guard;
	unsigned char *image, *shared, *extension;
};

static unsigned int load_le32(const unsigned char *p)
{
	return (unsigned int)p[0] | (unsigned int)p[1] << 8 |
		(unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

static int transfer_chunk(struct owner_io_transfer *t, void __iomem *destination,
	const unsigned char *source, unsigned int bytes)
{
	unsigned char __iomem *io = destination;
	unsigned int i, expected;
	int rc = t->guard.verify(t->guard.context);
	if (rc)
		return rc;
	for (i = 0; i < bytes; i += 4) {
		expected = source ? load_le32(source + i) : 0;
		writel_relaxed(expected, io + i);
	}
	wmb();
	for (i = 0; i < bytes; i += 4) {
		expected = source ? load_le32(source + i) : 0;
		if (readl_relaxed(io + i) != expected) {
			rmb();
			return -EIO;
		}
	}
	rmb();
	cond_resched();
	return 0;
}

static int transfer_span(struct owner_io_transfer *t, void __iomem *destination,
	const unsigned char *source, unsigned int bytes)
{
	unsigned int offset = 0, chunk;
	int rc;
	while (offset < bytes) {
		chunk = bytes - offset;
		if (chunk > OWNER_APROC_IO_CHUNK_BYTES)
			chunk = OWNER_APROC_IO_CHUNK_BYTES;
		rc = transfer_chunk(t, (unsigned char __iomem *)destination + offset,
			source ? source + offset : NULL, chunk);
		if (rc)
			return rc;
		offset += chunk;
	}
	return 0;
}

static int transfer_owned(const struct owner_aproc_ram_view *live, void *context)
{
	struct owner_io_transfer *t = context;
	unsigned char __iomem *io = live->cpu;
	int rc = transfer_span(t, io, NULL, live->bytes);
	if (!rc)
		rc = transfer_span(t, io + OWNER_APROC_WORK_OFFSET, t->image,
			t->prepared.payload.bytes);
	if (!rc && t->extension)
		rc = transfer_span(t, io + OWNER_APROC_TERMINAL_EXTENSION_OFFSET,
			t->extension, OWNER_APROC_TERMINAL_EXTENSION_BYTES);
	if (!rc)
		rc = transfer_span(t, io + OWNER_APROC_WORK_OFFSET + OWNER_APROC_REGMAP_OFFSET,
			t->shared, OWNER_APROC_SHARED_WORDS * 4);
	if (!rc)
		rc = t->guard.verify(t->guard.context);
	if (!rc) {
		if (t->terminal_result) {
			t->terminal.base = t->prepared;
			*t->terminal_result = t->terminal;
		} else {
			*t->result = t->prepared;
		}
	}
	return rc;
}

static int range_ok(const void *p, size_t bytes)
{
	return p && bytes <= ~0ul - (unsigned long)p;
}

static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return na && nb && aa < bb + nb && bb < aa + na;
}

static int check_inputs(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view,
	const struct owner_aproc_io_guard *guard, const void *result, size_t result_bytes,
	const void *first, size_t first_bytes, const void *second, size_t second_bytes,
	struct owner_aproc_ram_view *copy)
{
	struct owner_aproc_ram_view v;
	const void *objects[5];
	size_t sizes[5];
	unsigned int i, j, count = second ? 5 : 4;
	if (!dev || !owner || !range_ok(view, sizeof(*view)) ||
	    !range_ok(guard, sizeof(*guard)) || !guard->verify ||
	    !range_ok(result, result_bytes) || !range_ok(first, first_bytes) ||
	    (second_bytes && !range_ok(second, second_bytes)))
		return -EINVAL;
	if (in_interrupt() || irqs_disabled())
		return -EWOULDBLOCK;
	v = *view;
	if (!v.cpu || (unsigned long)v.cpu > ~0u - v.bytes ||
	    v.bytes != OWNER_APROC_RAM_BYTES || !v.generation)
		return -EINVAL;
	objects[0] = view; sizes[0] = sizeof(*view);
	objects[1] = guard; sizes[1] = sizeof(*guard);
	objects[2] = result; sizes[2] = result_bytes;
	objects[3] = first; sizes[3] = first_bytes;
	objects[4] = second; sizes[4] = second_bytes;
	for (i = 0; i < count; ++i) {
		if (overlaps(objects[i], sizes[i], (const void *)v.cpu, v.bytes))
			return -EINVAL;
		for (j = 0; j < i; ++j)
			if (overlaps(objects[i], sizes[i], objects[j], sizes[j]))
				return -EINVAL;
	}
	*copy = v;
	return 0;
}

static void prepare_shared(struct owner_io_transfer *t)
{
	unsigned int i, j;
	memset(t->shared, 0, OWNER_APROC_SHARED_WORDS * 4);
	for (i = 0; i < OWNER_APROC_BOOT_WORDS; ++i)
		for (j = 0; j < 4; ++j)
			t->shared[t->prepared.boot.words[i].word * 4 + j] =
				(unsigned char)(t->prepared.boot.words[i].value >> (j * 8));
}

int owner_aproc_prepare_io_linux(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view, const void *archive, size_t bytes,
	unsigned int chip_version, const struct owner_aproc_io_guard *guard,
	struct owner_aproc_prepared *result)
{
	struct owner_io_transfer t = {0};
	struct owner_aproc_ram_view v;
	struct owner_aproc_window window;
	int rc = check_inputs(dev, owner, view, guard, result, sizeof(*result),
		archive, bytes, NULL, 0, &v);
	if (rc)
		return rc;
	window.physical = v.physical;
	window.virtual_base = (unsigned long)v.cpu;
	window.bytes = v.bytes;
	if (owner_aproc_find_payload(archive, bytes, &t.prepared.payload))
		return -EBADMSG;
	if (owner_aproc_plan_boot(&window, t.prepared.payload.bytes, chip_version, &t.prepared.boot))
		return -ERANGE;
	t.image = vmalloc(t.prepared.payload.bytes + OWNER_APROC_SHARED_WORDS * 4);
	if (!t.image)
		return -ENOMEM;
	t.shared = t.image + t.prepared.payload.bytes;
	t.result = result;
	t.guard = *guard;
	rc = -EBADMSG;
	if (owner_aproc_prepare_image(t.image, t.prepared.payload.bytes,
		(const unsigned char *)archive + t.prepared.payload.offset, t.prepared.payload.bytes))
		goto done;
	prepare_shared(&t);
	rc = owner_aproc_ram_access(dev, owner, &v, transfer_owned, &t);
done:
	vfree(t.image);
	return rc;
}

static int sha256_bytes(const void *data, size_t bytes, unsigned char digest[32])
{
#ifdef OWNER_APROC_IO_TEST
	return owner_test_io_sha256(data, bytes, digest);
#else
	struct crypto_shash *tfm;
	struct shash_desc *desc;
	unsigned int context_bytes;
	int rc;
	tfm = crypto_alloc_shash("sha256-generic", 0, 0);
	if (IS_ERR(tfm))
		return PTR_ERR(tfm);
	context_bytes = crypto_shash_descsize(tfm);
	/* This is a fixed SHA256 profile, not an extensible caller algorithm. */
	if (crypto_shash_digestsize(tfm) != 32 || context_bytes > 256) {
		rc = -EINVAL;
		goto free_tfm;
	}
	desc = kmalloc(sizeof(*desc) + context_bytes, GFP_KERNEL);
	if (!desc) {
		rc = -ENOMEM;
		goto free_tfm;
	}
	desc->tfm = tfm;
	desc->flags = 0;
	rc = crypto_shash_digest(desc, data, bytes, digest);
	kfree(desc);
free_tfm:
	crypto_free_shash(tfm);
	return rc;
#endif
}

static int pinned_bytes(const void *data, size_t bytes, const char *expected)
{
	static const char hex[] = "0123456789abcdef";
	unsigned char digest[32];
	unsigned int i;
	int rc = sha256_bytes(data, bytes, digest);
	if (rc)
		return rc;
	for (i = 0; i < 32; ++i)
		if (expected[i * 2] != hex[digest[i] >> 4] ||
		    expected[i * 2 + 1] != hex[digest[i] & 15])
			return -EBADMSG;
	return 0;
}

int owner_aproc_prepare_terminal_io_linux(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view, const void *base, size_t base_bytes,
	const void *extension, size_t extension_bytes, unsigned int chip_version,
	const struct owner_aproc_io_guard *guard,
	struct owner_aproc_terminal_prepared *result)
{
	struct owner_io_transfer t = {0};
	struct owner_aproc_ram_view v;
	struct owner_aproc_window window;
	int rc;
	if (base_bytes != OWNER_APROC_TERMINAL_BASE_BYTES ||
	    extension_bytes != OWNER_APROC_TERMINAL_EXTENSION_BYTES)
		return -EINVAL;
	rc = check_inputs(dev, owner, view, guard, result, sizeof(*result),
		base, base_bytes, extension, extension_bytes, &v);
	if (rc)
		return rc;
	window.physical = v.physical;
	window.virtual_base = (unsigned long)v.cpu;
	window.bytes = v.bytes;
	t.prepared.payload.offset = 0;
	t.prepared.payload.bytes = base_bytes;
	if (owner_aproc_plan_boot(&window, base_bytes, chip_version, &t.prepared.boot) ||
	    owner_aproc_resolve(&window, window.physical + OWNER_APROC_TERMINAL_EXTENSION_OFFSET,
		OWNER_APROC_TERMINAL_EXTENSION_BYTES, &t.terminal.extension))
		return -ERANGE;
	t.image = vmalloc(base_bytes + OWNER_APROC_SHARED_WORDS * 4 + extension_bytes);
	if (!t.image)
		return -ENOMEM;
	t.shared = t.image + base_bytes;
	t.extension = t.shared + OWNER_APROC_SHARED_WORDS * 4;
	t.guard = *guard;
	t.terminal_result = result;
	memcpy(t.image, base, base_bytes);
	memcpy(t.extension, extension, extension_bytes);
	rc = pinned_bytes(t.image, base_bytes, OWNER_APROC_TERMINAL_BASE_SHA256);
	if (!rc)
		rc = pinned_bytes(t.extension, extension_bytes, OWNER_APROC_TERMINAL_EXTENSION_SHA256);
	if (!rc) {
		prepare_shared(&t);
		rc = owner_aproc_ram_access(dev, owner, &v, transfer_owned, &t);
	}
	vfree(t.image);
	return rc;
}
