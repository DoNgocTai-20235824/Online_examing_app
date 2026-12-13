/**
 * @file    ui.c
 * @brief   Cài đặt giao diện dòng lệnh phía client (xem ui.h).
 */
#include "ui.h"
#include "exam_ui.h"
#include "client_net.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* ------------------------------------------------------------------
 * Nhập liệu — mọi chỗ đọc bàn phím đều qua fgets() có giới hạn bộ đệm
 * (không dùng scanf("%s")), nên nhập dài bao nhiêu cũng không tràn bộ nhớ.
 * ------------------------------------------------------------------ */

/* Số lần được nhập lại một ô số trước khi quay về menu */
#define UI_MAX_ATTEMPTS 3

int ui_read_line(char *buf, size_t cap){
    if(!fgets(buf, (int)cap, stdin)) return -2;
    size_t len = strlen(buf);
    if(len > 0 && buf[len - 1] == '\n'){
        buf[len - 1] = '\0';
        if(len > 1 && buf[len - 2] == '\r') buf[len - 2] = '\0';
        return 0;
    }
    /* Dòng cuối của input không có '\n' (vd file lệnh) -> vẫn hợp lệ */
    if(feof(stdin)) return 0;
    /* Không thấy '\n' -> dòng dài hơn bộ đệm: bỏ phần còn lại của dòng */
    int c;
    while((c = getchar()) != '\n' && c != EOF) {}
    return -1;
}

/* Bỏ khoảng trắng đầu/cuối (sửa tại chỗ) */
static char *trim_spaces(char *s){
    while(*s == ' ' || *s == '\t') s++;
    size_t len = strlen(s);
    while(len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = '\0';
    return s;
}

/* Chuỗi chỉ gồm chữ số (cho phép khoảng trắng đầu/cuối), giá trị trong [min, max].
   Không nhận dấu +/-, "1abc", "1.5" hay số tràn int. */
static int parse_positive_int(const char *text, int min, int max, int *out){
    if(!text || !out) return 0;
    char buf[32];
    if(strlen(text) >= sizeof(buf)) return 0;
    strcpy(buf, text);
    char *s = trim_spaces(buf);
    if(!s[0]) return 0;
    for(const unsigned char *p = (const unsigned char *)s; *p; p++)
        if(*p < '0' || *p > '9') return 0;

    errno = 0;
    char *end;
    long value = strtol(s, &end, 10);
    if(errno == ERANGE || *end != '\0' || value < min || value > max)
        return 0;
    *out = (int)value;
    return 1;
}

int ui_read_choice(void){
    char line[32];
    int rc = ui_read_line(line, sizeof(line));
    if(rc == -2) return -2;
    int value;
    /* Chỉ nhận số không âm nhỏ: "-2" không bị hiểu nhầm là EOF, "99999999999" không tràn */
    if(rc != 0 || !parse_positive_int(line, 0, 999, &value)) return -1;
    return value;
}

/*
 * Hỏi một số nguyên trong [min, max]. Nhập chữ, nhập quá dài hoặc ngoài khoảng
 * thì báo lỗi cụ thể và cho nhập lại (tối đa UI_MAX_ATTEMPTS lần).
 * default_value >= 0: nhấn Enter (để trống) thì lấy giá trị này.
 * @return 0: OK; -1: nhập sai quá số lần; -2: EOF.
 */
static int prompt_int(const char *prompt, int min, int max, int default_value,
                      int *out){
    for(int attempt = 1; attempt <= UI_MAX_ATTEMPTS; attempt++){
        char line[32];
        printf("%s", prompt);
        fflush(stdout);
        int rc = ui_read_line(line, sizeof(line));
        if(rc == -2) return -2;

        char *s = rc == 0 ? trim_spaces(line) : line;
        if(rc == 0 && s[0] == '\0' && default_value >= 0){
            *out = default_value;
            return 0;
        }
        if(rc == 0 && parse_positive_int(s, min, max, out)) return 0;

        if(rc == -1)
            term_error("Dữ liệu nhập quá dài (tối đa %zu ký tự).", sizeof(line) - 2);
        else if(s[0] == '\0')
            term_error("Không được để trống.");
        else if(strspn(s, "0123456789") != strlen(s))
            term_error("\"%s\" không phải số nguyên không âm.", s);
        else
            term_error("Giá trị phải nằm trong khoảng %d đến %d.", min, max);
        if(attempt < UI_MAX_ATTEMPTS)
            printf("Vui lòng nhập lại (còn %d lần).\n", UI_MAX_ATTEMPTS - attempt);
    }
    term_error("Nhập sai quá %d lần, quay về menu.", UI_MAX_ATTEMPTS);
    return -1;
}

/* Nhập mật khẩu: tắt hiển thị ký tự trên terminal (giống lệnh sudo) */
static int read_password(const char *prompt, char *buf, size_t cap){
    printf("%s", prompt);
    fflush(stdout);

    struct termios old_t, new_t;
    int is_tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old_t) == 0;
    if(is_tty){
        new_t = old_t;
        new_t.c_lflag &= ~(tcflag_t)ECHO;
        tcsetattr(STDIN_FILENO, TCSANOW, &new_t);
    }
    int rc = ui_read_line(buf, cap);
    if(is_tty){
        tcsetattr(STDIN_FILENO, TCSANOW, &old_t);
        printf("\n");
    }
    return rc;
}

