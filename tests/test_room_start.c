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
    assert(db_exec_file(DB_SEED_PATH) == 0);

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

    assert(room_start_exam(&member, NULL) == ST_NO_PERMISSION);

    int question_count = 0;
    assert(room_start_exam(&owner, &question_count) == ST_OK);
    assert(question_count == 3);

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
    assert(room_start_exam(&owner, NULL) == ST_ROOM_BAD_STATE);

    assert(sqlite3_exec(db_handle(), "DELETE FROM questions WHERE id > 3;",
                        NULL, NULL, NULL) == SQLITE_OK);
    int insufficient_room_id;
    assert(room_create(&second_owner, "Insufficient questions", 4, 300,
                       &insufficient_room_id) == ST_OK);
    assert(room_start_exam(&second_owner, NULL) == ST_NOT_ENOUGH_QUESTIONS);
    assert(room_get_snapshot(insufficient_room_id, &room) == 1);
    assert(room.state == ROOM_WAITING);

    db_disconnect();
    puts("PASS: START_EXAM checks ownership and selects questions before starting");
    return 0;
}
