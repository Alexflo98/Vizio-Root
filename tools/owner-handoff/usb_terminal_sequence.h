/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_TERMINAL_SEQUENCE_H
#define OWNER_USB_TERMINAL_SEQUENCE_H
#include "usb_qmu_stop.h"
#include "usb_dma_abort.h"

#define OWNER_USB_SEQUENCE_MAX_CONTROLLERS 3u
#define OWNER_USB_SEQUENCE_MAX_OPERATIONS 39u
#define OWNER_USB_SEQUENCE_MAX_BUDGET_NS 5000000ull

enum owner_usb_sequence_profile { OWNER_USB_SEQUENCE_DMA8, OWNER_USB_SEQUENCE_QMU7 };
enum owner_usb_sequence_kind { OWNER_USB_SEQUENCE_QMU_STOP, OWNER_USB_SEQUENCE_DMA_ABORT };
enum owner_usb_sequence_direction { OWNER_USB_SEQUENCE_RX, OWNER_USB_SEQUENCE_TX };
enum owner_usb_sequence_result {
    OWNER_USB_SEQUENCES_COMPLETE = 0,
    OWNER_USB_SEQUENCE_INVALID = -1,
    OWNER_USB_SEQUENCE_SPENT = -2,
    OWNER_USB_SEQUENCE_CLOCK_ERROR = -3,
    OWNER_USB_SEQUENCE_DEADLINE = -4,
    OWNER_USB_SEQUENCE_CHILD_FAILED = -5
};

struct owner_usb_sequence_controller {
    unsigned int slot;
    enum owner_usb_sequence_profile profile;
};
struct owner_usb_sequence_operation {
    unsigned int slot;
    enum owner_usb_sequence_kind kind;
    enum owner_usb_sequence_direction direction;
    unsigned int endpoint;
    unsigned int channel;       /* DMA only; QMU requires0. */
    unsigned int max_polls;     /* QMU only; DMA requires0. */
    unsigned int tx_debug_scan; /* DMA0/1; QMU requires0. */
};
struct owner_usb_sequence_plan {
    const struct owner_usb_sequence_controller *controllers;
    unsigned int controller_count;
    const struct owner_usb_sequence_operation *operations;
    unsigned int operation_count;
};
struct owner_usb_sequence_io {
    void *context;
    int (*read8)(void *, unsigned int slot, uint32_t offset, uint8_t *);
    int (*read16)(void *, unsigned int slot, uint32_t offset, uint16_t *);
    int (*read32)(void *, unsigned int slot, uint32_t offset, uint32_t *);
    int (*write32)(void *, unsigned int slot, uint32_t offset, uint32_t value);
    int (*now_ns)(void *, uint64_t *);
};
struct owner_usb_sequence_request { unsigned int consumed; };
struct owner_usb_sequence_child_report {
    unsigned int started, succeeded;
    int result; /* Exact child enum value; kind disambiguates it. */
    enum owner_usb_sequence_kind kind;
    union {
        struct owner_usb_qmu_stop_report qmu;
        struct owner_usb_dma_abort_report dma;
    } observed;
};
struct owner_usb_sequence_report {
    enum owner_usb_sequence_result result;
    unsigned int operation_count, operations_started, operations_completed;
    /* operation_count means final completion-time check; otherwise next/current. */
    unsigned int operation_index;
    unsigned int read_attempts, write_attempts, clock_attempts, time_valid;
    uint64_t elapsed_ns;
    struct owner_usb_sequence_child_report children[OWNER_USB_SEQUENCE_MAX_OPERATIONS];
};

/*
 * Pure executor of supplied operations, NOT hardware discovery/preflight or an
 * ownership/inventory certificate. Profiles are immutable caller declarations:
 * DMA8 has8 ordinary channels/no QMU; QMU7 has7 ordinary channels plus RX1..4/TX1,
 * with physical channel7 reserved. Selected slots0..2 do not prove all controllers
 * are selected, distinct physical mappings, current hardware state or identity.
 *
 * Validate the whole nonempty bounded plan before callbacks. Each selected slot
 * must appear in an operation. Duplicate channels, duplicate same-direction
 * endpoints, and same-direction QMU/DMA endpoint overlap are refused even when
 * debug isoff. Opposite RX/TX on the same endpoint number is allowed. No omitted
 * hardware channel or queue is assumed inactive. Preserve supplied operation order.
 *
 * Invalid/spent requests preserve request/report and make no callbacks. Valid
 * admission consumes request before the first clock and initializes caller-owned
 * report. No aggregate report/array is allocated on the kernel stack. All caller
 * storage must be valid, distinct, nonoverlapping and remain immutable except for
 * the exclusive request/report. Zero-initialize request once; serialize access.
 *
 * One monotonic budget1..5000000ns starts at the first valid sample and covers all
 * children and checks between them. Existing child limits remain in force. Every
 * child clock sample uses the shared guard; backward/wrap/error/elapsed>=budget
 * latches global failure, overriding childCLOCK_ERROR while retaining its report.
 * The final sample must pass. Equal time is allowed; fixed plan/poll bounds still
 * apply. Callbacks must be bounded, nonblocking and safe with scheduling/IRQ/FIQ
 * unavailable. No timer/lock/clock backend is supplied; callbacks cannot be interrupted.
 *
 * Reports count attempts before callbacks. completed counts successful child
 * returns, even if the following global sample fails. elapsed_ns is the last valid
 * monotonic observation. Failure stops immediately; it never retries, restores,
 * frees, gives back, marks vendor FREE or executes subsequent operations.
 *
 * A hardware caller must already hold terminal CPU/PM exclusion, stable mappings
 * and all resources, with watchdog armed. Retain them on EVERY outcome. A concrete
 * loader callsite must park on every non-success after terminal entry; this pure
 * function returns for reporting/testing and does not enforce that callsite.
 * SEQUENCES_COMPLETE means only the supplied scoped child outcomes completed;
 * never full shutdown, DMA drain, safe reclamation, completeness or launch readiness.
 */
enum owner_usb_sequence_result owner_usb_terminal_once(
    struct owner_usb_sequence_request *request,
    const struct owner_usb_sequence_io *io,
    const struct owner_usb_sequence_plan *plan, uint64_t budget_ns,
    struct owner_usb_sequence_report *report);
#endif
