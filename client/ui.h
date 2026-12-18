#ifndef UI_H
#define UI_H

#include <stddef.h>

#define UI_DISCONNECTED (-1)
#define UI_INVALID_CHOICE (-3)
#define UI_OK           0
#define UI_CHANGED      1       // Đăng nhập / đăng xuất thành công: đổi menu
#define UI_SUBMITTED    2       // Về menu để nhận điểm khi hết giờ, không dừng ở màn hình nộp

/* username NULL: menu khi chưa đăng nhập. */
int ui_main_menu(const char *username);  // Số đã chọn, UI_INVALID_CHOICE, INPUT_EOF hoặc UI_DISCONNECTED
/* Hiện danh sách môn do server gửi để chọn; *subject_id = 0 nếu chọn ngẫu nhiên.
   @return 1 nếu đã chọn; UI_OK nếu bỏ qua; UI_DISCONNECTED */
int ui_choose_subject(int *subject_id);

void ui_print_response(int code, const char *success);

/* Tài khoản (ui.c); username cần USERNAME_MAX_LEN + 1 byte */
int ui_register(void);
int ui_login(char *username);
int ui_logout(void);
int ui_change_password(void);

int ui_practice(void);

/* Điểm phòng vừa kết thúc, nếu có. @return 1 nếu có; 0 nếu chưa; -1 nếu mất kết nối */
int ui_show_pending_result(void);
int ui_take_result_notice(char *notice, size_t cap);
int ui_create_room(void);
int ui_list_rooms(void);
int ui_join_room(void);
int ui_start_exam(void);
int ui_view_results(void);
int ui_resume_exam(void);
int ui_leave_room(void);

#endif
