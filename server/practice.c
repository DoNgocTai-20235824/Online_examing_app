#include "practice.h"
#include "exam.h"
#include "status.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

static int parse_request(const char *payload, int *count, const char **difficulty,
                         int *subject_id){
    static const char *levels[] = {"easy", "medium", "hard"};
    char buf[32], *fields[3];
    if(strlen(payload) >= sizeof(buf)) return 0;
    strcpy(buf, payload);
    int columns = count_fields(buf);
    *subject_id = ANY_SUBJECT;
    if((columns != 2 && columns != 3) || !split_fields(buf, fields, columns) ||
       !parse_int(fields[0], 1, MAX_PRACTICE_QUESTIONS, count) ||
       (columns == 3 && !parse_int(fields[2], ANY_SUBJECT, INT_MAX, subject_id))) return 0;

    *difficulty = NULL;
    if(strcmp(fields[1], "all") == 0) return 1;
    for(int i = 0; i < 3; i++)
        if(strcmp(fields[1], levels[i]) == 0) *difficulty = levels[i];
    return *difficulty != NULL;
}

void handle_practice_req(ClientSession *s, const char *payload){
    int count, subject_id;
    const char *difficulty;
    if(!parse_request(payload, &count, &difficulty, &subject_id)){
        reply_status(s, OP_PRACTICE_REQ, ST_BAD_REQUEST, "Expected count|all/easy/medium/hard");
        return;
    }

    Question questions[MAX_PRACTICE_QUESTIONS];
    char response[MAX_PAYLOAD_SIZE + 1];
    int got = db_get_random_questions(count, difficulty, subject_id, questions);
    if(got >= 0 && got < count){
        char text[64];
        snprintf(text, sizeof(text), "Available|%d", got);
        reply_status(s, OP_PRACTICE_REQ, ST_NOT_ENOUGH_QUESTIONS, text);
        return;
    }
    int duration = count * PRACTICE_SEC_PER_QUESTION;
    if(got < 0 || !exam_format(questions, count, duration, 0, response, sizeof(response))){
        reply_status(s, OP_PRACTICE_REQ, ST_UNKNOWN_ERROR, "No questions available");
        return;
    }

    PracticeState *p = &s->practice;        // Lấy đề mới thay thế lượt cũ chưa nộp
    for(int i = 0; i < got; i++) p->answers[i] = questions[i].answer;
    p->answers[got] = '\0';
    p->count = got;
    p->deadline = time(NULL) + duration;
    p->active = 1;
    reply(s, OP_PRACTICE_REQ, response);
}

void handle_practice_submit(ClientSession *s, const char *payload){
    PracticeState *p = &s->practice;
    if(!p->active || time(NULL) > p->deadline + PRACTICE_GRACE_SEC){
        p->active = 0;
        reply_status(s, OP_PRACTICE_SUBMIT, ST_SUBMIT_REJECTED, "No active practice or time is up");
        return;
    }
    int score = exam_grade(p->answers, payload, p->count);
    if(score < 0){
        reply_status(s, OP_PRACTICE_SUBMIT, ST_BAD_REQUEST, "Wrong number of answers or invalid answer");
        return;
    }
    char response[64];
    snprintf(response, sizeof(response), "%d|%d|%d|%s", ST_OK, score, p->count, p->answers);
    p->active = 0;
    reply(s, OP_PRACTICE_SUBMIT, response);
}
