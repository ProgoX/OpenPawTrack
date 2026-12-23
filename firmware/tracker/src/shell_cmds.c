/* SPDX-License-Identifier: Apache-2.0 */
/* USB console commands: opt id | key | status | motion | rest | energy | usb | search | send | gps | interval | txpower | reboot */
#include <stdlib.h>
#include <string.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>
#include "app.h"

static int cmd_id(const struct shell *sh, size_t argc, char **argv)
{
	shell_print(sh, "%08x", store_device_id());
	return 0;
}

static int cmd_key(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t k[16];

	if (strlen(argv[1]) != 32 || hex2bin(argv[1], 32, k, sizeof(k)) != sizeof(k)) {
		shell_error(sh, "key must be 32 hex characters (from the OpenPawTrack web UI)");
		return -EINVAL;
	}
	int err = store_set_key(k);

	memset(k, 0, sizeof(k));
	if (err) {
		shell_error(sh, "saving failed: %d", err);
		return err;
	}
	shell_print(sh, "key saved, frame counter reset. Sending a first position now.");
	app_trigger_send();
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	const struct app_status *st = app_status();
	const struct opt_params *p = store_params();
	const struct gnss_result *g = gnss_last();

	shell_print(sh, "firmware   %d.%d", FW_MAJOR, FW_MINOR);
	shell_print(sh, "device id  %08x", store_device_id());
	shell_print(sh, "key        %s", store_has_key() ? "set" : "MISSING (opt key <hex>)");
	shell_print(sh, "next seq   %u", store_peek_seq());
	shell_print(sh, "battery    %d mV", battery_mv());
	shell_print(sh, "interval   %u s, GPS timeout %u s, TX %d dBm", p->interval_s, p->gps_timeout_s,
		    p->tx_power_dbm);
	shell_print(sh, "uplinks    %u (last error %d), airtime last hour %u ms", st->uplinks, st->last_tx_err,
		    radio_airtime_last_hour_ms());
	shell_print(sh, "GPS        %u fixes, %u failed, %u skipped, last fix %s", st->fix_ok, st->fix_fail,
		    st->fix_skip, g->valid ? "yes" : "none");
	shell_print(sh, "UTC        %u", gnss_unix_time());
	float c;

	if (temperature_c(&c)) {
		shell_print(sh, "temp       %d C", (int)c);
	}
	if (app_search_left_s()) {
		shell_print(sh, "SEARCH     %u s left", app_search_left_s());
	}
	shell_print(sh, "power      %s", app_energy()->on_battery ? "battery" : "USB");
	shell_print(sh, "motion     %s, GNSS %s, %u REST frames",
		    motion_active() ? "watching" : "not watching", gnss_sleep_state(), st->rests);
	return 0;
}

static int cmd_energy(const struct shell *sh, size_t argc, char **argv)
{
	const struct energy *e = app_energy();
	uint16_t v[8];

	if (argc > 1) {
		if (strcmp(argv[1], "send")) {
			shell_error(sh, "opt energy [send]");
			return -EINVAL;
		}
		app_send_status();
		return 0;
	}
	en_values(e, k_uptime_get(), v);
	shell_print(sh, "%s: %u min on battery", e->on_battery ? "running" : "last run",
		    (uint32_t)(en_battery_ms(e, k_uptime_get()) / 60000));
	shell_print(sh, "GPS   %3u.%02u mAh (%u s, %u fixes, %u failed)", v[0] / 100, v[0] % 100,
		    (uint32_t)(e->gps_ms / 1000), v[6], v[7]);
	shell_print(sh, "TX    %3u.%02u mAh (%u ms)", v[1] / 100, v[1] % 100, (uint32_t)e->tx_ms);
	shell_print(sh, "RX    %3u.%02u mAh (listening for commands)", v[2] / 100, v[2] % 100);
	shell_print(sh, "base  %3u.%02u mAh (assumes %u uA)", v[4] / 100, v[4] % 100, EN_BASE_UA);
	return 0;
}

static int cmd_search(const struct shell *sh, size_t argc, char **argv)
{
	char *end;
	unsigned long v = strtoul(argv[1], &end, 10);

	if (*end || v > 65535) {
		shell_error(sh, "value must be 0..65535 (0 stops)");
		return -EINVAL;
	}
	app_search(v);
	return 0;
}

static int cmd_usb(const struct shell *sh, size_t argc, char **argv)
{
	bool ignore = !strcmp(argv[1], "ignore");

	if (!ignore && strcmp(argv[1], "auto")) {
		shell_error(sh, "opt usb auto|ignore");
		return -EINVAL;
	}
	app_ignore_usb(ignore);
	shell_print(sh, ignore ? "acting as on battery, until the next reboot" : "USB power means charging");
	return 0;
}

static int cmd_motion(const struct shell *sh, size_t argc, char **argv)
{
	static const char *const names[] = {"not found", "on 3V3_S", "always on"};
	uint32_t thr = *app_rest_threshold_s();

	shell_print(sh, "sensor     %s, %s", names[motion_supply()],
		    motion_active() ? "watching" : "not watching");
	shell_print(sh, "state      %s (rest after %u s)", motion_is_moving(thr) ? "moving" : "resting", thr);
	shell_print(sh, "activity   %u windows of 5 s, last motion %u min ago", motion_activity(),
		    motion_rest_min());

	uint8_t ctrl0 = 0, ctrl1 = 0;
	int e0 = motion_read_reg(0x1E, &ctrl0);
	int e1 = motion_read_reg(0x20, &ctrl1);

	shell_print(sh, "registers  CTRL_REG0 %s0x%02x (0x90 = pull-up off), CTRL_REG1 %s0x%02x",
		    e0 ? "error " : "", ctrl0, e1 ? "error " : "", ctrl1);
	return 0;
}

