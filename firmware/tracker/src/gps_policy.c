/* SPDX-License-Identifier: Apache-2.0 */
#include "gps_policy.h"

void gp_reset(struct gps_policy *p)
{
	*p = (struct gps_policy){0};
}

bool gp_should_try(struct gps_policy *p)
{
	if (p->fails < GP_INDOOR_FAILS || ++p->skipped >= GP_INDOOR_EVERY) {
		p->skipped = 0;
		return true;
	}
	return false;
}

void gp_result(struct gps_policy *p, bool fix)
{
	p->skipped = 0;
	if (fix) {
		p->fails = 0;
	} else if (p->fails < UINT8_MAX) {
		p->fails++;
	}
}

bool gp_give_up(uint32_t elapsed_s, bool strong_known, uint8_t strong)
{
	return strong_known && elapsed_s >= GP_CHECK_S && strong < GP_MIN_STRONG;
}
