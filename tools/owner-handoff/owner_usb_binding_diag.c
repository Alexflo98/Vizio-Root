/* SPDX-License-Identifier: MIT */
/* Reversible, PM-held binding snapshot. No register IO or terminal transition. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/kallsyms.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "usb_binding_linux.h"

#define DIAGNOSTIC_PROFILE "mg186-usb-binding-diag-v1"
#define EXPECTED_MASK 2u
#define RECEIPT_FORMAT "format=MG186-USB-BINDING-DIAG-1 profile=" \
    DIAGNOSTIC_PROFILE " run=%s status=%s step=%s errno=%d" \
    " prepare_called=%u prepare_rc=%d release_called=%u release_rc=%d" \
    " binding_phase=%u binding_stage=%u id=%u callback_errno=%d" \
    " cleanup=%s pm=%s self_pin=%s expected_mask=2 snapshot=1" \
    " binding_retained=%s mmio=none"

static int arm;
static char profile[64];
static char run[33];
static char receipt[640] = "format=MG186-USB-BINDING-DIAG-1 status=NOT_RUN";
static bool attempted;
/* Exclusive zero-once state. Never copy this large workspace onto the stack. */
static struct owner_usb_binding_linux state;

module_param(arm, int, 0400);
module_param_string(profile, profile, sizeof(profile), 0400);
module_param_string(run, run, sizeof(run), 0400);
module_param_string(receipt, receipt, sizeof(receipt), 0400);
MODULE_PARM_DESC(arm, "Required 1: allow one reversible binding observation");
MODULE_PARM_DESC(profile, "Required mg186-usb-binding-diag-v1");
MODULE_PARM_DESC(run, "Fresh 32 lowercase hexadecimal observation identity");
MODULE_PARM_DESC(receipt, "Output snapshot; init replaces any load-time value");

static int valid_run(void)
{
    unsigned int i;
    if (strnlen(run, sizeof(run)) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!((run[i] >= '0' && run[i] <= '9') ||
              (run[i] >= 'a' && run[i] <= 'f'))) return 0;
    return 1;
}

static int stock_services(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    return (unsigned long)kallsyms_lookup_name == 0xc007e1ccUL &&
        (unsigned long)mutex_trylock == 0xc040b310UL &&
        (unsigned long)mutex_unlock == 0xc040b39cUL &&
        (unsigned long)__module_get == 0xc007a5a8UL;
}

static int owned_empty(void)
{
    unsigned int id;
    if (state.binding.module || state.binding.mapping ||
        state.static_handle.base || state.static_handle.physical ||
        state.static_handle.bytes) return 0;
    for (id = 0; id < 2; ++id)
        if (state.binding.devices[id].device ||
            state.binding.devices[id].hcd || state.binding.devices[id].locked)
            return 0;
    return 1;
}

static int __init owner_usb_binding_diag_init(void)
{
    struct mutex *pm;
    unsigned long pm_address;
    const char *step = "admission", *cleanup = "not-needed";
    const char *pm_status = "not-acquired", *self_pin = "none";
    const char *binding_retained = "0";
    unsigned int prepare_called = 0, release_called = 0;
    unsigned int phase = 0, stage = 0, id = 2;
    int prepare_rc = 0, release_rc = 0, callback_errno = 0;
    int rc = -EINVAL, run_ok, cleanup_ok;

    /* Overcounts every substitution, including unsigned and signed extremes. */
    BUILD_BUG_ON(sizeof(RECEIPT_FORMAT) + 32 + 4 + 10 + 5 * 11 +
                 5 * 10 + 11 + 12 + 4 + 11 > sizeof(receipt));
    if (attempted) return 0; /* Preserve first receipt; never retry in place. */
    attempted = true;
    run_ok = valid_run();
    if (arm != 1) { rc = -EPERM; goto publish; }
    if (strcmp(profile, DIAGNOSTIC_PROFILE) || !run_ok) goto publish;

    step = "services";
    if (!stock_services()) { rc = -ENOSYS; goto publish; }
    step = "pm-resolve";
    pm_address = kallsyms_lookup_name("pm_mutex");
    if (pm_address != 0xc05d29a8UL) { rc = -ENODEV; goto publish; }
    pm = (struct mutex *)pm_address;
    step = "pm-lock";
    if (!mutex_trylock(pm)) { rc = -EBUSY; goto publish; }

    /* This is actual PM ownership, in a scheduling-allowed init context. The
     * binder does not acquire PM again. No CPU, IRQ or watchdog state changes. */
    step = "prepare";
    prepare_called = 1;
    prepare_rc = owner_usb_binding_prepare_stock(&state, EXPECTED_MASK);
    stage = state.binding.stage;
    id = state.binding.current_id;
    callback_errno = state.binding.callback_error;
    rc = prepare_rc ? (callback_errno ? callback_errno : -EIO) : 0;
    if (!prepare_rc) {
        step = "release";
        release_called = 1;
        release_rc = owner_usb_binding_release_preterminal_stock(&state);
        if (release_rc) rc = -EIO;
    }
    phase = state.binding.phase;
    cleanup_ok = owned_empty() &&
        ((!prepare_rc && !release_rc && phase == OWNER_USB_BINDING_RELEASED) ||
         (prepare_rc && (phase == OWNER_USB_BINDING_FAILED ||
                         phase == OWNER_USB_BINDING_FRESH)));
    if (!cleanup_ok) {
        /* Unreachable under the exclusive coordinator contract: release from
         * HELD uses infallible callbacks. Do not retry or force unknown cleanup.
         * The loader already keeps THIS_MODULE alive during init; one extra
         * reference now prevents normal unload after return. Forced unload is
         * excluded by the linked stock-profile build. This is code-lifetime
         * preservation, not corruption recovery or a promise resources are safe.
         * Keep residual state intact, but never strand our known PM ownership. */
        __module_get(THIS_MODULE);
        self_pin = "held";
        binding_retained = "unconfirmed";
        cleanup = "unconfirmed";
        step = "cleanup";
        rc = -EUCLEAN;
    } else {
        cleanup = "confirmed";
    }
    mutex_unlock(pm); /* Exactly once, only after successful PM trylock. */
    pm_status = "released";
    if (cleanup_ok) {
        /* The profile and observations held borrowed pointers, now historical.
         * Clear only after actual reverse cleanup and PM release completed. */
        memset(&state, 0, sizeof(state));
        if (!rc) step = "complete";
    }

publish:
    /* Load success includes recorded FAIL. Read only after insmod returns and
     * require the fresh identity and PASS; *_called=0 makes its rc non-evidence.
     * No addresses or unvalidated input are published. */
    scnprintf(receipt, sizeof(receipt), RECEIPT_FORMAT,
        run_ok ? run : "invalid", rc ? "FAIL" : "PASS", step, rc,
        prepare_called, prepare_rc, release_called, release_rc,
        phase, stage, id, callback_errno, cleanup, pm_status, self_pin,
        binding_retained);
    return 0;
}

static void __exit owner_usb_binding_diag_exit(void)
{
    /* Normal init paths release everything. The exceptional self-reference
     * refuses normal unload; do not invent a second cleanup/retry entry here. */
}

module_init(owner_usb_binding_diag_init);
module_exit(owner_usb_binding_diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner USB binding snapshot with reversible PM-held references");
