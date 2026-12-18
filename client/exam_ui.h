#ifndef EXAM_UI_H
#define EXAM_UI_H

typedef struct {
    char topic[64];
    char content[512];
    char options[4][256];
} ExamQuestion;

typedef enum {
    EXAM_SUBMITTED,
    EXAM_TIME_UP,
    EXAM_EOF,
    EXAM_STOPPED                // should_stop() báo dừng: server đã thu bài hoặc mất kết nối
} ExamOutcome;

/* Khởi tạo answers (max + 1 byte) từ bản nháp hoặc điền '-'.
   Truyền NULL cho room_id khi luyện tập. Đề thi theo phòng phải có mã phòng.
   @return Số câu; -1 nếu đề sai định dạng */
int exam_parse_questions(const char *payload, ExamQuestion *out, int max,
                         int *duration_sec, char *answers, int *room_id);

/* answers đã khởi tạo khi đọc đề. Hai hàm có thể NULL khi luyện tập.
   should_stop được hỏi mỗi giây, save trả khác 0 khi không thể tiếp tục. */
ExamOutcome exam_run(const ExamQuestion *questions, int n, int duration_sec,
                     char *answers, int (*should_stop)(void), int (*save)(const char *));

#endif
