#define _POSIX_C_SOURCE 200809L

#include "message.h"
#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define HOST "127.0.0.1"
#define CLIENT_COUNT 20
#define DISCONNECT_CLIENT_COUNT 1
#define TOTAL_CLIENT_COUNT (CLIENT_COUNT + DISCONNECT_CLIENT_COUNT)
#define PASSWORD "examtest"
#define SERVER_WAIT_SECONDS 10
#define MESSAGE_TIMEOUT_SECONDS 45

typedef struct {
    int id;
    int is_owner;
    int disconnect_during_exam;
    char username[32];
    char question_payload[MAX_PAYLOAD_SIZE + 1];
    size_t question_payload_len;
    char error[256];
    int success;
} ClientTask;

static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t state_changed = PTHREAD_COND_INITIALIZER;
static int shared_room_id;
static int joined_count;
static int aborted;
static int test_port;
static int disconnect_count;

static void set_error(ClientTask *task, const char *message){
    if(message != task->error)
        snprintf(task->error, sizeof(task->error), "%s", message);
    pthread_mutex_lock(&state_lock);
    aborted = 1;
    pthread_cond_broadcast(&state_changed);
    pthread_mutex_unlock(&state_lock);
}

static int send_request(int sockfd, uint16_t opcode, const char *payload){
    uint32_t payload_len = payload ? (uint32_t)strlen(payload) : 0;
    return send_msg(sockfd, opcode, payload, payload_len) < 0 ? -1 : 0;
}

static int receive_message(int sockfd, uint16_t *opcode, char *payload,
                           size_t payload_cap, size_t *payload_len){
    Header header;
    ssize_t received = recv_msg(sockfd, &header, payload,
                                (uint32_t)(payload_cap - 1));
    if(received < 0) return -1;
    payload[received] = '\0';
    if(opcode) *opcode = header.opcode;
    if(payload_len) *payload_len = (size_t)received;
    return 0;
}

static int request_response(int sockfd, uint16_t request_opcode,
                            const char *request_payload,
                            uint16_t expected_opcode, char *response,
                            size_t response_cap){
    uint16_t response_opcode;
    if(send_request(sockfd, request_opcode, request_payload) != 0 ||
       receive_message(sockfd, &response_opcode, response, response_cap, NULL) != 0)
        return -1;
    return response_opcode == expected_opcode ? 0 : -1;
}

static int response_is_ok(const char *response){
    return strncmp(response, "100|", 4) == 0;
}

static int connect_server(void){
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if(sockfd < 0) return -1;

    struct timeval timeout = {MESSAGE_TIMEOUT_SECONDS, 0};
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)test_port);
    if(inet_pton(AF_INET, HOST, &address.sin_addr) != 1 ||
       connect(sockfd, (struct sockaddr *)&address, sizeof(address)) < 0){
        close(sockfd);
        return -1;
    }
    return sockfd;
}

static int register_and_login(ClientTask *task, int sockfd){
    char credentials[sizeof(task->username) + sizeof(PASSWORD) + 2];
    char response[MAX_PAYLOAD_SIZE + 1] = {0};
    snprintf(credentials, sizeof(credentials), "%s|%s", task->username, PASSWORD);

    if(request_response(sockfd, OP_REGISTER, credentials, OP_REGISTER,
                        response, sizeof(response)) != 0 || !response_is_ok(response)){
        snprintf(task->error, sizeof(task->error), "register failed: %.190s", response);
        return -1;
    }
    if(request_response(sockfd, OP_LOGIN, credentials, OP_LOGIN,
                        response, sizeof(response)) != 0 || !response_is_ok(response)){
        snprintf(task->error, sizeof(task->error), "login failed: %.190s", response);
        return -1;
    }
    return 0;
}

