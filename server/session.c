#include "session.h"
#include "message.h"
#include "status.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <arpa/inet.h>

// Bảng phiên dùng chung: mỗi ô là một client đang kết nối (NULL = ô trống)
static ClientSession* g_sessions[MAX_CLIENTS];
static pthread_mutex_t session_table_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t session_table_changed = PTHREAD_COND_INITIALIZER;
static int g_sessions_shutting_down;

ClientSession* session_create(int sockfd){
    ClientSession* session = (ClientSession*) malloc(sizeof(ClientSession));
    if(!session) return NULL;

    session->sockfd = sockfd;
    session->user_id = -1;
    session->current_room_id = -1;
    memset(session->username, 0, sizeof(session->username));
    snprintf(session->ip, sizeof(session->ip), "-");
    session->is_authencated = 0;
    session->send_refs = 0;
    session->handler_tid = pthread_self();
    session->last_status = -1;
    session->log_room_id = -1;
    memset(&session->practice, 0, sizeof(session->practice));

    // 1. Khởi tạo Mutex cho khóa gửi (send_lock)
    if(pthread_mutex_init(&session->send_lock, NULL) != 0){
        perror("pthread_mutex_init() failed for send_lock!\n");
        free(session);
        return NULL;
    }
    return session;
}

void session_destroy(ClientSession* session){
    if(!session) return;

    // 2. Hủy Mutex trước khi free toàn bộ nhớ
    pthread_mutex_destroy(&session->send_lock);
    free(session);
}

/*
 * Lấy mã trạng thái từ payload phản hồi dạng "<mã>|<thông báo>".
 * Payload không có mã ở đầu (vd "PONG") -> ST_OK, riêng OP_ERROR -> ST_UNKNOWN_ERROR.
 */
static int status_from_payload(uint16_t opcode, const void* payload, uint32_t payload_len){
    const char* p = (const char*)payload;
    int code = 0;
    uint32_t i = 0;
    while(p && i < payload_len && i < 4 && p[i] >= '0' && p[i] <= '9'){
        code = code * 10 + (p[i] - '0');
        i++;
    }
    if(i > 0 && (i == payload_len || p[i] == '|' || p[i] == '\0'))
        return code;
    return opcode == OP_ERROR ? ST_UNKNOWN_ERROR : ST_OK;
}

ssize_t reply(ClientSession* session, uint16_t opcode, const void* payload, uint32_t payload_len){
    if(!session || session->sockfd < 0) return -1;
    // Chỉ ghi nhận kết quả khi chính thread phục vụ phiên trả lời request của nó
    // (tin nhắn do thread khác đẩy tới, vd broadcast trong phòng, không tính)
    if(pthread_equal(pthread_self(), session->handler_tid))
        session->last_status = status_from_payload(opcode, payload, payload_len);
    // 3. Khóa mutex: Đảm bảo chỉ 1 luồng được ghi vào socket tại một thời điểm
    pthread_mutex_lock(&session->send_lock);
    // 4. Gửi dữ liệu nguyên vẹn qua hàm send_msg
    ssize_t ret = send_msg(session->sockfd, opcode, payload, payload_len);
    // 5. Mở khóa mutex: Cho phép các luồng khác tiếp tục gửi
    pthread_mutex_unlock(&session->send_lock);
    return ret;
}

ssize_t session_reply_by_username(const char *username, uint16_t opcode,
                                  const void *payload, uint32_t payload_len){
    if(!username || username[0] == '\0') return -1;

    pthread_mutex_lock(&session_table_lock);
    ClientSession *target = NULL;
    for(int i = 0; i < MAX_CLIENTS; i++){
        ClientSession *session = g_sessions[i];
        if(session && session->is_authencated &&
           strcmp(session->username, username) == 0){
            session->send_refs++;
            target = session;
            break;
        }
    }
    pthread_mutex_unlock(&session_table_lock);
    if(!target) return -1;

    ssize_t result = reply(target, opcode, payload, payload_len);

    pthread_mutex_lock(&session_table_lock);
    target->send_refs--;
    pthread_cond_broadcast(&session_table_changed);
    pthread_mutex_unlock(&session_table_lock);
    return result;
}

/* ------------------------------------------------------------------
 * Bảng phiên
 * ------------------------------------------------------------------ */

