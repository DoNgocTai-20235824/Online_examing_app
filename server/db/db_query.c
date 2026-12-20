#include "db_query.h"
#include "db.h"
#include "hash.h"
#include "status.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

#define MAX_FINISHED_ROOMS_LISTED 100

static sqlite3_stmt *prepare(const char *sql){
    sqlite3_stmt *st = NULL;
    if(db_handle()) sqlite3_prepare_v2(db_handle(), sql, -1, &st, NULL);
    return st;
}

static void bind_text(sqlite3_stmt *st, int index, const char *text){
    sqlite3_bind_text(st, index, text, -1, SQLITE_TRANSIENT);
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
    char hash[PASSWORD_HASH_LEN];
    if(hash_password(password, hash) != 0) return ST_UNKNOWN_ERROR;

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

static int set_password(const char *username, const char *password){
    char hash[PASSWORD_HASH_LEN];
    if(hash_password(password, hash) != 0) return ST_UNKNOWN_ERROR;

    db_lock();
    sqlite3_stmt *st = prepare("UPDATE users SET password_hash = ? WHERE username = ?;");
    bind_text(st, 1, hash);
    bind_text(st, 2, username);
    int ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_handle()) == 1;
    sqlite3_finalize(st);
    db_unlock();
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

int db_verify_login(const char *username, const char *password, int *out_user_id){
    db_lock();
    sqlite3_stmt *st = prepare("SELECT id, password_hash FROM users WHERE username = ?;");
    bind_text(st, 1, username);
    int result = ST_UNKNOWN_ERROR, legacy = 0;
    int rc = sqlite3_step(st);
    if(rc == SQLITE_DONE){
        result = ST_WRONG_LOGIN;
    } else if(rc == SQLITE_ROW){
        const char *stored = (const char *)sqlite3_column_text(st, 1);
        *out_user_id = sqlite3_column_int(st, 0);
        result = verify_password(password, stored) ? ST_OK : ST_WRONG_LOGIN;
        legacy = password_hash_is_legacy(stored);
    }
    sqlite3_finalize(st);
    db_unlock();
    if(result == ST_OK && legacy) set_password(username, password);  // Lỗi thì lần sau làm lại
    return result;
}

int db_change_password(const char *username, const char *old_password, const char *new_password){
    int user_id;
    int status = db_verify_login(username, old_password, &user_id);
    return status == ST_OK ? set_password(username, new_password) : status;
}

int db_get_subject(int subject_id, char name[MAX_SUBJECT_LEN], int *question_count){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT CASE ?1 WHEN 0 THEN 'Ngẫu nhiên' ELSE (SELECT name FROM subjects WHERE id = ?1) END, "
        "(SELECT COUNT(*) FROM questions WHERE ?1 = 0 OR topic IN "
        "(SELECT code FROM topics WHERE subject_id = ?1));");
    sqlite3_bind_int(st, 1, subject_id);
    int result = ST_UNKNOWN_ERROR;
    if(sqlite3_step(st) == SQLITE_ROW){
        result = ST_BAD_REQUEST;
        if(sqlite3_column_type(st, 0) != SQLITE_NULL){
            copy_text(st, 0, name, MAX_SUBJECT_LEN);
            *question_count = sqlite3_column_int(st, 1);
            result = ST_OK;
        }
    }
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_list_subjects(char *out, size_t cap, size_t *len){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT s.id, REPLACE(s.name, '|', '/'), COUNT(q.id) FROM subjects s "
        "LEFT JOIN topics t ON t.subject_id = s.id LEFT JOIN questions q ON q.topic = t.code "
        "GROUP BY s.id ORDER BY s.id;");
    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW &&
          text_append(out, cap, len, "%d|%s|%d\n", sqlite3_column_int(st, 0),
                      sqlite3_column_text(st, 1), sqlite3_column_int(st, 2)))
        n++;
    sqlite3_finalize(st);
    db_unlock();
    return (rc == SQLITE_DONE || rc == SQLITE_ROW) ? n : -1;
}

int db_get_random_questions(int count, const char *difficulty, int subject_id, Question *out){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT q.id, content, option_a, option_b, option_c, option_d, answer, "
        "COALESCE(t.name, q.topic, '') "
        "FROM questions q LEFT JOIN topics t ON t.code = q.topic "
        "WHERE (?1 IS NULL OR difficulty = ?1) AND (?3 = 0 OR t.subject_id = ?3) "
        "ORDER BY RANDOM() LIMIT ?2;");
    bind_text(st, 1, difficulty);
    sqlite3_bind_int(st, 2, count);
    sqlite3_bind_int(st, 3, subject_id);

    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW){
        Question *q = &out[n++];
        q->id = sqlite3_column_int(st, 0);
        copy_text(st, 1, q->content, sizeof(q->content));
        for(int i = 0; i < 4; i++)
            copy_text(st, 2 + i, q->options[i], sizeof(q->options[i]));
        copy_text(st, 7, q->topic, sizeof(q->topic));
        q->answer = (char)sqlite3_column_text(st, 6)[0];
    }
    sqlite3_finalize(st);
    db_unlock();
    return rc == SQLITE_DONE ? n : -1;
}