static int create_room(int sockfd, int *room_id, char *error, size_t error_cap){
    char response[MAX_PAYLOAD_SIZE + 1] = {0};
    if(request_response(sockfd, OP_CREATE_ROOM,
                        "Multi client exam test|3|30", OP_CREATE_ROOM,
                        response, sizeof(response)) != 0 || !response_is_ok(response)){
        snprintf(error, error_cap, "create room failed: %.180s", response);
        return -1;
    }

    char *last_separator = strrchr(response, '|');
    char *end = NULL;
    if(!last_separator || !last_separator[1]){
        snprintf(error, error_cap, "invalid create-room response: %.180s", response);
        return -1;
    }
    long parsed_id = strtol(last_separator + 1, &end, 10);
    if(!end || *end != '\0' || parsed_id <= 0 || parsed_id > INT_MAX){
        snprintf(error, error_cap, "invalid room ID in response: %.180s", response);
        return -1;
    }
    *room_id = (int)parsed_id;
    return 0;
}

static int receive_exam(ClientTask *task, int sockfd){
    uint16_t opcode;
    if(receive_message(sockfd, &opcode, task->question_payload,
                       sizeof(task->question_payload),
                       &task->question_payload_len) != 0 || opcode != OP_EXAM_QUESTION){
        snprintf(task->error, sizeof(task->error), "did not receive exam questions");
        return -1;
    }
    if(strncmp(task->question_payload, "100|3|30\n", 9) != 0){
        snprintf(task->error, sizeof(task->error), "unexpected exam payload header: %.180s",
                 task->question_payload);
        return -1;
    }
    return 0;
}

static int submit_exam(ClientTask *task, int sockfd, int room_id){
    char request[128];
    char response[MAX_PAYLOAD_SIZE + 1] = {0};
    snprintf(request, sizeof(request), "%d|A,B,C", room_id);
    int correct = -1, total = -1;
    if(request_response(sockfd, OP_SUBMIT_EXAM, request, OP_SUBMIT_EXAM,
                        response, sizeof(response)) != 0 ||
       sscanf(response, "100|%d|%d", &correct, &total) != 2 ||
       total != 3 || correct < 0 || correct > total){
        snprintf(task->error, sizeof(task->error), "exam submission failed: %.180s",
                 response);
        return -1;
    }
    return 0;
}

static int verify_room_results(int sockfd, int room_id, char *error,
                               size_t error_cap){
    char request[32];
    char response[MAX_PAYLOAD_SIZE + 1];
    snprintf(request, sizeof(request), "%d", room_id);
    struct timespec deadline;
    if(clock_gettime(CLOCK_MONOTONIC, &deadline) != 0){
        snprintf(error, error_cap, "could not read monotonic clock");
        return -1;
    }
    deadline.tv_sec += MESSAGE_TIMEOUT_SECONDS;

    for(;;){
        if(request_response(sockfd, OP_VIEW_RESULT, request, OP_VIEW_RESULT,
                            response, sizeof(response)) != 0){
            snprintf(error, error_cap, "could not query room results: %.160s",
                     response);
            return -1;
        }
        if(strncmp(response, "100|21\n", 7) == 0) break;
        if(strncmp(response, "207|", 4) != 0){
            snprintf(error, error_cap, "room results request failed: %.160s",
                     response);
            return -1;
        }

        struct timespec now;
        if(clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
           now.tv_sec >= deadline.tv_sec){
            snprintf(error, error_cap, "timed out waiting for room results");
            return -1;
        }
        struct timespec pause = {0, 250000000};
        nanosleep(&pause, NULL);
    }

    int lines = 0;
    for(const char *p = response; *p; p++)
        if(*p == '\n') lines++;
    char disconnected_username[32];
    char disconnected_result[64];
    snprintf(disconnected_username, sizeof(disconnected_username),
             "exam_%ld_%d", (long)getpid(), TOTAL_CLIENT_COUNT - 1);
    snprintf(disconnected_result, sizeof(disconnected_result),
             "\n%s|0|3|", disconnected_username);
    if(lines != 22 || !strstr(response, disconnected_result)){
        snprintf(error, error_cap,
                 "expected 21 results including zero-score %s",
                 disconnected_username);
        return -1;
    }
    return 0;
}

