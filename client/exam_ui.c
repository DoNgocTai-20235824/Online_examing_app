#include "exam_ui.h"
#include "protocol.h"
#include "term.h"
#include "text.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

int exam_parse_questions(const char *payload, ExamQuestion *out, int max,
                         int *duration_sec, char *answers, int *room_id){
    char buf[MAX_PAYLOAD_SIZE + 1], *save, *fields[7];
    snprintf(buf, sizeof(buf), "%s", payload);

    char *line = strtok_r(buf, "\n", &save);
    int n;
    if(!line) return -1;
    int columns = count_fields(line);
    if(room_id ? (columns != 4 && columns != 5) : columns != 3) return -1;
    if(!split_fields(line, fields, columns) ||
       strcmp(fields[0], "100") != 0 || !parse_int(fields[1], 1, max, &n) ||
       !parse_int(fields[2], 1, MAX_EXAM_SECONDS, duration_sec) ||
       (room_id && !parse_int(fields[3], 1, INT_MAX, room_id)))
        return -1;
    if(columns == 5){
        if(!valid_answers(fields[4], n)) return -1;
        memcpy(answers, fields[4], (size_t)n + 1);
    } else {
        memset(answers, ANSWER_BLANK, (size_t)n);
        answers[n] = '\0';
    }
    for(int i = 0; i < n; i++){
        line = strtok_r(NULL, "\n", &save);
        if(!line || !split_fields(line, fields, 7)) return -1;
        snprintf(out[i].topic, sizeof(out[i].topic), "%s", fields[1]);
        snprintf(out[i].content, sizeof(out[i].content), "%s", fields[2]);
        for(int k = 0; k < 4; k++)
            snprintf(out[i].options[k], sizeof(out[i].options[k]), "%s", fields[3 + k]);
    }
    return strtok_r(NULL, "\n", &save) ? -1 : n;
}

static const int WARN_MARKS[] = {300, 60, 30, 10};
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
    printf("Lĩnh vực: %s\n%s\n", q->topic[0] ? q->topic : "Khác", q->content);
    for(int k = 0; k < 4; k++)
        printf(" %s%c. %s\n", answers[index] == 'A' + k ? "*" : " ", 'A' + k, q->options[k]);
}

static void show_overview(const char *answers, int n){
    term_title("----- TỔNG QUAN: đã làm %d/%d câu -----", count_answered(answers), n);
    for(int i = 0; i < n; i++)
        printf("  %2d[%c]%s", i + 1, answers[i], (i + 1) % 10 == 0 || i == n - 1 ? "\n" : "");
}

/* Nhắc khi tới câu cuối hoặc khi nộp bài mà vẫn còn câu bỏ trống */
static void show_unanswered(const char *answers, int n){
    printf("\n");
    term_warn("Bạn còn %d câu chưa làm, bỏ trống sẽ tính là sai:", n - count_answered(answers));
    for(int i = 0; i < n; i++)
        if(answers[i] == ANSWER_BLANK) printf(" %d", i + 1);
    printf("\n");
}

static void choice_line(int selected, const char *text){
    term_frame_line(selected ? LINE_FOCUS : LINE_KEEP, selected ? TERM_REVERSE : "", "%s", text);
}

static void pad_rows(int rows){
    while(rows-- > 0) term_frame_line(LINE_EXTRA, "", " ");
}

#define OPTION_LEN (sizeof(((ExamQuestion *)0)->options[0]) + 16)

static void option_text(const ExamQuestion *q, int k, char answer, char out[OPTION_LEN]){
    snprintf(out, OPTION_LEN, "  %s %c. %s  ", answer == 'A' + k ? "●" : "○", 'A' + k, q->options[k]);
}

static int option_rows(const ExamQuestion *q){
    char text[OPTION_LEN];
    int rows = 0;
    for(int k = 0; k < 4; k++){
        option_text(q, k, ANSWER_BLANK, text);
        rows += term_text_rows(text);
    }
    return rows;
}

static const char *clock_style(int left){
    return term_c(left <= 30 ? TERM_BOLD TERM_RED : TERM_BOLD TERM_CYAN);
}

