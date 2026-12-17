/* Kiểm thử client: chạy client thật với bàn phím giả lập, nối với server thật hoặc server giả */
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "status.h"
#include "term.h"
#include "test_util.h"
#include <pthread.h>
#include <pty.h>

#define QUESTION "1|Câu hỏi|a|b|c|d\n"

typedef struct {
    pid_t pid;
    int   keyboard;             // Ghi vào đây như gõ bàn phím
    char  screen[32];           // File chứa những gì client in ra
} Client;

static Client client_start(int port){
    Client c;
    int fds[2];
    CHECK(pipe(fds) == 0);
    strcpy(c.screen, "/tmp/exam-screen-XXXXXX");
    int out = mkstemp(c.screen);
    c.pid = fork();
    if(c.pid == 0){
        dup2(fds[0], STDIN_FILENO);
        dup2(out, STDOUT_FILENO);
        close(fds[0]); close(fds[1]);
        char port_text[16];
        snprintf(port_text, sizeof(port_text), "%d", port);
        char *argv[] = {"client_app", "127.0.0.1", port_text, NULL};
        exit(client_main(3, argv));
    }
    close(fds[0]);
    close(out);
    c.keyboard = fds[1];
    return c;
}

static void type(Client *c, const char *keys){
    CHECK(write(c->keyboard, keys, strlen(keys)) == (ssize_t)strlen(keys));
}

static void wait_screen(Client *c, const char *text){
    for(int i = 0; i < 200; i++){
        fflush(NULL);
        if(strstr(read_file(c->screen), text)) return;
        usleep(50000);
    }
    fprintf(stderr, "Màn hình:\n%s\n", read_file(c->screen));
    CHECK(!"khong thay dong chu can cho tren man hinh");
}

/* @return Nội dung màn hình */
static const char *client_end(Client *c, int exit_code){
    close(c->keyboard);
    CHECK(wait_exit(c->pid) == exit_code);
    const char *text = read_file(c->screen);
    unlink(c->screen);
    return text;
}

typedef struct { uint16_t opcode; const char *payload; } Reply;

static int g_listen_fd, g_fake_port;

/* Mỗi yêu cầu (trừ PING) nhận các phản hồi kế tiếp; opcode 0 ngăn cách từng lượt.
   payload NULL: ngắt kết nối. */
static void *fake_server(void *arg){
    const Reply *r = arg;
    int fd = accept(g_listen_fd, NULL, NULL);
    Header hdr;
    static char buf[MAX_PAYLOAD_SIZE + 1];
    while(recv_msg(fd, &hdr, buf, sizeof(buf)) >= 0){
        if(hdr.opcode == OP_PING){
            send_msg(fd, OP_PONG, "PONG", 4);
            continue;
        }
        for(; r->opcode != 0; r++){
            if(!r->payload){
                close(fd);
                return NULL;
            }
            send_msg(fd, r->opcode, r->payload, (uint32_t)strlen(r->payload));
        }
        r++;
    }
    close(fd);
    return NULL;
}

static const char *run_fake(const Reply *replies, const char *keys, int exit_code){
    pthread_t tid;
    pthread_create(&tid, NULL, fake_server, (void *)replies);
    Client c = client_start(g_fake_port);
    type(&c, keys);
    const char *screen = client_end(&c, exit_code);
    pthread_join(tid, NULL);
    return screen;
}

