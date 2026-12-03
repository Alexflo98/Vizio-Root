/* One ordered PCM plane copy into a genuine retained RAM claim. */
#ifndef OWNER_PCM_RETAINED_IO_LINUX_H
#define OWNER_PCM_RETAINED_IO_LINUX_H
#include "mix_transport.h"
#ifdef OWNER_PCM_RETAINED_IO_TEST
#include "tests/pcm_retained_io_platform.h"
#else
#include <linux/owner_aproc_retained_ram.h>
#endif

struct owner_pcm_retained_geometry {
	unsigned int component_physical, relative_offset;
	unsigned int banks, bank_bytes, planes;
};

struct owner_pcm_retained_io_guard {
	void *context;
	/* With the retained claim mutex held, verify the genuine, continuously
	 * held unpublished-bank lease for exactly this mixer/bank/plane/span.
	 * Scalar geometry or a consumer-index observation is not that lease.
	 * Bounded, non-reentrant; do not enter retained RAM APIs, mutate inputs,
	 * release ownership, or change execution/IRQ context. */
	int (*verify)(void *context, unsigned int mixer, unsigned int bank,
		unsigned int plane, unsigned int physical, unsigned int bytes);
};

struct owner_pcm_retained_io_binding {
	struct device *dev;
	const void *owner;
	struct owner_aproc_retained_ram_view view;
	struct owner_pcm_retained_geometry geometry;
	unsigned int mixer;
	const void *scratch;
	size_t scratch_bytes;
	struct owner_pcm_retained_io_guard guard;
};

/* IRQ-enabled process context. Caller holds genuine device/claim/stream
 * lifetimes and serializes this entire operation against all producers and
 * consumers. Binding and exactly 18432 scratch bytes are valid immutable,
 * disjoint ordinary CPU storage, outside the entire claimed view; scratch may
 * be unaligned. They must not be IO/cache aliases. Referenced guard context is
 * stable and cannot mutate/reenter this operation. The binding is copied
 * locally before entering the actual retained_ram_access API.
 *
 * Accept only mixer 0..2, geometry 3 banks x 3072 bytes x 2 planes, and one
 * 3072-byte span at offset 0/3072/6144/9216/12288/15360. Layout is three left
 * banks then three right banks. Checked component_physical+relative_offset
 * identifies the complete 18432-byte window; it must fit the claim's RAW
 * extent, never reserved page padding. No getter or pointer translation is
 * performed. These bounds do not establish hardware addressability or a lease.
 *
 * The real access API validates generation and holds its claim mutex. Recheck
 * its live view, then guard once before writes. Load little-endian words from
 * scratch bytes and issue exactly 768 aligned relaxed 32-bit writes, wmb(),
 * all 768 relaxed readbacks, rmb(), and a final guard. Complete readback and
 * the final guard still run after a mismatch; -EIO remains primary over a
 * later guard error. Otherwise propagate guard/access errors unchanged.
 *
 * Only zero means this copy/readback/guard sequence completed. There is no
 * result object, mailbox/IRQ operation, pool clear, release or rollback.
 * Any error retains the claim; after writes the plane may be partly or wholly
 * modified. Do not publish it or automatically retry. Retry requires the
 * caller to reestablish genuine continuing unpublished-bank ownership.
 * Raw IO helpers cannot report a bus trap as a normal error. CPU readback
 * does not prove DSP visibility, consumption, audible output or stream setup. */
int owner_pcm_retained_sync_linux(
	const struct owner_pcm_retained_io_binding *binding,
	unsigned int offset, unsigned int bytes);
#endif
