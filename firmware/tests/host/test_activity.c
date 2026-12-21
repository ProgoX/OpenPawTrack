/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include "activity.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
	struct activity a;

	/* after boot: moving, nothing counted */
	act_init(&a, 1000);
	CHECK(a.counter == 0);
	CHECK(act_is_moving(&a, 1000, 600));
	CHECK(act_is_moving(&a, 600999, 600));
	CHECK(!act_is_moving(&a, 601000, 600));

	/* one count per 5-s window, however often the sensor fires */
	act_motion(&a, 700000);
	act_motion(&a, 700100);
	act_motion(&a, 704999);
	CHECK(a.counter == 1);
	act_motion(&a, 705000);
	CHECK(a.counter == 2);

	/* rest starts 10 min after the last motion, not after the last window */
	act_motion(&a, 706000);
	CHECK(a.counter == 2);
	CHECK(act_is_moving(&a, 1305999, 600));
	CHECK(!act_is_moving(&a, 1306000, 600));
	CHECK(act_rest_min(&a, 706000 + 59999) == 0);
	CHECK(act_rest_min(&a, 706000 + 25 * 60000) == 25);
	CHECK(act_rest_min(&a, 706000 + 70000LL * 60000) == 65535);

	/* the counter wraps like the protocol expects */
	a.counter = 65535;
	act_motion(&a, 2000000);
	CHECK(a.counter == 0);

	printf(fails ? "%d FAILED\n" : "activity: all tests passed\n", fails);
	return fails ? 1 : 0;
}
