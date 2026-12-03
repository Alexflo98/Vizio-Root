#include "aproc_pll2.h"

static int valid(const struct owner_aproc_pll_ops *ops,
	const struct owner_aproc_apll2_config *config)
{
	return ops && ops->io.read && ops->io.write && ops->guard &&
		ops->delay_us && ops->measure_hz && config &&
		(config->hdmi_digital_base == 0 ||
		 config->hdmi_digital_base == 0x1000u ||
		 config->hdmi_digital_base == 0x2000u) &&
		config->mclk_fs <= 5 && config->no_retry <= 1;
}

static int guard(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r)
{
	r->callback_result = ops->guard(ops->io.context);
	return r->callback_result ? OWNER_PLL_GUARD : OWNER_PLL_OK;
}

static int read_value(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r, unsigned int offset,
	unsigned int *value)
{
	int rc = guard(ops, r);
	if (rc) return rc;
	r->last_offset = offset;
	r->callback_result = ops->io.read(ops->io.context, offset, value);
	return r->callback_result ? OWNER_PLL_IO : OWNER_PLL_OK;
}

static int write_value(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r, unsigned int offset,
	unsigned int value)
{
	int rc = guard(ops, r);
	if (rc) return rc;
	r->last_offset = offset;
	++r->writes_attempted;
	r->callback_result = ops->io.write(ops->io.context, offset, value);
	return r->callback_result ? OWNER_PLL_IO : OWNER_PLL_OK;
}

static int update(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r, unsigned int offset,
	unsigned int mask, unsigned int value)
{
	unsigned int before;
	int rc = read_value(ops, r, offset, &before);
	if (rc) return rc;
	return write_value(ops, r, offset, (before & ~mask) | value);
}

static int delay(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r, unsigned int us)
{
	int rc = guard(ops, r);
	if (rc) return rc;
	r->callback_result = ops->delay_us(ops->io.context, us);
	return r->callback_result ? OWNER_PLL_DELAY : OWNER_PLL_OK;
}

int owner_aproc_initialize_apll2(const struct owner_aproc_pll_ops *ops,
	const struct owner_aproc_apll2_config *config,
	struct owner_aproc_apll2_report *report)
{
	static const unsigned int analog_masks[] = {
		0x80000000u, 0x70000000u, 0x0c000000u, 0x000000ffu, 0x00400000u
	};
	static const unsigned int analog_values[] = {
		0, 0x40000000u, 0, 0, 0x00400000u
	};
	static const unsigned int sigma_offsets[] = {
		0x9c, 0x9c, 0xb4, 0xb8, 0xb8, 0xb8, 0xb8, 0xb8
	};
	static const unsigned int sigma_masks[] = {
		7, 0x1000, 0x7fffffffu, 0x100, 0x80, 0x80, 0x100, 0x3000
	};
	static const unsigned int sigma_values[] = {
		3, 0, 0x624dd2f1u, 0x100, 0x80, 0, 0x100, 0x3000
	};
	static const unsigned int divider_values[] = { 0x800, 0x400, 0x400, 0x400, 0x200 };
	struct owner_aproc_apll2_report r = { { 0 }, 0, 0, 0, 0, 0, 0, 0 };
	unsigned int i, j, base, attempts, hz;
	int rc;
	if (!valid(ops, config) || !report) return OWNER_PLL_INVALID;
	base = 0x2e000u + config->hdmi_digital_base;
	attempts = config->no_retry ? 1 : OWNER_APLL1_MAX_ATTEMPTS;
	r.phase = OWNER_PLL_SETUP;
	r.io.step = 1;
	rc = update(ops, &r.io, 0xd5e4, 3, 1);
	if (rc) goto done;
	r.io.step = 2;
	rc = delay(ops, &r.io, 100);
	if (rc) goto done;
	r.io.step = 3;
	rc = update(ops, &r.io, 0x6102c, 0x80000000u, 0x80000000u);
	if (rc) goto done;
	for (j = 0; j < 5; ++j) {
		r.io.step = j + 4;
		rc = update(ops, &r.io, 0x61018, analog_masks[j], analog_values[j]);
		if (rc) goto done;
	}
	for (i = 0; i < attempts; ++i) {
		r.phase = OWNER_PLL_PROGRAM;
		r.attempts = i + 1;
		for (j = 0; j < 8; ++j) {
			r.io.step = j + 1;
			rc = update(ops, &r.io, base + sigma_offsets[j], sigma_masks[j], sigma_values[j]);
			if (rc) goto done;
		}
		r.phase = OWNER_PLL_SETTLE;
		r.io.step = 1;
		rc = delay(ops, &r.io, 100);
		if (rc) goto done;
		r.io.step = 2;
		rc = delay(ops, &r.io, 900);
		if (rc) goto done;
		r.io.step = 3;
		rc = update(ops, &r.io, 0x61018, 0x80000000u, 0x80000000u);
		if (rc) goto done;
		r.io.step = 4;
		rc = delay(ops, &r.io, 100);
		if (rc) goto done;
		r.phase = OWNER_PLL_OBSERVE;
		r.io.step = 1;
		rc = guard(ops, &r.io);
		if (rc) goto done;
		r.io.callback_result = ops->measure_hz(ops->io.context, OWNER_APLL2_SOURCE, &hz);
		if (r.io.callback_result) { rc = OWNER_PLL_MEASURE; goto done; }
		++r.observations;
		r.last_hz = hz;
		r.hz_valid = 1;
		if (hz >= OWNER_APLL1_MIN_HZ && hz <= OWNER_APLL1_MAX_HZ) break;
	}
	if (i == attempts) { rc = OWNER_PLL_RANGE; goto done; }
	r.phase = OWNER_PLL_DIVIDER;
	if (config->mclk_fs == 5) {
		r.divider_skipped = 1;
	} else {
		r.io.step = 1;
		rc = update(ops, &r.io, 0xd084, 0x3f00, divider_values[config->mclk_fs]);
		if (rc) goto done;
		r.io.step = 2;
		rc = update(ops, &r.io, 0xd084, 1, config->mclk_fs == 3 ? 0 : 1);
		if (rc) goto done;
		r.divider_programmed = 1;
	}
	r.phase = OWNER_PLL_DONE;
	rc = OWNER_PLL_OK;
done:
	*report = r;
	return rc;
}

