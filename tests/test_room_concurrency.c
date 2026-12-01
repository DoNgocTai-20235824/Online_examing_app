#include "db.h"
#include "db_query.h"
#include "room.h"
#include "status.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CLIENT_COUNT 8

typedef struct {
    ClientSession session;
    int status;
    int room_id;
} ClientTask;

static void *create_room(void *arg){
    ClientTask *client = arg;
    client->status = room_create(&client->session, "Concurrent room", 10, 300,
                                 &client->room_id);
    return NULL;
}

int main(void){
    char db_path[] = "/tmp/room-test-XXXXXX";
    int fd = mkstemp(db_path);
    assert(fd >= 0);
    assert(close(fd) == 0);
    assert(db_connect(db_path) == 0);
    assert(db_exec_file(DB_SCHEMA_PATH) == 0);

    ClientTask clients[CLIENT_COUNT] = {0};
    pthread_t threads[CLIENT_COUNT];

    for(int i = 0; i < CLIENT_COUNT; i++){
        char username[32];
        snprintf(username, sizeof(username), "client_%d", i);
        int user_id = db_create_user(username, "password");
        assert(user_id > 0);

        clients[i].session.sockfd = i + 1;
        clients[i].session.user_id = user_id;
        clients[i].session.current_room_id = -1;
        clients[i].session.is_authencated = 1;
        snprintf(clients[i].session.username,
                 sizeof(clients[i].session.username), "%s", username);
        clients[i].room_id = -1;

        assert(pthread_create(&threads[i], NULL, create_room, &clients[i]) == 0);
    }

    for(int i = 0; i < CLIENT_COUNT; i++)
        assert(pthread_join(threads[i], NULL) == 0);

    for(int i = 0; i < CLIENT_COUNT; i++){
        assert(clients[i].status == ST_OK);
        assert(clients[i].room_id > 0);
        assert(clients[i].session.current_room_id == clients[i].room_id);

        Room room;
        assert(room_get_snapshot(clients[i].room_id, &room) == 1);
        assert(room.member_count == 1);
        assert(strcmp(room.members[0].username,
                      clients[i].session.username) == 0);
    }

    sqlite3_stmt *stmt = NULL;
    assert(sqlite3_prepare_v2(db_handle(), "SELECT COUNT(*) FROM rooms;",
                              -1, &stmt, NULL) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == CLIENT_COUNT);
    assert(sqlite3_finalize(stmt) == SQLITE_OK);

    db_disconnect();
    assert(unlink(db_path) == 0);
    puts("PASS: concurrent clients created rooms successfully");
    return 0;
}
