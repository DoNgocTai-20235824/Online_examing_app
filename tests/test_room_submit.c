#include "db.h"
#include "db_query.h"
#include "room.h"
#include "status.h"
#include "protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void init_session(ClientSession *session, const char *username,
                         int user_id, int sockfd){
    memset(session, 0, sizeof(*session));
    session->sockfd = sockfd;
    session->user_id = user_id;
    session->current_room_id = -1;
    session->is_authencated = 1;
    snprintf(session->username, sizeof(session->username), "%s", username);
}

/* Bài làm đúng hết / sai hết theo đáp án của phòng */
static void make_answers(const Room *room, int all_correct, char *out){
    for(int i = 0; i < room->num_questions; i++){
        char c = room->answers[i];
        out[i] = all_correct ? c : (c == 'A' ? 'B' : 'A');
    }
    out[room->num_questions] = '\0';
}

static int start(ClientSession *owner, int room_id, Room *room){
    char payload[MAX_PAYLOAD_SIZE + 1];
    size_t payload_len = 0;
    int count = 0;
    int rc = room_start_exam(owner, payload, sizeof(payload), &payload_len, &count);
    if(rc == ST_OK) assert(room_get_snapshot(room_id, room) == 1);
    return rc;
}

static int db_result_count(int room_id){
    char sql[96];
    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM results WHERE room_id = %d;", room_id);
    sqlite3_stmt *st;
    assert(sqlite3_prepare_v2(db_handle(), sql, -1, &st, NULL) == SQLITE_OK);
    assert(sqlite3_step(st) == SQLITE_ROW);
    int n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}