static void *client_thread(void *argument){
    ClientTask *task = argument;
    int sockfd = connect_server();
    if(sockfd < 0){
        set_error(task, "could not connect to test server");
        return NULL;
    }

    if(register_and_login(task, sockfd) != 0){
        set_error(task, task->error);
        close(sockfd);
        return NULL;
    }

    int room_id = 0;
    if(task->is_owner){
        if(create_room(sockfd, &room_id, task->error, sizeof(task->error)) != 0){
            set_error(task, task->error);
            close(sockfd);
            return NULL;
        }

        pthread_mutex_lock(&state_lock);
        shared_room_id = room_id;
        pthread_cond_broadcast(&state_changed);
        while(joined_count < TOTAL_CLIENT_COUNT - 1 && !aborted)
            pthread_cond_wait(&state_changed, &state_lock);
        int should_abort = aborted;
        pthread_mutex_unlock(&state_lock);
        if(should_abort){
            snprintf(task->error, sizeof(task->error), "a candidate could not join the room");
            close(sockfd);
            return NULL;
        }

        char response[MAX_PAYLOAD_SIZE + 1] = {0};
        if(request_response(sockfd, OP_START_EXAM, "", OP_START_EXAM,
                            response, sizeof(response)) != 0 || !response_is_ok(response)){
            snprintf(task->error, sizeof(task->error), "start exam failed: %.180s", response);
            set_error(task, task->error);
            close(sockfd);
            return NULL;
        }
    } else {
        pthread_mutex_lock(&state_lock);
        while(shared_room_id == 0 && !aborted)
            pthread_cond_wait(&state_changed, &state_lock);
        room_id = shared_room_id;
        int should_abort = aborted;
        pthread_mutex_unlock(&state_lock);
        if(should_abort){
            snprintf(task->error, sizeof(task->error), "room owner could not create a room");
            close(sockfd);
            return NULL;
        }

        char room_id_text[32];
        char response[MAX_PAYLOAD_SIZE + 1] = {0};
        snprintf(room_id_text, sizeof(room_id_text), "%d", room_id);
        if(request_response(sockfd, OP_JOIN_ROOM, room_id_text, OP_JOIN_ROOM,
                            response, sizeof(response)) != 0 || !response_is_ok(response)){
            snprintf(task->error, sizeof(task->error), "join room failed: %.180s", response);
            set_error(task, task->error);
            close(sockfd);
            return NULL;
        }

        pthread_mutex_lock(&state_lock);
        joined_count++;
        pthread_cond_broadcast(&state_changed);
        pthread_mutex_unlock(&state_lock);
    }

    if(receive_exam(task, sockfd) != 0){
        set_error(task, task->error);
        close(sockfd);
        return NULL;
    }

    if(task->disconnect_during_exam){
        close(sockfd);
        pthread_mutex_lock(&state_lock);
        disconnect_count++;
        pthread_cond_broadcast(&state_changed);
        pthread_mutex_unlock(&state_lock);
        task->success = 1;
        return NULL;
    }

    if(submit_exam(task, sockfd, room_id) != 0){
        set_error(task, task->error);
        close(sockfd);
        return NULL;
    }

    char response[MAX_PAYLOAD_SIZE + 1] = {0};
    if(task->is_owner &&
       verify_room_results(sockfd, room_id, task->error, sizeof(task->error)) != 0){
        set_error(task, task->error);
        close(sockfd);
        return NULL;
    }
    if(request_response(sockfd, OP_LOGOUT, "", OP_LOGOUT,
                        response, sizeof(response)) != 0 || !response_is_ok(response)){
        snprintf(task->error, sizeof(task->error), "logout failed: %.180s", response);
        set_error(task, task->error);
        close(sockfd);
        return NULL;
    }

    task->success = 1;
    close(sockfd);
    return NULL;
}

