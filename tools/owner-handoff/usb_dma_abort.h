/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_DMA_ABORT_H
#define OWNER_USB_DMA_ABORT_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_USB_DMA_MAX_BUDGET_NS 5000000ull
#define OWNER_USB_DMA_ENDPOINT_MAX 8u

enum owner_usb_dma_direction { OWNER_USB_DMA_RX, OWNER_USB_DMA_TX };
enum owner_usb_dma_abort_result {
    OWNER_USB_DMA_SEQUENCE_COMPLETE = 0,
    OWNER_USB_DMA_INVALID = -1,
    OWNER_USB_DMA_SPENT = -2,
    OWNER_USB_DMA_IO_ERROR = -3,
    OWNER_USB_DMA_CLOCK_ERROR = -4,
    OWNER_USB_DMA_DEADLINE = -5,
    OWNER_USB_DMA_TX_CONFLICT = -6
};

struct owner_usb_dma_abort_io {
    void *context;
    int (*read8)(void *context, uint32_t offset, uint8_t *value);
    int (*read16)(void *context, uint32_t offset, uint16_t *value);
    int (*read32)(void *context, uint32_t offset, uint32_t *value);
    int (*write32)(void *context, uint32_t offset, uint32_t value);
    int (*now_ns)(void *context, uint64_t *value);
};

/* Zero-initialize once for a distinct externally owned attempt. */
struct owner_usb_dma_abort_request { unsigned int consumed; };
struct owner_usb_dma_abort_report {
    enum owner_usb_dma_abort_result result;
    uint32_t control_offset, csr_offset;
    unsigned int read_attempts, write_attempts, successful_write_callbacks;
    unsigned int read_valid, last_read_width;
    uint32_t last_read_offset, last_read_value;
    /* Present iff write_attempts !=0; success is callback return0, not HW ack. */
    uint32_t last_write_offset, last_write_value;
    unsigned int last_write_succeeded;
    unsigned int scanned_channels, conflict_valid, conflict_channel;
    unsigned int time_valid;
    uint64_t elapsed_ns;
};

/*
 * Hardware-operation subset of the pinned packaged mtk-hcd.ko release path.
 * No live backend, vendor bitmap/FREE update, giveback, reclamation or restore.
 * Caller binds the actual controller to the reviewed candidate profile, admits
 * channel_count7/8, channel<count and nonzero endpoint1..8 (getter count9 includes
 * EP0), and owns the whole controller, submissions, IRQ, PM and callback state.
 * Caller keeps all mappings, descriptors, buffers and ownership on EVERY result.
 * Caller serializes request and supplies valid distinct nonoverlapping objects.
 *
 * Offsets are relative to the independently verified controller base. Callbacks
 * return0 on success, otherwise failure. Access widths/order are intentional:
 * IRQ read8 then conditional aligned read32/write32, control write32 zero, CSR
 * read16 then conditional aligned read32/write32 using that earlier16-bit value.
 * tx_debug_scan is0/1: when1 and TXCSR needs clearing, scan channel_count controls
 * in the vendor position AFTER the control-zero write. Same-endpoint enabled TX
 * returns TX_CONFLICT where the candidate panics; no following CSR write occurs.
 * This finite assertion scan is not a wait or a drain acknowledgment.
 *
 * Invalid/spent calls do no callbacks and preserve request/report. Admission
 * consumes request BEFORE any callback; every admitted outcome publishes report.
 * All reads/writes have pre/post monotonic uint64-ns checks; budget1..5000000.
 * Backward/wrapped/error clocks and elapsed>=budget fail closed. Post-clock error
 * takes precedence over simultaneous IO failure. Equal timestamps are allowed.
 * Callbacks must themselves be bounded; this core cannot interrupt a stall or
 * establish a real-time hardware deadline. At most15 IO and30 clock callbacks.
 * Read/write attempts count BEFORE callbacks. A successful read remains reported
 * if its post-check fails; a failed read never replaces the last valid read.
 * Writes may take effect even when their callback fails. No implicit retry occurs.
 * elapsed_ns reflects the last valid monotonic sample, not time after return.
 *
 * SEQUENCE_COMPLETE only means the admitted operations returned within observed
 * budget. No control readback/barrier/idle poll is added. This result establishes
 * neither DMA drain, safe release, full-controller inactivity nor handoff readiness.
 */
enum owner_usb_dma_abort_result owner_usb_dma_abort_once(
    struct owner_usb_dma_abort_request *request,
    const struct owner_usb_dma_abort_io *io,
    enum owner_usb_dma_direction direction, unsigned int endpoint,
    unsigned int channel_count, unsigned int channel, unsigned int tx_debug_scan,
    uint64_t budget_ns, struct owner_usb_dma_abort_report *report);

#endif
