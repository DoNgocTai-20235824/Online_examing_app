/* Màu và xóa màn hình chỉ bật khi stdout là terminal thật và không đặt NO_COLOR */
#ifndef TERM_H
#define TERM_H

#define TERM_RESET   "\033[0m"
#define TERM_BOLD    "\033[1m"
#define TERM_DIM     "\033[2m"
#define TERM_RED     "\033[31m"
#define TERM_GREEN   "\033[32m"
#define TERM_YELLOW  "\033[33m"
#define TERM_CYAN    "\033[36m"

int term_color_enabled(void);

/* Trả về chuỗi rỗng nếu không được dùng màu */
const char *term_c(const char *code);

void term_title(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_ok(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_clear(void);

/* Bỏ qua khi chạy bằng script để không nuốt dòng nhập kế tiếp */
void term_pause(void);

#endif
