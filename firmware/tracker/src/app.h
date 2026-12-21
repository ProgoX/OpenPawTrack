/* SPDX-License-Identifier: Apache-2.0 */
#ifndef OPT_APP_H
#define OPT_APP_H

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include "proto.h"

#define FW_MAJOR 0
#define FW_MINOR 2

/* gnss.c */
struct gnss_result {
	struct opt_fix fix;
	uint8_t sats;
	uint8_t ttff_s;   /* 255 = timeout */
	bool valid;
};
int gnss_init(void);
void gnss_power(bool on);
bool gnss_acquire(struct gnss_result *res, uint32_t timeout_s);
const struct gnss_result *gnss_last(void);
uint32_t gnss_unix_time(void);    /* 0 if never synced */

/* radio.c */
int radio_init(void);
int radio_send(const uint8_t *data, size_t len);
uint32_t radio_airtime_last_hour_ms(void);

/* store.c */
struct opt_params {
	uint32_t interval_s;
	uint32_t gps_timeout_s;
	int8_t tx_power_dbm;
};
int store_init(void);
bool store_has_key(void);
const uint8_t *store_key(void);
int store_set_key(const uint8_t key[16]);
uint32_t store_next_seq(void);
uint32_t store_peek_seq(void);
struct opt_params *store_params(void);
int store_save_params(void);
uint32_t store_device_id(void);

/* battery.c */
int battery_init(void);
int battery_mv(void);

/* usb_power.c */
int usb_power_init(void);          /* USB only while a cable is plugged in */

/* main.c */
void app_trigger_send(void);
struct app_status {
	uint32_t uplinks;
	uint32_t fix_ok;
	uint32_t fix_fail;
	int last_tx_err;
	int64_t last_tx_uptime_ms;
};
const struct app_status *app_status(void);

#endif
