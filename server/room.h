/* Phòng thi: WAITING -> RUNNING -> FINISHED. Phòng nằm trong bộ nhớ, kết quả lưu ở CSDL.
   Thứ tự khóa: khóa phòng -> khóa CSDL. Chỉ gửi socket sau khi đã nhả khóa phòng. */
#ifndef ROOM_H
#define ROOM_H

#include "db/db_query.h"
#include "session.h"
#include <stddef.h>
#include <time.h>

#define MAX_ROOMS         100
#define MAX_ROOM_MEMBERS  100

typedef enum { ROOM_WAITING, ROOM_RUNNING, ROOM_FINISHED } RoomState;

typedef struct {
    char username[USERNAME_MAX_LEN + 1];
    char draft[MAX_EXAM_QUESTIONS + 1];   // Giữ qua các lần kết nối lại
    int  submitted;
    int  correct;
} Participant;

typedef struct {
    int         id;
    char        name[ROOM_NAME_MAX + 1];
    char        owner[USERNAME_MAX_LEN + 1];
    int         subject_id;                         // ANY_SUBJECT: mọi môn
    char        subject[MAX_SUBJECT_LEN];
    int         num_questions;
    int         duration;                           // Giây
    RoomState   state;
    time_t      end_time;
    char        answers[MAX_EXAM_QUESTIONS + 1];    // Đáp án đúng, chỉ giữ ở server
    char       *exam_body;                          // Các câu hỏi đã gửi; chỉ có khi RUNNING,
                                                    // chỉ dùng trong room.c
    Participant members[MAX_ROOM_MEMBERS];
    int         member_count;
} Room;

/* Sao chép trước khi nhả khóa phòng, sau đó mới gửi qua socket. */
typedef struct {
    char username[USERNAME_MAX_LEN + 1];
    int  room_id;
    int  correct;
    int  total;
} ExamNotice;

/* Người tạo là chủ phòng và là thí sinh đầu tiên. @return ST_* */
int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int subject_id, int *out_room_id);

/* Mở lại các phòng chưa bắt đầu, gọi một lần khi khởi động. Chủ phòng vẫn ở trong phòng,
   người khác phải vào lại như khi mất kết nối. @return Số phòng; -1 nếu lỗi CSDL */
int room_restore_waiting(void);

int room_join(ClientSession *member, int room_id);

/* out: bản sao của phòng để biết cần gửi đề cho ai. @return ST_* */
int room_start_exam(ClientSession *owner, char *payload, size_t cap, Room *out);

int room_is_running_for(const char *username);

int room_save_answers(ClientSession *member, const char *answers, time_t now);

/* Nộp sớm khóa bài. Chỉ room_tick mới công bố điểm khi hết giờ. */
int room_submit_exam(ClientSession *member, const char *answers, time_t now);

/* Lấy lại đề của phòng đang thi, thời gian trong đề là số giây còn lại.
   @return ST_ROOM_BAD_STATE: chưa bắt đầu; ST_SUBMIT_REJECTED: đã nộp hoặc hết giờ */
int room_resume_exam(ClientSession *member, time_t now, char *payload, size_t cap, int *out_room_id);

/* Chủ động rời phòng chưa bắt đầu; chủ phòng rời thì phòng bị hủy.
   out: bản sao của phòng trước khi rời, để biết cần báo cho ai. @return ST_* */
int room_quit(ClientSession *member, Room *out);

/* Thu bài các phòng hết giờ. @return Số người cần được báo kết quả */
size_t room_tick(time_t now, ExamNotice *notices, size_t cap);

/* Gọi khi mất kết nối hoặc đăng xuất: chủ phòng và người đang thi vẫn được giữ chỗ để quay lại */
void room_leave(ClientSession *member);

/* Mỗi dòng "id|tên|môn|chủ phòng|số người|trạng thái\n". @return Số phòng; -1 nếu lỗi CSDL */
int room_format_list(char *out, size_t cap);

#endif
