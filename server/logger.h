/* Mỗi yêu cầu một dòng log, vd:
   [2026-11-29 14:05:40] ip=127.0.0.1 user=alice opcode=6(START_EXAM) room=3 result=100 */
#ifndef LOGGER_H
#define LOGGER_H

#include <stdint.h>

#define LOG_DEFAULT_PATH "server.log"

/* Không mở được file thì vẫn ghi ra màn hình */
int logger_init(const char *path);

void logger_close(void);
const char *opcode_name(uint16_t opcode);

/* room_id <= 0: không ghi phòng; result < 0: không có phản hồi */
void log_request(const char *ip, const char *user, uint16_t opcode, int room_id,
                 int result);

/* Sự kiện do server tự phát sinh, vd phòng hết giờ */
void log_event(const char *event, int room_id, const char *user, const char *detail);

#endif
