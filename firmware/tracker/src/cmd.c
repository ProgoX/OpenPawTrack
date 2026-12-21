/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "cmd.h"
#include "proto.h"

static void fail(struct cmd_action *a, enum cmd_result r)
{
	if (a->result == CMD_OK) {
		a->result = r;
	}
}

bool cmd_parse(const uint8_t *p, size_t len, bool battery_ok, struct cmd_action *a)
{
	memset(a, 0, sizeof(*a));
	for (size_t i = 0; i < len;) {
		if (i + 2 > len || i + 2 + p[i + 1] > len) {
			return false;
		}
		uint8_t id = p[i], n = p[i + 1];
		const uint8_t *v = &p[i + 2];

		i += 2 + (size_t)n;
		switch (id) {
		case OPT_CMD_SEARCH_START:
			if (n != 3 || v[2] < CMD_SEARCH_MIN_INTERVAL_S || (v[0] | v[1]) == 0) {
				fail(a, CMD_INVALID);
			} else if (!battery_ok) {
				fail(a, CMD_REJ_BATTERY);
			} else {
				a->search_start = true;
				a->search_stop = false;
				a->search_s = (uint16_t)(v[0] | v[1] << 8);
				a->interval_s = v[2];
			}
			break;
		case OPT_CMD_SEARCH_STOP:
			if (n != 0) {
				fail(a, CMD_INVALID);
				break;
			}
			a->search_stop = true;
			a->search_start = false;
			break;
		case OPT_CMD_GET_STATUS:
			a->send_status = true;
			break;
		case OPT_CMD_LED:
			if (n != 3 || v[2] > 3) {
				fail(a, CMD_INVALID);
			} else if (!battery_ok && v[2] != 0) {
				fail(a, CMD_REJ_BATTERY);
			} else {
				a->led = true;
				a->led_s = (uint16_t)(v[0] | v[1] << 8);
				a->led_pattern = v[2];
			}
			break;
		default: /* SET_PARAM and REBOOT follow later */
			fail(a, CMD_UNKNOWN);
			break;
		}
	}
	return true;
}

enum cmd_seq cmd_check_seq(bool have_last, uint32_t last, uint32_t seq)
{
	if (!have_last || seq > last) {
		return CMD_SEQ_NEW;
	}
	return seq == last ? CMD_SEQ_REPEAT : CMD_SEQ_OLD;
}
