#include "ui.h"
#include "client_net.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_SUBJECTS 50

static const char *const GUEST_MENU[] = { "1. Đăng ký", "2. Đăng nhập", "0. Thoát" };

static const char *const USER_MENU[] = {
    "1. Luyện tập", "2. Tạo phòng thi", "3. Danh sách phòng", "4. Vào phòng", "5. Bắt đầu thi",
    "6. Xem kết quả phòng", "7. Đăng xuất", "8. Vào lại bài thi đang dở",
    "9. Rời phòng chờ / hủy phòng", "10. Đổi mật khẩu", "0. Thoát"
};

static int read_choice(void){
    // Người đã nộp sớm vẫn có thể nhận thông báo kết thúc khi đang ở menu.
    struct pollfd keyboard = { .fd = STDIN_FILENO, .events = POLLIN };
    char line[32];
    printf("Lựa chọn: ");
    fflush(stdout);
    for(;;){
        int received = ui_show_pending_result();
        if(received < 0) return UI_DISCONNECTED;
        if(received){
            printf("Lựa chọn: ");
            fflush(stdout);
        }
        if(poll(&keyboard, 1, 200) > 0) break;
    }
    int value;
    int rc = input_line("", line, sizeof(line));
    if(rc == INPUT_EOF) return INPUT_EOF;
    return rc == 0 && parse_int(trim(line), 0, 99, &value) ? value : UI_INVALID_CHOICE;
}

int ui_main_menu(const char *username){
    const char *const *items = username ? USER_MENU : GUEST_MENU;
    int count = username ? (int)(sizeof(USER_MENU) / sizeof(USER_MENU[0]))
                         : (int)(sizeof(GUEST_MENU) / sizeof(GUEST_MENU[0]));
    char title[96] = "========== THI TRẮC NGHIỆM ONLINE ==========";
    if(username) snprintf(title, sizeof(title), "========== Xin chào, %s ==========", username);
    if(!term_interactive()){
        term_title("%s", title);
        for(int i = 0; i < count; i++) printf("%s%s\n", strncmp(items[i], "10", 2) == 0 ? " " : "  ", items[i]);
        return read_choice();
    }
    int picked = term_pick(title, items, count, ui_take_result_notice);
    term_clear();                           // Mỗi mục bắt đầu trên màn hình trống
    if(picked == PICK_STOPPED) return UI_DISCONNECTED;
    return picked == PICK_EOF ? INPUT_EOF : atoi(items[picked]);
}

static const char *status_text(int code){
    switch(code){
        case ST_BAD_REQUEST:          return "Dữ liệu không hợp lệ.";
        case ST_USER_EXISTS:          return "Tên đăng nhập đã tồn tại, hãy chọn tên khác.";
        case ST_WRONG_LOGIN:          return "Sai tên đăng nhập hoặc mật khẩu.";
        case ST_ALREADY_LOGGED:       return "Tài khoản đang đăng nhập ở nơi khác.";
        case ST_NOT_LOGGED_IN:        return "Bạn chưa đăng nhập.";
        case ST_NO_PERMISSION:        return "Bạn không có quyền thực hiện thao tác này.";
        case ST_ROOM_NOT_FOUND:       return "Phòng không tồn tại, hoặc bạn chưa ở phòng nào.";
        case ST_ROOM_BAD_STATE:       return "Phòng không ở trạng thái phù hợp, hoặc bạn đang ở phòng khác.";
        case ST_SUBMIT_REJECTED:      return "Bài nộp bị từ chối vì đã hết giờ hoặc đã nộp rồi.";
        case ST_NOT_ENOUGH_QUESTIONS: return "Ngân hàng không đủ câu hỏi.";
        default:                      return "Lỗi không xác định từ server.";
    }
}

void ui_print_response(int code, const char *success){
    if(code == ST_OK) term_ok("%s", success);
    else              term_error("%s", status_text(code));
}

static int ask_credentials(char *username, char *password){
    if(input_line("Tên đăng nhập: ",
                  username, USERNAME_MAX_LEN + 2) != 0 || !valid_username(username)){
        term_error("Tên đăng nhập không hợp lệ: cần %d-%d ký tự, chỉ gồm chữ không dấu, số và _ . -",
                   USERNAME_MIN_LEN, USERNAME_MAX_LEN);
        return 0;
    }
    if(input_password("Mật khẩu: ", password, PASSWORD_MAX_LEN + 2) != 0 ||
       !valid_password(password)){
        term_error("Mật khẩu không hợp lệ: cần 1-%d ký tự.", PASSWORD_MAX_LEN);
        return 0;
    }
    return 1;
}

