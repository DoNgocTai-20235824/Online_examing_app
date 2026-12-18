#include "session.h"
#include "message.h"
#include "status.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static ClientSession *g_sessions[MAX_CLIENTS];
static int g_session_count;
static int g_shutting_down;
static pthread_mutex_t g_table_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_table_changed = PTHREAD_COND_INITIALIZER;

ClientSession *session_alloc(int sockfd){
    ClientSession *session = calloc(1, sizeof(*session));
    if(!session) return NULL;
    session->sockfd = sockfd;
    session->user_id = -1;
    session->current_room_id = -1;
    session->handler_tid = pthread_self();
    pthread_mutex_init(&session->send_lock, NULL);

    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if(getpeername(sockfd, (struct sockaddr *)&addr, &len) == 0 && addr.sin_family == AF_INET)
        inet_ntop(AF_INET, &addr.sin_addr, session->ip, sizeof(session->ip));

    pthread_mutex_lock(&g_table_lock);
    for(int i = 0; i < MAX_CLIENTS && !g_shutting_down; i++){
        if(!g_sessions[i]){
            g_sessions[i] = session;
            g_session_count++;
            pthread_mutex_unlock(&g_table_lock);
            return session;
        }
    }
    pthread_mutex_unlock(&g_table_lock);

    pthread_mutex_destroy(&session->send_lock);
    free(session);
    return NULL;
}

void session_free(ClientSession *session){
    pthread_mutex_lock(&g_table_lock);
    while(session->send_refs > 0)           // Luồng khác đang gửi: chưa được giải phóng
        pthread_cond_wait(&g_table_changed, &g_table_lock);
    for(int i = 0; i < MAX_CLIENTS; i++)
        if(g_sessions[i] == session) g_sessions[i] = NULL;
    g_session_count--;
    pthread_cond_broadcast(&g_table_changed);
    pthread_mutex_unlock(&g_table_lock);

    pthread_mutex_destroy(&session->send_lock);
    free(session);
}

ssize_t reply(ClientSession *session, uint16_t opcode, const char *text){
    // Ghi nhận mã kết quả để log; tin do luồng khác đẩy tới thì không tính
    if(pthread_equal(pthread_self(), session->handler_tid))
        session->last_status = isdigit((unsigned char)text[0]) ? atoi(text) : ST_OK;

    pthread_mutex_lock(&session->send_lock);
    ssize_t sent = send_msg(session->sockfd, opcode, text, (uint32_t)strlen(text));
    if(sent < 0) shutdown(session->sockfd, SHUT_RDWR);  // Có thể đã gửi dở: bỏ kết nối
    pthread_mutex_unlock(&session->send_lock);
    return sent;
}

ssize_t reply_status(ClientSession *session, uint16_t opcode, int code, const char *text){
    char buf[160];
    snprintf(buf, sizeof(buf), "%d|%s", code, text);
    return reply(session, opcode, buf);
}

/* Gọi khi đang giữ g_table_lock */
static ClientSession *find_logged_in(const char *username){
    for(int i = 0; i < MAX_CLIENTS; i++){
        ClientSession *s = g_sessions[i];
        if(s && s->is_authenticated && strcmp(s->username, username) == 0) return s;
    }
    return NULL;
}

ssize_t session_reply_by_username(const char *username, uint16_t opcode, const char *text){
    pthread_mutex_lock(&g_table_lock);
    ClientSession *target = find_logged_in(username);
    if(target) target->send_refs++;
    pthread_mutex_unlock(&g_table_lock);
    if(!target) return -1;

    ssize_t sent = reply(target, opcode, text);

    pthread_mutex_lock(&g_table_lock);
    target->send_refs--;
    pthread_cond_broadcast(&g_table_changed);
    pthread_mutex_unlock(&g_table_lock);
    return sent;
}

int session_login(ClientSession *session, int user_id, const char *username){
    // Thay phiên trong cùng một lần khóa để hai nơi không cùng đăng nhập được
    pthread_mutex_lock(&g_table_lock);
    ClientSession *old = find_logged_in(username);
    if(old){
        old->is_authenticated = 0;
        shutdown(old->sockfd, SHUT_RDWR);   // Luồng cũ thoát khỏi recv rồi tự đóng socket
    }
    session->user_id = user_id;
    snprintf(session->username, sizeof(session->username), "%s", username);
    session->is_authenticated = 1;
    pthread_mutex_unlock(&g_table_lock);
    return old != NULL;
}

void session_logout(ClientSession *session){
    pthread_mutex_lock(&g_table_lock);
    session->is_authenticated = 0;
    // Chờ gửi xong thông báo cho người cũ trước khi cho đổi tài khoản trên socket này.
    while(session->send_refs > 0)
        pthread_cond_wait(&g_table_changed, &g_table_lock);
    session->user_id = -1;
    session->username[0] = '\0';
    session->current_room_id = -1;
    memset(&session->practice, 0, sizeof(session->practice));
    pthread_mutex_unlock(&g_table_lock);
}

int check_permission(const ClientSession *session, uint16_t opcode){
    if(opcode == OP_REGISTER || opcode == OP_LOGIN || opcode == OP_PING) return ST_OK;
    return session->is_authenticated ? ST_OK : ST_NOT_LOGGED_IN;
}

void session_shutdown_all(void){
    pthread_mutex_lock(&g_table_lock);
    g_shutting_down = 1;
    for(int i = 0; i < MAX_CLIENTS; i++)
        if(g_sessions[i]) shutdown(g_sessions[i]->sockfd, SHUT_RDWR);
    pthread_mutex_unlock(&g_table_lock);
}

void session_wait_all_closed(void){
    pthread_mutex_lock(&g_table_lock);
    while(g_session_count > 0)
        pthread_cond_wait(&g_table_changed, &g_table_lock);
    pthread_mutex_unlock(&g_table_lock);
}
