/* SPDX-License-Identifier: MIT */
/* Reversible, PM-held xHCI binding snapshot. No IO or terminal transition. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/kallsyms.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "xhci_binding_linux.h"

#if !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD)
#error "xHCI diagnostic requires normal unload and excludes forced unload"
#endif

#define DIAGNOSTIC_PROFILE "mg186-xhci-binding-diag-v1"
#define RECEIPT_FORMAT "format=MG186-XHCI-BINDING-DIAG-1 profile=" \
    DIAGNOSTIC_PROFILE " run=%s status=%s step=%s errno=%d" \
    " prepare_called=%u prepare_rc=%d release_called=%u release_rc=%d" \
    " binding_phase=%u binding_stage=%u binding_errno=%d" \
    " cleanup=%s pm=%s self_pin=%s snapshot=1 binding_retained=%s mmio=none"

static int arm;
static char profile[64];
static char run[33];
static char receipt[640] = "format=MG186-XHCI-BINDING-DIAG-1 status=NOT_RUN";
static bool attempted;
/* Exclusive zero-once state, kept static through the entire observation. */
static struct owner_xhci_binding state;

module_param(arm, int, 0400);
module_param_string(profile, profile, sizeof(profile), 0400);
module_param_string(run, run, sizeof(run), 0400);
module_param_string(receipt, receipt, sizeof(receipt), 0400);
MODULE_PARM_DESC(arm, "Required 1: allow one reversible xHCI binding observation");
MODULE_PARM_DESC(profile, "Required mg186-xhci-binding-diag-v1");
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
    /* The built-in profile and permanent-map numbers are historical borrowed
     * observations, not an acquired module reference or owned IO mapping. */
    return !state.device && !state.primary && !state.shared && !state.device_locked;
}

static int __init owner_xhci_binding_diag_init(void)
{
    struct mutex *pm;
    unsigned long pm_address;
    const char *step = "admission", *cleanup = "not-needed";
    const char *pm_status = "not-acquired", *self_pin = "none";
    const char *binding_retained = "0";
    unsigned int prepare_called = 0, release_called = 0;
    unsigned int phase = 0, stage = 0;
    int prepare_rc = 0, release_rc = 0, binding_errno = 0;
    int rc = -EINVAL, run_ok, cleanup_ok;

    /* Overcounts every substitution, including unsigned and signed extremes. */
    BUILD_BUG_ON(sizeof(RECEIPT_FORMAT) + 32 + 4 + 10 + 4 * 11 +
                 4 * 10 + 11 + 12 + 4 + 11 > sizeof(receipt));
    if (attempted) return 0; /* Preserve the first receipt; no in-place retry. */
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

    /* Actual PM ownership in scheduling-allowed init context. The direct
     * binder does not acquire PM again or change CPU/IRQ/watchdog state. */
    step = "prepare";
    prepare_called = 1;
    prepare_rc = owner_xhci_binding_prepare_stock(&state);
    stage = state.stage;
    binding_errno = state.error;
    rc = prepare_rc ? (binding_errno ? binding_errno : -EIO) : 0;
    if (!prepare_rc) {
        step = "release";
        release_called = 1;
        release_rc = owner_xhci_binding_release_preterminal_stock(&state);
        if (release_rc) rc = -EIO;
    }
    phase = state.phase;
    cleanup_ok = owned_empty() &&
        ((!prepare_rc && !release_rc && phase == OWNER_XHCI_BINDING_RELEASED) ||
         (prepare_rc && (phase == OWNER_XHCI_BINDING_FAILED ||
                         phase == OWNER_XHCI_BINDING_FRESH)));
    if (!cleanup_ok) {
        /* Unreachable under the exclusive binder contract, whose release
         * services are infallible. Do not retry or force unknown cleanup.
         * The loader holds THIS_MODULE during init; one additional reference
         * prevents normal unload after return. Forced unload is excluded above.
         * This preserves code lifetime, not resource safety or recovery. Keep
         * residual state intact, but never strand our known PM ownership. */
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
        /* Save stage/error first, then wipe historical borrowed observations
         * only after actual reverse cleanup and PM release have completed. */
        memset(&state, 0, sizeof(state));
        if (!rc) step = "complete";
    }

publish:
    /* Load success includes recorded FAIL. Require a fresh matching identity
     * and PASS after insmod returns; *_called=0 makes that rc non-evidence.
     * No addresses, claimed module refs or unvalidated inputs are published. */
    scnprintf(receipt, sizeof(receipt), RECEIPT_FORMAT,
        run_ok ? run : "invalid", rc ? "FAIL" : "PASS", step, rc,
        prepare_called, prepare_rc, release_called, release_rc,
        phase, stage, binding_errno, cleanup, pm_status, self_pin, binding_retained);
    return 0;
}

static void __exit owner_xhci_binding_diag_exit(void)
{
    /* Normal init paths release everything. Exceptional self-reference refuses
     * normal unload; do not invent a second cleanup/retry entry here. */
}

module_init(owner_xhci_binding_diag_init);
module_exit(owner_xhci_binding_diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner xHCI binding snapshot with reversible PM-held references");
