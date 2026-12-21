/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include "gps_policy.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
	struct gps_policy p;

	/* the first three failures: try in every cycle */
	gp_reset(&p);
	for (int i = 0; i < 3; i++) {
		CHECK(gp_should_try(&p));
		gp_result(&p, false);
	}
	/* then every 3rd cycle, again and again */
	for (int i = 0; i < 4; i++) {
		CHECK(!gp_should_try(&p));
		CHECK(!gp_should_try(&p));
		CHECK(gp_should_try(&p));
		gp_result(&p, false);
	}
	/* a fix ends that */
	gp_result(&p, true);
	CHECK(gp_should_try(&p));
	CHECK(gp_should_try(&p));

	/* waking up ends it too */
	for (int i = 0; i < 300; i++) {
		gp_result(&p, false); /* must not wrap */
	}
	CHECK(!gp_should_try(&p));
	gp_reset(&p);
	CHECK(gp_should_try(&p));

	/* give up early only with poor reception, and never before 20 s */
	CHECK(!gp_give_up(19, true, 0));
	CHECK(gp_give_up(20, true, 2));
	CHECK(!gp_give_up(20, true, 3));
	CHECK(gp_give_up(40, true, 1));
	CHECK(!gp_give_up(40, false, 0));

	printf(fails ? "%d FAILED\n" : "gps_policy: all tests passed\n", fails);
	return fails ? 1 : 0;
}
