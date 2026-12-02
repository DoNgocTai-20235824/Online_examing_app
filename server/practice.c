#include "practice.h"
#include "protocol.h"
#include "status.h"
#include "grade.h"
#include "db/db_query.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

/* Gửi phản hồi ngắn dạng "<mã>|<thông báo>" */
static void send_status(ClientSession *s, uint16_t op, int code, const char *text){
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "%d|%s", code, text);
    if(n < 0) return;
    if((size_t)n >= sizeof(buf)) n = (int)sizeof(buf) - 1;
    reply(s, op, buf, (uint32_t)n);
}

/* Chuỗi chỉ gồm chữ số, giá trị trong [min, max] */
static int parse_count(const char *text, int min, int max, int *out){
    if(!text[0] || strlen(text) > 3) return 0;
    int v = 0;
    for(const char *p = text; *p; p++){
        if(*p < '0' || *p > '9') return 0;
        v = v * 10 + (*p - '0');
    }
    if(v < min || v > max) return 0;
    *out = v;
    return 1;
}

/* Tách payload thành số câu và mức độ (NULL = mọi mức độ). */
static int parse_practice_payload(const char *payload, int *count, const char **difficulty){
    *count = PRACTICE_DEFAULT_QUESTIONS;
    *difficulty = NULL;

    char buf[32];
    size_t len = payload ? strnlen(payload, sizeof(buf)) : 0;
    if(len == 0) return 1;                  // Payload rỗng -> mặc định
    if(len >= sizeof(buf)) return 0;
    memcpy(buf, payload, len + 1);

    char *diff = strchr(buf, '|');
    if(diff) *diff++ = '\0';

    if(buf[0] && !parse_count(buf, 1, PRACTICE_MAX_QUESTIONS, count)) return 0;

    if(diff && diff[0] && strcmp(diff, "all") != 0){
        if(strcmp(diff, "easy") == 0)        *difficulty = "easy";
        else if(strcmp(diff, "medium") == 0) *difficulty = "medium";
        else if(strcmp(diff, "hard") == 0)   *difficulty = "hard";
        else return 0;
    }
    return 1;
}

/* Chép src vào dst, thay ký tự phân tách của giao thức ('|', '\n', '\r')
   để một trường không thể làm vỡ định dạng dòng. */
static void copy_field(char *dst, size_t cap, const char *src){
    size_t i = 0;
    for(; src[i] && i + 1 < cap; i++){
        char c = src[i];
        dst[i] = (c == '|') ? '/' : (c == '\n' || c == '\r') ? ' ' : c;
    }
    dst[i] = '\0';
}

