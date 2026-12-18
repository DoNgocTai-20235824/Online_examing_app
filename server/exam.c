#include "exam.h"
#include "status.h"
#include "text.h"

int exam_format(const Question *questions, int count, int duration_sec, int room_id,
                char *out, size_t cap){
    size_t len = 0;
    int ok = room_id ? text_append(out, cap, &len, "%d|%d|%d|%d\n", ST_OK, count, duration_sec, room_id)
                     : text_append(out, cap, &len, "%d|%d|%d\n", ST_OK, count, duration_sec);
    for(int i = 0; i < count && ok; i++){
        const Question *q = &questions[i];
        ok = text_append(out, cap, &len, "%d|%s|%s|%s|%s|%s|%s\n", q->id, q->topic, q->content,
                         q->options[0], q->options[1], q->options[2], q->options[3]);
    }
    return ok;
}

int exam_grade(const char *correct, const char *submitted, int count){
    if(!valid_answers(submitted, count)) return -1;
    int score = 0;
    for(int i = 0; i < count; i++)
        if(submitted[i] == correct[i]) score++;
    return score;
}
