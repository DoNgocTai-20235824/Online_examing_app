/**
 * @file    practice.h
 * @brief   Chế độ luyện tập: lấy đề ngẫu nhiên (OP_PRACTICE_REQ).
 *
 * Request  OP_PRACTICE_REQ, payload (mọi phần đều tùy chọn):
 *     ""                     -> 10 câu, mọi mức độ
 *     "<count>"              -> count câu (1..PRACTICE_MAX_QUESTIONS), mọi mức độ
 *     "<count>|<difficulty>" -> difficulty = easy | medium | hard | all
 *
 * Response OP_PRACTICE_REQ khi thành công (các dòng ngăn cách bởi '\n'):
 *     100|<n>|<duration_sec>
 *     <id>|<nội dung>|<A>|<B>|<C>|<D>      (lặp lại n dòng)
 *   - n có thể nhỏ hơn count nếu ngân hàng không đủ câu hoặc đề vượt
 *     MAX_PAYLOAD_SIZE (server chỉ gửi những câu vừa một gói).
 *   - KHÔNG gửi đáp án; đáp án được giữ trong session->practice để chấm
 *     khi client gửi OP_PRACTICE_SUBMIT trước thời điểm hết giờ.
 *   - Gửi PRACTICE_REQ mới sẽ thay thế lượt luyện tập cũ chưa nộp.
 *
 * Response khi lỗi:
 *     200|Expected [count][|easy|medium|hard|all]   (count ngoài 1..20, sai mức độ)
 *     204|Not logged in                             (check_permission chặn trước)
 *     999|No questions available | Server error
 */
#ifndef PRACTICE_H
#define PRACTICE_H

#include "session.h"

#define PRACTICE_DEFAULT_QUESTIONS   10
#define PRACTICE_SEC_PER_QUESTION    60   // Thời gian làm bài: 60 giây / câu

/** Xử lý OP_PRACTICE_REQ (xem định dạng ở đầu file). */
void handle_practice_req(ClientSession *s, const char *payload);

#endif
