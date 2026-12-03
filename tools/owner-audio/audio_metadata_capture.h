/* SPDX-License-Identifier: MIT */
#ifndef OWNER_AUDIO_METADATA_CAPTURE_H
#define OWNER_AUDIO_METADATA_CAPTURE_H
#include "audio_metadata_profile.h"

#define OWNER_AUDIO_METADATA_SNAPSHOT_BYTES 84u
struct owner_audio_metadata_snapshot {
    uint32_t fbm_row[10];
    uint32_t audio_cache[3];
    uint32_t aproc_map[7];
    uint32_t component_anchor;
};
struct owner_audio_metadata_observation {
    struct owner_audio_metadata_snapshot first, second;
    unsigned int different;
};
/* Caller-owned scratch. It may contain incomplete reads after a failure; it
 * must never be treated as a published observation. No addresses are followed. */
struct owner_audio_metadata_capture_workspace {
    struct owner_audio_metadata_observation candidate;
};

/* Borrow a genuine verify_stock result and the SAME continuously held module
 * reference, in the profile API's process/storage context. No concurrent writes
 * to profile/work/output; those three regions and inspected objects must be
 * mutually disjoint. This API does not acquire/release the reference.
 *
 * Copy exactly four fixed BSS ranges twice (84 bytes/pass); publish output only
 * after all eight bounded reads succeed. No getter, translation, hardware or
 * pool access. different is 0/1 from byte comparison, never a stability token.
 * Zero return reports acquisition, including unequal passes and zero/invalid
 * geometry. Raw words have no asserted physical interpretation or readiness.
 * Matching passes do not prove atomicity, allocation lifetime, worker exclusion
 * or DMA safety. Result values remain historical after the reference is put. */
int owner_audio_metadata_capture_stock(
    const struct owner_audio_metadata_profile *profile,
    struct owner_audio_metadata_capture_workspace *workspace,
    struct owner_audio_metadata_observation *out);
#endif
