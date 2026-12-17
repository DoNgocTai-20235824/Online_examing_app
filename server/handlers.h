/* Kiểm tra quyền, gọi chức năng tương ứng với yêu cầu và ghi log */
#ifndef HANDLERS_H
#define HANDLERS_H

#include "session.h"

void handle_request(ClientSession *session, uint16_t opcode, const char *payload);

/* Gọi mỗi giây: thu bài các phòng hết giờ và báo kết quả */
void handle_timer_tick(time_t now);

#endif
