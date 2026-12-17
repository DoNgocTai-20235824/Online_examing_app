/* Kiểm thử CSDL: kết nối, băm mật khẩu và các truy vấn */
#include "db/db_query.h"
#include "db/hash.h"
#include "status.h"
#include "test_util.h"

static void test_hash(void){
    /* Giá trị mẫu của SHA-256 (FIPS 180-4) */
    char hex[SHA256_HEX_LEN];
    hash_password("abc", hex);
    CHECK_STR(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    hash_password("", hex);
    CHECK_STR(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    /* 56 byte: phần đệm phải sang khối thứ hai; 64 byte trở lên: nhiều khối */
    hash_password("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", hex);
    CHECK_STR(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    char long_text[101];
    memset(long_text, 'a', 100);
    long_text[100] = '\0';
    hash_password(long_text, hex);
    CHECK_STR(hex, "2816597888e4a0d3a36b82b83316ab32680eb8f00f8cd3b904d681246d285a0e");
    CHECK(verify_password(long_text, hex) && !verify_password("khac", hex));
}

static void test_connection(void){
    CHECK(db_connect("/khong/ton/tai/exam.db") == -1);
    CHECK(db_exec_file(DB_SCHEMA_PATH) == -1);          // Chưa mở CSDL

    /* Chưa mở CSDL: mọi truy vấn báo lỗi, không làm chết chương trình */
    int id;
    char buf[64];
    size_t len = 0;
    Question q;
    CHECK(db_register_user("alice", "x") == ST_UNKNOWN_ERROR);
    CHECK(db_verify_login("alice", "x", &id) == ST_UNKNOWN_ERROR);
    CHECK(db_get_random_questions(1, NULL, &q) == -1);
    CHECK(db_create_room("P", 1, 1, 60, &id) == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(1, "running") == ST_UNKNOWN_ERROR);
    CHECK(db_check_room_finished(1) == ST_UNKNOWN_ERROR);
    CHECK(db_save_result(1, "alice", 1, 1, 1) == ST_UNKNOWN_ERROR);
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == -1);
    CHECK(db_get_room_results(1, buf, sizeof(buf), &len) == -1);

    open_memory_db(1);
    CHECK(db_connect(":memory:") == 0);                 // Đã mở rồi: không làm gì
    CHECK(db_exec_file(DB_SEED_PATH) == 0);             // Nạp lại không sinh dòng trùng
    CHECK(db_exec_file("khong_co.sql") == -1);
    CHECK(db_exec_file("Makefile") == -1);              // Không phải SQL
}

static void test_users(int *alice_id){
    CHECK(db_register_user("alice", "mat khau") == ST_OK);
    CHECK(db_register_user("alice", "khac") == ST_USER_EXISTS);
    CHECK(db_register_user("bob", "x") == ST_OK);
    CHECK(db_verify_login("alice", "mat khau", alice_id) == ST_OK && *alice_id > 0);
    int id;
    CHECK(db_verify_login("alice", "sai", &id) == ST_WRONG_LOGIN);
    CHECK(db_verify_login("nobody", "x", &id) == ST_WRONG_LOGIN);
    CHECK(db_verify_login("' OR '1'='1", "x", &id) == ST_WRONG_LOGIN);  // SQL injection
}

static void test_questions(void){
    static Question q[100];
    CHECK(db_get_random_questions(100, NULL, q) == 60);
    for(int i = 0; i < 60; i++){
        CHECK(q[i].answer >= 'A' && q[i].answer <= 'D');
        for(int j = 0; j < i; j++) CHECK(q[i].id != q[j].id);
    }
    CHECK(db_get_random_questions(100, "easy", q) == 20);
    CHECK(db_get_random_questions(5, "hard", q) == 5);
    CHECK(db_get_random_questions(5, "khong co", q) == 0);

    /* Ký tự phân tách của giao thức trong câu hỏi được thay thế */
    CHECK(sqlite3_exec(db_handle(), "DELETE FROM questions; INSERT INTO questions "
        "(content, option_a, option_b, option_c, option_d, answer) VALUES "
        "('a|b' || char(10) || 'c', '1', '2', '3', '4', 'C');", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(db_get_random_questions(1, NULL, q) == 1);
    CHECK_STR(q[0].content, "a/b c");
    CHECK(q[0].answer == 'C');
}

static void test_rooms(int alice_id){
    int r1, r2;
    char buf[256] = "";
    size_t len = 0;
    CHECK(db_create_room("Phòng 1", alice_id, 3, 60, &r1) == ST_OK);
    CHECK(db_create_room("Phòng 2", alice_id, 3, 60, &r2) == ST_OK && r2 > r1);
    CHECK(db_create_room("Sai chủ phòng", 999, 3, 60, &r2) == ST_UNKNOWN_ERROR);

    CHECK(db_check_room_finished(999) == ST_ROOM_NOT_FOUND);
    CHECK(db_check_room_finished(r1) == ST_ROOM_BAD_STATE);
    CHECK(db_list_finished_rooms(buf, sizeof(buf), &len) == 0);
    CHECK(db_set_room_status(999, "running") == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(r1, "sai") == ST_UNKNOWN_ERROR);
    CHECK(db_set_room_status(r1, "running") == ST_OK);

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
    CHECK(strstr(buf, "|Phòng 1|alice|3|FINISHED\n") != NULL);
}

int main(void){
    int alice_id;
    test_hash();
    test_connection();
    test_users(&alice_id);
    test_questions();
    test_rooms(alice_id);
    db_disconnect();
    db_disconnect();                                    // Gọi lại không gây lỗi
    TEST_PASS();
    return 0;
}
