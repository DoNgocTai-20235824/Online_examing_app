/* Kiểm thử chương trình server thật qua TCP: kết nối, hết giờ, client im lặng, tắt server */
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

int main(void){
    char dir[32], byte;
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();

    /* Tham số sai, hoặc chạy ở thư mục không có CSDL */
    char *bad_port[] = {"server_app", "99999"}, *bad_timeout[] = {"server_app", "9000", "0"};
    CHECK(run_server(2, bad_port) == 1 && run_server(3, bad_timeout) == 1);
    enter_temp_dir(dir);
    CHECK(rename("database", "db_tam") == 0);
    char *no_args[] = {"server_app"};
    CHECK(run_server(1, no_args) == 1);
    CHECK(rename("db_tam", "database") == 0);

    int port = free_port();
    pid_t pid = start_server(port, "3");
    char port_text[16];
    snprintf(port_text, sizeof(port_text), "%d", port);
    char *busy[] = {"server_app", port_text};
    CHECK(run_server(2, busy) == 1);                    // Cổng đang có server khác dùng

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

    /* Hết giờ thi: luồng timer tự thu bài và báo kết quả */
    int owner = login(port, "owner"), guest = login(port, "guest");
    CHECK_STR(request(owner, OP_CREATE_ROOM, "Hết giờ|3|30"), "100|Room created|1");
    CHECK_STR(request(guest, OP_JOIN_ROOM, "1"), "100|Joined room");
    CHECK_STR(request(owner, OP_START_EXAM, ""), "100|Exam started");
    CHECK(STARTS_WITH(read_reply(owner, NULL), "100|3|30\n"));
    CHECK(STARTS_WITH(read_reply(guest, NULL), "100|3|30\n"));
    close(guest);                                       // Mất kết nối giữa giờ thi
    uint16_t opcode = 0;
    time_t begin = time(NULL);
    const char *text = "";
    while(opcode != OP_EXAM_RESULT && time(NULL) - begin < 40){
        sleep(1);
        CHECK(send_msg(owner, OP_PING, "", 0) > 0);
        text = read_reply(owner, &opcode);
    }
    CHECK_STR(text, "100|0|3");
    CHECK(time(NULL) - begin >= 30);
    read_reply(owner, &opcode);                         // PONG còn lại
    CHECK(STARTS_WITH(request(owner, OP_VIEW_RESULT, "1"), "100|2\n"));

    /* Ctrl+C: server đóng kết nối của client và thoát bình thường */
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
    CHECK_STR(request(fd, OP_LIST_ROOMS, ""), "100|1\n1|Hết giờ|owner|2|FINISHED\n");
    CHECK(STARTS_WITH(request(fd, OP_VIEW_RESULT, "1"), "100|2\n"));
    CHECK(stop_server(pid) == 0);
    remove_temp_dir(dir);
    TEST_PASS();
    return 0;
}
