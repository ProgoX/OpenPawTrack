/* SPDX-License-Identifier: Apache-2.0 */
/*
 * OpenPawTrack tracker firmware, milestone M2 (in progress):
 * every interval: GPS fix -> encrypted POSITION frame -> LoRa. After 10 min
 * without motion: a short REST frame instead, no GPS. Motion ends the rest.
 * Between cycles, USB (without a cable), the GNSS UART and the radio are off.
 * Without open sky, GPS attempts become shorter and rarer (gps_policy.h).
 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "app.h"
#include "gps_policy.h"

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define USER_NODE         DT_PATH(zephyr_user)
#define FIRST_FIX_TIMEOUT 120   /* s, cold start */

static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(USER_NODE, led_green_gpios);
static const struct gpio_dt_spec led_blue = GPIO_DT_SPEC_GET(USER_NODE, led_blue_gpios);

static K_SEM_DEFINE(wake, 0, 1);
static volatile bool force;     /* a cycle was requested on the console */
static volatile bool resting;
static uint32_t rest_threshold_s = 600;
static struct gps_policy gps;
static struct app_status status = {.last_tx_err = 0};

void app_trigger_send(void)
{
	force = true;
	k_sem_give(&wake);
}

void app_on_motion(void)
{
	if (resting) {
		k_sem_give(&wake);
	}
}

uint32_t *app_rest_threshold_s(void)
{
	return &rest_threshold_s;
}

const struct app_status *app_status(void)
{
	return &status;
}

static void flash(const struct gpio_dt_spec *led, int ms)
{
	gpio_pin_set_dt(led, 1);
	k_msleep(ms);
	gpio_pin_set_dt(led, 0);
}

static void send(const uint8_t *plain, size_t n, uint32_t seq)
{
	uint8_t frame[OPT_MAX_FRAME_LEN];
	int len = opt_seal(store_key(), store_device_id(), seq, OPT_UPLINK, plain, n, frame);

	status.last_tx_err = len > 0 ? radio_send(frame, len) : -EINVAL;
	if (!status.last_tx_err) {
		status.uplinks++;
		status.last_tx_uptime_ms = k_uptime_get();
		flash(&led_green, 80);
	}
}

static void rest(void)
{
	uint8_t plain[32];
	uint8_t state = gnss_unix_time() ? OPT_ST_TIME_VALID : 0;
	uint16_t min = motion_rest_min();
	size_t n = opt_build_rest(plain, state, battery_mv(), motion_activity(), min);
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	status.rests++;
	LOG_INF("REST seq %u, %u min without motion, tx %d", seq, min, status.last_tx_err);
	gnss_check_standby();
}

static void cycle(bool use_gps)
{
	struct gnss_result g;
	uint8_t plain[32];
	uint8_t state = motion_is_moving(rest_threshold_s) ? OPT_ST_MOVING : 0;
	bool ever = gnss_last()->valid;

	bool ok = false;

	if (use_gps) {
		gpio_pin_set_dt(&led_blue, 1);
		gnss_power(true);
		ok = gnss_acquire(&g, ever ? store_params()->gps_timeout_s : FIRST_FIX_TIMEOUT);
		gnss_power(false);
		gpio_pin_set_dt(&led_blue, 0);
		gp_result(&gps, ok);
		if (ok) {
			status.fix_ok++;
		} else {
			status.fix_fail++;
		}
	} else {
		status.fix_skip++;
	}

	if (ok) {
		state |= OPT_ST_FIX_NEW;
	} else {
		g = *gnss_last();   /* last known fix, or "unknown" */
		if (!g.valid) {
			g.fix = (struct opt_fix){.time = 0, .lat_e7 = OPT_LATLON_UNKNOWN,
						 .lon_e7 = OPT_LATLON_UNKNOWN, .hacc_m = 255};
		}
		g.sats = 0;
		g.ttff_s = 255;
	}
	if (gnss_unix_time()) {
		state |= OPT_ST_TIME_VALID;
	}

	size_t n = opt_build_position(plain, state, battery_mv(), motion_activity(), &g.fix, g.sats, g.ttff_s);
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	LOG_INF("POSITION seq %u %s, tx %d", seq,
		ok ? "with fix" : use_gps ? "without fix" : "GPS skipped", status.last_tx_err);
}

int main(void)
{
	gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_blue, GPIO_OUTPUT_INACTIVE);

	LOG_INF("OpenPawTrack tracker %d.%d", FW_MAJOR, FW_MINOR);
	usb_power_init();
	if (store_init() || gnss_init() || radio_init() || battery_init()) {
		LOG_ERR("init failed, check the hardware (GNSS in slot A?)");
	}
	(void)motion_init(); /* without the sensor, every cycle uses GPS */

	for (;;) {
		if (!store_has_key()) {
			LOG_WRN("no key: register device %08x in the web UI, then: opt key <hex>",
				store_device_id());
			flash(&led_blue, 50);
			k_sem_take(&wake, K_SECONDS(30));
			continue;
		}
		if (resting) {
			gp_reset(&gps); /* it woke up or stays asleep: the next attempt counts as the first */
		}
		resting = false;
		k_sem_reset(&wake); /* requests are kept in `force`, motion in the sensor state */
		if (force || motion_is_moving(rest_threshold_s)) {
			bool use_gps = gp_should_try(&gps) || force;

			force = false;
			cycle(use_gps);
		} else {
			rest();
			resting = true;
			if (motion_is_moving(rest_threshold_s)) {
				continue; /* it moved while the REST frame was sent */
			}
		}
		k_sem_take(&wake, K_SECONDS(store_params()->interval_s));
	}
	return 0;
}
