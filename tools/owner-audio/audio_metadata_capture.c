/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "audio_metadata_capture.h"

static int disjoint(unsigned long a, unsigned long a_bytes,
    unsigned long b, unsigned long b_bytes)
{
    if (!a || !b || !a_bytes || !b_bytes ||
        a > ~0UL - (a_bytes - 1) || b > ~0UL - (b_bytes - 1)) return 0;
    return a >= b ? a - b >= b_bytes : b - a >= a_bytes;
}

static int read_block(void *to, unsigned long bss, unsigned int offset,
    unsigned int bytes)
{
    /* Exact retained .bss extent from the selected candidate. */
    if (!bytes || offset > 895184u || bytes > 895184u - offset ||
        bss > ~0UL - offset || bss + offset > ~0UL - (bytes - 1)) return -EINVAL;
    return probe_kernel_read(to, (const void *)(bss + offset), bytes) ? -EFAULT : 0;
}

static int read_pass(struct owner_audio_metadata_snapshot *snapshot,
    unsigned long bss)
{
    int rc = read_block(snapshot->fbm_row, bss, 0x123f0, 40);
    if (!rc) rc = read_block(snapshot->audio_cache, bss, 0x8a8, 12);
    if (!rc) rc = read_block(snapshot->aproc_map, bss, 0x1694, 28);
    if (!rc) rc = read_block(&snapshot->component_anchor, bss, 0xb08, 4);
    return rc;
}

int owner_audio_metadata_capture_stock(
    const struct owner_audio_metadata_profile *profile,
    struct owner_audio_metadata_capture_workspace *w,
    struct owner_audio_metadata_observation *out)
{
    unsigned long bss;
    int rc;
    BUILD_BUG_ON(sizeof(unsigned long) != 4 || sizeof(uint32_t) != 4);
    BUILD_BUG_ON(sizeof(struct owner_audio_metadata_snapshot) != 84);
    BUILD_BUG_ON(offsetof(struct owner_audio_metadata_snapshot, audio_cache) != 40);
    BUILD_BUG_ON(offsetof(struct owner_audio_metadata_snapshot, aproc_map) != 52);
    BUILD_BUG_ON(offsetof(struct owner_audio_metadata_snapshot, component_anchor) != 80);
    if (!profile || !w || !out || !profile->module ||
        !disjoint((unsigned long)profile, sizeof(*profile), (unsigned long)w, sizeof(*w)) ||
        !disjoint((unsigned long)profile, sizeof(*profile), (unsigned long)out, sizeof(*out)) ||
        !disjoint((unsigned long)w, sizeof(*w), (unsigned long)out, sizeof(*out))) return -EINVAL;
    if ((unsigned long)probe_kernel_read != 0xc009ed30UL ||
        (unsigned long)memcmp != 0xc01c7a04UL ||
        (unsigned long)memcpy != 0xc01c0680UL) return -EXDEV;
    bss = profile->sections[OWNER_AUDIO_METADATA_PROFILE_BSS];
    if (!bss || (bss & 7) || !profile->core_start || !profile->core_bytes ||
        profile->core_start > ~0UL - (profile->core_bytes - 1) ||
        bss < profile->core_start ||
        bss - profile->core_start >= profile->core_bytes ||
        895184u > profile->core_bytes - (bss - profile->core_start) ||
        !disjoint((unsigned long)profile, sizeof(*profile), profile->core_start, profile->core_bytes) ||
        !disjoint((unsigned long)w, sizeof(*w), profile->core_start, profile->core_bytes) ||
        !disjoint((unsigned long)out, sizeof(*out), profile->core_start, profile->core_bytes)) return -EINVAL;
    rc = read_pass(&w->candidate.first, bss);
    if (!rc) rc = read_pass(&w->candidate.second, bss);
    if (rc) return rc;
    w->candidate.different = memcmp(&w->candidate.first, &w->candidate.second,
                                  sizeof(w->candidate.first)) != 0;
    *out = w->candidate;
    return 0;
}
