#include "db_query.h"
#include "db.h"
#include "hash.h"
#include "status.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

#define MAX_FINISHED_ROOMS_LISTED 100

/* Khuôn chung: db_lock -> prepare -> bind -> step -> finalize -> db_unlock.
   prepare() có thể trả NULL; sqlite3_* nhận NULL an toàn nên chỉ cần kiểm tra step. */
static sqlite3_stmt *prepare(const char *sql){
    sqlite3_stmt *st = NULL;
    if(db_handle()) sqlite3_prepare_v2(db_handle(), sql, -1, &st, NULL);
    return st;
}

static void bind_text(sqlite3_stmt *st, int index, const char *text){
    sqlite3_bind_text(st, index, text, -1, SQLITE_TRANSIENT);   // NULL -> SQL NULL
}

static int is_unique_violation(void){
    return db_handle() &&
           sqlite3_extended_errcode(db_handle()) == SQLITE_CONSTRAINT_UNIQUE;
}

/* Thay ký tự phân tách của giao thức để không vỡ định dạng gói */
static void copy_text(sqlite3_stmt *st, int col, char *dst, size_t cap){
    snprintf(dst, cap, "%s", (const char *)sqlite3_column_text(st, col));
    for(char *p = dst; *p; p++){
        if(*p == '|') *p = '/';
        else if(*p == '\n' || *p == '\r') *p = ' ';
    }
}

int db_register_user(const char *username, const char *password){
    char hash[SHA256_HEX_LEN];
    hash_password(password, hash);

    db_lock();
    sqlite3_stmt *st = prepare("INSERT INTO users (username, password_hash) VALUES (?, ?);");
    bind_text(st, 1, username);
    bind_text(st, 2, hash);
    int result = ST_UNKNOWN_ERROR;
    if(sqlite3_step(st) == SQLITE_DONE) result = ST_OK;
    else if(is_unique_violation())      result = ST_USER_EXISTS;
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_verify_login(const char *username, const char *password, int *out_user_id){
    db_lock();
    sqlite3_stmt *st = prepare("SELECT id, password_hash FROM users WHERE username = ?;");
    bind_text(st, 1, username);
    int result = ST_UNKNOWN_ERROR;
    int rc = sqlite3_step(st);
    if(rc == SQLITE_DONE){
        result = ST_WRONG_LOGIN;
    } else if(rc == SQLITE_ROW){
        *out_user_id = sqlite3_column_int(st, 0);
        result = verify_password(password, (const char *)sqlite3_column_text(st, 1))
                 ? ST_OK : ST_WRONG_LOGIN;
    }
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_get_random_questions(int count, const char *difficulty, Question *out){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT id, content, option_a, option_b, option_c, option_d, answer "
        "FROM questions WHERE (?1 IS NULL OR difficulty = ?1) "
        "ORDER BY RANDOM() LIMIT ?2;");
    bind_text(st, 1, difficulty);
    sqlite3_bind_int(st, 2, count);

    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW){
        Question *q = &out[n++];
        q->id = sqlite3_column_int(st, 0);
        copy_text(st, 1, q->content, sizeof(q->content));
        for(int i = 0; i < 4; i++)
            copy_text(st, 2 + i, q->options[i], sizeof(q->options[i]));
        q->answer = (char)sqlite3_column_text(st, 6)[0];
    }
    sqlite3_finalize(st);
    db_unlock();
    return rc == SQLITE_DONE ? n : -1;
}

int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int *out_room_id){
    db_lock();
    sqlite3_stmt *st = prepare(
        "INSERT INTO rooms (name, creator_id, num_questions, duration_sec) "
        "VALUES (?, ?, ?, ?);");
    bind_text(st, 1, name);
    sqlite3_bind_int(st, 2, creator_id);
    sqlite3_bind_int(st, 3, num_questions);
    sqlite3_bind_int(st, 4, duration_sec);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    if(ok) *out_room_id = (int)sqlite3_last_insert_rowid(db_handle());
    sqlite3_finalize(st);
    db_unlock();
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

int db_set_room_status(int room_id, const char *status){
    db_lock();
    sqlite3_stmt *st = prepare(
        "UPDATE rooms SET status = ?1, "
        "start_time = COALESCE(start_time, CURRENT_TIMESTAMP) WHERE id = ?2;");
    bind_text(st, 1, status);
    sqlite3_bind_int(st, 2, room_id);
    int ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_handle()) == 1;
    sqlite3_finalize(st);
    db_unlock();
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

int db_check_room_finished(int room_id){
    db_lock();
    sqlite3_stmt *st = prepare("SELECT status = 'finished' FROM rooms WHERE id = ?;");
    sqlite3_bind_int(st, 1, room_id);
    int result = ST_UNKNOWN_ERROR;
    int rc = sqlite3_step(st);
    if(rc == SQLITE_DONE)     result = ST_ROOM_NOT_FOUND;
    else if(rc == SQLITE_ROW) result = sqlite3_column_int(st, 0) ? ST_OK : ST_ROOM_BAD_STATE;
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time){
    db_lock();
    sqlite3_stmt *st = prepare(
        "INSERT INTO results (user_id, room_id, score, total, submitted_at) VALUES "
        "((SELECT id FROM users WHERE username = ?1), ?2, ?3, ?4, datetime(?5, 'unixepoch'));");
    bind_text(st, 1, username);
    sqlite3_bind_int(st, 2, room_id);
    sqlite3_bind_int(st, 3, correct);
    sqlite3_bind_int(st, 4, total);
    sqlite3_bind_int64(st, 5, submit_time);
    int result = ST_UNKNOWN_ERROR;
    if(sqlite3_step(st) == SQLITE_DONE) result = ST_OK;
    else if(is_unique_violation())      result = ST_SUBMIT_REJECTED;
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_list_finished_rooms(char *out, size_t cap, size_t *len){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT r.id, r.name, u.username, "
        "(SELECT COUNT(*) FROM results WHERE room_id = r.id) "
        "FROM rooms r JOIN users u ON u.id = r.creator_id "
        "WHERE r.status = 'finished' ORDER BY r.id DESC LIMIT ?;");
    sqlite3_bind_int(st, 1, MAX_FINISHED_ROOMS_LISTED);
    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW &&
          text_append(out, cap, len, "%d|%s|%s|%d|FINISHED\n",
                      sqlite3_column_int(st, 0), sqlite3_column_text(st, 1),
                      sqlite3_column_text(st, 2), sqlite3_column_int(st, 3)))
        n++;
    sqlite3_finalize(st);
    db_unlock();
    return (rc == SQLITE_DONE || rc == SQLITE_ROW) ? n : -1;
}

int db_get_room_results(int room_id, char *out, size_t cap, size_t *len){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT u.username, r.score, r.total, datetime(r.submitted_at, 'localtime') "
        "FROM results r JOIN users u ON u.id = r.user_id WHERE r.room_id = ? "
        "ORDER BY r.score DESC, r.submitted_at, u.username;");
    sqlite3_bind_int(st, 1, room_id);
    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW &&
          text_append(out, cap, len, "%s|%d|%d|%s\n",
                      sqlite3_column_text(st, 0), sqlite3_column_int(st, 1),
                      sqlite3_column_int(st, 2), sqlite3_column_text(st, 3)))
        n++;
    sqlite3_finalize(st);
    db_unlock();
    return (rc == SQLITE_DONE || rc == SQLITE_ROW) ? n : -1;
}
