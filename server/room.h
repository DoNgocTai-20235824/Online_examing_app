/* Phòng thi: WAITING -> RUNNING -> FINISHED. Phòng nằm trong bộ nhớ, kết quả lưu ở CSDL.
   Thứ tự khóa: khóa phòng -> khóa CSDL. Chỉ gửi socket sau khi đã nhả khóa phòng. */
#ifndef ROOM_H
#define ROOM_H

#include "session.h"
#include <stddef.h>
#include <time.h>

#define MAX_ROOMS         100   // Số phòng giữ trong bộ nhớ cùng lúc
#define MAX_ROOM_MEMBERS  100
#define SUBMIT_GRACE_SEC  2     // Bù độ trễ mạng

typedef enum { ROOM_WAITING, ROOM_RUNNING, ROOM_FINISHED } RoomState;

typedef struct {
    char username[USERNAME_MAX_LEN + 1];
    int  submitted;
} Participant;

typedef struct {
    int         id;
    char        name[ROOM_NAME_MAX + 1];
    char        owner[USERNAME_MAX_LEN + 1];
    int         num_questions;
    int         duration;                           // Giây
    RoomState   state;
    time_t      end_time;
    char        answers[MAX_EXAM_QUESTIONS + 1];    // Đáp án đúng, chỉ giữ ở server
    Participant members[MAX_ROOM_MEMBERS];
    int         member_count;
} Room;

/* Người bị thu bài khi hết giờ, cần được báo kết quả */
typedef struct {
    char username[USERNAME_MAX_LEN + 1];
    int  room_id;
    int  total;
} ExamNotice;

/* Người tạo là chủ phòng và là thí sinh đầu tiên. @return ST_* */
int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int *out_room_id);

/* @return ST_* */
int room_join(ClientSession *member, int room_id);

/* out: bản sao của phòng để biết cần gửi đề cho ai. @return ST_* */
int room_start_exam(ClientSession *owner, char *payload, size_t cap, Room *out);

/* Người cuối cùng nộp thì phòng kết thúc ngay. @return ST_* */
int room_submit_exam(ClientSession *member, const char *answers, time_t now,
                     int *out_correct, int *out_total);

/* Thu bài các phòng hết giờ. @return Số người cần được báo kết quả */
size_t room_tick(time_t now, ExamNotice *notices, size_t cap);

/* Chủ phòng và người đang thi vẫn được giữ chỗ để quay lại */
void room_leave(ClientSession *member);

/* Mỗi dòng "id|tên|chủ phòng|số người|trạng thái\n". @return Số phòng; -1 nếu lỗi CSDL */
int room_format_list(char *out, size_t cap);

#endif
