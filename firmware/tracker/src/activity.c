/* SPDX-License-Identifier: Apache-2.0 */
#include "activity.h"

void act_init(struct activity *a, int64_t now_ms)
{
	*a = (struct activity){.last_motion_ms = now_ms};
}

void act_motion(struct activity *a, int64_t now_ms)
{
	a->last_motion_ms = now_ms;
	if (!a->any || now_ms - a->window_ms >= ACT_WINDOW_MS) {
		a->any = true;
		a->window_ms = now_ms;
		a->counter++;
	}
}

bool act_is_moving(const struct activity *a, int64_t now_ms, uint32_t threshold_s)
{
	return now_ms - a->last_motion_ms < (int64_t)threshold_s * 1000;
}

uint16_t act_rest_min(const struct activity *a, int64_t now_ms)
{
	int64_t min = (now_ms - a->last_motion_ms) / 60000;

	return min > UINT16_MAX ? UINT16_MAX : (uint16_t)min;
}
