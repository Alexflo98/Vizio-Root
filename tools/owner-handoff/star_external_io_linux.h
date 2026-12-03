/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_EXTERNAL_IO_LINUX_H
#define OWNER_STAR_EXTERNAL_IO_LINUX_H
#include "star_control_mapping_linux.h"
#include "star_external_observer.h"
#include "terminal_clock.h"

struct mutex;
struct thread_info;
enum owner_star_external_io_phase {
    OWNER_STAR_EXTERNAL_IO_FRESH = 0, OWNER_STAR_EXTERNAL_IO_PREPARING,
    OWNER_STAR_EXTERNAL_IO_PREPARED, OWNER_STAR_EXTERNAL_IO_TERMINAL,
    OWNER_STAR_EXTERNAL_IO_COMPLETE, OWNER_STAR_EXTERNAL_IO_FAILED
};
enum owner_star_external_io_result {
    OWNER_STAR_EXTERNAL_IO_BITS_MATCHED = 0,
    OWNER_STAR_EXTERNAL_IO_PREREQUISITE_MISMATCH = 1,
    OWNER_STAR_EXTERNAL_IO_INVALID = -1,
    OWNER_STAR_EXTERNAL_IO_SPENT = -2,
    OWNER_STAR_EXTERNAL_IO_STOCK_PROFILE = -3,
    OWNER_STAR_EXTERNAL_IO_OWNERSHIP = -4,
    OWNER_STAR_EXTERNAL_IO_CONTEXT = -5,
    OWNER_STAR_EXTERNAL_IO_MAPPING = -6,
    OWNER_STAR_EXTERNAL_IO_CLOCK = -7,
    OWNER_STAR_EXTERNAL_IO_OBSERVER_FAILED = -8
};
struct owner_star_external_io_linux {
    enum owner_star_external_io_phase phase;
    int backend_error, mapping_error;
    struct owner_star_binding *binding;
    struct owner_terminal_clock *clock;
    struct device *device;
    struct platform_device *pdev;
    struct net_device *netdev;
    struct task_struct *task;
    struct thread_info *thread;
    struct mutex *pm, *rtnl;
    const unsigned long *online_bits;
    unsigned long cpu0_hwid, ckgen, pdwnc;
    owner_terminal_counter_fn reader;
    uint32_t rate_hz;
    struct owner_star_profile profile;
    struct owner_star_control_mapping mapping;
    struct owner_star_external_request request;
    unsigned int mmio_read_attempts, counter_attempts, raw_valid_mask;
    uint32_t raw[OWNER_STAR_EXTERNAL_WORDS];
};
struct owner_star_external_io_report {
    int result, backend_error, observer_result, clock_result;
    unsigned int core_ran, mmio_read_attempts, counter_attempts, raw_valid_mask;
    uint32_t raw[OWNER_STAR_EXTERNAL_WORDS];
    struct owner_star_external_report observation;
};

/* Consume-once preparation borrows a genuine HELD Star binding and fresh READY
 * terminal clock. Caller holds PM/device/RTNL and netdev/code lifetimes as the
 * same task, on CPU0 with exactly CPU0 online, IRQ enabled, preempt/RCU depth0
 * and TASK_RUNNING. Call only after the actual reviewed CPU-offline path. This
 * component does not authenticate that history from the numerical CPU witness.
 *
 * State is zeroed once; state/binding/clock/report are valid exclusive separate
 * nonoverlapping storage. Preparation calls the actual control-mapping checker
 * into its owned mapping, then freezes numeric controls, task/thread, CPU0 HWID,
 * online-bits address and physical counter/rate. No MMIO/counter sample, new
 * reference, map or lock is acquired. Native witnesses bracket that metadata
 * check. Invalid/spent calls preserve state. Admitted failure consumes state;
 * caller may abandon it and release a still-HELD binding before commitment.
 */
int owner_star_external_io_prepare_stock(struct owner_star_external_io_linux *state,
    struct owner_star_binding *binding, struct owner_terminal_clock *clock);

/* Separate terminal component; no loader wiring, CPU offlining or watchdog.
 * Integration must actually complete its reviewed offlining/CPU0-only path,
 * watchdog commit, one preempt_disable, IRQ/FIQ masking and Star TERMINAL retain
 * before calling. Native witnesses check same CPU0/thread/task, SVC ARM little
 * endian, exact mask1, preempt1, IRQ/FIQ masked, TASK_RUNNING/RCU depth0, genuine
 * PM/device/RTNL owners, unchanged borrowed binding/cached map and frozen clock.
 * These checks cannot establish successful historical offlining, secure-world
 * exclusion, absence of external writers or electrical register accessibility.
 *
 * Only the fixed four external readl32 bank/offsets from star_external_observer
 * are admitted, in order. No MAC read, write, poll, delay, driver callback,
 * terminal lookup/OF/probe, allocation, reference or lock operation. Native
 * witnesses run before/after every read and physical-counter sample. The first
 * backend error latches; subsequent callbacks do no MMIO or counter access.
 * Backend raw evidence survives post-guard refusal, while the core correctly
 * treats that callback as failed. Raw validity is not a passed prerequisite.
 *
 * One caller absolute deadline is passed unchanged to the portable observer.
 * The shared clock may be READY or ACTIVE on terminal entry; no new epoch or
 * allowance is created here. Only its already-frozen physical leaf is called.
 * Real stock ARM readl ordering depends on the strict compiled profile. Neither
 * readl nor the physical counter leaf can report/catch a hardware trap or stall.
 * The existing initialized-kernel/access/lifetime assumptions remain external.
 * No new runtime-PM reference, task-freezer phase or active-power claim exists.
 *
 * Invalid/spent calls preserve state/report. Every admitted terminal outcome
 * consumes before native checks and publishes a partial/complete report once.
 * Return0 is EXTERNAL_BITS_MATCHED only; return1 is PREREQUISITE_MISMATCH. Other
 * failures are negative with detailed observer/backend results retained. Even
 * zero does not authorize a subsequent MAC access, recovery or RAM reuse, and
 * never means READY/DRAINED. Keep ALL resources and code on every terminal
 * outcome; no cleanup/retry/restore/park is implemented by this returning API.
 */
int owner_star_external_io_observe_terminal_once(
    struct owner_star_external_io_linux *state, uint64_t absolute_deadline_ns,
    struct owner_star_external_io_report *report);
#endif
