/* SPDX-License-Identifier: MIT */
#ifndef OWNER_USB_CONTROLLER_SNAPSHOT_H
#define OWNER_USB_CONTROLLER_SNAPSHOT_H
#include "usb_terminal_sequence.h"

#define OWNER_USB_SNAPSHOT_BYTES 0x700u
#define OWNER_USB_SNAPSHOT_CHANNELS 8u
#define OWNER_USB_SNAPSHOT_QUEUES 5u
#define OWNER_USB_SNAPSHOT_ENDPOINTS 9u
#define OWNER_USB_SNAPSHOT_MAX_OPERATIONS 12u
#define OWNER_USB_SNAPSHOT_SLOT 1u
#define OWNER_USB_SNAPSHOT_REGISTERS 0xf0051000u

struct owner_usb_controller_snapshot {
    uint32_t private_address, device_address;
    enum owner_usb_sequence_profile expected_profile;
    unsigned int private_valid; /* Entire fixed image present; exactly0/1. */
    uint8_t private_bytes[OWNER_USB_SNAPSHOT_BYTES];
    uint32_t control[OWNER_USB_SNAPSHOT_CHANNELS];
    unsigned int control_valid_mask;
    uint16_t qmu_config;
    unsigned int qmu_config_valid, qmu_enable_valid, qmu_csr_valid_mask;
    uint32_t qmu_enable, qmu_csr[OWNER_USB_SNAPSHOT_QUEUES];
};

enum owner_usb_snapshot_result {
    OWNER_USB_SNAPSHOT_READY = 0,
    OWNER_USB_SNAPSHOT_EMPTY = 1, /* Complete observation only; do not execute. */
    OWNER_USB_SNAPSHOT_INVALID = -1,
    OWNER_USB_SNAPSHOT_INCOMPLETE = -2,
    OWNER_USB_SNAPSHOT_PROFILE = -3,
    OWNER_USB_SNAPSHOT_POINTER = -4,
    OWNER_USB_SNAPSHOT_CHANNEL = -5,
    OWNER_USB_SNAPSHOT_ENDPOINT = -6,
    OWNER_USB_SNAPSHOT_ORPHAN = -7,
    OWNER_USB_SNAPSHOT_CONFLICT = -8,
    OWNER_USB_SNAPSHOT_QMU = -9,
    OWNER_USB_SNAPSHOT_RING = -10
};
enum owner_usb_snapshot_stage {
    OWNER_USB_SNAPSHOT_INPUT = 0, OWNER_USB_SNAPSHOT_CONTROLLER,
    OWNER_USB_SNAPSHOT_CHANNEL_ROWS, OWNER_USB_SNAPSHOT_ENDPOINT_ROWS,
    OWNER_USB_SNAPSHOT_QUEUE_ROWS, OWNER_USB_SNAPSHOT_RING_ROWS,
    OWNER_USB_SNAPSHOT_OPERATIONS
};
struct owner_usb_snapshot_channel {
    uint32_t address, backlink, control, start, count, actual, status;
    unsigned int used, enabled, index, endpoint, transmit, desired_mode, protocol;
};
struct owner_usb_snapshot_endpoint {
    unsigned int number, transmit, software_qmu;
    uint32_t channel, urb;
};
struct owner_usb_snapshot_queue {
    unsigned int endpoint, transmit, software_qmu, enabled, active;
    uint32_t csr, logical, mapped, consumer, producer, stride, length, bytes;
};
struct owner_usb_controller_decoded {
    enum owner_usb_snapshot_result result;
    enum owner_usb_snapshot_stage stage;
    unsigned int index; /* First refusal/current row; direction*9+ep for endpoints. */
    unsigned int complete, plan_valid;
    unsigned int channels_valid_mask, endpoints_valid_mask[2];
    unsigned int queues_valid_mask, rings_valid_mask;
    unsigned int channel_count, used_bitmap, qmu_support, tx_endpoints, rx_endpoints;
    unsigned int qmu_selector;
    uint32_t resume_events, registers, dma_owner, ring_device, qmu_enable;
    struct owner_usb_snapshot_channel channels[OWNER_USB_SNAPSHOT_CHANNELS];
    struct owner_usb_snapshot_endpoint endpoints[2][OWNER_USB_SNAPSHOT_ENDPOINTS];
    struct owner_usb_snapshot_queue queues[OWNER_USB_SNAPSHOT_QUEUES];
    struct owner_usb_sequence_controller controller;
    unsigned int operation_count;
    struct owner_usb_sequence_operation operations[OWNER_USB_SNAPSHOT_MAX_OPERATIONS];
};

/* Pure fixed-layout MG186 slot1 decoder, not acquisition or ownership proof.
 * Caller supplies immutable, valid, distinct/nonoverlapping snapshot/output
 * storage and serializes access. No callbacks, IO, pointer dereferences/walks,
 * heap allocation or large local copies. Every decoded pointer stays a number.
 * qmu_max_polls must be1..128 even for DMA8; it configures selected queue ops.
 * Invalid pointer/alias/poll arguments preserve output. All other outcomes
 * initialize caller-owned output and retain partial diagnostic observations;
 * valid masks mean fields populated, NOT validated ownership or safe access.
 * Only READY with complete=plan_valid=1 permits constructing an aggregate view.
 * EMPTY has complete=1,plan_valid=0,count0 and is observation-only; the existing
 * aggregate rejects empty input. On errors no partial operation list is usable.
 *
 * private_valid and all8 controls must be present. QMU7 additionally requires
 * CFG16/enable32/all5CSR observations; DMA8 requires all QMU valid fields zero.
 * Row/control/backlink conflicts conservatively refuse interrupted state.
 * Used softwareFREE remains an owner and emits an ordinary operation. Inactive
 * unused row/control details and software queue flags may be stale. Hardware
 * enable selects queues; ACTIVE without enable refuses. Ring geometry/indices
 * and aliases are checked without deriving allocation ownership or DMA targets.
 *
 * Operations are enabled RX1..4 then enabled TX1, then used ordinary channels
 * ascending with TX debug scan enabled. Reserved QMU channel7 is never aborted.
 * This is deterministic composition of disjoint scoped operations, not a proven
 * factory whole-controller stop order, DMA drain, retention or launch approval.
 * Captured all-slot coverage is only this fixed supplied controller snapshot;
 * exclusion, currentness, complete SoC coverage and safe hardware access remain
 * actual external integration obligations. Retain all resources on every result.
 */
enum owner_usb_snapshot_result owner_usb_controller_snapshot_decode(
    const struct owner_usb_controller_snapshot *snapshot,
    unsigned int qmu_max_polls, struct owner_usb_controller_decoded *out);
#endif
