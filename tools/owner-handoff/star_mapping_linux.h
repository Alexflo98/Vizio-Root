/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_MAPPING_LINUX_H
#define OWNER_STAR_MAPPING_LINUX_H
#include "star_binding_linux.h"

#define OWNER_STAR_MAPPING_WINDOWS 5
/* Order matches the exact stock global OF lookup / of_iomap index order. */
enum owner_star_mapping_window {
    OWNER_STAR_MAP_MAC, OWNER_STAR_MAP_PINMUX, OWNER_STAR_MAP_IPLL,
    OWNER_STAR_MAP_PDWNC, OWNER_STAR_MAP_BIM
};
struct owner_star_mapping_window_observation {
    unsigned long registers, resource_start, resource_bytes, resource_flags;
    unsigned long metadata;
};
struct owner_star_mapping {
    unsigned long node;
    unsigned long mapped_virtual, mapped_physical, mapped_bytes, mapped_flags;
    struct owner_star_mapping_window_observation window[OWNER_STAR_MAPPING_WINDOWS];
};

/* Scheduling-allowed metadata check, never a hardware-access grant.
 * held must be a genuine continuously retained successful Star binding, owned
 * by this task with its PM/device/RTNL locks and netdev reference. Caller owns
 * exclusive valid out storage separate from held and all kernel metadata.
 * The five exact resource tuples are conservative admission policy derived
 * from the matching source family; current OF resources must match at runtime.
 * Probe used a global compatible-node lookup, not pdev->dev.of_node. Dynamic
 * OF is excluded. Multiple matching nodes refuse an ambiguous inventory.
 *
 * Checks private mapping words, netdev base_addr, exact current OF resource
 * extents and the reviewed permanent identity map. Rechecks ownership/pointers
 * before publishing; output is unchanged on failure. Does not acquire/change
 * binding resources, allocate/map/unmap IO, or read controller registers.
 * Output borrows metadata while the original binding fences remain held. It
 * does not prove power/clock/reset state, initialization, CPU exclusion, writer
 * exclusion, DMA drain, or RAM reuse. No kernel-service hard deadline is claimed.
 * In particular, IPLL +0x164/+0x1c0 are outside its 0x140-byte resource; the
 * encompassing permanent map is not permission to use those offsets.
 */
int owner_star_mapping_check_stock(const struct owner_star_binding *held,
    struct owner_star_mapping *out);
#endif
