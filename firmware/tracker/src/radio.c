/* SPDX-License-Identifier: Apache-2.0 */
/*
 * SX1262: transmit with the parameters of protocol.md §2 and a 9 % duty-cycle
 * guard, and listen for commands (protocol.md §7.2).
 *
 * Between uplinks the radio sleeps and samples the channel on its own every
 * 9 s (RX duty cycle). The server sends commands with a preamble of about 10 s,
 * so one sample always hits it and no common clock is needed. In search mode
 * the receiver stays on, and the server answers right after an uplink.
 */
#include <string.h>
#include <zephyr/drivers/lora.h>
#include <zephyr/logging/log.h>
#include "app.h"

LOG_MODULE_REGISTER(radio, LOG_LEVEL_INF);

#define FREQ_HZ        869525000
#define DUTY_LIMIT_MS  (3600 * 1000 * 9 / 100)
#define DL_PREAMBLE    2500   /* symbols of 4.096 ms; must match the server (downlink.py) */

static const struct device *const lora = DEVICE_DT_GET(DT_ALIAS(lora0));

/* airtime per minute, for the last 60 minutes */
static uint32_t bucket_ms[60];
static uint32_t bucket_min;

static enum radio_listen listen_mode;
static enum radio_listen running;

K_MSGQ_DEFINE(dl_q, sizeof(struct radio_frame), 2, 4);

static void advance_buckets(void)
{
	uint32_t now = (uint32_t)(k_uptime_get() / 60000);

	for (int i = 0; bucket_min != now && i < 60; i++) {
		bucket_min = now - bucket_min > 60 ? now - 60 : bucket_min;
		bucket_min++;
		bucket_ms[bucket_min % 60] = 0;
	}
}

uint32_t radio_airtime_last_hour_ms(void)
{
	uint32_t sum = 0;

	advance_buckets();
	for (int i = 0; i < 60; i++) {
		sum += bucket_ms[i];
	}
	return sum;
}

static int configure(bool tx)
{
	struct lora_modem_config cfg = {
		.frequency = FREQ_HZ,
		.bandwidth = BW_125_KHZ,
		.datarate = SF_9,
		.coding_rate = CR_4_5,
		.preamble_len = tx ? 8 : DL_PREAMBLE,
		.tx_power = store_params()->tx_power_dbm,
		.sync_word = 0x12,          /* LoRa private sync word */
		.public_network = false,
		.iq_inverted = !tx,         /* uplink: normal IQ, downlink: inverted */
		.tx = tx,
	};

	return lora_config(lora, &cfg);
}

static void rx_cb(const struct device *dev, uint8_t *data, uint16_t size, int16_t rssi, int8_t snr,
		  void *user_data)
{
	struct radio_frame f = {.len = (uint8_t)size, .rssi = rssi};

	if (size > sizeof(f.data)) {
		return;
	}
	memcpy(f.data, data, size);
	if (k_msgq_put(&dl_q, &f, K_NO_WAIT) == 0) {
		app_on_downlink();
	}
}

static void stop_rx(void)
{
	if (running == RADIO_SAMPLING) {
		(void)lora_recv_duty_cycle_async(lora, K_NO_WAIT, K_NO_WAIT, NULL, NULL);
	} else if (running == RADIO_CONTINUOUS) {
		(void)lora_recv_async(lora, NULL, NULL);
	}
	running = RADIO_OFF;
}

static void start_rx(void)
{
	if (listen_mode == RADIO_OFF) {
		return;
	}
	int err = configure(false);

	if (!err && listen_mode == RADIO_SAMPLING) {
		err = lora_recv_duty_cycle_async(lora, K_MSEC(RADIO_SAMPLE_MS), K_MSEC(RADIO_SLEEP_MS),
						 rx_cb, NULL);
	} else if (!err) {
		err = lora_recv_async(lora, rx_cb, NULL);
	}
	if (err) {
		LOG_ERR("listening failed: %d", err);
		return;
	}
	running = listen_mode;
}

static bool test_no_listen;

void radio_test_no_listen(bool off)
{
	test_no_listen = off;
	radio_listen(off ? RADIO_OFF : RADIO_SAMPLING);
}

void radio_listen(enum radio_listen mode)
{
	if (test_no_listen && mode == RADIO_SAMPLING) {
		mode = RADIO_OFF;
	}
	if (mode == listen_mode && running == mode) {
		return;
	}
	stop_rx();
	listen_mode = mode;
	start_rx();
}

bool radio_get(struct radio_frame *f)
{
	return k_msgq_get(&dl_q, f, K_NO_WAIT) == 0;
}

bool radio_waiting(void)
{
	return k_msgq_num_used_get(&dl_q) > 0;
}

int radio_init(void)
{
	if (!device_is_ready(lora)) {
		LOG_ERR("LoRa radio not ready");
		return -ENODEV;
	}
	return configure(true);
}

int radio_send(const uint8_t *data, size_t len)
{
	uint32_t air = opt_airtime_ms(len, 8);

	if (radio_airtime_last_hour_ms() + air > DUTY_LIMIT_MS) {
		LOG_WRN("duty cycle limit reached, frame dropped");
		return -EBUSY;
	}
	stop_rx();
	int err = configure(true);

	if (!err) {
		err = lora_send(lora, (uint8_t *)data, len);
	}
	start_rx();
	if (err) {
		LOG_ERR("lora_send failed: %d", err);
		return err;
	}
	advance_buckets();
	bucket_ms[bucket_min % 60] += air;
	LOG_INF("sent %u bytes (%u ms airtime)", len, air);
	return 0;
}
