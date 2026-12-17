/* Kiểm thử chịu tải: load_test [số client] [số phòng]
   Mọi client cùng lúc đi qua từng giai đoạn. Đạt khi không có lỗi, mọi phòng đủ kết quả
   và server vẫn phục vụ tốt. */
#include "room.h"
#include "test_util.h"
#include <pthread.h>
#include <sys/resource.h>

#define BURST_REQUESTS 50
#define QUESTIONS      50

enum { CONNECT, REGISTER, LOGIN, JOIN, EXAM, SUBMIT, RESULT, BURST, PHASES };
static const char *PHASE_NAMES[PHASES] = {
    "Ket noi", "Dang ky", "Dang nhap", "Vao phong", "Nhan de thi", "Nop bai", "Xem ket qua", "Gui don dap"
};

typedef struct {
    int index, errors;
    double ms[PHASES];
    double burst_ms[BURST_REQUESTS];
} LoadClient;

static int g_port, g_clients, g_rooms;
static int g_room_ids[MAX_ROOMS];
static double g_started[MAX_ROOMS];         // Lúc chủ phòng gửi lệnh bắt đầu
static double g_phase_begin[PHASES], g_phase_end[PHASES];
static pthread_barrier_t g_barrier;

static double now_ms(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

/* Mọi client chờ nhau rồi cùng bắt đầu một giai đoạn để dồn tải lên server */
static void begin_phase(int phase){
    if(pthread_barrier_wait(&g_barrier) == PTHREAD_BARRIER_SERIAL_THREAD){
        if(phase > 0) g_phase_end[phase - 1] = now_ms();
        if(phase < PHASES) g_phase_begin[phase] = now_ms();
    }
    pthread_barrier_wait(&g_barrier);
}

/* @return Phần phản hồi nếu đúng opcode và bắt đầu bằng prefix; NULL nếu lỗi */
static const char *receive(LoadClient *c, int fd, uint16_t opcode, const char *prefix){
    static __thread char buf[MAX_PAYLOAD_SIZE + 1];
    Header hdr;
    if(fd >= 0 && recv_msg(fd, &hdr, buf, sizeof(buf)) >= 0 &&
       hdr.opcode == opcode && STARTS_WITH(buf, prefix)) return buf;
    c->errors++;
    return NULL;
}

static const char *call(LoadClient *c, int fd, uint16_t opcode, const char *payload,
                        const char *prefix, double *ms){
    double begin = now_ms();
    send_msg(fd, opcode, payload, (uint32_t)strlen(payload));
    const char *text = receive(c, fd, opcode == OP_PING ? OP_PONG : opcode, prefix);
    *ms = now_ms() - begin;
    return text;
}

static void *client_thread(void *arg){
    LoadClient *c = arg;
    int room = c->index % g_rooms, is_owner = c->index < g_rooms;
    int members = g_clients / g_rooms + (room < g_clients % g_rooms);
    char text[64], expected[64];
    const char *reply_text;

    begin_phase(CONNECT);
    double begin = now_ms();
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons((uint16_t)g_port) };
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval timeout = { .tv_sec = 30 };
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) c->errors++;
    c->ms[CONNECT] = now_ms() - begin;

    snprintf(text, sizeof(text), "load_%d|matkhau", c->index);
    begin_phase(REGISTER);
    call(c, fd, OP_REGISTER, text, "100|", &c->ms[REGISTER]);
    begin_phase(LOGIN);
    call(c, fd, OP_LOGIN, text, "100|", &c->ms[LOGIN]);

    if(is_owner){                           // Chủ phòng tạo phòng trước khi mọi người vào
        double unused;
        snprintf(text, sizeof(text), "Phong %d|%d|600", room, QUESTIONS);
        reply_text = call(c, fd, OP_CREATE_ROOM, text, "100|", &unused);
        if(reply_text) g_room_ids[room] = atoi(strrchr(reply_text, '|') + 1);
    }
    begin_phase(JOIN);
    snprintf(text, sizeof(text), "%d", g_room_ids[room]);
    if(is_owner) call(c, fd, OP_PING, "", "PONG", &c->ms[JOIN]);
    else         call(c, fd, OP_JOIN_ROOM, text, "100|", &c->ms[JOIN]);

    begin_phase(EXAM);
    if(is_owner){
        g_started[room] = now_ms();
        send_msg(fd, OP_START_EXAM, "", 0);
        receive(c, fd, OP_START_EXAM, "100|");
    }
    snprintf(expected, sizeof(expected), "100|%d|600\n", QUESTIONS);
    receive(c, fd, OP_EXAM_QUESTION, expected);
    c->ms[EXAM] = now_ms() - g_started[room];

    char answers[QUESTIONS + 1];
    for(int i = 0; i < QUESTIONS; i++) answers[i] = (char)('A' + (c->index + i) % 4);
    answers[QUESTIONS] = '\0';
    begin_phase(SUBMIT);
    call(c, fd, OP_SUBMIT_EXAM, answers, "100|", &c->ms[SUBMIT]);

    begin_phase(RESULT);
    snprintf(expected, sizeof(expected), "100|%d\n", members);
    call(c, fd, OP_VIEW_RESULT, text, expected, &c->ms[RESULT]);

    begin_phase(BURST);
    for(int i = 0; i < BURST_REQUESTS; i++)
        if(i % 5 == 0) call(c, fd, OP_PRACTICE_REQ, "10|all", "100|10|", &c->burst_ms[i]);
        else           call(c, fd, OP_PING, "", "PONG", &c->burst_ms[i]);
    begin_phase(PHASES);
    close(fd);
    return NULL;
}

