/* SPDX-License-Identifier: Apache-2.0 */
/* SX1262 transmit with the parameters of protocol.md §2 and a 9 % duty-cycle guard. */
#include <zephyr/drivers/lora.h>
#include <zephyr/logging/log.h>
#include "app.h"

LOG_MODULE_REGISTER(radio, LOG_LEVEL_INF);

#define FREQ_HZ        869525000
#define DUTY_LIMIT_MS  (3600 * 1000 * 9 / 100)
#define HIST           64

static const struct device *const lora = DEVICE_DT_GET(DT_ALIAS(lora0));

static struct {
	int64_t at_ms;
	uint32_t airtime_ms;
} hist[HIST];
static int hist_pos;

uint32_t radio_airtime_last_hour_ms(void)
{
	int64_t now = k_uptime_get();
	uint32_t sum = 0;

	for (int i = 0; i < HIST; i++) {
		if (hist[i].at_ms && now - hist[i].at_ms < 3600 * 1000) {
			sum += hist[i].airtime_ms;
		}
	}
	return sum;
}

static int configure(void)
{
	struct lora_modem_config cfg = {
		.frequency = FREQ_HZ,
		.bandwidth = BW_125_KHZ,
		.datarate = SF_9,
		.coding_rate = CR_4_5,
		.preamble_len = 8,
		.tx_power = store_params()->tx_power_dbm,
		.sync_word = 0x12,          /* LoRa private sync word */
		.public_network = false,
		.iq_inverted = false,       /* uplink: normal IQ */
		.tx = true,
	};

	return lora_config(lora, &cfg);
}

int radio_init(void)
{
	if (!device_is_ready(lora)) {
		LOG_ERR("LoRa radio not ready");
		return -ENODEV;
	}
	return configure();
}

int radio_send(const uint8_t *data, size_t len)
{
	uint32_t air = opt_airtime_ms(len, 8);

	if (radio_airtime_last_hour_ms() + air > DUTY_LIMIT_MS) {
		LOG_WRN("duty cycle limit reached, frame dropped");
		return -EBUSY;
	}
	int err = configure();

	if (!err) {
		err = lora_send(lora, (uint8_t *)data, len);
	}
	if (err) {
		LOG_ERR("lora_send failed: %d", err);
		return err;
	}
	hist[hist_pos].at_ms = k_uptime_get();
	hist[hist_pos].airtime_ms = air;
	hist_pos = (hist_pos + 1) % HIST;
	LOG_INF("sent %u bytes (%u ms airtime)", len, air);
	return 0;
}
