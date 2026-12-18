#include "client_net.h"
#include "message.h"
#include "text.h"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef PING_INTERVAL_MS
#define PING_INTERVAL_MS 20000
#endif

#define REQUEST_TIMEOUT_MS 15000
#define MAX_PENDING_RESULTS 16

typedef struct {
    int  ready;
    char text[MAX_PAYLOAD_SIZE + 1];
} Inbox;

static int g_sockfd = -1;
static pthread_t g_recv_tid, g_ping_tid;

static pthread_mutex_t g_request_lock = PTHREAD_MUTEX_INITIALIZER; // Mỗi lúc một yêu cầu
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_changed = PTHREAD_COND_INITIALIZER;
static int      g_connected;
static uint16_t g_expected_opcode;      // Phản hồi đang chờ; 0 nếu không chờ
static Inbox    g_response, g_exam, g_cancelled;
static ExamResult g_results[MAX_PENDING_RESULTS];
static int g_result_count;

static struct timespec deadline_after(int ms){
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    long nsec = t.tv_nsec + (long)(ms % 1000) * 1000000L;
    t.tv_sec += ms / 1000 + nsec / 1000000000L;
    t.tv_nsec = nsec % 1000000000L;
    return t;
}

/* Chờ đến khi box có tin rồi chép ra out (gọi khi đang giữ g_lock).
   timeout_ms < 0: chờ không giới hạn. @return 1 có tin; 0 hết giờ; -1 mất kết nối. */
static int wait_inbox(Inbox *box, char *out, size_t cap, int timeout_ms){
    struct timespec deadline = deadline_after(timeout_ms < 0 ? 0 : timeout_ms);
    int rc = 0;
    while(!box->ready && g_connected && timeout_ms != 0 && rc != ETIMEDOUT){
        if(timeout_ms < 0) pthread_cond_wait(&g_changed, &g_lock);
        else               rc = pthread_cond_timedwait(&g_changed, &g_lock, &deadline);
    }
    if(!box->ready) return g_connected ? 0 : -1;
    snprintf(out, cap, "%s", box->text);
    box->ready = 0;
    return 1;
}

/* Giữ g_lock khi thêm hoặc lấy điểm. Đề thi và điểm có thể đến từ hai luồng server khác nhau. */
static void remove_result(int index){
    g_result_count--;
    memmove(&g_results[index], &g_results[index + 1],
            (size_t)(g_result_count - index) * sizeof(g_results[0]));
}

static void queue_result(char *payload){
    ExamResult result;
    char *fields[4];
    if(!split_fields(payload, fields, 4) || strcmp(fields[0], "100") != 0 ||
       !parse_int(fields[2], 1, MAX_EXAM_QUESTIONS, &result.total) ||
       !parse_int(fields[1], 0, result.total, &result.score) ||
       !parse_int(fields[3], 1, INT_MAX, &result.room_id)) return;

    if(g_result_count == MAX_PENDING_RESULTS) remove_result(0);
    g_results[g_result_count++] = result;
    pthread_cond_broadcast(&g_changed);
}

