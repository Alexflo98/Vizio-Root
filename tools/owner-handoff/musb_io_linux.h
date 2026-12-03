/* SPDX-License-Identifier: MIT */
#ifndef OWNER_MUSB_IO_LINUX_H
#define OWNER_MUSB_IO_LINUX_H
#include "usb_binding_linux.h"
#include "usb_controller_snapshot.h"
#include "terminal_clock.h"

struct mutex;
struct task_struct;
struct thread_info;
struct usb_hcd;
struct device;

enum owner_musb_io_phase {
    OWNER_MUSB_IO_FRESH = 0, OWNER_MUSB_IO_PREPARING,
    OWNER_MUSB_IO_PREPARED, OWNER_MUSB_IO_TERMINAL,
    OWNER_MUSB_IO_COMPLETE, OWNER_MUSB_IO_FAILED
};
enum owner_musb_io_result {
    OWNER_MUSB_IO_OK = 0,
    OWNER_MUSB_IO_EMPTY = 1, /* Complete scoped observation; sequence not run. */
    OWNER_MUSB_IO_INVALID = -1, OWNER_MUSB_IO_SPENT = -2,
    OWNER_MUSB_IO_STOCK_PROFILE = -3, OWNER_MUSB_IO_OWNERSHIP = -4,
    OWNER_MUSB_IO_CONTEXT = -5, OWNER_MUSB_IO_ACCESS = -6,
    OWNER_MUSB_IO_CLOCK = -7, OWNER_MUSB_IO_DEADLINE = -8,
    OWNER_MUSB_IO_SNAPSHOT = -9, OWNER_MUSB_IO_SEQUENCE = -10
};
enum owner_musb_io_stage {
    OWNER_MUSB_IO_ADMISSION = 0, OWNER_MUSB_IO_PRIVATE_CAPTURE,
    OWNER_MUSB_IO_REGISTER_CAPTURE, OWNER_MUSB_IO_DECODE,
    OWNER_MUSB_IO_EXECUTE, OWNER_MUSB_IO_FINAL
};
#define OWNER_MUSB_IO_DEADLINE_SHARED 1u
#define OWNER_MUSB_IO_DEADLINE_LOCAL 2u

struct owner_musb_io_report {
    int result, backend_error, snapshot_result, sequence_result, clock_result;
    enum owner_musb_io_stage stage;
    unsigned int decoder_ran, sequence_ran, private_bytes_copied;
    unsigned int mmio_read_attempts, mmio_write_attempts, counter_attempts;
    unsigned int last_read_valid, last_read_width;
    uint32_t last_read_offset, last_read_value;
    unsigned int last_write_valid;
    uint32_t last_write_offset, last_write_value;
    unsigned int time_valid, deadline_reasons;
    uint64_t first_ns, last_ns, elapsed_ns, shared_deadline_ns;
    struct owner_usb_controller_snapshot snapshot;
    struct owner_usb_controller_decoded decoded;
    struct owner_usb_sequence_report sequence;
};
struct owner_musb_io_linux {
    enum owner_musb_io_phase phase;
    int backend_error;
    struct owner_usb_binding_linux *binding;
    struct owner_terminal_clock *clock;
    struct module *module;
    struct device *device;
    struct usb_hcd *hcd;
    struct mutex *pm;
    struct task_struct *task;
    struct thread_info *thread;
    const unsigned long *online_bits;
    unsigned long cpu0_hwid, private_address, registers;
    unsigned long hc_driver, platform_driver, controllers;
    owner_terminal_counter_fn reader;
    uint32_t rate_hz;
    unsigned int ordinary_channels, qmu_supported;
    struct owner_usb_sequence_request request;
    /* Fixed caller-owned scratch/report, never a large automatic stack object. */
    struct owner_musb_io_report observed;
};

/* Unwired MG186 slot1 component. Supply a genuine HELD Linux binding with mask2
 * and a fresh READY clock, under the same task's PM/device mutexes and CPU0
 * affinity. Prepare freezes numeric/clock/context observations without MMIO,
 * counter reads, allocation, callbacks into the driver or extra references.
 * All objects and inspected resources are valid ordinary kernel storage,
 * exclusive, nonoverlapping and alive throughout use. Zero-initialize once.
 * Invalid/spent calls preserve state; admitted prepare failure consumes it.
 * Caller may release its HELD binding only before terminal commitment, after
 * permanently abandoning this backend. This backend never releases anything.
 */
int owner_musb_io_prepare_stock(struct owner_musb_io_linux *state,
    struct owner_usb_binding_linux *binding, struct owner_terminal_clock *clock);

/* Actual loader control flow must first complete preferred CPU offlining, arm
 * the watchdog, disable preemption once, mask IRQ/FIQ and retain the binding.
 * Native MPIDR/CPSR/thread/preempt/online witnesses and actual mutex owners catch
 * misuse; no public C API, boolean or online bitmap proves historical CPU-down.
 * Stock runtime PM is disabled. Device PM bits, HCD exact RUNNING/accessibility/
 * nondead state and pending-resume metadata gate ordinary initialized-driver
 * access, not electrical power or safe bus access. No peripheral fault recovery.
 * Do not resume stopped software, release resources or retry on ANY outcome.
 * The integrating caller must park on errors; this component returns a report.
 *
 * Capture the fixed private image and all8 controls after CPU exclusion; QMU7
 * additionally captures selector/enable/all5 queue CSRs. Decode before any
 * write. No list/ring/data pointer walk or DMA address translation. An operation
 * plan is built internally from captured observations, never supplied by caller.
 * EMPTY is observation-only with sequence_ran0, not an aggregate success or a
 * complete-controller idle result. QMU disabled/inactive omissions remain in
 * coverage; no omitted physical controller is assumed idle.
 *
 * One local<=5ms interval begins with the first successful terminal clock sample
 * BEFORE capture. Every later sample also checks the caller's nonzero absolute
 * deadline in that same frozen clock epoch. Discovery/decoding/empty outcomes
 * and the aggregate share both bounds; aggregate receives only remaining time.
 * max_polls1..128 applies per selected QMU queue; fixed work still bounds equal
 * clock samples. Checks cannot interrupt a stalled load/store/counter instruction.
 *
 * Fixed readb/readw/readl/writel callbacks admit only this selected profile's
 * scalar offsets and primitive write classes. No terminal symbol lookup,
 * resource/lock operation, driver callback or dynamic clock selection occurs.
 * The sole indirect hardware callback is the already-frozen counter leaf.
 * First backend failure latches; later callbacks do no IO/counter access.
 * Completed raw reads survive post-check refusal; stores count before effect.
 * No guessed reset, full QMU disable, ordinary drain poll or rollback is added.
 *
 * Invalid/spent calls leave report/state unchanged. On admitted return, *report
 * receives the complete/partial state-owned observation. It must not alias any
 * input/state/retained object. Scratch state may change during execution; no
 * concurrent reader/writer is allowed. OK means only selected child outcomes;
 * neither OK nor EMPTY authorizes reclamation, global DMA idle or launch.
 */
int owner_musb_stop_terminal_once(struct owner_musb_io_linux *state,
    unsigned int qmu_max_polls, uint64_t shared_deadline_ns,
    struct owner_musb_io_report *report);
#endif
