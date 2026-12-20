#include "test_util.h"

static int login(int port, const char *username){
    char credentials[64];
    snprintf(credentials, sizeof(credentials), "%s|123", username);
    int fd = connect_to(port);
    request(fd, OP_REGISTER, credentials);
    CHECK_STR(request(fd, OP_LOGIN, credentials), "100|Login OK");
    return fd;
}

static int run_server(int argc, char *argv[]){
    pid_t pid = fork();
    if(pid == 0){
        CHECK(freopen("/dev/null", "w", stderr) != NULL);
        exit(server_main(argc, argv));
    }
    return wait_exit(pid);
}

static void test_startup_errors(void){
    char *bad_port[] = {"server_app", "99999"}, *bad_timeout[] = {"server_app", "9000", "0"};
    CHECK(run_server(2, bad_port) == 1 && run_server(3, bad_timeout) == 1);
    char *extra[] = {"server_app", "9000", "90", "extra"};
    CHECK(run_server(4, extra) == 1);
    CHECK(rename("database", "db_tam") == 0);
    char *no_args[] = {"server_app"};
    CHECK(run_server(1, no_args) == 1);
    CHECK(rename("db_tam", "database") == 0);
}

/* Chạy server_main qua socket thật: phục vụ, dừng, khởi động lại vẫn còn phòng chờ */
static void test_restart_keeps_waiting_room(void){
    char byte;
    int port = free_port();
    pid_t pid = start_server(port, "90");
    int owner = login(port, "chu_phong");
    CHECK_STR(request(owner, OP_CREATE_ROOM, "Chờ|3|60"), "100|Room created|1");
    CHECK(stop_server(pid) == 0);
    CHECK(read(owner, &byte, 1) <= 0);
    close(owner);

    pid = start_server(port, "90");
    owner = connect_to(port);
    CHECK_STR(request(owner, OP_LOGIN, "chu_phong|123"), "100|Login OK");
    CHECK_STR(request(owner, OP_LIST_ROOMS, ""), "100|1\n1|Chờ|Ngẫu nhiên|chu_phong|1|WAITING\n");
    int guest = login(port, "khach");
    CHECK_STR(request(guest, OP_JOIN_ROOM, "1"), "100|Joined room");
    CHECK_STR(request(owner, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(owner, NULL), "100|3|60|1\n"));
    CHECK(STARTS_WITH(read_reply(guest, NULL), "100|3|60|1\n"));
    CHECK(stop_server(pid) == 0);
    close(owner);
    close(guest);
    CHECK(strstr(read_file("server.log"), "event=RESTORED_ROOMS user=- count=1") != NULL);
    CHECK(unlink(DB_DEFAULT_PATH) == 0 && unlink("server.log") == 0);
}

