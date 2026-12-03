/* SPDX-License-Identifier: MIT */
/* One stock audio metadata observation. No getter, pool access or hardware IO. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "audio_metadata_capture.h"

#define DIAGNOSTIC_PROFILE "mg186-audio-metadata-diag-v1"
#define SNAPSHOT_HEX_BYTES (2u * OWNER_AUDIO_METADATA_SNAPSHOT_BYTES + 1u)
#define RECEIPT_FORMAT "format=MG186-AUDIO-METADATA-DIAG-1 profile=" \
    DIAGNOSTIC_PROFILE " run=%s status=%s stage=%s errno=%d reference=%s" \
    " captured=%u different=%d first=%s second=%s readiness=0 mmio=none"

static int arm;
static char profile[64];
static char run[33];
static char receipt[768] = "format=MG186-AUDIO-METADATA-DIAG-1 status=NOT_RUN";
static bool attempted;
/* Caller-owned storage stays off the kernel stack. No foreign pointers are
 * retained after the observation's genuine module reference is released. */
static struct owner_audio_metadata_workspace profile_workspace;
static struct owner_audio_metadata_profile observed_profile;
static struct owner_audio_metadata_capture_workspace capture_workspace;
static struct owner_audio_metadata_observation observation;
static char first_hex[SNAPSHOT_HEX_BYTES], second_hex[SNAPSHOT_HEX_BYTES];

module_param(arm, int, 0400);
module_param_string(profile, profile, sizeof(profile), 0400);
module_param_string(run, run, sizeof(run), 0400);
module_param_string(receipt, receipt, sizeof(receipt), 0400);
MODULE_PARM_DESC(arm, "Required 1: one fixed read-only audio metadata observation");
MODULE_PARM_DESC(profile, "Required mg186-audio-metadata-diag-v1");
MODULE_PARM_DESC(run, "Fresh 32 lowercase hexadecimal observation identity");
MODULE_PARM_DESC(receipt, "Root-readable raw snapshot; init replaces any load-time value");

static int valid_run(void)
{
    unsigned int i;
    if (strnlen(run, sizeof(run)) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!((run[i] >= '0' && run[i] <= '9') ||
              (run[i] >= 'a' && run[i] <= 'f'))) return 0;
    return 1;
}

/* Encode the original ARM32 little-endian bytes, not guessed address meanings. */
static void snapshot_hex(char *out,
    const struct owner_audio_metadata_snapshot *snapshot)
{
    static const char digits[] = "0123456789abcdef";
    const unsigned char *bytes = (const unsigned char *)snapshot;
    unsigned int i;
    for (i = 0; i < OWNER_AUDIO_METADATA_SNAPSHOT_BYTES; ++i) {
        out[2 * i] = digits[bytes[i] >> 4];
        out[2 * i + 1] = digits[bytes[i] & 15];
    }
    out[2 * OWNER_AUDIO_METADATA_SNAPSHOT_BYTES] = 0;
}

static int __init owner_audio_metadata_diag_init(void)
{
    struct module *held = NULL;
    const char *stage = "admission", *reference = "none";
    unsigned int captured = 0;
    int rc = -EINVAL, run_ok, different = -1;

    /* Bound all substituted strings plus decimal integers conservatively. */
    BUILD_BUG_ON(sizeof(RECEIPT_FORMAT) + 32 + 4 + 9 + 11 + 8 + 10 + 11 +
        2 * SNAPSHOT_HEX_BYTES > sizeof(receipt));
    BUILD_BUG_ON(sizeof(struct owner_audio_metadata_snapshot) !=
        OWNER_AUDIO_METADATA_SNAPSHOT_BYTES);
    if (attempted) return 0; /* Never retry or overwrite the first result. */
    attempted = true;
    run_ok = valid_run();
    if (arm != 1) { rc = -EPERM; goto publish; }
    if (strcmp(profile, DIAGNOSTIC_PROFILE) || !run_ok) goto publish;

    stage = "pin";
    rc = owner_audio_metadata_pin_stock(&held);
    if (rc) goto publish; /* Failed pin transfers no reference. */
    stage = "profile";
    rc = owner_audio_metadata_verify_stock(held, &profile_workspace,
        &observed_profile);
    if (!rc) {
        stage = "capture";
        rc = owner_audio_metadata_capture_stock(&observed_profile,
            &capture_workspace, &observation);
    }
    module_put(held); /* Exactly once after every successful pin, even failure. */
    held = NULL;
    reference = "released";
    if (!rc) {
        snapshot_hex(first_hex, &observation.first);
        snapshot_hex(second_hex, &observation.second);
        different = observation.different;
        captured = 1;
        stage = "complete";
    }

publish:
    memset(&profile_workspace, 0, sizeof(profile_workspace));
    memset(&observed_profile, 0, sizeof(observed_profile));
    memset(&capture_workspace, 0, sizeof(capture_workspace));
    memset(&observation, 0, sizeof(observation));
    /* Read only after insmod returns. Load success includes recorded FAIL.
     * PASS means acquisition only: unequal/zero snapshots remain valid output.
     * Only validated run text and raw local copies reach this root-only file. */
    scnprintf(receipt, sizeof(receipt), RECEIPT_FORMAT,
        run_ok ? run : "invalid", rc ? "FAIL" : "PASS", stage, rc, reference,
        captured, different, captured ? first_hex : "none",
        captured ? second_hex : "none");
    memset(first_hex, 0, sizeof(first_hex));
    memset(second_hex, 0, sizeof(second_hex));
    return 0;
}

static void __exit owner_audio_metadata_diag_exit(void)
{
    /* No target reference, mapping, timer, worker or callback remains held. */
}

module_init(owner_audio_metadata_diag_init);
module_exit(owner_audio_metadata_diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner audio metadata snapshot; no pool IO, playback or handoff");
