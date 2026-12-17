/* Luyện tập: lấy đề ngẫu nhiên, nộp bài, nhận điểm và đáp án */
#ifndef PRACTICE_H
#define PRACTICE_H

#include "session.h"

#define PRACTICE_SEC_PER_QUESTION 60
#define PRACTICE_GRACE_SEC        5     // Bù độ trễ mạng

void handle_practice_req(ClientSession *s, const char *payload);

/* Sai định dạng thì được nộp lại; mỗi đề chỉ được chấm một lần */
void handle_practice_submit(ClientSession *s, const char *payload);

#endif
