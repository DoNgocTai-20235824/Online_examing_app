#include "message.h"
#include "framing.h"
#include <string.h>

ssize_t send_msg(int sockfd, uint16_t opcode, const void *payload, uint32_t payload_len){
    if(payload_len > MAX_PAYLOAD_SIZE || (payload_len > 0 && !payload)) return -1;

    Header hdr = { .payload_len = payload_len, .opcode = opcode };
    header_to_network(&hdr);

    // Ghi một lần: tách header và payload sẽ bị Nagle + delayed ACK làm chậm khoảng 40 ms
    char packet[sizeof(hdr) + MAX_PAYLOAD_SIZE];
    memcpy(packet, &hdr, sizeof(hdr));
    if(payload_len > 0) memcpy(packet + sizeof(hdr), payload, payload_len);
    return writen(sockfd, packet, sizeof(hdr) + payload_len);
}

ssize_t recv_msg(int sockfd, Header *hdr, char *buf, size_t cap){
    if(readn(sockfd, hdr, sizeof(*hdr)) != (ssize_t)sizeof(*hdr)) return -1;
    header_to_host(hdr);

    // Độ dài do phía bên kia gửi: phải kiểm tra trước khi ghi vào buf
    if(hdr->payload_len >= cap) return -1;

    if(readn(sockfd, buf, hdr->payload_len) != (ssize_t)hdr->payload_len) return -1;
    buf[hdr->payload_len] = '\0';
    return (ssize_t)hdr->payload_len;
}
