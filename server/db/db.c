#include "db.h"
#include <stdio.h>
#include <stdlib.h>

static sqlite3 *g_db = NULL;
static pthread_mutex_t g_db_lock = PTHREAD_MUTEX_INITIALIZER;

void db_lock(void){
    pthread_mutex_lock(&g_db_lock);
}

void db_unlock(void){
    pthread_mutex_unlock(&g_db_lock);
}

int db_connect(const char *path){
    if(!path) path = DB_DEFAULT_PATH;

    db_lock();
    if(g_db){
        db_unlock();
        return 0;
    }

    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if(sqlite3_open_v2(path, &g_db, flags, NULL) != SQLITE_OK){
        fprintf(stderr, "[DB] Không mở được '%s': %s\n", path, sqlite3_errmsg(g_db));
        sqlite3_close(g_db);
        g_db = NULL;
        db_unlock();
        return -1;
    }

    // SQLite mặc định tắt kiểm tra khóa ngoại
    sqlite3_exec(g_db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);
    sqlite3_busy_timeout(g_db, 3000);
    db_unlock();
    return 0;
}

void db_disconnect(void){
    db_lock();
    if(g_db){
        sqlite3_close(g_db);
        g_db = NULL;
    }
    db_unlock();
}

sqlite3 *db_handle(void){
    return g_db;
}

int db_exec_file(const char *sql_path){
    if(!sql_path) return -1;

    FILE *f = fopen(sql_path, "rb");
    if(!f){
        fprintf(stderr, "[DB] Không mở được file SQL '%s'\n", sql_path);
        return -1;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    if(size < 0){
        fclose(f);
        return -1;
    }

    char *sql = malloc((size_t)size + 1);
    if(!sql){
        fclose(f);
        return -1;
    }
    size_t got = fread(sql, 1, (size_t)size, f);
    sql[got] = '\0';
    fclose(f);

    char *err = NULL;
    db_lock();
    if(!g_db){
        db_unlock();
        free(sql);
        return -1;
    }
    int rc = sqlite3_exec(g_db, sql, NULL, NULL, &err);
    db_unlock();
    free(sql);
    if(rc != SQLITE_OK){
        fprintf(stderr, "[DB] Lỗi thực thi '%s': %s\n", sql_path, err ? err : "unknown");
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

int db_upgrade(void){
    int ok = 0;
    db_lock();
    if(g_db){
        sqlite3_stmt *st = NULL;
        ok = sqlite3_prepare_v2(g_db, "SELECT subject_id FROM rooms;", -1, &st, NULL) == SQLITE_OK ||
             sqlite3_exec(g_db, "ALTER TABLE rooms ADD COLUMN subject_id INTEGER REFERENCES subjects(id);",
                          NULL, NULL, NULL) == SQLITE_OK;
        sqlite3_finalize(st);
    }
    db_unlock();
    return ok ? 0 : -1;
}
