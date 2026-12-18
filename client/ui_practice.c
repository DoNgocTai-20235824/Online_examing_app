#include "ui.h"
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "protocol.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

static void show_practice_result(const char *resp, const ExamQuestion *questions, int n,
                                 const char *answers){
    int score, total;
    char key[MAX_PRACTICE_QUESTIONS + 1];
    if(sscanf(resp, "%*d|%d|%d|%20[A-D]", &score, &total, key) != 3 ||
       total != n || (int)strlen(key) != n){
        term_error("Kết quả nhận từ server không hợp lệ.");
        return;
    }
    char title[96], text[MAX_PRACTICE_QUESTIONS * (sizeof(questions->content) + 128)] = "";
    size_t len = 0;
    snprintf(title, sizeof(title), "========== KẾT QUẢ: đúng %d/%d câu ==========", score, total);
    for(int i = 0; i < n; i++){
        int blank = answers[i] == ANSWER_BLANK, ok = answers[i] == key[i];
        text_append(text, sizeof(text), &len, "  Câu %2d: bạn chọn %c, đáp án %c  %s%s%s\n", i + 1, answers[i], key[i],
               term_c(ok ? TERM_GREEN : blank ? TERM_YELLOW : TERM_RED),
               ok ? "[ĐÚNG]" : blank ? "[BỎ TRỐNG]" : "[SAI]", term_c(TERM_RESET));
        if(!ok) text_append(text, sizeof(text), &len, "          %s\n", questions[i].content);
    }
    term_show(title, text);
}

int ui_practice(void){
    static const char *levels[] = {"all", "easy", "medium", "hard"};
    static const char *const level_names[] = {"0. Tất cả", "1. Dễ", "2. Trung bình", "3. Khó"};
    int count, level, subject;
    term_title("----- LUYỆN TẬP -----");
    int chosen = ui_choose_subject(&subject);
    if(chosen <= 0) return chosen;
    if(input_int("Số câu hỏi: ", 1, MAX_PRACTICE_QUESTIONS, 10, &count) != 0) return UI_OK;
    if(input_choice("Độ khó: ", level_names, 4, &level) != 0) return UI_OK;

    char payload[32], resp[MAX_PAYLOAD_SIZE + 1];
    snprintf(payload, sizeof(payload), "%d|%s|%d", count, levels[level], subject);
    int code = client_request(OP_PRACTICE_REQ, payload, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    int available;
    if(code == ST_NOT_ENOUGH_QUESTIONS && sscanf(resp, "%*d|Available|%d", &available) == 1){
        term_warn("Chỉ có %d câu phù hợp. Hãy chọn ít câu hơn, đổi độ khó hoặc đổi môn.", available);
        return UI_OK;
    }
    if(code == ST_ROOM_BAD_STATE){
        term_warn("Phòng thi của bạn đang diễn ra. Hãy chờ phòng kết thúc để luyện tập.");
        return UI_OK;
    }
    if(code != ST_OK){
        ui_print_response(code, "");
        return UI_OK;
    }
    ExamQuestion questions[MAX_PRACTICE_QUESTIONS];
    int duration;
    char answers[MAX_PRACTICE_QUESTIONS + 1];
    int n = exam_parse_questions(resp, questions, MAX_PRACTICE_QUESTIONS, &duration, answers, NULL);
    if(n != count){
        term_error("Đề nhận từ server không hợp lệ.");
        return UI_OK;
    }

    exam_run(questions, n, duration, answers, NULL, NULL);
    code = client_request(OP_PRACTICE_SUBMIT, answers, resp, sizeof(resp));
    if(code < 0) return UI_DISCONNECTED;
    if(code == ST_OK) show_practice_result(resp, questions, n, answers);
    else              ui_print_response(code, "");
    return UI_OK;
}
