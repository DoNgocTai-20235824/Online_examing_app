#include "ui.h"
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define RESULT_WAIT_MS 5000

#define WAIT_STEP_MS 200

typedef struct {
    const char *title;
    int width;
} Column;

#define MAX_COLUMNS 6

static char   g_table[512 * 1024];
static size_t g_table_len;

#define table_add(...) text_append(g_table, sizeof(g_table), &g_table_len, __VA_ARGS__)

/* Đếm theo ký tự UTF-8 vì chữ tiếng Việt chiếm nhiều byte */
static void add_cell(const char *text, int width){
    int shown = 0;
    const char *end = text;
    for(; *end; end++){
        int starts_char = ((unsigned char)*end & 0xC0) != 0x80;
        if(starts_char && shown == width) break;
        shown += starts_char;
    }
    table_add("%.*s%*s", (int)(end - text), text, width - shown + 2, "");
}

static const char *state_text(const char *state){
    if(strcmp(state, "WAITING") == 0) return "Chưa bắt đầu";
    if(strcmp(state, "RUNNING") == 0) return "Đang diễn ra";
    return "Đã kết thúc";
}

static int text_width(const char *text){
    int n = 0;
    for(; *text; text++) n += ((unsigned char)*text & 0xC0) != 0x80;
    return n;
}

#define MAX_TABLE_ROWS 4000

/* Mỗi hàng thành một nhóm "tên cột: giá trị", chỉ xuống dòng giữa hai mục */
static void add_as_list(char *const *fields, const Column *columns, int count, int width){
    int used = 0;
    for(int i = 0; i < count; i++){
        int item = text_width(columns[i].title) + 2 + text_width(fields[i]);
        if(i > 0 && used + 3 + item > width){
            table_add("\n  ");
            used = 2;
        } else if(i > 0){
            table_add("   ");
            used += 3;
        }
        table_add("%s: %s", columns[i].title, fields[i]);
        used += item;
    }
    table_add("\n\n");
}

/* Cột rộng vừa đủ nội dung; terminal vẫn hẹp hơn bảng thì xếp từng hàng theo chiều dọc */
static void show_table(const char *title, char *resp, const Column *columns, int count, int has_state){
    static char *rows[MAX_TABLE_ROWS][MAX_COLUMNS];
    int widths[MAX_COLUMNS], row_count = 0, total = 0, screen = term_width();
    strtok(resp, "\n");
    for(char *line; row_count < MAX_TABLE_ROWS && (line = strtok(NULL, "\n")) != NULL; ){
        char **fields = rows[row_count];
        if(!split_fields(line, fields, count)) continue;
        if(has_state) fields[count - 1] = (char *)state_text(fields[count - 1]);
        row_count++;
    }
    if(row_count == 0){
        term_show(title, "Chưa có dữ liệu.\n");
        return;
    }
    for(int i = 0; i < count; i++){
        widths[i] = text_width(columns[i].title);
        for(int r = 0; r < row_count; r++){
            int needed = text_width(rows[r][i]);
            if(needed > widths[i]) widths[i] = needed < columns[i].width ? needed : columns[i].width;
        }
        total += widths[i] + 2;
    }
    g_table_len = 0;
    if(total > screen){
        for(int r = 0; r < row_count; r++) add_as_list(rows[r], columns, count, screen);
    } else {
        for(int i = 0; i < count; i++) add_cell(columns[i].title, widths[i]);
        table_add("\n");
        for(int i = 0; i < total - 2; i++) table_add("─");
        table_add("\n");
        for(int r = 0; r < row_count; r++){
            for(int i = 0; i < count; i++) add_cell(rows[r][i], widths[i]);
            table_add("\n");
        }
    }
    term_show(title, g_table);
}

