#define _GNU_SOURCE
#include "client_net.h"
#include "exam_ui.h"
#include "input.h"
#include "status.h"
#include "term.h"
#include "test_util.h"
#include <ctype.h>
#include <poll.h>
#include <pthread.h>
#include <pty.h>
#include <termios.h>

#define QUESTION "1|tcp|Câu hỏi|a|b|c|d\n"

typedef struct {
    pid_t pid;
    int   keyboard;
    char  screen[32];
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

static void wait_screen_for(Client *c, const char *text, int seconds){
    for(int i = 0; i < seconds * 20; i++){
        fflush(NULL);
        if(strstr(read_file(c->screen), text)) return;
        usleep(50000);
    }
    fprintf(stderr, "Màn hình:\n%s\n", read_file(c->screen));
    CHECK(!"khong thay dong chu can cho tren man hinh");
}

static void wait_screen(Client *c, const char *text){
    wait_screen_for(c, text, 10);
}

static const char *client_end(Client *c, int exit_code){
    close(c->keyboard);
    CHECK(wait_exit(c->pid) == exit_code);
    const char *text = read_file(c->screen);
    unlink(c->screen);
    return text;
}

typedef struct { uint16_t opcode; const char *payload; } Reply;
typedef struct { const Reply *replies; size_t count; } Script;

static int g_listen_fd, g_fake_port;

/* Mỗi yêu cầu (trừ PING) nhận các phản hồi kế tiếp; opcode 0 ngăn cách từng lượt.
   payload NULL: ngắt kết nối. */
static void *fake_server(void *arg){
    const Script *script = arg;
    const Reply *r = script->replies, *end = r + script->count;
    int fd = accept(g_listen_fd, NULL, NULL);
    CHECK(fd >= 0);
    Header hdr;
    static char buf[MAX_PAYLOAD_SIZE + 1];
    while(recv_msg(fd, &hdr, buf, sizeof(buf)) >= 0){
        if(hdr.opcode == OP_PING){
            send_msg(fd, OP_PONG, "PONG", 4);
            continue;
        }
        CHECK(r < end);
        int replied = 0;
        for(; r < end && r->opcode != 0; r++){
            if(!r->payload){
                close(fd);
                return NULL;
            }
            if(r->opcode == hdr.opcode || r->opcode == OP_ERROR) replied++;
            else CHECK(r->opcode == OP_EXAM_RESULT || r->opcode == OP_EXAM_QUESTION ||
                       r->opcode == OP_ROOM_CANCELLED);
            send_msg(fd, r->opcode, r->payload, (uint32_t)strlen(r->payload));
        }
        CHECK(r < end && replied == 1);
        r++;
    }
    close(fd);
    return NULL;
}

static const char *run_script(Script script, const char *keys, const char *until, int exit_code){
    pthread_t tid;
    Client c = client_start(g_fake_port);
    CHECK(pthread_create(&tid, NULL, fake_server, &script) == 0);
    type(&c, keys);
    if(until) wait_screen(&c, until);
    const char *screen = client_end(&c, exit_code);
    pthread_join(tid, NULL);
    return screen;
}

#define SCRIPT(a) ((Script){(a), sizeof(a) / sizeof((a)[0])})
#define run_fake(replies, keys, code) run_script(SCRIPT(replies), keys, NULL, code)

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
#define SUBJECTS {OP_LIST_SUBJECTS, "100|2\n1|Mạng|40\n9|Cơ sở dữ liệu|30\n"}, END
#define LOGIN_KEYS "2\nalice\n123\n"

static void test_client_screens(void){
    static const Reply practice[] = {
        {OP_REGISTER, "100|Register OK"}, END, LOGIN,
        {OP_CHANGE_PASSWORD, "202|Wrong current password"}, END,
        {OP_CHANGE_PASSWORD, "100|Password changed"}, END,
        SUBJECTS, {OP_PRACTICE_REQ, "100|3|180\n" QUESTION "2|la|Q2|a|b|c|d\n3||Q3|a|b|c|d\n"}, END,
        {OP_PRACTICE_SUBMIT, "100|1|3|ABC"}, END,
        {OP_LOGOUT, "100|Bye"}, END
    };
    const char *s = run_fake(practice,
        "x\n1\na b\n1\nalice\n123\n456\n1\nalice\n123\n123\n" LOGIN_KEYS
        "10\nwrong\n1\n1\n10\n123\n2\n2\n1\n2\n3\n0\nA\nC\ns\ny\n7\n0\n", 0);
    CHECK(strstr(s, "Đăng ký thành công.") && strstr(s, "Đã đổi mật khẩu.") && strstr(s, "Đã đăng xuất."));
    CHECK(strstr(s, "Lĩnh vực: tcp\nCâu hỏi\n"));
    CHECK(strstr(s, "Lĩnh vực: la\nQ2\n") && strstr(s, "Lĩnh vực: Khác\nQ3\n"));
    /* Lời nhắc ngắn gọn, quy định chỉ hiện khi nhập sai */
    CHECK(!strchr(s, '(') && strstr(s, "cần 3-31 ký tự") < strstr(s, "Đăng ký thành công."));
    CHECK(strstr(s, "KẾT QUẢ: đúng 1/3 câu") && strstr(s, "[ĐÚNG]"));
    CHECK(strstr(s, "[SAI]") && strstr(s, "[BỎ TRỐNG]"));

    static const Reply rooms[] = { LOGIN,
        SUBJECTS, {OP_CREATE_ROOM, "100|Room created|17"}, END,
        {OP_LIST_ROOMS, "100|1\n17|Thi|Mạng máy tính|alice|1|WAITING\n"}, END,
        {OP_LEAVE_ROOM, "100|Room cancelled"}, END,
        {OP_LIST_ROOMS, "100|1\n18|Mạng|Mạng máy tính|bob|1|WAITING\n"}, END,
        {OP_JOIN_ROOM, "100|Joined room"}, END, {OP_LEAVE_ROOM, "100|Left room"}, END,
        {OP_LIST_ROOMS, "100|2\n18|Mạng|Mạng máy tính|bob|2|RUNNING\n19|Thi|Mạng máy tính|bob|3|FINISHED\n"}, END,
        {OP_VIEW_RESULT, "100|3\n"
                         "sinhvien_2026_nhom01_123456789A|3|3|2026-12-18 10:30:00\n"
                         "bob|2|3|2026-12-18 10:30:00\n"
                         "sinhvien_2026_nhom01_123456789B|1|3|2026-12-18 10:30:00\n"}, END,
        {OP_RESUME_EXAM, "100|1|12|20|B\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, END,
        {OP_RESUME_EXAM, "208|Submitted"}, END
    };
    s = run_fake(rooms, LOGIN_KEYS "2\nThi\n0\n1\n30\n3\n9\n4\n18\nq\n6\n19\n8\ns\ny\n8\n0\n", 0);
    CHECK(strstr(s, "Mã phòng: 17") && strstr(s, "Đã rời phòng."));
    CHECK(strstr(s, "Chưa bắt đầu") && strstr(s, "Đang diễn ra") && strstr(s, "Đã kết thúc"));
    CHECK(strstr(s, "KẾT QUẢ PHÒNG 19") && strstr(s, "2026-12-18 10:30:00"));
    /* Hai tên dài 31 ký tự chỉ khác ở ký tự cuối phải hiện đủ cùng điểm tương ứng. */
    CHECK(strstr(s, "sinhvien_2026_nhom01_123456789A  3"));
    CHECK(strstr(s, "sinhvien_2026_nhom01_123456789B  1"));
    CHECK(strstr(s, "Đã khôi phục 1/1 câu") && strstr(s, "Bạn đã nộp bài"));
    CHECK(!strstr(s, "KẾT QUẢ: đúng"));

    static const Reply pending[] = { LOGIN,
        {OP_EXAM_RESULT, "100|2|3|7"}, {OP_LIST_ROOMS, "100|0\n"}, END,
        {OP_JOIN_ROOM, "206|Room not found"}, END
    };
    s = run_fake(pending, LOGIN_KEYS "4\n77\n0\n", 0);
    CHECK(strstr(s, "Phòng 7 đã kết thúc. Bạn đúng 2/3 câu"));
    CHECK(strstr(s, "Phòng không tồn tại"));
}

static void test_invalid_input(void){
    static const Reply script[] = { LOGIN, SUBJECTS, SUBJECTS };
    const char *s = run_fake(script, LOGIN_KEYS
        "1\n0\n1234567890123456789012345678901234567890\n0\n21\n"
        "2\n   \n1\n", 0);
    CHECK(strstr(s, "Nhập sai quá 3 lần"));
    CHECK(strstr(s, "Tên phòng không được để trống"));
}

static void test_bad_server_replies(void){
    static const Reply errors[] = {
        {OP_REGISTER, "201|x"}, END, {OP_LOGIN, "202|x"}, END, {OP_LOGIN, "203|x"}, END,
        {OP_LOGIN, "204|x"}, END, {OP_LOGIN, "200|x"}, END, {OP_LOGIN, "209|x"}, END,
        {OP_ERROR, "999|x"}, END, LOGIN,
        {OP_LIST_ROOMS, "999|x"}, END, SUBJECTS, {OP_CREATE_ROOM, "205|x"}, END, SUBJECTS, {OP_PRACTICE_REQ, "999|x"}, END,
        {OP_LIST_ROOMS, "100|0\n"}, END, {OP_JOIN_ROOM, "206|x"}, END,
        {OP_LIST_ROOMS, "100|1\nsai định dạng\n"}, END, {OP_VIEW_RESULT, "207|x"}, END,
        {OP_LIST_ROOMS, "100|0\n"}, END, {OP_VIEW_RESULT, "206|x"}, END,
    };
    const char *s = run_fake(errors,
        "1\nalice\n123\n123\n" LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS LOGIN_KEYS
        "3\n2\nP\n0\n3\n60\n1\n0\n\n\n4\n1\n6\n1\n6\n1\n0\n", 0);
    CHECK(strstr(s, "đã tồn tại") && strstr(s, "Sai tên đăng nhập") && strstr(s, "ở nơi khác"));
    CHECK(strstr(s, "chưa đăng nhập") && strstr(s, "không đủ câu hỏi") && strstr(s, "không xác định"));
    CHECK(strstr(s, "không có quyền") && strstr(s, "Chưa có dữ liệu.") && strstr(s, "Phòng 1 chưa kết thúc"));

    static const Reply malformed[] = { LOGIN,
        SUBJECTS, {OP_PRACTICE_REQ, "100|1|60\nhỏng\n"}, END,
        SUBJECTS, {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {OP_PRACTICE_SUBMIT, "100|1|9|A"}, END,
        SUBJECTS, {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {OP_PRACTICE_SUBMIT, "208|x"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|2|60|16\n" QUESTION}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, END,
        {OP_SAVE_ANSWERS, "100|Saved"}, END,
        {OP_SUBMIT_EXAM, "100|x"}, END,
    };
    s = run_fake(malformed, LOGIN_KEYS "1\n0\n1\n\n1\n0\n1\n\nA\ns\ny\n1\n0\n1\n\nA\ns\ny\n5\n5\nA\ns\ny\n0\n", 0);
    CHECK(strstr(s, "Đề nhận từ server không hợp lệ") && strstr(s, "Đề thi nhận từ server không hợp lệ"));
    CHECK(strstr(s, "Kết quả nhận từ server không hợp lệ") && strstr(s, "Bài nộp bị từ chối"));
    CHECK(strstr(s, "Xác nhận nộp bài không hợp lệ") && !strstr(s, "Đã nộp bài."));

    /* Nộp sát giờ: server từ chối (208) rồi gửi kết quả nó đã tự chấm */
    static const Reply late[] = { LOGIN,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "208|x"}, {OP_EXAM_RESULT, "100|1|1|16"}, {OP_EXAM_RESULT, "100|0|1|17"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60|19\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "205|x"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60|18\n" QUESTION},
        {OP_EXAM_RESULT, "100|0|1|18"}, END,
    };
    s = run_script(SCRIPT(late), LOGIN_KEYS "5\ns\ny\n5\ns\ny\n5\n", "Server đã thu bài.", 0);
    CHECK(strstr(s, "thu bài trước khi bài nộp tới nơi") && strstr(s, "Server đã thu bài.\n"));
    const char *current = strstr(s, "Phòng 17 đã kết thúc. Bạn đúng 0/1 câu");
    CHECK(current && strstr(current, "Phòng 16 đã kết thúc. Bạn đúng 1/1 câu"));

    static const Reply finished[] = { LOGIN,
        SUBJECTS, {OP_PRACTICE_REQ, "209|Available|13"}, END,
        SUBJECTS, {OP_PRACTICE_REQ, "207|Exam in progress"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, END,
        {OP_SAVE_ANSWERS, "100|Saved"}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, {OP_EXAM_RESULT, "100|1|1|17"}, END,
    };
    s = run_script(SCRIPT(finished), LOGIN_KEYS "1\n0\n20\n3\n1\n0\n1\n0\n5\nA\ns\ny\n",
                   "Phòng 17 đã kết thúc. Bạn đúng 1/1 câu", 0);
    CHECK(strstr(s, "Chỉ có 13 câu") && strstr(s, "chờ phòng kết thúc"));
    CHECK(strstr(s, "Đã nộp bài.") && !strstr(s, "KẾT QUẢ: đúng"));
}

/* Kết quả phòng cũ tới muộn, ngay trước đề mới: vẫn phải làm được bài mới */
static void test_late_result_of_old_room(void){
    static const Reply script[] = { LOGIN,
        {OP_LIST_ROOMS, "100|0\n"}, END,
        {OP_JOIN_ROOM, "100|Joined room"}, {OP_EXAM_RESULT, "100|2|3|7"},
        {OP_EXAM_QUESTION, "100|1|60|9\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, END,
        {OP_START_EXAM, "100|x"}, {OP_EXAM_RESULT, "100|1|3|8"},
        {OP_EXAM_QUESTION, "100|1|60|10\n" QUESTION}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, END,
    };
    const char *s = run_fake(script, LOGIN_KEYS "4\n9\ns\ny\n5\ns\ny\n0\n", 0);
    CHECK(strstr(s, "Phòng 7 đã kết thúc. Bạn đúng 2/3 câu"));
    CHECK(strstr(s, "Phòng 8 đã kết thúc. Bạn đúng 1/3 câu"));
    const char *first = strstr(s, "Đã nộp bài.");
    CHECK(first && strstr(first + 1, "Đã nộp bài.") && !strstr(s, "HẾT GIỜ!"));

    /* Vào lại phòng 12. Điểm phòng 11 tới trong lúc lưu câu trả lời. */
    static const Reply resumed[] = { LOGIN,
        {OP_RESUME_EXAM, "100|1|25|12|B\n" QUESTION}, END,
        {OP_EXAM_RESULT, "100|1|1|11"}, {OP_SAVE_ANSWERS, "100|Saved"}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, END,
    };
    s = run_fake(resumed, LOGIN_KEYS "8\nA\ns\ny\n0\n", 0);
    CHECK(strstr(s, "Đã nộp bài.") && !strstr(s, "HẾT GIỜ!"));
    CHECK(strstr(s, "Phòng 11 đã kết thúc. Bạn đúng 1/1 câu"));
}

static void test_submit_prompt(void){
    static const Reply script[] = { LOGIN,
        SUBJECTS, {OP_PRACTICE_REQ, "100|2|120\n" QUESTION "2|tcp|Q2|a|b|c|d\n"}, END,
        {OP_PRACTICE_SUBMIT, "100|2|2|AB"}, END,
    };
    const char *s = run_fake(script, LOGIN_KEYS "1\n0\n2\n0\nn\nB\n1\nA\ny\n0\n", 0);
    CHECK(strstr(s, "Bạn còn 1 câu chưa làm, bỏ trống sẽ tính là sai:") && strstr(s, "Gõ số câu để quay lại làm"));
    CHECK(strstr(s, "Bạn đã làm hết 2/2 câu. Gõ y để nộp bài") && strstr(s, "KẾT QUẢ: đúng 2/2 câu"));
    CHECK(!strstr(s, "vẫn nộp bài"));

    /* Nộp khi còn câu trống: nêu đúng các câu đó, gõ số câu để quay lại làm rồi nộp sau */
    static const Reply blank[] = { LOGIN,
        SUBJECTS, {OP_PRACTICE_REQ, "100|3|180\n" QUESTION "2|tcp|Q2|a|b|c|d\n3|tcp|Q3|a|b|c|d\n"}, END,
        {OP_PRACTICE_SUBMIT, "100|2|3|ABC"}, END,
    };
    s = run_fake(blank, LOGIN_KEYS "1\n0\n3\n0\nn\nB\ns\n1\nA\ns\ny\n0\n", 0);
    const char *first = strstr(s, "Bạn còn 2 câu chưa làm, bỏ trống sẽ tính là sai:\n 1 3\n");
    CHECK(first && strstr(first, "Gõ y để vẫn nộp bài") && strstr(first, "Bạn còn 1 câu chưa làm"));
    CHECK(strstr(first, "KẾT QUẢ: đúng 2/3 câu"));
}

static void test_choose_subject(void){
    static const Reply script[] = { LOGIN,
        {OP_LIST_SUBJECTS, "999|x"}, END, SUBJECTS,
        {OP_LIST_SUBJECTS, "100|1\n1|Mạng|40\n"}, END, {OP_CREATE_ROOM, "209|Available|40"}, END,
    };
    const char *s = run_fake(script, LOGIN_KEYS "1\n1\n7\n8\n9\n2\nP\n1\n50\n60\n0\n", 0);
    CHECK(strstr(s, "0. Ngẫu nhiên tất cả các môn") && strstr(s, "2. Cơ sở dữ liệu, 30 câu"));
    CHECK(strstr(s, "Hãy nhập một số từ 0 đến 2.") && strstr(s, "Môn này chỉ có 40 câu"));
}

static void test_disconnects(void){
    static const struct { const char *keys; Reply replies[10]; } cases[] = {
        { "1\nalice\n1\n1\n",          {{OP_REGISTER, NULL}} },
        { LOGIN_KEYS,                  {{OP_LOGIN, NULL}} },
        { LOGIN_KEYS "1\n\n\n\n",      {LOGIN, SUBJECTS, {OP_PRACTICE_REQ, NULL}} },
        { LOGIN_KEYS "1\n0\n1\n\ns\ny\n", {LOGIN, SUBJECTS, {OP_PRACTICE_REQ, "100|1|60\n" QUESTION}, END, {1, NULL}} },
        { LOGIN_KEYS "1\n",            {LOGIN, {OP_LIST_SUBJECTS, NULL}} },
        { LOGIN_KEYS "2\nP\n",         {LOGIN, {OP_LIST_SUBJECTS, NULL}} },
        { LOGIN_KEYS "2\nP\n0\n3\n60\n",{LOGIN, SUBJECTS, {OP_CREATE_ROOM, NULL}} },
        { LOGIN_KEYS "3\n",            {LOGIN, {OP_LIST_ROOMS, NULL}} },
        { LOGIN_KEYS "4\n",            {LOGIN, {OP_LIST_ROOMS, NULL}} },
        { LOGIN_KEYS "4\n1\n",         {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END, {1, NULL}} },
        { LOGIN_KEYS "5\n",            {LOGIN, {OP_START_EXAM, "100|x"}, {1, NULL}} },
        { LOGIN_KEYS "5\n",            {LOGIN, {OP_START_EXAM, "100|x"},
                                        {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, {1, NULL}} },
        { LOGIN_KEYS "5\ns\ny\n",      {LOGIN, {OP_START_EXAM, "100|x"},
                                        {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, END, {1, NULL}} },
        { LOGIN_KEYS "5\nA\n",         {LOGIN, {OP_START_EXAM, "100|x"},
                                        {OP_EXAM_QUESTION, "100|1|60|17\n" QUESTION}, END, {1, NULL}} },
        { LOGIN_KEYS "6\n1\n",         {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END, {1, NULL}} },
        { LOGIN_KEYS "7\n",            {LOGIN, {OP_LOGOUT, NULL}} },
        { LOGIN_KEYS "8\n",            {LOGIN, {OP_RESUME_EXAM, NULL}} },
        { LOGIN_KEYS "9\n",            {LOGIN, {OP_LEAVE_ROOM, NULL}} },
        { LOGIN_KEYS "10\na\nb\nb\n",  {LOGIN, {OP_CHANGE_PASSWORD, NULL}} },
        { LOGIN_KEYS "4\n1\nq\n",      {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END,
                                        {OP_JOIN_ROOM, "100|x"}, END, {1, NULL}} },
        { LOGIN_KEYS "4\n1\n",         {LOGIN, {OP_LIST_ROOMS, "100|0\n"}, END,
                                        {OP_JOIN_ROOM, "100|x"}, {1, NULL}} },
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
    ExamResult result;
    CHECK(client_wait_exam_result(0, &result, 1200) == 0);
    CHECK(client_wait_exam_result(1, NULL, 0) == 0);

    CHECK(stop_server(server) == 0);
    CHECK(client_wait_exam(buf, sizeof(buf), -1) == -1);
    CHECK(client_wait_exam_result(1, NULL, 0) == -1);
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
    memset(answers, ANSWER_BLANK, (size_t)n);
    answers[n] = '\0';
    ExamOutcome outcome = exam_run(questions, n, duration, answers, should_stop, NULL);
    dup2(saved, STDIN_FILENO);
    close(saved);
    close(fds[0]);
    if(keep_open) close(fds[1]);
    return outcome;
}

static void test_exam_screen(void){
    char a[MAX_EXAM_QUESTIONS + 1];
    ExamQuestion q[2];
    int duration, room;
    CHECK(exam_parse_questions("100|2|90\n" QUESTION "2|udp|Q2|1|2|3|4\n", q, 2, &duration, a, NULL) == 2);
    CHECK_STR(a, "--");
    CHECK(duration == 90);
    CHECK_STR(q[0].topic, "tcp"); CHECK_STR(q[0].content, "Câu hỏi"); CHECK_STR(q[1].options[3], "4");
    const char *bad[] = {"", "100|1\n", "100|3|60\n" QUESTION, "100|0|60\n", "100|1|0\n", "100|1|60\n", "100|1|60\n1|a|b\n"};
    for(int i = 0; i < 7; i++) CHECK(exam_parse_questions(bad[i], q, 2, &duration, a, NULL) == -1);
    CHECK(exam_parse_questions("100|1|10\n" QUESTION, q, 2, &duration, a, &room) == -1);
    CHECK(exam_parse_questions("100|1|10|0\n" QUESTION, q, 2, &duration, a, &room) == -1);
    CHECK(exam_parse_questions("100|1|10|27\n" QUESTION, q, 2, &duration, a, &room) == 1);
    CHECK(room == 27 && a[0] == '-');
    CHECK(exam_parse_questions("100|1|10|28|C\n" QUESTION, q, 2, &duration, a, &room) == 1);
    CHECK(room == 28);
    CHECK_STR(a, "C");
    CHECK(exam_parse_questions("100|1|10|28|X\n" QUESTION, q, 2, &duration, a, &room) == -1);
    CHECK(exam_parse_questions("100|1|10|28|CC\n" QUESTION, q, 2, &duration, a, &room) == -1);

    CHECK(run_exam("a\nB\r\n c \ns\ny\n", 3, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "ABC");
    /* Sửa đáp án, nhảy câu, lùi / tiến, xóa, xem tổng quan, từ chối nộp rồi nộp */
    CHECK(run_exam("A\np\nD\n3\nC\n\n-\nn\np\nn\n1\np\nl\ns\nn\ns\nY\n", 3, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "D--");
    /* Làm xong câu cuối thì được hỏi nộp luôn, không cần gõ s */
    CHECK(run_exam("A\nB\ny\n", 2, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "AB");
    /* Xem lại, sửa rồi mới nộp; gõ thẳng số câu hoặc đáp án khi đang được hỏi cũng có tác dụng */
    CHECK(run_exam("A\nB\nn\nC\ny\ns\ny\n", 2, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "AC");
    CHECK(run_exam("A\nB\n1\nD\ns\ny\n", 2, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "DB");
    /* Còn câu bỏ trống thì chưa hỏi: y không nộp được */
    CHECK(run_exam("n\nB\ny\n", 2, 60, a, 0, NULL) == EXAM_EOF);
    CHECK_STR(a, "-B");
    CHECK(run_exam("n\nB\n1\nA\ny\n", 2, 60, a, 0, NULL) == EXAM_SUBMITTED);
    CHECK_STR(a, "AB");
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

    type(&owner, "x\n9\n1\na b\n1\nhang\n\n1\nhang\n123\n456\n2\nkhong hop le\n");
    type(&owner, "1\nhang\n123\n123\n2\nhang\nsai\n2\nhang\n123\n");
    wait_screen(&owner, "Xin chào, hang");
    type(&guest, "1\ntai\n1\n1\n2\ntai\n1\n");
    wait_screen(&guest, "Xin chào, tai");

    type(&owner, "1\n0\nabc\n99\n-1\n1\n2\n3\n\nA\nB\ns\ny\n");
    wait_screen(&owner, "[BỎ TRỐNG]");

    type(&owner, "2\na|b\n2\nPhòng\n0\n0\n0\n0\n2\nPhòng thi có cái tên rất dài để thử cắt cột\n1\n2\n30\n");
    wait_screen(&owner, "Mã phòng: 1.");
    type(&guest, "5\n4\n1\n");
    wait_screen(&guest, "Đang chờ chủ phòng");
    type(&owner, "3\n6\n1\n");
    wait_screen(&owner, "chưa kết thúc nên chưa xem được");
    type(&owner, "5\nA\nB\ns\ny\n");
    wait_screen(&guest, "Câu 1/2");
    wait_screen(&owner, "Đã nộp bài.");
    type(&guest, "C\nl\ns\ny\n");
    wait_screen(&guest, "Đã nộp bài.");
    CHECK(!strstr(read_file(guest.screen), "KẾT QUẢ: đúng"));
    type(&guest, "6\n1\n");
    wait_screen(&guest, "chưa kết thúc nên chưa xem được");
    wait_screen_for(&guest, "Phòng 1 đã kết thúc. Bạn đúng", 40);
    wait_screen(&owner, "Phòng 1 đã kết thúc. Bạn đúng");
    type(&guest, "6\n1\n7\n0\n");

    const char *s = client_end(&guest, 0);
    CHECK(strstr(s, "KẾT QUẢ PHÒNG 1") && strstr(s, "Thời điểm nộp") && strstr(s, "hang  "));
    CHECK(strstr(s, "Đã kết thúc") && strstr(s, "chưa ở phòng nào"));
    s = client_end(&owner, 0);
    CHECK(strstr(s, "Lựa chọn không hợp lệ") && strstr(s, "Tên đăng nhập không hợp lệ"));
    CHECK(strstr(s, "không khớp") && strstr(s, "Sai tên đăng nhập") && strstr(s, "Nhập sai quá 3 lần"));
    CHECK(strstr(s, "Chưa bắt đầu") && strstr(s, "KẾT QUẢ: đúng"));
    CHECK(stop_server(server) == 0);
}

static void test_leave_cancel_resume(void){
    int port = free_port();
    pid_t server = start_server(port, "90");
    Client owner = client_start(port), guest = client_start(port);
    type(&owner, "1\nchu\n1\n1\n2\nchu\n1\n");
    type(&guest, "1\nkhach\n1\n1\n2\nkhach\n1\n");
    wait_screen(&owner, "Xin chào, chu");
    wait_screen(&guest, "Xin chào, khach");

    type(&guest, "8\n9\n10\n\n2\n10\n1\n2\n3\n10\nsai\n2\n2\n10\n1\n2\n2\n");
    wait_screen(&guest, "Đã đổi mật khẩu.");

    type(&owner, "2\nPhòng hủy\n0\n2\n60\n");
    wait_screen(&owner, "Mã phòng: 2.");
    type(&guest, "4\n2\nabc\nQ\n");
    wait_screen(&guest, "Đã rời phòng");
    type(&guest, "4\n2\n");
    type(&owner, "3\n");
    for(int i = 0; i < 2; i++){                                         // Chờ khách vào lại
        usleep(500000);
        type(&owner, "3\n");
    }
    type(&owner, "9\n");
    wait_screen(&guest, "Chủ phòng đã hủy phòng");

    type(&owner, "2\nPhòng thi\n0\n2\n60\n");
    wait_screen(&owner, "Mã phòng: 3.");
    type(&guest, "4\n3\n");
    usleep(700000);
    type(&owner, "5\n");
    wait_screen(&guest, "Câu 1/2");
    type(&guest, "C\np\n-\nD\nl\n");
    wait_screen(&guest, "1[D]");
    kill(guest.pid, SIGKILL);
    CHECK(client_end(&guest, -1) != NULL);

    guest = client_start(port);
    type(&guest, "2\nkhach\n2\n");
    wait_screen(&guest, "Xin chào, khach");
    type(&guest, "9\n8\n");
    wait_screen(&guest, "Đã khôi phục 1/2 câu");
    wait_screen(&guest, "Câu 2/2");
    type(&guest, "l\nB\ns\ny\n");
    wait_screen(&guest, "1[D]");
    wait_screen(&guest, "Đã nộp bài.");
    type(&guest, "8\n0\n");
    CHECK(strstr(client_end(&guest, 0), "không rời hoặc hủy phòng được"));
    type(&owner, "s\ny\n0\n");
    CHECK(strstr(client_end(&owner, 0), "Đã hủy phòng."));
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
    CHECK(strstr(screen, "Mat khau") && !strstr(screen, "bimat"));
    CHECK(strstr(screen, TERM_GREEN) && strstr(screen, "Nhấn Enter") && strstr(screen, "\033[H\033[J"));
    CHECK(!strstr(screen, "\033[2J"));                  // ESC[2J làm terminal VS Code trôi lên
    close(master);
}

/* Terminal giả chạy song song: gõ phím vào master, đọc lại toàn bộ màn hình */
typedef struct { int master; pid_t pid; size_t len; char screen[1 << 18]; } Pty;

static void pty_expect(Pty *p, const char *keys, const char *text){
    size_t from = p->len;
    CHECK(write(p->master, keys, strlen(keys)) == (ssize_t)strlen(keys));
    for(int i = 0; i < 100; i++){
        struct pollfd fd = { .fd = p->master, .events = POLLIN };
        if(poll(&fd, 1, 100) > 0){
            ssize_t n = read(p->master, p->screen + p->len, sizeof(p->screen) - 1 - p->len);
            if(n > 0) p->len += (size_t)n;
            p->screen[p->len] = '\0';
        }
        if(strstr(p->screen + from, text)) return;
    }
    fprintf(stderr, "Không thấy \"%s\" trong:\n%s\n", text, p->screen + from);
    CHECK(!"thieu noi dung tren terminal");
}

static int pty_end(Pty *p){
    char rest[4096];
    while(read(p->master, rest, sizeof(rest)) > 0) {}
    int code = wait_exit(p->pid);
    close(p->master);
    return code;
}

static int g_pty_rows = 24, g_pty_cols = 80;

static int pty_start(Pty *p){
    struct winsize size = { .ws_row = (unsigned short)g_pty_rows, .ws_col = (unsigned short)g_pty_cols };
    memset(p, 0, sizeof(*p));
    p->pid = forkpty(&p->master, NULL, NULL, &size);
    if(p->pid == 0){
        setenv("TERM", "xterm", 1);
    }
    return p->pid == 0;
}

#define UP    "\033[A"
#define DOWN  "\033[B"
#define RIGHT "\033[C"
#define LEFT  "\033OD"

/* Mọi khung hình phải nằm gọn trong terminal và có dòng đang chọn, nếu không màn hình sẽ bị cuộn */
static void check_frames(char *screen, int rows, int cols){
    int frames = 0;
    for(char *f = strstr(screen, "\033[H"); f; frames++){
        char *next = strstr(f + 3, "\033[H"), *end = strstr(f, "\033[J");
        if(!end) break;
        int lines = 1, col = 0, selected = 0;
        for(char *c = f; c < end; c++){
            if(*c == '\033'){
                if(strncmp(c, TERM_REVERSE, strlen(TERM_REVERSE)) == 0) selected = 1;
                while(!isalpha((unsigned char)*c)) c++;
            }
            else if(*c == '\n'){ lines++; col = 0; }
            else if(*c != '\r' && ((unsigned char)*c & 0xC0) != 0x80) CHECK(++col <= cols);
        }
        /* Câu chưa trả lời thì không có dòng nào được tô */
        CHECK(lines <= rows && (selected || memmem(f, (size_t)(end - f), "Đã làm", strlen("Đã làm"))));
        f = next;
    }
    CHECK(frames > 5);
}

/* Hàng chứa text trong khung hình cuối cùng */
static int row_of(const char *screen, const char *text){
    const char *frame = screen, *next;
    while((next = strstr(frame + 1, "\033[H")) != NULL) frame = next;
    const char *at = strstr(frame, text);
    CHECK(at != NULL);
    int row = 0;
    for(; frame < at; frame++) row += *frame == '\n';
    return row;
}

static void test_small_terminal(void){
    static Pty p;
    static const int sizes[][2] = { {7, 40}, {10, 60}, {14, 30}, {24, 80} };
    for(int i = 0; i < 4; i++){
        g_pty_rows = sizes[i][0];
        g_pty_cols = sizes[i][1];
        if(pty_start(&p)){
            static ExamQuestion q[50];
            char answers[51];
            for(int k = 0; k < 50; k++){
                strcpy(q[k].topic, "Giao dịch và chỉ mục");
                strcpy(q[k].content, "Câu hỏi dài để phải ngắt thành nhiều dòng trên terminal hẹp?");
                for(int o = 0; o < 4; o++) strcpy(q[k].options[o], "Đáp án cũng khá dài để thử ngắt dòng");
            }
            strcpy(q[1].content, "Ngắn?");
            memset(answers, ANSWER_BLANK, 50);
            answers[50] = '\0';
            static const char *const items[] = {"1. Một", "2. Hai", "3. Ba", "4. Bốn", "5. Năm", "6. Sáu",
                "7. Bảy", "8. Tám", "9. Chín", "10. Mười", "0. Thoát"};
            if(term_pick("Menu thử", items, 11, NULL) != 9) exit(8);
            exit(exam_run(q, 50, 60, answers, NULL, NULL) == EXAM_SUBMITTED ? 0 : 9);
        }
        pty_expect(&p, "", " > 1. Một");
        pty_expect(&p, DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN, " > 0. Thoát");
        pty_expect(&p, "10", " > 10. Mười");
        pty_expect(&p, "\n", "Câu 1/50");
        /* Câu 2 có nội dung ngắn: đáp án vẫn phải nằm đúng hàng cũ khi terminal đủ chỗ */
        pty_expect(&p, "a", "● A.");
        pty_expect(&p, "c", "● C.");
        int before = row_of(p.screen, "● C.");
        pty_expect(&p, "\nc", "Câu 2/50     Đã làm 2/50");
        if(sizes[i][0] == 24) CHECK(row_of(p.screen, "● C.") == before);
        pty_expect(&p, "s", " > Làm tiếp");
        pty_expect(&p, UP, " > Nộp bài");
        check_frames(p.screen, sizes[i][0], sizes[i][1]);
        pty_expect(&p, "\n", "");
        CHECK(pty_end(&p) == 0);
    }
    g_pty_rows = 24;
    g_pty_cols = 80;
}

/* Nhập dòng bỏ qua mũi tên, xóa đúng chữ có dấu; nội dung dài xem được từng phần */
static void test_line_and_long_text(void){
    static Pty p;
    if(pty_start(&p)){
        char name[16], text[4096] = "";
        size_t len = 0;
        for(int i = 1; i <= 60; i++) text_append(text, sizeof(text), &len, "dòng %d.\n", i);
        term_session_begin();
        if(input_line("Tên: ", name, sizeof(name)) != 0 || strcmp(name, "phố") != 0) exit(3);
        if(input_line("Dài: ", name, sizeof(name)) != INPUT_TOO_LONG) exit(4);
        if(input_line("Hết: ", name, sizeof(name)) != INPUT_EOF) exit(5);
        term_show("Ngắn", "một dòng\n");
        term_show("Bảng dài", text);
        term_pause();                       // Đã nhấn Enter ở trang dài nên không hỏi lại
        printf("xong");
        term_pause();
        term_session_end();
        exit(0);
    }
    pty_expect(&p, "", "Tên: ");
    pty_expect(&p, "ph" UP DOWN "ốố\177", "");
    pty_expect(&p, "\n", "Dài: ");
    pty_expect(&p, "abcdefghijklmnopqrstu\n", "Hết: ");
    pty_expect(&p, "\004", "↑ ↓ xem thêm");
    CHECK(strstr(p.screen, "một dòng") && strstr(p.screen, "dòng 22.") && !strstr(p.screen, "dòng 23."));
    pty_expect(&p, DOWN, "dòng 23.");
    pty_expect(&p, UP, "dòng 1.");
    pty_expect(&p, "   ", "dòng 60.");
    pty_expect(&p, "\n", "Nhấn Enter");
    CHECK(strstr(p.screen, "xong"));
    pty_expect(&p, "\n", "");
    CHECK(pty_end(&p) == 0);
}

/* Phòng chờ trong terminal: bấm q là rời ngay, phím khác không có tác dụng */
static void test_wait_room_keys(int cols){
    static Pty p;
    g_pty_cols = cols;
    static const Reply replies[] = { LOGIN, {OP_LIST_ROOMS, "100\n3|tieng nhat|Hệ điều hành|hang1|1|WAITING"}, END,
        {OP_JOIN_ROOM, "100|Joined"}, END, {OP_LEAVE_ROOM, "100|Left"}, END };
    Script script = SCRIPT(replies);
    if(pty_start(&p)){
        char port_text[16];
        snprintf(port_text, sizeof(port_text), "%d", g_fake_port);
        char *argv[] = {"client_app", "127.0.0.1", port_text, NULL};
        exit(client_main(3, argv));
    }
    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, fake_server, &script) == 0);
    pty_expect(&p, "", "Gõ số hoặc ↑ ↓");
    pty_expect(&p, "2\n", "Tên đăng nhập: ");
    pty_expect(&p, "alice\n", "Mật khẩu: ");
    pty_expect(&p, "123\n", "Nhấn Enter");
    pty_expect(&p, "\n", " > 1. Luyện tập");
    pty_expect(&p, "4\n", "Mã phòng: ");
    /* Đủ rộng thì là bảng, hẹp thì xếp dọc; không hàng nào bị terminal bẻ đôi */
    CHECK(strstr(p.screen, cols >= 80 ? "3   tieng nhat  Hệ điều hành  hang1      1         Chưa bắt đầu"
                                      : "Mã: 3   Tên phòng: tieng nhat\r\n  Môn học: Hệ điều hành\r\n"
                                        "  Chủ phòng: hang1   Số người: 1\r\n  Trạng thái: Chưa bắt đầu\r\n"));
    pty_expect(&p, "1\n", "Gõ q để rời phòng");
    pty_expect(&p, "x" UP "q", "Đã rời phòng.");
    pty_expect(&p, "\n", " > 1. Luyện tập");
    pty_expect(&p, "\004", "");
    CHECK(pty_end(&p) == 0);
    pthread_join(tid, NULL);
}

/* Điểm phòng 7 tới sau khi đã nhận đề phòng 9. Vẫn làm, nộp được bài và
   thấy cả hai điểm trên menu mà không nhấn thêm Enter sau khi xác nhận. */
static void test_early_submit_terminal(void){
    static Pty p;
    g_pty_cols = 80;
    static const Reply replies[] = { LOGIN,
        {OP_LIST_ROOMS, "100|1\n9|Thi|Mạng|bob|2|WAITING\n"}, END,
        {OP_JOIN_ROOM, "100|Joined room"}, {OP_EXAM_QUESTION, "100|1|60|9\n" QUESTION}, END,
        {OP_EXAM_RESULT, "100|0|1|7"}, {OP_SAVE_ANSWERS, "100|Saved"}, END,
        {OP_SUBMIT_EXAM, "100|Submitted"}, {OP_EXAM_RESULT, "100|1|1|9"}, END,
    };
    Script script = SCRIPT(replies);
    if(pty_start(&p)){
        char port_text[16];
        snprintf(port_text, sizeof(port_text), "%d", g_fake_port);
        char *argv[] = {"client_app", "127.0.0.1", port_text, NULL};
        exit(client_main(3, argv));
    }
    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, fake_server, &script) == 0);
    pty_expect(&p, "", "Gõ số hoặc ↑ ↓");
    pty_expect(&p, "2\n", "Tên đăng nhập: ");
    pty_expect(&p, "alice\n", "Mật khẩu: ");
    pty_expect(&p, "123\n", "Nhấn Enter");
    pty_expect(&p, "\n", " > 1. Luyện tập");
    pty_expect(&p, "4\n", "Mã phòng: ");
    pty_expect(&p, "9\n", "Câu 1/1");
    pty_expect(&p, "a", "Đã làm 1/1");
    pty_expect(&p, "\n", " > Nộp bài");
    size_t submitted = p.len;
    pty_expect(&p, "\n", "Phòng 9 đã kết thúc. Bạn đúng 1/1 câu");
    CHECK(strstr(p.screen + submitted, "Đã nộp bài."));
    CHECK(strstr(p.screen + submitted, "Phòng 7 đã kết thúc. Bạn đúng 0/1 câu"));
    CHECK(!strstr(p.screen + submitted, "Nhấn Enter") && !strstr(p.screen, "HẾT GIỜ!"));
    pty_expect(&p, "\004", "");
    CHECK(pty_end(&p) == 0);
    pthread_join(tid, NULL);
}

static void test_arrow_keys(void){
    static Pty p;
    /* Luyện tập trọn vẹn chỉ bằng mũi tên và Enter */
    static const Reply replies[] = { LOGIN, SUBJECTS,
        {OP_PRACTICE_REQ, "100|3|180\n" QUESTION "2|tcp|Q2|a|b|c|d\n3|tcp|Q3|a|b|c|d\n"}, END,
        {OP_PRACTICE_SUBMIT, "100|3|3|BCA"}, END,
    };
    Script script = SCRIPT(replies);
    if(pty_start(&p)){
        char port_text[16];
        snprintf(port_text, sizeof(port_text), "%d", g_fake_port);
        char *argv[] = {"client_app", "127.0.0.1", port_text, NULL};
        exit(client_main(3, argv));
    }
    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, fake_server, &script) == 0);
    pty_expect(&p, "", "Gõ số hoặc ↑ ↓");
    pty_expect(&p, DOWN "\n", "Tên đăng nhập: ");
    pty_expect(&p, "alice\n", "Mật khẩu: ");
    pty_expect(&p, "123\n", "Nhấn Enter");
    pty_expect(&p, "\n", " > 1. Luyện tập");
    pty_expect(&p, UP, " > 0. Thoát");
    /* Số vừa gõ hiện ở đầu dòng hướng dẫn và con trỏ dừng ngay sau số */
    pty_expect(&p, "10", ";1H" "10\033[?25h");
    CHECK(strstr(p.screen, " > 10. Đổi mật khẩu"));
    const char *frame = strstr(p.screen, ";1H10\033[?25h");
    while(frame > p.screen && strncmp(frame, "\033[H", 3) != 0) frame--;
    CHECK(!strstr(frame, "Gõ số hoặc"));                // Gõ rồi thì chữ gợi ý biến mất
    pty_expect(&p, DOWN, "Gõ số hoặc ↑ ↓ để chọn, rồi Enter");
    pty_expect(&p, UP, ";1H\033[?25h");
    pty_expect(&p, "1", " > 1. Luyện tập");
    pty_expect(&p, "\n", " > 0. Ngẫu nhiên");
    pty_expect(&p, DOWN DOWN, " > 2. Cơ sở dữ liệu");
    pty_expect(&p, "\n", "Số câu hỏi: ");
    pty_expect(&p, "3\n", " > 0. Tất cả");
    pty_expect(&p, "2", " > 2. Trung bình");
    pty_expect(&p, "\n", "Đã làm 0/3");
    pty_expect(&p, "\033[<64;5;5M\033[<65;5;5Mx", "");       // Lăn chuột không được chọn đáp án
    /* Gõ chữ rồi Enter: chỉ trả lời câu 1, câu 2 vẫn trống */
    pty_expect(&p, "b", "● B. b");
    pty_expect(&p, "a", ";1H" "A\033[?25h");
    pty_expect(&p, "b", ";1H" "B\033[?25h");
    pty_expect(&p, "\n", "Câu 2/3     Đã làm 1/3");
    pty_expect(&p, "\n", "Câu 3/3     Đã làm 1/3");
    pty_expect(&p, "x\033[5~" DOWN, "● A. a");
    pty_expect(&p, "", "Câu 3/3     Đã làm 2/3");
    pty_expect(&p, "\n", "Bạn còn 1 câu chưa làm, bỏ trống sẽ tính là sai: 2");
    pty_expect(&p, "", " > Làm tiếp câu còn thiếu");
    pty_expect(&p, "\n", "Câu 2/3");
    pty_expect(&p, UP, "● D. d");
    pty_expect(&p, UP, "● C. c");
    pty_expect(&p, DOWN DOWN, "● A. a");
    pty_expect(&p, "2", "● B. b");
    pty_expect(&p, "\177", "Enter để nộp bài");
    CHECK(strstr(p.screen, "Câu 2/3     Đã làm 2/3"));
    pty_expect(&p, "c", "Đã làm 3/3");
    /* Làm bù xong thì tới thẳng phần nộp bài, không phải đi lại câu 3 đã làm */
    pty_expect(&p, "\n", "Bạn đã làm hết 3/3 câu.");
    /* ← → lùi và tới một câu, không đổi đáp án, dừng ở hai đầu */
    pty_expect(&p, LEFT, "Câu 2/3");
    pty_expect(&p, LEFT LEFT LEFT, "Câu 1/3     Đã làm 3/3");
    pty_expect(&p, RIGHT RIGHT RIGHT, "Câu 3/3     Đã làm 3/3");
    pty_expect(&p, LEFT, "Câu 2/3");
    pty_expect(&p, "s", " > Nộp bài");
    pty_expect(&p, DOWN "\n", "Câu 1/3");
    pty_expect(&p, "\n\n", "Câu 3/3");
    pty_expect(&p, "\n", " > Nộp bài");
    pty_expect(&p, "\n", "Nhấn Enter để tiếp tục");
    const char *pause = strstr(p.screen, "KẾT QUẢ: đúng 3/3 câu");
    CHECK(pause && strstr(strstr(pause, "Nhấn Enter"), "\033[?25l"));   // Ẩn con trỏ
    pty_expect(&p, "abc", "");
    CHECK(!strstr(p.screen, "abc"));                    // Gõ nhầm không hiện chữ
    pty_expect(&p, "\n", " > 1. Luyện tập");
    /* Cả phiên nằm trên một màn hình riêng: chỉ mở một lần, không đổi qua lại, không ESC[2J */
    char *opened = strstr(p.screen, "\033[?1049h");
    CHECK(opened && !strstr(opened + 1, "\033[?1049h") && !strstr(p.screen, "\033[?1049l"));
    CHECK(!strstr(p.screen, "\033[2J"));
    pty_expect(&p, "\004", "\033[?1049l");
    CHECK(pty_end(&p) == 0);
    pthread_join(tid, NULL);

    /* Hết giờ, server thu bài, mất bàn phím */
    static const struct { int seconds; int (*stop)(void); const char *keys; ExamOutcome expected; } ends[] = {
        {2, NULL, "", EXAM_TIME_UP}, {60, always_stop, "", EXAM_STOPPED}, {60, NULL, "\004", EXAM_EOF}
    };
    for(int i = 0; i < 3; i++){
        if(pty_start(&p)){
            static ExamQuestion q[2];
            char answers[] = "--";
            exit(exam_run(q, 2, ends[i].seconds, answers, ends[i].stop, NULL) == ends[i].expected ? 0 : 9);
        }
        if(ends[i].keys[0]) pty_expect(&p, "", "Câu 1/2");
        pty_expect(&p, ends[i].keys, "");
        CHECK(pty_end(&p) == 0);
    }

    /* Ctrl+C giữa lúc làm bài: terminal phải hiện lại chữ khi gõ */
    if(pty_start(&p)){
        static const char *const items[] = {"1. Một", "2. Hai"};
        exit(term_pick("Thử", items, 2, NULL));
    }
    struct termios mode;
    pty_expect(&p, "", "Gõ số hoặc");
    CHECK(tcgetattr(p.master, &mode) == 0 && !(mode.c_lflag & ECHO));
    CHECK(write(p.master, "\003", 1) == 1);
    CHECK(wait_exit(p.pid) == -1);
    CHECK(tcgetattr(p.master, &mode) == 0 && (mode.c_lflag & ECHO) && (mode.c_lflag & ICANON));
    close(p.master);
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
        open_fake_port();
        test_arguments();
        test_terminal();
        test_exam_screen();
        test_client_screens();
        test_invalid_input();
        test_bad_server_replies();
        test_late_result_of_old_room();
        test_submit_prompt();
        test_choose_subject();
        test_arrow_keys();
        test_line_and_long_text();
        test_wait_room_keys(40);
        test_wait_room_keys(80);
        test_early_submit_terminal();
        test_small_terminal();
        test_disconnects();
        close(g_listen_fd);
    }
    if(integration){
        test_full_flow();
        test_leave_cancel_resume();
        test_network();
    }
    remove_temp_dir(dir);
    TEST_PASS();
    return 0;
}
