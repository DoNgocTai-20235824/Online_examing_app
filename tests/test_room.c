#include "db/db_query.h"
#include "room.h"
#include "status.h"
#include "test_util.h"

#define THREADS 16

static char g_payload[MAX_PAYLOAD_SIZE + 1];

/* Phiên đã đăng nhập, không cần socket vì các hàm room_* không gửi gì */
static ClientSession member(const char *username){
    ClientSession s = { .sockfd = -1, .is_authenticated = 1, .current_room_id = -1 };
    snprintf(s.username, sizeof(s.username), "%s", username);
    CHECK(db_register_user(username, "x") == ST_OK);
    CHECK(db_verify_login(username, "x", &s.user_id) == ST_OK);
    return s;
}

static Room start(ClientSession *owner){
    Room room;
    CHECK(room_start_exam(owner, g_payload, sizeof(g_payload), &room) == ST_OK);
    return room;
}

static void test_restore_waiting(void){
    CHECK(room_restore_waiting() == 0);
    ClientSession owner = member("chu_cu"), guest = member("khach");
    int id, other;
    CHECK(db_create_room("Phòng cũ", owner.user_id, 3, 60, ANY_SUBJECT, &id) == ST_OK);
    CHECK(room_restore_waiting() == 1);
    CHECK(room_format_list(g_payload, sizeof(g_payload)) == 1);
    char expected[128];
    snprintf(expected, sizeof(expected), "%d|Phòng cũ|Ngẫu nhiên|chu_cu|1|WAITING\n", id);
    CHECK_STR(g_payload, expected);

    /* Dùng tiếp được như phòng vừa tạo */
    CHECK(room_create(&owner, "Khác", 2, 60, ANY_SUBJECT, &other) == ST_ROOM_BAD_STATE);
    CHECK(room_join(&guest, id) == ST_OK);
    Room room = start(&owner);
    CHECK(room.id == id && room.member_count == 2 && strlen(room.answers) == 3);
    CHECK(room_submit_exam(&guest, room.answers, time(NULL)) == ST_OK);
    ExamNotice notices[2];
    CHECK(room_tick(room.end_time, notices, 2) == 2);
    CHECK(notices[0].correct == 0 && notices[1].correct == 3);
}

static void test_scoring_and_time(void){
    ClientSession an = member("an"), binh = member("binh"), chi = member("chi");
    ExamNotice notices[8];
    int id;

    CHECK(room_create(&an, "Phòng 1", 4, 60, ANY_SUBJECT, &id) == ST_OK && an.current_room_id == id);
    CHECK(room_join(&binh, id) == ST_OK && room_join(&chi, id) == ST_OK);
    Room room = start(&an);
    CHECK(room.state == ROOM_RUNNING && room.member_count == 3 && strlen(room.answers) == 4);
    CHECK(labs((long)(room.end_time - time(NULL) - 60)) <= 1);

    CHECK(room_submit_exam(&an, room.answers, time(NULL)) == ST_OK);
    CHECK(room_submit_exam(&an, room.answers, time(NULL)) == ST_SUBMIT_REJECTED);
    CHECK(room_save_answers(&an, "----", time(NULL)) == ST_SUBMIT_REJECTED);

    time_t last = room.end_time - 1;
    CHECK(room_tick(last, notices, 8) == 0);
    CHECK(room_submit_exam(&binh, "----", last) == ST_OK);
    CHECK(room_save_answers(&chi, room.answers, last) == ST_OK);
    char partial[5];
    strcpy(partial, room.answers);
    partial[0] = '-';
    CHECK(room_save_answers(&chi, partial, last) == ST_OK);
    CHECK(room_save_answers(&chi, "X---", last) == ST_BAD_REQUEST);
    CHECK(room_save_answers(&chi, "----", room.end_time) == ST_SUBMIT_REJECTED);
    CHECK(room_submit_exam(&chi, "----", room.end_time) == ST_SUBMIT_REJECTED);
    room_leave(&chi);

    /* Chấm bản cuối hợp lệ kể cả khi đã mất kết nối. Mỗi người nhận đúng điểm riêng. */
    CHECK(room_tick(room.end_time, notices, 8) == 3);
    CHECK_STR(notices[0].username, "an");
    CHECK(notices[0].room_id == id && notices[0].total == 4 && notices[0].correct == 4);
    CHECK(notices[1].correct == 0);
    CHECK_STR(notices[2].username, "chi");
    CHECK(notices[2].correct == 3);
    CHECK(room_tick(room.end_time + 1, notices, 8) == 0);
    CHECK(db_check_room_finished(id) == ST_OK);
    char results[512] = "";
    size_t len = 0;
    CHECK(db_get_room_results(id, results, sizeof(results), &len) == 3);
    CHECK(STARTS_WITH(results, "an|4|4|") && strstr(results, "chi|3|4|"));
}

