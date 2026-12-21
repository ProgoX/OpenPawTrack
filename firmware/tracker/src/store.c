/* SPDX-License-Identifier: Apache-2.0 */
/* Persistent key, frame counter (protocol.md §4.3) and parameters via Zephyr settings. */
#include <string.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include "app.h"

LOG_MODULE_REGISTER(store, LOG_LEVEL_INF);

#define SEQ_PERSIST_STEP 64

static uint8_t key[16];
static bool have_key;
static uint32_t seq_persisted;   /* value stored in flash */
static bool have_seq;
static uint32_t seq_next;
static uint32_t dl_seq;          /* last accepted downlink */
static bool have_dl;
static struct opt_params params = {
	.interval_s = 600,
	.gps_timeout_s = 45,
	.tx_power_dbm = 14,
};

static int set_cb(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	if (!strcmp(name, "key") && len == sizeof(key)) {
		have_key = read_cb(cb_arg, key, sizeof(key)) == sizeof(key);
	} else if (!strcmp(name, "seq") && len == sizeof(seq_persisted)) {
		have_seq = read_cb(cb_arg, &seq_persisted, sizeof(seq_persisted)) == sizeof(seq_persisted);
	} else if (!strcmp(name, "dl") && len == sizeof(dl_seq)) {
		have_dl = read_cb(cb_arg, &dl_seq, sizeof(dl_seq)) == sizeof(dl_seq);
	} else if (!strcmp(name, "params") && len == sizeof(params)) {
		read_cb(cb_arg, &params, sizeof(params));
	}
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(opt, "opt", NULL, set_cb, NULL, NULL);

static int persist_seq(uint32_t v)
{
	seq_persisted = v;
	return settings_save_one("opt/seq", &seq_persisted, sizeof(seq_persisted));
}

int store_init(void)
{
	int err = settings_subsys_init();

	if (!err) {
		err = settings_load();
	}
	if (err) {
		LOG_ERR("settings: %d", err);
		return err;
	}
	/* never reuse a counter value: resume above anything used before the reboot */
	seq_next = have_seq ? seq_persisted + SEQ_PERSIST_STEP : 0;
	persist_seq(seq_next);
	LOG_INF("device %08x, key %s, next seq %u", store_device_id(), have_key ? "set" : "MISSING", seq_next);
	return 0;
}

bool store_has_key(void)
{
	return have_key;
}

const uint8_t *store_key(void)
{
	return key;
}

int store_set_key(const uint8_t new_key[16])
{
	memcpy(key, new_key, sizeof(key));
	have_key = true;
	seq_next = 0;   /* new key: counters restart (protocol.md §4.4) */
	have_dl = false;
	(void)settings_delete("opt/dl");
	int err = settings_save_one("opt/key", key, sizeof(key));

	return err ? err : persist_seq(0);
}

bool store_last_downlink(uint32_t *seq)
{
	*seq = dl_seq;
	return have_dl;
}

int store_set_downlink(uint32_t seq)
{
	dl_seq = seq;
	have_dl = true;
	return settings_save_one("opt/dl", &dl_seq, sizeof(dl_seq));
}

uint32_t store_next_seq(void)
{
	uint32_t s = seq_next++;

	if (seq_next - seq_persisted >= SEQ_PERSIST_STEP) {
		persist_seq(seq_next);
	}
	return s;
}

uint32_t store_peek_seq(void)
{
	return seq_next;
}

struct opt_params *store_params(void)
{
	return &params;
}

int store_save_params(void)
{
	return settings_save_one("opt/params", &params, sizeof(params));
}

uint32_t store_device_id(void)
{
	uint8_t id[8] = {0};
	ssize_t n = hwinfo_get_device_id(id, sizeof(id));

	if (n < 4) {
		return 0;
	}
	/* hwinfo returns FICR.DEVICEID big-endian; the protocol uses its low 32 bits */
	return ((uint32_t)id[n - 4] << 24) | (id[n - 3] << 16) | (id[n - 2] << 8) | id[n - 1];
}