static int compare(const void *a, const void *b){
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void print_phase(int phase, double *samples, int n){
    qsort(samples, (size_t)n, sizeof(*samples), compare);
    double sum = 0;
    for(int i = 0; i < n; i++) sum += samples[i];
    double seconds = (g_phase_end[phase] - g_phase_begin[phase]) / 1000;
    printf("  %-13s %9d %9.1f %9.1f %9.1f %9.1f %12.0f\n", PHASE_NAMES[phase], n, sum / n,
           samples[n / 2], samples[n * 95 / 100], samples[n - 1], n / seconds);
}

int main(int argc, char *argv[]){
    if(argc != 3 || !parse_int(argv[2], 1, MAX_ROOMS, &g_rooms) ||
       !parse_int(argv[1], g_rooms, MAX_CLIENTS - 1, &g_clients) ||
       (g_clients + g_rooms - 1) / g_rooms > MAX_ROOM_MEMBERS){
        fprintf(stderr, "Cach dung: %s <so client 1-%d> <so phong 1-%d> (moi phong toi da %d nguoi)\n",
                argv[0], MAX_CLIENTS - 1, MAX_ROOMS, MAX_ROOM_MEMBERS);
        return 2;
    }
    struct rlimit limit;                    // Mỗi client cần một socket
    getrlimit(RLIMIT_NOFILE, &limit);
    limit.rlim_cur = limit.rlim_max;
    setrlimit(RLIMIT_NOFILE, &limit);
    signal(SIGPIPE, SIG_IGN);

    char server_path[PATH_MAX], dir[32], port_text[16];
    CHECK(realpath("server_app", server_path) != NULL);
    enter_temp_dir(dir);
    g_port = free_port();
    snprintf(port_text, sizeof(port_text), "%d", g_port);
    pid_t server = fork();
    if(server == 0){
        if(!freopen("/dev/null", "w", stdout)) _exit(1);
        execl(server_path, "server_app", port_text, (char *)NULL);
        _exit(1);
    }
    close(connect_to(g_port));

    LoadClient *clients = calloc((size_t)g_clients, sizeof(*clients));
    pthread_t *tids = calloc((size_t)g_clients, sizeof(*tids));
    double *samples = malloc(sizeof(double) * (size_t)g_clients * BURST_REQUESTS);
    pthread_barrier_init(&g_barrier, NULL, (unsigned)g_clients);
    for(int i = 0; i < g_clients; i++){
        clients[i].index = i;
        CHECK(pthread_create(&tids[i], NULL, client_thread, &clients[i]) == 0);
    }
    int errors = 0;
    for(int i = 0; i < g_clients; i++){
        pthread_join(tids[i], NULL);
        errors += clients[i].errors;
    }

    printf("LOAD TEST: %d client dong thoi, %d phong, de %d cau (do tre tinh bang ms)\n",
           g_clients, g_rooms, QUESTIONS);
    printf("  %-13s %9s %9s %9s %9s %9s %12s\n", "Giai doan", "yeu cau", "TB", "p50", "p95", "max", "yeu cau/giay");
    for(int phase = 0; phase < BURST; phase++){
        for(int i = 0; i < g_clients; i++) samples[i] = clients[i].ms[phase];
        print_phase(phase, samples, g_clients);
    }
    for(int i = 0; i < g_clients; i++)
        memcpy(samples + i * BURST_REQUESTS, clients[i].burst_ms, sizeof(clients[i].burst_ms));
    print_phase(BURST, samples, g_clients * BURST_REQUESTS);

    int alive = waitpid(server, NULL, WNOHANG) == 0;
    int clean_exit = alive && stop_server(server) == 0;
    printf("  Loi: %d | Server con chay sau tai: %s | Tat binh thuong: %s\n",
           errors, alive ? "co" : "KHONG", clean_exit ? "co" : "KHONG");
    remove_temp_dir(dir);
    free(clients);
    free(tids);
    free(samples);
    int passed = errors == 0 && clean_exit;
    printf("%s\n", passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}
