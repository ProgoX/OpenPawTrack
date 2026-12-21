/* SPDX-License-Identifier: Apache-2.0 */
/* NMEA 0183 parser for RMC and GGA sentences (any talker: GP, GN, BD, GL). Pure C. */
#ifndef OPT_NMEA_H
#define OPT_NMEA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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
	uint32_t sentences;
};

/* Feed one complete sentence (with or without CR/LF). Returns true if it was accepted. */
bool nmea_feed(struct nmea_state *st, const char *line);

/* Build "$<body>*CS\r\n". Returns the length, or 0 if it does not fit. */
size_t nmea_build(char *out, size_t size, const char *body);

/* Days since 1970-01-01 for a civil date (proleptic Gregorian). */
int32_t nmea_days_from_civil(int y, unsigned m, unsigned d);

#endif
