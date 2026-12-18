#include "room.h"
#include "test_util.h"
#include <pthread.h>
#include <stdatomic.h>
#include <sys/resource.h>

#define BURST_REQUESTS 50
#define QUESTIONS      50
#define MAX_RESULT_DELAY_MS 5000        // Client thật chỉ chờ điểm 5 giây sau khi hết giờ

enum { CONNECT, REGISTER, LOGIN, CREATE, JOIN, EXAM, SAVE, SUBMIT, WAIT_END, RESULT, BURST, PHASES };
static const char *PHASE_NAMES[PHASES] = {
    "Ket noi", "Dang ky", "Dang nhap", "Tao phong", "Vao phong", "Nhan de thi", "Luu nhap", "Nop bai",
    "Cho het gio", "Xem ket qua", "Gui don dap"
};

typedef struct {
    int index, errors;
    double ms[PHASES];
    double burst_ms[BURST_REQUESTS];
} LoadClient;

static int g_port, g_clients, g_rooms;
static int g_room_ids[MAX_ROOMS];
static _Atomic double g_started[MAX_ROOMS];
static double g_phase_begin[PHASES], g_phase_end[PHASES];
static pthread_barrier_t g_barrier;

/* Một nửa nộp sớm, một nửa chỉ lưu nháp để server phải tự thu bài khi hết giờ */
static int submits_early(int index){
    return index / g_rooms % 2 == 0;
}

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
    const char *text = NULL;
    if(send_msg(fd, opcode, payload, (uint32_t)strlen(payload)) < 0) c->errors++;
    else text = receive(c, fd, opcode == OP_PING ? OP_PONG : opcode, prefix);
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
    struct timeval timeout = { .tv_sec = MIN_EXAM_SECONDS + 15 };
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) c->errors++;
    c->ms[CONNECT] = now_ms() - begin;

    snprintf(text, sizeof(text), "load_%d|matkhau", c->index);
    begin_phase(REGISTER);
    call(c, fd, OP_REGISTER, text, "100|", &c->ms[REGISTER]);
    begin_phase(LOGIN);
    call(c, fd, OP_LOGIN, text, "100|", &c->ms[LOGIN]);

    begin_phase(CREATE);
    if(is_owner){
        snprintf(text, sizeof(text), "Phong %d|%d|%d", room, QUESTIONS, MIN_EXAM_SECONDS);
        reply_text = call(c, fd, OP_CREATE_ROOM, text, "100|Room created|", &c->ms[CREATE]);
        if(reply_text && !parse_int(strrchr(reply_text, '|') + 1, 1, INT_MAX, &g_room_ids[room]))
            c->errors++;
    }
    begin_phase(JOIN);
    snprintf(text, sizeof(text), "%d", g_room_ids[room]);
    if(!is_owner) call(c, fd, OP_JOIN_ROOM, text, "100|Joined room", &c->ms[JOIN]);

    begin_phase(EXAM);
    if(is_owner){
        g_started[room] = now_ms();
        send_msg(fd, OP_START_EXAM, "", 0);
        receive(c, fd, OP_START_EXAM, "100|");
    }
    snprintf(expected, sizeof(expected), "100|%d|%d|%d\n", QUESTIONS, MIN_EXAM_SECONDS, g_room_ids[room]);
    receive(c, fd, OP_EXAM_QUESTION, expected);
    c->ms[EXAM] = now_ms() - g_started[room];

    char answers[QUESTIONS + 1];
    for(int i = 0; i < QUESTIONS; i++) answers[i] = (char)('A' + (c->index + i) % 4);
    answers[QUESTIONS] = '\0';
    begin_phase(SAVE);
    call(c, fd, OP_SAVE_ANSWERS, answers, "100|Saved", &c->ms[SAVE]);
    begin_phase(SUBMIT);
    if(submits_early(c->index))
        call(c, fd, OP_SUBMIT_EXAM, answers, "100|Submitted", &c->ms[SUBMIT]);

    // Chờ hết giờ thật, không tính thời gian thi vào độ trễ của lệnh nộp bài.
    begin_phase(WAIT_END);
    int score = -1, total, id;
    reply_text = receive(c, fd, OP_EXAM_RESULT, "100|");
    if(reply_text && (sscanf(reply_text, "100|%d|%d|%d", &score, &total, &id) != 3 ||
                      id != g_room_ids[room] || total != QUESTIONS || score < 0 || score > total ||
                      now_ms() - g_started[room] < (MIN_EXAM_SECONDS - 1) * 1000))
        c->errors++;
    // Server tính hạn nộp theo giây tròn nên có thể sớm hơn mốc này dưới 1 giây.
    double delay = now_ms() - g_started[room] - MIN_EXAM_SECONDS * 1000;
    c->ms[WAIT_END] = delay > 0 ? delay : 0;
    if(delay > MAX_RESULT_DELAY_MS) c->errors++;

    begin_phase(RESULT);
    snprintf(expected, sizeof(expected), "100|%d\n", members);
    reply_text = call(c, fd, OP_VIEW_RESULT, text, expected, &c->ms[RESULT]);
    snprintf(expected, sizeof(expected), "\nload_%d|%d|%d|", c->index, score, QUESTIONS);
    if(reply_text && !strstr(reply_text, expected)) c->errors++;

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
           samples[(n - 1) / 2], samples[(n * 95 - 1) / 100], samples[n - 1], n / seconds);
}

int main(int argc, char *argv[]){
    if(argc != 3 || !parse_int(argv[2], 1, MAX_ROOMS, &g_rooms) ||
       !parse_int(argv[1], g_rooms, MAX_CLIENTS - 1, &g_clients) ||
       (g_clients + g_rooms - 1) / g_rooms > MAX_ROOM_MEMBERS){
        fprintf(stderr, "Cach dung: %s <so client 1-%d> <so phong 1-%d> (moi phong toi da %d nguoi)\n",
                argv[0], MAX_CLIENTS - 1, MAX_ROOMS, MAX_ROOM_MEMBERS);
        return 2;
    }
    struct rlimit limit;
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
    CHECK(server >= 0);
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
        if(phase == WAIT_END) continue;
        int n = 0;
        for(int i = 0; i < g_clients; i++){
            if((phase == JOIN && i < g_rooms) || (phase == CREATE && i >= g_rooms) ||
               (phase == SUBMIT && !submits_early(i))) continue;
            samples[n++] = clients[i].ms[phase];
        }
        if(n > 0) print_phase(phase, samples, n);
    }
    for(int i = 0; i < g_clients; i++)
        memcpy(samples + i * BURST_REQUESTS, clients[i].burst_ms, sizeof(clients[i].burst_ms));
    print_phase(BURST, samples, g_clients * BURST_REQUESTS);

    int collected = 0;
    double latest = 0;
    for(int i = 0; i < g_clients; i++){
        collected += !submits_early(i);
        if(clients[i].ms[WAIT_END] > latest) latest = clients[i].ms[WAIT_END];
    }
    printf("  Server tu thu %d bai khi het gio, nguoi cuoi nhan diem sau han %.0f ms (cho phep %d ms)\n",
           collected, latest, MAX_RESULT_DELAY_MS);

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
