#include "db/db_query.h"
#include "exam.h"
#include "handlers.h"
#include "practice.h"
#include "room.h"
#include "test_util.h"

static const char *ask(Peer *p, uint16_t opcode, const char *payload){
    handle_request(p->session, opcode, payload);
    uint16_t got;
    const char *text = read_reply(p->fd, &got);
    CHECK(got == opcode || got == OP_PONG || got == OP_ERROR);
    return text;
}

static Peer logged_in(const char *username){
    char credentials[64];
    snprintf(credentials, sizeof(credentials), "%s|123", username);
    Peer p = peer_open();
    CHECK_STR(ask(&p, OP_REGISTER, credentials), "100|Register OK");
    CHECK_STR(ask(&p, OP_LOGIN, credentials), "100|Login OK");
    return p;
}

static void test_account(void){
    Peer a = peer_open(), b = peer_open();
    CHECK_STR(ask(&a, OP_PING, ""), "PONG");
    for(uint16_t op = OP_CREATE_ROOM; op <= OP_LIST_SUBJECTS; op++)
        CHECK_STR(ask(&a, op, ""), "204|Not logged in");

    const char *bad[] = {"", "khongcodau", "ab|x", "co cach|x", "alice|", "|x",
                         "ten_dang_nhap_dai_qua_31_ky_tu_aaaa|x"};
    for(int i = 0; i < 7; i++) CHECK(STARTS_WITH(ask(&a, OP_REGISTER, bad[i]), "200|"));
    CHECK_STR(ask(&a, OP_REGISTER, "alice|a|b"), "100|Register OK");
    CHECK(STARTS_WITH(ask(&a, OP_REGISTER, "alice|x"), "201|"));

    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice"), "200|"));
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice|sai"), "202|"));
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "nobody|x"), "202|"));
    CHECK_STR(ask(&a, OP_LOGIN, "alice|a|b"), "100|Login OK");
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice|a|b"), "203|"));
    CHECK(STARTS_WITH(ask(&b, OP_LOGIN, "alice|sai"), "202|"));
    CHECK(a.session->is_authenticated);         // Sai mật khẩu thì không ngắt được phiên cũ
    CHECK_STR(ask(&a, 777, ""), "200|Unknown opcode");
    CHECK_STR(ask(&a, OP_LOGOUT, ""), "100|Bye");
    CHECK(STARTS_WITH(ask(&a, OP_LIST_ROOMS, ""), "204|"));
    CHECK_STR(ask(&b, OP_LOGIN, "alice|a|b"), "100|Login OK");

    char too_long[2 * PASSWORD_MAX_LEN + 4];
    memset(too_long, 'x', sizeof(too_long) - 1);
    too_long[sizeof(too_long) - 1] = '\0';
    CHECK(STARTS_WITH(ask(&b, OP_CHANGE_PASSWORD, "khong tach"), "200|"));
    CHECK(STARTS_WITH(ask(&b, OP_CHANGE_PASSWORD, "a|b\n"), "200|"));
    too_long[PASSWORD_MAX_LEN + 1] = '\n';
    CHECK(STARTS_WITH(ask(&b, OP_CHANGE_PASSWORD, too_long), "200|"));
    CHECK(STARTS_WITH(ask(&b, OP_CHANGE_PASSWORD, "sai\nmoi"), "202|"));
    CHECK_STR(ask(&b, OP_CHANGE_PASSWORD, "a|b\nc|d"), "100|Password changed");
    CHECK_STR(ask(&b, OP_LOGOUT, ""), "100|Bye");
    CHECK(STARTS_WITH(ask(&b, OP_LOGIN, "alice|a|b"), "202|"));
    CHECK_STR(ask(&b, OP_LOGIN, "alice|c|d"), "100|Login OK");
    peer_close(&a);
    peer_close(&b);
}

