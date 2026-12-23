/* SPDX-License-Identifier: Apache-2.0 */
/*
 * OpenPawTrack tracker firmware, milestone M2 (in progress):
 * every interval: GPS fix -> encrypted POSITION frame -> LoRa. After 10 min
 * without motion: a short REST frame instead, no GPS. Motion ends the rest.
 * On USB power: no GPS, only a HEARTBEAT every 30 min. Every 6 h on battery, and
 * when plugged in, a STATUS frame reports the energy accounting.
 * Commands from the server (radio.c) start the search mode: GNSS stays on and a
 * position goes out every few seconds until the time is up.
 * Between cycles, USB (without a cable), the GNSS UART and the radio are off.
 * Without open sky, GPS attempts become shorter and rarer (gps_policy.h).
 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "app.h"
#include "cmd.h"
#include "gps_policy.h"

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define USER_NODE         DT_PATH(zephyr_user)
#define FIRST_FIX_TIMEOUT 120   /* s, cold start */
#define HEARTBEAT_S       1800
#define STATUS_MS         (6 * 3600 * 1000)
#define SEARCH_MIN_BATT_MV 3600
#define SEARCH_NO_FIX_MS   30000   /* without a fix, only a sign of life */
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
static struct {
	volatile bool active;
	int64_t end_ms;
	uint8_t interval_s;
} search;
static volatile uint32_t search_request_s;   /* from the console */
static volatile bool search_requested;
static struct {
	int64_t end_ms;
	uint8_t pattern;
	bool on;
} led;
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

void app_on_downlink(void)
{
	k_sem_give(&wake);
}

void app_search(uint32_t seconds)
{
	search_request_s = seconds;
	search_requested = true;
	k_sem_give(&wake);
}

uint32_t app_search_left_s(void)
{
	return search.active ? (uint32_t)MAX((search.end_ms - k_uptime_get()) / 1000, 0) : 0;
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
	return (search.active ? OPT_ST_SEARCH : 0) |
	       (motion_is_moving(rest_threshold_s) ? OPT_ST_MOVING : 0) |
	       (on_usb ? OPT_ST_CHARGING : 0) |
	       (gnss_unix_time() ? OPT_ST_TIME_VALID : 0);
}

/* Die temperature for every uplink that carries one (protocol.md §5.5). */
static uint8_t temp_byte(void)
{
	float c = 0;
	bool ok = temperature_c(&c);

	return opt_encode_temp(c, ok);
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

/* The green LED on command, to find the cat in the dark. */
static void led_fn(struct k_timer *t)
{
	if (k_uptime_get() >= led.end_ms || led.pattern == 0) {
		k_timer_stop(t);
		led.on = false;
	} else {
		led.on = led.pattern == 3 || !led.on;
	}
	gpio_pin_set_dt(&led_green, led.on);
}
static K_TIMER_DEFINE(led_timer, led_fn, NULL);

static void led_start(uint16_t seconds, uint8_t pattern)
{
	led.end_ms = k_uptime_get() + (int64_t)seconds * 1000;
	led.pattern = pattern;
	led.on = false;
	k_timer_start(&led_timer, K_NO_WAIT, pattern == 2 ? K_MSEC(125) : K_MSEC(500));
}

static void search_set(uint32_t seconds, uint8_t interval_s)
{
	search.active = seconds > 0;
	search.end_ms = k_uptime_get() + (int64_t)seconds * 1000;
	search.interval_s = interval_s;
	LOG_INF("search mode %s", search.active ? "on" : "off");
}

static void ack_command(uint32_t cmd_seq, uint8_t result)
{
	uint8_t plain[16];
	size_t n = opt_build_cmd_ack(plain, base_state(), battery_mv(), cmd_seq, result);

	k_msleep(500); /* the receiver must switch back from sending */
	send(plain, n, store_next_seq());
	LOG_INF("command %u: result %u, tx %d", cmd_seq, result, status.last_tx_err);
}

static void handle_downlinks(void)
{
	static uint8_t last_result;
	struct radio_frame f;
	uint8_t plain[OPT_MAX_FRAME_LEN];
	uint32_t id, seq, last;
	enum opt_dir dir;

	while (radio_get(&f)) {
		int n = opt_open(store_key(), f.data, f.len, &id, &seq, &dir, plain);

		if (n < 1 || dir != OPT_DOWNLINK || id != store_device_id() || plain[0] != OPT_T_CMD) {
			continue; /* not for this tracker */
		}
		bool have = store_last_downlink(&last);
		enum cmd_seq what = cmd_check_seq(have, last, seq);

		if (what == CMD_SEQ_REPEAT) {
			ack_command(seq, last_result); /* our answer got lost */
			continue;
		}
		struct cmd_action a;
		bool battery_ok = on_usb || battery_mv() >= SEARCH_MIN_BATT_MV;

		if (what == CMD_SEQ_OLD || !cmd_parse(&plain[1], (size_t)n - 1, battery_ok, &a)) {
			LOG_WRN("command %u ignored", seq);
			continue;
		}
		(void)store_set_downlink(seq);
		last_result = a.result;
		if (a.search_start) {
			search_set(a.search_s, a.interval_s);
		} else if (a.search_stop) {
			search_set(0, 0);
		}
		if (a.led) {
			led_start(a.led_s, a.led_pattern);
		}
		want_status = want_status || a.send_status;
		ack_command(seq, a.result);
	}
	if (search_requested) {
		search_requested = false;
		search_set(search_request_s, 5);
	}
}

static void send_search_position(const struct gnss_result *g, bool fresh)
{
	uint8_t plain[32];
	struct opt_fix fix = g->fix;

	if (!g->valid) {
		fix = (struct opt_fix){.lat_e7 = OPT_LATLON_UNKNOWN, .lon_e7 = OPT_LATLON_UNKNOWN,
				       .hacc_m = 255};
	}
	size_t n = opt_build_position(plain, base_state() | (fresh ? OPT_ST_FIX_NEW : 0), battery_mv(),
				      motion_activity(), &fix, fresh ? g->sats : 0, fresh ? 0 : 255, temp_byte());

	send(plain, n, store_next_seq());
}

static void run_search(void)
{
	struct gnss_result g = *gnss_last();
	int64_t start = k_uptime_get(), next = start, fix_at = -1, sent_at = start;

	gnss_power(true);
	radio_listen(RADIO_CONTINUOUS);
	while (search.active) {
		handle_downlinks();
		int64_t now = k_uptime_get();

		if (now >= search.end_ms || (!usb_present() && battery_mv() < SEARCH_MIN_BATT_MV)) {
			search_set(0, 0);
			break;
		}
		if (gnss_track(&g, (uint32_t)CLAMP(next - now, 20, 300))) {
			fix_at = k_uptime_get();
		}
		now = k_uptime_get();
		if (now < next) {
			continue;
		}
		bool fresh = fix_at >= 0 && now - fix_at < 3000;

		if (fresh || now - sent_at >= SEARCH_NO_FIX_MS) {
			send_search_position(&g, fresh);
			sent_at = now;
		}
		next = MAX(next + search.interval_s * 1000, k_uptime_get() + 500);
	}
	radio_listen(RADIO_SAMPLING);
	gnss_power(false);
	en_search(&en, (uint32_t)(k_uptime_get() - start));
}

static void rest(void)
{
	uint8_t plain[32];
	uint8_t state = base_state();
	uint16_t min = motion_rest_min();
	size_t n = opt_build_rest(plain, state, battery_mv(), motion_activity(), min, temp_byte());
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	status.rests++;
	LOG_INF("REST seq %u, %u min without motion, tx %d", seq, min, status.last_tx_err);
	ct_after_rest();
	gnss_check_standby();
}

/* Returns false if a command from the server interrupted it. */
static bool cycle(bool use_gps)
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
		if (!ok && radio_waiting()) {
			return false;
		}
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

	size_t n = opt_build_position(plain, state, battery_mv(), motion_activity(), &g.fix, g.sats, g.ttff_s,
				      temp_byte());
	uint32_t seq = store_next_seq();

	send(plain, n, seq);
	LOG_INF("POSITION seq %u %s, tx %d", seq,
		ok ? "with fix" : use_gps ? "without fix" : "GPS skipped", status.last_tx_err);
	return true;
}

