/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "aes128.h"
#include "proto.h"

static void put_u16(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = v >> 8;
}

static void put_u32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++) {
		p[i] = (v >> (8 * i)) & 0xff;
	}
}

static uint32_t get_u32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint8_t opt_encode_batt(int mv)
{
	int v = (mv - 2500 + 5) / 10;

	if (mv < 2500) {
		return 0;
	}
	return v > 255 ? 255 : (uint8_t)v;
}

uint8_t opt_encode_temp(float c, bool valid)
{
	if (!valid) {
		return OPT_TEMP_UNKNOWN;
	}
	float v = (c + 40.0f) * 2.0f;

	if (v < 0.0f) {
		return 0;
	}
	if (v > 254.0f) {
		return 254;
	}
	return (uint8_t)(v + 0.5f);
}

/* ---- AES-128-CCM, RFC 3610, M = 4, L = 2, 13-byte nonce ------------------ */

static void make_nonce(uint8_t n[13], uint32_t device_id, uint32_t seq, enum opt_dir dir)
{
	put_u32(&n[0], device_id);
	put_u32(&n[4], seq);
	n[8] = (uint8_t)dir;
	memset(&n[9], 0, 4);
}

static void ccm_mac(const struct aes128_ctx *aes, const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
		    const uint8_t *msg, size_t msg_len, uint8_t tag[16])
{
	uint8_t b[16], x[16];
	size_t i, n;

	/* B0: flags = Adata(0x40) | ((M-2)/2)<<3 | (L-1) */
	b[0] = 0x40 | (((OPT_MIC_LEN - 2) / 2) << 3) | 0x01;
	memcpy(&b[1], nonce, 13);
	b[14] = (msg_len >> 8) & 0xff;
	b[15] = msg_len & 0xff;
	aes128_encrypt(aes, b, x);

	/* AAD with 2-byte length prefix, zero padded */
	memset(b, 0, 16);
	b[0] = (aad_len >> 8) & 0xff;
	b[1] = aad_len & 0xff;
	n = aad_len < 14 ? aad_len : 14;
	memcpy(&b[2], aad, n);
	for (i = 0; i < 16; i++) {
		x[i] ^= b[i];
	}
	aes128_encrypt(aes, x, x);
	for (size_t off = n; off < aad_len; off += 16) {
		size_t k = aad_len - off < 16 ? aad_len - off : 16;

		for (i = 0; i < k; i++) {
			x[i] ^= aad[off + i];
		}
		aes128_encrypt(aes, x, x);
	}

	for (size_t off = 0; off < msg_len; off += 16) {
		size_t k = msg_len - off < 16 ? msg_len - off : 16;

		for (i = 0; i < k; i++) {
			x[i] ^= msg[off + i];
		}
		aes128_encrypt(aes, x, x);
	}
	memcpy(tag, x, 16);
}

static void ccm_ctr(const struct aes128_ctx *aes, const uint8_t nonce[13], uint16_t counter, uint8_t s[16])
{
	uint8_t a[16];

	a[0] = 0x01; /* L - 1 */
	memcpy(&a[1], nonce, 13);
	a[14] = counter >> 8;
	a[15] = counter & 0xff;
	aes128_encrypt(aes, a, s);
}

static void ccm_crypt(const struct aes128_ctx *aes, const uint8_t nonce[13], const uint8_t *in, uint8_t *out,
		      size_t len)
{
	uint8_t s[16];

	for (size_t off = 0; off < len; off += 16) {
		size_t k = len - off < 16 ? len - off : 16;

		ccm_ctr(aes, nonce, (uint16_t)(off / 16 + 1), s);
		for (size_t i = 0; i < k; i++) {
			out[off + i] = in[off + i] ^ s[i];
		}
	}
}

int opt_seal(const uint8_t key[OPT_KEY_LEN], uint32_t device_id, uint32_t seq, enum opt_dir dir,
	     const uint8_t *plain, size_t plain_len, uint8_t *out)
{
	struct aes128_ctx aes;
	uint8_t nonce[13], tag[16], s0[16];

	if (plain_len == 0 || OPT_HEADER_LEN + plain_len + OPT_MIC_LEN > OPT_MAX_FRAME_LEN) {
		return -1;
	}
	out[0] = (OPT_PROTO_VERSION << 5) | ((dir & 1) << 4);
	put_u32(&out[1], device_id);
	put_u32(&out[5], seq);

	aes128_init(&aes, key);
	make_nonce(nonce, device_id, seq, dir);
	ccm_mac(&aes, nonce, out, OPT_HEADER_LEN, plain, plain_len, tag);
	ccm_crypt(&aes, nonce, plain, &out[OPT_HEADER_LEN], plain_len);
	ccm_ctr(&aes, nonce, 0, s0);
	for (int i = 0; i < OPT_MIC_LEN; i++) {
		out[OPT_HEADER_LEN + plain_len + i] = tag[i] ^ s0[i];
	}
	memset(&aes, 0, sizeof(aes));
	return (int)(OPT_HEADER_LEN + plain_len + OPT_MIC_LEN);
}

