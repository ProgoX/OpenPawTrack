/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include "nmea.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *sentence(const char *body)
{
	static char buf[128];
	unsigned cs = 0;

	for (const char *p = body; *p; p++) {
		cs ^= (unsigned char)*p;
	}
	snprintf(buf, sizeof(buf), "$%s*%02X\r\n", body, cs);
	return buf;
}

int main(void)
{
	struct nmea_state st = {0};
	char cmd[32];

	CHECK(nmea_build(cmd, sizeof(cmd), "PCAS12,65535") == strlen(sentence("PCAS12,65535")) &&
	      !strcmp(cmd, sentence("PCAS12,65535")), "build %s", cmd);
	CHECK(nmea_build(cmd, 10, "PCAS12,65535") == 0, "build too long");

	/* Munich, 2026-12-04 13:00:05 UTC */
	CHECK(nmea_feed(&st, sentence("GNRMC,130005.000,A,4808.2292,N,01134.5674,E,0.00,0.00,041226,,,A")), "rmc");
	CHECK(st.rmc_valid, "rmc valid");
	CHECK(st.unix_time == 1796389205u, "time %u", st.unix_time);
	CHECK(st.lat_e7 == 481371533, "lat %d", st.lat_e7);
	CHECK(st.lon_e7 == 115761233, "lon %d", st.lon_e7);

	CHECK(nmea_feed(&st, sentence("GNGGA,130005.000,4808.2292,N,01134.5674,E,1,09,1.2,520.1,M,47.6,M,,")), "gga");
	CHECK(st.quality == 1 && st.sats == 9 && st.hdop_x10 == 12, "gga fields q=%u s=%u h=%u", st.quality,
	      st.sats, st.hdop_x10);

	CHECK(nmea_feed(&st, sentence("GPRMC,000000.00,A,3352.1280,S,15112.5600,W,,,010130,,,A")), "rmc S/W");
	CHECK(st.lat_e7 == -338688000 && st.lon_e7 == -1512093333 && st.unix_time == 1893456000u, "south/west %d %d %u",
	      st.lat_e7, st.lon_e7, st.unix_time);

	nmea_feed(&st, sentence("GNRMC,130006.000,V,,,,,,,041226,,,N"));
	CHECK(!st.rmc_valid, "void rmc");
	nmea_feed(&st, sentence("GNGGA,130006.000,,,,,0,00,99.9,,,,,,"));
	CHECK(st.quality == 0 && st.hdop_x10 == 999, "no-fix gga h=%u", st.hdop_x10);

	CHECK(!nmea_feed(&st, "$GNRMC,130005.000,A,4808.2292,N,01134.5674,E,0.00,0.00,041226,,,A*00\r\n"),
	      "bad checksum accepted");
	CHECK(!nmea_feed(&st, "garbage"), "garbage accepted");

	/* satellites in view: 2 + 1 strong GPS, 1 strong BeiDou */
	CHECK(!st.gsv_seen && nmea_strong_sats(&st) == 0, "no GSV yet");
	nmea_feed(&st, sentence("GPGSV,2,1,05,01,40,083,46,02,17,308,24,12,07,344,,14,22,228,25"));
	CHECK(!st.gsv_seen, "group not complete");
	nmea_feed(&st, sentence("GPGSV,2,2,05,20,10,010,30,1")); /* with the signal ID of NMEA 4.1 */
	CHECK(st.gsv_seen && nmea_strong_sats(&st) == 3, "GPS strong %u", nmea_strong_sats(&st));
	nmea_feed(&st, sentence("BDGSV,1,1,04,01,40,083,33,02,17,308,,12,07,344,12,14,22,228,,0"));
	CHECK(nmea_strong_sats(&st) == 4, "GPS + BeiDou strong %u", nmea_strong_sats(&st));
	nmea_feed(&st, sentence("GPGSV,1,1,00"));
	CHECK(nmea_strong_sats(&st) == 1, "GPS lost, strong %u", nmea_strong_sats(&st));
	CHECK(nmea_days_from_civil(2000, 3, 1) == 11017, "civil");

	printf("%s (%d failures)\n", fails ? "FAILED" : "all NMEA tests passed", fails);
	return fails ? 1 : 0;
}