enum power_event { POWER_SAME, POWER_PLUGGED, POWER_UNPLUGGED };

static enum power_event update_power(void)
{
	if (external_power() == on_usb) {
		return POWER_SAME;
	}
	k_msleep(1000); /* let the plug settle */
	if (external_power() == on_usb) {
		return POWER_SAME;
	}
	on_usb = !on_usb;
	LOG_INF("now on %s", on_usb ? "USB power" : "battery");
	if (on_usb) {
		en_stop(&en, k_uptime_get());
		want_status = true; /* the totals of the run that just ended */
		return POWER_PLUGGED;
	}
	en_start(&en, k_uptime_get());
	last_status_ms = k_uptime_get();
	gp_reset(&gps);
	return POWER_UNPLUGGED;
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

	int64_t due = 0; /* time of the next regular frame */

	for (;;) {
		if (!store_has_key()) {
			LOG_WRN("no key: register device %08x in the web UI, then: opt key <hex>",
				store_device_id());
			flash(&led_blue, 50);
			k_sem_take(&wake, K_SECONDS(30));
			continue;
		}
		k_sem_reset(&wake); /* everything that gives it also leaves a flag that is checked below */
		radio_listen(RADIO_SAMPLING);
		handle_downlinks();
		if (search.active) {
			run_search();
			due = 0; /* back to normal with a regular frame */
			continue;
		}
		enum power_event power = update_power();

		if (want_status || (!on_usb && k_uptime_get() - last_status_ms >= STATUS_MS)) {
			want_status = false;
			send_status();
			k_msleep(3000); /* a pause before the next frame */
		}
		bool moving = motion_is_moving(rest_threshold_s);
		bool woke_up = resting && moving;
		int64_t now = k_uptime_get();

		if (!force && power == POWER_SAME && !woke_up && now < due) {
			k_sem_take(&wake, K_MSEC(due - now));
			continue;
		}
		if (resting) {
			gp_reset(&gps); /* it woke up or stays asleep: the next attempt counts as the first */
		}
		resting = false;
		if (force || power == POWER_UNPLUGGED || (!on_usb && moving)) {
			bool use_gps = gp_should_try(&gps) || force;

			force = false;
			if (!cycle(use_gps)) {
				force = true; /* handle the command first, then start over */
				continue;
			}
		} else if (on_usb) {
			heartbeat();
		} else {
			rest();
			resting = true;
		}
		due = k_uptime_get() + (int64_t)(on_usb ? HEARTBEAT_S : store_params()->interval_s) * 1000;
	}
	return 0;
}