static int route(const struct owner_aproc_pll_ops *ops,
	struct owner_aproc_clock_write_report *r)
{
	unsigned int value;
	int rc;
	r->step = 1;
	rc = update(ops, r, 0xd21c, 7, 3);
	if (rc) return rc;
	r->step = 2;
	rc = update(ops, r, 0xd21c, 0x00ff0000u, 0x00470000u);
	if (rc) return rc;
	r->step = 3;
	rc = read_value(ops, r, 0xd21c, &value);
	if (rc) return rc;
	if ((value & 0x00ff0007u) != 0x00470003u) return OWNER_AUDIO_CLOCKS_ROUTE_MISMATCH;
	r->step = 4;
	rc = update(ops, r, 0xd438, 7, value & 7);
	if (rc) return rc;
	r->step = 5;
	rc = write_value(ops, r, 0x524c, 0x02220823u);
	if (rc) return rc;
	r->step = 6;
	rc = update(ops, r, 0xd214, 15, 1);
	if (rc) return rc;
	r->step = 7;
	rc = update(ops, r, 0xd218, 15, 2);
	if (rc) return rc;
	r->step = 8;
	return update(ops, r, 0xd36c, 7, 5);
}

int owner_aproc_initialize_audio_clocks(const struct owner_aproc_pll_ops *ops,
	unsigned int chip_version, const struct owner_aproc_apll2_config *config,
	struct owner_aproc_audio_clocks_report *report)
{
	struct owner_aproc_audio_clocks_report r = { 0 };
	int rc;
	if (!valid(ops, config) || config->mclk_fs == 5 || !report)
		return OWNER_PLL_INVALID;
	r.phase = OWNER_AUDIO_CLOCKS_PLL1;
	rc = owner_aproc_initialize_apll1(ops, chip_version, &r.apll1);
	if (rc) goto done;
	r.phase = OWNER_AUDIO_CLOCKS_PLL2;
	rc = owner_aproc_initialize_apll2(ops, config, &r.apll2);
	if (rc) goto done;
	r.phase = OWNER_AUDIO_CLOCKS_ROUTE;
	rc = route(ops, &r.route);
	if (rc) goto done;
	r.phase = OWNER_AUDIO_CLOCKS_DONE;
done:
	*report = r;
	return rc;
}
