#include "aproc_boot.h"
#include "aproc_controls.h"

static int valid_ops(const struct owner_aproc_boot_ops *ops)
{
	return ops && ops->mute && ops->hold && ops->prepare && ops->arm &&
		ops->start && ops->next && ops->wait && ops->disarm;
}

static int cleanup(const struct owner_aproc_boot_ops *ops,
	struct owner_aproc_boot_report *report)
{
	if (ops->mute(ops->context))
		report->cleanup_failed |= OWNER_BOOT_MUTE_FAILED;
	if (ops->hold(ops->context))
		report->cleanup_failed |= OWNER_BOOT_HOLD_FAILED;
	if (ops->disarm(ops->context))
		report->cleanup_failed |= OWNER_BOOT_DISARM_FAILED;
	return report->cleanup_failed ? OWNER_BOOT_CLEANUP_FAILED : report->cause;
}

int owner_aproc_boot_stop(const struct owner_aproc_boot_ops *ops,
	struct owner_aproc_boot_report *report)
{
	struct owner_aproc_boot_report r = { OWNER_BOOT_STOP, 0, 0, 0, 0, 0 };
	int rc;
	if (!valid_ops(ops) || !report)
		return OWNER_BOOT_INVALID;
	rc = cleanup(ops, &r);
	*report = r;
	return rc;
}

int owner_aproc_boot_run(const struct owner_aproc_boot_ops *ops,
	unsigned int epoch, unsigned int polls, struct owner_aproc_boot_report *report)
{
	struct owner_aproc_boot_report r = { OWNER_BOOT_MUTE, OWNER_BOOT_IO_ERROR, 0, 0, 0, 0 };
	struct owner_aproc_boot_event event;
	int rc;
	if (!valid_ops(ops) || !report || !epoch || !polls || polls > OWNER_BOOT_MAX_POLLS)
		return OWNER_BOOT_INVALID;
	r.epoch = epoch;
	if (ops->mute(ops->context))
		goto failed;
	r.phase = OWNER_BOOT_HOLD;
	if (ops->hold(ops->context))
		goto failed;
	r.phase = OWNER_BOOT_PREPARE;
	if (ops->prepare(ops->context))
		goto failed;
	r.phase = OWNER_BOOT_ARM;
	if (ops->arm(ops->context, epoch))
		goto failed;
	r.phase = OWNER_BOOT_START;
	if (ops->start(ops->context, epoch))
		goto failed;
	r.phase = OWNER_BOOT_WAIT;
	while (r.polls < polls) {
		/* Defensive initialization prevents a malformed backend response from
		 * reusing a previous event; a successful callback must still fill it. */
		event.epoch = event.header = event.argument1 = event.argument2 = 0;
		rc = ops->next(ops->context, &event);
		++r.polls;
		if (rc != 0 && rc != 1)
			goto failed;
		if (rc == 1 && event.epoch == epoch &&
		    owner_aproc_boot_notice(event.header, event.argument1, event.argument2,
					   &r.boot_status) && r.boot_status) {
			r.phase = OWNER_BOOT_NOTIFIED;
			r.cause = OWNER_BOOT_OK;
			*report = r;
			return OWNER_BOOT_OK;
		}
		if (r.polls < polls && ops->wait(ops->context)) {
			r.cause = OWNER_BOOT_CANCELLED;
			goto failed;
		}
	}
	r.cause = OWNER_BOOT_TIMEOUT;
failed:
	rc = cleanup(ops, &r);
	*report = r;
	return rc;
}
