#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <pthread.h>
#include <time.h>
#include <sys/time.h>
#include "protocol.h"
#include "status.h"
#include <message.h>
#include "session.h"
#include "account.h"
#include "db/db.h"
#include "room.h"
#include "logger.h"
#include "practice.h"
#include "result.h"

static volatile sig_atomic_t g_shutdown_requested;
static volatile sig_atomic_t g_signal_pipe_write = -1;
static int g_client_recv_timeout_sec = 90;

static void handle_create_room(ClientSession *session, const char *payload);
static int parse_decimal_field(const char *text, int *out);
static void handle_list_rooms(ClientSession *session);
static void handle_join_room(ClientSession *session, const char *payload);
static void handle_start_exam(ClientSession *session, const char *payload);
static void handle_submit_exam(ClientSession *session, const char *payload);
static void handle_view_result(ClientSession *session, const char *payload);

static void shutdown_signal_handler(int signal_number){
    (void)signal_number;
    g_shutdown_requested = 1;
    int pipe_fd = g_signal_pipe_write;
    if(pipe_fd >= 0){
        char notification = 1;
        ssize_t ignored = write(pipe_fd, &notification, sizeof(notification));
        (void)ignored;
    }
}

static int configure_shutdown_signals(int pipe_fds[2]){
    if(pipe(pipe_fds) != 0){
        perror("[SERVER] pipe");
        return -1;
    }

    int flags = fcntl(pipe_fds[1], F_GETFL, 0);
    if(flags < 0 || fcntl(pipe_fds[1], F_SETFL, flags | O_NONBLOCK) < 0){
        perror("[SERVER] configure signal pipe");
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return -1;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = shutdown_signal_handler;
    sigemptyset(&action.sa_mask);
    if(sigaction(SIGINT, &action, NULL) != 0 ||
       sigaction(SIGTERM, &action, NULL) != 0){
        perror("[SERVER] sigaction");
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return -1;
    }
    g_signal_pipe_write = pipe_fds[1];
    return 0;
}

static void* client_handler(void* arg){
    int connfd = *((int*)arg);
    free(arg);
    pthread_detach(pthread_self());

    ClientSession *session = session_alloc(connfd);
    if(!session){
        close(connfd);
        return NULL;
    }

    printf("[SERVER Thread %lu] Bat dau phuc vu client socket_fd = %d\n",
           (unsigned long)pthread_self(), connfd);
    Header hdr;
    char payload_buf[MAX_PAYLOAD_SIZE + 1];
    for(;;){
        memset(&hdr, 0, sizeof(hdr));
        memset(payload_buf, 0, sizeof(payload_buf));
        errno = 0;
        ssize_t bytes_read = recv_msg(connfd, &hdr, payload_buf, MAX_PAYLOAD_SIZE);
        if(bytes_read < 0){
            int recv_error = errno;
            if(recv_error == EAGAIN || recv_error == EWOULDBLOCK){
                log_event("CLIENT_TIMEOUT", session->current_room_id,
                          session->username, "reason=receive_idle_timeout");
                printf("[SERVER Thread %lu] Client socket_fd = %d timed out.\n",
                       (unsigned long)pthread_self(), connfd);
            } else {
                printf("[SERVER Thread %lu] Client socket_fd = %d ngat ket noi.\n",
                       (unsigned long)pthread_self(), connfd);
            }
            break;
        }

        printf("[SERVER Thread %lu] Recv Opcode: %d, Length: %u\n",
               (unsigned long)pthread_self(), hdr.opcode, hdr.payload_len);

        // Chuẩn bị ghi log: giữ lại username trước khi xử lý (LOGOUT sẽ xóa nó)
        char user_before[sizeof(session->username)];
        snprintf(user_before, sizeof(user_before), "%s", session->username);
        session->last_status = -1;
        session->log_room_id = -1;     // Handler thao tác trên phòng sẽ gán lại

        int perm = check_permission(session, hdr.opcode);
        if(perm == 204){
            printf("[SECURITY] Client fd = %d bị từ chối Opcode %d: Chưa đăng nhập (204)\n", session->sockfd, hdr.opcode);
            char err_msg[] = "204|Not logged in";
            reply(session, hdr.opcode, err_msg, sizeof(err_msg) - 1);
            log_request(session->ip, user_before, hdr.opcode, -1,
                        session->last_status);
            continue; // Bỏ qua switch, quay lại chờ request tiếp theo
        }
        switch(hdr.opcode){
            case OP_PING:
                reply(session, OP_PONG, "PONG", 5);
                break;
            case OP_LOGIN:
                handle_login(session, payload_buf);
                break;
            case OP_REGISTER:
                handle_register(session, payload_buf);
                break;
            case OP_CREATE_ROOM:
                handle_create_room(session, payload_buf);
                break;
            case OP_LIST_ROOMS:
                handle_list_rooms(session);
                break;
            case OP_JOIN_ROOM:
                handle_join_room(session, payload_buf);
                break;
            case OP_START_EXAM:
                handle_start_exam(session, payload_buf);
                break;
            case OP_PRACTICE_REQ:
                handle_practice_req(session, payload_buf);
                break;
            case OP_PRACTICE_SUBMIT:
                handle_practice_submit(session, payload_buf);
                break;
            case OP_SUBMIT_EXAM:
                handle_submit_exam(session, payload_buf);
                break;
            case OP_VIEW_RESULT:
                handle_view_result(session, payload_buf);
                break;
            case OP_LOGOUT:
                room_leave(session);
                handle_logout(session);
                break;
            default:
                fprintf(stderr, "[SERVER] Unknown Opcode: %d\n", hdr.opcode);
                reply(session, OP_ERROR, "UNKNOWN_OPCODE", 15);
                break;
        }

        // Ghi log request: sau LOGIN thì lấy user mới, sau LOGOUT thì lấy user cũ
        log_request(session->ip,
                    session->username[0] ? session->username : user_before,
                    hdr.opcode, session->log_room_id, session->last_status);
    }

    room_leave(session);
    int sockfd = session->sockfd;
    session_free(session);
    close(sockfd);
    printf("[SERVER Thread %lu] Hoan tat va giai phong dung luong.\n",
           (unsigned long)pthread_self());
    return NULL;
}

/**
 * Xử lý Opcode OP_CREATE_ROOM (Opcode 3)
 * Payload nhận vào từ Client có dạng: "room_name|num_questions|duration"
 */
static void handle_create_room(ClientSession *session, const char *payload){
    char input[MAX_PAYLOAD_SIZE + 1];
    size_t payload_len = payload ? strnlen(payload, sizeof(input)) : 0;
    if(payload_len == 0 || payload_len >= sizeof(input)){
        reply(session, OP_CREATE_ROOM, "200|Expected name|question_count|duration_seconds",
              sizeof("200|Expected name|question_count|duration_seconds") - 1);
        return;
    }
    memcpy(input, payload, payload_len + 1);

    char *name = input;
    char *questions_text = strchr(name, '|');
    if(!questions_text){
        reply(session, OP_CREATE_ROOM, "200|Expected name|question_count|duration_seconds",
              sizeof("200|Expected name|question_count|duration_seconds") - 1);
        return;
    }
    *questions_text++ = '\0';
    char *duration_text = strchr(questions_text, '|');
    if(!duration_text){
        reply(session, OP_CREATE_ROOM, "200|Expected name|question_count|duration_seconds",
              sizeof("200|Expected name|question_count|duration_seconds") - 1);
        return;
    }
    *duration_text++ = '\0';

    int num_questions, duration;
    if(strchr(duration_text, '|') ||
       !parse_decimal_field(questions_text, &num_questions) ||
       !parse_decimal_field(duration_text, &duration)){
        reply(session, OP_CREATE_ROOM, "200|Expected name|question_count|duration_seconds",
              sizeof("200|Expected name|question_count|duration_seconds") - 1);
        return;
    }

    int room_id = 0;
    int status = room_create(session, name, num_questions, duration, &room_id);
    if(status == ST_OK) session->log_room_id = room_id;
    char response[128];
    const char *message;
    switch(status){
        case ST_OK:             message = "Room created"; break;
        case ST_BAD_REQUEST:    message = "Invalid room settings"; break;
        case ST_NOT_LOGGED_IN:  message = "Not logged in"; break;
        case ST_ROOM_BAD_STATE: message = "Already in a room"; break;
        default:                message = "Could not create room"; break;
    }

    int response_len;
    if(status == ST_OK)
        response_len = snprintf(response, sizeof(response), "%d|%s|%d",
                                status, message, room_id);
    else
        response_len = snprintf(response, sizeof(response), "%d|%s",
                                status, message);
    if(response_len < 0 || (size_t)response_len >= sizeof(response)){
        reply(session, OP_ERROR, "999|Response formatting failed",
              sizeof("999|Response formatting failed") - 1);
        return;
    }
    reply(session, OP_CREATE_ROOM, response, (uint32_t)response_len);
    if(status == ST_OK)
        printf("[ROOM] %s created room id=%d name=%s\n",
               session->username, room_id, name);
}

static int parse_decimal_field(const char *text, int *out){
    if(!text || !text[0] || !out) return 0;
    for(const unsigned char *p = (const unsigned char *)text; *p; p++)
        if(*p < '0' || *p > '9') return 0;

    errno = 0;
    char *end;
    long value = strtol(text, &end, 10);
    if(errno == ERANGE || *end != '\0' || value > INT_MAX) return 0;
    *out = (int)value;
    return 1;
}

/**
 * Xử lý Opcode OP_LIST_ROOMS (Opcode 4), payload rỗng.
 * Phản hồi: "100|<so_phong>\n" rồi mỗi phòng một dòng
 *           "id|ten|chu_phong|so_nguoi|trang_thai\n"
 *           với trang_thai là WAITING / RUNNING / FINISHED.
 */
static void handle_list_rooms(ClientSession *session){
    /* Chừa 32 byte cho dòng đầu "100|<so_phong>\n" */
    enum { HEADER_CAP = 32 };
    char response[MAX_PAYLOAD_SIZE + 1];
    char *body = response + HEADER_CAP;
    size_t body_len = 0;
    int count = room_format_list(body, MAX_PAYLOAD_SIZE + 1 - HEADER_CAP,
                                 &body_len);
    if(count < 0){
        reply(session, OP_LIST_ROOMS, "999|Could not list rooms",
              sizeof("999|Could not list rooms") - 1);
        return;
    }

    char header[HEADER_CAP];
    int header_len = snprintf(header, sizeof(header), "%d|%d\n", ST_OK, count);
    if(header_len < 0 || header_len >= HEADER_CAP){
        reply(session, OP_LIST_ROOMS, "999|Could not list rooms",
              sizeof("999|Could not list rooms") - 1);
        return;
    }
    /* Dời phần thân lên sát sau dòng đầu */
    memmove(response + header_len, body, body_len);
    memcpy(response, header, (size_t)header_len);
    size_t response_len = (size_t)header_len + body_len;
    response[response_len] = '\0';

    reply(session, OP_LIST_ROOMS, response, (uint32_t)response_len);
    printf("[ROOM] %s listed %d room(s)\n", session->username, count);
}

static void handle_join_room(ClientSession *session, const char *payload){
    int room_id;
    if(!parse_decimal_field(payload, &room_id) || room_id <= 0){
        reply(session, OP_JOIN_ROOM, "200|Expected room_id",
              sizeof("200|Expected room_id") - 1);
        return;
    }
    session->log_room_id = room_id;     // Ghi cả khi vào thất bại để biết phòng nào

    int status = room_join(session, room_id);
    char response[96];
    const char *message;
    switch(status){
        case ST_OK:             message = "Joined room"; break;
        case ST_NOT_LOGGED_IN:  message = "Not logged in"; break;
        case ST_ROOM_NOT_FOUND: message = "Room not found"; break;
        case ST_ROOM_BAD_STATE: message = "Room is not waiting or user is already in a room"; break;
        case ST_BAD_REQUEST:    message = "Invalid room id"; break;
        default:                message = "Could not join room"; break;
    }

    int response_len = snprintf(response, sizeof(response), "%d|%s", status, message);
    if(response_len < 0 || (size_t)response_len >= sizeof(response)){
        reply(session, OP_ERROR, "999|Response formatting failed",
              sizeof("999|Response formatting failed") - 1);
        return;
    }
    reply(session, OP_JOIN_ROOM, response, (uint32_t)response_len);
    if(status == ST_OK)
        printf("[ROOM] %s joined room id=%d\n", session->username, room_id);
}

static void handle_start_exam(ClientSession *session, const char *payload){
    if(payload && payload[0] != '\0'){
        reply(session, OP_START_EXAM, "200|Expected empty payload",
              sizeof("200|Expected empty payload") - 1);
        return;
    }
    if(session->current_room_id > 0)
        session->log_room_id = session->current_room_id;

    char question_payload[MAX_PAYLOAD_SIZE + 1];
    size_t question_payload_len = 0;
    int question_count = 0;
    int status = room_start_exam(session, question_payload,
                                 sizeof(question_payload),
                                 &question_payload_len, &question_count);
    char response[128];
    const char *message;
    switch(status){
        case ST_OK:                    message = "Exam started"; break;
        case ST_NOT_LOGGED_IN:         message = "Not logged in"; break;
        case ST_NO_PERMISSION:         message = "Only the room owner can start the exam"; break;
        case ST_ROOM_NOT_FOUND:        message = "You are not in a room"; break;
        case ST_ROOM_BAD_STATE:        message = "Room is not waiting"; break;
        case ST_NOT_ENOUGH_QUESTIONS:  message = "Not enough questions available"; break;
        case ST_UNKNOWN_ERROR:         message = "Could not prepare exam questions"; break;
        default:                       message = "Could not start exam"; break;
    }

    int response_len;
    if(status == ST_OK)
        response_len = snprintf(response, sizeof(response), "%d|%s|%d",
                         status, message, question_count);
    else
        response_len = snprintf(response, sizeof(response), "%d|%s",
                         status, message);
    if(response_len < 0 || (size_t)response_len >= sizeof(response)){
        reply(session, OP_ERROR, "999|Response formatting failed",
              sizeof("999|Response formatting failed") - 1);
        return;
    }
    reply(session, OP_START_EXAM, response, (uint32_t)response_len);
    if(status == ST_OK){
        Room room;
        if(room_get_snapshot(session->current_room_id, &room) != 1){
            fprintf(stderr, "[EXAM] Could not find started room id=%d for question push\n",
                    session->current_room_id);
            return;
        }
        for(int i = 0; i < room.member_count; i++){
            if(session_reply_by_username(room.members[i].username,
                                         OP_EXAM_QUESTION, question_payload,
                                         (uint32_t)question_payload_len) < 0){
                fprintf(stderr, "[EXAM] Failed to push questions to %s in room id=%d\n",
                        room.members[i].username, room.id);
            }
        }
        printf("[EXAM] %s started room id=%d with %d questions\n",
        session->username, session->current_room_id, question_count);
    }
}

/*
 * Chuẩn hóa bài làm về dạng của grade() (mỗi câu một ký tự):
 *   "AB-DC"       -> "AB-DC"
 *   "A,B,,D,C"    -> "AB-DC"   (ô trống giữa hai dấu phẩy = bỏ trống)
 * @return 1 nếu được, 0 nếu một ô có hơn 1 ký tự hoặc quá dài.
 */
static int normalize_answers(const char *text, char *out, size_t cap){
    size_t len = 0;
    if(!strchr(text, ',')){
        len = strlen(text);
        if(len >= cap) return 0;
        memcpy(out, text, len + 1);
        return 1;
    }
    const char *item = text;
    for(;;){
        const char *comma = strchr(item, ',');
        size_t item_len = comma ? (size_t)(comma - item) : strlen(item);
        if(item_len > 1 || len + 1 >= cap) return 0;
        out[len++] = item_len == 1 ? item[0] : '-';
        if(!comma) break;
        item = comma + 1;
    }
    out[len] = '\0';
    return 1;
}

/**
 * Xử lý OP_SUBMIT_EXAM (Opcode 7), payload: "[room_id|]bai_lam" với bài làm
 * dạng "AB-DC" hoặc "A,B,-,D,C". Phản hồi: "100|dung|tong"; 205 nếu không phải
 * thành viên; 208 nếu phòng không RUNNING, quá end_time + 2 giây hoặc đã nộp rồi.
 */
static void handle_submit_exam(ClientSession *session, const char *payload){
    char input[MAX_PAYLOAD_SIZE + 1];
    snprintf(input, sizeof(input), "%s", payload ? payload : "");

    int room_id = -1;
    char *answers_text = input;
    char *sep = strchr(input, '|');
    if(sep){
        *sep = '\0';
        if(!parse_decimal_field(input, &room_id) || room_id <= 0){
            reply(session, OP_SUBMIT_EXAM, "200|Expected [room_id|]answers",
                  sizeof("200|Expected [room_id|]answers") - 1);
            return;
        }
        answers_text = sep + 1;
        session->log_room_id = room_id;
    }

    char answers[MAX_ROOM_QUESTIONS + 1];
    if(!normalize_answers(answers_text, answers, sizeof(answers))){
        reply(session, OP_SUBMIT_EXAM, "200|Answers must be A-D or - for each question",
              sizeof("200|Answers must be A-D or - for each question") - 1);
        return;
    }

    int correct = 0, total = 0, used_room_id = room_id;
    int status = room_submit_exam(session, room_id, answers, time(NULL),
                                  &correct, &total, &used_room_id);
    if(used_room_id > 0) session->log_room_id = used_room_id;

    char response[96];
    int response_len;
    if(status == ST_OK){
        response_len = snprintf(response, sizeof(response), "%d|%d|%d",
                                ST_OK, correct, total);
    } else {
        const char *message;
        switch(status){
            case ST_NOT_LOGGED_IN:   message = "Not logged in"; break;
            case ST_ROOM_NOT_FOUND:  message = "Room not found"; break;
            case ST_NO_PERMISSION:   message = "You are not a member of this room"; break;
            case ST_SUBMIT_REJECTED: message = "Exam is not running, time is up or already submitted"; break;
            case ST_BAD_REQUEST:     message = "Wrong number of answers or invalid answer"; break;
            default:                 message = "Could not save result"; break;
        }
        response_len = snprintf(response, sizeof(response), "%d|%s", status, message);
    }
    if(response_len < 0 || (size_t)response_len >= sizeof(response)){
        reply(session, OP_ERROR, "999|Response formatting failed",
              sizeof("999|Response formatting failed") - 1);
        return;
    }
    reply(session, OP_SUBMIT_EXAM, response, (uint32_t)response_len);
    if(status == ST_OK)
        printf("[EXAM] %s submitted room id=%d: %d/%d\n",
               session->username, used_room_id, correct, total);
}

/**
 * Xử lý OP_VIEW_RESULT (Opcode 11), payload: "room_id".
 * Phản hồi: "100|<n>\n" + n dòng "username|dung|tong|thoi_diem_nop\n"
 * (điểm cao -> thấp); 206 nếu không có phòng; 207 nếu phòng chưa kết thúc.
 */
static void handle_view_result(ClientSession *session, const char *payload){
    int room_id;
    if(!parse_decimal_field(payload, &room_id) || room_id <= 0){
        reply(session, OP_VIEW_RESULT, "200|Expected room_id",
              sizeof("200|Expected room_id") - 1);
        return;
    }
    session->log_room_id = room_id;

    char response[MAX_PAYLOAD_SIZE + 1];
    size_t response_len = 0;
    int status = result_format_room(room_id, response, sizeof(response),
                                    &response_len);
    const char *message;
    switch(status){
        case ST_OK:
            reply(session, OP_VIEW_RESULT, response, (uint32_t)response_len);
            printf("[RESULT] %s viewed results of room id=%d\n",
                   session->username, room_id);
            return;
        case ST_ROOM_NOT_FOUND: message = "206|Room not found"; break;
        case ST_ROOM_BAD_STATE: message = "207|Room has not finished"; break;
        default:                message = "999|Could not load results"; break;
    }
    reply(session, OP_VIEW_RESULT, message, (uint32_t)strlen(message));
}

/*
 * Luồng timer: mỗi giây gọi room_tick() (khóa g_lock, quét phòng RUNNING,
 * finish_room cho phòng hết giờ). Sau khi room_tick đã nhả g_lock mới gửi
 * OP_EXAM_RESULT "100|dung|tong" cho người chưa nộp còn kết nối.
 */
static void *timer_thread(void *arg){
    (void)arg;
    size_t cap = (size_t)MAX_ROOMS * MAX_ROOM_MEMBERS;
    ExamNotice *notices = malloc(cap * sizeof(*notices));
    if(!notices){
        fprintf(stderr, "[TIMER] Out of memory, exam results will not be pushed\n");
        cap = 0;
    }

    while(!g_shutdown_requested){
        sleep(1);                           // Không giữ khóa nào trong lúc ngủ
        if(g_shutdown_requested) break;
        size_t count = 0;
        room_tick(time(NULL), notices, cap, &count);

        for(size_t i = 0; i < count; i++){
            const ExamNotice *n = &notices[i];
            char payload[64];
            int len = snprintf(payload, sizeof(payload), "%d|%d|%d",
                               ST_OK, n->correct, n->total);
            int sent = len > 0 &&
                       session_reply_by_username(n->username, OP_EXAM_RESULT,
                                                 payload, (uint32_t)len) >= 0;
            log_event("EXAM_RESULT", n->room_id, n->username,
                      sent ? "push=sent" : "push=offline");
        }
    }
    free(notices);
    return NULL;
}

static int parse_server_port(const char *text, int *port){
    if(!text || !text[0] || !port) return 0;
    for(const unsigned char *p = (const unsigned char *)text; *p; p++)
        if(*p < '0' || *p > '9') return 0;

    errno = 0;
    char *end;
    long value = strtol(text, &end, 10);
    if(errno == ERANGE || *end != '\0' || value < 1 || value > 65535) return 0;
    *port = (int)value;
    return 1;
}

static int parse_client_timeout(const char *text, int *timeout_sec){
    if(!text || !text[0] || !timeout_sec) return 0;
    for(const unsigned char *p = (const unsigned char *)text; *p; p++)
        if(*p < '0' || *p > '9') return 0;

    errno = 0;
    char *end;
    long value = strtol(text, &end, 10);
    if(errno == ERANGE || *end != '\0' || value < 1 || value > 86400)
        return 0;
    *timeout_sec = (int)value;
    return 1;
}

static int setup_server_socket(int port){
    int listenfd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(listenfd < 0){
        perror("socket() failed");
        exit(EXIT_FAILURE);
    }
    int opt = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in servaddr;
    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servaddr.sin_port = htons(port);

    if(bind(listenfd, (struct sockaddr*)&servaddr, sizeof(servaddr)) < 0){
        perror("bind() failed");
        close(listenfd);
        exit(EXIT_FAILURE);
    }
    if(listen(listenfd, 10) < 0){
        perror("listen() failed");
        close(listenfd);
        exit(EXIT_FAILURE);
    }
    printf("[SERVER] Listening on port %d...\n", port);
    return listenfd;
}

int main(int argc, char *argv[]){
    int port = DEFAULT_PORT;
    if(argc > 3 || (argc >= 2 && !parse_server_port(argv[1], &port)) ||
       (argc == 3 && !parse_client_timeout(argv[2], &g_client_recv_timeout_sec))){
        fprintf(stderr, "Usage: %s [port [client_receive_timeout_seconds]]\n",
                argv[0]);
        return EXIT_FAILURE;
    }

    // Client rớt giữa chừng: ghi vào socket đã đóng sinh SIGPIPE làm chết cả
    // server (vd luồng timer push kết quả). Bỏ qua để send trả lỗi EPIPE.
    struct sigaction ignore_pipe;
    memset(&ignore_pipe, 0, sizeof(ignore_pipe));
    ignore_pipe.sa_handler = SIG_IGN;
    sigemptyset(&ignore_pipe.sa_mask);
    if(sigaction(SIGPIPE, &ignore_pipe, NULL) != 0){
        perror("[SERVER] sigaction(SIGPIPE)");
        return EXIT_FAILURE;
    }

    if(db_connect(DB_DEFAULT_PATH) != 0 || db_exec_file(DB_SCHEMA_PATH) != 0 ||
       db_exec_file(DB_SEED_PATH) != 0){
        fprintf(stderr, "[SERVER] Khong mo duoc CSDL. Hay chay server tu thu muc goc cua project.\n");
        return EXIT_FAILURE;
    }
    printf("[SERVER] Da mo CSDL %s\n", DB_DEFAULT_PATH);

    if(logger_init(LOG_DEFAULT_PATH) == 0)
        printf("[SERVER] Ghi log vao %s\n", LOG_DEFAULT_PATH);

    int listenfd = setup_server_socket(port);
    int signal_pipe[2];
    if(configure_shutdown_signals(signal_pipe) != 0){
        close(listenfd);
        logger_close();
        db_disconnect();
        return EXIT_FAILURE;
    }

    // Luồng timer: mỗi giây quét các phòng RUNNING để kết thúc phòng hết giờ.
    pthread_t timer_tid;
    int timer_rc = pthread_create(&timer_tid, NULL, timer_thread, NULL);
    if(timer_rc != 0){
        fprintf(stderr, "[SERVER] Khong tao duoc luong timer: %s\n", strerror(timer_rc));
        close(listenfd);
        g_signal_pipe_write = -1;
        close(signal_pipe[0]);
        close(signal_pipe[1]);
        logger_close();
        db_disconnect();
        return EXIT_FAILURE;
    }

    struct pollfd watched_fds[2] = {
        {.fd = listenfd, .events = POLLIN},
        {.fd = signal_pipe[0], .events = POLLIN}
    };
    while(!g_shutdown_requested){
        int ready = poll(watched_fds, 2, -1);
        if(ready < 0){
            if(errno == EINTR) continue;
            perror("[SERVER] poll");
            g_shutdown_requested = 1;
            break;
        }
        if(watched_fds[1].revents & POLLIN) break;
        if(!(watched_fds[0].revents & POLLIN)) continue;

        struct sockaddr_in cliaddr;
        socklen_t clilen = sizeof(cliaddr);
        int connfd = accept(listenfd, (struct sockaddr*)&cliaddr, &clilen);
        if(connfd < 0){
            if(errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            perror("[SERVER] accept");
            continue;
        }

        struct timeval recv_timeout = {
            .tv_sec = g_client_recv_timeout_sec,
            .tv_usec = 0
        };
        if(setsockopt(connfd, SOL_SOCKET, SO_RCVTIMEO, &recv_timeout,
                      sizeof(recv_timeout)) != 0){
            perror("[SERVER] setsockopt(SO_RCVTIMEO)");
            close(connfd);
            continue;
        }

        int *pconnfd = malloc(sizeof(*pconnfd));
        if(!pconnfd){
            perror("[SERVER] malloc failed");
            close(connfd);
            continue;
        }
        *pconnfd = connfd;

        pthread_t tid;
        int rc = pthread_create(&tid, NULL, client_handler, pconnfd);
        if(rc != 0){
            fprintf(stderr, "[SERVER] pthread_create failed: %s\n", strerror(rc));
            close(connfd);
            free(pconnfd);
        }
    }

    printf("[SERVER] Graceful shutdown requested\n");
    close(listenfd);
    g_shutdown_requested = 1;
    pthread_join(timer_tid, NULL);
    session_shutdown_all();
    session_wait_all_closed();
    log_event("SERVER_SHUTDOWN", 0, NULL, "result=complete");
    fflush(NULL);
    db_disconnect();
    logger_close();
    close(signal_pipe[0]);
    close(signal_pipe[1]);
    return EXIT_SUCCESS;
}
