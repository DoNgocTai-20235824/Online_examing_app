/**
 * @file    exam_ui.c
 * @brief   Cài đặt màn hình làm bài (xem exam_ui.h).
 *
 * Đồng hồ đếm ngược: thay vì fgets() (chặn vô hạn), đầu vào được đọc bằng
 * select() + read() trên STDIN với thời gian chờ = thời gian còn lại, nên
 * khi hết giờ màn hình tự thoát và nộp bài dù người dùng không gõ gì.
 */
#include "exam_ui.h"
#include "protocol.h"
#include "term.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>

#define ANSWER_BLANK '-'

/* Các mốc (giây còn lại) sẽ in cảnh báo */
static const int WARN_MARKS[] = {300, 60, 30, 10};
#define WARN_COUNT ((int)(sizeof(WARN_MARKS) / sizeof(WARN_MARKS[0])))

/* ------------------------------------------------------------------
 * Tách đề từ payload của server
 * ------------------------------------------------------------------ */

/* Tách đúng `count` trường ngăn cách bởi '|' (trường cuối lấy phần còn lại) */
static int split_fields(char *line, char **fields, int count){
    for(int i = 0; i < count - 1; i++){
        fields[i] = line;
        char *sep = strchr(line, '|');
        if(!sep) return 0;
        *sep = '\0';
        line = sep + 1;
    }
    fields[count - 1] = line;
    return strchr(line, '|') == NULL;
}

int exam_parse_questions(const char *payload, ExamQuestion *out, int max,
                         int *duration_sec){
    if(!payload || !out || max <= 0 || !duration_sec) return -1;

    char buf[MAX_PAYLOAD_SIZE + 1];
    snprintf(buf, sizeof(buf), "%s", payload);

    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);
    int status, n, duration;
    if(!line || sscanf(line, "%d|%d|%d", &status, &n, &duration) != 3 ||
       n <= 0 || n > max || duration <= 0)
        return -1;

    int got = 0;
    while(got < n && (line = strtok_r(NULL, "\n", &save)) != NULL){
        char *f[6];
        if(!split_fields(line, f, 6)) return -1;
        ExamQuestion *q = &out[got];
        q->id = atoi(f[0]);
        snprintf(q->content, sizeof(q->content), "%s", f[1]);
        for(int k = 0; k < 4; k++)
            snprintf(q->options[k], sizeof(q->options[k]), "%s", f[2 + k]);
        got++;
    }
    if(got != n) return -1;
    *duration_sec = duration;
    return n;
}

/* ------------------------------------------------------------------
 * Đọc một dòng có giới hạn thời gian
 * ------------------------------------------------------------------ */

typedef struct {
    time_t deadline;
    int next_warn;      // Chỉ số mốc cảnh báo kế tiếp trong WARN_MARKS
} Timer;

static int time_left(const Timer *t){
    long left = (long)(t->deadline - time(NULL));
    return left > 0 ? (int)left : 0;
}

/* In cảnh báo khi vượt qua các mốc thời gian (mỗi mốc chỉ báo một lần) */
static void check_warnings(Timer *t, const char *prompt){
    int left = time_left(t);
    int warned = 0;
    while(t->next_warn < WARN_COUNT && left <= WARN_MARKS[t->next_warn]){
        t->next_warn++;
        warned = 1;
    }
    if(warned && left > 0){
        printf("\n");
        term_warn("Còn %d phút %02d giây!", left / 60, left % 60);
        printf("%s", prompt);
        fflush(stdout);
    }
}

/*
 * Đọc một dòng từ STDIN, chờ tối đa đến t->deadline.
 * Đọc từng byte bằng read() để không lấy lố sang dòng sau.
 * @return 0: OK; -1: dòng quá dài; -2: EOF; -3: hết giờ; -4: server kết thúc.
 */