ClientSession* session_alloc(int sockfd){
    ClientSession* session = session_create(sockfd);
    if(!session) return NULL;

    // Lấy IP client từ socket (phục vụ ghi log)
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if(getpeername(sockfd, (struct sockaddr*)&addr, &len) == 0)
        inet_ntop(AF_INET, &addr.sin_addr, session->ip, sizeof(session->ip));

    // Tìm ô trống trong bảng và đặt phiên vào
    pthread_mutex_lock(&session_table_lock);
    if(g_sessions_shutting_down){
        pthread_mutex_unlock(&session_table_lock);
        session_destroy(session);
        return NULL;
    }
    for(int i = 0; i < MAX_CLIENTS; i++){
        if(g_sessions[i] == NULL){
            g_sessions[i] = session;
            pthread_mutex_unlock(&session_table_lock);
            return session;
        }
    }
    pthread_mutex_unlock(&session_table_lock);

    // Bảng đầy: hủy phiên vừa tạo
    fprintf(stderr, "[SESSION] Bang phien da day (%d), tu choi socket_fd = %d\n", MAX_CLIENTS, sockfd);
    session_destroy(session);
    return NULL;
}

void session_free(ClientSession* session){
    if(!session) return;

    // Client ngắt kết nối khi đang đăng nhập -> giải phóng tài khoản
    // để có thể đăng nhập lại ở nơi khác
    if(session->is_authencated)
        printf("[SESSION] %s user=%s ngat ket noi -> giai phong phien\n",
               session->ip, session->username);

    pthread_mutex_lock(&session_table_lock);
    while(session->send_refs > 0)
        pthread_cond_wait(&session_table_changed, &session_table_lock);

    // Chỉ gỡ phiên sau khi không còn broadcast nào đang dùng nó.
    for(int i = 0; i < MAX_CLIENTS; i++){
        if(g_sessions[i] == session){
            g_sessions[i] = NULL;
            pthread_cond_broadcast(&session_table_changed);
            break;
        }
    }
    pthread_mutex_unlock(&session_table_lock);

    session_destroy(session);
}

void session_shutdown_all(void){
    pthread_mutex_lock(&session_table_lock);
    g_sessions_shutting_down = 1;
    for(int i = 0; i < MAX_CLIENTS; i++){
        ClientSession *session = g_sessions[i];
        if(session && session->sockfd >= 0)
            shutdown(session->sockfd, SHUT_RDWR);
    }
    pthread_mutex_unlock(&session_table_lock);
}

void session_wait_all_closed(void){
    pthread_mutex_lock(&session_table_lock);
    for(;;){
        int any_sessions = 0;
        for(int i = 0; i < MAX_CLIENTS; i++){
            if(g_sessions[i]){
                any_sessions = 1;
                break;
            }
        }
        if(!any_sessions) break;
        pthread_cond_wait(&session_table_changed, &session_table_lock);
    }
    pthread_mutex_unlock(&session_table_lock);
}

int session_login(ClientSession* session, int user_id, const char* username){
    if(!session || !username) return -1;

    pthread_mutex_lock(&session_table_lock);
    // 1. Có phiên KHÁC đang đăng nhập bằng username này không?
    for(int i = 0; i < MAX_CLIENTS; i++){
        ClientSession* s = g_sessions[i];
        if(s && s != session && s->is_authencated && strcmp(s->username, username) == 0){
            pthread_mutex_unlock(&session_table_lock);
            return -1;
        }
    }
    // 2. Chưa có -> gán thông tin đăng nhập (vẫn đang giữ khóa)
    session->user_id = user_id;
    snprintf(session->username, sizeof(session->username), "%s", username);
    session->is_authencated = 1;
    pthread_mutex_unlock(&session_table_lock);
    return 0;
}

void session_logout(ClientSession* session){
    if(!session) return;

    pthread_mutex_lock(&session_table_lock);
    session->is_authencated = 0;
    session->user_id = -1;
    memset(session->username, 0, sizeof(session->username));
    // Rời phòng: khi có module phòng thi (tuần 3-4) sẽ gọi hàm rời phòng
    // (chỉ khi phòng còn WAITING) trước khi đặt lại current_room_id.
    session->current_room_id = -1;
    // Hủy lượt luyện tập dở dang để người đăng nhập sau không nộp thay được
    memset(&session->practice, 0, sizeof(session->practice));
    pthread_mutex_unlock(&session_table_lock);
}

int session_count(void){
    int n = 0;
    pthread_mutex_lock(&session_table_lock);
    for(int i = 0; i < MAX_CLIENTS; i++)
        if(g_sessions[i]) n++;
    pthread_mutex_unlock(&session_table_lock);
    return n;
}

int check_permission(ClientSession* session, uint16_t opcode){
    if(!session) return 204;

    // 1. Các lệnh công khai cho phép gọi khi chưa đăng nhập
    if(opcode == OP_REGISTER || opcode == OP_LOGIN || opcode == OP_PING){
        return 100;
    }
    // 2. Yêu cầu đăng nhập nhưng cố tình gọi các chức năng khác -> Từ chối (204)
    if(!session->is_authencated){
        return 204;
    }
    return 100;
}