int main(void){
    assert(db_connect(":memory:") == 0);
    assert(db_exec_file(DB_SCHEMA_PATH) == 0);
    assert(sqlite3_exec(db_handle(),
        "INSERT INTO questions (content, option_a, option_b, option_c, option_d, answer) VALUES "
        "('Q1', 'A1', 'B1', 'C1', 'D1', 'A'), "
        "('Q2', 'A2', 'B2', 'C2', 'D2', 'B'), "
        "('Q3', 'A3', 'B3', 'C3', 'D3', 'C'), "
        "('Q4', 'A4', 'B4', 'C4', 'D4', 'D');",
        NULL, NULL, NULL) == SQLITE_OK);

    const char *names[] = {"owner", "alice", "bob", "outsider", "carol"};
    ClientSession s[5];
    for(int i = 0; i < 5; i++){
        int id = db_create_user(names[i], "password");
        assert(id > 0);
        init_session(&s[i], names[i], id, -1);
    }
    ClientSession *owner = &s[0], *alice = &s[1], *bob = &s[2],
                  *outsider = &s[3], *carol = &s[4];

    int room_id;
    assert(room_create(owner, "Submit room", 3, 60, &room_id) == ST_OK);
    assert(room_join(alice, room_id) == ST_OK);
    assert(room_join(bob, room_id) == ST_OK);

    int correct = -1, total = -1, used_room = 0;
    char answers[MAX_ROOM_QUESTIONS + 1];
    time_t now = time(NULL);

    /* Phòng còn WAITING -> 208 */
    assert(room_submit_exam(alice, -1, "ABC", now, &correct, &total, &used_room)
           == ST_SUBMIT_REJECTED);

    Room room;
    assert(start(owner, room_id, &room) == ST_OK);
    for(int i = 0; i < room.num_questions; i++)
        assert(room.answers[i] >= 'A' && room.answers[i] <= 'D');
    now = room.start_time;

    /* Không phải thành viên -> 205; phòng không tồn tại -> 206 */
    assert(room_submit_exam(outsider, -1, "ABC", now, &correct, &total, &used_room)
           == ST_NO_PERMISSION);
    assert(room_submit_exam(outsider, room_id, "ABC", now, &correct, &total, &used_room)
           == ST_NO_PERMISSION);
    assert(room_submit_exam(alice, room_id + 100, "ABC", now, &correct, &total, &used_room)
           == ST_ROOM_NOT_FOUND);

    /* Sai định dạng / sai số câu -> 200, chưa tính là đã nộp */
    assert(room_submit_exam(alice, -1, "AB", now, &correct, &total, &used_room)
           == ST_BAD_REQUEST);
    assert(room_submit_exam(alice, -1, "ABE", now, &correct, &total, &used_room)
           == ST_BAD_REQUEST);

    /* Alice đúng hết (chữ thường vẫn được) */
    make_answers(&room, 1, answers);
    for(char *p = answers; *p; p++) *p = (char)(*p - 'A' + 'a');
    assert(room_submit_exam(alice, -1, answers, now + 5, &correct, &total, &used_room) == ST_OK);
    assert(correct == 3 && total == 3 && used_room == room_id);

    /* Nộp lần hai -> 208 */
    assert(room_submit_exam(alice, room_id, answers, now + 6, &correct, &total, &used_room)
           == ST_SUBMIT_REJECTED);

    /* Bob mất kết nối rồi đăng nhập lại: phiên mới chưa có current_room_id
       nhưng vẫn nộp được vì bản ghi thành viên còn trong phòng RUNNING */
    room_leave(bob);
    assert(bob->current_room_id == -1);
    make_answers(&room, 0, answers);
    answers[1] = '-';
    assert(room_submit_exam(bob, -1, answers, now + 10, &correct, &total, &used_room) == ST_OK);
    assert(correct == 0 && total == 3);

    /* Kết quả đã vào DB */
    assert(db_result_count(room_id) == 2);

    /* Timer: chưa hết giờ, còn owner chưa nộp -> phòng vẫn RUNNING */
    assert(room_tick(room.end_time) == 0);
    assert(room_tick(room.end_time + SUBMIT_GRACE_SEC) == 0);
    assert(room_get_snapshot(room_id, &room) == 1 && room.state == ROOM_RUNNING);

    /* Nộp trong khoảng ân hạn 2 giây vẫn được */
    make_answers(&room, 1, answers);
    answers[0] = '-';
    assert(room_submit_exam(owner, -1, answers, room.end_time + SUBMIT_GRACE_SEC,
                            &correct, &total, &used_room) == ST_OK);
    assert(correct == 2);

    /* Mọi người đã nộp -> timer kết thúc phòng ngay ở nhịp kế tiếp */
    assert(room_tick(room.end_time - 30) == 1);
    assert(room_get_snapshot(room_id, &room) == 1 && room.state == ROOM_FINISHED);
    assert(room_tick(room.end_time + 100) == 0);       // Phòng FINISHED không bị quét lại

    /* Phòng FINISHED -> 208 */
    assert(room_submit_exam(alice, room_id, "ABC", now, &correct, &total, &used_room)
           == ST_SUBMIT_REJECTED);

    /* Phòng 2: nộp trễ quá end_time + 2 giây -> 208; timer kết thúc phòng khi hết giờ */
    int room2;
    assert(room_create(carol, "Late room", 2, 30, &room2) == ST_OK);
    assert(start(carol, room2, &room) == ST_OK);
    make_answers(&room, 1, answers);
    assert(room_submit_exam(carol, -1, answers, room.end_time + SUBMIT_GRACE_SEC + 1,
                            &correct, &total, &used_room) == ST_SUBMIT_REJECTED);
    assert(room_tick(room.end_time + SUBMIT_GRACE_SEC) == 0);
    assert(room_tick(room.end_time + SUBMIT_GRACE_SEC + 1) == 1);
    assert(room_get_snapshot(room2, &room) == 1 && room.state == ROOM_FINISHED);
    assert(db_result_count(room2) == 1);
    char rows[256];
    size_t rows_len = 0;
    assert(db_get_room_results(room2, rows, sizeof(rows), &rows_len) == 1);
    assert(rows_len == strlen(rows));
    assert(strncmp(rows, "carol|0|2|", 10) == 0);

    db_disconnect();
    printf("test_room_submit: OK\n");
    return 0;
}
