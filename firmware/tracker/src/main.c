/* SPDX-License-Identifier: Apache-2.0 */
/*
 * OpenPawTrack tracker firmware, milestone M2 (in progress):
 * every interval: GPS fix -> encrypted POSITION frame -> LoRa. After 10 min
 * without motion: a short REST frame instead, no GPS. Motion ends the rest.
 * On USB power: no GPS, only a HEARTBEAT every 30 min. Every 6 h on battery, and
 * when plugged in, a STATUS frame reports the energy accounting.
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
#define HEARTBEAT_S       1800
#define STATUS_MS         (6 * 3600 * 1000)
#define TEMP_MIN_C        0     /* no charging outside this range */
#define TEMP_MAX_C        45

static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(USER_NODE, led_green_gpios);
static const struct gpio_dt_spec led_blue = GPIO_DT_SPEC_GET(USER_NODE, led_blue_gpios);

static K_SEM_DEFINE(wake, 0, 1);
static volatile bool force;     /* a cycle was requested on the console */
static volatile bool resting;
static volatile bool ignore_usb;
static volatile bool want_status;
static bool on_usb;             /* the state the main loop acts on */
static int64_t last_status_ms;
static struct energy en;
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

void app_on_usb(void)
{
	k_sem_give(&wake);
}

void app_ignore_usb(bool on)
{
	ignore_usb = on;
	k_sem_give(&wake);
}

void app_send_status(void)
{
	want_status = true;
	k_sem_give(&wake);
}

const struct energy *app_energy(void)
{
	return &en;
}

static bool external_power(void)
{
	return usb_present() && !ignore_usb;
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
		en_tx(&en, opt_airtime_ms(len, 8));
		status.last_tx_uptime_ms = k_uptime_get();
		flash(&led_green, 80);
	}
}

static uint8_t base_state(void)
{
	return (motion_is_moving(rest_threshold_s) ? OPT_ST_MOVING : 0) |
	       (on_usb ? OPT_ST_CHARGING : 0) |
	       (gnss_unix_time() ? OPT_ST_TIME_VALID : 0);
}

static void heartbeat(void)
{
	uint8_t plain[32];
	float c = 0;
	bool ok = temperature_c(&c);
	/* The WisBlock charger reports nothing to the MCU: "charging" means USB power. */
	uint8_t charge = ok && (c < TEMP_MIN_C || c > TEMP_MAX_C) ? 3 : 1;
	size_t n = opt_build_heartbeat(plain, base_state(), battery_mv(), charge, opt_encode_temp(c, ok),
				       FW_MAJOR, FW_MINOR);
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	LOG_INF("HEARTBEAT seq %u, tx %d", seq, status.last_tx_err);
}

static void send_status(void)
{
	uint8_t plain[32];
	uint16_t vals[8];
	float c = 0;
	bool ok = temperature_c(&c);

	en_values(&en, k_uptime_get(), vals);
	size_t n = opt_build_status(plain, base_state(), battery_mv(), opt_encode_temp(c, ok), vals);
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	last_status_ms = k_uptime_get();
	LOG_INF("STATUS seq %u, tx %d", seq, status.last_tx_err);
}

static void rest(void)
{
	uint8_t plain[32];
	uint8_t state = base_state();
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
	uint8_t state = base_state();
	bool ever = gnss_last()->valid;

	bool ok = false;

	if (use_gps) {
		gpio_pin_set_dt(&led_blue, 1);
		int64_t t0 = k_uptime_get();

		gnss_power(true);
		ok = gnss_acquire(&g, ever ? store_params()->gps_timeout_s : FIRST_FIX_TIMEOUT);
		gnss_power(false);
		gpio_pin_set_dt(&led_blue, 0);
		gp_result(&gps, ok);
		en_gps(&en, (uint32_t)(k_uptime_get() - t0), ok);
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

/* Returns true if the tracker was just unplugged. */
static bool update_power(void)
{
	if (external_power() == on_usb) {
		return false;
	}
	k_msleep(1000); /* let the plug settle */
	if (external_power() == on_usb) {
		return false;
	}
	on_usb = !on_usb;
	LOG_INF("now on %s", on_usb ? "USB power" : "battery");
	if (on_usb) {
		en_stop(&en, k_uptime_get());
		want_status = true; /* the totals of the run that just ended */
		return false;
	}
	en_start(&en, k_uptime_get());
	last_status_ms = k_uptime_get();
	gp_reset(&gps);
	return true;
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

	on_usb = external_power();
	if (!on_usb) {
		en_start(&en, k_uptime_get());
	}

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
		bool unplugged = update_power();

		if (want_status || (!on_usb && k_uptime_get() - last_status_ms >= STATUS_MS)) {
			want_status = false;
			send_status();
			k_msleep(3000); /* a pause before the next frame */
		}
		if (force || unplugged || (!on_usb && motion_is_moving(rest_threshold_s))) {
			bool use_gps = gp_should_try(&gps) || force;

			force = false;
			cycle(use_gps);
		} else if (on_usb) {
			heartbeat();
		} else {
			rest();
			resting = true;
			if (motion_is_moving(rest_threshold_s)) {
				continue; /* it moved while the REST frame was sent */
			}
		}
		k_sem_take(&wake, K_SECONDS(on_usb ? HEARTBEAT_S : store_params()->interval_s));
	}
	return 0;
}
