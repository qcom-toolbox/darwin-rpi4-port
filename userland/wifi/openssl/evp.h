/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * pie-wifi takes one function from OpenSSL, which XNU does not have: PBKDF2 with HMAC-SHA1, which makes a WPA2 key
 * out of a passphrase. This is XNU's own, in libSystem (CommonCrypto). Same meaning, same result: 1 = done.
 */
#include <stddef.h>
#include <stdint.h>
int CCKeyDerivationPBKDF(uint32_t algorithm, const char *password, size_t passwordLen, const uint8_t *salt,
    size_t saltLen, uint32_t prf, unsigned rounds, uint8_t *derivedKey, size_t derivedKeyLen);

static inline int
PKCS5_PBKDF2_HMAC_SHA1(const char *pass, int passlen, const unsigned char *salt, int saltlen, int iter, int keylen,
    unsigned char *out)
{
	return CCKeyDerivationPBKDF(2 /* kCCPBKDF2 */, pass, (size_t)passlen, salt, (size_t)saltlen,
	    1 /* kCCPRFHmacAlgSHA1 */, (unsigned)iter, out, (size_t)keylen) == 0;
}
