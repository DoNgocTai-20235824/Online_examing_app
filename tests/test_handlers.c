/* Kiểm thử từng chức năng qua đúng giao thức: gửi yêu cầu, so phản hồi của server */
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
    for(uint16_t op = OP_CREATE_ROOM; op <= OP_VIEW_RESULT; op++)
        CHECK_STR(ask(&a, op, ""), "204|Not logged in");

    const char *bad[] = {"", "khongcodau", "ab|x", "co cach|x", "alice|", "|x",
                         "ten_dang_nhap_dai_qua_31_ky_tu_aaaa|x"};
    for(int i = 0; i < 7; i++) CHECK(STARTS_WITH(ask(&a, OP_REGISTER, bad[i]), "200|"));
    CHECK_STR(ask(&a, OP_REGISTER, "alice|a|b"), "100|Register OK");    // Mật khẩu có '|'
    CHECK(STARTS_WITH(ask(&a, OP_REGISTER, "alice|x"), "201|"));

    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice"), "200|"));
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice|sai"), "202|"));
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "nobody|x"), "202|"));
    CHECK_STR(ask(&a, OP_LOGIN, "alice|a|b"), "100|Login OK");
    CHECK(STARTS_WITH(ask(&a, OP_LOGIN, "alice|a|b"), "203|"));         // Phiên này đã đăng nhập
    CHECK(STARTS_WITH(ask(&b, OP_LOGIN, "alice|a|b"), "203|"));         // Nơi khác đang đăng nhập
    CHECK_STR(ask(&a, 777, ""), "200|Unknown opcode");
    CHECK_STR(ask(&a, OP_LOGOUT, ""), "100|Bye");
    CHECK(STARTS_WITH(ask(&a, OP_LIST_ROOMS, ""), "204|"));
    CHECK_STR(ask(&b, OP_LOGIN, "alice|a|b"), "100|Login OK");
    peer_close(&a);
    peer_close(&b);
}

static void test_grading(void){
    CHECK(exam_grade("ABCD", "ABCD", 4) == 4);
    CHECK(exam_grade("ABCD", "AB-A", 4) == 2);
    CHECK(exam_grade("ABCD", "----", 4) == 0);
    CHECK(exam_grade("ABCD", "ABC", 4) == -1 && exam_grade("ABCD", "ABCDA", 4) == -1);
    CHECK(exam_grade("ABCD", "ABCE", 4) == -1 && exam_grade("ABCD", "ABC ", 4) == -1);

    Question q = { .id = 7, .content = "Q", .options = {"a", "b", "c", "d"}, .answer = 'B' };
    char buf[64];
    CHECK(exam_format(&q, 1, 60, buf, sizeof(buf)));
    CHECK_STR(buf, "100|1|60\n7|Q|a|b|c|d\n");
    CHECK(!exam_format(&q, 1, 60, buf, 12));
}

static void test_practice(void){
    Peer p = logged_in("luyen_tap");
    const char *bad[] = {"", "5", "0|all", "21|all", "x|all", "5|kho", "5|all|x",
                         "00000000000000000000000000000000005|all"};
    for(int i = 0; i < 8; i++) CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, bad[i]), "200|"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "A"), "208|"));       // Chưa lấy đề

    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "20|medium"), "100|20|1200\n"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "4|hard"), "100|4|240\n"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "AB"), "200|"));      // Sai số câu: nộp lại được

    char answers[8], expected[32];
    strcpy(answers, p.session->practice.answers);
    snprintf(expected, sizeof(expected), "100|3|4|%s", answers);
    answers[0] = ANSWER_BLANK;
    CHECK_STR(ask(&p, OP_PRACTICE_SUBMIT, answers), expected);
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, answers), "208|"));   // Nộp lần hai

    /* Trễ trong khoảng ân hạn thì được nhận, quá thì bị từ chối */
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "2|all"), "100|2|120\n"));
    p.session->practice.deadline = time(NULL) - 1;
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "--"), "100|0|2|"));
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_REQ, "2|easy"), "100|"));
    p.session->practice.deadline = time(NULL) - PRACTICE_GRACE_SEC - 2;
    CHECK(STARTS_WITH(ask(&p, OP_PRACTICE_SUBMIT, "--"), "208|"));
    peer_close(&p);
}