/* Mọi câu đều chừa chỗ bằng câu dài nhất để đáp án luôn nằm ở một vị trí khi sang câu khác */
static void draw_question(const ExamQuestion *questions, int index, int n, const char *answers,
                          int last, const Timer *t){
    const ExamQuestion *q = &questions[index];
    int left = time_left(t), question_space = 0, option_space = 0;
    for(int i = 0; i < n; i++){
        int rows = term_text_rows(questions[i].content), options = option_rows(&questions[i]);
        if(rows > question_space)  question_space = rows;
        if(options > option_space) option_space = options;
    }
    term_frame_begin();
    term_frame_line(LINE_KEEP, clock_style(left), "Câu %d/%d     Đã làm %d/%d     Còn %02d:%02d",
                    index + 1, n, count_answered(answers), n, left / 60, left % 60);
    term_frame_rule();
    term_frame_line(LINE_EXTRA, term_c(TERM_DIM), "%s", q->topic[0] ? q->topic : "Khác");
    term_frame_line(LINE_KEEP, term_c(TERM_BOLD), "%s", q->content);
    pad_rows(question_space - term_text_rows(q->content));
    term_frame_line(LINE_SPACER, "", " ");
    for(int k = 0; k < 4; k++){
        char text[OPTION_LEN];
        option_text(q, k, answers[index], text);
        choice_line(answers[index] == 'A' + k, text);
    }
    pad_rows(option_space - option_rows(q));
    term_frame_rule();
    char chosen[2] = { answers[index] == ANSWER_BLANK ? '\0' : answers[index], '\0' };
    term_frame_input(chosen, last ? "Bấm A B C D để chọn, Enter để nộp bài"
                                  : "Bấm A B C D để chọn, Enter để sang câu sau");
    if(!last) term_frame_line(LINE_HINT, term_c(TERM_DIM), "Muốn nộp sớm thì bấm S");
    else      pad_rows(1);
    term_frame_end();
}

static void draw_confirm(const char *answers, int n, int row, const Timer *t){
    int left = time_left(t), missing = n - count_answered(answers);
    term_frame_begin();
    term_frame_line(LINE_KEEP, clock_style(left), "NỘP BÀI   Còn %02d:%02d", left / 60, left % 60);
    term_frame_line(LINE_SPACER, "", " ");
    if(missing){
        char list[MAX_EXAM_QUESTIONS * 4] = "";
        size_t len = 0;
        for(int i = 0; i < n; i++)
            if(answers[i] == ANSWER_BLANK) text_append(list, sizeof(list), &len, " %d", i + 1);
        term_frame_line(LINE_KEEP, term_c(TERM_YELLOW), "Bạn còn %d câu chưa làm, bỏ trống sẽ tính là sai:%s",
                        missing, list);
    }
    else term_frame_line(LINE_KEEP, "", "Bạn đã làm hết %d/%d câu.", n, n);
    term_frame_line(LINE_SPACER, "", " ");
    choice_line(row == 0, row == 0 ? " > Nộp bài " : "   Nộp bài ");
    choice_line(row == 1, missing ? row ? " > Làm tiếp câu còn thiếu " : "   Làm tiếp câu còn thiếu "
                                  : row ? " > Xem lại bài " : "   Xem lại bài ");
    term_frame_line(LINE_SPACER, "", " ");
    term_frame_line(LINE_HINT, term_c(TERM_DIM), "↑ ↓: chọn   Enter: đồng ý");
    term_frame_end();
}

/* Câu kế tiếp, hoặc n nếu đã hết. Khi làm bù thì chỉ dừng ở các câu còn trống */
static int next_question(const char *answers, int n, int current, int only_blank){
    do current++; while(only_blank && current < n && answers[current] != ANSWER_BLANK);
    return current;
}

/* Làm bài bằng từng phím. A-D, 1-4 hoặc ↑ ↓ chỉ đổi đáp án của câu đang xem; chỉ Enter và
   ← → mới chuyển câu, nên không thể vô tình trả lời câu chưa đọc. Vẽ lại mỗi giây để đồng hồ chạy. */
static ExamOutcome run_with_keys(const ExamQuestion *questions, int n, char *answers,
                                 int (*save)(const char *), Timer *t){
    int current = 0, confirming = 0, row = 0, only_blank = 0;
    while(current < n - 1 && answers[current] != ANSWER_BLANK) current++;
    for(;;){
        if(t->should_stop && t->should_stop()) return EXAM_STOPPED;
        if(time_left(t) == 0) return EXAM_TIME_UP;
        int next = next_question(answers, n, current, only_blank);
        if(confirming) draw_confirm(answers, n, row, t);
        else           draw_question(questions, current, n, answers, next == n, t);

        int key = term_read_key(1000);
        const char *blank = strchr(answers, ANSWER_BLANK);
        if(key == KEY_EOF) return EXAM_EOF;
        if(confirming){
            if(key == KEY_UP || key == KEY_DOWN) row = !row;
            if(key == KEY_LEFT) confirming = 0;
            if(key != '\n') continue;
            if(row == 0) return EXAM_SUBMITTED;
            confirming = 0;
            only_blank = blank != NULL;
            current = blank ? (int)(blank - answers) : 0;
            continue;
        }
        char chosen = answers[current];
        int letter = key < 128 ? toupper(key) : 0;
        if(letter >= 'A' && letter <= 'D') chosen = (char)letter;
        else if(key >= '1' && key <= '4') chosen = (char)('A' + key - '1');
        else if(key == KEY_DOWN)   chosen = chosen == ANSWER_BLANK || chosen == 'D' ? 'A' : (char)(chosen + 1);
        else if(key == KEY_UP)     chosen = chosen == ANSWER_BLANK || chosen == 'A' ? 'D' : (char)(chosen - 1);
        else if(key == KEY_DELETE) chosen = ANSWER_BLANK;
        else if(key == KEY_LEFT || key == KEY_RIGHT){
            int target = current + (key == KEY_RIGHT ? 1 : -1);
            if(target >= 0 && target < n) current = target;
            continue;
        }
        else if(key == '\n' && next < n){
            current = next;
            continue;
        }
        else if(key == '\n' || letter == 'S'){
            confirming = 1;
            row = blank != NULL;            // Còn câu trống thì trỏ sẵn "Làm tiếp"
            continue;
        }
        else continue;
        if(chosen != answers[current]){
            answers[current] = chosen;
            if(save && save(answers) != 0) return EXAM_STOPPED;
        }
    }
}

