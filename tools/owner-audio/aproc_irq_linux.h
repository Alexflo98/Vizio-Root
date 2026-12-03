/* Explicitly invoked MG186 IRQ0 adapter; no module/device initializer. */
#ifndef OWNER_APROC_IRQ_LINUX_H
#define OWNER_APROC_IRQ_LINUX_H
#ifdef OWNER_AUDIO_IRQ_TEST
#include "tests/irq_platform.h"
#else
#include <linux/mutex.h>
#include <linux/spinlock.h>
#endif
#include "aproc_events.h"

#define OWNER_APROC_IRQ0 194u
#define OWNER_IRQ_DRAIN_FAILED 16u
#define OWNER_IRQ_EARLY_ACK_FAILED 32u
#define OWNER_IRQ_REQUEST_FAILED 64u

struct owner_aproc_irq_board {
	void *context;
	/* Process context, IRQ logically disabled and handlers synchronized. This
	 * 3.18 kernel can disable lazily: explicitly mask hardware through the new
	 * owner_irq_drain helper before clearing sources. Must verify the
	 * processor/other source producers are held, drain the actual device and
	 * aggregate source, clear hardware and Linux software replay/pending delivery,
	 * and verify completion.
	 * Bounded; may sleep. Never use the factory's constant-success BIM stubs.
	 * Called again immediately before release. No producer may run between this
	 * return and release. Return 0 only on proven success; otherwise nonzero.
	 * This board-specific operation is NOT implemented by the adapter. */
	int (*drain)(void *context);
};

struct owner_aproc_irq_status {
	/* mask_held counts our logical disable; it is not hardware-mask proof. */
	unsigned int registered, mask_held, delivery_open, epoch;
	unsigned int state, queued, faults, early_irqs;
	int last_error;
};
struct owner_aproc_irq_linux {
	/* Private fields: use status(), never access or mutate them concurrently. */
	struct mutex control;
	spinlock_t lock;
	struct owner_aproc_events events;
	struct owner_aproc_register_io io;
	struct owner_aproc_irq_board board;
	unsigned int registered, mask_held, delivery_open, faults, early_irqs;
	int last_error;
};

/*
 * init does not touch hardware. Initialize exactly once before sharing the
 * object; storage, copied IO/board contexts and code must outlive detach.
 * All pointers must be valid/nonoverlapping; callbacks must not reenter this
 * adapter. IO runs under the IRQ-shared spinlock: it must be ordered, bounded
 * and NONSLEEPING. The board drain callback runs under the control mutex only.
 *
 * This adapter is specific to the verified MT5886/GIC owner kernel and IRQ194.
 * Board integration must establish exclusive ownership, correct IRQ identity,
 * mute and stopped producers before attach. Numeric identity does not establish
 * ownership. request_irq uses a nonshared, nonthreaded handler, never modifies
 * descriptor flags, and never frees/disables another consumer after failure.
 * Chips with sleeping bus-lock callbacks are rejected: the fault path uses
 * disable_irq_nosync from hard IRQ context.
 *
 * Registration may auto-enable and invoke the initialized handler before it
 * returns. Until delivery opens, the handler acknowledges/discards and disables
 * once. attach then disables/synchronizes; early ack failure unwinds registration.
 * An existing NOAUTOEN registration depth of one is adopted after success;
 * descriptor flags are never changed and a second disable is not added.
 * No software success here establishes physical source draining or DMA stop.
 */
int owner_aproc_irq_init(struct owner_aproc_irq_linux *irq,
	const struct owner_aproc_register_io *io, const struct owner_aproc_irq_board *board);
int owner_aproc_irq_attach(struct owner_aproc_irq_linux *irq);

/* Process-context operations serialized by the internal control mutex.
 * arm requires CLOSED and a fresh increasing epoch. It disables/synchronizes and
 * calls drain before opening ARMED state. start drains again while masked,
 * executes real register release and commits event state under the spinlock,
 * then enables delivery outside that lock. The drain must establish the actual
 * hardware mask; disable_irq_nosync alone is insufficient in this kernel.
 * Immediate pending completion is
 * retained. Any handler fault masks exactly once and prevents later success.
 * Preparation/cache/clock/mute and full processor/DMA hold are caller duties. */
int owner_aproc_irq_arm(struct owner_aproc_irq_linux *irq, unsigned int epoch);
int owner_aproc_irq_start(struct owner_aproc_irq_linux *irq, unsigned int epoch);

/* Nonblocking dequeue: 1 event, 0 empty, negative error. Error/empty preserves
 * output. Faults take precedence. Only this function and status may race with
 * process control operations; callers must preserve object lifetime. */
int owner_aproc_irq_next(struct owner_aproc_irq_linux *irq,
	struct owner_aproc_boot_event *event);
int owner_aproc_irq_status(struct owner_aproc_irq_linux *irq,
	struct owner_aproc_irq_status *status);

/* Close gate, mask once, synchronize OUTSIDE the spinlock, then drain. Call
 * after stopping producers (boot cleanup calls hold before disarm). disarm
 * retains registration; detach also free_irq's only this object's successful
 * registration, even when drain fails. Both are idempotent when unregistered.
 * A drain failure is returned and retained in status; it does not authorize
 * releasing the DSP reservation or other hardware resources. Fault diagnostics
 * persist until a fresh attach or successful arm. Neither operation unmutes
 * the board. */
int owner_aproc_irq_disarm(struct owner_aproc_irq_linux *irq);
int owner_aproc_irq_detach(struct owner_aproc_irq_linux *irq);
#endif