static void test_everyone_submitted(void){
    ClientSession a = member("dung"), b = member("em");
    int id;
    CHECK(room_create(&a, "Nộp sớm", 2, 3600, ANY_SUBJECT, &id) == ST_OK);
    CHECK(room_join(&b, id) == ST_OK);
    Room room = start(&a);

    /* Mất kết nối giữa giờ rồi đăng nhập lại: vẫn còn chỗ và nộp được bài */
    room_leave(&b);
    CHECK(b.current_room_id == -1);
    int other;
    CHECK(room_create(&b, "Phòng khác", 2, 60, ANY_SUBJECT, &other) == ST_ROOM_BAD_STATE);
    CHECK(room_submit_exam(&b, room.answers, time(NULL)) == ST_OK);

    /* Cả phòng đã nộp vẫn chờ đúng hạn. Không phát điểm sớm hoặc phát lặp. */
    CHECK(db_check_room_finished(id) == ST_ROOM_BAD_STATE);
    CHECK(room_submit_exam(&a, "--", time(NULL)) == ST_OK);
    ExamNotice notices[2];
    CHECK(room_tick(room.end_time - 1, notices, 2) == 0);
    CHECK(db_check_room_finished(id) == ST_ROOM_BAD_STATE);
    CHECK(room_tick(room.end_time, notices, 2) == 2);
    CHECK(notices[0].correct == 0 && notices[1].correct == 2);
    CHECK(room_tick(room.end_time + 1, notices, 2) == 0);
    CHECK(db_check_room_finished(id) == ST_OK);
    CHECK(room_create(&b, "Phòng khác", 2, 60, ANY_SUBJECT, &other) == ST_OK);
    room = start(&b);
    CHECK(room_submit_exam(&b, "AB", time(NULL)) == ST_OK);
    CHECK(room_tick(room.end_time, notices, 2) == 1);
}

static void test_leave_waiting_room(void){
    ClientSession a = member("giang"), b = member("ha"), c = member("khanh");
    int id;
    CHECK(room_create(&a, "Chờ", 2, 60, ANY_SUBJECT, &id) == ST_OK);
    CHECK(room_join(&b, id) == ST_OK && room_join(&c, id) == ST_OK);
    room_leave(&b);
    room_leave(&b);
    room_leave(&a);
    CHECK(a.current_room_id == -1);
    Room room = start(&a);
    CHECK(room.member_count == 2);
    CHECK_STR(room.members[0].username, "giang");
    CHECK_STR(room.members[1].username, "khanh");
    ExamNotice one[1];
    CHECK(room_tick(room.end_time + 10, one, 1) == 1);      // Mảng nhỏ: không ghi tràn
    CHECK(db_check_room_finished(id) == ST_OK);
}

static void test_quit_and_resume(void){
    ClientSession a = member("minh"), b = member("nam"), c = member("oanh");
    int id, other, resumed = -1;
    Room out;
    CHECK(room_create(&a, "Hủy", 2, 60, ANY_SUBJECT, &id) == ST_OK && room_join(&b, id) == ST_OK);
    CHECK(room_create(&c, "Không liên quan", 2, 60, ANY_SUBJECT, &other) == ST_OK);
    CHECK(room_quit(&a, &out) == ST_OK && out.id == id && out.member_count == 2);
    CHECK(a.current_room_id == -1 && db_check_room_finished(id) == ST_ROOM_NOT_FOUND);
    CHECK(room_quit(&a, &out) == ST_ROOM_NOT_FOUND);

    CHECK(room_join(&b, other) == ST_OK);
    Room room = start(&c);
    CHECK(room.id == other && room.member_count == 2);

    static char again[MAX_PAYLOAD_SIZE + 1];
    CHECK(room_resume_exam(&b, room.end_time - 20, again, sizeof(again), &resumed) == ST_OK);
    char header[64];
    snprintf(header, sizeof(header), "100|2|20|%d|--\n", other);
    CHECK(resumed == other && STARTS_WITH(again, header));
    CHECK_STR(strchr(again, '\n'), strchr(g_payload, '\n'));
    CHECK(room_resume_exam(&b, room.end_time - 20, again, 30, &resumed) == ST_UNKNOWN_ERROR);
    CHECK(room_resume_exam(&b, room.end_time, again, sizeof(again), &resumed) == ST_SUBMIT_REJECTED);
    CHECK(room_submit_exam(&b, "--", time(NULL)) == ST_OK);
    CHECK(room_submit_exam(&c, "--", time(NULL)) == ST_OK);
    ExamNotice notices[2];
    CHECK(room_tick(room.end_time, notices, 2) == 2);

    /* Lỗi CSDL khi hủy: phòng vẫn còn */
    CHECK(room_create(&a, "Lỗi", 2, 60, ANY_SUBJECT, &id) == ST_OK);
    sqlite3_exec(db_handle(), "ALTER TABLE rooms RENAME TO tam;", NULL, NULL, NULL);
    CHECK(room_quit(&a, &out) == ST_UNKNOWN_ERROR && a.current_room_id == id);
    sqlite3_exec(db_handle(), "ALTER TABLE tam RENAME TO rooms;", NULL, NULL, NULL);
    CHECK(room_quit(&a, &out) == ST_OK);
}

