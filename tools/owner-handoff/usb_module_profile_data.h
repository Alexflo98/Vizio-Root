/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_MODULE_PROFILE_DATA_H
#define OWNER_USB_MODULE_PROFILE_DATA_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_USB_PROFILE_SECTION_COUNT 9u
#define OWNER_USB_PROFILE_SYMBOL_COUNT 38u
#define OWNER_USB_PROFILE_ROW_COUNT 4u
#define OWNER_USB_PROFILE_FIELD_COUNT 6u
#define OWNER_USB_PROFILE_RAW_BYTES 1852u
#define OWNER_USB_PROFILE_RELOCATION_COUNT 46u
#define OWNER_USB_PROFILE_BUILD_ID_BYTES 36u
#define OWNER_USB_PROFILE_DRIVER_NAME_BYTES 10u
#define OWNER_USB_PROFILE_STOCK 0xffffffffu

enum owner_usb_profile_section_index {
    OWNER_USB_PROFILE_TEXT = 0,
    OWNER_USB_PROFILE_TEXT_UNLIKELY,
    OWNER_USB_PROFILE_EXIT_TEXT,
    OWNER_USB_PROFILE_RODATA,
    OWNER_USB_PROFILE_RODATA_STRINGS,
    OWNER_USB_PROFILE_DATA,
    OWNER_USB_PROFILE_BSS,
    OWNER_USB_PROFILE_THIS_MODULE,
    OWNER_USB_PROFILE_NOTE
};
enum owner_usb_profile_anchor_index {
    OWNER_USB_PROFILE_SYM_PROBE = 0,
    OWNER_USB_PROFILE_SYM_GET_CONTROLLER_NUM,
    OWNER_USB_PROFILE_SYM_GET_PLATFORM_DEV,
    OWNER_USB_PROFILE_SYM_CONTROLLERS,
    OWNER_USB_PROFILE_SYM_USB_MAC_MAP,
    OWNER_USB_PROFILE_SYM_THIS_MODULE,
    OWNER_USB_PROFILE_SYM_REMOVE,
    OWNER_USB_PROFILE_SYM_SUSPEND,
    OWNER_USB_PROFILE_SYM_RESUME
};
enum owner_usb_profile_field_index {
    OWNER_USB_PROFILE_FIELD_PROBE = 0,
    OWNER_USB_PROFILE_FIELD_REMOVE,
    OWNER_USB_PROFILE_FIELD_SUSPEND,
    OWNER_USB_PROFILE_FIELD_RESUME,
    OWNER_USB_PROFILE_FIELD_NAME,
    OWNER_USB_PROFILE_FIELD_OWNER
};
#define OWNER_USB_PROFILE_DRIVER_NAME_OFFSET 0x29eu
#define OWNER_USB_PROFILE_PLATFORM_DRIVER_OFFSET 0xd4u
#define OWNER_USB_PROFILE_HC_DRIVER_OFFSET 0u

struct owner_usb_profile_section {
    const char *name;
    uint32_t size, alignment, executable;
};
struct owner_usb_profile_symbol {
    /* Qualified module name, unqualified stock name, or NULL for a section base. */
    const char *name;
    uint32_t section, value; /* Retained section/offset or STOCK/absolute address. */
};
struct owner_usb_profile_reloc {
    uint32_t offset, type, symbol; /* Row-relative offset; raw addend is in bytes. */
};
struct owner_usb_profile_row {
    uint32_t section, offset, size, reloc_count;
    const uint8_t *bytes;
    const struct owner_usb_profile_reloc *relocs;
};
struct owner_usb_profile_field {
    uint32_t offset, symbol, addend; /* .data offset, ABS32 symbol index/raw word. */
};
#endif
