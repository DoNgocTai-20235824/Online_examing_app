/**
 * @file    client_net.h
 * @brief   Khởi tạo và giải phóng kết nối TCP phía client.
 */
#ifndef CLIENT_NET_H
#define CLIENT_NET_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief  Tạo socket TCP (IPv4) và kết nối tới server.
 * @param  host  Địa chỉ IPv4 dạng chuỗi, vd "127.0.0.1".
 * @param  port  Cổng dịch vụ.
 * @return Socket descriptor (>= 0) nếu thành công, -1 nếu thất bại.
 */
int client_connect(const char *host, int port);

/**
 * @brief  Đóng kết nối; bỏ qua descriptor không hợp lệ.
 */
void client_disconnect(int sockfd);

/**
 * @brief Gửi yêu cầu và chờ phản hồi, do luồng nhận nền chuyển tới.
 * @return Mã trạng thái đầu phản hồi; -1 nếu kết nối lỗi.
 */
int client_request(int sockfd, uint16_t opcode, const char *payload,
                   char *resp, size_t resp_cap);

/**
 * @brief Chờ đề thi server push sau khi phòng bắt đầu.
 * @return 1: đã nhận đề; -1: kết nối bị ngắt hoặc buffer không hợp lệ.
 */
int client_wait_for_exam_start(int sockfd, char *payload, size_t payload_cap);

/**
 * @brief Kiểm tra không chặn xem bài thi đã kết thúc hoặc kết nối đã mất chưa.
 */
int client_exam_should_stop(int sockfd);

/**
 * @brief Lấy và xóa kết quả thi đang chờ.
 * @return 1: đã lấy; 0: chưa có; -1: kết nối không hợp lệ hoặc buffer quá nhỏ.
 */
int client_take_exam_result(int sockfd, char *payload, size_t payload_cap);

/**
 * @brief Chờ tối đa timeout_ms mili giây để nhận push OP_EXAM_RESULT rồi lấy nó.
 *        Dùng khi nộp bài bị 208 vì server vừa kết thúc phòng: kết quả do server
 *        chấm có thể tới ngay sau phản hồi 208.
 * @return 1: đã lấy; 0: hết thời gian chờ; -1: kết nối không hợp lệ.
 */
int client_wait_exam_result(int sockfd, char *payload, size_t payload_cap,
                            int timeout_ms);

/**
 * @brief Xóa push kết quả cũ trước khi chờ đề thi tiếp theo.
 */
void client_clear_exam_result(int sockfd);

#endif