/* Kiểm tra tên đăng nhập ngay ở client (server vẫn kiểm tra lại) */
static int valid_username(const char *u){
    size_t len = strlen(u);
    if(len < 3 || len > UI_USERNAME_MAX) return 0;
    for(size_t i = 0; i < len; i++){
        char c = u[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if(!ok) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------
 * Menu và thông báo
 * ------------------------------------------------------------------ */

void ui_print_guest_menu(void){
    term_title("========== THI TRẮC NGHIỆM ONLINE ==========");
    printf("  1. Đăng ký\n");
    printf("  2. Đăng nhập\n");
    printf("  0. Thoát\n");
    printf("%s============================================%s\n",
           term_c(TERM_BOLD TERM_CYAN), term_c(TERM_RESET));
    printf("Lựa chọn: ");
    fflush(stdout);
}

void ui_print_user_menu(const char *username){
    term_title("========== Xin chào, %s ==========", username);
    printf("  1. Luyện tập\n");
    printf("  2. Tạo phòng thi\n");
    printf("  3. Danh sách phòng\n");
    printf("  4. Vào phòng\n");
    printf("  5. Bắt đầu thi (chủ phòng)\n");
    printf("  6. Xem kết quả phòng\n");
    printf("  7. Đăng xuất\n");
    printf("  0. Thoát\n");
    printf("%s============================================%s\n",
           term_c(TERM_BOLD TERM_CYAN), term_c(TERM_RESET));
    printf("Lựa chọn: ");
    fflush(stdout);
}

/* Đổi mã trạng thái server trả về thành câu tiếng Việt dễ hiểu */
static const char *status_text(int code){
    switch(code){
        case ST_OK:              return "Thành công.";
        case ST_BAD_REQUEST:     return "Dữ liệu không hợp lệ.";
        case ST_USER_EXISTS:     return "Tên đăng nhập đã tồn tại, hãy chọn tên khác.";
        case ST_WRONG_LOGIN:     return "Sai tên đăng nhập hoặc mật khẩu.";
        case ST_ALREADY_LOGGED:  return "Tài khoản đang đăng nhập ở nơi khác.";
        case ST_NOT_LOGGED_IN:   return "Bạn chưa đăng nhập.";
        case ST_NO_PERMISSION:   return "Bạn không có quyền thực hiện thao tác này.";
        case ST_ROOM_NOT_FOUND:  return "Phòng không tồn tại.";
        case ST_ROOM_BAD_STATE:  return "Phòng không ở trạng thái phù hợp, hoặc bạn đang ở phòng khác.";
        case ST_SUBMIT_REJECTED: return "Bài nộp bị từ chối (đã hết giờ hoặc đã nộp rồi).";
        case ST_NOT_ENOUGH_QUESTIONS: return "Ngân hàng không đủ câu hỏi.";
        default:                 return "Lỗi không xác định từ server.";
    }
}

/* In kết quả: [OK]/[LỖI] + câu tiếng Việt + (mã | thông báo gốc của server) */
static void print_result(int code, const char *resp){
    const char *detail = strchr(resp, '|');
    detail = detail ? detail + 1 : resp;
    if(code == ST_OK) term_ok("%s (%d: %s)", status_text(code), code, detail);
    else              term_error("%s (%d: %s)", status_text(code), code, detail);
}

/* ------------------------------------------------------------------
 * Màn hình tài khoản
 * ------------------------------------------------------------------ */

int ui_register_screen(int sockfd){
    char user[UI_USERNAME_MAX + 2], pass[UI_PASSWORD_MAX + 2], pass2[UI_PASSWORD_MAX + 2];

    term_title("----- ĐĂNG KÝ -----");
    printf("Tên đăng nhập (3-31 ký tự: chữ, số, _ . -): ");
    fflush(stdout);
    int rc = ui_read_line(user, sizeof(user));
    if(rc == -2) return 0;
    if(rc == -1){
        term_error("Tên đăng nhập quá dài (tối đa %d ký tự).", UI_USERNAME_MAX);
        return 0;
    }
    if(!valid_username(user)){
        term_error("Tên đăng nhập phải dài 3-%d ký tự, chỉ gồm chữ không dấu, số, _ . -",
                   UI_USERNAME_MAX);
        return 0;
    }

    rc = read_password("Mật khẩu (1-64 ký tự): ", pass, sizeof(pass));
    if(rc == -2) return 0;
    if(rc == -1){
        term_error("Mật khẩu quá dài (tối đa %d ký tự).", UI_PASSWORD_MAX);
        return 0;
    }
    if(pass[0] == '\0'){
        term_error("Mật khẩu không được để trống.");
        return 0;
    }
    if(read_password("Nhập lại mật khẩu: ", pass2, sizeof(pass2)) != 0 || strcmp(pass, pass2) != 0){
        term_error("Hai lần nhập mật khẩu không khớp.");
        return 0;
    }

    char payload[sizeof(user) + sizeof(pass) + 2], resp[256];
    snprintf(payload, sizeof(payload), "%s|%s", user, pass);
    int code = client_request(sockfd, OP_REGISTER, payload, resp, sizeof(resp));
    if(code < 0) return -1;

    print_result(code, resp);
    if(code == ST_OK) printf("Bây giờ bạn có thể đăng nhập với tài khoản '%s'.\n", user);
    return 0;
}

int ui_login_screen(int sockfd, char *out_username){
    char user[UI_USERNAME_MAX + 2], pass[UI_PASSWORD_MAX + 2];

    term_title("----- ĐĂNG NHẬP -----");
    printf("Tên đăng nhập: ");
    fflush(stdout);
    int rc = ui_read_line(user, sizeof(user));
    if(rc == -2) return 0;
    size_t ulen = strlen(user);
    if(rc == -1 || ulen > UI_USERNAME_MAX){
        term_error("Tên đăng nhập quá dài (tối đa %d ký tự).", UI_USERNAME_MAX);
        return 0;
    }
    if(ulen == 0){
        term_error("Tên đăng nhập không được để trống.");
        return 0;
    }
    rc = read_password("Mật khẩu: ", pass, sizeof(pass));
    if(rc == -2) return 0;
    if(rc == -1){
        term_error("Mật khẩu quá dài (tối đa %d ký tự).", UI_PASSWORD_MAX);
        return 0;
    }
    if(pass[0] == '\0'){
        term_error("Mật khẩu không được để trống.");
        return 0;
    }

    char payload[sizeof(user) + sizeof(pass) + 2], resp[256];
    snprintf(payload, sizeof(payload), "%s|%s", user, pass);
    int code = client_request(sockfd, OP_LOGIN, payload, resp, sizeof(resp));
    if(code < 0) return -1;

    print_result(code, resp);
    if(code != ST_OK) return 0;
    memcpy(out_username, user, ulen + 1);   /* ulen <= UI_USERNAME_MAX đã kiểm tra ở trên */
    return 1;
}

int ui_logout(int sockfd){
    char resp[256];
    int code = client_request(sockfd, OP_LOGOUT, NULL, resp, sizeof(resp));
    if(code < 0) return -1;
    print_result(code, resp);
    return code == ST_OK;
}

int ui_create_room(int sockfd){
    char name[UI_ROOM_NAME_MAX + 2];
    int num_questions, duration;

    term_title("----- TẠO PHÒNG THI -----");
    printf("Tên phòng (1-%d byte, không chứa |): ", UI_ROOM_NAME_MAX);
    fflush(stdout);
    int rc = ui_read_line(name, sizeof(name));
    if(rc == -2) return 0;
    if(rc != 0 || strlen(name) > UI_ROOM_NAME_MAX){
        term_error("Tên phòng quá dài (tối đa %d byte; chữ có dấu chiếm 2-3 byte).",
                   UI_ROOM_NAME_MAX);
        return 0;
    }

    size_t name_len = strlen(name);
    if(name_len == 0){
        term_error("Tên phòng không được để trống.");
        return 0;
    }
    for(size_t i = 0; i < name_len; i++){
        unsigned char c = (unsigned char)name[i];
        if(name[i] == '|' || c < 32 || c == 127){
            term_error("Tên phòng chứa ký tự không hợp lệ.");
            return 0;
        }
    }

    if(prompt_int("Số câu hỏi (1-50): ", 1, 50, -1, &num_questions) != 0)
        return 0;
    if(prompt_int("Thời lượng (giây, 30-3600): ", 30, 3600, -1, &duration) != 0)
        return 0;

    char payload[UI_ROOM_NAME_MAX + 32];
    char resp[256];
    int payload_len = snprintf(payload, sizeof(payload), "%s|%d|%d",
                               name, num_questions, duration);
    if(payload_len < 0 || (size_t)payload_len >= sizeof(payload)){
        term_error("Không thể tạo dữ liệu yêu cầu.");
        return 0;
    }

    int code = client_request(sockfd, OP_CREATE_ROOM, payload, resp, sizeof(resp));
    if(code < 0) return -1;
    print_result(code, resp);

    if(code == ST_OK){
        const char *room_id_text = strchr(resp, '|');
        room_id_text = room_id_text ? strchr(room_id_text + 1, '|') : NULL;
        int room_id;
        if(room_id_text &&
           parse_positive_int(room_id_text + 1, 1, INT_MAX, &room_id))
            printf("Mã phòng: %d\n", room_id);
    }
    return 0;
}

/* ------------------------------------------------------------------
 * Danh sách phòng
 * ------------------------------------------------------------------ */

/* Độ rộng các cột (tính theo số ký tự hiển thị, không phải số byte) */
#define COL_ID      5
#define COL_NAME    24
#define COL_OWNER   16
#define COL_MEMBERS 8
#define COL_STATE   12

/* Trạng thái server gửi -> chữ hiển thị */
static const char *room_state_text(const char *state){
    if(strcmp(state, "WAITING") == 0)  return "Đang chờ";
    if(strcmp(state, "RUNNING") == 0)  return "Đang thi";
    if(strcmp(state, "FINISHED") == 0) return "Đã kết thúc";
    return state;
}

/* Số ký tự hiển thị của chuỗi UTF-8 (đếm byte không phải byte nối 10xxxxxx) */
static size_t utf8_width(const char *s, size_t nbytes){
    size_t w = 0;
    for(size_t i = 0; i < nbytes && s[i]; i++)
        if(((unsigned char)s[i] & 0xC0) != 0x80) w++;
    return w;
}

/* Vị trí byte sau `chars` ký tự đầu tiên của chuỗi UTF-8 */
static size_t utf8_prefix_bytes(const char *s, size_t chars){
    size_t i = 0, w = 0;
    while(s[i]){
        if(((unsigned char)s[i] & 0xC0) != 0x80){
            if(w == chars) break;
            w++;
        }
        i++;
    }
    return i;
}

/* In một ô rộng `width` ký tự: căn trái (hoặc phải), dài quá thì cắt và thêm "..." */
static void print_cell(const char *text, size_t width, int align_right){
    size_t len = strlen(text);
    size_t w = utf8_width(text, len);
    size_t shown_bytes = len;
    int ellipsis = 0;
    if(w > width){
        shown_bytes = utf8_prefix_bytes(text, width - 3);
        w = width;
        ellipsis = 1;
    }
    size_t pad = width - w;
    if(align_right) printf("%*s", (int)pad, "");
    printf("%.*s%s", (int)shown_bytes, text, ellipsis ? "..." : "");
    if(!align_right) printf("%*s", (int)pad, "");
}

static void print_room_row(const char *id, const char *name, const char *owner,
                           const char *members, const char *state){
    printf("  ");
    print_cell(id, COL_ID, 1);
    printf("  ");
    print_cell(name, COL_NAME, 0);
    printf("  ");
    print_cell(owner, COL_OWNER, 0);
    printf("  ");
    print_cell(members, COL_MEMBERS, 1);
    printf("  %s\n", state);            /* Cột cuối: không cần đệm */
}

static void print_room_separator(void){
    static const size_t cols[] = {COL_ID, COL_NAME, COL_OWNER, COL_MEMBERS, COL_STATE};
    printf("  ");
    for(size_t c = 0; c < sizeof(cols) / sizeof(cols[0]); c++){
        for(size_t i = 0; i < cols[c]; i++) putchar('-');
        if(c + 1 < sizeof(cols) / sizeof(cols[0])) printf("  ");
    }
    printf("\n");
}

/* Tách một dòng "id|ten|chu_phong|so_nguoi|trang_thai" (sửa tại chỗ) */
static int split_room_line(char *line, char *fields[5]){
    for(int i = 0; i < 5; i++){
        fields[i] = line;
        char *sep = strchr(line, '|');
        if(i < 4){
            if(!sep) return 0;
            *sep = '\0';
            line = sep + 1;
        } else if(sep){
            return 0;                   /* Thừa trường */
        }
    }
    return 1;
}

int ui_list_rooms(int sockfd){
    char *resp = malloc(MAX_PAYLOAD_SIZE + 1);
    if(!resp){
        term_error("Hết bộ nhớ.");
        return 0;
    }

    int code = client_request(sockfd, OP_LIST_ROOMS, NULL, resp, MAX_PAYLOAD_SIZE + 1);
    if(code < 0){
        free(resp);
        return -1;
    }

    term_title("----- DANH SÁCH PHÒNG -----");
    if(code != ST_OK){
        print_result(code, resp);
        free(resp);
        return 0;
    }

    /* Dòng đầu: "100|<so_phong>" */
    char *line = resp;
    char *next = strchr(line, '\n');
    if(next) *next++ = '\0';
    int count = 0;
    if(sscanf(line, "%*d|%d", &count) != 1 || count < 0){
        term_error("Danh sách phòng nhận từ server không hợp lệ.");
        free(resp);
        return 0;
    }
    if(count == 0){
        printf("Chưa có phòng thi nào.\n");
        free(resp);
        return 0;
    }

    print_room_row("Mã", "Tên phòng", "Chủ phòng", "Số người", "Trạng thái");
    print_room_separator();

    int shown = 0;
    while(next && *next){
        line = next;
        next = strchr(line, '\n');
        if(next) *next++ = '\0';
        if(line[0] == '\0') continue;

        char *f[5];
        if(!split_room_line(line, f)){
            printf("  (bỏ qua dòng không hợp lệ)\n");
            continue;
        }
        print_room_row(f[0], f[1], f[2], f[3], room_state_text(f[4]));
        shown++;
    }
    printf("Tổng: %d phòng.\n", shown);

    free(resp);
    return 0;
}

static int exam_result_arrived(void *context){
    const int *sockfd = context;
    return sockfd && client_exam_should_stop(*sockfd);
}

/* In điểm từ payload "100|dung|tong" (phản hồi SUBMIT_EXAM hoặc push EXAM_RESULT) */
static void show_exam_result(const char *payload){
    int status, score, total;
    if(sscanf(payload, "%d|%d|%d", &status, &score, &total) == 3 &&
       status == ST_OK && total > 0 && score >= 0 && score <= total){
        term_title("========== KẾT QUẢ BÀI THI ==========");
        printf("%sBạn đúng %d/%d câu%s (%.1f điểm).\n",
               term_c(TERM_BOLD TERM_GREEN), score, total, term_c(TERM_RESET),
               10.0 * score / total);
        printf("Xem bảng điểm cả phòng ở mục \"Xem kết quả phòng\" khi phòng kết thúc.\n");
    } else {
        term_error("Kết quả nhận từ server không hợp lệ: %s", payload);
    }
}

static int ui_waiting_for_exam_start(int sockfd){
    char *payload = malloc(MAX_PAYLOAD_SIZE + 1);
    if(!payload){
        term_error("Hết bộ nhớ.");
        return 0;
    }

    term_title("========== ĐANG CHỜ BẮT ĐẦU THI ==========");
    printf("Đang chờ chủ phòng bắt đầu. Vui lòng giữ kết nối...\n");
    fflush(stdout);
    int rc = client_wait_for_exam_start(sockfd, payload, MAX_PAYLOAD_SIZE + 1);
    if(rc < 0){
        free(payload);
        return -1;
    }

    ExamQuestion questions[EXAM_MAX_QUESTIONS];
    int duration = 0;
    int count = exam_parse_questions(payload, questions, EXAM_MAX_QUESTIONS,
                                     &duration);
    if(count < 0){
        printf("\n");
        term_error("Đề thi nhận từ server không hợp lệ.");
        free(payload);
        return 0;
    }
    printf("\nChủ phòng đã bắt đầu thi.\n");
    free(payload);

    char answers[EXAM_MAX_QUESTIONS + 1];
    int exam_sockfd = sockfd;
    ExamOutcome outcome = exam_run_interruptible(
        questions, count, duration, answers,
        exam_result_arrived, &exam_sockfd);

    /* 1. Server đã thu bài (hết giờ) và push OP_EXAM_RESULT trong lúc đang làm */
    if(outcome == EXAM_SERVER_RESULT){
        char result_payload[MAX_PAYLOAD_SIZE + 1];
        rc = client_take_exam_result(sockfd, result_payload, sizeof(result_payload));
        if(rc < 0){
            printf("\n");
            term_error("Không thể đọc kết quả thi từ server.");
            return -1;
        }
        printf("\n");
        term_warn("HẾT GIỜ! Server đã thu bài.");
        if(rc == 1) show_exam_result(result_payload);
        return 0;
    }

    /* 2. Nộp bài: chủ động nộp sớm, hết giờ trên đồng hồ của client, hoặc hết dữ liệu nhập */
    if(outcome == EXAM_EOF)
        printf("\nKhông còn dữ liệu nhập, nộp phần bài đã làm.\n");

    char *resp = malloc(MAX_PAYLOAD_SIZE + 1);
    if(!resp){
        term_error("Hết bộ nhớ.");
        return 0;
    }
    printf("Đang nộp bài...\n");
    fflush(stdout);
    rc = client_request(sockfd, OP_SUBMIT_EXAM, answers, resp, MAX_PAYLOAD_SIZE + 1);
    if(rc < 0){
        free(resp);
        return -1;
    }
    if(rc == ST_OK){
        show_exam_result(resp);
        free(resp);
        return 0;
    }

    /* 208 sát giờ: server vừa kết thúc phòng và đã tự chấm bài này; kết quả
       push OP_EXAM_RESULT có thể đã tới hoặc tới ngay sau phản hồi 208 */
    if(rc == ST_SUBMIT_REJECTED){
        int got = client_wait_exam_result(sockfd, resp, MAX_PAYLOAD_SIZE + 1, 1500);
        if(got < 0){
            free(resp);
            return -1;
        }
        if(got == 1){
            term_warn("HẾT GIỜ! Server đã thu bài trước khi bài nộp tới nơi.");
            show_exam_result(resp);
            free(resp);
            return 0;
        }
    }
    print_result(rc, resp);
    free(resp);
    return 0;
}

int ui_join_room(int sockfd){
    int rc = ui_list_rooms(sockfd);
    if(rc < 0) return -1;

    char resp[256];
    int room_id;
    printf("\n");
    if(prompt_int("Mã phòng muốn tham gia: ", 1, INT_MAX, -1, &room_id) != 0)
        return 0;

    char room_id_text[32];
    snprintf(room_id_text, sizeof(room_id_text), "%d", room_id);
    client_clear_exam_result(sockfd);
    int code = client_request(sockfd, OP_JOIN_ROOM, room_id_text,
                              resp, sizeof(resp));
    if(code < 0) return -1;
    print_result(code, resp);
    if(code != ST_OK) return 0;

    return ui_waiting_for_exam_start(sockfd);
}

int ui_start_exam(int sockfd){
    char resp[256];
    client_clear_exam_result(sockfd);
    int code = client_request(sockfd, OP_START_EXAM, NULL, resp, sizeof(resp));
    if(code < 0) return -1;
    print_result(code, resp);
    if(code != ST_OK) return 0;
    return ui_waiting_for_exam_start(sockfd);
}

/* ------------------------------------------------------------------
 * Kết quả phòng thi
 * ------------------------------------------------------------------ */

#define COL_RANK    5
#define COL_USER    20
#define COL_SCORE   9

static void print_result_row(const char *rank, const char *user,
                             const char *score, const char *submitted){
    printf("  ");
    print_cell(rank, COL_RANK, 1);
    printf("  ");
    print_cell(user, COL_USER, 0);
    printf("  ");
    print_cell(score, COL_SCORE, 1);
    printf("  %s\n", submitted);        /* Cột cuối: không cần đệm */
}

static void print_result_separator(void){
    static const size_t cols[] = {COL_RANK, COL_USER, COL_SCORE, 19};
    printf("  ");
    for(size_t c = 0; c < sizeof(cols) / sizeof(cols[0]); c++){
        for(size_t i = 0; i < cols[c]; i++) putchar('-');
        if(c + 1 < sizeof(cols) / sizeof(cols[0])) printf("  ");
    }
    printf("\n");
}

/* Tách một dòng "username|dung|tong|thoi_diem_nop" (sửa tại chỗ) */
static int split_result_line(char *line, char *fields[4]){
    for(int i = 0; i < 4; i++){
        fields[i] = line;
        char *sep = strchr(line, '|');
        if(i < 3){
            if(!sep) return 0;
            *sep = '\0';
            line = sep + 1;
        } else if(sep){
            return 0;                   /* Thừa trường */
        }
    }
    return 1;
}

int ui_view_results(int sockfd){
    int rc = ui_list_rooms(sockfd);
    if(rc < 0) return -1;

    int room_id;
    printf("\n");
    if(prompt_int("Mã phòng muốn xem kết quả: ", 1, INT_MAX, -1, &room_id) != 0)
        return 0;

    char *resp = malloc(MAX_PAYLOAD_SIZE + 1);
    if(!resp){
        term_error("Hết bộ nhớ.");
        return 0;
    }
    char room_id_text[32];
    snprintf(room_id_text, sizeof(room_id_text), "%d", room_id);
    int code = client_request(sockfd, OP_VIEW_RESULT, room_id_text,
                              resp, MAX_PAYLOAD_SIZE + 1);
    if(code < 0){
        free(resp);
        return -1;
    }

    term_title("----- KẾT QUẢ PHÒNG %d -----", room_id);
    if(code != ST_OK){
        if(code == ST_ROOM_NOT_FOUND)
            term_error("Phòng %d không tồn tại.", room_id);
        else if(code == ST_ROOM_BAD_STATE)
            term_error("Phòng %d chưa kết thúc, chưa xem được kết quả.", room_id);
        else
            print_result(code, resp);
        free(resp);
        return 0;
    }

    /* Dòng đầu: "100|<so_nguoi>" */
    char *next = strchr(resp, '\n');
    if(next) *next++ = '\0';
    int count = 0;
    if(sscanf(resp, "%*d|%d", &count) != 1 || count < 0){
        term_error("Bảng kết quả nhận từ server không hợp lệ.");
        free(resp);
        return 0;
    }
    if(count == 0){
        printf("Phòng này chưa có ai nộp bài.\n");
        free(resp);
        return 0;
    }

    print_result_row("Hạng", "Thí sinh", "Điểm", "Thời điểm nộp");
    print_result_separator();

    /* Server đã sắp xếp điểm cao -> thấp; cùng điểm thì cùng hạng */
    int shown = 0, rank = 0, prev_correct = -1, prev_total = -1;
    while(next && *next){
        char *row = next;
        next = strchr(row, '\n');
        if(next) *next++ = '\0';
        if(row[0] == '\0') continue;

        char *f[4];
        int correct, total;
        if(!split_result_line(row, f) ||
           !parse_positive_int(f[1], 0, INT_MAX, &correct) ||
           !parse_positive_int(f[2], 1, INT_MAX, &total)){
            printf("  (bỏ qua dòng không hợp lệ)\n");
            continue;
        }
        shown++;
        if(correct != prev_correct || total != prev_total) rank = shown;
        prev_correct = correct;
        prev_total = total;

        char rank_text[16], score_text[32];
        snprintf(rank_text, sizeof(rank_text), "%d", rank);
        snprintf(score_text, sizeof(score_text), "%d/%d", correct, total);
        print_result_row(rank_text, f[0], score_text, f[3]);
    }
    printf("Tổng: %d thí sinh.\n", shown);

    free(resp);
    return 0;
}

/* ------------------------------------------------------------------
 * Luyện tập
 * ------------------------------------------------------------------ */

#define PRACTICE_MAX_QUESTIONS 20   /* Khớp giới hạn phía server */

int ui_practice_screen(int sockfd){
    int count = 10;

    term_title("----- LUYỆN TẬP -----");
    char prompt[64];
    snprintf(prompt, sizeof(prompt), "Số câu hỏi (1-%d, Enter = 10): ",
             PRACTICE_MAX_QUESTIONS);
    if(prompt_int(prompt, 1, PRACTICE_MAX_QUESTIONS, 10, &count) != 0)
        return 0;

    static const char *levels[] = {"all", "easy", "medium", "hard"};
    int level = 0;
    if(prompt_int("Độ khó: 1. Dễ  2. Trung bình  3. Khó  0. Tất cả (Enter = tất cả): ",
                  0, 3, 0, &level) != 0)
        return 0;

    /* 1. Xin đề */
    char payload[32];
    snprintf(payload, sizeof(payload), "%d|%s", count, levels[level]);
    char *resp = malloc(MAX_PAYLOAD_SIZE + 1);
    ExamQuestion *qs = malloc(sizeof(ExamQuestion) * PRACTICE_MAX_QUESTIONS);
    if(!resp || !qs){
        free(resp);
        free(qs);
        term_error("Hết bộ nhớ.");
        return 0;
    }

    int result = 0;
    int code = client_request(sockfd, OP_PRACTICE_REQ, payload, resp, MAX_PAYLOAD_SIZE + 1);
    if(code < 0){
        result = -1;
        goto done;
    }
    if(code != ST_OK){
        print_result(code, resp);
        goto done;
    }

    int duration;
    int n = exam_parse_questions(resp, qs, PRACTICE_MAX_QUESTIONS, &duration);
    if(n <= 0){
        term_error("Đề nhận từ server không hợp lệ.");
        goto done;
    }

    /* 2. Làm bài */
    char answers[PRACTICE_MAX_QUESTIONS + 1];
    ExamOutcome outcome = exam_run(qs, n, duration, answers);
    if(outcome == EXAM_EOF) printf("\nKhông còn dữ liệu nhập, nộp phần bài đã làm.\n");

    /* 3. Nộp bài */
    code = client_request(sockfd, OP_PRACTICE_SUBMIT, answers, resp, MAX_PAYLOAD_SIZE + 1);
    if(code < 0){
        result = -1;
        goto done;
    }
    if(code != ST_OK){
        print_result(code, resp);
        goto done;
    }

    /* 4. Kết quả: "100|<điểm>|<tổng>|<đáp án đúng>" */
    int score = 0, total = 0;
    char key[PRACTICE_MAX_QUESTIONS + 1] = "";
    if(sscanf(resp, "%*d|%d|%d|%20[A-D]", &score, &total, key) != 3 ||
       total != n || (int)strlen(key) != n){
        term_error("Kết quả nhận từ server không hợp lệ: %s", resp);
        goto done;
    }

    term_title("========== KẾT QUẢ: %d/%d câu đúng (%.1f điểm) ==========",
           score, total, total > 0 ? 10.0 * score / total : 0.0);
    for(int i = 0; i < n; i++){
        int ok = answers[i] == key[i];
        const char *mark_color = ok ? TERM_GREEN : (answers[i] == '-' ? TERM_YELLOW : TERM_RED);
        printf("  Câu %2d: bạn chọn %c, đáp án %c  %s%s%s\n", i + 1,
               answers[i] == '-' ? '-' : answers[i], key[i],
               term_c(mark_color),
               ok ? "[ĐÚNG]" : (answers[i] == '-' ? "[BỎ TRỐNG]" : "[SAI]"),
               term_c(TERM_RESET));
        if(!ok) printf("          %s\n", qs[i].content);
    }

done:
    free(resp);
    free(qs);
    return result;
}