static int send_credentials(int opcode, const char *username, const char *password){
    char payload[USERNAME_MAX_LEN + PASSWORD_MAX_LEN + 8], resp[256];
    snprintf(payload, sizeof(payload), "%s|%s", username, password);
    int code = client_request((uint16_t)opcode, payload, resp, sizeof(resp));
    if(code >= 0)
        ui_print_response(code, opcode == OP_REGISTER ? "Đăng ký thành công." : "Đăng nhập thành công.");
    return code;
}

static int confirm_password(const char *prompt, const char *password){
    char again[PASSWORD_MAX_LEN + 2];
    if(input_password(prompt, again, sizeof(again)) == 0 && strcmp(password, again) == 0) return 1;
    term_error("Hai lần nhập mật khẩu không khớp.");
    return 0;
}

int ui_register(void){
    char username[USERNAME_MAX_LEN + 2], password[PASSWORD_MAX_LEN + 2];
    term_title("----- ĐĂNG KÝ -----");
    if(!ask_credentials(username, password)) return UI_OK;
    if(!confirm_password("Nhập lại mật khẩu: ", password)) return UI_OK;
    return send_credentials(OP_REGISTER, username, password) < 0 ? UI_DISCONNECTED : UI_OK;
}

int ui_login(char *username){
    char name[USERNAME_MAX_LEN + 2], password[PASSWORD_MAX_LEN + 2];
    term_title("----- ĐĂNG NHẬP -----");
    if(!ask_credentials(name, password)) return UI_OK;
    int code = send_credentials(OP_LOGIN, name, password);
    if(code < 0) return UI_DISCONNECTED;
    if(code != ST_OK) return UI_OK;
    strcpy(username, name);
    return UI_CHANGED;
}

int ui_logout(void){
    char resp[256];
    int code = client_request(OP_LOGOUT, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    ui_print_response(code, "Đã đăng xuất.");
    if(code != ST_OK) return UI_OK;
    return UI_CHANGED;
}

int ui_change_password(void){
    char old_password[PASSWORD_MAX_LEN + 2], password[PASSWORD_MAX_LEN + 2];
    term_title("----- ĐỔI MẬT KHẨU -----");
    if(input_password("Mật khẩu hiện tại: ", old_password, sizeof(old_password)) != 0 ||
       input_password("Mật khẩu mới: ", password, sizeof(password)) != 0 ||
       !valid_password(old_password) || !valid_password(password)){
        term_error("Mật khẩu không hợp lệ: cần 1-%d ký tự.", PASSWORD_MAX_LEN);
        return UI_OK;
    }
    if(!confirm_password("Nhập lại mật khẩu mới: ", password)) return UI_OK;

    char payload[2 * PASSWORD_MAX_LEN + 8], resp[256];
    snprintf(payload, sizeof(payload), "%s\n%s", old_password, password);
    int code = client_request(OP_CHANGE_PASSWORD, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_WRONG_LOGIN) term_error("Mật khẩu hiện tại không đúng.");
    else                       ui_print_response(code, "Đã đổi mật khẩu.");
    return UI_OK;
}

int ui_choose_subject(int *subject_id){
    char resp[MAX_PAYLOAD_SIZE + 1], *save, *fields[3];
    int ids[MAX_SUBJECTS], count = 0, choice, questions;
    char labels[MAX_SUBJECTS + 1][128];
    const char *items[MAX_SUBJECTS + 1] = { "0. Ngẫu nhiên tất cả các môn" };
    int code = client_request(OP_LIST_SUBJECTS, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code != ST_OK){
        ui_print_response(code, "");
        return UI_OK;
    }
    strtok_r(resp, "\n", &save);
    for(char *line; count < MAX_SUBJECTS && (line = strtok_r(NULL, "\n", &save)) != NULL;)
        if(split_fields(line, fields, 3) && parse_int(fields[0], 1, INT_MAX, &ids[count]) &&
           parse_int(fields[2], 0, INT_MAX, &questions)){
            count++;
            snprintf(labels[count], sizeof(labels[count]), "%d. %s, %d câu", count, fields[1], questions);
            items[count] = labels[count];
        }
    if(input_choice("Môn học: ", items, count + 1, &choice) != 0) return UI_OK;
    *subject_id = choice == 0 ? 0 : ids[choice - 1];
    return 1;
}
