/* SPDX-License-Identifier: Apache-2.0 */
/* RAK12501 (Quectel L76K) on UART1: power control and NMEA position acquisition. */
#include <stdlib.h>
#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include "app.h"
#include "nmea.h"

LOG_MODULE_REGISTER(gnss, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)
#define LINE_MAX  100

static const struct device *const uart = DEVICE_DT_GET(DT_PHANDLE(USER_NODE, gnss_uart));
static const struct gpio_dt_spec pwr = GPIO_DT_SPEC_GET(USER_NODE, gnss_power_gpios);

K_MSGQ_DEFINE(nmea_q, LINE_MAX, 8, 1);

static char rx_line[LINE_MAX];
static size_t rx_len;
static struct gnss_result last;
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
		gpio_pin_set_dt(&pwr, 1);
		uart_active(true);
		k_msgq_purge(&nmea_q);
		uart_irq_rx_enable(uart);
	} else {
		uart_irq_rx_disable(uart);
		uart_active(false);
		gpio_pin_set_dt(&pwr, 0);
	}
}

bool gnss_acquire(struct gnss_result *res, uint32_t timeout_s)
{
	struct nmea_state st = {0};
	char line[LINE_MAX];
	int64_t start = k_uptime_get();
	int64_t deadline = start + (int64_t)timeout_s * 1000;
	int64_t first_fix_at = 0;
	struct gnss_result best = {.valid = false};
	uint16_t best_hdop = 0xffff;

	while (k_uptime_get() < deadline) {
		if (k_msgq_get(&nmea_q, line, K_MSEC(500)) != 0) {
			continue;
		}
		if (!nmea_feed(&st, line) || strncmp(line + 3, "RMC", 3) != 0) {
			continue; /* evaluate once per second, after RMC (GGA comes first on L76K) */
		}
		if (st.rmc_valid) {
			time_base_unix = st.unix_time;
			time_base_uptime_ms = k_uptime_get();
		}
		if (!st.rmc_valid || st.quality == 0) {
			continue;
		}
		if (!first_fix_at) {
			first_fix_at = k_uptime_get();
		}
		if (st.hdop_x10 < best_hdop) {
			best_hdop = st.hdop_x10;
			uint32_t hacc = st.hdop_x10 / 2; /* ~ HDOP x 5 m */

			best.fix.time = st.unix_time;
			best.fix.lat_e7 = st.lat_e7;
			best.fix.lon_e7 = st.lon_e7;
			best.fix.hacc_m = hacc < 3 ? 3 : (hacc > 255 ? 255 : hacc);
			best.sats = st.sats;
			best.ttff_s = (uint8_t)MIN((first_fix_at - start) / 1000, 254);
			best.valid = true;
		}
		/* good enough, or give the receiver 5 s to settle after the first fix */
		if (best_hdop <= 20 || k_uptime_get() - first_fix_at >= 5000) {
			break;
		}
	}
	if (best.valid) {
		last = best;
		*res = best;
		LOG_INF("fix %d.%07d %d.%07d hdop %u.%u sats %u ttff %u s",
			best.fix.lat_e7 / 10000000, abs(best.fix.lat_e7 % 10000000),
			best.fix.lon_e7 / 10000000, abs(best.fix.lon_e7 % 10000000),
			best_hdop / 10, best_hdop % 10, best.sats, best.ttff_s);
		return true;
	}
	LOG_WRN("no fix within %u s (%u NMEA sentences)", timeout_s, st.sentences);
	res->valid = false;
	res->ttff_s = 255;
	return false;
}

const struct gnss_result *gnss_last(void)
{
	return &last;
}

uint32_t gnss_unix_time(void)
{
	if (!time_base_unix) {
		return 0;
	}
	return time_base_unix + (uint32_t)((k_uptime_get() - time_base_uptime_ms) / 1000);
}
