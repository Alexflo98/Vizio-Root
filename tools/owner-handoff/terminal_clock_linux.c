/* SPDX-License-Identifier: MIT */
#include <linux/kallsyms.h>
#include <linux/smp.h>
#include <linux/string.h>
#include "terminal_clock_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_ARM_ARCH_TIMER) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || CONFIG_PHYS_OFFSET != 0
#error "Terminal clock resolver requires the reviewed stock MG186 ARM32 profile"
#endif

/* Archived Image SHA256 5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883.
 * Both differently named leaves use physical-counter opcode0 in this Image. */
static const unsigned char physical_leaf[12] = {
    0x6f, 0xf0, 0x7f, 0xf5, 0x0e, 0x0f, 0x51, 0xec,
    0x1e, 0xff, 0x2f, 0xe1
};
static const unsigned char cached_rate_getter[16] = {
    0x04, 0x30, 0x9f, 0xe5, 0x18, 0x00, 0x93, 0xe5,
    0x1e, 0xff, 0x2f, 0xe1, 0x10, 0x27, 0x73, 0xc0
};

int owner_terminal_clock_prepare_stock(struct owner_terminal_clock *state)
{
    struct owner_terminal_clock_binding binding;
    unsigned long pct, vct, slot, rate;

    if (!state)
        return OWNER_TERMINAL_CLOCK_INVALID;
    if (state->phase != OWNER_TERMINAL_CLOCK_FRESH)
        return OWNER_TERMINAL_CLOCK_SPENT;
    if (raw_smp_processor_id() != 0)
        return OWNER_TERMINAL_CLOCK_STOCK_WRONG_CPU;

    pct = kallsyms_lookup_name("arch_counter_get_cntpct");
    vct = kallsyms_lookup_name("arch_counter_get_cntvct");
    slot = kallsyms_lookup_name("arch_timer_read_counter");
    rate = kallsyms_lookup_name("arch_timer_get_rate");
    if (pct != 0xc029496cUL || vct != 0xc0294978UL ||
        slot != 0xc05dfd80UL || rate != 0xc0294dd8UL)
        return OWNER_TERMINAL_CLOCK_STOCK_PROFILE;
    if (memcmp((const void *)pct, physical_leaf, sizeof(physical_leaf)) ||
        memcmp((const void *)vct, physical_leaf, sizeof(physical_leaf)) ||
        memcmp((const void *)rate, cached_rate_getter, sizeof(cached_rate_getter)))
        return OWNER_TERMINAL_CLOCK_STOCK_PROFILE;

    binding.selected_reader_slot = (owner_terminal_counter_fn const *)slot;
    binding.get_rate = (owner_terminal_rate_fn)rate;
    binding.physical_helpers[0] = (owner_terminal_counter_fn)pct;
    binding.physical_helpers[1] = (owner_terminal_counter_fn)vct;
    return owner_terminal_clock_prepare(state, &binding);
}
