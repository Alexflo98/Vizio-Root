/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_IO_LINUX_H
#define OWNER_XHCI_IO_LINUX_H
#include "xhci_binding_linux.h"
#include "terminal_clock.h"
#include "xhci_halt.h"

struct mutex;
struct task_struct;
struct thread_info;

enum owner_xhci_io_phase {
    OWNER_XHCI_IO_FRESH = 0, OWNER_XHCI_IO_PREPARING,
    OWNER_XHCI_IO_PREPARED, OWNER_XHCI_IO_TERMINAL,
    OWNER_XHCI_IO_COMPLETE, OWNER_XHCI_IO_FAILED
};
enum owner_xhci_io_result {
    OWNER_XHCI_IO_OK = 0, OWNER_XHCI_IO_INVALID = -1,
    OWNER_XHCI_IO_SPENT = -2, OWNER_XHCI_IO_STOCK_PROFILE = -3,
    OWNER_XHCI_IO_OWNERSHIP = -4, OWNER_XHCI_IO_CONTEXT = -5,
    OWNER_XHCI_IO_ACCESS = -6, OWNER_XHCI_IO_CLOCK = -7,
    OWNER_XHCI_IO_HALT_FAILED = -8
};
struct owner_xhci_io_linux {
    enum owner_xhci_io_phase phase;
    int backend_error;
    struct owner_xhci_binding *binding;
    struct owner_terminal_clock *clock;
    struct device *device;
    struct usb_hcd *primary, *shared;
    struct mutex *pm;
    struct task_struct *task;
    struct thread_info *thread;
    const unsigned long *online_bits;
    unsigned long cpu0_hwid, registers, operational;
    owner_terminal_counter_fn reader;
    uint32_t rate_hz;
    struct owner_xhci_halt_request request;
    unsigned int mmio_read_attempts, mmio_write_attempts, counter_attempts;
    unsigned int last_read_valid;
    uint32_t last_read_offset, last_read_value;
};
struct owner_xhci_io_report {
    int result, backend_error, halt_result, clock_result;
    unsigned int core_ran;
    unsigned int mmio_read_attempts, mmio_write_attempts, counter_attempts;
    unsigned int last_read_valid;
    uint32_t last_read_offset, last_read_value;
    struct owner_xhci_halt_report halt;
};

/* Preparation performs no MMIO/counter read, lock acquisition, allocation or
 * reference acquisition. Caller supplies genuine HELD binding and fresh READY
 * clock from the reviewed prepare APIs, under CPU0 affinity and the same task's
 * PM/device mutex ownership. All state is valid, exclusive, nonoverlapping and
 * zero-initialized once. The backend borrows those lifetimes; it never releases.
 * Invalid/spent calls preserve state; an admitted prepare failure consumes it.
 * Before terminal commitment the integration may release its HELD binding on a
 * preparation failure, after abandoning this backend permanently.
 */
int owner_xhci_io_prepare_stock(struct owner_xhci_io_linux *state,
    struct owner_xhci_binding *binding, struct owner_terminal_clock *clock);

/* Unwired terminal component, NOT a transaction/loader or arbitrary caller
 * authentication mechanism. Integration must actually complete its reviewed
 * CPU0 affinity + park_secondaries()==0 path, arm the watchdog, disable ordinary
 * preemption once, mask IRQ/FIQ and retain the binding for terminal use BEFORE
 * calling. That control-flow obligation cannot be proved by a supplied boolean
 * or by cpu_online_mask alone. Native checks observe MPIDR, same thread/task,
 * SVC/ARM/little-endian CPSR with I/F masked, preempt_count==1, online mask==CPU0,
 * real PM/device mutex owner and retained binding/access metadata. They do not
 * prove historical CPU-down completion, secure-world exclusion or hardware drain.
 *
 * This profile excludes runtime PM: its helpers are stubs, so no runtime-PM ref
 * is invented. Device prepared/suspended/direct_complete and both HCD running,
 * accessible/nondead states are checked at prepare and around each terminal
 * access. These are software admission under normal initialized-driver/hardware
 * assumptions: stock resume ignores ports_enable failure and accessible remains
 * set during suspend. They cannot certify electrical readiness or catch an
 * unsafe bus access. No additional power register is read or programmed.
 *
 * Only operational offsets0/4 are read, and only COMMAND0 is written once.
 * Stock ARM readl/writel ordering is required by the strict build and inspected
 * object. No post-terminal lookup, allocation, reference/lock operation, mutable
 * global counter selector/getter, driver callback, power/reset call or delay.
 * Only the already-frozen physical counter leaf is called by the clock core.
 *
 * shared_deadline_ns is the SAME prepared clock epoch's nonzero absolute value;
 * max_polls and the separate post-write16ms limit retain xhci_halt semantics.
 * Invalid/spent calls preserve report/state and do no work. A valid terminal
 * attempt consumes before native checks; report is published only on return.
 * Counters below count actual MMIO/counter attempts, distinct from core callback
 * attempts. A completed raw read survives post-guard refusal in the backend
 * evidence even though its callback fails. The first backend error is latched;
 * subsequent callbacks do no hardware/counter access. A write may have taken effect.
 *
 * Every admitted outcome is terminal: caller must keep resources/code, never
 * restore/retry/free, and park on every nonzero result. This component returns
 * for integration/testing and does not enforce the caller's no-return path.
 * Zero means only the raw halt observations succeeded with these witnesses;
 * never full USB coverage, power/access certainty, safe reclamation or readiness.
 */
int owner_xhci_io_halt_terminal_once(struct owner_xhci_io_linux *state,
    unsigned int max_polls, uint64_t shared_deadline_ns,
    struct owner_xhci_io_report *report);
#endif
