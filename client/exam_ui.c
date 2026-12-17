#include "exam_ui.h"
#include "protocol.h"
#include "term.h"
#include "text.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

int exam_parse_questions(const char *payload, ExamQuestion *out, int max, int *duration_sec){
    char buf[MAX_PAYLOAD_SIZE + 1], *save, *fields[6];
    snprintf(buf, sizeof(buf), "%s", payload);

    char *line = strtok_r(buf, "\n", &save);
    int n;
    if(!line || !split_fields(line, fields, 3) || !parse_int(fields[1], 1, max, &n) ||
       !parse_int(fields[2], 1, MAX_EXAM_SECONDS, duration_sec))
        return -1;
    for(int i = 0; i < n; i++){
        line = strtok_r(NULL, "\n", &save);
        if(!line || !split_fields(line, fields, 6)) return -1;
        snprintf(out[i].content, sizeof(out[i].content), "%s", fields[1]);
        for(int k = 0; k < 4; k++)
            snprintf(out[i].options[k], sizeof(out[i].options[k]), "%s", fields[2 + k]);
    }
    return n;
}

static const int WARN_MARKS[] = {300, 60, 30, 10};      // Số giây còn lại
#define WARN_COUNT ((int)(sizeof(WARN_MARKS) / sizeof(WARN_MARKS[0])))

typedef struct {
    time_t deadline;
    int next_warn;
    int (*should_stop)(void);
} Timer;

typedef enum { READ_OK, READ_TOO_LONG, READ_EOF, READ_TIME_UP, READ_STOPPED } ReadResult;

static int time_left(const Timer *t){
    time_t now = time(NULL);
    return now < t->deadline ? (int)(t->deadline - now) : 0;
}

static void check_warnings(Timer *t){
    int left = time_left(t), warned = 0;
    while(t->next_warn < WARN_COUNT && left <= WARN_MARKS[t->next_warn]){
        t->next_warn++;
        warned = 1;
    }
    if(warned && left > 0){
        printf("\n");
        term_warn("Còn %d phút %02d giây!", left / 60, left % 60);
    }
}

/* fgets() chặn vô hạn nên dùng select() chờ từng giây để kịp kiểm tra đồng hồ và tin từ server */
static ReadResult read_line_timed(char *buf, size_t cap, Timer *t){
    size_t len = 0;
    int too_long = 0;
    for(;;){
        if(t->should_stop && t->should_stop()) return READ_STOPPED;
        if(time_left(t) == 0) return READ_TIME_UP;
        check_warnings(t);

        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(STDIN_FILENO, &readable);
        struct timeval one_second = { .tv_sec = 1 };
        if(select(STDIN_FILENO + 1, &readable, NULL, NULL, &one_second) <= 0) continue;

        char c;
        if(read(STDIN_FILENO, &c, 1) <= 0) return READ_EOF;
        if(c == '\n') break;
        if(c == '\r') continue;
        if(len + 1 < cap) buf[len++] = c;
        else too_long = 1;
    }
    buf[len] = '\0';
    return too_long ? READ_TOO_LONG : READ_OK;
}

static int count_answered(const char *answers){
    int n = 0;
    for(; *answers; answers++) n += *answers != ANSWER_BLANK;
    return n;
}

static void show_question(const ExamQuestion *q, int index, int n,
                          const char *answers, const Timer *t){
    int left = time_left(t);
    term_title("----- Câu %d/%d -----  [Còn %02d:%02d]  [Đã làm %d/%d]", index + 1, n,
               left / 60, left % 60, count_answered(answers), n);
    printf("%s\n", q->content);
    for(int k = 0; k < 4; k++)
        printf(" %s%c. %s\n", answers[index] == 'A' + k ? "*" : " ", 'A' + k, q->options[k]);
}

static void show_overview(const char *answers, int n){
    term_title("----- TỔNG QUAN: đã làm %d/%d câu -----", count_answered(answers), n);
    for(int i = 0; i < n; i++)
        printf("  %2d[%c]%s", i + 1, answers[i], (i + 1) % 10 == 0 || i == n - 1 ? "\n" : "");
}

ExamOutcome exam_run(const ExamQuestion *questions, int n, int duration_sec,
                     char *answers, int (*should_stop)(void)){
    memset(answers, ANSWER_BLANK, (size_t)n);
    answers[n] = '\0';
    Timer timer = { time(NULL) + duration_sec, 0, should_stop };
    while(timer.next_warn < WARN_COUNT && WARN_MARKS[timer.next_warn] >= duration_sec)
        timer.next_warn++;                  // Bài 60 giây thì không báo "còn 5 phút"

    term_title("========== BẮT ĐẦU LÀM BÀI: %d câu, %d phút %02d giây ==========",
               n, duration_sec / 60, duration_sec % 60);
    printf("Lệnh: A-D chọn đáp án | - xóa | n/p câu sau/trước | <số> nhảy tới câu"
           " | l tổng quan | s nộp bài\n");

    int current = 0, confirming = 0;        // confirming: đang hỏi "Nộp bài ngay?"
    for(;;){
        if(confirming){
            printf("Đã làm %d/%d câu, câu bỏ trống tính là sai. Nộp bài ngay? (y/n): ",
                   count_answered(answers), n);
        } else {
            show_question(&questions[current], current, n, answers, &timer);
            printf("> ");
        }
        fflush(stdout);

        char line[64];
        ReadResult rc = read_line_timed(line, sizeof(line), &timer);
        if(rc == READ_STOPPED) return EXAM_STOPPED;
        if(rc == READ_EOF)     return EXAM_EOF;
        if(rc == READ_TIME_UP){
            printf("\n");
            term_warn("HẾT GIỜ! Bài làm được nộp tự động.");
            return EXAM_TIME_UP;
        }
        char *cmd = trim(line);
        char c = strlen(cmd) == 1 ? (char)toupper((unsigned char)cmd[0]) : '\0';
        int number;

        if(confirming){
            if(c == 'Y') return EXAM_SUBMITTED;
            confirming = 0;
        }
        else if(rc == READ_OK && cmd[0] == '\0') continue;
        else if(rc == READ_OK && parse_int(cmd, 1, n, &number)) current = number - 1;
        else if(c >= 'A' && c <= 'D'){
            answers[current] = c;
            if(current < n - 1) current++;
        }
        else if(c == ANSWER_BLANK) answers[current] = ANSWER_BLANK;
        else if(c == 'N') current += current < n - 1;
        else if(c == 'P') current -= current > 0;
        else if(c == 'L') show_overview(answers, n);
        else if(c == 'S') confirming = 1;
        else term_error("Không hợp lệ. Gõ A-D, -, n, p, l, s hoặc số câu từ 1 đến %d.", n);
    }
}
