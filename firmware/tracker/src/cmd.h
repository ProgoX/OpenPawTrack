/* SPDX-License-Identifier: Apache-2.0 */
/* Commands from the server (protocol.md §6.3). Pure C, no Zephyr. */
#ifndef OPT_CMD_H
#define OPT_CMD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CMD_SEARCH_MIN_INTERVAL_S 3

enum cmd_result { CMD_OK = 0, CMD_UNKNOWN = 1, CMD_REJ_BATTERY = 2, CMD_INVALID = 3 };

struct cmd_action {
	enum cmd_result result;   /* the first one that is not OK, or OK */
	bool search_start;
	uint16_t search_s;
	uint8_t interval_s;
	bool search_stop;
	bool send_status;
	bool led;
	uint16_t led_s;
	uint8_t led_pattern;      /* 0 off, 1 slow, 2 fast, 3 steady */
};

/* Parse id | len | value ... Returns false if the list is truncated; then nothing may be executed. */
bool cmd_parse(const uint8_t *tlv, size_t len, bool battery_ok, struct cmd_action *a);

/* Downlink replay protection (protocol.md §4.3, §7.3) */
enum cmd_seq { CMD_SEQ_NEW, CMD_SEQ_REPEAT, CMD_SEQ_OLD };
enum cmd_seq cmd_check_seq(bool have_last, uint32_t last, uint32_t seq);

#endif
