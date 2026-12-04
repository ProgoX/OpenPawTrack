/* SPDX-License-Identifier: Apache-2.0 */
/* Minimal AES-128 block encryption (encrypt direction only, as CCM needs). */
#ifndef OPT_AES128_H
#define OPT_AES128_H

#include <stdint.h>

struct aes128_ctx {
	uint8_t rk[176]; /* 11 round keys */
};

void aes128_init(struct aes128_ctx *ctx, const uint8_t key[16]);
void aes128_encrypt(const struct aes128_ctx *ctx, const uint8_t in[16], uint8_t out[16]);

#endif