static int read_line_timed(char *buf, size_t cap, Timer *t, const char *prompt,
                           ExamInterruptCheck should_stop, void *context){
    size_t len = 0;
    int too_long = 0;
    for(;;){
        if(should_stop && should_stop(context)) return -4;
        check_warnings(t, prompt);
        int left = time_left(t);
        if(left <= 0) return -3;

        /* Thức dậy ở mốc cảnh báo kế tiếp hoặc khi hết giờ */
        int wait = left;
        if(t->next_warn < WARN_COUNT && left > WARN_MARKS[t->next_warn])
            wait = left - WARN_MARKS[t->next_warn];
        if(should_stop && wait > 1) wait = 1;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        struct timeval tv = { .tv_sec = wait, .tv_usec = 0 };
        int r = select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv);
        if(r < 0){
            if(errno == EINTR) continue;
            return -2;
        }
        if(r == 0) continue;                // Hết thời gian chờ -> kiểm tra lại mốc

        char c;
        ssize_t got = read(STDIN_FILENO, &c, 1);
        if(got < 0){
            if(errno == EINTR) continue;
            return -2;
        }
        if(got == 0){                       // EOF (Ctrl+D)
            if(len == 0) return -2;
            break;
        }
        if(c == '\n') break;
        if(c == '\r') continue;
        if(len + 1 < cap) buf[len++] = c;
        else too_long = 1;
    }
    buf[len] = '\0';
    return too_long ? -1 : 0;
}

/* ------------------------------------------------------------------
 * Hiển thị
 * ------------------------------------------------------------------ */

static int count_answered(const char *answers, int n){
    int k = 0;
    for(int i = 0; i < n; i++)
        if(answers[i] != ANSWER_BLANK) k++;
    return k;
}

static void show_question(const ExamQuestion *qs, int n, int cur,
                          const char *answers, const Timer *t){
    int left = time_left(t);
    const ExamQuestion *q = &qs[cur];
    printf("\n%s----- Câu %d/%d -----%s  [Còn %s%02d:%02d%s]  [Đã làm %d/%d]\n",
           term_c(TERM_BOLD TERM_CYAN), cur + 1, n, term_c(TERM_RESET),
           term_c(left <= 30 ? TERM_BOLD TERM_RED : ""), left / 60, left % 60,
           term_c(left <= 30 ? TERM_RESET : ""),
           count_answered(answers, n), n);
    printf("%s\n", q->content);
    for(int k = 0; k < 4; k++)
        printf("  %c. %s\n", 'A' + k, q->options[k]);
    if(answers[cur] == ANSWER_BLANK) printf("Đáp án đã chọn: (chưa chọn)\n");
    else printf("Đáp án đã chọn: %s%c%s\n", term_c(TERM_BOLD TERM_GREEN),
                answers[cur], term_c(TERM_RESET));
}

static void show_overview(const char *answers, int n){
    term_title("----- TỔNG QUAN BÀI LÀM -----");
    for(int i = 0; i < n; i++){
        printf("  %2d[%c]", i + 1, answers[i] == ANSWER_BLANK ? ' ' : answers[i]);
        if((i + 1) % 10 == 0 || i == n - 1) printf("\n");
    }
    int blank = n - count_answered(answers, n);
    if(blank > 0){
        printf("Chưa trả lời (%d câu):", blank);
        for(int i = 0; i < n; i++)
            if(answers[i] == ANSWER_BLANK) printf(" %d", i + 1);
        printf("\n");
    } else {
        printf("Đã trả lời tất cả các câu.\n");
    }
}

/* Chuỗi chỉ gồm chữ số -> giá trị; ngược lại -1 */
static int parse_number(const char *s){
    if(!*s || strlen(s) > 4) return -1;
    int v = 0;
    for(; *s; s++){
        if(!isdigit((unsigned char)*s)) return -1;
        v = v * 10 + (*s - '0');
    }
    return v;
}

