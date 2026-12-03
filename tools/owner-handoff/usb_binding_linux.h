/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_BINDING_LINUX_H
#define OWNER_USB_BINDING_LINUX_H
#include "usb_binding_prepare.h"
#include "usb_static_mapping_linux.h"

/* An owner-owned descriptor of a verified permanent static map. Releasing this
 * descriptor never unmaps the kernel's permanent mapping. */
struct owner_usb_binding_static_handle {
    unsigned long base;
    uint32_t physical, bytes;
};

struct owner_usb_binding_linux {
    struct owner_usb_binding binding;
    struct owner_usb_module_profile_workspace workspace;
    struct owner_usb_module_profile profile;
    struct owner_usb_static_mapping static_mapping;
    struct owner_usb_binding_static_handle static_handle;
};

/* Real stock MG186 ARM32 preparation adapter. Zero-initialize once, exclusively
 * own this state, and retain state/code lifetime throughout every held resource.
 * No concurrent/reentrant calls or direct state mutation. The caller must
 * genuinely hold the stock PM mutex in a scheduling-allowed pre-offline phase;
 * this adapter neither acquires it again nor substitutes an ownership boolean.
 *
 * prepare_stock uses the portable consume-once coordinator with actual module,
 * platform-device, mutex and HCD reference operations. Expected IDs are a nonzero
 * subset of0/1. Every requested device must match; omitted IDs are not declared
 * absent/idle and no complete-controller inventory follows. Candidate private
 * fields are read only after retained profile, locked device, typed generic HCD
 * prerequisites and extra HCD reference acquisition. No driver callback, USB
 * register access, active-transfer snapshot, CPU offlining or launch occurs.
 *
 * The current first compatible OF node's index1 resource must be MEM at
 * f0050000..f0053fff. This stock has OF_DYNAMIC disabled: of_node_put is paired
 * at source level but compiles to a no-op for permanent tree nodes. The adapter
 * retains copied resource observations, not a fabricated node reference.
 * Permanent static mapping metadata must agree with that current resource and
 * the selected HCD/controller links. No dynamic mapping fallback or ioremap is
 * used. A successful mapping handle belongs to this state; its release clears
 * only the descriptor, never the stock mapping.
 *
 * Failure cleans acquired resources in reverse order; module last. Success
 * retains module/device/HCD references and device locks until explicit
 * preterminal release or terminal retention. Caller must transition before any
 * irreversible terminal use. After TERMINAL no normal cleanup/unlock/put path
 * is admitted. Retained observations after release are historical numbers only.
 *
 * Device locks exclude normal unbind, not running submissions/IRQs/timers. PM
 * ownership, stable kernel mapping contracts and the separate terminal CPU
 * guard remain essential integration conditions. Safe metadata reads do not
 * contain arbitrary forged MMIO pointers, broken kernel helpers or bus stalls.
 * This preparation has no hard wall-time bound or DMA/launch readiness claim.
 */
enum owner_usb_binding_result owner_usb_binding_prepare_stock(
    struct owner_usb_binding_linux *state, unsigned int expected_mask);
enum owner_usb_binding_result owner_usb_binding_release_preterminal_stock(
    struct owner_usb_binding_linux *state);
enum owner_usb_binding_result owner_usb_binding_retain_for_terminal_stock(
    struct owner_usb_binding_linux *state);
#endif