static void test_not_enough_questions(void){
    ClientSession a = member("lan");
    Room room;
    int id;
    CHECK(sqlite3_exec(db_handle(), "DELETE FROM questions WHERE id > 5;", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(room_create(&a, "Thiếu câu", 50, 60, ANY_SUBJECT, &id) == ST_OK);
    CHECK(room_start_exam(&a, g_payload, sizeof(g_payload), &room) == ST_NOT_ENOUGH_QUESTIONS);
    CHECK(db_exec_file(DB_SEED_PATH) == 0);
    CHECK(room_start_exam(&a, g_payload, 20, &room) == ST_UNKNOWN_ERROR);
    CHECK(room_start_exam(&a, g_payload, sizeof(g_payload), &room) == ST_OK);
    ExamNotice notices[4];
    CHECK(room_tick(room.end_time + 10, notices, 4) == 1);
}

typedef struct { ClientSession session; int room_id; const char *answers; int status; } Task;

static void *join_thread(void *arg){
    Task *t = arg;
    t->status = room_join(&t->session, t->room_id);
    return NULL;
}

static void *submit_thread(void *arg){
    Task *t = arg;
    t->status = room_submit_exam(&t->session, t->answers, time(NULL));
    return NULL;
}

static int run_threads(Task *tasks, void *(*fn)(void *)){
    pthread_t tids[THREADS];
    int ok = 0;
    for(int i = 0; i < THREADS; i++) pthread_create(&tids[i], NULL, fn, &tasks[i]);
    for(int i = 0; i < THREADS; i++){
        pthread_join(tids[i], NULL);
        ok += tasks[i].status == ST_OK;
    }
    return ok;
}

static void test_concurrency(void){
    static Task tasks[THREADS];
    ClientSession owner = member("chu");
    int id;
    CHECK(room_create(&owner, "Song song", 5, 60, ANY_SUBJECT, &id) == ST_OK);
    for(int i = 0; i < THREADS; i++){
        char name[32];
        snprintf(name, sizeof(name), "ts_%02d", i);
        tasks[i].session = member(name);
        tasks[i].room_id = id;
    }
    CHECK(run_threads(tasks, join_thread) == THREADS);
    Room room = start(&owner);
    CHECK(room.member_count == THREADS + 1);
    for(int i = 0; i < THREADS; i++) tasks[i].answers = room.answers;
    CHECK(run_threads(tasks, submit_thread) == THREADS);

    /* Cùng một người nộp từ nhiều luồng: đúng một lần được tính */
    for(int i = 0; i < THREADS; i++) tasks[i].session = owner;
    CHECK(run_threads(tasks, submit_thread) == 1);
    CHECK(room_submit_exam(&owner, room.answers, time(NULL)) == ST_SUBMIT_REJECTED);
    ExamNotice notices[THREADS + 1];
    CHECK(room_tick(room.end_time, notices, THREADS + 1) == THREADS + 1);
    static char results[4096];
    size_t len = 0;
    CHECK(db_get_room_results(id, results, sizeof(results), &len) == THREADS + 1);
}

static void test_limits(void){
    static ClientSession owners[MAX_ROOMS + 1];
    char name[32];
    int id, first = 0;
    for(int i = 0; i <= MAX_ROOMS; i++){
        snprintf(name, sizeof(name), "owner_%03d", i);
        owners[i] = member(name);
    }
    /* Ô của các phòng đã kết thúc được dùng lại nên vẫn mở được đủ MAX_ROOMS phòng */
    for(int i = 0; i < MAX_ROOMS; i++){
        CHECK(room_create(&owners[i], "Đầy", 1, 60, ANY_SUBJECT, &id) == ST_OK);
        if(i == 0) first = id;
    }
    CHECK(room_create(&owners[MAX_ROOMS], "Thừa", 1, 60, ANY_SUBJECT, &id) == ST_UNKNOWN_ERROR);

    for(int i = 1; i < MAX_ROOM_MEMBERS; i++){
        snprintf(name, sizeof(name), "member_%03d", i);
        ClientSession s = member(name);
        CHECK(room_join(&s, first) == ST_OK);
    }
    CHECK(room_join(&owners[MAX_ROOMS], first) == ST_ROOM_BAD_STATE);
    CHECK(room_format_list(g_payload, sizeof(g_payload)) > MAX_ROOMS);

    /* Lỗi CSDL khi kết thúc phòng: phòng vẫn RUNNING, nhịp sau làm lại */
    Room room = start(&owners[0]);
    ExamNotice notices[4];
    sqlite3_exec(db_handle(), "ALTER TABLE results RENAME TO tam;", NULL, NULL, NULL);
    CHECK(room_tick(room.end_time + 10, notices, 4) == 0);
    sqlite3_exec(db_handle(), "ALTER TABLE tam RENAME TO results;", NULL, NULL, NULL);
    CHECK(room_tick(room.end_time + 11, notices, 4) == 4);
    CHECK(db_check_room_finished(first) == ST_OK);

    db_disconnect();
    CHECK(room_start_exam(&owners[1], g_payload, sizeof(g_payload), &room) == ST_UNKNOWN_ERROR);
}

static int count_commit(void *arg){
    ++*(int *)arg;
    return 0;
}

static int count_results(int room_id){
    char results[4096];
    size_t len = 0;
    return db_get_room_results(room_id, results, sizeof(results), &len);
}

/* Thu bài cả phòng trong một giao dịch: mỗi lần commit phải chờ ghi đĩa trong khi giữ khóa phòng */
static void test_collect_in_one_transaction(void){
    ClientSession owner = member("thu_bai");
    int id, commits = 0;
    char name[32];
    CHECK(room_create(&owner, "Thu bài", 2, 60, ANY_SUBJECT, &id) == ST_OK);
    for(int i = 0; i < 20; i++){
        snprintf(name, sizeof(name), "cho_thu_%02d", i);
        ClientSession s = member(name);
        CHECK(room_join(&s, id) == ST_OK);
    }
    Room room = start(&owner);
    CHECK(room_submit_exam(&owner, room.answers, time(NULL)) == ST_OK);
    ExamNotice notices[21];

    /* Lỗi ở bước cuối: không để lại điểm ghi dở, nhịp sau thu lại từ đầu */
    CHECK(sqlite3_exec(db_handle(), "CREATE TRIGGER loi BEFORE UPDATE ON rooms "
        "BEGIN SELECT RAISE(ABORT, 'loi'); END;", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(room_tick(room.end_time, notices, 21) == 0);
    CHECK(count_results(id) == 1 && db_check_room_finished(id) == ST_ROOM_BAD_STATE);
    CHECK(sqlite3_exec(db_handle(), "DROP TRIGGER loi;", NULL, NULL, NULL) == SQLITE_OK);

    sqlite3_commit_hook(db_handle(), count_commit, &commits);
    CHECK(room_tick(room.end_time + 1, notices, 21) == 21);
    sqlite3_commit_hook(db_handle(), NULL, NULL);
    CHECK(commits == 1);
    CHECK(notices[0].correct == 2 && notices[20].correct == 0);
    CHECK(count_results(id) == 21 && db_check_room_finished(id) == ST_OK);
}

int main(void){
    silence_stdout();
    open_memory_db(1);
    test_restore_waiting();
    test_scoring_and_time();
    test_everyone_submitted();
    test_leave_waiting_room();
    test_quit_and_resume();
    test_not_enough_questions();
    test_concurrency();
    test_collect_in_one_transaction();
    test_limits();
    TEST_PASS();
    return 0;
}
