/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_BINDING_LINUX_H
#define OWNER_XHCI_BINDING_LINUX_H
#include "xhci_profile_linux.h"
#include "xhci_static_mapping_linux.h"

struct device;
struct usb_hcd;

enum owner_xhci_binding_phase {
    OWNER_XHCI_BINDING_FRESH = 0,
    OWNER_XHCI_BINDING_PREPARING,
    OWNER_XHCI_BINDING_HELD,
    OWNER_XHCI_BINDING_RELEASED,
    OWNER_XHCI_BINDING_FAILED,
    OWNER_XHCI_BINDING_TERMINAL
};
enum owner_xhci_binding_result {
    OWNER_XHCI_BINDING_OK = 0,
    OWNER_XHCI_BINDING_INVALID = -1,
    OWNER_XHCI_BINDING_SPENT = -2,
    OWNER_XHCI_BINDING_ERROR = -3,
    OWNER_XHCI_BINDING_TERMINAL_REFUSED = -4
};
enum owner_xhci_binding_stage {
    OWNER_XHCI_BINDING_NO_STAGE = 0,
    OWNER_XHCI_BINDING_SERVICES,
    OWNER_XHCI_BINDING_PROFILE,
    OWNER_XHCI_BINDING_DEVICE_LOOKUP,
    OWNER_XHCI_BINDING_DEVICE_LOCK,
    OWNER_XHCI_BINDING_PRIMARY,
    OWNER_XHCI_BINDING_SHARED,
    OWNER_XHCI_BINDING_RESOURCE,
    OWNER_XHCI_BINDING_MAPPING
};
struct owner_xhci_binding {
    enum owner_xhci_binding_phase phase;
    enum owner_xhci_binding_result result;
    enum owner_xhci_binding_stage stage;
    int error;
    struct device *device;
    struct usb_hcd *primary, *shared;
    unsigned int device_locked;
    struct owner_xhci_profile profile;
    struct owner_xhci_static_mapping mapping;
    /* Borrowed numeric observations; never register IO or independent refs. */
    unsigned long wrapper, xhci, registers, operational;
    unsigned long resource_start, resource_bytes;
};

/* Direct, consume-once MG186 Linux metadata/lifetime preparation. Caller must
 * zero this state once, exclusively own it, forbid concurrent/reentrant entries,
 * and genuinely hold the stock system PM mutex while scheduling is allowed.
 * This API neither acquires PM nor substitutes an ownership assertion for it.
 * All state/code must live through retained resources; no direct state mutation.
 *
 * Profile verification precedes private reads. The built-in driver has owner
 * NULL and needs no module pin. Actual platform lookup and nonblocking device
 * mutex protect normal unbind; both primary/shared HCD allocations receive extra
 * references. The vendor xhci object is embedded in primary->hcd_priv; it is not
 * obtained by dereferencing the primary private word. Current device OF node,
 * resource0 and permanent map metadata are checked without accessing registers.
 * No dynamic map, candidate callback, runtime-PM request, power operation, CPU
 * change, halt or terminal entry is performed.
 *
 * System PM/device mutexes do not establish runtime-PM exclusion, frozen transfer
 * state, powered/access-safe hardware, complete DMA coverage or halt readiness.
 * Running controller writers and the later terminal CPU/access contract remain
 * separate. No hard wall-time bound or arbitrary kernel-corruption containment.
 * OF_DYNAMIC is excluded, so paired node get/put are static-tree no-ops.
 *
 * Failure releases acquired shared/primary HCD refs, then unlocks and puts the
 * device. Success retains them until explicit preterminal release or terminal
 * retention. Static map observations allocate no resource and are never unmapped.
 * Errors preserve stage/error and historical observations. Invalid/spent entries
 * preserve state and call nothing. After retain_for_terminal, normal cleanup is
 * refused on every outcome: no unlock, free, resume or retry is supported.
 * This phase change itself establishes neither CPU exclusion nor hardware halt.
 */
enum owner_xhci_binding_result owner_xhci_binding_prepare_stock(
    struct owner_xhci_binding *state);
enum owner_xhci_binding_result owner_xhci_binding_release_preterminal_stock(
    struct owner_xhci_binding *state);
enum owner_xhci_binding_result owner_xhci_binding_retain_for_terminal_stock(
    struct owner_xhci_binding *state);
#endif
