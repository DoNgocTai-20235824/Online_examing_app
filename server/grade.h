/**
 * @file    grade.h
 * @brief   Chấm bài trắc nghiệm — dùng chung cho chế độ luyện tập và phòng thi.
 *
 * Bài làm của client là chuỗi mỗi ký tự ứng với một câu, theo đúng thứ tự đề:
 *     'A'..'D' (không phân biệt hoa/thường)  hoặc  '-' nếu bỏ trống.
 * Ví dụ đề 5 câu, bỏ trống câu 3:  "AB-DC"
 */
#ifndef GRADE_H
#define GRADE_H

#define ANSWER_BLANK '-'

/**
 * @brief  Kiểm tra bài làm có đúng định dạng: dài đúng count ký tự,
 *         mỗi ký tự thuộc A-D / a-d / '-'.
 * @return 1 nếu hợp lệ, 0 nếu không.
 */
int answers_valid(const char *submitted, int count);

/**
 * @brief  Chấm bài.
 * @param  correct    Mảng count đáp án đúng ('A'..'D'), không cần kết thúc '\0'.
 * @param  submitted  Bài làm của client (xem định dạng ở đầu file).
 * @param  count      Số câu của đề.
 * @return Số câu đúng (0..count); -1 nếu tham số / bài làm không hợp lệ.
 *         Câu bỏ trống luôn tính là sai.
 */
int grade(const char *correct, const char *submitted, int count);

#endif
