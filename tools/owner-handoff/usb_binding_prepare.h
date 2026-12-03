/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_BINDING_PREPARE_H
#define OWNER_USB_BINDING_PREPARE_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_USB_BINDING_ID_MASK 3u
#define OWNER_USB_BINDING_MAC_BYTES 0x4000ull
struct owner_usb_binding_observation {
    unsigned int id, ordinary_channels, tx_endpoints, rx_endpoints, qmu_supported;
    void *controller, *stock_regs;
};
struct owner_usb_binding_resource { uint64_t start, bytes; };
struct owner_usb_binding_ops {
    void *context;
    int (*pin_module)(void *, void **);
    int (*verify_module)(void *, void *module);
    int (*lookup_device)(void *, unsigned int id, void **);
    int (*trylock_device)(void *, void *device);
    int (*bind_hcd)(void *, void *module, void *device, unsigned int id,
                    void **hcd, struct owner_usb_binding_observation *);
    int (*validate_resource)(void *, void *module, struct owner_usb_binding_resource *);
    int (*map_resource)(void *, const struct owner_usb_binding_resource *, void **);
    void (*unmap)(void *, void *);
    void (*put_hcd)(void *, void *);
    void (*unlock_device)(void *, void *);
    void (*put_device)(void *, void *);
    void (*unpin_module)(void *, void *);
};
enum owner_usb_binding_phase {
    OWNER_USB_BINDING_FRESH = 0,
    OWNER_USB_BINDING_PREPARING,
    OWNER_USB_BINDING_HELD,
    OWNER_USB_BINDING_RELEASED,
    OWNER_USB_BINDING_FAILED,
    OWNER_USB_BINDING_TERMINAL
};
enum owner_usb_binding_result {
    OWNER_USB_BINDING_OK = 0,
    OWNER_USB_BINDING_INVALID = -1,
    OWNER_USB_BINDING_SPENT = -2,
    OWNER_USB_BINDING_CALLBACK_ERROR = -3,
    OWNER_USB_BINDING_BAD_OBSERVATION = -4,
    OWNER_USB_BINDING_TERMINAL_REFUSED = -5
};
enum owner_usb_binding_stage {
    OWNER_USB_BINDING_NO_STAGE = 0,
    OWNER_USB_BINDING_MODULE_PIN,
    OWNER_USB_BINDING_MODULE_PROFILE,
    OWNER_USB_BINDING_DEVICE_LOOKUP,
    OWNER_USB_BINDING_DEVICE_LOCK,
    OWNER_USB_BINDING_HCD_PROFILE,
    OWNER_USB_BINDING_RESOURCE,
    OWNER_USB_BINDING_MAP
};
struct owner_usb_binding_device {
    void *device, *hcd;
    unsigned int locked;
    struct owner_usb_binding_observation observed;
};
struct owner_usb_binding {
    enum owner_usb_binding_phase phase;
    enum owner_usb_binding_result result;
    enum owner_usb_binding_stage stage;
    int callback_error; /* Exact error from the failed acquisition/profile call. */
    unsigned int expected_mask, current_id; /* current_id2 for module/resource/map. */
    struct owner_usb_binding_ops ops;
    void *module, *mapping;
    struct owner_usb_binding_resource resource;
    struct owner_usb_binding_device devices[2];
};

/*
 * Portable lifecycle coordinator ONLY. All operations are unwired callbacks for
 * later actual Linux operations; no lookup, private-offset dereference, PM lock,
 * MMIO access, timer, CPU offlining or launch is implemented here.
 *
 * Zero-initialize state once. Caller serializes every entry/callback, keeps state
 * and ops storage valid/nonoverlapping, and retains callback code/context lifetime.
 * Only this coordinator may mutate state. Returned aliases are explicitly handled
 * below; mutable driver transfer state is not promised stable. Callbacks must not
 * reenter these APIs, mutate state or
 * alter any tracked ownership except their specified output/release. Ops are
 * copied at admission. expected_mask is nonzero
 * subset0x3: IDs0/1 are derived in ascending order, with no duplicate ID encoding
 * or missing-device skip. Required callbacks/arguments are validated before any
 * consumption. Invalid/spent calls preserve state and invoke no callbacks.
 *
 * pin_module must acquire an actual LIVE reviewed mtk_hcd module reference with
 * initialization disposal complete (module_init NULL/init_size0 checked under
 * module_mutex), before any embedded device lookup. verify_module must bind the actual loaded profile;
 * a name alone is insufficient. After successful lookup and nonblocking device
 * lock, bind_hcd must check driver owner, actual profile, HCD/private-size and safe
 * object/backlink prerequisites BEFORE inspecting candidate private state; then
 * it transfers an HCD reference plus scoped observations. Counts are checked for
 * candidate endpoints9 (includingEP0) and ordinary7/QMU or8/non-QMU. Observations
 * are not a coherent transfer snapshot, controller inventory or DMA ownership.
 *
 * For pin/lookup/bind/map, nonnull output transfers one owned reference/mapping handle
 * EVEN if the callback also returns an error; NULL transfers none. Initialize
 * outputs explicitly; failure must not hide owned resources in callback state.
 * Successful acquisitions require nonnull output. Duplicate device/HCD pointers
 * represent separate transferred references and are both released on rejection.
 * trylock returns0 only after acquiring the lock; nonzero means no lock acquired.
 * Every other acquisition/profile callback returns0 success/nonzero exact error.
 * Matching release callbacks are void, release exactly that acquisition, and may
 * neither fail nor change other tracked ownership. No implicit retries occur.
 *
 * validate_resource must bind actual current OF index1/resource to the verified
 * module mappings; core checks only aligned, overflow-free0x4000-byte geometry.
 * map_resource supplies a retained mapping handle: either an owned dynamic alias
 * or a separately verified permanent static mapping. Stock ioremap can reuse the
 * latter, so a new allocation or distinct virtual pointer is not guaranteed. The
 * matching unmap callback must release only the actual owned dynamic resource or
 * drop the static handle without removing its permanent mapping. Neither kind
 * proves exclusive reservation, verified power/access state or safe hardware
 * access. HCD rsrc_start is virtual
 * in this candidate and must not be used as an unchecked physical address.
 *
 * Invoke preparation in the existing guard's genuinely PM-held, scheduling-allowed
 * pre-offline phase, after the module pin if split by a later concrete adapter.
 * No PM-ownership boolean or duplicate acquisition is used. Callback contract
 * integration/lock ordering remains the later Linux adapter's responsibility.
 *
 * Failure unwinds EVERY acquired item in reverse order, with module last, retaining
 * result/stage/error/observations. Success keeps refs, locks and map. Explicit
 * release_preterminal unwinds success while still before terminal entry. Once
 * retain_for_terminal changes HELD->TERMINAL, no API can release/reset/reprepare;
 * failed/spent terminal calls preserve every resource. This lifecycle transition
 * does not itself establish terminal CPU exclusion, watchdog or launch readiness.
 * The real callsite must transition before irreversible use and never reclaim on
 * any later result. No per-resource early release exists.
 */
enum owner_usb_binding_result owner_usb_binding_prepare(struct owner_usb_binding *,
    const struct owner_usb_binding_ops *, unsigned int expected_mask);
enum owner_usb_binding_result owner_usb_binding_release_preterminal(struct owner_usb_binding *);
enum owner_usb_binding_result owner_usb_binding_retain_for_terminal(struct owner_usb_binding *);
#endif
