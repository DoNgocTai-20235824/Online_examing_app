/**
 * @file    term.h
 * @brief   Tiện ích terminal phía client: màu ANSI, xóa màn hình, chờ Enter.
 *
 * Màu và xóa màn hình chỉ bật khi stdout là terminal thật, biến môi trường
 * NO_COLOR không được đặt và TERM khác "dumb". Khi chạy bằng script / chuyển
 * hướng ra file, đầu ra là chữ thuần, không lẫn mã điều khiển.
 */
#ifndef TERM_H
#define TERM_H

#define TERM_RESET   "\033[0m"
#define TERM_BOLD    "\033[1m"
#define TERM_DIM     "\033[2m"
#define TERM_RED     "\033[31m"
#define TERM_GREEN   "\033[32m"
#define TERM_YELLOW  "\033[33m"
#define TERM_CYAN    "\033[36m"

/** @return 1 nếu được dùng màu ANSI, 0 nếu không. */
int term_color_enabled(void);

/** Trả về mã màu `code` nếu được dùng màu, ngược lại chuỗi rỗng. */
const char *term_c(const char *code);

/** In tiêu đề (đậm, xanh lơ) trên một dòng riêng, có dòng trống phía trên. */
void term_title(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** In "[LỖI] <thông báo>" màu đỏ, tự xuống dòng. */
void term_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** In "[OK] <thông báo>" màu xanh lá, tự xuống dòng. */
void term_ok(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** In "[!] <thông báo>" màu vàng, tự xuống dòng. */
void term_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** Xóa màn hình và đưa con trỏ về góc trên (chỉ khi stdout là terminal). */
void term_clear(void);

/**
 * Chờ người dùng nhấn Enter trước khi xóa màn hình, để kịp đọc kết quả.
 * Chỉ chờ khi cả stdin và stdout là terminal (chạy bằng script thì bỏ qua,
 * không nuốt mất dòng lệnh kế tiếp).
 * @return 0 bình thường; -2 nếu gặp EOF (Ctrl+D).
 */
int term_pause(void);

#endif
