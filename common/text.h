#ifndef TEXT_H
#define TEXT_H

#include <stddef.h>

#define USERNAME_MIN_LEN  3
#define USERNAME_MAX_LEN  31
#define PASSWORD_MAX_LEN  64
#define ROOM_NAME_MAX     63

/* Chỉ nhận chuỗi toàn chữ số. @return 1 nếu nằm trong [min, max] */
int parse_int(const char *text, int min, int max, int *out);

char *trim(char *s);

/* Tách tại chỗ theo '|'. @return 1 nếu có đúng count trường */
int split_fields(char *line, char **fields, int count);

/* Số trường khi tách theo '|' */
int count_fields(const char *line);

/* Nối kiểu printf. @return 1 nếu đã nối; 0 nếu không đủ chỗ (buf giữ nguyên) */
int text_append(char *buf, size_t cap, size_t *len, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

int valid_username(const char *s);

int valid_password(const char *s);

int valid_room_name(const char *s);

/* Mỗi câu có đúng một lựa chọn A..D hoặc '-' nếu bỏ trống. */
int valid_answers(const char *answers, int count);

#endif