static int cmd_steps(const struct shell *sh, size_t argc, char **argv)
{
	ct_start();
	shell_print(sh, "after each rest report: 1 no listening, 2 also UART0 off, 3 back to normal");
	return 0;
}

static int cmd_poweroff(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t s = strtoul(argv[1], NULL, 10);

	if (s < 10 || s > 3600) {
		shell_error(sh, "opt poweroff <10..3600 s>");
		return -EINVAL;
	}
	ct_poweroff(s);
	shell_print(sh, "System OFF in %u s; wake up with the reset button", s);
	return 0;
}

static int cmd_listen(const struct shell *sh, size_t argc, char **argv)
{
	bool off = !strcmp(argv[1], "off");

	if (!off && strcmp(argv[1], "on")) {
		shell_error(sh, "opt listen on|off");
		return -EINVAL;
	}
	radio_test_no_listen(off);
	shell_print(sh, off ? "no command listening between cycles, until the next reboot"
			    : "listening for commands every 9 s");
	return 0;
}

static int cmd_gps(const struct shell *sh, size_t argc, char **argv)
{
	const struct gnss_result *g = gnss_attempt();

	if (g->took_s) {
		shell_print(sh, "last attempt: %s after %u s, %u strong satellites", g->valid ? "fix" : "no fix",
			    g->took_s, g->strong);
	}
	g = gnss_last();
	if (!g->valid) {
		shell_print(sh, "no fix yet");
		return 0;
	}
	shell_print(sh, "lat %d.%07d lon %d.%07d  ±%u m  sats %u  ttff %u s  time %u",
		    g->fix.lat_e7 / 10000000, abs(g->fix.lat_e7 % 10000000), g->fix.lon_e7 / 10000000,
		    abs(g->fix.lon_e7 % 10000000), g->fix.hacc_m, g->sats, g->ttff_s, g->fix.time);
	return 0;
}

static int cmd_send(const struct shell *sh, size_t argc, char **argv)
{
	app_trigger_send();
	shell_print(sh, "cycle started (GPS fix, then send)");
	return 0;
}

static int set_u32(const struct shell *sh, const char *arg, uint32_t min, uint32_t max, uint32_t *out)
{
	char *end;
	unsigned long v = strtoul(arg, &end, 10);

	if (*end || v < min || v > max) {
		shell_error(sh, "value must be %u..%u", min, max);
		return -EINVAL;
	}
	*out = (uint32_t)v;
	return store_save_params();
}

static int cmd_interval(const struct shell *sh, size_t argc, char **argv)
{
	return set_u32(sh, argv[1], 30, 86400, &store_params()->interval_s);
}

static int cmd_gpstimeout(const struct shell *sh, size_t argc, char **argv)
{
	return set_u32(sh, argv[1], 10, 300, &store_params()->gps_timeout_s);
}

static int cmd_txpower(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t v;
	int err = set_u32(sh, argv[1], 0, 22, &v);

	if (!err) {
		store_params()->tx_power_dbm = (int8_t)v;
		err = store_save_params();
	}
	return err;
}

static int cmd_rest(const struct shell *sh, size_t argc, char **argv)
{
	char *end;
	unsigned long v = strtoul(argv[1], &end, 10);

	if (*end || v < 30 || v > 86400) {
		shell_error(sh, "value must be 30..86400");
		return -EINVAL;
	}
	*app_rest_threshold_s() = v;
	shell_print(sh, "rest after %lu s, until the next reboot", v);
	return 0;
}

static int cmd_reboot(const struct shell *sh, size_t argc, char **argv)
{
	sys_reboot(SYS_REBOOT_COLD);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(opt_cmds,
	SHELL_CMD(id, NULL, "Show the device ID", cmd_id),
	SHELL_CMD_ARG(key, NULL, "Set the 128-bit key: opt key <32 hex chars>", cmd_key, 2, 0),
	SHELL_CMD(status, NULL, "Show status", cmd_status),
	SHELL_CMD_ARG(energy, NULL, "Show the energy accounting; 'send' transmits it", cmd_energy, 1, 1),
	SHELL_CMD_ARG(search, NULL, "Search mode for s seconds, 0 stops", cmd_search, 2, 0),
	SHELL_CMD_ARG(usb, NULL, "auto | ignore: act as on battery, for testing", cmd_usb, 2, 0),
	SHELL_CMD(motion, NULL, "Show the motion sensor", cmd_motion),
	SHELL_CMD(steps, NULL, "Sleep current test: one variant per rest window", cmd_steps),
	SHELL_CMD_ARG(poweroff, NULL, "Sleep current test: System OFF in s seconds", cmd_poweroff, 2, 0),
	SHELL_CMD_ARG(listen, NULL, "on | off: listening for commands, for current tests", cmd_listen, 2, 0),
	SHELL_CMD_ARG(rest, NULL, "Rest after s without motion, for testing (30..86400)", cmd_rest, 2, 0),
	SHELL_CMD(gps, NULL, "Show the last GPS fix", cmd_gps),
	SHELL_CMD(send, NULL, "Run a cycle now (GPS fix + send)", cmd_send),
	SHELL_CMD_ARG(interval, NULL, "Report interval in s (30..86400)", cmd_interval, 2, 0),
	SHELL_CMD_ARG(gpstimeout, NULL, "GPS timeout in s (10..300)", cmd_gpstimeout, 2, 0),
	SHELL_CMD_ARG(txpower, NULL, "TX power in dBm (0..22)", cmd_txpower, 2, 0),
	SHELL_CMD(reboot, NULL, "Reboot", cmd_reboot),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(opt, &opt_cmds, "OpenPawTrack commands", NULL);
