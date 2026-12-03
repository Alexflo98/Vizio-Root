/* SPDX-License-Identifier: GPL-2.0 */
#include <assert.h>
#include <stdio.h>
#include "lowlog_layout.h"

int main(void)
{
	const unsigned int spans[] = {0, 0x01800000, 0x12000000, 8192,
		0x471f5000, 8294400};
	unsigned int invalid[4], i;
	const unsigned int bad_logs[] = {0, 0x0fff0000, 0x10001000,
		0x1eff8000, 0x1f000000, 0x21000000, 0xffff0000};
	const unsigned int bad_stages[] = {0, 0x0fc00000, 0x10001000,
		0x1f000000, 0xffc00000};
	assert(sizeof(unsigned int) == 4);
	assert(!owner_lowlog_inputs(0x10000000, 0x390000, spans, 6));
	assert(!owner_lowlog_inputs(0x1eff0000, 0x390000, spans, 6));
	for (i = 0; i < sizeof(bad_logs)/sizeof(bad_logs[0]); ++i)
		assert(owner_lowlog_inputs(bad_logs[i], 0x390000, spans, 6));
	assert(owner_lowlog_inputs(0x12000000, 0x390000, spans, 6));
	assert(owner_lowlog_inputs(0x18000000, 0, spans, 6));
	assert(owner_lowlog_inputs(0x18000000, 0x400001, spans, 6));
	assert(owner_lowlog_inputs(0x18000000, 0x390000, NULL, 6));
	assert(owner_lowlog_inputs(0x18000000, 0x390000, spans, 0));
	assert(owner_lowlog_inputs(0x18000000, 0x390000, spans, 3));
	assert(owner_lowlog_inputs(0x18000000, 0x390000, spans, 34));
	invalid[0] = 0x10000000; invalid[1] = 0x1000;
	invalid[2] = 0x10001000; invalid[3] = 0x1000;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 4)); /* adjacency */
	invalid[2] = 0x10000000;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 4)); /* duplicate */
	invalid[2] = 0x08000000;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 4)); /* unordered */
	invalid[0] = 0xfffff000; invalid[1] = 0x1000;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 2)); /* overflow */
	invalid[0] = 0x10000001; invalid[1] = 0x1000;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 2));
	invalid[0] = 0x10000000; invalid[1] = 1;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 2));
	invalid[1] = 0;
	assert(owner_lowlog_inputs(0x18000000, 0x390000, invalid, 2));

	assert(!owner_lowlog_image(0x360001, 0x390000));
	assert(!owner_lowlog_image(0x3ff000, 0x400000));
	assert(owner_lowlog_image(0, 0x390000));
	assert(owner_lowlog_image(0x3ff001, 0x400000));
	assert(owner_lowlog_image(0x360001, 0x360000));
	assert(owner_lowlog_image(0x360001, 0x400001));
	assert(owner_lowlog_image(~0u, ~0u));

	assert(!owner_lowlog_stage(0x10000000, 10, 0x1f000000, 0x1eff0000,
		0x390000, spans, 6));
	assert(!owner_lowlog_stage(0x1ec00000, 10, 0x1f000000, 0x18000000,
		0x390000, spans, 6));
	for (i = 0; i < sizeof(bad_stages)/sizeof(bad_stages[0]); ++i)
		assert(owner_lowlog_stage(bad_stages[i], 10, 0x1f000000,
			0x18000000, 0x390000, spans, 6));
	assert(owner_lowlog_stage(0x17400000, 11, 0x1f000000, 0x18000000,
		0x390000, spans, 6));
	assert(owner_lowlog_stage(0x17400000, 10, 0x177fffff, 0x18000000,
		0x390000, spans, 6));
	assert(owner_lowlog_stage(0x17400000, 10, 0x1000, 0x18000000,
		0x390000, spans, 6));
	assert(owner_lowlog_stage(0x18000000, 10, 0x1f000000, 0x18000000,
		0x390000, spans, 6));
	assert(owner_lowlog_stage(0x12000000, 10, 0x1f000000, 0x18000000,
		0x390000, spans, 6));
	/* A previous dry-run address cannot stand in for the current allocation. */
	invalid[0] = 0x17800000; invalid[1] = 4096;
	assert(!owner_lowlog_stage(0x17400000, 10, 0x1f000000, 0x18000000,
		0x390000, invalid, 2));
	assert(owner_lowlog_stage(0x17800000, 10, 0x1f000000, 0x18000000,
		0x390000, invalid, 2));
	puts("PASS: lowlog input, image, actual-stage bounds and overlap groups; arithmetic only");
	return 0;
}