/* Thí sinh mất mạng ở phòng chờ, đăng nhập lại khi phiên cũ chưa đóng: vào lại phòng được */
static void test_replace_session(void){
    char byte, room[16];
    Peer owner = logged_in("chu_cho"), old = logged_in("khach_cho"), again = peer_open();
    const char *created = ask(&owner, OP_CREATE_ROOM, "Phòng chờ|1|30");
    CHECK(STARTS_WITH(created, "100|Room created|"));
    snprintf(room, sizeof(room), "%s", strrchr(created, '|') + 1);
    CHECK_STR(ask(&old, OP_JOIN_ROOM, room), "100|Joined room");
    CHECK_STR(ask(&again, OP_LOGIN, "khach_cho|123"), "100|Login OK");
    CHECK(read(old.fd, &byte, 1) == 0);
    CHECK_STR(ask(&again, OP_JOIN_ROOM, room), "100|Joined room");
    CHECK_STR(ask(&owner, OP_LEAVE_ROOM, ""), "100|Room cancelled");
    peer_close(&old);
    peer_close(&again);
    peer_close(&owner);
}

static void test_grading(void){
    CHECK(exam_grade("ABCD", "ABCD", 4) == 4);
    CHECK(exam_grade("ABCD", "AB-A", 4) == 2);
    CHECK(exam_grade("ABCD", "----", 4) == 0);
    CHECK(exam_grade("ABCD", "ABC", 4) == -1 && exam_grade("ABCD", "ABCDA", 4) == -1);
    CHECK(exam_grade("ABCD", "ABCE", 4) == -1 && exam_grade("ABCD", "ABC ", 4) == -1);

    Question q = { .id = 7, .topic = "tcp", .content = "Q", .options = {"a", "b", "c", "d"}, .answer = 'B' };
    char buf[64];
    CHECK(exam_format(&q, 1, 60, 0, buf, sizeof(buf)));
    CHECK_STR(buf, "100|1|60\n7|tcp|Q|a|b|c|d\n");
    CHECK(exam_format(&q, 1, 60, 77, buf, sizeof(buf)));
    CHECK_STR(buf, "100|1|60|77\n7|tcp|Q|a|b|c|d\n");
    CHECK(!exam_format(&q, 1, 60, 77, buf, 12));
}

static void test_practice(void){
    Peer p = logged_in("luyen_tap");
    const char *bad[] = {"", "5", "0|all", "21|all", "x|all", "5|kho", "5|all|x",
                         "00000000000000000000000000000000005|all"};
    for(int i = 0; i < 8; i++) CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, bad[i]), "200|"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "A"), "208|"));

    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "20|medium"), "100|20|1200\n"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "20|hard"), "100|20|1200\n"));
    CHECK(sqlite3_exec(db_handle(), "DELETE FROM questions WHERE id>=61", NULL, NULL, NULL) == SQLITE_OK);
    CHECK_STR(ask(&p, OP_PRACTICE_REQ, "20|hard"), "209|Available|13");
    CHECK(db_exec_file(DB_SEED_PATH) == 0);
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "4|hard"), "100|4|240\n"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "AB"), "200|"));

    char answers[8], expected[32];
    strcpy(answers, p.session->practice.answers);
    snprintf(expected, sizeof(expected), "100|3|4|%s", answers);
    answers[0] = ANSWER_BLANK;
    CHECK_STR(ask(&p, OP_PRACTICE_SUBMIT, answers), expected);
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, answers), "208|"));

    /* Trễ trong khoảng ân hạn thì được nhận, quá thì bị từ chối */
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "2|all"), "100|2|120\n"));
    p.session->practice.deadline = time(NULL) - 1;
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "--"), "100|0|2|"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "2|easy"), "100|"));
    p.session->practice.deadline = time(NULL) - PRACTICE_GRACE_SEC - 2;
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "--"), "208|"));
    peer_close(&p);
}

