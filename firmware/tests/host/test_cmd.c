/* SPDX-License-Identifier: Apache-2.0 */
/* Command parser, also against the frames in docs/test-vectors.json. */
#include <stdio.h>
#include <string.h>
#include "cmd.h"
#include "proto.h"
#include "vectors.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static size_t unhex(const char *s, uint8_t *out)
{
	size_t n = strlen(s) / 2;

	for (size_t i = 0; i < n; i++) {
		unsigned v;

		sscanf(s + 2 * i, "%2x", &v);
		out[i] = (uint8_t)v;
	}
	return n;
}

/* decrypt a CMD frame of the test vectors and parse it */
static void from_vector(const char *name, struct cmd_action *a)
{
	uint8_t key[16], frame[128], plain[128];
	uint32_t id, seq;
	enum opt_dir dir;

	unhex(TV_KEY, key);
	for (size_t i = 0; i < sizeof(TV) / sizeof(TV[0]); i++) {
		if (!strcmp(TV[i].name, name)) {
			int n = opt_open(key, frame, unhex(TV[i].frame, frame), &id, &seq, &dir, plain);

			CHECK(n > 1 && id == TV_DEVICE_ID && dir == OPT_DOWNLINK && plain[0] == OPT_T_CMD);
			CHECK(cmd_parse(&plain[1], (size_t)n - 1, true, a));
			return;
		}
	}
	CHECK(!"vector not found");
}

int main(void)
{
	struct cmd_action a;

	(void)TV_PING_OFFSET_60;
	from_vector("cmd_search_stop", &a);
	CHECK(a.result == CMD_OK && a.search_stop && !a.search_start);
	from_vector("cmd_led", &a);
	CHECK(a.result == CMD_OK && a.led && a.led_s > 0);
	from_vector("cmd_set_param", &a);
	CHECK(a.result == CMD_UNKNOWN);

	const uint8_t start[] = {0x01, 3, 0x08, 0x07, 5};   /* 1800 s, every 5 s */

	CHECK(cmd_parse(start, sizeof(start), true, &a));
	CHECK(a.result == CMD_OK && a.search_start && a.search_s == 1800 && a.interval_s == 5);
	CHECK(cmd_parse(start, sizeof(start), false, &a));
	CHECK(a.result == CMD_REJ_BATTERY && !a.search_start);

	const uint8_t too_fast[] = {0x01, 3, 0x08, 0x07, 2};

	CHECK(cmd_parse(too_fast, sizeof(too_fast), true, &a) && a.result == CMD_INVALID && !a.search_start);

	/* unknown IDs are skipped, the rest still counts; stopping works with an empty battery */
	const uint8_t mixed[] = {0x7F, 2, 1, 2, 0x02, 0, 0x04, 0};

	CHECK(cmd_parse(mixed, sizeof(mixed), false, &a));
	CHECK(a.result == CMD_UNKNOWN && a.search_stop && a.send_status);

	/* truncated lists must not run past the end */
	CHECK(!cmd_parse(start, 1, true, &a));
	CHECK(!cmd_parse(start, 4, true, &a));

	CHECK(cmd_check_seq(false, 0, 0) == CMD_SEQ_NEW);
	CHECK(cmd_check_seq(true, 7, 8) == CMD_SEQ_NEW);
	CHECK(cmd_check_seq(true, 7, 7) == CMD_SEQ_REPEAT);
	CHECK(cmd_check_seq(true, 7, 6) == CMD_SEQ_OLD);

	printf(fails ? "%d FAILED\n" : "cmd: all tests passed\n", fails);
	return fails ? 1 : 0;
}
