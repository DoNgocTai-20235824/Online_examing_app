/* SHA-256 theo FIPS 180-4 và băm mật khẩu có salt */
#ifndef HASH_H
#define HASH_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_DIGEST_LEN 32
#define SHA256_HEX_LEN    65
#define SALT_LEN          16
#define PASSWORD_HASH_LEN (SALT_LEN * 2 + 1 + SHA256_HEX_LEN)   // "<salt>$<hash>"

void sha256(const uint8_t *data, size_t len, uint8_t out[SHA256_DIGEST_LEN]);
void sha256_hex(const char *text, char out_hex[SHA256_HEX_LEN]);

/* Sinh salt ngẫu nhiên nên hai lần băm cùng một mật khẩu cho kết quả khác nhau.
   @return 0; -1 nếu không lấy được số ngẫu nhiên */
int hash_password(const char *password, char out[PASSWORD_HASH_LEN]);

/* Nhận cả dạng cũ không có salt. @return 1 nếu khớp */
int verify_password(const char *password, const char *stored);

int password_hash_is_legacy(const char *stored);

#endif
