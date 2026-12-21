/* SPDX-License-Identifier: Apache-2.0 */
#include "energy.h"

static uint16_t sat16(uint64_t v)
{
	return v > UINT16_MAX ? UINT16_MAX : (uint16_t)v;
}

void en_start(struct energy *e, int64_t now_ms)
{
	*e = (struct energy){.on_battery = true, .since_ms = now_ms};
}

void en_stop(struct energy *e, int64_t now_ms)
{
	e->battery_ms = en_battery_ms(e, now_ms);
	e->on_battery = false;
}

void en_gps(struct energy *e, uint32_t ms, bool fix)
{
	if (!e->on_battery) {
		return;
	}
	e->gps_ms += ms;
	if (fix) {
		e->fix_ok++;
	} else {
		e->fix_fail++;
	}
}

void en_tx(struct energy *e, uint32_t ms)
{
	if (e->on_battery) {
		e->tx_ms += ms;
	}
}

void en_search(struct energy *e, uint32_t ms)
{
	if (e->on_battery) {
		e->gps_ms += ms;
		e->rx_ms += ms;
	}
}

uint64_t en_battery_ms(const struct energy *e, int64_t now_ms)
{
	return e->on_battery ? (uint64_t)(now_ms - e->since_ms) : e->battery_ms;
}

uint16_t en_centi_mah(uint64_t ms, uint32_t ua)
{
	return sat16((ms * ua + 18000000u) / 36000000u);
}

void en_values(const struct energy *e, int64_t now_ms, uint16_t vals[8])
{
	uint64_t ms = en_battery_ms(e, now_ms);

	vals[0] = en_centi_mah(e->gps_ms, EN_GPS_UA);
	vals[1] = en_centi_mah(e->tx_ms, EN_TX_UA);
	vals[2] = en_centi_mah(e->rx_ms + ms * EN_SAMPLE_MS / EN_PERIOD_MS, EN_RX_UA);
	vals[3] = 0; /* BLE is not used yet */
	vals[4] = en_centi_mah(ms, EN_BASE_UA);
	vals[5] = sat16(ms / 3600000u);
	vals[6] = sat16(e->fix_ok);
	vals[7] = sat16(e->fix_fail);
}
