/* SPDX-License-Identifier: MIT */
#ifndef OWNER_AUDIO_METADATA_PROFILE_DATA_H
#define OWNER_AUDIO_METADATA_PROFILE_DATA_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_AUDIO_METADATA_PROFILE_SECTION_COUNT 6u
#define OWNER_AUDIO_METADATA_PROFILE_SYMBOL_COUNT 25u
#define OWNER_AUDIO_METADATA_PROFILE_ROW_COUNT 5u
#define OWNER_AUDIO_METADATA_PROFILE_RAW_BYTES 536u
#define OWNER_AUDIO_METADATA_PROFILE_RELOCATION_COUNT 39u
#define OWNER_AUDIO_METADATA_PROFILE_BUILD_ID_BYTES 36u
#define OWNER_AUDIO_METADATA_PROFILE_STOCK 0xffffffffu

enum owner_audio_metadata_section {
    OWNER_AUDIO_METADATA_PROFILE_TEXT,
    OWNER_AUDIO_METADATA_PROFILE_RODATA_STRINGS,
    OWNER_AUDIO_METADATA_PROFILE_DATA_SECTION,
    OWNER_AUDIO_METADATA_PROFILE_BSS,
    OWNER_AUDIO_METADATA_PROFILE_THIS_MODULE,
    OWNER_AUDIO_METADATA_PROFILE_NOTE
};

struct owner_audio_metadata_profile_section {
    const char *name;
    uint32_t size, alignment, executable;
};
struct owner_audio_metadata_profile_symbol {
    /* Qualified module name, stock name, or NULL for a retained section base. */
    const char *name;
    uint32_t section, value;
};
struct owner_audio_metadata_profile_reloc {
    uint32_t offset, type, symbol;
};
struct owner_audio_metadata_profile_row {
    uint32_t section, offset, size, reloc_count;
    const uint8_t *bytes;
    const struct owner_audio_metadata_profile_reloc *relocs;
};
#endif
