/* Mọi truy vấn dùng prepared statement nên không bị SQL injection.
   Hàm không ghi @return thì trả về mã ST_* (status.h). */
#ifndef DB_QUERY_H
#define DB_QUERY_H

#include <stddef.h>

#define MAX_TEXT_LEN    512
#define MAX_OPTION_LEN  256

typedef struct {
    int  id;
    char content[MAX_TEXT_LEN];
    char options[4][MAX_OPTION_LEN];    // Phương án A..D
    char answer;                        // Đáp án đúng, KHÔNG gửi cho client
} Question;

int db_register_user(const char *username, const char *password);
int db_verify_login(const char *username, const char *password, int *out_user_id);

/* difficulty NULL: mọi mức độ. @return Số câu lấy được, có thể < count; -1 nếu lỗi */
int db_get_random_questions(int count, const char *difficulty, Question *out);

int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int *out_room_id);

/* status: "running" / "finished" */
int db_set_room_status(int room_id, const char *status);

/* ST_OK: đã kết thúc; ST_ROOM_BAD_STATE: chưa */
int db_check_room_finished(int room_id);

/* Mỗi người chỉ có một kết quả trong một phòng; lưu lần hai trả về ST_SUBMIT_REJECTED */
int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time);

/* Mỗi dòng "id|tên|chủ phòng|số người|FINISHED\n", mới nhất trước. @return Số dòng; -1 nếu lỗi */
int db_list_finished_rooms(char *out, size_t cap, size_t *len);

/* Mỗi dòng "username|đúng|tổng|thời điểm nộp\n", điểm cao trước, cùng điểm thì ai nộp trước.
   @return Số dòng; -1 nếu lỗi. */
int db_get_room_results(int room_id, char *out, size_t cap, size_t *len);

#endif
