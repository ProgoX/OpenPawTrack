/* SPDX-License-Identifier: Apache-2.0 */
/* NMEA 0183 parser for RMC, GGA and GSV sentences (any talker: GP, GN, BD, GL). Pure C. */
#ifndef OPT_NMEA_H
#define OPT_NMEA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMEA_STRONG_SNR 25   /* dB-Hz; weaker satellites hardly help to get a fix */
#define NMEA_TALKERS    4

struct nmea_state {
	/* from RMC */
	bool rmc_valid;
	uint32_t unix_time;
	int32_t lat_e7;
	int32_t lon_e7;
	/* from GGA */
	uint8_t quality;   /* 0 = no fix */
	uint8_t sats;
	uint16_t hdop_x10;
	/* from GSV: satellites in view, one group of sentences per constellation */
	struct {
		char talker;       /* second letter: P, D/B, L, A; 0 = unused */
		uint8_t count;     /* in the group being received */
		uint8_t strong;    /* in the last complete group */
	} gsv[NMEA_TALKERS];
	bool gsv_seen;
	uint32_t sentences;
};

/* Feed one complete sentence (with or without CR/LF). Returns true if it was accepted. */
bool nmea_feed(struct nmea_state *st, const char *line);

/* Satellites received with at least NMEA_STRONG_SNR, over all constellations. */
uint8_t nmea_strong_sats(const struct nmea_state *st);

/* Build "$<body>*CS\r\n". Returns the length, or 0 if it does not fit. */
size_t nmea_build(char *out, size_t size, const char *body);

/* Days since 1970-01-01 for a civil date (proleptic Gregorian). */
int32_t nmea_days_from_civil(int y, unsigned m, unsigned d);

#endif
