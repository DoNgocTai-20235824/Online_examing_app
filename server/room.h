#ifndef ROOM_H
#define ROOM_H

#include <pthread.h>
#include <stddef.h>
#include <time.h>
#include "session.h"

#define MAX_ROOMS 100
#define MAX_ROOM_QUESTIONS 50
#define MAX_ROOM_MEMBERS 100
#define ROOM_NAME_MAX 63
#define SUBMIT_GRACE_SEC 2   // Cho nộp trễ tối đa 2 giây sau end_time (trễ mạng)
#define ROOM_USERNAME_MAX 63

// Trạng thái phòng thi
typedef enum {
    ROOM_WAITING,
    ROOM_RUNNING,
    ROOM_FINISHED
} RoomState;

// Thông tin người trong phòng
typedef struct {
    char username[ROOM_USERNAME_MAX + 1];
    int fd; // Socket
    int submitted;
    int correct;
    time_t submit_time;
} Participant;

// Thông tin phòng
typedef struct {
    int id;
    char name[ROOM_NAME_MAX + 1];
    char owner[ROOM_USERNAME_MAX + 1];
    int num_questions;
    int duration;
    RoomState state;
    time_t start_time;
    time_t end_time;
    int qids[MAX_ROOM_QUESTIONS];
    char answers[MAX_ROOM_QUESTIONS]; // Đáp án đúng 'A'..'D' theo thứ tự qids — KHÔNG gửi cho client
    Participant members[MAX_ROOM_MEMBERS];
    int member_count;
} Room;

extern pthread_mutex_t g_lock;

int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int *out_room_id);

int room_join(ClientSession *member, int room_id);

int room_start_exam(ClientSession *owner, char *out_payload,
                    size_t payload_capacity, size_t *out_payload_len,
                    int *out_question_count);

/**
 * Nộp bài thi trong phòng (OP_SUBMIT_EXAM). Kiểm tra, chấm và lưu DB trong
 * cùng một lần giữ g_lock, nên hai lần nộp đồng thời chỉ một lần được tính.
 * Nếu đây là người cuối cùng nộp, phòng được kết thúc (finish_room) ngay.
 * @param room_id  Phòng client ghi trong payload; <= 0 thì lấy phòng của phiên
 *                 (hoặc phòng RUNNING có tên người này, khi họ kết nối lại).
 * @param answers  Bài làm dạng grade(): mỗi câu một ký tự A-D hoặc '-'.
 * @param now      Thời điểm nộp (truyền time(NULL); test truyền giờ giả).
 * @return ST_OK (gán out_correct / out_total);
 *         ST_ROOM_NOT_FOUND nếu room_id không tồn tại;
 *         ST_NO_PERMISSION (205) nếu không phải thành viên phòng;
 *         ST_SUBMIT_REJECTED (208) nếu phòng không RUNNING, đã quá
 *         end_time + SUBMIT_GRACE_SEC, hoặc đã nộp rồi;
 *         ST_BAD_REQUEST nếu bài làm sai định dạng / sai số câu (được nộp lại);
 *         ST_UNKNOWN_ERROR nếu lỗi CSDL.
 */
int room_submit_exam(ClientSession *member, int room_id, const char *answers,
                     time_t now, int *out_correct, int *out_total,
                     int *out_room_id);

/** Kết quả cần push (OP_EXAM_RESULT) cho một người bị chấm tự động khi hết giờ */
typedef struct {
    char username[ROOM_USERNAME_MAX + 1];
    int room_id;
    int correct;
    int total;
} ExamNotice;

/**
 * Một nhịp của luồng timer: khóa g_lock, quét các phòng RUNNING; phòng đã quá
 * end_time + SUBMIT_GRACE_SEC (hoặc mọi thành viên đã nộp) thì gọi finish_room:
 * chấm 0 điểm và lưu DB cho người chưa nộp, chuyển FINISHED, ghi log.
 * Người chưa nộp còn kết nối (fd != -1) được thêm vào notices để caller gửi
 * OP_EXAM_RESULT SAU KHI đã nhả g_lock.
 * @param notices  Mảng nhận thông báo (có thể NULL nếu cap = 0).
 * @param out_notice_count  Số thông báo đã ghi (có thể NULL).
 * @return Số phòng vừa kết thúc ở nhịp này.
 */
int room_tick(time_t now, ExamNotice *notices, size_t cap, size_t *out_notice_count);

void room_leave(ClientSession *member);

int room_set_state(int room_id, RoomState state);

int room_get_snapshot(int room_id, Room *out);

int room_list_snapshot(Room *out, size_t capacity, size_t *out_count);

const char *room_state_name(RoomState state);

/* Ghi danh sách phòng vào buf, mỗi phòng một dòng
 * "id|ten|chu_phong|so_nguoi|trang_thai\n" (đọc g_rooms dưới g_lock).
 * Phòng không vừa buf thì bỏ qua. Trả về số phòng đã ghi, -1 nếu lỗi. */
int room_format_list(char *buf, size_t cap, size_t *out_len);

int room_add_member(Room* r, const char* username, int fd);

int room_remove_member(Room* r, const char* username);

Participant* room_find_member(Room* r, const char* username);

#endif
