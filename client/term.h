#ifndef TERM_H
#define TERM_H

#include <stddef.h>

#define TERM_RESET   "\033[0m"
#define TERM_REVERSE "\033[7m"
#define TERM_BOLD    "\033[1m"
#define TERM_DIM     "\033[2m"
#define TERM_RED     "\033[31m"
#define TERM_GREEN   "\033[32m"
#define TERM_YELLOW  "\033[33m"
#define TERM_CYAN    "\033[36m"

int term_color_enabled(void);

const char *term_c(const char *code);

void term_title(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_ok(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void term_clear(void);

/* Giữ chương trình trên một màn hình riêng, không có vùng cuộn, từ lúc mở đến lúc thoát */
void term_session_begin(void);
void term_session_end(void);

/* In tiêu đề và nội dung; dài quá màn hình thì cho xem từng phần bằng ↑ ↓ */
void term_show(const char *title, const char *text);

/* Nhập một dòng, bỏ qua mũi tên và con lăn chuột. @return 1 nếu đủ chỗ, 0 nếu quá dài, -1 nếu Ctrl+D */
int term_read_line(char *buf, size_t cap, int hidden);

/* Bỏ qua khi chạy bằng script để không nuốt dòng nhập kế tiếp */
void term_pause(void);

/* 1 nếu bàn phím và màn hình đều là terminal nên dùng được phím mũi tên */
int term_interactive(void);

enum { KEY_EOF = -1, KEY_NONE = 0, KEY_UP = 256, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_DELETE };

/* Đọc từng phím, không cần Enter và không hiện ký tự. Luôn gọi term_raw_end() khi xong;
   nếu chương trình bị Ctrl+C giữa chừng thì terminal vẫn được trả về như cũ. */
void term_raw_begin(void);
void term_raw_end(void);

/* Bật thì con lăn chuột không còn bị terminal đổi thành ↑ ↓. term_raw_end() tự tắt */
void term_ignore_wheel(void);

/* @return Ký tự, KEY_*; KEY_NONE nếu hết thời gian chờ */
int term_read_key(int timeout_ms);

/* Vẽ cả màn hình theo khung: tự ngắt dòng và co theo kích thước terminal nên không bao giờ
   làm màn hình bị cuộn. Gọi giữa term_raw_begin() và term_raw_end():
   term_frame_begin(), term_frame_line() cho từng dòng, term_frame_end(). */
typedef enum {
    LINE_KEEP,              // Luôn giữ
    LINE_FOCUS,             // Dòng đang chọn, luôn nằm trong tầm nhìn
    LINE_EXTRA,             // Thông tin phụ, bỏ nếu vẫn thiếu chỗ
    LINE_HINT,              // Hướng dẫn phím, bỏ trước LINE_EXTRA
    LINE_SPACER             // Dòng trống, bỏ đầu tiên
} LineKind;

void term_frame_begin(void);
void term_frame_line(LineKind kind, const char *style, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
/* Ô nhập có chữ gợi ý mờ: con trỏ ở đầu dòng, gõ phím thì phím đó hiện thay cho gợi ý */
void term_frame_input(const char *typed, const char *hint);
void term_frame_end(void);

/* Số cột của terminal; khi chạy bằng script thì coi như đủ rộng */
int term_width(void);

/* Số hàng văn bản chiếm trên terminal hiện tại, để chừa chỗ cố định cho các trang khác nhau */
int term_text_rows(const char *text);

/* Đường kẻ ngang, cũng bị bỏ khi thiếu chỗ như dòng trống */
void term_frame_rule(void);

#define PICK_EOF     (-1)
#define PICK_STOPPED (-2)
#define NOTICE_LEN   160

/* Chọn một dòng bằng mũi tên hoặc gõ số đứng đầu dòng, rồi Enter.
   idle (có thể NULL) được gọi mỗi 200 ms: trả 1 nếu có thông báo mới trong notice, < 0 để dừng.
   @return Chỉ số dòng, PICK_EOF hoặc PICK_STOPPED */
int term_pick(const char *title, const char *const *items, int count,
              int (*idle)(char *notice, size_t cap));

#endif
