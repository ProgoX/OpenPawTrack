/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include "energy.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
	struct energy e = {0};
	uint16_t v[8];
	const int64_t h = 3600000;

	/* 1 h at 1 mA = 1 mAh = 100 units; saturates */
	CHECK(en_centi_mah(3600000, 1000) == 100);
	CHECK(en_centi_mah(0, 25000) == 0);
	CHECK(en_centi_mah(3600000ULL * 1000, 1000000) == 65535);

	/* on USB nothing counts */
	en_gps(&e, 1000, true);
	en_tx(&e, 1000);
	en_values(&e, 5 * h, v);
	for (int i = 0; i < 8; i++) {
		CHECK(v[i] == 0);
	}

	/* 24 h on battery: 6 min GPS = 2.5 mAh, 36 s TX = 0.45 mAh, listening 0.86 mAh, base 1.2 mAh */
	en_start(&e, 2 * h);
	en_gps(&e, 180000, true);
	en_gps(&e, 180000, false);
	en_tx(&e, 36000);
	en_values(&e, 26 * h, v);
	CHECK(v[0] == 250 && v[1] == 45 && v[2] == 86 && v[3] == 0 && v[4] == 120);
	CHECK(v[5] == 24 && v[6] == 1 && v[7] == 1);

	/* 6 min search: GNSS +2.5 mAh, receiver +0.65 mAh */
	en_search(&e, 360000);
	en_values(&e, 26 * h, v);
	CHECK(v[0] == 500 && v[2] == 151);

	/* plugged in: the totals freeze */
	en_stop(&e, 26 * h);
	en_gps(&e, 180000, true);
	en_values(&e, 90 * h, v);
	CHECK(v[0] == 500 && v[2] == 151 && v[4] == 120 && v[5] == 24 && v[6] == 1);

	/* unplugged: restart */
	en_start(&e, 90 * h);
	en_values(&e, 90 * h, v);
	CHECK(v[0] == 0 && v[4] == 0 && v[5] == 0 && v[6] == 0);

	printf(fails ? "%d FAILED\n" : "energy: all tests passed\n", fails);
	return fails ? 1 : 0;
}
