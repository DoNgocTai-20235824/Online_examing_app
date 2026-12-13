/**
 * @file    db_query.h
 * @brief   Tầng truy cập dữ liệu: người dùng và ngân hàng câu hỏi.
 *
 * Mọi truy vấn sử dụng prepared statement (sqlite3_prepare_v2 + bind)
 * nhằm ngăn chặn tấn công SQL injection.
 */
#ifndef DB_QUERY_H
#define DB_QUERY_H

#include <stddef.h>
#include "hash.h"

#define MAX_USERNAME_LEN  64
#define MAX_ROLE_LEN      16
#define MAX_TEXT_LEN      512
#define MAX_OPTION_LEN    256

/** Bản ghi bảng users */
typedef struct {
    int  id;
    char username[MAX_USERNAME_LEN];
    char password_hash[SHA256_HEX_LEN];
    char role[MAX_ROLE_LEN];
} User;

/** Bản ghi bảng questions; options[0..3] tương ứng phương án A..D */
typedef struct {
    int  id;
    char content[MAX_TEXT_LEN];
    char options[4][MAX_OPTION_LEN];
    char answer;
    char difficulty[16];
} Question;

/**
 * @brief  Tra cứu người dùng theo username.
 * @param  username  Tên đăng nhập.
 * @param  out       Bản ghi kết quả.
 * @return 0: tìm thấy; 1: không tồn tại; -1: lỗi.
 */
int db_get_user_by_username(const char *username, User *out);

/**
 * @brief  Tạo tài khoản mới; mật khẩu được băm SHA-256 trước khi lưu.
 * @return id người dùng (> 0); 0: username đã tồn tại; -1: lỗi.
 */
int db_create_user(const char *username, const char *password);

/**
 * @brief  Đăng ký tài khoản (dùng cho OP_REGISTER), an toàn khi nhiều luồng gọi cùng lúc.
 *         Mật khẩu được băm SHA-256 trước khi lưu.
 * @return ST_OK (100): thành công; ST_USER_EXISTS (201): username đã tồn tại;
 *         ST_UNKNOWN_ERROR (999): lỗi CSDL.
 */
int db_register_user(const char *username, const char *password);

/**
 * @brief  Kiểm tra đăng nhập (dùng cho OP_LOGIN): so mật khẩu băm với bảng users.
 * @param  out_user_id  Nhận id người dùng khi thành công (có thể NULL).
 * @return ST_OK (100): đúng; ST_WRONG_LOGIN (202): sai username hoặc mật khẩu;
 *         ST_UNKNOWN_ERROR (999): lỗi CSDL.
 */
int db_verify_login(const char *username, const char *password, int *out_user_id);

/**
 * @brief  Xác thực thông tin đăng nhập.
 * @return id người dùng nếu hợp lệ; 0: sai thông tin; -1: lỗi.
 */
int db_check_login(const char *username, const char *password);

/**
 * @brief  Nạp ngẫu nhiên tối đa max_count câu hỏi.
 * @param  out         Mảng nhận kết quả (kích thước >= max_count).
 * @param  max_count   Số câu tối đa.
 * @param  difficulty  Mức độ lọc ("easy" | "medium" | "hard"), NULL: không lọc.
 * @return Số câu đã nạp; -1: lỗi.
 */
int db_load_questions(Question *out, int max_count, const char *difficulty);

/**
 * @brief  Lấy ngẫu nhiên count câu hỏi khác nhau (dùng cho luyện tập / phòng thi).
 *         Đáp án đúng được nạp vào out[i].answer — KHÔNG được gửi cho client.
 * @param  count       Số câu cần lấy (> 0).
 * @param  difficulty  "easy" | "medium" | "hard", hoặc NULL để lấy mọi mức độ.
 * @param  out         Mảng nhận kết quả (kích thước >= count).
 * @return Số câu thực tế lấy được (có thể < count nếu ngân hàng không đủ);
 *         -1 nếu tham số không hợp lệ hoặc lỗi CSDL.
 */
int db_get_random_questions(int count, const char *difficulty, Question *out);

/**
 * @brief Tạo phòng thi trong bảng rooms.
 * @param name Tên phòng.
 * @param creator_id ID tài khoản tạo phòng.
 * @param num_questions Số câu hỏi trong phòng.
 * @param duration_sec Thời lượng làm bài tính bằng giây.
 * @param out_room_id Nhận ID mới nếu không NULL.
 * @return ST_OK; ST_BAD_REQUEST nếu tham số không hợp lệ;
 *         ST_UNKNOWN_ERROR nếu có lỗi CSDL.
 */
int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int *out_room_id);

/**
 * @brief Cập nhật trạng thái phòng theo chu trình waiting -> running -> finished.
 *        Chuyển sang running sẽ gán start_time nếu chưa có.
 * @param room_id ID phòng.
 * @param status Trạng thái đích: "waiting", "running" hoặc "finished".
 * @return ST_OK; ST_BAD_REQUEST nếu tham số không hợp lệ;
 *         ST_ROOM_NOT_FOUND nếu không có phòng;
 *         ST_ROOM_BAD_STATE nếu chuyển trạng thái không hợp lệ;
 *         ST_UNKNOWN_ERROR nếu có lỗi CSDL.
 */
int db_update_room_state(int room_id, const char *status);

/**
 * @brief Lưu kết quả thi của một người trong phòng vào bảng results.
 *        Chỉ số UNIQUE (room_id, user_id) chặn lưu hai lần cho cùng một người.
 * @param room_id     ID phòng (> 0).
 * @param username    Tên người dự thi (phải có trong bảng users).
 * @param correct     Số câu đúng (0..total).
 * @param total       Tổng số câu (> 0).
 * @param submit_time Thời điểm nộp (Unix time); <= 0 thì lấy thời điểm hiện tại.
 * @return ST_OK; ST_SUBMIT_REJECTED nếu người này đã có kết quả trong phòng;
 *         ST_BAD_REQUEST nếu tham số không hợp lệ hoặc không có user;
 *         ST_UNKNOWN_ERROR nếu có lỗi CSDL.
 */
int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time);

/**
 * @brief Ghi bảng điểm của một phòng vào out, mỗi người một dòng
 *        "username|dung|tong|thoi_diem_nop\n" (thời điểm theo giờ máy server,
 *        dạng "YYYY-MM-DD HH:MM:SS"), sắp xếp điểm cao -> thấp, cùng điểm thì
 *        ai nộp trước đứng trước. Dòng không vừa out thì bỏ.
 * @param out_len Nhận số byte đã ghi (không tính '\0').
 * @return Số dòng đã ghi (>= 0); -1 nếu tham số không hợp lệ hoặc lỗi CSDL.
 */
int db_get_room_results(int room_id, char *out, size_t cap, size_t *out_len);

#endif
