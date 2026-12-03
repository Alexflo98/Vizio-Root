/* SPDX-License-Identifier: MIT */
/* Host mocks around the actual generated C slices, supplied by the Python test. */
#include <errno.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define noinline __attribute__((noinline))
#define __noreturn __attribute__((noreturn))
typedef uint32_t u32;
struct mutex { int unused; };
struct page { int unused; };
struct cpumask { unsigned int bits; };
static unsigned long checks, cases;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum event { LOOKUP_API, LOOKUP_PM, LOG, TRYLOCK, AFFINITY, CURRENT_CPU,
    OFFLINE, ONLINE, PREPARE, STAGE101, PREEMPT_OFF, IRQ_SAVE, FIQ_OFF,
    IRQ_RESTORE, PREEMPT_ON, UNLOCK, STAGE102, WD_COUNT, WD_ARM, BARRIER,
    STAGE103, HOOK, JUMP, PARK, RESTORE_TABLES, UNREGISTER, UNMAP, FREE, VFREE };
struct model {
    enum event events[64];
    unsigned int used, flags, preempt, mutex_owned, mutex_busy;
    unsigned int lookup_missing, api_called, gate, current_index, mask_index;
    unsigned int current_results[3], mask_results[2];
    int affinity_result, api_result;
    unsigned int cleaned, jump_called, wd_count, wd_armed;
} m;
static jmp_buf park_return;
static struct mutex pm_object;
static struct cpumask cpu0 = {1}, online_mask = {1};
static const struct cpumask *cpu_online_mask = &online_mask;
static char watchdog_storage[0x200];
static void *watchdog_map;
static u32 log_storage[16], *handoff_log_page;
static int die_trace_registered, die_trace;
static unsigned long bootlog_phys = 0x1000000;
static unsigned int trace_reset = 4;
#define PAGE_SHIFT 12
#define current ((void *)1)

