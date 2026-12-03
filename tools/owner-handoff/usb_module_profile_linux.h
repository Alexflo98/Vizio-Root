/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_MODULE_PROFILE_LINUX_H
#define OWNER_USB_MODULE_PROFILE_LINUX_H
#include "usb_module_profile_data.h"

struct module;

#define OWNER_USB_MODULE_MAX_SECTIONS 32u
#define OWNER_USB_MODULE_EXPECTED_SECTIONS 21u
#define OWNER_USB_MODULE_NAME_BYTES 32u
#define OWNER_USB_MODULE_COMPARE_BYTES 64u

struct owner_usb_module_profile {
    struct module *module;
    unsigned long core_start;
    unsigned int core_bytes, core_text_bytes;
    unsigned long sections[OWNER_USB_PROFILE_SECTION_COUNT];
    unsigned long hc_driver, platform_driver, controllers, usb_mac_map;
};

/* Caller-owned scratch, not a retained ownership certificate. Its contents may
 * change on failure; only the separate output is published on full success. */
struct owner_usb_module_profile_workspace {
    struct owner_usb_module_profile candidate;
    struct {
        unsigned long address;
        char name[OWNER_USB_MODULE_NAME_BYTES];
    } metadata[OWNER_USB_MODULE_MAX_SECTIONS];
    unsigned long symbols[OWNER_USB_PROFILE_SYMBOL_COUNT];
    unsigned char actual[OWNER_USB_MODULE_COMPARE_BYTES];
    unsigned char expected[OWNER_USB_MODULE_COMPARE_BYTES];
};

/* Stock MG186 little-endian ARM32 only, with no forced module unload. These
 * preparation APIs require scheduling, caller serialization and retained code/
 * context/storage lifetime. They must not be called after terminal commitment.
 * State/work/output storage must be valid and nonoverlapping with each other and
 * all inspected module objects. No callback/reentry or concurrent storage writes.
 *
 * pin_stock clears *out on entry, then gates the imported stock service addresses,
 * trylocks module_mutex, finds mtk_hcd, requires LIVE and completed init disposal,
 * and obtains one real module reference before unlocking. Zero transfers that
 * reference; any negative errno transfers none. Caller eventually module_puts
 * exactly once, after all dependent objects, or retains it through terminal use.
 * There is no wait/retry, unload override or fabricated ownership flag.
 *
 * verify_stock requires a genuinely preheld reference to that module. It neither
 * acquires nor releases it. All inspected target bytes use bounded
 * probe_kernel_read; candidate functions and note callbacks are never invoked.
 * Kernel-managed metadata must be ordinary valid kernel objects: fault recovery
 * is not a guarantee against forged pointers to device memory or bus stalls.
 * Only completed-init retained metadata/code is inspected; stale init/symtab/
 * strtab section-address contents are never read. A failure leaves *out unchanged;
 * workspace is scratch. Success publishes addresses valid only while the real
 * reference and external lifetime/exclusion requirements remain held.
 *
 * Exact GNU note + selected relocated code/ABI bytes is a compatibility profile,
 * not whole-module authentication or verification of discarded init behavior.
 * The completed-init test only removes the loader transition race. Names and
 * references alone are insufficient. This layer performs no platform/device/HCD
 * lookup, device lock, resource mapping, register IO, timer, CPU offlining or
 * launch. It does not establish current physical mappings or DMA ownership.
 * Later Linux binding must still enforce PM ownership, device locks/backlinks,
 * actual OF resources and the separate terminal entry contract.
 *
 * Production compilation requires the immutable private generated data include
 * selected by OWNER_USB_MODULE_PROFILE_DATA; there is no permissive fallback.
 */
int owner_usb_module_pin_stock(struct module **out);
int owner_usb_module_verify_stock(struct module *held,
    struct owner_usb_module_profile_workspace *workspace,
    struct owner_usb_module_profile *out);
#endif