int ui_create_room(void){
    char name[ROOM_NAME_MAX + 2];
    int questions, duration, subject, available;
    term_title("----- TẠO PHÒNG THI -----");
    if(input_line("Tên phòng: ", name, sizeof(name)) != 0 || !valid_room_name(name)){
        term_error("Tên phòng không được để trống, dài quá %d byte hoặc chứa '|'.", ROOM_NAME_MAX);
        return UI_OK;
    }
    int chosen = ui_choose_subject(&subject);
    if(chosen <= 0) return chosen;
    if(input_int("Số câu hỏi: ", 1, MAX_EXAM_QUESTIONS, -1, &questions) != 0 ||
       input_int("Thời gian thi tính bằng giây: ", MIN_EXAM_SECONDS, MAX_EXAM_SECONDS,
                 -1, &duration) != 0)
        return UI_OK;

    char payload[ROOM_NAME_MAX + 48], resp[256];
    snprintf(payload, sizeof(payload), "%s|%d|%d|%d", name, questions, duration, subject);
    int code = client_request(OP_CREATE_ROOM, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_NOT_ENOUGH_QUESTIONS && sscanf(resp, "%*d|Available|%d", &available) == 1){
        term_warn("Môn này chỉ có %d câu. Hãy chọn ít câu hơn hoặc đổi môn.", available);
        return UI_OK;
    }
    ui_print_response(code, "Đã tạo phòng.");
    if(code == ST_OK)
        printf("Mã phòng: %s. Khi mọi người đã vào đủ, chọn mục 5 để bắt đầu thi.\n",
               strrchr(resp, '|') + 1);
    return UI_OK;
}

int ui_list_rooms(void){
    static const Column columns[] = {
        {"Mã", 5}, {"Tên phòng", 20}, {"Môn học", 16}, {"Chủ phòng", 14}, {"Số người", 8}, {"Trạng thái", 12}
    };
    char resp[MAX_PAYLOAD_SIZE + 1];
    int code = client_request(OP_LIST_ROOMS, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK) show_table("----- DANH SÁCH PHÒNG -----", resp, columns, 6, 1);
    else              ui_print_response(code, "");
    return UI_OK;
}

/* @return 1 nếu đã có mã phòng; UI_OK nếu bỏ qua; UI_DISCONNECTED */
static int choose_room(char *room_id, size_t cap){
    int id;
    if(ui_list_rooms() < 0) return UI_DISCONNECTED;
    if(input_int("Mã phòng: ", 1, INT_MAX, -1, &id) != 0) return UI_OK;
    snprintf(room_id, cap, "%d", id);
    if(term_interactive()) term_clear();    // Cất danh sách phòng để kết quả hiện trên màn hình trống
    return 1;
}

int ui_view_results(void){
    static const Column columns[] = {
        {"Thí sinh", USERNAME_MAX_LEN}, {"Đúng", 5}, {"Tổng", 5}, {"Thời điểm nộp", 19}
    };
    char room_id[16], resp[MAX_PAYLOAD_SIZE + 1];
    int chosen = choose_room(room_id, sizeof(room_id));
    if(chosen <= 0) return chosen;
    int code = client_request(OP_VIEW_RESULT, room_id, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_ROOM_BAD_STATE){
        term_error("Phòng %s chưa kết thúc nên chưa xem được kết quả.", room_id);
    } else if(code != ST_OK){
        ui_print_response(code, "");
    } else {
        char title[64];
        snprintf(title, sizeof(title), "----- KẾT QUẢ PHÒNG %s -----", room_id);
        show_table(title, resp, columns, 4, 0);
    }
    return UI_OK;
}

static int describe_result(char *payload, char *out, size_t cap){
    char *fields[4];
    int score, total, room;
    int ok = split_fields(payload, fields, 4) && strcmp(fields[0], "100") == 0 &&
             parse_int(fields[2], 1, MAX_EXAM_QUESTIONS, &total) &&
             parse_int(fields[1], 0, total, &score) && parse_int(fields[3], 1, INT_MAX, &room);
    if(ok) snprintf(out, cap, "Phòng %d đã kết thúc. Bạn đúng %d/%d câu. Xem bảng điểm ở mục 6.",
                    room, score, total);
    else   snprintf(out, cap, "Kết quả nhận từ server không hợp lệ.");
    return ok;
}