static int join_path(char *path, size_t path_cap, const char *directory,
                     const char *name){
    size_t directory_len = strlen(directory);
    size_t name_len = strlen(name);
    if(directory_len + name_len + 2 > path_cap) return -1;
    memcpy(path, directory, directory_len);
    path[directory_len] = '/';
    memcpy(path + directory_len + 1, name, name_len + 1);
    return 0;
}

static int prepare_isolated_server(const char *root, char *work_dir,
                                   size_t work_dir_cap, char *server_path,
                                   size_t server_path_cap){
    if(join_path(server_path, server_path_cap, root, "server_app") != 0){
        fprintf(stderr, "Project path is too long\n");
        return -1;
    }
    if(snprintf(work_dir, work_dir_cap, "/tmp/multi-client-exam-XXXXXX") >=
       (int)work_dir_cap || !mkdtemp(work_dir)){
        perror("mkdtemp");
        return -1;
    }

    char database_dir[PATH_MAX];
    char schema_path[PATH_MAX];
    char seed_path[PATH_MAX];
    char schema_link[PATH_MAX];
    char seed_link[PATH_MAX];
    if(join_path(database_dir, sizeof(database_dir), work_dir, "database") != 0 ||
       join_path(schema_path, sizeof(schema_path), root, "database/schema.sql") != 0 ||
       join_path(seed_path, sizeof(seed_path), root, "database/seed.sql") != 0 ||
       join_path(schema_link, sizeof(schema_link), database_dir, "schema.sql") != 0 ||
       join_path(seed_link, sizeof(seed_link), database_dir, "seed.sql") != 0){
        fprintf(stderr, "Database path is too long\n");
        return -1;
    }
    if(mkdir(database_dir, 0700) != 0 ||
       symlink(schema_path, schema_link) != 0 ||
       symlink(seed_path, seed_link) != 0){
        perror("prepare isolated database");
        return -1;
    }
    return 0;
}

static int choose_test_port(void){
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if(sockfd < 0) return -1;
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = 0;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    int result = bind(sockfd, (struct sockaddr *)&address, sizeof(address));
    if(result != 0){
        perror("reserve test port");
        close(sockfd);
        return -1;
    }
    socklen_t address_len = sizeof(address);
    if(getsockname(sockfd, (struct sockaddr *)&address, &address_len) != 0){
        perror("get test port");
        close(sockfd);
        return -1;
    }
    test_port = ntohs(address.sin_port);
    close(sockfd);
    return test_port;
}

