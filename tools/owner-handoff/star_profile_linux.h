/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_PROFILE_LINUX_H
#define OWNER_STAR_PROFILE_LINUX_H
struct owner_star_profile {
    unsigned long platform_driver, netdev_ops, saved_pdev;
    unsigned long pm_mutex, rtnl_mutex, raw_rtnl_unlock;
};
/* Preterminal compatibility check only. Caller owns distinct valid output/code
 * and serializes calls. Checks retained driver code/constant table bytes and
 * selected stable platform fields, never discarded init memory or MMIO. On
 * failure preserves output. No driver callback or unlock is invoked here.
 * Normal initialized kernel text is assumed stable, not arbitrary-writer proof.
 * The output is not device ownership, an authenticated kernel, a creation fence,
 * hardware readiness or a permission token. Actual binding and locks must follow.
 * Generated proprietary bytes are required through OWNER_STAR_PROFILE_DATA.
 */
int owner_star_profile_check(struct owner_star_profile *out);
#endif
