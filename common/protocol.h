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
#define ANSWER_BLANK           '-'

// Mã lệnh. Server trả lời bằng chính mã của yêu cầu (riêng PING -> PONG).
typedef enum {
    OP_REGISTER        = 1,
    OP_LOGIN           = 2,
    OP_LOGOUT          = 9,
    OP_CHANGE_PASSWORD = 12,    // "mật khẩu cũ\nmật khẩu mới" (mật khẩu được phép chứa '|')
    OP_PRACTICE_REQ    = 8,     // "số câu|all/easy/medium/hard[|mã môn]"
    OP_PRACTICE_SUBMIT = 10,
    OP_CREATE_ROOM     = 3,     // "tên|số câu|số giây[|mã môn]", bỏ trống hoặc 0: ngẫu nhiên mọi môn
    OP_LIST_ROOMS      = 4,
    OP_JOIN_ROOM       = 5,
    OP_START_EXAM      = 6,
    OP_SUBMIT_EXAM     = 7,     // "AB-DC", xác nhận đã nhận bài, điểm trả qua OP_EXAM_RESULT
    OP_VIEW_RESULT     = 11,
    OP_LEAVE_ROOM      = 13,    // Thí sinh rời phòng chờ; chủ phòng thì hủy phòng
    OP_RESUME_EXAM     = 14,    // "100|số câu|giây còn lại|mã phòng|bản nháp\n" rồi các câu hỏi
    OP_SAVE_ANSWERS    = 15,    // "AB-DC", thay bản nháp của chính mình
    OP_LIST_SUBJECTS   = 16,    // Trả "100|số môn" rồi mỗi dòng "mã|tên|số câu"
    // Server chủ động gửi
    OP_EXAM_QUESTION   = 20,    // "100|số câu|số giây|mã phòng\n" rồi các câu hỏi
    OP_EXAM_RESULT     = 21,    // "100|đúng|tổng|mã phòng" khi hết giờ
    OP_ROOM_CANCELLED  = 22,    // "100|mã phòng", khi chủ phòng hủy phòng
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
