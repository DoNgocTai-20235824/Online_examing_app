/* Màn hình làm bài có đồng hồ đếm ngược, dùng cho luyện tập và phòng thi */
#ifndef EXAM_UI_H
#define EXAM_UI_H

typedef struct {
    char content[512];
    char options[4][256];       // Phương án A..D
} ExamQuestion;

typedef enum {
    EXAM_SUBMITTED,
    EXAM_TIME_UP,
    EXAM_EOF,                   // Hết dữ liệu nhập (Ctrl+D): nộp phần đã làm
    EXAM_STOPPED                // should_stop() báo dừng: server đã thu bài hoặc mất kết nối
} ExamOutcome;

/* @return Số câu; -1 nếu đề sai định dạng */
int exam_parse_questions(const char *payload, ExamQuestion *out, int max, int *duration_sec);

/* answers: mỗi câu một ký tự 'A'..'D' hoặc '-', cần n + 1 byte.
   should_stop: được hỏi mỗi giây, khác 0 thì dừng ngay; có thể NULL. */
ExamOutcome exam_run(const ExamQuestion *questions, int n, int duration_sec,
                     char *answers, int (*should_stop)(void));

#endif
