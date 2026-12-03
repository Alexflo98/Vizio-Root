/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_PROFILE_DATA_H
#define OWNER_XHCI_PROFILE_DATA_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_XHCI_PROFILE_SYMBOL_COUNT 13u
#define OWNER_XHCI_PROFILE_ROW_COUNT 5u
#define OWNER_XHCI_PROFILE_FIELD_COUNT 15u
#define OWNER_XHCI_PROFILE_RAW_BYTES 3045u
#define OWNER_XHCI_PROFILE_PLATFORM_SYMBOL 0u
#define OWNER_XHCI_PROFILE_HC_SYMBOL 1u

struct owner_xhci_profile_symbol { const char *name; uint32_t address; };
struct owner_xhci_profile_row {
    uint32_t address, size;
    const uint8_t *bytes;
};
struct owner_xhci_profile_field { uint32_t address, value; };
#endif
