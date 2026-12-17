/* Giao thức: header 6 byte + payload văn bản, tách trường bằng '|', tách dòng bằng '\n'.
   Phản hồi luôn mở đầu bằng mã trạng thái (status.h), vd "100|Login OK". */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

#define DEFAULT_PORT       9000
#define MAX_REQUEST_SIZE   4096          // Client gửi lên
#define MAX_PAYLOAD_SIZE   (80 * 1024)   // Server gửi về (đủ đề 50 câu)

#define MAX_EXAM_QUESTIONS     50
#define MAX_PRACTICE_QUESTIONS 20
#define MIN_EXAM_SECONDS       30
#define MAX_EXAM_SECONDS       3600
#define ANSWER_BLANK           '-'       // Câu bỏ trống trong bài làm, vd "AB-DC"

// Mã lệnh. Server trả lời bằng chính mã của yêu cầu (riêng PING -> PONG).
typedef enum {
    // Tài khoản
    OP_REGISTER        = 1,     // "username|password"
    OP_LOGIN           = 2,     // "username|password"
    OP_LOGOUT          = 9,
    // Luyện tập
    OP_PRACTICE_REQ    = 8,     // "số câu|all/easy/medium/hard"
    OP_PRACTICE_SUBMIT = 10,    // "AB-DC"
    // Phòng thi
    OP_CREATE_ROOM     = 3,     // "tên|số câu|số giây"
    OP_LIST_ROOMS      = 4,
    OP_JOIN_ROOM       = 5,     // "mã phòng"
    OP_START_EXAM      = 6,
    OP_SUBMIT_EXAM     = 7,     // "AB-DC"
    OP_VIEW_RESULT     = 11,    // "mã phòng"
    // Server chủ động gửi
    OP_EXAM_QUESTION   = 20,    // Đề thi, khi chủ phòng bắt đầu
    OP_EXAM_RESULT     = 21,    // Số câu đúng, khi hết giờ
    // Khác
    OP_ERROR           = 99,
    OP_PING            = 100,
    OP_PONG            = 101
} Opcode;

// Truyền theo thứ tự byte mạng (big-endian)
typedef struct __attribute__((packed)) {
    uint32_t payload_len;
    uint16_t opcode;
} Header;

void header_to_network(Header *hdr);
void header_to_host(Header *hdr);

#endif
