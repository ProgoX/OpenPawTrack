/* SPDX-License-Identifier: Apache-2.0 */
/*
 * RAK12501 (Quectel L76K) on UART1: power control and NMEA position acquisition.
 *
 * Between cycles the module is switched off through 3V3_S. If the accelerometer
 * hangs on the same rail, the rail stays on and the module is sent to standby
 * ($PCAS12) instead. Only a power cycle wakes it from there. If it ignores the
 * command, the rail is cut anyway and the tracker works without motion detection.
 */
#include <stdlib.h>
#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include "app.h"
#include "gps_policy.h"
#include "nmea.h"

LOG_MODULE_REGISTER(gnss, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)
#define LINE_MAX  100

static const struct device *const uart = DEVICE_DT_GET(DT_PHANDLE(USER_NODE, gnss_uart));
static const struct gpio_dt_spec pwr = GPIO_DT_SPEC_GET(USER_NODE, gnss_power_gpios);

K_MSGQ_DEFINE(nmea_q, LINE_MAX, 16, 1);

static char rx_line[LINE_MAX];
static size_t rx_len;
static struct gnss_result last, attempt;
static struct nmea_state track;
static bool track_configured;
static bool rail_on;
static const char *sleep_state = "off";
static uint32_t time_base_unix;
static int64_t time_base_uptime_ms;

static void uart_cb(const struct device *dev, void *user_data)
{
	uint8_t c;

	ARG_UNUSED(user_data);
	uart_irq_update(dev);
	if (!uart_irq_rx_ready(dev)) {
		return;
	}
	while (uart_fifo_read(dev, &c, 1) == 1) {
		if (c == '$') {
			rx_len = 0;
		}
		if (rx_len < LINE_MAX - 1) {
			rx_line[rx_len++] = (char)c;
		}
		if (c == '\n') {
			rx_line[rx_len] = 0;
			(void)k_msgq_put(&nmea_q, rx_line, K_NO_WAIT); /* drop if full */
			rx_len = 0;
		}
	}
}

/* Suspended, the UART draws no current and its pins are disconnected, so they
 * cannot feed the unpowered GNSS module.
 */
static void uart_active(bool on)
{
	int err = pm_device_action_run(uart, on ? PM_DEVICE_ACTION_RESUME : PM_DEVICE_ACTION_SUSPEND);

	if (err && err != -EALREADY) {
		LOG_ERR("GNSS UART %s failed: %d", on ? "resume" : "suspend", err);
	}
}

void gnss_rail(bool on)
{
	gpio_pin_set_dt(&pwr, on);
	rail_on = on;
}

static void listen(bool on)
{
	if (on) {
		uart_active(true);
		k_msgq_purge(&nmea_q);
		uart_irq_rx_enable(uart);
	} else {
		uart_irq_rx_disable(uart);
		uart_active(false);
	}
}

/* The module sends every second while it is awake. */
static bool silent(void)
{
	char line[LINE_MAX];

	k_msgq_purge(&nmea_q);
	return k_msgq_get(&nmea_q, line, K_MSEC(2500)) != 0;
}

static void command(const char *body)
{
	char cmd[64];
	size_t n = nmea_build(cmd, sizeof(cmd), body);

	for (size_t i = 0; i < n; i++) {
		uart_poll_out(uart, cmd[i]);
	}
}

static bool enter_standby(void)
{
	for (int i = 0; i < 2; i++) {
		command("PCAS12,65535");
		k_msleep(1500); /* let the sentences of the current second pass */
		if (silent()) {
			return true;
		}
	}
	return false;
}

static void rail_off(void)
{
	if (motion_supply() == MOTION_ON_3V3_S) {
		motion_pause();
	}
	gnss_rail(false);
	sleep_state = "off";
}

int gnss_init(void)
{
	if (!device_is_ready(uart) || !gpio_is_ready_dt(&pwr)) {
		LOG_ERR("GNSS UART or power GPIO not ready");
		return -ENODEV;
	}
	gpio_pin_configure_dt(&pwr, GPIO_OUTPUT_INACTIVE);
	uart_irq_callback_user_data_set(uart, uart_cb, NULL);
	uart_active(false);
	return 0;
}

void gnss_power(bool on)
{
	if (on) {
		if (rail_on) {
			rail_off();
			k_msleep(300); /* let the rail discharge */
		}
		gnss_rail(true);
		sleep_state = "awake";
		track = (struct nmea_state){0};
		track_configured = false;
		listen(true);
		if (motion_supply() == MOTION_ON_3V3_S) {
			motion_resume();
		}
		return;
	}
	bool standby = motion_supply() == MOTION_ON_3V3_S && motion_active() && enter_standby();

	listen(false);
	if (standby) {
		sleep_state = "standby";
	} else {
		if (motion_supply() == MOTION_ON_3V3_S) {
			LOG_WRN("no GNSS standby: rail off, no motion detection until the next cycle");
		}
		rail_off();
	}
}

