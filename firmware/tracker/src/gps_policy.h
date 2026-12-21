/* SPDX-License-Identifier: Apache-2.0 */
/* When to use GPS, and when to give up (architecture.md §2.2). Pure C, no Zephyr. */
#ifndef OPT_GPS_POLICY_H
#define OPT_GPS_POLICY_H

#include <stdbool.h>
#include <stdint.h>

#define GP_CHECK_S       20  /* judge the reception after this time */
#define GP_MIN_STRONG    3   /* fewer strong satellites by then: no open sky */
#define GP_INDOOR_FAILS  3   /* from this many failures on ... */
#define GP_INDOOR_EVERY  3   /* ... try only every 3rd cycle */

struct gps_policy {
	uint8_t fails;     /* consecutive failed attempts, saturating */
	uint8_t skipped;   /* cycles skipped since the last attempt */
};

/* Start over, e.g. when the cat wakes up: it may have gone outside. */
void gp_reset(struct gps_policy *p);

/* Called once per cycle: use GPS this time? */
bool gp_should_try(struct gps_policy *p);

void gp_result(struct gps_policy *p, bool fix);

/* Stop an attempt early? `strong_known` is false if the module does not report signal levels. */
bool gp_give_up(uint32_t elapsed_s, bool strong_known, uint8_t strong);

#endif
