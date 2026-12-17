#include "ui.h"
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include <stdio.h>
#include <string.h>

/* resp: "100|số câu đúng|tổng|đáp án đúng" */
static void show_practice_result(const char *resp, const ExamQuestion *questions, int n,
                                 const char *answers){
    int score, total;
    char key[MAX_PRACTICE_QUESTIONS + 1];
    if(sscanf(resp, "%*d|%d|%d|%20[A-D]", &score, &total, key) != 3 ||
       total != n || (int)strlen(key) != n){
        term_error("Kết quả nhận từ server không hợp lệ.");
        return;
    }
    term_title("========== KẾT QUẢ: đúng %d/%d câu ==========", score, total);
    for(int i = 0; i < n; i++){
        int blank = answers[i] == ANSWER_BLANK, ok = answers[i] == key[i];
        printf("  Câu %2d: bạn chọn %c, đáp án %c  %s%s%s\n", i + 1, answers[i], key[i],
               term_c(ok ? TERM_GREEN : blank ? TERM_YELLOW : TERM_RED),
               ok ? "[ĐÚNG]" : blank ? "[BỎ TRỐNG]" : "[SAI]", term_c(TERM_RESET));
        if(!ok) printf("          %s\n", questions[i].content);
    }
}

int ui_practice(void){
    static const char *levels[] = {"all", "easy", "medium", "hard"};
    int count, level;
    term_title("----- LUYỆN TẬP -----");
    if(input_int("Số câu hỏi (1-20, Enter = 10): ", 1, MAX_PRACTICE_QUESTIONS, 10, &count) != 0 ||
       input_int("Độ khó: 1. Dễ  2. Trung bình  3. Khó  0. Tất cả (Enter = tất cả): ",
                 0, 3, 0, &level) != 0)
        return UI_OK;

    char payload[32], resp[MAX_PAYLOAD_SIZE + 1];
    snprintf(payload, sizeof(payload), "%d|%s", count, levels[level]);
    int code = client_request(OP_PRACTICE_REQ, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code != ST_OK){
        ui_print_response(code, resp);
        return UI_OK;
    }
    ExamQuestion questions[MAX_PRACTICE_QUESTIONS];
    int duration;
    int n = exam_parse_questions(resp, questions, MAX_PRACTICE_QUESTIONS, &duration);
    if(n < 0){
        term_error("Đề nhận từ server không hợp lệ.");
        return UI_OK;
    }

    char answers[MAX_PRACTICE_QUESTIONS + 1];
    exam_run(questions, n, duration, answers, NULL);
    code = client_request(OP_PRACTICE_SUBMIT, answers, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK) show_practice_result(resp, questions, n, answers);
    else              ui_print_response(code, resp);
    return UI_OK;
}
