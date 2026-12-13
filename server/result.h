/**
 * @file    result.h
 * @brief   Bảng kết quả của phòng thi (dùng cho OP_VIEW_RESULT).
 */
#ifndef RESULT_H
#define RESULT_H

#include <stddef.h>

/**
 * @brief Tạo payload phản hồi OP_VIEW_RESULT cho một phòng:
 *        "100|<n>\n" rồi n dòng "username|dung|tong|thoi_diem_nop\n",
 *        sắp xếp điểm cao -> thấp. Chỉ phòng đã FINISHED mới xem được.
 * @param out      Bộ đệm nhận payload (nên có MAX_PAYLOAD_SIZE + 1 byte).
 * @param out_len  Nhận độ dài payload khi thành công.
 * @return ST_OK; ST_ROOM_NOT_FOUND (206) nếu không có phòng;
 *         ST_ROOM_BAD_STATE (207) nếu phòng chưa kết thúc;
 *         ST_BAD_REQUEST nếu tham số không hợp lệ; ST_UNKNOWN_ERROR nếu lỗi CSDL.
 */
int result_format_room(int room_id, char *out, size_t cap, size_t *out_len);

#endif
