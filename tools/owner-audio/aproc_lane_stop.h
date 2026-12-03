/* Bounded APROC-local lane requests for the pinned MG186 firmware layout. */
#ifndef OWNER_APROC_LANE_STOP_H
#define OWNER_APROC_LANE_STOP_H

#define OWNER_APROC_LANE_BANKS 3u
#define OWNER_APROC_LANES_PER_BANK 6u
#define OWNER_APROC_LANE_MAX_POLLS 1024u

struct owner_aproc_lane_stop_ops {
	void *context;
	/* Absolute APROC-visible addresses, NOT main-CPU physical addresses or
	 * offsets in owner_aproc_register_io. All callbacks return zero on success. */
	int (*read)(void *context, unsigned int aproc_address, unsigned int *value);
	int (*write)(void *context, unsigned int aproc_address, unsigned int value);
	int (*guard)(void *context);
};

enum owner_aproc_lane_stop_result {
	OWNER_LANE_REQUESTS_CLEAR = 0, OWNER_LANE_INVALID = -1,
	OWNER_LANE_GUARD = -2, OWNER_LANE_IO = -3, OWNER_LANE_TIMEOUT = -4
};
enum owner_aproc_lane_stop_phase {
	OWNER_LANE_MASK_IRQ = 1, OWNER_LANE_MASK_LOCAL, OWNER_LANE_REQUEST,
	OWNER_LANE_STATUS, OWNER_LANE_SOFTWARE_CLEAR, OWNER_LANE_POLL,
	OWNER_LANE_FINAL_GUARD, OWNER_LANE_DONE
};
enum owner_aproc_lane_clear_path {
	OWNER_LANE_CLEAR_UNSELECTED = 0,
	OWNER_LANE_CLEAR_SOFTWARE, OWNER_LANE_CLEAR_EXTERNAL
};
#define OWNER_LANE_INITIAL_VALID 1u
#define OWNER_LANE_STATUS_VALID 2u
#define OWNER_LANE_SOFTWARE_VALID 4u
#define OWNER_LANE_POLL_VALID 8u
#define OWNER_LANE_MASK_IRQ_BIT 1u
#define OWNER_LANE_MASK_LOCAL_BIT 2u

struct owner_aproc_lane_report {
	unsigned int valid, initial_control, status_control;
	unsigned int software_control, poll_control, polls_attempted;
	/* path is selected by the post-request bit17 read. completed requires a
	 * successful poll with the selected request bit clear; it is NOT idle. */
	unsigned int path, completed;
};
struct owner_aproc_lane_bank_report {
	unsigned int masks_read, masks_written, irq_before, local_before;
	struct owner_aproc_lane_report lane[OWNER_APROC_LANES_PER_BANK];
};
struct owner_aproc_lane_stop_report {
	struct owner_aproc_lane_bank_report bank[OWNER_APROC_LANE_BANKS];
	unsigned int phase, current_bank, current_lane, max_polls_per_lane;
	unsigned int reads_attempted, writes_attempted, writes_accepted;
	unsigned int lanes_completed, last_address, write_failed;
	int callback_result;
};

/*
 * Execute only the masked request prefix of factory 0x1cf8, ending before
 * 0x1db8. Per bank0/1/2: clear its bit in APROC 0xf0008034, clear its low-byte
 * bit in 0xf0000000, then request explicit lanes0..5 at bank0xf0000c00/e00/1000.
 * No control zeroing, configuration, dirty flag, IRQ reenable, acknowledgment,
 * cache maintenance, hold, RAM replacement, PLL work or unmute occurs.
 *
 * This portable core DOES NOT establish persistent execution exclusion. A
 * real APROC-resident backend must establish it before entry, prevent all
 * port/configuration/worker rearming including already-entered IRQ work, and
 * retain it after return on success AND failure. guard must validate that
 * actual owned execution state before every IO and once after the final IO.
 * A constant-success guard or a caller ready flag is not a physical backend.
 * IRQ masking alone is insufficient: IRQ helper 0x2b34 can software-clear the
 * same bit31 awaited by lane3, then 0x2dc8 reenables lanes0..2. No host physical
 * alias for these APROC addresses is established. Keep independent mute and
 * all backing memory retained throughout the operation and deliberate recovery.
 *
 * The resident caller must terminal-park or transfer only to another state
 * that enforces the same exclusion. Returning to ordinary factory execution
 * can invalidate a successful result. This core provides no acquire/release
 * capability and is not a resident entry/terminal-park implementation.
 *
 * Preserve exact factory shifts: control reads are shifted right8, modified,
 * then shifted left8 for writes, discarding the low byte. Lane0..3 uses base,
 * lane4/5 uses base+12. Clear raw enable20+lane and set request28+lane (lane is
 * reduced by4 for the second word). Read post-request raw bit17: when clear,
 * fresh-read and software-clear request before polling; otherwise poll without
 * that software clear. EXTERNAL means only that this helper did not clear it;
 * it does not certify who cleared it, request acceptance or hardware drain.
 *
 * Each lane gets 1..MAX_POLLS successful-or-failed poll attempts. The initial,
 * post-request and optional software-clear preparation reads are not polls.
 * There are no delays or retries. IO and guard callbacks must themselves be
 * bounded, ordered, fresh, immutable and non-reentrant. The backend must enforce
 * any required overall monotonic deadline through guard; finite polling cannot
 * bound a stalled physical access. Exclusion spans each RMW and the whole call.
 *
 * On any callback error or budget exhaustion, abort immediately with partial
 * evidence. No cleanup, restoration or subsequent IO is attempted. A failed
 * write may have taken effect; write_failed reports that uncertainty, and all
 * attempted mutations require retained ownership. Do not retry automatically.
 * REQUESTS_CLEAR means all18 request-clear polls and the final guard succeeded.
 * It does not prove register stability, final enable readback, transaction/
 * cache completion, physical quiescence, safe hold or any audio readiness.
 *
 * ops, context and report must be valid separate non-overlapping objects for
 * the whole call; callbacks must not access report or mutate ops. Invalid
 * arguments perform no callbacks and preserve report. Valid attempts publish
 * report once at return. Read fields are usable only when their valid bit is
 * set; masks_written/writes_accepted mean callback success, not silicon proof.
 * current_lane==6 denotes masking; current_bank==3 denotes the final guard.
 */
int owner_aproc_stop_lane_requests(const struct owner_aproc_lane_stop_ops *ops,
	unsigned int max_polls_per_lane, struct owner_aproc_lane_stop_report *report);
#endif
