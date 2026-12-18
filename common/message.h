#ifndef MESSAGE_H
#define MESSAGE_H

#include "protocol.h"
#include <sys/types.h>

ssize_t send_msg(int sockfd, uint16_t opcode, const void *payload, uint32_t payload_len);

/* Trả số byte văn bản, thêm '\0' ở cuối. Trả -1 khi gói lỗi hoặc mất kết nối. */
ssize_t recv_msg(int sockfd, Header *hdr, char *buf, size_t cap);

#endif
