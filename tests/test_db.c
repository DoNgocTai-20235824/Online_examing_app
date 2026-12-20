#include "db/db_query.h"
#include "db/hash.h"
#include "status.h"
#include "test_util.h"

static void test_hash(void){
    /* Giá trị mẫu của SHA-256 (FIPS 180-4) */
    char hex[SHA256_HEX_LEN];
    sha256_hex("abc", hex);
    CHECK_STR(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    sha256_hex("", hex);
    CHECK_STR(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    /* 56 byte: phần đệm phải sang khối thứ hai; 64 byte trở lên: nhiều khối */
    sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", hex);
    CHECK_STR(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    char long_text[101];
    memset(long_text, 'a', 100);
    long_text[100] = '\0';
    sha256_hex(long_text, hex);
    CHECK_STR(hex, "2816597888e4a0d3a36b82b83316ab32680eb8f00f8cd3b904d681246d285a0e");

    CHECK(password_hash_is_legacy(hex));
    CHECK(verify_password(long_text, hex) && !verify_password("khac", hex));

    /* Salt ngẫu nhiên: cùng mật khẩu nhưng chuỗi lưu khác nhau */
    char h1[PASSWORD_HASH_LEN], h2[PASSWORD_HASH_LEN];
    CHECK(hash_password("abc", h1) == 0 && hash_password("abc", h2) == 0);
    CHECK(strlen(h1) == PASSWORD_HASH_LEN - 1 && h1[SALT_LEN * 2] == '$');
    CHECK(strcmp(h1, h2) != 0 && !password_hash_is_legacy(h1));
    CHECK(verify_password("abc", h1) && verify_password("abc", h2));
    CHECK(!verify_password("abd", h1) && !verify_password("", h1));
    CHECK(hash_password(long_text, h1) == 0 && verify_password(long_text, h1));
}

static void test_connection(void){
    CHECK(db_connect("/khong/ton/tai/exam.db") == -1);
    CHECK(db_exec_file(DB_SCHEMA_PATH) == -1);

    /* Chưa mở CSDL: mọi truy vấn báo lỗi, không làm chết chương trình */
    int id;
    char buf[64];
    size_t len = 0;
    Question q;
    CHECK(db_register_user("alice", "x") == ST_UNKNOWN_ERROR);
    CHECK(db_verify_login("alice", "x", &id) == ST_UNKNOWN_ERROR);
    CHECK(db_change_password("alice", "x", "y") == ST_UNKNOWN_ERROR);
    CHECK(db_delete_waiting_room(1) == ST_UNKNOWN_ERROR);
    CHECK(db_get_random_questions(1, NULL, ANY_SUBJECT, &q) == -1);
    CHECK(db_create_room("P", 1, 1, 60, ANY_SUBJECT, &id) == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(1, "running") == ST_UNKNOWN_ERROR);
    CHECK(db_check_room_finished(1) == ST_UNKNOWN_ERROR);
    CHECK(db_save_result(1, "alice", 1, 1, 1) == ST_UNKNOWN_ERROR);
    CHECK(db_finish_room(1, NULL, 0, 1, 1) == ST_UNKNOWN_ERROR);
    char subject[MAX_SUBJECT_LEN];
    CHECK(db_upgrade() == -1);
    CHECK(db_get_subject(1, subject, &id) == ST_UNKNOWN_ERROR);
    CHECK(db_list_subjects(buf, sizeof(buf), &len) == -1);
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == -1);
    CHECK(db_get_room_results(1, buf, sizeof(buf), &len) == -1);

    open_memory_db(1);
    CHECK(db_connect(":memory:") == 0);
    CHECK(db_exec_file(DB_SEED_PATH) == 0);             // Nạp lại không sinh dòng trùng
    CHECK(db_exec_file("khong_co.sql") == -1);
    CHECK(db_exec_file("Makefile") == -1);
}

/* CSDL tạo từ bản chưa có môn học: thêm cột mà không mất phòng cũ, gọi lại không lỗi */
static void test_upgrade(void){
    CHECK(db_connect(":memory:") == 0);
    CHECK(sqlite3_exec(db_handle(), "CREATE TABLE rooms (id INTEGER PRIMARY KEY, name TEXT);"
        "INSERT INTO rooms VALUES (7, 'cu');", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(db_exec_file(DB_SCHEMA_PATH) == 0);
    CHECK(db_upgrade() == 0 && db_upgrade() == 0);
    sqlite3_stmt *st;
    CHECK(sqlite3_prepare_v2(db_handle(), "SELECT name, subject_id FROM rooms WHERE id = 7;",
                             -1, &st, NULL) == SQLITE_OK);
    CHECK(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 1) == SQLITE_NULL);
    CHECK_STR((const char *)sqlite3_column_text(st, 0), "cu");
    sqlite3_finalize(st);
    db_disconnect();
}

static void test_users(int *alice_id){
    CHECK(db_register_user("alice", "mat khau") == ST_OK);
    CHECK(db_register_user("alice", "khac") == ST_USER_EXISTS);
    CHECK(db_register_user("bob", "x") == ST_OK);
    CHECK(db_verify_login("alice", "mat khau", alice_id) == ST_OK && *alice_id > 0);
    int id;
    CHECK(db_verify_login("alice", "sai", &id) == ST_WRONG_LOGIN);
    CHECK(db_verify_login("nobody", "x", &id) == ST_WRONG_LOGIN);
    CHECK(db_verify_login("' OR '1'='1", "x", &id) == ST_WRONG_LOGIN);
}

static void stored_hash(const char *username, char out[PASSWORD_HASH_LEN]){
    sqlite3_stmt *st;
    CHECK(sqlite3_prepare_v2(db_handle(), "SELECT password_hash FROM users WHERE username = ?;",
                             -1, &st, NULL) == SQLITE_OK);
    sqlite3_bind_text(st, 1, username, -1, SQLITE_TRANSIENT);
    CHECK(sqlite3_step(st) == SQLITE_ROW);
    snprintf(out, PASSWORD_HASH_LEN, "%s", (const char *)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
}

static void test_change_password(void){
    int id;
    CHECK(db_register_user("doi_mk", "cu") == ST_OK);
    CHECK(db_change_password("doi_mk", "sai", "moi") == ST_WRONG_LOGIN);
    CHECK(db_change_password("nobody", "cu", "moi") == ST_WRONG_LOGIN);
    CHECK(db_verify_login("doi_mk", "cu", &id) == ST_OK);
    CHECK(db_change_password("doi_mk", "cu", "moi") == ST_OK);
    CHECK(db_verify_login("doi_mk", "cu", &id) == ST_WRONG_LOGIN);
    CHECK(db_verify_login("doi_mk", "moi", &id) == ST_OK);

    /* Tài khoản tạo từ bản cũ (SHA-256 của "abc", không salt): đăng nhập đúng thì được băm lại */
    char hash[PASSWORD_HASH_LEN];
    CHECK(sqlite3_exec(db_handle(), "INSERT INTO users (username, password_hash) VALUES ('ban_cu', "
        "'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad');", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(db_verify_login("ban_cu", "sai", &id) == ST_WRONG_LOGIN);
    stored_hash("ban_cu", hash);
    CHECK(password_hash_is_legacy(hash));
    CHECK(db_verify_login("ban_cu", "abc", &id) == ST_OK);
    stored_hash("ban_cu", hash);
    CHECK(!password_hash_is_legacy(hash));
    CHECK(db_verify_login("ban_cu", "abc", &id) == ST_OK);
}

static void test_questions(void){
    static Question q[200];
    int count = db_get_random_questions(200, NULL, ANY_SUBJECT, q);
    CHECK(count == 157);
    for(int i = 0; i < count; i++){
        CHECK(q[i].answer >= 'A' && q[i].answer <= 'D');
        for(int j = 0; j < i; j++) CHECK(q[i].id != q[j].id);
    }
    CHECK(db_get_random_questions(100, "easy", ANY_SUBJECT, q) == 50);
    CHECK(db_get_random_questions(100, "medium", ANY_SUBJECT, q) == 63);
    CHECK(db_get_random_questions(100, "hard", ANY_SUBJECT, q) == 44);
    CHECK(db_get_random_questions(5, "khong co", ANY_SUBJECT, q) == 0);

    /* Chọn môn: chỉ ra câu thuộc các lĩnh vực của môn đó. Các môn cộng lại đủ cả ngân hàng. */
    int sum = 0, n;
    char name[MAX_SUBJECT_LEN];
    for(int id = 1; id <= 5; id++){
        CHECK(db_get_subject(id, name, &n) == ST_OK && n >= 25);
        CHECK(db_get_random_questions(200, NULL, id, q) == n);
        sum += n;
    }
    CHECK(sum == 157);
    CHECK(db_get_subject(4, name, &n) == ST_OK && n == 30);
    CHECK_STR(name, "Cơ sở dữ liệu");
    CHECK(db_get_random_questions(200, "easy", 4, q) == 10);
    for(int i = 0; i < 10; i++)
        CHECK(strcmp(q[i].topic, "Ngôn ngữ SQL") == 0 || strcmp(q[i].topic, "Thiết kế cơ sở dữ liệu") == 0);
    CHECK(db_get_subject(ANY_SUBJECT, name, &n) == ST_OK && n == 157);
    CHECK(db_get_subject(99, name, &n) == ST_BAD_REQUEST);
    CHECK(db_get_random_questions(5, NULL, 99, q) == 0);

    /* Thêm môn chỉ bằng dữ liệu */
    CHECK(sqlite3_exec(db_handle(), "INSERT INTO subjects VALUES (6, 'Toán|rời rạc');"
        "INSERT INTO topics VALUES ('logic', 6, 'Logic');"
        "INSERT INTO questions (content, option_a, option_b, option_c, option_d, answer, topic) "
        "VALUES ('1+1?', '1', '2', '3', '4', 'B', 'logic');", NULL, NULL, NULL) == SQLITE_OK);
    char list[512] = "";
    size_t len = 0;
    CHECK(db_list_subjects(list, sizeof(list), &len) == 6);
    CHECK(strstr(list, "4|Cơ sở dữ liệu|30\n") && strstr(list, "6|Toán/rời rạc|1\n"));
    CHECK(db_get_random_questions(5, NULL, 6, q) == 1);
    CHECK_STR(q[0].topic, "Logic");

    /* Ký tự phân tách của giao thức trong câu hỏi được thay thế */
    CHECK(sqlite3_exec(db_handle(), "DELETE FROM questions; INSERT INTO questions "
        "(content, option_a, option_b, option_c, option_d, answer) VALUES "
        "('a|b' || char(10) || 'c', '1', '2', '3', '4', 'C');", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(db_get_random_questions(1, NULL, ANY_SUBJECT, q) == 1);
    CHECK_STR(q[0].content, "a/b c");
    CHECK_STR(q[0].topic, "");
    CHECK(q[0].answer == 'C');
}

static void test_rooms(int alice_id){
    int r1, r2;
    char buf[256] = "";
    size_t len = 0;
    CHECK(db_create_room("Phòng 1", alice_id, 3, 60, ANY_SUBJECT, &r1) == ST_OK);
    CHECK(db_create_room("Phòng 2", alice_id, 3, 60, ANY_SUBJECT, &r2) == ST_OK && r2 > r1);
    CHECK(db_create_room("Sai chủ phòng", 999, 3, 60, ANY_SUBJECT, &r2) == ST_UNKNOWN_ERROR);

    CHECK(db_create_room("Hủy", alice_id, 3, 60, ANY_SUBJECT, &r2) == ST_OK);
    CHECK(db_delete_waiting_room(r2) == ST_OK);
    CHECK(db_check_room_finished(r2) == ST_ROOM_NOT_FOUND);
    CHECK(db_delete_waiting_room(r2) == ST_UNKNOWN_ERROR);

    CHECK(db_check_room_finished(999) == ST_ROOM_NOT_FOUND);
    CHECK(db_check_room_finished(r1) == ST_ROOM_BAD_STATE);
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == 0);
    CHECK(db_set_room_status(999, "running") == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(r1, "sai") == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(r1, "running") == ST_OK);
    CHECK(db_delete_waiting_room(r1) == ST_UNKNOWN_ERROR);

    /* Cùng điểm thì ai nộp trước đứng trước; mỗi người chỉ một kết quả */
    CHECK(db_register_user("carol", "x") == ST_OK);
    CHECK(db_save_result(r1, "alice", 2, 3, 1765000020) == ST_OK);
    CHECK(db_save_result(r1, "bob", 1, 3, 1765000000) == ST_OK);
    CHECK(db_save_result(r1, "carol", 2, 3, 1765000010) == ST_OK);
    CHECK(db_save_result(r1, "alice", 3, 3, 1765000030) == ST_SUBMIT_REJECTED);
    CHECK(db_save_result(r1, "nobody", 1, 3, 1765000000) == ST_UNKNOWN_ERROR);
    CHECK(db_save_result(999, "alice", 1, 3, 1765000000) == ST_UNKNOWN_ERROR);
    CHECK(db_get_room_results(r1, buf, sizeof(buf), &len) == 3);
    CHECK(STARTS_WITH(buf, "carol|2|3|20"));
    CHECK(strstr(buf, "\nalice|2|3|") < strstr(buf, "\nbob|1|3|"));
    CHECK(buf[len - 1] == '\n' && len == strlen(buf));

    /* Bộ đệm nhỏ: chỉ giữ những dòng trọn vẹn */
    char small[40] = "";
    len = 0;
    CHECK(db_get_room_results(r1, small, sizeof(small), &len) == 1);
    CHECK(strchr(small, '\n')[1] == '\0');

    CHECK(db_set_room_status(r1, "finished") == ST_OK);
    CHECK(db_check_room_finished(r1) == ST_OK);
    len = 0;
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == 1);
    CHECK(strstr(buf, "|Phòng 1|Ngẫu nhiên|alice|3|FINISHED\n") != NULL);
    CHECK(db_create_room("Phòng CSDL", alice_id, 3, 60, 4, &r2) == ST_OK);
    CHECK(db_create_room("Sai môn", alice_id, 3, 60, 99, &r1) == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(r2, "finished") == ST_OK);
    len = 0;
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == 2);
    CHECK(strstr(buf, "|Phòng CSDL|Cơ sở dữ liệu|alice|0|FINISHED\n") != NULL);

    /* Khởi động lại: chỉ phòng đang thi dở bị kết thúc, phòng chờ giữ nguyên */
    int running, waiting;
    CHECK(db_create_room("Thi dở", alice_id, 3, 60, ANY_SUBJECT, &running) == ST_OK);
    CHECK(db_create_room("Chờ", alice_id, 3, 60, ANY_SUBJECT, &waiting) == ST_OK);
    CHECK(db_set_room_status(running, "running") == ST_OK);
    CHECK(db_finish_interrupted_rooms() == 1 && db_finish_interrupted_rooms() == 0);
    CHECK(db_check_room_finished(running) == ST_OK);
    CHECK(db_check_room_finished(waiting) == ST_ROOM_BAD_STATE);

    /* Nạp lại phòng chờ: mỗi chủ phòng một phòng mới nhất, không quá số lượng cho phép */
    WaitingRoom saved[4];
    int newest, other_id, other_room;
    CHECK(db_create_room("Chờ mới", alice_id, 7, 90, 4, &newest) == ST_OK);
    CHECK(db_load_waiting_rooms(saved, 4) == 1);
    CHECK(saved[0].id == newest && saved[0].num_questions == 7 && saved[0].duration == 90);
    CHECK(saved[0].subject_id == 4);
    CHECK_STR(saved[0].name, "Chờ mới");
    CHECK_STR(saved[0].owner, "alice");
    CHECK_STR(saved[0].subject, "Cơ sở dữ liệu");
    CHECK(db_check_room_finished(waiting) == ST_ROOM_NOT_FOUND);
    CHECK(db_check_room_finished(running) == ST_OK);

    CHECK(sqlite3_exec(db_handle(), "INSERT INTO users (username, password_hash) VALUES ('chu_moi', 'x');",
                       NULL, NULL, NULL) == SQLITE_OK);
    other_id = (int)sqlite3_last_insert_rowid(db_handle());
    CHECK(db_create_room("Phòng hai", other_id, 3, 60, ANY_SUBJECT, &other_room) == ST_OK);
    CHECK(db_load_waiting_rooms(saved, 4) == 2 && saved[0].id == newest && saved[1].id == other_room);
    CHECK_STR(saved[1].subject, "Ngẫu nhiên");
    CHECK(db_load_waiting_rooms(saved, 1) == 1 && saved[0].id == other_room);
    CHECK(db_check_room_finished(newest) == ST_ROOM_NOT_FOUND);
    CHECK(sqlite3_exec(db_handle(), "ALTER TABLE rooms RENAME TO tam;", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(db_load_waiting_rooms(saved, 4) == -1);
    CHECK(sqlite3_exec(db_handle(), "ALTER TABLE tam RENAME TO rooms;", NULL, NULL, NULL) == SQLITE_OK);
}

int main(void){
    int alice_id;
    test_hash();
    test_upgrade();
    test_connection();
    test_users(&alice_id);
    test_change_password();
    test_questions();
    test_rooms(alice_id);
    db_disconnect();
    db_disconnect();
    TEST_PASS();
    return 0;
}