static void test_subjects(void){
    Peer p = logged_in("chon_mon");
    const char *list = ask(&p, OP_LIST_SUBJECTS, "");
    CHECK(STARTS_WITH(list, "100|5\n1|Mạng máy tính|") && strstr(list, "\n3|Hệ điều hành|30\n"));

    const char *exam = ask(&p, OP_PRACTICE_REQ, "10|easy|3");
    CHECK(STARTS_WITH(exam, "100|10|600\n"));
    CHECK(!strstr(exam, "TCP") && strstr(exam, "|Tiến trình và lập lịch|"));
    CHECK_STR(ask(&p, OP_PRACTICE_REQ, "11|easy|3"), "209|Available|10");
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "5|all|0"), "100|5|"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "5|all|-1"), "200|"));

    const char *bad[] = {"P|3|60|99", "P|3|60|", "P|3|60|1|2"};
    for(int i = 0; i < 3; i++) CHECK(STARTS_WITH(ask(&p, OP_CREATE_ROOM, bad[i]), "200|"));
    CHECK_STR(ask(&p, OP_CREATE_ROOM, "P|31|60|3"), "209|Available|30");
    CHECK(STARTS_WITH(ask(&p, OP_CREATE_ROOM, "Thi HĐH|30|60|3"), "100|Room created|"));
    CHECK(strstr(ask(&p, OP_LIST_ROOMS, ""), "|Thi HĐH|Hệ điều hành|chon_mon|1|WAITING\n") != NULL);
    CHECK_STR(ask(&p, OP_START_EXAM, ""), "100|Exam started");
    exam = read_reply(p.fd, NULL);
    CHECK(STARTS_WITH(exam, "100|30|60|5\n"));
    const char *topics[] = {"Tiến trình và lập lịch", "Quản lý bộ nhớ", "Đồng bộ và deadlock", "Hệ thống tệp"};
    int found = 0;
    for(const char *line = strchr(exam, '\n') + 1; *line; line = strchr(line, '\n') + 1)
        for(int i = 0; i < 4; i++) found += STARTS_WITH(strchr(line, '|') + 1, topics[i]);
    CHECK(found == 30);
    handle_timer_tick(time(NULL) + 60);
    CHECK(STARTS_WITH(read_reply(p.fd, NULL), "100|0|30|"));
    CHECK(strstr(ask(&p, OP_LIST_ROOMS, ""), "|Thi HĐH|Hệ điều hành|chon_mon|1|FINISHED\n") != NULL);
    peer_close(&p);
}

