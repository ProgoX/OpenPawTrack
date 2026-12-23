/* SPDX-License-Identifier: Apache-2.0 */
#ifndef OPT_APP_H
#define OPT_APP_H

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include "energy.h"
#include "proto.h"

#define FW_MAJOR 0
#define FW_MINOR 8

/* gnss.c */
struct gnss_result {
	struct opt_fix fix;
	uint8_t sats;
	uint8_t ttff_s;   /* 255 = timeout */
	uint8_t strong;   /* satellites with a good signal at the end */
	uint8_t took_s;   /* length of the attempt */
	bool valid;
};
int gnss_init(void);
void gnss_power(bool on);
void gnss_rail(bool on);          /* 3V3_S, shared by all sensor slots */
void gnss_check_standby(void);     /* call now and then while resting */
const char *gnss_sleep_state(void);
bool gnss_acquire(struct gnss_result *res, uint32_t timeout_s);
bool gnss_track(struct gnss_result *res, uint32_t wait_ms);  /* module stays on: next fix */
const struct gnss_result *gnss_last(void);      /* last fix */
const struct gnss_result *gnss_attempt(void);   /* last attempt, with or without a fix */
uint32_t gnss_unix_time(void);    /* 0 if never synced */

/* radio.c */
enum radio_listen { RADIO_OFF, RADIO_SAMPLING, RADIO_CONTINUOUS };
#define RADIO_SAMPLE_MS 50
#define RADIO_SLEEP_MS  9000
struct radio_frame {
	uint8_t len;
	int16_t rssi;
	uint8_t data[OPT_MAX_FRAME_LEN];
};
int radio_init(void);
void radio_listen(enum radio_listen mode);
void radio_test_no_listen(bool off);
void ct_start(void);
void ct_poweroff(uint32_t delay_s);                          /* sleep current test, see current_test.c */
int ct_step(void);
void ct_after_rest(void);          /* current test: no command listening between cycles */   /* resumes by itself after radio_send() */
bool radio_get(struct radio_frame *f);
bool radio_waiting(void);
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
bool store_last_downlink(uint32_t *seq);   /* false if there was none with this key */
int store_set_downlink(uint32_t seq);

/* battery.c */
int battery_init(void);
int battery_mv(void);

/* motion.c */
enum motion_supply {
	MOTION_NONE,        /* no sensor found */
	MOTION_ON_3V3_S,    /* loses power with the GNSS rail */
	MOTION_ALWAYS_ON,
};
int motion_init(void);
void motion_pause(void);
void motion_resume(void);
enum motion_supply motion_supply(void);
bool motion_active(void);
int motion_read_reg(uint8_t reg, uint8_t *val);
bool motion_is_moving(uint32_t threshold_s);   /* true if no sensor is watching */
uint16_t motion_activity(void);
uint16_t motion_rest_min(void);

/* usb_power.c */
void usb_power_init(void);         /* USB only while a cable is plugged in */
bool usb_present(void);            /* external power on the USB connector */

/* temperature.c */
bool temperature_c(float *c);

/* main.c */
void app_trigger_send(void);
void app_on_motion(void);
void app_on_usb(void);
void app_on_downlink(void);
void app_search(uint32_t seconds);     /* 0 stops */
uint32_t app_search_left_s(void);
void app_ignore_usb(bool on);         /* behave as on battery, for tests; until the next reboot */
void app_send_status(void);
const struct energy *app_energy(void);
uint32_t *app_rest_threshold_s(void);   /* not saved, back to 600 s after a reboot */
struct app_status {
	uint32_t uplinks;
	uint32_t rests;
	uint32_t fix_ok;
	uint32_t fix_fail;
	uint32_t fix_skip;       /* cycles without a GPS attempt, probably indoors */
	int last_tx_err;
	int64_t last_tx_uptime_ms;
};
const struct app_status *app_status(void);

#endif
