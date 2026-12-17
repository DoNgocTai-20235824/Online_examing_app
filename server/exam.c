#include "exam.h"
#include "protocol.h"
#include "status.h"
#include "text.h"
#include <string.h>

int exam_format(const Question *questions, int count, int duration_sec,
                char *out, size_t cap){
    size_t len = 0;
    int ok = text_append(out, cap, &len, "%d|%d|%d\n", ST_OK, count, duration_sec);
    for(int i = 0; i < count && ok; i++){
        const Question *q = &questions[i];
        ok = text_append(out, cap, &len, "%d|%s|%s|%s|%s|%s\n", q->id, q->content,
                         q->options[0], q->options[1], q->options[2], q->options[3]);
    }
    return ok;
}

int exam_grade(const char *correct, const char *submitted, int count){
    if(strlen(submitted) != (size_t)count) return -1;
    int score = 0;
    for(int i = 0; i < count; i++){
        char c = submitted[i];
        if(c != ANSWER_BLANK && (c < 'A' || c > 'D')) return -1;
        if(c == correct[i]) score++;
    }
    return score;
}
