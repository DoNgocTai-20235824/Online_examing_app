/* Kết nối tới server. Luồng nền nhận tin liên tục, luồng khác gửi PING để giữ kết nối. */
#ifndef CLIENT_NET_H
#define CLIENT_NET_H

#include <stddef.h>
#include <stdint.h>

int client_connect(const char *host, int port);
void client_disconnect(void);

/* @return Mã trạng thái ST_*; -1 nếu mất kết nối */
int client_request(uint16_t opcode, const char *payload, char *resp, size_t cap);

/* Xóa đề / kết quả cũ trước khi vào phòng mới */
void client_clear_pushes(void);

/* @return 1 nếu đã nhận đề; -1 nếu mất kết nối */
int client_wait_exam(char *payload, size_t cap);

/* 1 nếu server đã thu bài hoặc mất kết nối */
int client_exam_should_stop(void);

/* @return 1 nếu đã nhận; 0 nếu hết thời gian chờ; -1 nếu mất kết nối */
int client_wait_exam_result(char *payload, size_t cap, int timeout_ms);

#endif
