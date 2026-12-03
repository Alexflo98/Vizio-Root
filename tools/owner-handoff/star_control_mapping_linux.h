/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_CONTROL_MAPPING_LINUX_H
#define OWNER_STAR_CONTROL_MAPPING_LINUX_H
#include "star_mapping_linux.h"

#define OWNER_STAR_CONTROL_WINDOWS 2
/* Separate OF resource authorities, never an expansion of Star's own windows. */
enum owner_star_control_window { OWNER_STAR_CONTROL_CKGEN, OWNER_STAR_CONTROL_PDWNC };
struct owner_star_control_window_observation {
    unsigned long node, registers, resource_start, resource_bytes, resource_flags;
};
struct owner_star_control_mapping {
    struct owner_star_mapping star;
    struct owner_star_control_window_observation control[OWNER_STAR_CONTROL_WINDOWS];
};

/* Metadata only. Same genuine continuously HELD binding, scheduling context
 * and exclusive nonoverlapping caller-storage contract as star_mapping_linux.
 * First validate the existing Star mapping, then bind unique separate static
 * OF CKGEN/PDWNC nodes at index0. Require exact source-profile start/0x1000
 * resources and whole-window containment in the already checked permanent map.
 * Cross-match their bases to the held Star private pointers; Star's original
 * resource extents are preserved. Revalidate original mapping and ownership
 * before publishing. Output is unchanged on failure. No new references, maps,
 * allocation, hardware reads or binding transitions. No dynamic OF permitted.
 *
 * These are borrowed resource observations, not exclusive shared-controller
 * ownership or proof that even one register is electrically accessible. They
 * do not grant MAC access, establish power/init state, stop DMA, or permit RAM
 * reuse. Other normal clock/power writers remain until separately excluded.
 * Ordinary kernel services retain their normal integrity/latency assumptions.
 */
int owner_star_control_mapping_check_stock(const struct owner_star_binding *held,
    struct owner_star_control_mapping *out);
#endif