/* Bỏ khoảng trắng đầu/cuối */
static char *trim(char *s){
    while(*s == ' ' || *s == '\t') s++;
    size_t len = strlen(s);
    while(len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = '\0';
    return s;
}

/* ------------------------------------------------------------------
 * Vòng lặp làm bài
 * ------------------------------------------------------------------ */

ExamOutcome exam_run_interruptible(const ExamQuestion *qs, int n, int duration_sec,
                                   char *answers, ExamInterruptCheck should_stop,
                                   void *context){
    for(int i = 0; i < n; i++) answers[i] = ANSWER_BLANK;
    answers[n] = '\0';

    Timer t = { .deadline = time(NULL) + duration_sec, .next_warn = 0 };
    /* Bỏ qua các mốc lớn hơn thời lượng bài (vd bài 60s thì không báo "còn 5 phút") */
    while(t.next_warn < WARN_COUNT && WARN_MARKS[t.next_warn] >= duration_sec)
        t.next_warn++;

    term_title("========== BẮT ĐẦU LÀM BÀI: %d câu, %d phút %02d giây ==========",
           n, duration_sec / 60, duration_sec % 60);
    printf("Lệnh: A-D chọn đáp án | - xóa đáp án | n/p câu sau/trước | <số> nhảy tới câu\n");
    printf("      l xem tổng quan | s nộp bài sớm\n");

    const char *prompt = "> ";
    int cur = 0;
    char line[64];
    for(;;){
        show_question(qs, n, cur, answers, &t);
        printf("%s", prompt);
        fflush(stdout);

        int rc = read_line_timed(line, sizeof(line), &t, prompt,
                                 should_stop, context);
        if(rc == -4) return EXAM_SERVER_RESULT;
        if(rc == -3){
            printf("\n");
            term_warn("HẾT GIỜ! Bài làm được nộp tự động.");
            return EXAM_TIME_UP;
        }
        if(rc == -2) return EXAM_EOF;
        if(rc == -1){
            term_error("Dòng nhập quá dài (tối đa %zu ký tự).", sizeof(line) - 1);
            continue;
        }

        char *cmd = trim(line);
        if(cmd[0] == '\0') continue;

        int num = parse_number(cmd);
        if(num >= 0){
            if(num >= 1 && num <= n) cur = num - 1;
            else term_error("Không có câu %d: chỉ có câu 1 đến %d.", num, n);
            continue;
        }
        if(strlen(cmd) != 1){
            /* Vd "AB", "E5", "câu 3": báo rõ cách nhập đáp án */
            term_error("\"%.20s\" không hợp lệ. Gõ MỘT chữ A, B, C hoặc D để chọn đáp án.",
                       cmd);
            continue;
        }

        char c = (char)toupper((unsigned char)cmd[0]);
        if(c >= 'A' && c <= 'D'){
            answers[cur] = c;
            if(cur < n - 1) cur++;
            else printf("Đây là câu cuối. Gõ 'l' để xem lại hoặc 's' để nộp bài.\n");
        } else if(c == ANSWER_BLANK){
            answers[cur] = ANSWER_BLANK;
        } else if(c == 'N'){
            if(cur < n - 1) cur++;
            else printf("Đây là câu cuối.\n");
        } else if(c == 'P'){
            if(cur > 0) cur--;
            else printf("Đây là câu đầu tiên.\n");
        } else if(c == 'L'){
            show_overview(answers, n);
        } else if(c == 'S'){
            int answered = count_answered(answers, n);
            int blank = n - answered;
            const char *confirm = "Nộp bài ngay? (y/n): ";
            printf("Đã làm %d/%d câu.\n", answered, n);
            if(blank > 0){
                /* Liệt kê các câu bỏ trống để người làm quay lại nếu muốn */
                printf("%s", term_c(TERM_BOLD TERM_YELLOW));
                printf("[!] Còn %d câu chưa làm:", blank);
                int listed = 0;
                for(int i = 0; i < n && listed < 20; i++)
                    if(answers[i] == ANSWER_BLANK){
                        printf(" %d", i + 1);
                        listed++;
                    }
                if(blank > listed) printf(" ...");
                printf("%s\n", term_c(TERM_RESET));
                printf("Câu bỏ trống tính là sai. Chọn n rồi gõ số câu để quay lại làm.\n");
            }
            printf("%s", confirm);
            fflush(stdout);

            char yn[16];
            rc = read_line_timed(yn, sizeof(yn), &t, confirm,
                                 should_stop, context);
            if(rc == -4) return EXAM_SERVER_RESULT;
            if(rc == -3){
                printf("\n");
                term_warn("HẾT GIỜ! Bài làm được nộp tự động.");
                return EXAM_TIME_UP;
            }
            if(rc == -2) return EXAM_EOF;
            char *a = trim(yn);
            if(rc == 0 && (a[0] == 'y' || a[0] == 'Y') && a[1] == '\0')
                return EXAM_SUBMITTED;
            printf("Tiếp tục làm bài.\n");
        } else if(isalpha((unsigned char)c)){
            term_error("Đáp án '%c' không hợp lệ: chỉ được chọn A, B, C hoặc D.", cmd[0]);
        } else {
            term_error("Lệnh '%c' không hợp lệ.", cmd[0]);
            printf("Lệnh: A-D chọn đáp án | - xóa | n/p câu sau/trước | <số> nhảy tới câu"
                   " | l tổng quan | s nộp bài\n");
        }
    }
}

ExamOutcome exam_run(const ExamQuestion *qs, int n, int duration_sec, char *answers){
    return exam_run_interruptible(qs, n, duration_sec, answers, NULL, NULL);
}
