/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_QMU_STOP_H
#define OWNER_USB_QMU_STOP_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_USB_QMU_ACTIVE 0x8000u
#define OWNER_USB_QMU_STOP 4u
#define OWNER_USB_QMU_MAX_POLLS 128u
#define OWNER_USB_QMU_MAX_BUDGET_NS 5000000ull

enum owner_usb_qmu_direction { OWNER_USB_QMU_RX, OWNER_USB_QMU_TX };
enum owner_usb_qmu_stop_result {
    OWNER_USB_QMU_INITIALLY_INACTIVE = 0,
    OWNER_USB_QMU_INACTIVE_AFTER_STOP = 1,
    OWNER_USB_QMU_INVALID = -1,
    OWNER_USB_QMU_SPENT = -2,
    OWNER_USB_QMU_IO_ERROR = -3,
    OWNER_USB_QMU_CLOCK_ERROR = -4,
    OWNER_USB_QMU_DEADLINE = -5,
    OWNER_USB_QMU_POLL_LIMIT = -6
};

struct owner_usb_qmu_stop_io {
    void *context;
    int (*read32)(void *context, uint32_t offset, uint32_t *value);
    int (*write32)(void *context, uint32_t offset, uint32_t value);
    int (*now_ns)(void *context, uint64_t *value);
};

/* Zero-initialize once for a distinct externally owned attempt. */
struct owner_usb_qmu_stop_request { unsigned int consumed; };
struct owner_usb_qmu_stop_report {
    enum owner_usb_qmu_stop_result result;
    uint32_t csr_offset, last_status;
    unsigned int status_valid, polls, write_attempts, time_valid;
    uint64_t elapsed_ns;
};

/*
 * Pure callback core for the pinned candidate's RX1..4 and TX1 QMU profile.
 * Offsets are relative to the caller's independently verified controller base.
 * read32/write32/now_ns return zero on success, nonzero on failure. now_ns must
 * be monotonic uint64 nanoseconds. Callbacks must be bounded: checks cannot
 * interrupt a stalled callback or prove a real-time hardware deadline.
 *
 * Caller owns the whole controller, queue, submission and IRQ state and keeps
 * all queue/descriptors/buffers/mappings alive before, during and after this
 * call. Caller serializes access to request and supplies valid, distinct,
 * nonoverlapping IO/request/report storage. There is no live hardware backend.
 *
 * Invalid arguments or an already-consumed request perform no callbacks and
 * preserve request/report. An admitted request is consumed BEFORE the first
 * callback and stays consumed on every outcome. Reports count attempted status
 * reads and writes before their callbacks; last_status records only successful
 * reads, even when the following time check fails. A failed read cannot replace
 * it. elapsed_ns is from the last valid clock observation, including expiry.
 *
 * max_polls is1..128 and budget_ns is1..5000000. Every read/write has a clock
 * check before and after. Clock errors/backward motion/wrap and elapsed >=budget
 * fail closed. A post-callback clock failure takes precedence over IO failure.
 * After the final permitted ACTIVE read, refuse BEFORE another STOP write:
 * max_polls1 is observation-only, and at most127 STOP writes are attempted.
 * Every STOP has a reserved next read slot, but errors/expiry may prevent it.
 *
 * Success distinguishes initial inactivity from inactivity observed after an
 * attempted STOP. Neither outcome proves DMA drain, ownership, safe reclamation,
 * full-controller inactivity or handoff readiness. Failure never retries the
 * request, restores registers or releases memory/ownership. Retain all resources.
 */
enum owner_usb_qmu_stop_result owner_usb_qmu_stop_once(
    struct owner_usb_qmu_stop_request *request,
    const struct owner_usb_qmu_stop_io *io,
    enum owner_usb_qmu_direction direction, unsigned int endpoint,
    unsigned int max_polls, uint64_t budget_ns,
    struct owner_usb_qmu_stop_report *report);

#endif
