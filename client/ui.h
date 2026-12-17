/* Mỗi màn hình tự báo lỗi rồi trả về UI_OK; chỉ trả UI_DISCONNECTED khi mất kết nối */
#ifndef UI_H
#define UI_H

#define UI_DISCONNECTED (-1)
#define UI_OK           0
#define UI_CHANGED      1       // Đăng nhập / đăng xuất thành công: đổi menu

/* Menu và thông báo (ui.c) */
void ui_print_guest_menu(void);
void ui_print_user_menu(const char *username);
int  ui_read_choice(void);                              // Số đã chọn; -1: không hợp lệ; INPUT_EOF
void ui_print_response(int code, const char *resp);

/* Tài khoản (ui.c); username cần USERNAME_MAX_LEN + 1 byte */
int ui_register(void);
int ui_login(char *username);
int ui_logout(void);

/* Luyện tập (ui_practice.c) */
int ui_practice(void);

/* Phòng thi (ui_room.c) */
int ui_create_room(void);
int ui_list_rooms(void);
int ui_join_room(void);
int ui_start_exam(void);
int ui_view_results(void);

#endif