void gnss_check_standby(void)
{
	if (!rail_on) {
		return;
	}
	listen(true);
	if (silent()) {
		listen(false);
		return;
	}
	LOG_WRN("GNSS module woke up, sending it back to standby");
	gnss_power(false);
}

const char *gnss_sleep_state(void)
{
	return sleep_state;
}

#define CMD_SENTENCES "PCAS03,1,0,0,1,1,0,0,0,0,0,,,0,0"   /* GGA, GSV and RMC once per second */

static void to_result(const struct nmea_state *st, struct gnss_result *r)
{
	uint32_t hacc = st->hdop_x10 / 2; /* ~ HDOP x 5 m */

	r->fix.time = st->unix_time;
	r->fix.lat_e7 = st->lat_e7;
	r->fix.lon_e7 = st->lon_e7;
	r->fix.hacc_m = hacc < 3 ? 3 : (hacc > 255 ? 255 : hacc);
	r->sats = st->sats;
	r->valid = true;
}

bool gnss_track(struct gnss_result *res, uint32_t wait_ms)
{
	char line[LINE_MAX];

	if (k_msgq_get(&nmea_q, line, K_MSEC(wait_ms)) != 0) {
		return false;
	}
	if (!track_configured) {
		command(CMD_SENTENCES);
		track_configured = true;
	}
	if (!nmea_feed(&track, line) || strncmp(line + 3, "RMC", 3) != 0 || !track.rmc_valid) {
		return false;
	}
	time_base_unix = track.unix_time;
	time_base_uptime_ms = k_uptime_get();
	if (track.quality == 0) {
		return false;
	}
	*res = (struct gnss_result){.strong = nmea_strong_sats(&track)};
	to_result(&track, res);
	last = *res;
	return true;
}

bool gnss_acquire(struct gnss_result *res, uint32_t timeout_s)
{
	struct nmea_state st = {0};
	char line[LINE_MAX];
	int64_t start = k_uptime_get();
	int64_t deadline = start + (int64_t)timeout_s * 1000;
	int64_t first_fix_at = 0;
	bool configured = false;
	struct gnss_result best = {.valid = false};
	uint16_t best_hdop = 0xffff;

	while (k_uptime_get() < deadline && !radio_waiting()) { /* a command goes first */
		if (k_msgq_get(&nmea_q, line, K_MSEC(500)) != 0) {
			continue;
		}
		if (!configured) {
			command(CMD_SENTENCES); /* the module is up */
			configured = true;
		}
		if (!nmea_feed(&st, line) || strncmp(line + 3, "RMC", 3) != 0) {
			continue; /* evaluate once per second, after RMC (GGA comes first on L76K) */
		}
		if (st.rmc_valid) {
			time_base_unix = st.unix_time;
			time_base_uptime_ms = k_uptime_get();
		}
		if (!st.rmc_valid || st.quality == 0) {
			if (gp_give_up((k_uptime_get() - start) / 1000, st.gsv_seen, nmea_strong_sats(&st))) {
				break;
			}
			continue;
		}
		if (!first_fix_at) {
			first_fix_at = k_uptime_get();
		}
		if (st.hdop_x10 < best_hdop) {
			best_hdop = st.hdop_x10;
			to_result(&st, &best);
			best.ttff_s = (uint8_t)MIN((first_fix_at - start) / 1000, 254);
		}
		/* good enough, or give the receiver 5 s to settle after the first fix */
		if (best_hdop <= 20 || k_uptime_get() - first_fix_at >= 5000) {
			break;
		}
	}
	best.strong = nmea_strong_sats(&st);
	best.took_s = (uint8_t)MIN((k_uptime_get() - start) / 1000, 255);
	if (!best.valid) {
		best.ttff_s = 255;
	}
	attempt = best;
	if (best.valid) {
		last = best;
		*res = best;
		LOG_INF("fix %d.%07d %d.%07d hdop %u.%u sats %u ttff %u s, %u strong",
			best.fix.lat_e7 / 10000000, abs(best.fix.lat_e7 % 10000000),
			best.fix.lon_e7 / 10000000, abs(best.fix.lon_e7 % 10000000),
			best_hdop / 10, best_hdop % 10, best.sats, best.ttff_s,
			best.strong);
		return true;
	}
	LOG_WRN("no fix after %u of %u s, %u strong satellites%s", best.took_s, timeout_s, best.strong,
		st.gsv_seen ? "" : " (no GSV)");
	res->valid = false;
	res->ttff_s = 255;
	return false;
}

const struct gnss_result *gnss_last(void)
{
	return &last;
}

const struct gnss_result *gnss_attempt(void)
{
	return &attempt;
}

uint32_t gnss_unix_time(void)
{
	if (!time_base_unix) {
		return 0;
	}
	return time_base_unix + (uint32_t)((k_uptime_get() - time_base_uptime_ms) / 1000);
}
