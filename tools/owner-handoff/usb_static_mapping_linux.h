/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_STATIC_MAPPING_LINUX_H
#define OWNER_USB_STATIC_MAPPING_LINUX_H
#include "usb_module_profile_linux.h"

struct owner_usb_static_mapping {
    struct module *module;
    unsigned long mac_variable, mac_virtual, static_metadata, mapped_virtual;
    uint32_t mapped_physical, mapped_bytes, mapped_flags;
    uint32_t expected_physical, aperture_bytes;
};

/* Read-only stock MG186 ARM32 preparation check. The caller already owns the
 * genuine module reference and immutable successful loaded-profile output.
 * Keep that reference, profile, output and code valid through this call. Caller
 * serializes access; storage must be distinct/nonoverlapping and ordinary kernel
 * memory. Do not call after terminal commitment or reenter from a service.
 *
 * Resolves and byte-pins the retained stock find_static_vm_vaddr observer, reads
 * the actual pUSBmacIoMap variable, and checks its permanent vm_struct against
 * the reviewed static MT_DEVICE mapping and expected MAC aperture. A missing or
 * changed mapping fails; there is no dynamic/PTE fallback. No candidate callback,
 * register access, device/HCD lookup, ioremap/iounmap or reference change occurs.
 *
 * Zero publishes the complete observation; every failure leaves *out unchanged.
 * Output pointers are borrowed, not new references or independently owned maps.
 * After module_put they are only historical numeric observations. Permanent
 * static-map lifetime follows the reviewed kernel contract, not this API.
 *
 * expected_physical/aperture_bytes are the reviewed expected aperture, NOT an
 * observed current OF resource. Later binding must separately validate current
 * OF identity, controller relationships, PM/device ownership and terminal entry.
 * No inventory, DMA drain, safe MMIO or launch readiness is established here.
 *
 * probe_kernel_read contains ordinary read faults; it does not make forged MMIO
 * pointers safe. The exact stock observer traverses its normal permanent list
 * directly, so code matching cannot contain corrupt-list loops/faults or prove
 * arbitrary PTE integrity. This is a compatibility check under the initialized
 * stock kernel mapping/lifetime contract, with no hard timing guarantee.
 */
int owner_usb_static_mapping_check(const struct owner_usb_module_profile *held_profile,
    struct owner_usb_static_mapping *out);
#endif
