#ifndef INPUT_H
#define INPUT_H

#include <stddef.h>

#define INPUT_TOO_LONG  (-1)
#define INPUT_EOF       (-2)

/* @return 0, INPUT_TOO_LONG hoặc INPUT_EOF */
int input_line(const char *prompt, char *buf, size_t cap);

int input_password(const char *prompt, char *buf, size_t cap);

/* Nhập sai được hỏi lại tối đa 3 lần. default_value < 0: bắt buộc nhập.
   @return 0 nếu có số; -1 nếu không. */
int input_int(const char *prompt, int min, int max, int default_value, int *out);

/* Chọn một trong các dòng "0. ...", "1. ..."; mặc định là dòng 0. @return 0, hoặc -1 nếu bỏ qua */
int input_choice(const char *prompt, const char *const *items, int count, int *out);

#endif
