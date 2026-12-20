#ifndef DB_QUERY_H
#define DB_QUERY_H

#include "text.h"
#include <stddef.h>

#define MAX_TEXT_LEN    512
#define MAX_OPTION_LEN  256
#define MAX_TOPIC_LEN   64
#define MAX_SUBJECT_LEN 64
#define ANY_SUBJECT     0       // Lấy câu hỏi từ mọi môn

typedef struct {
    int  id;
    char topic[MAX_TOPIC_LEN];
    char content[MAX_TEXT_LEN];
    char options[4][MAX_OPTION_LEN];
    char answer;                        // Đáp án đúng, KHÔNG gửi cho client
} Question;

int db_register_user(const char *username, const char *password);

/* Mật khẩu lưu dạng cũ (chưa có salt) được tự động băm lại khi đăng nhập đúng */
int db_verify_login(const char *username, const char *password, int *out_user_id);

int db_change_password(const char *username, const char *old_password, const char *new_password);

/* Tên môn và số câu hỏi của môn; ANY_SUBJECT: cả ngân hàng.
   @return ST_OK; ST_BAD_REQUEST nếu không có môn này; ST_UNKNOWN_ERROR */
int db_get_subject(int subject_id, char name[MAX_SUBJECT_LEN], int *question_count);

/* Mỗi dòng "id|tên môn|số câu\n". @return Số môn; -1 nếu lỗi */
int db_list_subjects(char *out, size_t cap, size_t *len);

/* difficulty NULL: mọi mức độ. @return Số câu lấy được, có thể < count; -1 nếu lỗi */
int db_get_random_questions(int count, const char *difficulty, int subject_id, Question *out);

int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int subject_id, int *out_room_id);

int db_set_room_status(int room_id, const char *status);

int db_delete_waiting_room(int room_id);

/* ST_OK: đã kết thúc; ST_ROOM_BAD_STATE: chưa */
int db_check_room_finished(int room_id);

/* Mỗi người chỉ có một kết quả trong một phòng; lưu lần hai trả về ST_SUBMIT_REJECTED */
int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time);

typedef struct {
    const char *username;
    int         correct;
} ExamScore;

/* Ghi điểm những người chưa nộp và chuyển phòng sang "finished" trong một giao dịch.
   Lỗi ở bất kỳ bước nào thì không ghi gì, có thể gọi lại. */
int db_finish_room(int room_id, const ExamScore *scores, int count, int total,
                   long submit_time);

/* Kết thúc các phòng đang thi dở từ lần chạy trước, gọi khi khởi động. @return Số phòng; -1 nếu lỗi */
int db_finish_interrupted_rooms(void);

typedef struct {
    int  id;
    char name[ROOM_NAME_MAX + 1];
    char owner[USERNAME_MAX_LEN + 1];
    int  num_questions;
    int  duration;
    int  subject_id;
    char subject[MAX_SUBJECT_LEN];
} WaitingRoom;

/* Đọc các phòng chưa bắt đầu từ lần chạy trước. Mỗi chủ phòng chỉ giữ phòng mới nhất, phòng cũ hơn
   hoặc vượt quá cap bị xóa khỏi CSDL. @return Số phòng; -1 nếu lỗi */
int db_load_waiting_rooms(WaitingRoom *out, int cap);

/* Mỗi dòng "id|tên|môn|chủ phòng|số người|FINISHED\n", mới nhất trước. @return Số dòng; -1 nếu lỗi */
int db_list_finished_rooms(char *out, size_t cap, size_t *len);

/* Mỗi dòng "username|đúng|tổng|thời điểm nộp\n", điểm cao trước, cùng điểm thì ai nộp trước.
   @return Số dòng; -1 nếu lỗi. */
int db_get_room_results(int room_id, char *out, size_t cap, size_t *len);

#endif
