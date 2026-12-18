#ifndef CLIENT_NET_H
#define CLIENT_NET_H

#include <stddef.h>
#include <stdint.h>

int client_connect(const char *host, int port);
void client_disconnect(void);

/* @return Mã trạng thái ST_*; -1 nếu mất kết nối */
int client_request(uint16_t opcode, const char *payload, char *resp, size_t cap);

/* timeout_ms < 0: chờ không giới hạn.
   @return 1 nếu đã nhận đề; 0 nếu hết thời gian chờ; -1 nếu mất kết nối */
int client_wait_exam(char *payload, size_t cap, int timeout_ms);

int client_room_cancelled(void);

typedef struct {
    int room_id;
    int score;
    int total;
} ExamResult;

/* Khi thi chỉ lấy điểm của room_id. Menu dùng 0 để lấy thông báo cũ nhất.
   out == NULL chỉ kiểm tra, giữ lại kết quả để hiển thị.
   @return 1 nếu có điểm; 0 nếu hết thời gian chờ; -1 nếu mất kết nối. */
int client_wait_exam_result(int room_id, ExamResult *out, int timeout_ms);

#endif
