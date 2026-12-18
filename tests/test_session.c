#include "logger.h"
#include "status.h"
#include "test_util.h"

#define SENDERS 8
#define MESSAGES 50

static char g_big[60001];             // Gói lớn: write() phải chia làm nhiều lần

static void *push_messages(void *arg){
    (void)arg;
    for(int i = 0; i < MESSAGES; i++)
        CHECK(session_reply_by_username("alice", OP_EXAM_RESULT, g_big) > 0);
    return NULL;
}

static void test_login(void){
    Peer a = peer_open(), b = peer_open();
    CHECK(a.session->current_room_id == -1 && !a.session->is_authenticated);

    /* Chưa đăng nhập chỉ được đăng ký, đăng nhập và PING */
    uint16_t open_ops[] = {OP_REGISTER, OP_LOGIN, OP_PING};
    uint16_t closed_ops[] = {OP_LOGOUT, OP_PRACTICE_REQ, OP_PRACTICE_SUBMIT, OP_CREATE_ROOM,
                             OP_LIST_ROOMS, OP_JOIN_ROOM, OP_START_EXAM, OP_SUBMIT_EXAM, OP_VIEW_RESULT,
                             OP_CHANGE_PASSWORD, OP_LEAVE_ROOM, OP_RESUME_EXAM, OP_SAVE_ANSWERS, 777};
    size_t closed_count = sizeof(closed_ops) / sizeof(closed_ops[0]);
    for(int i = 0; i < 3; i++) CHECK(check_permission(a.session, open_ops[i]) == ST_OK);
    for(size_t i = 0; i < closed_count; i++) CHECK(check_permission(a.session, closed_ops[i]) == ST_NOT_LOGGED_IN);

    /* Một tài khoản chỉ đăng nhập ở một nơi: phiên mới thay và ngắt phiên cũ */
    char byte;
    Peer old = peer_open();
    CHECK(session_login(old.session, 1, "alice") == 0);
    CHECK(session_login(a.session, 1, "alice") == 1);
    CHECK(!old.session->is_authenticated && a.session->is_authenticated);
    CHECK(read(old.fd, &byte, 1) == 0);
    peer_close(&old);
    for(size_t i = 0; i < closed_count; i++) CHECK(check_permission(a.session, closed_ops[i]) == ST_OK);

    /* Nhiều luồng cùng gửi: các gói không bị trộn vào nhau */
    memset(g_big, 'x', sizeof(g_big) - 1);
    pthread_t tids[SENDERS];
    for(int i = 0; i < SENDERS; i++) pthread_create(&tids[i], NULL, push_messages, NULL);
    for(int i = 0; i < SENDERS * MESSAGES; i++){
        uint16_t opcode;
        CHECK(strcmp(read_reply(a.fd, &opcode), g_big) == 0);
        CHECK(opcode == OP_EXAM_RESULT);
    }
    for(int i = 0; i < SENDERS; i++) pthread_join(tids[i], NULL);
    CHECK(session_reply_by_username("bob", OP_EXAM_RESULT, "x") == -1);

    CHECK(reply_status(a.session, OP_LOGIN, ST_WRONG_LOGIN, "Sai") > 0);
    CHECK(a.session->last_status == ST_WRONG_LOGIN);
    CHECK(reply(a.session, OP_PONG, "PONG") > 0 && a.session->last_status == ST_OK);

    a.session->practice.active = 1;
    session_logout(a.session);
    CHECK(!a.session->is_authenticated && !a.session->practice.active);
    CHECK(session_login(b.session, 1, "alice") == 0);

    close(b.fd);
    CHECK(reply(b.session, OP_PONG, "PONG") == -1);
    int fd = b.session->sockfd;
    session_free(b.session);
    close(fd);
    peer_close(&a);
}

static void *free_later(void *arg){
    usleep(100000);
    session_free(arg);
    return NULL;
}

static void test_table_full_and_shutdown(void){
    static ClientSession *all[MAX_CLIENTS];
    Peer p = peer_open();
    for(int i = 1; i < MAX_CLIENTS; i++) CHECK((all[i] = session_alloc(-1)) != NULL);
    CHECK(session_alloc(-1) == NULL);
    for(int i = 1; i < MAX_CLIENTS; i++) session_free(all[i]);

    session_shutdown_all();
    char byte;
    CHECK(read(p.fd, &byte, 1) == 0);
    CHECK(session_alloc(-1) == NULL);
    pthread_t tid;
    pthread_create(&tid, NULL, free_later, p.session);
    session_wait_all_closed();
    pthread_join(tid, NULL);
}

static void test_logger(void){
    char path[] = "/tmp/exam-log-XXXXXX";
    close(mkstemp(path));
    CHECK(logger_init("/khong/ton/tai/x.log") == -1);
    CHECK(logger_init(path) == 0 && logger_init(path) == 0);
    log_request("127.0.0.1", "alice", OP_START_EXAM, 3, ST_OK);
    log_request("", "", OP_LOGIN, -1, ST_WRONG_LOGIN);
    log_event("FINISH_ROOM", 3, NULL, "reason=time_up");
    log_event("SERVER_SHUTDOWN", -1, NULL, NULL);
    logger_close();
    logger_close();
    log_event("SAU_KHI_DONG", -1, "x", NULL);

    const char *log = read_file(path);
    CHECK(strstr(log, "ip=127.0.0.1 user=alice opcode=6(START_EXAM) room=3 result=100\n"));
    CHECK(strstr(log, "ip=- user=- opcode=2(LOGIN) result=202\n"));
    CHECK(strstr(log, "event=FINISH_ROOM room=3 user=- reason=time_up\n"));
    CHECK(strstr(log, "event=SERVER_SHUTDOWN user=-\n"));
    CHECK(!strstr(log, "SAU_KHI_DONG"));
    unlink(path);

    for(int op = 0; op <= 101; op++) CHECK(opcode_name((uint16_t)op)[0] != '\0');
    CHECK_STR(opcode_name(OP_SUBMIT_EXAM), "SUBMIT_EXAM");
    CHECK_STR(opcode_name(OP_RESUME_EXAM), "RESUME_EXAM");
    CHECK_STR(opcode_name(OP_SAVE_ANSWERS), "SAVE_ANSWERS");
    CHECK_STR(opcode_name(777), "UNKNOWN");
}

int main(void){
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();
    test_login();
    test_logger();
    test_table_full_and_shutdown();
    TEST_PASS();
    return 0;
}
