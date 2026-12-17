#include "ui.h"
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

/* Sau khi bị từ chối nộp bài (208), chờ thêm kết quả server tự chấm */
#define RESULT_WAIT_MS 4000

typedef struct {
    const char *title;
    int width;                  // Số ký tự hiển thị
} Column;

#define MAX_COLUMNS 5

/* Đếm theo ký tự UTF-8 vì chữ tiếng Việt chiếm nhiều byte */
static void print_cell(const char *text, int width){
    int shown = 0;
    for(; *text; text++){
        int starts_char = ((unsigned char)*text & 0xC0) != 0x80;
        if(starts_char && shown == width) break;
        shown += starts_char;
        putchar(*text);
    }
    printf("%*s", width - shown + 2, "");
}

static void print_table_header(const Column *columns, int count){
    for(int i = 0; i < count; i++) print_cell(columns[i].title, columns[i].width);
    printf("\n");
    for(int i = 0; i < count; i++)
        print_cell("------------------------------", columns[i].width);
    printf("\n");
}

static const char *state_text(const char *state){
    if(strcmp(state, "WAITING") == 0) return "Chưa bắt đầu";
    if(strcmp(state, "RUNNING") == 0) return "Đang diễn ra";
    return "Đã kết thúc";
}

/* resp: "100|số dòng\n" + các dòng "a|b|c...\n" */
static void print_table(char *resp, const Column *columns, int count, int has_state){
    strtok(resp, "\n");                     // Bỏ dòng đầu
    char *line = strtok(NULL, "\n");
    if(!line){
        printf("(Trống)\n");
        return;
    }
    print_table_header(columns, count);
    for(; line; line = strtok(NULL, "\n")){
        char *fields[MAX_COLUMNS];
        if(!split_fields(line, fields, count)) continue;
        for(int i = 0; i < count; i++)
            print_cell(has_state && i == count - 1 ? state_text(fields[i]) : fields[i],
                       columns[i].width);
        printf("\n");
    }
}

int ui_create_room(void){
    char name[ROOM_NAME_MAX + 2];
    int questions, duration;
    term_title("----- TẠO PHÒNG THI -----");
    if(input_line("Tên phòng: ", name, sizeof(name)) != 0 || !valid_room_name(name)){
        term_error("Tên phòng phải dài 1-%d byte và không chứa ký tự '|'.", ROOM_NAME_MAX);
        return UI_OK;
    }
    if(input_int("Số câu hỏi (1-50): ", 1, MAX_EXAM_QUESTIONS, -1, &questions) != 0 ||
       input_int("Thời gian thi (30-3600 giây): ", MIN_EXAM_SECONDS, MAX_EXAM_SECONDS,
                 -1, &duration) != 0)
        return UI_OK;

    char payload[ROOM_NAME_MAX + 32], resp[256];
    snprintf(payload, sizeof(payload), "%s|%d|%d", name, questions, duration);
    int code = client_request(OP_CREATE_ROOM, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    ui_print_response(code, resp);
    if(code == ST_OK)         // "100|Room created|<mã phòng>"
        printf("Mã phòng: %s. Khi mọi người đã vào đủ, chọn mục 5 để bắt đầu thi.\n",
               strrchr(resp, '|') + 1);
    return UI_OK;
}

int ui_list_rooms(void){
    static const Column columns[] = {
        {"Mã", 5}, {"Tên phòng", 24}, {"Chủ phòng", 16}, {"Số người", 8}, {"Trạng thái", 12}
    };
    char resp[MAX_PAYLOAD_SIZE + 1];
    int code = client_request(OP_LIST_ROOMS, "", resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    term_title("----- DANH SÁCH PHÒNG -----");
    if(code == ST_OK) print_table(resp, columns, 5, 1);
    else              ui_print_response(code, resp);
    return UI_OK;
}

/* @return 1 nếu đã có mã phòng; UI_OK nếu bỏ qua; UI_DISCONNECTED */
static int choose_room(char *room_id, size_t cap){
    int id;
    if(ui_list_rooms() < 0) return UI_DISCONNECTED;
    if(input_int("Mã phòng: ", 1, INT_MAX, -1, &id) != 0) return UI_OK;
    snprintf(room_id, cap, "%d", id);
    return 1;
}

int ui_view_results(void){
    static const Column columns[] = {
        {"Thí sinh", 20}, {"Đúng", 5}, {"Tổng", 5}, {"Thời điểm nộp", 19}
    };
    char room_id[16], resp[MAX_PAYLOAD_SIZE + 1];
    int chosen = choose_room(room_id, sizeof(room_id));
    if(chosen <= 0) return chosen;
    int code = client_request(OP_VIEW_RESULT, room_id, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_ROOM_BAD_STATE){
        term_error("Phòng %s chưa kết thúc nên chưa xem được kết quả.", room_id);
    } else if(code != ST_OK){
        ui_print_response(code, resp);
    } else {
        term_title("----- KẾT QUẢ PHÒNG %s -----", room_id);
        print_table(resp, columns, 4, 0);
    }
    return UI_OK;
}

static void show_exam_result(const char *payload){
    int score, total;
    if(sscanf(payload, "%*d|%d|%d", &score, &total) == 2)
        term_title("========== KẾT QUẢ: đúng %d/%d câu ==========", score, total);
    else
        term_error("Kết quả nhận từ server không hợp lệ.");
}

static int submit_exam(const char *answers){
    char resp[256], result[256];
    printf("Đang nộp bài...\n");
    int code = client_request(OP_SUBMIT_EXAM, answers, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK){
        show_exam_result(resp);
    } else if(code == ST_SUBMIT_REJECTED &&
              client_wait_exam_result(result, sizeof(result), RESULT_WAIT_MS) == 1){
        term_warn("HẾT GIỜ! Server đã thu bài trước khi bài nộp tới nơi.");
        show_exam_result(result);
    } else {
        ui_print_response(code, resp);
    }
    return UI_OK;
}

static int take_exam(void){
    char payload[MAX_PAYLOAD_SIZE + 1];
    printf("Đang chờ chủ phòng bắt đầu thi... (Ctrl+C để thoát)\n");
    fflush(stdout);
    if(client_wait_exam(payload, sizeof(payload)) < 0) return UI_DISCONNECTED;

    static ExamQuestion questions[MAX_EXAM_QUESTIONS];
    char answers[MAX_EXAM_QUESTIONS + 1];
    int duration;
    int n = exam_parse_questions(payload, questions, MAX_EXAM_QUESTIONS, &duration);
    if(n < 0){
        term_error("Đề thi nhận từ server không hợp lệ.");
        return UI_OK;
    }
    if(exam_run(questions, n, duration, answers, client_exam_should_stop) != EXAM_STOPPED)
        return submit_exam(answers);

    // Server đã thu bài trong lúc đang làm, hoặc mất kết nối
    if(client_wait_exam_result(payload, sizeof(payload), 0) != 1) return UI_DISCONNECTED;
    term_warn("HẾT GIỜ! Server đã thu bài.");
    show_exam_result(payload);
    return UI_OK;
}

static int enter_exam(uint16_t opcode, const char *payload){
    char resp[256];
    client_clear_pushes();
    int code = client_request(opcode, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    ui_print_response(code, resp);
    return code == ST_OK ? take_exam() : UI_OK;
}

int ui_join_room(void){
    char room_id[16];
    int chosen = choose_room(room_id, sizeof(room_id));
    return chosen <= 0 ? chosen : enter_exam(OP_JOIN_ROOM, room_id);
}

int ui_start_exam(void){
    return enter_exam(OP_START_EXAM, "");
}
