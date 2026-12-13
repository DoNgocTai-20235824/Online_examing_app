#include "db.h"
#include "db_query.h"
#include "room.h"
#include "result.h"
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

int main(void){
    assert(db_connect(":memory:") == 0);
    assert(db_exec_file(DB_SCHEMA_PATH) == 0);
    assert(sqlite3_exec(db_handle(),
        "INSERT INTO questions (content, option_a, option_b, option_c, option_d, answer) VALUES "
        "('Q1', 'A1', 'B1', 'C1', 'D1', 'A'), "
        "('Q2', 'A2', 'B2', 'C2', 'D2', 'B'), "
        "('Q3', 'A3', 'B3', 'C3', 'D3', 'C');",
        NULL, NULL, NULL) == SQLITE_OK);

    int owner_id = db_create_user("owner", "password");
    int alice_id = db_create_user("alice", "password");
    int bob_id = db_create_user("bob", "password");
    assert(owner_id > 0 && alice_id > 0 && bob_id > 0);

    ClientSession owner, alice, bob;
    init_session(&owner, "owner", owner_id, 10);
    init_session(&alice, "alice", alice_id, 11);
    init_session(&bob, "bob", bob_id, 12);

    int room_id;
    assert(room_create(&owner, "Result room", 3, 300, &room_id) == ST_OK);
    assert(room_join(&alice, room_id) == ST_OK);
    assert(room_join(&bob, room_id) == ST_OK);

    char out[MAX_PAYLOAD_SIZE + 1];
    size_t out_len = 0;

    /* VIEW_RESULT: phòng không tồn tại -> 206, phòng WAITING -> 207 */
    assert(result_format_room(room_id + 100, out, sizeof(out), &out_len) == ST_ROOM_NOT_FOUND);
    assert(result_format_room(room_id, out, sizeof(out), &out_len) == ST_ROOM_BAD_STATE);
    assert(result_format_room(0, out, sizeof(out), &out_len) == ST_BAD_REQUEST);

    /* db_save_result: kiểm tra tham số */
    assert(db_save_result(room_id, "alice", 4, 3, 0) == ST_BAD_REQUEST);
    assert(db_save_result(room_id, "alice", -1, 3, 0) == ST_BAD_REQUEST);
    assert(db_save_result(room_id, "nobody", 1, 3, 0) == ST_BAD_REQUEST);
    assert(db_save_result(room_id + 100, "alice", 1, 3, 0) == ST_BAD_REQUEST);
    assert(db_save_result(0, "alice", 1, 3, 0) == ST_BAD_REQUEST);
    assert(db_save_result(room_id, NULL, 1, 3, 0) == ST_BAD_REQUEST);

    /* Lưu kết quả; bob và owner cùng 3 điểm nhưng bob nộp trước */
    long t0 = 1765000000L;
    assert(db_save_result(room_id, "alice", 1, 3, t0) == ST_OK);
    assert(db_save_result(room_id, "owner", 3, 3, t0 + 20) == ST_OK);
    assert(db_save_result(room_id, "bob", 3, 3, t0 + 10) == ST_OK);

    /* Khóa (room_id, user) chặn lưu trùng */
    assert(db_save_result(room_id, "alice", 3, 3, t0 + 30) == ST_SUBMIT_REJECTED);

    /* Vẫn 207 khi phòng đang RUNNING */
    char question_payload[MAX_PAYLOAD_SIZE + 1];
    size_t question_payload_len = 0;
    int question_count = 0;
    assert(room_start_exam(&owner, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_OK);
    assert(result_format_room(room_id, out, sizeof(out), &out_len) == ST_ROOM_BAD_STATE);

    /* db_get_room_results: sắp xếp điểm cao -> thấp, cùng điểm thì nộp trước đứng trước */
    char rows[1024];
    size_t rows_len = 0;
    assert(db_get_room_results(room_id, rows, sizeof(rows), &rows_len) == 3);
    assert(rows_len == strlen(rows));
    assert(strncmp(rows, "bob|3|3|", 8) == 0);
    const char *second = strchr(rows, '\n') + 1;
    assert(strncmp(second, "owner|3|3|", 10) == 0);
    const char *third = strchr(second, '\n') + 1;
    assert(strncmp(third, "alice|1|3|", 10) == 0);
    assert(strchr(third, '\n')[1] == '\0');

    /* Thời điểm nộp dạng "YYYY-MM-DD HH:MM:SS" */
    const char *ts = strrchr(strtok(rows, "\n"), '|') + 1;
    assert(strlen(ts) == 19 && ts[4] == '-' && ts[10] == ' ' && ts[13] == ':');

    /* Bộ đệm nhỏ: chỉ ghi những dòng vừa, không có dòng cắt dở */
    char small[24];
    size_t small_len = 0;
    assert(db_get_room_results(room_id, small, sizeof(small), &small_len) == 0);
    assert(small_len == 0 && small[0] == '\0');

    /* Phòng FINISHED -> xem được bảng điểm đầy đủ */
    assert(room_set_state(room_id, ROOM_FINISHED) == ST_OK);
    assert(result_format_room(room_id, out, sizeof(out), &out_len) == ST_OK);
    assert(out_len == strlen(out));
    assert(strncmp(out, "100|3\n", 6) == 0);
    assert(strncmp(out + 6, "bob|3|3|", 8) == 0);
    int lines = 0;
    for(const char *p = out; *p; p++) if(*p == '\n') lines++;
    assert(lines == 4);

    /* Phòng FINISHED chưa có ai nộp -> "100|0\n" */
    ClientSession owner2;
    int owner2_id = db_create_user("owner2", "password");
    assert(owner2_id > 0);
    init_session(&owner2, "owner2", owner2_id, 13);
    int empty_room;
    assert(room_create(&owner2, "Empty room", 1, 60, &empty_room) == ST_OK);
    assert(room_start_exam(&owner2, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_OK);
    assert(room_set_state(empty_room, ROOM_FINISHED) == ST_OK);
    assert(result_format_room(empty_room, out, sizeof(out), &out_len) == ST_OK);
    assert(strcmp(out, "100|0\n") == 0 && out_len == 6);

    db_disconnect();
    printf("test_room_results: OK\n");
    return 0;
}