static void event(enum event e)
{ CHECK(m.used < 64); m.events[m.used++] = e; }
static void log_message(const char *format, ...)
{
    (void)format;
    CHECK(!(m.flags & 0x80)); /* No diagnostic calls in the masked terminal path. */
    CHECK(!m.wd_armed);
    event(LOG);
}
#define pr_err log_message
#define pr_emerg log_message
static int disable_nonboot_cpus(void)
{
    CHECK(m.mutex_owned && m.preempt == 0 && !(m.flags & 0x80));
    ++m.api_called; event(OFFLINE);
    if (!m.api_result) m.gate = 1;
    return m.api_result;
}
static int (*p_disable_nonboot_cpus)(void);
static struct mutex *p_pm_mutex;
static unsigned long kallsyms_lookup_name(const char *name)
{
    if (!strcmp(name, "disable_nonboot_cpus")) {
        event(LOOKUP_API);
        return m.lookup_missing & 1 ? 0 : (unsigned long)disable_nonboot_cpus;
    }
    CHECK(!strcmp(name, "pm_mutex"));
    event(LOOKUP_PM);
    return m.lookup_missing & 2 ? 0 : (unsigned long)&pm_object;
}
static int mutex_trylock(struct mutex *p)
{
    CHECK(p == &pm_object && !m.mutex_owned && !m.preempt && !(m.flags & 0x80));
    event(TRYLOCK);
    if (m.mutex_busy) return 0;
    m.mutex_owned = 1; return 1;
}
static void mutex_unlock(struct mutex *p)
{
    CHECK(p == &pm_object && m.mutex_owned && !m.preempt && !(m.flags & 0x80));
    CHECK(!m.wd_armed);
    event(UNLOCK); m.mutex_owned = 0;
}
static const struct cpumask *cpumask_of(unsigned int cpu)
{ CHECK(cpu == 0); return &cpu0; }
static int set_cpus_allowed_ptr(void *task, const struct cpumask *mask)
{
    CHECK(task == current && mask == &cpu0);
    CHECK(m.mutex_owned && !m.preempt && !(m.flags & 0x80));
    event(AFFINITY); return m.affinity_result;
}
static unsigned int raw_smp_processor_id(void)
{
    CHECK(m.current_index < 3); event(CURRENT_CPU);
    return m.current_results[m.current_index++];
}
static int cpumask_equal(const struct cpumask *a, const struct cpumask *b)
{
    CHECK(a == cpu_online_mask && b == &cpu0 && m.mask_index < 2);
    event(ONLINE); return m.mask_results[m.mask_index++] == 1;
}
static void prepare_trace_reset(void)
{ CHECK(m.gate && m.mutex_owned && !m.preempt); event(PREPARE); }
static void record_handoff_stage(u32 stage)
{
    CHECK(m.mutex_owned && m.gate);
    if (stage == 101) { CHECK(!m.preempt); event(STAGE101); }
    else if (stage == 102) {
        CHECK(m.preempt == 1 && (m.flags & 0xc0) == 0xc0); event(STAGE102);
    } else {
        CHECK(stage == 103 && m.wd_armed); event(STAGE103);
    }
}
static void preempt_disable(void) { event(PREEMPT_OFF); ++m.preempt; }
static void preempt_enable(void)
{ CHECK(m.preempt == 1 && !m.wd_armed); event(PREEMPT_ON); --m.preempt; }
static unsigned long arch_local_irq_save(void)
{ unsigned int old = m.flags; event(IRQ_SAVE); m.flags |= 0x80; return old; }
static void local_fiq_disable(void) { event(FIQ_OFF); m.flags |= 0x40; }
static void arch_local_irq_restore(unsigned long flags)
{ CHECK(!m.wd_armed); event(IRQ_RESTORE); m.flags = (unsigned int)flags; }
static void writel(u32 value, void *address)
{
    CHECK(m.preempt == 1 && m.mutex_owned && m.gate && (m.flags & 0xc0) == 0xc0);
    CHECK(m.current_index == 3 && m.mask_index == 2);
    if (address == watchdog_storage+0x104) {
        CHECK(value == 0x7fffffffU - 0x01b00000U*45 && !m.wd_count);
        event(WD_COUNT); ++m.wd_count;
    } else {
        CHECK(address == watchdog_storage+0x100 && value == 1 && m.wd_count == 1);
        event(WD_ARM); ++m.wd_armed;
    }
}
static void dsb(void) { CHECK(m.wd_armed); event(BARRIER); }
static void trace_checkpoint(const char *s)
{ CHECK(!strcmp(s, "before_cpu_offline") && !m.preempt && !m.mutex_owned); log_message(s); }
static void hook_abort_tables(void) { CHECK(m.wd_armed); event(HOOK); }
static void do_handoff_jump(u32 shim)
{ CHECK(shim == 0x12340000 && m.wd_armed); ++m.jump_called; event(JUMP); }
/* Host stand-in only for two ARM instructions. Root checks the actual ARM object. */
static __noreturn void owner_lowlog_terminal_park(void)
{ CHECK(m.wd_armed && m.jump_called && m.mutex_owned); event(PARK); longjmp(park_return, 1); }
static void restore_abort_tables(void) { CHECK(!m.wd_armed); event(RESTORE_TABLES); }
static void unregister_die_notifier(int *p)
{ CHECK(p == &die_trace && !m.wd_armed); event(UNREGISTER); }
static struct page *pfn_to_page(unsigned long pfn)
{ CHECK(pfn == bootlog_phys >> PAGE_SHIFT); return (struct page *)1; }
static void kunmap(struct page *p) { CHECK(p == (struct page *)1); event(UNMAP); }
static void __free_pages(struct page *p, unsigned int order)
{ CHECK(p == (struct page *)2 && order == 9 && !m.wd_armed); event(FREE); ++m.cleaned; }
static void vfree(void *p) { CHECK(p == (void *)3 && !m.wd_armed); event(VFREE); ++m.cleaned; }

#include "generated_terminal_guard.h"

