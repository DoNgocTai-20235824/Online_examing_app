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

    int owner1_id = db_create_user("owner_one", "password");
    int owner2_id = db_create_user("owner_two", "password");
    int guest1_id = db_create_user("guest_one", "password");
    int guest2_id = db_create_user("guest_two", "password");
    assert(owner1_id > 0 && owner2_id > 0 && guest1_id > 0 && guest2_id > 0);

    ClientSession owner1, owner2, guest1, guest2;
    init_session(&owner1, "owner_one", owner1_id, 10);
    init_session(&owner2, "owner_two", owner2_id, 11);
    init_session(&guest1, "guest_one", guest1_id, 12);
    init_session(&guest2, "guest_two", guest2_id, 13);

    int room1_id, room2_id;
    assert(room_create(&owner1, "Waiting room", 10, 300, &room1_id) == ST_OK);
    assert(room_create(&owner2, "Another room", 10, 300, &room2_id) == ST_OK);

    assert(room_join(&guest1, room1_id) == ST_OK);
    assert(guest1.current_room_id == room1_id);
    Room room;
    assert(room_get_snapshot(room1_id, &room) == 1);
    assert(room.member_count == 2);
    assert(strcmp(room.members[1].username, "guest_one") == 0);

    assert(room_join(&guest1, room2_id) == ST_ROOM_BAD_STATE);
    assert(room_join(&guest2, 999999) == ST_ROOM_NOT_FOUND);

    assert(room_set_state(room2_id, ROOM_RUNNING) == ST_OK);
    assert(room_join(&guest2, room2_id) == ST_ROOM_BAD_STATE);
    assert(guest2.current_room_id == -1);

    room_leave(&guest1);
    assert(guest1.current_room_id == -1);
    assert(room_get_snapshot(room1_id, &room) == 1);
    assert(room.member_count == 1);
    assert(strcmp(room.members[0].username, "owner_one") == 0);

    assert(room_join(&guest1, room1_id) == ST_OK);
    assert(room_set_state(room1_id, ROOM_RUNNING) == ST_OK);
    assert(room_get_snapshot(room1_id, &room) == 1);
    Participant *disconnected = room_find_member(&room, "guest_one");
    assert(disconnected != NULL);
    assert(disconnected->submitted == 0);
    assert(disconnected->correct == 0);
    assert(disconnected->submit_time == 0);

    room_leave(&guest1);
    assert(guest1.current_room_id == -1);
    assert(room_get_snapshot(room1_id, &room) == 1);
    assert(room.member_count == 2);
    disconnected = room_find_member(&room, "guest_one");
    assert(disconnected != NULL);
    assert(disconnected->fd == -1);
    assert(disconnected->submitted == 0);
    assert(disconnected->correct == 0);
    assert(disconnected->submit_time == 0);

    db_disconnect();
    puts("PASS: room leave removes waiting members and retains disconnected exam members");
    return 0;
}
