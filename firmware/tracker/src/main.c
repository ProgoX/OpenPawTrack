/* SPDX-License-Identifier: Apache-2.0 */
/*
 * OpenPawTrack tracker firmware, milestone M2 (in progress):
 * every interval: GPS fix -> encrypted POSITION frame -> LoRa.
 * Between cycles, USB (without a cable), the GNSS UART and the radio are off.
 * Accelerometer, rest detection and adaptive GPS follow.
 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "app.h"

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define USER_NODE         DT_PATH(zephyr_user)
#define FIRST_FIX_TIMEOUT 120   /* s, cold start */

static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(USER_NODE, led_green_gpios);
static const struct gpio_dt_spec led_blue = GPIO_DT_SPEC_GET(USER_NODE, led_blue_gpios);

static K_SEM_DEFINE(wake, 0, 1);
static struct app_status status = {.last_tx_err = 0};

void app_trigger_send(void)
{
	k_sem_give(&wake);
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

static void cycle(void)
{
	struct gnss_result g;
	uint8_t plain[32], frame[OPT_MAX_FRAME_LEN];
	uint8_t state = OPT_ST_MOVING; /* no accelerometer yet (M2): always "moving" */
	bool ever = gnss_last()->valid;

	gpio_pin_set_dt(&led_blue, 1);
	gnss_power(true);
	bool ok = gnss_acquire(&g, ever ? store_params()->gps_timeout_s : FIRST_FIX_TIMEOUT);

	gnss_power(false);
	gpio_pin_set_dt(&led_blue, 0);

	if (ok) {
		status.fix_ok++;
		state |= OPT_ST_FIX_NEW;
	} else {
		status.fix_fail++;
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

	size_t n = opt_build_position(plain, state, battery_mv(), 0, &g.fix, g.sats, g.ttff_s);
	uint32_t seq = store_next_seq();
	int len = opt_seal(store_key(), store_device_id(), seq, OPT_UPLINK, plain, n, frame);

	status.last_tx_err = len > 0 ? radio_send(frame, len) : -EINVAL;
	if (!status.last_tx_err) {
		status.uplinks++;
		status.last_tx_uptime_ms = k_uptime_get();
		flash(&led_green, 80);
	}
	LOG_INF("POSITION seq %u %s, tx %d", seq, ok ? "with fix" : "without fix", status.last_tx_err);
}

int main(void)
{
	gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_blue, GPIO_OUTPUT_INACTIVE);

	LOG_INF("OpenPawTrack tracker %d.%d", FW_MAJOR, FW_MINOR);
	(void)usb_power_init();
	if (store_init() || gnss_init() || radio_init() || battery_init()) {
		LOG_ERR("init failed, check the hardware (GNSS in slot A?)");
	}

	for (;;) {
		if (!store_has_key()) {
			LOG_WRN("no key: register device %08x in the web UI, then: opt key <hex>",
				store_device_id());
			flash(&led_blue, 50);
			k_sem_take(&wake, K_SECONDS(30));
			continue;
		}
		cycle();
		k_sem_take(&wake, K_SECONDS(store_params()->interval_s));
	}
	return 0;
}
