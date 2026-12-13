/**
 * @file    db_query.c
 * @brief   Cài đặt các truy vấn người dùng, câu hỏi và phòng thi.
 */
#include "db_query.h"
#include "db.h"
#include "status.h"
#include <stdio.h>
#include <string.h>

/* Sao chép giá trị cột TEXT vào bộ đệm có giới hạn; cột NULL -> chuỗi rỗng */
static void copy_col(sqlite3_stmt *st, int col, char *dst, size_t size){
    const unsigned char *s = sqlite3_column_text(st, col);
    snprintf(dst, size, "%s", s ? (const char *)s : "");
}

int db_get_user_by_username(const char *username, User *out){
    if(!username || !out) return -1;
    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return -1;
    }

    const char *sql = "SELECT id, username, password_hash, role FROM users WHERE username = ?;";
    sqlite3_stmt *st;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK){
        db_unlock();
        return -1;
    }
    sqlite3_bind_text(st, 1, username, -1, SQLITE_STATIC);

    int rc = sqlite3_step(st);
    int ret;
    if(rc == SQLITE_ROW){
        out->id = sqlite3_column_int(st, 0);
        copy_col(st, 1, out->username, sizeof(out->username));
        copy_col(st, 2, out->password_hash, sizeof(out->password_hash));
        copy_col(st, 3, out->role, sizeof(out->role));
        ret = 0;
    } else if(rc == SQLITE_DONE){
        ret = 1;
    } else {
        ret = -1;
    }
    sqlite3_finalize(st);
    db_unlock();
    return ret;
}

static int db_create_user_locked(const char *username, const char *password){
    sqlite3 *db = db_handle();
    if(!db) return -1;

    char hex[SHA256_HEX_LEN];
    hash_password(password, hex);

    const char *sql = "INSERT INTO users (username, password_hash) VALUES (?, ?);";
    sqlite3_stmt *st;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, username, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, hex, -1, SQLITE_STATIC);

    int rc = sqlite3_step(st);
    int ret;
    if(rc == SQLITE_DONE){
        ret = (int)sqlite3_last_insert_rowid(db);
    } else if(sqlite3_extended_errcode(db) == SQLITE_CONSTRAINT_UNIQUE){
        ret = 0;    /* Vi phạm ràng buộc UNIQUE(username) */
    } else {
        ret = -1;
    }
    sqlite3_finalize(st);
    return ret;
}

int db_create_user(const char *username, const char *password){
    if(!username || !password || username[0] == '\0') return -1;
    db_lock();
    int result = db_create_user_locked(username, password);
    db_unlock();
    return result;
}

int db_register_user(const char *username, const char *password){
    if(!username || username[0] == '\0' || !password)
        return ST_UNKNOWN_ERROR;
    db_lock();
    int rc = db_create_user_locked(username, password);
    db_unlock();

    if(rc > 0)  return ST_OK;            /* rc = id người dùng mới            */
    if(rc == 0) return ST_USER_EXISTS;   /* Vi phạm UNIQUE(username)          */
    return ST_UNKNOWN_ERROR;
}

int db_verify_login(const char *username, const char *password, int *out_user_id){
    int id = db_check_login(username, password);   /* id > 0 | 0 sai | -1 lỗi */
    if(id < 0) return ST_UNKNOWN_ERROR;
    if(id == 0) return ST_WRONG_LOGIN;             /* Không báo rõ sai tên hay sai mật khẩu */
    if(out_user_id) *out_user_id = id;
    return ST_OK;
}

int db_check_login(const char *username, const char *password){
    User u;
    int rc = db_get_user_by_username(username, &u);
    if(rc < 0) return -1;
    if(rc == 1) return 0;
    return verify_password(password, u.password_hash) ? u.id : 0;
}