static void show_exam_result(char *payload){
    char text[NOTICE_LEN];
    if(describe_result(payload, text, sizeof(text))) term_title("%s", text);
    else                                             term_error("%s", text);
}

int ui_take_result_notice(char *notice, size_t cap){
    char result[128];
    int received = client_wait_exam_result(result, sizeof(result), 0);
    if(received == 1) describe_result(result, notice, cap);
    return received;
}

int ui_show_pending_result(void){
    char result[128];
    int received = client_wait_exam_result(result, sizeof(result), 0);
    if(received == 1) show_exam_result(result);
    return received;
}

static int submit_exam(const char *answers){
    char resp[256], result[256];
    printf("Đang nộp bài...\n");
    int code = client_request(OP_SUBMIT_EXAM, answers, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK && strcmp(resp, "100|Submitted") == 0){
        term_ok("Đã nộp bài. Bạn không thể sửa hoặc nộp lại.");
        printf("Server sẽ thông báo số câu đúng khi hết giờ thi. Bạn có thể chờ ở menu này.\n");
        return UI_SUBMITTED;
    } else if(code == ST_OK){
        term_error("Xác nhận nộp bài không hợp lệ. Hãy kiểm tra lại ở mục 8.");
    } else if(code == ST_SUBMIT_REJECTED &&
              client_wait_exam_result(result, sizeof(result), RESULT_WAIT_MS) == 1){
        term_warn("HẾT GIỜ! Server đã thu bài trước khi bài nộp tới nơi.");
        show_exam_result(result);
    } else {
        ui_print_response(code, "");
    }
    return UI_OK;
}

static int save_answers(const char *answers){
    char resp[128];
    int code = client_request(OP_SAVE_ANSWERS, answers, resp, sizeof(resp));
    if(code == ST_OK) return 0;
    if(code < 0)
        term_warn("Mất kết nối khi lưu. Đăng nhập lại và chọn mục 8 để kiểm tra bài đã lưu.");
    else if(code != ST_SUBMIT_REJECTED)
        ui_print_response(code, "");
    return -1;
}

static int take_exam(char *payload, size_t cap){
    static ExamQuestion questions[MAX_EXAM_QUESTIONS];
    char answers[MAX_EXAM_QUESTIONS + 1];
    int duration;
    int n = exam_parse_questions(payload, questions, MAX_EXAM_QUESTIONS, &duration, answers);
    if(n < 0){
        term_error("Đề thi nhận từ server không hợp lệ.");
        return UI_OK;
    }
    ExamOutcome outcome = exam_run(questions, n, duration, answers, client_exam_should_stop, save_answers);
    if(outcome == EXAM_SUBMITTED) return submit_exam(answers);
    if(outcome == EXAM_EOF){
        term_warn("Chưa nộp bài. Chọn mục 8 để tiếp tục khi còn giờ.");
        return UI_OK;
    }

    // Khi hết giờ server chấm bản đã lưu, không gửi lại một bài thứ hai.
    int received = client_wait_exam_result(payload, cap, RESULT_WAIT_MS);
    if(received < 0) return UI_DISCONNECTED;
    if(!received){
        term_warn("Chưa nhận được điểm. Kiểm tra kết quả phòng ở mục 6.");
        return UI_OK;
    }
    if(outcome == EXAM_STOPPED) term_warn("HẾT GIỜ! Server đã thu bài.");
    show_exam_result(payload);
    return UI_OK;
}

/* Điểm phòng trước tới muộn thì hiện riêng. Màn hình làm bài che mất chữ in trước đó
   nên trong terminal phải đợi làm xong mới hiện. */
static int take_new_exam(char *payload, size_t cap){
    char result[128];
    int pending = client_take_old_result(result, sizeof(result)) == 1, later = term_interactive();
    if(pending && !later) show_exam_result(result);
    int rc = take_exam(payload, cap);
    if(pending && later) show_exam_result(result);
    return rc;
}

/* Vừa chờ đề vừa đọc bàn phím để người dùng rời phòng được.
   @return 1 nếu đã có đề; UI_OK nếu đã rời hoặc phòng bị hủy; UI_DISCONNECTED */