static pid_t start_server(const char *server_path, const char *work_dir,
                          int recv_timeout_sec){
    char output_path[PATH_MAX];
    char port_text[16];
    char timeout_text[16];
    if(join_path(output_path, sizeof(output_path), work_dir, "server.out") != 0){
        fprintf(stderr, "Server output path is too long\n");
        return -1;
    }
    snprintf(port_text, sizeof(port_text), "%d", test_port);
    snprintf(timeout_text, sizeof(timeout_text), "%d", recv_timeout_sec);
    int output_fd = open(output_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if(output_fd < 0){
        perror("open server output");
        return -1;
    }

    pid_t pid = fork();
    if(pid < 0){
        perror("fork server");
        close(output_fd);
        return -1;
    }
    if(pid == 0){
        if(chdir(work_dir) != 0 || dup2(output_fd, STDOUT_FILENO) < 0 ||
           dup2(output_fd, STDERR_FILENO) < 0)
            _exit(EXIT_FAILURE);
        close(output_fd);
        execl(server_path, server_path, port_text, timeout_text, (char *)NULL);
        _exit(EXIT_FAILURE);
    }
    close(output_fd);
    return pid;
}

static int wait_for_server(pid_t server_pid){
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += SERVER_WAIT_SECONDS;

    for(;;){
        int status;
        if(waitpid(server_pid, &status, WNOHANG) == server_pid){
            fprintf(stderr, "Test server exited during startup\n");
            return -1;
        }

        int sockfd = socket(AF_INET, SOCK_STREAM, 0);
        if(sockfd >= 0){
            struct sockaddr_in address;
            memset(&address, 0, sizeof(address));
            address.sin_family = AF_INET;
            address.sin_port = htons((uint16_t)test_port);
            inet_pton(AF_INET, HOST, &address.sin_addr);
            if(connect(sockfd, (struct sockaddr *)&address, sizeof(address)) == 0){
                close(sockfd);
                return 0;
            }
            close(sockfd);
        }

        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if(now.tv_sec >= deadline.tv_sec){
            fprintf(stderr, "Timed out waiting for server on %s:%d\n", HOST,
                    test_port);
            return -1;
        }
        struct timespec pause = {0, 100000000};
        nanosleep(&pause, NULL);
    }
}

static int stop_server(pid_t server_pid, int active_client_fd){
    if(server_pid <= 0) return -1;
    if(kill(server_pid, SIGINT) != 0 && errno != ESRCH){
        perror("stop server");
        return -1;
    }

    int status;
    pid_t waited;
    do {
        waited = waitpid(server_pid, &status, 0);
    } while(waited < 0 && errno == EINTR);
    if(waited != server_pid){
        perror("wait for server shutdown");
        if(active_client_fd >= 0) close(active_client_fd);
        return -1;
    }

    int client_closed = 1;
    if(active_client_fd >= 0){
        struct timeval timeout = {3, 0};
        setsockopt(active_client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout));
        char byte;
        ssize_t received;
        do {
            received = recv(active_client_fd, &byte, sizeof(byte), 0);
        } while(received < 0 && errno == EINTR);
        client_closed = received == 0;
        close(active_client_fd);
    }

    return WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS &&
           client_closed ? 0 : -1;
}

static void remove_work_dir(const char *work_dir){
    char path[PATH_MAX];
    char database_dir[PATH_MAX];
    const char *files[] = {
        "database/schema.sql", "database/seed.sql", "database/exam.db",
        "database/exam.db-journal", "database/exam.db-wal", "database/exam.db-shm",
        "server.log", "server.out"
    };
    for(size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++){
        if(join_path(path, sizeof(path), work_dir, files[i]) == 0)
            unlink(path);
    }
    if(join_path(database_dir, sizeof(database_dir), work_dir, "database") == 0)
        rmdir(database_dir);
    rmdir(work_dir);
}

static int count_log_entries(const char *log_path, const char *entry){
    FILE *log = fopen(log_path, "r");
    if(!log) return -1;

    char *line = NULL;
    size_t capacity = 0;
    int count = 0;
    while(getline(&line, &capacity, log) >= 0)
        if(strstr(line, entry)) count++;

    free(line);
    if(fclose(log) != 0) return -1;
    return count;
}

static int ping_client(int sockfd){
    char response[MAX_PAYLOAD_SIZE + 1] = {0};
    return request_response(sockfd, OP_PING, "", OP_PONG, response,
                            sizeof(response)) == 0 &&
           strcmp(response, "PONG") == 0 ? 0 : -1;
}