static void *recv_thread(void *arg){
    (void)arg;
    static char buf[MAX_PAYLOAD_SIZE + 1];
    Header hdr;
    while(recv_msg(g_sockfd, &hdr, buf, sizeof(buf)) >= 0){
        pthread_mutex_lock(&g_lock);
        Inbox *box = NULL;
        if(hdr.opcode == OP_EXAM_QUESTION) box = &g_exam;
        else if(hdr.opcode == OP_EXAM_RESULT) queue_result(buf);
        else if(hdr.opcode == OP_ROOM_CANCELLED) box = &g_cancelled;
        else if(g_expected_opcode != 0 &&
                (hdr.opcode == g_expected_opcode || hdr.opcode == OP_ERROR)){
            box = &g_response;
            g_expected_opcode = 0;
        }
        if(box){
            strcpy(box->text, buf);
            box->ready = 1;
            // broadcast, không dùng signal: nhiều luồng cùng chờ trên một biến điều kiện
            pthread_cond_broadcast(&g_changed);
        }
        pthread_mutex_unlock(&g_lock);
    }
    pthread_mutex_lock(&g_lock);
    g_connected = 0;
    pthread_cond_broadcast(&g_changed);
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void *ping_thread(void *arg){
    (void)arg;
    char resp[16];
    for(;;){
        struct timespec deadline = deadline_after(PING_INTERVAL_MS);
        pthread_mutex_lock(&g_lock);
        while(g_connected &&
              pthread_cond_timedwait(&g_changed, &g_lock, &deadline) != ETIMEDOUT) {}
        int connected = g_connected;
        pthread_mutex_unlock(&g_lock);
        if(!connected || client_request(OP_PING, "", resp, sizeof(resp)) < 0) return NULL;
    }
}

int client_connect(const char *host, int port){
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if(inet_pton(AF_INET, host, &addr.sin_addr) != 1) return -1;

    g_sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if(g_sockfd < 0) return -1;
    if(connect(g_sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0){
        close(g_sockfd);
        return -1;
    }
    g_connected = 1;
    g_expected_opcode = 0;
    g_response.ready = g_exam.ready = g_cancelled.ready = g_result_count = 0;
    if(pthread_create(&g_recv_tid, NULL, recv_thread, NULL) != 0 ||
       pthread_create(&g_ping_tid, NULL, ping_thread, NULL) != 0){
        fprintf(stderr, "Không tạo được luồng nền.\n");
        exit(EXIT_FAILURE);
    }
    return 0;
}

void client_disconnect(void){
    shutdown(g_sockfd, SHUT_RDWR);
    pthread_join(g_recv_tid, NULL);
    pthread_join(g_ping_tid, NULL);
    close(g_sockfd);
}

int client_request(uint16_t opcode, const char *payload, char *resp, size_t cap){
    pthread_mutex_lock(&g_request_lock);
    pthread_mutex_lock(&g_lock);
    // Kết quả phòng cũ có thể vừa tới khi người dùng đang nhập mã phòng mới.
    if(opcode == OP_JOIN_ROOM || opcode == OP_START_EXAM || opcode == OP_RESUME_EXAM)
        g_exam.ready = g_cancelled.ready = 0;
    g_response.ready = 0;
    g_expected_opcode = opcode == OP_PING ? OP_PONG : opcode;
    int rc = -1;
    if(g_connected && send_msg(g_sockfd, opcode, payload, (uint32_t)strlen(payload)) > 0)
        rc = wait_inbox(&g_response, resp, cap, REQUEST_TIMEOUT_MS);
    if(rc != 1){
        // Phản hồi muộn không được phép khớp với yêu cầu tiếp theo.
        g_connected = 0;
        shutdown(g_sockfd, SHUT_RDWR);
        pthread_cond_broadcast(&g_changed);
    }
    if(opcode == OP_LOGOUT && rc == 1)
        g_exam.ready = g_cancelled.ready = g_result_count = 0;
    pthread_mutex_unlock(&g_lock);
    pthread_mutex_unlock(&g_request_lock);
    return rc == 1 ? atoi(resp) : -1;
}

int client_wait_exam(char *payload, size_t cap, int timeout_ms){
    pthread_mutex_lock(&g_lock);
    int rc = wait_inbox(&g_exam, payload, cap, timeout_ms);
    pthread_mutex_unlock(&g_lock);
    return rc;
}

int client_room_cancelled(void){
    pthread_mutex_lock(&g_lock);
    int cancelled = g_cancelled.ready;
    pthread_mutex_unlock(&g_lock);
    return cancelled;
}

int client_wait_exam_result(int room_id, ExamResult *out, int timeout_ms){
    struct timespec deadline = deadline_after(timeout_ms);
    pthread_mutex_lock(&g_lock);
    for(;;){
        for(int i = 0; i < g_result_count; i++){
            if(room_id && g_results[i].room_id != room_id) continue;
            if(out){
                *out = g_results[i];
                remove_result(i);
            }
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
        if(!g_connected || timeout_ms <= 0){
            int rc = g_connected ? 0 : -1;
            pthread_mutex_unlock(&g_lock);
            return rc;
        }
        if(pthread_cond_timedwait(&g_changed, &g_lock, &deadline) != 0) timeout_ms = 0;
    }
}