static int wait_for_start(char *payload, size_t cap){
    printf("Đang chờ chủ phòng bắt đầu thi... Gõ q để rời phòng.\n");
    fflush(stdout);
    for(;;){
        int rc = client_wait_exam(payload, cap, WAIT_STEP_MS);
        if(rc != 0) return rc < 0 ? UI_DISCONNECTED : 1;
        if(client_room_cancelled()){
            term_warn("Chủ phòng đã hủy phòng.");
            return UI_OK;
        }
        struct pollfd keyboard = { .fd = STDIN_FILENO, .events = POLLIN };
        if(poll(&keyboard, 1, 0) <= 0) continue;

        char line[16], resp[256];
        if(term_interactive()){
            int key = term_read_key(0);
            if(key != 'q' && key != 'Q' && key != KEY_EOF) continue;
        } else {
            int input = input_line("", line, sizeof(line));
            if(input != INPUT_EOF && (input != 0 || strcasecmp(trim(line), "q") != 0)) continue;
        }
        int code = client_request(OP_LEAVE_ROOM, "", resp, sizeof(resp));
        if(code < 0) return UI_DISCONNECTED;
        if(code == ST_OK){
            term_ok("Đã rời phòng.");
            return UI_OK;
        }
        // Không rời được vì vừa bắt đầu thi hoặc phòng vừa bị hủy: vòng sau sẽ nhận tin đó
    }
}

int ui_join_room(void){
    char room_id[16], resp[256], payload[MAX_PAYLOAD_SIZE + 1];
    int chosen = choose_room(room_id, sizeof(room_id));
    if(chosen <= 0) return chosen;
    if(ui_show_pending_result() < 0) return UI_DISCONNECTED;
    int code = client_request(OP_JOIN_ROOM, room_id, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    ui_print_response(code, "Đã vào phòng.");
    if(code != ST_OK) return UI_OK;
    int rc = wait_for_start(payload, sizeof(payload));
    return rc == 1 ? take_new_exam(payload, sizeof(payload)) : rc;
}

int ui_start_exam(void){
    char resp[256], payload[MAX_PAYLOAD_SIZE + 1];
    if(ui_show_pending_result() < 0) return UI_DISCONNECTED;
    int code = client_request(OP_START_EXAM, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_NO_PERMISSION)       term_error("Chỉ người tạo phòng mới được bắt đầu thi.");
    else if(code == ST_ROOM_NOT_FOUND) term_error("Bạn chưa ở phòng nào. Hãy tạo phòng ở mục 2 trước.");
    else                               ui_print_response(code, "Bắt đầu thi.");
    if(code != ST_OK) return UI_OK;
    if(client_wait_exam(payload, sizeof(payload), -1) < 0) return UI_DISCONNECTED;
    return take_new_exam(payload, sizeof(payload));
}

int ui_resume_exam(void){
    char payload[MAX_PAYLOAD_SIZE + 1];
    if(ui_show_pending_result() < 0) return UI_DISCONNECTED;
    int code = client_request(OP_RESUME_EXAM, "", payload, sizeof(payload));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK) return take_exam(payload, sizeof(payload));
    if(code == ST_ROOM_NOT_FOUND || code == ST_ROOM_BAD_STATE)
        term_error("Bạn không có bài thi nào đang làm dở.");
    else if(code == ST_SUBMIT_REJECTED)
        term_warn("Bạn đã nộp bài hoặc hết giờ. Xem kết quả ở mục 6 sau khi phòng kết thúc.");
    else
        ui_print_response(code, "");
    return UI_OK;
}

int ui_leave_room(void){
    char resp[256];
    int code = client_request(OP_LEAVE_ROOM, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_ROOM_BAD_STATE) term_error("Bài thi đã bắt đầu nên không rời hoặc hủy phòng được.");
    else ui_print_response(code, strstr(resp, "cancelled") ? "Đã hủy phòng." : "Đã rời phòng.");
    return UI_OK;
}