static void open_fake_port(void){
    struct sockaddr_in addr = { .sin_family = AF_INET };
    socklen_t len = sizeof(addr);
    g_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(bind(g_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(listen(g_listen_fd, 4) == 0);
    getsockname(g_listen_fd, (struct sockaddr *)&addr, &len);
    g_fake_port = ntohs(addr.sin_port);
}

#define END   {0, NULL}
#define LOGIN {OP_LOGIN, "100|Login OK"}, END
#define LOGIN_KEYS "2\nalice\n123\n"

static void test_bad_server_replies(void){
    /* Mọi mã lỗi đều có lời giải thích */
    static const Reply errors[] = {
        {OP_REGISTER, "201|x"}, END, {OP_LOGIN, "202|x"}, END, {OP_LOGIN, "203|x"}, END,
        {OP_LOGIN, "204|x"}, END, {OP_LOGIN, "200|x"}, END, {OP_LOGIN, "209|x"}, END,
        {OP_ERROR, "999|x"}, END, LOGIN,
        {OP_LIST_ROOMS, "999|x"}, END, {OP_CREATE_ROOM, "205|x"}, END, {OP_PRACTICE_REQ, "999|x"}, END,
        {OP_LIST_ROOMS, "100|0\n"}, END, {OP_JOIN_ROOM, "206|x"}, END,
        {OP_LIST_ROOMS, "100|1\nsai định dạng\n"}, END, {OP_VIEW_RESULT, "207|x"}, END,
        {OP_LIST_ROOMS, "100|0\n"}, END, {OP_VIEW_RESULT, "206|x"}, END,
    };
    const char *s = run_fake(errors,
        "1\nalice\n123\n123\n" LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS
        "3\n2\nP\n3\n60\n1\n\n\n4\n1\n6\n1\n6\n1\n0\n", 0);
    CHECK(strstr(s, "đã tồn tại") && strstr(s, "Sai tên đăng nhập") && strstr(s, "ở nơi khác"));
    CHECK(strstr(s, "chưa đăng nhập") && strstr(s, "không đủ câu hỏi") && strstr(s, "không xác định"));
    CHECK(strstr(s, "không có quyền") && strstr(s, "(Trống)") && strstr(s, "Phòng 1 chưa kết thúc"));

    /* Đề và kết quả sai định dạng */
    static const Reply malformed[] = { LOGIN,
        {OP_PRACTICE_REQ, "100|1|60\nhỏng\n"}, END,
        {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {OP_PRACTICE_SUBMIT, "100|1|9|A"}, END,
        {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {OP_PRACTICE_SUBMIT, "208|x"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|2|60\n" QUESTION}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "100|x"}, END,
    };
    s = run_fake(malformed, LOGIN_KEYS "1\n1\n\n1\n1\n\nA\ns\ny\n1\n1\n\nA\ns\ny\n5\n5\nA\ns\ny\n0\n", 0);
    CHECK(strstr(s, "Đề nhận từ server không hợp lệ") && strstr(s, "Đề thi nhận từ server không hợp lệ"));
    CHECK(strstr(s, "Kết quả nhận từ server không hợp lệ") && strstr(s, "Bài nộp bị từ chối"));

    /* Nộp sát giờ: server từ chối (208) rồi gửi kết quả nó đã tự chấm */
    static const Reply late[] = { LOGIN,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "208|x"}, {OP_EXAM_RESULT, "100|0|1"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "205|x"}, END,
        /* Server thu bài trong lúc người dùng chưa gõ gì */
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60\n" QUESTION},
        {OP_EXAM_RESULT, "100|0|1"}, END,
    };
    s = run_fake(late, LOGIN_KEYS "5\ns\ny\n5\ns\ny\n5\n", 0);
    CHECK(strstr(s, "thu bài trước khi bài nộp tới nơi") && strstr(s, "Server đã thu bài.\n"));
}

/* Mất kết nối ở từng màn hình: client báo lỗi và thoát với mã 1 */
static void test_disconnects(void){
    static const struct { const char *keys; Reply replies[8]; } cases[] = {
        { "1\nalice\n1\n1\n",          {{OP_REGISTER, NULL}} },
        { LOGIN_KEYS,                  {{OP_LOGIN, NULL}} },
        { LOGIN_KEYS "1\n\n\n",        {LOGIN, {OP_PRACTICE_REQ, NULL}} },
        { LOGIN_KEYS "1\n1\n\ns\ny\n", {LOGIN, {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {1, NULL}} },
        { LOGIN_KEYS "2\nP\n3\n60\n",  {LOGIN, {OP_CREATE_ROOM, NULL}} },
        { LOGIN_KEYS "3\n",            {LOGIN, {OP_LIST_ROOMS, NULL}} },
        { LOGIN_KEYS "4\n",            {LOGIN, {OP_LIST_ROOMS, NULL}} },
        { LOGIN_KEYS "4\n1\n",         {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END, {1, NULL}} },
        { LOGIN_KEYS "5\n",            {LOGIN, {OP_START_EXAM, "100|x"}, {1, NULL}} },
        { LOGIN_KEYS "5\n",            {LOGIN, {OP_START_EXAM, "100|x"},
                                        {OP_EXAM_QUESTION, "100|1|60\n" QUESTION}, {1, NULL}} },
        { LOGIN_KEYS "5\ns\ny\n",      {LOGIN, {OP_START_EXAM, "100|x"},
                                        {OP_EXAM_QUESTION, "100|1|60\n" QUESTION}, END, {1, NULL}} },
        { LOGIN_KEYS "6\n1\n",         {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END, {1, NULL}} },
        { LOGIN_KEYS "7\n",            {LOGIN, {OP_LOGOUT, NULL}} },
    };
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        CHECK(strstr(run_fake(cases[i].replies, cases[i].keys, 1), "Mất kết nối tới server."));
}

/* Nhiều luồng cùng gửi yêu cầu xen với PING: mỗi luồng nhận đúng phản hồi của mình */
static void *ask_many(void *arg){
    char resp[64];
    for(int i = 0; i < 200; i++)
        CHECK(client_request(OP_LOGIN, arg, resp, sizeof(resp)) == ST_WRONG_LOGIN);
    return NULL;
}

static void test_network(void){
    char buf[64];
    CHECK(client_connect("khong phai ip", 9000) == -1);
    CHECK(client_connect("127.0.0.1", free_port()) == -1);

    int port = free_port();
    pid_t server = start_server(port, "2");
    CHECK(client_connect("127.0.0.1", port) == 0);
    pthread_t tids[4];
    for(int i = 0; i < 4; i++) pthread_create(&tids[i], NULL, ask_many, "nobody|x");
    for(int i = 0; i < 4; i++) pthread_join(tids[i], NULL);

    /* Server ngắt client im lặng sau 2 giây; PING tự động giữ được kết nối */
    sleep(4);
    CHECK(client_request(OP_LIST_ROOMS, "", buf, sizeof(buf)) == ST_NOT_LOGGED_IN);
    CHECK(client_wait_exam_result(buf, sizeof(buf), 1200) == 0);
    CHECK(!client_exam_should_stop());

    CHECK(stop_server(server) == 0);
    CHECK(client_wait_exam(buf, sizeof(buf)) == -1);
    CHECK(client_exam_should_stop());
    CHECK(client_request(OP_PING, "", buf, sizeof(buf)) == -1);
    client_disconnect();
}

static int always_stop(void){ return 1; }

static ExamOutcome run_exam(const char *keys, int n, int duration, char *answers, int keep_open,
                            int (*should_stop)(void)){
    static ExamQuestion questions[MAX_EXAM_QUESTIONS];
    int fds[2], saved = dup(STDIN_FILENO);
    CHECK(pipe(fds) == 0);
    CHECK(write(fds[1], keys, strlen(keys)) == (ssize_t)strlen(keys));
    if(!keep_open) close(fds[1]);
    dup2(fds[0], STDIN_FILENO);
    ExamOutcome outcome = exam_run(questions, n, duration, answers, should_stop);
    dup2(saved, STDIN_FILENO);
    close(saved);
    close(fds[0]);
    if(keep_open) close(fds[1]);
    return outcome;
}

static void test_exam_screen(void){
    char a[MAX_EXAM_QUESTIONS + 1];
    ExamQuestion q[2];
    int duration;
    CHECK(exam_parse_questions("100|2|90\n" QUESTION "2|Q2|1|2|3|4\n", q, 2, &duration) == 2);
    CHECK(duration == 90);
    CHECK_STR(q[0].content, "Câu hỏi"); CHECK_STR(q[1].options[3], "4");
    const char *bad[] = {"", "100|1\n", "100|3|60\n" QUESTION, "100|0|60\n", "100|1|0\n", "100|1|60\n", "100|1|60\n1|a|b\n"};
    for(int i = 0; i < 7; i++) CHECK(exam_parse_questions(bad[i], q, 2, &duration) == -1);

    CHECK(run_exam("a\nB\r\n c \ns\ny\n", 3, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "ABC");
    /* Sửa đáp án, nhảy câu, lùi / tiến, xóa, xem tổng quan, từ chối nộp rồi nộp */
    CHECK(run_exam("A\np\nD\n3\nC\n\n-\nn\np\nn\n1\np\nl\ns\nn\ns\nY\n", 3, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "D--");
    /* Nhập sai không làm đổi bài làm */
    CHECK(run_exam("E\nAB\n9\n0\n?\n"
                   "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\nB", 2, 60, a, 0, NULL) == EXAM_EOF);
    CHECK_STR(a, "--");
    /* Hết giờ dù không gõ gì; có cảnh báo khi còn 10 giây */
    time_t begin = time(NULL);
    CHECK(run_exam("A\n", 2, 11, a, 1, NULL) == EXAM_TIME_UP);
    CHECK(time(NULL) - begin >= 10 && time(NULL) - begin <= 13);
    CHECK_STR(a, "A-");
    CHECK(run_exam("", 1, 60, a, 1, always_stop) == EXAM_STOPPED);
}

static void test_full_flow(void){
    int port = free_port();
    pid_t server = start_server(port, "90");
    Client owner = client_start(port), guest = client_start(port);

    /* Nhập sai ở menu và màn hình tài khoản */
    type(&owner, "x\n9\n1\na b\n1\nhang\n\n1\nhang\n123\n456\n2\nkhong hop le\n");
    type(&owner, "1\nhang\n123\n123\n2\nhang\nsai\n2\nhang\n123\n");
    wait_screen(&owner, "Xin chào, hang");
    type(&guest, "1\ntai\n1\n1\n2\ntai\n1\n");
    wait_screen(&guest, "Xin chào, tai");

    type(&owner, "1\nabc\n99\n-1\n1\n3\n\nA\nB\ns\ny\n");             // Luyện tập
    wait_screen(&owner, "[BỎ TRỐNG]");

    type(&owner, "2\na|b\n2\nPhòng\n0\n0\n0\n2\nPhòng thi có cái tên rất dài để thử cắt cột\n2\n60\n");
    wait_screen(&owner, "Mã phòng: 1.");
    type(&guest, "5\n4\n1\n");                                          // Chưa ở phòng, rồi vào phòng 1
    wait_screen(&guest, "Đang chờ chủ phòng");
    type(&owner, "3\n6\n1\n");
    wait_screen(&owner, "chưa kết thúc nên chưa xem được");
    type(&owner, "5\nA\nB\ns\ny\n");
    wait_screen(&guest, "Câu 1/2");
    type(&guest, "C\nl\ns\ny\n");
    wait_screen(&guest, "KẾT QUẢ: đúng");
    type(&guest, "6\n1\n7\n0\n");                                       // Xem kết quả, đăng xuất, thoát

    const char *s = client_end(&guest, 0);
    CHECK(strstr(s, "KẾT QUẢ PHÒNG 1") && strstr(s, "Thời điểm nộp") && strstr(s, "hang  "));
    CHECK(strstr(s, "Đã kết thúc") && strstr(s, "chưa ở phòng nào"));
    s = client_end(&owner, 0);
    CHECK(strstr(s, "Lựa chọn không hợp lệ") && strstr(s, "Tên đăng nhập không hợp lệ"));
    CHECK(strstr(s, "không khớp") && strstr(s, "Sai tên đăng nhập") && strstr(s, "Nhập sai quá 3 lần"));
    CHECK(strstr(s, "Chưa bắt đầu") && strstr(s, "KẾT QUẢ: đúng"));
    CHECK(stop_server(server) == 0);
}

static void test_arguments(void){
    char *cases[][3] = {{"client_app", "127.0.0.1", "abc"}, {"client_app", "sai dia chi", "9000"}};
    for(int i = 0; i < 2; i++){
        pid_t pid = fork();
        if(pid == 0){
            CHECK(freopen("/dev/null", "w", stderr) != NULL);
            exit(client_main(3, cases[i]));
        }
        CHECK(wait_exit(pid) == 1);
    }
}

/* Chạy trong terminal giả: ẩn mật khẩu, có màu, xóa màn hình, chờ Enter */
static void test_terminal(void){
    int master;
    pid_t pid = forkpty(&master, NULL, NULL, NULL);
    if(pid == 0){
        setenv("TERM", "xterm", 1);
        unsetenv("NO_COLOR");
        char password[8];
        CHECK(input_password("Mat khau: ", password, sizeof(password)) == 0);
        CHECK_STR(password, "bimat");
        CHECK(term_color_enabled());
        term_ok("xong");
        term_pause();
        term_clear();
        exit(0);
    }
    char screen[1024] = "";
    size_t len = 0;
    usleep(300000);
    CHECK(write(master, "bimat\n", 6) == 6);
    usleep(300000);
    CHECK(write(master, "\n", 1) == 1);
    ssize_t n;
    while(len < sizeof(screen) - 1 && (n = read(master, screen + len, sizeof(screen) - 1 - len)) > 0)
        len += (size_t)n;
    screen[len] = '\0';
    CHECK(wait_exit(pid) == 0);
    CHECK(strstr(screen, "Mat khau") && !strstr(screen, "bimat"));      // Mật khẩu không hiện ra
    CHECK(strstr(screen, TERM_GREEN) && strstr(screen, "Nhấn Enter") && strstr(screen, "\033[2J"));
    close(master);
}

int main(void){
    char dir[32];
    signal(SIGPIPE, SIG_IGN);
    silence_stdout();
    enter_temp_dir(dir);
    open_fake_port();
    test_arguments();
    test_terminal();
    test_exam_screen();
    test_full_flow();
    test_bad_server_replies();
    test_disconnects();
    test_network();
    close(g_listen_fd);
    remove_temp_dir(dir);
    TEST_PASS();
    return 0;
}
