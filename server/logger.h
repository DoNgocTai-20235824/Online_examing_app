/**
 * @file    logger.h
 * @brief   Ghi log mỗi request của client: thời gian, IP, user, opcode, kết quả.
 *          An toàn đa luồng (mọi lần ghi đều được bảo vệ bởi một mutex riêng).
 *
 * Định dạng một dòng log:
 *   [2026-11-29 14:03:12] ip=127.0.0.1 user=alice opcode=2(LOGIN) result=100
 * Request thao tác trên một phòng có thêm trường room:
 *   [2026-11-29 14:05:40] ip=127.0.0.1 user=alice opcode=6(START_EXAM) room=3 result=100
 */
#ifndef LOGGER_H
#define LOGGER_H

#include <stdint.h>

#define LOG_DEFAULT_PATH "server.log"

/**
 * Mở file log (chế độ append). Nếu không mở được thì vẫn log ra màn hình.
 * @return 0 nếu mở file thành công, -1 nếu thất bại.
 */
int logger_init(const char *path);

/** Đóng file log. */
void logger_close(void);

/** Tên dễ đọc của opcode (vd: 2 -> "LOGIN"), "UNKNOWN" nếu không có. */
const char *opcode_name(uint16_t opcode);

/**
 * Ghi một dòng log cho một request.
 * @param ip      IP client (NULL/rỗng -> "-")
 * @param user    username (NULL/rỗng -> "-" nghĩa là chưa đăng nhập)
 * @param opcode  opcode của request
 * @param room_id phòng mà request thao tác; <= 0 thì không ghi trường room
 * @param result  mã trạng thái phản hồi (status.h); < 0 nghĩa là không có phản hồi
 */
void log_request(const char *ip, const char *user, uint16_t opcode, int room_id,
                 int result);

#endif