ExamOutcome exam_run(const ExamQuestion *questions, int n, int duration_sec,
                     char *answers, int (*should_stop)(void), int (*save)(const char *)){
    Timer timer = { time(NULL) + duration_sec, 0, should_stop };
    while(timer.next_warn < WARN_COUNT && WARN_MARKS[timer.next_warn] >= duration_sec)
        timer.next_warn++;

    if(term_interactive()){
        term_raw_begin();
        term_ignore_wheel();
        tcflush(STDIN_FILENO, TCIFLUSH);        // Phím bấm thừa trước đó không được tính là đáp án
        ExamOutcome outcome = run_with_keys(questions, n, answers, save, &timer);
        term_raw_end();
        if(outcome == EXAM_TIME_UP) term_warn("HẾT GIỜ! Bài làm được nộp tự động.");
        return outcome;
    }

    term_title("========== BẮT ĐẦU LÀM BÀI: %d câu, %d phút %02d giây ==========",
               n, duration_sec / 60, duration_sec % 60);
    printf("Lệnh: A-D chọn đáp án | - xóa | n/p câu sau/trước | <số> nhảy tới câu"
           " | l tổng quan | s nộp bài\n");

    int current = 0, confirming = 0;
    if(save){
        printf("Mỗi lần chọn hoặc xóa đáp án, bài làm sẽ được lưu trên server.\n");
        int done = count_answered(answers);
        if(done){
            term_ok("Đã khôi phục %d/%d câu đã làm.", done, n);
            while(current < n - 1 && answers[current] != ANSWER_BLANK) current++;
        }
    }
    for(;;){
        if(confirming){
            int done = count_answered(answers);
            if(done == n) printf("\nBạn đã làm hết %d/%d câu. Gõ y để nộp bài, n để xem lại: ", done, n);
            else printf("Gõ y để vẫn nộp bài, n để làm tiếp, hoặc số câu để quay lại làm: ");
        } else {
            show_question(&questions[current], current, n, answers, &timer);
            printf("Chọn A-D, hoặc s để nộp bài: ");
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
            if(c == 'S') continue;
            confirming = 0;                 // Gõ lệnh khác (A-D, số câu...) thì làm theo lệnh đó
            if(c == 'N') continue;
        }
        if(rc == READ_OK && cmd[0] == '\0') continue;
        else if(rc == READ_OK && parse_int(cmd, 1, n, &number)) current = number - 1;
        else if((c >= 'A' && c <= 'D') || c == ANSWER_BLANK){
            int before = count_answered(answers);
            if(answers[current] != c){
                answers[current] = c;
                if(save && save(answers) != 0) return EXAM_STOPPED;
            }
            int done = count_answered(answers);
            if(done == n && before < n) confirming = 1;     // Vừa làm xong câu còn thiếu cuối cùng
            else if(c != ANSWER_BLANK && current == n - 1 && done < n){
                show_unanswered(answers, n);
                printf("Gõ số câu để quay lại làm, hoặc s để nộp bài.\n");
            }
            if(c != ANSWER_BLANK && current < n - 1) current++;
        }
        else if(c == 'N') current += current < n - 1;
        else if(c == 'P') current -= current > 0;
        else if(c == 'L') show_overview(answers, n);
        else if(c == 'S'){
            if(count_answered(answers) < n) show_unanswered(answers, n);
            confirming = 1;
        }
        else term_error("Không hợp lệ. Gõ A-D, -, n, p, l, s hoặc số câu từ 1 đến %d.", n);
    }
}