/* Trọn luồng: tạo phòng, vào phòng, bắt đầu, nộp bài, xem kết quả */
static void test_exam_flow(void){
    Peer owner = logged_in("chu_phong"), guest = logged_in("thi_sinh"), other = logged_in("nguoi_la");
    uint16_t opcode;

    const char *bad[] = {"", "P", "P|3", "P|3|60|x", "P|0|60", "P|51|60", "P|3|29", "P|3|3601", "|3|60", "P|x|60",
        "Tên phòng rất rất rất rất rất rất rất rất rất rất rất rất rất rất rất rất dài|3|60"};
    for(int i = 0; i < 11; i++) CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, bad[i]), "200|"));
    CHECK(STARTS_WITH(ask(&owner, OP_START_EXAM, ""), "206|"));         // Chưa ở phòng nào
    CHECK_STR(ask(&owner, OP_LIST_ROOMS, ""), "100|0\n");

    /* 50 câu là mức tối đa: đề phải gửi trọn trong một thông điệp */
    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Giữa kỳ|50|60"), "100|Room created|1");
    CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, "P2|3|60"), "207|"));
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "abc"), "200|"));
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "99"), "206|"));
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "1"), "100|Joined room");
    CHECK(STARTS_WITH(ask(&guest, OP_JOIN_ROOM, "1"), "207|"));
    CHECK_STR(ask(&guest, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|chu_phong|2|WAITING\n");
    CHECK(STARTS_WITH(ask(&guest, OP_START_EXAM, ""), "205|"));         // Không phải chủ phòng
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, "A"), "208|"));       // Chưa bắt đầu

    CHECK_STR(ask(&owner, OP_START_EXAM, ""), "100|Exam started");
    char exam[MAX_PAYLOAD_SIZE + 1];
    strcpy(exam, read_reply(owner.fd, &opcode));
    CHECK(opcode == OP_EXAM_QUESTION && STARTS_WITH(exam, "100|50|60\n"));
    CHECK_STR(read_reply(guest.fd, &opcode), exam);                     // Mọi người cùng một đề
    CHECK(opcode == OP_EXAM_QUESTION);

    CHECK(STARTS_WITH(ask(&owner, OP_START_EXAM, ""), "207|"));
    CHECK(STARTS_WITH(ask(&other, OP_JOIN_ROOM, "1"), "207|"));         // Đã bắt đầu: không vào được
    CHECK(STARTS_WITH(ask(&other, OP_SUBMIT_EXAM, "A"), "205|"));       // Không ở trong phòng
    CHECK_STR(ask(&other, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|chu_phong|2|RUNNING\n");
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "1"), "207|"));       // Chưa kết thúc
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "99"), "206|"));
    CHECK(STARTS_WITH(ask(&other, OP_VIEW_RESULT, "x"), "200|"));

    char answers[MAX_EXAM_QUESTIONS + 1];
    memset(answers, 'A', MAX_EXAM_QUESTIONS);
    answers[MAX_EXAM_QUESTIONS] = '\0';
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, "AB"), "200|"));
    int correct = -1;
    CHECK(sscanf(ask(&guest, OP_SUBMIT_EXAM, answers), "100|%d|50", &correct) == 1);
    CHECK(correct >= 0 && correct <= 15);                               // Ngân hàng có 15 đáp án A
    CHECK(STARTS_WITH(ask(&guest, OP_SUBMIT_EXAM, answers), "208|"));

    /* Hết giờ: server tự kết thúc và báo kết quả cho người chưa nộp */
    handle_timer_tick(time(NULL));
    handle_timer_tick(time(NULL) + 60 + SUBMIT_GRACE_SEC + 2);
    CHECK_STR(read_reply(owner.fd, &opcode), "100|0|50");
    CHECK(opcode == OP_EXAM_RESULT);
    CHECK(STARTS_WITH(ask(&owner, OP_SUBMIT_EXAM, answers), "208|"));   // Nộp sau khi kết thúc

    const char *result = ask(&other, OP_VIEW_RESULT, "1");
    CHECK(STARTS_WITH(result, "100|2\n"));
    CHECK(strstr(result, "thi_sinh|") && strstr(result, "chu_phong|0|50|"));
    CHECK_STR(ask(&other, OP_LIST_ROOMS, ""), "100|1\n1|Giữa kỳ|chu_phong|2|FINISHED\n");

    /* Thi xong phòng này thì tạo và vào được phòng khác mà không cần đăng xuất */
    CHECK_STR(ask(&owner, OP_CREATE_ROOM, "Cuối kỳ|2|30"), "100|Room created|2");
    CHECK_STR(ask(&guest, OP_JOIN_ROOM, "2"), "100|Joined room");

    /* Thành viên đăng xuất giữa chừng: không được gửi đề, phòng vẫn chạy */
    CHECK_STR(ask(&owner, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(owner.fd, NULL), "100|2|30\n"));
    CHECK(STARTS_WITH(read_reply(guest.fd, NULL), "100|2|30\n"));
    CHECK_STR(ask(&guest, OP_LOGOUT, ""), "100|Bye");
    handle_timer_tick(time(NULL) + 30 + SUBMIT_GRACE_SEC + 2);
    CHECK_STR(read_reply(owner.fd, &opcode), "100|0|2");

    /* Mất CSDL: báo lỗi 999 chứ không làm chết server */
    db_disconnect();
    CHECK(STARTS_WITH(ask(&owner, OP_LIST_ROOMS, ""), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_VIEW_RESULT, "1"), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_CREATE_ROOM, "P|3|60"), "999|"));
    CHECK(STARTS_WITH(ask(&owner, OP_PRACTICE_REQ, "3|all"), "999|"));
    CHECK(STARTS_WITH(ask(&guest, OP_LOGIN, "thi_sinh|123"), "999|"));
    CHECK(STARTS_WITH(ask(&guest, OP_REGISTER, "moi|123"), "999|"));
    peer_close(&owner);
    peer_close(&guest);
    peer_close(&other);
}

int main(void){
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();
    open_memory_db(1);
    test_account();
    test_grading();
    test_practice();
    test_exam_flow();
    TEST_PASS();
    return 0;
}
