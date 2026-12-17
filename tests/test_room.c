/* Kiểm thử logic phòng thi: giờ giấc, chấm điểm, rời phòng, nhiều luồng cùng lúc */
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

static void test_scoring_and_time(void){
    ClientSession an = member("an"), binh = member("binh"), chi = member("chi");
    ExamNotice notices[8];
    int id, correct, total;

    CHECK(room_create(&an, "Phòng 1", 4, 60, &id) == ST_OK && an.current_room_id == id);
    CHECK(room_join(&binh, id) == ST_OK && room_join(&chi, id) == ST_OK);
    Room room = start(&an);
    CHECK(room.state == ROOM_RUNNING && room.member_count == 3 && strlen(room.answers) == 4);
    CHECK(labs((long)(room.end_time - time(NULL) - 60)) <= 1);

    CHECK(room_submit_exam(&an, room.answers, time(NULL), &correct, &total) == ST_OK);
    CHECK(correct == 4 && total == 4);
    CHECK(room_submit_exam(&an, room.answers, time(NULL), &correct, &total) == ST_SUBMIT_REJECTED);

    /* Trễ đúng SUBMIT_GRACE_SEC còn được nhận, trễ hơn thì không */
    time_t last = room.end_time + SUBMIT_GRACE_SEC;
    CHECK(room_tick(last, notices, 8) == 0);
    CHECK(room_submit_exam(&chi, "ABCD", last + 1, &correct, &total) == ST_SUBMIT_REJECTED);
    CHECK(room_submit_exam(&binh, "----", last, &correct, &total) == ST_OK && correct == 0);

    /* Hết giờ: chi chưa nộp nên được 0 điểm và có trong danh sách thông báo */
    CHECK(room_tick(last + 1, notices, 8) == 1);
    CHECK_STR(notices[0].username, "chi");
    CHECK(notices[0].room_id == id && notices[0].total == 4);
    CHECK(room_tick(last + 2, notices, 8) == 0);
    CHECK(db_check_room_finished(id) == ST_OK);
    char results[512] = "";
    size_t len = 0;
    CHECK(db_get_room_results(id, results, sizeof(results), &len) == 3);
    CHECK(STARTS_WITH(results, "an|4|4|") && strstr(results, "chi|0|4|"));
}

static void test_everyone_submitted(void){
    ClientSession a = member("dung"), b = member("em");
    int id, correct, total;
    CHECK(room_create(&a, "Nộp sớm", 2, 3600, &id) == ST_OK);
    CHECK(room_join(&b, id) == ST_OK);
    Room room = start(&a);

    /* Mất kết nối giữa giờ rồi đăng nhập lại: vẫn còn chỗ và nộp được bài */
    room_leave(&b);
    CHECK(b.current_room_id == -1);
    int other;
    CHECK(room_create(&b, "Phòng khác", 2, 60, &other) == ST_ROOM_BAD_STATE);
    CHECK(room_submit_exam(&b, room.answers, time(NULL), &correct, &total) == ST_OK && correct == 2);

    /* Người cuối cùng nộp: phòng kết thúc ngay, không chờ hết 1 giờ */
    CHECK(db_check_room_finished(id) == ST_ROOM_BAD_STATE);
    CHECK(room_submit_exam(&a, "--", time(NULL), &correct, &total) == ST_OK);
    CHECK(db_check_room_finished(id) == ST_OK);
    CHECK(room_create(&b, "Phòng khác", 2, 60, &other) == ST_OK);
    start(&b);
    CHECK(room_submit_exam(&b, "AB", time(NULL), &correct, &total) == ST_OK);
}

static void test_leave_waiting_room(void){
    ClientSession a = member("giang"), b = member("ha"), c = member("khanh");
    int id;
    CHECK(room_create(&a, "Chờ", 2, 60, &id) == ST_OK);
    CHECK(room_join(&b, id) == ST_OK && room_join(&c, id) == ST_OK);
    room_leave(&b);                             // Thí sinh rời: bị xóa khỏi phòng
    room_leave(&b);                             // Không ở phòng nào: không làm gì
    room_leave(&a);                             // Chủ phòng rời: vẫn giữ phòng
    CHECK(a.current_room_id == -1);
    Room room = start(&a);                      // Quay lại và bắt đầu được
    CHECK(room.member_count == 2);
    CHECK_STR(room.members[0].username, "giang");
    CHECK_STR(room.members[1].username, "khanh");
    ExamNotice one[1];
    CHECK(room_tick(room.end_time + 10, one, 1) == 1);      // Mảng nhỏ: không ghi tràn
    CHECK(db_check_room_finished(id) == ST_OK);
}

static void test_not_enough_questions(void){
    ClientSession a = member("lan");
    Room room;
    int id;
    CHECK(sqlite3_exec(db_handle(), "DELETE FROM questions WHERE id > 5;", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(room_create(&a, "Thiếu câu", 50, 60, &id) == ST_OK);
    CHECK(room_start_exam(&a, g_payload, sizeof(g_payload), &room) == ST_NOT_ENOUGH_QUESTIONS);
    CHECK(db_exec_file(DB_SEED_PATH) == 0);
    CHECK(room_start_exam(&a, g_payload, 20, &room) == ST_UNKNOWN_ERROR);   // Đề không vừa bộ đệm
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
    int correct, total;
    t->status = room_submit_exam(&t->session, t->answers, time(NULL), &correct, &total);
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
    int id, correct, total;
    CHECK(room_create(&owner, "Song song", 5, 60, &id) == ST_OK);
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
    CHECK(room_submit_exam(&owner, room.answers, time(NULL), &correct, &total) == ST_SUBMIT_REJECTED);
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
        CHECK(room_create(&owners[i], "Đầy", 1, 60, &id) == ST_OK);
        if(i == 0) first = id;
    }
    CHECK(room_create(&owners[MAX_ROOMS], "Thừa", 1, 60, &id) == ST_UNKNOWN_ERROR);

    /* Một phòng nhận tối đa MAX_ROOM_MEMBERS người */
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

int main(void){
    silence_stdout();
    open_memory_db(1);
    test_scoring_and_time();
    test_everyone_submitted();
    test_leave_waiting_room();
    test_not_enough_questions();
    test_concurrency();
    test_limits();
    TEST_PASS();
    return 0;
}