static void init(void)
{
    memset(&m, 0, sizeof(m)); m.mask_results[0] = m.mask_results[1] = 1;
    p_disable_nonboot_cpus = disable_nonboot_cpus; p_pm_mutex = &pm_object;
    watchdog_map = watchdog_storage; handoff_log_page = log_storage;
    die_trace_registered = 1; trace_reset = 4;
}
static unsigned int count(enum event e)
{ unsigned int i, n = 0; for (i=0; i<m.used; ++i) n += m.events[i] == e; return n; }
static void success(void)
{
    static const enum event expected[] = {
        LOG, LOG, TRYLOCK, AFFINITY, CURRENT_CPU, OFFLINE, CURRENT_CPU, ONLINE,
        PREPARE, STAGE101, PREEMPT_OFF, IRQ_SAVE, FIQ_OFF, CURRENT_CPU, ONLINE,
        STAGE102, WD_COUNT, WD_ARM, BARRIER, STAGE103, HOOK, JUMP, PARK
    };
    init();
    if (!setjmp(park_return)) { run_generated_entry(); CHECK(0); }
    CHECK(m.used == sizeof(expected)/sizeof(expected[0]));
    CHECK(!memcmp(m.events, expected, sizeof(expected)));
    CHECK(m.preempt == 1 && m.mutex_owned && m.gate && m.flags == 0xc0);
    CHECK(m.cleaned == 0 && die_trace_registered && handoff_log_page);
    CHECK(count(UNLOCK) == 0 && count(IRQ_RESTORE) == 0 && count(PREEMPT_ON) == 0);
    ++cases;
}
static void errors(void)
{
    unsigned int mode, saved_fiq;
    for (mode=0; mode<15; ++mode) for (saved_fiq=0; saved_fiq<=1; ++saved_fiq) {
        int expected = -EIO, ret;
        unsigned int final_witness = mode == 9 || mode == 10 || mode == 13 || mode == 14;
        init(); m.flags = saved_fiq ? 0x40 : 0;
        switch (mode) {
        case 0: p_disable_nonboot_cpus = NULL; expected = -ENOSYS; break;
        case 1: p_pm_mutex = NULL; expected = -ENOSYS; break;
        case 2: watchdog_map = NULL; expected = -ENOSYS; break;
        case 3: m.mutex_busy = 1; expected = -EBUSY; break;
        case 4: m.affinity_result = -EINVAL; expected = -EINVAL; break;
        case 5: m.current_results[0] = 1; break;
        case 6: m.api_result = -EBUSY; expected = -EBUSY; break;
        case 7: m.current_results[1] = 1; break;
        case 8: m.mask_results[0] = 3; break;
        case 9: m.current_results[2] = 1; break;
        case 10: m.mask_results[1] = 3; break;
        case 11: m.mask_results[0] = 0; break;
        case 12: m.mask_results[0] = 2; break;
        case 13: m.mask_results[1] = 0; break;
        case 14: m.mask_results[1] = 2; break;
        }
        ret = run_generated_entry();
        CHECK(ret == expected && m.cleaned == 2 && !m.mutex_owned && !m.preempt);
        CHECK(m.flags == (saved_fiq ? 0x40u : 0u));
        CHECK(!m.wd_armed && !m.wd_count && !m.jump_called);
        CHECK(count(UNLOCK) == (mode >= 4 ? 1u : 0u));
        CHECK(m.api_called == (mode >= 6 ? 1u : 0u));
        CHECK(m.gate == (mode >= 7 ? 1u : 0u)); /* No fake rollback. */
        CHECK(count(IRQ_RESTORE) == final_witness);
        CHECK(count(PREEMPT_ON) == final_witness);
        CHECK(count(PREPARE) == final_witness);
        CHECK(count(HOOK) == 0 && count(PARK) == 0);
        CHECK(!die_trace_registered && !handoff_log_page);
        ++cases;
    }
}
static void symbol_errors(void)
{
    unsigned int missing;
    for (missing=0; missing<4; ++missing) {
        init(); m.lookup_missing = missing;
        CHECK(resolve_generated_cpu_symbols() == (missing ? -ENOSYS : 0));
        CHECK(count(LOOKUP_API) == 1 && count(LOOKUP_PM) == 1);
        CHECK(!m.api_called && !m.mutex_owned && !m.wd_armed);
        CHECK((p_disable_nonboot_cpus != NULL) == !(missing & 1));
        CHECK((p_pm_mutex != NULL) == !(missing & 2));
        ++cases;
    }
}
int main(void)
{
    symbol_errors(); errors(); success();
    printf("PASS generated terminal C: %lu cases / %lu checks (mocked kernel only)\n", cases, checks);
    return 0;
}
