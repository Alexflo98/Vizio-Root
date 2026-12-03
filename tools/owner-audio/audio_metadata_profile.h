/* SPDX-License-Identifier: MIT */
#ifndef OWNER_AUDIO_METADATA_PROFILE_H
#define OWNER_AUDIO_METADATA_PROFILE_H
#include "audio_metadata_profile_data.h"

struct module;
#define OWNER_AUDIO_METADATA_MAX_SECTIONS 32u
/* 29 nonempty allocated sections, minus modinfo, plus init symtab/strtab.
 * Their metadata names survive; their discarded contents are never read. */
#define OWNER_AUDIO_METADATA_EXPECTED_SECTIONS 30u
#define OWNER_AUDIO_METADATA_NAME_BYTES 32u
#define OWNER_AUDIO_METADATA_COMPARE_BYTES 64u

struct owner_audio_metadata_profile {
    struct module *module;
    unsigned long core_start;
    unsigned int core_bytes, core_text_bytes;
    unsigned long sections[OWNER_AUDIO_METADATA_PROFILE_SECTION_COUNT];
};
struct owner_audio_metadata_workspace {
    struct owner_audio_metadata_profile candidate;
    struct {
        unsigned long address;
        char name[OWNER_AUDIO_METADATA_NAME_BYTES];
    } metadata[OWNER_AUDIO_METADATA_MAX_SECTIONS];
    unsigned long symbols[OWNER_AUDIO_METADATA_PROFILE_SYMBOL_COUNT];
    unsigned char actual[OWNER_AUDIO_METADATA_COMPARE_BYTES];
    unsigned char expected[OWNER_AUDIO_METADATA_COMPARE_BYTES];
};

/* Stock MG186 ARM32 process context with scheduling/IRQs available. Caller
 * serializes storage; inputs/work/output must be disjoint from each other and
 * every inspected object, and remain valid throughout. No callback/reentry.
 *
 * pin_stock clears *out, gates actual stock services, trylocks module_mutex,
 * finds mtk_mod, requires LIVE with init disposal complete, and try_module_gets
 * before unlock. Zero transfers one actual reference; failure transfers none.
 * Caller must module_put exactly once after all dependent observations.
 * This prevents NORMAL unload only; no forced-unload configuration is allowed.
 *
 * verify_stock borrows that genuine reference, checks retained metadata/note,
 * selected relocated code and qualified symbols, and publishes *out only on
 * complete match. Workspace is scratch on failure. Its addresses are valid
 * only while the reference and required external lifetimes remain held.
 * A caller-created scalar profile is not a substitute for this contract.
 *
 * Generated private vendor data is required by OWNER_AUDIO_METADATA_PROFILE_DATA.
 * This is a selected compatibility profile, not whole-module authentication.
 * All foreign reads use bounded probe_kernel_read on genuine ordinary kernel
 * metadata; fault recovery cannot protect against forged MMIO or bus stalls.
 * No discarded init contents, candidate routines/getters, pool pointers, MMIO,
 * factory initialization or translation routines are accessed/executed.
 * A module reference does not retain a pool allocation or exclude its writers. */
int owner_audio_metadata_pin_stock(struct module **out);
int owner_audio_metadata_verify_stock(struct module *held,
    struct owner_audio_metadata_workspace *workspace,
    struct owner_audio_metadata_profile *out);
#endif