static void test_exam_flow(void){
    Peer owner = logged_in("chu_phong"), guest = logged_in("thi_sinh"), other = logged_in("nguoi_la");
    uint16_t opcode;

    const char *bad[] = {"", "P", "P|3", "P|3|60|x", "P|0|60", "P|51|60", "P|3|29", "P|3|3601", "|3|60", "P|x|60",
        "Tên phòng rất rất rất rất rất rất rất rất rất rất rất rất rất rất rất rất dài|3|60"};
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, bad[i]), "200|"));
    CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, "   |2|30"), "200|"));
    CHECK(STARTS_WITH(ask(&owner, OP_START_EXAM, ""), "206|"));
    CHECK_STR(ask(&owner, OP_LIST_ROOMS, ""), "100|0\n");

    /* 50 câu là mức tối đa: đề phải gửi trọn trong một thông điệp */
    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Giữa kỳ|50|60"), "100|Room created|1");
    CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, "P2|3|60"), "207|"));
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "abc"), "200|"));
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "99"), "206|"));
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "1"), "100|Joined room");
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "1"), "207|"));
    CHECK_STR(ask(&guest, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|Ngẫu nhiên|chu_phong|2|WAITING\n");
    CHECK(STARTS_WITH(ask(&guest, OP_START_EXAM, ""), "205|"));
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, "A"), "208|"));

    CHECK_STR(ask(&owner, OP_START_EXAM, ""), "100|Exam started");
    char exam[MAX_PAYLOAD_SIZE + 1];
    strcpy(exam, read_reply(owner.fd, &opcode));
    CHECK(opcode == OP_EXAM_QUESTION && STARTS_WITH(exam, "100|50|60|1\n"));
    CHECK_STR(read_reply(guest.fd, &opcode), exam);
    CHECK(opcode == OP_EXAM_QUESTION);

    CHECK(STARTS_WITH(ask(&owner, OP_START_EXAM, ""), "207|"));
    CHECK(STARTS_WITH(ask(&other, OP_JOIN_ROOM, "1"), "207|"));
    CHECK(STARTS_WITH(ask(&other, OP_SUBMIT_EXAM, "A"), "205|"));
    CHECK(STARTS_WITH(ask(&other, OP_SAVE_ANSWERS, "A"), "205|"));
    CHECK(STARTS_WITH(ask(&guest, OP_PRACTICE_REQ, "1|all"), "207|"));
    CHECK(STARTS_WITH(ask(&guest, OP_PRACTICE_SUBMIT, "A"), "207|"));
    CHECK_STR(ask(&other, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|Ngẫu nhiên|chu_phong|2|RUNNING\n");
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "1"), "207|"));
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "99"), "206|"));
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "x"), "200|"));

    char answers[MAX_EXAM_QUESTIONS + 1];
    memset(answers, 'A', MAX_EXAM_QUESTIONS);
    answers[MAX_EXAM_QUESTIONS] = '\0';
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, "AB"), "200|"));
    CHECK_STR(ask(&guest, OP_SUBMIT_EXAM, answers), "100|Submitted");
    CHECK(STARTS_WITH(ask(&guest, OP_VIEW_RESULT, "1"), "207|"));
    CHECK(STARTS_WITH(ask(&guest, OP_SAVE_ANSWERS, answers), "208|"));
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, answers), "208|"));

    /* Hết giờ: server tự thu bài và gửi đúng kết quả riêng cho từng người. */
    handle_timer_tick(time(NULL));
    handle_timer_tick(time(NULL) + 60);
    CHECK_STR(read_reply(owner.fd, &opcode), "100|0|50|1");
    CHECK(opcode == OP_EXAM_RESULT);
    int correct, total, id;
    CHECK(sscanf(read_reply(guest.fd, &opcode), "100|%d|%d|%d", &correct, &total, &id) == 3);
    CHECK(correct >= 0 && correct <= 50 && total == 50 && id == 1);
    CHECK(opcode == OP_EXAM_RESULT);
    CHECK(STARTS_WITH(ask(&owner, OP_SUBMIT_EXAM, answers), "208|"));

    const char *result = ask(&other, OP_VIEW_RESULT, "1");
    CHECK(STARTS_WITH(result, "100|2\n"));
    char expected[64];
    snprintf(expected, sizeof(expected), "thi_sinh|%d|50|", correct);
    CHECK(strstr(result, expected) && strstr(result, "chu_phong|0|50|"));
    CHECK_STR(ask(&other, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|Ngẫu nhiên|chu_phong|2|FINISHED\n");

    /* Thi xong phòng này thì tạo và vào được phòng khác mà không cần đăng xuất */
    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Cuối kỳ|2|30"), "100|Room created|2");
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "2"), "100|Joined room");

    CHECK_STR(ask(&owner, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(owner.fd, NULL), "100|2|30|2\n"));
    CHECK(STARTS_WITH(read_reply(guest.fd, NULL), "100|2|30|2\n"));
    CHECK_STR(ask(&guest, OP_LOGOUT, ""), "100|Bye");
    handle_timer_tick(time(NULL) + 30);
    CHECK_STR(read_reply(owner.fd, &opcode), "100|0|2|2");
    peer_close(&owner);
    peer_close(&guest);
    peer_close(&other);
}