static int test_receive_timeout(const char *server_path, const char *work_dir){
    pid_t server_pid = start_server(server_path, work_dir, 2);
    if(server_pid < 0 || wait_for_server(server_pid) != 0){
        if(server_pid > 0) stop_server(server_pid, -1);
        fprintf(stderr, "Could not start short-timeout test server\n");
        return -1;
    }

    int silent_fd = connect_server();
    if(silent_fd < 0){
        stop_server(server_pid, -1);
        fprintf(stderr, "Could not connect silent test client\n");
        return -1;
    }
    struct timeval timeout = {6, 0};
    setsockopt(silent_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    char byte;
    ssize_t received;
    do {
        received = recv(silent_fd, &byte, sizeof(byte), 0);
    } while(received < 0 && errno == EINTR);
    close(silent_fd);
    if(received != 0){
        stop_server(server_pid, -1);
        fprintf(stderr, "Silent client was not closed by receive timeout\n");
        return -1;
    }

    int active_fd = connect_server();
    if(active_fd < 0 || ping_client(active_fd) != 0){
        if(active_fd >= 0) close(active_fd);
        stop_server(server_pid, -1);
        fprintf(stderr, "Active client could not send its initial ping\n");
        return -1;
    }
    struct timespec pause = {1, 0};
    for(int ping = 0; ping < 4; ping++){
        nanosleep(&pause, NULL);
        if(ping_client(active_fd) != 0){
            close(active_fd);
            stop_server(server_pid, -1);
            fprintf(stderr, "Active client was not kept alive by ping traffic\n");
            return -1;
        }
    }

    char log_path[PATH_MAX];
    if(join_path(log_path, sizeof(log_path), work_dir, "server.log") != 0){
        close(active_fd);
        stop_server(server_pid, -1);
        return -1;
    }
    int stopped_cleanly = stop_server(server_pid, active_fd) == 0;
    int timeout_events = count_log_entries(log_path, "event=CLIENT_TIMEOUT");
    int shutdown_events = count_log_entries(log_path, "event=SERVER_SHUTDOWN");
    if(!stopped_cleanly || timeout_events != 1 || shutdown_events != 1){
        fprintf(stderr,
                "Receive-timeout test failed: stopped=%d timeout_events=%d shutdown_events=%d\n",
                stopped_cleanly, timeout_events, shutdown_events);
        fprintf(stderr, "Server log: %s\n", log_path);
        return -1;
    }
    if(unlink(log_path) != 0){
        perror("clear receive-timeout test log");
        return -1;
    }

    return 0;
}

int main(void){
    char root[PATH_MAX];
    char work_dir[PATH_MAX];
    char server_path[PATH_MAX];
    if(!getcwd(root, sizeof(root))){
        perror("getcwd");
        return EXIT_FAILURE;
    }
    if(choose_test_port() < 0 ||
       prepare_isolated_server(root, work_dir, sizeof(work_dir),
                               server_path, sizeof(server_path)) != 0){
        return EXIT_FAILURE;
    }

    if(test_receive_timeout(server_path, work_dir) != 0){
        fprintf(stderr, "Receive-timeout test workspace: %s\n", work_dir);
        return EXIT_FAILURE;
    }

    pid_t server_pid = start_server(server_path, work_dir, 90);
    if(server_pid < 0){
        return EXIT_FAILURE;
    }
    if(wait_for_server(server_pid) != 0){
        stop_server(server_pid, -1);
        fprintf(stderr, "Server log: %s/server.log\n", work_dir);
        return EXIT_FAILURE;
    }

    ClientTask clients[TOTAL_CLIENT_COUNT];
    pthread_t threads[TOTAL_CLIENT_COUNT];
    memset(clients, 0, sizeof(clients));
    shared_room_id = 0;
    joined_count = 0;
    aborted = 0;
    disconnect_count = 0;

    int created = 0;
    for(int i = 0; i < TOTAL_CLIENT_COUNT; i++){
        clients[i].id = i;
        clients[i].is_owner = (i == 0);
        clients[i].disconnect_during_exam = (i == TOTAL_CLIENT_COUNT - 1);
        snprintf(clients[i].username, sizeof(clients[i].username),
                 "exam_%ld_%d", (long)getpid(), i);
        int result = pthread_create(&threads[i], NULL, client_thread, &clients[i]);
        if(result != 0){
            fprintf(stderr, "Could not create client thread: %s\n", strerror(result));
            set_error(&clients[i], "could not create client thread");
            break;
        }
        created++;
    }
    for(int i = 0; i < created; i++) pthread_join(threads[i], NULL);

    int passed_count = 0;
    for(int i = 0; i < TOTAL_CLIENT_COUNT; i++)
        if(clients[i].success) passed_count++;

    int server_alive = 0;
    if(created == TOTAL_CLIENT_COUNT && passed_count == TOTAL_CLIENT_COUNT){
        int status;
        server_alive = waitpid(server_pid, &status, WNOHANG) == 0;
    }

    int active_client_fd = -1;
    int graceful_shutdown = -1;
    int active_client_ready = 0;
    if(passed_count == TOTAL_CLIENT_COUNT){
        active_client_fd = connect_server();
        char pong[MAX_PAYLOAD_SIZE + 1] = {0};
        if(active_client_fd < 0 ||
           request_response(active_client_fd, OP_PING, "", OP_PONG,
                            pong, sizeof(pong)) != 0 ||
           strcmp(pong, "PONG") != 0){
            fprintf(stderr, "Could not establish an active client before shutdown\n");
            if(active_client_fd >= 0) close(active_client_fd);
            active_client_fd = -1;
        } else {
            active_client_ready = 1;
        }
    }
    graceful_shutdown = stop_server(server_pid, active_client_fd);

    if(passed_count == TOTAL_CLIENT_COUNT && server_alive &&
       disconnect_count == DISCONNECT_CLIENT_COUNT && active_client_ready &&
       graceful_shutdown == 0){
        int same_exam = 1;
        for(int i = 1; i < TOTAL_CLIENT_COUNT; i++){
            if(clients[i].question_payload_len != clients[0].question_payload_len ||
               memcmp(clients[i].question_payload, clients[0].question_payload,
                      clients[0].question_payload_len) != 0)
                same_exam = 0;
        }
        if(same_exam){
            char log_path[PATH_MAX];
            if(join_path(log_path, sizeof(log_path), work_dir, "server.log") != 0){
                fprintf(stderr, "Server log path is too long\n");
                return EXIT_FAILURE;
            }
            int submit_entries = count_log_entries(log_path, "opcode=7(SUBMIT_EXAM)");
            int logout_entries = count_log_entries(log_path, "opcode=9(LOGOUT)");
            int shutdown_entries = count_log_entries(log_path, "event=SERVER_SHUTDOWN");
            if(submit_entries != CLIENT_COUNT || logout_entries != CLIENT_COUNT){
                fprintf(stderr,
                        "FAIL: expected %d submit and logout log entries, got %d and %d\n",
                        CLIENT_COUNT, submit_entries, logout_entries);
                fprintf(stderr, "Server log: %s\n", log_path);
                return EXIT_FAILURE;
            }
            if(shutdown_entries != 1){
                fprintf(stderr, "FAIL: expected one flushed SERVER_SHUTDOWN event, got %d\n",
                        shutdown_entries);
                fprintf(stderr, "Server log: %s\n", log_path);
                return EXIT_FAILURE;
            }
            printf("PASS: %d clients received the same exam, submitted, and logged out; "
                   "%d extra client disconnected during the exam; server stayed alive "
                   "and shut down cleanly with an active client socket; "
                   "silent-client timeout and periodic PING checks passed "
                   "(room %d; submit log entries=%d; logout log entries=%d)\n",
                   CLIENT_COUNT, DISCONNECT_CLIENT_COUNT, shared_room_id,
                   submit_entries, logout_entries);
            remove_work_dir(work_dir);
            return EXIT_SUCCESS;
        }
        fprintf(stderr, "FAIL: clients received different exam questions\n");
    }

    for(int i = 0; i < TOTAL_CLIENT_COUNT; i++)
        fprintf(stderr, "Client %d (%s): %s\n", i, clients[i].username,
                clients[i].error[0] ? clients[i].error :
                (clients[i].success ? "passed" : "did not complete the exam"));
    fprintf(stderr, "FAIL: only %d/%d test clients completed; server_alive=%d, "
            "disconnected=%d/%d, graceful_shutdown=%d\n", passed_count,
            TOTAL_CLIENT_COUNT, server_alive, disconnect_count,
            DISCONNECT_CLIENT_COUNT, graceful_shutdown);
    fprintf(stderr, "Server log: %s/server.log\n", work_dir);
    return EXIT_FAILURE;
}