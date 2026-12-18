#include "framing.h"
#include "test_util.h"
#include "text.h"
#include <pthread.h>

typedef struct { int fd; const char *data; size_t len; } SlowWriter;

/* Gửi từng byte một để giả lập TCP xé nhỏ thông điệp */
static void *slow_writer(void *arg){
    SlowWriter *w = arg;
    for(size_t i = 0; i < w->len; i++){
        CHECK(write(w->fd, w->data + i, 1) == 1);
        usleep(1000);
    }
    return NULL;
}

static void on_alarm(int signo){ (void)signo; }

static void test_framing(void){
    int fds[2];
    char buf[64];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);

    SlowWriter w = { fds[0], "hello world", 11 };
    pthread_t tid;
    pthread_create(&tid, NULL, slow_writer, &w);
    CHECK(readn(fds[1], buf, 11) == 11);
    CHECK(memcmp(buf, "hello world", 11) == 0);
    pthread_join(tid, NULL);

    /* read() bị tín hiệu ngắt (EINTR) thì đọc tiếp */
    struct sigaction sa = { .sa_handler = on_alarm };
    sigaction(SIGALRM, &sa, NULL);
    struct itimerval timer = { .it_value = { .tv_usec = 5000 }, .it_interval = { .tv_usec = 5000 } };
    setitimer(ITIMER_REAL, &timer, NULL);
    w = (SlowWriter){ fds[0], "0123456789012345678901234567890123456789", 40 };
    pthread_create(&tid, NULL, slow_writer, &w);
    CHECK(readn(fds[1], buf, 40) == 40);
    pthread_join(tid, NULL);

    /* Gửi nhiều hơn bộ đệm của socket: writen phải chờ và ghi tiếp */
    static char big[1 << 20], got[1 << 20];
    memset(big, 'x', sizeof(big));
    pid_t pid = fork();
    if(pid == 0) _exit(writen(fds[0], big, sizeof(big)) == sizeof(big) ? 0 : 1);
    usleep(50000);
    CHECK(readn(fds[1], got, sizeof(got)) == sizeof(got));
    CHECK(memcmp(big, got, sizeof(big)) == 0);
    CHECK(wait_exit(pid) == 0);
    memset(&timer, 0, sizeof(timer));
    setitimer(ITIMER_REAL, &timer, NULL);

    CHECK(writen(fds[0], "abc", 3) == 3);
    close(fds[0]);
    CHECK(readn(fds[1], buf, 10) == 3);
    CHECK(writen(fds[1], "x", 1) == -1);
    close(fds[1]);
    CHECK(readn(fds[1], buf, 1) == -1);
}

static void test_message(void){
    int fds[2];
    char buf[64];
    Header hdr;
    CHECK(sizeof(Header) == 6);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);

    /* Hai gói dính liền nhau vẫn tách đúng */
    CHECK(send_msg(fds[0], OP_LOGIN, "alice|123", 9) == 15);
    CHECK(send_msg(fds[0], OP_LOGOUT, NULL, 0) == 6);
    CHECK(recv_msg(fds[1], &hdr, buf, sizeof(buf)) == 9);
    CHECK(hdr.opcode == OP_LOGIN && hdr.payload_len == 9);
    CHECK_STR(buf, "alice|123");
    CHECK(recv_msg(fds[1], &hdr, buf, sizeof(buf)) == 0);
    CHECK(hdr.opcode == OP_LOGOUT);
    CHECK_STR(buf, "");

    unsigned char raw[6];
    CHECK(send_msg(fds[0], 0x0102, "", 0) == 6);
    CHECK(readn(fds[1], raw, 6) == 6);
    CHECK(raw[3] == 0 && raw[4] == 1 && raw[5] == 2);

    CHECK(send_msg(fds[0], OP_SUBMIT_EXAM, "AB\0C", 4) == 10);
    CHECK(recv_msg(fds[1], &hdr, buf, sizeof(buf)) == -1);
    CHECK(send_msg(fds[0], OP_LOGIN, NULL, 5) == -1);
    CHECK(send_msg(fds[0], OP_LOGIN, buf, MAX_PAYLOAD_SIZE + 1) == -1);

    /* Payload dài hơn bộ đệm nhận: từ chối, không tràn bộ nhớ */
    CHECK(send_msg(fds[0], OP_LOGIN, "0123456789", 10) == 16);
    CHECK(recv_msg(fds[1], &hdr, buf, 10) == -1);
    CHECK(readn(fds[1], buf, 10) == 10);

    /* Đứt kết nối giữa payload, giữa header, và khi gửi */
    hdr = (Header){ 10, OP_LOGIN };
    header_to_network(&hdr);
    CHECK(writen(fds[0], &hdr, 6) == 6 && writen(fds[0], "abc", 3) == 3);
    close(fds[0]);
    CHECK(recv_msg(fds[1], &hdr, buf, sizeof(buf)) == -1);
    CHECK(recv_msg(fds[1], &hdr, buf, sizeof(buf)) == -1);
    CHECK(send_msg(fds[1], OP_PING, "", 0) == -1);
    close(fds[1]);
}

static void test_text(void){
    int v = -1;
    CHECK(parse_int("0", 0, 9, &v) && v == 0);
    CHECK(parse_int("2147483647", 1, INT_MAX, &v) && v == INT_MAX);
    const char *bad[] = {"", "abc", "1a", "-1", "+1", " 1", "1.5", "2147483648", "99999999999999999999"};
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(!parse_int(bad[i], 0, INT_MAX, &v));
    CHECK(!parse_int(NULL, 0, 9, &v) && !parse_int("3", 5, 9, &v) && !parse_int("10", 5, 9, &v));

    char s[] = " \t a b \t ", blank[] = "  ";
    CHECK_STR(trim(s), "a b");
    CHECK_STR(trim(blank), "");

    char ok[] = "a||c", few[] = "a|b", many[] = "a|b|c|d", *f[3];
    CHECK(split_fields(ok, f, 3));
    CHECK_STR(f[0], "a"); CHECK_STR(f[1], ""); CHECK_STR(f[2], "c");
    CHECK(!split_fields(few, f, 3) && !split_fields(many, f, 3));

    char buf[8];
    size_t len = 0;
    CHECK(!text_append(buf, 0, &len, "abc") && len == 0);
    CHECK(text_append(buf, sizeof(buf), &len, "%d|", 12) && len == 3);
    CHECK(!text_append(buf, sizeof(buf), &len, "qua dai"));
    CHECK_STR(buf, "12|");

    CHECK(valid_username("abc") && valid_username("A_b.c-9"));
    CHECK(!valid_username("ab") && !valid_username("a b") && !valid_username("a|bc"));
    CHECK(!valid_username("0123456789012345678901234567890x"));
    CHECK(valid_password("a|b c") && !valid_password("") && !valid_password("a\tb"));
    CHECK(valid_room_name("Phòng 1") && !valid_room_name("a|b") && !valid_room_name(""));
    CHECK(!valid_room_name("    ") && !valid_room_name("abc\n"));
    CHECK(valid_answers("AB-CD", 5) && valid_answers("---", 3));
    CHECK(!valid_answers("", 0) && !valid_answers("AB", 1) && !valid_answers("Ax", 2));
    char long_name[ROOM_NAME_MAX + 2];
    memset(long_name, 'a', sizeof(long_name));
    long_name[ROOM_NAME_MAX + 1] = '\0';
    CHECK(!valid_room_name(long_name));
}

int main(void){
    signal(SIGPIPE, SIG_IGN);
    test_framing();
    test_message();
    test_text();
    TEST_PASS();
    return 0;
}
