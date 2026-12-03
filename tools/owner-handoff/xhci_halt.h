/* SPDX-License-Identifier: MIT */
#ifndef OWNER_XHCI_HALT_H
#define OWNER_XHCI_HALT_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_XHCI_COMMAND 0u
#define OWNER_XHCI_STATUS 4u
#define OWNER_XHCI_RUN 0x001u
#define OWNER_XHCI_HALTED_BIT 0x001u
#define OWNER_XHCI_IRQ_ENABLES 0x40cu
/* RESET, light RESET, controller Save State, controller Restore State. */
#define OWNER_XHCI_COMMAND_TRANSITION 0x382u
/* Controller Not Ready, Save State Status, Restore State Status. */
#define OWNER_XHCI_STATUS_TRANSITION 0xb00u
#define OWNER_XHCI_MAX_POLLS 1000000u
#define OWNER_XHCI_HALT_ALLOWANCE_NS 16000000ull

enum owner_xhci_halt_result {
    OWNER_XHCI_HALT_CONFIRMED = 0,
    OWNER_XHCI_HALT_INVALID = -1,
    OWNER_XHCI_HALT_SPENT = -2,
    OWNER_XHCI_HALT_IO_ERROR = -3,
    OWNER_XHCI_HALT_CLOCK_ERROR = -4,
    OWNER_XHCI_HALT_SHARED_DEADLINE = -5,
    OWNER_XHCI_HALT_TIMEOUT = -6,
    OWNER_XHCI_HALT_POLL_LIMIT = -7,
    OWNER_XHCI_HALT_REMOVED = -8,
    OWNER_XHCI_HALT_TRANSITION = -9,
    OWNER_XHCI_HALT_INCONSISTENT = -10,
    OWNER_XHCI_HALT_READBACK = -11
};
enum owner_xhci_halt_stage {
    OWNER_XHCI_HALT_INITIAL_STATUS = 0,
    OWNER_XHCI_HALT_INITIAL_COMMAND,
    OWNER_XHCI_HALT_COMMAND_WRITE,
    OWNER_XHCI_HALT_STATUS_POLL,
    OWNER_XHCI_HALT_FINAL_COMMAND,
    OWNER_XHCI_HALT_FINAL_TIME
};
struct owner_xhci_halt_io {
    void *context;
    int (*read32)(void *, uint32_t offset, uint32_t *);
    int (*write32)(void *, uint32_t offset, uint32_t);
    int (*now_ns)(void *, uint64_t *);
};
struct owner_xhci_halt_request { unsigned int consumed; };
struct owner_xhci_halt_report {
    enum owner_xhci_halt_result result;
    enum owner_xhci_halt_stage stage;
    uint32_t initial_status, initial_command, last_status, written_command, final_command;
    unsigned int initial_status_valid, initial_command_valid, last_status_valid;
    unsigned int final_command_valid, write_succeeded;
    unsigned int read_attempts, write_attempts, polls, clock_attempts;
    unsigned int time_valid, halt_time_valid;
    int io_error;
    uint64_t first_ns, last_ns, elapsed_ns, halt_start_ns, halt_elapsed_ns;
    uint64_t shared_deadline_ns;
};

/* Pure supplied-IO core: offsets0/4 are relative to the externally verified
 * operational-register base. It does not resolve/bind pointers, own hardware or
 * supply a live backend. Caller must retain device/HCD/ring/buffer/code/map state,
 * prove terminal CPU/PM/access preconditions, and serialize exclusive distinct
 * nonoverlapping request/IO/report storage. Zero-initialize request only once.
 * Keep all resources on every outcome; never retry/restore/free after a write.
 *
 * Invalid/spent calls perform no callbacks and preserve storage. Admission
 * consumes before the first callback. read32/write32/now_ns return0 success;
 * nonzero fails. IO must implement the reviewed read/write ordering and barriers,
 * be bounded/nonblocking, and remain safe with IRQ/FIQ/scheduling unavailable.
 * The core cannot interrupt a stuck callback, trap or stalled bus/counter.
 *
 * now_ns uses the SAME monotonic epoch as the caller's nonzero absolute deadline.
 * Shared expiry covers every operation, including preparation and final checks.
 * A separate16ms local allowance starts at the valid POST-command-write clock
 * sample; no deadline arithmetic addition can overflow. Earlier shared expiry
 * wins. Equal samples allowed; backward/reset/wrap or clock errors fail closed.
 * Each IO has pre/post clock checks; post-clock failure takes precedence over IO
 * failure. Final command readback AND final time sample must pass before success.
 * max_polls1..1000000 bounds post-write status reads; initial status is separate.
 * No delay helper is invoked. Poll exhaustion/shared expiry may refuse before
 *16ms has passed: no full16ms or hard wall-time guarantee is implied.
 *
 * Admitted vendor register order: initialSTATUS, COMMAND, one masked COMMAND
 * write, STATUS polling. IRQ mask0x40c comes from exact stock quiesce literals.
 * HALTED+RUN is refused before writing. Reset/light-reset/save/restore command
 * bits and CNR/save/restore status transitions are refused, so preserving action
 * bits cannot request a new reset/resume/save. All-ones reads are refused.
 * Owner adds final COMMAND readback requiring RUN/IRQ/action bits all clear.
 * Reserved/unrelated command bits are preserved by the single write.
 *
 * Reports count attempts before callbacks; successful reads are retained even
 * when their post-clock check fails. Failed reads cannot replace valid fields.
 * A failed write may have taken effect. Local epoch records a valid post-write
 * sample even if shared expiry or IO failure then ends the attempt.
 * HALT_CONFIRMED describes only observed HC Halted plus clear command bits under
 * these contracts. The vendor documents completion of current/pipelined xHC
 * transactions; this is not whole-system drain, safe reclamation, complete USB
 * coverage or launch readiness. No vendor software STOPPED state is written.
 * Existing MUSB5ms limits are unchanged; a caller must budget xHCI explicitly.
 */
enum owner_xhci_halt_result owner_xhci_halt_once(
    struct owner_xhci_halt_request *request, const struct owner_xhci_halt_io *io,
    unsigned int max_polls, uint64_t shared_deadline_ns,
    struct owner_xhci_halt_report *report);
#endif
