/* Mỗi kết nối client ứng với một ClientSession */
#ifndef SESSION_H
#define SESSION_H

#include "protocol.h"
#include "text.h"
#include <netinet/in.h>
#include <pthread.h>
#include <sys/types.h>
#include <time.h>

#define MAX_CLIENTS 1000        // Số kết nối tối đa cùng lúc (ulimit mặc định là 1024)

// Lượt luyện tập đang làm; chỉ luồng của phiên đọc/ghi nên không cần khóa
typedef struct {
    int    active;
    int    count;
    char   answers[MAX_PRACTICE_QUESTIONS + 1]; // Đáp án đúng, chỉ giữ ở server
    time_t deadline;
} PracticeState;

typedef struct {
    int  sockfd;
    char ip[INET_ADDRSTRLEN];
    int  is_authenticated;
    int  user_id;
    char username[USERNAME_MAX_LEN + 1];
    int  current_room_id;                   // -1 nếu không ở phòng nào
    PracticeState practice;

    pthread_t       handler_tid;
    pthread_mutex_t send_lock;              // Mỗi lúc chỉ một luồng ghi vào socket
    int             send_refs;              // Số luồng khác đang gửi tới phiên này

    int last_status;                        // Mã phản hồi của yêu cầu hiện tại (để ghi log)
    int log_room_id;                        // Phòng liên quan tới yêu cầu hiện tại (để ghi log)
} ClientSession;

/* @return NULL nếu đã đủ MAX_CLIENTS hoặc server đang tắt */
ClientSession *session_alloc(int sockfd);

/* Không đóng socket */
void session_free(ClientSession *session);

ssize_t reply(ClientSession *session, uint16_t opcode, const char *text);

/* Gửi "<mã>|<thông báo>" */
ssize_t reply_status(ClientSession *session, uint16_t opcode, int code, const char *text);

/* @return -1 nếu người đó không trực tuyến */
ssize_t session_reply_by_username(const char *username, uint16_t opcode, const char *text);

/* @return -1 nếu tài khoản đang đăng nhập ở nơi khác */
int session_login(ClientSession *session, int user_id, const char *username);

void session_logout(ClientSession *session);

/* Chưa đăng nhập chỉ được REGISTER, LOGIN, PING. @return ST_OK hoặc ST_NOT_LOGGED_IN */
int check_permission(const ClientSession *session, uint16_t opcode);

void session_shutdown_all(void);
void session_wait_all_closed(void);

#endif
