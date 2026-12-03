/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_STATIC_MAPPING_LINUX_H
#define OWNER_XHCI_STATIC_MAPPING_LINUX_H

struct owner_xhci_static_mapping {
    unsigned long registers, metadata;
    unsigned long mapped_virtual, mapped_physical, mapped_bytes, mapped_flags;
    unsigned long resource_start, resource_bytes;
};

/* Preparation-only check of the reviewed permanent stock mapping. registers is
 * a borrowed numeric observation from a genuinely retained HCD, not read as IO.
 * Caller supplies valid writable exclusive out storage, distinct from stock
 * metadata. Output is unchanged on failure. No mapping reference/allocation or
 * hardware access is made. Normal permanent-list integrity is assumed; stock
 * helper loops/faults and bus stalls are not contained by a hard deadline. */
int owner_xhci_static_mapping_check(unsigned long registers,
    struct owner_xhci_static_mapping *out);
#endif
