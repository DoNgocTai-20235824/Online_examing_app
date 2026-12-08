/**
 * @file    exam_ui.h
 * @brief   Màn hình làm bài trắc nghiệm dùng chung (luyện tập và phòng thi).
 *
 * Màn hình không biết gì về giao thức: nhận danh sách câu hỏi + thời lượng,
 * trả về chuỗi bài làm theo định dạng của grade() phía server:
 *     mỗi câu một ký tự 'A'..'D', hoặc '-' nếu bỏ trống. Vd: "AB-DC".
 *
 * Lệnh trong màn hình làm bài:
 *     A / B / C / D   chọn đáp án cho câu hiện tại rồi sang câu kế tiếp
 *     -               xóa đáp án của câu hiện tại
 *     n / p           câu kế tiếp / câu trước
 *     <số>            nhảy tới câu số đó (vd: 7)
 *     l               xem tổng quan bài làm (câu nào đã/chưa trả lời)
 *     s               nộp bài sớm (có xác nhận nếu còn câu bỏ trống)
 * Hết giờ thì bài được nộp tự động, kể cả khi người dùng đang không gõ gì.
 */
#ifndef EXAM_UI_H
#define EXAM_UI_H

#include <stddef.h>

#define EXAM_MAX_QUESTIONS   50
#define EXAM_CONTENT_MAX    512
#define EXAM_OPTION_MAX     256

typedef struct {
    int  id;
    char content[EXAM_CONTENT_MAX];
    char options[4][EXAM_OPTION_MAX];   // Phương án A..D
} ExamQuestion;

/** Kết quả của exam_run() */
typedef enum {
    EXAM_SUBMITTED = 0,   // Người dùng chủ động nộp bài (nộp sớm)
    EXAM_TIME_UP   = 1,   // Hết giờ, nộp tự động
    EXAM_EOF       = 2,   // Mất đầu vào (Ctrl+D) -> nộp những gì đã làm
    EXAM_SERVER_RESULT = 3 // Server kết thúc bài thi và gửi kết quả
} ExamOutcome;

typedef int (*ExamInterruptCheck)(void *context);

/**
 * @brief  Tách đề từ payload server dạng
 *             "100|<n>|<duration_sec>\n<id>|<nội dung>|<A>|<B>|<C>|<D>\n..."
 * @param  out           Mảng nhận câu hỏi (>= max phần tử).
 * @param  duration_sec  Nhận thời lượng làm bài (giây).
 * @return Số câu tách được (>= 1); -1 nếu payload sai định dạng.
 */
int exam_parse_questions(const char *payload, ExamQuestion *out, int max,
                         int *duration_sec);

/**
 * @brief  Chạy màn hình làm bài với đồng hồ đếm ngược.
 * @param  answers  Bộ đệm >= n + 1 byte; nhận bài làm (kết thúc '\0').
 * @return Một giá trị ExamOutcome.
 */
ExamOutcome exam_run(const ExamQuestion *qs, int n, int duration_sec, char *answers);

/**
 * @brief Chạy màn hình thi, kiểm tra điều kiện ngắt trong lúc chờ nhập.
 * @param should_stop Hàm trả khác 0 khi server đã kết thúc bài thi (có thể NULL).
 */
ExamOutcome exam_run_interruptible(const ExamQuestion *qs, int n,
                                   int duration_sec, char *answers,
                                   ExamInterruptCheck should_stop,
                                   void *context);

#endif
