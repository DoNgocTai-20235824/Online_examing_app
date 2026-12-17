/* Xử lý chuỗi dùng chung cho server và client */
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

/* Nối kiểu printf. @return 1 nếu đã nối; 0 nếu không đủ chỗ (buf giữ nguyên) */
int text_append(char *buf, size_t cap, size_t *len, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

/* 3-31 ký tự: chữ không dấu, số, '_', '.', '-' */
int valid_username(const char *s);

/* 1-64 byte, không có ký tự điều khiển */
int valid_password(const char *s);

/* 1-63 byte, không có '|' và ký tự điều khiển */
int valid_room_name(const char *s);

#endif