int opt_open(const uint8_t key[OPT_KEY_LEN], const uint8_t *frame, size_t len,
	     uint32_t *device_id, uint32_t *seq, enum opt_dir *dir, uint8_t *plain_out)
{
	struct aes128_ctx aes;
	uint8_t nonce[13], tag[16], s0[16], diff = 0;
	size_t plain_len;

	if (len < OPT_HEADER_LEN + 1 + OPT_MIC_LEN || len > OPT_MAX_FRAME_LEN) {
		return -1;
	}
	if ((frame[0] >> 5) != OPT_PROTO_VERSION || (frame[0] & 0x03) != 0) {
		return -1;
	}
	*dir = (enum opt_dir)((frame[0] >> 4) & 1);
	*device_id = get_u32(&frame[1]);
	*seq = get_u32(&frame[5]);
	plain_len = len - OPT_HEADER_LEN - OPT_MIC_LEN;

	aes128_init(&aes, key);
	make_nonce(nonce, *device_id, *seq, *dir);
	ccm_crypt(&aes, nonce, &frame[OPT_HEADER_LEN], plain_out, plain_len);
	ccm_mac(&aes, nonce, frame, OPT_HEADER_LEN, plain_out, plain_len, tag);
	ccm_ctr(&aes, nonce, 0, s0);
	for (int i = 0; i < OPT_MIC_LEN; i++) {
		diff |= (uint8_t)(frame[OPT_HEADER_LEN + plain_len + i] ^ tag[i] ^ s0[i]);
	}
	memset(&aes, 0, sizeof(aes));
	if (diff != 0) {
		memset(plain_out, 0, plain_len);
		return -1;
	}
	return (int)plain_len;
}

/* ---- message builders --------------------------------------------------- */

static size_t put_fix(uint8_t *p, const struct opt_fix *f)
{
	put_u32(&p[0], f->time);
	put_u32(&p[4], (uint32_t)f->lat_e7);
	put_u32(&p[8], (uint32_t)f->lon_e7);
	p[12] = f->hacc_m;
	return 13;
}

size_t opt_build_position(uint8_t *p, uint8_t state, int batt_mv, uint16_t activity,
			  const struct opt_fix *fix, uint8_t sats, uint8_t ttff_s, uint8_t temp)
{
	p[0] = OPT_T_POSITION;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	put_u16(&p[3], activity);
	put_fix(&p[5], fix);
	p[18] = sats;
	p[19] = ttff_s;
	p[20] = temp;
	return 21;
}

size_t opt_build_rest(uint8_t *p, uint8_t state, int batt_mv, uint16_t activity, uint16_t rest_min,
		      uint8_t temp)
{
	p[0] = OPT_T_REST;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	put_u16(&p[3], activity);
	put_u16(&p[5], rest_min);
	p[7] = temp;
	return 8;
}

size_t opt_build_heartbeat(uint8_t *p, uint8_t state, int batt_mv, uint8_t charge, uint8_t temp,
			   uint8_t fw_major, uint8_t fw_minor)
{
	p[0] = OPT_T_HEARTBEAT;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	p[3] = charge;
	p[4] = temp;
	p[5] = fw_major;
	p[6] = fw_minor;
	return 7;
}

size_t opt_build_backlog(uint8_t *p, uint8_t state, int batt_mv, const struct opt_fix *fixes, uint8_t n)
{
	size_t off = 4;

	if (n < 1 || n > OPT_BACKLOG_MAX) {
		return 0;
	}
	p[0] = OPT_T_BACKLOG;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	p[3] = n;
	for (uint8_t i = 0; i < n; i++) {
		off += put_fix(&p[off], &fixes[i]);
	}
	return off;
}

size_t opt_build_status(uint8_t *p, uint8_t state, int batt_mv, uint8_t temp, const uint16_t vals[8])
{
	p[0] = OPT_T_STATUS;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	p[3] = temp;
	for (int i = 0; i < 8; i++) {
		put_u16(&p[4 + 2 * i], vals[i]);
	}
	return 20;
}

size_t opt_build_cmd_ack(uint8_t *p, uint8_t state, int batt_mv, uint32_t cmd_seq, uint8_t result)
{
	p[0] = OPT_T_CMD_ACK;
	p[1] = state;
	p[2] = opt_encode_batt(batt_mv);
	put_u32(&p[3], cmd_seq);
	p[7] = result;
	return 8;
}

uint32_t opt_ping_slot_offset_ms(uint32_t device_id, uint32_t period_s)
{
	uint32_t h = device_id * 2654435761u; /* wraps mod 2^32 by design */

	return 1000 + h % (period_s * 1000 - 2000);
}

uint32_t opt_airtime_ms(size_t payload_len, uint16_t preamble)
{
	/* SF9, BW 125 kHz, CR 4/5, explicit header, CRC on, no LDRO: Tsym = 4.096 ms */
	const int sf = 9;
	int num = 8 * (int)payload_len - 4 * sf + 28 + 16;
	int den = 4 * sf;
	int n = 8 + ((num > 0) ? ((num + den - 1) / den) * 5 : 0);
	/* (preamble + 4.25 + n) * 4.096 ms */
	return (uint32_t)(((preamble * 4 + 17 + n * 4) * 4096 + 3999) / 4000);
}
