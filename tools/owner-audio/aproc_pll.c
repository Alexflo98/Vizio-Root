#include "aproc_pll.h"

#define APLL1_ANALOG 0x6101cu
#define APLL1_SELECT 0xd3fcu
#define APLL1_PCW 0x53d4u
#define APLL1_STROBE 0x53d8u
#define APLL1_DIVIDER 0xd080u
#define APLL1_SPECIAL_CHIP 0x58900001u

static int guarded(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_pll_report *r)
{
	r->callback_result = ops->guard(ops->io.context);
	return r->callback_result ? OWNER_PLL_GUARD : OWNER_PLL_OK;
}

static int write_value(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_pll_report *r, unsigned int offset, unsigned int value)
{
	int rc = guarded(ops, r);
	if (rc) return rc;
	r->last_offset = offset;
	++r->writes_attempted;
	r->callback_result = ops->io.write(ops->io.context, offset, value);
	return r->callback_result ? OWNER_PLL_IO : OWNER_PLL_OK;
}

static int update(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_pll_report *r, unsigned int offset,
	unsigned int mask, unsigned int value)
{
	unsigned int before;
	int rc = guarded(ops, r);
	if (rc) return rc;
	r->last_offset = offset;
	r->callback_result = ops->io.read(ops->io.context, offset, &before);
	if (r->callback_result) return OWNER_PLL_IO;
	return write_value(ops, r, offset, (before & ~mask) | value);
}

int owner_aproc_initialize_apll1(const struct owner_aproc_pll_ops *ops,
	unsigned int chip_version, struct owner_aproc_pll_report *report)
{
	struct owner_aproc_pll_report r = { 0 };
	static const unsigned int masks[] = {
		0x00e00000u, 0x02000000u, 0x01000000u, 0x0c000000u, 0x40000000u
	};
	unsigned int i, hz;
	int rc, special = chip_version == APLL1_SPECIAL_CHIP;
	if (!ops || !ops->io.read || !ops->io.write || !ops->guard ||
	    !ops->delay_us || !ops->measure_hz || !report)
		return OWNER_PLL_INVALID;
	r.chip_version = chip_version;
	r.phase = OWNER_PLL_SETUP;
	for (i = 0; i < 5; ++i) {
		unsigned int value = i == 0 ? masks[0] : i == 4 ? masks[4] :
			i == 3 && special ? 0x04000000u : 0;
		r.setup_step = i + 1;
		rc = update(ops, &r, APLL1_ANALOG, masks[i], value);
		if (rc) goto done;
	}
	if (special) {
		r.setup_step = 6;
		rc = update(ops, &r, APLL1_ANALOG, 0x000f0000u, 0x00070000u);
		if (rc) goto done;
	}
	for (i = 0; i < OWNER_APLL1_MAX_ATTEMPTS; ++i) {
		r.attempts = i + 1;
		r.phase = OWNER_PLL_PROGRAM;
		rc = write_value(ops, &r, APLL1_SELECT, 1);
		if (rc) goto done;
		rc = write_value(ops, &r, APLL1_PCW, 0xc2328000u);
		if (rc) goto done;
		rc = update(ops, &r, APLL1_ANALOG, 0x80000000u, 0x80000000u);
		if (rc) goto done;
		rc = update(ops, &r, APLL1_STROBE, 1, 1);
		if (rc) goto done;
		r.phase = OWNER_PLL_SETTLE;
		rc = guarded(ops, &r);
		if (rc) goto done;
		r.callback_result = ops->delay_us(ops->io.context, 1000);
		if (r.callback_result) { rc = OWNER_PLL_DELAY; goto done; }
		r.phase = OWNER_PLL_OBSERVE;
		rc = guarded(ops, &r);
		if (rc) goto done;
		r.callback_result = ops->measure_hz(ops->io.context, OWNER_APLL1_SOURCE, &hz);
		if (r.callback_result) { rc = OWNER_PLL_MEASURE; goto done; }
		++r.observations;
		r.last_hz = hz;
		r.hz_valid = 1;
		if (hz >= OWNER_APLL1_MIN_HZ && hz <= OWNER_APLL1_MAX_HZ)
			break;
	}
	if (i == OWNER_APLL1_MAX_ATTEMPTS) { rc = OWNER_PLL_RANGE; goto done; }
	r.phase = OWNER_PLL_DIVIDER;
	rc = update(ops, &r, APLL1_DIVIDER, 0x00003f00u, special ? 0x800u : 0x400u);
	if (rc) goto done;
	rc = update(ops, &r, APLL1_DIVIDER, 1, 1);
	if (rc) goto done;
	r.divider_programmed = 1;
	r.phase = OWNER_PLL_DONE;
done:
	*report = r;
	return rc;
}