static void test_leave_cancel_resume(void){
    Peer owner = logged_in("chu"), guest = logged_in("khach");
    uint16_t opcode;
    CHECK(STARTS_WITH(ask(&owner, OP_LEAVE_ROOM, ""), "206|"));
    CHECK(STARTS_WITH(ask(&owner, OP_RESUME_EXAM, ""), "206|"));

    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Sẽ hủy|3|60"), "100|Room created|3");
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "3"), "100|Joined room");
    CHECK_STR(ask(&guest, OP_LEAVE_ROOM, ""), "100|Left room");
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "3"), "100|Joined room");
    CHECK(STARTS_WITH(ask(&guest, OP_RESUME_EXAM, ""), "207|"));
    CHECK_STR(ask(&owner, OP_LEAVE_ROOM, ""), "100|Room cancelled");
    CHECK_STR(read_reply(guest.fd, &opcode), "100|3");
    CHECK(opcode == OP_ROOM_CANCELLED);
    CHECK(!strstr(ask(&guest, OP_LIST_ROOMS, ""), "Sẽ hủy"));
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "3"), "206|"));

    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Thi lại|3|60"), "100|Room created|4");
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "4"), "100|Joined room");
    CHECK_STR(ask(&owner, OP_START_EXAM, ""), "100|Exam started");
    char exam[MAX_PAYLOAD_SIZE + 1];
    read_reply(owner.fd, NULL);
    strcpy(exam, read_reply(guest.fd, NULL));
    CHECK(STARTS_WITH(ask(&guest, OP_LEAVE_ROOM, ""), "207|"));
    CHECK(STARTS_WITH(ask(&owner, OP_LEAVE_ROOM, ""), "207|"));

    /* Bản nháp theo tài khoản, không trả kèm đáp án của người khác. */
    CHECK_STR(ask(&guest, OP_SAVE_ANSWERS, "D-B"), "100|Saved");
    CHECK(STARTS_WITH(ask(&guest, OP_SAVE_ANSWERS, "AB"), "200|"));
    CHECK(strstr(ask(&owner, OP_RESUME_EXAM, ""), "|4|---\n") != NULL);
    room_leave(guest.session);
    peer_close(&guest);
    guest = peer_open();
    CHECK_STR(ask(&guest, OP_LOGIN, "khach|123"), "100|Login OK");
    const char *again = ask(&guest, OP_RESUME_EXAM, "");
    int seconds = 0;
    CHECK(sscanf(again, "100|3|%d", &seconds) == 1 && seconds >= 55 && seconds <= 60);
    CHECK(strstr(again, "|4|D-B\n") != NULL);
    CHECK_STR(strchr(again, '\n'), strchr(exam, '\n'));
    CHECK_STR(ask(&guest, OP_SUBMIT_EXAM, "ABC"), "100|Submitted");
    CHECK(STARTS_WITH(ask(&guest, OP_RESUME_EXAM, ""), "208|"));
    CHECK_STR(ask(&owner, OP_SUBMIT_EXAM, "---"), "100|Submitted");
    CHECK(STARTS_WITH(ask(&owner, OP_VIEW_RESULT, "4"), "207|"));
    CHECK(strstr(ask(&guest, OP_LIST_ROOMS, ""), "|RUNNING\n") != NULL);
    handle_timer_tick(time(NULL) + 60);
    CHECK_STR(read_reply(owner.fd, &opcode), "100|0|3|4");
    CHECK(opcode == OP_EXAM_RESULT);
    CHECK(STARTS_WITH(read_reply(guest.fd, &opcode), "100|"));
    CHECK(opcode == OP_EXAM_RESULT);
    CHECK(STARTS_WITH(ask(&owner, OP_RESUME_EXAM, ""), "206|"));
    peer_close(&owner);
    peer_close(&guest);
}

static void test_database_lost(void){
    Peer owner = logged_in("mat_csdl"), other = logged_in("chua_co_phong"), guest = peer_open();
    CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, "Không hủy được|3|60"), "100|"));
    db_disconnect();
    CHECK(STARTS_WITH(ask(&owner, OP_LEAVE_ROOM, ""), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_CHANGE_PASSWORD, "123\n456"), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_LIST_ROOMS, ""), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_LIST_SUBJECTS, ""), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_VIEW_RESULT, "1"), "999|"));
    CHECK(STARTS_WITH(ask(&other, OP_CREATE_ROOM, "P|3|60"), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_PRACTICE_REQ, "3|all"), "999|"));
    CHECK(STARTS_WITH(ask(&guest, OP_LOGIN, "thi_sinh|123"), "999|"));
    CHECK(STARTS_WITH(ask(&guest, OP_REGISTER, "moi|123"), "999|"));
    peer_close(&owner);
    peer_close(&other);
    peer_close(&guest);
}

int main(void){
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();
    open_memory_db(1);
    test_account();
    test_grading();
    test_practice();
    test_exam_flow();
    test_leave_cancel_resume();
    test_subjects();
    test_replace_session();
    test_database_lost();
    TEST_PASS();
    return 0;
}
