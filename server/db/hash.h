/* SHA-256 theo FIPS 180-4 */
#ifndef HASH_H
#define HASH_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_DIGEST_LEN 32
#define SHA256_HEX_LEN    65   // Gồm cả ký tự kết thúc

void sha256(const uint8_t *data, size_t len, uint8_t out[SHA256_DIGEST_LEN]);
void hash_password(const char *password, char out_hex[SHA256_HEX_LEN]);

/* @return 1 nếu khớp */
int verify_password(const char *password, const char *stored_hex);

#endif
