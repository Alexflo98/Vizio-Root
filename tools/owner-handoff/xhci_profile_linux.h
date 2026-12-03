/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_PROFILE_LINUX_H
#define OWNER_XHCI_PROFILE_LINUX_H

struct owner_xhci_profile {
    /* struct platform_driver BASE; caller adds typed offsetof(driver). */
    unsigned long platform_driver;
    unsigned long hc_driver;
    unsigned int hcd_private_bytes;
};

/* Preparation-only check of the reviewed built-in MG186 xHCI profile. Caller
 * owns valid distinct output/code storage, serializes calls and retains their
 * lifetime. Normal initialized stock kernel text/tables are assumed stable;
 * this is not protection against arbitrary kernel writers or corrupt pointers.
 *
 * Binds exact symbols, retained code/constant bytes and selected immutable
 * platform/hc_driver fields. The latter's expected initialized values are
 * generated offline; no discarded init memory is read and no driver function
 * is called. No device/private HCD fields, OF resource, mapping or MMIO is read.
 * Built-in owner NULL is expected; no nonexistent module reference is acquired.
 *
 * Zero publishes the complete output; every failure preserves it unchanged.
 * Output is scoped compatibility information, not whole-kernel authentication,
 * device lifetime/ownership, complete controller coverage or launch readiness.
 * The later binder still needs actual PM ownership, device lock/HCD references,
 * generic/private backlinks, resource and mapping checks. Do not invoke after
 * terminal commitment. Safe reads do not contain forged MMIO or bus stalls.
 * Production requires private immutable OWNER_XHCI_PROFILE_DATA include.
 */
int owner_xhci_profile_check(struct owner_xhci_profile *out);
#endif
