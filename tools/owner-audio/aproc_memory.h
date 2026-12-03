/* MG186 DSP address planning. These functions never map or access hardware. */
#ifndef OWNER_APROC_MEMORY_H
#define OWNER_APROC_MEMORY_H

#define OWNER_APROC_WORK_OFFSET 0x41000u
#define OWNER_APROC_DATAPORT_OFFSET 0x491400u
#define OWNER_APROC_REGMAP_OFFSET 0x493400u
#define OWNER_APROC_AQ_OFFSET 0x496400u
#define OWNER_APROC_SHARED_WORDS 0xbe0u
#define OWNER_APROC_CACHE_LINE 64u

struct owner_aproc_window {
	unsigned int physical, virtual_base, bytes;
};

struct owner_aproc_span {
	unsigned int physical, virtual_base, bytes;
};

struct owner_aproc_memory_plan {
	/* Native _gu4AprocMemMap order: CPU, physical, registers, dataport,
	 * DRAM buffer 3 relative offset, component buffer 3 relative offset, AQ. */
	unsigned int map[7];
	struct owner_aproc_span image;
	struct owner_aproc_span image_sync;
};

enum owner_aproc_memory_result {
	OWNER_MEMORY_OK = 0,
	OWNER_MEMORY_INVALID = -1,
	OWNER_MEMORY_RANGE = -2
};

/*
 * A window describes an ALREADY OWNED contiguous reservation and its matching
 * linear CPU mapping. Both bases and size must be 4 KiB aligned; its exclusive
 * physical and CPU ends must fit in 32 bits. No address is dereferenced here.
 * Ownership, mapping attributes, hardware addressability and absence of aliases
 * are platform prerequisites, not facts these arithmetic helpers can prove.
 * Inputs and outputs must be valid nonoverlapping C objects. On every error,
 * output is unchanged. No allocation, ioremap, cache operation or MMIO occurs.
 */
int owner_aproc_resolve(const struct owner_aproc_window *window,
	unsigned int physical, unsigned int bytes, struct owner_aproc_span *result);

/* Minimum 64-byte-line span covering the requested bytes inside the window.
 * The caller must own/quiesce the entire resulting lines before cache work. */
int owner_aproc_cache_span(const struct owner_aproc_window *window,
	unsigned int physical, unsigned int bytes, struct owner_aproc_span *result);

/* Bounds the known shared-word area, not the entire audio processor address
 * space. This returns a location; it does not read a potentially stale word. */
int owner_aproc_shared_word(const struct owner_aproc_window *window,
	unsigned int word, struct owner_aproc_span *result);

/*
 * Reproduce vAprocMemInit's seven addresses for the archived firmware layout.
 * The image starts at work-buffer + 0x41000. Its span plus the native loader's
 * extra cache line must end before the dataport. All fixed anchors and the
 * 0xbe0-word register area must fit. The two supplied buffer addresses must
 * identify aligned words inside the AARM portion of the reservation.
 *
 * Only those buffer anchors are validated: their complete sizes and the AQ,
 * dataport and firmware runtime workspace extents are not established here.
 * Keep the WHOLE verified reservation owned; do not reserve just these spans.
 * No old stock virtual address is reused or treated as an owner-kernel mapping.
 */
int owner_aproc_plan_memory(const struct owner_aproc_window *window,
	unsigned int image_bytes, unsigned int dram_buffer3,
	unsigned int component_buffer3, struct owner_aproc_memory_plan *result);
#endif