int db_load_questions(Question *out, int max_count, const char *difficulty){
    if(!out || max_count <= 0) return -1;
    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return -1;
    }

    /* Tham số ?1 = NULL vô hiệu hóa điều kiện lọc độ khó;
       ORDER BY RANDOM() xáo trộn thứ tự câu hỏi cho mỗi lượt nạp. */
    const char *sql =
        "SELECT id, content, option_a, option_b, option_c, option_d, answer, difficulty "
        "FROM questions WHERE (?1 IS NULL OR difficulty = ?1) "
        "ORDER BY RANDOM() LIMIT ?2;";
    sqlite3_stmt *st;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK){
        db_unlock();
        return -1;
    }
    if(difficulty) sqlite3_bind_text(st, 1, difficulty, -1, SQLITE_STATIC);
    else           sqlite3_bind_null(st, 1);
    sqlite3_bind_int(st, 2, max_count);

    int n = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW && n < max_count){
        Question *q = &out[n];
        q->id = sqlite3_column_int(st, 0);
        copy_col(st, 1, q->content, sizeof(q->content));
        for(int i = 0; i < 4; i++){
            copy_col(st, 2 + i, q->options[i], sizeof(q->options[i]));
        }
        const unsigned char *ans = sqlite3_column_text(st, 6);
        q->answer = ans ? (char)ans[0] : '?';
        copy_col(st, 7, q->difficulty, sizeof(q->difficulty));
        n++;
    }
    sqlite3_finalize(st);
    int result = (rc == SQLITE_ROW || rc == SQLITE_DONE) ? n : -1;
    db_unlock();
    return result;
}

int db_get_random_questions(int count, const char *difficulty, Question *out){
    if(count <= 0 || !out) return -1;
    if(difficulty &&
       strcmp(difficulty, "easy") != 0 &&
       strcmp(difficulty, "medium") != 0 &&
       strcmp(difficulty, "hard") != 0)
        return -1;

    /* db_load_questions đã chọn ngẫu nhiên bằng ORDER BY RANDOM() LIMIT,
       mỗi id xuất hiện tối đa một lần nên không có câu trùng. */
    return db_load_questions(out, count, difficulty);
}

int db_create_room(const char *name, int creator_id, int num_questions,
                   int duration_sec, int *out_room_id){
    if(!name || name[0] == '\0' || creator_id <= 0 ||
       num_questions <= 0 || duration_sec <= 0)
        return ST_BAD_REQUEST;

    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return ST_UNKNOWN_ERROR;
    }

    const char *sql =
        "INSERT INTO rooms (name, creator_id, num_questions, duration_sec) "
        "VALUES (?, ?, ?, ?);";
    sqlite3_stmt *st = NULL;
    int result = ST_UNKNOWN_ERROR;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK &&
       sqlite3_bind_text(st, 1, name, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
       sqlite3_bind_int(st, 2, creator_id) == SQLITE_OK &&
       sqlite3_bind_int(st, 3, num_questions) == SQLITE_OK &&
       sqlite3_bind_int(st, 4, duration_sec) == SQLITE_OK){
        int rc = sqlite3_step(st);
        if(rc == SQLITE_DONE){
            if(out_room_id)
                *out_room_id = (int)sqlite3_last_insert_rowid(db);
            result = ST_OK;
        } else if((sqlite3_extended_errcode(db) & 0xff) == SQLITE_CONSTRAINT){
            result = ST_BAD_REQUEST;
        }
    }

    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_update_room_state(int room_id, const char *status){
    if(room_id <= 0 || !status ||
       (strcmp(status, "waiting") != 0 &&
        strcmp(status, "running") != 0 &&
        strcmp(status, "finished") != 0))
        return ST_BAD_REQUEST;

    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return ST_UNKNOWN_ERROR;
    }

    sqlite3_stmt *st = NULL;
    int result = ST_UNKNOWN_ERROR;
    const char *select_sql = "SELECT status FROM rooms WHERE id = ?;";
    if(sqlite3_prepare_v2(db, select_sql, -1, &st, NULL) != SQLITE_OK)
        goto done;
    if(sqlite3_bind_int(st, 1, room_id) != SQLITE_OK)
        goto done;

    int rc = sqlite3_step(st);
    if(rc == SQLITE_DONE){
        result = ST_ROOM_NOT_FOUND;
        goto done;
    }
    if(rc != SQLITE_ROW)
        goto done;

    const unsigned char *current_text = sqlite3_column_text(st, 0);
    char current[16];
    if(!current_text || snprintf(current, sizeof(current), "%s", current_text) >= (int)sizeof(current))
        goto done;
    sqlite3_finalize(st);
    st = NULL;

    if(strcmp(current, status) == 0){
        result = ST_OK;
        goto done;
    }
    if(!((strcmp(current, "waiting") == 0 && strcmp(status, "running") == 0) ||
         (strcmp(current, "running") == 0 && strcmp(status, "finished") == 0))){
        result = ST_ROOM_BAD_STATE;
        goto done;
    }

    const char *update_sql =
        "UPDATE rooms SET status = ?, "
        "start_time = CASE WHEN ? = 'running' "
        "THEN COALESCE(start_time, CURRENT_TIMESTAMP) ELSE start_time END "
        "WHERE id = ? AND status = ?;";
    if(sqlite3_prepare_v2(db, update_sql, -1, &st, NULL) != SQLITE_OK)
        goto done;
    if(sqlite3_bind_text(st, 1, status, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
       sqlite3_bind_text(st, 2, status, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
       sqlite3_bind_int(st, 3, room_id) != SQLITE_OK ||
       sqlite3_bind_text(st, 4, current, -1, SQLITE_TRANSIENT) != SQLITE_OK)
        goto done;
    if(sqlite3_step(st) != SQLITE_DONE)
        goto done;
    result = sqlite3_changes(db) == 1 ? ST_OK : ST_ROOM_BAD_STATE;

done:
    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_save_result(int room_id, const char *username, int correct, int total,
                   long submit_time){
    if(room_id <= 0 || !username || username[0] == '\0' ||
       total <= 0 || correct < 0 || correct > total)
        return ST_BAD_REQUEST;

    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return ST_UNKNOWN_ERROR;
    }

    /* Lấy user_id ngay trong câu INSERT; không có user thì không chèn dòng nào.
       submitted_at lưu theo UTC giống mặc định CURRENT_TIMESTAMP của bảng. */
    const char *sql =
        "INSERT INTO results (user_id, room_id, score, total, submitted_at) "
        "SELECT id, ?1, ?2, ?3, "
        "CASE WHEN ?4 > 0 THEN datetime(?4, 'unixepoch') ELSE CURRENT_TIMESTAMP END "
        "FROM users WHERE username = ?5;";
    sqlite3_stmt *st = NULL;
    int result = ST_UNKNOWN_ERROR;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK &&
       sqlite3_bind_int(st, 1, room_id) == SQLITE_OK &&
       sqlite3_bind_int(st, 2, correct) == SQLITE_OK &&
       sqlite3_bind_int(st, 3, total) == SQLITE_OK &&
       sqlite3_bind_int64(st, 4, (sqlite3_int64)submit_time) == SQLITE_OK &&
       sqlite3_bind_text(st, 5, username, -1, SQLITE_TRANSIENT) == SQLITE_OK){
        int rc = sqlite3_step(st);
        if(rc == SQLITE_DONE)
            result = sqlite3_changes(db) == 1 ? ST_OK : ST_BAD_REQUEST;
        else if(sqlite3_extended_errcode(db) == SQLITE_CONSTRAINT_UNIQUE)
            result = ST_SUBMIT_REJECTED;
        else if((sqlite3_extended_errcode(db) & 0xff) == SQLITE_CONSTRAINT)
            result = ST_BAD_REQUEST;    /* vd room_id không có trong bảng rooms */
    }

    sqlite3_finalize(st);
    db_unlock();
    return result;
}

