#include "db/db.h"
#include "db/db_query.h"
#include "handlers.h"
#include "logger.h"
#include "message.h"
#include "room.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define DEFAULT_IDLE_TIMEOUT_SEC 90     // Client gửi PING mỗi 20 giây
#define SEND_TIMEOUT_SEC         5      // Client không nhận dữ liệu không làm nghẽn server

static atomic_int g_stop;

static void on_stop_signal(int signo){
    (void)signo;
    g_stop = 1;
}

static void *client_thread(void *arg){
    int connfd = (int)(intptr_t)arg;
    pthread_detach(pthread_self());

    ClientSession *session = session_alloc(connfd);
    if(!session){
        close(connfd);
        return NULL;
    }
    Header hdr;
    char payload[MAX_REQUEST_SIZE + 1];
    errno = 0;
    while(recv_msg(connfd, &hdr, payload, sizeof(payload)) >= 0){
        handle_request(session, hdr.opcode, payload);
        errno = 0;
    }
    if(errno == EAGAIN || errno == EWOULDBLOCK)
        log_event("CLIENT_TIMEOUT", -1, session->username, NULL);

    // Phiên đã bị thay thì không được đụng tới phòng của phiên mới
    if(session->is_authenticated) room_leave(session);
    session_free(session);          // Gỡ khỏi bảng trước khi đóng để không ai gửi nhầm socket
    close(connfd);
    return NULL;
}

static void *timer_thread(void *arg){
    (void)arg;
    while(!g_stop){
        sleep(1);
        handle_timer_tick(time(NULL));
    }
    return NULL;
}

static void log_startup_count(const char *event, int count){
    if(count == 0) return;
    char detail[32];
    snprintf(detail, sizeof(detail), "count=%d", count);
    log_event(event, -1, NULL, detail);
}

static int open_listen_socket(int port){
    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if(listenfd < 0) return -1;
    int on = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if(bind(listenfd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
       listen(listenfd, SOMAXCONN) < 0){
        perror("[SERVER] bind/listen");
        close(listenfd);
        return -1;
    }
    return listenfd;
}

static void accept_loop(int listenfd, int idle_timeout_sec){
    struct timeval recv_timeout = { .tv_sec = idle_timeout_sec };
    struct timeval send_timeout = { .tv_sec = SEND_TIMEOUT_SEC };
    struct pollfd pfd = { .fd = listenfd, .events = POLLIN };
    while(!g_stop){
        if(poll(&pfd, 1, 500) <= 0) continue;       // Thức dậy để kiểm tra g_stop
        int connfd = accept(listenfd, NULL, NULL);
        if(connfd < 0) continue;
        setsockopt(connfd, SOL_SOCKET, SO_RCVTIMEO, &recv_timeout, sizeof(recv_timeout));
        setsockopt(connfd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof(send_timeout));

        pthread_t tid;
        if(pthread_create(&tid, NULL, client_thread, (void *)(intptr_t)connfd) != 0)
            close(connfd);
    }
}

int main(int argc, char *argv[]){
    int port = DEFAULT_PORT, idle_timeout_sec = DEFAULT_IDLE_TIMEOUT_SEC;
    if(argc > 3 || (argc > 1 && !parse_int(argv[1], 1, 65535, &port)) ||
       (argc > 2 && !parse_int(argv[2], 1, 86400, &idle_timeout_sec))){
        fprintf(stderr, "Cach dung: %s [port [idle_timeout_seconds]]\n", argv[0]);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_stop_signal);
    signal(SIGTERM, on_stop_signal);

    if(db_connect(DB_DEFAULT_PATH) != 0 || db_exec_file(DB_SCHEMA_PATH) != 0 ||
       db_upgrade() != 0 || db_exec_file(DB_SEED_PATH) != 0){
        fprintf(stderr, "[SERVER] Khong mo duoc CSDL. Hay chay tu thu muc goc cua du an.\n");
        db_disconnect();
        return 1;
    }
    int listenfd = open_listen_socket(port);
    if(listenfd < 0){
        db_disconnect();
        return 1;
    }
    logger_init(LOG_DEFAULT_PATH);
    // Chỉ làm khi đã giữ được cổng, để không đóng phòng của server khác đang chạy
    log_startup_count("INTERRUPTED_ROOMS", db_finish_interrupted_rooms());
    log_startup_count("RESTORED_ROOMS", room_restore_waiting());
    printf("[SERVER] Dang lang nghe cong %d (Ctrl+C de dung)\n", port);
    fflush(stdout);

    pthread_t timer_tid;
    int timer_started = pthread_create(&timer_tid, NULL, timer_thread, NULL) == 0;
    if(timer_started) accept_loop(listenfd, idle_timeout_sec);

    close(listenfd);
    if(timer_started) pthread_join(timer_tid, NULL);
    session_shutdown_all();
    session_wait_all_closed();
    log_event("SERVER_SHUTDOWN", -1, NULL, NULL);
    logger_close();
    db_disconnect();
    return 0;
}
