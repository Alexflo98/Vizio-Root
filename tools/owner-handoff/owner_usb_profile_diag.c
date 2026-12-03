/* SPDX-License-Identifier: MIT */
/* One preparation-only observation. No USB register or candidate callback IO. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "usb_static_mapping_linux.h"

#define DIAGNOSTIC_PROFILE "mg186-usb-profile-diag-v1"
#define RECEIPT_FORMAT "format=MG186-USB-PROFILE-DIAG-1 profile=" \
    DIAGNOSTIC_PROFILE " run=%s status=%s stage=%s errno=%d reference=%s" \
    " snapshot=1 binding_retained=0 mmio=none"

static int arm;
static char profile[64];
static char run[33];
static char receipt[384] = "format=MG186-USB-PROFILE-DIAG-1 status=NOT_RUN";
static bool attempted;
/* Scratch stays off the kernel stack and is cleared after the borrowed lifetime. */
static struct owner_usb_module_profile_workspace workspace;
static struct owner_usb_module_profile observed_profile;
static struct owner_usb_static_mapping observed_mapping;

module_param(arm, int, 0400);
module_param_string(profile, profile, sizeof(profile), 0400);
module_param_string(run, run, sizeof(run), 0400);
module_param_string(receipt, receipt, sizeof(receipt), 0400);
MODULE_PARM_DESC(arm, "Required 1: allow one read-only profile observation");
MODULE_PARM_DESC(profile, "Required mg186-usb-profile-diag-v1");
MODULE_PARM_DESC(run, "Fresh 32 lowercase hexadecimal observation identity");
MODULE_PARM_DESC(receipt, "Output snapshot; init always replaces any load-time value");

static int valid_run(void)
{
    unsigned int i;
    if (strnlen(run, sizeof(run)) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!((run[i] >= '0' && run[i] <= '9') ||
              (run[i] >= 'a' && run[i] <= 'f'))) return 0;
    return 1;
}

static int __init owner_usb_profile_diag_init(void)
{
    struct module *held = NULL;
    const char *stage = "admission", *reference = "none";
    int rc = -EINVAL, run_ok;

    /* Conservative expansion bound includes the longest strings and int errno. */
    BUILD_BUG_ON(sizeof(RECEIPT_FORMAT) + 32 + 4 + 9 + 11 + 8 > sizeof(receipt));
    if (attempted) return 0; /* Preserve the first receipt; never retry in place. */
    attempted = true;
    run_ok = valid_run();
    if (arm != 1) { rc = -EPERM; goto publish; }
    if (strcmp(profile, DIAGNOSTIC_PROFILE) || !run_ok) goto publish;

    stage = "pin";
    rc = owner_usb_module_pin_stock(&held);
    if (rc) goto publish; /* The pin contract transfers no reference on failure. */
    stage = "profile";
    rc = owner_usb_module_verify_stock(held, &workspace, &observed_profile);
    if (!rc) {
        stage = "mapping";
        rc = owner_usb_static_mapping_check(&observed_profile, &observed_mapping);
    }
    module_put(held); /* Exactly once after every successful pin, including FAIL. */
    held = NULL;
    reference = "released";
    if (!rc) stage = "complete";

publish:
    memset(&workspace, 0, sizeof(workspace));
    memset(&observed_profile, 0, sizeof(observed_profile));
    memset(&observed_mapping, 0, sizeof(observed_mapping));
    /* No raw addresses or unvalidated input appear in the result. Read only
     * after insmod returns: load success deliberately includes recorded FAIL. */
    scnprintf(receipt, sizeof(receipt), RECEIPT_FORMAT,
        run_ok ? run : "invalid", rc ? "FAIL" : "PASS", stage, rc, reference);
    return 0;
}

static void __exit owner_usb_profile_diag_exit(void)
{
    /* The observation holds no target reference, mapping, timer or work item. */
}

module_init(owner_usb_profile_diag_init);
module_exit(owner_usb_profile_diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner USB profile diagnostic snapshot; no register IO or handoff");