int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int subject_id, int *out_room_id){
    db_lock();
    sqlite3_stmt *st = prepare(
        "INSERT INTO rooms (name, creator_id, num_questions, duration_sec, subject_id) "
        "VALUES (?, ?, ?, ?, NULLIF(?, 0));");
    bind_text(st, 1, name);
    sqlite3_bind_int(st, 2, creator_id);
    sqlite3_bind_int(st, 3, num_questions);
    sqlite3_bind_int(st, 4, duration_sec);
    sqlite3_bind_int(st, 5, subject_id);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    if(ok) *out_room_id = (int)sqlite3_last_insert_rowid(db_handle());
    sqlite3_finalize(st);
    db_unlock();
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

/* Gọi khi đang giữ khóa CSDL */
static int set_room_status(int room_id, const char *status){
    sqlite3_stmt *st = prepare(
        "UPDATE rooms SET status = ?1, "
        "start_time = COALESCE(start_time, CURRENT_TIMESTAMP) WHERE id = ?2;");
    bind_text(st, 1, status);
    sqlite3_bind_int(st, 2, room_id);
    int ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_handle()) == 1;
    sqlite3_finalize(st);
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

int db_set_room_status(int room_id, const char *status){
    db_lock();
    int result = set_room_status(room_id, status);
    db_unlock();
    return result;
}

int db_delete_waiting_room(int room_id){
    db_lock();
    sqlite3_stmt *st = prepare("DELETE FROM rooms WHERE id = ? AND status = 'waiting';");
    sqlite3_bind_int(st, 1, room_id);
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

/* Gọi khi đang giữ khóa CSDL */
static int save_result(int room_id, const char *username, int correct, int total,
                       long submit_time){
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
    return result;
}

int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time){
    db_lock();
    int result = save_result(room_id, username, correct, total, submit_time);
    db_unlock();
    return result;
}

static int run_sql(const char *sql){
    return sqlite3_exec(db_handle(), sql, NULL, NULL, NULL) == SQLITE_OK;
}

int db_finish_room(int room_id, const ExamScore *scores, int count, int total,
                   long submit_time){
    // Giữ khóa suốt giao dịch để lệnh của luồng khác không lọt vào và bị hủy theo
    db_lock();
    int ok = db_handle() && run_sql("BEGIN IMMEDIATE;");
    if(ok){
        for(int i = 0; i < count && ok; i++)
            ok = save_result(room_id, scores[i].username, scores[i].correct,
                             total, submit_time) == ST_OK;
        ok = ok && set_room_status(room_id, "finished") == ST_OK && run_sql("COMMIT;");
        if(!ok) run_sql("ROLLBACK;");
    }
    db_unlock();
    return ok ? ST_OK : ST_UNKNOWN_ERROR;
}

int db_finish_interrupted_rooms(void){
    db_lock();
    int n = run_sql("UPDATE rooms SET status = 'finished' WHERE status = 'running';")
            ? sqlite3_changes(db_handle()) : -1;
    db_unlock();
    return n;
}

int db_load_waiting_rooms(WaitingRoom *out, int cap){
    db_lock();
    sqlite3_stmt *st = prepare(
        "DELETE FROM rooms WHERE status = 'waiting' AND id NOT IN (SELECT MAX(id) FROM rooms "
        "WHERE status = 'waiting' GROUP BY creator_id ORDER BY MAX(id) DESC LIMIT ?);");
    sqlite3_bind_int(st, 1, cap);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);

    int n = 0, rc = SQLITE_ERROR;
    if(ok){
        st = prepare(
            "SELECT r.id, r.name, u.username, r.num_questions, r.duration_sec, "
            "COALESCE(r.subject_id, 0), COALESCE(s.name, 'Ngẫu nhiên') "
            "FROM rooms r JOIN users u ON u.id = r.creator_id "
            "LEFT JOIN subjects s ON s.id = r.subject_id WHERE r.status = 'waiting' ORDER BY r.id;");
        while((rc = sqlite3_step(st)) == SQLITE_ROW && n < cap){
            WaitingRoom *r = &out[n++];
            r->id = sqlite3_column_int(st, 0);
            copy_text(st, 1, r->name, sizeof(r->name));
            copy_text(st, 2, r->owner, sizeof(r->owner));
            r->num_questions = sqlite3_column_int(st, 3);
            r->duration = sqlite3_column_int(st, 4);
            r->subject_id = sqlite3_column_int(st, 5);
            copy_text(st, 6, r->subject, sizeof(r->subject));
        }
        sqlite3_finalize(st);
    }
    db_unlock();
    return rc == SQLITE_DONE ? n : -1;
}

int db_list_finished_rooms(char *out, size_t cap, size_t *len){
    db_lock();
    sqlite3_stmt *st = prepare(
        "SELECT r.id, r.name, COALESCE((SELECT REPLACE(name, '|', '/') FROM subjects "
        "WHERE id = r.subject_id), 'Ngẫu nhiên'), u.username, "
        "(SELECT COUNT(*) FROM results WHERE room_id = r.id) "
        "FROM rooms r JOIN users u ON u.id = r.creator_id "
        "WHERE r.status = 'finished' ORDER BY r.id DESC LIMIT ?;");
    sqlite3_bind_int(st, 1, MAX_FINISHED_ROOMS_LISTED);
    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW &&
          text_append(out, cap, len, "%d|%s|%s|%s|%d|FINISHED\n",
                      sqlite3_column_int(st, 0), sqlite3_column_text(st, 1),
                      sqlite3_column_text(st, 2), sqlite3_column_text(st, 3),
                      sqlite3_column_int(st, 4)))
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