void handle_practice_req(ClientSession *s, const char *payload){
    int count;
    const char *difficulty;
    if(!parse_practice_payload(payload, &count, &difficulty)){
        send_status(s, OP_PRACTICE_REQ, ST_BAD_REQUEST, "Expected [count][|easy|medium|hard|all]");
        return;
    }

    Question qs[PRACTICE_MAX_QUESTIONS];
    int got = db_get_random_questions(count, difficulty, qs);
    if(got < 0){
        send_status(s, OP_PRACTICE_REQ, ST_UNKNOWN_ERROR, "Server error");
        return;
    }

    /* Đóng gói từng câu; dừng lại nếu gói vượt MAX_PAYLOAD_SIZE
       (chừa chỗ cho dòng đầu "100|<n>|<duration>\n"). */
    char body[MAX_PAYLOAD_SIZE + 1];
    size_t body_len = 0;
    const size_t body_cap = MAX_PAYLOAD_SIZE - 32;
    int sent = 0;
    for(int i = 0; i < got; i++){
        char content[MAX_TEXT_LEN], opt[4][MAX_OPTION_LEN];
        copy_field(content, sizeof(content), qs[i].content);
        for(int k = 0; k < 4; k++)
            copy_field(opt[k], sizeof(opt[k]), qs[i].options[k]);

        char line[MAX_TEXT_LEN + 4 * MAX_OPTION_LEN + 32];
        int n = snprintf(line, sizeof(line), "%d|%s|%s|%s|%s|%s\n",
                         qs[i].id, content, opt[0], opt[1], opt[2], opt[3]);
        if(n < 0 || (size_t)n >= sizeof(line) || body_len + (size_t)n > body_cap)
            break;
        memcpy(body + body_len, line, (size_t)n);
        body_len += (size_t)n;

        s->practice.qids[sent] = qs[i].id;
        s->practice.answers[sent] = qs[i].answer;
        sent++;
    }
    body[body_len] = '\0';

    if(sent == 0){
        s->practice.active = 0;
        send_status(s, OP_PRACTICE_REQ, ST_UNKNOWN_ERROR, "No questions available");
        return;
    }

    int duration = sent * PRACTICE_SEC_PER_QUESTION;
    s->practice.active = 1;
    s->practice.count = sent;
    s->practice.deadline = time(NULL) + duration;

    char resp[MAX_PAYLOAD_SIZE + 1];
    int resp_len = snprintf(resp, sizeof(resp), "%d|%d|%d\n%s",
                            ST_OK, sent, duration, body);
    if(resp_len < 0 || resp_len > MAX_PAYLOAD_SIZE){
        s->practice.active = 0;
        send_status(s, OP_PRACTICE_REQ, ST_UNKNOWN_ERROR, "Server error");
        return;
    }
    reply(s, OP_PRACTICE_REQ, resp, (uint32_t)resp_len);

    printf("[PRACTICE] %s user=%s nhan %d cau (%s), thoi gian %ds\n",
           s->ip, s->username, sent, difficulty ? difficulty : "all", duration);
}

void handle_practice_submit(ClientSession *s, const char *payload){
    PracticeState *p = &s->practice;

    // 1. Phải có lượt luyện tập đang mở (đã xin đề và chưa nộp)
    if(!p->active){
        send_status(s, OP_PRACTICE_SUBMIT, ST_SUBMIT_REJECTED, "No active practice");
        return;
    }

    // 2. Kiểm tra hạn nộp; quá hạn thì kết thúc lượt, không chấm
    time_t now = time(NULL);
    if(now > p->deadline + PRACTICE_GRACE_SEC){
        p->active = 0;
        send_status(s, OP_PRACTICE_SUBMIT, ST_SUBMIT_REJECTED, "Time is up");
        printf("[PRACTICE] %s user=%s nop tre %lds -> tu choi\n",
               s->ip, s->username, (long)(now - p->deadline));
        return;
    }

    // 3. Chấm bằng grade() dùng chung; sai định dạng thì cho nộp lại
    int score = grade(p->answers, payload, p->count);
    if(score < 0){
        char msg[64];
        snprintf(msg, sizeof(msg), "Expected %d answers (A-D or -)", p->count);
        send_status(s, OP_PRACTICE_SUBMIT, ST_BAD_REQUEST, msg);
        return;
    }

    // 4. Trả điểm kèm đáp án đúng để client hiển thị phần chữa bài
    char key[PRACTICE_MAX_QUESTIONS + 1];
    memcpy(key, p->answers, (size_t)p->count);
    key[p->count] = '\0';

    char resp[64];
    int n = snprintf(resp, sizeof(resp), "%d|%d|%d|%s", ST_OK, score, p->count, key);
    p->active = 0;          // Mỗi đề chỉ được nộp một lần
    if(n < 0 || (size_t)n >= sizeof(resp)){
        send_status(s, OP_PRACTICE_SUBMIT, ST_UNKNOWN_ERROR, "Server error");
        return;
    }
    reply(s, OP_PRACTICE_SUBMIT, resp, (uint32_t)n);

    printf("[PRACTICE] %s user=%s nop bai: %d/%d\n", s->ip, s->username, score, p->count);
}
