/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include "nmea.h"

static int hexval(char c)
{
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	return -1;
}

/* split fields in place; returns count */
static int split(char *s, char **f, int max)
{
	int n = 0;

	f[n++] = s;
	for (; *s && n < max; s++) {
		if (*s == ',') {
			*s = 0;
			f[n++] = s + 1;
		}
	}
	return n;
}

static int num(const char *s, int len)
{
	int v = 0;

	for (int i = 0; i < len; i++) {
		if (s[i] < '0' || s[i] > '9') {
			return -1;
		}
		v = v * 10 + (s[i] - '0');
	}
	return v;
}

/* "ddmm.mmmm" / "dddmm.mmmm" -> degrees * 1e7 */
static bool parse_coord(const char *s, int deg_digits, char hemi, int32_t *out)
{
	const char *dot = strchr(s, '.');
	int deg = num(s, deg_digits);
	int64_t min_e7;

	if (!dot || dot - s != deg_digits + 2 || deg < 0) {
		return false;
	}
	int mins = num(s + deg_digits, 2);

	if (mins < 0) {
		return false;
	}
	/* fraction of minutes, up to 7 digits */
	int64_t frac = 0, scale = 10000000;
	int digits = 0;

	for (const char *p = dot + 1; *p && digits < 7; p++, digits++) {
		if (*p < '0' || *p > '9') {
			return false;
		}
		frac = frac * 10 + (*p - '0');
		scale /= 10;
	}
	min_e7 = (int64_t)mins * 10000000 + frac * scale;
	int64_t v = (int64_t)deg * 10000000 + min_e7 / 60;

	if (hemi == 'S' || hemi == 'W') {
		v = -v;
	} else if (hemi != 'N' && hemi != 'E') {
		return false;
	}
	*out = (int32_t)v;
	return true;
}

int32_t nmea_days_from_civil(int y, unsigned m, unsigned d)
{
	y -= m <= 2;
	const int era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);
	const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

	return era * 146097 + (int32_t)doe - 719468;
}

/* 1 number of sentences, 2 this one, 3 satellites in view, then PRN, elevation, azimuth, SNR each */
static void feed_gsv(struct nmea_state *st, char talker, char **f, int n)
{
	int total = num(f[1], (int)strlen(f[1])), msg = num(f[2], (int)strlen(f[2]));
	int slot = -1;

	for (int i = 0; i < NMEA_TALKERS && slot < 0; i++) {
		if (st->gsv[i].talker == talker || !st->gsv[i].talker) {
			slot = i;
		}
	}
	if (slot < 0 || total < 1 || msg < 1 || msg > total) {
		return;
	}
	st->gsv[slot].talker = talker;
	if (msg == 1) {
		st->gsv[slot].count = 0;
	}
	for (int i = 7; i < n && i <= 19; i += 4) {
		if (f[i][0] && num(f[i], (int)strlen(f[i])) >= NMEA_STRONG_SNR) {
			st->gsv[slot].count++;
		}
	}
	if (msg == total) {
		st->gsv[slot].strong = st->gsv[slot].count;
		st->gsv_seen = true;
	}
}

uint8_t nmea_strong_sats(const struct nmea_state *st)
{
	unsigned sum = 0;

	for (int i = 0; i < NMEA_TALKERS; i++) {
		sum += st->gsv[i].strong;
	}
	return sum > 255 ? 255 : (uint8_t)sum;
}

bool nmea_feed(struct nmea_state *st, const char *line)
{
	char buf[100], *f[24];
	size_t len = strlen(line);

	while (len && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
		len--;
	}
	if (len < 10 || len >= sizeof(buf) || line[0] != '$' || line[len - 3] != '*') {
		return false;
	}
	uint8_t cs = 0;

	for (size_t i = 1; i < len - 3; i++) {
		cs ^= (uint8_t)line[i];
	}
	int h1 = hexval(line[len - 2]), h0 = hexval(line[len - 1]);

	if (h1 < 0 || h0 < 0 || cs != (uint8_t)(h1 * 16 + h0)) {
		return false;
	}
	memcpy(buf, line + 1, len - 4);
	buf[len - 4] = 0;
	int n = split(buf, f, 24);

	if (strlen(f[0]) != 5) {
		return false;
	}
	const char *type = f[0] + 2;

	if (!strcmp(type, "RMC") && n >= 10) {
		/* 1 time, 2 status, 3 lat, 4 N/S, 5 lon, 6 E/W, 7 speed, 8 course, 9 date */
		st->sentences++;
		st->rmc_valid = false;
		if (f[2][0] != 'A' || strlen(f[1]) < 6 || strlen(f[9]) != 6) {
			return true;
		}
		int hh = num(f[1], 2), mi = num(f[1] + 2, 2), ss = num(f[1] + 4, 2);
		int dd = num(f[9], 2), mo = num(f[9] + 2, 2), yy = num(f[9] + 4, 2);
		int32_t lat, lon;

		if (hh < 0 || mi < 0 || ss < 0 || dd < 1 || mo < 1 || mo > 12 || yy < 0) {
			return true;
		}
		if (!parse_coord(f[3], 2, f[4][0], &lat) || !parse_coord(f[5], 3, f[6][0], &lon)) {
			return true;
		}
		st->unix_time = (uint32_t)nmea_days_from_civil(2000 + yy, mo, dd) * 86400u +
				(uint32_t)(hh * 3600 + mi * 60 + ss);
		st->lat_e7 = lat;
		st->lon_e7 = lon;
		st->rmc_valid = true;
		return true;
	}
	if (!strcmp(type, "GGA") && n >= 9) {
		/* 6 quality, 7 sats, 8 hdop */
		st->sentences++;
		st->quality = (uint8_t)(f[6][0] >= '0' && f[6][0] <= '9' ? f[6][0] - '0' : 0);
		int s = num(f[7], (int)strlen(f[7]));

		st->sats = s < 0 ? 0 : (uint8_t)s;
		const char *dot = strchr(f[8], '.');
		int ip = num(f[8], dot ? (int)(dot - f[8]) : (int)strlen(f[8]));
		int fp = dot && dot[1] >= '0' && dot[1] <= '9' ? dot[1] - '0' : 0;

		st->hdop_x10 = ip < 0 ? 999 : (uint16_t)(ip * 10 + fp);
		return true;
	}
	if (!strcmp(type, "GSV") && n >= 4) {
		st->sentences++;
		feed_gsv(st, f[0][1], f, n);
		return true;
	}
	return false;
}

size_t nmea_build(char *out, size_t size, const char *body)
{
	uint8_t cs = 0;

	for (const char *p = body; *p; p++) {
		cs ^= (uint8_t)*p;
	}
	int n = snprintf(out, size, "$%s*%02X\r\n", body, cs);

	return n > 0 && (size_t)n < size ? (size_t)n : 0;
}
