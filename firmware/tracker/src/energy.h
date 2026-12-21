/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Energy accounting on battery (protocol.md §6.1, STATUS). Pure C, no Zephyr.
 * It multiplies on-times by typical currents. It does not measure anything.
 */
#ifndef OPT_ENERGY_H
#define OPT_ENERGY_H

#include <stdbool.h>
#include <stdint.h>

#define EN_GPS_UA  25000   /* L76K while acquiring (RAK12501 datasheet) */
#define EN_TX_UA   45000   /* SX1262 at 14 dBm (architecture.md §2.3) */
#define EN_RX_UA    6500   /* SX1262 receiving, including the TCXO */
#define EN_SAMPLE_MS  50   /* listening for commands: this long ... */
#define EN_PERIOD_MS 9050  /* ... in every period (radio.c) */
#define EN_BASE_UA    50   /* sleep, sensor and MCU: assumption, not measured yet */

struct energy {
	bool on_battery;
	int64_t since_ms;      /* start of the current run on battery */
	uint64_t battery_ms;   /* length of the finished run */
	uint64_t gps_ms;
	uint64_t tx_ms;
	uint64_t rx_ms;        /* continuous reception in search mode */
	uint32_t fix_ok;
	uint32_t fix_fail;
};

/* Unplugged: everything restarts at 0. */
void en_start(struct energy *e, int64_t now_ms);

/* Plugged in: the totals stay readable until the next start. */
void en_stop(struct energy *e, int64_t now_ms);

/* These count only on battery. */
void en_gps(struct energy *e, uint32_t ms, bool fix);
void en_tx(struct energy *e, uint32_t ms);
void en_search(struct energy *e, uint32_t ms);   /* GNSS and receiver both on */

uint64_t en_battery_ms(const struct energy *e, int64_t now_ms);

/* 0.01 mAh units, saturating */
uint16_t en_centi_mah(uint64_t ms, uint32_t ua);

/* gps, tx, rx, ble, base, uptime_h, fix_ok, fix_fail: the order of the STATUS body */
void en_values(const struct energy *e, int64_t now_ms, uint16_t vals[8]);

#endif