int db_get_room_results(int room_id, char *out, size_t cap, size_t *out_len){
    if(room_id <= 0 || !out || cap == 0 || !out_len) return -1;
    out[0] = '\0';
    *out_len = 0;

    db_lock();
    sqlite3 *db = db_handle();
    if(!db){
        db_unlock();
        return -1;
    }

    const char *sql =
        "SELECT u.username, r.score, r.total, "
        "datetime(r.submitted_at, 'localtime') "
        "FROM results r JOIN users u ON u.id = r.user_id "
        "WHERE r.room_id = ? "
        "ORDER BY r.score DESC, r.submitted_at ASC, u.username ASC;";
    sqlite3_stmt *st = NULL;
    if(sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK ||
       sqlite3_bind_int(st, 1, room_id) != SQLITE_OK){
        sqlite3_finalize(st);
        db_unlock();
        return -1;
    }

    size_t len = 0;
    int written = 0, rc;
    while((rc = sqlite3_step(st)) == SQLITE_ROW){
        char username[MAX_USERNAME_LEN], submitted[32];
        copy_col(st, 0, username, sizeof(username));
        copy_col(st, 3, submitted, sizeof(submitted));
        int n = snprintf(out + len, cap - len, "%s|%d|%d|%s\n", username,
                         sqlite3_column_int(st, 1), sqlite3_column_int(st, 2),
                         submitted);
        if(n < 0 || (size_t)n >= cap - len){
            out[len] = '\0';            /* Bỏ dòng bị cắt dở */
            rc = SQLITE_DONE;
            break;
        }
        len += (size_t)n;
        written++;
    }
    sqlite3_finalize(st);
    db_unlock();

    if(rc != SQLITE_DONE){
        out[0] = '\0';
        return -1;
    }
    *out_len = len;
    return written;
}
