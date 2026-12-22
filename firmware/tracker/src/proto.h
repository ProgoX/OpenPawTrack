/* SPDX-License-Identifier: Apache-2.0 */
/*
 * OpenPawTrack radio protocol v1 (docs/protocol.md): frame codec + AES-128-CCM.
 * Pure C, no Zephyr dependencies, so it is unit-tested on the host
 * against docs/test-vectors.json.
 */
#ifndef OPT_PROTO_H
#define OPT_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OPT_PROTO_VERSION   1
#define OPT_HEADER_LEN      9
#define OPT_MIC_LEN         4
#define OPT_MAX_FRAME_LEN   120
#define OPT_KEY_LEN         16
#define OPT_LATLON_UNKNOWN  0x7FFFFFFF
#define OPT_TEMP_UNKNOWN    0xFF
#define OPT_BACKLOG_MAX     6

enum opt_dir { OPT_UPLINK = 0, OPT_DOWNLINK = 1 };

enum opt_type {
	OPT_T_POSITION = 0x01,
	OPT_T_REST = 0x02,
	OPT_T_HEARTBEAT = 0x03,
	OPT_T_BACKLOG = 0x04,
	OPT_T_STATUS = 0x05,
	OPT_T_CMD_ACK = 0x06,
	OPT_T_ACK = 0x81,
	OPT_T_CMD = 0x82,
};

/* state byte (protocol.md §5.3) */
#define OPT_ST_ACK_REQ         (1u << 0)
#define OPT_ST_CHARGING        (1u << 1)
#define OPT_ST_MOVING          (1u << 2)
#define OPT_ST_SEARCH          (1u << 3)
#define OPT_ST_FIX_NEW         (1u << 4)
#define OPT_ST_BACKLOG_PENDING (1u << 5)
#define OPT_ST_TIME_VALID      (1u << 6)
#define OPT_ST_HOME            (1u << 7)

enum opt_cmd_id {
	OPT_CMD_SEARCH_START = 0x01,
	OPT_CMD_SEARCH_STOP = 0x02,
	OPT_CMD_SET_PARAM = 0x03,
	OPT_CMD_GET_STATUS = 0x04,
	OPT_CMD_REBOOT = 0x05,
	OPT_CMD_LED = 0x06,
};

struct opt_fix {
	uint32_t time;   /* Unix seconds UTC */
	int32_t lat_e7;
	int32_t lon_e7;
	uint8_t hacc_m;
};

/* encoding helpers */
uint8_t opt_encode_batt(int mv);
uint8_t opt_encode_temp(float c, bool valid);

/*
 * Seal a frame: header || CCM(plaintext) || MIC. Returns the frame length,
 * or -1 if it does not fit. `out` must hold OPT_MAX_FRAME_LEN bytes.
 */
int opt_seal(const uint8_t key[OPT_KEY_LEN], uint32_t device_id, uint32_t seq, enum opt_dir dir,
	     const uint8_t *plain, size_t plain_len, uint8_t *out);

/*
 * Authenticate and decrypt. On success returns the plaintext length (type byte
 * included) and fills the header fields; returns -1 on any error.
 */
int opt_open(const uint8_t key[OPT_KEY_LEN], const uint8_t *frame, size_t len,
	     uint32_t *device_id, uint32_t *seq, enum opt_dir *dir, uint8_t *plain_out);

/* Uplink message builders: write type + body into `p` (>= 110 bytes), return length. */
size_t opt_build_position(uint8_t *p, uint8_t state, int batt_mv, uint16_t activity,
			  const struct opt_fix *fix, uint8_t sats, uint8_t ttff_s, uint8_t temp);
size_t opt_build_rest(uint8_t *p, uint8_t state, int batt_mv, uint16_t activity, uint16_t rest_min,
		      uint8_t temp);
size_t opt_build_heartbeat(uint8_t *p, uint8_t state, int batt_mv, uint8_t charge, uint8_t temp,
			   uint8_t fw_major, uint8_t fw_minor);
size_t opt_build_backlog(uint8_t *p, uint8_t state, int batt_mv, const struct opt_fix *fixes, uint8_t n);
size_t opt_build_status(uint8_t *p, uint8_t state, int batt_mv, uint8_t temp, const uint16_t vals[8]);
size_t opt_build_cmd_ack(uint8_t *p, uint8_t state, int batt_mv, uint32_t cmd_seq, uint8_t result);

/* Ping slot offset within each period, in ms (protocol.md §7.2). */
uint32_t opt_ping_slot_offset_ms(uint32_t device_id, uint32_t period_s);

/* LoRa time on air in ms for SF9/125 kHz/CR4-5, explicit header, CRC on. */
uint32_t opt_airtime_ms(size_t payload_len, uint16_t preamble);

#endif
