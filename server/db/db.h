/* Một kết nối SQLite dùng chung cho mọi luồng */
#ifndef DB_H
#define DB_H

#include <sqlite3.h>
#include <pthread.h>

#define DB_DEFAULT_PATH   "database/exam.db"
#define DB_SCHEMA_PATH    "database/schema.sql"
#define DB_SEED_PATH      "database/seed.sql"

/* path NULL: dùng DB_DEFAULT_PATH */
int db_connect(const char *path);

void db_disconnect(void);
sqlite3 *db_handle(void);

/* Giữ khóa trong cả truy vấn (prepare -> finalize), không chỉ từng lệnh sqlite3_* */
void db_lock(void);
void db_unlock(void);

int db_exec_file(const char *sql_path);

/* Thêm cột còn thiếu cho CSDL tạo từ bản cũ. Gọi sau khi chạy schema.sql. */
int db_upgrade(void);

#endif
