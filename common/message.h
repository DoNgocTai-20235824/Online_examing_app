/* Gửi / nhận trọn một thông điệp: header 6 byte + payload */
#ifndef MESSAGE_H
#define MESSAGE_H

#include "protocol.h"
#include <sys/types.h>

ssize_t send_msg(int sockfd, uint16_t opcode, const void *payload, uint32_t payload_len);

/* Thêm '\0' vào cuối payload. @return Số byte payload; -1 nếu mất kết nối hoặc dài hơn cap - 1 */
ssize_t recv_msg(int sockfd, Header *hdr, char *buf, size_t cap);

#endif
