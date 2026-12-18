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

void log_event(const char *event, int room_id, const char *user, const char *detail);

#endif