static void test_tcp_server(void){
    char byte;
    // Cố định đáp án trong CSDL tạm để kiểm tra điểm của người mất kết nối.
    CHECK(db_connect(DB_DEFAULT_PATH) == 0);
    CHECK(db_exec_file(DB_SCHEMA_PATH) == 0 && db_exec_file(DB_SEED_PATH) == 0);
    CHECK(sqlite3_exec(db_handle(), "UPDATE questions SET answer='B'", NULL, NULL, NULL) == SQLITE_OK);
    db_disconnect();
    int port = free_port();
    pid_t pid = start_server(port, "3");
    char port_text[16];
    snprintf(port_text, sizeof(port_text), "%d", port);
    char *busy[] = {"server_app", port_text};
    CHECK(run_server(2, busy) == 1);

    /* Client im lặng 3 giây bị ngắt, client gửi PING đều thì không */
    int silent = connect_to(port), alive = connect_to(port);
    for(int i = 0; i < 5; i++){
        sleep(1);
        CHECK_STR(request(alive, OP_PING, ""), "PONG");
    }
    CHECK(read(silent, &byte, 1) == 0);
    close(silent);

    /* Gói sai (độ dài quá lớn) chỉ làm mất kết nối đó, server vẫn chạy */
    Header huge = { 1u << 30, OP_LOGIN };
    header_to_network(&huge);
    int rude = connect_to(port);
    CHECK(write(rude, &huge, sizeof(huge)) == sizeof(huge));
    CHECK(read(rude, &byte, 1) == 0);
    close(rude);

    int owner = login(port, "owner"), guest = login(port, "guest");
    CHECK_STR(request(owner, OP_CREATE_ROOM, "Hết giờ|3|30"), "100|Room created|1");
    CHECK_STR(request(guest, OP_JOIN_ROOM, "1"), "100|Joined room");
    time_t begin = time(NULL);
    CHECK_STR(request(owner, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(owner, NULL), "100|3|30|1\n"));
    CHECK(STARTS_WITH(read_reply(guest, NULL), "100|3|30|1\n"));
    CHECK_STR(request(guest, OP_SAVE_ANSWERS, "BB-"), "100|Saved");
    close(guest);
    CHECK_STR(request(owner, OP_SAVE_ANSWERS, "-BA"), "100|Saved");
    uint16_t opcode = 0;
    const char *text = "";
    while(opcode != OP_EXAM_RESULT && time(NULL) - begin < 40){
        sleep(1);
        CHECK(send_msg(owner, OP_PING, "", 0) > 0);
        text = read_reply(owner, &opcode);
    }
    CHECK_STR(text, "100|1|3|1");
    CHECK(time(NULL) - begin >= 30);
    read_reply(owner, &opcode);                         // PONG còn lại
    const char *results = request(owner, OP_VIEW_RESULT, "1");
    CHECK(STARTS_WITH(results, "100|2\nguest|2|3|") && strstr(results, "\nowner|1|3|"));

    CHECK(stop_server(pid) == 0);
    CHECK(read(owner, &byte, 1) <= 0);

    const char *log = read_file("server.log");
    CHECK(strstr(log, "ip=127.0.0.1 user=owner opcode=3(CREATE_ROOM) room=1 result=100"));
    CHECK(strstr(log, "event=CLIENT_TIMEOUT") && strstr(log, "event=FINISH_ROOM room=1"));
    CHECK(strstr(log, "event=EXAM_RESULT room=1 user=guest push=offline"));
    CHECK(strstr(log, "event=SERVER_SHUTDOWN"));

    /* Khởi động lại: tài khoản, phòng đã thi và kết quả vẫn còn */
    pid = start_server(port, "90");
    int fd = connect_to(port);
    CHECK_STR(request(fd, OP_LOGIN, "owner|123"), "100|Login OK");
    CHECK_STR(request(fd, OP_LIST_ROOMS, ""), "100|1\n1|Hết giờ|Ngẫu nhiên|owner|2|FINISHED\n");
    CHECK(STARTS_WITH(request(fd, OP_VIEW_RESULT, "1"), "100|2\nguest|2|3|"));

    /* Phiên cũ chưa đóng: đăng nhập lại được ngay và làm tiếp bài đang thi */
    int stale = login(port, "guest");
    CHECK_STR(request(fd, OP_CREATE_ROOM, "Thi dở|3|600"), "100|Room created|2");
    CHECK_STR(request(stale, OP_JOIN_ROOM, "2"), "100|Joined room");
    CHECK_STR(request(fd, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(stale, NULL), "100|3|600|2\n"));
    CHECK_STR(request(stale, OP_SAVE_ANSWERS, "BB-"), "100|Saved");
    guest = connect_to(port);
    CHECK_STR(request(guest, OP_LOGIN, "guest|123"), "100|Login OK");
    CHECK(read(stale, &byte, 1) == 0);
    close(stale);
    CHECK(strstr(request(guest, OP_RESUME_EXAM, ""), "|2|BB-\n") != NULL);
    CHECK_STR(request(guest, OP_SUBMIT_EXAM, "BBB"), "100|Submitted");

    /* Server chết giữa giờ thi: khởi động lại vẫn xem được điểm người đã nộp */
    CHECK(kill(pid, SIGKILL) == 0 && waitpid(pid, NULL, 0) == pid);
    close(guest);
    close(fd);
    pid = start_server(port, "90");
    fd = connect_to(port);
    CHECK_STR(request(fd, OP_LOGIN, "owner|123"), "100|Login OK");
    CHECK(STARTS_WITH(request(fd, OP_LIST_ROOMS, ""), "100|2\n2|Thi dở|Ngẫu nhiên|owner|1|FINISHED\n"));
    CHECK(STARTS_WITH(request(fd, OP_VIEW_RESULT, "2"), "100|1\nguest|3|3|"));
    CHECK(strstr(read_file("server.log"), "event=INTERRUPTED_ROOMS") != NULL);
    CHECK(stop_server(pid) == 0);
    close(alive);
    close(owner);
    close(fd);
}

int main(int argc, char **argv){
    int unit = argc == 1 || strcmp(argv[1], "--unit") == 0;
    int integration = argc == 1 || strcmp(argv[1], "--integration") == 0;
    CHECK(unit || integration);
    char dir[32];
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();
    enter_temp_dir(dir);
    if(unit){
        test_startup_errors();
        test_restart_keeps_waiting_room();
    }
    if(integration) test_tcp_server();
    remove_temp_dir(dir);
    TEST_PASS();
    return 0;
}
