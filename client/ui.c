#include "ui.h"
#include "client_net.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

void ui_print_guest_menu(void){
    term_title("========== THI TRẮC NGHIỆM ONLINE ==========");
    printf("  1. Đăng ký\n"
           "  2. Đăng nhập\n"
           "  0. Thoát\n");
}

void ui_print_user_menu(const char *username){
    term_title("========== Xin chào, %s ==========", username);
    printf("  1. Luyện tập\n"
           "  2. Tạo phòng thi\n"
           "  3. Danh sách phòng\n"
           "  4. Vào phòng\n"
           "  5. Bắt đầu thi (chủ phòng)\n"
           "  6. Xem kết quả phòng\n"
           "  7. Đăng xuất\n"
           "  0. Thoát\n");
}

int ui_read_choice(void){
    char line[32];
    int value;
    int rc = input_line("Lựa chọn: ", line, sizeof(line));
    if(rc == INPUT_EOF) return INPUT_EOF;
    return rc == 0 && parse_int(trim(line), 0, 99, &value) ? value : -1;
}

static const char *status_text(int code){
    switch(code){
        case ST_OK:                   return "Thành công.";
        case ST_BAD_REQUEST:          return "Dữ liệu không hợp lệ.";
        case ST_USER_EXISTS:          return "Tên đăng nhập đã tồn tại, hãy chọn tên khác.";
        case ST_WRONG_LOGIN:          return "Sai tên đăng nhập hoặc mật khẩu.";
        case ST_ALREADY_LOGGED:       return "Tài khoản đang đăng nhập ở nơi khác.";
        case ST_NOT_LOGGED_IN:        return "Bạn chưa đăng nhập.";
        case ST_NO_PERMISSION:        return "Bạn không có quyền thực hiện thao tác này.";
        case ST_ROOM_NOT_FOUND:       return "Phòng không tồn tại, hoặc bạn chưa ở phòng nào.";
        case ST_ROOM_BAD_STATE:       return "Phòng không ở trạng thái phù hợp, hoặc bạn đang ở phòng khác.";
        case ST_SUBMIT_REJECTED:      return "Bài nộp bị từ chối (đã hết giờ hoặc đã nộp rồi).";
        case ST_NOT_ENOUGH_QUESTIONS: return "Ngân hàng không đủ câu hỏi.";
        default:                      return "Lỗi không xác định từ server.";
    }
}

void ui_print_response(int code, const char *resp){
    if(code == ST_OK) term_ok("%s (%s)", status_text(code), resp);
    else              term_error("%s (%s)", status_text(code), resp);
}

/* @return 1 nếu hợp lệ; nếu không thì đã báo lỗi */
static int ask_credentials(char *username, char *password){
    if(input_line("Tên đăng nhập (3-31 ký tự: chữ không dấu, số, _ . -): ",
                  username, USERNAME_MAX_LEN + 2) != 0 || !valid_username(username)){
        term_error("Tên đăng nhập không hợp lệ.");
        return 0;
    }
    if(input_password("Mật khẩu (1-64 ký tự): ", password, PASSWORD_MAX_LEN + 2) != 0 ||
       !valid_password(password)){
        term_error("Mật khẩu không hợp lệ.");
        return 0;
    }
    return 1;
}

static int send_credentials(int opcode, const char *username, const char *password){
    char payload[USERNAME_MAX_LEN + PASSWORD_MAX_LEN + 8], resp[256];
    snprintf(payload, sizeof(payload), "%s|%s", username, password);
    int code = client_request((uint16_t)opcode, payload, resp, sizeof(resp));
    if(code >= 0) ui_print_response(code, resp);
    return code;
}

int ui_register(void){
    char username[USERNAME_MAX_LEN + 2], password[PASSWORD_MAX_LEN + 2], again[PASSWORD_MAX_LEN + 2];
    term_title("----- ĐĂNG KÝ -----");
    if(!ask_credentials(username, password)) return UI_OK;
    if(input_password("Nhập lại mật khẩu: ", again, sizeof(again)) != 0 ||
       strcmp(password, again) != 0){
        term_error("Hai lần nhập mật khẩu không khớp.");
        return UI_OK;
    }
    return send_credentials(OP_REGISTER, username, password) < 0 ? UI_DISCONNECTED : UI_OK;
}

int ui_login(char *username){
    char name[USERNAME_MAX_LEN + 2], password[PASSWORD_MAX_LEN + 2];
    term_title("----- ĐĂNG NHẬP -----");
    if(!ask_credentials(name, password)) return UI_OK;
    int code = send_credentials(OP_LOGIN, name, password);
    if(code < 0) return UI_DISCONNECTED;
    if(code != ST_OK) return UI_OK;
    strcpy(username, name);                 // valid_username bảo đảm đủ chỗ
    return UI_CHANGED;
}

int ui_logout(void){
    char resp[256];
    int code = client_request(OP_LOGOUT, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    ui_print_response(code, resp);
    return UI_CHANGED;
}
