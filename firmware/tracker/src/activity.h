/* SPDX-License-Identifier: Apache-2.0 */
/* Activity and rest bookkeeping (protocol.md §5.6). Pure C, no Zephyr. */
#ifndef OPT_ACTIVITY_H
#define OPT_ACTIVITY_H

#include <stdbool.h>
#include <stdint.h>

#define ACT_WINDOW_MS 5000

struct activity {
	int64_t last_motion_ms;
	int64_t window_ms;     /* start of the last counted window */
	bool any;              /* a window has been counted */
	uint16_t counter;      /* active 5-s windows, wraps */
};

/* Start as "just moved", so that the first cycle after boot takes a GPS fix. */
void act_init(struct activity *a, int64_t now_ms);

/* The sensor reported motion. Counts at most one window per 5 s. */
void act_motion(struct activity *a, int64_t now_ms);

bool act_is_moving(const struct activity *a, int64_t now_ms, uint32_t threshold_s);

/* Minutes since the last motion, saturating at 65535. */
uint16_t act_rest_min(const struct activity *a, int64_t now_ms);

#endif
