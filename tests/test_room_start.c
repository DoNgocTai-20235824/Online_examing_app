#include "db.h"
#include "db_query.h"
#include "room.h"
#include "status.h"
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
        "('Question one', 'A1', 'B1', 'C1', 'D1', 'A'), "
        "('Question two', 'A2', 'B2', 'C2', 'D2', 'B'), "
        "('Question three', 'A3', 'B3', 'C3', 'D3', 'C');",
        NULL, NULL, NULL) == SQLITE_OK);

    int owner_id = db_create_user("exam_owner", "password");
    int member_id = db_create_user("exam_member", "password");
    int second_owner_id = db_create_user("second_owner", "password");
    assert(owner_id > 0 && member_id > 0 && second_owner_id > 0);

    ClientSession owner, member, second_owner;
    init_session(&owner, "exam_owner", owner_id, 10);
    init_session(&member, "exam_member", member_id, 11);
    init_session(&second_owner, "second_owner", second_owner_id, 12);

    int room_id;
    assert(room_create(&owner, "Exam room", 3, 300, &room_id) == ST_OK);
    assert(room_join(&member, room_id) == ST_OK);

    char question_payload[MAX_PAYLOAD_SIZE + 1];
    size_t question_payload_len = 0;
    int question_count = 0;
    assert(room_start_exam(&member, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_NO_PERMISSION);

    assert(room_start_exam(&owner, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_OK);
    assert(question_count == 3);
    assert(question_payload_len == strlen(question_payload));
    assert(strncmp(question_payload, "100|3|300\n", 10) == 0);
    int question_lines = 0;
    for(const char *line = strchr(question_payload, '\n') + 1;
        *line; line = strchr(line, '\n') + 1){
        int separators = 0;
        for(const char *p = line; *p && *p != '\n'; p++)
            if(*p == '|') separators++;
        assert(separators == 5);
        question_lines++;
    }
    assert(question_lines == question_count);

    Room room;
    assert(room_get_snapshot(room_id, &room) == 1);
    assert(room.state == ROOM_RUNNING);
    assert(room.start_time > 0);
    assert(room.end_time == room.start_time + room.duration);
    for(int i = 0; i < question_count; i++){
        assert(room.qids[i] > 0);
        for(int j = 0; j < i; j++)
            assert(room.qids[i] != room.qids[j]);
    }
    assert(room_start_exam(&owner, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_ROOM_BAD_STATE);

    assert(sqlite3_exec(db_handle(), "DELETE FROM questions WHERE id > 3;",
                        NULL, NULL, NULL) == SQLITE_OK);
    int insufficient_room_id;
    assert(room_create(&second_owner, "Insufficient questions", 4, 300,
                       &insufficient_room_id) == ST_OK);
    assert(room_start_exam(&second_owner, question_payload, sizeof(question_payload),
                           &question_payload_len, &question_count) == ST_NOT_ENOUGH_QUESTIONS);
    assert(room_get_snapshot(insufficient_room_id, &room) == 1);
    assert(room.state == ROOM_WAITING);

    db_disconnect();
    puts("PASS: START_EXAM checks ownership and selects questions before starting");
    return 0;
}
